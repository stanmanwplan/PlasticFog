//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_ResourceRules_Tests.cpp -- RULES OF THE RESOURCE PATH'S CUTS, held on the product's own builders
// (pf_BendersCuts.h) over a model solved by Clp, as a resource child builds them.
//
// The cut arithmetic's page writes the recourse columns as "at least zero, no ceiling". A model may hold a recourse
// column by any bound, and may charge the allocated column a cost of its own; a cut is valid for EVERY allocation only
// with those columns' terms beside the rows'. Each case solves a small model at one allocation, builds the cut, and
// then asks other allocations what the truth is.
//
//   pf_ResourceRules_Tests farkas_bounds     a Farkas cut counts what a capped recourse column can still give
//   pf_ResourceRules_Tests cut_bounds        an optimality cut counts a recourse column held at its ceiling
//   pf_ResourceRules_Tests cut_cost          an optimality cut counts the allocated column's own cost
//   pf_ResourceRules_Tests end_gap           a resource envelope's `optimal` obeys the gap
//   pf_ResourceRules_Tests end_budget        a limit that left neither bound nor incumbent is `unknown`
//   pf_ResourceRules_Tests end_unbounded     an unbounded cut master proves nothing about the problem
//   pf_ResourceRules_Tests cut_shape         an optimality cut is valid only as it is aggregated: >=, the epigraph once at 1
//   pf_ResourceRules_Tests aggregate_terms   the aggregate row needs every child's term
//   pf_ResourceRules_Tests answer_cost       a parent's incumbent adds the cost its child's point attains

#include "pf_BendersCuts.h"
#include "pf_ResourceEnvelope_Types.h"
#include "pf_ResourceRules.h"

#include <coin/CoinPackedMatrix.hpp>
#include <coin/CoinPackedVector.hpp>
#include <coin/OsiClpSolverInterface.hpp>

#include <cmath>
#include <iostream>
#include <limits>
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

pf_AllocationPayload allocationOf(double y)
{
    pf_AllocationPayload allocation;
    pf_AllocationValue value;
    value.name = "y";
    value.value = y;
    allocation.values.push_back(value);
    return allocation;
}

// One row over the columns given, x_0 + x_1 + ... >= 5, the last column being the allocated one, y.
void loadOneRowModel(OsiClpSolverInterface& solver, int columns, const double* lower, const double* upper,
                     const double* cost, std::map<std::string, int>& nameToColumn)
{
    CoinPackedMatrix matrix(false, 0.0, 0.0);
    matrix.setDimensions(0, columns);
    CoinPackedVector row;
    for (int j = 0; j < columns; j++) row.insert(j, 1.0);
    matrix.appendRow(row);
    const double rowLower[1] = {5.0};
    const double rowUpper[1] = {solver.getInfinity()};
    solver.loadProblem(matrix, lower, upper, cost, rowLower, rowUpper);
    solver.setObjSense(1.0);
    solver.messageHandler()->setLogLevel(0);
    nameToColumn.clear();
    nameToColumn["y"] = columns - 1;
}

// The model's recourse at one allocation: solved afresh, the allocation pinned and then put back.
bool recourseAt(OsiClpSolverInterface& solver, const std::map<std::string, int>& nameToColumn, double y,
                bool& feasible, double& value)
{
    std::vector<pf_SavedColumnBound> saved;
    if (!pf_FixVariablesByAllocation(solver, allocationOf(y), nameToColumn, saved)) return false;
    solver.initialSolve();
    feasible = solver.isProvenOptimal();
    value = feasible ? solver.getObjValue() : 0.0;
    return static_cast<bool>(pf_RestoreColumnBounds(solver, saved));
}

double cutValueAt(const pf_Cut& cut, double y)
{
    // the least theta the row allows at y (an optimality row), or the row's violation there (a feasibility row)
    double activity = 0.0;
    for (std::size_t i = 0U; i < cut.coeffs.size(); ++i)
    {
        if (cut.coeffs[i].name == "y") activity += cut.coeffs[i].value * y;
    }
    return cut.rhs - activity;
}

//---------------------------------------------------------------------------
// x in [0, 3] (a ceiling held as a BOUND), y allocated:   x + y >= 5.
// A recourse exists exactly where y >= 2. At y = 1 the model is infeasible; the ray's cut must cut off y = 1 and
// must NOT cut off y = 2 or y = 2.5. The rows alone say y >= 5.
//---------------------------------------------------------------------------
void caseFarkasBounds()
{
    OsiClpSolverInterface solver;
    std::map<std::string, int> nameToColumn;
    const double lower[2] = {0.0, 0.0}, upper[2] = {3.0, solver.getInfinity()}, cost[2] = {1.0, 0.0};
    loadOneRowModel(solver, 2, lower, upper, cost, nameToColumn);

    pf_LinkingSystem system;
    std::vector<char> rowSense;
    check(static_cast<bool>(pf_BuildLinkingSystem(solver, std::vector<std::string>(1, "y"), nameToColumn, system, rowSense)),
          "the linking system is built from the model");

    const pf_AllocationPayload allocation = allocationOf(1.0);
    std::vector<pf_SavedColumnBound> saved;
    check(static_cast<bool>(pf_FixVariablesByAllocation(solver, allocation, nameToColumn, saved)), "the allocation y = 1 is applied");
    solver.initialSolve();
    check(solver.isProvenPrimalInfeasible(), "at y = 1 the model has no recourse (x would have to be 4, its ceiling is 3)");
    std::vector<double> ray;
    check(static_cast<bool>(pf_FarkasRayFromSolver(solver, rowSense, ray)), "the solver gives its ray");
    pf_Cut cut;
    pf_RayOrientation orientation;
    check(static_cast<bool>(pf_MakeOrientedFeasibilityCut(system, ray, rowSense, allocation, cut, orientation)), "the cut is built");
    (void)pf_RestoreColumnBounds(solver, saved);

    std::cout << "      cut: " << (cut.coeffs.empty() ? 0.0 : cut.coeffs[0].value) << " y >= " << cut.rhs
              << "  certifies=" << (orientation.certifies ? 1 : 0) << "\n";
    check(orientation.certifies, "the ray certifies: its cut is violated at y = 1");
    check(cutValueAt(cut, 1.0) > 1.0e-9, "y = 1 is cut off");
    bool feasible = false;
    double value = 0.0;
    check(recourseAt(solver, nameToColumn, 2.5, feasible, value) && feasible, "y = 2.5 has a recourse (x = 2.5)");
    check(cutValueAt(cut, 2.5) <= 1.0e-9, "and the cut does NOT cut off y = 2.5");
    check(recourseAt(solver, nameToColumn, 2.0, feasible, value) && feasible, "y = 2 has a recourse (x = 3, its ceiling)");
    check(cutValueAt(cut, 2.0) <= 1.0e-9, "and the cut does not cut off y = 2: the ceiling's 3 is counted");
    check(cutValueAt(cut, 1.9) > 1.0e-9, "y = 1.9, which has none, is cut off");
}

//---------------------------------------------------------------------------
// x in [0, 3] at cost 1, w >= 0 at cost 10, y allocated:   x + w + y >= 5.
// At y = 1: x = 3 (its ceiling), w = 1, recourse 13, dual 10. The cut must state 13 at y = 1 and stay at or below the
// true recourse everywhere: at y = 4 the truth is 1 (x = 1). The rows alone say theta >= 50 - 10 y: 40 at y = 1.
//---------------------------------------------------------------------------
void caseCutBounds(bool pf_referenceAvailable = true, bool* pf_referenceRefused = nullptr)
{
    OsiClpSolverInterface solver;
    std::map<std::string, int> nameToColumn;
    const double lower[3] = {0.0, 0.0, 0.0}, upper[3] = {3.0, solver.getInfinity(), solver.getInfinity()}, cost[3] = {1.0, 10.0, 0.0};
    loadOneRowModel(solver, 3, lower, upper, cost, nameToColumn);

    pf_LinkingSystem system;
    std::vector<char> rowSense;
    check(static_cast<bool>(pf_BuildLinkingSystem(solver, std::vector<std::string>(1, "y"), nameToColumn, system, rowSense)),
          "the linking system is built from the model");

    std::vector<pf_SavedColumnBound> saved;
    check(static_cast<bool>(pf_FixVariablesByAllocation(solver, allocationOf(1.0), nameToColumn, saved)), "the allocation y = 1 is applied");
    solver.initialSolve();
    check(solver.isProvenOptimal(), "at y = 1 the recourse is solved");
    const double recourse = solver.getObjValue();
    std::vector<double> duals;
    check(static_cast<bool>(pf_RowDualsFromSolver(solver, rowSense, duals)), "the solver gives its duals");
    pf_CutPayload payload;
    const pf_Status made = pf_MakeOptimalityCut(system, duals, recourse, payload);
    (void)pf_RestoreColumnBounds(solver, saved);
    check(static_cast<bool>(made), "the cut is built");
    if (!made) return;

    std::cout << "      recourse(1)=" << recourse << "  cut at y=1: theta >= " << cutValueAt(payload.cut, 1.0)
              << "  at y=4: theta >= " << cutValueAt(payload.cut, 4.0) << "\n";
    check(std::fabs(recourse - 13.0) < 1.0e-9, "the recourse at y = 1 is 13 (x at its ceiling 3, w = 1)");
    check(pf_CheckOptimalityCutIdentity(payload, system, std::vector<double>(1, 1.0), 1.0e-6),
          "the cut states the engine's recourse at the allocation it was built at");
    unsigned pf_compared = 0U;
    for (double y = 0.0; y <= 6.0; y += 0.5)
    {
        bool feasible = false;
        double truth = 0.0;
        const bool pf_solved = pf_referenceAvailable && recourseAt(solver, nameToColumn, y, feasible, truth);
        check(pf_solved && feasible && std::isfinite(truth),
              "the reference is finite and optimal at y = " + std::to_string(y));
        if (!pf_solved || !feasible || !std::isfinite(truth))
        {
            if (pf_referenceRefused != nullptr) *pf_referenceRefused = true;
            return;
        }
        ++pf_compared;
        if (cutValueAt(payload.cut, y) > truth + 1.0e-7)
        {
            check(false, "the cut is at or below the true recourse at every allocation (it is above it at y = " + std::to_string(y) + ")");
            return;
        }
    }
    check(pf_compared == 13U, "the cut was compared with thirteen finite optimal references from 0 to 6");
}

//---------------------------------------------------------------------------
// x >= 0 at cost 1, y allocated AND charged 2 in this model:   x + y >= 5.
// At y = 1: x = 4, and the engine's recourse is 4 + 2 = 6. The cut must state 6 at y = 1, and the truth elsewhere:
// 5 - y + 2 y = 5 + y for y <= 5. The rows alone say theta >= 5 - y: 4 at y = 1.
//---------------------------------------------------------------------------
void caseCutCost()
{
    OsiClpSolverInterface solver;
    std::map<std::string, int> nameToColumn;
    const double lower[2] = {0.0, 0.0}, upper[2] = {solver.getInfinity(), solver.getInfinity()}, cost[2] = {1.0, 2.0};
    loadOneRowModel(solver, 2, lower, upper, cost, nameToColumn);

    pf_LinkingSystem system;
    std::vector<char> rowSense;
    check(static_cast<bool>(pf_BuildLinkingSystem(solver, std::vector<std::string>(1, "y"), nameToColumn, system, rowSense)),
          "the linking system is built from the model");

    std::vector<pf_SavedColumnBound> saved;
    check(static_cast<bool>(pf_FixVariablesByAllocation(solver, allocationOf(1.0), nameToColumn, saved)), "the allocation y = 1 is applied");
    solver.initialSolve();
    check(solver.isProvenOptimal(), "at y = 1 the recourse is solved");
    const double recourse = solver.getObjValue();
    std::vector<double> duals;
    check(static_cast<bool>(pf_RowDualsFromSolver(solver, rowSense, duals)), "the solver gives its duals");
    pf_CutPayload payload;
    const pf_Status made = pf_MakeOptimalityCut(system, duals, recourse, payload);
    (void)pf_RestoreColumnBounds(solver, saved);
    check(static_cast<bool>(made), "the cut is built");
    if (!made) return;

    std::cout << "      recourse(1)=" << recourse << "  cut at y=1: theta >= " << cutValueAt(payload.cut, 1.0)
              << "  at y=3: theta >= " << cutValueAt(payload.cut, 3.0) << "\n";
    check(std::fabs(recourse - 6.0) < 1.0e-9, "the engine's recourse at y = 1 is 6: x = 4 and the allocated column's own 2");
    check(pf_CheckOptimalityCutIdentity(payload, system, std::vector<double>(1, 1.0), 1.0e-6),
          "the cut states the engine's recourse at the allocation it was built at");
    bool feasible = false;
    double truth = 0.0;
    check(recourseAt(solver, nameToColumn, 3.0, feasible, truth) && feasible && std::fabs(truth - 8.0) < 1.0e-9,
          "the true recourse at y = 3 is 8");
    check(std::fabs(cutValueAt(payload.cut, 3.0) - 8.0) < 1.0e-7, "and the cut states it there too: the allocated column's cost moves with y");
}

//---------------------------------------------------------------------------
// The status word of a resource master's envelope (pf_ResourceRules.h).
//---------------------------------------------------------------------------
void caseEndGap()
{
    // an epigraph weighted 2: the loop converged on a shortfall of 8e-7, and the published gap is 1.6e-6
    const pf_ResourceEnd wide = pf_ResourceEndStatus(pf_SolveStatus::Optimal, 1.0000016, 1.0, true, 1.0e-6);
    std::cout << "      gap=" << wide.gap << " tolerance=" << wide.tolerance << "\n";
    check(wide.status == pf_SolveStatus::Feasible && wide.rule == pf_ResourceEndRule::GapWithholdsOptimal,
          "optimal with the objective 1.6e-6 above the bound, at a tolerance of 1e-6, is published feasible");
    const pf_ResourceEnd close = pf_ResourceEndStatus(pf_SolveStatus::Optimal, 1.0000008, 1.0, true, 1.0e-6);
    check(close.status == pf_SolveStatus::Optimal && close.rule == pf_ResourceEndRule::None, "a gap inside the tolerance stays optimal");
    const pf_ResourceEnd large = pf_ResourceEndStatus(pf_SolveStatus::Optimal, 5000.004, 5000.0, true, 1.0e-6);
    check(large.status == pf_SolveStatus::Optimal, "the tolerance is relative to the objective: 4e-3 on 5000 stays optimal");
    const pf_ResourceEnd feasible = pf_ResourceEndStatus(pf_SolveStatus::Feasible, 3.0, 1.0, true, 1.0e-6);
    check(feasible.status == pf_SolveStatus::Feasible && feasible.rule == pf_ResourceEndRule::None, "no other word is touched");
}

void caseEndBudget()
{
    const double none = -std::numeric_limits<double>::infinity();
    const pf_ResourceEnd timed = pf_ResourceEndStatus(pf_SolveStatus::TimeLimit, std::numeric_limits<double>::infinity(), none, false, 1.0e-6);
    check(timed.status == pf_SolveStatus::Unknown && timed.rule == pf_ResourceEndRule::BudgetEndSaidNothing,
          "a time limit that left neither a bound nor an incumbent is published unknown");
    const pf_ResourceEnd rounds = pf_ResourceEndStatus(pf_SolveStatus::IterationLimit, std::numeric_limits<double>::infinity(), none, false, 1.0e-6);
    check(rounds.status == pf_SolveStatus::Unknown, "and so is a limit of rounds");
    const pf_ResourceEnd bounded = pf_ResourceEndStatus(pf_SolveStatus::TimeLimit, std::numeric_limits<double>::infinity(), 12.5, false, 1.0e-6);
    check(bounded.status == pf_SolveStatus::TimeLimit, "a limit that left a bound keeps its word");
    const pf_ResourceEnd held = pf_ResourceEndStatus(pf_SolveStatus::TimeLimit, 14.0, none, true, 1.0e-6);
    check(held.status == pf_SolveStatus::TimeLimit, "and so does one that left an incumbent");
}

void caseEndUnbounded()
{
    const pf_ResourceEnd end = pf_ResourceEndStatus(pf_SolveStatus::Unbounded, std::numeric_limits<double>::infinity(),
                                                    -std::numeric_limits<double>::infinity(), false, 1.0e-6);
    check(end.status == pf_SolveStatus::Unknown && end.rule == pf_ResourceEndRule::RelaxationUnbounded,
          "a loop whose cut master was unbounded publishes unknown: the relaxation's word is not the problem's");
    check(pf_ResourceEndStatus(pf_SolveStatus::Infeasible, 0.0, 0.0, false, 1.0e-6).status == pf_SolveStatus::Infeasible,
          "an infeasible loop keeps its word: a relaxation with no point leaves the problem none");
}

pf_CutPayload optimalityRow(double epigraph, const std::string& sense)
{
    pf_CutPayload payload;
    payload.kind = pf_CutKind::Optimality;
    payload.cut.sense = sense;
    payload.cut.rhs = 5.0;
    pf_CutCoefficient theta;
    theta.name = PF_CUT_EPIGRAPH_NAME;
    theta.value = epigraph;
    payload.cut.coeffs.push_back(theta);
    pf_CutCoefficient y;
    y.name = "y";
    y.value = 1.0;
    payload.cut.coeffs.push_back(y);
    payload.hasRecourseCost = true;
    payload.recourseCost = 4.0;
    return payload;
}

void caseCutShape()
{
    check(static_cast<bool>(pf_ValidateCut(optimalityRow(1.0, ">="))), "an optimality row as every producer writes it is valid: >=, the epigraph at 1");
    check(!pf_ValidateCut(optimalityRow(2.0, ">=")), "one that carries the epigraph at 2 is refused: it would be summed as if it carried it at 1");
    check(!pf_ValidateCut(optimalityRow(1.0, "<=")), "one whose sense is <= is refused: it would be summed as a >= row");
    pf_CutPayload none = optimalityRow(1.0, ">=");
    none.cut.coeffs.erase(none.cut.coeffs.begin());
    check(!pf_ValidateCut(none), "one with no epigraph term is refused");
    pf_CutPayload twice = optimalityRow(1.0, ">=");
    twice.cut.coeffs.push_back(twice.cut.coeffs[0]);
    check(!pf_ValidateCut(twice), "and so is one that names the epigraph twice");
    pf_CutPayload feasibility = optimalityRow(1.0, "<=");
    feasibility.kind = pf_CutKind::Feasibility;
    feasibility.hasRecourseCost = false;
    feasibility.cut.coeffs.erase(feasibility.cut.coeffs.begin());
    check(static_cast<bool>(pf_ValidateCut(feasibility)), "a feasibility row keeps the senses it had: the rule is the optimality row's");
}

void caseAggregateTerms()
{
    check(pf_AggregateRowStands(2, 2U, true, true), "two children, two terms: the aggregate row is formed");
    check(!pf_AggregateRowStands(1, 2U, true, true),
          "two children, one term (the other answered feasible with no row): no aggregate row -- its cost is in the sum and nothing bounds it");
    check(!pf_AggregateRowStands(2, 2U, false, true) && !pf_AggregateRowStands(2, 2U, true, false),
          "nor where a child did not answer or was not feasible");
    check(!pf_AggregateRowStands(0, 0U, true, true), "nor with no term at all");
}

void caseAnswerCost()
{
    check(pf_AnswerCostForIncumbent(5.0, 5.0) == 5.0, "a leaf's two costs are one number, and the incumbent adds it");
    check(pf_AnswerCostForIncumbent(1.0, 1.0000005) == 1.0000005,
          "a child master's incumbent stands 5e-7 above its row: the parent's incumbent adds the incumbent's cost");
    check(pf_AnswerCostForIncumbent(5.0, 5.0 + 1.0e-12) == 5.0,
          "a reply's cost inside arithmetic noise of its row's is the row's own, to the bit");
    check(pf_AnswerCostForIncumbent(5.0, 4.0) == 5.0, "a reply's cost below its row's is never taken: the row bounds it");
    check(pf_AnswerCostForIncumbent(5.0, std::numeric_limits<double>::quiet_NaN()) == 5.0
              && pf_AnswerCostForIncumbent(5.0, std::numeric_limits<double>::infinity()) == 5.0,
          "nor one that is not a number");
}

}   // namespace

int main(int argc, char** argv)
{
    const std::string which = (argc > 1) ? argv[1] : "";
    if (which == "farkas_bounds") caseFarkasBounds();
    else if (which == "cut_bounds") caseCutBounds();
    else if (which == "cut_reference_missing")
    {
        bool pf_referenceRefused = false;
        const int pf_failuresBefore = g_Failures;
        caseCutBounds(false, &pf_referenceRefused);
        const bool pf_expected = pf_referenceRefused && g_Failures == pf_failuresBefore + 1;
        if (pf_expected) g_Failures = pf_failuresBefore;
        check(pf_expected, "an unavailable reference fails the cut comparison");
    }
    else if (which == "cut_cost") caseCutCost();
    else if (which == "end_gap") caseEndGap();
    else if (which == "end_budget") caseEndBudget();
    else if (which == "end_unbounded") caseEndUnbounded();
    else if (which == "cut_shape") caseCutShape();
    else if (which == "aggregate_terms") caseAggregateTerms();
    else if (which == "answer_cost") caseAnswerCost();
    else
    {
        std::cout << "usage: pf_ResourceRules_Tests <case> (the cases are listed at the head of the source)\n";
        return 2;
    }
    std::cout << g_Checks << " checks, " << g_Failures << " failed\n";
    return g_Failures == 0 ? 0 : 1;
}
