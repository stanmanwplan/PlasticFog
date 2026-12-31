# (c) 2026 PlasticFog Technology Corp.
#
# line_a's RESOURCE master (a Benders master on a MID node) in the nested_mixed example: the example's line_a_master.
# Of the shape of the generator's d3-dwben-cbc-clp level-1 resource master; maintained by hand with the example.
#
# THE BOTTOM OF THE CASCADE, resource-directed. The option the parent is
# pricing DETERMINES the capacity the leaves receive:
#
#     x1 -> (g1,g2) = (0,0)    x2 -> (1,0)    x3 -> (1,1)
#
# Leaf A's recourse is infeasible at g1 = 0, so x1 is refused by a
# FEASIBILITY cut derived one level further down, and the reachable
# interface set is {x2, x3} -- the same set the Dantzig-Wolfe bottom
# leaves, so the two paradigms share one oracle at every depth.
#
# pf_theta CARRIES A ZERO OBJECTIVE COEFFICIENT, AND THAT IS THE RULE. v1
# composes a price parent over a resource child only with PURE-FEASIBILITY
# recourse; a costed epigraph would fold this node's own recourse cost into
# a number the parent reads as a price, at a weight no document states.

# LITERAL: a resource master runs no genBlockFile() and needs no
# per-service-id collection, and its data attachments would come from
# children that carry none.
set lv1_opts := { <"1048","x1">, <"1048","x2">, <"1048","x3"> };

# INTERFACE. Priced by the level above; matched by full name.
var P0[lv1_opts] binary;

# LINKING. Published to the leaves as an allocation, one name per boundary.
var g1 binary;
var g2 binary;

# THE EPIGRAPH. Bounded below at zero and NOT above.
var pf_theta real >= 0;

# pf_theta IS ABSENT FROM THIS STATEMENT. That absence IS the
# pure-feasibility rule as the model states it. The coefficient below is
# the deliberate wrong native cost; it is absent from every oracle.
minimize lv1_alloc:
  sum <m,o> in lv1_opts with o == "x2" do (6 * P0[m,o]);

# Exactly one option is reported upward per pricing reply.
subto rmp_001: sum <m,o> in lv1_opts: P0[m,o] == 1;

# THE LINKING ROWS. The option determines the allocation.
subto rmp_002: g1 == sum <m,o> in lv1_opts with o == "x2" or o == "x3": P0[m,o];
subto rmp_003: g2 == sum <m,o> in lv1_opts with o == "x3": P0[m,o];

# Keeps pf_theta in a row as well as in the model, so the compiled MPS
# carries it as a column under every Zimpl emission path.
subto theta_floor: pf_theta >= 0;
