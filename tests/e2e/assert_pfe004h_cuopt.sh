#!/usr/bin/env bash
#
# assert_pfe004h_cuopt.sh -- the GATED pfe004h-cuopt (RESOURCE ROLE ON THE REAL LIBRARY) assertions.
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# Usage:
#   assert_pfe004h_cuopt.sh <workdir>
#
# pfe-fallback's document, Pf_e005c_fallback.problem.json, on a REAL cuOpt.
# Both recourse children bind cuopt -- caps().dualRays FALSE -- with a
# guarantee naming clp as the ray-capable fallback. In lane pfe-fallback a stub
# answers INFEASIBLE to every round, so every number there is clp's. Here the
# library solves: a recourse round it solves to optimality is cut from
# cuopt's OWN multipliers (normalized to >= form by pf_Engine_CuOpt), and a
# round it finds infeasible is re-solved by clp, whose ray builds the
# feasibility cut, tagged solver.ray_fallback.
#
# WHAT IS ASSERTED:
#
#   no stub              PF_CUOPT_LIB must not name a stub: this lane exists to
#                        run the real library.
#   pf_App exit 0, status optimal
#   objective == 40.0    pf004b's own oracle, READ from assert_resource.sh as
#                        assert_pfe004h.sh reads it, to 1e-4. A Benders cut
#                        built from a wrongly oriented multiplier still
#                        installs; the oracle is what would show it.
#   cuopt at BOTH        at least one 'engine=cuopt; role=resource_subproblem_lp'
#   children             stamp per child: the bound engine really ran.
#
# RECORDED, asserted by nobody, because which allocations the master tries --
# and so which rounds are feasible -- is the run's: per child, cuopt's recourse
# solves by status, the solver.ray_fallback records and clp's fallback
# re-solves; the cuts each child sent; the cuts the master installed, by kind;
# and the envelope's cut provenance.
#
# Exit status: 0 PASS, 1 FAIL.

set -uo pipefail

WORKDIR="${1:-}"
[ -n "$WORKDIR" ] && [ -d "$WORKDIR" ] || { echo "assert_pfe004h_cuopt.sh: workdir missing" >&2; exit 1; }

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"

# THE SHARED ORACLE, read from the standing lane's own script, as
# assert_pfe004h.sh and assert_pfe_fallback.sh read it.
ORACLE="$(sed -n 's/^ORACLE="\(.*\)"$/\1/p' "$REPO_ROOT/tests/e2e/assert_resource.sh" | head -1)"
TOLERANCE="0.0001"
if [ -z "$ORACLE" ]; then
  echo "FAIL  oracle: could not read ORACLE from tests/e2e/assert_resource.sh" >&2
  exit 1
fi

DOCUMENT="$WORKDIR/app/Pf_e005c_fallback.problem.json"

PASS=0
FAIL=0
ok()  { echo "PASS  $*"; PASS=$((PASS + 1)); }
bad() { echo "FAIL  $*"; FAIL=$((FAIL + 1)); }

RESULTS="$WORKDIR/app/results.json"
APP_EXIT="$(cat "$WORKDIR/app_exit_code" 2>/dev/null)"
RMP_OUT="$WORKDIR/rmp.out"

count()   { pf_c=$(grep -acF -- "$2" "$1" 2>/dev/null); [ -n "$pf_c" ] || pf_c=0; printf '%s' "$pf_c"; }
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

echo "---- pfe004h-cuopt  THE RESOURCE ROLE ON THE REAL LIBRARY (both robots on cuopt, clp the ray fallback; oracle $ORACLE) ----"

#--------------------------------------------------------------------------
# 0. NO STUB. Asserted FIRST: a stub here would make every number clp's again.
#--------------------------------------------------------------------------
case "${PF_CUOPT_LIB:-}" in
  *stub*) bad "library: PF_CUOPT_LIB='${PF_CUOPT_LIB}' names a stub -- this lane runs the REAL library" ;;
  *)      ok "library: PF_CUOPT_LIB names no stub -- every cuopt solve below is the real library's" ;;
esac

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
robots = 0
for n in ("robot_a", "robot_b"):
    s = nodes[n]["services"]["resourceSubproblem"]["solver"]
    u = s.get("guarantee", {}).get("onUncertified", {})
    if s.get("engine") == "cuopt" and u.get("action") == "fallback" and u.get("engine") == "clp":
        robots += 1
print("%s %d" % (doc["problem"]["id"], robots))
PYEOF
)"
set -- $DOC_FACTS
DOC_ID="${1:-}"; DOC_ROBOTS="${2:-0}"
if [ "$DOC_ID" = "pfe005c_ray_fallback" ] && [ "$DOC_ROBOTS" = "2" ]; then
  ok "document: the staged definition is pfe005c_ray_fallback, both robots on cuopt with clp the fallback"
else
  bad "document: staged id '$DOC_ID', $DOC_ROBOTS of 2 robots on cuopt with a clp fallback"
fi

#--------------------------------------------------------------------------
# 2. THE RUN COMPLETED, AT THE ORACLE.
#--------------------------------------------------------------------------
if [ "$APP_EXIT" = "0" ]; then
  ok "app exit: 0"
else
  bad "app exit: '$APP_EXIT' (expected 0)"
fi

status="$(jsonval "$RESULTS" status)"
if [ "$status" = "optimal" ]; then
  ok "envelope status: optimal"
else
  bad "envelope status: '$status' (expected optimal)"
fi

objective="$(jsonval "$RESULTS" objectiveValue)"
if [ -n "$objective" ] && python3 -c "
import sys
sys.exit(0 if abs(float('$objective') - float('$ORACLE')) <= float('$TOLERANCE') else 1)" 2>/dev/null; then
  ok "envelope objective: $objective (pf004b's own oracle $ORACLE +/-$TOLERANCE, read from assert_resource.sh)"
else
  bad "envelope objective: '$objective' (pf004b's own oracle $ORACLE +/-$TOLERANCE) -- a disagreement here is a FINDING"
fi

#--------------------------------------------------------------------------
# 3. cuopt RAN AT BOTH CHILDREN, and every round's provenance RECORDED.
#--------------------------------------------------------------------------
for d in sub1 sub2; do
  cu_all=$(countre "$WORKDIR/$d.err" 'engine=cuopt; role=resource_subproblem_lp;')
  cu_opt=$(countre "$WORKDIR/$d.err" 'engine=cuopt; role=resource_subproblem_lp; [^"]*status=optimal')
  cu_inf=$(countre "$WORKDIR/$d.err" 'engine=cuopt; role=resource_subproblem_lp; [^"]*status=primal_infeasible')
  rf=$(countre "$WORKDIR/$d.err" 'engine=cuopt; source_engine=clp')
  fb=$(countre "$WORKDIR/$d.err" 'engine=clp; role=resource_subproblem_lp_fallback')
  sent=$(count "$WORKDIR/$d.out" "PF_CUT_SENT:")
  echo "      RECORDED -- $d: cuopt recourse solves $cu_all (optimal $cu_opt, primal_infeasible $cu_inf, other $(( cu_all - cu_opt - cu_inf ))); solver.ray_fallback records $rf; clp fallback re-solves $fb; cuts sent $sent"
  if [ "$cu_all" -ge 1 ]; then
    ok "engine identity ($d): cuopt performed $cu_all recourse solve(s) -- the bound engine ran"
  else
    bad "engine identity ($d): zero 'engine=cuopt; role=resource_subproblem_lp' stamps -- the binding named cuopt and something else ran"
  fi
done

feas_installed=$(countre "$RMP_OUT" '^PF_CUT .*kind=feasibility_cut installed=1')
opt_installed=$(countre "$RMP_OUT" '^PF_CUT .*kind=optimality_cut installed=1')
bound_lines=$(countre "$RMP_OUT" '^PF_BENDERS_BOUND ')
echo "      RECORDED -- master: ${feas_installed} feasibility and ${opt_installed} optimality cut(s) installed over ${bound_lines} round(s)"
echo "      RECORDED -- envelope provenance: feasibilityCuts=$(jsonval "$RESULTS" provenance.feasibilityCuts) optimalityCuts=$(jsonval "$RESULTS" provenance.optimalityCuts)"

#--------------------------------------------------------------------------
# 4. Nothing is rejected by a state machine.
#--------------------------------------------------------------------------
rejected=0
for f in "$WORKDIR"/*.out "$WORKDIR"/*.err; do
  [ -f "$f" ] || continue
  n=$(count "$f" "state.command_rejected")
  rejected=$(( rejected + n ))
done
if [ "$rejected" = "0" ]; then
  ok "state machines: zero state.command_rejected records on any stream"
else
  bad "state machines: $rejected state.command_rejected record(s)"
fi

echo "----"
if [ "$FAIL" -eq 0 ]; then
  echo "ASSERT PASS  (pfe004h-cuopt) -- $PASS check(s)"
  exit 0
fi
echo "ASSERT FAIL  (pfe004h-cuopt) -- $PASS passed, $FAIL failed"
exit 1
