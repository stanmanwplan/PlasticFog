//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_Conductor_RunScheduler.h"

#include <cmath>

namespace
{

/**
 * The grid slot that is due at or before the current time, as a count.  Back-to-back modes
 * have no grid, so they answer with the next slot unconditionally: every tick
 * is due the moment the previous run ended.
 */
std::uint32_t elapsedSlots(double startSeconds, double nowSeconds, double intervalSeconds)
{
    if (!(intervalSeconds > 0.0)) return 0U;
    const double elapsed = nowSeconds - startSeconds;
    if (!(elapsed > 0.0)) return 0U;
    const double slots = std::floor(elapsed / intervalSeconds);
    if (slots < 0.0) return 0U;
    if (slots > 4294967000.0) return 4294967000U;
    return static_cast<std::uint32_t>(slots);
}

} // namespace

pf_Conductor_RunScheduler::pf_Conductor_RunScheduler() = default;

void pf_Conductor_RunScheduler::configure(const pf_RunSpec& spec, double startSeconds)
{
    m_Spec = spec;

    // An absent block IS mode 'once'.  Saying so here rather than at every call
    // site is what keeps a plain `pf run` and a one-run campaign the same code
    // path -- and two code paths that must agree are two code paths that will
    // eventually disagree.
    if (!m_Spec.present)
    {
        m_Spec = pf_RunSpec();
        m_Spec.mode = "once";
    }

    m_StartSeconds = startSeconds;
    m_NextTick = 0U;
    m_Counters = pf_RunSchedulerCounters();
}

const pf_RunSpec& pf_Conductor_RunScheduler::spec() const noexcept
{
    return m_Spec;
}

double pf_Conductor_RunScheduler::startSeconds() const noexcept
{
    return m_StartSeconds;
}

std::uint32_t pf_Conductor_RunScheduler::totalRunCeiling() const noexcept
{
    std::uint32_t ceiling = 0U;   // 0 means unbounded

    if (m_Spec.mode == "once")
    {
        ceiling = 1U;
    }
    else if (m_Spec.mode == "counted")
    {
        ceiling = m_Spec.hasCount ? m_Spec.count : 1U;
    }

    // stop.maxRuns is a CEILING on every mode, not only on the unbounded ones.
    // An author who writes counted 10 and maxRuns 3 has stated two bounds and
    // means the smaller; treating maxRuns as continuous-only would silently
    // ignore a stated limit.
    if (m_Spec.stop.hasMaxRuns)
    {
        if (ceiling == 0U || m_Spec.stop.maxRuns < ceiling) ceiling = m_Spec.stop.maxRuns;
    }
    return ceiling;
}

pf_RunSchedulerDecision pf_Conductor_RunScheduler::decide(double nowSeconds) const
{
    pf_RunSchedulerDecision decision;
    decision.tickIndex = m_NextTick;

    if (m_Counters.stopped)
    {
        decision.action = pf_RunTickAction::Stop;
        decision.reason = m_Counters.stopReason;
        return decision;
    }

    // THE FAILURE STOP IS CHECKED FIRST, before the run ceiling, because a
    // campaign that has already failed its way out is stopped for THAT reason
    // and reporting "count reached" instead would describe a campaign that
    // completed.
    if (m_Counters.consecutiveFailures >= m_Spec.stop.consecutiveFailures)
    {
        decision.action = pf_RunTickAction::Stop;
        decision.reason =
            "consecutive_failures: " + std::to_string(m_Counters.consecutiveFailures) +
            " run(s) in a row failed, and the stop condition is " +
            std::to_string(m_Spec.stop.consecutiveFailures);
        return decision;
    }

    const std::uint32_t ceiling = totalRunCeiling();
    if (ceiling != 0U && m_Counters.started >= ceiling)
    {
        decision.action = pf_RunTickAction::Stop;
        if (m_Spec.mode == "once")
        {
            decision.reason = "mode_once: a single submission is the whole campaign";
        }
        else if (m_Spec.mode == "counted" && (!m_Spec.stop.hasMaxRuns || m_Spec.count <= m_Spec.stop.maxRuns))
        {
            decision.reason =
                "count_reached: " + std::to_string(m_Counters.started) + " of " +
                std::to_string(ceiling) + " runs started";
        }
        else
        {
            decision.reason =
                "max_runs_reached: " + std::to_string(m_Counters.started) + " of " +
                std::to_string(ceiling) + " runs started";
        }
        return decision;
    }

    // BACK-TO-BACK MODES have no grid: once, counted and continuous each run
    // the next tick as soon as the previous one is off the scheduler's hands.
    // Only 'interval' states a cadence, and only a cadence can be missed.
    if (m_Spec.mode != "interval" || !(m_Spec.intervalSeconds > 0.0))
    {
        decision.action = pf_RunTickAction::RunNow;
        decision.reason = "due: " + m_Spec.mode + " runs back to back";
        return decision;
    }

    const double due = m_StartSeconds + (static_cast<double>(m_NextTick) * m_Spec.intervalSeconds);
    if (nowSeconds + 1e-9 < due)
    {
        decision.action = pf_RunTickAction::Wait;
        decision.waitSeconds = due - nowSeconds;
        decision.reason =
            "interval: tick " + std::to_string(m_NextTick) + " is not due yet";
        return decision;
    }

    // The slot is due.  Is the NEXT one due as well?  If it is, this slot is
    // fully occupied by a run that overran it, which is the overlap case.
    const std::uint32_t elapsed = elapsedSlots(m_StartSeconds, nowSeconds, m_Spec.intervalSeconds);
    if (elapsed > m_NextTick)
    {
        if (m_Spec.overlap == "queue")
        {
            decision.action = pf_RunTickAction::RunNow;
            decision.queueDepth = elapsed - m_NextTick;
            decision.reason =
                "overlap_queue: tick " + std::to_string(m_NextTick) +
                " runs immediately; " + std::to_string(decision.queueDepth) +
                " further tick(s) are owed and will follow with no wait";
            return decision;
        }

        decision.action = pf_RunTickAction::Skip;
        decision.reason =
            "overlap_skip: tick " + std::to_string(m_NextTick) +
            " came due while the previous run was still occupying its slot, so it "
            "is a recorded no-op";
        return decision;
    }

    decision.action = pf_RunTickAction::RunNow;
    decision.reason = "due: interval tick " + std::to_string(m_NextTick);
    return decision;
}

void pf_Conductor_RunScheduler::onRunStarted(double)
{
    ++m_NextTick;
    ++m_Counters.started;
}

void pf_Conductor_RunScheduler::onRunFinished(double, bool succeeded)
{
    ++m_Counters.completed;
    if (succeeded)
    {
        m_Counters.consecutiveFailures = 0U;
    }
    else
    {
        ++m_Counters.failed;
        ++m_Counters.consecutiveFailures;
    }
}

void pf_Conductor_RunScheduler::applySkip(const pf_RunSchedulerDecision& decision)
{
    if (decision.action != pf_RunTickAction::Skip) return;
    ++m_NextTick;
    ++m_Counters.skipped;
}

void pf_Conductor_RunScheduler::stop(const std::string& reason)
{
    m_Counters.stopped = true;
    m_Counters.stopReason = reason;
}

const pf_RunSchedulerCounters& pf_Conductor_RunScheduler::counters() const noexcept
{
    return m_Counters;
}

std::uint32_t pf_Conductor_RunScheduler::nextTickIndex() const noexcept
{
    return m_NextTick;
}

std::string pf_Conductor_RunScheduler::warmStartFor(
    std::uint32_t runIndex,
    bool revisionChanged) const
{
    if (m_Spec.warmStart.policy != "carry_when_compatible") return "cold";
    if (runIndex == 0U) return "cold";
    if (revisionChanged) return m_Spec.warmStart.fallback.empty() ? "cold" : m_Spec.warmStart.fallback;
    return "carried";
}

const char* pf_Conductor_RunScheduler::toString(pf_RunTickAction action) noexcept
{
    switch (action)
    {
    case pf_RunTickAction::RunNow: return "run";
    case pf_RunTickAction::Wait:   return "wait";
    case pf_RunTickAction::Skip:   return "skip";
    case pf_RunTickAction::Stop:   return "stop";
    }
    return "stop";
}
