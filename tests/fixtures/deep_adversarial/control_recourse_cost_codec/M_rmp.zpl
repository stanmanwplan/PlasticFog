#============================================
#
#                DESCRIPTION
#
#============================================

# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# M_rmp.zpl -- the MID node's master half for pf005x, and the one model in this
# build that is BOTH a price-directed subproblem's inner model and a
# RESOURCE-DIRECTED (Benders) master.
#
# It carries three things:
#
#   1. The INTERFACE columns PICK$1048$<option>. These are the columns the ROOT
#      prices. Their full names are the contract between the two levels, and
#      they are declared HERE, in this file, per the self-contained
#      master-half convention -- the builder's interface-closure rule
#      (topology.mid_interface_unresolved) is what proves the two levels agree
#      about them.
#   2. The LINKING columns g1 and g2 -- the capacity this node allocates to
#      robot R1 and robot R2. These are what a RESOURCE_ALLOCATION publishes,
#      and the boundary's side_declaration entries pair them by NAME with the
#      robots' own g1/g2.
#   3. pf_theta, the EPIGRAPH.
#
# pf_theta CARRIES A ZERO OBJECTIVE COEFFICIENT, AND THAT IS THE RULE.
#
# v1 composes a price-directed parent over a resource-directed child only with
# PURE-FEASIBILITY recourse. The reason is not caution. This node is pricing a
# column at its PARENT's prices; an epigraph carrying an objective cost would
# fold this node's own recourse cost into that same number, at a weight no
# document states, and the parent would receive a mixture reported as a price.
# Promoting a recourse cost into a parent's pricing problem is a real feature
# with a real design question behind it, and it is on the roadmap under its own
# name (recourse-cost promotion). Until then a nonzero coefficient here is
# refused twice: by the builder against this text, and -- authoritatively -- by
# the RMP solver manager against the COMPILED model.
#
# The epigraph is still declared and the optimality cuts still arrive and are
# still installed. They simply bound a variable the objective does not pay for,
# which is precisely what "the recourse is a feasibility test" means.
#
# THE NATIVE OBJECTIVE BELOW IS DELIBERATELY NON-ZERO AND DELIBERATELY WRONG
# for pricing, exactly as pf003m's M_rmp.zpl carries a deliberate 10.0. The
# injection ruling is that an inner campaign sets the objective to the arriving
# reduced costs on matched interface columns and 0.0 on EVERY other column. The
# 10.0 on m2 exists so that a run which failed to zero the native cost would
# choose m1 -- which the robots then refuse -- instead of failing invisibly. A
# native objective of all zeros would make that bug look like success.
#
# Six columns in total, so every optimum here is hand-checkable.

#============================================
#
#                 STATE DATA
#
#============================================

# LITERAL. A resource master runs no genBlockFile() and needs no per-service-id
# collection; and a master's data attachments come from its CHILDREN, which
# here are robots that carry none. Everything this model needs is written down.

# The mid's own service id is spelled into the option set so that Zimpl emits
# the interface columns under the full names PICK$1048$m1 and PICK$1048$m2 --
# the names the root prices.
set mid_options := { <"1048","m1">, <"1048","m2"> };

#============================================
#
#             DECISION VARIABLES
#
#============================================

# INTERFACE. Priced by the root; matched by full name.
var PICK[mid_options] binary;

# LINKING. Published to the robots as an allocation, one name per boundary.
var g1 binary;
var g2 binary;

# THE EPIGRAPH. Bounded below at zero and NOT above: an epigraph with a finite
# upper bound would cap the recourse the master is willing to see, and the loop
# would converge to a bound the cuts never justified.
var pf_theta real >= 0;

#============================================
#
#                 OBJECTIVE
#
#============================================

# pf_theta IS ABSENT FROM THIS STATEMENT. That absence is the pure-feasibility
# rule as the model states it, and it is what both levels of the check are
# looking for. See the header.
# THE ONE DEFECT.  pf_theta is COSTED.  The base model's own header states the
# rule it breaks: "pf_theta IS ABSENT FROM THIS STATEMENT. That absence is the
# pure-feasibility rule as the model states it, and it is what both levels of the
# check are looking for."
minimize mid_alloc:
  sum <m,o> in mid_options with o == "m2" do (10 * PICK[m,o]) + pf_theta;

#============================================
#
#                 CONSTRAINTS
#
#============================================

# Exactly one option is reported upward per pricing reply.
subto rmp_001: sum <m,o> in mid_options: PICK[m,o] == 1;

# THE LINKING ROWS, and they are what make this a decomposition rather than two
# unrelated decisions: the option the parent is pricing DETERMINES the capacity
# the robots receive. Mode m2 opens both robots' capacity; mode m1 opens
# neither, which is why m1 is the mode the robots refuse.
subto rmp_002: g1 == sum <m,o> in mid_options with o == "m2": PICK[m,o];
subto rmp_003: g2 == sum <m,o> in mid_options with o == "m2": PICK[m,o];

# Keeps pf_theta in a row as well as in the model, so the compiled MPS carries
# it as a column under every Zimpl emission path rather than only when the
# objective happens to place it there -- which here it deliberately does not.
subto theta_floor: pf_theta >= 0;
