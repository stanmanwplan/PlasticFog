//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_PeerLiveness_Tests -- the peer-liveness set a
// master's listeners write and its two waits read (pf_PeerLiveness.h).
// Header-only and DDS-free, so this binary links nothing but the standard
// library; registered as the other header units are (pf_ReadinessTable).

#include "tests/unit/pf_TestSleep.h"
#include "pf_PeerLiveness.h"

#include <cstdlib>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

namespace
{

int g_Checks = 0;
int g_Failures = 0;

void check(bool condition, const std::string& what)
{
    ++g_Checks;
    if (condition)
    {
        std::cout << "ok    " << what << "\n";
    }
    else
    {
        ++g_Failures;
        std::cout << "FAIL  " << what << "\n";
    }
}

} // namespace

int main()
{
    std::cout << "pf_PeerLiveness_Tests\n";

    // 1. Learned, then lost: the handle names the id; the wait reads the id.
    {
        pf_PeerLiveness set;
        check(!set.lost(10058ULL), "fresh: nothing is lost");
        check(!set.markLost(7, pf_PeerTransition::Unmatched), "an UNLEARNED handle marks nothing (the window names it)");
        check(set.lostCount() == 0U, "... and the set stays empty");
        set.learn(7, 10058ULL);
        check(set.knows(10058ULL) && set.learnedCount() == 1U, "learn: handle 7 -> 10058");
        check(set.idOfHandle(7) == 10058ULL && set.idOfHandle(8) == 0ULL, "idOfHandle: 7 -> 10058, an unlearned handle -> 0");
        check(set.markLost(7, pf_PeerTransition::Unmatched), "markLost on the learned handle marks its id");
        pf_PeerLost lost;
        check(set.lost(10058ULL, lost) && lost.serviceId == 10058ULL && lost.transition == pf_PeerTransition::Unmatched,
              "lost(10058): transition unmatched");
        check(std::string(pf_PeerTransitionWord(lost.transition)) == "unmatched", "the transition's word is 'unmatched'");
        check(!set.lost(10048ULL), "another id is not lost");
        const std::vector<pf_PeerLost> among = set.lostAmong({10048ULL, 10058ULL, 10038ULL});
        check(among.size() == 1U && among.front().serviceId == 10058ULL, "lostAmong: the one marked id, in the ids' order");
    }

    // 2. The first loss is kept: a second mark (not_alive after unmatched) changes nothing.
    {
        pf_PeerLiveness set;
        set.learn(7, 10058ULL);
        check(set.markLost(7, pf_PeerTransition::NotAlive), "first mark: not_alive");
        check(set.markLost(7, pf_PeerTransition::Unmatched), "second mark returns true (already marked)");
        pf_PeerLost lost;
        check(set.lost(10058ULL, lost) && lost.transition == pf_PeerTransition::NotAlive, "... and the first transition stands");
        check(std::string(pf_PeerTransitionWord(pf_PeerTransition::NotAlive)) == "not_alive", "the word 'not_alive'");
    }

    // 3. Alive again: a known handle's alive signal clears the mark (a SIGCONT, a plug).
    {
        pf_PeerLiveness set;
        set.learn(7, 10058ULL);
        set.markLost(7, pf_PeerTransition::NotAlive);
        check(set.lost(10058ULL), "frozen: lost");
        check(set.markAlive(7), "markAlive clears the mark");
        check(!set.lost(10058ULL) && set.lostCount() == 0U, "... the id is alive again");
        check(!set.markAlive(7), "a second markAlive clears nothing");
        check(!set.markAlive(99), "markAlive on an unlearned handle clears nothing");
    }

    // 4. A restarted child: a NEW handle learning a lost id clears the mark.
    {
        pf_PeerLiveness set;
        set.learn(7, 10058ULL);
        set.markLost(7, pf_PeerTransition::Unmatched);
        check(set.lost(10058ULL), "killed: lost");
        set.learn(8, 10058ULL);
        check(!set.lost(10058ULL), "a new handle learning 10058 clears its mark (the restarted child)");
        check(set.learnedCount() == 2U, "both handles are learned");
        set.learn(7, 10038ULL);
        check(set.knows(10058ULL) && !set.knows(10038ULL), "a known handle is not re-learned to another id");
    }

    // 5. Two writers of one child (its reply writer and its status writer):
    //    either handle's loss marks the id, either's alive signal clears it.
    {
        pf_PeerLiveness set;
        set.learn(11, 10048ULL);
        set.learn(12, 10048ULL);
        check(set.markLost(12, pf_PeerTransition::NotAlive) && set.lost(10048ULL), "the status writer's handle lost: the id is lost");
        check(set.markAlive(11) && !set.lost(10048ULL), "the reply writer's handle alive: the id is alive");
    }

    // 5b. One process, two writers: its status writer (7), then its reply writer (8), learned later. The loss of the
    //     status writer alone marks nothing -- the process still has a newer writer -- and when the process dies its
    //     reply writer's loss follows and marks it: a dead child is marked whichever of its writers is learned last.
    {
        pf_PeerLiveness set;
        set.learn(7, 10058ULL, true);
        set.learn(8, 10058ULL);
        check(set.markLost(7, pf_PeerTransition::Unmatched) && !set.lost(10058ULL),
              "the status writer's loss alone, with a later writer of the same process learned: nothing marked");
        check(set.markLost(8, pf_PeerTransition::Unmatched) && set.lost(10058ULL),
              "the same process's reply writer lost too: the child is marked");
    }

    // 6. clear() forgets everything; lostForMs reads 0 for an unmarked id and grows for a marked one.
    {
        pf_PeerLiveness set;
        set.learn(1, 10058ULL);
        set.markLost(1, pf_PeerTransition::Unmatched);
        check(set.lostForMs(10048ULL) == 0, "lostForMs of an unmarked id is 0");
        pf_TestSleepFor(std::chrono::milliseconds(20));
        check(set.lostForMs(10058ULL) >= 20, "lostForMs grows from the mark");
        set.clear();
        check(set.learnedCount() == 0U && set.lostCount() == 0U && !set.lost(10058ULL), "clear(): empty");
    }

    // 7. Written and read from two threads at once: no tear (a smoke test of the mutex).
    {
        pf_PeerLiveness set;
        set.learn(5, 10058ULL);
        std::thread writer([&set]()
        {
            for (int i = 0; i < 2000; ++i)
            {
                set.markLost(5, pf_PeerTransition::Unmatched);
                set.markAlive(5);
            }
        });
        std::size_t reads = 0U;
        for (int i = 0; i < 2000; ++i)
        {
            (void)set.lost(10058ULL);
            (void)set.lostAmong({10058ULL, 10048ULL});
            ++reads;
        }
        writer.join();
        check(reads == 2000U && !set.lost(10058ULL), "two threads: 2000 reads beside 2000 mark/clear pairs, the id alive at the end");
    }

    // 8. The constants beside the set: the lease the writers offer, and this host's name.
    {
        check(pf_PeerLeaseSeconds == 5, "the offered lease is 5 s");
        const std::string host = pf_PeerHostName();
        check(!host.empty(), "pf_PeerHostName() is never empty (\"unknown\" when unreadable): " + host);
    }

    // 9. THE MISSED-WINDOW SET -- a child that missed a closed
    //    window is named at once in every later inner campaign of the SAME outer
    //    campaign (the same submission token), and forgotten at the next.
    {
        pf_MissedWindowSet missed;
        check(!missed.missed("camp-a", 10048ULL), "fresh: nothing missed");
        check(missed.enter("camp-a"), "enter: a token the set does not hold is a new outer campaign");
        check(!missed.enter("camp-a"), "enter: the same token again is the same campaign");
        missed.noteMissed("camp-a", {10048ULL});
        check(missed.missed("camp-a", 10048ULL) && !missed.missed("camp-a", 10038ULL),
              "noteMissed: 10048 missed camp-a's window; 10038 did not");
        const std::vector<unsigned long long> among = missed.missedAmong("camp-a", {10038ULL, 10048ULL, 10058ULL});
        check(among.size() == 1U && among.front() == 10048ULL, "missedAmong: the one missed id, in the children's order");
        check(missed.missedAmong("camp-b", {10048ULL}).empty(), "another campaign's token: nothing missed under it");
        check(missed.enter("camp-b") && !missed.missed("camp-a", 10048ULL) && missed.size() == 0U,
              "enter(camp-b): the next outer campaign forgets camp-a's misses");
        missed.noteMissed("camp-b", {10048ULL, 10058ULL});
        check(missed.size() == 2U && missed.missed("camp-b", 10058ULL), "noteMissed under camp-b: two ids");
        missed.noteMissed("camp-c", {10038ULL});
        check(missed.size() == 1U && missed.missed("camp-c", 10038ULL) && !missed.missed("camp-c", 10048ULL),
              "noteMissed with a new token re-keys the set to it");
        missed.clear();
        check(missed.size() == 0U && !missed.missed("camp-c", 10038ULL), "clear(): empty");
    }

    // 10. A restarted child's old publication speaks for nothing: handle 101 of
    //     service 20048 is lost, the restarted child learns handle 102 (the
    //     mark clears), and 102 is lost too. 101's delayed alive signal clears
    //     nothing of 102's loss; 102's own does; 101's later unmatch marks
    //     nothing. The neighbors: a service with one handle recovers through it,
    //     and two writers of one live child (case 5) still clear each other's mark.
    {
        pf_PeerLiveness set;
        set.learn(101, 20048ULL);
        check(set.markLost(101, pf_PeerTransition::NotAlive) && set.lost(20048ULL), "the old publication 101 is lost");
        set.learn(102, 20048ULL);
        check(!set.lost(20048ULL), "the restarted child's handle 102 clears the mark");
        check(set.markLost(102, pf_PeerTransition::NotAlive), "the replacement 102 is lost");
        pf_PeerLost before;
        check(set.lost(20048ULL, before), "... service 20048 is lost");
        check(!set.markAlive(101), "the replaced handle 101 asserting liveliness clears nothing");
        pf_PeerLost after;
        check(set.lost(20048ULL, after) && after.since == before.since
                  && after.transition == pf_PeerTransition::NotAlive,
              "... 20048 is still lost, with its first loss's transition and time");
        check(set.markAlive(102) && !set.lost(20048ULL), "the replacement's own liveliness clears the loss");
        check(set.markLost(101, pf_PeerTransition::Unmatched) && !set.lost(20048ULL),
              "the replaced handle's unmatch marks nothing");
        set.learn(201, 20058ULL);
        set.markLost(201, pf_PeerTransition::NotAlive);
        check(set.markAlive(201) && !set.lost(20058ULL), "a service with one handle recovers through it");
    }

    // A child LOST in a window is remembered as lost for the whole outer campaign, whoever asks next
    {
        pf_MissedWindowSet missed;
        missed.noteLost("camp-a", 10058ULL, "unmatched");
        missed.noteMissed("camp-a", {10048ULL});
        check(missed.missed("camp-a", 10058ULL) && missed.lostHow("camp-a", 10058ULL) == "unmatched",
              "noteLost: 10058 is missed and remembered lost (unmatched)");
        check(missed.missed("camp-a", 10048ULL) && missed.lostHow("camp-a", 10048ULL).empty(),
              "a child that only missed its window is not remembered lost");
        missed.noteLost("camp-a", 10058ULL, "not_alive");
        check(missed.lostHow("camp-a", 10058ULL) == "unmatched", "the first loss is the one kept");
        check(missed.lostHow("camp-b", 10058ULL).empty(), "another campaign's token: nothing remembered under it");
        (void)missed.enter("camp-b");
        check(missed.lostHow("camp-b", 10058ULL).empty() && !missed.missed("camp-b", 10058ULL),
              "the next outer campaign forgets both");
        missed.noteLost("camp-c", 10038ULL, "departed");
        check(missed.size() == 1U && missed.lostHow("camp-c", 10038ULL) == "departed", "noteLost with a new token re-keys the set");
        missed.clear();
        check(missed.lostHow("camp-c", 10038ULL).empty(), "clear forgets how");
    }
    {
        const std::string first = "module_id=4; correlation_id=c; revision=1; window_seconds=60; reason=peer_lost; transition=unmatched; host=host-a";
        const std::string later = "module_id=4; correlation_id=c; revision=1; window_seconds=0; reason=missed_earlier_window; earlier_reason=peer_lost; transition=unmatched; host=host-a";
        const std::string missedOnly = "module_id=4; correlation_id=c; revision=1; window_seconds=0; reason=missed_earlier_window; host=host-a";
        check(pf_NotReadyDetailNamesLost(first), "a child lost in this window: the detail names it lost");
        check(pf_NotReadyDetailNamesLost(later), "a child lost in an earlier window, named at once: the detail still names it lost");
        check(!pf_NotReadyDetailNamesLost(missedOnly), "a child that only missed an earlier window is not named lost");
        check(!pf_NotReadyDetailNamesLost("module_id=4; window_seconds=60; host=reason=peer_lost"), "the words are read as a field, not anywhere in the text");
    }

    std::cout << "\nchecks=" << g_Checks << " failures=" << g_Failures << "\n";
    return g_Failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
