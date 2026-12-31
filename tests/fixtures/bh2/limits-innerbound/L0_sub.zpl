# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# bh2 fixture midres-cap -- the root's per-child block rows.
# Derived from tests/fixtures/bhs/d3-dwben-clp-highs (hand-edited; see README).
#
# One row per child, indexed by the child service id: the root buys exactly
# one column from the mid, as every d3 fixture's stub says. `== 1` and not
# `<= 1`, deliberately: this row is the ROOT's local copy of the block, never
# sent to the mid (whose own master keeps y = 0 in its block), and with `<= 1`
# DIP's own IP check accepted the origin -- every lambda 0, recomposed to
# y = 0 -- as the root's incumbent before any column existed (measured:
# `gUB = 0.000` at p=0, then "stopping on bound. This LB= 1 Global UB= 0").

subto sub000_001: forall <s> in subprob_ids with card({<s,c> in choices}) > 0 do
  sum <s,c> in choices: P0[s,c] == 1;
