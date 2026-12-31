# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# big-ben-frac -- resource leaf B: every right-hand side and linking
# coefficient of order 1e7, non-integral costs (see Leaf_A.zpl).

var xb1 real >= 0;
var xb2 real >= 0;

var g1 real >= 0;
var g2 real >= 0;

minimize leaf_b_cost: 2.91357 * xb1 + 5.10229 * xb2;

subto b_need_1: xb1 + 23012300 * g1 >= 41098700;
subto b_need_2: xb2 + 9012340 * g2 >= 27034500;
subto b_cap:    xb1 + xb2 <= 59000000;
