#!/usr/bin/env bash
#
# assert_pfe006_rider_recover.sh -- THE RETRY LOOP SETTLES, IT DOES NOT COUNT.
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# Usage:
#   assert_pfe006_rider_recover.sh <workdir>
#
# WHAT THIS LANE IS FOR.
#
# docs/design/rider_timeouts.md s7 describes it in one line: "a rider that
# returns on a LATER attempt, proving the retry loop settles the debt rather
# than merely counting to retries". The distinction is the whole lane. A retry
# loop that re-issued nothing and simply waited `retries` times would produce
# the same attempt count as this one and settle nothing, and pfe006-rider-fail
# could not tell them apart -- there, everything times out either way.
#
# THE CONFIGURATION.
#
#   Pf_e006_rider_recover.problem.json   terminal_only + riderTimeout
#                                        {deadlineSeconds 15.0, retries 3,
#                                         onExhaustion fail_run} on BOTH children
#   PF_PRICING_FORCE_UNPROVEN=10058,10048     both children's claims ledgerable
#   PF_PRICING_FORCE_RIDER_STALL=10058:2      child A withholds the FIRST TWO
#                                             rider replies and answers the
#                                             THIRD. The budget is 3 retries, so
#                                             the run has room to spare -- an
#                                             answer arriving on the LAST
#                                             possible attempt would leave
#                                             "recovered" and "got lucky"
#                                             indistinguishable.
#
# THE EXACT ORACLES.
#
#   deadline 15, retries 3   read back from the document.
#   wait 15 seconds          min(15, 600).
#   2 timeouts on child A    attempts 0 and 1 expire, both response=retried.
#   2 re-issues              one per expiry, at DISTINCT iterCounts.
#   NO fail_run              onExhaustion is fail_run and it MUST NOT fire: the
#                            debt is settled before the budget runs out.
#   app exit 10              the run completes; its proof is withheld, because
#                            both children's answers stay unproven.
#
#   AND THEN THE ENTIRE pfe006-debt LEDGER, UNCHANGED. This document differs
#   from Pf_e006_debt.problem.json in the riderTimeout block and nothing else,
#   and a timeout contract governs WHEN the master gives up waiting -- never
#   what the answer is. So every number pfe006-debt asserts must reappear here
#   after a recovery: objective -61, eight rounds, claims 5, certified_inline 0,
#   skipped 5, certified_at_terminal 2, audit_failures 0, escalated 0, residual
#   debt 3 named as 10058@4,10058@5,10058@6. THAT is what "settles" means, and
#   it is why this lane asserts the ledger rather than just the retry count.
#
# Exit status: 0 PASS, 1 FAIL.

set -uo pipefail

WORKDIR="${1:-}"
[ -n "$WORKDIR" ] && [ -d "$WORKDIR" ] || { echo "assert_pfe006_rider_recover.sh: workdir missing" >&2; exit 1; }

ORACLE_DEADLINE=15
ORACLE_RETRIES=3
ORACLE_WAIT=15
ORACLE_TIMEOUTS=2
ORACLE_REISSUES=2
ORACLE_OBJECTIVE="-61.0"
TOLERANCE="0.005"
# Phase I adds one round: InitVarsLimit=0 starts every campaign there; the claims close at round 7.
# Round 7's answers stay unproven after the re-ask, so round 7 is not exact and does not close the campaign:
# the master prices the same price once more, round 8, and ends there.
ORACLE_ROUNDS=8

CHILD_A=10058
CHILD_B=10048

PASS=0
FAIL=0
ok()  { echo "PASS  $*"; PASS=$((PASS + 1)); }
bad() { echo "FAIL  $*"; FAIL=$((FAIL + 1)); }

RESULTS="$WORKDIR/app/results.json"
APP_EXIT="$(cat "$WORKDIR/app_exit_code" 2>/dev/null)"
RMP_ERR="$WORKDIR/rmp.err"

readback_stamps() {
  grep -aoE 'block=[0-9]+; round=[0-9]+; event=rider_policy_readback[^"]*' "$1" 2>/dev/null
}

timeout_records() {
  grep -aoE 'event=rider_timeout; [^"]*' "$1" 2>/dev/null | grep -aF "subproblem_service_id=$2;"
}

field_of() {
  printf '%s' "$1" | grep -aoE "(^|; )$2=[^;\"]*" | head -1 | sed -E "s/^(; )?$2=//"
}

readback_field() {
  field_of "$(readback_stamps "$1" | grep -aF "block=$2;" | head -1)" "$3"
}

timeout_count() { timeout_records "$1" "$2" | wc -l | tr -d ' '; }

timeout_field_sequence() {
  local rec out=""
  while IFS= read -r rec; do
    [ -n "$rec" ] || continue
    out="$out $(field_of "$rec" "$3")"
  done < <(timeout_records "$1" "$2")
  printf '%s' "${out# }"
}

reissue_count() {
  grep -acE 'phase=rider_reissue; round=[0-9]+; block=[0-9]+; subproblem_service_id=[0-9]+; iteration=[0-9]+; outcome=sent' "$1" 2>/dev/null | tr -d ' '
}

reissue_iterations() {
  grep -aoE 'phase=rider_reissue;[^"]*outcome=sent' "$1" 2>/dev/null \
    | grep -aoE 'iteration=[0-9]+' | sed 's/iteration=//' | tr '\n' ' ' | sed 's/ $//'
}

cert_event_present() {
  grep -aqE "block=$2; round=[0-9]+; event=$3" "$1" 2>/dev/null
}

round_count() {
  grep -aoE 'phase=publish; round=[0-9]+' "$1" 2>/dev/null | sort -u | wc -l | tr -d ' '
}

jsonval() {
  python3 - "$1" "$2" <<'PYEOF' 2>/dev/null
import json, sys
try:
    doc = json.load(open(sys.argv[1]))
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

service_error_count() {
  python3 - "$1" <<'PYEOF' 2>/dev/null
import json, sys
try:
    doc = json.load(open(sys.argv[1]))
except Exception:
    print("unreadable"); sys.exit(0)
print(len((doc.get("overall") or {}).get("serviceErrors") or []))
PYEOF
}

settle() {
  python3 - "$RMP_ERR" "$1" <<'PYEOF' 2>/dev/null
import re, sys
try:
    blob = open(sys.argv[1], "rb").read().decode("utf-8", "replace")
except Exception:
    sys.exit(1)
m = re.search(r"event=terminal_settle;[^\"]*", blob)
if not m: sys.exit(1)
f = re.search(r"%s=([^;\"\\\\]+)" % re.escape(sys.argv[2]), m.group(0))
if not f: sys.exit(1)
print(f.group(1).strip())
PYEOF
}

expect_settle() {
  local field="$1" want="$2" got
  got="$(settle "$field")"
  if [ "$got" = "$want" ]; then
    ok "settlement $field: $got (ORACLE $want -- pfe006-debt's own value, unchanged by a recovery)"
  else
    bad "settlement $field: '$got' (ORACLE $want) -- a disagreement here is a FINDING"
  fi
}

echo "---- pfe006-rider-recover  THE RETRY LOOP SETTLES (deadline 15.0, retries 3; STALL 2 on $CHILD_A) ----"

#--------------------------------------------------------------------------
# 0. THE HOOKS.
#--------------------------------------------------------------------------
if [ "${PF_PRICING_FORCE_RIDER_STALL:-}" = "$CHILD_A:2" ]; then
  ok "hook: PF_PRICING_FORCE_RIDER_STALL=$CHILD_A:2 -- the first TWO rider replies withheld, the third answered"
else
  bad "hook: PF_PRICING_FORCE_RIDER_STALL='${PF_PRICING_FORCE_RIDER_STALL:-<unset>}' (expected $CHILD_A:2)"
fi

if [ "${PF_PRICING_FORCE_UNPROVEN:-}" = "$CHILD_A,$CHILD_B" ]; then
  ok "hook: PF_PRICING_FORCE_UNPROVEN=$CHILD_A,$CHILD_B -- both children's claims are ledgerable at all"
else
  bad "hook: PF_PRICING_FORCE_UNPROVEN='${PF_PRICING_FORCE_UNPROVEN:-<unset>}' (expected $CHILD_A,$CHILD_B)"
fi

#--------------------------------------------------------------------------
# 1. THE READ-BACK CHECKPOINT, on a SECOND set of values. The fail lane proves
#    the document's reader returns 5/2/fail_run; this one proves it is reading the
#    document rather than a constant.
#--------------------------------------------------------------------------
echo "      --- RECORDED: every rider_policy_readback stamp ---"
readback_stamps "$RMP_ERR" | sed 's/^/        /'

rb_deadline="$(readback_field "$RMP_ERR" "$CHILD_A" deadline_seconds)"
rb_retries="$(readback_field "$RMP_ERR" "$CHILD_A" retries)"
rb_onexh="$(readback_field "$RMP_ERR" "$CHILD_A" on_exhaustion)"
rb_wait="$(readback_field "$RMP_ERR" "$CHILD_A" wait_seconds)"

if [ "$rb_deadline" = "$ORACLE_DEADLINE" ]; then
  ok "READ-BACK deadline_seconds: $rb_deadline (fixture 15.0) -- a DIFFERENT value from the fail lane's 5"
else
  bad "READ-BACK deadline_seconds: '$rb_deadline' (fixture 15.0) -- a CARRIAGE DEFECT and a FINDING"
fi

if [ "$rb_retries" = "$ORACLE_RETRIES" ]; then
  ok "READ-BACK retries: $rb_retries (fixture 3)"
else
  bad "READ-BACK retries: '$rb_retries' (fixture 3) -- a CARRIAGE DEFECT and a FINDING"
fi

if [ "$rb_onexh" = "fail_run" ]; then
  ok "READ-BACK on_exhaustion: $rb_onexh (fixture fail_run -- present, and deliberately NOT reached)"
else
  bad "READ-BACK on_exhaustion: '$rb_onexh' (fixture fail_run)"
fi

if [ "$rb_wait" = "$ORACLE_WAIT" ]; then
  ok "wait_seconds: $rb_wait (ORACLE min(15, 600) = 15)"
else
  bad "wait_seconds: '$rb_wait' (ORACLE $ORACLE_WAIT)"
fi

#--------------------------------------------------------------------------
# 2. THE LOOP RAN, AND THEN STOPPED BECAUSE IT SUCCEEDED.
#--------------------------------------------------------------------------
echo "      --- RECORDED: every rider_timeout record for child A ---"
timeout_records "$RMP_ERR" "$CHILD_A" | sed 's/^/        /'

timeouts="$(timeout_count "$RMP_ERR" "$CHILD_A")"
if [ "$timeouts" = "$ORACLE_TIMEOUTS" ]; then
  ok "timeouts on child A: $timeouts (ORACLE 2 -- the two withheld replies, and no more)"
else
  bad "timeouts on child A: $timeouts (ORACLE $ORACLE_TIMEOUTS) -- a disagreement here is a FINDING"
fi

resp="$(timeout_field_sequence "$RMP_ERR" "$CHILD_A" response)"
if [ "$resp" = "retried retried" ]; then
  ok "response sequence: '$resp' (ORACLE 'retried retried' -- no fail_run, because the budget never ran out)"
else
  bad "response sequence: '$resp' (ORACLE 'retried retried')"
fi

if [ "$(timeout_field_sequence "$RMP_ERR" "$CHILD_A" attempt)" = "0 1" ]; then
  ok "attempt numbering: '0 1' -- two expiries out of a budget of 3, so the answer arrived with room to spare"
else
  bad "attempt numbering: '$(timeout_field_sequence "$RMP_ERR" "$CHILD_A" attempt)' (ORACLE '0 1')"
fi

reissues="$(reissue_count "$RMP_ERR")"
if [ "$reissues" = "$ORACLE_REISSUES" ]; then
  ok "rider re-issues: $reissues (ORACLE 2 -- ONE PER EXPIRY, which is what makes this a loop that acts)"
else
  bad "rider re-issues: $reissues (ORACLE $ORACLE_REISSUES)"
fi

iters="$(reissue_iterations "$RMP_ERR")"
distinct="$(printf '%s\n' $iters | sort -u | wc -l | tr -d ' ')"
if [ -n "$iters" ] && [ "$distinct" = "$ORACLE_REISSUES" ]; then
  ok "re-issue iterations: '$iters' -- each attempt a FRESH exchange the child's stale-price guard cannot drop"
else
  bad "re-issue iterations: '$iters' -- $distinct distinct, expected $ORACLE_REISSUES"
fi

if ! timeout_records "$RMP_ERR" "$CHILD_A" | grep -qF 'response=fail_run'; then
  ok "NO fail_run: the response the document names was never reached, because the debt was SETTLED first"
else
  bad "a fail_run response fired on a lane whose rider recovered"
fi

#--------------------------------------------------------------------------
# 3. IT SETTLED. Not "it stopped retrying" -- it settled, and the ledger says so.
#--------------------------------------------------------------------------
if cert_event_present "$RMP_ERR" "$CHILD_A" certified_at_terminal; then
  ok "child A: certified_at_terminal -- THE RECOVERED RIDER SETTLED THE DEBT"
else
  bad "child A: no certified_at_terminal -- the loop counted to its budget and settled nothing"
fi

if cert_event_present "$RMP_ERR" "$CHILD_B" certified_at_terminal; then
  ok "child B: certified_at_terminal -- the control child settled normally"
else
  bad "child B: no certified_at_terminal"
fi

if [ "$(timeout_count "$RMP_ERR" "$CHILD_B")" = "0" ]; then
  ok "control child B: ZERO rider_timeout records -- only the named child was stalled"
else
  bad "control child B: $(timeout_count "$RMP_ERR" "$CHILD_B") rider_timeout record(s), expected 0"
fi

#--------------------------------------------------------------------------
# 4. THE RUN COMPLETED, AND THE ANSWER IS UNCHANGED. A timeout contract decides
#    when the master stops waiting; it must never decide what the answer is.
#--------------------------------------------------------------------------
# both children's answers stay unproven after the re-ask, so the campaign's proof is withheld: it ends feasible, exit 10
if [ "$APP_EXIT" = "10" ]; then
  ok "app exit: 10 -- the run completed (feasible: its proof withheld)"
else
  bad "app exit: '$APP_EXIT' (expected 10)"
fi

status="$(jsonval "$RESULTS" status)"
# both children's answers stay unproven after the re-ask, so the campaign's proof is withheld: feasible, never optimal
if [ "$status" = "feasible" ]; then
  ok "envelope status: feasible"
else
  bad "envelope status: '$status' (expected feasible)"
fi
# THE BOUND BESIDE THE WORD: a campaign whose proof is withheld publishes a bestBound that is valid or none. When
# present it may not exceed the optimum (minimisation); when absent the envelope says so (absent=bestBound).
best_bound="$(jsonval "$RESULTS" bestBound)"
if [ -n "$best_bound" ] && [ "$best_bound" != "None" ]; then
  if python3 -c "
import sys
v = float('$best_bound'); sys.exit(0 if abs(v) < 1.0e30 and v <= float('$ORACLE_OBJECTIVE') + float('$TOLERANCE') else 1)" 2>/dev/null; then
    ok "envelope bestBound: $best_bound -- a valid bound, not above the ORACLE $ORACLE_OBJECTIVE (+$TOLERANCE)"
  else
    bad "envelope bestBound: '$best_bound' is above the ORACLE $ORACLE_OBJECTIVE (+$TOLERANCE), or is not a value in hand (|bound| >= 1e30) -- not a valid bound"
  fi
elif jsonval "$RESULTS" diagnostics | grep -qF 'absent=bestBound'; then
  ok "envelope bestBound: absent, and the envelope says so (absent=bestBound)"
else
  bad "envelope bestBound: absent, and no diagnostic says so (expected absent=bestBound)"
fi

errs="$(service_error_count "$RESULTS")"
if [ "$errs" = "0" ]; then
  ok "envelope serviceErrors: 0 -- a recovered rider leaves no structured failure behind"
else
  bad "envelope serviceErrors: $errs (expected 0)"
fi

objective="$(jsonval "$RESULTS" objectiveValue)"
if [ -n "$objective" ] && python3 -c "
import sys
sys.exit(0 if abs(float('$objective') - float('$ORACLE_OBJECTIVE')) <= float('$TOLERANCE') else 1)" 2>/dev/null; then
  ok "envelope objective: $objective (ORACLE $ORACLE_OBJECTIVE +/-$TOLERANCE -- pfe006-k1's own optimum)"
else
  bad "envelope objective: '$objective' (ORACLE $ORACLE_OBJECTIVE) -- a disagreement here is a FINDING"
fi

rounds="$(round_count "$RMP_ERR")"
if [ "$rounds" = "$ORACLE_ROUNDS" ]; then
  ok "pricing rounds: $rounds (ORACLE $ORACLE_ROUNDS -- pfe006-debt's own count; a rider re-issue is not a pricing round)"
else
  bad "pricing rounds: $rounds (ORACLE $ORACLE_ROUNDS) -- a disagreement here is a FINDING"
fi

#--------------------------------------------------------------------------
# 5. THE WHOLE pfe006-debt LEDGER, REPRODUCED AFTER A RECOVERY.
#--------------------------------------------------------------------------
expect_settle claims 5
expect_settle certified_inline 0
expect_settle skipped 5
expect_settle certified_at_terminal 2
expect_settle audit_failures 0
expect_settle audit_settled 0
expect_settle escalated 0
expect_settle residual_debt 3

residual="$(settle residual)"
echo "      residual debt (named): $residual"
# Phase I adds one round: InitVarsLimit=0 starts every campaign there.
if [ "$residual" = "${CHILD_A}@4,${CHILD_A}@5,${CHILD_A}@6" ]; then
  ok "residual debt NAMES the three interior claims: $residual"
else
  bad "residual debt: '$residual' (ORACLE ${CHILD_A}@4,${CHILD_A}@5,${CHILD_A}@6)"
fi

#--------------------------------------------------------------------------
# 6. NO NEW STATE AND NO NEW EVENT.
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
  echo "ASSERT PASS  (pfe006-rider-recover) -- $PASS check(s)"
  exit 0
fi
echo "ASSERT FAIL  (pfe006-rider-recover) -- $FAIL failure(s), $PASS pass(es)"
exit 1
