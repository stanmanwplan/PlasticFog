//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_Oracle.h -- THE ORACLE AND THE ENGINES: how a campaign proves.
//
// A campaign of PlasticFog is a master pricing its children until its bound
// and its point meet. Column generation alone takes one column a child a
// round, and depth multiplies the rounds. The SUBTREE ORACLE is the shorter
// way to the same proof: before a master prices anyone it solves the FUSED
// model of its whole subtree -- its own rows over the children's own models,
// gathered up the tree -- seeds each child's part of that optimum as the
// campaign's first columns once the child has confirmed it, prices every
// child ONCE at the fused optimum's duals, and stops where the seeded master
// and the bound those exact prices form are within the stop tolerance: ONE
// ROUND. The fused model only steers; every column a child returns is
// admitted at its true reduced cost and the proof comes from exact exchanges
// alone.
//
// EVERY SETTING OF IT IS A KEY of pf_Config.h (`pf.oracle.<name>`, one
// default, given through PF_CONFIG); every correctness rule it stands on is
// a function here that is simply true; docs/configuration/oracle_and_engines.md
// gives the reason for each default. The reading functions in pf_OraclePlacement.h, pf_OracleConfirm.h,
// pf_HonestMids.h, pf_ContractSettings.h and the other oracle headers are
// adapters over the functions below: none reads an environment variable of
// this group, and a service's record lines keep their established names.
//
// O. THE SUBTREE ORACLE -- ON BY DEFAULT
//
//   pf.oracle.placement      all | mids | frontier | none            all
//       which masters solve the fused model before a campaign: every mid and
//       the root; every mid; the mids none of whose children is a mid; none
//       (the campaign is the one before the oracle, with every rule below).
//       Where the dual step is on (the default) `mids` places the masters
//       over leaves only, as `frontier` does: the fused MIP is solved where a
//       master's children are leaves. A leaf is not a master: nothing is
//       placed there.
//   pf.oracle.dual_step      on | off                                on
//       the first round after seeding priced at the fused optimum's duals,
//       its Lagrangian bound filed; off = the seeds alone.
//   pf.oracle.confirm        recursive | one_level | off             recursive
//       a slice for a mid child is seeded only once the child has confirmed
//       it against its own model; recursive = the child asks ITS mid children.
//   pf.oracle.confirm_wait_ms   a mid's wait for a mid child's answer   5000
//   pf.oracle.confirm_route  auto | hull | recursive                 auto
//       how a candidate's part is confirmed at a mid over mids.
//   pf.oracle.subtree_model  gather | copy                           gather
//       the fused model built from the children's own models, or from the
//       document's local copies of them.
//   pf.oracle.dump_dir       <directory>                             (none)
//       the root's fused LP written there once; a missing directory is made.
//   pf.oracle.mid_full_point off | on                                off
//       a mid's reply carries every column of its recomposed point, not its
//       interface columns alone (for a parent that checks the point against
//       a local copy of the mid's whole subtree; the gathered models make it
//       unnecessary).
//
//   THE NODE'S ARM. A mid's own campaign is set differently at a node whose
//   subtree holds an integer column and at one whose subtree is pure LP: the
//   warm seed, DIP's compression and the adaptive budget serve a search over
//   integer leaves and change an LP campaign's path for nothing. A master
//   whose subtree holds an integer column runs the INTEGER arm, one whose
//   subtree is pure LP the LP arm:
//   pf.oracle.mid_warm       auto | on | off                         auto
//       each new campaign of a mid seeded with the best pooled points of its
//       children (auto: at an integer node).
//   pf.oracle.mid_warm_topk  how many a block (0 = every pooled point)   4
//   pf.oracle.mid_compress   auto | on | off                         auto
//       DIP's column compression at a mid (auto: off at an integer node,
//       DIP's own at an LP node).
//   pf.oracle.mid_budget     auto | adaptive | window                auto
//       a mid campaign's budget (auto: adaptive at an integer node, window
//       at an LP node). adaptive = the call budget clamp(2 x the median of
//       its last 8 completed campaigns, 16, 512) and a third of the wait its
//       parent can still give; window = the campaign's window alone.
//
// THE RULES WITH NO KEY (each has its record):
//   the mid's pool of its children's points          phase=pool
//   honest mids and the guard over them (3 re-asks)  PF_HONEST_MID gate ...
//   no local fallback for a remote block             PF_CONTRACT_SETTINGS gate ...
//   the window exit                                  PF_WINDOW_EXIT event=window_exit
//   the true bound published; the exact gap rules; the exact round; the
//   exact incumbent (mode 2); a zero optimum is an optimum; every outgoing
//   point checked; the resolvable stop; the re-ask loop's stop at 20
//   the fused LP re-solved by the primal simplex     resolve=primal
//   the prices at the fused duals asked together     PF_USTAR_PRICES event=step ... parallel=1
//   DIP's branching enforced in the master; an `error` carries its bound;
//   the eval-fathom with its record
//
// DDS-free: the standard library and pf_Config.h.

#pragma once

#include <atomic>
#include <cstdlib>
#include <string>
#include <unistd.h>

#include "pf_Config.h"

namespace pf_OracleDetail
{
inline const std::string& text(const char* key)
{
    // one std::string per key per process, read once
    static std::map<std::string, std::string> cache;
    static std::mutex guard;
    std::lock_guard<std::mutex> lock(guard);
    std::map<std::string, std::string>::iterator found = cache.find(key);
    if (found == cache.end()) found = cache.insert(std::make_pair(std::string(key), pf_Config::instance().get(key))).first;
    return found->second;
}
}  // namespace pf_OracleDetail

//---------------------------------------------------------------------------
// O. THE SUBTREE ORACLE (keys)
//---------------------------------------------------------------------------

/** pf.oracle.placement: all | mids | frontier | none. */
inline const std::string& pf_OraclePlacementName()
{
    static const std::string name = pf_Config::instance().get("pf.oracle.placement");
    return name;
}

/** True where some master is placed (all, mids or frontier). */
inline bool pf_OraclePlaced()
{
    static const bool placed = (pf_OraclePlacementName() != "none");
    return placed;
}

/** pf.oracle.dual_step, as the key reads (the step runs where a master is placed). */
inline bool pf_OracleDualStepKey()
{
    static const bool on = (pf_Config::instance().get("pf.oracle.dual_step") == "on");
    return on;
}

/** THE DUAL STEP: the key, where a master is placed. */
inline bool pf_OracleDualStep() { return pf_OracleDualStepKey() && pf_OraclePlaced(); }

/** pf.oracle.confirm: 2 recursive, 1 one_level, 0 off; 0 where no master is placed. */
inline int pf_OracleConfirmLevel()
{
    static const int level = []() -> int
    {
        const std::string v = pf_Config::instance().get("pf.oracle.confirm");
        if (!pf_OraclePlaced()) return 0;
        return v == "recursive" ? 2 : (v == "one_level" ? 1 : 0);
    }();
    return level;
}

/** pf.oracle.confirm_wait_ms. */
inline long pf_OracleConfirmWaitMs()
{
    static const long ms = pf_Config::instance().getLong("pf.oracle.confirm_wait_ms");
    return ms;
}

/** pf.oracle.confirm_route: auto | hull | recursive. */
inline const std::string& pf_OracleConfirmRouteName()
{
    static const std::string name = pf_Config::instance().get("pf.oracle.confirm_route");
    return name;
}

/** pf.oracle.subtree_model, as the key reads. */
inline bool pf_OracleSubtreeGatherKey()
{
    static const bool gather = (pf_Config::instance().get("pf.oracle.subtree_model") == "gather");
    return gather;
}

/**
 * THE GATHERED MODELS: the key, where something reads them -- a placed master
 * (the fused model) or the window's gathered bound (pf.contract.window_bound_source
 * gathered or both: pf_Contract.h).
 */
inline bool pf_OracleSubtreeGather()
{
    static const bool gather = []() -> bool
    {
        if (!pf_OracleSubtreeGatherKey()) return false;
        const std::string source = pf_Config::instance().get("pf.contract.window_bound_source");
        return pf_OraclePlaced() || source == "gathered" || source == "both";
    }();
    return gather;
}

/** pf.oracle.dump_dir: empty = no dump. */
inline const std::string& pf_OracleDumpDir()
{
    static const std::string dir = pf_Config::instance().get("pf.oracle.dump_dir");
    return dir;
}

/** pf.oracle.mid_full_point: a mid replies with every column of its recomposed point. */
inline bool pf_OracleMidFullPoint()
{
    static const bool on = (pf_Config::instance().get("pf.oracle.mid_full_point") == "on");
    return on;
}

//---------------------------------------------------------------------------
// THE NODE'S ARM
//---------------------------------------------------------------------------

/**
 * Whether this process's master holds an integer column in its subtree: -1 not
 * yet read, 0 an LP node, 1 an integer node. A master service hosts ONE node;
 * the solver manager notes the arm where the node's own model is assembled and
 * before each of its campaigns (pf_RmpService_Solver_Manager.cpp).
 */
inline std::atomic<int>& pf_OracleNodeArmCell()
{
    static std::atomic<int> arm(-1);
    return arm;
}

/** True at an integer node (a node whose arm is not yet read runs the LP arm). */
inline bool pf_OracleIntegerArm() { return pf_OracleNodeArmCell().load() == 1; }

namespace pf_OracleDetail
{
/** auto | on | off against the arm: `on` and `off` are themselves; `auto` is \p atIntegerNode at an integer node, else its negation. */
inline bool byArm(const char* key, bool atIntegerNode)
{
    const std::string& v = text(key);
    if (v == "on") return true;
    if (v == "off") return false;
    return pf_OracleIntegerArm() ? atIntegerNode : !atIntegerNode;
}
}  // namespace pf_OracleDetail

/** pf.oracle.mid_warm: a mid's new campaign is seeded from its pool (auto: at an integer node). */
inline bool pf_OracleMidWarm() { return pf_OracleDetail::byArm("pf.oracle.mid_warm", true); }

/** pf.oracle.mid_warm_topk: 0 = every pooled point. */
inline long pf_OracleMidWarmTopK()
{
    static const long k = pf_Config::instance().getLong("pf.oracle.mid_warm_topk");
    return k;
}

/** pf.oracle.mid_compress: what a mid files as DIP's CompressColumns: 0, 1, or -1 for DIP's own (auto at an LP node). */
inline int pf_OracleMidCompress()
{
    const std::string& v = pf_OracleDetail::text("pf.oracle.mid_compress");
    if (v == "on") return 1;
    if (v == "off") return 0;
    return pf_OracleIntegerArm() ? 0 : -1;
}

/** pf.oracle.mid_budget: true where a mid campaign runs under the adaptive call budget and a third of its parent's wait; false where its window alone bounds it. */
inline bool pf_OracleMidBudgetAdaptive()
{
    const std::string& v = pf_OracleDetail::text("pf.oracle.mid_budget");
    if (v == "adaptive") return true;
    if (v == "window") return false;
    return pf_OracleIntegerArm();
}

/** The arm's settings as one record's text. */
inline std::string pf_OracleArmText()
{
    const int arm = pf_OracleNodeArmCell().load();
    return std::string("arm=") + (arm == 1 ? "integer" : (arm == 0 ? "lp" : "unread"))
        + " warm=" + (pf_OracleMidWarm() ? "1" : "0") + " warm_topk=" + std::to_string(pf_OracleMidWarmTopK())
        + " compress=" + (pf_OracleMidCompress() < 0 ? std::string("dip") : std::to_string(pf_OracleMidCompress()))
        + " budget=" + (pf_OracleMidBudgetAdaptive() ? "adaptive" : "window");
}

//---------------------------------------------------------------------------
// THE RULES (no switch, no key)
//---------------------------------------------------------------------------

/** A mid keeps the pool of its children's points; the oracle's seeds are entered in its ledger. */
inline bool pf_OracleMidPool() { return true; }
/** A mid files `proven` only when its own records prove it, and carries its true bound beside every token. */
inline bool pf_OracleHonestMid() { return true; }
/** Every parent re-asks what is not proven, feeds a valid bound and records every unguarded decision. */
inline bool pf_OracleInexactGuard() { return true; }
/** How often a parent re-asks inside one pricing call. */
inline int pf_OracleReaskLimit() { return 3; }
/** DIP's built-in fallback never prices a remote block (1: the rule and its invariant). */
inline int pf_OracleRemoteNoFallbackMode() { return 1; }
/** A master whose window runs out ends its campaign at the next round boundary with its valid bound. */
inline bool pf_OracleWindowExit() { return true; }
/** The published bestBound is the search's true bound. */
inline bool pf_OracleTrueBound() { return true; }
/** A round is exact only when every reply is `proven`. */
inline bool pf_OracleExactRound() { return true; }
/** The root's candidate value recomputed from its column selection beyond noise (mode 2). */
inline int pf_OracleExactIncumbentMode() { return 2; }
/** A zero optimum is an optimum. */
inline bool pf_OracleZeroOptimum() { return true; }
/** Every outgoing point is checked against its sender's own rows. */
inline bool pf_OracleVerifyPoint() { return true; }
/** A node with nothing to branch on whose last exact round priced inside the admission threshold may stop. */
inline bool pf_OracleStopResolvable() { return true; }
/** Identical inexact answers to one request, this many running, end the campaign (protocol.reask_loop). */
inline long pf_OracleReaskLoopStop() { return 20L; }
/** The fused LP is re-solved under a changed objective by the primal simplex. */
inline bool pf_OracleResolvePrimal() { return true; }
/** The exact prices at the fused duals go to every child at once. */
inline bool pf_OracleUstarTogether() { return true; }
/** DIP's branching is enforced in the master (a remote block cannot take a branching row). */
inline bool pf_OracleBranchInMaster() { return true; }
/** An `error` carries the root's running valid bound and its best checked incumbent. */
inline bool pf_OracleErrorBound() { return true; }
/** A node with nothing to branch on that is fully priced out is fathomed, with its record. */
inline bool pf_OracleEvalFathomRecord() { return true; }

/** `oracle.<rule>=...`: the rules and the keys of section O, one record a process. */
inline std::string pf_OracleRecordO()
{
    const pf_Config& c = pf_Config::instance();
    return std::string("oracle.mid_pool=1 oracle.honest_mid=1 oracle.inexact_guard=1 oracle.reask_limit=3 oracle.remote_no_fallback=1")
        + " oracle.window_exit=1 oracle.true_bound=1 oracle.exact_gap=both oracle.exact_round=1 oracle.exact_incumbent=2"
        + " oracle.zero_optimum=1 oracle.verify_point=1 oracle.stop_resolvable=1 oracle.reask_loop_stop=20"
        + " oracle.resolve=primal oracle.ustar_together=1 oracle.branch_in_master=1 oracle.error_bound=1 oracle.eval_fathom_record=1"
        + " " + c.recordOf("pf.oracle.placement") + " " + c.recordOf("pf.oracle.dual_step") + " " + c.recordOf("pf.oracle.confirm")
        + " " + c.recordOf("pf.oracle.confirm_wait_ms") + " " + c.recordOf("pf.oracle.confirm_route")
        + " " + c.recordOf("pf.oracle.subtree_model") + " " + c.recordOf("pf.oracle.dump_dir") + " " + c.recordOf("pf.oracle.mid_full_point")
        + " " + c.recordOf("pf.oracle.mid_warm") + " " + c.recordOf("pf.oracle.mid_warm_topk")
        + " " + c.recordOf("pf.oracle.mid_compress") + " " + c.recordOf("pf.oracle.mid_budget");
}

//---------------------------------------------------------------------------
// I. THE INTEGER ORACLE (keys)
//
//   pf.oracle.integer        mip_nodes | mip                         mip_nodes
//       the fused MIP -- the fused model with its integer marks, solved
//       under the caps, its point polished, every plan confirmed EXACTLY by
//       its child -- at a placed node whose subtree holds an integer column
//       (mip_nodes), or at every placed node (mip: on an LP tree this gives
//       up the one round of true pricing that checks the shipped models).
//       It stands on the dual step at a placed node.
//   pf.oracle.mip_s          the fused MIP's time cap at a node, seconds   10
//   pf.oracle.mip_gap        the relative gap at which it may stop          0
//   pf.oracle.mip_s_mid      the cap at a mid (0 = mip_s)                   0
//   pf.oracle.mip_no_point   warm | plan                             warm
//       what a node does when its capped fused MIP leaves no point: its
//       campaign starts as one without the integer oracle does, or from the
//       seeded plans at the fused duals.
//   pf.oracle.root_exact     on | node0 | off                        on
//       the root of a tree that holds an oracle prices every node to its end
//       (DIP's MasterGapLimit 1e-12, tail-off disabled): the bound is firm,
//       and the incumbent is the one or two points the search accepts as
//       node 0 ends and after it. node0: while node 0 is processed only.
//   pf.oracle.root_compress  on | off                                off
//       DIP's column compression at the root of a tree that holds an oracle
//       (off: filed 0, as the integer arm files it at mids; on: DIP's own).
//   pf.oracle.root_margin_s  the root's budget is the campaign's window W
//       less this; 0 = the mids' own margin, 2 x max(W/10, 5)          0
//   pf.oracle.root_budget_guard_s   the least slack the root's stop rule
//       leaves before its budget, seconds                            60
//   pf.oracle.root_round_budget   the root's search ends honestly after
//       this many pricing rounds (0 = none)                           0
//
// THE CAMPAIGN'S LIMIT IS THE DOCUMENT'S. W is the application's results
// window (execution.results.waitSeconds, or the application's --wait), which
// every master's module carries. A mid's window closes at W less two margins
// of max(W/10, 5) (pf_ReplyDeadline.h); the root's budget is derived from W
// here, so that no deployment can set a cap without its budget.
//---------------------------------------------------------------------------

/** pf.oracle.integer, as the key reads: mip_nodes | mip. */
inline const std::string& pf_OracleIntegerKey()
{
    static const std::string name = pf_Config::instance().get("pf.oracle.integer");
    return name;
}

/** THE FUSED MIP's family is on: the key (both of its values are the family), where the dual step it stands on is placed. */
inline bool pf_OracleIntegerMip() { return pf_OracleDualStep(); }

/** The fused MIP only at a node whose subtree holds an integer column. */
inline bool pf_OracleIntegerMipNodes() { return pf_OracleIntegerMip() && pf_OracleIntegerKey() == "mip_nodes"; }

/** The mode in force, for a record: the key's word, or empty where it has nothing to stand on. */
inline const char* pf_OracleIntegerName() { return pf_OracleIntegerMip() ? pf_OracleIntegerKey().c_str() : ""; }

/** pf.oracle.mip_s: the fused MIP's time cap, seconds. */
inline double pf_OracleMipSeconds()
{
    static const double s = pf_Config::instance().getDouble("pf.oracle.mip_s");
    return s;
}

/** pf.oracle.mip_gap: the relative gap at which the fused MIP may stop. */
inline double pf_OracleMipGap()
{
    static const double g = pf_Config::instance().getDouble("pf.oracle.mip_gap");
    return g;
}

/** pf.oracle.mip_s_mid: named (above 0), and the cap at a mid (the root's where it is not named). */
inline bool pf_OracleMipSecondsMidSet()
{
    static const bool set = (pf_Config::instance().getDouble("pf.oracle.mip_s_mid") > 0.0);
    return set;
}
inline double pf_OracleMipSecondsMid()
{
    static const double s = pf_OracleMipSecondsMidSet() ? pf_Config::instance().getDouble("pf.oracle.mip_s_mid") : pf_OracleMipSeconds();
    return s;
}

/** pf.oracle.mip_no_point: warm | plan. */
inline const std::string& pf_OracleMipNoPointName()
{
    static const std::string name = pf_Config::instance().get("pf.oracle.mip_no_point");
    return name;
}
inline bool pf_OracleMipNoPointWarm() { return pf_OracleMipNoPointName() == "warm"; }

/** pf.oracle.root_exact: on | node0 | off. */
inline const std::string& pf_OracleRootExactName()
{
    static const std::string name = pf_Config::instance().get("pf.oracle.root_exact");
    return name;
}
inline bool pf_OracleRootExact() { return pf_OracleRootExactName() != "off"; }
inline bool pf_OracleRootExactNode0() { return pf_OracleRootExactName() == "node0"; }

/** pf.oracle.root_compress: true = DIP's own column compression at the root; false = filed off. */
inline bool pf_OracleRootCompress()
{
    static const bool on = (pf_Config::instance().get("pf.oracle.root_compress") == "on");
    return on;
}

/** pf.oracle.root_margin_s (0 = the mids' own margin) and pf.oracle.root_budget_guard_s. */
inline double pf_OracleRootMarginSeconds()
{
    static const double s = pf_Config::instance().getDouble("pf.oracle.root_margin_s");
    return s;
}
inline double pf_OracleRootBudgetGuardSeconds()
{
    static const double s = pf_Config::instance().getDouble("pf.oracle.root_budget_guard_s");
    return s;
}

/** The margin the root's budget keeps under a window of \p windowSeconds: the key, or the mids' own (2 x max(W/10, 5)). */
inline double pf_OracleRootMarginFor(long windowSeconds)
{
    const double named = pf_OracleRootMarginSeconds();
    if (named > 0.0) return named;
    const long tenth = windowSeconds / 10L;
    return static_cast<double>(2L * (tenth > 5L ? tenth : 5L));
}

/**
 * THE ROOT'S BUDGET under a window of \p windowSeconds: W less the margin; 0
 * (no budget: the window alone ends the campaign) where no window is known
 * (an application that does not wait) or where the margin leaves nothing.
 */
inline double pf_OracleRootBudgetFor(long windowSeconds)
{
    if (windowSeconds <= 0L) return 0.0;
    const double budget = static_cast<double>(windowSeconds) - pf_OracleRootMarginFor(windowSeconds);
    return budget > 0.0 ? budget : 0.0;
}

/** pf.oracle.root_round_budget: 0 = none. */
inline long pf_OracleRootRoundBudget()
{
    static const long rounds = pf_Config::instance().getLong("pf.oracle.root_round_budget");
    return rounds;
}

/** `oracle.<rule>=...`: the keys of section I, one record a process. */
inline std::string pf_OracleRecordI()
{
    const pf_Config& c = pf_Config::instance();
    return std::string("oracle.integer_in_force=") + (pf_OracleIntegerMip() ? pf_OracleIntegerKey() : std::string("none"))
        + " oracle.polish=1 oracle.confirm_exact=1 oracle.root_budget=window_less_margin"
        + " " + c.recordOf("pf.oracle.integer") + " " + c.recordOf("pf.oracle.mip_s") + " " + c.recordOf("pf.oracle.mip_gap")
        + " " + c.recordOf("pf.oracle.mip_s_mid") + " " + c.recordOf("pf.oracle.mip_no_point") + " " + c.recordOf("pf.oracle.root_exact")
        + " " + c.recordOf("pf.oracle.root_compress") + " " + c.recordOf("pf.oracle.root_margin_s")
        + " " + c.recordOf("pf.oracle.root_budget_guard_s") + " " + c.recordOf("pf.oracle.root_round_budget");
}

//---------------------------------------------------------------------------
// E. THE ENGINES AND THE GPU LANE (keys) -- THE GPU IS OFF BY DEFAULT
//
//   pf.oracle.engine         auto | clp | highs                      auto
//       the engine of a placed node's fused LP: the planner's first rule
//       (below), or that exact engine at every placed node and no GPU.
//   pf.oracle.engine_exact   auto | clp | highs                      auto
//       the exact engine `auto` takes and the way back solves with; auto =
//       by rows: clp below pf.oracle.engine_exact_min_rows, highs at or
//       above it.
//   pf.oracle.engine_exact_min_rows                                  50000
//   pf.oracle.engine_gpu     none | cuopt_pdlp | cuopt_barrier       none
//       the GPU engine `auto` may take AT THE ROOT ALONE, where the root's
//       fused LP has at least pf.oracle.engine_gpu_min_rows rows. A host
//       without the library or without a GPU runs: the way back answers.
//   pf.oracle.engine_gpu_min_rows                                    250000
//   pf.oracle.engine_gpu_mip none | cuopt | cuopt_heuristics         none
//       the engine of the ROOT's fused MIP (pf_OracleMipEngine.h): cuOpt's
//       mixed-integer solve (`cuopt_heuristics`: its primal heuristics
//       alone) under the fused MIP's cap and gap. Its point is checked and
//       polished as CBC's is and becomes the root's incumbent with no proof
//       and no bound: the root prices on, and its word is the pricing's. A
//       refused point, a failed solve or none: CBC answers the same model.
//       A mid never takes it; a host without the library or without a GPU
//       runs, CBC answering.
//   pf.oracle.engine_tol     cuOpt's six optimality tolerances       1e-9
//   pf.oracle.engine_pcr     on | off                                on
//       PDLP stops on each constraint's own residual (the form of
//       PlasticFog's row check).
//   pf.oracle.engine_s       an engine solve's time limit, seconds; 0 = the
//       rule: the exact engine's scales with the LP's rows
//       (pf_EngineSecondsDefaultFor()), a GPU engine's is 300 s      0
//   pf.oracle.point_contract the application contract's tolerance; 0 =
//       strict: an inexact engine's point is never seeded            0
//   pf.oracle.gpu_lock       <file>: one per host; every GPU solve holds an
//       exclusive lock on it                                 /tmp/pf_gpu.lock
//   pf.oracle.dual_zero      up to this, relative to max(1, max|c|), a free
//       master-only column's reduced cost is the exact engine's own
//       roundoff and is REPAIRED (a dual moved; the bound stays valid) 1e-7
//   pf.oracle.root_warm      on | exact | off                        on
//       what the root keeps from one revision to the next (pf_RootStart.h):
//       a revision that changed its fused LP's data alone starts the exact
//       engine from its last basis and, under `on`, the GPU engine from its
//       last answer's point; `off`: every solve starts cold.
//
// THE PLANNER'S FIRST RULE (`auto`), at a placed node of `rows` rows:
//   1. the node is the ROOT, a GPU engine is named and rows is at least
//      engine_gpu_min_rows: that engine -- and THE WAY BACK behind it;
//   2. else rows is at least engine_exact_min_rows: highs;
//   3. else: clp.
// A mid never takes the GPU: one CUDA context a master does not fit a host.
//
// THE RULES WITH NO KEY:
//   the way back: an inexact engine that failed, or whose point PlasticFog's
//     own check refuses, is solved again by the exact engine, always
//                                                   PF_ENGINE_FALLBACK event=fired|not_fired
//   where the contract is set: the close reads the larger of the strict
//     test's absolute tolerance and the contract's scale; the proof says
//     proven_under_contract and contract=app<tol>, never the strict word
//   where a GPU engine is named: DIP's TolZero is filed at 1e-12 (a master
//     column keeps every coefficient of an inexact engine's point)
//   every GPU solve holds the host's lock and writes the library's own log
//     to a file                                     gpu_lock_held= engine_log=
//
// THE TEST HOOK: PF_TEST_ENGINE_TRACE=1 (the dry run of an engine's point
// through the stages a seed goes through; records only).
//---------------------------------------------------------------------------

/** pf.oracle.engine: auto | clp | highs. */
inline const std::string& pf_OracleEngineName()
{
    static const std::string name = pf_Config::instance().get("pf.oracle.engine");
    return name;
}

/** pf.oracle.engine_exact (auto | clp | highs) and pf.oracle.engine_exact_min_rows. */
inline const std::string& pf_OracleEngineExactName()
{
    static const std::string name = pf_Config::instance().get("pf.oracle.engine_exact");
    return name;
}
inline long pf_OracleEngineExactMinRows()
{
    static const long rows = pf_Config::instance().getLong("pf.oracle.engine_exact_min_rows");
    return rows;
}

/** THE EXACT ENGINE for a fused LP of \p rows rows: true = highs, false = clp. */
inline bool pf_OracleExactEngineIsHighs(long rows)
{
    const std::string& exact = pf_OracleEngineExactName();
    if (exact == "highs") return true;
    if (exact == "clp") return false;
    return rows >= pf_OracleEngineExactMinRows();
}

/** pf.oracle.engine_gpu (none | cuopt_pdlp | cuopt_barrier) and pf.oracle.engine_gpu_min_rows. */
inline const std::string& pf_OracleEngineGpuName()
{
    static const std::string name = pf_Config::instance().get("pf.oracle.engine_gpu");
    return name;
}
inline bool pf_OracleEngineGpuNamed() { return pf_OracleEngineGpuName() != "none"; }
inline long pf_OracleEngineGpuMinRows()
{
    static const long rows = pf_Config::instance().getLong("pf.oracle.engine_gpu_min_rows");
    return rows;
}

/** pf.oracle.engine_gpu_mip (none | cuopt | cuopt_heuristics): the engine of the root's fused MIP (pf_OracleMipEngine.h). */
inline const std::string& pf_OracleEngineGpuMipName()
{
    static const std::string name = pf_Config::instance().get("pf.oracle.engine_gpu_mip");
    return name;
}
inline bool pf_OracleEngineGpuMipNamed() { return pf_OracleEngineGpuMipName() != "none"; }

/** What the planner's first rule decides for one fused LP. */
struct pf_OracleEnginePick
{
    const char* engine = "clp";       // clp | highs | cuopt_pdlp | cuopt_barrier
    const char* chosenBy = "fixed";   // `fixed` | `auto_gpu_root` | `auto_exact_highs` | `auto_exact_clp`
    long threshold = 0L;              // the row threshold the decision is made against (0: none)
};

/** THE PLANNER'S FIRST RULE: the engine of a placed node's fused LP of \p rows rows; \p isRoot: the node is the tree's root. */
inline pf_OracleEnginePick pf_OracleEngineChoose(long rows, bool isRoot)
{
    pf_OracleEnginePick pick;
    const std::string& engine = pf_OracleEngineName();
    if (engine == "clp") return pick;
    if (engine == "highs") { pick.engine = "highs"; return pick; }
    if (isRoot && pf_OracleEngineGpuNamed() && rows >= pf_OracleEngineGpuMinRows())
    {
        pick.engine = (pf_OracleEngineGpuName() == "cuopt_pdlp") ? "cuopt_pdlp" : "cuopt_barrier";
        pick.chosenBy = "auto_gpu_root";
        pick.threshold = pf_OracleEngineGpuMinRows();
        return pick;
    }
    pick.threshold = (pf_OracleEngineExactName() == "auto") ? pf_OracleEngineExactMinRows() : 0L;
    if (pf_OracleExactEngineIsHighs(rows)) { pick.engine = "highs"; pick.chosenBy = "auto_exact_highs"; }
    else { pick.engine = "clp"; pick.chosenBy = "auto_exact_clp"; }
    return pick;
}

/** pf.oracle.engine_tol: cuOpt's six optimality tolerances. */
inline double pf_OracleEngineTol()
{
    static const double tol = pf_Config::instance().getDouble("pf.oracle.engine_tol");
    return tol;
}

/** pf.oracle.engine_pcr: PDLP stops on each constraint's own residual. */
inline bool pf_OracleEnginePerConstraint()
{
    static const bool on = (pf_Config::instance().get("pf.oracle.engine_pcr") == "on");
    return on;
}

/** pf.oracle.engine_s: a named limit for every engine solve, seconds; 0 = the rule. */
inline double pf_OracleEngineSecondsNamed()
{
    static const double s = pf_Config::instance().getDouble("pf.oracle.engine_s");
    return s > 0.0 ? s : 0.0;
}

/** pf.oracle.point_contract: THE APPLICATION CONTRACT's tolerance; 0 = strict. And as the key spelled it (the records). */
inline double pf_OraclePointContract()
{
    static const double tol = pf_Config::instance().getDouble("pf.oracle.point_contract");
    return tol > 0.0 ? tol : 0.0;
}
inline const std::string& pf_OraclePointContractText()
{
    static const std::string text = (pf_OraclePointContract() > 0.0) ? pf_Config::instance().get("pf.oracle.point_contract") : std::string("<unset>");
    return text;
}

/** AN INEXACT ENGINE'S POINT AGAINST THE STRICT CHECK, where no contract is named: the counts of rows and of bounds
 *  beyond 1e-9 x max(1, |side|), and the worst bound violation in the column's own units. True = refused. */
inline bool pf_OraclePointBeyondStrict(long rowsBeyond, long boundsBeyond, double worstBound)
{
    (void)worstBound;   // the worst violation in the column's own units is the record's; the check counts on each bound's scale
    return rowsBeyond > 0L || boundsBeyond > 0L;
}

/** pf.oracle.gpu_lock: the host's GPU lock. */
inline const std::string& pf_OracleGpuLockPath()
{
    static const std::string path = pf_Config::instance().get("pf.oracle.gpu_lock");
    return path;
}

/** pf.oracle.dual_zero: the band's upper edge, relative to max(1, max|c|). */
inline double pf_OracleDualZero()
{
    static const double zero = pf_Config::instance().getDouble("pf.oracle.dual_zero");
    return zero;
}

/** pf.oracle.root_warm: on | exact | off (pf_RootStart.h). */
inline const std::string& pf_OracleRootWarmName()
{
    static const std::string name = pf_Config::instance().get("pf.oracle.root_warm");
    return name;
}
/** The root keeps its fused LP and its exact engine across revisions. */
inline bool pf_OracleRootWarm() { return pf_OracleRootWarmName() != "off"; }
/** The root's GPU engine is given its last answer's point. */
inline bool pf_OracleRootWarmGpu() { return pf_OracleRootWarmName() == "on"; }

/** RULE: where a GPU engine is named, DIP's TolZero is filed at 1e-12 for every master of the process. */
inline bool pf_OracleTolZeroFiled() { return pf_OracleEngineGpuNamed(); }
/** RULE: the way back from a refused or failed inexact solve is always there. */
inline bool pf_OracleFallback() { return true; }
/** RULE: where the contract is set, the close reads its scale and the proof says so. */
inline bool pf_OraclePointCloseApp() { return true; }
inline bool pf_OracleContractProofWord() { return true; }

/**
 * WHERE A cuOpt SOLVE'S LIBRARY LOG GOES: pf.oracle.dump_dir where one is
 * named, else the directory this process STARTED in (read at the first call:
 * a service calls it before anything changes its directory).
 */
inline const std::string& pf_OracleEngineLogDir()
{
    static const std::string dir = []() -> std::string
    {
        if (!pf_OracleDumpDir().empty()) return pf_OracleDumpDir();
        char buffer[4096];
        return (::getcwd(buffer, sizeof(buffer)) != nullptr) ? std::string(buffer) : std::string(".");
    }();
    return dir;
}

/** THE TEST HOOK PF_TEST_ENGINE_TRACE=1. */
inline bool pf_TestEngineTrace()
{
    static const bool on = []() -> bool
    {
        const char* const raw = std::getenv("PF_TEST_ENGINE_TRACE");
        return raw != nullptr && std::string(raw) == "1";
    }();
    return on;
}

/** `oracle.<rule>=...`: the rules and the keys of section E, one record a process. */
inline std::string pf_OracleRecordE()
{
    const pf_Config& c = pf_Config::instance();
    return std::string("oracle.fallback=1 oracle.gpu_root_only=1 oracle.tolzero_filed=") + (pf_OracleTolZeroFiled() ? "1e-12" : "-")
        + " oracle.engine_log_dir=" + pf_OracleEngineLogDir()
        + " " + c.recordOf("pf.oracle.engine") + " " + c.recordOf("pf.oracle.engine_exact") + " " + c.recordOf("pf.oracle.engine_exact_min_rows")
        + " " + c.recordOf("pf.oracle.engine_gpu") + " " + c.recordOf("pf.oracle.engine_gpu_min_rows")
        + " " + c.recordOf("pf.oracle.engine_gpu_mip") + " " + c.recordOf("pf.oracle.engine_tol")
        + " " + c.recordOf("pf.oracle.engine_pcr") + " " + c.recordOf("pf.oracle.engine_s") + " " + c.recordOf("pf.oracle.point_contract")
        + " " + c.recordOf("pf.oracle.gpu_lock") + " " + c.recordOf("pf.oracle.dual_zero") + " " + c.recordOf("pf.oracle.root_warm");
}
