# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# bh2 fixture limits-innertime -- the MID's price master (1048).
#
# The mid buys its parent ONE number, D[1048]: the deviation its child's
# market split achieves (rmp_001: D >= the child's total deviation). Its
# child 20048 owns a market-split block in minimum-deviation form (4 rows,
# 26 binary columns, coefficients uniform in [0, 99] from Python's
# random.Random(7), right-hand sides floor(row sum / 2), integer deviations),
# so the deviation reaches the child's pricing problem as a cost through the
# dual of rmp_001, and every inner round prices the market split itself:
# about 4 s of HiGHS per unlimited solve, optimum 3. The mid's inner
# campaign therefore runs well past a 2 s cap unless something caps it.

set lv1_ids := {read "l1_ids.data" as "<1s>"};
set mid_ids := {"1048"};
# The leaf this mid owns, literally (midtrunc-d3's lv1_ch): the per-service-id
# collection lv1_ids carries the mid's own id as well, and no column or row of
# the leaf may be generated for it.
set leaf_ids := {"20048"};

set I := {1..4};
set J := {1..26};

param a[I*J] :=
  <1,1> 41, <1,2> 19, <1,3> 50, <1,4> 83, <1,5> 6, <1,6> 9, <1,7> 68, <1,8> 12,
  <1,9> 46, <1,10> 74, <1,11> 7, <1,12> 64, <1,13> 27, <1,14> 4, <1,15> 11, <1,16> 55,
  <1,17> 53, <1,18> 8, <1,19> 30, <1,20> 11, <1,21> 70, <1,22> 54, <1,23> 7, <1,24> 72,
  <1,25> 15, <1,26> 28,
  <2,1> 80, <2,2> 80, <2,3> 74, <2,4> 7, <2,5> 73, <2,6> 74, <2,7> 50, <2,8> 6,
  <2,9> 28, <2,10> 5, <2,11> 71, <2,12> 17, <2,13> 37, <2,14> 53, <2,15> 18, <2,16> 69,
  <2,17> 15, <2,18> 73, <2,19> 39, <2,20> 71, <2,21> 87, <2,22> 23, <2,23> 13, <2,24> 74,
  <2,25> 73, <2,26> 81,
  <3,1> 24, <3,2> 47, <3,3> 12, <3,4> 70, <3,5> 91, <3,6> 8, <3,7> 72, <3,8> 7,
  <3,9> 79, <3,10> 26, <3,11> 63, <3,12> 87, <3,13> 68, <3,14> 54, <3,15> 99, <3,16> 40,
  <3,17> 59, <3,18> 74, <3,19> 58, <3,20> 46, <3,21> 38, <3,22> 31, <3,23> 23, <3,24> 89,
  <3,25> 99, <3,26> 31,
  <4,1> 10, <4,2> 73, <4,3> 38, <4,4> 67, <4,5> 63, <4,6> 43, <4,7> 93, <4,8> 57,
  <4,9> 36, <4,10> 77, <4,11> 9, <4,12> 15, <4,13> 65, <4,14> 53, <4,15> 21, <4,16> 96,
  <4,17> 43, <4,18> 19, <4,19> 62, <4,20> 53, <4,21> 5, <4,22> 85, <4,23> 9, <4,24> 97,
  <4,25> 71, <4,26> 73;

param b[I] := <1> 462, <2> 645, <3> 697, <4> 666;

var D[mid_ids] real >= 0 <= 1000;
var X[leaf_ids * J] binary;
var SP[leaf_ids * I] integer >= 0;
var SM[leaf_ids * I] integer >= 0;

# The objective travels into the leaf's compile, so it names the leaf's own
# columns only (Z30); at run time the mid's objective is the parent's reduced
# costs on D[1048] anyway (the D8 zeroing).
minimize lv1_obj: sum <s,i> in leaf_ids * I with <s> in lv1_ids do (SP[s,i] + SM[s,i]);

#@begin_constraints
subto rmp_001: forall <m> in mid_ids do
  D[m] - sum <s,i> in leaf_ids * I: (SP[s,i] + SM[s,i]) >= 0;
#@end_constraints

include "L1_sub.zpl";
