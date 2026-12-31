//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_EngineCbcCaller_Tests.cpp -- CBC publishes its answer onto the caller's model: after each solve the caller's column
// values are the answer's, never a point from before the solve (a prior point of 8 is replaced by the answer 2, then 4,
// then 0 on a second model); an infeasible solve returns no point, no objective and no bound.
//   pf_EngineCbcCaller_Tests

#include "pf_Engine_Cbc.h"

#include <coin/CoinPackedVector.hpp>
#include <coin/OsiClpSolverInterface.hpp>

#include <iostream>

namespace
{

void pf_LoadIntegerModel(OsiClpSolverInterface& pf_model, double pf_upper, double pf_rhs)
{
    CoinPackedMatrix pf_matrix(false, 0, 0);
    pf_matrix.setDimensions(0, 1);
    CoinPackedVector pf_row;
    pf_row.insert(0, 1.0);
    pf_matrix.appendRow(pf_row);
    const double pf_lower = 0.0;
    const double pf_cost = 1.0;
    const double pf_rowUpper = pf_model.getInfinity();
    pf_model.loadProblem(pf_matrix, &pf_lower, &pf_upper, &pf_cost, &pf_rhs, &pf_rowUpper);
    pf_model.setInteger(0);
    pf_model.messageHandler()->setLogLevel(0);
}

bool pf_IsPublished(const pf_Engine_Cbc& pf_engine, const OsiClpSolverInterface& pf_model,
                    const pf_EngineSolveResult& pf_result, double pf_expected)
{
    const double* const pf_point = pf_model.getColSolution();
    const bool pf_matches = pf_engine.solvesCallerModel()
        && pf_result.status == pf_EngineStatus::Optimal
        && pf_result.objective == pf_expected && pf_result.bound == pf_expected
        && pf_result.primal.size() == 1 && pf_result.primal[0] == pf_expected
        && pf_point != NULL && pf_point[0] == pf_expected
        && !pf_result.timeLimit && !pf_result.iterationLimit
        && !pf_result.abandoned && !pf_result.targetGapReached
        && !pf_result.hasDuals && !pf_result.hasRay && !pf_result.hasReducedCosts;
    std::cout << "word=" << pf_EngineStatusName(pf_result.status)
              << "; expected=" << pf_expected
              << "; objective=" << pf_result.objective
              << "; caller=" << (pf_point == NULL ? -1.0 : pf_point[0])
              << "; match=" << (pf_matches ? 1 : 0) << '\n';
    return pf_matches;
}

}

int main()
{
    pf_Engine_Cbc pf_engine;
    pf_EngineSolveResult pf_result;
    OsiClpSolverInterface pf_model;
    pf_LoadIntegerModel(pf_model, 10.0, 1.5);
    const double pf_prior = 8.0;
    pf_model.setColSolution(&pf_prior);
    if (!pf_engine.solveMip(pf_model, pf_result).ok()) return 1;
    bool pf_matches = pf_IsPublished(pf_engine, pf_model, pf_result, 2.0);

    pf_model.setRowLower(0, 3.5);
    if (!pf_engine.solveMip(pf_model, pf_result).ok()) return 1;
    pf_matches = pf_IsPublished(pf_engine, pf_model, pf_result, 4.0) && pf_matches;

    pf_model.setRowLower(0, 11.0);
    if (!pf_engine.solveMip(pf_model, pf_result).ok()) return 1;
    const bool pf_absent = pf_result.status == pf_EngineStatus::PrimalInfeasible
        && pf_result.primal.empty() && pf_result.objective == 0.0 && pf_result.bound == 0.0
        && !pf_result.timeLimit && !pf_result.iterationLimit
        && !pf_result.abandoned && !pf_result.targetGapReached;
    std::cout << "word=" << pf_EngineStatusName(pf_result.status)
              << "; primal_size=" << pf_result.primal.size()
              << "; match=" << (pf_absent ? 1 : 0) << '\n';
    pf_matches = pf_absent && pf_matches;

    OsiClpSolverInterface pf_zero;
    pf_LoadIntegerModel(pf_zero, 0.0, 0.0);
    if (!pf_engine.solveMip(pf_zero, pf_result).ok()) return 1;
    pf_matches = pf_IsPublished(pf_engine, pf_zero, pf_result, 0.0) && pf_matches;
    return pf_matches ? 0 : 1;
}

