# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# bh2 fixture originstub-mixed (midres-cap's, copied) -- the ROOT price master.
# Derived from tests/fixtures/bhs/d3-dwben-clp-highs (hand-edited; see README).
#
# The root buys ONE continuous interface column y from its ONE child, the
# resource mid 1048, at cost +1. Nothing at this level forces y above zero:
# the only reason y must be 1 is a feasibility cut one level further down.

# The root's direct children. Read from the file because genBlockFile()
# reads the same file to partition the model.
set subprob_ids := {read "subprobs.data" as "<1s>"};

set choices := { <"1048","y"> };

param choice_cost[choices] :=
  <"1048","y"> 1;

# The interface column, 0 <= y <= 1, matched by FULL NAME.
var P0[choices] real >= 0 <= 1;

minimize total_cost:
  sum <s,c> in choices with <s> in subprob_ids do (choice_cost[s,c] * P0[s,c]);

#@begin_constraints
subto rmp_001: sum <s,c> in choices: P0[s,c] <= 1;
#@end_constraints

include "L0_sub.zpl";
