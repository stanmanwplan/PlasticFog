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
#@end_constraints

include "Child.zpl";
