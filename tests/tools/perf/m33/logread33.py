#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
"""Read a CBC CLI or HiGHS CLI log into one row, and (with --trace) the gap trajectory.
   logread33.py cbc|highs <log> <wall s>              -> status objective bound gap_rel seconds nodes first_s first_obj
   logread33.py --trace cbc|highs <log>               -> t_s incumbent bound, one line per log record that names them
"""
import math, re, sys

NUM = r"[-+]?(?:\d+\.?\d*(?:[eE][-+]?\d+)?|inf|Inf|nan)"


def tonum(x):
    try:
        return float(str(x).replace("%", ""))
    except ValueError:
        return float("nan")


def trace_cbc(lines):
    """CBC's progress: `Cbc0012I Integer solution of X found by H after I iterations and N nodes (T seconds)`,
    `Cbc0004I Integer solution of X found after I iterations and N nodes (T seconds)`,
    `Cbc0010I After N nodes, M on tree, UB best solution, best possible LB (T seconds)`."""
    out, inc, lb, nodes = [], float("nan"), float("nan"), 0
    for ln in lines:
        m = re.search(r"Integer solution of (%s) found.* after \d+ iterations and (\d+) nodes \((%s) seconds\)" % (NUM, NUM), ln)
        if m:
            inc = tonum(m.group(1)); nodes = int(m.group(2))
            out.append((tonum(m.group(3)), inc, lb, nodes, "incumbent"))
            continue
        m = re.search(r"After (\d+) nodes, \d+ on tree, (%s) best solution, best possible (%s) \((%s) seconds\)" % (NUM, NUM, NUM), ln)
        if m:
            nodes = int(m.group(1)); ub = tonum(m.group(2)); lb = tonum(m.group(3))
            if ub < 1e49: inc = ub
            out.append((tonum(m.group(4)), inc, lb, nodes, "tick"))
            continue
    return out


def trace_highs(lines):
    """HiGHS's MIP table: `Src Proc. InQueue Leaves Expl. BestBound BestSol Gap Cuts InLp Confl. LpIters Time`; a row with a
    letter in the Src column is a new incumbent."""
    out, seen = [], False
    for ln in lines:
        if "BestBound" in ln and "BestSol" in ln:
            seen = True
            continue
        if not seen:
            continue
        if ln.strip().startswith("Solving report"):
            break
        t = ln.split()
        if len(t) < 12 or not t[-1].endswith("s"):
            continue
        src = None
        if not t[0].replace(".", "").isdigit():
            src, t = t[0], t[1:]
        if len(t) != 12 or not t[3].endswith("%"):
            continue
        try:
            nodes = int(t[0]); bb = tonum(t[4]); bs = tonum(t[5]); sec = tonum(t[11][:-1])
        except ValueError:
            continue
        out.append((sec, bs if math.isfinite(bs) else float("nan"), bb, nodes, "incumbent" if src else "tick"))
    return out


def main():
    a = sys.argv[1:]
    if a[0] == "--trace":
        kind, path = a[1], a[2]
        lines = open(path, errors="replace").read().splitlines()
        for r in (trace_cbc(lines) if kind == "cbc" else trace_highs(lines)):
            print("%.3f\t%.10g\t%.10g\t%d\t%s" % r)
        return 0
    kind, path, wall = a[0], a[1], tonum(a[2])
    txt = open(path, errors="replace").read()
    lines = txt.splitlines()
    status, obj, bound, nodes, secs, first_s, first_obj = "unknown", float("nan"), float("nan"), -1, wall, float("nan"), float("nan")
    if kind == "cbc":
        tr = trace_cbc(lines)
        inc = [r for r in tr if r[4] == "incumbent"]
        if inc: first_s, first_obj = inc[0][0], inc[0][1]
        m = re.search(r"^Result - (.*)$", txt, re.M)
        res = m.group(1).strip() if m else ""
        status = {"Optimal solution found": "optimal", "Stopped on time limit": "time_limit",
                  "Problem proven infeasible": "infeasible"}.get(res, res.replace(" ", "_") or "unknown")
        m = re.search(r"^Objective value:\s+(%s)" % NUM, txt, re.M)
        if m: obj = tonum(m.group(1))
        m = re.search(r"^Lower bound:\s+(%s)" % NUM, txt, re.M)
        if m: bound = tonum(m.group(1))
        m = re.search(r"^Enumerated nodes:\s+(\d+)", txt, re.M)
        if m: nodes = int(m.group(1))
        if status == "optimal" and bound != bound: bound = obj
    else:
        tr = trace_highs(lines)
        inc = [r for r in tr if math.isfinite(r[1])]
        if inc: first_s, first_obj = inc[0][0], inc[0][1]
        m = re.search(r"^\s*Status\s+(.+)$", txt, re.M)
        res = m.group(1).strip() if m else ""
        status = {"Optimal": "optimal", "Time limit reached": "time_limit", "Infeasible": "infeasible"}.get(res, res.replace(" ", "_") or "unknown")
        m = re.search(r"^\s*Primal bound\s+(%s)" % NUM, txt, re.M)
        if m: obj = tonum(m.group(1))
        m = re.search(r"^\s*Dual bound\s+(%s)" % NUM, txt, re.M)
        if m: bound = tonum(m.group(1))
        m = re.search(r"^\s*Nodes\s+(\d+)", txt, re.M)
        if m: nodes = int(m.group(1))
        m = re.search(r"^\s*Timing\s+(%s)" % NUM, txt, re.M)
        if m and wall <= 0: secs = tonum(m.group(1))
    rel = (obj - bound) / max(1.0, abs(obj)) if (obj == obj and bound == bound) else float("nan")
    print("%s\t%.10f\t%.10f\t%.6e\t%.3f\t%d\t%.3f\t%.10g" % (status, obj, bound, rel, secs, nodes, first_s, first_obj))
    return 0


if __name__ == "__main__":
    sys.exit(main())
