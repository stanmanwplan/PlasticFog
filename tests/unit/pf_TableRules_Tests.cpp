//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_TableRules_Tests.cpp -- RULES OF THE REPLY AND RESPONSE TABLES AND OF THE COLUMN VERIFIER that a round's two threads
// meet at: the collector arms and waits on the campaign's thread; the listener's hooks route replies, failures and
// pauses on theirs.
//
//   pf_TableRules_Tests pause_iteration    a pause retires the request it answered and never the next one
//   pf_TableRules_Tests cause_once         a retirement's cause is written on the transition that retires the slot
//   pf_TableRules_Tests held_service       a service another block is armed for keeps answering for that block
//   pf_TableRules_Tests replaced_service   a slot re-armed for another service is no longer the old service's
//   pf_TableRules_Tests verifier_finite    a reduced cost that is not a number admits nothing

#include "pf_ColumnVerifier.h"
#include "pf_ReplyTable.h"
#include "pf_ResponseTable.h"

#include <iostream>
#include <limits>
#include <string>
#include <vector>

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

pf_ExpectedReply expects(unsigned long long service, unsigned long long subprob, unsigned long iteration, const std::string& campaign)
{
    pf_ExpectedReply expected;
    expected.rmpId = 7ULL;
    expected.rmpServiceId = 1038ULL;
    expected.subprobId = subprob;
    expected.subprobServiceId = service;
    expected.iterCount = iteration;
    expected.searchNodeId = 0ULL;
    expected.submission = campaign;
    expected.armed = true;
    return expected;
}

pfVar_ns::subprobSolutionVars onePoint()
{
    pfVar_ns::subprobSolutionVars solution;
    pfVar_ns::var aVar;
    aVar.id = 1ULL;
    aVar.type = pfVar_ns::varType::REAL;
    aVar.value.realValue = 1.5;
    solution.varValues.push_back(aVar);
    return solution;
}

pf_ReplyRouteResult reply(pf_ReplyTable& table, unsigned long long service, unsigned long long subprob, unsigned long iteration,
                          const std::string& campaign, int& block)
{
    pf_ExpectedReply expected;
    bool echo = false;
    return table.routeReply(7ULL, 1038ULL, subprob, service, iteration, 0ULL, onePoint(), block, expected, echo, std::string("proven"), campaign);
}

void casePauseIteration()
{
    // the price table: iteration 1 is armed, its pause is matched, its reply arrives and the collector arms iteration 2
    // -- all before the pause's hook retires
    {
        pf_ReplyTable table;
        (void)table.arm(0, expects(17ULL, 71ULL, 1UL, "A"));
        int matched = -1;
        bool foreign = false;
        check(table.matchesOutstanding(17ULL, 1UL, "A", matched, foreign) && matched == 0, "the pause of iteration 1 matches the outstanding request");
        int block = -1;
        check(reply(table, 17ULL, 71ULL, 1UL, "A", block) == pf_ReplyRouteResult::Accepted, "iteration 1's reply fills the slot");
        (void)table.arm(0, expects(17ULL, 71ULL, 2UL, "A"));
        const bool retired = table.retireRequest(0, pf_ReplyRetireCause::Paused, 1UL, "A");
        std::cout << "      retired=" << (retired ? 1 : 0) << " status_is_armed=" << ((table.getStatus(0) == pf_ReplySlotStatus::Armed) ? 1 : 0) << "\n";
        check(!retired, "the pause of iteration 1 does not retire the slot armed for iteration 2");
        check(table.getStatus(0) == pf_ReplySlotStatus::Armed, "iteration 2's request is still outstanding");
        check(table.retireRequest(0, pf_ReplyRetireCause::Paused, 2UL, "A") && table.getRetireCause(0) == pf_ReplyRetireCause::Paused,
              "a pause of iteration 2 retires it");
        // the acknowledgement's form, keyed on the iteration alone
        (void)table.arm(1, expects(18ULL, 72ULL, 5UL, "A"));
        check(!table.retireRequest(1, pf_ReplyRetireCause::Paused, 4UL) && table.getStatus(1) == pf_ReplySlotStatus::Armed,
              "an acknowledgement that released iteration 4 does not retire iteration 5");
        check(table.retireRequest(1, pf_ReplyRetireCause::Paused, 5UL), "one that released iteration 5 does");
        check(!table.retireRequest(9, pf_ReplyRetireCause::Paused, 5UL), "a block with no slot retires nothing");
        check(!table.retireRequest(0, pf_ReplyRetireCause::Paused, 2UL, "B"), "nor does a pause of another campaign");
    }
    // the resource table: round 1 armed and matched, answered, round 2 armed, then the pause's hook retires
    {
        pf_ResponseTable table;
        check(table.arm(3, expects(27ULL, 81ULL, 1UL, "A")), "the resource child is armed for round 1");
        int child = -1;
        check(table.matchesOutstanding(27ULL, 1UL, child) && child == 3, "the pause of round 1 matches the outstanding allocation");
        check(table.arm(3, expects(27ULL, 81ULL, 2UL, "A")), "the collector arms round 2");
        check(!table.retireRound(3, pf_ResponseRetireCause::Paused, 1UL) && table.getStatus(3) == pf_ResponseSlotStatus::Armed,
              "the pause of round 1 does not retire round 2");
        check(table.retireRound(3, pf_ResponseRetireCause::Paused, 2UL) && table.getRetireCause(3) == pf_ResponseRetireCause::Paused,
              "a pause of round 2 retires it");
        check(table.arm(3, expects(27ULL, 81ULL, 3UL, "A")) && table.retireRound(3, pf_ResponseRetireCause::Paused, 0UL)
              && table.getStatus(3) == pf_ResponseSlotStatus::TimedOut, "an acknowledgement, which names no round, retires what is outstanding");
    }
}

void caseCauseOnce()
{
    pf_ReplyTable table;
    (void)table.arm(0, expects(17ULL, 71ULL, 4UL, "A"));
    int block = -1;
    unsigned long expected = 0UL;
    check(table.routeFailure(17ULL, 4UL, block, expected, "A") == pf_ReplyRouteResult::Accepted
          && table.getRetireCause(0) == pf_ReplyRetireCause::ReportedFailure, "a reported failure retires the slot with its cause");
    // the same request's pause arrives afterwards: it still matches, and retires nothing again
    int matched = -1;
    bool foreign = false;
    check(table.matchesOutstanding(17ULL, 4UL, "A", matched, foreign), "a pause for the same request still finds the slot");
    (void)table.retireRequest(0, pf_ReplyRetireCause::Paused, 4UL, "A");
    check(table.getRetireCause(0) == pf_ReplyRetireCause::ReportedFailure, "the pause does not rewrite the reported failure");
    (void)table.markTimedOut(0, pf_ReplyRetireCause::Paused, "A");
    table.markTimedOut(0, pf_ReplyRetireCause::WriteFailed);
    check(table.getRetireCause(0) == pf_ReplyRetireCause::ReportedFailure, "nor does any later retirement of the slot");
    // a deadline that retired the slot stays a deadline
    (void)table.arm(1, expects(18ULL, 72ULL, 4UL, "A"));
    table.markTimedOut(1);
    (void)table.retireRequest(1, pf_ReplyRetireCause::Paused, 4UL);
    check(table.getRetireCause(1) == pf_ReplyRetireCause::Deadline, "a slot its deadline retired is not later called paused");
    // and a slot that is never retired takes the first cause it is retired with
    (void)table.arm(2, expects(19ULL, 73ULL, 4UL, "A"));
    table.markTimedOut(2, pf_ReplyRetireCause::WriteFailed);
    check(table.getStatus(2) == pf_ReplySlotStatus::TimedOut && table.getRetireCause(2) == pf_ReplyRetireCause::WriteFailed,
          "an armed slot is retired with the cause the caller names");
}

void caseHeldService()
{
    pf_ReplyTable table;
    check(table.arm(0, expects(17ULL, 71ULL, 4UL, "A")), "block 0 is armed for service 17");
    const bool second = table.arm(1, expects(17ULL, 72ULL, 4UL, "A"));
    std::cout << "      second_arm=" << (second ? 1 : 0) << "\n";
    check(!second, "arming block 1 for the same service is refused");
    int block = -1;
    check(reply(table, 17ULL, 71ULL, 4UL, "A", block) == pf_ReplyRouteResult::Accepted && block == 0, "service 17's reply still fills block 0");
    check(table.getStatus(1) == pf_ReplySlotStatus::Armed, "and block 1 is left to its own wait");
    // the same block armed again for the same service is the ordinary case
    check(table.arm(0, expects(17ULL, 71ULL, 5UL, "A")), "re-arming a block for its own service is no collision");
}

void caseReplacedService()
{
    {
        pf_ReplyTable table;
        (void)table.arm(0, expects(17ULL, 71ULL, 4UL, "A"));
        check(table.arm(0, expects(23ULL, 71ULL, 4UL, "A")), "block 0 is re-armed for service 23");
        int block = -1;
        unsigned long expected = 0UL;
        const pf_ReplyRouteResult old = table.routeFailure(17ULL, 4UL, block, expected, "A");
        std::cout << "      old_service_failure_accepted=" << ((old == pf_ReplyRouteResult::Accepted) ? 1 : 0) << "\n";
        check(old == pf_ReplyRouteResult::NoOutstandingRequest, "a failure of the replaced service finds no request");
        check(table.getStatus(0) == pf_ReplySlotStatus::Armed, "and the live request stays outstanding");
        check(table.routeFailure(23ULL, 4UL, block, expected, "A") == pf_ReplyRouteResult::Accepted && block == 0, "the service it is armed for retires it");
    }
    {
        pf_ResponseTable table;
        check(table.arm(3, expects(27ULL, 81ULL, 2UL, "A")) && table.arm(3, expects(29ULL, 81ULL, 2UL, "A")), "a resource child is re-armed for another service");
        int child = -1;
        unsigned long expected = 0UL;
        check(table.routeFailure(27ULL, 2UL, "the old service's", child, expected) == pf_ResponseRouteResult::NoOutstandingRequest,
              "a failure of the replaced service finds no allocation");
        check(table.getStatus(3) == pf_ResponseSlotStatus::Armed, "and the live allocation stays outstanding");
        check(table.arm(4, expects(27ULL, 82ULL, 2UL, "A")), "the replaced service is free for another child");
    }
}

void caseVerifierFinite()
{
    const double big = 1.0e308;
    // four unit coordinates whose terms overflow on the way: the sum is minus infinity
    const pf_ColumnVerification overflow = pf_VerifyColumn({0, 1, 2, 3, 4}, {1.0, 1.0, 1.0, 1.0, 1.0}, {-big, -big, big, big, 1.0}, 0.0, 1.0e-4);
    std::cout << "      sum=" << overflow.trueReducedCost << " admitted=" << ((overflow.verdict == pf_ColumnVerdict::ADMIT) ? 1 : 0) << "\n";
    check(overflow.verdict == pf_ColumnVerdict::REJECT_MALFORMED, "a sum that overflowed is refused as malformed, not admitted");
    const pf_ColumnVerification nan = pf_VerifyColumn({0}, {1.0}, {std::numeric_limits<double>::quiet_NaN()}, 0.0, 1.0e-4);
    check(nan.verdict == pf_ColumnVerdict::REJECT_MALFORMED, "a reduced cost that is not a number is refused as malformed");
    const pf_ColumnVerification fine = pf_VerifyColumn({0, 1}, {1.0, 1.0}, {-3.0, 1.0}, 0.0, 1.0e-4);
    check(fine.verdict == pf_ColumnVerdict::ADMIT && fine.trueReducedCost == -2.0, "a finite improving point is admitted as before");
}

}   // namespace

int main(int argc, char** argv)
{
    const std::string which = (argc > 1) ? argv[1] : "";
    if (which == "pause_iteration") casePauseIteration();
    else if (which == "cause_once") caseCauseOnce();
    else if (which == "held_service") caseHeldService();
    else if (which == "replaced_service") caseReplacedService();
    else if (which == "verifier_finite") caseVerifierFinite();
    else
    {
        std::cout << "usage: pf_TableRules_Tests pause_iteration|cause_once|held_service|replaced_service|verifier_finite\n";
        return 2;
    }
    std::cout << g_Checks << " checks, " << g_Failures << " failed\n";
    return g_Failures == 0 ? 0 : 1;
}
