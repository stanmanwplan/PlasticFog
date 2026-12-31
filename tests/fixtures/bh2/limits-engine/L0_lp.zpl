# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# bh2 fixture limits-engine -- the slow LP leaf's block rows: one
# equality per (child, row index), so every row's name carries the child's
# service id. Nothing here is named rmp_*.

subto sub000_001: forall <s,i> in subprob_ids * I do
  sum <j> in J: g[i,j] * X[s,j] == r[i];
