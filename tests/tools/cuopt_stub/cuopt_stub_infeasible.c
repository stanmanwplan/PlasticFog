//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

/*
 * cuopt_stub_infeasible.c -- the FOURTH cuOpt stub.
 *
 * IT DOES NO MATHEMATICS. Nothing in this file solves anything, and no number it
 * returns is an answer to any question. Read tests/tools/cuopt_stub/README.md
 * before reading anything here as a claim about cuOpt.
 *
 * WHAT IT IS FOR, and why the three existing stubs could not do it.
 *
 * solver.guarantee gives a resource child bound to a RAY-INCAPABLE engine a
 * way out: when that engine proves the recourse infeasible and reports no
 * certificate, the binding's solver.guarantee names a ray-capable engine that
 * re-solves and produces the feasibility cut. Proving that end to end needs a
 * cuopt that says INFEASIBLE about the model a real recourse child actually
 * holds.
 *
 * cuopt_stub.c classifies by SHAPE and recognizes exactly three matrices, none
 * of which is a robot cell: pfe004h's recourse model is neither "2 variables, 1
 * constraint, sense G" nor "2 variables, 2 constraints". It would fall to
 * PF_STUB_SHAPE_UNKNOWN and cuOptSolve would return an error -- which is the
 * right behaviour for that stub (a stub that answered every question would let a
 * test pass while the adapter sent it a matrix nobody intended) and the wrong
 * behaviour for this lane, which would abort on a solver failure long before it
 * reached the branch under test.
 *
 * So this stub answers ONE way, unconditionally: INFEASIBLE, for every matrix,
 * with NO certificate of any kind. That is not a weaker claim than the shape
 * classifier's -- it is a different one, and it is the only claim this stub is
 * allowed to make. The third stub exists rather than soften a claim
 * about probe outcomes; this is the same trade for the same reason.
 *
 * WHY ANSWERING "INFEASIBLE" ABOUT A FEASIBLE MODEL IS SAFE HERE, stated plainly
 * because it looks alarming and the reason matters:
 *
 *   * The stub's answer is never used as a number. INFEASIBLE-without-a-ray is
 *     precisely the condition that hands the whole round to the fallback engine,
 *     and from that point the fallback is the engine of record: its status, its
 *     duals, its ray, its objective, its name in the cut's source tag.
 *   * So every number the lane checks -- the objective against pf004b's
 *     independent oracle of 40.0, the cut counts, the gap -- is CLP's, computed
 *     from the caller's own model. If the fallback ever failed to fire, the lane
 *     would not produce a slightly wrong answer; it would produce NO cut, the
 *     master would see a silent child, and the campaign would abort. The failure
 *     mode is loud.
 *   * It is reached only through an explicit PF_CUOPT_LIB, exactly as the other
 *     three are, so it can never be loaded by a real deployment.
 *
 * The symbol set is the same REQUIRED set pf_CuOptProbe.h resolves, because a
 * stub missing one would be reported as symbol_mismatch and would never get as
 * far as a solve.
 */

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

#define PF_STUB_SUCCESS 0
#define PF_STUB_ERROR   1

#define PF_STUB_STATUS_INFEASIBLE 2

struct pf_stub_problem  { int32_t rows; int32_t cols; };
struct pf_stub_settings { int32_t placeholder; };
struct pf_stub_solution { int32_t placeholder; };

int32_t cuOptGetVersion(int32_t* major, int32_t* minor, int32_t* patch)
{
    if (major == NULL || minor == NULL || patch == NULL) return PF_STUB_ERROR;
    *major = 99; *minor = 9; *patch = 9;
    return PF_STUB_SUCCESS;
}

/* GROUP B of pf_cuopt_c_decls.h -- the CUDA Runtime name, not a cuOpt one.
   One device, so the probe reaches `ok`; see cuopt_stub.c for why that is safe. */
int32_t cudaGetDeviceCount(int32_t* count)
{
    if (count == NULL) return PF_STUB_ERROR;
    *count = 1;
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
    struct pf_stub_problem* problem;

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

    if (problem_ptr == NULL) return PF_STUB_ERROR;
    problem = (struct pf_stub_problem*)calloc(1U, sizeof(struct pf_stub_problem));
    if (problem == NULL) return PF_STUB_ERROR;
    problem->rows = num_constraints;
    problem->cols = num_variables;
    *problem_ptr = (void*)problem;
    return PF_STUB_SUCCESS;
}

int32_t cuOptReadProblem(const char* filename, void** problem_ptr)
{
    (void)filename;
    (void)problem_ptr;
    return PF_STUB_ERROR;
}

void cuOptDestroyProblem(void** problem_ptr)
{
    if (problem_ptr == NULL || *problem_ptr == NULL) return;
    free(*problem_ptr);
    *problem_ptr = NULL;
}

int32_t cuOptGetNumConstraints(void* problem, int32_t* num_constraints_ptr)
{
    struct pf_stub_problem* p = (struct pf_stub_problem*)problem;
    if (p == NULL || num_constraints_ptr == NULL) return PF_STUB_ERROR;
    *num_constraints_ptr = p->rows;
    return PF_STUB_SUCCESS;
}

int32_t cuOptGetNumVariables(void* problem, int32_t* num_variables_ptr)
{
    struct pf_stub_problem* p = (struct pf_stub_problem*)problem;
    if (p == NULL || num_variables_ptr == NULL) return PF_STUB_ERROR;
    *num_variables_ptr = p->cols;
    return PF_STUB_SUCCESS;
}

int32_t cuOptCreateSolverSettings(void** settings_ptr)
{
    struct pf_stub_settings* settings;
    if (settings_ptr == NULL) return PF_STUB_ERROR;
    settings = (struct pf_stub_settings*)calloc(1U, sizeof(struct pf_stub_settings));
    if (settings == NULL) return PF_STUB_ERROR;
    *settings_ptr = (void*)settings;
    return PF_STUB_SUCCESS;
}

void cuOptDestroySolverSettings(void** settings_ptr)
{
    if (settings_ptr == NULL || *settings_ptr == NULL) return;
    free(*settings_ptr);
    *settings_ptr = NULL;
}

int32_t cuOptSetParameter(void* settings, const char* name, const char* value)
{
    (void)settings; (void)name; (void)value;
    return PF_STUB_SUCCESS;
}

int32_t cuOptSetFloatParameter(void* settings, const char* name, double value)
{
    (void)settings; (void)name; (void)value;
    return PF_STUB_SUCCESS;
}

int32_t cuOptSetIntegerParameter(void* settings, const char* name, int32_t value)
{
    (void)settings; (void)name; (void)value;
    return PF_STUB_SUCCESS;
}

int32_t cuOptSolve(void* problem, void* settings, void** solution_ptr)
{
    struct pf_stub_solution* solution;
    (void)settings;
    if (problem == NULL || solution_ptr == NULL) return PF_STUB_ERROR;
    solution = (struct pf_stub_solution*)calloc(1U, sizeof(struct pf_stub_solution));
    if (solution == NULL) return PF_STUB_ERROR;
    *solution_ptr = (void*)solution;
    return PF_STUB_SUCCESS;
}

void cuOptDestroySolution(void** solution_ptr)
{
    if (solution_ptr == NULL || *solution_ptr == NULL) return;
    free(*solution_ptr);
    *solution_ptr = NULL;
}

/* THE ONE ANSWER THIS STUB GIVES. */
int32_t cuOptGetTerminationStatus(void* solution, int32_t* termination_status_ptr)
{
    if (solution == NULL || termination_status_ptr == NULL) return PF_STUB_ERROR;
    *termination_status_ptr = PF_STUB_STATUS_INFEASIBLE;
    return PF_STUB_SUCCESS;
}

/*
 * EVERY VALUE GETTER REFUSES, and that is the load-bearing half of this stub.
 *
 * An infeasible solve has no objective, no primal point, no duals and -- this is
 * the whole point of the lane -- NO RAY, because the documented cuOpt C API
 * exposes no certificate getter at all. A stub that handed back zeros here would
 * let the adapter transport numbers that looked like a certificate, which is the
 * exact invented evidence pf_EngineSolveResult's flags exist to prevent.
 */
int32_t cuOptGetObjectiveValue(void* solution, double* objective_value_ptr)
{
    (void)solution; (void)objective_value_ptr;
    return PF_STUB_ERROR;
}

int32_t cuOptGetPrimalSolution(void* solution, double* solution_values)
{
    (void)solution; (void)solution_values;
    return PF_STUB_ERROR;
}

int32_t cuOptGetDualSolution(void* solution, double* dual_values)
{
    (void)solution; (void)dual_values;
    return PF_STUB_ERROR;
}

int32_t cuOptGetReducedCosts(void* solution, double* reduced_cost_values)
{
    (void)solution; (void)reduced_cost_values;
    return PF_STUB_ERROR;
}
