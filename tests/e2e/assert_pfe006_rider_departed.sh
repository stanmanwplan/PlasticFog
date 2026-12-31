#!/usr/bin/env bash
#
# assert_pfe006_rider_departed.sh -- A PEER OBSERVED TO LEAVE.
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# Usage:
#   assert_pfe006_rider_departed.sh <workdir>
#
# WHAT THIS LANE IS FOR.
#
# docs/design/rider_timeouts.md s7: "a peer observed to leave, proving that
# peerState changes what the response DOES and does not change what the run
# CONCLUDES". Those are the two halves of the four-box table of s5.1, whose
# middle column varies and whose right column is the same four times.
#
# THE CONFIGURATION.
#
#   Pf_e006_rider_departed.problem.json  terminal_only + riderTimeout
#                                        {deadlineSeconds 5.0, retries 4,
#                                         onExhaustion fail_run}
#   PF_PRICING_FORCE_UNPROVEN=10058,10048        both children's claims ledgerable
#   PF_PRICING_FORCE_RIDER_STALL=10058:depart,10048:depart
#                                        BOTH children withhold their rider reply
#                                        and then LEAVE.
#
# WHY BOTH CHILDREN AND NOT ONE, and it is a limitation stated rather than
# hidden. The evidence seam's whole permitted surface (s6.2) is standard DCPS
# status, which yields COUNTS of peer endpoints and not identities -- the
# specification's builtin subscription data carries no content-filter
# expression, and a filter expression is the only thing that distinguishes this
# build's two children from one another. So the seam can say "every peer that
# has been here is gone" exactly, and it must answer `unknown` when only SOME
# peer left, because attributing that loss to a particular child would be
# manufacturing the certainty s5 exists to forbid. Departing both children is
# therefore what makes a DEPARTED observation available to this lane at all.
# Closing the attribution limit (service ids in a reader's USER_DATA) would be
# a matched-QoS change.
#
# THE RETRY BUDGET IS DELIBERATELY THE LARGEST OF THE THREE -- 4 retries, five
# attempts. "Stopped early" is only measurable against a budget larger than the
# number of attempts spent.
#
# WHAT IS ASSERTED AND WHAT IS ONLY RECORDED -- the pfe006-escalate precedent.
#
#   ASSERTED, because each is a THEOREM of the mechanism and holds whatever the
#   seam happened to see:
#     * the run ends in fail_run with the claim named, and the app exits 9;
#     * a failure record exists and carries the full s4 field set;
#     * peer_state is one of the FOUR values of s5 and nothing else;
#     * absence has exactly ONE spelling -- peer_state=unknown iff
#       evidence_source=none. THIS IS THE s6.1 NO-SEAM EQUIVALENCE AS A LANE
#       ASSERTION: a build with no seam produces the default-constructed
#       observation, which is that pair and only that pair, so a build with no
#       seam is indistinguishable from this one reporting `unknown`;
#     * NOTHING is certified and no terminal_settle stamp exists -- the right
#       column of the four-box table, which does not vary with peer_state.
#
#   RECORDED ONLY, because a departure's timing is a property of the schedule
#   and not of the mechanism, and asserting it would assert that a transport
#   notices a vanished peer inside five seconds:
#     * the observed peer_state and evidence_source;
#     * the peer counts behind them;
#     * how many attempts were actually spent, and whether the retries stopped
#       early.
#
# Exit status: 0 PASS, 1 FAIL.

set -uo pipefail

WORKDIR="${1:-}"
[ -n "$WORKDIR" ] && [ -d "$WORKDIR" ] || { echo "assert_pfe006_rider_departed.sh: workdir missing" >&2; exit 1; }

ORACLE_DEADLINE=5
ORACLE_RETRIES=4
ORACLE_WAIT=5
ORACLE_EXIT=9
ORACLE_CODE="solver.rider_timeout_exhausted"
MAX_ATTEMPTS=5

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

all_timeout_records() {
  grep -aoE 'event=rider_timeout; [^"]*' "$1" 2>/dev/null
}

timeout_records() {
  all_timeout_records "$1" | grep -aF "subproblem_service_id=$2;"
}

field_of() {
  printf '%s' "$1" | grep -aoE "(^|; )$2=[^;\"]*" | head -1 | sed -E "s/^(; )?$2=//"
}

readback_field() {
  field_of "$(readback_stamps "$1" | grep -aF "block=$2;" | head -1)" "$3"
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

echo "---- pfe006-rider-departed  A PEER OBSERVED TO LEAVE (deadline 5.0, retries 4; DEPART on $CHILD_A and $CHILD_B) ----"

#--------------------------------------------------------------------------
# 0. THE HOOKS.
#--------------------------------------------------------------------------
if [ "${PF_PRICING_FORCE_RIDER_STALL:-}" = "$CHILD_A:depart,$CHILD_B:depart" ]; then
  ok "hook: PF_PRICING_FORCE_RIDER_STALL=$CHILD_A:depart,$CHILD_B:depart -- both children withhold the rider reply and leave"
else
  bad "hook: PF_PRICING_FORCE_RIDER_STALL='${PF_PRICING_FORCE_RIDER_STALL:-<unset>}' (expected $CHILD_A:depart,$CHILD_B:depart)"
fi

if [ "${PF_PRICING_FORCE_UNPROVEN:-}" = "$CHILD_A,$CHILD_B" ]; then
  ok "hook: PF_PRICING_FORCE_UNPROVEN=$CHILD_A,$CHILD_B -- both children's claims are ledgerable at all"
else
  bad "hook: PF_PRICING_FORCE_UNPROVEN='${PF_PRICING_FORCE_UNPROVEN:-<unset>}' (expected $CHILD_A,$CHILD_B)"
fi

#--------------------------------------------------------------------------
# 1. THE READ-BACK CHECKPOINT, on the third set of values.
#--------------------------------------------------------------------------
echo "      --- RECORDED: every rider_policy_readback stamp ---"
readback_stamps "$RMP_ERR" | sed 's/^/        /'

rb_deadline="$(readback_field "$RMP_ERR" "$CHILD_A" deadline_seconds)"
rb_retries="$(readback_field "$RMP_ERR" "$CHILD_A" retries)"
rb_onexh="$(readback_field "$RMP_ERR" "$CHILD_A" on_exhaustion)"
rb_wait="$(readback_field "$RMP_ERR" "$CHILD_A" wait_seconds)"

if [ "$rb_deadline" = "$ORACLE_DEADLINE" ]; then
  ok "READ-BACK deadline_seconds: $rb_deadline (fixture 5.0)"
else
  bad "READ-BACK deadline_seconds: '$rb_deadline' (fixture 5.0) -- a CARRIAGE DEFECT and a FINDING"
fi

if [ "$rb_retries" = "$ORACLE_RETRIES" ]; then
  ok "READ-BACK retries: $rb_retries (fixture 4 -- the largest budget of the three, on purpose)"
else
  bad "READ-BACK retries: '$rb_retries' (fixture 4) -- a CARRIAGE DEFECT and a FINDING"
fi

if [ "$rb_onexh" = "fail_run" ]; then
  ok "READ-BACK on_exhaustion: $rb_onexh (fixture fail_run)"
else
  bad "READ-BACK on_exhaustion: '$rb_onexh' (fixture fail_run) -- a CARRIAGE DEFECT and a FINDING"
fi

if [ "$rb_wait" = "$ORACLE_WAIT" ]; then
  ok "wait_seconds: $rb_wait (ORACLE min(5, 600) = 5)"
else
  bad "wait_seconds: '$rb_wait' (ORACLE $ORACLE_WAIT)"
fi

#--------------------------------------------------------------------------
# 2. THE FAILURE RECORD EXISTS AND IS COMPLETE. A theorem: a rider that gets no
#    answer produces a record, whatever the seam saw.
#--------------------------------------------------------------------------
echo "      --- RECORDED: every rider_timeout record in the run ---"
all_timeout_records "$RMP_ERR" | sed 's/^/        /'

total="$(all_timeout_records "$RMP_ERR" | wc -l | tr -d ' ')"
if [ "$total" -ge 1 ]; then
  ok "failure records: $total present -- a rider that got no answer produced a record"
else
  bad "failure records: none, on a run in which no rider was answered"
fi

last_rec="$(all_timeout_records "$RMP_ERR" | tail -1)"
missing=""
for f in block subproblem_service_id round exchange_iteration claim_kind \
         deadline_seconds attempt retries elapsed_ms last_reply_seen \
         last_reply_round last_reply_iteration last_reply_age_ms \
         others_answered others_total peer_state evidence_source response; do
  printf '%s' "$last_rec" | grep -qF "$f=" || missing="$missing $f"
done
if [ -z "$missing" ]; then
  ok "failure record: carries every s4 field"
else
  bad "failure record: MISSING s4 field(s):$missing"
fi

if printf '%s' "$last_rec" | grep -qiE 'datawriter|datareader|dcps|opendds|inforepo|rtps|publication_matched|subscription_matched|liveliness'; then
  bad "failure record: names a transport API -- s4 requires a transport-NEUTRAL record"
else
  ok "failure record: no transport API name anywhere in it -- the record is transport-neutral"
fi

#--------------------------------------------------------------------------
# 3. THE VOCABULARY, AND THE NO-SEAM EQUIVALENCE (s6.1) AS A LANE ASSERTION.
#--------------------------------------------------------------------------
vocab_bad=0
spelling_bad=0
while IFS= read -r rec; do
  [ -n "$rec" ] || continue
  ps="$(field_of "$rec" peer_state)"
  es="$(field_of "$rec" evidence_source)"
  case "$ps" in
    asserting|process_alive|departed|unknown) ;;
    *) vocab_bad=$((vocab_bad + 1)) ;;
  esac
  # ONE SPELLING OF ABSENCE: unknown if and only if none.
  if [ "$ps" = "unknown" ] && [ "$es" != "none" ]; then spelling_bad=$((spelling_bad + 1)); fi
  if [ "$ps" != "unknown" ] && [ "$es" = "none" ]; then spelling_bad=$((spelling_bad + 1)); fi
done < <(all_timeout_records "$RMP_ERR")

if [ "$vocab_bad" = "0" ]; then
  ok "peer vocabulary: every record's peer_state is inside the four values of s5"
else
  bad "peer vocabulary: $vocab_bad record(s) carry a peer_state outside the s5 vocabulary"
fi

if [ "$spelling_bad" = "0" ]; then
  ok "NO-SEAM EQUIVALENCE (s6.1): absence has exactly ONE spelling -- peer_state=unknown IFF evidence_source=none, so a build with no seam is indistinguishable from this one reporting unknown"
else
  bad "NO-SEAM EQUIVALENCE VIOLATED: $spelling_bad record(s) spell absence a second way"
fi

echo "      --- RECORDED: what the seam actually observed (schedule-dependent) ---"
while IFS= read -r rec; do
  [ -n "$rec" ] || continue
  printf '        child=%s attempt=%s peer_state=%s evidence_source=%s peers_present=%s peers_ever_present=%s response=%s\n' \
    "$(field_of "$rec" subproblem_service_id)" "$(field_of "$rec" attempt)" \
    "$(field_of "$rec" peer_state)" "$(field_of "$rec" evidence_source)" \
    "$(field_of "$rec" peers_present)" "$(field_of "$rec" peers_ever_present)" \
    "$(field_of "$rec" response)"
done < <(all_timeout_records "$RMP_ERR")

# WHAT A DEPARTURE DOES. A record that says departed is not retried (the response is fail_run or unsettled), and it is
# that child's last attempt: no rider is issued again to a peer observed to leave.
departed_retried=0
departed_not_last=0
departed_seen=0
for child in "$CHILD_A" "$CHILD_B"; do
  last_attempt="$(timeout_records "$RMP_ERR" "$child" | while IFS= read -r rec; do field_of "$rec" attempt; done | sort -n | tail -1)"
  while IFS= read -r rec; do
    [ -n "$rec" ] || continue
    [ "$(field_of "$rec" peer_state)" = departed ] || continue
    departed_seen=$((departed_seen + 1))
    [ "$(field_of "$rec" response)" = retried ] && departed_retried=$((departed_retried + 1))
    [ "$(field_of "$rec" attempt)" = "$last_attempt" ] || departed_not_last=$((departed_not_last + 1))
  done < <(timeout_records "$RMP_ERR" "$child")
done
# the lane exists to see a peer leave: a run whose seam saw no departure exercised none of the above
if [ "$departed_seen" -gt 0 ]; then
  ok "a departure was seen: $departed_seen rider_timeout record(s) say peer_state=departed"
else
  bad "no rider_timeout record says peer_state=departed: the run saw no peer leave, so it showed nothing of what a departure does"
fi
if [ "$departed_retried" = 0 ] && [ "$departed_not_last" = 0 ]; then
  ok "a departure changes the response: no departed record is retried, and each is its child's last attempt"
else
  bad "a departure did not change the response: $departed_retried departed record(s) retried, $departed_not_last followed by another attempt"
fi

a_attempts="$(timeout_records "$RMP_ERR" "$CHILD_A" | wc -l | tr -d ' ')"
b_attempts="$(timeout_records "$RMP_ERR" "$CHILD_B" | wc -l | tr -d ' ')"
echo "        attempts spent: child $CHILD_A = $a_attempts, child $CHILD_B = $b_attempts (budget $MAX_ATTEMPTS each)"
if [ "$a_attempts" -lt "$MAX_ATTEMPTS" ] || [ "$b_attempts" -lt "$MAX_ATTEMPTS" ]; then
  echo "        RECORDED: at least one child STOPPED EARLY -- the seam changed what the response DID"
else
  echo "        RECORDED: the full budget was spent -- the seam did not observe a departure inside the deadline"
fi

#--------------------------------------------------------------------------
# 4. AND IT CHANGED NOTHING ABOUT WHAT THE RUN CONCLUDES. This is the right
#    column of the four-box table: identical in all four rows.
#--------------------------------------------------------------------------
if [ "$APP_EXIT" = "$ORACLE_EXIT" ]; then
  ok "app exit: $APP_EXIT (ORACLE 9 = exit_ServiceFailure) -- fail_run, whatever the seam saw"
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

if envelope_errors "$RESULTS" | grep -qF "claim=unsettled"; then
  ok "envelope: claim=unsettled -- a departed peer is 'observed to leave', NOT 'the claim held'"
else
  bad "envelope: the error does not state claim=unsettled"
fi

status="$(envelope_status "$RESULTS")"
if [ "$status" = "error" ]; then
  ok "envelope status: error"
else
  bad "envelope status: '$status' (expected error)"
fi

if ! grep -aqF 'event=terminal_settle' "$RMP_ERR"; then
  ok "FAIL-LOUD: NO terminal_settle stamp -- no box of the four-box table settles anything"
else
  bad "FAIL-LOUD VIOLATED: a terminal_settle stamp exists on a run whose riders never answered"
fi

settled=0
for child in "$CHILD_A" "$CHILD_B"; do
  for ev in certified_at_terminal certified_inline; do
    if cert_event_present "$RMP_ERR" "$child" "$ev"; then
      bad "FAIL-LOUD VIOLATED: child $child shows $ev on a run whose rider never answered"
      settled=$((settled + 1))
    fi
  done
done
if [ "$settled" = "0" ]; then
  ok "FAIL-LOUD: NEITHER child's claim is certified by anything -- a departure changes the response and not the conclusion"
fi

echo "----"
if [ "$FAIL" = 0 ]; then
  echo "ASSERT PASS  (pfe006-rider-departed) -- $PASS check(s)"
  exit 0
fi
echo "ASSERT FAIL  (pfe006-rider-departed) -- $FAIL failure(s), $PASS pass(es)"
exit 1
