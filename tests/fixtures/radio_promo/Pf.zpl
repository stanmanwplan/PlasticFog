# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# The radio station: the master of a price-directed decomposition over two
# studios that share one night engineer. The optimum is 7.
#
# A master model read from a file is named Pf.zpl.

# The service ids of this master's children. The same file tells the runtime
# which rows belong to which child, so the master reads the ids from it.
set subprob_ids := {read "subprobs.data" as "<1s>"};

# The shared resource: the engineer's hours in a night.
param engineer_hours := read "rmp.data" as "1n" use 1 comment "#";

# Each studio's formats, with what a format costs and the engineer-hours it
# takes.
set formats := {read "formats.data" as "<1s,2s>" comment "#"};

param format_cost [formats] := read "formats.data" as "<1s,2s> 3n" comment "#";
param format_hours[formats] := read "formats.data" as "<1s,2s> 4n" comment "#";

# AIR[s,f] is 1 when studio s broadcasts in format f.
var AIR[formats] integer >= 0 <= 2;

# PROMO[s] is 1 when studio s also records a promo: it earns 1 and takes one engineer hour.
var PROMO[subprob_ids] binary;

# The objective travels into every child's model. The guard keeps a child from
# carrying its sibling's columns.
minimize night_cost:
  sum <s,f> in formats with <s> in subprob_ids do (format_cost[s,f] * AIR[s,f])
  - sum <s> in subprob_ids do PROMO[s];

#@begin_constraints
# The one row the studios share. Rows between the markers stay at the master,
# and a row named rmp_* belongs to the master's own block.
subto rmp_001:
  sum <s,f> in formats: (format_hours[s,f] * AIR[s,f]) + sum <s> in subprob_ids: PROMO[s] <= engineer_hours;
#@end_constraints

# The child model, included by its file name on a line of its own.
include "studio_show.zpl";
