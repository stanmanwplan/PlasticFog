#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
"""On each dumped fused MIP: incumbent and gap by CBC-bare, CBC (full) and HiGHS at 2, 10 and 60 s, the time to the first
incumbent and to 1% above the best known value, from their traces."""
import math, os, sys
M = (os.environ.get("PF_E2E_M33_DIR") or sys.exit("%s: PF_E2E_M33_DIR names the measurement's directory" % os.path.basename(__file__))); F = M + "/preserved/fused"
sys.path.insert(0, M + "/tools"); import score33
TW = score33.twins()
TAGS = {l.split()[0]: l.split()[1] for l in open(M + "/tools/hosted33.tsv") if l.strip() and not l.startswith("#")}
def series(p, bare):
    out = []
    if not os.path.exists(p): return out
    for ln in open(p):
        c = ln.rstrip("\n").split("\t")
        try:
            if bare: out.append((float(c[0]), float(c[2]), float(c[3])))
            else: out.append((float(c[0]), float(c[1]), float(c[2])))
        except (ValueError, IndexError): pass
    return out
def at(tr, t):
    i = b = None
    for r in tr:
        if r[0] > t: break
        if r[1] == r[1] and abs(r[1]) < 1e30: i = r[1]
        if r[2] == r[2] and abs(r[2]) < 1e30: b = r[2]
    return i, b
def f(i, b):
    if i is None: return "no point" + ("" if b is None else ", bound %.6g" % b)
    if b is None: return "%.6g" % i
    return "%.6g / %.3f%%" % (i, 100.0 * (i - b) / max(1.0, abs(i)))
print("| instance | size | engine | 2 s | 10 s | 60 s | first incumbent s | within 1% of the best known s |")
print("|---|---|---|---|---|---|---|---|")
for t in ("edge16", "hard16", "edge64", "hard64"):
    D = "%s/%s" % (F, t)
    size = open(D + "/fused_mip.size.txt").read().split(" families")[0].strip() if os.path.exists(D + "/fused_mip.size.txt") else "-"
    tw = TW.get(TAGS.get(t), {}); best = tw.get("opt") if tw.get("opt") is not None else tw.get("inc")
    for name, p, b in (("CBC-bare", D + "/bare.trace.tsv", True), ("CBC (full)", D + "/cbc.trace.tsv", False), ("HiGHS", D + "/highs.trace.tsv", False)):
        tr = series(p, b)
        first = next((r[0] for r in tr if r[1] == r[1] and abs(r[1]) < 1e30), None)
        one = next((r[0] for r in tr if best is not None and r[1] == r[1] and r[1] <= best * 1.01), None)
        print("| %s | %s | %s | %s | %s | %s | %s | %s |" % (t, size, name, f(*at(tr, 2)), f(*at(tr, 10)), f(*at(tr, 60)), "-" if first is None else "%.2f" % first, "-" if one is None else "%.2f" % one))
