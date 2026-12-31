#============================================
#
#                DESCRIPTION
#
#============================================

# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# Pf_e006_mono.zpl -- THE ORACLE. pfe006 hand-flattened into one model.
#
# This file is never distributed and never run by a service. It exists so the
# lane's objective assertion is checked against an INDEPENDENTLY solved
# monolith rather than against whatever the decomposition happened to produce.
# A decomposition that agrees with itself proves nothing; a decomposition that
# agrees with a separately solved monolith proves it decomposed the right
# problem. The procedure is the standing one -- the same one Pf_e001_mono.zpl,
# Pf_003_mono.zpl and Pf_004b_mono.zpl follow.
#
# It is the union of exactly two things:
#
#   * the root's objective and coupling row (Pf_e006.zpl), verbatim;
#   * each child's block, which here is just its exactly-one row (Sub_01.zpl).
#
# Both children are LEAVES, so nothing has to be substituted in place of a
# block.
#
# THE OPTIMUM IS -61.0 AND IT IS ATTAINED AT
#
#     PICK$10058$a3 = 1
#     PICK$10048$b4 = 0.5     PICK$10048$b5 = 0.5
#
# with the coupling row TIGHT at 0.25. It is a FRACTIONAL vertex, which is
# correct and deliberate: this is an LP-relaxed fixture and its optimum is not
# required to be integral. The derivation is in README.md s3 (the direct hand
# solution) and s4 (the Dantzig-Wolfe trace, which terminates at the same
# number by a completely different route).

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

var PICK[choices] real >= 0 <= 1;

#============================================
#
#                 OBJECTIVE
#
#============================================

minimize total_cost:
  sum <s,c> in choices do (choice_cost[s,c] * PICK[s,c]);

#============================================
#
#                 CONSTRAINTS
#
#============================================

subto mono_001: sum <s,c> in choices: (choice_use[s,c] * PICK[s,c]) <= cap;

subto mono_002: forall <s> in subprob_ids with card({<s,c> in choices}) > 0 do
  sum <s,c> in choices: PICK[s,c] == 1;
