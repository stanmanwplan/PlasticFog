# XX-R5 -- Zimpl's default lower bound 0 on pf_theta pins the epigraph above a NEGATIVE recourse.
var y real >= 0 <= 10;
var pf_theta real >= 0;
minimize cell_cost: 0.5*y + pf_theta;
subto theta_floor: pf_theta >= 0;
