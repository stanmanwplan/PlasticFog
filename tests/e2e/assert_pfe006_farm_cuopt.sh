#!/usr/bin/env bash
#
# assert_pfe006_farm_cuopt.sh -- the GATED pfe006 FARM CUOPT TWIN assertions.
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# Usage:
#   assert_pfe006_farm_cuopt.sh <workdir>
#
# WHAT THIS LANE IS FOR, AND WHY IT ASSERTS SO MUCH LESS THAN pfe006-farm.
#
# It runs Pf_e006_farm_cuopt.problem.json -- the farm document
# with problem.id changed, BOTH children's solver.engine moved from highs to
# cuopt, and its first description sentence rewritten, and NOTHING else (but,
# also the debt twin's terminal-only certification policy). The
# master stays dip, because dip is the only engine legal at a price master.
#
# THEOREMS AND TOLERANCES ONLY. pfe006-farm asserts a SCHEDULE: which block
# farms at which round, with proposed/distinct/admitted counted exactly, all of
# it derived on paper against highs' vertex selection. NONE OF THAT
# TRANSFERS. A different LP engine may return a different optimal vertex of the
# same face, and on this fixture several options tie; which one cuopt hands back
# lawfully changes which perturbed columns are distinct and which are admitted.
# A lane that copied the CPU table here would be asserting that cuopt makes the
# same arbitrary choice highs makes, which is not a property of the mechanism
# and is not something the derivation proves.
#
# So this lane asserts what the MECHANISM guarantees regardless of vertex:
#
#   objective == -61     THE ONE NUMBER THAT MAY NOT MOVE. Farming buys columns
#                        per round; changing the engine that produces them
#                        changes neither the feasible region nor the optimum.
#                        Two engines and one answer.
#   status feasible,       cuopt's claims carry no proof and stay unproven
#   exit 10                after the re-ask, so the campaign's proof is withheld.
#   cuopt actually ran   at BOTH children, read off the engine layer's own
#                        stamp, exactly as assert_cuopt_roles_smoke.sh reads it.
#                        Without this the lane could be green on a silent
#                        fallback to a CPU engine and would prove nothing.
#   zero highs stamps    the negative half of the same claim: no binding in this
#                        document names highs, so a highs price solve would mean
#                        the document is not the one that ran.
#   speculation carried  on BOTH children, checked in the STAGED document rather
#                        than inferred from behaviour -- a block that never
#                        passes the admission gate emits no stamp, so absence of
#                        a stamp is not absence of carriage.
#   >= 1 farm stamp, K=4 the runtime half of the carriage claim: K is read off
#                        the document's speculation.columns and carried to the
#                        master, so a stamp reading K=4 proves the carried spec
#                        reached the code that farms.
#   rejected_cost == 0   and rejected_malformed == 0, on EVERY stamp. These are
#                        ALARMS rather than statistics and they are engine
#                        independent: the master recomputes every candidate's
#                        reduced cost against the round's TRUE vector, so a
#                        nonzero count is transport, indexing or arithmetic --
#                        never a lawful difference of vertex selection.
#   no command_rejected  a farmed exchange is an ORDINARY reduced-costs cycle.
#   1 <= rounds <= 12    A LIVENESS BOUND, not a predicted schedule. K = 4 takes
#                        five rounds on highs; what it takes on cuopt is
#                        RECORDED by this script and asserted by nobody.
#
# NO TEST HOOK IS SET ON THIS LANE and the script proves it, because every
# claim above is about the engine and a hook would make it about the harness.
#
# EVERY FARM-STAMP VALUE IS PRINTED AND NONE IS COMPARED. The stamps are the
# measurement this lane exists to take; the report records them.
#
# Exit status: 0 PASS, 1 FAIL.

set -uo pipefail

WORKDIR="${1:-}"
[ -n "$WORKDIR" ] && [ -d "$WORKDIR" ] || { echo "assert_pfe006_farm_cuopt.sh: workdir missing" >&2; exit 1; }

ORACLE_OBJECTIVE="-61.0"
TOLERANCE="0.005"
ORACLE_K=4
LIVENESS_MAX_ROUNDS=12

CHILD_A=10058
CHILD_B=10048

DOCUMENT="$WORKDIR/app/Pf_e006_farm_cuopt.problem.json"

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

# Every stamp in the run, as "id round K K_eff proposed distinct admitted
# rej_ni rej_cost rej_malformed" lines. The regex is the stamp's own field
# order, so a stamp that reordered its fields fails to parse rather than
# silently matching the wrong number.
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

echo "---- pfe006-farm-cuopt  THE FARM CUOPT TWIN (K = 4, epsilon 0.2, seed 20260815; BOTH children on cuopt) ----"

#--------------------------------------------------------------------------
# 0. NO TEST HOOK. Asserted FIRST, because every engine claim below is about
#    cuopt and a hook would make it about the harness instead.
#--------------------------------------------------------------------------
if [ -z "${PF_PRICING_FORCE_UNPROVEN:-}" ]; then
  ok "hook: PF_PRICING_FORCE_UNPROVEN is NOT set -- this lane observes the engine, not a harness override"
else
  bad "hook: PF_PRICING_FORCE_UNPROVEN='$PF_PRICING_FORCE_UNPROVEN' -- it must NOT be set on this lane"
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
spec = 0
cuopt = 0
for n in ("child_a", "child_b"):
    s = nodes[n]["services"]["priceSubproblem"]["solver"]
    if isinstance(s.get("speculation"), dict) and s["speculation"].get("columns") == 4:
        spec += 1
    if s.get("engine") == "cuopt":
        cuopt += 1
master = nodes["root"]["services"]["priceMaster"]["solver"]["engine"]
print("%s %d %d %s" % (doc["problem"]["id"], spec, cuopt, master))
PYEOF
)"
set -- $DOC_FACTS
DOC_ID="${1:-}"; DOC_SPEC="${2:-0}"; DOC_CUOPT="${3:-0}"; DOC_MASTER="${4:-}"

if [ "$DOC_ID" = "pfe006_farm_cuopt" ]; then
  ok "document: the staged definition is problem.id pfe006_farm_cuopt"
else
  bad "document: staged problem.id is '$DOC_ID' (expected pfe006_farm_cuopt)"
fi

if [ "$DOC_SPEC" = "2" ]; then
  ok "carriage: solver.speculation with columns 4 is present on BOTH children in the staged document"
else
  bad "carriage: $DOC_SPEC of 2 children carry solver.speculation columns 4 in the staged document"
fi

if [ "$DOC_CUOPT" = "2" ]; then
  ok "binding: BOTH children bind solver.engine cuopt in the staged document"
else
  bad "binding: $DOC_CUOPT of 2 children bind cuopt in the staged document"
fi

if [ "$DOC_MASTER" = "dip" ]; then
  ok "binding: the price master still binds dip -- the only engine legal there"
else
  bad "binding: the price master binds '$DOC_MASTER' (expected dip)"
fi

#--------------------------------------------------------------------------
# 2. THE RUN COMPLETED.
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

#--------------------------------------------------------------------------
# 3. THE ONE NUMBER THAT MAY NOT MOVE.
#--------------------------------------------------------------------------
objective="$(jsonval "$RESULTS" objectiveValue)"
if [ -n "$objective" ] && python3 -c "
import sys
sys.exit(0 if abs(float('$objective') - float('$ORACLE_OBJECTIVE')) <= float('$TOLERANCE') else 1)" 2>/dev/null; then
  ok "envelope objective: $objective (ORACLE $ORACLE_OBJECTIVE +/-$TOLERANCE, the SAME optimum the CPU lanes reach)"
else
  bad "envelope objective: '$objective' (ORACLE $ORACLE_OBJECTIVE +/-$TOLERANCE) -- a disagreement here is a FINDING"
fi

#--------------------------------------------------------------------------
# 4. cuopt ACTUALLY RAN, at BOTH children, and highs did not.
#--------------------------------------------------------------------------
cuopt_a="$(countre "$WORKDIR/sub1.err" 'engine=cuopt; role=price_subproblem')"
cuopt_b="$(countre "$WORKDIR/sub2.err" 'engine=cuopt; role=price_subproblem')"
echo "      cuopt price-subproblem solves: sub1=$cuopt_a sub2=$cuopt_b"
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
# 5. THE FARM. RECORDED in full; asserted only where the mechanism, and not
#    the engine's vertex choice, decides the value.
#--------------------------------------------------------------------------
rounds="$(round_count "$RMP_ERR")"
echo "      RECORDED -- pricing rounds observed: $rounds"
if [ -n "$rounds" ] && [ "$rounds" -ge 1 ] && [ "$rounds" -le "$LIVENESS_MAX_ROUNDS" ]; then
  ok "pricing rounds: $rounds (bound: 1 <= rounds <= $LIVENESS_MAX_ROUNDS -- a LIVENESS bound, not a predicted schedule)"
else
  bad "pricing rounds: '$rounds' outside the liveness bound 1..$LIVENESS_MAX_ROUNDS"
fi

echo "      RECORDED -- every farm stamp (id round K K_eff proposed distinct admitted rej_ni rej_cost rej_mal):"
all_stamps | sed 's/^/        /'

STAMP_FACTS="$(python3 - "$RMP_ERR" <<'PYEOF'
import re, sys
pat = re.compile(
    r"subproblem_id=(\d+); engine=(\S+?); round=(\d+); K=(\d+); K_effective=(\d+); "
    r"proposed=(\d+); distinct=(\d+); admitted=(\d+); rejected_nonimproving=(\d+); "
    r"rejected_cost=(\d+); rejected_malformed=(\d+)")
try:
    blob = open(sys.argv[1], "rb").read().decode("utf-8", "replace")
except Exception:
    print("0 1 1 1 1 0"); sys.exit(0)
rows = list(pat.finditer(blob))
bad_cost = sum(1 for m in rows if m.group(10) != "0")
bad_mal  = sum(1 for m in rows if m.group(11) != "0")
bad_k    = sum(1 for m in rows if m.group(4) != "4")
bad_ord  = 0
for m in rows:
    K, keff, prop, dist, adm, rni, rc, rmal = (int(m.group(i)) for i in range(4, 12))
    if not (prop >= dist >= adm + rni + rc): bad_ord += 1
    if keff > K or keff < 1: bad_ord += 1
blocks = len(set(m.group(1) for m in rows))
print("%d %d %d %d %d %d" % (len(rows), bad_cost, bad_mal, bad_k, bad_ord, blocks))
PYEOF
)"
set -- $STAMP_FACTS
N_STAMPS="${1:-0}"; N_COST="${2:-1}"; N_MAL="${3:-1}"; N_K="${4:-1}"; N_ORD="${5:-1}"; N_BLOCKS="${6:-0}"

echo "      RECORDED -- $N_STAMPS farm stamp(s) across $N_BLOCKS distinct block(s)"

if [ "$N_STAMPS" -ge 1 ]; then
  ok "farm stamps: $N_STAMPS present (ORACLE >= 1 -- the carried spec reached the code that farms)"
else
  bad "farm stamps: ZERO. The document carries speculation on both children, so at least one block must farm"
fi

if [ "$N_STAMPS" -ge 1 ] && [ "$N_K" -eq 0 ]; then
  ok "farm stamps: EVERY stamp reads K=$ORACLE_K -- the document's speculation.columns, carried intact to the master"
else
  bad "farm stamps: $N_K stamp(s) do not read K=$ORACLE_K (of $N_STAMPS)"
fi

if [ "$N_COST" -eq 0 ]; then
  ok "rejected_cost: 0 on EVERY stamp -- no candidate's cost disagreed with the master's recomputation"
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

farm_sent=$(grep -ac -- 'phase=farm_publish' "$RMP_ERR" 2>/dev/null); [ -n "$farm_sent" ] || farm_sent=0
farm_filled=$(grep -ac -- 'phase=farm_reply' "$RMP_ERR" 2>/dev/null); [ -n "$farm_filled" ] || farm_filled=0
echo "      RECORDED -- farmed exchanges: $farm_sent published, $farm_filled replies recorded"
if [ "$farm_sent" -ge 1 ] && [ "$farm_sent" = "$farm_filled" ]; then
  ok "farmed exchanges: $farm_sent published and $farm_filled answered -- every farmed exchange was answered"
else
  bad "farmed exchanges: $farm_sent published, $farm_filled answered -- a farm that stamped without exchanging, or an exchange that was lost"
fi

#--------------------------------------------------------------------------
# 6. Provenance and the state machines.
#--------------------------------------------------------------------------
pricing="$(jsonval "$RESULTS" provenance.pricing)"
if [ "$pricing" = "distributed" ]; then
  ok "envelope provenance: pricing = distributed"
else
  bad "envelope provenance: pricing = '$pricing' (expected distributed)"
fi

rejected=0
for stream in "$WORKDIR"/*.out "$WORKDIR"/*.err; do
  [ -f "$stream" ] || continue
  n=$(grep -acF 'state.command_rejected' "$stream" 2>/dev/null); [ -n "$n" ] || n=0
  rejected=$(( rejected + n ))
done
if [ "$rejected" = "0" ]; then
  ok "state machines: zero state.command_rejected records on any stream -- K exchanges are ONE round, not K rounds"
else
  bad "state machines: $rejected state.command_rejected record(s)"
fi

echo "----"
if [ "$FAIL" -eq 0 ]; then
  echo "ASSERT PASS  (pfe006-farm-cuopt) -- $PASS check(s)"
  exit 0
fi
echo "ASSERT FAIL  (pfe006-farm-cuopt) -- $PASS passed, $FAIL failed"
exit 1
