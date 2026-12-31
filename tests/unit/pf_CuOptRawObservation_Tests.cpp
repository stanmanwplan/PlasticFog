//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_CuOptRawObservation_Tests.cpp -- the raw cuOpt adapter reads its objective and never assumes one: an objective the
// library did not return is absent (NaN) and the answer is not optimal, whatever the termination word says; a time
// limit is never optimal; a zero objective the library did return is kept as zero. Through the stub library (its path
// first) and a stub that answers a zero-cost model (its path second).
//   pf_CuOptRawObservation_Tests <cuopt stub> <zero-cost cuopt stub>

#include "pf_Engine_CuOpt.h"

#include <coin/CoinPackedMatrix.hpp>
#include <coin/CoinPackedVector.hpp>
#include <coin/OsiClpSolverInterface.hpp>

#include <cmath>
#include <cstdio>
#include <cstdlib>

int main(int pf_argc, char** pf_argv)
{
    if (pf_argc != 3) return 2;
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
    const std::vector<std::pair<std::string, std::string>> pf_parameters;
    pf_Engine_CuOpt::RawResult pf_result;
    pf_Status pf_status = pf_Engine_CuOpt::solveLpRaw(pf_model, pf_parameters, pf_result);
    if (!pf_status.ok() || !pf_result.optimal || !pf_result.haveValues
        || pf_result.objective != 6.0) return 2;

    int pf_failures = 0;
    if (setenv("PF_STUB_FAIL_GETTER", "objective", 1) != 0) return 2;
    pf_status = pf_Engine_CuOpt::solveLpRaw(pf_model, pf_parameters, pf_result);
    const bool pf_missing = std::isnan(pf_result.objective);
    std::printf("raw_objective_failed call_ok=%d status=%s optimal=%d have_values=%d objective_is_nan=%d\n",
                pf_status.ok(), pf_result.terminationName.c_str(), pf_result.optimal,
                pf_result.haveValues, pf_missing);
    if (!pf_status.ok() || pf_result.optimal || !pf_result.haveValues || !pf_missing
        || pf_result.terminationName != "optimal") ++pf_failures;

    if (setenv("PF_STUB_FORCE_TIME_LIMIT", "1", 1) != 0) return 2;
    pf_status = pf_Engine_CuOpt::solveLpRaw(pf_model, pf_parameters, pf_result);
    if (!pf_status.ok() || pf_result.optimal || !pf_result.haveValues
        || !std::isnan(pf_result.objective) || pf_result.terminationName != "time_limit") ++pf_failures;
    unsetenv("PF_STUB_FAIL_GETTER");
    pf_status = pf_Engine_CuOpt::solveLpRaw(pf_model, pf_parameters, pf_result);
    if (!pf_status.ok() || pf_result.optimal || !pf_result.haveValues
        || pf_result.objective != 6.0 || pf_result.terminationName != "time_limit") ++pf_failures;

    unsetenv("PF_STUB_FORCE_TIME_LIMIT");
    if (setenv("PF_CUOPT_LIB", pf_argv[2], 1) != 0) return 2;
    pf_model.setObjCoeff(0, 0.0);
    pf_model.setObjCoeff(1, 0.0);
    pf_status = pf_Engine_CuOpt::solveLpRaw(pf_model, pf_parameters, pf_result);
    std::printf("raw_zero call_ok=%d status=%s optimal=%d have_values=%d objective=%.17g objective_is_nan=%d\n",
                pf_status.ok(), pf_result.terminationName.c_str(), pf_result.optimal,
                pf_result.haveValues, pf_result.objective, std::isnan(pf_result.objective));
    if (!pf_status.ok() || !pf_result.optimal || !pf_result.haveValues
        || pf_result.objective != 0.0 || pf_result.terminationName != "optimal") ++pf_failures;
    return pf_failures == 0 ? 0 : 1;
}
