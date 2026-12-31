#!/usr/bin/env bash
#
# assert_wb_discover.sh -- assertions for the DEPLOYMENT lane (scenario wb-discover).
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# Reads a workdir produced by run_workbench.sh --scenario wb-discover and
# asserts the ATTACHING half of deployment: the harness pre-started the
# constellation exactly as run_generalized.sh does, the document's bindings
# use `query`, and `pf deploy start` must therefore bind to what is already
# running and START NOTHING. "Nothing" is measured against a process census
# rather than asserted, and `pf deploy stop` must leave every one of those
# services running -- they are the harness's, and the supervisor never
# signals what it did not start.
#
# THE ORACLE IS READ, NOT RESTATED, out of tests/e2e/assert_scenario.sh's
# pf002g row -- the same number run_generalized.sh asserts for the same model.
#
# Usage: assert_wb_discover.sh <workdir>
# Exit status: 0 all assertions passed, 1 otherwise.

set -uo pipefail

WORKDIR="${1:-}"
if [ -z "$WORKDIR" ] || [ ! -d "$WORKDIR" ]; then
  echo "usage: assert_wb_discover.sh <workdir>" >&2
  exit 2
fi

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"

ORACLE_OBJ="$(sed -n -E 's/^[[:space:]]*pf002g\) EXPECTED_OBJ=([0-9.]+).*/\1/p' \
  "$REPO_ROOT/tests/e2e/assert_scenario.sh" | head -1)"
ORACLE_TOL="$(sed -n -E 's/^TOL=([0-9.]+).*/\1/p' \
  "$REPO_ROOT/tests/e2e/assert_scenario.sh" | head -1)"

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

if [ -z "$ORACLE_OBJ" ] || [ -z "$ORACLE_TOL" ]; then
  bad "oracle: could not read the pf002g row out of assert_scenario.sh"
else
  pass "oracle: read from assert_scenario.sh's pf002g row, not restated here"
fi

REPORT=$(python3 - "$OUT" "$WORKDIR" "$ORACLE_OBJ" "$ORACLE_TOL" <<'PY_END'
import json, os, sys

out, workdir, oracle, tol = sys.argv[1], sys.argv[2], float(sys.argv[3]), float(sys.argv[4])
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

def common_import(app_id, expect_valid):
    imported = load("import")
    if imported is None:
        return
    if imported.get("app") == app_id:
        ok("import: the application id came from catalog.applicationId (%s)" % app_id)
    else:
        bad("import: app is %r" % imported.get("app"))
    if imported.get("unresolvedSources") == [] and imported.get("unresolvedCount") == 0:
        ok("import: ZERO unresolved sources -- the wb002 fixture is self-contained")
    else:
        bad("import: unresolved %r" % imported.get("unresolvedSources"))
    if len(imported.get("storedSources") or []) == 8:
        ok("import: 8 files stored (the document plus its 7 referenced resources)")
    else:
        bad("import: %d file(s) stored, expected 8" % len(imported.get("storedSources") or []))
    if expect_valid and imported.get("validationStatus") == "valid":
        ok("import: validationStatus is 'valid' -- the placement refusals retired at W3")
    elif expect_valid:
        bad("import: validationStatus is %r" % imported.get("validationStatus"))

def common_run():
    submitted = load("run")
    if submitted is None:
        return
    if submitted.get("exitCode") == 0:
        ok("run: the submission exited 0")
    else:
        bad("run: pf_App exited %r" % submitted.get("exitCode"))
    if submitted.get("status") == "optimal":
        ok("run: the envelope status is optimal")
    else:
        bad("run: status is %r" % submitted.get("status"))
    value = submitted.get("objective")
    if isinstance(value, (int, float)) and abs(float(value) - oracle) <= tol:
        ok("run: objective %.6g (oracle %.6g +/-%.3f, read from assert_scenario.sh)"
           % (float(value), oracle, tol))
    else:
        bad("run: objective %r, expected %.6g +/-%.3f" % (value, oracle, tol))

common_import("wb002.query", True)

#--------------------------------------------------------------- deploy plan
plan = load("plan")
if plan is not None:
    actions = plan.get("actions") or []
    if len(actions) == 4:
        ok("plan: FOUR actions -- one per binding, and NO infrastructure")
    else:
        bad("plan: %s action(s), expected 4" % len(actions))
    if actions and all(a.get("action") == "discover" for a in actions):
        ok("plan: EVERY action is discover, which is what the document asked for")
    else:
        bad("plan: actions are %r" % [a.get("action") for a in actions])
    info = plan.get("infoRepo") or {}
    if info.get("spawn") is False:
        ok("plan: NO InfoRepo is spawned -- a second one beside a live one would split discovery")
    else:
        bad("plan: infoRepo is %r" % info)
    kinds = {(a.get("readiness") or {}).get("kind") for a in actions}
    if kinds == {"registry_query"}:
        ok("plan: every discover action is decided by the registry query")
    else:
        bad("plan: readiness kinds are %r" % kinds)

#-------------------------------------------------------------- deploy start
started = load("start")
if started is not None:
    if started.get("ownedCount") == 0:
        ok("start: this deployment OWNS NOTHING -- it started not one process")
    else:
        bad("start: ownedCount is %r" % started.get("ownedCount"))
    if started.get("discoveredCount") == 4:
        ok("start: four bindings were discovered")
    else:
        bad("start: discoveredCount is %r" % started.get("discoveredCount"))
    bound = [p for p in (started.get("processes") or []) if not p.get("owned")]
    if bound and all(p.get("status") == "bound" for p in bound):
        ok("start: every discovered binding is 'bound' -- not 'ready', because this deployment "
           "did not start it and says so")
    else:
        bad("start: statuses are %r" % [p.get("status") for p in bound])
    if bound and all("signal nothing" in (p.get("readinessNote") or "") for p in bound):
        ok("start: each bound row states that nothing will ever be signalled for it")
    else:
        bad("start: a bound row does not state the never-signal rule")

# THE CENSUS IS THE PROOF. The harness started six services; if deploy start
# had spawned anything the number would have moved.
before = readfile("census_before.txt")
after_plan = readfile("census_after_plan.txt")
after_start = readfile("census_after_start.txt")
if before == "6":
    ok("census: the harness's own six services are running before the deployment")
else:
    bad("census: %r service(s) before the deployment, expected 6" % before)
if before == after_plan == after_start:
    ok("census: UNCHANGED across deploy plan and deploy start -- nothing was spawned")
else:
    bad("census: moved %r -> %r -> %r" % (before, after_plan, after_start))

common_run()

#---------------------------------------------------------------- deploy stop
stopped = load("stop")
if stopped is not None:
    if not (stopped.get("drained") or []):
        ok("stop: NOTHING was drained, because this deployment started nothing")
    else:
        bad("stop: it drained %r" % stopped.get("drained"))
    left = stopped.get("leftRunning") or []
    if len(left) == 4:
        ok("stop: all four discovered services are reported LEFT RUNNING")
    else:
        bad("stop: %d service(s) reported left running, expected 4" % len(left))
    if left and all("never started it" in (e.get("reason") or "") for e in left):
        ok("stop: each one says WHY it was left -- this deployment never started it")
    else:
        bad("stop: a left-running row carries no reason")

after_stop = readfile("census_after_stop.txt")
if after_stop == before:
    ok("stop: the harness's services are ALL STILL RUNNING after deploy stop")
else:
    bad("stop: the census moved to %r across deploy stop, from %r" % (after_stop, before))

if readfile("inforepo_after_stop.txt") == "inforepo_listening=1":
    ok("stop: the harness's InfoRepo is untouched")
else:
    bad("stop: the InfoRepo the harness started is gone")

print("__FAILURES__=%d" % failures)
PY_END
)

echo "$REPORT" | grep -v '^__FAILURES__='
PY_FAILURES="$(printf '%s\n' "$REPORT" | sed -n -E 's/^__FAILURES__=([0-9]+)$/\1/p')"
PY_CHECKS="$(printf '%s\n' "$REPORT" | grep -c -E '^(PASS|FAIL)  ')"
CHECKS=$((CHECKS + PY_CHECKS))
FAILURES=$((FAILURES + ${PY_FAILURES:-1}))

want_rc ping                0 "cli: ping"
want_rc import              0 "cli: spec import"
want_rc plan                0 "cli: deploy plan"
want_rc start               0 "cli: deploy start"
want_rc status_after_start  0 "cli: deploy status"
want_rc run                 0 "cli: run --wait"
want_rc stop                0 "cli: deploy stop"
want_rc conductor_stop      0 "cli: conductor stop"

if grep -qx 'socket_present=0' "$OUT/conductor_residue.txt" 2>/dev/null; then
  pass "conductor stop: no socket left behind"
else
  bad "conductor stop: a socket was left behind"
fi

if [ "$FAILURES" != 0 ]; then
  echo "ASSERT FAIL  (wb-discover) -- $FAILURES of $CHECKS check(s) failed"
  exit 1
fi

echo "ASSERT PASS  (wb-discover) -- $CHECKS check(s)"
exit 0
