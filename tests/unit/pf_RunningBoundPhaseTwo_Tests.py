#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_RunningBoundPhaseTwo_Tests.py -- the running valid bound reads DIP's own bound for the node in process only in
# phase II or the cut phase.
#
# pf_AlpsDecompModel::pfRunningUpdate (and the phase reader it calls, where the header has one) is compiled from the
# product's header with stand-ins for ALPS and DIP. The original optimum is -10 (min -10 x over x in {0, 1}): at the
# root in phase I DIP's bound 0 bounds the phase-I objective, so no valid bound is published; in phase II its -10 is;
# at a child in phase I the inherited -12 stands over DIP's 0; in the cut phase the child's -10 is read.
#   pf_RunningBoundPhaseTwo_Tests.py <source root>
"""The running-bound calculation, compiled from the product's header."""

import pathlib
import subprocess
import sys
import tempfile


def pf_method_prefix(pf_source):
    pf_start = pf_source.index(
        "inline void pf_AlpsDecompModel::pfRunningUpdate("
    )
    pf_stop = pf_source.index(
        "    //--- THE BEST POINT-CHECKED INCUMBENT:", pf_start
    )
    return pf_source[pf_start:pf_stop] + "}\n"


def pf_phase_access(pf_source):
    pf_anchor = "class pf_AlpsPhaseAccess : public DecompAlgo"
    if pf_anchor not in pf_source:
        return ""
    pf_start = pf_source.index(pf_anchor)
    pf_stop = pf_source.index("\n};", pf_start) + len("\n};")
    return pf_source[pf_start:pf_stop]


pf_cpp_prefix = r'''
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <string>

constexpr double ALPS_OBJ_MAX = 1.0e80;
constexpr double ALPS_OBJ_MAX_LESS = 1.0e75;
enum DecompPhase { PHASE_UNKNOWN, PHASE_PRICE1, PHASE_PRICE2, PHASE_CUT, PHASE_DONE };

class DecompAlgo
{
protected:
    DecompPhase m_phase = PHASE_UNKNOWN;
public:
    long long pf_node = 0;
    double pf_bound = -ALPS_OBJ_MAX;
    void pf_setPhase(DecompPhase pf_phase) { m_phase = pf_phase; }
    long long getNodeIndex() const { return pf_node; }
    double getObjBestBoundLB() const { return pf_bound; }
};

class AlpsTreeNode
{
public:
    long long pf_index = 0;
    double pf_quality = -ALPS_OBJ_MAX;
    long long getIndex() const { return pf_index; }
    double getQuality() const { return pf_quality; }
};

class pf_TestBroker
{
public:
    double pf_incumbent = ALPS_OBJ_MAX;
    AlpsTreeNode* pf_best = nullptr;
    double getIncumbentValue() const { return pf_incumbent; }
    AlpsTreeNode* getBestNode() const { return pf_best; }
};

struct pf_GuardState { bool searchBoundWithheld = false; };
struct pf_ErrorBoundState
{
    double boundTrueLB = 0.0;
    double boundBestOpen = 0.0;
    double boundCurrentNode = 0.0;
    double boundIncumbent = 0.0;
    long long boundNode = -1;
    bool boundValid = false;
    double bound = 0.0;
};

bool pf_ContractWindowBound() { return true; }

class pf_AlpsDecompModel
{
public:
    DecompAlgo* pf_algo = nullptr;
    pf_TestBroker* broker_ = nullptr;
    const pf_GuardState* m_pfGuardState = nullptr;
    long long m_pfCurNode = 0;
    double m_pfCurInherited = -ALPS_OBJ_MAX;
    double m_pfTrueLB = ALPS_OBJ_MAX;
    DecompAlgo* getDecompAlgo() { return pf_algo; }
    void pfRunningUpdate(pf_ErrorBoundState& pf_state);
};
'''

pf_cpp_suffix = r'''
int main()
{
    DecompAlgo pf_algo;
    AlpsTreeNode pf_root;
    pf_TestBroker pf_broker;
    pf_broker.pf_best = &pf_root;
    pf_AlpsDecompModel pf_model;
    pf_model.pf_algo = &pf_algo;
    pf_model.broker_ = &pf_broker;
    pf_ErrorBoundState pf_state;
    bool pf_ok = true;

    pf_algo.pf_setPhase(PHASE_PRICE1);
    pf_algo.pf_bound = 0.0;
    pf_model.pfRunningUpdate(pf_state);
    std::cout << "phase1_root valid=" << pf_state.boundValid
              << " bound=" << pf_state.bound << " original_optimum=-10\n";
    pf_ok = pf_ok && !pf_state.boundValid && pf_state.bound == -ALPS_OBJ_MAX;

    pf_algo.pf_setPhase(PHASE_PRICE2);
    pf_algo.pf_bound = -10.0;
    pf_model.pfRunningUpdate(pf_state);
    std::cout << "phase2_root valid=" << pf_state.boundValid
              << " bound=" << pf_state.bound << " original_optimum=-10\n";
    pf_ok = pf_ok && pf_state.boundValid && pf_state.bound == -10.0;

    pf_broker.pf_best = nullptr;
    pf_algo.pf_node = pf_model.m_pfCurNode = 1;
    pf_model.m_pfCurInherited = -12.0;
    pf_algo.pf_setPhase(PHASE_PRICE1);
    pf_algo.pf_bound = 0.0;
    pf_model.pfRunningUpdate(pf_state);
    std::cout << "phase1_child valid=" << pf_state.boundValid
              << " bound=" << pf_state.bound << " original_optimum=-10\n";
    pf_ok = pf_ok && pf_state.boundValid && pf_state.bound == -12.0;

    pf_algo.pf_setPhase(PHASE_CUT);
    pf_algo.pf_bound = -10.0;
    pf_model.pfRunningUpdate(pf_state);
    std::cout << "phase_cut_child valid=" << pf_state.boundValid
              << " bound=" << pf_state.bound << " original_optimum=-10\n";
    pf_ok = pf_ok && pf_state.boundValid && pf_state.bound == -10.0;
    return pf_ok ? 0 : 1;
}
'''


def pf_main():
    if len(sys.argv) != 2:
        raise SystemExit("usage: pf_RunningBoundPhaseTwo_Tests.py SOURCE_ROOT")
    pf_root = pathlib.Path(sys.argv[1])
    pf_source = (pf_root / "pf_AlpsDecompModel.h").read_text()
    pf_oracle = min(-10 * pf_x for pf_x in range(2) if pf_x == 1)
    assert pf_oracle == -10
    with tempfile.TemporaryDirectory(prefix="pf_running_bound_") as pf_directory:
        pf_directory = pathlib.Path(pf_directory)
        pf_cpp = pf_directory / "pf_running_bound.cpp"
        pf_program = pf_directory / "pf_running_bound"
        pf_cpp.write_text(
            pf_cpp_prefix + pf_phase_access(pf_source)
            + pf_method_prefix(pf_source) + pf_cpp_suffix
        )
        subprocess.run(
            ["c++", "-std=c++17", "-Wall", "-Wextra", "-pedantic",
             str(pf_cpp), "-o", str(pf_program)], check=True
        )
        pf_completed = subprocess.run([str(pf_program)], check=False)
        return pf_completed.returncode


if __name__ == "__main__":
    raise SystemExit(pf_main())