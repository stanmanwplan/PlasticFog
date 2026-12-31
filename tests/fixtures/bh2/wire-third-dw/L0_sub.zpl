# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# bh2 fixture wire-third-dw -- the level-0 price master's per-child block rows
# (d2-dw-leaf-highs's shape; README). One row per child, indexed by the child
# service id, so genBlockFile() assigns it to that child's block.
#
# Leaf 20048: 3 z == 1, so z = 1/3 (the LP's value, a double the float wire
# cannot hold). Leaf 20038: w == 1.

subto sub000_001: forall <s> in subprob_ids with card({<s,c> in choices}) > 0 do
  sum <s,c> in choices: choice_mul[s,c] * P0[s,c] == 1;
