//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_PointRules.h -- HOW FAR A POINT STANDS OUTSIDE A ROW OR A BOUND, and the side whose scale a violation is
// counted at. The validation of a slice before it is seeded reads the distance for a column's bounds, and the
// oracle's check of an engine's answer for a coordinate that is not finite; the recounts judge rows through
// pf_JudgeRow (pf_RowCheck.h).

#ifndef PF_POINT_RULES_H
#define PF_POINT_RULES_H

#include <algorithm>
#include <cmath>
#include <limits>

/**
 * How far `value` stands outside [lower, upper]: 0 inside (or within `slack` of a side), else the distance to the
 * side it is beyond. A side at or beyond 1e20 in magnitude is no side.
 *
 * A VALUE THAT IS NOT A NUMBER STANDS INFINITELY FAR OUTSIDE. It lies in no interval, and a comparison finds it
 * inside every one: "value < lower" and "value > upper" are both false for it. A recount that only compared would
 * count a point of such coordinates as violating nothing.
 */
inline double pf_PointDistanceOutside(double value, double lower, double upper, double slack = 0.0)
{
    if (!std::isfinite(value)) return std::numeric_limits<double>::infinity();
    double distance = 0.0;
    if (lower > -1.0e20 && value < lower - slack) distance = lower - value;
    if (upper < 1.0e20 && value > upper + slack) distance = std::max(distance, value - upper);
    return distance;
}

/**
 * The scale a violation of [lower, upper] by `value` is measured against: the magnitude of the side the value is
 * beyond, and at least 1. A ranged row 1 <= a x <= 1e9 violated below at a x = 0 is measured against its lower side
 * (1), never its farther upper one (1e9), which would hide the violation; a value inside, or beyond a side at or past
 * 1e20 in magnitude (no side), is measured against 1.
 */
inline double pf_PointViolatedSideScale(double value, double lower, double upper)
{
    if (lower > -1.0e20 && value < lower) return std::max(1.0, std::fabs(lower));
    if (upper < 1.0e20 && value > upper) return std::max(1.0, std::fabs(upper));
    return 1.0;
}

#endif
