#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_GatherRefusesAnUnownedNameMatch_Tests.py -- the gathered subtree model fuses a child column with a parent
# coordinate only where ownership says they are one variable: a same-named descendant-private column is refused
# (why=column_identity_ambiguous), a second child column onto one parent coordinate is refused, a genuinely shared
# column keeps its tighter bound, and an @@ObjOffset held at one equal value is shared once. pf_DecompApp's assembly, compiled.
#   CXX=<c++> pf_GatherRefusesAnUnownedNameMatch_Tests.py <source root>
import argparse
import os
from pathlib import Path
import shlex
import subprocess
import tempfile


def pf_extract(pf_text, pf_signature):
    pf_begin = pf_text.index(pf_signature)
    assert pf_text.count(pf_signature) == 1, pf_signature
    pf_pos = pf_text.index('{', pf_begin)
    pf_depth = 0
    pf_quote = None
    pf_line = False
    pf_block = False
    while pf_pos < len(pf_text):
        pf_char = pf_text[pf_pos]
        pf_pair = pf_text[pf_pos:pf_pos + 2]
        if pf_line:
            pf_line = pf_char != '\n'
        elif pf_block:
            if pf_pair == '*/':
                pf_block = False
                pf_pos += 1
        elif pf_quote:
            if pf_char == '\\':
                pf_pos += 1
            elif pf_char == pf_quote:
                pf_quote = None
        elif pf_pair == '//':
            pf_line = True
            pf_pos += 1
        elif pf_pair == '/*':
            pf_block = True
            pf_pos += 1
        elif pf_char in ('"', "'"):
            pf_quote = pf_char
        elif pf_char == '{':
            pf_depth += 1
        elif pf_char == '}':
            pf_depth -= 1
            if pf_depth == 0:
                return pf_text[pf_begin:pf_pos + 1]
        pf_pos += 1
    raise ValueError(pf_signature)


pf_prefix = r'''
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

struct pf_Vector {
    std::vector<int> pf_index;
    std::vector<double> pf_value;
    int getNumElements() const { return static_cast<int>(pf_index.size()); }
    const int* getIndices() const { return pf_index.data(); }
    const double* getElements() const { return pf_value.data(); }
};
using CoinShallowPackedVector = pf_Vector;
struct pf_Matrix {
    std::vector<pf_Vector> pf_rows;
    bool isColOrdered() const { return false; }
    void reverseOrderedCopyOf(const pf_Matrix& pf_other) { *this = pf_other; }
    int getNumRows() const { return static_cast<int>(pf_rows.size()); }
    pf_Vector getVector(int pf_row) const { return pf_rows.at(pf_row); }
};
using CoinPackedMatrix = pf_Matrix;
struct pf_ConstraintSet {
    CoinPackedMatrix* M = nullptr;
    std::vector<double> colLB, colUB, rowLB, rowUB;
    std::vector<int> m_sparseToOrig;
    std::vector<char> integerMark;
    std::vector<std::string> pf_columns, pf_rows;
    int getNumCols() const { return static_cast<int>(colLB.size()); }
    const char* getIntegerMark() const { return integerMark.empty() ? nullptr : integerMark.data(); }
    const std::vector<std::string>& getColNames() const { return pf_columns; }
    const std::vector<std::string>& getRowNames() const { return pf_rows; }
    bool isSparse() const { return false; }
};
using DecompConstraintSet = pf_ConstraintSet;
struct pf_Model {
    DecompConstraintSet* pf_model = nullptr;
    DecompConstraintSet* getModel() const { return pf_model; }
};
using DecompModel = pf_Model;
namespace pfDecomp_ns { struct IdxAndFn { int idx = -1; std::string fn; }; }
bool pf_OracleIntegerSeeded() { return false; }
bool pf_ContractGatherMarks() { return true; }
'''

pf_class = r'''
class pf_DecompApp {
public:
    DecompModel m_modelCore;
    std::map<int, DecompModel> m_modelRelax;
    std::unordered_map<int, std::vector<pfDecomp_ns::IdxAndFn>> m_RedCostX_idx;
    std::unordered_map<std::string, int> m_fn_2_col;
    pf_GatheredModels* m_Gathered_ptr = nullptr;
    unsigned long long m_RmpServiceId = 10ULL;
    const double* m_objective = nullptr;
    std::vector<std::string> columnFullNames();
    pf_GatheredModel modelOfRelaxCopy(int);
    bool assembleSubtreeModel(pf_GatheredModel&, std::string&,
        std::map<int, std::pair<int, int>>*, std::map<int, std::vector<int>>*);
};
'''

pf_tests = r'''
static int pf_failures = 0;
void pf_expect(bool pf_ok, const std::string& pf_name) {
    if (!pf_ok) { std::cerr << "FAIL " << pf_name << '\n'; ++pf_failures; }
}
struct pf_Case {
    CoinPackedMatrix pf_matrix;
    DecompConstraintSet pf_core;
    pf_GatheredModels pf_gathered;
    std::vector<double> pf_cost;
    pf_DecompApp pf_app;
    pf_Case(const std::vector<std::string>& pf_names,
            const std::vector<double>& pf_lower, const std::vector<double>& pf_upper,
            const std::vector<double>& pf_objective) : pf_cost(pf_objective) {
        pf_core.M = &pf_matrix;
        pf_core.colLB = pf_lower; pf_core.colUB = pf_upper;
        pf_core.pf_columns = pf_names;
        pf_core.integerMark.assign(pf_names.size(), 'C');
        pf_app.m_modelCore.pf_model = &pf_core;
        pf_app.m_Gathered_ptr = &pf_gathered;
        pf_app.m_objective = pf_cost.data();
        for (std::size_t pf_j = 0; pf_j < pf_names.size(); ++pf_j)
            pf_app.m_fn_2_col[pf_names[pf_j]] = static_cast<int>(pf_j);
    }
    void pf_row(const std::string& pf_name, std::vector<int> pf_indices,
                std::vector<double> pf_values, double pf_lower, double pf_upper) {
        pf_matrix.pf_rows.push_back({pf_indices, pf_values});
        pf_core.pf_rows.push_back(pf_name);
        pf_core.rowLB.push_back(pf_lower); pf_core.rowUB.push_back(pf_upper);
    }
    void pf_own(int pf_block, int pf_index) {
        pf_app.m_RedCostX_idx[pf_block].push_back({pf_index, pf_core.pf_columns.at(pf_index)});
    }
};
pf_GatheredModel pf_child(const std::vector<std::string>& pf_names,
                             const std::vector<double>& pf_lower,
                             const std::vector<double>& pf_upper,
                             const std::string& pf_row_name, double pf_rhs) {
    pf_GatheredModel pf_model;
    pf_model.colNames = pf_names; pf_model.colLB = pf_lower; pf_model.colUB = pf_upper;
    pf_model.colObj.assign(pf_names.size(), 0.0);
    pf_model.colInt.assign(pf_names.size(), 0);
    pf_model.rows = {{{0, 1.0}, {1, 1.0}}};
    pf_model.rowNames = {pf_row_name}; pf_model.rowLB = {pf_rhs}; pf_model.rowUB = {1.0e30};
    return pf_model;
}
double pf_objective(const pf_GatheredModel& pf_model, const std::vector<double>& pf_x) {
    double pf_value = 0.0;
    for (std::size_t pf_j = 0; pf_j < pf_model.colObj.size(); ++pf_j)
        pf_value += pf_model.colObj[pf_j] * pf_x.at(pf_j);
    return pf_value;
}
double pf_activity(const pf_GatheredModel& pf_model, const std::string& pf_row,
                   const std::vector<double>& pf_x) {
    for (std::size_t pf_r = 0; pf_r < pf_model.rows.size(); ++pf_r) {
        if (pf_model.rowNames[pf_r] != pf_row) continue;
        double pf_value = 0.0;
        for (const auto& pf_term : pf_model.rows[pf_r]) pf_value += pf_term.second * pf_x.at(pf_term.first);
        return pf_value;
    }
    pf_expect(false, "row_missing:" + pf_row);
    return -1.0e30;
}
void pf_collision() {
    pf_Case pf_case({"x", "p", "@@ObjOffset"}, {0, 0, 1}, {4, 4, 1}, {1, 1, 7});
    pf_case.pf_row("ROOT", {0}, {1}, 1, 1.0e30); pf_case.pf_own(20, 0);
    pf_case.pf_gathered.byBlock[20] = pf_child({"x", "p"}, {0, 2}, {4, 2}, "CHILD", 3);
    pf_GatheredModel pf_out; std::string pf_why;
    const bool pf_assembled = pf_case.pf_app.assembleSubtreeModel(pf_out, pf_why, nullptr, nullptr);
    std::cout << "collision assembled=" << pf_assembled << " why=" << pf_why;
    if (pf_assembled) std::cout << " merged_objective=" << pf_objective(pf_out, {1, 2, 1});
    std::cout << " original_optimum=8\n";
    pf_expect(!pf_assembled && pf_why == "column_identity_ambiguous:block20:p" && pf_out.colNames.empty(),
              "unowned_parent_collision_must_refuse");
}
void pf_duplicate_shared() {
    pf_Case pf_case({"x"}, {0}, {4}, {1}); pf_case.pf_own(20, 0);
    pf_case.pf_gathered.byBlock[20] = pf_child({"x", "x"}, {0, 0}, {4, 4}, "CHILD", 3);
    pf_GatheredModel pf_out; std::string pf_why;
    const bool pf_assembled = pf_case.pf_app.assembleSubtreeModel(pf_out, pf_why, nullptr, nullptr);
    pf_expect(!pf_assembled && pf_why == "column_identity_ambiguous:block20:x" && pf_out.colNames.empty(),
              "repeated_shared_column_must_refuse");
}
void pf_owned_bounds() {
    pf_Case pf_case({"x", "@@ObjOffset"}, {0, 1}, {4, 1}, {1, 7}); pf_case.pf_own(20, 0);
    pf_GatheredModel pf_child_model = pf_child({"x", "@@ObjOffset"}, {2, 1}, {3, 1}, "CHILD", 3);
    pf_child_model.colInt[0] = 1; pf_child_model.colObj[1] = 7;
    pf_case.pf_gathered.byBlock[20] = pf_child_model;
    pf_GatheredModel pf_out; std::string pf_why;
    const bool pf_assembled = pf_case.pf_app.assembleSubtreeModel(pf_out, pf_why, nullptr, nullptr);
    pf_expect(pf_assembled && pf_out.colNames.size() == 2, "owned_and_fixed_columns_assemble");
    if (!pf_assembled || pf_out.colNames.size() != 2) return;
    pf_expect(pf_out.colLB[0] == 2 && pf_out.colUB[0] == 3 && pf_out.colInt[0] == 1,
              "shared_tighter_bounds_and_integrality");
    pf_expect(pf_objective(pf_out, {2, 1}) == 9, "fixed_objective_constant_counted_once");
    pf_case.pf_gathered.byBlock[20].colLB[1] = 2;
    pf_case.pf_gathered.byBlock[20].colUB[1] = 2;
    pf_why.clear();
    pf_expect(!pf_case.pf_app.assembleSubtreeModel(pf_out, pf_why, nullptr, nullptr)
              && pf_why == "column_identity_ambiguous:block20:@@ObjOffset", "different_fixed_values_refused");
}
void pf_siblings(bool pf_swap, double pf_constant) {
    pf_Case pf_case({"x", "y", "@@ObjOffset"}, {0, 0, 1}, {4, 4, 1}, {1, 1, pf_constant});
    pf_case.pf_row("ROOT", {0, 1}, {1, 1}, 4, 1.0e30);
    const int pf_north = pf_swap ? 30 : 20, pf_south = pf_swap ? 20 : 30;
    pf_case.pf_own(pf_south, 1); pf_case.pf_own(pf_north, 0);
    pf_case.pf_gathered.byBlock[pf_south] = pf_child({"y", "q", "@@ObjOffset"}, {0, 2, 1}, {4, 2, 1}, "SOUTH", 4);
    pf_case.pf_gathered.byBlock[pf_north] = pf_child({"x", "q", "@@ObjOffset"}, {0, 1, 1}, {4, 1, 1}, "NORTH", 3);
    pf_GatheredModel pf_out; std::string pf_why;
    std::map<int, std::pair<int, int>> pf_rows;
    std::map<int, std::vector<int>> pf_extra;
    const bool pf_assembled = pf_case.pf_app.assembleSubtreeModel(pf_out, pf_why, &pf_rows, &pf_extra);
    pf_expect(pf_assembled && pf_out.colNames.size() == 5 && pf_extra[pf_north].size() == 1
              && pf_extra[pf_south].size() == 1, "sibling_private_names_remain_distinct");
    if (!pf_assembled || pf_out.colNames.size() != 5 || pf_extra[pf_north].size() != 1 || pf_extra[pf_south].size() != 1) return;
    const int pf_north_index = pf_extra[pf_north][0], pf_south_index = pf_extra[pf_south][0];
    pf_expect(pf_north_index != pf_south_index && pf_out.colLB[pf_north_index] == 1
              && pf_out.colLB[pf_south_index] == 2, "sibling_private_bounds_keep_ownership");
    std::vector<double> pf_x{2, 2, 1, 0, 0}; pf_x[pf_north_index] = 1; pf_x[pf_south_index] = 2;
    pf_expect(pf_activity(pf_out, "ROOT", pf_x) == 4 && pf_activity(pf_out, "NORTH", pf_x) == 3
              && pf_activity(pf_out, "SOUTH", pf_x) == 4, "permuted_named_row_activities");
    pf_expect(pf_objective(pf_out, pf_x) == 4 + pf_constant, "permuted_objective_and_constant");
    std::cout << "siblings swap=" << pf_swap << " columns=" << pf_out.colNames.size()
              << " objective=" << pf_objective(pf_out, pf_x) << '\n';
}
int main() {
    pf_collision(); pf_duplicate_shared(); pf_owned_bounds();
    pf_siblings(false, 7); pf_siblings(true, 7); pf_siblings(false, 14); pf_siblings(true, 14);
    std::cout << "gather_identity failures=" << pf_failures << '\n';
    return pf_failures == 0 ? 0 : 1;
}
'''

pf_parser = argparse.ArgumentParser()
pf_parser.add_argument('source_root', type=Path)
pf_args = pf_parser.parse_args()
pf_source = (pf_args.source_root / 'pf_DecompApp.cpp').read_text()
pf_header = (pf_args.source_root / 'pf_SubtreeModel.h').read_text()
pf_cpp = pf_prefix
for pf_signature in ('struct pf_GatheredModel\n', 'struct pf_GatheredModels\n'):
    pf_cpp += pf_extract(pf_header, pf_signature) + ';\n'
pf_cpp += pf_class
# the product's own reader of a set's integer marks (pf_IntegerMark.h), over the stand-in set
pf_mark_header = (pf_args.source_root / 'pf_IntegerMark.h').read_text()
pf_mark_begin = pf_mark_header.index('inline const char* pf_IntegerMarkOf(')
pf_cpp += pf_mark_header[pf_mark_begin:pf_mark_header.index('\n}\n', pf_mark_begin) + 3] + '\n'
for pf_signature in ('std::vector<std::string> pf_DecompApp::columnFullNames()',
                     'pf_GatheredModel pf_DecompApp::modelOfRelaxCopy(int whichBlock)',
                     'bool pf_DecompApp::assembleSubtreeModel(pf_GatheredModel& out, std::string& why,'):
    pf_cpp += pf_extract(pf_source, pf_signature) + '\n'
pf_cpp += pf_tests
with tempfile.TemporaryDirectory(prefix='pf_gather_identity_') as pf_directory:
    pf_path = Path(pf_directory)
    (pf_path / 'pf_gather.cpp').write_text(pf_cpp)
    pf_compiler = shlex.split(os.environ.get('CXX', 'c++'))
    subprocess.run(pf_compiler + ['-std=c++17', '-O0', '-Wall', '-Wextra',
                                 str(pf_path / 'pf_gather.cpp'), '-o', str(pf_path / 'pf_gather')], check=True)
    pf_completed = subprocess.run([str(pf_path / 'pf_gather')], check=False)
    raise SystemExit(pf_completed.returncode)