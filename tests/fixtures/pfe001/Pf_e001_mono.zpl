#============================================
#
#                DESCRIPTION
#
#============================================

# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# Pf_e001_mono.zpl -- THE ORACLE. pfe001 hand-flattened into one model.
#
# This file is never distributed and never run by a service. It exists so the
# lane's objective assertion is checked against an INDEPENDENTLY solved
# monolith rather than against whatever the decomposition happened to produce.
# A decomposition that agrees with itself proves nothing; a decomposition that
# agrees with a separately solved monolith proves it decomposed the right
# problem. The procedure is the standing one -- the same one Pf_003_mono.zpl and
# Pf_004b_mono.zpl follow.
#
# It is the union of exactly two things:
#
#   * the root's objective and coupling row (Pf_e001.zpl), verbatim;
#   * each child's block, which here is just its exactly-one row (Sub_01.zpl).
#
# Both children are LEAVES, so nothing has to be substituted in place of a
# block -- which is what makes this the smallest oracle in the suite.
#
# Four decision variables, four combinations, three of them feasible. The
# optimum is 6.0 at (a2, b1) and it is UNIQUE. The enumeration is reproduced by
# hand in README.md beside this file, and it is also reproduced in
# docs/design/engine_runtime.md.

#============================================
#
#                SERVICE ID's
#
#============================================

set subprob_ids := {read "subprobs.data" as "<1s>"};

#============================================
#
#                 STATE DATA
#
#============================================

param cap := read "rmp.data" as "1n" use 1 comment "#";

set choices := {read "choices.data" as "<1s,2s>" comment "#"};
param choice_cost[choices] := read "choices.data" as "<1s,2s> 3n" comment "#";
param choice_use [choices] := read "choices.data" as "<1s,2s> 4n" comment "#";

#============================================
#
#             DECISION VARIABLES
#
#============================================

var PICK[choices] binary;

#============================================
#
#                 OBJECTIVE
#
#============================================

# NO `with <s> in subprob_ids` GUARD HERE, deliberately. That guard is a
# DISTRIBUTION requirement -- it keeps each child's compiled model closed over
# its own columns -- and the monolith is never distributed. At the master the
# guard is a no-op anyway, because the per-service-id collection is the whole
# document, so omitting it changes no coefficient. Stated rather than left for
# a reader to re-derive when comparing the two files side by side.
minimize total_cost: sum <s,c> in choices do (choice_cost[s,c] * PICK[s,c]);

#============================================
#
#                 CONSTRAINTS
#
#============================================

# --- the root's coupling row ----------------------------------------------

subto mono_001: sum <s,c> in choices: (choice_use[s,c] * PICK[s,c]) <= cap;

# --- each child's block ----------------------------------------------------

subto mono_002: forall <s> in subprob_ids do
  sum <s,c> in choices: PICK[s,c] == 1;
