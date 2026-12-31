# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# bh2 fixture gap-highs-dw -- the level-0 price master's per-child block rows
# (d2-dw-leaf-highs's shape; README). One row per child, indexed by the
# child service id, so genBlockFile() assigns it to that child's block.
#
# Leaf 20048: 17 k1 + 41 k2 + 59 k3 + 49 k4 == 100 over the bounds 3,2,3,2
# has exactly two integer points, (0,1,1,0) and (3,0,0,1).
# Leaf 20038: y1 + y2 == 1.

subto sub000_001: forall <s> in subprob_ids with card({<s,c> in choices}) > 0 do
  sum <s,c> in choices: choice_w[s,c] * P0[s,c] == block_rhs[s];
