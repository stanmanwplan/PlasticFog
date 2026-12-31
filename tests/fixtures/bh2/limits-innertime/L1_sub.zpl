# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# bh2 fixture limits-innertime -- the leaf's block rows at level
# 2: one market-split row per (child, row index), each name carrying the
# child's service id. Nothing here is named rmp_*.

subto sub000_001: forall <s,i> in lv1_ids * I with <s> in leaf_ids do
  sum <j> in J: a[i,j] * X[s,j] + SP[s,i] - SM[s,i] == b[i];
