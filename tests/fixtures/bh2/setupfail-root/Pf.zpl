# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# BH-S generated fixture d2-dw-leaf-highs -- the ROOT price master of the cascade.
# MAINTAINED BY HAND: the generator's d2-dw-leaf-highs root plus orphan_row_001, the row this case's refusal needs.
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

set choices := { <"20048","x1">, <"20048","x2">, <"20048","x3">, <"20038","y1">, <"20038","y2"> };

param choice_cost[choices] :=
  <"20048","x1"> 1,
  <"20048","x2"> 3,
  <"20048","x3"> 5,
  <"20038","y1"> 1,
  <"20038","y2"> 4;

param choice_use[choices] :=
  <"20048","x1"> 1,
  <"20048","x2"> 1,
  <"20048","x3"> 0,
  <"20038","y1"> 1,
  <"20038","y2"> 0;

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
# A non-rmp row of the master, inside the region, carrying no child id --
# the block plan refuses it at setup (data.mapping_failed): the fault this case exists for.
subto orphan_row_001: sum <s,c> in choices: P0[s,c] <= 5;
#@end_constraints

include "L0_sub.zpl";
