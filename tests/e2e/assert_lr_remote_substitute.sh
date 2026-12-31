#!/usr/bin/env bash
#
# assert_lr_remote_substitute.sh -- A REPORTED LEAF FAILURE, SUBSTITUTED.
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# Usage:
#   PF_SUBPROB_REPLY_TIMEOUT_SECONDS=15 assert_lr_remote_substitute.sh <workdir>
#
# WHAT THIS LANE IS FOR.
#
# The substitute twin of lr-remote-abort (assert_lr_remote_abort.sh says why
# either exists): the same document, the same infeasible child 10058, and the
# DEFAULT policy -- no PF_SUBPROB_POLICY_10058 at all -- so the master prices
# block 10058 from DIP's local copy and the campaign converges degraded.
#
# THE ORACLES.
#
#   app exit 10, status feasible      the campaign converges over a stand-in
#                                     for 10058, so it claims no proof of the
#                                     original problem.
#   objective 8.0                     the fixture's value (its README).
#   provenance.pricing mixed          one block is priced locally.
#   substitutedBlocks[0]              10058 / dip_cbc_fallback / substitute /
#                                     firstRound 1 / roundsSkipped 1 /
#                                     cause reported_failure -- substituted in
#                                     round 1 on a REPORTED failure, and not
#                                     published to in the round after, round 2,
#                                     where the campaign closes.
#   degradedBlocks[0].reason          reported_failure.
#   serviceErrors                     empty: a substituted block is not an error.
#
# Every PASS/FAIL line carries only what the assertion decided; run-to-run
# values go on indented narration lines.
#
# Exit status: 0 PASS, 1 FAIL.

set -uo pipefail

WORKDIR="${1:-}"
[ -n "$WORKDIR" ] && [ -d "$WORKDIR" ] || { echo "assert_lr_remote_substitute.sh: workdir missing" >&2; exit 1; }

CHILD=10058
# over a stand-in for 10058 the campaign claims no proof of the original problem: it ends feasible, exit 10,
# and no bound stood before its first stand-in round, so bestBound is not published
ORACLE_EXIT=10
ORACLE_STATUS="feasible"
ORACLE_OBJECTIVE="8.0"
ORACLE_PRICING="mixed"
ORACLE_REASON="reported_failure"
REPLY_TIMEOUT=15

PASS=0
FAIL=0
ok()  { echo "PASS  $*"; PASS=$((PASS + 1)); }
bad() { echo "FAIL  $*"; FAIL=$((FAIL + 1)); }

RESULTS="$WORKDIR/app/results.json"
APP_EXIT="$(cat "$WORKDIR/app_exit_code" 2>/dev/null)"

# One field of the envelope's `overall` object, by a dotted path with list
# indices (provenance.substitutedBlocks.0.cause). Prints nothing when absent.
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
    node = json.load(open(sys.argv[1])).get("overall") or {}
    for part in sys.argv[2].split("."):
        node = node.get(part) or {}
    print(len(node) if isinstance(node, list) else 0)
except Exception:
    print("none")
PYEOF
}

echo "---- lr-remote-substitute  THE LEAF ANSWERS INFEASIBLE, SUBSTITUTED (default policy on $CHILD, reply deadline ${REPLY_TIMEOUT}s) ----"

#--------------------------------------------------------------------------
# 0. THE ENVIRONMENT IS THE ONE THIS LANE CLAIMS: the DEFAULT policy, so no
#    per-block policy variable at all.
#--------------------------------------------------------------------------
if [ -z "${PF_SUBPROB_POLICY_10058+set}" ]; then
  ok "env: PF_SUBPROB_POLICY_10058 unset -- the default policy"
else
  bad "env: PF_SUBPROB_POLICY_10058='${PF_SUBPROB_POLICY_10058}' (expected unset)"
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
  ok "app exit: $APP_EXIT"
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
# THE BOUND BESIDE THE WORD. No bound stood before the first stand-in round (round 1), so this campaign publishes
# none: bestBound is absent and the envelope says so (absent=bestBound). A bound here, valid-looking or not, is one
# the master did not earn before its stand-in.
best_bound="$(envelope_field bestBound)"
if grep -qF 'absent=bestBound' <<< "$(envelope_field diagnostics)" && { [ -z "$best_bound" ] || [ "$best_bound" = "None" ] \
     || python3 -c "import sys; sys.exit(0 if float('$best_bound') == 0.0 else 1)" 2>/dev/null; }; then
  ok "envelope bestBound: absent, and the envelope says so (absent=bestBound) -- no bound stood before the first stand-in round"
else
  bad "envelope bestBound: '$best_bound' with no absent=bestBound marker (expected absent: no bound stood before the first stand-in round)"
fi

objective="$(envelope_field objectiveValue)"
if [ -n "$objective" ] && python3 -c "
import sys
sys.exit(0 if abs(float('$objective') - float('$ORACLE_OBJECTIVE')) <= 0.005 else 1)" 2>/dev/null; then
  ok "envelope objective: $ORACLE_OBJECTIVE (tolerance 0.005)"
else
  bad "envelope objective: '$objective' (ORACLE $ORACLE_OBJECTIVE, tolerance 0.005)"
fi

pricing="$(envelope_field provenance.pricing)"
if [ "$pricing" = "$ORACLE_PRICING" ]; then
  ok "provenance.pricing: $pricing -- one block was priced locally"
else
  bad "provenance.pricing: '$pricing' (expected $ORACLE_PRICING)"
fi

n_err="$(envelope_count serviceErrors)"
if [ "$n_err" = "0" ]; then
  ok "serviceErrors: none -- a substituted block is not an error"
else
  bad "serviceErrors: $n_err entries (expected 0)"
fi

#--------------------------------------------------------------------------
# 2. THE SUBSTITUTED BLOCK, field by field.
#--------------------------------------------------------------------------
echo "      --- RECORDED: provenance.substitutedBlocks ---"
echo "        $(envelope_field provenance.substitutedBlocks)"

n_sub="$(envelope_count provenance.substitutedBlocks)"
if [ "$n_sub" = "1" ]; then
  ok "substitutedBlocks: exactly one entry"
else
  bad "substitutedBlocks: $n_sub entries (expected 1)"
fi

check_sub() {
  local field="$1" want="$2" got
  got="$(envelope_field "provenance.substitutedBlocks.0.$field")"
  if [ "$got" = "$want" ]; then
    ok "substitutedBlocks[0].$field: $got"
  else
    bad "substitutedBlocks[0].$field: '$got' (expected $want)"
  fi
}
check_sub subproblemServiceId "$CHILD"
check_sub mechanism           dip_cbc_fallback
check_sub policy              substitute
check_sub firstRound          1
# the master meets the oracle's integer bound (8) at round 2, gap 0, so the campaign closes there: the
# substituted block is skipped in the one round after its first
check_sub roundsSkipped       1
check_sub cause               "$ORACLE_REASON"

#--------------------------------------------------------------------------
# 3. THE DEGRADED BLOCK.
#--------------------------------------------------------------------------
reason="$(envelope_field degradedBlocks.0.reason)"
dsid="$(envelope_field degradedBlocks.0.subproblemServiceId)"
if [ "$reason" = "$ORACLE_REASON" ] && [ "$dsid" = "$CHILD" ]; then
  ok "degradedBlocks[0]: $CHILD reason $reason"
else
  bad "degradedBlocks[0]: '$dsid' reason '$reason' (expected $CHILD $ORACLE_REASON)"
fi

echo "----"
if [ "$FAIL" = 0 ]; then
  echo "ASSERT PASS  (lr-remote-substitute) -- $PASS check(s)"
  exit 0
fi
echo "ASSERT FAIL  (lr-remote-substitute) -- $FAIL failure(s), $PASS pass(es)"
exit 1
