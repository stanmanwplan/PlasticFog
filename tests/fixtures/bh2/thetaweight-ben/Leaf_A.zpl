# The leaf covers what the allocation g leaves of a demand of 0.5 with x, at a millionth a unit.
var x real >= 0;
var g real >= 0;
minimize a_cost: 0.000001 * x;
subto a_need: x + g >= 0.5;
