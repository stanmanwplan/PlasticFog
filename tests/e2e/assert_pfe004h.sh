#!/usr/bin/env bash
#
# assert_pfe004h.sh -- the pfe004h (resource-directed ENGINE) assertions.
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# Usage:
#   assert_pfe004h.sh <workdir>
#
# THE SAME MODELS AND THE SAME ORACLE AS pf004b, A DIFFERENT ENGINE.
#
# tests/fixtures/pfe004h holds byte-identical copies of pf004b's models, so the
# only difference between this lane and the standing run_resource.sh lane is
# which engine performs the solves. That is what makes the shared oracle of 40.0
# an ENGINE-EQUALITY assertion rather than a second arithmetic test: an engine
# change must not move the answer, and if this lane had its own oracle an engine
# that is wrong in the same direction as its oracle would pass.
#
# The oracle value is READ FROM assert_resource.sh rather than re-typed here, so
# the two lanes cannot drift apart. See ORACLE below.
#
# WHAT THIS PROVES THAT pf004b CANNOT.
#
#   * THE CONTAINER STAYS Clp. The master is still held in an
#     OsiClpSolverInterface -- the standing correctness rule, because
#     OsiCbcSolverInterface does not see rows added after its first solve and a
#     Benders master grows by rows every round. highs performs the INTEGRAL
#     solve by reading that container, fresh per round.
#   * THE CONSUMPTION BRANCH. Under Clp a resource child reads its duals and
#     its Farkas ray off the model. Under HiGHS the model is never solved --
#     HiGHS solves a copy -- so those values arrive through the transport on
#     pf_EngineSolveResult. Both cut families are asserted for exactly that
#     reason: the feasibility cut proves the TRANSPORTED RAY path and the
#     optimality cut proves the TRANSPORTED DUALS path, and a run that reached
#     40.0 with either family missing would not be this fixture converging.
#
# Exit status: 0 PASS, 1 FAIL.

set -uo pipefail

WORKDIR="${1:-}"
[ -n "$WORKDIR" ] && [ -d "$WORKDIR" ] || { echo "assert_pfe004h.sh: workdir missing" >&2; exit 1; }

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"

# THE SHARED ORACLE, read from the standing lane's own script rather than
# copied. If pf004b's oracle ever moves, this lane moves with it or fails
# loudly -- which is the point of sharing it.
ORACLE="$(sed -n 's/^ORACLE="\(.*\)"$/\1/p' "$REPO_ROOT/tests/e2e/assert_resource.sh" | head -1)"
TOLERANCE="0.005"

if [ -z "$ORACLE" ]; then
  echo "FAIL  oracle: could not read ORACLE from tests/e2e/assert_resource.sh" >&2
  exit 1
fi

PASS=0
FAIL=0
ok()  { echo "PASS  $*"; PASS=$((PASS + 1)); }
bad() { echo "FAIL  $*"; FAIL=$((FAIL + 1)); }

RMP_OUT="$WORKDIR/rmp.out"
RESULTS="$WORKDIR/app/results.json"
APP_EXIT="$(cat "$WORKDIR/app_exit_code" 2>/dev/null)"

count()   { pf_c=$(grep -acF -- "$2" "$1" 2>/dev/null); [ -n "$pf_c" ] || pf_c=0; printf '%s' "$pf_c"; }
# A REFUSAL BY A MACHINE HOLDING A PROBLEM: a state.command_rejected record a state machine wrote (its detail names the
# machine) outside st_NONE. A machine in st_NONE holds no problem: what it refuses there is a replay to a service that has
# just started, or a command after a setup the run's own refusal ended. A record under the code that names no machine (a
# master's abort escalation) is no machine's refusal.
live_refusals() { pf_l=$(grep -aF 'state.command_rejected' "$1" 2>/dev/null | grep -aF 'machine=' | grep -avF 'state=st_NONE' | grep -c ''); printf '%s' "${pf_l:-0}"; }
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

echo "---- pfe004h resource-directed engine lane (oracle read from assert_resource.sh: $ORACLE) ----"

#--------------------------------------------------------------------------
# 1. The paradigm engaged, on all three processes.
#--------------------------------------------------------------------------
if [ "$(count "$RMP_OUT" "PF_RESOURCE: RMP service")" -ge 1 ]; then
  ok "paradigm: the RMP service entered resource-directed mode"
else
  bad "paradigm: the RMP service never announced resource-directed mode"
fi

resource_children=0
continuous=0
for d in sub1 sub2; do
  [ "$(count "$WORKDIR/$d.out" "is resource-directed;")" -ge 1 ] \
    && resource_children=$((resource_children + 1))
  [ "$(count "$WORKDIR/$d.out" "continuous recourse confirmed")" -ge 1 ] \
    && continuous=$((continuous + 1))
done

if [ "$resource_children" -eq 2 ]; then
  ok "paradigm: both robots entered resource-directed mode"
else
  bad "paradigm: $resource_children of 2 robots entered resource-directed mode"
fi

# The continuous-recourse rule against the COMPILED model. It matters more here
# than in pf004b: highs is integer-capable, so this is the check that proves
# selecting it did not quietly turn a continuous recourse into an integer one.
if [ "$continuous" -eq 2 ]; then
  ok "integer recourse: both robots confirmed a continuous compiled model under highs"
else
  bad "integer recourse: $continuous of 2 robots confirmed continuous recourse"
fi

#--------------------------------------------------------------------------
# 2. THE ENGINE EVIDENCE, at all three sites.
#--------------------------------------------------------------------------
master_highs=$(countre "$WORKDIR/rmp.err" 'engine=highs; role=resource_master_mip')
master_cbc=$(countre "$WORKDIR/rmp.err" 'engine=cbc; role=resource_master_')
echo "      rmp engine stamps: highs=$master_highs cbc=$master_cbc"

if [ "$master_highs" -ge 1 ]; then
  ok "engine (master): highs performed $master_highs integral master solve(s)"
else
  bad "engine (master): no 'engine=highs; role=resource_master_mip' stamp -- the binding named highs and something else solved"
fi
if [ "$master_cbc" -eq 0 ]; then
  ok "engine (master): zero cbc solves -- the role default was not used"
else
  bad "engine (master): $master_cbc cbc solve(s) despite a highs binding"
fi

for d in sub1 sub2; do
  child_highs=$(countre "$WORKDIR/$d.err" 'engine=highs; role=resource_subproblem_lp')
  child_clp=$(countre "$WORKDIR/$d.err" 'engine=clp; role=resource_subproblem_lp')
  echo "      $d engine stamps: highs=$child_highs clp=$child_clp"

  if [ "$child_highs" -ge 1 ]; then
    ok "engine ($d): highs performed $child_highs recourse LP solve(s)"
  else
    bad "engine ($d): no 'engine=highs; role=resource_subproblem_lp' stamp"
  fi
  if [ "$child_clp" -eq 0 ]; then
    ok "engine ($d): zero clp solves -- the role default was not used"
  else
    bad "engine ($d): $child_clp clp solve(s) despite a highs binding"
  fi
done

#--------------------------------------------------------------------------
# 3. THE CUT ACCOUNTING, by family. Under highs each family is also a
#    statement about which half of the transport carried the values.
#--------------------------------------------------------------------------
feas_installed=$(countre "$RMP_OUT" '^PF_CUT .*kind=feasibility_cut installed=1')
opt_installed=$(countre "$RMP_OUT" '^PF_CUT .*kind=optimality_cut installed=1')
bound_lines=$(countre "$RMP_OUT" '^PF_BENDERS_BOUND ')

echo "      cut accounting: ${feas_installed} feasibility, ${opt_installed} optimality installed; ${bound_lines} round(s)"

if [ "$feas_installed" -ge 1 ]; then
  ok "cuts: at least one FEASIBILITY cut was installed ($feas_installed) -- the transported Farkas ray path ran"
else
  bad "cuts: no feasibility cut was installed -- the master never had the all-zero allocation cut off"
fi

if [ "$opt_installed" -ge 1 ]; then
  ok "cuts: at least one OPTIMALITY cut was installed ($opt_installed) -- the transported duals path ran"
else
  bad "cuts: no optimality cut was installed -- pf_theta was never lifted off zero"
fi

if [ "$bound_lines" -ge 2 ]; then
  ok "rounds: the loop ran more than one round ($bound_lines)"
else
  bad "rounds: the loop reported $bound_lines round(s); a converged Benders run needs at least two"
fi

sent=0
for d in sub1 sub2; do
  n=$(count "$WORKDIR/$d.out" "PF_CUT_SENT:")
  sent=$((sent + n))
done
if [ "$sent" -ge 2 ]; then
  ok "participation: the robots sent $sent cut messages between them"
else
  bad "participation: only $sent cut message(s) were sent by the robots"
fi

#--------------------------------------------------------------------------
# 4. The envelope, against the SHARED oracle.
#--------------------------------------------------------------------------
if [ "$APP_EXIT" = "0" ]; then
  ok "app exit: 0"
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

objective="$(jsonval "$RESULTS" objectiveValue)"
if [ -n "$objective" ] && python3 -c "
import sys
sys.exit(0 if abs(float('$objective') - float('$ORACLE')) <= float('$TOLERANCE') else 1)" 2>/dev/null; then
  ok "envelope objective: $objective (shared oracle $ORACLE +/-$TOLERANCE) -- HiGHS agrees with Clp/Cbc"
else
  bad "envelope objective: '$objective' (shared oracle $ORACLE +/-$TOLERANCE)"
fi

paradigm="$(jsonval "$RESULTS" provenance.paradigm)"
if [ "$paradigm" = "resource_directed" ]; then
  ok "envelope provenance: paradigm = resource_directed"
else
  bad "envelope provenance: paradigm = '$paradigm' (expected resource_directed)"
fi

gap="$(jsonval "$RESULTS" gap)"
if [ -n "$gap" ] && python3 -c "
import sys
sys.exit(0 if abs(float('$gap')) <= 1e-3 else 1)" 2>/dev/null; then
  ok "convergence: the gap closed ($gap)"
else
  bad "convergence: gap = '$gap' (expected <= 1e-3)"
fi

rejected=0

live=0
for f in "$WORKDIR"/rmp.out "$WORKDIR"/rmp.err "$WORKDIR"/sub1.out "$WORKDIR"/sub1.err "$WORKDIR"/sub2.out "$WORKDIR"/sub2.err; do
  n=$(count "$f" "state.command_rejected")
  rejected=$((rejected + n))
  live=$((live + $(live_refusals "$f")))
done
if [ "$rejected" -eq 0 ]; then
  ok "state machines: zero state.command_rejected records on any stream"
elif [ "$live" -eq 0 ]; then
  ok "state machines: no command refused by a machine holding a problem ($rejected record(s) of a machine in st_NONE or naming none)"
else
  bad "state machines: $live state.command_rejected record(s)"
fi

echo "----"
if [ "$FAIL" -eq 0 ]; then
  echo "ASSERT PASS  (pfe004h) -- $PASS check(s)"
  exit 0
fi
echo "ASSERT FAIL  (pfe004h) -- $PASS passed, $FAIL failed"
exit 1
