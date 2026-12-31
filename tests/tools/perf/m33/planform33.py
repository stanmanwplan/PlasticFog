#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
"""THE PLAN-LEVEL (HULL) FORM of a frontier instance: an independent oracle (tools only: not the twin, nothing in the product).

The monolith's leaf is  y_i <= sum_j s_ji lam_j, lam binary: its LP relaxation lets a MIX of plans buy against a mixed supply.
This is the same problem with each purchase split per plan (Balas's disjunctive form), every other row of f4_mono as it is:

    y_lji <= s_lji lam_lj,   sum_j lam_lj = 1,   sum_i y_lji >= pdem_l lam_lj,   and in the mid's rows sum_i y_li = sum_ji y_lji

With lam integer the two forms have the same points (exactly one plan on, its y free up to its supplies), so the same optimum; with
lam relaxed this one's LP is each leaf's convex hull of plans, which is what a master pricing one leaf's whole plans would see. Depth 3 only.
The demand row per plan is the whole difference: without it (this tool's first version) the split is only y_i <= sum_j s_ji lam_j written out,
since any compact point splits in proportion to s_ji lam_j, and its LP equals the compact LP to the digit on every instance (oracle/hull/hull_v1.tsv).
    planform33.py <instance dir> <out.lp>
"""
import os, sys

def table(path):
    return [ln.split() for ln in (l.strip() for l in open(path)) if ln and not ln.startswith("#")]

def expr(terms):
    s = ["%s %.12g %s" % ("+" if c >= 0 else "-", abs(c), v) for c, v in terms]
    lines, cur = [], ""
    for t in s:
        if len(cur) + len(t) > 200:
            lines.append(cur); cur = ""
        cur += " " + t
    lines.append(cur)
    return "\n ".join(lines)

def main():
    d, out = sys.argv[1], sys.argv[2]
    rc = table(os.path.join(d, "rcap.data"))
    res = [r[0] for r in rc]
    rcap = {r[0]: float(r[1]) for r in rc}
    rdem, rbud = [float(x) for x in table(os.path.join(d, "rmp.data"))[0][:2]]
    midcap = {r[0]: r for r in table(os.path.join(d, "midcaps.data"))}   # mid dshare cost_cap xpd_cap loc_lo loc_hi
    miduse = {(r[0], r[1]): r for r in table(os.path.join(d, "miduse.data"))}   # mid res use_cap exp_bound
    mids = sorted(midcap, key=int)
    if any(os.path.exists(os.path.join(d, "m%s" % m, "lv2_self.data")) for m in mids):
        sys.exit("planform33.py: depth 3 only")
    rows, bounds, bins = [], [], []
    for m in mids:
        p = os.path.join(d, "m%s" % m)
        own = table(os.path.join(p, "lv1_own.data"))[0]   # mid dshare outrate loccost loclo lochi costcap xpdcap
        ocap = {r[1]: r for r in table(os.path.join(p, "lv1_ocap.data"))}   # mid res basecap expcost expbnd locuse usecap
        plans = table(os.path.join(p, "lv1_plans.data"))   # leaf plan cost zero
        puse = table(os.path.join(p, "lv1_puse.data"))     # leaf plan res use
        icost = {(r[0], r[1]): float(r[2]) for r in table(os.path.join(p, "lv1_items.data"))}
        pdem = {r[0]: float(r[1]) for r in table(os.path.join(p, "lv1_pdem.data"))}
        kuse = {u: [] for u in res}
        for l, j, u, v in puse:
            if float(v) != 0.0:
                kuse[u].append((float(v), "L_%s_%s" % (l, j)))
        kcost, kout, per_leaf, per_plan, per_lj = [], [], {}, {}, {}
        for l, j, c, _ in plans:
            v = "L_%s_%s" % (l, j)
            bins.append(v)
            per_plan.setdefault(l, []).append(v)
            if float(c) != 0.0:
                kcost.append((float(c), v))
        for l, j, i, s in table(os.path.join(p, "lv1_supply.data")):
            s = float(s)
            if s <= 0.0:
                continue
            y = "Y_%s_%s_%s" % (l, j, i)
            rows.append(("d_%s_%s_%s" % (l, j, i), [(1.0, y), (-s, "L_%s_%s" % (l, j))], "<=", 0.0))
            kout.append((1.0, y))
            per_leaf.setdefault(l, []).append((1.0, y))
            kcost.append((icost[(l, i)], y))
            per_lj.setdefault((l, j), []).append((1.0, y))
        for l, vs in per_plan.items():
            rows.append(("lam_%s" % l, [(1.0, v) for v in vs], "=", 1.0))
            rows.append(("ldem_%s" % l, per_leaf[l], ">=", pdem[l]))
            for v in vs:
                j = v.split("_", 2)[2]
                rows.append(("pdem_%s_%s" % (l, j), per_lj[(l, j)] + [(-pdem[l], v)], ">=", 0.0))
        z = "MLOC_%s" % m
        bounds.append((z, float(midcap[m][4]), float(midcap[m][5])))
        for u in res:
            x, mu = "MEXP_%s_%s" % (m, u), "MUSE_%s_%s" % (m, u)
            bounds.append((x, 0.0, float(miduse[(m, u)][3])))
            bounds.append((mu, 0.0, float(miduse[(m, u)][2])))
            lup = float(ocap[u][5])
            rows.append(("cap_%s_%s" % (m, u), kuse[u] + [(lup, z), (-1.0, x)], "<=", float(ocap[u][2])))
            rows.append(("use_%s_%s" % (m, u), [(1.0, mu)] + [(-c, v) for c, v in kuse[u]] + [(-lup, z)], ">=", 0.0))
        orp, lcp, dsp = float(own[2]), float(own[3]), float(own[1])
        mo, mc, mx = "MOUT_%s" % m, "MCST_%s" % m, "MXPD_%s" % m
        bounds.append((mo, dsp, 1e30))
        bounds.append((mc, 0.0, float(midcap[m][2])))
        bounds.append((mx, 0.0, float(midcap[m][3])))
        rows.append(("out_%s" % m, [(1.0, mo)] + [(-c, v) for c, v in kout] + [(-orp, z)], "<=", 0.0))
        rows.append(("dem_%s" % m, kout + [(orp, z)], ">=", dsp))
        xc = [(float(ocap[u][3]), "MEXP_%s_%s" % (m, u)) for u in res]
        rows.append(("cst_%s" % m, [(1.0, mc)] + [(-c, v) for c, v in kcost] + [(-c, v) for c, v in xc] + [(-lcp, z)], ">=", 0.0))
        rows.append(("xpd_%s" % m, [(1.0, mx)] + [(-c, v) for c, v in xc], ">=", 0.0))
    rows.append(("rdem", [(1.0, "MOUT_%s" % m) for m in mids], ">=", rdem))
    for u in res:
        rows.append(("rcap_%s" % u, [(1.0, "MUSE_%s_%s" % (m, u)) for m in mids], "<=", rcap[u]))
    rows.append(("rbud", [(1.0, "MXPD_%s" % m) for m in mids], "<=", rbud))
    with open(out, "w") as f:
        f.write("Minimize\n obj: " + expr([(1.0, "MCST_%s" % m) for m in mids]) + "\nSubject To\n")
        for name, terms, sense, rhs in rows:
            f.write(" %s: %s %s %.12g\n" % (name, expr(terms), sense, rhs))
        f.write("Bounds\n")
        for v, lo, hi in bounds:
            f.write((" %.12g <= %s <= %.12g\n" % (lo, v, hi)) if hi < 1e29 else (" %s >= %.12g\n" % (v, lo)))
        f.write("Binary\n")
        for i in range(0, len(bins), 8):
            f.write(" " + " ".join(bins[i:i + 8]) + "\n")
        f.write("End\n")
    print("planform rows=%d bins=%d nnz=%d" % (len(rows), len(bins), sum(len(r[1]) for r in rows)))

if __name__ == "__main__":
    main()
