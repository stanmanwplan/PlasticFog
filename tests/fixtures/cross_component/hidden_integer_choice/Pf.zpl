# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# AN INTEGER CHOICE THE ROOT SEES ONLY THROUGH A QUANTITY. Each price leaf
# chooses a binary b; its quantity is x = 2 b. The root pays 3 per unit of
# the left quantity and 5 per unit of the right one and needs at least one
# unit in total:
#
#   minimize 3 x_left + 5 x_right   subject to   x_left + x_right >= 1,
#   x = 2 b,   b binary.
#
# The relaxation takes half of the left choice (x_left = 1): bound 3. No
# integer plan reaches it: (b_left, b_right) = (1, 0) costs 6, (0, 1) costs
# 10, (1, 1) costs 16, (0, 0) is infeasible. The optimum is 6; a search that
# stops at the relaxation's half choice publishes 3.

set subprob_ids := {read "subprobs.data" as "<1s>"};

set choices := { <"20048","left_off">, <"20048","left_on">, <"20038","right_off">, <"20038","right_on"> };

# the cost of each choice is the price of its quantity: 3 * 2 and 5 * 2
param choice_cost[choices] :=
  <"20048","left_off"> 0,
  <"20048","left_on"> 6,
  <"20038","right_off"> 0,
  <"20038","right_on"> 10;

# the quantity each choice supplies: x = 2 b
param choice_quantity[choices] :=
  <"20048","left_off"> 0,
  <"20048","left_on"> 2,
  <"20038","right_off"> 0,
  <"20038","right_on"> 2;

var P0[choices] binary;

minimize total_cost:
  sum <s,c> in choices with <s> in subprob_ids do (choice_cost[s,c] * P0[s,c]);

#@begin_constraints
subto rmp_001: sum <s,c> in choices: (choice_quantity[s,c] * P0[s,c]) >= 1;
#@end_constraints

include "L0_sub.zpl";
