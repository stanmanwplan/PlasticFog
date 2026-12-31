#!/usr/bin/env bash
#
# assert_pfe_certify.sh -- the pfe-certify (PRICING CERTIFICATION) assertions.
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# Usage:
#   assert_pfe_certify.sh <workdir>
#
# WHAT THIS LANE ASSERTS THAT NO OTHER LANE CAN.
#
# assert_pfe001.sh proves that the binding's solver.engine decides WHO SOLVES.
# This lane proves what happens when that engine's answer is not a PROOF: a
# pricing round that would close the loop is referred to an exact engine before
# convergence may be declared, and the exact engine's answer is what the master
# receives.
#
# The guarantee block executes rather than being refused at submit with
# solver.guarantee_not_executed ("no engine linked into this build reports a
# solution certificate"); this lane is the observation that retired that
# refusal.
#
# THE ORACLE IS pfe001's, READ AND NOT RE-TYPED.
#
# This lane runs pfe001's models with guarantees added. If certification changed
# the answer, certification would be broken -- so the assertion is EQUALITY with
# the standing engine lane's own oracle, read out of assert_pfe001.sh so the two
# cannot drift. A lane carrying its own copy of 6.0 would pass while quietly
# meaning something else.
#
# WHY THE EVIDENCE IS READ OFF stderr (R5). pf_LogCertification writes one
# structured record per certification decision into the PF_LOG stream, which
# pf_Error.h emits as JSON on stderr. Every harness lane parses service STDOUT
# and several assert on exact line counts, so a stamp printed there would be a
# behaviour change dressed as observability.
#
# Exit status: 0 PASS, 1 FAIL.

set -uo pipefail

WORKDIR="${1:-}"
[ -n "$WORKDIR" ] && [ -d "$WORKDIR" ] || { echo "assert_pfe_certify.sh: workdir missing" >&2; exit 1; }

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"

# THE SHARED ORACLE, read from the standing engine lane's own script.
ORACLE="$(sed -n 's/^ORACLE="\(.*\)"$/\1/p' "$REPO_ROOT/tests/e2e/assert_pfe001.sh" | head -1)"
TOLERANCE="0.005"

if [ -z "$ORACLE" ]; then
  echo "FAIL  oracle: could not read ORACLE from tests/e2e/assert_pfe001.sh" >&2
  exit 1
fi

# The child whose rounds the harness forced unproven. Read from the file the
# lane wrote rather than re-typed, for the same reason the oracle is.
FORCED="$(cat "$WORKDIR/forced_unproven" 2>/dev/null)"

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
countre() { pf_c=$(grep -acE -- "$2" "$1" 2>/dev/null); [ -n "$pf_c" ] || pf_c=0; printf '%s' "$pf_c"; }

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

echo "---- pfe-certify: pricing candidate/certification ----"
echo "      forced-unproven subproblem: ${FORCED:-<none recorded>}"

#--------------------------------------------------------------------------
# 1. The run completed.
#--------------------------------------------------------------------------
if [ "$APP_EXIT" = "0" ]; then
  ok "app exit: 0 -- the guarantee block is ACCEPTED and executed"
else
  bad "app exit: '$APP_EXIT' (expected 0). A 4 here means solver.guarantee is still refused at submit."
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
# 2. THE ORACLE. Certification must not move the answer.
#--------------------------------------------------------------------------
objective="$(jsonval "$RESULTS" objectiveValue)"
if [ -n "$objective" ] && python3 -c "
import sys
sys.exit(0 if abs(float('$objective') - float('$ORACLE')) <= float('$TOLERANCE') else 1)" 2>/dev/null; then
  ok "envelope objective: $objective (pfe001's own oracle $ORACLE +/-$TOLERANCE, read from assert_pfe001.sh)"
else
  bad "envelope objective: '$objective' (pfe001's own oracle $ORACLE +/-$TOLERANCE)"
fi

#--------------------------------------------------------------------------
# 3. THE CERTIFICATION EVIDENCE. This is the assertion the lane exists for.
#
# pf_LogCertification's native detail is
#     role=<site>; candidate_engine=<n>; certifying_engine=<n>; trigger=<t>; outcome=<o>
# so the candidate, the certifier and the outcome are asserted TOGETHER. A record
# that named the same engine on both sides would not satisfy this, and that is
# deliberate: it is exactly what a certification that silently re-ran the
# candidate would look like.
#--------------------------------------------------------------------------
FORCED_STREAM=""
CONTROL_STREAM=""
for d in sub1 sub2; do
  if grep -qE "subproblem_service_id=$FORCED; engine=" "$WORKDIR/$d.err" 2>/dev/null; then
    FORCED_STREAM="$d"
  else
    CONTROL_STREAM="$d"
  fi
done

if [ -n "$FORCED_STREAM" ]; then
  ok "streams: identified $FORCED_STREAM as the forced child (service $FORCED)"
else
  bad "streams: no child stream carries subproblem_service_id=$FORCED -- the hook never reached a child"
fi

certs=0
[ -n "$FORCED_STREAM" ] && certs=$(countre "$WORKDIR/$FORCED_STREAM.err" \
  'candidate_engine=highs; certifying_engine=symphony; trigger=no_improving_column_unproven')
echo "      certification records on $FORCED_STREAM: $certs"
if [ "$certs" -ge 1 ]; then
  ok "certification: $certs solve(s) referred from candidate highs to certifier symphony"
else
  bad "certification: no 'candidate_engine=highs; certifying_engine=symphony' record -- an unproven empty round was allowed to close the loop"
fi

# The certification actually RAN symphony at the price site. Without this, the
# record above would be satisfied by a decision that logged and did nothing.
sym_solves=0
[ -n "$FORCED_STREAM" ] && sym_solves=$(countre "$WORKDIR/$FORCED_STREAM.err" \
  'engine=symphony; role=price_subproblem_mip')
if [ "$sym_solves" -ge 1 ]; then
  ok "certification: symphony performed $sym_solves price-subproblem solve(s) on $FORCED_STREAM"
else
  bad "certification: zero symphony solves on $FORCED_STREAM -- the record was logged but no certification solve ran"
fi

#--------------------------------------------------------------------------
# 4. THE NEGATIVE CONTROL, and it is the half that makes the lane mean
#    anything.
#
# The OTHER child is bound to the same engine, carries the same guarantee, and
# runs in the same campaign. The ONLY difference is that the hook does not name
# it. If certification fired there too, this lane would be measuring "the code
# runs" rather than "the hook decides", and a certification wired to fire
# unconditionally would look identical to a correct one.
#--------------------------------------------------------------------------
if [ -n "$CONTROL_STREAM" ]; then
  ctrl_certs=$(countre "$WORKDIR/$CONTROL_STREAM.err" 'certifying_engine=symphony; trigger=')
  ctrl_proven=$(countre "$WORKDIR/$CONTROL_STREAM.err" 'no_improving_column=1; proven=1')
  echo "      control $CONTROL_STREAM: certifications=$ctrl_certs proven-empty-rounds=$ctrl_proven"
  if [ "$ctrl_certs" -eq 0 ]; then
    ok "control ($CONTROL_STREAM): ZERO certifications -- highs' own proof was accepted"
  else
    bad "control ($CONTROL_STREAM): $ctrl_certs certification(s) on a child the hook did not name"
  fi
  if [ "$ctrl_proven" -ge 1 ]; then
    ok "control ($CONTROL_STREAM): $ctrl_proven round(s) recorded proven=1 -- the branch was reachable and was not taken"
  else
    bad "control ($CONTROL_STREAM): no proven=1 pricing round recorded"
  fi
else
  bad "control: could not identify the unforced child stream"
fi

#--------------------------------------------------------------------------
# 5. PER-NODE PROVENANCE (docs/design/workbench_contract.md s2.7).
#
# proofStatus at the ROOT, and the standing rule that UNPROVEN NEVER SURVIVES TO
# A DECLARED-OPTIMAL ROOT. Both are checked, and the second is checked as its own
# assertion rather than folded into the first: they fail for different reasons
# and a reader is entitled to know which happened.
#--------------------------------------------------------------------------
python3 - "$RESULTS" > "$WORKDIR/provenance.txt" 2>/dev/null <<'PYEOF'
import json, sys
try:
    doc = json.load(open(sys.argv[1]))
except Exception:
    sys.exit(1)
overall = doc.get("overall") or {}
prov = overall.get("provenance") or {}
nodes = prov.get("perNode") or []
root = None
for node in nodes:
    if node.get("nodePath") == "overall":
        root = node
        break
print("status=%s" % overall.get("status"))
print("count=%d" % len(nodes))
if root is None:
    print("root=absent")
else:
    print("root=present")
    print("engine=%s" % root.get("engine"))
    print("terminationStatus=%s" % root.get("terminationStatus"))
    print("proofStatus=%s" % root.get("proofStatus"))
PYEOF

prov_get() { sed -n "s/^$1=//p" "$WORKDIR/provenance.txt" 2>/dev/null | head -1; }

if [ "$(prov_get root)" = "present" ]; then
  ok "provenance: the root wrote a perNode entry (its binding carried a guarantee)"
else
  bad "provenance: no perNode entry for nodePath 'overall'"
fi

prov_engine="$(prov_get engine)"
if [ "$prov_engine" = "dip" ]; then
  ok "provenance: root engine = dip (the coordinator that actually ran)"
else
  bad "provenance: root engine = '$prov_engine' (expected dip)"
fi

prov_term="$(prov_get terminationStatus)"
if [ -n "$prov_term" ] && [ "$prov_term" != "None" ]; then
  ok "provenance: root terminationStatus = '$prov_term' (present, unnormalized)"
else
  bad "provenance: root terminationStatus absent -- ABSENT means NOT OBSERVED, and this node did observe"
fi

prov_proof="$(prov_get proofStatus)"
if [ "$prov_proof" = "proved" ]; then
  ok "provenance: root proofStatus = proved"
else
  bad "provenance: root proofStatus = '$prov_proof' (expected proved)"
fi

# THE STANDING RULE, asserted as its own check.
prov_status="$(prov_get status)"
if [ "$prov_status" = "optimal" ] && [ "$prov_proof" = "unproven" ]; then
  bad "provenance: a DECLARED-OPTIMAL root carries proofStatus 'unproven' -- unproven must never survive to a declared-optimal root"
else
  ok "provenance: unproven did not survive to a declared-optimal root (status=$prov_status, proofStatus=$prov_proof)"
fi

#--------------------------------------------------------------------------
# 6. Nothing is rejected by a state machine.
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
  echo "ASSERT PASS  (pfe-certify) -- $PASS check(s)"
  exit 0
fi
echo "ASSERT FAIL  (pfe-certify) -- $PASS passed, $FAIL failed"
exit 1
