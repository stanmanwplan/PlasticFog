//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

/*
 *  libcuopt_stub_poor.so -- THE SYMBOL-POOR VARIANT.
 *
 *  A library that loads perfectly well and is NOT a cuOpt this adapter can
 *  drive. It exists to make the probe's third outcome -- symbol_mismatch:<name>
 *  -- reachable in a unit test, and that outcome matters more here than in most
 *  adapters: pf_cuopt_c_decls.h is HAND-DERIVED and unverified against a real
 *  installation, so a wrong name in it produces exactly this case. A probe
 *  whose mismatch branch had never executed would be an untested error path on
 *  the single most likely failure.
 *
 *  WHAT IT OMITS, and the choice is deliberate: everything from
 *  cuOptSetParameter onward. It provides the first five required symbols in
 *  pf_CuOptProbe::requiredSymbols() order and stops, so the probe reports the
 *  SIXTH -- `symbol_mismatch:cuOptSetParameter`. A stub missing only the LAST
 *  required symbol would pass whether the probe checked all of them or merely
 *  the last; stopping in the middle proves the loop actually walks the list and
 *  pins WHICH name comes back.
 *
 *  It also provides cudaGetDeviceCount, and that is not an accident either: the
 *  probe must report symbol_mismatch and NOT no_gpu, which proves the state
 *  machine's ORDER -- symbols are checked before the device.
 */

#include <stddef.h>
#include <stdint.h>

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
    (void)num_constraints;
    (void)num_variables;
    (void)objective_sense;
    (void)objective_offset;
    (void)objective_coefficients;
    (void)constraint_matrix_row_offsets;
    (void)constraint_matrix_column_indices;
    (void)constraint_matrix_coefficents;
    (void)constraint_sense;
    (void)rhs;
    (void)lower_bounds;
    (void)upper_bounds;
    (void)variable_types;
    (void)problem_ptr;
    return PF_STUB_ERROR;
}

void cuOptDestroyProblem(void** problem_ptr)
{
    (void)problem_ptr;
}

int32_t cuOptCreateSolverSettings(void** settings_ptr)
{
    (void)settings_ptr;
    return PF_STUB_ERROR;
}

void cuOptDestroySolverSettings(void** settings_ptr)
{
    (void)settings_ptr;
}

/*
 * cuOptSetParameter IS ABSENT FROM HERE DOWN. That is the whole fixture.
 * Do not add it.
 */

int32_t cudaGetDeviceCount(int32_t* count)
{
    /* Present, and reporting a device, so that a probe which checked the GPU
       before the symbols would answer `ok` and fail the test. Ordering is the
       thing being pinned. */
    if (count == NULL) return PF_STUB_ERROR;
    *count = 1;
    return PF_STUB_SUCCESS;
}
