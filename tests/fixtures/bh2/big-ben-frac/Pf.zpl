# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# big-ben-frac -- big-ben's shape (d2-ben: the RESOURCE ROOT over two
# resource leaves that contend for one slot), every master cost x 1e7.
# The epigraph IS in the objective and the recourse IS paid for.

var y1 binary;
var y2 binary;
var z1 binary;
var z2 binary;

var pf_theta real >= 0;

minimize root_cost: 13000000 * y1 + 11000000 * y2 + 7000000 * z1 + 19000000 * z2 + pf_theta;

# The one shared row: the two leaves contend for a single slot.
subto shared_slot: y2 + z2 <= 1;

subto theta_floor: pf_theta >= 0;
