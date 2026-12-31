//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_RetryWait.h -- THE WAIT BEFORE A FAILED WRITE IS TRIED AGAIN, while the campaign can still publish: the backoff is
// slept in slices of at most 100 ms, and before each slice -- and before the write is authorized again -- the caller's
// check says whether the campaign is abandoned, the service is stopping or the readiness window is spent, and how long
// remains to the window's boundary. A wait that ends for any of those says why; a backoff never outlives its campaign.

#ifndef PF_RETRY_WAIT_H
#define PF_RETRY_WAIT_H

#include <algorithm>
#include <chrono>

enum class pf_RetryWaitOutcome
{
    Ready,             // the backoff has passed: the write may be tried again
    Abandoned,         // the campaign is abandoned
    Stopped,           // the service is stopping
    WindowExhausted    // the readiness window is spent
};

struct pf_RetryWaitDecision
{
    pf_RetryWaitOutcome outcome = pf_RetryWaitOutcome::Ready;
    long long untilBoundaryMs = 100LL;   // the time left to the window's boundary, where the window is known
};

// `now()` reads the clock, wait(slice) sleeps, check() decides; the decision is read before every slice and once more
// when the backoff has passed
template <class Now, class Wait, class Check>
pf_RetryWaitOutcome pf_WaitForRetryBackoff(std::chrono::milliseconds backoff, Now now, Wait wait, Check check)
{
    const auto started = now();
    for (;;)
    {
        const pf_RetryWaitDecision decision = check();
        if (decision.outcome != pf_RetryWaitOutcome::Ready) return decision.outcome;
        const std::chrono::milliseconds elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now() - started);
        if (elapsed >= backoff) return pf_RetryWaitOutcome::Ready;
        const long long sliceMs = std::min({100LL, static_cast<long long>((backoff - elapsed).count()),
                                            std::max(1LL, decision.untilBoundaryMs)});
        wait(std::chrono::milliseconds(sliceMs));
    }
}

#endif
