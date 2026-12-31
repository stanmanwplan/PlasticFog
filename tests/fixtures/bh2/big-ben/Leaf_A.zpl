# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# BH-S generated fixture d2-ben-highs-highs -- resource leaf A of the RESOURCE ROOT.
# MAINTAINED BY HAND: the generator's d2-ben-highs-highs leaf A with its costs multiplied by 1000000.
#
# CONTINUOUS BY RULE: Benders cuts come from LP duality.
# Its optimum is at the lower bounds of its own columns, which is what makes
# the hand oracle closed-form and solver-free.

var xa1 real >= 0;
var xa2 real >= 0;

var g1 real >= 0;
var g2 real >= 0;

minimize leaf_a_cost: 3000000 * xa1 + 6000000 * xa2;

subto a_need_1: xa1 + 2 * g1 >= 4;
subto a_need_2: xa2 + 1 * g2 >= 3;
subto a_cap:    xa1 + xa2 <= 5;
