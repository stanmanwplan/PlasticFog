#============================================
#
#                DESCRIPTION
#
#============================================

# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# Sub_01.zpl -- the root's per-child block rows for the engine lane pfe001.
#
# Included by Pf_e001.zpl. Every row here is indexed by the child service id, so
# genBlockFile() reads that id out of the row name and assigns the row to that
# child's block. Nothing here is named rmp_*, so nothing here lands in block 0.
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

