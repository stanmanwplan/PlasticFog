#!/usr/bin/env bash
#
# assert_lr_remote_abort.sh -- A REPORTED LEAF FAILURE, ROUTED TO ABORT.
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# Usage:
#   PF_SUBPROB_POLICY_10058=abort PF_SUBPROB_REPLY_TIMEOUT_SECONDS=15 \
#     assert_lr_remote_abort.sh <workdir>
#
# WHAT THIS LANE IS FOR.
#
# It routes a REPORTED failure -- a leaf that answers, but with an unusable
# answer -- end to end: the remote arm of tests/fixtures/lr/local_fail under
# the abort policy, run by run_engines.sh through
# tests/e2e/run_document.sh (the document is all-inline, which
# run_constellation() cannot stage).
#
# THE CONFIGURATION, and every part of it is load-bearing.
#
#   remote_infeasible.problem.json    child 10058 is a subproblem SERVICE whose
#                                     staged unit is infeasible (card = 1 makes
#                                     its row `== 3`); child 10048 answers
#                                     normally, so the run fails for one reason
#                                     in one place (the fixture's README).
#   PF_SUBPROB_POLICY_10058=abort     the policy for that one block.
#   PF_SUBPROB_REPLY_TIMEOUT_SECONDS=15
#                                     the reply deadline. The leaf's
#                                     failure REACHES the master as a reported
#                                     failure, so the decision is made inside
#                                     this deadline and never by it.
#
# THE ORACLES, each a statement of the mechanism rather than a number read off
# a previous run.
#
#   app exit 9                        exit_ServiceFailure.
#   status error                      abort ends the run.
#   serviceErrors[0]                  code solver.invalid_result,
#                                     scope subproblem:10058, origin 10058, and
#                                     the policy and its SOURCE in the detail.
#   degradedBlocks[0].reason          reported_failure -- the peer answered and
#                                     the answer is unusable.
#   the decision inside 15 s          a BOUND on the detail's waited_ms: the
#                                     reply deadline did not decide this run.
#                                     The measured waited_ms is narration.
#
# Every PASS/FAIL line carries only what the assertion decided; run-to-run
# values go on indented narration lines.
#
# Exit status: 0 PASS, 1 FAIL.

set -uo pipefail

WORKDIR="${1:-}"
[ -n "$WORKDIR" ] && [ -d "$WORKDIR" ] || { echo "assert_lr_remote_abort.sh: workdir missing" >&2; exit 1; }

CHILD=10058
ORACLE_EXIT=9
ORACLE_STATUS="error"
ORACLE_CODE="solver.invalid_result"
ORACLE_SCOPE="subproblem:$CHILD"
ORACLE_POLICY="policy=abort; source=env:PF_SUBPROB_POLICY_$CHILD"
ORACLE_REASON="reported_failure"
REPLY_TIMEOUT=15

PASS=0
FAIL=0
ok()  { echo "PASS  $*"; PASS=$((PASS + 1)); }
bad() { echo "FAIL  $*"; FAIL=$((FAIL + 1)); }

RESULTS="$WORKDIR/app/results.json"
APP_EXIT="$(cat "$WORKDIR/app_exit_code" 2>/dev/null)"

# One field of the envelope's `overall` object, by a dotted path with list
# indices (serviceErrors.0.code). Prints nothing when the path is absent.
envelope_field() {
  python3 - "$RESULTS" "$1" <<'PYEOF' 2>/dev/null
import json, sys
try:
    node = json.load(open(sys.argv[1])).get("overall") or {}
    for part in sys.argv[2].split("."):
        node = node[int(part)] if isinstance(node, list) else node[part]
except Exception:
    sys.exit(0)
print(node if not isinstance(node, (dict, list)) else json.dumps(node, sort_keys=True))
PYEOF
}

envelope_count() {
  python3 - "$RESULTS" "$1" <<'PYEOF' 2>/dev/null
import json, sys
try:
    print(len((json.load(open(sys.argv[1])).get("overall") or {}).get(sys.argv[2]) or []))
except Exception:
    print("none")
PYEOF
}

echo "---- lr-remote-abort  THE LEAF ANSWERS INFEASIBLE, ROUTED TO ABORT (policy abort on $CHILD, reply deadline ${REPLY_TIMEOUT}s) ----"

#--------------------------------------------------------------------------
# 0. THE ENVIRONMENT IS THE ONE THIS LANE CLAIMS. Evidence from a run whose
#    environment the lane did not check is evidence about an unknown run.
#--------------------------------------------------------------------------
if [ "${PF_SUBPROB_POLICY_10058:-}" = "abort" ]; then
  ok "env: PF_SUBPROB_POLICY_10058=abort"
else
  bad "env: PF_SUBPROB_POLICY_10058='${PF_SUBPROB_POLICY_10058:-<unset>}' (expected abort)"
fi

if [ "${PF_SUBPROB_REPLY_TIMEOUT_SECONDS:-}" = "$REPLY_TIMEOUT" ]; then
  ok "env: PF_SUBPROB_REPLY_TIMEOUT_SECONDS=$REPLY_TIMEOUT"
else
  bad "env: PF_SUBPROB_REPLY_TIMEOUT_SECONDS='${PF_SUBPROB_REPLY_TIMEOUT_SECONDS:-<unset>}' (expected $REPLY_TIMEOUT)"
fi

#--------------------------------------------------------------------------
# 1. THE EXIT AND THE ENVELOPE.
#--------------------------------------------------------------------------
if [ "$APP_EXIT" = "$ORACLE_EXIT" ]; then
  ok "app exit: $APP_EXIT (ORACLE 9 = exit_ServiceFailure)"
else
  bad "app exit: '$APP_EXIT' (ORACLE $ORACLE_EXIT)"
fi

if [ -f "$RESULTS" ]; then
  ok "results document: present at app/results.json"
else
  bad "results document: missing at app/results.json"
fi

status="$(envelope_field status)"
if [ "$status" = "$ORACLE_STATUS" ]; then
  ok "envelope status: $status"
else
  bad "envelope status: '$status' (expected $ORACLE_STATUS)"
fi

#--------------------------------------------------------------------------
# 2. THE ONE SERVICE ERROR, field by field.
#--------------------------------------------------------------------------
echo "      --- RECORDED: every serviceError in the envelope ---"
envelope_field serviceErrors | python3 -c "
import json, sys
try:
    errs = json.load(sys.stdin)
except Exception:
    errs = []
for e in errs:
    print('        code=%s scope=%s origin=%s detail=%s' % (e.get('code'), e.get('scope'), e.get('originServiceId'), e.get('detail')))
" 2>/dev/null

n_err="$(envelope_count serviceErrors)"
if [ "$n_err" = "1" ]; then
  ok "serviceErrors: exactly one entry -- one leaf failure is routed once"
else
  bad "serviceErrors: $n_err entries (expected 1)"
fi

code="$(envelope_field serviceErrors.0.code)"
if [ "$code" = "$ORACLE_CODE" ]; then
  ok "serviceErrors[0].code: $code -- the leaf REPORTED its failure"
else
  bad "serviceErrors[0].code: '$code' (expected $ORACLE_CODE)"
fi

scope="$(envelope_field serviceErrors.0.scope)"
if [ "$scope" = "$ORACLE_SCOPE" ]; then
  ok "serviceErrors[0].scope: $scope"
else
  bad "serviceErrors[0].scope: '$scope' (expected $ORACLE_SCOPE)"
fi

origin="$(envelope_field serviceErrors.0.originServiceId)"
if [ "$origin" = "$CHILD" ]; then
  ok "serviceErrors[0].originServiceId: $origin"
else
  bad "serviceErrors[0].originServiceId: '$origin' (expected $CHILD)"
fi

detail="$(envelope_field serviceErrors.0.detail)"
if printf '%s' "$detail" | grep -qF "$ORACLE_POLICY"; then
  ok "serviceErrors[0].detail: names the policy and its source -- $ORACLE_POLICY"
else
  bad "serviceErrors[0].detail: does not carry '$ORACLE_POLICY'"
fi

#--------------------------------------------------------------------------
# 3. THE DEGRADED BLOCK.
#--------------------------------------------------------------------------
reason="$(envelope_field degradedBlocks.0.reason)"
dsid="$(envelope_field degradedBlocks.0.subproblemServiceId)"
if [ "$reason" = "$ORACLE_REASON" ] && [ "$dsid" = "$CHILD" ]; then
  ok "degradedBlocks[0]: $CHILD reason $reason -- the peer answered and the answer was unusable"
else
  bad "degradedBlocks[0]: '$dsid' reason '$reason' (expected $CHILD $ORACLE_REASON)"
fi

#--------------------------------------------------------------------------
# 4. THE DECISION IS NOT THE DEADLINE'S. A bound, never the measurement.
#--------------------------------------------------------------------------
waited="$(printf '%s' "$detail" | grep -oE '(^|; )waited_ms=-?[0-9]+' | head -1 | sed -E 's/^(; )?waited_ms=//')"
echo "        measured: waited_ms=${waited:-<absent>}"
if [ -n "$waited" ] && [ "$waited" -ge 0 ] && [ "$waited" -lt $((REPLY_TIMEOUT * 1000)) ]; then
  ok "decision: made inside the ${REPLY_TIMEOUT}s reply deadline -- the failure was reported, not waited out"
else
  bad "decision: waited_ms '${waited:-<absent>}' is not inside the ${REPLY_TIMEOUT}s reply deadline"
fi

echo "----"
if [ "$FAIL" = 0 ]; then
  echo "ASSERT PASS  (lr-remote-abort) -- $PASS check(s)"
  exit 0
fi
echo "ASSERT FAIL  (lr-remote-abort) -- $FAIL failure(s), $PASS pass(es)"
exit 1
