//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_ProblemGraph_Builder.h"

// The probe's outcome string is appended to the cuopt and gpu
// refusal notes so the message names WHICH failure it is. Header-only.
#include "pf_CuOptProbe.h"

#include "pf_Command.h"
#include "pf_Commands.h"
#include "pf_DataCollection_Module.h"
#include "pf_FailurePolicy.h"
#include "pf_Graph.h"

#include <cstdio>
#include "pf_PhysicalNode_Module.h"
#include "pf_ReadinessTable.h"
#include "pf_ReplyDeadline.h"
#include "pf_ResourceDrive.h"
#include "pf_Rmp_Module.h"
#include "pf_Subprob_Module.h"

// The staging text rules: stubSourceOf() and declaredVariableNames() live
// in one unit (pf_ZimplStaging) that this file and the OverallProblem
// listener both reach, so there is one implementation of what the
// listener does at runtime.
#include "pf_ZimplStaging.h"

#include <algorithm>
#include <limits>
#include <set>
#include <sstream>
#include <utility>

namespace
{

pf_Error makeBuildError(
    const char* code,
    std::string message,
    const std::string& pointer = {})
{
    pf_Error error;
    error.severity = pf_ErrorSeverity::Error;
    error.category = pf_ErrorCategory::Validation;
    error.code = code ? code : pf_ErrorCodes::MappingFailed;
    error.message = std::move(message);
    if (!pointer.empty()) error.context.details["pointer"] = pointer;
    return error;
}

pf_Status fail(
    pf_ProblemInput_Report& report,
    const std::string& pointer,
    const std::string& diagnosticCode,
    const std::string& message)
{
    report.error(pointer, diagnosticCode, message);
    return pf_Status::failure(makeBuildError(pf_ErrorCodes::MappingFailed, message, pointer));
}

bool isMasterRole(pf_ServiceRole role) noexcept
{
    return role == pf_ServiceRole::PriceMaster || role == pf_ServiceRole::ResourceMaster;
}

//---------------------------------------------------------------------------
// The mid interface-closure rule.
//
// A mid's inner model at RUNTIME is the union of two things: the parent's
// generated stub for the mid's block, which declares the interface columns the
// parent will price, and the mid's own decomposition over its children. The
// reconciliation ruling resolves that union by AUTHORING CONVENTION rather
// than by runtime splicing: the mid's MASTER-HALF source is self-contained
// with respect to its interface variables -- it declares them itself -- and
// the runtime therefore compiles exactly what the distribution hands it.
//
// A convention that nothing checks is a convention that will be broken, and
// the way it breaks is silent until pricing time: the parent sends reduced
// costs keyed by names the mid's compiled model does not declare, and the mid
// answers with a column for a different question. The rule below is the
// validation-time half of the two-layer defence. The injection-time half is
// buildInjectedObjective()'s structured error for a wire name with no inner
// column, which catches the same disagreement at INDEX level once real
// artifacts exist.
//
// WHAT CAN BE CHECKED HERE, AND WHAT CANNOT. At build time no model has been
// compiled: there is no .tbl, so there are no full names like PICK$1048$m1 --
// those are Zimpl's product of a declaration and an index set, and the index
// sets are read from data files at compile time in the services. What exists
// is SOURCE. So the namespace this rule compares is the set of DECLARED
// VARIABLE BASE NAMES, which is exactly the granularity at which the authoring
// convention is stated ("the mid's master half declares the interface
// variables") and exactly the granularity at which it is broken in practice
// (a renamed or forgotten declaration). An index-set divergence under a shared
// base name survives to the injection-time check, and the memo says so.
//---------------------------------------------------------------------------

// stubSourceOf() AND declaredVariableNames() LIVE IN pf_ZimplStaging.
//
// The OverallProblem listener calls the same unit, so the interface-closure
// rule below is computed from the same bytes the runtime will actually
// stage. A restatement here would be a second implementation of the
// generator's convention, and one input would get two behaviours: on an
// unmatched #@begin_constraints the listener abandons the whole
// distribution, where a copy could silently break. The unmatched-begin case
// is resolved by REPORTING rather than by choosing: the unit returns a
// status, the listener abandons, and this file carries on with what it has
// and lets the codec's marker rules report -- which is what
// pf_ZimplStaging::stubSourceOf()'s composition preserves.
//
// topology.mid_interface_unresolved stays silent on the valid pf003m and
// pf005x fixtures.

std::string bareFileName(const std::string& path)
{
    const std::size_t separator = path.find_last_of("/\\");
    return separator == std::string::npos ? path : path.substr(separator + 1U);
}

std::string parentPath(const std::string& path)
{
    const std::size_t separator = path.find_last_of("/\\");
    return separator == std::string::npos ? std::string() : path.substr(0U, separator + 1U);
}

std::string idsAsLines(const std::vector<std::uint64_t>& ids)
{
    std::ostringstream output;
    for (std::size_t index = 0U; index < ids.size(); ++index)
    {
        if (index != 0U) output << '\n';
        output << ids[index];
    }
    return output.str();
}

std::uint64_t claimId(
    const pf_ProblemDefinition& problem,
    const std::string& kind,
    const std::string& element,
    std::set<std::uint64_t>& used)
{
    std::uint64_t id = pf_ProblemInput::stableId(problem.problemId, kind, element);
    while (used.find(id) != used.end())
    {
        id = id == std::numeric_limits<std::uint64_t>::max() ? 1U : id + 1U;
    }
    used.insert(id);
    return id;
}

void addCommonAttributes(
    pf_Rmp_Module& module,
    const pf_ProblemDefinition& problem,
    const pf_ProblemNodeSpec& node,
    const pf_ProblemServiceBindingSpec& service)
{
    module.addAttribute("pf.problem_id", problem.problemId);
    module.addAttribute("pf.problem_revision", std::to_string(problem.revision));
    module.addAttribute("pf.logical_node_id", node.id);
    module.addAttribute("pf.node_role", pf_ProblemInput::toString(node.role));
    module.addAttribute("pf.node_level", std::to_string(node.level));
    module.addAttribute("pf.service_role", pf_ProblemInput::toString(service.role));
    module.addAttribute("pf.model_ref", service.modelRef);
}

void addCommonAttributes(
    pf_Subprob_Module& module,
    const pf_ProblemDefinition& problem,
    const pf_ProblemNodeSpec& node,
    const pf_ProblemServiceBindingSpec& service)
{
    module.addAttribute("pf.problem_id", problem.problemId);
    module.addAttribute("pf.problem_revision", std::to_string(problem.revision));
    module.addAttribute("pf.logical_node_id", node.id);
    module.addAttribute("pf.node_role", pf_ProblemInput::toString(node.role));
    module.addAttribute("pf.node_level", std::to_string(node.level));
    module.addAttribute("pf.service_role", pf_ProblemInput::toString(service.role));
    module.addAttribute("pf.model_ref", service.modelRef);
}

/**
 * The submission token, on EVERY module the builder makes --
 * a master's, a leaf's, a data module's -- as pf.problem_revision travels:
 * an attribute, so it reaches every service through the OverallProblem
 * service's copy of the module with no IDL change.  A graph built without a
 * token (the update's comparison graph) stamps nothing.
 */
template <typename Module>
void stampSubmission(Module& module, const pf_ProblemGraph_BuildOptions& options)
{
    if (options.submissionToken.empty()) return;
    module.addAttribute(pf_ReadinessTable::submissionAttribute(), options.submissionToken);
}

/**
 * The application's results window, on a MASTER module only,
 * by the same carrier: a master bounds its waits for a child by it
 * (pf_ReplyDeadline.h).  A graph built without one stamps nothing.
 */
void stampResultsWindow(pf_Rmp_Module& module, const pf_ProblemGraph_BuildOptions& options)
{
    if (options.resultsWaitSeconds <= 0) return;
    module.addAttribute(pf_ResultsWindowAttribute(), std::to_string(options.resultsWaitSeconds));
}

/**
 * THE MASTER-SIDE LIMITS, on the master's OWN module, because
 * the master is what waits: pf.limits.readinessSeconds, its readiness window
 * (read where the RMP manager bounds its wait for its children), and on a
 * MID's master module pf.limits.innerIterationBound, its inner bound (read
 * where the mid adopts its module, over pf.inner_iteration_bound). The
 * pricing-call ceiling, pf.limits.pricingCallCeiling, is stamped on EVERY
 * master's module, the root's and each mid's alike -- unlike the inner bound,
 * which only a mid reads -- because every master's module owns a ceiling,
 * read where the RMP manager adopts the module. Each with the source word
 * the manager names. Resolved for the master's one placed id (an instance
 * override on a master placed on several ids names none of them: the module
 * is one). A binding that resolves nothing stamps nothing, so every module
 * of a document that declares no limit is byte-identical.
 */
void stampMasterLimits(
    pf_Rmp_Module& module,
    const pf_ProblemDefinition& problem,
    const pf_ProblemNodeSpec& node,
    const pf_ProblemServiceBindingSpec& service,
    const std::vector<std::uint64_t>& serviceIds)
{
    const std::uint64_t instance = serviceIds.size() == 1U ? serviceIds.front() : 0U;
    const pf_ResolvedLimits limits = pf_ProblemInput::resolveLimits(problem, service, instance);
    if (limits.readinessSeconds.declared)
    {
        module.addAttribute(pf_ReadinessLimitAttribute(), std::to_string(limits.readinessSeconds.value));
        module.addAttribute(
            pf_ReadinessLimitSourceAttribute(), pf_ProblemInput::toString(limits.readinessSeconds.source));
    }
    if (node.role == pf_ProblemNodeRole::Mid && limits.innerIterationBound.declared)
    {
        module.addAttribute(
            pf_InnerBoundLimitAttribute(), std::to_string(limits.innerIterationBound.value));
        module.addAttribute(
            pf_InnerBoundLimitSourceAttribute(),
            pf_ProblemInput::toString(limits.innerIterationBound.source));
    }
    // A Dantzig-Wolfe MID's inner time limit,
    // on its master module beside its inner bound: its inner campaigns' DIP
    // TimeLimit, capped by its remaining budget where it reads it. A
    // resource mid's Benders loop reads none (the deep review says so).
    if (node.role == pf_ProblemNodeRole::Mid && service.role == pf_ServiceRole::PriceMaster &&
        limits.innerTimeLimitSeconds.declared)
    {
        module.addAttribute(
            pf_InnerTimeLimitAttribute(), std::to_string(limits.innerTimeLimitSeconds.value));
        module.addAttribute(
            pf_InnerTimeLimitSourceAttribute(),
            pf_ProblemInput::toString(limits.innerTimeLimitSeconds.source));
    }
    // EVERY master's pricing-call ceiling, the root's and each mid's: the
    // manager replaces its module's default with it at the adoption.
    if (limits.pricingCallCeiling.declared)
    {
        module.addAttribute(
            pf_PricingCeilingAttribute(), std::to_string(limits.pricingCallCeiling.value));
        module.addAttribute(
            pf_PricingCeilingSourceAttribute(),
            pf_ProblemInput::toString(limits.pricingCallCeiling.source));
    }
}

/**
 * THE LEAF'S OWN LIMIT -- the limit stamped on a
 * LEAF's module, because the leaf is what reads it: its engine stops at
 * pf.limits.engineTimeLimitSeconds (with its source word), stamped as
 * pf.solver.engine is and read beside it. A remote price leaf, and
 * a remote RESOURCE leaf, whose recourse solve reads
 * it the same way: a local leaf is priced in its parent's process, and a
 * mid's sub-half runs no engine. Resolved for the leaf's
 * one placed id; a leaf placed on several ids carries the binding's (or the
 * template's) value under the bare name and each instance override under
 * pf.limits.<id>.engineTimeLimitSeconds, which that id's service reads first.
 * A binding that resolves none stamps nothing.
 */
void stampLeafLimits(
    pf_Subprob_Module& module,
    const pf_ProblemDefinition& problem,
    const pf_ProblemNodeSpec& node,
    const pf_ProblemServiceBindingSpec& service,
    const std::vector<std::uint64_t>& serviceIds)
{
    if ((service.role != pf_ServiceRole::PriceSubproblem && service.role != pf_ServiceRole::ResourceSubproblem) ||
        node.role == pf_ProblemNodeRole::Mid || service.placement.mode == pf_PlacementSpec::Mode::Local)
    {
        return;
    }
    const std::uint64_t instance = serviceIds.size() == 1U ? serviceIds.front() : 0U;
    const pf_ResolvedLimits limits = pf_ProblemInput::resolveLimits(problem, service, instance);
    if (limits.engineTimeLimitSeconds.declared)
    {
        module.addAttribute(pf_EngineTimeLimitAttribute(), std::to_string(limits.engineTimeLimitSeconds.value));
        module.addAttribute(
            pf_EngineTimeLimitSourceAttribute(), pf_ProblemInput::toString(limits.engineTimeLimitSeconds.source));
    }
    if (serviceIds.size() <= 1U) return;
    for (const std::uint64_t id : serviceIds)
    {
        const pf_ResolvedLimit engine = pf_ProblemInput::resolveLimits(problem, service, id).engineTimeLimitSeconds;
        if (!engine.declared || engine.source != pf_LimitSource::Instance) continue;
        module.addAttribute(pf_EngineTimeLimitAttribute(id), std::to_string(engine.value));
        module.addAttribute(pf_EngineTimeLimitSourceAttribute(id), pf_ProblemInput::toString(engine.source));
    }
}

void addCommonAttributes(
    pf_DataCollection_Module& module,
    const pf_ProblemDefinition& problem,
    const pf_ProblemNodeSpec& node,
    const pf_ProblemServiceBindingSpec& service,
    const pf_ProblemDataSpec& data)
{
    module.addAttribute("pf.problem_id", problem.problemId);
    module.addAttribute("pf.problem_revision", std::to_string(problem.revision));
    module.addAttribute("pf.logical_node_id", node.id);
    module.addAttribute("pf.service_role", pf_ProblemInput::toString(service.role));
    module.addAttribute("pf.data_ref", data.id);
    module.addAttribute("pf.data_format", data.format);
    module.addAttribute("pf.data_distribution", pf_ProblemInput::toString(data.distribution));
}

// Defined below, next to the compatibility flag it sets.
void addRuntimeNote(pf_ProblemGraph& output, const std::string& note);

/**
 * Stamp the solver selection onto a role module, and note what the runtime
 * cannot execute.
 *
 * The attributes are the projection of D2 onto the legacy graph: the module
 * types have no solver field, so the selection travels as pf.solver.* the same
 * way pf.node_role and pf.service_role already do. Opaque engine options become
 * one attribute each under pf.solver.opt.<key>; a non-string value is stamped
 * as its compact JSON so nothing is silently dropped on the way through.
 *
 * The note is the ratchet in its ADDING direction. The services link SYMPHONY,
 * DIP, CLP, and CBC and run on the CPU; anything else is a valid definition
 * that this runtime declines at submit rather than mis-executing.
 */
/**
 * Stamp the LOCALITY of a role module.
 *
 * ONE ATTRIBUTE, and it is stamped only when the binding is local, so a
 * remote binding's module carries no locality attribute at all. That is the
 * same absent-emits-nothing rule the
 * guarantee block above follows and the same rule that keeps the master's
 * compile request byte-identical whether a child is local or remote.
 *
 * pf.solve_location IS THE MARK, and it is the mark the rest of LR consumes:
 * step 2's staging walk reads it into NodeView.solveLocal, the plan copies it
 * to pf_StagingUnit.solveLocal, and the executor diverts on it to deliver the
 * child's compile unit to the parent's RMP_MODULE instead of publishing a
 * SUBPROB_MODULE. It travels beside pf.solver.engine because it is the same
 * kind of fact -- a projection of the binding onto a module type that has no
 * field for it -- and it reaches the services through the same wholesale
 * attribute copy in pf_OpService_OverallProblem_Listener.
 *
 * Stamped on the CHILD's module and on nothing else. Nothing on the master
 * changes at build time, which is what makes pf_StagingParity's master
 * request.txt byte-identical across a child's locality.
 */
template <typename Module>
void stampLocality(
    Module& module,
    const pf_ProblemServiceBindingSpec& service)
{
    if (service.placement.mode != pf_PlacementSpec::Mode::Local) return;
    module.addAttribute("pf.solve_location", "local");
}

template <typename Module>
void stampSolver(
    Module& module,
    const pf_ProblemServiceBindingSpec& service,
    pf_ProblemGraph& output)
{
    module.addAttribute("pf.solver.kind", pf_ProblemInput::toString(service.solver.kind));
    module.addAttribute("pf.solver.engine", pf_ProblemInput::toString(service.solver.engine));

    // THE GUARANTEE TRAVELS THE SAME WAY THE ENGINE DOES.
    //
    // solver.guarantee EXECUTES, so the runtime
    // has to be able to read it, and the module types have no guarantee field
    // any more than they have a solver field -- so it is projected onto
    // pf.solver.* exactly as the engine selection already is, and reaches the
    // services through the same wholesale attribute copy in
    // pf_OpService_OverallProblem_Listener.
    //
    // EMITTED ONLY WHEN PRESENT. An absent guarantee stamps NO attribute, so a
    // binding that asks for nothing carries nothing. That is
    // the same rule canonical emission follows.
    if (service.solver.guarantee.present)
    {
        module.addAttribute(
            "pf.solver.guarantee.requirement", service.solver.guarantee.requirement);
        module.addAttribute(
            "pf.solver.guarantee.on_uncertified.action",
            service.solver.guarantee.onUncertifiedAction);
        if (service.solver.guarantee.hasFallbackEngine)
        {
            module.addAttribute(
                "pf.solver.guarantee.on_uncertified.engine",
                pf_ProblemInput::toString(service.solver.guarantee.fallbackEngine));
        }

        // THE CERTIFICATION MODE, AND ONLY THE MODE.
        //
        // The child's whole part in the policy is a SUPPRESSION: under any mode
        // but 'always' it stops taking the inline certification initiative
        // and lets the master's ledger decide, and it stamps its own proof
        // token on the reply. Neither needs the rate or the seed -- THE DRAW IS
        // MASTER-SIDE (plan D5/M3), because the master is what holds the
        // ledger, and a child that drew its own sample could skip a
        // certification the master had already decided to demand. So the rate
        // and the seed go to the MASTER module in the boundary loop below, and
        // the child receives the one field it acts on. Sending it more would be
        // sending it the means to disagree.
        //
        // 'always' STAMPS NOTHING, and that is the same rule as absence rather
        // than an exception to it. Mode 'always' is accepted on the grounds
        // that it is semantically identical to the block being absent, and
        // its identity is pinned in canonical BYTES -- so a document carrying
        // 'always' and a document carrying nothing canonicalize alike and must
        // therefore RUN alike. Stamping an attribute here would make the
        // runtime behave differently from the canonical document that
        // represents it.
        if (service.solver.guarantee.certification.present &&
            service.solver.guarantee.certification.mode != "always")
        {
            module.addAttribute(
                "pf.solver.guarantee.certification.mode",
                service.solver.guarantee.certification.mode);
        }
    }
    if (service.solver.options.isObject())
    {
        for (const auto& item : service.solver.options.asObject())
        {
            module.addAttribute(
                "pf.solver.opt." + item.first,
                item.second.isString() ? item.second.asString() : item.second.dump(0));
        }
    }

    // BOTH NOTES ARE CONDITIONAL, AND BOTH NAME THE CAUSE.
    //
    // TWO RULES HERE, and they are deliberately separable.
    //
    // (1) The GPU test asks pf_ProblemInput::solverKindIsExecutable(), not an
    //     inline `kind == Gpu`: a probe can change the answer, so the question
    //     belongs beside the engine one, where neither can be retired and the
    //     other forgotten.
    //
    // (2) When the refused engine is cuopt, or the refused kind is gpu, the
    //     note carries the probe's outcome string. THE NOTE'S TEXT IS A CONSTANT
    //     PREFIX -- appended to, never rewritten -- so every
    //     assertion in the refusal inventory that matches on
    //     "does not execute solver engine 'cuopt'" or "does not execute GPU
    //     solvers" matches byte for byte. What is added is the one fact
    //     an operator actually needs: WHICH of lib_missing,
    //     symbol_mismatch:<name> or no_gpu it is. A refusal that says only
    //     "not available" makes a missing driver and a typo'd symbol name look
    //     identical.
    if (!pf_ProblemInput::solverEngineIsExecutable(service.solver.engine))
    {
        std::string note =
            std::string("The current runtime does not execute solver engine '") +
                pf_ProblemInput::toString(service.solver.engine) +
                "'; the definition is valid and refused at submit.";
        if (service.solver.engine == pf_SolverEngine::CuOpt)
        {
            note += " (cuopt probe: " + pf_CuOptProbe::outcome() + ")";
        }
        addRuntimeNote(output, note);
    }
    if (!pf_ProblemInput::solverKindIsExecutable(service.solver.kind))
    {
        std::string note =
            "The current runtime does not execute GPU solvers; the definition is valid "
            "and refused at submit.";
        note += " (cuopt probe: " + pf_CuOptProbe::outcome() + ")";
        addRuntimeNote(output, note);
    }
}

/**
 * Attach the verb set this module's ROLE calls for.
 *
 * See docs/design/generalized_verb_attachment.md section 3 for the table and
 * the citations behind it. In short, read out of the legacy demo:
 *
 *   master role      -> cmd_SETUP, cmd_SOLVE      (App.cpp, ACE_TMAIN())
 *   subproblem role  -> cmd_SETUP                 (App.cpp, ACE_TMAIN())
 *
 * A subproblem must NOT receive cmd_SOLVE on this path. Under Dantzig-Wolfe a
 * subproblem solves in RESPONSE TO PRICES; told to solve before any reduced
 * costs exist it reports state.invalid, parks in st_RUNNING_SOLVER, and then
 * rejects the genuine ev_reduced_costs_received when the prices do arrive
 * (pf_SubprobService_Solver_Manager.cpp, runSubproblemSolve() and
 * reportRejected()). Every block then goes unanswered and the submitting
 * application times out.
 *
 * cmd_SOLVE addressed to a subproblem is a different, future feature --
 * standalone local solve, ruling N2's return_local_results scaffold. This
 * table encodes the pricing-topology default only, and gains a row keyed on
 * that option when it arrives rather than being widened here.
 */
template <typename Module>
void attachCommands(
    Module& module,
    pf_ServiceRole role,
    pf_ProblemNodeRole nodeRole,
    const pf_ProblemGraph_BuildOptions& options,
    pf_ProblemGraph& output)
{
    if (!options.attachSetupAndSolveCommands) return;

    // Master roles drive their own solve; subproblem roles are driven by
    // prices. A mid-level node resolves member-by-member, because the builder
    // creates one module per service role and each passes through here under
    // its own role.
    //
    // A MID IS DRIVEN BY PRICES ON BOTH OF ITS FACES, so neither of its halves
    // carries cmd_SOLVE. The distinction the comment above draws is
    // between a node that owns a campaign and a node that answers one, and a
    // mid answers: its inner campaign exists only to price the column its
    // parent asked for. Giving its master half a cmd_SOLVE would start a
    // second, unasked-for campaign at cmd_SETUP time -- against the mid's own
    // native objective, which for a pricing purpose is the wrong objective --
    // and, because masters are published deepest-first, that campaign would
    // still be in flight when the parent's first reduced costs arrived. The
    // rule is stated here rather than enforced by a refusal at the service
    // because a refusal would surface as state.command_rejected on a perfectly
    // well-formed topology.
    //
    // AND AN UPDATE SOLVES NOTHING: pf_App --update builds with
    // attachSolveCommand = false, so a republished master is set up -- the
    // adoption the update exists for -- and is not told to start a campaign.
    const bool solvesOnCommand =
        options.attachSolveCommand && isMasterRole(role) && nodeRole != pf_ProblemNodeRole::Mid;

    auto setup = std::make_unique<pf_Command>();
    setup->setCmd(pfCmd_ns::cmd_SETUP);

    std::unique_ptr<pf_Command> solve;
    if (solvesOnCommand)
    {
        solve = std::make_unique<pf_Command>();
        solve->setCmd(pfCmd_ns::cmd_SOLVE);
    }

    // RT and CID are the results ROUTE, and they belong to a master's command
    // set rather than to any one verb in it: pf_Results_Gateway's option lookup
    // (pf_Results_Gateway.cpp, findCommandOption()) scans every command on the
    // module, and the OverallProblem service forwards module commands intact.
    // Historically they rode on the cmd_SOLVE because a master always had one.
    // A MID master does not (see solvesOnCommand above), and a mid named by
    // execution.results.returnScopes still has to be able to return an
    // envelope, so they ride on whichever command that master actually carries.
    // A subproblem role gets neither, exactly as before.
    pf_Command* const routeCarrier_ptr =
        solve ? solve.get() : (isMasterRole(role) ? setup.get() : nullptr);
    if (routeCarrier_ptr != nullptr)
    {
        if (options.returnToServiceId != 0U)
        {
            routeCarrier_ptr->addCmdOption("RT", std::to_string(options.returnToServiceId));
        }
        if (!options.correlationId.empty())
        {
            routeCarrier_ptr->addCmdOption("CID", options.correlationId);
        }
    }

    // clone(): pf_ProblemGraph owns these commands through the unique_ptrs
    // moved into output.commands below, and pf_Commands takes ownership of what
    // it is given. Handing over the raw .get() pointers would make both owners
    // free the same objects. The module gets its own copies instead.
    pf_Commands commands;
    commands.addCommand(setup->clone());
    if (solve) commands.addCommand(solve->clone());
    module.setCommands(commands);
    output.commands.push_back(std::move(setup));
    if (solve) output.commands.push_back(std::move(solve));
}

void addRuntimeNote(pf_ProblemGraph& output, const std::string& note)
{
    output.compatibleWithCurrentRuntime = false;
    if (std::find(output.runtimeCompatibilityNotes.begin(),
                  output.runtimeCompatibilityNotes.end(),
                  note) == output.runtimeCompatibilityNotes.end())
    {
        output.runtimeCompatibilityNotes.push_back(note);
    }
}

/**
 * THE RESOURCE RATCHET: the exact shape of resource-directed boundary this build
 * EXECUTES, and therefore the exact shape whose runtime notes are retired.
 *
 * This is the narrowest predicate that covers what pf004b proves, and it is
 * deliberately narrow. A note is retired by a green lane and by nothing else,
 * so every condition below names something the lane actually exercised:
 *
 *   paradigm resource_directed, binding benders
 *       The RMP manager drives pf_BendersMaster only for this pairing.
 *       Lagrangian has no implementation at all and keeps its note.
 *
 *   the CHILD is a leaf subproblem, or a mid that can certify
 *       A leaf's resource mode loads ONE recourse LP and answers from it; a
 *       mid answers an allocation with a cut built from its own converged
 *       inner campaign, and only when midCertifiesToResourceParent() holds.
 *
 *   the PARENT is a root master, the mid of the factory shape (a
 *       price-directed boundary above it, pure-feasibility recourse), or a
 *       mid that itself certifies to a Benders parent.
 *       resourceBoundaryIsExecutable() states each condition beside its test.
 *
 * A document that fails any of these keeps its runtime notes.
 */
/**
 * The DOCUMENT-LEVEL half of the pure-feasibility rule: does this resource
 * boundary's master model give the epigraph an objective cost?
 *
 * A PROXY, in the sense pf_ProblemInput's integer-recourse rule established and
 * on exactly the same terms. It reads the parent's master-half model text and
 * asks whether the epigraph symbol appears in an objective statement. That
 * catches the case an author writes DELIBERATELY, which is the case worth
 * refusing at submit; it catches nothing else, and the compiled-model check in
 * the RMP solver manager is the authoritative one.
 *
 * The epigraph symbol comes from the boundary's own coupling declarations when
 * one binds it, and otherwise from the canonical spelling the cut algebra uses
 * -- the same two routes pf_BendersMaster::setup resolves it by, in the same
 * order, so the two levels cannot disagree about WHICH column they are talking
 * about.
 */
bool recourseCostIsPromoted(
    const pf_ProblemDefinition& problem,
    const pf_ProblemBoundarySpec& boundary)
{
    std::string epigraphSymbol = pf_EpigraphSymbolOf(boundary);
    if (epigraphSymbol.empty()) epigraphSymbol = "pf_theta";

    const auto parent = problem.nodes.find(boundary.parentNodeId);
    if (parent == problem.nodes.end()) return false;

    const auto binding = parent->second.services.find(pf_ServiceRole::ResourceMaster);
    if (binding == parent->second.services.end()) return false;

    const pf_ProblemModelSpec* const model = problem.findModel(binding->second.modelRef);
    if (model == nullptr) return false;

    // A model whose text could not be resolved is not evidence of a promoted
    // cost. Answering "true" here would refuse a document for being
    // unreadable, which is a different complaint with a different remedy --
    // and the runtime check still sees the compiled model either way.
    if (model->source.resolvedContent.empty()) return false;

    return pf_ModelObjectiveMentionsEpigraph(model->source.resolvedContent, epigraphSymbol);
}

/**
 * Do the two sides of this boundary's coupling spell every
 * shared column the same way?
 *
 * ASKED ONLY OF A BOUNDARY WHOSE CHILD IS A CERTIFYING MID, and it is a
 * FAIL-CLOSED stand-in for a translation step that is not written. The LEAF
 * translates an allocation into its own vocabulary and its cut back into the
 * master's (pf_SubprobService_Solver_Manager's translateAllocationToChildNames
 * / translateCutToMasterNames, from the boundary's coupling_master_names /
 * coupling_child_names). A MID has no such pair yet: it pins the allocation
 * onto its own master by the names the parent published. That is correct
 * exactly when the two vocabularies agree, and pf_FixVariablesByAllocation
 * refuses LOUDLY when they do not (`The allocation fixes '<name>', which this`
 * `subproblem's model does not declare`) -- so the unwritten translation can
 * never produce a wrong cut. This rule turns that loud runtime failure into a
 * document-level refusal, so no document reaches it.
 *
 * The epigraph is skipped: it names the PARENT's own recourse column and no
 * child ever pins it, which is why the stamping loop below separates it out
 * of the published allocation in the first place.
 */
bool couplingVocabulariesAgree(const pf_ProblemBoundarySpec& boundary)
{
    for (const pf_CouplingDeclaration& declaration : boundary.couplingDeclarations)
    {
        if (declaration.kind != pf_CouplingKind::Variable) continue;
        if (declaration.couplingKey == "epigraph") continue;
        if (declaration.parentSymbol != declaration.childSymbol) return false;
    }
    return true;
}

/**
 * THE DOCUMENT-KNOWABLE HALF of the admissibility
 * predicate for a MID that must answer a RESOURCE parent with a certificate:
 * Benders-over-Benders. `incoming` is the boundary PARENT -> MID.
 *
 * WHAT THIS PREDICATE DELIBERATELY DOES NOT TEST: INTEGRALITY. Continuous
 * recourse, the condition on which the whole shape's soundness rests, is a
 * property of the COMPILED model and is not knowable here -- this layer holds
 * roles, paradigms, bindings, engines and model TEXT. It is refused at the two
 * layers that can read the compiled flags, and BOTH of them read those flags
 * and never the engine name:
 *
 *   * the reviewer, `--deep`: Z44 `zimpl.integer_recourse_column` already
 *     reaches this mid's compiled model, because a mid's upward face is a
 *     resourceSubproblem role, and names its integer columns;
 *   * the runtime, AUTHORITATIVE: pf_BendersMaster::canCertify(), asked before
 *     any campaign in runMidBendersCertification(), reading the integrality
 *     the MPS stamped onto the master's own container.
 *
 * There is deliberately no THIRD integrality test written here. Two
 * implementations of "is this model continuous" can drift apart; a document
 * that cleared this layer with an integer model still cannot obtain a cut,
 * because the deepest layer refuses on flags it reads for itself.
 *
 * The mid's master binding `clp` is tested here rather than there because it is a
 * document fact, and canCertify() re-asks it anyway: only the `clp` binding
 * solves the master container IN PLACE, so only it leaves duals on the object
 * the certificate is read from.
 */
bool midCertifiesToResourceParent(
    const pf_ProblemDefinition& problem,
    const pf_ProblemBoundarySpec& incoming)
{
    const auto mid = problem.nodes.find(incoming.childNodeId);
    if (mid == problem.nodes.end()) return false;
    if (mid->second.role != pf_ProblemNodeRole::Mid) return false;

    // THE MID'S MASTER BINDS clp. The container is always Clp whatever the binding names, but only the
    // `clp` binding SOLVES it in place; cbc and highs run over a copy and
    // leave nothing on it to read. Refused on the BINDING here and on the
    // compiled flags at runtime -- never on the engine as a proxy for
    // integrality, which is the d2-ben-clp-clp trap.
    const auto binding = mid->second.services.find(pf_ServiceRole::ResourceMaster);
    if (binding == mid->second.services.end()) return false;
    if (binding->second.solver.engine != pf_SolverEngine::Clp) return false;

    // BOTH HALVES, or this is not a mid that can answer anybody. The upward
    // half is what carries the incoming boundary's coupling and what the mid
    // loop below pairs with the master half; without it nothing stamps
    // pf.mid.parent_paradigm, the RMP service never creates the resource face,
    // and an admitted document would hang waiting for a mid that cannot hear
    // its parent. Refused here rather than discovered there.
    if (mid->second.services.find(pf_ServiceRole::ResourceSubproblem)
        == mid->second.services.end())
    {
        return false;
    }

    // A CONVERGED INNER CAMPAIGN. A capped inner campaign's master objective is a BOUND on z(y-hat)
    // and not its value, so its multipliers support a relaxation. The runtime
    // says the same thing from the other side: only Optimal and Infeasible
    // certify.
    if (problem.execution.innerSolvePolicy != "converged") return false;

    // The unwritten name translation, refused at the document. See above.
    if (!couplingVocabulariesAgree(incoming)) return false;

    // THE DOWNWARD BOUNDARIES, THE EPIGRAPH'S COST AND THE PROVEN DEPTH.
    //
    // Every downward boundary is resource_directed/benders -- the mid runs
    // its own Benders cut loop, which is what produces the converged master
    // whose duals become the certificate. A price-directed downward is
    // Benders-over-DW, whose feasibility certificate needs Phase-I pricing run
    // to completion and which is not executed.
    //
    // THE EPIGRAPH'S COST, INVERTED, and this is the one rule whose SENSE flips with the
    // parent's method. Under a PRICE parent the mid's epigraph must carry NO
    // objective cost (recourseCostIsPromoted() refuses one, and Z46 says the
    // same thing over the compiled model): the parent is paying for that
    // column at ITS prices. Under a RESOURCE parent no prices arrive at all --
    // the mid's NATIVE objective IS the recourse its parent's epigraph stands
    // for -- so the epigraph must be costed, and the runtime requires the
    // coefficient be exactly 1 so that the converged master objective IS
    // z_mid(y-hat). This layer can only see the model TEXT, so it asks the
    // question the text can answer.
    //
    // THE GRANDCHILDREN ARE LEAVES. A resource chain deeper than this one is
    // sound by the same induction -- each level is the same object -- but no
    // lane has run one, and in this file a note is retired by a green lane and
    // by nothing else. Depth 3 is what is measured, so depth 3 is what is
    // retired.
    bool sawDownward = false;
    for (const auto& boundaryItem : problem.boundaries)
    {
        const pf_ProblemBoundarySpec& downward = boundaryItem.second;
        if (downward.parentNodeId != mid->first) continue;
        sawDownward = true;

        if (downward.paradigm != pf_DecompositionParadigm::ResourceDirected) return false;
        if (downward.binding != pf_DecompositionBinding::Benders) return false;

        const auto grandchild = problem.nodes.find(downward.childNodeId);
        if (grandchild == problem.nodes.end()) return false;
        if (grandchild->second.role != pf_ProblemNodeRole::Subproblem) return false;

        if (!recourseCostIsPromoted(problem, downward)) return false;
    }

    return sawDownward;
}

bool resourceBoundaryIsExecutable(
    const pf_ProblemDefinition& problem,
    const pf_ProblemBoundarySpec& boundary)
{
    if (boundary.paradigm != pf_DecompositionParadigm::ResourceDirected) return false;
    if (boundary.binding != pf_DecompositionBinding::Benders) return false;

    const auto parent = problem.nodes.find(boundary.parentNodeId);
    const auto child = problem.nodes.find(boundary.childNodeId);
    if (parent == problem.nodes.end() || child == problem.nodes.end()) return false;

    // THE CHILD IS A LEAF, OR A MID THAT CAN CERTIFY. A leaf-only rule would
    // rest on "nothing in this build relays an allocation through an
    // intermediate resource node, and the cut that came back would be derived
    // against a model the master never saw". Both halves of that sentence are
    // false for one shape and one shape only, each by its own measurement:
    //
    //   the RELAY exists -- the mid holds a content-filtered
    //   RESOURCE_ALLOCATION reader and a RESOURCE_RESPONSE writer of its own
    //   (ensureMidResourceFaces()), proven over a real wire by
    //   tests/unit/pf_MidResourceFace_Tests.cpp;
    //
    //   the CUT IS DERIVED AGAINST THE MODEL THE MASTER SAW -- it is built from
    //   the row duals of the mid's own CONVERGED master, and is therefore a
    //   valid global underestimator of the mid's whole value function, measured
    //   tight at every allocation and violating it nowhere on a grid checked
    //   against an in-process monolith (tests/unit/pf_BendersCertificate_Tests.cpp).
    //
    // This is sound only for a CONTINUOUS child
    // master. midCertifiesToResourceParent() spells the document-knowable
    // conditions; the integrality condition on which the whole thing rests is
    // refused at --deep (Z44) and, authoritatively, by canCertify() before any
    // campaign runs.
    if (child->second.role != pf_ProblemNodeRole::Subproblem &&
        !midCertifiesToResourceParent(problem, boundary))
    {
        return false;
    }

    const pf_ProblemBoundarySpec* const incoming =
        problem.parentBoundary(boundary.parentNodeId);

    if (incoming == nullptr)
    {
        // The FLAT shape: a root master over resource leaves.
        return parent->second.role == pf_ProblemNodeRole::Master;
    }

    // THE FACTORY SHAPE, ruling D12 -- the one composed shape this build
    // executes. The resource master may itself be somebody's child, but only
    // under these conditions, and each names something pf005x exercises:
    //
    //   * the node above it drives PRICE-directed decomposition. A resource
    //     boundary above a resource boundary is the nested-resource tree, and
    //     that is still refused;
    //   * the node is therefore a MID -- a subproblem to its parent and a
    //     master to its children;
    //   * the recourse is PURE FEASIBILITY. See recourseCostIsPromoted():
    //     an epigraph carrying an objective cost would fold the mid's own
    //     recourse cost into a column the parent already pays for at its own
    //     prices, at a weight no document states.
    // THE B-OVER-B SHAPE, seen from the mid's DOWNWARD side: this
    // boundary hangs off a mid whose own parent couples by Benders. It is
    // executable exactly when that mid may answer its parent at all, so the
    // question is delegated to the SAME predicate the upward boundary asks --
    // one rule, asked from both ends, which is why a document can never be
    // half-admitted with a mid that certifies upward but whose downward
    // boundaries carry a note.
    //
    // recourseCostIsPromoted() is NOT consulted here, and its absence is the
    // rule inverting rather than being dropped: midCertifiesToResourceParent()
    // requires the epigraph to BE costed for exactly this shape.
    if (incoming->paradigm == pf_DecompositionParadigm::ResourceDirected)
    {
        return parent->second.role == pf_ProblemNodeRole::Mid
            && midCertifiesToResourceParent(problem, *incoming);
    }

    if (incoming->paradigm != pf_DecompositionParadigm::PriceDirected) return false;
    if (parent->second.role != pf_ProblemNodeRole::Mid) return false;
    if (recourseCostIsPromoted(problem, boundary)) return false;

    return true;
}

/** True when EVERY downward boundary of this node is an executable one. */
bool everyDownwardResourceBoundaryIsExecutable(
    const pf_ProblemDefinition& problem,
    const std::string& nodeId)
{
    bool sawOne = false;
    for (const auto& boundaryItem : problem.boundaries)
    {
        const pf_ProblemBoundarySpec& boundary = boundaryItem.second;
        if (boundary.parentNodeId != nodeId) continue;
        sawOne = true;
        if (!resourceBoundaryIsExecutable(problem, boundary)) return false;
    }
    return sawOne;
}

/** True when this node's own parent boundary is an executable one. */
bool parentResourceBoundaryIsExecutable(
    const pf_ProblemDefinition& problem,
    const std::string& nodeId)
{
    const pf_ProblemBoundarySpec* const incoming = problem.parentBoundary(nodeId);
    return incoming != nullptr && resourceBoundaryIsExecutable(problem, *incoming);
}

} // namespace

std::string pf_EpigraphSymbolOf(const pf_ProblemBoundarySpec& boundary)
{
    for (const pf_CouplingDeclaration& declaration : boundary.couplingDeclarations)
    {
        if (declaration.kind == pf_CouplingKind::Variable && declaration.couplingKey == "epigraph")
        {
            return declaration.parentSymbol;
        }
    }
    return std::string();
}

pf_ProblemGraph::pf_ProblemGraph() = default;
pf_ProblemGraph::~pf_ProblemGraph() = default;

pf_ProblemGraph::pf_ProblemGraph(pf_ProblemGraph&& other) noexcept
{
    *this = std::move(other);
}

pf_ProblemGraph& pf_ProblemGraph::operator=(pf_ProblemGraph&& other) noexcept
{
    if (this == &other) return *this;

    // Default memberwise move assignment would destroy the destination's
    // module owners before its graph member (which is declared last).  Reset
    // the graph first because it stores raw pointers to those modules.
    clear();

    commands = std::move(other.commands);
    physicalNodes = std::move(other.physicalNodes);
    rmpModules = std::move(other.rmpModules);
    subproblemModules = std::move(other.subproblemModules);
    dataModules = std::move(other.dataModules);
    masterByServiceKey = std::move(other.masterByServiceKey);
    subproblemByServiceKey = std::move(other.subproblemByServiceKey);
    physicalNodeByServiceId = std::move(other.physicalNodeByServiceId);
    overallProblemId = other.overallProblemId;
    serializedGraph = std::move(other.serializedGraph);
    compatibleWithCurrentRuntime = other.compatibleWithCurrentRuntime;
    runtimeCompatibilityNotes = std::move(other.runtimeCompatibilityNotes);
    graph = std::move(other.graph);

    other.overallProblemId = 0U;
    other.compatibleWithCurrentRuntime = true;
    return *this;
}

void pf_ProblemGraph::clear() noexcept
{
    graph.reset();
    masterByServiceKey.clear();
    subproblemByServiceKey.clear();
    physicalNodeByServiceId.clear();
    dataModules.clear();
    subproblemModules.clear();
    rmpModules.clear();
    physicalNodes.clear();
    commands.clear();
    overallProblemId = 0U;
    serializedGraph.clear();
    compatibleWithCurrentRuntime = true;
    runtimeCompatibilityNotes.clear();
}

std::string pf_ProblemGraph_Builder::placementKey(
    const std::string& nodeId,
    pf_ServiceRole serviceRole)
{
    return nodeId + "/" + pf_ProblemInput::toString(serviceRole);
}

pf_Status pf_ProblemGraph_Builder::build(
    const pf_ProblemDefinition& problem,
    const pf_ProblemGraph_BuildOptions& options,
    pf_ProblemGraph& output,
    pf_ProblemInput_Report& report) const
{
    report.clear();
    pf_ProblemGraph candidate;
    candidate.graph = std::make_unique<pf_Graph>();

    using PlacementMap = std::map<std::string, std::vector<std::uint64_t>>;
    PlacementMap placements;
    std::set<std::uint64_t> usedIds;

    // D4: the master nodes that report results. "overall" is the root, which is
    // why the default ["overall"] leaves this set equal to {rootNodeId}.
    //
    // THE PER-MASTER RESULTS NOTE IS RETIRED HERE.
    //
    // The note "Per-master results return is not yet executed; only the
    // overall envelope is published. The extra scopes are recorded on the graph
    // and refused at submit." is false in every clause. A
    // master carrying pf.results.return_scope publishes its own envelope under
    // its own node scope, the submitting application collects every scope
    // matching its correlation id until the root's final envelope plus a
    // bounded settle window, and the results document carries them in
    // nodeResults. tests/e2e/run_nested.sh --scopes-lane proves it:
    // the same nested constellation, the same oracle of 5.0, one field changed
    // in the definition, three consecutive runs byte-identical.
    //
    // The default ["overall"] path publishes the one envelope, which the
    // plain nested lane and the pf002g sentinel prove.
    std::set<std::string> resultScopeNodes;
    for (const std::string& scope : problem.execution.results.returnScopes)
    {
        resultScopeNodes.insert(scope == "overall" ? problem.rootNodeId : scope);
    }

    for (const auto& nodeItem : problem.nodes)
    {
        const pf_ProblemNodeSpec& node = nodeItem.second;
        for (const auto& serviceItem : node.services)
        {
            const pf_ProblemServiceBindingSpec& service = serviceItem.second;
            const std::string key = placementKey(node.id, service.role);
            std::vector<std::uint64_t> ids;
            if (service.placement.mode == pf_PlacementSpec::Mode::Explicit)
            {
                ids = service.placement.explicitServiceIds;
            }
            else if (service.placement.mode == pf_PlacementSpec::Mode::Local)
            {
                // THE LOCAL ARM IS THE EXPLICIT ARM WITH ONE ID,
                // and that is the whole reason the designation is made a
                // placement kind rather than a second axis. The block id is a
                // graph vertex, not a process: it gets its own physical node
                // below exactly as a service id does, which is what makes it
                // the id findNodes(ALL_SERVICES, child) returns for this child
                // and therefore what keeps the staging walk unchanged, and it
                // joins subproblemServiceIds so the master's subprobs.data
                // lists it and the block plan assigns its rows.
                //
                // The registry is never consulted for it and no service is ever
                // waited on: a local placement always resolves, here and in
                // translatePlacements alike.
                ids.push_back(service.placement.localBlockId);
            }
            else
            {
                const auto resolved = options.resolvedPlacements.find(key);
                if (resolved != options.resolvedPlacements.end()) ids = resolved->second;
                if (ids.size() < service.placement.query.count)
                {
                    const std::string pointer = "/topology/nodes/" +
                        pf_Json::escapePointerToken(node.id) + "/services/" +
                        pf_Json::escapePointerToken(pf_ProblemInput::toString(service.role)) +
                        "/placement/query";
                    if (options.requireResolvedPlacements)
                    {
                        return fail(
                            report,
                            pointer,
                            "graph.placement_unresolved",
                            "A query placement has not been resolved to the requested number of service IDs.");
                    }
                    report.warning(
                        pointer,
                        "graph.placement_unresolved",
                        "The service module will be present but unconnected until this query placement is resolved.");
                    addRuntimeNote(candidate, "At least one query placement is unresolved.");
                    // unconnected, as the warning says: the ids resolved so far are not wired
                    ids.clear();
                }
                else if (ids.size() > service.placement.query.count)
                {
                    ids.resize(service.placement.query.count);
                }
            }

            std::set<std::uint64_t> unique;
            for (const std::uint64_t id : ids)
            {
                if (id == 0U)
                {
                    return fail(report, key, "graph.service_id_zero", "Resolved service IDs must be greater than zero.");
                }
                if (!unique.insert(id).second)
                {
                    return fail(report, key, "graph.service_id_duplicate", "A placement contains a duplicate service ID.");
                }
                usedIds.insert(id); // Reserve physical-node IDs before derived IDs.
            }

            // THE INSTANCE OVERRIDE, AGAINST THE PLACEMENT.
            // solver.limits.perServiceId.<id> overrides the binding for one of
            // the ids it is placed on; an id it is not placed on names no
            // instance, and an override that silently applies nowhere is the
            // hole the refusal closes. Checked where the document states the
            // ids itself (explicit, local): a query's ids are the registry's,
            // and a dry run stands placeholders in for them.
            // AND where the registry resolved
            // them -- a query (or spawn, or auto) placement at a LIVE build,
            // a submission or an update, both of which carry the submission
            // token: its resolved ids are its placement, and an override
            // naming none of them applies to no instance there too. Only a
            // build with no token -- a dry run on placeholder ids, a graph
            // built to be compared -- skips it.
            const bool resolvedLive = !options.submissionToken.empty() &&
                service.placement.mode != pf_PlacementSpec::Mode::Explicit &&
                service.placement.mode != pf_PlacementSpec::Mode::Local;
            if (service.solver.limits.present &&
                (service.placement.mode == pf_PlacementSpec::Mode::Explicit ||
                 service.placement.mode == pf_PlacementSpec::Mode::Local || resolvedLive))
            {
                for (const auto& instance : service.solver.limits.perServiceId)
                {
                    if (unique.count(instance.first) != 0U) continue;
                    std::string placed;
                    for (const std::uint64_t id : ids) placed += (placed.empty() ? "" : ",") + std::to_string(id);
                    return fail(
                        report,
                        "/topology/nodes/" + pf_Json::escapePointerToken(node.id) + "/services/" +
                            pf_Json::escapePointerToken(pf_ProblemInput::toString(service.role)) +
                            "/solver/limits/perServiceId/" + std::to_string(instance.first),
                        pf_ErrorCodes::LimitsServiceIdNotPlaced,
                        "solver.limits.perServiceId names service " + std::to_string(instance.first) +
                            ", and this binding is placed on " + placed + " only, so the override "
                            "would apply to no instance. Name a placed service id, or move the "
                            "limit to the binding.");
                }
            }
            placements.emplace(key, std::move(ids));
        }
    }

    // Every service ID bound to a subproblem role, in ascending order. A
    // per-service-ID data collection carries this whole list: the OverallProblem
    // listener narrows it to the recipient's own ID when it publishes to each
    // subproblem service, while the RMP needs the unnarrowed list because its
    // model indexes its coupling constraints by subproblem ID.
    std::vector<std::uint64_t> subproblemServiceIds;
    {
        std::set<std::uint64_t> unique;
        for (const auto& nodeItem : problem.nodes)
        {
            for (const auto& serviceItem : nodeItem.second.services)
            {
                if (isMasterRole(serviceItem.first)) continue;
                const auto bound = placements.find(
                    placementKey(nodeItem.second.id, serviceItem.first));
                if (bound == placements.end()) continue;
                unique.insert(bound->second.begin(), bound->second.end());
            }
        }
        subproblemServiceIds.assign(unique.begin(), unique.end());
    }

    // One physical graph node per globally unique service ID.
    for (const std::uint64_t serviceId : usedIds)
    {
        auto physical = std::make_unique<pf_PhysicalNode_Module>();
        physical->setId(serviceId);
        physical->setRecipient(serviceId);
        physical->setVersion(problem.version);
        physical->addAttribute("pf.service_id", std::to_string(serviceId));
        physical->addAttribute("pf.problem_id", problem.problemId);
        if (candidate.graph->add(physical.get()) != 0)
        {
            return fail(
                report,
                "/topology",
                "graph.duplicate_id",
                "A physical service ID collides with an existing graph module ID.");
        }
        candidate.physicalNodeByServiceId.emplace(serviceId, physical.get());
        candidate.physicalNodes.push_back(std::move(physical));
    }

    // Create one legacy module for each explicit service role at each logical node.
    for (const auto& nodeItem : problem.nodes)
    {
        const pf_ProblemNodeSpec& node = nodeItem.second;
        for (const auto& serviceItem : node.services)
        {
            const pf_ProblemServiceBindingSpec& service = serviceItem.second;
            const std::string key = placementKey(node.id, service.role);
            const pf_ProblemModelSpec* model = problem.findModel(service.modelRef);
            if (!model)
            {
                return fail(report, key, "graph.model_missing", "A service model reference could not be resolved.");
            }

            if (isMasterRole(service.role))
            {
                auto module = std::make_unique<pf_Rmp_Module>();
                module->setId(claimId(problem, "service_module", key, usedIds));
                module->setVersion(problem.version);
                module->setRmpSourceCode(model->source.resolvedContent);
                if (model->source.kind == pf_SourceKind::File)
                {
                    // Bare name, matching the subproblem path below: the RMP
                    // service std::remove()s this path and reopens it for
                    // writing in its own working directory, so a resolved
                    // absolute path would have it overwrite the author's source.
                    module->setRmpSourceCodeFile(bareFileName(model->source.file));
                }
                else
                {
                    // An INLINE master has no file name to take, and the name
                    // is not decoration: the PLAN reads it back as the compile
                    // unit's entry name (pf_StagingPlan_Graph.cpp,
                    // buildStagingInput()) and the real RMP manager derives its
                    // own entryFileName from the same accessor
                    // (pf_RmpService_Solver_Manager::setupRmp()), so before
                    // this default an all-inline master would reach the compiler
                    // with an EMPTY entry name and be rejected before Zimpl
                    // ran. Pf.zpl is the name every fixture and every lane
                    // already installs its root model under, and the RMP
                    // service hardcodes that basename for its Pf.tbl/Pf.mps
                    // outputs, so it is the only name an inline master can
                    // carry.
                    module->setRmpSourceCodeFile("Pf.zpl");
                }
                addCommonAttributes(*module, problem, node, service);
                stampSubmission(*module, options);
                stampResultsWindow(*module, options);
                stampSolver(*module, service, candidate);
                stampMasterLimits(*module, problem, node, service, placements[key]);
                if (resultScopeNodes.find(node.id) != resultScopeNodes.end())
                {
                    // This master is named by execution.results.returnScopes
                    // (directly, or as the root standing behind "overall"), so
                    // it is one of the modules whose cmd_SOLVE carries the RT
                    // and CID that route a results envelope back.
                    module->addAttribute("pf.results.return_scope", "true");
                }
                if (node.id == problem.rootNodeId && problem.execution.maxIterations > 0U)
                {
                    // execution.maxIterations is the OUTER cap:
                    // the root master's pricing rounds per node on a price
                    // root, its Benders rounds on a resource root. The RMP
                    // manager reads it on both paths. Root only -- a mid's
                    // inner campaign is governed by innerSolvePolicy -- and
                    // only when positive, because 0 sets no cap and a document
                    // without the key carries no such attribute.
                    module->addAttribute(
                        "pf.execution.max_iterations",
                        std::to_string(problem.execution.maxIterations));
                }
                if (problem.execution.timeLimitSeconds > 0.0 &&
                    (node.id == problem.rootNodeId ||
                     (node.role == pf_ProblemNodeRole::Mid && service.role == pf_ServiceRole::PriceMaster)))
                {
                    // execution.timeLimitSeconds, by the same rule
                    // and read at the same two manager sites. Seventeen
                    // significant digits so the value round-trips: a constant
                    // six-decimal rendering would turn 1e-7 into "0.000000",
                    // which the manager's reader takes for unlimited.
                    // On every Dantzig-Wolfe
                    // MID's master too, the same key, because the mid reads
                    // it: its inner campaigns' time cap is never more than
                    // the document's limit less its campaign's elapsed time
                    // (pf_ComposeInnerTimeCap()). A resource mid's Benders
                    // loop reads none and gets none. An update of the value
                    // therefore republishes the root and every such mid
                    // (executionStampsOf(), reason execution_changed).
                    std::ostringstream limit;
                    limit.precision(17);
                    limit << problem.execution.timeLimitSeconds;
                    module->addAttribute("pf.execution.time_limit_seconds", limit.str());
                }
                if (service.role == pf_ServiceRole::ResourceMaster)
                {
                    // The ATTRIBUTE stays whatever the ratchet says. It is a
                    // true statement about the graph type -- there really is no
                    // resource-master module class, and the runtime really does
                    // project onto pf_Rmp_Module -- and the RMP manager reads it
                    // to know what it is. Only the NOTE is retired, and only for
                    // the shape pf004b proved, because a note is a refusal and
                    // an attribute is a description.
                    module->addAttribute("pf.runtime_projection", "resource_master_as_rmp_module");
                    if (!everyDownwardResourceBoundaryIsExecutable(problem, node.id))
                    {
                        addRuntimeNote(candidate, "The current graph type has no resource-master module; it is projected onto pf_Rmp_Module.");
                    }
                }
                attachCommands(*module, service.role, node.role, options, candidate);
                if (candidate.graph->add(module.get()) != 0)
                {
                    return fail(report, key, "graph.duplicate_id", "A master module ID could not be inserted into the graph.");
                }
                for (const std::uint64_t serviceId : placements[key])
                {
                    candidate.graph->connect(module.get(), candidate.physicalNodeByServiceId.at(serviceId));
                }
                candidate.masterByServiceKey.emplace(key, module.get());
                candidate.rmpModules.push_back(std::move(module));
            }
            else
            {
                auto module = std::make_unique<pf_Subprob_Module>();
                module->setId(claimId(problem, "service_module", key, usedIds));
                module->setVersion(problem.version);
                module->setSubprobSourceCode(model->source.resolvedContent);
                if (model->source.kind == pf_SourceKind::File)
                {
                    module->setSubprobSourceCodeFile(bareFileName(model->source.file));
                }
                else
                {
                    // The child's source-code file name is the name the
                    // MASTER receives its template under -- pf_StagingPlan.cpp
                    // sets templateFile.fileName from it -- so it is the name a
                    // master's `include` line has to match (Z11/Z12).  An
                    // inline child takes its MODEL ID, exactly as an inline
                    // data resource takes data->id + ".data" a few lines below,
                    // so a master includes an inline child BY MODEL ID.  The
                    // child's OWN compile entry name is minted by the plan as
                    // <serviceId>.zpl (Z50) and is not affected by this.
                    module->setSubprobSourceCodeFile(model->id + ".zpl");
                }
                addCommonAttributes(*module, problem, node, service);
                stampSubmission(*module, options);
                stampSolver(*module, service, candidate);
                // The child's module and no other: a local
                // placement is legal only on a leaf price subproblem
                // (placement.local_role_invalid), so the master branch above
                // has no local case to stamp.
                stampLocality(*module, service);
                stampLeafLimits(*module, problem, node, service, placements[key]);
                if (service.role == pf_ServiceRole::ResourceSubproblem)
                {
                    module->addAttribute("pf.runtime_projection", "resource_subproblem_as_subprob_module");
                    if (!parentResourceBoundaryIsExecutable(problem, node.id))
                    {
                        addRuntimeNote(candidate, "The current graph type has no resource-subproblem module; it is projected onto pf_Subprob_Module.");
                    }
                }
                attachCommands(*module, service.role, node.role, options, candidate);
                if (candidate.graph->add(module.get()) != 0)
                {
                    return fail(report, key, "graph.duplicate_id", "A subproblem module ID could not be inserted into the graph.");
                }
                for (const std::uint64_t serviceId : placements[key])
                {
                    candidate.graph->connect(module.get(), candidate.physicalNodeByServiceId.at(serviceId));
                }
                candidate.subproblemByServiceKey.emplace(key, module.get());
                candidate.subproblemModules.push_back(std::move(module));
            }

            // Attach service-scoped data to the just-created role module.
            for (const std::string& dataRef : service.dataRefs)
            {
                const pf_ProblemDataSpec* data = problem.findData(dataRef);
                if (!data)
                {
                    return fail(report, key, "graph.data_missing", "A service data reference could not be resolved.");
                }
                auto dataModule = std::make_unique<pf_DataCollection_Module>();
                const std::string dataElement = key + "/" + dataRef;
                dataModule->setId(claimId(problem, "data_module", dataElement, usedIds));
                dataModule->setVersion(problem.version);
                dataModule->setFileName(data->source.kind == pf_SourceKind::File
                    ? bareFileName(data->source.file)
                    : data->id + ".data");
                dataModule->setFilePath(data->source.kind == pf_SourceKind::File
                    ? parentPath(data->source.resolvedPath.empty() ? data->source.file : data->source.resolvedPath)
                    : std::string());
                if (data->distribution == pf_DataDistribution::PerServiceId)
                {
                    dataModule->setServiceIdsModule(true);
                    dataModule->setData(idsAsLines(subproblemServiceIds));
                }
                else
                {
                    dataModule->setServiceIdsModule(false);
                    dataModule->setData(data->source.resolvedContent);
                }
                addCommonAttributes(*dataModule, problem, node, service, *data);
                stampSubmission(*dataModule, options);
                if (candidate.graph->add(dataModule.get()) != 0)
                {
                    return fail(report, dataElement, "graph.duplicate_id", "A data module ID could not be inserted into the graph.");
                }
                if (isMasterRole(service.role))
                {
                    candidate.graph->connect(candidate.masterByServiceKey.at(key), dataModule.get());
                }
                else
                {
                    candidate.graph->connect(candidate.subproblemByServiceKey.at(key), dataModule.get());
                }
                candidate.dataModules.push_back(std::move(dataModule));
            }
        }
    }

    // Each nested boundary maps to one existing RMP -> subproblem graph edge.
    for (const auto& boundaryItem : problem.boundaries)
    {
        const pf_ProblemBoundarySpec& boundary = boundaryItem.second;
        const pf_ServiceRole masterRole = pf_ProblemInput::masterRoleFor(boundary.paradigm);
        const pf_ServiceRole subproblemRole = pf_ProblemInput::subproblemRoleFor(boundary.paradigm);
        const std::string masterKey = placementKey(boundary.parentNodeId, masterRole);
        const std::string subproblemKey = placementKey(boundary.childNodeId, subproblemRole);
        const auto master = candidate.masterByServiceKey.find(masterKey);
        const auto subproblem = candidate.subproblemByServiceKey.find(subproblemKey);
        if (master == candidate.masterByServiceKey.end() ||
            subproblem == candidate.subproblemByServiceKey.end())
        {
            return fail(
                report,
                "/topology/boundaries/" + pf_Json::escapePointerToken(boundary.id),
                "graph.boundary_module_missing",
                "A boundary's required master or subproblem service module was not built.");
        }
        candidate.graph->connect(master->second, subproblem->second);
        subproblem->second->setRmpId(master->second->getId());
        const auto& parentIds = placements[masterKey];
        if (parentIds.size() == 1U) subproblem->second->setRmpServiceId(parentIds.front());

        const std::string prefix = "pf.boundary." + boundary.id + ".";
        master->second->addAttribute(prefix + "paradigm", pf_ProblemInput::toString(boundary.paradigm));
        master->second->addAttribute(prefix + "binding", pf_ProblemInput::toString(boundary.binding));
        master->second->addAttribute(prefix + "child_node", boundary.childNodeId);
        subproblem->second->addAttribute(prefix + "paradigm", pf_ProblemInput::toString(boundary.paradigm));
        subproblem->second->addAttribute(prefix + "binding", pf_ProblemInput::toString(boundary.binding));
        subproblem->second->addAttribute(prefix + "parent_node", boundary.parentNodeId);

        // THE SPECULATION MIRROR.
        //
        // THE GUARANTEE'S MECHANISM, APPLIED TO A BLOCK WHOSE READER IS THE
        // PARENT. stampSolver() projects solver.guarantee onto pf.solver.* on
        // the module whose OWN service reads it, and that is the whole shape
        // reused here -- a pf.solver.* attribute, stamped by this builder,
        // carried by the wholesale attribute copy in
        // pf_OpService_OverallProblem_Listener, read back out of
        // getAttributes() at the service that needs it.
        //
        // ONE THING IS DIFFERENT, AND IT IS WHY THE STAMP IS HERE RATHER THAN
        // IN stampSolver(). A speculative farm is declared on the CHILD's
        // priceSubproblem binding and is EXECUTED BY THE PARENT: the K
        // exchanges are issued by pf_DecompApp::solveRelaxedAll() on the price
        // master, because SUBPROB_SOLUTION carries one column per reply and
        // Messenger.idl is byte-frozen for every live struct
        // (speculative_farming.md s4). The master
        // holds only its children's IDs -- it never receives their modules --
        // so a stamp on the child module would reach the one service that does
        // not need it. stampSolver() sees exactly one module per call and
        // cannot reach the parent; this loop is the only place in the builder
        // where the master module and the child's binding are both in scope.
        //
        // KEYED BY SUBPROB SERVICE ID, which is the id the master already
        // holds for each block (pf_Rmp_Module::m_AssociatedBlocksSubprobs) and
        // the id the fixture's pinned draws are computed from -- 10058 and
        // 10048 in pfe006. The subprob MODULE id is a hash of the placement
        // key and is not the number any oracle names.
        //
        // EMITTED ONLY WHEN PRESENT, exactly as the guarantee is: a binding
        // that asks for no farm carries no attribute.
        if (boundary.paradigm == pf_DecompositionParadigm::PriceDirected)
        {
            const auto farmNode = problem.nodes.find(boundary.childNodeId);
            if (farmNode != problem.nodes.end())
            {
                const auto farmService = farmNode->second.services.find(subproblemRole);
                if (farmService != farmNode->second.services.end() &&
                    farmService->second.solver.speculation.present)
                {
                    const pf_SolverSpeculation& farm =
                        farmService->second.solver.speculation;

                    // 17 significant digits: the master multiplies every
                    // published coefficient by (1 + epsilon*u), so an epsilon
                    // that did not survive the trip as the same double would
                    // make the runtime farm a different vector from the one the
                    // document states and the fixture predicts.
                    std::ostringstream epsilonText;
                    epsilonText.precision(17);
                    epsilonText << farm.epsilon;

                    for (const std::uint64_t farmServiceId : placements[subproblemKey])
                    {
                        const std::string farmPrefix =
                            "pf.solver.speculation." + std::to_string(farmServiceId) + ".";
                        master->second->addAttribute(
                            farmPrefix + "columns", std::to_string(farm.columns));
                        master->second->addAttribute(
                            farmPrefix + "epsilon", epsilonText.str());
                        master->second->addAttribute(
                            farmPrefix + "seed", std::to_string(farm.seed));
                        // The engine the CHILD is bound to. The master stamps
                        // it into the farm record and nothing else reads it:
                        // SUBPROB_SOLUTION carries no engine field and the IDL
                        // is frozen, so this is the only honest way for the
                        // master's stamp to name the engine that produced the
                        // candidates. The child's own pf_LogEngineSolve record
                        // remains the runtime evidence of what actually solved.
                        master->second->addAttribute(
                            farmPrefix + "engine",
                            pf_ProblemInput::toString(farmService->second.solver.engine));
                    }
                }
            }
        }

        // THE CERTIFICATION POLICY MIRROR.
        //
        // The SAME SITE and the SAME REASONING as the speculation mirror
        // directly above, for the same structural reason: the policy is
        // DECLARED on the child's priceSubproblem binding and is EXECUTED BY
        // THE PARENT. The master is what adjudicates each block's k = 1 reply
        // against alpha, what keeps the proof-debt ledger, what DRAWS the
        // sample, what issues the certify rider, and what performs the
        // candidate-terminal interception -- so the rate and the seed have to
        // reach the master module, which stampSolver() cannot reach because it
        // sees exactly one module per call. This loop is the only place where
        // the master module and the child's binding are both in scope.
        //
        // The child gets the MODE alone, in stampSolver() above. The split is
        // deliberate and is stated there: the child suppresses, the master
        // decides.
        //
        // KEYED BY SUBPROB SERVICE ID, exactly as the farm group is, and for
        // the same two reasons: it is the id the master already holds per block
        // and it is the id pf_CertificationDraw's stream is defined over --
        // 10058 and 10048 in pfe006, which are the numbers the fixture's pinned
        // draws are computed from.
        //
        // EMITTED ONLY WHEN THE BINDING CARRIES THE BLOCK, and never for
        // 'always' -- the identity canonical bytes pin, restated in
        // stampSolver() above.
        if (boundary.paradigm == pf_DecompositionParadigm::PriceDirected)
        {
            const auto policyNode = problem.nodes.find(boundary.childNodeId);
            if (policyNode != problem.nodes.end())
            {
                const auto policyService = policyNode->second.services.find(subproblemRole);
                if (policyService != policyNode->second.services.end() &&
                    policyService->second.solver.guarantee.certification.present &&
                    policyService->second.solver.guarantee.certification.mode != "always")
                {
                    const pf_SolverCertification& policy =
                        policyService->second.solver.guarantee.certification;

                    // 17 significant digits, for the reason the farm's epsilon
                    // carries them: the master compares a draw against this
                    // number, so a rate that did not survive the trip as the
                    // SAME double would sample a different set of claims from
                    // the one the document states and the fixture predicts.
                    std::ostringstream rateText;
                    rateText.precision(17);
                    rateText << policy.sampleRate;

                    for (const std::uint64_t policyServiceId : placements[subproblemKey])
                    {
                        const std::string policyPrefix =
                            "pf.solver.guarantee.certification." +
                            std::to_string(policyServiceId) + ".";
                        master->second->addAttribute(policyPrefix + "mode", policy.mode);
                        if (policy.hasSampleRate)
                        {
                            master->second->addAttribute(
                                policyPrefix + "sampleRate", rateText.str());
                        }
                        master->second->addAttribute(
                            policyPrefix + "seed", std::to_string(policy.seed));

                        // THE RIDER TIMEOUT, STAMPED UNDER
                        // THE SAME PREFIX AND INSIDE THE SAME GUARD.
                        //
                        // NO EMISSION CONDITION OF ITS OWN. The pairing
                        // rule (docs/design/rider_timeouts.md s2.1) refuses a
                        // riderTimeout beside mode 'always' and refuses one in
                        // a certification that states no mode at all, so a
                        // document carrying the block ALWAYS has mode
                        // terminal_only or sampled -- which is exactly the case
                        // in which the guard above ALREADY fires. This branch
                        // therefore adds fields to an emission that already
                        // happens and can never cause one.
                        //
                        // MASTER-SIDE, like the rate and the seed and for the
                        // same structural reason: the rider is ISSUED and
                        // WAITED ON by the master (speculative_farming.md
                        // s5.3.1), so its deadline is a fact the master acts
                        // on. The child receives nothing new -- stampSolver()
                        // above still stamps the mode and only the mode.
                        //
                        // 17 significant digits on the deadline, for the reason
                        // the rate above carries them: a deadline that did not
                        // survive the trip as the SAME double would be a
                        // different deadline from the one the document states.
                        //
                        // pfReadCertPolicies() parses these three back into
                        // pfCertPolicy, and the master's rider detector acts
                        // on them.
                        if (policy.hasRiderTimeout)
                        {
                            std::ostringstream deadlineText;
                            deadlineText.precision(17);
                            deadlineText << policy.riderDeadlineSeconds;
                            master->second->addAttribute(
                                policyPrefix + "riderDeadlineSeconds", deadlineText.str());
                            master->second->addAttribute(
                                policyPrefix + "riderRetries",
                                std::to_string(policy.riderRetries));
                            master->second->addAttribute(
                                policyPrefix + "riderOnExhaustion", policy.riderOnExhaustion);
                        }
                    }
                }
            }
        }

        // THE REPLY LIMIT MIRROR, the rider deadline's shape:
        // DECLARED on the child's binding (or its model, or per instance),
        // WAITED ON by the parent -- so it is stamped on the PARENT's module
        // per child service id, pf.limits.<id>.replyTimeoutSeconds with its
        // source word, and read where the parent's reply wait reads
        // PF_SUBPROB_REPLY_TIMEOUT_SECONDS. Price-directed and resource-directed
        // children alike (the price reply wait and the Benders response wait read
        // the same stamp), never a LOCAL child, which is
        // priced in the parent's own process and waited on by nobody. Nothing
        // is stamped for a child that resolves no limit. A remote
        // price child that declares NO reply limit but a time limit of its
        // own -- a leaf's engineTimeLimitSeconds, a Dantzig-Wolfe mid's
        // innerTimeLimitSeconds (on its master binding, the same placed id) --
        // has that limit mirrored as pf.limits.<id>.childTimeLimitSeconds, and
        // the parent waits it plus one margin (limit_source=derived). Declared
        // beats derived, so a child stamps one or the other, never both.
        // A remote RESOURCE leaf's engine limit is
        // mirrored the same way -- the Benders response wait reads it through
        // pf_ComposeReplyLimit() as the price waits do. A resource mid's
        // Benders loop declares no time limit of its own, so it mirrors none.
        if (boundary.paradigm == pf_DecompositionParadigm::PriceDirected ||
            boundary.paradigm == pf_DecompositionParadigm::ResourceDirected)
        {
            const auto limitNode = problem.nodes.find(boundary.childNodeId);
            if (limitNode != problem.nodes.end())
            {
                const auto limitService = limitNode->second.services.find(subproblemRole);
                if (limitService != limitNode->second.services.end() &&
                    limitService->second.placement.mode != pf_PlacementSpec::Mode::Local)
                {
                    for (const std::uint64_t limitServiceId : placements[subproblemKey])
                    {
                        const pf_ResolvedLimits limits =
                            pf_ProblemInput::resolveLimits(problem, limitService->second, limitServiceId);
                        if (!limits.replyTimeoutSeconds.declared)
                        {
                            pf_ResolvedLimit childLimit = limits.engineTimeLimitSeconds;
                            if (limitNode->second.role == pf_ProblemNodeRole::Mid)
                            {
                                if (boundary.paradigm != pf_DecompositionParadigm::PriceDirected) continue;
                                const auto midMaster = limitNode->second.services.find(pf_ServiceRole::PriceMaster);
                                childLimit = midMaster == limitNode->second.services.end()
                                    ? pf_ResolvedLimit()
                                    : pf_ProblemInput::resolveLimits(problem, midMaster->second, limitServiceId)
                                          .innerTimeLimitSeconds;
                            }
                            if (!childLimit.declared) continue;
                            master->second->addAttribute(
                                pf_ChildTimeLimitAttribute(limitServiceId), std::to_string(childLimit.value));
                            master->second->addAttribute(
                                pf_ChildTimeLimitSourceAttribute(limitServiceId),
                                pf_ProblemInput::toString(childLimit.source));
                            continue;
                        }
                        master->second->addAttribute(
                            pf_ReplyLimitAttribute(limitServiceId),
                            std::to_string(limits.replyTimeoutSeconds.value));
                        master->second->addAttribute(
                            pf_ReplyLimitSourceAttribute(limitServiceId),
                            pf_ProblemInput::toString(limits.replyTimeoutSeconds.source));
                    }
                }
            }
        }

        if (boundary.paradigm == pf_DecompositionParadigm::ResourceDirected)
        {
            // THE PURE-FEASIBILITY REFUSAL, at the document level.
            //
            // A REFUSAL and not a note, on the note/refusal distinction: a note says
            // "this runtime cannot yet execute a valid document", and a refusal
            // says "this document asks for something unsound". This is the
            // second kind. The composition prices a column at the PARENT's
            // prices; an epigraph carrying an objective cost would add the
            // mid's own recourse cost to that same number at a weight no
            // document states, and the result would be reported as a priced
            // column rather than as a mixture.
            //
            // Scoped to the COMPOSED shape only. A FLAT resource master solves
            // its own model's objective and its epigraph cost is exactly what
            // it should be paying -- pf004b's epigraph carries a real recourse
            // cost and must keep doing so.
            const pf_ProblemBoundarySpec* const above =
                problem.parentBoundary(boundary.parentNodeId);
            if (above != nullptr &&
                above->paradigm == pf_DecompositionParadigm::PriceDirected &&
                recourseCostIsPromoted(problem, boundary))
            {
                return fail(
                    report,
                    "/topology/boundaries/" + pf_Json::escapePointerToken(boundary.id),
                    "boundary.recourse_cost_not_supported",
                    pf_RecourseCostPromotionRefusalText());
            }

            // The coupling reaches the RUNTIME, and it is stamped only on
            // a resource boundary.
            //
            // The scoping is deliberate rather than tidy. Every price document
            // serializes its graph into the distribution, and the e2e lanes
            // compare that distribution; stamping these attributes on a
            // price boundary too would move bytes on the proven path for no
            // runtime purpose. A price boundary discovers its coupling by
            // authoring convention and has never needed them.
            //
            // BOTH vocabularies travel, because the two processes name the
            // same variable differently. The master publishes an allocation in
            // ITS OWN names, the child pins columns in ITS OWN names, and the
            // cut has to come back in the master's names or it would install a
            // row over columns the master does not carry. The child is the one
            // place that holds both halves of the pair, so the child is where
            // the translation happens -- and it can only do it if the pair is
            // carried here.
            std::string masterNames;
            std::string childNames;
            std::string epigraphSymbol;
            for (const pf_CouplingDeclaration& declaration : boundary.couplingDeclarations)
            {
                if (declaration.kind != pf_CouplingKind::Variable) continue;

                // The epigraph is a binding, not a shared column: it names the
                // master's own recourse variable and no child pins it. It is
                // separated here so it can never be published inside an
                // allocation, which would pin the master's epigraph in a child
                // model that does not declare it.
                if (declaration.couplingKey == "epigraph")
                {
                    continue;
                }
                // SEPARATED BY '|', NEVER BY A COMMA. pf_GraphMap serializes the
                // distributed graph as a CSV whose entries are split on ',' and
                // whose two tokens are split on whitespace, so a comma (or a
                // space) inside an attribute VALUE terminates the entry and the
                // loader fails mid-module. Measured, not assumed: the first
                // pf004b run aborted the OverallProblem service with
                // "The state is st_MOD_SUB, but firstToken = y2".
                if (!masterNames.empty()) { masterNames += "|"; childNames += "|"; }
                masterNames += declaration.parentSymbol;
                childNames  += declaration.childSymbol;
            }

            epigraphSymbol = pf_EpigraphSymbolOf(boundary);

            const std::string couplingModeText =
                (boundary.couplingMode == pf_CouplingDiscoveryMode::SideDeclaration)
                    ? "side_declaration" : "authoring_convention";

            master->second->addAttribute(prefix + "coupling_mode", couplingModeText);
            master->second->addAttribute(prefix + "coupling_master_names", masterNames);
            subproblem->second->addAttribute(prefix + "coupling_mode", couplingModeText);
            subproblem->second->addAttribute(prefix + "coupling_master_names", masterNames);
            subproblem->second->addAttribute(prefix + "coupling_child_names", childNames);
            if (!epigraphSymbol.empty())
            {
                master->second->addAttribute(prefix + "epigraph_symbol", epigraphSymbol);
            }

            // Which service actually holds this child. The master addresses a
            // RESOURCE_ALLOCATION by (subprobId, subprobServiceId), and its own
            // associated-subproblem list is keyed by service without saying
            // which boundary -- and therefore which coupling subset -- a
            // service belongs to. One boundary may name several placements, so
            // this is a list.
            std::string childServiceIds;
            const std::vector<std::uint64_t>& childIds = placements[subproblemKey];
            for (std::size_t index = 0U; index < childIds.size(); ++index)
            {
                if (index != 0U) childServiceIds += "|";
                childServiceIds += std::to_string(childIds[index]);
            }
            master->second->addAttribute(prefix + "child_service_ids", childServiceIds);
            master->second->addAttribute(
                prefix + "child_subprob_id", std::to_string(subproblem->second->getId()));

            // THE RESOURCE NOTE IS RETIRED for the flat shape only.
            //
            // The note's sentence is false for
            // exactly one shape: a resource_directed/benders boundary from a
            // root master to a leaf subproblem. The RMP manager drives
            // pf_BendersMaster for it, the subproblem service answers its
            // allocations with cuts, and tests/e2e/run_resource.sh reaches the
            // independently solved oracle of 40 with both cut families firing.
            //
            // Every other resource shape keeps the note, and
            // resourceBoundaryIsExecutable() is where "every other" is spelled
            // out. See docs/design/benders_binding.md for the guarantee table.
            if (!resourceBoundaryIsExecutable(problem, boundary))
            {
                addRuntimeNote(candidate, "The current OverallProblem listener implements only price-directed RMP/subproblem execution.");
            }
        }
        if (boundary.binding != pf_DecompositionBinding::DantzigWolfe &&
            !resourceBoundaryIsExecutable(problem, boundary))
        {
            // Benders on the flat shape is executed, so this refusal no
            // longer applies to it. LAGRANGIAN still has no implementation
            // anywhere and still refuses -- which C4 checks, and which is the
            // control that proves this retirement is about the binding that is
            // built rather than about non-Dantzig-Wolfe bindings in general.
            addRuntimeNote(candidate, "The current OverallProblem listener does not execute this boundary binding.");
        }
    }

    // A mid node is one service that is a master to its children and a
    // subproblem to its parent. The rulings that govern it, and what is and is
    // not built yet, are recorded in docs/design/mid_node_runtime.md. Both
    // halves are still built as
    // distinct role modules -- the graph type has one module class per role --
    // but they are bound together here, and the v1 rule below is what makes
    // the pairing meaningful at runtime: the two halves must live in the same
    // service process, because that process holds the single inner model that
    // the master half prices over and the subproblem half reports on.
    for (const auto& nodeItem : problem.nodes)
    {
        const pf_ProblemNodeSpec& node = nodeItem.second;
        if (node.role != pf_ProblemNodeRole::Mid) continue;

        // NO RUNTIME NOTE IS ADDED HERE FOR A MID.
        //
        // The mid-node runtime executes: the RMP service creates the REDUCED_COSTS
        // reader and SUBPROB_SOLUTION writer when its module carries
        // pf.mid.is_subprob, runs a second pf_SolverStateMachine on the frozen
        // CSV's Subprob table, and answers each pricing request with a column
        // from a real inner Dantzig-Wolfe campaign over its own children.
        //
        // The evidence is tests/e2e/run_nested.sh: a five-node nested
        // constellation that reaches the independently solved oracle of 5.0,
        // three consecutive runs byte-identical. A note is retired by a green
        // lane, never by a code reading.
        const pf_ProblemBoundarySpec* incoming = problem.parentBoundary(node.id);
        if (!incoming) continue;

        // SUBSTITUTE IS INVALID WHEN THE CHILD IS A MID --
        // DESIGNED, STATED IN CODE (pf_PolicyIsValidForMidChild), AND NOT
        // ENFORCED HERE. THE REFUSAL IS BLOCKED, AND THIS IS WHY.
        //
        // The RUNTIME half is enforced -- the stamp below this
        // loop (pf.children.mids) makes every mid child resolve Abort -- and
        // no document option reaches the policy table, so a validator
        // refusal here would refuse a word the runtime does not read.
        //
        // THIS IS THE RIGHT PLACE FOR IT: this loop is the first pass at which
        // "the child of this boundary is a MID" is a fact rather than a guess.
        // The document's own validator (pf_ProblemInput.cpp,
        // boundary.substitute_invalid_for_resource) sees a boundary's PARADIGM,
        // which is written on the boundary; whether the child is a mid or a
        // leaf is a property of the TOPOLOGY, and node.role is resolved to Mid
        // right here. The refusal would be nine lines: read
        // incoming->options["onMissingSubproblem"], and if it names
        // "substitute" anywhere (the tail matters -- "retry:3:then=substitute"
        // is a request for Substitute that takes three rounds to arrive at),
        // fail() at /topology/boundaries/<id> with
        // "problem.mid_child_substitute_policy" and
        // pf_MidSubstituteRefusalText().
        //
        // IT IS NOT WIRED BECAUSE THE DESIGN MEMO'S PREMISE FOR IT IS FALSE.
        // The memo states: "No fixture in the tree names substitute on a mid
        // child (it is the unnamed default today), so no golden document
        // changes." MEASURED, ONE DOES -- tests/fixtures/pf005x/
        // Pf_005x.problem.json:163, boundary plant_to_line_m, whose child
        // line_m is a mid (price subproblem to the plant, resource master over
        // the robots). Wiring the refusal exits pf_App with 4 on that document
        // and takes pf_StagingParity, pf_StagingRedump and pf_MonolithOracle
        // red with it, plus the pf005x mixed lanes.
        //
        // AND THE FIXTURE ARGUES THE OPPOSITE CASE, in its own note on the very
        // next line: "onMissingSubproblem is substitute deliberately: it is
        // legal on a price boundary, it is what pf005x-degrade exercises when M
        // aborts, and Sub_01.zpl's replication row is what makes it sound."
        // Whether a replication row in the stub really does make substitution
        // sound for THAT mid, or whether the fixture should move to abort and
        // the degrade lane be re-authored, is a question about the rule rather
        // than about this code, and it is open. Enforcing it here would
        // be answering it by deleting the other side.

        const pf_ServiceRole incomingRole = pf_ProblemInput::subproblemRoleFor(incoming->paradigm);
        const std::string incomingKey = placementKey(node.id, incomingRole);
        const auto incomingModule = candidate.subproblemByServiceKey.find(incomingKey);
        if (incomingModule == candidate.subproblemByServiceKey.end()) continue;

        // Order is not significant to the rule -- "the same set of services" --
        // so both sides are compared as sets rather than as authored sequences.
        const std::vector<std::uint64_t>& subHalfIds = placements[incomingKey];
        const std::set<std::uint64_t> subHalfPlacement(subHalfIds.begin(), subHalfIds.end());

        for (const auto& serviceItem : node.services)
        {
            if (!isMasterRole(serviceItem.first)) continue;
            const std::string masterKey = placementKey(node.id, serviceItem.first);
            const auto master = candidate.masterByServiceKey.find(masterKey);
            if (master == candidate.masterByServiceKey.end()) continue;

            const std::vector<std::uint64_t>& masterHalfIds = placements[masterKey];
            const std::set<std::uint64_t> masterHalfPlacement(
                masterHalfIds.begin(), masterHalfIds.end());

            if (subHalfPlacement != masterHalfPlacement)
            {
                return fail(
                    report,
                    "/topology/nodes/" + pf_Json::escapePointerToken(node.id),
                    "graph.mid_placement_mismatch",
                    "A mid node's subproblem half and master half are placed on "
                    "different services. In v1 a mid is one service that is both: "
                    "the master half prices over an inner model that the subproblem "
                    "half must report on, and that model exists in exactly one "
                    "process. Place both halves of this node on the same service.");
            }

            // THE INTERFACE-CLOSURE RULE. See the helpers at the top of
            // this file for the ruling this enforces and for what "namespace"
            // means at build time.
            //
            // THIS IS THE SEAM WHERE BOTH NAME SETS ARE IN HAND, which is why
            // the rule lives here rather than in validateProblemSemantics. The
            // mid's subproblem-half module and its master-half module are both
            // resolved above; the parent's master module -- whose declarations
            // become the stub the parent generates for this mid's block -- is
            // reachable through the incoming boundary that this loop has
            // already looked up. Semantic validation runs before any module
            // exists and would have to re-resolve all three from the document,
            // duplicating the placement and role resolution this loop performs.
            {
                std::set<std::string> interfaceNames;

                // The mid's subproblem-half MODEL, as the runtime sees it: the
                // stub the parent generates from its own master source, plus
                // the mid's authored sub-half source that the generator
                // appends to it.
                const pf_ServiceRole parentMasterRole =
                    pf_ProblemInput::masterRoleFor(incoming->paradigm);
                const auto parentMaster = candidate.masterByServiceKey.find(
                    placementKey(incoming->parentNodeId, parentMasterRole));
                if (parentMaster != candidate.masterByServiceKey.end())
                {
                    // The ONE implementation, shared with the
                    // OverallProblem listener that actually stages these
                    // bytes at runtime.
                    pf_ZimplStaging::declaredVariableNames(
                        pf_ZimplStaging::stubSourceOf(
                            parentMaster->second->getRmpSourceCode()),
                        interfaceNames);
                }
                pf_ZimplStaging::declaredVariableNames(
                    incomingModule->second->getSubprobSourceCode(), interfaceNames);

                std::set<std::string> innerNames;
                pf_ZimplStaging::declaredVariableNames(
                    master->second->getRmpSourceCode(), innerNames);

                std::vector<std::string> missing;
                for (const std::string& interfaceName : interfaceNames)
                {
                    if (innerNames.count(interfaceName) == 0U)
                    {
                        missing.push_back(interfaceName);
                    }
                }

                if (!missing.empty())
                {
                    // Every missing name at once. Reporting the first turns a
                    // whole-interface disagreement into a one-name-at-a-time
                    // debugging session, which is the same reason
                    // buildInjectedObjective() collects its unmatched names.
                    std::ostringstream names;
                    for (std::size_t index = 0U; index < missing.size(); ++index)
                    {
                        if (index != 0U) names << ", ";
                        names << missing[index];
                    }
                    return fail(
                        report,
                        "/topology/nodes/" + pf_Json::escapePointerToken(node.id),
                        "topology.mid_interface_unresolved",
                        "A mid node's subproblem half declares interface variables that "
                        "its master half does not. The mid's inner model is compiled "
                        "from the master half alone -- the parent's stub is never "
                        "spliced into it at runtime -- so a name the master half does "
                        "not declare is a name the parent's reduced costs will not "
                        "match, and the mid would answer with a column for a different "
                        "question. Declare these variables in the mid's master-half "
                        "model: " + names.str() + ".");
                }

                // THE UPWARD INTERFACE, STAMPED. This is the set the
                // closure rule just validated: every symbol the parent's stub
                // (and the mid's own sub-half) declares. A resource-directed
                // master half runs no genBlockFile() and has no structural way
                // to recover it at run time -- it has no blocks, so there is no
                // unblocked set -- and the price boundary carries no coupling
                // attributes by design. So it travels from here, on the half
                // that runs the campaign, '|'-separated like every other list
                // attribute (pf_GraphMap splits entries on ',' and tokens on
                // whitespace, so neither may appear in a value).
                //
                // Stamped on EVERY mid, price-directed and resource-directed
                // alike: the price mid does not read it -- genBlockFile() gives
                // it the same set structurally -- and one rule about what a
                // mid's master half carries is easier to state, and to check,
                // than two.
                std::string upwardSymbols;
                for (const std::string& interfaceName : interfaceNames)
                {
                    if (!upwardSymbols.empty()) upwardSymbols += "|";
                    upwardSymbols += interfaceName;
                }
                if (!upwardSymbols.empty())
                {
                    // An EMPTY set is left unstamped rather than stamped empty:
                    // pf_GraphMap writes an attribute as the token pair
                    // "a <name>,2 <value>" and reads it back by token, so an
                    // empty value loses its record and mis-parses the next
                    // field. Absent and empty mean the same thing to the parser
                    // -- pf_UpwardInterfaceNames() yields the empty set for
                    // both, and the mid refuses on it -- so nothing is lost by
                    // spelling the empty case as absence.
                    master->second->addAttribute("pf.upward_interface_symbols", upwardSymbols);
                }
            }

            master->second->setIsSubprob(true);
            master->second->setSubprobSourceCode(incomingModule->second->getSubprobSourceCode());
            master->second->addAttribute(
                "pf.logical_subproblem_peer_module_id",
                std::to_string(incomingModule->second->getId()));
            incomingModule->second->addAttribute(
                "pf.logical_master_peer_module_id." + std::string(pf_ProblemInput::toString(serviceItem.first)),
                std::to_string(master->second->getId()));

            // The inner campaign policy travels on the MASTER half, because
            // that is the half that runs the campaign.  It is a document-level
            // execution setting rather than a per-node one, so every mid in a
            // definition carries the same value; stamping it per module is
            // what puts it in reach of a runtime that only ever sees one
            // module.  A leaf subproblem never runs an inner campaign, so
            // nothing is stamped on non-mid modules.
            // THE PARADIGM STAMP, and it is the switch that turns
            // the whole upward resource face on.
            //
            // A mid's master half runs one of two campaigns depending on which
            // way its PARENT couples, and the two are not variations of each
            // other. Under a PRICE parent it takes reduced costs, REPLACES its
            // native objective with them, and answers with a column. Under a
            // RESOURCE parent it takes an allocation, KEEPS its native
            // objective -- which is the recourse its parent's epigraph stands
            // for -- runs its own cut loop to convergence and answers with a
            // certificate read off its converged master's row duals.
            //
            // The mid's own module cannot work out which: it holds one model
            // and its own downward boundaries, and both shapes look identical
            // from there. The paradigm is a fact about the boundary ABOVE it,
            // which only this builder can see, so it travels from here --
            // adoptMidIdentity() reads it back, and ensureMidResourceFaces()
            // creates the RESOURCE_ALLOCATION reader and RESOURCE_RESPONSE
            // writer only for the resource_directed value.
            //
            // STAMPED ONLY FOR THE RESOURCE VALUE, and the asymmetry is
            // deliberate. Stamping every mid would put a new attribute into
            // the serialized distribution of every working price family --
            // pf003m, pf005x, the d3-dwben ladder -- for no runtime purpose:
            // adoptMidIdentity() already reads an ABSENT stamp as
            // price_directed, which is what those documents are. A DW-parented
            // mid therefore carries no paradigm stamp, which is checkable
            // rather than assertable.
            if (incoming->paradigm == pf_DecompositionParadigm::ResourceDirected)
            {
                master->second->addAttribute(
                    "pf.mid.parent_paradigm",
                    pf_ProblemInput::toString(incoming->paradigm));
            }

            // AND THE INCOMING BOUNDARY'S COUPLING, ONTO THE MASTER HALF.
            //
            // The stamping loop above puts a resource boundary's coupling on
            // the parent's master module and on the CHILD's subproblem module,
            // because for a LEAF those are the two processes involved. A mid
            // reads its parent's allocation on the half that runs the campaign
            // -- the MASTER half -- and that half is a different module from
            // the sub half the loop stamped. This is the upward interface's copy, made for
            // the same reason and next to it: the master half is where the
            // runtime looks.
            //
            // The names are the parent's and the child's alike, because
            // midCertifiesToResourceParent() admits this shape only when the
            // two vocabularies agree.
            if (incoming->paradigm == pf_DecompositionParadigm::ResourceDirected)
            {
                const std::string incomingPrefix = "pf.boundary." + incoming->id + ".";
                const std::vector<std::pair<std::string, std::string>> subHalfAttributes =
                    incomingModule->second->getAttributes();
                for (std::size_t index = 0U; index < subHalfAttributes.size(); ++index)
                {
                    const std::string& name = subHalfAttributes[index].first;
                    if (name.size() < incomingPrefix.size()) continue;
                    if (name.compare(0, incomingPrefix.size(), incomingPrefix) != 0) continue;
                    master->second->addAttribute(name, subHalfAttributes[index].second);
                }
            }

            master->second->addAttribute(
                "pf.inner_solve_policy", problem.execution.innerSolvePolicy);
            if (problem.execution.innerSolvePolicy == "bounded_iterations")
            {
                master->second->addAttribute(
                    "pf.inner_iteration_bound",
                    std::to_string(problem.execution.innerIterationBound));
            }

            // The distribution pass reads this to tell a mid child apart from a
            // leaf child: a leaf's subproblem module is published on its own,
            // whereas this one is only ever the sub half of the RMP_MODULE that
            // carries it, and must not be published separately.
            incomingModule->second->addAttribute("pf.mid_sub_half", "1");
        }
    }

    // P2'S RUNTIME OVERRIDE NEEDS THE PARENT TO KNOW WHICH OF ITS
    // CHILDREN ARE MIDS, and this is the first place where that is a fact. Every
    // master whose boundary child is a mid -- a root or a mid alike -- gets
    // `pf.children.mids`, the '|'-separated service ids of those children's
    // subproblem halves (the ids its pricing blocks and status records name).
    // The RMP manager reads it and aborts a mid child instead of substituting
    // the parent's stub for it. Absent when the set is empty, as
    // pf.upward_interface_symbols is, so a flat document carries no such
    // attribute.
    {
        std::map<pf_Rmp_Module*, std::set<std::uint64_t>> midChildrenByParent;
        for (const auto& nodeItem : problem.nodes)
        {
            const pf_ProblemNodeSpec& node = nodeItem.second;
            if (node.role != pf_ProblemNodeRole::Mid) continue;
            const pf_ProblemBoundarySpec* const incoming = problem.parentBoundary(node.id);
            if (!incoming) continue;
            const auto parentMaster = candidate.masterByServiceKey.find(placementKey(
                incoming->parentNodeId, pf_ProblemInput::masterRoleFor(incoming->paradigm)));
            if (parentMaster == candidate.masterByServiceKey.end()) continue;
            const auto subHalf = placements.find(
                placementKey(node.id, pf_ProblemInput::subproblemRoleFor(incoming->paradigm)));
            if (subHalf == placements.end()) continue;
            midChildrenByParent[parentMaster->second].insert(
                subHalf->second.begin(), subHalf->second.end());
        }
        for (const auto& parentItem : midChildrenByParent)
        {
            if (parentItem.second.empty()) continue;
            std::string joined;
            for (const std::uint64_t serviceId : parentItem.second)
            {
                if (!joined.empty()) joined += "|";
                joined += std::to_string(serviceId);
            }
            parentItem.first->addAttribute("pf.children.mids", joined);
        }
    }

    // An included template name identifies one source within this master.
    for (const auto& pf_masterItem : candidate.masterByServiceKey)
    {
        const auto pf_includes = pf_ZimplStaging::stripIncludes(
            pf_masterItem.second->getRmpSourceCode()).includeFileNames;
        std::set<std::string> pf_usedNames;
        for (std::string pf_includeName : pf_includes)
        {
            while (pf_includeName.compare(0U, 2U, "./") == 0)
                pf_includeName.erase(0U, 2U);
            pf_usedNames.insert(pf_includeName);
        }
        if (pf_usedNames.empty()) continue;

        std::map<std::string, std::pair<std::string, unsigned long long>> pf_templates;
        const auto pf_children = candidate.graph->findSubprobs(
            pf_Graph::ALL_SUBS, pf_masterItem.second);
        for (auto* pf_child : pf_children)
        {
            const std::string pf_name = pf_child->getSubprobSourceCodeFile();
            if (pf_usedNames.count(pf_name) == 0U) continue;
            const auto pf_inserted = pf_templates.emplace(
                pf_name, std::make_pair(pf_child->getSubprobSourceCode(), pf_child->getId()));
            if (pf_inserted.second ||
                pf_inserted.first->second.first == pf_child->getSubprobSourceCode()) continue;
            return fail(
                report,
                "/topology/nodes/" + pf_Json::escapePointerToken(
                    pf_masterItem.first.substr(0U, pf_masterItem.first.find('/'))),
                "zimpl.staging_name_conflict",
                "Included child template '" + pf_name + "' has different source bytes in modules " +
                    std::to_string(pf_inserted.first->second.second) + " and " +
                    std::to_string(pf_child->getId()) + ". The master has one file for this name, "
                    "so child order would choose its constraints. Give different templates "
                    "different file names, or use the same template bytes for both children.");
        }
    }

    candidate.overallProblemId = claimId(problem, "overall_problem", problem.version, usedIds);

    if (options.serializeGraph)
    {
        const std::string graphFileBase = options.graphFileBase.empty()
            ? problem.problemId + "_graph"
            : options.graphFileBase;
        // THE GRAPH IS READ BACK FROM THIS CALL'S OWN FILES, written whole: under
        // a name no other process uses, then renamed onto <base>.g and
        // <base>.gmap, the files a run leaves beside it. A write that did not
        // reach its file is a refusal, never a graph cut short.
        const std::string privateBase = pf_Graph::privateFileBase(graphFileBase);
        candidate.graph->newGraphFile(privateBase, true);
        const bool written = candidate.graph->flushGraph();
        const bool closed = candidate.graph->closeGraphFile();
        if (!written || !closed)
        {
            std::remove((privateBase + ".g").c_str());
            std::remove((privateBase + ".gmap").c_str());
            return fail(report, "/topology", "graph.serialization_failed",
                        "The graph could not be written whole to " + privateBase +
                            ".g and .gmap, so it is not distributed.");
        }
        candidate.serializedGraph = candidate.graph->getGraphStr(privateBase);
        (void)pf_Graph::renameGraphFiles(privateBase, graphFileBase);
        if (candidate.serializedGraph.empty())
        {
            return fail(report, "/topology", "graph.serialization_empty", "Graph serialization produced no content.");
        }
    }

    // Publish only a completely built graph.  On failure the caller's
    // earlier active graph remains intact.
    output = std::move(candidate);
    return pf_Status::success();
}
