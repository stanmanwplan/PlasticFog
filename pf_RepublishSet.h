//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

// THE REPUBLISH SET, as a seam.
//
// These functions live here, not file-scope in pf_Submit_Flow.cpp, so that a
// unit binary can build two pf_ProblemGraphs without DDS and ask what an
// update would redistribute; in pf_Submit_Flow.cpp the only way to reach them
// would be a live `pf_App --update` against a running constellation.
// pf_Submit_Flow::runUpdate() calls computeRepublishSet(). Header-only
// (inline), so pf_App's source list needs no unit of its own for them.

#include "pf_ProblemGraph_Builder.h"
#include "pf_ProblemInput.h"
#include "pf_ProblemInput_Manager.h"
#include "pf_Rmp_Module.h"
#include "pf_Subprob_Module.h"

#include <algorithm>
#include <cstdint>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace pf_Submit_Flow
{

/**
 * THE ROLE A NODE'S MODULE IS KEYED UNDER.
 *
 * pf_ProblemGraph_Builder keys every role module by the role it ACTUALLY has
 * -- placementKey(node.id, service.role) -- so a Benders master lives under
 * "<node>/resourceMaster" and a Benders child under "<node>/resourceSubproblem".
 * A lookup that hardcoded the price roles would miss every one on a resource
 * topology: the republish set would come back empty and the update would be
 * refused after it had committed. So the role is read off the node's own
 * bindings. A node binds at most one master role and at most one
 * subproblem role, and a node that binds no resource role answers the price
 * role -- the key every price topology is looked up under.
 */
inline pf_ServiceRole masterRoleOf(const pf_ProblemDefinition& problem, const std::string& nodeId)
{
    const pf_ProblemNodeSpec* const spec = problem.findNode(nodeId);
    if (spec != nullptr && spec->services.count(pf_ServiceRole::ResourceMaster) != 0U)
    {
        return pf_ServiceRole::ResourceMaster;
    }
    return pf_ServiceRole::PriceMaster;
}

inline pf_ServiceRole subproblemRoleOf(const pf_ProblemDefinition& problem, const std::string& nodeId)
{
    const pf_ProblemNodeSpec* const spec = problem.findNode(nodeId);
    if (spec != nullptr && spec->services.count(pf_ServiceRole::ResourceSubproblem) != 0U)
    {
        return pf_ServiceRole::ResourceSubproblem;
    }
    return pf_ServiceRole::PriceSubproblem;
}

/**
 * Every node whose OWN definition the change set touched.
 *
 * The ChangeSet names nodes directly when the topology changed, and names
 * MODELS and DATA when a resource changed. A resource change is only a node
 * change for the nodes actually bound to it, so those are resolved here rather
 * than treated as "everything": a coefficient edited in a model that one leaf
 * uses must not redistribute a hierarchy.
 */
inline std::set<std::string> directlyAffectedNodes(
    const pf_ProblemInput_ChangeSet& changes,
    const pf_ProblemDefinition& problem)
{
    std::set<std::string> affected = changes.affectedNodeIds;

    for (const auto& nodeItem : problem.nodes)
    {
        for (const auto& serviceItem : nodeItem.second.services)
        {
            if (changes.affectedModelIds.count(serviceItem.second.modelRef) != 0U)
            {
                affected.insert(nodeItem.first);
                continue;
            }
            for (const std::string& dataRef : serviceItem.second.dataRefs)
            {
                if (changes.affectedDataIds.count(dataRef) != 0U)
                {
                    affected.insert(nodeItem.first);
                    break;
                }
            }
        }
    }

    // A boundary is not a node, but the two nodes it joins both feel it.
    for (const std::string& boundaryId : changes.affectedBoundaryIds)
    {
        const pf_ProblemBoundarySpec* const boundary = problem.findBoundary(boundaryId);
        if (boundary == nullptr) continue;
        affected.insert(boundary->parentNodeId);
        affected.insert(boundary->childNodeId);
    }

    return affected;
}

/**
 * The content a node's module carries, as one string, for the walk-up
 * comparison.
 *
 * Compared rather than reasoned about. "The parent's stub changed" is a
 * property of GENERATED text, and the only honest way to know whether
 * generated text changed is to generate both and compare them -- which is why
 * the update builds the graph twice, once from the definition the snapshot
 * embeds and once from the committed one. A rule that predicted the answer
 * from the change set would be a second implementation of the generator, and
 * would be wrong the first time the generator changed.
 */
inline std::string masterContentOf(
    const pf_ProblemGraph& graph,
    const pf_ProblemDefinition& problem,
    const std::string& nodeId)
{
    const std::string key =
        pf_ProblemGraph_Builder::placementKey(nodeId, masterRoleOf(problem, nodeId));
    const auto found = graph.masterByServiceKey.find(key);
    if (found == graph.masterByServiceKey.end() || found->second == nullptr)
    {
        return std::string();
    }

    // WHAT A MASTER ACTUALLY COMPILES, and why its own model text is not it.
    //
    // A master's Zimpl campaign is assembled by the distribution service from
    // THREE sources: the master's own model, the source of every child it
    // prices (materialized as the files its `include` lines name), and every
    // data collection those children carry. That is the text the receiving RMP
    // service writes to disk and compiles -- see the assembly in
    // pf_OpService_OverallProblem_Listener, where the child sources are
    // concatenated onto the master's and handed over as associated subproblem
    // files.
    //
    // Comparing the master's own model text alone would therefore answer the
    // wrong question, and answer it wrongly in the direction that matters: a
    // coefficient edited in ONE child's model changes what the parent compiles
    // while leaving the parent's own file byte-identical, so the walk-up would
    // spare a master that is holding a stale model. That is the defect this
    // function exists to not have.
    std::ostringstream content;
    content << found->second->getRmpSourceCode() << "\n\x01master_sub_half\n"
            << found->second->getSubprobSourceCode();

    // The children, in a deterministic order so that two builds of the same
    // definition compare equal.
    std::vector<std::string> childIds;
    for (const pf_ProblemBoundarySpec* const boundary : problem.childBoundaries(nodeId))
    {
        if (boundary != nullptr) childIds.push_back(boundary->childNodeId);
    }
    std::sort(childIds.begin(), childIds.end());

    for (const std::string& childId : childIds)
    {
        const std::string childKey =
            pf_ProblemGraph_Builder::placementKey(childId, subproblemRoleOf(problem, childId));
        const auto child = graph.subproblemByServiceKey.find(childKey);
        if (child == graph.subproblemByServiceKey.end() || child->second == nullptr) continue;

        content << "\n\x01" "child=" << childId << "\n" << child->second->getSubprobSourceCode();

        // THE CHILD'S DATA ATTACHMENTS, taken from the DEFINITION rather than
        // walked out of the graph.
        //
        // The graph's data modules are connected to their owning role module by
        // the builder, but findData() answers off the reconstructed adjacency
        // the distribution service reads back -- on a freshly built graph it
        // returns nothing, which shows here as an attachment count of
        // zero for both of the mid's children and would have silently spared
        // every ancestor of a data-only change. The definition carries the same
        // bytes the builder would have copied into those modules, so it is read
        // directly and the failure mode does not exist.
        //
        // Per-service-id collections are deliberately excluded: their content is
        // generated from the resolved placements, not from the resource, so it
        // cannot differ between two revisions of one running constellation, and
        // including it would only add noise.
        const pf_ProblemNodeSpec* const childSpec = problem.findNode(childId);
        if (childSpec == nullptr) continue;

        std::vector<std::pair<std::string, std::string>> attachments;
        for (const auto& serviceItem : childSpec->services)
        {
            for (const std::string& dataRef : serviceItem.second.dataRefs)
            {
                const pf_ProblemDataSpec* const data = problem.findData(dataRef);
                if (data == nullptr) continue;
                if (data->distribution == pf_DataDistribution::PerServiceId) continue;
                attachments.push_back(std::make_pair(dataRef, data->source.resolvedContent));
            }
        }
        std::sort(attachments.begin(), attachments.end());
        for (const auto& attachment : attachments)
        {
            content << "\n\x01" "data=" << attachment.first << "\n" << attachment.second;
        }
    }

    return content.str();
}

/**
 * Every attribute of a node's master module under the given
 * prefixes, sorted, as one string -- the comparison executorStampsOf() and
 * executionStampsOf() share.
 */
inline std::string masterStampsUnder(
    const pf_ProblemGraph& graph,
    const pf_ProblemDefinition& problem,
    const std::string& nodeId,
    const std::vector<std::string>& prefixes)
{
    const std::string key =
        pf_ProblemGraph_Builder::placementKey(nodeId, masterRoleOf(problem, nodeId));
    const auto found = graph.masterByServiceKey.find(key);
    if (found == graph.masterByServiceKey.end() || found->second == nullptr)
    {
        return std::string();
    }
    std::vector<std::pair<std::string, std::string>> stamps;
    for (const std::pair<std::string, std::string>& attribute : found->second->getAttributes())
    {
        for (const std::string& prefix : prefixes)
        {
            if (attribute.first.compare(0U, prefix.size(), prefix) == 0)
            {
                stamps.push_back(attribute);
                break;
            }
        }
    }
    std::sort(stamps.begin(), stamps.end());
    std::ostringstream text;
    for (const std::pair<std::string, std::string>& stamp : stamps)
    {
        text << stamp.first << "=" << stamp.second << "\n";
    }
    return text.str();
}

/**
 * THE POLICY A MASTER EXECUTES FOR ITS CHILDREN, as one
 * string, for the walk-up.
 *
 * A child's solver.speculation and solver.guarantee.certification blocks are
 * DECLARED on the child's binding and EXECUTED by its parent: the builder
 * mirrors them onto the PARENT's module (pf_ProblemGraph_Builder, the
 * speculation mirror, pf.solver.speculation.<child service id>.{columns,
 * epsilon,seed,engine}, and the certification policy mirror,
 * pf.solver.guarantee.certification.<child service id>.{mode,sampleRate,seed,
 * riderDeadlineSeconds,riderRetries,riderOnExhaustion}). masterContentOf()
 * compares what a master COMPILES, and a policy is not compiled, so an update
 * that edits only a child's policy leaves the parent's content byte-identical
 * and the walk-up alone would spare the one service that acts on it. Compared, not
 * reasoned about, exactly as the content is: every attribute of the master's
 * module under those two prefixes, sorted.
 */
inline std::string executorStampsOf(
    const pf_ProblemGraph& graph,
    const pf_ProblemDefinition& problem,
    const std::string& nodeId)
{
    static const std::vector<std::string> prefixes = {
        "pf.solver.speculation.", "pf.solver.guarantee.certification."};
    return masterStampsUnder(graph, problem, nodeId, prefixes);
}

/**
 * THE EXECUTION A MASTER READS FOR ITSELF, as one
 * string, for the execution rule.
 *
 * An update whose only change is under /execution touches no model, no data
 * and no boundary, so directlyAffectedNodes() names nothing and the walk-up
 * never starts. What such a change reaches is what the builder STAMPS from
 * it, on the masters that read it:
 *
 *   pf.execution.max_iterations, pf.execution.time_limit_seconds
 *       the ROOT (execution.maxIterations, execution.timeLimitSeconds;
 *       read where the root's solve starts)
 *   pf.inner_solve_policy, pf.inner_iteration_bound
 *       every MID (execution.innerSolvePolicy, execution.innerIterationBound;
 *       read where the mid adopts its module)
 *   pf.results.waitSeconds, pf.results.return_scope
 *       every master (execution.results.waitSeconds, the window; and the
 *       masters execution.results.returnScopes names)
 *
 * Compared, not reasoned about, exactly as executorStampsOf() is: a key the
 * builder stamps nowhere (execution.convergenceTolerance; the client's
 * own results keys) changes no stamp and names no node.
 */
inline std::string executionStampsOf(
    const pf_ProblemGraph& graph,
    const pf_ProblemDefinition& problem,
    const std::string& nodeId)
{
    static const std::vector<std::string> prefixes = {
        "pf.execution.", "pf.inner_", "pf.results."};
    return masterStampsUnder(graph, problem, nodeId, prefixes);
}

/**
 * THE LIMITS A MASTER WAITS BY, as one string, for the
 * limits rule. The builder stamps every declared limit on the master that
 * waits (pf_ProblemGraph_Builder; pf_ReplyDeadline.h names them):
 *
 *   pf.limits.<child service id>.replyTimeoutSeconds (and its source)
 *       on a PARENT, per price child -- read by its reply wait
 *   pf.limits.readinessSeconds (and its source)
 *       on a master -- read by its readiness wait
 *   pf.limits.innerIterationBound (and its source)
 *       on a mid's master -- read where the mid adopts its module
 *
 * Compared, not reasoned about, exactly as executionStampsOf() is: a limit
 * the builder stamps nowhere (one no wait reads) changes no stamp.
 */
inline std::string limitsStampsOf(
    const pf_ProblemGraph& graph,
    const pf_ProblemDefinition& problem,
    const std::string& nodeId)
{
    static const std::vector<std::string> prefixes = {"pf.limits."};
    return masterStampsUnder(graph, problem, nodeId, prefixes);
}

/**
 * A LEAF's own limits stamps -- pf.limits. on its
 * subproblem module, which hold the engine time limit its engine reads
 * (pf.limits.engineTimeLimitSeconds, and per instance) -- as one string, for
 * the limits rule: the leaf is what reads those, so a change to them
 * republishes the leaf. Empty for a node with no subproblem module or none of
 * these stamps, which is every leaf of a document declaring no engine limit.
 */
inline std::string leafLimitsStampsOf(
    const pf_ProblemGraph& graph,
    const pf_ProblemDefinition& problem,
    const std::string& nodeId)
{
    const std::string key =
        pf_ProblemGraph_Builder::placementKey(nodeId, subproblemRoleOf(problem, nodeId));
    const auto found = graph.subproblemByServiceKey.find(key);
    if (found == graph.subproblemByServiceKey.end() || found->second == nullptr) return std::string();
    std::vector<std::pair<std::string, std::string>> stamps;
    for (const std::pair<std::string, std::string>& attribute : found->second->getAttributes())
    {
        if (attribute.first.compare(0U, 10U, "pf.limits.") == 0) stamps.push_back(attribute);
    }
    std::sort(stamps.begin(), stamps.end());
    std::ostringstream text;
    for (const std::pair<std::string, std::string>& stamp : stamps) text << stamp.first << "=" << stamp.second << "\n";
    return text.str();
}

/**
 * A NODE WHOSE ONLY CHANGE IS ITS LIMITS. The change set names
 * a node when anything under /topology/nodes/<n> changed and every node bound
 * to a model when anything under /resources/models/<m> changed -- a limit
 * included. A limit is not compiled: the builder stamps it on the master that
 * waits, never on the node's own compile unit, so a node whose definition --
 * its bindings, the models and data they name, the boundaries it sits on --
 * differs from the previous revision's only under solver.limits and
 * resources.models.<m>.limits compiles exactly what it compiled. It is not
 * republished as "changed"; the limits rule names the masters whose stamps
 * moved. Compared on the canonical JSON with the limits blocks removed, so any
 * other difference keeps the node in.
 */
inline pf_JsonValue withoutLimits(pf_JsonValue value)
{
    if (!value.isObject()) return value;
    pf_JsonValue::Object& object = value.asObject();
    object.erase("limits");
    for (auto& item : object) item.second = withoutLimits(item.second);
    return value;
}

inline std::string nodeDefinitionWithoutLimits(
    const pf_JsonValue& canonical,
    const pf_ProblemDefinition& problem,
    const std::string& nodeId)
{
    std::ostringstream text;
    const std::string nodePointer = "/topology/nodes/" + pf_Json::escapePointerToken(nodeId);
    const pf_JsonValue* const node = canonical.findPointer(nodePointer);
    text << (node != nullptr ? withoutLimits(*node).dump(0) : std::string("<no node>")) << "\n";
    const pf_ProblemNodeSpec* const spec = problem.findNode(nodeId);
    if (spec != nullptr)
    {
        std::set<std::string> models;
        std::set<std::string> data;
        for (const auto& serviceItem : spec->services)
        {
            models.insert(serviceItem.second.modelRef);
            data.insert(serviceItem.second.dataRefs.begin(), serviceItem.second.dataRefs.end());
        }
        for (const std::string& model : models)
        {
            const pf_JsonValue* const found = canonical.findPointer(
                "/resources/models/" + pf_Json::escapePointerToken(model));
            text << "model " << model << " "
                 << (found != nullptr ? withoutLimits(*found).dump(0) : std::string("<none>")) << "\n";
        }
        for (const std::string& dataRef : data)
        {
            const pf_JsonValue* const found = canonical.findPointer(
                "/resources/data/" + pf_Json::escapePointerToken(dataRef));
            text << "data " << dataRef << " " << (found != nullptr ? found->dump(0) : std::string("<none>")) << "\n";
        }
    }
    for (const auto& boundaryItem : problem.boundaries)
    {
        const pf_ProblemBoundarySpec& boundary = boundaryItem.second;
        if (boundary.parentNodeId != nodeId && boundary.childNodeId != nodeId) continue;
        const pf_JsonValue* const found = canonical.findPointer(
            "/topology/boundaries/" + pf_Json::escapePointerToken(boundary.id));
        text << "boundary " << boundary.id << " " << (found != nullptr ? found->dump(0) : std::string("<none>")) << "\n";
    }
    return text.str();
}

/**
 * THE WINDOW AN UPDATE'S BUILDS STAMP. The
 * document's execution.results.waitSeconds, as the submission's build takes
 * it when no --wait overrides it (pf_Submit_Flow.cpp): every master
 * an update republishes carries the window its next reply wait is bounded by,
 * and the comparison's two sides take it by the same rule, so an unchanged
 * window changes no stamp.
 */
inline long updateResultsWindowOf(const pf_ProblemDefinition& problem)
{
    return static_cast<long>(problem.execution.results.waitSeconds);
}

struct RepublishEntry
{
    std::string nodeId;
    std::uint32_t level = 0U;
    std::uint64_t moduleId = 0ULL;
    std::string role;      // "rmp_module", "mid_rmp_module" or "subprob_module"
    std::string reason;    // "changed", "stub_changed", "carries_local_child",
                           // "policy_changed", "execution_changed"
                           // or "limits_changed"
};

/**
 * THE MINIMAL REPUBLISH SET.
 *
 * The rules, and the second is the one that earns its keep:
 *
 *   1. Every module of every directly affected node.
 *   2. Every ANCESTOR master whose generated content actually differs from the
 *      previous revision's. The walk goes up one boundary at a time and STOPS
 *      at the first ancestor whose content is identical -- not because an
 *      unchanged ancestor is a convenient place to stop, but because an
 *      ancestor's content can only change through the stub of a child that
 *      changed, so a parent whose stubs are byte-identical has an identical
 *      parent above it too.
 *
 *   3. Every master whose execution stamps differ
 *      (executionStampsOf()), reason "execution_changed".
 *   4. Every master whose limits stamps differ (limitsStampsOf()),
 *      reason "limits_changed"; and a node whose only change is its limits
 *      is not "changed" (nodeDefinitionWithoutLimits()).
 *   5. Every LEAF whose own limits stamps differ
 *      (leafLimitsStampsOf()), reason "limits_changed" -- the leaf reads its
 *      engine limit itself; a limit stamped on a parent still spares it.
 *
 * The root is in the set or out of it on exactly these tests and on nothing
 * else. It is NOT special-cased in either direction: a change that alters the
 * root's stub for a child redistributes the root, and a change that does not
 * leaves the root holding a model that is still correct and still compiled.
 */
inline std::vector<RepublishEntry> computeRepublishSet(
    const pf_ProblemDefinition& problem,
    const pf_ProblemDefinition& previousProblem,
    const pf_ProblemGraph& previousGraph,
    const pf_ProblemGraph& currentGraph,
    const pf_ProblemInput_ChangeSet& changes,
    std::vector<std::string>& walkNotes)
{
    std::set<std::string> affected = directlyAffectedNodes(changes, problem);
    // A boundary the update moved is felt by the node it left as well as by the one it joined: its previous
    // endpoints that are still nodes of the problem join the set (the node it left lost a child from its model).
    for (const std::string& boundaryId : changes.affectedBoundaryIds)
    {
        const pf_ProblemBoundarySpec* const before = previousProblem.findBoundary(boundaryId);
        if (before == nullptr) continue;
        if (problem.nodes.count(before->parentNodeId) != 0U) affected.insert(before->parentNodeId);
        if (problem.nodes.count(before->childNodeId) != 0U) affected.insert(before->childNodeId);
    }

    // A node whose definition differs only in its limits
    // compiles what it compiled; the limits rule below names its readers.
    {
        const pf_JsonValue previousCanonical = pf_ProblemInput::toJson(previousProblem);
        const pf_JsonValue currentCanonical = pf_ProblemInput::toJson(problem);
        for (std::set<std::string>::iterator it = affected.begin(); it != affected.end();)
        {
            if (previousProblem.findNode(*it) != nullptr
                && nodeDefinitionWithoutLimits(previousCanonical, previousProblem, *it)
                    == nodeDefinitionWithoutLimits(currentCanonical, problem, *it))
            {
                walkNotes.push_back(
                    "limits: '" + *it + "' changed only under its limits, which it does not compile: "
                    "not republished as changed (the masters that wait by them are named below)");
                it = affected.erase(it);
                continue;
            }
            ++it;
        }
    }

    std::map<std::string, RepublishEntry> byNodeAndRole;

    const auto addMaster = [&](const std::string& nodeId, const std::string& reason)
    {
        const std::string key =
            pf_ProblemGraph_Builder::placementKey(nodeId, masterRoleOf(problem, nodeId));
        const auto found = currentGraph.masterByServiceKey.find(key);
        if (found == currentGraph.masterByServiceKey.end() || found->second == nullptr) return;
        const pf_ProblemNodeSpec* const spec = problem.findNode(nodeId);

        RepublishEntry entry;
        entry.nodeId = nodeId;
        entry.level = spec != nullptr ? spec->level : 0U;
        entry.moduleId = found->second->getId();
        entry.role = (spec != nullptr && spec->role == pf_ProblemNodeRole::Mid)
            ? "mid_rmp_module" : "rmp_module";
        entry.reason = reason;
        byNodeAndRole[key] = entry;
    };

    const auto addSubproblem = [&](const std::string& nodeId, const std::string& reason)
    {
        const std::string key =
            pf_ProblemGraph_Builder::placementKey(nodeId, subproblemRoleOf(problem, nodeId));
        const auto found = currentGraph.subproblemByServiceKey.find(key);
        if (found == currentGraph.subproblemByServiceKey.end() || found->second == nullptr) return;
        const pf_ProblemNodeSpec* const spec = problem.findNode(nodeId);

        RepublishEntry entry;
        entry.nodeId = nodeId;
        entry.level = spec != nullptr ? spec->level : 0U;
        entry.moduleId = found->second->getId();
        entry.role = "subprob_module";
        entry.reason = reason;
        byNodeAndRole[key] = entry;
    };

    for (const std::string& nodeId : affected)
    {
        const pf_ProblemNodeSpec* const spec = problem.findNode(nodeId);
        if (spec == nullptr) continue;
        for (const auto& serviceItem : spec->services)
        {
            const bool masterRole = serviceItem.first == pf_ServiceRole::PriceMaster
                || serviceItem.first == pf_ServiceRole::ResourceMaster;
            if (masterRole) addMaster(nodeId, "changed");
            else addSubproblem(nodeId, "changed");
        }
    }

    // --- LR: A CHANGED LOCAL CHILD FORCES ITS PARENT IN ---------------------
    //
    // The walk-up below decides an ancestor on its GENERATED CONTENT, and that
    // rule is right for a remote child: the parent carries a stub of it, so a
    // change that does not move the stub leaves the parent holding a model
    // that is still correct.
    //
    // A LOCAL child breaks the premise rather than the rule. The parent does
    // not merely carry a stub of it -- it carries the child's WHOLE COMPILED
    // UNIT, on the pf.local.<id>.* attributes the executor stamps, and it is
    // the parent's process that will price the block. So a local child whose
    // model or data changed and whose parent's stub did not would otherwise
    // publish a SUBPROB_MODULE to nobody (a local block reaches no subproblem
    // service) and leave the running master pricing the PREVIOUS revision's
    // model, silently. The parent is therefore in the set whenever its local
    // child is, on the designation and not on a byte comparison.
    //
    // It is added by MASTER role only: addMaster() is a no-op for a node with
    // no master module, and a local child's own subprob entry is left alone --
    // it costs nothing, the executor publishes nothing for it, and removing it
    // would make the set lie about which modules the update touched.
    for (const std::string& nodeId : affected)
    {
        const pf_ProblemNodeSpec* const spec = problem.findNode(nodeId);
        if (spec == nullptr) continue;

        bool nodeIsLocal = false;
        for (const auto& serviceItem : spec->services)
        {
            if (serviceItem.second.placement.mode == pf_PlacementSpec::Mode::Local)
            {
                nodeIsLocal = true;
            }
        }
        if (!nodeIsLocal) continue;

        const pf_ProblemBoundarySpec* const up = problem.parentBoundary(nodeId);
        if (up == nullptr) continue;

        addMaster(up->parentNodeId, "carries_local_child");
        walkNotes.push_back(
            "local child '" + nodeId + "' INCLUDED its parent '" + up->parentNodeId
            + "': the parent carries this block's compiled unit and prices it in "
              "its own process");
    }

    // --- the walk-up -------------------------------------------------------
    for (const std::string& nodeId : affected)
    {
        std::string cursor = nodeId;
        for (std::size_t guard = 0U; guard < problem.nodes.size() + 1U; ++guard)
        {
            const pf_ProblemBoundarySpec* const up = problem.parentBoundary(cursor);
            if (up == nullptr)
            {
                walkNotes.push_back("walk-up from '" + nodeId + "' reached the top at '"
                                    + cursor + "'");
                break;
            }

            const std::string parentId = up->parentNodeId;
            // EACH GRAPH AGAINST ITS OWN DEFINITION. Reading the previous
            // graph's data attachments out of the NEW definition would compare
            // the new content against itself, and every ancestor would look
            // unchanged -- which is exactly the failure this comparison exists
            // to catch, arrived at from the other direction.
            const std::string before = masterContentOf(previousGraph, previousProblem, parentId);
            const std::string after = masterContentOf(currentGraph, problem, parentId);

            // The byte counts are printed either way. "Identical" is the
            // decision that SPARES a service, so an operator has to be able to
            // see that both sides were actually built rather than both empty --
            // two empty strings compare equal and would silently spare
            // everything.
            std::ostringstream sizes;
            sizes << " [" << before.size() << " -> " << after.size() << " bytes]";

            // THE EXECUTOR. A parent whose content is
            // byte-identical but whose policy stamps for its children differ
            // (a child's solver.speculation or solver.guarantee.certification
            // is edited) is in the set: it executes the policy. The walk goes
            // on above it on the same two tests.
            if (before == after)
            {
                const std::string stampsBefore =
                    executorStampsOf(previousGraph, previousProblem, parentId);
                const std::string stampsAfter = executorStampsOf(currentGraph, problem, parentId);
                if (stampsBefore != stampsAfter)
                {
                    std::ostringstream stampSizes;
                    stampSizes << " [policy stamps " << stampsBefore.size() << " -> "
                               << stampsAfter.size() << " bytes]";
                    walkNotes.push_back(
                        "walk-up from '" + nodeId + "' INCLUDED '" + parentId
                        + "': its generated content is byte-identical and the policy it executes "
                          "for its children differs from the previous revision's"
                        + sizes.str() + stampSizes.str());
                    addMaster(parentId, "policy_changed");
                    cursor = parentId;
                    continue;
                }
                walkNotes.push_back(
                    "walk-up from '" + nodeId + "' STOPPED at '" + parentId
                    + "': its generated content is byte-identical, so nothing above it can differ"
                    + sizes.str());
                break;
            }

            walkNotes.push_back(
                "walk-up from '" + nodeId + "' INCLUDED '" + parentId
                + "': its generated content differs from the previous revision's"
                + sizes.str());
            addMaster(parentId, "stub_changed");

            // A mid also carries a subproblem half; if its master half's
            // content changed, the half its parent prices travels with it on
            // the same RMP_MODULE and needs no separate entry.
            cursor = parentId;
        }
    }

    // --- AN EXECUTION CHANGE NAMES ITS READERS ------------------------------
    //
    // Every master whose execution stamps (executionStampsOf()) differ from
    // the previous revision's is in the set, on that comparison alone, unless
    // a rule above already put it there under its own reason. An update that
    // changes only /execution reaches exactly the nodes that read the change.
    for (const auto& nodeItem : problem.nodes)
    {
        const std::string& nodeId = nodeItem.first;
        const std::string before = executionStampsOf(previousGraph, previousProblem, nodeId);
        const std::string after = executionStampsOf(currentGraph, problem, nodeId);
        if (before == after) continue;

        std::ostringstream stampSizes;
        stampSizes << " [execution stamps " << before.size() << " -> " << after.size() << " bytes]";
        const std::string key =
            pf_ProblemGraph_Builder::placementKey(nodeId, masterRoleOf(problem, nodeId));
        const auto already = byNodeAndRole.find(key);
        if (already != byNodeAndRole.end())
        {
            walkNotes.push_back(
                "execution: '" + nodeId + "' reads an execution change and is already in the set ("
                + already->second.reason + ")" + stampSizes.str());
            continue;
        }
        walkNotes.push_back(
            "execution: '" + nodeId + "' INCLUDED: the execution it reads differs from the "
            "previous revision's" + stampSizes.str());
        addMaster(nodeId, "execution_changed");
    }

    // --- A LIMITS CHANGE NAMES THE MASTERS THAT WAIT -------------------------
    //
    // Every master whose limits stamps (limitsStampsOf()) differ from the
    // previous revision's is in the set, on that comparison alone, unless a
    // rule above already put it there under its own reason. An update that
    // changes only limits reaches exactly the masters whose waits read them;
    // one that declares nothing new changes no stamp and names nothing. The
    // running wait keeps its bound: the master adopts the module at
    // its update points as any update's, and its next wait reads the stamp.
    for (const auto& nodeItem : problem.nodes)
    {
        const std::string& nodeId = nodeItem.first;
        const std::string before = limitsStampsOf(previousGraph, previousProblem, nodeId);
        const std::string after = limitsStampsOf(currentGraph, problem, nodeId);
        if (before == after) continue;

        std::ostringstream stampSizes;
        stampSizes << " [limits stamps " << before.size() << " -> " << after.size() << " bytes]";
        const std::string key =
            pf_ProblemGraph_Builder::placementKey(nodeId, masterRoleOf(problem, nodeId));
        const auto already = byNodeAndRole.find(key);
        if (already != byNodeAndRole.end())
        {
            walkNotes.push_back(
                "limits: '" + nodeId + "' waits by a changed limit and is already in the set ("
                + already->second.reason + ")" + stampSizes.str());
            continue;
        }
        walkNotes.push_back(
            "limits: '" + nodeId + "' INCLUDED: the limits it waits by differ from the "
            "previous revision's" + stampSizes.str());
        addMaster(nodeId, "limits_changed");
    }

    // --- A LEAF THAT READS ITS OWN LIMIT ------------------------------------
    //
    // The engine time limit is stamped on the LEAF's module and read by its
    // engine, so a change to it republishes the leaf, reason limits_changed,
    // on the comparison of its own stamps alone. A limit stamped on a parent
    // (a reply limit, the child-time-limit mirror) is the parent's, by the rule above, and
    // still spares the leaf. Adoption is any update's.
    for (const auto& nodeItem : problem.nodes)
    {
        const std::string& nodeId = nodeItem.first;
        if (nodeItem.second.role != pf_ProblemNodeRole::Subproblem) continue;
        const std::string before = leafLimitsStampsOf(previousGraph, previousProblem, nodeId);
        const std::string after = leafLimitsStampsOf(currentGraph, problem, nodeId);
        if (before == after) continue;

        std::ostringstream stampSizes;
        stampSizes << " [limits stamps " << before.size() << " -> " << after.size() << " bytes]";
        const std::string key =
            pf_ProblemGraph_Builder::placementKey(nodeId, subproblemRoleOf(problem, nodeId));
        const auto already = byNodeAndRole.find(key);
        if (already != byNodeAndRole.end())
        {
            walkNotes.push_back(
                "limits: '" + nodeId + "' reads a changed limit itself and is already in the set ("
                + already->second.reason + ")" + stampSizes.str());
            continue;
        }
        walkNotes.push_back(
            "limits: '" + nodeId + "' INCLUDED: the limits its own engine reads differ from the "
            "previous revision's" + stampSizes.str());
        addSubproblem(nodeId, "limits_changed");
    }

    std::vector<RepublishEntry> set;
    for (const auto& item : byNodeAndRole) set.push_back(item.second);
    std::sort(set.begin(), set.end(), [](const RepublishEntry& a, const RepublishEntry& b)
    {
        if (a.level != b.level) return a.level < b.level;
        return a.nodeId < b.nodeId;
    });
    return set;
}

} // namespace pf_Submit_Flow
