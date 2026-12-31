//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
// Rules of a master's peer-liveness set (pf_PeerLiveness.h), each a named test:
//
//   old_publication_loss   a loss an older publication of a service reports
//                          after its replacement is learned does not mark the
//                          service lost

#include "pf_PeerLiveness.h"

#include <iostream>
#include <string>

namespace
{

int g_checks = 0;
int g_failures = 0;

void check(bool condition, const std::string& name)
{
    ++g_checks;
    if (condition)
    {
        std::cout << "ok    " << name << "\n";
    }
    else
    {
        ++g_failures;
        std::cout << "FAIL  " << name << "\n";
    }
}

void caseOldPublicationLoss()
{
    // the child 10048 restarted: its first publication (handle 7) and its replacement (handle 9) both learned
    {
        pf_PeerLiveness set;
        set.learn(7, 10048ULL);
        set.learn(9, 10048ULL);
        (void)set.markLost(7, pf_PeerTransition::Unmatched);
        check(!set.lost(10048ULL), "the old publication's late unmatch does not mark the restarted child lost");
        set.learn(9, 10048ULL);
        check(!set.lost(10048ULL), "and the replacement's samples keep it alive");
    }
    // control: the newest publication's loss marks the child
    {
        pf_PeerLiveness set;
        set.learn(7, 10048ULL);
        set.learn(9, 10048ULL);
        check(set.markLost(9, pf_PeerTransition::Unmatched) && set.lost(10048ULL),
              "control: the replacement's own unmatch marks the child lost");
    }
    // control: a loss before any replacement is learned marks it, and the replacement's first sample clears it
    {
        pf_PeerLiveness set;
        set.learn(7, 10048ULL);
        check(set.markLost(7, pf_PeerTransition::Unmatched) && set.lost(10048ULL), "control: the only publication's loss marks it");
        set.learn(9, 10048ULL);
        check(!set.lost(10048ULL), "control: and its replacement's first sample clears the mark");
    }
}

void caseOldPublicationDeparture()
{
    // the usual order of a restart: the departure, then the replacement's first status
    {
        pf_PeerLiveness set;
        set.learn(7, 10048ULL, true);
        pf_PeerLost mark;
        check(set.markDeparted(10048ULL, 7) && set.lost(10048ULL, mark) && mark.transition == pf_PeerTransition::Departed,
              "a child's departure marks it at once, transition departed");
        set.learn(9, 10048ULL, true);
        check(!set.lost(10048ULL), "its replacement's first status clears the mark");
    }
    // the departure read AFTER the replacement's first status: the live replacement is not marked
    {
        pf_PeerLiveness set;
        set.learn(7, 10048ULL, true);
        set.learn(9, 10048ULL, true);
        check(!set.markDeparted(10048ULL, 7) && !set.lost(10048ULL),
              "the replaced publication's late departure does not mark the restarted child");
        check(set.markDeparted(10048ULL, 9) && set.lost(10048ULL), "control: the replacement's own departure marks it");
    }
    // one process, two writers: the reply writer learned after the status writer does not hide the departure
    {
        pf_PeerLiveness set;
        set.learn(7, 10048ULL, true);
        set.learn(8, 10048ULL);
        check(set.markDeparted(10048ULL, 7) && set.lost(10048ULL), "a reply writer learned later does not hide its own process's departure");
    }
    // a publication the table does not know for the id marks nothing; nor does one a restart retired
    {
        pf_PeerLiveness set;
        set.learn(7, 10048ULL, true);
        set.learn(5, 10038ULL, true);
        check(!set.markDeparted(10048ULL, 99) && !set.lost(10048ULL), "an unknown publication marks nothing");
        check(!set.markDeparted(10048ULL, 5) && !set.lost(10048ULL), "another service's publication marks nothing");
        (void)set.markLost(7, pf_PeerTransition::Unmatched);
        set.learn(9, 10048ULL, true);
        check(!set.markDeparted(10048ULL, 7) && !set.lost(10048ULL), "a publication a restart retired marks nothing");
    }
}

} // namespace

int main(int argc, char* argv[])
{
    const std::string which = (argc > 1) ? argv[1] : "all";
    bool known = false;
    if (which == "all" || which == "old_publication_loss") { caseOldPublicationLoss(); known = true; }
    if (which == "all" || which == "old_publication_departure") { caseOldPublicationDeparture(); known = true; }
    if (!known)
    {
        std::cout << "unknown case '" << which << "'\n";
        return 2;
    }
    std::cout << g_checks << " checks, " << g_failures << " failed\n";
    return g_failures == 0 ? 0 : 1;
}
