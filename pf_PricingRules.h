//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_PricingRules.h -- RULES OF A MASTER'S PRICING ROUND AND OF A NODE'S CLOSE, each a function of exactly what it
// reads, so that the round (pf_DecompApp.cpp), the search (pf_AlpsDecompModel.h) and a test call the same sentence.
//
// What the rules have in common: a word, a bound or a "nothing improves" is only as good as the point or the pricing
// it stands on. A reply whose point cannot be read proves nothing; the origin is a point like any other and is judged
// by the same inequality; a word that arrived without its column does not replace the word of the column that is
// held; a bound closes a claim only by agreeing with the master, and only a bound of the phase that prices the
// original objective; what an open subtree could still hold is not bounded by an incumbent.

#ifndef PF_PRICING_RULES_H
#define PF_PRICING_RULES_H

#include <cmath>
#include <cstddef>
#include <set>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

#include "pf_FailurePolicy.h"   // the outcome a block without a column parks for its policy
#include "pf_LocalPricing.h"    // the one zero tolerance of the reply path
#include "pf_VarValue.h"        // the one read of a var's value

//---------------------------------------------------------------------------
// What a reply's point is, read against the columns of the block it answers for.
//---------------------------------------------------------------------------
enum class pf_PointReading
{
    None,        // the reply carries no value at all
    Point,       // at least one of the block's own columns is non-zero
    Origin,      // every value it carries for the block's own columns is zero: the block's origin
    Unreadable   // a non-zero value names a variable that is no column of this master
};

/** May a reply read this way be handed to the column builder as a point (the origin included)? */
inline bool pf_ReadingIsAPoint(pf_PointReading reading)
{
    return reading == pf_PointReading::Point || reading == pf_PointReading::Origin;
}

/**
 * Reads one reply against the block it answers for: the (support, values) pair the verifier and the distinctness
 * hash both work on, and what kind of reply it is.
 *
 * THE POINT READ IS THE POINT THE COLUMN BUILDER BUILDS: a value the reply path's zero tolerance calls zero
 * contributes nothing; every other value's full name is mapped through the same name-to-column map; and a column
 * that is not one of the block's own -- a column this master holds for itself, which a child that compiles the
 * master's shared declarations returns too -- is left out, as the builder leaves it out. A verifier that priced
 * what the builder discards would be verifying a column the master never builds. ownColumns is the block's own
 * columns as a mask over this master's columns (nullptr: no projection, every column of this master is read).
 *
 * None: no value at all. Unreadable: a non-zero value names no column of this master. Origin: every value read
 * for the block is zero. Point: at least one is not.
 */
inline pf_PointReading pf_ReadReplyPoint(
    const pfVar_ns::subprobSolutionVars& costs,
    const std::unordered_map<std::string, int>& fn2col,
    const std::vector<char>* ownColumns,
    std::vector<int>& indices,
    std::vector<double>& values)
{
    indices.clear();
    values.clear();
    if (costs.varValues.empty()) return pf_PointReading::None;

    for (std::vector<pfVar_ns::var>::const_iterator value_it = costs.varValues.begin();
         value_it != costs.varValues.end();
         value_it++)
    {
        if (pfIsZero(pf_VarValueToDouble(*value_it))) continue;   // the builder's rule

        const std::unordered_map<std::string, int>::const_iterator column_it = fn2col.find(value_it->fullName);
        if (column_it == fn2col.end())
        {
            indices.clear();
            values.clear();
            return pf_PointReading::Unreadable;
        }
        if (ownColumns != nullptr
            && (column_it->second < 0 || static_cast<std::size_t>(column_it->second) >= ownColumns->size()
                || (*ownColumns)[static_cast<std::size_t>(column_it->second)] == 0))
        {
            continue;   // not the block's own column: the builder does not build it
        }

        indices.push_back(column_it->second);
        values.push_back(pf_VarValueToDouble(*value_it));
    }

    return indices.empty() ? pf_PointReading::Origin : pf_PointReading::Point;
}

//---------------------------------------------------------------------------
// A certifying reply (a rider) about a block's emptiness claim.
//---------------------------------------------------------------------------
enum class pf_RiderOutcome
{
    Counterexample,   // it carries an improving point, the origin included: the claim is false
    Confirmed,        // it read as non-improving and its engine proved its answer: the claim is settled
    Unsettled         // no verdict: not proven, or a point that could not be read
};

/**
 * improving: the point read (or the origin) passes the admission inequality at this round's prices and alpha.
 * A reply that cannot be read is no verdict whatever word it carries -- a proof is of a point, and there is none.
 */
inline pf_RiderOutcome pf_JudgeRiderReply(pf_PointReading reading, bool improving, bool proven)
{
    if (reading == pf_PointReading::Unreadable) return pf_RiderOutcome::Unsettled;
    if (pf_ReadingIsAPoint(reading) && improving) return pf_RiderOutcome::Counterexample;
    return proven ? pf_RiderOutcome::Confirmed : pf_RiderOutcome::Unsettled;
}

/** Is a first reply an EMPTINESS claim -- "this block has no improving column"? It is unless it carries an improving
 *  point; the origin is judged like any point (its reduced cost is minus the block's convexity dual). */
inline bool pf_ReplyClaimsEmptiness(pf_PointReading reading, bool improving)
{
    return !(pf_ReadingIsAPoint(reading) && improving);
}

/** May a `proven` emptiness claim settle without a rider? Only one whose point is read (or that carries none):
 *  a proven word beside values this master cannot read has proved nothing about this block. */
inline bool pf_ProvenEmptinessSettles(pf_PointReading reading, bool proven)
{
    return proven && reading != pf_PointReading::Unreadable;
}

//---------------------------------------------------------------------------
// The exact re-ask.
//---------------------------------------------------------------------------
/** A re-ask's word replaces the block's word for the round only together with its column. A word that keeps a round
 *  exact (`proven`) and arrived with no column the builder could take leaves the earlier word standing: the column
 *  the master holds for the block is still the earlier reply's. */
inline bool pf_ReaskWordReplaces(bool wordKeepsRoundExact, bool columnBuilt)
{
    return columnBuilt || !wordKeepsRoundExact;
}

/** The fingerprint of one reply for the identical-answers stop: its word, the bound that rides beside it, and the
 *  point it carried. A child whose bound moves is making progress, whatever its word and point. */
inline std::string pf_ReaskReplyFingerprint(const std::string& word, bool hasBound, double bound, const std::string& pointKey)
{
    std::ostringstream fp;
    fp.precision(17);
    fp << word;
    if (hasBound) fp << ";lb=" << bound;
    if (!pointKey.empty()) fp << "|" << pointKey;
    return fp.str();
}

/** A child's window cut, learned from a re-ask as from a first reply. */
inline void pf_NoteReaskWindowCut(std::set<int>& blocksCut, int block, bool tagPresent)
{
    if (tagPresent) blocksCut.insert(block);
    else blocksCut.erase(block);
}

/** "Every child is cut by its window" is said of every block of the round: the ones that answered, the ones priced
 *  in this process and the ones that did not answer alike. The replies that carried a word are not the round, and
 *  their count decides nothing. */
inline bool pf_EveryBlockCutByWindow(std::size_t blocksCut, std::size_t blocksInRound, std::size_t repliesWithAWord)
{
    (void)repliesWithAWord;
    return blocksCut > 0U && blocksCut == blocksInRound;
}

/** Is a slice of one entry the origin's placeholder (one explicit zero)? Where every non-zero entry is kept, only an
 *  exact zero is; a small entry is the slice's own. */
inline bool pf_SliceIsOriginPlaceholder(std::size_t entries, double onlyValue, bool everyEntryKept, bool zeroByTolerance)
{
    if (entries != 1U) return false;
    return everyEntryKept ? (onlyValue == 0.0) : zeroByTolerance;
}

//---------------------------------------------------------------------------
// The round's batch and its terminal predicate.
//---------------------------------------------------------------------------
/** DIP's admission test on a built column: its reduced cost before the convexity dual, against the block's dual. */
inline bool pf_BuiltColumnImproves(double reducedCostBeforeAlpha, double alpha, double epsilon)
{
    return reducedCostBeforeAlpha - alpha < -epsilon;
}

/** A round can be the terminal one only when no first reply improves AND the batch holds no improving column from
 *  another source (a pooled point, a re-ask): DIP is about to receive that column and will price again, so no
 *  rider is owed an answer and no settlement is stamped at this round. */
inline bool pf_RoundIsCandidateTerminal(bool everyFirstReplyEmpty, bool batchHoldsOtherImprovingColumn)
{
    return everyFirstReplyEmpty && !batchHoldsOtherImprovingColumn;
}

/** Does a block priced in a round leave a keep-alive source (the point its column is built from)? Wherever one
 *  is kept, and whichever way the block is priced: by its service, or in this process. */
inline bool pf_BlockLeavesKeepAliveSource(bool pricedInThisProcess, bool sourcesAreKept)
{
    (void)pricedInThisProcess;
    return sourcesAreKept;
}

//---------------------------------------------------------------------------
// A block whose request or column could not be built.
//---------------------------------------------------------------------------
enum class pf_BuildFailure
{
    Request,   // the reduced-cost request could not be built or routed: nothing left this process
    Column     // the reply's values could not be built into a column
};

/** Is a build failure the block's failure policy's to decide? A request that could not be built always is. A
 *  column is when the reply carried values: an EMPTY reply is an emptiness claim, and the claims' rules judge it. */
inline bool pf_BuildFailureGoesToPolicy(pf_BuildFailure what, bool replyCarriedValues)
{
    return what == pf_BuildFailure::Request || replyCarriedValues;
}

/** The outcome parked for the policy: a request that never left this process is a write failure; values that
 *  could not be built into a column are an answer that cannot be used. */
inline pf_NoSolutionOutcome pf_BuildFailureOutcome(pf_BuildFailure what, int blockId, unsigned long long subprobServiceId,
                                                   int round, unsigned long iterCount, const char* detail)
{
    pf_NoSolutionOutcome outcome;
    outcome.blockId = blockId;
    outcome.subprobServiceId = subprobServiceId;
    outcome.cause = (what == pf_BuildFailure::Request) ? pf_NoSolutionCause::WriteFailure : pf_NoSolutionCause::ReportedFailure;
    outcome.round = round;
    outcome.iterCount = iterCount;
    outcome.detail = detail;
    return outcome;
}

//---------------------------------------------------------------------------
// A node's bound and a terminal claim.
//---------------------------------------------------------------------------
/** A node's valid bound settles a claim only by AGREEING with the master: |master - bound| within the tolerance.
 *  A bound above the master by more than that is a contradiction between the two, not a closed node. */
inline bool pf_NodeBoundSettlesClaim(double master, double bound, double tolerance)
{
    return std::isfinite(master) && std::isfinite(bound) && std::fabs(master - bound) <= tolerance;
}

/** Claims are retracted at a node's close only when the node ended in the phase that prices the original objective:
 *  a phase-I master and a phase-I bound agree about another objective. */
inline bool pf_ClaimsRetractAtClose(bool statusFeasible, bool phaseTwo, bool valuesReadable, double master, double bound, double tolerance)
{
    return statusFeasible && phaseTwo && valuesReadable && pf_NodeBoundSettlesClaim(master, bound, tolerance);
}

/** Is a node fathomed on the bound it inherited, before it is priced? Never the root: it inherits none (its value
 *  starts at the search's maximum and is set by its own pricing). */
inline bool pf_ParentBoundFathoms(bool isRoot, double inheritedBound, double tolerance, double incumbent)
{
    return !isRoot && (inheritedBound - tolerance) > incumbent;
}

/** Does a proven reply's carried bound lie below its point, leaving an interval the round cannot call exact? Only where
 *  the point exceeds the bound by more than 1e-12 x max(1, |point|): within that allowance the reply stands as proven,
 *  and every bound formed from the round takes the carried bound in the point's place, so the allowance makes no bound
 *  wrong. */
inline bool pf_CarriedBoundBelowPoint(double point, double bound)
{
    const double scale = std::fabs(point) > 1.0 ? std::fabs(point) : 1.0;
    return point - bound > 1.0e-12 * scale;
}

/** Does a node's infeasibility hold over a pricing round whose replies stayed inexact? Only in phase I, and only where the
 *  phase-I bound formed with the replies' lower endpoints -- the artificial sum plus each block's min(0, lb - alpha), a
 *  lower bound on the phase-I objective -- still exceeds DIP's PhaseIObjTol: then no reply's lower endpoint can make the
 *  node feasible by DIP's own test. A bound not formed is minus infinity and holds nothing. */
inline bool pf_InexactInfeasibilityHolds(bool infeasible, bool phase1, double phase1Bound, double phaseIObjTol)
{
    return infeasible && phase1 && phase1Bound > phaseIObjTol;
}

/** Does an accepted point close a node with nothing to branch on as solved? Only where the node's pricing reached its
 *  end there: a node DIP stopped on time, or whose last pricing round at the node is a phase-I round (whose bound is on
 *  the phase-I objective, not the node's), has no bound the point meets. Such a node keeps the point as the incumbent
 *  and stays as DIP left it. */
inline bool pf_AcceptedPointClosesNode(bool stoppedOnTime, bool lastRoundAtNode, bool lastRoundPhase1)
{
    return !stoppedOnTime && !(lastRoundAtNode && lastRoundPhase1);
}

/** The bound of a node a budget closed: the one it inherited (none at the root), raised by the search's own bound
 *  only when that bound is formed in phase II. */
inline double pf_BudgetCloseBound(bool isRoot, double absent, double inherited, bool statusFeasible, bool phaseTwo, double ownBound)
{
    double bound = isRoot ? absent : inherited;
    if (statusFeasible && phaseTwo && ownBound > bound) bound = ownBound;
    return bound;
}

/**
 * The campaign's true bound at its end. tracked: the least bound of the nodes closed so far (`none` when no node is
 * recorded). At an exit that is not `optimal`: an open node whose bound is unknown leaves nothing to say (`absent`);
 * otherwise the best open bound lowers the tracked one. The incumbent is an upper bound on the optimum and so on any
 * valid bound, and lowers a bound that is there -- but it is never the bound itself where the search did not finish
 * and recorded none. searchBoundWithheld: the search's bound is withheld (a child's model moved after other nodes
 * had been closed or queued): there is none, whatever the exit.
 */
inline double pf_TrueBoundAtEnd(double tracked, bool exitOptimal, double bestOpenBound, bool openNodeWithoutBound,
                                double incumbent, double absent, double present, bool searchBoundWithheld)
{
    // present: the magnitude below which a value is a value (the search's own "less than its maximum")
    if (searchBoundWithheld) return absent;   // nodes were closed on bounds nothing stands behind any more
    double bound = tracked;
    if (!exitOptimal)
    {
        if (openNodeWithoutBound) return absent;
        if (bestOpenBound > -present && bestOpenBound < bound) bound = bestOpenBound;
    }
    if (incumbent < present)
    {
        if (bound >= present) bound = exitOptimal ? incumbent : absent;
        else if (bound > -present && incumbent < bound) bound = incumbent;
    }
    return bound;
}

//---------------------------------------------------------------------------
// A child's model that moved in the middle of a campaign.
//---------------------------------------------------------------------------
/**
 * Every bound a master holds is formed by pricing its children's models. When a child is found to hold another
 * model than the one it is priced on, each of those bounds is a bound on a problem this campaign no longer
 * solves, and all of them are withheld: the node in process prices on and earns its bound again from the models
 * its children hold.
 *
 * What cannot be earned again is the bound of a node already closed, or queued with the bound it inherited: no
 * round will price it. Where the node in process is the search's first (node 0) there is none such; anywhere
 * else -- or where the node in process is not known -- the SEARCH's bound is withheld to the campaign's end, and
 * the campaign may not say it proved its answer.
 */
inline bool pf_MovedModelWithholdsSearchBound(long long nodeInProcess)
{
    return nodeInProcess != 0LL;
}

#endif
