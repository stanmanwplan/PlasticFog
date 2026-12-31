#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
"""EXPOSURE as a transformation of the MODEL, on the reference
set's own `pf-nested-integer-v1` spec.

THE DEFINITION, applied literally and bottom-up.
For every mid `m`:
  * every integer variable of `m`'s subtree that `m`'s PARENT does not already
    see gets a COPY in `m`'s own model, linked by an equality row in `m`'s
    master to the child variable it copies (for a grandchild's variable, to the
    child mid's own copy, which exists because mids are processed deepest
    first), and the copy joins `m`'s interface -- so the parent declares it
    INTEGER with the original's bounds (the emitter declares every interface
    column of a master integer and writes its bounds as explicit rows).
  * `m`'s own integer variables that are not already in `m`'s interface simply
    JOIN the interface: a variable is its own copy, and an equality row linking
    a variable to itself is the identity. (In this format there is nothing else
    to do with them: the mid protocol reports every unblocked variable upward
    anyway, which is why the emitter's `prepare_emission_spec` otherwise
    relocates them to an auxiliary box leaf.)
  * a LEAF directly under a master needs nothing of its own: the master already
    holds the leaf's whole model (the emitter puts every leaf variable, not
    only its declared interface, in the parent's compiled master).

"THE PARENT DOES NOT ALREADY SEE IT" is decided mechanically, never by eye: a
child variable `c.v` is ALREADY SEEN iff some row of `m` is an exact one-to-one
relay of it onto one of `m`'s own interface variables -- two terms, coefficients
`a` and `-a`, sense `=`, rhs 0, so `m.u == c.v` identically. `ic07`'s `relay`
(`M.x - L.x = 0`) is such a row and `L.x` is therefore not copied; `ic14`'s
`report_cost` (`M.cost - 2 L.x = 1`) is NOT, and `L.x` is copied.

Copies carry NO cost: the objective is never touched.
"""
from __future__ import annotations

import argparse
import copy
import json
from fractions import Fraction
from pathlib import Path


def frac(v):
    if isinstance(v, (bool, float)):
        raise ValueError("exact input only")
    return Fraction(v)


def tree(spec):
    nodes = {n["id"]: n for n in spec["nodes"]}
    parent, order = {}, []

    def visit(nid):
        order.append(nid)
        for c in nodes[nid].get("children", []):
            parent[c] = nid
            visit(c)

    visit(spec["root"])
    return nodes, parent, order


def relayed(node, nid):
    """{ 'child.var' : 'own interface var' } for every exact 1-1 relay row."""
    iface = set(node.get("interface", []))
    out = {}
    for row in node.get("rows", []):
        if row["sense"] not in ("=", "=="):
            continue
        if frac(row["rhs"]) != 0:
            continue
        terms = [(k, frac(v)) for k, v in row["coeffs"].items() if frac(v) != 0]
        if len(terms) != 2:
            continue
        own = [(k, c) for k, c in terms if k.startswith(nid + ".") and k.split(".", 1)[1] in iface]
        oth = [(k, c) for k, c in terms if not k.startswith(nid + ".")]
        if len(own) != 1 or len(oth) != 1:
            continue
        (ok, oc), (xk, xc) = own[0], oth[0]
        if oc + xc == 0:
            out[xk] = ok.split(".", 1)[1]
    return out


def expose(spec, new_id, force_copy=(), skip_copy=()):
    out = copy.deepcopy(spec)
    out["id"] = new_id
    nodes, parent, order = tree(out)
    added = []  # (mid, copy_name, origin, bounds)
    # DEEPEST MID FIRST, so a grandchild's copy exists before its parent copies it.
    mids = [n for n in order if nodes[n].get("children") and n != out["root"]]
    depth = {}
    for n in order:
        depth[n] = 0 if n == out["root"] else depth[parent[n]] + 1
    for m in sorted(mids, key=lambda n: -depth[n]):
        node = nodes[m]
        iface = list(node.get("interface", []))
        # (1) m's own integer variables that the parent cannot see yet.
        for v in sorted(node["variables"]):
            if v not in iface:
                iface.append(v)
                added.append((m, v, m + "." + v, "own variable joins the interface"))
        seen = relayed(node, m)
        used = set(node["variables"]) | set(iface)
        nrow = len(node.get("rows", []))
        # (2) every integer variable below m, child order then name order.
        cands = []
        for c in node["children"]:
            ch = nodes[c]
            below = sorted(ch["variables"]) if not ch.get("children") else list(ch.get("interface", []))
            # `--force-copy` adds a child variable the exact-relay
            # rule would have skipped, and `--skip-copy` removes one it would
            # have taken. Both exist for ONE fixture, `ic07n`, which copies the
            # GENERAL integer `L.x` instead of the binary `L.b` so that the
            # theory of the gap can be tested against a copy whose own
            # realizable set has a GAP. Empty by default, so every inherited
            # variant regenerates byte-identically.
            cands.extend((c, v) for v in below
                         if ((c + "." + v) not in seen or (c + "." + v) in force_copy)
                         and (c + "." + v) not in skip_copy)
        # Two children can own the same local name (ic09's A.x and B.x). Then
        # BOTH copies carry the child id, so the published name is unambiguous
        # either way round and does not depend on which child came first.
        dup = {v for i, (_, v) in enumerate(cands) if any(v == w for j, (_, w) in enumerate(cands) if j != i)}
        for c, v in cands:
            if True:
                key = c + "." + v
                name = (c + "_" + v + "_copy") if v in dup else (v + "_copy")
                if name in used:
                    name = c + "_" + v + "_copy"
                if name in used:
                    raise ValueError("copy name collision: " + name)
                used.add(name)
                origin_node = nodes[c]
                b = origin_node["variables"][v] if v in origin_node["variables"] else None
                if b is None:
                    raise ValueError("no bounds for " + key)
                node["variables"][name] = {"lb": b["lb"], "ub": b["ub"]}
                nrow += 1
                node.setdefault("rows", []).append(
                    {"name": "expose_%s_%s" % (c, v), "coeffs": {m + "." + name: 1, key: -1},
                     "rhs": 0, "sense": "="})
                iface.append(name)
                added.append((m, name, key, "copy linked by expose_%s_%s" % (c, v)))
        node["interface"] = iface
    meta = out.setdefault("meta", {})
    meta["exposure"] = {
        "from": spec["id"],
        "definition": "Every integer decision below a mid is visible, as an integer column, to the master that mixes that mid's columns.",
        "copies": [{"mid": m, "copy": n, "origin": o, "how": h} for m, n, o, h in added],
        "cost": "copies carry no objective coefficient; only the root objective survives",
    }
    meta["intent"] = "EXPOSED VARIANT of %s. %s" % (spec["id"], meta.get("intent", ""))
    return out, added


# =====================================================================
# THE STATIC CHECK, IN PROTOTYPE.
#
# `--classify` answers, for every mid of a spec and from the DOCUMENT ALONE,
# the question nothing else in the build can answer:
# is this mid's interface set hull-closed, so that a parent accepting an
# integral mixture of its columns is accepting a point the subtree can
# realize?
#
# Two halves, and both are mechanical:
#
#   (1) THE EXACT-RELAY RULE, which is already `relayed()` above: which
#       integer variables of the subtree the parent does NOT see. A non-empty
#       set with no copy is a HIDDEN INTEGER DECISION.
#   (2) THE JOINT REALIZABLE SET of the mid's integer interface coordinates,
#       BY ENUMERATION -- `nested_oracle.enumerate_tree`, the reference set's
#       own exhaustive enumerator, projected onto the interface -- and then
#       HULL CLOSURE: are the integer points of conv(S) exactly S?
#
# HULL CLOSURE IS DECIDED EXACTLY AND WITHOUT A SOLVER. For each integer point
# z of S's bounding box, z is in conv(S) iff the system
# {lambda >= 0, sum lambda = 1, sum lambda_i s_i = z} is feasible, which is a
# rational LP feasibility question answered here by a Phase-I simplex over
# `fractions.Fraction` with Bland's rule (so it terminates). A z in conv(S)
# but not in S is a GAP, and the verdict is REFUSE naming it.
#
# THE THREE VERDICTS:
#   NOT NEEDED  no integer variable below this mid is hidden AND the mid has
#               no integer interface coordinate of its own to mix -- there is
#               nothing exposure could add.
#   EXPOSED     no hidden integer, and the joint interface set is hull-closed.
#   REFUSE      a hidden integer decision, or a hull gap, named.
# =====================================================================


def simplex_feasible(A, b):
    """Is {x >= 0 : A x = b} feasible? Exact, Phase-I simplex, Bland's rule."""
    m = len(A)
    if m == 0:
        return True
    n = len(A[0])
    # make every rhs non-negative
    T = []
    for i in range(m):
        row = list(A[i]) + [Fraction(0)] * m + [b[i]]
        if row[-1] < 0:
            row = [-v for v in row]
        row[n + i] = Fraction(1)
        T.append(row)
    cols = n + m
    basis = [n + i for i in range(m)]
    # Phase-I objective: minimize the sum of the artificials
    cost = [Fraction(0)] * n + [Fraction(1)] * m
    while True:
        # reduced costs, from the current basis
        y = [cost[basis[i]] for i in range(m)]
        red = []
        for j in range(cols):
            v = cost[j] - sum(y[i] * T[i][j] for i in range(m))
            red.append(v)
        enter = -1
        for j in range(cols):            # Bland: the lowest index that prices in
            if red[j] < 0:
                enter = j
                break
        if enter < 0:
            break
        leave, best = -1, None
        for i in range(m):
            if T[i][enter] > 0:
                ratio = T[i][-1] / T[i][enter]
                if best is None or ratio < best or (ratio == best and basis[i] < basis[leave]):
                    best, leave = ratio, i
        if leave < 0:
            return True                  # unbounded below: Phase-I value 0 reachable
        piv = T[leave][enter]
        T[leave] = [v / piv for v in T[leave]]
        for i in range(m):
            if i != leave and T[i][enter] != 0:
                f = T[i][enter]
                T[i] = [T[i][j] - f * T[leave][j] for j in range(cols + 1)]
        basis[leave] = enter
    value = sum(cost[basis[i]] * T[i][-1] for i in range(m))
    return value == 0


def in_hull(points, z):
    """Is the integer point z in conv(points)? points, z: tuples of Fraction."""
    if not points:
        return False
    p = len(z)
    A = [[pt[k] for pt in points] for k in range(p)]
    A.append([Fraction(1)] * len(points))
    b = [z[k] for k in range(p)] + [Fraction(1)]
    return simplex_feasible(A, b)


def hull_gaps(points, limit=200000):
    """The integer points of conv(points) that are not IN points."""
    if not points:
        return [], 0
    p = len(points[0])
    lo = [min(pt[k] for pt in points) for k in range(p)]
    hi = [max(pt[k] for pt in points) for k in range(p)]
    box = 1
    for k in range(p):
        box *= int(hi[k]) - int(lo[k]) + 1
    if box > limit:
        raise ValueError("bounding box of %d integer points is too large (%d)" % (p, box))
    have = set(points)
    gaps = []
    import itertools as _it
    for z in _it.product(*[range(int(lo[k]), int(hi[k]) + 1) for k in range(p)]):
        zz = tuple(Fraction(v) for v in z)
        if zz in have:
            continue
        if in_hull(points, zz):
            gaps.append(zz)
    return gaps, box


def classify(spec, oracle_module):
    """One verdict per mid. Returns a list of dicts."""
    nodes, parent, order = tree(spec)
    inst = oracle_module.Instance(spec)
    enum = oracle_module.enumerate_tree(inst)
    out = []
    for m in order:
        node = nodes[m]
        if not node.get("children") or m == spec["root"]:
            continue
        iface = list(node.get("interface", []))
        seen = relayed(node, m)
        # (1) the subtree's integer variables the parent does not see.
        hidden = []
        for c in node["children"]:
            ch = nodes[c]
            below = sorted(ch["variables"]) if not ch.get("children") else list(ch.get("interface", []))
            for v in below:
                key = c + "." + v
                if key in seen:
                    continue
                # a COPY of it in this mid's own interface counts as seen too:
                # the copy is linked by an equality row, which `relayed` finds
                # only from the mid's side, so look for the row explicitly.
                if any(r.get("name") == "expose_%s_%s" % (c, v) for r in node.get("rows", [])):
                    continue
                hidden.append(key)
        # (2) the JOINT realizable set of this mid's integer interface coords.
        symbols = [m + "." + v for v in iface]
        pts = []
        for point in enum[m]["points"]:
            pts.append(tuple(point[s] for s in symbols))
        pts = sorted(set(pts))
        verdict, why = "", ""
        gaps, box = [], 0
        # Did the exposure rewrite actually ADD anything to this mid? There are
        # three states and not two, and this is what
        # separates the second from the third: NOT NEEDED means the static
        # check proved every integer decision below this mid already visible,
        # so no copy is needed; EXPOSED means the rewrite ran and the result
        # is sound.
        copies = [r.get("name") for r in node.get("rows", [])
                  if str(r.get("name", "")).startswith("expose_")]
        if not iface:
            verdict, why = "NOT NEEDED", "this mid has no interface coordinate at all"
        elif not hidden and not pts:
            verdict, why = "REFUSE", "the subtree realizes NO integer point"
        else:
            try:
                gaps, box = hull_gaps(pts)
            except ValueError as exc:
                verdict, why = "REFUSE", "not decidable by enumeration: %s" % exc
            if not verdict:
                if hidden:
                    verdict = "REFUSE"
                    why = "hidden integer decision(s) the parent does not see: " + ", ".join(hidden)
                elif gaps:
                    verdict = "REFUSE"
                    why = ("a hull GAP: " + ", ".join(
                        "(" + ",".join(str(v) for v in g) + ")" for g in gaps[:6])
                        + " is an integer point of the convex hull that the subtree cannot realize")
                elif copies:
                    verdict = "EXPOSED"
                    why = ("the rewrite ran (%d copy row(s)); no hidden integer, "
                           "and the joint set is hull-closed" % len(copies))
                else:
                    verdict = "NOT NEEDED"
                    why = ("every integer decision below this mid is ALREADY "
                           "VISIBLE and the joint set is hull-closed, so no copy "
                           "is needed")
        out.append({"mid": m, "interface": iface, "hidden": hidden,
                    "points": pts, "gaps": gaps, "box": box,
                    "copies": copies, "verdict": verdict, "why": why})
    return out


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("spec", type=Path)
    p.add_argument("--id")
    p.add_argument("--out", type=Path)
    p.add_argument("--classify", action="store_true",
                   help="one verdict per mid, from the document alone")
    p.add_argument("--force-copy", action="append", default=[],
                   help="copy this child variable even if an exact relay already shows it "
                        "(ic07n, which overrides the exact-relay rule)")
    p.add_argument("--skip-copy", action="append", default=[],
                   help="do NOT copy this child variable (the other half of ic07n)")
    p.add_argument("--oracle-dir", type=Path, default=None,
                   help="the directory holding the reference oracle's nested_oracle.py (needed by --classify)")
    a = p.parse_args()
    spec = json.loads(a.spec.read_text())
    if a.classify:
        import sys as _sys
        if a.oracle_dir is None:
            p.error("--classify needs --oracle-dir, the directory holding the reference oracle's nested_oracle.py")
        _sys.path.insert(0, str(a.oracle_dir))
        import nested_oracle as _no
        rows = classify(spec, _no)
        print("CLASSIFY %s : %d mid(s)" % (spec["id"], len(rows)))
        for r in rows:
            print("  mid %-4s %-11s interface=%s hidden=%s points=%d gaps=%d :: %s"
                  % (r["mid"], r["verdict"], ",".join(r["interface"]) or "-",
                     ",".join(r["hidden"]) or "-", len(r["points"]), len(r["gaps"]),
                     r["why"]))
        if a.out:
            a.out.parent.mkdir(parents=True, exist_ok=True)
            a.out.write_text(json.dumps(
                {"id": spec["id"], "mids": [
                    {k: (v if k not in ("points", "gaps")
                         else [[str(x) for x in t] for t in v])
                     for k, v in r.items()} for r in rows]},
                indent=2, sort_keys=True) + "\n", encoding="utf-8")
        return 0
    if not a.id or not a.out:
        p.error("--id and --out are required unless --classify is given")
    new, added = expose(spec, a.id, force_copy=a.force_copy, skip_copy=a.skip_copy)
    a.out.parent.mkdir(parents=True, exist_ok=True)
    a.out.write_text(json.dumps(new, indent=2, sort_keys=True) + "\n", encoding="utf-8")
    if not added:
        print("EXPOSE %s -> %s : NOTHING TO EXPOSE (every integer variable below "
              "every mid is already relayed exactly to an interface variable)" % (spec["id"], a.id))
    for m, n, o, h in added:
        print("EXPOSE %s -> %s : %s gains %-14s <- %-10s (%s)" % (spec["id"], a.id, m, n, o, h))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
