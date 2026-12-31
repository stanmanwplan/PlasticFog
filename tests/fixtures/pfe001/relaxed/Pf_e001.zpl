#============================================
#
#                DESCRIPTION
#
#============================================

# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# Pf_e001.zpl -- the ROOT master of the ENGINE lane pfe001. Oracle 6.0.
#
# THE SMALLEST DOCUMENT THAT CAN PROVE A PRICE SUBPROBLEM RAN ON A CHOSEN
# ENGINE. Flat, price-directed, two leaf subproblems, one coupling row:
#
#     app --> ovr --> root (RMP service 1038, priceMaster, dip)
#                       |                    |
#                       v                    v
#               A (Sub 10058, highs)  B (Sub 10048, highs)
#
# Both children bind solver.engine = highs. The root stays dip, because dip is
# pinned at a price master; no other engine is run there.
#
# WHY THE COUPLING BINDS, AND WHY THAT IS THE WHOLE POINT.
#
# Each child's own cheapest option consumes the single unit of shared capacity:
# A would take a1 (cost 1, use 1) and B would take b1 (cost 2, use 1), for a
# total use of 2 against a capacity of 1. Independent parallel solves therefore
# produce an INFEASIBLE pair, exactly as pf002's segment 8-7 contention and
# pf003m's shared resource do. Only coordinated pricing reaches 6.0.
#
# The uncoordinated sum of the per-child minima is 1 + 2 = 3, which is STRICTLY
# BETTER than the true optimum of 6.0 and is unreachable. That gap is what makes
# this a decomposition test rather than an arithmetic one: a run that failed to
# coordinate could not land on 6.0 by accident, and a run that priced nothing
# distributed could not either.
#
# THE ENUMERATION IS IN THE README, by hand, over all four combinations.

#============================================
#
#                SERVICE ID's
#
#============================================

# The root's two direct children, both leaves.
set subprob_ids := {read "subprobs.data" as "<1s>"};

#============================================
#
#                 STATE DATA
#
#============================================

# The shared resource the two children contend for.
param cap := read "rmp.data" as "1n" use 1 comment "#";

# Each child's options, with the cost the ROOT pays and the shared resource the
# option consumes. The original-cost arithmetic lives here, on the parent side,
# and is never sent down: a child receives folded reduced costs and nothing
# else.
set choices := {read "choices.data" as "<1s,2s>" comment "#"};

param choice_cost[choices] := read "choices.data" as "<1s,2s> 3n" comment "#";
param choice_use [choices] := read "choices.data" as "<1s,2s> 4n" comment "#";

#============================================
#
#             DECISION VARIABLES
#
#============================================

# The interface columns. These full names -- PICK$<child>$<option> -- are the
# contract between the root and each child.
var PICK[choices] real >= 0 <= 1;

#============================================
#
#                 OBJECTIVE
#
#============================================

# The `with <s> in subprob_ids` guard is a DISTRIBUTION REQUIREMENT, not a
# filter, for the reason Pf_003.zpl records at length: the objective travels
# into every child's model as part of the stub, and without the guard a child's
# compiled model would carry the OTHER child's interface columns as free
# binaries at zero cost. A local solver that set one of them would make this
# child's reply carry a value for a column belonging to the other child's
# block, and the RMP -- which maps replies by full name -- would fold it into
# the wrong block's proposal. It is a no-op at the master itself.
minimize total_cost:
  sum <s,c> in choices with <s> in subprob_ids do (choice_cost[s,c] * PICK[s,c]);

#============================================
#
#                 CONSTRAINTS
#
#============================================
#@begin_constraints
# The one coupling row. Rows named rmp_* are assigned to block 0 by
# genBlockFile(); everything else is assigned to its child's block by the
# service id embedded in the row name.
subto rmp_001: sum <s,c> in choices: (choice_use[s,c] * PICK[s,c]) <= cap;
#@end_constraints

#============================================
#
#                 SUBPROBLEMS
#
#============================================
include "Sub_01.zpl";
