# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# pf004b -- robot B's RECOURSE model (a resource-directed SUBPROBLEM).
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
# master's -- the boundary's side_declaration entries pair g1<->z1 and g2<->z2,
# and the subproblem service is what translates in both directions.  The two
# vocabularies are deliberately DIFFERENT here so that the translation is
# exercised rather than accidentally correct.
#
# They are declared continuous even though the master will only ever send 0 or
# 1: their integrality lives in the MASTER's model, and an allocation fixes them
# by equal bounds.

# THE ONE DEFECT.  xb1 is BINARY where the recourse must be continuous.  The
# DOCUMENT still honestly selects clp, so Z43's document-level proxy -- which
# refuses an integer-capable ENGINE and "cannot see the model" -- has nothing to
# object to.  Only the compiled model reveals it, which is Z44.
var xb1 binary;
var xb2 real >= 0;

var g1 real >= 0;
var g2 real >= 0;

minimize robot_b_cost: 3 * xb1 + 5 * xb2;

subto b_need_1: xb1 + 2 * g1 >= 4;
subto b_need_2: xb2 + g2 >= 3;
subto b_cap: xb1 + xb2 <= 5;
