# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# pf004b -- THE ROBOT CELL. The cell master (the resource-directed MASTER half).
#
# A cell buys capability slots for two robots and pays whatever recourse the
# robots then need. y1/y2 are robot A's two slots, z1/z2 are robot B's; the
# cell can afford only ONE of the two second slots, which is the row that makes
# this a decomposition problem rather than two independent ones.
#
# pf_theta IS THE EPIGRAPH VARIABLE and it is DECLARED HERE, in the model, which
# is the preferred of the two routes pf_BendersMaster::setup supports.  The
# boundary also carries a side_declaration entry keyed "epigraph"; the model
# declaration wins, and pf004b exists partly to prove that precedence rather
# than assert it.
#
# WHAT THE MASTER DOES NOT KNOW.  It holds no copy of either robot's recourse
# model.  Its whole picture of recourse is pf_theta plus the cuts the robots
# send, which is exactly why a wrong cut is adopted rather than detected -- see
# docs/design/benders_cut_algebra.md.

var y1 binary;
var y2 binary;
var z1 binary;
var z2 binary;

# Bounded below at zero and NOT above.  An epigraph variable with a finite
# upper bound would cap the recourse the master is willing to see, and the loop
# would converge to a bound the cuts never justified.
var pf_theta real >= 0;

minimize cell_cost: y1 + y2 + z1 + z2 + pf_theta;

# THE SHARED SLOT.  Without this row the two robots are independent and each
# takes its own cheapest slot pair; with it, one of them must do without.
subto shared_slot: y2 + z2 <= 1;

# Keeps pf_theta in a row as well as in the objective, so the compiled MPS
# carries it as a column under every Zimpl emission path rather than only when
# the objective happens to place it there.
subto theta_floor: pf_theta >= 0;

