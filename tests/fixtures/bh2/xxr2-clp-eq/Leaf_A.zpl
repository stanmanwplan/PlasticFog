# xxr2-clp-eq (the Clp arm). xxr2_highs_eq_ray's leaf with a_r1 made an
# EQUALITY: every row is '=', so no inequality multiplier votes on the ray's
# orientation and pf_FarkasRayFromSolver takes Clp's sign as it comes.
# Feasible iff 8 <= g <= 9 (x1 = g - 8 must lie in [0, 1]).
var x1 real >= 0;
var x2 real >= 0;
var g real >= 0;
minimize a_cost: x1;
subto a_r1: x1 - g == -8;
subto a_e2: 0.1*x1 + 0.1*x2 == 0.1;
