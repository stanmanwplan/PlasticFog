set subprob_ids := {read "subprobs.data" as "<1s>"};
param budget := read "rmp.data" as "1n" use 1 comment "#";

# THE ONE DEFECT is the line below: nothing declared on this master or on any of
# its children arrives under the name "tariffs.data".
param tariff := read "tariffs.data" as "1n" use 1 comment "#";

set CHOICES := { 1 .. 2 };
param price[CHOICES] := <1> 3, <2> 5;
var pick[CHOICES] real >= 0 <= 1;

minimize total: sum <c> in CHOICES : (price[c] + tariff) * pick[c];

#@begin_constraints
subto rmp_001_budget: sum <c> in CHOICES : pick[c] <= budget;
#@end_constraints
