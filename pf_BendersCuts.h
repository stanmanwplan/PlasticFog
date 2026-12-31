//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_BendersCuts -- the cut algebra for the resource-directed binding, and
// nothing else.
//
// WHY THIS IS ITS OWN TRANSLATION UNIT, AND WHY IT IS DDS-FREE.
//
// The same argument pf_MidPricing.h makes for columns, made for cuts, and it
// is stronger here. A suboptimal column merely wastes a round: the master may
// or may not use it, and correctness does not depend on it. A WRONG CUT is
// adopted as a constraint -- the master must honour it or abandon correctness
// -- so a sign error does not degrade the answer, it produces a different,
// confidently reported optimum, as a column error does (a fixture measured
// "converging" to 6.0 against an oracle of 5.0, and only the oracle caught
// it).
//
// Everything here is therefore free of DDS, of pf_DecompApp, and of any
// service state. It takes plain vectors and an Osi interface, and returns a
// pf_Cut. tests/unit/pf_BendersCuts_Tests.cpp checks it against the 2x2
// instance worked by hand in docs/design/benders_cut_algebra.md, chosen so
// that a sign error in EITHER family fails the assertions rather than
// restating them.
//
// THE CONVENTION, in one line: subproblem rows are in >= form,
//
//     z(y) = min d'x  s.t.  A x >= b - B y,  x >= 0,
//
// and BOTH cut families come out as  (multiplier . B) . y >= multiplier . b,
// with the optimality family additionally carrying pf_theta at +1. The full
// derivation is section 1 of the memo. Read it before changing a sign here.

#ifndef PF_BENDERS_CUTS_H
#define PF_BENDERS_CUTS_H

#include "pf_Error.h"
#include "pf_ObjectiveFloor.h"   // pf_ObjectiveFloorOverBounds, Z52's arithmetic
#include "pf_ResourceEnvelope_Types.h"

#include <cstddef>
#include <limits>
#include <map>
#include <string>
#include <utility>
#include <vector>

class OsiSolverInterface;

/**
 * ONE COLUMN OF THE MODEL THAT IS NO LINKING COLUMN: where it stands in the
 * rows (row index and coefficient, in the linking system's >= scaling), its
 * bounds and its cost. A bound at or beyond the solver's infinity is an
 * infinity here.
 */
struct pf_RecourseColumn
{
    std::vector<std::size_t> rowIndex;
    std::vector<double>      rowValue;
    double lower = 0.0;
    double upper = std::numeric_limits<double>::infinity();
    double cost = 0.0;
    /** The column's name in the model, for diagnostics; empty for a system given as data. */
    std::string name;
    /**
     * For a FREE column (no bound of its own on either side): the bounds the subproblem's rows imply for it over the
     * other columns' bounds and the coupling columns' declared bounds, rounded outward, infinite where none is
     * implied (pf_ImplyRecourseBounds). They hold at every allocation within the declared bounds, and outside them
     * the subproblem has no point, so an optimality cut may take the column's term at them. Infinite until set.
     */
    double impliedLower = -std::numeric_limits<double>::infinity();
    double impliedUpper = std::numeric_limits<double>::infinity();
};

/**
 * The linking structure of ONE subproblem, in this build's >= convention.
 *
 * This is B and b, and -- for a system built from a model -- what the cuts
 * need of the columns that are not allocated: the recourse columns with their
 * bounds and costs, and the linking columns' own costs. It is deliberately
 * plain data rather than a solver handle: the cut arithmetic must be checkable
 * without a solver, and the part that DOES need a solver (extracting a ray
 * with the right orientation) is separated below so that its orientation can
 * be proven against these same hand-computed numbers.
 *
 * WHY THE COLUMNS ARE HERE. With rows A x + B y >= b, recourse costs d and
 * recourse bounds l <= x <= u, a multiplier bounds the recourse of EVERY
 * allocation y only with the columns' own terms beside the rows':
 *
 *   duals u:   z(y) >= u'b + (c_y - B'u)'y + sum_j min over [l_j,u_j] of (d_j - u'a_j) x_j
 *   a ray r:   a recourse exists only where r'(b - B y) <= sum_j max over [l_j,u_j] of (r'a_j) x_j
 *
 * (c_y: the linking columns' own costs in this model). For a recourse column
 * that is "at least zero, no ceiling" both sums are zero at any valid
 * multiplier, and the cuts are the rows' alone; a column held by any other
 * bound, and a costed linking column, move the cuts' right-hand sides and
 * coefficients.
 */
struct pf_LinkingSystem
{
    /** The linking variable names, in the order the rows' columns use. */
    std::vector<std::string> linkingNames;

    /** b, one entry per row. */
    std::vector<double> rowRhs;

    /** B, row-major: rows[i][j] multiplies linkingNames[j] in row i. */
    std::vector<std::vector<double> > rows;

    /**
     * The subproblem objective's CONSTANT: the cost of
     * every non-linking column that appears in no row, at the bound where its
     * cost is least (Zimpl writes `10 + ...` as the column @@ObjOffset pinned at
     * 1 with cost 10). The engine's objective carries it and no row dual can,
     * so the optimality cut carries it in its rhs: Q(y) includes it. 0.0 for a
     * system not built from a model.
     */
    double objectiveConstant = 0.0;

    /**
     * A bound on how far objectiveConstant stands from the exact sum of its products: 0.0 where it is that sum exactly
     * (one column pinned at 1, as Zimpl writes a constant, always is), else the enclosure's bound. An optimality cut's
     * right-hand side comes down by it, since the constant is a term of that side.
     */
    double objectiveConstantError = 0.0;

    /**
     * Every non-linking column that stands in a row, for a system built from a
     * model; empty for a system given as B and b alone, whose cuts are the
     * rows' alone.
     */
    std::vector<pf_RecourseColumn> recourseColumns;

    /**
     * The linking columns' own costs in this model, aligned with linkingNames;
     * empty for a system given as B and b alone (no cost).
     */
    std::vector<double> linkingCosts;

    /**
     * The linking columns' DECLARED bounds, aligned with linkingNames: the
     * domain the parent's allocations come from (an allocation outside it is
     * refused before any cut is formed). A cut's stored row is made valid over
     * this domain (THE STORED ROW, below). Empty for a system given without
     * them: each column is then unbounded on both sides.
     */
    std::vector<double> linkingLower;
    std::vector<double> linkingUpper;

    std::size_t rowCount() const { return rowRhs.size(); }
    std::size_t linkingCount() const { return linkingNames.size(); }

    /** True when B is rectangular, aligned with b, names are unique, and the
     *  columns' data, where there is any, is aligned and finite. */
    bool wellFormed() const;
};

/** One column bound saved before an allocation is applied. */
struct pf_SavedColumnBound
{
    int column = -1;
    double lower = 0.0;
    double upper = 0.0;
};

/**
 * The name that carries the epigraph variable in the MASTER's model.
 *
 * Spelled once, here, because the master declares it and the subproblem's cut
 * must name it: two spellings would produce a cut whose theta coefficient
 * lands on no column, and the master would install a row that bounds nothing.
 */
inline const char* pf_BendersThetaName() { return PF_CUT_EPIGRAPH_NAME; }

//*****************************************************************
//*  The pure arithmetic                                          *
//*****************************************************************

/**
 * Feasibility cut from a Farkas ray: (r'B) . y >= r'b.
 *
 * \p farkasRay must have one entry per row of \p system and must be the ray in
 * this build's convention (r >= 0, A'r <= 0). It is normalized by its largest
 * absolute component before use, because a ray is defined only up to positive
 * scaling and the cut is invariant under it -- so two solvers that disagree
 * only about scale produce the same row.
 *
 * Fails when the ray is the wrong length, is all zero, carries a non-finite
 * entry, loses a nonzero entry to underflow when normalized, or leaves the
 * recourse columns' support without a proven finite bound (see
 * pf_RayOrientation on the support's arithmetic). It does NOT check that the
 * ray actually certifies infeasibility: that is the caller's evidence, and
 * pf_TestFeasibilityCut() is how the caller checks it.
 */
pf_Status pf_MakeFeasibilityCut(
    const pf_LinkingSystem&    system,
    const std::vector<double>& farkasRay,
    pf_Cut&                    output);

/**
 * A feasibility cut measured at the allocation it is
 * derived at. violation = rhs - (coeffs . y-hat), positive when y-hat is cut
 * off; negatedRowViolation is the violation of the same row written the other
 * way round, -(coeffs . y) >= -rhs, i.e. -violation -- NOT the violation of
 * the cut built from the negated ray, whose recourse term is its own. scale =
 * max(|rhs|, sum_j |coeff_j * y-hat_j|) is the cut's own magnitude at y-hat,
 * and threshold = pf_FeasibilityCutRelativeThreshold() * scale.
 *
 * error is a rigorous bound on the error in violation: the activity's own
 * (compensated summation, gamma(2k) of its terms' magnitudes), the
 * subtraction's rounding, and -- when the cut's formation is given -- the
 * rounding in forming its right-hand side and coefficients. The cut is
 * installable only when violation > threshold + error, every name it uses
 * has a finite value in the allocation (allocationComplete; missingName is
 * the first that does not), and nothing overflowed (finite).
 *
 * The test is SCALE-INVARIANT: a certificate's cut does not change when a row
 * of the child's model is rescaled (the ray's multiplier on that row rescales
 * inversely), only its overall positive scale can -- through the ray's
 * normalization -- and violation, scale and threshold all scale with it. It is
 * NOT the loop's stopping tolerance: a certificate is a statement about exact
 * arithmetic, and the stopping tolerance is a statement about bounds.
 */
struct pf_FeasibilityCutTest
{
    double violation = 0.0;
    double negatedRowViolation = 0.0;
    double scale = 0.0;
    double threshold = 0.0;
    double error = 0.0;
    bool   allocationComplete = true;
    std::string missingName;
    bool   finite = true;
    bool   installable = false;   // allocationComplete && finite && violation > threshold + error
};

/**
 * What a cut's formation knows about its own rounding: rigorous bounds on the
 * error in its right-hand side and in each coefficient (aligned with the cut's
 * coefficients), from the compensated sums that formed them. Zero for a cut
 * that arrived over the wire, whose formation the receiver did not see.
 */
struct pf_CutFormationError
{
    double rhs = 0.0;
    std::vector<double> coefficients;
};

/** The relative install threshold: 1e-9, near machine precision (about
 *  4.5e6 ulp) and well inside the engines' own 1e-7 feasibility tolerance. */
double pf_FeasibilityCutRelativeThreshold();

pf_FeasibilityCutTest pf_TestFeasibilityCut(const pf_Cut& cut, const pf_AllocationPayload& allocation);

/** The same test with the cut's formation error counted in its error. */
pf_FeasibilityCutTest pf_TestFeasibilityCut(
    const pf_Cut& cut, const pf_AllocationPayload& allocation, const pf_CutFormationError& formation);

/**
 * How a certificate is oriented, and the diagnostic
 * beside it. A Farkas ray certifies that the child is infeasible AT y-hat, so
 * its cut is violated there: that property decides the orientation, never an
 * engine's sign convention. certifies is false when NEITHER orientation is
 * violated beyond the install threshold (the ray is not a certificate; the
 * cut is left as delivered and the master's no-progress terminal names it).
 *
 * THE ROW SIGNS. A valid ray in this build's >=
 * convention is nonnegative on every 'G' and (negated) 'L' row and free on
 * '=' rows. In each orientation judged, a wrong-signed multiplier on an inequality
 * row is judged against kSignTolerance (1e-9) times the ray's largest entry:
 *   - at or inside it, it is NOISE: CLAMPED to zero and the cut re-made from
 *     the clamped ray (clampedRows counts them; certifies is re-measured);
 *   - beyond it, it is MATERIAL: the ray is not a Farkas certificate, and its
 *     cut can cut off feasible allocations. certifies is false,
 *     rowSignsConsistent false, and inconsistentRowIndices names the rows
 *     (0-based, in the child's model order); the cut is still built for the
 *     record, and pf_StampCertificate() marks the payload so the master never
 *     installs it.
 * The orientation first judged is the one whose cut is violated at y-hat
 * before any sign is judged. Where it certifies nothing after its clamp, the
 * other orientation is judged by the same rules after its own clamp, since a
 * multiplier material in one orientation can be noise in the other; it is
 * taken where it certifies, and otherwise the record is the first's.
 *
 * THE SUPPORT IS PROVEN, NEVER ASSUMED. Every weight r'a_j has its SIGN from
 * the exact sum of its floating-point products (error-free transformations
 * into an exact expansion: an exact cancellation is zero, a residue of any
 * size counts), and is also formed by compensated summation with a rigorous
 * bound E on its error (gamma(2k) times the sum of its k terms' magnitudes,
 * gamma(m) = m u / (1 - m u), u = 2^-53).
 * A finite required bound contributes max(w l, w u) + E max(|l|, |u|), an
 * upper bound on its support for every weight the enclosure admits. Where the
 * required bound is infinite, the weight's sign counts only when it is
 * proven -- exactly, or, where a product's error could underflow or a sum
 * overflows, by the enclosure (w + E <= 0 under an infinite upper bound,
 * w - E >= 0 under an infinite lower bound, no nonzero term on a free column);
 * a sign proven wrong, and a sign left unresolved, both leave the support
 * infinite and that orientation certifies nothing, however small the weight:
 * no band of any width makes a nonzero weight zero.
 *
 * WHY AN ORIENTATION FAILS, in the words deliveredFailure and negatedFailure
 * begin with: insufficient_separation (the support is proven finite and the
 * violation does not exceed the threshold plus its error), infinite_support
 * (a column's sign proven wrong or unresolved, the column named), non_finite
 * (an intermediate overflowed) or allocation_incomplete (a name the cut uses
 * has no finite value). A wrong-signed row multiplier is inconsistent_rows,
 * above. refusal is set when the ray is refused before either orientation is
 * judged: multiplier_underflow (a nonzero multiplier lost when the ray is
 * normalized by its largest entry).
 *
 * A CONSTRUCTED CERTIFICATE. When the delivered ray certifies in neither
 * orientation, pf_MakeCertifiedFeasibilityCut() solves the child's Farkas
 * program; notCertified says why the delivered ray failed, and either
 * constructed is true (the orientation is the program's multipliers', verified
 * as a delivered ray is) or constructionFailure says why there is none.
 */
struct pf_RayOrientation
{
    bool   negated = false;
    bool   certifies = false;
    bool   rowSignsConsistent = true;
    int    inconsistentRows = 0;
    pf_FeasibilityCutTest test;   // of the cut as finally oriented
    int    clampedRows = 0;
    std::vector<std::size_t> inconsistentRowIndices;
    std::string refusal;
    std::string deliveredFailure;
    std::string negatedFailure;
    bool   constructed = false;
    /** The constructed certificate came from the program with no margin, after the one with its margin found none. */
    bool   constructedWithoutMargin = false;
    std::string notCertified;
    std::string constructionFailure;
    /** THE STORED ROW (pf_LinkingSystem::linkingLower): how much came off the certifying cut's right-hand side to keep
     *  its rounded row valid over the declared domain (0 when none is needed), how many of its coefficients are not
     *  their exact values, and how many of those were moved to the side their column's finite bound bounds. */
    double storedLowering = 0.0;
    std::size_t storedRounded = 0U;
    std::size_t storedMoved = 0U;
};

/**
 * The fields PF_CUT_ORIENTED appends at its end: " clamped=<n>",
 * preceded by " reason=inconsistent_rows rows=<i,j,...>" when the ray is not a
 * certificate for its row signs, and followed by " refused=<word>" when the
 * ray is refused before its orientations are judged, by
 * " not_certified=<word>,<word>" (the first words of deliveredFailure and
 * negatedFailure) when the delivered ray certified in neither orientation, by
 * " constructed=1" when the certificate is the Farkas program's, and by
 * " constructed=0" when a certificate is sought and none is constructed;
 * then " stored_lowered=<amount> moved=<n>" when the certifying cut's stored
 * row is changed to keep it valid over the declared domain (its right-hand
 * side lowered, n coefficients moved to their columns' bounded side).
 */
std::string pf_RayOrientationRecordTail(const pf_RayOrientation& orientation);

/**
 * Marks a feasibility payload with what its orientation found:
 * certificate=false whenever the orientation does not certify the allocation.
 * A material row-sign violation names its rows (reason=inconsistent_rows); a
 * ray refused before its orientations were judged says why
 * (reason=multiplier_underflow); otherwise reason=no_certificate gives each
 * orientation's failure (insufficient_separation, infinite_support,
 * non_finite, allocation_incomplete). Each names, after it, why no
 * certificate is constructed when one is sought. A certifying orientation
 * keeps certificate=true, with a certificate_constructed diagnostic when the
 * Farkas program supplied it.
 */
void pf_StampCertificate(pf_CutPayload& payload, const pf_RayOrientation& orientation);

/**
 * Names, as one diagnostic `source_engine=<name>`, the engine whose solve a child's cut is built from (after a ray
 * fallback, the fallback engine). The master writes the name at the end of that child's PF_CUT line.
 */
void pf_StampSourceEngine(pf_CutPayload& payload, const std::string& engine);

/** The engine a payload's source_engine= diagnostic names; empty where it names none. */
std::string pf_CutSourceEngine(const pf_CutPayload& payload);

/**
 * pf_MakeFeasibilityCut(), then ORIENTED by what the ray certifies: if the cut
 * from the ray as delivered is not violated at \p allocation (names in the
 * system's vocabulary) beyond the threshold and its error and the cut of -r
 * is, the cut is the cut of -r; where that orientation certifies nothing once
 * its row signs are judged and its noise clamped, the other orientation is
 * judged after its own clamp (pf_RayOrientation, THE ROW SIGNS). \p rowSense
 * is REQUIRED: one Osi sense per
 * row, each 'G', 'L', 'E' or 'N' -- a certificate's row signs are judged
 * against it, and an 'N' row's multiplier is set to zero before the ray is
 * normalized. Fails on a malformed system, a missing or unknown sense, a ray
 * of the wrong length, a non-finite entry or a ray of all zeros; a ray that
 * certifies nothing is a success with orientation.certifies false and the
 * reason recorded.
 */
pf_Status pf_MakeOrientedFeasibilityCut(
    const pf_LinkingSystem&     system,
    const std::vector<double>&  farkasRay,
    const std::vector<char>&    rowSense,
    const pf_AllocationPayload& allocation,
    pf_Cut&                     output,
    pf_RayOrientation&          orientation);

/**
 * THE FARKAS PROGRAM of a child's linking system at an allocation, as plain
 * data for an LP engine to MINIMIZE (its negated objective).
 *
 * Its columns are the rows' multipliers -- in [0, 1] on a 'G' or (negated) 'L'
 * row, and in [-1, 1] on an '=' row as the difference of two parts in [0, 1],
 * so that a multiplier with nothing to do rests at zero; an 'N' row has none --
 * one support column per recourse column, FREE IN SIGN (a support can be
 * negative: x >= 1 under the row -x >= 0 supports -1), and the columns of the
 * cut's magnitude below. A recourse column's weight is
 * w_j = sum_i multiplier_i * entry_i; a finite upper bound u gives
 * support >= w_j u and a finite lower bound l gives support >= w_j l. Where a
 * bound is infinite the weight is kept off zero by a MARGIN the verification
 * can prove: w_j <= -m_j under an infinite upper bound and w_j >= m_j under an
 * infinite lower bound, m_j = 1e-9 times the sum of the magnitudes of the
 * terms that form w_j (the quantity the enclosure's error bound is a multiple
 * of); a column with neither bound finite has w_j = 0 and support 0, and the
 * verification refuses it unless no nonzero term forms its weight.
 *
 * THE OBJECTIVE IS THE INSTALL TEST'S MARGIN. With a = B'r the cut's
 * coefficients and beta = b'r - sum_j support_j its right-hand side, a bound S
 * on the cut's magnitude at the allocation (S >= sum_k |a_k y-hat_k|,
 * S >= |beta|) enters as
 *
 *     maximize  beta - a . y-hat - 1e-9 S
 *             = sum_i multiplier_i * (b_i - B_i . y-hat) - sum_j support_j - 1e-9 S
 *
 * so a positive optimum is a candidate whose violation exceeds the install
 * threshold, and a row holding a parent column enters through its allocation
 * side as any row does. The cut itself is formed from the multipliers and the
 * ORIGINAL b, never from b - B y-hat. Its optimum is at least 0 (every
 * multiplier zero).
 */
struct pf_FarkasProgram
{
    std::vector<double> columnLower;
    std::vector<double> columnUpper;
    std::vector<double> cost;
    /** By row: (column, coefficient), each column once. */
    std::vector<std::vector<std::pair<int, double> > > rows;
    std::vector<double> rowLower;
    std::vector<double> rowUpper;
    /** Per system row: its multiplier's column, and an '=' row's negative part's (-1 where there is none). */
    std::vector<int> multiplierColumn;
    std::vector<int> negativePartColumn;
    /** Per recourse column: its support's column (-1 for a column in no row). */
    std::vector<int> supportColumn;
    /** The column of S, the bound on the cut's magnitude at the allocation. */
    int magnitudeColumn = -1;
};

/**
 * Builds the Farkas program of \p system (one Osi sense per row in
 * \p rowSense, each 'G', 'L', 'E' or 'N') at \p allocation. Fails on a
 * malformed system, a sense vector of another length, an unknown sense, an
 * allocation without a finite value for a linking name a row uses, or a
 * non-finite side or coefficient.
 */
pf_Status pf_BuildFarkasProgram(
    const pf_LinkingSystem&     system,
    const std::vector<char>&    rowSense,
    const pf_AllocationPayload& allocation,
    pf_FarkasProgram&           output,
    double                      signMargin = 1.0e-9);

/** The system rows' multipliers in a solution of \p program: an '=' row's is its two parts' difference, an 'N' row's 0. */
std::vector<double> pf_FarkasProgramMultipliers(
    const pf_FarkasProgram&    program,
    const std::vector<double>& columnValues);

/**
 * Optimality cut from the recourse duals:
 * theta + (u'B) . y >= u'b, with recourseCost reported alongside.
 *
 * THE DUALS ARE PROVEN FEASIBLE BEFORE THEY BOUND ANYTHING. Every reduced
 * cost d_j = c_j - u'a_j has its sign from the exact sum of its products (a
 * basic column's exact zero is proven zero) and is formed by compensated
 * summation with the rigorous bound E on its error; a finite bound contributes
 * min(d l, d u) - E max(|l|, |u|), a lower bound for every reduced cost the
 * enclosure admits. Where the bound d_j needs is infinite (d_j >= 0 under an
 * infinite upper bound, d_j <= 0 under an infinite lower bound, d_j = 0 on a
 * free column) and its sign is not proven so, the duals are REPAIRED BY ROWS:
 * the multiplier of a row whose entry on that column moves d_j the right way
 * when the multiplier is raised -- a row whose only recourse column it is
 * first -- is raised by an amount then proven sufficient; where no row allows
 * that, a positive multiplier of a row whose entry has the other sign is
 * lowered toward zero, never past it. Every column is then proven again. A
 * raised multiplier, and one lowered but still nonnegative, keeps the duals
 * feasible, so the cut stays valid at every allocation and can only weaken.
 * Where neither move exists the cut is refused, the column named; a
 * duals_repaired diagnostic counts the moves (raised=, lowered=).
 *
 * \p duals must have one entry per row of \p system. \p recourseCost is the
 * subproblem's own objective at the allocation that produced these duals; it
 * is carried through rather than recomputed, because the master needs the
 * SOLVER's value for the upper bound and a recomputation would silently
 * substitute the memo's model for the solved one.
 *
 * The memo's first identity -- the cut evaluated at that
 * allocation reproduces recourseCost -- is what pf_CheckOptimalityCutIdentity()
 * exists to assert.
 */
pf_Status pf_MakeOptimalityCut(
    const pf_LinkingSystem&    system,
    const std::vector<double>& duals,
    double                     recourseCost,
    pf_CutPayload&             output);

/**
 * The optimality cut of duals as an engine returns them, judged against the rows' senses first (one of 'G', 'L', 'E',
 * 'N' per row; the rows in their >= form), by the rule a feasibility ray is judged by: a negative multiplier on an
 * inequality row within kSignTolerance (1e-9) of the largest multiplier is noise and is set to zero; one beyond it is
 * not a dual of this model -- the cut it gives lies above the recourse wherever that row is slack -- and no cut is
 * made, the rows named. An 'N' row carries no multiplier; an 'E' row's is free in sign. The duals are then feasible by
 * rows, the columns' side is proven as above, and the cut is valid at every allocation; the payload says how many
 * multipliers were set to zero and the largest (`duals_clamped=<n> largest=<amount>`). The cut is made from the
 * clamped duals, so the identity check that follows judges the cut that is sent. A service forms its optimality cuts
 * through this function.
 */
pf_Status pf_MakeOptimalityCut(
    const pf_LinkingSystem&    system,
    const std::vector<double>& duals,
    const std::vector<char>&   rowSense,
    double                     recourseCost,
    pf_CutPayload&             output);

/**
 * THE SUM OF OPTIMALITY CUTS, STORED AS A ROW. A master installs one row for a round's optimality cuts: their sum,
 * theta standing for the total. Each cut's row holds over its child's declared domain (THE STORED ROW); a sum formed
 * in doubles rounds each coefficient and the right-hand side once more, and the row installed must hold wherever the
 * exact sum of the cuts' rows does. It is made so by the same rule, over the bounds given -- the installing master's
 * declared bounds of \p columnNames, aligned with them: a coefficient whose stored value is the exact sum of the
 * cuts' coefficients moves nothing; one that is not is moved or lowers the right-hand side as a stored cut's does; an
 * inexact coefficient on a column with no finite bound refuses the sum, the column named (`unbounded_rounding`).
 * One cut, or cuts whose sums are exact, give the plain sum bit for bit. Every cut carries theta at 1 and the sense
 * ">="; a cut that names a column not in \p columnNames is refused. \p note is empty where nothing changes, else
 * " stored_lowered=<amount> rounded=<n> moved=<n>" for the record.
 */
pf_Status pf_SumOptimalityCuts(
    const std::vector<pf_Cut>&      cuts,
    const std::vector<std::string>& columnNames,
    const std::vector<double>&      columnLower,
    const std::vector<double>&      columnUpper,
    pf_Cut&                         sum,
    std::string&                    note);

/**
 * Evaluates (coeffs . y) - rhs for the linking part of \p cut at \p allocation,
 * IGNORING any pf_theta term.
 *
 * A negative value means the cut is violated at that allocation (the row is
 * ">=" by construction), which for a feasibility cut is exactly the statement
 * "this allocation is cut off". Names the allocation does not carry count as
 * zero, which is correct: a child's cut names only that child's coupling
 * variables, and the others genuinely do not appear in it.
 */
double pf_CutSlackAt(const pf_Cut& cut, const pf_AllocationPayload& allocation);

/**
 * The feasibility cut's violation at the allocation that produced it:
 * rhs - (coeffs . y). Positive when the allocation is cut off. This is what
 * travels as RESOURCE_RESPONSE::qualityMetric for the infeasible case.
 */
double pf_CutViolationAt(const pf_Cut& cut, const pf_AllocationPayload& allocation);

/**
 * Asserts the memo's section-1.1 identity numerically: for an optimality cut,
 * rhs - (u'B) . y-hat == recourseCost. Returns false when they differ by more
 * than \p tolerance RELATIVE to the recourse's magnitude,
 * |implied - recourse| <= tolerance * max(1, |recourse|):
 * the engines solve to a relative tolerance, so a recourse of order 1e7 may
 * miss an absolute 1e-6 while being right. The rhs carries the objective
 * constant (pf_LinkingSystem::objectiveConstant), so neither scale nor a
 * constant can fail a cut that is right.
 *
 * This is a REAL runtime check and not only a test helper. A subproblem whose
 * duals and whose reported objective disagree has either a degenerate basis
 * read wrongly or a model that changed under it, and installing that cut would
 * move the master's bound to a value nothing supports.
 */
bool pf_CheckOptimalityCutIdentity(
    const pf_CutPayload&       payload,
    const pf_LinkingSystem&    system,
    const std::vector<double>& allocationValues,
    double                     tolerance);

// A lower bound on a model's objective over its column bounds alone, pf_ObjectiveFloorOverBounds, is Z52's arithmetic
// in pf_ObjectiveFloor.h (included above): Osi-free, so that the deep gate (pf_DeepCheck.cpp, off the compiled MPS
// text) applies the one rule this layer applies.

/**
 * The floor of pf_ObjectiveFloorOverBounds, read off a solver's model AS IT STANDS: its objective, its
 * column bounds, and its objective constant (minus Osi's OsiObjOffset, the MPS
 * objective row's RHS). A caller wanting the AUTHORED floor reads it before any
 * allocation is pinned onto the model. Column names come from \p nameToColumn
 * (the first name, in the map's order, that maps to a column).
 */
double pf_ModelObjectiveFloor(
    const OsiSolverInterface&         solver,
    const std::map<std::string, int>& nameToColumn,
    std::string&                      unboundedColumn);

/**
 * Stamps a cut payload with its child's provable recourse floor:
 * a finite \p floor travels as a number; -infinity travels as JSON null with
 * the column that made it so. A payload never stamped carries no floor, which
 * the master reads as "unknown".
 */
void pf_StampRecourseFloor(
    pf_CutPayload&     payload,
    double             floor,
    const std::string& unboundedColumn);

//*****************************************************************
//*  The solver-facing half                                       *
//*****************************************************************

/**
 * THE SNAP OF AN ALLOCATED VALUE: a value past a finite bound by no more than
 * 1e-7 x max(1, |bound|) -- the primal tolerance the master's engines state
 * (1e-7 for Clp and HiGHS) -- is that bound; any other value is returned as it
 * is. A master takes its solution's values to its own columns' bounds by it
 * before it sends, checks or publishes them, and a child takes an allocated
 * value to its own declared bounds by it before its exact domain test, so that
 * what a plan says is what is executed. \p infinity is the solver's: a bound
 * at or beyond it is no bound.
 */
double pf_AllocationAtBound(double value, double lower, double upper, double infinity);

/**
 * Applies each linking value named by \p allocation using equal bounds inside
 * the column's authored domain, saving its bounds for restoration. An
 * out-of-domain value is refused and all earlier changes are restored. A value
 * past a finite bound by no more than 1e-7 x max(1, |bound|) -- the primal
 * tolerance the master's engines state -- is that bound, and the column is set there.
 *
 * Equal bounds rather than a substitution because the row structure must not
 * change between rounds: Clp's warm start is a basis over a constant column set,
 * and a model whose columns came and went would forfeit it. See
 * docs/design/benders_binding.md on the warm-start requirement.
 *
 * A name in the allocation that the model does not carry is an ERROR, not a
 * silent skip: it means the master and the subproblem disagree about the
 * coupling, and every cut produced under that disagreement would be wrong.
 */
pf_Status pf_FixVariablesByAllocation(
    OsiSolverInterface&              solver,
    const pf_AllocationPayload&      allocation,
    const std::map<std::string, int>& nameToColumn,
    std::vector<pf_SavedColumnBound>& saved);

/** Puts back exactly what pf_FixVariablesByAllocation() saved. */
pf_Status pf_RestoreColumnBounds(
    OsiSolverInterface&                     solver,
    const std::vector<pf_SavedColumnBound>& saved);

/**
 * Puts the saved bounds back when it leaves scope. A solve that pins a model's columns for one allocation restores
 * them on EVERY way out -- a refused engine, a failed solve, an exception -- because the next allocation is applied
 * to the model as authored, not to the model as the last one left it.
 */
class pf_RestoreBoundsAtScopeEnd
{
public:
    pf_RestoreBoundsAtScopeEnd(OsiSolverInterface& solver, const std::vector<pf_SavedColumnBound>& saved)
        : m_Solver(solver), m_Saved(saved) {}
    ~pf_RestoreBoundsAtScopeEnd() { (void)pf_RestoreColumnBounds(m_Solver, m_Saved); }
    pf_RestoreBoundsAtScopeEnd(const pf_RestoreBoundsAtScopeEnd&) = delete;
    pf_RestoreBoundsAtScopeEnd& operator=(const pf_RestoreBoundsAtScopeEnd&) = delete;

private:
    OsiSolverInterface& m_Solver;
    const std::vector<pf_SavedColumnBound>& m_Saved;
};

/**
 * Extracts a Farkas ray from an INFEASIBLE solve, maps a <= row's multiplier
 * into this build's >= convention, and orients the ray by WHAT IT CERTIFIES:
 * r'b less the pinned columns' contribution must be positive, and
 * a ray for which it is negative is negated. No vote over the multipliers'
 * signs decides anything; the row-sign consistency of a valid ray is recorded
 * and judged by pf_MakeOrientedFeasibilityCut().
 *
 * Osi's getDualRays() returns rays in the solver's own orientation (Clp's is
 * the negated certificate on every case measured), which no derivation
 * can settle. tests/unit/pf_BendersCuts_Tests.cpp builds the memo's 2x2 in Clp
 * and requires the ray this function returns to yield the hand-computed cut.
 *
 * \p rowSense must carry one Osi row-sense character per row ('G', 'L', 'E', 'N'),
 * so that a model holding <= rows can be oriented without being rebuilt.
 */
pf_Status pf_FarkasRayFromSolver(
    OsiSolverInterface&      solver,
    const std::vector<char>& rowSense,
    std::vector<double>&     ray);

/**
 * Solves the Farkas program of \p system at \p allocation (pf_BuildFarkasProgram)
 * on a FRESH instance of \p engineKind's engine (clone without data, its own
 * defaults), and returns the system rows' multipliers and the program's
 * proven optimum. Where the optimum is positive, a second solve on the same
 * instance takes, among the points whose objective is within
 * pf_FeasibilityCutRelativeThreshold() of the optimum's, the one with the
 * least total multiplier magnitude (a row the certificate does not need
 * carries none). The engine's primal tolerance is set two orders below the
 * program's margin, so that a point it calls feasible keeps every margin. A
 * value within that tolerance of a bound is set to that bound in
 * \p multipliers; \p unsnapped, when given, receives the multipliers as the
 * engine left them. Both are normalized by their largest magnitude. Fails when
 * the program cannot be built or the engine proves no optimum.
 */
pf_Status pf_ConstructFarkasCertificate(
    const OsiSolverInterface&   engineKind,
    const pf_LinkingSystem&     system,
    const std::vector<char>&    rowSense,
    const pf_AllocationPayload& allocation,
    std::vector<double>&        multipliers,
    double&                     optimum,
    std::vector<double>*        unsnapped = NULL,
    double                      signMargin = 1.0e-9,
    double                      limitSeconds = 0.0);

/**
 * pf_MakeOrientedFeasibilityCut() on the delivered ray, and where that ray
 * certifies in neither orientation, a certificate CONSTRUCTED from the child's
 * own system: the Farkas program is solved on a fresh instance of
 * \p engineKind's engine, and when its optimum is positive -- a candidate whose
 * violation exceeds the install threshold -- its multipliers pass through
 * pf_MakeOrientedFeasibilityCut() exactly as a delivered ray does, first as set
 * to their bounds and then as the engine left them; the cut is taken only when
 * that verification certifies (orientation.constructed). Where it does not,
 * the delivered ray's cut and orientation stand, with notCertified and
 * constructionFailure saying why, and pf_StampCertificate() marks the payload
 * certificate=false. Fails only where the delivered ray's cut cannot be built.
 */
pf_Status pf_MakeCertifiedFeasibilityCut(
    const OsiSolverInterface&   engineKind,
    const pf_LinkingSystem&     system,
    const std::vector<double>&  farkasRay,
    const std::vector<char>&    rowSense,
    const pf_AllocationPayload& allocation,
    pf_Cut&                     output,
    pf_RayOrientation&          orientation,
    double                      limitSeconds = 0.0);

/**
 * Reads the row duals of an OPTIMAL solve, oriented the same way.
 *
 * Osi reports duals with the sign convention of a MINIMIZATION whose rows are
 * as written, so a <= row's dual is non-positive where this build's convention
 * wants a non-negative multiplier on the negated row. The sense vector is what
 * lets that be corrected without rewriting the model.
 */
pf_Status pf_RowDualsFromSolver(
    OsiSolverInterface&      solver,
    const std::vector<char>& rowSense,
    std::vector<double>&     duals);

/**
 * A LOWER BOUND ON A LINEAR MODEL'S OPTIMUM FROM ITS ROW DUALS. For any multipliers u that are non-negative on the
 * inequality rows (in their >= form) and free on the '=' rows, every point x of the model satisfies
 *     c'x  >=  u'b + the sum over the columns of the least of (c_j - u'a_j) x_j over [l_j, u_j],
 * whatever point the engine returned and whether or not that point lay inside the columns' bounds: the bound is made on
 * the dual side and is never the engine's objective at its own point. \p duals are one per row as
 * pf_RowDualsFromSolver() returns them (a <= row's negated); a ranged row's dual says by its sign which side it prices.
 * A wrong-signed dual on an inequality row is set to zero (any such vector bounds); the duals are then repaired by rows
 * where a reduced cost's sign against an infinite column bound is not proven, as an optimality cut's are (THE DUALS'
 * REPAIR BY ROWS); a free column takes the bounds the rows imply; every sum is enclosed and the bound is rounded
 * outward, as the cut builders' are. The model's columns are read with the bounds they carry when called (a pinned
 * column at its pinned value) and its integer marks are not read: the bound is the relaxation's, which bounds the
 * integer model too. Fails -- no bound from these duals -- where the repair settles nothing for a column or an
 * intermediate overflows. \p note says how many duals were zeroed and repaired (empty where none), or why it failed.
 */
pf_Status pf_ModelDualBound(
    const OsiSolverInterface&  model,
    const std::vector<double>& duals,
    double&                    bound,
    std::string&               note);

/**
 * The implied bounds of the free recourse columns (pf_RecourseColumn::impliedLower, ::impliedUpper): over the
 * system's rows in their >= form (an 'E' row both ways, an 'N' row not at all), the recourse columns' own bounds and
 * the coupling columns' DECLARED bounds (aligned with linkingNames; an empty vector or an infinite entry is no bound),
 * propagated through the rows (pf_ImpliedBounds.h). The declared bounds are the model's own, never an allocation's:
 * a bound implied over an applied allocation would hold at that allocation only. Returns the number of free columns given
 * a bound on at least one side.
 */
std::size_t pf_ImplyRecourseBounds(
    pf_LinkingSystem&          system,
    const std::vector<char>&   rowSense,
    const std::vector<double>& linkingLower,
    const std::vector<double>& linkingUpper);

/**
 * The first recourse column that is free and has no implied bound on either side, or recourseColumns.size() where
 * there is none. Such a column's term in an optimality cut is finite only where its reduced cost is exactly zero.
 */
std::size_t pf_RecourseColumnWithNoBound(const pf_LinkingSystem& system);

/**
 * Builds the pf_LinkingSystem for a subproblem from its own matrix: for each
 * row, the coefficients on the linking columns, and the row's rhs, both
 * normalized into >= form.
 *
 * This is where a <= row is negated, once, so that every downstream sign in
 * this file can assume the convention rather than re-deciding it.
 */
pf_Status pf_BuildLinkingSystem(
    const OsiSolverInterface&         solver,
    const std::vector<std::string>&   linkingNames,
    const std::map<std::string, int>& nameToColumn,
    pf_LinkingSystem&                 output,
    std::vector<char>&                rowSense);

#endif // PF_BENDERS_CUTS_H
