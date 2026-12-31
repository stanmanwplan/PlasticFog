# The resource root EARNS 1 for each unit it allocates, and nothing of its own bounds y from above: only the
# leaf's rows do.
var y real >= 0;
var pf_theta real >= 0;
minimize cell_cost: -1 * y + pf_theta;
subto theta_floor: pf_theta >= 0;
