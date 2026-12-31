//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_PromptPackPatchRevision.cpp -- the patch examples and their evaluation keys name the committed base revision 1, never an unsubmitted 0: the
// update applies against the definition the manager committed.
//   pf_PromptPackPatchRevision <source root>


//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_ProblemInput_Manager.h"

#include <cstddef>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>

namespace
{
void pf_Require(bool pf_condition, const std::string& pf_message)
{
    if (!pf_condition) throw std::runtime_error(pf_message);
}

std::string pf_Diagnostics(const pf_ProblemInput_Report& pf_report)
{
    std::string pf_result;
    for (const auto& pf_item : pf_report.diagnostics())
        pf_result += pf_item.code + " " + pf_item.pointer + "\n";
    return pf_result;
}

bool pf_HasCode(const pf_ProblemInput_Report& pf_report, const std::string& pf_code)
{
    for (const auto& pf_item : pf_report.diagnostics())
        if (pf_item.code == pf_code) return true;
    return false;
}

pf_JsonValue pf_ReadJson(const std::string& pf_path)
{
    std::ifstream pf_input(pf_path, std::ios::binary);
    pf_Require(static_cast<bool>(pf_input), "read_failed " + pf_path);
    const std::string pf_bytes((std::istreambuf_iterator<char>(pf_input)),
                               std::istreambuf_iterator<char>());
    pf_Require(!pf_input.bad(), "read_failed " + pf_path);
    pf_JsonValue pf_value;
    const pf_Status pf_status = pf_Json::parse(pf_bytes, pf_value);
    pf_Require(static_cast<bool>(pf_status), "json.parse_failed " + pf_path);
    return pf_value;
}
}

int main(int pf_argc, char** pf_argv)
{
    try
    {
        pf_Require(pf_argc == 2, "usage: pf_PromptPackPatchRevision <source-root>");
        const std::string pf_root = pf_argv[1];
        const std::string pf_basePath = pf_root +
            "/promptpack/examples/natural_language/flat_dw/document.json";
        const std::string pf_patchRoot = pf_root +
            "/promptpack/examples/patch/flat_dw_update/";
        pf_ProblemInput_Report pf_report;
        pf_ProblemInput_Commit pf_commit;
        pf_ProblemInput_Manager pf_manager;
        std::size_t pf_observers = 0U;
        pf_manager.setObserver([&](const pf_ProblemInput_Commit&) { ++pf_observers; });
        pf_Status pf_status = pf_manager.submitFile(pf_basePath, pf_commit, pf_report);
        pf_Require(static_cast<bool>(pf_status), "base_refused " + pf_Diagnostics(pf_report));
        pf_Require(pf_manager.revision() == 1U, "initial_revision_expected_1");
        pf_Require(pf_observers == 1U, "initial_observer_count_expected_1");

        pf_ProblemUpdate pf_update;
        pf_status = pf_ProblemInput::readUpdateFile(pf_patchRoot + "update.json", pf_update, pf_report);
        pf_Require(static_cast<bool>(pf_status), "update_parse_refused " + pf_Diagnostics(pf_report));
        const pf_JsonValue pf_envelope = pf_ReadJson(pf_patchRoot + "envelope.json");
        const pf_JsonValue* pf_payload = pf_envelope.find("payload");
        pf_Require(pf_payload != nullptr, "envelope_payload_missing");
        const pf_JsonValue* pf_document = pf_payload->find("document");
        pf_Require(pf_document != nullptr, "envelope_document_missing");
        pf_ProblemUpdate pf_embedded;
        pf_status = pf_ProblemInput::parseUpdateValue(*pf_document, pf_embedded, pf_report);
        pf_Require(static_cast<bool>(pf_status), "envelope_update_refused " + pf_Diagnostics(pf_report));
        pf_Require(pf_ProblemInput::toJson(pf_embedded) == pf_ProblemInput::toJson(pf_update),
                   "envelope_update_differs");

        pf_status = pf_manager.applyUpdate(pf_update, pf_commit, pf_report);
        pf_Require(static_cast<bool>(pf_status), "update_refused " + pf_Diagnostics(pf_report));
        pf_Require(pf_commit.previousRevision == 1U && pf_commit.newRevision == 2U,
                   "commit_revisions_expected_1_2");
        pf_Require(pf_manager.revision() == 2U && pf_observers == 2U,
                   "updated_revision_and_observers_expected_2");
        pf_Require(pf_commit.changes.dataChanged && pf_commit.requiresSolveInterrupt,
                   "data_change_expected_interrupt_auto");

        pf_ProblemDefinition pf_expected;
        pf_status = pf_ProblemInput::readProblemFile(
            pf_patchRoot + "applied.document.json", pf_expected, pf_report);
        pf_Require(static_cast<bool>(pf_status), "applied_fixture_refused " + pf_Diagnostics(pf_report));
        pf_Require(pf_expected.revision == 2U, "applied_fixture_revision_expected_2");
        pf_Require(pf_ProblemInput::toJson(*pf_manager.snapshot()) == pf_ProblemInput::toJson(pf_expected),
                   "committed_document_differs_from_applied_fixture");

        const auto pf_before = pf_manager.snapshot();
        pf_ProblemUpdate pf_stale = pf_update;
        pf_stale.updateId += "_stale";
        pf_stale.baseRevision = 0U;
        pf_status = pf_manager.applyUpdate(pf_stale, pf_commit, pf_report);
        pf_Require(!pf_status && pf_HasCode(pf_report, "manager.revision_conflict"),
                   "stale_zero_expected_revision_conflict");
        pf_Require(pf_manager.snapshot() == pf_before && pf_observers == 2U,
                   "stale_update_changed_snapshot_or_observer_count");

        pf_ProblemDefinition pf_explicitBase;
        pf_status = pf_ProblemInput::readProblemFile(pf_basePath, pf_explicitBase, pf_report);
        pf_Require(static_cast<bool>(pf_status), "explicit_base_refused " + pf_Diagnostics(pf_report));
        pf_explicitBase.revision = 7U;
        pf_ProblemInput_Manager pf_explicitManager;
        pf_status = pf_explicitManager.submitProblem(pf_explicitBase, pf_commit, pf_report);
        pf_Require(static_cast<bool>(pf_status) && pf_explicitManager.revision() == 7U,
                   "explicit_initial_revision_expected_7");
        pf_ProblemUpdate pf_explicitUpdate = pf_update;
        pf_explicitUpdate.baseRevision = 7U;
        pf_status = pf_explicitManager.applyUpdate(pf_explicitUpdate, pf_commit, pf_report);
        pf_Require(static_cast<bool>(pf_status) && pf_explicitManager.revision() == 8U,
                   "explicit_updated_revision_expected_8");
        std::cout << "PASS initial=1 committed=2 stale=manager.revision_conflict "
                     "neighbor=7_to_8 observers=2\n";
        return 0;
    }
    catch (const std::exception& pf_error)
    {
        std::cerr << "FAIL " << pf_error.what() << '\n';
        return 1;
    }
}