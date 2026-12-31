#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
"""oracle/twins.tsv: per instance the optimum (a proof only: CBC's `Optimal solution found`, or HiGHS or the hull form with
primal = dual within 1e-9 relative), else the best incumbent and the best bound any twin reached. Sources: search/search.tsv
(cbc<limit>, highs<limit>, hull<limit> rows), direct/direct.tsv under the instance's tag (tools/hosted33.tsv), and the bare tree's
rows. Writes the table and prints it; the manifest is not opened."""
import os, re, sys
M = (os.environ.get("PF_E2E_M33_DIR") or sys.exit("%s: PF_E2E_M33_DIR names the measurement's directory" % os.path.basename(__file__)))
tags = {}
if os.path.exists(M + "/tools/hosted33.tsv"):
    for ln in open(M + "/tools/hosted33.tsv"):
        if ln.strip() and not ln.startswith("#"):
            t, r = ln.split()[:2]; tags[t] = r
seen = {}
def add(inst, src, status, obj, bound):
    d = seen.setdefault(inst, dict(opt=None, optsrc=[], optvals=[], inc=None, incsrc="-", bnd=None, bndsrc="-"))
    try: obj = float(obj)
    except ValueError: obj = float("nan")
    try: bound = float(bound)
    except ValueError: bound = float("nan")
    if obj == obj and (d["inc"] is None or obj < d["inc"]): d["inc"], d["incsrc"] = obj, src
    if bound == bound and abs(bound) < 1e30 and (d["bnd"] is None or bound > d["bnd"]): d["bnd"], d["bndsrc"] = bound, src
    if status == "optimal" and obj == obj and bound == bound and abs(obj - bound) <= 1e-9 * max(1.0, abs(obj)):
        d["optsrc"].append("%s=%.10g" % (src, obj))
        d["optvals"].append(obj)
        d["opt"] = obj if d["opt"] is None else d["opt"]
for path, mapfn in ((M + "/search/search.tsv", lambda k: k), (M + "/direct/direct.tsv", lambda k: tags.get(k.replace("direct_", ""), k))):
    if not os.path.exists(path): continue
    for ln in open(path):
        c = ln.rstrip("\n").split("\t")
        if len(c) < 5: continue
        inst, step = mapfn(c[0]), c[1]
        if step.startswith("bare"):
            add(inst, step, c[6], c[8], c[9])
        else:
            add(inst, step, c[2], c[3], c[4])
# the hull form as a MIP (tools/planform33.py, HiGHS at gap 0): the same points as the monolith, so its proof, incumbent and bound are the twin's too.
for fn, off in ((M + "/oracle/hull2/hull2.tsv", 3), (M + "/oracle/hull3/hull3.tsv", 3), (M + "/oracle/hull/hull_v1.tsv", 4)):
    if os.path.exists(fn):
        for ln in open(fn):
            c = ln.rstrip("\n").split("\t")
            if len(c) > off + 2:
                add(c[1], "hull", c[off], c[off + 1], c[off + 2])
# a run's published plans pinned in the twin's own LP (tools/ptcheck33.py): a feasible value of the monolith itself, so it is an incumbent the
# twin could have held; it can lower the incumbent a bound is judged against, and never makes an optimum.
if os.path.exists(M + "/oracle/points.tsv"):
    for ln in open(M + "/oracle/points.tsv"):
        c = ln.rstrip("\n").split("\t")
        if len(c) >= 6 and c[5].strip() == "Optimal" and "not_one=0" in c[2]:
            add(c[1], "point:" + c[0], "-", c[4].replace("monolith=", ""), "nan")
# TWO PROOFS THAT DISAGREE are no optimum: the instance keeps its incumbent and its bound, and the proofs are named as
# conflicting, whatever order they were read in
for k in seen:
    v = seen[k]["optvals"]
    if v and max(v) - min(v) > 1e-9 * max(1.0, abs(max(v, key=abs))):
        seen[k]["opt"] = None
        seen[k]["optsrc"] = ["CONFLICT:" + s for s in seen[k]["optsrc"]]
rows = ["instance\toptimum\tbest_incumbent\tbest_bound\tproofs\tincumbent_from\tbound_from"]
for k in sorted(seen):
    d = seen[k]
    rows.append("%s\t%s\t%s\t%s\t%s\t%s\t%s" % (k, "-" if d["opt"] is None else repr(d["opt"]), "-" if d["inc"] is None else repr(d["inc"]), "-" if d["bnd"] is None else repr(d["bnd"]),
                                                  ",".join(d["optsrc"]) or "-", d["incsrc"], d["bndsrc"]))
os.makedirs(M + "/oracle", exist_ok=True)
open(M + "/oracle/twins.tsv", "w").write("\n".join(rows) + "\n")
print("\n".join(rows))
