#!/usr/bin/env bash
#
# assert_pfe006_inline_unsettled.sh -- A STAMP THAT COUNTED A CLAIM NOBODY ANSWERED.
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# Usage:
#   assert_pfe006_inline_unsettled.sh <workdir>
#
# WHAT THIS LANE IS FOR.
#
# `claim.certified = true; m_CertifiedInline++;` is assigned at the moment the
# POLICY DECIDES to certify inline -- BEFORE the rider is published, let alone
# answered. A settlement predicate that read `skipped` only would leave a claim
# whose inline rider never came back counted as certified, and the settlement
# stamp would FIRE at the very round of the timeout, counting it:
#
#     phase=rider_reply; round=R; ... 10048 ... outcome=timeout
#     event=terminal_settle; round=R; claims=...; certified_inline=...; ...
#
# a record that says every inline claim is certified when one of them is
# never answered by anybody.
#
# So `settled` is an explicit per-claim fact, assigned at exactly the two places
# a rider reply is READ, and an inline claim left unsettled is DEMOTED to named
# residual debt (`event=inline_unsettled`) before the round's settlement is
# judged. At a candidate-terminal round the arm then ends the run, because a
# demoted claim is a claim the round cannot settle.
#
# THE CONFIGURATION, and every part of it is load-bearing.
#
#   Pf_e006_escalate.problem.json UNCHANGED. It is the one fixture that carries
#                                 BOTH solver.speculation and
#                                 guarantee.certification on both children, and
#                                 its sampled policy plus the escalation it
#                                 provokes is what makes claims be certified
#                                 INLINE at all -- the state this lane is
#                                 about. NO riderTimeout block, so the absent
#                                 semantics apply here too.
#   PF_PRICING_FORCE_UNPROVEN=10058,10048
#                                 both children's claims ledgerable at all.
#   PF_PRICING_FORCE_FALSE_EMPTY=10058
#                                 the escalate lane's own lie, unchanged: child A
#                                 claims emptiness where it had a column, the
#                                 certifier catches it, and the run ESCALATES -- which
#                                 is what turns every later claim into an inline
#                                 certification.
#   PF_PRICING_FORCE_RIDER_STALL=10048
#                                 child B, the HONEST child, withholds its rider
#                                 reply. That is the pairing this lane needs: a claim
#                                 chosen for inline certification whose rider
#                                 never answers.
#   PF_SUBPROB_REPLY_TIMEOUT_SECONDS=20
#                                 the one wait the absent semantics take.
#
# THE ORACLES.
#
#   R DERIVED                     the round of child B's timed-out rider.
#   T1 NO terminal_settle at R    the stamp may not describe a round holding a
#                                 claim nobody answered. Stated at R rather than
#                                 globally, because that is the exact defect: the
#                                 stamp lands AT the round of the timeout.
#   T2 inline_unsettled for 10048 the demotion happened and is NAMED. A claim
#                                 silently un-counted would be a second kind of
#                                 quiet.
#   T3 status error, exit 9, claim=10048@R under solver.terminal_claim_unsettled
#
# Exit status: 0 PASS, 1 FAIL.

set -uo pipefail

WORKDIR="${1:-}"
[ -n "$WORKDIR" ] && [ -d "$WORKDIR" ] || { echo "assert_pfe006_inline_unsettled.sh: workdir missing" >&2; exit 1; }

ORACLE_EXIT=9
ORACLE_CODE="solver.terminal_claim_unsettled"

CHILD_A=10058      # the lying child, caught by the certifier
CHILD_B=10048      # honest, and its rider never answers

PASS=0
FAIL=0
ok()  { echo "PASS  $*"; PASS=$((PASS + 1)); }
bad() { echo "FAIL  $*"; FAIL=$((FAIL + 1)); }

RESULTS="$WORKDIR/app/results.json"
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

echo "---- pfe006-inline-unsettled  AN INLINE RIDER THAT NEVER ANSWERED (TI-FD F4b, run 8) ----"

#--------------------------------------------------------------------------
# 0. THE HOOKS ARE THE ONES THIS LANE CLAIMS.
#--------------------------------------------------------------------------
if [ "${PF_PRICING_FORCE_RIDER_STALL:-}" = "$CHILD_B" ]; then
  ok "hook: PF_PRICING_FORCE_RIDER_STALL=$CHILD_B -- the HONEST child withholds its rider reply"
else
  bad "hook: PF_PRICING_FORCE_RIDER_STALL='${PF_PRICING_FORCE_RIDER_STALL:-<unset>}' (expected $CHILD_B)"
fi

if [ "${PF_PRICING_FORCE_FALSE_EMPTY:-}" = "$CHILD_A" ]; then
  ok "hook: PF_PRICING_FORCE_FALSE_EMPTY=$CHILD_A -- the escalate lane's own lie, which is what provokes the ESCALATION that certifies inline"
else
  bad "hook: PF_PRICING_FORCE_FALSE_EMPTY='${PF_PRICING_FORCE_FALSE_EMPTY:-<unset>}' (expected $CHILD_A)"
fi

if [ "${PF_PRICING_FORCE_UNPROVEN:-}" = "$CHILD_A,$CHILD_B" ]; then
  ok "hook: PF_PRICING_FORCE_UNPROVEN=$CHILD_A,$CHILD_B"
else
  bad "hook: PF_PRICING_FORCE_UNPROVEN='${PF_PRICING_FORCE_UNPROVEN:-<unset>}' (expected $CHILD_A,$CHILD_B)"
fi

#--------------------------------------------------------------------------
# 1. THE RUN ESCALATED, so claims ARE certified inline. Without that this lane
#    would be measuring a terminal skip and not an inline certification.
#--------------------------------------------------------------------------
echo "      --- RECORDED: every certification event ---"
cert_events | sed 's/^/        /'

audits="$(cert_events | grep -ac 'event=audit_fail' 2>/dev/null)"; [ -n "$audits" ] || audits=0
if [ "$audits" -ge 1 ]; then
  ok "audit failures: $audits -- the run escalated, so later claims are certified INLINE"
else
  bad "audit failures: 0 -- nothing escalated, so no claim is certified inline and F4b's state is never reached"
fi

inline_rounds="$(cert_rounds_for "$CHILD_B" certified_inline)"
if [ -n "$inline_rounds" ]; then
  ok "child B certified_inline at round(s) $(printf '%s' "$inline_rounds" | tr '\n' ' ')-- the state F4b is about"
else
  bad "child B carries no certified_inline anywhere -- the lane's premise is not met"
fi

#--------------------------------------------------------------------------
# 2. R, DERIVED. The round of child B's timed-out rider.
#--------------------------------------------------------------------------
to_rounds="$(rider_reply_rounds_for "$CHILD_B" timeout)"
R="$(printf '%s\n' $to_rounds | head -1)"
if [ -n "$R" ]; then
  ok "rider_reply timeout rounds for child B: $(printf '%s' "$to_rounds" | tr '\n' ' ')-- R DERIVED as the FIRST, $R (never pinned)"
else
  bad "no rider_reply timeout for child B anywhere -- the stall did not reach a rider"
fi

#--------------------------------------------------------------------------
# 3. T1 -- THE STAMP MAY NOT DESCRIBE R.
#--------------------------------------------------------------------------
echo "      --- RECORDED: every settlement stamp ---"
settle_stamps | sed 's/^/        /'

stamp_at_R=0
while IFS= read -r stamp; do
  [ -n "$stamp" ] || continue
  sr="$(field_of "$stamp" round)"
  [ "$sr" = "$R" ] && stamp_at_R=$((stamp_at_R + 1))
done < <(settle_stamps)

if [ "$stamp_at_R" = "0" ]; then
  ok "T1 NO terminal_settle stamp at R=$R -- the stamp does not describe a round holding a claim nobody answered"
else
  bad "T1 FAIL-LOUD VIOLATED: $stamp_at_R settlement stamp(s) AT R=$R, the very round of the timeout (run 8's exact defect)"
fi

#--------------------------------------------------------------------------
# 4. T2 -- THE DEMOTION HAPPENED AND IS NAMED.
#--------------------------------------------------------------------------
demoted="$(cert_rounds_for "$CHILD_B" inline_unsettled)"
if [ -n "$R" ] && printf '%s\n' $demoted | grep -qx "$R"; then
  ok "T2 event=inline_unsettled for child B at R=$R -- the claim was DEMOTED to named residual debt, not silently un-counted"
else
  bad "T2 no event=inline_unsettled for child B at R='$R' (rounds seen: $(printf '%s' "$demoted" | tr '\n' ' '))"
fi

demote_rec="$(cert_events | grep -aE "^block=$CHILD_B; round=$R; event=inline_unsettled" | head -1)"
if [ -n "$demote_rec" ]; then
  dcause="$(field_of "$demote_rec" cause)"
  if [ "$dcause" = "timeout" ]; then
    ok "T2b the demotion names the cause -- cause=$dcause"
  else
    bad "T2b the demotion's cause is '$dcause' (expected timeout)"
  fi
  if printf '%s' "$demote_rec" | grep -qE 'proof_debt=[0-9]+'; then
    ok "T2c the demotion records the resulting proof_debt -- $(field_of "$demote_rec" proof_debt)"
  else
    bad "T2c the demotion does not record proof_debt"
  fi
fi

#--------------------------------------------------------------------------
# 5. T3 -- THE RUN ENDED, WITH THE CLAIM NAMED.
#--------------------------------------------------------------------------
status="$(envelope_field status)"
if [ "$status" = "error" ]; then
  ok "T3a envelope status: error"
else
  bad "T3a envelope status: '$status' (expected error)"
fi

if [ "$APP_EXIT" = "$ORACLE_EXIT" ]; then
  ok "T3b app exit: $APP_EXIT (ORACLE 9 = exit_ServiceFailure)"
else
  bad "T3b app exit: '$APP_EXIT' (ORACLE $ORACLE_EXIT)"
fi

echo "      --- RECORDED: every serviceError in the envelope ---"
envelope_errors | sed 's/^/        /'

entry="$(envelope_errors | grep -aF "code=$ORACLE_CODE" | head -1)"
if [ -n "$entry" ]; then
  ok "T3c envelope: carries the NAMED error $ORACLE_CODE"
else
  bad "T3c envelope: does not carry $ORACLE_CODE"
fi

if [ -n "$R" ] && printf '%s' "$entry" | grep -qF "claim=$CHILD_B@$R"; then
  ok "T3d the error NAMES the claim -- claim=$CHILD_B@$R"
else
  bad "T3d the error does not say claim=$CHILD_B@$R"
fi

if printf '%s' "$entry" | grep -qF "claim_kind=inline_certify"; then
  ok "T3e claim_kind=inline_certify -- the claim is named as WHAT IT WAS, not relabelled by the demotion"
else
  bad "T3e the error does not say claim_kind=inline_certify"
fi

#--------------------------------------------------------------------------
# 6. THE ARM FIRED.
#--------------------------------------------------------------------------
echo "      --- RECORDED: every terminal_unsettled record ---"
unsettled_records | sed 's/^/        /'
if [ -n "$(unsettled_records)" ]; then
  ok "a terminal_unsettled record exists -- the arm fired"
else
  bad "NO terminal_unsettled record -- the arm did not fire"
fi

#--------------------------------------------------------------------------
# 7. NO NEW STATE.
#--------------------------------------------------------------------------
no_rejected_commands

echo "----"
if [ "$FAIL" = 0 ]; then
  echo "ASSERT PASS  (pfe006-inline-unsettled) -- $PASS check(s)"
  exit 0
fi
echo "ASSERT FAIL  (pfe006-inline-unsettled) -- $FAIL failure(s), $PASS pass(es)"
exit 1
