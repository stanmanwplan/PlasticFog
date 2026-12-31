# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# bh2 fixture originstub-mixed (midres-cap's, copied) -- the resource leaf 20048 -- its RECOURSE model.
# Copied unchanged in substance from tests/fixtures/bhs/d3-dwben-clp-highs/Leaf_A.zpl.
# (hand-maintained copy; see README)
#
# A's recourse is INFEASIBLE at g1 = 0 (3 > 1) and feasible at
# g1 = 1. This leaf alone is what rules out the mid's option x1, and it
# does so through a FEASIBILITY cut -- there is no cost to report, only
# a refusal.
#
# CONTINUOUS BY RULE, NOT BY HABIT. Every cut this model produces is derived
# from LP duality; an integer column here would make the reported multipliers
# certify nothing, so the cuts would be INVALID rather than weak.

var xa real >= 0;

# The linking column. Declared continuous even though the master will only
# ever send 0 or 1: its integrality lives in the MASTER's model, and an
# allocation fixes it by equal bounds.
var g1 real >= 0;

# A real objective, because an LP needs one. Under a PRICE parent its value
# is computed, certified, installed as a cut, and correctly never charged.
minimize leaf_a_cost: xa;

subto a_need: xa + 2 * g1 >= 3;
subto a_cap:  xa <= 1;
