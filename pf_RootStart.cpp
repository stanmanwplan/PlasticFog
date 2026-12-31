//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_RootStart.cpp -- pf_RootStart.h: the root's kept fused LP against a revision's, and the data change written into
// the solver that holds it.

#include "pf_RootStart.h"

#include "pf_Clock.h"

#include <coin/CoinPackedMatrix.hpp>
#include <coin/OsiSolverInterface.hpp>

#include <chrono>
#include <cstring>

namespace
{
/** Two values the same to the bit: a bound or side that moved by any amount, or changed its sign of zero, moved. */
bool sameBits(double a, double b)
{
    return std::memcmp(&a, &b, sizeof(double)) == 0;
}

/** Two vectors the same element for element, to the bit. */
template <typename T>
bool sameArray(const std::vector<T>& a, const std::vector<T>& b)
{
    return a.size() == b.size() && (a.empty() || std::memcmp(a.data(), b.data(), a.size() * sizeof(T)) == 0);
}
}   // namespace

pf_FusedShape pf_FusedShapeOf(const CoinPackedMatrix& M, const double* colLower, const double* colUpper,
                              const double* rowLower, const double* rowUpper)
{
    pf_FusedShape s;
    s.rows = M.getNumRows();
    s.cols = M.getNumCols();
    // by column, each column's rows ascending, whatever order the assembly built the matrix in: the column-ordered
    // copy of a row-ordered copy is that form
    CoinPackedMatrix byRow;
    byRow.setExtraGap(0.0);
    byRow.setExtraMajor(0.0);
    CoinPackedMatrix byCol;
    byCol.setExtraGap(0.0);
    byCol.setExtraMajor(0.0);
    if (M.isColOrdered())
    {
        byRow.reverseOrderedCopyOf(M);
        byCol.reverseOrderedCopyOf(byRow);
    }
    else
    {
        byCol.reverseOrderedCopyOf(M);
    }
    s.start.resize(static_cast<std::size_t>(s.cols) + 1U);
    s.index.reserve(static_cast<std::size_t>(byCol.getNumElements()));
    s.value.reserve(static_cast<std::size_t>(byCol.getNumElements()));
    for (int j = 0; j < s.cols; ++j)
    {
        s.start[static_cast<std::size_t>(j)] = static_cast<int>(s.index.size());
        const CoinBigIndex first = byCol.getVectorStarts()[j];
        const int length = byCol.getVectorLengths()[j];
        s.index.insert(s.index.end(), byCol.getIndices() + first, byCol.getIndices() + first + length);
        s.value.insert(s.value.end(), byCol.getElements() + first, byCol.getElements() + first + length);
    }
    s.start[static_cast<std::size_t>(s.cols)] = static_cast<int>(s.index.size());
    s.colLower.assign(colLower, colLower + s.cols);
    s.colUpper.assign(colUpper, colUpper + s.cols);
    s.rowLower.assign(rowLower, rowLower + s.rows);
    s.rowUpper.assign(rowUpper, rowUpper + s.rows);
    s.set = true;
    return s;
}

void pf_LoadFusedLp(OsiSolverInterface& si, const pf_FusedShape& lp, const double* objective)
{
    std::vector<CoinBigIndex> start(lp.start.begin(), lp.start.end());
    si.loadProblem(lp.cols, lp.rows, start.data(), lp.index.data(), lp.value.data(), lp.colLower.data(),
                   lp.colUpper.data(), objective, lp.rowLower.data(), lp.rowUpper.data());
}

pf_RootStartDecision pf_DecideRootStart(const pf_FusedShape& kept, const pf_FusedShape& fresh)
{
    const pf_RawClock::time_point t0 = pf_RawClock::now();
    pf_RootStartDecision d;
    if (!kept.set || !fresh.set)
    {
        d.why = "first";
    }
    else if (kept.rows != fresh.rows || kept.cols != fresh.cols)
    {
        d.why = "dimensions";
    }
    else if (!sameArray(kept.start, fresh.start) || !sameArray(kept.index, fresh.index) || !sameArray(kept.value, fresh.value))
    {
        d.why = "structure";
    }
    else
    {
        d.warm = true;
        d.why = "data";
        for (int j = 0; j < fresh.cols; ++j)
        {
            const std::size_t k = static_cast<std::size_t>(j);
            if (!sameBits(kept.colLower[k], fresh.colLower[k]) || !sameBits(kept.colUpper[k], fresh.colUpper[k]))
                d.movedCols.push_back(j);
        }
        for (int i = 0; i < fresh.rows; ++i)
        {
            const std::size_t k = static_cast<std::size_t>(i);
            if (!sameBits(kept.rowLower[k], fresh.rowLower[k]) || !sameBits(kept.rowUpper[k], fresh.rowUpper[k]))
                d.movedRows.push_back(i);
        }
    }
    d.ms = std::chrono::duration<double, std::milli>(pf_RawClock::now() - t0).count();
    return d;
}

bool pf_RootAnswerCarries(const pf_RootStartDecision& start, const pf_RootHold& hold, const double* costs, int cols, int rows)
{
    if (!start.warm || start.why != "data" || !start.movedCols.empty() || !start.movedRows.empty()) return false;
    if (hold.answerLp == 0UL || hold.answerLp + 1UL != hold.lp) return false;
    if (costs == nullptr || cols <= 0 || rows <= 0) return false;
    const std::size_t n = static_cast<std::size_t>(cols);
    if (hold.answerCosts.size() != n || hold.x.size() != n || hold.y.size() != static_cast<std::size_t>(rows)) return false;
    return std::memcmp(costs, hold.answerCosts.data(), n * sizeof(double)) == 0;
}

long pf_PatchFusedLp(OsiSolverInterface& si, const pf_FusedShape& fresh)
{
    long written = 0L;
    const double* const colLower = si.getColLower();
    const double* const colUpper = si.getColUpper();
    std::vector<int> cols;
    for (int j = 0; j < fresh.cols; ++j)
    {
        const std::size_t k = static_cast<std::size_t>(j);
        if (!sameBits(colLower[j], fresh.colLower[k]) || !sameBits(colUpper[j], fresh.colUpper[k])) cols.push_back(j);
    }
    for (std::size_t m = 0U; m < cols.size(); ++m)
    {
        const std::size_t k = static_cast<std::size_t>(cols[m]);
        si.setColBounds(cols[m], fresh.colLower[k], fresh.colUpper[k]);
    }
    written += static_cast<long>(cols.size());
    const double* const rowLower = si.getRowLower();
    const double* const rowUpper = si.getRowUpper();
    std::vector<int> rows;
    for (int i = 0; i < fresh.rows; ++i)
    {
        const std::size_t k = static_cast<std::size_t>(i);
        if (!sameBits(rowLower[i], fresh.rowLower[k]) || !sameBits(rowUpper[i], fresh.rowUpper[k])) rows.push_back(i);
    }
    for (std::size_t m = 0U; m < rows.size(); ++m)
    {
        const std::size_t k = static_cast<std::size_t>(rows[m]);
        si.setRowBounds(rows[m], fresh.rowLower[k], fresh.rowUpper[k]);
    }
    written += static_cast<long>(rows.size());
    return written;
}
