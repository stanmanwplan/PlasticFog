#!/usr/bin/env bash
#
# assert_pfe006_mixed_policy.sh -- THE MIXED-POLICY DOCUMENT.
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# Usage:
#   assert_pfe006_mixed_policy.sh <workdir>
#
# WHAT THIS LANE IS FOR.
#
# A candidate-terminal predicate that judged a block carrying NO certification
# policy by MEMBERSHIP IN blocksAnswered
#
#     if (certK1.count(*block_it) != 0) continue;
#     if (blocksAnswered.count(*block_it) != 0) everyBlockEmpty = false;
#
# would be wrong, because membership is not emptiness. An exact engine answers
# the TERMINAL round with its best NON-IMPROVING point; the frozen path builds
# that point, the block enters blocksAnswered, and the line above declares the
# round non-terminal. DIP then applies the alpha test for ITSELF and converges.
# So on a document where some block certifies and some does not, the
# candidate-terminal interception never runs: the policy-carrying child's
# terminal claim is ledgered as `terminal_skip` and nothing is asked to settle
# it. Measured on `Pf_e006_mixed` with that predicate:
#
#     block=10058; round=7; event=terminal_skip; proof_debt=4
#     (no phase=rider_publish line in the run; no event=terminal_settle)
#     app_exit_code 0 ; status optimal ; objective -61.0 ; proofStatus proved
#
# The answer RIGHT and the proof ABSENT -- which is the whole subject of the
# certification mechanism, and exactly what it is supposed to make impossible.
#
# THE CONFIGURATION, and every part of it is load-bearing.
#
#   Pf_e006_mixed.problem.json    the debt document with child B's
#                                 solver.guarantee DELETED. Child A (10058)
#                                 carries terminal_only + seed 20260816; child B
#                                 (10048) carries no guarantee at all. That
#                                 asymmetry IS the lane.
#   PF_PRICING_FORCE_UNPROVEN=10058
#                                 child A alone, because child A alone has a
#                                 policy: highs answers caps().proofStatuses
#                                 TRUE, so without the hook its emptiness claim
#                                 would be PROVEN, nothing would be ledgered and
#                                 there would be no debt to intercept
#                                 (tests/fixtures/pfe006/README.md s6.2).
#                                 Child B is NOT named: it is the block whose
#                                 honest non-improving point has to be judged by
#                                 alpha rather than by membership, and a hook on
#                                 it would change what is being tested.
#
# THE ORACLES, each a theorem of the mechanism rather than a number read off a
# previous run.
#
#   R DERIVED                     the terminal round is READ OFF the run, from
#                                 child A's last terminal_skip / rider exchange.
#                                 Pinning it would make this lane a schedule
#                                 test, and the schedule is the debt lanes'
#                                 subject, not this one.
#   T1 a rider IS published for 10058 at R
#                                 the interception RAN.
#   T2 certified_at_terminal for 10058 at R
#                                 and it SETTLED: child A's certifier answered
#                                 the same true vector and confirmed the claim.
#   T3 a terminal_settle stamp at R whose residual does not carry @R
#                                 the round became a TRUE terminal. A residual
#                                 naming @R would mean the stamp fired over an
#                                 unsettled terminal claim.
#   T4 feasible / -61.0           THE ANSWER DOES NOT MOVE. The defect is a missing
#                                 PROOF, not a wrong answer, and the interception must not
#                                 purchase the proof with a different optimum. The word is
#                                 feasible: child A's own answer stays unproven after the
#                                 re-ask, so the campaign's proof is withheld.
#
# Exit status: 0 PASS, 1 FAIL.

set -uo pipefail

WORKDIR="${1:-}"
[ -n "$WORKDIR" ] && [ -d "$WORKDIR" ] || { echo "assert_pfe006_mixed_policy.sh: workdir missing" >&2; exit 1; }

ORACLE_OBJECTIVE="-61.0"
ORACLE_TOL="0.005"
# child A's own answer stays unproven after the re-ask, so the campaign's proof is withheld: it ends feasible, exit 10
ORACLE_EXIT=10

CHILD_A=10058      # carries the policy
CHILD_B=10048      # carries NO guarantee -- the block F4a could not see

PASS=0
FAIL=0
ok()  { echo "PASS  $*"; PASS=$((PASS + 1)); }
bad() { echo "FAIL  $*"; FAIL=$((FAIL + 1)); }

RESULTS="$WORKDIR/app/results.json"
APP_EXIT="$(cat "$WORKDIR/app_exit_code" 2>/dev/null)"
RMP_ERR="$WORKDIR/rmp.err"

#--------------------------------------------------------------------------
# Readers. The evidence is the PF_LOG context text on the master's stderr,
# the same place every other pfe006 assert reads it from.
#--------------------------------------------------------------------------
cert_events() {
  grep -aoE 'block=[0-9]+; round=[0-9]+; event=[a-z_]+[^"]*' "$RMP_ERR" 2>/dev/null
}

cert_rounds_for() {   # $1 = service id, $2 = event name -> the rounds, ascending
  cert_events | grep -aE "^block=$1; round=[0-9]+; event=$2([^a-z_]|$)" \
    | sed -E 's/^block=[0-9]+; round=([0-9]+);.*/\1/' | sort -n | uniq
}

rider_publish_rounds_for() {   # $1 = service id
  grep -aoE 'phase=rider_publish; round=[0-9]+; block=[0-9]+; subproblem_service_id=[0-9]+; iteration=[0-9]+; outcome=sent' "$RMP_ERR" 2>/dev/null \
    | grep -aF "subproblem_service_id=$1;" \
    | sed -E 's/^phase=rider_publish; round=([0-9]+);.*/\1/' | sort -n | uniq
}

settle_stamp() {
  grep -aoE 'event=terminal_settle[^"]*' "$RMP_ERR" 2>/dev/null
}

field_of() {
  printf '%s' "$1" | grep -aoE "(^|; )$2=[^;\"]*" | head -1 | sed -E "s/^(; )?$2=//"
}

envelope_status() {
  python3 - "$RESULTS" <<'PYEOF' 2>/dev/null
import json, sys
try:
    doc = json.load(open(sys.argv[1]))
except Exception:
    sys.exit(0)
print((doc.get("overall") or {}).get("status", ""))
PYEOF
}

envelope_number() {
  python3 - "$RESULTS" "$1" <<'PYEOF' 2>/dev/null
import json, sys
try:
    doc = json.load(open(sys.argv[1]))
except Exception:
    sys.exit(0)
print((doc.get("overall") or {}).get(sys.argv[2], ""))
PYEOF
}

near() {   # $1 value, $2 oracle, $3 tolerance
  python3 - "$1" "$2" "$3" <<'PYEOF' 2>/dev/null
import sys
try:
    print("1" if abs(float(sys.argv[1]) - float(sys.argv[2])) <= float(sys.argv[3]) else "0")
except Exception:
    print("0")
PYEOF
}

echo "---- pfe006-mixed-policy  A DOCUMENT WHERE SOME BLOCK CERTIFIES AND SOME DOES NOT (TI-FD F4a) ----"

#--------------------------------------------------------------------------
# 0. THE HOOKS ARE THE ONES THIS LANE CLAIMS.
#--------------------------------------------------------------------------
if [ "${PF_PRICING_FORCE_UNPROVEN:-}" = "$CHILD_A" ]; then
  ok "hook: PF_PRICING_FORCE_UNPROVEN=$CHILD_A -- the policy-carrying child's claims are ledgerable at all"
else
  bad "hook: PF_PRICING_FORCE_UNPROVEN='${PF_PRICING_FORCE_UNPROVEN:-<unset>}' (expected exactly $CHILD_A)"
fi

if [ -z "${PF_PRICING_FORCE_FALSE_EMPTY:-}" ] && [ -z "${PF_PRICING_FORCE_RIDER_STALL:-}" ]; then
  ok "hooks: neither FALSE_EMPTY nor RIDER_STALL is set -- every claim on this lane is the engine's own"
else
  bad "hooks: FALSE_EMPTY='${PF_PRICING_FORCE_FALSE_EMPTY:-}' RIDER_STALL='${PF_PRICING_FORCE_RIDER_STALL:-}' -- neither belongs on this lane"
fi

#--------------------------------------------------------------------------
# 1. THE DOCUMENT IS MIXED. Asserted from the fixture rather than assumed,
#    because a lane whose asymmetry has silently gone away tests nothing.
#--------------------------------------------------------------------------
DOC="$WORKDIR/app/Pf_e006_mixed.problem.json"
if [ ! -f "$DOC" ]; then
  DOC="$(ls "$WORKDIR"/app/*mixed*.problem.json 2>/dev/null | head -1)"
fi
if [ -n "$DOC" ] && [ -f "$DOC" ]; then
  mixed="$(python3 - "$DOC" <<'PYEOF' 2>/dev/null
import json, sys
doc = json.load(open(sys.argv[1]))
nodes = doc["topology"]["nodes"]
def has_guarantee(name):
    svc = nodes[name]["services"]["priceSubproblem"]
    return "guarantee" in svc["solver"]
print("%d%d" % (1 if has_guarantee("child_a") else 0, 1 if has_guarantee("child_b") else 0))
PYEOF
)"
  if [ "$mixed" = "10" ]; then
    ok "document: child A carries a guarantee and child B does NOT -- the asymmetry this lane exists for"
  else
    bad "document: guarantee presence (child_a,child_b) = '$mixed', expected '10'"
  fi
else
  bad "document: could not find the staged mixed definition under $WORKDIR/app"
fi

#--------------------------------------------------------------------------
# 2. R, DERIVED. The terminal round is child A's LAST ledgered round -- the one
#    its terminal claim is made at -- and it is read off the run.
#--------------------------------------------------------------------------
echo "      --- RECORDED: every certification event ---"
cert_events | sed 's/^/        /'

skip_rounds="$(cert_rounds_for "$CHILD_A" terminal_skip)"
last_round="$(printf '%s\n' $skip_rounds | tail -1)"

if [ -n "$last_round" ]; then
  ok "terminal_skip rounds for child A: $(printf '%s' "$skip_rounds" | tr '\n' ' ')-- R DERIVED as $last_round (never pinned)"
else
  bad "no event=terminal_skip for child A anywhere in the run -- the lane cannot derive R"
fi

#--------------------------------------------------------------------------
# 3. T1 -- THE INTERCEPTION RAN. A rider is published for child A at R.
#--------------------------------------------------------------------------
pub_rounds="$(rider_publish_rounds_for "$CHILD_A")"
echo "      --- RECORDED: rider_publish rounds for child A: $(printf '%s' "$pub_rounds" | tr '\n' ' ')---"

if [ -n "$last_round" ] && printf '%s\n' $pub_rounds | grep -qx "$last_round"; then
  ok "T1 rider published for child A at R=$last_round -- the candidate-terminal interception RAN"
else
  bad "T1 NO rider published for child A at R='$last_round' (F4a: the non-policy block's non-improving point declared the round non-terminal)"
fi

#--------------------------------------------------------------------------
# 4. T2 -- AND IT SETTLED. certified_at_terminal for child A at R.
#--------------------------------------------------------------------------
cert_rounds="$(cert_rounds_for "$CHILD_A" certified_at_terminal)"
if [ -n "$last_round" ] && printf '%s\n' $cert_rounds | grep -qx "$last_round"; then
  ok "T2 certified_at_terminal for child A at R=$last_round -- the certifier confirmed the claim on the SAME true vector"
else
  bad "T2 no certified_at_terminal for child A at R='$last_round' (rounds seen: $(printf '%s' "$cert_rounds" | tr '\n' ' '))"
fi

#--------------------------------------------------------------------------
# 5. T3 -- THE ROUND BECAME A TRUE TERMINAL.
#--------------------------------------------------------------------------
stamp="$(settle_stamp | tail -1)"
echo "      --- RECORDED: the settlement stamp ---"
printf '        %s\n' "${stamp:-<none>}"

if [ -n "$stamp" ]; then
  ok "T3a settlement stamp present"
  stamp_round="$(field_of "$stamp" round)"
  if [ -n "$last_round" ] && [ "$stamp_round" = "$last_round" ]; then
    ok "T3b the stamp is at R=$last_round -- the same round the claim was made and settled at"
  else
    bad "T3b the stamp is at round '$stamp_round', R=$last_round"
  fi
  residual="$(field_of "$stamp" residual)"
  if [ -n "$last_round" ] && printf '%s' "$residual" | grep -qF "@$last_round"; then
    bad "T3c the stamp's residual '$residual' NAMES the terminal round -- it settled over an unsettled terminal claim"
  else
    ok "T3c the stamp's residual ('$residual') does not carry @$last_round -- no terminal claim is left owing"
  fi
else
  bad "T3 NO settlement stamp in the run -- nothing declared a true terminal"
fi

#--------------------------------------------------------------------------
# 6. T4 -- THE ANSWER DOES NOT MOVE.
#--------------------------------------------------------------------------
if [ "$APP_EXIT" = "$ORACLE_EXIT" ]; then
  ok "app exit: $APP_EXIT -- the run completes; F4a was a missing PROOF, not a wrong answer"
else
  bad "app exit: '$APP_EXIT' (ORACLE $ORACLE_EXIT)"
fi

status="$(envelope_status)"
# child A's own answer stays unproven after the re-ask, so the campaign's proof is withheld: feasible, never optimal
if [ "$status" = "feasible" ]; then
  ok "T4a envelope status: feasible"
else
  bad "T4a envelope status: '$status' (expected feasible)"
fi
# THE BOUND BESIDE THE WORD: a campaign whose proof is withheld publishes a bestBound that is valid or none. When
# present it may not exceed the optimum (minimisation); when absent the envelope says so (absent=bestBound).
best_bound="$(envelope_number bestBound)"
if [ -n "$best_bound" ] && [ "$best_bound" != "None" ]; then
  if python3 -c "
import sys
v = float('$best_bound'); sys.exit(0 if abs(v) < 1.0e30 and v <= float('$ORACLE_OBJECTIVE') + float('$ORACLE_TOL') else 1)" 2>/dev/null; then
    ok "envelope bestBound: $best_bound -- a valid bound, not above the ORACLE $ORACLE_OBJECTIVE (+$ORACLE_TOL)"
  else
    bad "envelope bestBound: '$best_bound' is above the ORACLE $ORACLE_OBJECTIVE (+$ORACLE_TOL), or is not a value in hand (|bound| >= 1e30) -- not a valid bound"
  fi
elif envelope_number diagnostics | grep -qF 'absent=bestBound'; then
  ok "envelope bestBound: absent, and the envelope says so (absent=bestBound)"
else
  bad "envelope bestBound: absent, and no diagnostic says so (expected absent=bestBound)"
fi

objective="$(envelope_number objectiveValue)"
if [ "$(near "$objective" "$ORACLE_OBJECTIVE" "$ORACLE_TOL")" = "1" ]; then
  ok "T4b envelope objective: $objective (ORACLE $ORACLE_OBJECTIVE +/-$ORACLE_TOL) -- the debt document's optimum, unmoved"
else
  bad "T4b envelope objective: '$objective' (ORACLE $ORACLE_OBJECTIVE +/-$ORACLE_TOL)"
fi

#--------------------------------------------------------------------------
# 7. THE CONTROL. Child B carries no policy, so it may NEVER be ledgered, never
#    be asked for a proof, and never appear in a certification event.
#--------------------------------------------------------------------------
b_events="$(cert_events | grep -acE "^block=$CHILD_B;" 2>/dev/null)"; [ -n "$b_events" ] || b_events=0
if [ "$b_events" = "0" ]; then
  ok "control child B: ZERO certification events -- a block with no guarantee owes no proof and is asked for none"
else
  bad "control child B: $b_events certification event(s) -- a block with no guarantee was ledgered"
fi

b_riders="$(rider_publish_rounds_for "$CHILD_B" | wc -l | tr -d ' ')"
if [ "$b_riders" = "0" ]; then
  ok "control child B: ZERO riders -- the predicate READS its point, it does not interrogate it"
else
  bad "control child B: $b_riders rider(s) published to a block that carries no certification policy"
fi

#--------------------------------------------------------------------------
# 8. NO NEW STATE. A rider is an ordinary reduced-costs cycle.
#--------------------------------------------------------------------------
rejected=0
for stream in "$WORKDIR"/*.err; do
  [ -f "$stream" ] || continue
  n=$(grep -acF 'state.command_rejected' "$stream" 2>/dev/null); [ -n "$n" ] || n=0
  rejected=$(( rejected + n ))
done
if [ "$rejected" = "0" ]; then
  ok "state machines: zero state.command_rejected records on any stream"
else
  bad "state machines: $rejected state.command_rejected record(s)"
fi

echo "----"
if [ "$FAIL" = 0 ]; then
  echo "ASSERT PASS  (pfe006-mixed-policy) -- $PASS check(s)"
  exit 0
fi
echo "ASSERT FAIL  (pfe006-mixed-policy) -- $FAIL failure(s), $PASS pass(es)"
exit 1
