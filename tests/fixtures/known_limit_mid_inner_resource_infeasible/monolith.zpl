# Golden 6 (natural_language/mixed) assembled MONOLITHICALLY.
#
# The plant's master with its child template expanded over the document's ids,
# the mid's resource-master half, and both robot cells' recourse models merged in
# with pf_theta DROPPED.  The mid's own line_alloc objective and the cells' x
# costs are NOT part of the true objective: the epigraph carries a ZERO
# coefficient here (a price parent over a resource child is composed only with
# PURE-FEASIBILITY recourse), so the cells contribute feasibility and no cost.
# The linking symbols g_r1 and g_r2 are spelled the same on both sides.

set subprob_ids := {read "subprobs.data" as "<1s>"};
param slots := read "rmp.data" as "1n" use 1 comment "#";
set choices := {read "choices.data" as "<1s,2s>" comment "#"};
param choice_cost [choices] := read "choices.data" as "<1s,2s> 3n" comment "#";
param choice_slots[choices] := read "choices.data" as "<1s,2s> 4n" comment "#";

set mode_options := { <"1048","m1">, <"1048","m2"> };

var RUN[choices] binary;
var g_r1 binary;
var g_r2 binary;
var x1 real >= 0;
var x2 real >= 0;

minimize plant_cost:
  sum <s,c> in choices with <s> in subprob_ids do (choice_cost[s,c] * RUN[s,c]);

subto rmp_001:
  sum <s,c> in choices: (choice_slots[s,c] * RUN[s,c]) <= slots;

subto sub000_001: forall <s> in subprob_ids with card({<s,c> in choices}) > 0 do
  sum <s,c> in choices: RUN[s,c] == 1;

# the mid's resource-master half
subto line_rmp_001: sum <s,o> in mode_options: RUN[s,o] == 1;
subto line_rmp_002: g_r1 == sum <s,o> in mode_options with o == "m2": RUN[s,o];
subto line_rmp_003: g_r2 == sum <s,o> in mode_options with o == "m2": RUN[s,o];

# cell R1's recourse
subto r1_need: x1 + 2 * g_r1 >= 3;
subto r1_cap:  x1 <= 1;

# cell R2's recourse
subto r2_need: x2 + 3 * g_r2 >= 4;
subto r2_cap:  x2 <= 1;
