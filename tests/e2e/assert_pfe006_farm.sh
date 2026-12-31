#!/usr/bin/env bash
#
# assert_pfe006_farm.sh -- the pfe006 SPECULATIVE FARM assertions.
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# Usage:
#   assert_pfe006_farm.sh <workdir>
#
# WHAT THIS LANE IS FOR.
#
# It is the lane that EARNS the retirement of ratchet entry S1. It submits
# pfe006's farm variant -- solver.speculation with columns 4, epsilon 0.2 and
# seed 20260815 on BOTH children -- and asserts that it is accepted and
# executed rather than refused at submit with solver.speculation_not_executed
# and pf_App exit 4.
#
# EVERY NUMBER BELOW IS DERIVED ON PAPER, INDEPENDENTLY OF THE MACHINERY THAT
# PRODUCES IT. tests/fixtures/pfe006/README.md sections 4 and 5 carry
# the derivation: the K = 1 trace with every dual, the perturbed vectors printed
# at 17 significant digits from pf_SpeculationPrng.h's actual output, and the
# proof that a perturbed exchange of the paying round, round 3, makes child B's
# option b3 optimal where the true view makes b2 optimal.
#
#   z*          = -61   the SAME optimum the K = 1 lane reaches. Farming buys
#                       columns per round and nothing else; an objective that
#                       moved would be a defect, not a result.
#   productive rounds = 6, with at most one repeat at unchanged duals
#                       (section 3), where K = 1 takes seven rounds
#                       (assert_pfe006_k1.sh).
#   round-3 B   = proposed 4, distinct 2, admitted 2, rej_nonimproving 0
#                       -- the exchange that pays. b3 is admitted ON ITS
#                       MERITS: pf_VerifyColumn recomputes its reduced cost
#                       against the TRUE round-3 vector and admits it, never
#                       on the perturbation's word.
#   every other farm (rounds 1 and 2 for A and B, round 3 A, rounds 4 and 5 B)
#               = proposed 4, distinct 1, admitted 1 -- provably inert, and
#                       reported inert.
#   no farm stamp for A at rounds 4, 5 and 6, and none for B at round 6:
#                       their k = 1 replies do not pass the gate.
#
# WHICH ROUNDS FARM AT ALL.
#
# THE GATE THRESHOLD IS alpha_b, THE HONEST FILTER. The farm's admission gate
# reads the block's real convexity dual, captured once at
# pf_DecompApp::getDualForGenerateVars() on a document that carries
# speculation OR certification. A gate at alpha admits a k = 1 column iff its
# TRUE folded cost is below the block's convexity dual; a gate at 0 (the
# CONSERVATIVE filter) would admit it only iff the cost were strictly
# negative.
#
# THE SCHEDULE. The campaign opens in Phase I with NO columns
# (InitVarsLimit=0), and the hand derivation for that start gives, derived
# rather than read off a run:
#
#   round 1 (phase I, zero vector)  A: a1, cost 0   vs alpha 1    -> FARMS (inert)
#                                   B: b1, cost 0   vs alpha 1    -> FARMS (inert)
#   round 2 (phase I, usage vector) A: a3, cost 0   vs alpha 0.5  -> FARMS (inert)
#                                   B: b6, cost 0   vs alpha 0.75 -> FARMS (inert)
#   round 3 (t = 212)   A: a2, cost -1    vs alpha 1 -> FARMS (a2, a2, a2: distinct 1)
#                       B: b2, cost -17.5 vs alpha 7 -> FARMS  <- the one that pays:
#                          k=2 -> b2, k=3 -> b2, k=4 -> b3 (-17): distinct 2
#   round 4 (t = 260)   A: a3, cost 1     vs alpha 1 -> does not farm
#                       B: b5, cost 1.5   vs alpha 7 -> FARMS (inert; gap >= 3.18)
#   round 5 (t = 736/3) A: a3, cost 1     vs alpha 1 -> does not farm
#                       B: b4, cost -1    vs alpha -1/3 -> FARMS (inert; gap >= 0.54)
#   round 6 (t = 248)   A: a3, cost 1 vs alpha 1; B: b4/b5, cost 0 vs alpha 0 -> no farm
#
# EIGHT STAMPS: 1A, 1B, 2A, 2B, 3A, 3B, 4B, 5B; 8 x 3 = 24 perturbed exchanges.
#
# The run's OUTCOME depends on round 3 B, the farm that pays. Every other farm
# is inert: a Phase-I round publishes the zero or the usage vector, and
# 0 * (1 + eps*u) = 0 for every draw, so no multiplicative perturbation can
# move a phase-I argmin; round 3 A has one negative entry, which no positive
# multiplier makes lose; and at rounds 4 and 5 B's gap is wider than a 20%
# per-coefficient perturbation can cross. THE INERT FARMS ARE ASSERTED AS
# FARMS THAT ADMIT EXACTLY THEIR OWN k = 1 POINT (distinct 1), which is what
# "inert" means on the wire.
#
# TWO STRUCTURAL INVARIANTS ARE ASSERTED EVERYWHERE, not just where they are
# interesting:
#
#   rejected_cost == 0        A candidate's reduced cost as the CHILD reported
#                             it cannot disagree with the master's recomputation
#                             in this build, because SUBPROB_SOLUTION carries no
#                             claim at all -- the reply is a point and the master
#                             computes its cost. A nonzero value would be a
#                             defect in transport or indexing and is an ALARM
#                             rather than a statistic (speculative_farming.md s2).
#   rejected_malformed == 0   The verifier distrusts the process that produced
#                             the column; a malformed point means a reply named
#                             a column the master does not hold.
#
# Exit status: 0 PASS, 1 FAIL.

set -uo pipefail

# The product marks this assert reads. Constants only -- this script takes a
# workdir and sources nothing else.
. "$(dirname "${BASH_SOURCE[0]}")/marks.sh"

WORKDIR="${1:-}"
[ -n "$WORKDIR" ] && [ -d "$WORKDIR" ] || { echo "assert_pfe006_farm.sh: workdir missing" >&2; exit 1; }

ORACLE_OBJECTIVE="-61.0"
TOLERANCE="0.005"
# The hand derivation for the Phase-I start gives SIX productive pricing
# rounds; DIP may re-price once more at unchanged duals. See section 3 below
# for what such a round is and why this file pins the PRODUCTIVE count.
ORACLE_PRODUCTIVE_ROUNDS=6
MAX_REPEAT_ROUNDS=1

CHILD_A=10058
CHILD_B=10048

PASS=0
FAIL=0
ok()  { echo "PASS  $*"; PASS=$((PASS + 1)); }
bad() { echo "FAIL  $*"; FAIL=$((FAIL + 1)); }

RESULTS="$WORKDIR/app/results.json"
APP_EXIT="$(cat "$WORKDIR/app_exit_code" 2>/dev/null)"
RMP_ERR="$WORKDIR/rmp.err"
RMP_OUT="$WORKDIR/rmp.out"

count()   { pf_c=$(grep -acF -- "$2" "$1" 2>/dev/null); [ -n "$pf_c" ] || pf_c=0; printf '%s' "$pf_c"; }
# A REFUSAL BY A MACHINE HOLDING A PROBLEM: a state.command_rejected record a state machine wrote (its detail names the
# machine) outside st_NONE. A machine in st_NONE holds no problem: what it refuses there is a replay to a service that has
# just started, or a command after a setup the run's own refusal ended. A record under the code that names no machine (a
# master's abort escalation) is no machine's refusal.
live_refusals() { pf_l=$(grep -aF 'state.command_rejected' "$1" 2>/dev/null | grep -aF 'machine=' | grep -avF 'state=st_NONE' | grep -c ''); printf '%s' "${pf_l:-0}"; }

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

# The PRICE VECTOR each pricing round published, one
# "<round>|<comparable>|<fpx>" line per round, in round order.
#
# The vector's IDENTITY is read from rmp.out's PF_PRICE_PUBLISH_BEGIN mark --
# n and two fingerprints, never the elements -- and keyed back to its round by
# the (subproblem_service_id, iterCount) pair the rmp.err pricing_diag publish
# line carries, so the perturbed farm exchanges, which publish under their OWN
# iterCounts, can never be mistaken for a round's own publish.
#
# FIELD 2 IS THE COMPARABLE ONE and carries n and fp, the fingerprint of the
# vector as it would PRINT at six significant digits. That is deliberate, and it
# is what the productive-round count depends on: the terminal round and a repeat
# of it can carry entries at rounding noise (of order 1e-14) that are equal to
# six digits and different in the bits, so a full-precision comparison would
# count a repeat round as productive where the hand derivation proves it is not.
# FIELD 3 IS NARRATION ONLY -- fpx, the
# same vectors at full precision, which tells a reader whether a repeat round
# is bitwise unchanged or merely unchanged to six digits. Nothing compares it.
#
# A Phase-I round publishes an EMPTY price list, which is a vector like any
# other here: n=0 with both fingerprints at the FNV offset basis. Prints NOTHING
# if any round has no matching publish block, so a parse failure reads as a
# FAIL, not as a silent zero.
#
# The mark arrives as argv[3] because the heredoc is quoted and cannot
# interpolate, and it is matched UNANCHORED: at Debug_Output 1 other prints
# leave unterminated lines, so a mark is not guaranteed to start a line.
round_vectors() {
  python3 - "$RMP_ERR" "$RMP_OUT" "$PF_MARK_PRICE_PUBLISH_BEGIN" <<'PYEOF' 2>/dev/null
import re, sys
pub = re.compile(r"phase=publish; round=(\d+); block=(\d+); "
                 r"subproblem_service_id=(\d+); iteration=(\d+)")
price = re.compile(re.escape(sys.argv[3]) +
                   r"(\d+) iter=(\d+) n=(\d+) fp=([0-9a-f]{16}) fpx=([0-9a-f]{16})")
try:
    err = open(sys.argv[1], "rb").read().decode("utf-8", "replace")
    out = open(sys.argv[2], "rb").read().decode("utf-8", "replace")
except Exception:
    sys.exit(1)
rounds = {}
for m in pub.finditer(err):
    rounds.setdefault(int(m.group(1)), []).append(
        (int(m.group(2)), m.group(3), int(m.group(4))))
if not rounds:
    sys.exit(1)
vec, vecx = {}, {}
for m in price.finditer(out):
    key = (m.group(1), int(m.group(2)))
    vec[key] = "n=%s fp=%s" % (m.group(3), m.group(4))
    vecx[key] = "fpx=%s" % m.group(5)
lines = []
for r in sorted(rounds):
    parts, partsx = [], []
    for block, block_sid, it in sorted(rounds[r]):
        if (block_sid, it) not in vec:
            sys.exit(1)
        parts.append("b%d[%s]" % (block, vec[(block_sid, it)]))
        partsx.append("b%d[%s]" % (block, vecx[(block_sid, it)]))
    lines.append("%d|%s|%s" % (r, " ".join(parts), " ".join(partsx)))
print("\n".join(lines))
PYEOF
}

# One farm stamp, flattened to "K K_eff proposed distinct admitted rej_ni
# rej_cost rej_malformed", or the empty string when the block did not farm that
# round. The regex is the stamp's own field order, so a stamp that reordered its
# fields would fail to parse rather than silently match the wrong number.
farm_stamp() {
  python3 - "$RMP_ERR" "$1" "$2" <<'PYEOF' 2>/dev/null
import re, sys
pat = re.compile(
    r"subproblem_id=(\d+); engine=(\S+?); round=(\d+); K=(\d+); K_effective=(\d+); "
    r"proposed=(\d+); distinct=(\d+); admitted=(\d+); rejected_nonimproving=(\d+); "
    r"rejected_cost=(\d+); rejected_malformed=(\d+)")
want_id, want_round = sys.argv[2], sys.argv[3]
try:
    blob = open(sys.argv[1], "rb").read().decode("utf-8", "replace")
except Exception:
    sys.exit(1)
for m in pat.finditer(blob):
    if m.group(1) == want_id and m.group(3) == want_round:
        print(" ".join([m.group(4), m.group(5), m.group(6), m.group(7),
                        m.group(8), m.group(9), m.group(10), m.group(11)]))
        break
PYEOF
}

# Every stamp in the run, as "id round K K_eff proposed distinct admitted
# rej_ni rej_cost rej_malformed" lines.
all_stamps() {
  python3 - "$RMP_ERR" <<'PYEOF' 2>/dev/null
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
}

# "<id> round <r>" -> pass/fail on the five ORACLE counters.
expect_stamp() {
  local label="$1" id="$2" round="$3" want="$4"
  local got
  got="$(farm_stamp "$id" "$round")"
  if [ -z "$got" ]; then
    bad "$label: NO farm stamp for subproblem $id at round $round (expected '$want')"
    return
  fi
  echo "      stamp $id r$round: K K_eff proposed distinct admitted rej_ni rej_cost rej_mal = $got"
  if [ "$got" = "$want" ]; then
    ok "$label: $got"
  else
    bad "$label: got '$got', ORACLE '$want' -- a disagreement here is a FINDING, not a number to adjust"
  fi
}

echo "---- pfe006-farm  THE COLUMN FARM (K = 4, epsilon 0.2, seed 20260815) ----"

#--------------------------------------------------------------------------
# 1. THE RETIREMENT ITSELF. Exit 0 with an optimal envelope, where ratchet
#    entry S1 refused this document at submit with pf_App exit 4 and
#    solver.speculation_not_executed, is the observation that retires it.
#--------------------------------------------------------------------------
if [ "$APP_EXIT" = "0" ]; then
  ok "app exit: 0 -- the document that ratchet entry S1 refused is now ACCEPTED and EXECUTED"
else
  bad "app exit: '$APP_EXIT' (expected 0)"
fi

if [ -f "$RESULTS" ]; then
  ok "results document: present at app/results.json"
else
  bad "results document: missing at app/results.json"
fi

status="$(jsonval "$RESULTS" status)"
if [ "$status" = "optimal" ]; then
  ok "envelope status: optimal"
else
  bad "envelope status: '$status' (expected optimal)"
fi

#--------------------------------------------------------------------------
# 2. THE ANSWER IS IDENTICAL. Farming buys columns per round; it does not buy
#    a better bound, a tighter formulation or a different answer.
#--------------------------------------------------------------------------
objective="$(jsonval "$RESULTS" objectiveValue)"
if [ -n "$objective" ] && python3 -c "
import sys
sys.exit(0 if abs(float('$objective') - float('$ORACLE_OBJECTIVE')) <= float('$TOLERANCE') else 1)" 2>/dev/null; then
  ok "envelope objective: $objective (ORACLE $ORACLE_OBJECTIVE +/-$TOLERANCE, the SAME optimum the K = 1 lane reaches)"
else
  bad "envelope objective: '$objective' (ORACLE $ORACLE_OBJECTIVE +/-$TOLERANCE) -- a disagreement here is a FINDING"
fi

#--------------------------------------------------------------------------
# 3. THE ROUND THE FARM SAVES -- PRODUCTIVE ROUNDS, AND THE ONE REPEAT.
#
# The hand derivation for the Phase-I start gives SIX productive pricing
# rounds, with every other value in it -- 8 stamps, the thresholds, 24
# perturbed exchanges, the round-3 paying farm at distinct 2 -- asserted below.
#
# A round after the terminal one is not Dantzig-Wolfe arithmetic: it publishes
# the IDENTICAL price vector and receives the IDENTICAL replies, so no pricing
# problem in it can see anything the terminal round did not. The reading of
# DIP, INFERRED from the source and NOT instrumented: the node early-stop in
# DecompAlgo.cpp's processNode() compares bounds with no tolerance; when
# rounding noise fails that comparison phaseUpdate moves PRICE2 -> CUT (in
# DecompAlgo.cpp), the cut call finds nothing, and phaseUpdate() sends it back
# to PRICE2 because varsThisRound > 0 -- one more pricing call at unchanged
# duals, and then DONE. (At the terminal round B's b4 and b5 price at zero, and
# entries that carry them at rounding noise rather than exactly zero are what
# that comparison is asked to swallow.)
#
# So this file pins what the derivation PROVES -- six productive rounds, a
# round being productive when its published price vector differs from the
# previous round's -- and tolerates at most one repeat round at unchanged duals.
# It never pins an observed round count: a second repeat, or a seventh
# productive round, is a FAULT. The escalate lane records the same event.
#--------------------------------------------------------------------------
rounds="$(round_count "$RMP_ERR")"
echo "      pricing rounds observed: $rounds"
vectors="$(round_vectors)"
if [ -z "$vectors" ]; then
  bad "pricing rounds: could not read a published price vector for every one of the $rounds rounds from rmp.out -- the productive-round check cannot run"
else
  echo "      --- published price vector identity per round: round | n and fp (compared) | fpx (narration only) ---"
  echo "      --- an EMPTY vector is the phase I zero vector: n=0 at the FNV offset basis ---"
  printf '%s\n' "$vectors" | sed 's/^/        /'
  n_vectors="$(printf '%s\n' "$vectors" | wc -l | tr -d ' ')"
  productive="$(printf '%s\n' "$vectors" | awk -F'|' '
    NR == 1 { n = 1; prev = $2; next }
    { if ($2 != prev) n = n + 1; prev = $2 }
    END { print n + 0 }')"
  repeats=$((rounds - productive))
  echo "      productive rounds: $productive; repeat rounds at an unchanged vector: $repeats"
  # What the second fingerprint buys. A repeat round is a repeat at SIX DIGITS,
  # which is the equality the productive count is defined on. Whether it is also
  # a repeat in the BITS is the open question the hand derivation leaves -- "one more pricing
  # call at unchanged duals" -- and this narrates the answer on every run
  # without any assertion depending on it.
  printf '%s\n' "$vectors" | awk -F'|' '
    NR == 1 { prevRound = $1; prevFp = $2; prevFpx = $3; next }
    {
      if ($2 == prevFp)
      {
        if ($3 == prevFpx)
          printf "      round %s repeats round %s BITWISE (fpx agrees)\n", $1, prevRound
        else
          printf "      round %s repeats round %s at six digits ONLY (fpx differs)\n", $1, prevRound
      }
      prevRound = $1; prevFp = $2; prevFpx = $3
    }'
  if [ "$n_vectors" != "$rounds" ]; then
    bad "pricing rounds: $n_vectors price vectors for $rounds rounds -- the two disagree, so the productive count cannot be trusted"
  elif [ "$productive" = "$ORACLE_PRODUCTIVE_ROUNDS" ] && [ "$repeats" -le "$MAX_REPEAT_ROUNDS" ]; then
    ok "pricing rounds: productive $productive, repeats $repeats (ORACLE productive $ORACLE_PRODUCTIVE_ROUNDS, at most $MAX_REPEAT_ROUNDS repeat at unchanged duals -- tests/fixtures/pfe006/README.md section 11)"
  else
    bad "pricing rounds: productive $productive, repeats $repeats (ORACLE productive $ORACLE_PRODUCTIVE_ROUNDS, repeats <= $MAX_REPEAT_ROUNDS) -- a disagreement here is a FINDING"
  fi
fi

#--------------------------------------------------------------------------
# 4. THE FARM STAMPS, against the ORACLE table.
#    Field order: K K_effective proposed distinct admitted
#                 rejected_nonimproving rejected_cost rejected_malformed
#--------------------------------------------------------------------------
echo "      --- every farm stamp in the run (id round K K_eff proposed distinct admitted rej_ni rej_cost rej_mal) ---"
all_stamps | sed 's/^/        /'

# Round 1 is DIP's first PHASE-I round. Its published vector is EMPTY (every
# reduced cost is 0), so the k = 1 folded cost is exactly 0, and 0 is strictly
# below BOTH children's convexity duals at this round -- alpha 1 for each
# (tests/fixtures/pfe006/README.md, round 1) -- so the
# gate at alpha ADMITS and both children farm. The farm is INERT and provably
# so: a multiplicative perturbation leaves zero alone, 0 * (1 + eps*u) = 0 for every
# draw, so no phase-I argmin can move. That is asserted here as distinct 1 --
# the farm proposes its K columns and finds nothing but the point it already
# had.
expect_stamp "round 1 child A ($CHILD_A): farms and is INERT -- alpha 1 admits a phase-I cost of 0" "$CHILD_A" 1 "4 4 4 1 1 0 0 0"
expect_stamp "round 1 child B ($CHILD_B): farms and is INERT -- alpha 1 admits a phase-I cost of 0" "$CHILD_B" 1 "4 4 4 1 1 0 0 0"

# Round 2 -- PHASE I again, the usage vector: both children farm and are inert.
expect_stamp "round 2 child A ($CHILD_A): the farm that gains nothing" "$CHILD_A" 2 "4 4 4 1 1 0 0 0"
expect_stamp "round 2 child B ($CHILD_B): farms and is INERT -- phase I, alpha 0.75 admits a cost of 0" "$CHILD_B" 2 "4 4 4 1 1 0 0 0"

# Rounds 4 and 5 -- B alone, distinct 1, provably inert.
expect_stamp "round 4 child B ($CHILD_B): farms, distinct 1" "$CHILD_B" 4 "4 4 4 1 1 0 0 0"
expect_stamp "round 5 child B ($CHILD_B): farms, distinct 1" "$CHILD_B" 5 "4 4 4 1 1 0 0 0"

# Round 3 is t = 212, the farm that PAYS: B's k = 1 column is b2 at folded
# cost -17.5 against alpha 7; the k = 2 and k = 3 exchanges return b2 again and
# the k = 4 exchange makes b3 optimal -- distinct 2, both improving.
expect_stamp "round 3 child B ($CHILD_B): the farm that PAYS -- b3 admitted beside b2" "$CHILD_B" 3 "4 4 4 2 2 0 0 0"
expect_stamp "round 3 child A ($CHILD_A): the farm that gains nothing" "$CHILD_A" 3 "4 4 4 1 1 0 0 0"

# Child A must NOT farm at rounds 4, 5 and 6: its k = 1 reply carries a3 at
# folded cost 1, which the gate at alpha 1 does not admit.
for r in 4 5 6; do
  got="$(farm_stamp "$CHILD_A" "$r")"
  if [ -z "$got" ]; then
    ok "round $r child A ($CHILD_A): NO farm stamp -- exhausted, its k = 1 column does not pass the gate"
  else
    bad "round $r child A ($CHILD_A): farmed ('$got') -- A's improving columns are exhausted after round 3"
  fi
done

# Round 6 is TERMINAL: B's folded minimum is 0 at b4 and b5, both already held,
# so it does not pass the gate and NO block farms. This is the ORACLE's own
# "NO farm stamp at round 6", and it holds under either threshold.
got="$(farm_stamp "$CHILD_B" 6)"
if [ -z "$got" ]; then
  ok "round 6 child B ($CHILD_B): NO farm stamp -- the terminal round, where no k = 1 column passes the gate"
else
  bad "round 6 child B ($CHILD_B): farmed ('$got') -- ORACLE says no farm stamp at round 6"
fi

#--------------------------------------------------------------------------
# 5. THE STRUCTURAL INVARIANTS, over EVERY stamp in the run.
#--------------------------------------------------------------------------
STAMP_FACTS="$(python3 - "$RMP_ERR" <<'PYEOF'
import re, sys
pat = re.compile(
    r"subproblem_id=(\d+); engine=(\S+?); round=(\d+); K=(\d+); K_effective=(\d+); "
    r"proposed=(\d+); distinct=(\d+); admitted=(\d+); rejected_nonimproving=(\d+); "
    r"rejected_cost=(\d+); rejected_malformed=(\d+)")
blob = open(sys.argv[1], "rb").read().decode("utf-8", "replace")
rows = list(pat.finditer(blob))
bad_cost = sum(1 for m in rows if m.group(10) != "0")
bad_mal  = sum(1 for m in rows if m.group(11) != "0")
bad_ord = 0
bad_eng = 0
for m in rows:
    K, keff, prop, dist, adm, rni, rc, rmal = (int(m.group(i)) for i in range(4, 12))
    if not (prop >= dist >= adm + rni + rc): bad_ord += 1
    if keff > K or keff < 1: bad_ord += 1
    if m.group(2) != "highs": bad_eng += 1
print("%d %d %d %d %d" % (len(rows), bad_cost, bad_mal, bad_ord, bad_eng))
PYEOF
)"
set -- $STAMP_FACTS
N_STAMPS="${1:-0}"; N_COST="${2:-1}"; N_MAL="${3:-1}"; N_ORD="${4:-1}"; N_ENG="${5:-1}"

# EIGHT: 1A, 1B, 2A, 2B, 3A, 3B, 4B, 5B (the schedule in the header).
if [ "$N_STAMPS" -eq 8 ]; then
  ok "farm stamps: exactly 8 in the run (A and B at rounds 1, 2 and 3; B alone at rounds 4 and 5)"
else
  bad "farm stamps: $N_STAMPS in the run (expected 8 -- the schedule in the header)"
fi

if [ "$N_COST" -eq 0 ]; then
  ok "rejected_cost: 0 on EVERY stamp -- no child's claim disagreed with the master's recomputation"
else
  bad "rejected_cost: nonzero on $N_COST stamp(s) -- an ALARM, not a statistic: transport, indexing or engine arithmetic"
fi

if [ "$N_MAL" -eq 0 ]; then
  ok "rejected_malformed: 0 on EVERY stamp -- no reply named a column the master does not hold"
else
  bad "rejected_malformed: nonzero on $N_MAL stamp(s)"
fi

if [ "$N_ORD" -eq 0 ]; then
  ok "counter identity: proposed >= distinct >= admitted + rejected_* and 1 <= K_effective <= K on every stamp"
else
  bad "counter identity: violated on $N_ORD stamp(s) -- a defect in the counters"
fi

if [ "$N_ENG" -eq 0 ]; then
  ok "stamp engine: every farm stamp names highs, the engine both children are bound to"
else
  bad "stamp engine: $N_ENG stamp(s) name an engine other than highs"
fi

#--------------------------------------------------------------------------
# 6. THE EXCHANGES ACTUALLY HAPPENED ON THE WIRE.
#
# EIGHT stamps at K_effective 4 means 8 x 3 = 24 PERTURBED exchanges were
# issued on top of the k = 1 exchanges of each block.
# Asserted on the farm's own publish records so that a farm
# which stamped without exchanging -- the one failure mode a stamp cannot
# detect about itself -- is caught.
#--------------------------------------------------------------------------
farm_sent=$(grep -ac -- 'phase=farm_publish' "$RMP_ERR" 2>/dev/null); [ -n "$farm_sent" ] || farm_sent=0
farm_filled=$(grep -ac -- 'phase=farm_reply' "$RMP_ERR" 2>/dev/null); [ -n "$farm_filled" ] || farm_filled=0
echo "      farmed exchanges: $farm_sent published, $farm_filled replies recorded"
if [ "$farm_sent" -eq 24 ] && [ "$farm_filled" -eq 24 ]; then
  ok "farmed exchanges: 24 published and 24 answered (8 farming block-rounds x 3 perturbed exchanges)"
else
  bad "farmed exchanges: $farm_sent published, $farm_filled answered (expected 24 and 24)"
fi

#--------------------------------------------------------------------------
# 7. Provenance and the state machines, exactly as the K = 1 lane asserts them.
#--------------------------------------------------------------------------
pricing="$(jsonval "$RESULTS" provenance.pricing)"
if [ "$pricing" = "distributed" ]; then
  ok "envelope provenance: pricing = distributed"
else
  bad "envelope provenance: pricing = '$pricing' (expected distributed)"
fi

rejected=0

live=0
for f in "$WORKDIR"/rmp.out "$WORKDIR"/rmp.err "$WORKDIR"/sub1.out "$WORKDIR"/sub1.err "$WORKDIR"/sub2.out "$WORKDIR"/sub2.err; do
  n=$(count "$f" "state.command_rejected")
  rejected=$((rejected + n))
  live=$((live + $(live_refusals "$f")))
done
if [ "$rejected" -eq 0 ]; then
  ok "state machines: zero state.command_rejected records on any stream -- K exchanges are ONE round, not K rounds"
elif [ "$live" -eq 0 ]; then
  ok "state machines: no command refused by a machine holding a problem ($rejected record(s) of a machine in st_NONE or naming none)"
else
  bad "state machines: $live state.command_rejected record(s)"
fi

echo "----"
if [ "$FAIL" -eq 0 ]; then
  echo "ASSERT PASS  (pfe006-farm) -- $PASS check(s)"
  exit 0
fi
echo "ASSERT FAIL  (pfe006-farm) -- $PASS passed, $FAIL failed"
exit 1
