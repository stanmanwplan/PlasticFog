#!/usr/bin/env bash
#
# assert_nested_abort.sh -- the verdict of
# `run_nested.sh --pause-when before-submit ... --chaos rmp2=<spec> --expect-abort CODE`
# (one such spec names drop_first_price_samples).
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# WHAT IT CLAIMS. The knob keeps the named child (the mid, rmp2) from ever
# answering, in every campaign the lane runs, so the product owes a NAMED
# outcome inside the application's window instead of a hang:
#
#   1. every campaign's application exits 9 (exit_ServiceFailure: the abort
#      envelope arrived) and its envelope says status "error";
#   2. each envelope's serviceErrors names ONLY the child, with CODE:
#      exactly [(CODE, subproblem:<child>)] -- no other block named;
#   3. the root's stream records the child's no-solution outcome with the
#      cause CODE stands for (children_not_ready or reply_timeout), and no
#      other child's;
#   4. for transport.children_not_ready, the root's named WARNING record
#      (scope=subproblem:<child>) and its readiness summary (outcome=not_ready,
#      waited_ms within a second of the window it names) are there once per
#      campaign;
#   5. no transport.stale_reply on any service stream;
#   6. the lane's wall time is under its bound: 60 s, plus the root's reply
#      deadline (read off its own resolution record) when CODE is
#      transport.timeout;
#   7. no service had to be SIGKILLed at teardown.
#
# Usage: assert_nested_abort.sh <workdir> <code> <child-service-id> <elapsed-seconds>
# Exit status: 0 every check held, 1 otherwise.

set -uo pipefail

WORKDIR="${1:-}"
CODE="${2:-}"
CHILD="${3:-}"
ELAPSED="${4:-}"
[ -n "$WORKDIR" ] && [ -d "$WORKDIR" ] || { echo "assert_nested_abort.sh: workdir missing" >&2; exit 1; }
[ -n "$CODE" ] && [ -n "$CHILD" ] && [ -n "$ELAPSED" ] \
  || { echo "usage: assert_nested_abort.sh <workdir> <code> <child-service-id> <elapsed-seconds>" >&2; exit 1; }

python3 - "$WORKDIR" "$CODE" "$CHILD" "$ELAPSED" <<'PY'
import glob, json, os, re, sys
workdir, code, child, elapsed = sys.argv[1], sys.argv[2], sys.argv[3], int(sys.argv[4])
failed = []
def ok(msg):  print("PASS  " + msg)
def bad(msg): print("FAIL  " + msg); failed.append(msg)
def read(path):
    with open(path, "rb") as handle:
        return handle.read().decode("utf-8", "replace").splitlines()

print("---- nested named abort (%s naming subproblem:%s) ----" % (code, child))
causes = {"transport.children_not_ready": "children_not_ready", "transport.timeout": "reply_timeout"}
cause = causes.get(code)
if cause is None:
    bad("code %s: this verdict knows transport.children_not_ready and transport.timeout" % code)
    print("ASSERT FAIL  (nested-abort %s)" % code); sys.exit(1)

campaigns = sorted(int(m.group(1)) for m in
                   (re.match(r"app(\d+)_exit_code$", os.path.basename(p))
                    for p in glob.glob(workdir + "/app*_exit_code")) if m)
(ok if campaigns else bad)("campaigns run: %s" % campaigns)
for index in campaigns:
    exit_code = read("%s/app%d_exit_code" % (workdir, index))[0].strip()
    (ok if exit_code == "9" else bad)("campaign %d: app exit %s (9: the abort envelope arrived)" % (index, exit_code))
    try:
        with open("%s/app/results%d.json" % (workdir, index)) as handle:
            overall = json.load(handle)["overall"]
    except Exception as error:
        bad("campaign %d: no results document (%s)" % (index, error)); continue
    status = overall.get("status")
    (ok if status == "error" else bad)("campaign %d: envelope status %s" % (index, status))
    pairs = [(e.get("code"), e.get("scope")) for e in overall.get("serviceErrors") or []]
    want = [(code, "subproblem:%s" % child)]
    (ok if pairs == want else bad)("campaign %d: serviceErrors %s (expected exactly %s)" % (index, pairs, want))

root = read(workdir + "/rmp.err")
parked = [re.search(r"event=no_solution; block=-?\d+; subproblem_service_id=(\d+); cause=([a-z_]+);", l) for l in root]
parked = [(m.group(1), m.group(2)) for m in parked if m]
named = [p for p in parked if p == (child, cause)]
others = [p for p in parked if p[0] != child]
(ok if len(named) >= len(campaigns) else bad)(
    "root: %d no-solution outcome(s) for %s with cause=%s (at least one per campaign, %d)" % (len(named), child, cause, len(campaigns)))
(ok if not others else bad)("root: no other child's no-solution outcome (%s)" % others)

if code == "transport.children_not_ready":
    warn = [l for l in root if '"code":"transport.children_not_ready"' in l]
    mine = [l for l in warn if "scope=subproblem:%s;" % child in l]
    (ok if len(mine) == len(campaigns) and len(warn) == len(mine) else bad)(
        "root: %d transport.children_not_ready record(s) naming subproblem:%s, %d in all (one per campaign, %d)"
        % (len(mine), child, len(warn), len(campaigns)))
    summaries = [re.search(r"outcome=not_ready; children=[0-9,]+; missing=([0-9,]+);.*?waited_ms=(\d+); window_seconds=(\d+)", l)
                 for l in root if "phase=readiness" in l]
    summaries = [m for m in summaries if m]
    for m in summaries:
        print("NOTE  root: readiness window closed, missing=%s waited_ms=%s window_seconds=%s" % m.groups())
    # The lower bound sits 10 ms under the window: the master reads waited_ms
    # off the steady clock, truncated to whole milliseconds, just before it
    # compares the clock with the deadline, so a wait that ends at the
    # deadline can record one millisecond less than the window.
    inside = [m for m in summaries if m.group(1) == child
              and int(m.group(3)) * 1000 - 10 <= int(m.group(2)) < int(m.group(3)) * 1000 + 1000]
    (ok if len(inside) == len(campaigns) and len(summaries) == len(inside) else bad)(
        "root: %d not_ready summary(ies) naming only %s, each closing within a second of its window" % (len(inside), child))

stale = 0
for path in glob.glob(workdir + "/*.err"):
    if os.path.basename(path).startswith(("app", "cmd_")):
        continue
    stale += sum(1 for l in read(path) if '"code":"transport.stale_reply"' in l)
(ok if stale == 0 else bad)("no transport.stale_reply on any service stream (%d)" % stale)

bound = 60
if code == "transport.timeout":
    deadline = [re.search(r"PF_SUBPROB_REPLY_TIMEOUT_SECONDS; source=\w+; effective_seconds=(\d+)", l) for l in root]
    deadline = [int(m.group(1)) for m in deadline if m]
    bound += deadline[0] if deadline else 600
(ok if elapsed < bound else bad)("wall time %ds under %ds" % (elapsed, bound))

summary = read(workdir + "/summary.txt")
killed = [l.strip() for l in summary if "SIGKILL required:" in l]
(ok if not killed else bad)("teardown: no SIGKILL (%s)" % killed)

print("ASSERT %s  (nested-abort %s naming subproblem:%s)" % ("FAIL" if failed else "PASS", code, child))
sys.exit(1 if failed else 0)
PY
