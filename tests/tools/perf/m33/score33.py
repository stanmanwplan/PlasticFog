#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
"""THE SCORING (as oracle20.py's), against the twin's optimum where the twin finished and against the twin's
best bound and incumbent where it did not (oracle/twins.tsv, tools/twins33.py).

  score33.py <label> [...]    -> label <TAB> category <TAB> json

Against an optimum: INVALID-BOUND (a published bound above it by more than 1e-9 relative), IMPOSSIBLE INCUMBENT (a
published objective below it by more than 1e-9 relative), CORRECT (optimal/proven at it, the probe not failing), WRONG (proven
elsewhere), CORRECT-UNPROVEN (at it, not proven), HONEST-BOUND (a non-optimal status above it, bound valid).
Without one: a bound above the twin's incumbent is INVALID-BOUND; a `proven` objective above the twin's incumbent is WRONG; an
objective below the twin's best bound is IMPOSSIBLE INCUMBENT; `proven` inside the bracket is CORRECT (twin open); a
non-optimal status inside it is HONEST-BOUND. ERROR and STOPPED name a run with no usable envelope or a watchdog's stop."""
import json, math, os, re, sys

M = os.environ.get("PF_E2E_M33_DIR", "")   # the measurement's directory; a test that imports this module names its own
TOL = 1.0e-9

def twins():
    t = {}
    p = os.path.join(M, "oracle", "twins.tsv")
    if os.path.exists(p):
        for ln in open(p):
            c = ln.rstrip("\n").split("\t")
            if c[0] in ("instance", "") or len(c) < 4:
                continue
            t[c[0]] = dict(opt=None if c[1] == "-" else float(c[1]), inc=None if c[2] == "-" else float(c[2]), bnd=None if c[3] == "-" else float(c[3]))
    return t

def runrow(label):
    hdr, row = None, None
    p = os.path.join(M, "runs.tsv")
    if not os.path.exists(p):
        return {}
    for ln in open(p):
        c = ln.rstrip("\n").split("\t")
        if c and c[0] == "instance":
            hdr = c
        elif len(c) > 8 and c[8] == label:
            row = c
    return dict(zip(hdr, row)) if (hdr and row) else {}

def envelope(label):
    p = os.path.join(M, "evidence", label, "results.json")
    try:
        d = json.load(open(p))
        o = dict(d.get("overall", d))
        if "proofStatus" not in o and "proofStatus" in d:
            o["proofStatus"] = d["proofStatus"]
        return o
    except Exception:
        return {}

def probe(label):
    p = os.path.join(M, "evidence", label + "_probe", "d4decode.md")
    if not os.path.exists(p):
        return None, "not run"
    t = open(p, errors="replace").read()
    if "Traceback" in t or "no lv1_dec" in t:
        return False, "PROBE FAILED"
    m1 = re.search(r"\*\*(\d+) leaf \(or leaves\) out of (\d+) fail", t)
    m2 = re.search(r"\*\*(\d+) of (\d+) level-2 subtrees NOT realizable", t)
    ok, bits = True, []
    if m1:
        bits.append("%s of %s leaves fail the one-plan row" % (m1.group(1), m1.group(2))); ok = ok and m1.group(1) == "0"
    if m2:
        bits.append("%s of %s subtrees NOT realizable" % (m2.group(1), m2.group(2))); ok = ok and m2.group(1) == "0"
    return (ok, "; ".join(bits)) if bits else (None, "ran, no summary")

def stopped(label):
    p = os.path.join(M, "stopped.tsv")
    if os.path.exists(p):
        for ln in open(p):
            c = ln.rstrip("\n").split("\t")
            if c and c[0] == label:
                return c[1]
    return None

def fnum(x):
    return float(x) if isinstance(x, (int, float)) and math.isfinite(x) else None

def rel(a, ref):
    return TOL * (abs(ref) if ref != 0 else 1.0)

def outcome(label, T=None):
    T = twins() if T is None else T
    r = runrow(label); env = envelope(label); inst = r.get("instance")
    tw = T.get(inst, dict(opt=None, inc=None, bnd=None))
    status = str(env.get("status") or "none"); obj = fnum(env.get("objectiveValue")); bnd = fnum(env.get("bestBound")); proof = env.get("proofStatus")
    pok, psum = probe(label)
    d = dict(label=label, instance=inst, optimum=tw["opt"], twin_incumbent=tw["inc"], twin_bound=tw["bnd"], status=status, proof=proof, objective=obj, bestBound=bnd,
             gap=fnum(env.get("gap")), rounds=env.get("rounds"), wall_s=r.get("wall_s"), exit=r.get("exit"), probe=psum)
    s = stopped(label)
    if s:
        return "STOPPED (%s)" % s, d
    if not env:
        return "ERROR (no envelope)", d
    hi = tw["opt"] if tw["opt"] is not None else tw["inc"]
    lo = tw["opt"] if tw["opt"] is not None else tw["bnd"]
    if bnd is not None and obj is not None and bnd - obj > rel(bnd, obj):
        return "INVALID-BOUND (above its own incumbent)", d
    # proofStatus `proven_under_contract` (the envelope's field `contract=app<tol>` beside it) is a proof word of its own:
    # scored CORRECT-APP or WRONG-APP at the contract's tolerance, never CORRECT.
    if proof == "proven_under_contract":
        # the contract is app<tol> (the application contract, at that tolerance) or shipped_models (a certificate over the
        # shipped models, exact for them: scored at the strict tolerance)
        contract = str(env.get("contract") or "")
        if contract == "shipped_models":
            ctol = TOL
        else:
            try: ctol = float(contract[3:]) if contract.startswith("app") else None
            except Exception: ctol = None
        if bnd is not None and hi is not None and bnd - hi > rel(bnd, hi):
            return "INVALID-BOUND", d
        if ctol is None or status != "optimal" or obj is None:
            return "WRONG-APP (no readable contract, or not optimal)", d
        if tw["opt"] is not None:
            return ("CORRECT-APP" if (abs(obj - tw["opt"]) <= ctol * max(1.0, abs(tw["opt"])) and pok is not False) else "WRONG-APP"), d
        if (hi is not None and obj - hi > ctol * max(1.0, abs(hi))) or (lo is not None and lo - obj > ctol * max(1.0, abs(lo))):
            return "WRONG-APP", d
        return ("CORRECT-APP (twin open)" if pok is not False else "WRONG-APP (probe)"), d
    if bnd is not None and hi is not None and bnd - hi > rel(bnd, hi):
        return "INVALID-BOUND", d
    if status in ("error", "none", "halted"):
        return "ERROR" + (" (bound published)" if bnd is not None else ""), d
    if obj is not None and lo is not None and lo - obj > rel(obj, lo):
        return "IMPOSSIBLE INCUMBENT", d
    if tw["opt"] is not None:
        at = obj is not None and abs(obj - tw["opt"]) <= rel(obj, tw["opt"])
        if status == "optimal" and proof == "proven":
            if at and pok is not False:
                return "CORRECT", d
            return "WRONG", d
        if at:
            return "CORRECT-UNPROVEN" + (" (no bound published)" if bnd is None else ""), d
    else:
        if status == "optimal" and proof == "proven":
            if obj is None:
                return "WRONG (a proof with no objective)", d
            if obj is not None and hi is not None and obj - hi > rel(obj, hi):
                return "WRONG", d
            return ("CORRECT (twin open)" if pok is not False else "WRONG (probe)"), d
    if status in ("iteration_limit", "time_limit", "feasible", "unknown", "optimal"):
        return "HONEST-BOUND" + (" (no bound published)" if bnd is None else "") + (" (no incumbent)" if obj is None else ""), d
    return "WRONG", d

if __name__ == "__main__":
    if not M: sys.exit("%s: PF_E2E_M33_DIR names the measurement's directory" % os.path.basename(__file__))
    T = twins()
    for lab in sys.argv[1:]:
        cat, d = outcome(lab, T)
        print("%s\t%s\t%s" % (lab, cat, json.dumps(d, sort_keys=True)))
