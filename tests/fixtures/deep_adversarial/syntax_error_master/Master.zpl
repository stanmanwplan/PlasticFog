set CHOICES := { 1 .. 2 };
param price[CHOICES] := <1> 3, <2> 5;
var pick[CHOICES] real >= 0 <= 1;

minimize total: sum <c> in CHOICES : price[c] * pick[c];

#@begin_constraints
# THE ONE DEFECT: "<==" is not a Zimpl relational operator. "<=" is. It sits
# INSIDE the markers, so the stub a child is prefaced with does not carry it and
# only the MASTER's own unit fails -- which is the point of the case.
subto rmp_001_budget: sum <c> in CHOICES : pick[c] <== 1;
#@end_constraints
