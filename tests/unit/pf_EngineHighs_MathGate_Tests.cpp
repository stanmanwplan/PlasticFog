//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// THE MATH GATE for HiGHS.
//
// This target calls HiGHS directly, without pf_Engine_Highs, and that is the
// whole point. HiGHS is the first non-Osi engine in this build, and the one
// thing no derivation can settle about a new solver is the ORIENTATION of the
// duals and rays it hands back: a cut built from a ray that is the wrong way
// round is still a cut, the master installs it, and the campaign converges to a
// confident wrong answer.
//
// docs/design/benders_cut_algebra.md is the contract. Its section 2 works a 2x2
// by hand, and tests/unit/pf_BendersCuts_Tests.cpp already proves Clp against
// those numbers. This file proves HiGHS against THE SAME numbers, and then
// against Clp's own extracted values, so the claim "HiGHS agrees with this
// build's convention" rests on two independent comparisons rather than on
// HiGHS's documentation.
//
// THE THREE CASES:
//
//   (a) the FEASIBLE allocation y=(1,1): primal, objective and row DUALS, each
//       hand-computed in the comments below, then required of HiGHS;
//   (b) the INFEASIBLE allocation y=(0,0): a Farkas ray must be obtainable, and
//       the feasibility cut it yields must equal BOTH the hand-computed cut and
//       the cut pf_BendersCuts derives from Clp's ray;
//   (c) a 2x2 MIP: the product's status map (pf_EngineHighsStatus.h), held to
//       its table as a total function over the HiGHS status enum and separately
//       reached for real on four statuses.
//
// WHAT IS MEASURED, AND WHY IT IS STATED AS A RESULT.
//
// HiGHS v1.15.1 returns row duals (3, 5, -0) and a dual ray (1, 1, 1) on this
// instance -- which is EXACTLY the memo's u* and r, with no sign flip needed.
// HiGHS's orientation already agrees with Clp's for >= rows in a minimization.
// That is a MEASUREMENT, not an assumption, and it is why the normalization
// below is an identity on this instance: the >= rows need nothing done to them.
// The rule is still applied rather than skipped, because a 'L' row genuinely
// does need the negation and a future model will carry one.
//
// A HAZARD FOUND WHILE MEASURING, recorded so nobody repeats it:
// Highs::getDualRay() fills num_row_ entries, but
// Highs::getDualUnboundednessDirection() fills num_col_ entries. Sizing the
// second buffer by the row count overruns the heap. This build uses getDualRay.

#include "pf_BendersCuts.h"
#include "pf_EngineHighsStatus.h"

#include <Highs.h>

#include <coin/OsiClpSolverInterface.hpp>
#include <coin/CoinPackedMatrix.hpp>
#include <coin/CoinPackedVector.hpp>

#include <cmath>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

namespace
{

int g_Failures = 0;
const double kTolerance = 1.0e-9;

void check(bool condition, const char* what)
{
    if (!condition)
    {
        std::printf("FAIL: %s\n", what);
        ++g_Failures;
    }
}

void checkNear(double actual, double expected, const char* what)
{
    if (!(std::fabs(actual - expected) <= kTolerance))
    {
        std::printf("FAIL: %s (expected %.12g, got %.12g)\n", what, expected, actual);
        ++g_Failures;
    }
}

double coefficientOf(const pf_Cut& cut, const std::string& name, bool& found)
{
    found = false;
    for (std::size_t i = 0U; i < cut.coeffs.size(); ++i)
    {
        if (cut.coeffs[i].name == name)
        {
            found = true;
            return cut.coeffs[i].value;
        }
    }
    return 0.0;
}

//*****************************************************************
//*  The memo's 2x2 -- docs/design/benders_cut_algebra.md s2       *
//*****************************************************************
//
//      min   3 x1 + 5 x2
//      row1:  x1        + 2 y1        >=  4
//      row2:       x2   +        1 y2 >=  3
//      row3: -x1 -  x2                >= -5     [x1 + x2 <= 5]
//
//           [ 1   0 ]        [ 2   0 ]       [  4 ]        [ 3 ]
//      A =  [ 0   1 ]   B =  [ 0   1 ]  b =  [  3 ]   d =  [ 5 ]
//           [-1  -1 ]        [ 0   0 ]       [ -5 ]
//
// Columns are ordered [x1, x2, y1, y2] in BOTH solvers, so a column-order
// mistake in either build shows up as a mismatch rather than cancelling out.

pf_LinkingSystem memoSystem()
{
    pf_LinkingSystem system;
    system.linkingNames.push_back("y1");
    system.linkingNames.push_back("y2");
    system.rows.push_back(std::vector<double>{ 2.0, 0.0 });  system.rowRhs.push_back(4.0);
    system.rows.push_back(std::vector<double>{ 0.0, 1.0 });  system.rowRhs.push_back(3.0);
    system.rows.push_back(std::vector<double>{ 0.0, 0.0 });  system.rowRhs.push_back(-5.0);
    return system;
}

pf_AllocationPayload allocationAt(double y1, double y2)
{
    pf_AllocationPayload allocation;
    allocation.values.push_back({ "y1", y1 });
    allocation.values.push_back({ "y2", y2 });
    return allocation;
}

/** The memo's 2x2 as a HighsLp, with y pinned by EQUAL BOUNDS. */
void buildMemoHighs(HighsLp& lp, double y1, double y2, bool integralRecourse)
{
    lp.num_col_ = 4;
    lp.num_row_ = 3;
    lp.sense_   = ObjSense::kMinimize;
    lp.offset_  = 0.0;
    lp.col_cost_  = { 3.0, 5.0, 0.0, 0.0 };

    // EQUAL BOUNDS on the linking columns -- the same device
    // pf_FixVariablesByAllocation() uses on the Osi side, so the two solvers
    // are being asked the identical question.
    lp.col_lower_ = { 0.0, 0.0, y1, y2 };
    lp.col_upper_ = { kHighsInf, kHighsInf, y1, y2 };

    // >= rows: lower = b, upper = +inf. This is the memo's convention, written
    // directly rather than translated, so no negation is in play here.
    lp.row_lower_ = {  4.0,  3.0, -5.0 };
    lp.row_upper_ = { kHighsInf, kHighsInf, kHighsInf };

    lp.a_matrix_.format_  = MatrixFormat::kRowwise;
    lp.a_matrix_.num_col_ = 4;
    lp.a_matrix_.num_row_ = 3;
    lp.a_matrix_.start_ = { 0, 2, 4, 6 };
    lp.a_matrix_.index_ = { 0, 2,  1, 3,  0, 1 };
    lp.a_matrix_.value_ = { 1.0, 2.0,  1.0, 1.0,  -1.0, -1.0 };

    if (integralRecourse)
    {
        lp.integrality_ = { HighsVarType::kInteger, HighsVarType::kInteger,
                            HighsVarType::kContinuous, HighsVarType::kContinuous };
    }
}

/** The memo's 2x2 in Clp, columns [x1, x2, y1, y2]. */
void buildMemoClp(OsiClpSolverInterface& solver, std::map<std::string, int>& nameToColumn)
{
    CoinPackedMatrix matrix(false, 0, 0);
    matrix.setDimensions(0, 4);
    { CoinPackedVector row; row.insert(0,  1.0); row.insert(2, 2.0); matrix.appendRow(row); }
    { CoinPackedVector row; row.insert(1,  1.0); row.insert(3, 1.0); matrix.appendRow(row); }
    { CoinPackedVector row; row.insert(0, -1.0); row.insert(1, -1.0); matrix.appendRow(row); }

    const double columnLower[4] = { 0.0, 0.0, 0.0, 0.0 };
    const double columnUpper[4] = { 1.0e30, 1.0e30, 1.0e30, 1.0e30 };
    const double objective[4]   = { 3.0, 5.0, 0.0, 0.0 };
    const double rowLower[3]    = { 4.0, 3.0, -5.0 };
    const double rowUpper[3]    = { 1.0e30, 1.0e30, 1.0e30 };

    solver.loadProblem(matrix, columnLower, columnUpper, objective, rowLower, rowUpper);
    solver.setObjSense(1.0);
    solver.messageHandler()->setLogLevel(0);

    nameToColumn.clear();
    nameToColumn["x1"] = 0; nameToColumn["x2"] = 1;
    nameToColumn["y1"] = 2; nameToColumn["y2"] = 3;
}

//*****************************************************************
//*  THE NORMALIZATION RULE                                       *
//*****************************************************************
//
// The rule this test applies to HiGHS output: orientByRowSense() and, for a
// ray, orientRayWholeSign() below.
//
//   1. a 'L' row is negated into >= form when the linking system is built, so
//      its multiplier is negated to match -- the step pf_BendersCuts applies to
//      Osi output (pf_FarkasRayFromSolver(), pf_RowDualsFromSolver()) and
//      pf_Engine_Highs to its own (orientByRowSense());
//   2. for a RAY only, the overall sign is set by requiring the >= rows'
//      multipliers to be non-negative -- flipped as a whole when the negative
//      part dominates. The product no longer takes this step: pf_Engine_Highs
//      leaves a ray's sign to the cut layer, which orients it by what it
//      certifies (pf_MakeOrientedFeasibilityCut() in pf_BendersCuts.cpp);
//   3. duals are NOT rescaled. Their scale is set by strong duality against
//      the reported recourse cost, unlike a ray's, which is free.
//
// pf_EngineHighs_Parity_Tests is what proves the adapter did not drift from
// step 1. MEASURED: on this all-'G' instance both steps are the identity for
// HiGHS.

void orientByRowSense(std::vector<double>& values, const std::vector<char>& rowSense)
{
    for (std::size_t i = 0U; i < values.size() && i < rowSense.size(); ++i)
    {
        if (rowSense[i] == 'L') values[i] = -values[i];
    }
}

void orientRayWholeSign(std::vector<double>& ray)
{
    double positivePart = 0.0;
    double negativePart = 0.0;
    for (std::size_t i = 0U; i < ray.size(); ++i)
    {
        if (ray[i] > 0.0) positivePart += ray[i];
        else negativePart -= ray[i];
    }
    if (negativePart > positivePart)
    {
        for (std::size_t i = 0U; i < ray.size(); ++i) ray[i] = -ray[i];
    }
}

//*****************************************************************
//*  The status mapping table                                       *
//*****************************************************************
//
// THE PRODUCT'S MAP, pf_EngineStatusFromHighs() (pf_EngineHighsStatus.h):
// pf_Engine_Highs reports every solve through it, and the table below holds it
// to the seam status each HiGHS status must map to, over the whole enum.
//
// THE RULE: a status is a PROOF only when HiGHS asserts a CERTIFIED outcome --
// an optimal solution (Optimal), an infeasibility (PrimalInfeasible) or an
// unboundedness (DualInfeasible, which the Benders LP master reads as a real
// outcome). Every limit (iteration, time, solution, objective bound/target,
// interrupt, memory) stops the search with the question still open,
// kUnboundedOrInfeasible is explicitly the solver declining to say which, and
// an empty model concludes nothing: all Unknown. An error or a not-yet-run
// model is NotSolved. A node's proofStatus word is read off the seam status by
// pf_EngineProofStatusFor() -- `proved` for Optimal alone -- and
// pf_SolverEngine_Tests holds that rule.

struct StatusRow
{
    HighsModelStatus highs;
    pf_EngineStatus  seam;
    const char*      what;
};

const StatusRow kStatusTable[] = {
    {HighsModelStatus::kOptimal, pf_EngineStatus::Optimal, "TABLE: Optimal -> Optimal"},
    {HighsModelStatus::kInfeasible, pf_EngineStatus::PrimalInfeasible, "TABLE: Infeasible -> PrimalInfeasible"},
    {HighsModelStatus::kUnbounded, pf_EngineStatus::DualInfeasible, "TABLE: Unbounded -> DualInfeasible"},
    {HighsModelStatus::kUnboundedOrInfeasible, pf_EngineStatus::Unknown,
     "TABLE: UnboundedOrInfeasible -> Unknown (the solver declines to say which)"},
    {HighsModelStatus::kObjectiveBound, pf_EngineStatus::Unknown, "TABLE: ObjectiveBound -> Unknown"},
    {HighsModelStatus::kObjectiveTarget, pf_EngineStatus::Unknown, "TABLE: ObjectiveTarget -> Unknown"},
    {HighsModelStatus::kTimeLimit, pf_EngineStatus::Unknown, "TABLE: TimeLimit -> Unknown"},
    {HighsModelStatus::kIterationLimit, pf_EngineStatus::Unknown, "TABLE: IterationLimit -> Unknown"},
    {HighsModelStatus::kSolutionLimit, pf_EngineStatus::Unknown, "TABLE: SolutionLimit -> Unknown"},
    {HighsModelStatus::kInterrupt, pf_EngineStatus::Unknown, "TABLE: Interrupt -> Unknown"},
    {HighsModelStatus::kMemoryLimit, pf_EngineStatus::Unknown, "TABLE: MemoryLimit -> Unknown"},
    {HighsModelStatus::kHighsInterrupt, pf_EngineStatus::Unknown, "TABLE: HighsInterrupt -> Unknown"},
    {HighsModelStatus::kUnknown, pf_EngineStatus::Unknown, "TABLE: Unknown -> Unknown"},
    {HighsModelStatus::kModelEmpty, pf_EngineStatus::Unknown, "TABLE: ModelEmpty -> Unknown"},
    {HighsModelStatus::kNotset, pf_EngineStatus::NotSolved, "TABLE: Notset -> NotSolved (nothing was concluded)"},
    {HighsModelStatus::kLoadError, pf_EngineStatus::NotSolved, "TABLE: LoadError -> NotSolved"},
    {HighsModelStatus::kModelError, pf_EngineStatus::NotSolved, "TABLE: ModelError -> NotSolved"},
    {HighsModelStatus::kPresolveError, pf_EngineStatus::NotSolved, "TABLE: PresolveError -> NotSolved"},
    {HighsModelStatus::kSolveError, pf_EngineStatus::NotSolved, "TABLE: SolveError -> NotSolved"},
    {HighsModelStatus::kPostsolveError, pf_EngineStatus::NotSolved, "TABLE: PostsolveError -> NotSolved"},
};

//*****************************************************************
//*  (a) CASE F -- the feasible allocation y = (1,1)               *
//*****************************************************************
//
// THE HAND ARITHMETIC (memo s2.1), reproduced so this file stands alone:
//
//   row1:  x1 >= 4 - 2(1) = 2
//   row2:  x2 >= 3 - 1(1) = 2
//   row3:  x1 + x2 <= 5
//
// Minimising 3x1 + 5x2 drives both to their lower bounds:
//
//   x1 = 2, x2 = 2,  x1 + x2 = 4 <= 5  ->  the capacity row is SLACK
//   objective = 3(2) + 5(2) = 6 + 10 = 16
//
// Duals. Row 3 is slack, so u3 = 0. The dual constraints A'u <= d are
//   column x1:  u1 - u3 <= 3  ->  u1 <= 3
//   column x2:  u2 - u3 <= 5  ->  u2 <= 5
// and max u'(b - B y-hat) with b - B y-hat = (2, 2, -5) pushes both to their
// bounds:
//
//   u* = (3, 5, 0)     check: 2(3) + 2(5) - 5(0) = 16 = primal  (strong duality)
//
// and the optimality cut is
//
//   (u*'B)_y1 = 3(2) + 5(0) + 0(0) = 6
//   (u*'B)_y2 = 3(0) + 5(1) + 0(0) = 5
//   u*'b      = 3(4) + 5(3) + 0(-5) = 12 + 15 + 0 = 27
//
//   OPTIMALITY CUT:  theta + 6 y1 + 5 y2 >= 27,  recourseCost 16

void testHighsFeasibleCaseMatchesHandArithmetic()
{
    Highs highs;
    highs.setOptionValue("output_flag", false);
    HighsLp lp;
    buildMemoHighs(lp, 1.0, 1.0, false);
    check(highs.passModel(lp) == HighsStatus::kOk, "HiGHS accepts the memo model");
    check(highs.run() == HighsStatus::kOk, "HiGHS solves the feasible allocation");

    check(highs.getModelStatus() == HighsModelStatus::kOptimal,
          "HiGHS proves the allocation (1,1) OPTIMAL, as the memo says");

    // THE HAND-COMPUTED OBJECTIVE.
    checkNear(highs.getObjectiveValue(), 16.0,
              "HiGHS objective at (1,1) is 16 (hand-computed)");

    const HighsSolution& solution = highs.getSolution();
    check(solution.value_valid, "HiGHS reports a valid primal");
    check(solution.dual_valid,  "HiGHS reports valid duals on an LP");

    // THE HAND-COMPUTED PRIMAL.
    check(solution.col_value.size() == 4U, "HiGHS returns four column values");
    if (solution.col_value.size() == 4U)
    {
        checkNear(solution.col_value[0], 2.0, "HiGHS primal x1 = 2 (hand-computed)");
        checkNear(solution.col_value[1], 2.0, "HiGHS primal x2 = 2 (hand-computed)");
        checkNear(solution.col_value[2], 1.0, "HiGHS holds y1 at its fixed bound 1");
        checkNear(solution.col_value[3], 1.0, "HiGHS holds y2 at its fixed bound 1");
    }

    // THE HAND-COMPUTED DUALS, under this build's normalization. All three rows
    // are 'G', so the rule is the identity here -- which is the measurement.
    std::vector<char> rowSense(3, 'G');
    std::vector<double> duals = solution.row_dual;
    check(duals.size() == 3U, "HiGHS returns one dual per row");
    orientByRowSense(duals, rowSense);

    if (duals.size() == 3U)
    {
        checkNear(duals[0], 3.0, "HiGHS row dual u1 = 3 (hand-computed)");
        checkNear(duals[1], 5.0, "HiGHS row dual u2 = 5 (hand-computed)");
        checkNear(duals[2], 0.0, "HiGHS row dual u3 = 0, the capacity row is slack");
    }

    // Strong duality, checked rather than assumed: u'(b - B y-hat) = 16.
    if (duals.size() == 3U)
    {
        const double dualObjective =
            duals[0] * (4.0 - 2.0) + duals[1] * (3.0 - 1.0) + duals[2] * (-5.0);
        checkNear(dualObjective, 16.0,
                  "HiGHS duals satisfy strong duality against the primal 16");
    }

    // AND THE CUT THEY BUILD -- the orientation assertion proper.
    const pf_LinkingSystem system = memoSystem();
    pf_CutPayload payload;
    check(static_cast<bool>(
              pf_MakeOptimalityCut(system, duals, highs.getObjectiveValue(), payload)),
          "HiGHS duals build an optimality cut");

    bool found = false;
    checkNear(coefficientOf(payload.cut, "pf_theta", found), 1.0,
              "HIGHS duals -> pf_theta at +1");
    check(found, "HIGHS duals -> the cut names pf_theta");
    checkNear(coefficientOf(payload.cut, "y1", found), 6.0,
              "HIGHS duals -> optimality cut coefficient on y1 is 6 (hand-computed)");
    checkNear(coefficientOf(payload.cut, "y2", found), 5.0,
              "HIGHS duals -> optimality cut coefficient on y2 is 5 (hand-computed)");
    checkNear(payload.cut.rhs, 27.0,
              "HIGHS duals -> optimality cut rhs is 27 (hand-computed)");

    const std::vector<double> yHat{ 1.0, 1.0 };
    check(pf_CheckOptimalityCutIdentity(payload, system, yHat, 1.0e-6),
          "HIGHS duals -> the cut reproduces the recourse cost 16 at its own allocation");
}

/** The same case through Clp, and the two engines' duals compared entry by entry. */
void testHighsAndClpAgreeOnTheDuals()
{
    // Clp, the naked Osi way -- the path pf_BendersCuts_Tests already proves.
    OsiClpSolverInterface solver;
    std::map<std::string, int> nameToColumn;
    buildMemoClp(solver, nameToColumn);

    pf_LinkingSystem system;
    std::vector<char> rowSense;
    check(static_cast<bool>(pf_BuildLinkingSystem(
              solver, std::vector<std::string>{ "y1", "y2" }, nameToColumn, system, rowSense)),
          "the linking system is built from the Clp model");
    check(rowSense.size() == 3U && rowSense[0] == 'G' && rowSense[1] == 'G'
              && rowSense[2] == 'G',
          "every row of the memo model is a 'G' row in Clp too");

    std::vector<pf_SavedColumnBound> saved;
    check(static_cast<bool>(pf_FixVariablesByAllocation(
              solver, allocationAt(1.0, 1.0), nameToColumn, saved)),
          "Clp fixes the allocation (1,1) by equal bounds");
    solver.initialSolve();
    check(solver.isProvenOptimal(), "Clp proves (1,1) optimal");

    std::vector<double> clpDuals;
    check(static_cast<bool>(pf_RowDualsFromSolver(solver, rowSense, clpDuals)),
          "Clp row duals are read through pf_RowDualsFromSolver");

    // HiGHS, normalized by the rule above.
    Highs highs;
    highs.setOptionValue("output_flag", false);
    HighsLp lp;
    buildMemoHighs(lp, 1.0, 1.0, false);
    highs.passModel(lp);
    highs.run();
    std::vector<double> highsDuals = highs.getSolution().row_dual;
    orientByRowSense(highsDuals, rowSense);

    check(highsDuals.size() == clpDuals.size(),
          "HiGHS and Clp report the same number of row duals");
    for (std::size_t i = 0U; i < clpDuals.size() && i < highsDuals.size(); ++i)
    {
        checkNear(highsDuals[i], clpDuals[i],
                  "ENGINE PARITY: a HiGHS row dual equals Clp's under the normalized convention");
    }

    checkNear(highs.getObjectiveValue(), solver.getObjValue(),
              "ENGINE PARITY: HiGHS and Clp agree on the recourse cost");

    check(static_cast<bool>(pf_RestoreColumnBounds(solver, saved)), "Clp bounds are restored");
}

//*****************************************************************
//*  (b) CASE I -- the infeasible allocation y = (0,0)             *
//*****************************************************************
//
// THE HAND ARITHMETIC (memo s2.2):
//
//   row1: x1 >= 4;  row2: x2 >= 3;  row3: x1 + x2 <= 5
//   x1 + x2 >= 7 > 5  ->  INFEASIBLE
//
// A Farkas ray needs r >= 0 and A'r <= 0:
//   column x1:  r1 - r3 <= 0        column x2:  r2 - r3 <= 0
// r = (1,1,1) satisfies both with equality and certifies infeasibility:
//   r'(b - B y-hat) = 1(4) + 1(3) + 1(-5) = 2 > 0
//
//   (r'B)_y1 = 1(2) + 1(0) + 1(0) = 2
//   (r'B)_y2 = 1(0) + 1(1) + 1(0) = 1
//   r'b      = 4 + 3 - 5 = 2
//
//   FEASIBILITY CUT:  2 y1 + 1 y2 >= 2,  violation at (0,0) = 2
//
// The capacity row's NEGATIVE rhs is what makes this discriminating: dropping
// row 3 would give r'b = 7 rather than 2 and would cut off the optimum.

void testHighsInfeasibleCaseYieldsTheHandComputedCut()
{
    Highs highs;
    highs.setOptionValue("output_flag", false);
    HighsLp lp;
    buildMemoHighs(lp, 0.0, 0.0, false);
    highs.passModel(lp);
    check(highs.run() == HighsStatus::kOk, "HiGHS runs on the infeasible allocation");

    check(highs.getModelStatus() == HighsModelStatus::kInfeasible,
          "HiGHS proves the allocation (0,0) INFEASIBLE, as the memo says");

    // THE QUESTION THE RESOURCE PATH'S FEASIBILITY CUTS DEPEND ON: is a ray obtainable at all?
    bool hasRay = false;
    std::vector<double> ray(3, 0.0);   // getDualRay fills num_row_ -- see the header hazard note
    const HighsStatus rayStatus = highs.getDualRay(hasRay, ray.data());
    check(rayStatus == HighsStatus::kOk, "HiGHS getDualRay() succeeds on an infeasible LP");
    check(hasRay, "HIGHS YIELDS A USABLE FARKAS RAY (the resource path's precondition)");

    if (!hasRay) return;

    std::vector<char> rowSense(3, 'G');
    orientByRowSense(ray, rowSense);
    orientRayWholeSign(ray);

    // Every entry must be non-negative once oriented: that IS the Farkas
    // certificate for this convention, and a mixed ray would mean the cut is
    // being built from something that does not certify this system.
    for (std::size_t i = 0U; i < ray.size(); ++i)
    {
        check(ray[i] >= -kTolerance,
              "the oriented HiGHS ray is non-negative on every >= row");
    }

    const pf_LinkingSystem system = memoSystem();
    pf_Cut highsCut;
    check(static_cast<bool>(pf_MakeFeasibilityCut(system, ray, highsCut)),
          "the HiGHS ray builds a feasibility cut");

    // THE HAND-COMPUTED CUT.
    bool found = false;
    checkNear(coefficientOf(highsCut, "y1", found), 2.0,
              "HIGHS ray -> feasibility cut coefficient on y1 is 2 (hand-computed)");
    checkNear(coefficientOf(highsCut, "y2", found), 1.0,
              "HIGHS ray -> feasibility cut coefficient on y2 is 1 (hand-computed)");
    checkNear(highsCut.rhs, 2.0, "HIGHS ray -> feasibility cut rhs is 2 (hand-computed)");

    // THE TWO-SIDED CHECK. A sign error breaks both at once, so asserting both
    // is what stops a reversed cut passing by agreeing with one of them.
    check(pf_CutSlackAt(highsCut, allocationAt(0.0, 0.0)) < 0.0,
          "HIGHS ray -> the cut CUTS OFF the infeasible (0,0)");
    check(pf_CutSlackAt(highsCut, allocationAt(1.0, 1.0)) >= 0.0,
          "HIGHS ray -> the cut ADMITS the feasible (1,1)");
    checkNear(pf_CutViolationAt(highsCut, allocationAt(0.0, 0.0)), 2.0,
              "HIGHS ray -> the violation at (0,0) is 2 (hand-computed)");

    //-------------------------------------------------------------
    // AND THE SAME CUT FROM CLP'S RAY, compared coefficient by
    // coefficient. This is "the SAME feasibility cut
    // pf_BendersCuts derives from the Clp ray".
    //-------------------------------------------------------------
    OsiClpSolverInterface solver;
    std::map<std::string, int> nameToColumn;
    buildMemoClp(solver, nameToColumn);

    pf_LinkingSystem clpSystem;
    std::vector<char> clpRowSense;
    check(static_cast<bool>(pf_BuildLinkingSystem(
              solver, std::vector<std::string>{ "y1", "y2" }, nameToColumn,
              clpSystem, clpRowSense)),
          "the infeasible case builds its linking system from Clp");

    std::vector<pf_SavedColumnBound> saved;
    check(static_cast<bool>(pf_FixVariablesByAllocation(
              solver, allocationAt(0.0, 0.0), nameToColumn, saved)),
          "Clp fixes the allocation (0,0)");
    solver.initialSolve();
    check(solver.isProvenPrimalInfeasible(), "Clp also proves (0,0) infeasible");

    std::vector<double> clpRay;
    check(static_cast<bool>(pf_FarkasRayFromSolver(solver, clpRowSense, clpRay)),
          "a Farkas ray is extracted from Clp");

    pf_Cut clpCut;
    check(static_cast<bool>(pf_MakeFeasibilityCut(clpSystem, clpRay, clpCut)),
          "the Clp ray builds a feasibility cut");

    check(highsCut.coeffs.size() == clpCut.coeffs.size(),
          "the two engines' cuts carry the same number of coefficients");
    check(highsCut.sense == clpCut.sense, "the two engines' cuts carry the same sense");
    checkNear(highsCut.rhs, clpCut.rhs, "ENGINE PARITY: the two engines' cut rhs agree");
    for (std::size_t j = 0U; j < clpCut.coeffs.size() && j < highsCut.coeffs.size(); ++j)
    {
        check(highsCut.coeffs[j].name == clpCut.coeffs[j].name,
              "ENGINE PARITY: the two engines' cuts name the same variable in the same slot");
        checkNear(highsCut.coeffs[j].value, clpCut.coeffs[j].value,
                  "ENGINE PARITY: the two engines' cut coefficients agree");
    }

    check(static_cast<bool>(pf_RestoreColumnBounds(solver, saved)), "Clp bounds are restored");
}

/**
 * A ray is defined only up to POSITIVE scaling, so a HiGHS ray scaled by any
 * positive factor must produce the identical row. Asserted because the
 * normalization that makes this true lives in pf_MakeFeasibilityCut, and an
 * engine that pre-scaled differently would still have to land here.
 */
void testHighsRayScaleInvariance()
{
    Highs highs;
    highs.setOptionValue("output_flag", false);
    HighsLp lp;
    buildMemoHighs(lp, 0.0, 0.0, false);
    highs.passModel(lp);
    highs.run();

    bool hasRay = false;
    std::vector<double> ray(3, 0.0);
    highs.getDualRay(hasRay, ray.data());
    if (!hasRay) { check(false, "the scale-invariance case needs a ray"); return; }

    std::vector<char> rowSense(3, 'G');
    orientByRowSense(ray, rowSense);
    orientRayWholeSign(ray);

    std::vector<double> scaled = ray;
    for (std::size_t i = 0U; i < scaled.size(); ++i) scaled[i] *= 7.5;

    const pf_LinkingSystem system = memoSystem();
    pf_Cut a, b;
    check(static_cast<bool>(pf_MakeFeasibilityCut(system, ray, a)), "the ray builds a cut");
    check(static_cast<bool>(pf_MakeFeasibilityCut(system, scaled, b)),
          "the 7.5x-scaled ray builds a cut");
    checkNear(b.rhs, a.rhs, "a positively scaled HiGHS ray yields the same rhs");
    for (std::size_t j = 0U; j < a.coeffs.size() && j < b.coeffs.size(); ++j)
    {
        checkNear(b.coeffs[j].value, a.coeffs[j].value,
                  "a positively scaled HiGHS ray yields the same coefficients");
    }
}

//*****************************************************************
//*  (c) the 2x2 MIP and the status mapping table                  *
//*****************************************************************

void testMipStatusMappingTable()
{
    // -------- the product's map as a TOTAL function, row by row --------
    // Deterministic and complete: it does not depend on reaching a status, and
    // every status of the enum, kMin to kMax, must have its row.
    const std::size_t rows = sizeof(kStatusTable) / sizeof(kStatusTable[0]);
    for (int value = static_cast<int>(HighsModelStatus::kMin); value <= static_cast<int>(HighsModelStatus::kMax);
         ++value)
    {
        const HighsModelStatus status = static_cast<HighsModelStatus>(value);
        const StatusRow* row = nullptr;
        for (std::size_t i = 0U; i < rows && row == nullptr; ++i)
        {
            if (kStatusTable[i].highs == status) row = &kStatusTable[i];
        }
        if (row == nullptr)
        {
            std::printf("FAIL: TABLE: HiGHS status %d has no row\n", value);
            ++g_Failures;
            continue;
        }
        check(pf_EngineStatusFromHighs(status) == row->seam, row->what);
    }

    // -------- and the statuses REACHED for real on 2x2 models --------------

    // OPTIMAL, integral recourse. x1, x2 are already integral at the LP
    // optimum, so the MIP objective is the LP's: 16, hand-computed.
    {
        Highs highs;
        highs.setOptionValue("output_flag", false);
        HighsLp lp;
        buildMemoHighs(lp, 1.0, 1.0, true);
        highs.passModel(lp);
        highs.run();
        check(highs.getModelStatus() == HighsModelStatus::kOptimal,
              "REACHED: the 2x2 MIP at (1,1) is Optimal");
        checkNear(highs.getObjectiveValue(), 16.0,
                  "the 2x2 MIP objective is 16 (hand-computed, integral at the LP optimum)");
        check(pf_EngineStatusFromHighs(highs.getModelStatus()) == pf_EngineStatus::Optimal,
              "REACHED: the optimal MIP maps to Optimal, a proof");

        // MIP duals are NOT to be trusted, and HiGHS says so itself. This is
        // the measured basis for caps().duals staying FALSE on a MIP solve --
        // the same rule benders_binding.md s7.2 states for Cbc in prose.
        check(!highs.getSolution().dual_valid,
              "MEASURED: HiGHS reports dual_valid=false on a MIP (b&b multipliers certify nothing)");
    }

    // INFEASIBLE.
    {
        Highs highs;
        highs.setOptionValue("output_flag", false);
        HighsLp lp;
        buildMemoHighs(lp, 0.0, 0.0, true);
        highs.passModel(lp);
        highs.run();
        check(highs.getModelStatus() == HighsModelStatus::kInfeasible,
              "REACHED: the 2x2 MIP at (0,0) is Infeasible");
        check(pf_EngineStatusFromHighs(highs.getModelStatus()) == pf_EngineStatus::PrimalInfeasible,
              "REACHED: the infeasible MIP maps to PrimalInfeasible, a proof");
    }

    // UNBOUNDED: min -x1 - x2 over x >= 0 with one redundant row.
    {
        Highs highs;
        highs.setOptionValue("output_flag", false);
        HighsLp lp;
        lp.num_col_ = 2; lp.num_row_ = 1; lp.sense_ = ObjSense::kMinimize;
        lp.col_cost_  = { -1.0, -1.0 };
        lp.col_lower_ = {  0.0,  0.0 };
        lp.col_upper_ = { kHighsInf, kHighsInf };
        lp.row_lower_ = { 0.0 };
        lp.row_upper_ = { kHighsInf };
        lp.a_matrix_.format_ = MatrixFormat::kRowwise;
        lp.a_matrix_.num_col_ = 2; lp.a_matrix_.num_row_ = 1;
        lp.a_matrix_.start_ = { 0, 2 };
        lp.a_matrix_.index_ = { 0, 1 };
        lp.a_matrix_.value_ = { 1.0, 1.0 };
        highs.passModel(lp);
        highs.run();
        check(highs.getModelStatus() == HighsModelStatus::kUnbounded,
              "REACHED: an unbounded 2-column LP is Unbounded");
        check(pf_EngineStatusFromHighs(highs.getModelStatus()) == pf_EngineStatus::DualInfeasible,
              "REACHED: the unbounded LP maps to DualInfeasible, a proof");
    }

    // ITERATION LIMIT -> unproven. A limit of ZERO is deterministic: the
    // simplex cannot take even one step, so this never races a clock.
    {
        Highs highs;
        highs.setOptionValue("output_flag", false);
        highs.setOptionValue("presolve", "off");
        highs.setOptionValue("simplex_iteration_limit", HighsInt{ 0 });
        HighsLp lp;
        buildMemoHighs(lp, 1.0, 1.0, false);
        highs.passModel(lp);
        highs.run();
        check(highs.getModelStatus() == HighsModelStatus::kIterationLimit,
              "REACHED: a zero iteration limit stops at IterationLimit");
        check(pf_EngineStatusFromHighs(highs.getModelStatus()) == pf_EngineStatus::Unknown,
              "REACHED: an iteration-limited solve maps to Unknown, no proof");
    }

    // TIME LIMIT -> unproven. Asserted WITHOUT racing the clock: whichever of
    // the two outcomes a loaded machine produces, the mapping must be right.
    // The table entry above is what pins kTimeLimit itself.
    {
        Highs highs;
        highs.setOptionValue("output_flag", false);
        highs.setOptionValue("time_limit", 1.0e-9);
        HighsLp lp;
        buildMemoHighs(lp, 1.0, 1.0, false);
        highs.passModel(lp);
        highs.run();
        const HighsModelStatus status = highs.getModelStatus();
        check(status == HighsModelStatus::kTimeLimit || status == HighsModelStatus::kOptimal,
              "REACHED: a 1e-9 time limit yields either TimeLimit or a completed Optimal");
        if (status == HighsModelStatus::kTimeLimit)
        {
            check(pf_EngineStatusFromHighs(status) == pf_EngineStatus::Unknown,
                  "REACHED: a time-limited solve maps to Unknown, no proof");
        }
    }
}

} // namespace

int main()
{
    std::printf("pf_EngineHighs_MathGate_Tests -- HiGHS against "
                "docs/design/benders_cut_algebra.md\n");

    testHighsFeasibleCaseMatchesHandArithmetic();
    testHighsAndClpAgreeOnTheDuals();
    testHighsInfeasibleCaseYieldsTheHandComputedCut();
    testHighsRayScaleInvariance();
    testMipStatusMappingTable();

    if (g_Failures == 0)
    {
        std::printf("PASS  the HiGHS math gate: duals, Farkas ray and status mapping "
                    "all match the hand arithmetic and Clp\n");
        return 0;
    }
    std::printf("FAIL  %d assertion(s) in the HiGHS math gate\n", g_Failures);
    return 1;
}
