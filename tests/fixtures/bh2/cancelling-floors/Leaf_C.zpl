# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# cancelling-floors, leaf C: the objective -1e16 xc over xc in [0, 1], so its floor over its column bounds is -1e16.
#
# CONTINUOUS BY RULE: Benders cuts come from LP duality.

var xc real >= 0 <= 1;
var g1 real >= 0;

minimize leaf_c_cost: -1e16 * xc;

subto c_cap: xc - g1 <= 1;
