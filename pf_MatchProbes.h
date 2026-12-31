//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_MatchProbes.h -- THE MATCH, TRACED,
// FAILED FAST AND (if it can be) REPAIRED. Test hooks and two keys, each
// read once per process and stated exactly once, here.
//
// THE TEST HOOKS DIAGNOSE; THE KEYS (the gate, the pair repair) ACT.
//
// THE FAILURE. The deep failure these hooks look at, the one a deep tree can
// meet: a mid's REDUCED_COSTS request to ONE leaf, written
// with RETCODE_OK by a writer matched by 41 to 43 of the 44 subproblem
// readers, and NEVER RECEIVED -- the leaf appears in exactly one wire line in
// the whole run (its parent's send) and writes none. The parent then waits
// inside its cumulative reply window and writes nothing at all while it waits,
// so all 45 streams go silent with every service alive. The SAME defect one
// channel up is the application's exit 6: pf_Submit_Flow's pre-publish probe
// never reaching Matched on 12 of 13 masters.
//
// AND WHY RE-ASKING DOES NOT HELP. PF_TEST_REPLY_WAIT_SLICES re-asks
// the starved block in 5 s slices; the writer reports matched=40 of 44 at
// re-ask 1 and matched=40 at re-ask 6 thirty seconds later. The match does not
// complete late. It does not complete at all. Re-asking a child nothing can
// reach is six more writes into a void -- and the slices cost a HEALTHY run 50063
// mid rounds against the 34328 every clean run does, because a 5 s slice is
// far shorter than a mid's inner campaign.
//
// WHAT COULD NOT BE SAID, AND WHY. "matched=41 of 44" is a COUNT. It does not
// say WHICH subscription is missing, so it cannot say which child is
// unreachable, so it cannot be acted on. The missing fact is on the wire
// already: each leaf's REDUCED_COSTS reader sits on a ContentFilteredTopic
// whose expression is literally "subprobServiceId=" + to_string(its own
// service id) (App_Subprob_Service.cpp). A writer can walk
// get_matched_subscriptions() and read each matched subscription's
// content_filter_property.filter_expression -- so the set of children a master
// can actually reach is READABLE, by name, at the instant before it publishes.
// That turns "41 of 44" into "children 9818, 9888 are unreachable", which is
// the difference between a symptom and a fault.
//
//   PF_TEST_MATCH_TRACE=1 -- THE TRACE. Once per campaign, on the thread
//       that is about to publish, every master walks its REDUCED_COSTS
//       writer's matched subscriptions, records each one's filter expression,
//       topic name and participant key, and names the children of this
//       campaign that NO matched subscription names. The application records
//       the participant keys it matched on each of its channels, so the two
//       ends can be joined offline. Records only; nothing changes.
//
//   PF_TEST_MATCH_PROBE=<seconds> -- DOES IT EVER COMPLETE?
//       When the trace finds a child unmatched, poll the matched set for this
//       many seconds more, recording the count and the named set every second,
//       so "it never completes" is a measurement over 300 s rather than over
//       the 30 s the sliced re-ask covers.
//
//   PF_TEST_MATCH_RECREATE=1 -- CAN IT BE REPAIRED?
//       After the probe, DELETE the master's REDUCED_COSTS writer and CREATE
//       it again -- same publisher, same topic, same QoS, read back off the
//       writer itself so the recreated one cannot differ -- and poll again.
//       A new writer re-runs discovery against every reader in the domain, so
//       if the defect is a writer-side discovery state that never completes,
//       this is the cheapest thing that could possibly repair it. Diagnostic,
//       and reported as whatever it does.
//
//   pf.hosting.match_gate_s -- FAIL FAST. Before a master's first publish of
//       a campaign, wait up to 30 s for a matched subscription naming EVERY
//       child it is about to price. A child still unnamed at that bound is
//       not published to: it becomes a NAMED failure through the existing
//       missing-subproblem policy (pf_NoSolutionCause::ChildrenNotReady, whose
//       built-in default is Abort), with the detail
//       `transport.child_unmatched; child=<id>`. The run therefore ends in
//       seconds, NAMED, instead of going silent for its whole reply window.
//
//   PF_TEST_MATCH_REPAIR=1 -- the repair, as a remedy rather than a probe. Implies
//       the gate. If the 30 s wait expires with children still unmatched, the
//       writer is recreated once and the wait is given one more bound before
//       the gate fails the run. Worth switching on only where the recreate
//       is seen to complete the match; the measurement decides, not this
//       comment.
//
// WHY THE GATE IS A MATCH CONDITION AND NOT A SILENCE CONDITION. A silence
// condition cannot distinguish a mid that is working from a mid that is
// starved -- which is exactly what costs the sliced re-ask a healthy run. A
// match condition is evaluated ONCE, BEFORE the first publish of a campaign,
// against a fact the middleware already knows, and it is attributable per
// child. A mid in the middle of a 34000-round inner campaign is never asked
// the question again.
//
// WHY 30 SECONDS. The readiness barrier this gate sits beside already waits
// for state.module_adopted from every child, so by the time the gate runs the
// children are up and the DDS discovery that remains is local to this host.
// The measured numbers bound the useful wait from both sides: a healthy run's
// first write reports matched=43 of 44, so the race is on the stream EVERY
// run and resolves in well under a second; and the broken one stood at 40 of
// 44 for the 30 s the sliced re-ask watches it. So 30 s is long enough to be sure
// the answer is not "late" and short enough that a named failure is cheap
// against a 840 s reply window.
//
// THE COST WHEN OFF. One getenv-backed static comparison per switch, per
// process. No walk, no poll, no record. With the gate ON and every child
// matched (the ordinary case) it is ONE walk of the matched-subscription
// sequence per campaign -- 44 handles at depth 4 -- and one record.

#ifndef PF_MATCH_PROBES_H
#define PF_MATCH_PROBES_H

#include "pf_Config.h"   // the match gate and the pair repair are keys of pf.hosting.*
#include <cstdlib>
#include <cstdio>
#include <set>
#include <sstream>
#include <string>
#include <vector>

/**
* THE TRACE'S GATE: true iff PF_TEST_MATCH_TRACE is exactly "1".
* Read once per process, for pf_DualTrace.h's reason.
*/
inline bool pf_MatchAuditEnabled()
{
    static const bool enabled = []() -> bool
    {
        const char* const raw = std::getenv("PF_TEST_MATCH_TRACE");
        return (raw != nullptr) && (std::string(raw) == "1");
    }();
    return enabled;
}

/**
* THE FAIL-FAST GATE: true iff pf.hosting.match_gate_s is exactly "1", or the
* repair is on (the repair is the gate plus one recreate, so it cannot be
* asked for without it).
*/
inline bool pf_MatchRepairEnabled()
{
    static const bool enabled = []() -> bool
    {
        const char* const raw = std::getenv("PF_TEST_MATCH_REPAIR");
        return (raw != nullptr) && (std::string(raw) == "1");
    }();
    return enabled;
}

/** A2's extra poll, in seconds; 0 (the default) means the probe is off. */
inline long pf_MatchProbeSeconds()
{
    static const long seconds = []() -> long
    {
        const char* const raw = std::getenv("PF_TEST_MATCH_PROBE");
        if (raw == nullptr || *raw == '\0') return 0L;
        const long parsed = std::strtol(raw, nullptr, 10);
        return (parsed > 0L && parsed <= 1800L) ? parsed : 0L;
    }();
    return seconds;
}

/** A2's writer recreate, as a PROBE: true iff PF_TEST_MATCH_RECREATE is "1". */
inline bool pf_MatchRecreateEnabled()
{
    static const bool enabled = []() -> bool
    {
        const char* const raw = std::getenv("PF_TEST_MATCH_RECREATE");
        return (raw != nullptr) && (std::string(raw) == "1");
    }();
    return enabled;
}

/**
* A2(iii): THE LEAF'S OWN READER, RECREATED. PF_TEST_LEAF_REFRESH=<seconds>: a
* leaf that has adopted its module and has received NO reduced-cost request for
* this many seconds deletes its REDUCED_COSTS reader and creates it again from
* the same filtered topic, subscriber and QoS, recording its matched
* PUBLICATION count either side. 0 (the default) means the hook is off.
*
* WHY THIS HOOK, AND WHY IT IS WORTH ITS SIXTY LINES.
* Every PERMANENT unmatched pair a match trace reproduces is
* a mid-to-LEAF edge -- eleven master-to-mid misses all cleared inside one
* second, and three of three probed leaf misses never cleared at all -- and
* recreating the MASTER'S WRITER re-runs discovery from
* nothing and reproduces the identical shortfall against the identical reader.
* The DataReader's side is the only side left, and the leaf already holds the
* participant, the filtered topic, the subscriber, the courier and the QoS its
* DataReader is made from, so the recreate is a method on the DataReader and a timer
* in the leaf's own event loop.
*
* THE BOUND IS 3 RECREATES. A reader that three fresh creations have not
* matched is not going to be matched by a fourth, and the point of the
* hook is to learn which side holds the defect, not to retry into it.
*/
inline long pf_LeafRefreshSeconds()
{
    static const long seconds = []() -> long
    {
        const char* const raw = std::getenv("PF_TEST_LEAF_REFRESH");
        if (raw == nullptr || *raw == '\0') return 0L;
        const long parsed = std::strtol(raw, nullptr, 10);
        return (parsed > 0L && parsed <= 600L) ? parsed : 0L;
    }();
    return seconds;
}

/** The most recreates of one leaf's reader in one run. See above for why 3. */
inline int pf_LeafRefreshMax() { return 3; }

/** True iff ANY of part A's switches is set -- the gates line's condition. */
inline bool pf_MatchAnyEnabled()
{
    // pf.hosting.pair_repair=on (pf_Association.h) needs the DataReaders named
    // and the trace's walk, so it counts here too; with it off this
    // predicate reads the hooks alone.
    static const bool pairRepair = pf_PairRepair();   // the key pf.hosting.pair_repair (default on)
    return pf_MatchAuditEnabled() || (pf_MatchGateSeconds() > 0L)
        || pf_MatchProbeSeconds() > 0L || pf_MatchRecreateEnabled()
        || pf_LeafRefreshSeconds() > 0L || pairRepair;
}

/**
* A 16-byte DDS built-in topic key as 32 lower-case hex digits.
*
* The participant key is the only identity a matched endpoint carries without
* a QoS change (pf_Submit_Flow.cpp says so where it counts them), so it is
* what joins the application's record to the masters'. Hex rather than raw
* because the record is a line of text on a stream that is grepped.
*/
template <typename KeyT>
inline std::string pf_HexKey(const KeyT& key)
{
    static const char* const digits = "0123456789abcdef";
    const unsigned char* const bytes = reinterpret_cast<const unsigned char*>(&key.value[0]);
    const std::size_t count = sizeof(key.value);
    std::string out;
    out.reserve(count * 2U);
    for (std::size_t i = 0U; i < count; ++i)
    {
        out.push_back(digits[(bytes[i] >> 4) & 0x0F]);
        out.push_back(digits[bytes[i] & 0x0F]);
    }
    return out;
}

/**
* The subproblem service id a leaf's content filter names, or 0.
*
* The expression App_Subprob_Service.cpp builds is exactly
* "subprobServiceId=" + to_string(thisService_id), so this parse is of that
* one form and nothing else: anything that does not begin with the token
* returns 0 and the caller counts the subscription as unnamed rather than
* guessing. A master's own OTHER filtered readers (recipient=, returnTo=) do
* not match this topic's writer at all, so they cannot be mistaken for a leaf.
*/
inline unsigned long long pf_SubprobIdFromFilter(const std::string& expression)
{
    static const std::string token = "subprobServiceId=";
    const std::string::size_type at = expression.find(token);
    if (at == std::string::npos) return 0ULL;
    const char* p = expression.c_str() + at + token.size();
    while (*p == ' ' || *p == '\'') ++p;
    if (*p < '0' || *p > '9') return 0ULL;
    return std::strtoull(p, nullptr, 10);
}

#endif // PF_MATCH_PROBES_H
