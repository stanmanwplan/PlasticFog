# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# The BASE master for the conformance adversarials: pfe001's shape, reduced
# to the smallest flat price document that satisfies every rule of the family.
# Each case in this family is this file with ONE substitution; see the case's own
# README for which.

set subprob_ids := {read "subprobs.data" as "<1s>"};

param cap := read "rmp.data" as "1n" use 1 comment "#";

set choices := {read "choices.data" as "<1s,2s>" comment "#"};
param choice_cost[choices] := read "choices.data" as "<1s,2s> 3n" comment "#";
param choice_use [choices] := read "choices.data" as "<1s,2s> 4n" comment "#";

var PICK[choices] binary;

# THE OBJECTIVE IS SCOPED TO THIS LEVEL'S OWN IDS (Z30).  The guard is a
# DISTRIBUTION requirement, not a filter: the objective travels into every child
# as part of the stub, and without it a child's compiled model carries the other
# child's interface columns.
minimize total_cost:
  sum <s,c> in choices with <s> in subprob_ids do (choice_cost[s,c] * PICK[s,c]);

#@begin_constraints
subto rmp_001: sum <s,c> in choices: (choice_use[s,c] * PICK[s,c]) <= cap;

# THE ONE DEFECT.  A per-child row declared INSIDE the constraint region.
# Everything inside the region is what the master KEEPS and strips out of every
# child's stub (Z13), so a row in here is a COUPLING row and a coupling row is
# the master's -- which is what the rmp_* name means (Z29).  A sub* row here is
# routed to a child's block by the substring scan and constrains that child with
# a row the child's own model never declared.
subto sub000_009: forall <s> in subprob_ids with card({<s,c> in choices}) > 0 do
  sum <s,c> in choices: PICK[s,c] <= 1;
#@end_constraints

include "Child.zpl";
