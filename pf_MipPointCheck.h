//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_MipPointCheck.h -- AN ENGINE'S MIXED-INTEGER POINT, JUDGED BY THE PRODUCT. One value per column, every one finite;
// every column within its bounds to rowTol x max(1, |x_j|), the scale the admission of an incumbent reads a bound at;
// every column marked integer within intTol of the nearest integer; every row within rowTol x max(1, |side|) of each
// side it has, judged as pf_RowCheck.h judges a row (the outward enclosure of its activity where that decides, the
// exact activity where it cannot). The point is admitted where all of these hold and refused otherwise, the reason the
// first failed rule in that order. The counts and the worst values of every rule are kept for the record whatever the
// verdict. The value c'x is formed here from the point and the model's costs; nothing the engine said about its point
// is read.

#ifndef PF_MIP_POINT_CHECK_H
#define PF_MIP_POINT_CHECK_H

#include "pf_RowCheck.h"

#include <coin/CoinPackedMatrix.hpp>
#include <coin/OsiSolverInterface.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <string>
#include <vector>

/** What the check found. */
struct pf_MipPointJudgement
{
    bool admitted = false;
    /** admitted | size_mismatch | not_finite | bound_beyond | integer_beyond | row_beyond */
    std::string why = "-";
    long notFinite = 0L;
    long boundsBeyond = 0L;
    double boundWorst = 0.0;     // the largest distance outside a bound, in the column's own units
    long intsBeyond = 0L;
    double intDevMax = 0.0;      // the largest distance of an integer column from its nearest integer
    int intWorstColumn = -1;
    long rowsBeyond = 0L;
    double rowWorst = 0.0;       // the largest row residual: beyond a side, or within the tolerance past it
    int rowWorstIndex = -1;
    double rowWorstTolerance = 0.0;   // that row's tolerance on the side its residual is measured from
    long rowsSettledExactly = 0L;     // rows the enclosure left open and the exact activity decided
    double value = std::numeric_limits<double>::quiet_NaN();   // c'x at the point
};

/**
 * The point `x` of the model `lp` judged: `integer` holds one mark per column (nonzero = the column is integer),
 * `rowTol` is the rows' and the bounds' relative tolerance, `intTol` the integrality tolerance.
 */
inline pf_MipPointJudgement pf_JudgeMipPoint(const OsiSolverInterface& lp, const std::vector<char>& integer,
                                             const std::vector<double>& x, double rowTol, double intTol)
{
    pf_MipPointJudgement judged;
    const int cols = lp.getNumCols();
    const int rows = lp.getNumRows();
    if (static_cast<int>(x.size()) != cols || static_cast<int>(integer.size()) != cols)
    {
        judged.why = "size_mismatch";
        return judged;
    }
    for (int j = 0; j < cols; ++j)
    {
        if (!std::isfinite(x[static_cast<std::size_t>(j)])) ++judged.notFinite;
    }
    if (judged.notFinite > 0L)
    {
        judged.why = "not_finite";
        return judged;
    }
    const double infinity = lp.getInfinity();
    const double* const lower = lp.getColLower();
    const double* const upper = lp.getColUpper();
    const double* const cost = lp.getObjCoefficients();
    double value = 0.0;
    for (int j = 0; j < cols; ++j)
    {
        const double xj = x[static_cast<std::size_t>(j)];
        value += cost[j] * xj;
        double outside = 0.0;
        if (lower[j] > -infinity && xj < lower[j]) outside = lower[j] - xj;
        if (upper[j] < infinity && xj > upper[j]) outside = std::max(outside, xj - upper[j]);
        judged.boundWorst = std::max(judged.boundWorst, outside);
        if (outside > rowTol * std::max(1.0, std::fabs(xj))) ++judged.boundsBeyond;
        if (integer[static_cast<std::size_t>(j)] != 0)
        {
            const double deviation = std::fabs(xj - std::round(xj));
            if (deviation > judged.intDevMax)
            {
                judged.intDevMax = deviation;
                judged.intWorstColumn = j;
            }
            if (deviation > intTol) ++judged.intsBeyond;
        }
    }
    judged.value = value;
    const double* const rowLower = lp.getRowLower();
    const double* const rowUpper = lp.getRowUpper();
    const CoinPackedMatrix* const byRow = lp.getMatrixByRow();
    for (int i = 0; i < rows; ++i)
    {
        const CoinShallowPackedVector row = byRow->getVector(i);
        const auto terms = [&row, &x](const auto& add)
        {
            for (int k = 0; k < row.getNumElements(); ++k)
                add(row.getElements()[k], x[static_cast<std::size_t>(row.getIndices()[k])]);
        };
        const bool hasLower = rowLower[i] > -infinity;
        const bool hasUpper = rowUpper[i] < infinity;
        const double tolLower = rowTol * std::max(1.0, std::fabs(rowLower[i]));
        const double tolUpper = rowTol * std::max(1.0, std::fabs(rowUpper[i]));
        const pf_RowJudgement row_judged = pf_JudgeRow(terms, hasLower, rowLower[i], tolLower, hasUpper, rowUpper[i], tolUpper);
        if (row_judged.settledExactly) ++judged.rowsSettledExactly;
        if (row_judged.violated) ++judged.rowsBeyond;
        if (row_judged.residual > judged.rowWorst || (row_judged.violated && judged.rowWorstIndex < 0))
        {
            judged.rowWorst = row_judged.residual;
            judged.rowWorstIndex = i;
            judged.rowWorstTolerance = row_judged.lowerSide ? tolLower : tolUpper;
        }
    }
    if (judged.boundsBeyond > 0L) judged.why = "bound_beyond";
    else if (judged.intsBeyond > 0L) judged.why = "integer_beyond";
    else if (judged.rowsBeyond > 0L) judged.why = "row_beyond";
    else
    {
        judged.admitted = true;
        judged.why = "admitted";
    }
    return judged;
}

#endif   // PF_MIP_POINT_CHECK_H
