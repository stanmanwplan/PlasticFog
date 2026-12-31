# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# The master of a flat price document with two leaf children, pfe001's shape.
# The interface columns PICK are declared binary, so each child's compiled
# block -- this file's declaration stub prefaced to Child.zpl -- declares
# integer columns. Nothing here is a defect: the case's one fact is the engine
# its document binds at child_a.
set subprob_ids := {read "subprobs.data" as "<1s>"};

param cap := read "rmp.data" as "1n" use 1 comment "#";

set choices := {read "choices.data" as "<1s,2s>" comment "#"};
param choice_cost[choices] := read "choices.data" as "<1s,2s> 3n" comment "#";
param choice_use [choices] := read "choices.data" as "<1s,2s> 4n" comment "#";

var PICK[choices] binary;

minimize total_cost:
  sum <s,c> in choices with <s> in subprob_ids do (choice_cost[s,c] * PICK[s,c]);

#@begin_constraints
subto rmp_001: sum <s,c> in choices: (choice_use[s,c] * PICK[s,c]) <= cap;
#@end_constraints

include "Child.zpl";
