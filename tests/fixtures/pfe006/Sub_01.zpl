#============================================
#
#                DESCRIPTION
#
#============================================

# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# Sub_01.zpl -- the root's per-child block rows for THE FARM FIXTURE pfe006.
#
# Included by Pf_e006.zpl. Every row here is indexed by the child service id, so
# genBlockFile() reads that id out of the row name and assigns the row to that
# child's block. Nothing here is named rmp_*, so nothing here lands in block 0.
#
# WHAT THE BLOCK IS, GEOMETRICALLY, AND WHY THE FIXTURE IS HAND-SOLVABLE. With
# `sum PICK == 1` and 0 <= PICK <= 1 continuous, each child's feasible set is a
# UNIT SIMPLEX and its extreme points are exactly the unit vectors -- one per
# option. So a child's pricing problem "minimise the folded reduced cost over my
# block" is "pick my single cheapest option under the prices I was sent", its
# answer is always one option at weight 1, and the sequence of answers as the
# coupling dual moves is the lower convex hull of that child's (usage, cost)
# points. That is the whole of README.md s3, and it is why a six-round
# Dantzig-Wolfe trace can be written out by hand without a solver.
#
# The `with card(...) > 0` guard is carried for the same reason Pf_003m's copy
# carries it: subprobs.data is a per-service-id collection filled with every
# subproblem service id in the DOCUMENT, and an id with no choices would compile
# to `sum over an empty set == 1`, which Zimpl refuses with
#
#   *** Error 106: Empty LHS, constraint trivially violated
#
# It is a no-op on this flat topology, where both ids do have choices. It is
# kept rather than dropped so this fixture stays copy-compatible with the
# nested ones and cannot acquire that failure by a later edit.

#============================================
#
#                 CONSTRAINTS
#
#============================================

subto sub000_001: forall <s> in subprob_ids with card({<s,c> in choices}) > 0 do
  sum <s,c> in choices: PICK[s,c] == 1;
