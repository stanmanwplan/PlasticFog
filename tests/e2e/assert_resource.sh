#!/usr/bin/env bash
#
# assert_resource.sh -- the pf004b (resource-directed / Benders) assertions.
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# Usage:
#   assert_resource.sh <workdir> strict
#   assert_resource.sh <workdir> degrade robot_a|robot_b
#
# WHAT THIS ASSERTS THAT A PRICE LANE CANNOT.
#
# On the price path a correct objective is weak evidence, because DIP's internal
# CBC fallback reproduces it locally -- which is why the nested
# lane asserts participation. On the RESOURCE path the failure mode is
# different and, if anything, quieter: a Benders master that receives no cuts at
# all solves its own unconstrained relaxation and reports it as optimal. Here
# that would be every slot at zero and pf_theta at its lower bound, objective 0
# -- so the objective check does catch THAT one. What it does not catch is a
# master that received only ONE of the two cut families, which is why both are
# asserted by family and not merely by count.
#
# Exit status: 0 PASS, 1 FAIL.

set -uo pipefail

WORKDIR="${1:-}"
PROFILE="${2:-strict}"
VICTIM="${3:-}"

[ -n "$WORKDIR" ] && [ -d "$WORKDIR" ] || { echo "assert_resource.sh: workdir missing" >&2; exit 1; }

ORACLE="40.0"
TOLERANCE="0.005"

PASS=0
FAIL=0

ok()   { echo "PASS  $*"; PASS=$((PASS + 1)); }
bad()  { echo "FAIL  $*"; FAIL=$((FAIL + 1)); }

RMP_OUT="$WORKDIR/rmp.out"
APP_OUT="$WORKDIR/app.out"
RESULTS="$WORKDIR/app/results.json"
APP_EXIT="$(cat "$WORKDIR/app_exit_code" 2>/dev/null)"

count() { pf_count=$(grep -acF -- "$2" "$1" 2>/dev/null); [ -n "$pf_count" ] || pf_count=0; printf '%s' "$pf_count"; }
# A REFUSAL BY A MACHINE HOLDING A PROBLEM: a state.command_rejected record a state machine wrote (its detail names the
# machine) outside st_NONE. A machine in st_NONE holds no problem: what it refuses there is a replay to a service that has
# just started, or a command after a setup the run's own refusal ended. A record under the code that names no machine (a
# master's abort escalation) is no machine's refusal.
live_refusals() { pf_l=$(grep -aF 'state.command_rejected' "$1" 2>/dev/null | grep -aF 'machine=' | grep -avF 'state=st_NONE' | grep -c ''); printf '%s' "${pf_l:-0}"; }
countre() { pf_count=$(grep -acE -- "$2" "$1" 2>/dev/null); [ -n "$pf_count" ] || pf_count=0; printf '%s' "$pf_count"; }

# Reads one dotted path out of the envelope, which the app writes NESTED under
# "overall" (the same shape assert_generalized.sh reads). python3 rather than a
# regex, because "the envelope parses" is itself one of the assertions and a
# regex over JSON cannot make that claim; jq is not installed on this machine.
jsonnum() {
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

echo "---- resource lane assertions ($PROFILE) ----"

#--------------------------------------------------------------------------
# The paradigm actually engaged. Without this line the run may have been a
# price run over a resource document, which every other assertion below could
# still be satisfied by if the numbers happened to agree.
#--------------------------------------------------------------------------
if [ "$(count "$RMP_OUT" "PF_RESOURCE: RMP service")" -ge 1 ]; then
  ok "paradigm: the RMP service entered resource-directed mode"
else
  bad "paradigm: the RMP service never announced resource-directed mode"
fi

resource_children=0
for d in sub1 sub2; do
  if [ "$(count "$WORKDIR/$d.out" "is resource-directed;")" -ge 1 ]; then
    resource_children=$((resource_children + 1))
  fi
done

if [ "$PROFILE" = "strict" ]; then
  if [ "$resource_children" -eq 2 ]; then
    ok "paradigm: both robots entered resource-directed mode"
  else
    bad "paradigm: $resource_children of 2 robots entered resource-directed mode"
  fi

  # The continuous-recourse rule, confirmed against the COMPILED model rather
  # than against the document. The document says clp; this is the subproblem
  # service having read the MPS and found no integer column in it.
  continuous=0
  for d in sub1 sub2; do
    if [ "$(count "$WORKDIR/$d.out" "continuous recourse confirmed")" -ge 1 ]; then
      continuous=$((continuous + 1))
    fi
  done
  if [ "$continuous" -eq 2 ]; then
    ok "integer recourse: both robots confirmed a continuous compiled model"
  else
    bad "integer recourse: $continuous of 2 robots confirmed continuous recourse"
  fi
fi

#--------------------------------------------------------------------------
# THE CUT ACCOUNTING. Both families, by family.
#--------------------------------------------------------------------------
feas_installed=$(countre "$RMP_OUT" '^PF_CUT .*kind=feasibility_cut installed=1')
opt_installed=$(countre "$RMP_OUT" '^PF_CUT .*kind=optimality_cut installed=1')
cut_lines=$(countre "$RMP_OUT" '^PF_CUT ')
bound_lines=$(countre "$RMP_OUT" '^PF_BENDERS_BOUND ')

echo "      cut accounting: ${feas_installed} feasibility, ${opt_installed} optimality installed; ${cut_lines} PF_CUT line(s), ${bound_lines} round(s)"

if [ "$PROFILE" = "strict" ]; then
  if [ "$feas_installed" -ge 1 ]; then
    ok "cuts: at least one FEASIBILITY cut was installed ($feas_installed)"
  else
    bad "cuts: no feasibility cut was installed -- the master never had y1=0 cut off"
  fi

  if [ "$opt_installed" -ge 1 ]; then
    ok "cuts: at least one OPTIMALITY cut was installed ($opt_installed)"
  else
    bad "cuts: no optimality cut was installed -- pf_theta was never lifted off zero"
  fi

  if [ "$bound_lines" -ge 2 ]; then
    ok "rounds: the loop ran more than one round ($bound_lines)"
  else
    bad "rounds: the loop reported $bound_lines round(s); a converged Benders run needs at least two"
  fi

  # The child half of the accounting, so a cut counted at the master is a cut a
  # robot actually derived and sent rather than one the master manufactured.
  sent=0
  for d in sub1 sub2; do
    n=$(count "$WORKDIR/$d.out" "PF_CUT_SENT:")
    echo "      $d sent $n cut message(s)"
    sent=$((sent + n))
  done
  if [ "$sent" -ge 2 ]; then
    ok "participation: the robots sent $sent cut messages between them"
  else
    bad "participation: only $sent cut message(s) were sent by the robots"
  fi
fi

#--------------------------------------------------------------------------
# The envelope.
#--------------------------------------------------------------------------
if [ -f "$RESULTS" ]; then
  ok "results document: present at app/results.json"
else
  bad "results document: missing at app/results.json"
fi

if [ "$PROFILE" = "strict" ]; then
  if [ "$APP_EXIT" = "0" ]; then
    ok "app exit: 0"
  else
    bad "app exit: '$APP_EXIT' (expected 0)"
  fi

  status="$(jsonnum "$RESULTS" status)"
  if [ "$status" = "optimal" ]; then
    ok "envelope status: optimal"
  else
    bad "envelope status: '$status' (expected optimal)"
  fi

  objective="$(jsonnum "$RESULTS" objectiveValue)"
  if [ -n "$objective" ] && python3 -c "
import sys
sys.exit(0 if abs(float('$objective') - float('$ORACLE')) <= float('$TOLERANCE') else 1)" 2>/dev/null; then
    ok "envelope objective: $objective (oracle $ORACLE +/-$TOLERANCE)"
  else
    bad "envelope objective: '$objective' (oracle $ORACLE +/-$TOLERANCE)"
  fi

  paradigm="$(jsonnum "$RESULTS" provenance.paradigm)"
  if [ "$paradigm" = "resource_directed" ]; then
    ok "envelope provenance: paradigm = resource_directed"
  else
    bad "envelope provenance: paradigm = '$paradigm' (expected resource_directed)"
  fi

  envfeas="$(jsonnum "$RESULTS" provenance.feasibilityCuts)"
  envopt="$(jsonnum "$RESULTS" provenance.optimalityCuts)"
  if [ -n "$envfeas" ] && [ "$envfeas" -ge 1 ] 2>/dev/null; then
    ok "envelope provenance: feasibilityCuts = $envfeas"
  else
    bad "envelope provenance: feasibilityCuts = '$envfeas' (expected >= 1)"
  fi
  if [ -n "$envopt" ] && [ "$envopt" -ge 1 ] 2>/dev/null; then
    ok "envelope provenance: optimalityCuts = $envopt"
  else
    bad "envelope provenance: optimalityCuts = '$envopt' (expected >= 1)"
  fi

  # A closed gap is what "converged" means here, and it is asserted separately
  # from the objective: a master that stopped on its iteration limit could
  # still be sitting on the right incumbent by luck.
  gap="$(jsonnum "$RESULTS" gap)"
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
fi

#--------------------------------------------------------------------------
# The DEGRADE profile: Abort, loudly, naming the robot.
#--------------------------------------------------------------------------
if [ "$PROFILE" = "degrade" ]; then
  victim_id="$(cat "$WORKDIR/degraded_service_id" 2>/dev/null)"

  if [ "$APP_EXIT" = "9" ]; then
    ok "app exit: 9 (the abort exit)"
  else
    bad "app exit: '$APP_EXIT' (expected 9 -- Abort is the resource default)"
  fi

  if [ "$(count "$RMP_OUT" "PF_RESOURCE_TIMEOUT: subproblem service $victim_id")" -ge 1 ]; then
    ok "degrade: the master named the missing robot (service $victim_id) in a structured line"
  else
    bad "degrade: no structured timeout line named service $victim_id"
  fi

  # Substitute must NOT have been used. This is the assertion the whole
  # failure rule exists for: a substituted resource child would produce a
  # manufactured cut and the run would report a confident, wrong optimum.
  if [ "$(count "$RMP_OUT" "priced by substitution")" -eq 0 ]; then
    ok "degrade: no block was substituted (Substitute is invalid for a resource child)"
  else
    bad "degrade: a resource child was substituted"
  fi

  if [ -f "$RESULTS" ]; then
    status="$(jsonnum "$RESULTS" status)"
    if [ "$status" != "optimal" ]; then
      ok "degrade: the envelope does not claim optimal (status '$status')"
    else
      bad "degrade: the envelope claims optimal despite a missing robot"
    fi
  fi
fi

echo "----"
if [ "$FAIL" -eq 0 ]; then
  echo "ASSERT PASS  ($PROFILE${VICTIM:+, $VICTIM}) -- $PASS check(s)"
  exit 0
fi
echo "ASSERT FAIL  ($PROFILE${VICTIM:+, $VICTIM}) -- $PASS passed, $FAIL failed"
exit 1
