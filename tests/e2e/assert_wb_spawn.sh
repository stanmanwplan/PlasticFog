#!/usr/bin/env bash
#
# assert_wb_spawn.sh -- assertions for the DEPLOYMENT lane (scenario wb-spawn).
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# Reads a workdir produced by run_workbench.sh --scenario wb-spawn and asserts
# what the DEPLOYMENT did. Kept separate from the harness for the same reason
# every other lane keeps its asserter separate: a preserved workdir can be
# re-asserted without re-running a constellation.
#
# THE ORACLE IS READ, NOT RESTATED. EXPECTED_OBJ and TOL are lifted out of
# tests/e2e/assert_scenario.sh's pf002g row -- the same number
# run_generalized.sh asserts for the same model. wb002 is a copy of that model
# set, so it must have that answer, and a copy of the number here would be a
# copy that could drift.
#
# WHAT THIS LANE IS EVIDENCE FOR, and what it deliberately is not:
#
#   * `pf deploy start` brought up an ENTIRE constellation -- InfoRepo,
#     Register, OverallProblem, one RMP and three subproblem services -- from a
#     document, with nothing pre-started by the harness;
#   * the campaign then reached the SAME objective the flat generalized lane
#     reaches, so deployment changed the answer not at all;
#   * `pf deploy stop` left NOTHING of its own running, checked against the
#     recorded pid set rather than against a pattern.
#
# It is NOT evidence about pricing, participation or envelope shape: those are
# run_generalized.sh's assertions and duplicating them here would create a
# second place for them to drift.
#
# Usage: assert_wb_spawn.sh <workdir>
# Exit status: 0 all assertions passed, 1 otherwise.

set -uo pipefail

WORKDIR="${1:-}"
if [ -z "$WORKDIR" ] || [ ! -d "$WORKDIR" ]; then
  echo "usage: assert_wb_spawn.sh <workdir>" >&2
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

#--------------------------------------------------------------------------
# Everything the JSON answers say, through one interpreter.
#--------------------------------------------------------------------------
REPORT=$(python3 - "$OUT" "$WORKDIR" "$ORACLE_OBJ" "$ORACLE_TOL" <<'PY'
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

#---------------------------------------------------------------- spec import
imported = load("import")
if imported is not None:
    if imported.get("app") == "wb002.spawn":
        ok("import: the application id came from catalog.applicationId (wb002.spawn)")
    else:
        bad("import: app is %r" % imported.get("app"))
    # THE FIXTURE IS SELF-CONTAINED, on the wb001 precedent.
    if imported.get("unresolvedSources") == [] and imported.get("unresolvedCount") == 0:
        ok("import: ZERO unresolved sources -- the wb002 fixture is self-contained")
    else:
        bad("import: unresolved %r" % imported.get("unresolvedSources"))
    if len(imported.get("storedSources") or []) == 8:
        ok("import: 8 files stored (the document plus its 7 referenced resources)")
    else:
        bad("import: %d file(s) stored, expected 8" % len(imported.get("storedSources") or []))

#--------------------------------------------------------------- deploy plan
plan = load("plan")
if plan is not None:
    actions = plan.get("actions") or []
    if len(actions) == 6:
        ok("plan: six actions -- Register, OverallProblem, one master, three subproblems")
    else:
        bad("plan: %d action(s), expected 6" % len(actions))

    if actions and all(a.get("action") == "spawn" for a in actions):
        ok("plan: EVERY action is spawn, which is what the document asked for")
    else:
        bad("plan: not every action is spawn: %r" % [a.get("action") for a in actions])

    order = [a.get("instance") for a in actions]
    if order == ["reg", "ovr", "rmp", "sub1", "sub2", "sub3"]:
        ok("plan: the DEPENDENCY ORDER is Register -> OverallProblem -> master -> subproblems")
    else:
        bad("plan: the order is %r" % order)

    info = plan.get("infoRepo") or {}
    if info.get("spawn") is True and info.get("conditional") is False:
        ok("plan: a spawn deployment brings its own InfoRepo, unconditionally")
    else:
        bad("plan: infoRepo is %r" % info)

    # PER-SERVICE DEADLINES, NOT ONE SHARED CLOCK, and the Register service is
    # decided by its banner because it registers with nobody.
    kinds = {a.get("instance"): (a.get("readiness") or {}).get("kind") for a in actions}
    if kinds.get("reg") == "process_banner":
        ok("plan: the Register service is decided by its BANNER -- it registers with nobody")
    else:
        bad("plan: reg readiness kind is %r" % kinds.get("reg"))
    if all(kinds.get(name) == "registry_registration" for name in ("ovr", "rmp", "sub1", "sub2", "sub3")):
        ok("plan: every other spawned service is decided by its own cmd_REGISTER")
    else:
        bad("plan: readiness kinds are %r" % kinds)

    deadlines = {(a.get("readiness") or {}).get("deadlineSeconds") for a in actions}
    if deadlines and None not in deadlines:
        ok("plan: every action carries its OWN deadline, never one shared clock")
    else:
        bad("plan: an action carries no deadline")

    spawned = [a for a in actions if a.get("instance") == "sub1"]
    if spawned and (spawned[0].get("readiness") or {}).get("bannerDeadlineSeconds"):
        ok("plan: a spawned service carries TWO clocks -- 'never started' and 'never registered' "
           "are different failures")
    else:
        bad("plan: a spawned service carries only one clock")

# NO SIDE EFFECTS. Measured, not asserted: the process census is identical
# before and after `deploy plan`.
before = readfile("census_before.txt")
after_plan = readfile("census_after_plan.txt")
if before == "0" and after_plan == "0":
    ok("plan: resolving a plan started NOTHING (process census 0 before and after)")
else:
    bad("plan: the census moved across deploy plan: %r -> %r" % (before, after_plan))

#-------------------------------------------------------------- deploy start
started = load("start")
if started is not None:
    processes = started.get("processes") or []
    owned = [p for p in processes if p.get("owned")]
    if started.get("ownedCount") == 7:
        ok("start: SEVEN processes are owned -- InfoRepo, Register, OverallProblem, RMP, three subproblems")
    else:
        bad("start: ownedCount is %r" % started.get("ownedCount"))
    if started.get("discoveredCount") == 0:
        ok("start: nothing was discovered -- this deployment started everything it uses")
    else:
        bad("start: discoveredCount is %r" % started.get("discoveredCount"))

    not_ready = [p.get("instance") for p in owned if p.get("status") != "ready"]
    if not not_ready:
        ok("start: every owned process reached READY on its own deadline")
    else:
        bad("start: these never reached ready: %r" % not_ready)

    if all(p.get("pid") for p in owned):
        ok("start: every owned process reports the pid this deployment forked")
    else:
        bad("start: an owned process reports no pid")

    readiness = {p.get("instance"): p.get("readiness") for p in owned}
    if readiness.get("reg") == "process_banner" and readiness.get("sub1") == "registry_registration":
        ok("start: readiness was decided by the fact the plan named, per service")
    else:
        bad("start: readiness values are %r" % readiness)

after_start = readfile("census_after_start.txt")
if after_start == "6":
    ok("start: six service processes are live (the census counts services, not the InfoRepo)")
else:
    bad("start: the census after deploy start is %r, expected 6" % after_start)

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
    if isinstance(value, (int, float)) and abs(float(value) - oracle) <= tol:
        ok("run: objective %.6g against a SPAWNED constellation (oracle %.6g +/-%.3f, read from "
           "assert_scenario.sh)" % (float(value), oracle, tol))
    else:
        bad("run: objective %r, expected %.6g +/-%.3f" % (value, oracle, tol))
    if submitted.get("timedOut") is False:
        ok("run: the child finished inside the conductor's deadline")
    else:
        bad("run: timedOut is %r" % submitted.get("timedOut"))

#---------------------------------------------------------------- deploy stop
stopped = load("stop")
if stopped is not None:
    drained = stopped.get("drained") or []
    if len(drained) == 7:
        ok("stop: all seven owned processes are reported drained")
    else:
        bad("stop: %d process(es) reported drained, expected 7" % len(drained))
    if not (stopped.get("leftRunning") or []):
        ok("stop: nothing was left running, because this deployment discovered nothing")
    else:
        bad("stop: leftRunning is %r" % stopped.get("leftRunning"))
    if not (stopped.get("notSignalled") or []):
        ok("stop: every owned pid still passed the identity check at drain time")
    else:
        bad("stop: notSignalled is %r" % stopped.get("notSignalled"))

# THE POST-STOP CHECK. Every pid the deployment OWNED, checked with kill -0 against the
# recorded list -- never a pattern, which would reach a sibling worktree's
# constellation.
alive = readfile("owned_alive_after_stop.txt")
# the check's file missing (or not a file) says nothing about the owned processes: it is not "none alive"
if not os.path.isfile(os.path.join(workdir, "owned_alive_after_stop.txt")):
    bad("stop: the audit of the owned processes (owned_alive_after_stop.txt) is missing: nothing says they are gone")
elif alive == "":
    ok("stop: ZERO owned processes remain, audited against the recorded pid set")
else:
    bad("stop: these owned processes are still alive: %r" % alive.replace("\n", "; "))

after_stop = readfile("census_after_stop.txt")
if after_stop == "0":
    ok("stop: the process census is back to zero")
else:
    bad("stop: the census after deploy stop is %r, expected 0" % after_stop)

if readfile("inforepo_after_stop.txt") == "inforepo_listening=0":
    ok("stop: the InfoRepo this deployment started is GONE")
else:
    bad("stop: something is still listening on the InfoRepo port")

print("__FAILURES__=%d" % failures)
PY
)

echo "$REPORT" | grep -v '^__FAILURES__='
PY_FAILURES="$(printf '%s\n' "$REPORT" | sed -n -E 's/^__FAILURES__=([0-9]+)$/\1/p')"
PY_CHECKS="$(printf '%s\n' "$REPORT" | grep -c -E '^(PASS|FAIL)  ')"
CHECKS=$((CHECKS + PY_CHECKS))
FAILURES=$((FAILURES + ${PY_FAILURES:-1}))

#--------------------------------------------------------------------------
# The exit statuses the CLI produced.
#--------------------------------------------------------------------------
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
if grep -qx 'lock_present=0' "$OUT/conductor_residue.txt" 2>/dev/null; then
  pass "conductor stop: no lock file left behind"
else
  bad "conductor stop: a lock file was left behind"
fi

#--------------------------------------------------------------------------
if [ "$FAILURES" != 0 ]; then
  echo "ASSERT FAIL  (wb-spawn) -- $FAILURES of $CHECKS check(s) failed"
  exit 1
fi

echo "ASSERT PASS  (wb-spawn) -- $CHECKS check(s)"
exit 0
