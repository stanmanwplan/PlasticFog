# XX-R1 -- the per-child skip test against the TOTAL epigraph stalls the loop.
var ya real >= 0 <= 16;
var yb real >= 0 <= 3;
var pf_theta real >= 0;
minimize cell_cost: 0.6*ya + 2*yb + pf_theta;
subto theta_floor: pf_theta >= 0;
