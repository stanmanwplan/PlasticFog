# xxv1-float: every price-wire value is an IDL float.
set subprob_ids := {read "subprobs.data" as "<1s>"};
param cap0 := 1000000000;
set names := { <"20048","q">, <"20038","r"> };
var Q[names] integer >= 0 <= 1000000000;
minimize total_cost: sum <s,c> in names with <s> in subprob_ids do (Q[s,c]);
#@begin_constraints
subto rmp_001: sum <s,c> in names: Q[s,c] <= cap0;
#@end_constraints
include "L0_sub.zpl";
