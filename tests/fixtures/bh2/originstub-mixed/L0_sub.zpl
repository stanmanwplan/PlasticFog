# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# bh2 fixture originstub-mixed -- the root's per-child block rows.
# midres-cap's L0_sub.zpl with the stub written `<= 1` (midres-cap's first
# draft; see README). The root may now buy NO column from the mid, which is
# legal only if the origin is feasible for the mid's block -- and it is not:
# the mid's leaf needs g1 = y >= 1. DIP's IP check accepted the origin (every
# lambda 0, recomposed to y = 0) as the root's incumbent before any column
# existed.

subto sub000_001: forall <s> in subprob_ids with card({<s,c> in choices}) > 0 do
  sum <s,c> in choices: P0[s,c] <= 1;
