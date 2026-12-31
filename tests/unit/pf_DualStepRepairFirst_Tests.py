#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_DualStepRepairFirst_Tests.py -- the oracle's dual step repairs a master-only column's reduced cost toward an
# infinite side first, and takes what the repair leaves into the bound at the column's implied bound: the bound the
# node's fused LP leaves the column on that side, from the node's own rows and column bounds where they give it, else
# from the children's rows as the node holds them. A residual is never counted as zero; the step is withheld, naming
# the column, only where no finite bound is implied. The step's record counts its terms in three classes -- a column's
# own bound, a bound from the node's own rows, a bound that used a child's rows (the child named) -- and the terms
# withheld with their reasons.
#
# pf_DecompApp::dualStepPrepare is compiled from the product's source with stand-ins, and pf_ImpliedBounds.h is the
# product's own. Every case's expected values are derived beside it. In short: the free column's residual -2^-48 at the
# dual 29/7 on the row 7 y + x1 = 7 x 2^47 takes its term at the implied bound 2^47 + 2^-4 and the bound is 0, the
# optimum; an exact zero, a finite upper side and a residual the repair zeroes keep the bound 0; the same residual on
# 7 x0 + x1 = 7 gives the bound 0, not the 3.55e-15 above the optimum a zeroed residual left; a residual 2^-20 enters at
# the implied bound -1 - 2^-50 (the bound -2^-20 - 2^-70, below the optimum 0); at a node whose child is an
# integer block the bound is the node's optimum 0 where a zeroed residual left 0.5 above it; a column only a child's
# row bounds takes its term there with the child named; a column nothing bounds withholds the step.
#   pf_DualStepRepairFirst_Tests.py --source <pf_DecompApp.cpp> [--compiler <c++>] [--include <directory>]
import argparse
import pathlib
import re
import subprocess
import sys
import tempfile

pf_parser = argparse.ArgumentParser()
pf_parser.add_argument("--source", required=True)
pf_parser.add_argument("--compiler", default="c++")
pf_parser.add_argument("--include", default=str(pathlib.Path(__file__).resolve().parents[2]))
pf_args = pf_parser.parse_args()
pf_text = pathlib.Path(pf_args.source).read_text()
pf_signature = "void pf_DecompApp::dualStepPrepare(OsiSolverInterface* si, const DecompConstraintSet* core, int nCols, const double* x,"
if pf_text.count(pf_signature) != 1:
    raise SystemExit("expected one dualStepPrepare definition")
pf_begin = pf_text.index(pf_signature)
pf_open = pf_text.index("{", pf_begin)
pf_end = pf_open + 1
pf_depth = 1
while pf_depth:
    if pf_text[pf_end] == "{":
        pf_depth += 1
    elif pf_text[pf_end] == "}":
        pf_depth -= 1
    pf_end += 1
pf_function = pf_text[pf_begin:pf_end]

pf_support = r'''
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>
#include "pf_ImpliedBounds.h"

struct CoinShallowPackedVector
{
    std::vector<int> pf_indices;
    std::vector<double> pf_values;
    int getNumElements() const { return static_cast<int>(pf_indices.size()); }
    const int* getIndices() const { return pf_indices.data(); }
    const double* getElements() const { return pf_values.data(); }
};
struct CoinPackedMatrix
{
    std::vector<CoinShallowPackedVector> pf_columns;
    int pf_rows = 1;
    mutable std::vector<int> pf_starts, pf_lengths, pf_flatIndices;
    mutable std::vector<double> pf_flatValues;
    int getNumRows() const { return pf_rows; }
    int getMajorDim() const { return static_cast<int>(pf_columns.size()); }
    bool isColOrdered() const { return true; }
    void reverseOrderedCopyOf(const CoinPackedMatrix& pf_source) { *this = pf_source; }
    CoinShallowPackedVector getVector(int pf_column) const { return pf_columns.at(pf_column); }
    void pf_flatten() const
    {
        pf_starts.clear(); pf_lengths.clear(); pf_flatIndices.clear(); pf_flatValues.clear();
        for (const CoinShallowPackedVector& pf_column : pf_columns)
        {
            pf_starts.push_back(static_cast<int>(pf_flatIndices.size()));
            pf_lengths.push_back(pf_column.getNumElements());
            pf_flatIndices.insert(pf_flatIndices.end(), pf_column.pf_indices.begin(), pf_column.pf_indices.end());
            pf_flatValues.insert(pf_flatValues.end(), pf_column.pf_values.begin(), pf_column.pf_values.end());
        }
        pf_flatIndices.push_back(0);
        pf_flatValues.push_back(0.0);
    }
    const int* getVectorStarts() const { pf_flatten(); return pf_starts.data(); }
    const int* getVectorLengths() const { pf_flatten(); return pf_lengths.data(); }
    const int* getIndices() const { pf_flatten(); return pf_flatIndices.data(); }
    const double* getElements() const { pf_flatten(); return pf_flatValues.data(); }
    void transposeTimes(const double* pf_y, double* pf_rc) const
    {
        for (std::size_t pf_j = 0; pf_j < pf_columns.size(); ++pf_j)
        {
            pf_rc[pf_j] = 0.0;
            for (std::size_t pf_k = 0; pf_k < pf_columns[pf_j].pf_indices.size(); ++pf_k)
                pf_rc[pf_j] += pf_columns[pf_j].pf_values[pf_k]
                    * pf_y[pf_columns[pf_j].pf_indices[pf_k]];
        }
    }
};
// the fused LP: the node's row first, then the child's rows; its dual on the node's row
struct OsiSolverInterface
{
    double pf_price;
    CoinPackedMatrix pf_fused;
    std::vector<double> pf_rowLower, pf_rowUpper, pf_colLower, pf_colUpper;
    const double* getRowPrice() const { return &pf_price; }
    int getNumRows() const { return pf_fused.pf_columns.empty() ? 1 : pf_fused.pf_rows; }
    int getNumCols() const { return pf_fused.getMajorDim(); }
    const CoinPackedMatrix* getMatrixByCol() const { return &pf_fused; }
    const double* getRowLower() const { return pf_rowLower.data(); }
    const double* getRowUpper() const { return pf_rowUpper.data(); }
    const double* getColLower() const { return pf_colLower.data(); }
    const double* getColUpper() const { return pf_colUpper.data(); }
};
struct DecompConstraintSet
{
    CoinPackedMatrix* M;
    int nBaseRows;
    std::vector<double> rowLB, rowUB, colLB, colUB;
};
namespace pfDecomp_ns { struct IdxAndFn { int idx; }; }
struct pf_OracleCampaignStats
{
    std::string dualSkipped;
    double dualConst = 0.0, lStarFused = 0.0, fusedObjective = 0.0;
};
double pf_OracleDualZero() { return 1.0e-7; }
bool pf_OracleIntegerSeeded() { return true; }
bool pf_ContractModelProbe() { return false; }
class pf_DecompApp
{
public:
    pf_OracleCampaignStats m_OracleStats;
    bool m_DualArmed = false;
    std::vector<double> m_DualU;
    std::set<int> m_DualIntegerBlocks;
    std::map<int, double> m_DualPlanMargin;
    bool m_DualForceNextRound = false, m_DualAfterPending = false;
    bool m_OverridePending = false, m_LastRoundOverride = false;
    bool m_RefuteHave = false;
    double m_RefuteBound = 0.0;
    std::string m_RefuteSource;
    long long m_NodeValidNode = -1;
    double m_NodeValidBest = 0.0;
    const double* m_objective = nullptr;
    std::vector<int> m_modelRelax = {0};
    bool m_EngineInexact = false;
    std::unordered_map<int, std::vector<pfDecomp_ns::IdxAndFn>> m_RedCostX_idx = {{0, {{1}}}};
    unsigned long long m_RmpServiceId = 1;
    std::string m_OracleCampaign = "free_master_only";
    bool m_WindowProbing = false;
    std::vector<double> m_DualRc;
    double m_DualConst = 0.0;
    // the fused LP's row layout: the node's rows, then block 0's
    void fusedLpRowBlocks(int nCoreRows, int totalRows, std::vector<int>& rowBlock) const
    {
        rowBlock.assign(static_cast<std::size_t>(totalRows), 0);
        for (int i = 0; i < nCoreRows && i < totalRows; i++) rowBlock[static_cast<std::size_t>(i)] = -1;
    }
    unsigned long long childServiceOfBlock(int pf_block) const { return 1000ULL + static_cast<unsigned long long>(pf_block); }
    void dualStepPrepare(OsiSolverInterface* si, const DecompConstraintSet* core,
                           int nCols, const double* x, const double* yOverride = nullptr);
};
'''

pf_cases = r'''
// the fused LP of a node: its own one row, then the child's rows (given by column), the columns' bounds the core's
static void pf_Fuse(OsiSolverInterface& pf_solver, const DecompConstraintSet& pf_core,
                    const std::vector<CoinShallowPackedVector>& pf_childRows, int pf_childRowCount,
                    const std::vector<double>& pf_childLower, const std::vector<double>& pf_childUpper)
{
    pf_solver.pf_fused.pf_columns = pf_core.M->pf_columns;
    pf_solver.pf_fused.pf_rows = 1 + pf_childRowCount;
    for (std::size_t pf_j = 0; pf_j < pf_childRows.size() && pf_j < pf_solver.pf_fused.pf_columns.size(); pf_j++)
        for (int pf_k = 0; pf_k < pf_childRows[pf_j].getNumElements(); pf_k++)
        {
            pf_solver.pf_fused.pf_columns[pf_j].pf_indices.push_back(1 + pf_childRows[pf_j].pf_indices[pf_k]);
            pf_solver.pf_fused.pf_columns[pf_j].pf_values.push_back(pf_childRows[pf_j].pf_values[pf_k]);
        }
    pf_solver.pf_rowLower = {pf_core.rowLB[0]};
    pf_solver.pf_rowUpper = {pf_core.rowUB[0]};
    pf_solver.pf_rowLower.insert(pf_solver.pf_rowLower.end(), pf_childLower.begin(), pf_childLower.end());
    pf_solver.pf_rowUpper.insert(pf_solver.pf_rowUpper.end(), pf_childUpper.begin(), pf_childUpper.end());
    pf_solver.pf_colLower = pf_core.colLB;
    pf_solver.pf_colUpper = pf_core.colUB;
}

int main()
{
    std::cout << std::setprecision(17);
    const double pf_scale = std::ldexp(1.0, 47);
    bool pf_all = true;
    const auto pf_number = [](double pf_value) { std::ostringstream pf_out; pf_out << std::setprecision(17) << pf_value; return pf_out.str(); };
    const auto pf_case = [&](const char* pf_name, bool pf_good, const std::string& pf_detail)
    {
        std::cout << "case=" << pf_name << " " << pf_detail << " verdict=" << (pf_good ? "as_derived" : "NOT_AS_DERIVED") << "\n";
        pf_all = pf_all && pf_good;
    };
    CoinPackedMatrix pf_matrix;
    pf_matrix.pf_columns = {{{0}, {7.0}}, {{0}, {1.0}}, {{}, {}}};
    DecompConstraintSet pf_core{&pf_matrix, 1, {7.0 * pf_scale}, {7.0 * pf_scale},
                               {-1.0e100, 0.0, 1.0}, {1.0e100, 1.0, 1.0}};
    const double pf_point[] = {pf_scale, 0.0, 1.0};
    double pf_objective[] = {29.0, 5.0, -29.0 * pf_scale};
    OsiSolverInterface pf_solver{29.0 / 7.0};
    pf_DecompApp pf_app;
    pf_app.m_objective = pf_objective;

    // 1. the free column at 2^47. The row 7 y + x1 = 7 x 2^47, x1 in [0, 1], w = 1; the objective 29 y + 5 x1 - 29 x 2^47 w
    // is least at y = 2^47, x1 = 0: 0. The dual fl(29/7) leaves y the residual d = 29 - 7 fl(29/7) = -2^-48 (no
    // representable dual removes it), toward y's infinite upper side. The node's own row bounds y above: 7 y <= 7 x 2^47
    // less x1's least 0, the end rounded outward to 7 x 2^47 + 2^-3, divided by 7 and rounded outward twice: 2^47 + 2^-4.
    // Its term d x (2^47 + 2^-4) = -0.5 - 2^-52. The bound's constant: pi x 7 x 2^47 = 29 x 2^47 + 0.5, w's term
    // -29 x 2^47, y's term: (29 x 2^47 + 0.5) + ((-0.5 - 2^-52) - 29 x 2^47) = 0 in the bound's arithmetic; x1's least
    // reduced cost over [0, 1] is 0. The bound: 0, the optimum.
    pf_Fuse(pf_solver, pf_core, {}, 0, {}, {});
    pf_app.dualStepPrepare(&pf_solver, &pf_core, 3, pf_point);
    pf_case("free_column_at_2_47", pf_app.m_DualArmed && pf_app.m_DualConst == 0.0,
            "armed=" + std::to_string(pf_app.m_DualArmed) + " bound=" + pf_number(pf_app.m_DualConst) + " expected_armed=1 expected_bound=0");

    // 2. an exact zero residual: cost 28, dual 4, d = 0; the bound 4 x 7 x 2^47 - 28 x 2^47 = 0
    pf_objective[0] = 28.0;
    pf_objective[2] = -28.0 * pf_scale;
    pf_solver.pf_price = 4.0;
    pf_app.dualStepPrepare(&pf_solver, &pf_core, 3, pf_point);
    pf_case("zero_residual", pf_app.m_DualArmed && pf_app.m_DualConst == 0.0,
            "armed=" + std::to_string(pf_app.m_DualArmed) + " bound=" + pf_number(pf_app.m_DualConst) + " expected_armed=1 expected_bound=0");

    // 3. a finite upper side: y <= 2^47, its own bound takes the term d x 2^47 = -0.5; the bound 0 as in case 1
    pf_objective[0] = 29.0;
    pf_objective[2] = -29.0 * pf_scale;
    pf_solver.pf_price = 29.0 / 7.0;
    pf_core.colUB[0] = pf_scale;
    pf_Fuse(pf_solver, pf_core, {}, 0, {}, {});
    pf_app.dualStepPrepare(&pf_solver, &pf_core, 3, pf_point);
    pf_case("finite_upper", pf_app.m_DualArmed && pf_app.m_DualConst == 0.0,
            "armed=" + std::to_string(pf_app.m_DualArmed) + " bound=" + pf_number(pf_app.m_DualConst) + " expected_armed=1 expected_bound=0");

    // 4. the repair zeroes a residual exactly: column 0's coefficient 8, its dual 3.625 + 2^-50 leaves d = -2^-47; the
    // repaired dual 3.625 makes d exactly 0, and the bound formed with it is 8 x 2^47 x 3.625 - 29 x 2^47 = 0, the
    // optimum; the unrepaired dual would form 1, above it
    pf_matrix.pf_columns[0] = {{0}, {8.0}};
    pf_core.rowLB[0] = pf_core.rowUB[0] = 8.0 * pf_scale;
    pf_core.colUB[0] = 1.0e100;
    pf_solver.pf_price = 3.625 + std::ldexp(1.0, -50);
    pf_Fuse(pf_solver, pf_core, {}, 0, {}, {});
    pf_app.dualStepPrepare(&pf_solver, &pf_core, 3, pf_point);
    pf_case("repaired_residual", pf_app.m_DualArmed && pf_app.m_DualConst == 0.0,
            "armed=" + std::to_string(pf_app.m_DualArmed) + " bound=" + pf_number(pf_app.m_DualConst) + " expected_armed=1 expected_bound=0");

    // 5. the floor residual at a small value: the row 7 x0 + x1 = 7, w = 1, objective 29 x0 + 5 x1 - 29 w (optimum 0 at
    // x0 = 1, x1 = 0). d = -2^-48 toward x0's upper side, which the row bounds by 1 rounded outward (1 + 2^-51): its term
    // -2^-48 - 2^-99. pi x 7 = 29 + 2^-48; w's term -29; the constant (29 + 2^-48) + ((-2^-48 - 2^-99) - 29) = 0. The
    // bound is 0: a residual counted as zero here left 3.552713678800501e-15, above the optimum.
    pf_matrix.pf_columns[0] = {{0}, {7.0}};
    pf_core.rowLB[0] = pf_core.rowUB[0] = 7.0;
    double pf_small_point[] = {1.0, 0.0, 1.0};
    pf_objective[2] = -29.0;
    pf_solver.pf_price = 29.0 / 7.0;
    pf_Fuse(pf_solver, pf_core, {}, 0, {}, {});
    pf_app.dualStepPrepare(&pf_solver, &pf_core, 3, pf_small_point);
    pf_case("small_value_residual", pf_app.m_DualArmed && pf_app.m_DualConst == 0.0,
            "armed=" + std::to_string(pf_app.m_DualArmed) + " bound=" + pf_number(pf_app.m_DualConst) + " expected_armed=1 expected_bound=0");

    // 6. a residual above the repair's band: the row x0 + x1 = 0, x1 in [0, 1], x0's cost 1 + 2^-20 at the dual 1 leaves
    // d = 2^-20, above 1e-7 x max(1, max|c|) = 5e-7, toward x0's infinite lower side. The row bounds x0 below by -1
    // (x0 = -x1): x1's high end 1 rounded up, 1 + 2^-52, and once more in the sum, 1 + 2^-51; the end 0 - (1 + 2^-51)
    // rounded down, -1 - 3 x 2^-52; the quotient rounded down, -1 - 2^-50. Its term 2^-20 x (-1 - 2^-50) = -2^-20 - 2^-70:
    // the bound -9.5367431640625e-07 less 2^-70, below the optimum 0 (x0 = x1 = 0). It is now included; a residual this
    // size withheld the step before.
    pf_matrix.pf_columns[0] = {{0}, {1.0}};
    pf_core.rowLB[0] = pf_core.rowUB[0] = 0.0;
    double pf_zero_point[] = {0.0, 0.0, 1.0};
    pf_objective[0] = 1.0 + std::ldexp(1.0, -20);
    pf_objective[2] = 0.0;
    pf_solver.pf_price = 1.0;
    pf_Fuse(pf_solver, pf_core, {}, 0, {}, {});
    pf_app.dualStepPrepare(&pf_solver, &pf_core, 3, pf_zero_point);
    const double pf_expected6 = -std::ldexp(1.0, -20) - std::ldexp(1.0, -70);
    pf_case("large_residual", pf_app.m_DualArmed && pf_app.m_DualConst == pf_expected6 && pf_app.m_DualConst < 0.0,
            "armed=" + std::to_string(pf_app.m_DualArmed) + " expected_armed=1 expected_bound=-2^-20-2^-70");
    std::cout << "large_residual bound=" << pf_app.m_DualConst << " expected=" << pf_expected6 << "\n";

    // 7. an integer child. The node: minimize 29 y + (29 x 2^47 - 1) a + 2 s - 29 x 2^47 w, the row 7 y + (7 x 2^47) a =
    // 7 x 2^47 (y = 2^47 (1 - a)); y free and w = 1 master-only; the child holds a in [0, 1], s in {0, 1}, a <= 10 s.
    // The relaxation's optimum is -0.8 at a = 1, s = 0.1; the node's optimum is 0 at a = 0, s = 0, y = 2^47. The fused
    // LP's point is the relaxation's. d = -2^-48 toward y's upper side; the node's own row bounds y by 2^47 (a's least
    // 0), 2^47 + 2^-4 rounded outward, the term -0.5 - 2^-52, the constant 0 as in case 1. At the prices the child's
    // reduced costs are a: (29 x 2^47 - 1) - (29 x 2^47 + 0.5) = -1.5 and s: 2, whose least over the integer set
    // {(0,0), (0,1), (1,1)} is 0: the bound 0, the node's optimum. Counted as zero at the relaxation's point (y = 0) the
    // residual left the constant 0.5 and the bound 0.5 above it.
    {
        CoinPackedMatrix pf_node;
        pf_node.pf_columns = {{{0}, {7.0}}, {{0}, {7.0 * pf_scale}}, {{}, {}}, {{}, {}}};
        DecompConstraintSet pf_integerCore{&pf_node, 1, {7.0 * pf_scale}, {7.0 * pf_scale},
                                          {-1.0e100, 0.0, 0.0, 1.0}, {1.0e100, 1.0, 1.0, 1.0}};
        double pf_integerObjective[] = {29.0, 29.0 * pf_scale - 1.0, 2.0, -29.0 * pf_scale};
        const double pf_relaxedPoint[] = {0.0, 1.0, 0.1, 1.0};
        OsiSolverInterface pf_integerSolver{29.0 / 7.0};
        // the child's row a - 10 s <= 0
        pf_Fuse(pf_integerSolver, pf_integerCore, {{}, {{0}, {1.0}}, {{0}, {-10.0}}, {}}, 1, {-1.0e100}, {0.0});
        pf_DecompApp pf_integerApp;
        pf_integerApp.m_objective = pf_integerObjective;
        pf_integerApp.m_RedCostX_idx = {{0, {{1}, {2}}}};
        pf_integerApp.dualStepPrepare(&pf_integerSolver, &pf_integerCore, 4, pf_relaxedPoint);
        double pf_integerMinimum = std::numeric_limits<double>::infinity();
        if (pf_integerApp.m_DualArmed && pf_integerApp.m_DualRc.size() == 4U)
        {
            const double pf_vertices[3][2] = {{0.0, 0.0}, {0.0, 1.0}, {1.0, 1.0}};
            for (const auto& pf_v : pf_vertices)
                pf_integerMinimum = std::min(pf_integerMinimum, pf_integerApp.m_DualRc[1] * pf_v[0] + pf_integerApp.m_DualRc[2] * pf_v[1]);
        }
        const double pf_bound = pf_integerApp.m_DualConst + pf_integerMinimum;
        std::cout << "integer_child constant=" << pf_integerApp.m_DualConst << " child_minimum=" << pf_integerMinimum
                  << " bound=" << pf_bound << " node_optimum=0\n";
        pf_case("integer_child", pf_integerApp.m_DualArmed && pf_bound == 0.0,
                "armed=" + std::to_string(pf_integerApp.m_DualArmed) + " expected_armed=1 expected_bound=0");
    }

    // 8. a column only a child's rows bound. The node's row 7 y - 7 z = 0 with z the child's (free in the node's
    // bounds), y free and master-only, cost 29 on y and -28 on z; the child's row -2 <= z <= 3. The node's optimum: y = z,
    // (29 - 28) z least at z = -2: -2. d = -2^-48 toward y's upper side, which the node's row cannot bound (z is free
    // there) and the child's row does, a round later: the first round bounds z by 3 + 2^-51 (two outward steps), the
    // second y by 7 y <= 7 z, the product, the sum, the difference and the quotient each rounded outward: 3 + 7 x 2^-51.
    // The term -2^-48 x (3 + 7 x 2^-51) = -1.0658141036401514e-14 enters from the child's rows, the child (1000) named. The child's
    // reduced cost on z: -28 + 7 fl(29/7) = 1 + 2^-48, least at z = -2: -2 - 2^-47; the bound, about -2.0000000000000178,
    // lies below the optimum -2.
    {
        CoinPackedMatrix pf_node;
        pf_node.pf_columns = {{{0}, {7.0}}, {{0}, {-7.0}}};
        DecompConstraintSet pf_childCore{&pf_node, 1, {0.0}, {0.0}, {-1.0e100, -1.0e100}, {1.0e100, 1.0e100}};
        double pf_childObjective[] = {29.0, -28.0};
        const double pf_childPoint[] = {-2.0, -2.0};
        OsiSolverInterface pf_childSolver{29.0 / 7.0};
        pf_Fuse(pf_childSolver, pf_childCore, {{}, {{0}, {1.0}}}, 1, {-2.0}, {3.0});
        pf_DecompApp pf_childApp;
        pf_childApp.m_objective = pf_childObjective;
        pf_childApp.m_RedCostX_idx = {{0, {{1}}}};
        pf_childApp.dualStepPrepare(&pf_childSolver, &pf_childCore, 2, pf_childPoint);
        const double pf_childLeast = (pf_childApp.m_DualRc.size() == 2U) ? std::min(-2.0 * pf_childApp.m_DualRc[1], 3.0 * pf_childApp.m_DualRc[1]) : 0.0;
        const double pf_bound = pf_childApp.m_DualConst + pf_childLeast;
        std::cout << "child_rows constant=" << pf_childApp.m_DualConst << " child_minimum=" << pf_childLeast << " bound=" << pf_bound << " node_optimum=-2\n";
        pf_case("child_rows_bound", pf_childApp.m_DualArmed && pf_bound <= -2.0 && pf_childApp.m_DualConst < 0.0
                && pf_childApp.m_DualConst > -2.0e-14,
                "armed=" + std::to_string(pf_childApp.m_DualArmed) + " expected_armed=1 expected_bound_at_or_below=-2");
    }

    // 9. a column nothing bounds: case 1's row with a second free master-only column z, 7 y + x1 - z = 7 x 2^47, z's
    // cost -fl(29/7) so its own reduced cost is exactly 0; no row closes y's upper side, and the step is withheld,
    // y named (a residual counted as zero there had the effect 0.5 and was withheld too, for another reason)
    {
        CoinPackedMatrix pf_node;
        pf_node.pf_columns = {{{0}, {7.0}}, {{0}, {1.0}}, {{}, {}}, {{0}, {-1.0}}};
        DecompConstraintSet pf_openCore{&pf_node, 1, {7.0 * pf_scale}, {7.0 * pf_scale},
                                       {-1.0e100, 0.0, 1.0, -1.0e100}, {1.0e100, 1.0, 1.0, 1.0e100}};
        double pf_openObjective[] = {29.0, 5.0, -29.0 * pf_scale, -(29.0 / 7.0)};
        const double pf_openPoint[] = {pf_scale, 0.0, 1.0, 0.0};
        OsiSolverInterface pf_openSolver{29.0 / 7.0};
        pf_Fuse(pf_openSolver, pf_openCore, {}, 0, {}, {});
        pf_DecompApp pf_openApp;
        pf_openApp.m_objective = pf_openObjective;
        pf_openApp.dualStepPrepare(&pf_openSolver, &pf_openCore, 4, pf_openPoint);
        pf_case("no_implied_bound", !pf_openApp.m_DualArmed && pf_openApp.m_OracleStats.dualSkipped == "infinite_bound",
                "armed=" + std::to_string(pf_openApp.m_DualArmed) + " why=" + pf_openApp.m_OracleStats.dualSkipped + " expected_armed=0");
    }
    return pf_all ? 0 : 1;
}
'''
# the records each case must leave, in the order the cases run (a regular expression on the step's record lines)
pf_records = [
    ("free_column_at_2_47", r"event=dual_residual service=1 campaign=free_master_only included=1 col=0 d=-3\.5527136788005009e-15 x=140737488355328 class=node_rows implied_bound=140737488355328\.06 term=-0\.50000000000000022 children=-"),
    ("free_column_at_2_47", r"event=dual_prepare .* terms_own=1 terms_own_effect=-4081387162304512 terms_node_rows=1 terms_node_rows_effect=-0\.50000000000000022 terms_child_rows=0 .* terms_withheld=0 terms_withheld_reasons=-"),
    ("large_residual", r"event=dual_residual service=1 campaign=free_master_only included=1 col=0 d=9\.5367431640625e-07 x=0 class=node_rows implied_bound=-1\.0000000000000009 term=-9\.5367431640625085e-07 children=-"),
    ("child_rows_bound", r"event=dual_residual service=1 campaign=free_master_only included=1 col=0 d=-3\.5527136788005009e-15 x=-2 class=child_rows implied_bound=3\.0000000000000031 term=-1\.0658141036401514e-14 children=1000 "),
    ("child_rows_bound", r"event=dual_prepare .* terms_node_rows=0 terms_node_rows_effect=0 terms_child_rows=1 terms_child_rows_effect=-1\.0658141036401514e-14 terms_child_rows_by_child=1000:1:-1\.0658141036401514e-14 terms_withheld=0"),
    ("no_implied_bound", r"event=dual_prepare_skipped service=1 campaign=free_master_only why=infinite_bound master_only_col=0 d=-3\.5527136788005009e-15 .* implied_bound=none reason=no_implied_bound .* terms_withheld=1 terms_withheld_reasons=no_implied_bound:1"),
]
with tempfile.TemporaryDirectory(prefix="pf_dual_term_") as pf_temporary:
    pf_dir = pathlib.Path(pf_temporary)
    pf_source = pf_dir / "pf_test.cpp"
    pf_binary = pf_dir / "pf_test"
    pf_source.write_text(pf_support + "\n" + pf_function + "\n" + pf_cases)
    subprocess.run([pf_args.compiler, "-std=c++17", "-O0", "-ffp-contract=off", "-I", pf_args.include, str(pf_source), "-o", str(pf_binary)], check=True)
    pf_result = subprocess.run([str(pf_binary)], check=False, capture_output=True, text=True)
    print(pf_result.stdout, end="")
    print(pf_result.stderr, end="", file=sys.stderr)
    pf_lines = pf_result.stdout.splitlines()
    pf_missing = [name for name, pattern in pf_records if not any(re.search(pattern, line) for line in pf_lines)]
    for name in pf_missing:
        print("record missing for case %s" % name)
    sys.exit(0 if pf_result.returncode == 0 and not pf_missing else 1)
