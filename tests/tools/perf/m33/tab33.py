#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
"""THE TABLES, generated from the runs' own records (runs.tsv, evidence/<label>/..., search/, direct/), never typed.
  tab33.py <section> [...]   sections: first frontier b traj r3 three cert mids c z gpu all
Scored by tools/score33.py against oracle/twins.tsv."""
import glob, gzip, json, math, os, re, statistics, subprocess, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import score33
M = (os.environ.get("PF_E2E_M33_DIR") or sys.exit("%s: PF_E2E_M33_DIR names the measurement's directory" % os.path.basename(__file__)))
PY = ["env", "-u", "LD_PRELOAD", sys.executable, "-I"]
TAGS = {}
for ln in open(M + "/tools/hosted33.tsv"):
    if ln.strip() and not ln.startswith("#"):
        t, r = ln.split()[:2]; TAGS[t] = r
INST = ["easy16", "edge16", "hard16", "easy64", "edge64", "hard64"]
ARMS = ["fixed", "mipm", "mipa10", "mipa60", "mipah"]
ARMNAME = {"fixed": "FIXED", "mipm": "MIP-MIDS", "mipa10": "MIP-ALL-10", "mipa60": "MIP-ALL-60", "mipah": "MIP-ALL-H"}
TW = score33.twins()

def kv(line):
    return {m.group(1): m.group(2) for m in re.finditer(r'(\S+?)=(\S*)', line)}
def fl(x, d=float("nan")):
    try: return float(x)
    except Exception: return d
def ok(x): return isinstance(x, (int, float)) and x == x and abs(x) != float("inf")
def fmt(x, nd=1):
    if isinstance(x, str): return x
    if x is None or not ok(x): return "-"
    if x != 0 and (abs(x) >= 1e6 or abs(x) < 1e-3): return "%.3e" % x
    return ("%%.%df" % nd % x).rstrip("0").rstrip(".") if nd else "%d" % round(x)
def f17(x): return "-" if (x is None or not ok(x)) else repr(float(x))
def pct(x): return "-" if (x is None or not ok(x)) else ("%.3f%%" % (100.0 * x))
def table(h, rows):
    out = ["| " + " | ".join(str(c) for c in h) + " |", "|" + "---|" * len(h)]
    for r in rows: out.append("| " + " | ".join(str(c) for c in r) + " |")
    return "\n".join(out)
def med(v):
    v = [x for x in v if ok(x)]
    return statistics.median(v) if v else float("nan")
def relgap(inc, bnd):
    if inc is None or bnd is None or not ok(inc) or not ok(bnd): return None
    return (inc - bnd) / max(1.0, abs(inc))

class Run:
    def __init__(self, label):
        self.label = label
        self.E = E = os.path.join(M, "evidence", label)
        self.cat, self.d = score33.outcome(label, TW)
        self.exists = os.path.isdir(E)
        self.status, self.proof = self.d.get("status"), self.d.get("proof")
        self.obj, self.bound, self.gap = self.d.get("objective"), self.d.get("bestBound"), self.d.get("gap")
        self.wall = fl(self.d.get("wall_s")); self.rounds = self.d.get("rounds")
        self.env = {}
        p = os.path.join(E, "results.json")
        self.diags = []
        if os.path.exists(p):
            try:
                d = json.load(open(p)); o = d.get("overall", d); self.diags = o.get("diagnostics") or []
                self.errs = o.get("serviceErrors") or []
            except Exception: self.errs = []
        else: self.errs = []
        self.certified = any("certified_mip" in str(x) for x in self.diags)
        self.sub_s = self.standup_s = float("nan"); self.launch = float("nan")
        for name in ("run_document_tail.txt", "summary.txt"):
            q = os.path.join(E, name)
            if not os.path.exists(q): continue
            t = open(q, errors="replace").read()
            m = re.search(r'PF_APP_LAUNCH app_launch_ms=(\d+)', t)
            if m:
                self.launch = int(m.group(1)) / 1000.0
                if os.path.exists(p): self.sub_s = os.path.getmtime(p) - self.launch
            m = re.search(r'standup_ms=(\d+)', t)
            if m: self.standup_s = int(m.group(1)) / 1000.0
        self.m = {}   # stream -> list of kv dicts per record kind
        self.mips, self.camps, self.ints, self.rz, self.creply, self.acc, self.ref, self.ccheck, self.gathered, self.fused, self.loops, self.held = [], [], [], [], [], [], [], [], [], [], [], []
        self.running = []
        for f in sorted(glob.glob(os.path.join(E, "rmp*.m26.gz"))):
            stream = os.path.basename(f).split(".")[0]
            for line in gzip.open(f, "rt", errors="replace"):
                d = None
                if line.startswith("PF_ORACLE_INTEGER event=mip "): d = kv(line); d["_s"] = stream; self.mips.append(d)
                elif line.startswith("PF_ORACLE_STEP event=campaign"): d = kv(line); d["_s"] = stream; self.camps.append(d)
                elif line.startswith("PF_ORACLE_INTEGER event=campaign"): d = kv(line); d["_s"] = stream; self.ints.append(d)
                elif line.startswith("PF_ORACLE_INTEGER event=round_zero"): d = kv(line); d["_s"] = stream; self.rz.append(d)
                elif line.startswith("PF_ORACLE_CONFIRM event=reply"): d = kv(line); d["_s"] = stream; self.creply.append(d)
                elif line.startswith("PF_ORACLE_CONFIRM event=check"): self.ccheck.append(kv(line))
                elif line.startswith("PF_SUBTREE_MODEL event=gathered"): self.gathered.append(kv(line))
                elif line.startswith("PF_SUBTREE_MODEL event=fused"): self.fused.append(kv(line))
        for f in sorted(glob.glob(os.path.join(E, "rmp*.m28.gz"))):
            for line in gzip.open(f, "rt", errors="replace"):
                if line.startswith("PF_POINT_ACCEPT event=incumbent_accepted"): self.acc.append(kv(line))
                elif line.startswith("PF_POINT_ACCEPT event=incumbent_refused"): self.ref.append(kv(line))
                elif line.startswith("PF_REASK_LOOP_STOP event=stop"): self.loops.append(kv(line))
                elif line.startswith("PF_HELD_ROUND_STOP event=stop"): self.held.append(kv(line))
        p = os.path.join(E, "rootstamp.tsv.gz")
        self.stamped = []
        if os.path.exists(p):
            try:
                for line in gzip.open(p, "rt", errors="replace"):
                    t, _, rest = line.partition("\t")
                    self.stamped.append((fl(t), rest))
            except Exception:
                pass
        self.exit = self.d.get("exit")
        self.app_exit = "?"
        p = os.path.join(E, "run_document_tail.txt")
        if os.path.exists(p):
            m = re.search(r"app exit(?:ed with)?:? '(\d+)'", open(p, errors="replace").read())
            if m: self.app_exit = m.group(1)
        self.peak = "-"
        p = os.path.join(M, "logs", "one_%s.log" % label)
        if os.path.exists(p):
            t = open(p, errors="replace").read()
            m = re.search(r"peak_resident_kb=(\d+)", t)
            if m: self.peak = "%.1f" % (int(m.group(1)) / 1048576.0)
            m = re.search(r"peak_pss_kb=(\d+)", t)
            if m and int(m.group(1)) > 0: self.peak += " (PSS %.1f)" % (int(m.group(1)) / 1048576.0)
    def traj(self):
        """(t from submission, incumbent, bound, round, kind), from the stamped root records."""
        out = []
        for t, line in self.stamped:
            if line.startswith("PF_ORACLE_INTEGER event=round_zero"):
                d = kv(line)
                out.append((t - self.launch, fl(d.get("incumbent")), fl(d.get("bound")), 0, "round_zero"))
            elif line.startswith("PF_ERROR_BOUND event=running"):
                d = kv(line)
                inc = fl(d.get("checked_incumbent")) if d.get("checked_incumbent") not in (None, "none") else float("nan")
                out.append((t - self.launch, inc, fl(d.get("bound")), int(fl(d.get("round"), 0)), "running"))
        return out

CACHE = {}
def R(l):
    if l not in CACHE: CACHE[l] = Run(l)
    return CACHE[l]
def have(l): return os.path.isdir(os.path.join(M, "evidence", l)) and bool(score33.runrow(l))
def lab(arm, tag, o1=False):
    # a measured row re-run after a named stop: the re-run is the cell's row; the stopped row stays in FIRST
    if not o1 and have("r2_%s_%s" % (arm, tag)): return "r2_%s_%s" % (arm, tag)
    return "%s%s_%s%s" % ("c_" if o1 else "r_", arm, tag, "_o1" if o1 else "")

def direct():
    d = {}
    p = M + "/direct/direct.tsv"
    if os.path.exists(p):
        for ln in open(p):
            c = ln.rstrip("\n").split("\t")
            if len(c) >= 9:
                kind = "cbc" if c[1].startswith("cbc") else "highs"
                d[(c[0], kind)] = dict(status=c[2], obj=fl(c[3]), bound=fl(c[4]), gap=fl(c[5]), secs=fl(c[6]), nodes=c[7], first_s=fl(c[8]), first=fl(c[9]) if len(c) > 9 else float("nan"))
    return d

def trace_direct(tag, kind):
    p = os.path.join(M, "direct", tag, kind + ".trace.tsv")
    out = []
    if os.path.exists(p):
        for ln in open(p):
            c = ln.rstrip("\n").split("\t")
            if len(c) >= 3: out.append((fl(c[0]), fl(c[1]), fl(c[2])))
    return out

def at_time(tr, t):
    """The last (incumbent, bound) known at time t in a (t, inc, bnd, ...) series; incumbent and bound each carried forward."""
    inc = bnd = None
    for r in tr:
        if r[0] > t: break
        if ok(r[1]): inc = r[1]
        if ok(r[2]) and abs(r[2]) < 1e30: bnd = r[2]
    return inc, bnd

def proof_time(r):
    if r.status == "optimal" and r.proof in ("proven", "proven_under_contract"): return r.sub_s   # the contract's word is a proof word
    return None

# -- sections ------------------------------------------------------------------------------------
def sec_first():
    L = sorted(set(x for x in (os.path.basename(p) for p in glob.glob(M + "/evidence/*")) if have(x) and not x.endswith("_probe") and re.match(r"(b_|r_|r2_|c_|x_|z_)", x)))
    rows, cnt = [], {}
    for l in L:
        r = R(l); cnt[r.cat.split(" (")[0]] = cnt.get(r.cat.split(" (")[0], 0) + 1
        refused = sum(1 for d in r.ints if d.get("incumbent_where") == "fused_point_refused")
        decl = sum(int(fl(d.get("plans_declined"), 0)) for d in r.ints); lost = sum(int(fl(d.get("plans_confirm_lost"), 0)) for d in r.ints)
        flag = []
        if not r.cat.startswith("CORRECT") and not r.cat.startswith("HONEST-BOUND"): flag.append(r.cat)
        if refused: flag.append("refused fused point x%d" % refused)
        if decl: flag.append("declined x%d" % decl)
        if lost: flag.append("confirm lost x%d" % lost)
        if r.errs: flag.append("serviceErrors")
        if r.loops: flag.append("reask_loop x%d" % len(r.loops))
        if r.held: flag.append("held stop")
        if flag: rows.append([l, r.cat, "%s/%s" % (r.status, r.proof), f17(r.obj), f17(r.bound), "; ".join(flag)])
    print("Categories over %d runs: %s." % (len(L), ", ".join("%s %d" % kv_ for kv_ in sorted(cnt.items()))))
    cert = [R(l) for l in L if R(l).certified]
    print("\n`proof=certified_mip` on %d envelopes: %s." % (len(cert), "; ".join("%s %s" % (r.label, f17(r.obj)) for r in cert) or "none"))
    print("\nFused points refused %d; plans confirmed %d, declined %d, lost %d; reask stops %d; held stops %d; service errors on %d envelopes; probes failing %d." % (
        sum(1 for l in L for d in R(l).ints if d.get("incumbent_where") == "fused_point_refused"),
        sum(int(fl(d.get("plans_confirmed"), 0)) for l in L for d in R(l).ints),
        sum(int(fl(d.get("plans_declined"), 0)) for l in L for d in R(l).ints),
        sum(int(fl(d.get("plans_confirm_lost"), 0)) for l in L for d in R(l).ints),
        sum(len(R(l).loops) for l in L), sum(len(R(l).held) for l in L), sum(1 for l in L if R(l).errs),
        sum(1 for l in L if "NOT realizable" in str(R(l).d.get("probe")) and not re.search(r"\b0 of \d+ subtrees", str(R(l).d.get("probe"))))))
    if rows:
        print(); print(table(["run", "category", "status/proof", "objective", "bestBound", "why it is here"], rows))
    # the correction's own check: a whole-search bound cannot fall (the first binary against the corrected one)
    def drops(l):
        vals = []
        for _, ln in R(l).stamped:
            if ln.startswith("PF_ERROR_BOUND event=running"):
                d = kv(ln)
                if d.get("bound_valid") == "1": vals.append(fl(d.get("bound")))
        return sum(1 for a, b in zip(vals, vals[1:]) if b < a - 1e-6 * max(1.0, abs(a))), len(vals)
    fb = [l for l in L if l.startswith("b_")]; nb = [l for l in L if not l.startswith("b_")]
    print("\nThe running bound falling between records (it may not): first binary, %d falls over %d records on %d runs; fixed binary, %d falls over %d records on %d runs%s." % (
        sum(drops(l)[0] for l in fb), sum(drops(l)[1] for l in fb), len(fb), sum(drops(l)[0] for l in nb), sum(drops(l)[1] for l in nb), len(nb),
        "".join(": %s %d" % (l, drops(l)[0]) for l in nb if drops(l)[0])))
    # DIP's candidates refused at the root, by the refusal's reason
    why = {}
    for l in nb:
        for d in R(l).ref:
            w = re.sub(r"block\d+:child\d+", "blockN", d.get("where", "?")); w = re.sub(r"resid=[^;]*;?", "", w); w = re.sub(r"eligible=\d+", "eligible", w)
            w = re.sub(r"[0-9]+", "#", w)
            why[w] = why.get(w, 0) + 1
    print("\nDIP's candidate points refused by the point check on the fixed binary, every master's, by reason: %s." % ("; ".join("%s x%d" % (k[:70], v) for k, v in sorted(why.items(), key=lambda x: -x[1])[:6]) or "none"))
    cert = [R(l) for l in L if R(l).certified]
    if cert:
        worst = 0.0
        for r in cert:
            tw = TW.get(r.d.get("instance"), {})
            if tw.get("opt") is not None: worst = max(worst, abs(r.obj - tw["opt"]) / max(1.0, abs(tw["opt"])))
        print("\nWorst certified_mip objective against the twin's optimum: %.3e relative." % worst)

def row_b(l):
    r = R(l)
    return [l, "**%s**" % r.cat, "%s/%s" % (r.status, r.proof), f17(r.obj), f17(r.bound), pct(relgap(r.obj, r.bound)), r.rounds, fmt(r.sub_s), fmt(r.wall), r.peak, str(r.d.get("probe"))[:44]]
def sec_b():
    for tag in INST:
        tw = TW.get(TAGS.get(tag), {})
        print("\n**%s** `%s`: twin optimum %s, best incumbent %s, best bound %s\n" % (tag, TAGS.get(tag), f17(tw.get("opt")), f17(tw.get("inc")), f17(tw.get("bnd"))))
        rows = [row_b(lab(a, tag)) for a in ARMS if have(lab(a, tag))]
        D = direct()
        for k in ("cbc", "highs"):
            x = D.get((tag, k))
            if x: rows.append(["DIRECT %s" % k.upper(), "-", x["status"], f17(x["obj"]), f17(x["bound"]), pct(relgap(x["obj"], x["bound"])), "nodes " + x["nodes"], fmt(x["secs"]), fmt(x["secs"]), "-", "-"])
        print(table(["run", "category", "status/proof", "objective", "bestBound", "gap", "root rounds", "submission to end s", "wall s", "peak GB", "probe"], rows))

def sec_mids():
    rows = []
    for tag in INST:
        for a in ARMS:
            l = lab(a, tag)
            if not have(l): continue
            r = R(l)
            mids = [d for d in r.mips if d.get("service") != "1038" and d.get("campaign") != "root"]
            root = [d for d in r.mips if d.get("campaign") == "root"]
            ms = [fl(d.get("ms")) for d in mids]; nodes = [fl(d.get("nodes")) for d in mids]
            st = {}
            for d in mids: st[d.get("status")] = st.get(d.get("status"), 0) + 1
            rt = root[0] if root else {}
            cert = sum(1 for d in r.ints if d.get("certified") == "1" and d.get("campaign") != "root")
            placed = sum(1 for d in r.ints if d.get("placed") == "1" and d.get("campaign") != "root")
            rows.append([l, "%s x %s, %s int, %s nnz" % (mids[0].get("rows"), mids[0].get("cols"), mids[0].get("ints"), mids[0].get("nnz")) if mids else "-", len(mids), " ".join("%s:%d" % kv_ for kv_ in sorted(st.items())) or "-", fmt(med(ms), 1), fmt(max(ms) if ms else None, 1), fmt(sum(ms) / 1000.0 if ms else None, 1), fmt(med(nodes), 0), "%d of %d" % (cert, placed),
                         "%s, %s ms, %s nodes" % (rt.get("status"), fmt(fl(rt.get("ms")), 0), rt.get("nodes")) if rt else "-"])
    print(table(["run", "a mid's MIP", "mid MIPs", "status", "ms median", "ms max", "total s", "nodes median", "mid campaigns certified", "the root's MIP"], rows))

def sec_traj():
    T = (0, 10, 30, 60, 120, 300, 600, 900, 1200)
    for tag in ("edge16", "hard16", "edge64", "hard64"):
        cap = 900 if tag.endswith("16") else 1200
        pts = [t for t in T if t <= cap]
        rows = []
        for a in ("mipa10", "mipah", "mipa60", "mipm", "fixed"):
            l = lab(a, tag)
            if not have(l): continue
            r = R(l); tr = r.traj()
            cells = []
            for t in pts:
                i, b = at_time(tr, t)
                cells.append(("%s / %s" % (fmt(i, 0), pct(relgap(i, b)))) if i is not None else (("none / bound %s" % fmt(b, 0)) if b is not None else "-"))
            rows.append([ARMNAME[a]] + cells + ["%s / %s at %s s" % (fmt(r.obj, 0), pct(relgap(r.obj, r.bound)), fmt(r.sub_s, 0))])
        for k in ("cbc", "highs"):
            tr = trace_direct(tag, k)
            if tr:
                cells = []
                for t in pts:
                    i, b = at_time(tr, t)
                    cells.append("%s / %s" % (fmt(i, 0), pct(relgap(i, b))) if i is not None or b is not None else "-")
                x = direct().get((tag, k), {})
                rows.append(["DIRECT " + k.upper()] + cells + ["%s / %s at %s s" % (fmt(x.get("obj"), 0), pct(relgap(x.get("obj"), x.get("bound"))), fmt(x.get("secs"), 0))])
        print("\n**%s**: incumbent / gap at seconds from submission (DIRECT: from its own start; it has no stand-up; `-`: nothing known yet)\n" % tag)
        print(table(["arm"] + ["%d s" % t for t in pts] + ["the end"], rows))
    print("\nRound-zero records (the capped root):\n")
    rows = []
    for tag in INST:
        for a in ("mipa10", "mipah", "mipa60"):
            l = lab(a, tag)
            if not have(l): continue
            r = R(l)
            root = [d for d in r.mips if d.get("campaign") == "root"]
            z = [d for d in r.rz if d.get("campaign") == "root"]
            i = [d for d in r.ints if d.get("campaign") == "root"]
            rows.append([l, root[0].get("status") if root else "-", fmt(fl(root[0].get("ms")), 0) if root else "-", root[0].get("nodes") if root else "-", f17(fl(root[0].get("polished"))) if root else "-", f17(fl(root[0].get("bound"))) if root else "-", pct(fl(root[0].get("gap_rel"))) if root else "-",
                         "%s / %s / %s" % (i[0].get("plans_confirmed"), i[0].get("plans_declined"), i[0].get("plans_confirm_lost")) if i else "-", i[0].get("incumbent_accepted") if i else "-", i[0].get("certified") if i else "-", root[0].get("mip_capped_no_point", "0") if root else "-"])
    print(table(["run", "root MIP status", "ms", "nodes", "polished", "MIP bound", "gap at round 0", "plans confirmed / declined / lost", "point accepted", "certified", "capped_no_point"], rows))

def sec_mech():
    """How the gap closed: the compact LP, the MIP's bound, L(u*) from the first priced round, the master's bound over whole plans, branching."""
    rows = []
    for tag in INST:
        for a in ("mipa10", "mipah", "mipa60", "mipm", "fixed"):
            l = lab(a, tag)
            if not have(l): continue
            r = R(l)
            c = [d for d in r.camps if d.get("campaign") == "root"]
            root = [d for d in r.mips if d.get("campaign") == "root"]
            run = [x for x in r.stamped if x[1].startswith("PF_ERROR_BOUND event=running")]
            def bound_at(rd):
                v = None
                for _, ln in run:
                    d = kv(ln)
                    if int(fl(d.get("round"), 0)) <= rd: v = fl(d.get("bound"))
                return v
            ce = {}
            p = os.path.join(r.E, "rmp.gaptrace.gz")
            if os.path.exists(p):
                for ln in gzip.open(p, "rt", errors="replace"):
                    if ln.startswith("PF_TEST_GAP_TRACE event=campaign_end"): ce = kv(ln)
            rows.append([l, fmt(fl(c[0].get("fused_obj")), 0) if c and c[0].get("fused_obj") != "nan" else "-", fmt(fl(root[0].get("bound")), 0) if root else "-", fmt(fl(c[0].get("l_ustar")), 0) if c and c[0].get("l_ustar") not in (None, "nan") else "-",
                         fmt(bound_at(26), 0) if run else "-", fmt(bound_at(101), 0) if run else "-", fmt(r.bound, 0), ce.get("nodes_processed", "-"), ce.get("branched", "-"), ce.get("budget", "-"), c[0].get("phase1_rounds", "-") if c else "-", c[0].get("pricing_rounds", "-") if c else "-"])
    print(table(["run", "compact LP (fused)", "MIP bound, round 0", "L(u*), first priced round", "bound at round 26", "bound at round 101", "bound published", "nodes processed", "branched", "closed by the budget", "phase-I rounds", "pricing rounds"], rows))

def sec_node0():
    """When node 0 ended, and the bound then: the first running record at node >= 1 (the running records come every 25th round and at each new incumbent)."""
    rows = []
    for tag in ("edge16", "hard16", "edge64", "hard64"):
        for a in ("fixed", "mipm", "mipa10", "mipa60", "mipah"):
            l = lab(a, tag)
            if not have(l): continue
            r = R(l)
            last0 = None; first1 = None
            for t, ln in r.stamped:
                if not ln.startswith("PF_ERROR_BOUND event=running"): continue
                d = kv(ln)
                if d.get("node") == "0": last0 = d
                elif first1 is None: first1 = (t, d)
            rows.append([l, last0.get("round") if last0 else "-", first1[1].get("round") if first1 else "none", fmt(first1[0] - r.launch, 0) if first1 else "-", fmt(fl(first1[1].get("bound")), 0) if first1 else "-", fmt(fl(first1[1].get("node_in_process")), 0) if first1 else "-", f17(r.bound)])
    print(table(["run", "last record at node 0: round", "first record past node 0: round", "at s", "bound then", "node in process then", "bound published"], rows))

def sec_notail():
    rows = []
    for l in ("r_mipa10_hard64", "x_notail_mipa10_hard64", "r_mipm_hard64", "r_mipah_hard64"):
        if not have(l): continue
        r = R(l)
        first1 = None
        for t, ln in r.stamped:
            if ln.startswith("PF_ERROR_BOUND event=running"):
                d = kv(ln)
                if d.get("node") != "0": first1 = (t, d); break
        rows.append([l, "**%s**" % r.cat, f17(r.obj), f17(r.bound), pct(relgap(r.obj, r.bound)), r.rounds, first1[1].get("round") if first1 else "none", fmt(fl(first1[1].get("bound")), 0) if first1 else "-", fmt(r.sub_s)])
    print(table(["run", "category", "objective", "bestBound", "gap", "root rounds", "node 0 ended by round", "bound then", "submission to end s"], rows))

def best_arm(tag):
    """the first to prove CORRECTLY, else the smallest valid gap at the cap: a run the scorer calls wrong, invalid or
    impossible is no arm's best, a proof the scorer did not call correct is not a proof time, and a negative gap (a bound
    above its own incumbent) is no gap."""
    best = None
    for a in ("mipm", "mipa10", "mipa60", "mipah", "fixed"):
        l = lab(a, tag)
        if not have(l): continue
        r = R(l)
        if r.cat.split(" (")[0] in ("WRONG", "WRONG-APP", "INVALID-BOUND", "IMPOSSIBLE INCUMBENT"): continue
        pt = proof_time(r) if r.cat.startswith("CORRECT") else None
        g = relgap(r.obj, r.bound)
        if g is not None and g < 0: g = None
        key = (0, pt) if pt is not None else (1, g if g is not None else 9e9)
        if best is None or key < best[0]: best = (key, a, r)
    return best

def sec_three():
    rows = []
    for tag in INST:
        D = direct(); c, h = D.get((tag, "cbc")), D.get((tag, "highs"))
        def dc(x):
            if not x: return "-"
            # a proof by the twin's own rule: optimal AND primal = dual within 1e-9 relative
            if x["status"] == "optimal" and ok(x["obj"]) and ok(x["bound"]) \
                    and abs(x["obj"] - x["bound"]) <= 1e-9 * max(1.0, abs(x["obj"])):
                return "proof %s s" % fmt(x["secs"])
            if x["status"] == "optimal": return "optimal at gap %s, not a proof at 1e-9, %s s" % (pct(x["gap"]), fmt(x["secs"], 0))
            return "gap %s at %s s" % (pct(x["gap"]), fmt(x["secs"], 0))
        b = best_arm(tag)
        if b:
            _, a, r = b
            pt = proof_time(r)
            col = ("%s: proof %s s" % (ARMNAME[a], fmt(pt))) if pt is not None else ("%s: gap %s at %s s" % (ARMNAME[a], pct(relgap(r.obj, r.bound)), fmt(r.sub_s, 0)))
            sup = fmt(r.standup_s)
        else:
            col, sup = "-", "-"
        # the certified incumbent: MIP-ALL-H, -10, -60 at round 0
        z = []
        for a in ("mipah", "mipa10", "mipa60"):
            l = lab(a, tag)
            if have(l):
                root = [d for d in R(l).mips if d.get("campaign") == "root"]
                i = [d for d in R(l).ints if d.get("campaign") == "root"]
                if root:
                    tw = TW.get(TAGS[tag], {}); ref = tw.get("opt") if tw.get("opt") is not None else tw.get("inc")
                    gp = (fl(root[0].get("polished")) - ref) / max(1.0, abs(ref)) if ref is not None and root[0].get("polished") != "nan" else None
                    z.append("%s: %s s, %s of %s plans confirmed, %s above the %s" % (ARMNAME[a], fmt(fl(root[0].get("ms")) / 1000.0, 2), i[0].get("plans_confirmed") if i else "?", int(fl(i[0].get("plans_confirmed"), 0)) + int(fl(i[0].get("plans_declined"), 0)) if i else "?", pct(gp), "optimum" if tw.get("opt") is not None else "best known value"))
        rows.append([tag, "CBC " + dc(c) + "; HiGHS " + dc(h), col, sup, "; ".join(z) or "-"])
    print(table(["instance", "DIRECT: time to proof, or gap at the cap", "the oracle's best arm, submission to proof or gap at the cap", "stand-up s, apart", "certified incumbent at round 0"], rows))

def sec_r3():
    rows = []
    for tag in ("edge16", "hard16", "edge64", "hard64"):
        lm, la = lab("mipm", tag), lab("mipa60", tag)
        if not (have(lm) or have(la)): continue
        D = direct(); c, h = D.get((tag, "cbc")), D.get((tag, "highs"))
        def rr(l):
            if not have(l): return "-", None, None
            r = R(l); pt = proof_time(r); g = relgap(r.obj, r.bound)
            return (("proof %s s" % fmt(pt)) if pt is not None else "gap %s at %s s" % (pct(g), fmt(r.sub_s, 0))), pt, g
        sm, pm, gm = rr(lm); sa, pa, ga = rr(la)
        dtimes = [x["secs"] for x in (c, h) if x and x["status"] == "optimal"]
        pd_ = min(dtimes) if dtimes else None
        dg = [relgap(x["obj"], x["bound"]) for x in (c, h) if x]
        dg = min([g for g in dg if g is not None], default=None)
        ds = ("proof %s s" % fmt(pd_)) if pd_ is not None else "gap %s" % pct(dg)
        if pm is not None and (pa is None or pm < pa) and (pd_ is None or pm < pd_): word = "MIDS-WIN"
        elif pa is not None or pd_ is not None: word = "CENTER-WIN"
        else: word = "OPEN"
        msm = [fl(d.get("ms")) for d in R(lm).mips] if have(lm) else []
        rootms = [fl(d.get("ms")) for d in R(la).mips if d.get("campaign") == "root"] if have(la) else []
        rows.append([tag, sm, sa, ds, fmt(med(msm), 1), fmt(max(msm) if msm else None, 1), fmt(rootms[0], 0) if rootms else "-", "**%s**" % word])
    print(table(["instance", "MIP-MIDS", "MIP-ALL-60", "DIRECT (best of CBC, HiGHS)", "mid MIP ms median", "mid MIP ms max", "root MIP ms (ALL-60)", "reading"], rows))

def sec_x():
    """Added rows: the 16,4 tree (a mid the size of today's), and anything else under x_."""
    L = sorted(os.path.basename(p) for p in glob.glob(M + "/evidence/x_*") if not p.endswith("_probe") and have(os.path.basename(p)))
    rows = [row_b(l) for l in L]
    D = direct()
    for tag in sorted({t for t, _ in D if t not in INST}):
        for k in ("cbc", "highs"):
            x = D.get((tag, k))
            if x: rows.append(["DIRECT %s (%s)" % (k.upper(), tag), "-", x["status"], f17(x["obj"]), f17(x["bound"]), pct(relgap(x["obj"], x["bound"])), "nodes " + x["nodes"], fmt(x["secs"]), fmt(x["secs"]), "-", "-"])
    print(table(["run", "category", "status/proof", "objective", "bestBound", "gap", "root rounds", "submission to end s", "wall s", "peak GB", "probe"], rows))
    rows = []
    for l in L:
        r = R(l)
        mids = [d for d in r.mips if d.get("campaign") != "root"]
        ms = [fl(d.get("ms")) for d in mids]; st = {}
        for d in mids: st[d.get("status")] = st.get(d.get("status"), 0) + 1
        if mids: rows.append([l, "%s x %s, %s int" % (mids[0].get("rows"), mids[0].get("cols"), mids[0].get("ints")), len(mids), " ".join("%s:%d" % kv_ for kv_ in sorted(st.items())), fmt(med(ms), 1), fmt(max(ms), 1), fmt(sum(ms) / 1000.0, 1)])
    if rows:
        print(); print(table(["run", "a mid's MIP", "mid MIPs", "status", "ms median", "ms max", "total s"], rows))

def sec_points():
    """Every published point against the monolith (tools/ptcheck33.py)."""
    rows = []
    p = M + "/oracle/points.tsv"
    if os.path.exists(p):
        seen = {}
        for ln in open(p):
            c = ln.rstrip("\n").split("\t")
            if len(c) >= 6: seen[c[0]] = c
        for l, c in sorted(seen.items()):
            pub = fl(c[3].replace("published=", "")); mono = fl(c[4].replace("monolith=", ""))
            rows.append([l, c[2], f17(pub), f17(mono), fmt(pub - mono, 3), c[5]])
    print(table(["run", "plans named", "published", "the plans in the monolith's LP", "published less monolith", "monolith status"], rows))

def sec_hull():
    """The three bounds: the compact LP (oracle/hull, also in each MIP arm's own record), the per-leaf hull LP and the MIP on it (oracle/hull2)."""
    comp = {}
    p = M + "/oracle/hull/hull_v1.tsv"
    if os.path.exists(p):
        for ln in open(p):
            c = ln.rstrip("\n").split("\t")
            if len(c) > 3: comp[c[0]] = fl(c[2])
    rows = []
    p = M + "/oracle/hull2/hull2.tsv"
    if os.path.exists(p):
        for ln in open(p):
            c = ln.rstrip("\n").split("\t")
            if len(c) < 9: continue
            tag, iid, lph, st, obj, bnd, gp, secs = c[0], c[1], fl(c[2]), c[3], fl(c[4]), fl(c[5]), fl(c[6]), fl(c[7])
            tw = TW.get(iid, {}); ref = tw.get("opt") if tw.get("opt") is not None else tw.get("inc")
            lpc = comp.get(tag)
            size = c[-1].replace("planform ", "")
            rows.append([tag, fmt(lpc, 1), fmt(lph, 1), f17(ref), pct((ref - lpc) / max(1.0, abs(ref))) if ref is not None and lpc is not None else "-", pct((ref - lph) / max(1.0, abs(ref))) if ref is not None else "-", size, "%s %s / %s (%s), %s s" % (st, fmt(obj, 1), fmt(bnd, 1), pct(gp), fmt(secs, 0))])
    print(table(["instance", "the compact LP", "the per-leaf hull LP", "best known value", "compact LP below it", "hull LP below it", "hull form's size", "HiGHS on the hull form, 600 s"], rows))

def sec_c():
    rows = []
    for tag in ("edge64", "hard64"):
        for a in ("mipm", "mipa60"):
            for o in (False, True):
                l = lab(a, tag, o)
                if have(l): rows.append(row_b(l))
    print(table(["run", "category", "status/proof", "objective", "bestBound", "gap", "root rounds", "submission to end s", "wall s", "peak GB", "probe"], rows))

def sec_cert():
    rows = []
    for tag in INST:
        for a in ("mipa10", "mipa60", "mipah", "mipm"):
            l = lab(a, tag)
            if not have(l): continue
            r = R(l)
            res = [fl(d.get("token", "").split("resid=")[1]) if "resid=" in d.get("token", "") else float("nan") for d in r.creply]
            ms = [fl(d.get("ms")) for d in r.creply]
            ver = {}
            for d in r.creply: ver[d.get("verdict")] = ver.get(d.get("verdict"), 0) + 1
            rows.append([l, " ".join("%s:%d" % kv_ for kv_ in sorted(ver.items())) or "-", fmt(sum(ms) if ms else None, 1), fmt(med(ms), 2), fmt(max(res) if [x for x in res if ok(x)] else None, 3), len(r.acc), len(r.ref)])
    print(table(["run", "confirm replies (depth 1)", "confirm ms total", "per plan ms", "worst residual", "points accepted", "DIP candidates refused"], rows))

def sec_frontier():
    print(subprocess.run(PY + [M + "/tools/stab33.py"], capture_output=True, text=True).stdout)

def sec_z():
    p = M + "/preserved/fused/fused.tsv"
    print(open(p).read() if os.path.exists(p) else "(no fused-MIP table yet)")

def main():
    secs = sys.argv[1:] or ["first", "frontier", "b", "mids", "traj", "mech", "node0", "r3", "three", "cert", "c", "x", "hull", "points", "z"]
    if secs == ["all"]: secs = ["first", "frontier", "b", "mids", "traj", "mech", "node0", "r3", "three", "cert", "c", "x", "hull", "points", "z"]
    for s in secs:
        print("\n<!-- %s -->" % s)
        globals()["sec_" + s]()

if __name__ == "__main__":
    main()
