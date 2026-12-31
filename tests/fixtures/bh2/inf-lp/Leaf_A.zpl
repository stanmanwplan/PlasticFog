# z(g) = min -x s.t. x <= g  =  -g  (a recourse that is a REVENUE: negative everywhere)
var x real >= 0;
var g real >= 0;
minimize a_gain: -x;
subto cap: x - g <= 0;
subto need: x >= 20;
