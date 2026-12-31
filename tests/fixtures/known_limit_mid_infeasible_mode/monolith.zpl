# Golden 3 (natural_language/nested_price) assembled MONOLITHICALLY.
#
# The whole two-level price problem in one model: HQ's master with its child
# template expanded over the document's ids, the site's master half, and the
# site's own per-line block rows.  The site's NATIVE inner objective is NOT part
# of the true objective -- an inner campaign replaces it with the reduced costs
# arriving from HQ (the document's own line_plans.data note says so), so the
# monolithic objective is HQ's cost of the mode chosen.

set subprob_ids := {read "subprobs.data" as "<1s>"};
param slots := read "rmp.data" as "1n" use 1 comment "#";
set modes := {read "modes.data" as "<1s,2s>" comment "#"};
param mode_cost [modes] := read "modes.data" as "<1s,2s> 3n" comment "#";
param mode_slots[modes] := read "modes.data" as "<1s,2s> 4n" comment "#";

set site_ids   := {read "site_id.data" as "<1s>"};
set line_ids   := {read "line_ids.data" as "<1s>"};
set mode_options := {read "mode_options.data" as "<1s,2s>" comment "#"};
set line_plans := {read "line_plans.data" as "<1s,2s>" comment "#"};
set realize_rows := {read "realizes.data" as "<1s,2s,3s,4s>" comment "#"};

var MODE[modes] binary;
var PLAN[line_plans] binary;

minimize hq_cost:
  sum <s,m> in modes with <s> in subprob_ids do (mode_cost[s,m] * MODE[s,m]);

# HQ's coupling row
subto rmp_001:
  sum <s,m> in modes: (mode_slots[s,m] * MODE[s,m]) <= slots;

# HQ's per-child block row (site_block.zpl, expanded)
subto sub000_001: forall <s> in subprob_ids with card({<s,m> in modes}) > 0 do
  sum <s,m> in modes: MODE[s,m] == 1;

# the site's inner coupling row -- one crew chief
subto site_rmp_001:
  sum <s,p> in line_plans with p == "p1" or p == "q1": PLAN[s,p] <= 1;

# exactly one mode reported upward
subto site_rmp_002: sum <s,m> in mode_options: MODE[s,m] == 1;

# the linking rows: advertising a mode forces the plans it is made of
subto site_rmp_003: forall <s,m,l,p> in realize_rows do
  MODE[s,m] <= PLAN[l,p];

# the site's per-line block rows (line_block.zpl, expanded)
subto line_sub000_001: forall <s> in line_ids with card({<s,p> in line_plans}) > 0 do
  sum <s,p> in line_plans: PLAN[s,p] == 1;
