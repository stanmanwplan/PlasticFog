# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# cancelling-floors, leaf B: the objective -xb over xb in [0, 1], so its floor over its column bounds is -1.
#
# CONTINUOUS BY RULE: Benders cuts come from LP duality.

var xb real >= 0 <= 1;
var g1 real >= 0;

minimize leaf_b_cost: -1 * xb;

subto b_cap: xb - g1 <= 1;
