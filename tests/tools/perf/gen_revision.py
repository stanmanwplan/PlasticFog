#!/usr/bin/env python3
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# gen_revision.py -- a changed revision of an f5 instance, carried by a
# pf.problem_update.v1 document: a tenth of the devices' demand or limits, or
# the prices, scaled.
#
#   gen_revision.py <instance dir> --out DIR [--change demand|demand-all|limits|prices|mixed]
#                   [--frac 0.1] [--factor 0.95] [--id ID]
#
# What each change scales, and where the models read it (gen_f5.py's data files):
#
#   demand       the EVs' energy over the day (m_evpar.data `energy`) and the
#                battery homes' household load per slot (m_bth.data
#                `household_net`), for the first tenth of the devices in device
#                id order among the EVs and the battery homes: right-hand sides
#   demand-all   the same for the first tenth of all the devices, the flexible
#                loads' profiles included (m_flt.data `load`): those are
#                coefficients of the start-time columns
#   limits       the EVs' rate (m_evpar.data `emax`) and the batteries' rate and
#                state-of-charge limits (m_btpar.data), for the same tenth as
#                demand: variable bounds
#   prices       the energy price per slot (r_price.data) and the peak price
#                (r_peak.data): objective coefficients of the root's columns
#   mixed        demand, limits and prices together, and the root's base load
#                per slot (r_base.data): a right-hand side at the root
#
# A tenth is round(frac x the number of devices).  Every changed number is
# written as gen_f5.py writes a datum (six significant digits).
#
# Writes under DIR (which may be the instance directory itself):
#   revision_<change>.update.json   the update document: base revision 1, json_patch, one `replace` of a data
#                                   resource's file per changed data file, pointing at upd_<change>/<the file's path>
#   upd_<change>/<file path>        the changed data files, resolved beside the instance's own
# and prints one line: what changed, by kind, in how many files and rows.
# Only the standard library is used.

from __future__ import annotations

import argparse
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
if HERE not in sys.path:
    sys.path.insert(0, HERE)

from gen_f5 import n6   # noqa: E402  (the generator's six-significant-digit datum)

# The files that list a master's devices by kind, one device id per row.
KIND_FILES = {"m_dev_ev.data": "ev", "m_dev_batt.data": "batt", "m_dev_flex.data": "flex"}

# What each change edits: file name -> (the device id's column or None for every row, the columns scaled).
# Columns are whitespace tokens of a data row, counted from 0.
EDITS = {
    "demand":     {"m_evpar.data": (0, (2,)), "m_bth.data": (0, (2,))},
    "demand-all": {"m_evpar.data": (0, (2,)), "m_bth.data": (0, (2,)), "m_flt.data": (0, (3,))},
    "limits":     {"m_evpar.data": (0, (1,)), "m_btpar.data": (0, (1, 2, 3))},
    "prices":     {"r_price.data": (None, (1,)), "r_peak.data": (None, (0,))},
    "mixed":      {"m_evpar.data": (0, (1, 2)), "m_bth.data": (0, (2,)), "m_btpar.data": (0, (1, 2, 3)),
                   "r_price.data": (None, (1,)), "r_peak.data": (None, (0,)), "r_base.data": (None, (1,))},
}


def rows(text):
    for line in text.split("\n"):
        if line and not line.startswith("#"):
            yield line


def main(argv):
    ap = argparse.ArgumentParser(description="A changed revision of an f5 instance.")
    ap.add_argument("instance")
    ap.add_argument("--out", required=True)
    ap.add_argument("--change", choices=sorted(EDITS), default="demand")
    ap.add_argument("--frac", type=float, default=0.1)
    ap.add_argument("--factor", type=float, default=0.95)
    ap.add_argument("--id", default=None)
    a = ap.parse_args(argv)

    inst = a.instance.rstrip("/")
    docs = [f for f in os.listdir(inst) if f.endswith(".problem.json")]
    if len(docs) != 1:
        sys.exit("gen_revision: %s holds %d problem documents, not one" % (inst, len(docs)))
    doc = json.load(open(os.path.join(inst, docs[0])))
    data = doc["resources"]["data"]

    # Every device and its kind, from the masters' device lists.
    kind = {}
    for key in sorted(data):
        f = data[key]["source"].get("file")
        if not f or os.path.basename(f) not in KIND_FILES:
            continue
        for line in rows(open(os.path.join(inst, f)).read()):
            kind[int(line.split()[0])] = KIND_FILES[os.path.basename(f)]
    if not kind:
        sys.exit("gen_revision: %s lists no device" % inst)
    devices = sorted(kind)
    tenth = int(round(a.frac * len(devices)))
    eligible = devices if a.change == "demand-all" else [d for d in devices if kind[d] in ("ev", "batt")]
    chosen = set(eligible[:tenth])
    if len(chosen) < tenth:
        sys.exit("gen_revision: only %d devices are eligible for %d" % (len(chosen), tenth))
    if a.change == "prices":
        chosen, tenth = set(), 0
    by_kind = {k: sum(1 for d in chosen if kind[d] == k) for k in ("ev", "batt", "flex")}

    edits = EDITS[a.change]
    ops, files, changed_rows = [], 0, 0
    for key in sorted(data):
        f = data[key]["source"].get("file")
        if not f or os.path.basename(f) not in edits:
            continue
        ci, cols = edits[os.path.basename(f)]
        lines = open(os.path.join(inst, f)).read().split("\n")
        hit = 0
        for i, line in enumerate(lines):
            if not line or line.startswith("#"):
                continue
            t = line.split()
            if len(t) <= max(cols) or (ci is not None and int(t[ci]) not in chosen):
                continue
            spans = list(re.finditer(r"\S+", line))
            new_line, moved = line, False
            for c in sorted(cols, reverse=True):
                new = n6(float(t[c]) * a.factor)
                if new == t[c]:
                    continue
                new_line = new_line[:spans[c].start()] + new + new_line[spans[c].end():]
                moved = True
            if moved:
                lines[i] = new_line
                hit += 1
        if not hit:
            continue
        rel = "upd_" + a.change + "/" + f
        dst = os.path.join(a.out, rel)
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        with open(dst, "w") as fh:
            fh.write("\n".join(lines))
        ops.append({"op": "replace", "path": "/resources/data/%s/source/file" % key, "value": rel})
        files += 1
        changed_rows += hit
    if not ops:
        sys.exit("gen_revision: no data file of %s holds what --change %s scales" % (inst, a.change))

    what = {
        "demand": "the EVs' energy and the battery homes' load of %d of the %d devices (%d EVs, %d battery homes)"
                  % (tenth, len(devices), by_kind["ev"], by_kind["batt"]),
        "demand-all": "the demand of %d of the %d devices (%d EVs, %d battery homes, %d flexible loads)"
                      % (tenth, len(devices), by_kind["ev"], by_kind["batt"], by_kind["flex"]),
        "limits": "the rate and state-of-charge limits of %d of the %d devices (%d EVs, %d battery homes)"
                  % (tenth, len(devices), by_kind["ev"], by_kind["batt"]),
        "prices": "the energy price per slot and the peak price",
        "mixed": "the demand and the limits of %d of the %d devices (%d EVs, %d battery homes), the prices and the "
                 "base load" % (tenth, len(devices), by_kind["ev"], by_kind["batt"]),
    }[a.change]
    update = {
        "schemaVersion": "pf.problem_update.v1",
        "update": {
            "id": a.id or ("%s_%s_x%s" % (doc["problem"]["id"], a.change, ("%g" % a.factor).replace(".", "p"))),
            "problemId": doc["problem"]["id"],
            "baseRevision": 1,
            "mode": "json_patch",
            "interrupt": "never",
            "description": "%s scaled by %g: %d data files." % (what[0].upper() + what[1:], a.factor, files),
        },
        "payload": ops,
    }
    os.makedirs(a.out, exist_ok=True)
    with open(os.path.join(a.out, "revision_%s.update.json" % a.change), "w") as fh:
        json.dump(update, fh, indent=1)
        fh.write("\n")
    print("REVISION %s change=%s devices=%d chosen=%d ev=%d batt=%d flex=%d files=%d rows=%d factor=%g"
          % (doc["problem"]["id"], a.change, len(devices), tenth, by_kind["ev"],
             by_kind["batt"], by_kind["flex"], files, changed_rows, a.factor))


if __name__ == "__main__":
    main(sys.argv[1:])
