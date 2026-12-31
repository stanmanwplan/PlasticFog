# The master: declarations, then its own rows inside the markers, then the
# includes. Everything outside the markers travels to every child (Z13).
set CHOICES := { 1 .. 2 };
param price[CHOICES] := <1> 3, <2> 5;
var pick[CHOICES] real >= 0 <= 1;

# THE ONE DEFECT: the contract is minimise-only (D2).
maximize total: sum <c> in CHOICES : price[c] * pick[c];

#@begin_constraints
subto rmp_001_budget: sum <c> in CHOICES : pick[c] <= 1;
#@end_constraints

include "Child.zpl";
