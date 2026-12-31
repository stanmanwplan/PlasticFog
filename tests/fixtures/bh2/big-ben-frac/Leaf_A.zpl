# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# big-ben-frac -- resource leaf A: every right-hand side and linking
# coefficient of order 1e7 and non-integral costs, so its recourse is of order
# 1e8 and fractional. Every number has at most six significant digits: Zimpl's
# MPS writer keeps six (%12g), so more would be rounded before any solver saw it.
# Its optimum is at the lower bounds of its own columns
# (xa_i = max(0, rhs_i - coefficient_i * g_i)), which keeps the oracle closed-form.

var xa1 real >= 0;
var xa2 real >= 0;

var g1 real >= 0;
var g2 real >= 0;

minimize leaf_a_cost: 3.71234 * xa1 + 6.30917 * xa2;

subto a_need_1: xa1 + 21357900 * g1 >= 43123400;
subto a_need_2: xa2 + 13085700 * g2 >= 31057100;
subto a_cap:    xa1 + xa2 <= 61000000;
