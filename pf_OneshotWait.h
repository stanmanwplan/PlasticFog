//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_OneshotWait.h -- THE ONE-SHOT SAMPLE RULE: a sample that is written once
// and answers one reader waits for THAT reader before it is written.
//
// A writer's match count says nothing about which reader matched. Two samples
// are written once and are lost when their own reader is not matched yet:
//
//   * a service's registration ADD (pf_Commands::publish()): under a batch's
//     load the ADD can go out before the Register's own DataReader matches, the
//     first heartbeat rebuilds the row and nothing is ever acknowledged (16
//     services started at once lost registrations; 8 did not);
//   * the distribution service's answer to an update (one VOLATILE status
//     sample to the asking client): lost 1 of 3 at 64 devices, and 3 of 3 in
//     the test built to show it; 3 of 3 arrived under this rule.
//
// THE RULE, with no switch: each of the two waits for ITS OWN named reader.
// The DataReader names itself in USER_DATA ("recipient=<id>", its filter's text:
// the Register in App_Register_Service.cpp, the update client in
// pf_Submit_Flow.cpp); the writer walks its matched subscriptions for that
// name for up to 30 s (the module wait's bound, pf.hosting.module_match_wait_s,
// when that is set). On expiry the sample is written anyway, a second bounded
// wait runs, and it is re-sent once. Every sample's record:
//
//   PF_ONESHOT_WAIT event=oneshot_wait sample= recipient= outcome= waited_ms= ...
//
// (outcome: matched | expired_written | re_sent_matched | re_sent_unmatched).
//---------------------------------------------------------------------------

#ifndef PF_ONESHOT_WAIT_H
#define PF_ONESHOT_WAIT_H

#include "pf_Clock.h"
#include <chrono>
#include <iostream>
#include <sstream>
#include <thread>

#include "pf_Association.h"   // the named walk of a writer's matched subscriptions, and USER_DATA

/** The bound of one wait, in milliseconds. */
inline long pf_OneshotBoundMs()
{
    const long seconds = pf_ModuleMatchWaitSeconds();
    return (seconds > 0L ? seconds : 30L) * 1000L;
}

/** What one wait saw. */
struct pf_OneshotWaited
{
    bool named = false;
    long waitedMs = 0L;
    long handles = -1L;
    long namedCount = 0L;
    long unnamed = 0L;
};

/** Up to \p boundMs until \p target is named among \p writer's matched subscriptions. */
inline pf_OneshotWaited pf_OneshotAwait(DDS::DataWriter_ptr writer, unsigned long long target, long boundMs)
{
    pf_OneshotWaited out;
    const pf_RawClock::time_point start = pf_RawClock::now();
    for (;;)
    {
        const pf_NamedWalk walk = pf_WalkNamed(writer, true);
        out.handles = walk.handles;
        out.namedCount = static_cast<long>(walk.named.size());
        out.unnamed = walk.unnamed;
        out.waitedMs = static_cast<long>(std::chrono::duration_cast<std::chrono::milliseconds>(
            pf_RawClock::now() - start).count());
        if (walk.named.count(target) != 0U) { out.named = true; return out; }
        if (out.waitedMs >= boundMs) return out;
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }
}

/** The record: which sample, its reader, what happened (matched | expired_written | re_sent_matched | re_sent_unmatched). */
inline void pf_OneshotRecord(const char* sample, unsigned long long recipient, const char* outcome,
                                const pf_OneshotWaited& waited)
{
    std::ostringstream line;
    line << "PF_ONESHOT_WAIT event=oneshot_wait sample=" << sample << " recipient=" << recipient
         << " outcome=" << outcome << " waited_ms=" << waited.waitedMs
         << " matched_subscriptions=" << waited.handles << " named=" << waited.namedCount
         << " unnamed=" << waited.unnamed << " bound_ms=" << pf_OneshotBoundMs() << "\n";
    std::cout << line.str();
    std::cout.flush();
}

#endif  // PF_ONESHOT_WAIT_H
