//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// The cuOpt backend. See pf_Engine_CuOpt.h for why this wrapper's shape
// differs from every other one, and docs/design/engine_cuopt.md for the probe
// design, the declaration provenance and the verification procedure.
//
// NO NVIDIA HEADER IS INCLUDED HERE. The only cuOpt-shaped thing in this file
// is pf_cuopt_c_decls.h, which is our own hand-derived declaration subset, and
// every call goes through a function pointer resolved by dlsym at run time.

#include "pf_Engine_CuOpt.h"

#include "pf_EngineCapabilityFacts.h"

#include <coin/CoinPackedMatrix.hpp>
#include <coin/OsiSolverInterface.hpp>

#include <dlfcn.h>

#include <cmath>
#include <iostream>
#include <limits>
#include <sstream>
#include <vector>

namespace
{

pf_Error makeCuOptError(const char* code, std::string message)
{
    pf_Error error;
    error.severity = pf_ErrorSeverity::Error;
    error.category = pf_ErrorCategory::Solver;
    error.code = code ? code : pf_ErrorCodes::GeneralFailure;
    error.message = std::move(message);
    return error;
}

/** The sentence of a getter that returned other than success after a solve that returned success. */
std::string pf_CuOptGetterFailure(const char* getter, int32_t code)
{
    std::ostringstream message;
    message << getter << " failed with code " << code
            << " after cuOptSolve succeeded: what it was to report is not observed, and the solve is not an answer.";
    return message.str();
}

/**
 * The name cuOptSetParameter() takes for the solve's wall-clock limit in
 * seconds: CUOPT_TIME_LIMIT in the installed cuopt/mathematical_optimization/
 * constants.h, which cuopt_c.h includes. Spelled here rather than declared in
 * pf_cuopt_c_decls.h because it is a string the library parses, not a symbol
 * the probe resolves.
 */
const char* const kCuOptTimeLimitParameter = "time_limit";

/**
 * The resolved entry points for ONE solve.
 *
 * Opened, used and closed inside a single solveLp() call -- the fresh-instance
 * rule of docs/design/engine_runtime.md s2.1 applied to a dlopen handle. There
 * is deliberately no cache: a handle held across rounds would be a place for a
 * stale device context to live, and the probe already absorbs the cost of
 * answering the availability question repeatedly.
 *
 * RAII, because every early return below is a refusal path and a leaked handle
 * on a refusal path is the kind of thing that only shows up under a lane that
 * refuses a thousand times.
 */
struct CuOptLibrary
{
    void* handle = NULL;

    pf_cuOptGetVersion_fn            getVersion            = NULL;
    pf_cuOptCreateProblem_fn         createProblem         = NULL;
    pf_cuOptDestroyProblem_fn        destroyProblem        = NULL;
    pf_cuOptCreateSolverSettings_fn  createSettings        = NULL;
    pf_cuOptDestroySolverSettings_fn destroySettings       = NULL;
    pf_cuOptSetParameter_fn          setParameter          = NULL;
    pf_cuOptSolve_fn                 solve                 = NULL;
    pf_cuOptDestroySolution_fn       destroySolution       = NULL;
    pf_cuOptGetTerminationStatus_fn  getTerminationStatus  = NULL;
    pf_cuOptGetObjectiveValue_fn     getObjectiveValue     = NULL;
    pf_cuOptGetPrimalSolution_fn     getPrimalSolution     = NULL;
    pf_cuOptGetDualSolution_fn       getDualSolution       = NULL;
    pf_cuOptGetReducedCosts_fn       getReducedCosts       = NULL;
    // pf_OracleEngine.h: OPTIONAL getters the raw solve records when the library has them; absent = not recorded
    typedef int32_t (*getSolveTime_fn)(pf_cuOptSolution, double*);
    typedef int32_t (*getDualObjective_fn)(pf_cuOptSolution, double*);
    getSolveTime_fn                  getSolveTime          = NULL;
    getDualObjective_fn              getDualObjective      = NULL;
    // OPTIONAL: PDLP's starting point (pf_cuopt_c_decls.h); absent = no point can be handed over
    pf_cuOptSetInitialPrimalSolution_fn setInitialPrimal   = NULL;
    pf_cuOptSetInitialDualSolution_fn   setInitialDual     = NULL;
    // OPTIONAL: the integer interface (pf_cuopt_c_decls.h); absent = the integer solve is refused by name
    pf_cuOptIsMIP_fn                 isMip                 = NULL;

    ~CuOptLibrary()
    {
        if (handle != NULL) dlclose(handle);
    }

    /**
     * Open and resolve. Returns the offending symbol name on failure and an
     * empty string on success, so the caller composes ONE message and this
     * function decides nothing about wording.
     *
     * The open order is the probe's, restated rather than shared, because the
     * probe deliberately closes its handle and this needs a live one. Both
     * read the same two environment variables in the same order, and
     * pf_EngineCuOpt_Loader_Tests asserts they agree on which library they
     * reached.
     */
    std::string open()
    {
        const char* const explicitPath = std::getenv(pf_CuOptProbe::libraryEnv());
        if (explicitPath != NULL && explicitPath[0] != '\0')
        {
            handle = dlopen(explicitPath, RTLD_NOW | RTLD_LOCAL);
        }
        else
        {
            const std::vector<std::string> candidates = pf_CuOptProbe::sonameCandidates();
            for (std::size_t i = 0U; i < candidates.size() && handle == NULL; ++i)
            {
                handle = dlopen(candidates[i].c_str(), RTLD_NOW | RTLD_LOCAL);
            }
        }
        if (handle == NULL) return std::string("<library>");

        // Resolved in the same order pf_CuOptProbe::requiredSymbols() lists
        // them, so a mismatch reported by the probe and a mismatch reported
        // here name the SAME symbol rather than two different first failures.
#define PF_CUOPT_RESOLVE(member, symbolName, type)                              \
        do {                                                                     \
            void* const sym = dlsym(handle, symbolName);                         \
            if (sym == NULL) return std::string(symbolName);                     \
            member = reinterpret_cast<type>(sym);                                \
        } while (false)

        PF_CUOPT_RESOLVE(getVersion,           "cuOptGetVersion",            pf_cuOptGetVersion_fn);
        PF_CUOPT_RESOLVE(createProblem,        "cuOptCreateProblem",         pf_cuOptCreateProblem_fn);
        PF_CUOPT_RESOLVE(destroyProblem,       "cuOptDestroyProblem",        pf_cuOptDestroyProblem_fn);
        PF_CUOPT_RESOLVE(createSettings,       "cuOptCreateSolverSettings",  pf_cuOptCreateSolverSettings_fn);
        PF_CUOPT_RESOLVE(destroySettings,      "cuOptDestroySolverSettings", pf_cuOptDestroySolverSettings_fn);
        PF_CUOPT_RESOLVE(setParameter,         "cuOptSetParameter",          pf_cuOptSetParameter_fn);
        PF_CUOPT_RESOLVE(solve,                "cuOptSolve",                 pf_cuOptSolve_fn);
        PF_CUOPT_RESOLVE(destroySolution,      "cuOptDestroySolution",       pf_cuOptDestroySolution_fn);
        PF_CUOPT_RESOLVE(getTerminationStatus, "cuOptGetTerminationStatus",  pf_cuOptGetTerminationStatus_fn);
        PF_CUOPT_RESOLVE(getObjectiveValue,    "cuOptGetObjectiveValue",     pf_cuOptGetObjectiveValue_fn);
        PF_CUOPT_RESOLVE(getPrimalSolution,    "cuOptGetPrimalSolution",     pf_cuOptGetPrimalSolution_fn);
        PF_CUOPT_RESOLVE(getDualSolution,      "cuOptGetDualSolution",       pf_cuOptGetDualSolution_fn);
        PF_CUOPT_RESOLVE(getReducedCosts,      "cuOptGetReducedCosts",       pf_cuOptGetReducedCosts_fn);

#undef PF_CUOPT_RESOLVE
        // optional, never fatal
        getSolveTime = reinterpret_cast<getSolveTime_fn>(dlsym(handle, "cuOptGetSolveTime"));
        getDualObjective = reinterpret_cast<getDualObjective_fn>(dlsym(handle, "cuOptGetDualObjectiveValue"));
        setInitialPrimal = reinterpret_cast<pf_cuOptSetInitialPrimalSolution_fn>(dlsym(handle, "cuOptSetInitialPrimalSolution"));
        setInitialDual = reinterpret_cast<pf_cuOptSetInitialDualSolution_fn>(dlsym(handle, "cuOptSetInitialDualSolution"));
        isMip = reinterpret_cast<pf_cuOptIsMIP_fn>(dlsym(handle, "cuOptIsMIP"));
        return std::string();
    }
};

// one native cuOpt handle, released by its library's destroy function when its holder leaves scope -- on every
// return and on an exception alike; declared before the handle is acquired
template <typename Handle, typename Destroy>
class pf_CuOptOwnedHandle
{
public:
    pf_CuOptOwnedHandle(Handle& handle, Destroy destroy)
        : m_Handle(handle), m_Destroy(destroy)
    {
    }

    ~pf_CuOptOwnedHandle()
    {
        if (m_Handle != NULL) m_Destroy(&m_Handle);
    }

    pf_CuOptOwnedHandle(const pf_CuOptOwnedHandle&) = delete;
    pf_CuOptOwnedHandle& operator=(const pf_CuOptOwnedHandle&) = delete;

private:
    Handle& m_Handle;
    Destroy m_Destroy;
};

/**
 * THE STATUS MAPPING TABLE, and it is TOTAL.
 *
 * Every documented termination status has a row, and anything unrecognized
 * falls to Unknown rather than to Optimal. pf_Engine_Highs keeps the same
 * discipline -- "a status this build has never seen is not a proof of anything" --
 * and it matters more here, because these constants are hand-derived and an
 * off-by-one in the enum would otherwise report an unsolved LP as optimal.
 *
 * PRIMAL_FEASIBLE and FEASIBLE_FOUND map to Unknown DELIBERATELY. A feasible
 * point is not an optimality proof, and pricing and Benders both consume this
 * status as if it were one. Mapping them to Optimal would be the same class of
 * defect as a suppressed cut: correct-looking, and wrong in the objective.
 */
pf_EngineStatus mapTerminationStatus(int32_t status)
{
    switch (status)
    {
        case PF_CUOPT_TERMINATION_STATUS_OPTIMAL:         return pf_EngineStatus::Optimal;
        case PF_CUOPT_TERMINATION_STATUS_INFEASIBLE:      return pf_EngineStatus::PrimalInfeasible;
        case PF_CUOPT_TERMINATION_STATUS_UNBOUNDED:       return pf_EngineStatus::DualInfeasible;
        case PF_CUOPT_TERMINATION_STATUS_NO_TERMINATION:  return pf_EngineStatus::NotSolved;
        case PF_CUOPT_TERMINATION_STATUS_ITERATION_LIMIT: return pf_EngineStatus::Unknown;
        case PF_CUOPT_TERMINATION_STATUS_TIME_LIMIT:      return pf_EngineStatus::Unknown;
        case PF_CUOPT_TERMINATION_STATUS_NUMERICAL_ERROR: return pf_EngineStatus::Unknown;
        case PF_CUOPT_TERMINATION_STATUS_PRIMAL_FEASIBLE: return pf_EngineStatus::Unknown;
        case PF_CUOPT_TERMINATION_STATUS_FEASIBLE_FOUND:  return pf_EngineStatus::Unknown;
        default:                                          return pf_EngineStatus::Unknown;
    }
}

/**
 * Build cuOpt's CSR arrays from the caller's Osi model WITHOUT touching it.
 *
 * Osi keeps a row-ordered copy of the matrix, which is the orientation cuOpt
 * asks for, so this is a copy rather than a transpose.
 *
 * RANGED AND FREE ROWS ARE REFUSED, not approximated. Osi's row sense can be
 * 'R' (ranged) or 'N' (free), and cuOpt's create-from-arrays surface takes one
 * sense and one right-hand side per row with no second bound. Silently
 * dropping the other end of a range would change the feasible set and report
 * an optimum against a model the caller did not write. No inventoried call
 * site produces such a row today; the refusal exists so that the day one does,
 * it fails loudly here.
 */
pf_Status buildCuOptArrays(
    const OsiSolverInterface& model,
    std::vector<int32_t>& rowOffsets,
    std::vector<int32_t>& columnIndices,
    std::vector<double>&  coefficients,
    std::vector<char>&    rowSense,
    std::vector<double>&  rightHandSide,
    std::vector<double>&  columnLower,
    std::vector<double>&  columnUpper,
    std::vector<double>&  objective,
    std::vector<char>&    variableTypes,
    const std::vector<char>* integer = NULL)
{
    const int columns = model.getNumCols();
    const int rows    = model.getNumRows();

    if (columns <= 0)
    {
        return pf_Status::failure(makeCuOptError(
            pf_ErrorCodes::InvalidState, "The model handed to cuOpt holds no columns."));
    }

    const CoinPackedMatrix* const byRow = model.getMatrixByRow();
    if (byRow == NULL)
    {
        return pf_Status::failure(makeCuOptError(
            pf_ErrorCodes::InvalidState, "The model handed to cuOpt exposes no row-wise matrix."));
    }

    const char*   const senses = model.getRowSense();
    const double* const rhs    = model.getRightHandSide();
    for (int r = 0; r < rows; ++r)
    {
        if (senses[r] == 'R' || senses[r] == 'N')
        {
            std::ostringstream message;
            message << "cuOpt cannot represent row " << r << " of the caller's model: "
                    << "Osi reports sense '" << senses[r] << "', and the documented cuOpt "
                    << "create-from-arrays surface carries one sense and one right-hand side "
                    << "per row. Refused rather than approximated.";
            return pf_Status::failure(makeCuOptError(
                pf_ErrorCodes::UnsupportedOperation, message.str()));
        }
    }

    rowOffsets.clear();
    columnIndices.clear();
    coefficients.clear();
    rowOffsets.reserve(static_cast<std::size_t>(rows) + 1U);

    const int* const     starts   = byRow->getVectorStarts();
    const int* const     lengths  = byRow->getVectorLengths();
    const int* const     indices  = byRow->getIndices();
    const double* const  elements = byRow->getElements();

    // Built by walking rows rather than by copying getVectorStarts() wholesale:
    // a CoinPackedMatrix may carry gaps between rows, in which case starts[] is
    // NOT a valid CSR offset array. Measured against getVectorLengths() rather
    // than assumed compact.
    for (int r = 0; r < rows; ++r)
    {
        rowOffsets.push_back(static_cast<int32_t>(coefficients.size()));
        const int begin = starts[r];
        const int count = lengths[r];
        for (int k = 0; k < count; ++k)
        {
            columnIndices.push_back(static_cast<int32_t>(indices[begin + k]));
            coefficients.push_back(elements[begin + k]);
        }
    }
    rowOffsets.push_back(static_cast<int32_t>(coefficients.size()));

    rowSense.assign(senses, senses + rows);
    rightHandSide.assign(rhs, rhs + rows);

    const double* const lower = model.getColLower();
    const double* const upper = model.getColUpper();
    columnLower.assign(lower, lower + columns);
    columnUpper.assign(upper, upper + columns);
    const double pf_sourceInfinity = model.getInfinity();
    const double pf_targetInfinity = std::numeric_limits<double>::infinity();
    for (std::size_t pf_j = 0U; pf_j < columnLower.size(); ++pf_j)
    {
        if (columnLower[pf_j] <= -pf_sourceInfinity) columnLower[pf_j] = -pf_targetInfinity;
        else if (columnLower[pf_j] >= pf_sourceInfinity) columnLower[pf_j] = pf_targetInfinity;
        if (columnUpper[pf_j] >= pf_sourceInfinity) columnUpper[pf_j] = pf_targetInfinity;
        else if (columnUpper[pf_j] <= -pf_sourceInfinity) columnUpper[pf_j] = -pf_targetInfinity;
    }

    const double* const obj = model.getObjCoefficients();
    objective.assign(obj, obj + columns);

    // THE VARIABLE TYPES. The LP solves (solveLp, solveLpRaw) pass no marks: every column goes over as CONTINUOUS even
    // where the caller's model marks it integer, so what is solved is the LP they are asked for. The integer solve
    // (solveMipRaw) passes one mark per column, checked against the columns before this is reached, and a marked column
    // goes over as INTEGER.
    variableTypes.assign(static_cast<std::size_t>(columns), static_cast<char>(PF_CUOPT_CONTINUOUS));
    if (integer != NULL)
    {
        for (std::size_t pf_j = 0U; pf_j < variableTypes.size() && pf_j < integer->size(); ++pf_j)
        {
            if ((*integer)[pf_j] != 0) variableTypes[pf_j] = static_cast<char>(PF_CUOPT_INTEGER);
        }
    }

    return pf_Status::success();
}

} // namespace

pf_Engine_CuOpt::pf_Engine_CuOpt()
{
}

pf_Engine_CuOpt::~pf_Engine_CuOpt()
{
}

const char* pf_Engine_CuOpt::name() const
{
    return "cuopt";
}

bool pf_Engine_CuOpt::probeOk()
{
    return pf_CuOptProbe::available();
}

std::string pf_Engine_CuOpt::probeOutcome()
{
    return pf_CuOptProbe::outcome();
}

pf_EngineCaps pf_Engine_CuOpt::caps() const
{
    const pf_CuOptProbeResult& probed = pf_CuOptProbe::probeCached();

    pf_EngineCaps caps;
    caps.lp           = true;
    caps.mip          = false;   // the seam's MIP solve is refused: see solveMip() in the header.
    caps.duals        = true;
    caps.reducedCosts = true;

    // FALSE, and this is the load-bearing one. The documented C API exposes no
    // infeasibility certificate of any kind, so a Farkas ray is NOT OBSERVABLE
    // through this adapter. Reporting it false is what stops a resource child
    // building a feasibility cut out of nothing.
    // One function, shared with the codec. See pf_Engine_Clp.cpp.
    // THIS is the false the codec's ray-incapable refusal rests on, read from the
    // same call rather than from a copy of this line.
    caps.dualRays     = pf_EngineNameSupportsDualRays("cuopt");

    // FALSE, whatever the installation exports: a seam solve starts cold. cuOpt solves a copy and never writes its
    // point into the caller's model, so the model holds no point of cuOpt's to start from, and the setters a point
    // would go through serve PDLP alone, where a seam solve runs the library's default method. A caller that asks for a
    // warm start learns in advance that it gets none. The root's raw solve hands PDLP the point of its last answer
    // (solveLpRaw, RawStart), recorded with that solve. Whether the setters resolved stays in the probe's record.
    (void)probed;
    caps.warmStartPrimal = false;
    caps.warmStartDual   = false;

    caps.mipStarts     = false;
    caps.proofStatuses = false;

    // NOT deterministic, and it is stated rather than left default-false by
    // accident: PDLP is a first-order method whose iterate depends on
    // floating-point reduction order on the device.
    caps.deterministic = false;

    // The first engine in this registry for which this is true. The field
    // is false on every other engine precisely so that the `kind:
    // gpu` refusal has something to point at.
    caps.gpu = true;

    return caps;
}

OsiSolverInterface* pf_Engine_CuOpt::createOsi(bool)
{
    return NULL;
}

bool pf_Engine_CuOpt::solvesCallerModel() const
{
    return false;
}

pf_Status pf_Engine_CuOpt::solveMip(OsiSolverInterface&, pf_EngineSolveResult& out)
{
    out = pf_EngineSolveResult();
    // THE SEAM'S MIP REFUSAL, pinned as its own entry in
    // pf_RefusalInventory_Engines_Tests. It names the capability rather than
    // the engine, because the fact a caller needs is "no integral solve here",
    // and it names the one place cuOpt's integer answer is taken, where the
    // product judges the point instead of taking the engine's status.
    return pf_Status::failure(makeCuOptError(
        pf_ErrorCodes::UnsupportedOperation,
        "Engine 'cuopt' does not solve a MIP through the engine seam: caps().mip is false because "
        "a seam solve hands its caller the engine's status, and cuOpt's claim of optimality for an "
        "integer model is not taken. cuOpt's integer answer is taken at a coordinator's root alone "
        "(pf.oracle.engine_gpu_mip), where the product judges its point."));
}

pf_Status pf_Engine_CuOpt::solveLp(
    OsiSolverInterface& model, bool warmStart, pf_EngineSolveResult& out)
{
    out = pf_EngineSolveResult();

    // A WARM START ASKED OF A SEAM SOLVE, which has none (caps() says so), is not used: the solve starts cold, and the
    // first such request of the process says so on its stream.
    static bool warmStartNoted = false;
    if (warmStart && !warmStartNoted)
    {
        warmStartNoted = true;
        std::ostringstream note;
        note << "PF_ENGINE engine=cuopt warm_start=not_used reason=a_seam_solve_has_no_point\n";
        std::cout << note.str();
    }

    // THE PROBE GATE. Checked before anything is read off the model, so a
    // refusal on a machine with no GPU costs nothing and touches nothing.
    const pf_CuOptProbeResult& probed = pf_CuOptProbe::probeCached();
    if (!probed.ok)
    {
        return pf_Status::failure(makeCuOptError(
            pf_ErrorCodes::UnsupportedOperation,
            std::string("Engine 'cuopt' cannot solve here: probe outcome '") +
                probed.outcome + "'. " + probed.detail));
    }

    CuOptLibrary library;
    const std::string missing = library.open();
    if (!missing.empty())
    {
        // Reachable when the library moved between the probe and the solve.
        // Written rather than asserted, because a library present at the probe and gone at the solve is
        // a real condition on a machine where a driver can be reloaded.
        return pf_Status::failure(makeCuOptError(
            pf_ErrorCodes::UnsupportedOperation,
            std::string("Engine 'cuopt' resolved the probe but could not bind '") +
                missing + "' at solve time."));
    }

    std::vector<int32_t> rowOffsets;
    std::vector<int32_t> columnIndices;
    std::vector<double>  coefficients;
    std::vector<char>    rowSense;
    std::vector<double>  rightHandSide;
    std::vector<double>  columnLower;
    std::vector<double>  columnUpper;
    std::vector<double>  objective;
    std::vector<char>    variableTypes;

    const pf_Status built = buildCuOptArrays(
        model, rowOffsets, columnIndices, coefficients, rowSense, rightHandSide,
        columnLower, columnUpper, objective, variableTypes);
    if (!built.ok()) return built;

    const int32_t columns = static_cast<int32_t>(objective.size());
    const int32_t rows    = static_cast<int32_t>(rowSense.size());

    const double startedAt = pf_EngineClockSeconds();

    pf_cuOptOptimizationProblem problem = NULL;
    pf_CuOptOwnedHandle problemOwner(problem, library.destroyProblem);
    const int32_t createRc = library.createProblem(
        rows,
        columns,
        (model.getObjSense() < 0.0) ? PF_CUOPT_MAXIMIZE : PF_CUOPT_MINIMIZE,
        0.0,
        objective.empty() ? NULL : &objective[0],
        rowOffsets.empty() ? NULL : &rowOffsets[0],
        columnIndices.empty() ? NULL : &columnIndices[0],
        coefficients.empty() ? NULL : &coefficients[0],
        rowSense.empty() ? NULL : &rowSense[0],
        rightHandSide.empty() ? NULL : &rightHandSide[0],
        columnLower.empty() ? NULL : &columnLower[0],
        columnUpper.empty() ? NULL : &columnUpper[0],
        variableTypes.empty() ? NULL : &variableTypes[0],
        &problem);

    if (createRc != PF_CUOPT_SUCCESS || problem == NULL)
    {
        std::ostringstream message;
        message << "cuOptCreateProblem failed with code " << createRc << ".";
        return pf_Status::failure(makeCuOptError(pf_ErrorCodes::SolverFailed, message.str()));
    }

    pf_cuOptSolverSettings settings = NULL;
    pf_CuOptOwnedHandle settingsOwner(settings, library.destroySettings);
    const int32_t settingsRc = library.createSettings(&settings);
    if (settingsRc != PF_CUOPT_SUCCESS || settings == NULL)
    {
        std::ostringstream message;
        message << "cuOptCreateSolverSettings failed with code " << settingsRc << ".";
        return pf_Status::failure(makeCuOptError(pf_ErrorCodes::SolverFailed, message.str()));
    }

    // THE REQUEST'S TIME LIMIT, HANDED TO cuOpt. A positive timeLimitSeconds
    // (the leaf's pf.limits.engineTimeLimitSeconds for this solve) is set on
    // the settings as cuOpt's own "time_limit" parameter, in seconds, before
    // the solve; a stop there comes back as the TIME_LIMIT termination, which
    // maps to Unknown and is reported in out.timeLimit below. With 0 nothing is
    // set and the solve runs under the library's defaults, which the installed
    // header does not state. A parameter the library refuses is a named solver
    // failure: a limit the request declared is never silently dropped.
    if (timeLimitSeconds > 0.0)
    {
        std::ostringstream seconds;
        seconds << timeLimitSeconds;
        const int32_t parameterRc =
            library.setParameter(settings, kCuOptTimeLimitParameter, seconds.str().c_str());
        if (parameterRc != PF_CUOPT_SUCCESS)
        {
            std::ostringstream message;
            message << "cuOptSetParameter(\"" << kCuOptTimeLimitParameter << "\", \""
                    << seconds.str() << "\") failed with code " << parameterRc << ".";
            return pf_Status::failure(makeCuOptError(pf_ErrorCodes::SolverFailed, message.str()));
        }
    }

    pf_cuOptSolution solution = NULL;
    pf_CuOptOwnedHandle solutionOwner(solution, library.destroySolution);
    const int32_t solveRc = library.solve(problem, settings, &solution);

    if (solveRc != PF_CUOPT_SUCCESS || solution == NULL)
    {
        std::ostringstream message;
        message << "cuOptSolve failed with code " << solveRc << ".";
        return pf_Status::failure(makeCuOptError(pf_ErrorCodes::SolverFailed, message.str()));
    }

    // EVERY GETTER'S RETURN CODE IS READ. A getter that fails has observed nothing: what it is to fill keeps
    // the zeros it is given, and zeros are not an optimum's data. A solve whose termination, objective or
    // point could not be read is a failed solve, named by the getter and its code; duals or reduced costs
    // that could not be read are NOT OBSERVED (their flags stay false, their vectors empty).
    int32_t termination = PF_CUOPT_TERMINATION_STATUS_NO_TERMINATION;
    const int32_t terminationRc = library.getTerminationStatus(solution, &termination);
    std::string getterFailure;
    if (terminationRc != PF_CUOPT_SUCCESS) getterFailure = pf_CuOptGetterFailure("cuOptGetTerminationStatus", terminationRc);
    out.status = mapTerminationStatus(termination);

    // A stop at the handed-over limit, reported as every wrapper reports one.
    // The status stays Unknown and no value is read below: a time-limited
    // solve proves nothing.
    out.timeLimit = (termination == PF_CUOPT_TERMINATION_STATUS_TIME_LIMIT);

    // THE VALUES ARE READ ONLY ON A PROVEN OPTIMUM.
    //
    // Not a style choice. pf_EngineSolveResult's flags mean NOT OBSERVED when
    // false, and an objective read off a time-limited or numerically-failed
    // solve is a number without a proof behind it. A wrong objective has come from
    // exactly this shape -- a value read from a solve that had not happened --
    // so this engine fills nothing it cannot stand behind.
    if (getterFailure.empty() && out.status == pf_EngineStatus::Optimal)
    {
        double objectiveValue = 0.0;
        const int32_t objectiveRc = library.getObjectiveValue(solution, &objectiveValue);
        if (objectiveRc != PF_CUOPT_SUCCESS) getterFailure = pf_CuOptGetterFailure("cuOptGetObjectiveValue", objectiveRc);
        out.objective = objectiveValue;
        out.bound     = objectiveValue;

        out.primal.assign(static_cast<std::size_t>(columns), 0.0);
        const int32_t primalRc = library.getPrimalSolution(solution, columns > 0 ? &out.primal[0] : NULL);
        if (primalRc != PF_CUOPT_SUCCESS && getterFailure.empty())
        {
            getterFailure = pf_CuOptGetterFailure("cuOptGetPrimalSolution", primalRc);
        }
    }
    if (getterFailure.empty() && out.status == pf_EngineStatus::Optimal)
    {
        bool dualsObserved = false;
        if (rows > 0)
        {
            out.duals.assign(static_cast<std::size_t>(rows), 0.0);
            dualsObserved = (library.getDualSolution(solution, &out.duals[0]) == PF_CUOPT_SUCCESS);

            // ORIENTATION, and it is the same rule pf_BendersCuts and
            // pf_Engine_Highs apply: a 'L' row is negated into >= form when
            // the linking system is built, so its multiplier is negated to
            // match. Applied here rather than left to the consumer because
            // normalizing is the ENGINE's job -- pf_SolverEngine.h says so, and
            // an engine that handed over its native orientation would be
            // giving the cut algebra a sign error.
            //
            // cuOpt's NATIVE CONVENTION IS Clp's: a >= row's multiplier comes
            // back non-negative and a binding <= row's non-positive, so this
            // negation is what brings a 'L' row into >= form.
            // pf_EngineCuOpt_Loader_Tests pins it on a real library and
            // device, through this block: the memo 2x2 of
            // docs/design/benders_cut_algebra.md s2 at y-hat (1, 1) returns
            // (3, 5, 0), and a binding <= row returns +3 where Clp's native
            // row price is -3. Where the probe refuses, that case is skipped,
            // so the pin holds only on a machine that runs it -- and every
            // optimality cut built from these duals depends on the orientation,
            // so a library whose convention moved would turn them round.
            for (int r = 0; r < rows; ++r)
            {
                if (rowSense[static_cast<std::size_t>(r)] == 'L')
                {
                    out.duals[static_cast<std::size_t>(r)] = -out.duals[static_cast<std::size_t>(r)];
                }
            }
            out.hasDuals = dualsObserved;
            if (!dualsObserved) out.duals.clear();
        }

        out.reducedCosts.assign(static_cast<std::size_t>(columns), 0.0);
        out.hasReducedCosts =
            (library.getReducedCosts(solution, columns > 0 ? &out.reducedCosts[0] : NULL) == PF_CUOPT_SUCCESS);
        if (!out.hasReducedCosts) out.reducedCosts.clear();
    }

    // hasRay stays FALSE on every path, including PrimalInfeasible. There is no
    // certificate getter in the documented C API, so an infeasible cuOpt solve
    // reports infeasibility WITHOUT a Farkas ray -- and the consumption branch in the
    // resource child then reports that nothing is observed rather than reading
    // the untouched Osi model. That is the third arm of the branch doing
    // exactly what it is for.


    if (!getterFailure.empty())
    {
        out = pf_EngineSolveResult();   // nothing is observed
        pf_LogEngineSolve(name(), "cuopt_lp", startedAt, out.status);
        return pf_Status::failure(makeCuOptError(pf_ErrorCodes::SolverFailed, getterFailure));
    }

    pf_LogEngineSolve(name(), "cuopt_lp", startedAt, out.status);

    return pf_Status::success();
}


//===========================================================================//
// pf_OracleEngine.h: the oracle's raw solve. See the header.
//===========================================================================//
namespace
{
const char* cuOptTerminationName(int32_t t)
{
    switch (t)
    {
        case PF_CUOPT_TERMINATION_STATUS_NO_TERMINATION:  return "no_termination";
        case PF_CUOPT_TERMINATION_STATUS_OPTIMAL:         return "optimal";
        case PF_CUOPT_TERMINATION_STATUS_INFEASIBLE:      return "infeasible";
        case PF_CUOPT_TERMINATION_STATUS_UNBOUNDED:       return "unbounded";
        case PF_CUOPT_TERMINATION_STATUS_ITERATION_LIMIT: return "iteration_limit";
        case PF_CUOPT_TERMINATION_STATUS_TIME_LIMIT:      return "time_limit";
        case PF_CUOPT_TERMINATION_STATUS_NUMERICAL_ERROR: return "numerical_error";
        case PF_CUOPT_TERMINATION_STATUS_PRIMAL_FEASIBLE: return "primal_feasible";
        case PF_CUOPT_TERMINATION_STATUS_FEASIBLE_FOUND:  return "feasible_found";
        case 9:                                           return "concurrent_limit";
        case 10:                                          return "work_limit";
        case 11:                                          return "unbounded_or_infeasible";
        default:                                          return "unknown_status";
    }
}

/** Every (name, value) pair handed to the settings in order, each recorded as accepted or refused. Returns the time
 *  limit the library refused, as "name=value" (empty: the library took it, or none is handed over). */
std::string handParameters(const CuOptLibrary& library, pf_cuOptSolverSettings settings,
                           const std::vector<std::pair<std::string, std::string> >& parameters,
                           std::vector<std::string>& accepted, std::vector<std::string>& refused)
{
    std::string limitRefusedAs;
    for (std::size_t p = 0U; p < parameters.size(); ++p)
    {
        const int32_t rc = library.setParameter(settings, parameters[p].first.c_str(), parameters[p].second.c_str());
        (rc == PF_CUOPT_SUCCESS ? accepted : refused).push_back(parameters[p].first + "=" + parameters[p].second);
        if (rc != PF_CUOPT_SUCCESS && pf_CuOptParameterIsTheLimit(parameters[p].first))
        {
            limitRefusedAs = parameters[p].first + "=" + parameters[p].second;
        }
    }
    return limitRefusedAs;
}
}

pf_Status pf_Engine_CuOpt::solveLpRaw(const OsiSolverInterface& model,
                                      const std::vector<std::pair<std::string, std::string> >& parameters,
                                      RawResult& out, const RawStart* start)
{
    out = RawResult();
    const pf_CuOptProbeResult& probed = pf_CuOptProbe::probeCached();
    if (!probed.ok)
    {
        return pf_Status::failure(makeCuOptError(
            pf_ErrorCodes::UnsupportedOperation,
            std::string("Engine 'cuopt' cannot solve here: probe outcome '") + probed.outcome + "'. " + probed.detail));
    }
    CuOptLibrary library;
    const std::string missing = library.open();
    if (!missing.empty())
    {
        return pf_Status::failure(makeCuOptError(
            pf_ErrorCodes::UnsupportedOperation,
            std::string("Engine 'cuopt' resolved the probe but could not bind '") + missing + "' at solve time."));
    }
    {
        int32_t major = 0, minor = 0, patch = 0;
        if (library.getVersion(&major, &minor, &patch) == PF_CUOPT_SUCCESS)
            out.version = std::to_string(major) + "." + std::to_string(minor) + "." + std::to_string(patch);
    }
    std::vector<int32_t> rowOffsets;
    std::vector<int32_t> columnIndices;
    std::vector<double>  coefficients;
    std::vector<char>    rowSense;
    std::vector<double>  rightHandSide;
    std::vector<double>  columnLower;
    std::vector<double>  columnUpper;
    std::vector<double>  objective;
    std::vector<char>    variableTypes;
    const pf_Status built = buildCuOptArrays(
        model, rowOffsets, columnIndices, coefficients, rowSense, rightHandSide,
        columnLower, columnUpper, objective, variableTypes);
    if (!built.ok()) return built;
    const int32_t columns = static_cast<int32_t>(objective.size());
    const int32_t rows    = static_cast<int32_t>(rowSense.size());

    pf_cuOptOptimizationProblem problem = NULL;
    pf_CuOptOwnedHandle problemOwner(problem, library.destroyProblem);
    const int32_t createRc = library.createProblem(
        rows, columns, (model.getObjSense() < 0.0) ? PF_CUOPT_MAXIMIZE : PF_CUOPT_MINIMIZE, 0.0,
        objective.empty() ? NULL : &objective[0],
        rowOffsets.empty() ? NULL : &rowOffsets[0],
        columnIndices.empty() ? NULL : &columnIndices[0],
        coefficients.empty() ? NULL : &coefficients[0],
        rowSense.empty() ? NULL : &rowSense[0],
        rightHandSide.empty() ? NULL : &rightHandSide[0],
        columnLower.empty() ? NULL : &columnLower[0],
        columnUpper.empty() ? NULL : &columnUpper[0],
        variableTypes.empty() ? NULL : &variableTypes[0],
        &problem);
    if (createRc != PF_CUOPT_SUCCESS || problem == NULL)
    {
        std::ostringstream message;
        message << "cuOptCreateProblem failed with code " << createRc << ".";
        return pf_Status::failure(makeCuOptError(pf_ErrorCodes::SolverFailed, message.str()));
    }
    pf_cuOptSolverSettings settings = NULL;
    pf_CuOptOwnedHandle settingsOwner(settings, library.destroySettings);
    const int32_t settingsRc = library.createSettings(&settings);
    if (settingsRc != PF_CUOPT_SUCCESS || settings == NULL)
    {
        std::ostringstream message;
        message << "cuOptCreateSolverSettings failed with code " << settingsRc << ".";
        return pf_Status::failure(makeCuOptError(pf_ErrorCodes::SolverFailed, message.str()));
    }
    const std::string limitRefusedAs = handParameters(library, settings, parameters, out.accepted, out.refused);
    // A SOLVE WHOSE TIME LIMIT THE LIBRARY REFUSED IS NOT MADE. Any other refused parameter is recorded and the
    // solve goes on; the limit is the one the caller's promise rests on -- every engine solve runs under it --
    // and a solve without it has no end the caller can count on.
    if (!limitRefusedAs.empty())
    {
        return pf_Status::failure(makeCuOptError(
            pf_ErrorCodes::SolverFailed,
            "cuOptSetParameter refused " + limitRefusedAs + ": the solve is not made without its time limit."));
    }
    // THE STARTING POINT (RawStart), after the parameters and before the solve. The arrays stay the caller's and
    // outlive this call, which destroys the settings object before it returns: the installed header does not say
    // whether the library copies them at the setter or reads them at the solve, and either is inside the call. The
    // duals are given as cuOptGetDualSolution returns them, which is how the setter reads them; the header does not
    // say so, and pf_RootStartGpuResumesFromItsOwnAnswer holds it on the device.
    if (start != NULL && start->primal != NULL && start->duals != NULL)
    {
        if (library.setInitialPrimal == NULL || library.setInitialDual == NULL)
        {
            out.start = "setters_missing";
        }
        else if (static_cast<int32_t>(start->primal->size()) != columns || static_cast<int32_t>(start->duals->size()) != rows
                 || columns <= 0 || rows <= 0)
        {
            out.start = "size_mismatch";
        }
        else if (library.setInitialPrimal(settings, start->primal->data(), columns) != PF_CUOPT_SUCCESS)
        {
            out.start = "refused_primal";
        }
        else if (library.setInitialDual(settings, start->duals->data(), rows) != PF_CUOPT_SUCCESS)
        {
            out.start = "refused_dual";
        }
        else
        {
            out.start = "given";
            out.startGiven = true;
        }
    }
    pf_cuOptSolution solution = NULL;
    pf_CuOptOwnedHandle solutionOwner(solution, library.destroySolution);
    const int32_t solveRc = library.solve(problem, settings, &solution);
    if (solveRc != PF_CUOPT_SUCCESS || solution == NULL)
    {
        std::ostringstream message;
        message << "cuOptSolve failed with code " << solveRc << ".";
        return pf_Status::failure(makeCuOptError(pf_ErrorCodes::SolverFailed, message.str()));
    }
    // The termination and objective getters are checked before an optimal answer is reported.
    // An objective that could not be read keeps its missing-value marker; independently observed
    // primal and dual values may still be returned.
    int32_t termination = PF_CUOPT_TERMINATION_STATUS_NO_TERMINATION;
    const bool gotTermination = (library.getTerminationStatus(solution, &termination) == PF_CUOPT_SUCCESS);
    out.termination = termination;
    out.terminationName = gotTermination ? cuOptTerminationName(termination) : std::string("termination_not_read");
    double objectiveValue = 0.0;
    const bool gotObjective = (library.getObjectiveValue(solution, &objectiveValue) == PF_CUOPT_SUCCESS);
    if (gotObjective) out.objective = objectiveValue;
    out.optimal = gotTermination && gotObjective && (termination == PF_CUOPT_TERMINATION_STATUS_OPTIMAL);
    if (library.getDualObjective != NULL)
    {
        double d = 0.0;
        if (library.getDualObjective(solution, &d) == PF_CUOPT_SUCCESS) { out.dualObjective = d; out.haveDualObjective = true; }
    }
    if (library.getSolveTime != NULL)
    {
        double t = 0.0;
        if (library.getSolveTime(solution, &t) == PF_CUOPT_SUCCESS) out.solveTimeSeconds = t;
    }
    out.primal.assign(static_cast<std::size_t>(columns), 0.0);
    out.duals.assign(static_cast<std::size_t>(rows), 0.0);
    out.reducedCosts.assign(static_cast<std::size_t>(columns), 0.0);
    const bool gotX = (columns > 0) && library.getPrimalSolution(solution, &out.primal[0]) == PF_CUOPT_SUCCESS;
    const bool gotY = (rows > 0) && library.getDualSolution(solution, &out.duals[0]) == PF_CUOPT_SUCCESS;
    const bool gotRc = (columns > 0) && library.getReducedCosts(solution, &out.reducedCosts[0]) == PF_CUOPT_SUCCESS;
    out.haveValues = gotX && gotY;
    if (!gotX) out.primal.clear();
    if (!gotY) out.duals.clear();
    if (!gotRc) out.reducedCosts.clear();
    return pf_Status::success();
}

pf_Status pf_Engine_CuOpt::solveMipRaw(const OsiSolverInterface& model, const std::vector<char>& integer,
                                       const std::vector<std::pair<std::string, std::string> >& parameters,
                                       MipRawResult& out)
{
    out = MipRawResult();
    const pf_CuOptProbeResult& probed = pf_CuOptProbe::probeCached();
    if (!probed.ok)
    {
        return pf_Status::failure(makeCuOptError(
            pf_ErrorCodes::UnsupportedOperation,
            std::string("Engine 'cuopt' cannot solve here: probe outcome '") + probed.outcome + "'. " + probed.detail));
    }
    if (static_cast<long>(integer.size()) != static_cast<long>(model.getNumCols()))
    {
        std::ostringstream message;
        message << "The integer marks handed to cuOpt are " << integer.size() << " for a model of "
                << model.getNumCols() << " columns: one mark per column is required.";
        return pf_Status::failure(makeCuOptError(pf_ErrorCodes::InvalidState, message.str()));
    }
    CuOptLibrary library;
    const std::string missing = library.open();
    if (!missing.empty())
    {
        return pf_Status::failure(makeCuOptError(
            pf_ErrorCodes::UnsupportedOperation,
            std::string("Engine 'cuopt' resolved the probe but could not bind '") + missing + "' at solve time."));
    }
    if (library.isMip == NULL)
    {
        return pf_Status::failure(makeCuOptError(
            pf_ErrorCodes::UnsupportedOperation,
            "Engine 'cuopt' cannot solve a mixed-integer model here: the library does not expose its integer "
            "interface (cuOptIsMIP)."));
    }
    {
        int32_t major = 0, minor = 0, patch = 0;
        if (library.getVersion(&major, &minor, &patch) == PF_CUOPT_SUCCESS)
            out.version = std::to_string(major) + "." + std::to_string(minor) + "." + std::to_string(patch);
    }
    std::vector<int32_t> rowOffsets;
    std::vector<int32_t> columnIndices;
    std::vector<double>  coefficients;
    std::vector<char>    rowSense;
    std::vector<double>  rightHandSide;
    std::vector<double>  columnLower;
    std::vector<double>  columnUpper;
    std::vector<double>  objective;
    std::vector<char>    variableTypes;
    const pf_Status built = buildCuOptArrays(
        model, rowOffsets, columnIndices, coefficients, rowSense, rightHandSide,
        columnLower, columnUpper, objective, variableTypes, &integer);
    if (!built.ok()) return built;
    const int32_t columns = static_cast<int32_t>(objective.size());
    const int32_t rows    = static_cast<int32_t>(rowSense.size());
    for (std::size_t j = 0U; j < variableTypes.size(); ++j)
    {
        if (variableTypes[j] == static_cast<char>(PF_CUOPT_INTEGER)) ++out.integerColumns;
    }

    pf_cuOptOptimizationProblem problem = NULL;
    pf_CuOptOwnedHandle problemOwner(problem, library.destroyProblem);
    const int32_t createRc = library.createProblem(
        rows, columns, (model.getObjSense() < 0.0) ? PF_CUOPT_MAXIMIZE : PF_CUOPT_MINIMIZE, 0.0,
        objective.empty() ? NULL : &objective[0],
        rowOffsets.empty() ? NULL : &rowOffsets[0],
        columnIndices.empty() ? NULL : &columnIndices[0],
        coefficients.empty() ? NULL : &coefficients[0],
        rowSense.empty() ? NULL : &rowSense[0],
        rightHandSide.empty() ? NULL : &rightHandSide[0],
        columnLower.empty() ? NULL : &columnLower[0],
        columnUpper.empty() ? NULL : &columnUpper[0],
        variableTypes.empty() ? NULL : &variableTypes[0],
        &problem);
    if (createRc != PF_CUOPT_SUCCESS || problem == NULL)
    {
        std::ostringstream message;
        message << "cuOptCreateProblem failed with code " << createRc << ".";
        return pf_Status::failure(makeCuOptError(pf_ErrorCodes::SolverFailed, message.str()));
    }
    // THE LIBRARY HOLDS THE MARKS: asked of the problem built, before any setting or solve. A library that takes the
    // integer columns as continuous would solve the relaxation, and one that holds a problem with no integer column as
    // mixed-integer holds another problem than the one handed over; neither solve is made.
    {
        int32_t isMip = 0;
        const int32_t mipRc = library.isMip(problem, &isMip);
        if (mipRc != PF_CUOPT_SUCCESS)
        {
            std::ostringstream message;
            message << "cuOptIsMIP failed with code " << mipRc << ": the solve is not made.";
            return pf_Status::failure(makeCuOptError(pf_ErrorCodes::SolverFailed, message.str()));
        }
        if ((isMip != 0) != (out.integerColumns > 0L))
        {
            std::ostringstream message;
            message << "cuOpt holds the problem as " << (isMip != 0 ? "mixed-integer" : "continuous") << " while "
                    << out.integerColumns << " of its " << columns
                    << " columns were handed over as integer: the solve is not made.";
            return pf_Status::failure(makeCuOptError(pf_ErrorCodes::SolverFailed, message.str()));
        }
    }
    pf_cuOptSolverSettings settings = NULL;
    pf_CuOptOwnedHandle settingsOwner(settings, library.destroySettings);
    const int32_t settingsRc = library.createSettings(&settings);
    if (settingsRc != PF_CUOPT_SUCCESS || settings == NULL)
    {
        std::ostringstream message;
        message << "cuOptCreateSolverSettings failed with code " << settingsRc << ".";
        return pf_Status::failure(makeCuOptError(pf_ErrorCodes::SolverFailed, message.str()));
    }
    const std::string limitRefusedAs = handParameters(library, settings, parameters, out.accepted, out.refused);
    // the time limit refused: no solve, as on the LP path
    if (!limitRefusedAs.empty())
    {
        return pf_Status::failure(makeCuOptError(
            pf_ErrorCodes::SolverFailed,
            "cuOptSetParameter refused " + limitRefusedAs + ": the solve is not made without its time limit."));
    }
    pf_cuOptSolution solution = NULL;
    pf_CuOptOwnedHandle solutionOwner(solution, library.destroySolution);
    const int32_t solveRc = library.solve(problem, settings, &solution);
    if (solveRc != PF_CUOPT_SUCCESS || solution == NULL)
    {
        std::ostringstream message;
        message << "cuOptSolve failed with code " << solveRc << ".";
        return pf_Status::failure(makeCuOptError(pf_ErrorCodes::SolverFailed, message.str()));
    }
    // THE TERMINATION, RECORDED: it names what the engine says of its search, and nothing below reads it.
    int32_t termination = PF_CUOPT_TERMINATION_STATUS_NO_TERMINATION;
    const bool gotTermination = (library.getTerminationStatus(solution, &termination) == PF_CUOPT_SUCCESS);
    out.termination = gotTermination ? termination : -1;
    out.terminationName = gotTermination ? cuOptTerminationName(termination) : std::string("termination_not_read");
    if (library.getSolveTime != NULL)
    {
        double t = 0.0;
        if (library.getSolveTime(solution, &t) == PF_CUOPT_SUCCESS) out.solveTimeSeconds = t;
    }
    // THE POINT, the one thing read back: one value per column, or none where the getter fails.
    out.primal.assign(static_cast<std::size_t>(columns), 0.0);
    out.havePoint = (columns > 0) && library.getPrimalSolution(solution, &out.primal[0]) == PF_CUOPT_SUCCESS;
    if (!out.havePoint) out.primal.clear();
    return pf_Status::success();
}
