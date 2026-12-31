#!/usr/bin/env bash
#
# assert_pfe006_stale_caught.sh -- THE SAME LIE, CAUGHT.
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# Usage:
#   assert_pfe006_stale_caught.sh <workdir>
#
# WHAT THIS LANE IS FOR, and it is the COMPANION to
# pfe006-rider-unsettled-false. Same fixture, same lie, NO stall.
#
# The only lie that can move the answer is a NON-IMPROVING POINT -- the hook's
# `:stale` arm -- because an empty vector leaves the block out of
# blocksAnswered and DIP re-prices it with its own CBC. pfe006-escalate's lie
# is an empty vector, which never could have cost the answer; this lane shows
# the certification path catching a lie that COULD.
#
# This lane is that demonstration, and it is the honest half of the pair:
#
#   pfe006-rider-unsettled-false   lie + stall -> the run ENDS, nothing is claimed
#   pfe006-stale-caught            lie alone   -> the certifier ANSWERS, the
#                                                 `audit_fail` FIRES, the run escalates, and
#                                                 the answer is RIGHT
#
# Without this lane the pair would only show that a silenced certifier stops a
# run; with it, the pair shows that the mechanism's normal behaviour is to CATCH
# the lie and recover the optimum.
#
# THE CONFIGURATION.
#
#   Pf_e006_debt.problem.json      UNCHANGED.
#   PF_PRICING_FORCE_UNPROVEN=10058,10048
#   PF_PRICING_FORCE_FALSE_EMPTY=10048:from=5:stale
#                                  the identical lie the -false lane tells.
#   NO PF_PRICING_FORCE_RIDER_STALL and that absence IS the lane.
#
# THE ORACLES.
#
#   `audit_failures` >= 1           a certification FOUND an improving column
#                                   where the claim said there is none.
#   escalated = 1                   and the run's remainder moved to
#                                   rider-on-every-claim.
#   objective -61.0                 THE ANSWER IS RECOVERED. The withheld column
#                                   came back through the certifier, so the run
#                                   converges on the true optimum -- which is what
#                                   the whole mechanism is for.
#   status feasible, exit 10        and it claims only what it can prove: the
#                                   leaves' own answers stay unproven after
#                                   the re-ask, so the proof is withheld.
#
# Exit status: 0 PASS, 1 FAIL.

set -uo pipefail

WORKDIR="${1:-}"
[ -n "$WORKDIR" ] && [ -d "$WORKDIR" ] || { echo "assert_pfe006_stale_caught.sh: workdir missing" >&2; exit 1; }

ORACLE_OBJECTIVE="-61.0"
ORACLE_TOL="0.005"
# both children's answers stay unproven after the re-ask, so the campaign's proof is withheld: it ends feasible, exit 10
ORACLE_EXIT=10

CHILD_A=10058
CHILD_B=10048      # the liar, with no stall to hide behind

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

echo "---- pfe006-stale-caught  A LIE THAT COULD HAVE MOVED THE ANSWER, CAUGHT BY THE CERTIFIER ----"

#--------------------------------------------------------------------------
# 0. THE HOOKS, AND THE ONE THAT MUST BE ABSENT.
#--------------------------------------------------------------------------
if [ "${PF_PRICING_FORCE_FALSE_EMPTY:-}" = "$CHILD_B:from=5:stale" ]; then
  ok "hook: PF_PRICING_FORCE_FALSE_EMPTY=$CHILD_B:from=5:stale -- the identical lie pfe006-rider-unsettled-false tells"
else
  bad "hook: PF_PRICING_FORCE_FALSE_EMPTY='${PF_PRICING_FORCE_FALSE_EMPTY:-<unset>}' (expected $CHILD_B:from=5:stale)"
fi

if [ -z "${PF_PRICING_FORCE_RIDER_STALL:-}" ]; then
  ok "hook: PF_PRICING_FORCE_RIDER_STALL is NOT set -- the certifier is free to answer, and that absence IS this lane"
else
  bad "hook: PF_PRICING_FORCE_RIDER_STALL='$PF_PRICING_FORCE_RIDER_STALL' -- it must NOT be set on this lane"
fi

if [ "${PF_PRICING_FORCE_UNPROVEN:-}" = "$CHILD_A,$CHILD_B" ]; then
  ok "hook: PF_PRICING_FORCE_UNPROVEN=$CHILD_A,$CHILD_B"
else
  bad "hook: PF_PRICING_FORCE_UNPROVEN='${PF_PRICING_FORCE_UNPROVEN:-<unset>}' (expected $CHILD_A,$CHILD_B)"
fi

#--------------------------------------------------------------------------
# 1. THE LIE FIRED, and it is the DANGEROUS kind.
#--------------------------------------------------------------------------
stale_fires="$(grep -acE "subproblem_service_id=$CHILD_B;.*hook=PF_PRICING_FORCE_FALSE_EMPTY; lie=stale" "$WORKDIR"/sub*.err 2>/dev/null | awk -F: '{s+=$NF} END {print s+0}')"
if [ "${stale_fires:-0}" -ge 1 ]; then
  ok "the STALE lie fired: $stale_fires record(s) on child B -- a non-improving POINT, the only lie F3 says can move the answer"
else
  bad "no lie=stale record for child B -- there is no dangerous lie in this run to catch"
fi

#--------------------------------------------------------------------------
# 2. THE CERTIFIER CATCHES IT.
#--------------------------------------------------------------------------
echo "      --- RECORDED: every certification event ---"
cert_events | sed 's/^/        /'

audit_events="$(cert_events | grep -ac 'event=audit_fail' 2>/dev/null)"; [ -n "$audit_events" ] || audit_events=0
if [ "$audit_events" -ge 1 ]; then
  ok "audit_fail events: $audit_events (>= 1) -- a certification FOUND an improving column where the claim said there was none"
else
  bad "audit_fail events: 0 -- the lie was NOT caught, so nothing was tested"
fi

b_audits="$(cert_rounds_for "$CHILD_B" audit_fail)"
if [ -n "$b_audits" ]; then
  ok "the audit failures are child B's, at round(s) $(printf '%s' "$b_audits" | tr '\n' ' ')-- the LYING child, and it is named"
else
  bad "no audit_fail for child B -- the audit fired against the wrong child, or not at all"
fi

a_audits="$(cert_rounds_for "$CHILD_A" audit_fail)"
if [ -z "$a_audits" ]; then
  ok "control child A: ZERO audit failures -- it tells the truth and is not accused"
else
  bad "control child A: audit_fail at round(s) $(printf '%s' "$a_audits" | tr '\n' ' ') -- the honest child was accused"
fi

#--------------------------------------------------------------------------
# 3. THE RUN ESCALATED.
#--------------------------------------------------------------------------
stamp="$(settle_stamps | tail -1)"
echo "      --- RECORDED: the settlement stamp ---"
printf '        %s\n' "${stamp:-<none>}"

if [ -n "$stamp" ]; then
  ok "a settlement stamp exists -- the run reached a TRUE terminal"
  esc="$(field_of "$stamp" escalated)"
  if [ "$esc" = "1" ]; then
    ok "escalated: 1 -- the run's remainder moved to rider-on-every-claim, with no further draws"
  else
    bad "escalated: '$esc' (expected 1) -- an audit failure fired and the run did not escalate"
  fi
  af="$(field_of "$stamp" audit_failures)"
  if [ -n "$af" ] && [ "$af" -ge 1 ]; then
    ok "audit_failures in the stamp: $af (>= 1)"
  else
    bad "audit_failures in the stamp: '$af' (expected >= 1)"
  fi
else
  bad "NO settlement stamp -- the run never reached a settled terminal"
fi

#--------------------------------------------------------------------------
# 4. THE ANSWER IS RECOVERED. This is the half the -false lane cannot show.
#--------------------------------------------------------------------------
status="$(envelope_field status)"
objective="$(envelope_field objectiveValue)"
proof="$(document_proof_word "$RESULTS")"
echo "      --- RECORDED: status=$status objectiveValue=$objective proofStatus=$proof ---"

# both children's answers stay unproven after the re-ask, so the campaign's proof is withheld: feasible, never optimal
if [ "$status" = "feasible" ]; then
  ok "envelope status: feasible"
else
  bad "envelope status: '$status' (expected feasible)"
fi
# the document's word for an answer that is published without a proof
if [ "$proof" = "unproven" ]; then
  ok "document proofStatus: unproven -- the answer is published and no proof of it is claimed"
else
  bad "document proofStatus: '$proof' (expected unproven)"
fi
# THE BOUND BESIDE THE WORD: a campaign whose proof is withheld publishes a bestBound that is valid or none. When
# present it may not exceed the optimum (minimisation); when absent the envelope says so (absent=bestBound).
best_bound="$(envelope_field bestBound)"
if [ -n "$best_bound" ] && [ "$best_bound" != "None" ]; then
  if python3 -c "
import sys
v = float('$best_bound'); sys.exit(0 if abs(v) < 1.0e30 and v <= float('$ORACLE_OBJECTIVE') + float('$ORACLE_TOL') else 1)" 2>/dev/null; then
    ok "envelope bestBound: $best_bound -- a valid bound, not above the ORACLE $ORACLE_OBJECTIVE (+$ORACLE_TOL)"
  else
    bad "envelope bestBound: '$best_bound' is above the ORACLE $ORACLE_OBJECTIVE (+$ORACLE_TOL), or is not a value in hand (|bound| >= 1e30) -- not a valid bound"
  fi
elif envelope_field diagnostics | grep -qF 'absent=bestBound'; then
  ok "envelope bestBound: absent, and the envelope says so (absent=bestBound)"
else
  bad "envelope bestBound: absent, and no diagnostic says so (expected absent=bestBound)"
fi

if [ "$(near "$objective" "$ORACLE_OBJECTIVE" "$ORACLE_TOL")" = "1" ]; then
  ok "envelope objective: $objective (ORACLE $ORACLE_OBJECTIVE +/-$ORACLE_TOL) -- THE WITHHELD COLUMN CAME BACK THROUGH THE CERTIFIER"
else
  bad "envelope objective: '$objective' (ORACLE $ORACLE_OBJECTIVE +/-$ORACLE_TOL) -- the lie moved the answer"
fi

if [ "$APP_EXIT" = "$ORACLE_EXIT" ]; then
  ok "app exit: $APP_EXIT -- the run completes; its proof is withheld, because the leaves' own answers stay unproven"
else
  bad "app exit: '$APP_EXIT' (ORACLE $ORACLE_EXIT)"
fi

n_entries="$(envelope_errors | grep -ac 'code=' 2>/dev/null)"; [ -n "$n_entries" ] || n_entries=0
if [ "$n_entries" = "0" ]; then
  ok "envelope: ZERO serviceErrors -- a caught lie is not a failed run"
else
  bad "envelope: $n_entries serviceErrors entry/entries: $(envelope_errors | tr '\n' ' ')"
fi

if [ -z "$(unsettled_records)" ]; then
  ok "NO terminal_unsettled record -- the arm has nothing to fire on when every rider answers"
else
  bad "a terminal_unsettled record exists on a run whose every rider answered: $(unsettled_records | tail -1)"
fi

#--------------------------------------------------------------------------
# 5. NO NEW STATE.
#--------------------------------------------------------------------------
no_rejected_commands

echo "----"
if [ "$FAIL" = 0 ]; then
  echo "ASSERT PASS  (pfe006-stale-caught) -- $PASS check(s)"
  exit 0
fi
echo "ASSERT FAIL  (pfe006-stale-caught) -- $FAIL failure(s), $PASS pass(es)"
exit 1
