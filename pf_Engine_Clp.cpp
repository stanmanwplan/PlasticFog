//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// The Clp wrapper. Every statement here stands for an inventoried call
// site; the site is named above each block and the sequencing is the site's.

#include "pf_Engine_Clp.h"

#include "pf_EngineCapabilityFacts.h"

#include <coin/CoinMpsIO.hpp>
#include <coin/OsiClpSolverInterface.hpp>

#include <vector>

namespace
{

pf_Error makeClpError(const char* code, std::string message)
{
    pf_Error error;
    error.severity = pf_ErrorSeverity::Error;
    error.category = pf_ErrorCategory::Solver;
    error.code = code ? code : pf_ErrorCodes::GeneralFailure;
    error.message = std::move(message);
    return error;
}

/**
 * THE LOCALITY RULE, and the one function that enforces it.
 *
 * Every proven status, the objective and the
 * primal are read HERE, off an OsiClpSolverInterface this engine has just
 * solved, and off nothing else -- never off the CALLER'S
 * OsiSolverInterface, whatever kind that happens to be. At a price child
 * that is an OsiSymSolverInterface, whose isProvenDualInfeasible() is
 *
 *     throw CoinError("Error: Function not implemented",
 *                     "isProvenDualInfeasible", "OsiSymSolverInterface");
 *
 * (OsiSymSolverInterface.hpp, isProvenDualInfeasible()), unconditionally and by
 * design. Nothing catches it, so asking it TERMINATES the child process
 * (measured: "terminate called after throwing an instance of 'CoinError'" in
 * sub1.err and sub2.err with ZERO engine stamps emitted).
 *
 * THE RULE THE COPY-AND-RETURN CONTRACT IMPLIES: an engine determines status, solution and duals
 * from ITS OWN solved instance ONLY, never from the caller's container. A
 * container's status vocabulary is its own subtype's business -- it may throw,
 * and OsiSym's does -- so "the model belongs to the caller" (pf_SolverEngine.h)
 * carries a LOCALITY clause: the caller's model may be READ for data before a
 * solve, and may never be ASKED what a solve concluded.
 *
 * The order of precedence below, and the unconditional objective/primal read
 * under it, are the inventoried sites' own.
 */
void readClpAnswer(OsiClpSolverInterface& solved, pf_EngineSolveResult& out)
{
    // The status predicates the two sites branch on, read in the sites' own
    // order of precedence: primal infeasibility first (it is the feasibility-cut
    // path at the child and the "feasible stays false" path at the master), then
    // dual infeasibility (an unbounded master before the first optimality cut),
    // then optimality.
    if (solved.isProvenPrimalInfeasible())
    {
        out.status = pf_EngineStatus::PrimalInfeasible;
        return;
    }
    if (solved.isProvenDualInfeasible())
    {
        out.status = pf_EngineStatus::DualInfeasible;
        return;
    }
    // OBJECTIVE AND PRIMAL ARE READ WHETHER OR NOT OPTIMALITY IS PROVEN, and
    // that is a faithfulness requirement rather than a convenience. The
    // Benders LP master reads them only on Optimal, as its MIP arm
    // does, so the status is what decides there; a caller that wants an
    // unproven solve's numbers still has them, and a wrapper that blanked them
    // would decide for every caller what only the status should. The status
    // distinguishes the two cases, which is what the resource child needs.
    out.status = solved.isProvenOptimal()
        ? pf_EngineStatus::Optimal
        : pf_EngineStatus::Unknown;

    out.objective = solved.getObjValue();

    const double* const solution = solved.getColSolution();
    if (solution != NULL)
    {
        out.primal.assign(solution, solution + solved.getNumCols());
    }
}

/**
 * Translate a bound across two libraries' infinities, by comparison rather than
 * by assignment -- the rule pf_Engine_Highs states at its own toHighsBound():
 * both constants are 1e30-ish in this build and nothing guarantees they stay
 * equal, and a divergence must produce a correct bound rather than a finite one
 * that silently constrains the model. SYMPHONY's infinity is whatever
 * sym_get_infinity() returns (OsiSymSolverInterface.cpp, getInfinity()); Clp's
 * is COIN_DBL_MAX (OsiClpSolverInterface.hpp, the OsiClpInfinity constant).
 */
double toClpBound(double value, double callerInfinity, double clpInfinity)
{
    if (value >=  callerInfinity) return  clpInfinity;
    if (value <= -callerInfinity) return -clpInfinity;
    return value;
}

} // namespace

pf_Engine_Clp::pf_Engine_Clp()
{
}

pf_Engine_Clp::~pf_Engine_Clp()
{
}

const char* pf_Engine_Clp::name() const
{
    return "clp";
}

pf_EngineCaps pf_Engine_Clp::caps() const
{
    pf_EngineCaps caps;
    caps.lp              = true;    // initialSolve/resolve, both sites
    caps.mip             = false;   // an integral master is handed to cbc instead
    caps.duals           = true;    // pf_RowDualsFromSolver reads getRowPrice()
    caps.reducedCosts    = true;    // getReducedCost() is carried by the interface
    // ASKED, NOT RESTATED. The bit itself lives in
    // pf_EngineCapabilityFacts.h because pf_ProblemInput.cpp needs the same
    // answer at validation time and cannot link this layer to get it. Two
    // agreeing constants could drift silently; one function cannot.
    caps.dualRays        = pf_EngineNameSupportsDualRays("clp");   // pf_FarkasRayFromSolver reads getDualRays()
    caps.warmStartPrimal = true;    // resolve() after initialSolve(), both sites
    caps.warmStartDual   = true;    // the basis Clp keeps serves both directions
    caps.mipStarts       = false;   // no site supplies one; clp has no MIP to start
    caps.proofStatuses   = true;    // isProvenOptimal / isProvenPrimalInfeasible
    caps.deterministic   = true;    // single-threaded simplex, same answer per run
    caps.gpu             = false;
    return caps;
}

OsiSolverInterface* pf_Engine_Clp::createOsi(bool nameDiscipline)
{
    // The construction pf_BendersMaster::setup() and
    // pf_SubprobService_Solver_Manager::setupResourceSubproblem() ask for.
    OsiClpSolverInterface* const created = new OsiClpSolverInterface();
    created->messageHandler()->setLogLevel(0);

    if (nameDiscipline)
    {
        // Osi defaults to discipline 0, under which getColName() synthesizes
        // "C0000" placeholders and the model's real names are never read back.
        // Every cut the Benders master installs is resolved BY NAME, so it sets
        // discipline 1. The resource child does not, and passing the flag rather
        // than always setting it is what keeps the two sites exactly as they were.
        created->setIntParam(OsiNameDiscipline, 1);
    }

    return created;
}

pf_Status pf_Engine_Clp::loadFromMps(OsiSolverInterface& model, const CoinMpsIO& mps)
{
    // The load pf_BendersMaster::setup() and
    // pf_SubprobService_Solver_Manager::setupResourceSubproblem() ask for: the
    // same five arguments in the same order followed by the same
    // setObjSense(1.0).
    //
    // const_cast because CoinMpsIO's accessors are non-const in this vendored
    // release while the load itself only reads through them. Taking the
    // parameter by const reference states the intent that survives the cast.
    CoinMpsIO& source = const_cast<CoinMpsIO&>(mps);

    const CoinPackedMatrix* const byColumn = source.getMatrixByCol();
    if (byColumn == NULL)
    {
        return pf_Status::failure(makeClpError(
            pf_ErrorCodes::InvalidData,
            "The model carries no column matrix to load."));
    }

    model.loadProblem(
        *byColumn,
        source.getColLower(), source.getColUpper(), source.getObjCoefficients(),
        source.getRowLower(), source.getRowUpper());
    model.setObjSense(1.0);

    return pf_Status::success();
}

pf_Status pf_Engine_Clp::solveLp(OsiSolverInterface& model, bool warmStart, pf_EngineSolveResult& out)
{
    out = pf_EngineSolveResult();

    // The solve pf_BendersMaster::solveMaster() and
    // pf_SubprobService_Solver_Manager::runResourceSolve() ask for. Both sites
    // reduce to the same two calls; the DECISION between them stays at the
    // site, because the master asks "are there rows and did the last solve
    // prove optimal" and the child asks "have I solved before", and those are
    // not the same question.
    //
    // WHICH INSTANCE THIS ENGINE IS ENTITLED TO ASK.
    //
    // dynamic_cast rather than static_cast, for pf_Engine_Cbc's reason at its
    // own downcast: OsiClpSolverInterface derives from OsiSolverInterface
    // VIRTUALLY, so the downcast has to go through the runtime type.
    //
    // BOTH INVENTORIED Clp SITES TAKE THE ARM BELOW. The Benders master and
    // the resource child each hold an
    // interface this engine's own createOsi() built, so `own` is `&model`, the
    // two solve calls are the same two calls on the same object, and every
    // status predicate resolves through the same Clp vtable it always resolved
    // through. Their duals stay readable off their own model, which is what
    // solvesCallerModel() promises about them and what the consumption
    // branch relies on.
    OsiClpSolverInterface* const own = dynamic_cast<OsiClpSolverInterface*>(&model);
    if (own != NULL)
    {
        // The leaf's declared engine
        // limit on the caller's own container too (a resource child's recourse
        // model), as on the copy below -- set only when one is requested and
        // restored after the solve, so a container with no declared limit (the
        // Benders master's own LP, every reference document) solves with none.
        // A stop there is status 3 / secondary 9, reported as timeLimit.
        ClpSimplex* const simplex = own->getModelPtr();
        double previousWallSeconds = 0.0;
        (void)simplex->getDblParam(ClpMaxWallSeconds, previousWallSeconds);
        if (timeLimitSeconds > 0.0)
        {
            simplex->setMaximumWallSeconds(timeLimitSeconds);
        }
        if (warmStart)
        {
            own->resolve();
        }
        else
        {
            own->initialSolve();
        }
        if (timeLimitSeconds > 0.0)
        {
            out.timeLimit = simplex->status() == 3 && simplex->secondaryStatus() == 9;
            (void)simplex->setDblParam(ClpMaxWallSeconds, previousWallSeconds);   // the stored value back, as it is
        }

        readClpAnswer(*own, out);
        return pf_Status::success();
    }

    //-----------------------------------------------------------------
    // A CONTAINER OF ANOTHER ENGINE'S KIND: READ IT, SOLVE A COPY OF IT.
    // docs/design/engine_runtime.md s2 says what an engine does here -- "A
    // selected engine that is not the container's kind performs its solve by
    // READING the container" -- and pf_Engine_Highs and pf_Engine_CuOpt both do
    // exactly that, as this engine does: the LP price dispatch hands it the
    // price container, an OsiSymSolverInterface, and driving IT and then asking
    // IT what had happened would be wrong.
    //
    // EVERY READ BELOW HAPPENS BEFORE ANY SOLVE BEGINS, which is the other half
    // of the locality rule: reading the caller's model for DATA is what this
    // arm is for; asking it what a solve CONCLUDED is what it must never do.
    //
    // THE READ SET IS DELIBERATELY THE ONE pf_Engine_Highs ALREADY USES on this
    // same container at this same site (buildHighsLp): getMatrixByRow,
    // getColLower/Upper, getObjCoefficients, getRowLower/Upper, getObjSense,
    // getInfinity. Every one of them is MEASURED against an
    // OsiSymSolverInterface rather than assumed to work on one, because the
    // highs leg of the gated smoke lane solves this very instance to 6.0
    // through them.
    //-----------------------------------------------------------------
    const int columns = model.getNumCols();
    const int rows    = model.getNumRows();
    if (columns <= 0 || rows <= 0)
    {
        // An honest refusal, and the case it refuses is one no site produces: a
        // foreign container with no columns holds no model, and one with no rows
        // is a bounds-only problem that this build never prices. Refusing beats
        // inventing an empty matrix to load.
        return pf_Status::failure(makeClpError(
            pf_ErrorCodes::InvalidState,
            "Clp was handed a container of another engine's kind that carries no rows or "
            "no columns to copy."));
    }

    const CoinPackedMatrix* const byRow      = model.getMatrixByRow();
    const double* const           objective  = model.getObjCoefficients();
    const double* const           lowerBound = model.getColLower();
    const double* const           upperBound = model.getColUpper();
    const double* const           rowLowerIn = model.getRowLower();
    const double* const           rowUpperIn = model.getRowUpper();
    if (byRow == NULL || objective == NULL || lowerBound == NULL || upperBound == NULL
        || rowLowerIn == NULL || rowUpperIn == NULL)
    {
        return pf_Status::failure(makeClpError(
            pf_ErrorCodes::InvalidState,
            "The model handed to Clp exposes no readable matrix or bounds."));
    }

    OsiClpSolverInterface owned;

    // The log level createOsi() sets, for the reason it sets it: R5 -- every
    // harness lane parses service stdout and several assert on exact line
    // counts, so a Clp banner there would be a behaviour change dressed as
    // observability.
    owned.messageHandler()->setLogLevel(0);

    const double callerInfinity = model.getInfinity();
    const double clpInfinity    = owned.getInfinity();

    std::vector<double> columnLower(static_cast<std::size_t>(columns), 0.0);
    std::vector<double> columnUpper(static_cast<std::size_t>(columns), 0.0);
    for (int j = 0; j < columns; ++j)
    {
        columnLower[static_cast<std::size_t>(j)] = toClpBound(lowerBound[j], callerInfinity, clpInfinity);
        columnUpper[static_cast<std::size_t>(j)] = toClpBound(upperBound[j], callerInfinity, clpInfinity);
    }

    std::vector<double> rowLower(static_cast<std::size_t>(rows), 0.0);
    std::vector<double> rowUpper(static_cast<std::size_t>(rows), 0.0);
    for (int i = 0; i < rows; ++i)
    {
        rowLower[static_cast<std::size_t>(i)] = toClpBound(rowLowerIn[i], callerInfinity, clpInfinity);
        rowUpper[static_cast<std::size_t>(i)] = toClpBound(rowUpperIn[i], callerInfinity, clpInfinity);
    }

    // Rows are carried across as the caller wrote them -- lower/upper pairs, no
    // negation -- so no sign convention is decided here. ClpModel::loadProblem
    // takes a row-ordered CoinPackedMatrix and reverse-orders its own copy
    // (ClpModel.cpp), so the row-wise read above needs no transposition.
    owned.loadProblem(*byRow, &columnLower[0], &columnUpper[0], objective,
        &rowLower[0], &rowUpper[0]);

    // The sense is translated the way pf_Engine_Highs translates it, and the
    // comparison is load-bearing rather than defensive: OsiSymSolverInterface::
    // getObjSense() returns 0 when SYMPHONY declines to answer
    // (OsiSymSolverInterface.cpp), and 0 is not a sense Clp
    // understands.
    owned.setObjSense((model.getObjSense() < 0.0) ? -1.0 : 1.0);

    // warmStart IS NOT HONOURED ON THIS ARM, and is not silently believed
    // either. This instance is constructed a dozen lines ago and holds no
    // basis; the caller's basis, if it has one, belongs to a solver that is not
    // this one. The generalized fresh-instance rule (engine_runtime.md s2.1) is
    // what makes initialSolve() the only correct call here.
    (void)warmStart;
    // The leaf's declared engine limit on this copy, only when
    // one is requested, on wall-clock time. Clp stops with status 3 and
    // secondary status 9 there, which is reported as timeLimit; without a
    // limit the solve has none.
    if (timeLimitSeconds > 0.0)
    {
        owned.getModelPtr()->setMaximumWallSeconds(timeLimitSeconds);
        owned.initialSolve();
        out.timeLimit = owned.getModelPtr()->status() == 3 && owned.getModelPtr()->secondaryStatus() == 9;
    }
    else
    {
        owned.initialSolve();
    }

    readClpAnswer(owned, out);

    // PUBLISH THE ANSWER ONTO THE CALLER'S MODEL, BECAUSE THIS ENGINE'S SEAM
    // ANSWER SAYS IT IS THERE.
    //
    // pf_SolverEngineBackend::solvesCallerModel() is TRUE for clp -- the base
    // default, and pf_Engine_Clp declares no override. The price child consumes
    // the priced column through m_OsiSymph.getColSolution() and SKIPS its own
    // publish block for exactly that reason
    // (pf_SubprobService_Solver_Manager::runSymphony()). On this arm that claim
    // would be false unless the answer is put where the claim says it is, and
    // R14's ratchet is to make a claim TRUE rather than to retire it -- the same
    // move pf_Engine_Symphony's solveLp() makes for its caps().lp.
    //
    // THIS IS THE ONLY CALL THIS FUNCTION MAKES ON THE CALLER'S CONTAINER AFTER
    // THE SOLVE, IT IS A WRITE, AND IT DETERMINES NOTHING. No status, no
    // solution and no dual is ever read back from it; the locality rule is about
    // what an engine BELIEVES, and this line only publishes what the engine has
    // already concluded on its own instance. setColSolution() is the same verb
    // the price child itself uses to publish a copy-solving engine's answer into
    // this same container (in runSymphony()), measured working against an
    // OsiSymSolverInterface on the cuopt leg of the gated smoke lane.
    //
    // THE ALTERNATIVE, NAMED RATHER THAN QUIETLY PASSED OVER: a
    // solvesCallerModel() override that answered per call. It would need a
    // declaration in pf_Engine_Clp.h, and it would still have to answer TRUE
    // for the two inventoried Clp sites whose duals are read straight off
    // their model.
    if (static_cast<int>(out.primal.size()) == columns)
    {
        model.setColSolution(out.primal.data());
    }
    else if (out.status == pf_EngineStatus::Optimal || out.status == pf_EngineStatus::Unknown)
    {
        // A solve that produced values but not one per column is a refusal, not
        // a partial publish: a short buffer written into the container would
        // leave the tail holding whatever it held before.
        return pf_Status::failure(makeClpError(
            pf_ErrorCodes::InvalidState,
            "Clp solved a copy of the caller's model and produced a column solution of the "
            "wrong length, so nothing was published."));
    }

    return pf_Status::success();
}
