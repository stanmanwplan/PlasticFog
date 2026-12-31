//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// A campaign with no incumbent, and a response with no usable childIndex.
//
// NO INCUMBENT IS NOT A CLOSED GAP. An upper bound exists only when some round
// had every child answered and every one feasible; on the iteration-limit,
// time-limit and halted exits there may never have been one.
// pf_BendersMaster::run() publishes the bounds its loop carries -- infinite
// when no incumbent is formed -- and never 0.0, which is a legal objective
// and not a sentinel. testNoIncumbentIsNotAClosedGap() checks that a run that
// formed no incumbent reports no primal values, a gap other than 0.0 and no
// relaxation bound as its objective.
//
// A RESPONSE WITH NO USABLE childIndex IS NOT MEASURED AGAINST CHILD ZERO.
// pf_CutSlackAt() contributes zero for a name an allocation does not carry, so
// measuring child k's cut against child 0's allocation would come back as -rhs
// and drop a genuinely violated cut with a negative rhs. run() installs such a
// cut unmeasured and records why;
// testAResponseWithADefaultChildIndexIsNotCreditedToChildZero() checks that it
// is installed.
//
// Both are driven through the public run() seam with stub sinks, which is what
// that seam exists for (pf_BendersMaster.h's file comment).
//
// Every check passes on today's code.

#include "pf_BendersMaster.h"
#include "pf_BendersCuts.h"

#include <coin/OsiClpSolverInterface.hpp>
#include <coin/CoinPackedMatrix.hpp>
#include <coin/CoinPackedVector.hpp>

#include <cmath>
#include <iostream>
#include <limits>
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

const char* statusName(pf_SolveStatus status)
{
    switch (status)
    {
    case pf_SolveStatus::Unknown:        return "Unknown";
    case pf_SolveStatus::Optimal:        return "Optimal";
    case pf_SolveStatus::Feasible:       return "Feasible";
    case pf_SolveStatus::Infeasible:     return "Infeasible";
    case pf_SolveStatus::Unbounded:      return "Unbounded";
    case pf_SolveStatus::IterationLimit: return "IterationLimit";
    case pf_SolveStatus::TimeLimit:      return "TimeLimit";
    case pf_SolveStatus::Halted:         return "Halted";
    case pf_SolveStatus::Error:          return "Error";
    }
    return "?";
}

void reportOutcome(const pf_BendersOutcome& outcome)
{
    std::cout << "      status=" << statusName(outcome.status)
              << " objectiveValue=" << outcome.objectiveValue
              << " lowerBound=" << outcome.lowerBound
              << " upperBound=" << outcome.upperBound
              << " gap=" << outcome.gap
              << " primalValues=" << outcome.primalValues.size()
              << " feasibilityCuts=" << outcome.feasibilityCuts
              << " iterations=" << outcome.iterations << "\n";
}

//---------------------------------------------------------------------------
// A two-child master: min y1 + y2 + z1 + z2 + pf_theta, all binary, one shared
// slot y2 + z2 <= 1. The same shape pf_BendersMaster_Tests uses, so the loop is
// exercised on a model it is already known to converge on.
//---------------------------------------------------------------------------
std::string writeMasterMps(const char* path, double z1Lower = 0.0)
{
    OsiClpSolverInterface builder;

    CoinPackedMatrix matrix(false, 0, 0);
    matrix.setDimensions(0, 5);   // y1, y2, z1, z2, pf_theta
    {
        CoinPackedVector row; row.insert(1, 1.0); row.insert(3, 1.0);
        matrix.appendRow(row);
    }

    const double columnLower[5] = { 0.0, 0.0, z1Lower, 0.0, 0.0 };
    const double columnUpper[5] = { 1.0, 1.0, 1.0, 1.0, 1.0e30 };
    const double objective[5]   = { 1.0, 1.0, 1.0, 1.0, 1.0 };
    const double rowLower[1]    = { -1.0e30 };
    const double rowUpper[1]    = { 1.0 };

    builder.loadProblem(matrix, columnLower, columnUpper, objective, rowLower, rowUpper);
    builder.setObjSense(1.0);
    builder.setIntParam(OsiNameDiscipline, 1);
    builder.setInteger(0); builder.setInteger(1);
    builder.setInteger(2); builder.setInteger(3);

    builder.setColName(0, "y1");
    builder.setColName(1, "y2");
    builder.setColName(2, "z1");
    builder.setColName(3, "z2");
    builder.setColName(4, "pf_theta");
    builder.setRowName(0, "shared_slot");

    builder.writeMps(path, "mps", 0.0);
    return std::string(path) + ".mps";
}

pf_BendersConfig twoChildConfig(const std::string& mpsPath, int iterationLimit)
{
    pf_BendersConfig config;
    config.masterMpsPath = mpsPath;
    config.engine = "cbc";
    config.convergenceTolerance = 1.0e-9;
    config.iterationLimit = iterationLimit;

    pf_BendersChild a;
    a.index = 0; a.nodeId = "robot_a";
    a.subprobId = 1ULL; a.subprobServiceId = 10001ULL;
    a.couplingNames.push_back("y1");
    a.couplingNames.push_back("y2");

    pf_BendersChild b;
    b.index = 1; b.nodeId = "robot_b";
    b.subprobId = 2ULL; b.subprobServiceId = 10002ULL;
    b.couplingNames.push_back("z1");
    b.couplingNames.push_back("z2");

    config.children.push_back(a);
    config.children.push_back(b);
    return config;
}

//---------------------------------------------------------------------------
// One child never answers, the iteration limit trips, and no
// incumbent is ever formed.
//---------------------------------------------------------------------------
void testNoIncumbentIsNotAClosedGap()
{
    const std::string mpsPath = writeMasterMps("bh2u_benders_no_incumbent");
    pf_BendersConfig config = twoChildConfig(mpsPath, 1);

    pf_BendersMaster master;
    const pf_Status setUp = master.setup(config);
    check(static_cast<bool>(setUp), "the master model loads");
    if (!setUp) return;

    pf_BendersOutcome outcome;
    const pf_Status ran = master.run(
        [](const pf_BendersChild&, unsigned long, const pf_AllocationPayload&) -> bool
        { return true; },
        [](unsigned long, std::vector<pf_BendersResponse>& responses) -> bool
        {
            responses.clear();
            // Child 0 answers feasibly with nothing to add; child 1 never
            // answers at all -- a reply timeout, which is the shape
            // pf_RmpService_Solver_Manager::collectResourceResponses()
            // produces.
            pf_BendersResponse answered;
            answered.childIndex = 0;
            answered.answered = true;
            answered.subproblemFeasible = true;
            answered.payload.kind = pf_CutKind::None;
            responses.push_back(answered);

            pf_BendersResponse silent;
            silent.childIndex = 1;
            silent.answered = false;
            responses.push_back(silent);
            return true;
        },
        []() {},
        [](const std::string& line) { std::cout << "      " << line << "\n"; },
        outcome);

    check(static_cast<bool>(ran), "the loop runs to its iteration limit");
    reportOutcome(outcome);

    check(outcome.primalValues.empty(),
          "no incumbent was formed, so there are no primal values");

    check(outcome.gap != 0.0,
          "a campaign that never formed an incumbent must NOT "
          "publish gap == 0.0 -- 0.0 is a closed gap, not an \"undefined\" "
          "sentinel");

    check(outcome.objectiveValue != outcome.lowerBound ||
          outcome.status == pf_SolveStatus::Optimal,
          "objectiveValue is documented as \"the incumbent's true "
          "cost\", so a run with no incumbent must not report the master "
          "relaxation's LOWER bound as an objective");
}

//---------------------------------------------------------------------------
// Child 1 answers with a genuinely violated feasibility cut over its
// own coupling names, but leaves childIndex at its default -1
// (pf_BendersMaster.h, pf_BendersResponse::childIndex).
//
// A CASE WITH A POSITIVE rhs WOULD PASS, and why it would is the shape of the
// defect. With every column at 0 in round one, child 1's cut  z1 + z2 >= 1
// measures the SAME violation against child 0's allocation as against its own:
// pf_CutSlackAt() contributes zero for a name the allocation does not carry
// (pf_BendersCuts.cpp), so the activity is 0 either way and the
// violation is rhs = 1 either way. The substitution is invisible whenever the
// cut's rhs alone decides it.
//
// It becomes visible on a cut with a NEGATIVE rhs -- an ordinary shape; the
// memo's own capacity row carries rhs -5. Here z1 is pinned at 1 by the master
// model and child 1 answers  -z1 >= -0.5  (that is, z1 <= 0.5), which its own
// allocation violates by 0.5:
//
//     at child 1's allocation (z1 = 1):  activity -1, violation -0.5 - (-1) = +0.5
//     at child 0's allocation (no z1):   activity  0, violation -0.5 -   0  = -0.5
//
// So the cut IS violated and must be installed, and the substitution measures
// it as satisfied and drops it.
//---------------------------------------------------------------------------
void testAResponseWithADefaultChildIndexIsNotCreditedToChildZero()
{
    // z1 pinned at 1, so child 1's allocation carries a non-zero value.
    const std::string mpsPath = writeMasterMps("bh2u_benders_child_index", 1.0);
    pf_BendersConfig config = twoChildConfig(mpsPath, 1);

    pf_BendersMaster master;
    const pf_Status setUp = master.setup(config);
    check(static_cast<bool>(setUp), "the master model loads");
    if (!setUp) return;

    std::vector<pf_AllocationPayload> published(2);

    pf_BendersOutcome outcome;
    master.run(
        [&published](const pf_BendersChild& child, unsigned long,
                     const pf_AllocationPayload& allocation) -> bool
        {
            if (child.index >= 0 && child.index < 2)
            {
                published[static_cast<std::size_t>(child.index)] = allocation;
            }
            return true;
        },
        [&published](unsigned long, std::vector<pf_BendersResponse>& responses) -> bool
        {
            responses.clear();

            pf_BendersResponse a;
            a.childIndex = 0;
            a.answered = true;
            a.subproblemFeasible = true;
            a.payload.kind = pf_CutKind::None;
            responses.push_back(a);

            // Child 1 cannot serve its allocation and returns  -z1 >= -0.5,
            // with childIndex left at the struct's documented default of -1.
            pf_BendersResponse b;
            b.childIndex = -1;
            b.answered = true;
            b.subproblemFeasible = false;
            b.payload.kind = pf_CutKind::Feasibility;
            b.payload.cut.sense = ">=";
            b.payload.cut.rhs = -0.5;
            pf_CutCoefficient z1; z1.name = "z1"; z1.value = -1.0;
            b.payload.cut.coeffs.push_back(z1);
            responses.push_back(b);

            std::cout << "      child 1's own allocation this round:";
            for (std::size_t i = 0U; i < published[1].values.size(); ++i)
            {
                std::cout << " " << published[1].values[i].name << "="
                          << published[1].values[i].value;
            }
            std::cout << "\n";
            std::cout << "      child 0's allocation this round:";
            for (std::size_t i = 0U; i < published[0].values.size(); ++i)
            {
                std::cout << " " << published[0].values[i].name << "="
                          << published[0].values[i].value;
            }
            std::cout << "\n";
            std::cout << "      violation of (-z1 >= -0.5) at child 1's own "
                         "allocation: "
                      << pf_CutViolationAt(responses.back().payload.cut, published[1])
                      << "\n";
            std::cout << "      violation of the same cut at child 0's allocation: "
                      << pf_CutViolationAt(responses.back().payload.cut, published[0])
                      << "\n";
            return true;
        },
        []() {},
        [](const std::string& line) { std::cout << "      " << line << "\n"; },
        outcome);

    reportOutcome(outcome);

    check(outcome.feasibilityCuts == 1,
          "a violated feasibility cut is installed even when the "
          "response's childIndex is not usable -- it must not be silently "
          "measured against child ZERO's allocation");
}

} // namespace

int main()
{
    std::cout << "bh2u_BendersMaster_Red tests: no incumbent is not a closed gap, and "
                 "a response with no usable childIndex is not credited to child zero\n";

    testNoIncumbentIsNotAClosedGap();
    testAResponseWithADefaultChildIndexIsNotCreditedToChildZero();

    std::cout << g_Checks << " checks, " << g_Failures << " failures\n";
    if (g_Failures != 0)
    {
        std::cout << "bh2u_BendersMaster_Red: RED (the findings reproduce)\n";
        return 1;
    }
    std::cout << "bh2u_BendersMaster_Red: GREEN (the findings do not reproduce)\n";
    return 0;
}
