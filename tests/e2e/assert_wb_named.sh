#!/usr/bin/env bash
#
# assert_wb_named.sh -- assertions for the DOCUMENT-NAMED CHILDREN lane
# (scenario wb-named).
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# Reads a workdir produced by run_workbench.sh --scenario wb-named and asserts
# what the deployment did with the committed four-child performance exemplar,
# whose children the document names by explicit service ids:
#
#   * the plan holds exactly FOUR spawn actions for the subproblem role,
#     instances svc10028, svc10038, svc10048 and svc10058, each carrying its
#     document id as stageServiceId and the sub1 template as its stagedDir,
#     through pf_Launch on this host; no attach action for a child and no
#     staged-pool instance among them; the control plane and the root master
#     are not in the plan's spawns (the harness started them), and the root
#     stays the attach of its document id;
#   * `deploy start` owned the four children and nothing else, each READY,
#     each row carrying the supervisor's note that this deployment owns no
#     Register; the Register the harness started acknowledged each child at
#     its document id; each staged copy's pf_Subprob_Service_Id.ini names its
#     document id while the template's still names its own;
#   * the run reached the oracle of the exemplar's row in
#     tests/fixtures/perf/MANIFEST.tsv, under the tolerance rule its header
#     states (both read there, never restated);
#   * `deploy stop` drained the four through their channels and left no owned
#     process alive; the census reads 3 before (the harness's reg, ovr and
#     rmp), 7 with the children up, 3 after; the harness's InfoRepo is still
#     listening.
#
# Usage: assert_wb_named.sh <workdir>
# Exit status: 0 all assertions passed, 1 otherwise.

set -uo pipefail

WORKDIR="${1:-}"
if [ -z "$WORKDIR" ] || [ ! -d "$WORKDIR" ]; then
  echo "usage: assert_wb_named.sh <workdir>" >&2
  exit 2
fi

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
# marks.sh is constants only: the Register's acknowledgement mark, spelled once.
. "$(dirname "${BASH_SOURCE[0]}")/marks.sh"

MANIFEST="$REPO_ROOT/tests/fixtures/perf/MANIFEST.tsv"

FAILURES=0
CHECKS=0
OUT="$WORKDIR/out"

pass() { CHECKS=$((CHECKS + 1)); echo "PASS  $*"; }
bad()  { CHECKS=$((CHECKS + 1)); FAILURES=$((FAILURES + 1)); echo "FAIL  $*"; }

want_rc() {
  local label="$1" expected="$2" what="$3" actual
  actual="$(cat "$OUT/$label.rc" 2>/dev/null)"
  if [ "$actual" = "$expected" ]; then
    pass "$what (exit $expected)"
  else
    bad "$what: expected exit $expected, got '${actual:-<none>}'"
  fi
}

REPORT=$(python3 - "$OUT" "$WORKDIR" "$MANIFEST" "$PF_LIB_REGISTER_ACK_MARK" <<'PY'
import json, os, re, sys

out, workdir, manifest, ack_mark = sys.argv[1], sys.argv[2], sys.argv[3], sys.argv[4]
failures = 0

def ok(msg):
    print("PASS  " + msg)

def bad(msg):
    global failures
    failures += 1
    print("FAIL  " + msg)

def load(label):
    try:
        with open(os.path.join(out, label + ".json")) as handle:
            return json.load(handle)
    except Exception as exc:                       # noqa: BLE001 - reported, not raised
        bad("%s: its --json answer is unreadable (%s)" % (label, exc))
        return None

def readfile(name):
    try:
        with open(os.path.join(workdir, name)) as handle:
            return handle.read().strip()
    except Exception:
        return ""

IDS = [10028, 10038, 10048, 10058]
INSTANCES = ["svc%d" % i for i in IDS]
POOL = {"sub1", "sub2", "sub3"}

#------------------------------------------------- the oracle, from the manifest
oracle = None
rel = absolute = None
try:
    with open(manifest) as handle:
        text = handle.read()
    for line in text.split("\n"):
        cells = line.split("\t")
        if cells and cells[0] == "f1_exemplar":
            oracle = float(cells[4])
    rule = re.search(r"\|objective - oracle\| <= max\(([0-9.eE+-]+) \* \|oracle\|, ([0-9.eE+-]+)\)", text)
    if rule:
        rel, absolute = float(rule.group(1)), float(rule.group(2))
except Exception as exc:                           # noqa: BLE001 - reported, not raised
    bad("oracle: the manifest is unreadable (%s)" % exc)
if oracle is not None and rel is not None:
    tol = max(rel * abs(oracle), absolute)
    ok("oracle: %.6f and its tolerance rule max(%g * |oracle|, %g) read from MANIFEST.tsv's f1_exemplar row and header" % (oracle, rel, absolute))
else:
    tol = None
    bad("oracle: the f1_exemplar row or the header's tolerance rule was not found in MANIFEST.tsv")

#--------------------------------------------------------------- deploy plan
plan = load("plan")
if plan is not None:
    actions = plan.get("actions") or []
    children = [a for a in actions if a.get("serviceRole") == "priceSubproblem"]
    spawns = [a for a in children if a.get("action") == "spawn"]
    if len(spawns) == 4 and sorted(a.get("instance") for a in spawns) == INSTANCES:
        ok("plan: exactly four spawn actions for the subproblem role, instances %s" % ", ".join(INSTANCES))
    else:
        bad("plan: the subproblem spawns are %r" % [a.get("instance") for a in spawns])
    if spawns and all(a.get("stageServiceId") == int(a.get("instance", "svc0")[3:]) for a in spawns) \
            and sorted(a.get("stageServiceId") for a in spawns) == IDS:
        ok("plan: each spawn carries its document id as stageServiceId (%s)" % ", ".join(str(i) for i in IDS))
    else:
        bad("plan: stageServiceId values are %r" % [(a.get("instance"), a.get("stageServiceId")) for a in spawns])
    if spawns and all((a.get("stagedDir") or "").endswith("/sub1") for a in spawns):
        ok("plan: each spawn stages from the sub1 template")
    else:
        bad("plan: stagedDir values are %r" % [a.get("stagedDir") for a in spawns])
    if spawns and all(a.get("binary") == "pf_SubService" and a.get("provider") == "launch" and a.get("host") == "here"
                      and (a.get("readiness") or {}).get("kind") == "registry_registration" for a in spawns):
        ok("plan: each spawn is pf_SubService through pf_Launch on this host, gated on its registration")
    else:
        bad("plan: binaries, providers or readiness are %r" % [(a.get("binary"), a.get("provider"), (a.get("readiness") or {}).get("kind")) for a in spawns])
    attached_children = [a for a in children if a.get("action") == "attach"]
    if not attached_children:
        ok("plan: no attach action for a child")
    else:
        bad("plan: %d child(ren) still attach" % len(attached_children))
    pooled = [a.get("instance") for a in actions if a.get("instance") in POOL]
    if not pooled:
        ok("plan: no staged-pool instance among the actions")
    else:
        bad("plan: pool instances present: %r" % pooled)
    plane = [a.get("instance") for a in actions if a.get("action") == "spawn" and a.get("serviceRole") != "priceSubproblem"]
    info = plan.get("infoRepo") or {}
    if not plane and info.get("spawn") is False:
        ok("plan: the control plane and the master are not among the plan's spawns, and no InfoRepo is spawned")
    else:
        bad("plan: other spawns %r, infoRepo %r" % (plane, info))
    root = [a for a in actions if a.get("serviceRole") == "priceMaster"]
    if len(root) == 1 and root[0].get("action") == "attach" and root[0].get("serviceIds") == [1038]:
        ok("plan: the root master stays the attach of its document id 1038")
    else:
        bad("plan: the master actions are %r" % [(a.get("action"), a.get("serviceIds")) for a in root])
    if plan.get("profile") == "wb-named" and plan.get("conductorHost") == "here":
        ok("plan: the profile is the lane's (wb-named, conductorHost here)")
    else:
        bad("plan: profile fields are %r %r" % (plan.get("profile"), plan.get("conductorHost")))

before = readfile("census_before.txt")
after_plan = readfile("census_after_plan.txt")
if before == "3" and after_plan == "3":
    ok("plan: resolving the plan started nothing (census 3 before and after: the harness's reg, ovr and rmp)")
else:
    bad("plan: the census across deploy plan is %r -> %r, expected 3 -> 3" % (before, after_plan))

#-------------------------------------------------------------- deploy start
started = load("start")
if started is not None:
    processes = started.get("processes") or []
    owned = [p for p in processes if p.get("owned")]
    if started.get("ownedCount") == 4 and sorted(p.get("instance") for p in owned) == INSTANCES:
        ok("start: the deployment owns the four children and nothing else")
    else:
        bad("start: ownedCount %r, owned %r" % (started.get("ownedCount"), [p.get("instance") for p in owned]))
    if owned and all(p.get("status") == "ready" and p.get("readiness") == "registry_registration" for p in owned):
        ok("start: every child reached READY by the registration gate")
    else:
        bad("start: statuses are %r" % [(p.get("instance"), p.get("status"), p.get("readiness")) for p in owned])
    notes = {p.get("readinessNote", "") for p in owned}
    if len(notes) == 1 and "does not own a Register service" in list(notes)[0]:
        ok("start: each row carries the supervisor's note that this deployment owns no Register")
    else:
        bad("start: readiness notes are %r" % notes)
    if owned and all(p.get("channelState") == "attached" and p.get("provider") == "launch" for p in owned):
        ok("start: every child is the child of a pf_Launch on this host, its channel attached")
    else:
        bad("start: channels are %r" % [(p.get("instance"), p.get("provider"), p.get("channelState")) for p in owned])

after_start = readfile("census_after_start.txt")
if after_start == "7":
    ok("start: the census reads 7 with the four children up")
else:
    bad("start: the census after deploy start is %r, expected 7" % after_start)

#----------------------------------------------- the registrations, the copies
reg = readfile("reg.out")
acked = [i for i in IDS if any(l.startswith(ack_mark + " service_id=%d " % i) for l in reg.split("\n"))]
if acked == IDS:
    ok("register: the harness's Register acknowledged each child at its document id (%s)" % ", ".join(str(i) for i in IDS))
else:
    bad("register: acknowledged %r of %r" % (acked, IDS))
staged = {}
for line in readfile("out/staged_ids.txt").split("\n"):
    if " " in line:
        name, value = line.split(" ", 1)
        staged[name] = value
if all(staged.get("svc%d" % i) == "%d" % i for i in IDS):
    ok("staging: each staged copy's pf_Subprob_Service_Id.ini names its document id")
else:
    bad("staging: the copies' ids are %r" % staged)
if staged.get("template") == readfile("sub1/pf_Subprob_Service_Id.ini") and staged.get("template"):
    ok("staging: the sub1 template's own id file is unchanged (%s)" % staged.get("template"))
else:
    bad("staging: the template's id file reads %r" % staged.get("template"))

#----------------------------------------------------------------------- run
submitted = load("run")
if submitted is not None:
    if submitted.get("exitCode") == 0:
        ok("run: the submission exited 0")
    else:
        bad("run: pf_App exited %r" % submitted.get("exitCode"))
    if submitted.get("status") == "optimal":
        ok("run: the envelope status is optimal")
    else:
        bad("run: status is %r" % submitted.get("status"))
    value = submitted.get("objective")
    if tol is not None and isinstance(value, (int, float)) and abs(float(value) - oracle) <= tol:
        ok("run: objective %.6f at the manifest's oracle %.6f within %.3g" % (float(value), oracle, tol))
    else:
        bad("run: objective %r, expected %r within %r" % (value, oracle, tol))

#---------------------------------------------------------------- deploy stop
stopped = load("stop")
if stopped is not None:
    drained = stopped.get("drained") or []
    if len(drained) == 4 and all(e.get("drainedBy") == "term" for e in drained):
        ok("stop: the four children were drained through their channels (drainedBy=term)")
    else:
        bad("stop: drained %r" % [(e.get("instance"), e.get("drainedBy")) for e in drained])
    left = stopped.get("leftRunning") or []
    if len(left) == 1 and left[0].get("binding") == "root/priceMaster" and "never started it" in (left[0].get("reason") or ""):
        ok("stop: the one service left running is the root master it attached to, saying why -- this deployment never started it")
    else:
        bad("stop: leftRunning is %r, expected the root master's attach alone" % left)
    if not (stopped.get("notSignalled") or []):
        ok("stop: every channel was reached at drain time")
    else:
        bad("stop: notSignalled is %r" % stopped.get("notSignalled"))

alive = readfile("owned_alive_after_stop.txt")
# the check's file missing (or not a file) says nothing about the owned processes: it is not "none alive"
if not os.path.isfile(os.path.join(workdir, "owned_alive_after_stop.txt")):
    bad("stop: the audit of the owned processes (owned_alive_after_stop.txt) is missing: nothing says they are gone")
elif alive == "":
    ok("stop: NO owned process remains, checked against the recorded pid set")
else:
    bad("stop: these owned processes are still alive: %r" % alive.replace("\n", "; "))
after_stop = readfile("census_after_stop.txt")
if after_stop == "3":
    ok("stop: the census is back at 3 (the harness's own services live until teardown)")
else:
    bad("stop: the census after deploy stop is %r, expected 3" % after_stop)
if readfile("inforepo_after_stop.txt") == "inforepo_listening=1":
    ok("stop: the harness's InfoRepo is still listening -- the deployment started none and stopped none")
else:
    bad("stop: the harness's InfoRepo is not listening after the stop")

print("__FAILURES__=%d" % failures)
PY
)

echo "$REPORT" | grep -v '^__FAILURES__='
PY_FAILURES="$(printf '%s\n' "$REPORT" | sed -n -E 's/^__FAILURES__=([0-9]+)$/\1/p')"
PY_CHECKS="$(printf '%s\n' "$REPORT" | grep -c -E '^(PASS|FAIL)  ')"
CHECKS=$((CHECKS + PY_CHECKS))
FAILURES=$((FAILURES + ${PY_FAILURES:-1}))

want_rc ping                0 "cli: ping"
want_rc import              0 "cli: spec import"
want_rc plan                0 "cli: deploy plan --profile"
want_rc start               0 "cli: deploy start --profile"
want_rc status_after_start  0 "cli: deploy status"
want_rc run                 0 "cli: run --wait"
want_rc stop                0 "cli: deploy stop"
want_rc conductor_stop      0 "cli: conductor stop"

if grep -qx 'socket_present=0' "$OUT/conductor_residue.txt" 2>/dev/null \
   && grep -qx 'lock_present=0' "$OUT/conductor_residue.txt" 2>/dev/null; then
  pass "conductor stop: no socket and no lock left behind"
else
  bad "conductor stop: a socket or a lock was left behind"
fi

# No pf_Launch of this lane may survive it: the launchers exit with their
# children. Counted by the launchers' --into paths under this lane's run root.
LANE_RUN_ROOT="$(sed -n 's/^run_root=//p' "$OUT/launch_files.txt" 2>/dev/null | head -1)"
LAUNCHERS_LEFT="$(pgrep -c -f -- "--into ${LANE_RUN_ROOT:-$WORKDIR/runs}/" 2>/dev/null || true)"
if [ "${LAUNCHERS_LEFT:-0}" = 0 ]; then
  pass "teardown: no pf_Launch of this deployment survives it"
else
  bad "teardown: $LAUNCHERS_LEFT pf_Launch process(es) of this deployment still run"
fi

if [ "$FAILURES" != 0 ]; then
  echo "ASSERT FAIL  (wb-named) -- $FAILURES of $CHECKS check(s) failed"
  exit 1
fi

echo "ASSERT PASS  (wb-named) -- $CHECKS check(s)"
exit 0
