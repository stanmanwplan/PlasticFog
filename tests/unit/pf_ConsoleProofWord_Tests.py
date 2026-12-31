#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_ConsoleProofWord_Tests.py -- the application's console shows the answer's proof word as the results document
# computes it, and the contract a proof is given under where the envelope carries one: a conditional optimum reads
# proven_under_contract with its contract, a strict one proven with no contract line, a limit with an incumbent
# unproven, an error or unknown answer none. The console block is compiled from pf_Submit_Flow.cpp with stand-ins.
#   pf_ConsoleProofWord_Tests.py <source root> [<compiler>]
import pathlib
import re
import subprocess
import sys
import tempfile


def pf_block(pf_text, pf_start):
    pf_brace = pf_text.index('{', pf_start)
    pf_depth = 0
    pf_at = pf_brace
    pf_token = re.compile(r'//[^\n]*|/\*[\s\S]*?\*/|"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'')
    while pf_at < len(pf_text):
        pf_skip = pf_token.match(pf_text, pf_at)
        if pf_skip:
            pf_at = pf_skip.end()
            continue
        if pf_text[pf_at] == '{':
            pf_depth += 1
        elif pf_text[pf_at] == '}':
            pf_depth -= 1
            if pf_depth == 0:
                return pf_text[pf_start:pf_at + 1]
        pf_at += 1
    raise RuntimeError('unclosed source block')


pf_headers = r'''
#include <cmath>
#include <iomanip>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <vector>
'''

pf_types_before_absence = r'''
struct pf_JsonValue {
    bool pf_null = true;
    double pf_number = 0;
    std::map<std::string, pf_JsonValue> pf_fields;
    pf_JsonValue() = default;
    pf_JsonValue(double pf_value) : pf_null(false), pf_number(pf_value) {}
    pf_JsonValue& operator[](const std::string& pf_key) { return pf_fields[pf_key]; }
};
struct pf_ResultsEnvelope {
    pf_SolveStatus status = pf_SolveStatus::Optimal;
    double objectiveValue = 0;
    double bestBound = 0;
    double gap = 0;
    double wallSeconds = 1;
    std::string correlationId = "pf_case";
    std::string contract;
    std::vector<std::string> diagnostics;
    bool pf_unproven = false;
    bool anyNodeUnproven() const { return pf_unproven; }
    pf_JsonValue toJson() const {
        pf_JsonValue pf_json;
        pf_json["objectiveValue"] = objectiveValue;
        pf_json["bestBound"] = bestBound;
        pf_json["gap"] = gap;
        return pf_json;
    }
'''

pf_types_after_absence = r'''
};
struct pf_CampaignResults {
    pf_ResultsEnvelope overall;
    bool nacked = false;
};
std::string pf_ConsoleNumber(const pf_ResultsEnvelope& pf_envelope, const std::string& pf_field, double pf_value) {
    if (pf_envelope.marksAbsent(pf_field)) return "none";
    std::ostringstream pf_stream;
    pf_stream << std::setprecision(17) << pf_value;
    return pf_stream.str();
}
'''

pf_cases = r'''
int pf_failures = 0;
void pf_check(bool pf_ok, const char* pf_name) {
    std::cerr << (pf_ok ? "GREEN " : "RED ") << pf_name << "\n";
    if (!pf_ok) ++pf_failures;
}
int main() {
    pf_CampaignResults pf_results;
    pf_results.overall.contract = "shipped_models";
    std::string pf_text = pf_render(pf_results);
    pf_check(pf_text.find("  proofStatus   = proven_under_contract\n") != std::string::npos,
             "console_discloses_conditional_proof_without_diagnostic");
    pf_check(pf_text.find("  contract      = shipped_models\n") != std::string::npos,
             "console_discloses_surviving_contract");
    pf_check(pf_text.find("  objective     = 0\n") != std::string::npos,
             "zero_objective_is_zero");
    pf_check(pf_text.find("  bestBound     = 0\n") != std::string::npos,
             "zero_bound_is_zero");
    pf_JsonValue pf_document = envelopeDocument(pf_results.overall);
    pf_check(!pf_document["objectiveValue"].pf_null && pf_document["objectiveValue"].pf_number == 0,
             "document_zero_is_number");
    pf_check(exitCodeForStatus(pf_results.overall.status) == 0, "conditional_optimum_exit_0");
    pf_results.overall.objectiveValue = -2;
    pf_results.overall.bestBound = -2;
    pf_results.overall.contract = "app1e-6;shipped_models";
    pf_text = pf_render(pf_results);
    pf_check(pf_text.find("  objective     = -2\n") != std::string::npos,
             "negative_objective_preserved");
    pf_check(pf_text.find("  contract      = app1e-6;shipped_models\n") != std::string::npos,
             "console_discloses_both_assumptions");
    pf_results.overall.status = pf_SolveStatus::Feasible;
    pf_results.overall.bestBound = 0;
    pf_results.overall.contract.clear();
    pf_results.overall.diagnostics = {"absent=bestBound,gap"};
    pf_text = pf_render(pf_results);
    pf_check(pf_text.find("  bestBound     = none\n") != std::string::npos &&
             pf_text.find("  gap           = none\n") != std::string::npos,
             "point_only_console_absence");
    pf_check(pf_text.find("  proofStatus   = unproven\n") != std::string::npos,
             "point_only_proof_unproven");
    pf_document = envelopeDocument(pf_results.overall);
    pf_check(!pf_document["objectiveValue"].pf_null && pf_document["objectiveValue"].pf_number == -2 &&
             pf_document["bestBound"].pf_null && pf_document["gap"].pf_null,
             "point_only_document_nulls");
    pf_check(exitCodeForStatus(pf_results.overall.status) == 10, "point_only_exit_10");
    pf_results.overall.status = pf_SolveStatus::TimeLimit;
    pf_results.overall.objectiveValue = 0;
    pf_results.overall.bestBound = -5;
    pf_results.overall.diagnostics = {"absent=objectiveValue,gap"};
    pf_text = pf_render(pf_results);
    pf_check(pf_text.find("  objective     = none\n") != std::string::npos &&
             pf_text.find("  bestBound     = -5\n") != std::string::npos,
             "bound_only_console_keeps_minus_5");
    pf_document = envelopeDocument(pf_results.overall);
    pf_check(pf_document["objectiveValue"].pf_null && !pf_document["bestBound"].pf_null &&
             pf_document["bestBound"].pf_number == -5 && pf_document["gap"].pf_null,
             "bound_only_document_keeps_minus_5");
    pf_check(exitCodeForStatus(pf_results.overall.status) == 10, "bound_only_limit_exit_10");
    pf_results.overall = pf_ResultsEnvelope();
    pf_text = pf_render(pf_results);
    pf_check(pf_text.find("  proofStatus   = proven\n") != std::string::npos &&
             pf_text.find("  contract      = ") == std::string::npos,
             "strict_optimum_has_no_contract_line");
    pf_results.overall.pf_unproven = true;
    pf_text = pf_render(pf_results);
    pf_check(pf_text.find("  proofStatus   = unproven\n") != std::string::npos,
             "observed_unproven_node_withdraws_proof");
    pf_results.overall.pf_unproven = false;
    for (pf_SolveStatus pf_status : {pf_SolveStatus::Infeasible, pf_SolveStatus::Unbounded,
                                    pf_SolveStatus::Error, pf_SolveStatus::Halted, pf_SolveStatus::Unknown}) {
        pf_results.overall.status = pf_status;
        pf_text = pf_render(pf_results);
        pf_check(pf_text.find("  proofStatus   = none\n") != std::string::npos,
                 "nonanswer_console_proof_none");
    }
    pf_check(exitCodeForStatus(pf_SolveStatus::Infeasible) == 2 &&
             exitCodeForStatus(pf_SolveStatus::Unbounded) == 2 &&
             exitCodeForStatus(pf_SolveStatus::Error) == 7 &&
             exitCodeForStatus(pf_SolveStatus::Unknown) == 7 &&
             exitCodeForStatus(pf_SolveStatus::Halted) == 12,
             "nonanswer_exit_words_2_7_12");
    pf_results.overall = pf_ResultsEnvelope();
    pf_results.nacked = true;
    pf_check(std::string(documentProofStatus(pf_results, true)) == "none" &&
             std::string(documentProofStatus(pf_results, false)) == "none",
             "nack_and_no_final_withhold_proof");
    return pf_failures == 0 ? 0 : 1;
}
'''


def pf_main():
    pf_root = pathlib.Path(sys.argv[1]).resolve()
    pf_cxx = sys.argv[2] if len(sys.argv) > 2 else 'c++'
    pf_flow = (pf_root / 'pf_Submit_Flow.cpp').read_text()
    pf_vocabulary = (pf_root / 'pf_Vocabulary.h').read_text()
    pf_results = (pf_root / 'pf_Results_Types.cpp').read_text()
    pf_results_header = (pf_root / 'pf_Results_Types.h').read_text()
    pf_enum = pf_block(pf_results_header, pf_results_header.index('enum class pf_SolveStatus')) + ';\n'
    pf_macros = '\n'.join(pf_line for pf_line in pf_vocabulary.splitlines() if pf_line.startswith('#define PF_WORD_'))
    pf_status = pf_block(pf_results, pf_results.index('const char* pf_SolveStatusToString('))
    pf_absence = pf_block(pf_results_header, pf_results_header.index('    bool marksAbsent('))
    pf_proof = pf_block(pf_vocabulary, pf_vocabulary.index('inline const char* pf_DocumentProofStatusWord('))
    pf_document_proof = pf_block(pf_flow, pf_flow.index('const char* documentProofStatus('))
    pf_document = pf_block(pf_flow, pf_flow.index('pf_JsonValue envelopeDocument('))
    pf_exit_header = (pf_root / 'pf_SubmissionExit.h').read_text()
    pf_exit_namespace = pf_block(pf_exit_header, pf_exit_header.index('namespace pf_Submit_Flow'))
    pf_exit = pf_block(pf_flow, pf_flow.index('int exitCodeForStatus('))
    # the results lines are formed whole in one block and written with one insertion: the console starts where it opens
    pf_first = pf_flow.rindex('            {\n                std::ostringstream pf_record;', 0,
                              pf_flow.index('pf_record << "\\n-- results --\\n"'))
    pf_last = pf_flow.index('            // Advisory only, and only when the producer reported it', pf_first)
    pf_console = pf_flow[pf_first:pf_last]
    pf_render = '\nstd::string pf_render(const pf_CampaignResults& results) {\n'
    pf_render += 'const bool gotFinal = true; const pf_ResultsEnvelope& overall = results.overall;\n'
    pf_render += 'std::ostringstream pf_capture; std::streambuf* const pf_old = std::cout.rdbuf(pf_capture.rdbuf());\n'
    pf_render += pf_console
    pf_render += '\nstd::cout.rdbuf(pf_old); return pf_capture.str();\n}\n'
    pf_source = (pf_headers + pf_enum + pf_macros + '\n' + pf_status + '\n' + pf_types_before_absence +
                 pf_absence + pf_types_after_absence + pf_proof + '\n' + pf_document_proof + '\n' +
                 pf_document + '\n' + pf_exit_namespace + '\n' +
                 pf_exit + '\n' + pf_render + pf_cases)
    with tempfile.TemporaryDirectory(prefix='pf_console_') as pf_temp:
        pf_dir = pathlib.Path(pf_temp)
        pf_cpp = pf_dir / 'pf_console.cpp'
        pf_exe = pf_dir / 'pf_console'
        pf_cpp.write_text(pf_source)
        subprocess.run([pf_cxx, '-std=c++17', '-O0', str(pf_cpp), '-o', str(pf_exe)], check=True)
        return subprocess.run([str(pf_exe)]).returncode


if __name__ == '__main__':
    raise SystemExit(pf_main())
