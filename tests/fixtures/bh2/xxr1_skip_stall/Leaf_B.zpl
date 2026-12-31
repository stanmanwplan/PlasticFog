# z_B(gb) = 6 - gb, linear (its linearization is exact everywhere).
var xb real >= 0;
var gb real >= 0;
minimize b_cost: xb;
subto b_r1: xb + gb >= 6;
