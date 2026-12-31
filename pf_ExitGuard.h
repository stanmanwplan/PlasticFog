//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_ExitGuard.h -- THE EXIT AFTER THE POINT OF NO RETURN.
//
// A process reaches its point of no return when it has flushed its records, written its results and written its
// departure (its instances disposed by its participant's teardown, its departure status acknowledged or its wait for
// that spent). What it does after that -- the vendor's complete shutdown, so that its goodbye reaches its peers, and the
// static destruction that follows -- changes nothing a reader of its exit status relies on, and must not change that
// status either:
//
//   arm(code, role)            from here on the process ends with `code`: a fatal signal (SIGSEGV, SIGABRT, SIGBUS,
//                              SIGILL, SIGFPE) writes one record line through a descriptor opened here and ends the
//                              process with `code` at once;
//   runVendorShutdown(f, ms)   f (the vendor's shutdown) runs under a limit: reached, the record line names it and the
//                              process ends with `code`; returned (or ended by an exception), the line names its
//                              duration and the process goes on to its end.
//
// The record:  PF_EXIT event=vendor_shutdown role=<role> outcome=completed|exception|limit_reached|signal [signal=<n>]
//              ms=<elapsed> limit_ms=<limit> code=<code>
// The handlers stay installed until the process ends, so a signal in the static destruction after the shutdown ends it
// with the same code. The line is written with one write(2), from preformatted parts, as a signal handler must.

#ifndef PF_EXIT_GUARD_H
#define PF_EXIT_GUARD_H

#include "pf_Clock.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <iostream>
#include <mutex>
#include <thread>
#include <unistd.h>

/**
 * How long the vendor's complete shutdown may take before the process ends without it: the longest measured on the
 * widest deployment (k4_wide_root_cpu's 84 services: 301 ms) with a margin of more than ten times, and short enough that
 * a service the drain asked to end -- its departure's wait of at most 2 s, then this -- ends with its own code inside
 * the drain's 10 s grace (docs/design/deployment_supervisor.md, The exit rule).
 */
inline constexpr std::chrono::milliseconds pf_VendorShutdownLimit{5000};

/**
 * How long the process may take from the vendor's shutdown's end to its own end -- its last releases and the static
 * destruction, which take milliseconds on every service; reached, the process ends with the armed code, as at the
 * shutdown's limit. With the departure's 2 s and the shutdown's 5 s it stays inside the drain's 10 s grace.
 */
inline constexpr std::chrono::milliseconds pf_AfterShutdownLimit{1000};

namespace pf_exit_guard_detail
{
struct State
{
    std::atomic<bool> armed{false};
    int code = 0;
    int descriptor = -1;
    char role[48] = {0};
    std::atomic<long long> startedNs{0};   // the shutdown's start on the raw clock, 0 before it
    long long limitMs = 0;
};

inline State& state()
{
    static State instance;
    return instance;
}

// digits of a non-negative number into `out`, returning the count (no allocation, signal-safe)
inline int digits(long long value, char* out)
{
    char reversed[24];
    int n = 0;
    if (value < 0) value = 0;
    do
    {
        reversed[n++] = static_cast<char>('0' + (value % 10));
        value /= 10;
    }
    while (value > 0 && n < 23);
    for (int k = 0; k < n; ++k) out[k] = reversed[n - 1 - k];
    return n;
}

inline int append(char* buffer, int at, const char* text)
{
    while (*text != '\0' && at < 510) buffer[at++] = *text++;
    return at;
}

inline int appendNumber(char* buffer, int at, long long value)
{
    char number[24];
    const int n = digits(value, number);
    for (int k = 0; k < n && at < 510; ++k) buffer[at++] = number[k];
    return at;
}

inline long long nowNs()
{
    return std::chrono::duration_cast<std::chrono::nanoseconds>(pf_RawClock::now().time_since_epoch()).count();
}

// One record line: outcome, the signal where there is one, the elapsed and the limit; written with one write(2).
inline void writeRecord(const char* outcome, int signalNumber)
{
    State& s = state();
    char line[512];
    int at = 0;
    at = append(line, at, "PF_EXIT event=vendor_shutdown role=");
    at = append(line, at, s.role);
    at = append(line, at, " outcome=");
    at = append(line, at, outcome);
    if (signalNumber > 0)
    {
        at = append(line, at, " signal=");
        at = appendNumber(line, at, signalNumber);
    }
    const long long started = s.startedNs.load();
    at = append(line, at, " ms=");
    at = appendNumber(line, at, started > 0 ? (nowNs() - started) / 1000000LL : 0LL);
    at = append(line, at, " limit_ms=");
    at = appendNumber(line, at, s.limitMs);
    at = append(line, at, " code=");
    at = appendNumber(line, at, s.code);
    line[at++] = '\n';
    const int descriptor = s.descriptor >= 0 ? s.descriptor : STDERR_FILENO;
    const ssize_t written = ::write(descriptor, line, static_cast<std::size_t>(at));
    (void)written;
}

// The remainder's limit reached: one line, as writeRecord() writes its own.
inline void writeAfterRecord(long long startedNs, long long limitMs)
{
    State& s = state();
    char line[512];
    int at = 0;
    at = append(line, at, "PF_EXIT event=after_shutdown role=");
    at = append(line, at, s.role);
    at = append(line, at, " outcome=limit_reached ms=");
    at = appendNumber(line, at, (nowNs() - startedNs) / 1000000LL);
    at = append(line, at, " limit_ms=");
    at = appendNumber(line, at, limitMs);
    at = append(line, at, " code=");
    at = appendNumber(line, at, s.code);
    line[at++] = '\n';
    const int descriptor = s.descriptor >= 0 ? s.descriptor : STDERR_FILENO;
    const ssize_t written = ::write(descriptor, line, static_cast<std::size_t>(at));
    (void)written;
}
inline void onFatalSignal(int signalNumber)
{
    writeRecord("signal", signalNumber);
    ::_exit(state().code);
}
} // namespace pf_exit_guard_detail

namespace pf_ExitGuard
{
/** From here on the process ends with \p code whatever ends it; \p role names it on the record. Idempotent: the last
 *  call's code holds. */
inline void arm(int code, const char* role)
{
    pf_exit_guard_detail::State& s = pf_exit_guard_detail::state();
    s.code = code;
    std::strncpy(s.role, role != nullptr ? role : "service", sizeof(s.role) - 1U);
    if (s.descriptor < 0)
    {
        std::cout.flush();
        std::cerr.flush();
        s.descriptor = ::dup(STDOUT_FILENO);
    }
    if (!s.armed.exchange(true))
    {
        struct sigaction action;
        std::memset(&action, 0, sizeof(action));
        action.sa_handler = pf_exit_guard_detail::onFatalSignal;
        sigemptyset(&action.sa_mask);
        action.sa_flags = SA_RESETHAND;
        for (const int signalNumber : {SIGSEGV, SIGABRT, SIGBUS, SIGILL, SIGFPE})
        {
            (void)::sigaction(signalNumber, &action, nullptr);
        }
    }
}

/** The code the armed process ends with. */
inline int code()
{
    return pf_exit_guard_detail::state().code;
}

/**
 * Runs \p shutdown under \p limit (arm() first). Returned within it: one record line names the duration and the call
 * returns. Not returned: the line names the limit and the process ends with the armed code.
 */
inline void runVendorShutdown(const std::function<void()>& shutdown,
                              std::chrono::milliseconds limit = pf_VendorShutdownLimit,
                              std::chrono::milliseconds after = pf_AfterShutdownLimit)
{
    pf_exit_guard_detail::State& s = pf_exit_guard_detail::state();
    s.limitMs = limit.count();
    s.startedNs.store(pf_exit_guard_detail::nowNs());
    std::mutex mutex;
    std::condition_variable done;
    bool finished = false;
    std::thread watchdog([&]()
    {
        std::unique_lock<std::mutex> lock(mutex);
        // the raw clock's deadline, waited for in slices (the library's waits run on the adjusted clock)
        const long long deadline = s.startedNs.load() + limit.count() * 1000000LL;
        while (!finished && pf_exit_guard_detail::nowNs() < deadline)
        {
            done.wait_for(lock, std::chrono::milliseconds(50));
        }
        if (!finished)
        {
            pf_exit_guard_detail::writeRecord("limit_reached", 0);
            ::_exit(s.code);
        }
    });
    bool threw = false;
    try
    {
        shutdown();
    }
    catch (...)
    {
        threw = true;
    }
    {
        std::lock_guard<std::mutex> lock(mutex);
        finished = true;
    }
    done.notify_all();
    watchdog.join();
    pf_exit_guard_detail::writeRecord(threw ? "exception" : "completed", 0);
    // WHAT FOLLOWS IS BOUNDED TOO. The process's last releases and its static destruction end inside `after`, or the
    // process ends there with the armed code. The thread reads only the guard's own state (never destroyed), sleeps on
    // the raw clock and ends the process with one write(2), so it is safe beside the destruction; the process's own
    // end ends it.
    if (after.count() > 0)
    {
        const long long afterStartedNs = pf_exit_guard_detail::nowNs();
        const long long afterLimitMs = after.count();
        std::thread([afterStartedNs, afterLimitMs]()
        {
            const long long deadline = afterStartedNs + afterLimitMs * 1000000LL;
            while (pf_exit_guard_detail::nowNs() < deadline)
            {
                struct timespec slice;
                slice.tv_sec = 0;
                slice.tv_nsec = 20000000L;
                ::nanosleep(&slice, nullptr);
            }
            pf_exit_guard_detail::writeAfterRecord(afterStartedNs, afterLimitMs);
            ::_exit(pf_exit_guard_detail::state().code);
        }).detach();
    }
}
} // namespace pf_ExitGuard

#endif
