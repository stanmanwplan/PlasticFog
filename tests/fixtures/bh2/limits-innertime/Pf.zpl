# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# bh2 fixture limits-innertime -- the ROOT price master (1038)
# over ONE mid (1048). The root pays for the mid's one interface column, the
# deviation D[1048] its subtree achieves, and nothing else; its rmp_ row never
# binds. The optimum is the leaf's market-split optimum, 3.

set subprob_ids := {read "subprobs.data" as "<1s>"};

# The mid, literally: the per-service-id collection carries every subproblem
# id in the document (the leaf 20048 too), and no column may be made for one
# that is not this root's child.
set mids := {"1048"};

var D[mids] real >= 0 <= 1000;

minimize total_deviation: sum <s> in mids with <s> in subprob_ids do D[s];

#@begin_constraints
subto rmp_001: sum <s> in mids: D[s] <= 1000;
#@end_constraints

include "L0_sub.zpl";
