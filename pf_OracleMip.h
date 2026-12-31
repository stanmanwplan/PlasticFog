//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_OracleMip.h -- THE INTEGER ORACLE: the key pf.oracle.integer (mip_nodes | mip),
// the seeded plan (a form of pf.oracle.mip_no_point) and the stop within
// tolerance (not a setting). The key is read once
// per process; dual_only and skip are not modes of it.
//
//
//   THE SEEDED PLAN (pf.oracle.mip_no_point=plan's path) At a placed node, after the
//       fused LP: each INTEGER block's child is asked once at u* BEFORE the first
//       pricing round (an exact price request, reduced costs c - A''^T pi*), the
//       reply's plan is seeded as that block's column and its value at u* is KEPT.
//       L(u*) = const + sum_b v_b is filed from the kept values at the first phase-II
//       state of node 0, so nobody is asked twice at u*; the round then priced is at
//       the master's own duals, over a seeded master. A master infeasible over the
//       plans runs DIP's phase I as usual (seeded_master_infeasible=1).
//
//   pf.oracle.integer=mip    (THE FUSED MIP) At a placed node, after the fused
//       LP: the same matrix with each integer column marked integer (the node's own
//       marks and, under pf.oracle.subtree_model=gather, the gathered models' marks) is
//       solved by CBC under pf.oracle.mip_s seconds (default 10) to the relative
//       gap pf.oracle.mip_gap (default 0). The point's integer columns are
//       rounded to exact integers and the rest re-solved with them pinned (the polish).
//       Each integer child then CONFIRMS its plan against its own model, exactly
//       (pf.oracle.confirm_exact=1, a wire option): the recursion where the child's children are
//       mids, the as-sent check at a mid over leaves, the leaf's own compiled model at
//       a leaf. Confirmed plans are seeded; the point goes through the strict point check
//       (APPisUserFeasible) as the incumbent. If the MIP proved optimality (its search completed) and
//       every child confirmed and the point is accepted, the node ends at round 0
//       (proof=certified_mip): no pricing round. Otherwise the campaign goes on from the
//       seeded master with the incumbent, the MIP's valid bound and the dual step at u*
//       (the hold at u*: the plan priced at u* enters, and that round never ends the
//       node). No point within the cap: pf.oracle.mip_no_point decides that campaign
//       (mip_capped_no_point).
//       AT THE ROOT, pf.oracle.engine_gpu_mip may hand the same model to cuOpt instead (pf_OracleMipEngine.h): its point,
//       checked and polished, is the result (status engine_point), never proven and with no bound; CBC answers where the
//       point is refused or none comes.
//
//   THE STOP WITHIN TOLERANCE (not a setting: off, pf_OracleStopTolValue() is 0) A round's end whose master value lies within t (relative
//       to max(1, |master|)) of the node's valid bound ends the node's pricing instead of
//       pricing again; off, it is DIP's strict test. At a mid the stop additionally
//       requires the absolute gap within the honest rule's tolerance (pf_HonestMids.h):
//       past it the campaign's `proven` reply would turn into `inner_truncated`, and the
//       parent would ask again (recorded stop_tol_refused_honest).
//
// THE ADAPTIVE BUDGET (b1_plan_d4_c shows why): under plan|mip a campaign that closed at the seeds does
// not enter the adaptive budget's history, and the budget's floor is its default (64), not its floor (16).
//
// PLACEMENT. Under plan|mip, pf.oracle.placement=mids places the LEAF-CHILDREN masters only
// (f4's level-2 mids, each over four integer leaves); with gathering on, the
// tree's own `mids` would place every mid. `all` places every master; `frontier` is the
// tree's own (a mid over leaves).
//---------------------------------------------------------------------------

#ifndef PF_ORACLE_MIP_H
#define PF_ORACLE_MIP_H

#include "pf_Oracle.h"   // the keys and the rules this header's readers stand on
#include <cstdlib>
#include <limits>
#include <string>
#include <vector>

class OsiSolverInterface;

/** `plan` is not a mode of pf.oracle.integer; its code is the fused MIP's no-point path (pf.oracle.mip_no_point=plan). */
inline bool pf_OracleIntegerPlan() { return false; }



/** The fused MIP's plans are seeded at a placed node (pf_OracleIntegerMip(); the plan path is never taken). */
inline bool pf_OracleIntegerSeeded() { return pf_OracleIntegerPlan() || pf_OracleIntegerMip(); }

namespace pf_OracleMipDetail
{
inline double positive(const char* name, double fallback, bool zeroAllowed)
{
    const char* const raw = std::getenv(name);
    if (raw == nullptr) return fallback;
    char* end = nullptr;
    const double v = std::strtod(raw, &end);
    if (end == raw || *end != '\0' || v < 0.0 || (!zeroAllowed && v == 0.0)) return fallback;
    return v;
}
}  // namespace pf_OracleMipDetail



/** An early stop of a node's pricing inside a tolerance is not a setting: 0 = off (the guards' stop tolerance is pf.contract.stop_tol). */
inline double pf_OracleStopTolValue() { return 0.0; }
inline bool pf_OracleStopTolEnabled() { return pf_OracleStopTolValue() > 0.0; }

/** The wire: the CONFIRM request of a plan is exact (one more cmd_SOLVE option). */
inline const char* const PF_ORACLE_CONFIRM_EXACT_OPTION = "pf.oracle.confirm_exact";

/** What the fused MIP did (one solve). */
struct pf_OracleMipResult
{
    std::string status = "not_run";   // optimal | feasible_gap | capped_incumbent | capped_no_point | infeasible | stopped_no_point | engine_point
    std::string engine = "cbc";       // whose point: cbc, or the GPU engine whose point the check admitted (pf_OracleMipEngine.h)
    bool havePoint = false;
    bool proven = false;              // optimal: the search completed (it did not stop on the allowed gap or the cap); never an engine's point
    std::vector<double> x;            // the polished point over the fused columns
    double objective = std::numeric_limits<double>::quiet_NaN();   // CBC's incumbent; an engine's point: c x at it, formed by the product
    double polished = std::numeric_limits<double>::quiet_NaN();    // c x of the polished point
    double bound = -std::numeric_limits<double>::infinity();       // CBC's best possible; none for an engine's point
    double gapRel = std::numeric_limits<double>::quiet_NaN();
    double ms = 0.0;
    double polishMs = 0.0;
    long nodes = -1L;
    long iterations = -1L;
    bool polishOk = false;
    double polishLimitSeconds = 0.0;   // the polish's wall limit (0: none is given)
    bool polishTimedOut = false;       // ... and the limit ended it
    double intDevMax = 0.0;           // the largest distance of an integer column from an integer before the rounding
    int secondaryStatus = -1;
};

/**
 * THE INTEGER ARM'S PER-CAMPAIGN RECORD, kept on pf_OracleCampaignStats (default-constructed on
 * every other run and never touched there).
 */
struct pf_OracleIntegerStats
{
    std::string solved = "none";      // what this node solved at this campaign: fused_mip | plans_at_ustar | none
    // A1
    unsigned long plansAsked = 0UL, plansSeeded = 0UL, plansLost = 0UL;
    double planAskMs = 0.0;
    double keptSum = std::numeric_limits<double>::quiet_NaN();
    bool keptFormed = false;
    std::string keptUnformedWhy = "-";
    // the master over the seeds
    int seededMasterInfeasible = -1;  // -1 not read, 0 feasible, 1 phase I had to run
    double seededPhase1Obj = std::numeric_limits<double>::quiet_NaN();
    double masterAfterSeed = std::numeric_limits<double>::quiet_NaN();
    double lStar = std::numeric_limits<double>::quiet_NaN();
    double gap = std::numeric_limits<double>::quiet_NaN();
    double gapRel = std::numeric_limits<double>::quiet_NaN();
    bool oneRound = false;            // ended at the first phase-II state on L(u*) (plan) or the MIP's proof (mip)
    bool certified = false;           // proof=certified_mip
    // A2
    pf_OracleMipResult mip;
    bool mipCappedNoPoint = false;
    long sizeRows = -1L, sizeCols = -1L, sizeInts = -1L, sizeNnz = -1L;
    unsigned long plansConfirmed = 0UL, plansDeclined = 0UL, plansConfirmLost = 0UL;
    double planResidMax = 0.0;
    double planConfirmMs = 0.0;
    std::string plansDeclinedDetail = "-";
    int incumbentAccepted = -1;       // -1 not offered, 0 refused, 1 accepted
    double incumbentValue = std::numeric_limits<double>::quiet_NaN();
    double incumbentGapRel = std::numeric_limits<double>::quiet_NaN();   // against the node's bound at round 0
    std::string incumbentWhere = "-";
    std::string boundSource = "none"; // mip | l_ustar | none
    double boundFiled = -std::numeric_limits<double>::infinity();
    // pf_WindowBound.h, the trust record rule: L(u*) from the children's exact pricing at the fused LP's duals, beside the certificate
    bool lagrangianAsked = false;
    bool lagrangianFormed = false;
    bool lagrangianExact = false;        // ... and every child's price in it is an exact minimum: the complete trust-price round
    double boundLagrangian = std::numeric_limits<double>::quiet_NaN();
    double lagrangianMs = 0.0;
    std::string lagrangianWhy = "-";
    // pf_MipNoPoint.h, PF_CERT_GAP_CHECK (a rule): the seeded master's value against the fused MIP's, at round zero
    bool certGapChecked = false;
    bool certGapRefused = false;
    double certGap = std::numeric_limits<double>::quiet_NaN();      // master - polished
    double certGapTol = std::numeric_limits<double>::quiet_NaN();
    // A3
    unsigned long stopTolFired = 0UL, stopTolRefusedHonest = 0UL;
    double stopTolGap = std::numeric_limits<double>::quiet_NaN();
    double stopTolGapRel = std::numeric_limits<double>::quiet_NaN();
};

/**
 * THE FUSED MIP: the LP as it stands in `lp` (its matrix, bounds and current objective) with
 * integer[j] != 0 columns integer, by CBC, under capSeconds and the relative gap; the point is polished.
 * `warm`, when given and of the LP's length, is a feasible point offered to CBC as its first incumbent.
 * `polishLimitSeconds`, when positive, is the wall limit of the polish's LP solve (an engine solve of the oracle
 * like the fused LP's own): a polish the limit ends leaves no polished point, as a polish that fails does.
 */
void pf_OracleMipSolve(const OsiSolverInterface& lp, const std::vector<char>& integer, double capSeconds,
                          double gap, const std::vector<double>* warm, pf_OracleMipResult& out,
                          double polishLimitSeconds);

/**
 * THE POLISH of an integer point `raw` (one value per column of `lp`): each column with integer[j] != 0 rounded to the
 * nearest integer and pinned there, the remaining columns solved again over them by CLP at a primal tolerance below the
 * check's, under `polishLimitSeconds` where positive. Fills out.intDevMax (the largest distance of an integer column from
 * its integer before the rounding), polishOk, polishLimitSeconds, polishTimedOut, polishMs and, where the re-solve ends
 * optimal, x (the rounded integers and the re-solved rest), polished (c x) and havePoint. Nothing else of `out` is touched.
 */
void pf_OracleMipPolish(const OsiSolverInterface& lp, const std::vector<char>& integer, const double* raw,
                        pf_OracleMipResult& out, double polishLimitSeconds);

#endif  // PF_ORACLE_MIP_H
