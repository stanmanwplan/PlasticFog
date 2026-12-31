//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_InputRules_Tests.cpp -- RULES OF THE PROBLEM-INPUT MANAGER'S COMMITS, each a named case on the manager itself
// (the DDS-free problem-input library).
//
//   pf_InputRules_Tests metadata_interrupt   a resource's metadata alone is no change to what is solved
//   pf_InputRules_Tests replay_window        a replacement of the same problem keeps the update ids already consumed

#include "pf_ProblemInput_Manager.h"

#include <iostream>
#include <string>
#include <utility>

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

std::string examplePath(const char* name)
{
#ifdef PF_PROBLEM_INPUT_SOURCE_DIR
    return std::string(PF_PROBLEM_INPUT_SOURCE_DIR) + "/examples/" + name;
#else
    return std::string("examples/") + name;
#endif
}

bool hasDiagnostic(const pf_ProblemInput_Report& report, const std::string& code)
{
    for (const auto& diagnostic : report.diagnostics())
    {
        if (diagnostic.code == code) return true;
    }
    return false;
}

bool submitExample(pf_ProblemInput_Manager& manager)
{
    pf_ProblemInput_Report report;
    pf_ProblemInput_Commit commit;
    const pf_Status submitted = manager.submitFile(examplePath("pf_problem_nested_mixed.example.json"), commit, report);
    if (!submitted) std::cout << report.toText();
    return static_cast<bool>(submitted);
}

// One JSON-patch operation against the definition the manager holds.
pf_ProblemUpdate patchOf(const std::string& updateId, const pf_ProblemDefinition& base, const char* op,
                         const std::string& path, pf_JsonValue value, pf_InterruptDirective interrupt)
{
    pf_ProblemUpdate update;
    update.updateId = updateId;
    update.problemId = base.problemId;
    update.baseRevision = base.revision;
    update.baseContentHash = base.contentHash;
    update.mode = pf_ProblemUpdateMode::JsonPatch;
    update.interrupt = interrupt;
    pf_JsonValue::Object operation;
    operation.emplace("op", op);
    operation.emplace("path", path);
    operation.emplace("value", std::move(value));
    pf_JsonValue::Array patch;
    patch.emplace_back(pf_JsonValue(std::move(operation)));
    update.payload = pf_JsonValue(std::move(patch));
    return update;
}

void caseMetadataInterrupt()
{
    pf_ProblemInput_Manager manager;
    check(submitExample(manager), "the example definition is accepted");
    const auto base = manager.snapshot();
    if (!base || base->models.empty()) { check(false, "the definition holds a model"); return; }
    const std::string modelId = base->models.begin()->first;

    // a note on the model, and nothing else: interrupt auto
    pf_JsonValue::Object note;
    note.emplace("note", "reviewed");
    const pf_ProblemUpdate update = patchOf("metadata-only", *base, "add", "/resources/models/" + modelId + "/metadata",
                                            pf_JsonValue(std::move(note)), pf_InterruptDirective::Auto);
    pf_ProblemInput_Report report;
    pf_ProblemInput_Commit commit;
    const pf_Status applied = manager.applyUpdate(update, commit, report);
    if (!applied) std::cout << report.toText();
    check(static_cast<bool>(applied), "an update that adds a note to a model's metadata is committed");
    std::cout << "      model_logic=" << (commit.changes.modelLogicChanged ? 1 : 0) << " metadata=" << (commit.changes.metadataChanged ? 1 : 0)
              << " interrupt=" << (commit.requiresSolveInterrupt ? 1 : 0) << "\n";
    check(commit.changes.metadataChanged && !commit.changes.modelLogicChanged && commit.changes.affectedModelIds.empty(),
          "it is a metadata change: the model's logic is what it was");
    check(!commit.requiresSolveInterrupt, "and under interrupt auto it asks for no interruption of a running solve");

    // the control: the model's own source is model logic (another of the example's model files)
    const auto after = manager.snapshot();
    const pf_ProblemUpdate logic = patchOf("logic", *after, "replace", "/resources/models/" + modelId + "/source/file",
                                           pf_JsonValue("nested_mixed/L0_sub.zpl"), pf_InterruptDirective::Auto);
    pf_ProblemInput_Report logicReport;
    pf_ProblemInput_Commit logicCommit;
    const pf_Status logicApplied = manager.applyUpdate(logic, logicCommit, logicReport);
    if (!logicApplied) std::cout << logicReport.toText();
    check(static_cast<bool>(logicApplied), "the control, a change of the model's source file, is committed");
    check(logicCommit.changes.modelLogicChanged && logicCommit.requiresSolveInterrupt,
          "a change of the model's source is model logic and asks for an interruption");
}

// A key named placement inside a node's metadata is metadata: the update is a metadata change, and a running subtree
// does not refuse it as a placement change.
void caseMetadataNames()
{
    pf_ProblemInput_Manager manager;
    check(submitExample(manager), "the example definition is accepted");
    const auto base = manager.snapshot();
    if (!base || base->nodes.empty()) { check(false, "the definition holds a node"); return; }
    const std::string nodeId = base->nodes.begin()->first;
    const std::string nodePointer = "/topology/nodes/" + pf_Json::escapePointerToken(nodeId);

    // the node's metadata first, so that the next patch names a key inside it
    pf_JsonValue::Object note;
    note.emplace("note", "reviewed");
    const pf_ProblemUpdate first = patchOf("metadata-object", *base, "add", nodePointer + "/metadata",
                                           pf_JsonValue(std::move(note)), pf_InterruptDirective::Auto);
    pf_ProblemInput_Report firstReport;
    pf_ProblemInput_Commit firstCommit;
    const pf_Status firstApplied = manager.applyUpdate(first, firstCommit, firstReport);
    if (!firstApplied) std::cout << firstReport.toText();
    check(static_cast<bool>(firstApplied), "an update that gives the node a metadata object is committed");

    const auto withNote = manager.snapshot();
    const pf_ProblemUpdate named = patchOf("metadata-named-placement", *withNote, "add", nodePointer + "/metadata/placement",
                                           pf_JsonValue("east wing"), pf_InterruptDirective::Auto);

    // against a summary in which the node is solving
    pf_RuntimeTopologySummary summary = pf_RuntimeTopology::fromDefinition(*withNote);
    const auto running = summary.nodes.find(nodeId);
    if (running == summary.nodes.end()) { check(false, "the summary holds the node"); return; }
    running->second.runState = pf_NodeRunState::Solving;
    pf_ProblemInput_Report runtimeReport;
    const pf_Status allowed = manager.validateUpdateAgainstRuntime(named, summary, runtimeReport);
    std::cout << "      against a solving node: " << (allowed ? "allowed" : "refused")
              << (hasDiagnostic(runtimeReport, "update.running_placement_change") ? " (running_placement_change)" : "") << "\n";
    check(static_cast<bool>(allowed) && !hasDiagnostic(runtimeReport, "update.running_placement_change"),
          "a running subtree does not refuse a key named placement inside the node's metadata");

    pf_ProblemInput_Report report;
    pf_ProblemInput_Commit commit;
    const pf_Status applied = manager.applyUpdate(named, commit, report);
    if (!applied) std::cout << report.toText();
    check(static_cast<bool>(applied), "the update is committed");
    std::cout << "      placement=" << (commit.changes.placementChanged ? 1 : 0) << " metadata=" << (commit.changes.metadataChanged ? 1 : 0)
              << " interrupt=" << (commit.requiresSolveInterrupt ? 1 : 0) << "\n";
    check(commit.changes.metadataChanged && !commit.changes.placementChanged && !commit.changes.topologyChanged,
          "it is a metadata change, not a placement change");
    check(!commit.requiresSolveInterrupt, "and under interrupt auto it asks for no interruption");
}

// A member the target lacks takes the patch merged into nothing (RFC 7396): a null inside it removes a member, and
// none is kept, whether the parent is there or not.
void caseMergeNulls()
{
    pf_JsonValue::Object inner;
    inner.emplace("obsolete", pf_JsonValue(nullptr));
    inner.emplace("window", pf_JsonValue(5));
    pf_JsonValue::Object outer;
    outer.emplace("limits", pf_JsonValue(std::move(inner)));
    const pf_JsonValue patch(std::move(outer));

    pf_JsonValue absent = pf_JsonValue::object();
    pf_JsonValue::Object withEmpty;
    withEmpty.emplace("limits", pf_JsonValue::object());
    pf_JsonValue present(std::move(withEmpty));

    const bool appliedAbsent = static_cast<bool>(pf_Json::applyMergePatch(absent, patch, nullptr));
    const bool appliedPresent = static_cast<bool>(pf_Json::applyMergePatch(present, patch, nullptr));
    check(appliedAbsent && appliedPresent, "the patch applies to both targets");
    std::cout << "      to {}: " << absent.dump(0) << "; to {\"limits\":{}}: " << present.dump(0) << "\n";
    check(absent == present, "a new parent and an existing one give the same result");
    const auto limits = absent.asObject().find("limits");
    check(limits != absent.asObject().end() && limits->second.isObject() && limits->second.asObject().size() == 1U
              && limits->second.asObject().count("window") == 1U,
          "the new member holds window alone: its null is not kept");
}

void caseReplayWindow()
{
    pf_ProblemInput_Manager manager;
    check(submitExample(manager), "the example definition is accepted (revision 1)");
    const auto first = manager.snapshot();
    if (!first) { check(false, "the manager holds the definition"); return; }

    const pf_ProblemUpdate update = patchOf("update-A", *first, "replace", "/execution/timeLimitSeconds",
                                            pf_JsonValue(120.0), pf_InterruptDirective::Never);
    pf_ProblemInput_Report report;
    pf_ProblemInput_Commit commit;
    const pf_Status applied = manager.applyUpdate(update, commit, report);
    if (!applied) std::cout << report.toText();
    check(static_cast<bool>(applied) && manager.revision() == 2U, "update-A is committed (revision 2)");

    check(submitExample(manager) && manager.revision() == 3U, "the same problem is submitted whole again (revision 3)");
    const auto third = manager.snapshot();
    if (!third) { check(false, "the manager holds the replacement"); return; }

    // the consumed id, pinned to the replacement's revision and hash
    const pf_ProblemUpdate again = patchOf("update-A", *third, "replace", "/execution/timeLimitSeconds",
                                           pf_JsonValue(240.0), pf_InterruptDirective::Never);
    pf_ProblemInput_Report againReport;
    pf_ProblemInput_Commit againCommit;
    const pf_Status replayed = manager.applyUpdate(again, againCommit, againReport);
    std::cout << "      replayed_commit=" << (replayed ? 1 : 0) << " revision=" << manager.revision() << "\n";
    check(!replayed && hasDiagnostic(againReport, "manager.update_replayed"),
          "an update id consumed before the replacement is still refused as a replay after it");
    check(manager.revision() == 3U, "and the definition is what the replacement made it");
}

}   // namespace

// A catalog block with a title and no applicationId: the document parses, and its canonical form, read back, parses
// too and still has no applicationId.
void caseCatalogIdAbsent()
{
    const std::string text =
        "{\"schemaVersion\":\"pf.problem_definition.v1\",\"catalog\":{\"title\":\"A title alone\",\"tags\":[\"t\"]},"
        "\"problem\":{\"id\":\"titled\",\"version\":\"1.0.0\"},\"topology\":{\"rootNodeId\":\"root\"}}";
    pf_ProblemDefinition first;
    pf_ProblemInput_Report firstReport;
    (void)pf_ProblemInput::parseProblemText(text, first, firstReport);
    bool firstIdError = false;
    for (const auto& item : firstReport.diagnostics()) if (item.code == "catalog.application_id") firstIdError = true;
    check(!firstIdError, "the document with no applicationId raises no applicationId error");
    const pf_JsonValue* catalog = first.canonicalDocument.find("catalog");
    check(catalog != nullptr && catalog->isObject() && catalog->find("applicationId") == nullptr,
          "its canonical catalog block has no applicationId");
    pf_ProblemDefinition second;
    pf_ProblemInput_Report secondReport;
    (void)pf_ProblemInput::parseProblemText(first.canonicalDocument.dump(-1), second, secondReport);
    bool secondIdError = false;
    for (const auto& item : secondReport.diagnostics()) if (item.code == "catalog.application_id") secondIdError = true;
    std::cout << "      canonical: " << first.canonicalDocument.dump(-1).substr(0, 160) << "\n";
    check(!secondIdError, "the canonical document, read back, raises no applicationId error");
}

int main(int argc, char** argv)
{
    const std::string which = (argc > 1) ? argv[1] : "";
    if (which == "metadata_interrupt") caseMetadataInterrupt();
    else if (which == "metadata_names") caseMetadataNames();
    else if (which == "merge_nulls") caseMergeNulls();
    else if (which == "replay_window") caseReplayWindow();
    else if (which == "catalog_id_absent") caseCatalogIdAbsent();
    else
    {
        std::cout << "usage: pf_InputRules_Tests metadata_interrupt|replay_window\n";
        return 2;
    }
    std::cout << g_Checks << " checks, " << g_Failures << " failed\n";
    return g_Failures == 0 ? 0 : 1;
}
