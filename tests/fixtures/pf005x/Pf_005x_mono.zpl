# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# pf005x -- THE ORACLE. The hand-flattened monolith, by the standing procedure.
#
# Every level of the factory shape written as one model: the root's two
# children and its shared-capacity row, the mid's option/linking rows, and both
# robots' recourse rows. Nothing is decomposed, so nothing about the answer
# depends on the decomposition being right -- which is the only property that
# makes this an oracle.
#
# TWO DELIBERATE OMISSIONS, and both follow from PURE-FEASIBILITY RECOURSE:
#
#   * pf_theta is DROPPED rather than zeroed. The epigraph exists only because
#     a Benders master cannot see the recourse; a monolith can, so it needs no
#     surrogate for it.
#   * the robots' own objectives (x1, x2) are NOT in this objective. In the
#     distributed system pf_theta carries a zero objective coefficient, so the
#     recourse cost is certified by the cuts and charged to nobody. A monolith
#     that charged it would be solving a DIFFERENT problem and would return a
#     different number -- and the mismatch would be read as a decomposition
#     defect rather than as the oracle's own error. x1 and x2 remain as
#     FEASIBILITY variables, which is exactly the role they play distributed.
#
# THE ARITHMETIC, BY HAND.
#
#   Robot R1: x1 + 2*g1 >= 3, x1 <= 1.  g1 = 0 needs x1 >= 3 > 1: INFEASIBLE.
#             g1 = 1 needs x1 >= 1, feasible at x1 = 1 -- a recourse cost of 1
#             that NOBODY PAYS, because pf_theta carries no objective
#             coefficient. The optimality cut certifying it is still derived,
#             still sent and still installed.
#   Robot R2: identical in g2.
#   Linking:  g1 = g2 = [mode m2 chosen].
#   Therefore mode m1 is infeasible, and PICK_m2 = 1 in every feasible solution.
#
#   With PICK_m2 = 1 the mid consumes no shared capacity, so L is free to take
#   its cheap option l1 (cost 1, use 1) against cap 1.
#
#     (m1, l1)  use 2 > 1                      -- infeasible (capacity)
#     (m1, l2)  cost 1 + 3 = 4                 -- infeasible (robots)
#     (m2, l1)  cost 4 + 1 = 5, use 1          -- FEASIBLE
#     (m2, l2)  cost 4 + 3 = 7, use 0          -- feasible
#
#   MINIMUM 5.0, at (m2, l1), and unique.
#
# 4 IS THE NEAR MISS. It is what (m1, l2) would cost, it is feasible for the
# root's own rows alone, and it is exactly the answer a mid that ignored its
# robots would produce. The oracle and the near miss differ, which is what
# makes the objective check evidence about the composition and not just about
# arithmetic.
#
# Note that the root's replication row (Sub_01.zpl's sub000_002) is NOT
# reproduced here. It asserts m1's infeasibility; this model DERIVES it, from
# the robots. That the two agree is the point -- the replication is a
# consequence stated for the substitution path, not an extra assumption.

var PICK_m1 binary;
var PICK_m2 binary;
var PICK_l1 binary;
var PICK_l2 binary;

var g1 binary;
var g2 binary;

var x1 real >= 0;
var x2 real >= 0;

minimize total_cost: 1 * PICK_m1 + 4 * PICK_m2 + 1 * PICK_l1 + 3 * PICK_l2;

# The root's shared-capacity row: only m1 and l1 consume it.
subto cap: PICK_m1 + PICK_l1 <= 1;

# One option per child.
subto one_m: PICK_m1 + PICK_m2 == 1;
subto one_l: PICK_l1 + PICK_l2 == 1;

# The mid's linking rows.
subto g1_link: g1 == PICK_m2;
subto g2_link: g2 == PICK_m2;

# The robots' recourse.
subto r1_need: x1 + 2 * g1 >= 3;
subto r1_cap:  x1 <= 1;
subto r2_need: x2 + 2 * g2 >= 3;
subto r2_cap:  x2 <= 1;
