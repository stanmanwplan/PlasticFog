//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// THE OVERALL-PROBLEM SERVICE'S FRONT DOOR.
//
// pf_OverallProblem_Handoff.h without a constellation: the correlation a NACK
// carries, the handoff queue from the listener to main, the
// guarded reconstruction, and the grammar of the three `ovr` chaos knobs
// the lanes arm (pf_Chaos). No DDS entity is created.

#include "tests/unit/pf_TestSleep.h"
#include "pf_Clock.h"
#include "pf_OverallProblem_Handoff.h"
#include "pf_Chaos.h"

#include <atomic>
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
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

// A complete graph in the wire's shape: "<size of .g>\n<.g><map>", the map's
// master module line carrying RT and CID the way the builder stamps them.
const char* const kCid = "smoke_d2_dw@r1.0123456789ab-1012.5f2e";

std::string mapWith(const std::string& rootLine, const std::string& zimplLine)
{
    const std::string dotG = "1 2\n1 3\n";
    const std::string map =
        "@bm\n"
        "t pf_Subprob_Module,i 10048,v 1.0.0,f L0_sub.zpl,p 0,c 30\n"
        "@em\n"
        "@bs\n"
        + zimplLine + "\n"
        "@es\n"
        "@bm\n"
        + rootLine + "\n"
        "@em\n";
    return std::to_string(dotG.size()) + "\n" + dotG + map;
}

std::string rootLine(const std::string& cid)
{
    return "t pf_Rmp_Module,i 1038,v 1.0.0,f Pf.zpl,p 0,a pf.node_role,2 master,c 30,c 20,o RT,l 1012"
           + (cid.empty() ? std::string() : ",o CID,l " + cid);
}

void testTheCorrelationIsRecovered()
{
    const std::string intact = mapWith(rootLine(kCid), "var x binary;");
    check(pf_OverallProblemCorrelationId(std::string(), intact) == kCid,
          "a first submission (no CID on the sample) NACKs with the map's CID");
    check(pf_OverallProblemCorrelationId("update@r2.aa-1012.77", intact) == "update@r2.aa-1012.77",
          "the sample's own CID option (an update's) comes first");
    check(pf_OverallProblemCorrelationId(std::string(), mapWith(rootLine(""), "var x binary;")).empty(),
          "a map with no CID (a hand-written map: pf001, pf002) recovers none -- the diagnostic case");

    // The map the map reader throws on: a line replaced by a bare @es, the module
    // line that carries the CID intact.
    std::string malformed = intact;
    const std::string::size_type zimpl = malformed.find("var x binary;");
    malformed.replace(zimpl, std::string("var x binary;").size(), "@es");
    check(pf_OverallProblemCorrelationId(std::string(), malformed) == kCid,
          "a malformed map whose master line is intact still yields the CID");

    check(pf_OverallProblemCorrelationId(std::string(), mapWith(rootLine(kCid), "# o CID,l forged")) == kCid,
          "only a module header line (the line after @bm) is read; model text is not");

    std::string twoMasters = intact + "@bm\n" + rootLine("other@r1.bb-1012.1") + "\n@em\n";
    check(pf_OverallProblemCorrelationId(std::string(), twoMasters).empty(),
          "two masters naming two CIDs are not guessed between -- empty, the diagnostic case");
    std::string twoAgreeing = intact + "@bm\n" + rootLine(kCid) + "\n@em\n";
    check(pf_OverallProblemCorrelationId(std::string(), twoAgreeing) == kCid,
          "every master naming the one CID (a mid's and the root's) recovers it");
    check(pf_OverallProblemCorrelationId(std::string(), std::string()).empty(),
          "an empty graph recovers none");

    // THE ROOT'S CID WINS. The builder stamps pf.node_level on
    // every master; the root's header line is the one at level 0. Two masters
    // naming two CIDs, the root's line carrying one: the root's is the answer.
    const std::string rootAt0 = "t pf_Rmp_Module,i 1038,v 1.0.0,f Pf.zpl,p 0,a pf.node_level,2 0,c 30,c 20,o RT,l 1012,o CID,l "
        + std::string(kCid);
    const std::string midAt1 = "t pf_Rmp_Module,i 1048,v 1.0.0,f L1_master.zpl,p 0,a pf.node_level,2 1,c 30,o RT,l 1012,o CID,l mid@r1.cc-1012.2";
    const std::string rootWins = mapWith(midAt1, "var x binary;") + "@bm\n" + rootAt0 + "\n@em\n";
    const std::string recovered = pf_OverallProblemCorrelationId(std::string(), rootWins);
    std::cout << "      two CIDs, the root's line carrying one -> '" << recovered << "'\n";
    check(recovered == kCid,
          "masters naming two CIDs, the root's (level 0) line carrying one -> the root's CID");
    check(pf_GraphMapCorrelationIdsDisagree(rootWins),
          "the disagreement is reported (the service's one diagnostic line)");
    const std::string rootNoCid = mapWith(midAt1, "var x binary;")
        + "@bm\nt pf_Rmp_Module,i 1038,v 1.0.0,f Pf.zpl,p 0,a pf.node_level,2 0,c 30,c 20,o RT,l 1012\n@em\n";
    check(pf_OverallProblemCorrelationId(std::string(), rootNoCid).empty(),
          "the root's line carrying NO CID -> empty, a mid's CID is not taken");

    // THE RECIPIENT IS THE SUBMISSION'S RT.
    check(pf_OverallProblemReturnTo(std::string(), rootWins, 77ULL) == 1012ULL,
          "the NACK's recipient is the root line's RT (1012), not the service's own id");
    check(pf_OverallProblemReturnTo("2024", rootWins, 77ULL) == 2024ULL,
          "the sample's own RT option (an update's) comes first");
    check(pf_OverallProblemReturnTo(std::string(), mapWith("t pf_Rmp_Module,i 1038,v 1.0.0,f Pf.zpl,p 0", "var x binary;"), 77ULL) == 77ULL,
          "a map whose lines carry no RT keeps the service's recipient");
    check(pf_OverallProblemReturnTo(std::string(), intact, 77ULL) == 1012ULL,
          "the map shape (no level) with one RT -> that RT");
}

void testTheQueueKeepsArrivalOrderOneInFlight()
{
    pf_SampleHandoffQueue<int> queue;
    const int kSamples = 2000;
    std::atomic<bool> inFlight{ false };
    std::atomic<int> overlaps{ 0 };
    std::vector<int> served;
    std::atomic<bool> producerDone{ false };

    std::thread producer([&]() {
        for (int i = 0; i < kSamples; i++)
        {
            queue.push(i);
            if (i % 97 == 0) std::this_thread::yield();
        }
        producerDone.store(true);
    });

    std::thread consumer([&]() {
        while (static_cast<int>(served.size()) < kSamples)
        {
            for (int sample : queue.waitAndTakeAll(std::chrono::milliseconds(50)))
            {
                if (inFlight.exchange(true)) overlaps++;
                served.push_back(sample);
                inFlight.store(false);
            }
        }
    });

    producer.join();
    consumer.join();

    bool ordered = static_cast<int>(served.size()) == kSamples;
    for (int i = 0; ordered && i < kSamples; i++) ordered = (served[i] == i);
    std::cout << "      queue: pushed=" << kSamples << " served=" << served.size()
              << " overlaps=" << overlaps.load() << "\n";
    check(ordered, "pushed on one thread, drained on another, every sample served in arrival order");
    check(overlaps.load() == 0, "one sample in flight at a time, as the one consumer's loop serves them in turn");

    const auto before = pf_RawClock::now();
    const std::vector<int> none = queue.waitAndTakeAll(std::chrono::milliseconds(100));
    const auto waited = pf_RawClock::now() - before;
    check(none.empty() && waited >= std::chrono::milliseconds(90),
          "an empty queue waits its bound (how promptly main notices its stop flag) and returns nothing");

    std::thread late([&]() {
        pf_TestSleepFor(std::chrono::milliseconds(50));
        queue.push(7);
    });
    const auto wakeStart = pf_RawClock::now();
    const std::vector<int> woken = queue.waitAndTakeAll(std::chrono::milliseconds(5000));
    const auto wakeWaited = pf_RawClock::now() - wakeStart;
    late.join();
    check(woken.size() == 1U && woken[0] == 7 && wakeWaited < std::chrono::milliseconds(2000),
          "a push wakes the waiting drain at once, not at its bound");
}

void testTheBoundedPushAndTheOneAtATimeTake()
{
    // The RMP module handoff's half of the queue
    // (pf_Utilize_Rmp.h): a bounded push that refuses, never drops, and a take
    // of the oldest sample that never waits.
    pf_SampleHandoffQueue<int> queue;
    std::size_t depth = 0U;
    bool pushedAll = true;
    for (int i = 0; i < 3; i++)
    {
        pushedAll = queue.tryPush(i, 3U, depth) && pushedAll;
    }
    check(pushedAll && depth == 3U && queue.size() == 3U,
          "three pushes under a bound of 3 are all queued (depth 3)");
    check(!queue.tryPush(99, 3U, depth) && depth == 3U && queue.size() == 3U,
          "a fourth push is refused, nothing is queued and nothing is dropped (depth 3)");
    int taken = -1;
    std::vector<int> order;
    while (queue.tryTakeOne(taken))
    {
        order.push_back(taken);
    }
    check(order == std::vector<int>({ 0, 1, 2 }), "taken oldest first, one at a time");
    check(!queue.tryTakeOne(taken) && queue.size() == 0U, "an empty queue takes nothing and does not wait");
    check(queue.tryPush(7, 0U, depth) && depth == 1U, "a bound of 0 is no bound");
}

void testTheGuardNacksAndServesTheNext()
{
    // The drain as main runs it: a queue of maps, each reconstructed under
    // the guard; a throw is one NACK and the next sample is served.
    pf_SampleHandoffQueue<std::string> queue;
    queue.push("throw");
    queue.push("fail");
    queue.push("good");

    std::vector<std::string> nacks;
    int served = 0;
    for (const std::string& sample : queue.waitAndTakeAll(std::chrono::milliseconds(0)))
    {
        const bool read = pf_ReconstructOrNack(
            [&]() -> int {
                if (sample == "throw") throw std::runtime_error("Error: Incorrect state upon reading @es.");
                return sample == "fail" ? 1 : 0;
            },
            [&](const std::string& failure) { nacks.push_back(failure); });
        if (read) served++;
    }
    std::cout << "      guard: nacks=" << nacks.size() << " served=" << served << "\n";
    check(nacks.size() == 2U, "a throwing reader and a failing one are one NACK each");
    check(!nacks.empty() && nacks[0] == "reader_threw=Error: Incorrect state upon reading @es.",
          "the NACK's detail carries the reader's own message");
    check(nacks.size() == 2U && nacks[1] == "reader_return_code=1",
          "a nonzero return names its code");
    check(served == 1, "the next sample is served");
}

void testTheOvrKnobs()
{
    pf_Chaos chaos;
    std::string refusal;
    check(pf_Chaos::parse("reject_graph:missing_mid_master", chaos, refusal)
              && chaos.reject_graph == "missing_mid_master",
          "knob: reject_graph:missing_mid_master accepted");
    check(!pf_Chaos::parse("reject_graph:no_such_branch", chaos, refusal)
              && refusal.find("'reject_graph:no_such_branch'") != std::string::npos,
          "knob: reject_graph with a branch it does not name is refused, naming the token");
    check(!pf_Chaos::parse("reject_graph", chaos, refusal), "knob: reject_graph without a branch is refused");
    pf_Chaos unmatched;
    check(pf_Chaos::parse("reject_graph:unmatched_begin", unmatched, refusal)
              && unmatched.reject_graph == "unmatched_begin",
          "knob: reject_graph:unmatched_begin accepted");
    check(!pf_Chaos::parse("reject_graph:missing_mid_master,reject_graph:unmatched_begin", unmatched, refusal),
          "knob: reject_graph takes one word per spec (a fault named twice is refused)");
    // The word fault takes corrupt_map's `:once`.
    pf_Chaos unmatchedOnce;
    check(pf_Chaos::parse("reject_graph:unmatched_begin:once", unmatchedOnce, refusal)
              && unmatchedOnce.reject_graph == "unmatched_begin" && unmatchedOnce.reject_graph_once,
          "knob: reject_graph:unmatched_begin:once accepted, the first sample only");
    pf_Chaos missingOnce;
    check(pf_Chaos::parse("reject_graph:missing_mid_master:once", missingOnce, refusal)
              && missingOnce.reject_graph == "missing_mid_master" && missingOnce.reject_graph_once,
          "knob: reject_graph:missing_mid_master:once accepted, the first sample only");
    check(!pf_Chaos::parse("reject_graph:once", unmatchedOnce, refusal),
          "knob: reject_graph:once (no word) is refused");
    check(!pf_Chaos::parse("reject_graph:no_such_branch:once", unmatchedOnce, refusal)
              && refusal.find("'reject_graph:no_such_branch:once'") != std::string::npos,
          "knob: reject_graph:no_such_branch:once is refused, naming the token");

    pf_Chaos publish;
    check(pf_Chaos::parse("fail_module_publish:3", publish, refusal) && publish.fail_module_publish == 3UL,
          "knob: fail_module_publish:3 accepted");
    check(!pf_Chaos::parse("fail_module_publish:3:once", publish, refusal),
          "knob: fail_module_publish takes no :once");

    pf_Chaos map;
    check(pf_Chaos::parse("corrupt_map:12", map, refusal) && map.corrupt_map == 12UL && !map.corrupt_map_once,
          "knob: corrupt_map:12 accepted, every sample");
    pf_Chaos mapOnce;
    check(pf_Chaos::parse("corrupt_map:12:once", mapOnce, refusal) && mapOnce.corrupt_map == 12UL
              && mapOnce.corrupt_map_once,
          "knob: corrupt_map:12:once accepted, the first sample only");
    pf_Chaos bad;
    check(!pf_Chaos::parse("corrupt_map:once", bad, refusal) && !pf_Chaos::parse("corrupt_map:0:once", bad, refusal)
              && !pf_Chaos::parse("corrupt_map:12:twice", bad, refusal) && bad.corrupt_map == 0UL
              && !bad.corrupt_map_once,
          "knob: corrupt_map without a positive line, or with another suffix, is refused and sets nothing");
    check(refusal.find("and client_depart_after_campaign)") != std::string::npos
              && refusal.find("corrupt_map:<n>[:once]") != std::string::npos,
          "knob: the refusal line lists the three ovr knobs among the faults this build defines");
}

} // namespace

int main()
{
    std::cout << "overall-problem front door: the NACK's correlation, the handoff, the guard, the knobs\n";

    testTheCorrelationIsRecovered();
    testTheQueueKeepsArrivalOrderOneInFlight();
    testTheBoundedPushAndTheOneAtATimeTake();
    testTheGuardNacksAndServesTheNext();
    testTheOvrKnobs();

    std::cout << g_Checks << " checks, " << g_Failures << " failures\n";
    return g_Failures == 0 ? 0 : 1;
}
