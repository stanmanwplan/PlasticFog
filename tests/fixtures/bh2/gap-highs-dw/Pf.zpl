# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# bh2 fixture gap-highs-dw -- the ROOT price master.
# d2-dw-leaf-highs reshaped by hand (README): leaf 20048's block is an
# equality knapsack with exactly two integer feasible points whose
# objectives differ by 5 at about 1e5, so HiGHS's default mip_rel_gap 1e-4
# (10 at that magnitude) lets it declare kOptimal at the worse point.
# Leaf 20038's block is d2-dw-leaf-highs's y-leaf, unchanged.

# The root's direct children. Read from the file because genBlockFile()
# reads the same file to partition the model.
set subprob_ids := {read "subprobs.data" as "<1s>"};

param cap0 := 1;

set choices := { <"20048","k1">, <"20048","k2">, <"20048","k3">, <"20048","k4">, <"20038","y1">, <"20038","y2"> };

param choice_cost[choices] :=
  <"20048","k1"> -17005,
  <"20048","k2"> -41006,
  <"20048","k3"> -59004,
  <"20048","k4"> -49000,
  <"20038","y1"> 1,
  <"20038","y2"> 4;

# The shared row touches leaf 20038 only, so leaf 20048's reduced costs are
# its own costs (phase II) or zero (phase I): the leaf solves the same MIP
# every round, which is what makes HiGHS's answer predictable.
param choice_use[choices] :=
  <"20048","k1"> 0,
  <"20048","k2"> 0,
  <"20048","k3"> 0,
  <"20048","k4"> 0,
  <"20038","y1"> 1,
  <"20038","y2"> 0;

# The block rows' weights and each variable's upper bound.
param choice_w[choices] :=
  <"20048","k1"> 17,
  <"20048","k2"> 41,
  <"20048","k3"> 59,
  <"20048","k4"> 49,
  <"20038","y1"> 1,
  <"20038","y2"> 1;

param choice_ub[choices] :=
  <"20048","k1"> 3,
  <"20048","k2"> 2,
  <"20048","k3"> 3,
  <"20048","k4"> 2,
  <"20038","y1"> 1,
  <"20038","y2"> 1;

set blocks := { "20048", "20038" };
param block_rhs[blocks] := <"20048"> 100, <"20038"> 1;

# The interface columns. P0$<child>$<option> is the contract between the
# root and each child, matched by FULL NAME.
var P0[<s,c> in choices] integer >= 0 <= choice_ub[s,c];

# THE GUARD IS A DISTRIBUTION REQUIREMENT, NOT A FILTER (d2-dw-leaf-highs).
minimize total_cost:
  sum <s,c> in choices with <s> in subprob_ids do (choice_cost[s,c] * P0[s,c]);

#@begin_constraints
subto rmp_001: sum <s,c> in choices: (choice_use[s,c] * P0[s,c]) <= cap0;
#@end_constraints

include "L0_sub.zpl";
