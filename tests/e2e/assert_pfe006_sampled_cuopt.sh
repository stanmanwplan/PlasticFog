#!/usr/bin/env bash
#
# assert_pfe006_sampled_cuopt.sh -- the GATED pfe006 SAMPLED CUOPT TWIN assertions.
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# Usage:
#   assert_pfe006_sampled_cuopt.sh <workdir>
#
# THE SAMPLED CERTIFICATION POLICY ON CLAIMS A REAL ENGINE LEFT UNPROVEN.
#
# Lane pfe006-sampled runs the same policy on highs, which answers
# caps().proofStatuses TRUE, so it sets PF_PRICING_FORCE_UNPROVEN=10058,10048
# to put both children's claims in the unproven state a policy decides on.
# cuopt answers caps().proofStatuses FALSE: its emptiness claims are unproven
# on their own merits, so this lane sets NO hook and this script refuses to
# pass with one set.
#
# THE DOCUMENT is Pf_e006_sampled_cuopt.problem.json: the sampled document
# with problem.id, BOTH children's solver.engine (highs -> cuopt) and the first
# description sentence changed, and nothing else. Mode 'sampled', sampleRate
# 0.5, seed 20260916, K = 1, master still dip.
#
# WHAT IS ASSERTED, each a property of the mechanism and not of a vertex:
#
#   objective == -61       the policy decides WHEN a claim is checked, never
#                          WHAT the answer is.
#   status feasible,       cuopt's claims carry no proof and stay unproven
#   exit 10                after the re-ask, so the campaign's proof is withheld.
#   cuopt ran at BOTH      read off the engine layer's own stamp; zero highs
#   children               solves, because no binding here names highs.
#   claims >= 1            cuopt offers no proof machinery on this path, so an
#                          emptiness claim it makes MUST be ledgered. A zero is
#                          a discovery, not a pass.
#   every draw, at its     each draw the run takes is
#   index                  pf_CertificationDraw(20260916, <child>, <round>):
#                          its VALUE is the PRNG's, so it is checked at 17
#                          significant digits against this script's own
#                          SplitMix64 stream, itself checked first against the
#                          six values pf_SpeculationPrng_Tests pins at this
#                          seed's consumed tuples and the all-zero default.
#                          WHICH claims take a draw is the engine's, so that
#                          is RECORDED.
#   every decision         a draw below sampleRate certifies inline and one at
#                          or above it skips: the policy's rule, on whatever
#                          rounds the claims fall.
#   D7 identities 1 to 4   as lanes pfe006-sampled and pfe006-debt-cuopt state
#                          them, on this run's own settlement.
#   terminal claims        NO residual entry names the terminal round, read
#   settled                out of the settlement stamp: interior debt may
#                          survive a run, terminal debt may not.
#   zero farm stamps       this document carries no speculation block.
#   no command_rejected    a rider is an ordinary reduced-costs cycle.
#   1 <= rounds <= 12      a LIVENESS bound; the round count is RECORDED.
#
# RECORDED, asserted by nobody: the round count, the cuopt solve count per
# child, every certification event, every draw with its child and round, and
# the settlement (claims, certified_inline, skipped, certified_at_terminal,
# residual).
#
# Exit status: 0 PASS, 1 FAIL.

set -uo pipefail

WORKDIR="${1:-}"
[ -n "$WORKDIR" ] && [ -d "$WORKDIR" ] || { echo "assert_pfe006_sampled_cuopt.sh: workdir missing" >&2; exit 1; }

ORACLE_OBJECTIVE="-61.0"
TOLERANCE="0.005"
LIVENESS_MAX_ROUNDS=12
POLICY_SEED=20260916
SAMPLE_RATE="0.5"

DOCUMENT="$WORKDIR/app/Pf_e006_sampled_cuopt.problem.json"

PASS=0
FAIL=0
ok()  { echo "PASS  $*"; PASS=$((PASS + 1)); }
bad() { echo "FAIL  $*"; FAIL=$((FAIL + 1)); }

RESULTS="$WORKDIR/app/results.json"
APP_EXIT="$(cat "$WORKDIR/app_exit_code" 2>/dev/null)"
RMP_ERR="$WORKDIR/rmp.err"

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

rider_exchanges() {
  grep -acE 'phase=rider_publish; round=[0-9]+; block=[0-9]+; subproblem_service_id=[0-9]+; iteration=[0-9]+; outcome=sent' "$RMP_ERR" 2>/dev/null | tr -d ' '
}

echo "---- pfe006-sampled-cuopt  THE SAMPLED CUOPT TWIN (sampled p = 0.5, seed 20260916, K = 1; BOTH children on cuopt, NO hook) ----"

#--------------------------------------------------------------------------
# 0. NO TEST HOOK. Asserted FIRST, because it is the lane's whole premise.
#--------------------------------------------------------------------------
if [ -z "${PF_PRICING_FORCE_UNPROVEN:-}" ]; then
  ok "hook: PF_PRICING_FORCE_UNPROVEN is NOT set -- every unproven claim below is cuopt's own"
else
  bad "hook: PF_PRICING_FORCE_UNPROVEN='$PF_PRICING_FORCE_UNPROVEN' -- with it set this lane proves nothing about the engine"
fi

if [ -z "${PF_PRICING_FORCE_FALSE_EMPTY:-}" ]; then
  ok "hook: PF_PRICING_FORCE_FALSE_EMPTY is NOT set -- no claim on this lane is manufactured"
else
  bad "hook: PF_PRICING_FORCE_FALSE_EMPTY='$PF_PRICING_FORCE_FALSE_EMPTY' -- it must NOT be set on this lane"
fi

#--------------------------------------------------------------------------
# 1. THE DOCUMENT THAT RAN, read off the STAGED copy.
#--------------------------------------------------------------------------
DOC_FACTS="$(python3 - "$DOCUMENT" <<'PYEOF' 2>/dev/null
import json, sys
try:
    doc = json.load(open(sys.argv[1]))
except Exception:
    sys.exit(1)
nodes = doc["topology"]["nodes"]
mode = 0
cuopt = 0
spec = 0
for n in ("child_a", "child_b"):
    s = nodes[n]["services"]["priceSubproblem"]["solver"]
    p = s.get("guarantee", {}).get("certification", {}).get("policy", {})
    if p.get("mode") == "sampled" and p.get("sampleRate") == 0.5 and p.get("seed") == 20260916:
        mode += 1
    if s.get("engine") == "cuopt":
        cuopt += 1
    if "speculation" in s:
        spec += 1
master = nodes["root"]["services"]["priceMaster"]["solver"]["engine"]
print("%s %d %d %d %s" % (doc["problem"]["id"], mode, cuopt, spec, master))
PYEOF
)"
set -- $DOC_FACTS
DOC_ID="${1:-}"; DOC_MODE="${2:-0}"; DOC_CUOPT="${3:-0}"; DOC_SPEC="${4:-9}"; DOC_MASTER="${5:-}"

if [ "$DOC_ID" = "pfe006_sampled_cuopt" ]; then
  ok "document: the staged definition is problem.id pfe006_sampled_cuopt"
else
  bad "document: staged problem.id is '$DOC_ID' (expected pfe006_sampled_cuopt)"
fi

if [ "$DOC_MODE" = "2" ]; then
  ok "carriage: certification policy mode sampled, sampleRate 0.5, seed 20260916 on BOTH children in the staged document"
else
  bad "carriage: $DOC_MODE of 2 children carry mode sampled sampleRate 0.5 seed 20260916"
fi

if [ "$DOC_CUOPT" = "2" ]; then
  ok "binding: BOTH children bind solver.engine cuopt in the staged document"
else
  bad "binding: $DOC_CUOPT of 2 children bind cuopt in the staged document"
fi

if [ "$DOC_SPEC" = "0" ]; then
  ok "binding: NO solver.speculation block on either child -- K = 1, so the farm never runs"
else
  bad "binding: $DOC_SPEC child(ren) carry solver.speculation on a K = 1 document"
fi

if [ "$DOC_MASTER" = "dip" ]; then
  ok "binding: the price master still binds dip -- the only engine legal there"
else
  bad "binding: the price master binds '$DOC_MASTER' (expected dip)"
fi

#--------------------------------------------------------------------------
# 2. THE RUN COMPLETED, AND THE ANSWER IS UNCHANGED.
#--------------------------------------------------------------------------
# cuopt's emptiness claims carry no proof and stay unproven after the re-ask, so the proof is withheld: exit 10
if [ "$APP_EXIT" = "10" ]; then
  ok "app exit: 10"
else
  bad "app exit: '$APP_EXIT' (expected 10)"
fi

if [ -f "$RESULTS" ]; then
  ok "results document: present at app/results.json"
else
  bad "results document: missing at app/results.json"
fi

status="$(jsonval "$RESULTS" status)"
# cuopt's emptiness claims carry no proof and stay unproven after the re-ask, so the proof is withheld: feasible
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
  ok "envelope objective: $objective (ORACLE $ORACLE_OBJECTIVE +/-$TOLERANCE, the SAME optimum the CPU lanes reach)"
else
  bad "envelope objective: '$objective' (ORACLE $ORACLE_OBJECTIVE +/-$TOLERANCE) -- a disagreement here is a FINDING"
fi

rounds="$(round_count "$RMP_ERR")"
echo "      RECORDED -- pricing rounds observed: $rounds"
if [ -n "$rounds" ] && [ "$rounds" -ge 1 ] && [ "$rounds" -le "$LIVENESS_MAX_ROUNDS" ]; then
  ok "pricing rounds: $rounds (bound: 1 <= rounds <= $LIVENESS_MAX_ROUNDS -- a LIVENESS bound, not a predicted schedule)"
else
  bad "pricing rounds: '$rounds' outside the liveness bound 1..$LIVENESS_MAX_ROUNDS"
fi

#--------------------------------------------------------------------------
# 3. cuopt ACTUALLY RAN, at BOTH children, and highs did not.
#--------------------------------------------------------------------------
cuopt_a="$(countre "$WORKDIR/sub1.err" 'engine=cuopt; role=price_subproblem')"
cuopt_b="$(countre "$WORKDIR/sub2.err" 'engine=cuopt; role=price_subproblem')"
echo "      RECORDED -- cuopt price-subproblem solves: sub1=$cuopt_a sub2=$cuopt_b"
if [ "$cuopt_a" -ge 1 ] && [ "$cuopt_b" -ge 1 ]; then
  ok "engine identity: cuopt performed $cuopt_a and $cuopt_b price-subproblem solve(s) -- it ran at BOTH children"
else
  bad "engine identity: cuopt stamps sub1=$cuopt_a sub2=$cuopt_b -- both children bind cuopt and both must show one"
fi

highs_solves=0
for d in sub1 sub2; do
  highs_solves=$((highs_solves + $(countre "$WORKDIR/$d.err" 'engine=highs; role=price_subproblem')))
done
if [ "$highs_solves" -eq 0 ]; then
  ok "engine identity: ZERO highs price-subproblem solves -- no binding in this document names highs"
else
  bad "engine identity: $highs_solves highs price-subproblem solve(s) on a document that binds cuopt at both children"
fi

#--------------------------------------------------------------------------
# 4. THE LEDGER AND THE DRAWS. Every event and every draw RECORDED; every
#    draw's value checked at its index; every decision checked against it.
#--------------------------------------------------------------------------
echo "      RECORDED -- every certification event in the run (block round event):"
cert_events | sed 's/^/        /'

proven_empty="$(count_events proven_empty)"
echo "      RECORDED -- proven_empty events (a claim the engine settled for itself): $proven_empty"

echo "      RECORDED -- every draw taken (block round event draw):"
grep -aoE 'block=[0-9]+; round=[0-9]+; event=[a-z_]+; draw=[0-9.eE+-]+' "$RMP_ERR" 2>/dev/null | sed 's/^/        /'

# THE STREAM, rebuilt here: pf_SpeculationPrng.h's SplitMix64, absorbing the
# child's service id and the round into the seed, one unit draw. It is checked
# against the six pinned values before any run draw is judged by it, so a
# script that disagreed with the PRNG would fail here and not blame the run.
DRAW_CHECK="$(python3 - "$RMP_ERR" "$POLICY_SEED" "$SAMPLE_RATE" <<'PYEOF' 2>/dev/null
import re, sys
MASK = (1 << 64) - 1
def nxt(state):
    state = (state + 0x9E3779B97F4A7C15) & MASK
    z = state
    z = ((z ^ (z >> 30)) * 0xBF58476D1CE4E5B9) & MASK
    z = ((z ^ (z >> 27)) * 0x94D049BB133111EB) & MASK
    return state, z ^ (z >> 31)
def absorb(state, field):
    _, word = nxt(state ^ field)
    return word
def draw(seed, block, rnd):
    state = absorb(absorb(seed, block), rnd)
    _, z = nxt(state)
    return (z >> 11) * 2.0 ** -53
pins = [(20260916, 10058, 4, "0.87150164279795583"), (20260916, 10058, 5, "0.042528866282615985"),
        (20260916, 10058, 6, "0.56627762073313936"), (20260916, 10058, 7, "0.60551957115715138"),
        (20260916, 10048, 7, "0.43680814135176171"), (0, 0, 1, "0.26913031959045408")]
pinned = sum(1 for s, b, r, w in pins if "%.17g" % draw(s, b, r) == w)
print("PINS %d %d" % (pinned, len(pins)))
seed, rate = int(sys.argv[2]), float(sys.argv[3])
blob = open(sys.argv[1], "rb").read().decode("utf-8", "replace")
pat = re.compile(r"block=(\d+); round=(\d+); event=([a-z_]+); draw=([0-9.eE+-]+)")
for m in pat.finditer(blob):
    block, rnd, event, got = int(m.group(1)), int(m.group(2)), m.group(3), m.group(4)
    want = "%.17g" % draw(seed, block, rnd)
    value_ok = float(got) == float(want)
    side_ok = (event == "certified_inline" and float(got) < rate) or \
              (event == "sampled_skip" and float(got) >= rate)
    print("DRAW %d %d %s %s %s %s %s" % (block, rnd, event, got, want,
          "value_ok" if value_ok else "VALUE_WRONG", "side_ok" if side_ok else "SIDE_WRONG"))
PYEOF
)"
pins_line="$(printf '%s\n' "$DRAW_CHECK" | grep -aE '^PINS ' | head -1)"
set -- $pins_line
if [ "${2:-0}" = "6" ] && [ "${3:-0}" = "6" ]; then
  ok "draw stream: this script's SplitMix64 reproduces all 6 pinned pf_CertificationDraw values at 17 significant digits"
else
  bad "draw stream: the script's stream reproduces '${2:-?}' of '${3:-?}' pinned values -- the stream is wrong, not the run"
fi

draws_taken="$(printf '%s\n' "$DRAW_CHECK" | grep -acE '^DRAW ')"
draws_value="$(printf '%s\n' "$DRAW_CHECK" | grep -acE '^DRAW .* value_ok ')"
draws_side="$(printf '%s\n' "$DRAW_CHECK" | grep -acE '^DRAW .* side_ok$')"
echo "      RECORDED -- draws taken: $draws_taken"
printf '%s\n' "$DRAW_CHECK" | grep -aE '^DRAW ' | \
  awk '{ printf "        child %s round %s %s draw=%s stream=%s %s %s\n", $2, $3, $4, $5, $6, $7, $8 }'
# a sampling lane that took no draw sampled nothing: 0 of 0 is not a pass
if [ "$draws_taken" -ge 1 ] && [ "$draws_value" = "$draws_taken" ]; then
  ok "draw values: all $draws_taken draw(s) equal pf_CertificationDraw($POLICY_SEED, <child>, <round>) at 17 significant digits"
else
  bad "draw values: $draws_value of $draws_taken draw(s) equal the stream at their index -- a disagreement here is a FINDING about the PRNG, the seed or the round numbering"
fi
if [ "$draws_taken" -ge 1 ] && [ "$draws_side" = "$draws_taken" ]; then
  ok "decisions: every draw below $SAMPLE_RATE certified inline and every draw at or above it skipped ($draws_taken of $draws_taken)"
else
  bad "decisions: $draws_side of $draws_taken draw(s) decided on the side of $SAMPLE_RATE the policy's rule gives"
fi

echo "      RECORDED -- the settlement stamp:"
grep -aoE 'event=terminal_settle[^"]*' "$RMP_ERR" 2>/dev/null | sed 's/^/        /'

if grep -aqE 'event=terminal_settle' "$RMP_ERR" 2>/dev/null; then
  ok "settlement stamp: present -- the run reached a TRUE terminal and settled"
else
  bad "settlement stamp: ABSENT -- the run converged without settling its ledger"
fi

claims="$(settle claims)"
inline="$(settle certified_inline)"
skipped="$(settle skipped)"
atterm="$(settle certified_at_terminal)"
residual="$(settle residual_debt)"
auditf="$(settle audit_failures)"
escal="$(settle escalated)"
audsettled="$(settle audit_settled)"
term_round="$(settle round)"
residual_named="$(settle residual)"

echo "      RECORDED -- claims=$claims certified_inline=$inline skipped=$skipped \
certified_at_terminal=$atterm audit_failures=$auditf escalated=$escal residual_debt=$residual"
echo "      RECORDED -- terminal round=$term_round; residual named: ${residual_named:-<none>}"
echo "      RECORDED -- rider exchanges published: $(rider_exchanges)"

if [ -n "$claims" ] && [ "$claims" -ge 1 ]; then
  ok "claims: $claims (ORACLE >= 1 -- cuopt offers no proof machinery on this path, so its emptiness claims MUST be ledgered)"
else
  bad "claims: '$claims' -- ZERO ledgered claims with NO hook set. cuopt answers caps().proofStatuses FALSE, so every \
emptiness claim it makes must be unproven and must be ledgered. $proven_empty proven_empty event(s) were recorded above: \
if that number is nonzero the replies arrived carrying the 'proven' token. A DISCOVERY, NOT A NUMBER TO ADJUST."
fi

#--------------------------------------------------------------------------
# 5. THE D7 IDENTITIES, on this run's own settlement, as lanes pfe006-sampled
#    and pfe006-debt-cuopt number them.
#--------------------------------------------------------------------------
clean=$(( ${inline:-0} - ${audsettled:-0} ))
if [ -n "$claims" ] && [ -n "$inline" ] && [ -n "$skipped" ] && [ -n "$audsettled" ] && \
   [ "$claims" = "$(( clean + audsettled + skipped ))" ]; then
  ok "D7 identity 1: claims ($claims) == certified_clean ($clean) + audit_settled ($audsettled) + skipped ($skipped)"
else
  bad "D7 identity 1 VIOLATED: claims '$claims' != $clean + $audsettled + $skipped"
fi

if [ -n "$skipped" ] && [ -n "$atterm" ] && [ "$skipped" -ge "$atterm" ]; then
  ok "D7 identity 2: skipped ($skipped) >= certified_at_terminal ($atterm)"
else
  bad "D7 identity 2 VIOLATED: skipped '$skipped' < certified_at_terminal '$atterm'"
fi

d7three=1
if [ -z "$audsettled" ] || [ -z "$inline" ] || [ -z "$atterm" ] || \
   [ "$audsettled" -gt "$(( inline + atterm ))" ]; then d7three=0; fi
if [ "$auditf" = "0" ] || [ "$escal" = "0" ]; then
  [ "$audsettled" = "0" ] || d7three=0
fi
if [ "$d7three" = "1" ]; then
  ok "D7 identity 3: audit_settled ($audsettled) <= certified_inline ($inline) + certified_at_terminal ($atterm), and 0 unless audit_failures ($auditf) >= 1 with escalated ($escal)"
else
  bad "D7 identity 3 VIOLATED: audit_settled '$audsettled' vs certified_inline '$inline' + certified_at_terminal '$atterm', audit_failures '$auditf', escalated '$escal'"
fi

if [ -n "$residual" ] && [ -n "$skipped" ] && [ -n "$atterm" ] && [ "$residual" = "$(( skipped - atterm ))" ]; then
  ok "D7 identity 4: residual_debt ($residual) == skipped ($skipped) - certified_at_terminal ($atterm)"
else
  bad "D7 identity 4 VIOLATED: residual_debt '$residual' != '$skipped' - '$atterm'"
fi

#--------------------------------------------------------------------------
# 6. THE TERMINAL INVARIANT: no residual claim carries the TERMINAL round.
#--------------------------------------------------------------------------
if [ -z "$term_round" ]; then
  bad "terminal invariant: no terminal round in the settlement stamp -- nothing to check against"
else
  stuck=0
  for entry in $(printf '%s' "${residual_named:-}" | tr ',' ' '); do
    case "$entry" in
      *@"$term_round") stuck=$((stuck + 1)) ;;
    esac
  done
  if [ "$stuck" -eq 0 ]; then
    ok "every terminal claim proven-or-certified: NO residual entry carries the terminal round ($term_round)"
  else
    bad "terminal invariant VIOLATED: $stuck residual entry/entries carry the terminal round ($term_round) -- \
the run converged on an unproven, uncertified claim"
  fi
fi

#--------------------------------------------------------------------------
# 7. DEFAULTS OFF, and the state machines.
#--------------------------------------------------------------------------
farm_stamps="$(grep -acE 'K_effective=' "$RMP_ERR" 2>/dev/null | tr -d ' ')"
if [ "$farm_stamps" = "0" ]; then
  ok "defaults off: ZERO farm stamps -- this document carries no speculation block"
else
  bad "defaults off: $farm_stamps farm stamp(s) on a document with no speculation block"
fi

rejected=0
for stream in "$WORKDIR"/*.out "$WORKDIR"/*.err; do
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
if [ "$FAIL" -eq 0 ]; then
  echo "ASSERT PASS  (pfe006-sampled-cuopt) -- $PASS check(s)"
  exit 0
fi
echo "ASSERT FAIL  (pfe006-sampled-cuopt) -- $PASS passed, $FAIL failed"
exit 1
