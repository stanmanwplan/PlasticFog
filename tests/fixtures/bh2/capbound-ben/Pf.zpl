# The resource root: it pays 1 for each unit it allocates and theta for the leaf's recourse.
var y real >= 0 <= 10;
var pf_theta real >= 0;
minimize cell_cost: y + pf_theta;
subto theta_floor: pf_theta >= 0;
