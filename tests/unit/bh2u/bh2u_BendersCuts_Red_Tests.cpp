//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// The column bounds restored after an allocation is pinned, and the orientation of a
// Farkas ray.
//
// THE BOUNDS. pf_FixVariablesByAllocation() pins each allocated column and
// saves its bounds for pf_RestoreColumnBounds() to replay. This build's OsiClp
// returns the model's own bound arrays and setColBounds() mutates them in
// place, and the child's name map is not injective -- a .tbl alias and the MPS
// spelling of one variable resolve to one column -- so a snapshot read through
// the live pointers would save, for a second entry naming the same column, the
// value the first entry just wrote, and the restore would pin the column there.
// The function copies both arrays before its loop. WHAT THIS FILE CHECKS is the
// invariant that function's comment states: the next round's allocation is
// applied to the model as authored, not to the model as the previous round
// left it -- over an allocation that names one column twice, over two rounds,
// and in the injective case (the control).
//
// THE RAY. pf_FarkasRayFromSolver() orients a ray by what it certifies (the
// rows cannot hold at the pinned columns), never by a vote over its signs. The
// route to a mixed-sign ray is an EQUALITY row, whose multiplier is free in
// sign and which pf_BuildLinkingSystem() admits; the recourse model below has
// a >= row and an equality row. The case checks that the cut made from its ray
// does not exclude the feasible allocation y = 2 and still excludes the point
// that produced it (a refused ray would satisfy the case as well).
//
// Every check passes on today's code.

#include "pf_BendersCuts.h"

#include <coin/OsiClpSolverInterface.hpp>
#include <coin/CoinPackedMatrix.hpp>
#include <coin/CoinPackedVector.hpp>

#include <iostream>
#include <map>
#include <string>
#include <vector>

namespace
{

int g_Checks = 0;
int g_Failures = 0;

void check(bool condition, const std::string& what)
{
    g_Checks++;
    if (!condition)
    {
        g_Failures++;
        std::cout << "FAIL  " << what << "\n";
    }
    else
    {
        std::cout << "ok    " << what << "\n";
    }
}

void checkNear(double actual, double expected, const std::string& what)
{
    const double difference = actual - expected;
    const bool close = (difference <= 1.0e-9) && (difference >= -1.0e-9);
    g_Checks++;
    if (!close)
    {
        g_Failures++;
        std::cout << "FAIL  " << what << " (expected " << expected
                  << ", got " << actual << ")\n";
    }
    else
    {
        std::cout << "ok    " << what << "\n";
    }
}

//---------------------------------------------------------------------------
// One column, authored bounds [0, 10], reachable under two names -- the long
// .tbl spelling and the short MPS spelling, exactly as the child's alias map
// registers them.
//---------------------------------------------------------------------------
void buildAliasedModel(OsiClpSolverInterface& solver,
                       std::map<std::string, int>& nameToColumn)
{
    CoinPackedMatrix matrix(false, 0, 0);
    matrix.setDimensions(0, 2);

    CoinPackedVector row;
    row.insert(0, 1.0);
    row.insert(1, 1.0);
    matrix.appendRow(row);

    const double columnLower[2] = { 0.0, 0.0 };
    const double columnUpper[2] = { 10.0, 10.0 };
    const double objective[2]   = { 1.0, 1.0 };
    const double rowLower[1]    = { 0.0 };
    const double rowUpper[1]    = { 1.0e30 };

    solver.loadProblem(matrix, columnLower, columnUpper, objective, rowLower, rowUpper);
    solver.setObjSense(1.0);
    solver.messageHandler()->setLogLevel(0);

    nameToColumn.clear();
    nameToColumn["allocated_capacity"] = 0;   // the .tbl full name
    nameToColumn["y1"]                 = 0;   // the MPS short name, SAME column
    nameToColumn["y2"]                 = 1;
}

//---------------------------------------------------------------------------
// Pin an allocation that names one column twice, then restore. The
// authored bounds must come back.
//---------------------------------------------------------------------------
void testRestoreReturnsTheAuthoredBounds()
{
    OsiClpSolverInterface solver;
    std::map<std::string, int> nameToColumn;
    buildAliasedModel(solver, nameToColumn);

    checkNear(solver.getColLower()[0], 0.0, "column 0 starts at lower 0");
    checkNear(solver.getColUpper()[0], 10.0, "column 0 starts at upper 10");

    pf_AllocationPayload allocation;
    allocation.values.push_back({ "allocated_capacity", 3.0 });
    allocation.values.push_back({ "y1", 7.0 });

    std::vector<pf_SavedColumnBound> saved;
    const pf_Status fixed =
        pf_FixVariablesByAllocation(solver, allocation, nameToColumn, saved);
    check(static_cast<bool>(fixed),
          "the fix succeeds (nothing in the pipeline refuses two names "
          "for one column)");

    std::cout << "      saved entries:";
    for (std::size_t i = 0U; i < saved.size(); ++i)
    {
        std::cout << " {col=" << saved[i].column << ", lo=" << saved[i].lower
                  << ", hi=" << saved[i].upper << "}";
    }
    std::cout << "\n";

    pf_RestoreColumnBounds(solver, saved);

    std::cout << "      after restore: column 0 bounds ["
              << solver.getColLower()[0] << ", " << solver.getColUpper()[0] << "]\n";

    checkNear(solver.getColLower()[0], 0.0,
              "after restore, column 0's authored LOWER bound 0 is back");
    checkNear(solver.getColUpper()[0], 10.0,
              "after restore, column 0's authored UPPER bound 10 is back");
}

//---------------------------------------------------------------------------
// The consequence stated as the round-to-round invariant: a second round that
// pins the same column to a different value and restores must ALSO come back
// to the authored bounds, rather than to whatever round one left behind.
//---------------------------------------------------------------------------
void testTwoRoundsLeaveTheModelAsAuthored()
{
    OsiClpSolverInterface solver;
    std::map<std::string, int> nameToColumn;
    buildAliasedModel(solver, nameToColumn);

    for (int round = 1; round <= 2; ++round)
    {
        pf_AllocationPayload allocation;
        allocation.values.push_back({ "allocated_capacity", 1.0 * round });
        allocation.values.push_back({ "y1", 2.0 * round });

        std::vector<pf_SavedColumnBound> saved;
        pf_FixVariablesByAllocation(solver, allocation, nameToColumn, saved);
        pf_RestoreColumnBounds(solver, saved);

        std::cout << "      after round " << round << ": column 0 bounds ["
                  << solver.getColLower()[0] << ", "
                  << solver.getColUpper()[0] << "]\n";
    }

    checkNear(solver.getColLower()[0], 0.0,
              "after two rounds the authored LOWER bound is still 0");
    checkNear(solver.getColUpper()[0], 10.0,
              "after two rounds the authored UPPER bound is still 10");
}

//---------------------------------------------------------------------------
// The control: the ordinary injective case must keep working exactly as
// pf_BendersCuts_Tests::testBoundRestoration already pins it.
//---------------------------------------------------------------------------
void testTheInjectiveCaseIsUnaffected()
{
    OsiClpSolverInterface solver;
    std::map<std::string, int> nameToColumn;
    buildAliasedModel(solver, nameToColumn);

    pf_AllocationPayload allocation;
    allocation.values.push_back({ "y1", 3.0 });
    allocation.values.push_back({ "y2", 4.0 });

    std::vector<pf_SavedColumnBound> saved;
    check(static_cast<bool>(
              pf_FixVariablesByAllocation(solver, allocation, nameToColumn, saved)),
          "control: a one-name-per-column allocation is fixed");
    checkNear(solver.getColLower()[0], 3.0, "control: column 0 is pinned at 3");
    checkNear(solver.getColLower()[1], 4.0, "control: column 1 is pinned at 4");

    pf_RestoreColumnBounds(solver, saved);
    checkNear(solver.getColLower()[0], 0.0, "control: column 0 restores to 0");
    checkNear(solver.getColUpper()[0], 10.0, "control: column 0 restores to 10");
    checkNear(solver.getColLower()[1], 0.0, "control: column 1 restores to 0");
    checkNear(solver.getColUpper()[1], 10.0, "control: column 1 restores to 10");
}


//---------------------------------------------------------------------------
// A recourse model over one recourse column x and one linking column y:
//
//     R1 (>=):   x + y >= 1
//     R2 ( =):   x     = 0
//     x, y >= 0
//
// Pinning y makes it feasible exactly when y >= 1. The correct Farkas
// certificate at y = 0 puts multiplier 1 on R1 and yields the cut y >= 1, which
// cuts off y = 0 and admits every serveable allocation.
//---------------------------------------------------------------------------
void buildEqualityRecourseModel(OsiClpSolverInterface& solver,
                                std::map<std::string, int>& nameToColumn)
{
    CoinPackedMatrix matrix(false, 0, 0);
    matrix.setDimensions(0, 2);          // x, y
    {
        CoinPackedVector row; row.insert(0, 1.0); row.insert(1, 1.0);
        matrix.appendRow(row);           // R1: x + y >= 1
    }
    {
        CoinPackedVector row; row.insert(0, 1.0);
        matrix.appendRow(row);           // R2: x = 0
    }

    const double columnLower[2] = { 0.0, 0.0 };
    const double columnUpper[2] = { 1.0e30, 1.0e30 };
    const double objective[2]   = { 0.0, 0.0 };
    const double rowLower[2]    = { 1.0, 0.0 };
    const double rowUpper[2]    = { 1.0e30, 0.0 };

    solver.loadProblem(matrix, columnLower, columnUpper, objective, rowLower, rowUpper);
    solver.setObjSense(1.0);
    solver.messageHandler()->setLogLevel(0);

    nameToColumn.clear();
    nameToColumn["x"] = 0;
    nameToColumn["y"] = 1;
}

void testAMixedSignRayDoesNotProduceACutThatExcludesAFeasiblePoint()
{
    OsiClpSolverInterface solver;
    std::map<std::string, int> nameToColumn;
    buildEqualityRecourseModel(solver, nameToColumn);

    std::vector<std::string> linkingNames;
    linkingNames.push_back("y");

    pf_LinkingSystem system;
    std::vector<char> rowSense;
    const pf_Status built =
        pf_BuildLinkingSystem(solver, linkingNames, nameToColumn, system, rowSense);
    check(static_cast<bool>(built),
          "the linking system is built (pf_BuildLinkingSystem admits the "
          "equality row at pf_BendersCuts.cpp:530)");
    if (!built) return;

    std::cout << "      row senses:";
    for (std::size_t i = 0U; i < rowSense.size(); ++i) std::cout << " " << rowSense[i];
    std::cout << "\n";

    // Round one's allocation, y = 0, which this child cannot serve.
    pf_AllocationPayload infeasibleAllocation;
    infeasibleAllocation.values.push_back({ "y", 0.0 });

    std::vector<pf_SavedColumnBound> saved;
    const pf_Status fixed = pf_FixVariablesByAllocation(
        solver, infeasibleAllocation, nameToColumn, saved);
    check(static_cast<bool>(fixed), "y is fixed to 0");
    if (!fixed) return;

    solver.initialSolve();
    check(solver.isProvenPrimalInfeasible(),
          "the recourse LP is infeasible at y = 0, so a Farkas ray is "
          "what the child must answer with");

    std::vector<double> ray;
    const pf_Status extracted = pf_FarkasRayFromSolver(solver, rowSense, ray);

    std::cout << "      pf_FarkasRayFromSolver -> "
              << (extracted ? "success" : "refused") << "  ray =";
    for (std::size_t i = 0U; i < ray.size(); ++i) std::cout << " " << ray[i];
    std::cout << "\n";

    pf_RestoreColumnBounds(solver, saved);

    // A refused ray would satisfy the case as well (pf_FarkasRayFromSolver()
    // orients a ray rather than refusing it), so a refusal ends the case here.
    if (!extracted)
    {
        check(true,
              "a mixed-sign ray is refused, as pf_BendersCuts.cpp:422-426 "
              "says it is");
        return;
    }

    bool anyPositive = false;
    bool anyNegative = false;
    for (std::size_t i = 0U; i < ray.size(); ++i)
    {
        if (ray[i] >  1.0e-9) anyPositive = true;
        if (ray[i] < -1.0e-9) anyNegative = true;
    }
    std::cout << "      ray is " << ((anyPositive && anyNegative) ? "MIXED" : "uniform")
              << " after the per-row orientation\n";

    pf_Cut cut;
    const pf_Status made = pf_MakeFeasibilityCut(system, ray, cut);
    check(static_cast<bool>(made),
          "pf_MakeFeasibilityCut accepts the ray (it applies no sign "
          "check of its own)");
    if (!made) return;

    std::cout << "      cut:";
    for (std::size_t i = 0U; i < cut.coeffs.size(); ++i)
    {
        std::cout << " " << cut.coeffs[i].value << "*" << cut.coeffs[i].name;
    }
    std::cout << " " << cut.sense << " " << cut.rhs << "\n";

    // y = 2 IS serveable: with y pinned to 2 the recourse LP has x = 0 and
    // R1 reads 0 + 2 >= 1. A feasibility cut may not exclude it.
    pf_AllocationPayload feasibleAllocation;
    feasibleAllocation.values.push_back({ "y", 2.0 });

    const double slack = pf_CutSlackAt(cut, feasibleAllocation);
    std::cout << "      slack of the derived cut at the FEASIBLE allocation y=2: "
              << slack << "\n";

    check(slack >= -1.0e-9,
          "the derived feasibility cut ADMITS a serveable allocation "
          "(y = 2). A negative slack at a feasible point is a cut built from a "
          "vector that is not a Farkas certificate");

    // And the cut it is supposed to be must still exclude the point that
    // produced it, so a repair cannot satisfy the assertion above by emitting
    // a vacuous row.
    const double slackAtZero = pf_CutSlackAt(cut, infeasibleAllocation);
    std::cout << "      slack of the derived cut at the INFEASIBLE allocation y=0: "
              << slackAtZero << "\n";
    check(slackAtZero < 0.0,
          "and it still EXCLUDES the allocation the child could not "
          "serve (y = 0)");
}

} // namespace

int main()
{
    std::cout << "bh2u_BendersCuts_Red tests: the restore applies the authored "
                 "bounds when an allocation names one column twice, and a ray "
                 "is oriented by what it certifies\n";

    testRestoreReturnsTheAuthoredBounds();
    testTwoRoundsLeaveTheModelAsAuthored();
    testTheInjectiveCaseIsUnaffected();
    testAMixedSignRayDoesNotProduceACutThatExcludesAFeasiblePoint();

    std::cout << g_Checks << " checks, " << g_Failures << " failures\n";
    if (g_Failures != 0)
    {
        std::cout << "bh2u_BendersCuts_Red: RED (the finding reproduces)\n";
        return 1;
    }
    std::cout << "bh2u_BendersCuts_Red: GREEN (the finding does not reproduce)\n";
    return 0;
}
