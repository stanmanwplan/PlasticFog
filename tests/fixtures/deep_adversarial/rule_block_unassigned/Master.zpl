# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# The BASE master for the conformance adversarials: pfe001's shape, reduced
# to the smallest flat price document that satisfies every rule of the family.
# Each case in this family is this file with ONE substitution; see the case's own
# README for which.

# THE ONE DEFECT.  The per-child id set is SPELLED INLINE instead of being read
# from subprobs.data, and no data resource supplies that file.  The model
# compiles perfectly well -- Zimpl needs no file for a literal set -- and then
# the BLOCK GENERATOR has nothing to scan: it opens subprobs.data by that exact
# name (m_SubIdsFileName = "subprobs.data") and refuses when it is absent.
#
# This is authoring_survey.md s5's gap 5 seen from the review side.  In a live
# RMP service it surfaces as "The RMP does not contain a block assignment", which
# the survey records "names neither the file nor the fix".  Reported here it
# names both.
set subprob_ids := {"10058", "10048"};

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
