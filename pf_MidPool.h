//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_MidPool.h -- the PARENT TRACE, the MID'S ALPHA
// LEVER and the MID'S COLUMN POOL, behind three environment variables, stated
// exactly once.
//
// THREE QUESTIONS ABOUT THE DEPTH-4 STALL, each with its test hook or rule;
// the stall's
// mechanism is WANDERING duals at one level-1 mid (1048) with the
// convexity dual alpha_b already converged:
//
//   Q0, THE MECHANISM (PF_TEST_PARENT_TRACE=1). Which child drives the plateau?
//       Without it all one can say is that one child's answer prices 6.2e-9 from the
//       alpha_b its parent sends it -- a column that can never be admitted --
//       and that its sibling answers a spread. The two numbers whose difference
//       is the whole stall, the child's returned objective and the alpha the
//       parent sent it, live in two different streams and were joinable only by
//       hand. This gate puts them on ONE line per round per answering block,
//       beside whether the parent's own test calls the column improving, whether
//       a column is built for DIP, and the round's restricted objective -- so
//       "improving", "admitted" and "moved the objective" become three measured
//       fractions per child instead of an inference.
//
//   Q1, THE ALPHA LEVER (PF_TEST_MID_ALPHA=1). A mid's truncation rule (a)
//       estimates an alpha FLOOR (pf_MidPricing.h, pfMidAlphaFloor), a rule written
//       for a request that does not carry the parent's convexity dual.
//       EVERY price request carries alpha_b and the master's
//       RedCostEpsilon as cmd_SOLVE options (PF_PRICING_ALPHA_OPTION,
//       PF_PRICING_EPSILON_OPTION) and the LEAVES read them
//       (pf_ReadPricingAlpha, pf_NoImprovingColumn). Mids do not. With this gate
//       on a mid reads them exactly as a leaf does and judges its answer at the
//       TRUE alpha.
//
//   Q2, THE POOL LEVER (the mid pool rule). A mid builds a FRESH pf_DecompApp
//       per pricing event and deletes the previous one
//       (retireDecompApp("inner_campaign")), so every inner campaign
//       rediscovers from scratch the same child columns the previous one already
//       found -- one child can end 942 of 1405 campaigns at the same
//       point. The pool is the only piece of an inner campaign that OUTLIVES the
//       app: it lives on the solver manager, holds the distinct points this
//       mid's children returned in earlier inner campaigns of this submission,
//       and offers the best few of them back as PROPOSALS at each round.
//
// THE GATE RULE, which all of it rests on: each variable is read
// ONCE per process into a function-local static, and with all three unset every
// code path is the plain one -- no record below is written, no member below is
// read, no pool is attached and the mid's truncation rule is the floor rule it
// has always been.
//
//---------------------------------------------------------------------------
// WHY A POOLED COLUMN IS SOUND, AND WHY IT IS NOT SEEDED THROUGH DIP.
//
// THE HAZARD FIRST, because it is the one thing this must not do. A pooled
// column must NEVER reach DIP through generateInitVars(). PlasticFog sets
// InitVarsLimit=0 on purpose: pf_DecompApp::solveRelaxed()'s
// !m_RmpIsInitialized branch records why -- DIP's wrapper answers an initial
// column from its own LOCAL copy of the block, and for a MID that local copy is
// a RELAXATION of the child's whole subtree, which reports `optimal 4.0` on a
// problem whose optimum is 6.0. Reaching that path is SILENT WRONG ARITHMETIC.
//
// THE SAFE SHAPE, which is the farm's. A column of a block is a POINT of that
// block's polyhedron. A point stays a point whatever the costs are, so a point
// a child returned under an earlier inner campaign's prices is still a valid
// proposal under this round's -- it is only its REDUCED COST that changes, and
// the reduced cost is recomputed master-side every time. So a pooled point is
// admitted by exactly the path a farmed point is admitted by, and by no other:
//
//   pf_VerifyColumn(point, the round's TRUE dense slice, the block's TRUE
//                   alpha_b, the master's RedCostEpsilon)
//   -> buildVarForBlock(block, the TRUE redCostX, the reply)
//   -> DIP's own untouched acceptance test, the final arbiter.
//
// POOLED COLUMNS ARE PROPOSALS AND NOTHING ELSE. They never make and never
// answer an emptiness claim: exchange k = 1 alone carries the true vector and
// alone decides termination, exactly as under the farm. Two consequences are
// enforced at the call site:
//
//   (1) a pooled column is offered ONLY for a block whose k = 1 reply this
//       round is collected AND built (the block is already in blocksAnswered),
//       so the pool can neither put a block into blocksAnswered nor take one
//       out, and the round's terminal logic sees what it saw before;
//   (2) the pool is cleared whenever the mid adopts a new submission or a
//       released module, because a point is a point of THAT polyhedron and a
//       model update is a different one.
//
// AND IT CANNOT EXTEND A CONVERGED CAMPAIGN. At a terminal round the k = 1
// answer IS the block's optimum under the round's prices, so every pooled point
// of that block prices at or above it: if the optimum does not improve, no
// pooled point does, and the pool cannot make a terminal round look
// non-terminal. (A TRUNCATED answer is not the optimum, so there a pooled point
// may genuinely improve on it -- which is a correct admission of a valid point,
// and such a round is already filed inexact.)
//---------------------------------------------------------------------------

#ifndef PF_MID_POOL_H
#define PF_MID_POOL_H

#include "pf_Oracle.h"   // the keys and the rules this header's readers stand on
#include "pf_Globals.h"   // pfVar_ns::subprobSolutionVars -- the pool holds replies

#include <cstddef>
#include <cstdlib>
#include <sstream>
#include <map>
#include <set>
#include <string>
#include <vector>

/**
* THE PARENT-TRACE GATE (Q0): true iff PF_TEST_PARENT_TRACE is exactly "1".
* Read once per process, for the reason pf_DualTraceLevel() is: a getenv on
* a pricing path is a per-round cost and a per-round chance for two rounds of
* one run to disagree about what the run is doing.
*/
inline bool pf_ParentTraceEnabled()
{
    static const bool enabled = []() -> bool
    {
        const char* const raw = std::getenv("PF_TEST_PARENT_TRACE");
        return (raw != nullptr) && (std::string(raw) == "1");
    }();
    return enabled;
}

/** THE ALPHA-LEVER GATE (Q1): true iff PF_TEST_MID_ALPHA is exactly "1". */
inline bool pf_MidAlphaEnabled()
{
    static const bool enabled = []() -> bool
    {
        const char* const raw = std::getenv("PF_TEST_MID_ALPHA");
        return (raw != nullptr) && (std::string(raw) == "1");
    }();
    return enabled;
}

/** THE POOL of a mid's children's points: a rule (pf_Oracle.h). */
inline bool pf_MidPoolEnabled() { return pf_OracleMidPool(); }

/**
* THE POOL'S CAP, per block, over the whole submission.
*
* A cap rather than an unbounded set, for a measured reason: at depth 4 a
* level-2 mid runs 1405 inner campaigns of 170 to 190 rounds each and its
* children answer one point per round, so an unbounded pool would hold
* O(10^5) points per block and pricing it would cost more than the campaign it
* is meant to shorten. The pool keeps the FIRST cap distinct points of a block
* and then stops growing; `pool_full` on the record says when that happened, so
* the report can say whether the cap bit.
*/
inline std::size_t pf_PoolCapPerBlock() { return 512U; }

/**
* THE OFFER'S CAP, per block per round: "at most 8 per block
* per round, most negative first".
*
* WHY THE CAP IS A RULE. The ONE farming arm that beats the pool alone
* wins by
* getting DIP a point the pool ALREADY HOLDS sooner than this cap reaches it --
* a mid's pool holds the block's whole 200-point repertoire and may offer 8 of
* them a round -- so the obvious question is whether raising the cap buys the
* same thing with no farm at all; a cap of 8 answers it, and the cap is 8,
* by rule (pf_Config.h's retired-names table names the switch it once had),
* with no setting.
*/
inline std::size_t pf_PoolOfferPerRound()
{
    return 8U;
}

/** One pooled point: the reply verbatim, keyed on its extracted support. */
struct pf_PooledPoint
{
    pfVar_ns::subprobSolutionVars costs;   // what buildVarForBlock() takes
    std::string key;                       // pfPointKey of its (support, values)
    // PF_WARM_MIDS, pf_WarmMids.h: WHEN the point is
    // first returned -- this mid's inner-campaign ordinal within the
    // submission and the campaign's batch round -- so a warm seed can be laid
    // down in a CANONICAL order that does not depend on reply arrival. Zero
    // on every run that does not stamp them (every inherited run); nothing
    // reads them with warm mids off.
    unsigned long long firstCampaign = 0ULL;
    unsigned long long firstRound = 0ULL;
    // The block whose column the point is built for, where a column's content hash names it (-1 elsewhere): a
    // block whose child holds another model drops its hashed points by this.
    int block = -1;
    bool pf_KeepEveryEntry = false;        // the coordinate rule used to build this point
};

/**
* THE POOL, per block, owned by pf_RmpService_Solver_Manager because it has to
* OUTLIVE the pf_DecompApp a mid builds and destroys at every pricing event.
* A pointer to it is handed to each new app, which reads and extends it; nothing
* else touches it.
*
* Single-threaded by construction: a mid's inner campaigns run one after another
* on the service thread that drives the master half, and the only other thread
* in the picture (the OpenDDS listener) reaches the reply table, never this.
*/
class pf_ColumnPool
{
public:
    /** Forgets every point of every block. */
    void clear()
    {
        m_ByBlock.clear();
        m_KeysByBlock.clear();
        m_Cleared++;
    }

    /**
    * THE MODEL BOUNDARY. Keeps the pool while \p token names the submission the
    * pool is built under and clears it otherwise -- a new submission or an
    * adopted module update is a different polyhedron, and a point of the old one
    * is not a proposal for the new one. Returns true when it cleared.
    */
    bool clearForSubmission(const std::string& token)
    {
        if (token == m_Submission && !m_ModelChanged) return false;
        clear();
        m_Submission = token;
        m_ModelChanged = false;
        m_CampaignOrdinal = 0ULL;   // a point's campaign is counted within its submission
        return true;
    }

    /**
    * THE MODEL BOUNDARY INSIDE ONE SUBMISSION. A module adopted while the
    * submission's token stands -- an update written into the running campaign
    * -- is a different polyhedron too: the next submission test clears,
    * whatever token it is given.
    */
    void noteModelChanged() { m_ModelChanged = true; }

    /**
    * the same TEST as clearForSubmission's, with no effect.
    *
    * `PF_TEST_POOL_PERSIST=1` has to say "the clear WOULD have fired and is
    * suppressed", and it can only say that if asking is separable from doing.
    * Split rather than inlined at the call site so the two paths cannot drift
    * apart about what a submission boundary is.
    */
    bool wouldClearForSubmission(const std::string& token) const
    {
        return token != m_Submission || m_ModelChanged;
    }

    /** adopt the new submission token WITHOUT clearing. */
    void adoptSubmission(const std::string& token) { m_Submission = token; m_ModelChanged = false; }

    /** Forgets one block's points: its child holds another model than the one they were points of. */
    void dropBlock(const int block)
    {
        m_ByBlock.erase(block);
        m_KeysByBlock.erase(block);
    }
    /** Every block's points, summed -- what a kept pool carried across. */
    std::size_t size() const
    {
        std::size_t total = 0U;
        for (std::map<int, std::vector<pf_PooledPoint> >::const_iterator it = m_ByBlock.begin();
             it != m_ByBlock.end(); ++it)
        {
            total += it->second.size();
        }
        return total;
    }

    /** Adds a distinct point, or does nothing (duplicate, or the block is full). */
    bool add(const int block, const std::string& key,
             const pfVar_ns::subprobSolutionVars& costs)
    {
        return add(block, key, costs, 0ULL);
    }

    /**
    * the same add, STAMPED with the round of this campaign the
    * point is first returned in (the campaign ordinal is the pool's own,
    * noteCampaignStart()). A duplicate keeps its FIRST stamp, which is what
    * "first returned" means.
    */
    bool add(const int block, const std::string& key,
             const pfVar_ns::subprobSolutionVars& costs,
             const unsigned long long round)
    {
        std::set<std::string>& keys = m_KeysByBlock[block];
        std::vector<pf_PooledPoint>& points = m_ByBlock[block];
        if (points.size() >= pf_PoolCapPerBlock()) return false;
        if (!keys.insert(key).second) return false;
        pf_PooledPoint entry;
        entry.costs = costs;
        entry.key = key;
        entry.firstCampaign = m_CampaignOrdinal;
        entry.firstRound = round;
        points.push_back(entry);
        m_Added++;
        return true;
    }

    /**
    * one more inner campaign of this mid began (the manager
    * calls this where it hands the pool to the campaign's app, and only with
    * warm mids in force). The ordinal is the first half of a point's stamp.
    */
    void noteCampaignStart() { m_CampaignOrdinal++; }
    unsigned long long campaignOrdinal() const { return m_CampaignOrdinal; }

    /** every block the pool holds points for, ascending. */
    std::vector<int> blocks() const
    {
        std::vector<int> out;
        for (std::map<int, std::vector<pf_PooledPoint> >::const_iterator it = m_ByBlock.begin();
             it != m_ByBlock.end(); ++it)
        {
            out.push_back(it->first);
        }
        return out;
    }

    /**
    * WHETHER THIS POINT IS IN THE POOL AT THIS MOMENT -- a const query, asked
    * by the proposal's record and nothing else.
    *
    * It asks a TEMPORAL question: a farmed proposal is pooled a few lines
    * after it is absorbed, so "is this point already available" has to be
    * asked BEFORE the add or it is a tautology. The query changes no pool
    * state and no switch's meaning; with PF_TEST_FARM_POOL_TRACE unset nothing
    * calls it.
    */
    bool holds(const int block, const std::string& key) const
    {
        const std::map<int, std::set<std::string> >::const_iterator found =
            m_KeysByBlock.find(block);
        return found != m_KeysByBlock.end() && found->second.count(key) != 0;
    }

    /** The block's points, in insertion order; empty for an unseen block. */
    const std::vector<pf_PooledPoint>& pointsFor(const int block) const
    {
        static const std::vector<pf_PooledPoint> none;
        const std::map<int, std::vector<pf_PooledPoint> >::const_iterator found =
            m_ByBlock.find(block);
        return (found == m_ByBlock.end()) ? none : found->second;
    }

    std::size_t sizeFor(const int block) const { return pointsFor(block).size(); }
    bool fullFor(const int block) const
    {
        return pointsFor(block).size() >= pf_PoolCapPerBlock();
    }

    unsigned long long added() const { return m_Added; }
    unsigned long long clears() const { return m_Cleared; }
    const std::string& submission() const { return m_Submission; }

private:
    std::map<int, std::vector<pf_PooledPoint> > m_ByBlock;
    std::map<int, std::set<std::string> > m_KeysByBlock;
    std::string m_Submission;
    bool m_ModelChanged = false;   // a module adopted since the points were banked
    unsigned long long m_Added = 0ULL;
    unsigned long long m_Cleared = 0ULL;
    unsigned long long m_CampaignOrdinal = 0ULL;
};

#endif  // PF_MID_POOL_H
