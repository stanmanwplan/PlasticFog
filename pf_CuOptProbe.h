//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// THE cuOpt PROBE -- "can this machine actually run cuopt, at this moment?"
//
// ONE implementation, consulted by BOTH sides, and that is the whole point of
// the file. The standing property: the E-side
// answer (pf_SolverEngineRegistry::isExecutable) and the codec-side answer
// (pf_ProblemInput::solverEngineIsExecutable) must be EQUAL, and
// pf_EngineHighs_Parity_Tests asserts it so they cannot drift. For highs both
// sides could answer from a constant. For cuopt the answer depends on the
// machine, so "equal" is only achievable if there is literally one function.
// This is that function.
//
// WHY HEADER-ONLY, AND WHY IT IS NOT LAZINESS.
//
// pf_problem_input links Threads and nothing else -- it is the deliberately
// dependency-free codec library, and pf_App (where submit actually refuses)
// links it and NOT the engine layer. So the probe cannot live behind
// pf_SolverEngine.h: that header pulls in Osi, and putting COIN-OR into the
// codec to answer a dlopen question would be a large architectural cost for a
// small feature. It cannot be dependency-INJECTED from the engine layer
// either, because pf_App would then have no one to inject it and would answer
// "unavailable" forever while the lanes reported success.
//
// A header of inline functions is what is left, and it happens to be exactly
// right: the probe's entire dependency set is <dlfcn.h> and <cstdlib>, one
// inline definition is shared program-wide by the linker, and every consumer
// -- codec, engine layer, unit tests -- compiles the same code.
//
// NO BUILD-TIME DEPENDENCY ON cuOpt. Nothing here includes an NVIDIA header or
// links an NVIDIA library. Everything is dlopen/dlsym at run time.

#ifndef PF_CUOPT_PROBE_H
#define PF_CUOPT_PROBE_H

#include "pf_cuopt_c_decls.h"

#include <dlfcn.h>

#include <cstdlib>
#include <string>
#include <vector>

/**
 * THE PROBE OUTCOME STRINGS ARE STABLE AND ARE PART OF THE CONTRACT.
 *
 * They travel into a refusal message that a lane asserts on, so they are
 * spelled once, here, and never composed at a use site:
 *
 *   "lib_missing"            no library is found, or the caller forced it
 *   "symbol_mismatch:<name>" the library loaded but a REQUIRED symbol is absent
 *   "no_gpu"                 the library loaded and every symbol resolved, but
 *                            no CUDA device is visible
 *   "ok"                     all three passed; cuopt may execute
 *
 * `symbol_mismatch` carries the offending name because that is the outcome a
 * wrong guess in pf_cuopt_c_decls.h produces, and a maintainer correcting it needs to
 * know WHICH name to correct. A bare "symbol_mismatch" would turn a two-minute
 * correction into a bisect.
 */
struct pf_CuOptProbeResult
{
    bool        ok = false;
    /** One of the four stable strings above. Never empty. */
    std::string outcome = "lib_missing";
    /** The path or soname that is actually dlopen-ed, empty when none is. */
    std::string libraryPath;
    /** dlerror() text from the failing step, for diagnostics only -- never asserted on. */
    std::string detail;

    /** Set only when outcome == "ok"; both false if the PDLP setters are absent. */
    bool warmStartPrimal = false;
    bool warmStartDual   = false;

    /** Set only when outcome == "ok": the library exposes its integer interface (cuOptIsMIP). False lowers the
     *  integer solve to a named refusal; an LP solve does not need it. */
    bool integerInterface = false;

    /** Reported by cudaGetDeviceCount when it is reachable; 0 otherwise. */
    int deviceCount = 0;
};

namespace pf_CuOptProbe
{

/**
 * The environment override that forces `lib_missing` regardless of what is
 * installed. THE TEST OVERRIDE, and it is deliberately one-directional: it can
 * only ever make cuopt LESS available, never more. A variable that could force
 * `ok` would be a way to make a document executable on a machine that cannot
 * execute it, which is the exact lie this campaign's inventory exists to stop.
 */
inline const char* forceUnavailableEnv() { return "PF_CUOPT_FORCE_UNAVAILABLE"; }

/** An EXACT path to dlopen. No search, no soname fallback -- see probe(). */
inline const char* libraryEnv() { return "PF_CUOPT_LIB"; }

/**
 * The soname candidates tried, in order, when PF_CUOPT_LIB is unset.
 *
 * Ordered most-specific first so a versioned install wins over a bare devel
 * symlink. These are the names the cuOpt distribution is documented to ship;
 * like everything in pf_cuopt_c_decls.h they are hand-derived, and a machine
 * whose install differs is served by PF_CUOPT_LIB rather than by editing this
 * list.
 */
inline std::vector<std::string> sonameCandidates()
{
    std::vector<std::string> candidates;
    candidates.push_back("libcuopt.so");
    candidates.push_back("libcuopt.so.25.10");
    candidates.push_back("libcuopt.so.25");
    return candidates;
}

/**
 * The REQUIRED symbol list: every name whose absence means this library is not
 * a cuOpt this adapter can drive.
 *
 * The PDLP warm-start setters are deliberately NOT here -- they are optional
 * and their absence lowers a capability instead of failing the probe. That
 * split is stated in pf_cuopt_c_decls.h beside the declarations themselves.
 */
inline std::vector<std::string> requiredSymbols()
{
    std::vector<std::string> names;
    names.push_back("cuOptGetVersion");
    names.push_back("cuOptCreateProblem");
    names.push_back("cuOptDestroyProblem");
    names.push_back("cuOptCreateSolverSettings");
    names.push_back("cuOptDestroySolverSettings");
    names.push_back("cuOptSetParameter");
    names.push_back("cuOptSolve");
    names.push_back("cuOptDestroySolution");
    names.push_back("cuOptGetTerminationStatus");
    names.push_back("cuOptGetObjectiveValue");
    names.push_back("cuOptGetPrimalSolution");
    names.push_back("cuOptGetDualSolution");
    names.push_back("cuOptGetReducedCosts");
    return names;
}

/**
 * Run the probe. Pure with respect to everything except the environment and
 * the filesystem, and it MUTATES NOTHING -- it opens a handle, asks its
 * questions, and closes it again.
 *
 * THE STATE MACHINE, in order, and the order matters:
 *
 *   1. PF_CUOPT_FORCE_UNAVAILABLE=1        -> lib_missing        (the override)
 *   2. PF_CUOPT_LIB set                    -> dlopen that EXACT path, no search
 *      otherwise                           -> dlopen each soname candidate
 *      nothing opened                      -> lib_missing
 *   3. dlsym every REQUIRED symbol
 *      any missing                         -> symbol_mismatch:<first missing>
 *   4. cudaGetDeviceCount, handle then global
 *      unreachable, or count <= 0          -> no_gpu
 *   5. otherwise                           -> ok
 *
 * Step 2 does NOT fall back to the soname list when PF_CUOPT_LIB is set and
 * fails to open. An explicit path that does not load is an ERROR THE CALLER
 * WANTS TO SEE, and silently loading a different library than the one asked
 * for is how a test ends up proving something about the wrong file.
 *
 * The version handshake is performed as part of step 3 in the sense that
 * cuOptGetVersion must RESOLVE; it is not CALLED here. Calling into an
 * arbitrary shared object during validation is a larger promise than the probe
 * needs to make, and cudaGetDeviceCount in step 4 is already the one call this
 * accepts -- it is the only way to answer the GPU question at all.
 */
inline pf_CuOptProbeResult probe()
{
    pf_CuOptProbeResult result;

    // ---- 1. the forced-unavailable override ----------------------------
    const char* const forced = std::getenv(forceUnavailableEnv());
    if (forced != NULL && std::string(forced) == "1")
    {
        result.ok = false;
        result.outcome = "lib_missing";
        result.detail = "forced by PF_CUOPT_FORCE_UNAVAILABLE=1";
        return result;
    }

    // ---- 2. open ---------------------------------------------------------
    void* handle = NULL;
    const char* const explicitPath = std::getenv(libraryEnv());

    if (explicitPath != NULL && explicitPath[0] != '\0')
    {
        handle = dlopen(explicitPath, RTLD_NOW | RTLD_LOCAL);
        if (handle == NULL)
        {
            const char* const err = dlerror();
            result.ok = false;
            result.outcome = "lib_missing";
            result.libraryPath = explicitPath;
            result.detail = err != NULL ? err : "dlopen returned NULL";
            return result;
        }
        result.libraryPath = explicitPath;
    }
    else
    {
        const std::vector<std::string> candidates = sonameCandidates();
        for (std::size_t i = 0U; i < candidates.size(); ++i)
        {
            handle = dlopen(candidates[i].c_str(), RTLD_NOW | RTLD_LOCAL);
            if (handle != NULL)
            {
                result.libraryPath = candidates[i];
                break;
            }
        }
        if (handle == NULL)
        {
            const char* const err = dlerror();
            result.ok = false;
            result.outcome = "lib_missing";
            result.detail = err != NULL ? err : "no soname candidate opened";
            return result;
        }
    }

    // ---- 3. every REQUIRED symbol must resolve ---------------------------
    const std::vector<std::string> required = requiredSymbols();
    for (std::size_t i = 0U; i < required.size(); ++i)
    {
        dlerror();   // clear, so the NULL below is unambiguous
        void* const sym = dlsym(handle, required[i].c_str());
        if (sym == NULL)
        {
            const char* const err = dlerror();
            result.ok = false;
            result.outcome = "symbol_mismatch:" + required[i];
            result.detail = err != NULL ? err : "dlsym returned NULL";
            dlclose(handle);
            return result;
        }
    }

    // The two OPTIONAL setters. Absence lowers a capability; it is not a
    // mismatch, because a cuOpt without PDLP warm start is still a cuOpt.
    result.warmStartPrimal = dlsym(handle, "cuOptSetInitialPrimalSolution") != NULL;
    result.warmStartDual   = dlsym(handle, "cuOptSetInitialDualSolution") != NULL;
    // The integer interface, OPTIONAL in the same way: a cuOpt that cannot say whether it holds a problem as
    // mixed-integer still solves LPs.
    result.integerInterface = dlsym(handle, "cuOptIsMIP") != NULL;

    // ---- 4. is there actually a device? ----------------------------------
    //
    // GROUP B of pf_cuopt_c_decls.h: this is the CUDA Runtime API, not cuOpt.
    // Looked up on the already-open handle first, then in the global namespace
    // (RTLD_DEFAULT) for a build that links the CUDA runtime some other way.
    // Never by dlopen-ing a CUDA library of our own.
    pf_cudaGetDeviceCount_fn deviceCount =
        reinterpret_cast<pf_cudaGetDeviceCount_fn>(dlsym(handle, "cudaGetDeviceCount"));
    if (deviceCount == NULL)
    {
        deviceCount =
            reinterpret_cast<pf_cudaGetDeviceCount_fn>(dlsym(RTLD_DEFAULT, "cudaGetDeviceCount"));
    }

    if (deviceCount == NULL)
    {
        result.ok = false;
        result.outcome = "no_gpu";
        result.detail = "cudaGetDeviceCount is not reachable from the cuOpt handle "
                        "or the global namespace";
        dlclose(handle);
        return result;
    }

    int32_t count = 0;
    const int32_t rc = deviceCount(&count);
    if (rc != PF_CUOPT_SUCCESS || count <= 0)
    {
        result.ok = false;
        result.outcome = "no_gpu";
        result.deviceCount = count > 0 ? static_cast<int>(count) : 0;
        result.detail = "cudaGetDeviceCount reported no usable device";
        dlclose(handle);
        return result;
    }

    // ---- 5. ok -----------------------------------------------------------
    result.ok = true;
    result.outcome = "ok";
    result.deviceCount = static_cast<int>(count);
    dlclose(handle);
    return result;
}

/**
 * probe(), memoized on the two environment variables it reads.
 *
 * WHY MEMOIZE AT ALL: a real dlopen of libcuopt initializes CUDA, which is
 * expensive, and the codec calls the probe once per bound service per
 * validation. WHY KEY IT ON THE ENVIRONMENT: the unit tests move
 * PF_CUOPT_LIB and PF_CUOPT_FORCE_UNAVAILABLE between cases within one
 * process, and a cache that ignored them would make the second case answer the
 * first case's question. Keying on the inputs gives both -- one dlopen per
 * distinct configuration, and no stale answer ever.
 */
inline const pf_CuOptProbeResult& probeCached()
{
    static std::string           cachedKey;
    static bool                  haveCached = false;
    static pf_CuOptProbeResult   cached;

    const char* const forced = std::getenv(forceUnavailableEnv());
    const char* const path   = std::getenv(libraryEnv());

    std::string key;
    key += forced != NULL ? forced : "";
    key += "\x1f";
    key += path != NULL ? path : "";

    if (!haveCached || key != cachedKey)
    {
        cached = probe();
        cachedKey = key;
        haveCached = true;
    }
    return cached;
}

/**
 * The one question the codec asks: may a document naming `cuopt` (or the `gpu`
 * kind) run on THIS machine at this moment?
 */
inline bool available() { return probeCached().ok; }

/** The stable outcome string, for a refusal message that must NAME the cause. */
inline std::string outcome() { return probeCached().outcome; }

} // namespace pf_CuOptProbe

#endif // PF_CUOPT_PROBE_H
