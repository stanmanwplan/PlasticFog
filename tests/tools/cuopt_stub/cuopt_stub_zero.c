//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

/*
 *  libcuopt_stub_zero.so -- A LOADER FIXTURE, NOT A SOLVER, as libcuopt_stub.so is (README.md in this directory).
 *  It answers one model, x + y >= 3 with 0 <= x, y <= 10 and zero costs, as optimal with objective 0, so a zero
 *  objective the library returns can be told from one it did not return.
 */

#include <stdint.h>
#include <stdlib.h>

/* The feasible zero-cost model is x + y >= 3, with 0 <= x,y <= 10. */
int32_t cuOptGetVersion(int32_t* pf_major, int32_t* pf_minor, int32_t* pf_patch)
{
    if (!pf_major || !pf_minor || !pf_patch) return 1;
    *pf_major = 99; *pf_minor = 9; *pf_patch = 9;
    return 0;
}
int32_t cudaGetDeviceCount(int32_t* pf_count)
{
    if (!pf_count) return 1;
    *pf_count = 1;
    return 0;
}
int32_t cuOptCreateProblem(int32_t pf_rows, int32_t pf_cols, int32_t pf_sense,
    double pf_offset, const double* pf_cost, const int32_t* pf_start,
    const int32_t* pf_column, const double* pf_value, const char* pf_rowSense,
    const double* pf_rhs, const double* pf_lower, const double* pf_upper,
    const char* pf_type, void** pf_problem)
{
    if (!pf_problem || !pf_cost || !pf_start || !pf_column || !pf_value
        || !pf_rowSense || !pf_rhs || !pf_lower || !pf_upper || !pf_type) return 1;
    if (pf_rows != 1 || pf_cols != 2 || pf_sense != 1 || pf_offset != 0.0
        || pf_cost[0] != 0.0 || pf_cost[1] != 0.0
        || pf_start[0] != 0 || pf_start[1] != 2
        || pf_column[0] != 0 || pf_column[1] != 1
        || pf_value[0] != 1.0 || pf_value[1] != 1.0
        || pf_rowSense[0] != 'G' || pf_rhs[0] != 3.0
        || pf_lower[0] != 0.0 || pf_lower[1] != 0.0
        || pf_upper[0] != 10.0 || pf_upper[1] != 10.0
        || pf_type[0] != 'C' || pf_type[1] != 'C') return 1;
    *pf_problem = calloc(1, 1);
    return *pf_problem ? 0 : 1;
}
void cuOptDestroyProblem(void** pf_problem)
{
    if (pf_problem) { free(*pf_problem); *pf_problem = NULL; }
}
int32_t cuOptCreateSolverSettings(void** pf_settings)
{
    if (!pf_settings) return 1;
    *pf_settings = calloc(1, 1);
    return *pf_settings ? 0 : 1;
}
void cuOptDestroySolverSettings(void** pf_settings)
{
    if (pf_settings) { free(*pf_settings); *pf_settings = NULL; }
}
int32_t cuOptSetParameter(void* pf_settings, const char* pf_name, const char* pf_value)
{
    return pf_settings && pf_name && pf_value ? 0 : 1;
}
int32_t cuOptSolve(void* pf_problem, void* pf_settings, void** pf_solution)
{
    if (!pf_problem || !pf_settings || !pf_solution) return 1;
    *pf_solution = calloc(1, 1);
    return *pf_solution ? 0 : 1;
}
void cuOptDestroySolution(void** pf_solution)
{
    if (pf_solution) { free(*pf_solution); *pf_solution = NULL; }
}
int32_t cuOptGetTerminationStatus(void* pf_solution, int32_t* pf_status)
{
    if (!pf_solution || !pf_status) return 1;
    *pf_status = 1;
    return 0;
}
int32_t cuOptGetObjectiveValue(void* pf_solution, double* pf_value)
{
    if (!pf_solution || !pf_value) return 1;
    *pf_value = 0.0;
    return 0;
}
int32_t cuOptGetPrimalSolution(void* pf_solution, double* pf_value)
{
    if (!pf_solution || !pf_value) return 1;
    pf_value[0] = 2.25; pf_value[1] = 0.75;
    return 0;
}
int32_t cuOptGetDualSolution(void* pf_solution, double* pf_value)
{
    if (!pf_solution || !pf_value) return 1;
    pf_value[0] = 0.0;
    return 0;
}
int32_t cuOptGetReducedCosts(void* pf_solution, double* pf_value)
{
    if (!pf_solution || !pf_value) return 1;
    pf_value[0] = 0.0; pf_value[1] = 0.0;
    return 0;
}
