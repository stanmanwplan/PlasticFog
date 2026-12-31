# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# BH-S generated fixture probe-d3-narrow-bottom -- the level-1 price master's per-child block rows.
# MAINTAINED BY HAND: the generator's probe-d3-narrow-bottom mid's per-child block rows plus the slow part's rows.
# This copy is edited by hand from midtrunc-d3's (the slow part, marked
# below); generate.py does not produce it.
#
# One row per child, indexed by the child service id, so genBlockFile()
# reads that id out of the row name and assigns the row to that child's
# block. Nothing here is named rmp_*, so nothing here lands in block 0.
#
# THE `with card({...}) > 0` GUARD IS NOT DECORATION. A per-service-id
# collection carries every subproblem service id in the DOCUMENT, and an
# unguarded row over a foreign id is Zimpl's error 106 (empty LHS).

subto sub000_001: forall <s> in lv1_ids with card({<s,c> in lv1_ch}) > 0 do
  sum <s,c> in lv1_ch: P1[s,c] == 1;

# The slow part's rows, one equality per (child, row index), so
# every row's name carries the child's service id. Nothing here is named rmp_*.
subto sub000_002: forall <s,i> in lv1_leaf * WI do
  sum <j> in WJ: wg[i,j] * W[s,j] == wr[i];
