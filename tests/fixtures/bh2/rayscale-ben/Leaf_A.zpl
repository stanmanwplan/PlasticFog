# feasible iff g <= 9.  Every Farkas certificate has r_G > 0 on a_r1 and r_E in [-20 r_G, -10 r_G) on a_e2.
var x1 real >= 0;
var x2 real >= 0;
var g real >= 0;
minimize a_cost: x1;
subto a_r1: x1 + g >= 10;
subto a_e2: 0.0000001*x1 <= 0.0000003;
