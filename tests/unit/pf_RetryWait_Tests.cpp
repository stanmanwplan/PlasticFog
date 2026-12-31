//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_RetryWait_Tests.cpp -- a failed write's retry waits only while its campaign can still publish: on a clock the test
// moves, the wait ends ready one millisecond before the window's boundary and exhausted at it or after it, ends stopped
// at the first check after a stop and abandoned at the first check after an abandon, never sleeps more than 100 ms at a
// time, and a zero backoff tries again at once unless the window is spent; a write follows only a ready wait.

#include "pf_RetryWait.h"
#include "pf_Clock.h"

#include <cstdlib>
#include <iostream>

struct pf_RetryCase
{
    long long pf_nowMs = 0;
    long long pf_deadlineMs = -1;
    long long pf_stopMs = -1;
    long long pf_abandonMs = -1;
    long long pf_longestSleepMs = 0;
    unsigned int pf_sleeps = 0;
    unsigned int pf_writes = 0;

    pf_RetryWaitOutcome pf_run(long long pf_backoffMs)
    {
        const auto pf_outcome = pf_WaitForRetryBackoff(
            std::chrono::milliseconds(pf_backoffMs),
            [this]() { return pf_RawClock::time_point(std::chrono::milliseconds(pf_nowMs)); },
            [this](std::chrono::milliseconds pf_slice) {
                pf_nowMs += pf_slice.count();
                pf_longestSleepMs = std::max(pf_longestSleepMs, static_cast<long long>(pf_slice.count()));
                ++pf_sleeps;
            },
            [this]() {
                pf_RetryWaitDecision pf_decision;
                if (pf_abandonMs >= 0 && pf_nowMs >= pf_abandonMs)
                    pf_decision.outcome = pf_RetryWaitOutcome::Abandoned;
                else if (pf_stopMs >= 0 && pf_nowMs >= pf_stopMs)
                    pf_decision.outcome = pf_RetryWaitOutcome::Stopped;
                else if (pf_deadlineMs >= 0 && pf_nowMs >= pf_deadlineMs)
                    pf_decision.outcome = pf_RetryWaitOutcome::WindowExhausted;
                else if (pf_deadlineMs >= 0)
                    pf_decision.untilBoundaryMs = pf_deadlineMs - pf_nowMs;
                return pf_decision;
            });
        if (pf_outcome == pf_RetryWaitOutcome::Ready) ++pf_writes;
        return pf_outcome;
    }
};

void pf_require(bool pf_ok, const char* pf_name)
{
    if (pf_ok) return;
    std::cerr << "FAIL " << pf_name << '\n';
    std::exit(1);
}

int main()
{
    pf_RetryCase pf_before;
    pf_before.pf_deadlineMs = 501;
    pf_require(pf_before.pf_run(500) == pf_RetryWaitOutcome::Ready,
               "deadline_minus_1 outcome=ready");
    pf_require(pf_before.pf_nowMs == 500 && pf_before.pf_writes == 1,
               "deadline_minus_1 elapsed_ms=500 writes=1");

    pf_RetryCase pf_equal;
    pf_equal.pf_deadlineMs = 500;
    pf_require(pf_equal.pf_run(500) == pf_RetryWaitOutcome::WindowExhausted,
               "deadline_equal outcome=window_exhausted");
    pf_require(pf_equal.pf_nowMs == 500 && pf_equal.pf_writes == 0,
               "deadline_equal elapsed_ms=500 writes=0");

    pf_RetryCase pf_after;
    pf_after.pf_deadlineMs = 499;
    pf_require(pf_after.pf_run(5000) == pf_RetryWaitOutcome::WindowExhausted,
               "deadline_plus_1 outcome=window_exhausted");
    pf_require(pf_after.pf_nowMs == 499 && pf_after.pf_writes == 0,
               "deadline_plus_1 elapsed_ms=499 writes=0");

    pf_RetryCase pf_stopped;
    pf_stopped.pf_stopMs = 201;
    pf_require(pf_stopped.pf_run(5000) == pf_RetryWaitOutcome::Stopped,
               "stop outcome=stopped");
    pf_require(pf_stopped.pf_nowMs == 300 && pf_stopped.pf_writes == 0,
               "stop elapsed_ms=300 writes=0");

    pf_RetryCase pf_abandoned;
    pf_abandoned.pf_abandonMs = 200;
    pf_require(pf_abandoned.pf_run(60000)
                   == pf_RetryWaitOutcome::Abandoned,
               "abandon outcome=abandoned");
    pf_require(pf_abandoned.pf_nowMs == 200 && pf_abandoned.pf_writes == 0,
               "abandon elapsed_ms=200 writes=0");

    pf_RetryCase pf_zero;
    pf_zero.pf_deadlineMs = 0;
    pf_require(pf_zero.pf_run(0) == pf_RetryWaitOutcome::WindowExhausted,
               "zero_backoff outcome=window_exhausted");
    pf_require(pf_zero.pf_sleeps == 0 && pf_zero.pf_writes == 0,
               "zero_backoff sleeps=0 writes=0");

    pf_RetryCase pf_healthy;
    pf_require(pf_healthy.pf_run(0) == pf_RetryWaitOutcome::Ready,
               "healthy_zero outcome=ready");
    pf_require(pf_healthy.pf_sleeps == 0 && pf_healthy.pf_writes == 1,
               "healthy_zero sleeps=0 writes=1");
    pf_require(pf_after.pf_longestSleepMs <= 100 && pf_abandoned.pf_sleeps == 2,
               "bounded_poll longest_ms<=100 abandon_sleeps=2");
    std::cout << "OK cases=7 deadline_writes=0 stop_writes=0 abandon_writes=0\n";
}
