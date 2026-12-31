//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// The child's price-sample rule, pf_PriceWatermark.
//
//   1. A sample of a campaign the face did not adopt is dropped
//      (ForeignSubmission) and moves no watermark -- the shape where the
//      previous campaign's master prices iteration 2 after the child adopted
//      the next campaign, whose round 1 must then still be accepted.
//   2. The adopted campaign's samples are judged by the watermark:
//      strictly newer passes, anything else is Stale, the IDL's
//      wraparound passes.
//   3. Before the first adoption every sample is foreign; a tokened sample
//      never matches a tokenless campaign or the reverse; two tokenless ends
//      (the legacy path, no correlation id anywhere) match each other.
//   4. campaignOf(): a module's CID submission when it has one, else its
//      pf.submission token. campaignOfCorrelationId() is the results
//      gateway's rule and is pinned where the
//      gateway is linked: pf_ClientIdentity_Tests.
//   5. The adoption forgets the watermark whatever the machine's state
//      (at a mid's upward face too).
//   6. The boundary travels with its request (judgeRequest(), decided where
//      the sample is accepted): an earlier campaign's request still queued
//      with the same key and iteration never takes the next campaign's
//      boundary, and two boundaries queued back to back are both kept.
//      Run alone:  pf_PriceWatermark_Tests queued_boundary
//
// Standard library only, like pf_ReplyDeadline_Tests.

#include "pf_PriceWatermark.h"

#include <cstdlib>
#include <iostream>
#include <string>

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

const pf_PriceWatermark::Key kKey(6677461468151123730ULL, 1038ULL, 3585616134930020195ULL, 10058ULL);
const std::string kCampaign1 = "0e788ab29877572f";
const std::string kCampaign2 = "ca4093537d2a7c7f";

void testForeignSampleMovesNoWatermark()
{
    pf_PriceWatermark face;
    unsigned long last = 0UL;

    face.adopt(kCampaign1);
    check(face.judge(kKey, kCampaign1, 1UL, last) == pf_PriceSampleVerdict::Accepted,
        "campaign 1's round 1 is accepted by a face that adopted campaign 1");

    // The child adopts campaign 2.
    face.adopt(kCampaign2);

    // Campaign 1's master is still pricing: iteration 2 through 5.
    for (unsigned long iteration = 2UL; iteration <= 5UL; ++iteration)
    {
        check(face.judge(kKey, kCampaign1, iteration, last) == pf_PriceSampleVerdict::ForeignSubmission,
            "a sample of the previous campaign is foreign to the adopted one");
    }
    check(face.watermark(kKey) == 0UL, "the foreign samples moved no watermark");

    check(face.judge(kKey, kCampaign2, 1UL, last) == pf_PriceSampleVerdict::Accepted,
        "campaign 2's round 1 is accepted after campaign 1's foreign rounds");
    check(last == 0UL, "the accepted round 1 was measured against an untouched watermark");
    check(face.watermark(kKey) == 1UL, "the accepted round is the new watermark");
}

// The previous campaign (here, or at a mid's upward face) ended
// by the failure row, the machine rests in st_NONE, and no halt block runs
// to reset the watermark. The reset is the adoption's own:
// campaign 2's round 2 -- the round campaign 1 last reached -- is accepted.
void testTheAdoptionForgetsTheWatermark()
{
    pf_PriceWatermark face;
    unsigned long last = 0UL;
    face.adopt(kCampaign1);
    check(face.judge(kKey, kCampaign1, 1UL, last) == pf_PriceSampleVerdict::Accepted
            && face.judge(kKey, kCampaign1, 2UL, last) == pf_PriceSampleVerdict::Accepted,
        "campaign 1 reaches iteration 2");
    check(face.watermark(kKey) == 2UL, "campaign 1 ends at watermark 2");

    face.adopt(kCampaign2);
    check(face.watermark(kKey) == 0UL, "the adoption forgets the watermark");
    check(face.judge(kKey, kCampaign2, 2UL, last) == pf_PriceSampleVerdict::Accepted && last == 0UL,
        "campaign 2's iteration 2 is accepted, not stale against campaign 1's");

    // Re-adopting the SAME campaign (an update's module at a mid, whose CID
    // is the campaign's) is still a boundary: the watermark restarts.
    face.adopt(kCampaign2);
    check(face.watermark(kKey) == 0UL, "a re-adoption of the same campaign forgets the watermark too");

    // clearMarks() (the abandon path) forgets the marks and keeps the campaign.
    check(face.judge(kKey, kCampaign2, 5UL, last) == pf_PriceSampleVerdict::Accepted,
        "the campaign runs on");
    face.clearMarks();
    check(face.watermark(kKey) == 0UL && face.adopted() && face.campaign() == kCampaign2,
        "clearMarks forgets the watermark and keeps the adopted campaign");
}

void testTheWatermarkInsideTheCampaign()
{
    pf_PriceWatermark face;
    unsigned long last = 0UL;
    face.adopt(kCampaign1);

    check(face.judge(kKey, kCampaign1, 3UL, last) == pf_PriceSampleVerdict::Accepted,
        "the first sample for a key passes");
    check(face.judge(kKey, kCampaign1, 3UL, last) == pf_PriceSampleVerdict::Stale && last == 3UL,
        "a repeat is stale, and the record names the watermark");
    check(face.judge(kKey, kCampaign1, 2UL, last) == pf_PriceSampleVerdict::Stale,
        "an older iteration is stale");
    check(face.judge(kKey, kCampaign1, 4UL, last) == pf_PriceSampleVerdict::Accepted,
        "a newer iteration passes");
    check(face.watermark(kKey) == 4UL, "the watermark is the newest accepted");

    // The IDL's wraparound.
    pf_PriceWatermark wrap;
    wrap.adopt(kCampaign1);
    check(wrap.judge(kKey, kCampaign1, 0xFFFFFFF0UL, last) == pf_PriceSampleVerdict::Accepted,
        "a count near the top of the range passes first");
    check(wrap.judge(kKey, kCampaign1, 1UL, last) == pf_PriceSampleVerdict::Accepted,
        "the wraparound to the bottom of the range is a fresh sequence");

    // Another key is its own watermark.
    const pf_PriceWatermark::Key otherKey(6677461468151123730ULL, 1038ULL, 1ULL, 10048ULL);
    check(face.judge(otherKey, kCampaign1, 1UL, last) == pf_PriceSampleVerdict::Accepted,
        "a second key's first sample passes");
}

void testNothingBeforeAnAdoptionAndTheEmptyToken()
{
    unsigned long last = 0UL;

    pf_PriceWatermark fresh;
    check(!fresh.adopted(), "a face starts with no campaign adopted");
    check(fresh.judge(kKey, kCampaign1, 1UL, last) == pf_PriceSampleVerdict::ForeignSubmission,
        "a tokened sample before any adoption is dropped");
    check(fresh.judge(kKey, std::string(), 1UL, last) == pf_PriceSampleVerdict::ForeignSubmission,
        "a tokenless sample before any adoption is dropped");
    check(fresh.watermark(kKey) == 0UL, "and neither moved a watermark");

    pf_PriceWatermark tokened;
    tokened.adopt(kCampaign1);
    check(tokened.judge(kKey, std::string(), 1UL, last) == pf_PriceSampleVerdict::ForeignSubmission,
        "a tokenless sample does not match a tokened campaign");

    pf_PriceWatermark legacy;
    legacy.adopt(std::string());
    check(legacy.judge(kKey, kCampaign1, 1UL, last) == pf_PriceSampleVerdict::ForeignSubmission,
        "a tokened sample does not match a tokenless campaign");
    check(legacy.judge(kKey, std::string(), 1UL, last) == pf_PriceSampleVerdict::Accepted,
        "the legacy path: a tokenless sample matches a tokenless campaign");
}

void testCampaignOf()
{
    check(pf_PriceWatermark::campaignOf(kCampaign1, kCampaign2) == kCampaign1,
        "a module with a CID: its submission field is the campaign");
    check(pf_PriceWatermark::campaignOf(std::string(), kCampaign2) == kCampaign2,
        "a module without a CID (a leaf's): its pf.submission token is the campaign");
    check(pf_PriceWatermark::campaignOf(std::string(), std::string()).empty(),
        "a module with neither (the legacy path): the empty token");
    // The submission-field rule is the gateway's, and its four checks are in
    // pf_ClientIdentity_Tests.
    check(pf_PriceWatermark::sameCampaign(kCampaign1, kCampaign1)
            && !pf_PriceWatermark::sameCampaign(kCampaign1, kCampaign2)
            && !pf_PriceWatermark::sameCampaign(kCampaign1, std::string()),
        "sameCampaign is equality of the two tokens");
}

} // namespace

// A LEAF FINISHES THE CAMPAIGN IT IS IN. While a
// module of campaign 2 is held, campaign 1's samples are still accepted and a
// third campaign's are foreign; the first sample of campaign 2 is the
// boundary -- adopted, accepted as the first of its key, and named once by
// takeBoundary() for exactly that (key, iteration) -- after which campaign 1's
// samples are foreign. release() and adopt() end a hold.
void testTheHeldCampaignAndItsBoundary()
{
    pf_PriceWatermark face;
    unsigned long last = 0UL;
    const std::string kCampaign3 = "3a3a3a3a3a3a3a3a";

    face.adopt(kCampaign1);
    check(face.judge(kKey, kCampaign1, 1UL, last) == pf_PriceSampleVerdict::Accepted,
        "campaign 1's round 1 is accepted");
    face.hold(kCampaign2);
    check(face.holding() && face.heldCampaign() == kCampaign2 && face.campaign() == kCampaign1,
        "a held module names its campaign; the adopted campaign stands");
    check(face.judge(kKey, kCampaign1, 2UL, last) == pf_PriceSampleVerdict::Accepted
            && face.campaign() == kCampaign1 && face.watermark(kKey) == 2UL,
        "the campaign in progress is still answered while a module is held");
    check(!face.takeBoundary(kKey, 2UL), "no boundary before a sample of the held campaign");
    check(face.judge(kKey, kCampaign3, 1UL, last) == pf_PriceSampleVerdict::ForeignSubmission
            && face.campaign() == kCampaign1 && face.holding(),
        "a sample of a third campaign is foreign, and the hold stands");
    check(face.judge(kKey, kCampaign2, 1UL, last) == pf_PriceSampleVerdict::Accepted
            && face.campaign() == kCampaign2 && !face.holding() && face.watermark(kKey) == 1UL,
        "the first sample of the held campaign is the boundary: adopted and accepted");
    check(!face.takeBoundary(kKey, 2UL), "the boundary names its own sample only");
    check(face.takeBoundary(kKey, 1UL), "the boundary names the sample that crossed it");
    check(!face.takeBoundary(kKey, 1UL), "...once");
    check(face.judge(kKey, kCampaign1, 3UL, last) == pf_PriceSampleVerdict::ForeignSubmission,
        "after the boundary the previous campaign's sample is foreign");

    face.hold(kCampaign1);
    face.release();
    check(!face.holding()
            && face.judge(kKey, kCampaign1, 5UL, last) == pf_PriceSampleVerdict::ForeignSubmission,
        "a released hold releases nothing");
    face.hold(kCampaign1);
    face.adopt(kCampaign3);
    check(!face.holding() && face.campaign() == kCampaign3, "an adoption ends a hold");
}

// EVERY OTHER NODE HOLDS. Two more submissions
// arrive while campaign 1 is served: both are queued, in arrival order, and
// campaign 1's samples are still accepted. The first sample of campaign 3 --
// the root starts campaigns in submission order, so campaign 2's never came
// here -- is campaign 3's boundary: adopted, accepted, named once by
// takeBoundary(); campaign 2 (queued BEFORE it) is forgotten, campaign 4
// (queued AFTER it) still waits for its own first sample, which is then its
// boundary. A queued hold is not a pause's hold, a campaign queued twice is
// queued once, and an adoption ends the queue.
void testTheQueuedCampaignsAndTheirBoundaries()
{
    pf_PriceWatermark face;
    unsigned long last = 0UL;
    const std::string kCampaign3 = "3a3a3a3a3a3a3a3a";
    const std::string kCampaign4 = "4b4b4b4b4b4b4b4b";

    face.adopt(kCampaign1);
    check(face.judge(kKey, kCampaign1, 1UL, last) == pf_PriceSampleVerdict::Accepted,
        "campaign 1's round 1 is accepted");
    face.hold(kCampaign2, true);
    face.hold(kCampaign3, true);
    face.hold(kCampaign3, true);
    face.hold(kCampaign4, true);
    check(!face.holding() && face.queuedCampaigns().size() == 3U
            && face.queuedCampaigns().front() == kCampaign2 && face.campaign() == kCampaign1,
        "three campaigns queued once each, oldest first; no pause hold; campaign 1 stands");
    check(face.judge(kKey, kCampaign1, 2UL, last) == pf_PriceSampleVerdict::Accepted,
        "campaign 1's round 2 is still accepted while others are queued");
    check(!face.takeBoundary(kKey, 2UL), "no boundary before a sample of a queued campaign");
    check(face.judge(kKey, "5c5c5c5c5c5c5c5c", 1UL, last) == pf_PriceSampleVerdict::ForeignSubmission,
        "a sample of a campaign neither served nor queued is foreign");

    check(face.judge(kKey, kCampaign3, 1UL, last) == pf_PriceSampleVerdict::Accepted
            && face.campaign() == kCampaign3 && face.watermark(kKey) == 1UL,
        "the first sample of a queued campaign is its boundary: adopted and accepted");
    check(face.queuedCampaigns().size() == 1U && face.queuedCampaigns().front() == kCampaign4,
        "the campaign queued before it is forgotten, the one after it still waits");
    check(face.takeBoundary(kKey, 1UL), "the boundary names the sample that crossed it");
    check(!face.takeBoundary(kKey, 1UL), "...once");
    check(face.judge(kKey, kCampaign1, 3UL, last) == pf_PriceSampleVerdict::ForeignSubmission
            && face.judge(kKey, kCampaign2, 1UL, last) == pf_PriceSampleVerdict::ForeignSubmission,
        "after the boundary campaign 1's and the forgotten campaign 2's samples are foreign");
    check(face.judge(kKey, kCampaign3, 2UL, last) == pf_PriceSampleVerdict::Accepted
            && !face.takeBoundary(kKey, 2UL),
        "inside campaign 3 a sample is accepted as before and crosses no boundary");

    check(face.judge(kKey, kCampaign4, 1UL, last) == pf_PriceSampleVerdict::Accepted
            && face.campaign() == kCampaign4 && face.queuedCampaigns().empty()
            && face.takeBoundary(kKey, 1UL),
        "campaign 4's first sample is its own boundary; nothing is queued after it");

    face.hold(kCampaign1, true);
    face.adopt(kCampaign2);
    check(face.queuedCampaigns().empty() && face.campaign() == kCampaign2,
        "an adoption ends the queue");
    face.hold(kCampaign3, true);
    face.hold(kCampaign4);
    check(face.holding() && face.heldCampaign() == kCampaign4 && face.queuedCampaigns().size() == 1U,
        "the pause hold and the queue stand side by side");
}

// A request as the leaf's event loop receives it: accepted by the listener (judgeRequest(), under the
// listener's mutex) and queued with the boundary decision made there; the loop adopts the held module only for
// a request whose decision says it crossed the boundary, whenever it takes the request up.
struct QueuedRequest
{
    pf_PriceSampleVerdict verdict = pf_PriceSampleVerdict::ForeignSubmission;
    unsigned long iter = 0UL;
    bool boundary = false;
};

QueuedRequest accept(pf_PriceWatermark& face, const std::string& campaign, unsigned long iter)
{
    QueuedRequest request;
    request.iter = iter;
    unsigned long last = 0UL;
    request.verdict = face.judgeRequest(kKey, campaign, iter, last, request.boundary);
    return request;
}

bool crossesBoundaryWhenTaken(pf_PriceWatermark&, const QueuedRequest& request)
{
    return request.boundary;
}

// Campaign A is served and B's update is held. A/1 and then B/1 -- the same key, both round 1 -- are accepted
// before the loop takes either up: A/1 is not the boundary, B/1 is (B adopted at its acceptance), so the loop
// answers A/1 with A's module and adopts B's for B/1. Two queued campaigns B and C, each first asked at round
// 1, keep a boundary each. The neighbor: inside one campaign the first request is the boundary and the next is
// not; the legacy path (no token anywhere) crosses none.
void testTheBoundaryTravelsWithItsRequest()
{
    const std::string kCampaignA = "aaaaaaaaaaaaaaaa";
    const std::string kCampaignB = "bbbbbbbbbbbbbbbb";
    const std::string kCampaignC = "cccccccccccccccc";
    {
        pf_PriceWatermark face;
        face.adopt(kCampaignA);
        face.hold(kCampaignB);
        const QueuedRequest a1 = accept(face, kCampaignA, 1UL);
        const QueuedRequest b1 = accept(face, kCampaignB, 1UL);
        check(a1.verdict == pf_PriceSampleVerdict::Accepted && b1.verdict == pf_PriceSampleVerdict::Accepted
                && face.campaign() == kCampaignB,
            "A/1 and B/1 are both accepted; B is adopted at B/1");
        check(!crossesBoundaryWhenTaken(face, a1),
            "A/1, taken up after B/1 was accepted, does not cross B's boundary: it is answered with A's module");
        check(crossesBoundaryWhenTaken(face, b1), "B/1 crosses it: B's module is adopted for B/1");
        check(!face.takeBoundary(kKey, 1UL), "no boundary is left behind for a later question about round 1");
    }
    {
        pf_PriceWatermark face;
        face.adopt(kCampaignA);
        face.hold(kCampaignB, true);
        face.hold(kCampaignC, true);
        const QueuedRequest b1 = accept(face, kCampaignB, 1UL);
        const QueuedRequest c1 = accept(face, kCampaignC, 1UL);
        check(b1.verdict == pf_PriceSampleVerdict::Accepted && c1.verdict == pf_PriceSampleVerdict::Accepted
                && face.campaign() == kCampaignC,
            "B/1 and C/1 of two queued campaigns are both accepted");
        check(crossesBoundaryWhenTaken(face, b1) && crossesBoundaryWhenTaken(face, c1),
            "each keeps its own boundary: B's module is adopted for B/1 and C's for C/1");
    }
    {
        pf_PriceWatermark face;
        face.adopt(kCampaignA);
        face.hold(kCampaignB);
        const QueuedRequest b1 = accept(face, kCampaignB, 1UL);
        const QueuedRequest b2 = accept(face, kCampaignB, 2UL);
        check(crossesBoundaryWhenTaken(face, b1) && !crossesBoundaryWhenTaken(face, b2)
                && b2.verdict == pf_PriceSampleVerdict::Accepted,
            "inside one campaign the first request is the boundary and the next is not");
    }
    {
        pf_PriceWatermark face;
        face.adopt("");
        const QueuedRequest legacy = accept(face, "", 1UL);
        check(legacy.verdict == pf_PriceSampleVerdict::Accepted && !crossesBoundaryWhenTaken(face, legacy),
            "the legacy path's request is accepted and crosses no boundary");
    }
}

int main(int argc, char** argv)
{
    if (argc > 1 && std::string(argv[1]) == "queued_boundary")
    {
        testTheBoundaryTravelsWithItsRequest();
        std::cout << "pf_PriceWatermark queued_boundary passed (" << g_Checks << " checks)\n";
        return 0;
    }
    testForeignSampleMovesNoWatermark();
    testTheAdoptionForgetsTheWatermark();
    testTheWatermarkInsideTheCampaign();
    testNothingBeforeAnAdoptionAndTheEmptyToken();
    testCampaignOf();
    testTheHeldCampaignAndItsBoundary();
    testTheQueuedCampaignsAndTheirBoundaries();
    testTheBoundaryTravelsWithItsRequest();

    std::cout << "pf_PriceWatermark tests passed (" << g_Checks << " checks)\n";
    return 0;
}
