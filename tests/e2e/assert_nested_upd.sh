#!/usr/bin/env bash
#
# assert_nested_upd.sh -- assertions for the SPOT-UPDATE lane pf003m-upd
# (run_nested.sh --update-lane).
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# WHAT THIS LANE PROVES. That a pf.problem_update.v1 document executes against a
# RUNNING system: validated against observed runtime state, redistributed to
# only the affected sub-hierarchy, adopted at the services under their own
# deferral rules, and refused as data when it is stale.
#
# WHY THE OBJECTIVE IS NOT THE PROOF OF ADOPTION, AND WHAT IS.
#
# The update changes C2's model coefficients -- the native inner costs in the
# inner_choices resource. Ruling D8 says an inner pricing campaign sets the
# objective to the arriving reduced costs on matched interface columns and 0.0
# on every other column, so a native inner cost is zeroed before it is ever
# solved against; and the monolithic oracle (Pf_003_mono.zpl) minimizes over
# the ROOT's choice_cost alone and never reads that column at all. Oracle B is
# therefore 5.0 BY CONSTRUCTION, equal to oracle A.
#
# That makes the objective a REGRESSION guard here -- an update must not break
# the solve -- and puts the burden of proving adoption on the evidence that can
# carry it: which modules were republished, which revision they carry, that the
# services adopted exactly those and rejected a stale one, and that both solves
# ran on the same processes.
#
# THE REPUBLISH COUNT IS PINNED, NOT COMPUTED, for the reason assert_nested.sh
# gives about participation counts: a count read from the run it is checking
# asserts nothing. It is read off a green run of this lane and frozen,
# so a change in the walk-up rule has to come here and say so.

set -uo pipefail

WORKDIR="${1:-}"
if [ -z "$WORKDIR" ] || [ ! -d "$WORKDIR" ]; then
  echo "usage: assert_nested_upd.sh <workdir>" >&2
  exit 2
fi

ORACLE_A=5.0
ORACLE_B=5.0
ORACLE_TOL=0.005

# The minimal republish set for update_c2.json, by the walk-up rule, which
# stops at the mid: the ROOT is not among them.
EXPECTED_REPUBLISH=3

CELL_C2_ID=10038

FAILURES=0
pass() { printf 'PASS  %s\n' "$*"; }
fail() { printf 'FAIL  %s\n' "$*"; FAILURES=$((FAILURES + 1)); }

count_in() {
  local have
  have=$(grep -acF -- "$2" "$1" 2>/dev/null)
  [ -n "$have" ] || have=0
  printf '%s' "$have"
}

exit_code_of() {
  tr -d '[:space:]' < "$WORKDIR/$1" 2>/dev/null
}

#--------------------------------------------------------------------------
# 1. Both solves completed, at their oracles.
#--------------------------------------------------------------------------
for pair in "1:$ORACLE_A:results1.json" "2:$ORACLE_B:results3.json"; do
  idx="${pair%%:*}"; rest="${pair#*:}"; oracle="${rest%%:*}"; doc="${rest#*:}"
  code=$(exit_code_of "app${idx}_exit_code")
  if [ "$code" = 0 ]; then
    pass "solve $idx: app exit 0"
  else
    fail "solve $idx: app exit ${code:-<none>}, expected 0"
  fi
  python3 - "$WORKDIR/app/$doc" "$oracle" "$ORACLE_TOL" "$idx" <<'PYEOF'
import json, sys
path, oracle, tol, idx = sys.argv[1], float(sys.argv[2]), float(sys.argv[3]), sys.argv[4]
bad = 0
def ok(m):  print("PASS  %s" % m)
def no(m):
    global bad
    bad += 1
    print("FAIL  %s" % m)
try:
    doc = json.load(open(path))
except Exception as exc:
    no("solve %s: results document could not be read (%s)" % (idx, exc))
    sys.exit(1)
if doc.get("final") is True:
    ok("solve %s: results document final = true" % idx)
else:
    no("solve %s: results final = %r, expected true" % (idx, doc.get("final")))
env = doc.get("overall") or {}
if env.get("status") == "optimal":
    ok("solve %s: envelope status optimal" % idx)
else:
    no("solve %s: envelope status %r, expected 'optimal'" % (idx, env.get("status")))
value = env.get("objectiveValue")
if isinstance(value, (int, float)) and abs(value - oracle) <= tol:
    ok("solve %s: envelope objective %.8g (oracle %.6g +/-%.3f)" % (idx, value, oracle, tol))
else:
    no("solve %s: envelope objective %r, expected %.6g +/-%.3f" % (idx, value, oracle, tol))
sys.exit(1 if bad else 0)
PYEOF
  [ $? -eq 0 ] || FAILURES=$((FAILURES + 1))
done

#--------------------------------------------------------------------------
# 2. The update itself: accepted, and judged against OBSERVED state.
#--------------------------------------------------------------------------
APPLY_EXIT=$(exit_code_of upd_apply_exit_code)
if [ "$APPLY_EXIT" = 0 ]; then
  pass "update: exit 0 (applied and redistributed against a running solve)"
else
  fail "update: exit ${APPLY_EXIT:-<none>}, expected 0"
fi

if grep -qaF "PF_UPDATE observed:" "$WORKDIR/upd_apply.out" 2>/dev/null; then
  pass "update: runStates were refreshed from live PF_SERVICE_STATUS before D11 judged them"
else
  fail "update: no PF_UPDATE observed line; the update was judged against the file alone"
fi

if grep -qaE "Problem definition committed: revision 2" "$WORKDIR/upd_apply.out" 2>/dev/null; then
  pass "update: committed revision 2"
else
  fail "update: no commit at revision 2"
fi

#--------------------------------------------------------------------------
# 3. TASK 2: the minimal republish set, and the walk-up that produced it.
#--------------------------------------------------------------------------
REPUBLISHED=$(count_in "$WORKDIR/upd_apply.out" "PF_REPUBLISH level=")
if [ "$REPUBLISHED" -eq "$EXPECTED_REPUBLISH" ]; then
  pass "republish set: $REPUBLISHED module(s), the pinned minimal set"
else
  fail "republish set: $REPUBLISHED module(s), expected $EXPECTED_REPUBLISH"
fi

if grep -qaE "PF_REPUBLISH level=2 nodeId=cell_c2 .* role=subprob_module revision=2" \
     "$WORKDIR/upd_apply.out" 2>/dev/null; then
  pass "republish set: cell_c2's module, at revision 2 (the directly changed node)"
else
  fail "republish set: cell_c2's module was not republished at revision 2"
fi

if grep -qaE "PF_REPUBLISH level=1 nodeId=line_m .* role=mid_rmp_module revision=2" \
     "$WORKDIR/upd_apply.out" 2>/dev/null; then
  pass "republish set: line_m's module, at revision 2 (the walk-up included it)"
else
  fail "republish set: line_m was not republished; a mid compiles its children's sources, so a change at C2 changes what M compiles"
fi

if grep -qaE "PF_REPUBLISH .* nodeId=plant " "$WORKDIR/upd_apply.out" 2>/dev/null; then
  fail "republish set: the ROOT was republished; its generated content did not change and the walk-up must have spared it"
else
  pass "republish set: the ROOT was NOT republished (its generated content is byte-identical)"
fi

if grep -qaF "STOPPED at 'plant'" "$WORKDIR/upd_apply.out" 2>/dev/null; then
  pass "walk-up: stopped at the root by the content rule, and said so"
else
  fail "walk-up: no PF_REPUBLISH_WALK line recording where the walk stopped"
fi

#--------------------------------------------------------------------------
# 4. TASK 3: adoption at the services, and the deferral's ordering.
#--------------------------------------------------------------------------
C2_DIR=""
for d in "$WORKDIR"/sub*/; do
  [ -d "$d" ] || continue
  if [ "$(tr -d '[:space:]' < "$d/pf_Subprob_Service_Id.ini" 2>/dev/null)" = "$CELL_C2_ID" ]; then
    C2_DIR=$(basename "$d")
  fi
done

if [ -z "$C2_DIR" ]; then
  fail "adoption: could not resolve the staged directory for service $CELL_C2_ID"
elif grep -qaE "PF_UPDATE adopted service=$CELL_C2_ID revision=2" "$WORKDIR/$C2_DIR.out" 2>/dev/null; then
  pass "adoption: cell_c2 adopted revision 2"
else
  fail "adoption: cell_c2 never adopted revision 2"
fi

if grep -qaE "PF_UPDATE adopted service=1048 revision=2" "$WORKDIR/rmp2.out" 2>/dev/null; then
  pass "adoption: the mid adopted revision 2"
else
  fail "adoption: the mid never adopted revision 2"
fi

# The model each adopting service made for revision 2, read from its record
# (`PF_ZIMPL revision`). update_c2.json changes inner costs and nothing else,
# so cell_c2 and the mid apply the change to the model they hold, in place,
# and no service recompiles; the adoptions above say the revision they hold
# moved to 2 all the same. The unit and fixture tests prove the patched model
# is the compiled one byte for byte; this says the services take that path.
if [ -n "$C2_DIR" ] && grep -qaE "PF_ZIMPL revision role=subprob revision=2 outcome=patched class=costs " \
     "$WORKDIR/$C2_DIR.out" 2>/dev/null; then
  pass "model: cell_c2 patched its model in place at revision 2 (costs)"
else
  fail "model: cell_c2 did not patch its model in place at revision 2 (costs)"
fi
if grep -qaE "PF_ZIMPL revision role=rmp revision=2 outcome=patched class=costs " "$WORKDIR/rmp2.out" 2>/dev/null; then
  pass "model: the mid patched its model in place at revision 2 (costs)"
else
  fail "model: the mid did not patch its model in place at revision 2 (costs)"
fi
RECOMPILED=0
for f in "$WORKDIR"/*.out; do
  [ -s "$f" ] || continue
  n=$(grep -acE "PF_ZIMPL revision role=[a-z]+ revision=2 outcome=recompiled " "$f" 2>/dev/null)
  RECOMPILED=$((RECOMPILED + ${n:-0}))
done
if [ "$RECOMPILED" = 0 ]; then
  pass "model: no service recompiled its model for revision 2"
else
  fail "model: $RECOMPILED service record(s) recompiled a model for revision 2"
fi

# THE interrupt=never CLAIM, asserted as ordering and nothing else.
#
# What "never" promises is not that some particular service will be caught
# mid-solve and defer -- whether any given service has work outstanding when
# the modules land is a race, and at this fixture's timescale it is the same
# 20x deficit the pf003m-cmd lane measured and recorded. Asserting a race would
# make the lane flaky by construction.
#
# What "never" promises is that the update will not STOP the campaign it lands
# in. That is what is asserted: the update runs to completion while solve 1 is
# still running, it published no cmd_HALT (checked below), and solve 1
# nonetheless reached its oracle and exited 0 (checked at the top).
#
# The deferral path itself -- queue under the machine's own cmd_UPDATE row,
# release at the tag's state, then the ordinary cmd_SETUP -- is proven at unit
# level in tests/unit/pf_SolverStateMachine_Tests.cpp. Whatever deferrals this
# particular run happened to catch are reported as INFO.
python3 - "$WORKDIR/update_trace.txt" <<'PYEOF'
import re, sys
path = sys.argv[1]
try:
    lines = open(path).read().splitlines()
except Exception as exc:
    print("FAIL  interrupt=never: could not read the update trace (%s)" % exc)
    sys.exit(1)
published = exited = None
for line in lines:
    hit = re.match(r"update apply: exit \d+ at (\S+)", line)
    if hit and published is None:
        published = hit.group(1)
    hit = re.match(r"campaign 1 exited \d+ at (\S+)", line)
    if hit and exited is None:
        exited = hit.group(1)
if published is None:
    print("FAIL  interrupt=never: the trace records no update publish")
    sys.exit(1)
if exited is None:
    print("FAIL  interrupt=never: the trace records no completion for solve 1")
    sys.exit(1)
if published < exited:
    print("PASS  interrupt=never: the update completed while solve 1 was still running")
    sys.exit(0)
print("FAIL  interrupt=never: the update finished at %s, after solve 1 exited at %s; "
      "it was not issued into a running campaign" % (published, exited))
sys.exit(1)
PYEOF
[ $? -eq 0 ] || FAILURES=$((FAILURES + 1))

# Deliberately NOT printed: how many services this run happened to catch
# mid-solve is timing-derived, and every line this script emits has to be
# byte-identical across three consecutive runs. The count is in the workdir's
# streams for anyone diagnosing a run; it is not assertion output.

# Nothing is halted: interrupt=never must publish no cmd_HALT of its own.
if grep -qaF "PF_UPDATE halt:" "$WORKDIR/upd_apply.out" 2>/dev/null; then
  fail "interrupt=never: the update halted a master anyway"
else
  pass "interrupt=never: no cmd_HALT was published by the update"
fi

#--------------------------------------------------------------------------
# 5. Optimistic concurrency and the compatibility gate.
#--------------------------------------------------------------------------
STALE_EXIT=$(exit_code_of upd_stale_exit_code)
if [ "$STALE_EXIT" = 4 ]; then
  pass "negative control: a replayed revision-1 update exits 4"
else
  fail "negative control: replayed update exited ${STALE_EXIT:-<none>}, expected 4"
fi
if grep -qaE "revision|concurren" "$WORKDIR/upd_stale.err" 2>/dev/null; then
  pass "negative control: the rejection names the revision conflict"
else
  fail "negative control: the replayed update's rejection did not name a revision conflict"
fi

WRONG_EXIT=$(exit_code_of upd_wrongid_exit_code)
if [ "$WRONG_EXIT" = 4 ]; then
  pass "negative control: an update against the wrong problemId exits 4"
else
  fail "negative control: wrong problemId exited ${WRONG_EXIT:-<none>}, expected 4"
fi

SMUGGLE_EXIT=$(exit_code_of upd_smuggle_exit_code)
if [ "$SMUGGLE_EXIT" = 4 ]; then
  pass "negative control: an update smuggling a refused feature exits 4 at the compatibility gate"
else
  fail "negative control: the smuggling update exited ${SMUGGLE_EXIT:-<none>}, expected 4"
fi
if grep -qaF "refusing to redistribute" "$WORKDIR/upd_smuggle.err" 2>/dev/null; then
  pass "negative control: the gate refused to redistribute and said which feature"
else
  fail "negative control: no compatibility-gate refusal was printed"
fi

for label in stale wrongid smuggle; do
  if grep -qaF "PF_REPUBLISH level=" "$WORKDIR/upd_$label.out" 2>/dev/null; then
    fail "negative control ($label): a rejected update republished a module anyway"
  else
    pass "negative control ($label): nothing was republished"
  fi
done
# A refused document moves no revision: no service made a model past 2.
BEYOND=0
for f in "$WORKDIR"/*.out; do
  [ -s "$f" ] || continue
  n=$(grep -acE "PF_ZIMPL revision role=[a-z]+ revision=([3-9]|[1-9][0-9]+) " "$f" 2>/dev/null)
  BEYOND=$((BEYOND + ${n:-0}))
done
if [ "$BEYOND" = 0 ]; then
  pass "negative controls: no service made a model for a revision past 2"
else
  fail "negative controls: $BEYOND service record(s) made a model for a revision past 2"
fi

#--------------------------------------------------------------------------
# 6. One constellation. Same pids before and after.
#--------------------------------------------------------------------------
if [ -s "$WORKDIR/pids_before.txt" ] && [ -s "$WORKDIR/pids_after.txt" ] \
   && cmp -s "$WORKDIR/pids_before.txt" "$WORKDIR/pids_after.txt"; then
  pass "reuse: every service pid is unchanged across both solves"
else
  fail "reuse: service pids changed between the two solves; this was not one constellation"
fi

#--------------------------------------------------------------------------
# 7. No service treated any of this as a fault.
#--------------------------------------------------------------------------
REJECTED=0
for f in "$WORKDIR"/*.out "$WORKDIR"/*.err; do
  [ -s "$f" ] || continue
  n=$(count_in "$f" "state.command_rejected")
  REJECTED=$((REJECTED + n))
done
if [ "$REJECTED" = 0 ]; then
  pass "state machines: zero state.command_rejected records on any stream"
else
  fail "state machines: $REJECTED state.command_rejected record(s)"
fi

#--------------------------------------------------------------------------
echo "----"
if [ "$FAILURES" != 0 ]; then
  printf 'ASSERT FAIL  (pf003m-upd): %s hard assertion(s) failed\n' "$FAILURES"
  exit 1
fi
printf 'ASSERT PASS  (pf003m-upd)\n'
exit 0
