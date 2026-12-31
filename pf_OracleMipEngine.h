//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_OracleMipEngine.h -- THE ROOT'S FUSED MIP ON THE GPU (pf.oracle.engine_gpu_mip, pf_Oracle.h). Where the key names
// cuOpt, the root's fused MIP -- the matrix, bounds and costs of its fused LP with every integer column marked, the
// model pf_OracleMipSolve() hands CBC -- is handed to cuOpt's mixed-integer solve instead (pf_EngineSolveFusedMip(),
// pf_OracleEngine.h: the variable types, the fused MIP's cap as the time limit, its gap, under the host's GPU lock).
// What comes back is judged as every engine's answer is:
//
//   THE POINT ALONE. The primal point is read back and nothing else is: the library's termination is recorded beside
//       it and read as nothing, and neither its bound nor its objective is read at all.
//   THE CHECK (pf_MipPointCheck.h). Every row within the row tolerance x max(1, |side|), every column within its bounds
//       on the same scale, every integer column within the integrality tolerance of an integer -- the tolerances the
//       root hands over (pf.contract.row_tol; pf_ContractIntTol(), 1e-6). A point that passes is admitted; one that
//       does not is refused, the first failed rule named.
//   THE POLISH (pf_OracleMipPolish()). An admitted point's integer columns are rounded and pinned and the rest solved
//       again over them, as CBC's point is; a polish that leaves no point refuses the point.
//   WHAT THE ROOT READS. An admitted point is the fused MIP's result with status `engine_point`: its point the polished
//       one, its objective the product's c'x at the engine's point, NOT PROVEN and with NO BOUND. So the root issues no
//       round-zero certificate on it and files no bound from it: the campaign prices on, the dual step armed, and its
//       word is the pricing's (proven where the live Lagrangian bound closes, the gap otherwise).
//   THE WAY BACK. A refused point, an engine that fails (the library absent, its probe refused, the limit refused, an
//       error) or that returns no point: CBC solves the same model under the same cap and gap (pf_OracleMipSolve()), and
//       from there on everything reads CBC's result, as it does where the key is `none`. The record says which.
//
// THE TEST HOOK PF_TEST_FAULT_MIP_POINT=fractional@<S> | row@<S> (pf_TestFault.h) alters the engine's point in the root
// <S> before the check judges it: `fractional` moves the first integer column that can move by a half within its bounds
// by a half; `row` moves the first column whose move by one within its bounds puts a row beyond its tolerance by one.
// Either way the check refuses the point and CBC answers. Record: PF_TEST_FAULT event=mip_point_<kind>.
//---------------------------------------------------------------------------

#ifndef PF_ORACLE_MIP_ENGINE_H
#define PF_ORACLE_MIP_ENGINE_H

#include "pf_MipPointCheck.h"
#include "pf_OracleEngine.h"
#include "pf_OracleMip.h"

#include <string>
#include <vector>

class OsiSolverInterface;

/** What the root hands its integer engine beside the model. */
struct pf_OracleMipEngineAsk
{
    double capSeconds = 0.0;             // the fused MIP's cap: the engine's time limit, and CBC's where it answers
    double gap = 0.0;                    // the fused MIP's relative gap: handed over by name, and CBC's
    bool heuristicsOnly = false;         // cuopt_heuristics: the engine's primal heuristics alone
    std::string logFile;                 // the library's own log of the solve
    double rowTol = 0.0;                 // the check's row tolerance (pf_ContractRowTol())
    double intTol = 0.0;                 // the check's integrality tolerance (pf_ContractIntTol())
    unsigned long long service = 0ULL;   // the root's id: the test hook's address
    double polishLimitSeconds = 0.0;     // the polish's limit, as pf_OracleMipSolve() takes it
};

/** What the root's integer engine did at one fused MIP: the GPU's solve, the check of its point, and the way back. */
struct pf_OracleMipEngineRecord
{
    pf_EngineMipSolve gpu;                // the GPU solve as made
    pf_MipPointJudgement judged;          // the check of the engine's point (why `-`: no point judged)
    std::string fault = "-";              // the test hook's alteration of the point, where it made one
    bool admitted = false;                // the point passed the check and its polish: it is the fused MIP's result
    std::string why = "-";                // admitted | point_refused | polish_failed | no_point | engine_failed
    bool fellBack = false;                // CBC answered the same model
    double engineMs = 0.0;                // the GPU arm's wall: the lock, the solve, the check and the polish
    double fallbackMs = 0.0;              // CBC's wall, where it answered
};

/**
 * THE ROOT'S FUSED MIP under pf.oracle.engine_gpu_mip: the model of `lp` with integer[j] != 0 columns integer, solved by
 * cuOpt as `ask` says, its point judged and polished; CBC on the same model where the point is refused or the engine
 * gives none. `out` is what the root reads (pf_OracleMipSolve()'s result where CBC answered), `record` what is done.
 */
void pf_OracleRootMipSolve(const OsiSolverInterface& lp, const std::vector<char>& integer, const pf_OracleMipEngineAsk& ask,
                           pf_OracleMipResult& out, pf_OracleMipEngineRecord& record);

#endif  // PF_ORACLE_MIP_ENGINE_H
