# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# BH-S generated fixture probe-d3-narrow-bottom -- the ROOT price master of the cascade.
# MAINTAINED BY HAND: the generator's probe-d3-narrow-bottom root with the costs of x2 and x3 made 3 and 2.
#
# The root buys ONE option from each child under a single shared-capacity
# row and pays for nothing else. Every level below contributes FEASIBILITY,
# not cost: an inner master's objective is replaced at run time by the
# reduced costs arriving from above (the D8 zeroing ruling), so the whole
# problem's objective is THIS statement alone.
#
# The child's option x1 is the CHEAPEST thing the root could buy and it is
# UNREACHABLE, for a reason that lives at the bottom of the tree. A run that
# loses the deep subtree therefore reports a strictly CHEAPER wrong number.

# The root's direct children. Read from the file because genBlockFile()
# reads the same file to partition the model.
set subprob_ids := {read "subprobs.data" as "<1s>"};

# LITERAL, pf005x's convention: a fixture whose numbers are small enough to
# enumerate by hand is better served by literals than by a data-distribution
# exercise it is not testing.
param cap0 := 1;

set choices := { <"1048","x1">, <"1048","x2">, <"1048","x3">, <"20058","y1">, <"20058","y2"> };

param choice_cost[choices] :=
  <"1048","x1"> 1,
  <"1048","x2"> 3,
  <"1048","x3"> 2,
  <"20058","y1"> 1,
  <"20058","y2"> 3;

param choice_use[choices] :=
  <"1048","x1"> 1,
  <"1048","x2"> 1,
  <"1048","x3"> 0,
  <"20058","y1"> 1,
  <"20058","y2"> 0;

# The interface columns. P0$<child>$<option> is the contract between the
# root and each child, matched by FULL NAME.
var P0[choices] binary;

# THE GUARD IS A DISTRIBUTION REQUIREMENT, NOT A FILTER. The objective
# travels into every child's model as part of the stub; without it a child's
# compiled model would hold its SIBLING's interface columns.
minimize total_cost:
  sum <s,c> in choices with <s> in subprob_ids do (choice_cost[s,c] * P0[s,c]);

#@begin_constraints
subto rmp_001: sum <s,c> in choices: (choice_use[s,c] * P0[s,c]) <= cap0;
#@end_constraints

include "L0_sub.zpl";
