# The leaf covers what the allocation g leaves of a demand of 5 with x, at 0.5 a unit. x is capped at 3 BY ITS
# BOUND, not by a row: the leaf has a recourse iff g >= 2.
var x real >= 0 <= 3;
var g real >= 0;
minimize a_cost: 0.5 * x;
subto a_need: x + g >= 5;
