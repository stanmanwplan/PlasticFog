# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# bh2 fixture limits-engine -- the slow leaf's block rows: one
# market-split row per (child, row index), so every row's name carries the
# child's service id and genBlockFile() assigns it to that child's block.
# Nothing here is named rmp_*, so nothing here lands in block 0.

subto sub000_001: forall <s,i> in subprob_ids * I do
  sum <j> in J: a[i,j] * X[s,j] + SP[s,i] - SM[s,i] == b[i];
