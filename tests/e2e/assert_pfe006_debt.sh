#!/usr/bin/env bash
#
# assert_pfe006_debt.sh -- the pfe006 DEFERRED-CERTIFICATION assertions.
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# Usage:
#   assert_pfe006_debt.sh <workdir>
#
# WHAT THIS LANE IS FOR.
#
# It is the lane that EARNS the retirement of ratchet entry S2. It submits
# pfe006's terminal_only variant -- solver.guarantee.certification.policy with
# mode 'terminal_only' and seed 20260816 on BOTH children -- and asserts that
# it is accepted and executed rather than refused at submit with
# solver.certification_mode_not_executed and pf_App exit 4.
#
# THE CONFIGURATION IS PINNED, and both halves matter.
#
#   PF_PRICING_FORCE_UNPROVEN=10058,10048
#                                 BOTH children unproven. Both bind highs, which
#                                 reports caps().proofStatuses TRUE, so without
#                                 the hook every emptiness claim here would be
#                                 PROVEN BY ITS OWN ENGINE, no claim would ever
#                                 be ledgered, and a deferred policy would have
#                                 nothing to defer. The fixture's README section
#                                 6.2 states this constraint in advance.
#   K = 1                         No solver.speculation block at all, so the
#                                 farm never runs and this lane measures the
#                                 ledger against the K = 1 trace, whose claims
#                                 close at round 7.
#
# EVERY NUMBER BELOW IS AN ORACLE, derived from the fixture's hand-solved
# exhaustion table (in the fixture's README) under the adjudication inequality
# pf_DecompApp applies -- rc < alpha_b - RedCostEpsilon, which is DIP's own
# admission test in DecompAlgo.cpp's generateVars() composed with its alpha
# subtraction in solveRelaxed(). A runtime that disagrees with one of these is a
# FAULT to stop on with both numbers, never a number to adjust.
#
#   claims == 5           A at rounds 4, 5, 6 and 7; B at round 7. And NO claim
#                         at rounds 1, 2 or 3, because ALPHA KILLS THE PHASE-I
#                         PHANTOM: at round 1 A's folded cost is 0 against
#                         alpha_A = 0.5, and 0 < 0.5 - 0.0001 ADMITS, so the
#                         reply is an improving column and not a claim at all.
#                         A gate at zero would have called it empty and invented
#                         two claims that do not exist.
#   certified_inline 0    'terminal_only' skips EVERY inline certification. That
#                         is the whole of the mode.
#   skipped == 5          all five, deferred to the interception.
#   certified_at_terminal == 2
#                         At round 7 BOTH children claim empty, the round is a
#                         candidate terminal, and both claims are unproven and
#                         uncertified -- so riders go to A AND B and both come
#                         back confirming empty.
#   audit_failures 0      no claim on this fixture is false.
#   escalated false       escalation needs an `audit_fail`.
#   residual debt == 3    A at rounds 4, 5 and 6 -- the INTERIOR claims, which
#                         no terminal interception ever reaches. They are NAMED
#                         in the settlement stamp, not merely counted: an
#                         unsettled debt a reader cannot locate is a number
#                         rather than a record.
#   rider exchanges == 4  the two terminal riders, at round 7 and again at
#                         round 8, the round the campaign prices after it
#                         (see ORACLE_ROUNDS). terminal_only certifies no
#                         interior claim, where mode 'always' would certify
#                         all five as they are made.
#
# THE TERMINAL INVARIANT is what makes that trade safe, and it is STRUCTURAL:
# no run converges on an unproven, uncertified claim, and there is no
# combination of policy values that switches it off. This lane's
# certified_at_terminal == 2 is that invariant doing its job on the one round
# where an uncertified claim would have cost the answer.
#
# Exit status: 0 PASS, 1 FAIL.

set -uo pipefail

WORKDIR="${1:-}"
[ -n "$WORKDIR" ] && [ -d "$WORKDIR" ] || { echo "assert_pfe006_debt.sh: workdir missing" >&2; exit 1; }

ORACLE_OBJECTIVE="-61.0"
TOLERANCE="0.005"
# Phase I adds one round: InitVarsLimit=0 starts every campaign there; the claims close at round 7.
# Round 7's answers stay unproven after the re-ask, so round 7 is not exact and does not close the campaign:
# the master prices the same price once more, round 8, and ends there.
ORACLE_ROUNDS=8

CHILD_A=10058
CHILD_B=10048

PASS=0
FAIL=0
ok()  { echo "PASS  $*"; PASS=$((PASS + 1)); }
bad() { echo "FAIL  $*"; FAIL=$((FAIL + 1)); }

RESULTS="$WORKDIR/app/results.json"
APP_EXIT="$(cat "$WORKDIR/app_exit_code" 2>/dev/null)"
RMP_ERR="$WORKDIR/rmp.err"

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

round_count() {
  grep -aoE 'phase=publish; round=[0-9]+' "$1" 2>/dev/null | sort -u | wc -l | tr -d ' '
}

# Every certification event, as "block round event" lines, in emission order.
cert_events() {
  python3 - "$RMP_ERR" <<'PYEOF' 2>/dev/null
import re, sys
pat = re.compile(r"block=(\d+); round=(\d+); event=([a-z_]+)")
try:
    blob = open(sys.argv[1], "rb").read().decode("utf-8", "replace")
except Exception:
    sys.exit(1)
for m in pat.finditer(blob):
    print("%s %s %s" % (m.group(1), m.group(2), m.group(3)))
PYEOF
}

# One field out of the single terminal_settle stamp.
settle() {
  python3 - "$RMP_ERR" "$1" <<'PYEOF' 2>/dev/null
import re, sys
try:
    blob = open(sys.argv[1], "rb").read().decode("utf-8", "replace")
except Exception:
    sys.exit(1)
m = re.search(r"event=terminal_settle;[^\"]*", blob)
if not m: sys.exit(1)
f = re.search(r"%s=([^;\"\\\\]+)" % re.escape(sys.argv[2]), m.group(0))
if not f: sys.exit(1)
print(f.group(1).strip())
PYEOF
}

count_events() { cert_events | awk -v e="$1" '$3 == e' | wc -l | tr -d ' '; }
has_event()    { cert_events | awk -v b="$1" -v r="$2" -v e="$3" '$1==b && $2==r && $3==e' | head -1; }

rider_exchanges() {
  grep -acE 'phase=rider_publish; round=[0-9]+; block=[0-9]+; subproblem_service_id=[0-9]+; iteration=[0-9]+; outcome=sent' "$RMP_ERR" 2>/dev/null | tr -d ' '
}

echo "---- pfe006-debt  DEFERRED CERTIFICATION (terminal_only, seed 20260816, K = 1) ----"

#--------------------------------------------------------------------------
# 1. THE RETIREMENT ITSELF.
#--------------------------------------------------------------------------
# both children's answers stay unproven after the re-ask, so the campaign's proof is withheld: it ends feasible, exit 10
if [ "$APP_EXIT" = "10" ]; then
  ok "app exit: 10 -- the document that ratchet entry S2 refused is ACCEPTED and EXECUTED (feasible: its proof withheld)"
else
  bad "app exit: '$APP_EXIT' (expected 10)"
fi

if [ -f "$RESULTS" ]; then
  ok "results document: present at app/results.json"
else
  bad "results document: missing at app/results.json"
fi

status="$(jsonval "$RESULTS" status)"
# both children's answers stay unproven after the re-ask, so the campaign's proof is withheld: feasible, never optimal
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

#--------------------------------------------------------------------------
# 2. THE ANSWER IS UNCHANGED. A certification policy decides WHEN a claim is
#    checked; it must never decide WHAT the answer is.
#--------------------------------------------------------------------------
objective="$(jsonval "$RESULTS" objectiveValue)"
if [ -n "$objective" ] && python3 -c "
import sys
sys.exit(0 if abs(float('$objective') - float('$ORACLE_OBJECTIVE')) <= float('$TOLERANCE') else 1)" 2>/dev/null; then
  ok "envelope objective: $objective (ORACLE $ORACLE_OBJECTIVE +/-$TOLERANCE, the SAME optimum pfe006-k1 reaches)"
else
  bad "envelope objective: '$objective' (ORACLE $ORACLE_OBJECTIVE +/-$TOLERANCE) -- a disagreement here is a FINDING"
fi

rounds="$(round_count "$RMP_ERR")"
echo "      pricing rounds observed: $rounds"
if [ "$rounds" = "$ORACLE_ROUNDS" ]; then
  ok "pricing rounds: $rounds (ORACLE $ORACLE_ROUNDS -- the K = 1 trace's seven, and the round its unproven close costs)"
else
  bad "pricing rounds: $rounds (ORACLE $ORACLE_ROUNDS) -- a disagreement here is a FINDING"
fi

#--------------------------------------------------------------------------
# 3. THE CLAIM LEDGER, against the exhaustion table.
#--------------------------------------------------------------------------
echo "      --- every certification event in the run (block round event) ---"
cert_events | sed 's/^/        /'

# Phase I adds one round: InitVarsLimit=0 starts every campaign there.
for r in 4 5 6 7; do
  if [ -n "$(has_event "$CHILD_A" "$r" terminal_skip)" ]; then
    ok "claim ledger: child A ($CHILD_A) round $r -- terminal_skip (ORACLE: A claims at 4,5,6,7)"
  else
    bad "claim ledger: child A ($CHILD_A) round $r -- NO terminal_skip event (ORACLE requires one)"
  fi
done

if [ -n "$(has_event "$CHILD_B" 7 terminal_skip)" ]; then
  ok "claim ledger: child B ($CHILD_B) round 7 -- terminal_skip (ORACLE: B's only claim)"
else
  bad "claim ledger: child B ($CHILD_B) round 7 -- NO terminal_skip event (ORACLE requires one)"
fi

# ALPHA KILLS THE PHASE-I PHANTOM. Rounds 1, 2 and 3 produce improving columns
# on both children under the adjudication inequality, so none is a claim.
# Phase I adds one round: InitVarsLimit=0 starts every campaign there.
for r in 1 2 3; do
  for child in "$CHILD_A" "$CHILD_B"; do
    if [ -z "$(cert_events | awk -v b="$child" -v rr="$r" '$1==b && $2==rr')" ]; then
      ok "no claim at round $r child $child -- ORACLE: alpha admits its column, so it is not an emptiness claim"
    else
      bad "round $r child $child produced a certification event -- ORACLE: NO claim at rounds 1-3"
    fi
  done
done

#--------------------------------------------------------------------------
# 4. THE MODE ITSELF: terminal_only certifies NOTHING inline.
#--------------------------------------------------------------------------
inline_count="$(count_events certified_inline)"
if [ "$inline_count" = "0" ]; then
  ok "certified_inline events: 0 -- 'terminal_only' skips every inline certification"
else
  bad "certified_inline events: $inline_count (ORACLE 0 for terminal_only)"
fi

#--------------------------------------------------------------------------
# 5. THE CANDIDATE-TERMINAL INTERCEPTION: riders to A AND B at round 7.
#--------------------------------------------------------------------------
for child in "$CHILD_A" "$CHILD_B"; do
  if [ -n "$(has_event "$child" 7 certified_at_terminal)" ]; then
    ok "interception: child $child round 7 -- certified_at_terminal (the terminal invariant doing its job)"
  else
    bad "interception: child $child round 7 -- NO certified_at_terminal event (ORACLE requires one)"
  fi
done

#--------------------------------------------------------------------------
# 6. THE SETTLEMENT STAMP, field by field.
#--------------------------------------------------------------------------
echo "      --- the settlement stamp ---"
grep -aoE 'event=terminal_settle[^"]*' "$RMP_ERR" 2>/dev/null | sed 's/^/        /'

expect_settle() {
  local field="$1" want="$2" got
  got="$(settle "$field")"
  if [ "$got" = "$want" ]; then
    ok "settlement $field: $got (ORACLE $want)"
  else
    bad "settlement $field: '$got' (ORACLE $want) -- a disagreement here is a FINDING, not a number to adjust"
  fi
}

expect_settle claims 5
expect_settle certified_inline 0
expect_settle skipped 5
expect_settle certified_at_terminal 2
expect_settle audit_failures 0
# THE `audit_settled` ACCOUNTING TERM. ORACLE 0: this lane records
# audit_failures=0 and escalated=0, so m_Escalated is false for the whole run
# and no claim can settle under an active escalation.
expect_settle audit_settled 0
expect_settle escalated 0
expect_settle residual_debt 3

# THE RESIDUAL DEBT IS NAMED, not merely counted: A at rounds 4, 5 and 6.
# Phase I adds one round: InitVarsLimit=0 starts every campaign there.
residual="$(settle residual)"
echo "      residual debt (named): $residual"
if [ "$residual" = "${CHILD_A}@4,${CHILD_A}@5,${CHILD_A}@6" ]; then
  ok "residual debt NAMES the three interior claims: $residual"
else
  bad "residual debt: '$residual' (ORACLE ${CHILD_A}@4,${CHILD_A}@5,${CHILD_A}@6)"
fi

#--------------------------------------------------------------------------
# 7. THE D7 IDENTITIES. Stated so they are checkable rather than asserted.
#--------------------------------------------------------------------------
claims="$(settle claims)"; inline="$(settle certified_inline)"
skipped="$(settle skipped)"; atterm="$(settle certified_at_terminal)"
# THE D7 IDENTITIES. The oracle is this lane's settlement stamp (claims=5
# certified_inline=0 skipped=5 certified_at_terminal=2 audit_failures=0
# escalated=0 residual_debt=3). Identity 1 splits the certified total --
# certified_clean := certified_inline - audit_settled -- so a claim that
# settled AFTER an `audit_fail` is not summed into a certified total with
# nothing marking it. On THIS lane audit_settled is 0, so certified_clean ==
# certified_inline.
audsettled="$(settle audit_settled)"; audits="$(settle audit_failures)"
escal="$(settle escalated)"
clean=$(( inline - audsettled ))
if [ -n "$claims" ] && [ "$claims" = "$(( clean + audsettled + skipped ))" ]; then
  ok "D7 identity 1: claims ($claims) == certified_clean ($clean) + audit_settled ($audsettled) + skipped ($skipped)"
else
  bad "D7 identity 1 VIOLATED: claims '$claims' != $clean + $audsettled + $skipped"
fi
if [ -n "$skipped" ] && [ "$skipped" -ge "$atterm" ]; then
  ok "D7 identity 2: skipped ($skipped) >= certified_at_terminal ($atterm)"
else
  bad "D7 identity 2 VIOLATED: skipped '$skipped' < certified_at_terminal '$atterm'"
fi
# D7 IDENTITY 3. It ties the `audit_settled` term to the two fields
# that can produce it. audit_settled is a SUBSET of the certified totals, and it
# is 0 unless an `audit_fail` fired AND the run escalated.
d7three=1
if [ -z "$audsettled" ] || [ "$audsettled" -gt "$(( inline + atterm ))" ]; then d7three=0; fi
if [ "$audits" = "0" ] || [ "$escal" = "0" ]; then
  [ "$audsettled" = "0" ] || d7three=0
fi
if [ "$d7three" = "1" ]; then
  ok "D7 identity 3: audit_settled ($audsettled) <= certified_inline ($inline) + certified_at_terminal ($atterm), and 0 unless audit_failures ($audits) >= 1 with escalated ($escal)"
else
  bad "D7 identity 3 VIOLATED: audit_settled '$audsettled' vs certified_inline '$inline' + certified_at_terminal '$atterm', audit_failures '$audits', escalated '$escal'"
fi

#--------------------------------------------------------------------------
# 8. THE RIDER EXCHANGES, and the ABSENCE of the farm.
#--------------------------------------------------------------------------
riders="$(rider_exchanges)"
# round 8 closes with both claims open and unproven as well, so it is a candidate terminal too: the interception
# sends both terminal riders at round 7 and again at round 8
if [ "$riders" = "4" ]; then
  ok "rider exchanges: 4 published (ORACLE 4 -- the two terminal riders at round 7 and again at round 8)"
else
  bad "rider exchanges: $riders published (ORACLE 4)"
fi

farm_stamps="$(grep -acE 'K_effective=' "$RMP_ERR" 2>/dev/null | tr -d ' ')"
if [ "$farm_stamps" = "0" ]; then
  ok "defaults off: ZERO farm stamps -- this document carries no speculation block"
else
  bad "defaults off: $farm_stamps farm stamp(s) on a document with no speculation block"
fi

#--------------------------------------------------------------------------
# 9. NO NEW STATE AND NO NEW EVENT. A rider is an ordinary reduced-costs
#    cycle, so the frozen 76-row CSV needs nothing added to it.
#--------------------------------------------------------------------------
rejected=0
for stream in "$WORKDIR"/*.err; do
  [ -f "$stream" ] || continue
  n=$(grep -acF 'state.command_rejected' "$stream" 2>/dev/null); [ -n "$n" ] || n=0
  rejected=$(( rejected + n ))
done
if [ "$rejected" = "0" ]; then
  ok "state machines: zero state.command_rejected records on any stream -- a rider is an ORDINARY reduced-costs cycle"
else
  bad "state machines: $rejected state.command_rejected record(s)"
fi

echo "----"
if [ "$FAIL" = 0 ]; then
  echo "ASSERT PASS  (pfe006-debt) -- $PASS check(s)"
  exit 0
fi
echo "ASSERT FAIL  (pfe006-debt) -- $FAIL failure(s), $PASS pass(es)"
exit 1
