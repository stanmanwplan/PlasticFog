# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# TIED CHILD MINIMA ON A LINKING EQUALITY. Two price leaves, each choosing one
# option: "off" (x = 0, cost 0) or "on" (x = 1, cost 1); the root requires
# exactly one leaf on:
#
#   minimize x1 + x2   subject to   x1 + x2 = 1,   x1, x2 binary.
#
# At the linking dual pi = 1 both options of both leaves have reduced cost 0,
# so each leaf's exact minimum is 0 with two minimizers. Taken independently,
# the two "off" minimizers give the point (0, 0): objective 0, linking
# residual 1, infeasible. The Lagrangian bound at pi = 1 is 1, and the
# optimum is 1 at (1, 0) or (0, 1). A search that accepts the concatenation of
# its children's minimizers without the linking row publishes 0.

set subprob_ids := {read "subprobs.data" as "<1s>"};

set choices := { <"20048","x1_off">, <"20048","x1_on">, <"20038","x2_off">, <"20038","x2_on"> };

param choice_cost[choices] :=
  <"20048","x1_off"> 0,
  <"20048","x1_on"> 1,
  <"20038","x2_off"> 0,
  <"20038","x2_on"> 1;

param choice_use[choices] :=
  <"20048","x1_off"> 0,
  <"20048","x1_on"> 1,
  <"20038","x2_off"> 0,
  <"20038","x2_on"> 1;

var P0[choices] binary;

minimize total_cost:
  sum <s,c> in choices with <s> in subprob_ids do (choice_cost[s,c] * P0[s,c]);

#@begin_constraints
subto rmp_001: sum <s,c> in choices: (choice_use[s,c] * P0[s,c]) == 1;
#@end_constraints

include "L0_sub.zpl";
