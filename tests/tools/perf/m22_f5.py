#!/usr/bin/env python
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
"""THE f5 FAMILY -- TIME-INDEXED FLEXIBILITY COORDINATION on a distribution tree.
A standalone, seeded, deterministic generator (not gen_perf.py).

ONE PHYSICAL PROBLEM, MANY DECOMPOSITIONS.  generate() emits a PHYSICAL tree (system -> substations ->
feeders -> transformers -> devices) with its data; build(P, shape) chooses which physical levels are
Dantzig-Wolfe MASTERS (the root always, the devices always leaves); every physical node that is not a
master hands its capacity rows up to its nearest master ancestor.  Every shape of one instance is the
SAME problem with the SAME optimum: a master's own columns (AGG#t$m, its aggregate load profile) are
definitional (bal rows), so they change where a constraint lives, never what is feasible.

THE MODEL (one periodic day, T slots of dt = 24/T hours; energies in kWh per slot):
  devices (leaves):
    EV    x_t in [0, r dt] on its window's slots, sum_t x_t = E           (LP; priced by cheapest-slots-first)
    FLEX  lambda_k in [0,1], sum_k lambda_k = 1 over p <= 16 start times; load_t = sum_k prof_k(t) lambda_k
          (the convex hull of its p schedules -- exact for the integer device; priced by enumeration)
    BATT  c_t, d_t in [0, P dt], s_t in [Smin, Smax], cyclic s_t = s_{t-1} + eta c_t - d_t / eta,
          net load n_t = h_t + c_t - d_t (h = household consumption - PV, may be negative)  (LP; HiGHS)
  every physical node n above the devices: cap_n_t:  (load below n at t) <= R_n - base_n_t
    (base = the inflexible load of the transformers below n; R_n a rating calibrated for non-redundancy)
  the root (its own master-only columns carry the WHOLE objective; every other column costs 0):
    BUY#t$root g_t (free) at price_t; PEAK$root P >= 0 at the peak price;
    bal_root_t: g_t - sum(children's loads)_t = 0;  pkr_root_t: P - g_t >= base_root_t;
    cap_root_t: g_t <= R_root - base_root_t  (the system limit)
  a non-root master m: AGG#t$m y_t (free, cost 0); bal_m_t: y_t - sum(children's loads)_t = 0;
    cap_m_t: y_t <= R_m - base_m_t
  a non-master physical node n: cap_n_t: sum over the frontier below n of the loads <= R_n - base_n_t

NAMES (f4's style, the physical node after '$'): columns EVX#t$dev, FLL#k$dev, BTC#t / BTD#t / BTS#t /
BTN#t$dev, AGG#t$node, BUY#t$1, PEAK$1; rows eve_dev, flc_dev, soc_dev_t, net_dev_t, cap_node_t,
bal_node_t, pkr_1_t.  Node ids: root 1, substations 10.., feeders 100.., transformers 1000.., devices 100000..
"""
import json, os, sys, time, hashlib
import numpy as np
import scipy.sparse as ssp

HERE = os.path.dirname(os.path.abspath(__file__))
INF = np.inf
FANOUT = {256: (2, 2, 4, 16), 1024: (4, 4, 4, 16), 4096: (4, 4, 16, 16), 16384: (4, 4, 16, 64)}
SHARES = (("ev", 0.35), ("flex", 0.35), ("batt", 0.30))
P_STARTS = 16
ETA = 0.95
SHAPES = {                      # the physical levels that are masters (0 root, 1 sub, 2 feeder, 3 transformer)
    "FLAT": (0,), "WIDE_ROOT": (0, 3), "WIDE_COORD": (0, 2), "DEPTH4": (0, 2, 3),
    "DEPTH4_WIDE": (0, 1, 2), "DEPTH5": (0, 1, 2, 3)}
ID_BASE = (1, 10, 100, 1000, 100000)
# FIELD placement: latency of the physical link INTO level L from level L-1 (ms): sub->root 30, feeder->sub 10,
# transformer->feeder 5, device->transformer 2
FIELD_MS = {1: 30.0, 2: 10.0, 3: 5.0, 4: 2.0}


def _ancestor(parent, c, v):
    while c in parent:
        c = parent[c]
        if c == v:
            return True
    return False


def _in_win(t, st0, ln):
    """1 where t (h) lies in [st0, st0 + ln) on the 24-h circle."""
    return (((t - st0) % 24.0) < ln).astype(float)


def bump(t, mu, sd):
    """A periodic Gaussian bump on the 24-h circle."""
    d = np.minimum(np.abs(t - mu), 24.0 - np.abs(t - mu))
    return np.exp(-0.5 * (d / sd) ** 2)


# ============================================================================  generation
def generate(N, T, seed, alpha=None):
    """The physical instance (data only, capacities before calibration if alpha is None)."""
    fo = FANOUT[N]
    rng = np.random.default_rng([seed, N, 22])            # T-independent draws: T = 24 is the same fleet
    dt = 24.0 / T
    tm = (np.arange(T) + 0.5) * dt                         # slot midpoints (h)
    # ---- the tree
    nodes, level, parent, kids = [1], {1: 0}, {}, {1: []}
    cnt = [1, 0, 0, 0, 0]
    frontier = [1]
    for L in range(1, 5):
        nxt = []
        for p in frontier:
            for _ in range(fo[L - 1]):
                v = ID_BASE[L] + cnt[L]
                cnt[L] += 1
                nodes.append(v); level[v] = L; parent[v] = p; kids[p].append(v)
                if L < 4:
                    kids[v] = []
                nxt.append(v)
        frontier = nxt
    devs = frontier
    nd = len(devs)
    # ---- device kinds in stated shares (a seeded shuffle of exact counts)
    counts = [int(round(s * nd)) for _, s in SHARES]
    counts[-1] = nd - sum(counts[:-1])
    kinds = np.array(sum([[k] * c for (k, _), c in zip(SHARES, counts)], []))
    rng.shuffle(kinds)
    # NEIGHBOURHOOD TYPE per transformer area (residential / business park / mixed): the share of its EVs
    # that charge at home overnight (0.9 / 0.15 / 0.55) -- areas differ in WHEN their fleet wants energy
    area = {}
    for v in nodes:
        if level[v] == 3:
            area[v] = str(rng.choice(["home", "work", "mixed"], p=[0.5, 0.25, 0.25]))
    p_home = {"home": 0.9, "work": 0.15, "mixed": 0.55}
    dev = {}
    for v, k in zip(devs, kinds):
        d = dict(kind=str(k))
        if k == "ev":
            home = rng.random() < p_home[area[parent[v]]]
            if home:
                a = float(np.clip(rng.normal(18.5, 1.5), 15.0, 23.0))
                dep = float(np.clip(rng.normal(7.5, 1.0), 5.5, 10.0)) + 24.0
                E = float(rng.uniform(10.0, 40.0))
            else:
                a = float(np.clip(rng.normal(8.5, 0.8), 7.0, 11.0))
                dep = a + float(np.clip(rng.normal(8.5, 1.0), 6.0, 10.0))
                E = float(rng.uniform(6.0, 20.0))
            r = float(rng.choice([3.7, 7.4, 11.0], p=[0.3, 0.5, 0.2]))
            d.update(home=bool(home), arr=a, dep=dep, E=E, rate=r)
        elif k == "flex":
            ftype = "wet" if rng.random() < 0.4 else "heat"
            if ftype == "wet":
                dur = float(rng.uniform(1.0, 3.0))
                p_hi, p_lo = float(rng.uniform(1.8, 2.4)), float(rng.uniform(0.2, 0.6))
            else:
                dur = float(rng.uniform(1.5, 5.0))
                p_hi, p_lo = float(rng.uniform(2.0, 4.0)), 0.0
            w0 = float(rng.uniform(0.0, 24.0))
            wl = dur + float(rng.uniform(3.0, 12.0))
            d.update(ftype=ftype, dur=dur, p_hi=p_hi, p_lo=p_lo, w0=w0, wl=wl)
        else:
            smax = float(rng.uniform(5.0, 13.5))
            pw = smax * float(rng.uniform(0.35, 0.5))
            base = float(rng.uniform(0.2, 0.5))
            morn, eve = float(rng.uniform(0.5, 1.5)), float(rng.uniform(1.0, 2.5))
            kwp, cloud = float(rng.uniform(3.0, 8.0)), float(rng.uniform(0.6, 1.0))
            ph = rng.uniform(-0.5, 0.5, 3)
            d.update(smax=smax, smin=0.1 * smax, pw=pw, hbase=base, hmorn=morn, heve=eve, kwp=kwp, cloud=cloud,
                     phase=[float(x) for x in ph])
        dev[v] = d
    # ---- inflexible load connected DIRECTLY at each level, kW, with a level-specific daily shape:
    #      transformers residential (evening peak), feeders commercial (daytime plateau), substations a
    #      night-shift industrial load, the system other regions (morning + evening duck curve).  A node's
    #      base = its own direct load + its children's bases, so the slack left for the fleet differs by level.
    trs = [v for v in nodes if level[v] == 3]
    tr_base = {}
    for v in trs:
        B = float(rng.uniform(4.0, 10.0))
        sh = (0.38 + 0.25 * bump(tm, 8.0 + rng.uniform(-0.5, 0.5), 1.3) + 0.62 * bump(tm, 19.0 + rng.uniform(-0.7, 0.7), 2.0)
              + 0.12 * bump(tm, 13.0, 2.5))
        tr_base[v] = B * sh / sh.max()
    def plateau(t, a, b, w=1.0):
        """~1 inside [a, b) on the circle, smooth edges of width w (h)."""
        x = np.zeros_like(t)
        for sft in (-24.0, 0.0, 24.0):
            x = x + 1.0 / (1 + np.exp(-(t + sft - a) / (0.25 * w))) * 1.0 / (1 + np.exp((t + sft - b) / (0.25 * w)))
        return np.minimum(x, 1.0)
    direct = {}
    for v in nodes:
        L = level[v]
        if L == 4:
            continue
        below = [c for c in trs if _ancestor(parent, c, v)] if L < 3 else [v]
        Bsum = float(sum(tr_base[c].max() for c in below))
        # a locally connected customer block whose window is LEVEL-SPECIFIC and shifted per node: transformers
        # a late-evening residential block (centre 21 h), feeders commercial (centre 13 h), substations a
        # night-shift industrial block (centre 2 h), the system other regions in the morning (centre 7.5 h);
        # each node's window shifted by U[-1.5, 1.5] h and 4-7 h long.  Nested caps are then tight at
        # different times of day (they shadow each other when they congest together)
        centre = {3: 21.0, 2: 13.0, 1: 2.0, 0: 7.5}[L] + float(rng.uniform(-1.5, 1.5))
        ln = float(rng.uniform(4.0, 7.0))
        f = float(rng.uniform(0.5, 1.0)) if L == 3 else float(rng.uniform(0.3, 0.6))
        sh = 0.1 + 0.9 * plateau(tm, centre - ln / 2, centre + ln / 2)
        direct[v] = f * Bsum * sh
    rating_spread = {v: float(rng.uniform(0.9, 1.1)) for v in nodes if level[v] < 4}
    # DYNAMIC RATINGS: each asset's rating limits only in its thermally critical window (8-10 h; outside it
    # the asset carries 1.5x); a child's window is placed, among 48 half-hour offsets, where it overlaps its
    # ancestors' windows least (ties broken at random), so along any path the levels are tight at different times
    hh = np.arange(48) * 0.5 + 0.25
    win = {}
    for v in nodes:
        if level[v] == 4:
            continue
        ln = float(rng.uniform(8.0, 10.0))
        anc = []
        u = v
        while u in parent:
            u = parent[u]
            anc.append(u)
        occ = np.zeros(48)
        for u in anc:
            occ += _in_win(hh, win[u][0], win[u][1])
        best, cands = None, []
        for k in range(48):
            st0 = k * 0.5
            ov = float(np.sum(occ * _in_win(hh, st0, ln)))
            if best is None or ov < best - 1e-9:
                best, cands = ov, [st0]
            elif abs(ov - best) <= 1e-9:
                cands.append(st0)
        win[v] = (float(cands[int(rng.integers(len(cands)))]), ln)
    # ---- prices (EUR/kWh) and the peak price (EUR/kW for the day)
    price = (0.12 + 0.10 * bump(tm, 8.0, 1.5) + 0.16 * bump(tm, 19.0, 2.0) - 0.05 * bump(tm, 13.0, 2.5)
             - 0.05 * bump(tm, 3.0, 2.5))
    price = price + rng.uniform(-0.01, 0.01, len(tm))
    price = np.round(price, 5)
    peak_price = 0.25
    P = dict(N=N, T=T, seed=seed, dt=dt, fanout=fo, nodes=nodes, level=level, parent=parent, kids=kids,
             devs=devs, dev=dev, tr_base=tr_base, direct=direct, rating_spread=rating_spread, area=area, win=win,
             price=price, peak_price=peak_price)
    discretize(P)
    if alpha is not None:
        set_caps(P, alpha)
    return P


def discretize(P):
    """Per-slot device data (kWh per slot) from the continuous-time draws."""
    T, dt = P["T"], P["dt"]
    t0 = np.arange(T) * dt
    tm = t0 + 0.5 * dt
    for v in P["devs"]:
        d = P["dev"][v]
        if d["kind"] == "ev":
            # window: the slots fully inside [arr, dep) on the periodic day
            sl = []
            for s in range(T):
                for shift in (0.0, 24.0):
                    a, b = t0[s] + shift, t0[s] + dt + shift
                    if a >= d["arr"] - 1e-9 and b <= d["dep"] + 1e-9:
                        sl.append(s)
                        break
            sl = sorted(set(sl))
            # order the window by time from arrival (for a readable column order)
            sl.sort(key=lambda s: (t0[s] - d["arr"]) % 24.0)
            emax = d["rate"] * dt
            E = min(d["E"], 0.85 * emax * len(sl))
            d["slots"], d["emax"], d["Ed"] = sl, emax, E
        elif d["kind"] == "flex":
            L = max(1, int(round(d["dur"] / dt)))
            prof = np.full(L, d["p_lo"] * dt)
            prof[0] = d["p_hi"] * dt
            if d["ftype"] == "heat":
                prof[:] = d["p_hi"] * dt
            elif L >= 3:
                prof[-1] = 0.75 * d["p_hi"] * dt
            s_lo = d["w0"]
            s_hi = d["w0"] + d["wl"] - L * dt
            cand = np.linspace(s_lo, s_hi, P_STARTS)
            starts = sorted(set(int(round(c / dt)) % T for c in cand))
            d["prof"], d["starts"] = [float(x) for x in prof], starts
        else:
            cons = (d["hbase"] + d["hmorn"] * bump(tm, 7.5 + d["phase"][0], 1.0)
                    + d["heve"] * bump(tm, 19.5 + d["phase"][1], 1.5))
            pv = d["kwp"] * d["cloud"] * np.where((tm > 6.5) & (tm < 19.5),
                                                   np.sin(np.pi * (tm - 6.5) / 13.0) ** 2, 0.0)
            d["h"] = [float(x) for x in np.round((cons - pv) * dt, 6)]
            d["pdt"] = d["pw"] * dt
    # base load per node per slot (kWh per slot): transformers' own, summed up the tree
    base = {}
    for v in P["nodes"]:
        if P["level"][v] == 3:
            base[v] = np.round((np.asarray(P["tr_base"][v]) + np.asarray(P["direct"][v])) * dt, 6)
    for L in (2, 1, 0):
        for v in P["nodes"]:
            if P["level"][v] == L:
                base[v] = sum(base[c] for c in P["kids"][v]) + np.round(np.asarray(P["direct"][v]) * dt, 6)
    P["base"] = base


def win_mask(P, v):
    T, dt = P["T"], P["dt"]
    tm = (np.arange(T) + 0.5) * dt
    if "win" not in P or v not in P["win"]:
        return np.ones(T, dtype=bool)
    return _in_win(tm, P["win"][v][0], P["win"][v][1]) > 0.5


def out_rating(P, v, R):
    """Outside its critical window a node carries 1.5 R, and never less than 1.05 x its natural all-day peak."""
    nat = P.get("natural_peak_all_day", {}).get(v, 0.0)
    return max(1.5 * R, 1.05 * nat)


def set_caps(P, rating):
    """rating: {node: R_n (kWh per slot)} -> cap_n_t = R_n - base_n_t inside the node's critical window and
    out_rating - base_n_t outside it (dynamic rating)."""
    P["rating"] = {int(k): float(v) for k, v in rating.items()}
    P["cap"] = {v: np.where(win_mask(P, v), P["rating"][v], out_rating(P, v, P["rating"][v])) - P["base"][v]
                for v in P["rating"]}


# ============================================================================  building a shape
class Instance:
    """The Instance interface (rows, own, kids, B (sparse), Bown (dense), Ar, A, rl, ru, cl, cu, cost,
    level, ...) built for one SHAPE of a physical instance."""

    def __init__(self, P, shape, iid=None):
        t_build = time.time()
        self.P, self.shape = P, shape
        T = P["T"]
        self.T = T
        mlev = SHAPES[shape]
        plevel = P["level"]
        self.plevel = plevel
        is_master_p = lambda v: plevel[v] in mlev
        root = 1
        # ---- the nesting: kids of a master = nearest master descendants or devices
        kids = {}

        def frontier(v):
            out = []
            for c in P["kids"].get(v, []):
                if plevel[c] == 4 or is_master_p(c):
                    out.append(c)
                else:
                    out.extend(frontier(c))
            return out
        masters = [v for v in P["nodes"] if plevel[v] < 4 and is_master_p(v)]
        for m in masters:
            kids[m] = frontier(m)
        parent = {c: m for m, cs in kids.items() for c in cs}
        level = {root: 0}
        st = [root]
        while st:
            x = st.pop()
            for c in kids.get(x, []):
                level[c] = level[x] + 1
                st.append(c)
        owner_master = {}                                  # physical node -> the master holding its cap rows
        for v in P["nodes"]:
            if plevel[v] == 4:
                continue
            u = v
            while not is_master_p(u):
                u = P["parent"][u]
            owner_master[v] = u
        self.root, self.kids, self.parent, self.level = root, kids, parent, level
        self.nodes = sorted(set(level))
        self.is_leaf = {v: (v not in kids) for v in self.nodes}
        self.leaves = [v for v in self.nodes if self.is_leaf[v]]
        self.mids = [v for v in self.nodes if not self.is_leaf[v] and v != root]
        self.depth = 1 + max(level.values())
        self.masters = masters
        self.leaf_kind = {v: P["dev"][v]["kind"] for v in self.leaves}
        self.kind = "f5"
        self.id = iid or "f5_N%d_T%d_s%d_%s" % (P["N"], T, P["seed"], shape)
        self.dir = None
        # ---- columns
        cn, cl, cu, cost, cnode = [], [], [], [], []
        own = {}

        def addc(name, lo, hi, c, node):
            cn.append(name); cl.append(lo); cu.append(hi); cost.append(c); cnode.append(node)
            return len(cn) - 1
        devcol = {}                                       # device -> dict of column index arrays
        for v in P["devs"]:
            d = P["dev"][v]
            j0 = len(cn)
            if d["kind"] == "ev":
                for s in d["slots"]:
                    addc("EVX#%d$%d" % (s, v), 0.0, d["emax"], 0.0, v)
                devcol[v] = dict(x=np.arange(j0, len(cn)))
            elif d["kind"] == "flex":
                for k in range(len(d["starts"])):
                    addc("FLL#%d$%d" % (k, v), 0.0, 1.0, 0.0, v)
                devcol[v] = dict(lam=np.arange(j0, len(cn)))
            else:
                c_ = [addc("BTC#%d$%d" % (t, v), 0.0, d["pdt"], 0.0, v) for t in range(T)]
                d_ = [addc("BTD#%d$%d" % (t, v), 0.0, d["pdt"], 0.0, v) for t in range(T)]
                s_ = [addc("BTS#%d$%d" % (t, v), d["smin"], d["smax"], 0.0, v) for t in range(T)]
                n_ = [addc("BTN#%d$%d" % (t, v), -INF, INF, 0.0, v) for t in range(T)]
                devcol[v] = dict(c=np.array(c_), d=np.array(d_), s=np.array(s_), n=np.array(n_))
            own[v] = np.arange(j0, len(cn))
        aggcol = {}
        for m in masters:
            j0 = len(cn)
            if m == root:
                for t in range(T):
                    addc("BUY#%d$%d" % (t, m), -INF, INF, float(P["price"][t]), m)
                addc("PEAK$%d" % m, 0.0, INF, float(P["peak_price"]) / P["dt"], m)
            else:
                for t in range(T):
                    addc("AGG#%d$%d" % (t, m), -INF, INF, 0.0, m)
            aggcol[m] = np.arange(j0, j0 + T)
            own[m] = np.arange(j0, len(cn))
        ncol = len(cn)
        # ---- per-slot load expression of a nesting node: list of (col, coef) per slot
        def load_terms(v):
            """{t: [(col, coef), ...]} -- the load of node v at each slot in its own columns."""
            out = {t: [] for t in range(T)}
            if plevel[v] < 4:                              # a master: its aggregate column
                for t in range(T):
                    out[t].append((int(aggcol[v][t]), 1.0))
                return out
            d = P["dev"][v]
            if d["kind"] == "ev":
                for j, s in zip(devcol[v]["x"], d["slots"]):
                    out[s].append((int(j), 1.0))
            elif d["kind"] == "flex":
                L = len(d["prof"])
                for k, (j, s0) in enumerate(zip(devcol[v]["lam"], d["starts"])):
                    for i in range(L):
                        out[(s0 + i) % T].append((int(j), d["prof"][i]))
            else:
                for t in range(T):
                    out[t].append((int(devcol[v]["n"][t]), 1.0))
            return out
        LT = {v: load_terms(v) for v in self.nodes if v != root}
        # ---- rows
        rr, rc, rv = [], [], []
        rn, rl, ru, rown = [], [], [], []

        def addr(name, lo, hi, owner, terms):
            i = len(rn)
            rn.append(name); rl.append(lo); ru.append(hi); rown.append(owner)
            for j, a in terms:
                rr.append(i); rc.append(j); rv.append(a)
            return i
        for v in P["devs"]:
            d = P["dev"][v]
            if d["kind"] == "ev":
                addr("eve_%d" % v, d["Ed"], d["Ed"], v, [(int(j), 1.0) for j in devcol[v]["x"]])
            elif d["kind"] == "flex":
                addr("flc_%d" % v, 1.0, 1.0, v, [(int(j), 1.0) for j in devcol[v]["lam"]])
            else:
                dc = devcol[v]
                for t in range(T):
                    tp = (t - 1) % T
                    addr("soc_%d_%d" % (v, t), 0.0, 0.0, v,
                         [(int(dc["s"][t]), 1.0), (int(dc["s"][tp]), -1.0), (int(dc["c"][t]), -ETA),
                          (int(dc["d"][t]), 1.0 / ETA)])
                for t in range(T):
                    addr("net_%d_%d" % (v, t), d["h"][t], d["h"][t], v,
                         [(int(dc["n"][t]), 1.0), (int(dc["c"][t]), -1.0), (int(dc["d"][t]), 1.0)])
        # capacity rows of every physical node
        for v in P["nodes"]:
            if plevel[v] == 4:
                continue
            om = owner_master[v]
            capv = P["cap"][v]
            if is_master_p(v):
                for t in range(T):
                    addr("cap_%d_%d" % (v, t), -INF, float(capv[t]), v, [(int(aggcol[v][t]), 1.0)])
            else:
                fr = frontier(v)                          # the owning master's children below v
                for t in range(T):
                    terms = []
                    for f in fr:
                        terms.extend(LT[f][t])
                    addr("cap_%d_%d" % (v, t), -INF, float(capv[t]), om, terms)
        # balance rows of every master; the root's peak rows
        for m in masters:
            for t in range(T):
                terms = [(int(aggcol[m][t]), 1.0)]
                for c in kids[m]:
                    terms.extend((j, -a) for j, a in LT[c][t])
                addr("bal_%d_%d" % (m, t), 0.0, 0.0, m, terms)
        jP = int(own[root][-1])
        for t in range(T):
            addr("pkr_%d_%d" % (root, t), float(P["base"][root][t]), INF, root, [(jP, 1.0), (int(aggcol[root][t]), -1.0)])
        nrow = len(rn)
        A = ssp.csc_matrix((rv, (rr, rc)), shape=(nrow, ncol))
        A.sum_duplicates()
        self.A, self.Ar = A, A.tocsr()
        self.ncol, self.nrow = ncol, nrow
        self.cnames, self.rnames = cn, rn
        self.cl, self.cu = np.array(cl, float), np.array(cu, float)
        self.cost = np.array(cost, float)
        self.rl, self.ru = np.array(rl, float), np.array(ru, float)
        self.cnode = np.array(cnode, dtype=np.int64)
        self.rown = np.array(rown, dtype=np.int64)
        self.own = {v: own[v] for v in self.nodes}
        self.rows = {v: np.nonzero(self.rown == v)[0] for v in self.nodes}
        self.devcol, self.aggcol = devcol, aggcol
        # every master's blocks: B sparse (CSC), Bown dense
        self.B, self.Bown = {}, {}
        for X in masters:
            R = self.rows[X]
            sub = self.Ar[R, :].tocsc()
            self.Bown[X] = sub[:, own[X]].toarray()
            for c in kids[X]:
                self.B[(X, c)] = sub[:, own[c]].tocsc()
        # capacity rows per PHYSICAL node (for the binding shares) and the physical path latencies
        self.build_s = time.time() - t_build

    def subtree(self, v):
        out, st = [], [v]
        while st:
            x = st.pop()
            out.append(x)
            st.extend(self.kids.get(x, []))
        return out

    def field_ms(self, X, c):
        """FIELD latency of the exchange master X <-> child c: the sum along the physical path."""
        lo, hi = self.plevel[X], self.plevel[c]
        return sum(FIELD_MS[L] for L in range(lo + 1, hi + 1))


def cap_row_index(I):
    """{physical node: row indices of its capacity rows} -- by name (cap_<node>_<t>)."""
    out = {}
    for i, nm in enumerate(I.rnames):
        if nm.startswith("cap_"):
            v = int(nm.split("_")[1])
            out.setdefault(v, []).append(i)
    return {v: np.array(ix) for v, ix in out.items()}


# ============================================================================  the monolith LP
def highs_from(I, **opts):
    import highspy
    h = highspy.Highs()
    h.setOptionValue("output_flag", False)
    for k, v in opts.items():
        h.setOptionValue(k, v)
    lp = highspy.HighsLp()
    lp.num_col_, lp.num_row_ = I.ncol, I.nrow
    lp.col_cost_ = I.cost
    lp.col_lower_ = np.where(np.isfinite(I.cl), I.cl, -highspy.kHighsInf)
    lp.col_upper_ = np.where(np.isfinite(I.cu), I.cu, highspy.kHighsInf)
    lp.row_lower_ = np.where(np.isfinite(I.rl), I.rl, -highspy.kHighsInf)
    lp.row_upper_ = np.where(np.isfinite(I.ru), I.ru, highspy.kHighsInf)
    lp.a_matrix_.format_ = highspy.MatrixFormat.kColwise
    lp.a_matrix_.start_ = I.A.indptr.astype(np.int32)
    lp.a_matrix_.index_ = I.A.indices.astype(np.int32)
    lp.a_matrix_.value_ = I.A.data.astype(float)
    lp.col_names_ = list(I.cnames)
    lp.row_names_ = list(I.rnames)
    h.passModel(lp)
    return h


def binding_shares(I, row_dual, tol=1e-9, slack=None):
    """Per physical level: share of capacity rows with a nonzero dual (|dual| > tol)."""
    cr = cap_row_index(I)
    out = {}
    for L in range(4):
        ix = np.concatenate([cr[v] for v in cr if I.plevel[v] == L])
        nz = np.abs(row_dual[ix]) > tol
        out[str(L)] = dict(rows=int(len(ix)), binding=int(nz.sum()), share=float(nz.mean()))
        if slack is not None:
            out[str(L)]["tight"] = int((slack[ix] <= 1e-7).sum())
    return out


def calibrate_envelope(P, target=(0.27, 0.43), bis_iter=12, passes=3, log=print):
    """NON-REDUNDANCY CALIBRATION by OPERATING ENVELOPES.  A node's capacity per slot is its rating minus its
    inflexible load, cap_n_t = R_n - base_n_t, with R_n = 1.05 x its NATURAL peak (load + base at the
    optimum with every cap loose) -- loose by itself -- TIGHTENED on a seeded random subset S_n of its loaded
    slots by an envelope margin: cap_n_t = ref_n_t - eps_n_t (ref_n_t + base_n_t), eps ~ U[0.03, 0.10], where
    ref is the node's load in that loose optimum (the way a DSO's dynamic operating envelope trims the
    capacity it publishes for the flexible fleet on congested intervals).  |S_n| = phi_L x T; phi_L per
    physical level bisected until the level's binding share (nonzero duals at
    the optimum) is inside `target` (inside the 20-50 % band); an infeasible LP counts as too tight.
    Warm-started HiGHS dual simplex on the FLAT monolith (only cap row bounds change)."""
    import highspy
    rng = np.random.default_rng([P["seed"], P["N"], 2202])
    big = {v: 1e6 for v in P["nodes"] if P["level"][v] < 4}
    set_caps(P, big)
    I = Instance(P, "FLAT")
    h = highs_from(I, solver="simplex")
    h.run()
    assert h.getModelStatus() == highspy.HighsModelStatus.kOptimal, h.modelStatusToString(h.getModelStatus())
    x = np.asarray(h.getSolution().col_value)
    cr = cap_row_index(I)
    act = I.Ar @ x
    T = P["T"]
    ref = {v: act[cr[v]].copy() for v in cr}
    R_nat = {v: float(np.max(ref[v] + P["base"][v])) for v in cr}
    rating = {v: 1.05 * R_nat[v] for v in cr}
    order, eps = {}, {}
    for v in sorted(cr):
        cand = np.arange(T)                     # every slot is a candidate
        order[v] = cand[rng.permutation(len(cand))]
        eps[v] = rng.uniform(0.02, 0.06, T)
    phi = {L: 0.0 for L in range(4)}
    hist = []
    rl_all = np.where(np.isfinite(I.rl), I.rl, -highspy.kHighsInf)
    allrows = np.arange(I.nrow, dtype=np.int32)

    def caps_now():
        cap = {}
        for v in cr:
            c = rating[v] - P["base"][v]
            k = int(round(phi[P["level"][v]] * len(order[v])))
            S = order[v][:k]
            c = c.copy()
            c[S] = np.minimum(c[S], ref[v][S] - eps[v][S] * (ref[v][S] + P["base"][v][S]))
            cap[v] = c
        return cap

    def evaluate():
        cap = caps_now()
        P["rating"] = {int(v): float(rating[v]) for v in cr}
        P["cap"] = cap
        ub = I.ru.copy()
        for v in cr:
            ub[cr[v]] = cap[v]
        I.ru = ub
        h.changeRowsBounds(I.nrow, allrows, rl_all, np.where(np.isfinite(ub), ub, highspy.kHighsInf))
        h.run()
        st = h.getModelStatus()
        if st != highspy.HighsModelStatus.kOptimal:
            h.clearSolver()
            hist.append(dict(phi={str(k): v for k, v in phi.items()}, status=h.modelStatusToString(st)))
            return None
        y = np.asarray(h.getSolution().row_dual)
        sh = {k: v["share"] for k, v in binding_shares(I, y).items()}
        hist.append(dict(phi={str(k): v for k, v in phi.items()}, shares=sh, obj=h.getInfo().objective_function_value))
        return sh
    sh = evaluate()
    best = None
    for ps in range(passes):
        for L in (3, 2, 1, 0):
            lo, hi = 0.0, 1.0                    # lo: too loose; hi: too tight (or infeasible)
            for it in range(bis_iter):
                if sh is not None and target[0] <= sh[str(L)] <= target[1]:
                    break
                if sh is None or sh[str(L)] > target[1]:
                    hi = phi[L]
                else:
                    lo = phi[L]
                phi[L] = 0.5 * (lo + hi)
                sh = evaluate()
            if sh is None:
                phi[L] = lo
                sh = evaluate()
            log("  pass %d level %d phi %.4f shares %s" % (ps, L, phi[L],
                                                          None if sh is None else {k: round(v, 3) for k, v in sh.items()}))
        if sh is not None:
            score = sum(max(0, target[0] - v) + max(0, v - target[1]) for v in sh.values())
            if best is None or score < best[0]:
                best = (score, dict(phi), dict(sh))
            if score == 0:
                break
    phi = best[1]
    sh = evaluate()
    ok = sh is not None and all(0.20 <= v <= 0.50 for v in sh.values())
    P["phi"] = {str(k): v for k, v in phi.items()}
    P["alpha"] = P["phi"]
    P["natural_peak"] = {int(k): v for k, v in R_nat.items()}
    P["envelope"] = dict(eps_range=[0.02, 0.06], candidates="every slot", rating_over_natural_peak=1.05)
    P["calib_hist"] = hist
    return ok, hist


def calibrate(P, target=(0.27, 0.43), passes=2, bis_iter=8, log=print, max_wall=1800.0):
    """NON-REDUNDANCY CALIBRATION.  Per node, the rating is interpolated between the node's TIGHTEST FEASIBLE
    rating R_min (its least achievable peak of load + base, from a peak-minimisation LP with the lower levels'
    caps in place) and its NATURAL peak R_nat (the uncapped optimum's peak):  R_n = R_min + beta_L (R_nat - R_min),
    one beta per physical level; cap_n_t = R_n - base_n_t.  Bottom-up (transformers, feeders, substations, root),
    each level's beta bisected until its binding share (nonzero duals at the optimum) is inside `target` (inside
    the 20-50 % band); then passes re-tighten any level the upper levels took binding from (an
    INFEASIBLE LP counts as too tight).  Warm-started HiGHS dual simplex on the FLAT monolith; an infeasible LP
    keeps its basis (the next bound change re-solves warm).  The passes touch only levels OUTSIDE the
    20-50 % band and stop at max_wall seconds; the best feasible setting seen is kept."""
    import time as _time
    t_start = _time.time()
    import highspy
    big = {v: 1e6 for v in P["nodes"] if P["level"][v] < 4}
    set_caps(P, big)
    I = Instance(P, "FLAT")
    h = highs_from(I, solver="simplex")
    h.run()
    assert h.getModelStatus() == highspy.HighsModelStatus.kOptimal, h.modelStatusToString(h.getModelStatus())
    x = np.asarray(h.getSolution().col_value)
    cr = cap_row_index(I)
    act = I.Ar @ x
    R_nat = {v: float(np.max((act[cr[v]] + P["base"][v])[win_mask(P, v)])) for v in cr}
    R_nat_all = {v: float(np.max(act[cr[v]] + P["base"][v])) for v in cr}
    P["natural_peak_all_day"] = {int(k): v for k, v in R_nat_all.items()}
    R_min = {}
    beta = {L: 1.0 for L in range(4)}
    hist = []
    rl_all = np.where(np.isfinite(I.rl), I.rl, -highspy.kHighsInf)
    allrows = np.arange(I.nrow, dtype=np.int32)

    def ratings():
        return {v: (R_min[v] + beta[P["level"][v]] * (R_nat[v] - R_min[v])) if v in R_min else 1e6 for v in cr}

    def evaluate():
        set_caps(P, ratings())
        ub = I.ru.copy()
        for v in cr:
            ub[cr[v]] = P["cap"][v]
        I.ru = ub
        h.changeRowsBounds(I.nrow, allrows, rl_all, np.where(np.isfinite(ub), ub, highspy.kHighsInf))
        h.run()
        st = h.getModelStatus()
        if st != highspy.HighsModelStatus.kOptimal:
            hist.append(dict(beta={str(k): v for k, v in beta.items()}, status=h.modelStatusToString(st)))
            return None
        y = np.asarray(h.getSolution().row_dual)
        sh = {k: v["share"] for k, v in binding_shares(I, y).items()}
        hist.append(dict(beta={str(k): v for k, v in beta.items()}, shares=sh, obj=h.getInfo().objective_function_value))
        return sh

    def min_peaks(L):
        rt = ratings()
        Lnodes = [v for v in cr if P["level"][v] == L]
        g = highs_from(I, solver="simplex")
        ub = I.ru.copy()
        for v in cr:
            wm = win_mask(P, v)
            if P["level"][v] > L and v in R_min:
                ub[cr[v]] = np.where(wm, rt[v], out_rating(P, v, rt[v])) - P["base"][v]
            elif P["level"][v] == L:
                ub[cr[v]] = np.where(wm, -P["base"][v], 1e6)
            else:
                ub[cr[v]] = 1e6
        g.changeRowsBounds(I.nrow, allrows, rl_all, np.where(np.isfinite(ub), ub, highspy.kHighsInf))
        g.changeColsCost(I.ncol, np.arange(I.ncol, dtype=np.int32), np.zeros(I.ncol))
        for v in Lnodes:
            rows = cr[v][win_mask(P, v)].astype(np.int32)
            g.addCol(1.0, -highspy.kHighsInf, highspy.kHighsInf, len(rows), rows, -np.ones(len(rows)))
        g.run()
        assert g.getModelStatus() == highspy.HighsModelStatus.kOptimal, g.modelStatusToString(g.getModelStatus())
        xx = np.asarray(g.getSolution().col_value)[I.ncol:]
        return {v: float(xx[k]) for k, v in enumerate(Lnodes)}

    def bisect(L, sh):
        lo, hi = 0.0, 1.0                          # lo: too tight / infeasible; hi: too loose
        for it in range(bis_iter):
            if sh is not None and target[0] <= sh[str(L)] <= target[1]:
                break
            if sh is None or sh[str(L)] > target[1]:
                lo = beta[L]
            else:
                hi = beta[L]
            beta[L] = 0.5 * (lo + hi)
            sh = evaluate()
        if sh is None:
            beta[L] = hi
            sh = evaluate()
        return sh
    sh = None
    for L in (3, 2, 1, 0):
        R_min.update(min_peaks(L))
        beta[L] = 1.0
        sh = bisect(L, evaluate())
        log("  up   level %d beta %.4f shares %s" % (L, beta[L], None if sh is None else {k: round(v, 3) for k, v in sh.items()}))
    best = None
    for ps in range(passes):
        if sh is not None:
            score = sum(max(0, target[0] - v) + max(0, v - target[1]) for v in sh.values())
            if best is None or score < best[0]:
                best = (score, dict(beta), dict(sh))
            if score == 0:
                break
        for L in (3, 2, 1, 0):
            if sh is not None and 0.20 <= sh[str(L)] <= 0.50:
                continue
            if _time.time() - t_start > max_wall:
                log("  calibration time box reached (%.0f s)" % (_time.time() - t_start))
                break
            sh = bisect(L, sh)
            log("  pass %d level %d beta %.4f shares %s" % (ps, L, beta[L], None if sh is None else {k: round(v, 3) for k, v in sh.items()}))
    if sh is not None:
        score = sum(max(0, target[0] - v) + max(0, v - target[1]) for v in sh.values())
        if best is None or score < best[0]:
            best = (score, dict(beta), dict(sh))
    beta = best[1]
    sh = evaluate()
    ok = sh is not None and all(0.20 <= v <= 0.50 for v in sh.values())
    P["beta"] = {str(k): v for k, v in beta.items()}
    P["alpha"] = P["beta"]
    P["R_min"] = {int(k): v for k, v in R_min.items()}
    P["natural_peak"] = {int(k): v for k, v in R_nat.items()}
    P["natural_peak_all_day"] = {int(k): v for k, v in R_nat_all.items()}
    P["calib_hist"] = hist
    return ok, hist


# ============================================================================  persistence
def save(P, path):
    d = dict(P)
    d["level"] = {str(k): v for k, v in P["level"].items()}
    d["parent"] = {str(k): v for k, v in P["parent"].items()}
    d["kids"] = {str(k): v for k, v in P["kids"].items()}
    d["dev"] = {str(k): v for k, v in P["dev"].items()}
    d["tr_base"] = {str(k): [float(x) for x in v] for k, v in P["tr_base"].items()}
    d["direct"] = {str(k): [float(x) for x in v] for k, v in P["direct"].items()}
    d["rating_spread"] = {str(k): v for k, v in P["rating_spread"].items()}
    d["area"] = {str(k): v for k, v in P["area"].items()}
    d["win"] = {str(k): v for k, v in P["win"].items()}
    d["base"] = {str(k): [float(x) for x in v] for k, v in P["base"].items()}
    d["cap"] = {str(k): [float(x) for x in v] for k, v in P["cap"].items()}
    d["rating"] = {str(k): v for k, v in P["rating"].items()}
    d["price"] = [float(x) for x in P["price"]]
    d["natural_peak"] = {str(k): v for k, v in P.get("natural_peak", {}).items()}
    d["R_min"] = {str(k): v for k, v in P.get("R_min", {}).items()}
    d["natural_peak_all_day"] = {str(k): v for k, v in P.get("natural_peak_all_day", {}).items()}
    json.dump(d, open(path, "w"), default=float)


def load(path):
    d = json.load(open(path))
    P = dict(d)
    P["level"] = {int(k): v for k, v in d["level"].items()}
    P["parent"] = {int(k): v for k, v in d["parent"].items()}
    P["kids"] = {int(k): v for k, v in d["kids"].items()}
    P["dev"] = {int(k): v for k, v in d["dev"].items()}
    P["tr_base"] = {int(k): np.array(v) for k, v in d["tr_base"].items()}
    P["direct"] = {int(k): np.array(v) for k, v in d["direct"].items()}
    P["rating_spread"] = {int(k): v for k, v in d["rating_spread"].items()}
    P["area"] = {int(k): v for k, v in d["area"].items()}
    P["win"] = {int(k): tuple(v) for k, v in d["win"].items()}
    P["base"] = {int(k): np.array(v) for k, v in d["base"].items()}
    P["cap"] = {int(k): np.array(v) for k, v in d["cap"].items()}
    P["rating"] = {int(k): v for k, v in d["rating"].items()}
    P["price"] = np.array(d["price"])
    P["natural_peak"] = {int(k): v for k, v in d.get("natural_peak", {}).items()}
    P["natural_peak_all_day"] = {int(k): v for k, v in d.get("natural_peak_all_day", {}).items()}
    P["fanout"] = tuple(d["fanout"])
    return P


def inst_name(N, T, seed):
    return "f5_N%d_T%d_s%d" % (N, T, seed)


def load_shape(name, shape):
    P = load(os.path.join(HERE, "inst", name, "phys.json"))
    I = Instance(P, shape, iid="%s_%s" % (name, shape))
    I.dir = os.path.join(HERE, "inst", name)
    return I
