#!/usr/bin/env bash
#
# assert_pfe006_rider_fail.sh -- the RIDER THAT NEVER COMES BACK.
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# Usage:
#   assert_pfe006_rider_fail.sh <workdir>
#
# WHAT THIS LANE IS FOR.
#
# docs/design/rider_timeouts.md s7 describes this lane as "a rider that never
# returns, the deadline expiring, the retries spent, and the run failing loudly
# with the claim NAMED"; this is the lane that turns the behaviour into a
# measurement.
#
# THE CONFIGURATION, and every part of it is load-bearing.
#
#   Pf_e006_rider_fail.problem.json   terminal_only + riderTimeout
#                                     {deadlineSeconds 5.0, retries 2,
#                                      onExhaustion fail_run} on BOTH children
#   PF_PRICING_FORCE_UNPROVEN=10058,10048
#                                     both children unproven, so their emptiness
#                                     claims are LEDGERED at all -- highs answers
#                                     caps().proofStatuses TRUE and without this
#                                     no claim would ever reach a rider
#                                     (tests/fixtures/pfe006/README.md s6.2)
#   PF_PRICING_FORCE_RIDER_STALL=10058
#                                     child A withholds EVERY certify-rider
#                                     reply, for the whole run. Child B is the
#                                     CONTROL: same document, same deadline, not
#                                     named by the hook, and its rider must
#                                     answer and settle normally. Without that
#                                     half the lane would be satisfied by a
#                                     detector wired to time out always.
#
# THE EXACT ORACLES, each a theorem of the mechanism rather than a number read
# off a previous run.
#
#   deadline 5, retries 2  READ BACK from the document: the
#                          rider_policy_readback stamp is pfReadCertPolicies()
#                          EXECUTED against a rider-carrying document. A
#                          disagreement here is a CARRIAGE defect rather than a
#                          detector defect, and a FAULT either way.
#   wait 5 seconds         min(deadlineSeconds, PF_SUBPROB_REPLY_TIMEOUT_SECONDS)
#                          = min(5, 600) = 5, the composition of
#                          rider_timeouts.md s9.
#   3 attempts             retries = 2 is the first issue plus two re-issues.
#                          attempt is 0-based, so the record's attempt values are
#                          exactly 0, 1, 2 and "attempt == retries" is the last.
#   2 re-issues            one per retry, each at a DISTINCT iterCount, which is
#                          what makes a rider retry a new question instead of a
#                          re-ask the child's monotonic stale-price guard drops.
#   response retried,retried,fail_run
#                          the three records' response field, in order.
#   app exit 9             exit_ServiceFailure. The framework knows what went
#                          wrong and said so; exit 3 (results timeout) would mean
#                          it did not.
#   NO terminal_settle     THE FAIL-LOUD RULE, MEASURED. The settlement stamp
#                          fires only for a round every one of whose claims is
#                          proven-or-certified. A timed-out claim is neither, so
#                          the stamp cannot fire -- and if it ever did, this build
#                          would have laundered an absence of evidence into
#                          evidence.
#   NO certified_at_terminal for 10058
#                          the same rule at the CLAIM rather than at the round.
#
# Exit status: 0 PASS, 1 FAIL.

set -uo pipefail

WORKDIR="${1:-}"
[ -n "$WORKDIR" ] && [ -d "$WORKDIR" ] || { echo "assert_pfe006_rider_fail.sh: workdir missing" >&2; exit 1; }

ORACLE_DEADLINE=5
ORACLE_RETRIES=2
ORACLE_WAIT=5
ORACLE_ATTEMPTS=3
ORACLE_REISSUES=2
ORACLE_EXIT=9
ORACLE_CODE="solver.rider_timeout_exhausted"

CHILD_A=10058
CHILD_B=10048

PASS=0
FAIL=0
ok()  { echo "PASS  $*"; PASS=$((PASS + 1)); }
bad() { echo "FAIL  $*"; FAIL=$((FAIL + 1)); }

RESULTS="$WORKDIR/app/results.json"
APP_EXIT="$(cat "$WORKDIR/app_exit_code" 2>/dev/null)"
RMP_ERR="$WORKDIR/rmp.err"

#--------------------------------------------------------------------------
# Readers. The evidence is the PF_LOG context text on the master's stderr,
# which is where the engine evidence goes too, for the same reason: every
# harness lane parses stdout and several assert on exact line counts, so a
# stamp printed there would be a behaviour change dressed as observability.
#
# The records carry no quote character, so the JSON envelope around them can
# be cut with a plain non-quote run.
#--------------------------------------------------------------------------
readback_stamps() {
  grep -aoE 'block=[0-9]+; round=[0-9]+; event=rider_policy_readback[^"]*' "$1" 2>/dev/null
}

timeout_records() {
  grep -aoE 'event=rider_timeout; [^"]*' "$1" 2>/dev/null | grep -aF "subproblem_service_id=$2;"
}

# One "name=value" out of one record line, guarded on the separator so that
# round= never matches inside last_reply_round=.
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

envelope_errors() {
  python3 - "$1" <<'PYEOF' 2>/dev/null
import json, sys
try:
    doc = json.load(open(sys.argv[1]))
except Exception:
    sys.exit(0)
for e in (doc.get("overall") or {}).get("serviceErrors") or []:
    print("code=%s scope=%s detail=%s" % (e.get("code"), e.get("scope"), e.get("detail")))
PYEOF
}

envelope_status() {
  python3 - "$1" <<'PYEOF' 2>/dev/null
import json, sys
try:
    doc = json.load(open(sys.argv[1]))
except Exception:
    sys.exit(0)
print((doc.get("overall") or {}).get("status", ""))
PYEOF
}

echo "---- pfe006-rider-fail  THE RIDER THAT NEVER COMES BACK (deadline 5.0, retries 2, fail_run; STALL on $CHILD_A) ----"

#--------------------------------------------------------------------------
# 0. THE HOOKS ARE THE ONES THIS LANE CLAIMS. Evidence from a run whose
#    environment the lane did not check is evidence about an unknown run.
#--------------------------------------------------------------------------
if [ "${PF_PRICING_FORCE_RIDER_STALL:-}" = "$CHILD_A" ]; then
  ok "hook: PF_PRICING_FORCE_RIDER_STALL=$CHILD_A -- child A withholds every rider reply; child B is the control"
else
  bad "hook: PF_PRICING_FORCE_RIDER_STALL='${PF_PRICING_FORCE_RIDER_STALL:-<unset>}' (expected $CHILD_A)"
fi

if [ "${PF_PRICING_FORCE_UNPROVEN:-}" = "$CHILD_A,$CHILD_B" ]; then
  ok "hook: PF_PRICING_FORCE_UNPROVEN=$CHILD_A,$CHILD_B -- both children's claims are ledgerable at all"
else
  bad "hook: PF_PRICING_FORCE_UNPROVEN='${PF_PRICING_FORCE_UNPROVEN:-<unset>}' (expected $CHILD_A,$CHILD_B)"
fi

#--------------------------------------------------------------------------
# 1. THE READ-BACK CHECKPOINT.
#--------------------------------------------------------------------------
echo "      --- RECORDED: every rider_policy_readback stamp ---"
readback_stamps "$RMP_ERR" | sed 's/^/        /'

rb_deadline="$(readback_field "$RMP_ERR" "$CHILD_A" deadline_seconds)"
rb_retries="$(readback_field "$RMP_ERR" "$CHILD_A" retries)"
rb_onexh="$(readback_field "$RMP_ERR" "$CHILD_A" on_exhaustion)"
rb_wait="$(readback_field "$RMP_ERR" "$CHILD_A" wait_seconds)"

if [ "$rb_deadline" = "$ORACLE_DEADLINE" ]; then
  ok "READ-BACK deadline_seconds: $rb_deadline (fixture 5.0) -- the reader returns what the document wrote"
else
  bad "READ-BACK deadline_seconds: '$rb_deadline' (fixture 5.0) -- a CARRIAGE DEFECT and a FINDING"
fi

if [ "$rb_retries" = "$ORACLE_RETRIES" ]; then
  ok "READ-BACK retries: $rb_retries (fixture 2)"
else
  bad "READ-BACK retries: '$rb_retries' (fixture 2) -- a CARRIAGE DEFECT and a FINDING"
fi

if [ "$rb_onexh" = "fail_run" ]; then
  ok "READ-BACK on_exhaustion: $rb_onexh (fixture fail_run)"
else
  bad "READ-BACK on_exhaustion: '$rb_onexh' (fixture fail_run) -- a CARRIAGE DEFECT and a FINDING"
fi

#--------------------------------------------------------------------------
# 2. THE DEADLINE COMPOSITION, min(deadlineSeconds, replyTimeout).
#--------------------------------------------------------------------------
if [ "$rb_wait" = "$ORACLE_WAIT" ]; then
  ok "wait_seconds: $rb_wait (ORACLE min(5, 600) = 5) -- the composition s9 left for FR3 to state"
else
  bad "wait_seconds: '$rb_wait' (ORACLE $ORACLE_WAIT) -- a disagreement here is a FINDING"
fi

#--------------------------------------------------------------------------
# 3. THE DETECTOR AND THE RETRY LOOP.
#--------------------------------------------------------------------------
echo "      --- RECORDED: every rider_timeout record for child A ---"
timeout_records "$RMP_ERR" "$CHILD_A" | sed 's/^/        /'

attempts="$(timeout_count "$RMP_ERR" "$CHILD_A")"
if [ "$attempts" = "$ORACLE_ATTEMPTS" ]; then
  ok "attempts on child A: $attempts (ORACLE 3 = the first issue plus retries 2)"
else
  bad "attempts on child A: $attempts (ORACLE $ORACLE_ATTEMPTS) -- a disagreement here is a FINDING"
fi

seq="$(timeout_field_sequence "$RMP_ERR" "$CHILD_A" attempt)"
if [ "$seq" = "0 1 2" ]; then
  ok "attempt numbering: '$seq' (ORACLE '0 1 2' -- 0-based, so attempt == retries is the last)"
else
  bad "attempt numbering: '$seq' (ORACLE '0 1 2')"
fi

resp="$(timeout_field_sequence "$RMP_ERR" "$CHILD_A" response)"
if [ "$resp" = "retried retried fail_run" ]; then
  ok "response sequence: '$resp' (ORACLE 'retried retried fail_run')"
else
  bad "response sequence: '$resp' (ORACLE 'retried retried fail_run')"
fi

reissues="$(reissue_count "$RMP_ERR")"
if [ "$reissues" = "$ORACLE_REISSUES" ]; then
  ok "rider re-issues: $reissues (ORACLE 2 -- one per retry)"
else
  bad "rider re-issues: $reissues (ORACLE $ORACLE_REISSUES)"
fi

iters="$(reissue_iterations "$RMP_ERR")"
distinct="$(printf '%s\n' $iters | sort -u | wc -l | tr -d ' ')"
if [ -n "$iters" ] && [ "$distinct" = "$ORACLE_REISSUES" ]; then
  ok "re-issue iterations: '$iters' -- $distinct DISTINCT exchanges, not a re-ask at one iterCount"
else
  bad "re-issue iterations: '$iters' -- $distinct distinct, expected $ORACLE_REISSUES"
fi

#--------------------------------------------------------------------------
# 4. THE FAILURE RECORD (rider_timeouts.md s4), field by field.
#--------------------------------------------------------------------------
last_rec="$(timeout_records "$RMP_ERR" "$CHILD_A" | tail -1)"
missing=""
for f in block subproblem_service_id round exchange_iteration claim_kind \
         deadline_seconds attempt retries elapsed_ms last_reply_seen \
         last_reply_round last_reply_iteration last_reply_age_ms \
         others_answered others_total peer_state evidence_source response; do
  printf '%s' "$last_rec" | grep -qF "$f=" || missing="$missing $f"
done
if [ -z "$missing" ]; then
  ok "failure record: carries every s4 field (Tier-0 exact facts, then peer_state and its provenance)"
else
  bad "failure record: MISSING s4 field(s):$missing"
fi

ck="$(field_of "$last_rec" claim_kind)"
if [ "$ck" = "terminal_skip" ]; then
  ok "claim_kind: $ck -- the debt this rider was issued to settle was a terminal_only skip"
else
  bad "claim_kind: '$ck' (expected terminal_skip)"
fi

oa="$(field_of "$last_rec" others_answered)"
ot="$(field_of "$last_rec" others_total)"
if [ "$oa" = "1" ] && [ "$ot" = "1" ]; then
  ok "others_answered: $oa/$ot -- the round's OTHER child answered, so this is one silent peer and not a dead round"
else
  bad "others_answered: '$oa'/'$ot' (ORACLE 1/1)"
fi

if printf '%s' "$last_rec" | grep -qiE 'datawriter|datareader|dcps|opendds|inforepo|rtps|publication_matched|subscription_matched|liveliness'; then
  bad "failure record: names a transport API -- s4 requires a transport-NEUTRAL record"
else
  ok "failure record: no transport API name anywhere in it -- the record is transport-neutral"
fi

ps="$(field_of "$last_rec" peer_state)"
case "$ps" in
  asserting|process_alive|departed|unknown)
    ok "peer_state: $ps -- inside the four-value neutral vocabulary of s5" ;;
  *)
    bad "peer_state: '$ps' -- OUTSIDE the four-value vocabulary of s5" ;;
esac

es="$(field_of "$last_rec" evidence_source)"
if [ "$ps" = "unknown" ] && [ "$es" = "none" ]; then
  ok "absence has ONE spelling: peer_state=unknown with evidence_source=none"
elif [ "$ps" != "unknown" ] && [ "$es" != "none" ]; then
  ok "provenance: peer_state=$ps is stated with evidence_source=$es -- 'a peerState with no stated provenance is an opinion'"
else
  bad "provenance: peer_state=$ps with evidence_source=$es -- a specific state must name a source, and 'none' must yield unknown"
fi

#--------------------------------------------------------------------------
# 5. THE fail_run RESPONSE: a NAMED error, and a nonzero exit.
#--------------------------------------------------------------------------
if [ "$APP_EXIT" = "$ORACLE_EXIT" ]; then
  ok "app exit: $APP_EXIT (ORACLE 9 = exit_ServiceFailure -- the framework knows what went wrong and said so)"
else
  bad "app exit: '$APP_EXIT' (ORACLE $ORACLE_EXIT)"
fi

echo "      --- RECORDED: every serviceError in the envelope ---"
envelope_errors "$RESULTS" | sed 's/^/        /'

if envelope_errors "$RESULTS" | grep -qF "$ORACLE_CODE"; then
  ok "envelope: carries the NAMED error $ORACLE_CODE"
else
  bad "envelope: does not carry $ORACLE_CODE"
fi

if envelope_errors "$RESULTS" | grep -qF "subproblem:$CHILD_A"; then
  ok "envelope: the error NAMES the child -- scope subproblem:$CHILD_A"
else
  bad "envelope: the error does not name subproblem:$CHILD_A"
fi

if envelope_errors "$RESULTS" | grep -qE 'block=[0-9]+' && envelope_errors "$RESULTS" | grep -qE 'round=[0-9]+'; then
  ok "envelope: the error NAMES the block and the round -- a loud failure that says what went unproven"
else
  bad "envelope: the error does not name both the block and the round"
fi

if envelope_errors "$RESULTS" | grep -qF "claim=unsettled"; then
  ok "envelope: the error says claim=unsettled -- it concludes NOTHING about the emptiness claim"
else
  bad "envelope: the error does not state claim=unsettled"
fi

status="$(envelope_status "$RESULTS")"
if [ "$status" = "error" ]; then
  ok "envelope status: error"
else
  bad "envelope status: '$status' (expected error)"
fi

#--------------------------------------------------------------------------
# 6. THE FAIL-LOUD RULE, MEASURED. s3.1: no option of onExhaustion may treat a
#    timeout as a certification. These are what that means at the round and at
#    the claim.
#--------------------------------------------------------------------------
if ! grep -aqF 'event=terminal_settle' "$RMP_ERR"; then
  ok "FAIL-LOUD: NO terminal_settle stamp -- a round holding a timed-out claim cannot be a settled terminal"
else
  bad "FAIL-LOUD VIOLATED: a terminal_settle stamp exists on a run whose rider timed out"
fi

if ! cert_event_present "$RMP_ERR" "$CHILD_A" certified_at_terminal; then
  ok "FAIL-LOUD: child A's claim is NOT certified_at_terminal -- silence settled nothing"
else
  bad "FAIL-LOUD VIOLATED: child A's timed-out claim was certified_at_terminal"
fi

if ! cert_event_present "$RMP_ERR" "$CHILD_A" certified_inline; then
  ok "FAIL-LOUD: child A's claim is NOT certified_inline either -- terminal_only certifies nothing inline"
else
  bad "child A shows certified_inline on a terminal_only document"
fi

#--------------------------------------------------------------------------
# 7. THE CONTROL. Child B is not named by the hook and must behave exactly as
#    it does on pfe006-debt: one rider, no re-issue, settled at the terminal.
#--------------------------------------------------------------------------
if [ "$(timeout_count "$RMP_ERR" "$CHILD_B")" = "0" ]; then
  ok "control child B: ZERO rider_timeout records -- the detector fires for the stalled child and no other"
else
  bad "control child B: $(timeout_count "$RMP_ERR" "$CHILD_B") rider_timeout record(s), expected 0"
fi

if cert_event_present "$RMP_ERR" "$CHILD_B" certified_at_terminal; then
  ok "control child B: certified_at_terminal -- its rider answered inside the SAME 5-second deadline"
else
  bad "control child B: no certified_at_terminal -- the deadline may simply be too short for anyone"
fi

#--------------------------------------------------------------------------
# 8. NO NEW STATE AND NO NEW EVENT. A rider re-issue is an ordinary
#    reduced-costs cycle and the frozen 76-row CSV gains nothing.
#--------------------------------------------------------------------------
rejected=0
for stream in "$WORKDIR"/*.err; do
  [ -f "$stream" ] || continue
  n=$(grep -acF 'state.command_rejected' "$stream" 2>/dev/null); [ -n "$n" ] || n=0
  rejected=$(( rejected + n ))
done
if [ "$rejected" = "0" ]; then
  ok "state machines: zero state.command_rejected records on any stream -- a re-issued rider is an ORDINARY cycle"
else
  bad "state machines: $rejected state.command_rejected record(s)"
fi

echo "----"
if [ "$FAIL" = 0 ]; then
  echo "ASSERT PASS  (pfe006-rider-fail) -- $PASS check(s)"
  exit 0
fi
echo "ASSERT FAIL  (pfe006-rider-fail) -- $FAIL failure(s), $PASS pass(es)"
exit 1
