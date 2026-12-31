//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_EngineCapabilityFacts.h -- THE capability facts the CODEC has to know,
// stated exactly once so the codec side and the engine side cannot disagree.
//
// Read pf_CuOptProbe.h first: this header is the same shape of
// answer to a different question, and it exists for the same measured reason.
//
// THE QUESTION.
//
// The codec refuses, AT VALIDATION, a resource subproblem bound to an
// engine that cannot produce a dual ray unless the binding's solver.guarantee
// names a ray-capable fallback. That refusal has to be decided in
// pf_ProblemInput.cpp -- the codec -- because that is where submit refuses.
//
// THE CONSTRAINT:
//
//     $ grep -n "target_link_libraries(pf_problem_input" CMakeLists.txt
//     18:target_link_libraries(pf_problem_input PUBLIC Threads::Threads)
//
// The codec links Threads and nothing else, and pf_App -- where submit actually
// refuses -- links the codec and NOT the engine layer. So the codec cannot ask
// pf_SolverEngineRegistry::create("cuopt")->caps().dualRays: the registry is not
// there, and dragging COIN-OR and HiGHS into pf_ProblemInputTests to answer a
// boolean would be a far larger dependency than the answer is worth.
//
// THE ANSWER, and why it is not a second source of truth.
//
// The obvious wrong move is a copy of the caps table in the codec. Two tables
// that agree today and drift later is exactly the failure a single definition
// prevents -- and it is worse here than it looks, because the two tables would
// disagree SILENTLY: validation would accept a binding the runtime then could
// not certify, or refuse one it could.
//
// So this header is not a copy. It is THE definition. Every pf_Engine_*::caps()
// in this tree sets its dualRays bit BY CALLING THE FUNCTION BELOW, so there is
// literally one place the answer is written down and the engine side and the
// codec side are reading the same bytes rather than two agreeing constants.
// pf_SolverEngine_Tests asserts the agreement anyway -- the assertion is cheap,
// and it is what catches an engine added later that hardcodes its own bit
// instead of asking.
//
// HEADER-ONLY, and with no include beyond <string>, for the same reason
// pf_CuOptProbe.h is: it has to be compilable inside pf_problem_input, which
// links nothing. One inline definition is shared program-wide by the linker.
//
// WHAT THIS HEADER IS NOT. It is not a general capability registry and must not
// become one. Exactly one capability is stated here, because exactly one
// capability is consulted by a codec-side refusal. A bit no refusal reads would
// be a claim about the engines that no test proves -- the rule pf_SolverEngine.h
// states about its own interface, applied to this file.

#ifndef PF_ENGINE_CAPABILITY_FACTS_H
#define PF_ENGINE_CAPABILITY_FACTS_H

#include <string>

/**
 * Whether the named engine can produce a DUAL RAY -- a Farkas infeasibility
 * certificate -- for an LP it proved primal infeasible.
 *
 * THE VALUES, and the evidence for each:
 *
 *   clp       TRUE   OsiClpSolverInterface::getDualRays(), read by
 *                    pf_FarkasRayFromSolver(). The path every Benders
 *                    feasibility cut in this tree has ever been built from.
 *   highs     TRUE   MEASURED by its math gate: the 2x2 of
 *                    docs/design/benders_cut_algebra.md reproduced the Farkas
 *                    ray (1,1,1) exactly, under both presolve settings, and
 *                    the cut is cross-checked against Clp coefficient by
 *                    coefficient.
 *   cbc       FALSE  A branch-and-bound tree proves infeasibility by
 *                    exhaustion, not by a certificate over the original rows.
 *   symphony  FALSE  The same, and it is a MIP engine besides.
 *   cuopt     FALSE  The documented cuOpt C API exposes NO certificate getter
 *                    of any kind -- no getDualRay, no Farkas getter, no
 *                    unboundedness direction (docs/design/engine_cuopt.md s5).
 *                    This is the value that makes the refusal necessary.
 *
 * ANY OTHER NAME IS FALSE, including "dip" and "custom" and every misspelling.
 * The default is the SAFE direction on purpose: an unknown engine that is
 * treated as ray-capable would be accepted at a resource child and then fail at
 * run time with no certificate, which is precisely the outcome the refusal
 * exists to move forward to submit. An unknown engine treated as ray-incapable
 * is refused, and a refusal that names the capability is a diagnosable
 * five-minute correction.
 *
 * The name is the registry spelling -- lowercase, exactly as
 * pf_ProblemInput::toString() emits it and pf_SolverEngineRegistry::create()
 * consumes it.
 */
inline bool pf_EngineNameSupportsDualRays(const std::string& engineName)
{
    return engineName == "clp" || engineName == "highs";
}

#endif   // PF_ENGINE_CAPABILITY_FACTS_H
