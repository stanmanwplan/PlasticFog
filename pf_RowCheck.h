//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_RowCheck.h -- ONE ROW OF A POINT CHECK, JUDGED. The outward enclosure of the row's activity (pf_RowActivity.h)
// decides where it can: a side is met where the whole bracket lies within its tolerance, and the row is refused where
// the bracket's near end lies beyond the side by more than the tolerance. Where the enclosure cannot tell -- a balance
// row whose large terms cancel has an enclosure wider than a strict tolerance -- the row's exact activity decides: the
// exact sum of its terms' products, each product split exactly by the two-product with its rounding error kept
// (pf_ExactSum.h, the routine the Benders cut layer proves its signs with), judged exactly against the side less its
// tolerance. Each side carries its own tolerance, so a ranged row is measured against the side the activity is beyond;
// a non-finite enclosure, or an exact sum that cannot be formed, is a violation.

#ifndef PF_ROW_CHECK_H
#define PF_ROW_CHECK_H

#include "pf_ExactSum.h"
#include "pf_RowActivity.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#include <sstream>
#include <string>

/** What one row's judgement found. */
struct pf_RowJudgement
{
    bool finite = true;            // the enclosure is finite
    bool violated = false;         // beyond a side by more than that side's tolerance
    bool lowerSide = false;        // the side `residual` measures from is the lower one (else the upper); a row met
                                   // exactly with no distance past a side names the side it is settled on
    bool settledExactly = false;   // the enclosure left a side uncertain and the exact activity decided it
    double low = 0.0;              // the enclosure of the activity
    double high = 0.0;
    double exactActivity = 0.0;    // the exact activity, rounded for the record (where settledExactly)
    double residual = 0.0;         // violated: how far beyond the side (the near end's distance, or the exact one);
                                   // else the largest distance past a side the row is found within the tolerance of
};

/**
 * One row judged against its sides. eachTerm(add) calls add(coefficient, value) for every term of the row; it is called
 * once for the enclosure, and once more only where a side is left uncertain, for the exact activity.
 */
template <typename EachTerm>
pf_RowJudgement pf_JudgeRow(const EachTerm& eachTerm, bool hasLower, double lower, double tolLower, bool hasUpper,
                            double upper, double tolUpper)
{
    pf_RowJudgement judged;
    pf_RowActivityInterval enclosed;
    eachTerm([&enclosed](double coefficient, double value) { enclosed.pf_addTerm(coefficient, value); });
    if (!enclosed.pf_finite)
    {
        judged.finite = false;
        judged.violated = true;
        judged.residual = std::numeric_limits<double>::infinity();
        return judged;
    }
    judged.low = enclosed.pf_lower;
    judged.high = enclosed.pf_upper;
    bool lowerOpen = false;   // the enclosure crosses the lower side's tolerance: it cannot tell
    bool upperOpen = false;
    // A side less (or plus) its tolerance is one rounded sum: the enclosure refuses only beyond it rounded outward and
    // meets it only inside it rounded inward, and an end between the two is left to the exact activity.
    const double infinity = std::numeric_limits<double>::infinity();
    if (hasLower)
    {
        const double limit = lower - tolLower;
        if (judged.high < std::nextafter(limit, -infinity))
        {
            judged.violated = true;
            judged.lowerSide = true;
            judged.residual = lower - judged.high;
            return judged;
        }
        if (judged.low < std::nextafter(limit, infinity)) lowerOpen = true;
        else if (lower - judged.low > judged.residual)
        {
            judged.residual = lower - judged.low;
            judged.lowerSide = true;
        }
    }
    if (hasUpper)
    {
        const double limit = upper + tolUpper;
        if (judged.low > std::nextafter(limit, infinity))
        {
            judged.violated = true;
            judged.lowerSide = false;
            judged.residual = judged.low - upper;
            return judged;
        }
        if (judged.high > std::nextafter(limit, -infinity)) upperOpen = true;
        else if (judged.high - upper > judged.residual)
        {
            judged.residual = judged.high - upper;
            judged.lowerSide = false;
        }
    }
    if (!lowerOpen && !upperOpen) return judged;

    pf_ExactSum activity;
    eachTerm([&activity](double coefficient, double value) { activity.addProduct(coefficient, value); });
    judged.settledExactly = true;
    if (judged.residual <= 0.0) judged.lowerSide = lowerOpen;   // a row met exactly names the side it is settled on
    if (!activity.known())
    {
        judged.violated = true;
        judged.residual = std::numeric_limits<double>::infinity();
        return judged;
    }
    judged.exactActivity = activity.value();
    if (lowerOpen)
    {
        pf_ExactSum past = activity;   // the activity less the side plus its tolerance, exactly: below zero is beyond
        past.add(-lower);
        past.add(tolLower);
        if (past.sign() < 0)
        {
            judged.violated = true;
            judged.lowerSide = true;
            judged.residual = lower - judged.exactActivity;
            return judged;
        }
        if (lower - judged.exactActivity > judged.residual)
        {
            judged.residual = lower - judged.exactActivity;
            judged.lowerSide = true;
        }
    }
    if (upperOpen)
    {
        pf_ExactSum past = activity;   // the activity less the side and its tolerance, exactly: above zero is beyond
        past.add(-upper);
        past.add(-tolUpper);
        if (past.sign() > 0)
        {
            judged.violated = true;
            judged.lowerSide = false;
            judged.residual = judged.exactActivity - upper;
            return judged;
        }
        if (judged.exactActivity - upper > judged.residual)
        {
            judged.residual = judged.exactActivity - upper;
            judged.lowerSide = false;
        }
    }
    return judged;
}

/** The rows one call of a check settled by their exact activity, for the check's record. */
struct pf_RowExactTally
{
    long rows = 0;              // rows the enclosure left uncertain and the exact activity settled
    long refused = 0;           // of those, the rows the exact activity put beyond a side
    std::string row;            // the worst of them -- a refused row before any met one, then the largest distance past
    double activity = 0.0;      // a side over that side's tolerance -- its exact activity, that distance and the tolerance
    double residual = 0.0;
    double tolerance = 0.0;
    double ratio = 0.0;         // the worst row's distance over its tolerance
    bool worstRefused = false;

    void add(const pf_RowJudgement& judged, const std::string& name, double sideTolerance)
    {
        if (!judged.settledExactly) return;
        const double over = (sideTolerance > 0.0) ? judged.residual / sideTolerance
                                                  : ((judged.residual > 0.0) ? std::numeric_limits<double>::infinity() : 0.0);
        if (rows == 0 || (judged.violated && !worstRefused) || (judged.violated == worstRefused && over > ratio))
        {
            row = name;
            activity = judged.exactActivity;
            residual = judged.residual;
            tolerance = sideTolerance;
            ratio = over;
            worstRefused = judged.violated;
        }
        ++rows;
        if (judged.violated) ++refused;
    }

    /** One line where the call settled any row: the check, the service (where it has one), the counts, the worst row. */
    void record(const char* check, unsigned long long service = 0ULL) const
    {
        if (rows == 0) return;
        std::ostringstream line;
        line.precision(17);
        line << "PF_ROW_CHECK event=settled_exactly check=" << check;
        if (service != 0ULL) line << " service=" << service;
        line << " rows=" << rows << " refused=" << refused << " worst_row=" << row << " exact_activity=" << activity
             << " residual=" << residual << " tolerance=" << tolerance << "\n";
        std::cout << line.str();
    }
};

#endif
