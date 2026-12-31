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

