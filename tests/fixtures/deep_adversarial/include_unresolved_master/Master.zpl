set CHOICES := { 1 .. 2 };
param price[CHOICES] := <1> 3, <2> 5;
var pick[CHOICES] real >= 0 <= 1;

minimize total: sum <c> in CHOICES : price[c] * pick[c];

#@begin_constraints
subto rmp_001_budget: sum <c> in CHOICES : pick[c] <= 1;
#@end_constraints

# THE ONE DEFECT: no model in this document is sourced from
# "No_Such_Child.zpl", so nothing stages that name and the master's own compile
# cannot resolve the include. Z12: an include's filename is never compared with
# the child module's file name, so nothing refuses this before the compile.
include "No_Such_Child.zpl";
