#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_DescendantModelRevision_Tests.py -- a changed descendant retires its ancestor's shipped subtree: one retirement
# operation, the ancestor's revision incremented, ;stale kept up the chain; the functions compiled from the product's source.
#   pf_DescendantModelRevision_Tests.py <source root>
"""Compile product source paths with explicit DDS/solver stubs; check model revisions."""
import argparse as pf_argparse
import json as pf_json
from pathlib import Path as pf_Path
import re as pf_re
import subprocess as pf_subprocess
import tempfile as pf_tempfile


def pf_between(pf_text, pf_first, pf_last):
    pf_start = pf_text.index(pf_first) + len(pf_first)
    return pf_text[pf_start:pf_text.index(pf_last, pf_start)]


def pf_function(pf_text, pf_signature):
    pf_start = pf_text.index(pf_signature)
    return pf_text[pf_start:pf_text.index("\n}\n", pf_start) + 3]


def pf_build_source(pf_root):
    pf_app = (pf_root / "pf_DecompApp.cpp").read_text()
    pf_models = (pf_root / "pf_SubtreeModel.h").read_text()
    pf_oracle = (pf_root / "pf_OracleConfirm.h").read_text()
    pf_manager = (pf_root / "pf_RmpService_Solver_Manager.cpp").read_text()
    pf_manager_h = (pf_root / "pf_RmpService_Solver_Manager.h").read_text()
    pf_model = "struct pf_GatheredModel\n" + pf_between(
        pf_models, "struct pf_GatheredModel\n", "/** The model's text into reply variables")
    pf_cache = "struct pf_GatheredModels\n" + pf_between(
        pf_models, "struct pf_GatheredModels\n", "\n#endif")
    pf_verdict = "struct pf_ConfirmVerdict\n" + pf_between(
        pf_oracle, "struct pf_ConfirmVerdict\n", "/** A5: per block")
    pf_seed = pf_function(pf_app, "int pf_DecompApp::oracleSeed(")
    pf_seed_head = pf_seed[pf_seed.index('        rl << " seeds_taken_back='):]
    pf_seed_head = pf_between(pf_seed_head, "        std::cout.flush();\n", "        if (retry)")
    pf_seed_tail = pf_between(pf_seed, "            forgetOriginProposals();\n", "            m_OracleStats =")
    pf_candidate = pf_function(pf_app, "const pf_CandidateInfo& pf_DecompApp::checkCandidate(")
    pf_candidate = pf_between(pf_candidate, "                withholdBoundsOfMovedModel(b, child);\n",
                              "                if (m_ReplyTable) m_ReplyTable->clear();")
    pf_recursive = pf_function(pf_app, "pf_ConfirmVerdict pf_DecompApp::oracleConfirmRecursive(")
    pf_helper = (pf_function(pf_app, "void pf_DecompApp::pf_forgetChildModel(")
                 if "void pf_DecompApp::pf_forgetChildModel(" in pf_app
                 else "void pf_DecompApp::pf_forgetChildModel(int) {}")
    pf_check = pf_function(pf_manager, "bool pf_RmpService_Solver_Manager::runMidConfirmCheck(")
    pf_token_start = pf_check.index("\t\tif (verdict.confirmed)\n")
    pf_token = pf_check[pf_token_start:pf_check.index("\n\t}\n\telse\n", pf_token_start)]
    pf_suffix = pf_re.search(r'\tif \(!verdict\.confirmed && verdict\.why == "stale"\)\n'
                             r'\t\ttoken <<[^\n]+\n', pf_check)
    if pf_suffix:
        pf_token += pf_suffix.group(0)
    pf_stamp_start = pf_manager_h.index("\tunsigned long modelRevisionStamp() const\n")
    pf_stamp = pf_manager_h[pf_stamp_start:pf_manager_h.index("\n\t}", pf_stamp_start) + 3]
    pf_witness = "void pf_forgetModelWitnesses() {}"
    if "\tvoid pf_forgetModelWitnesses()\n" in pf_manager_h:
        pf_witness_start = pf_manager_h.index("\tvoid pf_forgetModelWitnesses()\n")
        pf_witness = pf_manager_h[pf_witness_start:pf_manager_h.index("\n\t}", pf_witness_start) + 3]
    pf_headers = "".join("#include <" + pf_name + ">\n" for pf_name in (
        "algorithm", "cmath", "cstdio", "cstdlib", "cstring", "map", "set", "string", "utility",
        "vector", "iostream", "sstream", "unordered_map", "chrono", "deque"))
    pf_support = r'''
using pf_RawClock = std::chrono::steady_clock;
constexpr const char* PF_ORACLE_CONFIRMED_TOKEN = "confirmed";
constexpr const char* PF_ORACLE_DECLINED_TOKEN = "declined";
constexpr const char* PF_ORACLE_STALE_WORD = ";stale";
long pf_ConfirmWaitMs() { return 5000; }
bool pf_ContractModelRevisionFromDocument() { return true; }
struct pf_ConstraintSet { int getNumCols() const { return 1; } };
using DecompConstraintSet = pf_ConstraintSet;
struct pf_Core { pf_ConstraintSet pf_model; const pf_ConstraintSet* getModel() const { return &pf_model; } };
namespace pfVar_ns { struct subprobSolutionVars { std::vector<int> varValues{1}; }; }
struct pf_Oracle { void dropAssembled() {} };
struct pf_Manager {
    pf_GatheredModels& m_Gathered;
    unsigned long m_HeldProblemRevision = 1UL;
    std::deque<int> m_Ledger{1};
    std::set<unsigned long long> m_LedgerKeys{1};
    explicit pf_Manager(pf_GatheredModels& pf_cache) : m_Gathered(pf_cache) {}
    PF_STAMP
    PF_WITNESS
    std::string pf_token(const pf_ConfirmVerdict& verdict) {
        const int depth = 1;
        std::ostringstream token;
        PF_TOKEN
        return token.str();
    }
};
struct pf_DecompApp {
    pf_Core m_modelCore;
    std::unordered_map<std::string,int> m_fn_2_col{{"t",0}};
    unsigned long long m_RmpServiceId = 20ULL;
    bool m_ReadinessAwaited = true;
    bool m_SeedModelMoved = false;
    unsigned long m_RevisionRegathered = 0UL;
    pf_GatheredModels* m_Gathered_ptr;
    pf_Manager* m_SolverManager_ptr;
    pf_Oracle pf_oracle;
    pf_Oracle* m_Oracle_ptr = &pf_oracle;
    std::map<int,int> m_CopyRowBlocks, m_ProbeDone, m_ProbeMismatchBlocks, m_ProbeShippedReady;
    std::string pf_answer = "declined;stale;rev=1000002;asked=1000001;node=30";
    pf_DecompApp(pf_GatheredModels& pf_cache, pf_Manager& pf_manager)
        : m_Gathered_ptr(&pf_cache), m_SolverManager_ptr(&pf_manager) {}
    pf_ConfirmVerdict oracleConfirmExact(const std::vector<std::pair<std::string,double>>&) {
        pf_ConfirmVerdict pf_result; pf_result.confirmed = true; return pf_result;
    }
    pf_ConfirmVerdict oracleConfirmCheckSkipping(const std::vector<std::pair<std::string,double>>& pf_point,
                                                       double, const std::set<int>&) { return oracleConfirmExact(pf_point); }
    void awaitRemoteChildren(const std::vector<int>&, const char*) {}
    pfVar_ns::subprobSolutionVars relayedPartOf(int, const std::vector<std::pair<std::string,double>>&,
                                               const std::vector<double>&) { return {}; }
    bool oracleConfirmSlice(int, const pfVar_ns::subprobSolutionVars&, std::string& pf_token,
            unsigned long long& pf_child, double& pf_ms, int, long, double, bool, bool, bool) {
        pf_token = pf_answer; pf_child = 30ULL; pf_ms = 0.0; return true;
    }
    void dropWarmPointsOfBlock(int) {}
    void candidateBasisMoved() {}
    void pf_forgetChildModel(int);
    pf_ConfirmVerdict oracleConfirmRecursive(const std::vector<std::pair<std::string,double>>&,
                                                   double, int, const std::vector<int>&, bool, const std::vector<int>&);
    void pf_seed() {
        std::vector<std::pair<int,std::string>> staleBlocks{{7,pf_answer}};
        const bool retry = true;
        (void)retry;
        PF_SEED_HEAD
        if (retry) {
            PF_SEED_TAIL
        }
    }
    void pf_candidate() { const int b = 7; PF_CANDIDATE }
};
'''
    for pf_key, pf_value in (("PF_STAMP", pf_stamp), ("PF_WITNESS", pf_witness), ("PF_TOKEN", pf_token),
                              ("PF_SEED_HEAD", pf_seed_head), ("PF_SEED_TAIL", pf_seed_tail),
                              ("PF_CANDIDATE", pf_candidate)):
        pf_support = pf_support.replace(pf_key, pf_value)
    pf_main = r'''
int main() {
    for (int pf_route = 0; pf_route < 4; ++pf_route) {
        pf_GatheredModels pf_cache;
        pf_GatheredModel pf_old;
        pf_old.colNames={"t"}; pf_old.colLB={2.0}; pf_old.colUB={10.0}; pf_old.colObj={1.0};
        pf_old.revision=1000001UL;
        pf_cache.byBlock[7]=pf_old; pf_cache.own=pf_old;
        pf_cache.ownText=pf_old.serialize(); pf_cache.ownReady=true;
        pf_cache.copyRowArm[7].computed=true;
        pf_Manager pf_manager(pf_cache);
        pf_DecompApp pf_app(pf_cache,pf_manager);
        if (pf_route < 2) {
            if (pf_route == 0) pf_app.pf_seed(); else pf_app.pf_candidate();
            pf_GatheredModel pf_current=pf_old;
            pf_current.colLB[0]=1.0; pf_current.revision=1000002UL;
            pf_cache.byBlock[7]=pf_current;
            std::cout << "CASE " << (pf_route==0 ? "seed" : "candidate")
                << " own_ready=" << pf_cache.ownReady << " stamp=" << pf_manager.modelRevisionStamp()
                << " child_lb=" << pf_cache.byBlock[7].colLB[0]
                << " cached_lb=" << (pf_cache.own.colLB.empty() ? -1.0 : pf_cache.own.colLB[0])
                << " copy_arm=" << pf_cache.copyRowArm.count(7) << '\n';
        } else {
            if (pf_route == 3) pf_app.pf_answer="confirmed;resid=0";
            const auto pf_result=pf_app.oracleConfirmRecursive({{"t",2.0}},1e-9,1,{7},true,{});
            std::cout << "CASE " << (pf_route==2 ? "recursive" : "neighbor")
                << " own_ready=" << pf_cache.ownReady << " stamp=" << pf_manager.modelRevisionStamp()
                << " child_cached=" << pf_cache.byBlock.count(7) << " token=" << pf_manager.pf_token(pf_result) << '\n';
        }
    }
}
'''
    return pf_headers + pf_model + pf_cache + pf_verdict + pf_support + pf_helper + pf_recursive + pf_main


def pf_main():
    pf_parser = pf_argparse.ArgumentParser(description=__doc__)
    pf_parser.add_argument("pf_source", type=pf_Path)
    pf_parser.add_argument("--cxx", dest="pf_cxx", default="g++")
    pf_args = pf_parser.parse_args()
    with pf_tempfile.TemporaryDirectory(prefix="pf_model_revision_") as pf_directory:
        pf_cpp = pf_Path(pf_directory) / "pf_source_paths.cpp"
        pf_binary = pf_Path(pf_directory) / "pf_source_paths"
        pf_cpp.write_text(pf_build_source(pf_args.pf_source))
        pf_subprocess.run([pf_args.pf_cxx, "-std=c++17", "-Wall", "-Wextra", "-Werror",
                           str(pf_cpp), "-o", str(pf_binary)], check=True)
        pf_run = pf_subprocess.run([str(pf_binary)], check=True, capture_output=True, text=True)
    pf_actual = [pf_line for pf_line in pf_run.stdout.splitlines() if pf_line.startswith("CASE ")]
    pf_expected = [
        "CASE seed own_ready=0 stamp=1000002 child_lb=1 cached_lb=-1 copy_arm=0",
        "CASE candidate own_ready=0 stamp=1000002 child_lb=1 cached_lb=-1 copy_arm=0",
        "CASE recursive own_ready=0 stamp=1000002 child_cached=0 token=declined;resid=0;node=30;depth=2;stale;rev=1000002",
        "CASE neighbor own_ready=1 stamp=1000001 child_cached=1 token=confirmed;resid=0;depth=1;asked=1",
    ]
    print("\n".join(pf_actual))
    if pf_actual != pf_expected:
        print("EXPECTED " + pf_json.dumps(pf_expected))
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(pf_main())