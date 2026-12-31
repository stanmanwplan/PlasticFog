//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// THE SAME COMPLETED SOLVE, the getters' half.
//
// Every RESULTS publication reads the campaign's degradation and local-block
// records off the pf_DecompApp that solved it (pf_RmpService_Solver_Manager.cpp,
// publishOverallResults). A request_results answers from that same object, so
// the second request must carry what the first did: the records describe the
// completed solve, and reading them must not consume them.
//
// This target compiles pf_DecompApp.cpp with the pf_RmpService sources (it is
// the only unit that does): no DDS entity is created and nothing is solved.

#include "pf_DecompApp.h"
#include "pf_Rmp_Module.h"
#include "pf_SolverStateMachine.h"
#include "pf_Results_Types.h"

#include <iostream>
#include <string>
#include <vector>

// The absent rule both envelopes apply before they publish
// (pf_RmpService_Solver_Manager.cpp).
void pfApplyAbsentRule(pf_ResultsEnvelope& envelope, const std::string& ownNodePath);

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

void testTheRecordsSurviveAPublication()
{
    UtilParameters utilParam;
    pf_DecompApp app(utilParam);

    app.recordDegradedBlock(1, 10058ULL, "child_reported_state");
    app.recordLocalBlockPriced(0, 10048ULL, "highs");

    // The first RESULTS publication (the campaign's own), then a second one
    // (a request_results after the solve), exactly as publishOverallResults()
    // reads them.
    const std::vector<pf_ResultsDegradation> degradedFirst = app.degradedBlocks();
    const std::vector<pf_ResultsLocalBlock> localFirst = app.localBlocks();
    const std::vector<pf_ResultsDegradation> degradedSecond = app.degradedBlocks();
    const std::vector<pf_ResultsLocalBlock> localSecond = app.localBlocks();

    std::cout << "      first degradation/local=" << degradedFirst.size() << "/" << localFirst.size()
              << " second=" << degradedSecond.size() << "/" << localSecond.size() << "\n";
    check(degradedFirst.size() == 1U && localFirst.size() == 1U,
          "the first publication carries the degradation and the local block");
    check(degradedSecond.size() == 1U && localSecond.size() == 1U,
          "the second publication carries them too (the same completed solve)");
    check(degradedSecond.size() == 1U && degradedSecond[0].blockId == 1
              && degradedSecond[0].subproblemServiceId == 10058ULL
              && degradedSecond[0].reason == "child_reported_state",
          "the second degradation record is the first's");
    check(localSecond.size() == 1U && localSecond[0].blockId == 0
              && localSecond[0].engine == "highs" && localSecond[0].rounds == 1,
          "the second local-block record is the first's");

    // The next solve starts from nothing (resetSolveOutcome(), called before
    // every dipSolver()), so records never carry over into another solve.
    app.resetSolveOutcome();
    check(app.degradedBlocks().empty() && app.localBlocks().empty(),
          "a new solve starts with no records");
}

// THE PRICING CEILING. pf_Rmp_Module.h's m_MaxIterCount
// (10000) is checked by the manager's max_iters_not_reached guard, which is
// pf_Rmp_Module::admitPricingRound() (pf_RmpService_Solver_Manager.cpp,
// resolveGuard). A module at 9999 is driven through that guard, round by
// round, on the RMP machine: the round past the ceiling is refused, the table
// answers with ev_max_iters_reached (st_RUNNING_SOLVER -> st_NONE). The
// campaign's terminal event raised from st_NONE would be refused (no
// envelope, pf_App exit 3), so the refusal latches the ceiling on the module;
// the manager reads the latch at the refusal and ends the campaign at the
// named terminal through dipSolver()'s exception path -- a root's
// iteration_limit envelope with solver.pricing_ceiling and this detail -- and
// raises no event at st_NONE (which the frozen table still refuses).
void testTheCeilingPublishesATerminal()
{
    pf_Rmp_Module module;
    module.setIterCount(9999U);
    pf_SolverStateMachine machine(
        pf_SolverMachineKind::Rmp,
        [&module](const std::string& guardName)
        {
            if (guardName != "max_iters_not_reached") return true;
            return module.admitPricingRound();
        },
        [](const std::string&) {});
    machine.setStateForTest(pfSolver_ns::st_RUNNING_SOLVER);

    int admitted = 0;
    pf_TransitionResult priced;
    for (int round = 0; round < 3; ++round)
    {
        machine.setStateForTest(pfSolver_ns::st_RUNNING_SOLVER);
        priced = machine.dispatchEvent(pf_RuntimeEvent::ev_generated_reduced_costs);
        if (priced.outcome != pf_TransitionOutcome::Applied) break;
        ++admitted;
        module.setIterCount(module.getIterCount() + 1U);
    }
    const pf_TransitionResult ceiling = machine.dispatchEvent(pf_RuntimeEvent::ev_max_iters_reached);
    const pf_TransitionResult terminal = machine.dispatchEvent(pf_RuntimeEvent::ev_generated_decisions);

    std::cout << "      ceiling: admitted=" << admitted << " at_ceiling_iter=" << module.getIterCount()
              << " max=" << module.getMaxIterCount()
              << " ceiling_event=" << (ceiling.outcome == pf_TransitionOutcome::Applied ? "applied" : "refused")
              << " state=" << static_cast<int>(machine.state())
              << " terminal_event=" << (terminal.outcome == pf_TransitionOutcome::Rejected ? "refused" : "applied")
              << " latched=" << (module.pricingCeilingReached() ? 1 : 0)
              << " detail=" << module.pricingCeilingDetail()
              << "\n";
    check(admitted == 2 && module.getIterCount() == 10001U,
          "iterations 9999 and 10000 are admitted; 10001 is past the ceiling");
    check(ceiling.outcome == pf_TransitionOutcome::Applied && machine.state() == pfSolver_ns::st_NONE,
          "the refusal is answered by ev_max_iters_reached, to st_NONE");
    check(terminal.outcome == pf_TransitionOutcome::Rejected,
          "the frozen table still refuses an event at st_NONE, so none may be raised there");
    check(module.pricingCeilingReached() && module.pricingCeilingDetail() == "ceiling=10000; iteration=10001",
          "the refusal latches the ceiling, which the manager publishes as the named terminal "
          "(solver.pricing_ceiling: ceiling=10000; iteration=10001) instead of raising the refused event");
}

// THE CEILING IS SETTABLE. A module is built with the
// default 10000 (pf_Rmp_Module.h, m_MaxIterCount); setMaxIterCount() -- what
// the solver manager calls at the adoption of a module that carries
// pf.limits.pricingCallCeiling -- replaces it, and the guard and the
// terminal's detail read the value set.
void testTheCeilingIsSettable()
{
    pf_Rmp_Module module;
    const unsigned int defaultCeiling = module.getMaxIterCount();
    module.setMaxIterCount(1U);
    module.setIterCount(1U);
    const bool admittedAtOne = module.admitPricingRound();
    module.setIterCount(4U);
    const bool admittedAtFour = module.admitPricingRound();
    pf_Rmp_Module largest;
    largest.setMaxIterCount(1000000000U);

    std::cout << "      settable: default=" << defaultCeiling << " set=" << module.getMaxIterCount()
              << " admitted_at_1=" << (admittedAtOne ? 1 : 0) << " admitted_at_4=" << (admittedAtFour ? 1 : 0)
              << " latched=" << (module.pricingCeilingReached() ? 1 : 0)
              << " detail=" << module.pricingCeilingDetail()
              << " largest=" << largest.getMaxIterCount() << "\n";
    check(defaultCeiling == 10000U, "a module is built with the default ceiling, 10000");
    check(module.getMaxIterCount() == 1U && largest.getMaxIterCount() == 1000000000U,
          "setMaxIterCount() replaces it, 1 and 1000000000 alike, and getMaxIterCount() reads it back");
    check(admittedAtOne && !admittedAtFour && module.pricingCeilingReached(),
          "the guard reads the value set: iteration 1 is admitted under a ceiling of 1, iteration 4 refused and latched");
    check(module.pricingCeilingDetail() == "ceiling=1; iteration=4",
          "the terminal's detail names the value set (ceiling=1; iteration=4)");
}

// AN ABSENT VALUE IS MARKED, AND THE MARK SURVIVES THE
// WIRE. Three envelopes through the rule, then encode/decode: a limit with an
// incumbent and no bound (DIP's -1e+75), an infeasible one with DIP's
// sentinels and a stale primal, and an optimal one with all three present.
std::string absentMarkOf(const pf_ResultsEnvelope& envelope)
{
    std::string mark;
    for (const std::string& note : envelope.diagnostics)
    {
        if (note.compare(0U, 7U, "absent=") == 0) mark = note;
    }
    return mark;
}

pf_ResultsEnvelope throughTheWire(const pf_ResultsEnvelope& envelope)
{
    pf_ResultsEnvelope decoded;
    const pf_Status parsed = pf_ResultsEnvelope::parse(envelope.serialize(), decoded);
    check(static_cast<bool>(parsed), "the marked envelope decodes");
    return decoded;
}

void testAnAbsentValueIsMarked()
{
    pf_ResultsEnvelope limit;
    limit.status = pf_SolveStatus::TimeLimit;
    limit.objectiveValue = 6.0;
    limit.bestBound = -1.0e75;
    limit.gap = 1.00001;
    limit.primalValues.push_back(pf_ResultsVariable{"P0$200@2", 1.0});
    limit.incumbentAccepted = true;   // an incumbent is the fact the campaign states, never the list's being non-empty
    pfApplyAbsentRule(limit, "overall");
    const pf_ResultsEnvelope limitWire = throughTheWire(limit);
    std::cout << "      limit: objective=" << limitWire.objectiveValue << " bound=" << limitWire.bestBound
              << " gap=" << limitWire.gap << " mark=" << absentMarkOf(limitWire) << "\n";
    check(limitWire.objectiveValue == 6.0 && limitWire.primalValues.size() == 1U,
          "a limit keeps the incumbent it has");
    check(limitWire.bestBound == 0.0 && limitWire.gap == 0.0 && absentMarkOf(limitWire) == "absent=bestBound,gap",
          "a limit with no proved bound marks the bound and the gap absent");

    pf_ResultsEnvelope infeasible;
    infeasible.status = pf_SolveStatus::Infeasible;
    infeasible.objectiveValue = 1.0e80;
    infeasible.bestBound = -1.0e75;
    infeasible.gap = 1.00001;
    infeasible.primalValues.push_back(pf_ResultsVariable{"y1", 1.0});
    pfApplyAbsentRule(infeasible, "overall");
    const pf_ResultsEnvelope infeasibleWire = throughTheWire(infeasible);
    std::cout << "      infeasible: objective=" << infeasibleWire.objectiveValue << " bound=" << infeasibleWire.bestBound
              << " gap=" << infeasibleWire.gap << " primal=" << infeasibleWire.primalValues.size()
              << " mark=" << absentMarkOf(infeasibleWire) << "\n";
    check(infeasibleWire.objectiveValue == 0.0 && infeasibleWire.bestBound == 0.0 && infeasibleWire.gap == 0.0
              && infeasibleWire.primalValues.empty()
              && absentMarkOf(infeasibleWire) == "absent=objectiveValue,bestBound,gap",
          "an infeasible envelope carries no sentinel, no incumbent, and marks all three absent");

    pf_ResultsEnvelope optimal;
    optimal.status = pf_SolveStatus::Optimal;
    optimal.objectiveValue = 5.0;
    optimal.bestBound = 5.0;
    optimal.gap = 0.0;
    optimal.primalValues.push_back(pf_ResultsVariable{"P0$200@0", 1.0});
    optimal.incumbentAccepted = true;
    pfApplyAbsentRule(optimal, "overall");
    const pf_ResultsEnvelope optimalWire = throughTheWire(optimal);
    check(optimalWire.objectiveValue == 5.0 && optimalWire.bestBound == 5.0 && absentMarkOf(optimalWire).empty()
              && optimalWire.diagnostics.empty(),
          "an optimal envelope with all three present carries no mark");

    // A ZERO OPTIMUM IS AN OPTIMUM. An accepted incumbent whose every coordinate is zero has an empty list: it keeps its
    // objective of zero and says so. An optimum that no accepted incumbent stands behind is withheld.
    pf_ResultsEnvelope origin;
    origin.status = pf_SolveStatus::Optimal;
    origin.objectiveValue = 0.0;
    origin.bestBound = 0.0;
    origin.gap = 0.0;
    origin.incumbentAccepted = true;
    pfApplyAbsentRule(origin, "overall");
    bool saysOrigin = false;
    for (const std::string& note : origin.diagnostics) saysOrigin = saysOrigin || (note == "incumbent=origin");
    check(origin.status == pf_SolveStatus::Optimal && origin.objectiveValue == 0.0 && absentMarkOf(origin).empty() && saysOrigin,
          "an accepted incumbent at the origin keeps its objective of zero and says incumbent=origin");
    pf_ResultsEnvelope claimed;
    claimed.status = pf_SolveStatus::Optimal;
    claimed.objectiveValue = 5.0;
    claimed.bestBound = 5.0;
    claimed.primalValues.push_back(pf_ResultsVariable{"P0$200@0", 1.0});
    pfApplyAbsentRule(claimed, "overall");
    check(claimed.status == pf_SolveStatus::Error && claimed.primalValues.empty(),
          "an optimum no accepted incumbent stands behind is withheld: error, and no primal");

    // A PRIMAL IS PRESENT IFF THE OBJECTIVE IS. An error
    // envelope with a primal and no objective loses the primal; a limit with no
    // incumbent value loses it too; a limit with an incumbent keeps both.
    pf_ResultsEnvelope error;
    error.status = pf_SolveStatus::Error;
    error.objectiveValue = -4.0;
    error.primalValues.push_back(pf_ResultsVariable{"PICK$10058$a2", 1.0});
    error.primalValues.push_back(pf_ResultsVariable{"PICK$10048$b2", 1.0});
    pfApplyAbsentRule(error, "overall");
    const pf_ResultsEnvelope errorWire = throughTheWire(error);
    std::cout << "      error: objective=" << errorWire.objectiveValue << " primal=" << errorWire.primalValues.size()
              << " mark=" << absentMarkOf(errorWire) << "\n";
    check(errorWire.primalValues.empty() && absentMarkOf(errorWire) == "absent=objectiveValue,bestBound,gap",
          "an error envelope with a primal and no objective carries no primal");
    pf_ResultsEnvelope sentinel;
    sentinel.status = pf_SolveStatus::IterationLimit;
    sentinel.objectiveValue = 1.0e80;
    sentinel.bestBound = 2.0;
    sentinel.primalValues.push_back(pf_ResultsVariable{"P0$200@2", 1.0});
    pfApplyAbsentRule(sentinel, "overall");
    check(throughTheWire(sentinel).primalValues.empty(),
          "a limit whose objective is absent (a sentinel) carries no primal");
    check(limitWire.objectiveValue == 6.0 && limitWire.primalValues.size() == 1U,
          "a limit with an incumbent keeps both");
}

} // namespace

int main()
{
    std::cout << "DecompApp getter tests: the records, the ceiling and the absent marks\n";

    testTheRecordsSurviveAPublication();
    testTheCeilingPublishesATerminal();
    testTheCeilingIsSettable();
    testAnAbsentValueIsMarked();

    std::cout << g_Checks << " checks, " << g_Failures << " failures\n";
    return g_Failures == 0 ? 0 : 1;
}
