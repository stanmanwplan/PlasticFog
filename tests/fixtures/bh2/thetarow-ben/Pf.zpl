# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# BH-S generated fixture d2-ben-highs-highs -- the RESOURCE ROOT (Benders at level 0).
# MAINTAINED BY HAND: the generator's d2-ben-highs-highs resource root plus the row budget, pf_theta <= 38.5.
#
# pf004b's shape. There is NO price parent here, so the epigraph IS in the
# objective and the recourse IS paid for:
#
#     UB = (master objective - theta) + sum of recourse costs
#
# which is the identity benders_binding.md s2.2 states and the rule the
# monolith assembler applies from the other side.

var y1 binary;
var y2 binary;
var z1 binary;
var z2 binary;

var pf_theta real >= 0;

minimize root_cost: 1 * y1 + 1 * y2 + 1 * z1 + 1 * z2 + pf_theta;

# The one shared row: the two leaves contend for a single slot.
subto shared_slot: y2 + z2 <= 1;

subto theta_floor: pf_theta >= 0;
subto budget: pf_theta <= 38.5;
