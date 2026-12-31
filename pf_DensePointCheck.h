//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_DensePointCheck.h -- THE INFEASIBLE POINT (a test hook): does anything notice when
// a leaf answers with a point that is INFEASIBLE FOR ITS OWN BLOCK, and does a
// check on every outgoing point catch it?
//
// THE CONTRACT QUESTION. A leaf's reply is a POINT OF ITS OWN POLYHEDRON. The
// parent's restricted master takes it on trust: it re-prices the column at the
// true reduced cost, which tests whether the point is ATTRACTIVE, and nothing
// anywhere tests whether it is FEASIBLE. The tree already owns the test --
// `pfPricePointIsFeasible()` in pf_SubprobService_Solver_Manager.cpp, which
// reads the price container's own rows, bounds and integrality -- but it is
// called on ONE path only: the time-limited path, where an engine stopped at
// its declared limit is asked whether the incumbent it is holding is a point
// at all. On the ordinary optimal path nothing calls it.
//
// SO THIS HEADER IS TWO THINGS, AND THEY ARE DELIBERATELY SEPARATE:
//
//   PF_TEST_FAULT_INFEASIBLE_POINT=<svc>:<round>:<spec>   THE FAULT
//   the outgoing point check                           THE DETECTOR
//
// Injecting without the detector answers "does anything notice today?".
// Injecting with it answers "does the detector catch it?". Running the
// detector alone on an ordinary campaign answers "does it ever fire on a
// healthy run?", which is the question that decides whether it could be a
// default.
//
// THE GRAMMAR OF <spec>, AND WHY IT IS A MULTIPLE AND NOT AN ABSOLUTE.
// `pfPricePointIsFeasible()` allows `1e-6 * max(1, |bound|)` of slack, so an
// absolute violation of 1e-6 is INSIDE the tolerance on a row whose bound is
// 1000 and OUTSIDE it on a row whose bound is 1. A violation expressed in
// absolute units therefore tests a different thing on every row of every
// instance. <spec> is written as `x<multiple>` and the injection drives the
// chosen row's activity past its bound by EXACTLY that multiple of the row's
// own tolerance:
//
//     x0.5    half the tolerance   -- INSIDE it: the check must NOT fire
//     x10     ten times            -- outside: the check must fire
//     x1e4    ten thousand times   -- grossly outside
//     nan     one coordinate set to a quiet NaN
//
// THE NaN CASE IS NOT A CURIOSITY. `pfPricePointIsFeasible()` has no finite
// check, and every comparison it makes against a NaN -- `point[j] < lower`,
// `activity > rowUpper` -- is FALSE. A point with a NaN coordinate therefore
// passes the existing test by failing to fail it, and the activity of every
// row the NaN touches is itself NaN. So the detector this header adds tests
// FINITENESS FIRST and separately, and the NaN injection is the case that
// proves it had to.
//
// THE INJECTION IS BUILT TO BE ADMISSIBLE, which is the point the test's
// design makes. If the injected point priced WORSE than the true optimum,
// the parent's ordinary reduced-cost admission would reject it and the run
// would look healthy for a reason that has nothing to do with feasibility --
// the defect would be hidden by a test that is not looking for it. So the
// injection prefers a column whose PRICING OBJECTIVE COEFFICIENT IS NEGATIVE
// and whose coefficient in the violated row is positive: raising it makes the
// point strictly MORE attractive and strictly infeasible at the same time.
// The record says which column is chosen, what its objective coefficient is
// and what the objective moved by, so a reader can see whether that worked on
// the instance it ran on.

#ifndef PF_DENSE_POINT_CHECK_H
#define PF_DENSE_POINT_CHECK_H

#include "pf_Oracle.h"   // the keys and the rules this header's readers stand on
#include "pf_RowActivity.h"
#include "pf_RowCheck.h"
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <limits>
#include <string>
#include <vector>

// The row matrix and its shallow row view: the test reads the price
// container's own rows, so it needs the same two Coin types
// pfPricePointIsFeasible() reads them with.
#include <coin/CoinPackedMatrix.hpp>
#include <coin/CoinShallowPackedVector.hpp>

/** PF_TEST_FAULT_INFEASIBLE_POINT's target, parsed once per process. */
struct pf_InfeasibleTarget
{
    bool               present   = false;
    unsigned long long serviceId = 0ULL;
    unsigned long      round     = 0UL;
    double             multiple  = 0.0;   // multiples of the row's own tolerance
    bool               nanCoord  = false; // `nan`: one coordinate set to a quiet NaN
};

/**
* THE INJECTION GATE: the child, the round and the violation
* PF_TEST_FAULT_INFEASIBLE_POINT names. Absent, malformed or naming no child, and
* every path that reads it is one comparison against a function-local static.
*/
inline pf_InfeasibleTarget pf_InjectInfeasibleTarget()
{
    static const pf_InfeasibleTarget target = []() -> pf_InfeasibleTarget
    {
        pf_InfeasibleTarget out;
        const char* const raw = std::getenv("PF_TEST_FAULT_INFEASIBLE_POINT");
        if (raw == nullptr || *raw == '\0') return out;
        const std::string text(raw);
        const std::string::size_type first = text.find(':');
        if (first == std::string::npos) return out;
        const std::string::size_type second = text.find(':', first + 1);
        if (second == std::string::npos) return out;
        const std::string svc  = text.substr(0, first);
        const std::string rnd  = text.substr(first + 1, second - first - 1);
        const std::string spec = text.substr(second + 1);
        if (svc.empty() || rnd.empty() || spec.empty()) return out;
        out.serviceId = strtoull(svc.c_str(), nullptr, 10);
        out.round     = strtoul(rnd.c_str(), nullptr, 10);
        if (spec == "nan" || spec == "NaN" || spec == "NAN")
        {
            out.nanCoord = true;
            out.present  = (out.serviceId != 0ULL && out.round != 0UL);
            return out;
        }
        const char* mult = spec.c_str();
        if (*mult == 'x' || *mult == 'X') mult++;
        out.multiple = strtod(mult, nullptr);
        out.present  = (out.serviceId != 0ULL && out.round != 0UL && out.multiple > 0.0);
        return out;
    }();
    return target;
}

/** EVERY OUTGOING POINT IS CHECKED, and refused by name: a rule (pf_Oracle.h). */
inline bool pf_VerifyPointEnabled() { return pf_OracleVerifyPoint(); }

/** What the check found. `ok` false carries a reason, an index and the numbers. */
struct pf_PointVerdict
{
    bool        ok      = true;
    std::string reason;          // non_finite_coordinate | bound | integrality |
                                 // non_finite_activity | row
    int         index   = -1;    // the column or row it failed on
    double      value   = 0.0;   // the coordinate or the activity
    double      lower   = 0.0;
    double      upper   = 0.0;
    double      slack   = 0.0;   // the tolerance that is allowed there
};

/**
* THE SAME TEST `pfPricePointIsFeasible()` MAKES, PLUS THE TWO IT DOES NOT, and
* it REPORTS rather than returning a bare bool -- a refusal that cannot say
* which row it is is a refusal nobody can act on.
*
* The two additions:
*   1. EVERY COORDINATE MUST BE FINITE, tested BEFORE any comparison, because
*      a NaN makes every comparison false and so passes a test written as a
*      search for a violation.
*   2. EVERY ROW ACTIVITY MUST BE FINITE, for the same reason one level up: a
*      finite point can still produce a non-finite activity through an
*      infinite coefficient, and an activity that is NaN compares false
*      against both its bounds.
*
* The tolerance is `pfPricePointIsFeasible()`'s own -- 1e-6 relative to the
* bound's magnitude above 1 -- deliberately, so that a point this says is
* infeasible is one the tree's own helper would also have refused, and the
* hook is about WHERE the helper is called and not about how strict it is.
*/
template <typename OsiModel>
inline pf_PointVerdict pf_VerifyDensePoint(OsiModel& model, const double* point)
{
    pf_PointVerdict out;
    const double tolerance = 1e-6;
    const auto slackOf = [tolerance](double bound)
    {
        return tolerance * (std::fabs(bound) > 1.0 ? std::fabs(bound) : 1.0);
    };
    if (point == nullptr)
    {
        out.ok = false; out.reason = "no_point";
        return out;
    }
    const int columns = model.getNumCols();
    const double* const lower = model.getColLower();
    const double* const upper = model.getColUpper();
    for (int j = 0; j < columns; ++j)
    {
        if (!std::isfinite(point[j]))
        {
            out.ok = false; out.reason = "non_finite_coordinate";
            out.index = j; out.value = point[j];
            return out;
        }
        if (point[j] < lower[j] - slackOf(lower[j]))
        {
            out.ok = false; out.reason = "bound_below";
            out.index = j; out.value = point[j];
            out.lower = lower[j]; out.upper = upper[j]; out.slack = slackOf(lower[j]);
            return out;
        }
        if (point[j] > upper[j] + slackOf(upper[j]))
        {
            out.ok = false; out.reason = "bound_above";
            out.index = j; out.value = point[j];
            out.lower = lower[j]; out.upper = upper[j]; out.slack = slackOf(upper[j]);
            return out;
        }
        if (model.isInteger(j)
            && std::fabs(point[j] - std::round(point[j])) > tolerance)
        {
            out.ok = false; out.reason = "integrality";
            out.index = j; out.value = point[j]; out.slack = tolerance;
            return out;
        }
    }
    const CoinPackedMatrix* const byRow = model.getMatrixByRow();
    if (byRow == nullptr)
    {
        out.ok = false; out.reason = "no_row_matrix";
        return out;
    }
    const double* const rowLower = model.getRowLower();
    const double* const rowUpper = model.getRowUpper();
    const double infinity = model.getInfinity();
    // Each row is judged by pf_RowCheck.h: its outward enclosure decides where it can, and a side the enclosure leaves
    // uncertain is settled by the row's exact activity; the rows so settled are recorded once per call.
    pf_RowExactTally exactRows;
    for (int i = 0; i < model.getNumRows(); ++i)
    {
        const CoinShallowPackedVector row = byRow->getVector(i);
        double activity = 0.0;
        for (int k = 0; k < row.getNumElements(); ++k) activity += row.getElements()[k] * point[row.getIndices()[k]];
        const bool hasLower = rowLower[i] > -infinity, hasUpper = rowUpper[i] < infinity;
        const pf_RowJudgement judged = pf_JudgeRow(
            [&row, point](const auto& add)
            {
                for (int k = 0; k < row.getNumElements(); ++k) add(row.getElements()[k], point[row.getIndices()[k]]);
            },
            hasLower, rowLower[i], hasLower ? slackOf(rowLower[i]) : 0.0,
            hasUpper, rowUpper[i], hasUpper ? slackOf(rowUpper[i]) : 0.0);
        exactRows.add(judged, std::to_string(i), judged.lowerSide ? slackOf(rowLower[i]) : slackOf(rowUpper[i]));
        if (!std::isfinite(activity) || !judged.finite)
        {
            exactRows.record("dense_point");
            out.ok = false;
            out.reason = !std::isfinite(activity) ? "non_finite_activity" : "uncertain_activity";
            out.index = i; out.value = activity;
            return out;
        }
        if (judged.violated)
        {
            exactRows.record("dense_point");
            out.ok = false;
            out.reason = judged.lowerSide ? "row_below" : "row_above";
            out.index = i; out.value = judged.settledExactly ? judged.exactActivity : activity;
            out.lower = rowLower[i]; out.upper = rowUpper[i];
            out.slack = judged.lowerSide ? slackOf(rowLower[i]) : slackOf(rowUpper[i]);
            return out;
        }
    }
    exactRows.record("dense_point");
    return out;
}

/** The tolerance the detector allows at a bound of this magnitude. */
inline double pf_PointSlack(double bound)
{
    return 1e-6 * (std::fabs(bound) > 1.0 ? std::fabs(bound) : 1.0);
}

#endif // PF_DENSE_POINT_CHECK_H
