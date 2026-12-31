#!/usr/bin/env bash
#
# assert_wb_launch.sh -- assertions for the LAUNCH-PROVIDER lane (scenario
# wb-launch).
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# Reads a workdir produced by run_workbench.sh --scenario wb-launch and asserts
# what the deployment did through pf_Launch on this host -- the remote path's
# single-host twin, so every host's suite proves the wrapper path:
#
#   * the plan placed every action on this host under provider `launch`, with
#     pf_Launch beside the conductor as the launcher and THE FORM at 127.0.0.1
#     plus the InfoRepo's address in every action's args;
#   * `deploy start` owned seven processes -- the InfoRepo as a local child,
#     six services each the child of a pf_Launch -- every row attached, with a
#     remote pid and the channel's pid;
#   * the stream the launcher relayed (<instance>.pfl.log) is BYTE FOR BYTE the
#     file the conductor read (<instance>.log) for every service;
#   * the run reached the same objective wb-spawn reaches (the oracle read from
#     assert_scenario.sh, never restated);
#   * `deploy stop` drained every one through its channel (drainedBy=term,
#     remote exit 0), the launcher's own record carries the exit, nothing is
#     left running, the census is zero and the InfoRepo is gone.
#
# Usage: assert_wb_launch.sh <workdir>
# Exit status: 0 all assertions passed, 1 otherwise.

set -uo pipefail

WORKDIR="${1:-}"
if [ -z "$WORKDIR" ] || [ ! -d "$WORKDIR" ]; then
  echo "usage: assert_wb_launch.sh <workdir>" >&2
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

SERVICES = ["reg", "ovr", "rmp", "sub1", "sub2", "sub3"]

#--------------------------------------------------------------- deploy plan
plan = load("plan")
if plan is not None:
    actions = plan.get("actions") or []
    if len(actions) == 6 and [a.get("instance") for a in actions] == SERVICES:
        ok("plan: six actions in the dependency order, as under local")
    else:
        bad("plan: actions are %r" % [a.get("instance") for a in actions])
    if plan.get("profile") == "wb-launch" and plan.get("conductorHost") == "here" and plan.get("onChannelLoss") == "keep":
        ok("plan: the profile is the lane's (wb-launch, conductorHost here, onChannelLoss keep)")
    else:
        bad("plan: profile fields are %r %r %r" % (plan.get("profile"), plan.get("conductorHost"), plan.get("onChannelLoss")))
    if actions and all(a.get("provider") == "launch" and a.get("host") == "here" and a.get("address") == "127.0.0.1" for a in actions):
        ok("plan: EVERY action is provider launch on this host at 127.0.0.1")
    else:
        bad("plan: providers are %r" % [(a.get("provider"), a.get("host")) for a in actions])
    launchers = {a.get("launcher") for a in actions}
    if len(launchers) == 1 and list(launchers)[0] and list(launchers)[0].endswith("/bin/pf_Launch"):
        ok("plan: the launcher is pf_Launch beside the conductor (%s)" % list(launchers)[0].split("/")[-2:][0])
    else:
        bad("plan: launchers are %r" % launchers)
    if actions and all(a.get("remoteStagedDir") == a.get("stagedDir") for a in actions):
        ok("plan: a launch action stages from the conductor's own staged directory")
    else:
        bad("plan: remoteStagedDir differs from stagedDir")
    if actions and all((a.get("remoteRunDir") or "").endswith("/deploy-<id>/" + a.get("instance")) for a in actions):
        ok("plan: remoteRunDir is <runRoot>/deploy-<id>/<instance>, the id bound at start")
    else:
        bad("plan: remoteRunDir is %r" % [a.get("remoteRunDir") for a in actions])
    want = ["-DCPSConfigFile", "pf_transport.ini", "-ORBListenEndpoints", "iiop://127.0.0.1:", "-DCPSInfoRepo", "127.0.0.1:%s" % plan.get("inforepoPort")]
    if actions and all(a.get("args") == want for a in actions):
        ok("plan: every action's args are THE FORM at 127.0.0.1 plus the InfoRepo's address")
    else:
        bad("plan: args are %r" % [a.get("args") for a in actions][:1])
    info = plan.get("infoRepo") or {}
    if info.get("spawn") is True and info.get("host") == "here" and info.get("address") == "127.0.0.1":
        ok("plan: the InfoRepo is spawned on this host at 127.0.0.1")
    else:
        bad("plan: infoRepo is %r" % info)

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
        ok("start: SEVEN processes are owned -- the InfoRepo and six services through pf_Launch")
    else:
        bad("start: ownedCount is %r" % started.get("ownedCount"))
    launched = [p for p in owned if p.get("instance") in SERVICES]
    if len(launched) == 6 and all(p.get("provider") == "launch" and p.get("host") == "here" for p in launched):
        ok("start: every service row says provider launch on this host")
    else:
        bad("start: providers are %r" % [(p.get("instance"), p.get("provider")) for p in launched])
    if launched and all(p.get("channelState") == "attached" and p.get("reattachCount") == 0 for p in launched):
        ok("start: every channel is attached, reattachCount 0")
    else:
        bad("start: channel states are %r" % [(p.get("instance"), p.get("channelState")) for p in launched])
    if launched and all(p.get("remotePid") and p.get("channelPid") and p.get("remotePid") != p.get("channelPid") for p in launched):
        ok("start: every row names the launcher's pid (channelPid) and the service's pid (remotePid), distinct")
    else:
        bad("start: pids are %r" % [(p.get("channelPid"), p.get("remotePid")) for p in launched])
    if launched and all((p.get("remoteRunDir") or "").endswith("/" + p.get("instance")) and "<id>" not in (p.get("remoteRunDir") or "") for p in launched):
        ok("start: every remoteRunDir carries the real deploy id")
    else:
        bad("start: remoteRunDir is %r" % [p.get("remoteRunDir") for p in launched][:1])
    not_ready = [p.get("instance") for p in owned if p.get("status") != "ready"]
    if not not_ready:
        ok("start: every owned process reached READY on its own deadline")
    else:
        bad("start: these never reached ready: %r" % not_ready)
    readiness = {p.get("instance"): p.get("readiness") for p in owned}
    if readiness.get("reg") == "process_banner" and readiness.get("sub1") == "registry_registration":
        ok("start: readiness was decided by the same facts as under local (banner; acknowledgement)")
    else:
        bad("start: readiness values are %r" % readiness)
    inforepo = [p for p in owned if p.get("instance") == "inforepo"]
    if inforepo and not inforepo[0].get("channelState"):
        ok("start: the InfoRepo is a local child of the conductor (no channel)")
    else:
        bad("start: the InfoRepo row is %r" % inforepo)

after_start = readfile("census_after_start.txt")
if after_start == "6":
    ok("start: six service processes are live, by their absolute paths under the run root")
else:
    bad("start: the census after deploy start is %r, expected 6" % after_start)

#---------------------------------------------------------------- the streams
streams = readfile("out/launch_streams.txt").split("\n") if readfile("out/launch_streams.txt") else []
if streams and len(streams) == 6 and all(s.endswith("streams_equal=1") for s in streams):
    ok("streams: every <instance>.pfl.log (the launcher's relay) is BYTE FOR BYTE the <instance>.log the conductor read")
else:
    bad("streams: %r" % streams)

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
        ok("run: objective %.6g through pf_Launch children (oracle %.6g +/-%.3f, read from assert_scenario.sh)"
           % (float(value), oracle, tol))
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
    channels = [e for e in drained if e.get("instance") in SERVICES]
    if len(channels) == 6 and all(e.get("drainedBy") == "term" for e in channels):
        ok("stop: every service was drained through its channel (drainedBy=term)")
    else:
        bad("stop: drainedBy are %r" % [(e.get("instance"), e.get("drainedBy")) for e in channels])
    if channels and all(e.get("remoteExitCode") == 0 and e.get("exitCode") == 0 for e in channels):
        ok("stop: every service exited 0 on its launcher's account")
    else:
        bad("stop: exits are %r" % [(e.get("instance"), e.get("exitCode"), e.get("remoteExitCode")) for e in channels])
    if channels and not any("SIGKILL" in (e.get("note") or "") for e in channels):
        ok("stop: no service needed SIGKILL at a distance")
    else:
        bad("stop: a SIGKILL note is present: %r" % [e.get("note") for e in channels])
    if not (stopped.get("leftRunning") or []):
        ok("stop: nothing was left running")
    else:
        bad("stop: leftRunning is %r" % stopped.get("leftRunning"))
    if not (stopped.get("notSignalled") or []):
        ok("stop: every channel was reached at drain time")
    else:
        bad("stop: notSignalled is %r" % stopped.get("notSignalled"))

# The launcher's own records, copied after the drain.
records = 0
for svc in SERVICES:
    try:
        with open(os.path.join(out, "pfl", svc + ".pfl.pid")) as handle:
            record = json.load(handle)
        if record.get("exitCode") == 0 and record.get("drainedBy") == "term" and record.get("exitedUtcHost"):
            records += 1
    except Exception:
        pass
if records == 6:
    ok("stop: every launcher's record (<instance>.pfl.pid) carries exit 0, drainedBy term and its host time")
else:
    bad("stop: %d of 6 launcher records carry the drained exit" % records)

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

want_rc ping                0 "cli: ping"
want_rc import              0 "cli: spec import"
want_rc plan                0 "cli: deploy plan --profile"
want_rc start               0 "cli: deploy start --profile"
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

# No pf_Launch of this lane may survive it: the launchers exit with their
# children. Counted by the launchers' --into paths under this lane's run root
# (the short one the runner recorded).
LANE_RUN_ROOT="$(sed -n 's/^run_root=//p' "$OUT/launch_files.txt" 2>/dev/null | head -1)"
LAUNCHERS_LEFT="$(pgrep -c -f -- "--into ${LANE_RUN_ROOT:-$WORKDIR/runs}/" 2>/dev/null || true)"
if [ "${LAUNCHERS_LEFT:-0}" = 0 ]; then
  pass "teardown: no pf_Launch of this deployment survives it"
else
  bad "teardown: $LAUNCHERS_LEFT pf_Launch process(es) of this deployment still run"
fi

if [ "$FAILURES" != 0 ]; then
  echo "ASSERT FAIL  (wb-launch) -- $FAILURES of $CHECKS check(s) failed"
  exit 1
fi

echo "ASSERT PASS  (wb-launch) -- $CHECKS check(s)"
exit 0
