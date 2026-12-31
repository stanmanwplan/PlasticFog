//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_EngineContract.h -- THE TRACE OF A POINT, AND THE APPLICATION CONTRACT. Each behaviour behind its own
// switch, default off; with every switch unset no code path below is entered and no record below is written.
//
//   PF_TEST_ENGINE_TRACE=1   (RECORDS ONLY) under a cuOpt engine (pf.oracle.engine_gpu=cuopt_pdlp|cuopt_barrier, or
//       auto where it chose cuOpt), at the FIRST engine solve of each process, a DRY RUN of the stages the engine's primal
//       WOULD go through if it were seeded -- nothing is seeded (the exact rule's withholding stays), nothing is changed:
//         stage1  the raw engine x on the fused LP: the worst row residual, the rows beyond 1e-9 and beyond 1e-6 x max(1,|side|);
//         stage2  each block's slice against the block's own rows (its rows in the fused LP) and bounds;
//         stage3  the slice as it would leave the process: every path a column or plan travels on, its type and digits, and
//                 the round trip MEASURED on the slice's own values (long double; %.17g text; and, for scale, what a
//                 six-digit %g WOULD lose -- no such format is on any path);
//         stage4  the column as DIP would store it: the entries the reply path drops at 1e-8 (pfIsZero) when the seed does
//                 not keep them, the entries below DecompEpsilon = 1e-6 (the dense DecompVar constructor's rule; the
//                 constructor buildVarForBlock() uses keeps every entry), AND THE MASTER COLUMN A''s that DIP builds from
//                 it: the coefficients it drops at TolZero (DecompAlgo.cpp createMasterProblem()/addVarsToPool():
//                 UtilPackedVectorFromDense(.., m_param.TolZero), TolZero = DecompEpsilon = 1e-6), their count and sum;
//         stage5  the recomposed master point, four ways, each with the residual of every master (core) row at 1e-9 and at
//                 1e-6 x max(1,|side|), the rows beyond 1e-9 named, and whether each holds a master-only (aggregate) column:
//                   engine_mo               the master-only columns at the engine's own values (no master in between);
//                   dip_master_truncated    the master-only columns as DIP's master would set them: a small LP over one
//                                           column per block, built exactly as DIP builds it (coefficients at or below
//                                           TolZero dropped), solved by CLP; the blocks' coordinates are the columns' own
//                                           entries (checkExactIncumbent()'s one-column point);
//                   master_exact_columns    the same LP with no coefficient dropped (what TolZero -> 0 gives);
//                   aggregates_from_slices  every free master-only column that one equality row pins, recomputed from the
//                                           slices' entries in that row; the others at the engine's values;
//         verdict the cause read from those numbers: a = the solver's (engine_mo is already beyond 1e-9), b = sparsification
//                 (dip_master_truncated beyond 1e-9 where master_exact_columns is not), c = the digits of a representation
//                 step (stage3 measured a loss), d = the aggregates' (the exact-column master is beyond 1e-9 where
//                 aggregates_from_slices is not), none = the recomposed point passes 1e-9.
//       One record block per stage: PF_TEST_ENGINE_TRACE event=stage<n> ...
//   the TolZero rule   (ONE LINE: App_Rmp_Service.cpp) DIP's own parameter TolZero is filed at 1e-12
//       for every master of the process (UtilParameters, section DECOMP -- a parameter, not a patch: DecompParam.h reads
//       it), so a master column keeps every coefficient above 1e-12 where it kept those above 1e-6. TolZero's other readers
//       in DIP: the lambda threshold of recomposeSolution() (a weight in (1e-12, 1e-6] counts) and the nonzero test of
//       a MILP solution's entries; PlasticFog's APPisUserFeasible() ignores the tolerance it is handed.
//   pf.oracle.point_contract=<tol>   see below, pf_EnginePointAccept().
//   pf.oracle.engine_pcr=on          see below, pf_OracleEnginePerConstraint().
//---------------------------------------------------------------------------

#ifndef PF_ENGINE_CONTRACT_H
#define PF_ENGINE_CONTRACT_H

#include "pf_Oracle.h"   // the keys and the rules this header's readers stand on
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

class OsiSolverInterface;
class CoinPackedMatrix;

/** THE TEST HOOK PF_TEST_ENGINE_TRACE=1 (pf_Oracle.h): the dry-run trace of an inexact engine's point. Records only. */
inline bool pf_EngineTrace() { return pf_TestEngineTrace(); }

/** DIP's TolZero is filed at 1e-12 where a GPU engine is named, by rule (pf_Oracle.h). */
inline bool pf_EngineSeedFix() { return pf_OracleTolZeroFiled(); }

/** The value the TolZero rule files as DIP's TolZero. */
inline const char* pf_EngineSeedFixTolZeroText() { return "1e-12"; }

/**
 * THE APPLICATION CONTRACT: the key pf.oracle.point_contract (pf_Oracle.h), 0 = strict (an inexact engine's point is never
 * seeded). At a tolerance in (0, 1e-2] an inexact engine's point is admitted as the seed and candidate incumbent when EVERY
 * original row and variable bound of the fused LP is within tol x max(1, |side|) at it -- PlasticFog's own check on the full
 * witness, never the engine's status word; the candidate the master recomposes from the seeds is checked on the master's
 * rows at the same scale; every record and the published proof word carry the contract, never the strict word.
 */
inline double pf_EnginePointAccept() { return pf_OraclePointContract(); }

/**
 * THE CLOSE UNDER THE CONTRACT, by rule (pf_Oracle.h): in a campaign whose seed is admitted under the contract, the absolute
 * clause of the close test reads the larger of the strict test's own tolerance and the contract's scale, tol x max(1, |master|).
 */
inline bool pf_EnginePointCloseApp() { return pf_OraclePointCloseApp(); }


inline std::string pf_EnginePointAcceptRaw() { return pf_OraclePointContractText(); }   // the contract's tolerance as the key spelled it

/** Part A: the application contract's state for the campaign in hand at this process (every seed decides it afresh). */
struct pf_AppContract
{
    bool active = false;            // the engine's point is admitted as the seed in the campaign in hand
    double tol = 0.0;
    std::string engine;
    double worstResidual = 0.0;     // the fused LP's worst row residual at the point (the row's own units)
    double worstBound = 0.0;        // its worst variable-bound violation
    long rowsBeyondStrict = 0L;     // rows beyond 1e-9 x max(1, |side|)
    long rowsBeyondTol = 0L;        // rows beyond tol x max(1, |side|): 0 at an admitted point
    long boundsBeyondStrict = 0L;   // bounds beyond 1e-9 x max(1, |bound|)
    long boundsBeyondTol = 0L;      // bounds beyond tol x max(1, |bound|): 0 at an admitted point
    unsigned long admitted = 0UL;   // points admitted at this process so far
    unsigned long refused = 0UL;    // points refused under the switch at this process so far
    // A CHILD's side: while this process checks a candidate's part for a parent whose campaign runs under the contract, the
    // scale that request carried (0 = no such check in hand). Found by the root-only row a38r_wr_k4_autopdlp_app: a child on
    // CLP has no admitted point of its own, read the request's scale only to MATCH the part to its ledger, and checked the
    // completed point at its own 1e-9 -- so sixteen exact children declined a root's application-scale candidate.
    double requestScale = 0.0;
    unsigned long requestScaleUsed = 0UL;
};

inline pf_AppContract& pf_AppContractState()
{
    static pf_AppContract state;
    return state;
}

/**
 * Part A, corrected after the strict lane. A seed's slice on its way to a mid child for confirmation, and a candidate's part,
 * drop every entry at or below 1e-8 (pfIsZero()). Under a contract TIGHTER than that drop (pf.oracle.point_contract below
 * 1e-8) and in a campaign whose seed is admitted under it, they keep every non-zero entry: the child's ledger then holds the
 * point the parent admitted, not that point less its small entries (w2s_wc_k64_autopdlp_strict: admitted with no row beyond
 * 1e-9, the candidate declined by a feeder with 3.46e-9 on its own balance row). Unset, or at 1e-8 and above: false.
 */
inline bool pf_ContractKeepsTiny()
{
    return pf_AppContractState().active && pf_EnginePointAccept() > 0.0 && pf_EnginePointAccept() < 1.0e-8;
}

/** `point_contract=app:<tol> ...`: the contract and what the full witness showed, for the seed line and the envelope. */
inline std::string pf_AppContractText()
{
    const pf_AppContract& c = pf_AppContractState();
    char worst[64], bound[64];
    std::snprintf(worst, sizeof(worst), "%.17g", c.worstResidual);
    std::snprintf(bound, sizeof(bound), "%.17g", c.worstBound);
    return "point_contract=app:" + pf_EnginePointAcceptRaw() + " point_admitted=" + (c.active ? "1" : "0")
        + " point_worst_resid=" + worst + " point_rows_beyond_1e-9=" + std::to_string(c.rowsBeyondStrict)
        + " point_rows_beyond_tol=" + std::to_string(c.rowsBeyondTol) + " point_worst_bound_viol=" + bound
        + " point_bounds_beyond_1e-9=" + std::to_string(c.boundsBeyondStrict) + " point_bounds_beyond_tol=" + std::to_string(c.boundsBeyondTol);
}

/** The proof word of a campaign closed under the contract: never the strict word. */
inline std::string pf_AppContractProofWord() { return "proof=at-oracle;contract=app" + pf_EnginePointAcceptRaw(); }

/** The word of a linear root's round zero closed on its incumbent's own value and the valid bound: `way` names the
 *  incumbent -- DIP's own, the exact point, or the engine's admitted point. */
inline std::string pf_SeedsCloseWord(const std::string& way) { return "seeds_close=" + way; }

inline bool pf_EngineContractSettingsWritten()
{
    return pf_EngineTrace() || pf_EngineSeedFix() || pf_EnginePointAccept() > 0.0 || pf_EnginePointCloseApp();
}

inline std::string pf_EngineContractSettingsText()
{
    std::string t = "engine_trace=" + std::string(pf_EngineTrace() ? "1" : "0");
    t += " engine_seed_fix=" + std::string(pf_EngineSeedFix() ? "1" : "0");
    t += " dip_tolzero_filed=" + std::string(pf_EngineSeedFix() ? pf_EngineSeedFixTolZeroText() : "-");
    t += " engine_point_accept=" + pf_EnginePointAcceptRaw();
    if (pf_EnginePointCloseApp()) t += " engine_point_close=app";
    return t;
}

/** One block of the fused LP, as the trace reads it. */
struct pf_TraceBlock
{
    int id = 0;
    bool gathered = false;      // its rows are the child's own gathered model (else the document's local copy)
    bool mid = false;           // the child is a master
    int rowFirst = 0;           // its rows in the fused LP: [rowFirst, rowLast)
    int rowLast = 0;
    std::vector<int> own;       // its columns in this node's own column space
    std::vector<int> extra;     // its private (gathered) columns in the fused LP's extended space
};

/** What the trace reads: the fused LP, the engine's point, this node's master (core) rows and its blocks. */
struct pf_TraceInput
{
    unsigned long long service = 0ULL;
    std::string campaign;
    std::string engine;
    std::string role;                       // root | mid
    OsiSolverInterface* si = nullptr;       // the fused LP (core rows first)
    const double* x = nullptr;              // the engine's primal over the fused columns
    const CoinPackedMatrix* coreM = nullptr;
    int nCoreRows = 0;
    int nCols = 0;                          // this node's own columns
    const double* rowLB = nullptr;
    const double* rowUB = nullptr;
    const double* colLB = nullptr;
    const double* colUB = nullptr;
    const double* objective = nullptr;
    std::vector<std::string> rowNames;
    std::vector<std::string> colNames;
    std::vector<pf_TraceBlock> blocks;
    double tolZero = 1.0e-6;                // DIP's TolZero in force for this process
    bool keepTiny = true;                   // the seed would keep entries at or below 1e-8 (under an engine other than clp)
    double pfZero = 1.0e-8;                 // PF_ZERO_TOLERANCE
};

/** Part T: writes the five stages' records and the verdict to stdout. Changes nothing. */
void pf_EngineTraceRun(const pf_TraceInput& in);

#endif  // PF_ENGINE_CONTRACT_H
