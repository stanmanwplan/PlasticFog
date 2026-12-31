//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

/*
 *  libcuopt_stub_nogpu.so -- THE no_gpu FIXTURE.
 *
 *  A complete, correctly-spelled cuOpt with NO USABLE DEVICE. Every REQUIRED
 *  symbol in pf_CuOptProbe::requiredSymbols() resolves, so the probe gets past
 *  its symbol check; cudaGetDeviceCount then reports ZERO devices, which is the
 *  probe's fourth and last outcome.
 *
 *  WHY IT EXISTS. Without it pf_EngineCuOpt_Loader_Tests would claim to
 *  reach "all four outcomes" and reach three: lib_missing, ok and
 *  symbol_mismatch. no_gpu is the one branch of the state machine that would have
 *  never executed -- and on a fleet where most machines have no GPU it is the
 *  outcome operators will actually see most often. An untested branch on the
 *  most common path is the wrong one to leave uncovered, so the fixture is
 *  here rather than the claim softened.
 *
 *  IT MODELS THE REALISTIC SHAPE: a driver stack that is present and
 *  functioning, reporting honestly that there is no device -- a CPU-only
 *  container, or a machine whose GPU is claimed by something else. The OTHER
 *  no_gpu route, where cudaGetDeviceCount cannot be resolved at all, is
 *  exercised by libcuopt_stub_poor.so's sibling case only indirectly; it is
 *  noted in docs/design/engine_cuopt.md as the remaining uncovered sub-branch.
 */

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

#define PF_STUB_SUCCESS 0
#define PF_STUB_ERROR   1

int32_t cuOptGetVersion(int32_t* major, int32_t* minor, int32_t* patch)
{
    if (major == NULL || minor == NULL || patch == NULL) return PF_STUB_ERROR;
    *major = 99;
    *minor = 9;
    *patch = 9;
    return PF_STUB_SUCCESS;
}

int32_t cuOptCreateProblem(
    int32_t        num_constraints,
    int32_t        num_variables,
    int32_t        objective_sense,
    double         objective_offset,
    const double*  objective_coefficients,
    const int32_t* constraint_matrix_row_offsets,
    const int32_t* constraint_matrix_column_indices,
    const double*  constraint_matrix_coefficents,
    const char*    constraint_sense,
    const double*  rhs,
    const double*  lower_bounds,
    const double*  upper_bounds,
    const char*    variable_types,
    void**         problem_ptr)
{
    (void)num_constraints; (void)num_variables; (void)objective_sense;
    (void)objective_offset; (void)objective_coefficients;
    (void)constraint_matrix_row_offsets; (void)constraint_matrix_column_indices;
    (void)constraint_matrix_coefficents; (void)constraint_sense; (void)rhs;
    (void)lower_bounds; (void)upper_bounds; (void)variable_types; (void)problem_ptr;
    /* Never reached: the probe refuses before any solve is attempted. */
    return PF_STUB_ERROR;
}

void cuOptDestroyProblem(void** problem_ptr)           { (void)problem_ptr; }
int32_t cuOptCreateSolverSettings(void** settings_ptr) { (void)settings_ptr; return PF_STUB_ERROR; }
void cuOptDestroySolverSettings(void** settings_ptr)   { (void)settings_ptr; }

int32_t cuOptSetParameter(void* settings, const char* name, const char* value)
{
    (void)settings; (void)name; (void)value;
    return PF_STUB_ERROR;
}

int32_t cuOptSolve(void* problem, void* settings, void** solution_ptr)
{
    (void)problem; (void)settings; (void)solution_ptr;
    return PF_STUB_ERROR;
}

void cuOptDestroySolution(void** solution_ptr)    { (void)solution_ptr; }

int32_t cuOptGetTerminationStatus(void* solution, int32_t* status_ptr)
{
    (void)solution; (void)status_ptr;
    return PF_STUB_ERROR;
}

int32_t cuOptGetObjectiveValue(void* solution, double* value_ptr)
{
    (void)solution; (void)value_ptr;
    return PF_STUB_ERROR;
}

int32_t cuOptGetPrimalSolution(void* solution, double* values) { (void)solution; (void)values; return PF_STUB_ERROR; }
int32_t cuOptGetDualSolution(void* solution, double* values)   { (void)solution; (void)values; return PF_STUB_ERROR; }
int32_t cuOptGetReducedCosts(void* solution, double* values)   { (void)solution; (void)values; return PF_STUB_ERROR; }

/*
 * THE FIXTURE. Present, functioning, and honest: zero devices.
 *
 * Returning SUCCESS with a count of 0 is the important detail -- a probe that
 * only checked the return code and not the count would answer `ok` here and
 * then fail at the first solve on a machine with nothing to solve on.
 */
int32_t cudaGetDeviceCount(int32_t* count)
{
    if (count == NULL) return PF_STUB_ERROR;
    *count = 0;
    return PF_STUB_SUCCESS;
}
