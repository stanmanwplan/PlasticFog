#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
"""A PUBLISHED POINT AGAINST THE MONOLITH (tools only). The run's decoded root point (evidence/<label>_probe/root_point.tsv:
MLAM$<mid>$<tag> = 1) names each leaf's plan through m<mid>/lv1_dec.data; the plans are pinned in the twin's own LP
(inst/<id>/.mono/mono.lp) and HiGHS solves what is left. Infeasible, or a value different from the published one, is a fault.
    ptcheck33.py <label> [...]
Prints: label instance plans_named leaves published monolith_value status."""
import json, os, re, subprocess, sys
M = (os.environ.get("PF_E2E_M33_DIR") or sys.exit("%s: PF_E2E_M33_DIR names the measurement's directory" % os.path.basename(__file__)))
H = os.path.expanduser("~/dev/vendor/install/highs/bin/highs")
def runrow(l):
    hdr, row = None, None
    for ln in open(M + "/runs.tsv"):
        c = ln.rstrip("\n").split("\t")
        if c[0] == "instance": hdr = c
        elif len(c) > 8 and c[8] == l: row = c
    return dict(zip(hdr, row)) if row else {}
def main():
    for l in sys.argv[1:]:
        r = runrow(l); iid = r.get("instance")
        if not iid: print(l, "no row"); continue
        I = os.path.join(M, "inst", iid)
        pt = os.path.join(M, "evidence", l + "_probe", "root_point.tsv")
        if not os.path.exists(pt): print(l, "no decoded point"); continue
        dec = {}
        leaves = {}
        for md in os.listdir(I):
            if not re.match(r"m\d+$", md): continue
            for fn in os.listdir(os.path.join(I, md)):
                if fn.endswith("_dec.data"):
                    for ln in open(os.path.join(I, md, fn)):
                        if ln.startswith("#") or not ln.strip(): continue
                        m, tag, src, key = ln.split()[:4]
                        dec[(m, tag)] = (src, key)
                        leaves.setdefault(src, []).append(key)
        chosen = {}
        for ln in open(pt):
            c = ln.split()
            mm = re.match(r'"?MLAM\$(\d+)\$(\w+?)"?$', c[0])
            if mm and float(c[1]) > 0.5:
                s, k = dec[(mm.group(1), mm.group(2))]
                chosen.setdefault(s, []).append(k)
        bad = [s for s in leaves if len(chosen.get(s, [])) != 1]
        lp = open(os.path.join(I, ".mono", "mono.lp")).read()
        names = set(re.findall(r'LAMq\$(\d+)\$(\w+)', lp))
        # bounds: every LAM pinned by adding one row each, the file's own sections untouched
        rows = []
        for s, k in names:
            v = 1 if chosen.get(s, [None])[0] == k else 0
            rows.append(" fx_%s_%s: LAMq$%s$%s = %d" % (s, k, s, k, v))
        sec = re.search(r'^(Bounds|bounds)\s*$', lp, re.M)
        fixed = lp[:sec.start()] + "\n".join(rows) + "\n" + lp[sec.start():]
        wd = os.path.join(M, "work", "ptcheck"); os.makedirs(wd, exist_ok=True)
        f = os.path.join(wd, l + ".lp"); open(f, "w").write(fixed)
        out = subprocess.run([H, "--model_file", f, "--time_limit", "120"], capture_output=True, text=True, cwd=wd).stdout
        os.remove(f)
        st = re.search(r"^\s*Status\s+(.+)$", out, re.M); pb = re.search(r"^\s*Primal bound\s+(\S+)", out, re.M)
        if pb is None: pb = re.search(r"Objective value\s*:\s*(\S+)", out)
        ms = re.search(r"Model status\s*:\s*(.+)", out)
        e = json.load(open(os.path.join(M, "evidence", l, "results.json"))); o = e.get("overall", e)
        print("%s\t%s\tplans=%d leaves=%d not_one=%d\tpublished=%r\tmonolith=%s\t%s" % (l, iid, sum(len(v) for v in chosen.values()), len(leaves), len(bad), o.get("objectiveValue"), pb.group(1) if pb else "-", (st.group(1) if st else (ms.group(1) if ms else "?")).strip()))
if __name__ == "__main__":
    main()
