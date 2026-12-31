#============================================
#
#                DESCRIPTION
#
#============================================

# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# Pf_e006.zpl -- the ROOT master of THE FARM FIXTURE pfe006. Oracle -61.0.
#
# THE SMALLEST DOCUMENT ON WHICH SPECULATIVE FARMING CAN BE SHOWN TO PAY.
# Flat, price-directed, two LP-relaxed leaf subproblems, one coupling row:
#
#     app --> ovr --> root (RMP service 1038, priceMaster, dip)
#                       |                    |
#                       v                    v
#               A (Sub 10058, highs)  B (Sub 10048, highs)
#
# It is pfe001's structure, option for option, with three deliberate changes
# and every one of them is what the SF campaign needs:
#
#   1. EVERY VARIABLE IS CONTINUOUS. `var PICK[choices] real >= 0 <= 1` rather
#      than `binary`. There is no integer declaration anywhere in this fixture,
#      so the compiled model's MARKER/INTORG section is EMPTY, getNumIntegers()
#      is 0, and the E3c price dispatch at
#      pf_SubprobService_Solver_Manager.cpp:510 takes the solveLp() arm. That
#      is what makes the fixture cuopt-legal: a farm perturbs a REDUCED-COST
#      VECTOR and solves the perturbed view as an LP.
#
#   2. THE OPTION SETS ARE BIGGER AND THEY ARE SHAPED. Child A has four options
#      whose (usage, cost) points give it exactly THREE extreme points on its
#      lower convex hull; child B has six, all six on its hull. That is what
#      makes K = 1 column generation take SIX pricing rounds instead of pfe001's
#      handful, and it is what makes the two children EXHAUST AT DIFFERENT
#      TIMES -- A stops producing improving columns three rounds before the run
#      converges, which is the staggered exhaustion the proof-debt policies
#      need in order to have interior emptiness claims to skip.
#
#   3. THE COSTS SUM TO EXACTLY ZERO. See choices.data and README.md s2.
#
# NO LANE RUNS THIS FIXTURE UNTIL SF2. It is authored, hand-solved and
# dry-run-validated by pass SF1 and nothing executes it; SF2 builds lane
# pfe006-farm and SF3 builds pfe006-debt, pfe006-sampled and pfe006-escalate.
#
# THE ORACLE AND THE FULL SIX-ROUND HAND TRACE ARE IN README.md.

#============================================
#
#                SERVICE ID's
#
#============================================

# The root's two direct children, both leaves.
set subprob_ids := {read "subprobs.data" as "<1s>"};

#============================================
#
#                 STATE DATA
#
#============================================

# The shared resource the two children contend for. 0.25, and the fact that it
# is smaller than either child's cheapest option's usage is what makes the
# initial restricted master infeasible and sends DIP through one phase-I
# pricing round before phase II begins. README.md s4 round 1.
param cap := read "rmp.data" as "1n" use 1 comment "#";

# Each child's options, with the cost the ROOT pays and the shared resource the
# option consumes. The original-cost arithmetic lives here, on the parent side,
# and is never sent down: a child receives folded reduced costs and nothing
# else.
set choices := {read "choices.data" as "<1s,2s>" comment "#"};

param choice_cost[choices] := read "choices.data" as "<1s,2s> 3n" comment "#";
param choice_use [choices] := read "choices.data" as "<1s,2s> 4n" comment "#";

#============================================
#
#             DECISION VARIABLES
#
#============================================

# The interface columns. These full names -- PICK$<child>$<option> -- are the
# contract between the root and each child.
#
# CONTINUOUS BY CONSTRUCTION. `real >= 0 <= 1` and not `binary`: see change 1 in
# the header. A child's compiled model must contain no integer declaration at
# all for the LP pricing arm to be taken, so the relaxation is in the AUTHORED
# model rather than applied to a copy at staging time -- which is what
# E-track pass 3b had to do to pfe001 and recorded as the reason a fixture of
# this shape was needed.
var PICK[choices] real >= 0 <= 1;

#============================================
#
#                 OBJECTIVE
#
#============================================

# The `with <s> in subprob_ids` guard is a DISTRIBUTION REQUIREMENT, not a
# filter, for the reason Pf_003.zpl records at length: the objective travels
# into every child's model as part of the stub, and without the guard a child's
# compiled model would carry the OTHER child's interface columns as free
# variables at zero cost. It is a no-op at the master itself.
minimize total_cost:
  sum <s,c> in choices with <s> in subprob_ids do (choice_cost[s,c] * PICK[s,c]);

#============================================
#
#                 CONSTRAINTS
#
#============================================
#@begin_constraints
# The one coupling row. Rows named rmp_* are assigned to block 0 by
# genBlockFile(); everything else is assigned to its child's block by the
# service id embedded in the row name.
subto rmp_001: sum <s,c> in choices: (choice_use[s,c] * PICK[s,c]) <= cap;
#@end_constraints

#============================================
#
#                 SUBPROBLEMS
#
#============================================
include "Sub_01.zpl";
