# (c) 2026 PlasticFog Technology Corp.
#
# Station 1's RECOURSE model in the nested_mixed example: the example's station_1_model.
# Of the shape of the generator's d3-dwben-cbc-clp resource leaf A; maintained by hand with the example.
#
# A's recourse is INFEASIBLE at g1 = 0 (4 > 1) and feasible at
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

subto a_need: xa + 3 * g1 >= 4;
subto a_cap:  xa <= 1;
