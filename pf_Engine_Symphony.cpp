//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// The SYMPHONY wrapper. Both verbs were MOVED from
// pf_SubprobService_Solver_Manager::runSymphony(); the sites are named below.

#include "pf_Engine_Symphony.h"

#include "pf_EngineCapabilityFacts.h"

#include <coin/OsiSymSolverInterface.hpp>
#include <coin/CoinPackedMatrix.hpp>

#include <cmath>
#include <cstring>
#include <fstream>
#include <utility>
#include <vector>

namespace
{

pf_Error makeSymphonyError(const char* code, std::string message)
{
    pf_Error error;
    error.severity = pf_ErrorSeverity::Error;
    error.category = pf_ErrorCategory::Solver;
    error.code = code ? code : pf_ErrorCodes::GeneralFailure;
    error.message = std::move(message);
    return error;
}

// SYMPHONY-specific status predicates live on OsiSymSolverInterface rather than
// on OsiSolverInterface, so the wrapper has to recover the concrete type. Kept
// in one place because both verbs need it and both must fail the same way.
OsiSymSolverInterface* asSymphony(OsiSolverInterface& model)
{
    return dynamic_cast<OsiSymSolverInterface*>(&model);
}

} // namespace

pf_Engine_Symphony::pf_Engine_Symphony()
{
}

pf_Engine_Symphony::~pf_Engine_Symphony()
{
}

const char* pf_Engine_Symphony::name() const
{
    return "symphony";
}

pf_EngineCaps pf_Engine_Symphony::caps() const
{
    pf_EngineCaps caps;
    caps.lp              = true;    // the branch-and-bound search solves relaxations
    caps.mip             = true;    // the price child's block is integral
    // FALSE for the same reason cbc's are: a branch-and-bound solve publishes
    // no dual certificate, and the wrapped site reads none. runSymphony() takes
    // getColSolution() and nothing else.
    caps.duals           = false;
    caps.reducedCosts    = false;
    // One function, shared with the codec. See pf_Engine_Clp.cpp.
    caps.dualRays        = pf_EngineNameSupportsDualRays("symphony");
    // FALSE, AND MEASURED RATHER THAN ASSUMED. docs/design/benders_binding.md
    // section 5 records the price path's warm-start limitation as a SYMPHONY
    // property; the resource child uses Clp precisely because of it. The site
    // re-stamps the objective and re-solves from scratch every round.
    caps.warmStartPrimal = false;
    caps.warmStartDual   = false;
    caps.mipStarts       = false;   // no site supplies one
    // TRUE, and the richest of the three: the site's failure diagnostic reads
    // abandoned, iteration-limit, time-limit and target-gap individually.
    caps.proofStatuses   = true;
    caps.deterministic   = true;    // constant parameters, no seeded randomization here
    caps.gpu             = false;
    return caps;
}

pf_Status pf_Engine_Symphony::loadFromArgv(OsiSolverInterface& model, int argc, char** argv)
{
    OsiSymSolverInterface* const sym = asSymphony(model);
    if (sym == NULL)
    {
        return pf_Status::failure(makeSymphonyError(
            pf_ErrorCodes::InvalidState,
            "The subproblem is not held in the expected SYMPHONY solver interface."));
    }

    // The load pf_SubprobService_Solver_Manager::runSymphony() asks for.
    // SYMPHONY takes a non-const argv; building that writable buffer stays at
    // the call site, because the path it points at is the site's own m_MpsPath.
    //
    // THE LOAD IS CHECKED, NOT ASSUMED. SYMPHONY's own parse and load report
    // nothing, so the model file named after -F is opened first, and the loaded
    // model must hold a column. A file that is missing or unreadable, or that
    // loads no column, is a failure the caller names: an empty model solved as
    // if it were the subproblem is no answer to the question asked.
    const char* modelPath = NULL;
    for (int i = 0; i + 1 < argc; ++i)
    {
        if (argv[i] != NULL && std::strcmp(argv[i], "-F") == 0) modelPath = argv[i + 1];
    }
    if (modelPath != NULL)
    {
        std::ifstream probe(modelPath, std::ios::binary);
        if (!probe.good())
        {
            return pf_Status::failure(makeSymphonyError(
                pf_ErrorCodes::FileReadFailed,
                std::string("The subproblem's model file could not be read: ") + modelPath));
        }
    }
    sym->parseCommandLine(argc, argv);
    sym->loadProblem();
    if (sym->getNumCols() <= 0)
    {
        return pf_Status::failure(makeSymphonyError(
            pf_ErrorCodes::FileReadFailed,
            std::string("The subproblem's model file loaded no column: ")
                + (modelPath != NULL ? modelPath : "<no -F argument>")));
    }

    return pf_Status::success();
}

namespace
{
// THE SOLVE'S SETTINGS, applied for one solve and restored after it: the
// container lives across rounds and keeps the parameters its caller set.
//
// THE PREPROCESSOR IS OFF. A re-solve that SYMPHONY's preprocessor finishes by
// itself, after an earlier solve of the same environment went through branch
// and bound, reads that earlier search's freed tree (it crashes printing the
// solution) and, where the printing is silenced, reports an objective that is
// not this solve's. With the preprocessor off every solve goes through the
// search, whose result is the solve's own.
//
// A 0/1 INTEGER COLUMN IN NO ROW IS HELD at the bound its cost prefers. The
// preprocessor's statistics divide by the number of rows holding a binary
// column, and a model whose every binary column lies in no row divides by
// zero at its first solve (whatever the preprocessing level). A column in no
// row takes its optimal value at a bound -- the lower one where its cost,
// read in the model's sense, is positive or zero, the upper one where it is
// negative -- so the model with the column held has the same optimum, and
// SYMPHONY does not count a column whose two bounds are equal as a binary. Its
// bounds are restored after.
class pfSymphonySolveSettings
{
public:
    explicit pfSymphonySolveSettings(OsiSymSolverInterface& sym) : m_Sym(sym)
    {
        m_Sym.getSymParam("prep_level", m_PrepBefore);
        m_Sym.setSymParam("prep_level", -1);

        const int columns = m_Sym.getNumCols();
        const CoinPackedMatrix* const byColumn = m_Sym.getMatrixByCol();
        if (columns <= 0 || byColumn == NULL) return;
        const double* const lower = m_Sym.getColLower();
        const double* const upper = m_Sym.getColUpper();
        const double* const cost = m_Sym.getObjCoefficients();
        const double sense = m_Sym.getObjSense();
        if (lower == NULL || upper == NULL || cost == NULL) return;
        const int* const lengths = byColumn->getVectorLengths();
        for (int j = 0; j < columns && j < byColumn->getNumCols(); ++j)
        {
            if (!m_Sym.isInteger(j) || lengths[j] != 0) continue;
            const double lo = lower[j], up = upper[j];
            const bool zeroOne = std::fabs(lo) < 1e-9 && std::fabs(up - 1.0) < 1e-9;
            const bool minusOneZero = std::fabs(lo + 1.0) < 1e-9 && std::fabs(up) < 1e-9;
            if (!zeroOne && !minusOneZero) continue;
            m_Fixed.push_back(Saved{j, lo, up, (sense * cost[j] >= 0.0) ? lo : up});
        }
        // every value is read above, before the first bound is set: a set can release the arrays they were read from
        for (std::size_t k = 0; k < m_Fixed.size(); ++k)
        {
            m_Sym.setColLower(m_Fixed[k].column, m_Fixed[k].at);
            m_Sym.setColUpper(m_Fixed[k].column, m_Fixed[k].at);
        }
    }

    ~pfSymphonySolveSettings()
    {
        for (std::size_t k = 0; k < m_Fixed.size(); ++k)
        {
            m_Sym.setColLower(m_Fixed[k].column, m_Fixed[k].lower);
            m_Sym.setColUpper(m_Fixed[k].column, m_Fixed[k].upper);
        }
        m_Sym.setSymParam("prep_level", m_PrepBefore);
    }

    pfSymphonySolveSettings(const pfSymphonySolveSettings&) = delete;
    pfSymphonySolveSettings& operator=(const pfSymphonySolveSettings&) = delete;

private:
    struct Saved { int column; double lower; double upper; double at; };
    OsiSymSolverInterface& m_Sym;
    int m_PrepBefore = 0;
    std::vector<Saved> m_Fixed;
};
}  // namespace

// THE CAPABILITY CLAIM'S IMPLEMENTATION.
//
// caps().lp is `true` (see caps(), "the branch-and-bound search
// solves relaxations"), and without this override every LP handed to
// this engine would reach pf_SolverEngineBackend::solveLp()'s refusing default:
// "Engine 'symphony' does not solve an LP." (measured on the certifier of a
// continuous price subproblem: `engine=symphony; role=price_subproblem_lp;
// ms=0.00237199; status=not_solved`).
// A capability bit with no implementation behind it is the one thing the
// pf_EngineCaps snapshot exists to make impossible, so the claim is made TRUE
// here rather than retracted (R14: nothing retires).
//
// WHY THIS SOLVES THE CALLER'S CONTAINER RATHER THAN AN ENGINE-OWNED COPY.
// Three reasons, and they point the same way:
//
//   * THE CONTAINER IS ALREADY THIS ENGINE'S OWN KIND. The locality rule
//     pf_Engine_Clp.cpp states -- an engine reads status and solution only off
//     an instance of its own kind that it has itself solved -- is satisfied
//     here without copying anything: asSymphony() establishes the concrete type
//     by the same checked dynamic_cast solveMip() has always used, and the
//     solve below runs on that instance. Clp needs a copy at a price child
//     because the container is NOT a Clp; symphony does not, because it is.
//
//   * THE SEAM'S OWN RULE IS THAT THE ENGINE HOLDS NOTHING. pf_SolverEngine.h:
//     "the ENGINE is the per-solve factory product (created from the registry,
//     stateless, discarded), and the MODEL keeps the lifetime its call site
//     already gave it." An OsiSymSolverInterface constructed in here would open
//     a SECOND SYMPHONY environment beside the caller's still-open one and
//     abandon it at the return.
//
//   * THE FRESHNESS THE CERTIFIER NEEDS IS ALREADY APPLIED, BY THE CALLER.
//     pf_SubprobService_Solver_Manager.cpp, runSubproblemSolve(), replaces
//     m_OsiSymph with a fresh interface (an assignment, which closes the old
//     environment and frees the arrays the old interface cached; the vendor's
//     reset() would keep them) and clears m_OrigCoefs before the certification
//     solve, so the certifier sees the pricing problem and nothing another
//     engine left behind. A fresh interface built in here would duplicate that
//     replacement, not improve on it.
//
// AND IT IS WHAT solvesCallerModel() PROMISES. That predicate is TRUE for
// symphony (the base default; this class declares no override), the price child
// reads its priced column straight off m_OsiSymph.getColSolution() and skips its
// publish block for that reason, and the certification block states the same
// dependency in its own comment (runSubproblemSolve() in
// pf_SubprobService_Solver_Manager.cpp). Solving in place is what keeps all
// three true; on this path solvesCallerModel() is true IN FACT, not by default.
//
// initialSolve() IS SYMPHONY'S OWN LP VERB, AND IS THE SAME VENDOR CALL
// branchAndBound() MAKES. OsiSymSolverInterface::initialSolve() is
// `freeCachedResults(); sym_solve(env_);` (OsiSymSolverInterface.cpp)
// and branchAndBound() is the same two lines. On a model that carries
// no integrality that solve IS an LP solve -- there is nothing to branch on --
// which is exactly the case this verb is reached for: the dispatch site sends a
// model here only when getNumIntegers() is zero. resolve() is deliberately NOT
// used: it is sym_warm_solve(), and caps().warmStartPrimal/warmStartDual are
// both false, so a warm start is one thing this engine has never taken.
//
// NO DUALS AND NO REDUCED COSTS, AND THAT IS MEASURED RATHER THAN CAUTIOUS.
// OsiSymSolverInterface::getRowPrice() and getReducedCost() do not ask SYMPHONY
// for anything at all: each allocates an array on first call, memsets it to
// ZERO, and returns it (OsiSymSolverInterface.cpp). Filling
// pf_EngineSolveResult's transport from them would publish zeros as if they were
// multipliers -- the invented evidence the transport's `hasDuals` flag exists to
// prevent, since `false` there means NOT OBSERVED and a zero-filled buffer is
// not an observation. caps().duals and caps().reducedCosts are FALSE for this
// engine and were already truthful; they stay untouched.
//
// THE STATUS MAP OMITS DualInfeasible, for the vendor reason pf_Engine_Clp.cpp's
// locality rule names: isProvenDualInfeasible() on this interface is
// an unconditional `throw CoinError` (OsiSymSolverInterface.hpp).
// solveMip() has always omitted it; this verb omits it identically rather than
// inventing a status the interface cannot answer.
pf_Status pf_Engine_Symphony::solveLp(OsiSolverInterface& model, bool warmStart, pf_EngineSolveResult& out)
{
    out = pf_EngineSolveResult();

    OsiSymSolverInterface* const sym = asSymphony(model);
    if (sym == NULL)
    {
        return pf_Status::failure(makeSymphonyError(
            pf_ErrorCodes::InvalidState,
            "The subproblem is not held in the expected SYMPHONY solver interface."));
    }

    // See the block above: a fresh instance is the caller's business here, and
    // this engine holds no basis of its own to resume.
    (void)warmStart;

    // The leaf's declared engine limit, as on the MIP verb: only when one is requested, and only for this
    // solve (the price container lives across rounds), so the parameter is restored after it. initialSolve()
    // and branchAndBound() run the same native solve, which reads it; isTimeLimitReached() below reports the
    // stop.
    double symTimeLimitBefore = -1.0;
    if (timeLimitSeconds > 0.0)
    {
        sym->getSymParam("time_limit", symTimeLimitBefore);
        sym->setSymParam("time_limit", timeLimitSeconds);
    }
    // the solve's settings hold until this verb returns: the result below is read from the solve they ran
    const pfSymphonySolveSettings settings(*sym);
    sym->initialSolve();
    if (timeLimitSeconds > 0.0) sym->setSymParam("time_limit", symTimeLimitBefore);

    // The four diagnostic flags are read UNCONDITIONALLY, exactly as solveMip()
    // reads them, so a failing LP produces the same structured failure line at
    // the call site that a failing MIP does.
    out.abandoned        = sym->isAbandoned();
    out.iterationLimit   = sym->isIterationLimitReached();
    out.timeLimit        = sym->isTimeLimitReached();
    out.targetGapReached = sym->isTargetGapReached();

    // The site's order of precedence: optimality first, then the primal
    // infeasibility that gets its own error, then everything else.
    if (sym->isProvenOptimal())
    {
        out.status    = pf_EngineStatus::Optimal;
        out.objective = sym->getObjValue();

        const double* const solution = sym->getColSolution();
        if (solution != NULL)
        {
            out.primal.assign(solution, solution + sym->getNumCols());
        }
        return pf_Status::success();
    }

    out.status = sym->isProvenPrimalInfeasible()
        ? pf_EngineStatus::PrimalInfeasible
        : pf_EngineStatus::Unknown;

    return pf_Status::success();
}

pf_Status pf_Engine_Symphony::solveMip(OsiSolverInterface& model, pf_EngineSolveResult& out)
{
    out = pf_EngineSolveResult();

    OsiSymSolverInterface* const sym = asSymphony(model);
    if (sym == NULL)
    {
        return pf_Status::failure(makeSymphonyError(
            pf_ErrorCodes::InvalidState,
            "The subproblem is not held in the expected SYMPHONY solver interface."));
    }

    // The leaf's declared engine limit, only when one is
    // requested, and only for this solve: the price container lives across
    // rounds (and a certification re-solves it), so the parameter is restored
    // after the search. isTimeLimitReached() below reports the stop.
    double symTimeLimitBefore = -1.0;
    if (timeLimitSeconds > 0.0)
    {
        sym->getSymParam("time_limit", symTimeLimitBefore);
        sym->setSymParam("time_limit", timeLimitSeconds);
    }
    // the solve's settings hold until this verb returns: the result below is read from the solve they ran
    const pfSymphonySolveSettings settings(*sym);
    sym->branchAndBound();
    if (timeLimitSeconds > 0.0) sym->setSymParam("time_limit", symTimeLimitBefore);

    // The four diagnostic flags are read UNCONDITIONALLY, so the call site can
    // reproduce its structured failure line exactly as it read them before.
    out.abandoned        = sym->isAbandoned();
    out.iterationLimit   = sym->isIterationLimitReached();
    out.timeLimit        = sym->isTimeLimitReached();
    out.targetGapReached = sym->isTargetGapReached();

    // The site's order of precedence: optimality first, then the primal
    // infeasibility that gets its own error, then everything else.
    if (sym->isProvenOptimal())
    {
        out.status    = pf_EngineStatus::Optimal;
        out.objective = sym->getObjValue();

        const double* const solution = sym->getColSolution();
        if (solution != NULL)
        {
            out.primal.assign(solution, solution + sym->getNumCols());
        }
        return pf_Status::success();
    }

    out.status = sym->isProvenPrimalInfeasible()
        ? pf_EngineStatus::PrimalInfeasible
        : pf_EngineStatus::Unknown;

    return pf_Status::success();
}
