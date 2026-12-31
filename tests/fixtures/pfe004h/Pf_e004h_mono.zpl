# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# pf004b -- THE ORACLE.  The hand-flattened monolith, per the standing
# procedure: the cell master and BOTH robot recourse models written as one
# model, with the linking variables substituted for their master-side names.
#
# It is solved by the vendored solver directly, with no decomposition, no
# services and no cuts, so its answer is independent of everything the
# distributed run does.  This is the fixture's oracle; the N5a standalone
# loop's hand-enumerated 40 is a CROSS-CHECK on it, not a substitute for it.
#
# THE FLATTENING, line by line:
#   robot A's g1,g2  ->  y1,y2      (the cell_to_robot_a side_declarations)
#   robot B's g1,g2  ->  z1,z2      (the cell_to_robot_b side_declarations)
#   pf_theta         ->  dropped, and the robots' own objectives added instead
#
# pf_theta is DROPPED rather than set to zero, and that is the point of the
# flattening: the epigraph variable exists only because the master cannot see
# the recourse.  A monolith can, so it pays the real cost.
#
# HAND ENUMERATION (the arithmetic, shown):
#   Robot A needs xa1 >= 4 - 2*y1 and xa2 >= 3 - y2, with xa1 + xa2 <= 5.
#     y1 = 0  ->  xa1 >= 4 and xa2 >= 3  ->  sum >= 7 > 5   INFEASIBLE
#     (y1,y2) = (1,1) -> xa1 >= 2, xa2 >= 2, sum 4 <= 5
#                     -> cost 3*2 + 5*2 = 16
#     (y1,y2) = (1,0) -> xa1 >= 2, xa2 >= 3, sum 5 <= 5
#                     -> cost 3*2 + 5*3 = 21
#   Robot B is identical in z.
#   So y1 = z1 = 1 in every feasible solution, and shared_slot allows at most
#   one of y2, z2:
#     (y2,z2) = (0,0):  slots 1+1     = 2,  recourse 21 + 21 = 42  ->  44
#     (y2,z2) = (1,0):  slots 1+1+1   = 3,  recourse 16 + 21 = 37  ->  40
#     (y2,z2) = (0,1):  slots 1+1+1   = 3,  recourse 21 + 16 = 37  ->  40
#     (y2,z2) = (1,1):  refused by shared_slot
#
#   MINIMUM 40, attained twice (the instance is symmetric in the two robots).
#
# WHY THE OPTIMUM IS NOT THE SUM OF THE INDEPENDENT MINIMA, which is what makes
# this a decomposition test rather than an arithmetic one: each robot alone
# would take BOTH its slots (recourse 16 against 21, for one extra slot -- a
# saving of 4 for a cost of 1), so the uncoordinated pair costs 4 + 16 + 16 =
# 36 and violates shared_slot.  36 is unreachable; 40 is the price of the
# contention.

var y1 binary;
var y2 binary;
var z1 binary;
var z2 binary;

var xa1 real >= 0;
var xa2 real >= 0;
var xb1 real >= 0;
var xb2 real >= 0;

minimize total_cost:
      y1 + y2 + z1 + z2
    + 3 * xa1 + 5 * xa2
    + 3 * xb1 + 5 * xb2;

subto shared_slot: y2 + z2 <= 1;

subto a_need_1: xa1 + 2 * y1 >= 4;
subto a_need_2: xa2 + y2 >= 3;
subto a_cap: xa1 + xa2 <= 5;

subto b_need_1: xb1 + 2 * z1 >= 4;
subto b_need_2: xb2 + z2 >= 3;
subto b_cap: xb1 + xb2 <= 5;
