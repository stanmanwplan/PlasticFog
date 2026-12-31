#!/usr/bin/env bash
#
# assert_pfe006_sampled.sh -- the pfe006 SAMPLED-CERTIFICATION assertions.
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# Usage:
#   assert_pfe006_sampled.sh <workdir>
#
# WHAT THIS LANE IS FOR.
#
# It is one of the two lanes that EARN the retirement of ratchet entry S3. It
# submits pfe006's sampled variant -- certification policy mode 'sampled',
# sampleRate 0.5, seed 20260916 on BOTH children -- and asserts that it is
# accepted and executed rather than refused at submit with
# solver.certification_mode_not_executed and pf_App exit 4.
#
# THE FIVE DRAWS ARE THE POINT OF THIS LANE, and they are asserted at 17
# SIGNIFICANT DIGITS. They are pf_CertificationDraw(20260916, <service id>,
# <round>) -- pf_SpeculationPrng.h's actual output, pinned in
# pf_SpeculationPrng_Tests and written into tests/fixtures/pfe006/README.md
# section 6 independently of this machinery. A draw that comes
# back different is a FAULT in the PRNG, the seed tuple or the round
# numbering, and never a number to adjust.
#
#   A round 4   0.87150164279795583  >= 0.5  SKIP -- proof debt +1
#   A round 5   0.042528866282615985 < 0.5   CERTIFY inline
#   A round 6   0.56627762073313936  >= 0.5  SKIP -- proof debt +1
#   A round 7   0.60551957115715138  >= 0.5  SKIP  <-- and see below
#   B round 7   0.43680814135176171  < 0.5   CERTIFY inline
#
# InitVarsLimit=0 opens every campaign in DIP's Phase I with NO columns, so the
# K = 1 trace's claims fall at A 4, 5, 6, 7 and B 7 and close at round SEVEN
# (tests/fixtures/pfe006/README.md section 4). The draw is keyed on (seed,
# child, round), so these are the tuples rounds one to seven select, and
# all five are pinned in pf_SpeculationPrng_Tests. The A r6 draw is an INTERIOR
# skip, so the pattern over A's three interior claims is SKIP, CERTIFY, SKIP.
# The campaign then prices round 8 (see ORACLE_ROUNDS); its two draws are
# printed below and not pinned.
#
# THE TERMINAL-OVERRIDE ASSERTION, which is the reason the document's seed is
# 20260916. A's draw at round 7 says SKIP. Round 7 is the round on which
# both children claim empty and the run would converge -- and the run does NOT
# converge on it until A's claim has been certified anyway. So this lane
# asserts a certified_at_terminal event carrying child A at round 7, which is
# an assertion about THE OVERRIDE rather than about the draw (seed 20260916
# gives a terminal SKIP for A under the seven-round schedule, so the override
# is exercised -- derived by hand, not assumed):
#
#     the terminal invariant is STRUCTURAL. There is no mode, no default, no
#     sampleRate and no seed that switches it off.
#
# A lane that only asserted the draws would pass just as happily on a build
# where the interception had been deleted. This one would not.
#
# THE SETTLEMENT these draws predict (the fixture README's settlement table, for the seven-round
# schedule):
#
#   claims 5, certified_inline 2, skipped 3, certified_at_terminal 1,
#   audit_failures 0, escalated false, residual debt 2 (A at rounds 4 and 6).
#
# Five rider exchanges: two inline (A r5, B r7), one terminal (A r7), and the
# two terminal riders of round 8, where both draws skip. Mode 'always' would
# certify all five claims as they are made; sampling certifies two inline, and
# the interception certifies every claim it finds open at a candidate terminal.
#
# CONFIGURATION, pinned: PF_PRICING_FORCE_UNPROVEN=10058,10048 puts BOTH
# children in the unproven state their claims must be in to be ledgered at all
# (README s6.2), and there is no speculation block, so K = 1 and the
# K = 1 trace stands.
#
# Exit status: 0 PASS, 1 FAIL.

set -uo pipefail

WORKDIR="${1:-}"
[ -n "$WORKDIR" ] && [ -d "$WORKDIR" ] || { echo "assert_pfe006_debt.sh: workdir missing" >&2; exit 1; }

ORACLE_OBJECTIVE="-61.0"
TOLERANCE="0.005"
# R1 = 7 with the Phase-I start, derived by hand in README section 4: the claims close at round 7.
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

echo "---- pfe006-sampled  SAMPLED CERTIFICATION (p = 0.5, seed 20260916, K = 1) ----"

#--------------------------------------------------------------------------
# 1. THE RETIREMENT ITSELF.
#--------------------------------------------------------------------------
# both children's answers stay unproven after the re-ask, so the campaign's proof is withheld: it ends feasible, exit 10
if [ "$APP_EXIT" = "10" ]; then
  ok "app exit: 10 -- the document that ratchet entry S3 refused is ACCEPTED and EXECUTED (feasible: its proof withheld)"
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
# 2. THE FIVE DRAWS, at 17 significant digits.
#--------------------------------------------------------------------------
echo "      --- every certification event in the run (block round event) ---"
cert_events | sed 's/^/        /'
echo "      --- every draw emitted ---"
grep -aoE 'block=[0-9]+; round=[0-9]+; event=[a-z_]+; draw=[0-9.eE+-]+' "$RMP_ERR" 2>/dev/null | sed 's/^/        /'

draw_of() {
  python3 - "$RMP_ERR" "$1" "$2" <<'PYEOF' 2>/dev/null
import re, sys
try:
    blob = open(sys.argv[1], "rb").read().decode("utf-8", "replace")
except Exception:
    sys.exit(1)
pat = re.compile(r"block=(\d+); round=(\d+); event=[a-z_]+; draw=([0-9.eE+-]+)")
for m in pat.finditer(blob):
    if m.group(1) == sys.argv[2] and m.group(2) == sys.argv[3]:
        print(m.group(3)); break
PYEOF
}

expect_draw() {
  local child="$1" round="$2" want="$3" decision="$4" got
  got="$(draw_of "$child" "$round")"
  if [ "$got" = "$want" ]; then
    ok "draw: child $child round $round = $got ($decision) -- ORACLE exact at 17 significant digits"
  else
    bad "draw: child $child round $round = '$got', ORACLE '$want' -- a disagreement here is a FINDING about the PRNG, not a number to adjust"
  fi
}

# The claim tuples are A 4, 5, 6, 7 and B 7, all five pinned in
# pf_SpeculationPrng_Tests.
expect_draw "$CHILD_A" 4 0.87150164279795583 SKIP
expect_draw "$CHILD_A" 5 0.042528866282615985 CERTIFY
expect_draw "$CHILD_A" 6 0.56627762073313936 SKIP
expect_draw "$CHILD_A" 7 0.60551957115715138 SKIP
expect_draw "$CHILD_B" 7 0.43680814135176171 CERTIFY

#--------------------------------------------------------------------------
# 3. THE DECISIONS THOSE DRAWS PRODUCE.
#--------------------------------------------------------------------------
# Inline at A r5 and B r7; skips at A r4, r6, r7.
for pair in "$CHILD_A 5" "$CHILD_B 7"; do
  set -- $pair
  if [ -n "$(has_event "$1" "$2" certified_inline)" ]; then
    ok "decision: child $1 round $2 -- certified_inline (draw < 0.5)"
  else
    bad "decision: child $1 round $2 -- NO certified_inline event (ORACLE: draw < 0.5 certifies)"
  fi
done

for pair in "$CHILD_A 4" "$CHILD_A 6" "$CHILD_A 7"; do
  set -- $pair
  if [ -n "$(has_event "$1" "$2" sampled_skip)" ]; then
    ok "decision: child $1 round $2 -- sampled_skip (draw >= 0.5)"
  else
    bad "decision: child $1 round $2 -- NO sampled_skip event (ORACLE: draw >= 0.5 skips)"
  fi
done

# ALPHA KILLS THE PHASE-I PHANTOM here too: no claim, and therefore no draw,
# at rounds 1, 2 and 3: rounds 1 and 2 are BOTH Phase I (alpha 1/1, then
# 0.5/0.75, against a pricing objective of 0) and round 3 is t = 212, both
# children admitted -- the same window as the debt lane's.
for r in 1 2 3; do
  for child in "$CHILD_A" "$CHILD_B"; do
    if [ -z "$(cert_events | awk -v b="$child" -v rr="$r" '$1==b && $2==rr')" ]; then
      ok "no claim at round $r child $child -- ORACLE: alpha admits its column, so no draw is taken"
    else
      bad "round $r child $child produced a certification event -- ORACLE: NO claim at rounds 1-3"
    fi
  done
done

#--------------------------------------------------------------------------
# 4. THE TERMINAL-OVERRIDE ASSERTION. A's round-7 draw says SKIP; the
#    interception certifies it anyway. This is the assertion that fails on a
#    build whose terminal invariant has been weakened.
#    The terminal round is 7 and the overridden draw is
#    A r7 = 0.60551957115715138; A r6 = 0.56627762073313936 is an interior
#    skip and stays in the residual.
#--------------------------------------------------------------------------
if [ -n "$(has_event "$CHILD_A" 7 certified_at_terminal)" ]; then
  ok "TERMINAL OVERRIDE: child A ($CHILD_A) round 7 certified_at_terminal -- its draw 0.60551957115715138 said SKIP and the invariant overrode it"
else
  bad "TERMINAL OVERRIDE: no certified_at_terminal for child A ($CHILD_A) at round 7 -- the terminal invariant did NOT fire"
fi

# B certified INLINE at round 7, so only A's claim reaches the interception.
if [ -z "$(has_event "$CHILD_B" 7 certified_at_terminal)" ]; then
  ok "child B ($CHILD_B) round 7: certified inline, so it does NOT reach the interception"
else
  bad "child B ($CHILD_B) round 7 was certified at the terminal -- ORACLE: its draw 0.43680814135176171 certified it inline"
fi

#--------------------------------------------------------------------------
# 5. THE SETTLEMENT STAMP.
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

# certified_inline 2 (A r5, B r7), skipped 3 (A r4, r6, r7), residual_debt 2.
# Derived from the draws above, not from a run.
expect_settle claims 5
expect_settle certified_inline 2
expect_settle skipped 3
expect_settle certified_at_terminal 1
expect_settle audit_failures 0
# THE `audit_settled` ACCOUNTING TERM. ORACLE 0: this lane samples but never
# escalates -- audit_failures=0 and escalated=0 -- so no claim can settle under
# an active escalation. The one certified_at_terminal is the TERMINAL OVERRIDE
# at child A's terminal round, which is the invariant firing and not an
# `audit_fail`.
expect_settle audit_settled 0
expect_settle escalated 0
expect_settle residual_debt 2

residual="$(settle residual)"
echo "      residual debt (named): $residual"
# A's interior skips are rounds 4 AND 6.
if [ "$residual" = "${CHILD_A}@4,${CHILD_A}@6" ]; then
  ok "residual debt NAMES the two unsettled interior claims: $residual (child A, rounds 4 and 6)"
else
  bad "residual debt: '$residual' (ORACLE ${CHILD_A}@4,${CHILD_A}@6)"
fi

#--------------------------------------------------------------------------
# 6. THE D7 IDENTITIES.
#--------------------------------------------------------------------------
claims="$(settle claims)"; inline="$(settle certified_inline)"
skipped="$(settle skipped)"; atterm="$(settle certified_at_terminal)"
# THE D7 IDENTITIES. Identity 1 splits the certified total --
# certified_clean := certified_inline - audit_settled -- so a claim that
# settled AFTER an `audit_fail` is not summed into a certified total with
# nothing marking it. On THIS lane audit_settled is 0, so certified_clean ==
# certified_inline and identity 1 reads 5 == 2 + 0 + 3.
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
# 7. RIDER EXCHANGES, and the ABSENCE of the farm.
#--------------------------------------------------------------------------
riders="$(rider_exchanges)"
# Five riders: inline A r5, inline B r7, terminal A r7, and terminal A and B at round 8: round 8 closes with both
# claims open (both draws skip), so it is a candidate terminal and the interception certifies both.
if [ "$riders" = "5" ]; then
  ok "rider exchanges: 5 published (ORACLE 5 -- two inline, one terminal at round 7, two terminal at round 8)"
else
  bad "rider exchanges: $riders published (ORACLE 5)"
fi

farm_stamps="$(grep -acE 'K_effective=' "$RMP_ERR" 2>/dev/null | tr -d ' ')"
if [ "$farm_stamps" = "0" ]; then
  ok "defaults off: ZERO farm stamps -- this document carries no speculation block"
else
  bad "defaults off: $farm_stamps farm stamp(s) on a document with no speculation block"
fi

#--------------------------------------------------------------------------
# 8. NO NEW STATE AND NO NEW EVENT.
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
  echo "ASSERT PASS  (pfe006-sampled) -- $PASS check(s)"
  exit 0
fi
echo "ASSERT FAIL  (pfe006-sampled) -- $FAIL failure(s), $PASS pass(es)"
exit 1
