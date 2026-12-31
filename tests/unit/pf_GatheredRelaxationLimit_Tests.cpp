//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_GatheredRelaxationLimit_Tests.cpp -- the gathered relaxation's solve (pf_WindowBoundColdLp: what the gathered
// relaxation's bound and the relaxation bound without an algorithm object solve with) runs under the engine limit the
// request names, and says when the limit ended it.
//
// A transportation LP, 60 sources and 60 sinks, every pair a column: under a limit of one nanosecond the solve returns
// false with the status `time_limit` (the engine's own verdict: CLP status 3, secondary 9); with no limit (0) it returns
// true, `optimal`, 636.

#include "pf_WindowBound.h"

#include <coin/CoinPackedMatrix.hpp>
#include <coin/CoinPackedVector.hpp>

#include <iostream>
#include <string>
#include <vector>

int main()
{
    const int n = 60;
    const int columns = n * n;
    std::vector<double> lower(columns, 0.0), upper(columns, 1.0e30), cost(columns, 0.0);
    std::vector<double> rowLower(2 * n, 0.0), rowUpper(2 * n, 0.0);
    CoinPackedMatrix matrix(false, 0, 0);
    matrix.setDimensions(0, columns);
    for (int i = 0; i < n; i++)
    {
        CoinPackedVector supply;
        for (int j = 0; j < n; j++) supply.insert(i * n + j, 1.0);
        matrix.appendRow(supply);
        rowLower[i] = -1.0e30;
        rowUpper[i] = 10.0 + (i % 7);
    }
    for (int j = 0; j < n; j++)
    {
        CoinPackedVector demand;
        for (int i = 0; i < n; i++) demand.insert(i * n + j, 1.0);
        matrix.appendRow(demand);
        rowLower[n + j] = 8.0 + (j % 5);
        rowUpper[n + j] = 1.0e30;
    }
    for (int i = 0; i < n; i++)
        for (int j = 0; j < n; j++) cost[i * n + j] = 1.0 + ((i * 31 + j * 17) % 23);

    int failures = 0;
    double value = 0.0;
    std::string status;
    long iterations = -1L;
    const bool limited = pf_WindowBoundColdLp(matrix, lower.data(), upper.data(), cost.data(), rowLower.data(),
                                          rowUpper.data(), value, status, iterations, 1.0e-9);
    std::cout << "under the limit 1e-9 s: solved=" << limited << " status=" << status << " iterations=" << iterations << "\n";
    if (limited || status != "time_limit") ++failures;

    value = 0.0;
    status.clear();
    iterations = -1L;
    const bool free = pf_WindowBoundColdLp(matrix, lower.data(), upper.data(), cost.data(), rowLower.data(),
                                       rowUpper.data(), value, status, iterations, 0.0);
    std::cout << "with no limit: solved=" << free << " status=" << status << " iterations=" << iterations
              << " value=" << value << "\n";
    if (!free || status != "optimal" || value != 636.0) ++failures;
    std::cout << (failures == 0 ? "gathered relaxation limit: GREEN" : "gathered relaxation limit: RED") << "\n";
    return failures == 0 ? 0 : 1;
}
