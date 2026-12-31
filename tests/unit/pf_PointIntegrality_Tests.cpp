//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
//  pf_PointIntegrality_Tests -- the dense point check's integrality test on
//  integers every double represents exactly.
//
//  One integer column x in [-2^53, 2^53], no rows. 2^52 + 1 is a double, and
//  an integer: its distance to the nearest integer is 0, so the point is
//  integral (the same for its negative). Rounding by floor(x + 0.5) moves it to
//  2^52 + 2 (x + 0.5 is not a double there) and finds a distance of 1. The
//  neighbors: 2^52 is integral; 0.5 is half a unit from an integer and refused;
//  3 + 2e-6 is refused and 3 + 5e-7 accepted under the check's own 1e-6.

#include "pf_DensePointCheck.h"

#include <coin/OsiClpSolverInterface.hpp>
#include <coin/CoinPackedMatrix.hpp>

#include <cmath>
#include <iostream>
#include <string>

namespace
{
int g_Failures = 0;

void check(bool condition, const std::string& what)
{
    if (!condition) g_Failures++;
    std::cout << (condition ? "ok    " : "FAIL  ") << what << "\n";
}

bool integral(double value)
{
    OsiClpSolverInterface model;
    CoinPackedMatrix matrix(false, 0.0, 0.0);
    matrix.setDimensions(0, 1);
    const double bound = std::ldexp(1.0, 53);
    const double lower[1] = {-bound}, upper[1] = {bound}, objective[1] = {0.0};
    model.loadProblem(matrix, lower, upper, objective, nullptr, nullptr);
    model.setInteger(0);
    const double point[1] = {value};
    const pf_PointVerdict verdict = pf_VerifyDensePoint(model, point);
    return verdict.ok;
}
}  // namespace

int main()
{
    const double big = std::ldexp(1.0, 52) + 1.0;
    check(integral(big), "2^52 + 1 is an integer: the point is integral");
    check(integral(-big), "and so is -(2^52 + 1)");
    check(integral(std::ldexp(1.0, 52)), "2^52 is integral");
    check(!integral(0.5), "0.5 is half a unit from an integer: refused");
    check(!integral(3.0 + 2.0e-6), "3 + 2e-6 is beyond the check's 1e-6: refused");
    check(integral(3.0 + 5.0e-7), "3 + 5e-7 is within it: accepted");
    std::cout << (g_Failures == 0 ? "PASS" : "FAIL") << "\n";
    return g_Failures == 0 ? 0 : 1;
}
