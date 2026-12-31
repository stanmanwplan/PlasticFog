# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# BH-S generated fixture probe-d3-narrow-bottom -- the level-1 price master (the DEEP BOTTOM: this is where x1 dies).
# MAINTAINED BY HAND: the generator's probe-d3-narrow-bottom mid master plus the slow part below.
# This copy is edited by hand from midtrunc-d3's (the slow part, marked
# below); generate.py does not produce it.
#
# THE BOTTOM OF THE CASCADE. Option x1 is realized by (A:p1, B:q1) and
# the coupling row rmp_001 forbids p1 and q1 together, so x1 has NO
# realization and the reachable interface set is {x2, x3}. That is the
# fact the root has never seen and cannot see, and it is what a correct
# composition has to carry all the way up.
#
# THE NATIVE OBJECTIVE BELOW IS DELIBERATELY NON-ZERO AND DELIBERATELY WRONG
# for pricing, exactly as pf003m's M_rmp.zpl carries a deliberate 10.0: an
# inner campaign must set the objective to the arriving reduced costs on
# matched interface columns and 0.0 on every other column, and a native cost
# of all zeros would make a failure to do so invisible. It is absent from
# every oracle.
#
# DECLARATION ORDER IS LOAD-BEARING: the interface columns are declared
# BEFORE the inner ones (pf003m's M_rmp.zpl header states why).

# This level's per-service-id collection: the whole document at the mid,
# narrowed to the recipient at each child.
set lv1_ids := {read "l1_ids.data" as "<1s>"};

param cap1 := 0;

# The mid's OWN options, as the level above sees them. The mid's service id
# is spelled into the set so Zimpl emits the interface columns under the
# full names the parent prices.
set lv1_opts := { <"1048","x1">, <"1048","x2">, <"1048","x3"> };

set lv1_ch := { <"20048","p1">, <"20048","p2"> };

param lv1_cost[lv1_ch] :=
  <"20048","p1"> 11,
  <"20048","p2"> 0;

param lv1_use[lv1_ch] :=
  <"20048","p1"> 1,
  <"20048","p2"> 0;

# Which inner choices an option is made of. Selecting an option FORCES
# every choice that option is made of (rmp_003 below).
set lv1_rel := { <"1048","x1","20048","p1">, <"1048","x2","20048","p2">, <"1048","x3","20048","p2"> };

# INTERFACE, priced from above; matched by full name.
# THE SLOW PART of leaf 20048's block -- a dense equality LP
# coupled to nothing (300 rows x 600 columns, costless, so every column the leaf
# prices carries it at no cost and the hand optimum is midtrunc-d3's 3).
# Coefficients a quadratic hash of the row and column numbers in [-100, 100];
# every row's right-hand side is its row sum, so W = 1 is feasible; bounds
# [0, 10]. The leaf's highs MIP verb takes about 2.5 s per pricing solve on the
# block with it (2540-2550 ms measured).
set WI := {1..300};
set WJ := {1..600};
param wg[<i,j> in WI*WJ] :=
  (((i * i * 7919 + j * j * 6271 + i * j * 104729 + i * 31 + j * 17) mod 10007) mod 201) - 100;
param wr[<i> in WI] := sum <j> in WJ: wg[i,j];

# Indexed by the leaves lv1_ch names, not by lv1_ids, which reads the mid's own
# id at the mid (midtrunc-d3's sub000_001 filters it out the same way).
set lv1_leaf := proj(lv1_ch, <1>);

var W[lv1_leaf * WJ] real >= 0 <= 10;

var P0[lv1_opts] binary;

# INNER, never priced from above; zeroed by the injection.
var P1[lv1_ch] binary;

minimize lv1_obj:
  sum <s,c> in lv1_ch with <s> in lv1_ids do (lv1_cost[s,c] * P1[s,c]);

#@begin_constraints
# This level's own coupling row -- what the two children cannot decide alone.
subto rmp_001: sum <s,c> in lv1_ch: (lv1_use[s,c] * P1[s,c]) <= cap1;

# Exactly one option is reported upward per pricing reply.
subto rmp_002: sum <m,o> in lv1_opts: P0[m,o] == 1;

# THE LINKING ROWS, and they ARE the decomposition: each relates a MASTER
# variable to a CHILD variable, which is the definition of a coupling row.
# They are rmp_* rows deliberately -- naming them sub_* would push a master
# variable into a child's block.
subto rmp_003: forall <m,o,s,c> in lv1_rel do P0[m,o] <= P1[s,c];
#@end_constraints

include "L1_sub.zpl";
