#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_SliceValidationRows_Tests.py -- the oracle's slice validation judges a block's rows at the point in hand as every
# point check judges a row (pf_RowCheck.h), for a gathered block (the fused model's rows of the block) and for a block
# whose local copy is its model. The two loops are compiled as pf_DecompApp.cpp has them, between the comments that
# open and close them, over stand-ins of the types they read. The cancellation witness 2^54 x0 + x1 - 2^54 x2 = 0 at
# (1, 1, 1) has the exact activity 1: the slice is refused with that row named. The blurred balance row
# 2^54 x0 - x1 - 2^54 x2 >= 0 at (1, 5e-10, 1) has the exact activity -5e-10, inside the slice tolerance: the slice is
# validated. A row missed by 1 in plain sight is refused in both forms.
#   pf_SliceValidationRows_Tests.py <source root> [c++]
import pathlib
import subprocess
import sys
import tempfile

pf_root = pathlib.Path(sys.argv[1])
pf_compiler = sys.argv[2] if len(sys.argv) > 2 else 'c++'
pf_app = (pf_root / 'pf_DecompApp.cpp').read_text()
pf_open = "        // the block's LOCAL rows\n"
pf_close = "        // the block's column bounds\n"
if pf_app.count(pf_open) != 1 or pf_app.count(pf_close) != 1:
    sys.exit("the slice validation's rows are not where the comments that open and close them say")
pf_loops = pf_app[pf_app.index(pf_open):pf_app.index(pf_close)]

pf_rules = (pf_root / 'pf_PointRules.h').read_text()
pf_at = pf_rules.index('inline double pf_PointDistanceOutside(')
pf_distance = pf_rules[pf_at:pf_rules.index('\n}\n', pf_at) + 3]

pf_source = r'''
#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#include <map>
#include <sstream>
#include <string>
#include <utility>
#include <vector>
#if defined(__SSE__)
#include <xmmintrin.h>
#endif
struct CoinShallowPackedVector {
    std::vector<int> pf_indices;
    std::vector<double> pf_values;
    int getNumElements() const { return static_cast<int>(pf_values.size()); }
    const double* getElements() const { return pf_values.data(); }
    const int* getIndices() const { return pf_indices.data(); }
};
struct pf_TestMatrix {
    std::vector<std::vector<double>> pf_rows;
    int getNumRows() const { return static_cast<int>(pf_rows.size()); }
    bool isColOrdered() const { return false; }
    void reverseOrderedCopyOf(const pf_TestMatrix& pf_other) { *this = pf_other; }
    CoinShallowPackedVector getVector(int pf_row) const {
        CoinShallowPackedVector pf_out;
        pf_out.pf_values = pf_rows.at(static_cast<std::size_t>(pf_row));
        for (std::size_t pf_j = 0; pf_j < pf_out.pf_values.size(); ++pf_j) pf_out.pf_indices.push_back(static_cast<int>(pf_j));
        return pf_out;
    }
};
using CoinPackedMatrix = pf_TestMatrix;
// The fused model: its rows, sides and column bounds, and its row activity as an LP engine reports it -- each row's
// terms added in order in double, the sum the slice validation is not to read.
struct OsiSolverInterface {
    pf_TestMatrix pf_matrix;
    std::vector<double> pf_lower, pf_upper, pf_colLower, pf_colUpper, pf_activity;
    int getNumRows() const { return pf_matrix.getNumRows(); }
    const pf_TestMatrix* getMatrixByRow() const { return &pf_matrix; }
    const double* getRowLower() const { return pf_lower.data(); }
    const double* getRowUpper() const { return pf_upper.data(); }
    const double* getColLower() const { return pf_colLower.data(); }
    const double* getColUpper() const { return pf_colUpper.data(); }
    const double* getRowActivity() const { return pf_activity.data(); }
};
struct DecompConstraintSet {
    CoinPackedMatrix* M = nullptr;
    std::vector<double> rowLB, rowUB;
    std::vector<std::string> pf_names;
    std::vector<int> m_sparseToOrig;
    bool isSparse() const { return false; }
    const std::vector<std::string>& getRowNames() const { return pf_names; }
};
struct DecompModel {
    DecompConstraintSet* pf_set = nullptr;
    DecompConstraintSet* getModel() const { return pf_set; }
};
struct pf_Gathered { std::map<int, std::pair<int, int>> fusedRowsOfBlock; };
'''
for pf_name in ('pf_RowActivity.h', 'pf_ExactSum.h', 'pf_RowCheck.h'):
    pf_header = pf_root / pf_name
    pf_source += '\n' + '\n'.join(pf_line for pf_line in pf_header.read_text().splitlines()
                                   if not pf_line.startswith('#include "')) + '\n'
pf_source += pf_distance + '\n'
pf_source += r'''
// The slice validation's rows for block 0 at the point x, as pf_DecompApp.cpp has them; the worst row's violation.
double pf_SliceRows(bool gatheredBlock, OsiSolverInterface* si, const double* x, double tol,
                    std::map<int, DecompModel>& m_modelRelax, pf_Gathered* m_Gathered_ptr, std::string& pf_worst)
{
    const int whichBlock = 0;
    const int nFused = 0;
    const std::vector<int> extraOwn;
    const bool mipHavePoint = false;
    const std::vector<double> mipRowAct;
    const std::vector<double> m_EngineAct;
    (void)mipHavePoint; (void)mipRowAct; (void)m_EngineAct; (void)nFused;
''' + pf_loops + r'''
    pf_worst = worst;
    return worstViolation;
}

int main() {
    int pf_failures = 0;
    const double pf_tol = 1e-7;
    const auto pf_case = [&](const char* pf_name, const std::vector<double>& pf_row, const std::vector<double>& pf_x,
                             double pf_lb, double pf_ub, bool pf_refused) {
        for (const bool pf_gathered : { true, false }) {
            OsiSolverInterface pf_model;
            pf_model.pf_matrix.pf_rows = { pf_row };
            pf_model.pf_lower = { pf_lb };
            pf_model.pf_upper = { pf_ub };
            double pf_sum = 0.0;
            for (std::size_t pf_j = 0; pf_j < pf_row.size(); ++pf_j) pf_sum += pf_row[pf_j] * pf_x[pf_j];
            pf_model.pf_activity = { pf_sum };
            CoinPackedMatrix pf_local;
            pf_local.pf_rows = { pf_row };
            DecompConstraintSet pf_set;
            pf_set.M = &pf_local;
            pf_set.rowLB = { pf_lb };
            pf_set.rowUB = { pf_ub };
            pf_set.pf_names = { "local_row" };
            std::map<int, DecompModel> pf_relax;
            pf_relax[0].pf_set = &pf_set;
            pf_Gathered pf_gatheredRows;
            pf_gatheredRows.fusedRowsOfBlock[0] = std::make_pair(0, 1);
            std::string pf_worst;
            const double pf_violation = pf_SliceRows(pf_gathered, &pf_model, pf_x.data(), pf_tol, pf_relax, &pf_gatheredRows, pf_worst);
            const bool pf_wasRefused = pf_violation > 0.0;
            const std::string pf_named = pf_gathered ? "gathered_row:0" : "local_row";
            std::cout << pf_name << (pf_gathered ? " gathered" : " local") << ": violation=" << pf_violation
                      << " worst=" << pf_worst << '\n';
            if (pf_wasRefused != pf_refused) ++pf_failures;
            if (pf_refused && pf_worst != pf_named) ++pf_failures;
        }
    };
    pf_case("cancellation_witness", { 0x1p54, 1.0, -0x1p54 }, { 1.0, 1.0, 1.0 }, 0.0, 0.0, true);
    pf_case("blurred_balance_row", { 0x1p54, -1.0, -0x1p54 }, { 1.0, 5e-10, 1.0 }, 0.0, 1e30, false);
    pf_case("missed_in_plain_sight", { 1.0, 0.0, 0.0 }, { 1.0, 0.0, 0.0 }, 2.0, 1e30, true);
    std::cout << (pf_failures ? "FAILED" : "passed") << '\n';
    return pf_failures ? 1 : 0;
}
'''
with tempfile.TemporaryDirectory() as pf_temp:
    pf_dir = pathlib.Path(pf_temp)
    (pf_dir / 'probe.cpp').write_text(pf_source)
    subprocess.run([pf_compiler, '-std=c++17', '-O0', str(pf_dir / 'probe.cpp'), '-o', str(pf_dir / 'probe')], check=True)
    sys.exit(subprocess.run([str(pf_dir / 'probe')]).returncode)
