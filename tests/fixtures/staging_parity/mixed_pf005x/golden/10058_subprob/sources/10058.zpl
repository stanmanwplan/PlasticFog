#============================================
#
#                DESCRIPTION
#
#============================================

# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# Pf_005x.zpl -- the ROOT master of the FACTORY SHAPE, scenario pf005x.
# Oracle 5.0.
#
# THE SHAPE. A price-directed root over two children:
#
#   * L  (a LEAF price subproblem, service 10058)
#   * M  (a MID, service 1048) -- a price subproblem here, and a
#        RESOURCE-DIRECTED master to two robots below it
#
# THE ROOT DOES NOT KNOW THAT, AND MUST NOT. Nothing in this file mentions
# Benders, cuts, allocations, robots or recourse; there is no authoring hook
# for a child's paradigm and there is deliberately nowhere one could be added.
# The root prices both children through the identical code path, keyed by
# decision-variable full name, and receives a column from each. Whether a child
# answers by solving directly (L), by running an inner Dantzig-Wolfe campaign
# (pf003m's M), or by running a Benders loop over two robots (this M) is the
# child's business. That is the DCP composition invariant, and the pf005x lane
# asserts it from the outside by requiring this service's own log to contain no
# resource vocabulary at all.
#
# WHY THE COUPLING BINDS, AND WHY THE ROBOTS MATTER.
#
# The root's own arithmetic prefers M's mode m1: it is cheap (1) and it uses
# the shared resource (1). Read at this level alone the optimum is (m1, l2) at
# a total of 4.
#
#   4 IS THE WRONG ANSWER, AND IT IS THE ANSWER A BROKEN COMPOSITION GIVES.
#
# Mode m1 provides no capacity to either robot, and each robot then needs more
# throughput than it can produce -- so m1 is INFEASIBLE for reasons that exist
# only two levels down, in models this file has never seen and the root service
# never receives. M discovers that through its own Benders loop, its robots
# answer with feasibility cuts, and the column M returns is therefore always
# m2. The root's optimum is (m2, l1) at 5.0.
#
# A mid that ignored its robots would return m1, and the root would report 4
# -- confidently, and with every participation count green. That gap between 4
# and 5 is what makes this lane a composition test rather than an arithmetic
# one, and it is the same property pf003m gets from its shared-capacity row and
# pf004b from its shared slot.
#
# Four decision variables and six combinations: every optimum here is
# hand-checkable by enumeration, and the enumeration is in the fixture's
# problem.json metadata and in docs/design/mixed_composition.md.

#============================================
#
#                SERVICE ID's
#
#============================================

# The root's direct children. 1048 is M's SUB-half id, which by the v1
# one-service rule is also M's own service id; 10058 is the leaf L. Read from
# the file because genBlockFile() reads the same file to partition the model.
set subprob_ids := {read "subprobs.data" as "<1s>"};

#============================================
#
#                 STATE DATA
#
#============================================

# LITERAL, not read from data files. pf004b established that a fixture whose
# numbers are small enough to enumerate by hand is better served by literals
# than by a data-distribution exercise it is not testing; the root still needs
# subprobs.data above because the block generator reads that particular file.

# The shared resource the two children contend for.
param cap := 1;

# Each child's options, with the cost the ROOT pays and the shared resource the
# option consumes. The original-cost math lives here, on the parent side, and
# is never sent down: a child receives folded reduced costs and nothing else.
set choices := { <"1048","m1">, <"1048","m2">, <"10058","l1">, <"10058","l2"> };

param choice_cost[choices] :=
  <"1048","m1">  1,
  <"1048","m2">  4,
  <"10058","l1"> 1,
  <"10058","l2"> 3;

param choice_use[choices] :=
  <"1048","m1">  1,
  <"1048","m2">  0,
  <"10058","l1"> 1,
  <"10058","l2"> 0;

#============================================
#
#             DECISION VARIABLES
#
#============================================

# The interface columns. These full names -- PICK$<child>$<option> -- are the
# contract between the root and each child. M's master-half model declares the
# same names, which is what the builder's interface-closure rule checks.
var PICK[choices] binary;

#============================================
#
#                 OBJECTIVE
#
#============================================

# THE `with <s> in subprob_ids` GUARD IS A DISTRIBUTION REQUIREMENT, NOT A
# FILTER, and the reasoning is Pf_003.zpl's unchanged: the objective travels
# into every child's model as part of the stub, and Zimpl keeps a column that
# carries a non-zero objective coefficient even when no row of that child
# mentions it. Without the guard, L's compiled model would hold M's interface
# columns as free binaries at zero cost, and a value L's local solver happened
# to set would map cleanly into the WRONG block's proposal.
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
# Sub_01.zpl -- the root's per-child block rows for pf005x.
#
# Included by Pf_005x.zpl. Every row here is indexed by the child service id,
# so genBlockFile() reads that id out of the row name and assigns the row to
# that child's block. Nothing here is named rmp_*, so nothing here lands in
# block 0.
#
# The `with card(...) > 0` guards are the pf003m guards, unchanged and for the
# unchanged reason: subprobs.data is a per-service-id collection filled with
# every subproblem service id in the DOCUMENT, so without a guard an id with no
# options at this level would generate `sum over an empty set == 1` and Zimpl
# would refuse the model with "Error 106: Empty LHS".

#============================================
#
#                 CONSTRAINTS
#
#============================================

subto sub000_001: forall <s> in subprob_ids with card({<s,c> in choices}) > 0 do
  sum <s,c> in choices: PICK[s,c] == 1;

#---------------------------------------------------------------------------
# THE REPLICATION ROW, AND WHY A FIXTURE THAT CLAIMS THE PARENT KNOWS NOTHING
# CONTAINS ONE.
#
# Mode m1 is infeasible, and the reason lives two levels down: it gives neither
# robot any capacity, and each robot then needs more throughput than it can
# produce. The root cannot DERIVE that -- it holds no robot model -- and the
# main pf005x lane depends on it not deriving it, because a root that already
# knew would make M's Benders loop unnecessary and the lane would prove nothing.
#
# This row does not derive it. It ASSERTS it, as replicated data, and it exists
# for exactly one purpose: the DEGRADE lane.
#
# Ruling P3 (DESIGN_FAILURE_POLICY.md) is explicit that Substitute is sound for
# a block whose data is REPLICATED and unsound for a block whose data lives only
# on the remote node. pf005x-degrade kills robot R1, M aborts, and the root
# resolves block M by its configured Substitute policy -- DIP prices the block
# locally with CBC, using the rows below. Without this row that local pricing
# would choose m1, the run would report 4, and the lane would have proved that
# Substitute silently produces a confidently wrong answer.
#
# So the fixture SETS Substitute and EARNS it in the same place. The row is the
# earning. It is inert in the main lane -- the root never re-checks a column a
# subproblem returned, so a distributed M's answer passes through untouched --
# and load-bearing only when the block is priced at home.
#
# It is stated in the ROOT's vocabulary (an option name), not the robots'. The
# root still holds no robot model, no capacity figure and no recourse; it holds
# one replicated fact about which of M's advertised modes it may assume.
#---------------------------------------------------------------------------
subto sub000_002:
  forall <s> in subprob_ids with card({<s,c> in choices with c == "m1"}) > 0 do
    sum <s,c> in choices with c == "m1": PICK[s,c] == 0;


