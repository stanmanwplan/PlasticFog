//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// THE RUNSPEC EXECUTOR.
//
// A CAMPAIGN is the activation of one app@rev on one deployment.  A RUN is one
// submit cycle inside it, with its own runId and its own correlation ID, and
// every run is catalogued.  This class decides WHEN the next run starts, WHEN a
// tick is a recorded no-op, and WHEN the campaign stops -- and it decides
// nothing else.
//
// ---------------------------------------------------------------------------
// IT IS A PURE DECISION ENGINE, AND THE CLOCK IS AN ARGUMENT
// ---------------------------------------------------------------------------
//
// decide() takes `now` as a double and is const.  It starts no process, reads
// no file and consults no wall clock of its own, so the whole tick / overlap /
// stop matrix is a UNIT TEST with a fake clock rather than a lane that has to
// wait out real seconds to observe a cadence.  Everything that changes state is
// an explicit call the driver makes AFTER acting: onRunStarted, onRunFinished,
// applySkip.  A decide() that mutated would make "what would happen next" an
// unaskable question.
//
// ---------------------------------------------------------------------------
// THE OVERLAP RULE, AND WHY IT IS ABOUT MISSED SLOTS
// ---------------------------------------------------------------------------
//
// The conductor executes a run SYNCHRONOUSLY -- it execs pf_App and waits (see
// pf_Conductor.h for the measurement that forced exec-based submission).  So at
// the moment the scheduler is asked, a previous run is never still in flight;
// what IS observable is that the run OVERRAN its slot.
//
// Ticks sit on a constant grid: tick k is due at campaignStart + k * interval.  A
// run that takes longer than the interval leaves one or more grid slots fully
// elapsed by the time the scheduler is asked again, and THAT is the overlap:
//
//   skip   (default)  each fully-elapsed slot is a RECORDED NO-OP with its
//                     reason, and the campaign resumes on the next slot.  A
//                     tick that silently vanished would make a campaign that
//                     ran 3 times indistinguishable from one that ran 7 and
//                     lost 4.
//   queue             the owed slots are executed back to back with no wait,
//                     and queueDepth says how many are owed.
//
// The two policies differ only in what happens to an owed slot, which is the
// only thing they can differ in: neither can make a run take less time.
//
// ---------------------------------------------------------------------------
// WARM START
// ---------------------------------------------------------------------------
//
// carry_when_compatible means: the SAME revision re-submitted to a live
// constellation goes over the re-arm/reuse path -- the services stay up,
// their Zimpl artifact cache is process-resident, and the standing evidence is
// a cacheHit=1 on the run that carried.  A revision change falls back to cold,
// which is the only defined fallback.  This class reports the DECISION; the
// evidence that the decision is honoured is the constellation's own, and the
// wb-repeat lane reads it out of the spawned services' logs.
//
// ---------------------------------------------------------------------------
// WHAT IS NOT HERE
// ---------------------------------------------------------------------------
//
// cron and event_triggered.  They are not spellable in the schema at all -- the
// mode enum refuses them -- so there is nothing here to refuse a second time.
// A queue-depth CEILING is also absent: v1 queues without a bound and says so,
// rather than dropping an owed tick under a policy no author asked for.

#pragma once

#include "pf_ProblemInput.h"

#include <cstdint>
#include <string>

/** What the scheduler says to do at this instant. */
enum class pf_RunTickAction
{
    RunNow,
    Wait,
    Skip,
    Stop
};

/**
 * One decision.  'reason' is ALWAYS populated, including for RunNow: a
 * campaign's log has to be readable as a sequence of decisions with causes, not
 * as a sequence of actions whose causes have to be reconstructed.
 */
struct pf_RunSchedulerDecision
{
    pf_RunTickAction action = pf_RunTickAction::Stop;

    /** Seconds to wait before asking again.  Meaningful only for Wait. */
    double waitSeconds = 0.0;

    /** The grid slot this decision is about. */
    std::uint32_t tickIndex = 0U;

    /** Owed slots under overlap 'queue'.  Zero under 'skip', always. */
    std::uint32_t queueDepth = 0U;

    std::string reason;
};

/** What has happened so far.  Every field is a count of an OBSERVED event. */
struct pf_RunSchedulerCounters
{
    std::uint32_t started = 0U;
    std::uint32_t completed = 0U;
    std::uint32_t failed = 0U;

    /** Ticks that came due while a run is still occupying their slot. */
    std::uint32_t skipped = 0U;

    /** Ticks executed late because 'queue' owed them. */
    std::uint32_t queued = 0U;

    std::uint32_t consecutiveFailures = 0U;

    bool stopped = false;
    std::string stopReason;
};

class pf_Conductor_RunScheduler
{
public:
    pf_Conductor_RunScheduler();

    /**
     * Adopt a runSpec and set the campaign's origin.  An ABSENT runSpec is
     * configured as mode 'once', which is what an absent block means -- and it
     * is the reason a plain `pf run` needs no special case here.
     */
    void configure(const pf_RunSpec& spec, double startSeconds);

    const pf_RunSpec& spec() const noexcept;
    double startSeconds() const noexcept;

    /** Pure.  Same arguments, same answer, no side effects. */
    pf_RunSchedulerDecision decide(double nowSeconds) const;

    void onRunStarted(double nowSeconds);
    void onRunFinished(double nowSeconds, bool succeeded);

    /** Record that a Skip decision is acted on.  Advances the grid by one slot. */
    void applySkip(const pf_RunSchedulerDecision& decision);

    /** Stop the campaign for a reason the driver observed (an operator, a fault). */
    void stop(const std::string& reason);

    const pf_RunSchedulerCounters& counters() const noexcept;

    /** The next grid slot that has not been run or skipped. */
    std::uint32_t nextTickIndex() const noexcept;

    /**
     * "carried" or "cold".  Run 0 of any campaign is cold -- there is nothing
     * to carry from -- and so is any run whose revision changed, whatever the
     * policy says.  Under policy 'cold' every run is cold.
     */
    std::string warmStartFor(std::uint32_t runIndex, bool revisionChanged) const;

    static const char* toString(pf_RunTickAction action) noexcept;

private:
    /**
     * The hard ceiling on runs implied by the mode and by stop.maxRuns, or 0
     * for "unbounded".  continuous with no maxRuns is the only unbounded case,
     * and a lane always bounds it.
     */
    std::uint32_t totalRunCeiling() const noexcept;

    pf_RunSpec m_Spec;
    double m_StartSeconds = 0.0;
    std::uint32_t m_NextTick = 0U;
    pf_RunSchedulerCounters m_Counters;
};
