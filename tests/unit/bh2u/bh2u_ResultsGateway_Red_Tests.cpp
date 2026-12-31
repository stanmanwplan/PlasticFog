//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// The results byte cap, the uncorrelated NACK and the settle window.
// All three live in pf_Results_Gateway and all three are reachable through
// members the header already exposes.
//
// THE BYTE CAP SHEDS EVERY FIELD IT MAY. pf_ResultsPublisher::
// applyPayloadCaps() halves primalValues until the serialized envelope fits,
// then sheds the other variable-length fields in order of what is least
// load-bearing -- perNode, the degraded and all but the first substituted
// block (with a substitutionsTruncated count), the diagnostics last -- and an
// envelope still over PF_RESULTS_MAX_PAYLOAD_BYTES after that is refused by
// publish() rather than written.
//
// AN UNCORRELATED STATUS IS BROADCAST BUT NACKS NO CAMPAIGN. A producer that
// never saw a CID must still reach the waiting application, so the status is
// delivered to every slot; only a status that names the campaign it rejects
// records that campaign's NACK and opens its gate.
//
// A NACKED CAMPAIGN DOES NOT SIT OUT THE SETTLE WINDOW.
// pf_ResultsCollector::waitForFinal() enters its settle loop only when a
// final result is in, and a NACK is not one, so a rejected campaign that
// expected node scopes returns at once.
//
// WHAT THIS FILE CHECKS: an envelope with no primal values, made oversized by
// another field, fits the cap; the primal-value half still binds (the
// control); an uncorrelated rejection nacks neither a waiting nor an answered
// campaign; a NACKed campaign returns at once; a MIXED result survives the cap
// and encode/decode; and the drain's named origins, its waits and its bound.
// Every check passes on today's code.

#include "tests/unit/pf_TestSleep.h"
#include "pf_Clock.h"
#include "pf_Results_Gateway.h"

#include <atomic>
#include <chrono>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

// The gateway's read-back (pf_Results_Gateway.cpp).
void pf_Results_ReadBackMarkers(pf_ResultsEnvelope& envelope);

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

pf_ResultsServiceError overallValidationError()
{
    pf_ResultsServiceError error;
    error.scope = "overall";
    error.category = "validation";
    error.code = "schema.type";
    error.detail = "The submitted definition is not valid.";
    return error;
}

//---------------------------------------------------------------------------
// An envelope with NO primal values at all, made oversized by
// a field the cap does not touch.
//---------------------------------------------------------------------------
void testTheByteCapBindsWithoutPrimalValues()
{
    pf_ResultsEnvelope envelope;
    envelope.correlationId = "bh2u-ao-018";
    envelope.status = pf_SolveStatus::Feasible;

    // One diagnostic larger than the cap. A solve that produced a long
    // structured diagnostic is the cheapest route; the same overflow is
    // reachable through perNode's substitutedBlocks on a wide fan-out.
    envelope.diagnostics.push_back(
        std::string(PF_RESULTS_MAX_PAYLOAD_BYTES + 1024U, 'd'));

    const std::size_t before = envelope.serialize().size();
    pf_ResultsPublisher::applyPayloadCaps(envelope);
    const std::size_t after = envelope.serialize().size();

    std::cout << "      cap = " << PF_RESULTS_MAX_PAYLOAD_BYTES
              << " bytes; envelope " << before << " -> " << after << " bytes\n";

    check(after <= PF_RESULTS_MAX_PAYLOAD_BYTES,
          "applyPayloadCaps() brings an envelope with no primal "
          "values under PF_RESULTS_MAX_PAYLOAD_BYTES, as its own header says it "
          "does -- rather than handing an oversized sample to the writer");
}

//---------------------------------------------------------------------------
// The control: the cap's primal-value half works, and must keep working.
//---------------------------------------------------------------------------
void testThePrimalValueCapStillBinds()
{
    pf_ResultsEnvelope envelope;
    envelope.correlationId = "bh2u-ao-018-control";
    for (std::size_t i = 0U; i < PF_RESULTS_MAX_PRIMAL_VALUES + 10U; ++i)
    {
        pf_ResultsVariable variable;
        variable.name = "x" + std::to_string(i);
        variable.value = 1.0;
        envelope.primalValues.push_back(variable);
    }

    pf_ResultsPublisher::applyPayloadCaps(envelope);
    check(envelope.primalValues.size() <= PF_RESULTS_MAX_PRIMAL_VALUES,
          "control: the entry cap still trims primalValues");
    check(envelope.primalValuesTruncated,
          "control: and still says so");
    check(envelope.serialize().size() <= PF_RESULTS_MAX_PAYLOAD_BYTES,
          "control: the capped envelope is under the byte bound");
}

//---------------------------------------------------------------------------
// Two campaigns in one collector, one uncorrelated overall-validation
// rejection. Only a campaign the rejection is actually about may be nacked.
//---------------------------------------------------------------------------
void testAnUncorrelatedNackDoesNotPoisonEveryCampaign()
{
    pf_ResultsCollector collector;
    collector.expect("campaign-A");
    collector.expect("campaign-B");

    // campaign-B has already been answered: its solve finished and its final
    // envelope is in. A rejection that arrives afterwards, for somebody else's
    // submission, must not be reported as B's outcome either.
    pf_ResultsEnvelope finalForB;
    finalForB.correlationId = "campaign-B";
    finalForB.scope = "overall";
    finalForB.isFinal = true;
    finalForB.status = pf_SolveStatus::Optimal;
    finalForB.objectiveValue = 11.0;
    collector.onEnvelope(finalForB);

    collector.onServiceStatus(std::string(), overallValidationError());

    pf_CampaignResults resultsB;
    const bool finalArrivedForB = collector.waitForFinal(
        "campaign-B", std::chrono::seconds(0), resultsB);

    std::cout << "      campaign-B: haveFinal=" << (resultsB.haveFinal ? 1 : 0)
              << " nacked=" << (resultsB.nacked ? 1 : 0)
              << " serviceErrors=" << resultsB.serviceErrors.size() << "\n";

    check(finalArrivedForB && resultsB.haveFinal,
          "control: campaign-B's own final envelope is still delivered");
    check(!resultsB.nacked,
          "control: a campaign that already has a final result is not nacked");

    // The case that matters: campaign-A is still waiting for a solve of its own
    // that is proceeding normally, and must not be told its submission is
    // rejected.
    pf_CampaignResults resultsA;
    const bool finalArrivedForA = collector.waitForFinal(
        "campaign-A", std::chrono::seconds(0), resultsA);

    std::cout << "      campaign-A: haveFinal=" << (resultsA.haveFinal ? 1 : 0)
              << " nacked=" << (resultsA.nacked ? 1 : 0)
              << " serviceErrors=" << resultsA.serviceErrors.size() << "\n";

    check(!finalArrivedForA,
          "campaign-A has no final result yet");
    check(!resultsA.serviceErrors.empty(),
          "campaign-A is TOLD about the uncorrelated status -- carrying "
          "the record is what the broadcast is for, and that half is right");
    check(!resultsA.nacked,
          "but an uncorrelated rejection must not be recorded as "
          "campaign-A's OWN nack, because nothing establishes that it was about "
          "campaign-A's submission");
}

//---------------------------------------------------------------------------
// A NACKed campaign that expected node scopes must return at once.
//---------------------------------------------------------------------------
void testANackDoesNotSitOutTheSettleWindow()
{
    pf_ResultsCollector collector;
    collector.expect("campaign-N");
    collector.onServiceStatus("campaign-N", overallValidationError());

    const std::chrono::milliseconds settleWindow(2000);

    const pf_RawClock::time_point startedAt =
        pf_RawClock::now();
    pf_CampaignResults results;
    const bool finalArrived = collector.waitForFinal(
        "campaign-N", std::chrono::seconds(30), results, 2U, settleWindow);
    const std::chrono::milliseconds elapsed =
        std::chrono::duration_cast<std::chrono::milliseconds>(
            pf_RawClock::now() - startedAt);

    std::cout << "      settle window " << settleWindow.count()
              << " ms; waitForFinal returned after " << elapsed.count() << " ms\n";

    check(!finalArrived, "a nacked campaign reports no final result");
    check(results.nacked, "and it is marked nacked");

    check(elapsed < settleWindow,
          "a NACKed campaign returns as soon as the NACK is in, rather "
          "than polling out the whole settle window for node scopes no mid will "
          "ever answer");
}

//---------------------------------------------------------------------------
// THE CODEC CAP PROBE: an Optimal envelope with ONE
// substituted block, made oversized by a diagnostic of
// PF_RESULTS_MAX_PAYLOAD_BYTES + 1 bytes. The cap sheds the substitution list
// on its way to the diagnostics, so a pricingDistributed() that read only
// substitutedBlocks.empty() would serialise the MIXED result DISTRIBUTED.
// It must read mixed before the cap, after it, and after encode/decode.
//---------------------------------------------------------------------------
void testMixedSurvivesThePayloadCap()
{
    pf_ResultsEnvelope envelope;
    envelope.correlationId = "env1-rv-004";
    envelope.status = pf_SolveStatus::Optimal;
    pf_ResultsSubstitution block;
    block.blockId = 1;
    block.subproblemServiceId = 10058ULL;
    block.cause = "reported_failure";
    block.mechanism = "dip_cbc_fallback";
    block.policy = "substitute";
    envelope.substitutedBlocks.push_back(block);
    envelope.diagnostics.push_back(std::string(PF_RESULTS_MAX_PAYLOAD_BYTES + 1U, 'd'));

    const std::string before = envelope.pricingProvenance();
    const std::size_t beforeBytes = envelope.serialize().size();
    pf_ResultsPublisher::applyPayloadCaps(envelope);
    const std::string afterCap = envelope.pricingProvenance();
    const std::string payload = envelope.serialize();
    pf_ResultsEnvelope decoded;
    const pf_Status parsed = pf_ResultsEnvelope::parse(payload, decoded);
    const std::string afterDecode = parsed ? decoded.pricingProvenance() : std::string("unparsed");
    std::string notes;
    for (const std::string& note : decoded.diagnostics) notes += "[" + note + "]";

    std::cout << "      cap: before=" << before << " bytes=" << beforeBytes
              << " after=" << afterCap << " bytes=" << payload.size()
              << " decoded=" << afterDecode
              << " substitutions=" << decoded.substitutedBlocks.size()
              << " diagnostics=" << notes << "\n";
    check(before == "mixed", "the envelope is mixed before the cap");
    check(afterCap == "mixed", "it is still mixed after applyPayloadCaps()");
    check(afterDecode == "mixed", "and after encode/decode");
    check(payload.size() <= PF_RESULTS_MAX_PAYLOAD_BYTES, "and it fits the cap");

    // The count is a FIELD. Set by the cap, carried as the
    // marker, read back by the decoder; pricingDistributed() reads it.
    std::cout << "      one-record probe after the cap substitutionsTruncated="
              << envelope.substitutionsTruncated << "\n";
    check(envelope.substitutionsTruncated == 0U, "the one-record probe sheds none (field 0 after the cap)");
    pf_ResultsEnvelope three;
    three.correlationId = "env1b-f6a";
    three.status = pf_SolveStatus::Optimal;
    for (int b = 0; b < 3; ++b)
    {
        block.blockId = b;
        three.substitutedBlocks.push_back(block);
    }
    three.diagnostics.push_back(std::string(PF_RESULTS_MAX_PAYLOAD_BYTES + 1U, 'd'));
    pf_ResultsPublisher::applyPayloadCaps(three);
    pf_ResultsEnvelope threeDecoded;
    const pf_Status threeParsed = pf_ResultsEnvelope::parse(three.serialize(), threeDecoded);
    pf_Results_ReadBackMarkers(threeDecoded);
    std::cout << "      capped substitutions=" << three.substitutedBlocks.size()
              << " substitutionsTruncated=" << three.substitutionsTruncated
              << " decoded substitutionsTruncated=" << threeDecoded.substitutionsTruncated << "\n";
    check(three.substitutionsTruncated == 2U,
          "the cap sets substitutionsTruncated (3 records, 1 kept, 2 shed)");
    check(threeParsed && threeDecoded.substitutionsTruncated == 2U,
          "encode/decode reads the marker back into the field");
    pf_ResultsEnvelope shedAll = threeDecoded;
    shedAll.substitutedBlocks.clear();
    check(!shedAll.pricingDistributed(),
          "pricingDistributed() reads the count: an emptied list with a shed count is still mixed");
}

} // namespace

//---------------------------------------------------------------------------
// THE DRAIN: the origins a final envelope names, and the
// settle window's wait for a record of each one's own.
//---------------------------------------------------------------------------
pf_ResultsEnvelope unboundedEnvelope(const std::string& correlationId)
{
    // unb-dw's envelope, as the root writes it: the producer named, the
    // terminal's block named by its subproblem service, no serviceErrors.
    pf_ResultsEnvelope envelope;
    envelope.correlationId = correlationId;
    envelope.scope = "overall";
    envelope.isFinal = true;
    envelope.status = pf_SolveStatus::Error;
    envelope.producerServiceId = 1038U;
    envelope.diagnostics.push_back("produced by RMP module 382725431342964922 on RMP service 1038");
    envelope.diagnostics.push_back(
        "solver.block_unbounded: block 0 (subproblem service 20048) was proved unbounded by its "
        "highs engine at round 2; this master carries no rays (BND-D), so the campaign ends with "
        "this named error");
    envelope.diagnostics.push_back("absent=objectiveValue,bestBound,gap");
    return envelope;
}

pf_ResultsServiceError leafRecord(std::uint64_t serviceId)
{
    pf_ResultsServiceError record;
    record.originServiceId = serviceId;
    record.scope = "subproblem:" + std::to_string(serviceId);
    record.category = "solver";
    record.code = "solver.block_unbounded";
    record.detail = "the local subproblem solve proved its block unbounded";
    return record;
}

void testTheNamedOrigins()
{
    const std::vector<std::string> unbounded = pf_ResultsCollector::namedOrigins(unboundedEnvelope("c"));
    check(unbounded == std::vector<std::string>{"20048"},
          "unb-dw's envelope names one origin, 20048 (its diagnostics' subproblem "
          "service), and never its producer 1038");

    pf_ResultsEnvelope refusal;
    refusal.producerServiceId = 1038U;
    pf_ResultsServiceError relayed;
    relayed.scope = "overall";
    relayed.detail = "origin=subproblem:20048; child_service_id=20048; phase=readiness; submission=ab";
    refusal.serviceErrors.push_back(relayed);
    pf_ResultsServiceError nested;
    nested.detail = "origin=subproblem:1048/subproblem:20038; child_service_id=1048";
    refusal.serviceErrors.push_back(nested);
    pf_ResultsServiceError notOrigins;
    notOrigins.detail = "origin=arrival; next_child_service_id=777; child_service_id=1038";
    refusal.serviceErrors.push_back(notOrigins);
    refusal.diagnostics.push_back("unsettled=subproblem:10058 at round 3");
    refusal.diagnostics.push_back("origin=node:/plant/line_m");
    const std::vector<std::string> named = pf_ResultsCollector::namedOrigins(refusal);
    std::string list;
    for (const std::string& origin : named) list += origin + " ";
    std::cout << "      named: " << list << "\n";
    check(named == std::vector<std::string>{"20048", "20038", "1048", "10058"},
          "origin= and child_service_id= in serviceErrors (a path names its last "
          "service; one origin once), subproblem:<id> in the diagnostics; not origin=arrival, "
          "not next_child_service_id=, not the producer, not a diagnostic's origin=");

    pf_ResultsEnvelope clean;
    clean.producerServiceId = 1038U;
    clean.diagnostics.push_back("produced by RMP module 1 on RMP service 1038");
    check(pf_ResultsCollector::namedOrigins(clean).empty(), "a clean envelope names no origin");

    check(pf_ResultsCollector::originHeard("20048", {leafRecord(20048U)})
          && !pf_ResultsCollector::originHeard("20038", {leafRecord(20048U)}),
          "a service id is heard by originServiceId");
}

void testTheDrainWaitsForTheNamedLeaf()
{
    pf_ResultsCollector collector;
    collector.expect("campaign-U");
    collector.onEnvelope(unboundedEnvelope("campaign-U"));

    // The leaf's record lands 150 ms after the root's envelope; uncorrelated,
    // as a leaf's records are.
    std::thread leaf([&collector]() {
        pf_TestSleepFor(std::chrono::milliseconds(150));
        collector.onServiceStatus(std::string(), leafRecord(20048U));
    });
    const pf_RawClock::time_point startedAt = pf_RawClock::now();
    pf_CampaignResults results;
    const bool finalArrived = collector.waitForFinal(
        "campaign-U", std::chrono::seconds(5), results, 0U, std::chrono::milliseconds(2000));
    const long long elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        pf_RawClock::now() - startedAt).count();
    leaf.join();
    std::cout << "      drained " << results.drainHave << " of " << results.drainNamed << " in "
              << results.drainMs << " ms; returned after " << elapsed << " ms\n";
    check(finalArrived && results.serviceErrors.size() == 1U && results.serviceErrors[0].originServiceId == 20048U,
          "the leaf's record that landed after the envelope is in the results");
    check(results.drainNamed == 1U && results.drainHave == 1U && results.drainMs >= 100 && elapsed < 1500,
          "the drain waited for it and ended the moment it was in, not at the window");
}

// The root's failing envelope names EVERY
// block whose unbounded terminal it read (unb-dw's two leaves), so the drain
// waits for a record from each -- the second origin's record arriving after
// the first one's is in the results, which a one-origin envelope could leave
// behind (measured: 2 runs of 61, and 2 of 20).
void testTheDrainWaitsForEveryNamedLeaf()
{
    pf_ResultsEnvelope envelope = unboundedEnvelope("campaign-B");
    envelope.diagnostics[1] =
        "solver.block_unbounded: block 0 (subproblem service 20048) was proved unbounded by its "
        "highs engine at round 2; block 1 (subproblem service 20038) was proved unbounded by its "
        "highs engine too; this master carries no rays (BND-D), so the campaign ends with this "
        "named error";
    check(pf_ResultsCollector::namedOrigins(envelope) == std::vector<std::string>({"20048", "20038"}),
          "an envelope that names two unbounded blocks names both origins");

    pf_ResultsCollector collector;
    collector.expect("campaign-B");
    collector.onEnvelope(envelope);
    // THE ORDER OF ARRIVAL, not a figure
    // of wall clock. The leaves' thread reads, just before it hands in the
    // second origin's record, whether the drain has already returned.
    std::atomic<bool> drainReturned{false};
    bool returnedBeforeSecond = true;
    std::thread leaves([&collector, &drainReturned, &returnedBeforeSecond]() {
        pf_TestSleepFor(std::chrono::milliseconds(50));
        collector.onServiceStatus(std::string(), leafRecord(20048U));
        pf_TestSleepFor(std::chrono::milliseconds(150));
        returnedBeforeSecond = drainReturned.load();
        collector.onServiceStatus(std::string(), leafRecord(20038U));
    });
    pf_CampaignResults results;
    const bool finalArrived = collector.waitForFinal(
        "campaign-B", std::chrono::seconds(5), results, 0U, std::chrono::milliseconds(2000));
    drainReturned.store(true);
    leaves.join();
    bool have48 = false;
    bool have38 = false;
    for (const pf_ResultsServiceError& record : results.serviceErrors)
    {
        if (record.originServiceId == 20048U) have48 = true;
        if (record.originServiceId == 20038U) have38 = true;
    }
    std::cout << "      two named: drained " << results.drainHave << " of " << results.drainNamed << " in "
              << results.drainMs << " ms\n";
    check(finalArrived && have48 && have38 && results.drainNamed == 2U && results.drainHave == 2U,
          "the second origin's record, arriving after the first one's, is in the results");
    check(!returnedBeforeSecond,
          "the drain had not returned when the second origin's record was handed in");
}

void testTheDrainIsBounded()
{
    pf_ResultsCollector collector;
    collector.expect("campaign-S");
    collector.onEnvelope(unboundedEnvelope("campaign-S"));
    const pf_RawClock::time_point startedAt = pf_RawClock::now();
    pf_CampaignResults results;
    const bool finalArrived = collector.waitForFinal(
        "campaign-S", std::chrono::seconds(5), results, 0U, std::chrono::milliseconds(300));
    const long long elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        pf_RawClock::now() - startedAt).count();
    std::cout << "      a silent leaf: drained " << results.drainHave << " of " << results.drainNamed
              << " in " << results.drainMs << " ms (window 300)\n";
    check(finalArrived && results.drainNamed == 1U && results.drainHave == 0U
          && elapsed >= 280 && elapsed < 1500,
          "a named leaf that never answers costs the window and no more; the final is still returned");
}

void testACleanCampaignDoesNotWait()
{
    pf_ResultsCollector collector;
    collector.expect("campaign-C");
    pf_ResultsEnvelope clean;
    clean.correlationId = "campaign-C";
    clean.scope = "overall";
    clean.isFinal = true;
    clean.status = pf_SolveStatus::Optimal;
    clean.producerServiceId = 1038U;
    clean.diagnostics.push_back("produced by RMP module 1 on RMP service 1038");
    collector.onEnvelope(clean);
    const pf_RawClock::time_point startedAt = pf_RawClock::now();
    pf_CampaignResults results;
    const bool finalArrived = collector.waitForFinal(
        "campaign-C", std::chrono::seconds(5), results, 0U, std::chrono::milliseconds(2000));
    const long long elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        pf_RawClock::now() - startedAt).count();
    check(finalArrived && results.drainMs == -1 && elapsed < 100,
          "a clean campaign names nothing, drains nothing and returns at once");

    // A record already in before the envelope: the drain ends at its first look.
    pf_ResultsCollector early;
    early.expect("campaign-E");
    early.onServiceStatus(std::string(), leafRecord(20048U));
    early.onEnvelope(unboundedEnvelope("campaign-E"));
    pf_CampaignResults earlyResults;
    (void)early.waitForFinal("campaign-E", std::chrono::seconds(5), earlyResults, 0U, std::chrono::milliseconds(2000));
    check(earlyResults.drainHave == 1U && earlyResults.drainMs >= 0 && earlyResults.drainMs < 100,
          "a named record that landed first drains at once");

    // No settle window (the command and update paths): no drain.
    pf_ResultsCollector noWindow;
    noWindow.expect("campaign-W");
    noWindow.onEnvelope(unboundedEnvelope("campaign-W"));
    pf_CampaignResults noWindowResults;
    (void)noWindow.waitForFinal("campaign-W", std::chrono::seconds(0), noWindowResults);
    check(noWindowResults.drainMs == -1, "a wait without a settle window does not drain");
}

int main()
{
    std::cout << "bh2u_ResultsGateway_Red tests: the byte cap binds without "
                 "primalValues, an uncorrelated status NACKs no campaign, and a "
                 "NACKed campaign does not wait out the settle window\n";

    testTheByteCapBindsWithoutPrimalValues();
    testThePrimalValueCapStillBinds();
    testAnUncorrelatedNackDoesNotPoisonEveryCampaign();
    testANackDoesNotSitOutTheSettleWindow();
    testMixedSurvivesThePayloadCap();
    testTheNamedOrigins();
    testTheDrainWaitsForTheNamedLeaf();
    testTheDrainWaitsForEveryNamedLeaf();
    testTheDrainIsBounded();
    testACleanCampaignDoesNotWait();

    std::cout << g_Checks << " checks, " << g_Failures << " failures\n";
    if (g_Failures != 0)
    {
        std::cout << "bh2u_ResultsGateway_Red: RED (the findings reproduce)\n";
        return 1;
    }
    std::cout << "bh2u_ResultsGateway_Red: GREEN (the findings do not reproduce)\n";
    return 0;
}
