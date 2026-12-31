#!/usr/bin/env bash
#
# assert_pfe006_rider_unsettled.sh -- THE TERMINAL CLAIM NOBODY ANSWERED.
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# Usage:
#   assert_pfe006_rider_unsettled.sh <workdir>
#
# WHAT THIS LANE IS FOR.
#
# A document that carries a certification policy and NO `riderTimeout` block
# takes the ABSENT semantics: one reply deadline, no record, no retry. Without
# a floor, that single deadline expiring on the TERMINAL round's rider would
# end the run
#
#     app_exit_code 0 ; status optimal ; proofStatus proved ; serviceErrors []
#
# The claim would be UNPROVEN and UNCERTIFIED, the settlement stamp correctly would not
# fire -- and the run would converge and report a proved optimum anyway. Nothing in
# the envelope named the claim, the child or the round. speculative_farming.md
# s5.3 says "NO RUN CONVERGES ON AN UNPROVEN, UNCERTIFIED CLAIM".
#
# The floor is STRUCTURAL and it is not a policy: a candidate-terminal round
# holding any claim whose rider reply is never READ ends the run, with the claim
# named, under `solver.terminal_claim_unsettled`. It is not configurable, it is
# not gated on a document block, and it is not gated on whether a settlement
# stamp has already been emitted.
#
# WHY THE TWO ERROR CODES ARE NOT FOLDED, asserted here by naming this one and
# only this one. `solver.rider_timeout_exhausted` means THE POLICY YOU WROTE
# FIRED: the document asked for `fail_run` and its retry budget is spent.
# `solver.terminal_claim_unsettled` means THE INVARIANT FIRED, on a document that
# asked for nothing. Folding them would erase the difference between a configured
# response and a structural floor.
#
# THE CONFIGURATION, and every part of it is load-bearing.
#
#   Pf_e006_debt.problem.json     UNCHANGED, and that IS the lane: terminal_only
#                                 on both children and NO riderTimeout block
#                                 anywhere. The absent semantics are the subject.
#   PF_PRICING_FORCE_UNPROVEN=10058,10048
#                                 both children unproven, so their emptiness
#                                 claims are ledgered at all (highs answers
#                                 caps().proofStatuses TRUE --
#                                 tests/fixtures/pfe006/README.md s6.2).
#   PF_PRICING_FORCE_RIDER_STALL=10058
#                                 child A withholds every certify-rider reply.
#                                 Child B is the CONTROL: not named by the hook,
#                                 same document, its rider answers and settles at
#                                 the same terminal round. Without that half the
#                                 lane would be satisfied by a build that failed
#                                 every run.
#   PF_SUBPROB_REPLY_TIMEOUT_SECONDS=20
#                                 the ONE wait the absent semantics take. It is
#                                 the deployment ceiling and not a document
#                                 value: with no riderTimeout block there is no
#                                 deadline to compose it with, so wait =
#                                 replyTimeout, exactly as pfRiderWait()'s first
#                                 return says. 20 rather than the 600 default so
#                                 the lane costs one wait instead of ten minutes.
#
# THE ORACLES, each a theorem of the mechanism rather than a number read off a
# previous run.
#
#   R DERIVED                     the terminal round is READ OFF the run, from
#                                 the rider_publish line of the named child.
#                                 Pinning it would make this a schedule test.
#   ONE wait, NO retry, NO record no riderTimeout block means riderRetryBudget 0,
#                                 the loop body runs once, and the rider_timeout failure
#                                 record is gated on hasRiderTimeout.
#   exit 9                        exit_ServiceFailure, from the standing rule
#                                 that a non-empty serviceErrors[] forces the
#                                 envelope to Error.
#   cause=timeout                 the slot is retired by its own deadline, which
#                                 is the one cause of the six this lane produces.
#   NO terminal_settle            a claim nobody answered is not settled, so no
#                                 round of this run is a settled terminal.
#
# Exit status: 0 PASS, 1 FAIL.

set -uo pipefail

WORKDIR="${1:-}"
[ -n "$WORKDIR" ] && [ -d "$WORKDIR" ] || { echo "assert_pfe006_rider_unsettled.sh: workdir missing" >&2; exit 1; }

ORACLE_EXIT=9
ORACLE_CODE="solver.terminal_claim_unsettled"
ORACLE_CAUSE="timeout"

CHILD_A=10058      # the stalled child
CHILD_B=10048      # the control

PASS=0
FAIL=0
ok()  { echo "PASS  $*"; PASS=$((PASS + 1)); }
bad() { echo "FAIL  $*"; FAIL=$((FAIL + 1)); }

RESULTS="$WORKDIR/app/results.json"
# the results document's proof word, where the document keeps it (top level; none|unproven|proven|proven_under_contract)
. "$(dirname "${BASH_SOURCE[0]}")/proof_word.sh"
APP_EXIT="$(cat "$WORKDIR/app_exit_code" 2>/dev/null)"
RMP_ERR="$WORKDIR/rmp.err"
#--------------------------------------------------------------------------
# Readers. The evidence is the PF_LOG context text on the master's stderr,
# which is where every pfe006 assert reads it from and for this reason:
# several harness lanes assert on exact stdout line counts, so a stamp printed
# there would be a behaviour change dressed as observability.
#--------------------------------------------------------------------------
cert_events() {
  grep -aoE 'block=[0-9]+; round=[0-9]+; event=[a-z_]+[^"]*' "$RMP_ERR" 2>/dev/null
}

cert_rounds_for() {   # $1 service id, $2 event -> rounds ascending
  cert_events | grep -aE "^block=$1; round=[0-9]+; event=$2([^a-z_]|$)" \
    | sed -E 's/^block=[0-9]+; round=([0-9]+);.*/\1/' | sort -n | uniq
}

rider_publish_rounds_for() {   # $1 service id
  grep -aoE 'phase=rider_publish; round=[0-9]+; block=[0-9]+; subproblem_service_id=[0-9]+; iteration=[0-9]+; outcome=sent' "$RMP_ERR" 2>/dev/null \
    | grep -aF "subproblem_service_id=$1;" \
    | sed -E 's/^phase=rider_publish; round=([0-9]+);.*/\1/' | sort -n | uniq
}

rider_reply_rounds_for() {   # $1 service id, $2 outcome
  grep -aoE 'phase=rider_reply; round=[0-9]+; block=[0-9]+; subproblem_service_id=[0-9]+; iteration=[0-9]+; outcome=[a-z_]+' "$RMP_ERR" 2>/dev/null \
    | grep -aF "subproblem_service_id=$1;" | grep -aE "outcome=$2\$" \
    | sed -E 's/^phase=rider_reply; round=([0-9]+);.*/\1/' | sort -n | uniq
}

unsettled_records() {
  grep -aoE 'event=terminal_unsettled[^"]*' "$RMP_ERR" 2>/dev/null
}

settle_stamps() {
  grep -aoE 'event=terminal_settle[^"]*' "$RMP_ERR" 2>/dev/null
}

field_of() {
  printf '%s' "$1" | grep -aoE "(^|; )$2=[^;\"]*" | head -1 | sed -E "s/^(; )?$2=//"
}

envelope_errors() {
  python3 - "$RESULTS" <<'PYEOF' 2>/dev/null
import json, sys
try:
    doc = json.load(open(sys.argv[1]))
except Exception:
    sys.exit(0)
for e in (doc.get("overall") or {}).get("serviceErrors") or []:
    print("code=%s scope=%s detail=%s" % (e.get("code"), e.get("scope"), e.get("detail")))
PYEOF
}

envelope_field() {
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

no_rejected_commands() {
  local rejected=0 stream n
  for stream in "$WORKDIR"/*.err; do
    [ -f "$stream" ] || continue
    n=$(grep -acF 'state.command_rejected' "$stream" 2>/dev/null); [ -n "$n" ] || n=0
    rejected=$(( rejected + n ))
  done
  if [ "$rejected" = "0" ]; then
    ok "state machines: zero state.command_rejected records on any stream -- every rider is an ORDINARY reduced-costs cycle"
  else
    bad "state machines: $rejected state.command_rejected record(s)"
  fi
}

echo "---- pfe006-rider-unsettled  A TERMINAL CLAIM NOBODY ANSWERED, ON A DOCUMENT WITH NO riderTimeout (TI-D R1) ----"

#--------------------------------------------------------------------------
# 0. THE HOOKS ARE THE ONES THIS LANE CLAIMS.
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
# 1. THE DOCUMENT CARRIES NO riderTimeout. Asserted from the fixture, because
#    the ABSENT semantics are the whole subject and a document that quietly
#    grew a block would make this lane test the riderTimeout path instead.
#--------------------------------------------------------------------------
DOC="$WORKDIR/app/Pf_e006_debt.problem.json"
if [ -f "$DOC" ]; then
  if ! grep -qF 'riderTimeout' "$DOC"; then
    ok "document: NO riderTimeout block anywhere -- the ABSENT semantics, which is what this lane is about"
  else
    bad "document: carries a riderTimeout block -- this lane measures the ABSENT semantics"
  fi
  if grep -qF 'terminal_only' "$DOC"; then
    ok "document: terminal_only certification, so every emptiness claim defers to the interception"
  else
    bad "document: no terminal_only certification policy"
  fi
else
  bad "document: could not find the staged definition at $DOC"
fi

#--------------------------------------------------------------------------
# 2. THE STALL FIRED, on child A and on the RIDER only.
#--------------------------------------------------------------------------
stalls="$(grep -acE "subproblem_service_id=$CHILD_A;.*hook=PF_PRICING_FORCE_RIDER_STALL" "$WORKDIR"/sub*.err 2>/dev/null | awk -F: '{s+=$NF} END {print s+0}')"
if [ "${stalls:-0}" -ge 1 ]; then
  ok "the stall FIRED: $stalls hook=PF_PRICING_FORCE_RIDER_STALL record(s) for child A"
else
  bad "the stall did NOT fire for child A -- there is no silence to observe"
fi

#--------------------------------------------------------------------------
# 3. R, DERIVED. The terminal round is the round child A's rider went out on.
#--------------------------------------------------------------------------
echo "      --- RECORDED: every certification event ---"
cert_events | sed 's/^/        /'
echo "      --- RECORDED: every terminal_unsettled record ---"
unsettled_records | sed 's/^/        /'

pub_rounds="$(rider_publish_rounds_for "$CHILD_A")"
R="$(printf '%s\n' $pub_rounds | tail -1)"
if [ -n "$R" ]; then
  ok "rider_publish rounds for child A: $(printf '%s' "$pub_rounds" | tr '\n' ' ')-- R DERIVED as $R (never pinned)"
else
  bad "no rider_publish for child A anywhere in the run -- the interception never issued a rider"
fi

#--------------------------------------------------------------------------
# 4. THE RIDER TIMED OUT, and the control's did not.
#--------------------------------------------------------------------------
to_rounds="$(rider_reply_rounds_for "$CHILD_A" timeout)"
if [ -n "$R" ] && printf '%s\n' $to_rounds | grep -qx "$R"; then
  ok "rider_reply for child A at R=$R: outcome=timeout -- the one wait the absent semantics take, expired"
else
  bad "no rider_reply timeout for child A at R='$R' (rounds seen: $(printf '%s' "$to_rounds" | tr '\n' ' '))"
fi

reissues="$(grep -acE 'phase=rider_reissue' "$RMP_ERR" 2>/dev/null)"; [ -n "$reissues" ] || reissues=0
if [ "$reissues" = "0" ]; then
  ok "rider re-issues: 0 -- no riderTimeout block means riderRetryBudget 0 and the loop body runs ONCE"
else
  bad "rider re-issues: $reissues on a document with no riderTimeout block"
fi

records="$(grep -acE 'event=rider_timeout' "$RMP_ERR" 2>/dev/null)"; [ -n "$records" ] || records=0
if [ "$records" = "0" ]; then
  ok "rider_timeout failure records: 0 -- the FR3b record is gated on hasRiderTimeout, byte-exact"
else
  bad "rider_timeout failure records: $records on a document with no riderTimeout block"
fi

exhausted="$(grep -acF 'code=solver.rider_timeout_exhausted' "$RMP_ERR" 2>/dev/null)"; [ -n "$exhausted" ] || exhausted=0
if [ "$exhausted" = "0" ]; then
  ok "solver.rider_timeout_exhausted: absent -- THE TWO CODES ARE NOT FOLDED; this run's document asked for nothing"
else
  bad "solver.rider_timeout_exhausted appears on a document with no riderTimeout block"
fi

#--------------------------------------------------------------------------
# 5. THE CONTROL. Child B's rider answered and SETTLED at the same round.
#--------------------------------------------------------------------------
b_filled="$(rider_reply_rounds_for "$CHILD_B" filled)"
if [ -n "$R" ] && printf '%s\n' $b_filled | grep -qx "$R"; then
  ok "control child B: its rider answered at the SAME round R=$R inside the same 20-second wait"
else
  bad "control child B: no filled rider reply at R='$R' (rounds seen: $(printf '%s' "$b_filled" | tr '\n' ' ')) -- the wait may simply be too short for anyone"
fi

b_cert="$(cert_rounds_for "$CHILD_B" certified_at_terminal)"
if [ -n "$R" ] && printf '%s\n' $b_cert | grep -qx "$R"; then
  ok "control child B: certified_at_terminal at R=$R -- exactly one settled claim on this round"
else
  bad "control child B: no certified_at_terminal at R='$R' (rounds seen: $(printf '%s' "$b_cert" | tr '\n' ' '))"
fi

#--------------------------------------------------------------------------
# 6. THE FAIL-LOUD RULE AT THE CLAIM. Child A's claim settled NOTHING.
#--------------------------------------------------------------------------
a_at_terminal="$(cert_rounds_for "$CHILD_A" certified_at_terminal)"
if [ -n "$R" ] && printf '%s\n' $a_at_terminal | grep -qx "$R"; then
  bad "FAIL-LOUD VIOLATED: child A is certified_at_terminal at R=$R -- silence settled a claim"
else
  ok "child A carries NO certified_at_terminal at R=$R -- silence is not proof"
fi

a_inline="$(cert_rounds_for "$CHILD_A" certified_inline)"
if [ -z "$a_inline" ]; then
  ok "child A carries NO certified_inline anywhere -- terminal_only certifies nothing inline"
else
  bad "child A shows certified_inline at round(s) $(printf '%s' "$a_inline" | tr '\n' ' ') on a terminal_only document"
fi

#--------------------------------------------------------------------------
# 7. THE FAIL-LOUD RULE AT THE ROUND. No settlement stamp anywhere.
#--------------------------------------------------------------------------
echo "      --- RECORDED: every settlement stamp ---"
settle_stamps | sed 's/^/        /'
if [ -z "$(settle_stamps)" ]; then
  ok "NO terminal_settle stamp in the run -- no round of it was a settled terminal"
else
  bad "FAIL-LOUD VIOLATED: a terminal_settle stamp exists on a run holding an unanswered terminal claim"
fi

#--------------------------------------------------------------------------
# 8. T5 -- THE ARM FIRED, and it says what it saw.
#--------------------------------------------------------------------------
arm_rec="$(unsettled_records | tail -1)"
if [ -n "$arm_rec" ]; then
  ok "T5a a terminal_unsettled record exists -- the arm fired"
  arm_round="$(field_of "$arm_rec" round)"
  if [ -n "$R" ] && [ "$arm_round" = "$R" ]; then
    ok "T5b the arm fired at R=$R -- the candidate-terminal round, not some other"
  else
    bad "T5b the arm fired at round '$arm_round', R=$R"
  fi
  arm_list="$(field_of "$arm_rec" unsettled)"
  if [ -n "$R" ] && [ "$arm_list" = "$CHILD_A@$R:$ORACLE_CAUSE" ]; then
    ok "T5c unsettled=$arm_list -- the list names the stalled child, the round and the cause, and nothing else"
  else
    bad "T5c unsettled='$arm_list' (expected exactly '$CHILD_A@$R:$ORACLE_CAUSE')"
  fi
else
  bad "T5 NO terminal_unsettled record -- the arm did not fire (TI-D R1's hole is open)"
fi

#--------------------------------------------------------------------------
# 9. T1, T2, T4 -- THE ENVELOPE AND THE EXIT.
#--------------------------------------------------------------------------
status="$(envelope_field status)"
if [ "$status" = "error" ]; then
  ok "T1 envelope status: error"
else
  bad "T1 envelope status: '$status' (expected error) -- the run converged on an unsettled claim"
fi

# the document's word for a run that ended `error` is `none`: there is no answer that could be a proof
proof="$(document_proof_word "$RESULTS")"
if [ "$proof" = "none" ]; then
  ok "T2 document proofStatus: none -- no proof is claimed, because nothing proved the claim"
else
  bad "T2 document proofStatus: '$proof' (expected none) -- on a claim no engine ever answered"
fi

if [ "$APP_EXIT" = "$ORACLE_EXIT" ]; then
  ok "T4 app exit: $APP_EXIT (ORACLE 9 = exit_ServiceFailure)"
else
  bad "T4 app exit: '$APP_EXIT' (ORACLE $ORACLE_EXIT)"
fi

#--------------------------------------------------------------------------
# 10. T3 -- THE NAMED ERROR.
#--------------------------------------------------------------------------
echo "      --- RECORDED: every serviceError in the envelope ---"
envelope_errors | sed 's/^/        /'

entry="$(envelope_errors | grep -aF "code=$ORACLE_CODE" | head -1)"
if [ -n "$entry" ]; then
  ok "T3a envelope: carries the NAMED error $ORACLE_CODE"
else
  bad "T3a envelope: does not carry $ORACLE_CODE"
fi

if [ -n "$R" ] && printf '%s' "$entry" | grep -qF "claim=$CHILD_A@$R"; then
  ok "T3b the error NAMES the claim -- claim=$CHILD_A@$R"
else
  bad "T3b the error does not say claim=$CHILD_A@$R"
fi

if printf '%s' "$entry" | grep -qF "cause=$ORACLE_CAUSE"; then
  ok "T3c the error names the CAUSE -- cause=$ORACLE_CAUSE"
else
  bad "T3c the error does not say cause=$ORACLE_CAUSE"
fi

if printf '%s' "$entry" | grep -qF "scope=" && printf '%s' "$entry" | grep -qF "subproblem:$CHILD_A"; then
  ok "T3d the error is path-scoped to the child -- subproblem:$CHILD_A"
else
  bad "T3d the error's scope does not name subproblem:$CHILD_A"
fi

if printf '%s' "$entry" | grep -qF "claim_kind=terminal_skip"; then
  ok "T3e claim_kind=terminal_skip -- the debt this claim was, said in s4's own vocabulary"
else
  bad "T3e the error does not say claim_kind=terminal_skip"
fi

n_entries="$(envelope_errors | grep -ac 'code=' 2>/dev/null)"; [ -n "$n_entries" ] || n_entries=0
if [ "$n_entries" = "1" ]; then
  ok "envelope: EXACTLY ONE serviceErrors entry -- one campaign, one named cause"
else
  bad "envelope: $n_entries serviceErrors entries (expected exactly 1)"
fi

#--------------------------------------------------------------------------
# 11. NO NEW STATE.
#--------------------------------------------------------------------------
no_rejected_commands

echo "----"
if [ "$FAIL" = 0 ]; then
  echo "ASSERT PASS  (pfe006-rider-unsettled) -- $PASS check(s)"
  exit 0
fi
echo "ASSERT FAIL  (pfe006-rider-unsettled) -- $FAIL failure(s), $PASS pass(es)"
exit 1
