# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# BH-S generated fixture d2-dw-leaf-highs -- the level-0 price master's per-child block rows.
# MAINTAINED BY HAND: the generator's d2-dw-leaf-highs per-child block rows plus sub000_002 on Q.
#
# One row per child, indexed by the child service id, so genBlockFile()
# reads that id out of the row name and assigns the row to that child's
# block. Nothing here is named rmp_*, so nothing here lands in block 0.
#
# THE `with card({...}) > 0` GUARD IS NOT DECORATION. A per-service-id
# collection carries every subproblem service id in the DOCUMENT, and an
# unguarded row over a foreign id is Zimpl's error 106 (empty LHS).

subto sub000_001: forall <s> in subprob_ids with card({<s,c> in choices}) > 0 do
  sum <s,c> in choices: P0[s,c] == 1;

subto sub000_002: forall <s> in subprob_ids with card({<s,c> in choices}) > 0 do
  Q[s] - sum <s,c> in choices: P0[s,c] >= -1;
