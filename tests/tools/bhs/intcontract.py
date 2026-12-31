#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
"""Emit independent integer-contract JSON instances as new fixtures of the ladder (tests/fixtures/bhs).

This module does not import PlasticFog's generator or oracle. Copy this file to
<PlasticFog>/tests/tools/bhs/intcontract.py, or run it in reference/ with --out.
No product files are changed. ZIMPL compilation and runtime remain external gates.
"""
from __future__ import annotations

import argparse
import copy
import hashlib
import itertools
import json
import math
import re
import shutil
import sys
from fractions import Fraction
from pathlib import Path
from typing import Any

FORMAT = "pf-nested-integer-v1"
VALUE_KEYS = ("z_IP", "z_DW_int", "z_DW_rel", "z_LP")
SCHEMA_NAME = "pf_problem_input.schema.json"


def load_json(path):
    return json.loads(Path(path).read_text(encoding="utf-8"))


def write_text(path, text):
    p = Path(path)
    p.parent.mkdir(parents=True, exist_ok=True)
    p.write_text(text, encoding="utf-8", newline="\n")


def write_json(path, obj):
    write_text(path, json.dumps(obj, indent=2, sort_keys=True, ensure_ascii=True) + "\n")


def frac(value):
    if isinstance(value, bool) or isinstance(value, float):
        raise ValueError("Use integers or exact rational strings, not bool/float")
    return Fraction(value)


def znum(value):
    q = frac(value)
    return str(q.numerator) if q.denominator == 1 else "(%s / %s)" % (q.numerator, q.denominator)


def row_integerized(row):
    co = {k: frac(v) for k, v in row["coeffs"].items() if frac(v)}
    rhs = frac(row["rhs"])
    scale = math.lcm(*(q.denominator for q in [*co.values(), rhs]))
    return {k: int(q * scale) for k, q in co.items()}, int(rhs * scale), scale


def schema_errors(instance, schema):
    """Validate the supplied schema with jsonschema, or our fail-closed fallback.

    The fallback implements every assertion keyword occurring in the supplied
    Draft 2020-12 PlasticFog schema. It rejects unknown assertion keywords rather
    than silently ignoring them. `format` is an annotation, matching jsonschema's
    default behavior without FormatChecker. It is intentionally not a general
    replacement for a standards-complete JSON Schema implementation.
    """
    try:
        import jsonschema
    except ImportError:
        return _fallback_schema_errors(instance, schema), "builtin_schema_subset (jsonschema unavailable)"
    validator = jsonschema.validators.validator_for(schema)
    validator.check_schema(schema)
    errors = sorted(validator(schema).iter_errors(instance), key=lambda e: str(list(e.path)))
    return ["/%s: %s" % ("/".join(map(str, e.path)), e.message) for e in errors], "jsonschema"


def _fallback_schema_errors(instance, root):
    annotations = {"$schema", "$id", "$defs", "title", "description", "default", "examples", "format", "$comment"}
    supported = annotations | {"$ref", "type", "const", "enum", "required", "properties", "additionalProperties", "propertyNames", "minProperties", "maxProperties", "items", "minItems", "maxItems", "uniqueItems", "minLength", "maxLength", "pattern", "minimum", "maximum", "exclusiveMinimum", "exclusiveMaximum", "allOf", "anyOf", "oneOf", "not", "if", "then", "else"}

    def check_schema(s):
        if isinstance(s, bool):
            return
        unknown = set(s) - supported
        if unknown:
            raise ValueError("Fallback schema validator cannot verify keywords: %s" % sorted(unknown))
        for k in ("properties", "$defs"):
            for sub in s.get(k, {}).values():
                check_schema(sub)
        for k in ("additionalProperties", "propertyNames", "items", "not", "if", "then", "else"):
            if k in s:
                check_schema(s[k])
        for k in ("allOf", "anyOf", "oneOf"):
            for sub in s.get(k, []):
                check_schema(sub)

    def resolve(ref):
        if not ref.startswith("#/"):
            raise ValueError("Only local schema references are supported")
        s = root
        for key in ref[2:].split("/"):
            s = s[key.replace("~1", "/").replace("~0", "~")]
        return s

    def typ(x, t):
        return {"object": lambda: isinstance(x, dict), "array": lambda: isinstance(x, list), "string": lambda: isinstance(x, str), "number": lambda: isinstance(x, (int, float)) and not isinstance(x, bool) and math.isfinite(x), "integer": lambda: isinstance(x, (int, float)) and not isinstance(x, bool) and math.isfinite(x) and x == math.floor(x), "boolean": lambda: isinstance(x, bool), "null": lambda: x is None}[t]()

    def same(a, b):
        if isinstance(a, bool) != isinstance(b, bool):
            return False
        return a == b

    def validate(x, s, p):
        if s is True:
            return []
        if s is False:
            return [p + ": false schema"]
        e = []
        if "$ref" in s:
            e.extend(validate(x, resolve(s["$ref"]), p))
        if "type" in s:
            types = s["type"] if isinstance(s["type"], list) else [s["type"]]
            if not any(typ(x, t) for t in types):
                return e + [p + ": wrong type"]
        if "const" in s and not same(x, s["const"]):
            e.append(p + ": const mismatch")
        if "enum" in s and not any(same(x, a) for a in s["enum"]):
            e.append(p + ": enum mismatch")
        for sub in s.get("allOf", []):
            e.extend(validate(x, sub, p))
        for key, n in (("anyOf", None), ("oneOf", 1)):
            if key in s:
                count = sum(not validate(x, sub, p) for sub in s[key])
                if (not count) if n is None else (count != n):
                    e.append(p + ": " + key + " mismatch")
        if "not" in s and not validate(x, s["not"], p):
            e.append(p + ": not mismatch")
        if "if" in s:
            branch = "then" if not validate(x, s["if"], p) else "else"
            if branch in s:
                e.extend(validate(x, s[branch], p))
        if isinstance(x, dict):
            for key in s.get("required", []):
                if key not in x:
                    e.append(p + ": missing " + key)
            for key in ("minProperties", "maxProperties"):
                if key in s and ((len(x) < s[key]) if key == "minProperties" else (len(x) > s[key])):
                    e.append(p + ": " + key)
            props = s.get("properties", {})
            for key, value in x.items():
                if "propertyNames" in s:
                    e.extend(validate(key, s["propertyNames"], p + "/" + key))
                if key in props:
                    e.extend(validate(value, props[key], p + "/" + key))
                elif "additionalProperties" in s:
                    e.extend(validate(value, s["additionalProperties"], p + "/" + key))
        if isinstance(x, list):
            for key in ("minItems", "maxItems"):
                if key in s and ((len(x) < s[key]) if key == "minItems" else (len(x) > s[key])):
                    e.append(p + ": " + key)
            if s.get("uniqueItems") and any(same(a, b) for i, a in enumerate(x) for b in x[:i]):
                e.append(p + ": duplicate array item")
            if "items" in s:
                for i, value in enumerate(x):
                    e.extend(validate(value, s["items"], p + "/" + str(i)))
        if isinstance(x, str):
            for key in ("minLength", "maxLength"):
                if key in s and ((len(x) < s[key]) if key == "minLength" else (len(x) > s[key])):
                    e.append(p + ": " + key)
            if "pattern" in s and re.search(s["pattern"], x) is None:
                e.append(p + ": pattern mismatch")
        if isinstance(x, (int, float)) and not isinstance(x, bool):
            for key, bad in (("minimum", lambda b: x < b), ("maximum", lambda b: x > b), ("exclusiveMinimum", lambda b: x <= b), ("exclusiveMaximum", lambda b: x >= b)):
                if key in s and bad(s[key]):
                    e.append(p + ": " + key)
        return e

    check_schema(root)
    return validate(instance, root, "")


def tree_info(spec):
    if spec.get("format") != FORMAT:
        raise ValueError("Unsupported format")
    nodes = {n["id"]: n for n in spec["nodes"]}
    if len(nodes) != len(spec["nodes"]):
        raise ValueError("duplicate node id")
    order, levels, parent = [], {}, {}
    def visit(nid, level):
        if nid in levels:
            raise ValueError("not a tree")
        node = nodes[nid]
        levels[nid] = level
        order.append(nid)
        for child in node.get("children", []):
            parent[child] = nid
            visit(child, level + 1)
    visit(spec["root"], 0)
    if len(order) != len(nodes):
        raise ValueError("unreachable node")
    sids = {nid: 11001 + i for i, nid in enumerate(order)}
    for nid, node in nodes.items():
        if not re.fullmatch(r"[A-Za-z][A-Za-z0-9_]*", nid):
            raise ValueError("Use safe node identifiers")
        for name, bounds in node["variables"].items():
            if not re.fullmatch(r"[A-Za-z][A-Za-z0-9_]*", name):
                raise ValueError("Use safe variable identifiers")
            if frac(bounds["lb"]).denominator != 1 or frac(bounds["ub"]).denominator != 1:
                raise ValueError("Integer variable bounds required")
            if frac(bounds["lb"]) > frac(bounds["ub"]):
                raise ValueError("reversed bound")
        if not set(node.get("interface", [])) <= set(node["variables"]):
            raise ValueError("interface names missing")
        if nid != spec["root"] and not node.get("interface"):
            raise ValueError("the ladder's emission needs nonempty child interfaces")
    return nodes, order, levels, parent, sids


def prepare_emission_spec(spec):
    """Relocate root-owned and hidden-mid variables to integer box leaves.

    PlasticFog's price-mid reply includes every variable outside its child
    blocks (pf_RmpService_Solver_Manager.cpp, ONLY INTERFACE COLUMNS GO BACK UP).
    A variable hidden from the parent's interface therefore cannot remain
    master-only. A separate box child preserves the IP set and all three
    relaxations, because conv(integer points of an integer-bounded box) is
    exactly that box. Existing coupling constraints remain at their master.

    Root-owned variables also move: the builder rewrites per_service_id files
    from subproblemServiceIds, which excludes the root service. Therefore a
    root-owned objective term under the established service-id guard would be
    silently dropped. Moving the root variable to a box child preserves all
    four values and uses the normal guarded objective without special syntax.
    """
    out = copy.deepcopy(spec)
    moves = []
    added = []
    ids = {n["id"] for n in out["nodes"]}
    for node in out["nodes"]:
        if not node.get("children"):
            continue
        is_root = node["id"] == out["root"]
        hidden = sorted(node["variables"] if is_root else (set(node["variables"]) - set(node.get("interface", []))))
        if not hidden:
            continue
        aux = "AUX_" + node["id"]
        if aux in ids:
            raise ValueError("Reserved auxiliary node name collides: " + aux)
        ids.add(aux)
        replacements = {node["id"] + "." + k: aux + "." + k for k in hidden}
        box = {"id": aux, "children": [], "variables": {k: node["variables"].pop(k) for k in hidden}, "interface": hidden, "rows": []}
        node["children"].append(aux)
        for row in node.get("rows", []):
            row["coeffs"] = {replacements.get(k, k): v for k, v in row["coeffs"].items()}
        if is_root:
            out["objective"]["coeffs"] = {replacements.get(k, k): v for k, v in out["objective"]["coeffs"].items()}
            node["interface"] = []
        reason = ("per_service_id source is built from subproblemServiceIds, excluding the root; move root-owned variables to a box child so the standard objective guard preserves their costs." if is_root else "All non-child-block mid variables are returned upward by the current price-mid protocol.")
        moves.append({"master": node["id"], "role": "root" if is_root else "mid", "boxLeaf": aux, "variableMap": replacements, "reason": reason, "preservesFourValues": "Each auxiliary leaf has an integer-bounded box; its integer hull is precisely the old relaxed master-variable box. Objective and coupling rows are renamed exactly."})
        added.append(box)
    out["nodes"].extend(added)
    return out, moves


def prediction_defaults(spec, values):
    tags = spec.get("meta", {}).get("tags", [])
    control = "control" in tags or "integral_control" in tags
    if control:
        one = {"classification": "optimum", "status": "optimal", "objectiveValue": float(frac(values["z_IP"])), "confidence": "medium", "basis": "Inference: every represented relaxation is integral; no branch is required. Runtime completion remains to be measured."}
        return {name: dict(one) for name in ("default_subproblem", "master_enforcement", "no_branch")}
    return {
        "default_subproblem": {"classification": "no_termination", "status": None, "objectiveValue": None, "confidence": "low", "basis": "Inference: unbounded fractional mids can return the right point while the root reaches its pricing ceiling. A wrong terminal answer is also possible; no particular DIP path is claimed."},
        "master_enforcement": {"classification": "optimum", "status": "optimal", "objectiveValue": float(frac(values["z_IP"])), "confidence": "low", "basis": "Conditional prediction only: valid active branch rows, complete reduced-cost contraction, exact claims, and representable integer decisions at every level must all hold. Hidden projection holes need additional support."},
        "no_branch": {"classification": "refusal", "status": "error", "objectiveValue": None, "confidence": "medium", "basis": "Inference: a fractional mid's truncated pricing answer cannot settle an exact claim. Root-only fractional cases may instead expose a certified bound if envelope support exists."},
    }


def exact_lp(objective, rows, bounds):
    """Minimize objective . x over the rows and the finite bounds, exactly in the rationals.

    Returns (value, point) at an optimal vertex, or None where no point meets the rows. A dense two-phase simplex
    under Bland's rule, which cannot cycle; sized for this tool's small instances."""
    names = sorted(bounds)
    n = len(names)
    at = {v: j for j, v in enumerate(names)}
    lb = [frac(bounds[v][0]) for v in names]
    cons = []                                          # over y = x - lb, 0 <= y <= ub - lb
    for coeffs, sense, rhs in rows:
        a = [Fraction(0)] * n
        for v, c in coeffs.items():
            a[at[v]] += frac(c)
        cons.append((a, sense, frac(rhs) - sum(a[j] * lb[j] for j in range(n))))
    for j, v in enumerate(names):
        cons.append(([Fraction(int(k == j)) for k in range(n)], "<=", frac(bounds[v][1]) - lb[j]))
    m = len(cons)
    slack_of = {i: n + k for k, i in enumerate(i for i, c in enumerate(cons) if c[1] != "=")}
    art = n + len(slack_of)                            # one artificial column per row from here on
    width = art + m
    tab, basis = [], []
    for i, (a, sense, b) in enumerate(cons):
        r = a + [Fraction(0)] * (width - n) + [b]
        if sense != "=":
            r[slack_of[i]] = Fraction(1 if sense == "<=" else -1)
        if b < 0:
            r = [-t for t in r]
        r[art + i] = Fraction(1)
        tab.append(r)
        basis.append(art + i)

    def pivot(i, j):
        p = tab[i][j]
        tab[i] = [t / p for t in tab[i]]
        for k in range(m):
            if k != i and tab[k][j] != 0:
                f = tab[k][j]
                tab[k] = [s - f * t for s, t in zip(tab[k], tab[i])]
        basis[i] = j

    def minimize(cost, last):
        while True:
            enter = next((j for j in range(last) if j not in basis
                          and cost[j] - sum(cost[basis[i]] * tab[i][j] for i in range(m)) < 0), None)
            if enter is None:
                return
            ratios = [i for i in range(m) if tab[i][enter] > 0]
            if not ratios:
                raise ValueError("the relaxation is unbounded")
            pivot(min(ratios, key=lambda i: (tab[i][-1] / tab[i][enter], basis[i])), enter)

    minimize([Fraction(int(j >= art)) for j in range(width)], width)
    if any(basis[i] >= art and tab[i][-1] != 0 for i in range(m)):
        return None
    for i in range(m):                                 # an artificial left basic at zero leaves where it can
        if basis[i] >= art:
            j = next((j for j in range(art) if tab[i][j] != 0), None)
            if j is not None:
                pivot(i, j)
    cost = [Fraction(0)] * width
    for v, c in objective.items():
        cost[at[v]] += frac(c)
    minimize(cost, art)
    y = [Fraction(0)] * width
    for i in range(m):
        y[basis[i]] = tab[i][-1]
    point = {v: lb[j] + y[j] for j, v in enumerate(names)}
    return sum(frac(c) * point[v] for v, c in objective.items()), point


def _row_activity(row, point):
    return sum(frac(c) * point[v] for v, c in row["coeffs"].items())


def _leaf_exact_minimum(spec, leaf):
    """A leaf's exact minimum of its own objective terms over its integer points (its rows, its bounds)."""
    names = sorted(leaf["variables"])
    full = [leaf["id"] + "." + k for k in names]
    ranges = [range(int(frac(leaf["variables"][k]["lb"])), int(frac(leaf["variables"][k]["ub"])) + 1) for k in names]
    costs = spec["objective"]["coeffs"]
    best = None
    for values in itertools.product(*ranges):
        point = dict(zip(full, map(Fraction, values)))
        if all(_meets(row, point) for row in leaf.get("rows", [])):
            value = sum(frac(costs.get(v, 0)) * point[v] for v in full)
            best = value if best is None or value < best else best
    if best is None:
        raise ValueError("leaf %s has no integer point" % leaf["id"])
    return best


def _meets(row, point):
    lhs, rhs = _row_activity(row, point), frac(row["rhs"])
    return lhs <= rhs if row["sense"] == "<=" else lhs >= rhs if row["sense"] == ">=" else lhs == rhs


def proof_expectation(spec, values):
    """The word of proof the answer must carry, and its contract term (None where it names none), from the four
    exact values and, in the one case they leave open, from the instance (the emitted specification) itself.

    The results document reads `proven_under_contract` (contract `shipped_models`) where a certifying node's live
    bound does not close its fused-MIP certificate: L(u*), the constant plus each child's exact minimum at the fused
    LP's duals, stays below the certified value (pf_LiveBoundCloses, pf_Contract.h), at the root or at a price mid
    whose answer the root used (pf_EnvelopeContractWord, pf_MidUpwardProofWord, pf_Vocabulary.h). The root's L(u*)
    cannot pass z_DW_int (its children priced exactly over their integer sets), so z_DW_int < z_IP leaves the root's
    bound open; a mid's L(u*) is formed over its leaves' hulls, so z_DW_rel < z_DW_int (a mid's relaxation over its
    leaves' hulls stops short of its integer set) leaves a mid's bound open at the prices that reach the gap. Either
    way z_DW_rel < z_IP.

    Where z_DW_rel equals z_IP the answer is `proven` in two cases. Where z_LP = z_IP, no level's relaxation stops
    short of the integer optimum: L(u*) is at least the LP's value (each child's exact minimum is at least its
    relaxation's, and at the LP's optimal duals the relaxed bound is the LP's value) and at most z_IP, so it closes.
    Where z_LP < z_DW_rel = z_IP, L(u*) depends on the duals, and this function decides it for a root over leaves
    only: it solves the fused LP (the whole model's relaxation) exactly, and where every root row is slack at its
    optimum, every optimal dual of those rows is zero (complementary slackness), so L(u*) is the sum of the leaves'
    exact minima of their own objective terms; the bound closes where that sum is z_IP. In ic13_leaf_hull_gap the
    root's only row, L.x <= 2, is slack at x = 3/2, and the leaf's exact minimum is -1 = z_IP. Any other instance
    of this case raises: its duals must be looked at."""
    z_lp, z_rel, z_ip = (frac(values[k]) for k in ("z_LP", "z_DW_rel", "z_IP"))
    if z_rel < z_ip:
        return "proven_under_contract", "shipped_models"
    if z_lp == z_ip:
        return "proven", None
    nodes = {node["id"]: node for node in spec["nodes"]}
    root = nodes[spec["root"]]
    children = [nodes[c] for c in root.get("children", [])]
    if root["variables"] or any(child.get("children") for child in children):
        raise ValueError("%s: z_LP < z_DW_rel = z_IP below a mid or beside root variables; look at its duals"
                         % spec["id"])
    bounds = {nid + "." + k: (b["lb"], b["ub"]) for nid, node in nodes.items() for k, b in node["variables"].items()}
    rows = [(row["coeffs"], row["sense"], row["rhs"]) for node in spec["nodes"] for row in node.get("rows", [])]
    solved = exact_lp(spec["objective"]["coeffs"], rows, bounds)
    if solved is None or solved[0] + frac(spec["objective"].get("constant", 0)) != z_lp:
        raise ValueError("%s: the exact relaxation does not give z_LP" % spec["id"])
    point = solved[1]
    slack = all((_row_activity(row, point) < frac(row["rhs"])) if row["sense"] == "<=" else
                (_row_activity(row, point) > frac(row["rhs"])) if row["sense"] == ">=" else False
                for row in root.get("rows", []))
    if not slack:
        raise ValueError("%s: a root row is tight at the relaxation's optimum; look at its duals" % spec["id"])
    bound = frac(spec["objective"].get("constant", 0)) + sum(_leaf_exact_minimum(spec, child) for child in children)
    if bound == z_ip:
        return "proven", None
    return "proven_under_contract", "shipped_models"


def expected_document(spec, oracle, depth, predictions=None):
    values = {k: oracle[k]["value"] for k in VALUE_KEYS}
    word, contract = proof_expectation(spec, values)
    if predictions is None:
        try:
            from predictions import predictions_for
            predictions = predictions_for(spec, oracle)
        except ImportError:
            predictions = None
    p = predictions or spec.get("meta", {}).get("predictions") or prediction_defaults(spec, values)
    return {
        "kind": "solve", "depth": depth, "status": "optimal", "objective": float(frac(values["z_IP"])),
        "proofStatus": word, **({"contract": contract} if contract else {}),
        "tolerance": 1e-7, "oracleValues": values,
        **{k: values[k] for k in VALUE_KEYS},
        "predictions": p,
        "predictionScope": "PlasticFog results envelope only; predictions are inference, not observed runs or DIP accessor forecasts.",
        "legacyHarnessScope": "kind/status/objective are the mathematical integer target for run_config.sh. Its comparison does not classify the mode predictions and is not by itself a proof check.",
        "requiredEnvironment": {"pf.hosting.match_gate_s": "1", "the exact-round rule": "1", "the canonical block order": "1", "the outgoing point check": "1"},
        "innerIterationCap": "none on every mid", "why": spec.get("meta", {}).get("intent", ""),
    }


def emit_instance(spec, oracle, output, schema, predictions=None):
    """Write a fixture and return its validated document, with stable bytes."""
    output = Path(output)
    original_spec = spec
    spec, auxiliary_moves = prepare_emission_spec(spec)
    nodes, order, levels, parent, sids = tree_info(spec)
    masters = [nid for nid in order if nodes[nid].get("children")]
    if spec["root"] not in masters:
        raise ValueError("root must be a master")
    depth = max(levels.values()) + 1
    counts = {lv: sum(levels[n] == lv for n in masters) for lv in set(levels.values())}
    model_files, block_files, prefix = {}, {}, {}
    for nid in masters:
        lv = levels[nid]
        suffix = "" if counts[lv] == 1 else "_" + nid
        prefix[nid] = "L%d%s" % (lv, suffix)
        model_files[nid] = "Pf.zpl" if lv == 0 else "L%d%s_master.zpl" % (lv, suffix)
        block_files[nid] = "L%d%s_sub.zpl" % (lv, suffix)

    resources_models, resources_data, topology_nodes, boundaries = {}, {}, {}, {}
    files, mappings, assumptions = {}, {}, []
    for nid in masters:
        node, lv, own = nodes[nid], levels[nid], sids[nid]
        tag = prefix[nid].lower()
        idsfile = "subprobs.data" if lv == 0 else tag + "_ids.data"
        idsref = tag + "_ids"
        resources_data[idsref] = {"format": "zimpl_data", "distribution": "per_service_id", "source": {"file": idsfile}, "metadata": {}}
        files[idsfile] = "".join(str(sids[c]) + "\n" for c in node["children"])
        childrefs = [idsref]
        if lv:
            barefile = tag + "/subprobs.data"
            bareref = tag + "_subprobs"
            resources_data[bareref] = {"format": "zimpl_data", "distribution": "all_nodes", "source": {"file": barefile}, "metadata": {}}
            files[barefile] = files[idsfile]
            childrefs = [bareref, idsref]
        local_names = [nid + "." + k for k in node["variables"]]
        for child in node["children"]:
            ch = nodes[child]
            names = list(ch["variables"]) if not ch.get("children") else ch["interface"]
            if not ch.get("children") and set(names) != set(ch["interface"]):
                assumptions.append("Leaf %s has local variables outside its declared interface. Its parent's compiled leaf block necessarily includes those variables; see emittedVisibleColumns. Place hidden decisions below a mid for an interface-only root witness." % child)
            local_names.extend(child + "." + k for k in names)
        local_names = sorted(local_names, key=lambda k: (sids[k.split('.')[0]], k.split('.')[1]))
        tuples = {key: (str(sids[key.split('.')[0]]), key.split('.')[1]) for key in local_names}
        maxabs = max(1, *(abs(int(frac(nodes[k.split('.')[0]]["variables"][k.split('.')[1]][bound]))) for k in local_names for bound in ("lb", "ub")))
        def v(key):
            sid, name = tuples[key]
            return 'V["%s","%s"]' % (sid, name)
        def expr(coeffs):
            terms = ["(%s * %s)" % (coef, v(key)) for key, coef in sorted(coeffs.items()) if coef]
            if not terms:
                raise ValueError("Zero row cannot serve as a coupling/block row")
            return " + ".join(terms)
        # One common array symbol across all masters meets the source's SYMBOL
        # closure check. Full names remain V$service-id$variable-name throughout.
        lines = ["# Independent integer contract fixture: " + spec["id"], "# Generated by tests/tools/bhs/intcontract.py; only the ROOT objective is global.", 'set ids := {read "%s" as "<1s>"};' % idsfile, "set vars := { " + ", ".join('<"%s","%s">' % tuples[k] for k in local_names) + " };", "var V[vars] integer >= -%d <= %d;" % (maxabs, maxabs)]
        obj = spec["objective"] if nid == spec["root"] else {"coeffs": {}, "constant": 0}
        costs = {k: frac(obj.get("coeffs", {}).get(k, 0)) for k in local_names}
        if set(obj.get("coeffs", {})) - set(local_names):
            raise ValueError("Objective references unavailable columns")
        lines.append("param cost[vars] :=\n" + ",\n".join('  <"%s","%s"> %s' % (*tuples[k], znum(costs[k])) for k in local_names) + ";")
        lines.extend(["minimize objective:", "  sum <s,c> in vars with <s> in ids do (cost[s,c] * V[s,c])" + (" + " + znum(obj["constant"]) if frac(obj.get("constant", 0)) else "") + ";", "", "#@begin_constraints"])
        audit_rows = []
        for name in node["variables"]:
            key = nid + "." + name
            for b, sense in (("lb", ">="), ("ub", "<=")):
                lines.append("subto rmp_bound_%s_%s: %s %s %s;" % (name, b, v(key), sense, znum(node["variables"][name][b])))
        for i, row in enumerate(node.get("rows", [])):
            co, rhs, scale = row_integerized(row)
            if set(co) - set(local_names):
                raise ValueError("Master row references a nonlocal/noninterface variable")
            sense = "==" if row["sense"] in ("=", "==") else row["sense"]
            lines.append("subto rmp_%03d: %s %s %s;" % (i + 1, expr(co), sense, rhs))
            audit_rows.append({"name": row["name"], "scale": scale, "coeffs": co, "sense": row["sense"], "rhs": rhs})
        if not node.get("rows") and not node["variables"]:
            raise ValueError("Every master needs a nonzero coupling row")
        lines.extend(["#@end_constraints", "", 'include "%s";' % block_files[nid], ""])
        blocks = ["# Child-only block rows; each is guarded for per_service_id staging."]
        for child in node["children"]:
            ch, sid = nodes[child], sids[child]
            names = list(ch["variables"]) if not ch.get("children") else ch["interface"]
            def emit_block(label, coeffs, sense, rhs):
                blocks.append('subto sub_%d_%s: forall <s> in ids with s == "%d" do %s %s %s;' % (sid, label, sid, expr(coeffs), sense, znum(rhs)))
            for name in names:
                key = child + "." + name
                for b, sense in (("lb", ">="), ("ub", "<=")):
                    emit_block("bound_%s_%s" % (name, b), {key: 1}, sense, ch["variables"][name][b])
            if not ch.get("children"):
                for i, row in enumerate(ch.get("rows", [])):
                    co, rhs, scale = row_integerized(row)
                    sense = "==" if row["sense"] in ("=", "==") else row["sense"]
                    emit_block("row_%03d" % (i + 1), co, sense, rhs)
        files[model_files[nid]] = "\n".join(lines)
        files[block_files[nid]] = "\n".join(blocks) + "\n"
        masterref, blockref = tag + "_master", tag + "_sub"
        resources_models[masterref] = {"language": "zimpl", "source": {"file": model_files[nid]}, "metadata": {}}
        resources_models[blockref] = {"language": "zimpl", "source": {"file": block_files[nid]}, "metadata": {}}
        mappings[nid] = {"serviceId": own, "masterFile": model_files[nid], "blockFile": block_files[nid], "emittedVisibleColumns": {k: "V$%s$%s" % tuples[k] for k in local_names}, "integerizedMasterRows": audit_rows}
        def service(modelref, sid, refs, engine):
            return {"modelRef": modelref, "placement": {"explicit": {"serviceIds": [sid]}}, "dataRefs": refs, "metadata": {}, "solver": {"kind": "cpu", "engine": engine, "options": {}}}
        topology_nodes.setdefault(nid, {"level": lv, "role": "master" if nid == spec["root"] else "mid", "metadata": {}, "services": {}})["services"]["priceMaster"] = service(masterref, own, [], "dip")
        for child in node["children"]:
            ch = nodes[child]
            topology_nodes.setdefault(child, {"level": lv + 1, "role": "mid" if ch.get("children") else "subproblem", "metadata": {}, "services": {}})["services"]["priceSubproblem"] = service(blockref, sids[child], childrefs, "cbc")
            boundaries["b_%s_%s" % (nid, child)] = {"parentNodeId": nid, "childNodeId": child, "paradigm": "price_directed", "binding": "dantzig_wolfe", "coupling": {"mode": "authoring_convention", "declarations": []}, "options": {}, "metadata": {}}
    doc = {
        "schemaVersion": "pf.problem_definition.v1",
        "problem": {"id": spec["id"].replace("-", "_"), "version": "1.0.0", "revision": 0, "description": spec.get("meta", {}).get("intent", "Independent integer contract"), "metadata": {"generator": "tests/tools/bhs/intcontract.py", "generatorSeed": str(spec.get("seed", 1601)), "bhsConfigId": spec["id"], "bhsDepth": str(depth), "bhsKind": "solve", "representedSet": "integer subtree; exact target declared in expected.json"}},
        "resources": {"models": resources_models, "data": resources_data},
        "topology": {"rootNodeId": spec["root"], "nodes": topology_nodes, "boundaries": boundaries},
        "execution": {"maxIterations": 0, "timeLimitSeconds": 0.0, "convergenceTolerance": 1e-6, "innerSolvePolicy": "converged", "results": {"return": "overall", "output": "results.json", "waitSeconds": 900, "variableFilter": [], "interimProgress": False, "returnScopes": ["overall"]}, "metadata": {}},
    }
    errors, method = schema_errors(doc, schema)
    if errors:
        raise ValueError("Schema validation failed:\n" + "\n".join(errors))
    for path, content in files.items():
        write_text(output / path, content)
    write_json(output / "emitted_spec.json", spec)
    write_json(output / "definition.problem.json", doc)
    write_json(output / "expected.json", expected_document(spec, oracle, depth, predictions))
    write_json(output / "emission_audit.json", {"schemaValidation": {"method": method, "errors": []}, "schemaSHA256": hashlib.sha256(json.dumps(schema, sort_keys=True, separators=(",", ":")).encode()).hexdigest(), "nodes": mappings, "auxiliaryBoxLeaves": auxiliary_moves, "assumptions": assumptions, "allMidsUncapped": True, "zimplCompiled": False})
    value_text = ", ".join(k + " = " + oracle[k]["value"] for k in VALUE_KEYS)
    readme = "# %s\n\n%s\n\nExact oracle values: %s.\n\n" % (spec["id"], spec.get("meta", {}).get("intent", ""), value_text)
    readme += "Use `tests/tools/bhs/run_config.sh %s` after installing this directory under `tests/fixtures/bhs/`. All masters use DIP; every price-subproblem binding uses CBC. No mid has an inner iteration or inner time cap. `expected.json` separates the mathematical target from mode-specific envelope predictions. Run with MATCH_GATE, EXACT_ROUND, CANONICAL_ORDER and VERIFY_POINT all set to 1.\n\n" % spec["id"]
    readme += "The single indexed ZIMPL symbol `V[service-id, local-name]` preserves exact full names at parent/mid boundaries. Master rows stay inside constraint markers. Child bounds and leaf rows stay in guarded child block files. Bounds are explicit rows so every block variable occurs in its block. Mids contribute their rows only through their own solves; their parent stub contains the interface box alone. Lower-level native objectives are zero; only the root objective survives.\n\n"
    if auxiliary_moves:
        readme += "Root-owned variables and hidden MID variables are represented by independent integer box leaf blocks. A root-owned cost would otherwise be excluded by the service-id objective guard; a hidden master-only MID variable would otherwise be exported upward. This preserves all four mathematical values: the convex hull of an integer-bounded box is the box. Original coupling rows remain on their master, with exact variable renaming. See emission_audit.json for the complete renaming.\n\n"
    readme += "Schema validation: %s. ZIMPL and the PlasticFog codec/reviewer were unavailable here; execute `pf_App --dry-run --deep` on the actual stack before measurements. The emitter uses indexed general integer variables with a signed common bounding interval, explicit coordinate bound rows, a single V symbol reused across levels, literal service-id guards, and denominator-cleared rows. The ladder's binary choice fixtures do not exercise this exact combination. Integer declarations and indexed upper bounds exist elsewhere, in `tests/fixtures/bh2`. Rational objective literals `(p / q)` are used only if the input requires them.\n" % method
    if assumptions:
        readme += "\n" + "\n".join("- " + x for x in assumptions) + "\n"
    write_text(output / "README.md", readme)
    return doc


def verify_emitted_semantics(spec, directory):
    """Read generated ZIMPL/data back and compare every authored linear row.

    This checks the emitter's exact emitted subset, not the behavior of a ZIMPL
    compiler. Denominator-cleared coefficients and RHS are parsed from the text
    independently of the render routine and compared using Fraction arithmetic.
    """
    directory = Path(directory)
    expected, moves = prepare_emission_spec(spec)
    if load_json(directory / "emitted_spec.json") != expected:
        raise ValueError("emitted_spec.json differs from the specified transformation")
    nodes = {n["id"]: n for n in expected["nodes"]}
    audit = load_json(directory / "emission_audit.json")
    doc = load_json(directory / "definition.problem.json")
    for family in ("models", "data"):
        for item in doc["resources"][family].values():
            if not (directory / item["source"]["file"]).is_file():
                raise ValueError("Missing referenced resource")
    term_re = re.compile(r'\((-?\d+) \* V\["(\d+)","([A-Za-z][A-Za-z0-9_]*)"\]\)')
    def parsed(expression, inverse):
        terms = term_re.findall(expression)
        if not terms:
            raise ValueError("No parseable linear terms")
        recovered = {}
        for coefficient, sid, name in terms:
            key = inverse[(sid, name)]
            recovered[key] = recovered.get(key, Fraction(0)) + Fraction(coefficient)
        remainder = term_re.sub("", expression).replace("+", "").strip()
        if remainder:
            raise ValueError("Unparsed expression tail: " + remainder)
        return recovered
    checked_rows = checked_bounds = 0
    for nid, info in audit["nodes"].items():
        node = nodes[nid]
        inverse = {}
        for key, full in info["emittedVisibleColumns"].items():
            _, sid, name = full.split("$")
            inverse[(sid, name)] = key
        master_text = (directory / info["masterFile"]).read_text()
        block_text = (directory / info["blockFile"]).read_text()
        master_rows = {int(index): (expression, sense, rhs) for index, expression, sense, rhs in re.findall(r"^subto rmp_(\d+): (.+) (<=|>=|==) (-?\d+);$", master_text, re.M)}
        if len(master_rows) != len(node.get("rows", [])):
            raise ValueError("Master row count changed")
        for i, row in enumerate(node.get("rows", []), 1):
            expression, sense, rhs = master_rows[i]
            got = parsed(expression, inverse)
            co, target_rhs, scale = row_integerized(row)
            want = {k: Fraction(v) for k, v in co.items()}
            if got != want or Fraction(rhs) != target_rhs or sense != ("==" if row["sense"] in ("=", "==") else row["sense"]):
                raise ValueError("Master row changed: " + nid + "." + row["name"])
            checked_rows += 1
        for key, name in [(nid + "." + k, k) for k in node["variables"]]:
            _, sid, _ = info["emittedVisibleColumns"][key].split("$")
            for bound, sense in (("lb", ">="), ("ub", "<=")):
                literal = 'subto rmp_bound_%s_%s: V["%s","%s"] %s %s;' % (name, bound, sid, name, sense, znum(node["variables"][name][bound]))
                if literal not in master_text:
                    raise ValueError("Master bound missing or changed")
                checked_bounds += 1
        for child in node["children"]:
            ch = nodes[child]
            sid = doc["topology"]["nodes"][child]["services"]["priceSubproblem"]["placement"]["explicit"]["serviceIds"][0]
            names = list(ch["variables"]) if not ch.get("children") else ch["interface"]
            for name in names:
                for bound, sense in (("lb", ">="), ("ub", "<=")):
                    literal = 'subto sub_%d_bound_%s_%s: forall <s> in ids with s == "%d" do (1 * V["%d","%s"]) %s %s;' % (sid, name, bound, sid, sid, name, sense, znum(ch["variables"][name][bound]))
                    if literal not in block_text:
                        raise ValueError("Child bound or service guard changed")
                    checked_bounds += 1
            if not ch.get("children"):
                pattern = r'^subto sub_%d_row_(\d+): forall <s> in ids with s == "%d" do (.+) (<=|>=|==) (-?\d+);$' % (sid, sid)
                rows = {int(index): (expression, sense, rhs) for index, expression, sense, rhs in re.findall(pattern, block_text, re.M)}
                if len(rows) != len(ch.get("rows", [])):
                    raise ValueError("Leaf row count changed")
                for i, row in enumerate(ch.get("rows", []), 1):
                    expression, sense, rhs = rows[i]
                    co, target_rhs, scale = row_integerized(row)
                    if parsed(expression, inverse) != co or Fraction(rhs) != target_rhs or sense != ("==" if row["sense"] in ("=", "==") else row["sense"]):
                        raise ValueError("Leaf row changed")
                    checked_rows += 1
        if "sum <s,c> in vars with <s> in ids do (cost[s,c] * V[s,c])" not in master_text:
            raise ValueError("Objective lost service guard")
        cost_region = master_text.split("param cost[vars] :=\n", 1)[1].split(";", 1)[0]
        recovered_costs = {}
        for sid, name, cost in re.findall(r'<"(\d+)","([A-Za-z][A-Za-z0-9_]*)"> (.+?)(?:,|$)', cost_region, re.M):
            q = cost.strip().strip("()").replace(" ", "")
            recovered_costs[inverse[(sid, name)]] = Fraction(q)
        desired_costs = expected["objective"].get("coeffs", {}) if nid == expected["root"] else {}
        if set(recovered_costs) != set(info["emittedVisibleColumns"]):
            raise ValueError("Objective variable coverage changed")
        for key, q in recovered_costs.items():
            if q != Fraction(desired_costs.get(key, 0)):
                raise ValueError("Objective coefficient changed")
        # The authored file lists local child IDs; the real builder replaces
        # per_service_id bytes with the DOCUMENT'S subproblem service IDs.
        # Neither contains the root's own SID. Check the effective objective,
        # not just its parameter table, under BOTH documented interpretations.
        ids_filename = re.search(r'set ids := \{read "([^"\n]+)" as "<1s>"\};', master_text).group(1)
        authored_ids = set((directory / ids_filename).read_text().split())
        runtime_ids = {str(svc["placement"]["explicit"]["serviceIds"][0])
                       for n in doc["topology"]["nodes"].values()
                       for role, svc in n["services"].items()
                       if role == "priceSubproblem"}
        for allowed in (authored_ids, runtime_ids):
            effective = {key: q for key, q in recovered_costs.items()
                         if q and info["emittedVisibleColumns"][key].split("$")[1] in allowed}
            desired = {key: Fraction(q) for key, q in desired_costs.items() if Fraction(q)}
            if effective != desired:
                raise ValueError("Objective service guard drops a nonzero cost")
        for child in node["children"]:
            sid = str(doc["topology"]["nodes"][child]["services"]["priceSubproblem"]["placement"]["explicit"]["serviceIds"][0])
            narrowed_costs = {key: q for key, q in recovered_costs.items()
                              if q and info["emittedVisibleColumns"][key].split("$")[1] == sid}
            if any(key.split('.')[0] != child for key in narrowed_costs):
                raise ValueError("Child stub objective leaks another node's cost")
    return {"rowsChecked": checked_rows, "boundsChecked": checked_bounds, "zimplCompiled": False, "auxiliaryBoxMoves": len(moves)}


def find_schema(explicit=None):
    if explicit:
        return Path(explicit)
    here = Path(__file__).resolve().parent
    for candidate in (here / "schema" / SCHEMA_NAME, here / SCHEMA_NAME, here.parents[2] / SCHEMA_NAME if len(here.parents) >= 3 else here / SCHEMA_NAME):
        if candidate.exists():
            return candidate
    raise FileNotFoundError("Pass --schema /path/to/pf_problem_input.schema.json")


def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--instances", type=Path, required=True, help="directory containing <id>/spec.json and oracle.json, and optionally <id>/predictions.json (the mode predictions to carry)")
    p.add_argument("--out", type=Path, required=True, help="fixture destination directory (only NEW id subdirectories)")
    p.add_argument("--schema", type=Path)
    p.add_argument("--id", action="append", help="emit selected instance id(s)")
    p.add_argument("--require-jsonschema", action="store_true", help="refuse fallback validation when jsonschema is unavailable")
    p.add_argument("--overwrite", action="store_true", help="replace generated files in existing fixture directories")
    args = p.parse_args(argv)
    if args.require_jsonschema:
        try:
            import jsonschema
        except ImportError:
            raise SystemExit("--require-jsonschema was requested, but jsonschema is unavailable")
    sys.path.insert(0, str(args.instances.resolve().parent))
    schema = load_json(find_schema(args.schema))
    found = 0
    for spec_path in sorted(args.instances.glob("*/spec.json")):
        spec = load_json(spec_path)
        if args.id and spec["id"] not in args.id:
            continue
        target = args.out / spec["id"]
        if target.exists() and any(target.iterdir()) and not args.overwrite:
            raise SystemExit("Refusing existing fixture directory: %s (use --overwrite only for generated output)" % target)
        oracle = load_json(spec_path.with_name("oracle.json"))
        predictions_path = spec_path.with_name("predictions.json")
        predictions = load_json(predictions_path) if predictions_path.exists() else None
        emit_instance(spec, oracle, target, schema, predictions)
        verify_emitted_semantics(spec, target)
        found += 1
    if not found:
        raise SystemExit("No matching spec.json files")
    print(json.dumps({"emitted": found, "schema": str(find_schema(args.schema)), "out": str(args.out)}, sort_keys=True))


if __name__ == "__main__":
    main()
