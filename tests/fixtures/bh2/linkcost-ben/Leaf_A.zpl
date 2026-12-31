# The leaf's own model charges the allocated column: each unit of g costs it 2. What g leaves of a demand of 4
# is covered by x at 5 a unit.
var x real >= 0;
var g real >= 0;
minimize a_cost: 5 * x + 2 * g;
subto a_need: x + g >= 4;
