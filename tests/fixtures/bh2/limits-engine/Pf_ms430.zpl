# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# bh2 fixture limits-engine -- the ROOT price master over ONE
# slow leaf (highs and symphony: 4 x 30, optimum 1).
#
# The leaf's block is a MARKET SPLIT instance in its minimum-deviation form
# (Cornuejols-Dawande: 4 rows, 30 binary columns, coefficients uniform in
# [0, 99] from Python's random.Random(7), right-hand sides floor(row sum / 2),
# integer deviations). x = 0 with the deviations absorbing every row is
# always feasible, so an engine stopped at any time holds an incumbent. The
# LP bound is 0 and the optimum is not, which is what makes branch and bound
# slow to PROVE it.
#
# The root pays for nothing but the deviations, and its one rmp_ row never
# binds: the leaf's pricing problem IS the market split, every round.

set subprob_ids := {read "subprobs.data" as "<1s>"};

set I := {1..4};
set J := {1..30};

param a[I*J] :=
  <1,1> 41, <1,2> 19, <1,3> 50, <1,4> 83, <1,5> 6, <1,6> 9, <1,7> 68, <1,8> 12,
  <1,9> 46, <1,10> 74, <1,11> 7, <1,12> 64, <1,13> 27, <1,14> 4, <1,15> 11, <1,16> 55,
  <1,17> 53, <1,18> 8, <1,19> 30, <1,20> 11, <1,21> 70, <1,22> 54, <1,23> 7, <1,24> 72,
  <1,25> 15, <1,26> 28, <1,27> 80, <1,28> 80, <1,29> 74, <1,30> 7,
  <2,1> 73, <2,2> 74, <2,3> 50, <2,4> 6, <2,5> 28, <2,6> 5, <2,7> 71, <2,8> 17,
  <2,9> 37, <2,10> 53, <2,11> 18, <2,12> 69, <2,13> 15, <2,14> 73, <2,15> 39, <2,16> 71,
  <2,17> 87, <2,18> 23, <2,19> 13, <2,20> 74, <2,21> 73, <2,22> 81, <2,23> 24, <2,24> 47,
  <2,25> 12, <2,26> 70, <2,27> 91, <2,28> 8, <2,29> 72, <2,30> 7,
  <3,1> 79, <3,2> 26, <3,3> 63, <3,4> 87, <3,5> 68, <3,6> 54, <3,7> 99, <3,8> 40,
  <3,9> 59, <3,10> 74, <3,11> 58, <3,12> 46, <3,13> 38, <3,14> 31, <3,15> 23, <3,16> 89,
  <3,17> 99, <3,18> 31, <3,19> 10, <3,20> 73, <3,21> 38, <3,22> 67, <3,23> 63, <3,24> 43,
  <3,25> 93, <3,26> 57, <3,27> 36, <3,28> 77, <3,29> 9, <3,30> 15,
  <4,1> 65, <4,2> 53, <4,3> 21, <4,4> 96, <4,5> 43, <4,6> 19, <4,7> 62, <4,8> 53,
  <4,9> 5, <4,10> 85, <4,11> 9, <4,12> 97, <4,13> 71, <4,14> 73, <4,15> 40, <4,16> 43,
  <4,17> 88, <4,18> 44, <4,19> 76, <4,20> 63, <4,21> 74, <4,22> 58, <4,23> 8, <4,24> 11,
  <4,25> 34, <4,26> 60, <4,27> 89, <4,28> 85, <4,29> 8, <4,30> 7;

param b[I] := <1> 582, <2> 690, <3> 822, <4> 770;

var X[subprob_ids * J] binary;
var SP[subprob_ids * I] integer >= 0;
var SM[subprob_ids * I] integer >= 0;

minimize deviation:
  sum <s,i> in subprob_ids * I: (SP[s,i] + SM[s,i]);

#@begin_constraints
subto rmp_001: sum <s,j> in subprob_ids * J: X[s,j] <= card(J);
#@end_constraints

include "L0_ms.zpl";
