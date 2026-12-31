# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# bh2 fixture limits-engine -- the ROOT price master over ONE
# slow leaf (cbc: 5 x 34, optimum 2).
#
# The leaf's block is a MARKET SPLIT instance in its minimum-deviation form
# (Cornuejols-Dawande: 5 rows, 34 binary columns, coefficients uniform in
# [0, 99] from Python's random.Random(3), right-hand sides floor(row sum / 2),
# integer deviations). x = 0 with the deviations absorbing every row is
# always feasible, so an engine stopped at any time holds an incumbent. The
# LP bound is 0 and the optimum is not, which is what makes branch and bound
# slow to PROVE it.
#
# The root pays for nothing but the deviations, and its one rmp_ row never
# binds: the leaf's pricing problem IS the market split, every round.

set subprob_ids := {read "subprobs.data" as "<1s>"};

set I := {1..5};
set J := {1..34};

param a[I*J] :=
  <1,1> 30, <1,2> 75, <1,3> 69, <1,4> 16, <1,5> 47, <1,6> 77, <1,7> 60, <1,8> 80,
  <1,9> 74, <1,10> 8, <1,11> 77, <1,12> 1, <1,13> 60, <1,14> 33, <1,15> 70, <1,16> 29,
  <1,17> 24, <1,18> 91, <1,19> 60, <1,20> 69, <1,21> 70, <1,22> 60, <1,23> 50, <1,24> 81,
  <1,25> 19, <1,26> 29, <1,27> 81, <1,28> 19, <1,29> 66, <1,30> 49, <1,31> 94, <1,32> 1,
  <1,33> 85, <1,34> 99,
  <2,1> 8, <2,2> 20, <2,3> 97, <2,4> 75, <2,5> 5, <2,6> 38, <2,7> 99, <2,8> 3,
  <2,9> 34, <2,10> 60, <2,11> 76, <2,12> 92, <2,13> 49, <2,14> 91, <2,15> 54, <2,16> 50,
  <2,17> 93, <2,18> 73, <2,19> 56, <2,20> 17, <2,21> 46, <2,22> 12, <2,23> 4, <2,24> 17,
  <2,25> 63, <2,26> 27, <2,27> 33, <2,28> 86, <2,29> 55, <2,30> 99, <2,31> 80, <2,32> 38,
  <2,33> 53, <2,34> 64,
  <3,1> 49, <3,2> 73, <3,3> 44, <3,4> 68, <3,5> 74, <3,6> 52, <3,7> 74, <3,8> 29,
  <3,9> 43, <3,10> 87, <3,11> 3, <3,12> 35, <3,13> 77, <3,14> 85, <3,15> 89, <3,16> 20,
  <3,17> 89, <3,18> 41, <3,19> 69, <3,20> 73, <3,21> 72, <3,22> 13, <3,23> 91, <3,24> 83,
  <3,25> 27, <3,26> 81, <3,27> 73, <3,28> 34, <3,29> 36, <3,30> 15, <3,31> 8, <3,32> 61,
  <3,33> 81, <3,34> 61,
  <4,1> 11, <4,2> 44, <4,3> 8, <4,4> 52, <4,5> 19, <4,6> 2, <4,7> 37, <4,8> 54,
  <4,9> 98, <4,10> 53, <4,11> 15, <4,12> 5, <4,13> 77, <4,14> 78, <4,15> 97, <4,16> 5,
  <4,17> 48, <4,18> 91, <4,19> 75, <4,20> 42, <4,21> 70, <4,22> 35, <4,23> 64, <4,24> 30,
  <4,25> 4, <4,26> 39, <4,27> 0, <4,28> 9, <4,29> 13, <4,30> 76, <4,31> 68, <4,32> 4,
  <4,33> 25, <4,34> 52,
  <5,1> 37, <5,2> 78, <5,3> 33, <5,4> 19, <5,5> 88, <5,6> 5, <5,7> 43, <5,8> 40,
  <5,9> 46, <5,10> 17, <5,11> 48, <5,12> 48, <5,13> 58, <5,14> 66, <5,15> 49, <5,16> 82,
  <5,17> 76, <5,18> 87, <5,19> 71, <5,20> 13, <5,21> 79, <5,22> 64, <5,23> 34, <5,24> 55,
  <5,25> 81, <5,26> 92, <5,27> 91, <5,28> 30, <5,29> 38, <5,30> 55, <5,31> 33, <5,32> 66,
  <5,33> 38, <5,34> 70;

param b[I] := <1> 926, <2> 883, <3> 955, <4> 700, <5> 915;

var X[subprob_ids * J] binary;
var SP[subprob_ids * I] integer >= 0;
var SM[subprob_ids * I] integer >= 0;

minimize deviation:
  sum <s,i> in subprob_ids * I: (SP[s,i] + SM[s,i]);

#@begin_constraints
subto rmp_001: sum <s,j> in subprob_ids * J: X[s,j] <= card(J);
#@end_constraints

include "L0_ms.zpl";
