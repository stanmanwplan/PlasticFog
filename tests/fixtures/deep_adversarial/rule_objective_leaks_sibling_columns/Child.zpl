# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# The BASE per-child rows.  Every row here is indexed by the child service id, so
# the block generator reads that id out of the row name and assigns the row to
# that child's block.  Nothing here is named rmp_*.

subto sub000_001: forall <s> in subprob_ids with card({<s,c> in choices}) > 0 do
  sum <s,c> in choices: PICK[s,c] == 1;
