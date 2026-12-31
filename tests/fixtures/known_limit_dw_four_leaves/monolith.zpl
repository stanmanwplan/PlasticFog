# Golden 9 (natural_language/flat_dw_engines) assembled MONOLITHICALLY.
#
# A flat price/DW document, so the monolith is the master's own Zimpl with the
# child template (plating_tank.zpl) expanded over the document's four ids -- the
# whole problem, since every leaf's model IS that template.

set subprob_ids := {read "subprobs.data" as "<1s>"};
param rinse_allowance := read "rmp.data" as "1n" use 1 comment "#";
set cycles := {read "cycles.data" as "<1s,2s>" comment "#"};
param cycle_cost [cycles] := read "cycles.data" as "<1s,2s> 3n" comment "#";
param cycle_rinse[cycles] := read "cycles.data" as "<1s,2s> 4n" comment "#";

var CYCLE[cycles] binary;

minimize plating_cost:
  sum <s,c> in cycles with <s> in subprob_ids do (cycle_cost[s,c] * CYCLE[s,c]);

subto rmp_001:
  sum <s,c> in cycles: (cycle_rinse[s,c] * CYCLE[s,c]) <= rinse_allowance;

subto sub000_001: forall <s> in subprob_ids with card({<s,c> in cycles}) > 0 do
  sum <s,c> in cycles: CYCLE[s,c] == 1;
