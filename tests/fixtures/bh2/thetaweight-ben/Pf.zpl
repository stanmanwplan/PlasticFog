# The resource root weighs the leaf's recourse 1000 to 1; an allocated unit costs it a ten-thousandth.
var y real >= 0 <= 10;
var pf_theta real >= 0;
minimize cell_cost: 0.0001 * y + 1000 * pf_theta;
subto theta_floor: pf_theta >= 0;
