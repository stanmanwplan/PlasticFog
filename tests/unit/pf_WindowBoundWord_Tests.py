#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_WindowBoundWord_Tests.py -- a window bound formed from children's valid bounds says so (children_valid_bounds),
# and only exact child prices are called exact (children_exact_prices).
#   pf_WindowBoundWord_Tests.py <source root> [c++]
import pathlib as pf_pathlib
import subprocess as pf_subprocess
import sys as pf_sys
import tempfile as pf_tempfile

pf_root = pf_pathlib.Path(pf_sys.argv[1]).resolve()
pf_source = (pf_root / 'pf_DecompApp.cpp').read_text()
pf_probe = pf_source.split('int pf_DecompApp::windowProbe(', 1)[1].split('bool pf_DecompApp::windowProbePrepareDuals(', 1)[0]
pf_init_start = pf_probe.index('    double sum = 0.0;')
pf_init_end = pf_probe.index('    for (std::size_t bi =', pf_init_start)
pf_initialization = pf_probe[pf_init_start:pf_init_end]
pf_term_start = pf_probe.index('        const bool hasValue = !plan.varValues.empty();')
pf_term_end = pf_probe.index('        std::ostringstream cl;', pf_term_start)
pf_term = pf_probe[pf_term_start:pf_term_end]
pf_end_start = pf_probe.index('    lStarFormed = formed;')
pf_end_end = pf_probe.index('    // 3:', pf_end_start)
pf_finalization = pf_probe[pf_end_start:pf_end_end]
pf_choice = pf_source.split('pf_WindowChoice pf_DecompApp::windowBoundChoose(', 1)[1]
pf_choice_start = pf_choice.index('                        c.bound = lStar;')
pf_choice_end = pf_choice.index('\n                    }', pf_choice_start)
pf_assignment = pf_choice[pf_choice_start:pf_choice_end]
pf_program = r'''
#include <algorithm>
#include <cmath>
#include <iostream>
#include <string>
#include <vector>
struct pf_Plan { std::vector<double> varValues; };
struct pf_Choice { double bound = 0; std::string source, validBy; };
struct pf_Result { bool pf_formed; bool pf_exact; double pf_bound; std::string pf_word; };
static pf_Result pf_evaluate(bool pf_hasBound, bool pf_exactToken, bool pf_hasValue, double pf_value = 4.0) {
    double lStar = 0.0;
    bool lStarFormed = false;
    bool pf_pricesExact = false;
    const double m_DualConst = 2.0;
''' + pf_initialization + r'''
    const bool hasLb = pf_hasBound;
    const bool exactTok = pf_exactToken;
    const double lb = 3.0;
    const double value = pf_value;
    pf_Plan plan;
    if (pf_hasValue) plan.varValues.push_back(value);
''' + pf_term + pf_finalization + r'''
    pf_Choice c;
    if (lStarFormed) {
''' + pf_assignment + r'''
    }
    return {lStarFormed, blockExact, c.bound, c.validBy};
}
int main() {
    const pf_Result pf_bounded = pf_evaluate(true, false, true);
    const pf_Result pf_exact = pf_evaluate(true, true, true, 3.0);
    const pf_Result pf_weakBound = pf_evaluate(true, true, true, 4.0);
    const pf_Result pf_missing = pf_evaluate(false, false, true);
    std::cout << "bounded=" << pf_bounded.pf_bound << " word=" << pf_bounded.pf_word
              << " block_exact=" << pf_bounded.pf_exact
              << " exact_neighbor=" << pf_exact.pf_word
              << " weaker_bound=" << pf_weakBound.pf_word
              << " absent_formed=" << pf_missing.pf_formed << '\n';
    return !(pf_bounded.pf_formed && pf_bounded.pf_bound == 5.0
        && !pf_bounded.pf_exact && pf_bounded.pf_word == "children_valid_bounds"
        && pf_exact.pf_formed && pf_exact.pf_bound == 5.0
        && pf_exact.pf_exact && pf_exact.pf_word == "children_exact_prices"
        && pf_weakBound.pf_formed && !pf_weakBound.pf_exact
        && pf_weakBound.pf_word == "children_valid_bounds" && pf_weakBound.pf_bound == 5.0
        && !pf_missing.pf_formed);
}
'''
with pf_tempfile.TemporaryDirectory(prefix='pf_window_word_') as pf_work:
    pf_cpp = pf_pathlib.Path(pf_work) / 'pf_window_word.cpp'
    pf_binary = pf_pathlib.Path(pf_work) / 'pf_window_word'
    pf_cpp.write_text(pf_program)
    pf_subprocess.run([(pf_sys.argv[2] if len(pf_sys.argv) > 2 else 'g++'), '-std=c++17', str(pf_cpp), '-o', str(pf_binary)], check=True)
    pf_run = pf_subprocess.run([str(pf_binary)], check=False)
    pf_sys.exit(pf_run.returncode)