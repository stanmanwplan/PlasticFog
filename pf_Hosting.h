//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_Hosting.h -- WHAT A PROCESS COSTS THE HOST IT RUNS ON, recorded by the
// process itself: its peak memory, the rate of its host's clock, and what its
// discovery announces.
//
// WHY. A constellation is placed on hosts by what its services will need, and
// a service's size is not a property of its role: the same 64-device leaf is
// 174 MB resident among the 81 services of a 4,096-device tree and 219 MB
// among the 161 of an 8,192-device one, so per-role figures from the smaller
// tree left the larger one short on both hosts. The only figures a placement
// can rest on are the ones taken in the tree being placed. So every
// process writes them, with no switch:
//
//   PF_HOSTING event=exit role=<role> service=<id> pid=<pid>
//       memory_peak_mb=<peak resident, MB> memory_peak_pss_mb=<peak PSS, MB>
//       clock_rate=<MONOTONIC / MONOTONIC_RAW over the process's life>
//       discovery_bytes_per_s=<its announcements, bytes per second>
//
// on its own stream, ONCE: when a service leaves its loop to shut down (its
// mains call exitRecord() where they say "Shutting down on signal"), else
// when the process exits. At the shutdown and not only at the exit, because a
// process's teardown does not always reach its at-exit handlers: in the runs
// this is measured on, one master in seventeen can end after its
// shutdown message with no record. A master also puts the same four figures --
// as they stand at that moment -- on every results envelope it publishes
// (pf_ResultsEnvelope: memory_peak_mb, memory_peak_pss_mb, clock_rate,
// discovery_bytes_per_s under `hosting`). No placement rule is built on them
// here: they are the planner's input.
//
// THE FIGURES.
//   memory_peak_mb       VmHWM of /proc/self/status: the kernel's own peak of
//                        the resident set.
//   memory_peak_pss_mb   the largest Pss of /proc/self/smaps_rollup this
//                        process has read: once every ten seconds, and once
//                        more at each record. PSS divides a shared page among
//                        the processes that share it, so a host's processes
//                        sum to what the host really holds; a peak between
//                        two readings is not seen.
//   clock_rate           (CLOCK_MONOTONIC at the reading - at start) / (CLOCK_MONOTONIC_RAW
//                        at the reading - at start). 1.000000 on a host whose adjusted
//                        clock runs true; two hosts of the measurements ran
//                        1.3 to 5 per cent off for hours. Every duration this
//                        tree writes is taken on the raw clock (pf_Clock.h),
//                        so this figure is how a reader sees the host's
//                        state, not a correction to apply.
//   discovery_bytes_per_s  what this participant's announcements add to the
//                        network: the addresses its configuration file names
//                        as SPDP peers (one under multicast) times one
//                        announcement of about 320 bytes per resend period
//                        (pf_TransportRtps.h); 0 under repository discovery.
//                        Computed from the file the process is started with,
//                        not counted on the wire.
//
// DDS-free: the standard library and POSIX.

#pragma once

#include "pf_TransportRtps.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>

#include <time.h>
#include <unistd.h>

/** The four figures, as they stand when they are read. */
struct pf_HostingFigures
{
    double memoryPeakMb = 0.0;
    double memoryPeakPssMb = 0.0;
    double clockRate = 1.0;
    double discoveryBytesPerS = 0.0;
};

namespace pf_Hosting
{

/** A `<name>: <n> kB` line of a /proc file, in kB; -1 when it is not there. */
inline long procKb(const char* path, const char* name)
{
    std::ifstream file(path);
    std::string line;
    const std::size_t length = std::strlen(name);
    while (std::getline(file, line))
    {
        if (line.compare(0U, length, name) != 0) continue;
        return std::atol(line.c_str() + length);
    }
    return -1L;
}

inline double clockSeconds(clockid_t which)
{
    struct timespec now;
    ::clock_gettime(which, &now);
    return static_cast<double>(now.tv_sec) + 1.0e-9 * static_cast<double>(now.tv_nsec);
}

/** The process's state: allocated once and never freed (its sampler outlives main). */
struct State
{
    std::atomic<bool> started{false};
    std::atomic<bool> written{false};
    std::atomic<long> peakPssKb{0};
    std::atomic<unsigned long long> serviceId{0ULL};
    double monotonicAtStart = 0.0;
    double rawAtStart = 0.0;
    double discoveryBytesPerS = 0.0;
    std::string role = "-";
};

inline State& state()
{
    static State* const s = new State();
    return *s;
}

inline void notePss()
{
    const long now = procKb("/proc/self/smaps_rollup", "Pss:");
    State& s = state();
    long seen = s.peakPssKb.load();
    while (now > seen && !s.peakPssKb.compare_exchange_weak(seen, now)) {}
}

/** The figures at this reading. */
inline pf_HostingFigures figures()
{
    notePss();
    const State& s = state();
    pf_HostingFigures f;
    const long hwm = procKb("/proc/self/status", "VmHWM:");
    f.memoryPeakMb = hwm > 0L ? static_cast<double>(hwm) / 1024.0 : 0.0;
    f.memoryPeakPssMb = static_cast<double>(s.peakPssKb.load()) / 1024.0;
    const double raw = clockSeconds(CLOCK_MONOTONIC_RAW) - s.rawAtStart;
    const double monotonic = clockSeconds(CLOCK_MONOTONIC) - s.monotonicAtStart;
    f.clockRate = (s.started.load() && raw >= 1.0) ? monotonic / raw : 1.0;
    f.discoveryBytesPerS = s.discoveryBytesPerS;
    return f;
}

/** `memory_peak_mb=... memory_peak_pss_mb=... clock_rate=... discovery_bytes_per_s=...`. */
inline std::string recordText(const pf_HostingFigures& f)
{
    char text[200];
    std::snprintf(text, sizeof(text), "memory_peak_mb=%.1f memory_peak_pss_mb=%.1f clock_rate=%.7f discovery_bytes_per_s=%.0f",
                  f.memoryPeakMb, f.memoryPeakPssMb, f.clockRate, f.discoveryBytesPerS);
    return text;
}

/**
 * The exit record, ONCE per process: a service's main calls this when it
 * leaves its loop to shut down; the handler start() registers calls it at
 * exit for a process that did not.
 */
inline void exitRecord()
{
    State& s = state();
    if (!s.started.load() || s.written.exchange(true)) return;
    const std::string line = "PF_HOSTING event=exit role=" + s.role + " service=" + std::to_string(s.serviceId.load()) +
                             " pid=" + std::to_string(static_cast<long>(::getpid())) + " " + recordText(figures()) + "\n";
    std::fwrite(line.data(), 1U, line.size(), stdout);
    std::fflush(stdout);
}

/** The service's own id, once it has read it (the exit record names it). */
inline void setService(unsigned long long id) { state().serviceId.store(id); }

/**
 * Call once, near the top of main: the clocks' start, the discovery file's
 * announcement rate (the file `-DCPSConfigFile` names on this process's own
 * command line, /proc/self/cmdline, read at once), the ten-second PSS reading,
 * and the exit record's handler.
 */
inline void start(const char* role)
{
    State& s = state();
    if (s.started.exchange(true)) return;
    s.role = role;
    s.monotonicAtStart = clockSeconds(CLOCK_MONOTONIC);
    s.rawAtStart = clockSeconds(CLOCK_MONOTONIC_RAW);
    {
        std::ifstream cmdline("/proc/self/cmdline", std::ios::in | std::ios::binary);
        std::ostringstream all;
        all << cmdline.rdbuf();
        const std::string arguments = all.str();
        std::string previous;
        std::string::size_type at = 0U;
        while (at < arguments.size())
        {
            const std::string argument(arguments.c_str() + at);
            if (previous == "-DCPSConfigFile")
            {
                std::ifstream file(argument);
                std::ostringstream text;
                text << file.rdbuf();
                s.discoveryBytesPerS = pf_TransportRtps::discoveryBytesPerSecond(text.str());
            }
            previous = argument;
            at += argument.size() + 1U;
        }
    }
    notePss();
    std::thread([]()
    {
        for (;;)
        {
            std::this_thread::sleep_for(std::chrono::seconds(10));
            notePss();
        }
    }).detach();
    std::atexit(exitRecord);
}

} // namespace pf_Hosting
