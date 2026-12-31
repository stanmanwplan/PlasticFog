//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// THE MATH GATE for the resource-directed binding.
//
// Every number asserted below is computed by hand in
// docs/design/benders_cut_algebra.md, independently of pf_BendersCuts.cpp
// itself. The instance is chosen so that a sign error in either cut family
// FAILS these assertions rather than restating them:
//
//   * the feasibility cut is checked on BOTH sides -- it must cut off the
//     infeasible allocation (0,0) AND admit the feasible one (1,1). Negating
//     the coefficients reverses both at once, so a sign error cannot pass by
//     agreeing with one of them;
//   * the optimality cut's two linking coefficients are 6 and 5 -- different,
//     so a transposition fails -- and its rhs is 27 while the recourse cost is
//     16, so confusing the two fails;
//   * the capacity row carries a NEGATIVE rhs of -5, so an implementation that
//     dropped a row would compute r'b = 7 rather than 2 and would cut off the
//     optimum.
//
// The last case runs the same 2x2 through OsiClpSolverInterface, because the
// ORIENTATION of a solver's rays and duals is the one thing no derivation can
// settle -- it has to be measured against a hand computation.

#include "pf_BendersCuts.h"
#include "pf_ExactSum.h"

#include <coin/OsiClpSolverInterface.hpp>
#include <coin/CoinPackedMatrix.hpp>
#include <coin/CoinPackedVector.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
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
//  The memo's 2x2, as plain data.
//
//      min   3 x1 + 5 x2
//      row1:  x1        + 2 y1        >=  4
//      row2:       x2   +        1 y2 >=  3
//      row3: -x1 -  x2                >= -5     [x1 + x2 <= 5]
//*****************************************************************

pf_LinkingSystem memoSystem()
{
    pf_LinkingSystem system;
    system.linkingNames.push_back("y1");
    system.linkingNames.push_back("y2");

    // B, row-major, and b.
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

//*****************************************************************
//  CASE I -- the infeasible allocation (0,0), ray r = (1,1,1)
//*****************************************************************

void testFeasibilityCutMatchesHandArithmetic()
{
    const pf_LinkingSystem system = memoSystem();
    const std::vector<double> ray{ 1.0, 1.0, 1.0 };

    pf_Cut cut;
    check(static_cast<bool>(pf_MakeFeasibilityCut(system, ray, cut)),
          "the feasibility cut is built");
    check(cut.sense == ">=", "the feasibility cut is a >= row");

    bool found = false;
    // r'B: y1 -> 1(2)+1(0)+1(0) = 2 ; y2 -> 1(0)+1(1)+1(0) = 1
    checkNear(coefficientOf(cut, "y1", found), 2.0, "feasibility cut coefficient on y1 is 2");
    check(found, "the feasibility cut names y1");
    checkNear(coefficientOf(cut, "y2", found), 1.0, "feasibility cut coefficient on y2 is 1");
    check(found, "the feasibility cut names y2");

    // r'b: 1(4) + 1(3) + 1(-5) = 2. The -5 is what a dropped capacity row
    // would lose, turning this into 7 and cutting off the optimum.
    checkNear(cut.rhs, 2.0, "feasibility cut rhs is 2 (the capacity row's -5 is included)");

    coefficientOf(cut, "pf_theta", found);
    check(!found, "a feasibility cut carries NO pf_theta term");
}

void testFeasibilityCutIsTwoSided()
{
    const pf_LinkingSystem system = memoSystem();
    const std::vector<double> ray{ 1.0, 1.0, 1.0 };
    pf_Cut cut;
    check(static_cast<bool>(pf_MakeFeasibilityCut(system, ray, cut)),
          "the two-sided feasibility cut is built");

    // (0,0) is INFEASIBLE and must be cut off: activity 0 < rhs 2.
    const double slackAtOrigin = pf_CutSlackAt(cut, allocationAt(0.0, 0.0));
    check(slackAtOrigin < 0.0, "the feasibility cut CUTS OFF the infeasible allocation (0,0)");
    checkNear(pf_CutViolationAt(cut, allocationAt(0.0, 0.0)), 2.0,
              "the violation at (0,0) is 2");

    // (1,1) is FEASIBLE and must survive: activity 2+1 = 3 >= rhs 2.
    const double slackAtOne = pf_CutSlackAt(cut, allocationAt(1.0, 1.0));
    check(slackAtOne >= 0.0, "the feasibility cut ADMITS the feasible allocation (1,1)");
    checkNear(slackAtOne, 1.0, "the slack at (1,1) is 1");

    // The pair is the point: negating the coefficients reverses BOTH of the
    // above at once, so no sign error can satisfy one of them by luck.
}

void testRayScaleInvariance()
{
    const pf_LinkingSystem system = memoSystem();
    pf_Cut fromUnit;
    pf_Cut fromScaled;
    check(static_cast<bool>(
              pf_MakeFeasibilityCut(system, std::vector<double>{ 1.0, 1.0, 1.0 }, fromUnit)),
          "a unit ray builds a cut");
    check(static_cast<bool>(
              pf_MakeFeasibilityCut(system, std::vector<double>{ 2.0, 2.0, 2.0 }, fromScaled)),
          "a doubled ray builds a cut");

    bool found = false;
    checkNear(coefficientOf(fromScaled, "y1", found), coefficientOf(fromUnit, "y1", found),
              "a positively scaled ray yields the same y1 coefficient");
    checkNear(coefficientOf(fromScaled, "y2", found), coefficientOf(fromUnit, "y2", found),
              "a positively scaled ray yields the same y2 coefficient");
    checkNear(fromScaled.rhs, fromUnit.rhs, "a positively scaled ray yields the same rhs");
}

void testDegenerateRayIsRefused()
{
    const pf_LinkingSystem system = memoSystem();
    pf_Cut cut;
    check(!pf_MakeFeasibilityCut(system, std::vector<double>{ 0.0, 0.0, 0.0 }, cut),
          "an all-zero ray is REFUSED rather than yielding the vacuous row 0 >= 0");
    check(!pf_MakeFeasibilityCut(system, std::vector<double>{ 1.0, 1.0 }, cut),
          "a ray of the wrong length is refused");
}

//*****************************************************************
//  CASE F -- the feasible allocation (1,1), duals u* = (3,5,0)
//*****************************************************************

void testOptimalityCutMatchesHandArithmetic()
{
    const pf_LinkingSystem system = memoSystem();
    const std::vector<double> duals{ 3.0, 5.0, 0.0 };
    const double recourseCost = 16.0;   // 3(2) + 5(2)

    pf_CutPayload payload;
    check(static_cast<bool>(pf_MakeOptimalityCut(system, duals, recourseCost, payload)),
          "the optimality cut is built");
    check(payload.kind == pf_CutKind::Optimality, "the optimality family is stamped");
    check(payload.cut.sense == ">=", "the optimality cut is a >= row");

    bool found = false;
    checkNear(coefficientOf(payload.cut, "pf_theta", found), 1.0,
              "the optimality cut carries pf_theta at +1");
    check(found, "the optimality cut names pf_theta");

    // u*'B: y1 -> 3(2)+5(0)+0(0) = 6 ; y2 -> 3(0)+5(1)+0(0) = 5.
    // 6 != 5, so a transposition of the two linking columns fails here.
    checkNear(coefficientOf(payload.cut, "y1", found), 6.0,
              "optimality cut coefficient on y1 is 6");
    checkNear(coefficientOf(payload.cut, "y2", found), 5.0,
              "optimality cut coefficient on y2 is 5");

    // u*'b = 3(4) + 5(3) + 0(-5) = 27. Distinct from the recourse cost of 16,
    // so confusing the two fails here.
    checkNear(payload.cut.rhs, 27.0, "optimality cut rhs is 27");
    check(payload.hasRecourseCost, "the optimality cut carries a recourse cost");
    checkNear(payload.recourseCost, 16.0, "the recourse cost is 16, NOT the rhs");
}

void testOptimalityCutIdentity()
{
    // The memo's first identity: the cut evaluated at the allocation that produced it
    // must reproduce the recourse cost. theta >= 27 - 6(1) - 5(1) = 16.
    const pf_LinkingSystem system = memoSystem();
    pf_CutPayload payload;
    check(static_cast<bool>(
              pf_MakeOptimalityCut(system, std::vector<double>{ 3.0, 5.0, 0.0 }, 16.0, payload)),
          "the identity-case cut is built");

    const std::vector<double> yHat{ 1.0, 1.0 };
    check(pf_CheckOptimalityCutIdentity(payload, system, yHat, kTolerance),
          "the optimality cut evaluated at (1,1) reproduces the recourse cost 16");

    // Stated the other way round, from the row itself: the linking activity
    // at (1,1) is 6(1) + 5(1) = 11, so the row theta + 11 >= 27 bounds the
    // epigraph variable below by 27 - 11 = 16 -- the recourse cost. That
    // subtraction IS the identity, read off the cut rather than recomputed.
    const double activityAtYHat =
        pf_CutSlackAt(payload.cut, allocationAt(1.0, 1.0)) + payload.cut.rhs;
    checkNear(activityAtYHat, 11.0, "the cut's linking activity at (1,1) is 6 + 5 = 11");
    checkNear(payload.cut.rhs - activityAtYHat, 16.0,
              "the epigraph bound implied at (1,1) is the recourse cost 16");

    // And the identity FAILS when the recourse cost is wrong -- which is what
    // makes it a check rather than a tautology.
    pf_CutPayload wrong = payload;
    wrong.recourseCost = 15.0;
    check(!pf_CheckOptimalityCutIdentity(wrong, system, yHat, kTolerance),
          "the identity REJECTS a cut whose recourse cost does not match its own row");
}

//*****************************************************************
//  The solver orientation, measured.
//*****************************************************************

/**
 * Builds the memo's 2x2 in Clp with columns [x1, x2, y1, y2].
 *
 * Rows are written exactly as the memo writes them, in >= form, so that the
 * row senses Osi reports are 'G' throughout and the linking system built from
 * the model must reproduce memoSystem() entry for entry.
 */
void buildMemoModel(OsiClpSolverInterface& solver, std::map<std::string, int>& nameToColumn)
{
    CoinPackedMatrix matrix(false, 0, 0);
    matrix.setDimensions(0, 4);

    // row1:  1 x1            + 2 y1        >= 4
    {
        CoinPackedVector row;
        row.insert(0, 1.0);
        row.insert(2, 2.0);
        matrix.appendRow(row);
    }
    // row2:        1 x2      +        1 y2 >= 3
    {
        CoinPackedVector row;
        row.insert(1, 1.0);
        row.insert(3, 1.0);
        matrix.appendRow(row);
    }
    // row3: -1 x1 - 1 x2                   >= -5
    {
        CoinPackedVector row;
        row.insert(0, -1.0);
        row.insert(1, -1.0);
        matrix.appendRow(row);
    }

    const double columnLower[4] = { 0.0, 0.0, 0.0, 0.0 };
    const double columnUpper[4] = { 1.0e30, 1.0e30, 1.0e30, 1.0e30 };
    const double objective[4]   = { 3.0, 5.0, 0.0, 0.0 };
    const double rowLower[3]    = { 4.0, 3.0, -5.0 };
    const double rowUpper[3]    = { 1.0e30, 1.0e30, 1.0e30 };

    solver.loadProblem(matrix, columnLower, columnUpper, objective, rowLower, rowUpper);
    solver.setObjSense(1.0);   // minimize
    solver.messageHandler()->setLogLevel(0);

    nameToColumn.clear();
    nameToColumn["x1"] = 0;
    nameToColumn["x2"] = 1;
    nameToColumn["y1"] = 2;
    nameToColumn["y2"] = 3;
}

void testLinkingSystemBuiltFromTheModelMatchesTheMemo()
{
    OsiClpSolverInterface solver;
    std::map<std::string, int> nameToColumn;
    buildMemoModel(solver, nameToColumn);

    std::vector<std::string> linkingNames;
    linkingNames.push_back("y1");
    linkingNames.push_back("y2");

    pf_LinkingSystem built;
    std::vector<char> rowSense;
    check(static_cast<bool>(
              pf_BuildLinkingSystem(solver, linkingNames, nameToColumn, built, rowSense)),
          "the linking system is built from the model's own matrix");

    const pf_LinkingSystem expected = memoSystem();
    check(built.rowCount() == expected.rowCount(), "the built system has three rows");
    check(rowSense.size() == 3U && rowSense[0] == 'G' && rowSense[1] == 'G' && rowSense[2] == 'G',
          "every row of the memo model is a >= row");
    for (std::size_t i = 0U; i < expected.rowCount() && i < built.rowCount(); ++i)
    {
        checkNear(built.rowRhs[i], expected.rowRhs[i], "a built rhs matches the memo's b");
        for (std::size_t j = 0U; j < expected.linkingCount(); ++j)
        {
            checkNear(built.rows[i][j], expected.rows[i][j],
                      "a built coefficient matches the memo's B");
        }
    }
}

void testInfeasibleAllocationThroughTheSolver()
{
    OsiClpSolverInterface solver;
    std::map<std::string, int> nameToColumn;
    buildMemoModel(solver, nameToColumn);

    std::vector<std::string> linkingNames;
    linkingNames.push_back("y1");
    linkingNames.push_back("y2");
    pf_LinkingSystem system;
    std::vector<char> rowSense;
    check(static_cast<bool>(
              pf_BuildLinkingSystem(solver, linkingNames, nameToColumn, system, rowSense)),
          "the infeasible case builds its linking system");

    std::vector<pf_SavedColumnBound> saved;
    check(static_cast<bool>(pf_FixVariablesByAllocation(
              solver, allocationAt(0.0, 0.0), nameToColumn, saved)),
          "the allocation (0,0) is fixed by equal bounds");

    solver.initialSolve();
    check(solver.isProvenPrimalInfeasible(),
          "the allocation (0,0) makes the recourse INFEASIBLE, as the memo says");

    std::vector<double> ray;
    const pf_Status extracted = pf_FarkasRayFromSolver(solver, rowSense, ray);
    check(static_cast<bool>(extracted), "a Farkas ray is extracted from the infeasible solve");

    if (extracted)
    {
        pf_Cut cut;
        check(static_cast<bool>(pf_MakeFeasibilityCut(system, ray, cut)),
              "the solver's ray builds a feasibility cut");

        // THE ORIENTATION ASSERTION. These are the memo's hand-computed
        // numbers; reaching them from Clp's own ray is what proves this
        // build's convention against the solver's. The ray's weights on x1 and
        // x2 cancel, 1 - 1, and the exact sum proves them zero: the support is
        // zero and the cut is the hand-computed one BIT FOR BIT.
        bool found = false;
        check(coefficientOf(cut, "y1", found) == 2.0 && found,
              "SOLVER ray -> feasibility cut coefficient on y1 is 2 (hand-computed), bit for bit");
        check(coefficientOf(cut, "y2", found) == 1.0 && found,
              "SOLVER ray -> feasibility cut coefficient on y2 is 1 (hand-computed), bit for bit");
        check(cut.rhs == 2.0, "SOLVER ray -> feasibility cut rhs is 2 (hand-computed), bit for bit");

        check(pf_CutSlackAt(cut, allocationAt(0.0, 0.0)) < 0.0,
              "SOLVER ray -> the cut cuts off (0,0)");
        check(pf_CutSlackAt(cut, allocationAt(1.0, 1.0)) >= 0.0,
              "SOLVER ray -> the cut admits (1,1)");

        // And the child's certified path takes it AS DELIVERED: nothing is constructed.
        pf_Cut certified;
        pf_RayOrientation orientation;
        check(static_cast<bool>(pf_MakeCertifiedFeasibilityCut(
                  solver, system, ray, rowSense, allocationAt(0.0, 0.0), certified, orientation))
                  && orientation.certifies && !orientation.constructed && !orientation.negated,
              "the certified builder takes Clp's ray as delivered");
        bool same = certified.rhs == cut.rhs && certified.coeffs.size() == cut.coeffs.size();
        for (std::size_t j = 0U; same && j < cut.coeffs.size(); ++j) same = certified.coeffs[j].value == cut.coeffs[j].value;
        check(same, "and its cut is the same row, bit for bit");
    }

    check(static_cast<bool>(pf_RestoreColumnBounds(solver, saved)), "bounds are restored");
}

void testFeasibleAllocationThroughTheSolver()
{
    OsiClpSolverInterface solver;
    std::map<std::string, int> nameToColumn;
    buildMemoModel(solver, nameToColumn);

    std::vector<std::string> linkingNames;
    linkingNames.push_back("y1");
    linkingNames.push_back("y2");
    pf_LinkingSystem system;
    std::vector<char> rowSense;
    check(static_cast<bool>(
              pf_BuildLinkingSystem(solver, linkingNames, nameToColumn, system, rowSense)),
          "the feasible case builds its linking system");

    std::vector<pf_SavedColumnBound> saved;
    check(static_cast<bool>(pf_FixVariablesByAllocation(
              solver, allocationAt(1.0, 1.0), nameToColumn, saved)),
          "the allocation (1,1) is fixed by equal bounds");

    solver.initialSolve();
    check(solver.isProvenOptimal(), "the allocation (1,1) admits a recourse, as the memo says");
    checkNear(solver.getObjValue(), 16.0, "the recourse cost at (1,1) is 16 (hand-computed)");

    std::vector<double> duals;
    const pf_Status read = pf_RowDualsFromSolver(solver, rowSense, duals);
    check(static_cast<bool>(read), "row duals are read from the optimal solve");

    if (read)
    {
        pf_CutPayload payload;
        check(static_cast<bool>(
                  pf_MakeOptimalityCut(system, duals, solver.getObjValue(), payload)),
              "the solver's duals build an optimality cut");

        bool found = false;
        checkNear(coefficientOf(payload.cut, "pf_theta", found), 1.0,
                  "SOLVER duals -> pf_theta at +1");
        checkNear(coefficientOf(payload.cut, "y1", found), 6.0,
                  "SOLVER duals -> optimality cut coefficient on y1 is 6 (hand-computed)");
        checkNear(coefficientOf(payload.cut, "y2", found), 5.0,
                  "SOLVER duals -> optimality cut coefficient on y2 is 5 (hand-computed)");
        checkNear(payload.cut.rhs, 27.0,
                  "SOLVER duals -> optimality cut rhs is 27 (hand-computed)");

        const std::vector<double> yHat{ 1.0, 1.0 };
        check(pf_CheckOptimalityCutIdentity(payload, system, yHat, 1.0e-6),
              "SOLVER duals -> the cut reproduces the recourse cost at its own allocation");
    }

    check(static_cast<bool>(pf_RestoreColumnBounds(solver, saved)), "bounds are restored");
}

void testBoundRestoration()
{
    OsiClpSolverInterface solver;
    std::map<std::string, int> nameToColumn;
    buildMemoModel(solver, nameToColumn);

    const std::vector<double> lowerBefore(solver.getColLower(), solver.getColLower() + 4);
    const std::vector<double> upperBefore(solver.getColUpper(), solver.getColUpper() + 4);

    std::vector<pf_SavedColumnBound> saved;
    check(static_cast<bool>(pf_FixVariablesByAllocation(
              solver, allocationAt(1.0, 1.0), nameToColumn, saved)),
          "an allocation is applied before restoration is checked");
    check(saved.size() == 2U, "exactly the two linking columns were saved");
    check(static_cast<bool>(pf_RestoreColumnBounds(solver, saved)), "the bounds are restored");

    for (int column = 0; column < 4; ++column)
    {
        checkNear(solver.getColLower()[column], lowerBefore[column],
                  "a restored lower bound matches what it replaced");
        checkNear(solver.getColUpper()[column], upperBefore[column],
                  "a restored upper bound matches what it replaced");
    }
}

void testUnknownAllocationNameIsRefused()
{
    OsiClpSolverInterface solver;
    std::map<std::string, int> nameToColumn;
    buildMemoModel(solver, nameToColumn);

    pf_AllocationPayload stranger;
    stranger.values.push_back({ "y1", 1.0 });
    stranger.values.push_back({ "y_not_in_this_model", 1.0 });

    std::vector<pf_SavedColumnBound> saved;
    check(!pf_FixVariablesByAllocation(solver, stranger, nameToColumn, saved),
          "an allocation naming a variable this model lacks is REFUSED, not skipped");

    // And the refusal must leave nothing half-applied: y1's bounds are back.
    checkNear(solver.getColLower()[2], 0.0, "a refused allocation left no column fixed");
}

//*****************************************************************
//  The child's floor: Z52's arithmetic on the same leaves
//  pf_DeepCheck_Tests pins it on (testTheThetaFloorArithmetic).
//*****************************************************************

void testRecourseFloorIsZ52sArithmetic()
{
    const double inf = std::numeric_limits<double>::infinity();
    std::string unbounded;

    // neg-ben leaf A: min -3 xa1 - 6 xa2, every column [0, inf): none (xa1).
    const std::vector<std::string> negNames{ "xa1", "xa2", "g1", "g2" };
    const double negBen = pf_ObjectiveFloorOverBounds(
        negNames, { -3.0, -6.0, 0.0, 0.0 }, { 0.0, 0.0, 0.0, 0.0 }, { inf, inf, inf, inf }, 0.0, unbounded);
    check(negBen == -inf, "neg-ben leaf A has no provable floor");
    check(unbounded == "xa1", "the unbounded negative direction is named (xa1)");

    // neg-ben-bounded leaf A: xa1, xa2 <= 5 -> -3(5) - 6(5) = -45.
    checkNear(pf_ObjectiveFloorOverBounds(
                  negNames, { -3.0, -6.0, 0.0, 0.0 }, { 0.0, 0.0, 0.0, 0.0 }, { 5.0, 5.0, inf, inf }, 0.0, unbounded),
              -45.0, "neg-ben-bounded leaf A's floor is -45");
    check(unbounded.empty(), "a finite floor names no column");

    // xxr1 leaf A: min xa over [0, inf) -> 0.
    checkNear(pf_ObjectiveFloorOverBounds(
                  { "xa", "ga" }, { 1.0, 0.0 }, { 0.0, 0.0 }, { inf, inf }, 0.0, unbounded),
              0.0, "xxr1 leaf A's floor is 0");

    // const-ben-leaf leaf A: Zimpl's constant 10 is the column __ObjO@4 pinned
    // at 1 with cost 10 (FX 1), so c*lb carries it: 0 + 0 + 10 = 10. Osi's
    // 1e30 is infinite here as CoinMpsIO's is.
    checkNear(pf_ObjectiveFloorOverBounds(
                  { "xa1", "xa2", "g1", "g2", "__ObjO@4" }, { 3.0, 6.0, 0.0, 0.0, 10.0 },
                  { 0.0, 0.0, 0.0, 0.0, 1.0 }, { 1.0e30, 1.0e30, 1.0e30, 1.0e30, 1.0 }, 0.0, unbounded),
              10.0, "a leaf's objective constant (a fixed column) is in its floor");

    // The same, read off a solver's model: the memo 2x2 (3 x1 + 5 x2 over
    // nonnegative columns) proves 0.
    OsiClpSolverInterface solver;
    std::map<std::string, int> nameToColumn;
    buildMemoModel(solver, nameToColumn);
    checkNear(pf_ModelObjectiveFloor(solver, nameToColumn, unbounded), 0.0,
              "the memo model's floor, read off the solver, is 0");
    solver.setObjCoeff(0, -3.0);
    check(pf_ModelObjectiveFloor(solver, nameToColumn, unbounded) == -inf && unbounded == "x1",
          "a negative cost on an unbounded column, read off the solver, is none (x1)");

    // On the wire: a number, null for none (with its column), absent unknown.
    pf_CutPayload payload;
    payload.kind = pf_CutKind::Feasibility;
    payload.cut.rhs = 1.0;
    payload.cut.coeffs.push_back({ "y1", 1.0 });
    pf_CutPayload parsed;
    check(static_cast<bool>(pf_CutPayload::parse(payload.serialize(), parsed)) && !parsed.hasRecourseFloor,
          "a payload without the field reads as unknown");
    pf_StampRecourseFloor(payload, -45.0, "");
    check(static_cast<bool>(pf_CutPayload::parse(payload.serialize(), parsed))
              && parsed.hasRecourseFloor && parsed.recourseFloor == -45.0,
          "a finite floor travels as a number");
    pf_StampRecourseFloor(payload, -inf, "xa1");
    check(payload.serialize().find("\"recourseFloor\":null") != std::string::npos,
          "no floor travels as null");
    check(static_cast<bool>(pf_CutPayload::parse(payload.serialize(), parsed))
              && parsed.hasRecourseFloor && parsed.recourseFloor == -inf
              && parsed.recourseFloorUnboundedColumn == "xa1",
          "null reads back as -infinity with its column");
}

//*****************************************************************
//  The identity carries the constant and is relative.
//*****************************************************************

void testTheIdentityCarriesTheObjectiveConstant()
{
    // The memo 2x2 plus Zimpl's constant: a fifth column, in no row, pinned at
    // 1 with cost 10 (`minimize 10 + 3 x1 + 5 x2`). At (1,1) the engine's
    // objective is 16 + 10 = 26; the row duals are still (3,5,0), so u'b is
    // still 27, and the cut must carry the 10 for the identity 37 - 11 = 26.
    OsiClpSolverInterface solver;
    std::map<std::string, int> nameToColumn;
    buildMemoModel(solver, nameToColumn);
    CoinPackedVector empty;
    solver.addCol(empty, 1.0, 1.0, 10.0);
    nameToColumn["__ObjO@4"] = 4;

    const std::vector<std::string> linkingNames{ "y1", "y2" };
    pf_LinkingSystem system;
    std::vector<char> rowSense;
    check(static_cast<bool>(pf_BuildLinkingSystem(solver, linkingNames, nameToColumn, system, rowSense)),
          "the linking system of a model with a constant is built");
    checkNear(system.objectiveConstant, 10.0, "the system carries the objective constant 10");

    std::vector<pf_SavedColumnBound> saved;
    pf_FixVariablesByAllocation(solver, allocationAt(1.0, 1.0), nameToColumn, saved);
    solver.initialSolve();
    checkNear(solver.getObjValue(), 26.0, "the engine's objective at (1,1) carries the constant (26)");

    std::vector<double> duals;
    check(static_cast<bool>(pf_RowDualsFromSolver(solver, rowSense, duals)), "duals are read");
    pf_CutPayload payload;
    check(static_cast<bool>(pf_MakeOptimalityCut(system, duals, solver.getObjValue(), payload)),
          "the cut is built");
    checkNear(payload.cut.rhs, 37.0, "the cut's constant term is u'b + 10 = 37");
    check(pf_CheckOptimalityCutIdentity(payload, system, std::vector<double>{ 1.0, 1.0 }, 1.0e-6),
          "the identity holds with the constant (37 - 11 = 26)");

    // Without the constant the same cut fails the identity: 27 - 11 = 16.
    pf_LinkingSystem withoutConstant = system;
    withoutConstant.objectiveConstant = 0.0;
    pf_CutPayload dropped;
    pf_MakeOptimalityCut(withoutConstant, duals, solver.getObjValue(), dropped);
    check(!pf_CheckOptimalityCutIdentity(dropped, withoutConstant, std::vector<double>{ 1.0, 1.0 }, 1.0e-6),
          "a cut that drops the constant fails the identity");
    pf_RestoreColumnBounds(solver, saved);
}

void testTheIdentityIsRelative()
{
    // theta + y >= 1e7: at y-hat = 0 the implied recourse is 1e7.
    pf_LinkingSystem system;
    system.linkingNames.push_back("y");
    system.rows.push_back(std::vector<double>{ 1.0 });
    system.rowRhs.push_back(1.0e7);
    pf_CutPayload payload;
    check(static_cast<bool>(pf_MakeOptimalityCut(system, std::vector<double>{ 1.0 }, 1.0e7, payload)),
          "the 1e7 cut is built");
    const std::vector<double> yHat{ 0.0 };

    payload.recourseCost = 1.0e7 * (1.0 + 1.0e-7);   // a 1e-7 relative residue: 1.0 absolute
    check(pf_CheckOptimalityCutIdentity(payload, system, yHat, 1.0e-6),
          "a recourse of 1e7 with a 1e-7 relative residue passes");
    payload.recourseCost = 1.0e7 * (1.0 + 1.0e-3);   // a 1e-3 relative residue
    check(!pf_CheckOptimalityCutIdentity(payload, system, yHat, 1.0e-6),
          "a recourse of 1e7 with a 1e-3 relative residue fails");

    // At magnitude one or less the test is the absolute one it replaces.
    pf_CutPayload small;
    pf_MakeOptimalityCut(system, std::vector<double>{ 1.0e-7 }, 1.0, small);
    small.recourseCost = 1.0 + 2.0e-6;
    check(!pf_CheckOptimalityCutIdentity(small, system, yHat, 1.0e-6),
          "at a recourse of 1 a 2e-6 residue still fails");
}

//*****************************************************************
//  A certificate is oriented by what it certifies.
//
//  xxr2's leaf (tests/fixtures/bh2/xxr2_highs_eq_ray/README): rows
//      a_r1 (G):  x1 - g >= -8          B = -1, b = -8
//      a_e2 (E):  0.1 x1 + 0.1 x2 = 0.1  B =  0, b = 0.1
//  infeasible at g = 10; every certificate has |r_E| >= 10 r_G, and the hand
//  one r = (1, -10) gives (r'B) g >= r'b: -g >= -9, i.e. g <= 9, violated at
//  10 by 1 (0.1 after normalization by the largest entry).
//*****************************************************************

pf_LinkingSystem xxr2System()
{
    pf_LinkingSystem system;
    system.linkingNames.push_back("g");
    system.rows.push_back(std::vector<double>{ -1.0 });  system.rowRhs.push_back(-8.0);
    system.rows.push_back(std::vector<double>{ 0.0 });   system.rowRhs.push_back(0.1);
    return system;
}

pf_AllocationPayload gAt(double g)
{
    pf_AllocationPayload allocation;
    allocation.values.push_back({ "g", g });
    return allocation;
}

void testACertificateIsOrientedByWhatItCertifies()
{
    const pf_LinkingSystem system = xxr2System();
    const std::vector<char> rowSense{ 'G', 'E' };
    bool found = false;

    // The hand certificate and its negation yield the SAME cut, g <= 9.
    const std::vector<std::vector<double> > rays{ { 1.0, -10.0 }, { -1.0, 10.0 } };
    for (std::size_t k = 0U; k < rays.size(); ++k)
    {
        pf_Cut cut;
        pf_RayOrientation orientation;
        check(static_cast<bool>(pf_MakeOrientedFeasibilityCut(system, rays[k], rowSense, gAt(10.0), cut, orientation)),
              "the oriented cut is built");
        check(orientation.certifies, "the ray certifies infeasibility at g = 10");
        check(orientation.negated == (k == 1U),
              k == 0U ? "(1,-10) is kept as delivered" : "(-1,10) is negated");
        checkNear(coefficientOf(cut, "g", found), -0.1, "the cut is -0.1 g >= -0.9 (g <= 9)");
        checkNear(cut.rhs, -0.9, "its rhs is -0.9");
        check(pf_CutViolationAt(cut, gAt(10.0)) > 0.0, "the cut is violated at g-hat = 10");
        check(pf_CutSlackAt(cut, gAt(9.0)) >= -1.0e-12, "the cut admits the optimum g = 9");
        check(orientation.rowSignsConsistent, "the oriented ray is nonnegative on the G row");
    }

    // At g = 9 the same ray certifies nothing: NEITHER orientation is violated
    // beyond the threshold, and the cut is left as delivered for the master's
    // no-progress terminal to name.
    pf_Cut cut;
    pf_RayOrientation orientation;
    check(static_cast<bool>(pf_MakeOrientedFeasibilityCut(system, rays[0], rowSense, gAt(9.0), cut, orientation)),
          "a non-certificate still builds a row");
    check(!orientation.certifies && !orientation.negated,
          "a ray with neither orientation violated is REJECTED as a certificate");
    check(std::fabs(orientation.test.violation) <= orientation.test.threshold
              && std::fabs(orientation.test.negatedRowViolation) <= orientation.test.threshold,
          "both orientations' violations are inside the threshold, and both are reported");

    // (-1, 30) is violated as delivered (g >= 11 at
    // g-hat 10) with a MATERIALLY negative multiplier on the G row, so it is
    // NOT a certificate -- its cut would cut off the optimum g = 9. It is
    // built for the record and marked, never installed.
    pf_RayOrientation mixed;
    check(static_cast<bool>(pf_MakeOrientedFeasibilityCut(
              system, std::vector<double>{ -1.0, 30.0 }, rowSense, gAt(10.0), cut, mixed)),
          "the mixed ray builds a row");
    check(!mixed.certifies && !mixed.negated,
          "a materially inconsistent ray does NOT certify");
    check(mixed.test.installable, "though its cut IS violated at g-hat: the violation alone decides nothing");
    check(!mixed.rowSignsConsistent && mixed.inconsistentRows == 1
              && mixed.inconsistentRowIndices == std::vector<std::size_t>{ 0U } && mixed.clampedRows == 0,
          "the inconsistent G row is named (row 0)");
    check(pf_RayOrientationRecordTail(mixed) == " reason=inconsistent_rows rows=0 clamped=0",
          "PF_CUT_ORIENTED's tail says why and which rows");
}

// The payload's certificate flag: stamped false from a
// materially inconsistent orientation, appended to the JSON only when false,
// absent means true, and anything but a boolean refused.
void testTheCertificateFlagTravels()
{
    const pf_LinkingSystem system = xxr2System();
    const std::vector<char> rowSense{ 'G', 'E' };

    pf_CutPayload invalid;
    invalid.kind = pf_CutKind::Feasibility;
    pf_RayOrientation mixed;
    pf_MakeOrientedFeasibilityCut(system, std::vector<double>{ -1.0, 30.0 }, rowSense, gAt(10.0), invalid.cut, mixed);
    pf_StampCertificate(invalid, mixed);
    check(!invalid.certificate, "an inconsistent ray's payload is marked certificate=false");
    check(invalid.diagnostics.size() == 1U
              && invalid.diagnostics[0].find("certificate=false reason=inconsistent_rows rows=0") == 0U,
          "one note names the rows");
    const std::string wire = invalid.serialize();
    check(wire.find("\"certificate\":false") != std::string::npos, "the wire carries \"certificate\": false");
    pf_CutPayload parsed;
    check(static_cast<bool>(pf_CutPayload::parse(wire, parsed)) && !parsed.certificate,
          "the flag survives the round trip");

    pf_CutPayload valid;
    valid.kind = pf_CutKind::Feasibility;
    pf_RayOrientation certificate;
    pf_MakeOrientedFeasibilityCut(system, std::vector<double>{ 1.0, -10.0 }, rowSense, gAt(10.0), valid.cut, certificate);
    pf_StampCertificate(valid, certificate);
    check(valid.certificate && valid.diagnostics.empty(), "a certificate's payload is untouched");
    const std::string validWire = valid.serialize();
    check(validWire.find("certificate") == std::string::npos, "absent from the wire when true");
    pf_CutPayload validParsed;
    validParsed.certificate = false;
    check(static_cast<bool>(pf_CutPayload::parse(validWire, validParsed)) && validParsed.certificate,
          "absent means true");

    std::string bad = wire;
    bad.replace(bad.find("\"certificate\":false"), 19, "\"certificate\":0");
    pf_CutPayload refused;
    check(!pf_CutPayload::parse(bad, refused), "a non-boolean 'certificate' is refused");
}

// NOISE IS CLAMPED, NEVER A REASON TO END A ROUND: a
// wrong-signed G multiplier of 1e-12 times the ray's largest entry is zeroed
// and the cut re-made from the clamped ray. A consistent ray is untouched
// byte for byte.
void testNoiseIsClampedAndACertificateUntouched()
{
    pf_LinkingSystem system = xxr2System();
    system.rows.push_back(std::vector<double>{ 1.0 });  system.rowRhs.push_back(0.0);   // g >= 0
    const std::vector<char> rowSense{ 'G', 'E', 'G' };

    pf_Cut noisy;
    pf_RayOrientation clamped;
    check(static_cast<bool>(pf_MakeOrientedFeasibilityCut(
              system, std::vector<double>{ 1.0, -10.0, -1.0e-11 }, rowSense, gAt(10.0), noisy, clamped)),
          "the noisy ray builds a row");
    check(clamped.certifies && !clamped.negated && clamped.rowSignsConsistent
              && clamped.inconsistentRows == 0 && clamped.clampedRows == 1,
          "the 1e-12 component is noise: certifies=1 row_signs=consistent clamped=1");
    check(pf_RayOrientationRecordTail(clamped) == " clamped=1", "the record says clamped=1");
    pf_Cut clean;
    pf_MakeFeasibilityCut(system, std::vector<double>{ 1.0, -10.0, 0.0 }, clean);
    check(noisy.coeffs.size() == 1U && noisy.coeffs[0].value == clean.coeffs[0].value && noisy.rhs == clean.rhs,
          "the cut is the clamped ray's, exactly (-0.1 g >= -0.9)");
    pf_CutPayload payload;
    pf_StampCertificate(payload, clamped);
    check(payload.certificate, "noise leaves the payload a certificate");

    // Consistent rays: the memo's (1,1,1) at (0,0) and xxr2's (1,-10) at 10.
    struct Case { pf_LinkingSystem system; std::vector<double> ray; std::vector<char> sense; pf_AllocationPayload at; const char* name; };
    const Case cases[2] = {
        { memoSystem(), { 1.0, 1.0, 1.0 }, { 'G', 'G', 'L' }, allocationAt(0.0, 0.0), "the memo certificate" },
        { xxr2System(), { 1.0, -10.0 }, { 'G', 'E' }, gAt(10.0), "the xxr2 certificate" } };
    for (int k = 0; k < 2; ++k)
    {
        pf_Cut oriented;
        pf_RayOrientation orientation;
        pf_MakeOrientedFeasibilityCut(cases[k].system, cases[k].ray, cases[k].sense, cases[k].at, oriented, orientation);
        pf_Cut plain;
        pf_MakeFeasibilityCut(cases[k].system, cases[k].ray, plain);
        bool same = oriented.rhs == plain.rhs && oriented.sense == plain.sense
                    && oriented.coeffs.size() == plain.coeffs.size();
        for (std::size_t j = 0U; same && j < plain.coeffs.size(); ++j)
        {
            same = oriented.coeffs[j].name == plain.coeffs[j].name && oriented.coeffs[j].value == plain.coeffs[j].value;
        }
        check(same && orientation.certifies && orientation.clampedRows == 0 && orientation.rowSignsConsistent,
              (std::string("") + cases[k].name + " is untouched byte for byte, clamped=0").c_str());
    }
}

void testTheSolverRayIsOrientedOnEqualityRows()
{
    // xxr2's leaf in Clp, both shapes: a_r1 as G (xxr2_highs_eq_ray) and as E
    // (xxr2-clp-eq, where no inequality row existed to vote). Clp's raw ray is
    // (-1, 10) in both (measured); pf_FarkasRayFromSolver must hand back the
    // certificate, and the cut must be g <= 9.
    for (int shape = 0; shape < 2; ++shape)
    {
        OsiClpSolverInterface solver;
        solver.messageHandler()->setLogLevel(0);
        CoinPackedMatrix matrix(false, 0, 0);
        matrix.setDimensions(0, 3);   // x1, x2, g
        { CoinPackedVector row; row.insert(0, 1.0); row.insert(2, -1.0); matrix.appendRow(row); }
        { CoinPackedVector row; row.insert(0, 0.1); row.insert(1, 0.1); matrix.appendRow(row); }
        const double columnLower[3] = { 0.0, 0.0, 0.0 };
        const double columnUpper[3] = { 1.0e30, 1.0e30, 1.0e30 };
        const double objective[3]   = { 1.0, 0.0, 0.0 };
        const double rowLower[2]    = { -8.0, 0.1 };
        const double rowUpper[2]    = { shape == 0 ? 1.0e30 : -8.0, 0.1 };
        solver.loadProblem(matrix, columnLower, columnUpper, objective, rowLower, rowUpper);
        std::map<std::string, int> nameToColumn{ { "x1", 0 }, { "x2", 1 }, { "g", 2 } };

        pf_LinkingSystem system;
        std::vector<char> rowSense;
        check(static_cast<bool>(pf_BuildLinkingSystem(
                  solver, std::vector<std::string>{ "g" }, nameToColumn, system, rowSense)),
              "the xxr2 leaf's system is built");
        std::vector<pf_SavedColumnBound> saved;
        pf_FixVariablesByAllocation(solver, gAt(10.0), nameToColumn, saved);
        solver.initialSolve();
        check(solver.isProvenPrimalInfeasible(), "the xxr2 leaf is infeasible at g = 10");

        std::vector<double> ray;
        check(static_cast<bool>(pf_FarkasRayFromSolver(solver, rowSense, ray)) && ray.size() == 2U,
              "Clp's ray is extracted");
        if (ray.size() == 2U)
        {
            check(ray[0] > 0.0 && ray[1] < 0.0,
                  shape == 0 ? "(G,E): the solver ray is the certificate's direction (1,-10)"
                             : "(E,E): the solver ray is the certificate's direction (1,-10)");
        }
        pf_Cut cut;
        pf_RayOrientation orientation;
        check(static_cast<bool>(pf_MakeOrientedFeasibilityCut(system, ray, rowSense, gAt(10.0), cut, orientation)),
              "the solver ray's cut is built");
        bool found = false;
        checkNear(coefficientOf(cut, "g", found), -0.1, "SOLVER ray -> the cut is g <= 9");
        check(orientation.certifies && !orientation.negated,
              "the solver ray already certifies; the cut layer confirms it");
        pf_RestoreColumnBounds(solver, saved);
    }
}

//*****************************************************************
//  The install test is scale-invariant.
//
//  rayscale-ben's leaf: a_r1 (G) x1 + g >= 10; a_e2 (L) 1e-7 x1 <= 3e-7,
//  i.e. -1e-7 x1 >= -3e-7 in the >= convention. At g = 0 the certificate is
//  r = (1, 1e7): (r'B) g >= r'b is g >= 10 - 3 = 7. Normalized by its largest
//  entry the ray is (1e-7, 1) and the cut 1e-7 g >= 7e-7 -- violated at 0 by
//  7e-7, below an absolute 1e-6 threshold.
//*****************************************************************

void testTheInstallTestIsScaleInvariant()
{
    pf_LinkingSystem system;
    system.linkingNames.push_back("g");
    system.rows.push_back(std::vector<double>{ 1.0 });  system.rowRhs.push_back(10.0);
    system.rows.push_back(std::vector<double>{ 0.0 });  system.rowRhs.push_back(-3.0e-7);
    const std::vector<char> rowSense{ 'G', 'L' };

    pf_Cut cut;
    pf_RayOrientation orientation;
    check(static_cast<bool>(pf_MakeOrientedFeasibilityCut(
              system, std::vector<double>{ 1.0, 1.0e7 }, rowSense, gAt(0.0), cut, orientation)),
          "the rayscale cut is built");
    checkNear(cut.rhs, 7.0e-7, "normalized by its largest entry the cut is 1e-7 g >= 7e-7");
    check(orientation.test.violation < 1.0e-6,
          "its violation (7e-7) is below the old stopping-tolerance threshold");
    check(orientation.test.installable, "and it IS installed by the scale-invariant test");

    // The SAME model with its second row scaled by 1e6 (0.1 x1 <= 0.3): the
    // certificate is (1, 10), the cut 0.1 g >= 0.7 -- the same decision, and
    // the same violation relative to the cut's magnitude.
    pf_LinkingSystem rescaled = system;
    rescaled.rowRhs[1] = -0.3;
    pf_Cut rescaledCut;
    pf_RayOrientation rescaledOrientation;
    check(static_cast<bool>(pf_MakeOrientedFeasibilityCut(
              rescaled, std::vector<double>{ 1.0, 10.0 }, rowSense, gAt(0.0), rescaledCut, rescaledOrientation)),
          "the rescaled cut is built");
    checkNear(rescaledCut.rhs, 0.7, "the rescaled cut is 0.1 g >= 0.7");
    check(rescaledOrientation.test.installable == orientation.test.installable,
          "a row rescaled by 1e6 gets the same install decision");
    checkNear(rescaledOrientation.test.violation / rescaledOrientation.test.scale,
              orientation.test.violation / orientation.test.scale,
              "and the same violation relative to the cut's own magnitude");

    // Every row scaled by 1e6 (the whole cut x 1e6): the same decision too.
    pf_Cut scaled = cut;
    for (std::size_t j = 0U; j < scaled.coeffs.size(); ++j) scaled.coeffs[j].value *= 1.0e6;
    scaled.rhs *= 1.0e6;
    check(pf_TestFeasibilityCut(scaled, gAt(0.0)).installable == orientation.test.installable,
          "the cut scaled by 1e6 gets the same install decision");

    // A cut the allocation satisfies is not installed, at any scale.
    check(!pf_TestFeasibilityCut(cut, gAt(7.0)).installable,
          "at g = 7 the cut is satisfied (within the threshold) and not installed");
}

//*****************************************************************
//  AN ALLOCATION OUTSIDE THE CHILD'S DOMAIN IS REFUSED. The child's
//  y is authored in [1, 2] (and x >= 0 covers x + y >= 3 at cost x):
//  allocations 0 and 3 are refused with the bounds left as authored;
//  1 and 2 are applied by equal bounds and solve to recourse 2 and 1,
//  the bounds put back after. Refusing a second value restores the
//  first one's bounds.
//*****************************************************************
void loadDomainModel(OsiClpSolverInterface& model)
{
    CoinPackedMatrix rows(false, 0, 0);
    rows.setDimensions(0, 2);
    CoinPackedVector row;
    row.insert(0, 1.0);
    row.insert(1, 1.0);
    rows.appendRow(row);
    const double lower[] = { 0.0, 1.0 };
    const double upper[] = { model.getInfinity(), 2.0 };
    const double cost[] = { 1.0, 0.0 };
    const double rowLower[] = { 3.0 };
    const double rowUpper[] = { model.getInfinity() };
    model.loadProblem(rows, lower, upper, cost, rowLower, rowUpper);
    model.messageHandler()->setLogLevel(0);
}

void testAllocationOutsideTheDomainIsRefused()
{
    const std::map<std::string, int> names = { { "x", 0 }, { "y", 1 } };
    const double values[] = { 0.0, 1.0, 2.0, 3.0 };
    const bool accepted[] = { false, true, true, false };
    const double recourse[] = { 0.0, 2.0, 1.0, 0.0 };
    for (std::size_t k = 0U; k < 4U; ++k)
    {
        OsiClpSolverInterface model;
        loadDomainModel(model);
        pf_AllocationPayload allocation;
        allocation.values.push_back({ "y", values[k] });
        std::vector<pf_SavedColumnBound> saved;
        const bool applied = static_cast<bool>(pf_FixVariablesByAllocation(model, allocation, names, saved));
        check(applied == accepted[k], "an allocation is applied exactly when it lies in the column's authored [1, 2]");
        if (applied)
        {
            model.initialSolve();
            check(model.isProvenOptimal(), "an allocation inside the domain solves");
            checkNear(model.getObjValue(), recourse[k], "the recourse at an allocation inside the domain");
            (void)pf_RestoreColumnBounds(model, saved);
        }
        check(model.getColLower()[1] == 1.0 && model.getColUpper()[1] == 2.0,
              "the authored bounds stand after a refusal and after a restore");
    }
    OsiClpSolverInterface rollback;
    loadDomainModel(rollback);
    const double xUpper = rollback.getColUpper()[0];
    pf_AllocationPayload partial;
    partial.values.push_back({ "x", 4.0 });
    partial.values.push_back({ "y", 3.0 });
    std::vector<pf_SavedColumnBound> partialSaved;
    check(!pf_FixVariablesByAllocation(rollback, partial, names, partialSaved),
          "a second value outside its domain refuses the allocation");
    check(rollback.getColLower()[0] == 0.0 && rollback.getColUpper()[0] == xUpper
              && rollback.getColLower()[1] == 1.0 && rollback.getColUpper()[1] == 2.0,
          "the first value's bounds are restored when the second is refused");
}

// AN ALLOCATION ONE ROUNDING PAST ITS BOUND IS AT IT: y in [1, 2]; the value one rounding below 1 and the one one
// rounding above 2 are set to 1 and to 2 (an engine holds a column inside its bounds only to its primal tolerance);
// a value 2e-7 below 1, or 5e-7 above 2 (past 1e-7 x 2), lies outside the domain and is refused.
void testAllocationAtItsBoundByOneRounding()
{
    const std::map<std::string, int> names = { { "x", 0 }, { "y", 1 } };
    const double values[] = { std::nextafter(1.0, 0.0), std::nextafter(2.0, 3.0), 1.0 - 2.0e-7, 2.0 + 5.0e-7 };
    const bool accepted[] = { true, true, false, false };
    const double fixedAt[] = { 1.0, 2.0, 0.0, 0.0 };
    for (std::size_t k = 0U; k < 4U; ++k)
    {
        OsiClpSolverInterface model;
        loadDomainModel(model);
        pf_AllocationPayload allocation;
        allocation.values.push_back({ "y", values[k] });
        std::vector<pf_SavedColumnBound> saved;
        const bool applied = static_cast<bool>(pf_FixVariablesByAllocation(model, allocation, names, saved));
        std::printf("allocation y=%.17g: applied=%d", values[k], applied ? 1 : 0);
        if (applied) std::printf(" set=[%.17g, %.17g]", model.getColLower()[1], model.getColUpper()[1]);
        std::printf("\n");
        check(applied == accepted[k], "a value within the engines' tolerance of a bound is applied; one beyond it is not");
        if (applied)
        {
            check(model.getColLower()[1] == fixedAt[k] && model.getColUpper()[1] == fixedAt[k],
                  "and the column is set to the bound itself");
            (void)pf_RestoreColumnBounds(model, saved);
        }
        check(model.getColLower()[1] == 1.0 && model.getColUpper()[1] == 2.0,
              "the authored bounds stand after a refusal and after a restore");
    }
}

} // namespace

// A FREE RECOURSE COLUMN. The child: z(y) = min 3 x subject to 0.1 x + y >= 0.3, x free, the coupling column y
// declared in [0, 1]; z(y) = 3 (0.3 - y) / 0.1 in the doubles 0.3 and 0.1, about 9 - 30 y. A free column's reduced
// cost must be exactly zero for the duals to bound anything over its own bounds, and no double multiplier gives
// u x fl(0.1) = 3: the engine's 30 leaves 3 - 30 fl(0.1) = -1.67e-16 (exactly negative). Over the declared y <= 1 the
// row bounds x below: 0.1 x >= 0.3 - 1, rounded outward -7.000000000000005; nothing bounds it above. The cut layer
// lowers the multiplier until the reduced cost is proven non-negative and takes its term at that bound. The cut must
// lie at or below z at y = 0 and y = 1, and so on [0, 1] (both are linear in y). With y declared free nothing bounds
// x, no cut is made, and the column is the one named.
void testFreeRecourseColumnTakesItsImpliedBound()
{
    pf_LinkingSystem system;
    system.linkingNames.push_back("y");
    system.rowRhs = { 0.3 };
    system.rows = { { 1.0 } };
    pf_RecourseColumn x;
    x.rowIndex = { 0U };
    x.rowValue = { 0.1 };
    x.lower = -std::numeric_limits<double>::infinity();
    x.upper = std::numeric_limits<double>::infinity();
    x.cost = 3.0;
    x.name = "x";
    system.recourseColumns.push_back(x);
    const std::vector<char> senses = { 'G' };

    pf_LinkingSystem declared = system;
    const std::size_t bounded = pf_ImplyRecourseBounds(declared, senses, { 0.0 }, { 1.0 });
    std::printf("free column, y declared in [0, 1]: bounded=%zu implied_lower=%.17g implied_upper=%.17g\n", bounded,
                declared.recourseColumns[0].impliedLower, declared.recourseColumns[0].impliedUpper);
    check(bounded == 1U && declared.recourseColumns[0].impliedLower == -7.000000000000005
          && std::isinf(declared.recourseColumns[0].impliedUpper), "the row bounds the free column below at -7.000000000000005");
    check(pf_RecourseColumnWithNoBound(declared) == declared.recourseColumns.size(), "no free column is left without a bound");
    pf_CutPayload payload;
    const pf_Status made = pf_MakeOptimalityCut(declared, { 30.0 }, 9.0, payload);
    bool found = false;
    const double coefficient = made ? coefficientOf(payload.cut, "y", found) : 0.0;
    const double rhs = made ? payload.cut.rhs : 0.0;
    std::printf("free column, the engine's dual 30: made=%d cut: theta >= %.17g - (%.17g) y%s%s\n", made ? 1 : 0, rhs,
                coefficient, made ? "" : " refused: ", made ? "" : (made.error() ? made.error()->message.c_str() : "-"));
    check(static_cast<bool>(made) && found, "an optimality cut is made for the free column");
    // z at the ends of the declared domain, exactly: 3 (0.3 - y) / 0.1 in the doubles, carried in long double
    const long double z0 = 3.0L * static_cast<long double>(0.3) / static_cast<long double>(0.1);
    const long double z1 = 3.0L * (static_cast<long double>(0.3) - 1.0L) / static_cast<long double>(0.1);
    if (made)
    {
        check(static_cast<long double>(rhs) <= z0, "the cut lies at or below the recourse at y = 0");
        check(static_cast<long double>(rhs) - static_cast<long double>(coefficient) <= z1, "the cut lies at or below the recourse at y = 1");
        check(rhs > 9.0 - 1.0e-12 && std::fabs(coefficient - 30.0) < 1.0e-12, "and it is the recourse's cut, 9 - 30 y, within 1e-12");
    }

    pf_LinkingSystem open = system;
    const std::size_t none = pf_ImplyRecourseBounds(open, senses, {}, {});
    pf_CutPayload refused;
    const pf_Status notMade = pf_MakeOptimalityCut(open, { 30.0 }, 9.0, refused);
    const std::string why = notMade ? std::string() : (notMade.error() ? notMade.error()->message : std::string());
    std::printf("free column, y declared free: bounded=%zu made=%d named=%zu why=%s\n", none, notMade ? 1 : 0,
                pf_RecourseColumnWithNoBound(open), why.c_str());
    check(none == 0U && pf_RecourseColumnWithNoBound(open) == 0U, "with y free the column has no bound, and it is the one named");
    check(!notMade && why.find("'x'") != std::string::npos, "and no cut is made, the refusal naming the column");
}

// THE ROWS' SENSES. z(y) = min x subject to x + y >= 1 and x >= 0.5, x in [0, 1e4]: z(y) = max(1 - y, 0.5). At
// y = 0.5 both rows are active, and the feasible duals are (t, 1 - t), t in [0, 1]. The duals (1 + 1e-8, -1e-8) carry a
// multiplier negative on an inequality row by 1e-8, beyond 1e-9 of the largest (1.00000001): they are not this model's
// (the cut they give, (1 + 1e-8)(1 - y) - 0.5e-8, lies above z wherever the second row is slack: 5e-9 at y = 0) and no
// cut is made, the row named. The duals (1, -1e-12): -1e-12 is within 1e-9 of 1, noise, set to zero; the cut of (1, 0)
// is theta >= 1 - y, at or below z everywhere and equal to it at y = 0.5. On an '=' row a negative multiplier is a dual:
// x + y = 1, x in [0, 1e4], the multiplier -0.5 gives theta >= -0.5 (1 - y), weak and valid, and is not refused.
double cutBoundAt(const pf_Cut& cut, double y)
{
    bool found = false;
    const double coefficient = coefficientOf(cut, "y", found);
    return cut.rhs - coefficient * y;
}

void testOptimalityCutJudgesTheRowsSenses()
{
    pf_LinkingSystem system;
    system.linkingNames.push_back("y");
    system.rowRhs = { 1.0, 0.5 };
    system.rows = { { 1.0 }, { 0.0 } };
    pf_RecourseColumn x;
    x.rowIndex = { 0U, 1U };
    x.rowValue = { 1.0, 1.0 };
    x.lower = 0.0;
    x.upper = 1.0e4;
    x.cost = 1.0;
    x.name = "x";
    system.recourseColumns.push_back(x);
    const auto z = [](double y) { return std::max(1.0 - y, 0.5); };
    const double ys[4] = { 0.5, 0.0, -10.0, -1000.0 };

    pf_CutPayload wrong;
    const pf_Status refused = pf_MakeOptimalityCut(system, { 1.0 + 1.0e-8, -1.0e-8 }, { 'G', 'G' }, 0.5, wrong);
    const std::string why = refused ? std::string("-") : (refused.error() ? refused.error()->message : std::string("-"));
    std::printf("duals (1 + 1e-8, -1e-8): made=%d%s%s\n", refused ? 1 : 0, refused ? "" : " refused: ", refused ? "" : why.c_str());
    if (refused)
    {
        for (int k = 0; k < 4; ++k)
            std::printf("  y=%g the cut's bound %.17g the recourse %.17g\n", ys[k], cutBoundAt(wrong.cut, ys[k]), z(ys[k]));
    }
    check(!refused && why.find("row 1") != std::string::npos, "a multiplier negative beyond 1e-9 of the largest on an inequality row makes no cut, the row named");

    pf_CutPayload noisy;
    const pf_Status made = pf_MakeOptimalityCut(system, { 1.0, -1.0e-12 }, { 'G', 'G' }, 0.5, noisy);
    std::printf("duals (1, -1e-12): made=%d notes=%zu", made ? 1 : 0, noisy.diagnostics.size());
    for (const std::string& note : noisy.diagnostics) std::printf(" | %s", note.c_str());
    std::printf("\n");
    check(static_cast<bool>(made), "a multiplier negative within 1e-9 of the largest is noise: the cut is made");
    bool noted = false;
    for (const std::string& note : noisy.diagnostics) noted = noted || note.find("duals_clamped=1 largest=9.9999999999999998e-13") == 0U;
    check(noted, "and the payload says one multiplier was set to zero, and how large it was");
    if (made)
    {
        bool below = true;
        for (int k = 0; k < 4; ++k) below = below && cutBoundAt(noisy.cut, ys[k]) <= z(ys[k]);
        check(below, "the cut of the clamped duals lies at or below the recourse at y = 0.5, 0, -10 and -1000");
        check(cutBoundAt(noisy.cut, 0.5) == 0.5, "and reproduces the recourse 0.5 at its allocation (theta >= 1 - y)");
    }

    pf_LinkingSystem equality;
    equality.linkingNames.push_back("y");
    equality.rowRhs = { 1.0 };
    equality.rows = { { 1.0 } };
    pf_RecourseColumn w;
    w.rowIndex = { 0U };
    w.rowValue = { 1.0 };
    w.lower = 0.0;
    w.upper = 1.0e4;
    w.cost = 1.0;
    w.name = "w";
    equality.recourseColumns.push_back(w);
    pf_CutPayload free;
    const pf_Status kept = pf_MakeOptimalityCut(equality, { -0.5 }, { 'E' }, 0.5, free);
    std::printf("an '=' row's multiplier -0.5: made=%d bound at y=0.5 %.17g\n", kept ? 1 : 0, kept ? cutBoundAt(free.cut, 0.5) : 0.0);
    check(static_cast<bool>(kept) && free.diagnostics.empty(), "a negative multiplier on an '=' row is a dual: the cut is made, nothing clamped");
}

// A RAY IS ORIENTED BY WHAT IT CERTIFIES AFTER ITS ROW SIGNS ARE JUDGED. Rows y >= 1 and 4e9 y >= 4e9 (both G),
// y-hat = 0. The ray (1, -5e-10): before any sign is judged its cut is 1 - 2 = -1 on both sides, -y >= -1, not
// violated at 0, and the cut of (-1, 5e-10) is y >= 1, violated by 1; but that orientation's -1 on the first row is a
// wrong sign far beyond 1e-9 of the largest entry. As delivered, the -5e-10 on the second row is within 1e-9 of the
// largest: noise, clamped to zero, leaving (1, 0), whose cut is y >= 1 exactly (coefficient 1, right-hand side 1),
// violated by 1 at y = 0 against a threshold of 1e-9 x max(|1|, 0) = 1e-9. The mirror (-1, 5e-10) is the same
// certificate negated. A ray material in both orientations, (1, -0.5), certifies nothing and keeps the record of the
// orientation whose cut is violated before the signs are judged: (-1, 0.5), its first row named.
void testTheRayIsOrientedAfterItsClamp()
{
    pf_LinkingSystem system;
    system.linkingNames.push_back("y");
    system.rowRhs = { 1.0, 4.0e9 };
    system.rows = { { 1.0 }, { 4.0e9 } };
    const std::vector<char> rowSense{ 'G', 'G' };
    pf_AllocationPayload atZero;
    atZero.values.push_back({ "y", 0.0 });

    struct Case { std::vector<double> ray; bool negated; const char* name; };
    const Case cases[2] = { { { 1.0, -5.0e-10 }, false, "the ray (1, -5e-10)" },
                            { { -1.0, 5.0e-10 }, true, "the ray (-1, 5e-10)" } };
    for (int k = 0; k < 2; ++k)
    {
        pf_Cut cut;
        pf_RayOrientation orientation;
        check(static_cast<bool>(pf_MakeOrientedFeasibilityCut(system, cases[k].ray, rowSense, atZero, cut, orientation)),
              (std::string(cases[k].name) + " builds a row").c_str());
        check(orientation.certifies && orientation.negated == cases[k].negated && orientation.rowSignsConsistent
                  && orientation.inconsistentRows == 0 && orientation.clampedRows == 1,
              (std::string(cases[k].name) + ": certifies, the second row's entry clamped as noise, no row inconsistent").c_str());
        check(cut.coeffs.size() == 1U && cut.coeffs[0].name == "y" && cut.coeffs[0].value == 1.0 && cut.rhs == 1.0,
              (std::string(cases[k].name) + ": the cut is y >= 1 exactly").c_str());
        check(orientation.test.violation == 1.0 && orientation.test.scale == 1.0
                  && orientation.test.threshold == pf_FeasibilityCutRelativeThreshold() && orientation.test.installable,
              "the cut's violation at y = 0 is 1 against the threshold 1e-9 x max(1, 0)");
        check(pf_RayOrientationRecordTail(orientation) == " clamped=1", "the record says clamped=1 and names no row");
        pf_CutPayload payload;
        payload.kind = pf_CutKind::Feasibility;
        payload.cut = cut;
        pf_StampCertificate(payload, orientation);
        check(payload.certificate, (std::string(cases[k].name) + " leaves the payload a certificate").c_str());
    }

    // The certified path takes the delivered ray's certificate: no Farkas program is solved.
    OsiClpSolverInterface engineKind;
    pf_Cut certified;
    pf_RayOrientation verified;
    check(static_cast<bool>(pf_MakeCertifiedFeasibilityCut(engineKind, system, cases[0].ray, rowSense, atZero, certified, verified)),
          "the certified path builds a row");
    check(verified.certifies && !verified.constructed && certified.coeffs.size() == 1U && certified.coeffs[0].value == 1.0
              && certified.rhs == 1.0,
          "the certified path certifies y >= 1 from the delivered ray, constructing nothing");

    // Material in both orientations: no certificate, the record of the orientation violated before the signs.
    pf_Cut refused;
    pf_RayOrientation neither;
    check(static_cast<bool>(pf_MakeOrientedFeasibilityCut(system, std::vector<double>{ 1.0, -0.5 }, rowSense, atZero, refused, neither)),
          "the ray (1, -0.5) builds a row for the record");
    check(!neither.certifies && neither.negated && !neither.rowSignsConsistent && neither.inconsistentRows == 1
              && neither.inconsistentRowIndices.size() == 1U && neither.inconsistentRowIndices[0] == 0U,
          "(1, -0.5) certifies nothing: oriented as (-1, 0.5), its first row named");
    check(pf_RayOrientationRecordTail(neither) == " reason=inconsistent_rows rows=0 clamped=0",
          "the record names row 0 and clamps nothing");
}

// THE STORED ROW HOLDS OVER THE DECLARED DOMAIN. Rows y1 + y2 >= b0 and 3 y2 >= 0 (both G), the ray (1, 0.3) at
// y-hat = (0, 0). The exact cut is y1 + a2 y2 >= b0 with a2 = 1 + 0.3 x 3, where 0.3 x 3 (0.3 the double) is
// 16212958658533785 x 2^-54, one bit beyond a double: a2 is stored as a2~ = a2 - 2^-54 (1.8999999999999999). b0 is
// a2~ x 2^60, so the point (-64, 2^60) is ON the exact cut's boundary (a2 x 2^60 - 64 = b0 exactly) while the row
// as rounded gives it b0 - 64: the stored row excludes a point its exact cut keeps, by 2^-54 x 2^60 = 64. Over the
// declared bounds y1 in [-64, 64], y2 in [0, 2^60] the right-hand side must come down by at least 64 (the error bound
// of y2's coefficient times 2^60), and the cut still cuts off y-hat. With y2 bounded below only ([0, inf)) the
// coefficient is moved to the double above its exact value (1.9000000000000001), which needs no lowering; with y2
// free no lowering can do, and the cut is refused with y2 named. The optimality cut of the duals (1, 0.3) on the same
// rows stores theta + y1 + a2~ y2 >= b0, a bound on theta 64 above the exact one at that point: it comes down too.
namespace
{
// The sign of the stored row's activity less its right-hand side at y, in exact arithmetic.
int storedSlackSign(const pf_Cut& cut, double y1, double y2, double theta)
{
    pf_ExactSum slack;
    for (std::size_t j = 0U; j < cut.coeffs.size(); ++j)
    {
        const std::string& name = cut.coeffs[j].name;
        slack.addProduct(cut.coeffs[j].value, name == "y1" ? y1 : (name == "y2" ? y2 : theta));
    }
    slack.add(-cut.rhs);
    return slack.known() ? slack.sign() : 2;
}

pf_LinkingSystem storedRowSystem(double b0, double lower2, double upper2, bool declared)
{
    pf_LinkingSystem system;
    system.linkingNames = { "y1", "y2" };
    system.rowRhs = { b0, 0.0 };
    system.rows = { { 1.0, 1.0 }, { 0.0, 3.0 } };
    if (declared)
    {
        system.linkingLower = { -64.0, lower2 };
        system.linkingUpper = { 64.0, upper2 };
    }
    return system;
}
} // namespace

void testTheStoredRowHoldsOverTheDomain()
{
    const double a2Stored = 1.0 + 0.3 * 3.0;
    const double two60 = std::ldexp(1.0, 60);
    const double b0 = a2Stored * two60;
    const double inf = std::numeric_limits<double>::infinity();
    const std::vector<char> rowSense{ 'G', 'G' };
    pf_AllocationPayload atZero;
    atZero.values.push_back({ "y1", 0.0 });
    atZero.values.push_back({ "y2", 0.0 });

    // the point is on the exact cut's boundary: -64 + (1 + 0.3 x 3) 2^60 - b0 = 0 exactly
    pf_ExactSum boundary;
    boundary.add(-64.0);
    boundary.add(two60);
    boundary.addProduct(0.3, 3.0 * two60);
    boundary.add(-b0);
    check(boundary.known() && boundary.sign() == 0, "(-64, 2^60) is on the exact cut's boundary");

    // both columns bounded: the stored row keeps the point, the cut still cuts off y-hat
    pf_Cut cut;
    pf_RayOrientation orientation;
    check(static_cast<bool>(pf_MakeOrientedFeasibilityCut(storedRowSystem(b0, 0.0, two60, true), { 1.0, 0.3 }, rowSense,
                                                          atZero, cut, orientation)),
          "the feasibility cut is made");
    check(orientation.certifies && orientation.test.installable, "it certifies and cuts off y-hat");
    check(storedSlackSign(cut, -64.0, two60, 0.0) >= 0, "its stored row keeps (-64, 2^60), on its exact boundary");
    check(cut.rhs <= b0 - 64.0 && orientation.storedLowering >= 64.0 && orientation.storedRounded == 1U
              && orientation.storedMoved == 0U,
          "its right-hand side came down by at least 2^-54 x 2^60 = 64; one coefficient rounded, none moved");
    check(pf_RayOrientationRecordTail(orientation).find(" stored_lowered=") != std::string::npos,
          "the record names the lowering");

    // y2 bounded below only: the coefficient moves above its exact value, nothing is lowered
    pf_Cut moved;
    pf_RayOrientation movedOrientation;
    pf_MakeOrientedFeasibilityCut(storedRowSystem(b0, 0.0, inf, true), { 1.0, 0.3 }, rowSense, atZero, moved,
                                  movedOrientation);
    check(movedOrientation.certifies && movedOrientation.storedMoved == 1U && movedOrientation.storedLowering == 0.0
              && moved.rhs == b0 && moved.coeffs.size() == 2U
              && moved.coeffs[1].value == std::nextafter(a2Stored, inf),
          "y2 in [0, inf): its coefficient moves to 1.9000000000000001, the right-hand side stays b0");
    check(storedSlackSign(moved, -64.0, two60, 0.0) >= 0, "and the stored row keeps (-64, 2^60)");

    // y2 free: refused, y2 named
    pf_Cut refused;
    pf_RayOrientation refusedOrientation;
    pf_MakeOrientedFeasibilityCut(storedRowSystem(b0, -inf, inf, true), { 1.0, 0.3 }, rowSense, atZero, refused,
                                  refusedOrientation);
    check(!refusedOrientation.certifies && refusedOrientation.deliveredFailure.find("unbounded_rounding") == 0U
              && refusedOrientation.deliveredFailure.find("'y2'") != std::string::npos,
          "y2 free: the cut is refused, unbounded_rounding, y2 named");

    // the optimality cut of the duals (1, 0.3): its bound on theta at (-64, 2^60) is no higher than the exact one
    pf_CutPayload payload;
    check(static_cast<bool>(pf_MakeOptimalityCut(storedRowSystem(b0, 0.0, two60, true), { 1.0, 0.3 }, rowSense, b0, payload)),
          "the optimality cut is made");
    // exact: theta >= b0 - y1 - a2 y2 = b0 + 64 - (b0 + 64) = 0 at the point; stored: theta >= rhs + 64 - a2~ 2^60 =
    // rhs + 64 - b0, which is 64 where rhs = b0
    pf_ExactSum bound;
    bound.add(payload.cut.rhs);
    bound.add(64.0);
    bound.addProduct(-a2Stored, two60);
    check(bound.known() && bound.sign() <= 0, "its stored bound on theta at (-64, 2^60) is at most the exact 0");
    bool noted = false;
    for (std::size_t k = 0U; k < payload.diagnostics.size(); ++k)
    {
        noted = noted || payload.diagnostics[k].find("stored_row_lowered=") == 0U;
    }
    check(noted, "the payload names the lowering");

    // a system given without declared bounds stores its cut as formed
    pf_Cut asFormed;
    pf_RayOrientation asFormedOrientation;
    pf_MakeOrientedFeasibilityCut(storedRowSystem(b0, 0.0, two60, false), { 1.0, 0.3 }, rowSense, atZero, asFormed,
                                  asFormedOrientation);
    check(asFormedOrientation.certifies && asFormed.rhs == b0 && asFormed.coeffs[1].value == a2Stored
              && asFormedOrientation.storedLowering == 0.0,
          "without declared bounds the cut is stored as formed");
}

// A LOWER BOUND FROM A LINEAR MODEL'S ROW DUALS. The model: y in [0, 1] costing 1000, z held at 1, theta >= 0 costing 1;
// need: y - z >= 0, tf: theta >= 1. Its optimum is y = 1, theta = 1: 1001. Every bound formed is at most 1001; the
// duals of the optimum give 1001 itself, rounded outward.
void testTheDualBoundOfAModel()
{
    OsiClpSolverInterface model;
    const double inf = model.getInfinity();
    {
        CoinPackedMatrix matrix(false, 0, 0); matrix.setDimensions(0, 3);
        { CoinPackedVector row; row.insert(0, 1.0); row.insert(1, -1.0); matrix.appendRow(row); }
        { CoinPackedVector row; row.insert(2, 1.0); matrix.appendRow(row); }
        const double columnLower[3] = { 0.0, 1.0, 0.0 }, columnUpper[3] = { 1.0, 1.0, inf }, cost[3] = { 1000.0, 0.0, 1.0 };
        const double rowLower[2] = { 0.0, 1.0 }, rowUpper[2] = { inf, inf };
        model.loadProblem(matrix, columnLower, columnUpper, cost, rowLower, rowUpper);
    }
    const auto bounded = [&](const OsiSolverInterface& m, const std::vector<double>& duals, double& bound, std::string& note)
    { return static_cast<bool>(pf_ModelDualBound(m, duals, bound, note)); };
    double bound = 0.0; std::string note;
    // the optimum's duals (1000, 1): 1000 x 0 + 1 x 1, then y's term (1000 - 1000) y = 0, z's (0 + 1000) z = 1000 at z = 1
    check(bounded(model, { 1000.0, 1.0 }, bound, note) && bound <= 1001.0 && bound >= 1001.0 - 1.0e-9 && note.empty(),
          "the optimum's duals bound the model at 1001, rounded outward");
    // a wrong-signed dual on a >= row is set to zero: (0, 1) gives 1 + every column at its cheapest bound = 1
    check(bounded(model, { -3.0, 1.0 }, bound, note) && bound <= 1.0 && bound >= 1.0 - 1.0e-9
              && note == "duals_zeroed=1 duals_repaired=0",
          "a wrong-signed dual is zeroed and named; the bound stays valid at 1");
    // no duals: every column at its cheapest bound, 0
    check(bounded(model, { 0.0, 0.0 }, bound, note) && bound <= 0.0 && bound >= -1.0e-9, "zero duals bound the model at 0");
    // tf's dual 2 leaves theta's reduced cost -1 against its infinite ceiling: repaired, still a bound
    check(bounded(model, { 1000.0, 2.0 }, bound, note) && bound <= 1001.0 && bound > 0.0 && note == "duals_zeroed=0 duals_repaired=1",
          "a dual that leaves a column unbounded below is repaired and the bound stays valid");
    // a ranged row 1 <= x <= 3, x in [0, 10] costing -2: the optimum is x = 3, -6
    OsiClpSolverInterface ranged;
    {
        CoinPackedMatrix matrix(false, 0, 0); matrix.setDimensions(0, 1);
        { CoinPackedVector row; row.insert(0, 1.0); matrix.appendRow(row); }
        const double columnLower[1] = { 0.0 }, columnUpper[1] = { 10.0 }, cost[1] = { -2.0 }, rowLower[1] = { 1.0 }, rowUpper[1] = { 3.0 };
        ranged.loadProblem(matrix, columnLower, columnUpper, cost, rowLower, rowUpper);
    }
    // dual -2 prices the upper side: 2 x (-3), x's reduced cost -2 + 2 = 0
    check(bounded(ranged, { -2.0 }, bound, note) && bound <= -6.0 && bound >= -6.0 - 1.0e-9,
          "a ranged row's negative dual prices its upper side: -6");
    // dual +2 prices the lower side: 2 x 1 + (-2 - 2) x 10 = -38, valid and weak
    check(bounded(ranged, { 2.0 }, bound, note) && bound <= -38.0 && bound >= -38.0 - 1.0e-9,
          "a ranged row's positive dual prices its lower side: -38");
    // a free column in no row with a cost: the model is unbounded below and no dual bounds it
    OsiClpSolverInterface free;
    {
        CoinPackedMatrix matrix(false, 0, 0); matrix.setDimensions(0, 2);
        { CoinPackedVector row; row.insert(0, 1.0); matrix.appendRow(row); }
        const double columnLower[2] = { 0.0, -inf }, columnUpper[2] = { 1.0, inf }, cost[2] = { 1.0, 1.0 };
        const double rowLower[1] = { 0.0 }, rowUpper[1] = { inf };
        free.loadProblem(matrix, columnLower, columnUpper, cost, rowLower, rowUpper);
        free.setIntParam(OsiNameDiscipline, 1);
        free.setColName(1, "w");
    }
    check(!bounded(free, { 0.0 }, bound, note) && note.find("'w'") != std::string::npos,
          "a free column in no row with a cost: no bound, the column named");
}

// THE SUM OF TWO CUTS, STORED. theta + 0.1 y >= b1 and theta + 0.2 y >= 0 with b1 = -0.29999999999999998 x 2^40 and y
// declared [-2^41, 0]. The exact sum of the coefficients is 0.1 + 0.2; the double 0.30000000000000004 lies above it,
// and over y <= 0 a coefficient above its exact value raises the row: the right-hand side comes down by at least the
// rounding times the column's reach, 2^-55 x 2^41. At (y, theta) = (-2^40, 2^-15) the exact sum of the two rows is
// met with equality; the stored sum keeps that point.
void testTheSumOfCutsIsStoredOverTheDomain()
{
    const double two40 = std::ldexp(1.0, 40);
    const double a = 0.1 + 0.2;
    const double b1 = -std::nextafter(a, 0.0) * two40;
    const double inf = std::numeric_limits<double>::infinity();
    const auto cut = [](double slope, double rhs, const char* column)
    {
        pf_Cut c; c.sense = ">="; c.rhs = rhs;
        c.coeffs.push_back({ pf_BendersThetaName(), 1.0 });
        c.coeffs.push_back({ column, slope });
        return c;
    };
    pf_Cut sum; std::string note;
    check(static_cast<bool>(pf_SumOptimalityCuts({ cut(0.1, b1, "y"), cut(0.2, 0.0, "y") }, { "y" }, { -2.0 * two40 }, { 0.0 }, sum, note)),
          "the two cuts are summed");
    double coefficient = std::nan("");
    for (const pf_CutCoefficient& c : sum.coeffs) if (c.name == "y") coefficient = c.value;
    check(coefficient == a, "y's coefficient stays the stored 0.30000000000000004: both of its bounds are finite");
    check(sum.rhs <= b1 - std::ldexp(1.0, -55) * std::ldexp(1.0, 41), "the right-hand side comes down by at least 2^-55 x 2^41");
    check(note.find(" stored_lowered=") == 0U && note.find("rounded=1 moved=0") != std::string::npos, "the note names the lowering");
    pf_ExactSum slack;
    slack.add(std::ldexp(1.0, -15));
    slack.addProduct(coefficient, -two40);
    slack.add(-sum.rhs);
    check(slack.known() && slack.sign() >= 0, "the stored sum keeps (-2^40, 2^-15), where the exact sum is met with equality");
    // one cut, and sums the doubles hold exactly: bit for bit, nothing noted
    check(pf_SumOptimalityCuts({ cut(0.1, b1, "y") }, { "y" }, { -2.0 * two40 }, { 0.0 }, sum, note) && sum.rhs == b1 && note.empty(),
          "one cut is its own sum, bit for bit");
    check(pf_SumOptimalityCuts({ cut(1.0, 3.0, "y"), cut(1.0, 4.0, "y") }, { "y" }, { -2.0 * two40 }, { 0.0 }, sum, note)
              && sum.rhs == 7.0 && note.empty(),
          "an exact sum is stored as summed");
    // y free: an inexact coefficient on a column with no finite bound refuses the sum, the column named
    const pf_Status refused = pf_SumOptimalityCuts({ cut(0.1, b1, "y"), cut(0.2, 0.0, "y") }, { "y" }, { -inf }, { inf }, sum, note);
    check(!refused && refused.error() && refused.error()->message.find("unbounded_rounding") != std::string::npos
              && refused.error()->message.find("'y'") != std::string::npos,
          "y free: the sum is refused, unbounded_rounding, y named");
    // y in (-inf, 0]: the coefficient moves below its exact value instead, nothing is lowered
    check(pf_SumOptimalityCuts({ cut(0.1, b1, "y"), cut(0.2, 0.0, "y") }, { "y" }, { -inf }, { 0.0 }, sum, note) && sum.rhs == b1
              && note.find("moved=1") != std::string::npos,
          "y in (-inf, 0]: the coefficient moves, the right-hand side stays");
    for (const pf_CutCoefficient& c : sum.coeffs) if (c.name == "y") coefficient = c.value;
    check(coefficient == std::nextafter(a, 0.0), "the moved coefficient is the double below the stored sum");
}

// THE OBJECTIVE'S CONSTANT, ENCLOSED. A column in no row, w, costs 0.1 at its bound 3 x 2^50: the product 0.1 x 3 x 2^50
// rounds up by 2^-5. With the row x + y >= b0, b0 = -0.29999999999999999 x 2^50, the recourse at y = 0 is exactly 2^-5;
// a cut that took the rounded constant as exact would stand above it. The constant's error is recorded and the cut's
// right-hand side comes down by it. A constant that is one exact product -- w costing 10 at its bound 1 -- has no error
// and moves nothing.
void testTheObjectiveConstantIsEnclosed()
{
    const double two50 = std::ldexp(1.0, 50);
    const double b0 = -std::nextafter(0.1 * 3.0, 0.0) * two50;
    for (const bool exact : { false, true })
    {
        OsiClpSolverInterface model;
        CoinPackedMatrix matrix(false, 0, 0); matrix.setDimensions(0, 3);
        { CoinPackedVector row; row.insert(0, 1.0); row.insert(1, 1.0); matrix.appendRow(row); }
        const double wBound = exact ? 1.0 : 3.0 * two50;
        const double columnLower[3] = { -1.0, -std::ldexp(1.0, 52), wBound };
        const double columnUpper[3] = { 1.0, model.getInfinity(), exact ? 2.0 : 4.0 * two50 };
        const double cost[3] = { 0.0, 1.0, exact ? 10.0 : 0.1 };
        const double rowLower[1] = { b0 }, rowUpper[1] = { model.getInfinity() };
        model.loadProblem(matrix, columnLower, columnUpper, cost, rowLower, rowUpper);
        std::map<std::string, int> nameToColumn;
        nameToColumn["y"] = 0; nameToColumn["x"] = 1; nameToColumn["w"] = 2;
        pf_LinkingSystem system;
        std::vector<char> rowSense;
        check(static_cast<bool>(pf_BuildLinkingSystem(model, std::vector<std::string>{ "y" }, nameToColumn, system, rowSense)),
              "the linking system is built");
        system.linkingLower = { -1.0 };
        system.linkingUpper = { 1.0 };
        pf_CutPayload payload;
        const double recourse = exact ? 10.0 + b0 : std::ldexp(1.0, -5);
        check(static_cast<bool>(pf_MakeOptimalityCut(system, std::vector<double>{ 1.0 }, rowSense, recourse, payload)), "the cut is made");
        bool noted = false;
        for (const std::string& d : payload.diagnostics) noted = noted || d.find("constant_lowered=") != std::string::npos;
        if (!exact)
        {
            check(system.objectiveConstantError > 0.0, "a rounded constant carries its error");
            check(payload.cut.rhs <= std::ldexp(1.0, -5) && noted, "the cut stands at or below the recourse 2^-5, the lowering named");
        }
        else
        {
            check(system.objectiveConstantError == 0.0 && !noted, "an exact constant carries no error and lowers nothing");
            check(payload.cut.rhs == 10.0 + b0, "the cut is the one the exact constant gives");
        }
    }
}

// THE STORED ROW'S OTHER BRANCHES, each judged with exact arithmetic.
void testTheStoredRowsOtherBranches()
{
    const double a2Stored = 1.0 + 0.3 * 3.0;     // 2^-54 below the exact 1 + 3 x 0.3
    const double two60 = std::ldexp(1.0, 60);
    const double b0 = a2Stored * two60;
    const double inf = std::numeric_limits<double>::infinity();
    const std::vector<char> rowSense{ 'G', 'G' };
    pf_AllocationPayload atZero;
    atZero.values.push_back({ "y1", 0.0 });
    atZero.values.push_back({ "y2", 0.0 });
    const auto negated = [&](double lower2, double upper2)
    {
        pf_LinkingSystem system = storedRowSystem(b0, lower2, upper2, true);
        system.rows = { { 1.0, -1.0 }, { 0.0, -3.0 } };
        return system;
    };
    // A COEFFICIENT STORED ABOVE ITS EXACT VALUE, ITS COLUMN WITH A NEGATIVE FLOOR. Rows y1 - y2 and -3 y2, the ray
    // (1, 0.3): y2's coefficient is -a2, stored 2^-54 above the exact -(1 + 3 x 0.3); over y2 in [-2^60, 0] it raises the
    // row by up to 2^-54 x 2^60 = 64, so the right-hand side comes down by at least 64 and (-64, -2^60), on the exact
    // boundary, is kept.
    {
        pf_Cut cut; pf_RayOrientation orientation;
        pf_MakeOrientedFeasibilityCut(negated(-two60, 0.0), { 1.0, 0.3 }, rowSense, atZero, cut, orientation);
        check(orientation.storedLowering >= 64.0 && orientation.storedRounded == 1U && orientation.storedMoved == 0U,
              "a coefficient stored above its exact value over a negative floor lowers the right-hand side by at least 64");
        check(storedSlackSign(cut, -64.0, -two60, 0.0) >= 0, "and the stored row keeps (-64, -2^60)");
    }
    // THE MOVE DOWN. The same with y2 in (-inf, 0]: no floor to lower against, so the coefficient moves below its exact
    // value -- the double below -a2 -- and nothing is lowered.
    {
        pf_Cut cut; pf_RayOrientation orientation;
        pf_MakeOrientedFeasibilityCut(negated(-inf, 0.0), { 1.0, 0.3 }, rowSense, atZero, cut, orientation);
        check(orientation.storedMoved == 1U && orientation.storedLowering == 0.0 && cut.rhs == b0 && cut.coeffs.size() == 2U
                  && cut.coeffs[1].value == std::nextafter(-a2Stored, -inf),
              "y2 in (-inf, 0]: its coefficient moves down to the double below -1.9, the right-hand side stays");
    }
    // A RIGHT-HAND SIDE STORED ABOVE ITS EXACT VALUE. Rows y >= 0.1 and y >= 0.2, the ray (1, 1), y in [0, 1]: the exact
    // right-hand side is 0.1 + 0.2, stored 0.30000000000000004 above it; the row stored comes down below that double and
    // stands at or below the exact sum.
    {
        pf_LinkingSystem system;
        system.linkingNames = { "y" };
        system.rowRhs = { 0.1, 0.2 };
        system.rows = { { 1.0 }, { 1.0 } };
        system.linkingLower = { 0.0 };
        system.linkingUpper = { 1.0 };
        pf_AllocationPayload atNothing;
        atNothing.values.push_back({ "y", 0.0 });
        pf_Cut cut; pf_RayOrientation orientation;
        pf_MakeOrientedFeasibilityCut(system, { 1.0, 1.0 }, rowSense, atNothing, cut, orientation);
        check(cut.rhs < 0.1 + 0.2, "a right-hand side stored above its exact value comes down");
        pf_ExactSum exact;
        exact.add(0.1); exact.add(0.2); exact.add(-cut.rhs);
        check(exact.known() && exact.sign() >= 0, "and stands at or below the exact 0.1 + 0.2");
    }
    // THE OPTIMALITY CUT REFUSED. y2 free and its coefficient inexact: the optimality cut cannot be stored valid, and is
    // refused with the column named rather than sent as formed.
    {
        pf_CutPayload payload;
        const pf_Status made = pf_MakeOptimalityCut(storedRowSystem(b0, -inf, inf, true), { 1.0, 0.3 }, rowSense, b0, payload);
        check(!made && made.error() && made.error()->message.find("unbounded_rounding") != std::string::npos
                  && made.error()->message.find("'y2'") != std::string::npos,
              "an optimality cut the rule cannot store is refused, unbounded_rounding, y2 named");
    }
    // A LOWERED FEASIBILITY CUT IS TESTED AGAIN. Rows y1 + y2 >= 1 and 3 y2 >= 0, the ray (1, 0.3), y2 in [0, 2^60], y-hat
    // = (0, 0): the cut 1 y1 + 1.9 y2 >= 1 is violated at y-hat, but its lowering (at least 64) takes the right-hand side
    // below 0: the stored row no longer cuts off y-hat, and the round is told so.
    {
        pf_LinkingSystem system = storedRowSystem(1.0, 0.0, two60, true);
        pf_Cut cut; pf_RayOrientation orientation;
        pf_MakeOrientedFeasibilityCut(system, { 1.0, 0.3 }, rowSense, atZero, cut, orientation);
        check(!orientation.certifies && orientation.deliveredFailure.find("insufficient_separation") == 0U,
              "a cut its lowering leaves unviolated at y-hat certifies nothing: insufficient_separation");
    }
}

// The floor over a column box is never above the box's true minimum: costs -1e16, -1 and 1e16 over [0, 1], [0, 1] and
// [1, 1] have the minimum -1e16 - 1 + 1e16 = -1, which a sum rounded to nearest reads as 0; and 0.1 + 0.2, whose
// nearest double stands above the exact sum of the two doubles, is taken at or below it.
void testTheFloorIsRoundedDown()
{
    std::string unbounded;
    const double cancelling = pf_ObjectiveFloorOverBounds(
        { "a", "b", "c" }, { -1.0e16, -1.0, 1.0e16 }, { 0.0, 0.0, 1.0 }, { 1.0, 1.0, 1.0 }, 0.0, unbounded);
    std::printf("  the floor of -1e16 a - b + 1e16 c, a and b in [0, 1], c = 1: %.17g\n", cancelling);
    check(cancelling <= -1.0, "the floor is at or below the box's minimum, -1");
    check(cancelling >= -1.0 - 1.0e-9, "... and is that minimum");
    const double tenths = pf_ObjectiveFloorOverBounds(
        { "a", "b" }, { 1.0, 1.0 }, { 0.1, 0.2 }, { 1.0, 1.0 }, 0.0, unbounded);
    pf_ExactSum excess;
    excess.add(0.1);
    excess.add(0.2);
    excess.add(-tenths);
    std::printf("  the floor of a + b over a in [0.1, 1], b in [0.2, 1]: %.17g\n", tenths);
    check(excess.sign() >= 0, "the floor 0.1 + 0.2 is at or below the exact sum of the two doubles");
}

// Each term's bound is taken from its cost's sign, never from two rounded products: a cost of -(1 + 2^-52) over
// [2 - 2^-51, 2 - 2^-52] rounds both products to -2, and the box's minimum is c x ub, -2 - 2^-52 + 2^-104. The floor is
// at or below that exact product; so for the box [4 - 2^-50, 4 - 2^-51], and for a cost of +(1 + 2^-52), at or below c
// x lb.
void testTheFloorTakesEachBoundFromItsCost()
{
    std::string unbounded;
    const double negative = -(1.0 + std::ldexp(1.0, -52));
    const double positive = 1.0 + std::ldexp(1.0, -52);
    const struct { double cost, lb, ub; const char* box; } cases[] = {
        { negative, 2.0 - std::ldexp(1.0, -51), 2.0 - std::ldexp(1.0, -52), "-(1+2^-52) over [2-2^-51, 2-2^-52]" },
        { negative, 4.0 - std::ldexp(1.0, -50), 4.0 - std::ldexp(1.0, -51), "-(1+2^-52) over [4-2^-50, 4-2^-51]" },
        { positive, 2.0 - std::ldexp(1.0, -51), 2.0 - std::ldexp(1.0, -52), "+(1+2^-52) over [2-2^-51, 2-2^-52]" },
    };
    for (const auto& one : cases)
    {
        const double floor = pf_ObjectiveFloorOverBounds({ "x" }, { one.cost }, { one.lb }, { one.ub }, 0.0, unbounded);
        const double bound = one.cost < 0.0 ? one.ub : one.lb;   // where c x is least over the box
        pf_ExactSum excess;          // c x bound - floor, exactly
        excess.addProduct(one.cost, bound);
        excess.add(-floor);
        std::printf("  the floor of %s: %.17g (the products %.17g and %.17g; the minimum c x %s, exactly %s the floor)\n",
                    one.box, floor, one.cost * one.lb, one.cost * one.ub, one.cost < 0.0 ? "ub" : "lb",
                    excess.sign() > 0 ? "above" : excess.sign() == 0 ? "at" : "BELOW");
        check(excess.sign() >= 0, "the floor is at or below the box's exact minimum");
    }
}

int main(int argc, char** argv)
{
    // One mode per rule of the cut layer the resource master's bound and rows rest on.
    const std::map<std::string, void (*)()> pf_Modes = {
        { "dual_bound", testTheDualBoundOfAModel },
        { "sum_of_cuts", testTheSumOfCutsIsStoredOverTheDomain },
        { "objective_constant", testTheObjectiveConstantIsEnclosed },
        { "floor_rounded_down", testTheFloorIsRoundedDown },
        { "floor_by_cost_sign", testTheFloorTakesEachBoundFromItsCost },
    };
    if (argc > 1 && pf_Modes.count(argv[1]) != 0U)
    {
        pf_Modes.at(argv[1])();
        std::printf("%s %s\n", argv[1], g_Failures == 0 ? "passed" : "FAILED");
        return g_Failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
    }
    if (argc > 1 && std::string(argv[1]) == "stored_row")
    {
        testTheStoredRowHoldsOverTheDomain();
        testTheStoredRowsOtherBranches();
        std::printf("%s\n", g_Failures == 0 ? "stored_row passed" : "stored_row FAILED");
        return g_Failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
    }
    if (argc > 1 && std::string(argv[1]) == "clamp_then_orient")
    {
        testTheRayIsOrientedAfterItsClamp();
        std::printf("%s\n", g_Failures == 0 ? "clamp_then_orient passed" : "clamp_then_orient FAILED");
        return g_Failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
    }
    if (argc > 1 && std::string(argv[1]) == "row_signs")
    {
        testOptimalityCutJudgesTheRowsSenses();
        std::printf("%s\n", g_Failures == 0 ? "row_signs passed" : "row_signs FAILED");
        return g_Failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
    }
    if (argc > 1 && std::string(argv[1]) == "free_column")
    {
        testFreeRecourseColumnTakesItsImpliedBound();
        std::printf("%s\n", g_Failures == 0 ? "free_column passed" : "free_column FAILED");
        return g_Failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
    }
    if (argc > 1 && std::string(argv[1]) == "allocation_snap")
    {
        testAllocationAtItsBoundByOneRounding();
        std::printf("%s\n", g_Failures == 0 ? "allocation_snap passed" : "allocation_snap FAILED");
        return g_Failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
    }
    if (argc > 1 && std::string(argv[1]) == "allocated_domain")
    {
        testAllocationOutsideTheDomainIsRefused();
        std::printf("%s\n", g_Failures == 0 ? "allocated_domain passed" : "allocated_domain FAILED");
        return g_Failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
    }
    // a case name this program does not know is a failure, not the default suite: a misspelled registration fails
    if (argc > 1)
    {
        std::printf("unknown case '%s'\n", argv[1]);
        return EXIT_FAILURE;
    }
    testFeasibilityCutMatchesHandArithmetic();
    testFeasibilityCutIsTwoSided();
    testRayScaleInvariance();
    testDegenerateRayIsRefused();
    testOptimalityCutMatchesHandArithmetic();
    testOptimalityCutIdentity();
    testLinkingSystemBuiltFromTheModelMatchesTheMemo();
    testInfeasibleAllocationThroughTheSolver();
    testFeasibleAllocationThroughTheSolver();
    testBoundRestoration();
    testUnknownAllocationNameIsRefused();
    testRecourseFloorIsZ52sArithmetic();
    testTheIdentityCarriesTheObjectiveConstant();
    testTheIdentityIsRelative();
    testACertificateIsOrientedByWhatItCertifies();
    testTheSolverRayIsOrientedOnEqualityRows();  // the Clp arm
    testTheCertificateFlagTravels();
    testNoiseIsClampedAndACertificateUntouched();
    testTheInstallTestIsScaleInvariant();
    testAllocationOutsideTheDomainIsRefused();

    if (g_Failures != 0)
    {
        std::printf("pf_BendersCuts tests FAILED (%d)\n", g_Failures);
        return EXIT_FAILURE;
    }
    std::printf("pf_BendersCuts tests passed\n");
    return EXIT_SUCCESS;
}
