//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
// Tests for pf_SolverStateMachine and pf_DeferredCommandQueue.
//
// The transition table in pf_SolverStateMachine.cpp is a transcription of
// tests/fixtures/pf_solver_state_transitions.csv. A transcription that is only
// checked by eye rots, so this test reads the CSV at run time and pins every
// row against the compiled table:
//
//   * positive sweep -- for each of the 76 rows, construct the right machine in
//     the row's from_state (via the documented setStateForTest seam), make the
//     row's guard hold, dispatch the row's trigger, and assert the resulting
//     outcome, to_state and action name;
//   * guard-false sweep -- repeat for every row that names a boolean guard,
//     with the guard failing, and assert that the state does not move and the
//     outcome is not Applied;
//   * negative matrix -- for both machines, for every (state, external command)
//     pair that NO row covers (with grouped cells expanded), assert Rejected
//     and no state change.
//
// Then the deferred-command queue: FIFO within a release tag, and tag
// isolation (a held entry never reorders a released one).
//
// The CSV's state names are the corrected names; the enum keeps the
// frozen legacy ones. pf_SolverStateMachine::stateFromName() accepts both, so
// the fixture is read with the names it actually contains.

#include "pf_DeferredCommandQueue.h"
#include "pf_SolverStateMachine.h"

#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#ifndef PF_TEST_FIXTURE_DIR
#error "PF_TEST_FIXTURE_DIR must be defined by the build"
#endif

namespace
{

int g_checks = 0;
int g_failures = 0;

void check(bool condition, const std::string& name)
{
    ++g_checks;
    if (!condition)
    {
        ++g_failures;
        std::cerr << "FAIL: " << name << '\n';
    }
}

template <typename T, typename U>
void checkEqual(const T& actual, const U& expected, const std::string& name)
{
    ++g_checks;
    if (!(actual == static_cast<T>(expected)))
    {
        ++g_failures;
        std::cerr << "FAIL: " << name << " (expected " << expected
                  << ", got " << actual << ")\n";
    }
}

//--------------------------------------------------------------------------
// A CSV reader just big enough for this fixture: comma separated, optional
// double quotes around a cell, "" as an escaped quote inside a quoted cell.
// Quoted cells matter because the grouped-command cells and the multi-page
// cells both contain commas.
//--------------------------------------------------------------------------
std::vector<std::string> splitCsvLine(const std::string& line)
{
    std::vector<std::string> cells;
    std::string cell;
    bool inQuotes = false;

    for (std::size_t charIdx = 0; charIdx < line.size(); charIdx++)
    {
        const char c = line[charIdx];

        if (inQuotes)
        {
            if (c == '"')
            {
                if (charIdx + 1 < line.size() && line[charIdx + 1] == '"')
                {
                    cell.push_back('"');
                    charIdx++;
                }
                else
                {
                    inQuotes = false;
                }
            }
            else
            {
                cell.push_back(c);
            }
        }
        else if (c == '"')
        {
            inQuotes = true;
        }
        else if (c == ',')
        {
            cells.push_back(cell);
            cell.clear();
        }
        else if (c != '\r')
        {
            cell.push_back(c);
        }
    }

    cells.push_back(cell);
    return cells;
}

// Expands a trigger cell into the trigger names it names. A grouped cell looks
// like "{cmd_ADD,cmd_REMOVE,...}"; anything else is a single name.
std::vector<std::string> expandTriggerCell(const std::string& cell)
{
    std::vector<std::string> triggers;

    if (cell.size() >= 2 && cell.front() == '{' && cell.back() == '}')
    {
        const std::string inner = cell.substr(1, cell.size() - 2);
        std::string name;
        for (std::size_t charIdx = 0; charIdx < inner.size(); charIdx++)
        {
            if (inner[charIdx] == ',')
            {
                if (!name.empty()) triggers.push_back(name);
                name.clear();
            }
            else if (inner[charIdx] != ' ')
            {
                name.push_back(inner[charIdx]);
            }
        }
        if (!name.empty()) triggers.push_back(name);
    }
    else
    {
        triggers.push_back(cell);
    }

    return triggers;
}

struct CsvRow
{
    std::string machine;
    std::string fromState;
    std::string triggerCell;
    std::string guard;
    std::string action;
    std::string toState;
};

bool loadCsv(const std::string& path, std::vector<CsvRow>& rows)
{
    std::ifstream input(path);
    if (!input.is_open())
    {
        std::cerr << "FAIL: cannot open fixture " << path << '\n';
        return false;
    }

    std::string line;
    bool sawHeader = false;

    while (std::getline(input, line))
    {
        if (line.empty()) continue;

        const std::vector<std::string> cells = splitCsvLine(line);
        if (!sawHeader)
        {
            sawHeader = true;
            if (cells.size() < 6 || cells[0] != "machine")
            {
                std::cerr << "FAIL: unexpected fixture header\n";
                return false;
            }
            continue;
        }

        if (cells.size() < 6)
        {
            std::cerr << "FAIL: short fixture row: " << line << '\n';
            return false;
        }

        CsvRow row;
        row.machine = cells[0];
        row.fromState = cells[1];
        row.triggerCell = cells[2];
        row.guard = cells[3];
        row.action = cells[4];
        row.toState = cells[5];
        rows.push_back(row);
    }

    return true;
}

pf_SolverMachineKind kindFromMachineName(const std::string& machine)
{
    // The CSV uses the rf_ prefix from the canonical model; the code uses pf_.
    return (machine == "rf_RmpSolverStateMachine")
        ? pf_SolverMachineKind::Rmp
        : pf_SolverMachineKind::Subprob;
}

const char* outcomeName(pf_TransitionOutcome outcome)
{
    switch (outcome)
    {
    case pf_TransitionOutcome::Applied:         return "Applied";
    case pf_TransitionOutcome::Deferred:        return "Deferred";
    case pf_TransitionOutcome::Rejected:        return "Rejected";
    case pf_TransitionOutcome::NoOp:            return "NoOp";
    case pf_TransitionOutcome::PolicyDependent: return "PolicyDependent";
    }
    return "Unknown";
}

// The outcome a row is expected to produce when its guard holds, derived from
// the row exactly as the machine derives it. Deliberately re-derived here from
// the CSV text rather than asked of the machine, so that a change to one side
// and not the other is a test failure.
pf_TransitionOutcome expectedOutcome(const CsvRow& row)
{
    if (row.toState == "policy_dependent") return pf_TransitionOutcome::PolicyDependent;
    if (row.action == "no_op") return pf_TransitionOutcome::NoOp;
    if (row.action.compare(0, 6, "queue_") == 0) return pf_TransitionOutcome::Deferred;
    return pf_TransitionOutcome::Applied;
}

// Every command a service can receive from outside. The negative matrix walks
// this list, not just the ones the CSV happens to mention.
const pfCmd_ns::cmdId kAllExternalCommands[] =
{
    pfCmd_ns::cmd_NONE,     pfCmd_ns::cmd_MESSAGE,  pfCmd_ns::cmd_ALERT,
    pfCmd_ns::cmd_START,    pfCmd_ns::cmd_STOP,     pfCmd_ns::cmd_SOLVE,
    pfCmd_ns::cmd_WAIT,     pfCmd_ns::cmd_HALT,     pfCmd_ns::cmd_RESULTS,
    pfCmd_ns::cmd_OVERLOOK, pfCmd_ns::cmd_SETUP,    pfCmd_ns::cmd_UPDATE,
    pfCmd_ns::cmd_SELECT,   pfCmd_ns::cmd_ADD,      pfCmd_ns::cmd_REMOVE,
    pfCmd_ns::cmd_LOAD,     pfCmd_ns::cmd_SAVE,     pfCmd_ns::cmd_REGISTER,
    pfCmd_ns::cmd_REQUEST,  pfCmd_ns::cmd_UTILIZE
};

const pfSolver_ns::solverStates kAllStates[] =
{
    pfSolver_ns::st_NONE,
    pfSolver_ns::st_READY,
    pfSolver_ns::st_RUNNING_SOLVER,
    pfSolver_ns::st_SENDING_COSTS,
    pfSolver_ns::st_SENDING_PRICES,
    pfSolver_ns::st_WAITING_COSTS,
    pfSolver_ns::st_WAITING_PRICES,
    pfSolver_ns::st_COMPLETED
};

std::string rowLabel(const CsvRow& row, const std::string& trigger)
{
    return row.machine + " / " + row.fromState + " / " + trigger;
}

//--------------------------------------------------------------------------
// Sweeps
//--------------------------------------------------------------------------

void runPositiveSweep(const std::vector<CsvRow>& rows)
{
    for (std::size_t rowIdx = 0; rowIdx < rows.size(); rowIdx++)
    {
        const CsvRow& row = rows[rowIdx];

        pfSolver_ns::solverStates fromState = pfSolver_ns::st_NONE;
        if (!pf_SolverStateMachine::stateFromName(row.fromState, fromState))
        {
            check(false, "unknown from_state " + row.fromState);
            continue;
        }

        pfSolver_ns::solverStates expectedTo = fromState;
        const bool policyRow = (row.toState == "policy_dependent");
        if (!policyRow && !pf_SolverStateMachine::stateFromName(row.toState, expectedTo))
        {
            check(false, "unknown to_state " + row.toState);
            continue;
        }

        // A deferring row does not move the machine, whatever to_state says.
        if (expectedOutcome(row) == pf_TransitionOutcome::Deferred || policyRow)
        {
            expectedTo = fromState;
        }

        const std::vector<std::string> triggers = expandTriggerCell(row.triggerCell);

        for (std::size_t triggerIdx = 0; triggerIdx < triggers.size(); triggerIdx++)
        {
            const std::string& triggerName = triggers[triggerIdx];
            const std::string label = rowLabel(row, triggerName);

            std::string seenAction;
            const std::string expectedGuard = row.guard;

            pf_SolverStateMachine machine(
                kindFromMachineName(row.machine),
                [&expectedGuard](const std::string& guardName)
                {
                    // The row's own guard holds; nothing else should be asked.
                    return guardName == expectedGuard;
                },
                [&seenAction](const std::string& actionName)
                {
                    seenAction = actionName;
                });

            machine.setStateForTest(fromState);

            pf_TransitionResult result;
            pfCmd_ns::cmdId command = pfCmd_ns::cmd_NONE;
            pf_RuntimeEvent runtimeEvent = pf_RuntimeEvent::ev_transport_fault;

            if (pf_SolverStateMachine::commandFromName(triggerName, command))
            {
                // high_priority is the only guard a command dispatch carries
                // out of band; make it hold for the positive sweep.
                result = machine.dispatchCommand(command, true);
            }
            else if (pf_SolverStateMachine::eventFromName(triggerName, runtimeEvent))
            {
                result = machine.dispatchEvent(runtimeEvent);
            }
            else
            {
                check(false, "unknown trigger " + triggerName);
                continue;
            }

            checkEqual(
                std::string(outcomeName(result.outcome)),
                std::string(outcomeName(expectedOutcome(row))),
                "outcome: " + label);

            checkEqual(
                std::string(pf_SolverStateMachine::stateName(result.toState)),
                std::string(pf_SolverStateMachine::stateName(expectedTo)),
                "to_state: " + label);

            checkEqual(
                std::string(pf_SolverStateMachine::stateName(machine.state())),
                std::string(pf_SolverStateMachine::stateName(expectedTo)),
                "machine state after dispatch: " + label);

            checkEqual(result.actionName, row.action, "action name: " + label);

            // Applied and PolicyDependent rows are the ones that run an action.
            if (result.outcome == pf_TransitionOutcome::Applied
                || result.outcome == pf_TransitionOutcome::PolicyDependent)
            {
                checkEqual(seenAction, row.action, "action sink invoked: " + label);
            }

            if (result.outcome == pf_TransitionOutcome::Deferred)
            {
                check(result.hasDeferralTag, "deferral tag present: " + label);
            }
        }
    }
}

void runGuardFalseSweep(const std::vector<CsvRow>& rows)
{
    for (std::size_t rowIdx = 0; rowIdx < rows.size(); rowIdx++)
    {
        const CsvRow& row = rows[rowIdx];

        // Rows with no guard have nothing to falsify. The one non-boolean
        // guard, policy=retry|ignore|fail, is not a predicate: it names the
        // policy hook, and the machine never passes it to the resolver.
        if (row.guard.empty()) continue;
        if (row.guard.compare(0, 7, "policy=") == 0) continue;

        pfSolver_ns::solverStates fromState = pfSolver_ns::st_NONE;
        if (!pf_SolverStateMachine::stateFromName(row.fromState, fromState)) continue;

        const std::vector<std::string> triggers = expandTriggerCell(row.triggerCell);

        for (std::size_t triggerIdx = 0; triggerIdx < triggers.size(); triggerIdx++)
        {
            const std::string& triggerName = triggers[triggerIdx];
            const std::string label = rowLabel(row, triggerName) + " [guard false]";

            bool actionRan = false;

            pf_SolverStateMachine machine(
                kindFromMachineName(row.machine),
                [](const std::string&) { return false; },
                [&actionRan](const std::string&) { actionRan = true; });

            machine.setStateForTest(fromState);

            pf_TransitionResult result;
            pfCmd_ns::cmdId command = pfCmd_ns::cmd_NONE;
            pf_RuntimeEvent runtimeEvent = pf_RuntimeEvent::ev_transport_fault;

            if (pf_SolverStateMachine::commandFromName(triggerName, command))
            {
                // false here is both the boolean resolver's answer and the
                // out-of-band high_priority value.
                result = machine.dispatchCommand(command, false);
            }
            else if (pf_SolverStateMachine::eventFromName(triggerName, runtimeEvent))
            {
                result = machine.dispatchEvent(runtimeEvent);
            }
            else
            {
                continue;
            }

            checkEqual(
                std::string(pf_SolverStateMachine::stateName(result.toState)),
                std::string(pf_SolverStateMachine::stateName(fromState)),
                "no transition: " + label);

            checkEqual(
                std::string(pf_SolverStateMachine::stateName(machine.state())),
                std::string(pf_SolverStateMachine::stateName(fromState)),
                "machine state unmoved: " + label);

            check(result.outcome != pf_TransitionOutcome::Applied,
                  "outcome is not Applied: " + label);

            check(!actionRan, "no action ran: " + label);

            // The CSV's cmd_ALERT notes prescribe the else-branch explicitly:
            // a non-high-priority alert is queued under the general deferred
            // command rule rather than being dropped.
            if (row.guard == "high_priority")
            {
                checkEqual(
                    std::string(outcomeName(result.outcome)),
                    std::string("Deferred"),
                    "non-high-priority alert is queued: " + label);
            }
            else
            {
                checkEqual(
                    std::string(outcomeName(result.outcome)),
                    std::string("Rejected"),
                    "unmet guard rejects: " + label);
            }
        }
    }
}

void runNegativeMatrix(const std::vector<CsvRow>& rows)
{
    const pf_SolverMachineKind kinds[] =
    {
        pf_SolverMachineKind::Rmp,
        pf_SolverMachineKind::Subprob
    };

    const char* machineNames[] =
    {
        "rf_RmpSolverStateMachine",
        "rf_SubprobSolverStateMachine"
    };

    for (std::size_t kindIdx = 0; kindIdx < 2; kindIdx++)
    {
        for (std::size_t stateIdx = 0;
             stateIdx < sizeof(kAllStates) / sizeof(kAllStates[0]);
             stateIdx++)
        {
            const pfSolver_ns::solverStates fromState = kAllStates[stateIdx];

            for (std::size_t cmdIdx = 0;
                 cmdIdx < sizeof(kAllExternalCommands) / sizeof(kAllExternalCommands[0]);
                 cmdIdx++)
            {
                const pfCmd_ns::cmdId command = kAllExternalCommands[cmdIdx];

                // Covered by a row?
                bool covered = false;
                for (std::size_t rowIdx = 0; rowIdx < rows.size() && !covered; rowIdx++)
                {
                    const CsvRow& row = rows[rowIdx];
                    if (row.machine != machineNames[kindIdx]) continue;

                    pfSolver_ns::solverStates rowState = pfSolver_ns::st_NONE;
                    if (!pf_SolverStateMachine::stateFromName(row.fromState, rowState)) continue;
                    if (rowState != fromState) continue;

                    const std::vector<std::string> triggers = expandTriggerCell(row.triggerCell);
                    for (std::size_t t = 0; t < triggers.size(); t++)
                    {
                        pfCmd_ns::cmdId rowCommand = pfCmd_ns::cmd_NONE;
                        if (pf_SolverStateMachine::commandFromName(triggers[t], rowCommand)
                            && rowCommand == command)
                        {
                            covered = true;
                            break;
                        }
                    }
                }

                if (covered) continue;

                bool actionRan = false;
                pf_SolverStateMachine machine(
                    kinds[kindIdx],
                    [](const std::string&) { return true; },
                    [&actionRan](const std::string&) { actionRan = true; });

                machine.setStateForTest(fromState);
                const pf_TransitionResult result = machine.dispatchCommand(command, true);

                const std::string label =
                    std::string(machineNames[kindIdx]) + " / "
                    + pf_SolverStateMachine::stateName(fromState) + " / "
                    + pf_SolverStateMachine::commandName(command)
                    + " [uncovered]";

                checkEqual(
                    std::string(outcomeName(result.outcome)),
                    std::string("Rejected"),
                    "uncovered pair is rejected: " + label);

                checkEqual(
                    std::string(pf_SolverStateMachine::stateName(machine.state())),
                    std::string(pf_SolverStateMachine::stateName(fromState)),
                    "uncovered pair does not move the machine: " + label);

                check(!actionRan, "uncovered pair runs no action: " + label);
            }
        }
    }
}

//--------------------------------------------------------------------------
// pf_DeferredCommandQueue
//--------------------------------------------------------------------------

pfCmd_ns::pfCmd makeCommand(pfCmd_ns::cmdId id, const std::string& marker)
{
    pfCmd_ns::pfCmd command;
    command.command = id;
    command.options.push_back(std::make_pair(std::string("marker"), marker));
    return command;
}

std::string markerOf(const pf_DeferredCommand& entry)
{
    if (entry.payload.options.empty()) return std::string();
    return entry.payload.options.front().second;
}

void runDeferredQueueTests()
{
    //----------------------------------------------------------------------
    // FIFO within a tag.
    //----------------------------------------------------------------------
    {
        pf_DeferredCommandQueue queue;
        queue.push(makeCommand(pfCmd_ns::cmd_ADD, "a"), pf_DeferralTag::until_completed_or_none);
        queue.push(makeCommand(pfCmd_ns::cmd_REMOVE, "b"), pf_DeferralTag::until_completed_or_none);
        queue.push(makeCommand(pfCmd_ns::cmd_SAVE, "c"), pf_DeferralTag::until_completed_or_none);

        checkEqual(queue.size(), std::size_t(3), "queue holds three entries");

        const std::vector<pf_DeferredCommand> released =
            queue.drainEligible(pfSolver_ns::st_COMPLETED);

        checkEqual(released.size(), std::size_t(3), "st_COMPLETED releases all three");
        checkEqual(markerOf(released[0]), std::string("a"), "FIFO position 0");
        checkEqual(markerOf(released[1]), std::string("b"), "FIFO position 1");
        checkEqual(markerOf(released[2]), std::string("c"), "FIFO position 2");
        check(queue.empty(), "queue is empty after a full drain");
    }

    //----------------------------------------------------------------------
    // st_NONE releases the same tag as st_COMPLETED.
    //----------------------------------------------------------------------
    {
        pf_DeferredCommandQueue queue;
        queue.push(makeCommand(pfCmd_ns::cmd_LOAD, "a"), pf_DeferralTag::until_completed_or_none);
        const std::vector<pf_DeferredCommand> released =
            queue.drainEligible(pfSolver_ns::st_NONE);
        checkEqual(released.size(), std::size_t(1), "st_NONE releases until_completed_or_none");
    }

    //----------------------------------------------------------------------
    // Tag isolation: a held entry neither is released nor reorders the
    // released ones.
    //----------------------------------------------------------------------
    {
        pf_DeferredCommandQueue queue;
        queue.push(makeCommand(pfCmd_ns::cmd_ADD, "held-costs"), pf_DeferralTag::until_waiting_costs);
        queue.push(makeCommand(pfCmd_ns::cmd_ADD, "free-1"), pf_DeferralTag::until_completed_or_none);
        queue.push(makeCommand(pfCmd_ns::cmd_ADD, "held-prices"), pf_DeferralTag::until_waiting_prices);
        queue.push(makeCommand(pfCmd_ns::cmd_ADD, "free-2"), pf_DeferralTag::until_completed_or_none);

        const std::vector<pf_DeferredCommand> released =
            queue.drainEligible(pfSolver_ns::st_COMPLETED);

        checkEqual(released.size(), std::size_t(2), "only the two free entries are released");
        checkEqual(markerOf(released[0]), std::string("free-1"), "tag isolation keeps order 0");
        checkEqual(markerOf(released[1]), std::string("free-2"), "tag isolation keeps order 1");
        checkEqual(queue.size(), std::size_t(2), "the two held entries stay queued");

        const std::vector<pf_DeferredCommand> costsReleased =
            queue.drainEligible(pfSolver_ns::st_WAITING_COSTS);
        checkEqual(costsReleased.size(), std::size_t(1), "st_WAITING_COSTS releases its tag only");
        checkEqual(markerOf(costsReleased[0]), std::string("held-costs"), "correct tag released");

        const std::vector<pf_DeferredCommand> pricesReleased =
            queue.drainEligible(pfSolver_ns::st_WAITING_PRICES);
        checkEqual(pricesReleased.size(), std::size_t(1), "st_WAITING_PRICES releases its tag only");
        checkEqual(markerOf(pricesReleased[0]), std::string("held-prices"), "correct tag released");
        check(queue.empty(), "queue drains completely across the three states");
    }

    //----------------------------------------------------------------------
    // A busy state releases nothing.
    //----------------------------------------------------------------------
    {
        pf_DeferredCommandQueue queue;
        queue.push(makeCommand(pfCmd_ns::cmd_ADD, "a"), pf_DeferralTag::until_completed_or_none);
        queue.push(makeCommand(pfCmd_ns::cmd_ADD, "b"), pf_DeferralTag::until_waiting_costs);
        queue.push(makeCommand(pfCmd_ns::cmd_ADD, "c"), pf_DeferralTag::until_waiting_prices);

        const std::vector<pf_DeferredCommand> released =
            queue.drainEligible(pfSolver_ns::st_RUNNING_SOLVER);
        check(released.empty(), "st_RUNNING_SOLVER releases nothing");
        checkEqual(queue.size(), std::size_t(3), "everything stays queued while busy");
    }

    //----------------------------------------------------------------------
    // The payload is a deep copy: mutating the source afterwards must not be
    // visible in the queue.
    //----------------------------------------------------------------------
    {
        pf_DeferredCommandQueue queue;
        pfCmd_ns::pfCmd source = makeCommand(pfCmd_ns::cmd_SAVE, "original");
        queue.push(source, pf_DeferralTag::until_completed_or_none);

        source.options.front().second = "mutated";
        source.command = pfCmd_ns::cmd_LOAD;
        source.options.clear();

        const std::vector<pf_DeferredCommand> released =
            queue.drainEligible(pfSolver_ns::st_NONE);

        checkEqual(released.size(), std::size_t(1), "the copied entry survives");
        checkEqual(markerOf(released[0]), std::string("original"), "option strings were deep copied");
        checkEqual(released[0].payload.command, pfCmd_ns::cmd_SAVE, "command id was copied");
    }
}

//--------------------------------------------------------------------------
// A policy-dependent transition is completed by its owner, not by the table.
//--------------------------------------------------------------------------
void runPolicyDependentTests()
{
    pf_SolverStateMachine machine(
        pf_SolverMachineKind::Rmp,
        [](const std::string&) { return true; },
        [](const std::string&) {});

    machine.setStateForTest(pfSolver_ns::st_WAITING_COSTS);

    const pf_TransitionResult result =
        machine.dispatchEvent(pf_RuntimeEvent::ev_subprob_solution_timeout);

    checkEqual(
        std::string(outcomeName(result.outcome)),
        std::string("PolicyDependent"),
        "timeout is policy dependent");

    checkEqual(
        std::string(pf_SolverStateMachine::stateName(machine.state())),
        std::string(pf_SolverStateMachine::stateName(pfSolver_ns::st_WAITING_COSTS)),
        "the machine waits for the policy before moving");

    // policy=ignore, which is the default and today's proven behaviour, resumes
    // the master loop so that the next block's pricing request is legal.
    check(machine.resolvePolicyDependent(pfSolver_ns::st_RUNNING_SOLVER),
          "the policy resolves the pending transition");

    checkEqual(
        std::string(pf_SolverStateMachine::stateName(machine.state())),
        std::string(pf_SolverStateMachine::stateName(pfSolver_ns::st_RUNNING_SOLVER)),
        "policy=ignore resumes the master loop");

    // A second resolve has nothing outstanding and must refuse.
    check(!machine.resolvePolicyDependent(pfSolver_ns::st_NONE),
          "resolving twice is refused");
}

//--------------------------------------------------------------------------
// A HALT CANCELS A POLICY DECISION LEFT PENDING. The decision is about the
// state the machine stood in when the timeout arrived; resolving it after a
// halt must not write the policy's state over the halt.
//--------------------------------------------------------------------------
void runHaltCancelsPendingPolicyTests()
{
    pf_SolverStateMachine machine(
        pf_SolverMachineKind::Rmp,
        [](const std::string&) { return true; },
        [](const std::string&) {});

    machine.setStateForTest(pfSolver_ns::st_WAITING_COSTS);
    const pf_TransitionResult timedOut = machine.dispatchEvent(pf_RuntimeEvent::ev_subprob_solution_timeout);
    checkEqual(std::string(outcomeName(timedOut.outcome)), std::string("PolicyDependent"),
               "a timeout leaves a policy decision pending");

    const pf_TransitionResult halted = machine.dispatchCommand(pfCmd_ns::cmd_HALT, true);
    checkEqual(std::string(outcomeName(halted.outcome)), std::string("Applied"), "the halt is applied");
    checkEqual(std::string(pf_SolverStateMachine::stateName(machine.state())),
               std::string(pf_SolverStateMachine::stateName(pfSolver_ns::st_NONE)), "the halt takes the machine to idle");

    check(!machine.resolvePolicyDependent(pfSolver_ns::st_RUNNING_SOLVER),
          "the decision the timeout left pending is refused after the halt");
    checkEqual(std::string(pf_SolverStateMachine::stateName(machine.state())),
               std::string(pf_SolverStateMachine::stateName(pfSolver_ns::st_NONE)),
               "and the machine stays halted: the policy's state is not written over the halt");

    // the control: with no transition between, the decision resolves as it always has
    machine.setStateForTest(pfSolver_ns::st_WAITING_COSTS);
    (void)machine.dispatchEvent(pf_RuntimeEvent::ev_subprob_solution_timeout);
    check(machine.resolvePolicyDependent(pfSolver_ns::st_RUNNING_SOLVER), "with no transition between, the decision resolves");
}

//--------------------------------------------------------------------------
// The two machines are genuinely different tables.
//--------------------------------------------------------------------------
void runMachineSeparationTests()
{
    pf_SolverStateMachine subprob(
        pf_SolverMachineKind::Subprob,
        [](const std::string&) { return true; },
        [](const std::string&) {});

    subprob.setStateForTest(pfSolver_ns::st_COMPLETED);
    const pf_TransitionResult solveResult = subprob.dispatchCommand(pfCmd_ns::cmd_SOLVE, true);
    checkEqual(
        std::string(outcomeName(solveResult.outcome)),
        std::string("Rejected"),
        "N2: the subproblem has no st_COMPLETED rerun path");

    pf_SolverStateMachine rmp(
        pf_SolverMachineKind::Rmp,
        [](const std::string&) { return true; },
        [](const std::string&) {});

    rmp.setStateForTest(pfSolver_ns::st_COMPLETED);
    const pf_TransitionResult rerunResult = rmp.dispatchCommand(pfCmd_ns::cmd_SOLVE, true);
    checkEqual(
        std::string(outcomeName(rerunResult.outcome)),
        std::string("Applied"),
        "N2: the RMP does have one");

    check(rmp.isKnownCommand(pfCmd_ns::cmd_SOLVE), "cmd_SOLVE is a known RMP trigger");
    check(!rmp.isKnownCommand(pfCmd_ns::cmd_REGISTER),
          "cmd_REGISTER is not in the RMP table at all");
    check(!rmp.isKnownCommand(pfCmd_ns::cmd_OVERLOOK),
          "cmd_OVERLOOK is not in the RMP table at all");
}

//--------------------------------------------------------------------------
// Durable-service re-entry
//
// The RMP service main loop does not break after one module, so the
// machine is driven a second time inside one process. Two
// distinct situations arise, and only one of them is reachable from the
// demo -- which is exactly why the other is pinned here rather than end to
// end. See docs/design/pf_commands_ownership.md section 6.
//--------------------------------------------------------------------------

void runDurableReentryTests()
{
    // 1. RE-ENTRY FROM st_COMPLETED. A second submission arrives after the
    //    first solve finished, so the machine is in st_COMPLETED. The CSV
    //    gives cmd_SOLVE and cmd_UPDATE their own rows out of that state, and
    //    both re-enter st_RUNNING_SOLVER. If either regressed to Rejected the
    //    service would accept a module and then quietly never solve it.
    {
        std::string ranAction;
        pf_SolverStateMachine machine(
            pf_SolverMachineKind::Rmp,
            [](const std::string&) { return true; },
            [&ranAction](const std::string& action) { ranAction = action; });

        machine.setStateForTest(pfSolver_ns::st_COMPLETED);
        const pf_TransitionResult solveAgain = machine.dispatchCommand(pfCmd_ns::cmd_SOLVE, true);

        checkEqual(std::string(outcomeName(solveAgain.outcome)), std::string("Applied"),
                   "durable re-entry: cmd_SOLVE from st_COMPLETED is applied");
        checkEqual(std::string(pf_SolverStateMachine::stateName(machine.state())),
                   std::string(pf_SolverStateMachine::stateName(pfSolver_ns::st_RUNNING_SOLVER)),
                   "durable re-entry: cmd_SOLVE from st_COMPLETED reruns the solve");
        checkEqual(ranAction, std::string("rerun_previous_problem"),
                   "durable re-entry: cmd_SOLVE runs rerun_previous_problem");
    }

    {
        std::string ranAction;
        pf_SolverStateMachine machine(
            pf_SolverMachineKind::Rmp,
            [](const std::string&) { return true; },
            [&ranAction](const std::string& action) { ranAction = action; });

        machine.setStateForTest(pfSolver_ns::st_COMPLETED);
        const pf_TransitionResult updateAndRerun = machine.dispatchCommand(pfCmd_ns::cmd_UPDATE, true);

        checkEqual(std::string(outcomeName(updateAndRerun.outcome)), std::string("Applied"),
                   "durable re-entry: cmd_UPDATE from st_COMPLETED is applied");
        checkEqual(std::string(pf_SolverStateMachine::stateName(machine.state())),
                   std::string(pf_SolverStateMachine::stateName(pfSolver_ns::st_RUNNING_SOLVER)),
                   "durable re-entry: cmd_UPDATE from st_COMPLETED applies updates and reruns");
        checkEqual(ranAction, std::string("update_previous_problem_and_rerun"),
                   "durable re-entry: cmd_UPDATE runs update_previous_problem_and_rerun");
    }

    // 2. A MODULE ARRIVING MID-SOLVE. cmd_SETUP has exactly one CSV row and it
    //    leaves st_NONE, so a module that turns up while a solve is already
    //    running is an uncovered pair and the machine must refuse it and stay
    //    put. That refusal is what pf_RmpService_Solver_Manager::setupRmp()'s
    //    quiescence guard relies on: the in-flight module keeps driving the
    //    solve and is not freed underneath it.
    //
    //    Today's demo cannot produce this -- pf_App submits, waits, and exits --
    //    so there is no end-to-end route to it, which is precisely the argument
    //    for asserting it here.
    {
        // Named as the CSV names them and resolved through the machine's own
        // mapping, so this cannot drift from the fixture: the RMP machine's
        // mid-solve states carry legacy enum aliases.
        const char* const midSolveNames[] = {
            "st_RUNNING_SOLVER",
            "st_SENDING_REDUCED_COSTS",
            "st_WAITING_SUBPROB_SOLUTION"
        };

        for (std::size_t i = 0; i < sizeof(midSolveNames) / sizeof(midSolveNames[0]); i++)
        {
            pfSolver_ns::solverStates midSolveState = pfSolver_ns::st_NONE;
            check(pf_SolverStateMachine::stateFromName(midSolveNames[i], midSolveState),
                  std::string("durable re-entry: fixture state resolves: ") + midSolveNames[i]);

            bool actionRan = false;
            pf_SolverStateMachine machine(
                pf_SolverMachineKind::Rmp,
                [](const std::string&) { return true; },
                [&actionRan](const std::string&) { actionRan = true; });

            machine.setStateForTest(midSolveState);
            const pf_TransitionResult result =
                machine.dispatchCommand(pfCmd_ns::cmd_SETUP, true);

            const std::string label =
                std::string("durable re-entry: cmd_SETUP in ")
                + midSolveNames[i];

            checkEqual(std::string(outcomeName(result.outcome)), std::string("Rejected"),
                       label + " is rejected");
            checkEqual(
                std::string(pf_SolverStateMachine::stateName(machine.state())),
                std::string(pf_SolverStateMachine::stateName(midSolveState)),
                label + " leaves the machine mid-solve");
            check(!actionRan, label + " runs no action");
        }
    }
}

//--------------------------------------------------------------------------
// SPOT UPDATES: the deferred cmd_UPDATE, and the release into
// setup.
//
// A module arriving with a HIGHER pf.problem_revision while a solve is active
// cannot be applied where it lands: cmd_SETUP has exactly one row in the
// frozen CSV and it leaves st_NONE, so forcing it mid-solve would be refused.
// The managers therefore hold the module and put the VERB through the
// machine's own deferred cmd_UPDATE rows:
//
//   row 21  rf_RmpSolverStateMachine, st_SENDING_REDUCED_COSTS, cmd_UPDATE
//           -> queue_until_waiting_subprob_solution
//   row 56  rf_SubprobSolverStateMachine, st_SENDING_SUBPROB_SOLUTION,
//           cmd_UPDATE -> queue_until_waiting_reduced_costs
//
// and adopt the held module when the tag's state is entered. These tests
// assert that whole chain at the level where it is decided: the row defers
// rather than applies, the tag is the one the release rule keys on, the
// release delivers the command back, and a cmd_SETUP is legal at the point the
// manager then re-enters manage() -- which is st_NONE, reached from any state
// by the cmd_HALT the durable-re-entry block dispatches first.
//
// This is asserted here rather than end to end because whether a service is
// caught mid-solve by an arriving module is a race that this fixture's
// timescale does not let a lane win reliably; the pf003m-upd lane says so in
// its own header and asserts the part that is deterministic.
//--------------------------------------------------------------------------
void runSpotUpdateDeferralTests()
{
    struct Case
    {
        const char* label;
        pf_SolverMachineKind kind;
        const char* fromState;
        const char* expectedAction;
        pf_DeferralTag expectedTag;
        pfSolver_ns::solverStates releaseState;
    };

    const Case cases[] = {
        { "RMP row 21", pf_SolverMachineKind::Rmp, "st_SENDING_REDUCED_COSTS",
          "queue_until_waiting_subprob_solution", pf_DeferralTag::until_waiting_costs,
          pfSolver_ns::st_WAITING_COSTS },
        { "Subprob row 56", pf_SolverMachineKind::Subprob, "st_SENDING_SUBPROB_SOLUTION",
          "queue_until_waiting_reduced_costs", pf_DeferralTag::until_waiting_prices,
          pfSolver_ns::st_WAITING_PRICES },
    };

    for (std::size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
    {
        const Case& testCase = cases[i];
        const std::string label = std::string("spot update: ") + testCase.label;

        pfSolver_ns::solverStates fromState = pfSolver_ns::st_NONE;
        check(pf_SolverStateMachine::stateFromName(testCase.fromState, fromState),
              label + ": the fixture state resolves");

        bool actionRan = false;
        pf_SolverStateMachine machine(
            testCase.kind,
            [](const std::string&) { return true; },
            [&actionRan](const std::string&) { actionRan = true; });

        machine.setStateForTest(fromState);
        const pf_TransitionResult deferred =
            machine.dispatchCommand(pfCmd_ns::cmd_UPDATE, true);

        // 1. The row DEFERS. If it ever applied instead, the manager would
        //    have to decide for itself when the module could be set up, which
        //    is exactly the decision the table is supposed to own.
        checkEqual(std::string(outcomeName(deferred.outcome)), std::string("Deferred"),
                   label + ": cmd_UPDATE is deferred, not applied");
        checkEqual(
            std::string(pf_SolverStateMachine::stateName(machine.state())),
            std::string(pf_SolverStateMachine::stateName(fromState)),
            label + ": the machine does not move");
        check(!actionRan, label + ": no action body runs on a deferral");
        check(deferred.deferralTag == testCase.expectedTag,
              label + ": the deferral carries the tag the release rule keys on");

        // 2. The queue holds it, and the tag's state -- and only that state --
        //    releases it.
        pf_DeferredCommandQueue queue;
        queue.push(makeCommand(pfCmd_ns::cmd_UPDATE, "held-update"), deferred.deferralTag);

        const std::vector<pf_DeferredCommand> notYet =
            queue.drainEligible(pfSolver_ns::st_RUNNING_SOLVER);
        checkEqual(notYet.size(), std::size_t(0),
                   label + ": st_RUNNING_SOLVER does not release it");

        const std::vector<pf_DeferredCommand> released =
            queue.drainEligible(testCase.releaseState);
        checkEqual(released.size(), std::size_t(1),
                   label + ": the tag's own state releases it");
        if (!released.empty())
        {
            checkEqual(static_cast<int>(released.front().payload.command),
                       static_cast<int>(pfCmd_ns::cmd_UPDATE),
                       label + ": what comes back is the cmd_UPDATE that was queued");
            checkEqual(markerOf(released.front()), std::string("held-update"),
                       label + ": with its payload intact");
        }

        // 3. THE RELEASE INTO SETUP. The manager re-enters manage() with the
        //    held module; the durable-re-entry block halts to idle first,
        //    because cmd_SETUP has no row anywhere else. Both halves are
        //    asserted: the halt is legal from the state the release left the
        //    machine in, and the setup is legal from where the halt lands.
        pf_SolverStateMachine adopting(
            testCase.kind,
            [](const std::string&) { return true; },
            [](const std::string&) {});
        adopting.setStateForTest(testCase.releaseState);

        const pf_TransitionResult halted =
            adopting.dispatchCommand(pfCmd_ns::cmd_HALT, true);
        checkEqual(std::string(outcomeName(halted.outcome)), std::string("Applied"),
                   label + ": cmd_HALT is applied from the release state");
        checkEqual(std::string(pf_SolverStateMachine::stateName(adopting.state())),
                   std::string(pf_SolverStateMachine::stateName(pfSolver_ns::st_NONE)),
                   label + ": the halt lands on st_NONE");

        const pf_TransitionResult setUp =
            adopting.dispatchCommand(pfCmd_ns::cmd_SETUP, true);
        checkEqual(std::string(outcomeName(setUp.outcome)), std::string("Applied"),
                   label + ": the held module's cmd_SETUP is applied after the halt");
        checkEqual(std::string(pf_SolverStateMachine::stateName(adopting.state())),
                   std::string(pf_SolverStateMachine::stateName(pfSolver_ns::st_READY)),
                   label + ": the machine is ready to serve the new revision");
    }

    // A module that arrives while the machine is RUNNING the solver has no
    // cmd_UPDATE row at all. The managers must not dispatch one there -- a
    // refusal would emit a state.command_rejected for a command they should
    // never have sent -- and this is the assertion that pins that reasoning to
    // the table rather than to a comment.
    {
        pf_SolverStateMachine machine(
            pf_SolverMachineKind::Rmp,
            [](const std::string&) { return true; },
            [](const std::string&) {});
        machine.setStateForTest(pfSolver_ns::st_RUNNING_SOLVER);
        const pf_TransitionResult refused =
            machine.dispatchCommand(pfCmd_ns::cmd_UPDATE, true);
        checkEqual(std::string(outcomeName(refused.outcome)), std::string("Rejected"),
                   "spot update: cmd_UPDATE has no row out of st_RUNNING_SOLVER");
    }
}

//--------------------------------------------------------------------------
// THE RESOURCE-DIRECTED ROWS.
//
// The positive sweep and the negative matrix above already cover these ten
// rows, because both read the CSV. What they cannot assert is the CLAIM the
// memo makes about them -- docs/design/resource_machine_rows.md -- namely:
//
//   1. the resource rows MIRROR the price rows through the same states, so a
//      resource master and a price master traverse the same positions;
//   2. adding them changed NO existing row: every price trigger still lands on
//      exactly the row it landed on before;
//   3. the timeout row shares the price timeout's policy hook, action name and
//      all, so there is one resolution path and not two;
//   4. a child accepts an allocation from BOTH st_READY and its resting state,
//      which is what lets it answer more than once.
//
// Those are the assertions below. (3) and (2) are the load-bearing ones: they
// are what a reviewer would otherwise have to take on trust from a diff.
//--------------------------------------------------------------------------
void runResourceRowTests()
{
    struct Mirror
    {
        const char* label;
        pf_SolverMachineKind kind;
        pfSolver_ns::solverStates fromState;
        pf_RuntimeEvent priceEvent;
        pf_RuntimeEvent resourceEvent;
        pfSolver_ns::solverStates toState;
        const char* priceAction;
        const char* resourceAction;
    };

    const Mirror mirrors[] = {
        { "master generates", pf_SolverMachineKind::Rmp, pfSolver_ns::st_RUNNING_SOLVER,
          pf_RuntimeEvent::ev_generated_reduced_costs, pf_RuntimeEvent::ev_generated_allocation,
          pfSolver_ns::st_SENDING_PRICES,
          "publish_reduced_costs_to_subproblems", "publish_allocation_to_subproblems" },

        { "master publish ok", pf_SolverMachineKind::Rmp, pfSolver_ns::st_SENDING_PRICES,
          pf_RuntimeEvent::ev_reduced_costs_published_ok, pf_RuntimeEvent::ev_allocation_published,
          pfSolver_ns::st_WAITING_COSTS,
          "arm_subprob_solution_wait_for_current_iteration",
          "arm_resource_response_wait_for_current_iteration" },

        { "master publish failed", pf_SolverMachineKind::Rmp, pfSolver_ns::st_SENDING_PRICES,
          pf_RuntimeEvent::ev_reduced_costs_published_failed,
          pf_RuntimeEvent::ev_allocation_published_failed,
          pfSolver_ns::st_NONE,
          "emit_failed_to_publish_reduced_costs_and_reset",
          "emit_failed_to_publish_allocation_and_reset" },

        { "master all answers in", pf_SolverMachineKind::Rmp, pfSolver_ns::st_WAITING_COSTS,
          pf_RuntimeEvent::ev_all_subprob_solutions_received,
          pf_RuntimeEvent::ev_resource_responses_received,
          pfSolver_ns::st_RUNNING_SOLVER,
          "resume_rmp_iteration_with_subprob_solutions",
          "resume_resource_iteration_with_responses" },

        { "child first request", pf_SolverMachineKind::Subprob, pfSolver_ns::st_READY,
          pf_RuntimeEvent::ev_reduced_costs_received, pf_RuntimeEvent::ev_allocation_received,
          pfSolver_ns::st_RUNNING_SOLVER,
          "begin_subproblem_solve_for_reduced_costs", "begin_subproblem_solve_for_allocation" },

        { "child later request", pf_SolverMachineKind::Subprob, pfSolver_ns::st_WAITING_PRICES,
          pf_RuntimeEvent::ev_reduced_costs_received, pf_RuntimeEvent::ev_allocation_received,
          pfSolver_ns::st_RUNNING_SOLVER,
          "begin_subproblem_solve_for_next_iteration",
          "begin_subproblem_solve_for_next_allocation" },

        { "child answer ready", pf_SolverMachineKind::Subprob, pfSolver_ns::st_RUNNING_SOLVER,
          pf_RuntimeEvent::ev_subprob_solution_ready, pf_RuntimeEvent::ev_cut_ready,
          pfSolver_ns::st_SENDING_COSTS,
          "package_subprob_solution_for_rmp", "package_cut_for_resource_master" },

        { "child publish ok", pf_SolverMachineKind::Subprob, pfSolver_ns::st_SENDING_COSTS,
          pf_RuntimeEvent::ev_subprob_solution_published_ok, pf_RuntimeEvent::ev_cut_published,
          pfSolver_ns::st_WAITING_PRICES,
          "await_next_reduced_costs", "await_next_allocation" },

        { "child publish failed", pf_SolverMachineKind::Subprob, pfSolver_ns::st_SENDING_COSTS,
          pf_RuntimeEvent::ev_subprob_solution_published_failed,
          pf_RuntimeEvent::ev_cut_published_failed,
          pfSolver_ns::st_NONE,
          "emit_failed_to_publish_subprob_solution_and_reset",
          "emit_failed_to_publish_cut_and_reset" },
    };

    for (std::size_t i = 0; i < sizeof(mirrors) / sizeof(mirrors[0]); i++)
    {
        const Mirror& mirror = mirrors[i];
        const std::string label = std::string("resource mirror: ") + mirror.label;

        // (1) The RESOURCE row lands where the memo says it lands, running the
        //     resource action -- not the price one. Sharing an action name
        //     here would mean the manager published prices in resource mode.
        std::string ranAction;
        pf_SolverStateMachine resource(
            mirror.kind,
            [](const std::string&) { return true; },
            [&ranAction](const std::string& actionName) { ranAction = actionName; });
        resource.setStateForTest(mirror.fromState);

        const pf_TransitionResult applied = resource.dispatchEvent(mirror.resourceEvent);
        checkEqual(std::string(outcomeName(applied.outcome)), std::string("Applied"),
                   label + ": the resource event is applied");
        checkEqual(std::string(pf_SolverStateMachine::stateName(resource.state())),
                   std::string(pf_SolverStateMachine::stateName(mirror.toState)),
                   label + ": it lands on the same state the price row lands on");
        checkEqual(ranAction, std::string(mirror.resourceAction),
                   label + ": it runs the RESOURCE action, not the price one");

        // (2) THE NO-REGRESSION HALF. The price event out of the same state
        //     still does exactly what it always did. This is the assertion
        //     that the fixture change altered no existing row's semantics.
        std::string priceAction;
        pf_SolverStateMachine price(
            mirror.kind,
            [](const std::string&) { return true; },
            [&priceAction](const std::string& actionName) { priceAction = actionName; });
        price.setStateForTest(mirror.fromState);

        const pf_TransitionResult stillApplied = price.dispatchEvent(mirror.priceEvent);
        checkEqual(std::string(outcomeName(stillApplied.outcome)), std::string("Applied"),
                   label + ": the PRICE event out of the same state still applies");
        checkEqual(priceAction, std::string(mirror.priceAction),
                   label + ": and still runs its own unchanged action");
    }

    // (3) THE SHARED POLICY HOOK. The resource timeout is PolicyDependent and
    //     names the SAME action as the price timeout, which is the strongest
    //     available form of "the same policy-hook destination": one hook, one
    //     pf_ResolveNoSolution() path, no second resolution to keep in step.
    {
        std::string priceHook;
        std::string resourceHook;

        pf_SolverStateMachine priceTimeout(
            pf_SolverMachineKind::Rmp,
            [](const std::string&) { return true; },
            [&priceHook](const std::string& actionName) { priceHook = actionName; });
        priceTimeout.setStateForTest(pfSolver_ns::st_WAITING_COSTS);
        const pf_TransitionResult priceResult =
            priceTimeout.dispatchEvent(pf_RuntimeEvent::ev_subprob_solution_timeout);

        pf_SolverStateMachine resourceTimeout(
            pf_SolverMachineKind::Rmp,
            [](const std::string&) { return true; },
            [&resourceHook](const std::string& actionName) { resourceHook = actionName; });
        resourceTimeout.setStateForTest(pfSolver_ns::st_WAITING_COSTS);
        const pf_TransitionResult resourceResult =
            resourceTimeout.dispatchEvent(pf_RuntimeEvent::ev_resource_response_timeout);

        checkEqual(std::string(outcomeName(resourceResult.outcome)),
                   std::string("PolicyDependent"),
                   "resource timeout: the row is policy-dependent");
        checkEqual(std::string(outcomeName(priceResult.outcome)),
                   std::string("PolicyDependent"),
                   "price timeout: the row is still policy-dependent");
        checkEqual(resourceHook, priceHook,
                   "resource timeout: it reaches the SAME policy hook as the price timeout");
        checkEqual(resourceHook, std::string("apply_missing_subproblem_policy"),
                   "resource timeout: that hook is apply_missing_subproblem_policy");

        // Neither machine moved: a policy-dependent row leaves the state for
        // resolvePolicyDependent() to set.
        checkEqual(std::string(pf_SolverStateMachine::stateName(resourceTimeout.state())),
                   std::string(pf_SolverStateMachine::stateName(pfSolver_ns::st_WAITING_COSTS)),
                   "resource timeout: the machine waits for the policy to choose");
    }

    // (4) A resource event on the WRONG machine is rejected. The master's
    //     events are not the child's, and a mid that mixed them up would
    //     answer its parent with something it built for its children.
    {
        pf_SolverStateMachine child(
            pf_SolverMachineKind::Subprob,
            [](const std::string&) { return true; },
            [](const std::string&) {});
        child.setStateForTest(pfSolver_ns::st_RUNNING_SOLVER);
        const pf_TransitionResult wrongMachine =
            child.dispatchEvent(pf_RuntimeEvent::ev_generated_allocation);
        checkEqual(std::string(outcomeName(wrongMachine.outcome)), std::string("Rejected"),
                   "resource rows: ev_generated_allocation is a MASTER event only");

        pf_SolverStateMachine master(
            pf_SolverMachineKind::Rmp,
            [](const std::string&) { return true; },
            [](const std::string&) {});
        master.setStateForTest(pfSolver_ns::st_RUNNING_SOLVER);
        const pf_TransitionResult wrongMachine2 =
            master.dispatchEvent(pf_RuntimeEvent::ev_cut_ready);
        checkEqual(std::string(outcomeName(wrongMachine2.outcome)), std::string("Rejected"),
                   "resource rows: ev_cut_ready is a CHILD event only");
    }

    // (5) Every new event has a NAME, and the name round-trips through the
    //     CSV mapping. A new event whose spelling did not resolve would make
    //     the positive sweep silently skip its row rather than fail.
    {
        const pf_RuntimeEvent newEvents[] = {
            pf_RuntimeEvent::ev_generated_allocation,
            pf_RuntimeEvent::ev_allocation_published,
            pf_RuntimeEvent::ev_allocation_published_failed,
            pf_RuntimeEvent::ev_resource_responses_received,
            pf_RuntimeEvent::ev_resource_response_timeout,
            pf_RuntimeEvent::ev_allocation_received,
            pf_RuntimeEvent::ev_cut_ready,
            pf_RuntimeEvent::ev_cut_published,
            pf_RuntimeEvent::ev_cut_published_failed
        };
        for (std::size_t i = 0; i < sizeof(newEvents) / sizeof(newEvents[0]); i++)
        {
            const std::string spelling = pf_RuntimeEventName(newEvents[i]);
            check(spelling != "ev_unknown",
                  "resource rows: '" + spelling + "' has a name");
            pf_RuntimeEvent resolved = pf_RuntimeEvent::ev_setup_ok;
            check(pf_SolverStateMachine::eventFromName(spelling, resolved)
                      && resolved == newEvents[i],
                  "resource rows: '" + spelling + "' round-trips through eventFromName");
        }
    }
}

} // namespace

// A results request during a campaign: in each of the root's three campaign states it is deferred until the
// campaign completes and does not move the machine; the completed machine answers it with the completed solve.
void runResultsWhileRunningTests()
{
    const pfSolver_ns::solverStates running[3] = {pfSolver_ns::st_RUNNING_SOLVER, pfSolver_ns::st_SENDING_PRICES,
                                                  pfSolver_ns::st_WAITING_COSTS};
    for (int i = 0; i < 3; ++i)
    {
        std::string seenAction;
        pf_SolverStateMachine machine(
            pf_SolverMachineKind::Rmp,
            [](const std::string&) { return true; },
            [&seenAction](const std::string& actionName) { seenAction = actionName; });
        machine.setStateForTest(running[i]);
        const pf_TransitionResult result = machine.dispatchCommand(pfCmd_ns::cmd_RESULTS, false);
        const std::string state = pf_SolverStateMachine::stateName(running[i]);
        check(result.outcome == pf_TransitionOutcome::Deferred, "results while " + state + ": the request is deferred");
        check(result.hasDeferralTag && result.deferralTag == pf_DeferralTag::until_completed_or_none,
              "results while " + state + ": it waits until the campaign completes");
        check(machine.state() == running[i], "results while " + state + ": the machine stays where it was");
        pf_DeferredCommandQueue queue;
        queue.push(makeCommand(pfCmd_ns::cmd_RESULTS, "results"), result.deferralTag);
        check(queue.drainEligible(running[i]).empty(), "results while " + state + ": it is not released while the campaign runs");
        check(queue.drainEligible(pfSolver_ns::st_COMPLETED).size() == 1U,
              "results while " + state + ": it is released when the campaign completes");
    }
    std::string completedAction;
    pf_SolverStateMachine completed(
        pf_SolverMachineKind::Rmp,
        [](const std::string&) { return true; },
        [&completedAction](const std::string& actionName) { completedAction = actionName; });
    completed.setStateForTest(pfSolver_ns::st_COMPLETED);
    (void)completed.dispatchCommand(pfCmd_ns::cmd_RESULTS, false);
    checkEqual(completedAction, std::string("return_results_idempotently"),
               "results when completed: answered with the completed solve");
    check(completed.state() == pfSolver_ns::st_COMPLETED, "results when completed: the machine stays completed");
}

int main(int argc, char** argv)
{
    // An argument runs one named case alone.
    if (argc > 1 && std::string(argv[1]) == "results_while_running")
    {
        runResultsWhileRunningTests();
        std::cout << "pf_SolverStateMachine_Tests results_while_running: " << g_failures << " of " << g_checks << " checks failed\n";
        return g_failures == 0 ? 0 : 1;
    }
    if (argc > 1 && std::string(argv[1]) == "halt_cancels_policy")
    {
        runHaltCancelsPendingPolicyTests();
        std::cout << "pf_SolverStateMachine_Tests halt_cancels_policy: " << g_failures << " of " << g_checks << " checks failed\n";
        return g_failures == 0 ? 0 : 1;
    }
    const std::string fixturePath =
        std::string(PF_TEST_FIXTURE_DIR) + "/pf_solver_state_transitions.csv";

    std::vector<CsvRow> rows;
    if (!loadCsv(fixturePath, rows))
    {
        std::cerr << "pf_SolverStateMachine tests FAILED: fixture not readable\n";
        return 1;
    }

    checkEqual(rows.size(), std::size_t(76), "the fixture has 76 transition rows");

    runPositiveSweep(rows);
    runGuardFalseSweep(rows);
    runNegativeMatrix(rows);
    runDeferredQueueTests();
    runPolicyDependentTests();
    runHaltCancelsPendingPolicyTests();
    runResultsWhileRunningTests();
    runMachineSeparationTests();
    runDurableReentryTests();
    runSpotUpdateDeferralTests();
    runResourceRowTests();

    if (g_failures != 0)
    {
        std::cerr << "pf_SolverStateMachine tests FAILED: " << g_failures
                  << " of " << g_checks << " checks\n";
        return 1;
    }
    std::cout << "pf_SolverStateMachine tests passed (" << g_checks << " checks)\n";
    return 0;
}
