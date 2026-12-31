//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_LeafRules_Tests.cpp -- RULES OF A LEAF'S ANSWERS AND OF THE MODULES IT TAKES (pf_LeafRules.h), held on the
// function the leaf's manager calls and, where the manager's own member can be reached without a constellation, on
// that member.
//
// Compiled with the pf_SubService sources and with access control off for this one file, so that a case can give the
// manager a small model and a request and read what it answered. The manager is constructed in a directory of the
// case's own that holds the service-id file it reads; no DDS entity is created and no solve runs.
//
//   pf_LeafRules_Tests packed_point       a proven word is about the point that is sent
//   pf_LeafRules_Tests reply_campaign     a reply is stamped with its request's campaign
//   pf_LeafRules_Tests confirm_as_sent    a confirmation checks the point as sent, not one the leaf completed
//   pf_LeafRules_Tests confirm_finite     a coordinate that is not a number is never confirmed
//   pf_LeafRules_Tests confirm_linear     a linear plan is checked at its request's tolerance with no integrality, an
//                                         exact one strictly
//   pf_LeafRules_Tests failure_prices     a failed request's prices are no longer the current ones
//   pf_LeafRules_Tests refused_setup      a setup refused as stale leaves the served campaign in charge
//   pf_LeafRules_Tests held_update        a held update that is the later revision is kept
//   pf_LeafRules_Tests rider_certifier    a rider's certifier runs though its candidate failed
//   pf_LeafRules_Tests bounds_restored    an allocation's pinned bounds are put back on every way out
//   pf_LeafRules_Tests limit_flags        an engine's time or iteration limit flag beside an optimal status withholds proven
//   pf_LeafRules_Tests farm_word          a farm extra's word is its own solve's, never the first reply's
//   pf_LeafRules_Tests farm_workers       a setup forgets the farm's worker models and their verdict
//   pf_LeafRules_Tests command_solve    a solve a command began, failed, returns the leaf to idle
//   pf_LeafRules_Tests queued_campaign  a queued request is answered only with a module of its own campaign

#include "pf_SubprobService_Solver_Manager.h"
#include "pf_BendersCuts.h"
#include "pf_Constructs_Courier.h"
#include "pf_ErrorCapture.h"
#include "pf_IdentityDrops.h"
#include "pf_Utilize_ReducedCosts.h"
#include "pf_ClaimStamp.h"
#include "pf_LeafRules.h"
#include "pf_LocalPricing.h"   // pfIsZero, the packers' one zero rule
#include "pf_Subprob_Module.h"
#include "pf_MidPricing.h"
#include "pf_VarValue.h"

#include <coin/CoinPackedMatrix.hpp>
#include <coin/CoinPackedVector.hpp>
#include <coin/OsiClpSolverInterface.hpp>
#include <coin/OsiSymSolverInterface.hpp>

#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <limits>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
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
    const std::string own = "pf_LeafRules_Tests.d";
    (void)::mkdir(own.c_str(), 0755);
    const std::string mine = own + "/" + caseName;
    (void)::mkdir(mine.c_str(), 0755);
    if (::chdir(mine.c_str()) != 0) return false;
    std::ofstream id("pf_Subprob_Service_Id.ini");
    id << "10048\n";
    return static_cast<bool>(id);
}

pfVar_ns::var entry(const std::string& name, double value)
{
    pfVar_ns::var v;
    v.fullName = name;
    v.type = pfVar_ns::varType::REAL;
    v.value.realValue = value;
    return v;
}

// A leaf's model of three columns and one row:  x in [1, 5],  z pinned at 2,  y integer in [0, 1];  x + y + z <= 10.
void giveModel(pf_SubprobService_Solver_Manager& manager)
{
    CoinPackedMatrix matrix(false, 0.0, 0.0);
    matrix.setDimensions(0, 3);
    CoinPackedVector row;
    row.insert(0, 1.0);
    row.insert(1, 1.0);
    row.insert(2, 1.0);
    matrix.appendRow(row);
    const double infinity = manager.m_OsiSymph.getInfinity();
    const double colLB[3] = {1.0, 2.0, 0.0}, colUB[3] = {5.0, 2.0, 1.0}, objective[3] = {0.0, 0.0, 0.0};
    const double rowLB[1] = {-infinity}, rowUB[1] = {10.0};
    manager.m_OsiSymph.loadProblem(matrix, colLB, colUB, objective, rowLB, rowUB);
    manager.m_OsiSymph.setInteger(2);
    manager.m_SymphonyModelLoaded = true;
    manager.m_NumCols = 3;
    const char* const names[3] = {"x", "z", "y"};
    for (int j = 0; j < 3; j++)
    {
        manager.m_fn_2_col[names[j]] = j;
        manager.m_col_2_fn[j] = names[j];
    }
}

std::string confirm(pf_SubprobService_Solver_Manager& manager, const std::vector<pfVar_ns::var>& sent,
                    bool exactPlan = true, double requestTol = 0.0)
{
    manager.m_CurrentReducedCosts.reducedCosts.varValues = sent;
    manager.m_ConfirmReplyToken.clear();
    (void)manager.runPlanConfirm(exactPlan, requestTol);
    return manager.m_ConfirmReplyToken;
}

void casePackedPoint()
{
    const double slack = pf_ProvedPriceSlack();
    // A proved point of three columns: x = 1 at price -2; y = 5e-9 at price -10000, below the packers' zero rule
    // and carrying -5e-5 of the price; z = 0.
    const double prices[3] = {-2.0, -1.0e4, 3.0};
    const double proved[3] = {1.0, 5.0e-9, 0.0};
    const double dropped = pf_WeightOfDroppedEntries(prices, proved, 3, pfIsZero);
    std::cout << "      dropped_weight=" << dropped << "\n";
    check(std::fabs(dropped - (-5.0e-5)) < 1.0e-12, "the entry the zero rule leaves out is weighed at its price: -5e-5");
    check(!pf_PackedPointIsTheProvedMinimum(dropped, slack), "and the point that is sent, dearer by that much, is not the proved minimum");
    const double kept[3] = {1.0, 5.0e-7, 0.0};
    check(pf_WeightOfDroppedEntries(prices, kept, 3, pfIsZero) == 0.0, "an entry the zero rule keeps weighs nothing here: it is sent");
    check(std::isnan(pf_WeightOfDroppedEntries(nullptr, proved, 3, pfIsZero)), "an entry left out with no prices to weigh it by is not a number");
    check(pf_WeightOfDroppedEntries(nullptr, kept, 3, pfIsZero) == 0.0, "no prices and nothing left out: nothing to weigh");
    check(pf_PackedPointIsTheProvedMinimum(0.0, slack), "a point that lost nothing is the proved minimum");
    check(pf_PackedPointIsTheProvedMinimum(-1.0e-9, slack), "one that lost a weight within the slack still is");
    check(!pf_PackedPointIsTheProvedMinimum(-2.5e-5, slack), "one whose dropped entries carried 2.5e-5 of the price is not");
    check(pf_PackedPointIsTheProvedMinimum(3.0, slack), "dropped entries that weighed AGAINST the price leave a point no dearer than the minimum");
    check(!pf_PackedPointIsTheProvedMinimum(std::numeric_limits<double>::quiet_NaN(), slack), "a weight that is not a number vouches for nothing");
    const std::string sent = pf_LeafWordForPackedPoint(PF_CLAIM_TOKEN_PROVEN, PF_CLAIM_TOKEN_PROVEN, PF_MID_INNER_TRUNCATED_TOKEN, false, -3.5);
    std::cout << "      word=" << sent << "\n";
    check(sent == std::string(PF_MID_INNER_TRUNCATED_TOKEN) + ";lb=-3.5", "a proved minimum whose packed point is dearer goes as the truncated word, the minimum beside it as the bound");
    check(pf_LeafWordForPackedPoint(PF_CLAIM_TOKEN_PROVEN, PF_CLAIM_TOKEN_PROVEN, PF_MID_INNER_TRUNCATED_TOKEN, true, -3.5) == PF_CLAIM_TOKEN_PROVEN,
          "a packed point that is the minimum goes as proven");
    check(pf_LeafWordForPackedPoint(PF_CLAIM_TOKEN_UNPROVEN, PF_CLAIM_TOKEN_PROVEN, PF_MID_INNER_TRUNCATED_TOKEN, false, -3.5) == PF_CLAIM_TOKEN_UNPROVEN,
          "a word that is no proof is the reply's own");
}

void caseReplyCampaign()
{
    check(pf_ReplyCampaign(true, "A", "B") == "A", "a request of campaign A is answered as A though the leaf has adopted B since");
    check(pf_ReplyCampaign(true, "A", "A") == "A", "and as A while it still serves A");
    check(pf_ReplyCampaign(false, "", "B") == "B", "a request that named no campaign takes the one served");
    pf_ReducedCostsSnapshot snapshot;
    check(!snapshot.namesCampaign && snapshot.campaign.empty() && snapshot.correlationId.empty(), "a request's snapshot starts with no campaign of its own");
}

void caseConfirmAsSent()
{
    if (!enterOwnDirectory("confirm_as_sent")) { check(false, "the case has a directory of its own"); return; }
    pf_SubprobService_Solver_Manager manager;
    giveModel(manager);
    // the plan names y alone: x, whose bounds exclude zero, is not in it
    const std::string omitted = confirm(manager, {entry("y", 1.0)});
    std::cout << "      x omitted: " << omitted << "\n";
    check(omitted.compare(0, 8, "declined") == 0, "a plan that leaves out a column whose bounds exclude zero is declined: as sent, that column is zero");
    check(omitted.find(";row=bound:0") != std::string::npos, "and the answer names the bound the point as sent is outside");
    // the plan names x within its bounds; z, which the model pins, needs no naming
    const std::string named = confirm(manager, {entry("x", 1.5), entry("y", 1.0)});
    std::cout << "      x named:   " << named << "\n";
    check(named.compare(0, 9, "confirmed") == 0, "the same plan with that column named inside its bounds is confirmed");
    const std::string outside = confirm(manager, {entry("x", 1.5), entry("y", 1.0), entry("z", 3.0)});
    check(outside.compare(0, 8, "declined") == 0, "a value sent for the fixed column that is not its value is declined");
}

// A linear plan -- a fused LP's part for this leaf -- is checked at the tolerance its request names, with no
// integrality: y = 0.5 (a part of an LP point) is confirmed in the linear form and declined in the exact one; x below
// its bound by 5e-8 is within the linear form's 1e-7 and beyond the exact form's 1e-9; a point outside the leaf's
// model by more than the request's tolerance is declined in either.
void caseConfirmLinear()
{
    if (!enterOwnDirectory("confirm_linear")) { check(false, "the case has a directory of its own"); return; }
    pf_SubprobService_Solver_Manager manager;
    giveModel(manager);
    const std::string fractional = confirm(manager, {entry("x", 1.5), entry("y", 0.5)}, false, 1.0e-7);
    std::cout << "      y = 0.5, linear: " << fractional << "\n";
    check(fractional.compare(0, 9, "confirmed") == 0, "a linear plan with a fractional integer column is confirmed: no integrality");
    const std::string fractionalExact = confirm(manager, {entry("x", 1.5), entry("y", 0.5)});
    check(fractionalExact.compare(0, 8, "declined") == 0, "the same point as an exact plan is declined: its integer is not integral");
    const std::string near = confirm(manager, {entry("x", 1.0 - 5.0e-8), entry("y", 1.0)}, false, 1.0e-7);
    std::cout << "      x 5e-8 below its bound, linear: " << near << "\n";
    check(near.compare(0, 9, "confirmed") == 0, "x 5e-8 below its bound is within the linear plan's tolerance (1e-7)");
    const std::string nearExact = confirm(manager, {entry("x", 1.0 - 5.0e-8), entry("y", 1.0)});
    check(nearExact.compare(0, 8, "declined") == 0, "and beyond the exact plan's (1e-9)");
    const std::string far = confirm(manager, {entry("x", 9.0), entry("y", 1.0)}, false, 1.0e-7);
    std::cout << "      x above its bound, linear: " << far << "\n";
    check(far.compare(0, 8, "declined") == 0 && far.find("resid=4;") != std::string::npos,
          "a linear plan outside the leaf's model is declined, with its worst residual (x above its bound by 4)");
}

void caseConfirmFinite()
{
    if (!enterOwnDirectory("confirm_finite")) { check(false, "the case has a directory of its own"); return; }
    pf_SubprobService_Solver_Manager manager;
    giveModel(manager);
    const std::string nan = confirm(manager, {entry("x", std::numeric_limits<double>::quiet_NaN()), entry("y", 1.0)});
    std::cout << "      x not a number: " << nan << "\n";
    check(nan.compare(0, 8, "declined") == 0, "a plan with a coordinate that is not a number is declined");
    const std::string infinite = confirm(manager, {entry("x", std::numeric_limits<double>::infinity()), entry("y", 1.0)});
    check(infinite.compare(0, 8, "declined") == 0, "and so is one with an infinite coordinate");
    check(pf_ConfirmCompare(std::numeric_limits<double>::quiet_NaN(), 1.0, 1.0e-9) == pf_ConfirmComparison::Beyond,
          "a violation that is not a number is beyond every tolerance");
    check(pf_ConfirmCompare(-1.0, 1.0, 1.0e-9) == pf_ConfirmComparison::Within && pf_ConfirmCompare(5.0e-10, 1.0, 1.0e-9) == pf_ConfirmComparison::Noted
          && pf_ConfirmCompare(1.0e-6, 1.0, 1.0e-9) == pf_ConfirmComparison::Beyond, "a finite one is within, noted or beyond by the tolerance on the side's scale");
}

void caseFailurePrices()
{
    if (!enterOwnDirectory("failure_prices")) { check(false, "the case has a directory of its own"); return; }
    pf_SubprobService_Solver_Manager manager;
    manager.m_HaveCurrentReducedCosts = true;       // as the request's arrival left it
    manager.m_CurrentReducedCosts.iterCount = 7UL;
    manager.actionEmitSolverFailureAndReset();      // its solve failed
    check(!manager.m_HaveCurrentReducedCosts, "after a failed solve the request's prices are not the current ones");
    check(!pf_PricesStayCurrentAfterFailure(), "by the rule the action applies");
}

void caseRefusedSetup()
{
    check(pf_ControlCampaignAfterArrival("A", "B", true) == "A", "a setup of campaign B refused as stale leaves A the campaign the commands answer to");
    check(pf_ControlCampaignAfterArrival("A", "B", false) == "B", "one that is taken makes B that campaign");
    check(pf_ControlCampaignAfterArrival("A", "", false) == "A", "a module that names no campaign changes nothing");
}

void caseHeldUpdate()
{
    check(pf_ArrivalIsStaleBesideHeldUpdate("P", "P", 2U, 3U), "revision 2 arriving while revision 3 of the same problem is held is the stale one");
    check(!pf_ArrivalIsStaleBesideHeldUpdate("P", "P", 3U, 3U) && !pf_ArrivalIsStaleBesideHeldUpdate("P", "P", 4U, 3U), "an equal or a later revision is not");
    check(!pf_ArrivalIsStaleBesideHeldUpdate("P", "Q", 2U, 3U), "nor is a module of another problem");
    check(!pf_ArrivalIsStaleBesideHeldUpdate("P", "P", 0U, 3U) && !pf_ArrivalIsStaleBesideHeldUpdate("", "", 2U, 3U), "nor one that states no revision or no problem");
}

void caseRiderCertifier()
{
    check(pf_CandidateFailureGoesToCertifier(true, true), "a rider whose candidate failed still goes to its certifier");
    check(!pf_CandidateFailureGoesToCertifier(false, true), "a request with no rider ends at its failed solve");
    check(!pf_CandidateFailureGoesToCertifier(true, false), "and so does a rider with no certifier to go to");
}

// A resource leaf's model of one column, y in [0, 10], and one row, y <= 100.
void loadOneColumnModel(OsiClpSolverInterface& solver)
{
    solver.messageHandler()->setLogLevel(0);
    CoinPackedMatrix matrix(false, 0.0, 0.0);
    matrix.setDimensions(0, 1);
    CoinPackedVector row;
    row.insert(0, 1.0);
    matrix.appendRow(row);
    const double colLB[1] = {0.0}, colUB[1] = {10.0}, objective[1] = {1.0};
    const double rowLB[1] = {-solver.getInfinity()}, rowUB[1] = {100.0};
    solver.loadProblem(matrix, colLB, colUB, objective, rowLB, rowUB);
}

// The bounds an allocation pins are put back on every way out: past the guard when a solve throws, and out of the
// leaf's own resource solve when it returns early, after the pin.
void caseBoundsRestored()
{
    OsiClpSolverInterface solver;
    loadOneColumnModel(solver);
    std::vector<pf_SavedColumnBound> saved;
    saved.emplace_back();
    saved.back().column = 0;
    saved.back().lower = 0.0;
    saved.back().upper = 10.0;
    bool threw = false;
    try
    {
        solver.setColBounds(0, 4.0, 4.0);                               // the allocation pins the column at 4
        const pf_RestoreBoundsAtScopeEnd restore(solver, saved);
        throw std::runtime_error("the engine refused the solve");       // and the solve leaves by a failure
    }
    catch (const std::runtime_error&)
    {
        threw = true;
    }
    std::cout << "      bounds_after=[" << solver.getColLower()[0] << "," << solver.getColUpper()[0] << "]\n";
    check(threw && solver.getColLower()[0] == 0.0 && solver.getColUpper()[0] == 10.0, "the model's bounds are the authored ones after a solve that failed");

    // The leaf's own resource solve: the master allocates 4 to the column, the solve pins it there, and the engine the
    // leaf's module names is one the registry cannot make, so the solve returns early.
    if (!enterOwnDirectory("bounds_restored")) { check(false, "the case has a directory of its own"); return; }
    pf_SubprobService_Solver_Manager manager;
    OsiClpSolverInterface* const model = new OsiClpSolverInterface;   // the manager deletes its resource model
    loadOneColumnModel(*model);
    manager.m_ResourceSolver_ptr = model;
    manager.m_ResourceNameToColumn["y"] = 0;
    manager.m_ResourceChildNames.push_back("y");
    manager.m_ResourceMasterNames.push_back("Y");
    pf_AllocationPayload allocation;
    allocation.values.push_back({"Y", 4.0});
    manager.m_CurrentAllocation.payloadJson = allocation.serialize();
    manager.m_HaveCurrentAllocation = true;
    pf_Subprob_Module* const module = new pf_Subprob_Module;
    module->addAttribute("pf.solver.engine", "no_such_engine");
    manager.m_SubprobToSolve_ptr = module;
    pf_ErrorCapture refusal;
    bool answered = true;
    {
        pf_ErrorCaptureScope scope(refusal);
        answered = manager.runResourceSolve();
    }
    manager.m_SubprobToSolve_ptr = nullptr;
    delete module;
    std::cout << "      refusal=" << refusal.nativeDetail << " bounds_after=[" << model->getColLower()[0] << ","
              << model->getColUpper()[0] << "]\n";
    check(!answered && refusal.nativeDetail == "engine=no_such_engine",
          "the leaf's resource solve returns at the engine its module names, which the registry cannot make");
    check(model->getColLower()[0] == 0.0 && model->getColUpper()[0] == 10.0,
          "and the model's bounds are the authored ones after it, though the allocation pinned the column at 4");
}

void caseLimitFlags()
{
    check(!pf_LimitFlagWithholdsProof(false, false), "an optimal status with no limit flag beside it proves");
    check(pf_LimitFlagWithholdsProof(true, false), "a time-limit flag beside it withholds proven");
    check(pf_LimitFlagWithholdsProof(false, true), "so does an iteration-limit flag");
    check(pf_LimitFlagWithholdsProof(true, true), "and both");
}

void caseFarmWord()
{
    check(pf_FarmExtraProved(true, true), "an extra whose own solve proved its answer says so");
    check(!pf_FarmExtraProved(true, false), "one whose own solve proved nothing says nothing was proved");
    check(!pf_FarmExtraProved(false, true), "an extra answered without a solve of its own proved nothing, though the first reply's solve did");
    const std::string word = pf_ClaimProofToken(true, pf_FarmExtraProved(false, true));
    std::cout << "      word=" << word << "\n";
    check(word == PF_CLAIM_TOKEN_UNPROVEN, "its word is an unproven answer's, never the first reply's proven");
}

void caseFarmWorkers()
{
    check(pf_FarmWorkerVerdictAfterSetup(1) == 0 && pf_FarmWorkerVerdictAfterSetup(-1) == 0,
          "ready or refused, the farm's verdict on its workers is untried again after a setup");
    if (!enterOwnDirectory("farm_workers")) { check(false, "the case has a directory of its own"); return; }
    pf_SubprobService_Solver_Manager manager;
    manager.m_FarmThreadState = 1;   // the farm judged its workers ready, on the model the leaf held
    manager.m_FarmThreadModels.push_back(std::unique_ptr<OsiSymSolverInterface>(new OsiSymSolverInterface));
    // A setup arrives. This module carries no model, so the setup fails further on -- after it has let go of the
    // model before, which is what the case reads. The manager keeps the module.
    pf_Subprob_Module* const module = new pf_Subprob_Module;
    const bool setUp = manager.setupSubprob(module);
    std::cout << "      setup=" << (setUp ? 1 : 0) << " verdict=" << manager.m_FarmThreadState
              << " workers=" << manager.m_FarmThreadModels.size() << "\n";
    check(manager.m_FarmThreadState == 0, "after a setup the farm's verdict is untried: the next farmed round judges the new model");
    check(manager.m_FarmThreadModels.empty(), "and no worker holds the model the setup replaced");
}

void caseCommandSolve()
{
    check(pf_FailedCommandSolveReturnsToIdle("begin_subproblem_solve", 1), "a solve a command began, failed: the leaf returns to idle");
    check(!pf_FailedCommandSolveReturnsToIdle("begin_subproblem_solve", 0), "one that succeeded goes on");
    check(!pf_FailedCommandSolveReturnsToIdle("begin_subproblem_solve_for_reduced_costs", 1),
          "a solve prices began raises its failure from its own path");

    if (!enterOwnDirectory("command_solve")) { check(false, "the case has a directory of its own"); return; }
    pf_SubprobService_Solver_Manager manager;
    manager.m_Machine.setStateForTest(pfSolver_ns::st_READY);   // a module is set up; no prices have arrived
    pfCmd_ns::pfCmd solve;
    solve.command = pfCmd_ns::cmd_SOLVE;
    const int status = manager.dispatchAndApply(solve);
    std::cout << "      status=" << status << " state=" << pf_SolverStateMachine::stateName(manager.m_Machine.state()) << "\n";
    check(status != 0, "a solve asked for with no prices to solve against fails");
    check(manager.m_Machine.state() == pfSolver_ns::st_NONE,
          "and the leaf is idle again: it is not left in its running state, where the first prices would be rejected");
}

// The leaf holds campaign B's module. A request of campaign A, accepted before B's module is adopted, is not
// taken up -- not solved, paused, stopped or answered -- and its drop is counted; a request of B is taken up as
// before, and nothing more is counted.
void caseQueuedCampaign()
{
    if (!enterOwnDirectory("queued_campaign")) { check(false, "the case has a directory of its own"); return; }
    pf_SubprobService_Solver_Manager manager;
    pf_Subprob_Module* const module = new pf_Subprob_Module;
    module->addAttribute("pf.submission", "bbbbbbbbbbbbbbbb");
    manager.m_SubprobToSolve_ptr = module;
    pf_Constructs_Courier courier;
    courier.setUtilizeReducedCosts(std::make_shared<pf_Utilize_ReducedCosts>());
    const unsigned long long dropsBefore = pf_IdentityDropCount("REDUCED_COSTS");

    pf_ReducedCostsSnapshot foreign;
    foreign.subprobServiceId = 10048ULL;
    foreign.iterCount = 3UL;
    foreign.campaign = "aaaaaaaaaaaaaaaa";
    foreign.namesCampaign = true;
    (void)manager.onReducedCostsEvent(foreign, &courier);
    check(!manager.m_HaveCurrentReducedCosts, "a request of campaign A is not taken up by a leaf holding campaign B's module");
    check(pf_IdentityDropCount("REDUCED_COSTS") == dropsBefore + 1ULL, "and its drop is counted");

    pf_ReducedCostsSnapshot own = foreign;
    own.iterCount = 4UL;
    own.campaign = "bbbbbbbbbbbbbbbb";
    (void)manager.onReducedCostsEvent(own, &courier);
    check(manager.m_HaveCurrentReducedCosts && manager.m_CurrentReducedCosts.iterCount == 4UL,
          "a request of campaign B is taken up as before");
    check(pf_IdentityDropCount("REDUCED_COSTS") == dropsBefore + 1ULL, "and nothing more is counted");

    manager.m_SubprobToSolve_ptr = nullptr;
    delete module;
}

}   // namespace

int main(int argc, char** argv)
{
    const std::string which = (argc > 1) ? argv[1] : "";
    if (which == "packed_point") casePackedPoint();
    else if (which == "reply_campaign") caseReplyCampaign();
    else if (which == "confirm_as_sent") caseConfirmAsSent();
    else if (which == "confirm_finite") caseConfirmFinite();
    else if (which == "confirm_linear") caseConfirmLinear();
    else if (which == "failure_prices") caseFailurePrices();
    else if (which == "refused_setup") caseRefusedSetup();
    else if (which == "held_update") caseHeldUpdate();
    else if (which == "rider_certifier") caseRiderCertifier();
    else if (which == "bounds_restored") caseBoundsRestored();
    else if (which == "limit_flags") caseLimitFlags();
    else if (which == "farm_word") caseFarmWord();
    else if (which == "farm_workers") caseFarmWorkers();
    else if (which == "command_solve") caseCommandSolve();
    else if (which == "queued_campaign") caseQueuedCampaign();
    else
    {
        std::cout << "usage: pf_LeafRules_Tests <case> (the cases are listed at the head of the source)\n";
        return 2;
    }
    std::cout << g_Checks << " checks, " << g_Failures << " failed\n";
    return g_Failures == 0 ? 0 : 1;
}
