//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_RefusedSolveResult_Tests.cpp -- an engine that refuses a solve leaves an empty result, never the answer of the solve
// before it: CLP asked for a MIP, CBC asked for an LP and cuOpt asked for a MIP each refuse with the result reset (no
// word, no objective, no bound, no point, no duals, no ray, no reduced costs, no limit flags).
//   pf_RefusedSolveResult_Tests <cuopt stub>

#include "pf_Engine_Cbc.h"
#include "pf_Engine_Clp.h"
#include "pf_Engine_CuOpt.h"

#include <coin/CoinPackedMatrix.hpp>
#include <coin/CoinPackedVector.hpp>
#include <coin/OsiClpSolverInterface.hpp>

#include <cstdio>
#include <cstdlib>

namespace
{
bool pf_ResultIsEmpty(const pf_EngineSolveResult& pf_result)
{
    return pf_result.status == pf_EngineStatus::NotSolved
        && pf_result.objective == 0.0 && pf_result.bound == 0.0
        && pf_result.primal.empty() && pf_result.duals.empty()
        && pf_result.ray.empty() && pf_result.reducedCosts.empty()
        && !pf_result.hasDuals && !pf_result.hasRay && !pf_result.hasReducedCosts
        && !pf_result.abandoned && !pf_result.iterationLimit
        && !pf_result.timeLimit && !pf_result.targetGapReached;
}

int pf_CheckRefusal(const char* pf_name, const pf_Status& pf_status,
                   const pf_EngineSolveResult& pf_result)
{
    const bool pf_ok = !pf_status.ok() && pf_ResultIsEmpty(pf_result);
    std::printf("%s call_ok=%d status=%s objective=%.17g primal=%zu empty=%d\n",
                pf_name, pf_status.ok(), pf_EngineStatusName(pf_result.status),
                pf_result.objective, pf_result.primal.size(), pf_ResultIsEmpty(pf_result));
    return pf_ok ? 0 : 1;
}
}

int main(int pf_argc, char** pf_argv)
{
    if (pf_argc != 2) return 2;
    if (setenv("PF_CUOPT_LIB", pf_argv[1], 1) != 0) return 2;
    unsetenv("PF_CUOPT_FORCE_UNAVAILABLE");
    unsetenv("PF_STUB_FAIL_GETTER");
    unsetenv("PF_STUB_FORCE_TIME_LIMIT");
    unsetenv("PF_STUB_REFUSE_PARAM");
    CoinPackedMatrix pf_matrix(false, 0, 0);
    pf_matrix.setDimensions(0, 2);
    CoinPackedVector pf_row;
    pf_row.insert(0, 1.0);
    pf_row.insert(1, 1.0);
    pf_matrix.appendRow(pf_row);
    OsiClpSolverInterface pf_model;
    pf_model.messageHandler()->setLogLevel(0);
    const double pf_lower[2] = {0.0, 0.0};
    const double pf_upper[2] = {10.0, 10.0};
    const double pf_cost[2] = {2.0, 2.0};
    const double pf_rowLower[1] = {3.0};
    const double pf_rowUpper[1] = {pf_model.getInfinity()};
    pf_model.loadProblem(pf_matrix, pf_lower, pf_upper, pf_cost, pf_rowLower, pf_rowUpper);

    int pf_failures = 0;
    pf_EngineSolveResult pf_result;
    pf_Engine_Clp pf_clp;
    pf_Status pf_status = pf_clp.solveLp(pf_model, false, pf_result);
    if (!pf_status.ok() || pf_result.status != pf_EngineStatus::Optimal
        || pf_result.objective != 6.0 || pf_result.primal.size() != 2U) return 2;
    pf_status = pf_clp.solveMip(pf_model, pf_result);
    pf_failures += pf_CheckRefusal("clp_mip_refusal", pf_status, pf_result);

    pf_model.setInteger(0);
    pf_model.setInteger(1);
    pf_Engine_Cbc pf_cbc;
    pf_status = pf_cbc.solveMip(pf_model, pf_result);
    if (!pf_status.ok() || pf_result.status != pf_EngineStatus::Optimal
        || pf_result.objective != 6.0 || pf_result.primal.size() != 2U) return 2;
    pf_status = pf_cbc.solveLp(pf_model, false, pf_result);
    pf_failures += pf_CheckRefusal("cbc_lp_refusal", pf_status, pf_result);

    pf_Engine_CuOpt pf_cuopt;
    pf_status = pf_cuopt.solveLp(pf_model, false, pf_result);
    if (!pf_status.ok() || pf_result.status != pf_EngineStatus::Optimal
        || pf_result.objective != 6.0 || !pf_result.hasDuals
        || !pf_result.hasReducedCosts || pf_result.primal.size() != 2U) return 2;
    pf_status = pf_cuopt.solveMip(pf_model, pf_result);
    pf_failures += pf_CheckRefusal("cuopt_mip_refusal", pf_status, pf_result);
    return pf_failures == 0 ? 0 : 1;
}
