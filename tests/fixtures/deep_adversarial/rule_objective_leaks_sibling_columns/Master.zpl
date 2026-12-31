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
# THE ONE DEFECT.  The `with <s> in subprob_ids` guard is GONE from the
# objective.  At the master this is a no-op -- subprob_ids holds every id in
# choices -- but the objective travels into EVERY child as part of the stub, and
# a child's own subprobs.data is narrowed to its own id (Z16).  So each child's
# compiled model now carries the OTHER child's PICK columns as free binaries
# with a non-zero objective coefficient.
#
# Zimpl keeps a column that carries a non-zero objective coefficient even when
# no row mentions it, the parent maps replies by FULL NAME, and the leaked column
# therefore folds into the WRONG block's proposal.  pf003m converged to 6.0
# against an oracle of 5.0 on exactly this defect (mid_node_runtime.md s4b.1,
# authoring defect 3).
minimize total_cost:
  sum <s,c> in choices do (choice_cost[s,c] * PICK[s,c]);

#@begin_constraints
subto rmp_001: sum <s,c> in choices: (choice_use[s,c] * PICK[s,c]) <= cap;
#@end_constraints

include "Child.zpl";
