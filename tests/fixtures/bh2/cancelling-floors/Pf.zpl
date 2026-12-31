# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# cancelling-floors: the RESOURCE ROOT over three leaves whose objective floors over their column bounds are 1e16, -1
# and -1e16, in the order the deep gate reads its boundaries. Their sum is -1; theta's floor here is 0, above it.

var y1 binary;
var z1 binary;
var w1 binary;

var pf_theta real >= 0;

minimize root_cost: 1 * y1 + 1 * z1 + 1 * w1 + pf_theta;

subto one_slot: y1 + z1 + w1 <= 1;
