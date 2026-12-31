#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
"""Per hosted row, traj/<label>.tsv: seconds from submission, root round, node, the point-checked incumbent, the running bound, the gap, from
the root's own records as tools/gaptail33.py stamped them; DIRECT's own traces beside them under direct/<tag>/. tools only."""
import glob, gzip, os, re, sys
M = (os.environ.get("PF_E2E_M33_DIR") or sys.exit("%s: PF_E2E_M33_DIR names the measurement's directory" % os.path.basename(__file__)))
os.makedirs(M + "/traj", exist_ok=True)
n = 0
for E in sorted(glob.glob(M + "/evidence/*/rootstamp.tsv.gz")):
    d = os.path.dirname(E); lab = os.path.basename(d)
    launch = None
    for name in ("run_document_tail.txt", "summary.txt"):
        p = os.path.join(d, name)
        if os.path.exists(p):
            m = re.search(r"PF_APP_LAUNCH app_launch_ms=(\d+)", open(p, errors="replace").read())
            if m: launch = int(m.group(1)) / 1000.0
    if launch is None: continue
    rows = ["t_s\tround\tnode\tincumbent\tbound\tgap_rel\trecord"]
    try:
        for ln in gzip.open(E, "rt", errors="replace"):
            t, _, rest = ln.partition("\t")
            k = {a: b for a, b in re.findall(r"(\S+?)=(\S*)", rest)}
            if rest.startswith("PF_ERROR_BOUND event=running"):
                inc, bnd = k.get("checked_incumbent", "none"), k.get("bound", "")
                # a bound its own record marks invalid is no bound of the trajectory's
                if k.get("bound_valid", "1") != "1":
                    bnd = "-"
                rec = "running"
            elif rest.startswith("PF_ORACLE_INTEGER event=round_zero"):
                inc, bnd = k.get("incumbent", ""), k.get("bound", "")
                rec = "round_zero"
            else:
                continue
            try:
                g = (float(inc) - float(bnd)) / max(1.0, abs(float(inc)))
                g = "%.6g" % g
            except ValueError:
                g = "-"
            rows.append("%.3f\t%s\t%s\t%s\t%s\t%s\t%s" % (float(t) - launch, k.get("round", "0"), k.get("node", "0"), inc, bnd, g, rec))
    except EOFError:
        pass
    open("%s/traj/%s.tsv" % (M, lab), "w").write("\n".join(rows) + "\n"); n += 1
print(n, "trajectories")
