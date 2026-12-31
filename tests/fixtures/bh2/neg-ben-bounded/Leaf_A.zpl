# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# resource leaf A of neg-ben-bounded: neg-ben-free's leaf A with
# FINITE upper bounds on its two negative-cost columns, so the reviewer's Z52
# can prove the root's theta floor (-3*5 - 6*5 = -45 >= -1000). The bounds are
# implied by a_cap already, so the feasible set and the answer do not change.
#
# CONTINUOUS BY RULE: Benders cuts come from LP duality.

var xa1 real >= 0 <= 5;
var xa2 real >= 0 <= 5;

var g1 real >= 0;
var g2 real >= 0;

minimize leaf_a_cost: -3 * xa1 - 6 * xa2;

subto a_need_1: xa1 + 2 * g1 >= 4;
subto a_need_2: xa2 + 1 * g2 >= 3;
subto a_cap:    xa1 + xa2 <= 5;
