//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_RowActivity.h -- an outward enclosure of a row's activity, so a recount sees a violation that floating-point
// cancellation would hide.

#ifndef PF_ROW_ACTIVITY_H
#define PF_ROW_ACTIVITY_H

#include <cmath>
#include <limits>

#if defined(__FAST_MATH__)
#error "pf_RowActivity requires IEEE floating-point arithmetic"
#endif

static_assert(std::numeric_limits<double>::is_iec559
    && std::numeric_limits<double>::radix == 2
    && std::numeric_limits<double>::digits == 53,
    "pf_RowActivity requires IEEE binary64");

/** An outward enclosure of a row activity over finite binary64 data. */
struct pf_RowActivityInterval
{
    static bool pf_hasGradualUnderflow()
    {
        volatile double pf_normal = std::numeric_limits<double>::min();
        volatile double pf_half = pf_normal * 0.5;
        return pf_half > 0.0 && pf_half < pf_normal;
    }

    double pf_lower = 0.0;
    double pf_upper = 0.0;
    bool pf_finite = pf_hasGradualUnderflow();

    static double pf_addBound(double pf_left, double pf_right, double pf_direction)
    {
        if (pf_left == 0.0) return pf_right;
        if (pf_right == 0.0) return pf_left;
        if (pf_left == -pf_right) return 0.0;
        return std::nextafter(pf_left + pf_right, pf_direction);
    }

    void pf_addTerm(double pf_coefficient, double pf_value)
    {
        if (!pf_finite) return;
        if (!std::isfinite(pf_coefficient) || !std::isfinite(pf_value))
        {
            pf_finite = false;
            return;
        }
        double pf_productLower = 0.0;
        double pf_productUpper = 0.0;
        if (pf_coefficient != 0.0 && pf_value != 0.0)
        {
            const double pf_product = pf_coefficient * pf_value;
            if (!std::isfinite(pf_product))
            {
                pf_finite = false;
                return;
            }
            if (pf_coefficient == 1.0 || pf_coefficient == -1.0
                || pf_value == 1.0 || pf_value == -1.0)
            {
                pf_productLower = pf_product;
                pf_productUpper = pf_product;
            }
            else
            {
                pf_productLower = std::nextafter(pf_product,
                    -std::numeric_limits<double>::infinity());
                pf_productUpper = std::nextafter(pf_product,
                    std::numeric_limits<double>::infinity());
            }
        }
        pf_lower = pf_addBound(pf_lower, pf_productLower,
            -std::numeric_limits<double>::infinity());
        pf_upper = pf_addBound(pf_upper, pf_productUpper,
            std::numeric_limits<double>::infinity());
        pf_finite = std::isfinite(pf_lower) && std::isfinite(pf_upper);
    }
};

#endif