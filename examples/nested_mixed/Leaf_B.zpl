# (c) 2026 PlasticFog Technology Corp.
#
# Station 2's RECOURSE model in the nested_mixed example: the example's station_2_model.
# Of the shape of the generator's d3-dwben-cbc-clp resource leaf B; maintained by hand with the example.
#
# B is feasible at EITHER allocation. It exists so the shape carries
# two resource boundaries rather than one, and so an asymmetric result
# is a defect rather than a property of the fixture.
#
# CONTINUOUS BY RULE, NOT BY HABIT. Every cut this model produces is derived
# from LP duality; an integer column here would make the reported multipliers
# certify nothing, so the cuts would be INVALID rather than weak.

var xb real >= 0;

# The linking column. Declared continuous even though the master will only
# ever send 0 or 1: its integrality lives in the MASTER's model, and an
# allocation fixes it by equal bounds.
var g2 real >= 0;

# A real objective, because an LP needs one. Under a PRICE parent its value
# is computed, certified, installed as a cut, and correctly never charged.
minimize leaf_b_cost: xb;

subto b_need: xb + 2 * g2 >= 1;
subto b_cap:  xb <= 1;
