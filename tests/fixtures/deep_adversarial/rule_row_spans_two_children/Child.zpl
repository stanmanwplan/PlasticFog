# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# The BASE per-child rows.  Every row here is indexed by the child service id, so
# the block generator reads that id out of the row name and assigns the row to
# that child's block.  Nothing here is named rmp_*.

subto sub000_001: forall <s> in subprob_ids with card({<s,c> in choices}) > 0 do
  sum <s,c> in choices: PICK[s,c] == 1;

# THE ONE DEFECT.  This row is indexed over the CROSS PRODUCT of the child ids,
# so each generated row's compiled full name carries TWO different child service
# ids -- and it is named sub000_*, not rmp_*.  Z22's scan assigns it to whichever
# id it reaches FIRST in subprobs.data order, so the row constrains one child and
# not the other and the model solves a different problem with no error at all.
#
# It is the exact defect mid_node_runtime.md s4b.1 measured and repaired by
# RENAMING the row to rmp_003 -- see pf003m/M_rmp.tbl, whose rmp_003 rows carry
# two ids on purpose and are correct because of the name.
#
# The row itself is redundant (both sides sum to 1 by sub000_001), so the model
# stays feasible and the ONLY thing wrong with this document is the name.
set id_pairs := { <s,t> in subprob_ids * subprob_ids with s < t };

subto sub000_002: forall <s,t> in id_pairs do
  (sum <s,c> in choices: PICK[s,c]) + (sum <t,c> in choices: PICK[t,c]) <= 2;
