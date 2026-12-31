//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// A MINIMAL DECLARATION SUBSET FOR THE NVIDIA cuOpt C API.
//
// PROVENANCE, AND IT IS THE FIRST THING TO READ.
//
// This header is HAND-DERIVED from the published cuOpt C API documentation.
// It is NOT copied from, and does not reproduce, any NVIDIA header text: it
// carries declaration signatures and nothing else -- no NVIDIA prose, no
// NVIDIA comments, no doc blocks. cuOpt itself is Apache-2.0 licensed, and
// this build takes NO build-time dependency on it of any kind. Nothing here is
// #include-d from an NVIDIA installation, nothing here is linked, and the
// entire surface is reached at RUN TIME through dlsym() by pf_CuOptProbe.
// A machine with no cuOpt and no GPU compiles and links this build unchanged;
// that is the property the whole adapter is arranged around.
//
// THESE DECLARATIONS ARE UNVERIFIED AGAINST A REAL INSTALLATION.
//
// Stated plainly because it is the single most important caveat here, and
// because a reader is entitled to know which claims are proven and which are
// not. These declarations are written with no cuOpt library
// at hand. What IS proven is the LOADER, the status mapping and both
// refusal branches -- against tests/tools/cuopt_stub, which implements exactly
// the surface below. What is NOT proven is that these names and signatures
// match the shipping cuopt_c.h. A wrong name shows up as the probe outcome
// `symbol_mismatch:<name>`, which is a NAMED, non-fatal refusal rather than a
// crash or a wrong answer -- the probe is designed so that a mistake in this
// file degrades to a refusal that says which symbol is missing.
//
// THE VERIFICATION PROCEDURE is in docs/design/engine_cuopt.md section 3:
// install cuOpt, diff this subset against the installed cuopt_c.h name by name
// and signature by signature, correct any difference HERE, and re-run the
// gated smoke lane. Until that has been done on a machine with a GPU, treat
// every signature below as a claim about the documentation and not about the
// library.
//
// WHY A SUBSET AND NOT A BINDING. Only what an inventoried call site needs is
// declared, which is the same rule pf_SolverEngine.h states for the seam
// itself: a declaration here is a claim that some code path calls it. cuOpt's
// routing solver, its batch and self-hosted modes and its callback machinery
// are all absent, deliberately. Of its mixed-integer surface only what the
// integer solve calls is declared: the variable types a problem is created
// with and the question whether the library holds the problem as
// mixed-integer (cuOptIsMIP). Its gap, bound and incumbent-callback functions
// are absent: the product reads the engine's point and judges it itself.

#ifndef PF_CUOPT_C_DECLS_H
#define PF_CUOPT_C_DECLS_H

#include <cstdint>

//---------------------------------------------------------------------------
// GROUP A -- the documented cuOpt C API.
//
// Every name in this group is spelled EXACTLY as the cuOpt C API documentation
// spells it. Where this file is wrong, it is wrong about a documented name,
// and the probe reports that name.
//---------------------------------------------------------------------------

// Opaque handles. cuOpt's C API hands back pointers it owns; this build never
// dereferences one and never allocates one itself.
typedef void* pf_cuOptOptimizationProblem;
typedef void* pf_cuOptSolverSettings;
typedef void* pf_cuOptSolution;

// Return codes. CUOPT_SUCCESS is the only one this adapter treats as "the call
// worked"; every other value maps to a refusal that carries the integer.
enum
{
    PF_CUOPT_SUCCESS = 0
};

// Termination statuses, as the documentation enumerates them. The mapping onto
// pf_EngineStatus is a TOTAL function in pf_Engine_CuOpt.cpp -- an unrecognized
// value maps to Unknown rather than being assumed optimal, which is the same
// discipline the HiGHS status table follows.
enum
{
    PF_CUOPT_TERMINATION_STATUS_NO_TERMINATION   = 0,
    PF_CUOPT_TERMINATION_STATUS_OPTIMAL          = 1,
    PF_CUOPT_TERMINATION_STATUS_INFEASIBLE       = 2,
    PF_CUOPT_TERMINATION_STATUS_UNBOUNDED        = 3,
    PF_CUOPT_TERMINATION_STATUS_ITERATION_LIMIT  = 4,
    PF_CUOPT_TERMINATION_STATUS_TIME_LIMIT       = 5,
    PF_CUOPT_TERMINATION_STATUS_NUMERICAL_ERROR  = 6,
    PF_CUOPT_TERMINATION_STATUS_PRIMAL_FEASIBLE  = 7,
    PF_CUOPT_TERMINATION_STATUS_FEASIBLE_FOUND   = 8
};

// Row senses and objective sense, as the documentation spells them.
enum
{
    PF_CUOPT_LESS_THAN    = 'L',
    PF_CUOPT_GREATER_THAN = 'G',
    PF_CUOPT_EQUAL        = 'E'
};

enum
{
    PF_CUOPT_MINIMIZE = 1,
    PF_CUOPT_MAXIMIZE = -1
};

// Variable types, as the documentation spells them: one per column, handed to
// cuOptCreateProblem. A column the caller marks integer goes over as INTEGER
// on the integer solve; every column goes over as CONTINUOUS on an LP solve.
enum
{
    PF_CUOPT_CONTINUOUS = 'C',
    PF_CUOPT_INTEGER    = 'I'
};

extern "C"
{

// -- version query ------------------------------------------------------
// The handshake the probe performs first: a library that loads but cannot
// report a version is not a cuOpt this adapter understands.
typedef int32_t (*pf_cuOptGetVersion_fn)(int32_t* major, int32_t* minor, int32_t* patch);

// -- problem construction from the canonical matrix arrays --------------
//
// The COLUMN-MAJOR / ROW-MAJOR question is settled by the argument names in
// the documentation: the constraint matrix arrives in COMPRESSED SPARSE ROW
// form -- one offset per row plus a trailing total, then column indices and
// coefficients. That is the orientation pf_Engine_CuOpt builds from the
// caller's OsiSolverInterface, which stores its own copy row-wise.
typedef int32_t (*pf_cuOptCreateProblem_fn)(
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
    pf_cuOptOptimizationProblem* problem_ptr);

// The MPS path the documentation offers. Declared because the verification
// procedure uses it -- reading a known MPS and comparing the objective is the
// cheapest way to confirm this whole subset against a real installation --
// and NOT because any runtime path takes it.
typedef int32_t (*pf_cuOptReadProblem_fn)(
    const char* filename,
    pf_cuOptOptimizationProblem* problem_ptr);

typedef void (*pf_cuOptDestroyProblem_fn)(pf_cuOptOptimizationProblem* problem_ptr);

typedef int32_t (*pf_cuOptGetNumVariables_fn)(
    pf_cuOptOptimizationProblem problem, int32_t* num_variables_ptr);

typedef int32_t (*pf_cuOptGetNumConstraints_fn)(
    pf_cuOptOptimizationProblem problem, int32_t* num_constraints_ptr);

// -- solver settings -----------------------------------------------------
typedef int32_t (*pf_cuOptCreateSolverSettings_fn)(pf_cuOptSolverSettings* settings_ptr);

typedef void (*pf_cuOptDestroySolverSettings_fn)(pf_cuOptSolverSettings* settings_ptr);

typedef int32_t (*pf_cuOptSetParameter_fn)(
    pf_cuOptSolverSettings settings, const char* parameter_name, const char* parameter_value);

// -- LP solve ------------------------------------------------------------
typedef int32_t (*pf_cuOptSolve_fn)(
    pf_cuOptOptimizationProblem problem,
    pf_cuOptSolverSettings      settings,
    pf_cuOptSolution*           solution_ptr);

typedef void (*pf_cuOptDestroySolution_fn)(pf_cuOptSolution* solution_ptr);

// -- extraction ----------------------------------------------------------
//
// Note what is ABSENT and stays absent: there is no ray, certificate or
// unboundedness-direction getter in this group, because the documented C API
// exposes none. That absence is why pf_Engine_CuOpt reports
// caps().dualRays = FALSE, and it is a capability statement rather than an
// oversight -- see pf_Engine_CuOpt.h and docs/design/engine_cuopt.md s5.
typedef int32_t (*pf_cuOptGetTerminationStatus_fn)(
    pf_cuOptSolution solution, int32_t* termination_status_ptr);

typedef int32_t (*pf_cuOptGetObjectiveValue_fn)(
    pf_cuOptSolution solution, double* objective_value_ptr);

typedef int32_t (*pf_cuOptGetPrimalSolution_fn)(pf_cuOptSolution solution, double* solution_values);

typedef int32_t (*pf_cuOptGetDualSolution_fn)(pf_cuOptSolution solution, double* dual_values);

typedef int32_t (*pf_cuOptGetReducedCosts_fn)(pf_cuOptSolution solution, double* reduced_costs);

// -- PDLP warm start -----------------------------------------------------
//
// Declared because the documentation describes PDLP warm-start setters and
// because caps().warmStartPrimal / warmStartDual must be answerable from
// something. They are OPTIONAL to the probe: their absence lowers the two
// warm-start capabilities to false and does NOT produce symbol_mismatch,
// because an installation without them is a working cuOpt that simply cannot
// warm start. Every symbol above is REQUIRED and its absence is fatal to the
// probe. That split is the whole reason this group is separate.
typedef int32_t (*pf_cuOptSetInitialPrimalSolution_fn)(
    pf_cuOptSolverSettings settings, const double* initial_primal_solution, int32_t size);

typedef int32_t (*pf_cuOptSetInitialDualSolution_fn)(
    pf_cuOptSolverSettings settings, const double* initial_dual_solution, int32_t size);

// -- the integer interface -------------------------------------------------
//
// OPTIONAL to the probe, as the warm-start setters are: an installation
// without it still solves LPs, and its absence lowers the probe's
// integerInterface capability instead of producing symbol_mismatch. The
// integer solve asks it of the problem it built, before the solve, whether
// the library holds that problem as mixed-integer; where it is absent the
// integer solve is refused by name. *is_mip_ptr is nonzero for a
// mixed-integer problem.
typedef int32_t (*pf_cuOptIsMIP_fn)(pf_cuOptOptimizationProblem problem, int32_t* is_mip_ptr);

//---------------------------------------------------------------------------
// GROUP B -- NOT cuOpt. The CUDA Runtime API, and it is labelled so that no
// reader mistakes it for part of the subset above.
//
// The documented cuOpt C API exposes no device-count or device-availability
// query, so "is there actually a GPU here" cannot be answered from GROUP A.
// It is answered instead by cudaGetDeviceCount(), which is the CUDA Runtime
// API's own documented spelling and which is reachable from the same dlopen
// handle because a real libcuopt links the CUDA runtime.
//
// It is looked up with dlsym on the ALREADY-OPEN handle and then, failing
// that, in the global namespace -- never by dlopen-ing a CUDA library of our
// own, which would be a second dependency in all but name. If it cannot be
// found at all the probe does NOT invent an answer: it reports no_gpu, which
// is the conservative direction, and says which lookup failed.
//---------------------------------------------------------------------------
typedef int32_t (*pf_cudaGetDeviceCount_fn)(int32_t* count);

} // extern "C"

#endif // PF_CUOPT_C_DECLS_H
