# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# resource leaf A of two-ids-ben: neg-ben-bounded's
# leaf A, hosted by TWO explicit services [20048, 20058]. Its per_service_id
# collection leafa_ids.data is narrowed to each host's own id (Z16), so the
# two hosts compile DIFFERENT models: at 20058 the set `mine` holds "20058" and
# the model declares one INTEGER column w$20058, costed 1 over [0, 1] so it
# sits at 0 and is kept in the objective (Z44 refuses it); at 20048 the set
# holds "20048", the sum is empty and the model is neg-ben-bounded's leaf A.
#
# CONTINUOUS BY RULE: Benders cuts come from LP duality -- which is what the
# host 20058 breaks, on purpose.

set mine := { read "leafa_ids.data" as "<1s>" };

var xa1 real >= 0 <= 5;
var xa2 real >= 0 <= 5;

var g1 real >= 0;
var g2 real >= 0;

var w[{ <s> in mine with s == "20058" }] integer >= 0 <= 1;

minimize leaf_a_cost: -3 * xa1 - 6 * xa2 + sum <s> in mine with s == "20058": w[s];

subto a_need_1: xa1 + 2 * g1 >= 4;
subto a_need_2: xa2 + 1 * g2 >= 3;
subto a_cap:    xa1 + xa2 <= 5;
