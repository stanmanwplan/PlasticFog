#============================================
#
#                DESCRIPTION
#
#============================================

# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# Pf_003_mono.zpl -- the ORACLE. pf003m hand-flattened into one model.
#
# This file is never distributed and never run by a service. It exists so the
# lane's objective assertion is checked against an INDEPENDENTLY solved
# monolith rather than against whatever the decomposition happened to produce.
# A decomposition that agrees with itself proves nothing; a decomposition that
# agrees with a separately solved monolith proves it decomposed the right
# problem.
#
# It is the union of three things, and nothing else:
#
#   * the root's rows and objective (Pf_003.zpl + Sub_01.zpl), verbatim;
#   * L's block, which is just its exactly-one row -- L is a leaf; and
#   * M's INNER structure (M_rmp.zpl), substituted in place of M's block.
#
# WHAT IS DELIBERATELY ABSENT. M_rmp.zpl's native objective (10.0 on
# CPICK$10048$p1) is NOT here. That coefficient is not part of the problem
# being solved: it exists in M_rmp.zpl only so that a mid which failed to zero
# non-interface columns would return a different column, making the D8 zeroing
# ruling observable in tests/unit/pf_MidPricing_Tests.cpp. In a correct run the
# inner campaign zeroes it and it never reaches the objective, so including it
# here would make the oracle disagree with a CORRECT decomposition.
#
# Nine decision variables. The optimum is 5.0, at M = m2 and L = l2, and the
# enumeration that establishes it is in docs/design/mid_node_runtime.md.

#============================================
#
#                SERVICE ID's
#
#============================================

set subprob_ids   := {read "subprobs.data"      as "<1s>"};
set mid_ids       := {read "mid_id.data"        as "<1s>"};
set inner_ids     := {read "mono_inner_ids.data" as "<1s>"};

#============================================
#
#                 STATE DATA
#
#============================================

param cap := read "rmp.data" as "1n" use 1 comment "#";

set choices := {read "choices.data" as "<1s,2s>" comment "#"};
param choice_cost[choices] := read "choices.data" as "<1s,2s> 3n" comment "#";
param choice_use [choices] := read "choices.data" as "<1s,2s> 4n" comment "#";

set inner_choices := {read "inner_choices.data" as "<1s,2s>" comment "#"};
set realize_rows  := {read "realizes.data" as "<1s,2s,3s,4s>" comment "#"};

#============================================
#
#             DECISION VARIABLES
#
#============================================

var PICK[choices] binary;
var CPICK[inner_choices] binary;

#============================================
#
#                 OBJECTIVE
#
#============================================

minimize total_cost: sum <s,c> in choices do (choice_cost[s,c] * PICK[s,c]);

#============================================
#
#                 CONSTRAINTS
#
#============================================

# --- the root's rows -------------------------------------------------------

subto mono_001: sum <s,c> in choices: (choice_use[s,c] * PICK[s,c]) <= cap;

subto mono_002: forall <s> in subprob_ids do
  sum <s,c> in choices: PICK[s,c] == 1;

# --- M's inner rows, substituted in place of M's block ---------------------

subto mono_003: sum <s,c> in inner_choices with c == "p1" or c == "q1":
  CPICK[s,c] <= 1;

subto mono_004: forall <s> in inner_ids do
  sum <s,c> in inner_choices: CPICK[s,c] == 1;

subto mono_005: forall <m,o,s,c> in realize_rows do
  PICK[m,o] <= CPICK[s,c];
