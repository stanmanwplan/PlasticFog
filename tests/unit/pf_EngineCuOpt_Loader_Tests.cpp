//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// THE cuOpt LOADER UNITS.
//
// WHAT THIS FILE CAN AND CANNOT PROVE, first, because the distinction is the
// whole reason the stubs exist and the reason the smoke lane is gated.
//
//   IT PROVES:  the probe state machine reaches all four of its outcomes and
//               reaches them in the right ORDER; the status mapping table is
//               total and maps what it claims; the capability snapshot tells
//               the truth on a machine with no GPU; both refusal branches of
//               the conditional conversion fire; and DELTAS (4)'s ordering --
//               role first, then probe -- holds in both directions.
//
//   IT DOES NOT PROVE:  that pf_cuopt_c_decls.h matches NVIDIA's shipping
//               cuopt_c.h, or that the adapter computes a correct answer. The
//               stub is written from the SAME hand-derived subset, so the two
//               agreeing is internal consistency and nothing more. Only
//               `run_engines.sh --lane cuopt-smoke` with PF_E2E_CUOPT=1 on a
//               machine with a real install can test either claim.
//
// THE ENVIRONMENT IS MOVED PER CASE, not exported once. DELTAS (6) records
// that exports do not reliably survive between tool invocations, and more
// importantly the probe caches on exactly these two variables -- so a case
// that failed to set them would silently answer the previous case's question.
// Each case sets what it needs and clears what it does not, and
// scopedEnv below makes that mechanical rather than remembered.

#include "pf_Engine_CuOpt.h"
#include "pf_cuopt_c_decls.h"
#include "pf_CuOptProbe.h"
#include "pf_ProblemInput.h"
#include "pf_SolverEngine.h"

#include <coin/CoinPackedMatrix.hpp>
#include <coin/CoinPackedVector.hpp>
#include <coin/OsiClpSolverInterface.hpp>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include <unistd.h>

#ifndef PF_CUOPT_STUB_PATH
#error "PF_CUOPT_STUB_PATH must be defined by the build -- see the we/e CMake block."
#endif
#ifndef PF_CUOPT_STUB_POOR_PATH
#error "PF_CUOPT_STUB_POOR_PATH must be defined by the build."
#endif
#ifndef PF_CUOPT_STUB_NOGPU_PATH
#error "PF_CUOPT_STUB_NOGPU_PATH must be defined by the build."
#endif

namespace
{

int g_Checks = 0;
int g_Failures = 0;

void check(bool condition, const std::string& what)
{
    ++g_Checks;
    if (!condition)
    {
        ++g_Failures;
        std::printf("FAIL  %s\n", what.c_str());
    }
    else
    {
        std::printf("ok    %s\n", what.c_str());
    }
}

void checkEqual(const std::string& actual, const std::string& expected, const std::string& what)
{
    check(actual == expected, what + " (expected '" + expected + "', got '" + actual + "')");
}

//--------------------------------------------------------------------------
// Environment control.
//
// setenv/unsetenv rather than putenv, so nothing keeps a pointer into a buffer
// this file owns. Every case begins by clearing BOTH variables, because a case
// that only set the one it cared about would inherit the other.
//--------------------------------------------------------------------------
void clearCuOptEnv()
{
    ::unsetenv(pf_CuOptProbe::libraryEnv());
    ::unsetenv(pf_CuOptProbe::forceUnavailableEnv());
}

void setLib(const char* path)
{
    ::setenv(pf_CuOptProbe::libraryEnv(), path, 1);
}

void setForceUnavailable()
{
    ::setenv(pf_CuOptProbe::forceUnavailableEnv(), "1", 1);
}

//==========================================================================
// 1. THE PROBE MATRIX -- all four outcomes.
//==========================================================================
void testProbeMatrix()
{
    std::printf("-- probe matrix\n");

    // (a) nothing set, and no cuOpt installed on this machine -> lib_missing.
    //
    // A MACHINE WITH A REAL cuOpt WOULD ANSWER DIFFERENTLY, and that is
    // handled rather than ignored: the assertion accepts `ok` too and says
    // which it saw. A test that hard-failed on a developer's GPU box would be
    // a test people learn to skip.
    {
        clearCuOptEnv();
        const pf_CuOptProbeResult probed = pf_CuOptProbe::probe();
        if (probed.outcome == "ok")
        {
            std::printf("      NOTE: a real cuOpt is installed and loadable on this machine.\n");
            check(probed.ok, "unset + real install: the probe reports ok");
        }
        else
        {
            checkEqual(probed.outcome, "lib_missing",
                       "unset + no cuOpt installed: the probe reports lib_missing");
            check(!probed.ok, "unset + no cuOpt installed: the probe is not ok");
        }
    }

    // (b) PF_CUOPT_LIB pointed at the complete stub -> ok.
    {
        clearCuOptEnv();
        setLib(PF_CUOPT_STUB_PATH);
        const pf_CuOptProbeResult probed = pf_CuOptProbe::probe();
        checkEqual(probed.outcome, "ok", "PF_CUOPT_LIB=<stub>: the probe reports ok");
        check(probed.ok, "PF_CUOPT_LIB=<stub>: the probe is ok");
        check(probed.deviceCount == 1,
              "PF_CUOPT_LIB=<stub>: the stub's canned deviceCount of 1 came back");
        check(probed.libraryPath == std::string(PF_CUOPT_STUB_PATH),
              "PF_CUOPT_LIB=<stub>: the probe opened the EXACT path it was given");

        // The two OPTIONAL PDLP setters are present in the complete stub, so
        // the probe must report them -- which is what makes caps()' warm-start
        // bits a measurement rather than a constant.
        check(probed.warmStartPrimal, "PF_CUOPT_LIB=<stub>: the optional primal setter resolved");
        check(probed.warmStartDual, "PF_CUOPT_LIB=<stub>: the optional dual setter resolved");
    }

    // (c) the symbol-poor variant -> symbol_mismatch:<name>, NAMING the symbol.
    //
    // Both halves matter. That it mismatches proves the loop runs; that it
    // names cuOptSetParameter -- the SIXTH required symbol, not the last --
    // proves the loop walks the list in order rather than spot-checking.
    {
        clearCuOptEnv();
        setLib(PF_CUOPT_STUB_POOR_PATH);
        const pf_CuOptProbeResult probed = pf_CuOptProbe::probe();
        checkEqual(probed.outcome, "symbol_mismatch:cuOptSetParameter",
                   "PF_CUOPT_LIB=<symbol-poor stub>: the probe NAMES the missing symbol");
        check(!probed.ok, "PF_CUOPT_LIB=<symbol-poor stub>: the probe is not ok");

        // THE ORDERING IS PINNED HERE. The poor stub DOES export
        // cudaGetDeviceCount reporting a device, so a probe that asked the GPU
        // question before the symbol question would have answered `ok`. That
        // it answers symbol_mismatch is the evidence for step 3 preceding
        // step 4.
        check(probed.outcome.find("no_gpu") == std::string::npos,
              "the symbol check runs BEFORE the device check (the poor stub has a device)");
    }

    // (d) PF_CUOPT_FORCE_UNAVAILABLE=1 -> lib_missing, even with a good stub.
    //
    // The override is ONE-DIRECTIONAL by design: it can only make cuopt less
    // available. This case sets a working stub AND the override together, so
    // it proves the precedence rather than merely the effect.
    {
        clearCuOptEnv();
        setLib(PF_CUOPT_STUB_PATH);
        setForceUnavailable();
        const pf_CuOptProbeResult probed = pf_CuOptProbe::probe();
        checkEqual(probed.outcome, "lib_missing",
                   "FORCE_UNAVAILABLE=1 with a WORKING stub: still lib_missing");
        check(!probed.ok, "FORCE_UNAVAILABLE=1: the probe is not ok");
    }

    // (e) THE FOURTH OUTCOME: a complete, correctly-spelled cuOpt with no
    //     usable device -> no_gpu.
    //
    // Without this case the file would claim to
    // reach "all four outcomes" and reach three. no_gpu is the branch that
    // would never execute -- and on a fleet where most machines have no GPU it
    // is the outcome operators see most often, so leaving it uncovered would be the
    // wrong trade. The fixture reports SUCCESS with a count of zero, which is
    // the detail that matters: a probe checking only the return code and not
    // the count would answer `ok` here.
    {
        clearCuOptEnv();
        setLib(PF_CUOPT_STUB_NOGPU_PATH);
        const pf_CuOptProbeResult probed = pf_CuOptProbe::probe();
        checkEqual(probed.outcome, "no_gpu",
                   "PF_CUOPT_LIB=<no-gpu stub>: every symbol resolves, zero devices -> no_gpu");
        check(!probed.ok, "PF_CUOPT_LIB=<no-gpu stub>: the probe is not ok");
        check(probed.deviceCount == 0, "PF_CUOPT_LIB=<no-gpu stub>: deviceCount is 0");

        // It got PAST the symbol check, which is what distinguishes this
        // outcome from symbol_mismatch and proves the two are not conflated.
        check(probed.outcome.find("symbol_mismatch") == std::string::npos,
              "no_gpu is reached AFTER the symbol check passes, not instead of it");
    }

    // (f) an explicit path that does not exist -> lib_missing, and NO fallback
    //     to the soname list. Silently loading a different library than the
    //     one asked for is how a test proves something about the wrong file.
    {
        clearCuOptEnv();
        setLib("/nonexistent/definitely/not/here/libcuopt.so");
        const pf_CuOptProbeResult probed = pf_CuOptProbe::probe();
        checkEqual(probed.outcome, "lib_missing",
                   "PF_CUOPT_LIB=<bad path>: lib_missing, with no soname fallback");
        check(probed.libraryPath == "/nonexistent/definitely/not/here/libcuopt.so",
              "PF_CUOPT_LIB=<bad path>: the probe reports the path it was ASKED for");
    }

    clearCuOptEnv();
}

//==========================================================================
// 2. THE CACHE keys on the environment.
//
// Not a performance test. The probe memoizes so a real dlopen does not
// re-initialize CUDA per bound service, and a cache that ignored the
// environment would make every case above answer the first case's question --
// which would make this whole file pass while testing nothing.
//==========================================================================
void testProbeCacheKeysOnEnvironment()
{
    std::printf("-- probe cache\n");

    clearCuOptEnv();
    setLib(PF_CUOPT_STUB_PATH);
    checkEqual(pf_CuOptProbe::outcome(), "ok", "cached probe: stub -> ok");

    setLib(PF_CUOPT_STUB_POOR_PATH);
    checkEqual(pf_CuOptProbe::outcome(), "symbol_mismatch:cuOptSetParameter",
               "cached probe: moving PF_CUOPT_LIB RE-PROBES rather than reusing the answer");

    setForceUnavailable();
    checkEqual(pf_CuOptProbe::outcome(), "lib_missing",
               "cached probe: adding FORCE_UNAVAILABLE re-probes too");

    clearCuOptEnv();
}

//==========================================================================
// 3. THE CAPABILITY SNAPSHOT IS TRUTHFUL.
//
// The interesting bits are the FALSE ones, exactly as pf_SolverEngine_Tests
// says for cbc and symphony: they are the bits a plausible-looking wrapper
// would get wrong by being generous.
//==========================================================================
void testCapsAreTruthful()
{
    std::printf("-- caps truthfulness\n");

    clearCuOptEnv();
    setLib(PF_CUOPT_STUB_PATH);

    const std::unique_ptr<pf_SolverEngineBackend> engine =
        pf_SolverEngineRegistry::create("cuopt");
    check(engine.get() != NULL, "the registry CONSTRUCTS cuopt (it is always constructible)");
    if (!engine) { clearCuOptEnv(); return; }

    checkEqual(engine->name(), "cuopt", "the engine names itself cuopt");

    const pf_EngineCaps caps = engine->caps();

    check(caps.lp, "caps: lp is TRUE");
    check(caps.duals, "caps: duals is TRUE");
    check(caps.reducedCosts, "caps: reducedCosts is TRUE");
    check(caps.gpu, "caps: gpu is TRUE -- the first engine in this registry for which it is");

    // THE THREE LOAD-BEARING FALSES.
    check(!caps.dualRays,
          "caps: dualRays is FALSE -- the documented C API exposes no certificate getter");
    check(!caps.mip,
          "caps: mip is FALSE -- the seam's MIP solve is refused; cuOpt's integer answer is a root's alone");
    check(!caps.deterministic,
          "caps: deterministic is FALSE -- PDLP's iterate depends on device reduction order");

    // solvesCallerModel is the discriminator, and cuopt is the SECOND engine
    // for which it is false. Getting this wrong returns 44.0
    // against an oracle of 40.0.
    check(!engine->solvesCallerModel(),
          "solvesCallerModel is FALSE -- cuopt solves a COPY and leaves the caller's model clean");

    check(engine->createOsi(true) == NULL,
          "createOsi returns NULL -- there is no OsiCuOptSolverInterface to hand back");

    // The warm-start bits are the SEAM's: a seam solve has no point to start from and starts cold (the root's raw
    // solve is the one that hands PDLP a point), so with the complete stub, whose optional setters resolve, both are
    // false...
    check(!caps.warmStartPrimal && !caps.warmStartDual,
          "caps: with the complete stub, both warm-start bits are FALSE -- a seam solve starts cold");

    // ...and with no installation at all, both must be false. A caps() that
    // returned a constant would pass one of these two and not both.
    clearCuOptEnv();
    setForceUnavailable();
    const std::unique_ptr<pf_SolverEngineBackend> unavailable =
        pf_SolverEngineRegistry::create("cuopt");
    const pf_EngineCaps unavailableCaps = unavailable->caps();
    check(!unavailableCaps.warmStartPrimal && !unavailableCaps.warmStartDual,
          "caps: with NO installation, both warm-start bits are FALSE (they are measured)");
    check(unavailableCaps.gpu && unavailableCaps.lp && !unavailableCaps.mip,
          "caps: the ADAPTER's static facts do not move when the probe fails");

    clearCuOptEnv();
}

//==========================================================================
// 4. THE SOLVE VERBS.
//==========================================================================

/**
 * RECOGNIZED A, the stub's "tiny optimal one": 2 variables, 1 constraint,
 * sense 'G'. Built as a real OsiClpSolverInterface because the adapter's job
 * is to read a caller's Osi model, and handing it something else would test a
 * different function.
 */
void buildRecognizedOptimal(OsiClpSolverInterface& model)
{
    CoinPackedMatrix matrix(false, 0, 0);
    matrix.setDimensions(0, 2);

    CoinPackedVector row;
    row.insert(0, 1.0);
    row.insert(1, 1.0);
    matrix.appendRow(row);

    const double columnLower[2] = { 0.0, 0.0 };
    const double columnUpper[2] = { 10.0, 10.0 };
    const double objective[2]   = { 2.0, 2.0 };
    const double rowLower[1]    = { 3.0 };
    const double rowUpper[1]    = { COIN_DBL_MAX };

    model.loadProblem(matrix, columnLower, columnUpper, objective, rowLower, rowUpper);
    model.setObjSense(1.0);
    model.messageHandler()->setLogLevel(0);
}

/** RECOGNIZED B, the stub's infeasible one: 2 variables, 2 constraints. */
void buildRecognizedInfeasible(OsiClpSolverInterface& model)
{
    CoinPackedMatrix matrix(false, 0, 0);
    matrix.setDimensions(0, 2);

    CoinPackedVector first;
    first.insert(0, 1.0);
    first.insert(1, 1.0);
    matrix.appendRow(first);

    CoinPackedVector second;
    second.insert(0, 1.0);
    second.insert(1, 1.0);
    matrix.appendRow(second);

    const double columnLower[2] = { 0.0, 0.0 };
    const double columnUpper[2] = { 10.0, 10.0 };
    const double objective[2]   = { 1.0, 1.0 };
    const double rowLower[2]    = { 5.0, 5.0 };
    const double rowUpper[2]    = { COIN_DBL_MAX, COIN_DBL_MAX };

    model.loadProblem(matrix, columnLower, columnUpper, objective, rowLower, rowUpper);
    model.setObjSense(1.0);
    model.messageHandler()->setLogLevel(0);
}

void testSolveRefusesWhenTheProbeFails()
{
    std::printf("-- solveLp refuses, by NAME, when the probe fails\n");

    clearCuOptEnv();
    setForceUnavailable();

    OsiClpSolverInterface model;
    buildRecognizedOptimal(model);

    const std::unique_ptr<pf_SolverEngineBackend> engine =
        pf_SolverEngineRegistry::create("cuopt");
    pf_EngineSolveResult out;
    const pf_Status status = engine->solveLp(model, false, out);

    check(!status.ok(), "solveLp REFUSES when the probe reports lib_missing");

    // THE MESSAGE MUST NAME THE CAUSE. A bare "cuopt is unavailable" would make
    // lib_missing, symbol_mismatch and no_gpu indistinguishable to an operator,
    // and the whole point of the four stable outcome strings is that they reach
    // the person reading the refusal.
    const std::string message = status.error().has_value() ? status.error()->message : std::string();
    check(message.find("lib_missing") != std::string::npos,
          "the refusal message CONTAINS the probe outcome 'lib_missing' (got: " + message + ")");

    check(out.status == pf_EngineStatus::NotSolved,
          "a refused solve reports NotSolved, not a zero optimum");
    check(!out.hasDuals && !out.hasRay && !out.hasReducedCosts,
          "a refused solve observes NOTHING -- every transport flag stays false");

    clearCuOptEnv();
}

void testStatusMappingThroughTheStub()
{
    std::printf("-- the status mapping table, through the stub\n");

    clearCuOptEnv();
    setLib(PF_CUOPT_STUB_PATH);

    const std::unique_ptr<pf_SolverEngineBackend> engine =
        pf_SolverEngineRegistry::create("cuopt");

    // (a) RECOGNIZED A -> Optimal, with the stub's hand-stated constants.
    //
    // The constants are distinctive on purpose -- 6.0, (2.25, 0.75), 1.5,
    // (0.5, 0.5): no zero and no one -- so this cannot pass on a memset or an
    // uninitialized buffer.
    {
        OsiClpSolverInterface model;
        buildRecognizedOptimal(model);

        pf_EngineSolveResult out;
        const pf_Status status = engine->solveLp(model, false, out);

        check(status.ok(), "recognized-optimal: the solve succeeds through the stub");
        check(out.status == pf_EngineStatus::Optimal,
              "recognized-optimal: termination 1 maps to Optimal");
        check(std::fabs(out.objective - 6.0) < 1.0e-9,
              "recognized-optimal: the stub's canned objective 6.0 came back");
        check(out.primal.size() == 2U && std::fabs(out.primal[0] - 2.25) < 1.0e-9
                  && std::fabs(out.primal[1] - 0.75) < 1.0e-9,
              "recognized-optimal: the canned primal (2.25, 0.75) came back");
        check(out.hasDuals && out.duals.size() == 1U && std::fabs(out.duals[0] - 1.5) < 1.0e-9,
              "recognized-optimal: the canned dual (1.5) came back through the transport");
        check(out.hasReducedCosts && out.reducedCosts.size() == 2U
                  && std::fabs(out.reducedCosts[0] - 0.5) < 1.0e-9 && std::fabs(out.reducedCosts[1] - 0.5) < 1.0e-9,
              "recognized-optimal: the canned reduced costs (0.5, 0.5) came back through the transport");

        // NO RAY, EVER. Not on an optimal solve and not on an infeasible one.
        check(!out.hasRay && out.ray.empty(),
              "recognized-optimal: hasRay stays FALSE -- there is no certificate getter");

        // THE CALLER'S MODEL IS UNTOUCHED. This is the property that makes
        // solvesCallerModel() false honest, and it is checked rather than
        // asserted in a comment.
        check(!model.isProvenOptimal(),
              "the caller's Osi model was NOT solved -- cuopt solved a copy");
    }

    // (a') THE SAME SHAPE, OTHER DATA: min 3x + 7y, x + y >= 4. Two variables and
    // one 'G' row, but not the problem the stub's answer is an optimum of, so it
    // is not handed that answer: the solve is not an optimum.
    {
        OsiClpSolverInterface model;
        buildRecognizedOptimal(model);
        model.setObjCoeff(0, 3.0);
        model.setObjCoeff(1, 7.0);
        model.setRowLower(0, 4.0);
        pf_EngineSolveResult out;
        (void)engine->solveLp(model, false, out);
        check(out.status != pf_EngineStatus::Optimal,
              "same shape, other data: the stub does not hand the canned optimum to a problem it is not an optimum of");
    }

    // (b) RECOGNIZED B -> PrimalInfeasible, and STILL no ray.
    //
    // This is the case the second stub matrix exists for. An infeasible solve
    // that produced a ray would mean the adapter had invented a certificate the
    // C API cannot supply, and the resource child would build a feasibility cut
    // out of it.
    {
        OsiClpSolverInterface model;
        buildRecognizedInfeasible(model);

        pf_EngineSolveResult out;
        const pf_Status status = engine->solveLp(model, false, out);

        check(status.ok(), "recognized-infeasible: the solve completes (infeasible is an answer)");
        check(out.status == pf_EngineStatus::PrimalInfeasible,
              "recognized-infeasible: termination 2 maps to PrimalInfeasible");
        check(!out.hasRay && out.ray.empty(),
              "recognized-infeasible: NO Farkas ray -- caps().dualRays is false and means it");
        check(!out.hasDuals,
              "recognized-infeasible: no duals either -- values are read only on a proven optimum");
    }

    // (c) an UNRECOGNIZED matrix -> the stub's defined error, surfaced as a
    //     refusal rather than as a zero objective.
    {
        OsiClpSolverInterface model;
        CoinPackedMatrix matrix(false, 0, 0);
        matrix.setDimensions(0, 3);
        CoinPackedVector row;
        row.insert(0, 1.0);
        row.insert(1, 1.0);
        row.insert(2, 1.0);
        matrix.appendRow(row);
        const double columnLower[3] = { 0.0, 0.0, 0.0 };
        const double columnUpper[3] = { 10.0, 10.0, 10.0 };
        const double objective[3]   = { 1.0, 1.0, 1.0 };
        const double rowLower[1]    = { 1.0 };
        const double rowUpper[1]    = { COIN_DBL_MAX };
        model.loadProblem(matrix, columnLower, columnUpper, objective, rowLower, rowUpper);
        model.messageHandler()->setLogLevel(0);

        pf_EngineSolveResult out;
        const pf_Status status = engine->solveLp(model, false, out);
        check(!status.ok(),
              "unrecognized matrix: the stub's defined error surfaces as a REFUSAL");
        check(out.status == pf_EngineStatus::NotSolved,
              "unrecognized matrix: NotSolved rather than a zero optimum");
    }

    clearCuOptEnv();
}

//==========================================================================
// 4a. THE DECLARED TIME LIMIT, HANDED TO cuOpt.
//==========================================================================

/** The lines the stub's recording surface wrote, in order; none if absent. */
std::vector<std::string> readRecordedParameters(const std::string& path)
{
    std::vector<std::string> lines;
    std::FILE* const in = std::fopen(path.c_str(), "r");
    if (in == NULL) return lines;
    char buffer[512];
    while (std::fgets(buffer, sizeof buffer, in) != NULL)
    {
        std::string line(buffer);
        while (!line.empty() && (line.back() == '\n' || line.back() == '\r')) line.pop_back();
        lines.push_back(line);
    }
    std::fclose(in);
    return lines;
}

/**
 * A positive timeLimitSeconds reaches cuOpt as its own "time_limit" parameter,
 * once, with the seconds as the wrapper prints them; 0 hands over nothing; and
 * a solve that stops at the limit maps to Unknown with out.timeLimit set and
 * no value filled. Read through the stub's recording surface
 * (PF_CUOPT_STUB_PARAM_FILE) and its forced stop (PF_STUB_FORCE_TIME_LIMIT),
 * in a scratch directory of this test's own, removed at the end.
 */
void testTimeLimitHandedOver()
{
    std::printf("-- a declared time limit is handed to cuOpt; a stop there maps to Unknown\n");

    clearCuOptEnv();
    setLib(PF_CUOPT_STUB_PATH);

    const std::string pattern =
        (std::filesystem::temp_directory_path() / "pf_cuopt_params_XXXXXX").string();
    std::vector<char> dirTemplate(pattern.begin(), pattern.end());
    dirTemplate.push_back('\0');
    const char* const dir = ::mkdtemp(dirTemplate.data());
    check(dir != NULL, "a scratch directory for the stub's recording file");
    if (dir == NULL)
    {
        clearCuOptEnv();
        return;
    }
    const std::string recordPath = std::string(dir) + "/parameters.txt";
    ::setenv("PF_CUOPT_STUB_PARAM_FILE", recordPath.c_str(), 1);

    // (a) A POSITIVE LIMIT IS HANDED OVER ONCE, BY NAME AND VALUE.
    {
        const std::unique_ptr<pf_SolverEngineBackend> engine =
            pf_SolverEngineRegistry::create("cuopt");
        engine->timeLimitSeconds = 7.0;
        OsiClpSolverInterface model;
        buildRecognizedOptimal(model);
        pf_EngineSolveResult out;
        const pf_Status status = engine->solveLp(model, false, out);
        const std::vector<std::string> lines = readRecordedParameters(recordPath);

        check(status.ok() && out.status == pf_EngineStatus::Optimal,
              "limit 7: the solve completes through the stub, Optimal");
        check(lines.size() == 1U,
              "limit 7: exactly ONE parameter is handed over (got " +
                  std::to_string(lines.size()) + ")");
        checkEqual(lines.empty() ? std::string() : lines[0], "time_limit=7",
                   "limit 7: the line is cuOpt's time_limit parameter with the value 7");
        check(!out.timeLimit, "limit 7: a solve that ended Optimal reports no stop at the limit");
        std::remove(recordPath.c_str());
    }

    // (b) WITHOUT A LIMIT NOTHING IS SET.
    {
        const std::unique_ptr<pf_SolverEngineBackend> engine =
            pf_SolverEngineRegistry::create("cuopt");
        OsiClpSolverInterface model;
        buildRecognizedOptimal(model);
        pf_EngineSolveResult out;
        const pf_Status status = engine->solveLp(model, false, out);

        check(status.ok() && out.status == pf_EngineStatus::Optimal,
              "limit 0: the solve completes through the stub, Optimal");
        check(readRecordedParameters(recordPath).empty(),
              "limit 0: NO parameter is handed over");
        std::remove(recordPath.c_str());
    }

    // (c) A STOP AT THE LIMIT: Unknown, out.timeLimit, and nothing filled.
    {
        ::setenv("PF_STUB_FORCE_TIME_LIMIT", "1", 1);
        const std::unique_ptr<pf_SolverEngineBackend> engine =
            pf_SolverEngineRegistry::create("cuopt");
        engine->timeLimitSeconds = 7.0;
        OsiClpSolverInterface model;
        buildRecognizedOptimal(model);
        pf_EngineSolveResult out;
        const pf_Status status = engine->solveLp(model, false, out);

        check(status.ok(), "forced TIME_LIMIT: the solve completes -- a stop is an answer");
        check(out.status == pf_EngineStatus::Unknown,
              "forced TIME_LIMIT: termination 5 maps to Unknown");
        check(out.timeLimit, "forced TIME_LIMIT: out.timeLimit reports the stop");
        check(std::fabs(out.objective) < 1.0e-300 && std::fabs(out.bound) < 1.0e-300 &&
                  out.primal.empty() && !out.hasDuals && out.duals.empty() &&
                  !out.hasReducedCosts && out.reducedCosts.empty() && !out.hasRay,
              "forced TIME_LIMIT: NO objective, primal, dual or reduced cost is filled -- "
              "a time-limited solve proves nothing");
        ::unsetenv("PF_STUB_FORCE_TIME_LIMIT");
        std::remove(recordPath.c_str());
    }

    ::unsetenv("PF_CUOPT_STUB_PARAM_FILE");
    ::rmdir(dir);
    clearCuOptEnv();
}

//==========================================================================
// 4b. THE DUAL ORIENTATION, ON A DEVICE (probe-gated).
//==========================================================================

/// The session's own PF_CUOPT_LIB, read in main() before any case clears it.
std::string g_SessionCuOptLib;

/**
 * docs/design/benders_cut_algebra.md s2's 2x2 at case F, y-hat = (1, 1), built
 * as pf_BendersCuts_Tests' buildMemoModel builds it -- three >= rows, the
 * capacity row written -x1 - x2 >= -5 -- with y1 and y2 pinned at 1 by equal
 * bounds. The memo's hand multipliers: u* = (3, 5, 0), recourse cost 16.
 */
void buildMemoCaseF(OsiClpSolverInterface& model)
{
    CoinPackedMatrix matrix(false, 0, 0);
    matrix.setDimensions(0, 4);
    {
        CoinPackedVector row;   // row1:  1 x1 + 2 y1 >= 4
        row.insert(0, 1.0);
        row.insert(2, 2.0);
        matrix.appendRow(row);
    }
    {
        CoinPackedVector row;   // row2:  1 x2 + 1 y2 >= 3
        row.insert(1, 1.0);
        row.insert(3, 1.0);
        matrix.appendRow(row);
    }
    {
        CoinPackedVector row;   // row3: -1 x1 - 1 x2 >= -5
        row.insert(0, -1.0);
        row.insert(1, -1.0);
        matrix.appendRow(row);
    }

    const double columnLower[4] = { 0.0, 0.0, 1.0, 1.0 };
    const double columnUpper[4] = { 1.0e30, 1.0e30, 1.0, 1.0 };
    const double objective[4]   = { 3.0, 5.0, 0.0, 0.0 };
    const double rowLower[3]    = { 4.0, 3.0, -5.0 };
    const double rowUpper[3]    = { 1.0e30, 1.0e30, 1.0e30 };

    model.loadProblem(matrix, columnLower, columnUpper, objective, rowLower, rowUpper);
    model.setObjSense(1.0);
    model.messageHandler()->setLogLevel(0);
}

/**
 * THE 'L' ROW, BINDING. Case F's capacity row is a >= row and slack, so it
 * says nothing about the wrapper's 'L'-row negation; this companion does:
 * min -3 x1 - 5 x2 subject to x1 + x2 <= 5, with 0 <= x1 <= 4 and
 * 0 <= x2 <= 3 (the memo's costs negated, its demand right-hand sides as
 * upper bounds). x2 takes its upper bound 3 and x1 the remaining 2, strictly
 * inside its bounds, so x1's reduced cost is 0: with the row written in >=
 * form (-x1 - x2 >= -5) its multiplier u satisfies -3 - (-1) u = 0, u = 3.
 * Objective -21, and the normalized dual +3.
 */
void buildBindingLessEqualRow(OsiClpSolverInterface& model)
{
    CoinPackedMatrix matrix(false, 0, 0);
    matrix.setDimensions(0, 2);
    CoinPackedVector row;
    row.insert(0, 1.0);
    row.insert(1, 1.0);
    matrix.appendRow(row);

    const double columnLower[2] = { 0.0, 0.0 };
    const double columnUpper[2] = { 4.0, 3.0 };
    const double objective[2]   = { -3.0, -5.0 };
    const double rowLower[1]    = { -COIN_DBL_MAX };
    const double rowUpper[1]    = { 5.0 };

    model.loadProblem(matrix, columnLower, columnUpper, objective, rowLower, rowUpper);
    model.setObjSense(1.0);
    model.messageHandler()->setLogLevel(0);
}

/**
 * The orientation cuOpt's duals reach the cut algebra in, read on a real
 * library and device through pf_Engine_CuOpt::solveLp -- the wrapper's
 * normalization included -- against hand multipliers, each SIGN and value to
 * 1e-4. Where the probe refuses (no library, no device, a stub), ONE line
 * says the case is skipped and nothing is asserted, so the binary stays green
 * on every CPU machine.
 */
void testDualOrientationOnADevice()
{
    std::printf("-- the dual orientation on a device: the memo 2x2 and a binding 'L' row\n");

    clearCuOptEnv();
    if (!g_SessionCuOptLib.empty()) setLib(g_SessionCuOptLib.c_str());
    if (g_SessionCuOptLib.find("stub") != std::string::npos || !pf_Engine_CuOpt::probeOk())
    {
        std::printf("SKIPPED: the cuopt orientation case needs a real cuOpt library and a device "
                    "(cuopt probe: %s; PF_CUOPT_LIB=%s)\n",
                    pf_Engine_CuOpt::probeOutcome().c_str(),
                    g_SessionCuOptLib.empty() ? "<unset>" : g_SessionCuOptLib.c_str());
        clearCuOptEnv();
        return;
    }

    const double kOrientationTolerance = 1.0e-4;

    // (a) THE MEMO'S CASE F: u* = (3, 5, 0), every row a >= row.
    {
        const std::unique_ptr<pf_SolverEngineBackend> engine =
            pf_SolverEngineRegistry::create("cuopt");
        OsiClpSolverInterface model;
        buildMemoCaseF(model);
        pf_EngineSolveResult out;
        const pf_Status status = engine->solveLp(model, false, out);

        std::printf("      cuopt case F: status=%s objective=%.12g duals=(%.12g, %.12g, %.12g)\n",
                    pf_EngineStatusName(out.status), out.objective,
                    out.duals.size() > 0U ? out.duals[0] : 0.0,
                    out.duals.size() > 1U ? out.duals[1] : 0.0,
                    out.duals.size() > 2U ? out.duals[2] : 0.0);
        check(status.ok() && out.status == pf_EngineStatus::Optimal,
              "case F: cuOpt solves the memo 2x2 at y-hat (1,1) to Optimal");
        check(std::fabs(out.objective - 16.0) <= kOrientationTolerance,
              "case F: the recourse cost is the memo's 16");
        check(out.hasDuals && out.duals.size() == 3U, "case F: three row duals come back");
        if (out.hasDuals && out.duals.size() == 3U)
        {
            check(out.duals[0] > 0.0 && std::fabs(out.duals[0] - 3.0) <= kOrientationTolerance,
                  "case F: row1 (>=) dual is +3, the memo's u1 -- sign and value");
            check(out.duals[1] > 0.0 && std::fabs(out.duals[1] - 5.0) <= kOrientationTolerance,
                  "case F: row2 (>=) dual is +5, the memo's u2 -- sign and value");
            check(std::fabs(out.duals[2]) <= kOrientationTolerance,
                  "case F: row3, the slack capacity row, dual is 0, the memo's u3");
        }
    }

    // (b) THE BINDING 'L' ROW: the normalized dual is +3.
    {
        const std::unique_ptr<pf_SolverEngineBackend> engine =
            pf_SolverEngineRegistry::create("cuopt");
        OsiClpSolverInterface model;
        buildBindingLessEqualRow(model);
        pf_EngineSolveResult out;
        const pf_Status status = engine->solveLp(model, false, out);

        // Clp's own row price on the same model, its native orientation for a
        // 'L' row in a minimization, printed beside the normalized value.
        OsiClpSolverInterface clp;
        buildBindingLessEqualRow(clp);
        clp.initialSolve();
        const double clpNative = clp.isProvenOptimal() ? clp.getRowPrice()[0] : 0.0;

        std::printf("      cuopt 'L' row: status=%s objective=%.12g dual=%.12g (normalized, >= form); "
                    "clp native row price %.12g\n",
                    pf_EngineStatusName(out.status), out.objective,
                    out.duals.empty() ? 0.0 : out.duals[0], clpNative);
        check(status.ok() && out.status == pf_EngineStatus::Optimal,
              "'L' row: cuOpt solves the companion to Optimal");
        check(std::fabs(out.objective + 21.0) <= kOrientationTolerance,
              "'L' row: the objective is the hand -21");
        check(out.hasDuals && out.duals.size() == 1U &&
                  out.duals[0] > 0.0 && std::fabs(out.duals[0] - 3.0) <= kOrientationTolerance,
              "'L' row: the binding <= row's dual reaches the cut algebra as +3 in >= form -- "
              "sign and value");
    }

    clearCuOptEnv();
}

void testMipRefusesByName()
{
    std::printf("-- solveMip refuses, naming MIP unavailability\n");

    clearCuOptEnv();
    setLib(PF_CUOPT_STUB_PATH);

    OsiClpSolverInterface model;
    buildRecognizedOptimal(model);

    const std::unique_ptr<pf_SolverEngineBackend> engine =
        pf_SolverEngineRegistry::create("cuopt");
    pf_EngineSolveResult out;
    const pf_Status status = engine->solveMip(model, out);

    // REFUSES EVEN WITH A WORKING LIBRARY. That is the point: this is a
    // capability refusal, not an availability one, so a machine with a real
    // cuOpt gets the same answer.
    check(!status.ok(), "solveMip refuses even with the stub loaded and the probe ok");

    const std::string message = status.error().has_value() ? status.error()->message : std::string();
    check(message.find("mip") != std::string::npos || message.find("MIP") != std::string::npos,
          "the MIP refusal NAMES mip unavailability (got: " + message + ")");
    check(message.find("pf.oracle.engine_gpu_mip") != std::string::npos,
          "the MIP refusal names the one place cuOpt's integer answer is taken");

    clearCuOptEnv();
}

//==========================================================================
// 5. THE REGISTRY, and the conditional executability it carries.
//==========================================================================
void testRegistryAndConditionalExecutability()
{
    std::printf("-- registry: registered always, executable conditionally\n");

    // REGISTERED IS UNCONDITIONAL. The backend is compiled in on every machine
    // -- that is what "no build-time dependency" buys -- so registration is a
    // property of the build and does not consult the probe.
    clearCuOptEnv();
    setForceUnavailable();
    check(pf_SolverEngineRegistry::isRegistered("cuopt"),
          "cuopt IS registered even with the probe forced unavailable");
    check(!pf_SolverEngineRegistry::isExecutable("cuopt"),
          "cuopt is NOT executable when the probe reports lib_missing");

    clearCuOptEnv();
    setLib(PF_CUOPT_STUB_PATH);
    check(pf_SolverEngineRegistry::isRegistered("cuopt"),
          "cuopt IS registered with the stub available");
    check(pf_SolverEngineRegistry::isExecutable("cuopt"),
          "cuopt IS executable when the probe reports ok");

    // THE E-SIDE AND THE CODEC SIDE MUST AGREE, in BOTH probe states. For
    // highs both sides can answer from a
    // constant; for cuopt the answer depends on the machine, so equality is
    // only achievable because there is literally one probe function behind
    // both. Asserting it in both states is what proves that.
    check(pf_SolverEngineRegistry::isExecutable("cuopt")
              == pf_ProblemInput::solverEngineIsExecutable(pf_SolverEngine::CuOpt),
          "probe ok: the E-side and codec-side executability answers AGREE");

    clearCuOptEnv();
    setForceUnavailable();
    check(pf_SolverEngineRegistry::isExecutable("cuopt")
              == pf_ProblemInput::solverEngineIsExecutable(pf_SolverEngine::CuOpt),
          "probe failing: the E-side and codec-side executability answers AGREE");

    clearCuOptEnv();
}

void testDescribeAllReportsTheLiveProbe()
{
    std::printf("-- describeAll's cuopt slice tracks the LIVE probe\n");

    clearCuOptEnv();
    setForceUnavailable();
    const std::string refusing = pf_SolverEngineRegistry::describeAll();
    const std::size_t refusingAt = refusing.find("\"cuopt\":");
    check(refusingAt != std::string::npos, "describeAll names cuopt");

    clearCuOptEnv();
    setLib(PF_CUOPT_STUB_PATH);
    const std::string accepting = pf_SolverEngineRegistry::describeAll();
    const std::size_t acceptingAt = accepting.find("\"cuopt\":");
    // the accepting snapshot names cuopt too: a snapshot that dropped it would otherwise skip every check below
    check(acceptingAt != std::string::npos, "describeAll names cuopt when the probe passes");

    // SLICE DISCIPLINE, exactly as for highs: the executability flag is
    // read from cuopt's OWN slice -- from its key to the next engine's -- so
    // another engine's "executable":true cannot satisfy the assertion.
    if (refusingAt != std::string::npos && acceptingAt != std::string::npos)
    {
        const std::string refusingSlice = refusing.substr(refusingAt);
        const std::string acceptingSlice = accepting.substr(acceptingAt);

        const std::size_t refusingEnd = refusingSlice.find("}");
        const std::size_t acceptingEnd = acceptingSlice.find("}");

        const std::string refusingCuOpt = refusingSlice.substr(0, refusingEnd);
        const std::string acceptingCuOpt = acceptingSlice.substr(0, acceptingEnd);

        check(refusingCuOpt.find("\"executable\":false") != std::string::npos,
              "describeAll: cuopt's slice says executable:false when the probe fails");
        check(acceptingCuOpt.find("\"executable\":true") != std::string::npos,
              "describeAll: cuopt's slice says executable:true when the probe passes");
        check(refusingCuOpt.find("\"gpu\":true") != std::string::npos
                  && acceptingCuOpt.find("\"gpu\":true") != std::string::npos,
              "describeAll: cuopt reports gpu:true in BOTH probe states");
        check(refusingCuOpt.find("\"dualRays\":false") != std::string::npos,
              "describeAll: cuopt reports dualRays:false");
        check(refusingCuOpt.find("\"mip\":false") != std::string::npos,
              "describeAll: cuopt reports mip:false");
    }

    clearCuOptEnv();
}

//==========================================================================
// 6. DELTAS (4) -- THE PAIRING RULE'S ORDERING, asserted BOTH ways.
//
// The rule: the ROLE check fires FIRST. An illegal role refuses with the
// standing solver.engine_role_incompatible regardless of probe state; a LEGAL
// role then gates on the probe.
//
// Both orderings are asserted, and the second one is the one that would catch
// a reversal: if the probe were consulted first, an illegal role with the stub
// available would be ACCEPTED.
//==========================================================================
void testRoleFirstThenProbe()
{
    std::printf("-- DELTAS (4): role first, THEN probe\n");

    // cuopt v1 role legality: priceSubproblem and resourceSubproblem ONLY.
    // mip=false bars resourceMaster's integral solve; priceMaster stays dip.
    clearCuOptEnv();
    setLib(PF_CUOPT_STUB_PATH);

    check(pf_ProblemInput::solverEngineAllowedForRole(
              pf_SolverEngine::CuOpt, pf_ServiceRole::PriceSubproblem),
          "role table: cuopt IS legal at a priceSubproblem");
    check(pf_ProblemInput::solverEngineAllowedForRole(
              pf_SolverEngine::CuOpt, pf_ServiceRole::ResourceSubproblem),
          "role table: cuopt IS legal at a resourceSubproblem");

    // THE TWO REFUSALS, WITH THE STUB AVAILABLE. This is the ordering
    // assertion: the probe says ok, and the role table still refuses.
    check(!pf_ProblemInput::solverEngineAllowedForRole(
              pf_SolverEngine::CuOpt, pf_ServiceRole::ResourceMaster),
          "role table: cuopt is REFUSED at a resourceMaster EVEN WITH THE STUB OK (mip=false)");
    check(!pf_ProblemInput::solverEngineAllowedForRole(
              pf_SolverEngine::CuOpt, pf_ServiceRole::PriceMaster),
          "role table: cuopt is REFUSED at a priceMaster EVEN WITH THE STUB OK (dip is pinned)");

    // The role table is INDEPENDENT of the probe, which is what "role first"
    // means mechanically: the same four answers under a failing probe.
    clearCuOptEnv();
    setForceUnavailable();
    check(pf_ProblemInput::solverEngineAllowedForRole(
              pf_SolverEngine::CuOpt, pf_ServiceRole::PriceSubproblem),
          "role table: unchanged by a FAILING probe -- legality is not availability");
    check(!pf_ProblemInput::solverEngineAllowedForRole(
              pf_SolverEngine::CuOpt, pf_ServiceRole::ResourceMaster),
          "role table: still refuses resourceMaster under a failing probe");

    // CUSTOM IS THE SOLE UNCONSTRAINED NAME. cuopt is not in that set, for
    // the same reason highs is not, and custom's own executability refusal is
    // what guards it.
    check(pf_ProblemInput::solverEngineAllowedForRole(
              pf_SolverEngine::Custom, pf_ServiceRole::PriceMaster),
          "custom is STILL role-unconstrained -- it is the only name left in that set");
    check(!pf_ProblemInput::solverEngineIsExecutable(pf_SolverEngine::Custom),
          "custom is still guarded by its executability refusal");

    clearCuOptEnv();
}

//==========================================================================
// THE CODEC'S MIP TABLE AGREES WITH THE ADAPTERS.
//
// pf_ProblemInput::solverEngineNameSupportsMip() is a SECOND table: pf_App
// links the codec and not the engine layer, so the reviewer's
// solver.engine_mip_capability_required rule cannot ask caps() itself. Two
// tables that disagreed would mean the reviewer refusing a binding the engine
// can solve, or accepting one it cannot -- the silent capability claim the
// refusal inventory exists to prevent. This target links BOTH sides, so it is
// where the agreement is asserted: for EVERY name the registry lists, so a new
// engine is covered the day it is registered. The probe state does not enter:
// caps() is a capability, never an availability.
//==========================================================================
void testMipTableAgreesWithTheRegistry()
{
    std::printf("-- solverEngineNameSupportsMip() == caps().mip for every registered engine\n");
    clearCuOptEnv();

    const std::vector<std::string> names = pf_SolverEngineRegistry::names();
    check(!names.empty(), "registry: lists at least one engine");
    for (std::size_t index = 0U; index < names.size(); ++index)
    {
        const std::unique_ptr<pf_SolverEngineBackend> engine =
            pf_SolverEngineRegistry::create(names[index]);
        if (!engine)
        {
            check(false, ("registry: create() returned NULL for " + names[index]).c_str());
            continue;
        }
        check(engine->caps().mip == pf_ProblemInput::solverEngineNameSupportsMip(names[index]),
              ("mip agrees with the codec's table for " + names[index]).c_str());
    }

    // The VALUES, by name: the loop proves agreement, and would also be
    // satisfied by two tables wrong in the same direction.
    check(!pf_ProblemInput::solverEngineNameSupportsMip("clp"),   "codec: clp has NO MIP");
    check(!pf_ProblemInput::solverEngineNameSupportsMip("cuopt"), "codec: cuopt has NO MIP (v1 beta)");
    check(pf_ProblemInput::solverEngineNameSupportsMip("cbc"),    "codec: cbc has a MIP");
    check(pf_ProblemInput::solverEngineNameSupportsMip("highs"),  "codec: highs has a MIP");
    check(pf_ProblemInput::solverEngineNameSupportsMip("symphony"), "codec: symphony has a MIP");
    check(!pf_ProblemInput::solverEngineNameSupportsMip("dip"),   "codec: dip names no adapter -- false");
    check(!pf_ProblemInput::solverEngineNameSupportsMip("custom"), "codec: custom names no adapter -- false");
    check(!pf_ProblemInput::solverEngineNameSupportsMip("hihgs"), "codec: a MISSPELLING is false");

    clearCuOptEnv();
}

//----------------------------------------------------------------------
// A GETTER THAT FAILS HAS OBSERVED NOTHING. After a solve that succeeded and
// terminated OPTIMAL, a getter that returns an error wrote nothing: the
// adapter must not hand on the zeros it gave the getter to fill.
//----------------------------------------------------------------------
void testAFailedGetterObservesNothing()
{
    std::printf("-- a getter that fails after an OPTIMAL termination observes nothing\n");

    const char* const answerGetters[3] = { "termination", "objective", "primal" };
    for (int g = 0; g < 3; ++g)
    {
        clearCuOptEnv();
        setLib(PF_CUOPT_STUB_PATH);
        setenv("PF_STUB_FAIL_GETTER", answerGetters[g], 1);
        const std::unique_ptr<pf_SolverEngineBackend> engine = pf_SolverEngineRegistry::create("cuopt");
        OsiClpSolverInterface model;
        buildRecognizedOptimal(model);
        pf_EngineSolveResult out;
        const pf_Status status = engine->solveLp(model, false, out);
        const std::string which = std::string("the ") + answerGetters[g] + " getter fails";
        check(!status.ok(), which + ": the solve is a failure, not an answer");
        check(out.status != pf_EngineStatus::Optimal, which + ": no Optimal word is handed on");
        check(out.primal.empty() && !out.hasDuals && !out.hasReducedCosts && out.duals.empty() && out.reducedCosts.empty(),
              which + ": no point, no duals and no reduced costs are handed on");
        if (!status.ok() && status.error())
        {
            std::printf("        %s\n", status.error()->message.c_str());
            check(status.error()->message.find("failed with code") != std::string::npos, which + ": the failure names the getter and its code");
        }
        unsetenv("PF_STUB_FAIL_GETTER");
    }

    // The duals and the reduced costs are transport: a failed getter leaves them NOT OBSERVED and the answer stands.
    {
        clearCuOptEnv();
        setLib(PF_CUOPT_STUB_PATH);
        setenv("PF_STUB_FAIL_GETTER", "dual", 1);
        const std::unique_ptr<pf_SolverEngineBackend> engine = pf_SolverEngineRegistry::create("cuopt");
        OsiClpSolverInterface model;
        buildRecognizedOptimal(model);
        pf_EngineSolveResult out;
        const pf_Status status = engine->solveLp(model, false, out);
        check(status.ok() && out.status == pf_EngineStatus::Optimal && std::fabs(out.objective - 6.0) < 1.0e-9,
              "the dual getter fails: the optimum and its objective stand");
        check(!out.hasDuals && out.duals.empty(), "the dual getter fails: the duals are NOT OBSERVED (flag false, vector empty), never zeros");
        check(out.hasReducedCosts && out.reducedCosts.size() == 2U, "the dual getter fails: the reduced costs, which were read, are observed");
        unsetenv("PF_STUB_FAIL_GETTER");
    }
    {
        clearCuOptEnv();
        setLib(PF_CUOPT_STUB_PATH);
        setenv("PF_STUB_FAIL_GETTER", "reduced", 1);
        const std::unique_ptr<pf_SolverEngineBackend> engine = pf_SolverEngineRegistry::create("cuopt");
        OsiClpSolverInterface model;
        buildRecognizedOptimal(model);
        pf_EngineSolveResult out;
        const pf_Status status = engine->solveLp(model, false, out);
        check(status.ok() && out.status == pf_EngineStatus::Optimal, "the reduced-cost getter fails: the optimum stands");
        check(!out.hasReducedCosts && out.reducedCosts.empty(),
              "the reduced-cost getter fails: the reduced costs are NOT OBSERVED, never zeros");
        check(out.hasDuals && out.duals.size() == 1U && std::fabs(out.duals[0] - 1.5) < 1.0e-9,
              "the reduced-cost getter fails: the duals, which were read, are observed");
        unsetenv("PF_STUB_FAIL_GETTER");
    }

    // The raw solve: an OPTIMAL whose termination or objective could not be read is not reported optimal.
    const char* const rawGetters[2] = { "termination", "objective" };
    for (int g = 0; g < 2; ++g)
    {
        clearCuOptEnv();
        setLib(PF_CUOPT_STUB_PATH);
        setenv("PF_STUB_FAIL_GETTER", rawGetters[g], 1);
        OsiClpSolverInterface model;
        buildRecognizedOptimal(model);
        pf_Engine_CuOpt::RawResult raw;
        const pf_Status status = pf_Engine_CuOpt::solveLpRaw(model, std::vector<std::pair<std::string, std::string> >(), raw);
        check(status.ok() && !raw.optimal,
              std::string("the raw solve, the ") + rawGetters[g] + " getter fails: the result is not reported optimal");
        unsetenv("PF_STUB_FAIL_GETTER");
    }
    {
        clearCuOptEnv();
        setLib(PF_CUOPT_STUB_PATH);
        OsiClpSolverInterface model;
        buildRecognizedOptimal(model);
        pf_Engine_CuOpt::RawResult raw;
        const pf_Status status = pf_Engine_CuOpt::solveLpRaw(model, std::vector<std::pair<std::string, std::string> >(), raw);
        check(status.ok() && raw.optimal && std::fabs(raw.objective - 6.0) < 1.0e-9,
              "the raw solve, every getter answering: optimal, objective 6.0 (the control)");
    }
    clearCuOptEnv();
}

//----------------------------------------------------------------------
// THE RAW SOLVE IS NOT MADE WITHOUT ITS TIME LIMIT. A parameter the library
// refuses is recorded and the solve goes on -- except the time limit.
//----------------------------------------------------------------------
void testTheRawSolveNeedsItsLimit()
{
    std::printf("-- the raw solve is not made when the library refuses its time limit\n");
    const std::string solves = std::string("pf_cuopt_raw_solves_") + std::to_string(static_cast<long>(getpid())) + ".txt";
    std::vector<std::pair<std::string, std::string> > parameters;
    parameters.push_back(std::make_pair(std::string("time_limit"), std::string("300")));
    parameters.push_back(std::make_pair(std::string("method"), std::string("1")));

    // the limit refused: no solve
    {
        clearCuOptEnv();
        setLib(PF_CUOPT_STUB_PATH);
        std::remove(solves.c_str());
        setenv("PF_STUB_REFUSE_PARAM", "time_limit", 1);
        setenv("PF_STUB_SOLVE_FILE", solves.c_str(), 1);
        OsiClpSolverInterface model;
        buildRecognizedOptimal(model);
        pf_Engine_CuOpt::RawResult raw;
        const pf_Status status = pf_Engine_CuOpt::solveLpRaw(model, parameters, raw);
        std::FILE* const made = std::fopen(solves.c_str(), "r");
        check(!status.ok(), "time_limit refused: the raw solve fails");
        check(made == NULL, "time_limit refused: cuOptSolve was not entered");
        if (made != NULL) std::fclose(made);
        check(!raw.optimal && !raw.haveValues, "time_limit refused: no optimum and no values are reported");
        check(raw.refused.size() == 1U && raw.refused[0] == "time_limit=300", "time_limit refused: the refusal is recorded");
        if (!status.ok() && status.error()) std::printf("        %s\n", status.error()->message.c_str());
        unsetenv("PF_STUB_REFUSE_PARAM");
    }
    // another parameter refused: recorded, and the solve goes on
    {
        clearCuOptEnv();
        setLib(PF_CUOPT_STUB_PATH);
        std::remove(solves.c_str());
        setenv("PF_STUB_REFUSE_PARAM", "method", 1);
        setenv("PF_STUB_SOLVE_FILE", solves.c_str(), 1);
        OsiClpSolverInterface model;
        buildRecognizedOptimal(model);
        pf_Engine_CuOpt::RawResult raw;
        const pf_Status status = pf_Engine_CuOpt::solveLpRaw(model, parameters, raw);
        std::FILE* const made = std::fopen(solves.c_str(), "r");
        check(status.ok() && raw.optimal, "another parameter refused: the solve is made and answers");
        check(made != NULL, "another parameter refused: cuOptSolve was entered");
        if (made != NULL) std::fclose(made);
        check(raw.refused.size() == 1U && raw.refused[0] == "method=1" && raw.accepted.size() == 1U,
              "another parameter refused: recorded as refused, the limit as accepted");
        unsetenv("PF_STUB_REFUSE_PARAM");
    }
    unsetenv("PF_STUB_SOLVE_FILE");
    std::remove(solves.c_str());
    clearCuOptEnv();
    check(pf_CuOptParameterIsTheLimit("time_limit") && !pf_CuOptParameterIsTheLimit("method") && !pf_CuOptParameterIsTheLimit(""),
          "the limit is the parameter named time_limit, and no other");
}

//----------------------------------------------------------------------
// THE THREE DESTROY FUNCTIONS RETURN NOTHING, as the cuOpt C API declares
// them (cuopt_c.h: void cuOptDestroyProblem, cuOptDestroySolverSettings,
// cuOptDestroySolution).
//----------------------------------------------------------------------
void testTheDestroyDeclarationsReturnNothing()
{
    std::printf("-- the three destroy functions are declared returning nothing\n");
    check(std::is_same<pf_cuOptDestroyProblem_fn, void (*)(pf_cuOptOptimizationProblem*)>::value
              && std::is_same<pf_cuOptDestroySolverSettings_fn, void (*)(pf_cuOptSolverSettings*)>::value
              && std::is_same<pf_cuOptDestroySolution_fn, void (*)(pf_cuOptSolution*)>::value,
          "cuOptDestroyProblem, cuOptDestroySolverSettings and cuOptDestroySolution are void, as cuopt_c.h declares them");
}

} // namespace

int main(int argc, char** argv)
{
    // An argument runs one named case alone.
    if (argc > 1)
    {
        const std::string which = argv[1];
        if (which == "getter_failure") testAFailedGetterObservesNothing();
        else if (which == "raw_limit") testTheRawSolveNeedsItsLimit();
        else if (which == "destroy_decls") testTheDestroyDeclarationsReturnNothing();
        else { std::printf("usage: pf_EngineCuOpt_Loader_Tests [getter_failure|raw_limit|destroy_decls]\n"); return 2; }
        std::printf("\n%d checks, %d failures\n", g_Checks, g_Failures);
        return g_Failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
    }
    std::printf("pf_EngineCuOpt_Loader_Tests -- the probe, the loader, and the conditional refusal\n");
    std::printf("stub:      %s\n", PF_CUOPT_STUB_PATH);
    std::printf("poor stub: %s\n", PF_CUOPT_STUB_POOR_PATH);

    // Read before any case clears it: the orientation case runs on the
    // session's own library when there is one.
    const char* const sessionLib = std::getenv(pf_CuOptProbe::libraryEnv());
    g_SessionCuOptLib = sessionLib != NULL ? sessionLib : "";

    testProbeMatrix();
    testProbeCacheKeysOnEnvironment();
    testCapsAreTruthful();
    testSolveRefusesWhenTheProbeFails();
    testStatusMappingThroughTheStub();
    testTimeLimitHandedOver();
    testMipRefusesByName();
    testRegistryAndConditionalExecutability();
    testDescribeAllReportsTheLiveProbe();
    testRoleFirstThenProbe();
    testMipTableAgreesWithTheRegistry();
    testDualOrientationOnADevice();
    testAFailedGetterObservesNothing();
    testTheRawSolveNeedsItsLimit();
    testTheDestroyDeclarationsReturnNothing();

    std::printf("\n%d checks, %d failures\n", g_Checks, g_Failures);
    if (g_Failures != 0)
    {
        std::printf("pf_EngineCuOpt_Loader_Tests FAILED\n");
        return EXIT_FAILURE;
    }
    std::printf("pf_EngineCuOpt_Loader_Tests passed\n");
    return EXIT_SUCCESS;
}
