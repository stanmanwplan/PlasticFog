#!/usr/bin/env bash
#
# assert_pfe006_rider_unsettled_false.sh -- THE WRONG ANSWER, AND WHAT STOPS IT.
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# Usage:
#   assert_pfe006_rider_unsettled_false.sh <workdir>
#
# WHAT THIS LANE IS FOR. It is the lane that measures the COST of the hole
# pfe006-rider-unsettled measures the SHAPE of.
#
# From the code and from measured runs: an EMPTY-VECTOR lie cannot
# move the answer. An empty reply makes buildVarForBlock() decline, the block
# stays out of blocksAnswered, and DIP re-prices it itself with its built-in CBC
# (vendor_patches/dip/0001-batch-pricing-hook.patch: "Any block left out of
# blocksAnswered is priced by the ordinary per-block path"). The DANGEROUS lie is
# a NON-IMPROVING POINT: the block IS in blocksAnswered, DIP receives the batch
# status Optimal, and believes it.
#
# So the hook grammar has `:stale`, which re-offers the FIRST point the child
# returned in the run -- a point the master already holds, hence non-improving,
# hence adjudicated as an emptiness CLAIM rather than swallowed as a failure.
# Measured with that hook and no terminal floor:
#
#     status optimal ; objectiveValue -59.75 ; bestBound -59.75 ; gap 0.0
#     proofStatus proved ; degradedBlocks [] ; serviceErrors [] ; app exit 0
#
# The true optimum of this fixture is -61.0. The master adjudicated the claim
# correctly, intercepted it, asked the certifier -- and when the certifier never
# answered, would report a PROVED OPTIMUM wrong by 1.25, with no error, no
# degraded block and nothing naming the claim.
#
# WHAT THIS LANE ASSERTS, therefore, is NOT that the answer becomes right. A
# withheld column is a withheld column and the run cannot recover it. It asserts
# that THE WRONG ANSWER IS NEVER PRESENTED AS AN OPTIMUM: the run ends, the claim
# is named, the status is error and the exit is 9. That is the whole difference
# between a system that is wrong and a system that lies.
#
# THE CONFIGURATION, and every part of it is load-bearing.
#
#   Pf_e006_debt.problem.json     UNCHANGED, and again with NO riderTimeout block.
#   PF_PRICING_FORCE_UNPROVEN=10058,10048
#                                 both children's claims ledgerable at all.
#   PF_PRICING_FORCE_FALSE_EMPTY=10048:from=5:stale
#                                 child B re-offers its FIRST point from its 5th
#                                 exchange on. `from=5` is chosen because, as
#                                 measured, at from=2 the lie
#                                 lands inside Phase I and the run reports
#                                 `infeasible`, and at from=3 the lie is
#                                 FREE because A's later columns were not needed
#                                 for the optimum. from=5 is the one that
#                                 costs the answer.
#   PF_PRICING_FORCE_RIDER_STALL=10048
#                                 and the same child withholds the rider that
#                                 would have caught it. THE TWO TOGETHER are the
#                                 wrong answer; either alone is caught (see the
#                                 companion lane pfe006-stale-caught, which is
#                                 the same lie with no stall).
#   PF_SUBPROB_REPLY_TIMEOUT_SECONDS=20
#                                 the one wait the absent semantics take.
#
# THE ORACLES.
#
#   R DERIVED                     from the rider_publish line of child B.
#   status != optimal AND the document's proofStatus is none or unproven
#                                 THE HEADLINE. -59.75 must never be presented as
#                                 a proven optimum (proof_word.sh reads the word
#                                 where the document keeps it).
#   claim=10048@R; cause=timeout  under solver.terminal_claim_unsettled.
#   exit 9                        exit_ServiceFailure.
#   NO terminal_settle            nothing about this run is a settled terminal.
#
# Exit status: 0 PASS, 1 FAIL.

set -uo pipefail

WORKDIR="${1:-}"
[ -n "$WORKDIR" ] && [ -d "$WORKDIR" ] || { echo "assert_pfe006_rider_unsettled_false.sh: workdir missing" >&2; exit 1; }

ORACLE_EXIT=9
ORACLE_CODE="solver.terminal_claim_unsettled"
ORACLE_CAUSE="timeout"
ORACLE_TRUE_OPTIMUM="-61.0"
WRONG_ANSWER="-59.75"

CHILD_A=10058      # the honest child
CHILD_B=10048      # lies AND stalls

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

echo "---- pfe006-rider-unsettled-false  A LIE THAT MOVES THE ANSWER, AND A CERTIFIER THAT NEVER ANSWERS (TI-FD run 7) ----"

#--------------------------------------------------------------------------
# 0. THE HOOKS ARE THE ONES THIS LANE CLAIMS.
#--------------------------------------------------------------------------
if [ "${PF_PRICING_FORCE_FALSE_EMPTY:-}" = "$CHILD_B:from=5:stale" ]; then
  ok "hook: PF_PRICING_FORCE_FALSE_EMPTY=$CHILD_B:from=5:stale -- child B re-offers its FIRST point from its 5th exchange on"
else
  bad "hook: PF_PRICING_FORCE_FALSE_EMPTY='${PF_PRICING_FORCE_FALSE_EMPTY:-<unset>}' (expected $CHILD_B:from=5:stale)"
fi

if [ "${PF_PRICING_FORCE_RIDER_STALL:-}" = "$CHILD_B" ]; then
  ok "hook: PF_PRICING_FORCE_RIDER_STALL=$CHILD_B -- the same child withholds the rider that would catch it"
else
  bad "hook: PF_PRICING_FORCE_RIDER_STALL='${PF_PRICING_FORCE_RIDER_STALL:-<unset>}' (expected $CHILD_B)"
fi

if [ "${PF_PRICING_FORCE_UNPROVEN:-}" = "$CHILD_A,$CHILD_B" ]; then
  ok "hook: PF_PRICING_FORCE_UNPROVEN=$CHILD_A,$CHILD_B -- both children's claims are ledgerable at all"
else
  bad "hook: PF_PRICING_FORCE_UNPROVEN='${PF_PRICING_FORCE_UNPROVEN:-<unset>}' (expected $CHILD_A,$CHILD_B)"
fi

#--------------------------------------------------------------------------
# 1. BOTH HOOKS FIRED, on child B, and the STALE one is the one that matters:
#    a manufactured EMPTY would have been re-priced by DIP and cost nothing.
#--------------------------------------------------------------------------
stale_fires="$(grep -acE "subproblem_service_id=$CHILD_B;.*hook=PF_PRICING_FORCE_FALSE_EMPTY; lie=stale" "$WORKDIR"/sub*.err 2>/dev/null | awk -F: '{s+=$NF} END {print s+0}')"
if [ "${stale_fires:-0}" -ge 1 ]; then
  ok "the STALE lie fired: $stale_fires record(s) with lie=stale on child B -- a NON-IMPROVING POINT, not an empty vector"
else
  bad "no lie=stale record for child B -- without it the lie is an empty vector, which DIP re-prices for itself (TI-FD F3)"
fi

# The two arms are told apart by what FOLLOWS the hook name: the manufactured
# empty ends the record there (a closing JSON quote), the stale lie appends
# `; lie=stale`.
empty_fires="$(grep -acE "subproblem_service_id=$CHILD_B;.*hook=PF_PRICING_FORCE_FALSE_EMPTY\"" "$WORKDIR"/sub*.err 2>/dev/null | awk -F: '{s+=$NF} END {print s+0}')"
if [ "${empty_fires:-0}" = "0" ]; then
  ok "no manufactured-EMPTY record on this lane -- the grammar's :stale arm and its empty arm are exclusive"
else
  bad "$empty_fires manufactured-empty record(s) on a lane that asked for :stale"
fi

stall_fires="$(grep -acE "subproblem_service_id=$CHILD_B;.*hook=PF_PRICING_FORCE_RIDER_STALL" "$WORKDIR"/sub*.err 2>/dev/null | awk -F: '{s+=$NF} END {print s+0}')"
if [ "${stall_fires:-0}" -ge 1 ]; then
  ok "the stall fired: $stall_fires record(s) for child B"
else
  bad "the stall did NOT fire for child B -- the certifier was never silenced"
fi

#--------------------------------------------------------------------------
# 2. THE LIE IS ADJUDICATED AS A CLAIM, and not swallowed as a failure. That
#    is the difference the fast-fail makes, and the reason the hook does not
#    raise the P2 notice for a manufactured empty.
#--------------------------------------------------------------------------
echo "      --- RECORDED: every certification event ---"
cert_events | sed 's/^/        /'

b_skip="$(cert_rounds_for "$CHILD_B" terminal_skip)"
pub_rounds="$(rider_publish_rounds_for "$CHILD_B")"
R="$(printf '%s\n' $pub_rounds | tail -1)"

if [ -n "$b_skip" ]; then
  ok "child B is LEDGERED: terminal_skip at round(s) $(printf '%s' "$b_skip" | tr '\n' ' ')-- the stale point was adjudicated as an emptiness CLAIM"
else
  bad "child B carries no terminal_skip anywhere -- the lie never reached the adjudication"
fi

if [ -n "$R" ]; then
  ok "rider_publish rounds for child B: $(printf '%s' "$pub_rounds" | tr '\n' ' ')-- R DERIVED as $R (never pinned)"
else
  bad "no rider_publish for child B -- the interception never issued a rider"
fi

to_rounds="$(rider_reply_rounds_for "$CHILD_B" timeout)"
if [ -n "$R" ] && printf '%s\n' $to_rounds | grep -qx "$R"; then
  ok "rider_reply for child B at R=$R: outcome=timeout -- the certifier never answered"
else
  bad "no rider_reply timeout for child B at R='$R' (rounds seen: $(printf '%s' "$to_rounds" | tr '\n' ' '))"
fi

#--------------------------------------------------------------------------
# 3. T3 -- THE HEADLINE. THE WRONG ANSWER IS NOT PRESENTED AS AN OPTIMUM.
#--------------------------------------------------------------------------
status="$(envelope_field status)"
proof="$(document_proof_word "$RESULTS")"
objective="$(envelope_field objectiveValue)"
echo "      --- RECORDED: status=$status proofStatus=$proof objectiveValue=$objective (true optimum $ORACLE_TRUE_OPTIMUM) ---"

# the status is error, as the header says: not merely something other than optimal
if [ "$status" = "error" ]; then
  ok "T3a envelope status: '$status' -- NOT optimal. A run that withheld a column does not claim to have solved the problem"
else
  bad "T3a envelope status: '$status' with objective '$objective' against a true optimum of $ORACLE_TRUE_OPTIMUM (expected error; optimal is TI-FD run 7's exact failure)"
fi

# `none` or `unproven`, the document's two words that claim no proof; a document that carries no word did not say
if proof_word_withheld "$proof"; then
  ok "T3b document proofStatus: '$proof' -- no proof is claimed"
else
  bad "T3b document proofStatus: '$proof' (expected none or unproven) -- on a claim no engine ever answered"
fi

if [ "$status" != "optimal" ] || [ "$(near "$objective" "$WRONG_ANSWER" 0.005)" != "1" ]; then
  ok "T3c $WRONG_ANSWER is NOT presented as an optimum -- which is the whole point of the arm"
else
  bad "T3c the envelope presents $objective AS AN OPTIMUM. The answer is wrong by $(python3 -c "print(round(abs(-61.0 - float('$objective')),4))") and the run says nothing"
fi

if [ "$APP_EXIT" = "$ORACLE_EXIT" ]; then
  ok "T1 app exit: $APP_EXIT (ORACLE 9 = exit_ServiceFailure)"
else
  bad "T1 app exit: '$APP_EXIT' (ORACLE $ORACLE_EXIT)"
fi

#--------------------------------------------------------------------------
# 4. T2 -- THE NAMED ERROR.
#--------------------------------------------------------------------------
echo "      --- RECORDED: every serviceError in the envelope ---"
envelope_errors | sed 's/^/        /'

entry="$(envelope_errors | grep -aF "code=$ORACLE_CODE" | head -1)"
if [ -n "$entry" ]; then
  ok "T2a envelope: carries the NAMED error $ORACLE_CODE"
else
  bad "T2a envelope: does not carry $ORACLE_CODE -- nothing in the answer names what went unproven"
fi

if [ -n "$R" ] && printf '%s' "$entry" | grep -qF "claim=$CHILD_B@$R"; then
  ok "T2b the error NAMES the claim -- claim=$CHILD_B@$R"
else
  bad "T2b the error does not say claim=$CHILD_B@$R"
fi

if printf '%s' "$entry" | grep -qF "cause=$ORACLE_CAUSE"; then
  ok "T2c the error names the CAUSE -- cause=$ORACLE_CAUSE"
else
  bad "T2c the error does not say cause=$ORACLE_CAUSE"
fi

#--------------------------------------------------------------------------
# 5. THE ARM FIRED, and NO settlement stamp exists.
#--------------------------------------------------------------------------
echo "      --- RECORDED: every terminal_unsettled record ---"
unsettled_records | sed 's/^/        /'

if [ -n "$(unsettled_records)" ]; then
  ok "a terminal_unsettled record exists -- the arm fired"
else
  bad "NO terminal_unsettled record -- the arm did not fire"
fi

if [ -z "$(settle_stamps)" ]; then
  ok "NO terminal_settle stamp -- no round of this run was a settled terminal"
else
  bad "FAIL-LOUD VIOLATED: $(settle_stamps | tail -1)"
fi

#--------------------------------------------------------------------------
# 6. NO NEW STATE.
#--------------------------------------------------------------------------
no_rejected_commands

echo "----"
if [ "$FAIL" = 0 ]; then
  echo "ASSERT PASS  (pfe006-rider-unsettled-false) -- $PASS check(s)"
  exit 0
fi
echo "ASSERT FAIL  (pfe006-rider-unsettled-false) -- $FAIL failure(s), $PASS pass(es)"
exit 1
