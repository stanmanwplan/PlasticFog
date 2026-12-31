//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_MasterRules_Tests.cpp -- RULES OF WHAT A MASTER KEEPS ACROSS A MODULE, held on the master's own manager
// (pf_RmpService_Solver_Manager) where its members can be reached without a constellation.
//
// Compiled with the pf_RmpService sources and with access control off for this one file, so that a case can put the
// manager in the state a campaign left it in, give it a module, and read what it kept. The manager is constructed in
// a directory of the case's own that holds the service-id file it reads; no DDS entity is created and no campaign
// runs. A module with no model makes the setup fail further on -- after it has let go of what belongs to the module
// before, which is what a case reads.
//
//   pf_MasterRules_Tests model_change        a module's arrival drops the mid's ledger, mid-children and banked points
//   pf_MasterRules_Tests mid_word            the word a time-limited campaign left is not the next module's
//   pf_MasterRules_Tests resource_adoption   a module that makes the master resource-directed retires the price application
//   pf_MasterRules_Tests app_local_blocks    every application the manager builds is given the blocks it hosts itself
//   pf_MasterRules_Tests stale_address       a refused module's refusal is addressed to whoever sent that module
//   pf_MasterRules_Tests pause_hold          a paused master's hold ends when the campaign it holds is stopped or abandoned
//   pf_MasterRules_Tests stopped_allocation  a stopped mid answers an allocation of the stopped campaign stopped
//   pf_MasterRules_Tests allocation_retry    an allocation whose write failed is written again under the child's policy
//   pf_MasterRules_Tests mid_request_campaign a mid prices a queued request only on a module of its own campaign
//   pf_MasterRules_Tests ack_mixed_generation a control acknowledgement releases only its own child's request, though the
//                                            block map it is looked up in is another module's
//   pf_MasterRules_Tests ack_other_campaign   a control acknowledgement of another campaign releases, parks and re-includes nothing
//   pf_MasterRules_Tests abandon_in_flight    an abandon in flight while the next campaign is adopted reaches the old campaign only
//   pf_MasterRules_Tests foreign_success      a reply the table refuses keeps no account of substitutions below
//   pf_MasterRules_Tests late_account         an account of another campaign marks no application, and the listener never reaches one
//   pf_MasterRules_Tests lost_child_reason   a child lost in a readiness window reads peer_lost in every later wait of its campaign
//   pf_MasterRules_Tests child_departure     a departure marks its child lost only as its own publication's
//   pf_MasterRules_Tests partial_wait        a wait over some of a campaign's blocks leaves the others to be awaited
//   pf_MasterRules_Tests node_phase1          a node DIP stops on its time limit in phase I keeps no bound of its own
//   pf_MasterRules_Tests node_phase2          a node DIP stops on its time limit in phase II keeps its bound
//   pf_MasterRules_Tests node_gap             a node the gap rule ends keeps its bound
//
// The three node cases run DIP's own search on a three-column problem with the product's search model and node
// (pf_AlpsDecompModel), the time limit filed as the product files it (pf_FileDipCaps); no service is involved.

#include "pf_RmpService_Solver_Manager.h"
#include "pf_DecompApp.h"
#include "pf_IdentityDrops.h"
#include "pf_ReplyTable.h"
#include "pf_Results_Types.h"
#include "pf_SolverStateMachine.h"
#include "pf_SubprobEventQueue.h"
#include "pf_SubstitutionsBelow.h"
#include "pf_Utilize_SubprobSolution.h"
#include "tests/unit/pf_TestSleep.h"

#include <chrono>
#include <future>
#include <memory>
#include <thread>
#include <unordered_map>
#include "pf_Rmp_Module.h"
#include "pf_MasterRules.h"
#include "pf_AlpsDecompModel.h"
#include "pf_DipCaps.h"
#include <coin/DecompAlgoPC.h>
#include <coin/DecompApp.h>
#include <coin/DecompVar.h>
#include "pf_Command.h"
#include "pf_Child_Status_Listener.h"
#include "pf_Commands.h"

#include <coin/UtilParameters.h>

#include <fstream>
#include <iostream>
#include <set>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>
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

// The manager reads its service id from a file in the working directory: the case gets a directory of its own,
// under the directory the test is started in and the same one at every run.
bool enterOwnDirectory(const std::string& caseName)
{
    const std::string own = "pf_MasterRules_Tests.d";
    (void)::mkdir(own.c_str(), 0755);
    const std::string mine = own + "/" + caseName;
    (void)::mkdir(mine.c_str(), 0755);
    if (::chdir(mine.c_str()) != 0) return false;
    std::ofstream id("pf_Rmp_Service_Id.ini");
    id << "1038\n";
    return static_cast<bool>(id);
}

UtilParameters* newParameters()
{
    static char name[] = "pf_MasterRules_Tests";
    static char* argv[] = {name, nullptr};
    int argc = 1;
    return new UtilParameters(argc, argv);
}

void caseModelChange()
{
    if (!enterOwnDirectory("model_change")) { check(false, "the case has a directory of its own"); return; }
    pf_RmpService_Solver_Manager manager(newParameters());
    // As a mid's campaign left it: a ledger of what it replied with, the set of its children that are mids, and a
    // pool and a kept basis banked under the campaign's token.
    const std::string campaign = "C1|1038";
    manager.m_Ledger.push_back(pf_LedgerEntry());
    manager.m_LedgerKeys.insert(7ULL);
    manager.m_LedgerCampaign = campaign;
    manager.m_MidChildren.insert(10058ULL);
    manager.m_MidPool.adoptSubmission(campaign);
    manager.m_WarmBasis.submission = campaign;
    manager.m_WarmBasis.points[0].push_back(pf_PooledPoint());
    check(!manager.m_MidPool.wouldClearForSubmission(campaign), "before the module arrives, the campaign's own token keeps the pool");

    pf_Rmp_Module* const module = new pf_Rmp_Module;   // an update written into the running campaign; the manager keeps it
    const bool setUp = manager.setupRmp(module);
    std::cout << "      setup=" << (setUp ? 1 : 0) << " ledger=" << manager.m_Ledger.size() << " keys=" << manager.m_LedgerKeys.size()
              << " mid_children=" << manager.m_MidChildren.size() << "\n";
    check(manager.m_Ledger.empty() && manager.m_LedgerKeys.empty() && manager.m_LedgerCampaign.empty(),
          "the ledger of what was replied under the module before is empty: a confirmation asked now reads none of it");
    check(manager.m_MidChildren.empty(), "the mid-children of the module before are forgotten");
    check(manager.m_MidPool.wouldClearForSubmission(campaign),
          "the pool clears at the next campaign though the campaign's token is the same: its points were the model before's");
    check(manager.m_WarmBasis.clearForSubmission(campaign) && manager.m_WarmBasis.points.empty(),
          "and so does the kept basis");
    manager.releaseModules();   // the modules it adopted, let go as a service lets them go at its end
}

void caseMidWord()
{
    if (!enterOwnDirectory("mid_word")) { check(false, "the case has a directory of its own"); return; }
    pf_RmpService_Solver_Manager manager(newParameters());
    manager.m_MidAnswersBestEffort = true;   // a price campaign its time limit ended left the mid answering best_effort
    (void)manager.setupRmp(new pf_Rmp_Module);
    check(!manager.m_MidAnswersBestEffort, "after a module arrives, the word a campaign of the module before left is gone");
    manager.releaseModules();   // the modules it adopted, let go as a service lets them go at its end
}

void caseResourceAdoption()
{
    if (!enterOwnDirectory("resource_adoption")) { check(false, "the case has a directory of its own"); return; }
    UtilParameters* const parameters = newParameters();
    pf_RmpService_Solver_Manager manager(parameters);
    // the application a price-directed module is solved with
    manager.m_PfDecompApp_ptr = new pf_DecompApp(*parameters);
    manager.m_DecompApp_ptr = manager.m_PfDecompApp_ptr;

    pf_Rmp_Module* const module = new pf_Rmp_Module;
    std::vector<std::pair<std::string, std::string> > attributes;
    attributes.push_back(std::make_pair(std::string("pf.boundary.b1.paradigm"), std::string("resource_directed")));
    module->setAttributes(attributes);
    (void)manager.setupRmp(module);
    std::cout << "      application=" << (manager.m_PfDecompApp_ptr != nullptr ? "kept" : "retired") << "\n";
    check(manager.m_PfDecompApp_ptr == nullptr && manager.m_DecompApp_ptr == nullptr,
          "a module that makes the master resource-directed retires the application of the module before");
    manager.releaseModules();   // the modules it adopted, let go as a service lets them go at its end
}

void caseAppLocalBlocks()
{
    if (!enterOwnDirectory("app_local_blocks")) { check(false, "the case has a directory of its own"); return; }
    UtilParameters* const parameters = newParameters();
    pf_RmpService_Solver_Manager manager(parameters);
    manager.m_LocalBlockNumbers.insert(2);   // the setup found block 2 designated local
    pf_DecompApp app(*parameters);
    manager.giveAppItsModule(app);
    std::cout << "      local_blocks_in_app=" << app.m_LocalBlocks.size() << "\n";
    check(app.m_LocalBlocks.size() == 1U && app.m_LocalBlocks.count(2) == 1U,
          "an application the manager builds is given the blocks the master hosts itself");
    check(app.m_RmpServiceId == manager.m_RmpServiceId, "and the service's id, as the setup's application is");
}

// A module whose setup command names where its answers go: the return-to service and the correlation id.
void addressModule(pf_Rmp_Module& module, const std::string& returnTo, const std::string& correlationId)
{
    pf_Command* const setup = new pf_Command;
    setup->setCmd(pfCmd_ns::cmd_SETUP);
    if (!returnTo.empty()) setup->addCmdOption("RT", returnTo);
    if (!correlationId.empty()) setup->addCmdOption("CID", correlationId);
    pf_Commands commands;
    commands.addCommand(setup);
    module.setCommands(commands);
}

void caseStaleAddress()
{
    pf_Rmp_Module adopted;   // the module this service serves: an earlier submission's
    addressModule(adopted, "7001", "cid-served");
    pf_Rmp_Module refused;   // a stale revision another client sent
    addressModule(refused, "7002", "cid-stale-sender");
    std::uint64_t returnTo = 0U;
    std::string correlationId;
    pf_RmpService_Solver_Manager::staleRefusalAddress(&refused, &adopted, returnTo, correlationId);
    std::cout << "      return_to=" << returnTo << " correlation=" << correlationId << "\n";
    check(returnTo == 7002U && correlationId == "cid-stale-sender",
          "the refusal goes to the return-to service and the correlation id of the module that was refused");
    pf_Rmp_Module unaddressed;   // a refused module that names neither
    pf_RmpService_Solver_Manager::staleRefusalAddress(&unaddressed, &adopted, returnTo, correlationId);
    check(returnTo == 7001U && correlationId == "cid-served", "a refused module that names neither is answered at the served campaign's address");
    pf_RmpService_Solver_Manager::staleRefusalAddress(&refused, nullptr, returnTo, correlationId);
    check(returnTo == 7002U, "and a service that serves nothing yet answers the refused module's own address");
}

void casePauseHold()
{
    check(!pf_PauseHoldEnds(true, false, false, false, false), "a paused master whose campaign is live holds");
    check(pf_PauseHoldEnds(false, false, false, false, false), "a resume ends the hold");
    check(pf_PauseHoldEnds(true, true, false, false, false), "the process's own stop ends it");
    check(pf_PauseHoldEnds(true, false, true, false, false), "a root's stop of its campaign in flight ends it");
    check(pf_PauseHoldEnds(true, false, false, true, false), "a stop of the campaign a MID serves ends it: the mid is not left held");
    check(pf_PauseHoldEnds(true, false, false, false, true), "the parent's abandoning the held campaign ends it");
    check(pf_PauseHoldEndedCampaign(false, true, false) && pf_PauseHoldEndedCampaign(false, false, true),
          "and each of those ends the pause with the campaign: no round follows");
    check(!pf_PauseHoldEndedCampaign(false, false, false), "a resume ends the hold and the campaign goes on");
}

void caseStoppedAllocation()
{
    if (!enterOwnDirectory("stopped_allocation")) { check(false, "the case has a directory of its own"); return; }
    pf_RmpService_Solver_Manager manager(newParameters());
    manager.m_IsMid = true;
    manager.m_CampaignClockSubmission = "C1";   // the campaign this mid serves
    check(!manager.answerStoppedMidRequest(4UL), "a mid whose campaign is live does not answer an allocation stopped");

    pfCmd_ns::pfCmd stop;
    stop.command = pfCmd_ns::cmd_HALT;
    (void)manager.applyControlCommand(stop);   // the stop reaches the mid
    check(manager.midCampaignStopped(), "the stop marks the campaign the mid serves");
    check(manager.answerStoppedMidRequest(5UL),
          "an allocation of the stopped campaign is answered stopped at its round, as a price request is");

    manager.m_CampaignClockSubmission = "C2";   // the next campaign
    check(!manager.answerStoppedMidRequest(1UL), "an allocation of the next campaign is not");
    check(pf_MidRequestMeetsStoppedCampaign("C1", "C1") && !pf_MidRequestMeetsStoppedCampaign("C2", "C1")
              && !pf_MidRequestMeetsStoppedCampaign("", ""), "by the rule both faces ask");
}

void caseAllocationRetry()
{
    check(pf_AllocationWriteRetries(true, 3U) == 3U, "a child whose policy is retry:3 has its allocation written again up to three times");
    check(pf_AllocationWriteRetries(false, 3U) == 0U, "a child whose policy is not to retry has it written once");
    check(pf_AllocationWriteRetries(true, 0U) == 0U, "and a retry policy of no retries is no retry");
}

// One price request of \p campaign at round \p iteration, addressed to this mid (service 1038), on its queue.
void queueRequest(pf_SubprobEventQueue& queue, const std::string& campaign, unsigned long iteration)
{
    pf_ReducedCostsSnapshot request;
    request.subprobServiceId = 1038ULL;
    request.iterCount = iteration;
    request.campaign = campaign;
    request.namesCampaign = !campaign.empty();
    queue.postReducedCostsArrived(request);
}

// The mid holds campaign B's module (a release adopted at the head of the drain replaced A's). Its queue holds
// B/1 and then A/2, both accepted before the release: B/1 is taken up; A/2 is neither priced, stopped nor
// answered, and its drop is counted. The neighbor: B/2 after it is taken up, and nothing more is counted.
void caseMidRequestCampaign()
{
    if (!enterOwnDirectory("mid_request_campaign")) { check(false, "the case has a directory of its own"); return; }
    pf_RmpService_Solver_Manager manager(newParameters());
    manager.m_IsMid = true;
    manager.m_MidMachine_ptr.reset(new pf_SolverStateMachine(
        pf_SolverMachineKind::Subprob,
        [&manager](const std::string& guardName) { return manager.resolveMidGuard(guardName); },
        [](const std::string&) {}));
    pf_SubprobEventQueue queue;
    manager.m_MidEventQueue_ptr = &queue;
    pf_Rmp_Module module;
    module.addAttribute("pf.submission", "bbbbbbbbbbbbbbbb");
    manager.m_RmpToSolve_ptr = &module;
    const unsigned long long dropsBefore = pf_IdentityDropCount("REDUCED_COSTS");

    queueRequest(queue, "bbbbbbbbbbbbbbbb", 1UL);
    queueRequest(queue, "aaaaaaaaaaaaaaaa", 2UL);
    manager.pumpMidPricingEvents(nullptr);
    std::cout << "      taken up: campaign=" << manager.m_MidRequest.campaign << " iteration=" << manager.m_MidRequest.iterCount << "\n";
    check(manager.m_HaveMidRequest && manager.m_MidRequest.campaign == "bbbbbbbbbbbbbbbb" && manager.m_MidRequest.iterCount == 1UL,
          "the last request taken up is B/1: A/2 was not taken up by the module of campaign B");
    check(pf_IdentityDropCount("REDUCED_COSTS") == dropsBefore + 1ULL, "and A/2's drop is counted");

    queueRequest(queue, "bbbbbbbbbbbbbbbb", 2UL);
    manager.pumpMidPricingEvents(nullptr);
    check(manager.m_MidRequest.campaign == "bbbbbbbbbbbbbbbb" && manager.m_MidRequest.iterCount == 2UL,
          "B/2 is taken up as before");
    check(pf_IdentityDropCount("REDUCED_COSTS") == dropsBefore + 1ULL, "and nothing more is counted");

    manager.m_RmpToSolve_ptr = nullptr;
    manager.m_MidEventQueue_ptr = nullptr;
}

// A reply table of \p submission whose block 1 awaits service 201 and block 2 service 200, both at round 7: the
// table of a module whose block map is 200 -> 2, 201 -> 1.
std::shared_ptr<pf_ReplyTable> tableOfCampaign(const std::string& submission)
{
    std::shared_ptr<pf_ReplyTable> table = std::make_shared<pf_ReplyTable>();
    const std::pair<int, unsigned long long> slots[] = {{1, 201ULL}, {2, 200ULL}};
    for (const std::pair<int, unsigned long long>& slot : slots)
    {
        pf_ExpectedReply expected;
        expected.rmpId = 1ULL;
        expected.rmpServiceId = 1038ULL;
        expected.subprobId = 100ULL + slot.second;
        expected.subprobServiceId = slot.second;
        expected.iterCount = 7UL;
        expected.submission = submission;
        expected.armed = true;
        table->arm(slot.first, expected);
    }
    return table;
}

std::shared_ptr<const std::unordered_map<unsigned long long, int>> blockMap(int blockOf200, int blockOf201)
{
    return std::make_shared<const std::unordered_map<unsigned long long, int>>(
        std::unordered_map<unsigned long long, int>{{200ULL, blockOf200}, {201ULL, blockOf201}});
}

// A control command's correlation id naming \p submission (the campaign's id with the command's ".cmd-" suffix).
std::string commandCorrelationId(const std::string& submission)
{
    return "doc@r1.hash-7001." + submission + ".cmd-1";
}

pf_ChildStatusRecord pauseAck(unsigned long long service, const std::string& correlationId)
{
    pf_ChildStatusRecord record;
    record.originServiceId = service;
    record.correlationId = correlationId;
    record.category = "state";
    record.code = pf_ErrorCodes::SubproblemPaused;
    record.iterCount = 0UL;
    return record;
}

// A child's solver.invalid_result for its request at \p iteration, under the campaign \p correlationId names.
pf_ChildStatusRecord solverFailure(unsigned long long service, unsigned long iteration, const std::string& correlationId)
{
    pf_ChildStatusRecord record;
    record.originServiceId = service;
    record.correlationId = correlationId;
    record.category = "solver";
    record.code = pf_ErrorCodes::SolverInvalidResult;
    record.iterCount = iteration;
    return record;
}

bool outstandingAt(const std::shared_ptr<pf_ReplyTable>& table, int block, unsigned long iteration)
{
    unsigned long outstanding = 0UL;
    return table->outstandingIteration(block, outstanding) && outstanding == iteration;
}

// Campaign B is served: its table awaits 201 in block 1 and 200 in block 2. A pause acknowledgement of 200, looked up
// in the block map of the module before (200 -> 1), does not release 201's request in block 1, nor 200's through a
// block the map named; it is counted. Looked up in B's own map (200 -> 2) it releases 200's request, as before.
void caseAckMixedGeneration()
{
    if (!enterOwnDirectory("ack_mixed_generation")) { check(false, "the case has a directory of its own"); return; }
    pf_RmpService_Solver_Manager manager(newParameters());
    const std::string campaignB = "bbbbbbbbbbbbbbbb";
    const std::shared_ptr<pf_ReplyTable> table = tableOfCampaign(campaignB);
    manager.m_ReplyTable.store(table);
    manager.m_ServiceToBlock.store(blockMap(1, 2));   // the module before's map
    const unsigned long long dropsBefore = pf_IdentityDropCount("PF_SERVICE_STATUS");
    manager.onChildStatusArrived(pauseAck(200ULL, commandCorrelationId(campaignB)));
    check(outstandingAt(table, 1, 7UL), "201's request in block 1 is still outstanding: 200's acknowledgement did not release it");
    check(outstandingAt(table, 2, 7UL), "and 200's own request was not released through a block the stale map named");
    check(pf_IdentityDropCount("PF_SERVICE_STATUS") == dropsBefore + 1ULL, "the refusal is counted");

    manager.m_ServiceToBlock.store(blockMap(2, 1));   // B's own map
    manager.onChildStatusArrived(pauseAck(200ULL, commandCorrelationId(campaignB)));
    check(!outstandingAt(table, 2, 7UL) && outstandingAt(table, 1, 7UL),
          "looked up in B's own map, 200's acknowledgement releases 200's request and nothing else");
    check(manager.m_PausePromotions.count(2) == 1U && manager.m_PausePromotions[2] == 7UL,
          "and the release is noted for the drain at the request's round");
    check(pf_IdentityDropCount("PF_SERVICE_STATUS") == dropsBefore + 1ULL, "nothing more is counted");
}

// Campaign B is served. A pause acknowledgement naming campaign A releases none of B's requests; a resume naming A
// does not re-include a block of B parked as paused; both are counted. The neighbors: acknowledgements naming B do
// both, and on the legacy path (no campaign anywhere) an acknowledgement naming none releases as before.
// THE STATUS HOOK'S ECHO KEY NAMES THE CAMPAIGN. Campaign B is served with a request outstanding at iteration 7 for
// child 200. A solver.invalid_result of campaign A for (200, 7) arrives first, then campaign B's own for (200, 7): A's
// is refused by the reply table as another campaign's and releases nothing; B's is no echo of A's -- the guard's key
// carries the campaign -- and releases B's request. Keyed without the campaign, B's would be dropped as A's echo and
// B's request would stay outstanding.
void caseEchoKeyNamesTheCampaign()
{
    if (!enterOwnDirectory("echo_key_campaign")) { check(false, "the case has a directory of its own"); return; }
    pf_RmpService_Solver_Manager manager(newParameters());
    const std::string campaignA = "aaaaaaaaaaaaaaaa";
    const std::string campaignB = "bbbbbbbbbbbbbbbb";
    {
        std::lock_guard<std::mutex> lock(manager.m_CampaignClockMutex);
        manager.m_CampaignClockSubmission = campaignB;
    }
    const std::shared_ptr<pf_ReplyTable> table = tableOfCampaign(campaignB);
    manager.m_ReplyTable.store(table);
    manager.m_ServiceToBlock.store(blockMap(2, 1));
    check(outstandingAt(table, 2, 7UL), "campaign B's request for child 200 is outstanding at iteration 7");

    manager.onChildStatusArrived(solverFailure(200ULL, 7UL, commandCorrelationId(campaignA)));
    check(outstandingAt(table, 2, 7UL), "campaign A's invalid result for (200, 7) does not release B's request");
    manager.onChildStatusArrived(solverFailure(200ULL, 7UL, commandCorrelationId(campaignB)));
    check(!outstandingAt(table, 2, 7UL),
          "campaign B's own invalid result for (200, 7) is no echo of A's: it releases B's request");
}

void caseAckOtherCampaign()
{
    if (!enterOwnDirectory("ack_other_campaign")) { check(false, "the case has a directory of its own"); return; }
    pf_RmpService_Solver_Manager manager(newParameters());
    const std::string campaignA = "aaaaaaaaaaaaaaaa";
    const std::string campaignB = "bbbbbbbbbbbbbbbb";
    {
        std::lock_guard<std::mutex> lock(manager.m_CampaignClockMutex);
        manager.m_CampaignClockSubmission = campaignB;
    }
    const std::shared_ptr<pf_ReplyTable> table = tableOfCampaign(campaignB);
    manager.m_ReplyTable.store(table);
    manager.m_ServiceToBlock.store(blockMap(2, 1));
    const unsigned long long dropsBefore = pf_IdentityDropCount("PF_SERVICE_STATUS");

    manager.onChildStatusArrived(pauseAck(200ULL, commandCorrelationId(campaignA)));
    check(outstandingAt(table, 2, 7UL), "a pause acknowledgement naming campaign A does not release B's request");
    check(pf_IdentityDropCount("PF_SERVICE_STATUS") == dropsBefore + 1ULL, "and it is counted");
    manager.onChildStatusArrived(pauseAck(200ULL, commandCorrelationId(campaignB)));
    check(!outstandingAt(table, 2, 7UL), "one naming campaign B releases it");

    pf_ResultsSubstitution parked;
    parked.blockId = 2;
    parked.subproblemServiceId = 200ULL;
    parked.cause = pf_NoSolutionCauseToString(pf_NoSolutionCause::Paused);
    parked.roundSkipped = true;
    manager.m_Substitutions[2] = parked;
    pf_ChildStatusRecord resumeA = pauseAck(200ULL, commandCorrelationId(campaignA));
    resumeA.code = pf_ErrorCodes::SubproblemResumed;
    (void)manager.onChildLifecycleStatus(resumeA, 5);
    check(manager.m_Substitutions[2].roundSkipped, "a resume naming campaign A leaves B's paused block parked");
    check(pf_IdentityDropCount("PF_SERVICE_STATUS") == dropsBefore + 2ULL, "and it is counted");
    pf_ChildStatusRecord resumeB = resumeA;
    resumeB.correlationId = commandCorrelationId(campaignB);
    (void)manager.onChildLifecycleStatus(resumeB, 5);
    check(!manager.m_Substitutions[2].roundSkipped, "a resume naming campaign B re-includes it");

    const std::shared_ptr<pf_ReplyTable> legacy = tableOfCampaign("");
    manager.m_ReplyTable.store(legacy);
    {
        std::lock_guard<std::mutex> lock(manager.m_CampaignClockMutex);
        manager.m_CampaignClockSubmission.clear();
    }
    manager.onChildStatusArrived(pauseAck(200ULL, ""));
    check(!outstandingAt(legacy, 2, 7UL), "on the legacy path an acknowledgement naming no campaign releases its request");
    check(pf_IdentityDropCount("PF_SERVICE_STATUS") == dropsBefore + 2ULL, "nothing more is counted");
}

// An abandon of campaign A is in flight -- its check passed, its effects not yet applied -- when campaign B is
// adopted. The release reaches A only: B's reply table keeps its outstanding requests, and B is served. The window
// is held open by holding the lock the release's first effect takes, and the case shows the release is inside it.
void caseAbandonInFlight()
{
    if (!enterOwnDirectory("abandon_in_flight")) { check(false, "the case has a directory of its own"); return; }
    pf_RmpService_Solver_Manager manager(newParameters());
    const std::string campaignA = "aaaaaaaaaaaaaaaa";
    const std::string campaignB = "bbbbbbbbbbbbbbbb";
    {
        std::lock_guard<std::mutex> lock(manager.m_CampaignClockMutex);
        manager.m_CampaignClockSubmission = campaignA;
    }
    manager.m_ReplyTable.store(tableOfCampaign(campaignA));
    pf_Rmp_Module moduleB;
    moduleB.addAttribute("pf.submission", campaignB);
    manager.m_RmpToSolve_ptr = &moduleB;
    const std::shared_ptr<pf_ReplyTable> tableB = tableOfCampaign(campaignB);

    pfCmd_ns::pfCmd abandonA;
    abandonA.command = pfCmd_ns::cmd_ABANDON;
    abandonA.options.push_back(std::make_pair(std::string(pfCmd_ns::abandonTokenOption()), campaignA));

    std::unique_lock<std::mutex> holdEffects(manager.m_NoSolutionMutex);
    std::future<void> release = std::async(std::launch::async, [&]() { manager.onControlCommandArrived(abandonA); });
    bool inFlight = false;
    for (int i = 0; i < 200 && !inFlight; ++i)
    {
        inFlight = manager.m_CampaignAbandoned.load();
        if (!inFlight) pf_TestSleepFor(std::chrono::milliseconds(10));
    }
    std::future<void> adoption = std::async(std::launch::async, [&]() {
        manager.startCampaignClock(true);
        manager.m_ReplyTable.store(tableB);
    });
    const bool adoptedDuringRelease = adoption.wait_for(std::chrono::milliseconds(300)) == std::future_status::ready;
    std::cout << "      release in flight=" << inFlight << " adoption finished while the release was in flight=" << adoptedDuringRelease << "\n";
    holdEffects.unlock();
    const bool releaseEnded = release.wait_for(std::chrono::seconds(10)) == std::future_status::ready;
    const bool adoptionEnded = adoption.wait_for(std::chrono::seconds(10)) == std::future_status::ready;
    check(inFlight, "the release of A was in flight: its check had passed and its abandoned flag was set");
    check(releaseEnded && adoptionEnded, "the release and the adoption both end");
    check(!adoptedDuringRelease, "B's adoption waited for A's release to end");
    check(outstandingAt(tableB, 1, 7UL) && outstandingAt(tableB, 2, 7UL), "B's reply table keeps both outstanding requests");
    check(!manager.m_CampaignAbandoned.load() && manager.campaignToken() == campaignB, "B is served and not abandoned");
    manager.m_RmpToSolve_ptr = nullptr;
}

// An account naming one block priced in place of service 300 below child 200.
std::string accountBelow()
{
    pf_SubstitutionBelow entry;
    entry.path = {200ULL, 300ULL};
    entry.cause = "paused";
    entry.policy = "substitute";
    entry.mechanism = "dip_cbc_fallback";
    return pf_SubstitutionsBelow::encode({entry});
}

// The application of campaign B at round 3, wired to the manager as an adoption leaves it.
void wireApplication(pf_RmpService_Solver_Manager& manager, pf_DecompApp& app, const std::string& campaign)
{
    app.m_CampaignCorrelationId = "doc@r1.hash-7001." + campaign;
    app.m_CampaignCorrelationIdRead = true;
    app.m_BatchRound = 3;
    app.m_SolverManager_ptr = &manager;
    manager.m_PfDecompApp_ptr = &app;
}

// Campaign B is served; its table awaits child 200 at round 7 in block 2. A reply of campaign A from 200 for round 7,
// carrying an account of a block priced in place of a service below it, is offered to the table the way the reply
// listener offers it: refused (another campaign's), its account is not kept and B's application is not marked. B's
// own reply with the account is accepted, its account kept once, and B's application marks the round it notices it.
void caseForeignSuccess()
{
    if (!enterOwnDirectory("foreign_success")) { check(false, "the case has a directory of its own"); return; }
    pf_RmpService_Solver_Manager manager(newParameters());
    const std::string campaignA = "aaaaaaaaaaaaaaaa";
    const std::string campaignB = "bbbbbbbbbbbbbbbb";
    UtilParameters utilParam;
    pf_DecompApp app(utilParam);
    wireApplication(manager, app, campaignB);
    const std::shared_ptr<pf_ReplyTable> table = tableOfCampaign(campaignB);
    const std::string account = accountBelow();
    int kept = 0;
    // the reply listener's offer: the account is kept by the table's commit of an accepted reply
    const auto offer = [&](const std::string& campaign) {
        int block = -1;
        pf_ExpectedReply expected;
        bool echoMismatch = false;
        pfVar_ns::subprobSolutionVars solution;
        return table->routeReply(1ULL, 1038ULL, 300ULL, 200ULL, 7UL, 0ULL, solution, block, expected, echoMismatch,
            std::string(), campaign, [&]() {
                ++kept;
                manager.noteSubstitutionsBelow(200ULL, campaign, account);
            });
    };
    check(offer(campaignA) == pf_ReplyRouteResult::ForeignSubmission, "campaign A's reply is refused by B's table");
    check(kept == 0 && app.standInBelowFirstRound() < 0LL,
          "its account is not kept, and B's application is not marked as holding a stand-in below");
    check(offer(campaignB) == pf_ReplyRouteResult::Accepted, "campaign B's own reply is accepted");
    check(kept == 1 && app.standInBelowFirstRound() == 3LL,
          "its account is kept once, and B's application marks the round it notices it at");
    manager.m_PfDecompApp_ptr = nullptr;
}

// Campaign B's application is current. An account of campaign A reaching the manager marks nothing of B's; one of
// campaign B marks B's application at the round it notices it. With the application retired, an account reaches no
// application at all: it is kept in the manager under the campaign it names, and a campaign that reported none reads
// none.
void caseLateAccount()
{
    if (!enterOwnDirectory("late_account")) { check(false, "the case has a directory of its own"); return; }
    pf_RmpService_Solver_Manager manager(newParameters());
    const std::string campaignA = "aaaaaaaaaaaaaaaa";
    const std::string campaignB = "bbbbbbbbbbbbbbbb";
    UtilParameters utilParam;
    pf_DecompApp app(utilParam);
    wireApplication(manager, app, campaignB);
    manager.noteSubstitutionsBelow(200ULL, campaignA, accountBelow());
    check(app.standInBelowFirstRound() < 0LL, "an account of campaign A does not mark campaign B's application");
    manager.noteSubstitutionsBelow(200ULL, campaignB, accountBelow());
    check(app.standInBelowFirstRound() == 3LL, "an account of campaign B marks it at the round it notices it");
    manager.m_PfDecompApp_ptr = nullptr;   // retired
    manager.noteSubstitutionsBelow(200ULL, campaignB, accountBelow());
    check(manager.standInBelowReported(campaignB) && manager.standInBelowReported(campaignA)
              && !manager.standInBelowReported("cccccccccccccccc"),
          "with the application retired, each account is kept in the manager under the campaign it names");
}

// A CHILD LOST IN A READINESS WINDOW STAYS LOST FOR ITS CAMPAIGN. Child 10058 (block 2) is learned and its writer
// unmatched: lost. The first wait of an application names it peer_lost; a second wait of the same application keeps
// that; and the first wait of a NEW application of the same outer campaign -- a mid builds one per inner campaign,
// its map empty -- reads peer_lost too, from the detail the manager writes (reason=missed_earlier_window;
// earlier_reason=peer_lost; transition=unmatched), never children_not_ready.
void caseLostChildReason()
{
    if (!enterOwnDirectory("lost_child_reason")) { check(false, "the case has a directory of its own"); return; }
    UtilParameters* const parameters = newParameters();
    pf_RmpService_Solver_Manager manager(parameters);
    pf_Rmp_Module module;
    module.addAttribute("pf.submission", "aaaaaaaaaaaaaaaa");
    module.m_AssociatedBlocksSubprobs[2] = std::make_pair(1038ULL, 10058ULL);
    manager.m_RmpToSolve_ptr = &module;
    manager.m_PeerLiveness.learn(7, 10058ULL);
    (void)manager.m_PeerLiveness.markLost(7, pf_PeerTransition::Unmatched);
    const std::vector<int> blocks = {2};
    const auto detailOf = [](pf_DecompApp& app)
    {
        const std::map<int, std::string>::const_iterator entry = app.m_NotReadyBlocks.find(2);
        return entry == app.m_NotReadyBlocks.end() ? std::string() : entry->second;
    };
    {
        pf_DecompApp app(*parameters);
        app.m_SolverManager_ptr = &manager;
        app.m_RmpToSolve_ptr = &module;
        app.awaitRemoteChildren(blocks, "confirm");
        check(pf_NotReadyDetailNamesLost(detailOf(app)), "the first wait of an application names the lost child peer_lost");
        app.awaitRemoteChildren(blocks, "trust");
        check(pf_NotReadyDetailNamesLost(detailOf(app)), "a second wait of the same application keeps peer_lost");
        app.m_RmpToSolve_ptr = nullptr;
        app.m_SolverManager_ptr = nullptr;
    }
    {
        pf_DecompApp app(*parameters);
        app.m_SolverManager_ptr = &manager;
        app.m_RmpToSolve_ptr = &module;
        app.awaitRemoteChildren(blocks, "price");
        const std::string detail = detailOf(app);
        check(pf_NotReadyDetailNamesLost(detail), "the first wait of a new application of the same campaign reads peer_lost");
        check(detail.find("reason=missed_earlier_window; earlier_reason=peer_lost; transition=unmatched") != std::string::npos,
              "its detail says the child missed the earlier window because it was lost, and how");
        app.m_RmpToSolve_ptr = nullptr;
        app.m_SolverManager_ptr = nullptr;
    }
    manager.m_RmpToSolve_ptr = nullptr;
}

// A DEPARTURE IS ITS PUBLICATION'S. Child 10058's status writer (handle 7) writes its departure while a campaign that
// includes it is open: the child is marked lost, departed, and the next readiness wait releases it as a lost child.
// The replacement's first status (its writer, handle 9) clears the mark. And where the replacement's first status is
// read BEFORE the replaced process's departure, that departure marks nothing: the live replacement is not lost.
pf_ChildStatusRecord departureRecord(unsigned long long child, long long publication)
{
    pf_ChildStatusRecord record;
    record.originServiceId = child;
    record.category = "state";
    record.code = pf_ErrorCodes::StateServiceDeparted;
    record.scope = "subproblem:" + std::to_string(child);
    record.detail = "departure; order=orderly; role=subproblem";
    record.publicationHandle = publication;
    return record;
}

void caseChildDeparture()
{
    if (!enterOwnDirectory("child_departure")) { check(false, "the case has a directory of its own"); return; }
    const unsigned long long child = 10058ULL;
    {
        UtilParameters* const parameters = newParameters();
        pf_RmpService_Solver_Manager manager(parameters);
        pf_Rmp_Module module;
        module.addAttribute("pf.submission", "aaaaaaaaaaaaaaaa");
        module.m_AssociatedBlocksSubprobs[2] = std::make_pair(1038ULL, child);
        manager.m_RmpToSolve_ptr = &module;
        manager.m_Readiness.admit({child});
        manager.m_PeerLiveness.learn(7, child, true);
        manager.onChildStatusArrived(departureRecord(child, 7));
        pf_PeerLost mark;
        const bool marked = manager.m_PeerLiveness.lost(child, mark);
        check(marked && mark.transition == pf_PeerTransition::Departed, "a departure read during an open campaign marks the child departed");
        pf_DecompApp app(*parameters);
        app.m_SolverManager_ptr = &manager;
        app.m_RmpToSolve_ptr = &module;
        app.awaitRemoteChildren({2}, "price");
        const std::map<int, std::string>::const_iterator entry = app.m_NotReadyBlocks.find(2);
        check(entry != app.m_NotReadyBlocks.end() && entry->second.find("reason=peer_lost; transition=departed") != std::string::npos,
              "the next readiness wait releases it as a lost child: reason=peer_lost; transition=departed");
        manager.m_PeerLiveness.learn(9, child, true);
        check(!manager.m_PeerLiveness.lost(child), "the replacement's first status clears the mark");
        app.m_RmpToSolve_ptr = nullptr;
        app.m_SolverManager_ptr = nullptr;
        manager.m_RmpToSolve_ptr = nullptr;
    }
    {
        UtilParameters* const parameters = newParameters();
        pf_RmpService_Solver_Manager manager(parameters);
        pf_Rmp_Module module;
        module.addAttribute("pf.submission", "bbbbbbbbbbbbbbbb");
        module.m_AssociatedBlocksSubprobs[2] = std::make_pair(1038ULL, child);
        manager.m_RmpToSolve_ptr = &module;
        manager.m_Readiness.admit({child});
        manager.m_PeerLiveness.learn(7, child, true);
        manager.m_PeerLiveness.learn(9, child, true);
        manager.onChildStatusArrived(departureRecord(child, 7));
        check(!manager.m_PeerLiveness.lost(child), "the replaced process's departure, read after its replacement's first status, marks nothing");
        manager.m_RmpToSolve_ptr = nullptr;
    }
}

// A WAIT OVER SOME OF A CAMPAIGN'S BLOCKS LEAVES THE OTHERS TO BE AWAITED. Blocks 1 and 2 are served by children 10048
// and 10058 (each learned and lost, so that every wait names it at once). A wait over block 1 alone -- a confirmation of
// a mid's candidate asks only its mids -- leaves the campaign not yet awaited, so the first pricing round still waits
// for block 2's child; a wait over both marks it awaited.
void casePartialWait()
{
    if (!enterOwnDirectory("partial_wait")) { check(false, "the case has a directory of its own"); return; }
    UtilParameters* const parameters = newParameters();
    pf_RmpService_Solver_Manager manager(parameters);
    pf_Rmp_Module module;
    module.addAttribute("pf.submission", "cccccccccccccccc");
    module.m_AssociatedBlocksSubprobs[1] = std::make_pair(1038ULL, 10048ULL);
    module.m_AssociatedBlocksSubprobs[2] = std::make_pair(1038ULL, 10058ULL);
    manager.m_RmpToSolve_ptr = &module;
    manager.m_PeerLiveness.learn(5, 10048ULL);
    (void)manager.m_PeerLiveness.markLost(5, pf_PeerTransition::Unmatched);
    manager.m_PeerLiveness.learn(7, 10058ULL);
    (void)manager.m_PeerLiveness.markLost(7, pf_PeerTransition::Unmatched);
    pf_DecompApp app(*parameters);
    app.m_SolverManager_ptr = &manager;
    app.m_RmpToSolve_ptr = &module;
    app.awaitRemoteChildren({1}, "confirm_recurse");
    check(!app.m_ReadinessAwaited, "a wait over block 1 alone leaves the campaign to be awaited for block 2");
    app.awaitRemoteChildren({1, 2}, "price");
    check(app.m_ReadinessAwaited, "a wait over every block a child serves marks the campaign awaited");
    check(app.m_NotReadyBlocks.count(2) != 0U, "and block 2's child was awaited by it");
    app.m_RmpToSolve_ptr = nullptr;
    app.m_SolverManager_ptr = nullptr;
    manager.m_RmpToSolve_ptr = nullptr;
}

}   // namespace

// THE NODE STOPPED IN PHASE I. minimize -3 x1 - 2 x2 - x3 over the core rows x1 >= 1, x2 >= 1, x3 >= 1 and the block
// x1 + x2 + x3 <= 3, x integer in [0, 3]: the only point is (1, 1, 1), the optimum -6. The block's vertices are 0,
// 3 e1, 3 e2 and 3 e3, priced exactly (the least vertex, the lowest index on a tie); phase I needs 3 e2 and 3 e3, one
// pricing round each, after the first column 3 e1. The round the case names returns after the 1 s time limit.
const double kNodeOptimum = -6.0;
const double kNodeCost[3] = { -3.0, -2.0, -1.0 };

class ThreeVertexApp : public DecompApp
{
public:
    ThreeVertexApp(UtilParameters& utilParam, const std::string& lateIn) : DecompApp(utilParam), m_LateIn(lateIn)
    {
        setModelObjective(kNodeCost, 3);
        DecompConstraintSet* const core = new DecompConstraintSet();
        core->M = new CoinPackedMatrix(false, 0.0, 0.0);
        core->M->setDimensions(0, 3);
        for (int i = 0; i < 3; ++i)
        {
            CoinPackedVector row;
            row.insert(i, 1.0);
            core->M->appendRow(row);
            core->rowLB.push_back(1.0);
            core->rowUB.push_back(m_infinity);
        }
        for (int i = 0; i < 3; ++i)
        {
            core->colLB.push_back(0.0);
            core->colUB.push_back(3.0);
            core->integerVars.push_back(i);
        }
        setModelCore(core, "core");
        DecompConstraintSet* const block = new DecompConstraintSet();
        block->M = new CoinPackedMatrix(false, 0.0, 0.0);
        block->M->setDimensions(0, 3);
        CoinPackedVector sum;
        for (int i = 0; i < 3; ++i) sum.insert(i, 1.0);
        block->M->appendRow(sum);
        block->rowLB.push_back(-m_infinity);
        block->rowUB.push_back(3.0);
        for (int i = 0; i < 3; ++i)
        {
            block->colLB.push_back(0.0);
            block->colUB.push_back(3.0);
            block->integerVars.push_back(i);
        }
        setModelRelax(block, "block", 0);
    }

    // the block's least vertex at these costs, exact; the round the case names returns after the time limit
    DecompSolverStatus solveRelaxed(const int whichBlock, const double* redCostX, const double target,
                                    DecompVarList& varList) override
    {
        const DecompPhase phase = (m_Algo != NULL) ? pf_AlpsPhaseAccess::phaseOf(*m_Algo) : PHASE_UNKNOWN;
        if (phase == PHASE_PRICE1 || phase == PHASE_PRICE2)
        {
            m_Guard.lastRound++;
            m_Guard.lastRoundNode = static_cast<long long>(m_Algo->getNodeIndex());
            m_Guard.lastRoundPhase1 = (phase == PHASE_PRICE1);
            m_Guard.lastRoundExact = true;
            m_Rounds++;
            if (phase == PHASE_PRICE1) m_Phase1Rounds++;
        }
        const bool late = !m_WasLate && ((m_LateIn == "phase1" && phase == PHASE_PRICE1)
                                         || (m_LateIn == "phase2" && phase == PHASE_PRICE2));
        if (late)
        {
            m_WasLate = true;
            pf_TestSleepFor(std::chrono::milliseconds(1300));
        }
        int best = -1;
        double bestValue = 0.0;   // the vertex 0
        for (int i = 0; i < 3; ++i)
        {
            if (3.0 * redCostX[i] < bestValue)
            {
                bestValue = 3.0 * redCostX[i];
                best = i;
            }
        }
        std::vector<int> ind;
        std::vector<double> els;
        double origCost = 0.0;
        if (best >= 0)
        {
            ind.push_back(best);
            els.push_back(3.0);
            origCost = 3.0 * kNodeCost[best];
        }
        DecompVar* const var = new DecompVar(ind, els, bestValue - target, origCost);
        var->setBlockId(whichBlock);
        varList.push_back(var);
        return DecompSolStatOptimal;
    }

    void setAlgo(DecompAlgo* algo) { m_Algo = algo; }
    const pf_GuardState* guard() const { return &m_Guard; }
    bool wasLate() const { return m_WasLate; }
    int rounds() const { return m_Rounds; }
    int phase1Rounds() const { return m_Phase1Rounds; }

private:
    const std::string m_LateIn;
    DecompAlgo* m_Algo = NULL;
    bool m_WasLate = false;
    int m_Rounds = 0, m_Phase1Rounds = 0;
    pf_GuardState m_Guard;
};

// The search ends as the case names it; the bound the campaign's end holds is read as the product reads it
// (pfRecordCampaignEnd, pfTrueLB). lateIn: phase1 | phase2 | none (no cap: the gap rule ends the node).
void caseNodeStop(const std::string& lateIn)
{
    UtilParameters utilParam;
    pf_DipCaps caps;
    caps.timeLimitSeconds = (lateIn == "none") ? 0.0 : 1.0;   // 0: no cap, DIP's own default
    pf_FileDipCaps(utilParam, caps);
    ThreeVertexApp app(utilParam, lateIn);
    DecompAlgoPC algo(&app, utilParam);
    app.setAlgo(&algo);
    pf_AlpsDecompModel model(utilParam, &algo, /*isMid*/ false, 1ULL, 0ULL, 0UL);
    model.pfSetGuardState(app.guard());
    model.solve();
    const int status = model.getSolStatus();
    const DecompSolution* const best = model.getBestSolution();
    const double incumbent = (best != NULL) ? best->getQuality() : ALPS_OBJ_MAX;
    model.pfRecordCampaignEnd(status, incumbent);
    const double bound = model.pfTrueLB();
    const bool haveBound = bound > -ALPS_OBJ_MAX_LESS && bound < ALPS_OBJ_MAX_LESS;
    const bool haveIncumbent = incumbent < ALPS_OBJ_MAX_LESS;
    const auto pf_full = [](double value) { std::ostringstream out; out.precision(17); out << value; return out.str(); };
    std::cout.precision(17);
    std::cout << "      case=" << lateIn << " search_status=" << status << " stop_criteria="
              << DecompAlgoStopStr[algo.getStopCriteria()] << " rounds=" << app.rounds() << " phase1_rounds="
              << app.phase1Rounds() << " late_round=" << (app.wasLate() ? 1 : 0) << " incumbent="
              << (haveIncumbent ? pf_full(incumbent) : std::string("none")) << " bound="
              << (haveBound ? pf_full(bound) : std::string("none")) << " optimum=" << kNodeOptimum << "\n";
    check(app.rounds() > 0, "the search priced");
    check(!haveBound || bound <= kNodeOptimum + 1.0e-6, "the bound the campaign's end holds is at or below the optimum -6");
    if (lateIn == "phase1")
    {
        // DIP's phase-I bound after the late round is -1 (the artificial sum 2 less the entering column's 3): a bound on
        // the phase-I objective, which the node no longer takes; the root had none to inherit
        check(app.wasLate() && algo.getStopCriteria() == DecompStopTime, "the late round was phase I's and the time limit stopped the node");
        check(!haveIncumbent, "no point was found");
        check(!haveBound, "the node stopped in phase I keeps no bound of its own");
    }
    else
    {
        // a late first phase-II round, or none: both reach the incumbent -6, and DIP's own bound for the node closes on
        // it from below within its arithmetic (-6.000000000003 on this problem)
        check(lateIn == "none" || app.wasLate(), "the late round was phase II's");
        check(haveIncumbent && incumbent == kNodeOptimum, "the incumbent is the optimum -6");
        check(haveBound && bound <= kNodeOptimum && bound >= kNodeOptimum - 1.0e-9, "the bound is the optimum -6 within 1e-9, at or below it");
    }
}

int main(int argc, char** argv)
{
    const std::string which = (argc > 1) ? argv[1] : "";
    if (which == "model_change") caseModelChange();
    else if (which == "mid_word") caseMidWord();
    else if (which == "resource_adoption") caseResourceAdoption();
    else if (which == "app_local_blocks") caseAppLocalBlocks();
    else if (which == "stale_address") caseStaleAddress();
    else if (which == "pause_hold") casePauseHold();
    else if (which == "stopped_allocation") caseStoppedAllocation();
    else if (which == "allocation_retry") caseAllocationRetry();
    else if (which == "mid_request_campaign") caseMidRequestCampaign();
    else if (which == "ack_mixed_generation") caseAckMixedGeneration();
    else if (which == "ack_other_campaign") caseAckOtherCampaign();
    else if (which == "echo_key_campaign") caseEchoKeyNamesTheCampaign();
    else if (which == "abandon_in_flight") caseAbandonInFlight();
    else if (which == "foreign_success") caseForeignSuccess();
    else if (which == "late_account") caseLateAccount();
    else if (which == "lost_child_reason") caseLostChildReason();
    else if (which == "child_departure") caseChildDeparture();
    else if (which == "partial_wait") casePartialWait();
    else if (which == "node_phase1") caseNodeStop("phase1");
    else if (which == "node_phase2") caseNodeStop("phase2");
    else if (which == "node_gap") caseNodeStop("none");
    else
    {
        std::cout << "usage: pf_MasterRules_Tests <case> (the cases are listed at the head of the source)\n";
        return 2;
    }
    std::cout << g_Checks << " checks, " << g_Failures << " failed\n";
    return g_Failures == 0 ? 0 : 1;
}
