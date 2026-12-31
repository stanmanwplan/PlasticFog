#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# gen_perf.py -- THE PERFORMANCE INSTANCE GENERATOR.
#
# It manufactures the instances the performance measurements run on: one
# instance directory per (family, parameters, seed), holding the decomposed
# Zimpl models with their .data files, an independent MONOLITH twin of the same
# problem in one Zimpl file, the base pf.problem_definition.v1 document, and a
# one-row manifest fragment naming the sha256 of every emitted file.
#
# DETERMINISTIC. One integer seed reproduces an instance byte for byte. Every
# coefficient is drawn from random.Random(seed) in a constant order, every number
# is written as an integer, every file is written with LF line ends, and the
# document is written by json.dumps(indent=2, sort_keys=True). The family, the
# parameters and the seed are written into the document's problem.metadata, so
# a reader can regenerate an instance from its document alone.
#
# THE THREE FAMILIES. Every variable is continuous (`real >= 0 <= 1`, or
# `real >= 0`), so a monolith is one LP and its optimum is engine-independent
# to a tolerance; the one exception is f3's --integral switch, below.
#
#   f1 WIDE. The farm fixture pfe006's algebra, scaled: a flat price-directed
#      root over W choose-one children, each child over n options, and ONE
#      shared capacity row at the root. Along a child's options the cost falls
#      and the usage of the shared resource rises, segment i trading p_i of cost
#      for q_i of usage (times the child's two scales), with the n-1 slopes
#      p_i/q_i DISTINCT small fractions drawn from the seed in decreasing order:
#      a strictly convex curve, so every option lies on the child's lower
#      convex hull and a different option is the child's answer at every
#      coupling price, while every coefficient stays an integer of at most six
#      significant digits, which is all Zimpl's MPS writer carries. The capacity
#      is half of what the children would use unconstrained, rounded down to
#      six significant digits, so the coupling row binds.
#      THE DEGENERACY KNOB d: at the optimal coupling price t* (computed here,
#      below) each child's answer gets d - 1 COPIES of equal cost and equal
#      usage, named t<option>w<copy>. A copy changes no optimum; it puts a
#      plateau of d exact ties at every child's answer.
#      THE SKEW KNOB s: the FIRST child (the highest service id) carries n * s
#      options instead of n, so its model is s times the size of its siblings'.
#      THE HAND OPTIMUM: max over t >= 0 of sum_k min_i (cost + t * use) minus
#      t * capacity, evaluated exactly in fractions at every breakpoint of the
#      children's hulls. By LP duality it is the monolith's optimum, and it is
#      written into the document's metadata as perfHandOptimum.
#   f2 DEEP. f1 stacked at depth 3, 4 or 5: a price-directed root over one to
#      three levels of price-directed mids over choose-one leaves of n
#      choices, --children-per-level naming the mids per master at each mid
#      level and then the leaves per lowest mid (at depth 3, M mids of L leaves
#      each). The root buys a mix of each level-1 mid's n options under the
#      root's shared capacity row, with f1's costs and usages; a mid's option k
#      is REALIZED only when every child of that mid takes its choice k
#      (pf003m's realize relation, P <= C, applied at every level), and a
#      child's choice k uses h_c * k of its mid's own capacity, which is 0.6 of
#      what its children would use unconstrained. The levels below the root
#      contribute feasibility, not cost: an inner master's objective is
#      replaced at run time by the reduced costs arriving from above, so every
#      inner cost is 0 and the whole objective is the root's. Option 0 needs
#      choice 0 on every child all the way down, which uses nothing, so every
#      mid is always feasible. The draws are breadth-first: every level-1 mid's
#      costs and usages, then the h of every level-1 mid's children, then of
#      every level-2 mid's, and so on. The columns are named by the level that
#      prices them -- PICK at the root, CPICK at level 1, CCPICK at level 2,
#      CCCPICK at level 3 -- and a mid below level 1 also declares its
#      ancestors' interface columns, each over its ancestor's own options,
#      because its parent's stub declares them (the interface-closure rule);
#      no row and no objective term names them, so none is compiled.
#   f3 PORTFOLIO. f1 with plan-mix children: each of W sites holds p candidate
#      plans and n items; the site takes a convex mix LAM of its plans (plan j
#      costs a constant amount and uses g_s * j of the shared budget), buys items
#      Y at unit cost, and must buy at least its demand, with item i capped by
#      the supply its plan mix provides. The shared budget at the root is 0.4
#      of what the sites would use unconstrained. With --integral the plan
#      variables are declared binary, so each site picks ONE plan and its block
#      is a MIP; no committed instance carries it.
#
# THE CATALOG SHAPE. The document names its root model `Pf.zpl`, which the RMP
# service requires by name, and no file of that name is emitted: the root model
# is written as Pf_<instance>.zpl and is staged as Pf.zpl at run time, the way
# the pfe006 lanes stage Pf_e006.zpl. Every other referenced file is emitted
# beside the document.
#
# THE BASE DOCUMENT carries no solver.speculation block; every price leaf runs
# on highs with an exact_required guarantee and a terminal_only certification
# policy, seed 20260816, the convention of the terminal_only documents of the
# pfe006 family; a mid's own priceSubproblem binding carries no policy (the
# validator refuses one there) and runs on highs; every master is dip; every
# placement is explicit. The service ids follow pfe006: the root 1038, the f2
# mids 1048, 1058, ... level by level (breadth-first, level 1 first), the
# leaves 10058, 10048, ... downward.
#
# WHAT IT REFUSES TO GUESS. A parameter outside its stated range (among them
# an f2 --children-per-level list of other than depth - 1 counts), a data value
# of more than six significant digits (Zimpl's MPS writer prints %12g, so an
# engine would be handed a different number), a set of service ids in which
# one id is a substring of another (the block generator routes a column to a
# child by the child's id inside the column's name), and a manifest row whose
# regenerated bytes miss their digests are refused, never repaired. Option and choice names are letters only, so no name can contain a
# service id.
#
# THE PRICING-CALL CEILING. --pricing-call-ceiling C (a whole number, 1 to
# 1000000000) writes solver.limits.pricingCallCeiling C into EVERY master
# binding the document emits -- the root's and every mid's -- so every master
# module carries the ceiling. It is a generation option, not a family
# parameter: the document's perfParameters stays the string without it, every
# file but the document is byte-identical to the generation without it, and
# the manifest fragment's parameters cell carries it LAST, as
# pricingCallCeiling=C, so --from-manifest regenerates such a row with its
# ceiling. Absent, nothing is emitted.
#
# THE PATIENCE, WINDOW AND BOUND OPTIONS, each written as the ceiling is and
# each absent by default. --reply-timeout-seconds S (1 to 86400) writes
# solver.limits.replyTimeoutSeconds S into EVERY subproblem-role binding --
# every mid's and every leaf's priceSubproblem, and a resourceSubproblem where
# one is emitted -- and never into a master's: the key is read on the child's
# binding and stamped on the parent's module per child id, so the one value
# raises the root's, every mid's and every leaf's reply waits alike.
# --results-wait-seconds W (60 to 86400) replaces the emitted
# execution.results.waitSeconds of 3600; a runner's --wait overrides the
# document's window at run time, so a run that means W passes W to both.
# --inner-iteration-bound B (1 to 1000000000) writes
# solver.limits.innerIterationBound B into every MID master binding and never
# the root's, so every mid runs bounded_iterations with that bound; a document
# without a mid is refused. Like the ceiling, each leaves perfParameters and
# every file but the document as the generation without it, and the manifest
# fragment's parameters cell carries them after the ceiling, in this order, as
# replyTimeoutSeconds=S, resultsWaitSeconds=W and innerIterationBound=B.
#
# THE MID CAPACITY FACTOR. --mid-capacity-factor F (f2 only; a fraction of two
# decimals, 0.30 to 0.90) replaces the 0.6 of the mid capacity rule above (the
# root's halving rule stays as it is). It changes the instance, so it is a
# family parameter: perfParameters and the parameters cell both carry it after
# the childsize, as mid-capacity-factor=F written with two decimals. Absent,
# the rule is the 0.6 one and the bytes are those of the generation without it.
#
# THE VARIANT FORM. --derive writes a measurement variant of a base document:
# the speculation block (K >= 2, epsilon, perturbation seed) in or out, the
# certification mode and rate, and the engine of every price leaf -- and
# nothing else. It prints every changed leaf as `<json pointer>\t<old>\t<new>`
# and refuses a result that changed any other pointer.
#
# Usage:
#   gen_perf.py --family f1 --seed N --out DIR --children W --childsize n
#               [--degeneracy d] [--skew s] [--id ID] [--pricing-call-ceiling C]
#   gen_perf.py --family f2 --seed N --out DIR [--depth 3|4|5]
#               --children-per-level M,L | M1,M2,L | M1,M2,M3,L --childsize n
#               [--id ID] [--pricing-call-ceiling C]
#   gen_perf.py --family f3 --seed N --out DIR --sites W --plans-per-site p
#               --childsize n [--integral] [--id ID] [--pricing-call-ceiling C]
#   (every family also takes [--reply-timeout-seconds S] [--results-wait-seconds W];
#   f2 also [--inner-iteration-bound B] [--mid-capacity-factor F])
#   gen_perf.py --from-manifest MANIFEST.tsv --row ID --out DIR
#   gen_perf.py --derive BASE.json --out VARIANT.json [--columns K]
#               [--epsilon E] [--perturbation-seed S] [--policy MODE]
#               [--rate P] [--engine NAME]
#
# --out NAMES THE INSTANCE DIRECTORY ITSELF; it must be absent or empty.
#
# THE INTEGER FRONTIER AXES (f4 plan leaves with --integral only; each is a
# NEW parameter word, off by default, so every row written before them keeps its
# bytes). See the block comment above f4_plan_leaf.
#   --resources R    the number of shared resources (default 4), which is the
#                    number of shared-capacity rows per master.
#   --tight T        capacities at T per cent of the way from the nominal point's
#                    use to the children's worst case (default: 1.1 x nominal).
#   --corr K         the plan cost correlated with its use, noise 0..K (default:
#                    today's draw, randint(0,5) * j, uncorrelated).

from __future__ import annotations

import argparse
import copy
import hashlib
import json
import math
import os
import random
import re
import sys
from fractions import Fraction

SCHEMA_VERSION = "pf.problem_definition.v1"
GENERATOR = "tests/tools/perf/gen_perf.py"
ROOT_ID = 1038
MID_BASE_ID = 1048
LEAF_BASE_ID = 10058
POLICY_SEED = 20260816
ZPL_BOX = "# (c) 2026 PlasticFog Technology Corp.\n"
FRAGMENT = "manifest_row.tsv"
# the key a document VARIANT parks its serialization directive
# under, so `build` can hand `write_instance` a formatting choice without
# changing any signature. It is POPPED before the document is serialized, so it
# can never appear in an emitted document; `write_instance` is the only reader.
SERIALIZE_KEY = "__gen_perf_serialize__"
MANIFEST_COLUMNS = ["instance", "family", "parameters", "seed", "oracle",
                    "cpu_wall_median_s", "cpu_wall_spread_s",
                    "cuopt_wall_median_s", "cuopt_wall_spread_s", "files"]


class Refused(Exception):
    pass


# ===========================================================================
#  NAMES
# ===========================================================================
def letters(k):
    """1 -> a, 26 -> z, 27 -> aa: bijective base 26, letters only."""
    out = ""
    while k > 0:
        k, r = divmod(k - 1, 26)
        out = chr(ord("a") + r) + out
    return out


def option_name(i):
    return "o" + letters(i + 1)


def check_ids(ids):
    text = [str(i) for i in ids]
    if len(set(text)) != len(text):
        raise Refused("two services share an id")
    for a in text:
        for b in text:
            if a != b and a in b:
                raise Refused("service id %s is a substring of service id %s" % (a, b))


def c_name(level):
    """The column name the master at `level` prices its children with: PICK at
    the root (level 0), CPICK at level 1, CCPICK at level 2 -- letters only, so
    no column name can contain a service id."""
    return "C" * level + "PICK"


def parse_counts(text):
    """--children-per-level's comma list as whole numbers, or a refusal."""
    words = text.split(",")
    if not all(re.match(r"^[0-9]+$", w) for w in words):
        raise Refused("--children-per-level %r is not a comma list of whole numbers" % text)
    return [int(w) for w in words]


def leaf_ids(count):
    ids = [LEAF_BASE_ID - 10 * k for k in range(count)]
    if ids[-1] <= MID_BASE_ID:
        raise Refused("too many leaves for the pfe006 numbering (%d)" % count)
    return ids


# ===========================================================================
#  TEXT HELPERS
# ===========================================================================
def zpl_head(instance, what):
    return ("#============================================\n"
            "#\n"
            "#                DESCRIPTION\n"
            "#\n"
            "#============================================\n"
            "\n" + ZPL_BOX +
            "#\n"
            "# %s -- %s.\n"
            "# Generated by %s; regenerate rather than edit.\n"
            "#\n" % (instance, what, GENERATOR))


def data_head(columns, what):
    return "# %s\n#\n# %s\n" % (columns, what)


def table(rows, widths):
    out = []
    for row in rows:
        out.append(" ".join(("%-*s" % (w, v)) if w > 0 else str(v)
                            for v, w in zip(row, widths)).rstrip())
    return "\n".join(out) + "\n"


def frac_text(q):
    return "%d/%d" % (q.numerator, q.denominator) if q.denominator != 1 else "%d" % q.numerator


def decimal_text(q):
    return "%.10g" % (q.numerator / q.denominator)


# ===========================================================================
#  THE HAND OPTIMUM OF A CHOOSE-ONE FAMILY WITH ONE SHARED ROW
# ===========================================================================
def lagrangian_optimum(children, cap):
    """children: [(sid, [(name, cost, use), ...]), ...]. Returns (t*, value,
    {sid: name}) with t* the maximiser of the concave Lagrangian dual, value
    its maximum (the LP optimum), and each child's least-index answer at t*."""
    candidates = {Fraction(0)}
    for _, opts in children:
        pts = sorted(set((u, c) for (_, c, u) in opts))
        for (u0, c0), (u1, c1) in zip(pts, pts[1:]):
            if u1 > u0 and c0 > c1:
                candidates.add(Fraction(c0 - c1, u1 - u0))

    def dual(t):
        return sum(min(c + t * u for (_, c, u) in opts) for _, opts in children) - t * cap

    def right_slope(t):
        """The dual's slope just right of t: the least usage among each child's
        answers at t, summed, minus the capacity. Non-increasing in t."""
        total = 0
        for _, opts in children:
            low = min(c + t * u for (_, c, u) in opts)
            total += min(u for (_, c, u) in opts if c + t * u == low)
        return total - cap

    # The smallest maximiser: the first breakpoint at which the slope to its
    # right is no longer positive, found by bisection over the sorted
    # breakpoints. Past the last one every child answers with its zero-usage
    # option, so the slope there is -cap <= 0 and the search always ends.
    ts = sorted(candidates)
    lo, hi = 0, len(ts) - 1
    while lo < hi:
        mid = (lo + hi) // 2
        if right_slope(ts[mid]) <= 0:
            hi = mid
        else:
            lo = mid + 1
    best_t = ts[lo]
    value = dual(best_t)
    answers = {}
    for sid, opts in children:
        low = min(c + best_t * u for (_, c, u) in opts)
        answers[sid] = [nm for (nm, c, u) in opts if c + best_t * u == low][0]
    return best_t, value, answers


# ===========================================================================
#  THE DOCUMENT
# ===========================================================================
def leaf_solver(engine="highs"):
    """A LEAF's solver block.

    an INTEGRAL f4 leaf names `cbc`, the engine the tree already
    binds a MIP block to. pf_LocalPricing dispatches on the COMPILED model's
    own integrality (`model.integral ? solveMip : solveLp`), and
    pf_Engine_Cbc's caps are `lp = false, mip = true, proofStatuses = true` --
    so cbc is legal for an integral block, refuses a continuous one by name,
    and may say `proven`, which is exactly the binding part C wants measured.
    (`perf_run.sh --derive --engine NAME` overrides every leaf's engine, so a
    run of an integral row passes `--engine cbc`; this makes the document
    itself consistent instead of relying on the harness to repair it.)
    """
    return {"kind": "cpu", "engine": engine, "options": {},
            "guarantee": {"requirement": "exact_required",
                          "certification": {"policy": {"mode": "terminal_only",
                                                       "seed": POLICY_SEED}}}}


def master_service(model_ref, sid, note):
    return {"modelRef": model_ref,
            "solver": {"kind": "cpu", "engine": "dip", "options": {}},
            "placement": {"explicit": {"serviceIds": [sid]}},
            "dataRefs": [], "metadata": {"note": note}}


def sub_service(model_ref, sid, refs, solver):
    return {"modelRef": model_ref, "solver": solver,
            "placement": {"explicit": {"serviceIds": [sid]}},
            "dataRefs": list(refs), "metadata": {}}


def boundary(parent, child):
    return {"parentNodeId": parent, "childNodeId": child,
            "paradigm": "price_directed", "binding": "dantzig_wolfe",
            "coupling": {"mode": "authoring_convention", "declarations": []},
            "options": {}, "metadata": {}}


def document(instance, family, params, seed, description, models, data,
             nodes, boundaries, extra_meta):
    meta = {
        "generator": GENERATOR,
        "generatorSeed": str(seed),
        "perfInstance": instance,
        "perfFamily": family,
        "perfParameters": params,
        "sourceRoot": ("Run with --source-root at a directory holding Pf.zpl "
                       "(Pf_%s.zpl installed under that name) and every other "
                       "file of this instance directory." % instance),
    }
    meta.update(extra_meta)
    return {
        "schemaVersion": SCHEMA_VERSION,
        "problem": {"id": "perf_" + instance, "version": "1.0.0", "revision": 0,
                    "description": description, "metadata": meta},
        "resources": {"models": models, "data": data},
        "topology": {"rootNodeId": "root", "nodes": nodes, "boundaries": boundaries},
        "execution": {
            "maxIterations": 0, "timeLimitSeconds": 0.0,
            "convergenceTolerance": 1e-06, "innerSolvePolicy": "converged",
            "results": {"return": "overall", "output": "results.json",
                        "waitSeconds": 3600, "variableFilter": [],
                        "interimProgress": False, "returnScopes": ["overall"]},
            "metadata": {}},
    }


def model_res(path):
    return {"language": "zimpl", "source": {"file": path}, "metadata": {}}


def data_res(path, distribution):
    return {"format": "zimpl_data", "distribution": distribution,
            "source": {"file": path}, "metadata": {}}


# ===========================================================================
#  f1 WIDE
# ===========================================================================
ROOT_HEAD_NOTE = (
    "# The ROOT price master. It buys from each child under ONE shared capacity\n"
    "# row; rows named rmp_* sit between the constraint markers and belong to\n"
    "# block 0, every other row is routed to the child whose service id its name\n"
    "# carries. The `with <s> in subprob_ids` guard on the objective is a\n"
    "# DISTRIBUTION requirement, not a filter: the objective travels into every\n"
    "# child's model as part of the stub.\n")


def root_model(instance, family_word):
    return (zpl_head(instance, "the ROOT price master of a %s instance" % family_word) +
            ROOT_HEAD_NOTE + "\n"
            'set subprob_ids := {read "subprobs.data" as "<1s>"};\n'
            'param cap := read "rmp.data" as "1n" use 1 comment "#";\n'
            'set choices := {read "choices.data" as "<1s,2s>" comment "#"};\n'
            'param choice_cost[choices] := read "choices.data" as "<1s,2s> 3n" comment "#";\n'
            'param choice_use [choices] := read "choices.data" as "<1s,2s> 4n" comment "#";\n'
            "\n"
            "# The interface columns, PICK$<child>$<option>, continuous by construction.\n"
            "var PICK[choices] real >= 0 <= 1;\n"
            "\n"
            "minimize total_cost:\n"
            "  sum <s,c> in choices with <s> in subprob_ids do (choice_cost[s,c] * PICK[s,c]);\n"
            "\n"
            "#@begin_constraints\n"
            "subto rmp_001: sum <s,c> in choices: (choice_use[s,c] * PICK[s,c]) <= cap;\n"
            "#@end_constraints\n"
            "\n"
            'include "Sub_01.zpl";\n')


def choose_one_template(instance):
    return (zpl_head(instance, "the root's per-child block rows") +
            "# One row per child, indexed by the child service id. The\n"
            "# `with card({...}) > 0` guard keeps an id with no choices from\n"
            "# compiling to an empty left-hand side (Zimpl error 106).\n"
            "\n"
            "subto sub000_001: forall <s> in subprob_ids with card({<s,c> in choices}) > 0 do\n"
            "  sum <s,c> in choices: PICK[s,c] == 1;\n")


def f1_mono(instance):
    return (zpl_head(instance, "the MONOLITH twin: the same problem as one LP") +
            "# Written independently of the decomposed models and of any assembler:\n"
            "# every child's convexity row and the shared capacity row in one model.\n"
            "\n"
            'set ids := {read "subprobs.data" as "<1s>"};\n'
            'param cap := read "rmp.data" as "1n" use 1 comment "#";\n'
            'set choices := {read "choices.data" as "<1s,2s>" comment "#"};\n'
            'param choice_cost[choices] := read "choices.data" as "<1s,2s> 3n" comment "#";\n'
            'param choice_use [choices] := read "choices.data" as "<1s,2s> 4n" comment "#";\n'
            "\n"
            "var PICK[choices] real >= 0 <= 1;\n"
            "\n"
            "minimize total_cost: sum <s,c> in choices: choice_cost[s,c] * PICK[s,c];\n"
            "\n"
            "subto mono_001: sum <s,c> in choices: choice_use[s,c] * PICK[s,c] <= cap;\n"
            "subto mono_002: forall <s> in ids do sum <s,c> in choices: PICK[s,c] == 1;\n")


POOLS = {}


def slope_pool(count):
    """The distinct fractions p/q with 1 <= p, q <= K, largest first, for the
    least K that offers at least twice `count` of them."""
    if count not in POOLS:
        # A pool of K holds at most K * K fractions, so no K below this one
        # can offer 2 * count of them; the search starts here.
        k = max(1, math.isqrt(max(0, 2 * count - 1)))
        while True:
            pool = sorted({Fraction(p, q) for p in range(1, k + 1) for q in range(1, k + 1)},
                          reverse=True)
            if len(pool) >= 2 * count:
                break
            k += 1
        POOLS[count] = pool
    return POOLS[count]


def convex_options(n, rng, gc, gu):
    """[(name, cost, use)] for i = 0..n-1 on a strictly convex decreasing curve:
    n-1 distinct slopes p/q drawn from the pool, largest first; segment i
    lowers the cost by gc*p and raises the usage by gu*q."""
    slopes = sorted(rng.sample(slope_pool(n - 1), n - 1), reverse=True)
    dc = [gc * f.numerator for f in slopes]
    du = [gu * f.denominator for f in slopes]
    cost = [sum(dc[i:]) for i in range(n)]
    use = [0] * n
    for i in range(1, n):
        use[i] = use[i - 1] + du[i - 1]
    return [(option_name(i), cost[i], use[i]) for i in range(n)]


def round6(v):
    """v rounded DOWN to six significant digits."""
    digits = len(str(v))
    if digits <= 6:
        return v
    step = 10 ** (digits - 6)
    return (v // step) * step


def significant(token):
    m = token.lstrip("-").replace(".", "").lstrip("0").rstrip("0")
    return len(m)


def emit_f1(instance, seed, W, n, d, s):
    if not (1 <= W <= 256 and 2 <= n <= 100000 and 1 <= d <= 16 and 1 <= s <= 64):
        raise Refused("f1 parameters out of range: children 1..256, childsize "
                      "2..100000, degeneracy 1..16, skew 1..64")
    rng = random.Random(seed)
    ids = leaf_ids(W)
    check_ids([ROOT_ID] + ids)
    children = []
    for k, sid in enumerate(ids):
        gc, gu = rng.randint(1, 3), rng.randint(1, 3)
        children.append((sid, convex_options(n * s if k == 0 else n, rng, gc, gu)))
    cap = round6(sum(max(u for (_, _, u) in opts) for _, opts in children) // 2)
    t_star, value, answers = lagrangian_optimum(children, cap)
    plateau = []
    if d > 1:
        for sid, opts in children:
            nm = answers[sid]
            (_, c, u) = [o for o in opts if o[0] == nm][0]
            idx = [o[0] for o in opts].index(nm)
            for j in range(1, d):
                opts.append(("t" + letters(idx + 1) + "w" + letters(j), c, u))
            plateau.append("%d:%s" % (sid, nm))
    params = "children=%d childsize=%d degeneracy=%d skew=%d" % (W, n, d, s)
    files = {}
    files["Pf_%s.zpl" % instance] = root_model(instance, "f1 (wide)")
    files["Sub_01.zpl"] = choose_one_template(instance)
    files["Pf_%s_mono.zpl" % instance] = f1_mono(instance)
    rows = [(sid, nm, c, u) for sid, opts in children for (nm, c, u) in opts]
    files["choices.data"] = (data_head("child_id  option  root_cost  resource_use",
                                       "Each child's options: the cost the root pays and "
                                       "the shared resource the option uses.") +
                             table(rows, [8, 10, 12, 0]))
    files["rmp.data"] = "# the shared resource capacity\n%d\n" % cap
    files["subprobs.data"] = "".join("%d\n" % sid for sid in ids)
    nodes = {"root": {"role": "master", "level": 0, "metadata": {},
                      "services": {"priceMaster": master_service(
                          "rmp_master", ROOT_ID, "dip, the only engine legal at a price master.")}}}
    bounds = {}
    for sid in ids:
        nid = "child_%d" % sid
        nodes[nid] = {"role": "subproblem", "level": 1, "metadata": {},
                      "services": {"priceSubproblem": sub_service(
                          "subproblem_model", sid, ["subprobs", "rmp", "choices"], leaf_solver())}}
        bounds["root_to_%s" % nid] = boundary("root", nid)
    meta = {
        "perfHandOptimum": "%s (%s): max over t >= 0 of sum_k min_i (cost + t * use) - t * %d, "
                           "attained at t* = %s" % (decimal_text(value), frac_text(value),
                                                     cap, frac_text(t_star)),
        "perfDegeneracy": ("d=%d: no plateau." % d) if d == 1 else (
            "d=%d: each child's least-index answer at t* = %s carries %d %s of equal "
            "cost and usage, named t<option>w<copy>; the answers are %s."
            % (d, frac_text(t_star), d - 1, "copy" if d == 2 else "copies",
               " ".join(plateau))),
        "perfSkew": ("s=%d: no skew." % s) if s == 1 else (
            "s=%d: child %d carries %d options, its siblings %d." % (s, ids[0], n * s, n)),
    }
    desc = ("Performance instance %s, family f1 (wide): a flat price-directed root over %d "
            "LP-relaxed choose-one children contending for one shared capacity row."
            % (instance, W))
    models = {"rmp_master": model_res("Pf.zpl"), "subproblem_model": model_res("Sub_01.zpl")}
    data = {"subprobs": data_res("subprobs.data", "per_service_id"),
            "rmp": data_res("rmp.data", "all_nodes"),
            "choices": data_res("choices.data", "all_nodes")}
    doc = document(instance, "f1", params, seed, desc, models, data, nodes, bounds, meta)
    return params, files, doc


# ===========================================================================
#  f2 DEEP
# ===========================================================================
def mid_model(instance, level, depth):
    """The price master every mid of `level` shares (1 <= level <= depth - 2):
    M_rmp.zpl at level 1, M<level>_rmp.zpl below it."""
    lv, up, inner = "lv%d" % level, c_name(level - 1), c_name(level)
    kid, kids = ("leaf", "leaves'") if level == depth - 2 else ("child", "children's")
    who = ("a MID's price master (shared by every mid)" if depth == 3 else
           "a level-%d MID's price master (shared by every level-%d mid)" % (level, level))
    if level == 1:
        note = ("# The interface columns %s$<mid>$<option> are priced from above and\n"
                "# declared before the inner columns %s$<%s>$<choice>, so they join no\n"
                "# block's reduced-cost index. Every file this model reads is this mid's own,\n"
                "# declared on its %s bindings; subprobs.data is the mid's own children\n"
                "# list. The inner costs are 0: the objective is replaced at run time by the\n"
                "# reduced costs arriving from the root.\n" % (up, inner, kid, kids))
    else:
        note = ("# The interface columns %s$<mid>$<option> are priced from above and\n"
                "# declared before the inner columns %s$<%s>$<choice>, so they join no\n"
                "# block's reduced-cost index. Every file this model reads is this mid's own\n"
                "# but its ancestors' option lists, all declared on its %s bindings;\n"
                "# subprobs.data is the mid's own children list. The inner costs are 0: the\n"
                "# objective is replaced at run time by the reduced costs arriving from the\n"
                "# parent mid.\n"
                "#\n"
                "# THE ANCESTORS' INTERFACE COLUMNS (%s), each over its ancestor's own\n"
                "# options, come first: the parent's stub of this mid declares them, so the\n"
                "# interface-closure rule requires this master half to declare them too. No\n"
                "# row and no objective term names them, so none of them is compiled.\n"
                % (up, inner, kid, kids, ", ".join(c_name(k) for k in range(level - 1))))
    t = (zpl_head(instance, who) + note + "\n" +
         'set %s_ids := {read "%s_ids.data" as "<1s>"};\n' % (lv, lv) +
         'param %s_cap := read "%s_cap.data" as "1n" use 1 comment "#";\n' % (lv, lv) +
         'set %s_opts := {read "%s_opts.data" as "<1s,2s>" comment "#"};\n' % (lv, lv) +
         'set %s_ch := {read "%s_ch.data" as "<1s,2s>" comment "#"};\n' % (lv, lv) +
         'param %s_cost[%s_ch] := read "%s_ch.data" as "<1s,2s> 3n" comment "#";\n' % (lv, lv, lv) +
         'param %s_use [%s_ch] := read "%s_ch.data" as "<1s,2s> 4n" comment "#";\n' % (lv, lv, lv) +
         'set %s_rel := {read "%s_rel.data" as "<1s,2s,3s,4s>" comment "#"};\n' % (lv, lv))
    for k in range(1, level):
        t += 'set lv%d_opts := {read "lv%d_opts.data" as "<1s,2s>" comment "#"};\n' % (k, k)
    t += "\n"
    if level > 1:
        t += "".join("var %s[lv%d_opts] real >= 0 <= 1;\n" % (c_name(k - 1), k)
                     for k in range(1, level)) + "\n"
    return (t +
            "var %s[%s_opts] real >= 0 <= 1;\n" % (up, lv) +
            "\n"
            "var %s[%s_ch] real >= 0 <= 1;\n" % (inner, lv) +
            "\n"
            "minimize %s_obj:\n" % lv +
            "  sum <s,c> in %s_ch with <s> in %s_ids do (%s_cost[s,c] * %s[s,c]);\n" % (lv, lv, lv, inner) +
            "\n"
            "#@begin_constraints\n"
            "subto rmp_001: sum <s,c> in %s_ch: (%s_use[s,c] * %s[s,c]) <= %s_cap;\n" % (lv, lv, inner, lv) +
            "subto rmp_002: sum <m,o> in %s_opts: %s[m,o] == 1;\n" % (lv, up) +
            "subto rmp_003: forall <m,o,s,c> in %s_rel do %s[m,o] <= %s[s,c];\n" % (lv, up, inner) +
            "#@end_constraints\n"
            "\n"
            'include "L%d_sub.zpl";\n' % level)


def child_template(instance, level, depth):
    """The per-child block rows every mid of `level` includes: L<level>_sub.zpl."""
    lv = "lv%d" % level
    if level == depth - 2:
        what = ("a mid's per-leaf block rows" if depth == 3 else
                "a level-%d mid's per-leaf block rows" % level)
        line = "# One convexity row per leaf, indexed by the leaf's service id.\n"
    else:
        what = "a level-%d mid's per-child block rows" % level
        line = "# One convexity row per child mid, indexed by the child's service id.\n"
    return (zpl_head(instance, what) + line + "\n" +
            "subto sub%03d_001: forall <s> in %s_ids with card({<s,c> in %s_ch}) > 0 do\n"
            % (level, lv, lv) +
            "  sum <s,c> in %s_ch: %s[s,c] == 1;\n" % (lv, c_name(level)))


def master_key(level):
    return "mid_master" if level == 1 else "mid_master_l%d" % level


def template_key(level, depth):
    return "leaf_model" if level == depth - 2 else "subproblem_model_l%d" % level


def f2_mono(instance, levels, depth):
    t = (zpl_head(instance, "the MONOLITH twin: the same problem as one LP") +
         "# Written independently of the decomposed models and of any assembler:\n"
         "# the root's rows, every mid's rows and every leaf's rows in one model,\n"
         "# reading the same data files from the same paths.\n"
         "\n"
         'set mids := {read "subprobs.data" as "<1s>"};\n'
         'param cap := read "rmp.data" as "1n" use 1 comment "#";\n'
         'set choices := {read "choices.data" as "<1s,2s>" comment "#"};\n'
         'param choice_cost[choices] := read "choices.data" as "<1s,2s> 3n" comment "#";\n'
         'param choice_use [choices] := read "choices.data" as "<1s,2s> 4n" comment "#";\n')
    for level, mids in enumerate(levels, 1):
        for m, _ in mids:
            t += ('set ids_%d := {read "m%d/lv%d_ids.data" as "<1s>"};\n'
                  'param cap_%d := read "m%d/lv%d_cap.data" as "1n" use 1 comment "#";\n'
                  'set ch_%d := {read "m%d/lv%d_ch.data" as "<1s,2s>" comment "#"};\n'
                  'param use_%d[ch_%d] := read "m%d/lv%d_ch.data" as "<1s,2s> 4n" comment "#";\n'
                  'set rel_%d := {read "m%d/lv%d_rel.data" as "<1s,2s,3s,4s>" comment "#"};\n'
                  % (m, m, level, m, m, level, m, m, level, m, m, m, level, m, m, level))
    t += "\nvar PICK[choices] real >= 0 <= 1;\n"
    for level, mids in enumerate(levels, 1):
        t += "var %s[%s] real >= 0 <= 1;\n" % (c_name(level), " + ".join("ch_%d" % m for m, _ in mids))
    t += ("\n"
          "minimize total_cost: sum <s,c> in choices: choice_cost[s,c] * PICK[s,c];\n"
          "\n"
          "subto mono_001: sum <s,c> in choices: choice_use[s,c] * PICK[s,c] <= cap;\n"
          "subto mono_002: forall <m> in mids do sum <m,o> in choices: PICK[m,o] == 1;\n")
    for level, mids in enumerate(levels, 1):
        up, inner = c_name(level - 1), c_name(level)
        row = "leaf" if level == depth - 2 else "child"
        for m, _ in mids:
            t += ("subto mono_cap_%d: sum <s,c> in ch_%d: use_%d[s,c] * %s[s,c] <= cap_%d;\n"
                  "subto mono_rel_%d: forall <m,o,s,c> in rel_%d do %s[m,o] <= %s[s,c];\n"
                  "subto mono_%s_%d: forall <s> in ids_%d do sum <s,c> in ch_%d: %s[s,c] == 1;\n"
                  % (m, m, m, inner, m, m, m, up, inner, row, m, m, m, inner))
    return t


def emit_f2(instance, seed, depth, counts, n, factor=None):
    if not 3 <= depth <= 5:
        raise Refused("f2 is defined at depths 3 to 5 (a root, one to three levels of "
                      "mids, leaves)")
    if len(counts) != depth - 1:
        raise Refused("f2 at depth %d wants %d children-per-level counts (the mids per "
                      "master at each mid level, then the leaves per lowest mid), not %d"
                      % (depth, depth - 1, len(counts)))
    if not (all(1 <= c <= 32 for c in counts[:-1]) and 1 <= counts[-1] <= 64
            and 2 <= n <= 100000):
        raise Refused("f2 parameters out of range: mids 1..32, leaves per mid 1..64, "
                      "childsize 2..100000 (the mids per master at every mid level)")
    rng = random.Random(seed)
    # The mids level-flattened, breadth-first, each with its parent's id.
    levels, parents, k = [], [ROOT_ID], 0
    for count in counts[:-1]:
        level = []
        for p in parents:
            for _ in range(count):
                level.append((MID_BASE_ID + 10 * k, p))
                k += 1
        levels.append(level)
        parents = [m for m, _ in level]
    mids = [m for level in levels for m, _ in level]
    L = counts[-1]
    leaves = leaf_ids(len(parents) * L)
    check_ids([ROOT_ID] + mids + leaves)
    if leaves[-1] <= mids[-1]:
        raise Refused("too many services for the pfe006 numbering: the lowest leaf %d is "
                      "not above the highest mid %d" % (leaves[-1], mids[-1]))
    kids = {}
    for level in levels[1:]:
        for m, p in level:
            kids.setdefault(p, []).append(m)
    for j, m in enumerate(parents):
        kids[m] = leaves[j * L:(j + 1) * L]
    root_children = []
    for m, _ in levels[0]:
        gc, gu = rng.randint(1, 3), rng.randint(1, 3)
        root_children.append((m, convex_options(n, rng, gc, gu)))
    cap = round6(sum(max(u for (_, _, u) in opts) for _, opts in root_children) // 2)
    per_mid = {}
    for level in levels:
        for m, _ in level:
            mine = kids[m]
            hs = [rng.randint(1, 3) for _ in mine]
            if factor is None:
                cap_m = round6((6 * sum(h * (n - 1) for h in hs)) // 10)
            else:
                cap_m = round6((factor * sum(h * (n - 1) for h in hs)) // 100)
            per_mid[m] = (mine, hs, cap_m)
    params = "depth=%d children-per-level=%s childsize=%d" % (
        depth, ",".join("%d" % c for c in counts), n)
    if factor is not None:
        params += " mid-capacity-factor=%d.%02d" % (factor // 100, factor % 100)
    files = {}
    files["Pf_%s.zpl" % instance] = root_model(instance, "f2 (deep)")
    files["Sub_01.zpl"] = choose_one_template(instance)
    for level in range(1, depth - 1):
        files["M_rmp.zpl" if level == 1 else "M%d_rmp.zpl" % level] = mid_model(instance, level, depth)
        files["L%d_sub.zpl" % level] = child_template(instance, level, depth)
    files["Pf_%s_mono.zpl" % instance] = f2_mono(instance, levels, depth)
    rows = [(m, nm, c, u) for m, opts in root_children for (nm, c, u) in opts]
    files["choices.data"] = (data_head("mid_id  option  root_cost  resource_use",
                                       "Each mid's options: the cost the root pays and the "
                                       "root's shared resource the option uses.") +
                             table(rows, [8, 10, 12, 0]))
    files["rmp.data"] = "# the root's shared resource capacity\n%d\n" % cap
    files["subprobs.data"] = "".join("%d\n" % m for m, _ in levels[0])
    for level, level_mids in enumerate(levels, 1):
        lv = "lv%d" % level
        kid = "leaf" if level == depth - 2 else "child"
        above = "the root" if level == 1 else "its parent mid"
        for m, _ in level_mids:
            mine, hs, cap_m = per_mid[m]
            p = "m%d/" % m
            files[p + "subprobs.data"] = "".join("%d\n" % c for c in mine)
            files[p + lv + "_ids.data"] = "".join("%d\n" % c for c in mine)
            files[p + lv + "_cap.data"] = "# this mid's own capacity\n%d\n" % cap_m
            files[p + lv + "_opts.data"] = (data_head("mid_id  option", "This mid's options, "
                                                      "the interface columns %s prices." % above) +
                                            table([(m, option_name(i)) for i in range(n)], [8, 0]))
            files[p + lv + "_ch.data"] = (data_head("%s_id  choice  inner_cost  mid_resource_use" % kid,
                                                    "Each %s's choices: no cost, and the mid's "
                                                    "capacity each choice uses."
                                                    % ("leaf" if kid == "leaf" else "child mid")) +
                                          table([(c, option_name(i), 0, h * i)
                                                 for c, h in zip(mine, hs) for i in range(n)],
                                                [8, 10, 4, 0]))
            files[p + lv + "_rel.data"] = (data_head("mid_id  option  %s_id  choice" % kid,
                                                     "Option k is realized when every %s of this "
                                                     "mid takes its choice k." % kid) +
                                           table([(m, option_name(i), c, option_name(i))
                                                  for i in range(n) for c in mine],
                                                 [8, 10, 8, 0]))
    nodes = {"root": {"role": "master", "level": 0, "metadata": {},
                      "services": {"priceMaster": master_service(
                          "rmp_master", ROOT_ID, "dip, the only engine legal at a price master.")}}}
    bounds = {}
    models = {"rmp_master": model_res("Pf.zpl"), "subproblem_model": model_res("Sub_01.zpl")}
    for level in range(1, depth - 1):
        models[master_key(level)] = model_res("M_rmp.zpl" if level == 1 else "M%d_rmp.zpl" % level)
        models[template_key(level, depth)] = model_res("L%d_sub.zpl" % level)
    data = {"subprobs": data_res("subprobs.data", "per_service_id"),
            "rmp": data_res("rmp.data", "all_nodes"),
            "choices": data_res("choices.data", "all_nodes")}
    # Each mid's six resources, and the refs a child of that mid binds: the
    # six, then the option lists of the mid's ancestors below the root, which
    # the mid's master reads (outermost first).
    refs_of, anc_opts = {}, {}
    for level, level_mids in enumerate(levels, 1):
        for m, p in level_mids:
            refs = []
            for key, fname, dist in (("subprobs", "subprobs.data", "all_nodes"),
                                     ("ids", "lv%d_ids.data" % level, "per_service_id"),
                                     ("cap", "lv%d_cap.data" % level, "all_nodes"),
                                     ("opts", "lv%d_opts.data" % level, "all_nodes"),
                                     ("ch", "lv%d_ch.data" % level, "all_nodes"),
                                     ("rel", "lv%d_rel.data" % level, "all_nodes")):
                rid = "m%d_%s" % (m, key)
                data[rid] = data_res("m%d/%s" % (m, fname), dist)
                refs.append(rid)
            anc_opts[m] = [] if p == ROOT_ID else anc_opts[p] + ["m%d_opts" % p]
            refs_of[m] = refs + anc_opts[m]
    for level, level_mids in enumerate(levels, 1):
        lowest = level == depth - 2
        for m, p in level_mids:
            mid_node = "mid_%d" % m
            parent_node = "root" if p == ROOT_ID else "mid_%d" % p
            if level == 1:
                sub = sub_service("subproblem_model", m, ["subprobs", "rmp", "choices"],
                                  {"kind": "cpu", "engine": "highs", "options": {}})
            else:
                sub = sub_service(template_key(level - 1, depth), m, refs_of[p],
                                  {"kind": "cpu", "engine": "highs", "options": {}})
            nodes[mid_node] = {"role": "mid", "level": level, "metadata": {}, "services": {
                "priceSubproblem": sub,
                "priceMaster": master_service(master_key(level), m, "dip; this mid's inner campaign "
                                              "over its own %s." % ("leaves" if lowest else "child mids"))}}
            bounds["%s_to_%s" % (parent_node, mid_node)] = boundary(parent_node, mid_node)
            if not lowest:
                continue
            for c in per_mid[m][0]:
                leaf_node = "leaf_%d" % c
                nodes[leaf_node] = {"role": "subproblem", "level": depth - 1, "metadata": {},
                                    "services": {"priceSubproblem": sub_service(
                                        "leaf_model", c, refs_of[m], leaf_solver())}}
                bounds["%s_to_%s" % (mid_node, leaf_node)] = boundary(mid_node, leaf_node)
    desc = ("Performance instance %s, family f2 (deep): a price-directed root over %s, depth %d."
            % (instance, ", each over ".join(["%d price-directed mids" % c for c in counts[:-1]] +
                                             ["%d LP-relaxed choose-one leaves" % L]), depth))
    meta = {"perfShape": "root %d; %s; leaves %d per mid, %d in all"
                         % (ROOT_ID, "; ".join("mids %s" % " ".join(str(m) for m, _ in level)
                                               for level in levels), L, len(leaves))}
    doc = document(instance, "f2", params, seed, desc, models, data, nodes, bounds, meta)
    return params, files, doc


# ===========================================================================
#  f3 PORTFOLIO
# ===========================================================================
def f3_root(instance, integral):
    return (zpl_head(instance, "the ROOT price master of an f3 (portfolio) instance") +
            ROOT_HEAD_NOTE + "\n"
            'set subprob_ids := {read "subprobs.data" as "<1s>"};\n'
            'param cap := read "rmp.data" as "1n" use 1 comment "#";\n'
            'set plans := {read "plans.data" as "<1s,2s>" comment "#"};\n'
            'param plan_cost[plans] := read "plans.data" as "<1s,2s> 3n" comment "#";\n'
            'param plan_use [plans] := read "plans.data" as "<1s,2s> 4n" comment "#";\n'
            'set items := {read "items.data" as "<1s,2s>" comment "#"};\n'
            'param item_cost[items] := read "items.data" as "<1s,2s> 3n" comment "#";\n'
            'set sites := {read "demand.data" as "<1s>" comment "#"};\n'
            'param demand[sites] := read "demand.data" as "<1s> 2n" comment "#";\n'
            'set supply_keys := {read "supply.data" as "<1s,2s,3s>" comment "#"};\n'
            'param supply[supply_keys] := read "supply.data" as "<1s,2s,3s> 4n" comment "#";\n'
            "\n"
            "# The interface columns: LAM$<site>$<plan>, the plan mix%s, and\n"
            "# Y$<site>$<item>, the items bought.\n"
            "var LAM[plans] %s;\n"
            "var Y[items] real >= 0;\n"
            "\n"
            "minimize total_cost:\n"
            "  sum <s,j> in plans with <s> in subprob_ids do (plan_cost[s,j] * LAM[s,j])\n"
            "  + sum <s,i> in items with <s> in subprob_ids do (item_cost[s,i] * Y[s,i]);\n"
            "\n"
            "#@begin_constraints\n"
            "subto rmp_001: sum <s,j> in plans: (plan_use[s,j] * LAM[s,j]) <= cap;\n"
            "#@end_constraints\n"
            "\n"
            'include "Sub_01.zpl";\n'
            % ((" (binary: one plan per site)" if integral else ""),
               ("binary" if integral else "real >= 0 <= 1")))


def f3_template(instance):
    return (zpl_head(instance, "the root's per-site block rows") +
            "# Every row is indexed by the site's service id: the plan mix sums to\n"
            "# one, the items bought cover the demand, and each item is capped by the\n"
            "# supply the plan mix provides. The `with card({...}) > 0` guards keep an\n"
            "# id with no plans from compiling to an empty left-hand side.\n"
            "\n"
            "subto sub000_001: forall <s> in subprob_ids with card({<s,j> in plans}) > 0 do\n"
            "  sum <s,j> in plans: LAM[s,j] == 1;\n"
            "subto sub000_002: forall <s> in subprob_ids with card({<s,i> in items}) > 0 do\n"
            "  sum <s,i> in items: Y[s,i] >= demand[s];\n"
            "subto sub000_003: forall <s,i> in items with <s> in subprob_ids do\n"
            "  Y[s,i] <= sum <s,j> in plans: supply[s,j,i] * LAM[s,j];\n")


def f3_mono(instance, integral):
    return (zpl_head(instance, "the MONOLITH twin: the same problem as one %s"
                     % ("MIP" if integral else "LP")) +
            "# Written independently of the decomposed models and of any assembler:\n"
            "# every site's rows and the shared budget row in one model.\n"
            "\n"
            'set ids := {read "subprobs.data" as "<1s>"};\n'
            'param cap := read "rmp.data" as "1n" use 1 comment "#";\n'
            'set plans := {read "plans.data" as "<1s,2s>" comment "#"};\n'
            'param plan_cost[plans] := read "plans.data" as "<1s,2s> 3n" comment "#";\n'
            'param plan_use [plans] := read "plans.data" as "<1s,2s> 4n" comment "#";\n'
            'set items := {read "items.data" as "<1s,2s>" comment "#"};\n'
            'param item_cost[items] := read "items.data" as "<1s,2s> 3n" comment "#";\n'
            'param demand[ids] := read "demand.data" as "<1s> 2n" comment "#";\n'
            'set supply_keys := {read "supply.data" as "<1s,2s,3s>" comment "#"};\n'
            'param supply[supply_keys] := read "supply.data" as "<1s,2s,3s> 4n" comment "#";\n'
            "\n"
            "var LAM[plans] %s;\n"
            "var Y[items] real >= 0;\n"
            "\n"
            "minimize total_cost: sum <s,j> in plans: plan_cost[s,j] * LAM[s,j]\n"
            "  + sum <s,i> in items: item_cost[s,i] * Y[s,i];\n"
            "\n"
            "subto mono_001: sum <s,j> in plans: plan_use[s,j] * LAM[s,j] <= cap;\n"
            "subto mono_002: forall <s> in ids do sum <s,j> in plans: LAM[s,j] == 1;\n"
            "subto mono_003: forall <s> in ids do sum <s,i> in items: Y[s,i] >= demand[s];\n"
            "subto mono_004: forall <s,i> in items do\n"
            "  Y[s,i] <= sum <s,j> in plans: supply[s,j,i] * LAM[s,j];\n"
            % ("binary" if integral else "real >= 0 <= 1"))


def emit_f3(instance, seed, W, p, n, integral):
    if not (1 <= W <= 256 and 2 <= p <= 64 and 2 <= n <= 100000):
        raise Refused("f3 parameters out of range: sites 1..256, plans-per-site 2..64, "
                      "childsize 2..100000")
    rng = random.Random(seed)
    ids = leaf_ids(W)
    check_ids([ROOT_ID] + ids)
    plans, items, supply, demand = [], [], [], []
    max_use = 0
    for sid in ids:
        g = rng.randint(1, 3)
        e = rng.randint(1, 4)
        cheap = max(1, n // 2)
        base = [rng.randint(1, 3) for _ in range(n)]
        boost = [rng.randint(0, 3) if i < cheap else 0 for i in range(n)]
        for j in range(p):
            plans.append((sid, option_name(j), rng.randint(0, 5) * j, g * j))
            for i in range(n):
                supply.append((sid, option_name(j), "i" + letters(i + 1), base[i] + j * boost[i]))
        for i in range(n):
            items.append((sid, "i" + letters(i + 1), e * (i + 1)))
        demand.append((sid, sum(base) // 2))
        max_use += g * (p - 1)
    cap = round6((4 * max_use) // 10)
    params = "sites=%d plans-per-site=%d childsize=%d%s" % (
        W, p, n, " integral=1" if integral else "")
    files = {}
    files["Pf_%s.zpl" % instance] = f3_root(instance, integral)
    files["Sub_01.zpl"] = f3_template(instance)
    files["Pf_%s_mono.zpl" % instance] = f3_mono(instance, integral)
    files["plans.data"] = (data_head("site_id  plan  fixed_cost  budget_use",
                                     "Each site's candidate plans.") + table(plans, [8, 8, 8, 0]))
    files["items.data"] = (data_head("site_id  item  unit_cost", "Each site's items.") +
                           table(items, [8, 10, 0]))
    files["supply.data"] = (data_head("site_id  plan  item  supply",
                                      "What each plan supplies of each item.") +
                            table(supply, [8, 8, 10, 0]))
    files["demand.data"] = (data_head("site_id  demand", "Each site's demand over its items.") +
                            table(demand, [8, 0]))
    files["rmp.data"] = "# the shared budget\n%d\n" % cap
    files["subprobs.data"] = "".join("%d\n" % sid for sid in ids)
    refs = ["subprobs", "rmp", "plans", "items", "supply", "demand"]
    nodes = {"root": {"role": "master", "level": 0, "metadata": {},
                      "services": {"priceMaster": master_service(
                          "rmp_master", ROOT_ID, "dip, the only engine legal at a price master.")}}}
    bounds = {}
    for sid in ids:
        nid = "site_%d" % sid
        nodes[nid] = {"role": "subproblem", "level": 1, "metadata": {},
                      "services": {"priceSubproblem": sub_service(
                          "subproblem_model", sid, refs, leaf_solver())}}
        bounds["root_to_%s" % nid] = boundary("root", nid)
    models = {"rmp_master": model_res("Pf.zpl"), "subproblem_model": model_res("Sub_01.zpl")}
    data = {"subprobs": data_res("subprobs.data", "per_service_id"),
            "rmp": data_res("rmp.data", "all_nodes")}
    for key in ("plans", "items", "supply", "demand"):
        data[key] = data_res(key + ".data", "all_nodes")
    desc = ("Performance instance %s, family f3 (portfolio): a flat price-directed root over %d "
            "sites, each taking a %s of %d candidate plans over %d items under one shared budget."
            % (instance, W, "single plan" if integral else "convex mix", p, n))
    meta = {"perfIntegral": "yes: the plan variables are binary" if integral
            else "no: every variable is continuous"}
    doc = document(instance, "f3", params, seed, desc, models, data, nodes, bounds, meta)
    return params, files, doc


# ===========================================================================
#  f4 INDUSTRIAL -- THE f4 FAMILY: A REALISTIC DEEP HIERARCHY WHOSE EVERY
#  LEVEL DECIDES SOMETHING OF ITS OWN.
#
#  WHY IT EXISTS. The f2 family, on which the other deep rows are measured,
#  is ALGEBRAICALLY REDUNDANT: its rmp_003 rows
#  P[m,o] <= C[c,o], one per (option, child), together with rmp_002
#  (sum_o P[m,o] == 1) and sub_001 (sum_o C[c,o] == 1 per child) give
#  sum_o (C[c,o] - P[m,o]) = 0 with every term non-negative, hence C = P at
#  EVERY level. The consequence: the 2016 x 2200 stalled
#  subtree collapses to a 4 x 200 choose-one and agrees with it to 4.55e-13.
#  So the deep stalls, the pool's 9x, the farm's 1.68x and the selector's
#  0.70x are all measured on one pathology.
#
#  THE MODEL, in one paragraph. A LEAF is a production unit of one of three
#  kinds: CHOOSE (a convex combination of n options, each with a cost, an
#  output and a use of each of R = 4 shared resources), PLAN (the plan-mix
#  shape B: p plans by n items, the plan mix supplying each item's cap) and
#  NET (a transportation LP, s sources by t sinks, dense arcs, arc costs,
#  arcs consuming the shared resources). Every MID is a plant or a region with
#  decisions of its OWN -- a capacity expansion y_u per shared resource (a
#  cost per unit, bounded) and a local processing level z (its own cost and
#  bounds) -- and rows of its own: its children's resource use plus its local
#  use is bounded by its base capacity PLUS y_u; its children's output plus
#  z's output meets its demand share; and it REPORTS four quantities upward
#  through interface columns its parent's rows consume -- its total cost, its
#  output, its use of each shared resource and its expansion spend. The ROOT
#  has a global demand row (the level-1 outputs sum to at least D), a global
#  capacity row per resource, and a global expansion budget over the mids'
#  reported expansion spend.
#
#  WHY THAT IS NOT f2. A mid's interface to its parent is 3 + R columns, not a
#  choose-one over an option list, and NO row pairs one level's variable with
#  one of another's: every coupling is an AGGREGATE (a sum over children)
#  bounded by a quantity the mid itself decides. The (option, choice)
#  realization relation f2's collapse needs does not occur anywhere in the
#  family.
#
#  WHERE THE COST LIVES, AND WHY IT HAS TO LIVE THERE. Ruling D8
#  (pf_MidPricing.h): when a parent prices a mid, the mid's inner objective is
#  set to the arriving reduced costs on the name-matched INTERFACE columns and
#  to 0.0 on EVERY other column. A cost written into a mid's own objective
#  would therefore be ZEROED during pricing and never optimised. The whole
#  objective consequently sits at the ROOT, over the mids' reported-cost
#  columns -- `minimize total_cost: sum_m MCST[m]` -- and each level's own
#  costs reach it through that level's own rmp_cst row, which bounds MCST
#  below by its children's cost plus its own expansion and local cost. Every
#  mid's objective is 0 on its children's columns, exactly as f2's is, and for
#  the same reason.
#
#  WHY THE REPORTING ROWS ARE INEQUALITIES AND NOT DEFINITIONS. MCST, MUSE and
#  MXPD are bounded BELOW by what they report and MOUT bounded ABOVE by it,
#  each in the direction the consumer of the number pushes: the objective
#  pushes MCST down, the root's capacity row pushes MUSE down, its budget row
#  pushes MXPD down and its demand row pushes MOUT up. So every one of them is
#  TIGHT at the optimum and the arithmetic is exactly the equality's -- while
#  no interface column is a presolve-substitutable singleton, which an equality
#  definition would have made it (and which would have made the family's own
#  presolve-retention proof meaningless).
#
#  AND A WARNING ABOUT THAT PROOF, MEASURED: THE PRESOLVE TEST IS NEARLY
#  VACUOUS. f2's own d4_c224_n200 monolith keeps 99.60 % of its rows and
#  99.64 % of its columns under HiGHS presolve -- MORE than every f4 rung --
#  and HiGHS's dependent-equation search removes 0 rows from it, because the
#  collapse above is an ANALYTICAL reduction (summing rmp_003's inequalities
#  against a convexity row) that no presolver performs. The check that
#  separates the two families is the STRUCTURAL one: 4000 rows of the
#  realization shape in f2 against 0 in every f4 instance.
#
#  FEASIBLE BY CONSTRUCTION. A nominal point is built first -- every leaf at
#  its nominal option, plan mix or flow, every mid at y = 0 and z at its lower
#  bound -- and then every capacity is set to 1.1x that point's use and every
#  demand to 0.9x its output. The nominal point is feasible with slack at
#  every level, and the optimum trades expansion cost against option cost.
#
#  A MID'S PRIVATE COLUMNS ARE PART OF ITS BLOCK, AND THAT COST A MEASUREMENT
#  TO LEARN. A mid's expansion MEXP and its local processing MLOC are its own
#  decisions, so the first version of this family declared them where only the
#  mid could see them. A MID'S REPLY IS THE POINT OF ITS WHOLE BLOCK, and its
#  block is every column of its model that no block row of ITS OWN names --
#  which is its 3 + R reported columns AND those two. A parent that does not
#  declare them cannot extract the point at all: pfExtractPoint() fails on the
#  unknown name, no column is ever built, and the first f4 run came back at the
#  root's DECLARED block relaxation's optimum (155.0 against the monolith's
#  324.29677419) with support=0 on every reply and PF_MID_INNER_BEGIN saying
#  interfaceColumns=12 where the parent knew 7. So they carry the SAME PREFIX
#  as the mid's reported columns, every parent declares them, and two more
#  per-child rows bound them -- and the mid's own bounds on them are rmp_* ROWS
#  rather than column bounds, so a parent's declaration and a mid's cannot
#  disagree about a bound.
# ===========================================================================
F4_RESOURCES = 4
LEAF_KINDS = ("choose", "plan", "net")


def res_name(r):
    """The shared resources: ua, ub, uc, ud. Letters only, so no row name a
    resource index expands into can carry a service id."""
    return "u" + letters(r + 1)


def item_name(i):
    return "i" + letters(i + 1)


def src_name(i):
    return "s" + letters(i + 1)


def snk_name(i):
    return "t" + letters(i + 1)


# ===========================================================================
#  EXPOSURE (--expose-integers)
#
#  THE DEFINITION: every integer variable of a mid's
#  subtree that the mid's parent does not already see gets a COPY in the mid's
#  own model, linked by an equality row in the mid's MASTER to the child
#  variable it copies (for a grandchild's, to the child mid's own copy), and
#  the copy joins the mid's interface, declared INTEGER with the original's
#  bounds AT THE PARENT.
#
#  In the f4 integral family the hidden integer decisions are the LEAVES' plan
#  choices, `LAM[<leaf,plan>] binary`. The exposed copy is
#  `<prefix>MLAM[<reporting service id>, <tag>]`.
#
#  WHY IT IS INDEXED BY THE REPORTING SERVICE ID AND A LETTERS-ONLY TAG, AND
#  NOT BY THE (leaf, plan) KEY IT COPIES -- which is what the first version of
#  this option did, and the stack refused it by name in 13 seconds:
#
#    serviceErrors: code=zimpl.row_spans_two_children origin=1038
#    detail=row sub000_008_;oa@10058@1048; is not rmp*-named and carries two
#    different child service ids (1048, 10058) ... Rename it rmp_* -- a row
#    relating variables of two children is the master's row (Z29).
#
#  The refusal is right and it is not only about the row's name: PlasticFog
#  routes a COLUMN to a block by the service id the column's own name carries
#  (`pf_ServiceIdToken.h`, whole decimal token, and `pf_BlockPlan.cpp`), so
#  `MLAM$10058$oa` would have been routed to the LEAF's block when it is the
#  MID's column. An exposed copy is a column of the mid that reports it, so its
#  name carries THAT mid's id, exactly as `MOUT$1048` does, and its second
#  index is a tag from `letters()` -- `da`, `db`, ... -- which contains no digit
#  at all and therefore cannot be mistaken for any service id (`c_name`'s own
#  reason for being letters-only).
#
#  The map from a tag to the thing it copies lives in one new data table per
#  master: `mdec.data` at the root (`<mid> <tag>`, the index alone, which is all
#  the root needs) and `m<mid>/lv<L>_dec.data` at a mid
#  (`<mid> <tag> <source id> <source key>`, the LINK), whose source is the
#  leaf's `(leaf, plan)` at the lowest mid level and the child mid's own
#  `(child, tag)` above it. The link row is `rmp_*`-named, so it is the
#  master's own row and may legitimately name two children; every per-child
#  bound row carries one service id and one tag.
#
#  AT THE PARENT the copy is INTEGER: that is what makes a MIX of two of the
#  child's columns show up as a FRACTIONAL decision the search can branch on,
#  which is the whole mechanism under test. AT THE MID ITSELF the copy is
#  CONTINUOUS by default -- the link row makes it integral whenever the leaves
#  are, and a continuous copy costs the mid's own DIP no branch rows -- and
#  `--expose-self-integer` declares it integer there too, so the difference is
#  measurable rather than assumed. Copies carry NO cost; the objective is
#  untouched, and the MONOLITH TWIN IS NOT TOUCHED AT ALL, so the oracle of an
#  exposed instance is its unexposed twin's by construction and is still taken
#  freshly by cbc AND highs.
# ===========================================================================

F4_XP_ROOT_READS = (
    "# M-17: the exposed integer decisions, one row per decision, `<mid> <tag>`:\n"
    "# which level-1 mid reports the copy, under which letters-only tag. The root\n"
    "# needs the INDEX and nothing else -- what each tag copies is the reporting\n"
    "# mid's own business, and its own lv<L>_dec.data carries that link.\n"
    'set xdec := {read "mdec.data" as "<1s,2s>" comment "#"};\n')

F4_XP_ROOT_VARS = (
    "\n# M-17: the EXPOSED copies, INTEGER at the parent -- a mixture of two of a\n"
    "# mid's columns that differ in a hidden decision is fractional HERE, which is\n"
    "# what the search can branch on. Bounds are per-child rows in Sub_01.zpl,\n"
    "# like every other interface column of this master.\n"
    "var MLAM[xdec] integer >= 0 <= 1;\n")

F4_XP_ROOT_ROWS = (
    "subto sub000_008: forall <s,k> in xdec with <s> in subprob_ids do\n"
    "  MLAM[s,k] <= 1;\n"
    "subto sub000_009: forall <s,k> in xdec with <s> in subprob_ids do\n"
    "  MLAM[s,k] >= 0;\n")


def f4_xp_mid_reads(lv):
    """`<mid> <tag> <source id> <source key>`: xdec is the LINK, xown this
    mid's own copies' index, xsrc the index of the thing each one copies --
    a child mid's own (child, tag) above the lowest mid level, and a leaf's
    (leaf, plan) at it."""
    return ("# M-17: this mid's exposed integer decisions and what each one copies.\n"
            'set xdec := {read "%s_dec.data" as "<1s,2s,3s,4s>" comment "#"};\n'
            'set xown := {read "%s_dec.data" as "<1s,2s>" comment "#"};\n'
            'set xsrc := {read "%s_dec.data" as "<3s,4s>" comment "#"};\n' % (lv, lv, lv))


def f4_pre(level):
    """The prefix a master at `level` gives its CHILDREN's interface columns:
    the root's children are MOUT/MUSE/MCST/MXPD, a level-1 mid's children are
    CMOUT/..., a level-2 mid's CCMOUT/... -- c_name()'s own convention."""
    return "C" * level


def f4_reads_leaf(kind, lv, integral=False, plan_own_index=False):
    """The leaf-kind data a mid at the LOWEST mid level reads (all_nodes), and
    the columns it declares. Returned as (reads, vars, zero_objective).

    with `integral`, a PLAN leaf's plan-choice column LAM is
    BINARY instead of a convex weight, so each leaf block is a MIP whose LP
    relaxation is fractional -- the leaf's own sub*_001 row makes one leaf's
    LAM sum to 1, so binary means "choose ONE plan" where real meant "mix
    them". Only the PLAN kind takes it, exactly as f3's --integral binds only
    f3's own plan variables: a CHOOSE leaf's LCH IS f2's realization weight and
    a NET leaf's LFL is a flow, and making either binary would be a different
    family rather than this family's integer form.

THE PLAN KIND'S INDEXING DEFECT IS CORRECTED BEHIND
    `plan_own_index`, BECAUSE THE GATE FORBIDS CHANGING AN EXISTING ROW's
    BYTES. Without it `pdem` is the only parameter in any leaf kind indexed by `kids` --
    the MID's children set -- instead of by a set read from its own data file.
    A child compiles this model with its OWN `lv1_kids.data`, which names only
    itself, while `lv1_pdem.data` beside it names every sibling, so Zimpl
    refuses the first sibling key it reads:

        *** Error 134: Illegal element <"10058"> for symbol
        *** File: 10038.zpl Line 52
        *** pdem[kids] := read "lv1_pdem.data" as "<1s> 2n" comment "#";

    which is why NO f4 plan instance completes a campaign without it, not even
    `f4_d4_c224_plan_p16_n2000`.
    `plan_own_index` reads `pdem`'s own index set like every
    other parameter, so sibling keys are legal and `pdem[s]` for `s in kids`
    still resolves because kids is a subset of pd. It defaults OFF: with it off
    every existing manifest row regenerates BYTE-IDENTICALLY, which the gate
    requires; part C's own rows pass `--plan-own-index`."""
    if kind == "choose":
        reads = ('set ch := {read "%s_opts.data" as "<1s,2s>" comment "#"};\n'
                 'param lcost[ch] := read "%s_opts.data" as "<1s,2s> 3n" comment "#";\n'
                 'param lout [ch] := read "%s_opts.data" as "<1s,2s> 4n" comment "#";\n'
                 'param lzero[ch] := read "%s_opts.data" as "<1s,2s> 5n" comment "#";\n'
                 'param luse[ch * res] := read "%s_ouse.data" as "<1s,2s,3s> 4n" comment "#";\n'
                 % (lv, lv, lv, lv, lv))
        decl = "var LCH[ch] real >= 0 <= 1;\n"
        obj = "  sum <s,c> in ch with <s> in kids do (lzero[s,c] * LCH[s,c]);\n"
    elif kind == "plan":
        reads = ('set pl := {read "%s_plans.data" as "<1s,2s>" comment "#"};\n'
                 'param pcost[pl] := read "%s_plans.data" as "<1s,2s> 3n" comment "#";\n'
                 'param pzero[pl] := read "%s_plans.data" as "<1s,2s> 4n" comment "#";\n'
                 'param puse[pl * res] := read "%s_puse.data" as "<1s,2s,3s> 4n" comment "#";\n'
                 'set it := {read "%s_items.data" as "<1s,2s>" comment "#"};\n'
                 'param icost[it] := read "%s_items.data" as "<1s,2s> 3n" comment "#";\n'
                 'set sk := {read "%s_supply.data" as "<1s,2s,3s>" comment "#"};\n'
                 'param supply[sk] := read "%s_supply.data" as "<1s,2s,3s> 4n" comment "#";\n'
                 + ('set pd := {read "%s_pdem.data" as "<1s>" comment "#"};\n'
                    'param pdem[pd] := read "%s_pdem.data" as "<1s> 2n" comment "#";\n'
                    % (lv, lv) if plan_own_index else
                    'param pdem[kids] := read "%s_pdem.data" as "<1s> 2n" comment "#";\n'
                    % (lv,))) % (lv, lv, lv, lv, lv, lv, lv, lv)
        decl = ("var LAM[pl] %s;\n" % ("binary" if integral else "real >= 0 <= 1") +
                "var LYI[it] real >= 0;\n")
        obj = "  sum <s,j> in pl with <s> in kids do (pzero[s,j] * LAM[s,j]);\n"
    else:
        reads = ('set ar := {read "%s_arcs.data" as "<1s,2s,3s>" comment "#"};\n'
                 'param acost[ar] := read "%s_arcs.data" as "<1s,2s,3s> 4n" comment "#";\n'
                 'param azero[ar] := read "%s_arcs.data" as "<1s,2s,3s> 5n" comment "#";\n'
                 'param ause[ar * res] := read "%s_ause.data" as "<1s,2s,3s,4s> 5n" comment "#";\n'
                 'set ns := {read "%s_nsup.data" as "<1s,2s>" comment "#"};\n'
                 'param nsup[ns] := read "%s_nsup.data" as "<1s,2s> 3n" comment "#";\n'
                 'set nd := {read "%s_ndem.data" as "<1s,2s>" comment "#"};\n'
                 'param ndem[nd] := read "%s_ndem.data" as "<1s,2s> 3n" comment "#";\n'
                 % (lv, lv, lv, lv, lv, lv, lv, lv))
        decl = "var LFL[ar] real >= 0;\n"
        obj = "  sum <s,a,b> in ar with <s> in kids do (azero[s,a,b] * LFL[s,a,b]);\n"
    return reads, decl, obj


def f4_leaf_expr(kind, what, u=None):
    """A LEAF child's contribution to one of its mid's aggregate rows, as a
    Zimpl sum over the mid's whole children set."""
    if kind == "choose":
        if what == "cost": return "sum <s,c> in ch: lcost[s,c] * LCH[s,c]"
        if what == "out":  return "sum <s,c> in ch: lout[s,c] * LCH[s,c]"
        if what == "use":  return "sum <s,c> in ch: luse[s,c,%s] * LCH[s,c]" % u
    if kind == "plan":
        if what == "cost": return ("sum <s,j> in pl: pcost[s,j] * LAM[s,j]"
                                   " + sum <s,i> in it: icost[s,i] * LYI[s,i]")
        if what == "out":  return "sum <s,i> in it: LYI[s,i]"
        if what == "use":  return "sum <s,j> in pl: puse[s,j,%s] * LAM[s,j]" % u
    if kind == "net":
        if what == "cost": return "sum <s,a,b> in ar: acost[s,a,b] * LFL[s,a,b]"
        if what == "out":  return "sum <s,a,b> in ar: LFL[s,a,b]"
        if what == "use":  return "sum <s,a,b> in ar: ause[s,a,b,%s] * LFL[s,a,b]" % u
    raise Refused("f4: no leaf expression for %r/%r" % (kind, what))


def f4_mid_expr(dn, what, u=None):
    """A MID child's contribution, through its own reported interface column."""
    if what == "cost": return "sum <s> in ks: %sMCST[s]" % dn
    if what == "out":  return "sum <s> in ks: %sMOUT[s]" % dn
    if what == "use":  return "sum <s> in ks: %sMUSE[s,%s]" % (dn, u)
    if what == "xpd":  return "sum <s> in ks: %sMXPD[s]" % dn
    raise Refused("f4: no mid expression for %r" % what)


def f4_root_model(instance, expose=False):
    """The ROOT price master: the whole objective, the three global rows."""
    t = (zpl_head(instance, "the ROOT price master of an f4 (industrial) instance") +
            "# The ROOT buys its level-1 mids' REPORTED quantities: each mid reports a\n"
            "# total cost MCST, an output MOUT, a use MUSE of each shared resource and an\n"
            "# expansion spend MXPD. The objective is the sum of the reported costs and\n"
            "# nothing else -- ruling D8 zeroes a mid's own objective when the mid is\n"
            "# priced, so every level's cost reaches the objective through that level's own\n"
            "# rmp_cst row and the MCST column it bounds.\n"
            "#\n"
            "# AND IT DECLARES THE MIDS' OWN PRIVATE COLUMNS TOO -- MEXP, a capacity\n"
            "# expansion per shared resource, and MLOC, a local processing level. THAT IS\n"
            "# NOT DECORATION. A mid's reply is the point of its BLOCK, and a mid's block\n"
            "# is every column of its model that no block row of ITS OWN names -- which is\n"
            "# its 3 + R reported columns AND its two private ones. A parent that does not\n"
            "# declare them cannot extract the point at all: pfExtractPoint() fails on the\n"
            "# unknown name, the column is never built, and the first measurement of this\n"
            "# family came back at the DECLARED block relaxation's optimum (155 against the\n"
            "# monolith's 324.297) with support=0 on every reply. So they are declared\n"
            "# here, bounded by per-child rows in Sub_01.zpl, and carried along in every\n"
            "# column exactly as Dantzig-Wolfe carries a block's own variables.\n"
            "#\n"
            "# Rows named rmp_* sit between the constraint markers and belong to block 0;\n"
            "# the per-child rows are in Sub_01.zpl and are routed by the service id their\n"
            "# names carry. The `with <s> in subprob_ids` guard on the objective is a\n"
            "# DISTRIBUTION requirement, not a filter: the objective travels into every\n"
            "# child's model as part of the stub.\n"
            "\n"
            'set subprob_ids := {read "subprobs.data" as "<1s>"};\n'
            'param rdem := read "rmp.data" as "1n" use 1 comment "#";\n'
            'param rbud := read "rmp.data" as "2n" use 1 comment "#";\n'
            'set res := {read "rcap.data" as "<1s>" comment "#"};\n'
            'param rcap[res] := read "rcap.data" as "<1s> 2n" comment "#";\n'
            'set mids := {read "mcaps.data" as "<1s>" comment "#"};\n'
            'param outcap[mids] := read "mcaps.data" as "<1s> 2n" comment "#";\n'
            'param costcap[mids] := read "mcaps.data" as "<1s> 3n" comment "#";\n'
            'param xpdcap[mids] := read "mcaps.data" as "<1s> 4n" comment "#";\n'
            'param mdem[mids] := read "mcaps.data" as "<1s> 5n" comment "#";\n'
            'param cfloor[mids] := read "mcaps.data" as "<1s> 6n" comment "#";\n'
            'param locbnd[mids] := read "mcaps.data" as "<1s> 7n" comment "#";\n'
            'param usecap[mids * res] := read "muse.data" as "<1s,2s> 3n" comment "#";\n'
            'param expbnd[mids * res] := read "muse.data" as "<1s,2s> 4n" comment "#";\n'
            "\n"
            "# The interface columns, continuous by construction. No upper bound here:\n"
            "# every cap is a per-child ROW in Sub_01.zpl, so this master and a child's\n"
            "# stub declare the identical columns with the identical bounds.\n"
            "var MOUT[<s> in mids] real >= mdem[s];\n"
            "var MUSE[<s,u> in mids * res] real >= 0 <= usecap[s,u];\n"
            "var MCST[<s> in mids] real >= 0 <= costcap[s];\n"
            "var MXPD[<s> in mids] real >= 0 <= xpdcap[s];\n"
            "var MEXP[<s,u> in mids * res] real >= 0 <= expbnd[s,u];\n"
            "var MLOC[<s> in mids] real >= 0 <= locbnd[s];\n"
            "\n"
            "minimize total_cost:\n"
            "  sum <s> in mids with <s> in subprob_ids do (MCST[s]);\n"
            "\n"
            "#@begin_constraints\n"
            "subto rmp_dem: sum <s> in mids: MOUT[s] >= rdem;\n"
            "subto rmp_cap: forall <u> in res do\n"
            "  sum <s> in mids: MUSE[s,u] <= rcap[u];\n"
            "subto rmp_bud: sum <s> in mids: MXPD[s] <= rbud;\n"
            "#@end_constraints\n"
            "\n"
            'include "Sub_01.zpl";\n')
    if expose:
        # Inserted rather than interleaved so the UNEXPOSED bytes of this model
        # cannot move; each anchor is asserted, because a replace that silently
        # matches nothing is exactly the kind of instrument defect to guard against.
        for anchor, extra in (
                ('param expbnd[mids * res] := read "muse.data" as "<1s,2s> 4n" comment "#";\n',
                 F4_XP_ROOT_READS),
                ("var MLOC[<s> in mids] real >= 0 <= locbnd[s];\n", F4_XP_ROOT_VARS)):
            if t.count(anchor) != 1:
                raise Refused("f4 --expose-integers: root-model anchor %r occurs %d times"
                              % (anchor[:40], t.count(anchor)))
            t = t.replace(anchor, anchor + extra, 1)
    return t


def f4_root_template(instance, expose=False):
    """The root's per-child block rows: VALID constraints of a level-1 mid's
    own polyhedron, naming every one of its block's columns so the block holds
    them all. Valid, not tight: the mid returns points of its TRUE subtree
    polyhedron and DW's optimum is the monolith's either way."""
    return (zpl_head(instance, "the root's per-child block rows") +
            "# One group per level-1 mid, indexed by its service id. Every row is a\n"
            "# constraint the mid's own rows already imply, so a point the mid returns\n"
            "# satisfies all of them:\n"
            "#   _001  its cost is at least its cheapest unit cost times its output\n"
            "#         (cfloor is the least cost-per-unit-output anywhere in its subtree,\n"
            "#         rounded DOWN, so the row is valid by construction);\n"
            "#   _002  its output is at least its own demand share (its rmp_dem row);\n"
            "#   _003  its use of each resource is at most the whole subtree's use at\n"
            "#         every leaf's most resource-hungry option;\n"
            "#   _004  its cost is at most that same worst case;\n"
            "#   _005  its expansion spend is at most every expansion at its bound; and\n"
            "#   _006/_007 its own expansion and local processing are inside the bounds\n"
            "#         its own model gives them -- the rows that make those two PRIVATE\n"
            "#         columns part of this block, which is what lets the parent extract\n"
            "#         the point the mid replies with at all.\n"
            "#\n"
            "# EVERY ROW IS GUARDED BY `<s> in mids`, AND THAT GUARD IS LOAD-BEARING. A\n"
            "# per_service_id collection is narrowed to its own id at a SUBPROBLEM but\n"
            "# reaches a MASTER WHOLE -- carrying every subproblem service id in the\n"
            "# document, leaves included -- so `forall <s> in subprob_ids` alone would ask\n"
            "# this root for MCST[<a leaf id>] and Zimpl would refuse it (error 142,\n"
            "# unknown index). `mids` is read from mcaps.data, an all_nodes resource that\n"
            "# names exactly the level-1 mids, so the intersection is this root's children\n"
            "# at the root and the one receiving child at a child. It is f2's own\n"
            "# `card({...}) > 0` guard in the form this family needs.\n"
            "\n"
            "subto sub000_001: forall <s> in mids with <s> in subprob_ids do\n"
            "  MCST[s] - cfloor[s] * MOUT[s] >= 0;\n"
            "subto sub000_002: forall <s> in mids with <s> in subprob_ids do\n"
            "  MOUT[s] >= mdem[s];\n"
            "subto sub000_003: forall <s,u> in mids * res with <s> in subprob_ids do\n"
            "  MUSE[s,u] <= usecap[s,u];\n"
            "subto sub000_004: forall <s> in mids with <s> in subprob_ids do\n"
            "  MCST[s] <= costcap[s];\n"
            "subto sub000_005: forall <s> in mids with <s> in subprob_ids do\n"
            "  MXPD[s] <= xpdcap[s];\n"
            "subto sub000_006: forall <s,u> in mids * res with <s> in subprob_ids do\n"
            "  MEXP[s,u] <= expbnd[s,u];\n"
            "subto sub000_007: forall <s> in mids with <s> in subprob_ids do\n"
            "  MLOC[s] <= locbnd[s];\n" +
            ("" if not expose else
             "# M-17: and the EXPOSED copies, so each one joins the block of the mid\n"
             "# that reports it -- the same guard that makes every row above that\n"
             "# mid's.\n" + F4_XP_ROOT_ROWS))


def f4_fused_reads(kind, lv):
    """THE FUSED FORM (part H): what a level-(depth-3) mid reads so that each of
    its CHILD MIDS and that child's leaves are ONE leaf block it prices as one
    LP. The child's own numbers and its leaves' option tables arrive in files of
    the PARENT's directory, keyed by the child's service id -- which is what
    makes them deliverable at all: in the unfused form every mid reads only its
    OWN directory, and two children's `lv<N>_ocap.data` would collide on one
    basename."""
    reads = ('set fown := {read "%s_fown.data" as "<1s>" comment "#"};\n'
             'param fdem [fown] := read "%s_fown.data" as "<1s> 2n" comment "#";\n'
             'param frate[fown] := read "%s_fown.data" as "<1s> 3n" comment "#";\n'
             'param floc [fown] := read "%s_fown.data" as "<1s> 4n" comment "#";\n'
             'param flo  [fown] := read "%s_fown.data" as "<1s> 5n" comment "#";\n'
             'param fhi  [fown] := read "%s_fown.data" as "<1s> 6n" comment "#";\n'
             'param fbase[fown * res] := read "%s_focap.data" as "<1s,2s> 3n" comment "#";\n'
             'param fecst[fown * res] := read "%s_focap.data" as "<1s,2s> 4n" comment "#";\n'
             'param febnd[fown * res] := read "%s_focap.data" as "<1s,2s> 5n" comment "#";\n'
             'param fluse[fown * res] := read "%s_focap.data" as "<1s,2s> 6n" comment "#";\n'
             % (lv, lv, lv, lv, lv, lv, lv, lv, lv, lv))
    if kind == "choose":
        reads += ('set fch := {read "%s_fopts.data" as "<1s,2s,3s>" comment "#"};\n'
                  'set fin := {read "%s_fopts.data" as "<1s,2s>" comment "#"};\n'
                  'param fcost[fch] := read "%s_fopts.data" as "<1s,2s,3s> 4n" comment "#";\n'
                  'param fout [fch] := read "%s_fopts.data" as "<1s,2s,3s> 5n" comment "#";\n'
                  'param fuse [fch * res] := read "%s_fouse.data" as "<1s,2s,3s,4s> 5n" comment "#";\n'
                  % (lv, lv, lv, lv, lv))
        decl = "var FLCH[fch] real >= 0 <= 1;\n"
    else:
        reads += ('set far := {read "%s_farcs.data" as "<1s,2s,3s,4s>" comment "#"};\n'
                  'set fin := {read "%s_farcs.data" as "<1s,2s>" comment "#"};\n'
                  'param facst[far] := read "%s_farcs.data" as "<1s,2s,3s,4s> 5n" comment "#";\n'
                  'param fause[far * res] := read "%s_fause.data" as "<1s,2s,3s,4s,5s> 6n" comment "#";\n'
                  'set fns := {read "%s_fnsup.data" as "<1s,2s,3s>" comment "#"};\n'
                  'param fnsup[fns] := read "%s_fnsup.data" as "<1s,2s,3s> 4n" comment "#";\n'
                  'set fnd := {read "%s_fndem.data" as "<1s,2s,3s>" comment "#"};\n'
                  'param fndem[fnd] := read "%s_fndem.data" as "<1s,2s,3s> 4n" comment "#";\n'
                  % (lv, lv, lv, lv, lv, lv, lv, lv))
        decl = "var FFL[far] real >= 0;\n"
    return reads, decl


def f4_fused_expr(kind, what, u=None):
    """A FUSED block's inner leaves' contribution to its own rows, summed over
    the whole (child mid, leaf, option) key so one `forall <s> in ks` row per
    child mid holds that child's entire subtree."""
    if kind == "choose":
        if what == "cost": return "sum <s,l,c> in fch: fcost[s,l,c] * FLCH[s,l,c]"
        if what == "out":  return "sum <s,l,c> in fch: fout[s,l,c] * FLCH[s,l,c]"
        if what == "use":  return "sum <s,l,c> in fch: fuse[s,l,c,%s] * FLCH[s,l,c]" % u
    else:
        if what == "cost": return "sum <s,l,a,b> in far: facst[s,l,a,b] * FFL[s,l,a,b]"
        if what == "out":  return "sum <s,l,a,b> in far: FFL[s,l,a,b]"
        if what == "use":  return "sum <s,l,a,b> in far: fause[s,l,a,b,%s] * FFL[s,l,a,b]" % u
    raise Refused("f4: no fused expression for %r/%r" % (kind, what))


def f4_fused_template(instance, level, kind):
    """A FUSED block's rows: the child mid's OWN rows and its leaves' full
    models, every one indexed by the CHILD MID's service id so the whole
    subtree is one block routed to one service."""
    dn = f4_pre(level)
    return (zpl_head(instance, "a level-%d mid's per-child FUSED block rows" % level) +
            "# ONE BLOCK PER CHILD MID, holding that mid's own rows and variables AND its\n"
            "# leaves' full models -- priced as one LP by one service. Every row is\n"
            "# indexed by the CHILD MID's service id (the leaf label is a second index and\n"
            "# is not a service in this document), so the block plan routes the whole\n"
            "# subtree to that one child. The rows are the child's own rmp_* rows of the\n"
            "# unfused form, verbatim, plus its leaves' own rows.\n"
            "\n"
            + ("subto sub%03d_001: forall <s,l> in fin with <s> in kids do\n"
               "  sum <s,l,c> in fch: FLCH[s,l,c] == 1;\n" % level
               if kind == "choose" else
               "subto sub%03d_001: forall <s,l,a> in fns with <s> in kids do\n"
               "  sum <s,l,a,b> in far: FFL[s,l,a,b] <= fnsup[s,l,a];\n"
               "subto sub%03d_00a: forall <s,l,b> in fnd with <s> in kids do\n"
               "  sum <s,l,a,b> in far: FFL[s,l,a,b] >= fndem[s,l,b];\n" % (level, level)) +
            "subto sub%03d_002: forall <s,u> in fown * res with <s> in kids do\n"
            "  (%s) + fluse[s,u] * %sMLOC[s] - %sMEXP[s,u] <= fbase[s,u];\n"
            % (level, f4_fused_expr(kind, "use", "u"), dn, dn) +
            "subto sub%03d_003: forall <s,u> in fown * res with <s> in kids do\n"
            "  %sMUSE[s,u] - (%s) - fluse[s,u] * %sMLOC[s] >= 0;\n"
            % (level, dn, f4_fused_expr(kind, "use", "u"), dn) +
            "subto sub%03d_004: forall <s> in fown with <s> in kids do\n"
            "  %sMOUT[s] - (%s) - frate[s] * %sMLOC[s] <= 0;\n"
            % (level, dn, f4_fused_expr(kind, "out"), dn) +
            "subto sub%03d_005: forall <s> in fown with <s> in kids do\n"
            "  (%s) + frate[s] * %sMLOC[s] >= fdem[s];\n"
            % (level, f4_fused_expr(kind, "out"), dn) +
            "subto sub%03d_006: forall <s> in fown with <s> in kids do\n"
            "  %sMCST[s] - (%s) - (sum <uu> in res: fecst[s,uu] * %sMEXP[s,uu])\n"
            "    - floc[s] * %sMLOC[s] >= 0;\n"
            % (level, dn, f4_fused_expr(kind, "cost"), dn, dn) +
            "subto sub%03d_007: forall <s> in fown with <s> in kids do\n"
            "  %sMXPD[s] - (sum <uu> in res: fecst[s,uu] * %sMEXP[s,uu]) >= 0;\n"
            % (level, dn, dn) +
            "subto sub%03d_008: forall <s,u> in fown * res with <s> in kids do\n"
            "  %sMEXP[s,u] <= febnd[s,u];\n" % (level, dn) +
            "subto sub%03d_009: forall <s> in fown with <s> in kids do\n"
            "  %sMLOC[s] <= fhi[s];\n" % (level, dn))


def f4_mid_model(instance, level, depth, kind, fused=False, integral=False,
                 plan_own_index=False, equality_reporting=False, expose=False,
                 expose_self_integer=False):
    # `rel_ge` and `rel_le` are the RELATION each reporting row
    # is written with. Default they are the inequalities this family has always
    # used -- each reported column bounded in the direction its consumer pushes,
    # tight at the optimum without being a definition. Under
    # --equality-reporting all four become `==`, which is the control for the
    # review's point that a PRICING objective can be rewarded for slack in a
    # row the root's objective would have closed.
    rel_ge = "==" if equality_reporting else ">="
    rel_le = "==" if equality_reporting else "<="
    """The price master every mid of `level` shares: M_rmp.zpl at level 1,
    M<level>_rmp.zpl below it. `kind` is the leaf kind, which matters only at
    the lowest mid level (level == depth - 2)."""
    lv = "lv%d" % level
    up, dn = f4_pre(level - 1), f4_pre(level)
    lowest = (level == depth - 2)
    who = ("a MID's price master (shared by every mid)" if depth == 3 else
           "a level-%d MID's price master (shared by every level-%d mid)" % (level, level))
    t = (zpl_head(instance, who) +
         "# THIS MID'S OWN DECISIONS are %sMEXP (a capacity expansion per shared\n"
         "# resource, bounded, with a cost per unit) and %sMLOC (a local processing\n"
         "# level, with its own cost and bounds). They carry the SAME prefix as this\n"
         "# mid's reported columns because they are part of the same block: a mid's\n"
         "# block is every column of its model that no block row of its own names, so\n"
         "# its reply carries these two as well, and its parent declares them too.\n"
         "#\n"
         "# WHAT IT REPORTS UPWARD are %sMCST, %sMOUT, %sMUSE and %sMXPD, all indexed\n"
         "# by this mid's own service id, each bounded by the aggregate it reports in\n"
         "# the direction its consumer pushes, so each is tight at the optimum without\n"
         "# being a definition.\n"
         "#\n"
         "# The inner costs are 0 (ruling D8 zeroes a mid's objective when the mid is\n"
         "# priced), and the objective's `with <s> in kids` guard is the distribution\n"
         "# requirement that carries it into each child's stub over that child's own\n"
         "# columns alone.\n" % (up, up, up, up, up, up))
    if level > 1:
        t += ("#\n"
              "# THE ANCESTORS' COLUMNS (%s and their privates) come first: the parent's\n"
              "# stub of this mid declares them, so the interface-closure rule requires\n"
              "# this master half to declare them too. No row and no objective term names\n"
              "# them, so none of them is compiled.\n"
              % ", ".join("%sMCST" % f4_pre(k) for k in range(level - 1)))
    t += ("\n"
          'set me := {read "%s_self.data" as "<1s>"};\n'
          'set kids := {read "%s_kids.data" as "<1s>"};\n'
          'set res := {read "%s_ocap.data" as "<2s>" comment "#"};\n'
          'param basecap[me * res] := read "%s_ocap.data" as "<1s,2s> 3n" comment "#";\n'
          'param expcost[me * res] := read "%s_ocap.data" as "<1s,2s> 4n" comment "#";\n'
          'param expbnd [me * res] := read "%s_ocap.data" as "<1s,2s> 5n" comment "#";\n'
          'param locuse [me * res] := read "%s_ocap.data" as "<1s,2s> 6n" comment "#";\n'
          'param dshare [me] := read "%s_own.data" as "<1s> 2n" comment "#";\n'
          'param outrate[me] := read "%s_own.data" as "<1s> 3n" comment "#";\n'
          'param loccost[me] := read "%s_own.data" as "<1s> 4n" comment "#";\n'
          'param loclo  [me] := read "%s_own.data" as "<1s> 5n" comment "#";\n'
          'param lochi  [me] := read "%s_own.data" as "<1s> 6n" comment "#";\n'
          'param selfcst[me] := read "%s_own.data" as "<1s> 7n" comment "#";\n'
          'param selfxpd[me] := read "%s_own.data" as "<1s> 8n" comment "#";\n'
          'param selfuse[me * res] := read "%s_ocap.data" as "<1s,2s> 7n" comment "#";\n'
          % (lv, lv, lv, lv, lv, lv, lv, lv, lv, lv, lv, lv, lv, lv, lv))
    for k in range(1, level):
        t += 'set anc%d := {read "lv%d_self.data" as "<1s>"};\n' % (k, k)
    if expose:
        t += f4_xp_mid_reads(lv)
    if lowest:
        reads, decl, obj = f4_reads_leaf(kind, lv, integral, plan_own_index)
        t += reads
    else:
        t += ('set ks := {read "%s_kcap.data" as "<1s>" comment "#"};\n'
              'param kout [ks] := read "%s_kcap.data" as "<1s> 2n" comment "#";\n'
              'param kcst [ks] := read "%s_kcap.data" as "<1s> 3n" comment "#";\n'
              'param kxpd [ks] := read "%s_kcap.data" as "<1s> 4n" comment "#";\n'
              'param kdem [ks] := read "%s_kcap.data" as "<1s> 5n" comment "#";\n'
              'param kflr [ks] := read "%s_kcap.data" as "<1s> 6n" comment "#";\n'
              'param kloc [ks] := read "%s_kcap.data" as "<1s> 7n" comment "#";\n'
              'param kzero[ks] := read "%s_kcap.data" as "<1s> 8n" comment "#";\n'
              'param kuse[ks * res] := read "%s_kuse.data" as "<1s,2s> 3n" comment "#";\n'
              'param kexp[ks * res] := read "%s_kuse.data" as "<1s,2s> 4n" comment "#";\n'
              % (lv, lv, lv, lv, lv, lv, lv, lv, lv, lv))
        if fused and level == depth - 3:
            freads, fdecl = f4_fused_reads(kind, lv)
            t += freads
        # The CHILDREN's columns carry the children's own bounds, which is what
        # makes this mid's master LP bounded whatever the arriving reduced
        # costs' signs are, and which agrees with each child's own declaration
        # of the same columns field for field.
        decl = ("var %sMOUT[<s> in ks] real >= kdem[s];\n"
                "var %sMUSE[<s,u> in ks * res] real >= 0 <= kuse[s,u];\n"
                "var %sMCST[<s> in ks] real >= 0 <= kcst[s];\n"
                "var %sMXPD[<s> in ks] real >= 0 <= kxpd[s];\n"
                "var %sMEXP[<s,u> in ks * res] real >= 0 <= kexp[s,u];\n"
                "var %sMLOC[<s> in ks] real >= 0 <= kloc[s];\n"
                % (dn, dn, dn, dn, dn, dn))
        if fused and level == depth - 3:
            decl += fdecl
        if expose:
            # a CHILD MID's exposed copies. INTEGER here, because this
            # master is their parent, and named by the per-child rows in
            # L<level>_sub.zpl so each one joins its own child's block.
            decl += "var %sMLAM[xsrc] integer >= 0 <= 1;\n" % dn
        obj = "  sum <s> in ks with <s> in kids do (kzero[s] * %sMCST[s]);\n" % dn
    t += "\n"
    for k in range(1, level):
        p = f4_pre(k - 1)
        t += ("var %sMOUT[anc%d] real >= 0;\n"
              "var %sMUSE[anc%d * res] real >= 0;\n"
              "var %sMCST[anc%d] real >= 0;\n"
              "var %sMXPD[anc%d] real >= 0;\n"
              "var %sMEXP[anc%d * res] real >= 0;\n"
              "var %sMLOC[anc%d] real >= 0;\n"
              % (p, k, p, k, p, k, p, k, p, k, p, k))
        if expose:
            # an ANCESTOR's own exposed copies. The interface-closure rule
            # that puts the six lines above here puts this one here too: the
            # parent's stub of this mid declares it. No row of this master names
            # it, so none of its columns is compiled.
            t += ('set adec%d := {read "lv%d_dec.data" as "<1s,2s>" comment "#"};\n'
                  % (k, k)) + "var %sMLAM[adec%d] real >= 0 <= 1;\n" % (p, k)
    # THIS MID'S OWN REPORTED COLUMNS CARRY THEIR BOUNDS AT DECLARATION, and
    # that is not cosmetic. Bounded on ONE side only -- MCST, MUSE and MXPD
    # below by what they report and MOUT above by it -- a mid may legitimately
    # answer MOUT = 0 or MCST arbitrarily large, and its parent's per-child
    # rows (which cap MUSE, MCST and MXPD and floor MOUT at the demand share)
    # are then NOT VALID constraints of this mid's polyhedron. DIP catches
    # exactly that: the first f4 depth-4 run died in 12.288 s with every
    # level-1 mid reporting `COIN-OR raised an exception while solving the RMP:
    # Recomposed solution is not feasible`. Bounds rather than rows because a
    # row of one non-zero is a bound that presolve removes, and the family's
    # own presolve-retention proof is measured on the monolith.
    t += ("var %sMOUT[<m> in me] real >= dshare[m];\n"
          "var %sMUSE[<m,u> in me * res] real >= 0 <= selfuse[m,u];\n"
          "var %sMCST[<m> in me] real >= 0 <= selfcst[m];\n"
          "var %sMXPD[<m> in me] real >= 0 <= selfxpd[m];\n"
          "var %sMEXP[<m,u> in me * res] real >= 0 <= expbnd[m,u];\n"
          "var %sMLOC[<m> in me] real >= loclo[m] <= lochi[m];\n"
          % (up, up, up, up, up, up))
    if expose:
        # THIS MID'S OWN EXPOSED COPIES, the columns it reports upward
        # beside MCST/MOUT/MUSE/MXPD and its two private ones. They are named by
        # the rmp_dec row alone -- a MASTER row -- so they are master-only in
        # this model and the mid's reply carries them, which is what makes them
        # its parent's block columns. CONTINUOUS by default: the link row below
        # makes each one integral whenever the leaves are, and a continuous copy
        # adds no branch row to THIS mid's own master.
        t += ("var %sMLAM[xown] %s;\n"
              % (up, "integer >= 0 <= 1" if expose_self_integer else "real >= 0 <= 1"))
    t += "\n" + decl + "\n"
    t += "minimize %s_obj:\n" % lv + obj + "\n"
    cost = f4_leaf_expr(kind, "cost") if lowest else f4_mid_expr(dn, "cost")
    out = f4_leaf_expr(kind, "out") if lowest else f4_mid_expr(dn, "out")
    use = (lambda u: f4_leaf_expr(kind, "use", u)) if lowest else (lambda u: f4_mid_expr(dn, "use", u))
    t += ("#@begin_constraints\n"
          # THE REPORTED COLUMNS ARE BOUNDED HERE, AND THAT COST A MEASUREMENT.
          # Without these four rows a mid's reported columns are bounded on ONE
          # side only -- MCST, MUSE and MXPD below by what they report and MOUT
          # above by it -- so a mid may legitimately answer MOUT = 0 or MCST
          # arbitrarily large, and the parent's own per-child rows (which cap
          # MUSE, MCST and MXPD and floor MOUT at the demand share) are then NOT
          # VALID constraints of the child's polyhedron. DIP catches exactly
          # that: the first f4 depth-4 run died in 12.288 s with every level-1
          # mid reporting `COIN-OR raised an exception while solving the RMP:
          # Recomposed solution is not feasible`. These rows make the parent's
          # caps valid AND make the mid's own inner LP bounded whatever sign the
          # arriving reduced cost has -- without them a negative reduced cost on
          # MUSE is an unbounded inner problem.

          "subto rmp_cap: forall <m,u> in me * res do\n"
          "  (%s) + locuse[m,u] * %sMLOC[m] - %sMEXP[m,u] <= basecap[m,u];\n"
          % (use("u"), up, up) +
          "subto rmp_use: forall <m,u> in me * res do\n"
          "  %sMUSE[m,u] - (%s) - locuse[m,u] * %sMLOC[m] %s 0;\n"
          % (up, use("u"), up, rel_ge) +
          "subto rmp_out: forall <m> in me do\n"
          "  %sMOUT[m] - (%s) - outrate[m] * %sMLOC[m] %s 0;\n"
          % (up, out, up, rel_le) +
          "subto rmp_dem: forall <m> in me do\n"
          "  (%s) + outrate[m] * %sMLOC[m] >= dshare[m];\n" % (out, up) +
          "subto rmp_cst: forall <m> in me do\n"
          "  %sMCST[m] - (%s) - (sum <uu> in res: expcost[m,uu] * %sMEXP[m,uu])\n"
          "    - loccost[m] * %sMLOC[m] %s 0;\n" % (up, cost, up, up, rel_ge))
    if lowest:
        t += ("subto rmp_xpd: forall <m> in me do\n"
              "  %sMXPD[m] - (sum <uu> in res: expcost[m,uu] * %sMEXP[m,uu]) %s 0;\n"
              % (up, up, rel_ge))
    else:
        t += ("subto rmp_xpd: forall <m> in me do\n"
              "  %sMXPD[m] - (%s) - (sum <uu> in res: expcost[m,uu] * %sMEXP[m,uu]) %s 0;\n"
              % (up, f4_mid_expr(dn, "xpd"), up, rel_ge))
    if expose:
        # THE LINK ROW. One equality per exposed decision, from this mid's
        # own copy to the thing it copies: the LEAF's plan binary at the lowest
        # mid level, the CHILD MID's own copy above it. It is a MASTER row
        # (between the markers), so the copy is master-only here and travels
        # upward with the rest of this mid's point.
        t += ("subto rmp_dec: forall <m,k,a,b> in xdec do\n"
              "  %sMLAM[m,k] - %s[a,b] == 0;\n"
              % (up, "LAM" if lowest else "%sMLAM" % dn))
    t += "#@end_constraints\n\n"
    t += 'include "L%d_sub.zpl";\n' % level
    return t


def f4_child_template(instance, level, depth, kind, fused=False, expose=False):
    """The per-child block rows every mid of `level` includes: L<level>_sub.zpl.
    A MID child's are the same seven valid rows the root uses on its own
    children; a LEAF child's are the leaf's own model."""
    lv = "lv%d" % level
    dn = f4_pre(level)
    if fused and level == depth - 3:
        return f4_fused_template(instance, level, kind)
    if level != depth - 2:
        return (zpl_head(instance, "a level-%d mid's per-child-mid block rows" % level) +
                "# One group per child mid, indexed by the child's service id: the same\n"
                "# seven valid rows the root applies to ITS children, read from this mid's\n"
                "# own kcap/kuse files. Every row is guarded by `<s> in ks`, read from the\n"
                "# all_nodes kcap.data: `kids` is a per_service_id collection and reaches a\n"
                "# MASTER whole, carrying every subproblem service id in the document, so\n"
                "# the guard is what makes the row this mid's children's.\n"
                "\n"
                "subto sub%03d_001: forall <s> in ks with <s> in kids do\n"
                "  %sMCST[s] - kflr[s] * %sMOUT[s] >= 0;\n" % (level, dn, dn) +
                "subto sub%03d_002: forall <s> in ks with <s> in kids do\n"
                "  %sMOUT[s] >= kdem[s];\n" % (level, dn) +
                "subto sub%03d_003: forall <s,u> in ks * res with <s> in kids do\n"
                "  %sMUSE[s,u] <= kuse[s,u];\n" % (level, dn) +
                "subto sub%03d_004: forall <s> in ks with <s> in kids do\n"
                "  %sMCST[s] <= kcst[s];\n" % (level, dn) +
                "subto sub%03d_005: forall <s> in ks with <s> in kids do\n"
                "  %sMXPD[s] <= kxpd[s];\n" % (level, dn) +
                "subto sub%03d_006: forall <s,u> in ks * res with <s> in kids do\n"
                "  %sMEXP[s,u] <= kexp[s,u];\n" % (level, dn) +
                "subto sub%03d_007: forall <s> in ks with <s> in kids do\n"
                "  %sMLOC[s] <= kloc[s];\n" % (level, dn) +
                ("" if not expose else
                 "# M-17: and the child mid's EXPOSED copies, by the same guard.\n"
                 "subto sub%03d_008: forall <c,k> in xsrc with <c> in kids do\n"
                 "  %sMLAM[c,k] <= 1;\n"
                 "subto sub%03d_009: forall <c,k> in xsrc with <c> in kids do\n"
                 "  %sMLAM[c,k] >= 0;\n" % (level, dn, level, dn)))
    what = ("a mid's per-leaf block rows" if depth == 3 else
            "a level-%d mid's per-leaf block rows" % level)
    if kind == "choose":
        return (zpl_head(instance, what) +
                "# A CHOOSE leaf: a convex combination of its options. One convexity row\n"
                "# per leaf, indexed by the leaf's service id. The `with card({...}) > 0`\n"
                "# guard keeps an id with no options from compiling to an empty left-hand\n"
                "# side (Zimpl error 106).\n"
                "\n"
                "subto sub%03d_001: forall <s> in kids with card({<s,c> in ch}) > 0 do\n"
                "  sum <s,c> in ch: LCH[s,c] == 1;\n" % level)
    if kind == "plan":
        return (zpl_head(instance, what) +
                "# A PLAN leaf: M-1's plan-mix shape B. The plan mix sums to one, the items\n"
                "# bought cover the leaf's demand, and each item is capped by the supply the\n"
                "# plan mix provides.\n"
                "\n"
                "subto sub%03d_001: forall <s> in kids with card({<s,j> in pl}) > 0 do\n"
                "  sum <s,j> in pl: LAM[s,j] == 1;\n"
                "subto sub%03d_002: forall <s> in kids with card({<s,i> in it}) > 0 do\n"
                "  sum <s,i> in it: LYI[s,i] >= pdem[s];\n"
                "subto sub%03d_003: forall <s,i> in it with <s> in kids do\n"
                "  LYI[s,i] - sum <s,j> in pl: supply[s,j,i] * LAM[s,j] <= 0;\n"
                % (level, level, level))
    return (zpl_head(instance, what) +
            "# A NET leaf: a transportation LP over dense arcs. Each source ships at most\n"
            "# its supply, each sink receives at least its demand, and the two sides are\n"
            "# balanced at the nominal point with the demands at 0.9x it, so the total\n"
            "# shipped is itself a decision rather than a constant.\n"
            "\n"
            "subto sub%03d_001: forall <s,a> in ns with <s> in kids do\n"
            "  sum <s,a,b> in ar: LFL[s,a,b] <= nsup[s,a];\n"
            "subto sub%03d_002: forall <s,b> in nd with <s> in kids do\n"
            "  sum <s,a,b> in ar: LFL[s,a,b] >= ndem[s,b];\n" % (level, level))


def f4_up6(v):
    """v rounded UP to six significant digits -- what a CAP must be rounded by
    if it is to stay a valid upper bound after write_instance()'s six-digit
    rule. round6() rounds DOWN and is what a FLOOR is rounded by."""
    v = int(math.ceil(v))
    digits = len(str(abs(v)))
    if digits <= 6:
        return v
    step = 10 ** (digits - 6)
    return ((v + step - 1) // step) * step


def f4_floor3(fr):
    """A Fraction rounded DOWN to three decimals, as text. Used for cfloor,
    which must stay a valid lower bound on cost per unit of output."""
    k = (fr.numerator * 1000) // fr.denominator
    if k <= 0:
        return "0"
    text = "%d.%03d" % (k // 1000, k % 1000)
    return text.rstrip("0").rstrip(".") or "0"


def f4_choose_leaf(sid, n, rng):
    """A CHOOSE leaf: n options, each with a cost, an output and a use of each
    of the R shared resources. Its polytope is the simplex over the options.

    THE OPTIONS ARE ANTI-CORRELATED, which is what makes the mid's own
    decisions bite. Each option carries an INTENSITY t in 0..5: a dirtier
    option is CHEAPER per unit of output (12 - t against 12) and uses MORE of
    each shared resource per unit ((2 + t) / 2 against 1). So the cheapest way
    to meet a demand is the most resource-hungry one, and a mid must either buy
    capacity (at its own cost) or move its leaves to cleaner, dearer options --
    which is the trade the family carries at every level. The
    NOMINAL option is the CLEANEST one, so the capacities built at 1.1x its use
    leave the dirty options genuinely capacity-constrained."""
    g = [rng.randint(0, 3) for _ in range(F4_RESOURCES)]
    if max(g) == 0:
        g[rng.randrange(F4_RESOURCES)] = rng.randint(1, 3)
    opts, use, tint = [], {}, []
    for i in range(n):
        out = rng.randint(4, 40)
        t = rng.randint(0, 5)
        tint.append(t)
        cost = out * (12 - t) + rng.randint(0, 6)
        opts.append((sid, option_name(i), cost, out, 0))
        for r in range(F4_RESOURCES):
            use[(i, r)] = g[r] * out * (2 + t) // 2 + rng.randint(0, 2)
    nominal = min(range(n), key=lambda i: (tint[i], i))
    return {
        "kind": "choose", "sid": sid,
        "rows": {"opts": opts,
                 "ouse": [(sid, option_name(i), res_name(r), use[(i, r)])
                          for i in range(n) for r in range(F4_RESOURCES)]},
        "nom_cost": opts[nominal][2], "nom_out": opts[nominal][3],
        "nom_use": [use[(nominal, r)] for r in range(F4_RESOURCES)],
        "max_cost": max(o[2] for o in opts), "max_out": max(o[3] for o in opts),
        "max_use": [max(use[(i, r)] for i in range(n)) for r in range(F4_RESOURCES)],
        "cfloor": min(Fraction(o[2], o[3]) for o in opts),
    }


# ===========================================================================
#  THE INTEGER FRONTIER AXES OF THE PLAN LEAF.
#
#  WHY THE TWELVE CASES CLOSE AT 0 NODES, read from this code: the nominal point
#  is plan 0, the leanest; the root's capacity is 1.1 x the nominal use; plan j
#  uses g * j + 0..2. So the room above nominal is about one unit per resource
#  per ten leaves, a plan above j = 1 or so does not fit, and raising p adds
#  columns but no decisions. The axes therefore move the capacity first.
#
#  --tight T (TIGHTNESS): a master's capacity on resource r is
#      nominal use + T/100 x (the children's worst-case use - nominal use),
#  so T = 0 admits the nominal point alone and T = 100 admits every plan. The
#  nominal point stays feasible at every T (a capacity is never below it), and
#  the mid's expansions and the root's budget keep their rules. The same T at
#  the root and at every mid: the root's row is the hard one (MUSE carries no
#  expansion), a mid's can be expanded at a cost.
#
#  --resources R: F4_RESOURCES for this instance, so R rows per master. With
#  the default draw every plan's use is g[r] * j + 0..2, so all R rows are nearly
#  PARALLEL and R does little; under --corr the uses are independent, and each row
#  is a new constraint.
#
#  --corr K (COST-WEIGHT CORRELATION). Plan j's use of each resource is drawn
#  independently from 0..3p (plan 0 stays the leanest, 0..2). Its purchase cost
#  f_j is computed: the cheapest way to cover the demand within plan j's supplies
#  (items in cost order). Its plan cost is then what puts the leaf's TOTAL on a
#  line in the use:
#      pcost_j + f_j = A - F4_CORR_ALPHA x (sum_r use_jr) + noise_j, noise in 0..K
#  with A the least value that leaves every plan cost >= 0. Every plan is then
#  within K of the same trade-off, so no plan is dominated, each buys capacity at
#  the same price, and a multiple-choice knapsack over them has its LP bound on
#  that line with the integer optimum a small and hard-to-prove distance above
#  it. Small K is the strongly correlated case; a large K tends to the
#  uncorrelated one. A second, separate weakness stays in the formulation: y_i <=
#  sum_j s_ji lam_j lets a MIX of plans buy against a mixed supply, and f is
#  convex in the supply, so a mix sits below the line the integer plans lie on.
#  THE COMPACT LP'S BOUND IS BELOW THE PLANS' HULL BY THAT AMOUNT, which a master
#  pricing whole plans does not suffer.
#
#  Plan costs are rounded DOWN to six significant digits (write_instance's rule)
#  only where they would exceed them, which at n >= 1600 they can.
#
#  THE DEFAULT PATH DRAWS EXACTLY WHAT IT ALWAYS DREW, IN THE SAME ORDER.
# ===========================================================================
F4_CORR_ALPHA = 8


def f4_plan_purchase(supply_row, demand, icost):
    """The least purchase cost covering `demand` within one plan's supplies (the
    item costs ascend with the index, so the greedy order is the index order)."""
    left, cost = demand, 0
    for i, cap in enumerate(supply_row):
        take = min(cap, left)
        cost += take * icost[i]
        left -= take
        if left <= 0:
            break
    return cost


def f4_plan_leaf(sid, p, n, rng, corr=0):
    """A PLAN leaf: the plan-mix shape B. p plans by n items; the plan mix
    caps each item's purchase and the purchases cover the leaf's demand.

    A richer plan (a larger j) supplies more of each item and uses more of
    every shared resource, so the same trade is here: capacity against supply.
    The NOMINAL plan is the LEANEST, j = 0, whose supplies already cover the
    demand, so the capacities built at 1.1x its use leave the richer plans
    capacity-constrained."""
    g = [rng.randint(1, 3) for _ in range(F4_RESOURCES)]
    e = rng.randint(1, 4)
    cheap = max(1, n // 2)
    base = [rng.randint(1, 3) for _ in range(n)]
    boost = [rng.randint(0, 3) if i < cheap else 0 for i in range(n)]
    puse = {}
    if corr:
        # the correlated plans (the block comment above).
        for j in range(p):
            for r in range(F4_RESOURCES):
                puse[(j, r)] = rng.randint(0, 2) if j == 0 else rng.randint(0, 3 * p)
        noise = [rng.randint(0, corr) for _ in range(p)]
    else:
        plans = [(sid, option_name(j), rng.randint(0, 5) * j, 0) for j in range(p)]
        for j in range(p):
            for r in range(F4_RESOURCES):
                puse[(j, r)] = g[r] * j + rng.randint(0, 2)
    icost = [e * (i + 1) for i in range(n)]
    items = [(sid, item_name(i), icost[i]) for i in range(n)]
    supply = [(sid, option_name(j), item_name(i), base[i] + j * boost[i])
              for j in range(p) for i in range(n)]
    demand = max(1, sum(base) // 2)
    if corr:
        f = [f4_plan_purchase([base[i] + j * boost[i] for i in range(n)], demand, icost)
             for j in range(p)]
        wsum = [sum(puse[(j, r)] for r in range(F4_RESOURCES)) for j in range(p)]
        top = max(f[j] + F4_CORR_ALPHA * wsum[j] - noise[j] for j in range(p))
        plans = [(sid, option_name(j),
                  round6(top - f[j] - F4_CORR_ALPHA * wsum[j] + noise[j]), 0) for j in range(p)]
    # THE NOMINAL POINT: the LEANEST plan, and each item bought in proportion
    # to what that plan supplies, which covers the demand inside every cap.
    total = sum(base)
    buy = [min(base[i], -(-demand * base[i] // total)) for i in range(n)]
    i = 0
    while sum(buy) < demand and i < n:
        room = base[i] - buy[i]
        if room > 0:
            buy[i] += min(room, demand - sum(buy))
        i += 1
    return {
        "kind": "plan", "sid": sid,
        "rows": {"plans": plans,
                 "puse": [(sid, option_name(j), res_name(r), puse[(j, r)])
                          for j in range(p) for r in range(F4_RESOURCES)],
                 "items": items, "supply": supply, "pdem": [(sid, demand)]},
        "nom_cost": plans[0][2] + sum(icost[i] * buy[i] for i in range(n)),
        "nom_out": sum(buy),
        "nom_use": [puse[(0, r)] for r in range(F4_RESOURCES)],
        "max_cost": max(pl[2] for pl in plans)
                    + sum(icost[i] * (base[i] + (p - 1) * boost[i]) for i in range(n)),
        "max_out": sum(base[i] + (p - 1) * boost[i] for i in range(n)),
        "max_use": [max(puse[(j, r)] for j in range(p)) for r in range(F4_RESOURCES)],
        "cfloor": Fraction(min(icost), 1),
    }


def f4_net_leaf(sid, s, t, rng):
    """A NET leaf: a transportation LP, s sources by t sinks, dense arcs, arc
    costs, and arcs consuming the shared resources. Supplies and demands are
    balanced at the nominal point with the demands at 0.9x it, so the total
    shipped is itself a decision rather than a constant.

    A CHEAP ARC IS A HUNGRY ARC -- the resource use of an arc falls as its cost
    rises -- so the cheapest shipping plan is the one a mid has the least
    capacity for, which is the family's trade again."""
    sup = [rng.randint(5, 50) for _ in range(s)]
    totalS = sum(sup)
    want = max(1, (9 * totalS) // 10)
    dem = [want // t] * t
    for b in range(want - (want // t) * t):
        dem[b] += 1
    acost, ause = {}, {}
    for a in range(s):
        for b in range(t):
            c = rng.randint(1, 30)
            acost[(a, b)] = c
            hit = rng.sample(range(F4_RESOURCES), 2)
            for r in range(F4_RESOURCES):
                ause[(a, b, r)] = ((31 - c) // 8 + rng.randint(0, 1)) if r in hit else 0
    # THE NOMINAL FLOW: the north-west corner rule on (sup, dem), feasible by
    # construction because sum(dem) <= sum(sup).
    flow, left, need = {}, list(sup), list(dem)
    a = b = 0
    while a < s and b < t:
        x = min(left[a], need[b])
        if x > 0:
            flow[(a, b)] = flow.get((a, b), 0) + x
            left[a] -= x
            need[b] -= x
        if need[b] == 0:
            b += 1
        else:
            a += 1
    nom_cost = sum(acost[k] * v for k, v in flow.items())
    nom_out = sum(flow.values())
    nom_use = [sum(ause[(k[0], k[1], r)] * v for k, v in flow.items())
               for r in range(F4_RESOURCES)]
    return {
        "kind": "net", "sid": sid,
        "rows": {"arcs": [(sid, src_name(a), snk_name(b), acost[(a, b)], 0)
                          for a in range(s) for b in range(t)],
                 "ause": [(sid, src_name(a), snk_name(b), res_name(r), ause[(a, b, r)])
                          for a in range(s) for b in range(t) for r in range(F4_RESOURCES)],
                 "nsup": [(sid, src_name(a), sup[a]) for a in range(s)],
                 "ndem": [(sid, snk_name(b), dem[b]) for b in range(t)]},
        "nom_cost": nom_cost, "nom_out": nom_out, "nom_use": nom_use,
        "max_cost": sum(sup[a] * max(acost[(a, b)] for b in range(t)) for a in range(s)),
        "max_out": totalS,
        "max_use": [sum(sup[a] * max(ause[(a, b, r)] for b in range(t)) for a in range(s))
                    for r in range(F4_RESOURCES)],
        "cfloor": Fraction(min(acost.values()), 1),
    }


def f4_mono(instance, levels, depth, kind, lowest_mids, integral=False,
            equality_reporting=False):
    # the SAME relation as the mid models, so the twin route
    # measures the representation the decomposition is running.
    rel_ge = "==" if equality_reporting else ">="
    rel_le = "==" if equality_reporting else "<="
    """The MONOLITH twin: the same problem as one LP, written independently of
    the decomposed models and of any assembler -- the root's three global rows,
    every mid's six row groups and every leaf's own rows, reading the same data
    files from the same paths. The valid per-child rows of the decomposed form
    (sub000_*, sub00k_*) are NOT here: they are a relaxation the decomposition
    declares, and the oracle is the TRUE problem."""
    t = (zpl_head(instance, "the MONOLITH twin: the same problem as one %s"
                  % ("MIP" if integral else "LP")) +
         "# Every interface column is bounded by the aggregate it reports, in the\n"
         "# direction its consumer pushes, so each is tight at the optimum: the\n"
         "# objective pushes MCST down, the root's capacity row pushes MUSE down, its\n"
         "# budget row pushes MXPD down and its demand row pushes MOUT up.\n"
         "\n"
         'set res := {read "rcap.data" as "<1s>" comment "#"};\n'
         'param rcap[res] := read "rcap.data" as "<1s> 2n" comment "#";\n'
         'param rdem := read "rmp.data" as "1n" use 1 comment "#";\n'
         'param rbud := read "rmp.data" as "2n" use 1 comment "#";\n'
         'set mids1 := {read "mcaps.data" as "<1s>" comment "#"};\n'
         'set allm := {read "midcaps.data" as "<1s>" comment "#"};\n'
         'param alodem[allm] := read "midcaps.data" as "<1s> 2n" comment "#";\n'
         'param aupcst[allm] := read "midcaps.data" as "<1s> 3n" comment "#";\n'
         'param aupxpd[allm] := read "midcaps.data" as "<1s> 4n" comment "#";\n'
         'param alolox[allm] := read "midcaps.data" as "<1s> 5n" comment "#";\n'
         'param auphix[allm] := read "midcaps.data" as "<1s> 6n" comment "#";\n'
         'param aupuse[allm * res] := read "miduse.data" as "<1s,2s> 3n" comment "#";\n'
         'param aupexp[allm * res] := read "miduse.data" as "<1s,2s> 4n" comment "#";\n')
    allm = []
    for level, mids in enumerate(levels, 1):
        for m, _ in mids:
            allm.append(m)
            p, lv = "m%d/" % m, "lv%d" % level
            t += ('set me_%d := {read "%s%s_self.data" as "<1s>"};\n'
                  'param bcp_%d[me_%d * res] := read "%s%s_ocap.data" as "<1s,2s> 3n" comment "#";\n'
                  'param ecp_%d[me_%d * res] := read "%s%s_ocap.data" as "<1s,2s> 4n" comment "#";\n'
                  'param ebp_%d[me_%d * res] := read "%s%s_ocap.data" as "<1s,2s> 5n" comment "#";\n'
                  'param lup_%d[me_%d * res] := read "%s%s_ocap.data" as "<1s,2s> 6n" comment "#";\n'
                  'param dsp_%d[me_%d] := read "%s%s_own.data" as "<1s> 2n" comment "#";\n'
                  'param orp_%d[me_%d] := read "%s%s_own.data" as "<1s> 3n" comment "#";\n'
                  'param lcp_%d[me_%d] := read "%s%s_own.data" as "<1s> 4n" comment "#";\n'
                  'param llp_%d[me_%d] := read "%s%s_own.data" as "<1s> 5n" comment "#";\n'
                  'param lhp_%d[me_%d] := read "%s%s_own.data" as "<1s> 6n" comment "#";\n'
                  % (m, p, lv,
                     m, m, p, lv, m, m, p, lv, m, m, p, lv, m, m, p, lv,
                     m, m, p, lv, m, m, p, lv, m, m, p, lv, m, m, p, lv, m, m, p, lv))
            if m in lowest_mids:
                t += 'set lid_%d := {read "%ssubprobs.data" as "<1s>"};\n' % (m, p)
                if kind == "choose":
                    t += ('set ch_%d := {read "%s%s_opts.data" as "<1s,2s>" comment "#"};\n'
                          'param lcs_%d[ch_%d] := read "%s%s_opts.data" as "<1s,2s> 3n" comment "#";\n'
                          'param lot_%d[ch_%d] := read "%s%s_opts.data" as "<1s,2s> 4n" comment "#";\n'
                          'param lus_%d[ch_%d * res] := read "%s%s_ouse.data" as "<1s,2s,3s> 4n" comment "#";\n'
                          % (m, p, lv, m, m, p, lv, m, m, p, lv, m, m, p, lv))
                elif kind == "plan":
                    t += ('set pl_%d := {read "%s%s_plans.data" as "<1s,2s>" comment "#"};\n'
                          'param pcs_%d[pl_%d] := read "%s%s_plans.data" as "<1s,2s> 3n" comment "#";\n'
                          'param pus_%d[pl_%d * res] := read "%s%s_puse.data" as "<1s,2s,3s> 4n" comment "#";\n'
                          'set it_%d := {read "%s%s_items.data" as "<1s,2s>" comment "#"};\n'
                          'param ics_%d[it_%d] := read "%s%s_items.data" as "<1s,2s> 3n" comment "#";\n'
                          'set sk_%d := {read "%s%s_supply.data" as "<1s,2s,3s>" comment "#"};\n'
                          'param sup_%d[sk_%d] := read "%s%s_supply.data" as "<1s,2s,3s> 4n" comment "#";\n'
                          'set pd_%d := {read "%s%s_pdem.data" as "<1s>" comment "#"};\n'
                          'param pdm_%d[pd_%d] := read "%s%s_pdem.data" as "<1s> 2n" comment "#";\n'
                          % (m, p, lv, m, m, p, lv, m, m, p, lv, m, p, lv, m, m, p, lv,
                             m, p, lv, m, m, p, lv, m, p, lv, m, m, p, lv))
                else:
                    t += ('set ar_%d := {read "%s%s_arcs.data" as "<1s,2s,3s>" comment "#"};\n'
                          'param acs_%d[ar_%d] := read "%s%s_arcs.data" as "<1s,2s,3s> 4n" comment "#";\n'
                          'param aus_%d[ar_%d * res] := read "%s%s_ause.data" as "<1s,2s,3s,4s> 5n" comment "#";\n'
                          'set ns_%d := {read "%s%s_nsup.data" as "<1s,2s>" comment "#"};\n'
                          'param nsp_%d[ns_%d] := read "%s%s_nsup.data" as "<1s,2s> 3n" comment "#";\n'
                          'set nd_%d := {read "%s%s_ndem.data" as "<1s,2s>" comment "#"};\n'
                          'param ndm_%d[nd_%d] := read "%s%s_ndem.data" as "<1s,2s> 3n" comment "#";\n'
                          % (m, p, lv, m, m, p, lv, m, m, p, lv, m, p, lv, m, m, p, lv,
                             m, p, lv, m, m, p, lv))
            else:
                t += ('set ks_%d := {read "%s%s_kcap.data" as "<1s>" comment "#"};\n'
                      % (m, p, lv))
    # EVERY INTERFACE COLUMN CARRIES ITS BOUNDS AT DECLARATION, out of one
    # all-mids table, exactly as the decomposed mid models declare them -- so
    # the twin is the same feasible set, and the bounds are BOUNDS rather than
    # rows of one non-zero that presolve would convert and the family's own
    # presolve-retention ratio would then be measuring form rather than
    # redundancy.
    t += ("\nvar MOUT[<m2> in allm] real >= alodem[m2];\n"
          "var MUSE[<m2,u> in allm * res] real >= 0 <= aupuse[m2,u];\n"
          "var MCST[<m2> in allm] real >= 0 <= aupcst[m2];\n"
          "var MXPD[<m2> in allm] real >= 0 <= aupxpd[m2];\n"
          "var MEXPq[<m2,u> in allm * res] real >= 0 <= aupexp[m2,u];\n"
          "var MLOCq[<m2> in allm] real >= alolox[m2] <= auphix[m2];\n")
    low = sorted(lowest_mids)
    if kind == "choose":
        t += "var LCHq[%s] real >= 0 <= 1;\n" % " + ".join("ch_%d" % m for m in low)
    elif kind == "plan":
        # the twin carries the same integrality as the blocks, so
        # the oracle is the INTEGER optimum of the same problem.
        t += ("var LAMq[%s] %s;\n" % (" + ".join("pl_%d" % m for m in low),
                                      "binary" if integral else "real >= 0 <= 1") +
              "var LYIq[%s] real >= 0;\n" % " + ".join("it_%d" % m for m in low))
    else:
        t += "var LFLq[%s] real >= 0;\n" % " + ".join("ar_%d" % m for m in low)

    def kexpr(m, what, u=None):
        if m in lowest_mids:
            if kind == "choose":
                if what == "cost": return "sum <s,c> in ch_%d: lcs_%d[s,c] * LCHq[s,c]" % (m, m)
                if what == "out":  return "sum <s,c> in ch_%d: lot_%d[s,c] * LCHq[s,c]" % (m, m)
                if what == "use":  return "sum <s,c> in ch_%d: lus_%d[s,c,%s] * LCHq[s,c]" % (m, m, u)
            elif kind == "plan":
                if what == "cost": return ("sum <s,j> in pl_%d: pcs_%d[s,j] * LAMq[s,j]"
                                           " + sum <s,i> in it_%d: ics_%d[s,i] * LYIq[s,i]"
                                           % (m, m, m, m))
                if what == "out":  return "sum <s,i> in it_%d: LYIq[s,i]" % m
                if what == "use":  return "sum <s,j> in pl_%d: pus_%d[s,j,%s] * LAMq[s,j]" % (m, m, u)
            else:
                if what == "cost": return "sum <s,a,b> in ar_%d: acs_%d[s,a,b] * LFLq[s,a,b]" % (m, m)
                if what == "out":  return "sum <s,a,b> in ar_%d: LFLq[s,a,b]" % m
                if what == "use":  return "sum <s,a,b> in ar_%d: aus_%d[s,a,b,%s] * LFLq[s,a,b]" % (m, m, u)
            raise Refused("f4_mono: no leaf expression for %r" % what)
        col = {"cost": "MCST", "out": "MOUT", "use": "MUSE", "xpd": "MXPD"}[what]
        if what == "use":
            return "sum <s> in ks_%d: MUSE[s,%s]" % (m, u)
        return "sum <s> in ks_%d: %s[s]" % (m, col)

    t += ("\nminimize total_cost: sum <s> in mids1: MCST[s];\n"
          "\n"
          "subto mono_rdem: sum <s> in mids1: MOUT[s] >= rdem;\n"
          "subto mono_rcap: forall <u> in res do sum <s> in mids1: MUSE[s,u] <= rcap[u];\n"
          "subto mono_rbud: sum <s> in mids1: MXPD[s] <= rbud;\n")
    for m in allm:
        t += ("subto mono_cap_%d: forall <m2,u> in me_%d * res do\n"
              "  (%s) + lup_%d[m2,u] * MLOCq[m2] - MEXPq[m2,u] <= bcp_%d[m2,u];\n"
              % (m, m, kexpr(m, "use", "u"), m, m) +
              "subto mono_use_%d: forall <m2,u> in me_%d * res do\n"
              "  MUSE[m2,u] - (%s) - lup_%d[m2,u] * MLOCq[m2] %s 0;\n"
              % (m, m, kexpr(m, "use", "u"), m, rel_ge) +
              "subto mono_out_%d: forall <m2> in me_%d do\n"
              "  MOUT[m2] - (%s) - orp_%d[m2] * MLOCq[m2] %s 0;\n"
              % (m, m, kexpr(m, "out"), m, rel_le) +
              "subto mono_dem_%d: forall <m2> in me_%d do\n"
              "  (%s) + orp_%d[m2] * MLOCq[m2] >= dsp_%d[m2];\n"
              % (m, m, kexpr(m, "out"), m, m) +
              "subto mono_cst_%d: forall <m2> in me_%d do\n"
              "  MCST[m2] - (%s)\n"
              "    - (sum <u> in res: ecp_%d[m2,u] * MEXPq[m2,u]) - lcp_%d[m2] * MLOCq[m2] %s 0;\n"
              % (m, m, kexpr(m, "cost"), m, m, rel_ge))
        if m in lowest_mids:
            t += ("subto mono_xpd_%d: forall <m2> in me_%d do\n"
                  "  MXPD[m2] - (sum <u> in res: ecp_%d[m2,u] * MEXPq[m2,u]) %s 0;\n"
                  % (m, m, m, rel_ge))
        else:
            t += ("subto mono_xpd_%d: forall <m2> in me_%d do\n"
                  "  MXPD[m2] - (%s) - (sum <u> in res: ecp_%d[m2,u] * MEXPq[m2,u]) %s 0;\n"
                  % (m, m, kexpr(m, "xpd"), m, rel_ge))
    for m in low:
        if kind == "choose":
            t += ("subto mono_lch_%d: forall <s> in lid_%d do\n"
                  "  sum <s,c> in ch_%d: LCHq[s,c] == 1;\n" % (m, m, m))
        elif kind == "plan":
            t += ("subto mono_lam_%d: forall <s> in lid_%d do\n"
                  "  sum <s,j> in pl_%d: LAMq[s,j] == 1;\n"
                  "subto mono_ldem_%d: forall <s> in lid_%d do\n"
                  "  sum <s,i> in it_%d: LYIq[s,i] >= pdm_%d[s];\n"
                  "subto mono_lsup_%d: forall <s,i> in it_%d do\n"
                  "  LYIq[s,i] - sum <s,j> in pl_%d: sup_%d[s,j,i] * LAMq[s,j] <= 0;\n"
                  % (m, m, m, m, m, m, m, m, m, m, m))
        else:
            t += ("subto mono_nsup_%d: forall <s,a> in ns_%d do\n"
                  "  sum <s,a,b> in ar_%d: LFLq[s,a,b] <= nsp_%d[s,a];\n"
                  "subto mono_ndem_%d: forall <s,b> in nd_%d do\n"
                  "  sum <s,a,b> in ar_%d: LFLq[s,a,b] >= ndm_%d[s,b];\n"
                  % (m, m, m, m, m, m, m, m))
    return t


def f4_master_key(level):
    return "mid_master" if level == 1 else "mid_master_l%d" % level


def f4_template_key(level, depth):
    return "leaf_model" if level == depth - 2 else "subproblem_model_l%d" % level


def emit_f4(instance, seed, depth, counts, kind, n, plans, net, fused,
            integral=False, plan_own_index=False, equality_reporting=False,
            expose=False, expose_self_integer=False, resources=None, tight=None, corr=None):
    # the frontier axes are plan-and-integer words, refused by name anywhere else.
    if resources is not None or tight is not None or corr is not None:
        if kind != "plan" or not integral:
            raise Refused("f4 --resources, --tight and --corr are for --leaf-kind plan with "
                          "--integral (M-33's frontier axes)")
        if resources is not None and not 1 <= resources <= 64:
            raise Refused("f4 --resources %r: 1..64" % (resources,))
        if tight is not None and not 0 <= tight <= 100:
            raise Refused("f4 --tight %r: a whole per cent 0..100" % (tight,))
        if corr is not None and not 1 <= corr <= 100000:
            raise Refused("f4 --corr %r: the noise range, 1..100000" % (corr,))
    global F4_RESOURCES
    F4_RESOURCES = 4 if resources is None else resources
    if not 3 <= depth <= 5:
        raise Refused("f4 is defined at depths 3 to 5 (a root, one to three levels of "
                      "mids, leaves)")
    if len(counts) != depth - 1:
        raise Refused("f4 at depth %d wants %d children-per-level counts, not %d"
                      % (depth, depth - 1, len(counts)))
    if kind not in LEAF_KINDS:
        raise Refused("f4 leaf-kind %r: one of %s" % (kind, ", ".join(LEAF_KINDS)))
    if not (all(1 <= c <= 32 for c in counts[:-1]) and 1 <= counts[-1] <= 64):
        raise Refused("f4 parameters out of range: mids 1..32, leaves per mid 1..64")
    if kind == "choose" and not 2 <= n <= 100000:
        raise Refused("f4 choose leaves want childsize 2..100000")
    if kind == "plan" and not (2 <= plans <= 512 and 2 <= n <= 100000):
        raise Refused("f4 plan leaves want plans 2..512 and childsize 2..100000")
    if kind == "net" and not 2 <= net <= 200:
        raise Refused("f4 net leaves want net-size 2..200 (sources = sinks = net-size)")
    if fused and depth < 4:
        raise Refused("f4 fused needs depth 4 or more: there is no level-2 mid to fuse")
    # THE INTEGRAL PLAN. Only a PLAN leaf has a plan choice to make integral, and the
    # FUSED form declares its leaf columns in f4_fused_reads, which this pass
    # does not change -- so both are REFUSED rather than silently emitting a
    # continuous instance under an integral parameter.
    if integral and kind != "plan":
        raise Refused("f4 --integral is for --leaf-kind plan (the binary plan choice); "
                      "leaf-kind %r has no plan choice" % (kind,))
    if integral and fused:
        raise Refused("f4 --integral and --fused are not combined in this pass: the fused "
                      "form's leaf columns carry no integrality")
    # the FUSED form declares its leaf columns in f4_fused_reads
    # and its reporting rows in f4_fused_template, neither of which this pass
    # changes -- so an equality twin of a fused instance would be an
    # inequality instance under an equality parameter. Refused by name.
    if equality_reporting and fused:
        raise Refused("f4 --equality-reporting and --fused are not combined: the "
                      "fused form declares its leaf reporting rows elsewhere")
    # EXPOSURE copies the hidden INTEGER decisions upward, so it
    # needs some: the integral PLAN leaf's binary plan choice is the only one
    # this family has. The family takes depth 3 and depth 4, and a deeper
    # tree is refused by name rather than emitted half-exposed; the FUSED form
    # declares its leaf columns elsewhere and is refused for the same reason
    # --integral is.
    if expose:
        if kind != "plan" or not integral:
            raise Refused("f4 --expose-integers needs --leaf-kind plan with --integral: "
                          "those are the hidden integer decisions it exposes")
        if fused:
            raise Refused("f4 --expose-integers and --fused are not combined: the fused "
                          "form declares its leaf columns in f4_fused_reads")
        if depth not in (3, 4):
            raise Refused("f4 --expose-integers is defined at depth 3 and depth 4 "
                          "(M-17 brief part A2), not depth %d" % depth)
    if expose_self_integer and not expose:
        raise Refused("f4 --expose-self-integer is a modifier of --expose-integers")
    rng = random.Random(seed)

    # ---- the tree, level-flattened breadth-first, exactly as f2 numbers it --
    levels, parents, k = [], [ROOT_ID], 0
    for count in counts[:-1]:
        level = []
        for p in parents:
            for _ in range(count):
                level.append((MID_BASE_ID + 10 * k, p))
                k += 1
        levels.append(level)
        parents = [m for m, _ in level]
    mids = [m for level in levels for m, _ in level]
    L = counts[-1]
    leaves = leaf_ids(len(parents) * L)
    check_ids([ROOT_ID] + mids + leaves)
    if leaves[-1] <= mids[-1]:
        raise Refused("too many services for the pfe006 numbering: the lowest leaf %d is "
                      "not above the highest mid %d" % (leaves[-1], mids[-1]))
    kids, parent_of = {}, {}
    for level in levels[1:]:
        for m, p in level:
            kids.setdefault(p, []).append(m)
            parent_of[m] = p
    for m, p in levels[0]:
        parent_of[m] = ROOT_ID
    for j, m in enumerate(parents):
        kids[m] = leaves[j * L:(j + 1) * L]
    level_of = {}
    for lv, level in enumerate(levels, 1):
        for m, _ in level:
            level_of[m] = lv
    lowest_mids = set(parents)

    # ---- the leaves, and the nominal point they define ---------------------
    leaf = {}
    for m in parents:
        for c in kids[m]:
            if kind == "choose":
                leaf[c] = f4_choose_leaf(c, n, rng)
            elif kind == "plan":
                leaf[c] = f4_plan_leaf(c, plans, n, rng, 0 if corr is None else corr)
            else:
                leaf[c] = f4_net_leaf(c, net, net, rng)

    # ---- every mid, bottom up: its own numbers, then its nominal point ----
    own, nom, mx, cflr = {}, {}, {}, {}
    for lv in range(len(levels), 0, -1):
        for m, _ in levels[lv - 1]:
            mine = kids[m]
            # THIS MID'S OWN DECISIONS, PRICED SO THAT THEY ARE ACTUALLY TAKEN.
            # Local processing is priced BELOW the leaves' own cost per unit of
            # output (4..9 against the options' 7..12) and it consumes the
            # mid's shared capacity, so z rises until the mid's capacity row
            # stops it -- which puts z strictly inside its bounds rather than
            # at one of them, and is what makes the mid's own decision a
            # decision rather than a constant. Its ceiling is generous for the
            # same reason: a z pinned at its own ceiling is not a trade.
            outrate = rng.randint(1, 4)
            loccost = outrate * rng.randint(4, 9)
            locuse = [rng.randint(1, 3) for _ in range(F4_RESOURCES)]
            expcost = [rng.randint(1, 4) for _ in range(F4_RESOURCES)]
            if m in lowest_mids:
                kid_nom_use = [sum(leaf[c]["nom_use"][r] for c in mine) for r in range(F4_RESOURCES)]
                kid_nom_out = sum(leaf[c]["nom_out"] for c in mine)
                kid_nom_cst = sum(leaf[c]["nom_cost"] for c in mine)
                kid_max_use = [sum(leaf[c]["max_use"][r] for c in mine) for r in range(F4_RESOURCES)]
                kid_max_out = sum(leaf[c]["max_out"] for c in mine)
                kid_max_cst = sum(leaf[c]["max_cost"] for c in mine)
                kid_max_xpd = 0
                kid_flr = min(leaf[c]["cfloor"] for c in mine)
            else:
                kid_nom_use = [sum(nom[c]["use"][r] for c in mine) for r in range(F4_RESOURCES)]
                kid_nom_out = sum(nom[c]["out"] for c in mine)
                kid_nom_cst = sum(nom[c]["cost"] for c in mine)
                kid_max_use = [sum(mx[c]["use"][r] for c in mine) for r in range(F4_RESOURCES)]
                kid_max_out = sum(mx[c]["out"] for c in mine)
                kid_max_cst = sum(mx[c]["cost"] for c in mine)
                kid_max_xpd = sum(mx[c]["xpd"] for c in mine)
                kid_flr = min(cflr[c] for c in mine)
            # THE CAPACITIES: 1.1x the nominal point's use, so y = 0 suffices
            # there and an expansion is bought only to go beyond it.
            if tight is None:
                basecap = [max(1, f4_up6(11 * kid_nom_use[r] // 10)) for r in range(F4_RESOURCES)]
            else:
                # tight: T per cent of the way from the nominal use to the worst case.
                basecap = [max(1, f4_up6(kid_nom_use[r]
                                         + (tight * (kid_max_use[r] - kid_nom_use[r])) // 100))
                           for r in range(F4_RESOURCES)]
            # THE EXPANSION BOUND: at least half the HEADROOM between the
            # nominal point's use and the worst case the children could reach.
            # Twice the nominal alone is far too small where the nominal option
            # is the leanest -- a PLAN leaf's leanest plan uses almost nothing,
            # so a bound of 2x it would pin every plan choice and the mid's own
            # decision would not be a decision.
            expbnd = [max(1, f4_up6(max(2 * max(1, kid_nom_use[r]),
                                        (kid_max_use[r] - kid_nom_use[r]) // 2)))
                      for r in range(F4_RESOURCES)]
            lochi = f4_up6(2 * max(1, kid_nom_out) // max(1, outrate) + 10)
            own[m] = {"outrate": outrate, "loccost": loccost, "loclo": 0, "lochi": lochi,
                      "locuse": locuse, "expcost": expcost, "basecap": basecap,
                      "expbnd": expbnd,
                      # THE DEMAND SHARE: 0.9x the nominal point's output.
                      "dshare": round6(9 * kid_nom_out // 10)}
            nom[m] = {"use": kid_nom_use, "out": kid_nom_out, "cost": kid_nom_cst, "xpd": 0}
            mx[m] = {"use": [f4_up6(kid_max_use[r] + locuse[r] * lochi) for r in range(F4_RESOURCES)],
                     "out": f4_up6(kid_max_out + outrate * lochi),
                     "cost": f4_up6(kid_max_cst + sum(expcost[r] * expbnd[r]
                                                      for r in range(F4_RESOURCES))
                                    + loccost * lochi),
                     "xpd": f4_up6(kid_max_xpd + sum(expcost[r] * expbnd[r]
                                                     for r in range(F4_RESOURCES)))}
            cflr[m] = min(kid_flr, Fraction(loccost, outrate))

    # ---- the root ---------------------------------------------------------
    top = [m for m, _ in levels[0]]
    if tight is None:
        rcap = [max(1, f4_up6(11 * sum(nom[m]["use"][r] for m in top) // 10))
                for r in range(F4_RESOURCES)]
    else:
        # tight: over the LEAVES' worst case, not the mids' reported cap, which also
        # carries the local processing's whole ceiling (zero on a plan leaf's optimum).
        rcap = [max(1, f4_up6(sum(nom[m]["use"][r] for m in top)
                              + (tight * sum(leaf[c]["max_use"][r] - leaf[c]["nom_use"][r]
                                             for c in leaves)) // 100))
                for r in range(F4_RESOURCES)]
    rdem = round6(9 * sum(nom[m]["out"] for m in top) // 10)
    rbud = round6(3 * sum(mx[m]["xpd"] for m in top) // 10)

    # ---- the parameter string, round-tripped by parse_params --------------
    params = "depth=%d children-per-level=%s leaf-kind=%s" % (
        depth, ",".join("%d" % c for c in counts), kind)
    if kind == "net":
        params += " net-size=%d" % net
    else:
        if kind == "plan":
            params += " plans=%d" % plans
        params += " childsize=%d" % n
    if fused:
        params += " fused=1"
    if integral:
        params += " integral=1"
    # The parameter string is what parse_params round-trips out of a manifest
    # row, so a row generated with the plan correction carries the word and a row
    # generated without it does not -- which is how an OLD row keeps its bytes.
    if plan_own_index:
        params += " plan-own-index=1"
    # the four reporting relations as EQUALITIES. The word goes
    # LAST, after plan-own-index, so every row written before this pass carries
    # exactly the parameters it already carried and regenerates byte-identically.
    if equality_reporting:
        params += " equality-reporting=1"
    # the words go LAST, after equality-reporting, so every row
    # written before this pass carries exactly the parameters it already
    # carried and regenerates byte-identically.
    if expose:
        params += " expose-integers=1"
    if expose_self_integer:
        params += " expose-self-integer=1"
    # the frontier axes, LAST, so every row written before them regenerates.
    if resources is not None:
        params += " resources=%d" % resources
    if tight is not None:
        params += " tight=%d" % tight
    if corr is not None:
        params += " corr=%d" % corr

    # ---- EXPOSURE: WHICH DECISION EACH MASTER EXPOSES -------------------
    # dec[master] = [(child, leaf, plan)]: for every child of `master`, every
    # integer decision in that child's subtree, with the child that reports its
    # copy. The root's table is written as mdec.data, a mid's as its own
    # lv<L>_dec.data; both are all_nodes, and the `<child> in kids` /
    # `<child> in subprob_ids` guard narrows each row to the child it belongs to.
    # dec[m] = [(m, tag, source_id, source_key)] for a MID m: one row per
    # integer decision in m's subtree, under m's OWN letters-only tag, linked to
    # the thing that tag copies -- a leaf's (leaf, plan) where m's children are
    # leaves, and a child mid's own (child, tag) above that. The ROOT needs the
    # index alone, so dec[ROOT_ID] is [(child mid, that mid's tag)].
    #
    # The tag order is deterministic: child order, then the child's own order,
    # which is the order the leaves and their plans were generated in.
    dec = {}
    if expose:
        leafset = set(leaves)

        def children_of(node):
            return top if node == ROOT_ID else kids[node]

        for m in sorted(mids, key=lambda x: -level_of[x]):   # deepest mid first
            src = []
            for c in children_of(m):
                if c in leafset:
                    src.extend((c, row[1]) for row in leaf[c]["rows"]["plans"])
                else:
                    src.extend((c, tag) for (_c, tag, _a, _b) in dec[c])
            dec[m] = [(m, "d" + letters(i + 1), a, b) for i, (a, b) in enumerate(src)]
        dec[ROOT_ID] = [(c, tag) for c in top for (_c, tag, _a, _b) in dec[c]]

    # ---- the files --------------------------------------------------------
    files = {}
    files["Pf_%s.zpl" % instance] = f4_root_model(instance, expose)
    files["Sub_01.zpl"] = f4_root_template(instance, expose)
    for level in range(1, depth - 1):
        files["M_rmp.zpl" if level == 1 else "M%d_rmp.zpl" % level] = \
            f4_mid_model(instance, level, depth, kind, fused, integral,
                         plan_own_index, equality_reporting, expose, expose_self_integer)
        files["L%d_sub.zpl" % level] = f4_child_template(instance, level, depth, kind, fused,
                                                         expose)
    if expose:
        files["mdec.data"] = (
            data_head("mid_id  tag",
                      "M-17: every integer decision the root's level-1 mids EXPOSE, as the "
                      "INDEX of the root's own MLAM column -- the mid that reports the copy "
                      "and the letters-only tag it reports it under. What each tag copies is "
                      "in that mid's own lv<L>_dec.data, which is where the link row is.") +
            table(list(dec[ROOT_ID]), [8, 0]))
    files["Pf_%s_mono.zpl" % instance] = f4_mono(instance, levels, depth, kind, lowest_mids,
                                                 integral, equality_reporting)
    files["rmp.data"] = ("# the root's global demand and its global expansion budget\n"
                         "%d %d\n" % (rdem, rbud))
    files["rcap.data"] = (data_head("resource  capacity",
                                    "The root's global capacity for each shared resource.") +
                          table([(res_name(r), rcap[r]) for r in range(F4_RESOURCES)], [10, 0]))
    files["subprobs.data"] = "".join("%d\n" % m for m in top)
    files["mcaps.data"] = (data_head("mid_id  out_cap  cost_cap  xpd_cap  demand_share  "
                                     "cost_floor  loc_bound",
                                     "Per level-1 mid: the valid caps and floors the root's "
                                     "per-child rows use. cost_floor is the least cost per unit "
                                     "of output anywhere in that mid's subtree, rounded DOWN; "
                                     "loc_bound is that mid's own local-processing ceiling.") +
                           table([(m, mx[m]["out"], mx[m]["cost"], mx[m]["xpd"],
                                   own[m]["dshare"], f4_floor3(cflr[m]), own[m]["lochi"])
                                  for m in top], [8, 10, 12, 10, 14, 12, 0]))
    allmids = [m for level in levels for m, _ in level]
    files["midcaps.data"] = (
        data_head("mid_id  demand_share  cost_cap  xpd_cap  loc_lo  loc_hi",
                  "EVERY mid's own reported-column bounds, in one table, for the MONOLITH "
                  "twin: the decomposed form carries the same numbers in each mid's own "
                  "lv<N>_own.data and lv<N>_ocap.data, and the twin needs them over all "
                  "mids at once. Read by Pf_<id>_mono.zpl alone.") +
        table([(m, own[m]["dshare"], mx[m]["cost"], mx[m]["xpd"], own[m]["loclo"],
                own[m]["lochi"]) for m in allmids], [8, 14, 12, 10, 8, 0]))
    files["miduse.data"] = (
        data_head("mid_id  resource  use_cap  exp_bound",
                  "EVERY mid's reported-use cap and expansion bound per resource, for the "
                  "MONOLITH twin. Read by Pf_<id>_mono.zpl alone.") +
        table([(m, res_name(r), mx[m]["use"][r], own[m]["expbnd"][r])
               for m in allmids for r in range(F4_RESOURCES)], [8, 10, 10, 0]))
    files["muse.data"] = (data_head("mid_id  resource  use_cap  exp_bound",
                                    "Per level-1 mid and resource: a valid cap on the use it "
                                    "can report, and its own expansion's bound.") +
                          table([(m, res_name(r), mx[m]["use"][r], own[m]["expbnd"][r])
                                 for m in top for r in range(F4_RESOURCES)], [8, 10, 10, 0]))
    for lv, level_mids in enumerate(levels, 1):
        tag = "lv%d" % lv
        for m, _ in level_mids:
            p = "m%d/" % m
            mine = kids[m]
            files[p + "subprobs.data"] = "".join("%d\n" % c for c in mine)
            files[p + tag + "_kids.data"] = "".join("%d\n" % c for c in mine)
            files[p + tag + "_self.data"] = "%d\n" % m
            o = own[m]
            files[p + tag + "_own.data"] = (
                data_head("mid_id  demand_share  out_rate  loc_cost  loc_lo  loc_hi  "
                          "cost_cap  xpd_cap",
                          "This mid's own decisions' parameters: its demand share, its local "
                          "processing's output rate, unit cost and bounds, and the valid caps "
                          "on the cost and expansion spend it may REPORT upward.") +
                table([(m, o["dshare"], o["outrate"], o["loccost"], o["loclo"], o["lochi"],
                        mx[m]["cost"], mx[m]["xpd"])], [8, 14, 10, 10, 8, 8, 12, 0]))
            files[p + tag + "_ocap.data"] = (
                data_head("mid_id  resource  base_cap  exp_cost  exp_bound  loc_use  use_cap",
                          "Per shared resource: this mid's base capacity, the cost and bound "
                          "of expanding it, what one unit of local processing uses, and the "
                          "valid cap on the use it may REPORT upward.") +
                table([(m, res_name(r), o["basecap"][r], o["expcost"][r], o["expbnd"][r],
                        o["locuse"][r], mx[m]["use"][r]) for r in range(F4_RESOURCES)],
                      [8, 10, 10, 10, 11, 9, 0]))
            if expose:
                files[p + tag + "_dec.data"] = (
                    data_head("mid_id  tag  source_id  source_key",
                              "M-17: every integer decision THIS mid exposes and the LINK its "
                              "rmp_dec row states: this mid's own copy MLAM[mid_id,tag] equals "
                              "source_id's source_key -- a leaf's plan choice LAM[leaf,plan] "
                              "where this mid's children are leaves, and a child mid's own "
                              "copy CMLAM[child,tag] above that.") +
                    table(list(dec[m]), [10, 8, 11, 0]))
            if m in lowest_mids:
                for key, rows in f4_leaf_files(kind, [leaf[c] for c in mine]):
                    files[p + tag + "_" + key + ".data"] = rows
            else:
                if fused and lv == depth - 3:
                    # PART H: the fused blocks' data, keyed by the CHILD MID's
                    # service id, in THIS mid's directory -- the only place a
                    # level-(depth-3) mid can read two children's numbers from
                    # without two files colliding on one basename. The children's
                    # own per-mid files are still written, unchanged, because the
                    # MONOLITH reads them: the fused instance's every file is
                    # byte-identical to the unfused instance's, which is how "the
                    # monolith, and so the oracle, is identical" is checked.
                    fown, focap = [], []
                    for c in mine:
                        oc = own[c]
                        fown.append((c, oc["dshare"], oc["outrate"], oc["loccost"],
                                     oc["loclo"], oc["lochi"]))
                        for r in range(F4_RESOURCES):
                            focap.append((c, res_name(r), oc["basecap"][r], oc["expcost"][r],
                                          oc["expbnd"][r], oc["locuse"][r]))
                    files[p + tag + "_fown.data"] = (
                        data_head("child_id  demand_share  out_rate  loc_cost  loc_lo  loc_hi",
                                  "Each FUSED block's own decisions' parameters -- the child "
                                  "mid's, carried in its parent's directory.") +
                        table(fown, [10, 14, 10, 10, 8, 0]))
                    files[p + tag + "_focap.data"] = (
                        data_head("child_id  resource  base_cap  exp_cost  exp_bound  loc_use",
                                  "Each FUSED block's own capacity, expansion price and bound, "
                                  "and local-processing use, per shared resource.") +
                        table(focap, [10, 10, 10, 10, 11, 0]))
                    if kind == "choose":
                        fopts, fouse = [], []
                        for c in mine:
                            for g in kids[c]:
                                sp = leaf[g]
                                for (_s, o, cost, out, z) in sp["rows"]["opts"]:
                                    fopts.append((c, g, o, cost, out, z))
                                for (_s, o, u, use) in sp["rows"]["ouse"]:
                                    fouse.append((c, g, o, u, use))
                        files[p + tag + "_fopts.data"] = (
                            data_head("child_id  leaf_id  option  cost  output  zero",
                                      "Every option of every leaf inside each FUSED block.") +
                            table(fopts, [10, 10, 10, 8, 8, 0]))
                        files[p + tag + "_fouse.data"] = (
                            data_head("child_id  leaf_id  option  resource  use",
                                      "What each option of each leaf inside a FUSED block uses "
                                      "of each shared resource.") +
                            table(fouse, [10, 10, 10, 10, 0]))
                    elif kind == "net":
                        farcs, fause, fnsup, fndem = [], [], [], []
                        for c in mine:
                            for g in kids[c]:
                                sp = leaf[g]
                                for (_s, a, b, cost, z) in sp["rows"]["arcs"]:
                                    farcs.append((c, g, a, b, cost, z))
                                for (_s, a, b, u, use) in sp["rows"]["ause"]:
                                    fause.append((c, g, a, b, u, use))
                                for (_s, a, v) in sp["rows"]["nsup"]:
                                    fnsup.append((c, g, a, v))
                                for (_s, b, v) in sp["rows"]["ndem"]:
                                    fndem.append((c, g, b, v))
                        files[p + tag + "_farcs.data"] = (
                            data_head("child_id  leaf_id  source  sink  arc_cost  zero",
                                      "Every arc of every leaf inside each FUSED block.") +
                            table(farcs, [10, 10, 8, 8, 10, 0]))
                        files[p + tag + "_fause.data"] = (
                            data_head("child_id  leaf_id  source  sink  resource  use",
                                      "What one unit on each arc uses of each shared resource.") +
                            table(fause, [10, 10, 8, 8, 10, 0]))
                        files[p + tag + "_fnsup.data"] = (
                            data_head("child_id  leaf_id  source  supply", "Each source's supply.") +
                            table(fnsup, [10, 10, 8, 0]))
                        files[p + tag + "_fndem.data"] = (
                            data_head("child_id  leaf_id  sink  demand", "Each sink's demand.") +
                            table(fndem, [10, 10, 8, 0]))
                    else:
                        raise Refused("f4 fused is defined for the choose and net leaf kinds")
                files[p + tag + "_kcap.data"] = (
                    data_head("child_id  out_cap  cost_cap  xpd_cap  demand_share  cost_floor  "
                              "loc_bound  zero",
                              "Per child mid: the valid caps and floors this mid's per-child "
                              "rows use, and the zero inner cost ruling D8 makes of them.") +
                    table([(c, mx[c]["out"], mx[c]["cost"], mx[c]["xpd"], own[c]["dshare"],
                            f4_floor3(cflr[c]), own[c]["lochi"], 0) for c in mine],
                          [10, 10, 12, 10, 14, 12, 11, 0]))
                files[p + tag + "_kuse.data"] = (
                    data_head("child_id  resource  use_cap  exp_bound",
                              "Per child mid and resource: a valid cap on the use it reports, "
                              "and its own expansion's bound.") +
                    table([(c, res_name(r), mx[c]["use"][r], own[c]["expbnd"][r])
                           for c in mine for r in range(F4_RESOURCES)], [10, 10, 10, 0]))
    # ---- the document: nodes, boundaries, models, data --------------------
    nodes = {"root": {"role": "master", "level": 0, "metadata": {},
                      "services": {"priceMaster": master_service(
                          "rmp_master", ROOT_ID, "dip, the only engine legal at a price master.")}}}
    bounds = {}
    models = {"rmp_master": model_res("Pf.zpl"), "subproblem_model": model_res("Sub_01.zpl")}
    for level in range(1, depth - 1):
        models[f4_master_key(level)] = model_res("M_rmp.zpl" if level == 1 else "M%d_rmp.zpl" % level)
        models[f4_template_key(level, depth)] = model_res("L%d_sub.zpl" % level)
    data = {"subprobs": data_res("subprobs.data", "per_service_id"),
            "rmp": data_res("rmp.data", "all_nodes"),
            "rcap": data_res("rcap.data", "all_nodes"),
            "mcaps": data_res("mcaps.data", "all_nodes"),
            "muse": data_res("muse.data", "all_nodes")}
    root_refs = ["subprobs", "rmp", "rcap", "mcaps", "muse"]
    if expose:
        data["mdec"] = data_res("mdec.data", "all_nodes")
        root_refs.append("mdec")
    # Each mid's own resources, and the refs a CHILD of that mid binds: the
    # mid's own files, then its ancestors' self files, which the mid's master
    # half reads for the interface-closure rule (outermost first).
    refs_of, anc_self = {}, {}
    for lv, level_mids in enumerate(levels, 1):
        tag = "lv%d" % lv
        for m, pa in level_mids:
            names = [("subprobs", "subprobs.data", "all_nodes"),
                     ("kids", tag + "_kids.data", "per_service_id"),
                     ("self", tag + "_self.data", "all_nodes"),
                     ("own", tag + "_own.data", "all_nodes"),
                     ("ocap", tag + "_ocap.data", "all_nodes")]
            if expose:
                names.append(("dec", tag + "_dec.data", "all_nodes"))
            if m in lowest_mids:
                names += [(key, tag + "_" + key + ".data", "all_nodes")
                          for key in f4_leaf_file_keys(kind)]
            else:
                names += [("kcap", tag + "_kcap.data", "all_nodes"),
                          ("kuse", tag + "_kuse.data", "all_nodes")]
                if fused and lv == depth - 3:
                    keys = (("fown", "fown"), ("focap", "focap"))
                    keys += ((("fopts", "fopts"), ("fouse", "fouse")) if kind == "choose"
                             else (("farcs", "farcs"), ("fause", "fause"),
                                   ("fnsup", "fnsup"), ("fndem", "fndem")))
                    names += [(k, tag + "_" + f + ".data", "all_nodes") for (k, f) in keys]
            refs = []
            for key, fname, dist in names:
                rid = "m%d_%s" % (m, key)
                data[rid] = data_res("m%d/%s" % (m, fname), dist)
                refs.append(rid)
            # AN ANCESTOR'S EXPOSURE TABLE TRAVELS WITH ITS `self` FILE.
            # A level-2 master half declares its ancestors' columns, and with
            # exposure that includes the ancestor's own copies, whose index set
            # it reads from the ancestor's `lv<k>_dec.data` -- so that file has
            # to reach every node that compiles the level-2 master or anything
            # that includes it. Without this the LEAVES refuse:
            #   code=compile.external_process_failed origin=9908
            #   detail=entry=9908.zpl; zimpl_output=lv1_dec.data: No such file
            #   or directory
            # because a leaf's stub is built from its mid's master half and
            # binds refs_of[that mid], which carried the ancestor's `self` file
            # and not its `dec` file. Exposed only; `anc_self` is otherwise the
            # list it has always been.
            anc_self[m] = [] if pa == ROOT_ID else (
                anc_self[pa] + ["m%d_self" % pa]
                + (["m%d_dec" % pa] if expose else []))
            refs_of[m] = refs + anc_self[m]
    for lv, level_mids in enumerate(levels, 1):
        lowest = lv == depth - 2
        for m, pa in level_mids:
            mid_node = "mid_%d" % m
            parent_node = "root" if pa == ROOT_ID else "mid_%d" % pa
            if lv == 1:
                sub = sub_service("subproblem_model", m, root_refs,
                                  {"kind": "cpu", "engine": "highs", "options": {}})
            else:
                sub = sub_service(f4_template_key(lv - 1, depth), m, refs_of[pa],
                                  {"kind": "cpu", "engine": "highs", "options": {}})
            if fused and lv == depth - 2:
                # PART H: this level-2 mid and its leaves are ONE leaf block. The
                # node keeps its subproblem face and LOSES its master face and its
                # leaf children; its parent's template carries its rows and its
                # leaves' rows together, so the block priced as one LP is the whole
                # subtree. The monolith and the oracle are untouched.
                nodes[mid_node] = {"role": "subproblem", "level": lv, "metadata": {},
                                   "services": {"priceSubproblem": sub_service(
                                       f4_template_key(lv - 1, depth), m, refs_of[pa],
                                       leaf_solver())}}
                # and its leaves are NOT services: the block holds their models.
                bounds["%s_to_%s" % (parent_node, mid_node)] = boundary(parent_node, mid_node)
                continue
            nodes[mid_node] = {"role": "mid", "level": lv, "metadata": {}, "services": {
                "priceSubproblem": sub,
                "priceMaster": master_service(f4_master_key(lv), m, "dip; this mid's inner "
                                              "campaign over its own %s."
                                              % ("leaves" if lowest else "child mids"))}}
            bounds["%s_to_%s" % (parent_node, mid_node)] = boundary(parent_node, mid_node)
            if not lowest:
                continue
            for c in kids[m]:
                leaf_node = "leaf_%d" % c
                nodes[leaf_node] = {"role": "subproblem", "level": depth - 1, "metadata": {},
                                    "services": {"priceSubproblem": sub_service(
                                        "leaf_model", c, refs_of[m],
                                        leaf_solver("cbc" if integral else "highs"))}}
                bounds["%s_to_%s" % (mid_node, leaf_node)] = boundary(mid_node, leaf_node)
    size = ({"choose": "%d options" % n, "plan": "%d plans by %d items" % (plans, n),
             "net": "%dx%d arcs" % (net, net)})[kind]
    desc = ("Performance instance %s, family f4 (industrial): a price-directed root over %s, "
            "depth %d, every mid deciding its own capacity expansions and local processing, "
            "every leaf a %s production unit of %s."
            % (instance, ", each over ".join(["%d price-directed mids" % c for c in counts[:-1]] +
                                             ["%d leaves" % L]), depth, kind.upper(), size))
    meta = {"perfShape": "root %d; %s; leaves %d per mid, %d in all"
                         % (ROOT_ID, "; ".join("mids %s" % " ".join(str(m) for m, _ in level)
                                               for level in levels), L, len(leaves)),
            "perfLeafKind": kind,
            "perfResources": "%d shared resources: %s"
                             % (F4_RESOURCES, " ".join(res_name(r) for r in range(F4_RESOURCES))),
            "perfFused": "yes: each level-%d mid and its leaves are one leaf block" % (depth - 2)
                         if fused else "no"}
    doc = document(instance, "f4", params, seed, desc, models, data, nodes, bounds, meta)
    return params, files, doc


def f4_leaf_file_keys(kind):
    if kind == "choose":
        return ("opts", "ouse")
    if kind == "plan":
        return ("plans", "puse", "items", "supply", "pdem")
    return ("arcs", "ause", "nsup", "ndem")


def f4_leaf_files(kind, specs):
    """One (key, text) pair per leaf-kind data file of ONE mid: every one of
    its leaves' rows, concatenated in the mid's own child order."""
    out = []
    if kind == "choose":
        out.append(("opts", data_head("leaf_id  option  cost  output  zero",
                                      "Each leaf's options: what the option costs, what it "
                                      "produces, and the zero inner cost ruling D8 makes of it.") +
                    table([r for sp in specs for r in sp["rows"]["opts"]], [10, 10, 8, 8, 0])))
        out.append(("ouse", data_head("leaf_id  option  resource  use",
                                      "What each option uses of each shared resource.") +
                    table([r for sp in specs for r in sp["rows"]["ouse"]], [10, 10, 10, 0])))
    elif kind == "plan":
        out.append(("plans", data_head("leaf_id  plan  fixed_cost  zero",
                                       "Each leaf's candidate plans.") +
                    table([r for sp in specs for r in sp["rows"]["plans"]], [10, 8, 12, 0])))
        out.append(("puse", data_head("leaf_id  plan  resource  use",
                                      "What each plan uses of each shared resource.") +
                    table([r for sp in specs for r in sp["rows"]["puse"]], [10, 8, 10, 0])))
        out.append(("items", data_head("leaf_id  item  unit_cost", "Each leaf's items.") +
                    table([r for sp in specs for r in sp["rows"]["items"]], [10, 10, 0])))
        out.append(("supply", data_head("leaf_id  plan  item  supply",
                                        "What each plan supplies of each item.") +
                    table([r for sp in specs for r in sp["rows"]["supply"]], [10, 8, 10, 0])))
        out.append(("pdem", data_head("leaf_id  demand", "Each leaf's demand over its items.") +
                    table([r for sp in specs for r in sp["rows"]["pdem"]], [10, 0])))
    else:
        out.append(("arcs", data_head("leaf_id  source  sink  arc_cost  zero",
                                      "Each leaf's dense arcs and their costs.") +
                    table([r for sp in specs for r in sp["rows"]["arcs"]], [10, 8, 8, 10, 0])))
        out.append(("ause", data_head("leaf_id  source  sink  resource  use",
                                      "What one unit on each arc uses of each shared resource.") +
                    table([r for sp in specs for r in sp["rows"]["ause"]], [10, 8, 8, 10, 0])))
        out.append(("nsup", data_head("leaf_id  source  supply", "Each source's supply.") +
                    table([r for sp in specs for r in sp["rows"]["nsup"]], [10, 8, 0])))
        out.append(("ndem", data_head("leaf_id  sink  demand", "Each sink's demand.") +
                    table([r for sp in specs for r in sp["rows"]["ndem"]], [10, 8, 0])))
    return out


# ===========================================================================
#  WRITING, THE FRAGMENT, AND REGENERATION
# ===========================================================================
def sha256_of(data):
    return hashlib.sha256(data).hexdigest()


def write_instance(out, instance, family, params, seed, files, doc):
    if os.path.exists(out) and (not os.path.isdir(out) or os.listdir(out)):
        raise Refused("--out %s exists and is not an empty directory" % out)
    files = dict(files)
    # THE DOCUMENT VARIANTS. A variant may ask for a different INDENT or for trailing
    # WHITESPACE: both change the document's bytes and parse to the identical
    # value. The directive is popped here, so the document written never holds
    # it, and the default is the plain form (indent 2, sorted keys).
    spec = doc.pop(SERIALIZE_KEY, None) or {}
    text = json.dumps(doc, indent=spec.get("indent", 2), sort_keys=True)
    files["Pf_%s.problem.json" % instance] = text + " " * int(spec.get("pad", 0)) + "\n"
    if "Pf.zpl" in files:
        raise Refused("an instance never carries a file named Pf.zpl")
    for rel in sorted(files):
        if rel.endswith(".data"):
            for line in files[rel].split("\n"):
                if line.startswith("#"):
                    continue
                for tok in line.split():
                    if re.match(r"^-?[0-9]+(\.[0-9]+)?$", tok) and significant(tok) > 6:
                        raise Refused("%s carries %s, more than six significant digits"
                                      % (rel, tok))
    digests = []
    for rel in sorted(files):
        raw = files[rel].encode("ascii")
        path = os.path.join(out, rel)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "wb") as h:
            h.write(raw)
        digests.append("%s:%s" % (rel, sha256_of(raw)))
    row = [instance, family, params, str(seed), "-", "-", "-", "-", "-", " ".join(digests)]
    with open(os.path.join(out, FRAGMENT), "wb") as h:
        h.write(("\t".join(row) + "\n").encode("ascii"))
    return digests


def with_ceiling(params, files, doc, ceiling):
    if isinstance(ceiling, bool) or not isinstance(ceiling, int) or not 1 <= ceiling <= 1000000000:
        raise Refused("pricingCallCeiling %r out of range: a whole number 1..1000000000 "
                      "(solver.limits.pricingCallCeiling)" % (ceiling,))
    for nid in sorted(doc["topology"]["nodes"]):
        services = doc["topology"]["nodes"][nid]["services"]
        for role in ("priceMaster", "resourceMaster"):
            if role in services:
                services[role]["solver"].setdefault("limits", {})["pricingCallCeiling"] = ceiling
    return params + " pricingCallCeiling=%d" % ceiling, files, doc


def with_reply_timeout(params, files, doc, seconds):
    if isinstance(seconds, bool) or not isinstance(seconds, int) or not 1 <= seconds <= 86400:
        raise Refused("replyTimeoutSeconds %r out of range: a whole number 1..86400 "
                      "(solver.limits.replyTimeoutSeconds)" % (seconds,))
    for nid in sorted(doc["topology"]["nodes"]):
        services = doc["topology"]["nodes"][nid]["services"]
        for role in ("priceSubproblem", "resourceSubproblem"):
            if role in services:
                services[role]["solver"].setdefault("limits", {})["replyTimeoutSeconds"] = seconds
    return params + " replyTimeoutSeconds=%d" % seconds, files, doc


def with_results_wait(params, files, doc, seconds):
    if isinstance(seconds, bool) or not isinstance(seconds, int) or not 60 <= seconds <= 86400:
        raise Refused("resultsWaitSeconds %r out of range: a whole number 60..86400 "
                      "(execution.results.waitSeconds)" % (seconds,))
    doc["execution"]["results"]["waitSeconds"] = seconds
    return params + " resultsWaitSeconds=%d" % seconds, files, doc


def with_inner_bound(params, files, doc, bound):
    if isinstance(bound, bool) or not isinstance(bound, int) or not 1 <= bound <= 1000000000:
        raise Refused("innerIterationBound %r out of range: a whole number 1..1000000000 "
                      "(solver.limits.innerIterationBound)" % (bound,))
    nodes = doc["topology"]["nodes"]
    mids = [nid for nid in sorted(nodes) if nodes[nid].get("role") == "mid"]
    if not mids:
        raise Refused("innerIterationBound: the document has no mid master to bound")
    for nid in mids:
        for role in ("priceMaster", "resourceMaster"):
            if role in nodes[nid]["services"]:
                nodes[nid]["services"][role]["solver"].setdefault("limits", {})["innerIterationBound"] = bound
    return params + " innerIterationBound=%d" % bound, files, doc


def with_model_note(params, files, doc, nchars):
    """A DOCUMENT VARIANT: a MEANING-FREE COMMENT LINE on every .zpl of the instance.

    THE COMPLEMENT OF THE ID CHANGE, which is why it exists. An f4 instance's
    id appears in exactly two places that reach a run: four metadata STRINGS of
    the problem document, and ONE COMMENT LINE of each emitted .zpl (zpl_head's
    banner). Part A1's 2x2 showed the id decides the outcome and the inner
    bound does not, so the next question is which of those two carries it.
    This option moves the second WITHOUT touching the first: Zimpl discards a
    comment, so every compiled model is unchanged, while each file's bytes and
    therefore its sha256 -- the key of the product's own Zimpl artifact cache
    and the `sha256` of each pf_ProblemTextSource -- are different.
    """
    if isinstance(nchars, bool) or not isinstance(nchars, int) or not 1 <= nchars <= 4096:
        raise Refused("modelNote %r out of range: a whole number 1..4096 "
                      "(characters of comment added to each .zpl)" % (nchars,))
    filler = "m14 part a inert model note "
    body = (filler * (nchars // len(filler) + 1))[:nchars]
    out = dict(files)
    for rel in sorted(out):
        if rel.endswith(".zpl"):
            out[rel] = out[rel] + "# " + body + "\n"
    return params + " modelNote=%d" % nchars, out, doc


def with_problem_id_as(params, files, doc, value):
    """A DOCUMENT VARIANT, THE DECISIVE CONTROL: set `/problem/id` VERBATIM.

    The ib50 and ib200 documents differ in six bound values AND in four strings
    that are the instance name, of which `/problem/id` is the one
    `pf_ProblemInput::stableId` hashes into every module id. `--problem-id-note`
    LENGTHENS that string; this option SWAPS it, so the ib50 document can carry
    the ib200 instance's problem id with its bound values untouched, and the
    ib200 document the ib50 one's. If the outcome follows the NAME across that
    swap, the name is the mechanism and nothing else is.

    A stableId by the schema and by `pf_ProblemInput`'s `catalog.application_id`
    rule: letters, digits, underscore, period and hyphen. Checked here so a
    refusal names the parameter rather than the document.
    """
    if not isinstance(value, str) or not re.match(r"^[A-Za-z0-9_.-]+$", value):
        raise Refused("problemIdAs %r: letters, digits, underscore, period and "
                      "hyphen only (a stable id)" % (value,))
    doc["problem"]["id"] = value
    return params + " problemIdAs=%s" % value, files, doc


def with_problem_id_note(params, files, doc, nchars):
    """A DOCUMENT VARIANT: lengthen `/problem/id` AND NOTHING ELSE.

    THE SURGICAL VARIANT. A1's 2x2 showed the instance ID decides the outcome
    and the inner bound does not, and A1's `catalog.title` variants showed that
    an INERT document STRING -- one that survives --derive's canonicalization,
    by 58 bytes or by 10 KB -- does NOT. What is left that the instance id
    touches and `catalog.title` does not is `/problem/id`, which
    `pf_Results_MakeCorrelationId` puts VERBATIM at the front of the
    correlation id, and the correlation id is a string field on every
    REDUCED_COSTS and SUBPROB_SOLUTION sample of the campaign. This option
    moves exactly that: the problem id grows by N characters, every file name,
    every .zpl, every other document field and the whole model stay as they
    were. The id stays a stableId (letters, digits, underscore), which
    pf_ProblemInput's `catalog.application_id` rule and the schema both
    require.
    """
    if isinstance(nchars, bool) or not isinstance(nchars, int) or not 1 <= nchars <= 256:
        raise Refused("problemIdNote %r out of range: a whole number 1..256 "
                      "(characters added to /problem/id)" % (nchars,))
    filler = "z" * nchars
    doc["problem"]["id"] = doc["problem"]["id"] + "_" + filler
    return params + " problemIdNote=%d" % nchars, files, doc


def with_doc_indent(params, files, doc, indent):
    """Document variant (1): a WHITESPACE-ONLY reformat of the document.

    json.dumps' indent is the only thing that changes, so the bytes differ and
    json.loads of either gives the identical value -- which part A checks
    rather than assumes.
    """
    if isinstance(indent, bool) or not isinstance(indent, int) or not 1 <= indent <= 16:
        raise Refused("docIndent %r out of range: a whole number 1..16 "
                      "(the document's json indent; 2 is the default form)" % (indent,))
    doc.setdefault(SERIALIZE_KEY, {})["indent"] = indent
    return params + " docIndent=%d" % indent, files, doc


def with_doc_pad(params, files, doc, nbytes):
    """Document variants (3), (4) and (5): N bytes of trailing WHITESPACE.

    The pad goes between the closing brace and the final newline, so the file
    grows by exactly N bytes and still ends in a newline. JSON ignores it.
    """
    if isinstance(nbytes, bool) or not isinstance(nbytes, int) or not 1 <= nbytes <= 1048576:
        raise Refused("docPad %r out of range: a whole number 1..1048576 "
                      "(bytes of trailing whitespace on the document)" % (nbytes,))
    doc.setdefault(SERIALIZE_KEY, {})["pad"] = nbytes
    return params + " docPad=%d" % nbytes, files, doc


def with_doc_note(params, files, doc, nbytes):
    """Document variant (2): a MEANING-FREE FIELD THE SCHEMA ALREADY HAS.

    `catalog.title`, which pf_problem_input.schema.json calls "INERT identity
    metadata ... no runtime meaning whatsoever" and pf_ProblemInput's own
    parseCatalog calls INERT: "nothing here reaches the runtime, so nothing
    here is refused". Unlike a pad or a reformat it survives
    `--derive`'s canonical re-serialization, so it is the one meaning-free
    change whose bytes reach the running constellation. nbytes is the title's
    length, so one integer parameter spells a short note or a 10 KB one.
    """
    if isinstance(nbytes, bool) or not isinstance(nbytes, int) or not 1 <= nbytes <= 65536:
        raise Refused("docNote %r out of range: a whole number 1..65536 "
                      "(the length of catalog.title, which is inert)" % (nbytes,))
    filler = "m14 part a inert note "
    doc.setdefault("catalog", {})["title"] = (filler * (nbytes // len(filler) + 1))[:nbytes]
    return params + " docNote=%d" % nbytes, files, doc


def capacity_factor(value):
    hundredths = round(value * 100) if isinstance(value, float) else None
    if hundredths is None or abs(value * 100 - hundredths) > 1e-6 or not 30 <= hundredths <= 90:
        raise Refused("mid-capacity-factor %r out of range: a fraction of two decimals 0.30..0.90 "
                      "(the mid capacity rule's share)" % (value,))
    return hundredths


def build(family, instance, seed, kv):
    # The three document variants are applied OUTERMOST, so their
    # parameter words land at the END of the string and every row written
    # before this pass regenerates with the parameters it already carries.
    for key, fn in (("docPad", with_doc_pad), ("docNote", with_doc_note),
                    ("docIndent", with_doc_indent), ("modelNote", with_model_note),
                    ("problemIdNote", with_problem_id_note),
                    ("problemIdAs", with_problem_id_as)):
        if key in kv:
            rest = dict(kv)
            value = rest.pop(key)
            return fn(*build(family, instance, seed, rest), value)
    if "innerIterationBound" in kv:
        rest = dict(kv)
        bound = rest.pop("innerIterationBound")
        return with_inner_bound(*build(family, instance, seed, rest), bound)
    if "resultsWaitSeconds" in kv:
        rest = dict(kv)
        seconds = rest.pop("resultsWaitSeconds")
        return with_results_wait(*build(family, instance, seed, rest), seconds)
    if "replyTimeoutSeconds" in kv:
        rest = dict(kv)
        seconds = rest.pop("replyTimeoutSeconds")
        return with_reply_timeout(*build(family, instance, seed, rest), seconds)
    if "pricingCallCeiling" in kv:
        rest = dict(kv)
        ceiling = rest.pop("pricingCallCeiling")
        return with_ceiling(*build(family, instance, seed, rest), ceiling)
    if "mid-capacity-factor" in kv and family != "f2":
        raise Refused("mid-capacity-factor applies to f2 alone, the family with mids")
    if family == "f1":
        return emit_f1(instance, seed, kv["children"], kv["childsize"],
                       kv.get("degeneracy", 1), kv.get("skew", 1))
    if family == "f2":
        factor = kv.get("mid-capacity-factor")
        return emit_f2(instance, seed, kv.get("depth", 3), list(kv["children-per-level"]),
                       kv["childsize"], None if factor is None else capacity_factor(factor))
    if family == "f3":
        return emit_f3(instance, seed, kv["sites"], kv["plans-per-site"], kv["childsize"],
                       bool(kv.get("integral", 0)))
    if family == "f5":
        # The f5 distribution-grid family, written by gen_f5.py
        # (beside this file) in this file's document form.
        here = os.path.dirname(os.path.abspath(__file__))
        if here not in sys.path:   # python -I drops the script's directory
            sys.path.insert(0, here)
        import gen_f5
        return gen_f5.emit_f5(instance, seed, kv)
    if family == "f4":
        return emit_f4(instance, seed, kv.get("depth", 3),
                       list(kv["children-per-level"]), kv["leaf-kind"],
                       int(kv.get("childsize", 0)), int(kv.get("plans", 0)),
                       int(kv.get("net-size", 0)), bool(kv.get("fused", 0)),
                       bool(kv.get("integral", 0)),
                       bool(kv.get("plan-own-index", 0)),
                       bool(kv.get("equality-reporting", 0)),
                       bool(kv.get("expose-integers", 0)),
                       bool(kv.get("expose-self-integer", 0)),
                       kv.get("resources"), kv.get("tight"), kv.get("corr"))
    raise Refused("unknown family %r" % family)


def parse_params(text):
    kv = {}
    for word in text.split():
        k, _, v = word.partition("=")
        if k == "children-per-level":
            kv[k] = tuple(parse_counts(v))
        elif k == "tree":
            # f5: the four fan-outs of the physical tree.
            kv[k] = tuple(parse_counts(v))
        elif k == "shape":
            # f5: which physical levels are masters (FLAT, WIDE_ROOT, DEPTH4, DEPTH5).
            kv[k] = v
        elif k == "mid-capacity-factor":
            kv[k] = float(v)
        elif k in ("leaf-kind", "problemIdAs", "copies"):
            # THE f4 FAMILY's one word-valued parameter. A new key name, so
            # every earlier row parses unchanged. `copies` (f5, whole|lean) is word-valued too.
            kv[k] = v
        else:
            kv[k] = int(v)
    return kv


def read_manifest_row(path, row_id):
    hits = []
    with open(path, "rb") as h:
        for line in h.read().decode("ascii").split("\n"):
            if not line or line.startswith("#"):
                continue
            cells = line.split("\t")
            if cells[0] == row_id:
                hits.append(cells)
    if len(hits) != 1:
        raise Refused("manifest %s holds %d rows named %r, wanted 1" % (path, len(hits), row_id))
    cells = hits[0]
    if len(cells) != len(MANIFEST_COLUMNS):
        raise Refused("manifest row %r has %d cells, wanted %d" % (row_id, len(cells),
                                                                   len(MANIFEST_COLUMNS)))
    return dict(zip(MANIFEST_COLUMNS, cells))


def from_manifest(path, row_id, out):
    row = read_manifest_row(path, row_id)
    params, files, doc = build(row["family"], row_id, int(row["seed"]),
                               parse_params(row["parameters"]))
    if params != row["parameters"]:
        raise Refused("row %r: the parameters regenerate as %r" % (row_id, params))
    got = write_instance(out, row_id, row["family"], params, int(row["seed"]), files, doc)
    want = row["files"].split(" ")
    if got != want:
        missing = sorted(set(want) - set(got))
        extra = sorted(set(got) - set(want))
        for m in missing:
            print("DIGEST MISS (manifest): %s" % m)
        for e in extra:
            print("DIGEST MISS (regenerated): %s" % e)
        raise Refused("row %r: the regenerated bytes miss their manifest digests" % row_id)
    print("regenerated %s into %s: %d files, every digest matches the manifest"
          % (row_id, out, len(got)))


# ===========================================================================
#  THE VARIANT FORM
# ===========================================================================
def leaves_of(doc):
    out = []
    nodes = doc["topology"]["nodes"]
    for nid in sorted(nodes):
        node = nodes[nid]
        if node.get("role") == "subproblem" and "priceSubproblem" in node.get("services", {}):
            out.append(nid)
    return out


def flatten(obj, ptr=""):
    if isinstance(obj, dict):
        for k in sorted(obj):
            yield from flatten(obj[k], ptr + "/" + k.replace("~", "~0").replace("/", "~1"))
    elif isinstance(obj, list):
        for i, v in enumerate(obj):
            yield from flatten(v, "%s/%d" % (ptr, i))
    else:
        yield ptr, obj


def derive(base, out, args):
    with open(base, "rb") as h:
        doc = json.loads(h.read().decode("ascii"))
    new = copy.deepcopy(doc)
    leaves = leaves_of(new)
    if not leaves:
        raise Refused("the base document has no price leaf")
    allowed = []
    for nid in leaves:
        solver = new["topology"]["nodes"][nid]["services"]["priceSubproblem"]["solver"]
        root = "/topology/nodes/%s/services/priceSubproblem/solver" % nid
        if args.columns is not None:
            if args.columns == 1:
                solver.pop("speculation", None)
            elif 2 <= args.columns <= 16:
                solver["speculation"] = {"columns": args.columns,
                                         "perturbation": {"epsilon": args.epsilon,
                                                          "seed": args.perturbation_seed}}
            else:
                raise Refused("--columns %d: the farm width is 1 (no farm) or 2..16" % args.columns)
            allowed.append(root + "/speculation/")
        if args.policy is not None:
            pol = solver["guarantee"]["certification"]["policy"]
            pol["mode"] = args.policy
            if args.policy == "sampled":
                if args.rate is None or not (0.0 < args.rate <= 1.0):
                    raise Refused("--policy sampled wants --rate in (0, 1]")
                pol["sampleRate"] = args.rate
            else:
                pol.pop("sampleRate", None)
            allowed.append(root + "/guarantee/certification/policy/mode")
            allowed.append(root + "/guarantee/certification/policy/sampleRate")
        if args.engine is not None:
            solver["engine"] = args.engine
            allowed.append(root + "/engine")
    old = dict(flatten(doc))
    now = dict(flatten(new))
    changed = []
    for ptr in sorted(set(old) | set(now)):
        a, b = old.get(ptr, "<absent>"), now.get(ptr, "<absent>")
        if a != b:
            changed.append((ptr, a, b))
    stray = [c for c in changed if not any(c[0] == p or c[0].startswith(p) for p in allowed)]
    for ptr, a, b in changed:
        print("%s\t%s\t%s" % (ptr, json.dumps(a), json.dumps(b)))
    print("changed=%d stray=%d" % (len(changed), len(stray)))
    if stray:
        raise Refused("the derivation changed a pointer outside the stated set: %s" % stray[0][0])
    with open(out, "wb") as h:
        h.write((json.dumps(new, indent=2, sort_keys=True) + "\n").encode("ascii"))


# ===========================================================================
#  MAIN
# ===========================================================================
def main(argv):
    ap = argparse.ArgumentParser(prog="gen_perf.py")
    ap.add_argument("--family", choices=("f1", "f2", "f3", "f4", "f5"))
    ap.add_argument("--seed", type=int)
    ap.add_argument("--out")
    ap.add_argument("--id")
    ap.add_argument("--children", type=int)
    ap.add_argument("--childsize", type=int)
    ap.add_argument("--degeneracy", type=int, default=1)
    ap.add_argument("--skew", type=int, default=1)
    ap.add_argument("--depth", type=int, default=3)
    ap.add_argument("--children-per-level")
    ap.add_argument("--sites", type=int)
    ap.add_argument("--plans-per-site", type=int)
    ap.add_argument("--integral", action="store_true")
    # the plan kind's pdem-index defect, corrected only where
    # it is asked for, so every row written without it keeps its bytes.
    ap.add_argument("--plan-own-index", action="store_true")
    # f4's four reporting relations as EQUALITIES. Default off.
    ap.add_argument("--equality-reporting", action="store_true")
    # EXPOSURE, as a transformation of the MODEL. Default off, so
    # every manifest row written before this pass regenerates byte-identically.
    ap.add_argument("--expose-integers", action="store_true")
    ap.add_argument("--expose-self-integer", action="store_true")
    # the integer frontier axes. Default off, so every row keeps its bytes.
    ap.add_argument("--resources", type=int)
    ap.add_argument("--tight", type=int)
    ap.add_argument("--corr", type=int)
    ap.add_argument("--from-manifest")
    ap.add_argument("--row")
    ap.add_argument("--derive")
    ap.add_argument("--columns", type=int)
    ap.add_argument("--epsilon", type=float, default=0.2)
    ap.add_argument("--perturbation-seed", type=int)
    ap.add_argument("--policy", choices=("always", "terminal_only", "sampled"))
    ap.add_argument("--rate", type=float)
    ap.add_argument("--engine")
    ap.add_argument("--pricing-call-ceiling", type=int)
    ap.add_argument("--reply-timeout-seconds", type=int)
    ap.add_argument("--results-wait-seconds", type=int)
    ap.add_argument("--inner-iteration-bound", type=int)
    ap.add_argument("--mid-capacity-factor", type=float)
    # THE f4 FAMILY (industrial).
    ap.add_argument("--leaf-kind", choices=LEAF_KINDS)
    ap.add_argument("--plans", type=int)
    ap.add_argument("--net-size", type=int)
    ap.add_argument("--fused", action="store_true")
    # three MEANING-FREE document variants.
    ap.add_argument("--doc-indent", type=int)
    ap.add_argument("--doc-pad", type=int)
    ap.add_argument("--doc-note", type=int)
    ap.add_argument("--model-note", type=int)
    ap.add_argument("--problem-id-note", type=int)
    ap.add_argument("--problem-id-as")
    # f5 (gen_f5.py): the physical tree's four fan-outs, the slots per day
    # and the decomposition shape.
    ap.add_argument("--tree")
    ap.add_argument("--slots", type=int, default=96)
    ap.add_argument("--shape", choices=("FLAT", "WIDE_ROOT", "DEPTH4", "DEPTH5", "WIDE_COORD", "DEPTH4_WIDE"))
    # f5 (gen_f5.py): devices per leaf service (default 1), and the parents' copies of their mid children (whole|lean).
    ap.add_argument("--devices-per-leaf", type=int, default=1)
    ap.add_argument("--copies", choices=("whole", "lean"), default="whole")
    args = ap.parse_args(argv)
    try:
        if args.derive:
            if not args.out:
                raise Refused("--derive wants --out")
            if args.columns is not None and args.columns >= 2 and args.perturbation_seed is None:
                raise Refused("a farm wants --perturbation-seed")
            derive(args.derive, args.out, args)
            return 0
        if args.from_manifest:
            if not (args.row and args.out):
                raise Refused("--from-manifest wants --row and --out")
            from_manifest(args.from_manifest, args.row, args.out)
            return 0
        if not (args.family and args.seed is not None and args.out):
            raise Refused("an instance wants --family, --seed and --out")
        kv = {}
        if args.family == "f1":
            if args.children is None or args.childsize is None:
                raise Refused("f1 wants --children and --childsize")
            kv = {"children": args.children, "childsize": args.childsize,
                  "degeneracy": args.degeneracy, "skew": args.skew}
            default_id = "f1_w%d_n%d_d%d_s%d" % (args.children, args.childsize,
                                                  args.degeneracy, args.skew)
        elif args.family == "f2":
            if not args.children_per_level or args.childsize is None:
                raise Refused("f2 wants --children-per-level (depth - 1 counts) and --childsize")
            counts = parse_counts(args.children_per_level)
            kv = {"depth": args.depth, "children-per-level": tuple(counts),
                  "childsize": args.childsize}
            if args.depth == 3 and len(counts) == 2:
                default_id = "f2_m%d_l%d_n%d" % (counts[0], counts[1], args.childsize)
            else:
                default_id = "d%d_c%s_n%d" % (args.depth, "".join("%d" % c for c in counts),
                                              args.childsize)
        elif args.family == "f4":
            if not args.children_per_level or not args.leaf_kind:
                raise Refused("f4 wants --children-per-level (depth - 1 counts) and --leaf-kind")
            counts = parse_counts(args.children_per_level)
            kv = {"depth": args.depth, "children-per-level": tuple(counts),
                  "leaf-kind": args.leaf_kind}
            shape = "".join("%d" % c for c in counts)
            if args.leaf_kind == "net":
                if args.net_size is None:
                    raise Refused("f4 net leaves want --net-size")
                kv["net-size"] = args.net_size
                default_id = "f4_d%d_c%s_net%d" % (args.depth, shape, args.net_size)
            elif args.leaf_kind == "plan":
                if args.plans is None or args.childsize is None:
                    raise Refused("f4 plan leaves want --plans and --childsize")
                kv["plans"] = args.plans
                kv["childsize"] = args.childsize
                default_id = "f4_d%d_c%s_plan_p%d_n%d" % (args.depth, shape, args.plans,
                                                          args.childsize)
            else:
                if args.childsize is None:
                    raise Refused("f4 choose leaves want --childsize")
                kv["childsize"] = args.childsize
                default_id = "f4_d%d_c%s_choose_n%d" % (args.depth, shape, args.childsize)
            if args.fused:
                kv["fused"] = 1
                default_id += "_fused"
            # f4's INTEGER form, under the same switch word f3 uses.
            if args.integral:
                kv["integral"] = 1
                default_id += "_int"
            if args.plan_own_index:
                kv["plan-own-index"] = 1
            if args.equality_reporting:
                kv["equality-reporting"] = 1
                default_id += "_eq"
            if args.expose_integers:
                kv["expose-integers"] = 1
                default_id += "_xp"
            if args.expose_self_integer:
                kv["expose-self-integer"] = 1
                default_id += "si"
            if args.resources is not None:
                kv["resources"] = args.resources
                default_id += "_r%d" % args.resources
            if args.tight is not None:
                kv["tight"] = args.tight
                default_id += "_t%d" % args.tight
            if args.corr is not None:
                kv["corr"] = args.corr
                default_id += "_k%d" % args.corr
        elif args.family == "f5":
            if not args.tree or not args.shape:
                raise Refused("f5 wants --tree (four fan-outs) and --shape")
            tree = parse_counts(args.tree)
            kv = {"tree": tuple(tree), "T": args.slots, "shape": args.shape}
            default_id = "f5_n%d_t%d_%s" % (math.prod(tree), args.slots, args.shape.lower())
            if args.devices_per_leaf > 1:
                kv["dpl"] = args.devices_per_leaf
                default_id += "_k%d" % args.devices_per_leaf
            if args.copies == "lean":
                kv["copies"] = "lean"
                default_id += "_lean"
        else:
            if args.sites is None or args.plans_per_site is None or args.childsize is None:
                raise Refused("f3 wants --sites, --plans-per-site and --childsize")
            kv = {"sites": args.sites, "plans-per-site": args.plans_per_site,
                  "childsize": args.childsize, "integral": 1 if args.integral else 0}
            default_id = "f3_w%d_p%d_n%d%s" % (args.sites, args.plans_per_site, args.childsize,
                                                "_int" if args.integral else "")
        instance = args.id or default_id
        if not re.match(r"^[a-z][a-z0-9_]*$", instance):
            raise Refused("instance id %r: lower-case letters, digits and _ only" % instance)
        if args.pricing_call_ceiling is not None:
            kv["pricingCallCeiling"] = args.pricing_call_ceiling
        if args.reply_timeout_seconds is not None:
            kv["replyTimeoutSeconds"] = args.reply_timeout_seconds
        if args.results_wait_seconds is not None:
            kv["resultsWaitSeconds"] = args.results_wait_seconds
        if args.inner_iteration_bound is not None:
            kv["innerIterationBound"] = args.inner_iteration_bound
        if args.mid_capacity_factor is not None:
            kv["mid-capacity-factor"] = args.mid_capacity_factor
        if args.doc_indent is not None:
            kv["docIndent"] = args.doc_indent
        if args.doc_pad is not None:
            kv["docPad"] = args.doc_pad
        if args.doc_note is not None:
            kv["docNote"] = args.doc_note
        if args.model_note is not None:
            kv["modelNote"] = args.model_note
        if args.problem_id_note is not None:
            kv["problemIdNote"] = args.problem_id_note
        if args.problem_id_as is not None:
            kv["problemIdAs"] = args.problem_id_as
        params, files, doc = build(args.family, instance, args.seed, kv)
        digests = write_instance(args.out, instance, args.family, params, args.seed, files, doc)
        print("wrote %s into %s: %d files and %s" % (instance, args.out, len(digests), FRAGMENT))
        return 0
    except Refused as e:
        print("gen_perf.py: refused: %s" % e, file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
