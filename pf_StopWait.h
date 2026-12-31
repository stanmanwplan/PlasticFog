//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include "pf_Clock.h"
#include "pf_SyncGate.h"

#include <atomic>
#include <chrono>
#include <thread>

/**
 * EVERY BOUNDED WAIT IN A SERVICE WAKES ON THE STOP FLAG.
 *
 * THE FLAG is the one the service's SIGTERM path already sets: the
 * g_StopRequested of App_Rmp_Service.cpp / App_Subprob_Service.cpp, stored by
 * pf_HandleStopSignal() and nothing else (docs/design/dds_teardown.md, the
 * teardown rule). The handler notifies nothing.
 *
 * THE PATTERN IS THE SLICE, NOT A NOTIFY. The thread parked in a wait is the
 * service's own thread -- the one that would run the stop path -- so no other
 * thread exists to notify the wait after the handler returns. The heartbeat's
 * own pattern (pf_Heartbeat.cpp, 100 ms slices) is therefore the one every
 * wait takes: a wait longer than one slice is cut into slices, and the flag is
 * read between them. An event that ends the wait (a reply, a response, an
 * adoption record) still wakes it at once through its condition variable; the
 * slice only bounds how late a STOP is seen.
 *
 * THE SLICE is 100 ms (pfStopSlice()), within the 250 ms the invariant allows,
 * so a parked service leaves well inside the supervisor's 10 s grace.
 *
 * A WAIT ENDED BY THE FLAG IS Stopped, NEVER A TIMEOUT: its caller ends the
 * campaign it served with ONE named outcome, transport.service_stopping
 * (pf_NoSolutionCause::ServiceStopping), never a transport.timeout.
 *
 * Header-only and free of every service type, so the table tests drive it.
 */

/** The slice every stoppable wait is cut into. */
inline constexpr std::chrono::milliseconds pfStopSlice() { return std::chrono::milliseconds(100); }

/** True when the stop flag is given and set. A null flag is never set. */
inline bool pfStopRequested(const std::atomic<int>* stopFlag_ptr) noexcept
{
    return stopFlag_ptr != nullptr && stopFlag_ptr->load(std::memory_order_relaxed) != 0;
}

/** How a stoppable wait ended. */
enum class pf_StopWaitResult
{
    Opened,     // the gate opened: the event the wait is for arrived
    TimedOut,   // the wait's own bound passed
    Stopped     // the stop flag is set first
};

/**
 * Waits on \p gate for at most \p timeout, in slices of pfStopSlice(), reading
 * \p stopFlag_ptr before each slice. An open gate wins over the flag (the
 * answer is already in hand). A null flag is exactly gate.waitFor(timeout).
 */
template <class Rep, class Period>
inline pf_StopWaitResult pfWaitGateOrStop(
    pf_SyncGate& gate,
    const std::chrono::duration<Rep, Period>& timeout,
    const std::atomic<int>* stopFlag_ptr)
{
    if (stopFlag_ptr == nullptr)
    {
        return gate.waitFor(timeout) ? pf_StopWaitResult::Opened : pf_StopWaitResult::TimedOut;
    }
    const pf_RawClock::time_point deadline = pf_RawClock::now()
        + std::chrono::duration_cast<pf_RawClock::duration>(timeout);
    for (;;)
    {
        if (pfStopRequested(stopFlag_ptr))
        {
            return gate.isOpen() ? pf_StopWaitResult::Opened : pf_StopWaitResult::Stopped;
        }
        const pf_RawClock::time_point now = pf_RawClock::now();
        if (now >= deadline)
        {
            return gate.isOpen() ? pf_StopWaitResult::Opened : pf_StopWaitResult::TimedOut;
        }
        const pf_RawClock::duration left = deadline - now;
        const pf_RawClock::duration slice =
            std::chrono::duration_cast<pf_RawClock::duration>(pfStopSlice());
        if (gate.waitFor(left < slice ? left : slice))
        {
            return pf_StopWaitResult::Opened;
        }
    }
}

/**
 * Polls \p ready every pfStopSlice() for at most
 * \p timeout, asking \p stopped before each slice: Opened when ready() holds
 * (checked first, so an answer in hand wins), Stopped when stopped() does,
 * TimedOut when the bound passes. For a wait with no condition variable to
 * wake it -- the heartbeat's wait for a matched reader.
 */
template <class Ready, class Stopped, class Rep, class Period>
inline pf_StopWaitResult pfPollUntilOrStop(
    Ready ready,
    Stopped stopped,
    const std::chrono::duration<Rep, Period>& timeout)
{
    const pf_RawClock::time_point deadline = pf_RawClock::now()
        + std::chrono::duration_cast<pf_RawClock::duration>(timeout);
    for (;;)
    {
        if (ready()) return pf_StopWaitResult::Opened;
        if (stopped()) return pf_StopWaitResult::Stopped;
        const pf_RawClock::time_point now = pf_RawClock::now();
        if (now >= deadline) return pf_StopWaitResult::TimedOut;
        const pf_RawClock::duration left = deadline - now;
        const pf_RawClock::duration slice =
            std::chrono::duration_cast<pf_RawClock::duration>(pfStopSlice());
        std::this_thread::sleep_for(left < slice ? left : slice);
    }
}
