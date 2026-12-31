//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// THE CLIENT'S IDENTITY.
//
// THE CORRELATION ID. The collector completes on any envelope, and nacks on
// any overall transport/validation status, whose correlation id it expects
// (pf_Results_Gateway.cpp onEnvelope, onServiceStatus). An id made of the
// definition hash, the application id and a counter that is 1 in every
// process would be ONE id for two processes that submit one definition under
// one application id, and the second would complete on the first one's
// campaign; so the id's last field is the submission token each process
// draws (pf_Results_MakeCorrelationId).
//
// THE UTILIZE REPLY. The Register's UTILIZE writer is TRANSIENT_LOCAL and the
// reply carries no request id, so a durable copy of the previous
// application's reply can land after gate.reset(); a listener that opened the
// registry gate on any UTILIZE once its slot is set would open it on the
// previous application's map (pf_AppService_Commands_Listener.cpp,
// cmd_UTILIZE, calls pf_Utilize::acceptReply).
//
// This target links pf_Results_Gateway.cpp and pf_Utilize.cpp; no DDS entity
// is created.
//
// pf_PriceWatermark::campaignOfCorrelationId() is the gateway's rule, one
// copy, pinned here where the gateway links; and an update's answer, under its
// own `.upd-<token>` correlation, is never filed as the running campaign's
// record.

#include "pf_PriceWatermark.h"
#include "pf_ProblemInput.h"
#include "pf_Results_Gateway.h"
#include "pf_Submit_Flow.h"
#include "pf_SyncGate.h"
#include "pf_Utilize.h"

#include <algorithm>

#include <chrono>
#include <iostream>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

// The command's enumeration (pf_Results_Gateway.cpp), the
// list pf_App --command acknowledges and appends from.
std::vector<pf_ResultsEnvelope> pf_Results_CommandEnvelopes(const pf_CampaignResults& results);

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

// THE ID ONE PROCESS MINTS for pf_003_nested at revision 1 under application
// 1012: pf_Submit_Flow.cpp's rule, pf_Results_MakeCorrelationId, with the
// submission token that process drew. (A per-process counter in that field
// would be 1 in every process, and both processes would mint
// "pf_003_nested@r1.7ee44c6f15d8-1012.1".)
std::string mintForProcess(const std::string& processLabel)
{
    (void)processLabel;
    return pf_Results_MakeCorrelationId(
        "pf_003_nested", 1ULL, "7ee44c6f15d8a9b0", 1012ULL, pf_Results_MakeSubmissionToken());
}

pf_ResultsEnvelope overallFinal(const std::string& correlationId, double objective, std::uint32_t rounds)
{
    pf_ResultsEnvelope envelope;
    envelope.correlationId = correlationId;
    envelope.scope = "overall";
    envelope.isFinal = true;
    envelope.status = pf_SolveStatus::Optimal;
    envelope.objectiveValue = objective;
    envelope.rounds = rounds;
    envelope.producerServiceId = 1038U;
    return envelope;
}

pf_ResultsServiceError windowExhausted()
{
    pf_ResultsServiceError error;
    error.originServiceId = 1038U;
    error.scope = "overall";
    error.category = "transport";
    error.code = "transport.window_exhausted";
    error.detail = "block=0; round=2; cause=window_exhausted";
    return error;
}

//---------------------------------------------------------------------------
// Application 2 waits for its own campaign; application 1's campaign,
// left behind by a client that left, finishes first.
//---------------------------------------------------------------------------
void testAForeignFinalDoesNotComplete()
{
    const std::string app1Id = mintForProcess("app1");
    const std::string app2Id = mintForProcess("app2");
    std::cout << "      app1 id " << app1Id << "\n      app2 id " << app2Id << "\n";
    check(app1Id != app2Id, "two processes' submissions of one definition mint two ids");

    pf_ResultsCollector collector;
    collector.expect(app2Id);

    collector.onEnvelope(overallFinal(app1Id, 4.0, 7U));
    pf_CampaignResults afterForeign;
    const bool completedOnForeign = collector.waitForFinal(app2Id, std::chrono::seconds(0), afterForeign);
    std::cout << "      after campaign 1's final: haveFinal=" << (afterForeign.haveFinal ? 1 : 0)
              << " rounds=" << afterForeign.overall.rounds
              << " foreignSubmissions=" << afterForeign.foreignSubmissions << "\n";
    check(!completedOnForeign && !afterForeign.haveFinal,
          "campaign 1's final does not complete application 2");
    check(afterForeign.foreignSubmissions == 1U,
          "and the drop is recorded against application 2's slot (results.foreign_submission)");

    // The interim and node envelopes the collector gathers: dropped the same way.
    pf_ResultsEnvelope interim = overallFinal(app1Id, 4.5, 3U);
    interim.isFinal = false;
    collector.onEnvelope(interim);
    pf_ResultsEnvelope node = overallFinal(app1Id, 1.0, 3U);
    node.scope = "node:line_m";
    collector.onEnvelope(node);
    pf_CampaignResults afterMore;
    (void)collector.waitForFinal(app2Id, std::chrono::seconds(0), afterMore);
    check(afterMore.interim.empty() && afterMore.nodeResults.empty() && afterMore.foreignSubmissions == 3U,
          "campaign 1's interim and node envelopes are dropped and recorded too");

    // An envelope of a DIFFERENT definition or application is not a foreign
    // submission of this campaign: it is dropped silently, as before.
    collector.onEnvelope(overallFinal(
        pf_Results_MakeCorrelationId("pf_001", 1ULL, "0123456789ab", 1012ULL, "00ab"), 2.0, 1U));
    pf_CampaignResults afterOther;
    (void)collector.waitForFinal(app2Id, std::chrono::seconds(0), afterOther);
    check(!afterOther.haveFinal && afterOther.foreignSubmissions == 3U,
          "another definition's envelope is dropped without a foreign-submission record");

    collector.onEnvelope(overallFinal(app2Id, 5.0, 4U));
    pf_CampaignResults own;
    const bool completedOnOwn = collector.waitForFinal(app2Id, std::chrono::seconds(0), own);
    check(completedOnOwn && own.haveFinal && own.overall.objectiveValue == 5.0 && own.overall.rounds == 4U,
          "application 2 completes on its own final (objective 5, 4 rounds)");
}

//---------------------------------------------------------------------------
// The status twin: campaign 1's terminal status
// is not application 2's rejection.
//---------------------------------------------------------------------------
void testAForeignStatusDoesNotNack()
{
    const std::string app1Id = mintForProcess("app1");
    const std::string app2Id = mintForProcess("app2");

    pf_ResultsCollector collector;
    collector.expect(app2Id);
    collector.onServiceStatus(app1Id, windowExhausted());

    pf_CampaignResults results;
    (void)collector.waitForFinal(app2Id, std::chrono::seconds(0), results);
    std::cout << "      after campaign 1's window_exhausted: nacked=" << (results.nacked ? 1 : 0) << "\n";
    check(!results.nacked,
          "campaign 1's transport.window_exhausted is not application 2's nack");
}

//---------------------------------------------------------------------------
// The id's parts and what an update and a command address.
//---------------------------------------------------------------------------
void testTheIdNamesItsSubmission()
{
    const std::string token = pf_Results_MakeSubmissionToken();
    const std::string id = pf_Results_MakeCorrelationId("pf_003_nested", 2ULL, "7ee44c6f15d8a9b0", 1012ULL, token);
    check(id == "pf_003_nested@r2.7ee44c6f15d8-1012." + token, "id: <problemId>@r<rev>.<hash12>-<appId>.<submission>");
    check(pf_Results_SubmissionOf(id) == token, "id: the submission field reads back as the token");
    check(pf_Results_CampaignOf(id) == "pf_003_nested@r2.7ee44c6f15d8-1012.", "id: the campaign part is the id less its submission");
    check(pf_Results_SubmissionOf(id + ".cmd-pause_c1") == token
              && pf_Results_CampaignOf(id + ".cmd-pause_c1") == pf_Results_CampaignOf(id),
          "id: a command's id keeps the campaign's submission");
    check(pf_Results_SubmissionOf("campaign-A").empty() && pf_Results_CampaignOf("previous").empty(),
          "id: a string that is not a minted id has no parts");
    check(pf_Results_MakeSubmissionToken() != pf_Results_MakeSubmissionToken(),
          "id: two draws of the token differ");

    const std::string recorded = pf_Results_MakeCorrelationId("pf_003_nested", 1ULL, "7ee44c6f15d8", 1012ULL, token);
    const std::string recomputed = pf_Results_MakeCorrelationId("pf_003_nested", 2ULL, "0badc0ffee00", 1012ULL, "1");
    check(pf_Results_AddressedCorrelationId(recorded, recomputed) == recorded,
          "update/command: the id addressed is the one the snapshot recorded (the update keeps addressing its campaign)");
    check(pf_Results_AddressedCorrelationId(std::string(), recomputed) == recomputed,
          "update/command: a snapshot that records no id falls back to the recomputation");
}

//---------------------------------------------------------------------------
// THE LISTENER'S UTILIZE RULE, pf_Utilize::acceptReply (the commands
// listener calls it for every cmd_UTILIZE and writes the records). It
// compares the reply with the request this application made; a rule that
// compared nothing (a ready flag left set reset, the N/S options stored, the
// flag set, the gate opened) would let the stale reply open the gate.
//---------------------------------------------------------------------------
void testAStaleReplyDoesNotOpenTheGate()
{
    pf_Utilize utilize;
    pf_SyncGate gate;

    // Before this application has asked for anything, no reply is its own.
    const pf_UtilizeReplyOutcome early =
        utilize.acceptReply({{"N", "cell_c1"}, {"S", "10048"}, {"REQ", "aaaa"}}, &gate);
    check(!early.accepted && !gate.isOpen() && early.expectedRequestId.empty(),
          "with no request outstanding, a durable reply is dropped");

    // This application's query goes out as request "bbbb" (pf_Submit_Flow.cpp
    // resolveQueries: the expected id set, the gate reset, the flag cleared).
    utilize.setExpectedRequest("bbbb");
    gate.reset();
    utilize.setReady(false);

    // The durable copy of the PREVIOUS application's reply lands first.
    const pf_UtilizeReplyOutcome stale =
        utilize.acceptReply({{"N", "cell_c1"}, {"S", "10048"}, {"REQ", "aaaa"}}, &gate);
    const bool openedOnStale = gate.isOpen();
    std::cout << "      after the previous application's reply: gate open=" << (openedOnStale ? 1 : 0)
              << " map size=" << utilize.getUtilizeMap()->size() << "\n";
    check(!openedOnStale, "a reply to another request does not open the registry gate");
    check(!stale.accepted && stale.requestId == "aaaa" && stale.expectedRequestId == "bbbb"
              && !utilize.getReady() && utilize.getUtilizeMap()->empty(),
          "and it changes nothing; the outcome names both ids (registry.stale_reply)");

    // A reply that carries no request id is no answer to this query either.
    const pf_UtilizeReplyOutcome bare = utilize.acceptReply({{"N", "cell_c1"}, {"S", "10047"}}, &gate);
    check(!bare.accepted && !gate.isOpen(), "a reply without REQ does not open the gate");

    const pf_UtilizeReplyOutcome own =
        utilize.acceptReply({{"N", "cell_c1"}, {"S", "10049"}, {"REQ", "bbbb"}}, &gate);
    const auto map_ptr = utilize.getUtilizeMap();
    const auto found = map_ptr->find("cell_c1");
    check(gate.isOpen() && found != map_ptr->end() && found->second == 10049ULL && map_ptr->size() == 1U,
          "the reply to this application's own request opens the gate with its own map");
    check(own.accepted && !own.staleReadyReset && utilize.getReady(),
          "accepted, the ready flag set, no stale-ready warning");

    // A true duplicate of the own reply still takes the old path (the warning).
    const pf_UtilizeReplyOutcome duplicate =
        utilize.acceptReply({{"N", "cell_c1"}, {"S", "10049"}, {"REQ", "bbbb"}}, &gate);
    check(duplicate.accepted && duplicate.staleReadyReset,
          "a duplicate of the own reply is accepted with the stale-ready warning");

    check(pf_Utilize::makeRequestId() != pf_Utilize::makeRequestId() && pf_Utilize::makeRequestId().size() == 16U,
          "request ids are 64 random bits in hex");
}

// A request_results whose target is the mid line_m (1048)
// is answered by the mid's own final envelope, scoped node:line_m. The
// collector files it under nodeResults; the command must collect it, count it
// as the mid's acknowledgement (matched by producer) and append it.
void testACommandCollectsTheMidsNodeEnvelope()
{
    pf_ResultsCollector collector;
    const std::string campaign = mintForProcess("app");
    collector.expect(campaign);

    pf_ResultsEnvelope node = overallFinal(campaign, 3.0, 2U);
    node.scope = "node:line_m";
    node.producerServiceId = 1048U;
    collector.onEnvelope(node);

    pf_CampaignResults results;
    (void)collector.waitForFinal(campaign, std::chrono::seconds(0), results);
    const std::vector<pf_ResultsEnvelope> collected = pf_Results_CommandEnvelopes(results);
    bool acknowledged = false;
    for (const pf_ResultsEnvelope& reply : collected)
    {
        if (reply.producerServiceId == 1048U) acknowledged = true;
    }
    std::cout << "      nodeResults=" << results.nodeResults.size()
              << " collectedEnvelopes=" << collected.size() << "\n";
    check(results.nodeResults.size() == 1U,
          "the collector filed the mid's final envelope under nodeResults");
    check(collected.size() == 1U && collected[0].scope == "node:line_m",
          "the command collects the mid's final node:line_m envelope (it is what gets appended)");
    check(acknowledged, "and it acknowledges the mid, matched by its producer 1048");
    check(!results.haveFinal, "a node envelope still does not complete the campaign");
}

// A status record of ANOTHER submission of the awaited
// definition is dropped and counted (results.foreign_submission, as for an
// envelope); a record under a command id derived from this submission's own
// id -- a command's acknowledgement -- is neither filed nor called foreign.
void testAForeignStatusRecordIsNamed()
{
    pf_ResultsCollector collector;
    const std::string campaign = mintForProcess("app2");
    const std::string other = mintForProcess("app1");
    collector.expect(campaign);

    pf_ResultsServiceError record;
    record.originServiceId = 10048U;
    record.category = "solver";
    record.code = "solver.subproblem_substituted";
    record.scope = "subproblem:1048/subproblem:10048";
    collector.onServiceStatus(other + ".cmd-pf_003_resume_line_m", record);

    pf_CampaignResults results;
    (void)collector.waitForFinal(campaign, std::chrono::seconds(0), results);
    check(results.serviceErrors.empty() && results.foreignSubmissions == 1U,
          "another submission's status record is dropped and counted as foreign");

    collector.onServiceStatus(campaign + ".cmd-pf_003_pause_plant", record);
    (void)collector.waitForFinal(campaign, std::chrono::seconds(0), results);
    check(results.serviceErrors.empty() && results.foreignSubmissions == 1U,
          "a command record of this submission is not filed and not called foreign");

    collector.onServiceStatus(campaign, record);
    (void)collector.waitForFinal(campaign, std::chrono::seconds(0), results);
    check(results.serviceErrors.size() == 1U,
          "the campaign's own record is filed");
}

// THE COLLECTOR'S NACK RULE, pinned. The overall-problem
// service's NACK is scope `overall`, category `validation` or `transport`.
// The collector ends a campaign on it only when it names that campaign: an
// empty correlation is filed as a diagnostic on every slot and ends nothing,
// so a client would wait to its window. The rule is right; the listener's
// NACK carries the campaign's correlation.
pf_ResultsServiceError overallNack(const std::string& code, const std::string& category)
{
    pf_ResultsServiceError error;
    error.originServiceId = 1018U;
    error.scope = "overall";
    error.category = category;
    error.code = code;
    error.detail = "overall_problem_id=1";
    return error;
}

void testAnOverallNackEndsOnlyItsOwnCampaign()
{
    const std::string campaign = mintForProcess("app");

    {
        pf_ResultsCollector collector;
        collector.expect(campaign);
        collector.onServiceStatus(std::string(), overallNack("data.invalid", "validation"));
        pf_CampaignResults results;
        (void)collector.waitForFinal(campaign, std::chrono::seconds(0), results);
        std::cout << "      R0 empty-CID nack: errors=" << results.serviceErrors.size()
                  << " nacked=" << (results.nacked ? 1 : 0) << "\n";
        check(!results.nacked && results.serviceErrors.size() == 1U,
              "an overall validation NACK with an EMPTY correlation is a diagnostic, nacked=0");
    }
    {
        pf_ResultsCollector collector;
        collector.expect(campaign);
        collector.onServiceStatus(campaign, overallNack("data.invalid", "validation"));
        pf_CampaignResults results;
        (void)collector.waitForFinal(campaign, std::chrono::seconds(0), results);
        std::cout << "      R0 correlated nack: errors=" << results.serviceErrors.size()
                  << " nacked=" << (results.nacked ? 1 : 0) << "\n";
        check(results.nacked && results.nack.code == "data.invalid",
              "the same NACK correlated to the campaign ends it, nacked=1");
    }
    {
        pf_ResultsCollector collector;
        collector.expect(campaign);
        collector.onServiceStatus(std::string(), overallNack("data.invalid", "validation"));
        collector.onServiceStatus(campaign, overallNack("transport.write_failed", "transport"));
        pf_CampaignResults results;
        (void)collector.waitForFinal(campaign, std::chrono::seconds(0), results);
        std::cout << "      R0 broadcast beside correlated: errors=" << results.serviceErrors.size()
                  << " nacked=" << (results.nacked ? 1 : 0) << " nack.code=" << results.nack.code << "\n";
        check(results.nacked && results.nack.code == "transport.write_failed"
                  && results.serviceErrors.size() == 2U,
              "an unrelated empty-CID broadcast beside a correlated NACK: nacked=1 by the "
              "correlated one, the broadcast a diagnostic");
    }
}

// THE REGISTER REQUEST'S EXIT. resolveQueries() (pf_Submit_Flow.cpp) returns
// an exit, not a bool: a bool would send a PF_COMMANDS write failure and an
// unanswered request both to the caller's exit_PlacementUnresolved (5), and
// the contract gives a transport failure 6. The shortfall keeps 8 (the control).
void testTheRegisterRequestExitCodes()
{
    const int transport = pf_RegisterQueryExitCode(pf_RegisterQueryOutcome::TransportFailed);
    const int shortfall = pf_RegisterQueryExitCode(pf_RegisterQueryOutcome::Shortfall);
    const int unanswered = pf_RegisterQueryExitCode(pf_RegisterQueryOutcome::Unanswered);
    const int resolved = pf_RegisterQueryExitCode(pf_RegisterQueryOutcome::Resolved);
    std::cout << "      transport=" << transport << " shortfall=" << shortfall
              << " unanswered=" << unanswered << " resolved=" << resolved << "\n";
    check(transport == 6, "a Register-request write failure exits 6 (exit_Transport)");
    check(shortfall == 8, "a count shortfall still exits 8 (exit_ServicesUnavailable)");
    check(unanswered == 6 && resolved == 0,
          "an unanswered Register request exits 6 (exit_Transport), and a "
          "resolved query is not an exit");
}

//---------------------------------------------------------------------------
// ONE RULE, ONE SPELLING. The watermark's campaign token of a correlation id
// is pf_Results_SubmissionOf's, on the gateway's own cases' ids, and an
// update's `.upd-<token>` id names its campaign.
//---------------------------------------------------------------------------
void testTheWatermarkReadsTheSharedRule()
{
    const std::string minted = "pf_003_nested@r1.7ee44c6f15d8-1012.0e788ab29877572f";
    check(pf_PriceWatermark::campaignOfCorrelationId(minted) == "0e788ab29877572f"
              && pf_PriceWatermark::campaignOfCorrelationId(minted) == pf_Results_SubmissionOf(minted),
          "a minted id's campaign token is its submission field, the gateway's rule");
    check(pf_PriceWatermark::campaignOfCorrelationId(minted + ".cmd-3") == "0e788ab29877572f",
          "a command's .cmd-<id> suffix does not change the campaign token");
    check(pf_PriceWatermark::campaignOfCorrelationId(minted + ".upd-c68dc83c6c024764") == "0e788ab29877572f"
              && pf_Results_CampaignOf(minted + ".upd-c68dc83c6c024764") == pf_Results_CampaignOf(minted),
          "an update's .upd-<token> suffix names the same campaign");
    check(pf_PriceWatermark::campaignOfCorrelationId("wb_003_repeat@r1.265f3b944c3b-1012.").empty(),
          "an id with an empty submission field has no token");
    check(pf_PriceWatermark::campaignOfCorrelationId("previous").empty()
              && pf_PriceWatermark::campaignOfCorrelationId(std::string()).empty()
              && pf_PriceWatermark::campaignOfCorrelationId("p@r1.abc-10x2.tok").empty(),
          "a string that is not a minted id has no token");
}

//---------------------------------------------------------------------------
// The update's answer is the update's. The overall
// service answers an update under the update's own `.upd-<token>` correlation;
// a campaign still running under the plain id never files it, and the
// updater's slot receives it and is not NACKed by it.
//---------------------------------------------------------------------------
void testAnUpdatesAnswerIsNotTheCampaigns()
{
    const std::string campaignId = mintForProcess("app1");
    const std::string updateId = campaignId + ".upd-c68dc83c6c024764";

    pf_ResultsServiceError distributed;
    distributed.category = "state";
    distributed.code = "update.distributed";
    distributed.scope = "overall";
    distributed.detail = "revision=2; modules=2";

    pf_ResultsCollector campaign;
    campaign.expect(campaignId);
    campaign.onServiceStatus(updateId, distributed);
    pf_CampaignResults campaignResults;
    (void)campaign.waitForFinal(campaignId, std::chrono::seconds(0), campaignResults);

    pf_ResultsCollector updater;
    updater.expect(updateId);
    updater.onServiceStatus(updateId, distributed);
    pf_CampaignResults updaterResults;
    (void)updater.waitForFinal(updateId, std::chrono::seconds(0), updaterResults);

    std::cout << "      campaign slot records=" << campaignResults.serviceErrors.size()
              << " updater slot records=" << updaterResults.serviceErrors.size()
              << " updater nacked=" << (updaterResults.nacked ? 1 : 0) << "\n";
    check(campaignResults.serviceErrors.empty() && !campaignResults.nacked,
          "the running campaign's collector never files the update's answer");
    check(updaterResults.serviceErrors.size() == 1U && !updaterResults.nacked
              && updaterResults.serviceErrors.front().code == "update.distributed",
          "the updater hears update.distributed under its own correlation, and it is not a NACK");
}

} // namespace

// THE SNAPSHOT'S OWN MARKER of how it is
// written, the rule pf_App --command start refuses on (pf_Submit_Flow.cpp,
// command.start_after_update). A snapshot's correlation id begins with the
// identity minted from the snapshot's own revision and content -- the
// `<problemId>@r<revision>.<hash12>-` prefix of pf_Results_MakeCorrelationId
// -- when a submission wrote it; an update's snapshot records the campaign it
// updated, minted from the revision and content before the update, and does
// not. The ids and hashes are the nested update lane's, as measured.
void testAnUpdatesSnapshotIsToldByItsOwnIdentity()
{
    const std::string revision1 = "7ee44c6f15d8b21c2d900f4ecbc45c0be41faf99b39d9ae85eb37d8f2867a835";
    const std::string revision2 = "5829450168976e15fbe481c7aedec2de8b6977a2a8847187809d237e7407b112";
    auto ownIdentity = [](const std::string& problemId, unsigned long long revision, const std::string& content)
    {
        const std::string minted = pf_Results_MakeCorrelationId(problemId, revision, content, 0ULL, std::string());
        return minted.substr(0U, minted.size() - 2U);
    };
    auto writtenBySubmission = [&](const std::string& correlationId, const std::string& problemId,
        unsigned long long revision, const std::string& content)
    {
        const std::string identity = ownIdentity(problemId, revision, content);
        return correlationId.compare(0U, identity.size(), identity) == 0;
    };

    const std::string campaign1 =
        pf_Results_MakeCorrelationId("pf_003_nested", 1ULL, revision1, 1012ULL, "a24314c463244188");
    check(ownIdentity("pf_003_nested", 1ULL, revision1) == "pf_003_nested@r1.7ee44c6f15d8-",
        "a snapshot's own identity is <problemId>@r<revision>.<hash12>-");
    check(writtenBySubmission(campaign1, "pf_003_nested", 1ULL, revision1),
        "campaign 1's snapshot (revision 1) was written by its submission");
    check(!writtenBySubmission(campaign1, "pf_003_nested", 2ULL, revision2),
        "the update's snapshot (revision 2, campaign 1's id) was written by an update");
    check(!writtenBySubmission(campaign1, "pf_003_nested", 1ULL, revision2),
        "an update that changed the content at the same revision is an update's too");
    const std::string resubmitted =
        pf_Results_MakeCorrelationId("pf_003_nested", 2ULL, revision2, 1012ULL, "8b11780c68b8c08a");
    check(writtenBySubmission(resubmitted, "pf_003_nested", 2ULL, revision2),
        "the committed definition's resubmission mints its own identity");
    const std::string hyphenated =
        pf_Results_MakeCorrelationId("idprefix-mid", 1ULL, revision1, 1012ULL, "0e788ab29877572f");
    check(writtenBySubmission(hyphenated, "idprefix-mid", 1ULL, revision1)
            && !writtenBySubmission(hyphenated, "idprefix-mid", 2ULL, revision2),
        "a problem id with '-' in it is read the same way");
}

// ONE BOUND, ONE SPELLING. kMaxServiceId
// (pf_ProblemInput.h) is the codec's refusal boundary, the client's explicit
// and local arms' (pf_Submit_Flow.cpp, which this target does not link: they
// read the same constant) and the registry's
// (pf_RegistryQueryHandler::isRepresentableId()). Pinned here: its value is
// the SQLite INTEGER maximum, and the codec refuses exactly above it -- an
// explicit id equal to it carries no placement.service_id_out_of_range, one
// more does.
void testTheServiceIdBoundHasOneSpelling()
{
    check(kMaxServiceId == static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())
              && kMaxServiceId == 9223372036854775807ULL,
          "kMaxServiceId is 2^63-1, the registry's SQLite INTEGER maximum");
    const auto document = [](const std::string& id) {
        return std::string(R"({"schemaVersion":"pf.problem_definition.v1",)"
            R"("problem":{"id":"idcap","version":"1.0.0","revision":0},)"
            R"("resources":{"models":{"m":{"language":"zimpl","source":{"text":"var x;"}}}},)"
            R"("topology":{"rootNodeId":"root","boundaries":{},"nodes":{"root":{"level":0,"role":"master",)"
            R"("services":{"priceMaster":{"modelRef":"m","placement":{"explicit":{"serviceIds":[)")
            + id + "]}}}}}}}}";
    };
    const auto refused = [&](const std::string& id) {
        pf_ProblemDefinition definition;
        pf_ProblemInput_Report report;
        pf_ProblemInput::parseProblemText(document(id), definition, report);
        for (const auto& diagnostic : report.diagnostics())
        {
            if (diagnostic.code == "placement.service_id_out_of_range") return true;
        }
        return false;
    };
    check(!refused(std::to_string(kMaxServiceId)),
          "the codec accepts an explicit service id equal to kMaxServiceId");
    check(kMaxServiceId + 1ULL == 9223372036854775808ULL && refused("9223372036854775808"),
          "the codec refuses kMaxServiceId + 1 (placement.service_id_out_of_range)");
}

//---------------------------------------------------------------------------
// WHAT THE COLLECTOR HEARD, for client.results_timeout
// -- the scopes of the records and envelopes a campaign's slot took, distinct,
// in arrival order, capped at 16 then +<n>; the admission records' word.
//---------------------------------------------------------------------------
void testTheWindowsEndSaysWhatWasHeard()
{
    const std::string id = mintForProcess("app");
    pf_ResultsCollector collector;
    collector.expect(id);
    pf_CampaignResults nothing;
    (void)collector.waitForFinal(id, std::chrono::seconds(0), nothing);
    check(pf_Results_HeardList(nothing) == "-" && nothing.heardRecords == 0U && nothing.heardEnvelopes == 0U,
          "a campaign that heard nothing names no scope (heard=-)");
    check(pf_Results_TimeoutDetail(nothing, id, 30L, "argument", 30001LL) ==
              "correlation_id=" + id + "; window_seconds=30; window_source=argument; waited_ms=30001; "
              "submission=unknown; heard=-; records=0; envelopes=0",
          "the detail's fields in order, submission=unknown with no admission record");

    pf_ResultsServiceError queued;
    queued.originServiceId = 1038U;
    queued.scope = "overall";
    queued.category = "state";
    queued.code = "state.submission_queued";
    queued.detail = "correlation_id=" + id + "; position=2; ahead=1";
    collector.onServiceStatus(id, queued);
    pf_ResultsServiceError paused = queued;
    paused.scope = "subproblem:20048";
    paused.code = "state.subproblem_paused";
    paused.detail = "round=2";
    collector.onServiceStatus(id, paused);
    pf_ResultsEnvelope interim = overallFinal(id, 3.0, 1U);
    interim.isFinal = false;
    collector.onEnvelope(interim);
    collector.onServiceStatus(id, paused);
    pf_CampaignResults heard;
    (void)collector.waitForFinal(id, std::chrono::seconds(0), heard);
    check(pf_Results_HeardList(heard) == "overall,subproblem:20048",
          "heard= lists each scope once, in arrival order");
    check(heard.heardRecords == 3U && heard.heardEnvelopes == 1U,
          "records= and envelopes= count every sample taken");
    const std::string queuedDetail = pf_Results_TimeoutDetail(heard, id, 600L, "document", 5L);
    check(queuedDetail.find("; submission=queued; heard=overall,subproblem:20048; records=3; envelopes=1; position=2")
              != std::string::npos
              && queuedDetail.size() >= 12U && queuedDetail.compare(queuedDetail.size() - 12U, 12U, "; position=2") == 0,
          "a queued submission adds position=<n> at the END");

    pf_ResultsServiceError started = queued;
    started.code = "state.submission_started";
    started.detail = "correlation_id=" + id + "; waited_ms=12";
    collector.onServiceStatus(id, started);
    collector.onServiceStatus(id, queued);
    pf_CampaignResults running;
    (void)collector.waitForFinal(id, std::chrono::seconds(0), running);
    const std::string startedDetail = pf_Results_TimeoutDetail(running, id, 30L, "argument", 30000LL);
    check(startedDetail.find("; submission=started;") != std::string::npos
              && startedDetail.find("position=") == std::string::npos,
          "once started, a later queued record does not take the word back");

    for (int i = 0; i < 20; ++i)
    {
        pf_ResultsServiceError leaf = paused;
        leaf.scope = "subproblem:" + std::to_string(30000 + i);
        collector.onServiceStatus(id, leaf);
    }
    pf_CampaignResults many;
    (void)collector.waitForFinal(id, std::chrono::seconds(0), many);
    const std::string list = pf_Results_HeardList(many);
    check(many.heardScopes.size() == 22U && list.size() > 3U && list.compare(list.size() - 3U, 3U, ",+6") == 0
              && std::count(list.begin(), list.end(), ',') == 16,
          "heard= shows 16 scopes then +<n> for the rest (" + list + ")");
}

//---------------------------------------------------------------------------
// The two other client expiries' details.
//---------------------------------------------------------------------------
void testTheClientsOtherExpiriesSayTheirWait()
{
    check(pf_Submit_Flow::registryReplyTimeoutDetail(1ULL, 30L, 30004LL) ==
              "registry_service_id=1; timeout_seconds=30; phase=registry_reply; waited_ms=30004",
          "the Register reply's record keeps its two fields and ends phase=registry_reply; waited_ms=");
    check(pf_Submit_Flow::commandNotAcknowledgedDetail(
              "limits_engine_patch_reply_5", "patch", 1U, 0U, "n0_root/1038", 5012LL, "cid.cmd-x") ==
              "command_id=limits_engine_patch_reply_5; verb=patch; targets=1; acknowledged=0; "
              "unacknowledged=n0_root/1038; waited_ms=5012; correlation_id=cid.cmd-x",
          "command.not_acknowledged names the command, the counts, the unanswered targets, the wait");
    check(pf_Submit_Flow::commandNotAcknowledgedDetail("c", "pause", 2U, 2U, "", 1LL, "").find(
              "; unacknowledged=-; waited_ms=1; correlation_id=-") != std::string::npos,
          "an empty list and an empty correlation print as -");
}

//---------------------------------------------------------------------------
// THE WINDOW AN UPDATE STAMPS.
//---------------------------------------------------------------------------
void testAnUpdateStampsTheWindowTheCampaignRanOn()
{
    using pf_Submit_Flow::previousStampedWindow;
    using pf_Submit_Flow::updateStampedWindow;
    check(updateStampedWindow("argument", 45ULL, 600L, 600L) == 45L,
          "a window from the submission's --wait is stamped again (45, not the document's 600)");
    check(updateStampedWindow("document", 600ULL, 700L, 600L) == 700L,
          "a window from the document takes the updated document's (an update that changes it applies it)");
    check(updateStampedWindow("", 0ULL, 600L, 600L) == 600L,
          "a snapshot with no recorded window leaves the document's window");

    // AN UPDATE THAT CHANGES THE WINDOW
    // APPLIES IT, whatever the snapshot's source.
    std::string source;
    check(updateStampedWindow("argument", 300ULL, 600L, 900L, &source) == 600L && source == "document",
          "argument 300, the documents 900 then 600: 600 is stamped and the snapshot records document");
    check(updateStampedWindow("argument", 300ULL, 900L, 900L, &source) == 300L && source == "argument",
          "argument 300, the documents 900 then 900: 300 is stamped and the source stays argument");
    check(updateStampedWindow("document", 900ULL, 700L, 900L, &source) == 700L && source == "document",
          "document 900, the documents 900 then 700: 700 is stamped");
    check(updateStampedWindow("", 0ULL, 700L, 900L, &source) == 700L && source == "document"
              && updateStampedWindow("", 0ULL, 600L, 600L, &source) == 600L && source == "document",
          "a snapshot with no recorded window takes the updated document's window");
    // The window changed to the very value the campaign ran on: both sides of
    // the republish comparison read 300, so the update names no module and is
    // refused exit 4 as before (an owner question: the ruling says "never
    // refused").
    check(updateStampedWindow("argument", 300ULL, 300L, 900L) == 300L
              && previousStampedWindow("argument", 300ULL, 900L) == 300L,
          "argument 300, the documents 900 then 300: both sides 300, no stamp changes");
    check(previousStampedWindow("argument", 45ULL, 600L) == 45L && previousStampedWindow("document", 600ULL, 600L) == 600L,
          "the previous revision's side is the window the snapshot recorded");
    check(previousStampedWindow("", 0ULL, 900L) == 900L,
          "without a recorded window the previous side is the previous document's");
}

//---------------------------------------------------------------------------
// A COMPLETED CAMPAIGN WITH A SUBSTITUTED
// BLOCK exits 11 in place of 0, and its record names the blocks.
//---------------------------------------------------------------------------
void testACompletedDegradedCampaignExitsEleven()
{
    using pf_Submit_Flow::completedCampaignExit;
    check(pf_Submit_Flow::exit_CompletedDegraded == 11, "exit_CompletedDegraded is 11");
    check(pf_Submit_Flow::exit_Halted == 12 && completedCampaignExit(12, false) == 12,
          "exit_Halted is 12, and a halt with a substituted block stays 12");
    check(completedCampaignExit(0, false) == 11, "optimal with a substituted block exits 11");
    check(completedCampaignExit(0, true) == 0, "optimal with every block distributed exits 0");
    check(completedCampaignExit(10, false) == 10 && completedCampaignExit(2, false) == 2
              && completedCampaignExit(7, false) == 7 && completedCampaignExit(3, false) == 3,
          "feasible and the limits keep 10, infeasible 2, an error 7, a halt as mapped");
    const std::string detail = pf_Submit_Flow::completedDegradedDetail(
        "cid", "optimal", 11, 1U, 0U, {"20048/reply_timeout"});
    check(detail == "correlation_id=cid; status=optimal; exit=11; substituted=1; truncated=0; blocks=20048/reply_timeout",
          "client.completed_degraded's detail: " + detail);
    std::vector<std::string> many;
    for (int i = 0; i < 18; ++i) many.push_back(std::to_string(1000 + i) + "/paused");
    const std::string capped = pf_Submit_Flow::completedDegradedDetail("c", "feasible", 10, 18U, 2U, many);
    check(capped.find("blocks=1000/paused,") != std::string::npos && capped.find("1015/paused,+2") != std::string::npos
              && capped.find("1016/") == std::string::npos && capped.find("; truncated=2;") != std::string::npos,
          "at most 16 blocks, then +<n>");
    check(pf_Submit_Flow::completedDegradedDetail("c", "optimal", 11, 0U, 3U, {}).find("; blocks=-") != std::string::npos,
          "only truncated substitutions list blocks=-");
}

//---------------------------------------------------------------------------
// THE REGISTER'S COUNT OF THE STALE
// SERVICES IT LEFT OUT reaches the client, and the shortfall's record says it.
//---------------------------------------------------------------------------
void testTheShortfallCountsTheStaleServices()
{
    pf_Utilize utilize;
    pf_SyncGate gate;
    utilize.setExpectedRequest("cccc");
    const pf_UtilizeReplyOutcome plain =
        utilize.acceptReply({{"N", "subs"}, {"S", "10049"}, {"REQ", "cccc"}}, &gate);
    check(plain.accepted && utilize.getLivenessExcluded() == 0ULL,
          "a reply with no LX option reads 0 left out");
    const pf_UtilizeReplyOutcome counted = utilize.acceptReply(
        {{"N", "subs"}, {"S", "10049"}, {"REQ", "cccc"}, {"LX", "S=2"}, {"LX", "R=1"}}, &gate);
    check(counted.accepted && utilize.getLivenessExcluded() == 3ULL,
          "the LX options after REQ sum per type (S=2, R=1: 3)");
    check(utilize.getUtilizeMap()->size() == 1U, "and the reply's map is what N and S say");
    const pf_UtilizeReplyOutcome foreign =
        utilize.acceptReply({{"N", "subs"}, {"REQ", "dddd"}, {"LX", "S=9"}}, &gate);
    check(!foreign.accepted && utilize.getLivenessExcluded() == 3ULL,
          "another request's reply changes no count");
    check(pf_Submit_Flow::servicesUnavailableDetail(1U, 2ULL, 1ULL, 1ULL, 5L, 0L)
              == "types=1; requested=2; available=1; liveness_excluded=1; window_seconds=5; waited_seconds=0",
          "client.services_unavailable's detail");
}

//---------------------------------------------------------------------------
// THE ROWS BEHIND THE COUNT. The
// Register names each excluded service on the reply as LXR=<id>@<host>:<age_ms>
// beside the LX count (pf_RegistryQueryHandler::reportLivenessExclusions, at
// most 16); pf_Utilize keeps them in the reply's order for exit 8's lines
// (getLivenessExcludedRows()) and skips an option it cannot parse, as the
// count's rule is -- never a throw.
//---------------------------------------------------------------------------
void testTheShortfallNamesTheStaleServices()
{
    pf_Utilize utilize;
    pf_SyncGate gate;
    utilize.setExpectedRequest("eeee");
    const pf_UtilizeReplyOutcome named = utilize.acceptReply(
        {{"N", "subs"}, {"S", "10049"}, {"REQ", "eeee"}, {"LX", "S=2"},
         {"LXR", "10058@HostB:38528"}, {"LXR", "10048@HostA:12345"}}, &gate);
    const std::vector<pf_LivenessExcludedRow> rows = utilize.getLivenessExcludedRows();
    std::cout << "      LX S=2 with two LXR options: count=" << utilize.getLivenessExcluded()
              << " rows=" << rows.size() << "\n";
    check(named.accepted && utilize.getLivenessExcluded() == 2ULL && rows.size() == 2U,
          "a reply with the LX count and two LXR options keeps two rows beside the count 2");
    check(rows.size() == 2U && rows[0].serviceId == 10058ULL && rows[0].host == "HostB" && rows[0].ageMs == 38528LL,
          "the first row is 10058 on HostB, 38528 ms old");
    check(rows.size() == 2U && rows[1].serviceId == 10048ULL && rows[1].host == "HostA" && rows[1].ageMs == 12345LL,
          "the second row is 10048 on HostA, 12345 ms old -- in the reply's order");

    // The LX count without any LXR option: the list empty, the count as before.
    const pf_UtilizeReplyOutcome countOnly = utilize.acceptReply(
        {{"N", "subs"}, {"S", "10049"}, {"REQ", "eeee"}, {"LX", "S=3"}}, &gate);
    check(countOnly.accepted && utilize.getLivenessExcluded() == 3ULL && utilize.getLivenessExcludedRows().empty(),
          "a reply with the LX count and no LXR option reads the count 3 and an empty list");

    // Malformed LXR options, as pf_Utilize.cpp's parser handles them today: no
    // '@' is skipped, no ':' is skipped, a ':' before the '@' is skipped; a
    // non-numeric age is KEPT with age 0 (strtoll reads 0); never a throw.
    const pf_UtilizeReplyOutcome malformed = utilize.acceptReply(
        {{"N", "subs"}, {"S", "10049"}, {"REQ", "eeee"}, {"LX", "S=4"},
         {"LXR", "10038DESKTOP:100"}, {"LXR", "10038@DESKTOP"}, {"LXR", "10038:5@DESKTOP"},
         {"LXR", "10038@HostA:soon"}, {"LXR", "10028@h:7"}}, &gate);
    const std::vector<pf_LivenessExcludedRow> kept = utilize.getLivenessExcludedRows();
    std::cout << "      five LXR options, three malformed: rows=" << kept.size() << "\n";
    check(malformed.accepted && utilize.getLivenessExcluded() == 4ULL && kept.size() == 2U,
          "an LXR option with no '@', no ':', or the ':' before the '@' is skipped (the count unchanged, 4)");
    check(kept.size() == 2U && kept[0].serviceId == 10038ULL && kept[0].host == "HostA" && kept[0].ageMs == 0LL,
          "a non-numeric age is kept with age 0 (strtoll), its id and host read");
    check(kept.size() == 2U && kept[1].serviceId == 10028ULL && kept[1].host == "h" && kept[1].ageMs == 7LL,
          "and the well-formed option after it is kept, in order");
}

// THE HOSTING FIGURES ON THE ENVELOPE (pf_Hosting.h): additive. An envelope
// that does not carry them serializes to the bytes it had and decodes to
// hostingPresent false; one that does carries the four under `hosting` and
// reads them back.
void testTheEnvelopeCarriesItsProducersHostingFigures()
{
    std::cout << "\n-- the envelope's hosting figures: additive, round-tripped --\n";
    const std::string id = mintForProcess("app");
    pf_ResultsEnvelope plain = overallFinal(id, 3.0, 2U);
    const std::string before = plain.serialize();
    check(before.find("hosting") == std::string::npos, "an envelope with no figures serializes with no `hosting`");
    pf_ResultsEnvelope decodedPlain;
    check(static_cast<bool>(pf_ResultsEnvelope::parse(before, decodedPlain)) && !decodedPlain.hostingPresent,
          "... and decodes to hostingPresent false");

    pf_ResultsEnvelope carried = plain;
    carried.hostingPresent = true;
    carried.memoryPeakMb = 219.4;
    carried.memoryPeakPssMb = 201.25;
    carried.clockRate = 1.0131;
    carried.discoveryBytesPerS = 34880.0;
    const std::string after = carried.serialize();
    check(after.find("\"hosting\"") != std::string::npos && after.find("\"memory_peak_mb\"") != std::string::npos &&
              after.find("\"memory_peak_pss_mb\"") != std::string::npos && after.find("\"clock_rate\"") != std::string::npos &&
              after.find("\"discovery_bytes_per_s\"") != std::string::npos,
          "an envelope with figures carries the four under `hosting`");
    pf_ResultsEnvelope decoded;
    check(static_cast<bool>(pf_ResultsEnvelope::parse(after, decoded)) && decoded.hostingPresent && decoded.memoryPeakMb == 219.4 &&
              decoded.memoryPeakPssMb == 201.25 && decoded.clockRate == 1.0131 && decoded.discoveryBytesPerS == 34880.0,
          "... and they read back to the digit");
    check(decoded.objectiveValue == 3.0 && decoded.rounds == 2U, "... with the envelope's own fields as they were");
}

int main()
{
    std::cout << "client identity tests: the collector and the id, and the "
                 "registry gate\n";

    testAForeignFinalDoesNotComplete();
    testAForeignStatusDoesNotNack();
    testTheIdNamesItsSubmission();
    testAStaleReplyDoesNotOpenTheGate();
    testACommandCollectsTheMidsNodeEnvelope();
    testAForeignStatusRecordIsNamed();
    testAnOverallNackEndsOnlyItsOwnCampaign();
    testTheRegisterRequestExitCodes();
    testTheWatermarkReadsTheSharedRule();
    testAnUpdatesAnswerIsNotTheCampaigns();
    testAnUpdatesSnapshotIsToldByItsOwnIdentity();
    testTheServiceIdBoundHasOneSpelling();
    testTheWindowsEndSaysWhatWasHeard();
    testTheClientsOtherExpiriesSayTheirWait();
    testAnUpdateStampsTheWindowTheCampaignRanOn();
    testTheShortfallCountsTheStaleServices();
    testTheShortfallNamesTheStaleServices();
    testACompletedDegradedCampaignExitsEleven();
    testTheEnvelopeCarriesItsProducersHostingFigures();

    std::cout << g_Checks << " checks, " << g_Failures << " failures\n";
    return g_Failures == 0 ? 0 : 1;
}
