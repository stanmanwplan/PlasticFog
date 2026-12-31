#!/usr/bin/env bash
#
# assert_wb_auto.sh -- assertions for the DEPLOYMENT lane (scenario wb-auto).
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# Reads a workdir produced by run_workbench.sh --scenario wb-auto and asserts
# the ORDERED-ALTERNATIVES half of deployment: the bindings say
# auto [query, spawn], the registry is EMPTY, so the query arm cannot resolve
# and the spawn arm fires. The lane asserts BOTH halves -- that spawn won, and
# that the query arm's failure REASON is recorded, because "the spawn arm
# fired" is not an explanation on its own.
#
# It also carries the INTERPLAY GUARD: the lane SIGKILLs one subproblem
# service the deployment owns, and the deployment must record that exit
# rather than keep reporting it ready.
#
# THE ORACLE IS READ, NOT RESTATED, out of tests/e2e/assert_scenario.sh's
# pf002g row -- the same number run_generalized.sh asserts for the same model.
#
# Usage: assert_wb_auto.sh <workdir>
# Exit status: 0 all assertions passed, 1 otherwise.

set -uo pipefail

WORKDIR="${1:-}"
if [ -z "$WORKDIR" ] || [ ! -d "$WORKDIR" ]; then
  echo "usage: assert_wb_auto.sh <workdir>" >&2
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

common_import("wb002.auto", True)

#--------------------------------------------------------------- deploy plan
plan = load("plan")
if plan is not None:
    actions = plan.get("actions") or []
    if len(actions) == 6:
        ok("plan: six actions -- the infrastructure plus one per binding")
    else:
        bad("plan: %s action(s), expected 6" % len(actions))

    info = plan.get("infoRepo") or {}
    if info.get("spawn") is True and info.get("conditional") is True:
        ok("plan: the InfoRepo is CONDITIONAL -- whether it is needed depends on how the arms "
           "resolve, and the plan says so rather than promising one")
    else:
        bad("plan: infoRepo is %r" % info)

    chains = plan.get("fallbacks") or []
    if len(chains) == 4:
        ok("plan: a fallback chain is recorded for each of the four auto bindings")
    else:
        bad("plan: %d fallback chain(s), expected 4" % len(chains))
    if chains and all([a.get("action") for a in (c.get("alternatives") or [])] ==
                      ["discover", "spawn"] for c in chains):
        ok("plan: every chain keeps the document's ORDER -- query first, spawn second")
    else:
        bad("plan: the chains are %r" % chains)
    if chains and all(all((a.get("why") or "") for a in (c.get("alternatives") or []))
                      for c in chains):
        ok("plan: every arm states WHY it would fire, before any of them is tried")
    else:
        bad("plan: an arm carries no reason")

#-------------------------------------------------------------- deploy start
started = load("start")
if started is not None:
    if started.get("ownedCount") == 7:
        ok("start: the SPAWN ARM fired -- seven processes are owned")
    else:
        bad("start: ownedCount is %r" % started.get("ownedCount"))
    if started.get("discoveredCount") == 0:
        ok("start: nothing was discovered, because nothing had registered")
    else:
        bad("start: discoveredCount is %r" % started.get("discoveredCount"))

    bindings = [p for p in (started.get("processes") or []) if p.get("binding")]
    if bindings and all(p.get("arm") == "spawn" for p in bindings):
        ok("start: every binding records SPAWN as the arm that won")
    else:
        bad("start: arms are %r" % [p.get("arm") for p in bindings])

    # THE POINT OF THE LANE. "the spawn arm fired" is not an explanation
    # without "and the query arm did not, because nothing is listening".
    skipped = [p.get("skippedArms") or [] for p in bindings]
    if skipped and all(len(s) == 1 for s in skipped):
        ok("start: each binding records exactly one SKIPPED arm")
    else:
        bad("start: skipped arms are %r" % skipped)
    if skipped and all(s and s[0].startswith("discover:") and "nothing is listening" in s[0]
                       for s in skipped):
        ok("start: the query arm's FAILURE REASON is recorded -- nothing was listening on the "
           "InfoRepo port, so there was no registry to resolve against")
    else:
        bad("start: the skipped arm carries no usable reason: %r" % skipped)

before = readfile("census_before.txt")
after_plan = readfile("census_after_plan.txt")
if before == "0" and after_plan == "0":
    ok("plan: the registry really was EMPTY, and resolving a plan started nothing")
else:
    bad("plan: the census was %r before and %r after deploy plan" % (before, after_plan))
if readfile("census_after_start.txt") == "6":
    ok("start: six service processes are live after the spawn arm fired")
else:
    bad("start: the census after deploy start is %r" % readfile("census_after_start.txt"))

common_run()

#------------------------------------------------------- the interplay guard
victim = readfile("victim.txt")
killed = load("status_after_kill")
if killed is not None and victim:
    name = victim.split()[0]
    rows = {p.get("instance"): p for p in (killed.get("processes") or [])}
    row = rows.get(name)
    if row is None:
        bad("interplay: %s is not in the status table at all" % name)
    elif row.get("status") == "exited" and row.get("exitCode") == 137:
        ok("interplay: deploy status RECORDS the SIGKILLed service as exited 137 (128 + SIGKILL)")
    else:
        bad("interplay: %s reports status %r exit %r"
            % (name, row.get("status"), row.get("exitCode")))
    others = [p for p in (killed.get("processes") or [])
              if p.get("owned") and p.get("instance") != name]
    if others and all(p.get("status") == "ready" for p in others):
        ok("interplay: every OTHER owned process is still ready -- one child dying is not a "
           "deployment dying")
    else:
        bad("interplay: the other rows are %r" % [p.get("status") for p in others])
else:
    bad("interplay: no post-kill status was captured")

#---------------------------------------------------------------- deploy stop
stopped = load("stop")
if stopped is not None:
    if not (stopped.get("leftRunning") or []):
        ok("stop: nothing was left running, because this deployment discovered nothing")
    else:
        bad("stop: leftRunning is %r" % stopped.get("leftRunning"))

alive = readfile("owned_alive_after_stop.txt")
# the check's file missing (or not a file) says nothing about the owned processes: it is not "none alive"
if not os.path.isfile(os.path.join(workdir, "owned_alive_after_stop.txt")):
    bad("stop: the audit of the owned processes (owned_alive_after_stop.txt) is missing: nothing says they are gone")
elif alive == "":
    ok("stop: ZERO owned processes remain, audited against the recorded pid set")
else:
    bad("stop: these owned processes are still alive: %r" % alive.replace("\n", "; "))
if readfile("census_after_stop.txt") == "0":
    ok("stop: the process census is back to zero")
else:
    bad("stop: the census after deploy stop is %r" % readfile("census_after_stop.txt"))
if readfile("inforepo_after_stop.txt") == "inforepo_listening=0":
    ok("stop: the InfoRepo this deployment started is GONE")
else:
    bad("stop: something is still listening on the InfoRepo port")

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
want_rc status_after_kill  0 "cli: deploy status after the kill"

if grep -qx 'socket_present=0' "$OUT/conductor_residue.txt" 2>/dev/null; then
  pass "conductor stop: no socket left behind"
else
  bad "conductor stop: a socket was left behind"
fi

if [ "$FAILURES" != 0 ]; then
  echo "ASSERT FAIL  (wb-auto) -- $FAILURES of $CHECKS check(s) failed"
  exit 1
fi

echo "ASSERT PASS  (wb-auto) -- $CHECKS check(s)"
exit 0
