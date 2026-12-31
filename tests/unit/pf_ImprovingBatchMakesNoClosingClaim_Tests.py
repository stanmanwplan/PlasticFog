#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_ImprovingBatchMakesNoClosingClaim_Tests.py -- the closing census makes a round a candidate terminal only when no
# column the batch hands DIP at the round's prices would be admitted.
#
# The census's batch gate (pf_DecompApp::solveRelaxedAllRound, between its two anchors) and the admission rule it
# reads (pf_BuiltColumnImproves) are compiled from the product's source with stand-ins for a column and the duals
# (epsilon 1e-4): a pooled column of raw reduced cost -1 at alpha 0, a rider's 2 at alpha 3, an origin's 0 at alpha 1,
# a raw 99 at alpha 100 -- each improving -- make the round no candidate terminal; 0 at alpha 0 and the boundary
# -1e-4 at alpha 0 leave it one; with no core model there is no census.
#   pf_ImprovingBatchMakesNoClosingClaim_Tests.py --source <pf_DecompApp.cpp> [--compiler <c++>]
import argparse
import pathlib
import subprocess
import tempfile

pf_parser = argparse.ArgumentParser()
pf_parser.add_argument('--source', required=True)
pf_parser.add_argument('--compiler', default='c++')
pf_args = pf_parser.parse_args()
pf_source = pathlib.Path(pf_args.source).read_text()
# the admission rule the census reads, taken from the product's own header beside the source
pf_rules = (pathlib.Path(pf_args.source).parent / 'pf_PricingRules.h').read_text()
pf_rule_begin = pf_rules.index('inline bool pf_BuiltColumnImproves(')
pf_rule = pf_rules[pf_rule_begin:pf_rules.index('\n}\n', pf_rule_begin) + 3]
pf_start = '        bool censusTerminal = (censusCoreModel != nullptr);'
pf_end = '        std::set<int> censusUnreadable;'
if pf_source.count(pf_start) != 1 or pf_source.count(pf_end) != 1:
    raise SystemExit('FAIL the census anchors are not unique')
pf_begin = pf_source.index(pf_start)
pf_finish = pf_source.index(pf_end, pf_begin)
pf_gate = pf_source[pf_begin:pf_finish]
pf_cpp = r'''
#include <cstddef>
#include <iostream>
#include <list>
#include <map>
#include <vector>
struct pf_Column
{
    double pf_raw;
    double getReducedCost() const { return pf_raw; }
};
using DecompVar = pf_Column;
struct pf_Params { double RedCostEpsilon = 0.0001; };
''' + pf_rule + r'''
bool pf_RunGate(const std::map<int, std::list<DecompVar*>>& varsPerBlock,
                const std::vector<double>& m_CapturedDuals,
                std::size_t censusBaseRows, bool pf_haveCore)
{
    const int pf_core = 1;
    const int* const censusCoreModel = pf_haveCore ? &pf_core : nullptr;
    const pf_Params m_param;
''' + pf_gate + r'''
    return censusTerminal;
}
int main()
{
    int pf_failed = 0;
    const auto pf_check = [&](const char* pf_name, double pf_raw, double pf_alpha,
                              bool pf_haveCore, bool pf_expected)
    {
        pf_Column pf_column{pf_raw};
        const std::map<int, std::list<DecompVar*>> pf_batch{{0, {&pf_column}}};
        const bool pf_actual = pf_RunGate(pf_batch, {pf_alpha}, 0, pf_haveCore);
        std::cout << pf_name << " census_terminal=" << (pf_actual ? 1 : 0)
                  << " expected=" << (pf_expected ? 1 : 0) << '\n';
        if (pf_actual != pf_expected) ++pf_failed;
    };
    pf_check("pooled_improvement", -1.0, 0.0, true, false);
    pf_check("rider_improvement", 2.0, 3.0, true, false);
    pf_check("origin_improvement", 0.0, 1.0, true, false);
    pf_check("exhausted_neighbor", 0.0, 0.0, true, true);
    pf_check("positive_raw_improvement", 99.0, 100.0, true, false);
    pf_check("strict_boundary", -0.0001, 0.0, true, true);
    pf_check("no_core", -1.0, 0.0, false, false);
    return pf_failed == 0 ? 0 : 1;
}
'''
with tempfile.TemporaryDirectory(prefix='pf_census_gate_') as pf_directory:
    pf_path = pathlib.Path(pf_directory)
    (pf_path/'pf_probe.cpp').write_text(pf_cpp)
    subprocess.run([pf_args.compiler, '-std=c++17', '-O0', str(pf_path/'pf_probe.cpp'),
                    '-o', str(pf_path/'pf_probe')], check=True)
    pf_run = subprocess.run([str(pf_path/'pf_probe')], check=False)
    raise SystemExit(pf_run.returncode)