# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# bh2 fixture wire-third-dw -- the ROOT price
# master. d2-dw-leaf-highs's shape with continuous interface columns (README).
#
# Leaf 20048's block forces z = 1/3 (3 z == 1); leaf 20038's forces w = 1.
# The objective 300000 z - 99999 w is exactly 1 at the only feasible point,
# and every number here has at most six significant digits (the reviewer's
# data.precision_exceeds_mps rule): the 1/3 is the SOLUTION's, not the data's.

# The root's direct children. Read from the file because genBlockFile()
# reads the same file to partition the model.
set subprob_ids := {read "subprobs.data" as "<1s>"};

# Not binding (z + w = 4/3): the master needs a linking row, not a limit.
param cap0 := 2;

set choices := { <"20048","z">, <"20038","w"> };

param choice_cost[choices] :=
  <"20048","z"> 300000,
  <"20038","w"> -99999;

# The block rows' coefficients: 3 z == 1 and w == 1.
param choice_mul[choices] :=
  <"20048","z"> 3,
  <"20038","w"> 1;

# The interface columns, CONTINUOUS. P0$<child>$<option> is the contract
# between the root and each child, matched by FULL NAME.
var P0[choices] real >= 0 <= 1;

# THE GUARD IS A DISTRIBUTION REQUIREMENT, NOT A FILTER (d2-dw-leaf-highs).
minimize total_cost:
  sum <s,c> in choices with <s> in subprob_ids do (choice_cost[s,c] * P0[s,c]);

#@begin_constraints
subto rmp_001: sum <s,c> in choices: P0[s,c] <= cap0;
#@end_constraints

include "L0_sub.zpl";
