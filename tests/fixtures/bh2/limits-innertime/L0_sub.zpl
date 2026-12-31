# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# bh2 fixture limits-innertime -- the root's stub of the mid's
# block: one row per child, indexed by its service id. A strict relaxation of
# the mid's subtree, as every mid stub is.

subto sub000_001: forall <s> in subprob_ids with <s> in mids do
  D[s] <= 1000;
