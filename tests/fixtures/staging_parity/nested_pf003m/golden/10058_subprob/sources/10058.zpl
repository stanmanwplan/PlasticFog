#============================================
#
#                DESCRIPTION
#
#============================================

# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# Pf_003.zpl -- the ROOT master of the nested scenario pf003m. Oracle 5.0.
#
# The root couples exactly two children through one shared-capacity row:
#
#   * L     (a LEAF subproblem, service 10058)
#   * M     (a MID: a subproblem here, a master to C1 and C2 -- service 1048)
#
# From the root's side the two are indistinguishable, and that is the point.
# The root prices both through the identical code path, keyed by decision
# variable full name; whether a child answers by solving directly (L) or by
# running its own inner pricing campaign (M) is the child's business. The root
# model therefore needs no mid-specific authoring at all.
#
# WHY THE COUPLING BINDS. Each child's own cheapest option consumes the shared
# resource: M would take m2 (cost 2, use 1) and L would take l1 (cost 1, use 1)
# for a total use of 2 against a capacity of 1. Independent parallel solves
# therefore produce an INFEASIBLE pair, exactly as pf002's segment 8-7
# contention does. Only coordinated pricing reaches the true optimum of 5.0
# (M takes m2, L takes l2). This is what makes the lane a decomposition test
# rather than an arithmetic test.
#
# Five decision variables, six feasible combinations: every optimum here is
# hand-checkable by enumeration, and the hand enumeration is reproduced in
# docs/design/mid_node_runtime.md.

#============================================
#
#                SERVICE ID's
#
#============================================

# The root's direct children. 1048 is M's SUB-half id, which by the v1
# one-service rule is also M's own service id; 10058 is the leaf L.
set subprob_ids := {read "subprobs.data" as "<1s>"};

#============================================
#
#                 STATE DATA
#
#============================================

# The shared resource the two children contend for.
param cap := read "rmp.data" as "1n" use 1 comment "#";

# Each child's options, with the cost the ROOT pays and the shared resource the
# option consumes. The original-cost math lives here, on the parent side, and
# is never sent down: a child receives folded reduced costs and nothing else.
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
var PICK[choices] binary;

#============================================
#
#                 OBJECTIVE
#
#============================================

# THE `with <s> in subprob_ids` GUARD IS A DISTRIBUTION REQUIREMENT, NOT A
# FILTER. The objective travels into every child's model as part of the stub,
# and Zimpl keeps a column that carries a non-zero objective coefficient even
# when no row of that child mentions it. Without the guard, L's compiled model
# would hold M's interface columns PICK$1048$*, free binaries at zero cost
# after L zeroes its objective for pricing -- and if the local solver set one
# of them, L's reply would carry a value for a column that belongs to M's
# block. The RMP maps replies by full name, so that column would map cleanly
# and be folded into the WRONG block's proposal. Scoping the objective to the
# ids of this level's own children is what keeps each child's model closed
# over its own columns. It is a no-op at the master itself, where the
# per-service-id collection is the whole document.
minimize total_cost:
  sum <s,c> in choices with <s> in subprob_ids do (choice_cost[s,c] * PICK[s,c]);

#============================================
#
#                 CONSTRAINTS
#
#============================================

#============================================
#
#                 SUBPROBLEMS
#
#============================================


#============================================
#
#                DESCRIPTION
#
#============================================

# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# Sub_01.zpl -- the root's per-child block rows for pf003m.
#
# Included by Pf_003.zpl. Every row here is indexed by the child service id, so
# genBlockFile() reads that id out of the row name and assigns the row to that
# child's block. Nothing in this file is named rmp_*, so nothing here lands in
# block 0.
#
# WHY THE `with` GUARD IS NOT DECORATION. subprobs.data is a per-service-id
# collection, and the builder fills one with every subproblem service id in the
# DOCUMENT -- here {1048, 10038, 10048, 10058}, which includes M's two children
# even though the ROOT has no options for them. Without the guard those two ids
# would each generate `sum over an empty set == 1`, and Zimpl refuses the model
# with
#
#   *** Error 106: Empty LHS, constraint trivially violated
#
# The guard keeps a row only for an id that actually has choices in this
# level's data, which is the definition of "a child of this master" expressed
# in the data the master already has. It is a no-op for a flat topology, where
# every subproblem service id in the document is a child of the one root.
# Inner_Sub_01.zpl carries the same guard for the same reason.

#============================================
#
#                 CONSTRAINTS
#
#============================================

subto sub000_001: forall <s> in subprob_ids with card({<s,c> in choices}) > 0 do
  sum <s,c> in choices: PICK[s,c] == 1;


