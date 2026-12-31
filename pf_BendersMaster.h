//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_BendersMaster -- the resource-directed master loop.
//
// IT LIVES OUTSIDE DIP, by design rather than for convenience.
// DIP's DecompApp is a column-generation framework: its solveRelaxed() asks a
// block for a COLUMN, and its master is a restricted master over columns.
// Benders' master is a different object -- an LP/MIP over the linking
// variables plus an epigraph variable, grown by ROWS. Projecting one onto the
// other would mean either lying to DIP about what a cut is or reimplementing
// its master; none of the price path's pricing arithmetic is reused here.
//
// THE ALGORITHM IS DDS-FREE, for the pf_MidPricing reason. The loop takes two
// std::function sinks -- publish one allocation, collect one round's responses
// -- so the convergence arithmetic, the bound accounting and the cut
// installation can be exercised without standing up a constellation. What is
// left in the RMP service manager is the part that genuinely needs DDS: arming
// a response table, writing a sample, and pumping the reply.
//
// The cut algebra itself is not here either. It is in pf_BendersCuts, checked
// against a hand computation in docs/design/benders_cut_algebra.md, and this
// file only INSTALLS what that file produces.

#ifndef PF_BENDERS_MASTER_H
#define PF_BENDERS_MASTER_H

#include "pf_BendersCuts.h"
#include "pf_Error.h"
#include "pf_ResourceEnvelope_Types.h"
#include "pf_Results_Types.h"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

class OsiSolverInterface;
class pf_SolverEngineBackend;

/** One resource child, as the master addresses it. */
struct pf_BendersChild
{
    int index = -1;                       // stable ordering, used for slots
    std::string nodeId;                   // for structured logging
    std::uint64_t subprobId = 0ULL;
    std::uint64_t subprobServiceId = 0ULL;

    /**
     * The linking variables THIS child couples on.
     *
     * The allocation published to a child is restricted to these names. A
     * child that received the whole linking vector would pin variables its
     * own model does not declare, and pf_FixVariablesByAllocation refuses
     * that by design -- so the restriction is load-bearing, not tidiness.
     */
    std::vector<std::string> couplingNames;
};

/** One child's answer for one round, as the loop consumes it. */
struct pf_BendersResponse
{
    int childIndex = -1;
    bool answered = false;          // false when the child timed out
    bool subproblemFeasible = false;
    double qualityMetric = 0.0;
    pf_CutPayload payload;
};

/** How the loop ended, and what it cost. */
struct pf_BendersOutcome
{
    pf_SolveStatus status = pf_SolveStatus::Unknown;

    double objectiveValue = 0.0;    // the incumbent's true cost
    double lowerBound = 0.0;        // the last master objective
    double upperBound = 0.0;        // best feasible incumbent
    double gap = 0.0;

    int iterations = 0;
    int feasibilityCuts = 0;
    int optimalityCuts = 0;
    int roundsWithNoCut = 0;

    /**
     * THE CHILDREN'S PROOFS, counted over the campaign from each answer's own
     * diagnostic: the feasibility answers received, and those whose certificate
     * the child CONSTRUCTED because its engine's ray certified nothing
     * (certificate_constructed:); the optimality answers received, and those
     * whose duals the child REPAIRED by rows (duals_repaired=).
     */
    int feasibilityAnswers = 0;
    int constructedCertificates = 0;
    int optimalityAnswers = 0;
    int repairedDuals = 0;

    /**
     * The campaign's wall time, from run()'s start clock to its
     * return -- on EVERY return after the clock starts, early failures
     * included (a scope guard in run() assigns it). 0.0 only when run()
     * refused before starting, i.e. a master that is never set up.
     * publishResourceResults() copies it to the envelope's wallSeconds.
     */
    double wallSeconds = 0.0;

    /** The incumbent linking values, for the results envelope. */
    std::vector<pf_ResultsVariable> primalValues;

    std::vector<std::string> diagnostics;

    /**
     * THE LOOP'S ONE NAMED CAUSE, when a terminal of
     * the loop's own ended the campaign (benders.negative_gap,
     * benders.no_progress, benders.theta_floor_unproven, and -- on both
     * arms -- the master's own benders.master_unproven); both
     * empty when none did. The diagnostic
     * string beside it is separate; this is the copy that reaches the
     * envelope's serviceErrors, through pf_BendersCauseServiceError().
     */
    std::string causeCode;
    std::string causeDetail;
};

/**
 * The outcome's named cause as ONE results service
 * error: category solver, the cause's code and detail, the given scope and
 * origin, the campaign's round count. publishResourceResults() records it, so
 * the application's `!overall.serviceErrors.empty()` rule exits 9 on a loop
 * terminal as it does on a child's. Returns false, and leaves \p error
 * untouched, when the outcome names no cause.
 */
bool pf_BendersCauseServiceError(
    const pf_BendersOutcome& outcome,
    std::uint64_t            originServiceId,
    const std::string&       scope,
    pf_ResultsServiceError&  error);

/**
 * A RESOURCE MID'S PROJECTION: the loop's outcome as
 * the column the mid hands its PRICE parent, one entry per declared upward
 * interface name, in the set's order.
 *
 * NO COLUMN WITHOUT A FEASIBLE INCUMBENT. The loop fills primalValues only in
 * a round where every child answered feasible (the incumbent's own
 * condition), so an EMPTY primalValues is "no feasible incumbent" -- whatever
 * the status says. A round-1 feasibility cut followed by the cap ends
 * IterationLimit with none; reading every absent interface name as 0.0 would
 * hand that up as a usable column, so the projection returns false and leaves
 * \p column empty, for that and for any status a mid
 * may not answer from (only Optimal, Feasible and IterationLimit carry an
 * incumbent a mid may hand up). With an incumbent, a declared name the
 * incumbent does not mention is 0.0: the master solved and that column took
 * zero, so a real feasible y = 0 is still a column.
 */
bool pf_ProjectMidAllocation(
    const pf_BendersOutcome&               outcome,
    const std::set<std::string>&           interfaceNames,
    std::vector<pf_ResultsVariable>&       column);

/** What the loop is configured with. */
struct pf_BendersConfig
{
    /** The compiled master model, as a path (the seam materializes it). */
    std::string masterMpsPath;

    /** "cbc" for an integer master, "clp" for a pure LP master. */
    std::string engine = "cbc";

    std::vector<pf_BendersChild> children;

    /** execution.convergenceTolerance. */
    double convergenceTolerance = 1.0e-6;

    /** execution iteration/time limits; <= 0 means unlimited. */
    int iterationLimit = 100;
    double timeLimitSeconds = 0.0;

    /**
     * A MID'S ROUND CAP COUNTS FROM ITS FIRST FEASIBLE INCUMBENT.
     * innerSolvePolicy's N, set by a resource mid under a price parent
     * (runMidBendersCampaign()); 0 -- every root, every converged mid -- means
     * none. Only rounds that END holding an incumbent count, so the round in
     * which every child first answers feasible is round 1 of the cap and a
     * feasibility cut before it counts for nothing: `single_iteration` stops
     * after the incumbent's own round, `bounded_iterations` N after N such
     * rounds, status IterationLimit. iterationLimit above still bounds the
     * whole campaign.
     */
    int roundsAfterIncumbentLimit = 0;

    /**
     * full model name -> the spelling the compiled MPS uses, from the .tbl.
     *
     * OPTIONAL and additive: every entry whose target column exists is
     * registered as an ALIAS alongside the MPS spelling, never in place of it.
     * A model whose names are already short needs none, which is why the
     * standalone loop test passes an empty map and behaves identically.
     */
    std::map<std::string, std::string> tblNameToMpsName;

    /**
     * The epigraph column, when the master model does not declare pf_theta
     * itself and a side_declaration coupling entry binds it instead.
     *
     * A model that declares its own pf_theta WINS over this, per
     * pf_BendersMaster::setup: a variable a human can read in the model is a
     * better record of intent than one bound in a separate document.
     */
    std::string epigraphName;

    /** For structured logging only. */
    std::uint64_t rmpServiceId = 0ULL;
    std::string correlationId;

    /**
     * Where a round's SOLVE engine comes from, by name. Empty --
     * every caller in the tree -- means pf_SolverEngineRegistry::create. A unit
     * test supplies an engine double here (an LP solve that ends Unknown, which
     * no knob makes Clp do), the same DDS-free seam Publisher and Collector
     * are. The Clp CONTAINER setup() loads is never taken from here.
     */
    std::function<std::unique_ptr<pf_SolverEngineBackend>(const std::string&)> engineFactory;

    /**
     * Whether this master is the campaign's ROOT -- set by the
     * RMP manager's buildBendersConfig() from its mid identity. A root must
     * cost its epigraph (benders.root_epigraph_uncosted at round 1); a mid,
     * and any caller that leaves this false, is not held to that rule.
     */
    bool isRoot = false;
};

/**
 * The loop.
 *
 * Publisher returns false when the allocation could not be put on the wire;
 * that child is treated as unanswered for the round and reaches the same
 * failure policy a timeout reaches.
 *
 * Collector blocks until every armed child has answered or the reply deadline
 * expires, and fills one pf_BendersResponse per child. It returns false only
 * when the round could not be collected at all.
 *
 * RoundBoundaryHook runs at the ONE instant "the in-flight round has completed
 * and the next has not started" is true -- which is where cmd_PAUSE takes
 * effect, exactly as awaitResumeAtRoundBoundary() does for the price master
 * (docs/design/control_plane.md, "Master -- at the round boundary"). It is called before each master
 * solve and may block for as long as the pause lasts.
 */
/**
 * The incumbent's cost, c'y, recovered from a master solve.
 *
 * The master's objective is c'y + cTheta * theta, so c'y is the objective
 * less the epigraph's CONTRIBUTION -- its coefficient times its value, not
 * the value alone, which is right only at cTheta = 1.0. The loop's upper bound
 * is this plus cTheta times the children's reported recourse: the problem the
 * master solves is min c'y + cTheta * Q(y), and its optimality cuts bound
 * theta by the UNWEIGHTED recourse. cTheta is the coefficient the solve
 * actually used, read off the master at the round -- 1.0 at every root in the
 * tree, 0.0 at a mid after injectObjective() (the pure-feasibility rule).
 */
double pf_BendersIncumbent(double masterObjective, double theta, double cTheta);

/**
 * The cost a converged master sends upward BESIDE its certificate, for its
 * parent's incumbent: its own incumbent's objective, which a point of it
 * attains -- never its lower bound, which no point need attain. (The
 * certificate's row carries the lower bound: the value the row takes at the
 * allocation.) Where it holds no incumbent to speak of (not finite) the bound
 * stands in, and the cost is never below the bound.
 */
double pf_BendersCertifiedCost(double lowerBound, double incumbentObjective);

class pf_BendersMaster
{
public:

    using Publisher = std::function<bool(
        const pf_BendersChild& child,
        unsigned long iterCount,
        const pf_AllocationPayload& allocation)>;

    using Collector = std::function<bool(
        unsigned long iterCount,
        std::vector<pf_BendersResponse>& responses)>;

    using RoundBoundaryHook = std::function<void()>;

    /** Emits one structured stdout line; the service supplies the sink. */
    using CutLogSink = std::function<void(const std::string& line)>;

    pf_BendersMaster();
    ~pf_BendersMaster();

    pf_BendersMaster(const pf_BendersMaster&) = delete;
    pf_BendersMaster& operator=(const pf_BendersMaster&) = delete;

    /**
     * Loads the master model and locates the epigraph column.
     *
     * The epigraph variable may be DECLARED in the master model (preferred) or
     * bound through a side_declaration coupling entry; both are supported and
     * the declaration wins when both are present, because a model that
     * declares its own variable is the one a human can read.
     *
     * A master model with no epigraph column at all is refused. Without it
     * there is nothing for an optimality cut to bound, so the loop would
     * install rows that constrain only the linking variables and would report
     * a lower bound that ignores every recourse cost -- confidently, and
     * wrongly.
     */
    pf_Status setup(const pf_BendersConfig& config);

    /**
     * THE COMPOSITION INJECTION (ruling D12). Replaces the master's
     * objective with the reduced costs a PARENT published, on name-matched
     * linking columns, and ZERO on every other column.
     *
     * Only a MID calls this. A root resource master solves its own model's
     * objective and this is never reached; a mid's master exists to price the
     * column its parent asked for, and pricing that column against the mid's
     * own native objective would return a column that is WRONG rather than
     * merely suboptimal. It is the same ruling the price path's D8 injection
     * rests on, applied to a Benders master instead of a DIP one -- which is
     * the whole claim of the composition: the parent publishes prices, and what
     * consumes them below is none of the parent's business.
     *
     * ZERO ELSEWHERE IS THE RULE, and it includes the epigraph. Under v1's
     * pure-feasibility recourse pf_theta carries no cost, so the recourse
     * constrains the allocation through FEASIBILITY cuts and contributes
     * nothing to the price. A nonzero epigraph cost would silently add the
     * mid's recourse cost to a column the parent will pay for separately;
     * refusing that is what thetaObjectiveAsAuthored() exists for.
     *
     * A name that matches no column is an ERROR, not a skip. It means the
     * parent and the mid disagree about the interface, and pricing the rest
     * would return a column for a different question than the parent asked.
     * Every unmatched name is reported at once rather than the first.
     */
    pf_Status injectObjective(
        const std::vector<std::pair<std::string, double> >& costsByName,
        std::vector<std::string>& matchedNames);

    /**
     * The epigraph column's objective coefficient AS THE COMPILED MODEL
     * DECLARED IT, captured at setup() before any injection.
     *
     * This is the AUTHORITATIVE half of the pure-feasibility rule: the
     * document-level check is a proxy over model text, and only the compiled
     * model can actually say what coefficient the epigraph carries.
     */
    double thetaObjectiveAsAuthored() const;

    /** Runs to convergence, a limit, or a failure. */
    pf_Status run(
        Publisher publisher,
        Collector collector,
        RoundBoundaryHook roundBoundaryHook,
        CutLogSink cutLogSink,
        pf_BendersOutcome& outcome);

    /**
     * The round number this campaign's FIRST round carries, minus one.
     *
     * A master is built FRESH per campaign (runMidBendersCampaign()
     * builds one per pricing event, by design), so its round counter restarts
     * at 1 every time -- and that counter is what goes on the wire as the
     * allocation's iterCount and what every leaf's monotonic stale-drop
     * watermark compares against. A mid's SECOND campaign would therefore publish
     * rounds 1,2 against a watermark of 2 and every leaf would discard them as
     * stale, so the campaign would never be answered and the run would hang.
     *
     * The PRICE path does not have this problem because its counter lives on
     * the MODULE and not on the per-campaign object: pf_DecompApp.cpp's
     * buildReducedCostsForBlock() advances m_RmpToSolve_ptr (a pf_Rmp_Module)
     * rather than any state of its own, so a fresh app continues the module's
     * numbering. This is that same rule for the resource path -- the manager
     * holds the high-water mark
     * (pf_RmpService_Solver_Manager::m_ResourceRoundHighWater) and hands it in
     * here, so successive campaigns number 1,2 then 3,4 and never repeat.
     *
     * The stale-drop rule itself is UNCHANGED and must stay that way: a
     * genuinely late allocation still carries the (lower) number it is
     * stamped with when it is published, so it is still rejected. What the
     * monotonic producer buys is that "higher counter" means "newer"
     * exactly, which is the assumption the watermark makes.
     *
     * Zero -- the default -- reproduces the historical numbering, so a caller
     * that never sets it (the standalone loop test) is unaffected.
     */
    void setRoundBase(unsigned long roundBase);

    /** Requests an orderly stop at the next round boundary (cmd_HALT). */
    void requestStop();

    /** The master's column name -> index map, for cut installation. */
    const std::map<std::string, int>& nameToColumn() const;

    //*****************************************************************
    //*  THE CHILD-MASTER-SIDE CERTIFICATE (Benders-over-Benders)      *
    //*****************************************************************
    //
    // A Benders master that stands UNDER a Benders parent is asked a
    // different question than a root master is. The parent publishes an
    // allocation over the columns the two share, and what must come back is
    // not a solution but a CERTIFICATE: a valid global underestimator of this
    // master's own value function z(y), so the parent's epigraph is bounded by
    // something no allocation can later contradict.
    //
    // That object is exactly what a resource LEAF already produces from its
    // recourse LP, and it is produced here by the SAME functions -- the leaf's
    // recipe in pf_SubprobService_Solver_Manager's consumption branch, run
    // over this master's own container instead of over a leaf's. The container
    // is an OsiClpSolverInterface that setup() solved IN PLACE and that run()
    // left in its converged state, so its row duals (or its Farkas ray) are
    // readable the moment run() returns, with no second solve and no copy.
    //
    // THE INTEGER CASE MUST FAIL CLOSED, AND THAT IS THE WHOLE DISCIPLINE
    // HERE. A MIP master's multipliers certify NOTHING: the duals of a
    // relaxation bound the relaxation's value function, which lies strictly
    // below the integer one, so a cut built from them can cut off the true
    // optimum -- and it does. Measured, not feared: the same instance whose
    // continuous twin certifies to the monolith's 2.5 reports a confident
    // wrong optimum when the child master's integer columns are relaxed to
    // obtain multipliers, WITH the recourse-cost identity passing. The
    // identity therefore cannot be the guard, because the identity is a true
    // statement about the LP that is solved and that LP is solved correctly.
    // Only canCertify() below can stop it, so it is checked FIRST and a
    // refused certification returns a failure rather than a cut.

    /**
     * The number of columns the COMPILED master model declared integer.
     *
     * Read off the container, where setup() stamped the MPS's own flags, so
     * this is the model's integrality and not the binding's engine. The two
     * are different questions and only the first one matters: a document may
     * bind `clp` to a master whose model declares binary columns (the corpus
     * has one, d2-ben-clp-clp), and that master's LP branch silently solves
     * the relaxation. A certificate read from it would be a relaxation's
     * certificate wearing the integer problem's name.
     */
    int integerColumnCount() const;

    /**
     * THE FAIL-CLOSED PREDICATE. True when this master is one a certificate
     * may be read from at all -- its model is entirely continuous and its
     * binding solves the container in place.
     *
     * It is deliberately a property of the MASTER OBJECT and not of the
     * document: it is the deepest of the layers that refuse the integer case,
     * the one that reads the compiled flags for itself, so a document that
     * cleared every layer above it with an integer model still cannot obtain a
     * cut. The document-level conditional refusal calls this same predicate.
     *
     * \p whyNot receives the reason when the answer is false, in the words the
     * refusal should be reported in.
     */
    bool canCertify(std::string& whyNot) const;

    /**
     * Pins the PARENT's allocation onto this master's own columns by equal
     * bounds, before its cut loop starts, and remembers it for certify().
     *
     * The same call the leaf makes on its recourse model, for the same reason:
     * z(y-hat) is what the parent asked for, and a master that solved over a
     * free y would answer a different question. Equal bounds rather than a
     * substitution keeps the column set constant across the rounds, which is what
     * the master's own warm start requires.
     */
    pf_Status fixParentAllocation(const pf_AllocationPayload& allocation);

    /** Puts back exactly what fixParentAllocation() replaced. */
    pf_Status restoreParentAllocation();

    /**
     * THE CERTIFICATE. Reads the converged master's row duals over the
     * parent-allocation rows -- or its Farkas ray when the cut-augmented
     * master proved infeasible -- and builds the cut the parent installs.
     *
     * Preconditions, every one of them refused rather than assumed:
     * canCertify() (continuous model, clp binding); an allocation pinned by
     * fixParentAllocation(); and a completed run() whose status is exactly
     * Optimal or Infeasible. A campaign that stopped on an iteration limit, a
     * time limit, a halt or the stall exit has NOT proved z(y-hat) and
     * certifies nothing -- its master objective is a bound, not a value.
     *
     * The linking system is built HERE and not at setup, because the row set
     * grew: every cut this master installed for its own children is a row of
     * the LP whose duals are being read, and a system built before them would
     * carry duals for rows it does not contain.
     *
     * \p parentLinkingNames are the columns the PARENT couples on, in this
     * master's own spelling. The cut comes back in the same >= convention
     * every other cut in this build uses, so the parent installs it through
     * the unchanged installCut() path.
     */
    pf_Status certify(
        const std::vector<std::string>& parentLinkingNames,
        pf_CutPayload&                  payload,
        bool&                           feasible,
        double&                         quality);

private:

    /**
     * What one master solve concluded -- a VERDICT, returned
     * beside the pf_Status rather than through it, so an LP master's
     * DualInfeasible is the verdict Unbounded and not a pf_Status FAILURE --
     * which run() would return before any status is set, publishing a
     * master that is merely unbounded as error / exit 7.
     *
     *   Optimal     objectiveValue and m_Solution are this round's
     *   Infeasible  the engine proved the master primal infeasible
     *   Unbounded   the engine proved it dual infeasible (theta free below)
     *   Error       the engine finished without either proof -- an integral
     *               master only; the cause is in verdictCause
     *   Relaxation  the LP arm's engine proved its
     *               RELAXATION optimal, but an integer column of the model is
     *               fractional beyond kIntegralityTolerance -- a bound on the
     *               problem, not its answer. Handled where Error is; the cause
     *               (engine, column, value) is in verdictCause
     *
     * A pf_Status failure still means the solve itself could not be run
     * (no model, an unregistered engine, an engine refusal).
     */
    enum class MasterVerdict
    {
        Optimal,
        Infeasible,
        Unbounded,
        Error,
        Relaxation
    };

    /** How far from the nearest integer an integer column of
     *  an LP master's Optimal solution may be before the solution is a
     *  relaxation's: 1e-6, the MIP engines' own integrality tolerance. */
    static constexpr double kIntegralityTolerance = 1.0e-6;

    /**
     * \p verdictCause is "engine=<name>; termination=<status>" (the
     * failure-detail grammar of pf_SolverFailureDetail.h) for every verdict
     * but Optimal, and empty for Optimal.
     */
    pf_Status solveMaster(double& objectiveValue, MasterVerdict& verdict, std::string& verdictCause);

    /**
     * Installs a cut as an Osi row, resolving names through the tbl-derived
     * map. A coefficient naming a column the master does not carry is an
     * ERROR: it means the child and the master disagree about the coupling,
     * and a row that silently dropped the term would constrain the wrong
     * thing rather than fail.
     */
    pf_Status installCut(const pf_Cut& cut);

    pf_BendersConfig m_Config;
    OsiSolverInterface* m_Solver = nullptr;
    std::map<std::string, int> m_NameToColumn;
    int m_ThetaColumn = -1;
    double m_ThetaObjectiveAsAuthored = 0.0;

    /** The epigraph's floor as the model authored it: its column
     *  lower bound or a singleton row on it, whichever binds; -infinity when
     *  neither does. Read at setup, before any cut row exists; only the
     *  negative-gap terminal names it. */
    double m_ThetaFloorAsAuthored = 0.0;
    /** What the floor guard accepted of the authored floor above the children's floor (0 where none), rounded up. */
    double m_FloorExcessAccepted = 0.0;

    /** This master's OWN provable floor over its compiled
     *  model's objective and column bounds (Z52's arithmetic), read at setup
     *  before any injection or parent allocation: what certify() reports to a
     *  resource parent as a child's floor. -infinity names its column. */
    double m_RecourseFloorAsAuthored = 0.0;
    std::string m_RecourseFloorUnboundedColumn;
    bool m_StopRequested = false;
    bool m_MasterIsIntegral = true;

    /** See setRoundBase(). */
    unsigned long m_RoundBase = 0UL;

    /** The last master solution, copied out: an integral round reads it from
     *  the round' own CbcModel rather than from the Clp interface. */
    std::vector<double> m_Solution;

    /**
     * THE SOLUTION AT ITS BOUNDS. After every solve, each value the engine left past a finite bound of its column by
     * no more than its stated primal tolerance is taken to that bound (pf_AllocationAtBound), so that the allocations
     * sent, the incumbent's row check and the plan published all read the point the children execute. Of the last
     * solve: the count, the largest move, the cost the moves can change (the sum of |c_j| x |move_j|), the change they
     * make to the master's own part of the plan's cost (the sum of c_j x move_j, the move signed: the snapped value
     * less the engine's), and each moved column with its signed move.
     */
    void takeSolutionToBounds();
    std::size_t m_SnappedColumns = 0U;
    double m_SnappedLargest = 0.0;
    double m_SnappedCost = 0.0;
    double m_SnapCostShift = 0.0;
    std::vector<std::pair<int, double> > m_SnapMoves;

    /**
     * THE BOUND OF THE LAST SOLVE. Never the engine's objective at its own point. For the linear master: the repaired
     * dual objective of the solve (pf_ModelDualBound over its row duals), m_SolveBoundIsDual true. For the integer
     * master: the engine's global lower bound from its own search (pf_EngineSolveResult::bound). m_SolveBoundFormed is
     * false where the solve gave none -- no duals observed, a repair that settles nothing, a bound that is not a
     * number -- and m_SolveBoundNote says why (or, where formed, what is zeroed and repaired).
     */
    double m_SolveBound = 0.0;
    bool m_SolveBoundFormed = false;
    bool m_SolveBoundIsDual = false;
    std::string m_SolveBoundNote;

    /**
     * THE INTEGER MASTER'S ENGINE TOLERANCE: the dual feasibility tolerance its last MIP solve held its LPs to, as the
     * engine stated it (kEngineOptimalityTolerance, the engines' own default, where the engine stated none). The engine
     * is asked for the loop's tolerance divided by kMasterEngineTighterThanLoop; the bound's error figure carries what
     * it applied.
     */
    double m_EngineOptimalityTolerance = 0.0;

    //*****************************************************************
    //*  THE CERTIFICATE'S STATE                                      *
    //*****************************************************************
    //
    // What certify() needs and cannot recompute. The container itself carries
    // the converged LP and every installed row, so nothing about the SOLVE is
    // stored here -- only the three facts that live outside it: which
    // allocation is pinned (the identity check evaluates the cut at it), how
    // the campaign ended (only Optimal and Infeasible certify), and the last
    // master objective (the recourse cost the optimality cut reports, taken
    // from the solver rather than recomputed, exactly as the leaf's is).

    /** The parent allocation fixParentAllocation() applied, and its bounds. */
    pf_AllocationPayload m_ParentAllocation;
    std::vector<pf_SavedColumnBound> m_ParentBounds;
    bool m_ParentAllocationFixed = false;

    /** How the last run() ended, the master objective it ended on (its
     *  LOWER bound), and the objective of the incumbent it holds (its UPPER
     *  bound; not finite where it holds none). A certificate's row is built
     *  from the first and its cost is the second: what a parent adds into its
     *  own incumbent is a cost some point of this master attains. */
    pf_SolveStatus m_LastStatus = pf_SolveStatus::Unknown;
    double m_LastMasterObjective = 0.0;
    double m_LastIncumbentObjective = 0.0;
};

#endif // PF_BENDERS_MASTER_H
