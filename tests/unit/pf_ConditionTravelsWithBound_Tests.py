#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_ConditionTravelsWithBound_Tests.py -- a bound that rests on shipped models carries that condition up with it.
#
# The vocabulary's word rules (pf_MidUpwardProofWord, pf_TakeUnderContractWord, pf_EnvelopeContractWord) and the
# parent's reading of a reply are compiled from the product's source: a mid's inexact reply with lb=10 under a
# certificate without the complete trust round carries ;contract=shipped_models; its parent reads lb=10 unchanged and
# retains the condition (proven_under_contract, contract shipped_models); a window suffix does not hide it; an
# unconditional neighbor, the complete trust round and a point-only reply are unchanged; a longer unknown contract is
# not shipped_models; an application contract and the condition are both named.
#   pf_ConditionTravelsWithBound_Tests.py <source root> [c++]
import pathlib as pf_pathlib
import re as pf_re
import subprocess as pf_subprocess
import sys as pf_sys
import tempfile as pf_tempfile


def pf_extract(pf_text, pf_start):
    pf_at = pf_text.index(pf_start)
    pf_open = pf_text.index('{', pf_at)
    pf_depth = 1
    pf_end = pf_open + 1
    while pf_depth:
        if pf_text[pf_end] == '{':
            pf_depth += 1
        elif pf_text[pf_end] == '}':
            pf_depth -= 1
        pf_end += 1
    return pf_text[pf_at:pf_end]


pf_root = pf_pathlib.Path(pf_sys.argv[1]).resolve()
pf_cxx = pf_sys.argv[2] if len(pf_sys.argv) > 2 else 'c++'
pf_vocab = (pf_root / 'pf_Vocabulary.h').read_text()
pf_contract = (pf_root / 'pf_Contract.h').read_text()
pf_honest = (pf_root / 'pf_HonestMids.h').read_text()
pf_window = (pf_root / 'pf_WindowBound.h').read_text()
pf_manager = (pf_root / 'pf_RmpService_Solver_Manager.cpp').read_text()
pf_parts = ['''#include <cmath>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
enum class pf_SolveStatus { Optimal, Feasible, TimeLimit, IterationLimit, Unknown };
''']
pf_parts += pf_re.findall(r'^#define (?:PF_WORD_|pf_WORD_)[^\n]+', pf_vocab, pf_re.M)
for pf_name in ('inline std::string pf_EnvelopeContractWord(',
                'inline std::string pf_MidUpwardProofWord(',
                'inline bool pf_TakeUnderContractWord(',
                'inline const char* pf_DocumentProofStatusWord('):
    pf_parts.append(pf_extract(pf_vocab, pf_name))
pf_parts.append(pf_extract(pf_honest, 'inline const char* pf_HonestBoundTag('))
pf_parts.append(pf_extract(pf_honest, 'inline bool pf_HonestSplitToken('))
pf_parts.append(pf_extract(pf_contract, 'inline bool pf_ContractBlockTerm('))
pf_parts.append(pf_extract(pf_contract, 'inline void pf_ContractWindowNoteProbe('))
pf_parts.append(pf_extract(pf_window, 'struct pf_WindowChoice') + ';')
if 'inline void pf_WindowBoundKeepsContract(' in pf_window:
    pf_parts.append('#define pf_TEST_WINDOW_CONTRACT 1')
    pf_parts.append(pf_extract(pf_window, 'inline void pf_WindowBoundKeepsContract('))
pf_parts.append(pf_extract(pf_manager, 'static std::string pfFull('))
# The source=none branch is outside this isolated boundary test.
pf_parts.append('static std::string pfNoBoundSourceWhy(const pf_WindowChoice&) { return "unused"; }')
pf_parts.append(pf_extract(pf_manager, 'static std::string pfWindowChoiceNote('))
pf_parts.append(r'''
static void pf_require(bool pf_ok, const std::string& pf_message)
{
    if (!pf_ok) throw std::runtime_error(pf_message);
}
int main()
{
    try
    {
        std::string pf_b = pf_MidUpwardProofWord("proven;lb=10", true, false, false);
        pf_require(pf_b == "proven_under_contract;lb=10", "B must retain its incomplete trust round");
        const bool pf_aConditional = pf_TakeUnderContractWord(pf_b);
        pf_require(pf_aConditional && pf_b == "proven;lb=10", "A must read the condition on B");
        std::string pf_a = pf_MidUpwardProofWord("inner_truncated;lb=10", false, true, pf_aConditional);
        const std::string pf_wire = pf_a;
        const bool pf_rConditional = pf_TakeUnderContractWord(pf_a);
        double pf_lb = 0.0;
        const bool pf_hasBound = pf_HonestSplitToken(pf_a, pf_lb);
        double pf_term = 0.0;
        pf_require(pf_ContractBlockTerm(false, true, false, pf_hasBound, pf_lb, true, 10.0, pf_term), "R must keep the bound");
        const std::string pf_contractWord = pf_EnvelopeContractWord("", false, true, pf_rConditional);
        const std::string pf_documentWord = pf_DocumentProofStatusWord(pf_SolveStatus::Optimal, true, false, false, !pf_contractWord.empty());
        std::cout << "wire=" << pf_wire << " term=" << pf_term << " contract="
                  << (pf_contractWord.empty() ? "none" : pf_contractWord) << " proof=" << pf_documentWord << '\n';
        pf_require(pf_wire == "inner_truncated;lb=10;contract=shipped_models", "A discarded the condition on lb=10");
        pf_require(pf_a == "inner_truncated" && pf_term == 10.0, "The condition must not change the word or bound");
        pf_require(pf_rConditional && pf_contractWord == "shipped_models" && pf_documentWord == "proven_under_contract", "R must retain the condition");

        std::string pf_cut = pf_wire + ";cut=window";
        pf_require(pf_TakeUnderContractWord(pf_cut), "The window suffix must not hide the condition");
        pf_require(pf_cut == "inner_truncated;lb=10;cut=window", "Only the contract clause is consumed");
        std::string pf_plain = pf_MidUpwardProofWord("inner_truncated;lb=10", false, true, false);
        pf_require(!pf_TakeUnderContractWord(pf_plain) && pf_plain == "inner_truncated;lb=10", "An unconditional neighbor must not change");
        pf_require(pf_MidUpwardProofWord("proven;lb=10", true, true, false) == "proven;lb=10", "The complete trust round must retain proven");
        pf_require(pf_MidUpwardProofWord("inner_truncated", false, true, true) == "inner_truncated", "A point-only inexact reply carries no conditional bound");
        std::string pf_badTag = "inner_truncated;lb=10;contract=shipped_models_extra";
        pf_require(!pf_TakeUnderContractWord(pf_badTag), "A longer unknown contract is not shipped_models");
        pf_require(pf_EnvelopeContractWord("app1e-8", false, true, true) == "app1e-8;shipped_models", "Both applicable contract terms are named");
        pf_require(pf_EnvelopeContractWord("", false, true, true) == "shipped_models", "The independent bound condition remains detectable");
#ifdef pf_TEST_WINDOW_CONTRACT
        for (const std::string& pf_source : {std::string("phase2_round"), std::string("window_lagrangian"), std::string("gathered_relaxation")})
        {
            pf_WindowChoice pf_choice;
            pf_choice.have = true;
            pf_choice.bound = 10.0;
            pf_choice.source = pf_source;
            pf_choice.validBy = pf_source == "window_lagrangian" ? "children_exact_prices" : "construction";
            pf_choice.probe = "1/1_agree_at_window_duals";
            const std::string pf_prior = pf_choice.validBy;
            pf_WindowBoundKeepsContract(pf_choice, false);
            pf_require(pf_choice.validBy == pf_prior && pf_choice.validIf == "-", "An unconditional window neighbor must not change");
            pf_WindowBoundKeepsContract(pf_choice, true);
            pf_require(pf_choice.bound == 10.0 && pf_choice.validBy == "-" && pf_choice.validIf == "shipped_models", "A window bound must retain its condition");
            const std::string pf_note = pfWindowChoiceNote(pf_choice, "campaign_end", "window");
            pf_require(pf_note.find("window_bound:") == 0U && pf_note.find("valid_if=shipped_models") != std::string::npos, "The protected note must carry the condition");
            pf_require(pf_note.find("valid_by=construction") == std::string::npos && pf_note.find("valid_by=children_exact_prices") == std::string::npos, "The note must not strengthen conditional evidence");
        }
#else
        pf_require(false, "The window-bound condition helper is absent");
#endif
        std::cout << "neighbors=6 conditional_window_sources=3 result=ok\n";
        return 0;
    }
    catch (const std::exception& pf_error)
    {
        std::cerr << pf_error.what() << '\n';
        return 1;
    }
}
''')
with pf_tempfile.TemporaryDirectory(prefix='pf_proof_bounds_') as pf_tmp:
    pf_cpp = pf_pathlib.Path(pf_tmp) / 'pf_ProofBound_Tests.cpp'
    pf_exe = pf_pathlib.Path(pf_tmp) / 'pf_ProofBound_Tests'
    pf_cpp.write_text('\n'.join(pf_parts))
    pf_subprocess.run([pf_cxx, '-std=c++17', '-O0', '-Wall', '-Wextra', '-pedantic', str(pf_cpp), '-o', str(pf_exe)], check=True)
    pf_sys.exit(pf_subprocess.run([str(pf_exe)], check=False).returncode)