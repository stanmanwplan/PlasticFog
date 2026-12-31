//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_ObjectiveFloor.h -- A LOWER BOUND ON A MODEL'S OBJECTIVE OVER ITS COLUMN BOUNDS ALONE (Z52's arithmetic), and
// the sum of such floors, each taken at or below its exact value. Osi-free and DDS-free, so that the two places the
// floor is formed apply one rule: a resource master's child reads its model's floor off its solver
// (pf_ModelObjectiveFloor, pf_BendersCuts.cpp) and the master sums its children's floors (pf_BendersMaster.cpp); the
// deep gate reads each child's floor off the compiled MPS text and sums them over the master's children
// (pf_DeepCheck.cpp).

#ifndef PF_OBJECTIVE_FLOOR_H
#define PF_OBJECTIVE_FLOOR_H

#include "pf_ExactSum.h"

#include <cmath>
#include <cstddef>
#include <limits>
#include <string>
#include <vector>

/**
 * A lower bound on a model's objective over its COLUMN BOUNDS alone: \p constant plus, per objective column, its
 * cost times the bound at which that term is least. The bound is taken from the cost's sign -- the lower bound for a
 * positive cost, the upper for a negative one; a zero cost adds nothing, at either -- never from a comparison of the
 * two rounded products, which can round to one double where the exact products differ. A cost whose bound is infinite
 * in its direction (a negative cost on a column unbounded above, a positive one on a column unbounded below) makes the
 * floor -infinity and names that column in \p unboundedColumn (the first such); so does a product that is negative
 * past the largest double. Rows are not read, so the floor is weaker than the model's true minimum, and valid, which
 * is all a floor needs.
 *
 * THE FLOOR IS ROUNDED DOWN: the products are summed exactly (pf_ExactSum) and the sum is taken at or below its exact
 * value; a product too small to split exactly counts as minus the smallest one that splits where it is negative, and
 * as nothing where it is positive; a product positive past the largest double is left out, which lowers the floor.
 * So the floor never stands above the minimum of the objective over the box, wherever the exact sum can be formed:
 * where a partial sum passes the largest double (costs of the order of 1e278 against finite bounds), it is the plain
 * sum of the products, rounded to nearest. Infinite bounds are passed as +-infinity, or +-1e30 and beyond, as
 * CoinMpsIO and Osi write them.
 */
inline double pf_ObjectiveFloorOverBounds(
    const std::vector<std::string>& columnNames,
    const std::vector<double>&      cost,
    const std::vector<double>&      lower,
    const std::vector<double>&      upper,
    double                          constant,
    std::string&                    unboundedColumn)
{
    const double infinity = std::numeric_limits<double>::infinity();
    unboundedColumn.clear();

    double floor = constant;   // the plain sum: the floor where the exact one cannot be formed
    pf_ExactSum exact;
    exact.add(constant);
    for (std::size_t j = 0U; j < cost.size(); ++j)
    {
        const double c = cost[j];
        if (c == 0.0) continue;
        // the bound at which c x is least over [lb, ub]: the lower one for a positive cost, the upper for a negative
        const double bound = (c > 0.0)
            ? ((j < lower.size() && lower[j] > -1.0e30) ? lower[j] : -infinity)
            : ((j < upper.size() && upper[j] <  1.0e30) ? upper[j] :  infinity);
        const double term = c * bound;
        if (term == -infinity)
        {
            if (unboundedColumn.empty())
            {
                unboundedColumn = (j < columnNames.size() && !columnNames[j].empty())
                    ? columnNames[j] : ("column " + std::to_string(j));
            }
            floor = -infinity;
            continue;
        }
        if (floor != -infinity) floor += term;
        if (term == infinity) continue;   // a product past the largest double: leaving it out lowers the floor
        if (std::fabs(term) < pf_kExactProductFloor)
        {
            if (term < 0.0 || (c < 0.0) != (bound < 0.0)) exact.add(-pf_kExactProductFloor);
            continue;
        }
        exact.addProduct(c, bound);
    }
    if (floor == -infinity || !std::isfinite(constant) || !exact.known()) return floor;
    return exact.atOrBelow();
}

/**
 * THE SUM OF FLOORS, taken at or below its exact value: each floor added exactly (pf_ExactSum), the sum rounded down,
 * so terms of opposite sign that cancel cannot raise it (1e16, -1 and -1e16 sum to -1, where a sum rounded at each
 * step reads 0). -infinity where any floor is; where a partial sum passes the largest double, the plain sum, rounded
 * to nearest.
 */
class pf_FloorSum
{
public:
    void add(double floor)
    {
        if (m_Plain != -std::numeric_limits<double>::infinity()) m_Plain += floor;
        if (std::isfinite(floor)) m_Exact.add(floor);
        else m_Finite = false;
    }

    double atOrBelow() const
    {
        if (!m_Finite || !m_Exact.known()) return m_Plain;
        return m_Exact.atOrBelow();
    }

private:
    double      m_Plain = 0.0;
    pf_ExactSum m_Exact;
    bool        m_Finite = true;
};

#endif
