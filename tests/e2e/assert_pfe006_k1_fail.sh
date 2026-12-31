#!/usr/bin/env bash
#
# assert_pfe006_k1_fail.sh -- THE POLICY BLOCK'S LEAF FAILS AT THE TERMINAL
# ROUND.
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# Usage:
#   assert_pfe006_k1_fail.sh <workdir>
#
# WHAT THIS LANE IS FOR.
#
# What a K = 1 campaign does when a block that carries a certification policy
# FAILS at the terminal round is not traceable from the source alone (the block
# is absent from certK1 AND blocksAnswered, so it counts as empty with no claim;
# the round is unclean and the policy resolves it). This lane forces it:
# the pfe006-debt document (terminal_only on both children, K = 1, no
# riderTimeout) with child A's 7th cost reply -- round 7 is the terminal round
# pfe006-k1 and pfe006-debt both give -- turned into a REPORTED SOLVER FAILURE
# by PF_CHAOS=fail_reply_at_round:7 on child A's launch line alone. The fault
# takes the path a real solver failure takes (the solve's verdict replaced
# before the failure branch reads it; pf_Chaos.h), so what the master receives
# is byte for byte a real failure's status record.
#
# THE ORACLE IS THE PRODUCT'S RECORDS, never the fault's own line:
#
#   the leaf's failure record   child A's stream carries solver.failed with
#                               iteration=14 (its 7th price exchange: the wire
#                               iteration runs 2,4,...,14 on this fixture) and
#                               NO cost reply after its 6th (the applied line
#                               is asserted once, as every chaos lane asserts
#                               the fault fired; it decides nothing else)
#   the master's routing        outcome=reported_failure_routed for service
#                               10058 at iteration 14, and the round-7 collect
#                               reading the block as reported
#                               (phase=reply; round=7; block=1; ...;
#                               outcome=reported)
#   the policy's resolution     the block degraded with the reason
#                               reported_failure in the envelope's provenance
#                               (Substitute, the default: DIP prices the block
#                               locally), and no second resolution of it
#   the terminal invariant      child A's claim of round 7 does not exist and
#                               nothing settles one for it: no
#                               certified_at_terminal for 10058 at round 7, no
#                               rider issued to 10058 at round 7 (the block is
#                               absent from certK1 and from blocksAnswered);
#                               the control child B's claim is intercepted and
#                               certified at the terminal as on pfe006-debt
#   the campaign's end BY NAME  as the run showed it (section 6 below): an
#                               objective other than z* = -61 is a FAIL --
#                               never a wrong answer believed
#
# Exit status: 0 PASS, 1 FAIL.

set -uo pipefail

WORKDIR="${1:-}"
[ -n "$WORKDIR" ] && [ -d "$WORKDIR" ] || { echo "assert_pfe006_k1_fail.sh: workdir missing" >&2; exit 1; }

ORACLE_OBJECTIVE="-61.0"
TOLERANCE="0.005"
ORACLE_ROUND=7
ORACLE_ITERATION=14          # child A's 7th price exchange on this fixture (iter = 2 * round)
ORACLE_REPLIES_A=6           # the six replies before the failed seventh
# seven price replies, the re-ask of its round-7 claim (its answer is unproven and nothing improves at round 7, so the
# master asks it again) and the terminal rider
ORACLE_REPLIES_B=9

CHILD_A=10058                # sub1, the policy block that fails
CHILD_B=10048                # sub2, the control
BLOCK_A=1
BLOCK_B=0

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

# The envelope's degraded blocks, one "service:reason" per line (every node).
degraded_blocks() {
  python3 - "$RESULTS" <<'PYEOF' 2>/dev/null
import json, sys
try:
    doc = json.load(open(sys.argv[1]))
except Exception:
    sys.exit(0)
overall = doc.get("overall") or {}
for node in (overall.get("provenance") or {}).get("perNode") or []:
    for d in node.get("degradedBlocks") or []:
        print("%s:%s" % (d.get("subproblemServiceId"), d.get("reason")))
PYEOF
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

cert_events() {
  grep -aoE 'block=[0-9]+; round=[0-9]+; event=[a-z_]+[^"]*' "$RMP_ERR" 2>/dev/null
}

cert_event_present() {   # $1 service id, $2 round, $3 event
  cert_events | grep -aqE "^block=$1; round=$2; event=$3([^a-z_]|$)"
}

round_count() {
  grep -aoE 'phase=publish; round=[0-9]+' "$RMP_ERR" 2>/dev/null | sort -u | wc -l | tr -d ' '
}

echo "---- pfe006-k1-fail  THE POLICY BLOCK'S LEAF FAILS AT THE TERMINAL ROUND (child A, round $ORACLE_ROUND; B36 row 11) ----"

#--------------------------------------------------------------------------
# 0. THE HOOKS ARE THE ONES THIS LANE CLAIMS.
#--------------------------------------------------------------------------
if [ "${PF_PRICING_FORCE_UNPROVEN:-}" = "$CHILD_A,$CHILD_B" ]; then
  ok "hook: PF_PRICING_FORCE_UNPROVEN=$CHILD_A,$CHILD_B -- both children's claims are ledgerable, as on pfe006-debt"
else
  bad "hook: PF_PRICING_FORCE_UNPROVEN='${PF_PRICING_FORCE_UNPROVEN:-<unset>}' (expected $CHILD_A,$CHILD_B)"
fi

#--------------------------------------------------------------------------
# 1. THE FAULT FIRED, on child A and nowhere else, once.
#--------------------------------------------------------------------------
applied_a=$(count "$SUB_A_ERR" "chaos=fail_reply_at_round applied arg=$ORACLE_ROUND")
applied_b=$(count "$SUB_B_ERR" "chaos=fail_reply_at_round applied")
if [ "$applied_a" = 1 ] && [ "$applied_b" = 0 ]; then
  ok "the fault fired ONCE on child A (chaos=fail_reply_at_round applied arg=$ORACLE_ROUND) and never on child B"
else
  bad "the fault fired $applied_a time(s) on child A and $applied_b on child B (expected 1 and 0)"
fi

#--------------------------------------------------------------------------
# 2. THE LEAF'S FAILURE RECORD, at its 7th price exchange, and no reply for it.
#--------------------------------------------------------------------------
echo "      --- RECORDED: child A's solver.failed record(s) ---"
grep -a '"code":"solver.failed"' "$SUB_A_ERR" 2>/dev/null | grep -aoE 'native_detail":"[^"]*' | sed 's/^/        /'
failed_a=$(grep -a '"code":"solver.failed"' "$SUB_A_ERR" 2>/dev/null | grep -ac "iteration=$ORACLE_ITERATION")
if [ "$failed_a" -ge 1 ]; then
  ok "child A: solver.failed with iteration=$ORACLE_ITERATION -- the record a real solver failure writes, at the 7th exchange"
else
  bad "child A: no solver.failed record with iteration=$ORACLE_ITERATION"
fi

A_REPLIES=$(count "$WORKDIR/sub1.out" "$PUBLISH_MARK")
B_REPLIES=$(count "$WORKDIR/sub2.out" "$PUBLISH_MARK")
echo "      participation: child_a published $A_REPLIES, child_b published $B_REPLIES"
if [ "$A_REPLIES" = "$ORACLE_REPLIES_A" ]; then
  ok "child A published $A_REPLIES replies: its six before the failure, none for round $ORACLE_ROUND, no rider after (the machine reset to idle as a real failure resets it)"
else
  bad "child A published $A_REPLIES replies (expected $ORACLE_REPLIES_A: six price replies, then the reported failure, then nothing)"
fi
if [ "$B_REPLIES" = "$ORACLE_REPLIES_B" ]; then
  ok "control child B published $B_REPLIES replies: seven price replies, the re-ask of its round-7 claim and its terminal rider"
else
  bad "control child B published $B_REPLIES replies (expected $ORACLE_REPLIES_B)"
fi

#--------------------------------------------------------------------------
# 3. THE MASTER ROUTED IT AS A REAL FAILURE, into the slot of round 7.
#--------------------------------------------------------------------------
routed=$(countre "$RMP_ERR" "phase=reply; block=$BLOCK_A; subproblem_service_id=$CHILD_A; iteration=$ORACLE_ITERATION; outcome=reported_failure_routed")
if [ "$routed" = 1 ]; then
  ok "master: outcome=reported_failure_routed for $CHILD_A at iteration $ORACLE_ITERATION, once -- the wait was released by the report, not by a timeout"
else
  bad "master: $routed reported_failure_routed record(s) for $CHILD_A at iteration $ORACLE_ITERATION (expected 1)"
fi

reported=$(countre "$RMP_ERR" "phase=reply; round=$ORACLE_ROUND; block=$BLOCK_A; subproblem_service_id=$CHILD_A; iteration=0; outcome=reported")
if [ "$reported" = 1 ]; then
  ok "master: the round-$ORACLE_ROUND collect read block $BLOCK_A as reported (outcome=reported), once"
else
  bad "master: $reported 'outcome=reported' record(s) for block $BLOCK_A at round $ORACLE_ROUND (expected 1)"
fi

timeouts=$(countre "$RMP_ERR" "\"code\":\"transport.timeout\"")
if [ "$timeouts" = 0 ]; then
  ok "master: no transport.timeout anywhere -- the failure was reported, never waited out"
else
  bad "master: $timeouts transport.timeout record(s) (expected 0: the child reported, the master must not have timed out)"
fi

rounds="$(round_count)"
if [ "$rounds" = "$ORACLE_ROUND" ]; then
  ok "pricing rounds: $rounds -- the failure landed on the terminal round and the campaign priced no further round"
else
  bad "pricing rounds: $rounds (expected $ORACLE_ROUND)"
fi

#--------------------------------------------------------------------------
# 4. THE POLICY RESOLVED THE BLOCK, by name, once.
#--------------------------------------------------------------------------
echo "      --- RECORDED: the envelope's degraded blocks (service:reason) ---"
degraded_blocks | sed 's/^/        /'
deg_a=$(degraded_blocks | grep -c "^$CHILD_A:reported_failure$")
deg_other=$(degraded_blocks | grep -vc "^$CHILD_A:reported_failure$")
if [ "$deg_a" = 1 ] && [ "$deg_other" = 0 ]; then
  ok "policy: block $BLOCK_A ($CHILD_A) degraded with the reason reported_failure, once, and no other block"
else
  bad "policy: $deg_a degraded entry(ies) for $CHILD_A:reported_failure and $deg_other other(s) (expected 1 and 0)"
fi

resolved=$(grep -a 'Resolved the missing-subproblem policy' "$RMP_ERR" 2>/dev/null | grep -aoE "subproblem_service_id=$CHILD_A; policy=[a-z]+; source=[a-z_]+" | head -1)
if printf '%s' "$resolved" | grep -q 'policy=substitute'; then
  ok "policy: $resolved -- Substitute, the price path's default: DIP priced the block locally"
else
  bad "policy: no Substitute resolution record for $CHILD_A (got '$resolved')"
fi

#--------------------------------------------------------------------------
# 5. THE TERMINAL INVARIANT. A block that failed made no claim: nothing is
#    settled for it, no rider is sent to it, and the control's claim is.
#--------------------------------------------------------------------------
echo "      --- RECORDED: every certification event ---"
cert_events | sed 's/^/        /'
if ! cert_event_present "$CHILD_A" "$ORACLE_ROUND" certified_at_terminal; then
  ok "child A: NO certified_at_terminal at round $ORACLE_ROUND -- a failed block has no claim and silence settles nothing"
else
  bad "child A: certified_at_terminal at round $ORACLE_ROUND on a block that reported a failure"
fi
if ! cert_event_present "$CHILD_A" "$ORACLE_ROUND" terminal_skip; then
  ok "child A: NO terminal_skip claim at round $ORACLE_ROUND -- the block is absent from certK1 (no reply, no claim)"
else
  bad "child A: a terminal_skip claim at round $ORACLE_ROUND on a block that gave no reply"
fi
rider_a=$(countre "$RMP_ERR" "phase=rider_publish; round=$ORACLE_ROUND; block=$BLOCK_A; subproblem_service_id=$CHILD_A;")
if [ "$rider_a" = 0 ]; then
  ok "child A: NO rider issued at round $ORACLE_ROUND -- there was no claim to certify"
else
  bad "child A: $rider_a rider(s) issued at round $ORACLE_ROUND to a block with no claim"
fi
if cert_event_present "$CHILD_B" "$ORACLE_ROUND" certified_at_terminal; then
  ok "control child B: certified_at_terminal at round $ORACLE_ROUND -- its claim was intercepted and settled as on pfe006-debt"
else
  bad "control child B: no certified_at_terminal at round $ORACLE_ROUND"
fi

# THE SETTLEMENT STAMP, as measured: the round IS
# stamped a settled terminal -- claims=4 (the failed block's round-7 claim does
# not exist), certified_at_terminal=1 (the control's), the residual debt the
# three interior skips of pfe006-debt -- because DIP's exact local pricing of
# the failed block (the CBC fallback) found nothing improving; the stamp counts
# only the claims that exist. Pinned as measured; whether a stamp should fire
# on a round a policy block answered by substitution is not decided by this
# lane.
settle="$(grep -aoE 'event=terminal_settle[^"]*' "$RMP_ERR" 2>/dev/null | head -1)"
echo "      --- RECORDED: the settlement stamp ---"
echo "        ${settle:-<none>}"
if printf '%s' "$settle" | grep -qE "^event=terminal_settle; round=$ORACLE_ROUND; claims=4; certified_inline=0; skipped=4; certified_at_terminal=1; "; then
  ok "settlement: terminal_settle at round $ORACLE_ROUND with claims=4, skipped=4, certified_at_terminal=1 -- the failed block counted as no claim, the control's settled"
else
  bad "settlement: '$settle' (expected terminal_settle at round $ORACLE_ROUND with claims=4; certified_inline=0; skipped=4; certified_at_terminal=1)"
fi
if printf '%s' "$settle" | grep -qF "residual=$CHILD_A@4,$CHILD_A@5,$CHILD_A@6"; then
  ok "settlement: residual debt $CHILD_A@4,$CHILD_A@5,$CHILD_A@6 -- pfe006-debt's three interior skips, untouched by the failure"
else
  bad "settlement: residual debt not pfe006-debt's (got '$settle')"
fi
nosol="$(grep -aoE 'event=no_solution; block=[0-9]+; subproblem_service_id=[0-9]+; cause=[a-z_]+; round=[0-9]+; iteration=[0-9]+' "$RMP_ERR" 2>/dev/null)"
if [ "$(printf '%s\n' "$nosol" | grep -c .)" = 1 ] && printf '%s' "$nosol" | grep -qF "event=no_solution; block=$BLOCK_A; subproblem_service_id=$CHILD_A; cause=reported_failure; round=$ORACLE_ROUND; iteration=$ORACLE_ITERATION"; then
  ok "master: ONE no_solution record -- block $BLOCK_A, $CHILD_A, cause=reported_failure, round $ORACLE_ROUND, iteration $ORACLE_ITERATION"
else
  bad "master: no_solution record(s) '$nosol' (expected exactly one: block $BLOCK_A, $CHILD_A, cause=reported_failure, round $ORACLE_ROUND, iteration $ORACLE_ITERATION)"
fi

#--------------------------------------------------------------------------
# 6. THE CAMPAIGN'S END, BY NAME -- as measured:
#    DIP's local CBC pricing of the failed block found nothing improving, the
#    campaign ended at z* on round 7 with the block's degradation NAMED --
#    substitutedBlocks one entry (cause reported_failure, mechanism
#    dip_cbc_fallback, policy substitute, firstRound 7), pricing mixed, the
#    DEGRADED line on the master's stdout -- and, as a campaign that finishes
#    over a stand-in, it claims no proof: status feasible, exit 10. Never a
#    wrong answer believed: another objective is a FAIL.
#--------------------------------------------------------------------------
status="$(jsonval "$RESULTS" status)"
objective="$(jsonval "$RESULTS" objectiveValue)"
pricing="$(jsonval "$RESULTS" provenance.pricing)"
echo "      --- RECORDED: status=$status objective=$objective pricing=$pricing app_exit=$APP_EXIT ---"
envelope_errors | sed 's/^/        serviceError: /'

# over a stand-in for the failed block the campaign claims no proof of the original problem: it ends feasible, exit 10
if [ "$APP_EXIT" = "10" ]; then
  ok "app exit: 10 -- the campaign completed with one block priced on a stand-in, and claims no proof"
else
  bad "app exit: '$APP_EXIT' (expected 10, the end over a stand-in)"
fi
substituted="$(python3 - "$RESULTS" <<'PYEOF' 2>/dev/null
import json, sys
try:
    doc = json.load(open(sys.argv[1]))
except Exception:
    sys.exit(0)
for s in ((doc.get("overall") or {}).get("provenance") or {}).get("substitutedBlocks") or []:
    print("%s:%s:%s:%s:%s" % (s.get("subproblemServiceId"), s.get("cause"), s.get("mechanism"), s.get("policy"), s.get("firstRound")))
PYEOF
)"
echo "      --- RECORDED: substitutedBlocks (service:cause:mechanism:policy:firstRound) ---"
printf '%s\n' "$substituted" | sed 's/^/        /'
if [ "$substituted" = "$CHILD_A:reported_failure:dip_cbc_fallback:substitute:$ORACLE_ROUND" ]; then
  ok "envelope: ONE substituted block -- $CHILD_A, cause reported_failure, mechanism dip_cbc_fallback, policy substitute, from round $ORACLE_ROUND"
else
  bad "envelope: substitutedBlocks '$substituted' (expected exactly $CHILD_A:reported_failure:dip_cbc_fallback:substitute:$ORACLE_ROUND)"
fi
if [ "$(count "$WORKDIR/rmp.out" "DEGRADED: block $BLOCK_A was priced locally (degraded) because subproblem service $CHILD_A returned reported_failure")" -ge 1 ]; then
  ok "master stdout: the DEGRADED line names block $BLOCK_A, service $CHILD_A and the cause reported_failure"
else
  bad "master stdout: no DEGRADED line naming block $BLOCK_A / $CHILD_A / reported_failure"
fi
# over a stand-in for the failed block the campaign claims no proof: feasible, never optimal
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
if [ -n "$objective" ] && python3 -c "
import sys
sys.exit(0 if abs(float('$objective') - float('$ORACLE_OBJECTIVE')) <= float('$TOLERANCE') else 1)" 2>/dev/null; then
  ok "envelope objective: $objective (ORACLE $ORACLE_OBJECTIVE +/-$TOLERANCE) -- the right answer, with the failed block priced locally"
else
  bad "envelope objective: '$objective' (ORACLE $ORACLE_OBJECTIVE +/-$TOLERANCE) -- NEVER a wrong answer believed"
fi
if [ "$pricing" = "mixed" ]; then
  ok "envelope provenance: pricing = mixed -- the failed block was priced locally, the other over the wire"
else
  bad "envelope provenance: pricing = '$pricing' (expected mixed)"
fi

#--------------------------------------------------------------------------
# 7. No state machine rejected anything: the failure is an ordinary row.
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
  echo "ASSERT PASS  (pfe006-k1-fail) -- $PASS check(s)"
  exit 0
fi
echo "ASSERT FAIL  (pfe006-k1-fail) -- $PASS passed, $FAIL failed"
exit 1
