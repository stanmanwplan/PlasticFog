//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_Clock.h -- THE CLOCK EVERY DURATION IS TAKEN ON: CLOCK_MONOTONIC_RAW.
//
// WHY. std::chrono::steady_clock is CLOCK_MONOTONIC: it never goes back, but
// its RATE is adjusted -- the kernel slews it toward the time the host is
// being disciplined to. On the two hosts of the measurements (a WSL2 guest
// and a small Linux machine beside it) the adjusted clock ran 1.3 to 5 per
// cent off the hardware's for hours at a time, in either direction and by a
// different amount on each host, and within one short run by one or two per
// cent either way. A duration read off it is that far off: a 550 s lane can read
// 20 s long or short, and the two hosts' figures for one run disagree.
// CLOCK_MONOTONIC_RAW is the same counter with no adjustment applied.
//
// THE RULE. Every interval the services and the application measure -- every
// *_ms and *_us they write, every deadline they wait to, every stamp one
// record is later subtracted from another by -- is taken on pf_RawClock. No
// source of the product names std::chrono::steady_clock (ctest pf_Clock_Rule,
// tests/tools/clock_rule.sh, holds that). A WALL-CLOCK STAMP STAYS A
// WALL-CLOCK STAMP: a record's timestamp, a start_utc, a file's name are
// std::chrono::system_clock and are not durations.
//
// WHAT A READER SEES OF THE HOST. Each process writes one clock_rate
// (pf_Hosting.h: CLOCK_MONOTONIC over CLOCK_MONOTONIC_RAW across its own
// life) in its exit record, and a master puts it on every results envelope:
// 1.0000000 on a host whose adjusted clock runs true. It is the host's state,
// not a correction to apply -- the durations beside it are already raw.
//
// WHAT IT DOES NOT REACH. A wait handed to a library as a LENGTH (sleep_for,
// wait_for, a DDS wait, an engine's own time limit) is counted on that
// library's clock; what this tree WRITES about it afterwards is measured
// here. A wait_until on a pf_RawClock deadline ends when THIS clock reaches
// the deadline (the standard library re-reads the caller's clock before it
// reports a timeout).
//
// The standard library's own Clock requirements are met (rep, period,
// duration, time_point, is_steady, `now()`), so pf_RawClock stands wherever
// std::chrono::steady_clock stood. DDS-free: <chrono> and POSIX.

#pragma once

#include <chrono>

#include <time.h>

/** CLOCK_MONOTONIC_RAW as a C++ clock. Nanoseconds, like std::chrono::steady_clock here. */
struct pf_RawClock
{
    typedef std::chrono::nanoseconds duration;
    typedef duration::rep rep;
    typedef duration::period period;
    typedef std::chrono::time_point<pf_RawClock, duration> time_point;

    /** It never goes back and its rate is the hardware's. */
    static constexpr bool is_steady = true;

    static time_point now() noexcept
    {
        struct timespec ts;
        ::clock_gettime(CLOCK_MONOTONIC_RAW, &ts);
        return time_point(std::chrono::seconds(ts.tv_sec) + std::chrono::nanoseconds(ts.tv_nsec));
    }
};
