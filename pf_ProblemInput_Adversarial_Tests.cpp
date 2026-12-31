//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
// Adversarial and concurrency tests for the DDS-free problem-input library.

// these checks are assert()s, and a check is never compiled away: a build that defines NDEBUG keeps them
#undef NDEBUG
#include "pf_Clock.h"
#include "pf_Hash.h"
#include "pf_ProblemInput_Manager.h"
#include "pf_RuntimeTopology.h"

#include <atomic>
#include <cassert>
#include <cstdio>          // expectDefinitionAccepted names the failing case
#include <chrono>
#include <filesystem>
#include <fstream>
#include <future>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

class pf_ProblemInput_Manager_TestAccess
{
public:
    static void setBeforeUpdateCommitHook(
        pf_ProblemInput_Manager& manager,
        std::function<void()> hook)
    {
        manager.setBeforeUpdateCommitHookForTesting(std::move(hook));
    }
};

namespace
{

std::string examplePath(const char* name)
{
#ifdef PF_PROBLEM_INPUT_SOURCE_DIR
    return std::string(PF_PROBLEM_INPUT_SOURCE_DIR) + "/examples/" + name;
#else
    return std::string("examples/") + name;
#endif
}

void require(const pf_Status& status, const pf_ProblemInput_Report& report)
{
    if (!status)
    {
        std::cerr << report.toText();
        if (status.error()) std::cerr << status.error()->message << '\n';
        std::abort();
    }
}

bool hasDiagnostic(
    const pf_ProblemInput_Report& report,
    const std::string& code)
{
    for (const auto& diagnostic : report.diagnostics())
    {
        if (diagnostic.code == code) return true;
    }
    return false;
}

void writeTextFile(const std::filesystem::path& path, const std::string& text)
{
    std::filesystem::create_directories(path.parent_path());
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    assert(output);
    output << text;
    assert(output);
}

pf_ProblemServiceBindingSpec makeService(
    pf_ServiceRole role,
    const std::string& modelRef,
    std::uint64_t serviceId)
{
    pf_ProblemServiceBindingSpec service;
    service.role = role;
    service.modelRef = modelRef;
    // The struct's own default engine cannot be role-aware; the codec seeds it
    // per role on the way in. A hand-built binding must do the same, or it
    // states DIP on a subproblem and fails the engine/role rule for a reason
    // the fixture never intended to test.
    service.solver.engine = pf_ProblemInput::defaultSolverEngineFor(role);
    service.placement.mode = pf_PlacementSpec::Mode::Explicit;
    service.placement.explicitServiceIds.push_back(serviceId);
    return service;
}

pf_ProblemDefinition makeSingleNodeProblem(
    const std::string& problemId,
    const pf_ProblemTextSource& source)
{
    pf_ProblemDefinition problem;
    problem.problemId = problemId;
    problem.version = "1";
    problem.description = "Adversarial test problem";

    pf_ProblemModelSpec model;
    model.id = "model";
    model.source = source;
    problem.models.emplace(model.id, model);

    pf_ProblemNodeSpec root;
    root.id = "root";
    root.role = pf_ProblemNodeRole::Master;
    root.level = 0U;
    root.services.emplace(
        pf_ServiceRole::PriceMaster,
        makeService(pf_ServiceRole::PriceMaster, model.id, 1001U));
    problem.rootNodeId = root.id;
    problem.nodes.emplace(root.id, root);
    return problem;
}

pf_ProblemDefinition makeDeepChain(std::size_t nodeCount)
{
    assert(nodeCount >= 2U);
    pf_ProblemTextSource source;
    source.kind = pf_SourceKind::Inline;
    source.inlineText = "var x real >= 0;\nminimize c: x;\n";

    pf_ProblemDefinition problem;
    problem.problemId = "deep_chain";
    problem.version = "1";
    problem.rootNodeId = "n_0";

    pf_ProblemModelSpec model;
    model.id = "shared_model";
    model.source = source;
    problem.models.emplace(model.id, model);

    std::uint64_t serviceId = 1U;
    for (std::size_t index = 0U; index < nodeCount; ++index)
    {
        pf_ProblemNodeSpec node;
        node.id = "n_" + std::to_string(index);
        node.level = static_cast<std::uint32_t>(index);
        node.role = index == 0U
            ? pf_ProblemNodeRole::Master
            : (index + 1U == nodeCount
                ? pf_ProblemNodeRole::Subproblem
                : pf_ProblemNodeRole::Mid);

        if (index > 0U)
        {
            node.services.emplace(
                pf_ServiceRole::PriceSubproblem,
                makeService(
                    pf_ServiceRole::PriceSubproblem,
                    model.id,
                    serviceId++));
        }
        if (index + 1U < nodeCount)
        {
            node.services.emplace(
                pf_ServiceRole::PriceMaster,
                makeService(
                    pf_ServiceRole::PriceMaster,
                    model.id,
                    serviceId++));
        }
        problem.nodes.emplace(node.id, std::move(node));

        if (index > 0U)
        {
            pf_ProblemBoundarySpec boundary;
            boundary.id = "b_" + std::to_string(index - 1U);
            boundary.parentNodeId = "n_" + std::to_string(index - 1U);
            boundary.childNodeId = "n_" + std::to_string(index);
            boundary.paradigm = pf_DecompositionParadigm::PriceDirected;
            boundary.binding = pf_DecompositionBinding::DantzigWolfe;
            problem.boundaries.emplace(boundary.id, std::move(boundary));
        }
    }
    return problem;
}

pf_ProblemUpdate makeExecutionUpdate(
    const std::string& updateId,
    const pf_ProblemDefinition& base,
    double timeLimit)
{
    pf_ProblemUpdate update;
    update.updateId = updateId;
    update.problemId = base.problemId;
    update.baseRevision = base.revision;
    update.baseContentHash = base.contentHash;
    update.mode = pf_ProblemUpdateMode::JsonPatch;
    update.interrupt = pf_InterruptDirective::Never;

    pf_JsonValue::Object operation;
    operation.emplace("op", "replace");
    operation.emplace("path", "/execution/timeLimitSeconds");
    operation.emplace("value", timeLimit);
    pf_JsonValue::Array patch;
    patch.emplace_back(pf_JsonValue(std::move(operation)));
    update.payload = pf_JsonValue(std::move(patch));
    return update;
}

void testHashesAndJsonLimits()
{
    assert(pf_Hash::sha256("") ==
           "e3b0c44298fc1c149afbf4c8996fb924"
           "27ae41e4649b934ca495991b7852b855");
    assert(pf_Hash::sha256("abc") ==
           "ba7816bf8f01cfea414140de5dae2223"
           "b00361a396177a9cb410ff61f20015ad");
    assert(pf_Hash::isSha256(pf_Hash::sha256("abc")));
    assert(!pf_Hash::isSha256("ABC"));

    const std::vector<std::string> malformed = {
        "{\"n\":01}",
        "{\"s\":\"\\uD800\"}",
        "{\"s\":\"\\uDC00\"}",
        "{\"s\":\"\\x\"}",
        "true false",
        "[1,]"
    };
    pf_JsonValue value;
    for (const auto& text : malformed)
    {
        assert(!pf_Json::parse(text, value));
    }

    pf_JsonParseOptions depthOptions;
    depthOptions.maxDepth = 4U;
    assert(!pf_Json::parse("[[[[[0]]]]]", value, depthOptions));

    pf_JsonParseOptions entryOptions;
    entryOptions.maxContainerEntries = 2U;
    assert(!pf_Json::parse("[1,2,3]", value, entryOptions));

    pf_JsonValue target;
    pf_JsonValue patch;
    assert(pf_Json::parse("{\"a\":1}", target));
    assert(pf_Json::parse(
        "[{\"op\":\"replace\",\"path\":\"/a\",\"value\":2},"
        "{\"op\":\"test\",\"path\":\"/a\",\"value\":999}]",
        patch));
    const pf_JsonValue original = target;
    assert(!pf_Json::applyPatch(target, patch));
    assert(target == original);
}

void testDeepTopologyIsStackSafe()
{
    const pf_ProblemDefinition chain = makeDeepChain(8192U);
    pf_ProblemInput_Options options;
    options.maxTopologyDepth = 32U;
    options.json.maxInputBytes = 64U * 1024U * 1024U;
    options.json.maxContainerEntries = 1000000U;

    pf_ProblemDefinition parsed;
    pf_ProblemInput_Report report;
    const pf_Status status = pf_ProblemInput::parseProblemValue(
        pf_ProblemInput::toJson(chain),
        parsed,
        report,
        options);
    assert(!status);
    assert(hasDiagnostic(report, "topology.depth_limit"));
}

void testTrueReplayAndMidFlightCas()
{
    pf_ProblemInput_Manager manager;
    pf_ProblemInput_Report initialReport;
    pf_ProblemInput_Commit initialCommit;
    require(
        manager.submitFile(
            examplePath("pf_problem_nested_mixed.example.json"),
            initialCommit,
            initialReport),
        initialReport);

    const auto base = manager.snapshot();
    assert(base && base->revision == 1U);
    pf_ProblemUpdate slowUpdate = makeExecutionUpdate("slow_update", *base, 111.0);
    pf_ProblemUpdate fastUpdate = makeExecutionUpdate("fast_update", *base, 222.0);

    std::promise<void> firstHookReached;
    std::promise<void> releasePromise;
    std::shared_future<void> releaseFirstHook = releasePromise.get_future().share();
    std::atomic<unsigned int> hookCalls{0U};
    pf_ProblemInput_Manager_TestAccess::setBeforeUpdateCommitHook(manager, [&]() {
        if (hookCalls.fetch_add(1U) == 0U)
        {
            firstHookReached.set_value();
            releaseFirstHook.wait();
        }
    });

    pf_ProblemInput_Report slowReport;
    pf_ProblemInput_Commit slowCommit;
    pf_Status slowStatus = pf_Status::success();
    std::thread slowThread([&]() {
        slowStatus = manager.applyUpdate(
            slowUpdate,
            slowCommit,
            slowReport);
    });

    firstHookReached.get_future().wait();
    pf_ProblemInput_Report fastReport;
    pf_ProblemInput_Commit fastCommit;
    require(manager.applyUpdate(fastUpdate, fastCommit, fastReport), fastReport);
    assert(manager.revision() == 2U);

    releasePromise.set_value();
    slowThread.join();
    pf_ProblemInput_Manager_TestAccess::setBeforeUpdateCommitHook(manager, {});
    assert(!slowStatus);
    assert(hasDiagnostic(slowReport, "manager.concurrent_update"));
    assert(manager.revision() == 2U);

    // Exercise the real replay branch, not merely a stale baseRevision.  The
    // duplicate ID is paired with the current revision and content hash.
    pf_ProblemUpdate replay = makeExecutionUpdate(
        fastUpdate.updateId,
        *manager.snapshot(),
        333.0);
    pf_ProblemInput_Report replayReport;
    pf_ProblemInput_Commit replayCommit;
    assert(!manager.applyUpdate(replay, replayCommit, replayReport));
    assert(hasDiagnostic(replayReport, "manager.update_replayed"));
    assert(manager.revision() == 2U);
}

void testResourcePinsAndExplicitRefresh()
{
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() /
        ("pf_problem_input_hash_" +
         std::to_string(pf_RawClock::now().time_since_epoch().count()));
    std::error_code cleanupError;
    fs::remove_all(root, cleanupError);
    writeTextFile(
        root / "models" / "model.zpl",
        "var x real >= 0;\nminimize c: x;\n");

    pf_ProblemTextSource fileSource;
    fileSource.kind = pf_SourceKind::File;
    fileSource.file = "models/model.zpl";
    pf_ProblemDefinition problem = makeSingleNodeProblem("file_pin", fileSource);
    pf_ProblemInput_Options options;
    options.sourceRoot = root.string();

    pf_ProblemInput_Manager manager;
    pf_ProblemInput_Report report;
    pf_ProblemInput_Commit initial;
    require(manager.submitProblem(problem, initial, report, options), report);
    const std::string originalResourceHash =
        initial.snapshot->models.at("model").source.sha256;
    assert(originalResourceHash.size() == 64U);
    assert(initial.newContentHash.size() == 64U);
    assert(initial.snapshot->canonicalDocument
               .at("resources")
               .at("models")
               .at("model")
               .at("source")
               .at("sha256")
               .asString() == originalResourceHash);

    writeTextFile(
        root / "models" / "model.zpl",
        "var x real >= 0;\nminimize c: 2 * x;\n");

    // An unrelated patch must not silently absorb changed file bytes.
    pf_ProblemUpdate unrelated = makeExecutionUpdate(
        "unrelated_after_drift",
        *manager.snapshot(),
        10.0);
    pf_ProblemInput_Report driftReport;
    pf_ProblemInput_Commit driftCommit;
    assert(!manager.applyUpdate(unrelated, driftCommit, driftReport));
    assert(hasDiagnostic(driftReport, "source.hash_mismatch"));
    assert(manager.revision() == 1U);

    // Removing the old pin is an explicit request to resolve and canonicalize
    // the new bytes; the resulting commit advertises model logic change.
    pf_ProblemUpdate refresh;
    refresh.updateId = "explicit_resource_refresh";
    refresh.problemId = manager.snapshot()->problemId;
    refresh.baseRevision = manager.revision();
    refresh.baseContentHash = manager.contentHash();
    refresh.mode = pf_ProblemUpdateMode::JsonPatch;
    refresh.interrupt = pf_InterruptDirective::Auto;

    pf_JsonValue::Array refreshPatch;
    pf_JsonValue::Object removeHash;
    removeHash.emplace("op", "remove");
    removeHash.emplace("path", "/resources/models/model/source/sha256");
    refreshPatch.emplace_back(pf_JsonValue(std::move(removeHash)));
    pf_JsonValue::Object changeLimit;
    changeLimit.emplace("op", "replace");
    changeLimit.emplace("path", "/execution/timeLimitSeconds");
    changeLimit.emplace("value", 10.0);
    refreshPatch.emplace_back(pf_JsonValue(std::move(changeLimit)));
    refresh.payload = pf_JsonValue(std::move(refreshPatch));

    pf_ProblemInput_Report refreshReport;
    pf_ProblemInput_Commit refreshCommit;
    require(manager.applyUpdate(refresh, refreshCommit, refreshReport), refreshReport);
    assert(refreshCommit.changes.modelLogicChanged);
    assert(refreshCommit.changes.executionChanged);
    assert(refreshCommit.requiresSolveInterrupt);
    const std::string refreshedHash =
        refreshCommit.snapshot->models.at("model").source.sha256;
    assert(refreshedHash.size() == 64U);
    assert(refreshedHash != originalResourceHash);
    assert(refreshCommit.snapshot->models.at("model").source.resolvedContent.find("2 * x") != std::string::npos);

    fs::remove_all(root, cleanupError);
}

void testSourceDigestIntentAndReplayWindow()
{
    pf_ProblemTextSource inlineSource;
    inlineSource.kind = pf_SourceKind::Inline;
    inlineSource.inlineText = "var x real >= 0;\nminimize c: x;\n";

    pf_ProblemInput_Manager manager;
    pf_ProblemInput_Report initialReport;
    pf_ProblemInput_Commit initialCommit;
    require(
        manager.submitProblem(
            makeSingleNodeProblem("digest_intent", inlineSource),
            initialCommit,
            initialReport),
        initialReport);
    const std::string originalHash =
        manager.snapshot()->models.at("model").source.sha256;

    // An explicitly authored digest remains authoritative even when it equals
    // the old canonical digest.  The convenience logic must not mistake it
    // for an inherited value and silently recalculate it.
    pf_ProblemUpdate pinnedPatch;
    pinnedPatch.updateId = "explicit_wrong_json_patch_pin";
    pinnedPatch.problemId = manager.snapshot()->problemId;
    pinnedPatch.baseRevision = manager.revision();
    pinnedPatch.baseContentHash = manager.contentHash();
    pinnedPatch.mode = pf_ProblemUpdateMode::JsonPatch;
    pinnedPatch.interrupt = pf_InterruptDirective::Auto;
    pf_JsonValue::Array pinnedOperations;
    pf_JsonValue::Object replaceInline;
    replaceInline.emplace("op", "replace");
    replaceInline.emplace("path", "/resources/models/model/source/inline");
    replaceInline.emplace(
        "value",
        "var x real >= 0;\nminimize c: 2 * x;\n");
    pinnedOperations.emplace_back(pf_JsonValue(std::move(replaceInline)));
    pf_JsonValue::Object retainOldHash;
    retainOldHash.emplace("op", "replace");
    retainOldHash.emplace("path", "/resources/models/model/source/sha256");
    retainOldHash.emplace("value", originalHash);
    pinnedOperations.emplace_back(pf_JsonValue(std::move(retainOldHash)));
    pinnedPatch.payload = pf_JsonValue(std::move(pinnedOperations));

    pf_ProblemInput_Report pinnedPatchReport;
    pf_ProblemInput_Commit pinnedPatchCommit;
    assert(!manager.applyUpdate(
        pinnedPatch,
        pinnedPatchCommit,
        pinnedPatchReport));
    assert(hasDiagnostic(pinnedPatchReport, "source.hash_mismatch"));
    assert(manager.revision() == 1U);

    // Changing only the locator/content field leaves the old digest as
    // manager-generated canonical state, so it is discarded and recomputed.
    pf_ProblemUpdate automaticPatch;
    automaticPatch.updateId = "automatic_json_patch_pin_refresh";
    automaticPatch.problemId = manager.snapshot()->problemId;
    automaticPatch.baseRevision = manager.revision();
    automaticPatch.baseContentHash = manager.contentHash();
    automaticPatch.mode = pf_ProblemUpdateMode::JsonPatch;
    automaticPatch.interrupt = pf_InterruptDirective::Auto;
    pf_JsonValue::Array automaticOperations;
    pf_JsonValue::Object automaticInline;
    automaticInline.emplace("op", "replace");
    automaticInline.emplace("path", "/resources/models/model/source/inline");
    automaticInline.emplace(
        "value",
        "var x real >= 0;\nminimize c: 2 * x;\n");
    automaticOperations.emplace_back(pf_JsonValue(std::move(automaticInline)));
    automaticPatch.payload = pf_JsonValue(std::move(automaticOperations));

    pf_ProblemInput_Report automaticPatchReport;
    pf_ProblemInput_Commit automaticPatchCommit;
    require(
        manager.applyUpdate(
            automaticPatch,
            automaticPatchCommit,
            automaticPatchReport),
        automaticPatchReport);
    const std::string secondHash =
        manager.snapshot()->models.at("model").source.sha256;
    assert(secondHash != originalHash);

    // The same distinction applies to RFC 7396 merge patches.
    pf_ProblemUpdate pinnedMerge;
    pinnedMerge.updateId = "explicit_wrong_merge_pin";
    pinnedMerge.problemId = manager.snapshot()->problemId;
    pinnedMerge.baseRevision = manager.revision();
    pinnedMerge.baseContentHash = manager.contentHash();
    pinnedMerge.mode = pf_ProblemUpdateMode::MergePatch;
    pinnedMerge.interrupt = pf_InterruptDirective::Auto;
    pf_JsonValue::Object mergeSource;
    mergeSource.emplace(
        "inline",
        "var x real >= 0;\nminimize c: 3 * x;\n");
    mergeSource.emplace("sha256", secondHash);
    pf_JsonValue::Object mergeModel;
    mergeModel.emplace("source", pf_JsonValue(std::move(mergeSource)));
    pf_JsonValue::Object mergeModels;
    mergeModels.emplace("model", pf_JsonValue(std::move(mergeModel)));
    pf_JsonValue::Object mergeResources;
    mergeResources.emplace("models", pf_JsonValue(std::move(mergeModels)));
    pf_JsonValue::Object mergeRoot;
    mergeRoot.emplace("resources", pf_JsonValue(std::move(mergeResources)));
    pinnedMerge.payload = pf_JsonValue(std::move(mergeRoot));

    pf_ProblemInput_Report pinnedMergeReport;
    pf_ProblemInput_Commit pinnedMergeCommit;
    assert(!manager.applyUpdate(
        pinnedMerge,
        pinnedMergeCommit,
        pinnedMergeReport));
    assert(hasDiagnostic(pinnedMergeReport, "source.hash_mismatch"));
    assert(manager.revision() == 2U);

    pf_ProblemUpdate automaticMerge;
    automaticMerge.updateId = "automatic_merge_pin_refresh";
    automaticMerge.problemId = manager.snapshot()->problemId;
    automaticMerge.baseRevision = manager.revision();
    automaticMerge.baseContentHash = manager.contentHash();
    automaticMerge.mode = pf_ProblemUpdateMode::MergePatch;
    automaticMerge.interrupt = pf_InterruptDirective::Auto;
    pf_JsonValue::Object autoMergeSource;
    autoMergeSource.emplace(
        "inline",
        "var x real >= 0;\nminimize c: 3 * x;\n");
    pf_JsonValue::Object autoMergeModel;
    autoMergeModel.emplace("source", pf_JsonValue(std::move(autoMergeSource)));
    pf_JsonValue::Object autoMergeModels;
    autoMergeModels.emplace("model", pf_JsonValue(std::move(autoMergeModel)));
    pf_JsonValue::Object autoMergeResources;
    autoMergeResources.emplace("models", pf_JsonValue(std::move(autoMergeModels)));
    pf_JsonValue::Object autoMergeRoot;
    autoMergeRoot.emplace("resources", pf_JsonValue(std::move(autoMergeResources)));
    automaticMerge.payload = pf_JsonValue(std::move(autoMergeRoot));

    pf_ProblemInput_Report automaticMergeReport;
    pf_ProblemInput_Commit automaticMergeCommit;
    require(
        manager.applyUpdate(
            automaticMerge,
            automaticMergeCommit,
            automaticMergeReport),
        automaticMergeReport);
    assert(manager.snapshot()->models.at("model").source.sha256 != secondHash);

    // Replay memory is deliberately bounded.  Once an ID leaves the configured
    // window it may be reused against a new current revision.
    pf_ProblemInput_Manager boundedManager(2U);
    pf_ProblemInput_Report boundedInitialReport;
    pf_ProblemInput_Commit boundedInitialCommit;
    require(
        boundedManager.submitFile(
            examplePath("pf_problem_nested_mixed.example.json"),
            boundedInitialCommit,
            boundedInitialReport),
        boundedInitialReport);
    for (const char* id : {"window_a", "window_b", "window_c"})
    {
        const auto active = boundedManager.snapshot();
        pf_ProblemUpdate update = makeExecutionUpdate(
            id,
            *active,
            static_cast<double>(boundedManager.revision() + 100U));
        pf_ProblemInput_Report report;
        pf_ProblemInput_Commit commit;
        require(boundedManager.applyUpdate(update, commit, report), report);
    }
    const auto active = boundedManager.snapshot();
    pf_ProblemUpdate reused = makeExecutionUpdate(
        "window_a",
        *active,
        999.0);
    pf_ProblemInput_Report reusedReport;
    pf_ProblemInput_Commit reusedCommit;
    require(
        boundedManager.applyUpdate(reused, reusedCommit, reusedReport),
        reusedReport);
}

void testMarkerCompatibilityAndObserverReentrancy()
{
    pf_ProblemTextSource markerSource;
    markerSource.kind = pf_SourceKind::Inline;
    markerSource.inlineText =
        "#@begin_constraints\nsub_1_c: x <= 1;\n#@end_constraints\n";
    pf_ProblemDefinition markerProblem = makeSingleNodeProblem(
        "marker_first_line",
        markerSource);
    pf_ProblemDefinition rejected;
    pf_ProblemInput_Report markerReport;
    assert(!pf_ProblemInput::parseProblemValue(
        pf_ProblemInput::toJson(markerProblem),
        rejected,
        markerReport));
    assert(hasDiagnostic(markerReport, "zimpl.marker_first_line"));

    pf_ProblemTextSource malformedMarkerSource;
    malformedMarkerSource.kind = pf_SourceKind::Inline;
    malformedMarkerSource.inlineText =
        "var x real >= 0;\n #@begin_constraints\nsub_1_c: x <= 1;\n#@end_constraints trailing\n";
    pf_ProblemDefinition malformedMarkerProblem = makeSingleNodeProblem(
        "marker_line_shape",
        malformedMarkerSource);
    pf_ProblemDefinition malformedMarkerRejected;
    pf_ProblemInput_Report malformedMarkerReport;
    assert(!pf_ProblemInput::parseProblemValue(
        pf_ProblemInput::toJson(malformedMarkerProblem),
        malformedMarkerRejected,
        malformedMarkerReport));
    assert(hasDiagnostic(malformedMarkerReport, "zimpl.marker_line"));

    pf_ProblemTextSource inlineSource;
    inlineSource.kind = pf_SourceKind::Inline;
    inlineSource.inlineText = "var x real >= 0;\nminimize c: x;\n";
    pf_ProblemDefinition problem = makeSingleNodeProblem(
        "observer_reentrant",
        inlineSource);

    pf_ProblemInput_Manager manager;
    std::mutex revisionsMutex;
    std::vector<std::uint64_t> observedRevisions;
    std::atomic<bool> nestedSucceeded{false};
    manager.setObserver([&](const pf_ProblemInput_Commit& observed) {
        {
            std::lock_guard<std::mutex> lock(revisionsMutex);
            observedRevisions.push_back(observed.newRevision);
        }
        if (observed.newRevision == 1U)
        {
            const auto active = manager.snapshot();
            pf_ProblemUpdate nested = makeExecutionUpdate(
                "observer_nested_update",
                *active,
                7.0);
            pf_ProblemInput_Report nestedReport;
            pf_ProblemInput_Commit nestedCommit;
            nestedSucceeded = static_cast<bool>(
                manager.applyUpdate(nested, nestedCommit, nestedReport));
        }
    });

    pf_ProblemInput_Report report;
    pf_ProblemInput_Commit commit;
    require(manager.submitProblem(problem, commit, report), report);
    assert(nestedSucceeded.load());
    assert(manager.revision() == 2U);
    {
        std::lock_guard<std::mutex> lock(revisionsMutex);
        assert(observedRevisions.size() == 2U);
        assert(observedRevisions[0U] == 1U);
        assert(observedRevisions[1U] == 2U);
    }
}

//--------------------------------------------------------------------------
// Capability-expansion rejections (D2, D3, D4, D12).
//
// Every case here is a document a careless or hostile author could write that
// the codec must refuse by NAME. Asserting the diagnostic code rather than
// merely "it failed" is what keeps a future refactor from satisfying the test
// with the wrong error.
//--------------------------------------------------------------------------

/** A two-level price-directed tree: root master over one leaf subproblem. */
pf_ProblemDefinition makeMinimalTree()
{
    pf_ProblemTextSource source;
    source.kind = pf_SourceKind::Inline;
    source.inlineText = "var x real >= 0;\nminimize c: x;\n";

    pf_ProblemDefinition problem;
    problem.problemId = "capability_tree";
    problem.version = "1";
    problem.rootNodeId = "root";

    pf_ProblemModelSpec model;
    model.id = "model";
    model.source = source;
    problem.models.emplace(model.id, model);

    pf_ProblemNodeSpec root;
    root.id = "root";
    root.role = pf_ProblemNodeRole::Master;
    root.level = 0U;
    root.services.emplace(
        pf_ServiceRole::PriceMaster,
        makeService(pf_ServiceRole::PriceMaster, "model", 7001U));
    problem.nodes.emplace(root.id, root);

    pf_ProblemNodeSpec leaf;
    leaf.id = "leaf";
    leaf.role = pf_ProblemNodeRole::Subproblem;
    leaf.level = 1U;
    leaf.services.emplace(
        pf_ServiceRole::PriceSubproblem,
        makeService(pf_ServiceRole::PriceSubproblem, "model", 7002U));
    problem.nodes.emplace(leaf.id, leaf);

    pf_ProblemBoundarySpec boundary;
    boundary.id = "root_to_leaf";
    boundary.parentNodeId = "root";
    boundary.childNodeId = "leaf";
    boundary.paradigm = pf_DecompositionParadigm::PriceDirected;
    boundary.binding = pf_DecompositionBinding::DantzigWolfe;
    problem.boundaries.emplace(boundary.id, boundary);
    return problem;
}

/** Parse a definition value expecting failure, and name the diagnostic. */
void expectDefinitionRejection(
    const pf_JsonValue& document,
    const std::string& code)
{
    pf_ProblemInput_Report report;
    pf_ProblemDefinition parsed;
    const pf_Status status = pf_ProblemInput::parseProblemValue(document, parsed, report);
    assert(!status);
    assert(hasDiagnostic(report, code));
}

/**
 * Parse a definition value expecting SUCCESS.
 *
 * The counterpart of expectDefinitionRejection(), and it exists because a
 * rejection case is only half a role-table test: a table that refused an
 * engine at EVERY role would satisfy every expectDefinitionRejection() above
 * while being completely wrong. The label is carried into the assertion text
 * so a failure names the case rather than a line number.
 */
void expectDefinitionAccepted(
    const pf_JsonValue& document,
    const std::string& label)
{
    pf_ProblemInput_Report report;
    pf_ProblemDefinition parsed;
    const pf_Status status = pf_ProblemInput::parseProblemValue(document, parsed, report);
    if (!status)
    {
        std::fprintf(stderr, "expectDefinitionAccepted(%s) FAILED: %s\n",
                     label.c_str(), report.toText().c_str());
    }
    assert(status);
}

void expectCommandRejection(const std::string& text, const std::string& code)
{
    pf_ProblemInput_Report report;
    pf_ProblemCommand command;
    const pf_Status status = pf_ProblemInput::parseCommandText(text, command, report);
    assert(!status);
    assert(hasDiagnostic(report, code));
}

void testSolverSpecificationAbuse()
{
    // An engine outside the enum is not a forward-looking selection; it is a
    // typo or an invention, and neither round-trips.
    {
        pf_JsonValue document = pf_ProblemInput::toJson(makeMinimalTree());
        document.at("topology").at("nodes").at("root").at("services")
                .at("priceMaster").at("solver").at("engine") =
            pf_JsonValue(std::string("gurobi"));
        expectDefinitionRejection(document, "schema.enum");
    }

    // DIP drives a Dantzig-Wolfe MASTER. On a subproblem it is meaningless, and
    // the rejection must name the role rule rather than the enum.
    {
        pf_JsonValue document = pf_ProblemInput::toJson(makeMinimalTree());
        document.at("topology").at("nodes").at("leaf").at("services")
                .at("priceSubproblem").at("solver").at("engine") =
            pf_JsonValue(std::string("dip"));
        expectDefinitionRejection(document, "solver.engine_role_incompatible");
    }

    // SYMPHONY is a subproblem solver; it does not drive a master.
    {
        pf_JsonValue document = pf_ProblemInput::toJson(makeMinimalTree());
        document.at("topology").at("nodes").at("root").at("services")
                .at("priceMaster").at("solver").at("engine") =
            pf_JsonValue(std::string("symphony"));
        expectDefinitionRejection(document, "solver.engine_role_incompatible");
    }

    // HIGHS AT A PRICE MASTER.
    //
    // highs is dispatched at three roles, and a document naming it at a price
    // master would, without a role constraint, be ACCEPTED, carry no note, and
    // then be run by DIP, because AlpsDecompModel::solve() is a coordinator
    // that selects its own IP solver internally and has no dispatch site.
    //
    // So highs answers to the same table symphony and dip answer to, through
    // the SAME standing code. This case is
    // the proof, and it is homed here rather than in the refusal inventory
    // because it is a ROLE-TABLE rejection, not a runtime-compatibility note --
    // the inventory's entry 6 is the retired one and asserts acceptance.
    {
        pf_JsonValue document = pf_ProblemInput::toJson(makeMinimalTree());
        document.at("topology").at("nodes").at("root").at("services")
                .at("priceMaster").at("solver").at("engine") =
            pf_JsonValue(std::string("highs"));
        expectDefinitionRejection(document, "solver.engine_role_incompatible");
    }

    // THE ACCEPT HALF, so the case above cannot pass by refusing highs
    // everywhere. Each of the three roles highs is dispatched on takes it.
    {
        pf_JsonValue document = pf_ProblemInput::toJson(makeMinimalTree());
        document.at("topology").at("nodes").at("leaf").at("services")
                .at("priceSubproblem").at("solver").at("engine") =
            pf_JsonValue(std::string("highs"));
        expectDefinitionAccepted(document, "highs at a price subproblem (E2)");
    }

    // Options are opaque, but they are opaque OBJECTS. A scalar or an array is
    // not an engine option set.
    {
        pf_JsonValue document = pf_ProblemInput::toJson(makeMinimalTree());
        document.at("topology").at("nodes").at("root").at("services")
                .at("priceMaster").at("solver").at("options") =
            pf_JsonValue(std::string("threads=4"));
        expectDefinitionRejection(document, "schema.type");

        pf_JsonValue arrayDocument = pf_ProblemInput::toJson(makeMinimalTree());
        arrayDocument.at("topology").at("nodes").at("root").at("services")
                     .at("priceMaster").at("solver").at("options") =
            pf_JsonValue(pf_JsonValue::Array());
        expectDefinitionRejection(arrayDocument, "schema.type");
    }

    // The solver object itself must be an object, and it rejects unknown
    // members like every other object in this schema.
    {
        pf_JsonValue document = pf_ProblemInput::toJson(makeMinimalTree());
        document.at("topology").at("nodes").at("root").at("services")
                .at("priceMaster").at("solver") = pf_JsonValue(std::string("dip"));
        expectDefinitionRejection(document, "schema.type");

        pf_JsonValue unknownMember = pf_ProblemInput::toJson(makeMinimalTree());
        unknownMember.at("topology").at("nodes").at("root").at("services")
                     .at("priceMaster").at("solver")["seed"] =
            pf_JsonValue(static_cast<std::uint64_t>(1U));
        expectDefinitionRejection(unknownMember, "schema.unknown_property");
    }

    // A GPU selection is a WARNING, not a rejection: the definition stays
    // valid. Requiring the capability in the placement query silences it;
    // an explicit placement does not, because that is the operator asserting
    // the machine rather than the schema verifying it.
    {
        pf_JsonValue document = pf_ProblemInput::toJson(makeMinimalTree());
        document.at("topology").at("nodes").at("root").at("services")
                .at("priceMaster").at("solver").at("kind") =
            pf_JsonValue(std::string("gpu"));
        pf_ProblemInput_Report report;
        pf_ProblemDefinition parsed;
        assert(pf_ProblemInput::parseProblemValue(document, parsed, report));
        assert(hasDiagnostic(report, "solver.gpu_capability_unverified"));

        pf_ProblemDefinition queried = makeMinimalTree();
        auto& masterService = queried.nodes.at("root").services.at(pf_ServiceRole::PriceMaster);
        masterService.solver.kind = pf_SolverKind::Gpu;
        masterService.placement = pf_PlacementSpec();
        masterService.placement.mode = pf_PlacementSpec::Mode::Query;
        masterService.placement.query.type = "R";
        masterService.placement.query.count = 1U;
        masterService.placement.query.requireCapabilities.push_back("gpu");
        pf_ProblemInput_Report queryReport;
        pf_ProblemDefinition queryParsed;
        assert(pf_ProblemInput::parseProblemValue(
            pf_ProblemInput::toJson(queried), queryParsed, queryReport));
        assert(!hasDiagnostic(queryReport, "solver.gpu_capability_unverified"));

        // ...and the same query WITHOUT the capability warns again, which is
        // what makes the silence above attributable to the capability entry.
        masterService.placement.query.requireCapabilities.clear();
        pf_ProblemInput_Report bareReport;
        pf_ProblemDefinition bareParsed;
        assert(pf_ProblemInput::parseProblemValue(
            pf_ProblemInput::toJson(queried), bareParsed, bareReport));
        assert(hasDiagnostic(bareReport, "solver.gpu_capability_unverified"));
    }
}

void testControlCommandAbuse()
{
    const std::string prefix =
        "{\"schemaVersion\":\"pf.problem_command.v1\",\"command\":{"
        "\"id\":\"c\",\"problemId\":\"capability_tree\",";

    // An unknown verb.
    expectCommandRejection(
        prefix + "\"verb\":\"restart\",\"targets\":{\"all\":true}}}",
        "schema.enum");

    // An empty target list selects nothing.
    expectCommandRejection(
        prefix + "\"verb\":\"stop\",\"targets\":{\"nodeIds\":[]}}}",
        "schema.min_items");

    // Both target forms at once is ambiguous, and so is neither.
    expectCommandRejection(
        prefix + "\"verb\":\"stop\",\"targets\":{\"all\":true,\"nodeIds\":[\"root\"]}}}",
        "schema.one_of");
    expectCommandRejection(
        prefix + "\"verb\":\"stop\",\"targets\":{}}}",
        "schema.one_of");

    // {"all": false} is not "target nothing"; the form is a const true.
    expectCommandRejection(
        prefix + "\"verb\":\"stop\",\"targets\":{\"all\":false}}}",
        "schema.const");

    // Duplicated node IDs, and an ID that is not a stable ID.
    expectCommandRejection(
        prefix + "\"verb\":\"stop\",\"targets\":{\"nodeIds\":[\"root\",\"root\"]}}}",
        "schema.unique_items");
    expectCommandRejection(
        prefix + "\"verb\":\"stop\",\"targets\":{\"nodeIds\":[\"root/../etc\"]}}}",
        "schema.id_pattern");

    // Missing required members, an unknown member, and the wrong version.
    expectCommandRejection(prefix + "\"targets\":{\"all\":true}}}", "schema.required");
    expectCommandRejection(
        prefix + "\"verb\":\"stop\",\"targets\":{\"all\":true},\"priority\":3}}",
        "schema.unknown_property");
    expectCommandRejection(
        "{\"schemaVersion\":\"pf.problem_command.v2\",\"command\":{\"id\":\"c\","
        "\"problemId\":\"p\",\"verb\":\"stop\",\"targets\":{\"all\":true}}}",
        "schema.unsupported_version");

    // A negative baseRevision is not a revision.
    expectCommandRejection(
        prefix + "\"baseRevision\":-1,\"verb\":\"stop\",\"targets\":{\"all\":true}}}",
        "schema.type");

    //----------------------------------------------------------------------
    // Cross-document rejections: shape is fine, the topology says no.
    //----------------------------------------------------------------------
    pf_ProblemInput_Report parseReport;
    pf_ProblemDefinition tree;
    require(
        pf_ProblemInput::parseProblemValue(
            pf_ProblemInput::toJson(makeMinimalTree()), tree, parseReport),
        parseReport);

    const auto expectValidateRejection = [&tree](
        const pf_ProblemCommand& command,
        const std::string& code) {
        pf_ProblemInput_Report report;
        assert(!pf_ProblemInput::validateCommand(command, tree, report));
        assert(hasDiagnostic(report, code));
    };

    const auto makeCommand = [](
        const char* id,
        const char* problemId,
        pf_ProblemCommandVerb verb) {
        pf_ProblemCommand command;
        command.commandId = id;
        command.problemId = problemId;
        command.verb = verb;
        return command;
    };

    // The command names a different problem.
    {
        pf_ProblemCommand wrongProblem =
            makeCommand("c_wrong", "some_other_problem", pf_ProblemCommandVerb::Stop);
        wrongProblem.targets.all = true;
        expectValidateRejection(wrongProblem, "command.problem_mismatch");
    }

    // A target that is not declared.
    {
        pf_ProblemCommand missing =
            makeCommand("c_missing", "capability_tree", pf_ProblemCommandVerb::Pause);
        missing.targets.nodeIds.push_back("no_such_node");
        expectValidateRejection(missing, "command.node_ref");
    }

    // 'start' against a leaf: a subproblem solves in response to prices.
    {
        pf_ProblemCommand startLeaf =
            makeCommand("c_start_leaf", "capability_tree", pf_ProblemCommandVerb::Start);
        startLeaf.targets.nodeIds.push_back("leaf");
        expectValidateRejection(startLeaf, "command.start_requires_master_role");
    }

    // 'request_results' against a leaf: it holds no envelope of its own.
    {
        pf_ProblemCommand resultsLeaf =
            makeCommand("c_results_leaf", "capability_tree", pf_ProblemCommandVerb::RequestResults);
        resultsLeaf.targets.nodeIds.push_back("leaf");
        expectValidateRejection(resultsLeaf, "command.results_requires_master_role");
    }

    // A pin that does not match the revision being addressed.
    {
        pf_ProblemCommand pinned =
            makeCommand("c_pinned", "capability_tree", pf_ProblemCommandVerb::Stop);
        pinned.targets.all = true;
        pinned.hasBaseRevision = true;
        pinned.baseRevision = tree.revision + 5U;
        expectValidateRejection(pinned, "command.base_revision_mismatch");
    }

    // A command is not a definition change. Submitting one to the manager is a
    // wrong-endpoint error, and it is refused rather than silently ignored.
    {
        pf_ProblemInput_Manager manager;
        pf_ProblemInput_Commit commit;
        pf_ProblemInput_Report report;
        require(manager.submitProblem(makeMinimalTree(), commit, report), report);

        pf_ProblemCommand command =
            makeCommand("c_submitted", "capability_tree", pf_ProblemCommandVerb::Stop);
        command.targets.all = true;
        pf_ProblemInput_Commit rejected;
        assert(!manager.submitValue(pf_ProblemInput::toJson(command), rejected, report));
        assert(hasDiagnostic(report, "manager.command_not_submittable"));
        assert(manager.revision() == 1U);
    }
}

void testResultsScopeAndParadigmUniformityAbuse()
{
    // A scope naming a node that does not exist.
    {
        pf_ProblemDefinition problem = makeMinimalTree();
        problem.execution.results.returnScopes = {"overall", "no_such_node"};
        expectDefinitionRejection(
            pf_ProblemInput::toJson(problem), "results.scope_node_ref");
    }

    // A scope naming a leaf: it carries no master-side role, so it has nothing
    // to report.
    {
        pf_ProblemDefinition problem = makeMinimalTree();
        problem.execution.results.returnScopes = {"leaf"};
        expectDefinitionRejection(
            pf_ProblemInput::toJson(problem), "results.scope_not_master");
    }

    // An explicitly empty array is not the default; it asks for no results at
    // all, which no caller can act on.
    {
        pf_JsonValue document = pf_ProblemInput::toJson(makeMinimalTree());
        document.at("execution").at("results").at("returnScopes") =
            pf_JsonValue(pf_JsonValue::Array());
        expectDefinitionRejection(document, "schema.min_items");
    }

    // Duplicated scopes.
    {
        pf_JsonValue document = pf_ProblemInput::toJson(makeMinimalTree());
        pf_JsonValue::Array duplicated;
        duplicated.emplace_back(std::string("overall"));
        duplicated.emplace_back(std::string("overall"));
        document.at("execution").at("results").at("returnScopes") =
            pf_JsonValue(std::move(duplicated));
        expectDefinitionRejection(document, "schema.unique_items");
    }

    // D12: a hybrid master -- one node with a price-directed child AND a
    // resource-directed child -- is refused.
    {
        pf_ProblemDefinition hybrid = makeMinimalTree();
        hybrid.problemId = "hybrid_master";
        // The root gains a resource-directed second child, so it must also
        // carry the resource-master role the new boundary requires.
        hybrid.nodes.at("root").services.emplace(
            pf_ServiceRole::ResourceMaster,
            makeService(pf_ServiceRole::ResourceMaster, "model", 7003U));

        pf_ProblemNodeSpec resourceLeaf;
        resourceLeaf.id = "resource_leaf";
        resourceLeaf.role = pf_ProblemNodeRole::Subproblem;
        resourceLeaf.level = 1U;
        resourceLeaf.services.emplace(
            pf_ServiceRole::ResourceSubproblem,
            makeService(pf_ServiceRole::ResourceSubproblem, "model", 7004U));
        hybrid.nodes.emplace(resourceLeaf.id, resourceLeaf);

        pf_ProblemBoundarySpec resourceBoundary;
        resourceBoundary.id = "root_to_resource_leaf";
        resourceBoundary.parentNodeId = "root";
        resourceBoundary.childNodeId = "resource_leaf";
        resourceBoundary.paradigm = pf_DecompositionParadigm::ResourceDirected;
        resourceBoundary.binding = pf_DecompositionBinding::Benders;
        hybrid.boundaries.emplace(resourceBoundary.id, resourceBoundary);

        expectDefinitionRejection(
            pf_ProblemInput::toJson(hybrid), "topology.mixed_downward_paradigms");

        // The control: the SAME shape with both children price-directed is
        // accepted, so the rejection is attributable to the mixing and not to
        // anything else this fixture does.
        pf_ProblemDefinition uniform = hybrid;
        uniform.problemId = "uniform_master";
        uniform.nodes.at("root").services.erase(pf_ServiceRole::ResourceMaster);
        uniform.nodes.at("resource_leaf").services.clear();
        uniform.nodes.at("resource_leaf").services.emplace(
            pf_ServiceRole::PriceSubproblem,
            makeService(pf_ServiceRole::PriceSubproblem, "model", 7004U));
        uniform.boundaries.at("root_to_resource_leaf").paradigm =
            pf_DecompositionParadigm::PriceDirected;
        uniform.boundaries.at("root_to_resource_leaf").binding =
            pf_DecompositionBinding::DantzigWolfe;
        pf_ProblemInput_Report uniformReport;
        pf_ProblemDefinition uniformParsed;
        require(
            pf_ProblemInput::parseProblemValue(
                pf_ProblemInput::toJson(uniform), uniformParsed, uniformReport),
            uniformReport);
        assert(uniformParsed.childBoundaries("root").size() == 2U);
    }
}

void testRuntimeSummaryAbuse()
{
    // A summary of the wrong version, and one missing its nodes.
    {
        pf_ProblemInput_Report report;
        pf_RuntimeTopologySummary summary;
        assert(!pf_RuntimeTopology::parseText(
            "{\"schemaVersion\":\"pf.runtime_topology.v2\",\"problemId\":\"p\","
            "\"nodes\":{}}",
            summary, report));
        assert(hasDiagnostic(report, "schema.unsupported_version"));

        assert(!pf_RuntimeTopology::parseText(
            "{\"schemaVersion\":\"pf.runtime_topology.v1\",\"problemId\":\"p\"}",
            summary, report));
        assert(hasDiagnostic(report, "schema.required"));
    }

    // Unknown enum members are refused rather than silently becoming Unknown:
    // a run state the validator cannot interpret must not quietly read as
    // "not running" and let a disruptive update through.
    {
        pf_ProblemInput_Report report;
        pf_RuntimeTopologySummary summary;
        assert(!pf_RuntimeTopology::parseText(
            "{\"schemaVersion\":\"pf.runtime_topology.v1\",\"problemId\":\"p\","
            "\"nodes\":{\"a\":{\"role\":\"master\",\"runState\":\"exploding\"}}}",
            summary, report));
        assert(hasDiagnostic(report, "schema.enum"));

        assert(!pf_RuntimeTopology::parseText(
            "{\"schemaVersion\":\"pf.runtime_topology.v1\",\"problemId\":\"p\","
            "\"nodes\":{\"a\":{\"role\":\"overlord\"}}}",
            summary, report));
        assert(hasDiagnostic(report, "schema.enum"));

        assert(!pf_RuntimeTopology::parseText(
            "{\"schemaVersion\":\"pf.runtime_topology.v1\",\"problemId\":\"p\","
            "\"nodes\":{\"a\":{\"role\":\"master\",\"upParadigm\":\"sideways\"}}}",
            summary, report));
        assert(hasDiagnostic(report, "schema.enum"));
    }

    // A running-state validation before any problem is committed cannot
    // succeed, and must say so as a manager state error rather than crash.
    {
        pf_ProblemInput_Manager empty;
        pf_ProblemInput_Report report;
        pf_ProblemUpdate update;
        update.updateId = "u";
        update.problemId = "capability_tree";
        update.baseRevision = 0U;
        update.mode = pf_ProblemUpdateMode::MergePatch;
        update.payload = pf_JsonValue(pf_JsonValue::Object());
        pf_RuntimeTopologySummary summary;
        assert(!empty.validateUpdateAgainstRuntime(update, summary, report));
        assert(hasDiagnostic(report, "manager.no_active_problem"));
    }
}

/**
 * The two rules of the subproblem resource mode.
 *
 * Both are accept/reject pairs rather than rejections alone, because a
 * rejection on its own does not distinguish "this rule fired" from "this
 * fixture is never valid".
 */
void testResourceRecourseAndPolicyRules()
{
    // A flat resource tree: root masters one resource leaf over a Benders
    // boundary. This is the shape both rules are about.
    const auto makeResourceTree = []() {
        pf_ProblemDefinition problem;
        problem.problemId = "resource_rules";
        problem.version = "1";
        problem.rootNodeId = "cell";

        pf_ProblemTextSource source;
        source.kind = pf_SourceKind::Inline;
        source.inlineText = "var x real >= 0;\nminimize c: x;\n";
        pf_ProblemModelSpec model;
        model.id = "model";
        model.source = source;
        problem.models.emplace(model.id, model);

        pf_ProblemNodeSpec cell;
        cell.id = "cell";
        cell.role = pf_ProblemNodeRole::Master;
        cell.level = 0U;
        cell.services.emplace(
            pf_ServiceRole::ResourceMaster,
            makeService(pf_ServiceRole::ResourceMaster, "model", 7101U));
        problem.nodes.emplace(cell.id, cell);

        pf_ProblemNodeSpec robot;
        robot.id = "robot";
        robot.role = pf_ProblemNodeRole::Subproblem;
        robot.level = 1U;
        robot.services.emplace(
            pf_ServiceRole::ResourceSubproblem,
            makeService(pf_ServiceRole::ResourceSubproblem, "model", 7102U));
        problem.nodes.emplace(robot.id, robot);

        pf_ProblemBoundarySpec boundary;
        boundary.id = "cell_to_robot";
        boundary.parentNodeId = "cell";
        boundary.childNodeId = "robot";
        boundary.paradigm = pf_DecompositionParadigm::ResourceDirected;
        boundary.binding = pf_DecompositionBinding::Benders;
        problem.boundaries.emplace(boundary.id, boundary);
        return problem;
    };

    // ---- ACCEPT: the baseline shape both rules leave alone. -------------
    {
        pf_ProblemDefinition accepted = makeResourceTree();
        accepted.nodes.at("robot").services.at(pf_ServiceRole::ResourceSubproblem)
            .solver.engine = pf_SolverEngine::Clp;
        pf_ProblemInput_Report report;
        pf_ProblemDefinition parsed;
        require(
            pf_ProblemInput::parseProblemValue(
                pf_ProblemInput::toJson(accepted), parsed, report),
            report);
        assert(!hasDiagnostic(report, "problem.integer_resource_recourse"));
        assert(!hasDiagnostic(report, "boundary.substitute_invalid_for_resource"));
    }

    // ---- REJECT: integer recourse. --------------------------------------
    //
    // Selecting an integer-capable engine for a resource subproblem IS the
    // document declaring an integer recourse. The cuts would be derived from
    // multipliers that certify nothing, so they would be invalid rather than
    // weak -- and an invalid cut is adopted as a constraint and reported as
    // optimal.
    {
        pf_ProblemDefinition integerRecourse = makeResourceTree();
        integerRecourse.problemId = "integer_recourse";
        integerRecourse.nodes.at("robot").services.at(pf_ServiceRole::ResourceSubproblem)
            .solver.engine = pf_SolverEngine::Cbc;
        expectDefinitionRejection(
            pf_ProblemInput::toJson(integerRecourse), "problem.integer_resource_recourse");
    }

    // The SAME engine on a PRICE subproblem stays legal, so the rejection is
    // attributable to the paradigm and not to Cbc.
    {
        pf_ProblemDefinition priceCbc = makeMinimalTree();
        priceCbc.problemId = "price_cbc_ok";
        priceCbc.nodes.at("leaf").services.at(pf_ServiceRole::PriceSubproblem)
            .solver.engine = pf_SolverEngine::Cbc;
        pf_ProblemInput_Report report;
        pf_ProblemDefinition parsed;
        require(
            pf_ProblemInput::parseProblemValue(
                pf_ProblemInput::toJson(priceCbc), parsed, report),
            report);
        assert(!hasDiagnostic(report, "problem.integer_resource_recourse"));
    }

    // ---- REJECT: Substitute on a resource boundary. ---------------------
    {
        pf_ProblemDefinition substituting = makeResourceTree();
        substituting.problemId = "resource_substitute";
        pf_JsonValue::Object options;
        options.emplace("onMissingSubproblem", std::string("substitute"));
        substituting.boundaries.at("cell_to_robot").options =
            pf_JsonValue(std::move(options));
        expectDefinitionRejection(
            pf_ProblemInput::toJson(substituting),
            "boundary.substitute_invalid_for_resource");
    }

    // The compound retry form is checked on its TAIL as well as its head:
    // "retry:3:then=substitute" is a request for Substitute that merely takes
    // three rounds to arrive at.
    {
        pf_ProblemDefinition deferred = makeResourceTree();
        deferred.problemId = "resource_retry_then_substitute";
        pf_JsonValue::Object options;
        options.emplace("onMissingSubproblem", std::string("retry:3:then=substitute"));
        deferred.boundaries.at("cell_to_robot").options = pf_JsonValue(std::move(options));
        expectDefinitionRejection(
            pf_ProblemInput::toJson(deferred),
            "boundary.substitute_invalid_for_resource");
    }

    // ACCEPT: abort and plain retry are both legal for a resource child.
    {
        const char* const legal[2] = {"abort", "retry:2"};
        for (int index = 0; index < 2; ++index)
        {
            pf_ProblemDefinition ok = makeResourceTree();
            ok.problemId = std::string("resource_policy_") + std::to_string(index);
            pf_JsonValue::Object options;
            options.emplace("onMissingSubproblem", std::string(legal[index]));
            ok.boundaries.at("cell_to_robot").options = pf_JsonValue(std::move(options));
            pf_ProblemInput_Report report;
            pf_ProblemDefinition parsed;
            require(
                pf_ProblemInput::parseProblemValue(
                    pf_ProblemInput::toJson(ok), parsed, report),
                report);
            assert(!hasDiagnostic(report, "boundary.substitute_invalid_for_resource"));
        }
    }

    // The SAME option on a PRICE boundary stays legal: substitution is honest
    // there, because DIP's internal CBC fallback is a real way to price a
    // block. The rejection is about the paradigm, not about the word.
    {
        pf_ProblemDefinition priceSubstitute = makeMinimalTree();
        priceSubstitute.problemId = "price_substitute_ok";
        pf_JsonValue::Object options;
        options.emplace("onMissingSubproblem", std::string("substitute"));
        priceSubstitute.boundaries.at("root_to_leaf").options =
            pf_JsonValue(std::move(options));
        pf_ProblemInput_Report report;
        pf_ProblemDefinition parsed;
        require(
            pf_ProblemInput::parseProblemValue(
                pf_ProblemInput::toJson(priceSubstitute), parsed, report),
            report);
        assert(!hasDiagnostic(report, "boundary.substitute_invalid_for_resource"));
    }

    // ---- THE KEY IS ACCEPTED AND NOT APPLIED, AND THE VALIDATOR --------
    // ---- SAYS SO. ------------------------------------------------------
    //
    // What the two cases below pin is the GAP, not a behaviour. The refusal
    // rule above is the only thing in the tree that reads onMissingSubproblem:
    // nothing carries it to pf_FailurePolicyTable, whose attribute level
    // (pf_FailurePolicy.cpp, resolveLocked()) is written by exactly one caller
    // -- the resource-default force in
    // pf_RmpService_Solver_Manager::buildBendersConfig(), with source
    // "resource_default". A document that sets the key is therefore configuring
    // nothing, and the warning tells it so.
    //
    // A PRICE boundary is used so the warning stands alone: on a resource
    // boundary a 'substitute' value also draws the refusal above, and a
    // count of one would not be attributable.
    {
        pf_ProblemDefinition inert = makeMinimalTree();
        inert.problemId = "policy_key_inert";
        pf_JsonValue::Object options;
        options.emplace("onMissingSubproblem", std::string("abort"));
        inert.boundaries.at("root_to_leaf").options = pf_JsonValue(std::move(options));

        pf_ProblemInput_Report report;
        pf_ProblemDefinition parsed;
        require(
            pf_ProblemInput::parseProblemValue(
                pf_ProblemInput::toJson(inert), parsed, report),
            report);

        // Still VALID: the rule only warns.
        assert(report.errorCount() == 0U);
        assert(hasDiagnostic(report, "boundary.option_not_applied"));
        assert(report.warningCount() == 1U);

        // The message must name what DOES set the policy, or the warning
        // tells an author their key is dead without telling them where the
        // live one is.
        bool named = false;
        for (const auto& diagnostic : report.diagnostics())
        {
            if (diagnostic.code != "boundary.option_not_applied") continue;
            assert(diagnostic.level == pf_ProblemInput_DiagnosticLevel::Warning);
            assert(diagnostic.pointer ==
                   "/topology/boundaries/root_to_leaf/options/onMissingSubproblem");
            named =
                diagnostic.message.find("PF_SUBPROB_POLICY_") != std::string::npos &&
                diagnostic.message.find("PF_MISSING_SUBPROB_POLICY") != std::string::npos &&
                diagnostic.message.find("DESIGN_FAILURE_POLICY.md") != std::string::npos;
        }
        assert(named);
    }

    // The SAME definition without the key carries no warning at all, so the
    // one above is attributable to the key and not to the fixture.
    {
        pf_ProblemDefinition quiet = makeMinimalTree();
        quiet.problemId = "policy_key_absent";

        pf_ProblemInput_Report report;
        pf_ProblemDefinition parsed;
        require(
            pf_ProblemInput::parseProblemValue(
                pf_ProblemInput::toJson(quiet), parsed, report),
            report);
        assert(!hasDiagnostic(report, "boundary.option_not_applied"));
        assert(report.warningCount() == 0U);
    }
}

//--------------------------------------------------------------------------
// The workbench/engines contract blocks, abused.
//
// One REJECT unit per semantic rule. The paired ACCEPT units
// live in pf_ProblemInput_Tests.cpp, where the round-trip fixtures are; a rule
// with only a reject case proves the parser refuses something, not that it
// refuses the right thing.
//
// The RATCHET refusals these documents also draw -- placement.spawn_not_
// executed and friends -- are deliberately NOT asserted here. They are pinned
// by exact code, pointer, and message in tests/unit/pf_RefusalInventory_*.cpp,
// and a second, weaker assertion on them would give a future edit two places
// to satisfy and one place to quietly stop meaning anything.
//--------------------------------------------------------------------------

/** A placement object with one member, for the cases below. */
pf_JsonValue makePlacementWith(const std::string& key, pf_JsonValue value)
{
    pf_JsonValue::Object placement;
    placement.emplace(key, std::move(value));
    return pf_JsonValue(std::move(placement));
}

pf_JsonValue makeExplicitPlacement(std::uint64_t serviceId)
{
    pf_JsonValue::Array ids;
    ids.emplace_back(serviceId);
    pf_JsonValue::Object explicitObject;
    explicitObject.emplace("serviceIds", pf_JsonValue(std::move(ids)));
    return makePlacementWith("explicit", pf_JsonValue(std::move(explicitObject)));
}

/** The leaf binding's placement is what every placement case replaces. */
pf_JsonValue& leafPlacement(pf_JsonValue& document)
{
    return document.at("topology").at("nodes").at("leaf").at("services")
                   .at("priceSubproblem").at("placement");
}

pf_JsonValue& leafSolver(pf_JsonValue& document)
{
    return document.at("topology").at("nodes").at("leaf").at("services")
                   .at("priceSubproblem").at("solver");
}

void testWorkbenchContractAbuse()
{
    // -- placement: 'auto' must name at least one alternative. An empty list
    // is not the default; it names no placement at all, so it is refused
    // rather than silently repaired into one.
    {
        pf_JsonValue document = pf_ProblemInput::toJson(makeMinimalTree());
        leafPlacement(document) = makePlacementWith("auto", pf_JsonValue::array());
        expectDefinitionRejection(document, "placement.auto_empty");
    }

    // -- placement: 'auto' may not nest. Refused BY NAME rather than as an
    // unknown property: the author wrote a key that exists, and the useful
    // diagnostic is the one that says what to do about it.
    {
        pf_JsonValue document = pf_ProblemInput::toJson(makeMinimalTree());
        pf_JsonValue::Array inner;
        inner.emplace_back(makeExplicitPlacement(7002U));
        pf_JsonValue::Array outer;
        outer.emplace_back(makePlacementWith("auto", pf_JsonValue(std::move(inner))));
        leafPlacement(document) = makePlacementWith("auto", pf_JsonValue(std::move(outer)));
        expectDefinitionRejection(document, "placement.auto_nested");
    }

    // -- placement: at most four alternatives. A longer list needs a search
    // strategy this version does not state, so it is refused rather than
    // truncated.
    {
        pf_JsonValue document = pf_ProblemInput::toJson(makeMinimalTree());
        pf_JsonValue::Array alternatives;
        for (std::uint64_t index = 0U; index < 5U; ++index)
        {
            alternatives.emplace_back(makeExplicitPlacement(7100U + index));
        }
        leafPlacement(document) = makePlacementWith("auto", pf_JsonValue(std::move(alternatives)));
        expectDefinitionRejection(document, "schema.max_items");
    }

    // -- placement: exactly one form. Two is not a preference order.
    {
        pf_JsonValue document = pf_ProblemInput::toJson(makeMinimalTree());
        pf_JsonValue::Object both;
        both.emplace("spawn", pf_JsonValue::object());
        pf_JsonValue::Array ids;
        ids.emplace_back(std::uint64_t(7002U));
        pf_JsonValue::Object explicitObject;
        explicitObject.emplace("serviceIds", pf_JsonValue(std::move(ids)));
        both.emplace("explicit", pf_JsonValue(std::move(explicitObject)));
        leafPlacement(document) = pf_JsonValue(std::move(both));
        expectDefinitionRejection(document, "schema.one_of");
    }

    // -- placement: a spawn count of zero starts nothing.
    {
        pf_JsonValue document = pf_ProblemInput::toJson(makeMinimalTree());
        pf_JsonValue::Object spawn;
        spawn.emplace("count", std::uint64_t(0U));
        leafPlacement(document) = makePlacementWith("spawn", pf_JsonValue(std::move(spawn)));
        expectDefinitionRejection(document, "schema.minimum");
    }

    // -- runSpec: 'counted' requires a count. A counted campaign with no count
    // names a repetition the runtime cannot bound.
    {
        pf_JsonValue document = pf_ProblemInput::toJson(makeMinimalTree());
        pf_JsonValue::Object runSpec;
        runSpec.emplace("mode", std::string("counted"));
        document["runSpec"] = pf_JsonValue(std::move(runSpec));
        expectDefinitionRejection(document, "run_spec.count_required");
    }

    // -- runSpec: 'interval' requires a period.
    {
        pf_JsonValue document = pf_ProblemInput::toJson(makeMinimalTree());
        pf_JsonValue::Object runSpec;
        runSpec.emplace("mode", std::string("interval"));
        document["runSpec"] = pf_JsonValue(std::move(runSpec));
        expectDefinitionRejection(document, "run_spec.interval_required");
    }

    // -- runSpec: and the converse in both directions. A count beside a mode
    // that never reads it is a number the author expects to matter, so saying
    // nothing would be the worse answer.
    {
        pf_JsonValue document = pf_ProblemInput::toJson(makeMinimalTree());
        pf_JsonValue::Object runSpec;
        runSpec.emplace("mode", std::string("once"));
        runSpec.emplace("count", std::uint64_t(3U));
        document["runSpec"] = pf_JsonValue(std::move(runSpec));
        expectDefinitionRejection(document, "run_spec.count_not_applicable");
    }
    {
        pf_JsonValue document = pf_ProblemInput::toJson(makeMinimalTree());
        pf_JsonValue::Object runSpec;
        runSpec.emplace("mode", std::string("counted"));
        runSpec.emplace("count", std::uint64_t(3U));
        runSpec.emplace("intervalSeconds", 30.0);
        document["runSpec"] = pf_JsonValue(std::move(runSpec));
        expectDefinitionRejection(document, "run_spec.interval_not_applicable");
    }

    // -- runSpec: 'cron' is a ROADMAP item and is deliberately not spellable.
    // A mode the schema cannot express cannot be authored and then silently
    // ignored, which is the whole reason it is absent from the enum rather
    // than present and refused.
    {
        pf_JsonValue document = pf_ProblemInput::toJson(makeMinimalTree());
        pf_JsonValue::Object runSpec;
        runSpec.emplace("mode", std::string("cron"));
        document["runSpec"] = pf_JsonValue(std::move(runSpec));
        expectDefinitionRejection(document, "schema.enum");
    }
    {
        pf_JsonValue document = pf_ProblemInput::toJson(makeMinimalTree());
        pf_JsonValue::Object runSpec;
        runSpec.emplace("mode", std::string("event_triggered"));
        document["runSpec"] = pf_JsonValue(std::move(runSpec));
        expectDefinitionRejection(document, "schema.enum");
    }

    // -- runSpec: 'mode' is required. A schedule that does not say what kind
    // of schedule it is has nothing to default to.
    {
        pf_JsonValue document = pf_ProblemInput::toJson(makeMinimalTree());
        pf_JsonValue::Object runSpec;
        runSpec.emplace("overlap", std::string("queue"));
        document["runSpec"] = pf_JsonValue(std::move(runSpec));
        expectDefinitionRejection(document, "schema.required");
    }

    // -- observability: the include vocabulary is closed.
    {
        pf_JsonValue document = pf_ProblemInput::toJson(makeMinimalTree());
        pf_JsonValue::Array include;
        include.emplace_back(std::string("everything"));
        pf_JsonValue::Object results;
        results.emplace("include", pf_JsonValue(std::move(include)));
        pf_JsonValue::Object observability;
        observability.emplace("results", pf_JsonValue(std::move(results)));
        document["observability"] = pf_JsonValue(std::move(observability));
        expectDefinitionRejection(document, "schema.enum");
    }

    // -- observability: so is the log display vocabulary.
    {
        pf_JsonValue document = pf_ProblemInput::toJson(makeMinimalTree());
        pf_JsonValue::Object logs;
        logs.emplace("display", std::string("screen"));
        pf_JsonValue::Object observability;
        observability.emplace("logs", pf_JsonValue(std::move(logs)));
        document["observability"] = pf_JsonValue(std::move(observability));
        expectDefinitionRejection(document, "schema.enum");
    }

    // -- catalog: applicationId is a stable ID. A catalogue key that cannot be
    // spelled in a path or a topic name is not a key. This is catalog's ONLY
    // rule -- the block is otherwise inert and is never refused.
    {
        pf_JsonValue document = pf_ProblemInput::toJson(makeMinimalTree());
        pf_JsonValue::Object catalog;
        catalog.emplace("applicationId", std::string("fleet router/v2"));
        document["catalog"] = pf_JsonValue(std::move(catalog));
        expectDefinitionRejection(document, "catalog.application_id");
    }

    // -- solver.guarantee: 'fallback' with nothing to fall back onto. Refused
    // rather than defaulted, because every candidate default would be the
    // schema choosing an engine the author did not.
    {
        pf_JsonValue document = pf_ProblemInput::toJson(makeMinimalTree());
        pf_JsonValue::Object onUncertified;
        onUncertified.emplace("action", std::string("fallback"));
        pf_JsonValue::Object guarantee;
        guarantee.emplace("onUncertified", pf_JsonValue(std::move(onUncertified)));
        leafSolver(document)["guarantee"] = pf_JsonValue(std::move(guarantee));
        expectDefinitionRejection(document, "solver.guarantee_fallback_engine_required");
    }

    // -- solver.guarantee: the fallback engine must be legal for THIS role,
    // per the same engine/role table solver.engine_role_incompatible uses.
    // DIP drives a Dantzig-Wolfe master and is meaningless on a subproblem, so
    // it is not a fallback this role could ever take.
    {
        pf_JsonValue document = pf_ProblemInput::toJson(makeMinimalTree());
        pf_JsonValue::Object onUncertified;
        onUncertified.emplace("action", std::string("fallback"));
        onUncertified.emplace("engine", std::string("dip"));
        pf_JsonValue::Object guarantee;
        guarantee.emplace("onUncertified", pf_JsonValue(std::move(onUncertified)));
        leafSolver(document)["guarantee"] = pf_JsonValue(std::move(guarantee));
        expectDefinitionRejection(
            document, "solver.guarantee_fallback_engine_role_incompatible");
    }

    // -- solver.guarantee: the requirement vocabulary is closed.
    {
        pf_JsonValue document = pf_ProblemInput::toJson(makeMinimalTree());
        pf_JsonValue::Object guarantee;
        guarantee.emplace("requirement", std::string("probably_exact"));
        leafSolver(document)["guarantee"] = pf_JsonValue(std::move(guarantee));
        expectDefinitionRejection(document, "schema.enum");
    }
}

} // namespace

//--------------------------------------------------------------------------
// THE CONTRACT -- every SEMANTIC reject of the speculation and certification
// blocks.
//
// The RATCHET entries (S1, S2, S3) are pinned, retired and FLIPPED, by
// tests/unit/pf_RefusalInventory_Engines_Tests.cpp.
// What is pinned HERE is the other half: the document errors that survive both
// retirements and that a file pinning only the ratchet would lose the moment
// its entries flip.
//
// The fields are assembled in the JSON (docs/design/sf_campaign_schema.md
// s2.2).
//--------------------------------------------------------------------------

/** Build one speculation block, so each case perturbs exactly one fact. */
pf_JsonValue makeSpeculationBlock(std::uint64_t columns, double epsilon)
{
    pf_JsonValue::Object perturbation;
    perturbation.emplace("epsilon", pf_JsonValue(epsilon));
    pf_JsonValue::Object speculation;
    speculation.emplace("columns", pf_JsonValue(columns));
    speculation.emplace("perturbation", pf_JsonValue(std::move(perturbation)));
    return pf_JsonValue(std::move(speculation));
}

/** A minimal tree whose named service carries `speculation`. */
pf_JsonValue withSpeculation(
    const std::string& servicePointer,
    pf_JsonValue speculation,
    pf_SolverEngine engine = pf_SolverEngine::Symphony)
{
    pf_ProblemDefinition problem = makeMinimalTree();
    if (servicePointer.find("priceSubproblem") != std::string::npos)
    {
        problem.nodes.at("leaf").services.at(pf_ServiceRole::PriceSubproblem)
               .solver.engine = engine;
    }
    pf_JsonValue document = pf_ProblemInput::toJson(problem);
    pf_JsonValue* solver = document.findPointer(servicePointer + "/solver");
    assert(solver != nullptr && solver->isObject());
    solver->asObject().emplace("speculation", std::move(speculation));
    return document;
}

/**
 * A riderTimeout block from three already-typed JSON
 * values, so a domain case can hand the validator the exact JSON number the
 * document would have carried rather than one the helper chose.
 */
pf_JsonValue makeRiderTimeoutRawBlock(
    pf_JsonValue deadlineSeconds,
    pf_JsonValue retries,
    pf_JsonValue onExhaustion)
{
    pf_JsonValue::Object block;
    block.emplace("deadlineSeconds", std::move(deadlineSeconds));
    block.emplace("retries", std::move(retries));
    block.emplace("onExhaustion", std::move(onExhaustion));
    return pf_JsonValue(std::move(block));
}

/** The WELL-FORMED riderTimeout: 30 seconds, 2 retries, the named response. */
pf_JsonValue makeRiderTimeoutBlock(const std::string& onExhaustion)
{
    return makeRiderTimeoutRawBlock(
        pf_JsonValue(30.0),
        pf_JsonValue(static_cast<std::uint64_t>(2)),
        pf_JsonValue(onExhaustion));
}

/** A minimal tree whose leaf carries a guarantee with the given policy. */
pf_JsonValue withCertificationPolicy(pf_JsonValue::Object policy)
{
    pf_ProblemDefinition problem = makeMinimalTree();
    problem.nodes.at("leaf").services.at(pf_ServiceRole::PriceSubproblem)
           .solver.guarantee.present = true;
    pf_JsonValue document = pf_ProblemInput::toJson(problem);
    pf_JsonValue* guarantee =
        document.findPointer("/topology/nodes/leaf/services/priceSubproblem/solver/guarantee");
    assert(guarantee != nullptr && guarantee->isObject());
    pf_JsonValue::Object certification;
    certification.emplace("policy", pf_JsonValue(std::move(policy)));
    guarantee->asObject().emplace("certification", pf_JsonValue(std::move(certification)));
    return document;
}

/**
 * A minimal tree whose leaf carries a guarantee with the
 * given certification policy AND the given riderTimeout beside it.
 */
pf_JsonValue withCertificationRider(pf_JsonValue::Object policy, pf_JsonValue riderTimeout)
{
    pf_ProblemDefinition problem = makeMinimalTree();
    problem.nodes.at("leaf").services.at(pf_ServiceRole::PriceSubproblem)
           .solver.guarantee.present = true;
    pf_JsonValue document = pf_ProblemInput::toJson(problem);
    pf_JsonValue* guarantee =
        document.findPointer("/topology/nodes/leaf/services/priceSubproblem/solver/guarantee");
    assert(guarantee != nullptr && guarantee->isObject());
    pf_JsonValue::Object certification;
    certification.emplace("policy", pf_JsonValue(std::move(policy)));
    certification.emplace("riderTimeout", std::move(riderTimeout));
    guarantee->asObject().emplace("certification", pf_JsonValue(std::move(certification)));
    return document;
}

void testSpeculationAndCertificationAbuse()
{
    const std::string leafService  = "/topology/nodes/leaf/services/priceSubproblem";
    const std::string rootService  = "/topology/nodes/root/services/priceMaster";

    // A farm at a MASTER perturbs a reduced-cost vector that role never
    // receives. Refused by ROLE, and the diagnostic must say so rather than
    // reporting the ratchet -- legality is decided before capability.
    expectDefinitionRejection(
        withSpeculation(rootService, makeSpeculationBlock(4U, 0.05)),
        "solver.speculation_role_incompatible");

    // An engine with no adapter in this build has no lp capability, so it
    // could not answer the perturbed exchanges a farm is made of. ROLE-LEGAL,
    // CAPABILITY-REFUSED.
    expectDefinitionRejection(
        withSpeculation(leafService, makeSpeculationBlock(4U, 0.05), pf_SolverEngine::Custom),
        "solver.speculation_lp_capability_required");

    // A farm of one is the absence of the block; seventeen needs a batching
    // strategy this version does not state. Both ends refused, neither
    // clamped.
    expectDefinitionRejection(
        withSpeculation(leafService, makeSpeculationBlock(1U, 0.05)), "schema.minimum");
    expectDefinitionRejection(
        withSpeculation(leafService, makeSpeculationBlock(17U, 0.05)), "schema.maximum");

    // epsilon is an OPEN interval at both ends: zero perturbs nothing, and one
    // admits a sign flip, which is a different problem rather than a
    // neighbouring view of this one.
    expectDefinitionRejection(
        withSpeculation(leafService, makeSpeculationBlock(4U, 0.0)), "schema.minimum");
    expectDefinitionRejection(
        withSpeculation(leafService, makeSpeculationBlock(4U, 1.0)), "schema.maximum");
    expectDefinitionRejection(
        withSpeculation(leafService, makeSpeculationBlock(4U, 1.5)), "schema.maximum");

    // A block missing either required member is an incomplete document, not a
    // defaulted one: a farm size the author did not state is a cost the author
    // did not choose.
    {
        pf_JsonValue::Object columnsOnly;
        columnsOnly.emplace("columns", pf_JsonValue(static_cast<std::uint64_t>(4)));
        expectDefinitionRejection(
            withSpeculation(leafService, pf_JsonValue(std::move(columnsOnly))),
            "schema.required");
    }

    //----------------------------------------------------------------------
    // THE CARRIAGE, ADVERSARIALLY.
    //
    // ADDITIVE, and beside the refusals above rather than instead of them: the
    // four cases before this point are the two SEMANTIC rules and the two range
    // rules, none of which retires, and all four fire. A block passing all of
    // them is ACCEPTED and CARRIED, so the abuse
    // worth writing is abuse of the CARRIAGE: a value that survives the trip
    // as something other than what the document said would make the runtime
    // farm a different vector from the one the document states.
    //----------------------------------------------------------------------
    {
        // The boundary epsilons: the smallest and largest doubles the open
        // interval (0, 1) admits either side of the fixture's own 0.2. Each
        // must arrive as the SAME double, because the master multiplies every
        // published coefficient by (1 + epsilon*u).
        const double epsilons[] = { 1e-300, 0.05, 0.2, 0.30000000000000004,
                                    0.9999999999999999 };
        for (std::size_t index = 0; index < sizeof(epsilons) / sizeof(epsilons[0]); index++)
        {
            pf_JsonValue document =
                withSpeculation(leafService, makeSpeculationBlock(4U, epsilons[index]));
            pf_ProblemDefinition parsed;
            pf_ProblemInput_Report report;
            pf_ProblemInput_Options options;
            options.resolveExternalResources = false;
            const pf_Status status =
                pf_ProblemInput::parseProblemValue(document, parsed, report, options);
            assert(status.ok());
            const pf_SolverSpeculation& farm =
                parsed.nodes.at("leaf").services.at(pf_ServiceRole::PriceSubproblem)
                      .solver.speculation;
            assert(farm.present);
            assert(farm.epsilon == epsilons[index]);

            // And through canonicalization, which is where a lossy number
            // formatter would show up.
            pf_ProblemDefinition reparsed;
            pf_ProblemInput_Report reparseReport;
            pf_ProblemInput::parseProblemValue(
                pf_ProblemInput::toJson(parsed), reparsed, reparseReport, options);
            assert(reparsed.nodes.at("leaf").services.at(pf_ServiceRole::PriceSubproblem)
                           .solver.speculation.epsilon == epsilons[index]);
        }
    }
    {
        // The farm size at BOTH ends of its closed range, and a seed at the top
        // of the 64-bit range -- the value a narrowing conversion loses first.
        pf_JsonValue::Object perturbation;
        perturbation.emplace("epsilon", pf_JsonValue(0.2));
        perturbation.emplace(
            "seed", pf_JsonValue(static_cast<std::uint64_t>(18446744073709551615ULL)));
        pf_JsonValue::Object speculation;
        speculation.emplace("columns", pf_JsonValue(static_cast<std::uint64_t>(16)));
        speculation.emplace("perturbation", pf_JsonValue(std::move(perturbation)));

        pf_JsonValue document = withSpeculation(leafService, pf_JsonValue(std::move(speculation)));
        pf_ProblemDefinition parsed;
        pf_ProblemInput_Report report;
        pf_ProblemInput_Options options;
        options.resolveExternalResources = false;
        const pf_Status status =
            pf_ProblemInput::parseProblemValue(document, parsed, report, options);
        assert(status.ok());
        const pf_SolverSpeculation& farm =
            parsed.nodes.at("leaf").services.at(pf_ServiceRole::PriceSubproblem)
                  .solver.speculation;
        assert(farm.columns == 16U);
        assert(farm.seed == 18446744073709551615ULL);
    }
    {
        // A REFUSED block carries NOTHING. The role rule fires, and a codec
        // that populated the struct on its way to a refusal would hand a later
        // stage a definition the document never earned.
        pf_JsonValue document =
            withSpeculation(rootService, makeSpeculationBlock(4U, 0.05));
        pf_ProblemDefinition parsed;
        pf_ProblemInput_Report report;
        pf_ProblemInput_Options options;
        options.resolveExternalResources = false;
        const pf_Status status =
            pf_ProblemInput::parseProblemValue(document, parsed, report, options);
        assert(!status.ok());
        assert(!parsed.nodes.at("root").services.at(pf_ServiceRole::PriceMaster)
                      .solver.speculation.present);
    }

    //----------------------------------------------------------------------
    // THE CERTIFICATION POLICY'S CARRIAGE, adversarially. Beside the cases
    // above, not instead of them: the two SEMANTIC sampleRate rules below this
    // block fire as well.
    //----------------------------------------------------------------------
    {
        // THE SAMPLE RATE IS COMPARED AGAINST A DRAW, so it must arrive as the
        // IDENTICAL double or the run samples a different set of claims from
        // the one the document states. These are the boundaries of the half-open
        // interval the codec admits, either side of the fixture's own 0.5.
        const double rates[] = { 5e-324, 0.1, 0.5, 0.30000000000000004,
                                 0.9999999999999999, 1.0 };
        for (std::size_t index = 0; index < sizeof(rates) / sizeof(rates[0]); index++)
        {
            pf_JsonValue::Object policy;
            policy.emplace("mode", pf_JsonValue(std::string("sampled")));
            policy.emplace("sampleRate", pf_JsonValue(rates[index]));
            policy.emplace("seed", pf_JsonValue(static_cast<std::uint64_t>(20260816)));

            pf_ProblemDefinition parsed;
            pf_ProblemInput_Report report;
            pf_ProblemInput_Options options;
            options.resolveExternalResources = false;
            const pf_Status status = pf_ProblemInput::parseProblemValue(
                withCertificationPolicy(std::move(policy)), parsed, report, options);
            assert(status.ok());
            const pf_SolverCertification& certification =
                parsed.nodes.at("leaf").services.at(pf_ServiceRole::PriceSubproblem)
                      .solver.guarantee.certification;
            assert(certification.present);
            assert(certification.hasSampleRate);
            assert(certification.sampleRate == rates[index]);

            // And through canonicalization, which is where a lossy number
            // formatter would show up.
            pf_ProblemDefinition reparsed;
            pf_ProblemInput_Report reparseReport;
            pf_ProblemInput::parseProblemValue(
                pf_ProblemInput::toJson(parsed), reparsed, reparseReport, options);
            assert(reparsed.nodes.at("leaf").services.at(pf_ServiceRole::PriceSubproblem)
                           .solver.guarantee.certification.sampleRate == rates[index]);
        }
    }
    {
        // A seed at the top of the 64-bit range -- the value a narrowing
        // conversion loses first -- on the mode that has no rate at all.
        pf_JsonValue::Object policy;
        policy.emplace("mode", pf_JsonValue(std::string("terminal_only")));
        policy.emplace(
            "seed", pf_JsonValue(static_cast<std::uint64_t>(18446744073709551615ULL)));

        pf_ProblemDefinition parsed;
        pf_ProblemInput_Report report;
        pf_ProblemInput_Options options;
        options.resolveExternalResources = false;
        const pf_Status status = pf_ProblemInput::parseProblemValue(
            withCertificationPolicy(std::move(policy)), parsed, report, options);
        assert(status.ok());
        const pf_SolverCertification& certification =
            parsed.nodes.at("leaf").services.at(pf_ServiceRole::PriceSubproblem)
                  .solver.guarantee.certification;
        assert(certification.mode == "terminal_only");
        assert(certification.seed == 18446744073709551615ULL);
        assert(!certification.hasSampleRate);
    }
    {
        // A REFUSED policy carries NOTHING, on the same grounds the refused
        // speculation block above does: 'sampled' with no rate is a SEMANTIC
        // rule that never retires, and a codec that populated the struct on its
        // way to a refusal would hand the runtime a policy no document earned.
        pf_JsonValue::Object policy;
        policy.emplace("mode", pf_JsonValue(std::string("sampled")));

        pf_ProblemDefinition parsed;
        pf_ProblemInput_Report report;
        pf_ProblemInput_Options options;
        options.resolveExternalResources = false;
        const pf_Status status = pf_ProblemInput::parseProblemValue(
            withCertificationPolicy(std::move(policy)), parsed, report, options);
        assert(!status.ok());
        assert(!parsed.nodes.at("leaf").services.at(pf_ServiceRole::PriceSubproblem)
                      .solver.guarantee.certification.present);
    }
    {
        // MODE 'always' IS ACCEPTED AND CARRIED IN THE STRUCT, and is NOT
        // EMITTED -- the acceptance pin in canonical bytes. The two facts live
        // at different layers and this case is what keeps them from being
        // confused with one another.
        pf_JsonValue::Object policy;
        policy.emplace("mode", pf_JsonValue(std::string("always")));

        pf_ProblemDefinition parsed;
        pf_ProblemInput_Report report;
        pf_ProblemInput_Options options;
        options.resolveExternalResources = false;
        const pf_Status status = pf_ProblemInput::parseProblemValue(
            withCertificationPolicy(std::move(policy)), parsed, report, options);
        assert(status.ok());
        assert(parsed.nodes.at("leaf").services.at(pf_ServiceRole::PriceSubproblem)
                     .solver.guarantee.certification.present);
        assert(pf_ProblemInput::toJson(parsed).findPointer(
                   "/topology/nodes/leaf/services/priceSubproblem"
                   "/solver/guarantee/certification") == nullptr);
    }

    // sampleRate is a PROBABILITY: zero is 'terminal_only' spelled a second
    // way and anything above one is not a probability at all.
    {
        pf_JsonValue::Object policy;
        policy.emplace("mode", pf_JsonValue(std::string("sampled")));
        policy.emplace("sampleRate", pf_JsonValue(0.0));
        expectDefinitionRejection(withCertificationPolicy(std::move(policy)), "schema.minimum");
    }
    {
        pf_JsonValue::Object policy;
        policy.emplace("mode", pf_JsonValue(std::string("sampled")));
        policy.emplace("sampleRate", pf_JsonValue(1.5));
        expectDefinitionRejection(withCertificationPolicy(std::move(policy)), "schema.maximum");
    }

    // THE PAIRING RULE, both directions. Stated in both because a rule
    // asserted in one direction only is satisfied by a predicate that never
    // fires -- the reason run_spec.count_required has a not_applicable twin.
    {
        pf_JsonValue::Object policy;
        policy.emplace("mode", pf_JsonValue(std::string("sampled")));
        expectDefinitionRejection(
            withCertificationPolicy(std::move(policy)),
            "solver.certification_sample_rate_required");
    }
    {
        pf_JsonValue::Object policy;
        policy.emplace("mode", pf_JsonValue(std::string("always")));
        policy.emplace("sampleRate", pf_JsonValue(0.5));
        expectDefinitionRejection(
            withCertificationPolicy(std::move(policy)),
            "solver.certification_sample_rate_not_applicable");
    }
    {
        pf_JsonValue::Object policy;
        policy.emplace("mode", pf_JsonValue(std::string("terminal_only")));
        policy.emplace("sampleRate", pf_JsonValue(0.5));
        expectDefinitionRejection(
            withCertificationPolicy(std::move(policy)),
            "solver.certification_sample_rate_not_applicable");
    }

    // A mode outside the vocabulary is a typo or an invention, and the
    // diagnostic must be the enum rather than the ratchet: a word this build
    // does not know is not a capability it is withholding.
    {
        pf_JsonValue::Object policy;
        policy.emplace("mode", pf_JsonValue(std::string("never")));
        expectDefinitionRejection(withCertificationPolicy(std::move(policy)), "schema.enum");
    }

    // A certification object with no policy is a block with nothing in it.
    {
        pf_ProblemDefinition problem = makeMinimalTree();
        problem.nodes.at("leaf").services.at(pf_ServiceRole::PriceSubproblem)
               .solver.guarantee.present = true;
        pf_JsonValue document = pf_ProblemInput::toJson(problem);
        pf_JsonValue* guarantee = document.findPointer(leafService + "/solver/guarantee");
        assert(guarantee != nullptr && guarantee->isObject());
        guarantee->asObject().emplace("certification", pf_JsonValue(pf_JsonValue::Object()));
        expectDefinitionRejection(document, "schema.required");
    }

    // THE POSITIVE CONTROL. Without it every case above could be passing on an
    // unrelated defect in the shared builder: the same tree with the same
    // guarantee and a mode this build DOES execute is accepted.
    {
        pf_JsonValue::Object policy;
        policy.emplace("mode", pf_JsonValue(std::string("always")));
        expectDefinitionAccepted(
            withCertificationPolicy(std::move(policy)),
            "certification policy mode 'always'");
    }

    //----------------------------------------------------------------------
    // riderTimeout, ADVERSARIALLY, beside the cases above rather than instead
    // of them: every certification case before this point is a SEMANTIC rule
    // that never retires, and all of them fire.
    //
    // The two rules asserted here are the PAIRING rule and the DOMAIN rule, in
    // that order, because that is the order the validator applies them in and
    // an abuse case that could be satisfied by either tells you neither.
    //----------------------------------------------------------------------
    {
        // A riderTimeout beside a mode that defers NOTHING is a deadline on an
        // exchange that never happens.
        pf_JsonValue::Object policy;
        policy.emplace("mode", pf_JsonValue(std::string("always")));
        expectDefinitionRejection(
            withCertificationRider(std::move(policy), makeRiderTimeoutBlock("fail_run")),
            "solver.rider_timeout_pairing");
    }
    {
        // A certification block that states no policy at all: the pairing rule
        // must still fire, on the path where the policy read gives up.
        pf_ProblemDefinition problem = makeMinimalTree();
        problem.nodes.at("leaf").services.at(pf_ServiceRole::PriceSubproblem)
               .solver.guarantee.present = true;
        pf_JsonValue document = pf_ProblemInput::toJson(problem);
        pf_JsonValue* guarantee = document.findPointer(leafService + "/solver/guarantee");
        assert(guarantee != nullptr && guarantee->isObject());
        pf_JsonValue::Object certification;
        certification.emplace("riderTimeout", makeRiderTimeoutBlock("fail_run"));
        guarantee->asObject().emplace("certification", pf_JsonValue(std::move(certification)));
        expectDefinitionRejection(document, "solver.rider_timeout_pairing");
    }
    {
        // A riderTimeout ONE LEVEL TOO HIGH, with no certification block around
        // it at all. Without this rule the block would be dropped in silence
        // wherever unknown properties are tolerated.
        pf_ProblemDefinition problem = makeMinimalTree();
        problem.nodes.at("leaf").services.at(pf_ServiceRole::PriceSubproblem)
               .solver.guarantee.present = true;
        pf_JsonValue document = pf_ProblemInput::toJson(problem);
        pf_JsonValue* guarantee = document.findPointer(leafService + "/solver/guarantee");
        assert(guarantee != nullptr && guarantee->isObject());
        guarantee->asObject().emplace("riderTimeout", makeRiderTimeoutBlock("fail_run"));
        expectDefinitionRejection(document, "solver.rider_timeout_pairing");
    }

    // THE DOMAINS. Each is asserted against a WELL-PAIRED block, so the pairing
    // rule cannot be what refused it.
    {
        pf_JsonValue::Object policy;
        policy.emplace("mode", pf_JsonValue(std::string("terminal_only")));
        expectDefinitionRejection(
            withCertificationRider(
                std::move(policy),
                makeRiderTimeoutRawBlock(pf_JsonValue(0.0),
                                         pf_JsonValue(static_cast<std::uint64_t>(2)),
                                         pf_JsonValue(std::string("fail_run")))),
            "solver.rider_timeout_domain");
    }
    {
        pf_JsonValue::Object policy;
        policy.emplace("mode", pf_JsonValue(std::string("terminal_only")));
        expectDefinitionRejection(
            withCertificationRider(
                std::move(policy),
                makeRiderTimeoutRawBlock(pf_JsonValue(-1.0),
                                         pf_JsonValue(static_cast<std::uint64_t>(2)),
                                         pf_JsonValue(std::string("fail_run")))),
            "solver.rider_timeout_domain");
    }
    {
        pf_JsonValue::Object policy;
        policy.emplace("mode", pf_JsonValue(std::string("terminal_only")));
        expectDefinitionRejection(
            withCertificationRider(
                std::move(policy),
                makeRiderTimeoutRawBlock(pf_JsonValue(30.0),
                                         pf_JsonValue(static_cast<std::int64_t>(-1)),
                                         pf_JsonValue(std::string("fail_run")))),
            "solver.rider_timeout_domain");
    }
    {
        // A fractional retry count. readUInt64() would have called this a type
        // error; the contract names the domain code, so the read is by hand.
        pf_JsonValue::Object policy;
        policy.emplace("mode", pf_JsonValue(std::string("terminal_only")));
        expectDefinitionRejection(
            withCertificationRider(
                std::move(policy),
                makeRiderTimeoutRawBlock(pf_JsonValue(30.0),
                                         pf_JsonValue(1.5),
                                         pf_JsonValue(std::string("fail_run")))),
            "solver.rider_timeout_domain");
    }
    {
        pf_JsonValue::Object policy;
        policy.emplace("mode", pf_JsonValue(std::string("terminal_only")));
        expectDefinitionRejection(
            withCertificationRider(
                std::move(policy),
                makeRiderTimeoutRawBlock(pf_JsonValue(30.0),
                                         pf_JsonValue(static_cast<std::uint64_t>(2)),
                                         pf_JsonValue(std::string("explode")))),
            "solver.rider_timeout_domain");
    }
    {
        // A block missing a required member is an incomplete document, not a
        // defaulted one -- the grounds the speculation block's own required
        // members are refused on.
        pf_JsonValue::Object policy;
        policy.emplace("mode", pf_JsonValue(std::string("terminal_only")));
        pf_JsonValue::Object partial;
        partial.emplace("deadlineSeconds", pf_JsonValue(30.0));
        expectDefinitionRejection(
            withCertificationRider(std::move(policy), pf_JsonValue(std::move(partial))),
            "schema.required");
    }

    // AND THE RATCHET, adversarially -- ENTRY T1 RETIRED.
    //
    // The two spellings travel through one code and are two inventory entries,
    // and the distinction is observable: T1 ('fail_run') is accepted and
    // carried; T2 ('degrade') is refused with solver.rider_timeout_not_executed.
    {
        // T1, 'fail_run' -- ACCEPTED, and the block reaches the struct with
        // every value the document stated. Asserted HERE, adversarially,
        // because a carriage that accepted the document and then dropped the
        // block would satisfy an acceptance-only check while being the exact
        // defect the carriage exists to avoid.
        pf_JsonValue::Object policy;
        policy.emplace("mode", pf_JsonValue(std::string("sampled")));
        policy.emplace("sampleRate", pf_JsonValue(0.25));
        const pf_JsonValue document =
            withCertificationRider(std::move(policy), makeRiderTimeoutBlock("fail_run"));
        expectDefinitionAccepted(document, "riderTimeout onExhaustion fail_run (T1, FR3a)");

        pf_ProblemInput_Report report;
        pf_ProblemDefinition parsed;
        const pf_Status status = pf_ProblemInput::parseProblemValue(document, parsed, report);
        assert(status.ok());
        assert(!hasDiagnostic(report, "solver.rider_timeout_not_executed"));
        const pf_SolverCertification& carried =
            parsed.nodes.at("leaf").services.at(pf_ServiceRole::PriceSubproblem)
                  .solver.guarantee.certification;
        assert(carried.present);
        assert(carried.hasRiderTimeout);
        assert(carried.riderDeadlineSeconds == 30.0);
        assert(carried.riderRetries == 2ULL);
        assert(carried.riderOnExhaustion == std::string("fail_run"));
    }
    {
        // T2, 'degrade' -- STILL REFUSED, through the same code, and the
        // refusal is still TOTAL: neither the rider block nor the certification
        // block beside it reaches the struct.
        pf_JsonValue::Object policy;
        policy.emplace("mode", pf_JsonValue(std::string("sampled")));
        policy.emplace("sampleRate", pf_JsonValue(0.25));
        const pf_JsonValue document =
            withCertificationRider(std::move(policy), makeRiderTimeoutBlock("degrade"));
        expectDefinitionRejection(document, "solver.rider_timeout_not_executed");

        pf_ProblemInput_Report report;
        pf_ProblemDefinition parsed;
        const pf_Status status = pf_ProblemInput::parseProblemValue(document, parsed, report);
        assert(!status);
        const pf_SolverCertification& refusedCert =
            parsed.nodes.at("leaf").services.at(pf_ServiceRole::PriceSubproblem)
                  .solver.guarantee.certification;
        assert(!refusedCert.present);
        assert(!refusedCert.hasRiderTimeout);
    }
}

int main()
{
    testHashesAndJsonLimits();
    testDeepTopologyIsStackSafe();
    testTrueReplayAndMidFlightCas();
    testResourcePinsAndExplicitRefresh();
    testSourceDigestIntentAndReplayWindow();
    testMarkerCompatibilityAndObserverReentrancy();
    testSolverSpecificationAbuse();
    testControlCommandAbuse();
    testResultsScopeAndParadigmUniformityAbuse();
    testRuntimeSummaryAbuse();
    testResourceRecourseAndPolicyRules();
    testWorkbenchContractAbuse();
    testSpeculationAndCertificationAbuse();
    std::cout << "pf_ProblemInput adversarial tests passed\n";
    return 0;
}
