//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_SolverEngineBackend -- a minimal named interface over the COIN-OR solvers
// this runtime actually calls, plus the registry that resolves a name to one.
//
// WHY THE CLASS IS NOT CALLED pf_SolverEngine, IN THIS FILE OF THAT NAME.
// `pf_SolverEngine` is taken: pf_ProblemInput.h declares it as the
// enum of engine choices a DOCUMENT may name (Symphony, Dip, Clp, Cbc, Highs,
// CuOpt, Custom).
// The collision is worth keeping rather than working around: the
// enum is a VALUE naming which engine is asked for, and this class is the
// runtime BACKEND that does the solving. Two different things, two names.
//
// THE INTERFACE FOLLOWS THE USAGE. Every method below exists because a
// call site performs exactly that operation; the site is
// named in the comment above the method. Nothing here is provided "for
// completeness" -- a method with no call site would be a claim about what the
// engines can do that no lane proves.
//
// WHY DIP IS NOT AN ENGINE, AND IS NOT IN THE REGISTRY.
//
// AlpsDecompModel::solve() is a COORDINATOR: it runs a branch-and-price search
// that repeatedly asks pf_DecompApp for columns and internally selects its own
// IP solver through DecompIPSolver. It does not answer "solve this matrix", it
// answers "run this decomposition". Registering it beside clp/cbc/symphony
// would put a thing that CALLS engines into the list of engines, and a caller
// resolving "dip" would get something with entirely different semantics from
// the same handle type. DIP's solve sites in pf_RmpService_Solver_Manager.cpp
// and pf_MidPricing.cpp are therefore not wrapped by this seam.
//
// The same reasoning excludes solveDirect() in pf_RmpService_Solver_Manager.cpp.
// It is vendored DIP code (DecompApp/DecompSolverResult/
// UtilException), it selects its engine from DIP's OWN DecompIPSolver parameter
// rather than from the binding's solver.engine, it duplicates code in
// pf_DecompApp.cpp line for line, and it is unreachable on every harness
// lane (it is gated on m_param.Concurrent, which no lane sets). Wrapping it
// would create a second, divergent copy of vendored logic that no lane could
// prove. It is DELIBERATELY NOT WRAPPED, said here rather than left a silent
// omission.
//
// THE MODEL BELONGS TO THE CALLER, AND THE ENGINE HOLDS NOTHING.
//
// Every verb below takes the model it operates on as a parameter. This is the
// single design decision that makes the seam safe, and it is forced by what the
// sites actually do rather than chosen for elegance:
//
//   * The Benders master holds ONE OsiClpSolverInterface for a whole campaign
//     and ADDS A ROW to it every round (installCut). The basis surviving those
//     additions is what makes resolve() a warm start.
//   * A resource child holds ONE OsiClpSolverInterface across rounds and
//     re-pins its linking columns by equal bounds between solves, precisely so
//     the column set never changes and the basis stays meaningful
//     (docs/design/benders_binding.md section 5 records this as REQUIRED).
//   * The price child holds ONE OsiSymSolverInterface, loaded once from argv
//     and re-stamped with new objective coefficients each round.
//   * Cbc must hold NOTHING. OsiCbcSolverInterface caches a CbcModel at its
//     first solve and rows added afterwards never reach that cache -- with the
//     two round-1 feasibility cuts installed it reported a manifestly feasible
//     master INFEASIBLE. Measured, not inferred.
//
// An engine that owned the model would have to reproduce three different
// lifetimes; an engine that owns nothing preserves all three by not touching
// them. So the ENGINE is the per-solve factory product (created from the
// registry, stateless, discarded), and the MODEL keeps the lifetime its call
// site already gave it. pf_Engine_Cbc is where the fresh-tree rule is enforced:
// it builds a new CbcModel on every solveMip() and has nowhere to cache one.
//
// DUALS AND RAYS ARE READ FROM THE MODEL, NOT RETURNED FROM solve*(). The
// helpers in pf_BendersCuts (pf_FarkasRayFromSolver,
// pf_RowDualsFromSolver, pf_FixVariablesByAllocation) take an
// OsiSolverInterface&, and the caller already holds that model, so returning
// copies of the duals from solveLp() would add a surface no Osi site consumes.
// caps().duals and caps().dualRays describe the capability truthfully.
//
// A NON-OSI ENGINE IS THE EXCEPTION. The paragraph above holds for the three
// Osi engines and their call sites. HiGHS does not
// solve the caller's OsiSolverInterface at all -- it reads that model, solves a
// HighsLp copy, and leaves the Osi model untouched -- so for a non-Osi engine
// there is nothing on the caller's model to read afterwards. pf_EngineSolveResult
// therefore carries an OPTIONAL dual/ray/reducedCost transport, filled by
// pf_Engine_Highs and left empty by clp/cbc/symphony; the Osi sites keep their
// read path. See the transport block on
// pf_EngineSolveResult and docs/design/engine_highs.md, "Transport".

#ifndef PF_SOLVER_ENGINE_H
#define PF_SOLVER_ENGINE_H

#include "pf_Error.h"

#include <memory>
#include <string>
#include <vector>

class OsiSolverInterface;
class CoinMpsIO;

/**
 * What a solve concluded, in the vocabulary the call sites already branch on.
 *
 * Every member maps to a status predicate an inventoried site queries:
 * isProvenOptimal (all four sites), isProvenPrimalInfeasible (Benders master,
 * resource child, SYMPHONY) and isProvenDualInfeasible (the Benders LP master,
 * where an unbounded master before the first optimality cut is a real and
 * reportable outcome rather than a failure).
 */
enum class pf_EngineStatus
{
    NotSolved = 0,
    Optimal,
    PrimalInfeasible,
    DualInfeasible,
    Unknown
};

const char* pf_EngineStatusName(pf_EngineStatus status);

/**
 * The capability snapshot. Booleans only, and every one of them is answered by
 * what the WRAPPED CODE actually exposes rather than by what the underlying
 * library could be made to do -- pf_SolverEngine_Tests asserts them against the
 * naked path, so an untruthful bit is a failing test.
 *
 * The set is exactly the one the E-track brief pinned. gpu is present and false
 * on all three because the refusal inventory keeps `kind: gpu` refused, and a
 * snapshot that simply omitted the field would make that refusal unreadable to
 * the consumer that has to explain it.
 */
struct pf_EngineCaps
{
    bool lp              = false;
    bool mip             = false;
    bool duals           = false;
    bool reducedCosts    = false;
    bool dualRays        = false;
    bool warmStartPrimal = false;
    bool warmStartDual   = false;
    bool mipStarts       = false;
    bool proofStatuses   = false;
    bool deterministic   = false;
    bool gpu             = false;
};

/**
 * What a solve produced. Only the fields an inventoried site reads.
 *
 * `primal` is the column solution the site copies out
 * (pf_BendersMaster::solveMaster() does exactly this assign on both its arms).
 * `bound` is the MIP best-possible bound.
 *
 * The four trailing flags exist because the price child's non-optimal failure
 * diagnostic (pf_SubprobService_Solver_Manager.cpp, runSymphony) names all four
 * by hand, in a constant order and spelling; its
 * solver= value is the engine that ran. They are filled by
 * solveMip() on the symphony engine and left false elsewhere, which is stated
 * rather than implied because a reader is entitled to know that `false` here
 * can mean "not applicable" as well as "not reached".
 */
struct pf_EngineSolveResult
{
    pf_EngineStatus     status    = pf_EngineStatus::NotSolved;
    double              objective = 0.0;
    double              bound     = 0.0;
    std::vector<double> primal;

    bool abandoned        = false;
    bool iterationLimit   = false;
    bool timeLimit        = false;
    bool targetGapReached = false;

    /** The dual feasibility tolerance a MIP solve held its LPs to, as the engine states it; 0 where none is stated. */
    double optimalityTolerance = 0.0;

    //-----------------------------------------------------------------
    // THE DUAL/RAY TRANSPORT.
    //
    // An Osi engine leaves duals and rays on the caller's model, where
    // pf_BendersCuts' helpers read them (docs/design/engine_seam.md s2.1).
    // HiGHS does not, and the reason is structural rather than a
    // matter of taste. pf_Engine_Highs does not solve the caller's
    // OsiSolverInterface -- it READS that model, builds a HighsLp from it, and
    // solves the HiGHS copy. So after a HiGHS solve the Osi model holds no
    // solution at all, and pf_RowDualsFromSolver()/pf_FarkasRayFromSolver()
    // applied to it would return the previous solve's values or nothing.
    // The values have nowhere to travel except here.
    //
    // ORIENTATION. Whatever fills these fills them in THIS BUILD'S convention
    // -- subproblem rows in >= form, r >= 0, the normalization stated in
    // docs/design/benders_cut_algebra.md s1 and applied by pf_BendersCuts.
    // They are therefore ready to hand to pf_MakeFeasibilityCut() /
    // pf_MakeOptimalityCut() unchanged, which is exactly what
    // pf_EngineHighs_Parity_Tests does with them. An engine that filled these
    // in its own native orientation would be handing the cut algebra a sign
    // error, so normalizing is the ENGINE's job and is asserted, not assumed.
    //
    // THE FLAGS ARE NOT REDUNDANT WITH emptiness. `false` means NOT OBSERVED --
    // this engine did not report the quantity -- which is a different fact from
    // an empty vector, and the same distinction docs/design/workbench_contract.md
    // s2.7 draws for per-node provenance. A reader that
    // collapses them has invented evidence.
    //
    // WHO FILLS THEM: pf_Engine_Highs fills all three, pf_Engine_CuOpt the duals and
    // the reduced costs (it has no Farkas ray); clp, cbc and symphony leave every
    // one of them false/empty -- the Osi sites read duals off their own model,
    // which is what keeps the inherited lanes byte-stable.
    //-----------------------------------------------------------------

    /** True when `duals` is filled by the solve. */
    bool                hasDuals = false;
    /** One row dual per row, in this build's >= convention. */
    std::vector<double> duals;

    /** True when `ray` is filled -- i.e. a Farkas certificate is obtained. */
    bool                hasRay = false;
    /** One entry per row: the Farkas ray, oriented r >= 0 on >= rows. */
    std::vector<double> ray;

    /** True when `reducedCosts` is filled by the solve. */
    bool                hasReducedCosts = false;
    /** One reduced cost per column, in the model's column order. */
    std::vector<double> reducedCosts;
};

/**
 * A named solver engine: a bundle of solve verbs plus a truthful capability
 * snapshot. Stateless by construction -- see the header comment.
 *
 * The four verbs are virtual with REFUSING defaults rather than pure, so each
 * wrapper overrides only what its inventoried site actually does and a
 * miswired call fails loudly at the seam instead of silently solving nothing.
 * The refusing defaults of solveLp() and solveMip() clear their output result.
 */
class pf_SolverEngineBackend
{
public:
    virtual ~pf_SolverEngineBackend();

    /** The registry name: "clp", "cbc" or "symphony". */
    virtual const char* name() const = 0;

    /** What this wrapper actually exposes. Asserted in pf_SolverEngine_Tests. */
    virtual pf_EngineCaps caps() const = 0;

    /**
     * Construct an interface of this engine's kind, TRANSFERRING OWNERSHIP to
     * the caller. NULL when the engine holds no interface kind of its own.
     *
     * Sites: pf_BendersMaster::setup() (`new OsiClpSolverInterface()`,
     * log level 0, then OsiNameDiscipline 1) and
     * pf_SubprobService_Solver_Manager::setupResourceSubproblem().
     *
     * `nameDiscipline` is a parameter because the two Clp sites genuinely
     * differ -- the Benders master sets discipline 1 so getColName() returns the
     * file's own names, and the resource child does not -- and preserving that
     * difference exactly is what zero behaviour change means here.
     *
     * Implemented by clp. cbc returns NULL by design: it must own no model.
     */
    virtual OsiSolverInterface* createOsi(bool nameDiscipline);

    /**
     * Load an already-read CoinMpsIO into the caller's model.
     *
     * Sites: pf_BendersMaster::setup() and
     * pf_SubprobService_Solver_Manager::setupResourceSubproblem() -- the same
     * five arguments in the same order followed by the same setObjSense(1.0).
     * Both read through CoinMpsIO rather than Osi::readMps() so the file's own
     * column names survive. Implemented by clp.
     */
    virtual pf_Status loadFromMps(OsiSolverInterface& model, const CoinMpsIO& mps);

    /**
     * Load the caller's model from a SYMPHONY-style argv.
     *
     * Site: pf_SubprobService_Solver_Manager::runSymphony() (parseCommandLine then
     * loadProblem). Implemented by symphony.
     */
    virtual pf_Status loadFromArgv(OsiSolverInterface& model, int argc, char** argv);

    /**
     * Solve the caller's model as an LP, warm when asked.
     *
     * Sites: pf_BendersMaster::solveMaster() (resolve when rows exist and the
     * previous solve proved optimal, initialSolve otherwise) and
     * pf_SubprobService_Solver_Manager::runResourceSolve() (resolve once solved
     * before, initialSolve the first round). The warm/cold DECISION stays at the
     * call site, because the master asks "are there rows and did the last solve
     * prove optimal" and the child asks "have I solved before", and those are
     * not the same question. Implemented by clp.
     */
    virtual pf_Status solveLp(OsiSolverInterface& model, bool warmStart, pf_EngineSolveResult& out);

    /**
     * Solve the caller's model as a MIP.
     *
     * Sites: pf_BendersMaster::solveMaster(), where cbc builds a FRESH CbcModel
     * over the master's Clp interface every round; and
     * pf_SubprobService_Solver_Manager::runSymphony(), where symphony calls
     * branchAndBound() on its own long-lived interface after re-stamping the
     * objective. Implemented by cbc and by symphony, and they mean different
     * things by "solve this model" for the lifetime reasons in the header.
     */
    virtual pf_Status solveMip(OsiSolverInterface& model, pf_EngineSolveResult& out);

    /**
     * Whether this engine leaves its answers ON THE CALLER'S MODEL.
     *
     * It exists because the consumption branch cannot be written honestly
     * without it. A resource child takes duals/ray "from the result when the
     * engine filled them, otherwise read the model via the existing Osi
     * helpers". Read
     * literally, `otherwise` is a trap: an engine that solved a COPY and
     * reported no certificate would send the branch to
     * pf_FarkasRayFromSolver() on a model that is never solved, and the
     * garbage that came back would be indistinguishable from a real Farkas
     * ray. That is precisely the invented evidence pf_EngineSolveResult's
     * flags exist to prevent -- `false` there means NOT OBSERVED, and reading
     * an unsolved model is not a way to observe it.
     *
     * So the fallback is gated on this predicate rather than on emptiness:
     *
     *     hasRay          -> take the certificate from the RESULT
     *     solvesCallerModel() -> read it off the model (the clp path,
     *                            byte-unchanged)
     *     neither         -> report that no certificate is obtained
     *
     * TRUE for clp, cbc and symphony: all three solve the interface they are
     * handed, which is why every Osi call site could always read its answers
     * back off it. FALSE for highs alone: pf_Engine_Highs reads the caller's
     * model, solves a HighsLp copy, and leaves the caller's model untouched
     * (docs/design/engine_highs.md section 5), so after a highs solve there is
     * nothing on that model to read.
     *
     * The default is TRUE because it is what every engine written before this
     * pass does, so an engine added later that solves a copy has to SAY so --
     * the same reason the caps() bits are answered by the wrapper rather than
     * inferred.
     */
    virtual bool solvesCallerModel() const;

    /**
     * THE REQUEST'S TIME LIMIT, in wall-clock seconds,
     * for the solves this instance is asked to make; 0 sets none. An engine is
     * a fresh instance per solve (the header's rule), so this field is the
     * request: the price leaf sets it from its own module's
     * pf.limits.engineTimeLimitSeconds before the solve it limits, and never
     * on a certification re-solve. A wrapper sets its engine's own limit ONLY
     * when it is positive (HiGHS time_limit on a MIP solve, Cbc
     * setMaximumSeconds on elapsed time, SYMPHONY time_limit, Clp
     * setMaximumWallSeconds on the solve of a copy) and reports a stop there
     * in pf_EngineSolveResult::timeLimit; with 0 every wrapper sets no
     * limit. The limit is the REQUEST's, on either verb: a further solve a
     * wrapper makes inside the request -- the probe that decides a finished
     * search with no solution -- runs under what the limit leaves
     * (pf_EngineLimitLeft), and a probe the limit ended decides nothing.
     */
    double timeLimitSeconds = 0.0;

    /**
     * THE REQUEST'S OPTIMALITY TOLERANCE for a MIP solve; 0 asks for none. A positive one is the dual feasibility
     * tolerance the search holds its LPs to (Cbc's tree through OsiDualTolerance, HiGHS's dual_feasibility_tolerance).
     * The integer resource master sets it from its loop's tolerance (pf_BendersMaster::solveMaster); every other role
     * leaves it 0, and with 0 a wrapper sets nothing and the engine's own default stands. Either way a MIP solve states
     * the value it held its LPs to in pf_EngineSolveResult::optimalityTolerance.
     */
    double optimalityTolerance = 0.0;

protected:
    pf_SolverEngineBackend();

private:
    pf_SolverEngineBackend(const pf_SolverEngineBackend&);
    pf_SolverEngineBackend& operator=(const pf_SolverEngineBackend&);
};

/**
 * A steady-clock reading in seconds, shared by every seam site so the three
 * files measure a solve the same way rather than three ways that agree today.
 */
double pf_EngineClockSeconds();

/**
 * The ONE structured line this seam emits per solve: {engine, role, ms}.
 *
 * PF_LOG only -- never stdout. Every harness lane parses service stdout, and
 * several assert on exact line counts, so a printf here would be a behaviour
 * change dressed as observability. The structured stream is where a stamp can
 * be added without moving a single byte the lanes read.
 *
 * `role` names the call site rather than the engine, because "which engine ran"
 * is already the first field and the question a reader actually has is which of
 * the four sites produced the line.
 */
void pf_LogEngineSolve(const char* engineName,
                       const char* role,
                       double startedAtSeconds,
                       pf_EngineStatus status);

//=====================================================================
// CERTIFICATION.
//
// WHAT A GUARANTEE ACTUALLY ASKS. solver.guarantee (docs/design/
// workbench_contract.md s2.6) says: this answer must be CERTIFIED. That is
// askable because pf_EngineCaps carries proofStatuses: HiGHS answers it
// truthfully, and cuopt answers it FALSE. This is where it is asked.
//
// THE GATE IS THE ROUND'S PROOF STATUS, NOT THE ENGINE'S NAME.
//
// The tempting shape is a list of "candidate" engine names -- highs and cuopt --
// checked against a list of "exact" ones. It is rejected: a hardcoded name
// list is a claim about the
// engines that no capability bit backs, and it goes stale the moment an engine
// is added. The predicate below asks caps().proofStatuses instead, which is a
// bit each wrapper already answers about ITSELF and which pf_SolverEngine_Tests
// already asserts against the naked path.
//
// What falls out of that is exactly the behaviour wanted, without
// naming anybody:
//
//   clp, cbc, symphony   proofStatuses TRUE  -> an Optimal round is PROVED, so
//                        certification never fires and every inherited lane is
//                        byte-stable BY CONSTRUCTION rather than by exemption.
//   highs                proofStatuses TRUE  -> proved on its own, which is why
//                        the certify lane needs PF_PRICING_FORCE_UNPROVEN to
//                        reach the uncertified branch on CPU at all.
//   cuopt                proofStatuses FALSE -> EVERY empty round is unproven,
//                        because the documented C API's status vocabulary is not
//                        one this build has ever measured (engine_cuopt.md s2.2).
//
// A NON-OPTIMAL STATUS IS NEVER PROVED, whatever the engine claims. A time
// limit, an iteration limit or an abandoned solve can all leave a status that
// is not a proof of anything, and reading "no improving column" off one of them
// is how a column-generation loop declares convergence it never reached.
//=====================================================================

/** The closed proofStatus vocabulary (workbench_contract.md s2.7). */
extern const char* const PF_PROOF_STATUS_PROVED;
extern const char* const PF_PROOF_STATUS_UNPROVEN;
extern const char* const PF_PROOF_STATUS_NOT_APPLICABLE;

/**
 * What is left of a request's time limit for a further solve the adapter makes inside the same request (the
 * probe that decides a finished search with no solution). 0 where the request set no limit: the further solve
 * then runs under none, as the first did. Otherwise what the limit leaves after `elapsedSeconds`, and never less
 * than a millisecond: a limit already spent is still a limit, and the further solve stops at once.
 */
inline double pf_EngineLimitLeft(double timeLimitSeconds, double elapsedSeconds)
{
    if (!(timeLimitSeconds > 0.0)) return 0.0;
    const double left = timeLimitSeconds - elapsedSeconds;
    return (left > 1.0e-3) ? left : 1.0e-3;
}

/**
 * Whether this solve, by this engine, is an EXACT PROOF of what it reports.
 *
 * True only when the engine reports proof statuses at all AND this particular
 * solve reached Optimal. Both halves are load-bearing -- see the block above.
 */
bool pf_EngineSolveIsProven(const pf_EngineCaps& caps, pf_EngineStatus status);

/**
 * The same question, answered in the envelope's proofStatus vocabulary.
 *
 * Never returns "not_applicable": that value belongs to a node for which the
 * question does not arise, and a node that ran a solve is not one of them. The
 * caller decides when "not_applicable" is right; this function only distinguishes
 * proved from unproven.
 */
const char* pf_EngineProofStatusFor(const pf_EngineCaps& caps, pf_EngineStatus status);

/**
 * THE ONE structured line a certification decision emits, on the PF_LOG stderr
 * stream ONLY (R5 -- every harness lane parses service stdout and several assert
 * on exact line counts).
 *
 * This is the evidence tests/e2e/assert_pfe_certify.sh reads. `trigger` says what
 * made the round uncertified, `outcome` says what the certification solve
 * concluded, and both are short stable tokens rather than prose because an assert
 * script greps them.
 */
void pf_LogCertification(const char* role,
                         const char* candidateEngine,
                         const char* certifyingEngine,
                         const char* trigger,
                         const char* outcome);

/**
 * THE ONE structured line a ray-capability fallback emits. Same stream, same
 * reason. `sourceEngine` is the cut's SOURCE-ENGINE TAG: the engine that
 * actually produced the certificate the cut is built from, which is never the
 * engine the binding named on this path.
 */
void pf_LogRayFallback(const char* role,
                       const char* rayIncapableEngine,
                       const char* sourceEngine,
                       const char* outcome);

/**
 * The named registry.
 *
 * Three names, and "dip" is not one of them for the reason at the top of this
 * header. Resolution is by exact lowercase name -- the value the binding
 * already parsed into pf.solver.engine, which today is always the role default,
 * so resolution is an identity map and the seam changes no selection.
 */
class pf_SolverEngineRegistry
{
public:
    /** NULL for an unknown name; the caller decides whether that is fatal. */
    static std::unique_ptr<pf_SolverEngineBackend> create(const std::string& engineName);

    static bool isRegistered(const std::string& engineName);

    /**
     * Whether a document naming this engine may actually RUN today.
     *
     * Registered and executable are two different facts: a registered engine
     * may still be unable to run on this machine. cuopt is executable only
     * when its availability probe (pf_Engine_CuOpt::probeOk()) succeeds; every
     * other registered engine is executable. Collapsing the
     * two would force a choice between shipping an unproven engine and hiding
     * a proven one, and the registry would stop being able to describe the
     * state the build is actually in.
     *
     * describeAll() reports it per engine as "executable", so a consumer
     * can explain a refusal by pointing at the snapshot
     * rather than by hard-coding a second list of names that would drift.
     */
    static bool isExecutable(const std::string& engineName);

    /** Registered names in a constant, sorted order, so a snapshot is stable. */
    static std::vector<std::string> names();

    /** Capabilities of every registered engine, as a deterministic JSON object. */
    static std::string describeAll();
};

#endif   // PF_SOLVER_ENGINE_H
