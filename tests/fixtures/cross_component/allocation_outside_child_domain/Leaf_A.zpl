# The leaf covers what the allocation g leaves of a demand of 5 with x, at 0.5 a unit; x is capped at 3 and g is
# authored in [0, 1], so no allocation the leaf accepts leaves it a recourse (x + g <= 4 < 5).
var x real >= 0 <= 3;
var g real >= 0 <= 1;
minimize a_cost: 0.5 * x;
subto a_need: x + g >= 5;
