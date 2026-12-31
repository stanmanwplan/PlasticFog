var y1 binary;
var y2 binary;
var pf_theta real >= 0;

minimize cell_cost: y1 + y2 + pf_theta;

#@begin_constraints
subto shared_slot: y1 + y2 <= 1;
subto theta_floor: pf_theta >= 0;
#@end_constraints
