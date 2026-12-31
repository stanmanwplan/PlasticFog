#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_MidEnvelopeHonesty_Tests.py -- every envelope a master publishes, a mid's requested scope included, carries the
# honest end's facts and every applicable contract term.
#
# The publisher's status and contract blocks (pf_RmpService_Solver_Manager.cpp) and the contract word
# (pf_Vocabulary.h) are compiled from the product's source with stand-ins, and each case prints GREEN or RED: a mid's
# absolute price gap withholds its optimum; a mid's certificate names its contract; a certificate whose complete
# trust-price round's live bound lies below it by more than the stop tolerance stands under shipped_models, and one the
# live bound closes keeps the strict contract; a descendant's contract keeps the application contract beside it; an explicit error or halt keeps its own status; a mid's custom budget marks it
# truncated; the exact and unchanged neighbors stay as they were.   pf_MidEnvelopeHonesty_Tests.py <source root> [c++]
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


def pf_source(pf_root):
    pf_vocabulary = (pf_root / 'pf_Vocabulary.h').read_text()
    pf_manager = (pf_root / 'pf_RmpService_Solver_Manager.cpp').read_text()
    pf_macros = '\n'.join(pf_line for pf_line in pf_vocabulary.splitlines() if pf_line.startswith('#define PF_WORD_'))
    pf_contract = pf_block(pf_vocabulary, pf_vocabulary.index('inline std::string pf_EnvelopeContractWord('))
    pf_contract_h = (pf_root / 'pf_Contract.h').read_text()
    pf_contract = (pf_block(pf_contract_h, pf_contract_h.index('inline bool pf_LiveBoundCloses(')) + '\n' + pf_contract)
    pf_first = pf_manager.index('\tstd::string pfUnknownWhy;')
    pf_last = pf_manager.index('\n\tif (decompApp_ptr)\n\t{\n\t\tstd::vector<pf_ResultsVariable> primalValues;', pf_first)
    pf_normalization = pf_manager[pf_first:pf_last]
    pf_contract_marker = pf_manager.index('// THE CONTRACT A CERTIFICATE STANDS UNDER')
    pf_contract_gate = pf_block(pf_manager, pf_manager.index('\tif (', pf_contract_marker))
    pf_truncated_first = pf_manager.index('\t\t\tm_InnerTruncated = innerApp_ptr != nullptr')
    pf_truncated_last = pf_manager.index('\n\t\t}', pf_truncated_first)
    pf_truncated = pf_manager[pf_truncated_first:pf_truncated_last]
    return pf_macros, pf_contract, pf_normalization, pf_contract_gate, pf_truncated


pf_prefix = r'''
#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#include <sstream>
#include <string>
#include <vector>
enum class pf_SolveStatus { Unknown, Optimal, Feasible, Infeasible, Unbounded, TimeLimit, IterationLimit, Halted, Error };
struct pf_HonestResult {
    bool valid = true;
    bool budgetHit = false;
    double trueLB = 10.0;
    double incumbent = 10.0;
    double hidden = 0.0;
    unsigned long unguarded = 0;
    unsigned long pointRefused = 0;
    bool standIn = false;
};
struct pf_TestGuard { std::string budgetKind; long budgetHitRound = 4; bool budgetHit = false; };
enum { AlpsExitStatusOptimal = 0, AlpsExitStatusTimeLimit = 1, AlpsExitStatusNodeLimit = 2 };
inline double pf_ContractStopTol() { return 1e-6; }   // pf.contract.stop_tol's default
inline bool pf_ContractValueInHand(double value) { return std::isfinite(value) && std::fabs(value) < 1.0e+30; }
struct pf_OracleIntegerStats {
    bool certified = false;
    bool lagrangianExact = true;
    double incumbentValue = std::numeric_limits<double>::quiet_NaN();
    double boundLagrangian = std::numeric_limits<double>::quiet_NaN();
    bool lagrangianAsked = true;
    bool lagrangianFormed = true;
    std::string lagrangianWhy = "lost_reply";
};
struct pf_TestOracle { pf_OracleIntegerStats integer; };
struct pf_TestApp {
    pf_HonestResult pf_honest;
    pf_TestGuard pf_guard;
    pf_TestOracle pf_oracle;
    bool pf_under = false;
    int pf_exit = AlpsExitStatusOptimal;
    bool getAlpsSolveStatus(int& pf_status) const { pf_status = pf_exit; return true; }
    unsigned long pf_inexact = 0;
    const pf_HonestResult& honestResult() const { return pf_honest; }
    const pf_TestGuard& guardState() const { return pf_guard; }
    const pf_TestOracle& oracleStats() const { return pf_oracle; }
    bool priceBelowUnderContract() const { return pf_under; }
    unsigned long inexactTerminalClaims() const { return pf_inexact; }
    std::string incumbentCheck() const { return {}; }
    bool refuteBound(double&, std::string&) const { return false; }
    bool refutes(double, double&, double&) const { return false; }
};
struct pf_TestEnvelope {
    pf_SolveStatus status = pf_SolveStatus::Optimal;
    double objectiveValue = 10;
    double bestBound = 10;
    std::string contract;
    std::vector<std::string> diagnostics;
};
inline bool pf_ContractStatusObeysGap() { return true; }
inline bool pf_ContractRefusedGapUnproven() { return true; }
inline bool pf_ContractBoundRefutes() { return true; }
inline bool pf_ContractUnknownCarriesBound() { return true; }
inline double pf_HonestTolerance() { return 1e-5; }
inline bool pf_ContractBudgetEndSaysNothing(const std::string&, bool pf_bound, bool pf_point) { return !pf_bound && !pf_point; }
inline std::string pfFull(double pf_value) { std::ostringstream pf_stream; pf_stream.precision(17); pf_stream << pf_value; return pf_stream.str(); }
'''

pf_suffix = r'''
int pf_failures = 0;
void pf_check(bool pf_ok, const char* pf_name) {
    std::cerr << (pf_ok ? "GREEN " : "RED ") << pf_name << "\n";
    if (!pf_ok) ++pf_failures;
}
int main() {
    pf_TestApp pf_app;
    pf_TestEnvelope pf_envelope;
    pf_app.pf_honest.budgetHit = true;
    pf_app.pf_guard.budgetKind = "window";
    pf_check(pf_publish(true, pf_app, pf_envelope, false).status == pf_SolveStatus::TimeLimit, "mid_window_is_time_limit");
    pf_app.pf_guard.budgetKind = "calls";
    pf_check(pf_publish(true, pf_app, pf_envelope, false).status == pf_SolveStatus::IterationLimit, "mid_calls_are_iteration_limit");
    pf_app.pf_honest.budgetHit = false;
    pf_app.pf_honest.unguarded = 1;
    pf_check(pf_publish(true, pf_app, pf_envelope, false).status == pf_SolveStatus::Feasible, "mid_unguarded_with_closed_numeric_gap_is_feasible");
    pf_app.pf_honest.unguarded = 0;
    pf_app.pf_honest.pointRefused = 1;
    pf_app.pf_honest.incumbent = std::numeric_limits<double>::infinity();
    pf_app.pf_honest.trueLB = -5;
    pf_envelope.status = pf_SolveStatus::Infeasible;
    pf_envelope.bestBound = -5;
    const pf_TestEnvelope pf_refused = pf_publish(true, pf_app, pf_envelope, false);
    pf_check(pf_refused.status == pf_SolveStatus::Unknown && pf_refused.bestBound == -5, "mid_refused_point_is_unknown_with_bound_minus_5");
    pf_app = pf_TestApp();
    pf_envelope = pf_TestEnvelope();
    pf_app.pf_honest.incumbent = 1000.0001;
    pf_app.pf_honest.trueLB = 1000;
    pf_app.pf_honest.hidden = 0.0001;
    pf_envelope.objectiveValue = 1000.0001;
    pf_envelope.bestBound = 1000;
    pf_check(pf_publish(true, pf_app, pf_envelope, false).status == pf_SolveStatus::Feasible, "mid_absolute_price_gap_withholds_optimal");
    pf_app = pf_TestApp();
    pf_envelope = pf_TestEnvelope();
    pf_app.pf_oracle.integer.certified = true;
    pf_app.pf_oracle.integer.lagrangianExact = false;
    pf_check(pf_publish(true, pf_app, pf_envelope, false).contract == "shipped_models", "mid_certificate_contract_is_published");
    pf_app = pf_TestApp();
    pf_envelope = pf_TestEnvelope();
    pf_app.pf_oracle.integer.certified = true;
    pf_app.pf_oracle.integer.incumbentValue = 10;
    pf_app.pf_oracle.integer.boundLagrangian = 0;
    pf_check(pf_publish(false, pf_app, pf_envelope, false).contract == "shipped_models", "complete_round_whose_live_bound_is_open_is_under_contract");
    pf_app.pf_oracle.integer.boundLagrangian = 10 - 5e-6;
    pf_check(pf_publish(false, pf_app, pf_envelope, false).contract.empty(), "complete_round_whose_live_bound_closes_is_strict");
    pf_check(pf_EnvelopeContractWord("app1e-6", true, false, false) == "app1e-6;shipped_models", "own_incomplete_trust_preserves_both_contracts");
    pf_check(pf_EnvelopeContractWord("app1e-6", false, true, true) == "app1e-6;shipped_models", "descendant_contract_preserves_application_contract");
    pf_check(pf_EnvelopeContractWord("app1e-6;shipped_models", true, false, true) == "app1e-6;shipped_models", "contracts_are_idempotent");
    pf_check(pf_EnvelopeContractWord("", true, true, false).empty(), "exact_certificate_keeps_strict_contract");
    pf_check(pf_EnvelopeContractWord("app1e-6", true, true, false) == "app1e-6", "application_contract_without_model_assumption_is_unchanged");
    pf_check(pf_EnvelopeContractWord("", true, false, false) == "shipped_models", "shipped_models_without_application_contract_is_unchanged");
    pf_app = pf_TestApp();
    pf_envelope = pf_TestEnvelope();
    pf_check(pf_publish(true, pf_app, pf_envelope, false).status == pf_SolveStatus::Optimal, "exact_mid_remains_optimal");
    pf_app.pf_honest.budgetHit = true;
    pf_app.pf_guard.budgetKind = "window";
    pf_check(pf_publish(false, pf_app, pf_envelope, false).status == pf_SolveStatus::TimeLimit, "root_window_remains_time_limit");
    pf_envelope.status = pf_SolveStatus::Error;
    pf_check(pf_publish(false, pf_app, pf_envelope, true).status == pf_SolveStatus::Error, "explicit_error_remains_error");
    pf_envelope.status = pf_SolveStatus::Halted;
    pf_check(pf_publish(false, pf_app, pf_envelope, true).status == pf_SolveStatus::Halted, "explicit_halt_remains_halted");
    pf_app = pf_TestApp();
    pf_app.pf_guard.budgetHit = true;
    pf_check(pf_truncated(pf_app, false), "mid_custom_budget_marks_inner_truncated");
    pf_app.pf_guard.budgetHit = false;
    pf_check(!pf_truncated(pf_app, false), "exact_mid_is_not_truncated");
    pf_app.pf_exit = AlpsExitStatusNodeLimit;
    pf_check(pf_truncated(pf_app, false), "mid_node_limit_is_truncated");
    pf_app.pf_exit = AlpsExitStatusTimeLimit;
    pf_check(pf_truncated(pf_app, true), "mid_time_cap_is_truncated");
    pf_check(!pf_truncated(pf_app, false), "mid_without_own_time_cap_unchanged");
    return pf_failures == 0 ? 0 : 1;
}
'''


def pf_main():
    pf_root = pathlib.Path(sys.argv[1]).resolve()
    pf_cxx = sys.argv[2] if len(sys.argv) > 2 else 'c++'
    pf_macros, pf_contract, pf_normalization, pf_contract_gate, pf_truncated = pf_source(pf_root)
    pf_wrapper = '\npf_TestEnvelope pf_publish(bool m_IsMid, pf_TestApp& pf_app, pf_TestEnvelope envelope, bool useOverrideStatus) {\n'
    pf_wrapper += 'pf_TestApp* decompApp_ptr = &pf_app; const int m_RmpServiceId = 1;\n'
    pf_wrapper += pf_normalization + '\n' + pf_contract_gate + '\nreturn envelope;\n}\n'
    pf_wrapper += '\nbool pf_truncated(const pf_TestApp& pf_app, bool pf_capped) {\n'
    pf_wrapper += 'bool m_InnerTruncated = false; bool m_InnerTimeLimitHit = false; int innerSolveStatus = -1;\n'
    pf_wrapper += 'const pf_TestApp* const innerApp_ptr = &pf_app; struct { bool capped; } m_InnerTimeCap{pf_capped};\n'
    pf_wrapper += pf_truncated + '\nreturn m_InnerTruncated;\n}\n'
    with tempfile.TemporaryDirectory(prefix='pf_publication_') as pf_temp:
        pf_dir = pathlib.Path(pf_temp)
        pf_cpp = pf_dir / 'pf_publication.cpp'
        pf_exe = pf_dir / 'pf_publication'
        pf_cpp.write_text(pf_prefix + pf_macros + '\n' + pf_contract + pf_wrapper + pf_suffix)
        subprocess.run([pf_cxx, '-std=c++17', '-O0', str(pf_cpp), '-o', str(pf_exe)], check=True)
        return subprocess.run([str(pf_exe)]).returncode

if __name__ == '__main__':
    raise SystemExit(pf_main())