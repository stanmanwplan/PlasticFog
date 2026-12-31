#============================================
#
#                DESCRIPTION
#
#============================================

# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# The ROOT master of the INLINE lane pfi001. Oracle 8.0.
#
# THIS MODEL IS NOT A FILE. It is carried INLINE in Pfi_001.problem.json, which
# is what this fixture exists to prove: a document that names no model file at
# all still stages, compiles and solves. The graph builder defaults an inline
# master's source-code file name to Pf.zpl, which is the name the
# RMP service already hardcodes for its Pf.tbl/Pf.mps outputs and the name every
# file-sourced fixture installs its root model under.
#
#     app --> ovr --> root (RMP service 1038, priceMaster, dip)
#                       |                    |
#                       v                    v
#               A (Sub 10058)         B (Sub 10048)
#
# WHY THE COUPLING BINDS, AND WHY THAT IS THE WHOLE POINT.
#
# Each child's own cheapest option consumes more shared capacity than the pair
# can afford: A would take a1 (cost 2, use 3) and B would take b1 (cost 3,
# use 2), for a total use of 5 against a capacity of 3. Independent parallel
# solves therefore produce an INFEASIBLE pair, and the uncoordinated sum of the
# per-child minima is 2 + 3 = 5, which is STRICTLY BETTER than the true optimum
# of 8.0 and is unreachable. A run that failed to coordinate could not land on
# 8.0 by accident.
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
var PICK[choices] binary;

#============================================
#
#                 OBJECTIVE
#
#============================================

# The `with <s> in subprob_ids` guard is a DISTRIBUTION REQUIREMENT, not a
# filter: the objective travels into every child's model as part of the stub,
# and without the guard a child's compiled model would carry the OTHER child's
# interface columns as free binaries at zero cost. It is a no-op at the master
# itself.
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
# THE INCLUDE NAMES THE CHILD MODEL'S ID, not a file: an inline child model is
# staged into this master's compile under "<modelId>.zpl", so the
# document's own resources.models key IS the name to include. Z11: the file name
# is the quoted text and nothing else is on the line. Z10: it is not line 1.


#============================================
#
#                DESCRIPTION
#
#============================================

# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# The root's per-child block rows for the INLINE lane pfi001, carried INLINE in
# Pfi_001.problem.json.
#
# Included by the master as "pfi001_child.zpl" -- the model's own id in
# resources.models, which is the name the graph builder's default gives an inline child
# when it is staged into the master's compile. Nothing here is named rmp_*, so
# nothing here lands in block 0; every row is indexed by the child service id,
# so genBlockFile() reads that id out of the row name and assigns the row to
# that child's block.
#
# The `with card(...) > 0` guard is carried for the same reason every other
# price fixture carries it: subprobs.data is a per-service-id collection filled
# with every subproblem service id in the DOCUMENT, and an id with no choices
# would compile to `sum over an empty set == 1`, which Zimpl refuses with
#
#   *** Error 106: Empty LHS, constraint trivially violated
#
# It is a no-op on this flat topology, where both ids do have choices.

#============================================
#
#                 CONSTRAINTS
#
#============================================

subto sub000_001: forall <s> in subprob_ids with card({<s,c> in choices}) > 0 do
  sum <s,c> in choices: PICK[s,c] == 1;


