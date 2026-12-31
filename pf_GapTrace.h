//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_GapTrace.h -- DIP's TWO HARD-CODED
// OPTIMALITY TOLERANCES, MADE VISIBLE AND THEN MADE EXACT.
//
// TEST HOOKS AND KEYS. Every hook is default off and
// is read ONCE per process into a function-local static, so with nothing set
// the build takes exactly the branch it takes today.
//
// WHY THEY EXIST. DIP ends a branch-and-bound search as soon as the remaining
// gap is within 0.01% RELATIVE, and when it does it REPLACES the reported
// lower bound with the incumbent's value. Both numbers are hard-coded
// function locals in the vendored source, and DIP's own comments ask for them
// to become parameters:
//
//   * `AlpsDecompTreeNode.cpp:127` -- `double relTolerance = 0.0001;
//     //0.01% means optimal (make param)`. Used at `:258` for every NON-root
//     node, BEFORE the node is processed: globalLB = the best OPEN node's
//     quality, globalUB = the incumbent, and if
//     `UtilCalculateGap(globalLB, globalUB) <= 1e-4` the node is fathomed
//     unprocessed.
//   * `AlpsDecompModel.cpp:104-105` -- `double optimalAbsGap_ = 1.0e-6;` and
//     `double optimalRelGap_ = 0.01;//0.01%`, both marked `//TODO: make
//     option`, inside `fathomAllNodes()` (the ALPS hook called after EVERY
//     node, `AlpsSubTree.cpp:1400`). When either holds it sets
//     `m_bestLB = feasBound` (`:109`) -- THE INCUMBENT -- and returns true, and
//     ALPS then discards every remaining node (`AlpsSubTree::fathomAllNodes`,
//     `AlpsSubTree.cpp:1406`). The true bound, `relBound` = the best open
//     node's quality, is thrown away, and because the node pool is then empty
//     the search ends through `AlpsSubTree.cpp:519-523`, which sets
//     `AlpsExitStatusOptimal` whenever a solution exists -- so
//     `AlpsDecompModel::solve()`'s recompute (`:163-173`) does NOT run and the
//     overwritten value stands. PlasticFog publishes it:
//     `pf_RmpService_Solver_Manager.cpp:1456` reads `getGlobalLB()` into
//     `decompMainParam.bestLB`, and `:9771` copies that into
//     `envelope.bestBound`.
//
// The same search runs at every MID's inner campaign (the same `DecompAuto()`,
// with `m_IsMid` true, and `pf_MidPricing::computeMidColumn()`'s DDS-free
// core), and a mid reports its INCUMBENT's value as its answer
// (`pf_MidPricing.cpp:553`, `best->getQuality()`) and marks the reply
// truncated only on `AlpsExitStatusNodeLimit` (`:567`). So a mid that stops
// at the 0.01% rule exits Optimal and its reply is filed `proven`, and the
// parent's `zDW_LB = getMasterObjValue() + mostNegRC`
// (`DecompAlgo.cpp:3756`) rests on an unproven number.
//
//   PF_TEST_GAP_TRACE=1   NO CHANGE OF BEHAVIOUR. PlasticFog constructs its own
//                        `pf_AlpsDecompModel` / `pf_AlpsDecompTreeNode` at both
//                        campaign sites and records one line per fathomed or
//                        terminal node and one per campaign, including the best
//                        OPEN node's bound before DIP's rule discards it. The
//                        tolerances stay DIP's own.
//   PF_TRUE_BOUND (a rule)  Publishes the recorded true bound as `bestBound`
//                        instead of `getGlobalLB()`. Implies the subclasses.
//   the exact gap rule
//                        In that scope the node-level gap rule and
//                        `fathom_all` use an ABSOLUTE tolerance ONLY, with no
//                        relative one: 1e-6 at the root (DIP's own
//                        `primalTolerance`, `AlpsDecompTreeNode.cpp:134`) and
//                        1e-5 at a mid -- one tenth of the parent's improving
//                        threshold, which is DIP's `RedCostEpsilon` = 1e-4
//                        (`DecompParam.h:691`; admission is
//                        `varRedCost < -RedCostEpsilon`,
//                        `DecompAlgo.cpp:5101`). A mid's objective IS the
//                        injected reduced-cost vector, so its units are the
//                        parent's reduced-cost units and no conversion
//                        applies.
//   pf.oracle.root_exact (the root's; no setting for a mid)
//                        In that scope `MasterGapLimit` = 1e-12 and tailoff is
//                        DISABLED, so a node stops pricing only on
//                        convergence, on bound or on infeasibility. Tailoff is
//                        disabled by filing `TailoffLength` = 2000000000:
//                        `DecompAlgo::isTailoffLB` returns false at its first
//                        guard whenever `objHistoryBound.size() <= changeLen`
//                        (`DecompAlgo.cpp:6841-6844`), and its own
//                        `assert(changeLen >= 2)` still holds.
//   PF_TEST_ALPS_MSG_LEVEL=<n>
//                        Raises ALPS's own `msgLevel` (section `ALPS`,
//                        `AlpsDecompParam.h:93`) at the ROOT campaign only, so
//                        DIP's own "Fathom Node ... since globalLB=" lines can
//                        be set against this pass's records.
//   a node's relative stop gap (1e-4) / ALPS's relative fathoming gap (0.01 per cent) / the inexact guard's absolute tolerance (1e-6)
//                        The three constants above, as settings. Each defaults
//                        to DIP's own value, so the subclasses with no
//                        override are DIP.
//   PF_TEST_EMPTY_REPLY_ORIGIN=1 Part B: a PROVEN reply with EMPTY support IS the
//                        origin column of that block. See pf_EmptyReplyOrigin.h.

#ifndef PF_GAP_TRACE_H
#define PF_GAP_TRACE_H

#include "pf_Oracle.h"   // the keys and the rules this header's readers stand on
#include <cstdlib>
#include <string>

#include "pf_HonestMids.h"   // honest mids and the guard over inexact rounds: the re-ask limit, the root's round budget, the bound rider
#include "pf_ContractSettings.h" // the correctness contract's settings readers (the mid budget, warm top-k, compression) and its adaptive budget

/** The scope a tolerance switch names. */
enum class pf_GapScope
{
    None,
    Root,
    Mid,
    Both
};

namespace pf_GapTraceDetail
{
    inline pf_GapScope readScope(const char* const name)
    {
        const char* const raw = std::getenv(name);
        if (raw == nullptr) return pf_GapScope::None;
        const std::string text(raw);
        if (text == "root") return pf_GapScope::Root;
        if (text == "mid")  return pf_GapScope::Mid;
        if (text == "both") return pf_GapScope::Both;
        return pf_GapScope::None;
    }

    inline bool readFlag(const char* const name)
    {
        const char* const raw = std::getenv(name);
        return (raw != nullptr) && (std::string(raw) == "1");
    }

    inline double readDouble(const char* const name, const double fallback)
    {
        const char* const raw = std::getenv(name);
        if (raw == nullptr || *raw == '\0') return fallback;
        const double value = std::atof(raw);
        return (value > 0.0) ? value : fallback;
    }

    inline int readInt(const char* const name, const int fallback)
    {
        const char* const raw = std::getenv(name);
        if (raw == nullptr || *raw == '\0') return fallback;
        return std::atoi(raw);
    }
}

/** THE GATE: the per-node and per-campaign records, with no change of behaviour. */
inline bool pf_GapTraceEnabled()
{
    static const bool enabled = pf_GapTraceDetail::readFlag("PF_TEST_GAP_TRACE");
    return enabled;
}

/** THE TRUE BOUND PUBLISHED: a rule (pf_Oracle.h). */
inline bool pf_TrueBoundEnabled() { return pf_OracleTrueBound(); }

/** THE EXACT GAP RULES: at the root and at mids, by rule (pf_Oracle.h). */
inline pf_GapScope pf_ExactGapScope() { return pf_GapScope::Both; }

/** The exact-node scope: none. pf.oracle.root_exact (pf_Oracle.h) files the same two knobs at the root. */
inline pf_GapScope pf_ExactNodeScope() { return pf_GapScope::None; }

/** True iff \p scope covers a campaign whose role is the root (\p isMid false) or a mid. */
inline bool pf_GapScopeCovers(const pf_GapScope scope, const bool isMid)
{
    switch (scope)
    {
    case pf_GapScope::Both: return true;
    case pf_GapScope::Root: return !isMid;
    case pf_GapScope::Mid:  return isMid;
    case pf_GapScope::None:
    default:                   return false;
    }
}

/** ALPS's own msgLevel at the ROOT campaign only; 0 leaves DIP's default (2). */
inline int pf_AlpsMsgLevelRoot()
{
    static const int level = pf_GapTraceDetail::readInt("PF_TEST_ALPS_MSG_LEVEL", 0);
    return level;
}

/** DIP's node-level relative tolerance, as a setting. Default: DIP's 1e-4. */
inline double pf_NodeRelTolerance()
{
    static const double value = 1.0e-4;
    return value;
}

/** DIP's `optimalRelGap_`, in PERCENT, as a setting. Default: DIP's 0.01. */
inline double pf_FathomRelPercent()
{
    static const double value = 0.01;
    return value;
}

/** DIP's `optimalAbsGap_`, as a setting. Default: DIP's 1e-6. */
inline double pf_FathomAbsTolerance()
{
    static const double value = 1.0e-6;
    return value;
}

/**
* THE EXACT ARM'S ABSOLUTE TOLERANCE, by role.
*
* At the ROOT: 1e-6, DIP's own `primalTolerance` from the same function
* (`AlpsDecompTreeNode.cpp:134`) and the same number as its own
* `optimalAbsGap_`.
*
* At a MID: 1e-5, one tenth of the parent's improving threshold. The parent
* admits a column iff its reduced cost is below `-RedCostEpsilon` = -1e-4
* (`DecompParam.h:691`, `DecompAlgo.cpp:5101`), and a mid's objective is the
* injected reduced-cost vector itself, so the mid's own objective units ARE
* reduced-cost units: a mid that closes to 1e-5 cannot hide a tenth of what
* would make its column improving.
*/
inline double pf_ExactAbsTolerance(const bool isMid)
{
    return isMid ? 1.0e-5 : 1.0e-6;
}

/** The parent's improving threshold, named once: DIP's `RedCostEpsilon` default. */
inline double pf_ImprovingThreshold()
{
    return 1.0e-4;
}

/**
* THE GATE (part C): the branch-price transport checker's tolerance scaled to
* the magnitude of the reduced costs it differences, instead of a flat 1e-9.
* See the block at pf_DecompApp.cpp that reads it for the measurement that
* makes this a checker correction rather than a defect.
*/
inline bool pf_BtRelTolEnabled()
{
    static const bool enabled = pf_GapTraceDetail::readFlag("PF_TEST_BRANCH_TRACE_RELTOL");
    return enabled;
}

/**
* THE GATE (part B): a PROVEN reply with EMPTY support IS the origin column of
* that block. See pf_EmptyReplyOrigin.h for the rule and why the round loop needs
* it.
*/
inline bool pf_EmptyReplyEnabled()
{
    static const bool enabled = pf_GapTraceDetail::readFlag("PF_TEST_EMPTY_REPLY_ORIGIN");
    return enabled;
}

/**
* THE GATE (part B, the second half): A NODE THAT CANNOT BE BRANCHED AND HAS
* FINISHED PRICING OUT IS FATHOMED, WHICH IS DIP'S OWN OPEN QUESTION ANSWERED.
*
* `AlpsDecompTreeNode.cpp:390-402`, under `if (!gotBranch)`:
*
*     setStatus(AlpsNodeStatusEvaluated);
*     //--- but if we can't branch on this and it DID finish pricing out
*     //---   that means DW_LB=DW_UB for that node, then we are done
*     //---   processing it and we should fathom(?)
*
* -- a question in a comment with no code under it. ALPS then puts an
* `Evaluated` node BACK in the pool (`AlpsSubTree.cpp:1356-1361`), and part B's
* diagnosis of `b1_intsub` is that hypothesis holding **999 times**: the root's
* node 0, `node_lp_gap=0`, `stop_criteria=DecompStopGap`, no branching
* candidate, **and no incumbent at all** -- so DIP's `quality_ >= currentUB`
* fathom cannot fire, `fathomAllNodes()` cannot fire (with
* `feasBound = ALPS_OBJ_MAX` neither of its gap branches runs), and the node is
* re-processed until the mid below it hits its ten-thousand-call ceiling and the
* campaign aborts.
*
* With this set, such a node is FATHOMED instead of re-queued, and ONLY when
* its own DW gap really is closed -- `getStopCriteria() == DecompStopGap` and
* `getNodeLPGap()` within the fathom tolerance -- so the switch can never
* discard a node that still had pricing to do.
*/
inline bool pf_EvalFathomEnabled()
{
    static const bool enabled = pf_GapTraceDetail::readFlag("PF_TEST_EVAL_FATHOM");
    return enabled;
}

/** True iff any rule or key needs PlasticFog's own ALPS/DIP subclasses. */
inline bool pf_AlpsSubclassWanted()
{
    return pf_GapTraceEnabled()
        || pf_TrueBoundEnabled()
        || pf_ExactGapScope() != pf_GapScope::None
        || pf_ExactNodeScope() != pf_GapScope::None
        // pf_HonestMids.h: an honest mid certifies itself from
        // the subclass's true_lb; the guard records unguarded decisions from
        // its copy of process(); a budget closes nodes there.
        || pf_HonestMidEnabled()
        || pf_InexactGuardEnabled()
        || pf_MidBudgetCalls() > 0
        || pf_MidBudgetSeconds() > 0.0
        || pf_RootRoundBudget() > 0
        // pf_ContractSettings.h: a lost child ends the campaign by
        // closing nodes in the subclass's process(); the invariant is checked
        // there before an incumbent is accepted.
        || pf_RemoteNoFallbackAudit()
        // the window and root-time exits close nodes there, and
        // the eval-fathom record is made there.
        || pf_WindowExitEnabled()
        || pf_EvalFathomRecordEnabled()
        // the companions' stops and the exact incumbent live there.
        || pf_StopResolvableEnabled()
        || pf_ExactIncumbentEnabled()
        || pf_RootStopFloorEnabled()
        // the diagnosis catches a node's exception there.
        || pf_PointDiagOn()
        // the point check lives in the subclass's process().
        || pf_ContractPointCheck()   // the point check at admission, a rule
        // pf_CandidateLedger.h: the re-ask's stop, a budget's end and the window's bound live there too.
        || pf_ContractReaskExact() || pf_ContractBudgetEndsNode() || pf_ContractWindowBound();
}

#endif // PF_GAP_TRACE_H
