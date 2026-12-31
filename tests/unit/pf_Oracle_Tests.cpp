//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_Oracle_Tests.cpp -- THE ORACLE AND THE ENGINES (pf_Oracle.h).
//
// What this test holds: that with NOTHING set the oracle is on -- every key
// at its default, every rule it stands on true whatever the environment says (each retired variable is set AGAINST
// its rule before the first read) -- that each key takes its values through
// PF_CONFIG's own parser and refuses any other by name, that the settings
// which follow the node's arm follow it, that the pf_Exp*.h headers'
// readers answer what pf_Oracle.h answers and read no variable of their own,
// and that every retired variable of the group is named once and found when
// a process still carries it.
//
//   pf_Oracle_Tests            nothing set
//   pf_Oracle_Tests --gpu      run by ctest with PF_CONFIG naming a GPU engine,
//                              its row threshold and the application contract
//   pf_Oracle_Tests --none     run by ctest with PF_CONFIG naming no placement,
//                              copies and the arm's keys: what stands on a
//                              placement has nothing to act on

#include "pf_Oracle.h"
#include "pf_Contract.h"
#include "pf_OracleConfirm.h"
#include "pf_SubtreeModel.h"
#include "pf_HonestMids.h"
#include "pf_ContractSettings.h"
#include "pf_GapTrace.h"
#include "pf_RoundExactness.h"
#include "pf_ZeroOptimum.h"
#include "pf_BranchInMaster.h"
#include "pf_WarmMids.h"
#include "pf_ConfirmRoute.h"
#include "pf_ExactFallback.h"
#include "pf_RootExact.h"
#include "pf_OracleEngine.h"
#include "pf_EngineContract.h"
#include "pf_MipNoPoint.h"
#include "pf_CandidateLedger.h"

#include <cstdlib>
#include <iostream>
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

/** A retired variable's value AGAINST it: unlike its default -- a number moved, a word changed, else 1 -- the value that
 *  would turn its rule off, or move its key, were it read. */
std::string pf_AgainstValue(const pf_ConfigRetired& row)
{
    const std::string fallback = row.defaultValue;
    if (fallback.empty()) return "1";
    char* end = nullptr;
    const double value = std::strtod(fallback.c_str(), &end);
    if (end != fallback.c_str() && *end == '\0') return value == 0.0 ? "1" : "0";
    return fallback + "_against";
}

void testRulesO()
{
    check(pf_OracleMidPool() && pf_MidPoolEnabled(), "O: a mid keeps its pool (its retired switch set against it in the environment)");
    check(pf_OracleHonestMid() && pf_HonestMidEnabled() && pf_OracleInexactGuard() && pf_InexactGuardEnabled() && pf_ReaskLimit() == 3,
          "O: honest mids and the guard over them, three re-asks (its retired switch set against it in the environment)");
    check(pf_RemoteNoFallbackMode() == 1 && pf_RemoteNoFallbackEnabled() && pf_WindowExitEnabled(),
          "O: no local fallback for a remote block, and the window exit (its retired switch set against it in the environment)");
    check(pf_TrueBoundEnabled() && pf_ExactGapScope() == pf_GapScope::Both && pf_ExactRoundEnabled(),
          "O: the true bound, the exact gap rules at the root and at mids, the exact round (its retired switch set against it in the environment)");
    check(pf_ExactIncumbentMode() == 2 && pf_ZeroOptimumEnabled() && pf_OracleVerifyPoint() && pf_StopResolvableEnabled(),
          "O: the exact incumbent in mode 2, a zero optimum is an optimum, every outgoing point checked, the resolvable stop");
    check(pf_ReaskLoopStop() == 20L, "O: the re-ask loop's stop is 20 (its retired switch set against it in the environment)");
    check(pf_OracleResolveMode() == pf_OracleResolve::Primal && std::string(pf_OracleResolveName()) == "primal",
          "O: the fused LP is re-solved by the primal simplex (its retired switch set against it in the environment)");
    check(pf_UstarParallel(), "O: the prices at the fused duals are asked together (its retired switch set against it in the environment)");
    check(pf_BranchInMasterEnabled() && pf_ErrorBoundEnabled() && pf_EvalFathomRecordEnabled(),
          "O: branching enforced in the master, an error carries its bound, the eval-fathom with its record");
    check(pf_MidBudgetCalls() == 0L && pf_MidBudgetSeconds() == 0.0 && pf_MidBudgetCallsAutoFixed() == 0L && pf_MidBudgetSAutoEnabled(),
          "O: no named mid budget is read (its retired switch set against it, _CALLS=5, _CALLS_AUTO=fixed:7 in the environment); a mid's seconds budget is always derived");
}

void testKeyForms()
{
    const pf_Config defaults;
    check(defaults.get("pf.oracle.placement") == "all" && defaults.get("pf.oracle.dual_step") == "on" && defaults.get("pf.oracle.confirm") == "recursive"
          && defaults.get("pf.oracle.confirm_wait_ms") == "5000" && defaults.get("pf.oracle.confirm_route") == "auto"
          && defaults.get("pf.oracle.subtree_model") == "gather" && defaults.get("pf.oracle.dump_dir").empty() && defaults.get("pf.oracle.mid_full_point") == "off",
          "defaults: placement all, dual_step on, confirm recursive, confirm_wait_ms 5000, confirm_route auto, subtree_model gather, no dump, mid_full_point off");
    check(defaults.get("pf.oracle.mid_warm") == "auto" && defaults.get("pf.oracle.mid_warm_topk") == "4" && defaults.get("pf.oracle.mid_compress") == "auto"
          && defaults.get("pf.oracle.mid_budget") == "auto", "defaults: the arm's four keys: mid_warm auto, mid_warm_topk 4, mid_compress auto, mid_budget auto");
    pf_Config named;
    named.parse("pf.oracle.placement=mids;pf.oracle.dual_step=off;pf.oracle.confirm=one_level;pf.oracle.confirm_wait_ms=250;pf.oracle.confirm_route=recursive;"
                "pf.oracle.subtree_model=copy;pf.oracle.dump_dir=/tmp/x;pf.oracle.mid_full_point=on;pf.oracle.mid_warm=on;pf.oracle.mid_warm_topk=0;"
                "pf.oracle.mid_compress=off;pf.oracle.mid_budget=window");
    check(named.refusals().empty() && named.get("pf.oracle.placement") == "mids" && named.get("pf.oracle.confirm") == "one_level"
          && named.getLong("pf.oracle.confirm_wait_ms") == 250L && named.get("pf.oracle.dump_dir") == "/tmp/x" && named.get("pf.oracle.mid_budget") == "window",
          "PF_CONFIG names the twelve keys of section O");
    for (const char* placement : {"all", "mids", "frontier", "none"})
    {
        pf_Config one;
        one.parse(std::string("pf.oracle.placement=") + placement);
        check(one.refusals().empty() && one.get("pf.oracle.placement") == placement, std::string("pf.oracle.placement takes ") + placement);
    }
    pf_Config refused;
    refused.parse("pf.oracle.placement=off;pf.oracle.placement=root;pf.oracle.dual_step=1;pf.oracle.confirm=2;pf.oracle.confirm_wait_ms=0;"
                  "pf.oracle.confirm_route=ledger;pf.oracle.subtree_model=fused;pf.oracle.mid_warm=1;pf.oracle.mid_compress=0;pf.oracle.mid_budget=64;pf.oracle.mid_full_point=1");
    check(refused.refusals().size() == 11U && refused.get("pf.oracle.placement") == "all" && refused.get("pf.oracle.confirm") == "recursive",
          "a word a key does not take is refused by name and the default stands (11 refusals; `off` is not a placement)");
    check(named.recordText().find(" cfg.oracle.placement=mids") != std::string::npos && defaults.recordText().find(" cfg.oracle.dump_dir=-") != std::string::npos,
          "the process's record names the keys (cfg.oracle.placement=..., an empty one as -)");
}

void testArm()
{
    const int was = pf_OracleNodeArmCell().load();
    pf_OracleNodeArmCell().store(-1);
    check(!pf_OracleIntegerArm() && !pf_OracleMidWarm() && pf_OracleMidCompress() == -1 && !pf_OracleMidBudgetAdaptive(),
          "the arm, not yet read: the LP arm (no warm seed, DIP's own compression, the window alone)");
    pf_OracleNodeArmCell().store(1);
    check(pf_OracleIntegerArm() && pf_OracleMidWarm() && pf_WarmMidsEnabled() && pf_OracleMidWarmTopK() == 4L && pf_WarmTopK() == 4L
          && pf_OracleMidCompress() == 0 && pf_MidCompress() == 0 && pf_OracleMidBudgetAdaptive() && pf_MidBudgetCallsAutoMode() == 2,
          "an integer node: the warm seed of the best 4 a block, compression filed off, the adaptive budget (its retired switch set against it in the environment)");
    check(pf_OracleArmText() == "arm=integer warm=1 warm_topk=4 compress=0 budget=adaptive", "its record: " + pf_OracleArmText());
    pf_OracleNodeArmCell().store(0);
    check(!pf_OracleMidWarm() && !pf_WarmMidsEnabled() && pf_OracleMidCompress() == -1 && pf_MidCompress() == -1 && !pf_OracleMidBudgetAdaptive()
          && pf_MidBudgetCallsAutoMode() == 0, "an LP node: no warm seed (its retired switch set against it in the environment), DIP's own compression, the window alone");
    check(pf_OracleArmText() == "arm=lp warm=0 warm_topk=4 compress=dip budget=window", "its record: " + pf_OracleArmText());
    pf_OracleNodeArmCell().store(was);
}

void testKeysI()
{
    const pf_Config defaults;
    check(defaults.get("pf.oracle.integer") == "mip_nodes" && defaults.get("pf.oracle.mip_s") == "10" && defaults.get("pf.oracle.mip_gap") == "0"
          && defaults.get("pf.oracle.mip_s_mid") == "0" && defaults.get("pf.oracle.mip_no_point") == "warm" && defaults.get("pf.oracle.root_exact") == "on"
          && defaults.get("pf.oracle.root_compress") == "off" && defaults.get("pf.oracle.root_margin_s") == "0"
          && defaults.get("pf.oracle.root_budget_guard_s") == "60" && defaults.get("pf.oracle.root_round_budget") == "0",
          "defaults of section I: integer mip_nodes, mip_s 10, mip_gap 0, mip_s_mid 0, mip_no_point warm, root_exact on, root_compress off, root_margin_s 0, root_budget_guard_s 60, root_round_budget 0");
    pf_Config named;
    named.parse("pf.oracle.integer=mip;pf.oracle.mip_s=2;pf.oracle.mip_gap=0.01;pf.oracle.mip_s_mid=2.5;pf.oracle.mip_no_point=plan;pf.oracle.root_exact=node0;"
                "pf.oracle.root_compress=off;pf.oracle.root_margin_s=90;pf.oracle.root_budget_guard_s=0;pf.oracle.root_round_budget=1");
    check(named.refusals().empty() && named.get("pf.oracle.integer") == "mip" && named.getDouble("pf.oracle.mip_gap") == 0.01
          && named.get("pf.oracle.root_exact") == "node0" && named.getDouble("pf.oracle.root_margin_s") == 90.0, "PF_CONFIG names the ten keys of section I");
    pf_Config refused;
    refused.parse("pf.oracle.integer=dual_only;pf.oracle.integer=skip;pf.oracle.integer=plan;pf.oracle.mip_s=0;pf.oracle.mip_gap=2;pf.oracle.mip_no_point=cold;"
                  "pf.oracle.root_exact=1;pf.oracle.root_compress=0;pf.oracle.root_round_budget=-1");
    check(refused.refusals().size() == 9U && refused.get("pf.oracle.integer") == "mip_nodes",
          "dual_only, skip and plan are not modes of the key, and every other word a key does not take is refused by name (9 refusals)");
    check(pf_OracleIntegerMip() && pf_OracleIntegerMipNodes() && pf_OracleIntegerMip() && pf_OracleIntegerMipNodes() && pf_OracleIntegerSeeded()
          && std::string(pf_OracleIntegerRaw()) == "mip_nodes", "nothing set: the fused MIP at the nodes that hold an integer column (its retired switch set against it in the environment)");
    check(!pf_OracleIntegerPlan() && !pf_OracleIntegerSkip() && !pf_OracleIntegerDualOnly() && pf_OracleIntegerKnown(),
          "dual_only, skip and plan are not reachable");
    check(pf_OracleMipSeconds() == 10.0 && pf_OracleMipGap() == 0.0 && !pf_OracleMipSecondsMidSet() && pf_OracleMipSecondsMid() == 10.0,
          "nothing set: the caps are 10 s and gap 0 at the root and at a mid (its retired switch set against it, _GAP=0.5, _MID=3 in the environment)");
    check(pf_MipNoPointWarm() && std::string(pf_MipNoPointRaw()) == "warm" && pf_MipNoPointKnown(), "nothing set: a capped fused MIP with no point starts its campaign warm (its retired switch set against it in the environment)");
    check(pf_RootExact() && !pf_RootExactNode0() && pf_ExactNodeScope() == pf_GapScope::None,
          "nothing set: the root is priced to its end at every node (its retired switch set against it in the environment); its retired switch set against it is not read");
    check(pf_OracleRootCompress() == false, "nothing set: DIP's column compression at the root of a tree that holds an oracle is filed off");
    check(pf_OracleStopTolValue() == 0.0 && !pf_OracleStopTolEnabled(), "an early stop inside a tolerance is not a setting (its retired switch set against it in the environment is not read)");
    check(pf_RootRoundBudget() == 0L && pf_RootBudgetGuardSeconds() == 60.0,
          "nothing set: no round budget, the root's guard 60 s (its retired switch set against it in the environment)");
    // THE ROOT'S BUDGET IS DERIVED: W less the mids' own margin, 2 x max(W/10, 5)
    check(pf_OracleRootBudgetFor(1200L) == 960.0, "the root's budget at W = 1,200 is 960 s");
    check(pf_OracleRootBudgetFor(2400L) == 1920.0 && pf_OracleRootBudgetFor(1800L) == 1440.0 && pf_OracleRootBudgetFor(900L) == 720.0
          && pf_OracleRootBudgetFor(600L) == 480.0, "... 1,920 at 2,400; 1,440 at 1,800; 720 at 900; 480 at 600: where the mids' windows close");
    check(pf_OracleRootBudgetFor(300L) == 240.0 && pf_OracleRootBudgetFor(40L) == 30.0 && pf_OracleRootBudgetFor(10L) == 0.0,
          "... 240 at 300 (a constant 240 would leave 60); 30 at 40 (the 5 s floor of a margin); none at 10");
    check(pf_OracleRootBudgetFor(0L) == 0.0 && pf_OracleRootBudgetFor(-1L) == 0.0, "no window (an application that does not wait): no budget");
    check(pf_OracleRecordI().find("oracle.integer_in_force=mip_nodes") != std::string::npos && pf_OracleRecordI().find("cfg.oracle.root_exact=on") != std::string::npos,
          "the record of section I names the mode in force and the keys");
}

void testKeysE()
{
    const pf_Config defaults;
    check(defaults.get("pf.oracle.engine") == "auto" && defaults.get("pf.oracle.engine_exact") == "auto" && defaults.get("pf.oracle.engine_exact_min_rows") == "50000"
          && defaults.get("pf.oracle.engine_gpu") == "none" && defaults.get("pf.oracle.engine_gpu_min_rows") == "250000" && defaults.get("pf.oracle.engine_tol") == "1e-9"
          && defaults.get("pf.oracle.engine_pcr") == "on" && defaults.get("pf.oracle.engine_s") == "0" && defaults.get("pf.oracle.point_contract") == "0"
          && defaults.get("pf.oracle.gpu_lock") == "/tmp/pf_gpu.lock" && defaults.get("pf.oracle.dual_zero") == "1e-7"
          && defaults.get("pf.oracle.engine_gpu_mip") == "none",
          "defaults of section E: engine auto, engine_exact auto at 50000 rows, engine_gpu none at 250000 rows, engine_gpu_mip none, engine_tol 1e-9, engine_pcr on, engine_s 0, point_contract 0, gpu_lock /tmp/pf_gpu.lock, dual_zero 1e-7");
    pf_Config named;
    named.parse("pf.oracle.engine=highs;pf.oracle.engine_exact=clp;pf.oracle.engine_exact_min_rows=20000;pf.oracle.engine_gpu=cuopt_pdlp;pf.oracle.engine_gpu_min_rows=10000;"
                "pf.oracle.engine_tol=1e-8;pf.oracle.engine_pcr=off;pf.oracle.engine_s=3000;pf.oracle.point_contract=1e-6;pf.oracle.gpu_lock=/tmp/x.lock;pf.oracle.dual_zero=1e-6;"
                "pf.oracle.engine_gpu_mip=cuopt_heuristics");
    check(named.refusals().empty() && named.get("pf.oracle.engine_gpu") == "cuopt_pdlp" && named.getLong("pf.oracle.engine_gpu_min_rows") == 10000L
          && named.getDouble("pf.oracle.point_contract") == 1.0e-6 && named.getDouble("pf.oracle.engine_s") == 3000.0
          && named.get("pf.oracle.engine_gpu_mip") == "cuopt_heuristics", "PF_CONFIG names twelve of the thirteen keys of section E (all but pf.oracle.root_warm)");
    pf_Config refused;
    refused.parse("pf.oracle.engine=cuopt_pdlp;pf.oracle.engine=cuopt_barrier;pf.oracle.engine_exact=cbc;pf.oracle.engine_gpu=pdlp;pf.oracle.engine_gpu_min_rows=0;"
                  "pf.oracle.engine_tol=0;pf.oracle.engine_pcr=1;pf.oracle.point_contract=0.5;pf.oracle.dual_zero=1;pf.oracle.engine_gpu_mip=cuopt_pdlp");
    check(refused.refusals().size() == 10U && refused.get("pf.oracle.engine") == "auto" && refused.get("pf.oracle.engine_gpu") == "none"
          && refused.get("pf.oracle.engine_gpu_mip") == "none",
          "a GPU engine is not a value of pf.oracle.engine, a linear GPU engine is not one of pf.oracle.engine_gpu_mip, and every other word a key does not take is refused by name (10 refusals)");
    // nothing set: the GPU is off, the door of the contract is shut
    check(!pf_OracleEngineGpuMipNamed() && pf_OracleEngineGpuMipName() == "none", "nothing set: the root's fused MIP is CBC's");
    check(pf_OracleEngineName() == "auto" && !pf_OracleEngineGpuNamed() && pf_OracleEngineValue() == pf_OracleEngine::Auto,
          "nothing set: the engine is auto and no GPU engine is named (its retired switch set against it, _AUTO=cuopt_pdlp in the environment)");
    check(std::string(pf_OracleEngineChoose(18708L, true).engine) == "clp" && std::string(pf_OracleEngineChoose(18708L, true).chosenBy) == "auto_exact_clp"
          && pf_OracleEngineChoose(18708L, true).threshold == 50000L, "auto, nothing named: a fused LP of 18,708 rows is CLP's (below 50,000)");
    check(std::string(pf_OracleEngineChoose(266964L, true).engine) == "highs" && std::string(pf_OracleEngineChoose(266964L, true).chosenBy) == "auto_exact_highs",
          "auto, nothing named: a fused LP of 266,964 rows is HiGHS's (the GPU is off by default)");
    check(std::string(pf_OracleEngineChoose(49999L, false).engine) == "clp" && std::string(pf_OracleEngineChoose(50000L, false).engine) == "highs",
          "the exact engines part at pf.oracle.engine_exact_min_rows: 49,999 CLP, 50,000 HiGHS");
    check(pf_OraclePointContract() == 0.0 && pf_EnginePointAccept() == 0.0 && pf_EnginePointAcceptRaw() == "<unset>",
          "nothing set: strict -- no application contract (its retired switch set against it in the environment)");
    check(!pf_OracleTolZeroFiled() && !pf_EngineSeedFix(), "nothing set: DIP's TolZero is not filed (no GPU engine is named; its retired switch set against it in the environment)");
    check(pf_EngineRefusedFallbackSet() && pf_EngineRefusedFallback(266964L) == "highs" && pf_EngineRefusedFallback(18708L) == "clp",
          "the way back is always there, to the exact engine by rows (its retired switch set against it in the environment)");
    check(pf_ContractProofWord() && pf_EnginePointCloseApp(), "under the contract the proof says so and the close reads its scale, by rule (its retired switch set against it in the environment)");
    check(pf_OracleEngineTol() == 1.0e-9 && pf_OracleEnginePerConstraint() && pf_OracleEngineSecondsNamed() == 0.0 && pf_OracleGpuEngineSeconds() == 300.0
          && pf_OracleEngineSecondsFor(533638L) > 3200.0 && pf_OracleEngineSecondsFor(266964L) == 472.0,
          "nothing set: the GPU engine's tolerance 1e-9 per constraint; the limits by the rule: 300 s for a GPU engine, 472 s and 3,210 s for the exact engine at 266,964 and 533,638 rows");
    check(pf_GpuLockPath() == "/tmp/pf_gpu.lock" && pf_OracleDualZero() == 1.0e-7, "nothing set: the host's GPU lock and the dual repair's band (its retired switch set against it in the environment)");
    check(!pf_EngineTrace(), "the test hook PF_TEST_ENGINE_TRACE is inert (the retired its retired switch set against it is not read)");
    check(pf_OracleRecordE().find("oracle.fallback=1") != std::string::npos && pf_OracleRecordE().find("cfg.oracle.engine_gpu=none") != std::string::npos
          && pf_OracleRecordE().find("cfg.oracle.engine_gpu_mip=none") != std::string::npos
          && pf_OracleRecordE().find("oracle.tolzero_filed=-") != std::string::npos, "the record of section E names the rules and the keys");
}

void testRetired()
{
    const std::vector<std::string> found = pf_Config::retiredFound();
    for (const pf_ConfigRetired& row : pf_ConfigDetail::retired())
    {
        bool named = false;
        for (const std::string& line : found)
        {
            if (line.find(std::string("retired=") + row.variable + " replaced_by=") == 0U) named = true;
        }
        check(named, std::string("retired, refused by name and not read: ") + row.variable);
    }
}

void testRecord()
{
    const std::string record = pf_OracleRecordO();
    check(record.find("oracle.mid_pool=1") != std::string::npos && record.find("oracle.remote_no_fallback=1") != std::string::npos
          && record.find("oracle.exact_incumbent=2") != std::string::npos && record.find("oracle.reask_loop_stop=20") != std::string::npos
          && record.find("oracle.resolve=primal") != std::string::npos, "the record names the rules of section O");
    check(record.find("cfg.oracle.placement=") != std::string::npos && record.find("cfg.oracle.mid_budget=") != std::string::npos,
          "the record names the keys of section O by their names");
}

}  // namespace

int main(int argc, char* argv[])
{
    const std::string mode = (argc > 1) ? std::string(argv[1]) : std::string();
    // every retired variable of the table, set AGAINST its rule or its key, before anything of pf_Oracle.h is read
    for (const pf_ConfigRetired& row : pf_ConfigDetail::retired()) ::setenv(row.variable, pf_AgainstValue(row).c_str(), 1);
    if (mode.empty())
    {
        ::unsetenv("PF_CONFIG");
        testRulesO();
        testKeyForms();
        check(pf_OraclePlacementName() == "all" && pf_OraclePlaced() && pf_OraclePlacementValue() == pf_OraclePlacement::All
              && pf_OracleEnabled() && pf_OracleSeeds() && std::string(pf_OracleValue()) == "all",
              "nothing set: an oracle at every mid and the root (its retired switch set against it in the environment)");
        check(pf_OracleDualStep() && pf_OracleDualsEnabled(), "nothing set: the dual step (its retired switch set against it in the environment)");
        check(pf_OracleConfirmLevel() == 2 && pf_OracleConfirmLevel() == 2 && pf_OracleConfirmEnabled() && pf_ConfirmWaitMs() == 5000L,
              "nothing set: recursive confirmation, 5000 ms (its retired switch set against it in the environment)");
        check(pf_ConfirmRouteValue() == pf_ConfirmRoute::Auto && pf_ConfirmRouteBeyondHull(), "nothing set: the confirmation's route is auto (its retired switch set against it in the environment)");
        check(pf_OracleSubtreeGather() && pf_SubtreeGatherEnabled() && std::string(pf_SubtreeModelName()) == "gather",
              "nothing set: the children's own models are gathered (its retired switch set against it in the environment)");
        check(pf_OracleDumpDir().empty() && pf_OracleDumpDir().empty(), "nothing set: no dump (its retired switch set against it in the environment)");
        check(!pf_OracleMidFullPoint() && !pf_MidFullPointEnabled(), "nothing set: a mid replies with its interface columns (its retired switch set against it in the environment)");
        // the correctness contract's four rules that stand on the oracle's defaults: in force with nothing set
        check(pf_ContractReaskExact(), "the contract's exact re-ask is in force with nothing set");
        check(pf_ContractWindowBound() && pf_ContractWindowGatheredWanted() && std::string(pf_ContractWindowSourceName()) == "gathered",
              "the contract's window bound is in force with nothing set, the gathered relaxation behind it");
        check(pf_ContractModelProbe(), "the contract's model probe is in force with nothing set");
        testArm();
        testKeysI();
        testKeysE();
        testRetired();
        testRecord();
    }
    else if (mode == "--none")
    {
        // PF_CONFIG (ctest's): pf.oracle.placement=none;pf.oracle.subtree_model=copy;pf.oracle.mid_warm=on;pf.oracle.mid_compress=on;pf.oracle.mid_budget=adaptive
        check(pf_OraclePlacementName() == "none" && !pf_OraclePlaced() && pf_OraclePlacementValue() == pf_OraclePlacement::None
              && pf_OracleEnabled() && !pf_OracleSeeds(), "placement none: no master is placed; the per-campaign record is still written");
        check(pf_OracleDualStepKey() && !pf_OracleDualStep() && !pf_OracleDualsEnabled(), "placement none: the dual step has nothing to act on (its key still reads on)");
        check(pf_OracleConfirmLevel() == 0 && !pf_OracleConfirmEnabled(), "placement none: nothing to confirm");
        check(!pf_OracleSubtreeGatherKey() && !pf_OracleSubtreeGather() && !pf_SubtreeGatherEnabled(), "subtree_model copy: nothing is gathered");
        check(pf_ContractReaskExact() && pf_ContractWindowBound(), "the contract's exact re-ask and window bound are in force whatever the placement");
        check(!pf_ContractWindowGatheredWanted() && std::string(pf_ContractWindowSourceName()) == "none",
              "with copies, no gathered relaxation stands behind the window's bound (and no document declares its copies relaxations)");
        check(!pf_ContractModelProbe(), "the contract's model probe has nothing to act on where no master is placed");
        check(!pf_OracleIntegerMip() && !pf_OracleIntegerSeeded() && std::string(pf_OracleIntegerRaw()).empty() && pf_OracleRecordI().find("oracle.integer_in_force=none") != std::string::npos,
              "placement none: the fused MIP has nothing to stand on (oracle.integer_in_force=none)");
        pf_OracleNodeArmCell().store(0);
        check(pf_OracleMidWarm() && pf_OracleMidCompress() == 1 && pf_OracleMidBudgetAdaptive(),
              "the arm's keys named: on, on, adaptive at an LP node too (a key other than auto is itself)");
        pf_OracleNodeArmCell().store(-1);
    }
    else if (mode == "--gpu")
    {
        // PF_CONFIG (ctest's): pf.oracle.engine_gpu=cuopt_pdlp;pf.oracle.engine_gpu_min_rows=10000;pf.oracle.point_contract=1e-6
        check(pf_OracleEngineGpuNamed() && std::string(pf_OracleEngineChoose(18708L, true).engine) == "cuopt_pdlp"
              && std::string(pf_OracleEngineChoose(18708L, true).chosenBy) == "auto_gpu_root" && pf_OracleEngineChoose(18708L, true).threshold == 10000L,
              "a GPU engine named: the ROOT's fused LP of 18,708 rows (at or above the 10,000 named) is the GPU engine's");
        check(std::string(pf_OracleEngineChoose(18708L, false).engine) == "clp" && std::string(pf_OracleEngineChoose(18708L, false).chosenBy) == "auto_exact_clp"
              && std::string(pf_OracleEngineChoose(533638L, false).engine) == "highs",
              "a MID never takes the GPU engine: CLP at 18,708 rows, HiGHS at 533,638, whatever is named");
        check(std::string(pf_OracleEngineChoose(9999L, true).engine) == "clp", "the root below the named rows: the exact engine");
        check(pf_EngineChoiceFor(18708L, true).cuopt() && pf_EngineChoiceFor(18708L, true).inexact() && !pf_EngineChoiceFor(18708L, false).cuopt(),
              "the service's own choice is the rule's: an inexact GPU engine at the root, an exact engine at a mid");
        check(pf_OracleTolZeroFiled() && pf_EngineSeedFix(), "where a GPU engine is named DIP's TolZero is filed at 1e-12");
        check(pf_OraclePointContract() == 1.0e-6 && pf_EnginePointAccept() == 1.0e-6 && pf_EnginePointAcceptRaw() == "1e-6",
              "the application contract at the tolerance the deployment named");
        check(pf_EngineRefusedFallback(18708L) == "clp" && pf_EngineRefusedFallback(266964L) == "highs", "the way back behind the GPU solve is the exact engine by rows");
        check(pf_OracleRecordE().find("oracle.gpu_root_only=1") != std::string::npos && pf_OracleRecordE().find("oracle.tolzero_filed=1e-12") != std::string::npos
              && pf_OracleRecordE().find("cfg.oracle.engine_gpu=cuopt_pdlp") != std::string::npos, "the record of section E says so");
    }
    else
    {
        std::cout << "usage: pf_Oracle_Tests [--none|--gpu]\n";
        return 2;
    }
    std::cout << "checks=" << g_Checks << " failures=" << g_Failures << "\n";
    return g_Failures == 0 ? 0 : 1;
}
