//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_Engine_CuOpt -- the NVIDIA cuOpt backend for the engine seam.
//
// THE STRUCTURAL DIFFERENCE FROM EVERY OTHER WRAPPER, AND IT IS NEW.
//
// pf_Engine_Highs is a wrapper that does not solve the caller's Osi
// model; it LINKS its solver, so create("highs") always returns an
// object that could solve. cuopt is the first engine whose backend may exist
// while its solver does not: there is NO build-time dependency on cuOpt
// anywhere in this tree -- no header included, no library linked, no CMake
// find_package -- and the entire API surface is reached through dlopen/dlsym
// at run time (pf_cuopt_c_decls.h, pf_CuOptProbe.h).
//
// So this wrapper is ALWAYS CONSTRUCTIBLE and NOT ALWAYS USABLE, and the
// difference is answered by the PROBE rather than by a constant. On a machine
// with no cuOpt and no GPU this file compiles, links, registers, and answers
// every capability question truthfully with the solve verbs refusing.
//
// FRESH INSTANCE PER SOLVE, the generalized rule of
// docs/design/engine_runtime.md s2.1. There is no handle member: each solve
// opens the library, builds the problem, solves, extracts, destroys and
// closes. Nothing survives a round boundary.
//
// THE CALLER'S MODEL IS NEVER MUTATED, exactly as with highs -- which is why
// solvesCallerModel() is false. A cuopt solve leaves the Osi model with no
// solution on it, and any site that read one back would be reading the
// previous solve's values; on highs that read gave 44.0 against an oracle of
// 40.0, and this engine inherits the correction.
//
// WHAT v1 DOES NOT DO, stated here rather than discovered:
//
//   * NO MIP THROUGH THE SEAM. caps().mip is false and solveMip() refuses by
//     name: a seam solve hands its caller the engine's status, and cuOpt's
//     claim of optimality for an integer model is not taken. cuOpt's integer
//     answer is taken at a coordinator's root alone (solveMipRaw(),
//     pf.oracle.engine_gpu_mip), where the product judges its point. The
//     refusal is pinned as its own entry in pf_RefusalInventory_Engines_Tests.
//
//   * NO DUAL RAYS. caps().dualRays is FALSE because the documented C API
//     exposes no infeasibility-certificate extraction -- there is no
//     getDualRay, no Farkas getter, no unboundedness direction. Treated as
//     UNAVAILABLE until an adapter test proves otherwise, which is the same
//     "false means NOT OBSERVED" rule pf_SolverEngine.h states for the
//     transport flags. The consequence is real: a
//     resource child on cuopt cannot produce a feasibility cut, so the
//     recourse path must refuse rather than invent one.

#ifndef PF_ENGINE_CUOPT_H
#define PF_ENGINE_CUOPT_H

#include "pf_CuOptProbe.h"
#include "pf_SolverEngine.h"

#include <limits>
#include <string>
#include <utility>
#include <vector>

/**
 * The cuOpt backend. Registered as "cuopt"; EXECUTABLE ONLY WHEN THE PROBE
 * PASSES: an engine whose executability is a property of the machine rather
 * than of the build.
 */
/** Is this cuOpt parameter the solve's time limit -- the one parameter whose refusal ends the raw solve before it starts? */
inline bool pf_CuOptParameterIsTheLimit(const std::string& name)
{
    return name == "time_limit";
}

class pf_Engine_CuOpt : public pf_SolverEngineBackend
{
public:
    pf_Engine_CuOpt();
    virtual ~pf_Engine_CuOpt();

    virtual const char* name() const;

    /**
     * Truthful on ANY machine, including one with no GPU.
     *
     * The static facts -- lp, duals, reducedCosts, gpu, and the falses (mip,
     * dualRays, and the two warm-start bits) -- are properties of the ADAPTER
     * and do not move: it solves every LP cold, so it reports no warm start
     * whatever PDLP setters the installation exports (the probe records those).
     */
    virtual pf_EngineCaps caps() const;

    /**
     * NULL, for pf_Engine_Highs's reason: there is no OsiCuOptSolverInterface,
     * so there is no Osi object of this engine's kind to hand back. The
     * container stays whatever the site already builds.
     */
    virtual OsiSolverInterface* createOsi(bool nameDiscipline);

    /**
     * Solve the caller's model as an LP through cuOpt.
     *
     * Reads the caller's Osi model into cuOpt's CSR arrays, solves on the
     * device, and reports status, objective, primal, duals and reduced costs
     * through the transport. NO ray is ever filled -- see the header comment.
     *
     * REFUSES, without touching the model, when the probe does not report
     * `ok`; the refusal message CONTAINS the probe outcome string, so a caller
     * that gets a failure learns which of lib_missing / symbol_mismatch:<name>
     * / no_gpu it is.
     *
     * `warmStart` is not used: the solve starts cold, and the first request of
     * the process for one is noted on its stream (`PF_ENGINE engine=cuopt
     * warm_start=not_used`). A seam solve has no point to start from: cuOpt
     * solves a copy and never writes its point into the caller's model, and
     * the two setters a point would go through serve PDLP alone, where this
     * solve runs the library's default method. caps() reports no warm start,
     * so a caller learns it in advance. The root's own solve does hand PDLP
     * a point (solveLpRaw, RawStart).
     */
    virtual pf_Status solveLp(OsiSolverInterface& model, bool warmStart, pf_EngineSolveResult& out);

    /**
     * REFUSES, always, naming MIP unavailability through the seam.
     *
     * Not a stub and not an oversight: caps().mip is false and this is the
     * matching behaviour. A seam solve hands its caller the engine's status,
     * and the product does not take cuOpt's claim of optimality for an integer
     * model; cuOpt's integer answer is taken at a coordinator's root alone
     * (solveMipRaw(), pf.oracle.engine_gpu_mip), where the product judges its
     * point. Refusing through the seam's own status channel is what makes a
     * miswired dispatch fail loudly instead of returning a zero objective,
     * which is the rule pf_SolverEngine.h sets for every default.
     */
    virtual pf_Status solveMip(OsiSolverInterface& model, pf_EngineSolveResult& out);

    /**
     * FALSE. cuOpt solves a COPY built from the caller's model and leaves that
     * model untouched, so there is nothing on it to read after a solve. The
     * second engine for which this is true, and the reason solvesCallerModel()
     * is a seam method rather than a highs special case.
     */
    virtual bool solvesCallerModel() const;

    /**
     * The probe outcome as a stable string, for the refusal messages the
     * document layer composes. Exposed on the engine so a caller holding only
     * a backend handle can still name the cause.
     */
    static std::string probeOutcome();

    /** Whether cuopt may execute on THIS machine at this moment. */
    static bool probeOk();

    /**
     * pf_OracleEngine.h, pf.oracle.engine_gpu=cuopt_*: the RAW solve a coordinator's oracle asks for.
     * The same binding as solveLp() -- the probe gate, dlopen/dlsym of the same symbols, the caller's model read into CSR
     * without being touched -- with four differences the oracle needs and the engine seam does not offer: (1) every
     * (name, value) pair in `parameters` is handed to cuOptSetParameter before the solve, and the result says which were
     * accepted and which the library refused (a refused parameter is recorded and the solve goes on -- except the time
     * limit, pf_CuOptParameterIsTheLimit: a solve whose limit the library refused is not made, and the call fails); (2) the
     * duals come back in cuOpt's NATIVE orientation (no 'L' negation: the oracle reads CLP's convention, which the probe's
     * pin says is cuOpt's own); (3) the values are read for EVERY status that returns them (a time-limited PDLP point is a
     * datum the records want), with `optimal` saying whether the status is OPTIMAL and its objective is read (a
     * termination or an objective whose getter failed is not an optimum); (4) a starting point may be handed over
     * (RawStart, below). Bounds at or beyond the source model's getInfinity() sentinel are handed over as +/-infinity;
     * finite bounds below it are kept unchanged.
     */
    struct RawResult
    {
        int32_t termination = -1;
        std::string terminationName = "-";
        bool optimal = false;
        bool haveValues = false;
        double objective = std::numeric_limits<double>::quiet_NaN();
        double dualObjective = 0.0;
        bool haveDualObjective = false;
        double solveTimeSeconds = -1.0;   // cuOptGetSolveTime, when the library has it
        std::vector<double> primal, duals, reducedCosts;
        std::vector<std::string> accepted, refused;
        std::string version = "-";
        /** The start point (RawStart): `given` when both setters took it; else why not. */
        bool startGiven = false;
        std::string start = "none";   // none (no point asked) | given | setters_missing | size_mismatch | refused_primal | refused_dual
    };
    /**
     * A starting point for the solve: the primal by column and the duals by row, in the orientation the raw solve
     * returns them (cuOpt's native one, which is CLP's). Handed to cuOpt through cuOptSetInitialPrimalSolution and
     * cuOptSetInitialDualSolution, the two OPTIONAL setters the probe records; the installed header documents them for
     * an LP solve by PDLP alone, taking host memory, so the caller asks for it only with `method` set to PDLP. The
     * arrays stay the caller's and must outlive the call: the header does not say whether the library copies them at
     * the setter or reads them at the solve, and the settings object is destroyed before the call returns. A point
     * whose sizes are not the model's columns and rows is not handed over (`size_mismatch`), and neither is one the
     * installation has no setters for (`setters_missing`); a setter that refuses its array is named: `refused_primal`
     * (neither array is handed over), `refused_dual` (the primal is, the duals are not). The solve is made in every
     * case.
     */
    struct RawStart
    {
        const std::vector<double>* primal = nullptr;
        const std::vector<double>* duals = nullptr;
    };
    static pf_Status solveLpRaw(const OsiSolverInterface& model,
                                const std::vector<std::pair<std::string, std::string> >& parameters,
                                RawResult& out, const RawStart* start = nullptr);

    /**
     * pf_OracleMip.h, pf.oracle.engine_gpu_mip=cuopt: the RAW INTEGER solve a coordinator's root asks for. The caller's
     * model is solved as a mixed-integer program: each column whose entry of `integer` is nonzero is handed over as
     * INTEGER, every other as CONTINUOUS. The binding and the parameter rule are solveLpRaw()'s -- the probe gate, the
     * caller's model read into CSR without being touched, every (name, value) pair handed to cuOptSetParameter and
     * recorded as accepted or refused, and no solve made where the library refused the time limit -- and ONE thing is
     * read back: the primal point, with the termination beside it for the record. The engine's objective, its bound,
     * its gap and its claim of optimality are not read; the caller judges the point.
     *
     * REFUSES, before anything is built, where the probe does not report `ok`, where `integer` is not one mark per
     * column, and where the library does not expose the integer interface (cuOptIsMIP, optional to the probe:
     * pf_CuOptProbeResult::integerInterface). REFUSES after the problem is built, with no solve made, where the library
     * says it holds the problem as continuous while a column is marked integer, or as mixed-integer while none is.
     */
    struct MipRawResult
    {
        int32_t termination = -1;
        std::string terminationName = "-";   // recorded beside the point; never read as a proof
        bool havePoint = false;              // the primal getter filled one value per column
        std::vector<double> primal;
        double solveTimeSeconds = -1.0;      // cuOptGetSolveTime, when the library has it
        long integerColumns = 0L;            // the columns handed over as INTEGER
        std::vector<std::string> accepted, refused;
        std::string version = "-";
    };
    static pf_Status solveMipRaw(const OsiSolverInterface& model, const std::vector<char>& integer,
                                 const std::vector<std::pair<std::string, std::string> >& parameters,
                                 MipRawResult& out);

private:
    pf_Engine_CuOpt(const pf_Engine_CuOpt&);
    pf_Engine_CuOpt& operator=(const pf_Engine_CuOpt&);
};

#endif   // PF_ENGINE_CUOPT_H
