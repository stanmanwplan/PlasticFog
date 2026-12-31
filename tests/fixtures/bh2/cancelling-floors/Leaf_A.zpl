# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# cancelling-floors, leaf A: the objective 1e16 xa over xa in [1, 2], so its floor over its column bounds is 1e16.
#
# CONTINUOUS BY RULE: Benders cuts come from LP duality.

var xa real >= 1 <= 2;
var g1 real >= 0;

minimize leaf_a_cost: 1e16 * xa;

subto a_need: xa + g1 >= 1;
