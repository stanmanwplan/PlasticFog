# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# bh2 fixture limits-reply-resource -- resource child A (20048):
# smoke-d2-ben's Leaf_A.zpl (its four variables and three rows as written there;
# its objective gains the slow part's cost) plus ONE slow part of its own.
#
# THE SLOW PART: a dense LP block coupled to nothing (800 equality rows x 1600
# columns), so this child's recourse solve -- clp, cold on its first round --
# takes about 18 s of the simplex (measured with the clp binary, presolve off,
# dual simplex: 2594 iterations, optimum 33249.72). Coefficients from a
# quadratic hash of the row and column numbers in [-100, 100], every row an
# equality whose right-hand side is the row sum (so w = 1 is feasible), costs
# in [1, 97], bounds [0, 10]: always feasible and bounded, so leaf A's recourse
# is the smoke fixture's plus a constant.

set WI := {1..800};
# Columns numbered 2001..3600, never 1..1600: a column named w#1038 would
# carry the root's service id as a whole token (Z30). The hash reads j - 2000.
set WJ := {2001..3600};
param wg[<i,j> in WI*WJ] :=
  (((i * i * 7919 + (j - 2000) * (j - 2000) * 6271 + i * (j - 2000) * 104729 + i * 31 + (j - 2000) * 17)
    mod 10007) mod 201) - 100;
param wc[<j> in WJ] := ((((j - 2000) * (j - 2000) * 131 + (j - 2000) * 7) mod 1009) mod 97) + 1;
param wr[<i> in WI] := sum <j> in WJ: wg[i,j];

var xa1 real >= 0;
var xa2 real >= 0;
var g1 real >= 0;
var g2 real >= 0;
var w[WJ] real >= 0 <= 10;

minimize leaf_a_cost: 3 * xa1 + 6 * xa2 + sum <j> in WJ: wc[j] * w[j];

subto a_need_1: xa1 + 2 * g1 >= 4;
subto a_need_2: xa2 + 1 * g2 >= 3;
subto a_cap:    xa1 + xa2 <= 5;
subto a_dense: forall <i> in WI do sum <j> in WJ: wg[i,j] * w[j] == wr[i];
