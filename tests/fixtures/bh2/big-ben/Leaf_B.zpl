# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# BH-S generated fixture d2-ben-highs-highs -- resource leaf B of the RESOURCE ROOT.
# MAINTAINED BY HAND: the generator's d2-ben-highs-highs leaf B with its costs multiplied by 1000000.
#
# CONTINUOUS BY RULE: Benders cuts come from LP duality.
# Its optimum is at the lower bounds of its own columns, which is what makes
# the hand oracle closed-form and solver-free.

var xb1 real >= 0;
var xb2 real >= 0;

var g1 real >= 0;
var g2 real >= 0;

minimize leaf_b_cost: 3000000 * xb1 + 5000000 * xb2;

subto b_need_1: xb1 + 2 * g1 >= 4;
subto b_need_2: xb2 + 1 * g2 >= 3;
subto b_cap:    xb1 + xb2 <= 5;
