//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_RepublishSet_Tests -- what a spot update republishes.
//
// THE RULE. A spot update (`pf_App --update`) decides what to redistribute
// through computeRepublishSet(), which looks each module up under the role it
// ACTUALLY has, as the graph builder keys it. A lookup under the PRICE role
// keys alone ("<node>/priceMaster", "<node>/priceSubproblem") would miss
// every module of a resource-directed (Benders) topology: the set would come
// back empty, and runUpdate() would refuse the update AFTER committing it.
//
// THE SEAM. computeRepublishSet() lives in pf_RepublishSet.h, so this
// binary can build the previous and the current pf_ProblemGraph from two
// hand-built definitions -- exactly as pf_VerbAttachment_Tests does, with
// explicit placements and no Register service -- and ask what an update that
// edited ONE child's model would republish. Nothing here touches DDS.
//
// THE CASES. The same two-node shape twice: a root master over one leaf
// subproblem, the leaf's model text edited between the two revisions. The
// PRICE case is the control (the price keys are right for it); the
// RESOURCE case is the rule's reason.

#include "pf_ProblemGraph_Builder.h"
#include "pf_ProblemInput.h"
#include "pf_ProblemInput_Manager.h"
#include "pf_RepublishSet.h"

#include <iostream>
#include <string>
#include <vector>

namespace
{

int g_Checks = 0;
int g_Failures = 0;

void check(bool condition, const std::string& what)
{
    g_Checks++;
    if (!condition)
    {
        g_Failures++;
        std::cout << "FAIL  " << what << "\n";
    }
    else
    {
        std::cout << "ok    " << what << "\n";
    }
}

pf_ProblemServiceBindingSpec makeService(
    pf_ServiceRole role,
    const std::string& modelRef,
    std::uint64_t explicitServiceId)
{
    pf_ProblemServiceBindingSpec service;
    service.role = role;
    service.modelRef = modelRef;
    service.solver.engine = pf_ProblemInput::defaultSolverEngineFor(role);
    service.placement.mode = pf_PlacementSpec::Mode::Explicit;
    service.placement.explicitServiceIds.push_back(explicitServiceId);
    return service;
}

pf_ProblemModelSpec makeModel(const std::string& id, const std::string& text)
{
    pf_ProblemModelSpec model;
    model.id = id;
    model.language = "zimpl";
    model.source.kind = pf_SourceKind::Inline;
    model.source.inlineText = text;
    model.source.resolvedContent = text;
    return model;
}

// The two-node shape of the pf004b/pfe004h fixtures, reduced to what the
// builder and the republish walk read: a root master over one leaf, joined by
// one boundary of the paradigm under test.
pf_ProblemDefinition makeTwoNodeProblem(bool resource, const std::string& leafModelText)
{
    const pf_ServiceRole masterRole =
        resource ? pf_ServiceRole::ResourceMaster : pf_ServiceRole::PriceMaster;
    const pf_ServiceRole leafRole =
        resource ? pf_ServiceRole::ResourceSubproblem : pf_ServiceRole::PriceSubproblem;

    pf_ProblemDefinition problem;
    problem.problemId = resource ? "republish_resource" : "republish_price";
    problem.version = "1.0.0";
    problem.rootNodeId = "root";
    problem.models.emplace("master_model", makeModel("master_model", "# master\n"));
    problem.models.emplace("leaf_model", makeModel("leaf_model", leafModelText));

    pf_ProblemNodeSpec root;
    root.id = "root";
    root.role = pf_ProblemNodeRole::Master;
    root.level = 0U;
    root.services.emplace(masterRole, makeService(masterRole, "master_model", 1038U));
    problem.nodes.emplace(root.id, root);

    pf_ProblemNodeSpec leaf;
    leaf.id = "leaf";
    leaf.role = pf_ProblemNodeRole::Subproblem;
    leaf.level = 1U;
    leaf.services.emplace(leafRole, makeService(leafRole, "leaf_model", 10048U));
    problem.nodes.emplace(leaf.id, leaf);

    pf_ProblemBoundarySpec boundary;
    boundary.id = "root_to_leaf";
    boundary.parentNodeId = "root";
    boundary.childNodeId = "leaf";
    boundary.paradigm = resource ? pf_DecompositionParadigm::ResourceDirected
                                 : pf_DecompositionParadigm::PriceDirected;
    boundary.binding = resource ? pf_DecompositionBinding::Benders
                                : pf_DecompositionBinding::DantzigWolfe;
    problem.boundaries.emplace(boundary.id, boundary);
    return problem;
}

pf_ProblemGraph_BuildOptions makeOptions()
{
    pf_ProblemGraph_BuildOptions options;
    options.attachSetupAndSolveCommands = true;
    options.requireResolvedPlacements = true;
    options.serializeGraph = false;
    options.correlationId = "republish_set@r0.deadbeefcafe-1012.1";
    options.returnToServiceId = 1012U;
    return options;
}

bool build(const pf_ProblemDefinition& problem, pf_ProblemGraph& graph)
{
    pf_ProblemGraph_Builder builder;
    pf_ProblemInput_Report report;
    const pf_Status status = builder.build(problem, makeOptions(), graph, report);
    check(status.ok(), problem.problemId + ": the graph builds without DDS"
                           + (status.ok() ? std::string() : " -- " + report.toText()));
    return status.ok();
}

// One spot update that edits the leaf's model text, and the set it resolves.
void runLeafEdit(bool resource)
{
    const std::string label = resource ? "RESOURCE" : "PRICE (control)";
    std::cout << "-- " << label << " topology: the leaf's model is edited\n";

    const pf_ProblemDefinition previous = makeTwoNodeProblem(resource, "# leaf r0\n");
    const pf_ProblemDefinition current = makeTwoNodeProblem(resource, "# leaf r1, one coefficient moved\n");

    pf_ProblemGraph previousGraph;
    pf_ProblemGraph currentGraph;
    if (!build(previous, previousGraph) || !build(current, currentGraph)) return;

    pf_ProblemInput_ChangeSet changes;
    changes.modelLogicChanged = true;
    changes.affectedModelIds.insert("leaf_model");

    std::vector<std::string> walkNotes;
    const std::vector<pf_Submit_Flow::RepublishEntry> republish =
        pf_Submit_Flow::computeRepublishSet(
            current, previous, previousGraph, currentGraph, changes, walkNotes);

    for (const std::string& note : walkNotes) std::cout << "      walk: " << note << "\n";
    std::cout << "      set size " << republish.size() << ":";
    for (const pf_Submit_Flow::RepublishEntry& entry : republish)
    {
        std::cout << " {" << entry.nodeId << " " << entry.role << " " << entry.reason
                  << " module " << entry.moduleId << "}";
    }
    std::cout << "\n";

    bool namesLeaf = false;
    for (const pf_Submit_Flow::RepublishEntry& entry : republish)
    {
        if (entry.nodeId == "leaf" && entry.role == "subprob_module" && entry.reason == "changed"
            && entry.moduleId != 0ULL)
        {
            namesLeaf = true;
        }
    }
    check(!republish.empty(), label + ": the republish set is not empty");
    check(namesLeaf, label + ": the set names the edited leaf's subproblem module");
}

// An update that edits ONLY a child's policy block -- the
// block the PARENT's acting stamps mirror (pf_ProblemGraph_Builder: the
// speculation mirror and the certification policy mirror, both stamped on the
// master module and keyed by the child's service id). The parent executes the
// policy, so the parent is what the set must name.
void runPolicyEdit(bool speculation)
{
    const std::string label = speculation
        ? "PRICE: the leaf's solver.speculation block is edited"
        : "PRICE: the leaf's solver.guarantee.certification mode sampled -> always";
    std::cout << "-- " << label << "\n";

    pf_ProblemDefinition previous = makeTwoNodeProblem(false, "# leaf r0\n");
    pf_ProblemDefinition current = makeTwoNodeProblem(false, "# leaf r0\n");
    pf_ProblemServiceBindingSpec& before =
        previous.nodes.at("leaf").services.at(pf_ServiceRole::PriceSubproblem);
    pf_ProblemServiceBindingSpec& after =
        current.nodes.at("leaf").services.at(pf_ServiceRole::PriceSubproblem);
    if (speculation)
    {
        before.solver.speculation.present = true;
        before.solver.speculation.columns = 2U;
        before.solver.speculation.epsilon = 0.01;
        before.solver.speculation.seed = 7U;
        after.solver.speculation = before.solver.speculation;
        after.solver.speculation.columns = 3U;
    }
    else
    {
        before.solver.guarantee.present = true;
        before.solver.guarantee.certification.present = true;
        before.solver.guarantee.certification.mode = "sampled";
        before.solver.guarantee.certification.hasSampleRate = true;
        before.solver.guarantee.certification.sampleRate = 0.5;
        before.solver.guarantee.certification.seed = 1U;
        after.solver.guarantee = before.solver.guarantee;
        after.solver.guarantee.certification.mode = "always";
        after.solver.guarantee.certification.hasSampleRate = false;
        after.solver.guarantee.certification.sampleRate = 0.0;
    }

    pf_ProblemGraph previousGraph;
    pf_ProblemGraph currentGraph;
    if (!build(previous, previousGraph) || !build(current, currentGraph)) return;

    // What pf_ProblemInput_Manager derives from a patch under
    // /topology/nodes/leaf/services/priceSubproblem/solver/...
    pf_ProblemInput_ChangeSet changes;
    changes.topologyChanged = true;
    changes.affectedNodeIds.insert("leaf");

    std::vector<std::string> walkNotes;
    const std::vector<pf_Submit_Flow::RepublishEntry> republish =
        pf_Submit_Flow::computeRepublishSet(
            current, previous, previousGraph, currentGraph, changes, walkNotes);

    for (const std::string& note : walkNotes) std::cout << "      walk: " << note << "\n";
    std::cout << "      set size " << republish.size() << ":";
    bool namesParent = false;
    for (const pf_Submit_Flow::RepublishEntry& entry : republish)
    {
        std::cout << " {" << entry.nodeId << " " << entry.role << " " << entry.reason
                  << " module " << entry.moduleId << "}";
        if (entry.nodeId == "root" && entry.role == "rmp_module" && entry.moduleId != 0ULL)
        {
            namesParent = true;
        }
    }
    std::cout << "\n";
    check(namesParent, label + ": the set names the PARENT's rmp_module (the policy's executor)");
}

// THE EXECUTION CHANGE AND THE WINDOW.
//
// The update's two builds take the options pf_Submit_Flow::runUpdate() gives
// them; updateOptions() is that option set, and the submission's is
// submitOptions(): the window the submit build stamps on every master
// (pf_Submit_Flow.cpp). The update's carries
// the document's window too, by pf_Submit_Flow::updateResultsWindowOf().
pf_ProblemGraph_BuildOptions updateOptions(const pf_ProblemDefinition& problem)
{
    pf_ProblemGraph_BuildOptions options = makeOptions();
    options.attachSolveCommand = false;
    options.resultsWaitSeconds = pf_Submit_Flow::updateResultsWindowOf(problem);
    return options;
}

pf_ProblemGraph_BuildOptions submitOptions(const pf_ProblemDefinition& problem)
{
    pf_ProblemGraph_BuildOptions options = makeOptions();
    options.resultsWaitSeconds = static_cast<long>(problem.execution.results.waitSeconds);
    return options;
}

bool buildWith(const pf_ProblemDefinition& problem,
               const pf_ProblemGraph_BuildOptions& options,
               pf_ProblemGraph& graph)
{
    pf_ProblemGraph_Builder builder;
    pf_ProblemInput_Report report;
    const pf_Status status = builder.build(problem, options, graph, report);
    check(status.ok(), problem.problemId + ": the graph builds without DDS"
                           + (status.ok() ? std::string() : " -- " + report.toText()));
    return status.ok();
}

std::string rootAttribute(const pf_ProblemGraph& graph, const std::string& name)
{
    const auto found = graph.masterByServiceKey.find(
        pf_ProblemGraph_Builder::placementKey("root", pf_ServiceRole::PriceMaster));
    if (found == graph.masterByServiceKey.end() || found->second == nullptr) return "<no master>";
    for (const std::pair<std::string, std::string>& attribute : found->second->getAttributes())
    {
        if (attribute.first == name) return attribute.second;
    }
    return "<absent>";
}

// One update whose ONLY change is under /execution, built as runUpdate()
// builds it, and the set it resolves.
std::vector<pf_Submit_Flow::RepublishEntry> runExecutionEdit(
    const std::string& label,
    pf_ProblemDefinition& previous,
    pf_ProblemDefinition& current,
    const std::string& pointer)
{
    std::cout << "-- " << label << "\n";
    pf_ProblemGraph previousGraph;
    pf_ProblemGraph currentGraph;
    if (!buildWith(previous, updateOptions(previous), previousGraph)
        || !buildWith(current, updateOptions(current), currentGraph))
    {
        return {};
    }

    // What pf_ProblemInput_Manager derives from a merge patch under /execution.
    pf_ProblemInput_ChangeSet changes;
    changes.executionChanged = true;
    changes.changedPointers.push_back(pointer);

    std::vector<std::string> walkNotes;
    const std::vector<pf_Submit_Flow::RepublishEntry> republish =
        pf_Submit_Flow::computeRepublishSet(
            current, previous, previousGraph, currentGraph, changes, walkNotes);
    for (const std::string& note : walkNotes) std::cout << "      walk: " << note << "\n";
    std::cout << "      set size " << republish.size() << ":";
    for (const pf_Submit_Flow::RepublishEntry& entry : republish)
    {
        std::cout << " {" << entry.nodeId << " " << entry.role << " " << entry.reason
                  << " module " << entry.moduleId << "}";
    }
    std::cout << "\n";
    return republish;
}

bool namesRootFor(const std::vector<pf_Submit_Flow::RepublishEntry>& republish, const std::string& reason)
{
    for (const pf_Submit_Flow::RepublishEntry& entry : republish)
    {
        if (entry.nodeId == "root" && entry.role == "rmp_module" && entry.reason == reason
            && entry.moduleId != 0ULL)
        {
            return true;
        }
    }
    return false;
}

void runExecutionEdits()
{
    // The shipped example's change, execution.timeLimitSeconds,
    // which the builder stamps on the ROOT as pf.execution.time_limit_seconds.
    {
        pf_ProblemDefinition previous = makeTwoNodeProblem(false, "# leaf r0\n");
        pf_ProblemDefinition current = makeTwoNodeProblem(false, "# leaf r0\n");
        current.execution.timeLimitSeconds = 90.0;
        const std::vector<pf_Submit_Flow::RepublishEntry> republish = runExecutionEdit(
            "EXECUTION: timeLimitSeconds 0 -> 90 (the shipped example's change)",
            previous, current, "/execution/timeLimitSeconds");
        check(republish.size() == 1U && namesRootFor(republish, "execution_changed"),
              "EXECUTION timeLimitSeconds: the set is exactly the root's rmp_module, reason execution_changed");
    }
    // execution.maxIterations, the root's pf.execution.max_iterations.
    {
        pf_ProblemDefinition previous = makeTwoNodeProblem(false, "# leaf r0\n");
        pf_ProblemDefinition current = makeTwoNodeProblem(false, "# leaf r0\n");
        previous.execution.maxIterations = 50U;
        current.execution.maxIterations = 2U;
        const std::vector<pf_Submit_Flow::RepublishEntry> republish = runExecutionEdit(
            "EXECUTION: maxIterations 50 -> 2",
            previous, current, "/execution/maxIterations");
        check(republish.size() == 1U && namesRootFor(republish, "execution_changed"),
              "EXECUTION maxIterations: the set is exactly the root's rmp_module, reason execution_changed");
    }
    // A key no node reads -- convergenceTolerance -- names nothing.
    {
        pf_ProblemDefinition previous = makeTwoNodeProblem(true, "# leaf r0\n");
        pf_ProblemDefinition current = makeTwoNodeProblem(true, "# leaf r0\n");
        current.execution.convergenceTolerance = 1e-5;
        const std::vector<pf_Submit_Flow::RepublishEntry> republish = runExecutionEdit(
            "EXECUTION (control): convergenceTolerance 1e-6 -> 1e-5, read by no node",
            previous, current, "/execution/convergenceTolerance");
        check(republish.empty(), "EXECUTION convergenceTolerance: the set is EMPTY (no node reads it)");
    }
    // The window. The update build stamps the document's window on
    // every master exactly as the submit build does, so a changed window is a
    // changed master stamp and an unchanged one changes nothing.
    {
        pf_ProblemDefinition previous = makeTwoNodeProblem(false, "# leaf r0\n");
        pf_ProblemDefinition current = makeTwoNodeProblem(false, "# leaf r0\n");
        previous.execution.results.waitSeconds = 900U;
        current.execution.results.waitSeconds = 600U;
        std::cout << "-- WINDOW: the stamp each build puts on the root master\n";
        pf_ProblemGraph submitGraph;
        pf_ProblemGraph updateGraph;
        if (buildWith(current, submitOptions(current), submitGraph)
            && buildWith(current, updateOptions(current), updateGraph))
        {
            const std::string submitStamp = rootAttribute(submitGraph, "pf.results.waitSeconds");
            const std::string updateStamp = rootAttribute(updateGraph, "pf.results.waitSeconds");
            std::cout << "      submit build: pf.results.waitSeconds=" << submitStamp << "\n"
                      << "      update build: pf.results.waitSeconds=" << updateStamp << "\n";
            check(submitStamp == "600", "WINDOW: the submit build stamps pf.results.waitSeconds=600 (control)");
            check(updateStamp == "600", "WINDOW: the update build stamps pf.results.waitSeconds=600, the document's");
        }
        const std::vector<pf_Submit_Flow::RepublishEntry> republish = runExecutionEdit(
            "EXECUTION: results.waitSeconds 900 -> 600",
            previous, current, "/execution/results/waitSeconds");
        check(republish.size() == 1U && namesRootFor(republish, "execution_changed"),
              "EXECUTION results.waitSeconds: the set is exactly the root's rmp_module, reason execution_changed");
    }
    // An unchanged window changes no stamp: a leaf edit resolves the set
    // it resolved before the window is stamped (the leaf and its parent).
    {
        pf_ProblemDefinition previous = makeTwoNodeProblem(false, "# leaf r0\n");
        pf_ProblemDefinition current = makeTwoNodeProblem(false, "# leaf r1, one coefficient moved\n");
        std::cout << "-- WINDOW (control): a leaf edit under an unchanged window\n";
        pf_ProblemGraph previousGraph;
        pf_ProblemGraph currentGraph;
        if (buildWith(previous, updateOptions(previous), previousGraph)
            && buildWith(current, updateOptions(current), currentGraph))
        {
            pf_ProblemInput_ChangeSet changes;
            changes.modelLogicChanged = true;
            changes.affectedModelIds.insert("leaf_model");
            std::vector<std::string> walkNotes;
            const std::vector<pf_Submit_Flow::RepublishEntry> republish =
                pf_Submit_Flow::computeRepublishSet(
                    current, previous, previousGraph, currentGraph, changes, walkNotes);
            bool executionNamed = false;
            for (const pf_Submit_Flow::RepublishEntry& entry : republish)
            {
                if (entry.reason == "execution_changed") executionNamed = true;
            }
            std::cout << "      set size " << republish.size() << "\n";
            check(republish.size() == 2U && namesRootFor(republish, "stub_changed") && !executionNamed,
                  "WINDOW (control): the leaf edit names the leaf and its parent (stub_changed), nothing execution_changed");
        }
    }
}

// THE DOCUMENT'S TIME LIMIT REACHES EVERY NODE
// THAT READS IT. pf003m's shape reduced: a root price master over ONE
// Dantzig-Wolfe mid (both its roles on 1048) over one leaf. The builder
// stamps execution.timeLimitSeconds on the root and on the mid's master, so
// an update of it alone names both, reason execution_changed, and no leaf.
pf_ProblemDefinition makeMidProblem()
{
    pf_ProblemDefinition problem;
    problem.problemId = "republish_mid";
    problem.version = "1.0.0";
    problem.rootNodeId = "root";
    problem.models.emplace("master_model", makeModel("master_model", "# master\n"));
    problem.models.emplace("mid_model", makeModel("mid_model", "# mid\n"));
    problem.models.emplace("leaf_model", makeModel("leaf_model", "# leaf\n"));

    pf_ProblemNodeSpec root;
    root.id = "root";
    root.role = pf_ProblemNodeRole::Master;
    root.level = 0U;
    root.services.emplace(pf_ServiceRole::PriceMaster,
                          makeService(pf_ServiceRole::PriceMaster, "master_model", 1038U));
    problem.nodes.emplace(root.id, root);

    pf_ProblemNodeSpec mid;
    mid.id = "mid";
    mid.role = pf_ProblemNodeRole::Mid;
    mid.level = 1U;
    mid.services.emplace(pf_ServiceRole::PriceMaster,
                         makeService(pf_ServiceRole::PriceMaster, "mid_model", 1048U));
    mid.services.emplace(pf_ServiceRole::PriceSubproblem,
                         makeService(pf_ServiceRole::PriceSubproblem, "leaf_model", 1048U));
    problem.nodes.emplace(mid.id, mid);

    pf_ProblemNodeSpec leaf;
    leaf.id = "leaf";
    leaf.role = pf_ProblemNodeRole::Subproblem;
    leaf.level = 2U;
    leaf.services.emplace(pf_ServiceRole::PriceSubproblem,
                          makeService(pf_ServiceRole::PriceSubproblem, "leaf_model", 20048U));
    problem.nodes.emplace(leaf.id, leaf);

    const char* const ends[2][3] = {{"root_to_mid", "root", "mid"}, {"mid_to_leaf", "mid", "leaf"}};
    for (const auto& end : ends)
    {
        pf_ProblemBoundarySpec boundary;
        boundary.id = end[0];
        boundary.parentNodeId = end[1];
        boundary.childNodeId = end[2];
        boundary.paradigm = pf_DecompositionParadigm::PriceDirected;
        boundary.binding = pf_DecompositionBinding::DantzigWolfe;
        problem.boundaries.emplace(boundary.id, boundary);
    }
    return problem;
}

void runDocumentLimitEdit()
{
    pf_ProblemDefinition previous = makeMidProblem();
    pf_ProblemDefinition current = makeMidProblem();
    current.execution.timeLimitSeconds = 90.0;
    const std::vector<pf_Submit_Flow::RepublishEntry> republish = runExecutionEdit(
        "EXECUTION: timeLimitSeconds 0 -> 90 over a Dantzig-Wolfe mid",
        previous, current, "/execution/timeLimitSeconds");
    bool midNamed = false;
    bool leafNamed = false;
    for (const pf_Submit_Flow::RepublishEntry& entry : republish)
    {
        if (entry.nodeId == "mid" && entry.role == "mid_rmp_module" && entry.reason == "execution_changed"
            && entry.moduleId != 0ULL)
        {
            midNamed = true;
        }
        if (entry.nodeId == "leaf") leafNamed = true;
    }
    check(republish.size() == 2U && namesRootFor(republish, "execution_changed") && midNamed && !leafNamed,
          "EXECUTION timeLimitSeconds over a mid: the set is the root's rmp_module and the mid's "
          "mid_rmp_module, both execution_changed, no leaf");
}

// THE STAMPS. Two leaf bindings naming one
// template (leaf_model), placed on 20048 and 20038, as tests/fixtures/bh2/
// limits-resolve is: the template default 7, binding B 3, binding A's instance
// 20048 -> 2. The builder stamps each child's resolved reply limit on the
// PARENT's module per child service id, with its source; a document declaring
// nothing stamps nothing; an instance override naming an unplaced id is refused.
pf_ProblemDefinition makeTwoLeafProblem()
{
    pf_ProblemDefinition problem;
    problem.problemId = "limits_resolve";
    problem.version = "1.0.0";
    problem.rootNodeId = "root";
    problem.models.emplace("master_model", makeModel("master_model", "# master\n"));
    problem.models.emplace("leaf_model", makeModel("leaf_model", "# leaf\n"));

    pf_ProblemNodeSpec root;
    root.id = "root";
    root.role = pf_ProblemNodeRole::Master;
    root.level = 0U;
    root.services.emplace(pf_ServiceRole::PriceMaster,
                          makeService(pf_ServiceRole::PriceMaster, "master_model", 1038U));
    problem.nodes.emplace(root.id, root);

    const char* leafIds[2] = {"leaf_a", "leaf_b"};
    const std::uint64_t serviceIds[2] = {20048U, 20038U};
    for (int index = 0; index < 2; ++index)
    {
        pf_ProblemNodeSpec leaf;
        leaf.id = leafIds[index];
        leaf.role = pf_ProblemNodeRole::Subproblem;
        leaf.level = 1U;
        leaf.services.emplace(pf_ServiceRole::PriceSubproblem,
                              makeService(pf_ServiceRole::PriceSubproblem, "leaf_model", serviceIds[index]));
        problem.nodes.emplace(leaf.id, leaf);

        pf_ProblemBoundarySpec boundary;
        boundary.id = std::string("root_to_") + leafIds[index];
        boundary.parentNodeId = "root";
        boundary.childNodeId = leafIds[index];
        boundary.paradigm = pf_DecompositionParadigm::PriceDirected;
        boundary.binding = pf_DecompositionBinding::DantzigWolfe;
        problem.boundaries.emplace(boundary.id, boundary);
    }
    return problem;
}

pf_SolverLimits& leafLimits(pf_ProblemDefinition& problem, const std::string& leafId)
{
    return problem.nodes.at(leafId).services.at(pf_ServiceRole::PriceSubproblem).solver.limits;
}

void declareR4(pf_ProblemDefinition& problem, bool bindingB)
{
    pf_ProblemModelSpec& model = problem.models.at("leaf_model");
    model.limitsPresent = true;
    model.limits.hasReplyTimeoutSeconds = true;
    model.limits.replyTimeoutSeconds = 7U;
    pf_SolverLimits& a = leafLimits(problem, "leaf_a");
    a.present = true;
    pf_LimitValues instance;
    instance.hasReplyTimeoutSeconds = true;
    instance.replyTimeoutSeconds = 2U;
    a.perServiceId[20048U] = instance;
    if (bindingB)
    {
        pf_SolverLimits& b = leafLimits(problem, "leaf_b");
        b.present = true;
        b.values.hasReplyTimeoutSeconds = true;
        b.values.replyTimeoutSeconds = 3U;
    }
}

std::string limitsStampsOfEveryModule(const pf_ProblemGraph& graph)
{
    std::string text;
    for (const auto& master : graph.masterByServiceKey)
    {
        if (master.second == nullptr) continue;
        for (const std::pair<std::string, std::string>& attribute : master.second->getAttributes())
        {
            if (attribute.first.compare(0U, 10U, "pf.limits.") == 0) text += attribute.first + "=" + attribute.second + " ";
        }
    }
    for (const auto& child : graph.subproblemByServiceKey)
    {
        if (child.second == nullptr) continue;
        for (const std::pair<std::string, std::string>& attribute : child.second->getAttributes())
        {
            if (attribute.first.compare(0U, 10U, "pf.limits.") == 0) text += attribute.first + "=" + attribute.second + " ";
        }
    }
    return text;
}

void runLimitsStamps()
{
    std::cout << "-- LIMITS (R4): the resolution, stamped on the parent per child service id\n";
    {
        pf_ProblemDefinition problem = makeTwoLeafProblem();
        declareR4(problem, true);
        pf_ProblemGraph graph;
        if (build(problem, graph))
        {
            std::cout << "      stamps: " << limitsStampsOfEveryModule(graph) << "\n";
            check(rootAttribute(graph, "pf.limits.20048.replyTimeoutSeconds") == "2"
                      && rootAttribute(graph, "pf.limits.20048.replyTimeoutSource") == "instance",
                  "LIMITS: 20048 resolves its instance override, 2 (source instance)");
            check(rootAttribute(graph, "pf.limits.20038.replyTimeoutSeconds") == "3"
                      && rootAttribute(graph, "pf.limits.20038.replyTimeoutSource") == "binding",
                  "LIMITS: 20038 resolves its binding, 3 (source binding)");
            check(rootAttribute(graph, "pf.limits.readinessSeconds") == "<absent>",
                  "LIMITS: no readiness declared, none stamped on the root");
            bool leafCarries = false;
            for (const auto& child : graph.subproblemByServiceKey)
            {
                for (const auto& attribute : child.second->getAttributes())
                {
                    if (attribute.first.compare(0U, 10U, "pf.limits.") == 0) leafCarries = true;
                }
            }
            check(!leafCarries, "LIMITS: nothing is stamped on a leaf's module (no leaf reads a limit)");
        }
    }
    {
        pf_ProblemDefinition problem = makeTwoLeafProblem();
        declareR4(problem, false);
        pf_ProblemGraph graph;
        if (build(problem, graph))
        {
            check(rootAttribute(graph, "pf.limits.20038.replyTimeoutSeconds") == "7"
                      && rootAttribute(graph, "pf.limits.20038.replyTimeoutSource") == "model",
                  "LIMITS: a binding declaring nothing inherits the template's 7 (source model)");
        }
    }
    {
        pf_ProblemDefinition problem = makeTwoLeafProblem();
        pf_ProblemGraph graph;
        if (build(problem, graph))
        {
            check(limitsStampsOfEveryModule(graph).empty(),
                  "LIMITS: a document declaring no limit stamps no pf.limits. attribute on any module");
        }
    }
    {
        pf_ProblemDefinition problem = makeTwoLeafProblem();
        pf_SolverLimits& root = problem.nodes.at("root").services.at(pf_ServiceRole::PriceMaster).solver.limits;
        root.present = true;
        root.values.hasReadinessSeconds = true;
        root.values.readinessSeconds = 5U;
        pf_ProblemGraph graph;
        if (build(problem, graph))
        {
            check(rootAttribute(graph, "pf.limits.readinessSeconds") == "5"
                      && rootAttribute(graph, "pf.limits.readinessSource") == "binding",
                  "LIMITS: the root's own readiness 5 is stamped on its own module (source binding)");
            check(rootAttribute(graph, "pf.limits.innerIterationBound") == "<absent>",
                  "LIMITS: no inner bound on a root (only a mid's master carries one)");
        }
    }
    {
        pf_ProblemDefinition problem = makeTwoLeafProblem();
        declareR4(problem, true);
        pf_LimitValues stray;
        stray.hasReplyTimeoutSeconds = true;
        stray.replyTimeoutSeconds = 2U;
        leafLimits(problem, "leaf_a").perServiceId[20038U] = stray;
        pf_ProblemGraph graph;
        pf_ProblemGraph_Builder builder;
        pf_ProblemInput_Report report;
        const pf_Status status = builder.build(problem, makeOptions(), graph, report);
        bool named = false;
        for (const auto& diagnostic : report.diagnostics())
        {
            if (diagnostic.code == "limits.service_id_not_placed") named = true;
        }
        std::cout << "      unplaced: " << report.toText();
        check(!status.ok() && named,
              "LIMITS: perServiceId naming 20038 on a binding placed on 20048 is refused (limits.service_id_not_placed)");
    }
}

// THE REPUBLISH. A limits-only update names the
// masters whose limits stamps moved, reason limits_changed, and nothing else:
// the child whose binding carries the limit compiles what it compiled.
std::vector<pf_Submit_Flow::RepublishEntry> runLimitsChange(
    const std::string& label,
    const pf_ProblemDefinition& previous,
    const pf_ProblemDefinition& current,
    const pf_ProblemInput_ChangeSet& changes)
{
    std::cout << "-- " << label << "\n";
    pf_ProblemGraph previousGraph;
    pf_ProblemGraph currentGraph;
    if (!build(previous, previousGraph) || !build(current, currentGraph)) return {};
    std::vector<std::string> walkNotes;
    const std::vector<pf_Submit_Flow::RepublishEntry> republish =
        pf_Submit_Flow::computeRepublishSet(current, previous, previousGraph, currentGraph, changes, walkNotes);
    for (const std::string& note : walkNotes) std::cout << "      walk: " << note << "\n";
    std::cout << "      set size " << republish.size() << ":";
    for (const pf_Submit_Flow::RepublishEntry& entry : republish)
    {
        std::cout << " {" << entry.nodeId << " " << entry.role << " " << entry.reason << "}";
    }
    std::cout << "\n";
    return republish;
}

void runLimitsEdits()
{
    // R5: nb_leaf_a's binding 3 -> 4 (tests/fixtures/bh2/limits-reply/update_reply_4.json's change).
    {
        pf_ProblemDefinition previous = makeTwoLeafProblem();
        pf_ProblemDefinition current = makeTwoLeafProblem();
        for (pf_ProblemDefinition* problem : {&previous, &current})
        {
            pf_SolverLimits& a = leafLimits(*problem, "leaf_a");
            a.present = true;
            a.values.hasReplyTimeoutSeconds = true;
            a.values.replyTimeoutSeconds = (problem == &previous) ? 3U : 4U;
        }
        pf_ProblemInput_ChangeSet changes;   // a patch under /topology/nodes/leaf_a/.../solver/limits
        changes.topologyChanged = true;
        changes.affectedNodeIds.insert("leaf_a");
        const std::vector<pf_Submit_Flow::RepublishEntry> republish =
            runLimitsChange("LIMITS (R5): leaf_a's replyTimeoutSeconds 3 -> 4", previous, current, changes);
        check(republish.size() == 1U && namesRootFor(republish, "limits_changed"),
              "LIMITS: the set is exactly the parent's rmp_module, reason limits_changed (the leaf is not republished)");
    }
    // The template default 7 -> 8: every binding inheriting it moves its parent's stamp.
    {
        pf_ProblemDefinition previous = makeTwoLeafProblem();
        pf_ProblemDefinition current = makeTwoLeafProblem();
        for (pf_ProblemDefinition* problem : {&previous, &current})
        {
            pf_ProblemModelSpec& model = problem->models.at("leaf_model");
            model.limitsPresent = true;
            model.limits.hasReplyTimeoutSeconds = true;
            model.limits.replyTimeoutSeconds = (problem == &previous) ? 7U : 8U;
        }
        pf_ProblemInput_ChangeSet changes;   // a patch under /resources/models/leaf_model/limits
        changes.modelLogicChanged = true;
        changes.affectedModelIds.insert("leaf_model");
        const std::vector<pf_Submit_Flow::RepublishEntry> republish =
            runLimitsChange("LIMITS: the template's replyTimeoutSeconds 7 -> 8", previous, current, changes);
        check(republish.size() == 1U && namesRootFor(republish, "limits_changed"),
              "LIMITS: a template limit names the parent alone, limits_changed; neither leaf is republished");
    }
    // An update that declares nothing new republishes nothing.
    {
        pf_ProblemDefinition previous = makeTwoLeafProblem();
        declareR4(previous, true);
        pf_ProblemDefinition current = previous;
        pf_ProblemInput_ChangeSet changes;
        changes.topologyChanged = true;
        changes.affectedNodeIds.insert("leaf_b");
        const std::vector<pf_Submit_Flow::RepublishEntry> republish =
            runLimitsChange("LIMITS: an update restating leaf_b's limit", previous, current, changes);
        check(republish.empty(), "LIMITS: an update that declares nothing new republishes nothing");
    }
    // Control: a limit AND a model edit on one leaf -- the leaf is still changed.
    {
        pf_ProblemDefinition previous = makeTwoLeafProblem();
        pf_ProblemDefinition current = makeTwoLeafProblem();
        current.models.at("leaf_model") = makeModel("leaf_model", "# leaf, one coefficient moved\n");
        pf_SolverLimits& a = leafLimits(current, "leaf_a");
        a.present = true;
        a.values.hasReplyTimeoutSeconds = true;
        a.values.replyTimeoutSeconds = 4U;
        pf_ProblemInput_ChangeSet changes;
        changes.modelLogicChanged = true;
        changes.affectedModelIds.insert("leaf_model");
        changes.affectedNodeIds.insert("leaf_a");
        const std::vector<pf_Submit_Flow::RepublishEntry> republish =
            runLimitsChange("LIMITS (control): a model edit beside a limit", previous, current, changes);
        bool leafChanged = false;
        for (const pf_Submit_Flow::RepublishEntry& entry : republish)
        {
            if (entry.nodeId == "leaf_a" && entry.reason == "changed") leafChanged = true;
        }
        check(leafChanged && namesRootFor(republish, "stub_changed"),
              "LIMITS (control): a leaf whose model changed is still changed, its parent stub_changed");
    }
}

std::string moduleAttribute(const pf_ProblemGraph& graph, const std::string& nodeId, pf_ServiceRole role,
                            const std::string& name)
{
    const std::string key = pf_ProblemGraph_Builder::placementKey(nodeId, role);
    const bool master = role == pf_ServiceRole::PriceMaster || role == pf_ServiceRole::ResourceMaster;
    std::vector<std::pair<std::string, std::string>> attributes;
    if (master)
    {
        const auto found = graph.masterByServiceKey.find(key);
        if (found == graph.masterByServiceKey.end() || found->second == nullptr) return "<no module>";
        attributes = found->second->getAttributes();
    }
    else
    {
        const auto found = graph.subproblemByServiceKey.find(key);
        if (found == graph.subproblemByServiceKey.end() || found->second == nullptr) return "<no module>";
        attributes = found->second->getAttributes();
    }
    for (const std::pair<std::string, std::string>& attribute : attributes)
    {
        if (attribute.first == name) return attribute.second;
    }
    return "<absent>";
}

// THE LEAF'S OWN STAMP. A leaf's engine limit is
// stamped on the LEAF's module (the leaf's engine reads it), resolved for its
// one placed id; a leaf placed on several ids carries the binding's value and
// each differing instance override under its id; a local leaf, priced in its
// parent's process, carries none.
void runLeafEngineStamps()
{
    std::cout << "-- LIMITS: the engine limit, stamped on the leaf's own module\n";
    {
        pf_ProblemDefinition problem = makeTwoLeafProblem();
        pf_SolverLimits& a = leafLimits(problem, "leaf_a");
        a.present = true;
        a.values.hasEngineTimeLimitSeconds = true;
        a.values.engineTimeLimitSeconds = 2U;
        pf_ProblemGraph graph;
        if (build(problem, graph))
        {
            std::cout << "      stamps: " << limitsStampsOfEveryModule(graph) << "\n";
            check(moduleAttribute(graph, "leaf_a", pf_ServiceRole::PriceSubproblem,
                                  "pf.limits.engineTimeLimitSeconds") == "2"
                      && moduleAttribute(graph, "leaf_a", pf_ServiceRole::PriceSubproblem,
                                         "pf.limits.engineTimeLimitSource") == "binding",
                  "LIMITS: leaf_a's own module carries its engine limit 2 (source binding)");
            check(moduleAttribute(graph, "leaf_b", pf_ServiceRole::PriceSubproblem,
                                  "pf.limits.engineTimeLimitSeconds") == "<absent>",
                  "LIMITS: leaf_b declares none and carries none");
            check(rootAttribute(graph, "pf.limits.engineTimeLimitSeconds") == "<absent>",
                  "LIMITS: the engine limit is not a master's stamp");
        }
    }
    {
        pf_ProblemDefinition problem = makeTwoLeafProblem();
        pf_ProblemServiceBindingSpec& leaf = problem.nodes.at("leaf_a").services.at(pf_ServiceRole::PriceSubproblem);
        leaf.placement.explicitServiceIds.push_back(20058U);
        leaf.solver.limits.present = true;
        leaf.solver.limits.values.hasEngineTimeLimitSeconds = true;
        leaf.solver.limits.values.engineTimeLimitSeconds = 2U;
        pf_LimitValues instance;
        instance.hasEngineTimeLimitSeconds = true;
        instance.engineTimeLimitSeconds = 5U;
        leaf.solver.limits.perServiceId[20058U] = instance;
        pf_ProblemGraph graph;
        if (build(problem, graph))
        {
            check(moduleAttribute(graph, "leaf_a", pf_ServiceRole::PriceSubproblem,
                                  "pf.limits.engineTimeLimitSeconds") == "2"
                      && moduleAttribute(graph, "leaf_a", pf_ServiceRole::PriceSubproblem,
                                         "pf.limits.20058.engineTimeLimitSeconds") == "5"
                      && moduleAttribute(graph, "leaf_a", pf_ServiceRole::PriceSubproblem,
                                         "pf.limits.20058.engineTimeLimitSource") == "instance"
                      && moduleAttribute(graph, "leaf_a", pf_ServiceRole::PriceSubproblem,
                                         "pf.limits.20048.engineTimeLimitSeconds") == "<absent>",
                  "LIMITS: a leaf on two ids carries the binding's 2 and 20058's own 5 under its id");
        }
    }
    {
        pf_ProblemDefinition problem = makeTwoLeafProblem();
        pf_SolverLimits& a = leafLimits(problem, "leaf_a");
        a.present = true;
        a.values.hasInnerTimeLimitSeconds = true;
        a.values.innerTimeLimitSeconds = 4U;
        pf_ProblemGraph graph;
        if (build(problem, graph))
        {
            check(limitsStampsOfEveryModule(graph).empty(),
                  "LIMITS: an inner time limit on a leaf is read by no wait and stamped nowhere");
        }
    }
}

// THE MIRRORS. A remote price child declaring a time limit and no reply limit
// has it mirrored on its parent for the derived bound; one declaring a reply
// limit has the reply limit alone (declared beats derived); a RESOURCE child's
// reply limit is mirrored as a price child's is.
void runLimitMirrors()
{
    std::cout << "-- LIMITS: the derived mirror and the resource mirror\n";
    {
        pf_ProblemDefinition problem = makeTwoLeafProblem();
        pf_SolverLimits& a = leafLimits(problem, "leaf_a");
        a.present = true;
        a.values.hasEngineTimeLimitSeconds = true;
        a.values.engineTimeLimitSeconds = 2U;
        pf_SolverLimits& b = leafLimits(problem, "leaf_b");
        b.present = true;
        b.values.hasEngineTimeLimitSeconds = true;
        b.values.engineTimeLimitSeconds = 2U;
        b.values.hasReplyTimeoutSeconds = true;
        b.values.replyTimeoutSeconds = 10U;
        pf_ProblemGraph graph;
        if (build(problem, graph))
        {
            std::cout << "      stamps: " << limitsStampsOfEveryModule(graph) << "\n";
            check(rootAttribute(graph, "pf.limits.20048.childTimeLimitSeconds") == "2"
                      && rootAttribute(graph, "pf.limits.20048.childTimeLimitSource") == "binding"
                      && rootAttribute(graph, "pf.limits.20048.replyTimeoutSeconds") == "<absent>",
                  "LIMITS: leaf_a's engine limit 2 is mirrored on the root for the derived bound");
            check(rootAttribute(graph, "pf.limits.20038.replyTimeoutSeconds") == "10"
                      && rootAttribute(graph, "pf.limits.20038.childTimeLimitSeconds") == "<absent>",
                  "LIMITS: leaf_b declares a reply limit, which beats the derived one: no mirror");
        }
    }
    {
        pf_ProblemDefinition problem = makeTwoNodeProblem(true, "# leaf\n");
        pf_SolverLimits& child =
            problem.nodes.at("leaf").services.at(pf_ServiceRole::ResourceSubproblem).solver.limits;
        child.present = true;
        child.values.hasReplyTimeoutSeconds = true;
        child.values.replyTimeoutSeconds = 3U;
        pf_ProblemGraph graph;
        if (build(problem, graph))
        {
            check(moduleAttribute(graph, "root", pf_ServiceRole::ResourceMaster,
                                  "pf.limits.10048.replyTimeoutSeconds") == "3"
                      && moduleAttribute(graph, "root", pf_ServiceRole::ResourceMaster,
                                         "pf.limits.10048.replyTimeoutSource") == "binding",
                  "LIMITS: a resource child's reply limit 3 is mirrored on its resource master");
        }
    }
    {
        // A resource child's ENGINE limit is stamped
        // on its own module (its recourse solve reads it) and, with no reply
        // limit, mirrored on its resource master for the derived bound.
        pf_ProblemDefinition problem = makeTwoNodeProblem(true, "# leaf\n");
        pf_SolverLimits& child =
            problem.nodes.at("leaf").services.at(pf_ServiceRole::ResourceSubproblem).solver.limits;
        child.present = true;
        child.values.hasEngineTimeLimitSeconds = true;
        child.values.engineTimeLimitSeconds = 2U;
        pf_ProblemGraph graph;
        if (build(problem, graph))
        {
            check(moduleAttribute(graph, "leaf", pf_ServiceRole::ResourceSubproblem,
                                  "pf.limits.engineTimeLimitSeconds") == "2"
                      && moduleAttribute(graph, "leaf", pf_ServiceRole::ResourceSubproblem,
                                         "pf.limits.engineTimeLimitSource") == "binding",
                  "LIMITS: a resource child's engine limit 2 is stamped on its own module");
            check(moduleAttribute(graph, "root", pf_ServiceRole::ResourceMaster,
                                  "pf.limits.10048.childTimeLimitSeconds") == "2"
                      && moduleAttribute(graph, "root", pf_ServiceRole::ResourceMaster,
                                         "pf.limits.10048.replyTimeoutSeconds") == "<absent>",
                  "LIMITS: with no reply limit it is mirrored on the resource master (derived)");
        }
    }
}

// A LIMITS-ONLY UPDATE OF A LEAF'S ENGINE LIMIT
// republishes the leaf, reason limits_changed. Under a declared reply limit
// the leaf alone; with none, the parent's derived mirror moves as well and
// the parent is named beside it -- its wait reads the derived bound.
void runLeafLimitEdits()
{
    for (int declaredReply = 0; declaredReply < 2; ++declaredReply)
    {
        pf_ProblemDefinition previous = makeTwoLeafProblem();
        pf_ProblemDefinition current = makeTwoLeafProblem();
        for (pf_ProblemDefinition* problem : {&previous, &current})
        {
            pf_SolverLimits& a = leafLimits(*problem, "leaf_a");
            a.present = true;
            a.values.hasEngineTimeLimitSeconds = true;
            a.values.engineTimeLimitSeconds = (problem == &previous) ? 2U : 3U;
            if (declaredReply == 1)
            {
                a.values.hasReplyTimeoutSeconds = true;
                a.values.replyTimeoutSeconds = 10U;
            }
        }
        pf_ProblemInput_ChangeSet changes;   // a patch under /topology/nodes/leaf_a/.../solver/limits
        changes.topologyChanged = true;
        changes.affectedNodeIds.insert("leaf_a");
        const std::vector<pf_Submit_Flow::RepublishEntry> republish = runLimitsChange(
            declaredReply ? "LIMITS (R5): leaf_a's engine limit 2 -> 3 under a declared reply limit"
                          : "LIMITS (R5): leaf_a's engine limit 2 -> 3, its parent's bound derived",
            previous, current, changes);
        bool leafNamed = false;
        for (const pf_Submit_Flow::RepublishEntry& entry : republish)
        {
            if (entry.nodeId == "leaf_a" && entry.role == "subprob_module" && entry.reason == "limits_changed")
                leafNamed = true;
        }
        if (declaredReply == 1)
        {
            check(republish.size() == 1U && leafNamed,
                  "LIMITS (R5): the leaf alone, subprob_module, reason limits_changed");
        }
        else
        {
            check(republish.size() == 2U && leafNamed && namesRootFor(republish, "limits_changed"),
                  "LIMITS (R5): the leaf and the root whose derived bound it moved, both limits_changed");
        }
    }
}

// A QUERY PLACEMENT'S RESOLVED IDS ARE
// A PLACEMENT. leaf_a placed by query, resolved to 20048, with a perServiceId
// naming 99999: refused at a live build (one carrying a submission token, as a
// submission's and an update's do), accepted at a dry run's (no token, which
// is where placeholder ids stand in).
void runQueryPlacementCheck()
{
    std::cout << "-- LIMITS (R6): perServiceId against a query placement's resolved ids\n";
    pf_ProblemDefinition problem = makeTwoLeafProblem();
    pf_ProblemServiceBindingSpec& leaf = problem.nodes.at("leaf_a").services.at(pf_ServiceRole::PriceSubproblem);
    leaf.placement.mode = pf_PlacementSpec::Mode::Query;
    leaf.placement.explicitServiceIds.clear();
    leaf.placement.query.count = 1U;
    pf_LimitValues stray;
    stray.hasReplyTimeoutSeconds = true;
    stray.replyTimeoutSeconds = 5U;
    leaf.solver.limits.present = true;
    leaf.solver.limits.perServiceId[99999U] = stray;

    for (int live = 0; live < 2; ++live)
    {
        pf_ProblemGraph_BuildOptions options = makeOptions();
        options.resolvedPlacements[pf_ProblemGraph_Builder::placementKey("leaf_a", pf_ServiceRole::PriceSubproblem)] =
            {20048U};
        if (live == 1) options.submissionToken = "limits2-r6-live";
        pf_ProblemGraph graph;
        pf_ProblemGraph_Builder builder;
        pf_ProblemInput_Report report;
        const pf_Status status = builder.build(problem, options, graph, report);
        bool named = false;
        for (const auto& diagnostic : report.diagnostics())
        {
            if (diagnostic.code == "limits.service_id_not_placed") named = true;
        }
        std::cout << "      " << (live ? "live" : "dry") << ": " << (status.ok() ? "built" : report.toText()) << "\n";
        if (live == 1)
        {
            check(!status.ok() && named,
                  "LIMITS (R6): at a live build, perServiceId 99999 against the query's resolved 20048 is refused");
        }
        else
        {
            check(status.ok() && !named,
                  "LIMITS (R6): with no token (a dry run's build) the query's ids are not checked");
        }
    }
}

} // namespace

// THE PRICING-CALL CEILING, stamped on EVERY master's
// module -- the root's and the mid's alike, where the inner bound is a mid's
// alone -- with its source word; a document declaring none stamps none on
// either; and the stamp is a limits stamp, compared as every limits stamp is,
// so a change to it names the master that adopts it, reason limits_changed.
std::string masterAttribute(const pf_ProblemGraph& graph, const std::string& nodeId, const std::string& name)
{
    const auto found = graph.masterByServiceKey.find(
        pf_ProblemGraph_Builder::placementKey(nodeId, pf_ServiceRole::PriceMaster));
    if (found == graph.masterByServiceKey.end() || found->second == nullptr) return "<no master>";
    for (const std::pair<std::string, std::string>& attribute : found->second->getAttributes())
    {
        if (attribute.first == name) return attribute.second;
    }
    return "<absent>";
}

void runPricingCeilingStamps()
{
    std::cout << "-- THE PRICING-CALL CEILING: stamped on the root's and the mid's master module\n";
    {
        pf_ProblemDefinition problem = makeMidProblem();
        pf_SolverLimits& root = problem.nodes.at("root").services.at(pf_ServiceRole::PriceMaster).solver.limits;
        root.present = true;
        root.values.hasPricingCallCeiling = true;
        root.values.pricingCallCeiling = 300U;
        pf_ProblemModelSpec& midModel = problem.models.at("mid_model");
        midModel.limitsPresent = true;
        midModel.limits.hasPricingCallCeiling = true;
        midModel.limits.pricingCallCeiling = 7000U;
        pf_ProblemGraph graph;
        if (build(problem, graph))
        {
            std::cout << "      stamps: " << limitsStampsOfEveryModule(graph) << "\n";
            check(rootAttribute(graph, "pf.limits.pricingCallCeiling") == "300"
                      && rootAttribute(graph, "pf.limits.pricingCallCeilingSource") == "binding",
                  "CEILING: the root's own 300 is stamped on the root's module (source binding)");
            check(masterAttribute(graph, "mid", "pf.limits.pricingCallCeiling") == "7000"
                      && masterAttribute(graph, "mid", "pf.limits.pricingCallCeilingSource") == "model",
                  "CEILING: the mid's 7000 from its model is stamped on the mid's master module (source model)");
        }
    }
    {
        pf_ProblemDefinition problem = makeMidProblem();
        pf_ProblemGraph graph;
        if (build(problem, graph))
        {
            check(rootAttribute(graph, "pf.limits.pricingCallCeiling") == "<absent>"
                      && masterAttribute(graph, "mid", "pf.limits.pricingCallCeiling") == "<absent>",
                  "CEILING: a document declaring none stamps none, on the root or on the mid");
        }
    }
    {
        pf_ProblemDefinition previous = makeMidProblem();
        pf_ProblemDefinition current = makeMidProblem();
        for (pf_ProblemDefinition* problem : {&previous, &current})
        {
            pf_SolverLimits& root = problem->nodes.at("root").services.at(pf_ServiceRole::PriceMaster).solver.limits;
            root.present = true;
            root.values.hasPricingCallCeiling = true;
            root.values.pricingCallCeiling = (problem == &previous) ? 300U : 400U;
        }
        pf_ProblemInput_ChangeSet changes;   // a patch under /topology/nodes/root/.../solver/limits
        changes.topologyChanged = true;
        changes.affectedNodeIds.insert("root");
        const std::vector<pf_Submit_Flow::RepublishEntry> republish =
            runLimitsChange("CEILING: the root's pricingCallCeiling 300 -> 400", previous, current, changes);
        check(republish.size() == 1U && namesRootFor(republish, "limits_changed"),
              "CEILING: the set is exactly the root's rmp_module, reason limits_changed (its stamp is a limits stamp)");
    }
}

// A root over two mids, each with a leaf of its own, and one more leaf whose boundary ("moving") joins it to
// \p movingParent: the shape of an update that moves a leaf from one mid to the other.
pf_ProblemDefinition makeTwoMidProblem(const std::string& movingParent)
{
    pf_ProblemDefinition problem;
    problem.problemId = "republish_move";
    problem.version = "1.0.0";
    problem.rootNodeId = "root";
    problem.models.emplace("master_model", makeModel("master_model", "# master\n"));
    problem.models.emplace("mid_model", makeModel("mid_model", "# mid\n"));
    problem.models.emplace("leaf_model", makeModel("leaf_model", "# leaf\n"));

    pf_ProblemNodeSpec root;
    root.id = "root";
    root.role = pf_ProblemNodeRole::Master;
    root.level = 0U;
    root.services.emplace(pf_ServiceRole::PriceMaster,
                          makeService(pf_ServiceRole::PriceMaster, "master_model", 1038U));
    problem.nodes.emplace(root.id, root);

    const std::pair<const char*, std::uint64_t> mids[2] = {{"mid_p", 1048U}, {"mid_q", 1058U}};
    for (const auto& m : mids)
    {
        pf_ProblemNodeSpec mid;
        mid.id = m.first;
        mid.role = pf_ProblemNodeRole::Mid;
        mid.level = 1U;
        mid.services.emplace(pf_ServiceRole::PriceMaster,
                             makeService(pf_ServiceRole::PriceMaster, "mid_model", m.second));
        mid.services.emplace(pf_ServiceRole::PriceSubproblem,
                             makeService(pf_ServiceRole::PriceSubproblem, "leaf_model", m.second));
        problem.nodes.emplace(mid.id, mid);
    }

    const std::pair<const char*, std::uint64_t> leaves[3] = {{"leaf_p", 20048U}, {"leaf_q", 20058U}, {"leaf_m", 20068U}};
    for (const auto& l : leaves)
    {
        pf_ProblemNodeSpec leaf;
        leaf.id = l.first;
        leaf.role = pf_ProblemNodeRole::Subproblem;
        leaf.level = 2U;
        leaf.services.emplace(pf_ServiceRole::PriceSubproblem,
                              makeService(pf_ServiceRole::PriceSubproblem, "leaf_model", l.second));
        problem.nodes.emplace(leaf.id, leaf);
    }

    const std::string ends[5][3] = {{"root_to_p", "root", "mid_p"}, {"root_to_q", "root", "mid_q"},
                                    {"p_to_leaf", "mid_p", "leaf_p"}, {"q_to_leaf", "mid_q", "leaf_q"},
                                    {"moving", movingParent, "leaf_m"}};
    for (const auto& end : ends)
    {
        pf_ProblemBoundarySpec boundary;
        boundary.id = end[0];
        boundary.parentNodeId = end[1];
        boundary.childNodeId = end[2];
        boundary.paradigm = pf_DecompositionParadigm::PriceDirected;
        boundary.binding = pf_DecompositionBinding::DantzigWolfe;
        problem.boundaries.emplace(boundary.id, boundary);
    }
    return problem;
}

// An update that moves one leaf's boundary from one mid to the other republishes both mids: the one the leaf joined
// and the one it left, whose model lost the child.
void runBoundaryMove()
{
    std::cout << "-- a leaf's boundary moved from mid_p to mid_q\n";
    const pf_ProblemDefinition previous = makeTwoMidProblem("mid_p");
    const pf_ProblemDefinition current = makeTwoMidProblem("mid_q");
    pf_ProblemGraph previousGraph;
    pf_ProblemGraph currentGraph;
    if (!buildWith(previous, updateOptions(previous), previousGraph)
        || !buildWith(current, updateOptions(current), currentGraph))
    {
        return;
    }
    // what pf_ProblemInput_Manager derives from a patch of the boundary's parent
    pf_ProblemInput_ChangeSet changes;
    changes.topologyChanged = true;
    changes.affectedBoundaryIds.insert("moving");
    changes.changedPointers.push_back("/topology/boundaries/moving/parentNodeId");
    std::vector<std::string> walkNotes;
    const std::vector<pf_Submit_Flow::RepublishEntry> republish =
        pf_Submit_Flow::computeRepublishSet(current, previous, previousGraph, currentGraph, changes, walkNotes);
    for (const std::string& note : walkNotes) std::cout << "      walk: " << note << "\n";
    bool joined = false;
    bool left = false;
    std::cout << "      set size " << republish.size() << ":";
    for (const pf_Submit_Flow::RepublishEntry& entry : republish)
    {
        std::cout << " {" << entry.nodeId << " " << entry.role << " " << entry.reason << "}";
        if (entry.nodeId == "mid_q") joined = true;
        if (entry.nodeId == "mid_p") left = true;
    }
    std::cout << "\n";
    check(joined, "the mid the leaf joined is republished");
    check(left, "and so is the mid it left, whose model lost the child");
}

int main(int argc, char** argv)
{
    // A first argument runs one named case alone.
    const std::string only = (argc > 1) ? argv[1] : std::string();
    if (only == "boundary_move")
    {
        runBoundaryMove();
        std::cout << "\n" << (g_Checks - g_Failures) << "/" << g_Checks << " checks passed\n";
        return g_Failures == 0 ? 0 : 1;
    }
    runLeafEdit(false);   // the control first
    runLeafEdit(true);    // the resource case
    runPolicyEdit(false); // the certification mirror
    runPolicyEdit(true);  // the speculation mirror
    runExecutionEdits();  // the execution change and the window
    runDocumentLimitEdit();     // the root and the mid
    runLimitsStamps();    // the stamps
    runLimitsEdits();     // the limits-only republish
    runQueryPlacementCheck();   // a query placement's resolved ids
    runLeafEngineStamps();      // the leaf's own stamp
    runLimitMirrors();          // the mirrors
    runLeafLimitEdits();        // the leaf's own republish
    runPricingCeilingStamps();  // the ceiling's stamp, root and mid

    std::cout << "\n" << (g_Checks - g_Failures) << "/" << g_Checks << " checks passed\n";
    return g_Failures == 0 ? 0 : 1;
}
