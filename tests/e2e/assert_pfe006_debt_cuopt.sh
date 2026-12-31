#!/usr/bin/env bash
#
# assert_pfe006_debt_cuopt.sh -- the GATED pfe006 DEBT CUOPT TWIN assertions.
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# Usage:
#   assert_pfe006_debt_cuopt.sh <workdir>
#
# THIS IS THE CERTIFICATION POLICY'S ONE RUN ON GENUINELY UNPROVEN CLAIMS,
# and that sentence is the whole reason the lane exists.
#
# Every other proof-debt lane -- pfe006-debt, pfe006-sampled,
# pfe006-escalate -- runs on highs, which answers caps().proofStatuses TRUE. On
# that engine every emptiness claim is proven by the engine that made it, so
# nothing would ever be ledgered and the ledger would have nothing to hold. All
# three lanes therefore set PF_PRICING_FORCE_UNPROVEN=1 and MANUFACTURE the
# unproven state their claims must be in. The mechanism is proved; the
# PREMISE is simulated.
#
# cuopt answers caps().proofStatuses FALSE. On a real device its emptiness
# claims are unproven ON THEIR OWN MERITS, with no hook set and none allowed --
# so the ledger here holds debt that a real engine really incurred. THAT is the
# thing no environment variable can simulate, and it is what this lane measures.
#
# THE DOCUMENT is Pf_e006_debt_cuopt.problem.json: the debt
# document with problem.id changed, BOTH children's solver.engine moved from
# highs to cuopt, and its first description sentence rewritten, and NOTHING
# else. mode 'terminal_only', seed 20260816, K = 1, master still dip.
#
# WHAT IS ASSERTED, AND WHY EACH ONE IS A THEOREM RATHER THAN A CPU TABLE.
#
#   objective == -61       A certification policy decides WHEN a claim is
#                          checked. It must never decide WHAT the answer is,
#                          and neither must the engine that makes the claim.
#   status feasible,       cuopt's claims carry no proof and stay unproven
#   exit 10                after the re-ask, so the campaign's proof is withheld.
#   cuopt ran at BOTH      read off the engine layer's own stamp; zero highs
#   children               solves, because no binding here names highs.
#   claims >= 1            THE PREMISE, MEASURED. cuopt offers no proof
#                          machinery on this path, so an emptiness claim it
#                          makes MUST be ledgered. If this is ZERO the lane is
#                          a DISCOVERY rather than a pass: something made the
#                          replies proven, and the proven_empty count printed
#                          beside this check is the evidence to start from.
#                          It is asserted as >= 1 and NOT as a count, because
#                          how many claims arise depends on which vertices
#                          cuopt returns, and that is not a property of the
#                          mechanism.
#   certified_inline == 0  THE terminal_only THEOREM. The mode's entire content
#                          is that no claim is certified inline. This holds for
#                          every engine, every vertex and every schedule.
#   D7 identity 1          claims == certified_clean + audit_settled + skipped,
#                          where certified_clean := certified_inline -
#                          audit_settled. Every claim leaves the decision
#                          point exactly one way; the certified total is
#                          REPORTED SPLIT, so a reader sees the clean part and
#                          the `audit_settled` part as two addends instead of one
#                          number that silently contains both.
#   D7 identity 2          skipped >= certified_at_terminal. The interception
#                          can only settle claims that were skipped.
#   D7 identity 3          RESERVED -- the `audit_settled` tie
#                          (audit_settled <= certified_inline +
#                          certified_at_terminal, and audit_settled == 0
#                          whenever audit_failures == 0 or escalated == 0),
#                          asserted in the three CPU lanes. It is not asserted
#                          here, and the number is held rather than reused so
#                          that one D7 number means one statement across every
#                          lane that carries it.
#   D7 identity 4          residual == skipped - certified_at_terminal. What is
#                          left is what is deferred and never settled.
#   terminal claims settled
#                          NO residual entry names the TERMINAL round, read out
#                          of the settlement stamp itself rather than assumed.
#                          This is the terminal invariant: interior debt may
#                          survive a run, terminal debt may not, because only a
#                          terminal claim can cost the answer.
#   zero farm stamps       this document carries no speculation block.
#   no command_rejected    a rider is an ORDINARY reduced-costs cycle.
#   1 <= rounds <= 12      A LIVENESS BOUND. K = 1 takes seven rounds on highs;
#                          what it takes on cuopt is RECORDED, never asserted.
#
# EVERY per-event and per-settlement VALUE IS PRINTED AND NONE IS COMPARED
# AGAINST A CPU TABLE. The proof tokens, the claim rounds, the skip counts and
# the named residual debt are the measurement this lane exists to take.
#
# NO TEST HOOK IS SET ON THIS LANE and the script proves it before anything
# else, because with PF_PRICING_FORCE_UNPROVEN set every claim below would be
# the harness's doing and the lane's entire premise would evaporate.
#
# Exit status: 0 PASS, 1 FAIL.

set -uo pipefail

WORKDIR="${1:-}"
[ -n "$WORKDIR" ] && [ -d "$WORKDIR" ] || { echo "assert_pfe006_debt_cuopt.sh: workdir missing" >&2; exit 1; }

ORACLE_OBJECTIVE="-61.0"
TOLERANCE="0.005"
LIVENESS_MAX_ROUNDS=12

CHILD_A=10058
CHILD_B=10048

DOCUMENT="$WORKDIR/app/Pf_e006_debt_cuopt.problem.json"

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

echo "---- pfe006-debt-cuopt  THE DEBT CUOPT TWIN (terminal_only, seed 20260816, K = 1; BOTH children on cuopt, NO hook) ----"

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
    if p.get("mode") == "terminal_only" and p.get("seed") == 20260816:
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

if [ "$DOC_ID" = "pfe006_debt_cuopt" ]; then
  ok "document: the staged definition is problem.id pfe006_debt_cuopt"
else
  bad "document: staged problem.id is '$DOC_ID' (expected pfe006_debt_cuopt)"
fi

if [ "$DOC_MODE" = "2" ]; then
  ok "carriage: certification policy mode terminal_only seed 20260816 on BOTH children in the staged document"
else
  bad "carriage: $DOC_MODE of 2 children carry mode terminal_only seed 20260816"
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
# 4. THE LEDGER. Every event RECORDED; the PREMISE asserted.
#--------------------------------------------------------------------------
echo "      RECORDED -- every certification event in the run (block round event):"
cert_events | sed 's/^/        /'

proven_empty="$(count_events proven_empty)"
echo "      RECORDED -- proven_empty events (a claim the engine settled for itself): $proven_empty"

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
# The settlement stamp's `audit_settled` term: D7 identity 1 below reports the
# certified total split into its clean and `audit_settled` addends, so it has to
# read the tainted one.
audsettled="$(settle audit_settled)"
term_round="$(settle round)"
residual_named="$(settle residual)"

echo "      RECORDED -- claims=$claims certified_inline=$inline skipped=$skipped \
certified_at_terminal=$atterm audit_failures=$auditf escalated=$escal residual_debt=$residual"
echo "      RECORDED -- terminal round=$term_round; residual named: ${residual_named:-<none>}"
echo "      RECORDED -- rider exchanges published: $(rider_exchanges)"

# THE PREMISE. A zero here is a DISCOVERY, not a pass, and the message says
# where to look: something made cuopt's replies proven.
if [ -n "$claims" ] && [ "$claims" -ge 1 ]; then
  ok "claims: $claims (ORACLE >= 1 -- cuopt offers no proof machinery on this path, so its emptiness claims MUST be ledgered)"
else
  bad "claims: '$claims' -- ZERO ledgered claims with NO hook set. cuopt answers caps().proofStatuses FALSE, so every \
emptiness claim it makes must be unproven and must be ledgered. $proven_empty proven_empty event(s) were recorded above: \
if that number is nonzero the replies arrived carrying the 'proven' token and the adapter's caps()/proof-token wiring \
is the place to look. THIS IS A DISCOVERY, NOT A NUMBER TO ADJUST."
fi

#--------------------------------------------------------------------------
# 5. THE terminal_only THEOREM.
#--------------------------------------------------------------------------
if [ "$inline" = "0" ]; then
  ok "certified_inline: 0 (the terminal_only THEOREM -- the mode's entire content is that nothing is certified inline)"
else
  bad "certified_inline: '$inline' (ORACLE 0 for terminal_only) -- a disagreement here is a FINDING"
fi

inline_events="$(count_events certified_inline)"
if [ "$inline_events" = "0" ]; then
  ok "certified_inline events: 0 on the event stream as well as in the settlement"
else
  bad "certified_inline events: $inline_events on the event stream although the settlement says $inline"
fi

#--------------------------------------------------------------------------
# 6. THE D7 IDENTITIES, on THIS RUN's own recorded numbers.
#--------------------------------------------------------------------------
# Identity 1 splits the certified total into a CLEAN addend and an
# `audit_settled` one, as the three CPU lanes state it, so ONE D7 NUMBER NAMES
# ONE STATEMENT in every lane that carries it. On THIS lane the split changes
# no number: the document is terminal_only and carries no speculation block,
# so no `audit_fail` can arise, escalation never fires, `audit_settled` is 0,
# and certified_clean == certified_inline.
clean=$(( inline - audsettled ))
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

# Identity 4, not 3: the three CPU lanes' identity 3 is the `audit_settled` tie,
# a different statement, and one D7 number names one statement in every lane.
if [ -n "$residual" ] && [ -n "$skipped" ] && [ -n "$atterm" ] && [ "$residual" = "$(( skipped - atterm ))" ]; then
  ok "D7 identity 4: residual_debt ($residual) == skipped ($skipped) - certified_at_terminal ($atterm)"
else
  bad "D7 identity 4 VIOLATED: residual_debt '$residual' != '$skipped' - '$atterm'"
fi

#--------------------------------------------------------------------------
# 7. THE TERMINAL INVARIANT: no residual claim carries the TERMINAL round.
#    Interior debt may survive a run; terminal debt may not, because only a
#    terminal claim can cost the answer.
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
# 8. DEFAULTS OFF, and the state machines.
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
  echo "ASSERT PASS  (pfe006-debt-cuopt) -- $PASS check(s)"
  exit 0
fi
echo "ASSERT FAIL  (pfe006-debt-cuopt) -- $PASS passed, $FAIL failed"
exit 1
