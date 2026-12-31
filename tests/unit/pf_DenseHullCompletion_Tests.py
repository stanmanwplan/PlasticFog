#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_DenseHullCompletion_Tests.py -- a dense-interface hull check constrains the incoming coordinates only and never forces
# an unnamed private coordinate to zero: the hull functions, compiled from the product's source.
#   pf_DenseHullCompletion_Tests.py <source root>
"""Exercise the production hull matrices on an exact two-point convex combination."""
import pathlib
import re
import subprocess
import sys
import tempfile

pf_root = pathlib.Path(sys.argv[1]).resolve()
pf_app = (pf_root / "pf_DecompApp.cpp").read_text()


def pf_body(pf_text, pf_marker):
    pf_start = pf_text.index(pf_marker)
    pf_open = pf_text.index("{", pf_start)
    pf_depth = 1
    pf_end = pf_open + 1
    while pf_depth:
        pf_depth += (pf_text[pf_end] == "{") - (pf_text[pf_end] == "}")
        pf_end += 1
    return pf_text[pf_start:pf_end]


pf_candidate = pf_body(pf_app, "pf_ConfirmVerdict pf_DecompApp::candidateConfirmCheck(")
pf_start = pf_candidate.index("        std::map<int, int> rowOf;")
pf_stop = pf_candidate.index("        OsiClpSolverInterface si;", pf_start)
pf_hull = pf_candidate[pf_start:pf_stop]
pf_minimum = pf_body(pf_app, "static bool pfLedgerMinDeviation(")
pf_start = pf_minimum.index("    std::map<int, int> rowOf;")
pf_stop = pf_minimum.index("    OsiClpSolverInterface si;", pf_start)
pf_least = pf_minimum[pf_start:pf_stop]


# Local names are relabeled consistently; expressions and control flow are unchanged.
pf_names = {'full': 'pf_full', 'reply': 'pf_reply', 'CoinPackedVector': 'pf_PackedVector', 'CoinPackedMatrix': 'pf_PackedMatrix', 'insert': 'pf_insert', 'setDimensions': 'pf_setDimensions', 'appendCol': 'pf_appendColumn', 'part': 'pf_part', 'densePart': 'pf_densePart', 'tol': 'pf_tolerance', 'eligible': 'pf_eligible', 'entries': 'pf_entries', 'rowOf': 'pf_rowOf', 'e': 'pf_term', 'r': 'pf_rowIndex', 'entry': 'pf_entry', 'nRows': 'pf_rowCount', 'nMu': 'pf_weightCount', 'rowL': 'pf_rowLower', 'rowU': 'pf_rowUpper', 'rc': 'pf_coordinateRow', 'pv': 'pf_partValue', 'p': 'pf_target', 'matrix': 'pf_matrix', 'column': 'pf_column', 'colL': 'pf_columnLower', 'colU': 'pf_columnUpper', 'obj': 'pf_objective', 'nC': 'pf_coordinateCount', 'inf': 'pf_infinity', 'tcol': 'pf_deviationColumn', 'c': 'pf_coordinateIndex'}
pf_cpp_token = re.compile('"(?:\\\\.|[^"\\\\])*"|\\\'(?:\\\\.|[^\\\'\\\\])*\\\'|//[^\\n]*|/\\*[\\s\\S]*?\\*/|\\b[A-Za-z_]\\w*\\b')
def pf_relabel(pf_text):
    return pf_cpp_token.sub(lambda pf_match: pf_names.get(pf_match.group(0), pf_match.group(0)), pf_text)
pf_hull = pf_relabel(pf_hull)
pf_least = pf_relabel(pf_least)

pf_program = r'''
#include <algorithm>
#include <cmath>
#include <iostream>
#include <map>
#include <stdexcept>
#include <utility>
#include <vector>
struct pf_LedgerEntry { std::vector<std::pair<int,double>> pf_full, pf_reply; };
struct pf_PackedVector {
    std::map<int,double> pf_values;
    void pf_insert(int pf_row, double pf_value) {
        if (!pf_values.emplace(pf_row,pf_value).second) throw std::runtime_error("duplicate row");
    }
};
struct pf_PackedMatrix {
    int pf_rows = 0;
    std::vector<pf_PackedVector> pf_columns;
    pf_PackedMatrix(bool,int,int) {}
    void pf_setDimensions(int pf_value,int) { pf_rows = pf_value; }
    void pf_appendColumn(const pf_PackedVector& pf_column) { pf_columns.push_back(pf_column); }
};
double pf_violation(const pf_PackedMatrix& pf_matrix, const std::vector<double>& pf_lower,
                    const std::vector<double>& pf_upper) {
    std::vector<double> pf_activity(static_cast<std::size_t>(pf_matrix.pf_rows),0);
    for (std::size_t pf_j=0; pf_j<2; ++pf_j)
        for (const auto& pf_entry : pf_matrix.pf_columns[pf_j].pf_values)
            pf_activity[static_cast<std::size_t>(pf_entry.first)] += .5*pf_entry.second;
    double pf_worst = 0;
    for (std::size_t pf_i=0; pf_i<pf_activity.size(); ++pf_i) {
        pf_worst = std::max(pf_worst,pf_lower[pf_i]-pf_activity[pf_i]);
        pf_worst = std::max(pf_worst,pf_activity[pf_i]-pf_upper[pf_i]);
    }
    return pf_worst;
}
std::pair<int,double> pf_hull(const std::map<int,double>& pf_part, bool pf_densePart) {
    const double pf_tolerance=1e-9;
    pf_LedgerEntry pf_a, pf_b;
    pf_a.pf_full=pf_a.pf_reply={{1,1}};
    pf_b.pf_full=pf_b.pf_reply={{0,2},{1,1}};
    std::vector<const pf_LedgerEntry*> pf_eligible{&pf_a,&pf_b};
''' + pf_hull + r'''
    return {pf_rowCount,pf_violation(pf_matrix,pf_rowLower,pf_rowUpper)};
}
std::pair<int,double> pf_least(const std::map<int,double>& pf_part, bool pf_DensePart) {
    pf_LedgerEntry pf_a, pf_b;
    pf_a.pf_full=pf_a.pf_reply={{1,1}};
    pf_b.pf_full=pf_b.pf_reply={{0,2},{1,1}};
    std::vector<const pf_LedgerEntry*> pf_entries{&pf_a,&pf_b};
''' + pf_least + r'''
    return {pf_rowCount,pf_violation(pf_matrix,pf_rowLower,pf_rowUpper)};
}
int main() {
    const auto pf_dense=pf_hull({{0,1}},true);
    const auto pf_dense_least=pf_least({{0,1}},true);
    const auto pf_neighbor=pf_hull({{0,1},{1,1}},true);
    const auto pf_sparse=pf_hull({{0,1}},false);
    const auto pf_explicit_zero=pf_hull({{0,1},{1,0}},true);
    std::cout << "dense_rows=" << pf_dense.first << " dense_violation=" << pf_dense.second
        << " least_rows=" << pf_dense_least.first << " least_t0_violation=" << pf_dense_least.second
        << " neighbor_violation=" << pf_neighbor.second
        << " sparse_violation=" << pf_sparse.second
        << " explicit_zero_violation=" << pf_explicit_zero.second << '\n';
    return (pf_dense.first==2 && pf_dense.second==0 && pf_dense_least.first==3
            && pf_dense_least.second==0 && pf_neighbor.second==0
            && pf_sparse.second>.9 && pf_explicit_zero.second>.9) ? 0 : 1;
}
'''
with tempfile.TemporaryDirectory(prefix="pf_witness_hull_") as pf_tmp:
    pf_source = pathlib.Path(pf_tmp) / "pf_probe.cpp"
    pf_binary = pathlib.Path(pf_tmp) / "pf_probe"
    pf_source.write_text(pf_program)
    subprocess.run(["c++", "-std=c++17", "-O0", str(pf_source), "-o", str(pf_binary)], check=True)
    sys.exit(subprocess.run([str(pf_binary)]).returncode)