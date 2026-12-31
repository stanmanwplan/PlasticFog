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

