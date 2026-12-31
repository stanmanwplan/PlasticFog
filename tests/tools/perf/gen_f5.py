#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# gen_f5.py -- THE f5 EMITTER: the synthetic distribution-grid
# family, written as a perf-lane instance in exactly the document form gen_perf.py
# emits for f4, so perf_run.sh and tests/e2e/run_document.sh consume it unchanged.
#
# THE PHYSICAL MODEL IS m22_f5.py's, UNCHANGED: m22_f5.py beside this file is the
# measured generator, byte for byte (generate(), discretize(), calibrate(),
# the device mix, the dynamic ratings). This file is a WRITER: it maps the model's
# physical nodes to service ids, writes every row and column of the physical
# model as Zimpl over data files, and builds the document. The fan-out of the
# requested tree is added to m22_f5.FANOUT at run time (the module is not
# edited): N = the product of the fan-outs, and the model seeds its draws by
# (seed, N, 22), so a 64-device tree is its own fleet.
#
# ONE PHYSICAL PROBLEM, FOUR SHAPES. The SHAPE names which physical levels are
# Dantzig-Wolfe masters (the model's definition): FLAT (0), WIDE_ROOT (0, 3), DEPTH4
# (0, 2, 3), DEPTH5 (0, 1, 2, 3); the devices are always leaves. Every physical
# node that is not a master hands its capacity rows to its nearest master
# ancestor, so every shape of one instance is the same LP with the same optimum
# (a master's AGG columns are definitional).
#
# THE DEVICES ARE LP BLOCKS: EV charging as its LP (EVX#t#dev over the window's
# slots, one energy row), the flexible load as the CONVEX HULL of its start times
# (FLL#k#dev, one convexity row; the nested relaxation, NOT an integer block),
# the home battery as its LP (BTC/BTD/BTS/BTN#t#dev, cyclic state of charge, a
# net-load row per slot). The objective sits on the root's own columns (BUY#t at
# the price, PEAK at the peak price per kW-day); every other column costs 0.
#
# A PARENT'S PER-CHILD BLOCK ROWS ARE THE CHILD'S WHOLE SUBTREE. In f4 a parent
# holds a hand-written RELAXATION of a mid child (valid caps and floors). Here the
# template a master includes writes, for each child c, every row of c's subtree
# -- c's balance and capacity rows, the capacity rows of the non-master nodes
# below c, every master below c, every device below c -- over the subtree's own
# columns, each row's name carrying c's service id as the first index (`-n cf`
# naming, pf_BlockPlan's whole-token rule), so DIP's LOCAL copy of a remote block
# IS the child's model. That is what makes the slice validation's fused LP (the parent's core
# plus every child's local copy) the exact subtree LP, and a slice of its
# solution a feasible point of the child. It also means a mid's reply must carry
# its whole recomposed point, which pf.oracle.mid_full_point=on does.
#
# EVERY NUMBER IS DATA OF AT MOST SIX SIGNIFICANT DIGITS, and no coefficient is
# computed inside Zimpl: Zimpl's MPS writer (what the services solve) prints
# %12g, its LP writer (what the oracle solves) prints full precision, so a value
# a model computed (1/eta) would reach the two routes as two numbers. The
# battery's eta and 1/eta are therefore data (0.95 and 1.05263), and every
# capacity, energy, bound and price is rounded to six significant digits when
# written. The calibrated physical instance is cached as JSON (m22_f5.save()) in
# $PF_F5_PHYS_CACHE when that is set, so a regeneration from the manifest does
# not re-run the calibration; without the cache it is re-run and gives the same
# bytes (HiGHS is deterministic here; the calibration's time box is never near).
#
# SERVICE IDS: gen_perf's numbering -- the root 1038, the masters 1048, 1058,
# ... level by level breadth-first, the devices 10058 downward in steps of 10;
# check_ids() refuses a substring collision. A physical node that is not a
# master and not a device is no service: it is tagged 100001, 100002, ... for its
# rows and data, tokens no service id equals.
#
# Usage (through gen_perf.py, which owns the document conventions):
#   gen_perf.py --family f5 --seed S --out DIR --tree 2,2,4,4 --slots 96 --shape DEPTH5 [--id ID]
#               [--pricing-call-ceiling C] [--reply-timeout-seconds S] [--results-wait-seconds W]
#               [--devices-per-leaf K] [--copies whole|lean]
# The parameter string is `tree=2,2,4,4 T=96 shape=DEPTH5` (then ` dpl=K` when K > 1, ` copies=lean` when lean).
#
# DEVICES PER LEAF, AND A LEAN DOCUMENT (both default off: with dpl=1 and whole copies every byte above is
# unchanged). `dpl=K`: a LEAF SERVICE holds K consecutive devices of the model's tree (its device order is breadth-first, so a
# transformer's 16 devices are consecutive and a feeder's transformers too). The physical model is untouched: a group is
# a set of complete physical subtrees, and a non-master physical node whose devices all lie in one leaf keeps its
# capacity rows INSIDE that leaf (the leaf's own interface rows, the only coupling among its devices); a non-master node
# spanning several leaves hands its rows up to its nearest master, as today. The devices inside a K-device leaf are no
# services: their columns and rows carry a device tag (200001, 200002, ...), the leaf's service id being the row's first
# index. A master whose devices all lie in one leaf would be a master over one child: that (shape, K) is refused, which is
# why the model's WIDE_COORD (system, feeders) and DEPTH4_WIDE (system, substations, feeders) are added for K >= 16.
# `copies=lean`: a master's per-child rows for a MID child are an INTERFACE STUB -- the child's own capacity rows over
# its AGG columns (sub_stub) -- instead of the child's whole subtree; a leaf child's rows stay whole (a leaf compiles
# the same rows, so the copy must be its model). Gathering (pf.oracle.subtree_model=gather) supplies the true model.

from __future__ import annotations

import json
import os
import re
import sys
from decimal import Decimal

HERE = os.path.dirname(os.path.abspath(__file__))
if HERE not in sys.path:
    sys.path.insert(0, HERE)

import gen_perf as G          # the document conventions, shared with f1-f4

SHAPES = {"FLAT": (0,), "WIDE_ROOT": (0, 3), "DEPTH4": (0, 2, 3), "DEPTH5": (0, 1, 2, 3),
          # The model's two other shapes (m22_f5.SHAPES), the ones a 16- or 64-device leaf admits
          "WIDE_COORD": (0, 2), "DEPTH4_WIDE": (0, 1, 2)}
LEVEL_NAME = {0: "system", 1: "substation", 2: "feeder", 3: "transformer", 4: "device"}
NONMASTER_TAG_BASE = 100001
DEV_TAG_BASE = 200001   # a device inside a K-device leaf (dpl > 1) is tagged, not a service


def n6(x):
    """A number as data: at most six significant digits, plain decimal, no exponent."""
    if isinstance(x, bool):
        raise G.Refused("n6: a bool is not a number")
    if float(x) == 0.0:
        return "0"
    s = "%.6g" % float(x)
    if "e" in s or "E" in s:
        d = Decimal(s)
        s = format(d, "f")
    if "." in s:
        s = s.rstrip("0").rstrip(".")
    if s in ("-0", ""):
        s = "0"
    return s


def t_rows(T):
    return list(range(T))


# ===========================================================================
#  THE PHYSICAL INSTANCE (m22_f5.py's), with its calibration, cached
# ===========================================================================
def physical(tree, T, seed, log=None):
    import m22_f5 as F
    N = 1
    for c in tree:
        N *= int(c)
    F.FANOUT[N] = tuple(int(c) for c in tree)
    cache = os.environ.get("PF_F5_PHYS_CACHE")
    name = "f5_N%d_T%d_s%d_tree%s.phys.json" % (N, T, seed, "x".join(str(c) for c in tree))
    if cache:
        path = os.path.join(cache, name)
        if os.path.exists(path):
            P = F.load(path)
            if tuple(P["fanout"]) != tuple(tree) or P["T"] != T or P["seed"] != seed:
                raise G.Refused("the cached physical instance %s is not (%s, T=%d, seed %d)"
                                % (path, tree, T, seed))
            return P, N
    P = F.generate(N, T, seed)
    quiet = (lambda *m: None) if log is None else log
    ok, hist = F.calibrate(P, log=quiet)
    P["calib_ok"] = bool(ok)
    if cache:
        os.makedirs(cache, exist_ok=True)
        F.save(P, os.path.join(cache, name))
    return P, N


# ===========================================================================
#  THE LAYOUT OF ONE SHAPE: masters, services, nesting, ownership
# ===========================================================================
class Layout:
    def __init__(self, P, shape, dpl=1):
        if shape not in SHAPES:
            raise G.Refused("f5 shape %r: one of %s" % (shape, ", ".join(sorted(SHAPES))))
        self.P, self.shape = P, shape
        self.T = int(P["T"])
        plevel = P["level"]
        mlev = SHAPES[shape]
        self.is_master = {v: (plevel[v] < 4 and plevel[v] in mlev) for v in P["nodes"]}
        self.is_dev = {v: (plevel[v] == 4) for v in P["nodes"]}
        self.root = 1
        self.masters = sorted([v for v in P["nodes"] if self.is_master[v]], key=lambda v: (plevel[v], v))
        self.devs = list(P["devs"])
        # THE LEAF UNITS. A leaf unit is -(g + 1) for group g of dpl consecutive devices (a negative key, so
        # no physical node id collides with it); with dpl = 1 every device is its own unit and its id in rows and
        # columns is its leaf's service id, as before. A unit is a set of complete physical subtrees: a non-master node
        # whose devices all lie in one unit is INSIDE it (its capacity rows live in the leaf); one holding several units
        # whole SPANS them (its rows go up to its owner master); a partial overlap is refused, as is a master inside a unit.
        self.dpl = int(dpl)
        if self.dpl < 1 or len(self.devs) % self.dpl != 0:
            raise G.Refused("f5 dpl=%d does not divide the %d devices" % (self.dpl, len(self.devs)))
        self.units = [-(g + 1) for g in range(len(self.devs) // self.dpl)]
        self.devs_of = {u: tuple(self.devs[g * self.dpl:(g + 1) * self.dpl]) for g, u in enumerate(self.units)}
        self.unit_of = {d: u for u, ds in self.devs_of.items() for d in ds}
        self.devs_under = {}
        for v in sorted(P["nodes"], key=lambda x: -plevel[x]):
            if self.is_dev[v]:
                self.devs_under[v] = [v]
            else:
                self.devs_under[v] = [d for c in P["kids"].get(v, []) for d in self.devs_under[c]]
        self.inside = {}
        for v in P["nodes"]:
            if self.is_dev[v]:
                continue
            us = set(self.unit_of[d] for d in self.devs_under[v])
            if len(us) == 1 and len(self.devs_under[v]) <= self.dpl:
                u = next(iter(us))
                if set(self.devs_under[v]) - set(self.devs_of[u]):
                    raise G.Refused("f5 dpl=%d: physical node %d overlaps a leaf group partially" % (self.dpl, v))
                if self.is_master[v]:
                    raise G.Refused("f5 shape %s at dpl=%d: master %d (a %s) lies inside one leaf of %d devices; "
                                    "choose a shape whose masters hold several leaves" % (shape, self.dpl, v, LEVEL_NAME[plevel[v]], self.dpl))
                self.inside[v] = u
            else:
                for u in us:
                    if set(self.devs_of[u]) - set(self.devs_under[v]):
                        raise G.Refused("f5 dpl=%d: leaf group %d spans physical node %d partially" % (self.dpl, -u - 1, v))
        # nesting: a master's children are the nearest masters or leaf units below it
        self.kids = {}
        for m in self.masters:
            self.kids[m] = self.frontier(m)
        self.parent = {c: m for m, cs in self.kids.items() for c in cs}
        # nesting level (0 = root)
        self.level = {self.root: 0}
        stack = [self.root]
        while stack:
            x = stack.pop()
            for c in self.kids.get(x, []):
                self.level[c] = self.level[x] + 1
                stack.append(c)
        # owner master of every non-master, non-device node (a node inside a leaf unit is owned by that unit)
        self.owner = {}
        self.nonmasters = []
        for v in P["nodes"]:
            if self.is_dev[v] or self.is_master[v]:
                continue
            if v in self.inside:
                self.owner[v] = self.inside[v]
            else:
                u = P["parent"][v]
                while not self.is_master[u]:
                    u = P["parent"][u]
                self.owner[v] = u
            self.nonmasters.append(v)
        self.nonmasters.sort()
        # service ids and tags
        mids = [m for m in self.masters if m != self.root]
        self.sid = {self.root: G.ROOT_ID}
        for k, m in enumerate(mids):
            self.sid[m] = G.MID_BASE_ID + 10 * k
        leaves = G.leaf_ids(len(self.units))
        for u, s in zip(self.units, leaves):
            self.sid[u] = s
        # a device's id in rows and columns -- its leaf's service id (dpl = 1, as before) or its tag
        self.dev_id = {}
        for k, d in enumerate(self.devs):
            self.dev_id[d] = self.sid[self.unit_of[d]] if self.dpl == 1 else DEV_TAG_BASE + k
        if mids and leaves[-1] <= self.sid[mids[-1]]:
            raise G.Refused("too many services for the pfe006 numbering: the lowest leaf %d is not "
                            "above the highest mid %d" % (leaves[-1], self.sid[mids[-1]]))
        G.check_ids([self.sid[v] for v in self.masters] + leaves)
        self.tag = {}
        for k, v in enumerate(self.nonmasters):
            self.tag[v] = NONMASTER_TAG_BASE + k
        self.depth = 1 + max(self.level.values())
        self.mid_levels = sorted(set(self.level[m] for m in mids))

    def is_leaf_unit(self, u):
        return isinstance(u, int) and u < 0

    def frontier(self, v):
        """The nearest masters or leaf units below physical node v (a unit once, however many of its nodes are met)."""
        out = []
        for c in self.P["kids"].get(v, []):
            if self.is_master.get(c, False):
                out.append(c)
            elif self.is_dev[c] or c in self.inside:
                u = self.unit_of[c] if self.is_dev[c] else self.inside[c]
                if not out or out[-1] != u:
                    out.append(u)
            else:
                for x in self.frontier(c):
                    if not out or out[-1] != x:
                        out.append(x)
        return out

    def atoms(self, u):
        """What a unit's load is written over: a master's own id (its AGG column), a leaf unit's devices (their ids)."""
        if self.is_leaf_unit(u):
            return [self.dev_id[d] for d in self.devs_of[u]]
        return [self.sid[u]]

    def frontier_atoms(self, v):
        return [a for u in self.frontier(v) for a in self.atoms(u)]

    def ident(self, v):
        """The id a physical node carries in rows and data: a service id, or a tag."""
        return self.sid[v] if v in self.sid else self.tag[v]

    def subtree_masters(self, c):
        """Masters in c's nesting subtree, c included if it is a master (breadth-first)."""
        out = []
        q = [c]
        while q:
            x = q.pop(0)
            if self.is_master.get(x, False):
                out.append(x)
                q.extend(self.kids[x])
        return out

    def subtree_units(self, c):
        """Leaf units in c's nesting subtree, c itself if it is one (in nesting order)."""
        if self.is_leaf_unit(c):
            return [c]
        out = []
        for m in self.subtree_masters(c):
            for k in self.kids[m]:
                if self.is_leaf_unit(k):
                    out.append(k)
        return out

    def subtree_devs(self, c):
        return sorted(d for u in self.subtree_units(c) for d in self.devs_of[u])

    def owned_nonmasters(self, m):
        return [n for n in self.nonmasters if self.owner[n] == m]

    def inside_nodes(self, u):
        """The non-master physical nodes inside leaf unit u (their capacity rows are the leaf's own)."""
        return [n for n in self.nonmasters if self.owner[n] == u]


# ===========================================================================
#  DATA TABLES (text), per master X over its subtree, keyed by X's child c
# ===========================================================================
def dev_kind(P, d):
    return P["dev"][d]["kind"]


class Tables:
    """The data a master X compiles with, and what its subtree contains (so the
    Zimpl text never iterates a set Zimpl cannot size: a set read from an EMPTY
    file has no tuple dimension, and proj, indexed sets, forall and param reads
    over it fail -- so every construct is written only when its set is non-empty)."""

    def __init__(self, L, X, pfx, lean=False):
        P, T = L.P, L.T
        self.X, self.pfx = X, pfx
        kids = L.kids[X]
        files = {}
        files[pfx + "kall.data"] = G.data_head("child_id", "This master's children, every one (the frontier its own balance row sums).") + \
            "".join("%d\n" % a for c in kids for a in L.atoms(c))
        files[pfx + "self.data"] = "%d\n" % L.sid[X]
        mas, mk, dev, mcap, nmf, ncap = [], [], [], [], [], []
        evsl, evpar, flk, flt, bth, btpar = [], [], [], [], [], []
        stubs, scap = [], []   # copies=lean: the mid children carried as interface stubs
        for c in kids:
            if lean and not L.is_leaf_unit(c):
                stubs.append(L.sid[c])
                for t in range(T):
                    scap.append((L.sid[c], t, n6(P["cap"][c][t])))
                continue
            for m in L.subtree_masters(c):
                mas.append((L.sid[c], L.sid[m]))
                for k in L.kids[m]:
                    for a in L.atoms(k):
                        mk.append((L.sid[c], L.sid[m], a))
                for t in range(T):
                    mcap.append((L.sid[m], t, n6(P["cap"][m][t])))
                for n in L.owned_nonmasters(m):
                    for f in L.frontier_atoms(n):
                        nmf.append((L.sid[c], L.tag[n], f))
                    for t in range(T):
                        ncap.append((L.tag[n], t, n6(P["cap"][n][t])))
            for d in L.subtree_devs(c):
                dd = P["dev"][d]
                kind = dd["kind"]
                dev.append((L.sid[c], L.dev_id[d], kind))
                if kind == "ev":
                    for s in sorted(dd["slots"]):
                        evsl.append((s, L.dev_id[d]))
                    evpar.append((L.dev_id[d], n6(dd["emax"]), n6(dd["Ed"])))
                elif kind == "flex":
                    for k, s0 in enumerate(dd["starts"]):
                        flk.append((k, L.dev_id[d]))
                        for i, pv in enumerate(dd["prof"]):
                            flt.append((L.dev_id[d], k, (s0 + i) % T, n6(pv)))
                else:
                    for t in range(T):
                        bth.append((L.dev_id[d], t, n6(dd["h"][t])))
                    btpar.append((L.dev_id[d], n6(dd["pdt"]), n6(dd["smin"]), n6(dd["smax"])))
            # the capacity rows of the non-master nodes INSIDE each leaf unit of c's subtree (the leaf's own)
            for u in L.subtree_units(c):
                for n in L.inside_nodes(u):
                    for d in L.devs_under[n]:
                        nmf.append((L.sid[c], L.tag[n], L.dev_id[d]))
                    for t in range(T):
                        ncap.append((L.tag[n], t, n6(P["cap"][n][t])))
        self.has_mas = bool(mas)
        self.has_nmf = bool(nmf)
        self.stubs = stubs
        if stubs:
            files[pfx + "stubs.data"] = G.data_head("child_id", "M-35 lean copies: each MID child this master carries as an interface stub (its AGG columns and its own capacity rows), the gathered model being the child's true model.") + \
                G.table([(c,) for c in stubs], [0])
            files[pfx + "scap.data"] = G.data_head("child_id  slot  cap", "Each stub child's own capacity per slot on the load below it (kWh per slot): the stub's one row family.") + G.table(scap, [10, 5, 0])
        self.ev = [r for r in dev if r[2] == "ev"]
        self.flex = [r for r in dev if r[2] == "flex"]
        self.batt = [r for r in dev if r[2] == "batt"]
        self.kinds = set(r[2] for r in dev)
        if mas:
            files[pfx + "mas.data"] = G.data_head("child_id  master_id",
                "Every master in each child's nesting subtree, the child itself first when it is one (AGG columns, balance and capacity rows).") + G.table(mas, [10, 0])
            files[pfx + "mass.data"] = G.data_head("master_id", "The same masters as a plain list (the AGG columns this master declares beside its own).") + \
                G.table([(m,) for m in sorted(set(r[1] for r in mas))], [0])
            files[pfx + "mk.data"] = G.data_head("child_id  master_id  kid_id",
                "Each such master's nesting children (masters or devices): the frontier its balance row sums.") + G.table(mk, [10, 10, 0])
            files[pfx + "mcap.data"] = G.data_head("master_id  slot  cap",
                "Each master below's capacity per slot on the load below it (kWh per slot): rating minus inflexible base, M-22's dynamic rating.") + G.table(mcap, [10, 5, 0])
        if nmf:
            files[pfx + "nmf.data"] = G.data_head("child_id  node_tag  frontier_id",
                "Non-master physical nodes owned by masters in a child's subtree, each with the frontier (masters or devices) its capacity row sums.") + G.table(nmf, [10, 10, 0])
            files[pfx + "nmc.data"] = G.data_head("child_id  node_tag", "The same (child, node) pairs, one row each (the capacity rows' index).") + \
                G.table(sorted(set((r[0], r[1]) for r in nmf)), [10, 0])
            files[pfx + "ncap.data"] = G.data_head("node_tag  slot  cap", "Those non-master nodes' capacity per slot (kWh per slot).") + G.table(ncap, [10, 5, 0])
        for kind, rows in (("ev", self.ev), ("flex", self.flex), ("batt", self.batt)):
            # a kind's device list and its (child, device) pairs, written even when
            # empty: the variable declaration needs a set of known meaning, and an
            # empty read set is legal in a plain product index
            files[pfx + "dev_%s.data" % kind] = G.data_head("device_id", "Every %s device in this master's subtree." % kind) + \
                G.table([(r[1],) for r in rows], [0])
            if rows:
                files[pfx + "devc_%s.data" % kind] = G.data_head("child_id  device_id", "Each %s device with the child whose subtree holds it (the child itself when it is the device)." % kind) + \
                    G.table([(r[0], r[1]) for r in rows], [10, 0])
        if self.ev:
            files[pfx + "evsl.data"] = G.data_head("slot  device_id", "Each EV's charging window: the slots it may draw energy in.") + G.table(evsl, [5, 0])
            files[pfx + "evpar.data"] = G.data_head("device_id  emax  energy", "Each EV: its energy per slot at full rate (kWh) and the energy it must take over the day (kWh).") + G.table(evpar, [10, 10, 0])
        if self.flex:
            files[pfx + "flk.data"] = G.data_head("start  device_id", "Each flexible load's start-time options (the convex hull's vertices).") + G.table(flk, [6, 0])
            files[pfx + "flt.data"] = G.data_head("device_id  start  slot  load", "Each start option's load per slot (kWh): the device's profile placed at that start.") + G.table(flt, [10, 6, 5, 0])
        if self.batt:
            files[pfx + "bth.data"] = G.data_head("device_id  slot  household_net", "Each battery home's household load net of PV per slot (kWh; negative at midday).") + G.table(bth, [10, 5, 0])
            files[pfx + "btpar.data"] = G.data_head("device_id  power_per_slot  soc_min  soc_max", "Each battery: charge/discharge energy per slot (kWh) and the state-of-charge bounds (kWh).") + G.table(btpar, [10, 15, 9, 0])
            files[pfx + "eta.data"] = G.data_head("eta_charge  eta_discharge_inverse", "The battery efficiency and its inverse, both as data (0.95 and 1/0.95 to six digits), so Zimpl computes no coefficient.") + "0.95 1.05263\n"
        # X's own rows
        files[pfx + "cap.data"] = G.data_head("slot  cap", "This master's own capacity per slot on the load below it (kWh per slot).") + \
            G.table([(t, n6(P["cap"][X][t])) for t in range(T)], [5, 0])
        rnf, rncap = [], []
        for n in L.owned_nonmasters(X):
            for f in L.frontier_atoms(n):
                rnf.append((L.tag[n], f))
            for t in range(T):
                rncap.append((L.tag[n], t, n6(P["cap"][n][t])))
        self.has_rnf = bool(rnf)
        if rnf:
            files[pfx + "rnf.data"] = G.data_head("node_tag  frontier_id", "The non-master physical nodes THIS master owns (between it and its children), each with the frontier its capacity row sums.") + G.table(rnf, [10, 0])
            files[pfx + "rnn.data"] = G.data_head("node_tag", "The same nodes as a plain list.") + G.table([(n,) for n in sorted(set(r[0] for r in rnf))], [0])
            files[pfx + "rncap.data"] = G.data_head("node_tag  slot  cap", "Those nodes' capacity per slot (kWh per slot).") + G.table(rncap, [10, 5, 0])
        if X == L.root:
            files[pfx + "base.data"] = G.data_head("slot  base", "The system's inflexible load per slot (kWh), which the peak row adds to the flexible purchase.") + \
                G.table([(t, n6(P["base"][L.root][t])) for t in range(T)], [5, 0])
            files[pfx + "price.data"] = G.data_head("slot  price", "The energy price per slot (EUR per kWh).") + \
                G.table([(t, n6(P["price"][t])) for t in range(T)], [5, 0])
            files[pfx + "peak.data"] = G.data_head("peak_price_per_slot_kwh", "The peak charge (EUR per kW-day) divided by the slot length (h), so PEAK is in kWh per slot like BUY.") + \
                "%s\n" % n6(P["peak_price"] / P["dt"])
        else:
            files[pfx + "zero.data"] = "# the zero inner cost (ruling D8: a mid's own objective is 0; its parent's reduced costs replace it)\n0\n"
        self.files = files


# ===========================================================================
#  ZIMPL TEXT, specialized to what a master's subtree contains
# ===========================================================================
FREE = "real >= -infinity <= infinity"


def load_expr(S, fset, t="t", via=None):
    """The load at slot t of the frontier members in `fset`, a set expression of ids --
    or, with via=(setname, (bound names...)), the ids f of the tuples of `setname`
    whose leading components equal the bound names (no proj, so an empty set is safe).
    Masters by their AGG column, EVs by their window slot, flexible loads by their
    start options' profile values (data), batteries by their net load."""
    terms = []

    def over(cond):
        if via is None:
            return "sum <f> in %s with %s" % (fset, cond)
        name, bound = via
        pat = ",".join(bound) + ",f"
        eq = " and ".join("%s == %s" % (b + b, b) for b in bound)
        pat = ",".join(b + b for b in bound) + ",f"
        return "sum <%s> in %s with %s and %s" % (pat, name, eq, cond)
    if S.has_mas:
        terms.append("(%s: AGG[%s,f])" % (over("<f> in MASS"), t))
    if S.stubs:   # lean: a stub child's load is its AGG column
        terms.append("(%s: AGG[%s,f])" % (over("<f> in STUB"), t))
    if S.ev:
        terms.append("(%s: EVX[%s,f])" % (over("<f> in DEVE and <%s,f> in EVSL" % t), t))
    if S.flex:
        terms.append("(%s: (sum <ff,k,tt> in FLT with ff == f and tt == %s: fl[ff,k,tt] * FLL[k,ff]))" % (over("<f> in DEVF"), t))
    if S.batt:
        terms.append("(%s: BTN[%s,f])" % (over("<f> in DEVB"), t))
    if not terms:
        raise G.Refused("a master with nothing below it")
    return "(" + " + ".join(terms) + ")"


def reads(S, T, guard_file, guard_set, root):
    pfx = S.pfx
    r = ("set TT := {0 .. %d};\n" % (T - 1) +
         'set %s := {read "%s" as "<1n>" comment "#"};\n' % (guard_set, guard_file) +
         'set KA := {read "%skall.data" as "<1n>" comment "#"};\n' % pfx +
         'set me := {read "%sself.data" as "<1n>"};\n' % pfx)
    if S.has_mas:
        r += ('set MAS := {read "%smas.data" as "<1n,2n>" comment "#"};\n' % pfx +
              'set MASS := {read "%smass.data" as "<1n>" comment "#"};\n' % pfx +
              'set MK := {read "%smk.data" as "<1n,2n,3n>" comment "#"};\n' % pfx +
              'param mcap[MASS*TT] := read "%smcap.data" as "<1n,2n> 3n" comment "#";\n' % pfx)
    if S.stubs:   # lean
        r += ('set STUB := {read "%sstubs.data" as "<1n>" comment "#"};\n' % pfx +
              'param scap[STUB*TT] := read "%sscap.data" as "<1n,2n> 3n" comment "#";\n' % pfx)
    allm = ("MASS union me" if S.has_mas else "me") if not root else ("MASS" if S.has_mas else "{}")
    if S.stubs:
        allm = ("%s union STUB" % allm) if allm != "{}" else "STUB"
    r += "set ALLM := %s;\n" % allm
    for kind, tag in (("ev", "E"), ("flex", "F"), ("batt", "B")):
        r += 'set DEV%s := {read "%sdev_%s.data" as "<1n>" comment "#"};\n' % (tag, pfx, kind)
        if kind in S.kinds:
            r += 'set DEV%sC := {read "%sdevc_%s.data" as "<1n,2n>" comment "#"};\n' % (tag, pfx, kind)
    if S.ev:
        r += ('set EVSL := {read "%sevsl.data" as "<1n,2n>" comment "#"};\n' % pfx +
              'param emax[DEVE] := read "%sevpar.data" as "<1n> 2n" comment "#";\n' % pfx +
              'param ed[DEVE] := read "%sevpar.data" as "<1n> 3n" comment "#";\n' % pfx)
    if S.flex:
        r += ('set FLK := {read "%sflk.data" as "<1n,2n>" comment "#"};\n' % pfx +
              'set FLT := {read "%sflt.data" as "<1n,2n,3n>" comment "#"};\n' % pfx +
              'param fl[FLT] := read "%sflt.data" as "<1n,2n,3n> 4n" comment "#";\n' % pfx)
    if S.batt:
        r += ('param bth[DEVB*TT] := read "%sbth.data" as "<1n,2n> 3n" comment "#";\n' % pfx +
              'param pdt[DEVB] := read "%sbtpar.data" as "<1n> 2n" comment "#";\n' % pfx +
              'param smin[DEVB] := read "%sbtpar.data" as "<1n> 3n" comment "#";\n' % pfx +
              'param smax[DEVB] := read "%sbtpar.data" as "<1n> 4n" comment "#";\n' % pfx +
              'param etac := read "%seta.data" as "1n" use 1 comment "#";\n' % pfx +
              'param etad := read "%seta.data" as "2n" use 1 comment "#";\n' % pfx)
    if S.has_nmf:
        r += ('set NMF := {read "%snmf.data" as "<1n,2n,3n>" comment "#"};\n' % pfx +
              'set NMC := {read "%snmc.data" as "<1n,2n>" comment "#"};\n' % pfx +
              'set NMN := proj(NMC, <2>);\n'
              'param ncap[NMN*TT] := read "%sncap.data" as "<1n,2n> 3n" comment "#";\n' % pfx)
    if S.has_rnf:
        r += ('set RNF := {read "%srnf.data" as "<1n,2n>" comment "#"};\n' % pfx +
              'set RNN := {read "%srnn.data" as "<1n>" comment "#"};\n' % pfx +
              'param rncap[RNN*TT] := read "%srncap.data" as "<1n,2n> 3n" comment "#";\n' % pfx)
    r += 'param cap[TT] := read "%scap.data" as "<1n> 2n" comment "#";\n' % pfx
    if root:
        r += ('param base[TT] := read "%sbase.data" as "<1n> 2n" comment "#";\n' % pfx +
              'param price[TT] := read "%sprice.data" as "<1n> 2n" comment "#";\n' % pfx +
              'param peakp := read "%speak.data" as "1n" use 1 comment "#";\n' % pfx)
    else:
        r += 'param zero := read "%szero.data" as "1n" use 1 comment "#";\n' % pfx
    return r


def decls(S):
    """Every master model declares all nine base names (the interface-closure rule
    compares declared base names between a parent's stub and a mid's master half).
    A kind absent from the subtree is declared over its empty list with constant
    bounds; an empty read set is legal in a plain product index and nowhere else."""
    t = ("# THE COLUMNS. All nine base names, declared in every master model (the\n"
         "# interface-closure rule compares declared base names); a kind absent from\n"
         "# this subtree is declared over an empty set. BUY, AGG and BTN are FREE.\n"
         "var BUY[TT] %s;\n" % FREE +
         "var PEAK real >= 0;\n")
    t += "var AGG[TT * ALLM] %s;\n" % FREE
    t += ("var EVX[<t,d> in EVSL] real >= 0 <= emax[d];\n" if S.ev else "var EVX[TT * DEVE] real >= 0;\n")
    t += ("var FLL[<k,d> in FLK] real >= 0 <= 1;\n" if S.flex else "var FLL[TT * DEVF] real >= 0 <= 1;\n")
    if S.batt:
        t += ("var BTC[<t,d> in TT*DEVB] real >= 0 <= pdt[d];\n"
              "var BTD[<t,d> in TT*DEVB] real >= 0 <= pdt[d];\n"
              "var BTS[<t,d> in TT*DEVB] real >= smin[d] <= smax[d];\n"
              "var BTN[<t,d> in TT*DEVB] %s;\n" % FREE)
    else:
        t += ("var BTC[TT * DEVB] real >= 0;\nvar BTD[TT * DEVB] real >= 0;\n"
              "var BTS[TT * DEVB] real >= 0;\nvar BTN[TT * DEVB] %s;\n" % FREE)
    return t


def master_model(instance, L, S, root, guard_file, guard_set, template_file, who):
    T = L.T
    t = (G.zpl_head(instance, who) +
         "# f5 (M-22's distribution-grid family): one periodic day of %d slots. This\n"
         "# master's OWN rows (rmp_*, block 0) are its balance row (its load column equals\n"
         "# the sum of its children's loads), its own capacity row and the capacity rows of\n"
         "# the non-master physical nodes it owns; the per-child rows in %s are each\n"
         "# child's WHOLE SUBTREE, routed to the child by its service id (first index).\n"
         "# The load of a frontier member is its AGG column (a master), its window slot\n"
         "# column (an EV), its start options' profile values times FLL (a flexible load)\n"
         "# or its net-load column (a battery). Written for THIS master's subtree: a\n"
         "# construct over a set Zimpl cannot size (an empty read) is left out.\n" % (T, template_file) +
         ("# The objective is the document's: energy at the slot price plus the peak charge.\n"
          if root else
          "# The inner cost is 0 (ruling D8: the parent's reduced costs replace it).\n") +
         "\n" + reads(S, T, guard_file, guard_set, root) + "\n" + decls(S) + "\n")
    if root:
        t += "minimize cost:\n  (sum <t> in TT: price[t] * BUY[t]) + peakp * PEAK;\n\n"
    else:
        t += "minimize obj:\n  sum <m> in me: (sum <t> in TT: zero * AGG[t,m]);\n\n"
    own = "BUY[t]" if root else "AGG[t,m]"
    idx = "forall <t> in TT do" if root else "forall <m,t> in me*TT do"
    t += ("#@begin_constraints\n"
          "subto rmp_bal: %s\n  %s - %s == 0;\n" % (idx, own, load_expr(S, "KA")) +
          "subto rmp_cap: %s\n  %s <= cap[t];\n" % (idx, own))
    if S.has_rnf:
        t += "subto rmp_ncap: forall <n,t> in RNN*TT do\n  %s <= rncap[n,t];\n" % load_expr(S, None, via=("RNF", ("n",)))
    if root:
        t += "subto rmp_pkr: forall <t> in TT do\n  PEAK - BUY[t] >= base[t];\n"
    t += "#@end_constraints\n\n"
    t += 'include "%s";\n' % template_file
    return t


def template(instance, L, S, guard_set, who):
    T = L.T
    t = (G.zpl_head(instance, who) +
         "# One group per child, routed by the child's service id (the first index of\n"
         "# every row name under -n cf): the child's whole subtree. The `with <c> in %s`\n"
         "# guard is the distribution requirement: %s is a per_service_id collection,\n"
         "# whole at the master and narrowed to the one child at a subproblem.\n"
         "#   sub_bal   a master's load column equals the loads of its nesting children\n"
         "#   sub_mcap  a master's capacity per slot\n"
         "#   sub_ncap  a non-master node's capacity per slot over its frontier\n"
         "#   sub_eve   an EV takes its energy inside its window\n"
         "#   sub_flc   a flexible load is a convex combination of its start times\n"
         "#   sub_soc   a battery's cyclic state of charge (eta and 1/eta as data)\n"
         "#   sub_net   a battery home's net load\n\n" % (guard_set, guard_set))
    if S.has_mas:
        t += ("subto sub_bal: forall <c,m,t> in MAS*TT with <c> in %s do\n  AGG[t,m] - %s == 0;\n"
              % (guard_set, load_expr(S, None, via=("MK", ("c", "m")))) +
              "subto sub_mcap: forall <c,m,t> in MAS*TT with <c> in %s do\n  AGG[t,m] <= mcap[m,t];\n" % guard_set)
    if S.stubs:   # lean: a mid child's stub -- its own capacity rows over its AGG columns
        t += "subto sub_stub: forall <c,t> in STUB*TT with <c> in %s do\n  AGG[t,c] <= scap[c,t];\n" % guard_set
    if S.has_nmf:
        t += ("subto sub_ncap: forall <c,n,t> in NMC*TT with <c> in %s do\n  %s <= ncap[n,t];\n"
              % (guard_set, load_expr(S, None, via=("NMF", ("c", "n")))))
    if S.ev:
        t += "subto sub_eve: forall <c,d> in DEVEC with <c> in %s do\n  (sum <t> in TT with <t,d> in EVSL: EVX[t,d]) == ed[d];\n" % guard_set
    if S.flex:
        t += "subto sub_flc: forall <c,d> in DEVFC with <c> in %s do\n  (sum <k,dd> in FLK with dd == d: FLL[k,dd]) == 1;\n" % guard_set
    if S.batt:
        t += ("subto sub_soc: forall <c,d,t> in DEVBC*TT with <c> in %s do\n  BTS[t,d] - BTS[(t + %d) mod %d, d] - etac * BTC[t,d] + etad * BTD[t,d] == 0;\n" % (guard_set, T - 1, T) +
              "subto sub_net: forall <c,d,t> in DEVBC*TT with <c> in %s do\n  BTN[t,d] - BTC[t,d] + BTD[t,d] == bth[d,t];\n" % guard_set)
    return t


def mono_files_and_model(instance, L):
    """The monolith twin: every master of this shape with its AGG columns (the root's
    BUY/PEAK), every non-master node's capacity rows, every device -- one LP, over
    the root's own tables (its subtree is the whole tree) plus the root's own rows."""
    P, T = L.P, L.T
    S = Tables(L, L.root, "mono_")
    files = dict(S.files)
    # the root's children as a table the balance row sums (KA is that list)
    model = (G.zpl_head(instance, "the MONOLITH twin: the same problem as one LP") +
             "# Every master of the %s shape keeps its AGG columns (definitional, so the\n"
             "# optimum is the shape-free optimum of the physical problem); every other row\n"
             "# and column is the physical model's. Read by the oracle route alone.\n\n" % L.shape +
             reads(S, T, "mono_kall.data", "subprob_ids", True) + "\n" + decls(S) + "\n"
             "minimize cost:\n  (sum <t> in TT: price[t] * BUY[t]) + peakp * PEAK;\n\n"
             "subto mono_rbal: forall <t> in TT do\n  BUY[t] - %s == 0;\n" % load_expr(S, "KA") +
             "subto mono_rcap: forall <t> in TT do\n  BUY[t] <= cap[t];\n"
             "subto mono_pkr: forall <t> in TT do\n  PEAK - BUY[t] >= base[t];\n")
    if S.has_rnf:
        model += "subto mono_rncap: forall <n,t> in RNN*TT do\n  %s <= rncap[n,t];\n" % load_expr(S, None, via=("RNF", ("n",)))
    if S.has_mas:
        model += ("subto mono_bal: forall <c,m,t> in MAS*TT do\n  AGG[t,m] - %s == 0;\n" % load_expr(S, None, via=("MK", ("c", "m"))) +
                  "subto mono_mcap: forall <c,m,t> in MAS*TT do\n  AGG[t,m] <= mcap[m,t];\n")
    if S.has_nmf:
        model += "subto mono_ncap: forall <c,n,t> in NMC*TT do\n  %s <= ncap[n,t];\n" % load_expr(S, None, via=("NMF", ("c", "n")))
    if S.ev:
        model += "subto mono_eve: forall <c,d> in DEVEC do\n  (sum <t> in TT with <t,d> in EVSL: EVX[t,d]) == ed[d];\n"
    if S.flex:
        model += "subto mono_flc: forall <c,d> in DEVFC do\n  (sum <k,dd> in FLK with dd == d: FLL[k,dd]) == 1;\n"
    if S.batt:
        model += ("subto mono_soc: forall <c,d,t> in DEVBC*TT do\n  BTS[t,d] - BTS[(t + %d) mod %d, d] - etac * BTC[t,d] + etad * BTD[t,d] == 0;\n" % (T - 1, T) +
                  "subto mono_net: forall <c,d,t> in DEVBC*TT do\n  BTN[t,d] - BTC[t,d] + BTD[t,d] == bth[d,t];\n")
    return files, model


# ===========================================================================
#  THE INSTANCE
# ===========================================================================
def emit_f5(instance, seed, kv):
    tree = tuple(int(c) for c in kv["tree"])
    T = int(kv.get("T", 96))
    shape = str(kv["shape"])
    if len(tree) != 4 or not all(1 <= c <= 64 for c in tree):
        raise G.Refused("f5 wants a 4-level tree (substations, feeders, transformers, devices), each 1..64")
    if not (4 <= T <= 288 and 1440 % T == 0):
        raise G.Refused("f5 wants T slots dividing a day's 1440 minutes, 4..288")
    if shape not in SHAPES:
        raise G.Refused("f5 shape %r: one of %s" % (shape, ", ".join(sorted(SHAPES))))
    dpl = int(kv.get("dpl", 1))
    lean = str(kv.get("copies", "whole")) == "lean"
    if str(kv.get("copies", "whole")) not in ("whole", "lean"):
        raise G.Refused("f5 copies=%r: whole or lean" % kv.get("copies"))
    P, N = physical(tree, T, seed)
    L = Layout(P, shape, dpl)
    params = "tree=%s T=%d shape=%s" % (",".join("%d" % c for c in tree), T, shape)
    if dpl > 1:
        params += " dpl=%d" % dpl
    if lean:
        params += " copies=lean"

    files, models, data = {}, {}, {}
    # ---- the root
    # A per_service_id collection reaches a MASTER WHOLE: it carries every
    # subproblem service id in the document (pf_ProblemGraph_Builder.cpp,
    # subproblemServiceIds), and the root's block plan routes by the ids its
    # subprobs.data lists. Where the root's children are mids, a child's
    # whole-subtree rows name that child's descendants too, so the root takes
    # the arrangement every mid already has: subprobs.data is an all_nodes
    # resource listing exactly the root's children (what the block plan reads),
    # and the per_service_id guard set comes from r_kids.data (narrowed to the
    # one receiving child at a subproblem). FLAT keeps its single file: its
    # children are the leaves, and the whole list IS its children.
    root_mid_kids = any(L.is_master.get(c, False) for c in L.kids[L.root])
    root_guard_file = "r_kids.data" if root_mid_kids else "subprobs.data"
    S_root = Tables(L, L.root, "r_", lean)
    files["Pf_%s.zpl" % instance] = master_model(instance, L, S_root, True, root_guard_file, "subprob_ids",
                                                 "Sub_01.zpl", "the ROOT price master of an f5 (distribution grid) instance")
    files["Sub_01.zpl"] = template(instance, L, S_root, "subprob_ids", "the root's per-child block rows: each child's whole subtree")
    files.update(S_root.files)
    files["subprobs.data"] = "".join("%d\n" % L.sid[c] for c in L.kids[L.root])
    models["rmp_master"] = G.model_res("Pf.zpl")
    models["subproblem_model"] = G.model_res("Sub_01.zpl")
    data["subprobs"] = G.data_res("subprobs.data", "all_nodes" if root_mid_kids else "per_service_id")
    root_refs = ["subprobs"]
    if root_mid_kids:
        files["r_kids.data"] = "".join("%d\n" % L.sid[c] for c in L.kids[L.root])
        data["r_kids"] = G.data_res("r_kids.data", "per_service_id")
        root_refs.append("r_kids")
    for fname in sorted(S_root.files):
        key = "r_" + fname[len("r_"):-len(".data")]
        data[key] = G.data_res(fname, "all_nodes")
        root_refs.append(key)
    # ---- every mid: its own master model and template (specialized to its subtree)
    mids = [m for m in L.masters if m != L.root]
    refs_of = {L.root: root_refs}
    for m in mids:
        sid = L.sid[m]
        p = "m%d/" % sid
        pfx = "m_"
        S = Tables(L, m, pfx, lean)
        mfile, tfile = "M_%d.zpl" % sid, "L_%d.zpl" % sid
        files[mfile] = master_model(instance, L, S, False, pfx + "kids.data", "kids", tfile,
                                    "the price master of mid %d (a %s, nesting level %d)" % (sid, LEVEL_NAME[L.P["level"][m]], L.level[m]))
        files[tfile] = template(instance, L, S, "kids", "mid %d's per-child block rows: each child's whole subtree" % sid)
        models["mid_master_%d" % sid] = G.model_res(mfile)
        models["template_%d" % sid] = G.model_res(tfile)
        for fname, text in S.files.items():
            files[p + fname] = text
        files[p + "subprobs.data"] = "".join("%d\n" % L.sid[c] for c in L.kids[m])
        files[p + pfx + "kids.data"] = "".join("%d\n" % L.sid[c] for c in L.kids[m])
        refs = []
        rid = "m%d_subprobs" % sid
        data[rid] = G.data_res(p + "subprobs.data", "all_nodes")
        refs.append(rid)
        rid = "m%d_kids" % sid
        data[rid] = G.data_res(p + pfx + "kids.data", "per_service_id")
        refs.append(rid)
        for fname in sorted(S.files):
            key = "m%d_%s" % (sid, fname[len(pfx):-len(".data")])
            data[key] = G.data_res(p + fname, "all_nodes")
            refs.append(key)
        refs_of[m] = refs
    # ---- the monolith twin
    mono_files, mono_model = mono_files_and_model(instance, L)
    files.update(mono_files)
    files["Pf_%s_mono.zpl" % instance] = mono_model
    # ---- the document: nodes and boundaries
    nodes = {"root": {"role": "master", "level": 0, "metadata": {"physical": "system"},
                      "services": {"priceMaster": G.master_service(
                          "rmp_master", G.ROOT_ID, "dip, the only engine legal at a price master.")}}}
    bounds = {}

    def node_name(v):
        if v == L.root:
            return "root"
        return ("mid_%d" if L.is_master.get(v, False) else "leaf_%d") % L.sid[v]

    def template_key(parent):
        return "subproblem_model" if parent == L.root else "template_%d" % L.sid[parent]

    for m in mids:
        pa = L.parent[m]
        nodes[node_name(m)] = {"role": "mid", "level": L.level[m],
                               "metadata": {"physical": LEVEL_NAME[L.P["level"][m]]},
                               "services": {
            "priceSubproblem": G.sub_service(template_key(pa), L.sid[m], refs_of[pa],
                                             {"kind": "cpu", "engine": "highs", "options": {}}),
            "priceMaster": G.master_service("mid_master_%d" % L.sid[m], L.sid[m],
                                            "dip; this %s's inner campaign over its own %s."
                                            % (LEVEL_NAME[L.P["level"][m]],
                                               ("devices" if dpl == 1 else "leaves of %d devices" % dpl)
                                               if L.is_leaf_unit(L.kids[m][0]) else "child mids"))}}
        bounds["%s_to_%s" % (node_name(pa), node_name(m))] = G.boundary(node_name(pa), node_name(m))
    for u in L.units:
        pa = L.parent[u]
        if dpl == 1:
            meta_leaf = {"physical": "device", "kind": dev_kind(P, L.devs_of[u][0])}
        else:
            ks = {}
            for d in L.devs_of[u]:
                ks[dev_kind(P, d)] = ks.get(dev_kind(P, d), 0) + 1
            meta_leaf = {"physical": "leaf group", "devices": dpl, "kinds": ks,
                         "insideNodes": [LEVEL_NAME[L.P["level"][n]] + " %d" % n for n in L.inside_nodes(u)]}
        nodes[node_name(u)] = {"role": "subproblem", "level": L.level[u],
                               "metadata": meta_leaf,
                               "services": {"priceSubproblem": G.sub_service(
                                   template_key(pa), L.sid[u], refs_of[pa], G.leaf_solver("highs"))}}
        bounds["%s_to_%s" % (node_name(pa), node_name(u))] = G.boundary(node_name(pa), node_name(u))
    kinds = {}
    for d in L.devs:
        kinds[dev_kind(P, d)] = kinds.get(dev_kind(P, d), 0) + 1
    shares = {}
    if P.get("calib_hist"):
        last = [h for h in P["calib_hist"] if "shares" in h]
        if last:
            shares = {k: round(float(v), 4) for k, v in last[-1]["shares"].items()}
    desc = ("Performance instance %s, family f5 (M-22's distribution grid): %d devices (%s) on a "
            "system -> %d substations -> %d feeders each -> %d transformers each -> %d devices each tree, "
            "%d fifteen-minute slots; shape %s (masters at the %s level%s), nesting depth %d; every "
            "flexible load as the convex hull of its start times (the nested relaxation)."
            % (instance, N, ", ".join("%d %s" % (kinds[k], k) for k in sorted(kinds)),
               tree[0], tree[1], tree[2], tree[3], T, shape,
               ", ".join(LEVEL_NAME[l] for l in SHAPES[shape]), "s" if len(SHAPES[shape]) > 1 else "", L.depth))
    if dpl > 1:
        desc += (" M-35: every leaf service holds %d consecutive devices of this tree (%d leaves); a non-master physical "
                 "node whose devices all lie in one leaf keeps its capacity rows inside that leaf." % (dpl, len(L.units)))
    if lean:
        desc += " M-35: a master's rows for a mid child are an interface stub (the child's own capacity rows over its AGG columns); the gathered model is the child's true model."
    meta = {"perfShape": "root %d; %s; leaves %d (%s)"
                         % (G.ROOT_ID, "; ".join("mids level %d: %s" % (lv, " ".join(str(L.sid[m]) for m in mids if L.level[m] == lv))
                                                 for lv in L.mid_levels) or "no mids", len(L.units),
                            "devices" if dpl == 1 else "%d devices each" % dpl),
            "perfPhysical": "M-22 f5: N=%d T=%d seed=%d tree=%s; devices %s; relaxation: flexible loads as convex hulls"
                            % (N, T, seed, ",".join("%d" % c for c in tree), json.dumps(kinds, sort_keys=True)),
            "perfCalibration": "binding shares per physical level at the calibrated optimum (M-22's band-targeted rule): %s; beta %s"
                               % (json.dumps(shares, sort_keys=True),
                                  json.dumps({k: round(float(v), 6) for k, v in P.get("beta", {}).items()}, sort_keys=True)),
            "perfLocalCopies": ("a parent's per-child block rows are the child's whole subtree, so DIP's local copy of a mid is the mid's model"
                                if not lean else
                                "M-35 lean: a parent's per-child block rows for a MID child are an interface stub (its own capacity rows over its AGG columns), a relaxation; a leaf child's rows are its whole model; the gathered model is a mid's true model")}
    doc = G.document(instance, "f5", params, seed, desc, models, data, nodes, bounds, meta)
    return params, files, doc
