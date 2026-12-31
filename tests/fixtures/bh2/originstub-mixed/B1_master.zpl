# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# bh2 fixture originstub-mixed (midres-cap's, copied) -- the level-1 RESOURCE master (a Benders master
# on the MID node 1048, over ONE leaf).
# Derived from tests/fixtures/bhs/d3-dwben-clp-highs (hand-edited; see README).
#
# The interface column y is the allocation g1 the leaf receives. The leaf is
# INFEASIBLE below g1 = 1, so round 1 (y = 0 under a zero or positive price)
# ends with a FEASIBILITY cut and no incumbent; round 2 (y = 1) is the first
# round in which every child answers feasible.
#
# pf_theta CARRIES A ZERO OBJECTIVE COEFFICIENT (the pure-feasibility rule).

set lv1_opts := { <"1048","y"> };

# INTERFACE. Priced by the level above; matched by full name.
var P0[lv1_opts] real >= 0 <= 1;

# LINKING. Published to the leaf as an allocation.
var g1 real >= 0 <= 1;

# THE EPIGRAPH. Bounded below at zero and NOT above.
var pf_theta real >= 0;

# The mid's own objective is replaced at run time by its parent's reduced
# costs; the zero coefficient states that it carries nothing of its own.
minimize lv1_alloc:
  sum <m,o> in lv1_opts: 0 * P0[m,o];

# At most one unit of y per pricing reply (y = 0 stays in the block).
subto rmp_001: sum <m,o> in lv1_opts: P0[m,o] <= 1;

# THE LINKING ROW. The interface column is the allocation.
subto rmp_002: g1 == sum <m,o> in lv1_opts: P0[m,o];

# Keeps pf_theta in a row as well as in the model.
subto theta_floor: pf_theta >= 0;
