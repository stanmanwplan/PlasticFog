#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
"""M-33 G2: the search table, from search/search.tsv and the instances' parameter strings (tools only)."""
import collections, os, re, sys
M = (os.environ.get("PF_E2E_M33_DIR") or sys.exit("%s: PF_E2E_M33_DIR names the measurement's directory" % os.path.basename(__file__)))
rows = collections.defaultdict(dict)
for l in open(M + "/search/search.tsv"):
    c = l.rstrip("\n").split("\t")
    rows[c[0]][c[1]] = c
def bare(c):
    if c is None: return "-"
    st, g, t, n = c[6], c[10], c[11], c[12]
    if st == "optimal": return "%.1fs/%sn" % (float(t), n)
    gv = float(g) if g != "nan" else float("nan")
    return "%s %.2f%%/%sn" % ({"capped_incumbent": "gap", "capped_no_point": "NOPOINT"}.get(st, st), 100 * gv, n)
def full(c):
    if c is None: return "-"
    st, g, t, n = c[2], c[5], c[6], c[7]
    if st == "optimal": return "%.1fs/%sn" % (float(t), n)
    try: gv = 100 * float(g)
    except ValueError: gv = float("nan")
    return "%s %.3f%%/%sn" % (st[:6], gv, n)
pat = sys.argv[1] if len(sys.argv) > 1 else ""
def key(k):
    m = re.match(r"f4_d\d_c(\d+)_plan_p(\d+)_n(\d+)", k)
    t = re.search(r"_t(\d+)", k); kk = re.search(r"_k(\d+)", k); r = re.search(r"_r(\d+)", k); s = re.search(r"_s(\d+)_", k)
    leaves = {"44": 16, "88": 64, "416": 64, "164": 64, "1616": 256}.get(m.group(1), 0)
    return (leaves, m.group(1), int(m.group(2)), int(m.group(3)), int(r.group(1)) if r else 4, int(kk.group(1)) if kk else 0, int(t.group(1)) if t else 999, int(s.group(1)) if s else 0)
print("| instance | rows | cols | ints | nnz | bare 10 s | bare 60 s | CBC 600 s | HiGHS 600 s | bare first incumbent s |")
print("|---|---|---|---|---|---|---|---|---|---|")
for k in sorted(rows, key=key):
    if pat and not re.search(pat, k): continue
    r = rows[k]; b = r.get("bare10")
    b60 = r.get("bare60")
    closed = b is not None and b[6] == "optimal"
    print("| %s | %s | %s | %s | %s | %s | %s | %s | %s | %s |" % (k.replace("_ub_xp", "").replace("_plan", "").replace("_int", ""), b[2] if b else "-", b[3] if b else "-", b[4] if b else "-", b[5] if b else "-",
          bare(b), ("(closed)" if closed else bare(b60)), full(r.get("cbc600")), full(r.get("highs600")), b[15] if b else "-"))
