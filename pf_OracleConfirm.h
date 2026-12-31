//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_OracleConfirm.h -- THE SUBTREE ORACLE'S STEPS -- the
// dual step, the basis retained, the primal re-solve, child confirmation and a
// guard for the re-ask livelock: keys, rules and one test hook (pf_Config.h).
//
// Every key and hook is read ONCE per
// process into a function-local static (pf_Config.h's retired-names table
// names the switch each rule once had); the placement itself is pf_OraclePlacement.h's
// (pf.oracle.placement).
//
//   pf.oracle.dual_step=on   (the key's default) THE DUAL STEP. Requires an oracle placement
//       (pf.oracle.placement=mids|frontier|all; the RMP service refuses otherwise).
//       At a placed node the fused LP's optimal duals on the node's OWN rows
//       (pi*) and, per block b, alpha*_b = (c_b - pi* A_b) x*_b (the slice's
//       reduced cost at pi*) form u* = (pi*, alpha*). The FIRST phase-II
//       pricing round after seeding is priced at u*: getDualForGenerateVars()
//       returns it once, DIP forms the children's reduced costs from it exactly
//       as from its own duals (DecompAlgo.cpp generateVars()), and each child is
//       priced ONCE, exactly. PlasticFog then forms the Lagrangian bound AT u*
//       from the exact replies, L(u*) = sum_i (pi_i > 0 ? pi_i lb_i : pi_i ub_i)
//       + sum over master-only columns of min(d_j lb_j, d_j ub_j) (d = c - pi* A)
//       + sum_b v_b (v_b the child's exact minimum of (c_b - pi* A_b) x over its
//       model; an inexact reply contributes its reported bound), which is valid
//       for ANY dual vector when every v_b is exact (weak duality; the exact-round rule,
//       the honest-bound path), files it through DecompAlgo::setObjBound(),
//       and keeps DIP's own bound for that round from standing above it: DIP's
//       updateObjBound() forms masterObj + mostNegRC, which is valid only at the
//       master's own duals, so under the override the algorithm is PlasticFog's
//       subclass (pf_DecompAlgoPC.h) whose setObjBound() clamps that round's
//       bound to L(u*). The seeded master's value minus L(u*) is the campaign's
//       gap; within the stop tolerance the campaign ends proven in that round
//       (DIP's own priced-out end, the resolvable stop); otherwise DW
//       continues from the master's own duals as usual (the hook returns NULL).
//   PF_TEST_WARM_KEEP_BASIS=1   (a test hook) THE BASIS RETAINED. Requires
//       a warm mid (pf.oracle.mid_warm). At a campaign's end the master's BASIC columns
//       (positive weight in the final master solution) are recorded by the pool
//       keys they were built from (pf_WarmBasis, owned by the solver manager
//       with the pool); at the next campaign they are seeded FIRST, then the
//       top-k, through the same hook and ledger.
//   THE PRIMAL RE-SOLVE (a rule)   THE RE-SOLVE after an
//       objective change is the primal simplex's (OsiDoDualInResolve off), not CLP's warm dual
//       simplex (pf_Config.h's retired-names table names the switch that once chose; its `dual` and
//       `confirm` forms -- the latter a COLD solve of the fused LP whenever a campaign ends below
//       its fused value by more than 1e-6 x max(1, |fused|) -- are not reachable).
//
//   pf.oracle.confirm=one_level   CHILD CONFIRMATION. Requires an oracle
//       placement. At a node whose children include mids the soundness
//       restriction is lifted ONLY for slices the children CONFIRM: the parent
//       sends each mid child its slice as a CONFIRM request on the price
//       channel; the child checks the point against its OWN rows and its
//       children's LOCAL copies (sound when its children are leaves) at the slice
//       tolerance and answers CONFIRMED or DECLINED (worst residual), or
//       DECLINED(unsound) when its own children include mids. Unconfirmed
//       slices are not seeded.
//   THE RE-ASK LOOP STOP (a rule; record PF_REASK_LOOP_STOP) A GUARD, NOT A REMEDY, for the re-ask livelock:
//       when a parent has sent a block the same request twenty times running and
//       received twenty identical inexact replies, the campaign ends with the named
//       error protocol.reask_loop (the pair and the count) instead of running
//       to its window.
//
// CONFIRMATION THAT RECURSES, in the same file:
//   pf.oracle.confirm=recursive   (the key's default) CONFIRMATION THAT RECURSES. A mid asked to
//       confirm a point checks the part that is its OWN -- its rows, each LEAF
//       child's part against that child's local copy, the column bounds -- and
//       for each MID child sends that child's part one level down as a CONFIRM
//       request of the same kind (pf.oracle.confirm_depth = depth + 1), waiting
//       pf.oracle.confirm_wait_ms (default 5000). It answers CONFIRMED only when its
//       own check passes and every mid child answers CONFIRMED; otherwise
//       DECLINED with the worst residual, the declining node and the depth at
//       which it declined; a child that does not answer in time is
//       DECLINED(timeout), an anomaly, named. one_level is the confirmation above.
//---------------------------------------------------------------------------

#ifndef PF_ORACLE_CONFIRM_H
#define PF_ORACLE_CONFIRM_H

#include "pf_Oracle.h"   // the keys and the rules this header's readers stand on
#include <algorithm>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>

#include "pf_OraclePlacement.h"
#include "pf_MidPool.h"   // pf_PooledPoint: a point as buildVarForBlock() takes it, with its key

/** THE DUAL STEP: the key pf.oracle.dual_step (pf_Oracle.h), default on, where a master is placed. */
inline bool pf_OracleDualsEnabled() { return pf_OracleDualStep(); }

enum class pf_OracleResolve { Dual, Primal, Confirm, Unknown };

/** THE RE-SOLVE of the fused LP under a changed objective: the primal simplex, by rule (pf_Oracle.h). */
inline pf_OracleResolve pf_OracleResolveMode() { return pf_OracleResolvePrimal() ? pf_OracleResolve::Primal : pf_OracleResolve::Dual; }

inline const char* pf_OracleResolveName()
{
    switch (pf_OracleResolveMode())
    {
    case pf_OracleResolve::Primal:  return "primal";
    case pf_OracleResolve::Confirm: return "confirm";
    case pf_OracleResolve::Unknown: return "unknown";
    default:                           return "dual";
    }
}

/** The re-solve's name, for a record. */
inline std::string pf_OracleResolveRaw() { return std::string("primal"); }

/** PF_TEST_WARM_KEEP_BASIS=1 (A2). */
inline bool pf_WarmKeepBasisEnabled()
{
    static const bool enabled = []() -> bool
    {
        const char* const raw = std::getenv("PF_TEST_WARM_KEEP_BASIS");
        return (raw != nullptr) && (std::string(raw) == "1");
    }();
    return enabled;
}


/** pf.oracle.confirm is `recursive` or `one_level`: confirmation is on. */
inline bool pf_OracleConfirmEnabled() { return pf_OracleConfirmLevel() >= 1; }

/** The key pf.oracle.confirm_wait_ms (pf_Oracle.h), default 5000: a mid's wait for a mid child's answer to a confirmation. */
inline long pf_ConfirmWaitMs() { return pf_OracleConfirmWaitMs(); }

/** THE RE-ASK LOOP'S STOP: 20, by rule (pf_Oracle.h). */
inline long pf_ReaskLoopStop() { return pf_OracleReaskLoopStop(); }

/** Any version-2 switch set (the service's gate line). */
inline bool pf_Oracle2Any()
{
    return pf_OracleDualsEnabled() || pf_WarmKeepBasisEnabled() || pf_OracleConfirmEnabled()
        || pf_ReaskLoopStop() > 0L || pf_OracleResolveMode() != pf_OracleResolve::Dual;
}

/**
* THE BASIS LEDGER -- the previous campaign's basic columns, per block, as
* the POINTS they were built from (key and reply), not as pool keys: the
* pool can stand at its 512-point cap at WIDE ROOT, so a key alone could name a
* point the pool never kept (124,681 of 188,211 basic columns in one run), and
* the seed would fall back to phase I. Owned by the solver manager beside the
* pool (it has to outlive the per-campaign app) and cleared on the pool's own
* submission test. Nothing with PF_TEST_WARM_KEEP_BASIS unset.
*/
struct pf_WarmBasis
{
    std::string submission;
    std::map<int, std::vector<pf_PooledPoint> > points;
    unsigned long campaignsRecorded = 0UL;
    unsigned long basicTotal = 0UL;
    unsigned long basicNoKey = 0UL;
    bool modelChanged = false;   // a module adopted since the points were kept: the next test clears

    /** The pool's own test: a new submission is a different polyhedron, and so is a module adopted inside one.
     *  Returns true when it cleared. */
    bool clearForSubmission(const std::string& token)
    {
        if (token == submission && !modelChanged) return false;
        points.clear();
        submission = token;
        modelChanged = false;
        return true;
    }
};

/**
 * The blocks the warm seeding visits: every block the pool holds points for and, with basis retention on, every block
 * the basis ledger holds points for -- each once, in block order -- so a block only the ledger holds is seeded from it.
 * With retention off the pool's blocks, as the pool gives them.
 */
inline std::vector<int> pf_WarmSeedBlocks(std::vector<int> poolBlocks, const pf_WarmBasis* basis, bool keepBasis)
{
    if (keepBasis && basis != nullptr)
    {
        for (const auto& basisBlock : basis->points) poolBlocks.push_back(basisBlock.first);
        std::sort(poolBlocks.begin(), poolBlocks.end());
        poolBlocks.erase(std::unique(poolBlocks.begin(), poolBlocks.end()), poolBlocks.end());
    }
    return poolBlocks;
}

/** A4: the cmd_SOLVE options of a CONFIRM request (the carrier pf_ClaimStamp.h already uses for alpha_b). */
inline const char* const PF_ORACLE_CONFIRM_OPTION = "pf.oracle.confirm";
inline const char* const PF_ORACLE_CONFIRM_TOL_OPTION = "pf.oracle.confirm_tol";
/** the depth of the node asked below the placed parent (1 = its child), carried down the recursion. */
inline const char* const PF_ORACLE_CONFIRM_DEPTH_OPTION = "pf.oracle.confirm_depth";
/** A4: the reply's token words (on retCode.value, where every reply token travels); the rest of the token is detail. */
inline const char* const PF_ORACLE_CONFIRMED_TOKEN = "confirmed";
inline const char* const PF_ORACLE_DECLINED_TOKEN = "declined";

/** A4: what a mid found when it checked a proposed point against its OWN model (its rows and its children's local copies). */
struct pf_ConfirmVerdict
{
    bool confirmed = false;
    bool unsound = false;             // the mid's own children include mids: no check is made (version 2)
    double worstResidual = 0.0;       // the largest violation above the slice tolerance (0 when confirmed)
    std::string worstRow;             // "<model>:<row>" or "bound:<col>" of that violation
    unsigned long namesGiven = 0UL;   // names the point carried
    unsigned long unknownNames = 0UL; // ... that this mid's model does not declare (treated as absent)
    unsigned long rowsChecked = 0UL;
    std::string why;                  // a reason when no check could be made
    // pf.oracle.confirm=recursive: the recursion one level down
    int depth = 1;                           // this node's depth below the placed parent
    unsigned long childrenAsked = 0UL, childrenConfirmed = 0UL, childrenDeclined = 0UL, childrenTimedOut = 0UL;
    bool timedOut = false;                   // a mid child never answered within pf.oracle.confirm_wait_ms
    unsigned long long decliningNode = 0ULL; // the service that declined (this node, or a descendant)
    int declinedDepth = 0;                   // ... and at what depth
    double recurseMs = 0.0;                  // the own check and the children's round trips, summed
};

/** A5: per block at a parent, the last request's and reply's fingerprints and how many rounds running they repeated. */
struct pf_ReaskLoopState
{
    unsigned long long reqHash = 0ULL;   // the block's reduced costs this round and alpha_b, hashed bit for bit
    std::string repFp;                   // the reply's token (with its bound rider) and the point it carried
    unsigned long count = 0UL;           // consecutive rounds with the identical pair and an inexact token
    unsigned long firstRound = 0UL;
};

#endif  // PF_ORACLE_CONFIRM_H
