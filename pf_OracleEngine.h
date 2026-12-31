//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_OracleEngine.h -- THE GPU IN THE LOOP. The engine that solves a coordinator's fused LP, the
// host-wide GPU lock, and the gather chunk size: keys of pf_Config.h (its retired-names table names the switch each
// once had), each read ONCE per process into a function-local static. With every key at its default the oracle
// solves with the engine pf.oracle.engine's default (auto) chooses.
//
//   pf.oracle.engine=auto|clp|highs   THE ENGINE of the fused LP's solve at a placed
//       node. `clp`: DIP's OsiClpSolverInterface, initialSolve() cold and resolve() warm. `highs`:
//       HiGHS (linked into the RMP service through the engine seam), its own defaults, exact duals. `cuopt_pdlp`,
//       `cuopt_barrier`: NVIDIA cuOpt through PlasticFog's loader (pf_Engine_CuOpt::solveLpRaw: the same dlopen/dlsym
//       binding the engine uses, the parameters handed over by name through cuOptSetParameter), the method pinned, presolve
//       OFF (the default presolve returns a primal that fails the point check), the time limit the
//       default's form gives for the LP's rows (below) or pf.oracle.engine_s; the duals in cuOpt's NATIVE orientation, which is CLP's (a binding <= row's multiplier
//       non-positive), checked on the first solve of every process (engine_sign_check, below). `auto`: the planner's first
//       rule -- cuopt_barrier when the fused LP has at least pf.oracle.engine_gpu_min_rows rows, else clp; recorded per node
//       (engine_chosen). A refused value stops the RMP service by name (App_Rmp_Service.cpp).
//       An engine other than clp loads its primal and duals into the seed's own vectors, never into DIP's OSI: every reader
//       downstream (the slices, the dual step, the dump) reads what the engine returned. A solve that does not end OPTIMAL
//       seeds nothing and arms nothing, and the campaign runs as it does without an oracle; the status is recorded.
//       THE SIGN CHECK (engine_sign_check): the engine's reduced costs against c - A'y and c + A'y (which one it returned
//       says its convention), the primal's worst row and bound violation, and -- on the first engine solve of the process
//       whose fused LP has at most the cross-check's 20000-row ceiling rows (default 20000; CLP's own cost at 265,000 rows is
//       the reason for the ceiling) -- CLP's duals on a clone of the same LP: sign agreement on the rows both call active,
//       the largest difference, the objectives.
//   pf.oracle.engine_s=<seconds>        the engine's time limit per fused solve (highs, cuopt). UNSET, THE EXACT
//                                            ENGINE'S (highs) DEFAULT SCALES WITH THE FUSED LP'S ROWS (pf_Config.h,
//                                            pf_EngineSecondsDefaultFor(): max(300, 2 x 236 x (rows / 266,964)^2.768) s;
//                                            300 s up to 226,000 rows, 472 s at 266,964, 3,210 s at 533,638): a constant
//                                            300 s would end HiGHS's solve of a 533,638-row LP that takes 1,388 s. THE GPU
//                                            ENGINES' (cuopt_*) DEFAULT STAYS 300 s, the limit every measured GPU solve
//                                            ran under (PDLP at 1e-9: 15 s at 266,964 rows, 33 s at 533,638). The rows'
//                                            form is derived from HiGHS's walls and is not theirs: a GPU solve that
//                                            does not converge spends its WHOLE limit before the fallback acts, so a
//                                            longer limit only makes that cost more. It happens: of thirteen strict
//                                            PDLP solves of the 266,964-row LP, one ran its limit out
//                                            (472 s; primal violations up to 1e-4 left on 230,859 rows, its dual
//                                            objective the optimum) where the other twelve took 14.5 to 16.3 s -- two
//                                            of them under the same 472 s, one in the SAME PROCESS minutes after the
//                                            one that failed. So not the limit's value, and not that build. It is the
//                                            first solve of its process, as six others that converged are. Not
//                                            explained. A solve its limit ended is recorded
//                                            engine_timeout=1 and goes to the fallback. pf.oracle.engine_s sets the
//                                            limit of every engine; unset, the exact engine's limit takes the
//                                            rows' form above and the GPU engines' 300 s.
//   pf.oracle.engine_gpu_min_rows=<n>       (default 50000) auto's threshold.
//   pf.oracle.engine_tol=<t>            (default: the engine's own) cuOpt's absolute and relative primal, dual and gap
//                                            tolerances, all set to t (PDLP at 1e-8, for one).
//   the cross-check's 20000-row ceiling     (default 20000) the CLP cross-check's ceiling.
//   THE INEXACT-DUAL PATH, MADE EXPLICIT. With an inexact engine (cuopt_*) the seeded slices go through the slice
//       validation (a slice beyond the slice tolerance is rejected, recorded with its worst violation) and the mid
//       confirmation as usual; the dual step prices every child exactly at the engine's duals and files L(u), valid at any
//       u (weak duality), and a DECLINED slice does not disarm it (under an exact engine a decline disarms the step,
//       as usual; under an inexact one a decline is the expected consequence of an inexact primal, not a model fault, and
//       the bound rests on the children's exact prices alone); the master over the seeds that were confirmed is solved, and
//       the stop applies at DIP's tolerance through the override stop guard. Records: the seed line carries engine=, engine_status=,
//       engine_ms=, engine_primal_viol_max=, engine_sign= and dual_kept_despite_declines=; the round at u* carries L(u)
//       (event=dual_step) and the guard's gap (event=override_round); the rounds that follow are the campaign's.
//       NOT BUILT: a polish of an inexact slice onto the child's model. No such step exists in the
//       tree (the primal re-solve rule is the fused LP's own warm re-solve); an inexact slice is rejected or declined.
//   pf.oracle.gpu_lock=<path>   (A3) ONE GPU, MANY COORDINATORS. A flock on the named file is held across every cuOpt solve of
//       this host, so two services that both chose cuOpt never solve at once; the wait is recorded (gpu_lock_wait_ms).
//   (A4, the model text's chunk on the price channel, is no longer a switch of this file: it is the key
//   pf.hosting.gather_chunk_bytes, pf_Config.h, default 2097152.)
//---------------------------------------------------------------------------

#ifndef PF_ORACLE_ENGINE_H
#define PF_ORACLE_ENGINE_H

#include "pf_Oracle.h"   // the keys and the rules this header's readers stand on
#include "pf_Config.h"   // the configuration keys, and the form of the exact engine's default time limit
#include "pf_RootStart.h"   // the root's hold: its HiGHS object and the point of its last answer

#include <cstdlib>
#include <limits>
#include <string>
#include <vector>

class OsiSolverInterface;

enum class pf_OracleEngine { Clp, Highs, CuOptPdlp, CuOptBarrier, Auto, Unknown };

/** The key pf.oracle.engine (pf_Oracle.h): auto (the default), clp or highs. A GPU engine is not a value of it: pf.oracle.engine_gpu names one for auto. */
inline pf_OracleEngine pf_OracleEngineValue()
{
    const std::string& v = pf_OracleEngineName();
    return v == "clp" ? pf_OracleEngine::Clp : (v == "highs" ? pf_OracleEngine::Highs : pf_OracleEngine::Auto);
}

inline const char* pf_EngineNameOf(pf_OracleEngine e)
{
    switch (e)
    {
    case pf_OracleEngine::Highs:        return "highs";
    case pf_OracleEngine::CuOptPdlp:    return "cuopt_pdlp";
    case pf_OracleEngine::CuOptBarrier: return "cuopt_barrier";
    case pf_OracleEngine::Auto:         return "auto";
    case pf_OracleEngine::Unknown:      return "unknown";
    default:                               return "clp";
    }
}

inline std::string pf_OracleEngineRaw() { return pf_OracleEngineName(); }

/** Any engine but clp is named (records are written; the service prints its gate line). */
inline bool pf_OracleEngineEnabled() { return pf_OracleEngineValue() != pf_OracleEngine::Clp; }

namespace pf_OracleEngineDetail
{
    inline double numberEnv(const char* name, double dflt)
    {
        const char* const raw = std::getenv(name);
        if (raw == nullptr || raw[0] == '\0') return dflt;
        char* end = nullptr;
        const double v = std::strtod(raw, &end);
        return (end == raw) ? dflt : v;
    }
}


/**
 * THE EXACT ENGINE'S (HiGHS's) time limit for one fused solve of \p rows
 * rows, seconds: the named one, else THE DEFAULT'S FORM, which scales with
 * the rows (pf_Config.h, pf_EngineSecondsDefaultFor(): 300 s is too short
 * for a 533,638-row LP, by 1,088 s).
 */
inline double pf_OracleEngineSecondsFor(long rows)
{
    const double named = pf_OracleEngineSecondsNamed();
    return named > 0.0 ? named : pf_EngineSecondsDefaultFor(rows);
}

/** The GPU engines' default time limit, seconds: the limit every measured GPU solve ran under. */
inline constexpr double PF_ORACLE_GPU_ENGINE_SECONDS = 300.0;

/**
 * A GPU ENGINE'S (cuOpt PDLP's or barrier's) time limit for one fused solve,
 * seconds: the named one, else 300 at every size. NOT the rows' form: that
 * form is the exact engine's, and a GPU solve that does not converge costs
 * its whole limit before the fallback acts (the note at
 * pf.oracle.engine_s above).
 */
inline double pf_OracleGpuEngineSeconds()
{
    const double named = pf_OracleEngineSecondsNamed();
    return named > 0.0 ? named : PF_ORACLE_GPU_ENGINE_SECONDS;
}

/** The key pf.oracle.engine_gpu_min_rows (pf_Oracle.h), default 250000: under auto, at least this many rows takes the GPU engine. */
inline long pf_OracleEngineMinRows() { return pf_OracleEngineGpuMinRows(); }


/** the cross-check's 20000-row ceiling (default 20000): the CLP cross-check runs on the first engine solve with at most this many rows. */
inline long pf_OracleEngineCheckRows()
{
    return 20000L;
}

/** The key pf.oracle.gpu_lock (pf_Oracle.h): the host's GPU lock. */
inline std::string pf_GpuLockPath() { return pf_OracleGpuLockPath(); }

/** The engine of one fused solve: which one, auto's reason, and the rows that decided it. */
struct pf_EngineChoice
{
    pf_OracleEngine engine = pf_OracleEngine::Clp;
    std::string chosenBy = "fixed";   // `fixed` | `auto_rows_at_or_above` | `auto_rows_below`
    long rows = 0L;
    long threshold = 0L;
    std::string logFile;              // where a cuOpt solve writes the library's own log (empty: none)
    const char* name() const { return pf_EngineNameOf(engine); }
    bool clp() const { return engine == pf_OracleEngine::Clp; }
    bool cuopt() const { return engine == pf_OracleEngine::CuOptPdlp || engine == pf_OracleEngine::CuOptBarrier; }
    /** An engine whose duals the one-round proof may not trust to 1e-9 (cuOpt's GPU methods): A2's rules apply. */
    bool inexact() const { return cuopt(); }
};

/** The GPU engine auto takes: the key pf.oracle.engine_gpu (pf_Oracle.h); cuopt_barrier where it names none (not reached:
 *  auto takes no GPU engine then). */
inline pf_OracleEngine pf_OracleEngineAutoPick()
{
    return (pf_OracleEngineGpuName() == "cuopt_pdlp") ? pf_OracleEngine::CuOptPdlp : pf_OracleEngine::CuOptBarrier;
}

/** The planner's first rule (pf_Oracle.h, pf_OracleEngineChoose()), as this header's choice. */
inline pf_EngineChoice pf_EngineChoiceFor(long rows, bool isRoot)
{
    const pf_OracleEnginePick pick = pf_OracleEngineChoose(rows, isRoot);
    pf_EngineChoice c;
    c.rows = rows;
    c.threshold = pick.threshold;
    c.chosenBy = pick.chosenBy;
    const std::string engine(pick.engine);
    c.engine = engine == "highs" ? pf_OracleEngine::Highs
        : (engine == "cuopt_pdlp" ? pf_OracleEngine::CuOptPdlp
        : (engine == "cuopt_barrier" ? pf_OracleEngine::CuOptBarrier : pf_OracleEngine::Clp));
    return c;
}

/** What one engine solve of a fused LP produced and what is checked about it (A1's records). */
struct pf_EngineSolve
{
    std::string engine = "clp";
    std::string chosenBy = "fixed";    // the choice's reason (pf_EngineChoice)
    long rowsAtChoice = 0L;
    long threshold = 0L;
    std::string method = "-";          // cuOpt: pdlp | barrier (the value handed to `method`); highs: dual_simplex
    int presolve = -1;                 // cuOpt: 0 when the parameter took effect; -1 = not applicable / not set
    std::string status = "-";          // the engine's own status word, or refused / exception (pf_EngineSolveFused)
    bool optimal = false;
    bool haveValues = false;           // x and y were returned
    double objective = std::numeric_limits<double>::quiet_NaN();
    double dualObjective = std::numeric_limits<double>::quiet_NaN();   // cuOpt's own, when the getter exists
    std::vector<double> x, y, rc;
    long iterations = -1L;
    double solveMs = 0.0;              // the call, wall
    double limitS = 0.0;               // the time limit this solve is given, seconds
    bool timedOut = false;             // the limit ended the solve (engine_timeout=1)
    double engineSolveS = std::numeric_limits<double>::quiet_NaN();   // cuOpt's own solve time, when the getter exists
    double lockWaitMs = 0.0;           // A3
    bool lockHeld = false;
    double primalViolMax = std::numeric_limits<double>::quiet_NaN();   // the worst row-activity enclosure endpoint's residual
    long primalViolRows = -1L;         // rows whose enclosure is not wholly within 1e-9 x max(1, |side|)
    double boundViolMax = std::numeric_limits<double>::quiet_NaN();
    long boundViolRows = -1L;          // bounds violated beyond 1e-9 x max(1, |bound|)
    double appTol = 0.0;               // pf.oracle.point_contract's tolerance (0 = unset)
    long primalViolRowsApp = -1L;      // rows whose enclosure is not wholly within appTol x max(1, |side|)
    long boundViolRowsApp = -1L;       // bounds violated beyond appTol x max(1, |bound|)
    int signFromRc = 0;                // +1: the engine's rc = c - A'y (CLP's convention); -1: c + A'y; 0: no rc returned
    double rcPlusDiff = std::numeric_limits<double>::quiet_NaN();
    double rcMinusDiff = std::numeric_limits<double>::quiet_NaN();
    bool clpChecked = false;           // the CLP cross-check ran
    double clpMs = 0.0;
    double clpObjective = std::numeric_limits<double>::quiet_NaN();
    double clpYMaxDiff = std::numeric_limits<double>::quiet_NaN();
    double clpSignAgree = std::numeric_limits<double>::quiet_NaN();    // share of rows both call active (|y| > 1e-6) with the same sign
    long clpRowsBoth = -1L;
    std::string paramsApplied = "-";
    std::string paramsRefused = "-";
    std::string version = "-";
    std::string why;                   // a refusal's reason (the solve did not happen), or the exception's text
    std::string logFile;               // the library's own log of this solve (cuOpt), or empty
    // pf_RootStart.h: what the solve started from (the root, under pf.oracle.root_warm)
    std::string start = "cold";        // warm: HiGHS's kept object, from its basis; cuOpt given the last answer's point
    // highs: kept | new | kept_ended_<status> (solved again cold); cuopt: given | exact (the key) | barrier | no_point |
    // setters_missing | size_mismatch | refused_primal | refused_dual (start=primal: the primal alone is handed over) |
    // warm_refused | warm_failed (the warm solve's point refused by the check, or not optimal: solved again cold)
    std::string startWhy = "-";
    std::string corrupted;             // the test hook PF_TEST_FAULT_WARM: the coordinate it moved (empty: none)
    double warmMs = 0.0;               // a warm solve set aside for a cold one: its wall (the cold one's is solveMs)
    std::string warmNote;              // what the warm solve set aside ended with, for the record (empty: none)
};

/**
 * THE CHECK'S VERDICT on an inexact engine's optimal point, from checkAnswer()'s counts on the full witness: under the
 * application contract (pf.oracle.point_contract), refused where any row or bound lies beyond its tolerance; with none,
 * where any lies beyond 1e-9 (pf_OraclePointBeyondStrict()). A warm point and a cold one are judged alike.
 */
inline bool pf_EnginePointRefused(const pf_EngineSolve& e)
{
    return (pf_OraclePointContract() > 0.0)
        ? !(e.primalViolRowsApp == 0L && e.boundViolRowsApp == 0L)
        : pf_OraclePointBeyondStrict(e.primalViolRows, e.boundViolRows, e.boundViolMax);
}

/**
 * Solve the fused LP held in `si` (DIP's OsiClpSolverInterface, loaded and costed by the seed; never touched here) with
 * the named engine; false when the engine refused (out.why), true otherwise with out.status the engine's word.
 * `hold` (pf_RootStart.h; the root's, or null): HiGHS solves on the object it holds where that object holds this LP's
 * structure (its costs, bounds and sides set from `si` first), and keeps the object it makes otherwise; a cuOpt PDLP
 * solve is given the point of the root's last answer where the hold says so and that point is of this LP's structure.
 * A warm solve whose answer the check refuses (pf_EnginePointRefused()), or that does not end optimal, is solved again
 * cold by the same engine, and `out` is that cold solve's: the way back (pf_ExactFallback.h) then judges it as any.
 * An exception out of the engine's call is the engine's failure: false, out.status `exception`, its text in out.why.
 */
bool pf_EngineSolveFused(OsiSolverInterface* si, const pf_EngineChoice& choice, pf_EngineSolve& out,
                         pf_RootHold* hold = nullptr);

/** The root's fused MIP handed to cuOpt (pf.oracle.engine_gpu_mip): what is handed over and what comes back. */
struct pf_EngineMipSolve
{
    std::string engine = "cuopt";      // cuopt | cuopt_heuristics
    std::string status = "not_run";    // the library's termination by name (recorded, never read as a proof), `refused` or `exception`
    std::string why;                   // the adapter's message where no solve is made or the solve fails; an exception's text
    bool attempted = false;
    bool havePoint = false;
    std::vector<double> x;             // the engine's point as read back
    long integerColumns = 0L;          // the columns handed over as integer
    double limitS = 0.0;               // the time limit handed over: the fused MIP's cap
    double gap = 0.0;                  // the relative gap handed over
    double solveMs = 0.0;              // the library's call: the problem built, the solve, the point read back
    double engineSolveS = -1.0;        // the library's own solve time, where it gives one
    double lockWaitMs = 0.0;
    bool lockHeld = false;
    std::string paramsApplied = "-";
    std::string paramsRefused = "-";
    std::string version = "-";
    std::string logFile;
};

/**
 * THE ROOT'S FUSED MIP ON THE GPU: the model of `lp` with integer[j] != 0 columns integer, handed to cuOpt's
 * mixed-integer solve (pf_Engine_CuOpt::solveMipRaw) with the time limit `capSeconds` and the relative gap `gap` by name,
 * its primal heuristics alone where `heuristicsOnly`, the library's log to `logFile`, under the host's GPU lock. Only
 * the primal point is read back. False where no solve is made or it fails (out.why), true otherwise. An exception out
 * of the library's call is such a failure: out.status `exception`, its text in out.why.
 */
bool pf_EngineSolveFusedMip(const OsiSolverInterface& lp, const std::vector<char>& integer, double capSeconds, double gap,
                            bool heuristicsOnly, const std::string& logFile, pf_EngineMipSolve& out);

/** The engine a name of pf_EngineNameOf() names (Unknown for any other). */
inline pf_OracleEngine pf_EngineOfName(const std::string& name)
{
    if (name == "clp") return pf_OracleEngine::Clp;
    if (name == "highs") return pf_OracleEngine::Highs;
    if (name == "cuopt_pdlp") return pf_OracleEngine::CuOptPdlp;
    if (name == "cuopt_barrier") return pf_OracleEngine::CuOptBarrier;
    return pf_OracleEngine::Unknown;
}

/**
 * pf_RootStart.h, AN UNCHANGED REVISION: the root's kept answer (`hold`: its primal and duals, its objective and status
 * word) carried forward as `out`, an answer of `choice`'s engine for the LP held in `si`, with no engine run: no
 * iteration, no time. The check an answer of that engine goes through on its way out of pf_EngineSolveFused() is run on
 * it, at this revision (checkAnswer(): every engine but CLP, whose own status stands for its solve). True when the hold
 * has an answer of `si`'s size.
 */
bool pf_EngineCarryKept(const OsiSolverInterface* si, const pf_EngineChoice& choice, const pf_RootHold& hold, pf_EngineSolve& out);

/** The gate line's text. */
inline std::string pf_EngineSettingsText()
{
    std::string t = "oracle_engine=" + std::string(pf_EngineNameOf(pf_OracleEngineValue()));
    t += " engine_s=" + (pf_OracleEngineSecondsNamed() > 0.0 ? std::to_string(pf_OracleEngineSecondsNamed()) : std::string("by_rows"));
    t += " engine_gpu_s=" + std::to_string(static_cast<long>(pf_OracleGpuEngineSeconds()));
    t += " engine_min_rows=" + std::to_string(pf_OracleEngineMinRows());
    t += " engine_tol=" + std::to_string(pf_OracleEngineTol());
    t += " engine_check_rows=" + std::to_string(pf_OracleEngineCheckRows());
    t += " gpu_lock=" + (pf_GpuLockPath().empty() ? std::string("-") : pf_GpuLockPath());
    t += " " + pf_Config::instance().recordOf("pf.hosting.gather_chunk_bytes");
    if (pf_OracleEngineAutoPick() != pf_OracleEngine::CuOptBarrier) t += std::string(" engine_auto_pick=") + pf_EngineNameOf(pf_OracleEngineAutoPick());
    return t;
}

inline bool pf_EngineSettingsWritten()
{
    return pf_OracleEngineEnabled() || !pf_GpuLockPath().empty();
}

#endif  // PF_ORACLE_ENGINE_H
