//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

/*
 *  libcuopt_stub.so -- A LOADER FIXTURE, NOT A SOLVER.
 *
 *  READ README.md IN THIS DIRECTORY BEFORE READING THIS FILE. The short
 *  version, restated here because a reader who opens the source first is
 *  entitled to it:
 *
 *      THIS FILE DOES NO MATHEMATICS. It exists so that the dlopen order, the
 *      dlsym resolution, the status mapping table and BOTH cuopt refusal
 *      branches can be exercised on a machine with no GPU and no cuOpt. Its
 *      "solutions" are hand-stated constants keyed to three recognized matrices.
 *      Nothing here validates that the real adapter computes anything
 *      correctly; only the gated real-GPU smoke lane can do that.
 *
 *  Written in C, and built as a plain shared object with no dependency on
 *  anything in this tree, because the thing under test is a dlopen of a
 *  FOREIGN library. A stub that linked our own headers would be testing a
 *  slightly different act than the one the product performs.
 *
 *  EVERY SYMBOL HERE IS SPELLED EXACTLY AS pf_cuopt_c_decls.h DECLARES IT.
 *  That is the point of the fixture: if the declaration subset and the stub
 *  drift apart, the loader tests fail with symbol_mismatch:<name> and name the
 *  divergence. It is NOT, and must never be mistaken for, evidence that those
 *  spellings match NVIDIA's shipping header -- the stub is written from the
 *  same hand-derived subset, so the two agreeing proves internal consistency
 *  and nothing about the real library.
 */

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PF_STUB_SUCCESS 0
#define PF_STUB_ERROR   1

#define PF_STUB_STATUS_NO_TERMINATION 0
#define PF_STUB_STATUS_OPTIMAL        1
#define PF_STUB_STATUS_INFEASIBLE     2
#define PF_STUB_STATUS_TIME_LIMIT     5

/*
 * THE THREE RECOGNIZED MATRICES, and the answers are hand-stated.
 *
 * RECOGNIZED A -- "the tiny optimal one": recognized by ALL of its data, so an
 *     adapter that submitted anything else is not handed this answer:
 *     minimize 2 x + 2 y  subject to  x + y >= 3,  0 <= x, y <= 10.
 *     Returned as: OPTIMAL, objective 6.0, primal (2.25, 0.75) (a point of
 *                  the submitted problem at its optimum), dual (1.5),
 *                  reduced costs (0.5, 0.5).
 *
 *     These are CONSTANTS, not a solve. They were chosen to be distinctive --
 *     no zero, no one, nothing a memset or an uninitialized buffer would
 *     produce by accident -- so a test asserting them cannot pass on garbage.
 *
 * RECOGNIZED B -- "the infeasible one":
 *     2 variables, 2 constraints, minimize.
 *     Returned as: INFEASIBLE, and NO RAY OF ANY KIND, which is the whole
 *     reason this second matrix exists. The real cuOpt C API exposes no
 *     certificate getter, so caps().dualRays is false, and this case is what
 *     lets a test prove the adapter reports infeasibility WITHOUT inventing a
 *     Farkas ray.
 *
 * RECOGNIZED C -- "the small integer one": recognized by ALL of its data AND
 *     its variable types, so the same matrix handed over with a continuous
 *     column is not handed this answer:
 *     minimize 2 x + 3 y  subject to  x + y >= 4.5,  0 <= x <= 3,
 *     0 <= y <= 10,  x and y INTEGER ('I', 'I').
 *     Its relaxation's optimum is (3, 1.5) at 10.5; the integer optimum is
 *     (3, 2) at 12.
 *     Returned as: OPTIMAL, objective 12.0, primal (3.0, 2.0). No duals and
 *     no reduced costs: those getters fail for it, as an integer answer
 *     carries none. cuOptIsMIP answers 1 for it.
 *
 * ANYTHING ELSE -> a defined error status from cuOptSolve. Deliberately not a
 * fourth canned answer: a stub that answered every question would let a test
 * pass while the adapter sent it a matrix nobody intended.
 *
 * BUILT TWICE. Compiled with PF_STUB_NO_INTEGER_INTERFACE defined it is
 * libcuopt_stub_lp.so: the same fixture without cuOptIsMIP, an installation
 * that solves LPs and does not expose the integer interface.
 */

enum pf_stub_shape
{
    PF_STUB_SHAPE_UNKNOWN    = 0,
    PF_STUB_SHAPE_OPTIMAL    = 1,
    PF_STUB_SHAPE_INFEASIBLE = 2,
    PF_STUB_SHAPE_INTEGER    = 3
};

struct pf_stub_problem
{
    int32_t num_constraints;
    int32_t num_variables;
    int32_t shape;
    int32_t is_mip;   /* any variable type 'I' */
};

struct pf_stub_settings
{
    int32_t placeholder;
};

struct pf_stub_solution
{
    int32_t shape;
};

/* ---------------------------------------------------------------------- */
/* version                                                                 */
/* ---------------------------------------------------------------------- */

int32_t cuOptGetVersion(int32_t* major, int32_t* minor, int32_t* patch)
{
    if (major == NULL || minor == NULL || patch == NULL) return PF_STUB_ERROR;
    /* A deliberately fictional version. Nothing asserts on it; it exists so the
       handshake has something to hand back, and a nonsense number is a clearer
       signal to anyone reading a log than a plausible one would be. */
    *major = 99;
    *minor = 9;
    *patch = 9;
    return PF_STUB_SUCCESS;
}

/* ---------------------------------------------------------------------- */
/* GPU availability -- GROUP B of pf_cuopt_c_decls.h, the CUDA Runtime name */
/* ---------------------------------------------------------------------- */

/*
 * deviceCount = 1, unconditionally.
 *
 * This is what lets the probe reach `ok` on a machine with no GPU at all,
 * which is precisely the point: the ACCEPTANCE branch of both refusals has to
 * be testable in CI. It is also why this stub must never be on a default
 * library search path -- it is reached only through an explicit PF_CUOPT_LIB,
 * so it cannot make a real deployment think it has a device.
 */
int32_t cudaGetDeviceCount(int32_t* count)
{
    if (count == NULL) return PF_STUB_ERROR;
    *count = 1;
    return PF_STUB_SUCCESS;
}

/* ---------------------------------------------------------------------- */
/* problem lifecycle                                                       */
/* ---------------------------------------------------------------------- */

/* Recognized A's data, all of it: the problem the canned answer is an optimum of. */
static int pf_stub_is_recognized_optimal(
    int32_t num_constraints, int32_t num_variables, int32_t objective_sense,
    const double* objective_coefficients, const int32_t* row_offsets,
    const int32_t* column_indices, const double* coefficients,
    const char* constraint_sense, const double* rhs,
    const double* lower_bounds, const double* upper_bounds)
{
    if (num_variables != 2 || num_constraints != 1) return 0;
    if (objective_sense != 1) return 0;   /* minimize (CUOPT_MINIMIZE) */
    if (objective_coefficients == NULL || row_offsets == NULL || column_indices == NULL ||
        coefficients == NULL || constraint_sense == NULL || rhs == NULL ||
        lower_bounds == NULL || upper_bounds == NULL) return 0;
    if (objective_coefficients[0] != 2.0 || objective_coefficients[1] != 2.0) return 0;
    if (row_offsets[0] != 0 || row_offsets[1] != 2) return 0;
    if (column_indices[0] != 0 || column_indices[1] != 1) return 0;
    if (coefficients[0] != 1.0 || coefficients[1] != 1.0) return 0;
    if (constraint_sense[0] != 'G' || rhs[0] != 3.0) return 0;
    if (lower_bounds[0] != 0.0 || lower_bounds[1] != 0.0) return 0;
    if (upper_bounds[0] != 10.0 || upper_bounds[1] != 10.0) return 0;
    return 1;
}

/* Recognized C's data, all of it, its two INTEGER types included. */
static int pf_stub_is_recognized_integer(
    int32_t num_constraints, int32_t num_variables, int32_t objective_sense,
    const double* objective_coefficients, const int32_t* row_offsets,
    const int32_t* column_indices, const double* coefficients,
    const char* constraint_sense, const double* rhs,
    const double* lower_bounds, const double* upper_bounds, const char* variable_types)
{
    if (num_variables != 2 || num_constraints != 1) return 0;
    if (objective_sense != 1) return 0;   /* minimize (CUOPT_MINIMIZE) */
    if (objective_coefficients == NULL || row_offsets == NULL || column_indices == NULL ||
        coefficients == NULL || constraint_sense == NULL || rhs == NULL ||
        lower_bounds == NULL || upper_bounds == NULL || variable_types == NULL) return 0;
    if (objective_coefficients[0] != 2.0 || objective_coefficients[1] != 3.0) return 0;
    if (row_offsets[0] != 0 || row_offsets[1] != 2) return 0;
    if (column_indices[0] != 0 || column_indices[1] != 1) return 0;
    if (coefficients[0] != 1.0 || coefficients[1] != 1.0) return 0;
    if (constraint_sense[0] != 'G' || rhs[0] != 4.5) return 0;
    if (lower_bounds[0] != 0.0 || lower_bounds[1] != 0.0) return 0;
    if (upper_bounds[0] != 3.0 || upper_bounds[1] != 10.0) return 0;
    if (variable_types[0] != 'I' || variable_types[1] != 'I') return 0;
    return 1;
}

static int32_t pf_stub_classify(
    int32_t num_constraints,
    int32_t num_variables,
    const char* constraint_sense,
    int recognized_optimal,
    int recognized_integer)
{
    (void)constraint_sense;
    if (recognized_optimal)
    {
        return PF_STUB_SHAPE_OPTIMAL;
    }
    if (recognized_integer)
    {
        return PF_STUB_SHAPE_INTEGER;
    }
    if (num_variables == 2 && num_constraints == 2)
    {
        return PF_STUB_SHAPE_INFEASIBLE;
    }
    return PF_STUB_SHAPE_UNKNOWN;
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
    int32_t j;

    (void)objective_offset;

    if (problem_ptr == NULL) return PF_STUB_ERROR;

    problem = (struct pf_stub_problem*)calloc(1U, sizeof(struct pf_stub_problem));
    if (problem == NULL) return PF_STUB_ERROR;

    problem->num_constraints = num_constraints;
    problem->num_variables   = num_variables;
    problem->is_mip = 0;
    for (j = 0; variable_types != NULL && j < num_variables; ++j)
    {
        if (variable_types[j] == 'I') problem->is_mip = 1;
    }
    problem->shape = pf_stub_classify(num_constraints, num_variables, constraint_sense,
        pf_stub_is_recognized_optimal(num_constraints, num_variables, objective_sense, objective_coefficients,
                                      constraint_matrix_row_offsets, constraint_matrix_column_indices,
                                      constraint_matrix_coefficents, constraint_sense, rhs, lower_bounds,
                                      upper_bounds),
        pf_stub_is_recognized_integer(num_constraints, num_variables, objective_sense, objective_coefficients,
                                      constraint_matrix_row_offsets, constraint_matrix_column_indices,
                                      constraint_matrix_coefficents, constraint_sense, rhs, lower_bounds,
                                      upper_bounds, variable_types));

    *problem_ptr = (void*)problem;
    return PF_STUB_SUCCESS;
}

int32_t cuOptReadProblem(const char* filename, void** problem_ptr)
{
    /* Declared in the subset for the verification procedure, and refused here:
       the stub has no MPS reader and pretending otherwise would give a test a
       way to pass without exercising the array path the runtime uses. */
    (void)filename;
    (void)problem_ptr;
    return PF_STUB_ERROR;
}

/* The three destroy functions return nothing, as the C API declares them. */
void cuOptDestroyProblem(void** problem_ptr)
{
    if (problem_ptr == NULL) return;
    free(*problem_ptr);
    *problem_ptr = NULL;
}

int32_t cuOptGetNumVariables(void* problem, int32_t* num_variables_ptr)
{
    if (problem == NULL || num_variables_ptr == NULL) return PF_STUB_ERROR;
    *num_variables_ptr = ((struct pf_stub_problem*)problem)->num_variables;
    return PF_STUB_SUCCESS;
}

#ifndef PF_STUB_NO_INTEGER_INTERFACE
/* THE INTEGER INTERFACE: whether the problem holds an integer column. PF_STUB_FAIL_GETTER=is_mip makes it fail. */
int32_t cuOptIsMIP(void* problem, int32_t* is_mip_ptr)
{
    struct pf_stub_problem* p = (struct pf_stub_problem*)problem;
    const char* named = getenv("PF_STUB_FAIL_GETTER");
    if (p == NULL || is_mip_ptr == NULL) return PF_STUB_ERROR;
    if (named != NULL && strcmp(named, "is_mip") == 0) return PF_STUB_ERROR;
    *is_mip_ptr = p->is_mip;
    return PF_STUB_SUCCESS;
}
#endif

int32_t cuOptGetNumConstraints(void* problem, int32_t* num_constraints_ptr)
{
    if (problem == NULL || num_constraints_ptr == NULL) return PF_STUB_ERROR;
    *num_constraints_ptr = ((struct pf_stub_problem*)problem)->num_constraints;
    return PF_STUB_SUCCESS;
}

/* ---------------------------------------------------------------------- */
/* settings                                                                */
/* ---------------------------------------------------------------------- */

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
    if (settings_ptr == NULL) return;
    free(*settings_ptr);
    *settings_ptr = NULL;
}

int32_t cuOptSetParameter(void* settings, const char* parameter_name, const char* parameter_value)
{
    const char* record;
    FILE* out;

    if (settings == NULL) return PF_STUB_ERROR;

    /* A PARAMETER THE LIBRARY REFUSES. PF_STUB_REFUSE_PARAM=<name> makes the
       stub refuse that one parameter and accept every other, so a test can pin
       what the adapter does when one named parameter is refused. */
    {
        const char* refused = getenv("PF_STUB_REFUSE_PARAM");
        if (refused != NULL && refused[0] != '\0' && parameter_name != NULL
            && strcmp(refused, parameter_name) == 0)
        {
            return PF_STUB_ERROR;
        }
    }

    /* THE RECORDING SURFACE. With PF_CUOPT_STUB_PARAM_FILE set, every parameter
       the adapter hands over is appended to that file as one <name>=<value>
       line, so a test can read what is set and with what value. Unset, the
       call records nothing and answers as it always has. */
    record = getenv("PF_CUOPT_STUB_PARAM_FILE");
    if (record != NULL && record[0] != '\0')
    {
        out = fopen(record, "a");
        if (out == NULL) return PF_STUB_ERROR;
        fprintf(out, "%s=%s\n",
                parameter_name != NULL ? parameter_name : "",
                parameter_value != NULL ? parameter_value : "");
        fclose(out);
    }
    return PF_STUB_SUCCESS;
}

/* THE STARTING POINT'S SETTERS answer as the parameters do: PF_STUB_REFUSE_PARAM=initial_primal_solution or
   initial_dual_solution makes that one refuse, and with PF_CUOPT_STUB_PARAM_FILE set each array handed over is
   appended as one line, <name>=<size>:<first value>,<last value>, so a test can read that a point is given, and
   which. The values are not used: this stub's answers stay the hand-stated ones. */
static int32_t pf_stub_take_start(void* settings, const char* name, const double* values, int32_t size)
{
    const char* refused = getenv("PF_STUB_REFUSE_PARAM");
    const char* record = getenv("PF_CUOPT_STUB_PARAM_FILE");
    FILE* out;
    if (settings == NULL || values == NULL || size <= 0) return PF_STUB_ERROR;
    if (refused != NULL && strcmp(refused, name) == 0) return PF_STUB_ERROR;
    if (record != NULL && record[0] != '\0')
    {
        out = fopen(record, "a");
        if (out == NULL) return PF_STUB_ERROR;
        fprintf(out, "%s=%d:%.17g,%.17g\n", name, (int)size, values[0], values[size - 1]);
        fclose(out);
    }
    return PF_STUB_SUCCESS;
}

int32_t cuOptSetInitialPrimalSolution(void* settings, const double* values, int32_t size)
{
    return pf_stub_take_start(settings, "initial_primal_solution", values, size);
}

int32_t cuOptSetInitialDualSolution(void* settings, const double* values, int32_t size)
{
    return pf_stub_take_start(settings, "initial_dual_solution", values, size);
}

/* ---------------------------------------------------------------------- */
/* solve and extraction                                                    */
/* ---------------------------------------------------------------------- */

int32_t cuOptSolve(void* problem, void* settings, void** solution_ptr)
{
    struct pf_stub_problem* p = (struct pf_stub_problem*)problem;
    struct pf_stub_solution* solution;

    (void)settings;

    if (p == NULL || solution_ptr == NULL) return PF_STUB_ERROR;

    /* THE SOLVE'S OWN RECORD. With PF_STUB_SOLVE_FILE set, every entry into
       this function appends one line to that file, so a test can tell a solve
       that is made from one that is not. */
    {
        const char* entered = getenv("PF_STUB_SOLVE_FILE");
        if (entered != NULL && entered[0] != '\0')
        {
            FILE* mark = fopen(entered, "a");
            if (mark != NULL) { fprintf(mark, "solve\n"); fclose(mark); }
        }
    }

    /* THE DEFINED ERROR for an unrecognized matrix. Returned from solve rather
       than from create, because a real cuOpt accepts any well-formed matrix and
       only the solve can fail -- keeping the failure at the same step keeps the
       adapter's error path honest. */
    if (p->shape == PF_STUB_SHAPE_UNKNOWN) return PF_STUB_ERROR;

    solution = (struct pf_stub_solution*)calloc(1U, sizeof(struct pf_stub_solution));
    if (solution == NULL) return PF_STUB_ERROR;
    solution->shape = p->shape;

    *solution_ptr = (void*)solution;
    return PF_STUB_SUCCESS;
}

void cuOptDestroySolution(void** solution_ptr)
{
    if (solution_ptr == NULL) return;
    free(*solution_ptr);
    *solution_ptr = NULL;
}

/* A GETTER THAT FAILS. PF_STUB_FAIL_GETTER=<termination|objective|primal|dual|
   reduced> makes that one getter return an error and write nothing, after a
   solve that succeeded, so a test can pin what the adapter does with a value
   it is not given. */
static int pf_stub_getter_fails(const char* which)
{
    const char* named = getenv("PF_STUB_FAIL_GETTER");
    return named != NULL && strcmp(named, which) == 0;
}

int32_t cuOptGetTerminationStatus(void* solution, int32_t* termination_status_ptr)
{
    struct pf_stub_solution* s = (struct pf_stub_solution*)solution;
    const char* force;
    if (s == NULL || termination_status_ptr == NULL) return PF_STUB_ERROR;
    if (pf_stub_getter_fails("termination")) return PF_STUB_ERROR;

    /* THE FORCED STOP. PF_STUB_FORCE_TIME_LIMIT=1 makes every recognized solve
       end at TIME_LIMIT, so a test can pin what the adapter does with a
       time-limited solve. Unset, the answer is the shape's, below. */
    force = getenv("PF_STUB_FORCE_TIME_LIMIT");
    if (force != NULL && strcmp(force, "1") == 0)
    {
        *termination_status_ptr = PF_STUB_STATUS_TIME_LIMIT;
        return PF_STUB_SUCCESS;
    }

    if (s->shape == PF_STUB_SHAPE_OPTIMAL || s->shape == PF_STUB_SHAPE_INTEGER)
        *termination_status_ptr = PF_STUB_STATUS_OPTIMAL;
    else if (s->shape == PF_STUB_SHAPE_INFEASIBLE) *termination_status_ptr = PF_STUB_STATUS_INFEASIBLE;
    else                                      *termination_status_ptr = PF_STUB_STATUS_NO_TERMINATION;

    return PF_STUB_SUCCESS;
}

int32_t cuOptGetObjectiveValue(void* solution, double* objective_value_ptr)
{
    struct pf_stub_solution* s = (struct pf_stub_solution*)solution;
    if (s == NULL || objective_value_ptr == NULL) return PF_STUB_ERROR;
    if (pf_stub_getter_fails("objective")) return PF_STUB_ERROR;
    /* The hand-stated constants for RECOGNIZED A and C. */
    *objective_value_ptr = (s->shape == PF_STUB_SHAPE_OPTIMAL) ? 6.0 : (s->shape == PF_STUB_SHAPE_INTEGER) ? 12.0 : 0.0;
    return PF_STUB_SUCCESS;
}

int32_t cuOptGetPrimalSolution(void* solution, double* solution_values)
{
    struct pf_stub_solution* s = (struct pf_stub_solution*)solution;
    if (s == NULL || solution_values == NULL) return PF_STUB_ERROR;
    if (pf_stub_getter_fails("primal")) return PF_STUB_ERROR;
    if (s->shape == PF_STUB_SHAPE_INTEGER)
    {
        solution_values[0] = 3.0;
        solution_values[1] = 2.0;
        return PF_STUB_SUCCESS;
    }
    if (s->shape != PF_STUB_SHAPE_OPTIMAL) return PF_STUB_ERROR;
    solution_values[0] = 2.25;
    solution_values[1] = 0.75;
    return PF_STUB_SUCCESS;
}

int32_t cuOptGetDualSolution(void* solution, double* dual_values)
{
    struct pf_stub_solution* s = (struct pf_stub_solution*)solution;
    if (s == NULL || dual_values == NULL) return PF_STUB_ERROR;
    if (pf_stub_getter_fails("dual")) return PF_STUB_ERROR;
    if (s->shape != PF_STUB_SHAPE_OPTIMAL) return PF_STUB_ERROR;
    dual_values[0] = 1.5;
    return PF_STUB_SUCCESS;
}

int32_t cuOptGetReducedCosts(void* solution, double* reduced_costs)
{
    struct pf_stub_solution* s = (struct pf_stub_solution*)solution;
    if (s == NULL || reduced_costs == NULL) return PF_STUB_ERROR;
    if (pf_stub_getter_fails("reduced")) return PF_STUB_ERROR;
    if (s->shape != PF_STUB_SHAPE_OPTIMAL) return PF_STUB_ERROR;
    reduced_costs[0] = 0.5;
    reduced_costs[1] = 0.5;
    return PF_STUB_SUCCESS;
}

/*
 * DELIBERATELY ABSENT: any ray, certificate or unboundedness-direction getter.
 *
 * Their absence is not an omission -- it is the fixture reproducing the real
 * C API's shape, and it is what makes the caps().dualRays = false claim
 * testable rather than merely asserted.
 */
