#!/usr/bin/env bash
#
# assert_pfe006_escalate.sh -- the pfe006 `audit_fail` / ESCALATION assertions.
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# Usage:
#   assert_pfe006_escalate.sh <workdir>
#
# WHAT THIS LANE IS FOR.
#
# It is the second of the two lanes that EARN the retirement of ratchet entry
# S3, and it is the only lane that exercises `audit_fail` and
# ESCALATION. It submits pfe006's escalate variant -- certification policy mode
# 'sampled' at p = 0.5 seed 20260816 AND solver.speculation K = 4 epsilon 0.2
# seed 20260815, on BOTH children -- because escalation is a property of a run
# that is both farming and sampling.
#
# THE MANUFACTURED LIE. PF_PRICING_FORCE_FALSE_EMPTY=10058 makes child A
# present a claim that is false: on every round where A actually finds an
# improving point, the point is SUPPRESSED and the claim goes out EMPTY and
# UNPROVEN. The hook is one-directional -- it can only make the system do more
# work and make more claims suspect -- and it deliberately does NOT apply to a
# rider-forced certification solve. That asymmetry is what makes the
# `audit_fail` detectable at all: the candidate lies, the certifier tells the truth,
# and the master sees a column where the claim said there is none.
#
# WHY THIS LANE ASSERTS THEOREMS AND RECORDS EVERYTHING ELSE.
#
# The debt and sampled lanes assert a full event table because their schedules
# are DERIVED: the K = 1 trace is hand-solved in the fixture's README and the
# draws are pinned outputs of a pinned PRNG. This lane's schedule is not
# derivable from anything this campaign has written down. Suppressing A's
# columns changes which columns enter the restricted master, which changes
# every subsequent dual, which changes every subsequent folded cost, which
# changes both the farm schedule AND the draw sequence -- and the escalation
# then changes the policy itself midway through. A "predicted" trace for this
# lane would be a table someone invented and then asserted, which is exactly
# the fabrication this campaign's integrity clause forbids.
#
# So this lane asserts ONLY what is true of every correct run of it -- the
# THEOREM ORACLES -- and RECORDS the rest into the report:
#
#   objective == -61     THE INVARIANT'S GUARANTEE, and the most important
#                        assertion in the lane. A run in which a child LIED on
#                        every round it had something to say still reaches the
#                        true optimum, because the terminal invariant refuses to
#                        converge on an unproven uncertified claim and the
#                        certifier supplies the column the liar withheld. If
#                        this number moves, the invariant does not hold.
#   `audit_failures` >= 1  the lie is CAUGHT. A run of this lane with zero
#                        `audit_failures` means the hook did not fire or the rider never
#                        went out, and either way nothing is tested.
#   escalated == true    and the run responded, for its whole remainder, by
#                        certifying every unproven claim with no further draws.
#   every terminal claim proven-or-certified
#                        the terminal invariant, stated directly: the settlement
#                        the run converged on has no unsettled claim in the
#                        round it converged on.
#   app exit 10          it still finishes, at z*: both children's answers are
#                        unproven by design and stay so when asked again, so
#                        the campaign's proof is withheld (status feasible).
#   rounds <= 12         a LIVENESS bound, not a schedule. Seven is the K = 1
#                        trace; twelve is the point past which the lie would be
#                        costing rounds without bound and the run would be
#                        looping rather than converging.
#
# x3 byte-identical under the standing basis is this lane's reproducibility
# oracle, and it is the report's job rather than this script's.
#
# Exit status: 0 PASS, 1 FAIL.

set -uo pipefail

WORKDIR="${1:-}"
[ -n "$WORKDIR" ] && [ -d "$WORKDIR" ] || { echo "assert_pfe006_debt.sh: workdir missing" >&2; exit 1; }

ORACLE_OBJECTIVE="-61.0"
TOLERANCE="0.005"
# The derived trace's productive pricing rounds (the farm's six: DIP re-prices
# the lying block itself, so the lie costs no round). Recorded; the bound below
# is what is asserted.
ORACLE_ROUNDS=6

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

# This lane's round count is a BOUND, not a schedule (see the header).
ROUND_LIMIT=12

echo "---- pfe006-escalate  AUDIT FAILURE AND ESCALATION (sampled p=0.5 + K=4 farm; FALSE_EMPTY on 10058) ----"

#--------------------------------------------------------------------------
# 1. IT FINISHES.
#--------------------------------------------------------------------------
# both children's answers stay unproven after the re-ask, so the campaign's proof is withheld: it ends feasible, exit 10
if [ "$APP_EXIT" = "10" ]; then
  ok "app exit: 10 -- the run completes despite a child lying on every round it had something to say (feasible: its proof withheld)"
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
# 2. THE INVARIANT'S GUARANTEE -- the theorem this lane exists to test.
#--------------------------------------------------------------------------
objective="$(jsonval "$RESULTS" objectiveValue)"
if [ -n "$objective" ] && python3 -c "
import sys
sys.exit(0 if abs(float('$objective') - float('$ORACLE_OBJECTIVE')) <= float('$TOLERANCE') else 1)" 2>/dev/null; then
  ok "envelope objective: $objective (ORACLE $ORACLE_OBJECTIVE +/-$TOLERANCE) -- THE TERMINAL INVARIANT'S GUARANTEE: a lying child does not move the answer"
else
  bad "envelope objective: '$objective' (ORACLE $ORACLE_OBJECTIVE +/-$TOLERANCE) -- the terminal invariant did NOT hold; this is a FINDING"
fi

#--------------------------------------------------------------------------
# 3. LIVENESS, not a schedule. The ACTUAL count is recorded for the report.
#--------------------------------------------------------------------------
rounds="$(round_count "$RMP_ERR")"
echo "      RECORDED -- pricing rounds observed: $rounds"
if [ -n "$rounds" ] && [ "$rounds" -le "$ROUND_LIMIT" ] && [ "$rounds" -ge 1 ]; then
  ok "pricing rounds: $rounds (bound: 1 <= rounds <= $ROUND_LIMIT -- a LIVENESS bound, not a predicted schedule)"
else
  bad "pricing rounds: $rounds (bound 1 .. $ROUND_LIMIT) -- the run is looping rather than converging"
fi

#--------------------------------------------------------------------------
# 4. THE FULL EVENT SEQUENCE, RECORDED. Never asserted from a table this
#    campaign does not derive.
#--------------------------------------------------------------------------
echo "      --- RECORDED: every certification event in the run (block round event) ---"
cert_events | sed 's/^/        /'
echo "      --- RECORDED: every draw emitted ---"
grep -aoE 'block=[0-9]+; round=[0-9]+; event=[a-z_]+; draw=[0-9.eE+-]+' "$RMP_ERR" 2>/dev/null | sed 's/^/        /'
echo "      --- RECORDED: every farm stamp (id round K K_eff proposed distinct admitted rej_ni rej_cost rej_mal) ---"
python3 - "$RMP_ERR" <<'PYEOF' 2>/dev/null | sed 's/^/        /'
import re, sys
pat = re.compile(
    r"subproblem_id=(\d+); engine=(\S+?); round=(\d+); K=(\d+); K_effective=(\d+); "
    r"proposed=(\d+); distinct=(\d+); admitted=(\d+); rejected_nonimproving=(\d+); "
    r"rejected_cost=(\d+); rejected_malformed=(\d+)")
try:
    blob = open(sys.argv[1], "rb").read().decode("utf-8", "replace")
except Exception:
    sys.exit(1)
for m in pat.finditer(blob):
    print(" ".join([m.group(1), m.group(3), m.group(4), m.group(5), m.group(6),
                    m.group(7), m.group(8), m.group(9), m.group(10), m.group(11)]))
PYEOF
echo "      --- RECORDED: the FALSE_EMPTY hook firings ---"
grep -aoE 'subproblem_service_id=[0-9]+; hook=PF_PRICING_FORCE_FALSE_EMPTY' "$RMP_ERR" "$WORKDIR"/sub*.err 2>/dev/null | sed 's/^/        /' | head -40

#--------------------------------------------------------------------------
# 4b. THE FARM SCHEDULE, ASSERTED.
#
# WHY THIS BLOCK EXISTS. A lane that only RECORDS its farm stamps leaves the
# byte-stability net blind: a change that moves the farm activity moves no
# assertion, the lane's normalized sha does not move, and the anchor matrix
# reports the lane STABLE. A lane that moves must be a lane that says so.
#
# This document carries speculation AND certification, so alpha is captured at
# pf_DecompApp::getDualForGenerateVars() and the farm's admission gate READS it:
# every round whose k = 1 cost is below alpha farms, the inert ones beside the
# one that pays. Child B farms at rounds 1, 2, 3, 4 and 5 -- 5 stamps.
#
# Child A (10058) is the LYING child under PF_PRICING_FORCE_FALSE_EMPTY and
# never farms under either gate: a block that claims emptiness has no k = 1
# point to gate, and perturbing after such a claim would turn it into a
# suggestion (speculative_farming.md s3).
#--------------------------------------------------------------------------
FARM_FACTS="$(python3 - "$RMP_ERR" "$CHILD_A" "$CHILD_B" <<'PYEOF' 2>/dev/null
import re, sys
pat = re.compile(
    r"subproblem_id=(\d+); engine=(\S+?); round=(\d+); K=(\d+); K_effective=(\d+); "
    r"proposed=(\d+); distinct=(\d+); admitted=(\d+); rejected_nonimproving=(\d+); "
    r"rejected_cost=(\d+); rejected_malformed=(\d+)")
try:
    blob = open(sys.argv[1], "rb").read().decode("utf-8", "replace")
except Exception:
    sys.exit(1)
childA, childB = sys.argv[2], sys.argv[3]
rows = list(pat.finditer(blob))
total = len(rows)
a_stamps = sum(1 for m in rows if m.group(1) == childA)
b_rounds = sorted(m.group(3) for m in rows if m.group(1) == childB)
# InitVarsLimit=0: the campaign opens in Phase I with NO columns, so rounds 1
# AND 2 are Phase I and t = 212 is round 3. The perturbation stream is keyed on
# the round: at round 3 k = 2 and k = 3 return b2 again and k = 4 makes b3
# optimal, both improving against alpha 7 -- distinct 2. Rounds 1, 2, 4 and 5
# are inert (zero vector; usage vector whose zero entry no multiplier moves; b5
# at t = 260 with a gap of 3.18 or more; b4 at t = 736/3 with a gap of 0.54 or
# more).
pays = sum(1 for m in rows
           if m.group(1) == childB and m.group(3) == "3" and m.group(7) == "2")
inert = sum(1 for m in rows
            if m.group(1) == childB and m.group(3) in ("1", "2", "4", "5")
            and m.group(7) == "1")
print("%d %d %s %d %d" % (total, a_stamps, ",".join(b_rounds) or "-", pays, inert))
PYEOF
)"
set -- $FARM_FACTS
F_TOTAL="${1:-0}"; F_A="${2:-9}"; F_BR="${3:--}"; F_PAYS="${4:-0}"; F_INERT="${5:-0}"

echo "      --- the farm schedule: total=$F_TOTAL childA=$F_A childB_rounds=$F_BR pays=$F_PAYS inert=$F_INERT ---"

if [ "$F_TOTAL" -eq 5 ]; then
  ok "farm stamps: exactly 5 in the run (child B at rounds 1 to 5, under the gate at alpha)"
else
  bad "farm stamps: $F_TOTAL in the run (expected 5 under the gate at alpha)"
fi

if [ "$F_BR" = "1,2,3,4,5" ]; then
  ok "farm rounds on child B ($CHILD_B): 1,2,3,4,5 -- the gate at alpha adds rounds 1, 2 and 4"
else
  bad "farm rounds on child B ($CHILD_B): '$F_BR' (expected '1,2,3,4,5')"
fi

if [ "$F_A" -eq 0 ]; then
  ok "child A ($CHILD_A) never farms -- the lying child claims emptiness and is not perturbed"
else
  bad "child A ($CHILD_A) farmed on $F_A stamp(s) -- a block that claimed emptiness must not be perturbed"
fi

if [ "$F_PAYS" -eq 1 ]; then
  ok "round 3 child B: the farm that PAYS -- distinct 2"
else
  bad "round 3 child B: expected exactly one stamp with distinct 2, found $F_PAYS"
fi

if [ "$F_INERT" -eq 4 ]; then
  ok "rounds 1, 2, 4 and 5 child B: distinct 1 on all four -- provably inert farms"
else
  bad "rounds 1, 2, 4 and 5 child B: expected distinct 1 on all four, found $F_INERT"
fi

#--------------------------------------------------------------------------
# 5. THE LIE IS CAUGHT, AND THE RUN RESPONDS.
#--------------------------------------------------------------------------
echo "      --- the settlement stamp ---"
grep -aoE 'event=terminal_settle[^"]*' "$RMP_ERR" 2>/dev/null | sed 's/^/        /'

audits="$(settle audit_failures)"
echo "      RECORDED -- audit_failures: $audits"
if [ -n "$audits" ] && [ "$audits" -ge 1 ]; then
  ok "audit_failures: $audits (>= 1) -- a certification FOUND an improving column where the claim said there was none"
else
  bad "audit_failures: '$audits' (expected >= 1) -- the manufactured lie was NOT caught, so nothing was tested"
fi

audit_events="$(count_events audit_fail)"
echo "      RECORDED -- audit_fail events: $audit_events"
if [ -n "$audit_events" ] && [ "$audit_events" -ge 1 ]; then
  ok "audit_fail events: $audit_events (>= 1) -- each stamped with the block and the round it fired on"
else
  bad "audit_fail events: $audit_events (expected >= 1)"
fi

escalated="$(settle escalated)"
if [ "$escalated" = "1" ]; then
  ok "escalated: true -- the run's REMAINDER moved to rider-on-every-claim, with no further draws"
else
  bad "escalated: '$escalated' (expected 1) -- an audit failure fired and the run did not escalate"
fi

#--------------------------------------------------------------------------
# 6. THE TERMINAL INVARIANT, stated directly: the settlement the run
#    converged on has NO unsettled claim in the round it converged on.
#--------------------------------------------------------------------------
claims="$(settle claims)"; inline="$(settle certified_inline)"
skipped="$(settle skipped)"; atterm="$(settle certified_at_terminal)"
echo "      RECORDED -- claims=$claims certified_inline=$inline skipped=$skipped certified_at_terminal=$atterm"

if [ -n "$claims" ]; then
  ok "settlement stamp: present -- the run reached a TRUE terminal and settled"
else
  bad "settlement stamp: absent -- the run never reached a settled terminal round"
fi

# THE D7 IDENTITIES, and the `audit_settled` term RECORDED. In the hand trace of
# this document A's round-1 claim draws below 0.5 and is certified inline, its
# rider finds the column the lie withheld, and the escalation fires at round 1
# AFTER that round's inline certification is already recorded; every later
# claim -- A at rounds 2 to 6, B at round 6 -- is certified under an active
# escalation, with no draw: certified_inline is 7, audit_settled is 6, and
# 7 - 1 = 6 is the same number reached from the stamp alone.
#
# THIS LANE ASSERTS THE IDENTITIES AND RECORDS THE VALUE, for the reason this
# script's header gives: 6 is a SCHEDULE-dependent number on a lane whose
# schedule is not derived, and asserting it would be the invented table the
# header forbids. The identities are theorems of every correct run of it.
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
echo "      RECORDED -- audit_settled: $audsettled (certified under an active escalation)"

# EVERY TERMINAL CLAIM PROVEN-OR-CERTIFIED. The settlement is emitted only from
# a round whose every claim is settled, so its presence IS that property -- but
# the residual debt must contain nothing from the terminal round itself.
settle_round="$(settle round)"
residual="$(settle residual)"
echo "      RECORDED -- terminal round: $settle_round ; residual debt: $residual"
if [ -z "$settle_round" ] || [ "$residual" = "none" ] || ! echo "$residual" | grep -q "@${settle_round}\b"; then
  ok "every terminal claim proven-or-certified: no residual debt carries the terminal round ($settle_round)"
else
  bad "a claim from the TERMINAL round ($settle_round) is still unsettled: '$residual' -- the terminal invariant did NOT hold"
fi

#--------------------------------------------------------------------------
# 7. NO NEW STATE AND NO NEW EVENT, even under escalation.
#--------------------------------------------------------------------------
riders="$(rider_exchanges)"
echo "      RECORDED -- rider exchanges published: $riders"
if [ -n "$riders" ] && [ "$riders" -ge 1 ]; then
  ok "rider exchanges: $riders published (>= 1 -- escalation issues riders)"
else
  bad "rider exchanges: $riders published (expected >= 1)"
fi

rejected=0
for stream in "$WORKDIR"/*.err; do
  [ -f "$stream" ] || continue
  n=$(grep -acF 'state.command_rejected' "$stream" 2>/dev/null); [ -n "$n" ] || n=0
  rejected=$(( rejected + n ))
done
if [ "$rejected" = "0" ]; then
  ok "state machines: zero state.command_rejected records on any stream -- riders and farmed exchanges are ORDINARY reduced-costs cycles"
else
  bad "state machines: $rejected state.command_rejected record(s)"
fi

echo "----"
if [ "$FAIL" = 0 ]; then
  echo "ASSERT PASS  (pfe006-escalate) -- $PASS check(s)"
  exit 0
fi
echo "ASSERT FAIL  (pfe006-escalate) -- $FAIL failure(s), $PASS pass(es)"
exit 1
