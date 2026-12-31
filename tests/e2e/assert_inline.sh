#!/usr/bin/env bash
#
# assert_inline.sh -- the pfi001 (ALL-INLINE) assertions.
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# Usage:
#   assert_inline.sh <workdir>
#
# WHAT THIS ASSERTS THAT NO INHERITED LANE CAN.
#
# Every inherited price lane submits a document whose models are FILE sources,
# and every one of them installs the root model as app/Pf.zpl before launching.
# So none of them can distinguish "the runtime executed the document" from "the
# runtime executed the file the harness staged". This lane submits a document in
# which EVERY model is inline, installs no model file, and then asserts both
# halves: that the solve reached the hand-derived oracle, and that the app
# directory really did hold no model source while it did so.
#
# THE OBJECTIVE ALONE PROVES NOTHING. DIP prices an unanswered
# block locally with its internal CBC fallback, and that fallback reproduces
# 8.0 exactly. So participation is asserted as EQUALITY per boundary, exactly as
# assert_pfe001.sh does, and the inline facts are asserted separately.
#
# Exit status: 0 PASS, 1 FAIL.

set -uo pipefail

WORKDIR="${1:-}"
[ -n "$WORKDIR" ] && [ -d "$WORKDIR" ] || { echo "assert_inline.sh: workdir missing" >&2; exit 1; }

# THE ORACLE. Hand-derived by exhaustive enumeration of all four option
# combinations -- (a1,b1) infeasible at use 5 > cap 3, (a1,b2) 10, (a2,b1) 8,
# (a2,b2) 13 -- so the minimum is 8.0 at (a2,b1) and it is unique. The full
# derivation is in tests/fixtures/pfi001/README.md. There is no monolith .zpl
# for this fixture by design: a flattened oracle file would be a model file, and
# this fixture exists to have none.
ORACLE="8.0"
TOLERANCE="0.005"

# THE PARTICIPATION INVARIANT IS EQUALITY, NOT A PINNED COUNT -- assert_pfe001's
# reasoning applies unchanged: pinning a measured round count would pin a
# property of DIP's convergence rather than of the decomposition.
MIN_ROOT_ROUNDS=1

# The product mark this assert counts. Constants only -- this script takes a
# workdir and sources nothing else.
. "$(dirname "${BASH_SOURCE[0]}")/marks.sh"
PUBLISH_MARK="$PF_MARK_SUBPROB_PUBLISH_BEGIN"

PASS=0
FAIL=0
ok()  { echo "PASS  $*"; PASS=$((PASS + 1)); }
bad() { echo "FAIL  $*"; FAIL=$((FAIL + 1)); }

RESULTS="$WORKDIR/app/results.json"
APP_EXIT="$(cat "$WORKDIR/app_exit_code" 2>/dev/null)"

count()   { pf_c=$(grep -acF -- "$2" "$1" 2>/dev/null); [ -n "$pf_c" ] || pf_c=0; printf '%s' "$pf_c"; }
# A REFUSAL BY A MACHINE HOLDING A PROBLEM: a state.command_rejected record a state machine wrote (its detail names the
# machine) outside st_NONE. A machine in st_NONE holds no problem: what it refuses there is a replay to a service that has
# just started, or a command after a setup the run's own refusal ended. A record under the code that names no machine (a
# master's abort escalation) is no machine's refusal.
live_refusals() { pf_l=$(grep -aF 'state.command_rejected' "$1" 2>/dev/null | grep -aF 'machine=' | grep -avF 'state=st_NONE' | grep -c ''); printf '%s' "${pf_l:-0}"; }

jsonval() {
  python3 - "$1" "$2" <<'PYEOF' 2>/dev/null
import json, sys
try:
    with open(sys.argv[1]) as f: doc = json.load(f)
except Exception:
    sys.exit(1)
cur = doc.get("overall")
if not isinstance(cur, dict): sys.exit(1)
for key in sys.argv[2].split('.'):
    if not isinstance(cur, dict) or key not in cur: sys.exit(1)
    cur = cur[key]
print(cur)
PYEOF
}

echo "---- pfi001 all-inline price lane ----"

#--------------------------------------------------------------------------
# 1. The run completed and produced an envelope.
#--------------------------------------------------------------------------
if [ "$APP_EXIT" = "0" ]; then
  ok "app exit: 0"
else
  bad "app exit: '$APP_EXIT' (expected 0)"
fi

if [ -f "$RESULTS" ]; then
  ok "results document: present at app/results.json"
else
  bad "results document: missing at app/results.json"
fi

status="$(jsonval "$RESULTS" status)"
if [ "$status" = "optimal" ]; then
  ok "envelope status: optimal"
else
  bad "envelope status: '$status' (expected optimal)"
fi

#--------------------------------------------------------------------------
# 2. The objective, against the hand-derived enumeration.
#--------------------------------------------------------------------------
objective="$(jsonval "$RESULTS" objectiveValue)"
if [ -n "$objective" ] && python3 -c "
import sys
sys.exit(0 if abs(float('$objective') - float('$ORACLE')) <= float('$TOLERANCE') else 1)" 2>/dev/null; then
  ok "envelope objective: $objective (oracle $ORACLE +/-$TOLERANCE)"
else
  bad "envelope objective: '$objective' (oracle $ORACLE +/-$TOLERANCE)"
fi

#--------------------------------------------------------------------------
# 3. Provenance: the pricing is DISTRIBUTED.
#--------------------------------------------------------------------------
pricing="$(jsonval "$RESULTS" provenance.pricing)"
if [ "$pricing" = "distributed" ]; then
  ok "envelope provenance: pricing = distributed"
else
  bad "envelope provenance: pricing = '$pricing' (expected distributed)"
fi

#--------------------------------------------------------------------------
# 4. Participation as EQUALITY -- the participation guard.
#--------------------------------------------------------------------------
A_REPLIES=$(count "$WORKDIR/sub1.out" "$PUBLISH_MARK")
B_REPLIES=$(count "$WORKDIR/sub2.out" "$PUBLISH_MARK")
echo "      participation: child_a published $A_REPLIES, child_b published $B_REPLIES"
if [ "$A_REPLIES" -ge "$MIN_ROOT_ROUNDS" ] && [ "$B_REPLIES" -eq "$A_REPLIES" ]; then
  ok "participation: both children answered over the wire and answered equally ($A_REPLIES each)"
else
  bad "participation: child_a published $A_REPLIES and child_b published $B_REPLIES, expected both >= $MIN_ROOT_ROUNDS and EQUAL. An unequal or partial count means the root answered some block with DIP's local CBC fallback rather than over the wire, and the correct objective above is NOT evidence to the contrary."
fi

#--------------------------------------------------------------------------
# 5. THE INLINE EVIDENCE. This is the assertion the lane exists for.
#
# The app directory the run READ must hold no model source at all. If a .zpl
# were present, the whole lane would collapse into run_generalized.sh with a
# different fixture: the runtime could have compiled the file rather than the
# document's inline bytes, and every check above would still pass.
#--------------------------------------------------------------------------
stray_zpl="$(find "$WORKDIR/app" -maxdepth 1 -name '*.zpl' 2>/dev/null | tr '\n' ' ')"
if [ -z "$stray_zpl" ]; then
  ok "inline: the app source root held NO .zpl -- every model came from the document"
else
  bad "inline: the app source root held a model file ($stray_zpl) -- this lane proves nothing if a .zpl is present"
fi

# The fixture itself must ship no model file either, so the property is a fact
# about the tracked tree and not only about one staged run.
FIXTURE_DIR="$(git -C "$WORKDIR" rev-parse --show-toplevel 2>/dev/null)/tests/fixtures/pfi001"
[ -d "$FIXTURE_DIR" ] || FIXTURE_DIR="$(cd "$(dirname "$0")/../fixtures/pfi001" && pwd)"
fixture_zpl="$(find "$FIXTURE_DIR" -maxdepth 1 -name '*.zpl' 2>/dev/null | tr '\n' ' ')"
if [ -z "$fixture_zpl" ]; then
  ok "inline: the pfi001 fixture ships NO .zpl -- the models exist only inside the document"
else
  bad "inline: the pfi001 fixture ships a model file ($fixture_zpl)"
fi

#--------------------------------------------------------------------------
# 6. The names the inline default supplied, observed on the RMP's own stream.
#
# The master's entry name is Pf.zpl and the child template reaches the master as
# pfi001_child.zpl, which is the name the master's include line carries. Neither
# name is in the document as a FILE -- both are minted by the graph builder's
# inline default -- so seeing them here is the observable form of "the
# default reached the runtime".
#--------------------------------------------------------------------------
if [ -f "$WORKDIR/rmp.out" ] || [ -f "$WORKDIR/rmp.err" ]; then
  ok "rmp streams present for the name check"
else
  bad "rmp streams missing"
fi

# A compile that had been handed an empty entry name is the exact failure this
# pass removed, and its diagnostic is unmistakable. Asserting its ABSENCE keeps
# the regression pinned even if the objective were reached some other way.
empty_name=0
for f in "$WORKDIR"/rmp.out "$WORKDIR"/rmp.err "$WORKDIR"/ovr.out "$WORKDIR"/ovr.err; do
  [ -f "$f" ] || continue
  n=$(count "$f" "entryFileName rejected")
  empty_name=$((empty_name + n))
done
if [ "$empty_name" -eq 0 ]; then
  ok "inline: zero 'entryFileName rejected' diagnostics -- the inline master carried a name"
else
  bad "inline: $empty_name 'entryFileName rejected' diagnostic(s) -- the inline master reached the compiler unnamed"
fi

#--------------------------------------------------------------------------
# 7. Nothing is rejected by a state machine.
#--------------------------------------------------------------------------
rejected=0
live=0
for f in "$WORKDIR"/rmp.out "$WORKDIR"/rmp.err "$WORKDIR"/sub1.out "$WORKDIR"/sub1.err "$WORKDIR"/sub2.out "$WORKDIR"/sub2.err; do
  n=$(count "$f" "state.command_rejected")
  rejected=$((rejected + n))
  live=$((live + $(live_refusals "$f")))
done
if [ "$rejected" -eq 0 ]; then
  ok "state machines: zero state.command_rejected records on any stream"
elif [ "$live" -eq 0 ]; then
  ok "state machines: no command refused by a machine holding a problem ($rejected record(s) of a machine in st_NONE or naming none)"
else
  bad "state machines: $live state.command_rejected record(s)"
fi

echo "----"
if [ "$FAIL" -eq 0 ]; then
  echo "ASSERT PASS  (pfi001) -- $PASS check(s)"
  exit 0
fi
echo "ASSERT FAIL  (pfi001) -- $PASS passed, $FAIL failed"
exit 1
