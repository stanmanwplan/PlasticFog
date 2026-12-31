# The leaf can take at most 4 units: it has a recourse iff g <= 4, and its recourse costs nothing.
var x real >= 0;
var g real >= 0;
minimize a_cost: x;
subto a_room: x + g <= 4;
