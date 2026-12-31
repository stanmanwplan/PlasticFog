# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# BH-S generated fixture d3-dwdw-highs -- the level-1 price master's per-child block rows.
# MAINTAINED BY HAND: the generator's d3-dwdw-highs mid's per-child block rows plus sub000_009, the row leaf 10480 cannot meet.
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

# The leaf 10480 cannot price -- its row above asks for exactly one option and
# this one for at least two -- so it publishes a failure record that its mid
# (1048) relays. 1048 is a decimal prefix of 10480, so a relay guard that
# matched ids by substring would drop that record as the mid's own echo.
subto sub000_009: forall <s> in lv1_ids with s == "10480" and card({<s,c> in lv1_ch}) > 0 do
  sum <s,c> in lv1_ch: P1[s,c] >= 2;
