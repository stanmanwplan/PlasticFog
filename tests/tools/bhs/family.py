#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# family.py -- THE PROBLEM FAMILY the bhs stress track generates, and the
# exact hand oracle for it.
#
# ONE FAMILY, NESTING BOTH WAYS ("the cascade").
#
# A root PRICE master buys one OPTION from each of its children under a single
# shared-capacity row, and pays for nothing else: the objective of the whole
# problem is the ROOT's objective alone.  That is not a simplification -- it is
# how the cascade is priced.  An inner master's objective is replaced
# at run time by the reduced costs arriving from above, and
# pf_MonolithAssembler.h states the same rule from the oracle's side ("Only the
# ROOT's objective survives").  So every level below the root contributes
# FEASIBILITY, not cost, and the whole tree's arithmetic is:
#
#     min  sum_children  cost(child, option)
#     s.t. sum_children  use(child, option) <= cap
#          exactly one option per child
#          the option is REACHABLE in that child's own subtree
#
# WHAT MAKES IT A DEPTH TEST.  The root's cheapest option, x1, is UNREACHABLE,
# and it is unreachable for a reason that lives at the BOTTOM of the tree --
# in models the root has never seen.  Every intermediate level relays the
# x1/x2/x3 decision downward unchanged; the deepest non-leaf level is where
# x1 dies.  So:
#
#     a run that composes correctly     reports the true optimum
#     a run that loses the deep subtree reports a strictly CHEAPER wrong number
#
# which is the pf005x property (4 vs 5) stretched over an arbitrary number of
# levels.  A composition that silently truncates at depth 3 is therefore not
# merely different at depth 6 -- it is cheaper, and cheaper is the failure shape
# the whole campaign exists to catch.
#
# THE TWO WAYS THE BOTTOM KILLS x1.
#
#   DANTZIG-WOLFE bottom.  The deepest mid prices two leaves A and B.  Option x1
#   is realized by (A:p1, B:q1); the mid's own coupling row forbids p1 and q1
#   together.  So x1 has no realization, x2 = (p2,q1) and x3 = (p2,q2) do.
#
#   BENDERS bottom.  The deepest mid ALLOCATES two linking columns g1, g2 and
#   the options set them: x1 -> (0,0), x2 -> (1,0), x3 -> (1,1).  Robot A's
#   recourse is feasible only when g1 = 1, so x1 is refused by a FEASIBILITY
#   cut derived one level further down.  Robot B is feasible at either value:
#   it is there so the shape carries two resource boundaries, not one.
#
# Both bottoms leave the SAME reachable set {x2, x3}, so the DW and the Benders
# variant of one depth have the SAME oracle.  That is deliberate: a disagreement
# between them is then a statement about the paradigm and about nothing else.
#
# THE THIRD SHAPE, at depth 2 only.  A resource-directed ROOT (pf004b's shape)
# has no price parent, so its epigraph IS in the objective and the recourse IS
# paid for.  Its oracle is a different formula and is computed by its own
# enumerator below.
#
# EVERY ORACLE HERE IS EXACT AND CLOSED-FORM.  The option sets are enumerated
# exhaustively (at most a few dozen combinations), and each recourse LP is
# constructed so that its optimum is at the lower bounds of its own columns --
# min c1*x1 + c2*x2 with c > 0 subject to x_i >= n_i - a_i*g_i and x1+x2 <= cap
# is solved by x_i = max(0, n_i - a_i*g_i), feasible iff the sum fits.  So the
# oracle needs no solver and shares no code with the runtime, which is what
# makes it independent of both the run and the monolith assembler.

from __future__ import annotations


# ---------------------------------------------------------------------------
# Service ids.
#
# CHOSEN SO THAT NO ID IS A SUBSTRING OF ANOTHER, which is load-bearing and not
# cosmetic: genBlockFile() assigns a row to a child by scanning the row NAME for
# a service id, and `zimpl.row_spans_two_children` exists because that scan
# takes the first hit.  The tree's own fixtures pair 1048 with 10048, which is
# exactly the collision this track must not introduce into its own corpus.
# ---------------------------------------------------------------------------
MASTER_IDS = [1038, 1048, 1058, 1068, 1078]          # levels 0 .. 4
LEAF_SIBLING_ID = 20058                              # the root's plain child
LEAF_A_ID = 20048
LEAF_B_ID = 20038
LEAF_C_ID = 20028                                    # depth-2 three-leaf form

OPTION_NAMES = ["x1", "x2", "x3"]


def master_id(level: int) -> int:
    return MASTER_IDS[level]


# ---------------------------------------------------------------------------
# The parameter block.  `params` is what the SEED varies; everything else is
# structure and is constant so that the flatten is always well defined.
# ---------------------------------------------------------------------------
def default_params():
    return {
        # the root's costs for its mid child's three options, and their use of
        # the shared row.  a1 is the CHEAP UNREACHABLE one.
        "a1": 1, "a2": 2, "a3": 5,
        "use_a": [1, 1, 0],
        # the root's plain leaf: two options
        "b1": 1, "b2": 3,
        "use_b": [1, 0],
        "cap0": 1,
        # an intermediate (pass-through) mid's deliberate native cost, present
        # so that a failure to replace a mid's own objective changes the answer
        # instead of hiding.  It is absent from every oracle.
        "native_mid": 7,
        # the deepest DW mid's deliberate native cost, same purpose.
        "native_deep": 10,
        # the Benders bottom's recourse.  A needs g1; B does not need g2.
        "need_a": 3, "cap_a": 1, "gain_a": 2,
        "need_b": 1, "cap_b": 1, "gain_b": 2,
        # the depth-2 resource ROOT (pf004b's shape), where recourse IS paid.
        "r_w": [1, 1, 1, 1],          # y1 y2 z1 z2 master costs
        "r_cost_a": [3, 5], "r_need_a": [4, 3], "r_cap_a": 5, "r_gain_a": [2, 1],
        "r_cost_b": [3, 5], "r_need_b": [4, 3], "r_cap_b": 5, "r_gain_b": [2, 1],
    }


def seeded_params(rng):
    """The SEEDED instance.  Structure constant, coefficients drawn.

    The draws are REJECTION-FILTERED so that the family's three invariants
    survive every seed, at every depth and under either bottom:

      (i)   the cheap option x1 is strictly the best thing the root could buy,
            so a composition that lost the deep subtree reports a strictly
            CHEAPER wrong number rather than a different one;
      (ii)  the true optimum is UNIQUE, so an objective match is a statement
            about the answer and not about a tie;
      (iii) the Benders bottom is feasible at g1 = 1 and infeasible at g1 = 0,
            which is what makes it kill exactly x1 and nothing else.

    A draw that fails any of the three is discarded and redrawn, so the corpus
    is still a pure function of the seed.
    """
    while True:
        p = default_params()
        p["a1"] = 1
        p["a2"] = rng.choice([2, 3])
        p["a3"] = rng.choice([5, 6, 7])
        p["b1"] = rng.choice([1, 2])
        p["b2"] = rng.choice([3, 4])
        p["native_mid"] = rng.choice([6, 7, 8])
        p["native_deep"] = rng.choice([9, 10, 11])
        # (iii): need_a - gain_a * 1 == cap_a exactly, and need_a > cap_a, so
        # g1 = 1 is feasible and tight while g1 = 0 is not feasible at all.
        p["cap_a"] = 1
        p["need_a"] = rng.choice([3, 4])
        p["gain_a"] = p["need_a"] - p["cap_a"]
        # leaf B is feasible at either allocation, by construction.
        p["cap_b"] = 1
        p["need_b"] = 1
        p["gain_b"] = 2
        p["r_w"] = [1, 1, 1, 1]
        p["r_cost_a"] = [3, rng.choice([5, 6])]
        p["r_cost_b"] = [3, rng.choice([5, 6])]
        p["r_need_a"] = [4, 3]
        p["r_need_b"] = [4, 3]

        # (i) and (ii), read off the closed forms rather than asserted.
        naive = p["a1"] + p["b2"]              # what a broken composition reports
        cand = sorted([p["a2"] + p["b2"], p["a3"] + p["b1"], p["a3"] + p["b2"]])
        if cand[0] == cand[1]:
            continue                            # the deep optimum would be a tie
        if not (naive < cand[0]):
            continue
        flat = sorted([p["a1"] + p["b2"], p["a2"] + p["b2"],
                       p["a3"] + p["b1"], p["a3"] + p["b2"]])
        if flat[0] == flat[1]:
            continue                            # the depth-2 optimum would be a tie
        return p


# ---------------------------------------------------------------------------
# THE ORACLES.  Exhaustive, exact, and dependent on nothing in the tree.
# ---------------------------------------------------------------------------
def reachable_options_dw_bottom():
    """Which of x1,x2,x3 the DANTZIG-WOLFE bottom can realize.

    A choices {p1,p2}, B choices {q1,q2}; exactly one each.
    realize: x1 -> (p1,q1), x2 -> (p2,q1), x3 -> (p2,q2).
    coupling: P[A,p1] + P[B,q1] <= 1.
    """
    realize = {"x1": ("p1", "q1"), "x2": ("p2", "q1"), "x3": ("p2", "q2")}
    out = []
    for name, (pa, qb) in realize.items():
        load = (1 if pa == "p1" else 0) + (1 if qb == "q1" else 0)
        if load <= 1:
            out.append(name)
    return out


def reachable_options_benders_bottom(p):
    """Which of x1,x2,x3 the BENDERS bottom can realize.

    x -> (g1, g2) is x1 -> (0,0), x2 -> (1,0), x3 -> (1,1).
    Robot R's recourse is  x + gain*g >= need,  x <= cap,  x >= 0, so it is
    feasible exactly when  need - gain*g <= cap.
    """
    alloc = {"x1": (0, 0), "x2": (1, 0), "x3": (1, 1)}
    out = []
    for name, (g1, g2) in alloc.items():
        ok_a = (p["need_a"] - p["gain_a"] * g1) <= p["cap_a"]
        ok_b = (p["need_b"] - p["gain_b"] * g2) <= p["cap_b"]
        if ok_a and ok_b:
            out.append(name)
    return out


def root_optimum(p, reachable_mid, leaf_forms):
    """The root's own minimum over its children's option sets.

    `reachable_mid` is the option set the mid child can actually deliver;
    `leaf_forms` is a list of (cost, use) lists, one per PLAIN leaf child.
    Returns (value, assignment) or (None, None) when the root is infeasible.
    """
    mid_forms = []
    for i, name in enumerate(OPTION_NAMES):
        if reachable_mid is None or name in reachable_mid:
            mid_forms.append((name, [p["a1"], p["a2"], p["a3"]][i], p["use_a"][i]))

    best = None
    best_at = None

    def recurse(idx, acc_cost, acc_use, picks, pools):
        nonlocal best, best_at
        if acc_use > p["cap0"]:
            return
        if idx == len(pools):
            if best is None or acc_cost < best:
                best = acc_cost
                best_at = list(picks)
            return
        for (nm, c, u) in pools[idx]:
            picks.append(nm)
            recurse(idx + 1, acc_cost + c, acc_use + u, picks, pools)
            picks.pop()

    pools = []
    if reachable_mid is not None or leaf_forms is None:
        pools.append(mid_forms)
    for form in (leaf_forms or []):
        pools.append(form)
    recurse(0, 0, 0, [], pools)
    return best, best_at


def leaf_form_two(p):
    """The root's plain leaf: two options y1 (cheap, uses the row) and y2."""
    return [("y1", p["b1"], p["use_b"][0]), ("y2", p["b2"], p["use_b"][1])]


def leaf_form_staircase():
    """The root's plain leaf as a six-option CONVEX STAIRCASE.

    A root whose relaxation needs MORE pricing rounds than an iteration cap can
    reach. DIP does not compare TotalPriceItersLimit in Phase I and always
    prices one Phase II round, so a cap of N prices max(N, phaseIRounds + 1)
    rounds; the two-option leaf above lets the depth >= 3 roots converge in 3
    rounds (2 Phase I + 1 Phase II), which no cap of 1 or 2 can interrupt.

    y1..y6 use 0..5 units of the shared row at costs whose marginal savings
    (11, 8, 6, 4, 2) strictly DECREASE: the value function is convex, so the
    LP over convex combinations has an INTEGRAL optimum -- the root may not be
    fractional (the fractional-root refusal) -- and column generation has
    to walk the frontier one tangent at a time, which is where the extra Phase
    II rounds come from. Paired with STAIRCASE_CAP0. Constant, not seeded: the
    round count is a MEASURED property of these numbers.
    """
    return [("y1", 31, 0), ("y2", 20, 1), ("y3", 12, 2),
            ("y4", 6, 3), ("y5", 2, 4), ("y6", 0, 5)]


STAIRCASE_CAP0 = 5


def staircase_is_sound(p, reachable_mid):
    """The staircase root's two invariants, checked rather than assumed.

    (a) the integer optimum over the mid's REACHABLE options and the staircase
        is UNIQUE; (b) the LP relaxation is integral with no tie at the margin:
        spending the cap0 units of the shared row greedily on the largest
        marginal savings (the mid's x3 -> x2 step and the staircase's steps),
        the last unit bought saves STRICTLY more than the first unit left over.
    """
    forms = leaf_form_staircase()
    mid = [(n, [p["a1"], p["a2"], p["a3"]][i], p["use_a"][i])
           for i, n in enumerate(OPTION_NAMES) if n in reachable_mid]
    values = sorted(mc + c for (_, mc, mu) in mid for (_, c, u) in forms
                    if mu + u <= p["cap0"])
    if len(values) < 2 or values[0] == values[1]:
        return False
    steps = [forms[k][1] - forms[k + 1][1] for k in range(len(forms) - 1)]
    steps.append(p["a3"] - p["a2"])          # x3 (use 0) -> x2 (use 1)
    steps.sort(reverse=True)
    return steps[p["cap0"] - 1] > steps[p["cap0"]]


def leaf_form_three(p):
    """A depth-2 third leaf, so the flat DW form can be run over three."""
    return [("z1", p["b1"] + 1, 1), ("z2", p["b2"] + 1, 0)]


def oracle_price_tree(p, depth, bottom, flat_children=None):
    """The oracle of a PRICE-rooted cascade of `depth` levels.

    depth 2   the root over plain leaves; nothing is unreachable, so the
              enumeration is over EVERY child the document declares --
              `flat_children` is the document's own child list, because the
              three-leaf form exists and a two-leaf enumeration would answer a
              different problem (it did, and the run and the monolith agreed
              with each other against it, which is exactly the signal that says
              the hand oracle is the thing that is wrong).
    depth >=3 the root over one MID (whose subtree decides reachability) and
              one plain leaf: the leaf's options are the ones the document
              declares (`flat_children` after its first entry, the mid), so
              a staircase sibling is enumerated as the six options it has.
    """
    if depth == 2:
        forms = [[(nm, c, u) for (nm, c, u) in child_forms]
                 for (_sid, child_forms) in (flat_children or [])]
        best = None
        best_at = None

        def rec(i, cost, use, picks):
            nonlocal best, best_at
            if use > p["cap0"]:
                return
            if i == len(forms):
                if best is None or cost < best:
                    best, best_at = cost, list(picks)
                return
            for (nm, c, u) in forms[i]:
                picks.append(nm)
                rec(i + 1, cost + c, use + u, picks)
                picks.pop()
        rec(0, 0, 0, [])
        return best, best_at

    if bottom == "benders":
        reach = reachable_options_benders_bottom(p)
    else:
        reach = reachable_options_dw_bottom()
    # Every intermediate level relays the decision unchanged, so the set the
    # ROOT sees is the set the BOTTOM can deliver, at any depth.
    leaves = ([list(child_forms) for (_sid, child_forms) in flat_children[1:]]
              if flat_children and len(flat_children) > 1 else [leaf_form_two(p)])
    return root_optimum(p, reach, leaves)


def oracle_resource_root(p):
    """The oracle of the depth-2 RESOURCE-rooted shape (pf004b's).

    Here the epigraph carries an objective coefficient, so the recourse IS
    paid for:  total = master costs + sum of recourse costs.
    """
    best = None
    best_at = None
    for y1 in (0, 1):
        for y2 in (0, 1):
            for z1 in (0, 1):
                for z2 in (0, 1):
                    if y2 + z2 > 1:
                        continue
                    ra = _recourse(p["r_cost_a"], p["r_need_a"], p["r_gain_a"],
                                   p["r_cap_a"], y1, y2)
                    rb = _recourse(p["r_cost_b"], p["r_need_b"], p["r_gain_b"],
                                   p["r_cap_b"], z1, z2)
                    if ra is None or rb is None:
                        continue
                    w = p["r_w"]
                    total = w[0] * y1 + w[1] * y2 + w[2] * z1 + w[3] * z2 + ra + rb
                    if best is None or total < best:
                        best = total
                        best_at = (y1, y2, z1, z2)
    return best, best_at


def _recourse(cost, need, gain, cap, g1, g2):
    """min c1*x1 + c2*x2  s.t.  x1 + gain1*g1 >= n1, x2 + gain2*g2 >= n2,
    x1 + x2 <= cap, x >= 0.   Optimal at the lower bounds because c > 0."""
    x1 = max(0.0, need[0] - gain[0] * g1)
    x2 = max(0.0, need[1] - gain[1] * g2)
    if x1 + x2 > cap:
        return None
    return cost[0] * x1 + cost[1] * x2


# ===========================================================================
#  THE BENDERS-OVER-BENDERS FAMILY
# ===========================================================================
#
# A resource ROOT over a resource MID over two continuous leaves -- the shape
# the corpus has never carried as anything but a topology-only refusal fixture
# (`d3-ref-benders-over-benders`, whose models are the price cascade's and
# cannot be solved as the document describes them). This one is COHERENT: the
# three levels are one problem, the monolith below is that problem written out
# flat, and its optimum is computed with cbc rather than asserted.
#
# ITS COEFFICIENTS ARE CONSTANT AND NOT SEEDED, deliberately and unlike every
# other config in this corpus. The certificate's unit proof
# (tests/unit/pf_BendersCertificate_Tests.cpp) and this fixture family must
# stand on the SAME numbers -- a unit oracle and a fixture oracle that drift
# apart prove two different things, and the one that matters is the one that
# would then be untested. The instance is the unit proof's, chosen because its value
# function has a proper interval domain and two kinks: a certificate that is
# merely a constant, or tight only by accident, fails against it.
#
#   ROOT   min 3 g1 + pf_theta                     g1 in [0,1] real, or binary
#   MID    min 8 x2 + 1 x3 + pf_theta
#          x1 + x2 + x3 <= 1 ;  x_i <= 1 (ROWS, see below)
#          x2 + x3 - g1 == 0  ;  g2 - x3 == 0  ;  pf_theta >= 0
#   LEAF A min xa   xa + 3 g1 >= 2 ,  xa <= 1     (unserveable below g1 = 1/3)
#   LEAF B min xb   xb + 2 g2 >= 1 ,  xb <= 1
#
#   z_mid(y) = y + max(0, 2 - 3y) + max(0, 1 - 2y)  on [1/3, 1], +inf below
#
# THE CAPS ARE ROWS AND NOT BOUNDS. The recourse-cost identity the certificate
# checks -- rhs - (u'B).y-hat == the converged master objective -- holds exactly
# when every non-linking column sits at lower bound 0 with no finite ACTIVE
# upper bound; a cap written as a bound puts a reduced-cost term into the
# identity that the linking system does not carry, and the runtime check
# refuses it loudly. It is the same fixture discipline the resource LEAF
# already lives under, and it is why these models look slightly redundant.
# ---------------------------------------------------------------------------
BOBEN = {
    "root_cost_g1": 3,          # the root pays for the allocation it hands down
    "mid_cost_x2": 8,           # the expensive realization of g1 = 1
    "mid_cost_x3": 1,           # the cheap one, which also turns g2 on
    "leaf_a_gain": 3, "leaf_a_need": 2, "leaf_a_cap": 1,
    "leaf_b_gain": 2, "leaf_b_need": 1, "leaf_b_cap": 1,
}


def boben_z_mid(y):
    """z_mid(y), the CHILD MASTER's value function, exactly.

    +infinity below 1/3: leaf A needs 2 and can supply at most 1 of it itself,
    so it is unserveable until the allocation carries the rest.
    """
    if y < 1.0 / 3.0 - 1e-12:
        return float("inf")
    return (y
            + max(0.0, BOBEN["leaf_a_need"] - BOBEN["leaf_a_gain"] * y)
            + max(0.0, BOBEN["leaf_b_need"] - BOBEN["leaf_b_gain"] * y))


def oracle_boben(root_binary, integer_mid):
    """The monolith optimum of the whole three-level problem.

    Returned as (value, assignment). CROSS-CHECKED, not merely computed: the
    same three instances were written as zimpl monoliths and solved with cbc,
    and printed 2.5, 4.0 and 4.0.

      continuous root, continuous mid : 2.5 at g1 = 0.5
      binary root,     continuous mid : 4.0 at g1 = 1
      continuous root, INTEGER mid    : 4.0 at g1 = 1 -- and its LP relaxation
                                        is 2.5, which is the whole reason the
                                        twin exists. A parent fed the integer
                                        mid's relaxation multipliers reaches
                                        that 2.5 and reports it as `optimal`.
    """
    if integer_mid:
        # x binary with x2 + x3 == g1 forces g1 into {0, 1}; g1 = 0 is
        # unserveable, so the only candidate is g1 = 1.
        candidates = [1.0]
    elif root_binary:
        candidates = [0.0, 1.0]
    else:
        # z_mid is piecewise linear on [1/3, 1] (1/3 is where it becomes
        # finite) with breakpoints at 1/2 (1 - 2y) and 2/3 (2 - 3y), so the
        # optimum of 3y + z_mid(y) is at a breakpoint or an endpoint.
        candidates = [1.0 / 3.0, 0.5, 2.0 / 3.0, 1.0]

    best = None
    at = None
    for y in candidates:
        z = boben_z_mid(y)
        if z == float("inf"):
            continue
        value = BOBEN["root_cost_g1"] * y + z
        if best is None or value < best - 1e-12:
            best = value
            at = y
    return round(best, 10), {"g1": round(at, 10)}
