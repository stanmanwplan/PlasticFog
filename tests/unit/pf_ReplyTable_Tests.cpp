//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// Unit tests for pf_ReplyTable's routing decision, and in particular for the
// RESERVED searchNodeId echo contract of the wire rename
// (docs/design/wire_rename_and_reservation.md, section d).
//
// The reservation's whole safety argument is that it CANNOT create a new
// failure mode while the field is constant 0. That is a claim about the
// routing decision, so it is asserted here rather than inferred:
//
//   1. A reply whose searchNodeId does not echo the request's is ACCEPTED.
//      The mismatch is reported through the out-parameter so the listener can
//      log it, and the returned pf_ReplyRouteResult is unchanged.
//   2. The mismatch flag does not rescue a reply that is bad for a real
//      reason, and a matching echo does not mask one either -- the four
//      genuine rejection reasons behave identically whichever way the
//      reserved field goes.
//
// The baseline routing cases are covered too, because "accepted anyway" only
// means something against a table that is otherwise known to reject.
//
// pf_ReplyTable depends on the standard library alone -- no OpenDDS, no
// COIN-OR -- so this runs on every configure like the failure-policy table.

#include "tests/unit/pf_TestSleep.h"
#include "pf_Clock.h"
#include "pf_ConfirmTogether.h"
#include "pf_ReplyTable.h"

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

namespace
{

int g_Checks = 0;

void check(bool condition, const char* what)
{
    g_Checks++;
    if (!condition)
    {
        std::cerr << "FAIL: " << what << "\n";
        std::abort();
    }
}

// The correlation quadruple used throughout. Any single field differing from
// these is a correlation mismatch.
const unsigned long long kRmpId = 7ULL;
const unsigned long long kRmpServiceId = 1038ULL;
const unsigned long long kSubprobId = 21ULL;
const unsigned long long kSubprobServiceId = 10048ULL;
const unsigned long      kIterCount = 4UL;
const int                kBlock = 1;

pf_ExpectedReply makeExpected(unsigned long long searchNodeId)
{
    pf_ExpectedReply expected;
    expected.rmpId = kRmpId;
    expected.rmpServiceId = kRmpServiceId;
    expected.subprobId = kSubprobId;
    expected.subprobServiceId = kSubprobServiceId;
    expected.iterCount = kIterCount;
    expected.searchNodeId = searchNodeId;
    expected.armed = true;
    return expected;
}

pfVar_ns::subprobSolutionVars makeSolution(double value)
{
    pfVar_ns::subprobSolutionVars solution;
    pfVar_ns::var aVar;
    aVar.id = 1ULL;
    aVar.type = pfVar_ns::varType::REAL;
    aVar.value.realValue = value;
    solution.varValues.push_back(aVar);
    return solution;
}

// One routing attempt against a freshly armed table, so each case is
// independent of the ones before it.
struct RouteOutcome
{
    pf_ReplyRouteResult result;
    int block;
    pf_ExpectedReply expected;
    bool searchNodeMismatch;
};

RouteOutcome routeOnce(
    pf_ReplyTable& table,
    unsigned long long rmpId,
    unsigned long long rmpServiceId,
    unsigned long long subprobId,
    unsigned long long subprobServiceId,
    unsigned long iterCount,
    unsigned long long searchNodeId)
{
    RouteOutcome outcome;
    outcome.block = -1;
    outcome.searchNodeMismatch = false;
    outcome.result = table.routeReply(
        rmpId,
        rmpServiceId,
        subprobId,
        subprobServiceId,
        iterCount,
        searchNodeId,
        makeSolution(1.5),
        outcome.block,
        outcome.expected,
        outcome.searchNodeMismatch);
    return outcome;
}

// -------------------------------------------------- the release

// A wait parked on an Armed slot returns at once when the parent's terminal
// abandons the campaign; abandonAll() names the child it is owed by and
// leaves a Filled slot alone.
void testAbandonReleasesTheParkedWait()
{
    pf_ReplyTable table;
    table.arm(kBlock, makeExpected(0ULL));
    pf_ExpectedReply other = makeExpected(0ULL);
    other.subprobServiceId = 10058ULL;
    table.arm(kBlock + 1, other);
    const RouteOutcome filled = routeOnce(
        table, kRmpId, kRmpServiceId, kSubprobId, 10058ULL, kIterCount, 0ULL);
    check(filled.result == pf_ReplyRouteResult::Accepted, "the second child answers first");

    std::vector<unsigned long long> owed;
    std::thread releaser([&table, &owed]()
    {
        pf_TestSleepFor(std::chrono::milliseconds(100));
        owed = table.abandonAll();
    });
    const pf_RawClock::time_point start = pf_RawClock::now();
    const pf_ReplySlotStatus status = table.waitForBlock(kBlock, std::chrono::seconds(30));
    const long long waitedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
        pf_RawClock::now() - start).count();
    releaser.join();

    check(status == pf_ReplySlotStatus::TimedOut, "the released wait returns its slot retired");
    check(waitedMs < 5000, "the wait returns at the abandon, not at its 30 s deadline");
    check(owed.size() == 1U && owed[0] == kSubprobServiceId,
          "abandonAll() names only the child still owed an answer");
    check(table.getStatus(kBlock + 1) == pf_ReplySlotStatus::Filled,
          "an answered slot is left as it is");
    check(table.abandonAll().empty(), "a second release finds nothing owed");
}

// -------------------------------------------------- baseline routing

void testAcceptsAMatchingReply()
{
    pf_ReplyTable table;
    table.arm(kBlock, makeExpected(0ULL));

    const RouteOutcome outcome = routeOnce(
        table, kRmpId, kRmpServiceId, kSubprobId, kSubprobServiceId, kIterCount, 0ULL);

    check(outcome.result == pf_ReplyRouteResult::Accepted,
        "a fully matching reply is accepted");
    check(outcome.block == kBlock, "the accepted reply routes to its armed block");
    check(!outcome.searchNodeMismatch, "an echoed searchNodeId reports no mismatch");
    check(table.getStatus(kBlock) == pf_ReplySlotStatus::Filled,
        "the slot is Filled after acceptance");

    pfVar_ns::subprobSolutionVars out;
    check(table.getSubprobSolution(kBlock, out), "a Filled slot yields its solution");
    check(out.varValues.size() == 1, "the routed solution is the one that was copied in");
}

void testRejectsTheFourGenuineReasons()
{
    {
        pf_ReplyTable table;
        const RouteOutcome outcome = routeOnce(
            table, kRmpId, kRmpServiceId, kSubprobId, kSubprobServiceId, kIterCount, 0ULL);
        check(outcome.result == pf_ReplyRouteResult::NoOutstandingRequest,
            "an unarmed table has no outstanding request");
    }
    {
        pf_ReplyTable table;
        table.arm(kBlock, makeExpected(0ULL));
        const RouteOutcome outcome = routeOnce(
            table, kRmpId + 1ULL, kRmpServiceId, kSubprobId, kSubprobServiceId, kIterCount, 0ULL);
        check(outcome.result == pf_ReplyRouteResult::CorrelationMismatch,
            "a wrong rmpId is a correlation mismatch");
    }
    {
        pf_ReplyTable table;
        table.arm(kBlock, makeExpected(0ULL));
        const RouteOutcome outcome = routeOnce(
            table, kRmpId, kRmpServiceId, kSubprobId, kSubprobServiceId, kIterCount + 1UL, 0ULL);
        check(outcome.result == pf_ReplyRouteResult::IterationMismatch,
            "a wrong iterCount is an iteration mismatch");
    }
    {
        pf_ReplyTable table;
        table.arm(kBlock, makeExpected(0ULL));
        routeOnce(table, kRmpId, kRmpServiceId, kSubprobId, kSubprobServiceId, kIterCount, 0ULL);
        const RouteOutcome second = routeOnce(
            table, kRmpId, kRmpServiceId, kSubprobId, kSubprobServiceId, kIterCount, 0ULL);
        check(second.result == pf_ReplyRouteResult::DuplicateReply,
            "a second reply to a Filled slot is a duplicate");
    }
}

// ------------------------------------- the reserved searchNodeId contract

void testEchoMismatchWarnsButDoesNotReject()
{
    // THE CASE THE RESERVATION EXISTS FOR. The request carried 0, as every
    // request does in this release; the reply comes back with something else,
    // which can only happen if a peer is out of contract. The reply must still
    // be ACCEPTED, and the mismatch must be visible to the caller so it can be
    // logged.
    pf_ReplyTable table;
    table.arm(kBlock, makeExpected(0ULL));

    const RouteOutcome outcome = routeOnce(
        table, kRmpId, kRmpServiceId, kSubprobId, kSubprobServiceId, kIterCount, 99ULL);

    check(outcome.result == pf_ReplyRouteResult::Accepted,
        "a searchNodeId echo mismatch is NOT a rejection reason");
    check(outcome.searchNodeMismatch,
        "a searchNodeId echo mismatch is reported to the caller");
    check(outcome.block == kBlock,
        "the mismatching-but-accepted reply still routes to its block");
    check(table.getStatus(kBlock) == pf_ReplySlotStatus::Filled,
        "the slot is Filled even though the reserved echo did not match");

    pfVar_ns::subprobSolutionVars out;
    check(table.getSubprobSolution(kBlock, out),
        "the solution from a mismatching-echo reply is still delivered");
    check(out.varValues.size() == 1,
        "the delivered payload is intact");

    // The mismatch is a pure report: it did not change the reason text a
    // rejection would have produced, because there is no rejection.
    check(pf_ReplyRouteReasonText(outcome.result)[0] == '\0',
        "an accepted reply has no rejection reason text");
}

void testEchoMismatchDoesNotRescueABadReply()
{
    // The flag must not become a back door. A reply that is bad for a real
    // reason stays bad whatever the reserved field says, and the reported
    // mismatch is independent of the rejection.
    pf_ReplyTable table;
    table.arm(kBlock, makeExpected(0ULL));

    const RouteOutcome outcome = routeOnce(
        table, kRmpId, kRmpServiceId, kSubprobId, kSubprobServiceId, kIterCount + 1UL, 99ULL);

    check(outcome.result == pf_ReplyRouteResult::IterationMismatch,
        "a stale reply is still rejected when the reserved echo also differs");
    check(outcome.searchNodeMismatch,
        "the reserved mismatch is reported alongside a genuine rejection");
    check(table.getStatus(kBlock) == pf_ReplySlotStatus::Armed,
        "a rejected reply leaves the slot armed");
}

void testMatchingEchoDoesNotMaskABadReply()
{
    // The mirror of the case above: a correct echo must not make a bad reply
    // look good either. This is what pins the reserved field as inert in BOTH
    // directions.
    pf_ReplyTable table;
    table.arm(kBlock, makeExpected(0ULL));

    const RouteOutcome outcome = routeOnce(
        table, kRmpId, kRmpServiceId + 1ULL, kSubprobId, kSubprobServiceId, kIterCount, 0ULL);

    check(outcome.result == pf_ReplyRouteResult::CorrelationMismatch,
        "a correct reserved echo does not rescue a correlation mismatch");
    check(!outcome.searchNodeMismatch,
        "a correct reserved echo reports no mismatch even on a rejected reply");
}

void testNonZeroReservationRoundTrips()
{
    // The reservation is defined as "replies must echo the request's value",
    // not "the value must be 0". When the field goes live the routing must
    // already agree with a non-zero request, so that is asserted here while it
    // is cheap.
    pf_ReplyTable table;
    table.arm(kBlock, makeExpected(4242ULL));

    const RouteOutcome matching = routeOnce(
        table, kRmpId, kRmpServiceId, kSubprobId, kSubprobServiceId, kIterCount, 4242ULL);
    check(matching.result == pf_ReplyRouteResult::Accepted,
        "a non-zero reservation that is echoed correctly is accepted");
    check(!matching.searchNodeMismatch,
        "a correctly echoed non-zero reservation reports no mismatch");

    pf_ReplyTable other;
    other.arm(kBlock, makeExpected(4242ULL));
    const RouteOutcome zeroed = routeOnce(
        other, kRmpId, kRmpServiceId, kSubprobId, kSubprobServiceId, kIterCount, 0ULL);
    check(zeroed.result == pf_ReplyRouteResult::Accepted,
        "a reply that drops a non-zero reservation to 0 is still accepted");
    check(zeroed.searchNodeMismatch,
        "a reply that drops a non-zero reservation to 0 reports the mismatch");
}

// -------------------------------------------------- reported failures

// A child-reported solver failure (PF_SERVICE_STATUS solver.invalid_result)
// is routed LIKE A COLUMN: by service, then by the iteration it answers. The
// whole safety argument of the routing is that a STALE failure record -- a prior
// round's, a prior campaign's, or an old leaf's constant 0 -- can never open a
// gate or retire a slot, so that is asserted case by case against a REAL
// stale record here, and the read-only twin matchesOutstanding() is checked
// to agree with routeFailure() on every row.

pf_ExpectedReply makeExpectedAt(unsigned long iterCount)
{
    pf_ExpectedReply expected = makeExpected(0ULL);
    expected.iterCount = iterCount;
    return expected;
}

struct FailureOutcome
{
    pf_ReplyRouteResult result;
    int block;
    unsigned long expectedIter;
};

FailureOutcome routeFailureOnce(
    pf_ReplyTable& table, unsigned long long subprobServiceId, unsigned long iterCount)
{
    FailureOutcome outcome;
    outcome.block = -1;
    outcome.expectedIter = 0UL;
    outcome.result = table.routeFailure(
        subprobServiceId, iterCount, outcome.block, outcome.expectedIter);
    return outcome;
}

bool matchesOnce(
    const pf_ReplyTable& table, unsigned long long subprobServiceId, unsigned long iterCount)
{
    int block = -1;
    return table.matchesOutstanding(subprobServiceId, iterCount, block);
}

void testFailureRoutesLikeAColumn()
{
    const unsigned long kArmedIter = 7UL;

    // --- stale iteration (a PRIOR round's failure): rejected, slot untouched,
    // gate closed. This is THE guard.
    {
        pf_ReplyTable table;
        table.arm(kBlock, makeExpectedAt(kArmedIter));

        check(!matchesOnce(table, kSubprobServiceId, kArmedIter - 1UL),
            "matchesOutstanding rejects a prior iteration's failure");

        const FailureOutcome stale = routeFailureOnce(table, kSubprobServiceId, kArmedIter - 1UL);
        check(stale.result == pf_ReplyRouteResult::IterationMismatch,
            "a failure stamped with a PRIOR iteration is an IterationMismatch");
        check(stale.block == kBlock, "the rejected stale failure still names its block for the log");
        check(stale.expectedIter == kArmedIter, "the rejected stale failure reports the expected iteration");
        check(table.getStatus(kBlock) == pf_ReplySlotStatus::Armed,
            "a stale failure leaves the slot Armed");

        // The gate stayed closed: a short wait times out rather than returning at once.
        const pf_RawClock::time_point before = pf_RawClock::now();
        const pf_ReplySlotStatus waited = table.waitForBlock(kBlock, std::chrono::seconds(1));
        const std::chrono::milliseconds elapsed =
            std::chrono::duration_cast<std::chrono::milliseconds>(
                pf_RawClock::now() - before);
        check(waited == pf_ReplySlotStatus::TimedOut,
            "after a stale failure the wait still runs to its deadline");
        check(elapsed.count() >= 900, "the gate stayed closed across the whole wait");
    }

    // --- iterCount = 0 (an OLD leaf binary that never stamps the request):
    // rejected exactly as any other mismatch; nothing changes.
    {
        pf_ReplyTable table;
        table.arm(kBlock, makeExpectedAt(kArmedIter));

        check(!matchesOnce(table, kSubprobServiceId, 0UL),
            "matchesOutstanding rejects an old leaf's iterCount=0");
        const FailureOutcome zero = routeFailureOnce(table, kSubprobServiceId, 0UL);
        check(zero.result == pf_ReplyRouteResult::IterationMismatch,
            "a failure stamped iterCount=0 is an IterationMismatch (old-leaf case)");
        check(table.getStatus(kBlock) == pf_ReplySlotStatus::Armed,
            "an iterCount=0 failure leaves the slot Armed");
    }

    // --- a service that is not my child: no slot, nothing to touch.
    {
        pf_ReplyTable table;
        table.arm(kBlock, makeExpectedAt(kArmedIter));

        check(!matchesOnce(table, kSubprobServiceId + 1ULL, kArmedIter),
            "matchesOutstanding finds no slot for a stranger");
        const FailureOutcome stranger = routeFailureOnce(table, kSubprobServiceId + 1ULL, kArmedIter);
        check(stranger.result == pf_ReplyRouteResult::NoOutstandingRequest,
            "a failure from a service with no slot is NoOutstandingRequest");
        check(stranger.block == -1, "a stranger's failure names no block");
        check(table.getStatus(kBlock) == pf_ReplySlotStatus::Armed,
            "a stranger's failure leaves every slot Armed");
    }

    // --- an unarmed table: no outstanding request.
    {
        pf_ReplyTable table;
        check(!matchesOnce(table, kSubprobServiceId, kArmedIter),
            "matchesOutstanding is false on an empty table");
        const FailureOutcome none = routeFailureOnce(table, kSubprobServiceId, kArmedIter);
        check(none.result == pf_ReplyRouteResult::NoOutstandingRequest,
            "a failure against an unarmed table is NoOutstandingRequest");
    }

    // --- the matching case: accepted, slot retired, gate open at once.
    {
        pf_ReplyTable table;
        table.arm(kBlock, makeExpectedAt(kArmedIter));

        check(matchesOnce(table, kSubprobServiceId, kArmedIter),
            "matchesOutstanding accepts the armed iteration");
        const FailureOutcome accepted = routeFailureOnce(table, kSubprobServiceId, kArmedIter);
        check(accepted.result == pf_ReplyRouteResult::Accepted,
            "a failure stamped with the armed iteration is Accepted");
        check(accepted.block == kBlock, "the accepted failure routes to its armed block");
        check(table.getStatus(kBlock) == pf_ReplySlotStatus::TimedOut,
            "an accepted failure retires the slot as TimedOut");

        const pf_RawClock::time_point before = pf_RawClock::now();
        const pf_ReplySlotStatus waited = table.waitForBlock(kBlock, std::chrono::seconds(5));
        const std::chrono::milliseconds elapsed =
            std::chrono::duration_cast<std::chrono::milliseconds>(
                pf_RawClock::now() - before);
        check(waited == pf_ReplySlotStatus::TimedOut,
            "the released wait reports TimedOut, as the Paused precedent does");
        check(elapsed.count() < 1000, "the released wait returns at once, not at the deadline");

        pfVar_ns::subprobSolutionVars out;
        check(!table.getSubprobSolution(kBlock, out), "a retired slot yields no solution");

        // --- Accepted-idempotent: the same failure again (or a late one for
        // THIS iteration after the deadline fired) is still a match, still
        // Accepted, and changes nothing.
        check(matchesOnce(table, kSubprobServiceId, kArmedIter),
            "matchesOutstanding still accepts THIS iteration on a TimedOut slot (late-but-current)");
        const FailureOutcome again = routeFailureOnce(table, kSubprobServiceId, kArmedIter);
        check(again.result == pf_ReplyRouteResult::Accepted,
            "a second failure for the same iteration is Accepted-idempotent");
        check(table.getStatus(kBlock) == pf_ReplySlotStatus::TimedOut,
            "the idempotent accept leaves the slot TimedOut");

        // A stale record against the retired slot is STILL rejected.
        const FailureOutcome staleLate = routeFailureOnce(table, kSubprobServiceId, kArmedIter - 1UL);
        check(staleLate.result == pf_ReplyRouteResult::IterationMismatch,
            "a stale failure is rejected against a TimedOut slot too");
        check(!matchesOnce(table, kSubprobServiceId, kArmedIter - 1UL),
            "matchesOutstanding rejects a stale failure against a TimedOut slot too");
    }

    // --- late-but-current after the DEADLINE fired first: the slot timed out
    // in waitForBlock(), then the failure for that same iteration arrives.
    {
        pf_ReplyTable table;
        table.arm(kBlock, makeExpectedAt(kArmedIter));
        const pf_ReplySlotStatus waited = table.waitForBlock(kBlock, std::chrono::seconds(0));
        check(waited == pf_ReplySlotStatus::TimedOut, "a zero deadline times the slot out");

        check(matchesOnce(table, kSubprobServiceId, kArmedIter),
            "a failure for THIS iteration arriving after the deadline still matches");
        const FailureOutcome late = routeFailureOnce(table, kSubprobServiceId, kArmedIter);
        check(late.result == pf_ReplyRouteResult::Accepted,
            "a failure for THIS iteration arriving after the deadline is Accepted");
        check(table.getStatus(kBlock) == pf_ReplySlotStatus::TimedOut,
            "the late-but-current accept leaves the slot TimedOut");
        check(table.millisecondsSinceArmed(kBlock) >= 0,
            "an armed slot reports a measured age");
        check(table.millisecondsSinceArmed(kBlock + 1) == -1,
            "a block with no slot reports -1, never a fabricated wait");
    }

    // --- a column already Filled the slot: the failure is the duplicate; the
    // Filled slot and its solution are KEPT.
    {
        pf_ReplyTable table;
        table.arm(kBlock, makeExpectedAt(kArmedIter));
        const RouteOutcome column = routeOnce(
            table, kRmpId, kRmpServiceId, kSubprobId, kSubprobServiceId, kArmedIter, 0ULL);
        check(column.result == pf_ReplyRouteResult::Accepted, "the column fills the slot first");

        check(!matchesOnce(table, kSubprobServiceId, kArmedIter),
            "matchesOutstanding is false once a column has answered");
        const FailureOutcome dup = routeFailureOnce(table, kSubprobServiceId, kArmedIter);
        check(dup.result == pf_ReplyRouteResult::DuplicateReply,
            "a failure after a column for the same request is a DuplicateReply");
        check(table.getStatus(kBlock) == pf_ReplySlotStatus::Filled,
            "the Filled slot is NOT overwritten by a late failure");
        pfVar_ns::subprobSolutionVars out;
        check(table.getSubprobSolution(kBlock, out) && out.varValues.size() == 1,
            "the column's solution survives the late failure");
    }

    // --- re-armed for the next round: the previous round's failure is stale
    // against the new expectation, and only the new iteration is accepted.
    {
        pf_ReplyTable table;
        table.arm(kBlock, makeExpectedAt(kArmedIter));
        table.arm(kBlock, makeExpectedAt(kArmedIter + 1UL));

        check(routeFailureOnce(table, kSubprobServiceId, kArmedIter).result
                == pf_ReplyRouteResult::IterationMismatch,
            "after re-arming, the previous iteration's failure is stale");
        check(table.getStatus(kBlock) == pf_ReplySlotStatus::Armed,
            "the re-armed slot is untouched by the previous iteration's failure");
        check(routeFailureOnce(table, kSubprobServiceId, kArmedIter + 1UL).result
                == pf_ReplyRouteResult::Accepted,
            "after re-arming, only the new iteration's failure is accepted");
    }

    // --- clear() ends the round: nothing routes afterwards.
    {
        pf_ReplyTable table;
        table.arm(kBlock, makeExpectedAt(kArmedIter));
        table.clear();
        check(routeFailureOnce(table, kSubprobServiceId, kArmedIter).result
                == pf_ReplyRouteResult::NoOutstandingRequest,
            "after clear() a failure finds no outstanding request");
        check(!matchesOnce(table, kSubprobServiceId, kArmedIter),
            "after clear() matchesOutstanding is false");
    }
}

//==========================================================================
// THE PER-SLOT RETIRE CAUSE (U1-U3).
//
// waitForBlock() answers TimedOut for a deadline that expired, for a child that
// reported a pause and for a child that reported a solver failure, so the word
// the caller could put in a failure record would be the same in all three cases.
// pf_ReplyRetireCause is what lets a certify rider left unanswered name WHICH
// silence it observed, and these are the three claims the arm depends on:
//
//   U1  a deadline that expires records Deadline.
//   U2  a routed failure for THIS iteration records ReportedFailure, and a
//       failure for any other iteration records nothing at all.
//   U3  markTimedOut() records the cause its caller names, a Filled slot is
//       never given one -- and the idempotent TimedOut -> Accepted return in
//       routeFailure() does NOT relabel a deadline that already expired.
//==========================================================================

void testRetireCauseIsTheDeadline()
{
    const unsigned long kArmedIter = 11UL;

    // A fresh slot has no cause, and neither has a block with no slot at all.
    {
        pf_ReplyTable table;
        check(table.getRetireCause(kBlock) == pf_ReplyRetireCause::None,
            "a block with no slot reports no retire cause");
        table.arm(kBlock, makeExpectedAt(kArmedIter));
        check(table.getRetireCause(kBlock) == pf_ReplyRetireCause::None,
            "an ARMED slot has no retire cause -- it has not been retired");
    }

    // The deadline expires: TimedOut, and the cause is the deadline.
    {
        pf_ReplyTable table;
        table.arm(kBlock, makeExpectedAt(kArmedIter));
        check(table.waitForBlock(kBlock, std::chrono::seconds(0)) ==
                pf_ReplySlotStatus::TimedOut,
            "a zero deadline times the slot out");
        check(table.getRetireCause(kBlock) == pf_ReplyRetireCause::Deadline,
            "a slot retired by its own deadline reports Deadline");
    }

    // A FILLED slot is never retired, so it never carries a cause.
    {
        pf_ReplyTable table;
        table.arm(kBlock, makeExpectedAt(kArmedIter));
        const RouteOutcome column = routeOnce(
            table, kRmpId, kRmpServiceId, kSubprobId, kSubprobServiceId, kArmedIter, 0ULL);
        check(column.result == pf_ReplyRouteResult::Accepted, "the column fills the slot");
        check(table.waitForBlock(kBlock, std::chrono::seconds(0)) ==
                pf_ReplySlotStatus::Filled,
            "the filled slot is not timed out by a zero wait");
        check(table.getRetireCause(kBlock) == pf_ReplyRetireCause::None,
            "a FILLED slot carries no retire cause");
    }

    // arm() CLEARS it: a cause never outlives the request it describes.
    {
        pf_ReplyTable table;
        table.arm(kBlock, makeExpectedAt(kArmedIter));
        (void)table.waitForBlock(kBlock, std::chrono::seconds(0));
        check(table.getRetireCause(kBlock) == pf_ReplyRetireCause::Deadline,
            "the first round's slot expired");
        table.arm(kBlock, makeExpectedAt(kArmedIter + 1UL));
        check(table.getRetireCause(kBlock) == pf_ReplyRetireCause::None,
            "re-arming CLEARS the previous round's retire cause");
    }
}

void testRetireCauseIsTheReportedFailure()
{
    const unsigned long kArmedIter = 13UL;

    // A failure for THIS iteration retires the slot and names itself.
    {
        pf_ReplyTable table;
        table.arm(kBlock, makeExpectedAt(kArmedIter));
        check(routeFailureOnce(table, kSubprobServiceId, kArmedIter).result ==
                pf_ReplyRouteResult::Accepted,
            "the failure for the armed iteration is Accepted");
        check(table.getStatus(kBlock) == pf_ReplySlotStatus::TimedOut,
            "the accepted failure retires the slot");
        check(table.getRetireCause(kBlock) == pf_ReplyRetireCause::ReportedFailure,
            "a slot retired by a child's own failure reports ReportedFailure");
    }

    // A failure for any OTHER iteration is stale: the slot is untouched and no
    // cause is recorded, because nothing is retired.
    {
        pf_ReplyTable table;
        table.arm(kBlock, makeExpectedAt(kArmedIter));
        check(routeFailureOnce(table, kSubprobServiceId, kArmedIter - 1UL).result ==
                pf_ReplyRouteResult::IterationMismatch,
            "a failure for a prior iteration is stale");
        check(table.getStatus(kBlock) == pf_ReplySlotStatus::Armed,
            "the stale failure leaves the slot Armed");
        check(table.getRetireCause(kBlock) == pf_ReplyRetireCause::None,
            "a STALE failure records no retire cause -- it retired nothing");
    }

    // A failure from a service this table does not index finds no slot at all.
    {
        pf_ReplyTable table;
        table.arm(kBlock, makeExpectedAt(kArmedIter));
        check(routeFailureOnce(table, kSubprobServiceId + 1ULL, kArmedIter).result ==
                pf_ReplyRouteResult::NoOutstandingRequest,
            "a failure from a stranger finds no outstanding request");
        check(table.getRetireCause(kBlock) == pf_ReplyRetireCause::None,
            "a stranger's failure records no cause against my block");
    }
}

void testRetireCauseIsWhatTheCallerNamed()
{
    const unsigned long kArmedIter = 17UL;

    // markTimedOut() defaults to Deadline, so every inherited call site keeps
    // meaning exactly what it meant.
    {
        pf_ReplyTable table;
        table.arm(kBlock, makeExpectedAt(kArmedIter));
        table.markTimedOut(kBlock);
        check(table.getRetireCause(kBlock) == pf_ReplyRetireCause::Deadline,
            "markTimedOut() with no cause named reports Deadline");
    }

    // A pause and a write failure are the two the callers name.
    {
        pf_ReplyTable table;
        table.arm(kBlock, makeExpectedAt(kArmedIter));
        table.markTimedOut(kBlock, pf_ReplyRetireCause::Paused);
        check(table.getStatus(kBlock) == pf_ReplySlotStatus::TimedOut,
            "a paused child retires the slot");
        check(table.getRetireCause(kBlock) == pf_ReplyRetireCause::Paused,
            "markTimedOut(Paused) reports Paused");
    }
    {
        pf_ReplyTable table;
        table.arm(kBlock, makeExpectedAt(kArmedIter));
        table.markTimedOut(kBlock, pf_ReplyRetireCause::WriteFailed);
        check(table.getRetireCause(kBlock) == pf_ReplyRetireCause::WriteFailed,
            "markTimedOut(WriteFailed) reports WriteFailed");
    }

    // A FILLED slot is not retired by markTimedOut, and is given no cause.
    {
        pf_ReplyTable table;
        table.arm(kBlock, makeExpectedAt(kArmedIter));
        const RouteOutcome column = routeOnce(
            table, kRmpId, kRmpServiceId, kSubprobId, kSubprobServiceId, kArmedIter, 0ULL);
        check(column.result == pf_ReplyRouteResult::Accepted, "the column fills the slot");
        table.markTimedOut(kBlock, pf_ReplyRetireCause::Paused);
        check(table.getStatus(kBlock) == pf_ReplySlotStatus::Filled,
            "markTimedOut refuses to touch a Filled slot");
        check(table.getRetireCause(kBlock) == pf_ReplyRetireCause::None,
            "and it gives a Filled slot no cause either");
    }

    // THE RISK CASE. routeFailure()'s TimedOut -> Accepted return is the
    // idempotent already-retired path. It must NOT relabel a deadline that had
    // already expired as a reported failure: the caller observed a deadline.
    {
        pf_ReplyTable table;
        table.arm(kBlock, makeExpectedAt(kArmedIter));
        check(table.waitForBlock(kBlock, std::chrono::seconds(0)) ==
                pf_ReplySlotStatus::TimedOut,
            "the deadline expires first");
        check(table.getRetireCause(kBlock) == pf_ReplyRetireCause::Deadline,
            "the cause is the deadline");
        check(routeFailureOnce(table, kSubprobServiceId, kArmedIter).result ==
                pf_ReplyRouteResult::Accepted,
            "a late failure for THIS iteration is Accepted-idempotent");
        check(table.getRetireCause(kBlock) == pf_ReplyRetireCause::Deadline,
            "the idempotent accept does NOT overwrite Deadline with ReportedFailure");
    }

    // And the mirror: a write failure already recorded is not relabelled either.
    {
        pf_ReplyTable table;
        table.arm(kBlock, makeExpectedAt(kArmedIter));
        table.markTimedOut(kBlock, pf_ReplyRetireCause::WriteFailed);
        check(routeFailureOnce(table, kSubprobServiceId, kArmedIter).result ==
                pf_ReplyRouteResult::Accepted,
            "a failure against an already-retired slot is Accepted-idempotent");
        check(table.getRetireCause(kBlock) == pf_ReplyRetireCause::WriteFailed,
            "the idempotent accept leaves WriteFailed alone");
    }
}

// B6(a). THE ECHO GUARD.
//
// THE MEASUREMENT THIS ASSERTS, made on tests/fixtures/lr/local_fail's
// remote_infeasible document under PF_SUBPROB_POLICY_10058=abort: ONE leaf
// failure, and rmp.err carries THREE
//
//   phase=reply; block=1; subproblem_service_id=10058; iteration=2;
//   outcome=reported_failure_routed
//
// lines, byte for byte identical, all on the DDS thread, interleaved with the
// DIP thread's recordNoSolution() and recordAbortEscalation(). The first is
// the leaf's own record -- the one that released the pricing wait. The other
// two are the master's own republications of it coming back off the broadcast
// channel: both carry originServiceId = THE CHILD, which is precisely why
// pf_Child_Status_Listener's `origin != me` loop guard does not catch them.
//
// WHY THIS IS THE LEVEL IT IS ASSERTED AT. The dispatch itself lives in
// pf_RmpService_Solver_Manager::onChildStatusArrived(), and that translation
// unit reaches the generated OpenDDS wire types; pf_ReplyTable_Tests links
// pf_ReplyTable.cpp and the standard library and nothing else, by design
// (CMakeLists.txt). So the hook's ONE
// line is read in review and the DECISION behind it -- which arrivals are
// admitted and which are not -- is asserted here, against the exact key
// sequence the run above produced.
void testEchoGuardAdmitsOneArrivalPerDecision()
{
    const unsigned long long kChild = 10058ULL;
    const unsigned long kIteration = 2UL;
    const std::string kFailure = "solver.invalid_result";

    // The measured sequence: the leaf's record, then recordNoSolution()'s
    // republication, then recordAbortEscalation()'s. Three arrivals, one
    // routing.
    {
        pf_StatusEchoGuard guard;
        check(guard.admit(kChild, kIteration, kFailure),
            "the leaf's own failure record is routed");
        check(!guard.admit(kChild, kIteration, kFailure),
            "recordNoSolution()'s echo of it is not");
        check(!guard.admit(kChild, kIteration, kFailure),
            "recordAbortEscalation()'s echo of it is not either");
        check(guard.size() == 1U, "one decision was taken, not three");
    }

    // Every component of the triple is load-bearing: a different child, a
    // different iteration and a different cause are all different decisions
    // and all still route.
    {
        pf_StatusEchoGuard guard;
        check(guard.admit(kChild, kIteration, kFailure), "the first decision");
        check(guard.admit(kChild + 1ULL, kIteration, kFailure),
            "a sibling's failure at the same iteration is its own decision");
        check(guard.admit(kChild, kIteration + 1UL, kFailure),
            "the same child's failure at the NEXT iteration is its own decision");
        check(guard.admit(kChild, kIteration, "subproblem.paused"),
            "a different cause for the same child and iteration is its own decision");
        check(guard.size() == 4U, "four decisions");
    }

    // The campaign boundary. retireDecompApp() clears the guard because
    // iteration numbers restart -- at a mid, on every inner campaign -- and a
    // retired campaign's key must not silence the next campaign's first
    // failure at the same iteration.
    {
        pf_StatusEchoGuard guard;
        check(guard.admit(kChild, kIteration, kFailure), "campaign 1 routes it");
        check(!guard.admit(kChild, kIteration, kFailure), "campaign 1's echo does not");
        guard.clear();
        check(guard.size() == 0U, "the boundary forgets everything");
        check(guard.admit(kChild, kIteration, kFailure),
            "campaign 2's first failure at the same iteration routes again");
    }

    // BOUNDED. A long-lived service cannot grow this without bound: the oldest
    // key is forgotten once kCapacity are held. Asserted rather than assumed
    // because the eviction is what keeps admit() O(log n) in a constant n.
    {
        pf_StatusEchoGuard guard;
        bool everyNewKeyRouted = true;
        for (unsigned long i = 0UL; i < pf_StatusEchoGuard::kCapacity + 8UL; i++)
        {
            everyNewKeyRouted = everyNewKeyRouted && guard.admit(kChild, i, kFailure);
        }
        check(everyNewKeyRouted, "each new iteration routes once");
        check(guard.size() == pf_StatusEchoGuard::kCapacity,
            "the guard holds exactly kCapacity keys");
        check(guard.admit(kChild, 0UL, kFailure),
            "the oldest key was evicted, so its repeat is admitted again");
        check(!guard.admit(kChild, pf_StatusEchoGuard::kCapacity + 7UL, kFailure),
            "the newest key is still remembered");
    }
}

// WHICH ARRIVALS THE GUARD IS ASKED ABOUT. The guard is
// code-agnostic; the SCOPE is this predicate, which the hook calls instead of
// an inline conjunct. A solver failure is always in scope. A pause record is in
// scope exactly when it answers a request -- iterCount != 0, stamped by the
// leaf's request gate -- because the master's echo of it carries the same
// triple. A command ack carries 0 and is never in scope: pause, resume, pause
// from one child are three genuine acks, and the two pauses share a triple.
void testEchoScopeCoversRequestAnsweringPausesOnly()
{
    const unsigned long long kChild = 10048ULL;
    const unsigned long kRequestIteration = 3UL;
    const std::string kPause = "state.subproblem_paused";

    check(pf_StatusEchoScope::covers(true, false, kRequestIteration),
        "a solver failure is in scope");
    check(pf_StatusEchoScope::covers(true, false, 0UL),
        "a solver failure is in scope whatever iteration it carries");
    check(pf_StatusEchoScope::covers(false, true, kRequestIteration),
        "a pause that answers a request is in scope");
    check(!pf_StatusEchoScope::covers(false, true, 0UL),
        "a pause command ack (iterCount 0) is not in scope");
    check(!pf_StatusEchoScope::covers(false, false, kRequestIteration),
        "a record that is neither is not in scope");
    check(!pf_StatusEchoScope::covers(false, false, 0UL),
        "a record that is neither is not in scope at 0 either");

    // The hook's sequence for a request-answering pause: the leaf's record,
    // then recordNoSolution()'s republication with the same triple. One
    // routing.
    {
        pf_StatusEchoGuard guard;
        const bool leafRouted = !pf_StatusEchoScope::covers(false, true, kRequestIteration)
            || guard.admit(kChild, kRequestIteration, kPause);
        const bool echoRouted = !pf_StatusEchoScope::covers(false, true, kRequestIteration)
            || guard.admit(kChild, kRequestIteration, kPause);
        check(leafRouted, "the leaf's request-answering pause is routed");
        check(!echoRouted, "the master's echo of it is keyed out");
    }

    // Two genuine command acks of one child -- pause, (resume), pause -- share
    // the triple (kChild, 0, paused). Out of scope, so the guard is never
    // consulted and both reach the hook.
    {
        pf_StatusEchoGuard guard;
        const bool firstAck = !pf_StatusEchoScope::covers(false, true, 0UL)
            || guard.admit(kChild, 0UL, kPause);
        const bool secondAck = !pf_StatusEchoScope::covers(false, true, 0UL)
            || guard.admit(kChild, 0UL, kPause);
        check(firstAck && secondAck, "both genuine pause acks reach the hook");
        check(guard.size() == 0U, "an ack never enters the guard");
    }
}

// ---------------------------------------------- outstandingIteration

// The hook asks this one question of a pause command ack (iterCount 0): does
// the block have a request OUT at this moment, and at which iteration? Only an
// Armed slot does -- the request went out and nothing has answered or retired
// it yet. That is the one state in which an ack can RELEASE something, and so
// the one state in which it may be promoted to an answer for that iteration.
// A slot already retired (deadline, pause, failure, write failure) or Filled
// has nothing outstanding: an ack arriving then released nothing.
void testOutstandingIterationNamesOnlyALiveRequest()
{
    const unsigned long kArmedIter = 9UL;

    // Armed: the request is out; the accessor names its iteration.
    {
        pf_ReplyTable table;
        table.arm(kBlock, makeExpectedAt(kArmedIter));
        unsigned long iteration = 0UL;
        check(table.outstandingIteration(kBlock, iteration),
            "an armed slot has an outstanding request");
        check(iteration == kArmedIter, "the outstanding request is named by its iteration");
    }

    // Retired by a pause (what the hook itself does on promotion): nothing is
    // outstanding any more, so a second ack cannot promote again.
    {
        pf_ReplyTable table;
        table.arm(kBlock, makeExpectedAt(kArmedIter));
        table.markTimedOut(kBlock, pf_ReplyRetireCause::Paused);
        unsigned long iteration = 123UL;
        check(!table.outstandingIteration(kBlock, iteration),
            "a slot retired by a pause has no outstanding request");
        check(iteration == 123UL, "the out-parameter is untouched when nothing is outstanding");
    }

    // Retired by the deadline, and by a reported failure: the same answer.
    {
        pf_ReplyTable table;
        table.arm(kBlock, makeExpectedAt(kArmedIter));
        check(table.waitForBlock(kBlock, std::chrono::seconds(0)) == pf_ReplySlotStatus::TimedOut,
            "a zero wait retires the slot at its deadline");
        unsigned long iteration = 0UL;
        check(!table.outstandingIteration(kBlock, iteration),
            "a slot retired at its deadline has no outstanding request");
    }
    {
        pf_ReplyTable table;
        table.arm(kBlock, makeExpectedAt(kArmedIter));
        check(routeFailureOnce(table, kSubprobServiceId, kArmedIter).result ==
                pf_ReplyRouteResult::Accepted,
            "the failure for the armed iteration is Accepted");
        unsigned long iteration = 0UL;
        check(!table.outstandingIteration(kBlock, iteration),
            "a slot retired by a reported failure has no outstanding request");
    }

    // Filled: a column answered the request.
    {
        pf_ReplyTable table;
        pf_ExpectedReply expected = makeExpected(0ULL);
        table.arm(kBlock, expected);
        check(routeOnce(table, kRmpId, kRmpServiceId, kSubprobId, kSubprobServiceId,
                  kIterCount, 0ULL).result == pf_ReplyRouteResult::Accepted,
            "the matching column is accepted");
        unsigned long iteration = 0UL;
        check(!table.outstandingIteration(kBlock, iteration),
            "a Filled slot has no outstanding request");
    }

    // No slot for the block (between rounds, between campaigns), and a block
    // the table does not hold while another is armed.
    {
        pf_ReplyTable table;
        unsigned long iteration = 0UL;
        check(!table.outstandingIteration(kBlock, iteration),
            "an empty table has no outstanding request");
        table.arm(kBlock, makeExpectedAt(kArmedIter));
        check(!table.outstandingIteration(kBlock + 1, iteration),
            "a block with no slot has no outstanding request");
        table.clear();
        check(!table.outstandingIteration(kBlock, iteration),
            "a cleared table has no outstanding request");
    }
}

// ------------------------------------------------ pausedIteration

// The price collector's fallback asks this when the drain parked nothing for a
// block whose wait is released: did a PAUSE retire the slot, and for which
// request? Only a slot retired with cause Paused answers, and it answers with
// the iteration the slot is armed for -- the request the pause answered. An
// armed slot has not been retired, a Filled slot is answered by a column, and
// a slot retired by the deadline or a reported failure is not paused.
void testPausedIterationNamesOnlyAPausedRetirement()
{
    const unsigned long kArmedIter = 11UL;

    // Armed: nothing has retired it.
    {
        pf_ReplyTable table;
        table.arm(kBlock, makeExpectedAt(kArmedIter));
        unsigned long iteration = 123UL;
        check(!table.pausedIteration(kBlock, iteration),
            "an armed slot was not retired by a pause");
        check(iteration == 123UL, "the out-parameter is untouched when the slot was not paused");
    }

    // Retired Paused (what the hook does on a request-answering pause): named,
    // with the iteration it is armed for.
    {
        pf_ReplyTable table;
        table.arm(kBlock, makeExpectedAt(kArmedIter));
        table.markTimedOut(kBlock, pf_ReplyRetireCause::Paused);
        unsigned long iteration = 0UL;
        check(table.pausedIteration(kBlock, iteration),
            "a slot retired by a pause answers Paused");
        check(iteration == kArmedIter, "and names the iteration its request was armed for");
    }

    // Filled: a column answered; a later pause mark does not touch a Filled slot.
    {
        pf_ReplyTable table;
        pf_ExpectedReply expected = makeExpected(0ULL);
        table.arm(kBlock, expected);
        check(routeOnce(table, kRmpId, kRmpServiceId, kSubprobId, kSubprobServiceId,
                  kIterCount, 0ULL).result == pf_ReplyRouteResult::Accepted,
            "the matching column is accepted");
        table.markTimedOut(kBlock, pf_ReplyRetireCause::Paused);
        unsigned long iteration = 0UL;
        check(!table.pausedIteration(kBlock, iteration),
            "a Filled slot was not retired by a pause");
    }

    // Retired by the deadline, and by a reported failure: not a pause.
    {
        pf_ReplyTable table;
        table.arm(kBlock, makeExpectedAt(kArmedIter));
        check(table.waitForBlock(kBlock, std::chrono::seconds(0)) == pf_ReplySlotStatus::TimedOut,
            "a zero wait retires the slot at its deadline");
        unsigned long iteration = 0UL;
        check(!table.pausedIteration(kBlock, iteration),
            "a slot retired at its deadline was not paused");
    }
    {
        pf_ReplyTable table;
        table.arm(kBlock, makeExpectedAt(kArmedIter));
        check(routeFailureOnce(table, kSubprobServiceId, kArmedIter).result ==
                pf_ReplyRouteResult::Accepted,
            "the failure for the armed iteration is Accepted");
        unsigned long iteration = 0UL;
        check(!table.pausedIteration(kBlock, iteration),
            "a slot retired by a reported failure was not paused");
    }

    // No slot for the block.
    {
        pf_ReplyTable table;
        unsigned long iteration = 0UL;
        check(!table.pausedIteration(kBlock, iteration),
            "a block with no slot was not paused");
    }
}

// ------------------------------------------------ the epoch

// A reply slot answers ONE campaign. Campaign A armed (401, iteration 1),
// times out and is cleared; campaign B re-arms (401, 1) -- the iteration
// restarts at 1 in every campaign. A reply or a failure campaign A's child
// sent for (401, 1), delayed in transit, must not fill or retire B's slot.
// A table with no epoch cannot express "campaign A" and accepts both
// arrivals (Filled / TimedOut, measured). The slot is armed with its campaign token
// (pf_ExpectedReply::submission) and every arrival names its own.
void testForeignCampaignNeitherFillsNorRetires()
{
    const unsigned long long kService = 401ULL;
    const unsigned long kIter = 1UL;
    const std::string kCampaignA = "0e788ab29877572f";
    const std::string kCampaignB = "ca4093537d2a7c7f";
    pf_ExpectedReply expectedA = makeExpectedAt(kIter);
    expectedA.subprobServiceId = kService;
    expectedA.submission = kCampaignA;
    pf_ExpectedReply expectedB = expectedA;
    expectedB.submission = kCampaignB;

    // Campaign A: armed, timed out, cleared.
    pf_ReplyTable table;
    table.arm(kBlock, expectedA);
    check(table.waitForBlock(kBlock, std::chrono::seconds(0)) == pf_ReplySlotStatus::TimedOut,
        "campaign A's slot times out");
    table.clear();

    // Campaign B re-arms the same (service, iteration); campaign A's reply
    // arrives.
    table.arm(kBlock, expectedB);
    RouteOutcome reply;
    reply.block = -1;
    reply.searchNodeMismatch = false;
    reply.result = table.routeReply(kRmpId, kRmpServiceId, kSubprobId, kService, kIter, 0ULL,
        makeSolution(1.5), reply.block, reply.expected, reply.searchNodeMismatch,
        std::string(), kCampaignA);
    const pf_ReplySlotStatus afterReply = table.getStatus(kBlock);

    // Campaign A's failure against campaign B's armed slot.
    pf_ReplyTable second;
    second.arm(kBlock, expectedB);
    FailureOutcome failure;
    failure.block = -1;
    failure.expectedIter = 0UL;
    failure.result = second.routeFailure(kService, kIter, failure.block, failure.expectedIter,
        kCampaignA);
    const pf_ReplySlotStatus afterFailure = second.getStatus(kBlock);

    std::cout << "campaign A's reply for (401, 1) into B's slot -> "
              << (reply.result == pf_ReplyRouteResult::Accepted ? "Accepted" : "rejected") << "/"
              << (afterReply == pf_ReplySlotStatus::Filled ? "Filled"
                  : afterReply == pf_ReplySlotStatus::Armed ? "Armed" : "other") << "\n";
    std::cout << "campaign A's routeFailure(401, 1) against B's slot -> "
              << (failure.result == pf_ReplyRouteResult::Accepted ? "Accepted" : "rejected") << "/"
              << (afterFailure == pf_ReplySlotStatus::TimedOut ? "TimedOut"
                  : afterFailure == pf_ReplySlotStatus::Armed ? "Armed" : "other") << "\n";

    check(reply.result != pf_ReplyRouteResult::Accepted && afterReply == pf_ReplySlotStatus::Armed,
        "campaign A's reply does not fill campaign B's slot");
    check(failure.result != pf_ReplyRouteResult::Accepted && afterFailure == pf_ReplySlotStatus::Armed,
        "campaign A's failure does not retire campaign B's slot");
    check(reply.result == pf_ReplyRouteResult::ForeignSubmission
            && failure.result == pf_ReplyRouteResult::ForeignSubmission,
        "both are named ForeignSubmission, not a stale-reply reason");
    check(reply.block == kBlock && reply.expected.submission == kCampaignB,
        "the rejection reports the slot and its epoch for the record");
    check(table.getSubmission(kBlock) == kCampaignB, "the slot's epoch reads back");

    // The drain's predicate inside the epoch: foreign, and says so.
    int block = -1;
    bool foreign = false;
    check(!second.matchesOutstanding(kService, kIter, kCampaignA, block, foreign) && foreign,
        "campaign A's failure does not match campaign B's outstanding request");
    check(second.matchesOutstanding(kService, kIter, kCampaignB, block, foreign) && !foreign,
        "campaign B's failure matches its own outstanding request");

    // Campaign B's own reply and failure still route.
    const RouteOutcome own = [&]() {
        RouteOutcome outcome;
        outcome.block = -1;
        outcome.searchNodeMismatch = false;
        outcome.result = table.routeReply(kRmpId, kRmpServiceId, kSubprobId, kService, kIter, 0ULL,
            makeSolution(2.5), outcome.block, outcome.expected, outcome.searchNodeMismatch,
            std::string(), kCampaignB);
        return outcome;
    }();
    check(own.result == pf_ReplyRouteResult::Accepted
            && table.getStatus(kBlock) == pf_ReplySlotStatus::Filled,
        "campaign B's own reply fills campaign B's slot");
    unsigned long expectedIter = 0UL;
    check(second.routeFailure(kService, kIter, block, expectedIter, kCampaignB)
            == pf_ReplyRouteResult::Accepted
            && second.getStatus(kBlock) == pf_ReplySlotStatus::TimedOut,
        "campaign B's own failure retires campaign B's slot");

    // The empty token (a campaign with no correlation id, the legacy path)
    // matches only the empty token.
    pf_ReplyTable legacy;
    legacy.arm(kBlock, expectedA);
    check(legacy.routeFailure(kService, kIter, block, expectedIter) ==
            pf_ReplyRouteResult::ForeignSubmission,
        "a failure with no campaign does not retire a tokened slot");
    pf_ExpectedReply untokened = makeExpectedAt(kIter);
    untokened.subprobServiceId = kService;
    legacy.arm(kBlock, untokened);
    check(legacy.routeFailure(kService, kIter, block, expectedIter) == pf_ReplyRouteResult::Accepted,
        "a failure with no campaign retires a slot armed with none");
}

// ------------------------------------- the pause's epoch

// The master's pause hook, as it routes a REQUEST-ANSWERING pause record
// (iterCount != 0) into the table: the decision and the retirement the hook
// makes, in the hook's order, with the record's campaign token (the
// submission field of its correlation id).
bool routePauseAsTheHookDoes(
    pf_ReplyTable& table,
    unsigned long long service,
    unsigned long iterCount,
    const std::string& submission)
{
    // The token overload, then the retirement keyed by the
    // same epoch. (The token-less overload and retirement, which do not
    // consult the record's campaign, fail this case's first check:
    // routed/TimedOut, measured.)
    int block = -1;
    bool foreign = false;
    if (!table.matchesOutstanding(service, iterCount, submission, block, foreign))
    {
        return false;
    }
    return table.markTimedOut(block, pf_ReplyRetireCause::Paused, submission);
}

// Campaign B's slot is armed at (401, 1); a pause record of campaign A with
// the same (service, iteration) -- a delayed request-answering pause of the
// previous campaign -- arrives. It must leave B's slot outstanding; B's own
// pause record at (401, 1) retires it Paused.
void testForeignPauseLeavesTheSlotOutstanding()
{
    const unsigned long long kService = 401ULL;
    const unsigned long kIter = 1UL;
    const std::string kCampaignA = "0e788ab29877572f";
    const std::string kCampaignB = "ca4093537d2a7c7f";
    pf_ExpectedReply expectedB = makeExpectedAt(kIter);
    expectedB.subprobServiceId = kService;
    expectedB.submission = kCampaignB;

    pf_ReplyTable table;
    table.arm(kBlock, expectedB);
    const bool routedForeign = routePauseAsTheHookDoes(table, kService, kIter, kCampaignA);
    const pf_ReplySlotStatus afterForeign = table.getStatus(kBlock);
    std::cout << "campaign A's pause record for (401, 1) against B's slot -> "
              << (routedForeign ? "routed" : "refused") << "/"
              << (afterForeign == pf_ReplySlotStatus::Armed ? "Armed"
                  : afterForeign == pf_ReplySlotStatus::TimedOut ? "TimedOut" : "other") << "\n";
    check(!routedForeign && afterForeign == pf_ReplySlotStatus::Armed
            && table.getRetireCause(kBlock) == pf_ReplyRetireCause::None,
        "a pause record of another campaign leaves the slot outstanding");

    check(routePauseAsTheHookDoes(table, kService, kIter, kCampaignB)
            && table.getStatus(kBlock) == pf_ReplySlotStatus::TimedOut
            && table.getRetireCause(kBlock) == pf_ReplyRetireCause::Paused,
        "the campaign's own pause record retires its slot Paused");

    // The retirement alone, inside the epoch: another campaign's token
    // leaves the slot armed and says so; the slot's own token retires it.
    pf_ReplyTable keyed;
    keyed.arm(kBlock, expectedB);
    check(!keyed.markTimedOut(kBlock, pf_ReplyRetireCause::Paused, kCampaignA)
            && keyed.getStatus(kBlock) == pf_ReplySlotStatus::Armed
            && keyed.getRetireCause(kBlock) == pf_ReplyRetireCause::None,
        "markTimedOut keyed by another campaign leaves the slot armed");
    check(keyed.markTimedOut(kBlock, pf_ReplyRetireCause::Paused, kCampaignB)
            && keyed.getStatus(kBlock) == pf_ReplySlotStatus::TimedOut
            && keyed.getRetireCause(kBlock) == pf_ReplyRetireCause::Paused,
        "markTimedOut keyed by the slot's campaign retires it Paused");
    check(!keyed.markTimedOut(kBlock + 7, pf_ReplyRetireCause::Paused, kCampaignB),
        "markTimedOut of an unknown block retires nothing");
}

// -------------------------------------------------- the stop wake

// A wait parked on an Armed slot returns within ONE slice of the service's
// stop flag being set, with its slot retired Stopped -- never Deadline -- and
// a wait whose flag is already set begins no wait at all. A reply that is
// already in hand still wins over the flag.
void testStopFlagEndsTheParkedWaitWithinOneSlice()
{
    pf_ReplyTable table;
    table.arm(kBlock, makeExpected(0ULL));
    std::atomic<int> stop{0};

    pf_RawClock::time_point setAt;
    std::thread stopper([&stop, &setAt]()
    {
        pf_TestSleepFor(std::chrono::milliseconds(300));
        setAt = pf_RawClock::now();
        stop.store(1);
    });
    const pf_ReplySlotStatus status = table.waitForBlock(kBlock, std::chrono::seconds(30), &stop);
    const pf_RawClock::time_point endedAt = pf_RawClock::now();
    stopper.join();
    const long long lateMs =
        std::chrono::duration_cast<std::chrono::milliseconds>(endedAt - setAt).count();

    check(status == pf_ReplySlotStatus::TimedOut, "the stopped wait returns its slot retired");
    check(table.getRetireCause(kBlock) == pf_ReplyRetireCause::Stopped,
          "the retirement's cause is Stopped, not Deadline");
    check(lateMs >= 0 && lateMs <= pfStopSlice().count() + 50,
          "the wait ends within one slice (100 ms, +50 ms scheduling) of the flag");

    // The flag already set: no wait is begun, even under a long bound.
    table.arm(kBlock, makeExpected(0ULL));
    const pf_RawClock::time_point start = pf_RawClock::now();
    check(table.waitForBlock(kBlock, std::chrono::seconds(30), &stop) == pf_ReplySlotStatus::TimedOut
            && table.getRetireCause(kBlock) == pf_ReplyRetireCause::Stopped,
          "a set flag retires the slot Stopped at once");
    check(std::chrono::duration_cast<std::chrono::milliseconds>(
              pf_RawClock::now() - start).count() < 50,
          "...without waiting");

    // An answer already in hand wins over the flag.
    table.arm(kBlock, makeExpected(0ULL));
    const RouteOutcome filled = routeOnce(
        table, kRmpId, kRmpServiceId, kSubprobId, kSubprobServiceId, kIterCount, 0ULL);
    check(filled.result == pf_ReplyRouteResult::Accepted, "the reply lands first");
    check(table.waitForBlock(kBlock, std::chrono::seconds(30), &stop) == pf_ReplySlotStatus::Filled
            && table.getRetireCause(kBlock) == pf_ReplyRetireCause::None,
          "a filled slot is read as filled, the flag notwithstanding");

    // No flag, or a clear one: the deadline is the cause, as before.
    std::atomic<int> clear{0};
    table.arm(kBlock, makeExpected(0ULL));
    check(table.waitForBlock(kBlock, std::chrono::seconds(0), &clear) == pf_ReplySlotStatus::TimedOut
            && table.getRetireCause(kBlock) == pf_ReplyRetireCause::Deadline,
          "a clear flag leaves a spent deadline a Deadline");
}

} // namespace

// THE KEY NAMES THE CAMPAIGN. A delayed failure of campaign A for service 10058 at iteration 1 takes its own key and
// does not take campaign B's: B's failure for the same service and iteration is its own decision, B's echo of it is
// keyed out, B's next iteration is a decision again. A promoted acknowledgement registered under the request's
// campaign keys out the child's own request-answering pause for it. The neighbor: two arrivals of one record that
// names no campaign are one decision.
bool admitIn(pf_StatusEchoGuard& guard, unsigned long long child, unsigned long iteration, const std::string& code,
    const std::string& submission)
{
    return guard.admit(child, iteration, code, submission);
}

void testEchoGuardKeyNamesTheCampaign()
{
    const unsigned long long kChild = 10058ULL;
    const std::string kFailure = "solver.invalid_result";
    const std::string kPause = "state.subproblem_paused";
    const std::string kCampaignA = "aaaaaaaaaaaaaaaa";
    const std::string kCampaignB = "bbbbbbbbbbbbbbbb";
    pf_StatusEchoGuard guard;
    check(admitIn(guard, kChild, 1UL, kFailure, kCampaignA), "campaign A's delayed failure at iteration 1 takes its own key");
    check(admitIn(guard, kChild, 1UL, kFailure, kCampaignB),
        "campaign B's failure for the same service and iteration is its own decision");
    check(!admitIn(guard, kChild, 1UL, kFailure, kCampaignB), "B's echo of it is keyed out");
    check(admitIn(guard, kChild, 2UL, kFailure, kCampaignB), "B's next iteration is a decision again");
    check(admitIn(guard, kChild, 3UL, kPause, kCampaignB), "a promoted acknowledgement registers the request's campaign");
    check(!admitIn(guard, kChild, 3UL, kPause, kCampaignB), "and keys out the child's own request-answering pause for it");
    check(guard.admit(kChild, 5UL, kFailure) && !guard.admit(kChild, 5UL, kFailure),
        "a record that names no campaign is one decision for two arrivals");
}

namespace
{

// -------------------------------------------------- a request's own deadline

// A request armed with a deadline of its own (setDeadline()) -- one whose reply is collected with others' by one
// thread and parked on by no wait -- is answered only before that deadline.
void testAReplyAfterItsRequestsOwnDeadlineIsRefused()
{
    const unsigned long kIter = 31UL;

    // A reply before the deadline fills the slot, and a Filled slot is not retired by its deadline afterwards.
    {
        pf_ReplyTable table;
        table.arm(kBlock, makeExpectedAt(kIter));
        const pf_RawClock::time_point armed = pf_RawClock::now();
        table.setDeadline(kBlock, armed + std::chrono::seconds(60));
        check(table.statusAt(kBlock, pf_RawClock::now()) == pf_ReplySlotStatus::Armed,
            "before its own deadline the slot reads Armed");
        const RouteOutcome inTime = routeOnce(
            table, kRmpId, kRmpServiceId, kSubprobId, kSubprobServiceId, kIter, 0ULL);
        check(inTime.result == pf_ReplyRouteResult::Accepted, "a reply before the request's own deadline is accepted");
        check(table.statusAt(kBlock, armed + std::chrono::seconds(120)) == pf_ReplySlotStatus::Filled,
            "a Filled slot is not retired by a deadline that passes afterwards");
        check(table.getRetireCause(kBlock) == pf_ReplyRetireCause::None, "and carries no retire cause");
    }

    // A reply after the deadline is refused, and the slot is retired there, by its deadline.
    {
        pf_ReplyTable table;
        table.arm(kBlock, makeExpectedAt(kIter));
        table.setDeadline(kBlock, pf_RawClock::now() + std::chrono::milliseconds(30));
        pf_TestSleepFor(std::chrono::milliseconds(60));
        check(table.getStatus(kBlock) == pf_ReplySlotStatus::Armed,
            "nothing has met the deadline yet: the slot still reads Armed");
        const RouteOutcome late = routeOnce(
            table, kRmpId, kRmpServiceId, kSubprobId, kSubprobServiceId, kIter, 0ULL);
        check(late.result == pf_ReplyRouteResult::NoOutstandingRequest,
            "a reply that reaches the slot after its request's own deadline is refused: the request is no longer outstanding");
        check(table.getStatus(kBlock) == pf_ReplySlotStatus::TimedOut
                && table.getRetireCause(kBlock) == pf_ReplyRetireCause::Deadline,
            "and the slot is retired there, TimedOut by its deadline");
        pfVar_ns::subprobSolutionVars kept;
        check(!table.getSubprobSolution(kBlock, kept), "nothing of the late reply is kept");
    }

    // statusAt() retires an Armed slot at its deadline and not before; a reply after that is refused.
    {
        pf_ReplyTable table;
        table.arm(kBlock, makeExpectedAt(kIter));
        const pf_RawClock::time_point deadline = pf_RawClock::now() + std::chrono::seconds(60);
        table.setDeadline(kBlock, deadline);
        check(table.statusAt(kBlock, deadline - std::chrono::milliseconds(1)) == pf_ReplySlotStatus::Armed,
            "one millisecond before its deadline the slot is Armed");
        check(table.statusAt(kBlock, deadline) == pf_ReplySlotStatus::TimedOut,
            "at its deadline it is retired");
        check(table.getRetireCause(kBlock) == pf_ReplyRetireCause::Deadline, "by the cause Deadline");
        const RouteOutcome after = routeOnce(
            table, kRmpId, kRmpServiceId, kSubprobId, kSubprobServiceId, kIter, 0ULL);
        check(after.result == pf_ReplyRouteResult::NoOutstandingRequest,
            "a reply to a request its deadline retired is refused");
    }

    // A reply the table rejects for another reason leaves the slot as it is, deadline passed or not.
    {
        pf_ReplyTable table;
        table.arm(kBlock, makeExpectedAt(kIter));
        table.setDeadline(kBlock, pf_RawClock::now() + std::chrono::milliseconds(30));
        pf_TestSleepFor(std::chrono::milliseconds(60));
        const RouteOutcome other = routeOnce(
            table, kRmpId, kRmpServiceId, kSubprobId, kSubprobServiceId, kIter + 1UL, 0ULL);
        check(other.result == pf_ReplyRouteResult::IterationMismatch, "a reply of another iteration is an iteration mismatch");
        check(table.getStatus(kBlock) == pf_ReplySlotStatus::Armed
                && table.getRetireCause(kBlock) == pf_ReplyRetireCause::None,
            "and it retires nothing: only a reply that passes every check meets the deadline");
    }

    // arm() clears the deadline: the next request of the block has none until it is given one.
    {
        pf_ReplyTable table;
        table.arm(kBlock, makeExpectedAt(kIter));
        table.setDeadline(kBlock, pf_RawClock::now() + std::chrono::milliseconds(30));
        table.arm(kBlock, makeExpectedAt(kIter + 1UL));
        pf_TestSleepFor(std::chrono::milliseconds(60));
        check(table.statusAt(kBlock, pf_RawClock::now()) == pf_ReplySlotStatus::Armed,
            "re-arming clears the previous request's deadline");
        const RouteOutcome next = routeOnce(
            table, kRmpId, kRmpServiceId, kSubprobId, kSubprobServiceId, kIter + 1UL, 0ULL);
        check(next.result == pf_ReplyRouteResult::Accepted, "and the next request's reply is accepted");
    }

    // A slot with no deadline of its own is never retired by statusAt(); setDeadline() leaves a slot that is not
    // Armed, and a block with no slot, as they are.
    {
        pf_ReplyTable table;
        table.setDeadline(kBlock, pf_RawClock::now());
        check(table.getStatus(kBlock) == pf_ReplySlotStatus::Empty, "a block with no slot takes no deadline");
        table.arm(kBlock, makeExpectedAt(kIter));
        check(table.statusAt(kBlock, pf_RawClock::now() + std::chrono::hours(24)) == pf_ReplySlotStatus::Armed,
            "a slot with no deadline of its own is not retired by statusAt()");
        const RouteOutcome filled = routeOnce(
            table, kRmpId, kRmpServiceId, kSubprobId, kSubprobServiceId, kIter, 0ULL);
        check(filled.result == pf_ReplyRouteResult::Accepted, "its reply fills it");
        table.setDeadline(kBlock, pf_RawClock::now() - std::chrono::seconds(1));
        check(table.statusAt(kBlock, pf_RawClock::now()) == pf_ReplySlotStatus::Filled, "a Filled slot takes no deadline");
    }
}

// THE LEAVES ASKED TOGETHER (pf_ConfirmTogether.h): three requests sent before any reply is awaited, each with its own
// wait. The first leaf's wait is 40 ms, its siblings' 60 s.
void testRequestsSentTogetherAreEachAwaitedToTheirOwnLimit()
{
    const unsigned long kIter = 41UL;
    const unsigned long long kServices[3] = {10028ULL, 10038ULL, 10048ULL};
    pf_ReplyTable table;
    std::vector<pf_ConfirmSent> together(3);
    const pf_RawClock::time_point from = pf_RawClock::now();
    for (int i = 0; i < 3; i++)
    {
        pf_ExpectedReply expected = makeExpectedAt(kIter);
        expected.subprobId = 30ULL + static_cast<unsigned long long>(i);
        expected.subprobServiceId = kServices[i];
        check(table.arm(i, expected), "each leaf's request is armed on its own block");
        pf_ConfirmSent& sent = together[static_cast<std::size_t>(i)];
        sent.block = i;
        sent.asked = true;
        sent.sent = true;
        sent.child = kServices[i];
        sent.at = from;
    }
    pf_ConfirmTogetherBegin(table, together[0], std::chrono::milliseconds(40), from);
    pf_ConfirmTogetherBegin(table, together[1], std::chrono::seconds(60), from);
    pf_ConfirmTogetherBegin(table, together[2], std::chrono::seconds(60), from);
    const auto nobodyLost = [](unsigned long long) { return false; };
    const auto reply = [&](int i) {
        int block = -1;
        pf_ExpectedReply expected;
        bool mismatch = false;
        return table.routeReply(kRmpId, kRmpServiceId, 30ULL + static_cast<unsigned long long>(i), kServices[i], kIter, 0ULL,
                                makeSolution(1.5), block, expected, mismatch);
    };

    pf_ConfirmTogetherSettle(table, together, pf_RawClock::now(), nobodyLost);
    check(!together[0].arrived && !together[1].arrived && !together[2].arrived,
        "no request is marked in before its reply or its own deadline");

    // 80 ms on: the first leaf's own 40 ms have run out, its siblings' 60 s have not
    pf_TestSleepFor(std::chrono::milliseconds(80));
    check(reply(1) == pf_ReplyRouteResult::Accepted, "the second leaf's reply, within its own wait, is accepted");
    check(reply(0) == pf_ReplyRouteResult::NoOutstandingRequest,
        "the first leaf's reply, after its own wait and long before its siblings', is not read");
    const pf_RawClock::time_point seen = pf_RawClock::now();
    pf_ConfirmTogetherSettle(table, together, seen, nobodyLost);
    check(together[0].arrived && table.getStatus(0) == pf_ReplySlotStatus::TimedOut
            && table.getRetireCause(0) == pf_ReplyRetireCause::Deadline,
        "the first leaf's request is retired by its own deadline");
    check(together[0].ms > 39.999 && together[0].ms < 40.001,
        "its wall is its own wait, 40 ms, not the moment it was seen retired");
    check(together[1].arrived && table.getStatus(1) == pf_ReplySlotStatus::Filled, "the second leaf's reply is in");
    check(together[1].ms >= 80.0 && together[1].ms < 60000.0, "its wall is the moment it was seen in");
    check(!together[2].arrived && table.getStatus(2) == pf_ReplySlotStatus::Armed,
        "the third leaf is still awaited: its own wait has not run out");

    // a request retired with no reply ever routed to it: seen at a later turn, its wall is still its own wait
    {
        pf_ReplyTable silentTable;
        std::vector<pf_ConfirmSent> silent(1);
        pf_ExpectedReply expected = makeExpectedAt(kIter);
        silentTable.arm(0, expected);
        silent[0].block = 0;
        silent[0].asked = true;
        silent[0].sent = true;
        silent[0].child = kSubprobServiceId;
        silent[0].at = pf_RawClock::now();
        pf_ConfirmTogetherBegin(silentTable, silent[0], std::chrono::milliseconds(20), silent[0].at);
        pf_TestSleepFor(std::chrono::milliseconds(50));
        pf_ConfirmTogetherSettle(silentTable, silent, pf_RawClock::now(), nobodyLost);
        check(silent[0].arrived && silentTable.getStatus(0) == pf_ReplySlotStatus::TimedOut
                && silentTable.getRetireCause(0) == pf_ReplyRetireCause::Deadline,
            "a request no reply came to is retired at the first turn after its own deadline");
        check(silent[0].ms > 19.999 && silent[0].ms < 20.001, "with its own wait, 20 ms, as its wall");
    }

    // the third leaf's child is lost: marked in with no reply, and the zero wait with the peer's word names the cause
    pf_ConfirmTogetherSettle(table, together, pf_RawClock::now(),
                             [](unsigned long long child) { return child == 10048ULL; });
    check(together[2].arrived, "a request whose child is lost is not awaited further");
    check(table.waitForBlock(2, std::chrono::seconds(0), nullptr, []() { return true; }) == pf_ReplySlotStatus::TimedOut
            && table.getRetireCause(2) == pf_ReplyRetireCause::PeerLost,
        "and its slot is retired with the peer's cause, not the deadline's");

    // a request that did not go is never marked in
    std::vector<pf_ConfirmSent> unsent(1);
    unsent[0].block = 7;
    unsent[0].asked = true;
    pf_ConfirmTogetherSettle(table, unsent, pf_RawClock::now() + std::chrono::hours(1), nobodyLost);
    check(!unsent[0].arrived, "a request that did not go is not marked in");
}

}

int main(int argc, char** argv)
{
    if (argc > 1 && std::string(argv[1]) == "own_deadline")
    {
        testAReplyAfterItsRequestsOwnDeadlineIsRefused();
        std::cout << "pf_ReplyTable own_deadline passed (" << g_Checks << " checks)\n";
        return 0;
    }
    if (argc > 1 && std::string(argv[1]) == "together")
    {
        testRequestsSentTogetherAreEachAwaitedToTheirOwnLimit();
        std::cout << "pf_ReplyTable together passed (" << g_Checks << " checks)\n";
        return 0;
    }
    if (argc > 1 && std::string(argv[1]) == "echo_campaign")
    {
        testEchoGuardKeyNamesTheCampaign();
        std::cout << "pf_ReplyTable echo_campaign passed (" << g_Checks << " checks)\n";
        return 0;
    }
    testAcceptsAMatchingReply();
    testRejectsTheFourGenuineReasons();
    testEchoMismatchWarnsButDoesNotReject();
    testEchoMismatchDoesNotRescueABadReply();
    testMatchingEchoDoesNotMaskABadReply();
    testNonZeroReservationRoundTrips();
    testFailureRoutesLikeAColumn();
    testRetireCauseIsTheDeadline();
    testRetireCauseIsTheReportedFailure();
    testRetireCauseIsWhatTheCallerNamed();
    testEchoGuardAdmitsOneArrivalPerDecision();
    testEchoScopeCoversRequestAnsweringPausesOnly();
    testOutstandingIterationNamesOnlyALiveRequest();
    testPausedIterationNamesOnlyAPausedRetirement();
    testAbandonReleasesTheParkedWait();
    testForeignCampaignNeitherFillsNorRetires();
    testStopFlagEndsTheParkedWaitWithinOneSlice();
    testForeignPauseLeavesTheSlotOutstanding();
    testEchoGuardKeyNamesTheCampaign();

    std::cout << "pf_ReplyTable tests passed (" << g_Checks << " checks)\n";
    return 0;
}
