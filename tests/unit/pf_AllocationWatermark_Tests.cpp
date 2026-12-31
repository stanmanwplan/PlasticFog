//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// The resource allocation stale-drop watermark, in both directions.
//
// WHY THIS FILE EXISTS. A resource mid's SECOND Benders campaign that
// restarted its round counter at 1 would HANG: every leaf's monotonic
// watermark -- already standing at the first campaign's high mark -- would
// discard the whole campaign as stale. So the PRODUCER's round number is
// monotonic across campaigns (pf_BendersMaster::setRoundBase(), fed from
// pf_RmpService_Solver_Manager::m_ResourceRoundHighWater), which is the rule
// the price path keeps by holding its counter on the module rather than on
// the per-campaign pf_DecompApp.
//
// THAT NUMBERING MUST NOT OPEN A STALE-ACCEPT HOLE, and that is what this file
// pins. The watermark is not an accident.
// A cut is derived from ONE specific allocation, so solving a late one and
// answering it burns a recourse solve on a question nobody is still asking and
// -- worse -- puts a reply on the wire carrying an iterCount the master's
// response table will have to reject a second time. The rule that stops that is
// STRICTLY GREATER THAN the highest already accepted for the routing key, and
// it is asserted here in both directions:
//
//   * the direction a restarted counter breaks -- a legitimate second campaign, numbering
//     3,4 after a first that numbered 1,2, is ACCEPTED; and
//   * the direction a careless change would break -- a genuinely stale
//     allocation, arriving after a higher one has been accepted, is still
//     REJECTED, as is an exact replay of the current round.
//
// The second half is the safety proof. A change that only restored acceptance,
// at the cost of the rejection, would pass the first half alone.
//
// The key is per {rmpId, rmpServiceId, subprobId, subprobServiceId}, so the
// cross-key independence is pinned too: one child's high round number must
// never make another child's legitimate round 1 look stale.

#include "pf_ResourceAllocation_Listener.h"
#include "pf_IdentityDrops.h"
#include "pf_WatermarkWrap.h"

#include <cstdlib>
#include <iostream>
#include <string>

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
    else
    {
        std::cout << "ok    " << what << "\n";
    }
}

// The routing key the d3-dwben shape uses: one RMP mid, two leaf children.
const unsigned long long RMP_ID       = 8029492335161065252ULL;
const unsigned long long RMP_SVC      = 20047ULL;
const unsigned long long SUB_ID_A     = 3001ULL;
const unsigned long long SUB_SVC_A    = 20048ULL;
const unsigned long long SUB_ID_B     = 3002ULL;
const unsigned long long SUB_SVC_B    = 20049ULL;

bool offerA(pf_ResourceAllocation_Listener& listener, unsigned long iterCount)
{
    return listener.acceptIteration(RMP_ID, RMP_SVC, SUB_ID_A, SUB_SVC_A, iterCount);
}

bool offerB(pf_ResourceAllocation_Listener& listener, unsigned long iterCount)
{
    return listener.acceptIteration(RMP_ID, RMP_SVC, SUB_ID_B, SUB_SVC_B, iterCount);
}

// ------------------------------------------------------------------------
// 1. THE FIRST CAMPAIGN. Nothing here is new; it is the state the second
//    campaign has to arrive into, and it has to be established before the
//    interesting assertions mean anything.
// ------------------------------------------------------------------------
void testFirstCampaignIsAccepted()
{
    pf_ResourceAllocation_Listener listener;

    check(offerA(listener, 1UL), "first campaign: round 1 is accepted (nothing to be stale against)");
    check(offerA(listener, 2UL), "first campaign: round 2 is accepted (strictly newer)");
}

// ------------------------------------------------------------------------
// 2. A SECOND CAMPAIGN. The mid's second campaign continues the
//    numbering instead of restarting it, and the leaf takes it.
//
//    This is the exact sequence d3-dwben-cbc-clp produces: campaign 1 runs
//    rounds 1 and 2, the mid answers its parent, the parent prices again, and
//    campaign 2 runs the next two rounds. Numbered 1 and 2 again, BOTH would
//    be discarded -- "Discarded a stale resource allocation." with
//    iterCount=1; lastIter=2 -- so the mid would wait out its reply window
//    and the run would hang.
// ------------------------------------------------------------------------
void testSecondCampaignContinuesAndIsAccepted()
{
    pf_ResourceAllocation_Listener listener;

    check(offerA(listener, 1UL), "campaign 1: round 1 accepted");
    check(offerA(listener, 2UL), "campaign 1: round 2 accepted");

    // The high-water mark the manager carries forward is 2, so the second
    // campaign's first round is 3 and not 1.
    check(offerA(listener, 3UL), "campaign 2: round 3 accepted -- THE REGRESSION GUARD");
    check(offerA(listener, 4UL), "campaign 2: round 4 accepted");

    // And a third campaign after it, because "it works once more" is not the
    // claim; the claim is that the numbering never restarts.
    check(offerA(listener, 5UL), "campaign 3: round 5 accepted");
}

// ------------------------------------------------------------------------
// 3. THE SAFETY PROPERTY. A genuinely stale allocation is STILL DROPPED.
//
//    Every one of these is a number the producer has already used, arriving
//    after a higher one is accepted. None of them may be solved.
// ------------------------------------------------------------------------
void testStaleAllocationsAreStillRejected()
{
    pf_ResourceAllocation_Listener listener;

    check(offerA(listener, 1UL), "setup: round 1 accepted");
    check(offerA(listener, 2UL), "setup: round 2 accepted");
    check(offerA(listener, 3UL), "setup: round 3 accepted (watermark now 3)");

    check(!offerA(listener, 2UL), "STALE: round 2 after round 3 is REJECTED");
    check(!offerA(listener, 1UL), "STALE: round 1 after round 3 is REJECTED");
    check(!offerA(listener, 3UL), "REPLAY: an exact duplicate of the current round is REJECTED");
    check(!offerA(listener, 0UL), "STALE: round 0 after round 3 is REJECTED");

    // A rejected sample must not move the watermark either -- if it did, a
    // stale arrival could lower the bar for the next one.
    check(!offerA(listener, 3UL), "REPLAY: still rejected after four rejections (watermark unmoved)");
    check(offerA(listener, 4UL), "and the genuine next round is still accepted afterwards");
}

// ------------------------------------------------------------------------
// 4. THE CROSS-CAMPAIGN STALE, which is the one monotonic numbering could plausibly have
//    opened. Campaign 2 is in flight at round 4; a round-1 allocation from
//    campaign 1 arrives late. Under per-campaign numbering that sample would be
//    indistinguishable from campaign 2's own first round -- which is exactly
//    why the reset-the-watermark design is refused. Under monotonic
//    numbering it is a lower number and is refused on sight.
// ------------------------------------------------------------------------
void testLateFirstCampaignSampleIsRejectedDuringSecondCampaign()
{
    pf_ResourceAllocation_Listener listener;

    check(offerA(listener, 1UL), "campaign 1: round 1 accepted");
    check(offerA(listener, 2UL), "campaign 1: round 2 accepted");
    check(offerA(listener, 3UL), "campaign 2: round 3 accepted");

    check(!offerA(listener, 1UL),
        "CROSS-CAMPAIGN STALE: campaign 1's round 1, arriving during campaign 2, is REJECTED");
    check(!offerA(listener, 2UL),
        "CROSS-CAMPAIGN STALE: campaign 1's round 2, arriving during campaign 2, is REJECTED");

    check(offerA(listener, 4UL), "campaign 2 continues: round 4 accepted");
}

// ------------------------------------------------------------------------
// 5. KEYS ARE INDEPENDENT. Two children of the same master keep separate
//    watermarks, so a child that has seen round 4 cannot make its sibling's
//    first-ever allocation look stale.
// ------------------------------------------------------------------------
void testWatermarksArePerRoutingKey()
{
    pf_ResourceAllocation_Listener listener;

    check(offerA(listener, 1UL), "child A: round 1 accepted");
    check(offerA(listener, 2UL), "child A: round 2 accepted");
    check(offerA(listener, 3UL), "child A: round 3 accepted");

    check(offerB(listener, 1UL), "child B: its own round 1 is accepted despite A's watermark of 3");
    check(offerB(listener, 2UL), "child B: round 2 accepted");
    check(!offerB(listener, 1UL), "child B: its own round 1 replayed is REJECTED");
    check(!offerA(listener, 2UL), "child A: unaffected by B -- its round 2 is still REJECTED");
}

// ------------------------------------------------------------------------
// 6. resetIterationWatermarks() STILL CLEARS, which monotonic numbering must not
//    quietly disable. It has no caller on this path -- the monotonic
//    producer is what removes the need for one -- but it is the documented
//    escape hatch for a genuinely new module, and a method that silently
//    stopped working would be a trap for whoever wires it.
// ------------------------------------------------------------------------
void testResetClearsEveryWatermark()
{
    pf_ResourceAllocation_Listener listener;

    check(offerA(listener, 7UL), "round 7 accepted");
    check(!offerA(listener, 5UL), "round 5 after 7 is REJECTED");

    listener.resetIterationWatermarks();

    check(offerA(listener, 1UL), "after reset: round 1 is accepted again (nothing to be stale against)");
    check(!offerA(listener, 1UL), "after reset: and the rule immediately applies again");
}

// ------------------------------------------------------------------------
// 7. THE IDL'S WRAPAROUND IS HONOURED.
//    Messenger.idl: iterCount increments to its maximum and is then reset to
//    1. This watermark admits that reset, as the price path's does, through
//    the one spelling in pf_WatermarkWrap.h; without it the leaf discards it
//    ("Discarded a stale resource allocation." with iterCount=1;
//    lastIter=4294967295, measured at the leaf). The genuinely
//    stale stays rejected: a replay of the reset, a count outside the bottom
//    sixteenth, and a drop from a high mark that is not in the top sixteenth.
// ------------------------------------------------------------------------
void testWraparoundIsHonoured()
{
    pf_ResourceAllocation_Listener listener;

    check(offerA(listener, 0xffffffffUL), "wrap: the maximum count is accepted (first for the key)");
    check(offerA(listener, 1UL), "WRAP: 1 after 0xffffffff is ACCEPTED -- the IDL's reset");
    check(!offerA(listener, 1UL), "wrap: the reset replayed is REJECTED (watermark now 1)");
    check(offerA(listener, 2UL), "wrap: round 2 after the reset is accepted");

    pf_ResourceAllocation_Listener high;
    check(offerA(high, 0xffffffffUL), "wrap: the maximum count accepted");
    check(!offerA(high, 0x10000000UL), "wrap: a count outside the bottom sixteenth after the maximum is REJECTED");
    check(offerA(high, 0x0fffffffUL), "wrap: the last count of the bottom sixteenth after the maximum is accepted");

    pf_ResourceAllocation_Listener notTop;
    check(offerA(notTop, 0xe0000000UL), "wrap: a high mark outside the top sixteenth accepted");
    check(!offerA(notTop, 1UL), "wrap: 1 after a mark outside the top sixteenth is REJECTED (no wrap)");

    // The price path's own rule, the same bytes: pf_IterationWrapped().
    check(pf_IterationWrapped(0xffffffffUL, 1UL) && pf_IterationWrapped(0xf0000001UL, 0x0fffffffUL)
          && !pf_IterationWrapped(0xf0000000UL, 1UL) && !pf_IterationWrapped(0xffffffffUL, 0x10000000UL),
          "wrap: pf_IterationWrapped() admits exactly the top-sixteenth-to-bottom-sixteenth step");
}

} // namespace

// ------------------------------------------------------------------------
// A PARENT THAT STARTS AGAIN IS NOT STALE. A resource master counts its rounds
// without ever resetting -- within one process. One that restarts counts from
// one again, on a new writer; a child that outlived it holds the old writer's
// high watermark, and must not discard the new one's rounds as stale.
// ------------------------------------------------------------------------
void testRestartedParentIsNotStale()
{
    std::cout << "-- a parent that starts again counts from one and is heard\n";
    pf_ResourceAllocation_Listener listener;
    const long long firstWriter = 41LL;
    const long long secondWriter = 97LL;
    for (unsigned long round = 1UL; round <= 12UL; round++)
    {
        (void)listener.acceptIteration(RMP_ID, RMP_SVC, SUB_ID_A, SUB_SVC_A, round, firstWriter);
    }
    check(!listener.acceptIteration(RMP_ID, RMP_SVC, SUB_ID_A, SUB_SVC_A, 7UL, firstWriter),
          "within one writer, round 7 after round 12 is stale");
    check(listener.acceptIteration(RMP_ID, RMP_SVC, SUB_ID_A, SUB_SVC_A, 1UL, secondWriter),
          "round 1 of a NEW writer is accepted though the key's watermark stood at 12: the parent started again");
    check(listener.acceptIteration(RMP_ID, RMP_SVC, SUB_ID_A, SUB_SVC_A, 2UL, secondWriter),
          "and its round 2 follows");
    check(!listener.acceptIteration(RMP_ID, RMP_SVC, SUB_ID_A, SUB_SVC_A, 2UL, secondWriter),
          "within the new writer the strict rule holds again: round 2 twice is stale");
    check(!listener.acceptIteration(RMP_ID, RMP_SVC, SUB_ID_A, SUB_SVC_A, 1UL),
          "a sample whose writer is not known is held to the watermark as it stands");
}

// A writer replaced on a key stays replaced: writers A (101), B (202) and C (303) on one key, in the schedule
// A/100, B/1, A/101, B/1, B/2, C/1, B/3 -> accepted 1, 1, 0, 0, 1, 1, 0 (B replaces A, A's late round is dropped;
// B/1 again is stale within B; C replaces B, B's late round is dropped), the two drops counted; another key is its
// own; the reset admits A again.
void testRetiredWriterStaysRetired()
{
    std::cout << "-- a writer replaced on a key does not come back as a restart\n";
    pf_ResourceAllocation_Listener listener;
    const unsigned long long dropsBefore = pf_IdentityDropCount("RESOURCE_ALLOCATION");
    const struct { unsigned long round; long long writer; bool accepted; const char* what; } schedule[] = {
        {100UL, 101LL, true, "A's round 100 is the key's first sample"},
        {1UL, 202LL, true, "B's round 1: a new writer, A is replaced"},
        {101UL, 101LL, false, "A's late round 101 after B replaced it is dropped, not a restart"},
        {1UL, 202LL, false, "B's round 1 again is stale within B"},
        {2UL, 202LL, true, "B's round 2 follows: A's late sample did not reset B's count"},
        {1UL, 303LL, true, "C's round 1: a new writer, B is replaced"},
        {3UL, 202LL, false, "B's late round 3 after C replaced it is dropped"},
    };
    for (const auto& step : schedule)
    {
        check(listener.acceptIteration(RMP_ID, RMP_SVC, SUB_ID_A, SUB_SVC_A, step.round, step.writer) == step.accepted,
              step.what);
    }
    check(pf_IdentityDropCount("RESOURCE_ALLOCATION") == dropsBefore + 2ULL, "the two replaced writers' samples are counted as dropped");
    check(listener.acceptIteration(RMP_ID, RMP_SVC, SUB_ID_B, SUB_SVC_B, 1UL, 101LL),
          "on another key writer A is that key's own first writer");
    check(!listener.acceptIteration(RMP_ID, RMP_SVC, SUB_ID_A, SUB_SVC_A, 1UL),
          "a sample whose writer is not known is held to the watermark as it stands");
    listener.resetIterationWatermarks();
    check(listener.acceptIteration(RMP_ID, RMP_SVC, SUB_ID_A, SUB_SVC_A, 1UL, 101LL),
          "after the explicit reset writer A is admitted again");
}

// Only a restart retires a writer. Between two campaigns another writer publishes on the key above its watermark --
// 0xffffffff, then 1, the wrap -- and the master's own writer then continues its count: writer 32 at rounds 1, 2, 3;
// writer 111 at 0xffffffff and 1, both accepted; writer 32 at rounds 4 and 5, both accepted (111 counted above the
// watermark, so it is no restart and retires no one), nothing dropped. A writer the key has heard before is no
// restart either: A (101) at 100, B (202) at 150 above it, A at 101 accepted as a change of writer, and B at 151
// accepted -- the live writer B is not retired by A's sample.
void testOnlyARestartRetiresAWriter()
{
    std::cout << "-- only a restart retires a writer\n";
    pf_ResourceAllocation_Listener listener;
    const unsigned long long dropsBefore = pf_IdentityDropCount("RESOURCE_ALLOCATION");
    const struct { unsigned long round; long long writer; bool accepted; const char* what; } schedule[] = {
        {1UL, 32LL, true, "the master's writer: round 1 is the key's first sample"},
        {2UL, 32LL, true, "its round 2"},
        {3UL, 32LL, true, "its round 3, the first campaign's last"},
        {0xffffffffUL, 111LL, true, "another writer above the watermark: accepted, the count afresh"},
        {1UL, 111LL, true, "its 1 after 0xffffffff: the wrap"},
        {4UL, 32LL, true, "the master's writer continues at round 4: it was not retired"},
        {5UL, 32LL, true, "and its round 5"},
    };
    for (const auto& step : schedule)
    {
        check(listener.acceptIteration(RMP_ID, RMP_SVC, SUB_ID_A, SUB_SVC_A, step.round, step.writer) == step.accepted,
              step.what);
    }
    check(pf_IdentityDropCount("RESOURCE_ALLOCATION") == dropsBefore, "no sample of the schedule was dropped");
    pf_ResourceAllocation_Listener heard;
    check(heard.acceptIteration(RMP_ID, RMP_SVC, SUB_ID_A, SUB_SVC_A, 100UL, 101LL), "A's round 100: the key's first sample");
    check(heard.acceptIteration(RMP_ID, RMP_SVC, SUB_ID_A, SUB_SVC_A, 150UL, 202LL),
          "B's round 150, above the watermark: accepted, A not retired");
    check(heard.acceptIteration(RMP_ID, RMP_SVC, SUB_ID_A, SUB_SVC_A, 101UL, 101LL),
          "A, a writer the key has heard, is no restart: its count starts afresh");
    check(heard.acceptIteration(RMP_ID, RMP_SVC, SUB_ID_A, SUB_SVC_A, 151UL, 202LL),
          "B's round 151 is accepted: the live writer was not retired");
}

int main(int argc, char** argv)
{
    // An argument runs one named case alone.
    if (argc > 1 && std::string(argv[1]) == "restart")
    {
        testRestartedParentIsNotStale();
        std::cout << "\n" << g_Checks << " check(s), " << g_Failures << " failure(s)\n";
        return g_Failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
    }
    if (argc > 1 && std::string(argv[1]) == "retired_writer")
    {
        testRetiredWriterStaysRetired();
        std::cout << "\n" << g_Checks << " check(s), " << g_Failures << " failure(s)\n";
        return g_Failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
    }
    if (argc > 1 && std::string(argv[1]) == "only_restart")
    {
        testOnlyARestartRetiresAWriter();
        std::cout << "\n" << g_Checks << " check(s), " << g_Failures << " failure(s)\n";
        return g_Failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
    }
    std::cout << "pf_AllocationWatermark_Tests -- the stale drop in both directions\n\n";

    testFirstCampaignIsAccepted();
    testSecondCampaignContinuesAndIsAccepted();
    testStaleAllocationsAreStillRejected();
    testLateFirstCampaignSampleIsRejectedDuringSecondCampaign();
    testWatermarksArePerRoutingKey();
    testResetClearsEveryWatermark();
    testWraparoundIsHonoured();
    testRestartedParentIsNotStale();
    testRetiredWriterStaysRetired();
    testOnlyARestartRetiresAWriter();

    std::cout << "\n" << g_Checks << " check(s), " << g_Failures << " failure(s)\n";
    return g_Failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
