var xa real >= 0;
var g1 real >= 0;

minimize robot_cost: 3 * xa;

subto a_need: xa + 2 * g1 >= 4;
subto a_cap:  xa <= 5;
