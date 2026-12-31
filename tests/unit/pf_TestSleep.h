//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_TestSleep.h -- A TEST'S SLEEP, ON THE CLOCK THE PRODUCT MEASURES ON.
//
// The product takes every duration on the raw clock (pf_Clock.h). The
// standard library sleeps on the ADJUSTED clock. A test that sleeps 20 ms with
// std::this_thread::sleep_for and then asks the product how long it has been
// reads, on a host whose adjusted clock runs fast, a little LESS than 20 ms:
// the sleep is 20 ms of a clock that runs ahead. At a rate of 1.0005 that is
// 19 ms after truncation, and a check `>= 20` fails; the hosts this product
// runs on can run 1.3 to 5 per cent fast for hours at a time. It is
// met whenever the adjusted clock runs a few parts in a thousand fast
// during the fast suite (pf_PeerLiveness, "lostForMs grows from the mark").
//
// THE RULE FOR A UNIT TEST: sleep with pf_TestSleepFor(). It returns once the
// RAW clock has advanced by the length asked, so "sleep N, then at least N
// has passed" is true on the clock the product reads. tests/tools/clock_rule.sh
// holds it: no unit test names std::this_thread::sleep_for but
// pf_Clock_Tests.cpp, which measures the two clocks against each other.
//
// (A wait the PRODUCT hands to the library as a length -- a wait_for, a
// sleep_for inside a service -- is still counted on the library's clock;
// pf_Clock.h says so. A test of such a wait must leave it the slack of the
// clock's rate; the checks that do so today leave 6 per cent or more.)

#pragma once

#include "pf_Clock.h"

#include <chrono>
#include <thread>

/** Sleep until the raw clock has advanced by \p length. */
template <class Rep, class Period>
inline void pf_TestSleepFor(const std::chrono::duration<Rep, Period>& length)
{
    const pf_RawClock::time_point until =
        pf_RawClock::now() + std::chrono::duration_cast<pf_RawClock::duration>(length);
    for (;;)
    {
        const pf_RawClock::time_point now = pf_RawClock::now();
        if (now >= until) return;
        std::this_thread::sleep_for(until - now);
    }
}
