//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_Clock_Tests -- the clock every duration is taken on (pf_Clock.h).
//
// THE CONTRACTS UNDER TEST.
//
// pf_RawClock IS CLOCK_MONOTONIC_RAW: a reading of it lies between two direct
// readings of that clock, and it never goes back. It is its own clock type --
// a time point of it cannot be mixed with std::chrono::steady_clock's -- with
// the standard library's Clock members, so it stands where steady_clock
// stood. A wait_until on a pf_RawClock deadline does not report a timeout
// before THIS clock has reached the deadline, whatever the adjusted clock's
// rate is. The last case MEASURES the host: the adjusted clock's rate against
// the raw one across a fifth of a second (printed; a host whose two clocks
// are more than ten per cent apart fails it, and that is a fact about the
// host).
//
// (std::chrono::steady_clock is named in this file and in pf_Clock.h only;
// tests/tools/clock_rule.sh holds every other source to pf_RawClock.)

#include "pf_Clock.h"

#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>
#include <type_traits>

#include <time.h>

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
}

long long rawNanoseconds()
{
    struct timespec ts;
    ::clock_gettime(CLOCK_MONOTONIC_RAW, &ts);
    return static_cast<long long>(ts.tv_sec) * 1000000000LL + static_cast<long long>(ts.tv_nsec);
}

void testItIsTheRawClock()
{
    const long long before = rawNanoseconds();
    const long long read = std::chrono::duration_cast<std::chrono::nanoseconds>(
        pf_RawClock::now().time_since_epoch()).count();
    const long long after = rawNanoseconds();
    check(before <= read && read <= after, "a reading of pf_RawClock lies between two direct readings of CLOCK_MONOTONIC_RAW");

    pf_RawClock::time_point last = pf_RawClock::now();
    bool wentBack = false;
    for (int i = 0; i < 100000; ++i)
    {
        const pf_RawClock::time_point now = pf_RawClock::now();
        if (now < last) wentBack = true;
        last = now;
    }
    check(!wentBack, "100,000 successive readings never go back");
}

void testItIsAClockOfItsOwn()
{
    check(pf_RawClock::is_steady, "is_steady");
    check((std::is_same<pf_RawClock::duration, std::chrono::nanoseconds>::value), "its duration is nanoseconds");
    check((std::is_same<pf_RawClock::time_point, std::chrono::time_point<pf_RawClock, pf_RawClock::duration>>::value),
          "its time point is its own");
    check(!(std::is_same<pf_RawClock::time_point, std::chrono::steady_clock::time_point>::value),
          "a time point of it is not std::chrono::steady_clock's: the two cannot be mixed by accident");
    const pf_RawClock::time_point start = pf_RawClock::now();
    const pf_RawClock::time_point deadline = start + std::chrono::milliseconds(250);
    check(std::chrono::duration_cast<std::chrono::milliseconds>(deadline - start).count() == 250,
          "deadline arithmetic is the standard library's");
}

void testAWaitUntilEndsOnThisClock()
{
    std::mutex mutex;
    std::condition_variable never;
    std::unique_lock<std::mutex> lock(mutex);
    const pf_RawClock::time_point deadline = pf_RawClock::now() + std::chrono::milliseconds(60);
    int reports = 0;
    bool early = false;
    // The readiness table's own loop: wait to the deadline, nothing ever notifies.
    for (;;)
    {
        if (never.wait_until(lock, deadline) == std::cv_status::timeout)
        {
            ++reports;
            if (pf_RawClock::now() < deadline) early = true;
            break;
        }
    }
    check(reports == 1 && !early, "wait_until on a pf_RawClock deadline reports its timeout only once this clock has reached it");
    const long long waitedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
        pf_RawClock::now() - (deadline - std::chrono::milliseconds(60))).count();
    check(waitedMs >= 60 && waitedMs < 5000, "... and the wait, measured on this clock, is no shorter than it was asked to be (" +
                                                 std::to_string(waitedMs) + " ms for 60)");
}

void testTheHostsTwoClocks()
{
    const std::chrono::steady_clock::time_point adjustedStart = std::chrono::steady_clock::now();
    const pf_RawClock::time_point rawStart = pf_RawClock::now();
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    const double adjusted = std::chrono::duration<double>(std::chrono::steady_clock::now() - adjustedStart).count();
    const double raw = std::chrono::duration<double>(pf_RawClock::now() - rawStart).count();
    const double rate = raw > 0.0 ? adjusted / raw : 0.0;
    char text[160];
    std::snprintf(text, sizeof(text), "this host over %.3f s of the raw clock: clock_rate=%.7f (CLOCK_MONOTONIC / CLOCK_MONOTONIC_RAW)", raw, rate);
    std::cout << text << "\n";
    check(raw >= 0.19, "a sleep of 200 ms is at least 190 ms on the raw clock");
    check(rate > 0.90 && rate < 1.10, "the host's adjusted clock is within ten per cent of its raw clock");
}

} // namespace

int main()
{
    testItIsTheRawClock();
    testItIsAClockOfItsOwn();
    testAWaitUntilEndsOnThisClock();
    testTheHostsTwoClocks();
    std::cout << g_Checks << " checks, " << g_Failures << " failed\n";
    return g_Failures == 0 ? 0 : 1;
}
