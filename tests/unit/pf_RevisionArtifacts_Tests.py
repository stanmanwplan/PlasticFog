#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_RevisionArtifacts_Tests.py -- a delayed updater that keeps the newer snapshot leaves the newer definition beside it: the definition follows
# its snapshot.
#   pf_RevisionArtifacts_Tests.py <source root> <c++>

import pathlib
import subprocess
import sys
import tempfile

pf_root = pathlib.Path(sys.argv[1]).resolve()
pf_runtime = (pf_root / 'pf_RuntimeTopology.cpp').read_text()
pf_submit = (pf_root / 'pf_Submit_Flow.cpp').read_text()

def pf_between(pf_text, pf_begin, pf_end):
    if pf_text.count(pf_begin) != 1:
        raise RuntimeError('ambiguous source anchor: ' + pf_begin)
    pf_start = pf_text.index(pf_begin)
    return pf_text[pf_start:pf_text.index(pf_end, pf_start)]

pf_methods = pf_between(pf_runtime,
    'pf_Status pf_RuntimeTopology::writeFile(\n',
    'pf_RuntimeTopologySummary pf_RuntimeTopology::fromDefinition(')
pf_guarded = 'pf_RevisionArtifactsResult pf_RuntimeTopology::writeRevisionFiles(' in pf_methods
pf_lock_status = ''
if pf_guarded:
    pf_lock_status = '#include "pf_RevisionArtifactLock.h"\n' + pf_between(
        pf_runtime, 'pf_Status revisionLockStatus(',
        'pf_Status statusFor(')

pf_definition = pf_between(pf_submit,
    '            const std::string definitionFile = outFile + ".problem.json";',
    '            if (!definitionWritten)')
if pf_guarded:
    pf_invocation = pf_between(pf_submit,
        '            const pf_RevisionArtifactsResult artifactWrite =',
        '            if (!artifactWrite.topologyStatus)')
else:
    pf_invocation = '''
    std::uint64_t pf_standingRevision = 0;
    pf_RuntimeTopology::writeFileUnlessNewer(
        topologyFileFor(outFile), pf_updateSnapshot, pf_standingRevision);
'''

pf_prelude = r'''
#include <cstdint>
#include <fstream>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>
#include <utility>
#include <unistd.h>
#include <sys/stat.h>
#include <cstdio>
enum class pf_ErrorCategory { State };
enum class pf_ErrorSeverity { Error };
namespace pf_ErrorCodes { const char* GeneralFailure = "general.failure"; }
struct pf_Error {
    pf_ErrorSeverity severity{};
    pf_ErrorCategory category{};
    std::string code;
    std::string message;
    struct { std::map<std::string, std::string> details; } context;
};
struct pf_Status {
    bool pf_ok = true;
    explicit operator bool() const { return pf_ok; }
    static pf_Status success() { return {}; }
    static pf_Status failure(pf_Error) { return {false}; }
};
struct pf_ProblemInput_Report {
    bool pf_ok = true;
    void clear() { pf_ok = true; }
    void error(const char*, const char*, const char*) { pf_ok = false; }
};
[[maybe_unused]] static pf_Status statusFor(const pf_ProblemInput_Report& pf_report) {
    return {pf_report.pf_ok};
}
struct pf_JsonValue {
    std::map<std::string, std::string> pf_fields;
    bool isObject() const { return true; }
    const auto& asObject() const { return pf_fields; }
};
struct pf_RuntimeTopologySummary {
    std::string problemId;
    std::string correlationId;
    std::uint64_t revision = 0;
    pf_JsonValue problem;
};
struct pf_RevisionArtifactsResult {
    pf_Status topologyStatus;
    pf_Status definitionStatus;
    std::uint64_t revisionWritten = 0;
    std::uint64_t standingRevision = 0;
};
namespace pf_Json {
    pf_Status writeFile(const std::string& pf_name, const pf_JsonValue& pf_value,
                        bool = true, bool = true, int = 2) {
        const std::string pf_tmp = pf_name + "." + std::to_string(::getpid()) + ".tmp";
        std::ofstream pf_out(pf_tmp);
        for (const auto& pf_entry : pf_value.pf_fields) {
            pf_out << pf_entry.first << '=' << pf_entry.second << '\n';
        }
        pf_out.close();
        if (!pf_out || std::rename(pf_tmp.c_str(), pf_name.c_str()) != 0) return {false};
        return {};
    }
}
class pf_RuntimeTopology {
public:
    static pf_Status writeFile(const std::string&, const pf_RuntimeTopologySummary&,
                               bool = true, bool = true, int = 2);
    static bool standsAgainst(const pf_RuntimeTopologySummary&, const pf_RuntimeTopologySummary&);
    static pf_Status writeFileUnlessNewer(const std::string&, const pf_RuntimeTopologySummary&,
                                          std::uint64_t&);
    static pf_RevisionArtifactsResult writeRevisionFiles(
        const std::string&, const std::string&, const pf_RuntimeTopologySummary&);
    static pf_JsonValue toJson(const pf_RuntimeTopologySummary& pf_summary) {
        return {{{"problemId", pf_summary.problemId}, {"correlationId", pf_summary.correlationId},
                 {"revision", std::to_string(pf_summary.revision)},
                 {"definition", pf_summary.problem.pf_fields.at("revision")}}};
    }
    static pf_Status readFile(const std::string& pf_name, pf_RuntimeTopologySummary& pf_summary,
                              pf_ProblemInput_Report&) {
        std::ifstream pf_in(pf_name);
        if (!pf_in) return {false};
        std::map<std::string, std::string> pf_values;
        std::string pf_line;
        while (std::getline(pf_in, pf_line)) {
            const auto pf_split = pf_line.find('=');
            pf_values[pf_line.substr(0, pf_split)] = pf_line.substr(pf_split + 1);
        }
        pf_summary.problemId = pf_values.at("problemId");
        pf_summary.correlationId = pf_values.at("correlationId");
        pf_summary.revision = std::stoull(pf_values.at("revision"));
        pf_summary.problem.pf_fields["revision"] = pf_values.at("definition");
        return {};
    }
};
static std::string topologyFileFor(const std::string& pf_name) {
    return pf_name + ".topology.json";
}
'''
pf_caller = '''
static void pf_writeUpdate(const std::string& outFile,
                           const pf_RuntimeTopologySummary& pf_updateSnapshot) {
    struct { pf_JsonValue canonicalDocument; } updated{pf_updateSnapshot.problem};
    [[maybe_unused]] const pf_RuntimeTopologySummary& updateSnapshot = pf_updateSnapshot;   // the flow's own name
''' + pf_invocation + pf_definition + '''
    if (!definitionWritten) throw std::runtime_error("definition write failed");
}
'''
pf_main = r'''
int main(int pf_argc, char** pf_argv) {
    if (pf_argc != 2) return 2;
    const std::string pf_base = pf_argv[1];
    pf_RuntimeTopologySummary pf_c;
    pf_c.problemId = "revision_pair";
    pf_c.correlationId = "campaign_A";
    pf_c.revision = 3;
    pf_c.problem.pf_fields["revision"] = "3";
    pf_writeUpdate(pf_base, pf_c);
    pf_RuntimeTopologySummary pf_b = pf_c;
    pf_b.revision = 2;
    pf_b.problem.pf_fields["revision"] = "2";
    pf_writeUpdate(pf_base, pf_b);
    pf_RuntimeTopologySummary pf_actual;
    pf_ProblemInput_Report pf_report;
    if (!pf_RuntimeTopology::readFile(topologyFileFor(pf_base), pf_actual, pf_report)) return 2;
    std::ifstream pf_in(pf_base + ".problem.json");
    std::string pf_value;
    std::getline(pf_in, pf_value);
    std::cout << "snapshot=" << pf_actual.revision << " definition=" << pf_value.substr(9) << '\n';
    if (pf_actual.revision != 3 || pf_value != "revision=3") return 1;
    pf_b.correlationId = "campaign_B";
    pf_writeUpdate(pf_base, pf_b);
    if (!pf_RuntimeTopology::readFile(topologyFileFor(pf_base), pf_actual, pf_report)) return 2;
    std::ifstream pf_neighbor(pf_base + ".problem.json");
    std::getline(pf_neighbor, pf_value);
    std::cout << "neighbor_snapshot=" << pf_actual.revision << " neighbor_definition="
              << pf_value.substr(9) << '\n';
    return pf_actual.revision == 2 && pf_value == "revision=2" ? 0 : 1;
}
'''
with tempfile.TemporaryDirectory(prefix='pf_revision_artifacts_') as pf_work:
    pf_dir = pathlib.Path(pf_work)
    pf_source = pf_dir / 'pf_revision_artifacts.cpp'
    pf_source.write_text(pf_prelude + pf_lock_status + pf_methods + pf_caller + pf_main)
    pf_binary = pf_dir / 'pf_revision_artifacts'
    subprocess.run([sys.argv[2] if len(sys.argv) > 2 else 'c++', '-std=c++17', '-Wall', '-Wextra', '-Werror', '-I', str(pf_root),
                    str(pf_source), '-o', str(pf_binary)], check=True)
    pf_run = subprocess.run([str(pf_binary), str(pf_dir / 'results')])
    sys.exit(pf_run.returncode)
