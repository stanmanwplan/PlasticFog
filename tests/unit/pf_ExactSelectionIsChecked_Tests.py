#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_ExactSelectionIsChecked_Tests.py -- an exact incumbent selected from stored columns is the incumbent only if it
# passes the strict point check itself.
#
# pf_DecompApp::checkExactIncumbent and strictPoint are compiled from the product's source text with stand-ins for
# DIP's types. The model x + y = 1, x in [0, 1], y held at 0.5; the candidate (0.5, 0.5) is strictly feasible; the
# stored columns for x are 0.5000004 and 0.4999996: the near match they offer violates the row by 4e-7 and is refused,
# so the original candidate stands at -0.5. The neighbor: with an exact 0.5 column stored first, the selection is
# accepted at -0.5.   pf_ExactSelectionIsChecked_Tests.py <source root>
"""The exact-incumbent selector and the strict point check, compiled from the product's source."""

import argparse
import pathlib
import subprocess
import tempfile


def pf_function(pf_source, pf_name):
    pf_begin = pf_source.index("bool pf_DecompApp::" + pf_name + "(")
    pf_end = pf_source.index("\n}\n", pf_begin) + 3
    return pf_source[pf_begin:pf_end]


pf_preamble = r'''
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <list>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

struct CoinPackedVector {
    std::vector<int> pf_indices;
    std::vector<double> pf_elements;
    int getNumElements() const { return static_cast<int>(pf_indices.size()); }
    const int* getIndices() const { return pf_indices.data(); }
    const double* getElements() const { return pf_elements.data(); }
};
using CoinShallowPackedVector = CoinPackedVector;
struct CoinPackedMatrix {
    std::vector<CoinPackedVector> pf_rows;
    int getNumRows() const { return static_cast<int>(pf_rows.size()); }
    CoinShallowPackedVector getVector(int pf_row) const { return pf_rows.at(pf_row); }
};
struct DecompConstraintSet {
    CoinPackedMatrix* M = nullptr;
    std::vector<double> colLB, colUB, rowLB, rowUB;
    std::vector<int> integerVars, m_sparseToOrig;
    std::vector<std::string> pf_rowNames;
    std::vector<char> integerMark;
    int nBaseRowsOrig = 0;
    int getNumCols() const { return static_cast<int>(colLB.size()); }
    const char* getIntegerMark() { return integerMark.data(); }
    const std::vector<std::string>& getRowNames() const { return pf_rowNames; }
    bool isSparse() const { return false; }
};
struct DecompModel {
    DecompConstraintSet* pf_model = nullptr;
    DecompConstraintSet* getModel() const { return pf_model; }
};
struct DecompVar {
    CoinPackedVector m_s;
    int pf_block = 0;
    int pf_masterColumn = 0;
    double pf_cost = 0.0;
    int getBlockId() const { return pf_block; }
    int getColMasterIndex() const { return pf_masterColumn; }
    double getOriginalCost() const { return pf_cost; }
};
using DecompVarList = std::list<DecompVar*>;
struct DecompAlgo { DecompVarList pf_vars; };
namespace pf_AlgoPeek {
inline DecompVarList DecompAlgo::*varsMember() { return &DecompAlgo::pf_vars; }
}
namespace pfDecomp_ns {
struct IdxAndFn { int idx; std::string fn; };
}
inline double pf_ContractCandidateRowTolScale() { return 1.0e-9; }
inline double pf_ContractIntTol() { return 1.0e-6; }
inline bool pf_ContractCopyRowRule() { return true; }

class pf_DecompApp {
public:
    unsigned long long m_RmpServiceId = 0;
    DecompAlgo* pf_algo = nullptr;
    DecompModel m_modelCore;
    std::map<int, DecompModel> m_modelRelax;
    std::unordered_map<int, std::vector<pfDecomp_ns::IdxAndFn>> m_RedCostX_idx;
    const double* m_objective = nullptr;
    DecompAlgo* getDecompAlgo() { return pf_algo; }
    bool oracleChildIsMid(int) const { return false; }
    const CoinPackedMatrix* rowOrdered(const CoinPackedMatrix* pf_matrix) { return pf_matrix; }
    bool copyRowViolation(int, const double*, int, double&, double&, std::string&, double&, double&, double&) { return false; }
    struct pf_CopyBlock { unsigned long long child = 0ULL; };
    const pf_CopyBlock& copyRowBlock(int) { static pf_CopyBlock pf_block; return pf_block; }
    bool strictPoint(const double*, int, double&, double&, std::string&);
    bool checkExactIncumbent(const double*, int, double&, std::vector<double>&, std::string&);
};
'''

pf_main = r'''
int main()
{
    CoinPackedMatrix pf_rows;
    pf_rows.pf_rows.push_back({{0, 1}, {1.0, 1.0}});
    DecompConstraintSet pf_core;
    pf_core.M = &pf_rows;
    pf_core.colLB = {0.0, 0.5};
    pf_core.colUB = {1.0, 0.5};
    pf_core.rowLB = {1.0};
    pf_core.rowUB = {1.0};
    pf_core.pf_rowNames = {"balance"};
    pf_core.integerMark = {'C', 'C'};
    pf_core.nBaseRowsOrig = 1;
    const double pf_objective[] = {-1.0, 0.0};
    const double pf_candidate[] = {0.5, 0.5};
    DecompVar pf_xHigh{{{0}, {0.5000004}}, 0, 0, -0.5000004};
    DecompVar pf_xLow{{{0}, {0.4999996}}, 0, 1, -0.4999996};
    DecompVar pf_xExact{{{0}, {0.5}}, 0, 3, -0.5};
    DecompVar pf_y{{{1}, {0.5}}, 1, 2, 0.0};
    DecompAlgo pf_algo;
    pf_algo.pf_vars = {&pf_xHigh, &pf_xLow, &pf_y};
    pf_DecompApp pf_app;
    pf_app.pf_algo = &pf_algo;
    pf_app.m_modelCore.pf_model = &pf_core;
    pf_app.m_objective = pf_objective;
    pf_app.m_RedCostX_idx = {{0, {{0, "x"}}}, {1, {{1, "y"}}}};
    double pf_residual = 0.0, pf_tolerance = 0.0, pf_value = 0.0;
    std::string pf_where, pf_detail;
    std::vector<double> pf_selected;
    const bool pf_originalFeasible = pf_app.strictPoint(pf_candidate, 2, pf_residual, pf_tolerance, pf_where);
    const bool pf_selectedAccepted = pf_app.checkExactIncumbent(pf_candidate, 2, pf_value, pf_selected, pf_detail);
    const bool pf_selectedFeasible = pf_app.strictPoint(pf_selected.data(), 2, pf_residual, pf_tolerance, pf_where);
    std::cout << std::setprecision(17)
              << "original_feasible=" << pf_originalFeasible
              << " selector_accepted=" << pf_selectedAccepted
              << " selected_feasible=" << pf_selectedFeasible
              << " selected_x=" << pf_selected[0]
              << " selected_y=" << pf_selected[1]
              << " selected_objective=" << (-pf_selected[0])
              << " residual=" << pf_residual
              << " tolerance=" << pf_tolerance << '\n';
    pf_algo.pf_vars = {&pf_xExact, &pf_xHigh, &pf_xLow, &pf_y};
    const bool pf_neighborAccepted = pf_app.checkExactIncumbent(pf_candidate, 2, pf_value, pf_selected, pf_detail);
    const bool pf_neighborFeasible = pf_app.strictPoint(pf_selected.data(), 2, pf_residual, pf_tolerance, pf_where);
    std::cout << "neighbor_accepted=" << pf_neighborAccepted
              << " neighbor_feasible=" << pf_neighborFeasible
              << " neighbor_x=" << pf_selected[0]
              << " neighbor_y=" << pf_selected[1]
              << " neighbor_objective=" << pf_value << '\n';
    if (!pf_originalFeasible || pf_selectedAccepted || !pf_neighborAccepted || !pf_neighborFeasible
        || pf_selected != std::vector<double>({0.5, 0.5}) || pf_value != -0.5)
    {
        std::cerr << "FAIL selected_point_feasibility\n";
        return 1;
    }
    std::cout << "PASS selected_point_feasibility\n";
    return 0;
}
'''


def pf_main_run():
    pf_parser = argparse.ArgumentParser()
    pf_parser.add_argument("source_tree", type=pathlib.Path)
    pf_args = pf_parser.parse_args()
    pf_source = (pf_args.source_tree / "pf_DecompApp.cpp").read_text()
    pf_selector = pf_function(pf_source, "checkExactIncumbent")
    pf_strict = pf_function(pf_source, "strictPoint")
    # the product's own reader of a set's integer marks (pf_IntegerMark.h), over the stand-in set
    pf_mark_header = (pf_args.source_tree / "pf_IntegerMark.h").read_text()
    pf_mark_begin = pf_mark_header.index("inline const char* pf_IntegerMarkOf(")
    pf_mark = pf_mark_header[pf_mark_begin:pf_mark_header.index("\n}\n", pf_mark_begin) + 3]
    with tempfile.TemporaryDirectory(prefix="pf_exact_selection_") as pf_directory:
        pf_cpp = pathlib.Path(pf_directory) / "pf_selector.cpp"
        pf_binary = pathlib.Path(pf_directory) / "pf_selector"
        # the headers the strict check reads a row with: its outward enclosure and the side a value is beyond
        pf_headers = '#include <limits>\n#include "%s"\n#include "%s"\n#include "%s"\n' % (
            pf_args.source_tree.resolve() / "pf_RowActivity.h", pf_args.source_tree.resolve() / "pf_PointRules.h",
            pf_args.source_tree.resolve() / "pf_RowCheck.h")
        pf_cpp.write_text(pf_headers + pf_preamble + pf_mark + "\n" + pf_strict + "\n" + pf_selector + "\n" + pf_main)
        subprocess.run(["g++", "-std=c++17", "-Wall", "-Wextra", "-pedantic", str(pf_cpp), "-o", str(pf_binary)], check=True)
        return subprocess.run([str(pf_binary)], check=False).returncode


if __name__ == "__main__":
    raise SystemExit(pf_main_run())