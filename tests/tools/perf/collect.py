#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# collect.py -- THE PERFORMANCE HARNESS'S READER.
#
#   collect.py parse --workdir DIR --manifest M --row ID --tsv FILE ...
#       Reads ONE run's streams (the workdir perf_run.sh keeps for it, or any
#       run directory in the runners' layout given as --run, judged against
#       --oracle instead of the manifest's) and
#       appends ONE row to FILE, with the header first when FILE is new, plus
#       one trajectory file beside it. Prints the row's fields as key=value
#       lines, `verdict=` last.
#   collect.py aggregate FILE [FILE ...]
#       Groups rows by (instance, variant) and prints, per group, the medians
#       and spreads of the wall and the rounds, a RATE line for every group
#       whose outcome tuples differ across repetitions, and the comparison
#       tables: wall and rounds against K, the placement multipliers, the
#       policy dial.
#
# WHAT IT READS, and from where. Every line it parses is a line the product
# writes at Debug_Output 0, in the grammar docs/design/speculative_farming.md
# and the asserters spell, read unanchored:
#
#   the master's pricing diagnostics (rmp*.err), each carrying monotonic_us:
#     phase=publish; round=<r>; block=<b>; subproblem_service_id=<s>; iteration=<i>
#     phase=rider_publish; round=<r>; ...; outcome=sent
#   the master's own objective, one record per counted round, read from the
#   root's stream only (a mid's records stay in its own stream, unread):
#     phase=master; round=<r>; objective=<v>; monotonic_us=<t>
#   the farm stamp, one per block per round:
#     subproblem_id=<s>; engine=<e>; round=<r>; K=<k>; K_effective=<k>;
#     proposed=<n>; distinct=<n>; admitted=<n>; rejected_nonimproving=<n>;
#     rejected_cost=<n>; rejected_malformed=<n>
#   the certification events and the settlement:
#     block=<s>; round=<r>; event=<name>[; ...]; proof_debt=<n>
#     event=terminal_settle; round=<r>; claims=<n>; ...; residual=<...>
#   the price-vector identity of every publish (rmp*.out), behind the mark
#     tests/e2e/marks.sh names PF_MARK_PRICE_PUBLISH_BEGIN, passed in by the
#     caller as --price-mark: <mark><s> iter=<i> n=<n> fp=<hex> fpx=<hex>
#   each child's pricing objective (its .err), in reply order, keyed to the
#     reply's iteration by the reply mark (its .out) that marks.sh names
#     PF_MARK_SUBPROB_PUBLISH_BEGIN, passed in as --subprob-mark:
#     subproblem_service_id=<s>; engine=<e>; termination=<t>; objective=<v>; ...
#     <mark>... subprob_service=<s> iter=<i>
#   the envelope (app/results.json overall.status and overall.objectiveValue)
#   and the application's exit (app_exit_code).
#
# A ROUND IS PRODUCTIVE when its published price vectors differ, at the six
# digits the identity fingerprints, from the previous round's -- the farm
# asserter's definition. THE VERDICT is `at-oracle` when the envelope is
# optimal and |objective - oracle| <= max(1e-4 * |oracle|, 1e-6), the
# manifest's tolerance; otherwise it names the miss.
#
# THE DETERMINISM RULE. The farm's perturbations and the certification draws
# are seeded from the document, so repetitions of one variant on a CPU engine
# must agree on their whole outcome tuple; aggregate prints a `FINDING` line for
# a CPU group that does not, and a RATE line for any other group whose tuples
# differ.

from __future__ import annotations

import argparse
import glob
import hashlib
import json
import os
import re
import statistics
import sys

ROW_FIELDS = [
    "instance", "family", "params_hash", "columns", "policy", "rate", "engine",
    "placement", "label", "exit", "verdict", "objective", "oracle", "wall_s",
    "rounds_span_s", "rounds", "productive_rounds", "mid_rounds", "farm_stamps",
    "proposed", "distinct", "admitted", "rejected_nonimproving", "rejected_cost",
    "rejected_malformed", "certifying_solves", "riders_sent", "settlement",
    "start_utc", "end_utc", "run_rc", "quiet_after",
    "master_rounds", "master_objective",
]
OUTCOME_FIELDS = ["exit", "verdict", "rounds", "productive_rounds", "mid_rounds",
                  "farm_stamps", "proposed", "distinct", "admitted", "certifying_solves",
                  "riders_sent", "settlement"]
VARIANT_FIELDS = ["instance", "columns", "policy", "rate", "engine", "placement"]
CPU_ENGINES = {"highs", "clp", "cbc", "symphony"}

PUBLISH = re.compile(r"phase=publish; round=(\d+); block=(-?\d+); subproblem_service_id=(\d+); "
                     r"iteration=(\d+); outcome=([a-z_]+); monotonic_us=(\d+)")
MASTER = re.compile(r"phase=master; round=(\d+); objective=([^;\"\s]+)(?:; phase1=([01]))?; "
                    r"monotonic_us=(\d+)")
RIDER = re.compile(r"phase=rider_publish; round=(\d+); block=(-?\d+); subproblem_service_id=(\d+); "
                   r"iteration=(\d+); outcome=sent")
STAMP = re.compile(r"subproblem_id=(\d+); engine=(\S+?); round=(\d+); K=(\d+); K_effective=(\d+); "
                   r"proposed=(\d+); distinct=(\d+); admitted=(\d+); rejected_nonimproving=(\d+); "
                   r"rejected_cost=(\d+); rejected_malformed=(\d+)")
EVENT = re.compile(r"block=(\d+); round=(\d+); event=([a-z_]+)")
SETTLE = re.compile(r"event=terminal_settle;[^\"\n]*")
PRICING = re.compile(r"subproblem_service_id=(\d+); engine=(\S+?); termination=(\S+?); "
                     r"objective=([-0-9.eE+naif]+);")


def read(path):
    try:
        with open(path, "rb") as h:
            return h.read().decode("utf-8", "replace")
    except OSError:
        return ""


def master_streams(run):
    """rmp.err / rmp.out first (the root), then rmp2, rmp3 ... (the mids)."""
    names = sorted((os.path.basename(p)[:-4] for p in glob.glob(os.path.join(run, "rmp*.err"))),
                   key=lambda n: (len(n), n))
    return [(n, read(os.path.join(run, n + ".err")), read(os.path.join(run, n + ".out")))
            for n in names]


def manifest_row(path, row_id):
    for line in read(path).split("\n"):
        if line and not line.startswith("#"):
            cells = line.split("\t")
            if cells[0] == row_id:
                return cells
    raise SystemExit("collect.py: no manifest row %r in %s" % (row_id, path))


def rounds_of(err):
    rounds = {}
    for m in PUBLISH.finditer(err):
        r = int(m.group(1))
        rounds.setdefault(r, []).append((int(m.group(2)), m.group(3), int(m.group(4)),
                                          int(m.group(6))))
    return rounds


def productive(rounds, out, mark):
    price = re.compile(re.escape(mark) + r"(\d+) iter=(\d+) n=(\d+) fp=([0-9a-f]{16}) fpx=([0-9a-f]{16})")
    vec = {}
    for m in price.finditer(out):
        vec[(m.group(1), int(m.group(2)))] = "n=%s fp=%s" % (m.group(3), m.group(4))
    prev, count, missing = None, 0, 0
    for r in sorted(rounds):
        key = []
        for block, sid, it, _ in sorted(rounds[r]):
            if (sid, it) not in vec:
                missing += 1
            key.append("b%d[%s]" % (block, vec.get((sid, it), "?")))
        key = " ".join(key)
        if key != prev:
            count += 1
        prev = key
    return count, missing


def oracle_verdict(status, objective, oracle):
    if status != "optimal":
        return "miss:status=%s" % (status or "none")
    try:
        o, v = float(oracle), float(objective)
    except (TypeError, ValueError):
        return "miss:objective=%s oracle=%s" % (objective, oracle)
    if abs(v - o) <= max(1e-4 * abs(o), 1e-6):
        return "at-oracle"
    return "miss:objective=%s oracle=%s" % (objective, oracle)


def parse(args):
    run = args.run or os.path.join(args.workdir, "run")
    if args.oracle is not None:
        family, params, oracle = "-", "-", args.oracle
    else:
        cells = manifest_row(args.manifest, args.row)
        family, params, oracle = cells[1], cells[2], cells[4]
    masters = master_streams(run)
    root_err = masters[0][1] if masters else ""
    root_out = masters[0][2] if masters else ""
    rounds = rounds_of(root_err)
    prod, missing = productive(rounds, root_out, args.price_mark) if rounds else (0, 0)
    # A mid runs one inner campaign per request from above, and its round
    # counter may start again in each: its rounds are counted as the changes of
    # round number along its publish lines, in stream order.
    mid_rounds = 0
    for (_, err, _) in masters[1:]:
        prev = None
        for m in PUBLISH.finditer(err):
            if m.group(1) != prev:
                mid_rounds += 1
            prev = m.group(1)
    stamps = [m.groups() for (_, err, _) in masters for m in STAMP.finditer(err)]
    sums = [sum(int(s[i]) for s in stamps) for i in range(5, 11)]
    events = {}
    for (_, err, _) in masters:
        for m in EVENT.finditer(err):
            events[m.group(3)] = events.get(m.group(3), 0) + 1
    certifying = events.get("certified_inline", 0) + events.get("certified_at_terminal", 0)
    riders = sum(len(RIDER.findall(err)) for (_, err, _) in masters)
    master_records = [m.groups() for m in MASTER.finditer(root_err)]
    settle = SETTLE.search(root_err)
    settlement = settle.group(0).strip().replace("\t", " ") if settle else "-"
    # From the first publish to the last stamp of ANY pricing phase at the root
    # (replies, farm and rider exchanges, deadlines), so the final round's
    # pricing is inside the span.
    times = [t for r in rounds.values() for (_, _, _, t) in r]
    stamps_us = [int(x) for x in re.findall(r"; monotonic_us=(\d+)", root_err)]
    span = (max(stamps_us) - min(times)) / 1e6 if times and stamps_us else 0.0
    status, objective = "", ""
    try:
        overall = json.loads(read(os.path.join(run, "app", "results.json")))["overall"]
        status = overall.get("status", "") or ""
        objective = overall.get("objectiveValue", "")
    except (ValueError, KeyError, TypeError):
        pass
    exit_code = read(os.path.join(run, "app_exit_code")).strip() or "-"
    verdict = oracle_verdict(status, objective, oracle)
    if args.quiet_after != "yes":
        verdict = "miss:host-not-quiet-after"
    row = {
        "instance": args.row, "family": family,
        "params_hash": hashlib.sha256(params.encode("ascii")).hexdigest()[:12],
        "columns": str(args.columns), "policy": args.policy, "rate": args.rate,
        "engine": args.engine, "placement": args.placement, "label": args.label,
        "exit": exit_code, "verdict": verdict, "objective": str(objective) or "-",
        "oracle": oracle, "wall_s": "%.3f" % float(args.wall), "rounds_span_s": "%.3f" % span,
        "rounds": str(len(rounds)), "productive_rounds": str(prod), "mid_rounds": str(mid_rounds),
        "farm_stamps": str(len(stamps)), "proposed": str(sums[0]), "distinct": str(sums[1]),
        "admitted": str(sums[2]), "rejected_nonimproving": str(sums[3]),
        "rejected_cost": str(sums[4]), "rejected_malformed": str(sums[5]),
        "certifying_solves": str(certifying), "riders_sent": str(riders),
        "settlement": settlement, "start_utc": args.start_utc, "end_utc": args.end_utc,
        "run_rc": str(args.run_rc), "quiet_after": args.quiet_after,
        "master_rounds": str(len(set(r[0] for r in master_records))),
        "master_objective": master_records[-1][1] if master_records else "-",
    }
    new = not os.path.exists(args.tsv) or os.path.getsize(args.tsv) == 0
    with open(args.tsv, "ab") as h:
        if new:
            h.write(("\t".join(ROW_FIELDS) + "\n").encode("ascii"))
        h.write(("\t".join(row[f] for f in ROW_FIELDS) + "\n").encode("ascii", "replace"))
    traj = write_trajectory(args, run, rounds, masters)
    for f in ROW_FIELDS:
        if f != "verdict":
            print("%s=%s" % (f, row[f]))
    print("price_vectors_missing=%d" % missing)
    print("master_records=%d" % len(master_records))
    print("events=%s" % " ".join("%s:%d" % kv for kv in sorted(events.items())))
    print("trajectory=%s" % traj)
    print("verdict=%s" % verdict)
    return 0


def replies_by_iteration(run, mark):
    """{(service id, iteration): pricing objective}: each process's reply marks
    (its .out) zipped in order with its pricing_round lines (its .err)."""
    reply = re.compile(re.escape(mark) + r"[^\n]*?subprob_service=(\d+) iter=(\d+)")
    out = {}
    for err_path in sorted(glob.glob(os.path.join(run, "*.err"))):
        marks = reply.findall(read(err_path[:-4] + ".out"))
        objs = PRICING.findall(read(err_path))
        if marks and len(marks) == len(objs):
            for (sid, it), o in zip(marks, objs):
                out[(sid, int(it))] = o[3]
    return out


def write_trajectory(args, run, rounds, masters):
    base = os.path.splitext(args.tsv)[0]
    name = "%s.%s_k%s_%s_%s_%s.traj.tsv" % (base, args.row, args.columns, args.policy,
                                              args.engine, args.start_utc.replace(":", ""))
    t0 = min((t for r in rounds.values() for (_, _, _, t) in r), default=0)
    objective = replies_by_iteration(run, args.subprob_mark)
    root_err = masters[0][1] if masters else ""
    farm = {}
    for m in re.finditer(r"phase=farm_publish; round=(\d+);", root_err):
        farm[int(m.group(1))] = farm.get(int(m.group(1)), 0) + 1
    rider = {}
    for m in RIDER.finditer(root_err):
        rider[int(m.group(1))] = rider.get(int(m.group(1)), 0) + 1
    master = {}
    for m in MASTER.finditer(root_err):
        master[int(m.group(1))] = (m.group(2), m.group(3) or "-")
    lines = ["# trajectory of %s: per pricing round of the root, t (seconds from the first "
             "publish), the blocks published, each block's k = 1 reply objective "
             "(<service id>:<objective>, - when the reply carried none), the farm "
             "exchanges and the riders published in that round, and the master's "
             "objective record of that round and its phase1 field (- where none)" % args.row,
             "round\tt_s\tblocks\tk1_objectives\tfarm_exchanges\triders\tmaster_objective"
             "\tmaster_phase1"]
    for r in sorted(rounds):
        objs = " ".join("%s:%s" % (sid, objective.get((sid, it), "-"))
                        for (_, sid, it, _) in sorted(rounds[r]))
        lines.append("%d\t%.6f\t%d\t%s\t%d\t%d\t%s\t%s" % (
            (r, (min(t for (_, _, _, t) in rounds[r]) - t0) / 1e6, len(rounds[r]), objs,
             farm.get(r, 0), rider.get(r, 0)) + master.get(r, ("-", "-"))))
    with open(name, "wb") as h:
        h.write(("\n".join(lines) + "\n").encode("ascii", "replace"))
    return name


# ===========================================================================
#  AGGREGATE
# ===========================================================================
def rows_of(paths):
    rows = []
    for p in paths:
        lines = [l for l in read(p).split("\n") if l and not l.startswith("#")]
        if not lines:
            continue
        head = lines[0].split("\t")
        for l in lines[1:]:
            rows.append(dict(zip(head, l.split("\t"))))
    return rows


def med(values):
    return statistics.median(values) if values else float("nan")


def aggregate(args):
    rows = rows_of(args.files)
    groups = {}
    for r in rows:
        groups.setdefault(tuple(r[f] for f in VARIANT_FIELDS), []).append(r)
    print("# groups: %d over %d rows" % (len(groups), len(rows)))
    print("group\tn\twall_median_s\twall_spread_s\trounds_median\trounds_spread\tat_oracle")
    stats = {}
    for key in sorted(groups):
        g = groups[key]
        walls = [float(r["wall_s"]) for r in g]
        rnds = [int(r["rounds"]) for r in g]
        ok = sum(1 for r in g if r["verdict"] == "at-oracle")
        stats[key] = (med(walls), med(rnds))
        print("%s\t%d\t%.3f\t%.3f\t%g\t%d\t%d/%d" % ("|".join(key), len(g), med(walls),
                                                     max(walls) - min(walls), med(rnds),
                                                     max(rnds) - min(rnds), ok, len(g)))
    for key in sorted(groups):
        tuples = {}
        for r in groups[key]:
            t = tuple(r[f] for f in OUTCOME_FIELDS)
            tuples[t] = tuples.get(t, 0) + 1
        if len(tuples) > 1:
            n = len(groups[key])
            kind = "FINDING determinism" if key[4] in CPU_ENGINES else "RATE"
            for t, c in sorted(tuples.items(), key=lambda kv: -kv[1]):
                print("%s %s: %d/%d %s" % (kind, "|".join(key), c, n,
                                           " ".join("%s=%s" % kv for kv in zip(OUTCOME_FIELDS, t))))
    print("# wall and rounds against K (instance|policy|rate|engine|placement: K=wall/rounds ...)")
    by = {}
    for key, (w, rd) in stats.items():
        by.setdefault((key[0],) + key[2:], []).append((int(key[1]), w, rd))
    for k in sorted(by):
        print("%s\t%s" % ("|".join(k), " ".join("K=%d:%.3f/%g" % v for v in sorted(by[k]))))
    print("# placement multipliers against local (instance|K|policy|rate|engine: placement=x)")
    by = {}
    for key, (w, _) in stats.items():
        by.setdefault(key[:5], {})[key[5]] = w
    for k in sorted(by):
        if "local" in by[k] and len(by[k]) > 1 and by[k]["local"] > 0:
            print("%s\t%s" % ("|".join(k), " ".join("%s=%.3f" % (p, w / by[k]["local"])
                                                     for p, w in sorted(by[k].items()))))
    print("# the policy dial (instance|K|engine|placement: policy/rate=wall)")
    by = {}
    for key, (w, _) in stats.items():
        by.setdefault((key[0], key[1], key[4], key[5]), []).append(("%s/%s" % (key[2], key[3]), w))
    for k in sorted(by):
        if len(by[k]) > 1:
            print("%s\t%s" % ("|".join(k), " ".join("%s=%.3f" % v for v in sorted(by[k]))))
    return 0


def main(argv):
    ap = argparse.ArgumentParser(prog="collect.py")
    sub = ap.add_subparsers(dest="mode", required=True)
    p = sub.add_parser("parse")
    for name in ("row", "tsv", "price-mark", "subprob-mark", "columns", "policy", "rate",
                 "engine", "placement", "label", "run-rc", "quiet-after", "start-utc",
                 "end-utc", "wall"):
        p.add_argument("--" + name, required=True)
    p.add_argument("--workdir", default="")
    p.add_argument("--run", default="")
    p.add_argument("--manifest", default="")
    p.add_argument("--oracle", default=None)
    a = sub.add_parser("aggregate")
    a.add_argument("files", nargs="+")
    args = ap.parse_args(argv)
    return parse(args) if args.mode == "parse" else aggregate(args)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
