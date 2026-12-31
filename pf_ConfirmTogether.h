//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_ConfirmTogether.h -- THE CONFIRMATIONS A NODE ASKS OF ITS LEAF CHILDREN TOGETHER.
//
// A node sends every leaf child's confirmation request before it awaits any reply (pf_OracleConfirm.h), and one thread
// collects the replies. Each request keeps the wait a request sent alone has: its child's own limit under the
// campaign's window, counted from the moment its own wait begins. The reply table holds that deadline with the
// request's slot (pf_ReplyTable::setDeadline()): a reply that reaches the slot after it is refused there, as after a
// wait that ran its timeout out, whatever the collecting thread is doing at that moment. The collection marks each
// reply in as it comes and retires each request whose own wait has run out; a request never waits for a sibling's
// limit, and none is read after its own.

#pragma once

#include "pf_Clock.h"
#include "pf_ReplyTable.h"

#include <chrono>
#include <cstddef>
#include <vector>

/** One confirmation request sent with others before any reply is awaited. */
struct pf_ConfirmSent
{
    int block = -1;
    bool asked = false;                 // the block's child is a leaf: its request is one of those sent together
    bool sent = false;                  // and it went
    unsigned long long child = 0ULL;
    pf_RawClock::time_point at;         // when its request went
    long boundSeconds = 0L;             // its own wait: its child's limit under the campaign's window
    pf_RawClock::time_point deadline;   // where that wait ends
    bool arrived = false;               // its reply is in, or its request is retired (its wait ran out, its child is lost)
    double ms = 0.0;                    // the request's wall to that moment, never longer than its own wait
};

/** Begins the wait of a request that went: `bound` from `from`, held by the reply table with the request's slot. */
template <class Rep, class Period>
inline void pf_ConfirmTogetherBegin(pf_ReplyTable& table, pf_ConfirmSent& sent,
                                    const std::chrono::duration<Rep, Period>& bound, const pf_RawClock::time_point& from)
{
    sent.deadline = from + std::chrono::duration_cast<pf_RawClock::duration>(bound);
    table.setDeadline(sent.block, sent.deadline);
}

/** One turn of the collection, at `now`: every request whose slot is no longer armed is marked in -- its reply is
 *  there, or its own wait has run out and the table retires it here -- and so is one whose child `lost(child)` names
 *  (the peer-liveness set's word: its reply is not coming). The others stay as they are. */
template <class LostTest>
inline void pf_ConfirmTogetherSettle(pf_ReplyTable& table, std::vector<pf_ConfirmSent>& together,
                                     const pf_RawClock::time_point& now, LostTest lost)
{
    for (std::size_t i = 0U; i < together.size(); i++)
    {
        pf_ConfirmSent& s = together[i];
        if (!s.sent || s.arrived) continue;
        if (!lost(s.child) && table.statusAt(s.block, now) == pf_ReplySlotStatus::Armed) continue;
        s.arrived = true;
        const pf_RawClock::time_point seen = (now < s.deadline) ? now : s.deadline;
        s.ms = std::chrono::duration<double, std::milli>(seen - s.at).count();
    }
}
