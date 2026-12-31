//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// The Cbc wrapper. See pf_Engine_Cbc.h for why this class owns no model.

#include "pf_Engine_Cbc.h"

#include "pf_EngineCapabilityFacts.h"

#include <coin/CbcModel.hpp>
#include <coin/OsiClpSolverInterface.hpp>

#include <cstddef>
#include <vector>

namespace
{

pf_Error makeCbcError(const char* code, std::string message)
{
    pf_Error error;
    error.severity = pf_ErrorSeverity::Error;
    error.category = pf_ErrorCategory::Solver;
    error.code = code ? code : pf_ErrorCodes::GeneralFailure;
    error.message = std::move(message);
    return error;
}

// pf_Engine_Clp.cpp's helper of the same name, for the same reason: a bound the
// caller writes as ITS infinity is carried across as Clp's, and every finite
// bound is carried across unchanged.
double toClpBound(double value, double callerInfinity, double clpInfinity)
{
    if (value >=  callerInfinity) return  clpInfinity;
    if (value <= -callerInfinity) return -clpInfinity;
    return value;
}

// THE TREE, shared by both arms of solveMip() so that the Clp-held master and a
// copy of a foreign container are solved by the identical statements with the
// identical parameters. `clp` is the instance the tree is built over; the
// caller's container is never handed to it.
// THE COMPLETED SEARCH THAT FOUND NOTHING, DECIDED. A Cbc
// tree that finishes (status 0, secondary 0) with no incumbent answers
// isProvenInfeasible() -- and so does a tree over an UNBOUNDED relaxation:
// measured on unb-dw's block, Cbc ends status 0, secondary 0, no incumbent,
// bestObjective 1e50, isProvenDualInfeasible() false, and never sets the
// secondary 7 that predicate reads. A finished search that found no solution
// proves infeasibility only over a relaxation that is bounded, so it is
// probed, on copies of the caller's model (never the caller's model):
//
//   1. the LP relaxation (integrality dropped), Clp: infeasible or optimal
//      (bounded) -> the finished search is a proof: PrimalInfeasible;
//   2. unbounded -> the MIP with a ZERO objective (bounded, so its finished
//      search is a proof either way): an incumbent -> the MIP is feasible
//      with an unbounded relaxation, UNBOUNDED for rational data:
//      DualInfeasible (the named unbounded terminal at a price leaf, MasterVerdict
//      Unbounded at a master); none -> PrimalInfeasible.
//
// Anything else cannot decide: Unknown, the failure path, and one
// solver.unbounded_probe record. Reached only from that one outcome.
//
// THE PROBE'S SOLVES ARE THE REQUEST'S. limitSeconds is what the request's time
// limit leaves (0: the request set none): both solves run under it, the second
// under what the first left, and a probe a limit ended decides nothing -- Unknown,
// with limitEnded set so the caller reports the stop as the request's.
pf_EngineStatus probeCompletedEmptySearch(const OsiClpSolverInterface& clp, double limitSeconds, bool& limitEnded)
{
    const int columns = clp.getNumCols();
    limitEnded = false;
    const double probeStarted = pf_EngineClockSeconds();

    OsiClpSolverInterface relaxation(clp);
    relaxation.messageHandler()->setLogLevel(0);
    for (int j = 0; j < columns; ++j) relaxation.setContinuous(j);
    if (limitSeconds > 0.0) relaxation.getModelPtr()->setMaximumWallSeconds(limitSeconds);
    relaxation.initialSolve();
    const char* relaxed = "unknown";
    if (relaxation.isProvenPrimalInfeasible())    relaxed = "infeasible";
    else if (relaxation.isProvenOptimal())        relaxed = "optimal";
    else if (relaxation.isProvenDualInfeasible()) relaxed = "unbounded";

    const char* feasibility = "not_run";
    pf_EngineStatus verdict = pf_EngineStatus::Unknown;
    if (relaxation.isProvenPrimalInfeasible() || relaxation.isProvenOptimal())
    {
        verdict = pf_EngineStatus::PrimalInfeasible;
    }
    else if (relaxation.isProvenDualInfeasible())
    {
        OsiClpSolverInterface zero(clp);
        zero.messageHandler()->setLogLevel(0);
        for (int j = 0; j < columns; ++j) zero.setObjCoeff(j, 0.0);
        CbcModel feasibilityTree(zero);
        feasibilityTree.setLogLevel(0);
        feasibilityTree.messageHandler()->setLogLevel(0);
        if (limitSeconds > 0.0)
        {
            const double spent = pf_EngineClockSeconds() - probeStarted;
            feasibilityTree.setUseElapsedTime(true);
            feasibilityTree.setMaximumSeconds(pf_EngineLimitLeft(limitSeconds, spent));
        }
        feasibilityTree.branchAndBound();
        if (feasibilityTree.isProvenOptimal() && feasibilityTree.bestSolution() != NULL)
        {
            feasibility = "feasible";
            verdict = pf_EngineStatus::DualInfeasible;
        }
        else if (feasibilityTree.isProvenInfeasible())
        {
            feasibility = "infeasible";
            verdict = pf_EngineStatus::PrimalInfeasible;
        }
        else
        {
            feasibility = "unknown";
            if (limitSeconds > 0.0 && feasibilityTree.isSecondsLimitReached())
            {
                feasibility = "time_limit";
                limitEnded = true;
            }
        }
    }
    else if (limitSeconds > 0.0 && relaxation.getModelPtr()->status() == 3
             && relaxation.getModelPtr()->secondaryStatus() == 9)
    {
        relaxed = "time_limit";   // Clp's stop on its wall limit: the relaxation proved nothing
        limitEnded = true;
    }

    if (verdict == pf_EngineStatus::Unknown)
    {
        PF_LOG_WARNING_NATIVE(
            pf_ErrorCategory::Solver,
            pf_ErrorCodes::SolverUnboundedProbe,
            "engine=cbc; relaxation=" << relaxed << "; feasibility=" << feasibility
                << "; verdict=unknown",
            "Cbc finished its search with no solution and the probe could not decide whether the "
            "MIP is infeasible or unbounded.");
    }
    return verdict;
}

// timeLimitSeconds is the request's (0: none). A positive one limits the tree on
// elapsed time -- pf_CbcExitToOutcome() reports isSecondsLimitReached() as
// timeLimit and carries an incumbent found before it -- and what it leaves
// limits the probe. optimalityTolerance is the request's too (0: none): a positive
// one is the dual feasibility tolerance the tree's LPs are solved to. The value the
// tree solved with is stated in out.optimalityTolerance.
void solveFreshTree(OsiClpSolverInterface& clp, double timeLimitSeconds, double optimalityTolerance,
                    pf_EngineSolveResult& out)
{
    const double started = pf_EngineClockSeconds();

    // A FRESH TREE, EVERY TIME. This local is the whole fresh-instance rule.
    CbcModel tree(clp);
    tree.setLogLevel(0);
    tree.messageHandler()->setLogLevel(0);
    if (optimalityTolerance > 0.0) tree.solver()->setDblParam(OsiDualTolerance, optimalityTolerance);
    double stated = 0.0;
    const bool statedRead = tree.solver()->getDblParam(OsiDualTolerance, stated);
    if (timeLimitSeconds > 0.0)
    {
        tree.setUseElapsedTime(true);
        tree.setMaximumSeconds(timeLimitSeconds);
    }
    tree.branchAndBound();

    pf_CbcExitToOutcome(tree, clp.getNumCols(), out);
    if (statedRead && stated > 0.0) out.optimalityTolerance = stated;

    // The one outcome the map leaves to the probe (above).
    if (out.status == pf_EngineStatus::Unknown && tree.isProvenInfeasible())
    {
        const double spent = pf_EngineClockSeconds() - started;
        bool limitEnded = false;
        out.status = probeCompletedEmptySearch(clp, pf_EngineLimitLeft(timeLimitSeconds, spent), limitEnded);
        if (limitEnded) out.timeLimit = true;
    }
}

} // namespace

// THE PROOF PREDICATES FIRST, IN CBC'S OWN ORDER.
//
// Deciding from `isProvenInfeasible() || bestSolution() == NULL` alone would
// turn a tree that stopped for any reason other than a proof into one of the
// two PROVEN statuses: an incumbent found before a
// limit would be "Optimal", and no incumbent before a limit "PrimalInfeasible"
// -- which the integral Benders master publishes as "the accumulated
// feasibility cuts exclude every allocation". bestSolution() == NULL says only
// that no solution is FOUND.
//
// So each status is the one Cbc proved (CbcModel.cpp: isProvenOptimal,
// isProvenInfeasible and isProvenDualInfeasible all require status() == 0, a
// finished search), and everything else is Unknown with the limit that
// stopped it named: a node or solution limit sets iterationLimit (the
// result's one bit for a search capped by count), a seconds limit sets
// timeLimit, an abandoned solve sets abandoned. pf_EngineSolveIsProven()
// therefore answers UNPROVEN for all of them, from the status alone. An
// incumbent found before the limit is still carried -- objective, bound and
// primal -- because it is a real feasible point; what it is not is a proof.
//
// solveFreshTree() sets no limit, so on its tree a finished search is the
// only exit.
void pf_CbcExitToOutcome(const CbcModel& tree, int columns, pf_EngineSolveResult& out)
{
    const bool haveIncumbent = tree.bestSolution() != NULL;
    if (haveIncumbent)
    {
        out.objective = tree.getObjValue();
        out.bound     = tree.getBestPossibleObjValue();
        out.primal.assign(tree.bestSolution(), tree.bestSolution() + columns);
    }

    if (tree.isProvenOptimal() && haveIncumbent)
    {
        // A STOP ON THE GAP IS A PROOF ONLY WHERE THE GAP IS NOTHING (pf_CbcGapStopIsExact). Cbc reports a tree
        // that stopped because its incumbent came within the allowable gap of the best possible value as a
        // finished search (secondary status 2). A tree stopped on a gap wider than arithmetic holds an
        // incumbent and a bound, not a proof: Unknown, with the gap stop named.
        if (tree.secondaryStatus() == 2 && !pf_CbcGapStopIsExact(out.objective, out.bound))
        {
            out.status = pf_EngineStatus::Unknown;
            out.targetGapReached = true;
            return;
        }
        out.status = pf_EngineStatus::Optimal;
        return;
    }
    // UNBOUNDED IS ASKED BEFORE INFEASIBLE, and infeasible is
    // a proof only when Cbc proved it. isProvenDualInfeasible() is status 0 with
    // secondaryStatus 7 (the root relaxation proved unbounded).
    // isProvenInfeasible() is status 0 with secondary 0 or 1 and no solution:
    // secondary 1 is the root relaxation PROVED infeasible, a proof; secondary
    // 0 is "the search finished and found nothing", which is a proof only over
    // a bounded relaxation -- and Cbc answers it for an unbounded one too (the
    // block above solveFreshTree(), measured). The map cannot tell those apart
    // from the tree alone, so that outcome is Unknown here; solveFreshTree(),
    // which holds the model, probes it.
    if (tree.isProvenDualInfeasible())
    {
        out.status = pf_EngineStatus::DualInfeasible;
        return;
    }
    if (tree.isProvenInfeasible())
    {
        // The site's "feasible stays false" return: no objective is published,
        // because a master that proved nothing has no objective to publish.
        out.status = (tree.secondaryStatus() == 1)
            ? pf_EngineStatus::PrimalInfeasible
            : pf_EngineStatus::Unknown;
        return;
    }

    out.status = pf_EngineStatus::Unknown;
    if (tree.isNodeLimitReached() || tree.isSolutionLimitReached()) out.iterationLimit = true;
    if (tree.isSecondsLimitReached()) out.timeLimit = true;
    if (tree.isAbandoned()) out.abandoned = true;
}

pf_Engine_Cbc::pf_Engine_Cbc()
{
}

pf_Engine_Cbc::~pf_Engine_Cbc()
{
}

const char* pf_Engine_Cbc::name() const
{
    return "cbc";
}

pf_EngineCaps pf_Engine_Cbc::caps() const
{
    pf_EngineCaps caps;
    // FALSE, AND FOR THE SAME REASON createOsi() RETURNS NULL. This engine
    // overrides solveMip() and nothing else, so an LP solve reaches
    // pf_SolverEngineBackend::solveLp()'s unconditional refusal -- which is
    // what pf_SolverEngine_Tests pins, and which is right: cbc owns no model
    // and does not solve an LP here. Advertising lp anyway is what made the
    // codec accept cbc where only an LP path exists, so a document validated
    // and set up and then failed on its FIRST solve with "Engine 'cbc' does
    // not solve an LP". The bit states what the adapter does.
    //
    // The integral master is untouched: caps.mip below is the capability this
    // engine really has, and pf_ProblemInput's resourceMaster and
    // priceSubproblem role tables still accept cbc for it.
    caps.lp              = false;
    caps.mip             = true;    // the integral Benders master
    // FALSE, AND THIS IS THE TRUTHFUL ANSWER RATHER THAN THE CONVENIENT ONE.
    // A branch-and-bound solve reports no dual certificate for the integer
    // program, and the wrapped site reads none. It is also exactly why integer
    // recourse is REFUSED at a resource child: the multipliers such a solve
    // reports certify nothing about the value function, so cuts built from them
    // would be invalid rather than weak.
    caps.duals           = false;
    caps.reducedCosts    = false;
    // One function, shared with the codec. See pf_Engine_Clp.cpp.
    caps.dualRays        = pf_EngineNameSupportsDualRays("cbc");
    // FALSE BY CONSTRUCTION. A fresh tree per solve is the rule this engine
    // enforces, so there is nothing across solves to warm-start FROM.
    caps.warmStartPrimal = false;
    caps.warmStartDual   = false;
    caps.mipStarts       = false;   // no site supplies one
    caps.proofStatuses   = true;    // isProvenOptimal / isProvenInfeasible (pf_CbcExitToOutcome)
    caps.deterministic   = true;    // single-threaded, no randomized restarts here
    caps.gpu             = false;
    return caps;
}

OsiSolverInterface* pf_Engine_Cbc::createOsi(bool)
{
    // NULL BY DESIGN, not by omission. Handing back an OsiCbcSolverInterface is
    // the arrangement known to be wrong: it caches a CbcModel at
    // first solve and rows added afterwards never reach the cache. The Benders
    // master holds its model in Clp and asks this engine only to solve it.
    return NULL;
}

pf_Status pf_Engine_Cbc::solveMip(OsiSolverInterface& model, pf_EngineSolveResult& out)
{
    out = pf_EngineSolveResult();

    // The solve pf_BendersMaster::solveMaster() asks for, dynamic_cast
    // included.
    //
    // dynamic_cast, not static_cast: OsiClpSolverInterface derives from
    // OsiSolverInterface VIRTUALLY, so a downcast has to go through the runtime
    // type. A fresh Cbc tree owns the solve. A Clp-held caller receives
    // its returned primal; a foreign caller is copied before that same
    // tree solve. Neither path exposes tree duals or an LP basis.
    OsiClpSolverInterface* const clp = dynamic_cast<OsiClpSolverInterface*>(&model);
    if (clp != NULL)
    {
        solveFreshTree(*clp, timeLimitSeconds, optimalityTolerance, out);
        const int columns = clp->getNumCols();
        if (!out.primal.empty() && static_cast<int>(out.primal.size()) == columns)
        {
            model.setColSolution(out.primal.data());
        }
        else if (out.status == pf_EngineStatus::Optimal && columns > 0)
        {
            return pf_Status::failure(makeCbcError(
                pf_ErrorCodes::InvalidState,
                "Cbc produced a column solution of the wrong length, so nothing was published."));
        }
        return pf_Status::success();
    }

    //-----------------------------------------------------------------
    // A CONTAINER OF ANOTHER ENGINE'S KIND:
    // READ IT, SOLVE A COPY OF IT.
    //
    // The price leaf's container is an OsiSymSolverInterface, and it stays
    // SYMPHONY's: pf_SubprobService_Solver_Manager's rule is that the binding's
    // engine decides WHO SOLVES the container, and a non-Osi engine does that by
    // READING it (docs/design/engine_runtime.md s2). pf_Engine_Clp::solveLp and
    // pf_Engine_Highs do the same; refusing at the cast above would fail a cbc
    // price leaf on every request.
    //
    // THE SHAPE IS pf_Engine_Clp's foreign-container arm, with two additions
    // a MIP needs: the integrality of every column is copied, and the copy is
    // solved by the same fresh tree the Clp-held master is solved by. The
    // resource master never reaches this arm -- it holds its model in the Clp
    // interface this engine's cast accepts.
    //
    // EVERY READ BELOW HAPPENS BEFORE ANY SOLVE BEGINS, and the read set is
    // pf_Engine_Clp's (which is pf_Engine_Highs'), plus isInteger(): data is read
    // off the caller's model, and what a solve CONCLUDED is never asked of it.
    //-----------------------------------------------------------------
    const int columns = model.getNumCols();
    const int rows    = model.getNumRows();
    if (columns <= 0 || rows <= 0)
    {
        return pf_Status::failure(makeCbcError(
            pf_ErrorCodes::InvalidState,
            "Cbc was handed a container of another engine's kind that carries no rows or "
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
        // The cast failure's old sentence, kept for the one case it still
        // describes: a container this engine cannot read at all.
        return pf_Status::failure(makeCbcError(
            pf_ErrorCodes::InvalidState,
            "The resource master is not held in the expected solver interface."));
    }

    OsiClpSolverInterface owned;

    // pf_Engine_Clp's log level for its owned copy, for its reason: service
    // stdout is parsed by the lanes, so no Clp banner may reach it.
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

    // Rows as the caller wrote them; ClpModel::loadProblem takes a row-ordered
    // matrix, so the row-wise read needs no transposition (pf_Engine_Clp).
    owned.loadProblem(*byRow, &columnLower[0], &columnUpper[0], objective,
        &rowLower[0], &rowUpper[0]);

    // SYMPHONY's getObjSense() can answer 0, which is not a sense Clp
    // understands; pf_Engine_Clp and pf_Engine_Highs translate it the same way.
    owned.setObjSense((model.getObjSense() < 0.0) ? -1.0 : 1.0);

    // THE ADDITION A MIP NEEDS. A copy without it is the LP relaxation, and
    // the tree would answer the relaxation's optimum as if it were integral.
    for (int j = 0; j < columns; ++j)
    {
        if (model.isInteger(j))
        {
            owned.setInteger(j);
        }
    }

    // The tree is solveFreshTree()'s on this arm too: limited on elapsed time where the request names a limit
    // (the price leaf's pricing solve), with what the limit leaves given to the probe.
    solveFreshTree(owned, timeLimitSeconds, optimalityTolerance, out);

    // PUBLISH THE ANSWER ONTO THE CALLER'S MODEL, for pf_Engine_Clp's reason
    // (its foreign-container arm states it in full). solvesCallerModel() is
    // TRUE for cbc -- the base default, not overridden -- and the price leaf
    // therefore skips its own publish block and reads the column straight off
    // m_OsiSymph.getColSolution(). On this arm that claim is made true by
    // putting the answer where the claim says it is. This is the only call
    // this function makes on the caller's container after the solve; it is a
    // write, and it determines nothing.
    if (static_cast<int>(out.primal.size()) == columns)
    {
        model.setColSolution(out.primal.data());
    }
    else if (out.status == pf_EngineStatus::Optimal)
    {
        // A short buffer written into the container would leave the tail
        // holding whatever it held before, so it is refused, not published.
        return pf_Status::failure(makeCbcError(
            pf_ErrorCodes::InvalidState,
            "Cbc solved a copy of the caller's model and produced a column solution of the "
            "wrong length, so nothing was published."));
    }

    return pf_Status::success();
}
