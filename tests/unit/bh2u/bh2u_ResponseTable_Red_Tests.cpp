//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// Two children armed against one service id.
//
// pf_ResponseTable routes a response through a service -> child index alone,
// so a second child bound to an id another child already holds could not be
// told apart from it: every response would go to one of them and the other
// would wait out the reply deadline and be resolved by the missing-subproblem
// policy -- Abort at a resource child -- for a service that had answered. Two
// children CAN carry one id, since a boundary's child_service_ids attribute is
// a raw split with no de-duplication. pf_ResponseTable::arm() therefore
// refuses (returns false for) a second child on an id that another child
// holds; re-arming the same child each round is not a collision.
//
// WHAT THIS FILE CHECKS, at the table's own contract boundary: after two arms
// against one service id, a single response from that service leaves no child
// Armed with no possible route to it; two children on distinct ids both stay
// routable (the control). It also reports the slot states after the two arms.
// Every check passes on today's code.

#include "pf_ResponseTable.h"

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

const char* statusName(pf_ResponseSlotStatus status)
{
    switch (status)
    {
    case pf_ResponseSlotStatus::Empty:    return "Empty";
    case pf_ResponseSlotStatus::Armed:    return "Armed";
    case pf_ResponseSlotStatus::Filled:   return "Filled";
    case pf_ResponseSlotStatus::TimedOut: return "TimedOut";
    }
    return "?";
}

const unsigned long long RMP_ID          = 6158102023551066360ULL;
const unsigned long long RMP_SERVICE_ID  = 1048ULL;
const unsigned long long SUBPROB_ID      = 3354282853093723316ULL;
const unsigned long long SUBPROB_SERVICE = 10048ULL;
const unsigned long      ROUND           = 7UL;

pf_ExpectedReply makeExpected()
{
    pf_ExpectedReply expected;
    expected.rmpId = RMP_ID;
    expected.rmpServiceId = RMP_SERVICE_ID;
    expected.subprobId = SUBPROB_ID;
    expected.subprobServiceId = SUBPROB_SERVICE;
    expected.iterCount = ROUND;
    expected.searchNodeId = 0ULL;
    expected.armed = true;
    return expected;
}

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

//---------------------------------------------------------------------------
// Arm two children against one service id, then route one response.
//---------------------------------------------------------------------------
void testTwoChildrenOnOneServiceIdDoNotCollapse()
{
    pf_ResponseTable table;
    const pf_ExpectedReply expected = makeExpected();

    const bool armedFirst = table.arm(0, expected);
    const bool armedSecond = table.arm(1, expected);

    int childOut = -1;
    pf_ExpectedReply expectedOut;
    bool echoMismatch = false;
    const pf_ResponseRouteResult routed = table.routeResponse(
        RMP_ID, RMP_SERVICE_ID, SUBPROB_ID, SUBPROB_SERVICE,
        ROUND, 0ULL, makePayload(4.0), true, 0.0,
        childOut, expectedOut, echoMismatch);

    std::cout << "      routed to child " << childOut
              << "; child0=" << statusName(table.getStatus(0))
              << " child1=" << statusName(table.getStatus(1))
              << " result=" << static_cast<int>(routed) << "\n";

    // The hazard is a child silently stranded Armed forever, its index entry
    // overwritten by a later arm so that no response can reach it. Whatever
    // the table does with the duplicate (refuse the second arm, keep a
    // per-child index, or fill the first matching armed slot), no child may be
    // left Armed with no possible route to it.
    const bool zeroStranded =
        (table.getStatus(0) == pf_ResponseSlotStatus::Armed);
    const bool oneStranded =
        (table.getStatus(1) == pf_ResponseSlotStatus::Armed);

    check(!(zeroStranded && table.getStatus(1) == pf_ResponseSlotStatus::Filled),
          "arming a second child on service 10048 must not strand the "
          "first child Armed with no route to it");
    check(!(oneStranded && table.getStatus(0) == pf_ResponseSlotStatus::Filled),
          "nor may it strand the second child");

    // AND THE RESPONSE IS DELIVERED: the first arm took, the route accepted it, and it filled the child it
    // names -- a table that lost the response (no child Filled, the route refused) is not one that kept its routes
    check(armedFirst, "the first child's arm on service 10048 took");
    check(routed == pf_ResponseRouteResult::Accepted, "the one response on service 10048 was accepted");
    check(childOut >= 0 && childOut <= 1 && table.getStatus(childOut) == pf_ResponseSlotStatus::Filled,
          "and it filled the child the route named");
    // the second arm either took (and its child is still Armed for its own response) or is refused (and stands
    // where it stood); either way the child the route did not fill is not Filled
    check(!(armedSecond && childOut == 0 && table.getStatus(1) == pf_ResponseSlotStatus::Filled),
          "one response filled one child");
}

//---------------------------------------------------------------------------
// Reported, not asserted: the slot states after two arms on one service id.
//---------------------------------------------------------------------------
void reportTheDuplicateArmState()
{
    pf_ResponseTable table;
    const pf_ExpectedReply expected = makeExpected();

    table.arm(0, expected);
    table.arm(1, expected);

    std::cout << "      after two arms on one service id: child0="
              << statusName(table.getStatus(0)) << " child1="
              << statusName(table.getStatus(1)) << "\n";

    // arm() refuses the duplicate, so child 1 stays as it is. A table that
    // kept both routable would fill whichever the response belongs to; either
    // is acceptable, and "both Armed and one unreachable" is not. This
    // function only REPORTS the state -- the routing case above is the check.
}

//---------------------------------------------------------------------------
// The control: two children on DIFFERENT service ids must both stay routable.
// A repair that refused every second arm would fail here.
//---------------------------------------------------------------------------
void testTwoChildrenOnDistinctServiceIdsBothRoute()
{
    pf_ResponseTable table;

    pf_ExpectedReply first = makeExpected();
    pf_ExpectedReply second = makeExpected();
    second.subprobServiceId = SUBPROB_SERVICE + 1ULL;

    table.arm(0, first);
    table.arm(1, second);

    int childOut = -1;
    pf_ExpectedReply expectedOut;
    bool echoMismatch = false;

    const pf_ResponseRouteResult a = table.routeResponse(
        RMP_ID, RMP_SERVICE_ID, SUBPROB_ID, first.subprobServiceId,
        ROUND, 0ULL, makePayload(4.0), true, 0.0,
        childOut, expectedOut, echoMismatch);
    check(a == pf_ResponseRouteResult::Accepted && childOut == 0,
          "control: a response from the first service routes to child 0");

    const pf_ResponseRouteResult b = table.routeResponse(
        RMP_ID, RMP_SERVICE_ID, SUBPROB_ID, second.subprobServiceId,
        ROUND, 0ULL, makePayload(5.0), true, 0.0,
        childOut, expectedOut, echoMismatch);
    check(b == pf_ResponseRouteResult::Accepted && childOut == 1,
          "control: a response from the second service routes to child 1");

    check(table.getStatus(0) == pf_ResponseSlotStatus::Filled &&
          table.getStatus(1) == pf_ResponseSlotStatus::Filled,
          "control: both distinct-service children are Filled");
}

} // namespace

int main()
{
    std::cout << "bh2u_ResponseTable_Red test: two children on one service id "
                 "leave no child armed without a route\n";

    testTwoChildrenOnOneServiceIdDoNotCollapse();
    reportTheDuplicateArmState();
    testTwoChildrenOnDistinctServiceIdsBothRoute();

    std::cout << g_Checks << " checks, " << g_Failures << " failures\n";
    if (g_Failures != 0)
    {
        std::cout << "bh2u_ResponseTable_Red: RED (the finding reproduces)\n";
        return 1;
    }
    std::cout << "bh2u_ResponseTable_Red: GREEN (the finding does not reproduce)\n";
    return 0;
}
