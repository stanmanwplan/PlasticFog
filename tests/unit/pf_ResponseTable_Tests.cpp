//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_ResponseTable unit tests.
//
// WHAT A LANE CANNOT COVER. tests/e2e/run_resource.sh exercises the response
// table end to end -- arming, exact-round matching, per-child waits and
// timeout marking all run on every pf004b round -- but only along the HAPPY
// path. The lane's cuts all arrive for the round that asked for them, so the
// REJECTION paths, and the one that differs from the price path in
// particular, are tested here.
//
// THE ONE RULE THAT DIFFERS, and the reason this file exists rather than a
// second copy of pf_ReplyTable_Tests:
//
//   Matching is by EXACT ROUND, never by high-water mark.
//
// A price master may use a column that arrives late: a column is a proposal
// for the master LP and an old proposal is still a valid one. A resource
// master may NOT use a late CUT the same way. A cut is derived from ONE
// specific allocation -- it is the statement "for the allocation you sent me,
// here is a bound" -- so crediting it to the round in flight would attach a
// bound to an allocation that is never sent this round. The master would
// install a valid-looking row that constrains the wrong point, and, because a
// Benders master has no copy of the recourse model, it would ADOPT that row
// rather than detect it. The error would surface as a confident wrong optimum.
//
// So IterationMismatch is a real rejection here and not a tolerated one, and
// this file pins it in BOTH directions: a stale round is rejected, and -- the
// half that a "reject everything" defect would still pass -- the exact round is
// accepted.
//
// The five route results are covered because they are the vocabulary a
// transport.stale_reply record is written in, and a record that named the
// wrong reason would send an operator looking for the wrong fault.

#include "tests/unit/pf_TestSleep.h"
#include "pf_Clock.h"
#include "pf_ResponseTable.h"

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <string>
#include <thread>
#include <vector>
#include <thread>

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

// The correlation tuple one child answers under. Deliberately non-zero in
// every field: a table that compared nothing would pass a test whose ids were
// all default-constructed.
const unsigned long long RMP_ID          = 6158102023551066360ULL;
const unsigned long long RMP_SERVICE_ID  = 1048ULL;
const unsigned long long SUBPROB_ID      = 3354282853093723316ULL;
const unsigned long long SUBPROB_SERVICE = 10048ULL;
const unsigned long      ROUND           = 7UL;
const int                CHILD           = 0;

pf_ExpectedReply makeExpected(unsigned long iterCount)
{
    pf_ExpectedReply expected;
    expected.rmpId = RMP_ID;
    expected.rmpServiceId = RMP_SERVICE_ID;
    expected.subprobId = SUBPROB_ID;
    expected.subprobServiceId = SUBPROB_SERVICE;
    expected.iterCount = iterCount;
    expected.searchNodeId = 0ULL;
    expected.armed = true;
    return expected;
}

// A cut payload with something in it, so an "accepted" result can be checked by
// reading the payload back rather than only by its return code.
pf_CutPayload makePayload(double rhs)
{
    pf_CutPayload payload;
    payload.kind = pf_CutKind::Feasibility;
    payload.cut.rhs = rhs;
    payload.cut.sense = ">=";
    pf_CutCoefficient coefficient;
    coefficient.name = "y1";
    coefficient.value = 1.0;
    payload.cut.coeffs.push_back(coefficient);
    return payload;
}

// Routes one response with every field overridable, so each case can differ
// from the accepted one in exactly ONE field.
pf_ResponseRouteResult route(
    pf_ResponseTable& table,
    unsigned long long rmpId,
    unsigned long long rmpServiceId,
    unsigned long long subprobId,
    unsigned long long subprobServiceId,
    unsigned long iterCount,
    double rhs,
    int& childOut,
    bool& echoMismatchOut)
{
    pf_ExpectedReply expectedOut;
    childOut = -1;
    echoMismatchOut = false;
    return table.routeResponse(
        rmpId, rmpServiceId, subprobId, subprobServiceId, iterCount,
        0ULL, makePayload(rhs), true, 1.5,
        childOut, expectedOut, echoMismatchOut);
}

//--------------------------------------------------------------------------
// THE RELEASE ON THE RESOURCE PATH. A collector parked
// on a child's slot returns at once when the campaign is abandoned, and
// abandonAll() names the child it is owed by.
//--------------------------------------------------------------------------
void testAbandonReleasesTheParkedWait()
{
    pf_ResponseTable table;
    table.arm(CHILD, makeExpected(ROUND));
    std::vector<unsigned long long> owed;
    std::thread releaser([&table, &owed]()
    {
        pf_TestSleepFor(std::chrono::milliseconds(100));
        owed = table.abandonAll();
    });
    const pf_RawClock::time_point start = pf_RawClock::now();
    const pf_ResponseSlotStatus status = table.waitForChild(CHILD, std::chrono::seconds(30));
    const long long waitedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
        pf_RawClock::now() - start).count();
    releaser.join();
    check(status == pf_ResponseSlotStatus::TimedOut, "the released collect returns its slot retired");
    check(waitedMs < 5000, "the collect returns at the abandon, not at its 30 s deadline");
    check(owed.size() == 1U && owed[0] == SUBPROB_SERVICE, "abandonAll() names the owed child");
    check(table.abandonAll().empty(), "a second release finds nothing owed");
}

//--------------------------------------------------------------------------
// 1. THE EXACT ROUND IS ACCEPTED.
//
//    The positive half of the exact-round rule. Without it, a table that
//    rejected everything would satisfy every rejection case below and look
//    correct -- which is exactly how a stale-guard defect hides.
//--------------------------------------------------------------------------
void testExactRoundAccepted()
{
    std::cout << "-- the exact round is accepted\n";
    pf_ResponseTable table;
    table.arm(CHILD, makeExpected(ROUND));

    int child = -1;
    bool echo = false;
    const pf_ResponseRouteResult result = route(
        table, RMP_ID, RMP_SERVICE_ID, SUBPROB_ID, SUBPROB_SERVICE, ROUND, 2.0, child, echo);

    check(result == pf_ResponseRouteResult::Accepted,
          std::string("exact round: Accepted (got ") + pf_ResponseRouteReasonText(result) + ")");
    check(child == CHILD, "exact round: routed to the armed child");
    check(table.getStatus(CHILD) == pf_ResponseSlotStatus::Filled,
          "exact round: the slot is Filled");

    pf_CutPayload payload;
    bool feasible = false;
    double quality = 0.0;
    check(table.getResponse(CHILD, payload, feasible, quality),
          "exact round: the response is readable");
    check(payload.cut.rhs == 2.0, "exact round: the payload that comes back is the one that went in");
}

//--------------------------------------------------------------------------
// 2. A STALE ROUND IS REJECTED -- the rule that differs from the price path.
//
//    Both directions are checked. A response from an EARLIER round is the
//    obvious case (a slow child answering the allocation before last), and a
//    response from a LATER one is the case a high-water-mark guard would let
//    through: "newer must be fine" is true of a column and false of a cut.
//--------------------------------------------------------------------------
void testStaleRoundRejected()
{
    std::cout << "-- a stale round is rejected (the exact-round rule)\n";

    {
        pf_ResponseTable table;
        table.arm(CHILD, makeExpected(ROUND));
        int child = -1;
        bool echo = false;
        const pf_ResponseRouteResult result = route(
            table, RMP_ID, RMP_SERVICE_ID, SUBPROB_ID, SUBPROB_SERVICE,
            ROUND - 1UL, 2.0, child, echo);
        check(result == pf_ResponseRouteResult::IterationMismatch,
              std::string("stale round (earlier): IterationMismatch (got ") +
                  pf_ResponseRouteReasonText(result) + ")");
        check(table.getStatus(CHILD) == pf_ResponseSlotStatus::Armed,
              "stale round (earlier): the slot stays Armed, still waiting for the real answer");
    }

    {
        // A LATER round. A high-water-mark guard would accept this one, and a
        // cut derived from an allocation this round never sent would be
        // installed as a constraint on the round in flight.
        pf_ResponseTable table;
        table.arm(CHILD, makeExpected(ROUND));
        int child = -1;
        bool echo = false;
        const pf_ResponseRouteResult result = route(
            table, RMP_ID, RMP_SERVICE_ID, SUBPROB_ID, SUBPROB_SERVICE,
            ROUND + 1UL, 2.0, child, echo);
        check(result == pf_ResponseRouteResult::IterationMismatch,
              std::string("stale round (later): IterationMismatch (got ") +
                  pf_ResponseRouteReasonText(result) + ")");
        check(table.getStatus(CHILD) == pf_ResponseSlotStatus::Armed,
              "stale round (later): the slot stays Armed");
    }
}

//--------------------------------------------------------------------------
// 3. NO OUTSTANDING REQUEST. A response for a service this table never armed.
//--------------------------------------------------------------------------
void testNoOutstandingRequest()
{
    std::cout << "-- no outstanding request\n";

    {
        pf_ResponseTable table;   // nothing armed at all
        int child = -1;
        bool echo = false;
        const pf_ResponseRouteResult result = route(
            table, RMP_ID, RMP_SERVICE_ID, SUBPROB_ID, SUBPROB_SERVICE, ROUND, 2.0, child, echo);
        check(result == pf_ResponseRouteResult::NoOutstandingRequest,
              std::string("empty table: NoOutstandingRequest (got ") +
                  pf_ResponseRouteReasonText(result) + ")");
    }

    {
        // Armed for a DIFFERENT service. The slot is found by
        // subprobServiceId, so an unknown service must not be routed into
        // whichever slot happens to exist.
        pf_ResponseTable table;
        table.arm(CHILD, makeExpected(ROUND));
        int child = -1;
        bool echo = false;
        const pf_ResponseRouteResult result = route(
            table, RMP_ID, RMP_SERVICE_ID, SUBPROB_ID, 99999ULL, ROUND, 2.0, child, echo);
        check(result == pf_ResponseRouteResult::NoOutstandingRequest,
              std::string("unknown service: NoOutstandingRequest (got ") +
                  pf_ResponseRouteReasonText(result) + ")");
        check(table.getStatus(CHILD) == pf_ResponseSlotStatus::Armed,
              "unknown service: the armed slot is untouched");
    }
}

//--------------------------------------------------------------------------
// 4. CORRELATION MISMATCH. One id differs at a time, so a failure names which.
//--------------------------------------------------------------------------
void testCorrelationMismatch()
{
    std::cout << "-- correlation mismatch, one field at a time\n";

    struct Case
    {
        const char* name;
        unsigned long long rmpId;
        unsigned long long rmpServiceId;
        unsigned long long subprobId;
    };
    const Case cases[3] = {
        { "rmpId",         RMP_ID + 1ULL, RMP_SERVICE_ID,        SUBPROB_ID },
        { "rmpServiceId",  RMP_ID,        RMP_SERVICE_ID + 1ULL, SUBPROB_ID },
        { "subprobId",     RMP_ID,        RMP_SERVICE_ID,        SUBPROB_ID + 1ULL }
    };

    for (int index = 0; index < 3; ++index)
    {
        pf_ResponseTable table;
        table.arm(CHILD, makeExpected(ROUND));
        int child = -1;
        bool echo = false;
        const pf_ResponseRouteResult result = route(
            table, cases[index].rmpId, cases[index].rmpServiceId, cases[index].subprobId,
            SUBPROB_SERVICE, ROUND, 2.0, child, echo);
        check(result == pf_ResponseRouteResult::CorrelationMismatch,
              std::string("wrong ") + cases[index].name + ": CorrelationMismatch (got " +
                  pf_ResponseRouteReasonText(result) + ")");
    }
}

//--------------------------------------------------------------------------
// 5. DUPLICATE RESPONSE. A second cut for a slot already Filled.
//
//    Rejecting it is what keeps one child from contributing twice to a single
//    round's aggregated cut -- which would double-count that child's recourse
//    in the summed row and move the master's bound to a value nothing supports.
//--------------------------------------------------------------------------
void testDuplicateResponse()
{
    std::cout << "-- duplicate response\n";
    pf_ResponseTable table;
    table.arm(CHILD, makeExpected(ROUND));

    int child = -1;
    bool echo = false;
    const pf_ResponseRouteResult first = route(
        table, RMP_ID, RMP_SERVICE_ID, SUBPROB_ID, SUBPROB_SERVICE, ROUND, 2.0, child, echo);
    check(first == pf_ResponseRouteResult::Accepted, "duplicate: the first response is accepted");

    const pf_ResponseRouteResult second = route(
        table, RMP_ID, RMP_SERVICE_ID, SUBPROB_ID, SUBPROB_SERVICE, ROUND, 9.0, child, echo);
    check(second == pf_ResponseRouteResult::DuplicateResponse,
          std::string("duplicate: DuplicateResponse (got ") +
              pf_ResponseRouteReasonText(second) + ")");

    // AND the first payload survives. A duplicate that is rejected but had
    // already overwritten the slot would be worse than one that is accepted.
    pf_CutPayload payload;
    bool feasible = false;
    double quality = 0.0;
    check(table.getResponse(CHILD, payload, feasible, quality) && payload.cut.rhs == 2.0,
          "duplicate: the first response is still the one in the slot");
}

//--------------------------------------------------------------------------
// 6. THE RESERVED ECHO IS DIAGNOSTIC ONLY.
//
//    searchNodeId is reserved and always 0 in this release. A mismatch must be
//    REPORTED and must never change the result: a reserved field that is
//    constant cannot be allowed to invent a new failure mode.
//--------------------------------------------------------------------------
void testReservedEchoNeverRejects()
{
    std::cout << "-- the reserved search-node echo is diagnostic only\n";
    pf_ResponseTable table;
    table.arm(CHILD, makeExpected(ROUND));

    pf_ExpectedReply expectedOut;
    int child = -1;
    bool echoMismatch = false;
    const pf_ResponseRouteResult result = table.routeResponse(
        RMP_ID, RMP_SERVICE_ID, SUBPROB_ID, SUBPROB_SERVICE, ROUND,
        4242ULL,                                  // a non-zero echo
        makePayload(2.0), true, 1.5,
        child, expectedOut, echoMismatch);

    check(result == pf_ResponseRouteResult::Accepted,
          "reserved echo: a mismatched echo does NOT reject");
    check(echoMismatch, "reserved echo: the mismatch is reported to the caller");
}

//--------------------------------------------------------------------------
// 7. clear() ENDS THE ROUND.
//
//    Called at the start and end of every round precisely so a cut belonging
//    to a finished round cannot be routed into the next one. After clear() the
//    table must behave as if it had never been armed.
//--------------------------------------------------------------------------
void testClearEndsTheRound()
{
    std::cout << "-- clear() ends the round\n";
    pf_ResponseTable table;
    table.arm(CHILD, makeExpected(ROUND));
    check(table.isActive(), "clear: the table is active while a round is in flight");
    check(table.armedChildren().size() == 1U, "clear: one armed child");

    table.clear();

    check(!table.isActive(), "clear: the table is inactive afterwards");
    check(table.armedChildren().empty(), "clear: no armed children afterwards");
    check(table.getStatus(CHILD) == pf_ResponseSlotStatus::Empty,
          "clear: the slot is Empty");

    int child = -1;
    bool echo = false;
    const pf_ResponseRouteResult result = route(
        table, RMP_ID, RMP_SERVICE_ID, SUBPROB_ID, SUBPROB_SERVICE, ROUND, 2.0, child, echo);
    check(result == pf_ResponseRouteResult::NoOutstandingRequest,
          "clear: a cut from the finished round can no longer be routed");
}

//--------------------------------------------------------------------------
// 8. markTimedOut() -- used when an allocation could not even be published.
//--------------------------------------------------------------------------
void testMarkTimedOut()
{
    std::cout << "-- markTimedOut\n";
    pf_ResponseTable table;
    table.arm(CHILD, makeExpected(ROUND));
    table.markTimedOut(CHILD);
    check(table.getStatus(CHILD) == pf_ResponseSlotStatus::TimedOut,
          "markTimedOut: the slot is TimedOut");

    // A LATE cut, for the round that timed out, is rejected as
    // NoOutstandingRequest -- and that reason is the accurate one rather than a
    // near-enough one. Once the slot has given up there IS no outstanding
    // request: the collector has moved on, the round's policy has already been
    // applied, and filling the slot at that point would make a cut available to a caller
    // that has finished reading. Reporting IterationMismatch instead would send
    // an operator looking for a stale-round fault when the round is not stale,
    // merely late; reporting Accepted would resurrect a slot the loop has
    // already accounted for.
    //
    // The assertion pins the REASON, not just the rejection, because the reason
    // is what a transport.stale_reply record carries and what an operator reads.
    int child = -1;
    bool echo = false;
    const pf_ResponseRouteResult result = route(
        table, RMP_ID, RMP_SERVICE_ID, SUBPROB_ID, SUBPROB_SERVICE, ROUND, 2.0, child, echo);
    check(result == pf_ResponseRouteResult::NoOutstandingRequest,
          std::string("markTimedOut: a late cut is NoOutstandingRequest, the accurate reason (got ") +
              pf_ResponseRouteReasonText(result) + ")");
    check(table.getStatus(CHILD) == pf_ResponseSlotStatus::TimedOut,
          "markTimedOut: the slot stays TimedOut; a late cut does not resurrect it");
}

//--------------------------------------------------------------------------
// 9. A REPORTED FAILURE IS ROUTED LIKE A CUT, BY EXACT ROUND.
//
//    The rounds here are shaped like a continued campaign's: a second campaign whose
//    numbering CONTINUES from a base of 4 arms round 5. Every failure record
//    carrying one of the PRIOR campaign's rounds (1..4), or an old leaf's 0,
//    must be rejected exactly as a stale allocation is at the leaf and a
//    stale cut is here: IterationMismatch, slot untouched, gate closed, no
//    failure on file. Only round 5 is accepted.
//--------------------------------------------------------------------------
void testFailureRoutesLikeACut()
{
    const unsigned long ROUND_BASE   = 4UL;          // the previous campaign ran 1..4
    const unsigned long ARMED_ROUND  = ROUND_BASE + 1UL;

    // Stale rounds from the PRIOR campaign, and the old-leaf 0: all rejected.
    {
        pf_ResponseTable table;
        check(table.arm(CHILD, makeExpected(ARMED_ROUND)), "stale: arm round 5 (base 4 + 1)");
        for (unsigned long stale = 0UL; stale <= ROUND_BASE; ++stale)
        {
            int child = -1;
            unsigned long expected = 0UL;
            const pf_ResponseRouteResult result =
                table.routeFailure(SUBPROB_SERVICE, stale, "stale", child, expected);
            check(result == pf_ResponseRouteResult::IterationMismatch,
                  "stale: a failure stamped round " + std::to_string(stale) +
                  " against an armed round 5 is IterationMismatch");
            check(expected == ARMED_ROUND, "stale: the rejection reports the expected round");
            int matchChild = -1;
            check(!table.matchesOutstanding(SUBPROB_SERVICE, stale, matchChild),
                  "stale: matchesOutstanding agrees (round " + std::to_string(stale) + ")");
        }
        check(table.getStatus(CHILD) == pf_ResponseSlotStatus::Armed,
              "stale: five stale failures left the slot Armed");
        std::string detail; long long waitedMs = -1;
        check(!table.reportedFailure(CHILD, detail, waitedMs),
              "stale: no failure is on file after stale records");
        // The gate stays closed: a zero wait times out rather than seeing it open.
        check(table.waitForChild(CHILD, std::chrono::seconds(0)) == pf_ResponseSlotStatus::TimedOut,
              "stale: the gate stayed closed (a zero wait times the slot out itself)");
    }

    // A stranger's service: no slot, nothing touched.
    {
        pf_ResponseTable table;
        table.arm(CHILD, makeExpected(ARMED_ROUND));
        int child = -1; unsigned long expected = 0UL;
        check(table.routeFailure(SUBPROB_SERVICE + 1ULL, ARMED_ROUND, "x", child, expected)
                  == pf_ResponseRouteResult::NoOutstandingRequest,
              "stranger: a failure from a service with no slot is NoOutstandingRequest");
        check(child == -1, "stranger: names no child");
        check(table.getStatus(CHILD) == pf_ResponseSlotStatus::Armed, "stranger: slot untouched");
    }

    // The exact round: accepted, slot retired, failure on file, gate open.
    {
        pf_ResponseTable table;
        table.arm(CHILD, makeExpected(ARMED_ROUND));
        int matchChild = -1;
        check(table.matchesOutstanding(SUBPROB_SERVICE, ARMED_ROUND, matchChild),
              "accept: matchesOutstanding accepts the armed round");
        int child = -1; unsigned long expected = 0UL;
        check(table.routeFailure(SUBPROB_SERVICE, ARMED_ROUND, "the recourse failed", child, expected)
                  == pf_ResponseRouteResult::Accepted,
              "accept: a failure stamped with the armed round is Accepted");
        check(child == CHILD, "accept: routes to the armed child");
        check(table.getStatus(CHILD) == pf_ResponseSlotStatus::TimedOut,
              "accept: the slot is retired as TimedOut");
        check(table.waitForChild(CHILD, std::chrono::seconds(5)) == pf_ResponseSlotStatus::TimedOut,
              "accept: the wait returns at once (gate open)");
        std::string detail; long long waitedMs = -1;
        check(table.reportedFailure(CHILD, detail, waitedMs), "accept: the failure is on file");
        check(detail == "the recourse failed", "accept: the child's detail is kept verbatim");
        check(waitedMs >= 0, "accept: the wait is measured, not -1");

        // Idempotent second report; the first detail is kept.
        check(table.routeFailure(SUBPROB_SERVICE, ARMED_ROUND, "again", child, expected)
                  == pf_ResponseRouteResult::Accepted,
              "accept: a second report for the same round is Accepted-idempotent");
        check(table.reportedFailure(CHILD, detail, waitedMs) && detail == "the recourse failed",
              "accept: the idempotent report does not overwrite the first detail");

        // Stale against the retired slot: still rejected.
        check(table.routeFailure(SUBPROB_SERVICE, ROUND_BASE, "stale", child, expected)
                  == pf_ResponseRouteResult::IterationMismatch,
              "accept: a prior round's failure is rejected against a TimedOut slot too");
    }

    // Late-but-current: the deadline fired first, then the report for THIS
    // round arrives. The true cause is recorded on the slot.
    {
        pf_ResponseTable table;
        table.arm(CHILD, makeExpected(ARMED_ROUND));
        check(table.waitForChild(CHILD, std::chrono::seconds(0)) == pf_ResponseSlotStatus::TimedOut,
              "late: the zero deadline times the slot out");
        std::string detail; long long waitedMs = -1;
        check(!table.reportedFailure(CHILD, detail, waitedMs), "late: a plain timeout has no failure on file");
        int child = -1; unsigned long expected = 0UL;
        check(table.routeFailure(SUBPROB_SERVICE, ARMED_ROUND, "late", child, expected)
                  == pf_ResponseRouteResult::Accepted,
              "late: a report for THIS round after the deadline is Accepted");
        check(table.reportedFailure(CHILD, detail, waitedMs) && detail == "late",
              "late: the late-but-current report is on file as the true cause");
    }

    // A cut already Filled the slot: the failure is the duplicate; kept.
    {
        pf_ResponseTable table;
        table.arm(CHILD, makeExpected(ARMED_ROUND));
        int child = -1; bool echo = false;
        check(route(table, RMP_ID, RMP_SERVICE_ID, SUBPROB_ID, SUBPROB_SERVICE, ARMED_ROUND, 2.0, child, echo)
                  == pf_ResponseRouteResult::Accepted, "dup: the cut fills the slot first");
        unsigned long expected = 0UL;
        check(table.routeFailure(SUBPROB_SERVICE, ARMED_ROUND, "x", child, expected)
                  == pf_ResponseRouteResult::DuplicateResponse,
              "dup: a failure after a cut for the same round is DuplicateResponse");
        check(table.getStatus(CHILD) == pf_ResponseSlotStatus::Filled, "dup: the Filled slot is kept");
        std::string detail; long long waitedMs = -1;
        check(!table.reportedFailure(CHILD, detail, waitedMs), "dup: no failure is put on a Filled slot");
        pf_CutPayload payload; bool feasible = false; double quality = 0.0;
        check(table.getResponse(CHILD, payload, feasible, quality) && payload.cut.rhs == 2.0,
              "dup: the cut survives the late failure");
    }

    // Re-armed for the next round (the continuation, 5 -> 6): the
    // previous round's failure is stale; only round 6 is accepted; and the
    // failure flag does not leak across the re-arm.
    {
        pf_ResponseTable table;
        table.arm(CHILD, makeExpected(ARMED_ROUND));
        int child = -1; unsigned long expected = 0UL;
        table.routeFailure(SUBPROB_SERVICE, ARMED_ROUND, "round 5 failed", child, expected);
        check(table.arm(CHILD, makeExpected(ARMED_ROUND + 1UL)), "rearm: re-arm the same child for round 6");
        std::string detail; long long waitedMs = -1;
        check(!table.reportedFailure(CHILD, detail, waitedMs),
              "rearm: the previous round's failure does not leak into the new round");
        check(table.routeFailure(SUBPROB_SERVICE, ARMED_ROUND, "stale", child, expected)
                  == pf_ResponseRouteResult::IterationMismatch,
              "rearm: round 5's failure is stale against round 6");
        check(table.getStatus(CHILD) == pf_ResponseSlotStatus::Armed, "rearm: slot untouched by the stale failure");
        check(table.routeFailure(SUBPROB_SERVICE, ARMED_ROUND + 1UL, "round 6 failed", child, expected)
                  == pf_ResponseRouteResult::Accepted,
              "rearm: only round 6's failure is accepted");
    }

    // clear() ends the round.
    {
        pf_ResponseTable table;
        table.arm(CHILD, makeExpected(ARMED_ROUND));
        table.clear();
        int child = -1; unsigned long expected = 0UL;
        check(table.routeFailure(SUBPROB_SERVICE, ARMED_ROUND, "x", child, expected)
                  == pf_ResponseRouteResult::NoOutstandingRequest,
              "clear: after clear() a failure finds no outstanding allocation");
    }
}

//--------------------------------------------------------------------------
// 10. A PAUSE RETIRES THE SLOT AS PAUSED, NOT AS A TIMEOUT.
//
//    The collector decides a missing response OFF THE SLOT: a reported
//    failure first, then a reported pause, then the deadline. So the slot has
//    to say why it is retired, and the pause has to carry the measured wait
//    rather than the reply deadline. One routed failure is one decision: a
//    pause (or the failure's echo) arriving after it does not turn the slot
//    into a second, different outcome.
//--------------------------------------------------------------------------
void testPauseRetiresTheSlotAsPaused()
{
    std::cout << "-- pause\n";

    // A slot retired as Paused reads back Paused, with the measured wait.
    {
        pf_ResponseTable table;
        table.arm(CHILD, makeExpected(ROUND));
        pf_TestSleepFor(std::chrono::milliseconds(20));
        table.markTimedOut(CHILD, pf_ResponseRetireCause::Paused);
        check(table.getStatus(CHILD) == pf_ResponseSlotStatus::TimedOut,
              "pause: the slot is retired (TimedOut)");
        check(table.getRetireCause(CHILD) == pf_ResponseRetireCause::Paused,
              "pause: the retire cause reads back Paused, not the deadline");
        long long waitedMs = -1;
        check(table.reportedPause(CHILD, waitedMs), "pause: reportedPause() answers true");
        check(waitedMs >= 20 && waitedMs < 60000,
              "pause: the wait is measured from the arm (" + std::to_string(waitedMs) + " ms), not the deadline");
        std::string detail; long long failureMs = -1;
        check(!table.reportedFailure(CHILD, detail, failureMs), "pause: no failure is on file");
        // The gate is open: the collector wakes at once instead of sleeping out the deadline.
        const pf_RawClock::time_point before = pf_RawClock::now();
        check(table.waitForChild(CHILD, std::chrono::seconds(5)) == pf_ResponseSlotStatus::TimedOut,
              "pause: waitForChild() returns the retired slot");
        check(pf_RawClock::now() - before < std::chrono::seconds(1),
              "pause: waitForChild() returned without waiting out the deadline");
        check(table.getRetireCause(CHILD) == pf_ResponseRetireCause::Paused,
              "pause: the wait did not rewrite the cause");
    }

    // The deadline is a different cause, and reportedPause() says no to it.
    {
        pf_ResponseTable table;
        table.arm(CHILD, makeExpected(ROUND));
        check(table.getRetireCause(CHILD) == pf_ResponseRetireCause::None,
              "deadline: an armed slot has no retire cause");
        check(table.waitForChild(CHILD, std::chrono::seconds(0)) == pf_ResponseSlotStatus::TimedOut,
              "deadline: a zero wait times the slot out");
        check(table.getRetireCause(CHILD) == pf_ResponseRetireCause::Deadline,
              "deadline: the cause is the deadline");
        long long waitedMs = -1;
        check(!table.reportedPause(CHILD, waitedMs), "deadline: reportedPause() answers false");
        table.markTimedOut(CHILD);
        check(table.getRetireCause(CHILD) == pf_ResponseRetireCause::Deadline,
              "deadline: markTimedOut() without a cause still means the deadline");
    }

    // A Filled slot is never retired, by a pause or anything else.
    {
        pf_ResponseTable table;
        table.arm(CHILD, makeExpected(ROUND));
        int child = -1; bool echo = false;
        route(table, RMP_ID, RMP_SERVICE_ID, SUBPROB_ID, SUBPROB_SERVICE, ROUND, 2.0, child, echo);
        table.markTimedOut(CHILD, pf_ResponseRetireCause::Paused);
        check(table.getStatus(CHILD) == pf_ResponseSlotStatus::Filled, "filled: a pause does not retire a Filled slot");
        long long waitedMs = -1;
        check(!table.reportedPause(CHILD, waitedMs), "filled: reportedPause() answers false");
        check(table.getRetireCause(CHILD) == pf_ResponseRetireCause::None, "filled: no retire cause");
    }

    // ONE ROUTED FAILURE, ONE DECISION. The failure, its echo, and a pause for
    // the same round: the slot still says ReportedFailure and nothing else, so
    // the collector records exactly one outcome for it.
    {
        pf_ResponseTable table;
        table.arm(CHILD, makeExpected(ROUND));
        int child = -1; unsigned long expected = 0UL;
        check(table.routeFailure(SUBPROB_SERVICE, ROUND, "the recourse failed", child, expected)
                  == pf_ResponseRouteResult::Accepted,
              "one decision: the failure is routed");
        check(table.routeFailure(SUBPROB_SERVICE, ROUND, "the recourse failed", child, expected)
                  == pf_ResponseRouteResult::Accepted,
              "one decision: its echo is idempotent");
        table.markTimedOut(CHILD, pf_ResponseRetireCause::Paused);
        check(table.getRetireCause(CHILD) == pf_ResponseRetireCause::ReportedFailure,
              "one decision: the slot's cause stays ReportedFailure");
        std::string detail; long long failureMs = -1;
        check(table.reportedFailure(CHILD, detail, failureMs), "one decision: the failure is on file");
        long long waitedMs = -1;
        check(!table.reportedPause(CHILD, waitedMs), "one decision: no pause is on file beside it");
    }

    // arm() clears the cause: a retirement never outlives its round.
    {
        pf_ResponseTable table;
        table.arm(CHILD, makeExpected(ROUND));
        table.markTimedOut(CHILD, pf_ResponseRetireCause::Paused);
        table.arm(CHILD, makeExpected(ROUND + 1UL));
        check(table.getRetireCause(CHILD) == pf_ResponseRetireCause::None,
              "rearm: the next round starts with no retire cause");
        long long waitedMs = -1;
        check(!table.reportedPause(CHILD, waitedMs), "rearm: the old pause is not reported for the new round");
    }
}

// The resource collect's wait returns within ONE slice
// of the stop flag, its slot retired Stopped (never Deadline); a set flag
// begins no wait; a filled slot wins over the flag.
void testStopFlagEndsTheParkedCollect()
{
    pf_ResponseTable table;
    check(table.arm(CHILD, makeExpected(ROUND)), "armed");
    std::atomic<int> stop{0};
    pf_RawClock::time_point setAt;
    std::thread stopper([&stop, &setAt]()
    {
        pf_TestSleepFor(std::chrono::milliseconds(300));
        setAt = pf_RawClock::now();
        stop.store(1);
    });
    const pf_ResponseSlotStatus status = table.waitForChild(CHILD, std::chrono::seconds(30), &stop);
    const pf_RawClock::time_point endedAt = pf_RawClock::now();
    stopper.join();
    const long long lateMs =
        std::chrono::duration_cast<std::chrono::milliseconds>(endedAt - setAt).count();
    check(status == pf_ResponseSlotStatus::TimedOut && table.getRetireCause(CHILD) == pf_ResponseRetireCause::Stopped,
          "the stopped collect retires its slot with cause Stopped");
    check(lateMs >= 0 && lateMs <= pfStopSlice().count() + 50,
          "the collect ends within one slice (100 ms, +50 ms scheduling) of the flag, late_ms="
              + std::to_string(lateMs));

    check(table.arm(CHILD, makeExpected(ROUND + 1UL)), "re-armed");
    const pf_RawClock::time_point start = pf_RawClock::now();
    check(table.waitForChild(CHILD, std::chrono::seconds(30), &stop) == pf_ResponseSlotStatus::TimedOut
            && table.getRetireCause(CHILD) == pf_ResponseRetireCause::Stopped
            && std::chrono::duration_cast<std::chrono::milliseconds>(
                   pf_RawClock::now() - start).count() < 50,
          "a set flag retires the slot Stopped at once");

    check(table.arm(CHILD, makeExpected(ROUND + 2UL)), "re-armed again");
    int childOut = -1;
    bool echo = false;
    check(route(table, RMP_ID, RMP_SERVICE_ID, SUBPROB_ID, SUBPROB_SERVICE, ROUND + 2UL, 1.0, childOut, echo)
              == pf_ResponseRouteResult::Accepted,
          "the cut lands first");
    check(table.waitForChild(CHILD, std::chrono::seconds(30), &stop) == pf_ResponseSlotStatus::Filled,
          "a filled slot is read as filled, the flag notwithstanding");
}

//--------------------------------------------------------------------------
// THE PEER-LIVENESS PREDICATE, the resource half. The
// resource collect's wait asks the predicate each slice: true retires the
// slot PeerLost within one slice; the stop flag outranks it; a filled slot
// is read as filled; an empty predicate is the plain wait.
//--------------------------------------------------------------------------
void testPeerLostEndsTheParkedCollect()
{
    pf_ResponseTable table;
    std::atomic<int> stop(0);
    std::atomic<int> lost(0);
    const std::function<bool()> peerLost = [&lost]() { return lost.load() != 0; };

    check(table.arm(CHILD, makeExpected(ROUND)), "armed");
    pf_RawClock::time_point setAt;
    std::thread marker([&lost, &setAt]()
    {
        pf_TestSleepFor(std::chrono::milliseconds(250));
        setAt = pf_RawClock::now();
        lost.store(1);
    });
    const pf_ResponseSlotStatus status = table.waitForChild(CHILD, std::chrono::seconds(30), &stop, peerLost);
    const pf_RawClock::time_point endedAt = pf_RawClock::now();
    marker.join();
    const long long lateMs =
        std::chrono::duration_cast<std::chrono::milliseconds>(endedAt - setAt).count();
    check(status == pf_ResponseSlotStatus::TimedOut && table.getRetireCause(CHILD) == pf_ResponseRetireCause::PeerLost,
          "the collect whose child was marked lost retires its slot with cause PeerLost");
    check(lateMs >= 0 && lateMs <= pfStopSlice().count() + 50,
          "the collect ends within one slice (100 ms, +50 ms scheduling) of the mark, late_ms="
              + std::to_string(lateMs));

    // The stop flag first: both set, the cause is Stopped.
    check(table.arm(CHILD, makeExpected(ROUND + 1UL)), "re-armed");
    stop.store(1);
    check(table.waitForChild(CHILD, std::chrono::seconds(30), &stop, peerLost) == pf_ResponseSlotStatus::TimedOut
            && table.getRetireCause(CHILD) == pf_ResponseRetireCause::Stopped,
          "a set stop flag retires the slot Stopped, never PeerLost -- the set does not outrank the flag");
    stop.store(0);

    // A filled slot is read as filled, the mark notwithstanding.
    check(table.arm(CHILD, makeExpected(ROUND + 2UL)), "re-armed again");
    int childOut = -1;
    bool echo = false;
    check(route(table, RMP_ID, RMP_SERVICE_ID, SUBPROB_ID, SUBPROB_SERVICE, ROUND + 2UL, 1.0, childOut, echo)
              == pf_ResponseRouteResult::Accepted,
          "the cut lands first");
    check(table.waitForChild(CHILD, std::chrono::seconds(30), &stop, peerLost) == pf_ResponseSlotStatus::Filled,
          "a filled slot is read as filled, the mark notwithstanding");

    // An empty predicate is the old wait: a short deadline retires Deadline.
    check(table.arm(CHILD, makeExpected(ROUND + 3UL)), "re-armed once more");
    check(table.waitForChild(CHILD, std::chrono::seconds(0), &stop, std::function<bool()>()) == pf_ResponseSlotStatus::TimedOut
            && table.getRetireCause(CHILD) == pf_ResponseRetireCause::Deadline,
          "an empty predicate is the wait as it was (Deadline)");
}

} // namespace

//--------------------------------------------------------------------------
// THE CAMPAIGN. A cut echoes the campaign of the allocation it answers, and a
// slot takes only a cut of its own campaign: a master restarted at round 4 of
// a new campaign, its slot armed for "C2|1038", refuses round 4's cut of the
// campaign before it ("C1|1038") -- the ids and the round both match -- leaves
// the slot armed, counts the refusal, and takes its own campaign's cut. A cut
// that names no campaign is refused by a slot armed for one, and a slot armed
// for none takes only a cut that names none.
//--------------------------------------------------------------------------
void testAnEarlierCampaignsCutIsRefused()
{
    std::cout << "-- a cut of another campaign is refused and counted\n";
    pf_ResponseTable table;
    pf_ExpectedReply armed = makeExpected(ROUND);
    armed.submission = "C2|1038";
    table.arm(CHILD, armed);
    const auto routeCampaign = [&table](const std::string& campaign, double rhs)
    {
        pf_CutPayload payload = makePayload(rhs);
        payload.campaign = campaign;
        int child = -1;
        bool echo = false;
        pf_ExpectedReply expectedOut;
        return table.routeResponse(RMP_ID, RMP_SERVICE_ID, SUBPROB_ID, SUBPROB_SERVICE, ROUND, 0ULL, payload, true, 1.5,
                                   child, expectedOut, echo);
    };
    const pf_ResponseRouteResult earlier = routeCampaign("C1|1038", 1.0);
    check(earlier == pf_ResponseRouteResult::ForeignSubmission,
          std::string("the earlier campaign's cut at the same round: ForeignSubmission (got ")
              + pf_ResponseRouteReasonText(earlier) + ")");
    check(table.getStatus(CHILD) == pf_ResponseSlotStatus::Armed, "the slot is left armed");
    const pf_ResponseRouteResult none = routeCampaign("", 1.0);
    check(none == pf_ResponseRouteResult::ForeignSubmission, "a cut that names no campaign is refused too");
    check(table.foreignSubmissions() == 2ULL, "both refusals are counted");
    const pf_ResponseRouteResult own = routeCampaign("C2|1038", 2.0);
    check(own == pf_ResponseRouteResult::Accepted, "the slot's own campaign's cut is accepted");
    pf_CutPayload payload;
    bool feasible = false;
    double quality = 0.0;
    check(table.getResponse(CHILD, payload, feasible, quality) && payload.cut.rhs == 2.0,
          "the cut taken is its own campaign's");
    check(std::string(pf_ResponseRouteReasonText(pf_ResponseRouteResult::ForeignSubmission)) == "foreign submission",
          "its record names a foreign submission, as the price path's does");

    // the wire: an allocation and a cut carry the campaign, and one written without it reads back without it
    pf_AllocationPayload allocation;
    allocation.values.push_back({ "y1", 1.0 });
    allocation.campaign = "C2|1038";
    pf_AllocationPayload readAllocation;
    check(pf_AllocationPayload::parse(allocation.serialize(), readAllocation) && readAllocation.campaign == "C2|1038",
          "an allocation's campaign survives the wire");
    pf_CutPayload cut = makePayload(1.0);
    cut.campaign = "C2|1038";
    pf_CutPayload readCut;
    check(pf_CutPayload::parse(cut.serialize(), readCut) && readCut.campaign == "C2|1038",
          "a cut's campaign survives the wire");
    pf_AllocationPayload plain;
    plain.values.push_back({ "y1", 1.0 });
    check(plain.serialize().find("campaign") == std::string::npos,
          "an allocation with no campaign is written without the field");
}

int main()
{
    std::cout << "pf_ResponseTable_Tests -- exact-round matching and the five route results\n";

    testAnEarlierCampaignsCutIsRefused();

    testExactRoundAccepted();
    testStaleRoundRejected();
    testNoOutstandingRequest();
    testCorrelationMismatch();
    testDuplicateResponse();
    testReservedEchoNeverRejects();
    testClearEndsTheRound();
    testMarkTimedOut();
    testFailureRoutesLikeACut();
    testPauseRetiresTheSlotAsPaused();
    testAbandonReleasesTheParkedWait();
    testStopFlagEndsTheParkedCollect();
    testPeerLostEndsTheParkedCollect();

    std::cout << "----\n";
    if (g_Failures != 0)
    {
        std::cout << "FAIL  pf_ResponseTable_Tests: " << g_Failures
                  << " of " << g_Checks << " check(s) failed\n";
        return EXIT_FAILURE;
    }
    std::cout << "PASS  pf_ResponseTable_Tests: " << g_Checks << " check(s)\n";
    return EXIT_SUCCESS;
}
