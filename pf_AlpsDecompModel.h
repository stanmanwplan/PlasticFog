//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0 AND EPL-1.0
//*****************************************
//
// pf_AlpsDecompModel.h -- PlasticFog's OWN
// AlpsDecompModel and AlpsDecompTreeNode, so DIP's two hard-coded optimality
// tolerances can be SEEN and then made EXACT without touching the vendor.
//
// WHEN THEY ARE USED. Both classes are constructed
// whenever a rule or key needs them (`pf_AlpsSubclassWanted()`,
// pf_GapTrace.h); otherwise PlasticFog constructs DIP's own classes,
// unchanged. The rules of honest mids and of the true bound need them on every run.
//
// ===========================================================================
// WHAT IS COPIED FROM THE VENDOR, AND UNDER WHAT LICENCE
// ===========================================================================
//
// `pf_AlpsDecompTreeNode::process()` below is a COPY of
// `AlpsDecompTreeNode::process()` from
//   ~/dev/vendor/coin-or/Dip/Dip/src/AlpsDecompTreeNode.cpp, lines 105-376,
// and `pf_AlpsDecompModel::fathomAllNodes()` is a COPY of
// `AlpsDecompModel::fathomAllNodes()` from
//   ~/dev/vendor/coin-or/Dip/Dip/src/AlpsDecompModel.cpp, lines 70-114.
//
// Those files are part of the DIP Solver Framework, distributed under the
// ECLIPSE PUBLIC LICENSE as part of the COIN-OR repository
// (http://www.coin-or.org); Copyright (C) 2002-2019, Lehigh University,
// Matthew Galati, Ted Ralphs; authors Matthew Galati (SAS Institute Inc.),
// Ted Ralphs and Jiadong Wang (Lehigh University). The copies carry their
// original structure and comments; every DEVIATION is marked `PlasticFog:` and is
// one of four kinds:
//
//   (1) a hard-coded tolerance replaced by a reading of a setting whose
//       DEFAULT IS DIP'S OWN VALUE;
//   (2) a record written to stdout behind `PF_TEST_GAP_TRACE`;
//   (3) the private members DIP's own classes hold that a subclass cannot
//       reach, kept here instead (`AlpsDecompModel`'s data are all private,
//       `AlpsDecompModel.h:67-96`); (4) the contract's node rules: a budget's stop, node zero's restoration, the extra primal step and the node's disposition.
//
// WHY A COPY AND NOT A HOOK. The node-level rule lives INSIDE `process()` as a
// function local (`double relTolerance = 0.0001;`
// AlpsDecompTreeNode.cpp:127), so there is nothing to override but the
// function. `process()` and `createNewTreeNode()` are overrides of
// AlpsTreeNode's pure virtuals and so are virtual;
// `AlpsDecompModel::createRoot()` and `::fathomAllNodes()` are declared
// `virtual` (AlpsDecompModel.h:150,153). `checkIncumbent()` and
// `chooseBranchingObject()` are PUBLIC members of `AlpsDecompTreeNode`
// (AlpsDecompTreeNode.h:51,62) and are NOT overridden here: the copy calls the
// base's `chooseBranchingObject()`, which writes the base's own private
// `downBranchLB_`/`upBranchUB_` vectors, and the base's `branch()` -- also not
// overridden -- reads them. So the branch path is DIP's, untouched.
//
// WHAT THE COPY DOES *NOT* CHANGE WITH NOTHING SET. With no override filed,
// `pf_NodeRelTolerance()` is 1e-4, `pf_FathomRelPercent()` is 0.01 and
// `pf_FathomAbsTolerance()` is 1e-6 -- DIP's three constants -- and
// `fathomAllNodes()` DELEGATES to the base so that `m_bestLB` is written by
// DIP's own code. Part A1's faithfulness check is the measurement of that
// claim: `b2_s2_on_o1` must reproduce 127272.49999999863 in 512 rounds and
// `b2_s2_on` 127271.5000000005 in 506, bit for bit.
//
// ===========================================================================
// THE ONE PLACE `m_bestLB` CANNOT BE WRITTEN, SAID PLAINLY
// ===========================================================================
//
// `AlpsDecompModel::m_bestLB` is PRIVATE, so this subclass cannot assign it.
// `fathomAllNodes()` therefore computes DIP's decision and MY decision from
// the same three numbers and:
//
//   * when the two agree, calls the base, whose body sets `m_bestLB` exactly
//     as DIP does, and returns the base's answer -- so the default arm is DIP;
//   * when MY rule says "do not stop" and DIP's says "stop" (only possible
//     under the exact gap rule, whose tolerance is strictly tighter), it still
//     calls the base -- which leaves `m_bestLB` at the incumbent -- and returns
//     FALSE, so ALPS keeps the pool. That leaves `m_bestLB` momentarily above
//     the true bound, and NOTHING READS IT until the campaign ends:
//     `getGlobalLB()` is its only reader in the whole of DIP and ALPS
//     (grep over both trees: AlpsDecompModel.h:238 and DecompMain.cpp:454,
//     which PlasticFog does not run), and at the end either the genuinely
//     exhausted call (no best node, where both rules agree) or
//     `solve()`'s own recompute on a non-Optimal exit corrects it. Under
//     the true-bound rule the published bound is this class's `pfTrueLB()` and
//     not `getGlobalLB()` at all.
//
// ===========================================================================
// WHAT `true_lb` IS
// ===========================================================================
//
// The minimum of: the incumbent; the bound of every node fathomed by the
// node-level gap rule; the best OPEN bound at each `fathom_all` firing; the
// bound of every `evaluated_no_branch` node below the incumbent; and the best
// open bound at a non-optimal exit. It is a LOWER bound on the campaign's own
// optimum that DIP's two rules are the only reason to doubt.

#ifndef PF_ALPS_DECOMP_MODEL_H
#define PF_ALPS_DECOMP_MODEL_H

#include "pf_Clock.h"
#include "pf_GapTrace.h"
#include "pf_DensePointCheck.h"    // the dense point check against a sender's own rows, and the infeasible-point fault
#include "pf_PointAccept.h"   // the point check at acceptance, the constraint-set view and the worst row's diagnosis
#include "pf_OracleMip.h"     // the fused MIP: its mode, seconds and gap, its result and statistics
#include "pf_ExactFallback.h"           // the exact engine's fallback, the prices at u* asked together, node 0's state and the budget-stop hook
#include "pf_PricingRules.h"     // a budget-closed node and the end of a campaign: which bound stands
#include <chrono>
#include <exception>
#include <limits>

#include <coin/AlpsDecompModel.h>
#include <coin/AlpsDecompTreeNode.h>
#include <coin/AlpsDecompNodeDesc.h>
#include <coin/AlpsKnowledgeBroker.h>
#include <coin/DecompAlgo.h>
#include <coin/DecompApp.h>
#include <coin/UtilMacrosDecomp.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

//===========================================================================//
/** The reasons a node leaves the search. One counter each. */
enum pf_GapTraceReason
{
    PF_GAP_REASON_PARENT_BOUND = 0,
    PF_GAP_REASON_GAP_RULE,
    PF_GAP_REASON_BOUND,
    PF_GAP_REASON_INFEASIBLE,
    PF_GAP_REASON_EVALUATED_NO_BRANCH,
    PF_GAP_REASON_EVAL_FATHOMED,
    PF_GAP_REASON_FATHOM_ALL,
    PF_GAP_REASON_BRANCHED,
    // pf_HonestMids.h: a node a BUDGET closed -- unprocessed, or
    // cut short at a round boundary -- with its bound recorded in true_lb.
    PF_GAP_REASON_BUDGET,
    // pf_ContractSettings.h: a node with nothing to branch on whose
    // last exact round left nothing the admission threshold can resolve.
    PF_GAP_REASON_STOP_RESOLVABLE,
    // pf_PointAccept.h: a node with no branching candidate
    // whose point PlasticFog accepted as the incumbent / refused.
    PF_GAP_REASON_POINT_ACCEPTED,
    PF_GAP_REASON_POINT_REFUSED,
    PF_GAP_REASON_COUNT
};

inline const char* pf_GapTraceReasonName(const int reason)
{
    switch (reason)
    {
    case PF_GAP_REASON_PARENT_BOUND:        return "parent_bound";
    case PF_GAP_REASON_GAP_RULE:            return "gap_rule";
    case PF_GAP_REASON_BOUND:               return "bound";
    case PF_GAP_REASON_INFEASIBLE:          return "infeasible";
    case PF_GAP_REASON_EVALUATED_NO_BRANCH: return "evaluated_no_branch";
    case PF_GAP_REASON_EVAL_FATHOMED:       return "evaluated_fathomed";
    case PF_GAP_REASON_FATHOM_ALL:          return "fathom_all";
    case PF_GAP_REASON_BRANCHED:            return "branched";
    case PF_GAP_REASON_BUDGET:              return "budget";
    case PF_GAP_REASON_STOP_RESOLVABLE:     return "stop_resolvable";
    case PF_GAP_REASON_POINT_ACCEPTED:      return "point_accepted";
    case PF_GAP_REASON_POINT_REFUSED:       return "point_refused";
    default:                                return "unknown";
    }
}

/** Seventeen significant digits, so a record can be compared bit for bit. */
inline std::string pf_GapTraceFull(const double value)
{
    char buffer[40];
    std::snprintf(buffer, sizeof(buffer), "%.17g", value);
    return std::string(buffer);
}

class pf_AlpsDecompModel;

/** DIP's current objective phase of an algorithm. DecompAlgo::m_phase has no getter; a pointer-to-member formed inside
 *  this subclass reads it on any DecompAlgo (pf_DecompApp.cpp's pf_AlgoPeek reads it the same way). Nothing is
 *  written. */
class pf_AlpsPhaseAccess : public DecompAlgo
{
public:
    static DecompPhase phaseOf(const DecompAlgo& algo)
    {
        DecompPhase DecompAlgo::* const phase = &pf_AlpsPhaseAccess::m_phase;
        return algo.*phase;
    }
};

/** The phase DIP last ran at the node it holds (DecompAlgo::m_phaseLast, which DIP writes before it changes the
 *  phase and which outlives the node's end), read the same way; nothing is written. */
class pf_AlpsLastPhaseAccess : public DecompAlgo
{
public:
    static DecompPhase lastPhaseOf(const DecompAlgo& algo)
    {
        DecompPhase DecompAlgo::* const phase = &pf_AlpsLastPhaseAccess::m_phaseLast;
        return algo.*phase;
    }
};

//===========================================================================//
/**
* pf_AlpsDecompTreeNode -- AlpsDecompTreeNode with the node-level 0.01% rule
* read from a setting and one record per fathomed or terminal node.
*/
class pf_AlpsDecompTreeNode : public AlpsDecompTreeNode
{
public:
    pf_AlpsDecompTreeNode() : AlpsDecompTreeNode() {}
    virtual ~pf_AlpsDecompTreeNode() {}

    /** return the subclass, so every child carries the copy too. */
    AlpsTreeNode* createNewTreeNode(AlpsNodeDesc*& desc) const;

    /** a COPY of AlpsDecompTreeNode::process(), DIP/EPL -- see the header. */
    int process(bool isRoot = false, bool rampUp = false);

    /** pf_PointAccept.h: diagnose, and under
     *  PF_POINT_ACCEPT judge, the recomposed point of a node with no
     *  branching candidate. 0 = no action, 1 = accepted as the incumbent,
     *  2 = refused (the node is closed with its bound recorded). */
    int pfPointCheck(AlpsDecompModel* model, DecompAlgo* algo, bool isRoot);

    /** checkIncumbent(), with a ROOT candidate's objective first
     *  recomputed from its column selection under PF_EXACT_INCUMBENT. */
    bool pfCheckIncumbentExact(AlpsDecompModel* model, pf_AlpsDecompModel* pfModel,
                               const DecompSolution* candidate);

    /** checkIncumbent(), and -- when ALPS takes the solution --
     *  PlasticFog's own record of ALPS's incumbent (the mirror), where wanted.
     *  Every checkIncumbent() this subclass makes goes through it. */
    bool pfCheckIncumbentNoted(AlpsDecompModel* model, pf_AlpsDecompModel* pfModel,
                               const DecompSolution* solution);
};

//===========================================================================//
/**
* pf_AlpsDecompModel -- AlpsDecompModel with `fathomAllNodes()`'s two
* tolerances read from settings, the TRUE bound kept before DIP's rule
* discards it, and the census the trace reports.
*/
class pf_AlpsDecompModel : public AlpsDecompModel
{
public:
    pf_AlpsDecompModel(UtilParameters& utilParam,
                       DecompAlgo* decompAlgo,
                       const bool isMid,
                       const unsigned long long serviceId,
                       const unsigned long long parentServiceId,
                       const unsigned long parentRound)
        : AlpsDecompModel(utilParam, decompAlgo),
          m_pfIsMid(isMid),
          m_pfServiceId(serviceId),
          m_pfParentServiceId(parentServiceId),
          m_pfParentRound(parentRound),
          m_pfTrueLB(ALPS_OBJ_MAX),
          m_pfIncumbentSeen(ALPS_OBJ_MAX),
          m_pfFathomAllFirings(0),
          m_pfGuardState(NULL),
          m_pfUnguarded(0),
          m_pfPointRefused(0),
          m_pfPointAccepted(0)
    {
        for (int i = 0; i < PF_GAP_REASON_COUNT; i++) m_pfReasonCount[i] = 0;
    }

    virtual ~pf_AlpsDecompModel() {}

    /** the root is a pf_AlpsDecompTreeNode. Built through the
     *  public getters, because AlpsDecompModel's own members are private. */
    virtual AlpsTreeNode* createRoot();

    /** a COPY of AlpsDecompModel::fathomAllNodes(), DIP/EPL. */
    virtual bool fathomAllNodes();

    //-----------------------------------------------------------------------//
    // The settings, by this campaign's role.
    //-----------------------------------------------------------------------//

    bool pfIsMid() const { return m_pfIsMid; }

    /** True iff the node-level rule and fathom_all are ABSOLUTE-only here. */
    bool pfExactGap() const
    {
        return pf_GapScopeCovers(pf_ExactGapScope(), m_pfIsMid);
    }

    double pfExactAbsTolerance() const { return pf_ExactAbsTolerance(m_pfIsMid); }
    /** The root's absolute stop, floored at 1e-10 x |incumbent|. */
    double pfStopTolerance(const double incumbent) const
    {
        double tol = pfExactAbsTolerance();
        if (!m_pfIsMid && pf_RootStopFloorEnabled() && incumbent < ALPS_OBJ_MAX_LESS
                && incumbent > -ALPS_OBJ_MAX_LESS)
        {
            const double floor = 1.0e-10 * std::fabs(incumbent);
            if (floor > tol) tol = floor;
        }
        return tol;
    }

    /** The node-level rule. DIP: `UtilCalculateGap(lb,ub) <= 1e-4`. */
    bool pfNodeGapStops(const double lb, const double ub, const double infinity) const
    {
        if (pfExactGap())
        {
            if (lb <= -infinity || ub >= infinity) return false;
            return (ub - lb) <= pfStopTolerance(ub);   // floored at the root
        }
        return UtilCalculateGap(lb, ub, infinity) <= pf_NodeRelTolerance();
    }

    //-----------------------------------------------------------------------//
    // The census.
    //-----------------------------------------------------------------------//

    /** One line per fathomed or terminal node, and the true-bound contribution. */
    void pfRecordNode(const int reason,
                      const long long nodeIndex,
                      const double nodeBound,
                      const double bestOpenBound,
                      const double incumbent,
                      const char* const extra,
                      const bool emit = true);

    double pfTrueLB() const { return m_pfTrueLB; }
    /** Whether, as the search stands after the node just processed, a node still open has no bound of its own. */
    void pfNoteOpenWithoutBound(const bool without) { m_pfOpenWithoutBound = without; }
    /** PF_WINDOW_BOUND: a VALID bound on the whole search, kept
     *  from an earlier round, stands for what a window's closing left absent or
     *  lower. Any valid bound is valid for good; it never rises past the incumbent.
     *  A bound above a checked incumbent by more than the stop tolerance is no
     *  closed gap but a contradiction: it is raised as the solve's error (the
     *  manager's CoinError path) and the bound held so far stands; within the
     *  tolerance the bound is the incumbent. */
    void pfRaiseTrueLBToValid(const double validBound, const double incumbent)
    {
        if (!pf_ContractValueInHand(validBound)) return;
        if (pf_ContractValueInHand(incumbent)
            && validBound - incumbent > pf_ContractStopTol() * std::max(1.0, std::fabs(incumbent)))
        {
            throw CoinError("lower bound " + pf_GapTraceFull(validBound)
                                + " exceeds feasible upper bound " + pf_GapTraceFull(incumbent),
                            "pfRaiseTrueLBToValid", "pf_AlpsDecompModel");
        }
        double bound = validBound;
        if (incumbent < bound) bound = incumbent;
        if (bound > m_pfTrueLB || m_pfTrueLB >= ALPS_OBJ_MAX_LESS) m_pfTrueLB = bound;
    }

    //-----------------------------------------------------------------------//
    // pf_HonestMids.h: the app's per-round guard state, handed
    // over by DecompAuto(); null on every run with every part C switch unset.
    //-----------------------------------------------------------------------//
    void pfSetGuardState(const pf_GuardState* state) { m_pfGuardState = state; }
    const pf_GuardState* pfGuardState() const { return m_pfGuardState; }
    /** An UNGUARDED decision (C2): counted, and its valid bound enters true_lb. */
    void pfNoteUnguarded(const double validBound)
    {
        m_pfUnguarded++;
        // A decision with NO valid bound behind it (-infinity) leaves the true
        // bound with nothing to stand on: it becomes -infinity, i.e. absent.
        if (validBound <= -ALPS_OBJ_MAX_LESS) m_pfTrueLB = -ALPS_OBJ_MAX;
        else pfLowerTrueLB(validBound);
    }
    long pfUnguarded() const { return m_pfUnguarded; }
    /** points PlasticFog refused at a node with no branching candidate. */
    void pfNotePointRefused() { m_pfPointRefused++; }
    long pfPointRefused() const { return m_pfPointRefused; }
    /** THE ACCEPTED POINTS: points PlasticFog's rule ACCEPTED (checkIncumbent()). */
    void pfNotePointAccepted() { m_pfPointAccepted++; }
    long pfPointAccepted() const { return m_pfPointAccepted; }
    /** the BEST point PlasticFog's rule accepted, kept HERE
     *  when checkIncumbent() takes it. DIP's own getXhatIPBest() (which
     *  AlpsDecompModel::getBestSolution() forwards to) never holds such a point,
     *  and ALPS's knowledge broker cannot be read after the search: DIP's
     *  AlpsDecompModel::solve() keeps it as a LOCAL (AlpsDecompModel.cpp:147),
     *  so the model's broker pointer dangles once solve() returns, and a read
     *  through it would hang the root. */
    void pfNoteAcceptedSolution(const int n, const double* x, const double value)
    {
        if (x == NULL || n <= 0) return;
        if (m_pfAcceptedX.empty() || value < m_pfAcceptedValue)
        {
            m_pfAcceptedX.assign(x, x + n);
            m_pfAcceptedValue = value;
        }
    }
    const std::vector<double>& pfAcceptedX() const { return m_pfAcceptedX; }
    double pfAcceptedValue() const { return m_pfAcceptedValue; }

    //-----------------------------------------------------------------------//
    // PF_EXACT_INCUMBENT (a rule), pf_ContractSettings.h: PlasticFog's
    // OWN record of the incumbent ALPS holds -- its point and value, kept at
    // the ROOT every time ALPS accepts a solution -- and the counts of mode
    // 2's two rules. Nothing is kept with mode 2 unset.
    //-----------------------------------------------------------------------//
    bool pfMirrorWanted() const
    {
        // the root's point-checked incumbent is read from it too.
        return !m_pfIsMid && (pf_ExactIncumbentMode() == 2 || pf_ErrorBoundEnabled() || pf_ContractWindowBound());
    }

    //-----------------------------------------------------------------------//
    // PF_ERROR_BOUND, pf_ContractSettings.h: THE RUNNING VALID
    // BOUND -- the true_lb arithmetic over closed and open nodes -- and the
    // best point-checked incumbent, refreshed through pfRunningUpdate() at the
    // end of every root pricing round. The node in process is recorded at the
    // start of process(): its index and its inherited bound (none at the root).
    //-----------------------------------------------------------------------//
    void pfSetCurrentNode(const long long index, const double inheritedBound)
    {
        m_pfCurNode = index;
        m_pfCurInherited = inheritedBound;
    }
    inline void pfRunningUpdate(pf_ErrorBoundState& state);
    void pfNoteMirror(const int n, const double* x, const double value)
    {
        if (x == NULL || n <= 0) return;
        if (m_pfMirrorX.empty() || value < m_pfMirrorValue)
        {
            m_pfMirrorX.assign(x, x + n);
            m_pfMirrorValue = value;
        }
    }
    const std::vector<double>& pfMirrorX() const { return m_pfMirrorX; }
    double pfMirrorValue() const { return m_pfMirrorValue; }
    void pfNoteExactWithinNoise() { m_pfExactWithinNoise++; }
    void pfNoteExactReplaced(const bool dipRecordReplaced)
    {
        m_pfExactReplaced++;
        if (dipRecordReplaced) m_pfDipRecordReplaced++;
    }
    long pfExactReplaced() const { return m_pfExactReplaced; }
    long pfExactWithinNoise() const { return m_pfExactWithinNoise; }
    long pfDipRecordReplaced() const { return m_pfDipRecordReplaced; }
    bool pfBudgetHit() const { return m_pfGuardState != NULL && m_pfGuardState->budgetHit; }
    /** a lost remote child ENDED this campaign (pf_ContractSettings.h). */
    bool pfLostEnd() const { return m_pfGuardState != NULL && m_pfGuardState->lostEnd; }
    /** the column invariant, checked before an incumbent is
     *  accepted; a no-op (0) until pfSetGuardState() hands it the guard's state. */
    long pfColumnScan(const char* where) const
    {
        return (m_pfGuardState != NULL && m_pfGuardState->columnScan)
            ? m_pfGuardState->columnScan(where) : 0L;
    }

    /** The line per campaign; called once, after solve() returns. */
    void pfRecordCampaignEnd(const int alpsStatus, const double incumbent);

    /** The tolerance in force, for A3's diagnostic. */
    std::string pfToleranceName() const
    {
        std::ostringstream text;
        if (pfExactGap())
        {
            text << "absolute=" << pf_GapTraceFull(pfExactAbsTolerance()) << ",relative=none";
        }
        else
        {
            text << "node_relative=" << pf_GapTraceFull(pf_NodeRelTolerance())
                 << ",fathom_relative_pct=" << pf_GapTraceFull(pf_FathomRelPercent())
                 << ",fathom_absolute=" << pf_GapTraceFull(pf_FathomAbsTolerance());
        }
        return text.str();
    }

    void pfWriteIdentity(std::ostream& os) const
    {
        os << " service=" << m_pfServiceId
           << " role=" << (m_pfIsMid ? "mid" : "root")
           << " campaign=" << m_pfParentServiceId << ':' << m_pfParentRound;
    }

private:
    const bool               m_pfIsMid;
    const unsigned long long m_pfServiceId;
    const unsigned long long m_pfParentServiceId;
    const unsigned long      m_pfParentRound;

    /** AlpsDecompModel::m_bestLB is private, so the TRUE bound
     *  lives here instead and PlasticFog reads this one. */
    double m_pfTrueLB;
    bool   m_pfOpenWithoutBound = false;   // an open node carries no bound (pfNoteOpenWithoutBound)
    double m_pfIncumbentSeen;
    int    m_pfFathomAllFirings;
    int    m_pfReasonCount[PF_GAP_REASON_COUNT];
    const pf_GuardState* m_pfGuardState;
    long   m_pfUnguarded;
    long   m_pfPointRefused;
    long   m_pfPointAccepted;                 // the accepted points' count
    std::vector<double> m_pfAcceptedX;        // the best accepted point
    double m_pfAcceptedValue = ALPS_OBJ_MAX;  // ... and its value
    std::vector<double> m_pfMirrorX;          // ALPS's incumbent, PlasticFog's record
    double m_pfMirrorValue = ALPS_OBJ_MAX;    // ... and its value
    long   m_pfExactReplaced = 0;             // mode 2 replaced (beyond noise)
    long   m_pfExactWithinNoise = 0;          // ... kept DIP's value (within noise)
    long   m_pfDipRecordReplaced = 0;         // ... and replaced DIP's own record
    long long m_pfCurNode = -1;               // the node in process
    double m_pfCurInherited = -ALPS_OBJ_MAX;  // ... and its inherited bound

    void pfLowerTrueLB(const double candidate)
    {
        if (candidate > -ALPS_OBJ_MAX && candidate < m_pfTrueLB) m_pfTrueLB = candidate;
    }
};

//===========================================================================//
// pf_AlpsDecompModel
//===========================================================================//

inline AlpsTreeNode* pf_AlpsDecompModel::createRoot()
{
    //--- PlasticFog: AlpsDecompModel::createRoot() (DIP/EPL, AlpsDecompModel.cpp:43-67)
    //--- with `new AlpsDecompTreeNode()` replaced by the subclass. The two
    //--- CoinAsserts are kept; the model's own `m_decompAlgo` is private here,
    //--- so the algorithm comes from the public getter.
    DecompAlgo* const decompAlgo = getDecompAlgo();
    CoinAssert(decompAlgo);
    pf_AlpsDecompTreeNode* const root = new pf_AlpsDecompTreeNode();
    assert(root);
    const DecompSubModel& modelCore = decompAlgo->getModelCore();
    CoinAssert(modelCore.getModel()->getColLB());
    CoinAssert(modelCore.getModel()->getColUB());
    AlpsDecompNodeDesc* const desc
        = new AlpsDecompNodeDesc(this,
                                 modelCore.getModel()->getColLB(),
                                 modelCore.getModel()->getColUB());
    assert(desc);
    root->setDesc(desc);
    return root;
}

inline bool pf_AlpsDecompModel::fathomAllNodes()
{
    //=======================================================================//
    // a COPY of AlpsDecompModel::fathomAllNodes()
    // (DIP/EPL, AlpsDecompModel.cpp:70-114). The two tolerances are read from
    // settings whose defaults are DIP's own, and the best OPEN node's bound is
    // RECORDED before DIP's rule discards it.
    //=======================================================================//
    double feasBound   = ALPS_OBJ_MAX;
    double relBound    = ALPS_OBJ_MAX;
    double gapVal      = ALPS_OBJ_MAX;
    double currAbsGap_ = ALPS_OBJ_MAX;
    double currRelGap_ = ALPS_OBJ_MAX;
    AlpsTreeNode* bestNode = NULL;
    DecompAlgo* const decompAlgo = getDecompAlgo();
    const double infinity = decompAlgo->getInfinity();
    // Compute gap
    feasBound = broker_->getIncumbentValue();
    bestNode  = broker_->getBestNode();

    if (bestNode)
    {
        relBound = bestNode->getQuality();
        // DIP writes m_bestLB = relBound here; it is private, so the
        // base's own body does that when it is called below.
    }

    if (relBound > ALPS_OBJ_MAX_LESS)
    {
        currAbsGap_ = currRelGap_ = 0.0;
    }
    else if (feasBound < ALPS_OBJ_MAX_LESS)
    {
        gapVal      = ALPS_MAX(0, feasBound - relBound);
        currAbsGap_ = ALPS_MAX(0, gapVal);
        currRelGap_ = 100.0 * UtilCalculateGap(relBound, feasBound, infinity);
    }

    // DIP's `double optimalAbsGap_ = 1.0e-6;` and
    // `double optimalRelGap_ = 0.01;//0.01%`, both marked `//TODO: make
    // option`, read from settings that default to exactly those values.
    const double optimalAbsGap_ = pf_FathomAbsTolerance();
    const double optimalRelGap_ = pf_FathomRelPercent();

    bool mine = false;
    if (pfExactGap())
    {
        // PlasticFog (1), the EXACT arm: an ABSOLUTE tolerance only. The
        // no-best-node case stays a stop, because an empty pool IS exhaustion
        // and not a tolerance.
        mine = (relBound > ALPS_OBJ_MAX_LESS)
            || (currAbsGap_ <= pfStopTolerance(feasBound));   // floored at the root
    }
    else
    {
        mine = (currAbsGap_ <= optimalAbsGap_ + ALPS_ZERO)
            || (currRelGap_ <= optimalRelGap_ + ALPS_ZERO);
    }

    if (mine && bestNode != NULL)
    {
        // The number DIP is about to throw away.
        m_pfFathomAllFirings++;
        pfRecordNode(PF_GAP_REASON_FATHOM_ALL,
                     static_cast<long long>(bestNode->getIndex()),
                     relBound, relBound, feasBound, "");
    }

    // DIP's own body, so m_bestLB is written by DIP's own code. Its answer is
    // DIP's decision; mine overrides it only where mine is tighter.
    const bool dips = AlpsDecompModel::fathomAllNodes();
    (void)dips;
    return mine;
}

inline void pf_AlpsDecompModel::pfRecordNode(const int reason,
                                             const long long nodeIndex,
                                             const double nodeBound,
                                             const double bestOpenBound,
                                             const double incumbent,
                                             const char* const extra,
                                             const bool emit)
{
    if (reason >= 0 && reason < PF_GAP_REASON_COUNT) m_pfReasonCount[reason]++;

    if (incumbent < m_pfIncumbentSeen) m_pfIncumbentSeen = incumbent;

    //--- THE TRUE BOUND. Only the contributions part A1 names.
    if (reason == PF_GAP_REASON_GAP_RULE)
    {
        pfLowerTrueLB(nodeBound);
    }
    else if (reason == PF_GAP_REASON_FATHOM_ALL)
    {
        pfLowerTrueLB(bestOpenBound);
    }
    else if (reason == PF_GAP_REASON_POINT_REFUSED)
    {
        // a node whose point nobody could accept is NOT solved;
        // closing it keeps its bound in the true bound (absent if it had none).
        if (nodeBound <= -ALPS_OBJ_MAX_LESS) m_pfTrueLB = -ALPS_OBJ_MAX;
        else pfLowerTrueLB(nodeBound);
    }
    else if (reason == PF_GAP_REASON_POINT_ACCEPTED)
    {
        // solved by its own point; a bound below that point (a DW
        // gap left open) still bounds what the node could hold.
        if (nodeBound < incumbent) pfLowerTrueLB(nodeBound);
    }
    else if (reason == PF_GAP_REASON_STOP_RESOLVABLE)
    {
        // the node stopped with its own valid bound; what it
        // hides (at most blocks x RedCostEpsilon) stays in the true bound.
        pfLowerTrueLB(nodeBound);
    }
    else if (reason == PF_GAP_REASON_BUDGET)
    {
        // a node a budget closed is a subtree NOBODY explored;
        // its own (inherited or last valid) bound is all that can be said of
        // it, so the true bound may not exceed it -- and a node with NO valid
        // bound (-infinity: a root cut short before any exact round) leaves
        // the true bound with nothing to stand on (-infinity, i.e. absent).
        if (nodeBound <= -ALPS_OBJ_MAX_LESS) m_pfTrueLB = -ALPS_OBJ_MAX;
        else pfLowerTrueLB(nodeBound);
    }
    else if (reason == PF_GAP_REASON_EVALUATED_NO_BRANCH
             || reason == PF_GAP_REASON_EVAL_FATHOMED)
    {
        // `evaluated_fathomed` contributes exactly as
        // `evaluated_no_branch` does, which is the conservative reading. Its DW
        // gap is closed, so its own bound IS its subtree's optimum -- and if
        // that bound is BELOW the incumbent then fathoming it has lost
        // something, which is precisely what the true bound must show.
        if (nodeBound < incumbent) pfLowerTrueLB(nodeBound);
    }

    if (!emit || !pf_GapTraceEnabled()) return;

    DecompAlgo* const decompAlgo = getDecompAlgo();
    const double infinity = decompAlgo->getInfinity();
    const double relGap = UtilCalculateGap(nodeBound, incumbent, infinity);
    const double absGap = (nodeBound > -ALPS_OBJ_MAX_LESS && incumbent < ALPS_OBJ_MAX_LESS)
        ? (incumbent - nodeBound) : ALPS_OBJ_MAX;

    std::ostringstream line;
    line << "PF_TEST_GAP_TRACE event=node";
    pfWriteIdentity(line);
    line << " node=" << nodeIndex
         << " reason=" << pf_GapTraceReasonName(reason)
         << " node_bound=" << pf_GapTraceFull(nodeBound)
         << " best_open_bound=" << pf_GapTraceFull(bestOpenBound)
         << " incumbent=" << pf_GapTraceFull(incumbent)
         << " rel_gap=" << pf_GapTraceFull(relGap)
         << " abs_gap=" << pf_GapTraceFull(absGap)
         << " exact_gap=" << (pfExactGap() ? 1 : 0);
    if (extra != NULL && *extra != '\0') line << ' ' << extra;
    line << '\n';
    std::cout << line.str();
}

inline void pf_AlpsDecompModel::pfRecordCampaignEnd(const int alpsStatus,
                                                    const double incumbent)
{
    //--- "the best open bound at any non-optimal exit": on a non-Optimal exit
    //--- AlpsDecompModel::solve() has just recomputed m_bestLB from the best
    //--- node (AlpsDecompModel.cpp:163-173), so getGlobalLB() IS that bound.
    //--- On an Optimal exit it may be the overwritten incumbent, and is not used.
    //--- An open node with no bound of its own leaves nothing to say. The incumbent is an upper bound on the
    //--- optimum and so on any valid bound: it lowers a bound that is there, and is never the bound itself where
    //--- the search did not finish and recorded none (pf_PricingRules.h).
    //--- A search whose bound is withheld (a child's model moved after nodes had been closed) has none, and the
    //--- closing of those nodes is a decision nothing valid stands behind: it is counted with the unguarded ones.
    const bool pfWithheld = (m_pfGuardState != NULL && m_pfGuardState->searchBoundWithheld);
    if (pfWithheld) m_pfUnguarded++;
    m_pfTrueLB = pf_TrueBoundAtEnd(m_pfTrueLB, alpsStatus == AlpsExitStatusOptimal, getGlobalLB(), m_pfOpenWithoutBound,
                                   incumbent, -ALPS_OBJ_MAX, ALPS_OBJ_MAX_LESS, pfWithheld);

    if (!pf_GapTraceEnabled()) return;

    const double trueLB = m_pfTrueLB;
    const double hidden = (incumbent < ALPS_OBJ_MAX_LESS && trueLB < ALPS_OBJ_MAX_LESS)
        ? (incumbent - trueLB) : 0.0;
    const double threshold = pf_ImprovingThreshold();

    std::ostringstream line;
    line << "PF_TEST_GAP_TRACE event=campaign_end";
    pfWriteIdentity(line);
    line << " alps_status=" << alpsStatus
         << " incumbent=" << pf_GapTraceFull(incumbent)
         << " true_lb=" << pf_GapTraceFull(trueLB)
         << " hidden=" << pf_GapTraceFull(hidden)
         << " alps_global_lb=" << pf_GapTraceFull(getGlobalLB())
         << " nodes_processed=" << getNumNodesProcessed()
         << " fathom_all_firings=" << m_pfFathomAllFirings
         << " tolerance=" << pfToleranceName()
         << " exact_gap=" << (pfExactGap() ? 1 : 0)
         << " exact_node=" << (pf_GapScopeCovers(pf_ExactNodeScope(), m_pfIsMid) ? 1 : 0);
    for (int i = 0; i < PF_GAP_REASON_COUNT; i++)
    {
        line << ' ' << pf_GapTraceReasonName(i) << '=' << m_pfReasonCount[i];
    }
    // the campaign's unguarded decisions and its budget, when a
    // part C switch is on (both zero otherwise and not printed).
    if (pf_HonestAny() || pfBudgetHit())
    {
        line << " unguarded=" << m_pfUnguarded
             << " budget_hit=" << (pfBudgetHit() ? 1 : 0);
    }
    if (m_pfIsMid)
    {
        line << " improving_threshold=" << pf_GapTraceFull(threshold)
             << " hidden_exceeds_threshold=" << ((hidden > threshold) ? 1 : 0);
    }
    line << '\n';
    std::cout << line.str();
    std::cout.flush();
}

//===========================================================================//
// pf_AlpsDecompModel::pfRunningUpdate() -- see pf_ContractSettings.h
//===========================================================================//
inline void pf_AlpsDecompModel::pfRunningUpdate(pf_ErrorBoundState& state)
{
    DecompAlgo* const algo = getDecompAlgo();
    //--- THE RUNNING VALID BOUND: what true_lb would be were the campaign
    //--- ended at this point. Closed nodes: their recorded bounds (true_lb so far;
    //--- a node closed by bound lies at or above the incumbent, which is
    //--- included). Open nodes: the best quality in ALPS's pool. The node in
    //--- process: its inherited bound, or DIP's own bound for it if higher
    //--- (the bound recorded for a node a budget cuts short).
    const double incumbent = broker_->getIncumbentValue();
    const AlpsTreeNode* const bestOpen = broker_->getBestNode();
    double bestOpenBound = (bestOpen != NULL) ? bestOpen->getQuality() : ALPS_OBJ_MAX;
    // pf_CandidateLedger.h: the node in process can be the pool's best, carrying the quality ALPS
    // started it at (-infinity at the root); it is read below as the node in process, not as an open one.
    // but being the pool's best says only that the OTHER open nodes lie at or above the quality it started
    // at, not at or above what DIP has since raised its own bound to: that quality stays in the minimum. (Without
    // it the kept bound rose above open nodes: b_mipa60_hard16 published 108088 with a feasible 108026 on record.)
    if (pf_ContractWindowBound() && bestOpen != NULL
            && static_cast<long long>(bestOpen->getIndex()) == m_pfCurNode) {
        const double startedAt = bestOpen->getQuality();
        bestOpenBound = (startedAt > -ALPS_OBJ_MAX_LESS) ? startedAt : ALPS_OBJ_MAX;
    }
    double inProcess = m_pfCurInherited;
    // DIP's own bound for the node counts only in phase II or the cut phase: in phase I it bounds the phase-I
    // objective, not the original one, and the node's inherited bound stands (the phase read as DIP holds it).
    const DecompPhase phase = (algo != NULL) ? pf_AlpsPhaseAccess::phaseOf(*algo) : PHASE_UNKNOWN;
    if (algo != NULL && static_cast<long long>(algo->getNodeIndex()) == m_pfCurNode
            && (phase == PHASE_PRICE2 || phase == PHASE_CUT)) {
        const double own = algo->getObjBestBoundLB();
        if (own > inProcess) inProcess = own;
    }
    double bound = m_pfTrueLB;
    if (incumbent < bound) bound = incumbent;
    if (bestOpenBound < bound) bound = bestOpenBound;
    if (inProcess < bound) bound = inProcess;
    state.boundTrueLB = m_pfTrueLB;
    state.boundBestOpen = bestOpenBound;
    state.boundCurrentNode = inProcess;
    state.boundIncumbent = incumbent;
    state.boundNode = m_pfCurNode;
    state.boundValid = (bound > -ALPS_OBJ_MAX_LESS && bound < ALPS_OBJ_MAX_LESS)
        && !(m_pfGuardState != NULL && m_pfGuardState->searchBoundWithheld);   // a withheld search has no running bound
    state.bound = bound;

    //--- THE BEST POINT-CHECKED INCUMBENT: ALPS's incumbent (PlasticFog's
    //--- record of it), put through PlasticFog's point check over the root's
    //--- core rows once, when it changes; kept if it passes.
    if (m_pfMirrorX.empty() || !(m_pfMirrorValue < state.lastCheckedValue)) return;
    state.lastCheckedValue = m_pfMirrorValue;
    state.pointChecks++;
    const DecompConstraintSet* const core = (algo != NULL) ? algo->getModelCore().getModel() : NULL;
    pf_PointVerdict verdict;
    if (core == NULL || core->getNumCols() != static_cast<int>(m_pfMirrorX.size())) {
        verdict.ok = false;
        verdict.reason = "core_model_unreadable";
    } else {
        const pf_ConstraintSetView view(core, core->getNumCols(), algo->getInfinity());
        if (!view.usable()) { verdict.ok = false; verdict.reason = "core_model_unreadable"; }
        else verdict = pf_VerifyDensePoint(view, &m_pfMirrorX[0]);
    }
    state.lastCheckReason = verdict.ok ? std::string("passed") : verdict.reason;
    if (!verdict.ok) { state.pointCheckFailures++; return; }
    if (state.haveIncumbent && !(m_pfMirrorValue < state.incumbentValue)) return;
    state.haveIncumbent = true;
    state.incumbentValue = m_pfMirrorValue;
    state.incumbentRound = state.boundRound;
    state.incumbentNamed.clear();
    const std::vector<std::string>& names = getColNames();
    for (std::size_t c = 0; c < m_pfMirrorX.size() && c < names.size(); c++) {
        if (UtilIsZero(m_pfMirrorX[c])) continue;   // the published primal's own rule (1e-8)
        state.incumbentNamed.push_back(std::make_pair(names[c], m_pfMirrorX[c]));
    }
}

//===========================================================================//
// pf_AlpsDecompTreeNode
//===========================================================================//

inline AlpsTreeNode*
pf_AlpsDecompTreeNode::createNewTreeNode(AlpsNodeDesc*& desc) const
{
    //--- PlasticFog: AlpsDecompTreeNode::createNewTreeNode() (DIP/EPL,
    //--- AlpsDecompTreeNode.cpp:36-53) with the subclass constructed instead,
    //--- so every child of a traced node is traced too. `desc_` is protected
    //--- in AlpsTreeNode; the public setDesc() does the same assignment.
    pf_AlpsDecompTreeNode* const node = new pf_AlpsDecompTreeNode();
    node->setDesc(desc);
    return node;
}

inline int pf_AlpsDecompTreeNode::process(bool isRoot, bool rampUp)
{
    //=======================================================================//
    // a COPY of AlpsDecompTreeNode::process()
    // (DIP/EPL, AlpsDecompTreeNode.cpp:105-376). Deviations marked `PlasticFog:`.
    //=======================================================================//
    AlpsDecompNodeDesc* desc
        = dynamic_cast<AlpsDecompNodeDesc*>(desc_);
    AlpsDecompModel*     model
        = dynamic_cast<AlpsDecompModel*>(desc->getModel());
    AlpsDecompParam&     param      = model->getParam();
    DecompAlgo*          decompAlgo = model->getDecompAlgo();
    CoinAssertDebug(desc && model);
    // the settings and the census live on the subclass.
    pf_AlpsDecompModel* const pfModel = dynamic_cast<pf_AlpsDecompModel*>(model);
    const std::string m_classTag("ALPSTN");
    UtilPrintFuncBegin(&std::cout, m_classTag,
                       "process()", param.msgLevel, 3);
    UTIL_DEBUG(param.msgLevel, 3,
               {
                   std::ostringstream pf_record;
                   pf_record.copyfmt(std::cout);
                   pf_record << "Start process of node: " << getIndex()
                   << " (parent = " << getParentIndex() << ")" << std::endl;
                   std::cout << pf_record.str();
                   std::cout.flush();
               }
              );
    (void)rampUp;   // DIP's own signature does not use it either.
    int            status       = AlpsReturnStatusOk;
    bool           doFathom     = false;
    DecompStatus   decompStatus = STAT_FEASIBLE;
    // DIP's `double relTolerance = 0.0001; //0.01% means optimal
    // (make param)` becomes a setting whose default is that number, consulted
    // through pfModel->pfNodeGapStops() so the EXACT arm can drop the relative
    // clause entirely. Kept as a local too, for the log line below.
    double         relTolerance = pf_NodeRelTolerance();
    double         gap;
    //---
    //--- check if this can be fathomed based on parent by objective cutoff
    //---
    double currentUB       = getKnowledgeBroker()->getIncumbentValue();
    double parentObjValue  = getQuality();
    double primalTolerance = 1.0e-6;
    double globalLB        = -decompAlgo->getInfinity();
    double globalUB        =  decompAlgo->getInfinity();
    double thisQuality;
    AlpsTreeNode*         bestNode  = NULL;
    const double*         lbs       = desc->lowerBounds_;
    const double*         ubs       = desc->upperBounds_;
    const DecompApp*      app       = decompAlgo->getDecompApp();
    DecompConstraintSet* modelCore = decompAlgo->getModelCore().getModel();
    const int             n_cols    = modelCore->getNumCols();
    // the record's own locals, declared with the rest so that the
    // gotos below jump over no initialization.
    int    pfReason       = -1;
    double pfNodeBound    = parentObjValue;
    double pfBestOpen     = -decompAlgo->getInfinity();
    bool   pfHaveBestOpen = false;
    // the budget's and the guard's own locals, declared here for
    // the same reason (the gotos jump over no initialization).
    bool   pfBudgetUnprocessed = false;
    bool   pfBudgetCut         = false;
    double pfBudgetBound       = parentObjValue;
    bool   pfEvalRecord        = false;
    bool   pfStopResolvable    = false;
    int    pfPointVerdict      = 0;
    bool   pfProcessedHere     = false;   // processNode() ran for this node in this call
    double pfCloseMaster       = 0.0;     // the master's value and the node's own bound as it returned
    double pfCloseBound        = 0.0;
    // the node in process, for the root's running valid bound --
    // its index and inherited bound (none at the root: ALPS starts it at
    // +infinity and resets it to -infinity below).
    if (pfModel != NULL) {
        pfModel->pfSetCurrentNode(static_cast<long long>(getIndex()),
                                  isRoot ? -ALPS_OBJ_MAX : parentObjValue);
    }
    //TODO: cutoffIncrement (currentUB-cutoffIncrement)

    /** \todo get primalTolerance from parameter */
    // The root holds no bound yet (its quality starts at the search's maximum and is reset below): it is priced
    // before it is tested against anything.
    if (pf_ParentBoundFathoms(isRoot, parentObjValue, primalTolerance, currentUB)) {
        doFathom = true;
        pfReason = PF_GAP_REASON_PARENT_BOUND;   // PlasticFog (2)
        UTIL_DEBUG(param.msgLevel, 3,
                   {
                       std::ostringstream pf_record;
                       pf_record.copyfmt(std::cout);
                       pf_record << "Fathom since parentObjValue="
                       << std::setw(10) << UtilDblToStr(parentObjValue)
                       << " currentUB = " << std::setw(10) << UtilDblToStr(currentUB) << std::endl;
                       std::cout << pf_record.str();
                       std::cout.copyfmt(pf_record);
                       std::cout.flush();
                   }
                  );
        goto TERM_PROCESS;
    }

    //=======================================================================//
    // A BUDGET HAS ENDED THIS CAMPAIGN, so this node is closed
    // UNPROCESSED with its inherited bound recorded in true_lb (reason
    // `budget`). ALPS then drains its pool one such node at a time, and the
    // campaign ends with every unexplored subtree's bound in true_lb.
    //=======================================================================//
    // a LOST remote child ended the campaign (its abort flag is
    // up): the node is closed the same way, unprocessed, its bound recorded.
    if (pfModel != NULL && (pfModel->pfBudgetHit() || pfModel->pfLostEnd())) {
        doFathom = true;
        pfReason = PF_GAP_REASON_BUDGET;
        pfBudgetUnprocessed = true;
        goto TERM_PROCESS;
    }

    //---
    //--- the destructor initializes quality_ = infinity
    //---   we really want -infinity
    //---
    if (isRoot) {
        quality_ = -ALPS_OBJ_MAX;
    }

    //---
    //--- reset user-currentUB (if none given, this will have no effect)
    //---
    decompAlgo->setObjBoundIP(decompAlgo->getCutoffUB());

    if (!isRoot) {
        //---
        //--- set the master column bounds (for this node in tree)
        //---
        UTIL_MSG(param.msgLevel, 3,
                 int              c;
                 double           diffLB;
                 double           diffUB;
                 std::vector<double>& colLBCore = modelCore->colLB;
                 std::vector<double>& colUBCore = modelCore->colUB;

        for (c = 0; c < n_cols; c++) {
        diffLB = lbs[c] - colLBCore[c];
            diffUB = ubs[c] - colUBCore[c];

            if (!UtilIsZero(diffLB) || !UtilIsZero(diffUB)) {
                {
                    std::ostringstream pf_record;
                    pf_record.copyfmt(std::cout);
                    pf_record << "bound-diffs c: " << c << " -> ";
                    app->printOriginalColumn(c, &pf_record);
                    pf_record << "\t(lb,ub): (" << colLBCore[c] << ","
                    << colUBCore[c] << ")\t->\t(" << lbs[c]
                    << "," << ubs[c] << ")" << std::endl;
                    std::cout << pf_record.str();
                    std::cout.flush();
                }
            }
        }
                );
        decompAlgo->setMasterBounds(lbs, ubs);
        decompAlgo->setSubProbBounds(lbs, ubs);
    } else {
        //---
        //--- check to see if we got lucky in generating init vars
        //---
        if (decompAlgo->getXhatIPBest()) {
            // the invariant, before ALPS accepts a NEW incumbent.
            if (pfModel != NULL
                    && decompAlgo->getXhatIPBest()->getQuality() < getKnowledgeBroker()->getIncumbentValue()) {
                (void)pfModel->pfColumnScan("incumbent");
            }
            pfCheckIncumbentExact(model, pfModel, decompAlgo->getXhatIPBest());
        }

        //---
        //--- In root node, set all branching rows to "free" by relaxing
        //---   lb and ub.
        //---
        if (decompAlgo->getAlgo() == PRICE_AND_CUT) {
            int      c;
            double* lbsInf = new double[n_cols];
            double* ubsInf = new double[n_cols];

            for (c = 0; c < n_cols; c++) {
                lbsInf[c] = -decompAlgo->getInfinity();
                ubsInf[c] =  decompAlgo->getInfinity();
            }

            decompAlgo->setMasterBounds(lbsInf, ubsInf);
            UTIL_DELARR(lbsInf);
            UTIL_DELARR(ubsInf);
            //actually, don't need to do this - these should already be set
            decompAlgo->setSubProbBounds(lbs, ubs);
        }
    }

    //---
    //--- update the currentUB value for decomp algo
    //---
    currentUB = getKnowledgeBroker()->getIncumbentValue();
    decompAlgo->setObjBoundIP(currentUB);//??
    gap      = decompAlgo->getInfinity();
    globalUB = getKnowledgeBroker()->getIncumbentValue();

    if (!isRoot) {
        bestNode = getKnowledgeBroker()->getBestNode();
        globalLB = bestNode->getQuality();
        pfBestOpen     = globalLB;   // PlasticFog (2)
        pfHaveBestOpen = true;       // PlasticFog (2)
        //---
        //--- if the overall gap is tight enough, fathom whatever is left
        //---
        //TODO: cutoffIncrement (currentUB-cutoffIncrement)
        gap = UtilCalculateGap(globalLB, globalUB, decompAlgo->getInfinity());

        // DIP's `if (gap <= relTolerance)`, with the rule itself
        // moved onto the model so the EXACT arm can make it absolute-only.
        if (pfModel != NULL
                ? pfModel->pfNodeGapStops(globalLB, globalUB, decompAlgo->getInfinity())
                : (gap <= relTolerance)) {
            doFathom = true;
            pfReason = PF_GAP_REASON_GAP_RULE;   // PlasticFog (2)
            UTIL_MSG(param.msgLevel, 3,
                     {
                         std::ostringstream pf_record;
                         pf_record.copyfmt(std::cout);
                         pf_record << "Fathom Node " << getIndex() << " since globalLB= "
                         << std::setw(10) << UtilDblToStr(globalLB)
                         << " globalUB = "  << std::setw(10) << UtilDblToStr(globalUB)
                         << " gap = "     << std::setw(10) << UtilDblToStr(gap) << std::endl;
                         std::cout << pf_record.str();
                         std::cout.copyfmt(pf_record);
                         std::cout.flush();
                     }
                    );
            goto TERM_PROCESS;
        }
    }

    //---
    //--- solve the bounding problem (DecompAlgo)
    //---
    // PF_TEST_POINT_TRACE: a DIP exception from the node is
    // DIAGNOSED here and re-thrown unchanged.
    if (pf_PointDiagOn() && pfModel != NULL && pfModel->pfGuardState() != NULL
            && pfModel->pfGuardState()->throwDiag) {
        try {
            decompStatus = decompAlgo->processNode(this, globalLB, globalUB);
        } catch (CoinError& ex) {
            std::ostringstream td;
            td << "PF_TEST_POINT_TRACE event=throw";
            pfModel->pfWriteIdentity(td);
            td << " node=" << getIndex()
               << " method=" << ex.className() << "::" << ex.methodName()
               << " message=\"" << ex.message() << "\" "
               << pfModel->pfGuardState()->throwDiag(ex.methodName().c_str()) << '\n';
            std::cout << td.str();
            std::cout.flush();
            throw;
        }
    } else {
        decompStatus = decompAlgo->processNode(this, globalLB, globalUB);
    }
    // pf_WindowBound.h: read here, before anything below moves DIP's node statistics.
    pfProcessedHere = true;
    pfCloseMaster   = decompAlgo->getMasterObjValue();
    pfCloseBound    = decompAlgo->getObjBestBoundLB();
    //=======================================================================//
    // pf_ExactFallback.h, pf.oracle.root_exact=node0: THE EXACT ROOT CONFINED TO NODE 0. processNode() has returned for
    // node 0 for the first time in this campaign: the two knobs the root's exact close filed for the root's algorithm (the tail-off
    // disabled, the gap limit at 1e-12) are returned to what they would have been without the filing, through DIP's own
    // mutable parameter accessor, so every node after this one prices as it did before A3. Only where A3 filed (a root).
    //=======================================================================//
    if (getIndex() == 0 && pf_RootExactNode0()) {
        pf_RootExactNode0State& node0 = pf_RootExactNode0StateRef();
        if (node0.filed && !node0.returned) {
            DecompParam& decompParam = decompAlgo->getMutableParam();
            const int    tailBefore = decompParam.TailoffLength;
            const double gapBefore  = decompParam.MasterGapLimit;
            const bool   lpCore     = (decompAlgo->getModelCore().getModel() != NULL
                                       && decompAlgo->getModelCore().getModel()->integerVars.size() == 0);
            decompParam.TailoffLength  = node0.tailoffLength;
            decompParam.MasterGapLimit = lpCore ? 1.0e-8 : node0.masterGapLimit;   // DIP's own rule at an LP core (DecompAlgo.cpp:1627-1630)
            node0.returned = true;
            node0.returns++;
            std::ostringstream ex;
            ex.precision(17);
            ex << "PF_ROOT_EXACT event=node0_end exact_scope=node0 node=" << getIndex()
               << " returned TailoffLength=" << decompParam.TailoffLength << " (was " << tailBefore << ")"
               << " MasterGapLimit=" << decompParam.MasterGapLimit << " (was " << gapBefore << ")"
               << " master=" << pfCloseMaster << " node_bound=" << pfCloseBound
               << " price_calls=" << decompAlgo->getPriceCallsTotal()
               << " incumbent=" << ((decompAlgo->getXhatIPBest() != NULL) ? decompAlgo->getXhatIPBest()->getQuality() : std::numeric_limits<double>::quiet_NaN())
               << " lp_core=" << (lpCore ? 1 : 0) << " returns_so_far=" << node0.returns << '\n';
            std::cout << ex.str();
            std::cout.flush();
        }
    }

    //=======================================================================//
    // pf_ExactFallback.h, PF_TEST_BUDGET_STOP_PRIMAL=1: THE PRIMAL STEP AT THE BUDGET STOP. The root's budget has stopped
    // node 0 and the node holds no incumbent: DIP's own node-end primal step (DecompAlgoPC::solveMasterAsMIP(), which
    // phaseDone() skips when the node stopped on time) runs once on the master as it stands, through DecompAlgo's public
    // virtual. A point it accepts went through APPisUserFeasible() -- PlasticFog's candidate door -- and is read just below
    // exactly as a point processNode() found. Never at a mid, never past node 0, never where a point is in hand.
    //=======================================================================//
    if (getIndex() == 0 && pf_BudgetStopPrimal() && pf_BudgetStopPrimalStateRef().root
            && pf_BudgetStopPrimalStateRef().steps == 0UL
            && pfModel != NULL && (pfModel->pfBudgetHit() || pf_BudgetStopPrimalNode0()) && decompAlgo->getXhatIPBest() == NULL
            && decompStatus != STAT_INFEASIBLE) {
        pf_BudgetStopPrimalStateRef().steps++;
        const pf_RawClock::time_point a6t0 = pf_RawClock::now();
        std::string a6why = "ran";
        try {
            static_cast<DecompAlgo*>(decompAlgo)->solveMasterAsMIP();
        } catch (CoinError& ex) {
            a6why = std::string("coin_error:") + ex.methodName();
        } catch (std::exception& ex) {
            a6why = std::string("exception:") + ex.what();
        }
        const DecompSolution* const a6best = decompAlgo->getXhatIPBest();
        std::ostringstream a6;
        a6.precision(17);
        a6 << "PF_TEST_BUDGET_STOP_PRIMAL event=step node=" << getIndex()
           << " trigger=" << (pfModel->pfBudgetHit() ? "budget_stop" : "node0_end_no_incumbent") << " why=" << a6why
           << " stop_criteria=" << DecompAlgoStopStr[decompAlgo->getStopCriteria()]
           << " ms=" << std::chrono::duration<double, std::milli>(pf_RawClock::now() - a6t0).count()
           << " found=" << (a6best != NULL ? 1 : 0)
           << " value=" << (a6best != NULL ? a6best->getQuality() : std::numeric_limits<double>::quiet_NaN())
           << " master=" << pfCloseMaster << " node_bound=" << pfCloseBound
           << " price_calls=" << decompAlgo->getPriceCallsTotal() << '\n';
        std::cout << a6.str();
        std::cout.flush();
    }

    //---
    //--- during processNode, did we find any IP feasible points?
    //---
    if (decompAlgo->getXhatIPBest()) {
        // the invariant, before ALPS accepts a NEW incumbent.
        if (pfModel != NULL
                && decompAlgo->getXhatIPBest()->getQuality() < getKnowledgeBroker()->getIncumbentValue()) {
            (void)pfModel->pfColumnScan("incumbent");
        }
        if (pfCheckIncumbentExact(model, pfModel, decompAlgo->getXhatIPBest())) {
            decompStatus = STAT_IP_FEASIBLE;
        }

        //---
        //--- update the local currentUB value and the decomp global UB
        //---
        currentUB = getKnowledgeBroker()->getIncumbentValue();
        decompAlgo->setObjBoundIP(currentUB);
    }

    switch (decompStatus) {
    case STAT_FEASIBLE:
    case STAT_IP_FEASIBLE:
        //---
        //--- the relaxation is feasible
        //---   if the new bound is > current currentUB, fathom
        //---   else                                , branch
        //---
        // DIP's own bound for the node counts unless DIP stopped the node on its time limit while still in phase I:
        // such a node holds a bound on the phase-I objective, not the original one, and keeps the bound it came with
        // (none at the root). A node that left phase I, or that DIP ended otherwise, keeps DIP's bound -- the
        // product's own filings (a dual step's L(u*), a fused MIP's bound) can set it during phase I.
        thisQuality = (pf_AlpsLastPhaseAccess::lastPhaseOf(*decompAlgo) == PHASE_PRICE1
                       && decompAlgo->getStopCriteria() == DecompStopTime)
            ? quality_ : decompAlgo->getObjBestBoundLB();           //LB (min)
        currentUB      = getKnowledgeBroker()->getIncumbentValue(); //UB (min)

        if (thisQuality > quality_) {
            quality_ = thisQuality;
        }

        //watch tolerance here... if quality is close enough, fathom it
        gap = UtilCalculateGap(thisQuality, currentUB, decompAlgo->getInfinity());

        //if(gap <= relTolerance){
        if (quality_ >= currentUB) {
            doFathom = true;
            pfReason = PF_GAP_REASON_BOUND;   // PlasticFog (2)
            UTIL_DEBUG(param.msgLevel, 3,
                       {
                           std::ostringstream pf_record;
                           pf_record.copyfmt(std::cout);
                           pf_record << "Fathom since thisQuality= "
                           << std::setw(10) << UtilDblToStr(thisQuality)
                           << " quality_= " << std::setw(10) << UtilDblToStr(quality_)
                           << " currentUB = "  << std::setw(10) << UtilDblToStr(currentUB)
                           << " gap = "     << std::setw(10) << UtilDblToStr(gap) << std::endl;
                           std::cout << pf_record.str();
                           std::cout.copyfmt(pf_record);
                           std::cout.flush();
                       }
                      );
        }

        UTIL_MSG(param.msgLevel, 3,
                 {
                     std::ostringstream pf_record;
                     pf_record.copyfmt(std::cout);
                     pf_record << "Node " << getIndex()
                     << " quality " << UtilDblToStr(quality_)
                     << " currentUB "  << UtilDblToStr(currentUB)
                     << " doFathom " << doFathom << std::endl;
                     std::cout << pf_record.str();
                     std::cout.flush();
                 }
                );
        break;
    case STAT_INFEASIBLE:
        //---
        //--- the relaxation is infeasible, fathom
        //---
        thisQuality = -ALPS_OBJ_MAX;
        doFathom    = true;
        pfReason    = PF_GAP_REASON_INFEASIBLE;   // PlasticFog (2)
        UTIL_MSG(param.msgLevel, 3,
                 std::cout << "Fathom since node infeasible\n";
                );
        break;
    default:
        assert(0);
    }

    //=======================================================================//
    // pf_OracleMip.h: a round-0 proof ended this node: solved by its own
    // point, and a bound below that point (filed, its source recorded) stays in true_lb.
    //=======================================================================//
    if (pfModel != NULL && pfModel->pfGuardState() != NULL
            && pfModel->pfGuardState()->roundZeroNode == static_cast<long long>(getIndex())
            && (decompStatus == STAT_FEASIBLE || decompStatus == STAT_IP_FEASIBLE)) {
        doFathom = true;
        pfReason = PF_GAP_REASON_POINT_ACCEPTED;
    }

    //=======================================================================//
    // THE BUDGET ENDED THIS NODE'S PRICING at a round boundary
    // (the app stops asking once it is reached). Whatever DIP concluded from
    // the rounds that followed -- even phase I's "no vars were found" -- is not
    // a conclusion: the node is closed with the best VALID bound it has (its
    // parent's, or its own last valid one if higher), recorded in true_lb.
    //=======================================================================//
    if (pfModel != NULL && (pfModel->pfBudgetHit() || pfModel->pfLostEnd())) {   // or lost
        pfBudgetCut = true;
        doFathom = true;
        pfReason = PF_GAP_REASON_BUDGET;
        // The ROOT has no inherited bound: ALPS starts its quality at +infinity
        // ("the destructor initializes quality_ = infinity", above), so only its
        // own valid LB may stand for it.
        // ... raised by the search's own bound only where the node's last pricing round is in phase II: in phase I
        // that bound is a bound on the phase-I objective (pf_PricingRules.h).
        pfBudgetBound = pf_BudgetCloseBound(
            isRoot, -ALPS_OBJ_MAX, parentObjValue,
            (decompStatus == STAT_FEASIBLE || decompStatus == STAT_IP_FEASIBLE),
            !(pfModel->pfGuardState() != NULL && pfModel->pfGuardState()->lastRoundPhase1),
            decompAlgo->getObjBestBoundLB());
    }

    //TODO: control by decomp log level?
    UTIL_MSG(param.msgLevel, 3,
             {
                 std::ostringstream pf_record;
                 pf_record.copyfmt(std::cout);
                 pf_record << "Node " << getIndex()
                 << " bestQuality "  << UtilDblToStr(quality_)
                 << " bestFeasible " << UtilDblToStr(currentUB) << std::endl;
                 std::cout << pf_record.str();
                 std::cout.flush();
             }
            );
TERM_PROCESS:
    //STOP: if do fathom when node limit hit, then it gives wrong LB
    //---
    //--- for nodeLimit == 0, we do not want it to look for
    //---   branching candidates since in some cases we stop due to
    //---   gap without a branching candidate and do not want to have to
    //---   return (since we are not evaluating any more nodes anyway)
    //--- so, we fake it by acting like a branching candidate was found
    //---
    decompAlgo->postProcessNode(decompStatus);

    if (param.nodeLimit == 0) {
        setStatus(AlpsNodeStatusPregnant);
    } else if (doFathom) { // || param.nodeLimit == 0){
        setStatus(AlpsNodeStatusFathomed);
    } else {
        // NOT overridden. AlpsDecompTreeNode::chooseBranchingObject()
        // writes the BASE's private downBranchLB_/upBranchUB_ vectors, which
        // the BASE's branch() -- also not overridden -- reads back.
        status = chooseBranchingObject(model);
        if (getStatus() == AlpsNodeStatusPregnant){
            decompAlgo->postProcessBranch(decompStatus);
        }
        //===============================================================//
        // pf_PointAccept.h: A NODE WITH NOTHING TO BRANCH
        // ON. The diagnosis records which of DIP's own tests refuses its
        // recomposed point; under the point check at admission a point PlasticFog's
        // own check passes becomes the incumbent (and solves the node where its pricing ended there), and
        // a point it refuses closes the node with its bound recorded --
        // ahead of every stop rule below (the resolvable stop and the
        // eval-fathom), which would otherwise close the node with its point
        // unread.
        //===============================================================//
        else if ((pf_PointDiagEnabled() || pf_PointAcceptEnabled())
                 && getStatus() == AlpsNodeStatusEvaluated
                 && (decompStatus == STAT_FEASIBLE || decompStatus == STAT_IP_FEASIBLE)
                 && pfModel != NULL
                 && (pfPointVerdict = pfPointCheck(model, decompAlgo, isRoot)) != 0
                 // an accepted point solves the node only where its pricing ended there; else the point is the
                 // incumbent and the node is left to the rules below
                 && (pfPointVerdict != 1
                     || pf_AcceptedPointClosesNode(
                            decompAlgo->getStopCriteria() == DecompStopTime,
                            pfModel->pfGuardState() != NULL
                                && pfModel->pfGuardState()->lastRoundNode == static_cast<long long>(getIndex()),
                            pfModel->pfGuardState() != NULL && pfModel->pfGuardState()->lastRoundPhase1))) {
            setStatus(AlpsNodeStatusFathomed);
            pfReason = (pfPointVerdict == 1) ? PF_GAP_REASON_POINT_ACCEPTED
                                             : PF_GAP_REASON_POINT_REFUSED;
            if (pfPointVerdict == 2) pfModel->pfNotePointRefused();
            else if (pfPointVerdict == 1) pfModel->pfNotePointAccepted();   // counted among the accepted points
        }
        // PF_STOP_TOL: the node's pricing ended within the tolerance of its valid bound and it has
        // nothing to branch on: closed as the resolvable stop closes one, its bound in true_lb.
        else if (pf_OracleStopTolEnabled() && pfModel != NULL && pfModel->pfGuardState() != NULL
                 && getStatus() == AlpsNodeStatusEvaluated
                 && (decompStatus == STAT_FEASIBLE || decompStatus == STAT_IP_FEASIBLE)
                 && pfModel->pfGuardState()->stopTolNode == static_cast<long long>(getIndex())) {
            setStatus(AlpsNodeStatusFathomed);
            pfReason = PF_GAP_REASON_STOP_RESOLVABLE;
            pfStopResolvable = true;
        }
        //===============================================================//
        // PF_STOP_RESOLVABLE (a rule), pf_ContractSettings.h: the
        // node's LAST round (at this node) is EXACT and every block's best
        // column priced in (-RedCostEpsilon, 0]: nothing the admission
        // threshold lets in could move the master, so the node may stop. Its
        // bound enters true_lb; the record below names the gap.
        //===============================================================//
        else if (pf_StopResolvableEnabled()
                 && pfModel != NULL && pfModel->pfGuardState() != NULL
                 // a campaign answering a re-ask does not take this stop, unless its own child
                 // answered inexact and that child's bound is taken (rule ii, one level down)
                 && (!pfModel->pfGuardState()->exactClosure || pfModel->pfGuardState()->c1BoundTaken)
                 && getStatus() == AlpsNodeStatusEvaluated
                 && (decompStatus == STAT_FEASIBLE || decompStatus == STAT_IP_FEASIBLE)
                 && pfModel->pfGuardState()->c1Node == static_cast<long long>(getIndex())
                 && pfModel->pfGuardState()->c1Exact
                 && pfModel->pfGuardState()->c1Resolvable) {
            setStatus(AlpsNodeStatusFathomed);
            pfReason = PF_GAP_REASON_STOP_RESOLVABLE;
            pfStopResolvable = true;
        }
        //===============================================================//
        // PF_EVAL_FATHOM (a rule), pf_ContractSettings.h.
        // The eval-fathom WITH the guard's record. A node with nothing to
        // branch on that DIP stopped on its gap -- fully priced out -- is
        // fathomed instead of re-queued forever; the record below decides
        // whether the closing hides anything (an UNGUARDED decision, its
        // valid bound into true_lb) or is within the fathom tolerance.
        //===============================================================//
        //---------------------------------------------------------------
        // "Fully priced out" is the
        // GUARD's own record -- the node's LAST pricing round (at this node),
        // after every re-ask, had NO improving column -- and not DIP's stop
        // criterion: DIP never resets m_stopCriteria (DecompAlgo.cpp sets it
        // at ten sites, never clears it), so a node's value can be a
        // stale one from an earlier node (C-T1's livelocked node 104 carried
        // 3, phase I's `infeasible`, while evaluated feasible).
        //---------------------------------------------------------------
        else if (pf_EvalFathomRecordEnabled()
                 && pfModel != NULL && pfModel->pfGuardState() != NULL
                 && getStatus() == AlpsNodeStatusEvaluated
                 && (decompStatus == STAT_FEASIBLE || decompStatus == STAT_IP_FEASIBLE)
                 && pfModel->pfGuardState()->lastRoundNode == static_cast<long long>(getIndex())
                 && !pfModel->pfGuardState()->lastRoundPhase1
                 && !pfModel->pfGuardState()->lastRoundImproving) {
            setStatus(AlpsNodeStatusFathomed);
            pfReason = PF_GAP_REASON_EVAL_FATHOMED;
            pfEvalRecord = true;
        }
        //===============================================================//
        // UNDER THE TEST HOOK PF_TEST_EVAL_FATHOM=1: DIP's own
        // open question, answered. See pf_EvalFathomEnabled() in
        // pf_GapTrace.h for the comment it answers and the 999 records
        // that say its hypothesis holds.
        //
        // THE GUARD IS THE WHOLE SOUNDNESS ARGUMENT. The node is fathomed
        // only when its own DW gap REALLY IS closed -- DIP stopped it on the
        // gap (`DecompStopGap`) and `getNodeLPGap()` is within the fathom
        // tolerance -- so a node that still had pricing to do is never
        // discarded. An `Evaluated` node that does not meet that test is
        // left exactly as DIP leaves it, and its record says so.
        //===============================================================//
        else if (pf_EvalFathomEnabled()
                 && getStatus() == AlpsNodeStatusEvaluated
                 && (decompStatus == STAT_FEASIBLE || decompStatus == STAT_IP_FEASIBLE)
                 && decompAlgo->getStopCriteria() == DecompStopGap
                 && decompAlgo->getNodeLPGap() <= pf_FathomAbsTolerance()) {
            setStatus(AlpsNodeStatusFathomed);
            pfReason = PF_GAP_REASON_EVAL_FATHOMED;
        }
    }

    //=======================================================================//
    // pf_WindowBound.h; PF_TERMINAL_CLAIM (a rule), extended: THE NODE'S CLOSE. A node processed here that is
    // fathomed or pregnant (about to branch, or a capped campaign's last node; not re-queued as Evaluated) has closed: the app re-examines the terminal claims it counted
    // at this node's rounds against the node's own bound as it stands, and retracts those the bound settles.
    //=======================================================================//
    if (pfProcessedHere && pfModel != NULL && pfModel->pfGuardState() != NULL
            && pfModel->pfGuardState()->nodeClose && getStatus() != AlpsNodeStatusEvaluated) {
        pfModel->pfGuardState()->nodeClose(
            static_cast<long long>(getIndex()),
            (decompStatus == STAT_FEASIBLE || decompStatus == STAT_IP_FEASIBLE),
            pfCloseMaster, pfCloseBound,
            (getStatus() == AlpsNodeStatusFathomed) ? "fathomed"
                : (getStatus() == AlpsNodeStatusPregnant) ? "pregnant" : "other");
    }

    //=======================================================================//
    // THE RECORD, one line per fathomed or terminal node.
    //
    // A node that ends Evaluated is the `evaluated_no_branch` case: DIP could
    // not find a branching candidate (AlpsDecompTreeNode::chooseBranchingObject,
    // AlpsDecompTreeNode.cpp:391-393) and ALPS puts it BACK in the node pool
    // (AlpsSubTree.cpp:1356-1361), where the gap rule or fathom_all can discard
    // it with its bound unexplored. A Pregnant node is counted and not traced:
    // it is neither fathomed nor terminal.
    //=======================================================================//
    if (pfModel != NULL) {
        // What the nodes still open can hold, as the search stands after this node: one with no bound of its own
        // (the root before any exact round, a child of such a node) is a subtree nobody has bounded.
        {
            const AlpsTreeNode* const stillOpen = getKnowledgeBroker()->getBestNode();
            pfModel->pfNoteOpenWithoutBound(
                (stillOpen != NULL && stillOpen->getQuality() <= -ALPS_OBJ_MAX_LESS)
                || (getStatus() != AlpsNodeStatusFathomed && quality_ <= -ALPS_OBJ_MAX_LESS));
        }
        if (pfReason < 0) {
            pfReason = (getStatus() == AlpsNodeStatusEvaluated)
                ? PF_GAP_REASON_EVALUATED_NO_BRANCH
                : PF_GAP_REASON_BRANCHED;
        }
        if (pfReason != PF_GAP_REASON_BRANCHED) {
            if (!pfHaveBestOpen) {
                const AlpsTreeNode* const open = getKnowledgeBroker()->getBestNode();
                pfBestOpen = (open != NULL) ? open->getQuality() : ALPS_OBJ_MAX;
            }
            pfNodeBound = quality_;
            if (pfReason == PF_GAP_REASON_GAP_RULE
                    || pfReason == PF_GAP_REASON_PARENT_BOUND
                    || pfBudgetUnprocessed) {
                // Neither is processed, so the node's own bound is the one it
                // inherited: DIP's `parentObjValue`, not `quality_` (which is
                // still ALPS_OBJ_MAX at an unprocessed non-root node).
                pfNodeBound = parentObjValue;
            } else if (pfBudgetCut) {
                pfNodeBound = pfBudgetBound;
            }
            //===============================================================//
            // PF_INEXACT_GUARD (a rule): AN UNGUARDED DECISION.
            //
            // The node is being CLOSED and its own last pricing round -- the
            // round whose answer DIP read -- stayed INEXACT after every re-ask
            // (pf_GuardState, written by the app at the end of each round).
            // Phase I's "if no vars were found, we are really infeasible"
            // (DecompAlgo.cpp:4126-4146) is a theorem only over EXACT pricing,
            // so an `infeasible` close from such a round is unguarded; so is a
            // close by bound while the node's own bound is below the incumbent.
            // Branching is never unguarded (a branch partitions the node), and
            // a budget close records its bound already. The decision is NOT
            // reversed: it is recorded, its valid bound (the node's inherited
            // one, or its own if higher) enters true_lb, and the campaign's
            // count makes a mid reply `inner_truncated` and a root not publish
            // `proven`.
            //===============================================================//
            //===============================================================//
            // THE RECORD of an eval-fathom. Its valid bound is
            // the node's inherited one, or its own if higher (none at the
            // root); it HIDES something when it lies below the incumbent by
            // more than the fathom tolerance in force here (or there is no
            // incumbent). Such a closing is an UNGUARDED decision: counted,
            // its bound into true_lb -- so a mid replies `inner_truncated`
            // (C1) and a root does not publish `proven` (C2).
            //===============================================================//
            if (pfStopResolvable) {
                // THE STOP AND ITS GAP, every one.
                const pf_GuardState* const gs = pfModel->pfGuardState();
                const double incumbentNow = getKnowledgeBroker()->getIncumbentValue();
                const bool haveInc = incumbentNow < ALPS_OBJ_MAX_LESS;
                std::ostringstream sr;
                sr << "PF_STOP_RESOLVABLE event=stop";
                pfModel->pfWriteIdentity(sr);
                sr << " node=" << getIndex()
                   << " round=" << gs->c1Round
                   << " node_bound=" << pf_GapTraceFull(quality_)
                   << " incumbent=" << pf_GapTraceFull(incumbentNow)
                   << " gap_abs=" << pf_GapTraceFull(haveInc ? incumbentNow - quality_ : ALPS_OBJ_MAX)
                   << " gap_rel=" << pf_GapTraceFull(haveInc ? UtilCalculateGap(quality_, incumbentNow, decompAlgo->getInfinity()) : 1.0)
                   << " blocks=" << gs->c1Blocks
                   << " eps=" << pf_GapTraceFull(gs->c1Eps)
                   << " max_gap=" << pf_GapTraceFull(gs->c1Blocks * gs->c1Eps)
                   << " min_rc_sum=" << pf_GapTraceFull(gs->c1MinRcSum)
                   << " worst_rc=" << pf_GapTraceFull(gs->c1WorstRc)
                   << " node_lp_gap=" << pf_GapTraceFull(decompAlgo->getNodeLPGap())
                   << " is_root=" << (isRoot ? 1 : 0) << '\n';
                std::cout << sr.str();
                std::cout.flush();
            }
            if (pfEvalRecord) {
                const double incumbentNow = getKnowledgeBroker()->getIncumbentValue();
                double validBound = isRoot ? -ALPS_OBJ_MAX : parentObjValue;
                if (quality_ > validBound) validBound = quality_;
                const double tol = pfModel->pfExactGap() ? pfModel->pfExactAbsTolerance()
                                                         : pf_FathomAbsTolerance();
                const bool hides = !(incumbentNow < ALPS_OBJ_MAX_LESS && validBound >= incumbentNow - tol);
                if (hides) pfModel->pfNoteUnguarded(validBound);
                std::ostringstream er;
                er << "PF_EVAL_FATHOM event=" << (hides ? "unguarded" : "within_tolerance");
                pfModel->pfWriteIdentity(er);
                er << " node=" << getIndex()
                   << " valid_bound=" << pf_GapTraceFull(validBound)
                   << " incumbent=" << pf_GapTraceFull(incumbentNow)
                   << " hidden=" << pf_GapTraceFull((incumbentNow < ALPS_OBJ_MAX_LESS && validBound > -ALPS_OBJ_MAX_LESS)
                                                        ? incumbentNow - validBound : ALPS_OBJ_MAX)
                   << " tolerance=" << pf_GapTraceFull(tol)
                   << " node_lp_gap=" << pf_GapTraceFull(decompAlgo->getNodeLPGap())
                   << " is_root=" << (isRoot ? 1 : 0) << '\n';
                std::cout << er.str();
                std::cout.flush();
            }
            if (pf_InexactGuardEnabled() && pfModel->pfGuardState() != NULL
                    && !pfBudgetUnprocessed && !pfBudgetCut && !pfEvalRecord   // B3 recorded it
                    && !pfStopResolvable                                       // C1's stop is exact
                    && getStatus() == AlpsNodeStatusFathomed) {
                const pf_GuardState* const gs = pfModel->pfGuardState();
                const double incumbentNow = getKnowledgeBroker()->getIncumbentValue();
                const bool lastRoundHere = (gs->lastRoundNode == static_cast<long long>(getIndex()));
                const bool closedBelow =
                    (pfReason == PF_GAP_REASON_INFEASIBLE)
                    || ((pfReason == PF_GAP_REASON_BOUND || pfReason == PF_GAP_REASON_EVAL_FATHOMED)
                        && quality_ < incumbentNow - pf_FathomAbsTolerance());
                // an infeasibility the phase-I bound from the replies' lower endpoints still proves is guarded
                const bool infeasibilityHolds = pf_InexactInfeasibilityHolds(
                    pfReason == PF_GAP_REASON_INFEASIBLE, gs->lastRoundPhase1, gs->lastPhase1Bound,
                    decompAlgo->getParam().PhaseIObjTol);
                if (lastRoundHere && !gs->lastRoundExact && closedBelow && infeasibilityHolds) {
                    std::ostringstream gd;
                    gd << "PF_INEXACT_GUARD event=infeasibility_holds";
                    pfModel->pfWriteIdentity(gd);
                    gd << " node=" << getIndex() << " round=" << gs->lastRound
                       << " phase1_bound=" << pf_GapTraceFull(gs->lastPhase1Bound)
                       << " phase1_tol=" << pf_GapTraceFull(decompAlgo->getParam().PhaseIObjTol)
                       << " inexact_blocks=" << (gs->lastInexactBlocks.empty() ? std::string("-") : gs->lastInexactBlocks)
                       << " is_root=" << (isRoot ? 1 : 0) << '\n';
                    std::cout << gd.str();
                    std::cout.flush();
                }
                if (lastRoundHere && !gs->lastRoundExact && closedBelow && !infeasibilityHolds) {
                    // the root inherits no bound (its quality starts at +infinity)
                    double validBound = isRoot ? -ALPS_OBJ_MAX : parentObjValue;
                    if (pfReason != PF_GAP_REASON_INFEASIBLE && quality_ > validBound) {
                        validBound = quality_;
                    }
                    pfModel->pfNoteUnguarded(validBound);
                    std::ostringstream ug;
                    ug << "PF_INEXACT_GUARD event=unguarded";
                    pfModel->pfWriteIdentity(ug);
                    ug << " node=" << getIndex()
                       << " reason=" << pf_GapTraceReasonName(pfReason)
                       << " phase=" << (gs->lastRoundPhase1 ? 1 : 2)
                       << " round=" << gs->lastRound
                       << " inexact_blocks=" << (gs->lastInexactBlocks.empty()
                                                     ? std::string("-") : gs->lastInexactBlocks)
                       << " valid_bound=" << pf_GapTraceFull(validBound)
                       << " node_quality=" << pf_GapTraceFull(quality_)
                       << " incumbent=" << pf_GapTraceFull(incumbentNow)
                       << " is_root=" << (isRoot ? 1 : 0) << '\n';
                    std::cout << ug.str();
                    std::cout.flush();
                }
            }
            // `infeasible` names its source: DIP's compact-LP fathom
            // (DecompAlgoPC::phaseInit(), DecompAlgoPC.cpp:105-110) exists only
            // when InitCompactSolve is on, because m_auxSI is created only then
            // (DecompAlgo.cpp:370-373) and DIP's default is 0
            // (DecompParam.h:652). Otherwise an infeasible node is phase I's.
            std::ostringstream extra;
            extra << "stop_criteria=" << decompAlgo->getStopCriteria()
                  << " init_compact_solve=" << decompAlgo->getParam().InitCompactSolve
                  << " node_lp_gap=" << pf_GapTraceFull(decompAlgo->getNodeLPGap())
                  << " is_root=" << (isRoot ? 1 : 0);
            if (pfReason == PF_GAP_REASON_INFEASIBLE) {
                extra << " infeasible_src="
                      << ((decompAlgo->getParam().InitCompactSolve != 0)
                              ? "compact_lp_or_phase1" : "phase1");
            }
            pfModel->pfRecordNode(pfReason,
                                  static_cast<long long>(getIndex()),
                                  pfNodeBound,
                                  pfBestOpen,
                                  getKnowledgeBroker()->getIncumbentValue(),
                                  extra.str().c_str());
            //===============================================================//
            // PlasticFog (2), THE SECOND LINE: THE BRANCH BOUNDS IN FORCE AT A NODE
            // THE SEARCH IS ABOUT TO LOSE.
            //
            // WHY IT IS NEEDED AND WHY NOTHING ELSE CARRIES IT. A node
            // fathomed `infeasible` takes `thisQuality = -ALPS_OBJ_MAX`
            // (AlpsDecompTreeNode.cpp:327), so it leaves NO trace in any
            // bound: after the fact there is no way to tell a valid
            // infeasibility from an invalid one. The branch trace records
            // the rows in force at a node's FIRST pricing round and only one
            // of them; what decides whether a fathom is sound is the WHOLE
            // set of bounds in force when it happened, because that set is
            // exactly the restriction whose feasibility DIP is asserting.
            //
            // With these, `tools/fathomproof.py` can translate each fathomed
            // node's restriction into the MONOLITH twin -- the exposure tables
            // decode `MLAM$<mid>$<tag>` to a leaf's plan binary with no solver
            // and no tolerance -- and ask cbc AND highs what that restriction's
            // optimum is. A node declared infeasible whose restriction is
            // feasible, and worth 127271.5, is an INVALID FATHOM proved rather
            // than inferred.
            //
            // Only the columns whose bounds DIFFER from the core model's are
            // written, which is DIP's own `bound-diffs` set at msgLevel 3
            // (AlpsDecompTreeNode.cpp:175-196), so a node at depth d writes d
            // of them and the root writes none.
            //===============================================================//
            if (pf_GapTraceEnabled()) {
                const std::vector<std::string>& pfNames = modelCore->getColNames();
                std::vector<double>& pfCoreLB = modelCore->colLB;
                std::vector<double>& pfCoreUB = modelCore->colUB;
                std::ostringstream bounds;
                int pfFixed = 0;
                for (int c = 0; c < n_cols && lbs != NULL && ubs != NULL; c++) {
                    if (static_cast<size_t>(c) >= pfCoreLB.size()
                            || static_cast<size_t>(c) >= pfCoreUB.size()) break;
                    if (UtilIsZero(lbs[c] - pfCoreLB[c])
                            && UtilIsZero(ubs[c] - pfCoreUB[c])) continue;
                    if (pfFixed) bounds << ',';
                    std::ostringstream fallback;
                    fallback << "col" << c;
                    bounds << (static_cast<size_t>(c) < pfNames.size()
                                   ? pfNames[static_cast<size_t>(c)]
                                   : fallback.str())
                           << ':' << pf_GapTraceFull(lbs[c])
                           << ':' << pf_GapTraceFull(ubs[c]);
                    pfFixed++;
                    if (pfFixed >= 600) break;
                }
                std::ostringstream line;
                line << "PF_TEST_GAP_TRACE event=node_bounds";
                pfModel->pfWriteIdentity(line);
                line << " node=" << getIndex()
                     << " reason=" << pf_GapTraceReasonName(pfReason)
                     << " fixed_count=" << pfFixed
                     << " fixed=" << bounds.str() << '\n';
                std::cout << line.str();
            }
        } else {
            // COUNTED, NOT TRACED: a Pregnant node is neither fathomed nor
            // terminal, and this pass's runs branch tens of thousands of them.
            pfModel->pfRecordNode(PF_GAP_REASON_BRANCHED,
                                  static_cast<long long>(getIndex()),
                                  quality_, pfBestOpen,
                                  getKnowledgeBroker()->getIncumbentValue(),
                                  NULL, false);
        }
    }

    UtilPrintFuncEnd(&std::cout, m_classTag,
                     "process()", param.msgLevel, 3);
    return status;
}

//===========================================================================//
// pf_AlpsDecompTreeNode::pfCheckIncumbentExact()
//===========================================================================//
inline bool pf_AlpsDecompTreeNode::pfCheckIncumbentExact(AlpsDecompModel* model,
                                                         pf_AlpsDecompModel* pfModel,
                                                         const DecompSolution* candidate)
{
    if (candidate == NULL) return false;
    //=======================================================================//
    // PF_POINT_ACCEPT (a rule), pf_CandidateLedger.h: nothing reaches ALPS
    // unchecked. Every DIP site consulted the check through APPisUserFeasible(),
    // so this is the memo's answer; a candidate that reached here some other way
    // is checked here. A refused one is not handed over. Where DIP's point failed
    // and the one-column selection's exact point passed, the exact point is what
    // ALPS gets and what DIP's record becomes (mode 2's public-assignment route).
    //=======================================================================//
    if (pf_ContractPointCheck() && pfModel != NULL && pfModel->pfGuardState() != NULL
            && pfModel->pfGuardState()->candidateCheck
            && candidate->getQuality() < getKnowledgeBroker()->getIncumbentValue()) {
        const pf_CandidateInfo& info = pfModel->pfGuardState()->candidateCheck(
            candidate->getValues(), candidate->getSize(), "handover");
        if (!info.ok) return false;
        if (info.useExact && static_cast<int>(info.exactX.size()) == candidate->getSize()) {
            DecompSolution exactPoint(candidate->getSize(), &info.exactX[0], info.value);
            const bool added = pfCheckIncumbentNoted(model, pfModel, &exactPoint);
            DecompAlgo* const pfA1Algo = model->getDecompAlgo();
            const DecompSolution* const pfA1Record = (pfA1Algo != NULL) ? pfA1Algo->getXhatIPBest() : NULL;
            bool pfA1Replaced = false;
            if (pfA1Algo != NULL && pfA1Record != NULL) {
                const std::vector<DecompSolution*>& pfA1List = pfA1Algo->getXhatIPFeas();
                for (std::size_t k = 0; k < pfA1List.size(); k++) {
                    if (pfA1List[k] != pfA1Record) continue;
                    *pfA1List[k] = exactPoint;
                    pfA1Replaced = true;
                    break;
                }
            }
            if (added) pfModel->pfNoteAcceptedSolution(candidate->getSize(), &info.exactX[0], info.value);
            std::ostringstream a1;
            a1 << "PF_POINT_ACCEPT event=exact_point_handed";
            pfModel->pfWriteIdentity(a1);
            a1 << " node=" << getIndex() << " value=" << pf_GapTraceFull(info.value)
               << " alps_accepted=" << (added ? 1 : 0) << " dip_record_replaced=" << (pfA1Replaced ? 1 : 0) << '\n';
            std::cout << a1.str();
            return added;
        }
    }
    // THE DIAGNOSIS (ii): with the diagnosis on and C3 off, the recomputation is
    // RECORDED and the candidate handed over as DIP formed it.
    if (pf_PointDiagOn() && !pf_ExactIncumbentEnabled() && pfModel != NULL && !pfModel->pfIsMid()
            && pfModel->pfGuardState() != NULL && pfModel->pfGuardState()->exactIncumbent
            && candidate->getQuality() < getKnowledgeBroker()->getIncumbentValue()) {
        double exact = 0.0;
        std::vector<double> exactX;
        std::string detail;
        const bool ok = pfModel->pfGuardState()->exactIncumbent(
            candidate->getValues(), candidate->getSize(), exact, exactX, detail);
        // the integer-rounding view of the same point
        DecompAlgo* const dalgo = model->getDecompAlgo();
        const DecompConstraintSet* const dcore = dalgo->getModelCore().getModel();
        const double* const obj = dalgo->getOrigObjective();
        double intDev = 0.0, shift = 0.0;
        for (std::size_t i = 0; dcore != NULL && obj != NULL && i < dcore->integerVars.size(); i++) {
            const int c = dcore->integerVars[i];
            if (c < 0 || c >= candidate->getSize()) continue;
            const double xv = candidate->getValues()[c];
            const double d = xv - std::round(xv);
            if (std::fabs(d) > intDev) intDev = std::fabs(d);
            shift += obj[c] * d;
        }
        std::ostringstream od;
        od << "PF_TEST_POINT_TRACE event=incumbent_value";
        pfModel->pfWriteIdentity(od);
        od << " node=" << getIndex()
           << " dip_value=" << pf_GapTraceFull(candidate->getQuality())
           << " selection_value=" << (ok ? pf_GapTraceFull(exact) : std::string("-"))
           << " delta_selection=" << (ok ? pf_GapTraceFull(candidate->getQuality() - exact) : std::string("-"))
           << " int_dev_max=" << pf_GapTraceFull(intDev)
           << " objective_shift_from_int_dev=" << pf_GapTraceFull(shift)
           << " detail=" << detail << '\n';
        std::cout << od.str();
        std::cout.flush();
        return pfCheckIncumbentNoted(model, pfModel, candidate);
    }
    if (!pf_ExactIncumbentEnabled() || pfModel == NULL || pfModel->pfIsMid()
            || pfModel->pfGuardState() == NULL || !pfModel->pfGuardState()->exactIncumbent
            || candidate->getQuality() >= getKnowledgeBroker()->getIncumbentValue()) {
        return pfCheckIncumbentNoted(model, pfModel, candidate);
    }
    double exact = 0.0;
    std::vector<double> exactX;
    std::string detail;
    const bool ok = pfModel->pfGuardState()->exactIncumbent(
        candidate->getValues(), candidate->getSize(), exact, exactX, detail);
    //=======================================================================//
    // PF_EXACT_INCUMBENT (a rule), pf_ContractSettings.h: ONLY BEYOND
    // NOISE, and EVERYWHERE IT IS READ.
    //=======================================================================//
    if (ok && pf_ExactIncumbentMode() == 2) {
        const double dipValue = candidate->getQuality();
        const double relDelta = std::fabs(dipValue - exact) / std::max(1.0, std::fabs(exact));
        std::ostringstream m2;
        if (relDelta <= pf_ExactIncumbentNoise()) {
            // WITHIN NOISE: DIP's candidate is handed over exactly as DIP
            // formed it, and DIP's record is left untouched.
            pfModel->pfNoteExactWithinNoise();
            const bool added = pfCheckIncumbentNoted(model, pfModel, candidate);
            m2 << "PF_EXACT_INCUMBENT event=within_noise";
            pfModel->pfWriteIdentity(m2);
            m2 << " node=" << getIndex()
               << " dip_value=" << pf_GapTraceFull(dipValue)
               << " exact_value=" << pf_GapTraceFull(exact)
               << " delta=" << pf_GapTraceFull(dipValue - exact)
               << " rel_delta=" << pf_GapTraceFull(relDelta)
               << " noise=" << pf_GapTraceFull(pf_ExactIncumbentNoise())
               << " alps_accepted=" << (added ? 1 : 0)
               << " alps_incumbent=" << pf_GapTraceFull(getKnowledgeBroker()->getIncumbentValue())
               << " detail=" << detail << '\n';
            std::cout << m2.str();
            std::cout.flush();
            return added;
        }
        // BEYOND NOISE: ALPS is handed the selection's point and value ...
        DecompSolution exactSolution(candidate->getSize(), &exactX[0], exact);
        const bool added = pfCheckIncumbentNoted(model, pfModel, &exactSolution);
        // ... and DIP's OWN RECORD becomes ALPS's incumbent (PlasticFog's
        // record of it), through DIP's public calls: the list element that IS
        // the record (getXhatIPFeas() holds non-const pointers; the record is
        // always one of them, A0) is assigned with DecompSolution's public
        // copy-assignment. DIP's candidate pointer is the record itself.
        DecompAlgo* const algo = model->getDecompAlgo();
        bool recordReplaced = false;
        double recordAfter = candidate->getQuality();
        const DecompSolution* const record = (algo != NULL) ? algo->getXhatIPBest() : NULL;
        if (algo != NULL && record != NULL && !pfModel->pfMirrorX().empty()) {
            const std::vector<DecompSolution*>& feasible = algo->getXhatIPFeas();
            for (std::size_t k = 0; k < feasible.size(); k++) {
                if (feasible[k] != record) continue;
                const std::vector<double>& mx = pfModel->pfMirrorX();
                *feasible[k] = DecompSolution(static_cast<int>(mx.size()), &mx[0], pfModel->pfMirrorValue());
                recordReplaced = true;
                break;
            }
            recordAfter = algo->getXhatIPBest()->getQuality();
        }
        pfModel->pfNoteExactReplaced(recordReplaced);
        m2 << "PF_EXACT_INCUMBENT event=replaced";
        pfModel->pfWriteIdentity(m2);
        m2 << " node=" << getIndex()
           << " dip_value=" << pf_GapTraceFull(dipValue)
           << " exact_value=" << pf_GapTraceFull(exact)
           << " delta=" << pf_GapTraceFull(dipValue - exact)
           << " rel_delta=" << pf_GapTraceFull(relDelta)
           << " noise=" << pf_GapTraceFull(pf_ExactIncumbentNoise())
           << " alps_accepted=" << (added ? 1 : 0)
           << " alps_incumbent=" << pf_GapTraceFull(getKnowledgeBroker()->getIncumbentValue())
           << " pf_record_value=" << pf_GapTraceFull(pfModel->pfMirrorValue())
           << " dip_record_replaced=" << (recordReplaced ? 1 : 0)
           << " dip_record_value=" << pf_GapTraceFull(recordAfter)
           << " detail=" << detail << '\n';
        std::cout << m2.str();
        std::cout.flush();
        return added;
    }
    std::ostringstream ei;
    ei << "PF_EXACT_INCUMBENT event=" << (ok ? "recomputed" : "kept");
    pfModel->pfWriteIdentity(ei);
    ei << " node=" << getIndex()
       << " dip_value=" << pf_GapTraceFull(candidate->getQuality())
       << " exact_value=" << (ok ? pf_GapTraceFull(exact) : std::string("-"))
       << " delta=" << (ok ? pf_GapTraceFull(candidate->getQuality() - exact) : std::string("-"))
       << " detail=" << detail << '\n';
    std::cout << ei.str();
    std::cout.flush();
    if (!ok) return pfCheckIncumbentNoted(model, pfModel, candidate);
    DecompSolution exactSolution(candidate->getSize(), &exactX[0], exact);
    return pfCheckIncumbentNoted(model, pfModel, &exactSolution);
}

//===========================================================================//
// pf_AlpsDecompTreeNode::pfCheckIncumbentNoted()
//===========================================================================//
inline bool pf_AlpsDecompTreeNode::pfCheckIncumbentNoted(AlpsDecompModel* model,
                                                         pf_AlpsDecompModel* pfModel,
                                                         const DecompSolution* solution)
{
    const bool added = checkIncumbent(model, solution);
    if (added && pfModel != NULL && solution != NULL && pfModel->pfMirrorWanted()) {
        pfModel->pfNoteMirror(solution->getSize(), solution->getValues(), solution->getQuality());
    }
    return added;
}

//===========================================================================//
// pf_AlpsDecompTreeNode::pfPointCheck() -- see pf_PointAccept.h
//===========================================================================//
inline int pf_AlpsDecompTreeNode::pfPointCheck(AlpsDecompModel* model, DecompAlgo* algo, bool isRoot)
{
    pf_AlpsDecompModel* const pfModel = dynamic_cast<pf_AlpsDecompModel*>(model);
    const double* const x = algo->getXhat();
    const DecompConstraintSet* const core = algo->getModelCore().getModel();
    if (x == NULL || core == NULL || pfModel == NULL) return 0;
    const int n = core->getNumCols();
    const double* const obj = algo->getOrigObjective();
    double value = 0.0;
    for (int c = 0; obj != NULL && c < n; c++) value += obj[c] * x[c];
    const double incumbent = getKnowledgeBroker()->getIncumbentValue();

    //--- THE DIAGNOSIS: DIP's isIPFeasible(), test by test, DIP's tolerances
    //--- (DecompAlgo.cpp:6191-6290: isLPFeasible(x, false, 1e-6, 1e-5) = the
    //--- core model's then every block's DecompSubModel::isPointFeasible();
    //--- then the integrality loop at intTol 1e-5, x10 tolerated), then the
    //--- application's APPisUserFeasible() override.
    DecompSubModel& coreSub = const_cast<DecompSubModel&>(algo->getModelCore());
    const bool coreOK = coreSub.isPointFeasible(x, false, 0, 1.0e-6, 1.0e-5);
    std::ostringstream blocks;
    bool blocksOK = true;
    OsiSolverInterface* const masterSi = algo->getMasterOSI();
    std::vector<int> convexRows;
    if (masterSi != NULL)
    {
        for (int r = 0; r < masterSi->getNumRows(); r++)
        {
            if (algo->getMasterRowType(r) == DecompRow_Convex) convexRows.push_back(r);
        }
    }
    for (std::size_t b = 0; b < convexRows.size(); b++)
    {
        DecompSubModel& sub = algo->getModelRelax(static_cast<int>(b));
        const bool ok = sub.isPointFeasible(x, false, 0, 1.0e-6, 1.0e-5);
        if (!ok)
        {
            blocksOK = false;
            blocks << (blocks.tellp() > 0 ? "," : "") << b << "{"
                   << pf_WorstRow(sub.getModel(), x, 1.0e-5) << "}";
        }
    }
    int intFail = -1;
    double intFailValue = 0.0;
    for (std::size_t i = 0; i < core->integerVars.size(); i++)
    {
        const int c = core->integerVars[i];
        if (c >= 0 && c < n && !UtilIsIntegral(x[c], 1.0e-5) && !UtilIsIntegral(x[c], 1.0e-4))
        {
            intFail = c; intFailValue = x[c];
            break;
        }
    }
    const DecompApp* const app = algo->getDecompApp();
    const bool userOK = (app != NULL)
        ? const_cast<DecompApp*>(app)->APPisUserFeasible(x, n, algo->getParam().TolZero) : true;
    const bool dipIP = algo->isIPFeasible(x);
    std::string refusedBy = "none";
    if (!coreOK) refusedBy = "isLPFeasible:core";
    else if (!blocksOK) refusedBy = "isLPFeasible:block_local_model";
    else if (intFail >= 0) refusedBy = "isIPFeasible:integrality";
    else if (!userOK) refusedBy = "APPisUserFeasible";
    std::ostringstream diag;
    diag << "PF_POINT_ACCEPT event=diagnose";
    pfModel->pfWriteIdentity(diag);
    diag << " node=" << getIndex()
         << " point_value=" << pf_GapTraceFull(value)
         << " incumbent=" << pf_GapTraceFull(incumbent)
         << " dip_isIPFeasible=" << (dipIP ? 1 : 0)
         << " core_lp=" << (coreOK ? 1 : 0)
         << " core_worst=" << (coreOK ? std::string("-") : pf_WorstRow(core, x, 1.0e-5))
         << " blocks_lp=" << (blocksOK ? 1 : 0)
         << " blocks_failing=" << (blocksOK ? std::string("-") : blocks.str())
         << " integrality=" << (intFail < 0 ? 1 : 0)
         << " int_fail_col=" << intFail << " int_fail_value=" << pf_GapTraceFull(intFailValue)
         << " app_user_feasible=" << (userOK ? 1 : 0)
         << " refused_by=" << (dipIP && userOK ? std::string("none(accepted_by_DIP)") : refusedBy)
         << " is_root=" << (isRoot ? 1 : 0) << '\n';
    std::cout << diag.str();
    std::cout.flush();

    if (!pf_PointAcceptEnabled()) return 0;
    if (incumbent <= value + 1.0e-9 * std::max(1.0, std::fabs(value))) return 0;   // nothing to accept

    //--- pf_CandidateLedger.h, the point check at admission (a rule): the point check before
    //--- acceptance, the one rule at both doors (fractional or one column).
    if (pf_ContractPointCheck() && pfModel->pfGuardState() != NULL && pfModel->pfGuardState()->candidateCheck) {
        const pf_CandidateInfo& info = pfModel->pfGuardState()->candidateCheck(x, n, "node");
        std::ostringstream a1;
        a1 << "PF_POINT_ACCEPT event=" << (info.ok ? "accepted" : "refused");
        pfModel->pfWriteIdentity(a1);
        a1 << " node=" << getIndex() << " point_value=" << pf_GapTraceFull(value)
           << " kind=" << info.kind << " residual=" << pf_GapTraceFull(info.residual)
           << " where=" << (info.where.empty() ? std::string("-") : info.where);
        if (info.ok) {
            const double* const accepted = info.useExact ? &info.exactX[0] : x;
            DecompSolution solution(n, accepted, info.value);
            const bool added = pfCheckIncumbentNoted(model, pfModel, &solution);
            if (added) pfModel->pfNoteAcceptedSolution(n, accepted, info.value);
            a1 << " incumbent_added=" << (added ? 1 : 0)
               << " incumbent_after=" << pf_GapTraceFull(getKnowledgeBroker()->getIncumbentValue());
        }
        a1 << '\n';
        std::cout << a1.str();
        std::cout.flush();
        return info.ok ? 1 : 2;
    }

    //--- THE RULE: PlasticFog's own check (the the outgoing point check machinery
    //--- over the parent's OWN rows -- the core model A'' -- with its 1e-6
    //--- relative slack and integrality), and every block's part ONE point a
    //--- child returned (its convexity row holds one structural lambda at 1).
    const pf_ConstraintSetView view(core, n, algo->getInfinity());
    pf_PointVerdict verdict;
    if (!view.usable()) { verdict.ok = false; verdict.reason = "core_model_unreadable"; }
    else verdict = pf_VerifyDensePoint(view, x);
    std::string singlePoint = "ok";
    if (verdict.ok && masterSi != NULL)
    {
        const CoinPackedMatrix* const byRow = masterSi->getMatrixByRow();
        const double* const primal = masterSi->getColSolution();
        for (std::size_t b = 0; byRow != NULL && primal != NULL && b < convexRows.size(); b++)
        {
            const CoinShallowPackedVector row = byRow->getVector(convexRows[b]);
            int positive = 0;
            bool atOne = false;
            for (int k = 0; k < row.getNumElements(); k++)
            {
                const int col = row.getIndices()[k];
                if (col < 0 || col >= masterSi->getNumCols() || !algo->isMasterColStructural(col)) continue;
                if (primal[col] > 1.0e-6) positive++;
                if (primal[col] >= 1.0 - 1.0e-6) atOne = true;
            }
            if (!(positive == 1 && atOne))
            {
                std::ostringstream sp;
                sp << "block" << b << ":positive_lambdas=" << positive;
                singlePoint = sp.str();
                verdict.ok = false;
                verdict.reason = "block_part_not_one_returned_point";
                break;
            }
        }
    }
    std::ostringstream rule;
    rule << "PF_POINT_ACCEPT event=" << (verdict.ok ? "accepted" : "refused");
    pfModel->pfWriteIdentity(rule);
    rule << " node=" << getIndex()
         << " point_value=" << pf_GapTraceFull(value)
         << " reason=" << (verdict.ok ? std::string("-") : verdict.reason)
         << " index=" << verdict.index << " value=" << pf_GapTraceFull(verdict.value)
         << " lower=" << pf_GapTraceFull(verdict.lower) << " upper=" << pf_GapTraceFull(verdict.upper)
         << " single_point=" << singlePoint;
    if (verdict.ok)
    {
        // THE PUBLIC CALL: AlpsDecompTreeNode::checkIncumbent() builds an
        // AlpsDecompSolution and adds it to ALPS's knowledge broker.
        DecompSolution solution(n, x, value);
        const bool added = pfCheckIncumbentNoted(model, pfModel, &solution);   // the mirror
        // kept here; the broker does not outlive the search.
        if (added) pfModel->pfNoteAcceptedSolution(n, x, value);
        rule << " incumbent_added=" << (added ? 1 : 0)
             << " incumbent_after=" << pf_GapTraceFull(getKnowledgeBroker()->getIncumbentValue());
    }
    rule << '\n';
    std::cout << rule.str();
    std::cout.flush();
    return verdict.ok ? 1 : 2;
}


#endif // PF_ALPS_DECOMP_MODEL_H
