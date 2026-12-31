#!/usr/bin/env bash
#
# assert_pfe006_rider_drop.sh -- THE RIDER'S REPLY DROPPED ONCE.
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# Usage:
#   assert_pfe006_rider_drop.sh <workdir>
#
# WHAT THIS LANE IS FOR.
#
# A lost rider reply is among the scenarios no
# hook forces. The rider lanes force silence by the stall hook -- every reply
# (fail), two (recover), a departure (departed) -- and none drops EXACTLY ONE
# reply. This lane does, by the chaos flag drop_rider_reply on child A's launch
# line alone: child A's first certify-rider reply is built, logged and not
# written; its second -- the answer to the master's re-issue -- goes out.
#
# THE CONFIGURATION.
#
#   Pf_e006_rider_fail.problem.json   terminal_only + riderTimeout
#                                     {deadlineSeconds 5.0, retries 2,
#                                      onExhaustion fail_run} on BOTH children
#                                     (T1; untouched)
#   PF_PRICING_FORCE_UNPROVEN=10058,10048
#                                     both children's claims ledgerable at all
#   PF_CHAOS=drop_rider_reply on sub1 (10058) only; child B is the control
#
# THE EXACT ORACLES, the product's records, never the fault's own line:
#
#   ONE rider_timeout on child A   attempt 0, elapsed_ms=5000 (the deadline
#                                  composition min(5, 600) = 5), response
#                                  retried -- the one dropped reply, measured
#   ONE re-issue                   at a DISTINCT iterCount
#   the re-issue answered          rider_reply filled for child A at round 7,
#                                  then certified_at_terminal: THE RECOVERY;
#                                  child A's rider of round 8 is answered at
#                                  once
#   NO fail_run                    the document names it and it is never
#                                  reached; no solver.rider_timeout_exhausted,
#                                  serviceErrors empty, app exit 10 (the
#                                  proof withheld: the answers stay unproven)
#   THE BOUND                      the one expiry is the deadline (5 s): the
#                                  run's rider wait cost one deadline and the
#                                  re-issue's own reply time, never a second
#                                  deadline
#   AND the pfe006-debt ledger     objective -61, eight rounds, terminal_settle
#                                  with claims=5, certified_at_terminal=2,
#                                  residual 10058@4,10058@5,10058@6: a dropped
#                                  reply changes WHEN the master gives up
#                                  waiting, never what the answer is
#
# Exit status: 0 PASS, 1 FAIL.

set -uo pipefail

WORKDIR="${1:-}"
[ -n "$WORKDIR" ] && [ -d "$WORKDIR" ] || { echo "assert_pfe006_rider_drop.sh: workdir missing" >&2; exit 1; }

ORACLE_DEADLINE=5
ORACLE_WAIT=5
ORACLE_TIMEOUTS=1
ORACLE_REISSUES=1
ORACLE_OBJECTIVE="-61.0"
TOLERANCE="0.005"
# Round 7's answers stay unproven after the re-ask, so round 7 is not exact and does not close the campaign:
# the master prices the same price once more, round 8, and ends there.
ORACLE_ROUNDS=8
ORACLE_ROUND=7

CHILD_A=10058
CHILD_B=10048

# The product mark this assert counts (the publish mark, spelled once in
# marks.sh and pinned to its header by pf_HarnessMarksParity).
. "$(dirname "${BASH_SOURCE[0]}")/marks.sh"
PUBLISH_MARK="$PF_MARK_SUBPROB_PUBLISH_BEGIN"

PASS=0
FAIL=0
ok()  { echo "PASS  $*"; PASS=$((PASS + 1)); }
bad() { echo "FAIL  $*"; FAIL=$((FAIL + 1)); }

RESULTS="$WORKDIR/app/results.json"
APP_EXIT="$(cat "$WORKDIR/app_exit_code" 2>/dev/null)"
RMP_ERR="$WORKDIR/rmp.err"
SUB_A_ERR="$WORKDIR/sub1.err"
SUB_B_ERR="$WORKDIR/sub2.err"

count() { pf_c=$(grep -acF -- "$2" "$1" 2>/dev/null); [ -n "$pf_c" ] || pf_c=0; printf '%s' "$pf_c"; }

timeout_records() {
  grep -aoE 'event=rider_timeout; [^"]*' "$1" 2>/dev/null | grep -aF "subproblem_service_id=$2;"
}
field_of() {
  printf '%s' "$1" | grep -aoE "(^|; )$2=[^;\"]*" | head -1 | sed -E "s/^(; )?$2=//"
}
timeout_count() { timeout_records "$1" "$2" | wc -l | tr -d ' '; }
reissue_records() {
  grep -aoE 'phase=rider_reissue; round=[0-9]+; block=[0-9]+; subproblem_service_id=[0-9]+; iteration=[0-9]+; outcome=sent' "$1" 2>/dev/null | grep -aF "subproblem_service_id=$2;"
}
rider_publish_iteration() {   # $1 service id -> the first issue's iteration
  grep -aoE 'phase=rider_publish; round=[0-9]+; block=[0-9]+; subproblem_service_id=[0-9]+; iteration=[0-9]+; outcome=sent' "$RMP_ERR" 2>/dev/null \
    | grep -aF "subproblem_service_id=$1;" | head -1 | grep -aoE 'iteration=[0-9]+' | sed 's/iteration=//'
}
rider_reply_outcomes() {   # $1 service id -> "round:outcome" lines
  grep -aoE 'phase=rider_reply; round=[0-9]+; block=[0-9]+; subproblem_service_id=[0-9]+; iteration=[0-9]+; outcome=[a-z_]+' "$RMP_ERR" 2>/dev/null \
    | grep -aF "subproblem_service_id=$1;" | sed -E 's/^phase=rider_reply; round=([0-9]+);.*outcome=([a-z_]+)$/\1:\2/'
}
cert_event_present() {   # $1 service id, $2 round, $3 event
  grep -aqE "block=$1; round=$2; event=$3([^a-z_]|$)" "$RMP_ERR" 2>/dev/null
}
round_count() {
  grep -aoE 'phase=publish; round=[0-9]+' "$RMP_ERR" 2>/dev/null | sort -u | wc -l | tr -d ' '
}
jsonval() {
  python3 - "$RESULTS" "$1" <<'PYEOF' 2>/dev/null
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
envelope_error_count() {
  python3 - "$RESULTS" <<'PYEOF' 2>/dev/null
import json, sys
try:
    doc = json.load(open(sys.argv[1]))
except Exception:
    print(-1); sys.exit(0)
print(len((doc.get("overall") or {}).get("serviceErrors") or []))
PYEOF
}

echo "---- pfe006-rider-drop  THE RIDER'S REPLY DROPPED ONCE (deadline 5.0, retries 2, fail_run; drop_rider_reply on $CHILD_A) ----"

#--------------------------------------------------------------------------
# 0. THE HOOKS ARE THE ONES THIS LANE CLAIMS.
#--------------------------------------------------------------------------
if [ "${PF_PRICING_FORCE_UNPROVEN:-}" = "$CHILD_A,$CHILD_B" ]; then
  ok "hook: PF_PRICING_FORCE_UNPROVEN=$CHILD_A,$CHILD_B -- both children's claims are ledgerable at all"
else
  bad "hook: PF_PRICING_FORCE_UNPROVEN='${PF_PRICING_FORCE_UNPROVEN:-<unset>}' (expected $CHILD_A,$CHILD_B)"
fi
if [ -z "${PF_PRICING_FORCE_RIDER_STALL:-}" ]; then
  ok "hook: PF_PRICING_FORCE_RIDER_STALL unset -- the drop is the chaos flag's, not the stall hook's"
else
  bad "hook: PF_PRICING_FORCE_RIDER_STALL='${PF_PRICING_FORCE_RIDER_STALL}' is set on this lane"
fi

#--------------------------------------------------------------------------
# 1. THE FAULT FIRED, once, on child A, at the first rider's iteration.
#--------------------------------------------------------------------------
first_iter="$(rider_publish_iteration "$CHILD_A")"
applied_a=$(count "$SUB_A_ERR" "chaos=drop_rider_reply applied arg=")
applied_b=$(count "$SUB_B_ERR" "chaos=drop_rider_reply applied")
if [ "$applied_a" = 1 ] && [ "$applied_b" = 0 ]; then
  ok "the fault fired ONCE on child A and never on child B"
else
  bad "the fault fired $applied_a time(s) on child A and $applied_b on child B (expected 1 and 0)"
fi
if [ -n "$first_iter" ] && [ "$(count "$SUB_A_ERR" "chaos=drop_rider_reply applied arg=$first_iter")" = 1 ]; then
  ok "the dropped reply is the FIRST rider's: applied arg=$first_iter, the iteration the master's rider_publish to $CHILD_A carried"
else
  bad "the applied line's iteration is not the first rider's (rider_publish iteration '$first_iter')"
fi

#--------------------------------------------------------------------------
# 2. ONE DEADLINE EXPIRED, ONE RE-ISSUE, THEN THE ANSWER.
#--------------------------------------------------------------------------
echo "      --- RECORDED: every rider_timeout record for child A ---"
timeout_records "$RMP_ERR" "$CHILD_A" | sed 's/^/        /'
timeouts="$(timeout_count "$RMP_ERR" "$CHILD_A")"
if [ "$timeouts" = "$ORACLE_TIMEOUTS" ]; then
  ok "rider_timeout records on child A: $timeouts (ORACLE 1 -- the one dropped reply, and no more)"
else
  bad "rider_timeout records on child A: $timeouts (ORACLE $ORACLE_TIMEOUTS) -- a disagreement here is a FINDING"
fi
rec="$(timeout_records "$RMP_ERR" "$CHILD_A" | head -1)"
if [ "$(field_of "$rec" attempt)" = "0" ] && [ "$(field_of "$rec" response)" = "retried" ]; then
  ok "the one expiry: attempt=0, response=retried -- the loop re-issued rather than gave up"
else
  bad "the one expiry: attempt='$(field_of "$rec" attempt)' response='$(field_of "$rec" response)' (expected 0 and retried)"
fi
elapsed_ms="$(field_of "$rec" elapsed_ms)"
if [ "$(field_of "$rec" deadline_seconds)" = "$ORACLE_WAIT" ] && [ -n "$elapsed_ms" ] && [ "$elapsed_ms" -ge 4900 ] 2>/dev/null && [ "$elapsed_ms" -le 5500 ] 2>/dev/null; then
  ok "THE BOUND: deadline_seconds=$ORACLE_WAIT (min(5, 600)) and elapsed_ms=$elapsed_ms -- one deadline, measured where it expired"
else
  bad "THE BOUND: deadline_seconds='$(field_of "$rec" deadline_seconds)' elapsed_ms='$elapsed_ms' (expected $ORACLE_WAIT and about 5000)"
fi
reissues="$(reissue_records "$RMP_ERR" "$CHILD_A" | wc -l | tr -d ' ')"
reissue_iter="$(reissue_records "$RMP_ERR" "$CHILD_A" | head -1 | grep -aoE 'iteration=[0-9]+' | sed 's/iteration=//')"
if [ "$reissues" = "$ORACLE_REISSUES" ] && [ -n "$reissue_iter" ] && [ "$reissue_iter" != "$first_iter" ]; then
  ok "rider re-issues: $reissues at iteration $reissue_iter, distinct from the first issue's $first_iter -- a fresh exchange, not a re-ask"
else
  bad "rider re-issues: $reissues (ORACLE $ORACLE_REISSUES), iteration '$reissue_iter' against the first issue's '$first_iter'"
fi
outcomes="$(rider_reply_outcomes "$CHILD_A" | tr '\n' ' ' | sed 's/ $//')"
# the re-issue answered at round 7; round 8, priced after it, closes with A's claim open again, and its rider is
# answered at once (the drop fires once)
if [ "$outcomes" = "$ORACLE_ROUND:filled $ORACLE_ROUNDS:filled" ]; then
  ok "rider_reply for child A: '$outcomes' -- the re-issue was answered and read at the terminal round, round 8's rider at once, and nothing timed out a second time"
else
  bad "rider_reply for child A: '$outcomes' (expected exactly '$ORACLE_ROUND:filled $ORACLE_ROUNDS:filled')"
fi
# The publish mark is written BEFORE the write (marks.sh: "about to write a
# cost reply"), so the dropped reply carries a mark too: seven price marks,
# the re-ask of A's unproven round-7 claim, the first rider's (dropped after
# its mark) and the answered re-issue's, then round 8's price, re-ask and rider.
a_marks="$(count "$WORKDIR/sub1.out" "$PUBLISH_MARK")"
mark_iter_count() {   # $1 iteration -> how many publish marks on child A carry iter=$1
  grep -aF -- "$PUBLISH_MARK" "$WORKDIR/sub1.out" 2>/dev/null | grep -acE " iter=$1\$"
}
# each round that finds nothing improving re-asks A's unproven answer, and round 8 is priced after round 7: seven
# price replies, round 7's re-ask, the dropped rider, its re-issue, and round 8's price, re-ask and rider
if [ "$a_marks" = 13 ] && [ -n "$first_iter" ] && [ "$(mark_iter_count "$first_iter")" = 1 ] \
   && [ -n "$reissue_iter" ] && [ "$(mark_iter_count "$reissue_iter")" = 1 ]; then
  ok "child A's publish marks: 13 -- seven price replies, round 7's re-ask, the first rider's (iter=$first_iter, marked then DROPPED: the master read no reply for it), the answered re-issue's (iter=$reissue_iter), and round 8's price, re-ask and rider"
else
  bad "child A's publish marks: $a_marks (expected 13: seven price replies, round 7's re-ask, the dropped first rider's iter=$first_iter, the answered re-issue's iter=$reissue_iter, and round 8's price, re-ask and rider)"
fi

#--------------------------------------------------------------------------
# 3. THE RECOVERY SETTLED THE DEBT; fail_run is never reached.
#--------------------------------------------------------------------------
if cert_event_present "$CHILD_A" "$ORACLE_ROUND" certified_at_terminal; then
  ok "child A: certified_at_terminal at round $ORACLE_ROUND -- THE RE-ISSUE SETTLED THE DEBT"
else
  bad "child A: no certified_at_terminal at round $ORACLE_ROUND -- the dropped reply was never recovered"
fi
if cert_event_present "$CHILD_B" "$ORACLE_ROUND" certified_at_terminal; then
  ok "control child B: certified_at_terminal at round $ORACLE_ROUND, and zero rider_timeout records ($(timeout_count "$RMP_ERR" "$CHILD_B"))"
else
  bad "control child B: no certified_at_terminal at round $ORACLE_ROUND"
fi
if [ "$(timeout_count "$RMP_ERR" "$CHILD_B")" != 0 ]; then
  bad "control child B: $(timeout_count "$RMP_ERR" "$CHILD_B") rider_timeout record(s), expected 0"
fi
if [ "$(count "$RMP_ERR" "code=solver.rider_timeout_exhausted")" = 0 ] && [ "$(count "$RMP_ERR" "response=fail_run")" = 0 ]; then
  ok "NO fail_run: solver.rider_timeout_exhausted absent, no record says response=fail_run -- the budget never ran out"
else
  bad "a fail_run response or solver.rider_timeout_exhausted appears on a lane whose rider was answered"
fi
settle="$(grep -aoE 'event=terminal_settle[^"]*' "$RMP_ERR" 2>/dev/null | head -1)"
echo "      --- RECORDED: the settlement stamp ---"
echo "        ${settle:-<none>}"
if printf '%s' "$settle" | grep -qE "^event=terminal_settle; round=$ORACLE_ROUND; claims=5; certified_inline=0; skipped=5; certified_at_terminal=2; " \
   && printf '%s' "$settle" | grep -qF "residual=$CHILD_A@4,$CHILD_A@5,$CHILD_A@6"; then
  ok "settlement: terminal_settle at round $ORACLE_ROUND with claims=5, certified_at_terminal=2, residual $CHILD_A@4,5,6 -- pfe006-debt's own ledger, unchanged by the drop"
else
  bad "settlement: '$settle' (expected pfe006-debt's: round $ORACLE_ROUND, claims=5, skipped=5, certified_at_terminal=2, residual $CHILD_A@4,$CHILD_A@5,$CHILD_A@6)"
fi

#--------------------------------------------------------------------------
# 4. THE RUN CONVERGED, at the oracle.
#--------------------------------------------------------------------------
# both children's answers stay unproven after the re-ask, so the campaign's proof is withheld: it ends feasible, exit 10
if [ "$APP_EXIT" = "10" ]; then
  ok "app exit: 10 -- the run completed (feasible: its proof withheld)"
else
  bad "app exit: '$APP_EXIT' (expected 10)"
fi
status="$(jsonval status)"
# both children's answers stay unproven after the re-ask, so the campaign's proof is withheld: feasible, never optimal
if [ "$status" = "feasible" ]; then
  ok "envelope status: feasible"
else
  bad "envelope status: '$status' (expected feasible)"
fi
# THE BOUND BESIDE THE WORD: a campaign whose proof is withheld publishes a bestBound that is valid or none. When
# present it may not exceed the optimum (minimisation); when absent the envelope says so (absent=bestBound).
best_bound="$(jsonval bestBound)"
if [ -n "$best_bound" ] && [ "$best_bound" != "None" ]; then
  if python3 -c "
import sys
v = float('$best_bound'); sys.exit(0 if abs(v) < 1.0e30 and v <= float('$ORACLE_OBJECTIVE') + float('$TOLERANCE') else 1)" 2>/dev/null; then
    ok "envelope bestBound: $best_bound -- a valid bound, not above the ORACLE $ORACLE_OBJECTIVE (+$TOLERANCE)"
  else
    bad "envelope bestBound: '$best_bound' is above the ORACLE $ORACLE_OBJECTIVE (+$TOLERANCE), or is not a value in hand (|bound| >= 1e30) -- not a valid bound"
  fi
elif jsonval diagnostics | grep -qF 'absent=bestBound'; then
  ok "envelope bestBound: absent, and the envelope says so (absent=bestBound)"
else
  bad "envelope bestBound: absent, and no diagnostic says so (expected absent=bestBound)"
fi
errs="$(envelope_error_count)"
if [ "$errs" = "0" ]; then
  ok "envelope serviceErrors: 0 -- a recovered rider leaves no structured failure behind"
else
  bad "envelope serviceErrors: $errs (expected 0)"
fi
objective="$(jsonval objectiveValue)"
if [ -n "$objective" ] && python3 -c "
import sys
sys.exit(0 if abs(float('$objective') - float('$ORACLE_OBJECTIVE')) <= float('$TOLERANCE') else 1)" 2>/dev/null; then
  ok "envelope objective: $objective (ORACLE $ORACLE_OBJECTIVE +/-$TOLERANCE)"
else
  bad "envelope objective: '$objective' (ORACLE $ORACLE_OBJECTIVE +/-$TOLERANCE) -- a disagreement here is a FINDING"
fi
rounds="$(round_count)"
if [ "$rounds" = "$ORACLE_ROUNDS" ]; then
  ok "pricing rounds: $rounds (ORACLE $ORACLE_ROUNDS -- a rider re-issue is not a pricing round)"
else
  bad "pricing rounds: $rounds (ORACLE $ORACLE_ROUNDS)"
fi

#--------------------------------------------------------------------------
# 5. NO NEW STATE.
#--------------------------------------------------------------------------
rejected=0
for stream in "$WORKDIR"/*.err; do
  [ -f "$stream" ] || continue
  n=$(count "$stream" "state.command_rejected")
  rejected=$(( rejected + n ))
done
if [ "$rejected" = "0" ]; then
  ok "state machines: zero state.command_rejected records on any stream"
else
  bad "state machines: $rejected state.command_rejected record(s)"
fi

echo "----"
if [ "$FAIL" = 0 ]; then
  echo "ASSERT PASS  (pfe006-rider-drop) -- $PASS check(s)"
  exit 0
fi
echo "ASSERT FAIL  (pfe006-rider-drop) -- $FAIL failure(s), $PASS pass(es)"
exit 1
