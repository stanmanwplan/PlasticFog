#!/usr/bin/env bash
#
# assert_nested_cmd.sh -- assertions for the pf003m-cmd lane.
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# WHAT THIS LANE PROVES, AND WHAT IT DELIBERATELY DOES NOT.
#
# It proves the control plane end to end as far as the ACKNOWLEDGEMENT: a
# pf.problem_command.v1 document is validated against a topology snapshot taken
# from a LIVE campaign, resolved to a service id, published as a recipient-keyed
# PF_COMMANDS, received by the addressed leaf, applied as a flag, and answered
# with a PF_SERVICE_STATUS that the issuing process collects before exiting 0.
# Nothing about that is inferred; every step is asserted below.
#
# It does NOT assert that the paused child is substituted by its parent during
# THIS campaign, because at this fixture's timescale that cannot be made to
# happen. Measured, three consecutive runs, from the lane's own trace:
#
#     initial snapshot written (earliest addressable moment)   T+0 ms
#     root prices the mid                                      T+10 ms
#     the mid's whole inner campaign, 3 rounds, both children   T+18 .. T+25 ms
#     pf_App --command reaches its first publish               T+~500 ms
#
# The window is 25 ms wide and a process needs half a second to reach it. That
# is a fixture-scale fact, not a defect in the control plane and not something
# ordering can settle -- and closing it with a sleep would hide the measurement,
# so the assertions stop where the evidence stops. The substitution, relay and
# re-inclusion mechanisms remain proven at unit level (pf_FailurePolicy_Tests,
# 108 checks) and by construction.
#
# This lane runs one campaign and issues its commands into it rather than
# pausing between two.

set -uo pipefail

WORKDIR="${1:-}"
VARIANT="${2:-1}"
if [ -z "$WORKDIR" ] || [ ! -d "$WORKDIR" ]; then
  echo "usage: assert_nested_cmd.sh <workdir> [variant]" >&2
  exit 2
fi

ORACLE_OBJ=5.0
ORACLE_TOL=0.005

CELL_C1_ID=10048
MID_RMP_ID=1048

FAILURES=0
pass() { printf 'PASS  %s\n' "$*"; }
fail() { printf 'FAIL  %s\n' "$*"; FAILURES=$((FAILURES + 1)); }
info() { printf 'INFO  %s\n' "$*"; }

exit_code_of() {
  tr -d '[:space:]' < "$WORKDIR/$1" 2>/dev/null
}

#--------------------------------------------------------------------------
# 1. The campaign is not disturbed by the control traffic.
#--------------------------------------------------------------------------
APP_EXIT=$(exit_code_of app1_exit_code)
if [ "$APP_EXIT" = 0 ]; then
  pass "app exit: 0 (the campaign completed with commands in flight against it)"
else
  fail "app exit: ${APP_EXIT:-<none>}, expected 0"
fi

python3 - "$WORKDIR/app/results1.json" "$ORACLE_OBJ" "$ORACLE_TOL" <<'PYEOF'
import json, sys
path, oracle, tol = sys.argv[1], float(sys.argv[2]), float(sys.argv[3])
bad = 0
def ok(m):  print("PASS  %s" % m)
def no(m):
    global bad
    bad += 1
    print("FAIL  %s" % m)
try:
    doc = json.load(open(path))
except Exception as exc:
    print("FAIL  results document: could not be read (%s)" % exc)
    sys.exit(1)

if doc.get("final") is True:
    ok("results document: final = true")
else:
    no("results document: final = %r, expected true" % doc.get("final"))

env = doc.get("overall") or {}
status = env.get("status")
if status == "optimal":
    ok("envelope status: optimal")
else:
    no("envelope status: %r, expected 'optimal'" % status)

value = env.get("objectiveValue")
if isinstance(value, (int, float)) and abs(value - oracle) <= tol:
    ok("envelope objective: %.8g (oracle %.6g +/-%.3f)" % (value, oracle, tol))
else:
    no("envelope objective: %r, expected %.6g +/-%.3f" % (value, oracle, tol))
sys.exit(1 if bad else 0)
PYEOF
[ $? -eq 0 ] || FAILURES=$((FAILURES + 1))

#--------------------------------------------------------------------------
# 2. The snapshot -- the artifact the whole invocation depends on.
#--------------------------------------------------------------------------
python3 - "$WORKDIR/app/results1.json.topology.json" "$CELL_C1_ID" "$MID_RMP_ID" <<'PYEOF'
import json, sys
path, c1, mid = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
bad = 0
def ok(m):  print("PASS  %s" % m)
def no(m):
    global bad
    bad += 1
    print("FAIL  %s" % m)
try:
    s = json.load(open(path))
except Exception as exc:
    print("FAIL  topology snapshot: could not be read (%s)" % exc)
    sys.exit(1)

if s.get("schemaVersion") == "pf.runtime_topology.v1":
    ok("topology snapshot: schemaVersion pf.runtime_topology.v1")
else:
    no("topology snapshot: schemaVersion %r" % s.get("schemaVersion"))

prob = s.get("problem")
if isinstance(prob, dict) and prob.get("problem", prob).get("id", prob.get("id")):
    ok("topology snapshot: the canonical problem document is embedded")
else:
    no("topology snapshot: no embedded problem document")

if s.get("correlationId"):
    ok("topology snapshot: carries the campaign correlation id")
else:
    no("topology snapshot: correlationId missing")

nodes = s.get("nodes") or {}
got_c1 = (nodes.get("cell_c1") or {}).get("placementServiceIds")
got_mid = (nodes.get("line_m") or {}).get("placementServiceIds")
if got_c1 == [c1]:
    ok("topology snapshot: cell_c1 resolves to its placed service id")
else:
    no("topology snapshot: cell_c1 placements = %r, expected [%d]" % (got_c1, c1))
if got_mid == [mid]:
    ok("topology snapshot: line_m resolves to ONE service id (both mid halves)")
else:
    no("topology snapshot: line_m placements = %r, expected [%d]" % (got_mid, mid))
sys.exit(1 if bad else 0)
PYEOF
[ $? -eq 0 ] || FAILURES=$((FAILURES + 1))

#--------------------------------------------------------------------------
# 3. The pause: published, received, applied, acknowledged.
#--------------------------------------------------------------------------
PAUSE_EXIT=$(exit_code_of cmd_pause_exit_code)
if [ "$PAUSE_EXIT" = 0 ]; then
  pass "pause command: exit 0 (every target acknowledged)"
else
  fail "pause command: exit ${PAUSE_EXIT:-<none>}, expected 0"
fi

if grep -qaF "PF_COMMAND: published pause to node cell_c1 (service $CELL_C1_ID)" \
     "$WORKDIR/cmd_pause.out" 2>/dev/null; then
  pass "pause command: published to cell_c1, addressed by service id from the snapshot"
else
  fail "pause command: no publish line naming cell_c1 (service $CELL_C1_ID)"
fi

if grep -qaE "PF_COMMAND: ack +from node cell_c1 \(service $CELL_C1_ID\)" \
     "$WORKDIR/cmd_pause.out" 2>/dev/null; then
  pass "pause command: cell_c1 acknowledged on PF_SERVICE_STATUS"
else
  fail "pause command: no acknowledgement from cell_c1"
fi

C1_DIR=""
for d in "$WORKDIR"/sub*/; do
  [ -d "$d" ] || continue
  if [ "$(tr -d '[:space:]' < "$d/pf_Subprob_Service_Id.ini" 2>/dev/null)" = "$CELL_C1_ID" ]; then
    C1_DIR=$(basename "$d")
  fi
done
if [ -z "$C1_DIR" ]; then
  fail "participation: could not resolve the staged directory for service $CELL_C1_ID"
elif grep -qaF "PF_CONTROL: subproblem $CELL_C1_ID paused" "$WORKDIR/$C1_DIR.out" 2>/dev/null; then
  pass "cell_c1: applied cmd_PAUSE as a flag and said so on its own stream"
else
  fail "cell_c1: never narrated the pause"
fi

#--------------------------------------------------------------------------
# 4. Variant 2: the resume.
#--------------------------------------------------------------------------
if [ "$VARIANT" = 2 ]; then
  RESUME_EXIT=$(exit_code_of cmd_resume_exit_code)
  if [ "$RESUME_EXIT" = 0 ]; then
    pass "resume command: exit 0 (every target acknowledged)"
  else
    fail "resume command: exit ${RESUME_EXIT:-<none>}, expected 0"
  fi

  if grep -qaE "PF_COMMAND: ack +from node cell_c1 \(service $CELL_C1_ID\)" \
       "$WORKDIR/cmd_resume.out" 2>/dev/null; then
    pass "resume command: cell_c1 acknowledged the resume"
  else
    fail "resume command: no acknowledgement from cell_c1"
  fi

  if [ -n "$C1_DIR" ] && grep -qaF "PF_CONTROL: subproblem $CELL_C1_ID resumed" \
       "$WORKDIR/$C1_DIR.out" 2>/dev/null; then
    pass "cell_c1: cleared the pause flag and said so on its own stream"
  else
    fail "cell_c1: never narrated the resume"
  fi
fi

#--------------------------------------------------------------------------
# 5. The negative controls. Both are decided against the snapshot before any
#    DDS entity exists, so both must exit 4 with the rule that rejected them
#    named in the printed report.
#--------------------------------------------------------------------------
GHOST_EXIT=$(exit_code_of cmd_ghost_exit_code)
if [ "$GHOST_EXIT" = 4 ]; then
  pass "negative control: a command naming a nonexistent node exits 4"
else
  fail "negative control: nonexistent node exited ${GHOST_EXIT:-<none>}, expected 4"
fi
if grep -qaF "command.node_ref" "$WORKDIR/cmd_ghost.err" 2>/dev/null; then
  pass "negative control: the validation report names command.node_ref"
else
  fail "negative control: command.node_ref was not printed"
fi
if grep -qaF "PF_COMMAND: published" "$WORKDIR/cmd_ghost.out" 2>/dev/null; then
  fail "negative control: a rejected command published anyway"
else
  pass "negative control: nothing was published by the rejected command"
fi

STARTMID_EXIT=$(exit_code_of cmd_startmid_exit_code)
if [ "$STARTMID_EXIT" = 4 ]; then
  pass "negative control: start against a mid exits 4"
else
  fail "negative control: start on mid exited ${STARTMID_EXIT:-<none>}, expected 4"
fi
if grep -qaF "command.start_on_mid" "$WORKDIR/cmd_startmid.err" 2>/dev/null; then
  pass "negative control: the validation report names command.start_on_mid"
else
  fail "negative control: command.start_on_mid was not printed"
fi

#--------------------------------------------------------------------------
# 6. No service rejected a command, on any stream. cmd_PAUSE and cmd_RESUME
#    are FLAGS (ruling D10) and never reach the frozen transition table; a
#    state.command_rejected anywhere would mean one had.
#--------------------------------------------------------------------------
REJECTED=0
for f in "$WORKDIR"/*.out "$WORKDIR"/*.err; do
  [ -s "$f" ] || continue
  n=$(grep -acF -- "state.command_rejected" "$f" 2>/dev/null)
  [ -n "$n" ] || n=0
  REJECTED=$((REJECTED + n))
done
if [ "$REJECTED" = 0 ]; then
  pass "command rejection: zero state.command_rejected records on any stream"
else
  fail "command rejection: $REJECTED state.command_rejected record(s); pause must not reach the machine"
fi

#--------------------------------------------------------------------------
echo "----"
if [ "$FAILURES" != 0 ]; then
  printf 'ASSERT FAIL  (pf003m-cmd, variant %s): %s hard assertion(s) failed\n' "$VARIANT" "$FAILURES"
  exit 1
fi
printf 'ASSERT PASS  (pf003m-cmd, variant %s)\n' "$VARIANT"
exit 0
