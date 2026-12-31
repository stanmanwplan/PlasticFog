#!/usr/bin/env bash
#
# assert_pfe006_rider_candidate.sh -- A RIDER WHOSE CANDIDATE SOLVE FAILED IS STILL CERTIFIED.
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# Usage:
#   assert_pfe006_rider_candidate.sh <workdir>
#
# WHAT THIS LANE IS FOR.
#
# A certify rider forces the certification whatever the candidate's solve did
# (docs/design/speculative_farming.md): the certifier's answer replaces the
# round's answer, so a candidate engine that FAILED on the rider's request is
# no reason to answer the rider with a failure. No other lane makes a
# candidate fail at a rider. This one does, by the chaos flag
# fail_rider_candidate on child A's launch line alone: on every request that
# carries a rider, child A's candidate answer is discarded as a failed solve
# where its verdict is first read.
#
# THE CONFIGURATION.
#
#   Pf_e006_debt.problem.json     pfe006-debt's own document, untouched:
#                                 terminal_only on BOTH children, K = 1
#   PF_PRICING_FORCE_UNPROVEN=10058,10048
#                                 both children's claims ledgerable at all
#   PF_CHAOS=fail_rider_candidate on sub1 (10058) only; child B is the control
#
# THE ORACLES, the product's records, never the fault's own line alone:
#
#   the fault fired on child A   once at EACH rider the master sent it (the
#                                iterations its rider_publish records carry),
#                                and never on child B
#   child A went to its          one PF_LEAF_PRICE event=candidate_failed_on_rider
#   certifier each time          ... next=certifier beside each application
#   every rider is answered     rider_reply filled for child A at the terminal
#                                round and at the round priced after it; NO
#                                rider_timeout, NO reported failure routed, no
#                                failed solve recorded by child A
#   the envelope                 serviceErrors empty
#   AND pfe006-debt's own        assert_pfe006_debt.sh, every oracle of it, on
#   oracles                      this run's records: a failed candidate changes
#                                WHICH ENGINE answered the rider, never what
#                                the answer is
#
# Exit status: 0 PASS, 1 FAIL.

set -uo pipefail

WORKDIR="${1:-}"
[ -n "$WORKDIR" ] && [ -d "$WORKDIR" ] || { echo "assert_pfe006_rider_candidate.sh: workdir missing" >&2; exit 1; }

# The terminal round and the round the campaign prices after it (assert_pfe006_debt.sh: ORACLE_ROUNDS).
ORACLE_ROUND=7
ORACLE_ROUNDS=8

CHILD_A=10058
CHILD_B=10048

PASS=0
FAIL=0
ok()  { echo "PASS  $*"; PASS=$((PASS + 1)); }
bad() { echo "FAIL  $*"; FAIL=$((FAIL + 1)); }

RESULTS="$WORKDIR/app/results.json"
RMP_ERR="$WORKDIR/rmp.err"
SUB_A_ERR="$WORKDIR/sub1.err"
SUB_A_OUT="$WORKDIR/sub1.out"
SUB_B_ERR="$WORKDIR/sub2.err"
SUB_B_OUT="$WORKDIR/sub2.out"

count() { pf_c=$(grep -acF -- "$2" "$1" 2>/dev/null); [ -n "$pf_c" ] || pf_c=0; printf '%s' "$pf_c"; }

rider_publish_iterations() {   # $1 service id -> the iteration of each rider the master sent it, first issues and re-issues
  grep -aoE 'phase=rider_(publish|reissue); round=[0-9]+; block=[0-9]+; subproblem_service_id=[0-9]+; iteration=[0-9]+; outcome=sent' "$RMP_ERR" 2>/dev/null \
    | grep -aF "subproblem_service_id=$1;" | grep -aoE 'iteration=[0-9]+' | sed 's/iteration=//'
}
rider_reply_outcomes() {   # $1 service id -> "round:outcome" lines
  grep -aoE 'phase=rider_reply; round=[0-9]+; block=[0-9]+; subproblem_service_id=[0-9]+; iteration=[0-9]+; outcome=[a-z_]+' "$RMP_ERR" 2>/dev/null \
    | grep -aF "subproblem_service_id=$1;" | sed -E 's/^phase=rider_reply; round=([0-9]+);.*outcome=([a-z_]+)$/\1:\2/'
}
timeout_count() {
  grep -aoE 'event=rider_timeout; [^"]*' "$RMP_ERR" 2>/dev/null | grep -acF "subproblem_service_id=$1;"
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

echo "---- pfe006-rider-candidate  A RIDER WHOSE CANDIDATE SOLVE FAILED IS STILL CERTIFIED (fail_rider_candidate on $CHILD_A) ----"

#--------------------------------------------------------------------------
# 0. THE HOOKS ARE THE ONES THIS LANE CLAIMS.
#--------------------------------------------------------------------------
if [ "${PF_PRICING_FORCE_UNPROVEN:-}" = "$CHILD_A,$CHILD_B" ]; then
  ok "hook: PF_PRICING_FORCE_UNPROVEN=$CHILD_A,$CHILD_B -- both children's claims are ledgerable at all"
else
  bad "hook: PF_PRICING_FORCE_UNPROVEN='${PF_PRICING_FORCE_UNPROVEN:-<unset>}' (expected $CHILD_A,$CHILD_B)"
fi
if [ -z "${PF_PRICING_FORCE_RIDER_STALL:-}" ]; then
  ok "hook: PF_PRICING_FORCE_RIDER_STALL unset -- nothing withholds a rider's reply on this lane"
else
  bad "hook: PF_PRICING_FORCE_RIDER_STALL='${PF_PRICING_FORCE_RIDER_STALL}' is set on this lane"
fi

#--------------------------------------------------------------------------
# 1. THE FAULT FIRED on child A at each rider the master sent it, never on child B.
#--------------------------------------------------------------------------
riders_a="$(rider_publish_iterations "$CHILD_A" | tr '\n' ' ' | sed 's/ $//')"
riders_a_count="$(rider_publish_iterations "$CHILD_A" | wc -l | tr -d ' ')"
applied_a=$(count "$SUB_A_ERR" "chaos=fail_rider_candidate applied arg=")
applied_b=$(count "$SUB_B_ERR" "chaos=fail_rider_candidate applied")
echo "      --- RECORDED: the riders the master sent child A, by iteration: ${riders_a:-<none>} ---"
if [ "$riders_a_count" -ge 1 ] 2>/dev/null && [ "$applied_a" = "$riders_a_count" ] && [ "$applied_b" = 0 ]; then
  ok "the fault fired $applied_a time(s) on child A -- once for each of the $riders_a_count rider(s) the master sent it -- and never on child B"
else
  bad "the fault fired $applied_a time(s) on child A against $riders_a_count rider(s) sent it, and $applied_b on child B (expected one per rider, at least one, and 0)"
fi
each_named=1
for iter in $riders_a; do
  [ "$(count "$SUB_A_ERR" "chaos=fail_rider_candidate applied arg=$iter")" = 1 ] || each_named=0
done
if [ "$each_named" = 1 ] && [ -n "$riders_a" ]; then
  ok "each application names a rider's own iteration ($riders_a): only a request that carries a rider is touched"
else
  bad "an application's iteration is not one of the riders' ($riders_a)"
fi

#--------------------------------------------------------------------------
# 2. CHILD A WENT TO ITS CERTIFIER each time, and said so.
#--------------------------------------------------------------------------
echo "      --- RECORDED: child A's own lines about a failed candidate ---"
grep -aF "PF_LEAF_PRICE event=candidate_failed_on_rider" "$SUB_A_OUT" 2>/dev/null | sed 's/^/        /'
went_a=$(count "$SUB_A_OUT" "PF_LEAF_PRICE event=candidate_failed_on_rider")
went_next=$(grep -aF "PF_LEAF_PRICE event=candidate_failed_on_rider" "$SUB_A_OUT" 2>/dev/null | grep -acF " next=certifier")
went_b=$(count "$SUB_B_OUT" "PF_LEAF_PRICE event=candidate_failed_on_rider")
if [ "$went_a" = "$applied_a" ] && [ "$went_next" = "$applied_a" ] && [ "$applied_a" != 0 ] && [ "$went_b" = 0 ]; then
  ok "child A: $went_a candidate_failed_on_rider line(s), each next=certifier, one beside each application; none on child B"
else
  bad "child A: $went_a candidate_failed_on_rider line(s), $went_next with next=certifier, against $applied_a application(s); child B $went_b (expected equal, nonzero, and 0)"
fi
each_iter=1
for iter in $riders_a; do
  grep -aF "PF_LEAF_PRICE event=candidate_failed_on_rider" "$SUB_A_OUT" 2>/dev/null | grep -aqE " parent_iter=$iter " || each_iter=0
done
if [ "$each_iter" = 1 ] && [ -n "$riders_a" ]; then
  ok "each line carries its rider's iteration (parent_iter): the request that failed is the one that was certified"
else
  bad "a candidate_failed_on_rider line does not carry its rider's iteration ($riders_a)"
fi

#--------------------------------------------------------------------------
# 3. EVERY RIDER IS ANSWERED: no failure is routed, nothing times out.
#--------------------------------------------------------------------------
outcomes="$(rider_reply_outcomes "$CHILD_A" | tr '\n' ' ' | sed 's/ $//')"
if [ "$outcomes" = "$ORACLE_ROUND:filled $ORACLE_ROUNDS:filled" ]; then
  ok "rider_reply for child A: '$outcomes' -- the certifier's answer came back at the terminal round and at the round priced after it"
else
  bad "rider_reply for child A: '$outcomes' (expected exactly '$ORACLE_ROUND:filled $ORACLE_ROUNDS:filled')"
fi
if [ "$(timeout_count "$CHILD_A")" = 0 ] && [ "$(timeout_count "$CHILD_B")" = 0 ]; then
  ok "rider_timeout records: 0 for child A and 0 for child B -- no rider waited out its deadline"
else
  bad "rider_timeout records: $(timeout_count "$CHILD_A") for child A, $(timeout_count "$CHILD_B") for child B (expected 0 and 0)"
fi
routed=$(count "$RMP_ERR" "outcome=reported_failure_routed")
# the leaf's own record of a solve it answered with a failure (its failure action's line)
failed_a=$(count "$SUB_A_ERR" "The local subproblem solve failed; the subproblem solver manager has returned to idle.")
if [ "$routed" = 0 ] && [ "$failed_a" = 0 ]; then
  ok "NO failure: the master routed no reported failure and child A recorded no failed solve -- the rider's answer is its certifier's"
else
  bad "the master routed $routed reported failure(s) and child A recorded $failed_a failed solve(s) (expected 0 and 0): the rider was answered with a failure"
fi
errs="$(envelope_error_count)"
if [ "$errs" = "0" ]; then
  ok "envelope serviceErrors: 0 -- a certified rider leaves no structured failure behind"
else
  bad "envelope serviceErrors: $errs (expected 0)"
fi

#--------------------------------------------------------------------------
# 4. THE ANSWER IS pfe006-debt's, oracle for oracle.
#--------------------------------------------------------------------------
echo "      --- pfe006-debt's own assertions, on this run's records ---"
if "$(dirname "${BASH_SOURCE[0]}")/assert_pfe006_debt.sh" "$WORKDIR" 2>&1 | sed 's/^/        /'; [ "${PIPESTATUS[0]}" = 0 ]; then
  ok "every oracle of pfe006-debt holds: a failed candidate changed which engine answered the rider, never the answer"
else
  bad "an oracle of pfe006-debt does not hold on this run (its own lines are above)"
fi

echo "----"
if [ "$FAIL" = 0 ]; then
  echo "ASSERT PASS  (pfe006-rider-candidate) -- $PASS check(s)"
  exit 0
fi
echo "ASSERT FAIL  (pfe006-rider-candidate) -- $FAIL failure(s), $PASS pass(es)"
exit 1
