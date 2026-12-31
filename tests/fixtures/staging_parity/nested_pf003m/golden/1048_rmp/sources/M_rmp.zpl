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
#@begin_constraints
# M's inner coupling row. C1 taking p1 and C2 taking q1 at the same time is
# forbidden, which is exactly what the two children cannot decide alone. This
# row is what the inner master owns.
subto rmp_001: sum <s,c> in inner_choices with c == "p1" or c == "q1":
  CPICK[s,c] <= 1;

# Exactly one option is reported upward per pricing reply.
subto rmp_002: sum <m,o> in mid_options: PICK[m,o] == 1;

# The linking rows. Selecting an option forces every inner choice that option
# is made of. With rmp_002 (exactly one option) and Inner_Sub_01.zpl's
# sub000_001 (exactly one choice per child), this makes the reachable
# interface points exactly the option set minus whatever rmp_001 forbids: an
# inner combination that no option realizes leaves every PICK at 0 and
# violates rmp_002, so it is infeasible rather than silently reported.
#
# THESE ARE rmp_ ROWS, NOT sub_ ROWS, AND THAT IS THE DECOMPOSITION. Each one
# relates a MASTER variable (PICK) to a CHILD variable (CPICK), which is the
# definition of a coupling constraint: it cannot be solved inside one child's
# block because one of its variables does not belong to that block.
# genBlockFile() routes rmp_* rows to block 0, so naming them sub000_* would
# both push a master variable into a child's block and -- because the row name
# then carries the mid's own service id as well as a child's -- assign the row
# to whichever id the block generator's substring scan happened to hit first.
subto rmp_003: forall <m,o,s,c> in realize_rows do
  PICK[m,o] <= CPICK[s,c];
#@end_constraints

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
include "Inner_Sub_01.zpl";

