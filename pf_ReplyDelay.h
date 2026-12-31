//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_ReplyDelay.h -- what a COSTLIER ROUND TRIP does
// to a lever's sign, measured on one host, behind one environment variable.
//
// A TEST HOOK, PF_TEST_FAULT_REPLY_DELAY_MS.
//
// WHY IT EXISTS. On ONE
// HOST, where a subproblem round trip costs about 2.2 ms (triptime.py's
// figure, and an independent measurement), a speculation lever is measured at its cheapest; a
// real LAN between two hosts, as measured, adds up to 46 ms PER ROUND. A lever
// that trades arithmetic for round trips -- the pool, the selector, a
// child-side farm -- must therefore be worth more on a wire than it is on
// loopback, and an answer taken on one host ("no lever has a sign on f4") is taken at the
// cheapest round trip this system will ever have. This switch makes the round
// trip cost what a wire costs WITHOUT a wire, so the two placements differ in
// one number instead of in a network, a second machine and a second clock.
//
// THE GATE RULE:
//
//     PF_TEST_FAULT_REPLY_DELAY_MS=<d>, read ONCE per process into a function-local
//     static. Unset, absent, 0, negative or unparsable means NO delay and no
//     record: every code path is exactly today's. The ceiling is 60000 ms, so
//     a typo cannot wedge a constellation for an hour.
//
// WHERE IT IS PAID, AND WHY EXACTLY THERE. Once per RECEIVED PRICING REQUEST,
// at the subproblem-role service that received it, immediately before that
// request's FIRST reply is written:
//
//   * a LEAF, in pf_SubprobService_Solver_Manager::actionPackageSubprobSolutionForRmp();
//   * a MID's UPWARD FACE, in
//     pf_RmpService_Solver_Manager::actionMidPackageSubprobSolutionForRmp().
//
// ONCE PER REQUEST, NOT ONCE PER REPLY, is the whole point of the placement.
// A CHILD-SIDE FARM (PF_TEST_CHILD_FARM) answers one request with K
// replies written back to back, which on a network is K pipelined messages
// behind ONE round trip -- so it pays ONE delay, because
// childFarmExtraReplies() runs after this site and does not pass it again.
// The MASTER-DRIVEN farm (the v1 farm, --columns K with no child farm) asks K
// times and receives K requests -- so it pays K delays, which is the cost the child farm
// sets out to remove. The arithmetic the two arms differ by is then visible as
// a slope against d instead of being argued about.
//
// WHAT IS NOT MODELLED, said out loud. This is ONE added latency on the REPLY
// side of a local transport, not a network: no bandwidth limit, no serialisation
// cost that grows with the message, no queueing, no loss, no reordering, no
// delay on the REQUEST leg, and the master's own publish path is untouched. A
// wire would add all of those. What it does model exactly is the quantity the
// wall model needs: a constant per-round-trip cost on the critical path, so
// wall(d) = wall(0) + T * d identifies T, the number of round trips a given
// arm actually serialises.
//
// THE RECORD, so a run proves it paid rather than being assumed to have.
// Every sleep is COUNTED in this process and the count is printed on a
// `phase=replydelay` record at the 1st, 2nd, 5th, 10th and every 50th sleep,
// on the stream the service already writes diagnostics to. So the streams
// answer "is it seen and is it paid" by counting, the question this hook exists to ask.

#ifndef PF_REPLY_DELAY_H
#define PF_REPLY_DELAY_H

#include "pf_Clock.h"
#include <sstream>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <string>
#include <thread>

/**
* THE GATE: the per-request reply delay in milliseconds, or 0 for none.
* Read once per process into a function-local static, for the reason
* pf_ChildFarm.h reads its own gate once: a getenv on a pricing path is a
* per-round cost and a per-round chance for two rounds of one run to disagree
* about what the run is doing.
*/
inline long pf_ReplyDelayMs()
{
    static const long ms = []() -> long
    {
        const char* const raw = std::getenv("PF_TEST_FAULT_REPLY_DELAY_MS");
        if (raw == nullptr || *raw == '\0') return 0L;
        char* end = nullptr;
        const long value = std::strtol(raw, &end, 10);
        if (end == nullptr || *end != '\0') return 0L;
        if (value <= 0L) return 0L;
        return (value > 60000L) ? 60000L : value;
    }();
    return ms;
}

/**
* Pay the delay for ONE received pricing request, and record that it is paid.
*
* `role` is "leaf" or "mid_face"; `serviceId` is the subproblem service id the
* request is addressed to, so a constellation's streams can be told apart.
* With the gate off this returns having done nothing at all.
*/
inline unsigned long long pf_ReplyDelayPaid(bool bump);

inline void pf_PayReplyDelay(const char* role, unsigned long long serviceId)
{
    const long ms = pf_ReplyDelayMs();
    if (ms <= 0L) return;
    const pf_RawClock::time_point before = pf_RawClock::now();
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
    const long long slept = std::chrono::duration_cast<std::chrono::microseconds>(
        pf_RawClock::now() - before).count();
    const unsigned long long paid = pf_ReplyDelayPaid(true);
    // EVERY sleep, not a sample of them. B1 asks for the sleeps to be COUNTED
    // from the streams, and a sampled record gives a floor rather than a
    // count -- which is the difference between "it is paid" and "it is paid
    // 47102 times". One short line against a 2-to-40-millisecond sleep is
    // under a tenth of a per cent of what the sleep itself costs, so it
    // cannot move the wall model this switch exists to fit.
    {
        std::ostringstream pf_record;
        pf_record.copyfmt(std::cerr);
        pf_record << "phase=replydelay; gate=PF_TEST_FAULT_REPLY_DELAY_MS=" << ms
                  << "; role=" << (role != nullptr ? role : "?")
                  << "; service_id=" << serviceId
                  << "; paid=" << paid
                  << "; slept_us=" << slept << "\n";
        std::cerr << pf_record.str();
    }
}

/**
* How many delays THIS PROCESS has paid -- THE ONE COUNTER, so the records
* above and any closing line cannot disagree. `bump` increments it and returns
* the new value; a reader passes false.
*/
inline unsigned long long pf_ReplyDelayPaid(bool bump)
{
    static unsigned long long total = 0ULL;
    if (bump) ++total;
    return total;
}

#endif // PF_REPLY_DELAY_H
