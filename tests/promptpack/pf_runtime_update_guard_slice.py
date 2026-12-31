#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_runtime_update_guard_slice.py -- the runtime update validator (pf_ProblemInput_Manager::validateUpdateAgainstRuntime), compiled from its source
# with an explicit evaluator seam, over its cases: a change to a running service's engine, kind or solver object is
# refused as a running solver change, a change of its limits alone is not; placements, paradigms, removals and
# stale summaries keep their own refusals.
#   pf_runtime_update_guard_slice.py <pf_ProblemInput_Manager.cpp>   (run by run_conformance.sh)

"""Run the shipped runtime-update validator with an explicit evaluator seam."""
import os as pf_os
import pathlib as pf_pathlib
import shlex as pf_shlex
import subprocess as pf_subprocess
import sys as pf_sys
import tempfile as pf_tempfile

pf_source = pf_pathlib.Path(pf_sys.argv[1]).read_text(encoding="utf-8")
def pf_slice(pf_begin, pf_end):
    if pf_source.count(pf_begin) != 1 or pf_source.count(pf_end) != 1:
        raise RuntimeError("source method anchors are not unique")
    pf_first = pf_source.index(pf_begin)
    pf_last = pf_source.index(pf_end, pf_first)
    return pf_source[pf_first:pf_last]

pf_error_helpers = pf_slice("pf_Error makeManagerError(", "\nstd::string pointerJoin(")
pf_topology_helpers = pf_slice("bool subtreeHasRunning(", "\nbool getProblemIdentity(")
pf_validator = pf_slice(
    "pf_Status pf_ProblemInput_Manager::validateUpdateAgainstRuntime(",
    "\nstd::shared_ptr<const pf_ProblemDefinition> pf_ProblemInput_Manager::snapshot() const")
pf_prefix = r'''
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

enum class pf_ErrorCategory { State };
enum class pf_ErrorSeverity { Error };
namespace pf_ErrorCodes {
const char* GeneralFailure = "general.failure";
const char* CommandRejected = "command.rejected";
}
struct pf_Error {
    pf_ErrorSeverity severity{};
    pf_ErrorCategory category{};
    std::string code, message;
    struct { std::map<std::string, std::string> details; } context;
};
struct pf_Status {
    bool pf_ok = true;
    explicit operator bool() const { return pf_ok; }
    static pf_Status success() { return {true}; }
    static pf_Status failure(const pf_Error&) { return {false}; }
};
struct pf_ProblemInput_Report {
    std::vector<std::string> pf_errors, pf_warnings;
    void error(const std::string&, const std::string& pf_code, const std::string&)
    { pf_errors.push_back(pf_code); }
    void warning(const std::string&, const std::string& pf_code, const std::string&)
    { pf_warnings.push_back(pf_code); }
    bool ok() const { return pf_errors.empty(); }
};
enum class pf_InterruptDirective { Auto, Never, Always };
struct pf_ProblemUpdate { pf_InterruptDirective interrupt = pf_InterruptDirective::Auto; };
struct pf_ProblemInput_Options {};
struct pf_ProblemInput_ChangeSet { std::vector<std::string> changedPointers; };
struct pf_ProblemBoundarySpec { std::string boundaryId, parentNodeId, childNodeId; };
struct pf_ProblemDefinition {
    std::string problemId = "p";
    std::uint64_t revision = 7;
    std::set<std::string> pf_nodes{"root", "leaf"};
    std::map<std::string, pf_ProblemBoundarySpec> pf_boundaries{
        {"edge", {"edge", "root", "leaf"}}};
    const std::string* findNode(const std::string& pf_id) const {
        const auto pf_it = pf_nodes.find(pf_id);
        return pf_it == pf_nodes.end() ? nullptr : &*pf_it;
    }
    const pf_ProblemBoundarySpec* findBoundary(const std::string& pf_id) const {
        const auto pf_it = pf_boundaries.find(pf_id);
        return pf_it == pf_boundaries.end() ? nullptr : &pf_it->second;
    }
    std::vector<const pf_ProblemBoundarySpec*> childBoundaries(const std::string& pf_id) const {
        std::vector<const pf_ProblemBoundarySpec*> pf_result;
        for (const auto& pf_entry : pf_boundaries)
            if (pf_entry.second.parentNodeId == pf_id) pf_result.push_back(&pf_entry.second);
        return pf_result;
    }
};
enum class pf_RuntimeState { Idle, Solving, Paused };
struct pf_RuntimeTopologySummary {
    std::string problemId = "p";
    std::uint64_t revision = 7;
    std::map<std::string, pf_RuntimeState> pf_states{{"leaf", pf_RuntimeState::Solving}};
    bool isRunning(const std::string& pf_id) const {
        const auto pf_it = pf_states.find(pf_id);
        return pf_it != pf_states.end() &&
            (pf_it->second == pf_RuntimeState::Solving || pf_it->second == pf_RuntimeState::Paused);
    }
};
namespace pf_Json {
bool decodePointer(std::string_view pf_pointer, std::vector<std::string>& pf_tokens) {
    pf_tokens.clear();
    if (pf_pointer.empty()) return true;
    if (pf_pointer.front() != '/') return false;
    std::string pf_token;
    for (std::size_t pf_index = 1; pf_index <= pf_pointer.size(); ++pf_index) {
        if (pf_index == pf_pointer.size() || pf_pointer[pf_index] == '/') {
            pf_tokens.push_back(pf_token);
            pf_token.clear();
        } else if (pf_pointer[pf_index] == '~') {
            if (++pf_index == pf_pointer.size()) return false;
            if (pf_pointer[pf_index] == '0') pf_token += '~';
            else if (pf_pointer[pf_index] == '1') pf_token += '/';
            else return false;
        } else pf_token += pf_pointer[pf_index];
    }
    return true;
}
std::string escapePointerToken(std::string_view pf_value) {
    std::string pf_result;
    for (char pf_char : pf_value) {
        if (pf_char == '~') pf_result += "~0";
        else if (pf_char == '/') pf_result += "~1";
        else pf_result += pf_char;
    }
    return pf_result;
}
}
class pf_ProblemInput_Manager {
public:
    pf_ProblemDefinition pf_base, pf_candidate;
    pf_ProblemInput_ChangeSet pf_changes;
    bool pf_evaluate_ok = true;
    mutable unsigned pf_evaluate_calls = 0;
    pf_Status validateUpdateAgainstRuntime(
        const pf_ProblemUpdate&, const pf_RuntimeTopologySummary&,
        pf_ProblemInput_Report&, const pf_ProblemInput_Options&) const;
    pf_Status evaluateUpdate(
        const pf_ProblemUpdate& pf_supplied, pf_ProblemInput_Report& pf_report,
        const pf_ProblemInput_Options&, std::shared_ptr<const pf_ProblemDefinition>& pf_base_out,
        pf_ProblemUpdate& pf_update_out, pf_ProblemDefinition& pf_candidate_out,
        pf_ProblemInput_ChangeSet& pf_changes_out) const {
        ++pf_evaluate_calls;
        if (!pf_evaluate_ok) {
            pf_report.error("/update/baseRevision", "manager.revision_conflict", "injected evaluator refusal");
            return pf_Status::failure(pf_Error{});
        }
        pf_base_out = std::make_shared<const pf_ProblemDefinition>(pf_base);
        pf_update_out = pf_supplied;
        pf_candidate_out = pf_candidate;
        pf_changes_out = pf_changes;
        return pf_Status::success();
    }
};
'''
pf_main = r'''
int main() {
    unsigned pf_count = 0, pf_failed = 0;
    const std::string pf_service = "/topology/nodes/leaf/services/priceSubproblem/";
    const auto pf_case = [&](const std::string& pf_name, std::vector<std::string> pf_pointers,
                            pf_InterruptDirective pf_directive, const std::string& pf_expected,
                            unsigned pf_warning_count = 0, std::uint64_t pf_revision = 7,
                            const std::string& pf_problem = "p", bool pf_running = true,
                            bool pf_remove = false, bool pf_evaluate = true) {
        pf_ProblemInput_Manager pf_manager;
        pf_manager.pf_changes.changedPointers = std::move(pf_pointers);
        pf_manager.pf_candidate = pf_manager.pf_base;
        if (pf_remove) pf_manager.pf_candidate.pf_nodes.erase("leaf");
        pf_manager.pf_evaluate_ok = pf_evaluate;
        pf_RuntimeTopologySummary pf_summary;
        pf_summary.revision = pf_revision;
        pf_summary.problemId = pf_problem;
        if (!pf_running) pf_summary.pf_states.clear();
        pf_ProblemUpdate pf_update;
        pf_update.interrupt = pf_directive;
        pf_ProblemInput_Report pf_report;
        const pf_Status pf_result = pf_manager.validateUpdateAgainstRuntime(
            pf_update, pf_summary, pf_report, pf_ProblemInput_Options{});
        const std::string pf_code = pf_report.pf_errors.empty() ? "ok" : pf_report.pf_errors.front();
        const bool pf_expected_ok = pf_expected == "ok";
        const bool pf_match = bool(pf_result) == pf_expected_ok && pf_code == pf_expected &&
            pf_report.pf_errors.size() == (pf_expected_ok ? 0U : 1U) &&
            pf_report.pf_warnings.size() == pf_warning_count && pf_manager.pf_evaluate_calls == 1;
        ++pf_count;
        if (!pf_match) ++pf_failed;
        std::cout << pf_name << " code=" << pf_code << " warnings=" << pf_report.pf_warnings.size()
                  << " expected=" << pf_expected << " match=" << pf_match << '\n';
    };
    const auto pf_auto = pf_InterruptDirective::Auto;
    const auto pf_always = pf_InterruptDirective::Always;
    pf_case("limit_scalar", {pf_service + "solver/limits/replyTimeoutSeconds"}, pf_auto, "ok");
    pf_case("limit_object", {pf_service + "solver/limits"}, pf_auto, "ok");
    pf_case("limit_per_service", {pf_service + "solver/limits/perServiceId/10058/engineTimeLimitSeconds"}, pf_auto, "ok");
    pf_case("limit_never", {pf_service + "solver/limits/replyTimeoutSeconds"}, pf_InterruptDirective::Never, "ok");
    pf_case("limit_always", {pf_service + "solver/limits/replyTimeoutSeconds"}, pf_always, "ok");
    pf_case("engine_running", {pf_service + "solver/engine"}, pf_auto, "update.running_solver_change");
    pf_case("kind_running", {pf_service + "solver/kind"}, pf_auto, "update.running_solver_change");
    pf_case("solver_object", {pf_service + "solver"}, pf_auto, "update.running_solver_change");
    pf_case("limit_and_engine", {pf_service + "solver/limits", pf_service + "solver/engine"},
            pf_auto, "update.running_solver_change");
    pf_case("engine_always", {pf_service + "solver/engine"}, pf_always, "ok", 1);
    pf_case("engine_idle", {pf_service + "solver/engine"}, pf_auto, "ok", 0, 7, "p", false);
    pf_case("metadata_solver", {pf_service + "metadata/solver/limits"}, pf_auto, "ok");
    pf_case("placement_running", {pf_service + "placement/explicit/0/serviceId"},
            pf_auto, "update.running_placement_change");
    pf_case("paradigm_running", {"/topology/boundaries/edge/paradigm"},
            pf_auto, "update.running_paradigm_change");
    pf_case("ancestor_engine", {"/topology/nodes/root/services/priceMaster/solver/engine"},
            pf_auto, "update.running_solver_change");
    pf_case("removal_always", {"/topology/nodes/leaf"}, pf_always,
            "update.running_node_removal", 0, 7, "p", true, true);
    pf_case("stale_summary", {pf_service + "solver/engine"}, pf_auto,
            "update.stale_runtime_summary", 0, 6);
    pf_case("wrong_problem", {pf_service + "solver/engine"}, pf_auto,
            "update.runtime_summary_mismatch", 0, 7, "other");
    pf_case("evaluator_refusal_first", {pf_service + "solver/engine"}, pf_auto,
            "manager.revision_conflict", 0, 6, "other", true, false, false);
    std::cout << "slice_cases=" << pf_count << " failed=" << pf_failed << '\n';
    return pf_failed ? 1 : 0;
}
'''
with pf_tempfile.TemporaryDirectory(prefix="pf_update_slice_") as pf_directory:
    pf_cpp = pf_pathlib.Path(pf_directory) / "pf_update_guard.cpp"
    pf_exe = pf_pathlib.Path(pf_directory) / "pf_update_guard"
    pf_cpp.write_text(pf_prefix + pf_error_helpers + pf_topology_helpers + pf_validator + pf_main,
                      encoding="utf-8")
    pf_compiler = pf_shlex.split(pf_os.environ.get("CXX", "c++"))
    pf_subprocess.run(pf_compiler + ["-std=c++17", "-Wall", "-Wextra", str(pf_cpp), "-o", str(pf_exe)],
                      check=True)
    pf_result = pf_subprocess.run([str(pf_exe)])
    raise SystemExit(pf_result.returncode)
