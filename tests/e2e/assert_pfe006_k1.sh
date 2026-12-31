#!/usr/bin/env bash
#
# assert_pfe006_k1.sh -- the pfe006 BASELINE (K = 1) assertions.
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# Usage:
#   assert_pfe006_k1.sh <workdir>
#
# WHAT THIS LANE IS FOR.
#
# It is the CONTROL half of the farm pair. It submits pfe006's BASE document --
# no solver.speculation anywhere -- and pins the two numbers derived on
# paper independently of the machinery that produces them:
#
#   z*  = -61   the optimal objective, derived twice (the direct hand solution
#               of the undecomposed LP through its Lagrangian dual, t* = 248
#               unique; and the terminal value of the K = 1 Dantzig-Wolfe
#               trace), and confirmed independently by three vendored solvers
#               on the hand-flattened monolith.
#   R1  = 7     the baseline pricing-round count: InitVarsLimit=0 removes DIP's
#               init-time columns, so the campaign prices its way to a
#               feasible master first -- one round more than the six (one
#               phase-I plus five phase-II) DIP's seeding gives, and no other
#               number in this lane differs. tests/fixtures/pfe006/README.md
#               section 4 has the full per-round table, every dual and every
#               admission test, for the six-round trace.
#
# It also carries the DEFAULTS-OFF proof at lane level: a document with no
# speculation block must emit NOT ONE farm stamp. Without that half, "the farm
# is off by default" would be a claim about code rather than a measurement.
#
# THE ROUND-COUNT OBSERVABLE, and why it needs no new output.
#
# pf_DecompApp::pricingDiag() already writes one structured record per block per
# batch pricing round into the PF_LOG stream, which pf_Error.h emits as JSON on
# stderr. Its native detail carries "phase=publish; round=<n>; block=<b>; ...",
# and <n> is m_BatchRound -- incremented exactly once per pricing round, after
# every decline path and before anything is published. The number of DISTINCT
# round values in those records is therefore the round count, read off an
# EXISTING deterministic line. No debug env, no new default-path output, and
# nothing on stdout.
#
# The farm's own records use phase=farm_publish and phase=farm_reply, so they
# can never be counted here: the pattern anchors on "phase=publish; round=".
#
# Exit status: 0 PASS, 1 FAIL.

set -uo pipefail

WORKDIR="${1:-}"
[ -n "$WORKDIR" ] && [ -d "$WORKDIR" ] || { echo "assert_pfe006_k1.sh: workdir missing" >&2; exit 1; }

# THE ORACLES. Both are hand mathematics, pinned in
# tests/fixtures/pfe006/README.md and in docs/design/sf_campaign_schema.md
# s2.7.1. A measured value that disagrees with either is a FAULT to report,
# never a number to adjust.
ORACLE_OBJECTIVE="-61.0"
TOLERANCE="0.005"
# Phase I adds one round: InitVarsLimit=0 starts every campaign there.
ORACLE_ROUNDS=7

# The product mark this assert counts. Constants only -- this script takes a
# workdir and sources nothing else.
. "$(dirname "${BASH_SOURCE[0]}")/marks.sh"
PUBLISH_MARK="$PF_MARK_SUBPROB_PUBLISH_BEGIN"
MIN_ROOT_ROUNDS=1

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

# The DISTINCT batch-pricing rounds, off the existing pricing diagnostic.
round_count() {
  grep -aoE 'phase=publish; round=[0-9]+' "$1" 2>/dev/null \
    | sort -u | wc -l | tr -d ' '
}

echo "---- pfe006-k1  the BASELINE lane (no speculation) ----"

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
# 2. ORACLE ONE -- the objective.
#--------------------------------------------------------------------------
objective="$(jsonval "$RESULTS" objectiveValue)"
if [ -n "$objective" ] && python3 -c "
import sys
sys.exit(0 if abs(float('$objective') - float('$ORACLE_OBJECTIVE')) <= float('$TOLERANCE') else 1)" 2>/dev/null; then
  ok "envelope objective: $objective (ORACLE $ORACLE_OBJECTIVE +/-$TOLERANCE)"
else
  bad "envelope objective: '$objective' (ORACLE $ORACLE_OBJECTIVE +/-$TOLERANCE) -- a disagreement here is a FINDING, not a number to adjust"
fi

#--------------------------------------------------------------------------
# 3. ORACLE TWO -- the baseline round count R1.
#--------------------------------------------------------------------------
rounds="$(round_count "$WORKDIR/rmp.err")"
echo "      pricing rounds observed: $rounds (from phase=publish; round=<n> records)"
if [ "$rounds" = "$ORACLE_ROUNDS" ]; then
  ok "pricing rounds: $rounds (ORACLE R1 = $ORACLE_ROUNDS -- the Phase-I start of 050c785)"
else
  bad "pricing rounds: $rounds (ORACLE R1 = $ORACLE_ROUNDS) -- a disagreement here is a FINDING"
fi

#--------------------------------------------------------------------------
# 4. THE DEFAULTS-OFF PROOF, at lane level.
#
# The base document carries no solver.speculation, so the farm must not run and
# must not stamp. Asserted on BOTH the stamp and the exchange records, because
# a farm that exchanged and then failed to stamp would satisfy only one.
#--------------------------------------------------------------------------
farm_stamps=$(count "$WORKDIR/rmp.err" "Speculative farm round stamp.")
farm_exchanges=$(grep -ac -- 'phase=farm_publish' "$WORKDIR/rmp.err" 2>/dev/null); [ -n "$farm_exchanges" ] || farm_exchanges=0
if [ "$farm_stamps" -eq 0 ] && [ "$farm_exchanges" -eq 0 ]; then
  ok "defaults off: zero farm stamps and zero farmed exchanges on a document with no speculation block"
else
  bad "defaults off: $farm_stamps farm stamp(s) and $farm_exchanges farmed exchange(s) on a document with NO speculation block"
fi

#--------------------------------------------------------------------------
# 5. Provenance: the pricing is DISTRIBUTED.
#--------------------------------------------------------------------------
pricing="$(jsonval "$RESULTS" provenance.pricing)"
if [ "$pricing" = "distributed" ]; then
  ok "envelope provenance: pricing = distributed"
else
  bad "envelope provenance: pricing = '$pricing' (expected distributed)"
fi

#--------------------------------------------------------------------------
# 6. Participation as EQUALITY -- the participation guard, exactly as assert_pfe001.sh
#    states it. At K = 1 both children answer every round, so a partial or
#    unequal count means the root priced a block locally with DIP's internal
#    CBC fallback and the correct objective above is NOT evidence otherwise.
#--------------------------------------------------------------------------
A_REPLIES=$(count "$WORKDIR/sub1.out" "$PUBLISH_MARK")
B_REPLIES=$(count "$WORKDIR/sub2.out" "$PUBLISH_MARK")
echo "      participation: child_a published $A_REPLIES, child_b published $B_REPLIES"
if [ "$A_REPLIES" -ge "$MIN_ROOT_ROUNDS" ] && [ "$B_REPLIES" -eq "$A_REPLIES" ]; then
  ok "participation: both children answered over the wire and answered equally ($A_REPLIES each)"
else
  bad "participation: child_a published $A_REPLIES and child_b published $B_REPLIES, expected both >= $MIN_ROOT_ROUNDS and EQUAL"
fi

#--------------------------------------------------------------------------
# 7. The bound engine solved, at the right role.
#--------------------------------------------------------------------------
for d in sub1 sub2; do
  highs_solves=$(grep -acE -- 'engine=highs; role=price_subproblem_lp' "$WORKDIR/$d.err" 2>/dev/null)
  [ -n "$highs_solves" ] || highs_solves=0
  echo "      $d engine stamps: highs/price_subproblem_lp=$highs_solves"
  if [ "$highs_solves" -ge 1 ]; then
    ok "engine ($d): highs performed $highs_solves LP price-subproblem solve(s)"
  else
    bad "engine ($d): no 'engine=highs; role=price_subproblem_lp' stamp -- the fixture is LP-relaxed and the E3c dispatch must take the solveLp arm"
  fi
done

#--------------------------------------------------------------------------
# 8. Nothing is rejected by a state machine.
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
  echo "ASSERT PASS  (pfe006-k1) -- $PASS check(s)"
  exit 0
fi
echo "ASSERT FAIL  (pfe006-k1) -- $PASS passed, $FAIL failed"
exit 1
