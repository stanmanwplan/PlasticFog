# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# pf004b -- robot A's RECOURSE model (a resource-directed SUBPROBLEM).
#
# CONTINUOUS BY RULE, NOT BY HABIT.  Every cut this model produces is derived
# from LP duality (docs/design/benders_cut_algebra.md section 1).  An integer
# column here would make the reported multipliers certify nothing about the
# value function, so the cuts would be INVALID rather than weak -- and an
# invalid cut is adopted by the master as a constraint and the answer reported
# as optimal.  problem.integer_resource_recourse refuses that at validation and
# again against the compiled model at setup.
#
# g1 and g2 are the LINKING columns.  They are the cell's slots seen from this
# side, and they are named in this model's own vocabulary rather than the
# master's -- the boundary's side_declaration entries pair g1<->y1 and g2<->y2,
# and the subproblem service is what translates in both directions.  The two
# vocabularies are deliberately DIFFERENT here so that the translation is
# exercised rather than accidentally correct.
#
# They are declared continuous even though the master will only ever send 0 or
# 1: their integrality lives in the MASTER's model, and an allocation fixes them
# by equal bounds.

var xa1 real >= 0;
var xa2 real >= 0;

var g1 real >= 0;
var g2 real >= 0;

minimize robot_a_cost: 3 * xa1 + 5 * xa2;

subto a_need_1: xa1 + 2 * g1 >= 4;
subto a_need_2: xa2 + g2 >= 3;
subto a_cap: xa1 + xa2 <= 5;


