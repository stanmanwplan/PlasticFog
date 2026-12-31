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

