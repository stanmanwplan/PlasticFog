# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# pf005x -- robot R2's RECOURSE model (a resource-directed SUBPROBLEM of the
# MID, not of the root).
#
# CONTINUOUS BY RULE, NOT BY HABIT. Every cut this model produces is derived
# from LP duality (docs/design/benders_cut_algebra.md section 1). An integer
# column here would make the reported multipliers certify nothing about the
# value function, so the cuts would be INVALID rather than weak -- and an
# invalid cut is adopted by the master as a constraint and the answer reported
# as optimal. problem.integer_resource_recourse refuses that at validation and
# again against the compiled model at setup.
#
# g2 IS THE LINKING COLUMN, and it is spelled the SAME on both sides here.
# pf004b deliberately names its couplings differently (y1 <-> g2) to exercise
# the translation; this fixture deliberately shares the name, because the two
# facts worth proving are different: pf004b proves the translation works, and
# pf005x proves that a SHARED name is not a special case that quietly bypasses
# it. Both go through pf_FixVariablesByAllocation identically.
#
# THE FEASIBILITY FRONTIER, which is the whole reason this model exists:
#
#   g2 = 0  ->  x2 >= 3 and x2 <= 1  ->  INFEASIBLE
#   g2 = 1  ->  x2 >= 1 and x2 <= 1  ->  feasible, at x2 = 1 (recourse cost 1)
#
# So this robot alone rules out the mid's mode m1, and it does so through a
# FEASIBILITY cut -- there is no cost to report, only a refusal. That is what
# "pure-feasibility recourse" means in this fixture, and it is why the root's
# oracle moves from 4 to 5 purely because two robots exist.

var x2 real >= 0;

# The linking column. Declared continuous even though the master will only ever
# send 0 or 1: its integrality lives in the MASTER's model, and an allocation
# fixes it by equal bounds.
var g2 real >= 0;

# A real objective, because an LP needs one and because the optimality cuts it
# produces are the second half of the guarantee. Its value at the optimum is
# ZERO and it is paid by nobody: pf_theta carries no objective coefficient in
# the mid's master, so the recourse cost is computed, certified, installed as a
# cut, and correctly never charged.
minimize r2_cost: x2;

subto r2_need: x2 + 2 * g2 >= 3;
subto r2_cap:  x2 <= 1;


