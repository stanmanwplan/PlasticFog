#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_CuOptOwnership_Tests.py -- the cuOpt adapter releases every native handle it acquired -- the problem, the settings
# and the solution -- when allocating a result throws, on the ordinary, the raw and the integer path alike (the raw path
# also with a starting point handed to the two setters), and on a solve that returns normally: pf_Engine_CuOpt.cpp
# compiled whole against a library stand-in that counts live handles and can make the first result vector's allocation
# throw.
#   pf_CuOptOwnership_Tests.py --source <pf_Engine_CuOpt.cpp> [--compiler <c++>]
"""Exercise the adapter's C++ body with explicit solver and loader substitutes."""
import argparse
from pathlib import Path
import re
import subprocess
import tempfile

pf_fixture = r'''
#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <iostream>
#include <limits>
#include <new>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

static bool pf_throwNext = false;
static bool pf_injectFailure = false;
static bool pf_mipMode = false;   // the integer path reads no objective: the throw is armed at its termination getter
static int pf_liveHandles = 0;
static char pf_events[32] = {};
static unsigned pf_eventCount = 0;
static void pf_event(char pf_value) { pf_events[pf_eventCount++] = pf_value; }
void* operator new(std::size_t pf_bytes)
{
    if (pf_throwNext) { pf_throwNext = false; throw std::bad_alloc(); }
    if (void* pf_memory = std::malloc(pf_bytes ? pf_bytes : 1U)) return pf_memory;
    throw std::bad_alloc();
}
void operator delete(void* pf_memory) noexcept { std::free(pf_memory); }
void operator delete(void* pf_memory, std::size_t) noexcept { std::free(pf_memory); }
void* operator new[](std::size_t pf_bytes) { return ::operator new(pf_bytes); }
void operator delete[](void* pf_memory) noexcept { std::free(pf_memory); }
void operator delete[](void* pf_memory, std::size_t) noexcept { std::free(pf_memory); }

using pf_cuOptOptimizationProblem = void*;
using pf_cuOptSolverSettings = void*;
using pf_cuOptSolution = void*;
using pf_cuOptGetVersion_fn = int32_t (*)(int32_t*, int32_t*, int32_t*);
using pf_cuOptCreateProblem_fn = int32_t (*)(int32_t, int32_t, int32_t, double,
    const double*, const int32_t*, const int32_t*, const double*, const char*,
    const double*, const double*, const double*, const char*, pf_cuOptOptimizationProblem*);
using pf_cuOptDestroyProblem_fn = void (*)(pf_cuOptOptimizationProblem*);
using pf_cuOptCreateSolverSettings_fn = int32_t (*)(pf_cuOptSolverSettings*);
using pf_cuOptDestroySolverSettings_fn = void (*)(pf_cuOptSolverSettings*);
using pf_cuOptSetParameter_fn = int32_t (*)(pf_cuOptSolverSettings, const char*, const char*);
using pf_cuOptSolve_fn = int32_t (*)(pf_cuOptOptimizationProblem, pf_cuOptSolverSettings, pf_cuOptSolution*);
using pf_cuOptDestroySolution_fn = void (*)(pf_cuOptSolution*);
using pf_cuOptGetTerminationStatus_fn = int32_t (*)(pf_cuOptSolution, int32_t*);
using pf_cuOptGetObjectiveValue_fn = int32_t (*)(pf_cuOptSolution, double*);
using pf_cuOptGetPrimalSolution_fn = int32_t (*)(pf_cuOptSolution, double*);
using pf_cuOptGetDualSolution_fn = int32_t (*)(pf_cuOptSolution, double*);
using pf_cuOptGetReducedCosts_fn = int32_t (*)(pf_cuOptSolution, double*);
using pf_cuOptSetInitialPrimalSolution_fn = int32_t (*)(pf_cuOptSolverSettings, const double*, int32_t);
using pf_cuOptSetInitialDualSolution_fn = int32_t (*)(pf_cuOptSolverSettings, const double*, int32_t);
using pf_cuOptIsMIP_fn = int32_t (*)(pf_cuOptOptimizationProblem, int32_t*);
constexpr int32_t PF_CUOPT_SUCCESS = 0, PF_CUOPT_MINIMIZE = 1, PF_CUOPT_MAXIMIZE = -1;
constexpr int32_t PF_CUOPT_CONTINUOUS = 'C', PF_CUOPT_INTEGER = 'I';
constexpr int32_t PF_CUOPT_TERMINATION_STATUS_NO_TERMINATION = 0;
constexpr int32_t PF_CUOPT_TERMINATION_STATUS_OPTIMAL = 1;
constexpr int32_t PF_CUOPT_TERMINATION_STATUS_INFEASIBLE = 2;
constexpr int32_t PF_CUOPT_TERMINATION_STATUS_UNBOUNDED = 3;
constexpr int32_t PF_CUOPT_TERMINATION_STATUS_ITERATION_LIMIT = 4;
constexpr int32_t PF_CUOPT_TERMINATION_STATUS_TIME_LIMIT = 5;
constexpr int32_t PF_CUOPT_TERMINATION_STATUS_NUMERICAL_ERROR = 6;
constexpr int32_t PF_CUOPT_TERMINATION_STATUS_PRIMAL_FEASIBLE = 7;
constexpr int32_t PF_CUOPT_TERMINATION_STATUS_FEASIBLE_FOUND = 8;

static int32_t pf_version(int32_t* pf_a, int32_t* pf_b, int32_t* pf_c)
{ *pf_a = 26; *pf_b = 8; *pf_c = 0; return 0; }
static void* pf_allocate() { ++pf_liveHandles; return std::malloc(1); }
static int32_t pf_createProblem(int32_t, int32_t, int32_t, double,
    const double*, const int32_t*, const int32_t*, const double*, const char*,
    const double*, const double*, const double*, const char*, pf_cuOptOptimizationProblem* pf_out)
{ *pf_out = pf_allocate(); return 0; }
static void pf_destroyProblem(pf_cuOptOptimizationProblem* pf_value)
{ if (*pf_value) { --pf_liveHandles; std::free(*pf_value); *pf_value = nullptr; pf_event('P'); } }
static int32_t pf_createSettings(pf_cuOptSolverSettings* pf_out)
{ *pf_out = pf_allocate(); return 0; }
static void pf_destroySettings(pf_cuOptSolverSettings* pf_value)
{ if (*pf_value) { --pf_liveHandles; std::free(*pf_value); *pf_value = nullptr; pf_event('T'); } }
static int32_t pf_setParameter(pf_cuOptSolverSettings, const char*, const char*) { return 0; }
static int32_t pf_solve(pf_cuOptOptimizationProblem, pf_cuOptSolverSettings, pf_cuOptSolution* pf_out)
{ *pf_out = pf_allocate(); return 0; }
static void pf_destroySolution(pf_cuOptSolution* pf_value)
{ if (*pf_value) { --pf_liveHandles; std::free(*pf_value); *pf_value = nullptr; pf_event('S'); } }
static int32_t pf_termination(pf_cuOptSolution, int32_t* pf_out)
{ *pf_out = PF_CUOPT_TERMINATION_STATUS_OPTIMAL; if (pf_mipMode) pf_throwNext = pf_injectFailure; return 0; }
static int32_t pf_isMip(pf_cuOptOptimizationProblem, int32_t* pf_out) { *pf_out = 1; return 0; }
static int32_t pf_objective(pf_cuOptSolution, double* pf_out)
{ *pf_out = 2.0; pf_throwNext = pf_injectFailure; return 0; }
static int32_t pf_values(pf_cuOptSolution, double* pf_out) { *pf_out = 2.0; return 0; }
static int pf_pointsTaken = 0;
static int32_t pf_takePoint(pf_cuOptSolverSettings pf_settings, const double* pf_values, int32_t pf_size)
{ if (pf_settings == nullptr || pf_values == nullptr || pf_size != 1) return 1; ++pf_pointsTaken; return 0; }

static void* pf_testDlopen(const char*, int) { return reinterpret_cast<void*>(1); }
static int pf_testDlclose(void*) { pf_event('L'); return 0; }
static void* pf_testDlsym(void*, const char* pf_name)
{
#define PF_TEST_SYMBOL(pf_symbol, pf_function) \
    if (std::strcmp(pf_name, pf_symbol) == 0) return reinterpret_cast<void*>(&pf_function)
    PF_TEST_SYMBOL("cuOptGetVersion", pf_version);
    PF_TEST_SYMBOL("cuOptCreateProblem", pf_createProblem);
    PF_TEST_SYMBOL("cuOptDestroyProblem", pf_destroyProblem);
    PF_TEST_SYMBOL("cuOptCreateSolverSettings", pf_createSettings);
    PF_TEST_SYMBOL("cuOptDestroySolverSettings", pf_destroySettings);
    PF_TEST_SYMBOL("cuOptSetParameter", pf_setParameter);
    PF_TEST_SYMBOL("cuOptSolve", pf_solve);
    PF_TEST_SYMBOL("cuOptDestroySolution", pf_destroySolution);
    PF_TEST_SYMBOL("cuOptGetTerminationStatus", pf_termination);
    PF_TEST_SYMBOL("cuOptGetObjectiveValue", pf_objective);
    PF_TEST_SYMBOL("cuOptGetPrimalSolution", pf_values);
    PF_TEST_SYMBOL("cuOptGetDualSolution", pf_values);
    PF_TEST_SYMBOL("cuOptGetReducedCosts", pf_values);
    PF_TEST_SYMBOL("cuOptSetInitialPrimalSolution", pf_takePoint);
    PF_TEST_SYMBOL("cuOptSetInitialDualSolution", pf_takePoint);
    PF_TEST_SYMBOL("cuOptIsMIP", pf_isMip);
#undef PF_TEST_SYMBOL
    return nullptr;
}
#define dlopen pf_testDlopen
#define dlclose pf_testDlclose
#define dlsym pf_testDlsym
#define RTLD_NOW 2
#define RTLD_LOCAL 0

enum class pf_ErrorSeverity { Error };
enum class pf_ErrorCategory { Solver };
struct pf_Error { pf_ErrorSeverity severity{}; pf_ErrorCategory category{}; std::string code, message; };
namespace pf_ErrorCodes {
constexpr const char* GeneralFailure = "general", *InvalidData = "invalid_data", *InvalidState = "invalid_state";
constexpr const char* UnsupportedOperation = "unsupported", *SolverFailed = "solver_failed";
}
class pf_Status {
    bool pf_ok;
public:
    explicit pf_Status(bool pf_value) : pf_ok(pf_value) {}
    static pf_Status success() { return pf_Status(true); }
    static pf_Status failure(pf_Error) { return pf_Status(false); }
    bool ok() const { return pf_ok; }
};
enum class pf_EngineStatus { NotSolved, Optimal, PrimalInfeasible, DualInfeasible, Unknown };
struct pf_EngineCaps {
    bool lp{}, mip{}, duals{}, reducedCosts{}, dualRays{}, warmStartPrimal{}, warmStartDual{};
    bool mipStarts{}, proofStatuses{}, deterministic{}, gpu{};
};
struct pf_EngineSolveResult {
    pf_EngineStatus status = pf_EngineStatus::NotSolved;
    double objective{}, bound{};
    std::vector<double> primal, duals, ray, reducedCosts;
    bool timeLimit{}, hasDuals{}, hasRay{}, hasReducedCosts{};
};
class CoinPackedMatrix {
    int pf_start[1] = {0}, pf_length[1] = {1}, pf_index[1] = {0};
    double pf_coefficient[1] = {1.0};
public:
    const int* getVectorStarts() const { return pf_start; }
    const int* getVectorLengths() const { return pf_length; }
    const int* getIndices() const { return pf_index; }
    const double* getElements() const { return pf_coefficient; }
};
class OsiSolverInterface {
    CoinPackedMatrix pf_matrix;
    double pf_lower[1] = {0.0}, pf_upper[1] = {5.0}, pf_objective[1] = {1.0}, pf_rhs[1] = {2.0};
    char pf_sense[1] = {'G'};
public:
    int getNumCols() const { return 1; }
    int getNumRows() const { return 1; }
    double getInfinity() const { return 1.7976931348623157e308; }
    const CoinPackedMatrix* getMatrixByRow() const { return &pf_matrix; }
    const char* getRowSense() const { return pf_sense; }
    const double* getRightHandSide() const { return pf_rhs; }
    const double* getColLower() const { return pf_lower; }
    const double* getColUpper() const { return pf_upper; }
    const double* getObjCoefficients() const { return pf_objective; }
    double getObjSense() const { return 1.0; }
};
struct pf_CuOptProbeResult {
    bool ok = true, warmStartPrimal = false, warmStartDual = false;
    std::string outcome = "ok", detail;
};
struct pf_CuOptProbe {
    static const char* libraryEnv() { return "PF_TEST_CUOPT_LIBRARY"; }
    static std::vector<std::string> sonameCandidates() { return {"test-cuopt"}; }
    static const pf_CuOptProbeResult& probeCached() { static const pf_CuOptProbeResult pf_value; return pf_value; }
    static bool available() { return true; }
    static std::string outcome() { return "ok"; }
};
static bool pf_EngineNameSupportsDualRays(const char*) { return false; }
static double pf_EngineClockSeconds() { return 0.0; }
static void pf_LogEngineSolve(const char*, const char*, double, pf_EngineStatus) {}
static bool pf_CuOptParameterIsTheLimit(const std::string& pf_name) { return pf_name == "time_limit"; }
class pf_Engine_CuOpt {
public:
    double timeLimitSeconds = 0.0;
    pf_Engine_CuOpt(); ~pf_Engine_CuOpt();
    const char* name() const; pf_EngineCaps caps() const;
    OsiSolverInterface* createOsi(bool);
    bool solvesCallerModel() const;
    static bool probeOk(); static std::string probeOutcome();
    pf_Status solveMip(OsiSolverInterface&, pf_EngineSolveResult&);
    pf_Status solveLp(OsiSolverInterface&, bool, pf_EngineSolveResult&);
    struct RawResult {
        int32_t termination = -1;
        std::string terminationName = "-";
        bool optimal = false, haveValues = false;
        double objective = 0.0, dualObjective = 0.0;
        bool haveDualObjective = false;
        double solveTimeSeconds = -1.0;
        std::vector<double> primal, duals, reducedCosts;
        std::vector<std::string> accepted, refused;
        std::string version = "-";
        bool startGiven = false;
        std::string start = "none";
    };
    struct RawStart {
        const std::vector<double>* primal = nullptr;
        const std::vector<double>* duals = nullptr;
    };
    static pf_Status solveLpRaw(const OsiSolverInterface&,
        const std::vector<std::pair<std::string, std::string>>&, RawResult&, const RawStart* = nullptr);
    struct MipRawResult {
        int32_t termination = -1;
        std::string terminationName = "-";
        bool havePoint = false;
        std::vector<double> primal;
        double solveTimeSeconds = -1.0;
        long integerColumns = 0L;
        std::vector<std::string> accepted, refused;
        std::string version = "-";
    };
    static pf_Status solveMipRaw(const OsiSolverInterface&, const std::vector<char>&,
        const std::vector<std::pair<std::string, std::string>>&, MipRawResult&);
};
'''

pf_main = r'''
int main(int pf_argc, char** pf_argv)
{
    if (pf_argc != 3) return 2;
    const bool pf_start = std::strcmp(pf_argv[1], "start") == 0;
    const bool pf_raw = pf_start || std::strcmp(pf_argv[1], "raw") == 0;
    pf_mipMode = std::strcmp(pf_argv[1], "mip") == 0;
    pf_injectFailure = std::strcmp(pf_argv[2], "throw") == 0;
    OsiSolverInterface pf_model;
    pf_Engine_CuOpt pf_engine;
    int pf_catches = 0;
    bool pf_ok = false;
    try {
        if (pf_mipMode) {
            pf_Engine_CuOpt::MipRawResult pf_result;
            pf_ok = pf_Engine_CuOpt::solveMipRaw(pf_model, std::vector<char>{1}, {{"time_limit", "5"}}, pf_result).ok()
                && pf_result.havePoint && pf_result.primal.size() == 1U && pf_result.primal[0] == 2.0
                && pf_result.integerColumns == 1L;
        } else if (pf_raw) {
            pf_Engine_CuOpt::RawResult pf_result;
            const std::vector<double> pf_primal{2.0}, pf_duals{1.0};
            pf_Engine_CuOpt::RawStart pf_point;
            pf_point.primal = &pf_primal;
            pf_point.duals = &pf_duals;
            pf_ok = pf_Engine_CuOpt::solveLpRaw(pf_model, {}, pf_result, pf_start ? &pf_point : nullptr).ok()
                && pf_result.optimal && pf_result.objective == 2.0 && pf_result.startGiven == pf_start
                && pf_pointsTaken == (pf_start ? 2 : 0);
        } else {
            pf_EngineSolveResult pf_result;
            pf_ok = pf_engine.solveLp(pf_model, false, pf_result).ok()
                && pf_result.status == pf_EngineStatus::Optimal && pf_result.objective == 2.0;
        }
    } catch (const std::bad_alloc&) { ++pf_catches; }
    const int pf_expectedCatches = pf_injectFailure ? 1 : 0;
    const bool pf_good = pf_catches == pf_expectedCatches && pf_liveHandles == 0
        && std::strcmp(pf_events, "STPL") == 0 && (pf_injectFailure || pf_ok);
    std::printf("mode=%s injection=%s catches=%d live_handles=%d events=%s result=%s\n",
        pf_argv[1], pf_argv[2], pf_catches, pf_liveHandles, pf_events, pf_good ? "PASS" : "FAIL");
    return pf_good ? 0 : 1;
}
'''

def pf_main_run():
    pf_parser = argparse.ArgumentParser()
    pf_parser.add_argument("--source", type=Path, required=True)
    pf_parser.add_argument("--compiler", default="c++")
    pf_args = pf_parser.parse_args()
    pf_source = pf_args.source.read_text()
    pf_body = re.sub(r"^#include[^\n]*\n", "", pf_source, flags=re.MULTILINE)
    with tempfile.TemporaryDirectory(prefix="pf_cuopt_ownership_") as pf_directory:
        pf_root = Path(pf_directory)
        pf_cpp = pf_root / "pf_adapter_test.cpp"
        pf_executable = pf_root / "pf_adapter_test"
        pf_cpp.write_text(pf_fixture + "\n" + pf_body + "\n" + pf_main)
        subprocess.run([pf_args.compiler, "-std=c++17", "-O0", "-g", str(pf_cpp), "-o", str(pf_executable)], check=True)
        pf_failed = False
        for pf_mode in ("ordinary", "raw", "start", "mip"):
            for pf_injection in ("throw", "none"):
                pf_result = subprocess.run([str(pf_executable), pf_mode, pf_injection], check=False)
                pf_failed = pf_failed or pf_result.returncode != 0
        return 1 if pf_failed else 0

if __name__ == "__main__":
    raise SystemExit(pf_main_run())
