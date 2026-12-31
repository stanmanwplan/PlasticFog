# z_A(ga) = max(10 - ga, 4 - 0.25 ga, 0): three pieces, kinks at ga = 8 and ga = 16.
var xa real >= 0;
var ga real >= 0;
minimize a_cost: xa;
subto a_r1: xa + ga >= 10;
subto a_r2: xa + 0.25*ga >= 4;
