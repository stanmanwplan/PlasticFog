#============================================
#
#                DESCRIPTION
#
#============================================

# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# M_rmp.zpl -- the MID node's INNER MASTER.
#
# M is a mid: a subproblem to the root and a master to C1 and C2. This file is
# the master half's model. It carries three things, and the separation matters:
#
#   1. The INTERFACE columns (PICK$<mid>$<option>). These are the columns the
#      ROOT prices. Their names are the contract between the two levels -- the
#      root sends reduced costs keyed by these full names, and the mid matches
#      on them. Nothing else is interface.
#   2. M's own INNER decomposition over C1 and C2 (CPICK$<child>$<choice>),
#      which is what makes M a master rather than a leaf.
#   3. M's inner COUPLING rows, which are what make the inner problem a real
#      Dantzig-Wolfe problem instead of two independent picks.
#
# THE SELF-CONTAINED MASTER-HALF CONVENTION (every mid master obeys it).
# This file DECLARES the interface columns itself. The mid's runtime compiles
# exactly this source plus its children's generated stubs -- it never splices
# the parent's stub of M into it. That is what makes the mid's inner model a
# single well-defined object, and the builder's interface-closure rule
# (topology.mid_interface_unresolved) is what proves the two levels agree on
# the names: every variable the parent's stub of M declares must also be
# declared here. See docs/design/mid_node_runtime.md section 4.0.
#
# THE NATIVE OBJECTIVE BELOW IS DELIBERATELY NON-ZERO AND DELIBERATELY WRONG
# for pricing. The D8 ruling is that an inner campaign sets the objective to
# the arriving reduced costs on matched interface columns and 0.0 on EVERY
# other column. The 10.0 on CPICK$10048$p1 exists so that a run which failed
# to zero the native costs would pick a DIFFERENT option than a run which
# zeroed them correctly -- see tests/unit/pf_MidPricing_Tests.cpp, case A,
# where leaving 10.0 in place moves the argmin from m1 to m3. A native
# objective of all zeros would make that bug invisible.
#
# Variable count is 7 (3 interface + 4 inner), so every optimum in this file
# is hand-checkable by enumeration.
#
# DECLARATION ORDER IS LOAD-BEARING. PICK is declared before CPICK so that the
# interface columns occupy the first MPS columns. genBlockFile() classifies a
# variable as "global" when its full name carries none of the child service
# ids in subprobs.data, and a global encountered BEFORE any block variable is
# added to no block's reduced-cost index -- which is exactly right here,
# because the interface columns are M's own and are never priced downward.
# Declaring CPICK first would push PICK into every child's request under its
# ABBREVIATED name, which no child can map.

#============================================
#
#                SERVICE ID's
#
#============================================

# The mid's OWN service id. The mid's two halves are co-located by the v1
# one-service rule, so this single id is both "the service that answers for
# M's sub-half module" and "the service that runs M's inner campaign".
set mid_ids := {read "mid_id.data" as "<1s>"};

# M's children: C1 and C2.
#
# This is a PER-SERVICE-ID collection under its own name rather than the
# document-wide subprobs.data, and the distinction is what makes a hierarchy
# work. The builder fills a per-service-id collection with EVERY subproblem
# service id in the document, and the OverallProblem listener narrows it to the
# recipient when it publishes to a subproblem service. So at M this set is the
# whole document ({1048, 10038, 10048, 10058}) and at C1 it is {10048} -- which
# is precisely the pair of readings the rows below need. The `with` guard on
# the per-child row in Inner_Sub_01.zpl is what makes the wide reading safe.
set inner_ids := {read "inner_ids.data" as "<1s>"};

#============================================
#
#                 STATE DATA
#
#============================================

# The mid's options as the ROOT sees them. One of these is what a pricing
# reply selects.
set mid_options := {read "mid_options.data" as "<1s,2s>" comment "#"};

# Each child's local choices.
set inner_choices := {read "inner_choices.data" as "<1s,2s>" comment "#"};

# Which inner choices a mid option is made of. realizes[o,c] = 1 means option
# o requires inner choice c. Every option names exactly one choice per child.
set realize_rows := {read "realizes.data" as "<1s,2s,3s,4s>" comment "#"};

# The native inner cost. Present so the zeroing ruling is observable; see the
# header.
param inner_cost[inner_choices] :=
  read "inner_choices.data" as "<1s,2s> 3n" comment "#";

#============================================
#
#             DECISION VARIABLES
#
#============================================

# INTERFACE. Priced by the root; matched by full name. Declared FIRST -- see
# the declaration-order note in the header.
var PICK[mid_options] binary;

# INNER. Never priced by the root; must be zeroed by the injection.
var CPICK[inner_choices] binary;

#============================================
#
#                 OBJECTIVE
#
#============================================

# THE `with <s> in inner_ids` GUARD IS A DISTRIBUTION REQUIREMENT, NOT A
# FILTER -- the same rule Pf_003.zpl's objective states at the root level.
# Without it the 10.0 native cost on CPICK$10048$p1 would keep that column
# alive in C2's compiled model, and a C2 reply that happened to set it would
# map into M's column for a variable that belongs to C1's block.
minimize mid_inner:
  sum <s,c> in inner_choices with <s> in inner_ids do (inner_cost[s,c] * CPICK[s,c]);

#============================================
#
#                 CONSTRAINTS
#
#============================================

#============================================
#
#                SUBPROBLEMS
#
#============================================

# One include per child template, exactly as the root model does it. The
# OverallProblem listener strips this line when it builds the stub it sends to
# C1 and C2 and appends each child's own copy of the included file, so the row
# below exists once at M (for both children) and once at each child (for
# itself alone).


#============================================
#
#                DESCRIPTION
#
#============================================

# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# Inner_Sub_01.zpl -- the MID's per-child block rows for pf003m.
#
# Included by M_rmp.zpl. It is the inner-level counterpart of Sub_01.zpl: at M
# it expands to one row per child (C1 and C2), and at each child it expands to
# that child's row alone, because the per-service-id collection inner_ids.data
# is narrowed to the recipient when the OverallProblem listener publishes to a
# subproblem service.
#
# WHY THE `with` GUARD IS NOT DECORATION. A per-service-id collection carries
# every subproblem service id in the DOCUMENT, not the ids of one master's
# children -- at M that is {1048, 10038, 10048, 10058}, which includes M's own
# sub-half id and the root's other leaf. Without the guard those two ids would
# each generate `sum over an empty set == 1`, and Zimpl refuses the model with
#
#   *** Error 106: Empty LHS, constraint trivially violated
#
# The guard keeps a row only for an id that actually has choices in this
# level's data, which is the definition of "a child of this master" expressed
# in the data the master already has. The root's Sub_01.zpl carries the same
# guard for the same reason.

#============================================
#
#                 CONSTRAINTS
#
#============================================

subto sub000_001: forall <s> in inner_ids with card({<s,c> in inner_choices}) > 0 do
  sum <s,c> in inner_choices: CPICK[s,c] == 1;


