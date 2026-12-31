//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_OraclePlacement.h -- THE SUBTREE ORACLE, placed by
// pf.oracle.placement=<placement> (default all), and the FULL-POINT MID REPLY behind
// pf.oracle.mid_full_point=on (default off). Each key is
// read ONCE per process into a function-local static; the placement `none` enters no code
// path below is entered and no record below is written.
//
// THE IDEA. Under EXACT nested convergence a
// master gets one column per child per round, so a campaign's rounds follow
// its linking rows per child and depth multiplies the counts. The oracle
// changes what a coordinator does when its parent asks it a question: before
// it starts a campaign through its children it solves a FUSED model of its
// whole subtree -- its own rows plus every child block's LOCAL copy, over the
// union of their variables, under the campaign's own objective -- exactly,
// slices the solution into one point per child block, validates each slice
// against that block's LOCAL rows and bounds, and seeds the validated slices
// as the campaign's first columns through the same hook the warm mids use
// (pf_DecompApp::generateInitVars() -> buildVarForBlock(), canonical block
// order, InitVarsLimit=0 kept, each seed entered in the offer ledger). The
// fused model is EXACTLY the LP DIP already holds for the node: DIP's
// InitCompactSolve builds the same matrix (loadSIFromModel(), core then every
// relax block appended below), reproduced here PlasticFog-side rather than
// called, and the solver is the one DIP's OSI layer gives (getOsiLpSolverInterface(),
// an OsiClpSolverInterface -- no new dependency).
//
// THE RELAXATION ONLY STEERS. Every seeded column is a point checked against
// the block's local copy (which, in the f5 family, IS the child's model: the
// emitter writes a parent's per-child rows as the child's whole subtree);
// every column a child returns is admitted at its true reduced cost; the
// proof comes only from exact exchanges. Version 1 touches neither
// getDualForGenerateVars() nor the bound path nor the admission test.
//
// PLACEMENT. pf.oracle.placement=mids places an oracle at every mid, =frontier at
// the lowest mid level only (a mid none of whose children is a mid), =all at
// every mid and the root; =none places none and only writes the per-campaign
// record (so TODAY and WARM campaigns are compared from the same fields).
// Every value requires the mid pool rule (the RMP service refuses to start
// otherwise, naming the missing switch, App_Rmp_Service.cpp). It composes with
// PF_WARM_MIDS: both seed, the oracle's columns first.
//
// THE CACHE. The fused LP is assembled ONCE PER NODE PER SUBMISSION and kept on
// the solver manager (pf_OracleLP), which outlives the per-campaign app;
// later campaigns change the objective and re-solve warm from the previous
// basis. A node whose fused LP would exceed pf_OracleMaxNnz() nonzeros
// seeds nothing and records why.
//
// THE FULL-POINT REPLY (pf.oracle.mid_full_point=on). A mid's reply today carries
// its INTERFACE columns only (the unblocked columns of its model). When a
// parent's local copy of the mid is the mid's whole subtree, DIP's
// isIPFeasible() checks the parent's recomposed point against that copy, so
// the reply must carry every column of the mid's recomposed point; under this
// switch it does (the parent maps the block's own columns and ignores the
// rest, as it always did).
//
// RECORDS. One `PF_ORACLE_STEP event=seed` line when an oracle seeds (or
// declines), and one `PF_ORACLE_STEP event=campaign` line per campaign at the
// campaign's end (DecompAuto()), root or mid, carrying the oracle's work and
// the campaign's outcome: phase-I rounds, pricing rounds, DIP price calls,
// requests, columns admitted beyond the seed, master columns at start and end,
// the fused optimum and the campaign's final objective.
//---------------------------------------------------------------------------

#ifndef PF_ORACLE_PLACEMENT_H
#define PF_ORACLE_PLACEMENT_H

#include "pf_Oracle.h"   // the keys and the rules this header's readers stand on
#include <cstdlib>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

#include "pf_OracleMip.h"   // the fused MIP: its mode, seconds and gap, its result and statistics
#include "pf_RootStart.h"   // what the root keeps from one revision to the next, and the start it decides

#include <functional>

class OsiSolverInterface;

enum class pf_OraclePlacement { Off, None, Mids, Frontier, All };

/** The placement: the key pf.oracle.placement (pf_Oracle.h), default all. No value of the key gives `Off`. */
inline pf_OraclePlacement pf_OraclePlacementValue()
{
    static const pf_OraclePlacement placement = []() -> pf_OraclePlacement
    {
        const std::string& v = pf_OraclePlacementName();
        if (v == "mids") return pf_OraclePlacement::Mids;
        if (v == "frontier") return pf_OraclePlacement::Frontier;
        if (v == "none") return pf_OraclePlacement::None;
        return pf_OraclePlacement::All;
    }();
    return placement;
}

/** The value as the environment spelled it, for records and refusals. */
inline const char* pf_OracleValue()
{
    switch (pf_OraclePlacementValue())
    {
    case pf_OraclePlacement::Mids:     return "mids";
    case pf_OraclePlacement::Frontier: return "frontier";
    case pf_OraclePlacement::All:      return "all";
    case pf_OraclePlacement::None:     return "none";
    default:                              return "off";
    }
}

/** THE GATE: any recognised value (records are written; the counters run). */
inline bool pf_OracleEnabled()
{
    return pf_OraclePlacementValue() != pf_OraclePlacement::Off;
}

/** True iff some node seeds (mids, frontier or all). */
inline bool pf_OracleSeeds()
{
    const pf_OraclePlacement p = pf_OraclePlacementValue();
    return p == pf_OraclePlacement::Mids || p == pf_OraclePlacement::Frontier
        || p == pf_OraclePlacement::All;
}

/**
 * PF_TEST_ORACLE_DEEP=1: lift the soundness restriction (UNSOUND; reproduction only).
 *
 * THE RESTRICTION (two depth-4 rows give WRONG RESULTS without it). A node whose
 * children include a MID builds that child's share of the fused LP from the LOCAL
 * copy of the mid -- the document's stand-in for the child's subtree, which need
 * not be the child's own model (f4's is seven implied rows, a relaxation). A
 * slice of the fused optimum can then lie outside the child's true feasible set;
 * the campaign proves the relaxation's value, and the error reaches the root as an
 * optimal/proven objective below the optimum. Until the fused LP is assembled from
 * the children's own models (recursively from the leaves) or every seed is
 * confirmed by its child before it is seeded, `mids` and `all` place an oracle only
 * at a node whose children are all leaves (`frontier` never placed elsewhere), and
 * a node they skip records status=unsound_mid_children. With this switch the
 * unrestricted placement returns, to reproduce those two runs; it is unsound.
 */
inline bool pf_OracleDeepEnabled()
{
    static const bool enabled = []() -> bool
    {
        const char* const raw = std::getenv("PF_TEST_ORACLE_DEEP");
        return (raw != nullptr) && (std::string(raw) == "1");
    }();
    return enabled;
}

/** The key pf.oracle.mid_full_point (pf_Oracle.h), default off: a mid replies with every column of its recomposed point. */
inline bool pf_MidFullPointEnabled() { return pf_OracleMidFullPoint(); }

/** A fused LP above this many nonzeros seeds nothing (recorded). */
inline unsigned long pf_OracleMaxNnz() { return 10000000UL; }

/** The slice tolerance: 1e-7 x max(1, max|x|) on every local row and bound. */
inline double pf_OracleSliceTol(double xmax) { return 1.0e-7 * ((xmax > 1.0) ? xmax : 1.0); }

/**
* THE PER-CAMPAIGN RECORD of the oracle's work at one node, kept on the
* campaign's app (default-constructed on every inherited run and never touched).
*/
struct pf_OracleCampaignStats
{
    bool placed = false;              // an oracle ran (or declined) at this node this campaign
    bool assembledHere = false;       // this campaign assembled the fused LP (the node's first)
    long rows = -1L, cols = -1L, nnz = -1L;
    double assemblyMs = 0.0;          // this campaign's assembly wall, 0 unless assembledHere
    double solveMs = 0.0;
    bool warm = false;                // re-solved from the previous basis
    long iterations = -1L;
    std::string status = "-";         // optimal | infeasible | unbounded | iteration_limit | abandoned | refused_size | no_core | not_placed
    double fusedObjective = std::numeric_limits<double>::quiet_NaN();
    unsigned long slicesBuilt = 0UL, slicesValidated = 0UL, slicesRejected = 0UL, buildRefused = 0UL;
    unsigned long seeded = 0UL;       // DecompVars handed to DIP by the oracle
    std::string seededPerBlock;       // "b:n,b:n,..." in block order
    unsigned long integerNoSeed = 0UL; // integer blocks given no slice
    unsigned long integerSkipped = 0UL; // integer blocks skipped (no slice, the dual step disarmed)
    unsigned long planMarginBlocks = 0UL;  // integer blocks whose plan entered through the margin on alpha
    long columnsFromPlans = -1L;      // columns the round at u* added to the master (0: every plan is already there)
    double masterAfterPlans = std::numeric_limits<double>::quiet_NaN();   // the master re-solved with the plans
    double gapAfterPlans = std::numeric_limits<double>::quiet_NaN();      // that master minus L(u*)
    bool firstRoundClosed = false;    // gapAfterPlans <= 1e-6 x max(1, |master|)
    std::string rejectedBlocks;       // "b@row:violation,..." for every rejected slice
    // pf_OracleConfirm.h: the dual step, the basis retained, the re-solve, confirmation.
    // Default-constructed on every inherited run and never touched there.
    bool dualStep = false;            // the first phase-II round is priced at u*
    long dualRound = -1L;             // the app's batch round that is
    bool dualFormed = false;          // L(u*) is formed from the replies
    double lStar = std::numeric_limits<double>::quiet_NaN();        // L(u*)
    double lStarFused = std::numeric_limits<double>::quiet_NaN();   // the same arithmetic over the fused LP's own slices (self-check)
    double dualConst = std::numeric_limits<double>::quiet_NaN();    // pi*.rhs + the master-only columns' term
    double masterAfterSeed = std::numeric_limits<double>::quiet_NaN();  // the master's value at the override round
    double dualGap = std::numeric_limits<double>::quiet_NaN();      // masterAfterSeed - lStar
    double rcMin = std::numeric_limits<double>::quiet_NaN();        // the children's reduced costs at u*, min over blocks
    double rcMax = std::numeric_limits<double>::quiet_NaN();        // ... max
    unsigned long dualBlocks = 0UL, dualExactBlocks = 0UL;
    unsigned long dualPhase1Before = 0UL;   // phase-I pricing calls before the step fired
    unsigned long clampApplied = 0UL;       // DIP bounds the subclass clamped to L(u*)
    double clampMaxExcess = 0.0;            // the largest amount DIP's bound stood above L(u*)
    std::string dualSkipped = "-";          // why the step did not fire ("-": it did, or the switch is unset)
    std::string resolve = "dual";           // A3: dual | primal | confirm
    bool coldSolved = false;                // A3 confirm: a cold solve ran at the campaign's end
    double coldObj = std::numeric_limits<double>::quiet_NaN();
    double coldMs = 0.0;
    long coldIters = -1L;
    unsigned long basisKept = 0UL, basisSeeded = 0UL, basisMissing = 0UL, basisDup = 0UL;   // A2 at the seed
    unsigned long basisRecorded = 0UL, basisNoKey = 0UL;                                     // A2 at the end
    unsigned long confirmSent = 0UL, confirmConfirmed = 0UL, confirmDeclined = 0UL, confirmUnsound = 0UL, confirmLost = 0UL;  // A4
    unsigned long confirmTimeout = 0UL;     // declines whose token names a timeout below the child (counted in confirmDeclined too)
    double confirmMs = 0.0;
    std::string confirmDeclinedBlocks;      // "b@why:resid,..."
    pf_OracleIntegerStats integer;       // the integer oracle (pf_OracleMip.h)
};

/**
* THE FUSED LP, owned by the solver manager because it has to OUTLIVE the
* pf_DecompApp a node builds per campaign. The matrix never changes within a
* submission; only the objective does. Single-threaded by construction (the
* campaigns of one node run one after another on the service thread).
*
* AT THE ROOT, under pf.oracle.root_warm (pf_RootStart.h), it also outlives the
* submission and the revision: a new one sets the LP aside instead of dropping
* it, and the next assembly is adopted with a start -- the kept LP patched and
* solved warm where the revision changed its data alone, a fresh one solved cold
* otherwise; where the revision moved nothing, the kept answer is carried forward
* and no engine solves it (pf_RootAnswerCarries()), the fused MIP's kept result
* with it. A child's model that moves inside a submission drops everything kept,
* as it drops the LP.
*/
class pf_OracleLP
{
public:
    pf_OracleLP() = default;
    pf_OracleLP(const pf_OracleLP&) = delete;              // it deletes the solver it holds: one owner
    pf_OracleLP& operator=(const pf_OracleLP&) = delete;
    ~pf_OracleLP();

    /** A new submission is a different polyhedron: the LP is dropped (at a root that keeps it, set aside). */
    void resetForSubmission(const std::string& token);
    /** pf_WindowBound.h: a child's model is stale; the LP assembled over it is dropped, the submission stays. */
    void dropAssembled();
    /** A new module (revision) at this node: the LP assembled over the module before is dropped (at a root that keeps
     *  it, set aside). */
    void endRevision();
    /** pf_RootStart.h: this node keeps its LP across revisions (the root, under pf.oracle.root_warm). */
    void keepAcrossRevisions(bool on) { m_keep = on; }
    bool keepsAcrossRevisions() const { return m_keep; }
    /**
     * pf_RootStart.h: the assembled LP `fresh` adopted with its start. Against the LP kept, a data change with a kept
     * solver (`keepSolver`: the root's exact engine is CLP, whose solver holds the basis) patches that solver and
     * adopts it; otherwise `load()` makes the solver adopted, and a change of structure moves the kept generation (the
     * HiGHS object and the point held are of another LP).
     */
    const pf_RootStartDecision& adoptWithStart(pf_FusedShape&& fresh, bool keepSolver, long nnz,
                                               const std::function<OsiSolverInterface*()>& load);
    /** The LP adopted last, as assembled, and the start it is adopted with. */
    const pf_FusedShape& shape() const { return m_shape; }
    const pf_RootStartDecision& start() const { return m_start; }
    /** The solver adopted is the kept one, patched: its first solve resumes from its basis. */
    bool adoptedKeptSolver() const { return m_adoptedKept; }
    /** `si`, a solver of the LP adopted loaded cold, in place of the one held (the cold path after a warm solve). */
    void replaceSolver(OsiSolverInterface* si);
    pf_RootHold& hold() { return m_hold; }
    void noteAssemblyMs(double ms) { m_assemblyMs = ms; }
    /** pf_RootStart.h, an unchanged revision: the fused MIP's result `result`, solved under the integer marks `marks` and
     *  the costs `costs` (`cols` of them), kept as the answer of the LP adopted last. */
    void keepMip(const pf_OracleMipResult& result, const std::vector<char>& marks, const double* costs, int cols)
    {
        m_keptMip = result;
        m_keptMipMarks = marks;
        m_keptMipCosts.assign(costs, costs + cols);
        m_keptMipLp = m_hold.lp;
    }
    /** The fused MIP's kept result where it answers the LP adopted before the one held, under the marks `marks` and, bit
     *  for bit, the costs `costs`; null otherwise. Read only where that LP's answer is carried forward (the LP held is
     *  then that LP, bit for bit). */
    const pf_OracleMipResult* keptMip(const std::vector<char>& marks, const double* costs, int cols) const
    {
        const bool sameCosts = cols > 0 && m_keptMipCosts.size() == static_cast<std::size_t>(cols)
            && std::memcmp(costs, m_keptMipCosts.data(), m_keptMipCosts.size() * sizeof(double)) == 0;
        return (m_keptMipLp != 0UL && m_keptMipLp + 1UL == m_hold.lp && marks == m_keptMipMarks && sameCosts)
            ? &m_keptMip : nullptr;
    }
    /** The kept result carried forward: it is the answer of the LP held too. */
    void noteMipCarried() { m_keptMipLp = m_hold.lp; }

    bool assembled() const { return m_si != nullptr; }
    OsiSolverInterface* si() { return m_si; }
    void adopt(OsiSolverInterface* si, long rows, long cols, long nnz, double assemblyMs);
    void refuse(const std::string& why) { m_refused = true; m_refusedWhy = why; }
    bool refused() const { return m_refused; }
    const std::string& refusedWhy() const { return m_refusedWhy; }

    long rows() const { return m_rows; }
    long cols() const { return m_cols; }
    long nnz() const { return m_nnz; }
    double assemblyMs() const { return m_assemblyMs; }
    unsigned long solves() const { return m_solves; }
    void noteSolve() { m_solves++; }
    unsigned long long nextCampaign() { return ++m_campaigns; }

private:
    /** A root that keeps its LP: the solver set aside for the next assembly (where its basis serves), else deleted. */
    void setAside();
    OsiSolverInterface* m_si = nullptr;
    std::string m_submission;
    bool m_refused = false;
    std::string m_refusedWhy;
    long m_rows = -1L, m_cols = -1L, m_nnz = -1L;
    double m_assemblyMs = 0.0;
    unsigned long m_solves = 0UL;
    unsigned long long m_campaigns = 0ULL;
    // pf_RootStart.h
    bool m_keep = false;
    bool m_keepSolver = false;              // the solver adopted last is the exact engine's (CLP): it is worth keeping
    OsiSolverInterface* m_kept = nullptr;   // the solver set aside, with its basis
    bool m_adoptedKept = false;
    pf_FusedShape m_shape;
    pf_RootStartDecision m_start;
    pf_RootHold m_hold;
    pf_OracleMipResult m_keptMip;           // the fused MIP's last result at the root, its marks, costs and LP (0: none)
    std::vector<char> m_keptMipMarks;
    std::vector<double> m_keptMipCosts;
    unsigned long m_keptMipLp = 0UL;
};

#endif  // PF_ORACLE_PLACEMENT_H
