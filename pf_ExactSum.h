//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_ExactSum.h -- THE EXACT SUM OF FLOATING-POINT PRODUCTS. Each product a b splits exactly into two doubles
// (std::fma, the two-product), and each part is added to a nonoverlapping expansion by Knuth's two-sum (Shewchuk,
// Adaptive Precision Floating-Point Arithmetic and Fast Robust Geometric Predicates, 1997: grow-expansion with zero
// elimination). The expansion's components, in increasing magnitude, sum exactly to the exact sum of the exact
// products, so the sign of its largest component is the sign of that sum: an exact cancellation such as 1 - 1 is zero,
// and a residue of 2^-60 is positive. A product below pf_kExactProductFloor and any overflow leave the sum unknown
// (known() false). The Benders cut layer proves its signs with it, and a point check settles with it a row whose
// activity's enclosure cannot tell (pf_RowCheck.h).

#ifndef PF_EXACT_SUM_H
#define PF_EXACT_SUM_H

#include <cmath>
#include <cstddef>
#include <limits>
#include <vector>

// A product at or above this magnitude splits exactly into two doubles: its rounding error is a multiple of the
// smallest subnormal (Boldo and Muller's condition for the fma two-product). Below it the error can underflow.
inline constexpr double pf_kExactProductFloor = 1.8873791418627661e-292;   // 2^-969

class pf_ExactSum
{
public:
    void addProduct(double a, double b)
    {
        if (a == 0.0 || b == 0.0) return;
        const double product = a * b;
        if (!std::isfinite(product) || std::fabs(product) < pf_kExactProductFloor)
        {
            m_Known = false;
            return;
        }
        grow(product);
        const double error = std::fma(a, b, -product);
        if (error != 0.0) grow(error);
    }

    void add(double term)
    {
        if (term != 0.0) grow(term);
    }

    bool known() const { return m_Known; }

    int sign() const
    {
        for (std::size_t k = m_Components.size(); k > 0U; --k)
        {
            if (m_Components[k - 1U] > 0.0) return 1;
            if (m_Components[k - 1U] < 0.0) return -1;
        }
        return 0;
    }

    /** The exact sum rounded for a record: the components added from the smallest. Every comparison reads the expansion
     *  itself (sign()), never this value. */
    double value() const
    {
        double total = 0.0;
        for (std::size_t k = 0U; k < m_Components.size(); ++k) total += m_Components[k];
        return total;
    }
    /** A double at or below the exact sum, the rounded value stepped down until the expansion proves it (one or two
     *  steps): what a floor is taken as. Read only where known(). */
    double atOrBelow() const
    {
        double candidate = value();
        for (int step = 0; step < 8; ++step)
        {
            pf_ExactSum excess = *this;
            excess.add(-candidate);
            if (!excess.known() || excess.sign() >= 0) return candidate;
            candidate = std::nextafter(candidate, -std::numeric_limits<double>::infinity());
        }
        return candidate;
    }

private:
    void grow(double x)
    {
        if (!m_Known) return;
        if (!std::isfinite(x))
        {
            m_Known = false;
            return;
        }
        std::vector<double> next;
        next.reserve(m_Components.size() + 1U);
        double q = x;
        for (std::size_t k = 0U; k < m_Components.size(); ++k)
        {
            const double e = m_Components[k];
            const double sum = q + e;
            const double part = sum - q;
            const double low = (q - (sum - part)) + (e - part);
            if (low != 0.0) next.push_back(low);
            q = sum;
            if (!std::isfinite(q))
            {
                m_Known = false;
                return;
            }
        }
        if (q != 0.0) next.push_back(q);
        m_Components.swap(next);
    }

    std::vector<double> m_Components;
    bool m_Known = true;
};

#endif
