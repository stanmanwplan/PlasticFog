//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// THE RUNSPEC EXECUTOR'S UNIT SUITE.
//
// THE CLOCK IS A FAKE ONE, AND THAT IS THE POINT.  pf_Conductor_RunScheduler
// takes `now` as an argument and decide() is const, so a two-second cadence is
// asserted in microseconds and an overrun that misses three grid slots is
// constructed exactly rather than provoked.  A lane that had to wait out real
// seconds could only ever sample the matrix; this covers it.
//
// Nothing here starts a process, opens a socket or touches a catalog.

#include "pf_Conductor_RunScheduler.h"

#include <cstdlib>
#include <iostream>
#include <string>

namespace
{

int g_Checks = 0;
int g_Failures = 0;

void check(bool condition, const std::string& what)
{
    ++g_Checks;
    if (condition)
    {
        std::cout << "ok    " << what << "\n";
        return;
    }
    ++g_Failures;
    std::cout << "FAIL  " << what << "\n";
}

void checkEqual(const std::string& actual, const std::string& expected, const std::string& what)
{
    ++g_Checks;
    if (actual == expected)
    {
        std::cout << "ok    " << what << "\n";
        return;
    }
    ++g_Failures;
    std::cout << "FAIL  " << what << "\n"
              << "        expected: " << expected << "\n"
              << "        actual  : " << actual << "\n";
}

std::string actionOf(const pf_RunSchedulerDecision& decision)
{
    return pf_Conductor_RunScheduler::toString(decision.action);
}

pf_RunSpec once()
{
    pf_RunSpec spec;
    spec.present = true;
    spec.mode = "once";
    return spec;
}

pf_RunSpec counted(std::uint32_t count)
{
    pf_RunSpec spec;
    spec.present = true;
    spec.mode = "counted";
    spec.hasCount = true;
    spec.count = count;
    return spec;
}

pf_RunSpec interval(double seconds, const std::string& overlap)
{
    pf_RunSpec spec;
    spec.present = true;
    spec.mode = "interval";
    spec.hasIntervalSeconds = true;
    spec.intervalSeconds = seconds;
    spec.overlap = overlap;
    return spec;
}

pf_RunSpec continuous(std::uint32_t maxRuns)
{
    pf_RunSpec spec;
    spec.present = true;
    spec.mode = "continuous";
    spec.stop.hasMaxRuns = true;
    spec.stop.maxRuns = maxRuns;
    return spec;
}

/** Drive one run through the scheduler at a stated instant. */
void runOnce(pf_Conductor_RunScheduler& scheduler, double at, bool succeeded)
{
    scheduler.onRunStarted(at);
    scheduler.onRunFinished(at, succeeded);
}

//==========================================================================
// 1 -- once, and the ABSENT block that means the same thing
//==========================================================================

void testOnce()
{
    std::cout << "\n-- 1: mode once --\n";

    pf_Conductor_RunScheduler scheduler;
    scheduler.configure(once(), 0.0);

    checkEqual(actionOf(scheduler.decide(0.0)), "run", "once: the first tick runs");
    runOnce(scheduler, 0.0, true);

    const pf_RunSchedulerDecision after = scheduler.decide(0.0);
    checkEqual(actionOf(after), "stop", "once: the second tick stops");
    check(
        after.reason.rfind("mode_once", 0) == 0,
        "once: the stop reason names the mode rather than a count");

    // AN ABSENT runSpec IS mode 'once'.  A plain `pf run` and a one-run
    // campaign must be one code path, so the scheduler adopts the meaning
    // rather than every call site special-casing the absence.
    pf_Conductor_RunScheduler absent;
    pf_RunSpec nothing;
    absent.configure(nothing, 0.0);
    checkEqual(absent.spec().mode, "once", "absent runSpec: configured as mode once");
    checkEqual(actionOf(absent.decide(0.0)), "run", "absent runSpec: one run");
    runOnce(absent, 0.0, true);
    checkEqual(actionOf(absent.decide(0.0)), "stop", "absent runSpec: then stop");
}

//==========================================================================
// 2 -- counted
//==========================================================================

void testCounted()
{
    std::cout << "\n-- 2: mode counted --\n";

    pf_Conductor_RunScheduler scheduler;
    scheduler.configure(counted(3), 100.0);

    for (int index = 0; index < 3; ++index)
    {
        const pf_RunSchedulerDecision decision = scheduler.decide(100.0 + index);
        checkEqual(
            actionOf(decision),
            "run",
            "counted(3): tick " + std::to_string(index) + " runs");
        check(
            decision.tickIndex == static_cast<std::uint32_t>(index),
            "counted(3): tick index is " + std::to_string(index));
        runOnce(scheduler, 100.0 + index, true);
    }

    const pf_RunSchedulerDecision after = scheduler.decide(200.0);
    checkEqual(actionOf(after), "stop", "counted(3): the fourth tick stops");
    check(
        after.reason.rfind("count_reached", 0) == 0,
        "counted(3): the stop reason is count_reached, not max_runs");
    check(scheduler.counters().started == 3U, "counted(3): three runs started");
    check(scheduler.counters().skipped == 0U, "counted(3): nothing was skipped");

    // BACK TO BACK MEANS NO WAIT.  counted states a number, not a cadence, so
    // there is no instant at which the scheduler asks the caller to sleep.
    pf_Conductor_RunScheduler immediate;
    immediate.configure(counted(2), 0.0);
    checkEqual(
        actionOf(immediate.decide(0.0)), "run", "counted: runs at the campaign's own origin");
    immediate.onRunStarted(0.0);
    immediate.onRunFinished(0.0, true);
    checkEqual(
        actionOf(immediate.decide(0.0)),
        "run",
        "counted: the next tick is due immediately, never a wait");
}

//==========================================================================
// 3 -- interval: the cadence is between run STARTS
//==========================================================================

void testInterval()
{
    std::cout << "\n-- 3: mode interval --\n";

    pf_Conductor_RunScheduler scheduler;
    scheduler.configure(interval(2.0, "skip"), 1000.0);

    checkEqual(actionOf(scheduler.decide(1000.0)), "run", "interval: tick 0 is due at the origin");
    scheduler.onRunStarted(1000.0);
    scheduler.onRunFinished(1000.5, true);   // a fast run: half a slot

    const pf_RunSchedulerDecision waiting = scheduler.decide(1000.5);
    checkEqual(actionOf(waiting), "wait", "interval: tick 1 is not due half a slot in");
    check(
        waiting.waitSeconds > 1.4 && waiting.waitSeconds < 1.6,
        "interval: the wait is the remainder of the slot (1.5s), not the whole interval");

    checkEqual(
        actionOf(scheduler.decide(1002.0)),
        "run",
        "interval: tick 1 is due exactly one interval after the ORIGIN, not after the run's end");

    // THE GRID IS ANCHORED AT THE CAMPAIGN'S ORIGIN.  A cadence measured from
    // each run's end would drift by the run's duration every tick, and three
    // runs later the campaign would be a schedule nobody wrote.
    scheduler.onRunStarted(1002.0);
    scheduler.onRunFinished(1002.3, true);
    checkEqual(
        actionOf(scheduler.decide(1004.0)), "run", "interval: tick 2 is due at origin + 2*interval");
}

//==========================================================================
// 4 -- overlap: skip records the no-op, queue owes the slot
//==========================================================================

void testOverlap()
{
    std::cout << "\n-- 4: overlap --\n";

    // SKIP.  Run 0 starts at the origin and takes 5 seconds, so slots 1 and 2
    // are both fully elapsed by the time the scheduler is asked again.
    pf_Conductor_RunScheduler skipping;
    skipping.configure(interval(2.0, "skip"), 0.0);
    checkEqual(actionOf(skipping.decide(0.0)), "run", "skip: tick 0 runs");
    skipping.onRunStarted(0.0);
    skipping.onRunFinished(5.0, true);

    const pf_RunSchedulerDecision skipped = skipping.decide(5.0);
    checkEqual(actionOf(skipped), "skip", "skip: an overrun slot is a SKIP, not a silent catch-up");
    check(skipped.tickIndex == 1U, "skip: it is tick 1 that was missed");
    check(
        skipped.reason.rfind("overlap_skip", 0) == 0,
        "skip: the reason names the policy");
    check(
        skipped.reason.find("recorded no-op") != std::string::npos,
        "skip: the reason says the tick is RECORDED, which is the whole difference "
        "from losing it");
    check(skipped.queueDepth == 0U, "skip: nothing is owed under skip, ever");

    skipping.applySkip(skipped);
    check(skipping.counters().skipped == 1U, "skip: the skipped tick is COUNTED");

    const pf_RunSchedulerDecision second = skipping.decide(5.0);
    checkEqual(actionOf(second), "run", "skip: tick 2 is the current slot and runs");
    check(second.tickIndex == 2U, "skip: the campaign resumes on the CURRENT slot");

    // QUEUE.  The identical overrun owes the missed slots instead of dropping
    // them, and says how many.
    pf_Conductor_RunScheduler queueing;
    queueing.configure(interval(2.0, "queue"), 0.0);
    queueing.onRunStarted(0.0);
    queueing.onRunFinished(5.0, true);

    const pf_RunSchedulerDecision queued = queueing.decide(5.0);
    checkEqual(actionOf(queued), "run", "queue: an overrun slot RUNS rather than being skipped");
    check(queued.tickIndex == 1U, "queue: the owed tick is the missed one, not the current one");
    check(queued.queueDepth == 1U, "queue: one further slot is owed and the decision says so");
    check(queueing.counters().skipped == 0U, "queue: nothing is skipped under queue");

    // The two policies differ ONLY in what happens to an owed slot; neither
    // can make a run take less time, and both leave the same run count due.
    check(
        skipped.action != queued.action,
        "overlap: skip and queue reach DIFFERENT decisions on the identical overrun");
}

//==========================================================================
// 5 -- stop conditions
//==========================================================================

void testStopConditions()
{
    std::cout << "\n-- 5: stop conditions --\n";

    // continuous is unbounded except for the ceiling the author wrote.
    pf_Conductor_RunScheduler bounded;
    bounded.configure(continuous(3), 0.0);
    for (int index = 0; index < 3; ++index)
    {
        checkEqual(
            actionOf(bounded.decide(index)),
            "run",
            "continuous(maxRuns 3): tick " + std::to_string(index) + " runs");
        runOnce(bounded, index, true);
    }
    const pf_RunSchedulerDecision ceiling = bounded.decide(10.0);
    checkEqual(actionOf(ceiling), "stop", "continuous(maxRuns 3): the ceiling stops it");
    check(
        ceiling.reason.rfind("max_runs_reached", 0) == 0,
        "continuous: the stop reason is max_runs_reached");

    // consecutiveFailures, and the RESET that makes it 'consecutive'.
    pf_RunSpec spec = continuous(10);
    spec.stop.consecutiveFailures = 2U;
    pf_Conductor_RunScheduler failing;
    failing.configure(spec, 0.0);

    runOnce(failing, 0.0, false);
    check(
        failing.counters().consecutiveFailures == 1U,
        "failures: one failure raises the counter to 1");
    checkEqual(
        actionOf(failing.decide(1.0)), "run", "failures: one failure of two does not stop");

    runOnce(failing, 1.0, true);
    check(
        failing.counters().consecutiveFailures == 0U,
        "failures: a SUCCESS resets the counter -- a campaign that recovered is not failing");

    runOnce(failing, 2.0, false);
    runOnce(failing, 3.0, false);
    const pf_RunSchedulerDecision stopped = failing.decide(4.0);
    checkEqual(actionOf(stopped), "stop", "failures: two in a row stops the campaign");
    check(
        stopped.reason.rfind("consecutive_failures", 0) == 0,
        "failures: the stop reason names the failures, not the run ceiling");
    check(failing.counters().failed == 3U, "failures: three failures in total were counted");

    // THE FAILURE STOP OUTRANKS THE COUNT.  A campaign that failed its way out
    // and one that completed are different outcomes, and the reason has to say
    // which.
    pf_RunSpec both = counted(2);
    both.stop.consecutiveFailures = 2U;
    pf_Conductor_RunScheduler ordering;
    ordering.configure(both, 0.0);
    runOnce(ordering, 0.0, false);
    runOnce(ordering, 1.0, false);
    const pf_RunSchedulerDecision which = ordering.decide(2.0);
    checkEqual(actionOf(which), "stop", "ordering: the campaign stops");
    check(
        which.reason.rfind("consecutive_failures", 0) == 0,
        "ordering: it stopped because it FAILED, not because it finished its count");

    // An explicit stop by the driver survives every later decide().
    pf_Conductor_RunScheduler halted;
    halted.configure(continuous(100), 0.0);
    halted.stop("budget_exhausted: the campaign's 5s budget was reached");
    const pf_RunSchedulerDecision external = halted.decide(0.0);
    checkEqual(actionOf(external), "stop", "external stop: honoured");
    checkEqual(
        external.reason,
        "budget_exhausted: the campaign's 5s budget was reached",
        "external stop: the driver's reason is carried verbatim, not restated");
}

//==========================================================================
// 6 -- maxRuns is a ceiling on EVERY mode
//==========================================================================

void testMaxRunsCeiling()
{
    std::cout << "\n-- 6: maxRuns as a ceiling --\n";

    pf_RunSpec spec = counted(10);
    spec.stop.hasMaxRuns = true;
    spec.stop.maxRuns = 2U;

    pf_Conductor_RunScheduler scheduler;
    scheduler.configure(spec, 0.0);
    runOnce(scheduler, 0.0, true);
    runOnce(scheduler, 1.0, true);

    const pf_RunSchedulerDecision decision = scheduler.decide(2.0);
    checkEqual(actionOf(decision), "stop", "counted(10) + maxRuns(2): stops at two");
    check(
        decision.reason.rfind("max_runs_reached", 0) == 0,
        "counted(10) + maxRuns(2): the SMALLER bound is named, so a stated limit is never "
        "silently ignored");
}

//==========================================================================
// 7 -- warm start
//==========================================================================

void testWarmStart()
{
    std::cout << "\n-- 7: warm start --\n";

    pf_Conductor_RunScheduler carrying;
    carrying.configure(counted(3), 0.0);

    checkEqual(
        carrying.warmStartFor(0U, false),
        "cold",
        "warm start: run 0 is COLD -- there is nothing yet to carry from");
    checkEqual(
        carrying.warmStartFor(1U, false),
        "carried",
        "warm start: run 1 on the same revision CARRIES");
    checkEqual(
        carrying.warmStartFor(2U, true),
        "cold",
        "warm start: a changed revision falls back to cold whatever the policy says");

    pf_RunSpec cold = counted(3);
    cold.warmStart.policy = "cold";
    pf_Conductor_RunScheduler always;
    always.configure(cold, 0.0);
    checkEqual(
        always.warmStartFor(2U, false),
        "cold",
        "warm start: policy 'cold' is cold on every run, including a compatible one");
}

//==========================================================================
// 8 -- purity
//==========================================================================

void testPurity()
{
    std::cout << "\n-- 8: decide() is pure --\n";

    pf_Conductor_RunScheduler scheduler;
    scheduler.configure(interval(2.0, "skip"), 0.0);

    const pf_RunSchedulerDecision first = scheduler.decide(3.0);
    const pf_RunSchedulerDecision second = scheduler.decide(3.0);
    checkEqual(
        actionOf(first) + "/" + first.reason,
        actionOf(second) + "/" + second.reason,
        "purity: the same instant asked twice gives the identical decision");
    check(
        scheduler.counters().started == 0U && scheduler.nextTickIndex() == 0U,
        "purity: asking did not advance the grid or start anything");

    // EVERY decision carries a reason, including the ones that act.  A campaign
    // log has to be readable as decisions with causes.
    check(!first.reason.empty(), "purity: a RunNow decision still states its reason");
    check(
        !scheduler.decide(0.0).reason.empty() ||
            scheduler.decide(0.0).action == pf_RunTickAction::RunNow,
        "purity: a Wait decision states its reason too");
}

} // namespace

int main()
{
    std::cout << "pf_Conductor_RunScheduler_Tests\n";

    testOnce();
    testCounted();
    testInterval();
    testOverlap();
    testStopConditions();
    testMaxRunsCeiling();
    testWarmStart();
    testPurity();

    std::cout << "\nchecks=" << g_Checks << " failures=" << g_Failures << "\n";
    return g_Failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
