#!/usr/bin/env bash
#
# assert_pfe_fallback.sh -- the pfe-fallback (RAY-CAPABILITY) assertions.
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# Usage:
#   assert_pfe_fallback.sh <workdir>
#
# THE CONSEQUENCE docs/design/engine_cuopt.md s5.1 NAMES: a resource child on
# cuopt CANNOT produce a feasibility cut, so a binding that leaves it without a
# ray-capable fallback is refused at submit (derived from caps().dualRays).
#
# This lane is both halves of that. The NEGATIVE half asserts the refusal; the
# POSITIVE half asserts that a binding which names a ray-capable fallback is
# accepted and that at run time the fallback engine re-solves what the primary
# proved infeasible, its record naming it the source engine, and the master
# installs feasibility cuts, each one, by the master's own record of it, built
# from the fallback's certificate.
#
# WHAT THIS LANE DOES NOT PROVE, stated first because a stub is involved.
#
# NOTHING ABOUT cuOpt's ARITHMETIC. PF_CUOPT_LIB points at
# tests/tools/cuopt_stub/cuopt_stub_infeasible.c, which does no mathematics and
# whose entire contribution is the word INFEASIBLE. Every number this lane checks
# is CLP's, computed from the caller's own model -- which is exactly why the
# objective is checked against pf004b's INDEPENDENT oracle of 40.0 rather than
# against anything the stub returned. If the fallback ever failed to fire, this
# lane would not produce a slightly wrong answer: it would produce no cut at all,
# the master would see a silent child, and the campaign would abort. The failure
# mode is loud, and that is the property that makes running a no-mathematics stub
# through a live constellation defensible here, where the dry-run cuopt lanes correctly do not.
#
# THE ORACLE IS pf004b's, READ AND NOT RE-TYPED -- through the same path
# assert_pfe004h.sh uses, so all three lanes move together or fail loudly.
#
# Exit status: 0 PASS, 1 FAIL.

set -uo pipefail

WORKDIR="${1:-}"
[ -n "$WORKDIR" ] && [ -d "$WORKDIR" ] || { echo "assert_pfe_fallback.sh: workdir missing" >&2; exit 1; }

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"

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

RESULTS="$WORKDIR/app/results.json"
APP_EXIT="$(cat "$WORKDIR/app_exit_code" 2>/dev/null)"
NEG_EXIT="$(cat "$WORKDIR/negative_exit" 2>/dev/null)"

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

echo "---- pfe-fallback: recourse ray-capability enforcement ----"

#==========================================================================
# PART A -- THE NEGATIVE. Validation refuses, and the message NAMES dualRays.
#
# THE EXACT CASE: ROLE-LEGAL, CAPABILITY-REFUSED. cuopt IS legal
# at a resourceSubproblem per the role table, so this document passes
# solver.guarantee_fallback_engine_role_incompatible cleanly -- and is refused
# anyway because the fallback it names cannot produce a ray. Legality and
# capability are different questions, and this is the case that proves both are
# asked.
#==========================================================================
if [ "$NEG_EXIT" = "4" ]; then
  ok "negative: pf_App exited 4 -- the ray-incapable fallback is REFUSED at validation"
else
  bad "negative: pf_App exited '$NEG_EXIT' (expected 4)"
fi

if grep -qF "dualRays" "$WORKDIR/negative.out" 2>/dev/null ||
   grep -qF "dualRays" "$WORKDIR/negative.err" 2>/dev/null; then
  ok "negative: the refusal NAMES the capability (dualRays)"
else
  bad "negative: the refusal does not name dualRays -- a capability refusal that does not say which capability is a bisect, not a diagnostic"
fi

if grep -qF "solver.guarantee_fallback_ray_incapable" "$WORKDIR/negative.out" 2>/dev/null ||
   grep -qF "solver.guarantee_fallback_ray_incapable" "$WORKDIR/negative.err" 2>/dev/null; then
  ok "negative: refused through solver.guarantee_fallback_ray_incapable"
else
  bad "negative: solver.guarantee_fallback_ray_incapable not present in the refusal"
fi

# THE ORDERING CONTROL. The role check must NOT be what refused this document --
# cuopt is legal at a resourceSubproblem. If the role code appears, the lane is
# measuring the wrong refusal and DELTAS (4)'s case is not being pinned at all.
if grep -qF "solver.guarantee_fallback_engine_role_incompatible" "$WORKDIR/negative.out" 2>/dev/null; then
  bad "negative: refused by the ROLE code -- cuopt IS role-legal at a resourceSubproblem, so this lane is pinning the wrong refusal"
else
  ok "negative: NO role-incompatibility refusal -- the fallback is role-LEGAL and was refused on CAPABILITY (DELTAS (4))"
fi

#==========================================================================
# PART B -- THE POSITIVE. The accepted document runs, and the cut comes from
# the fallback.
#==========================================================================
if [ "$APP_EXIT" = "0" ]; then
  ok "app exit: 0 -- a ray-incapable engine WITH a ray-capable fallback is accepted"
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
  bad "envelope objective: '$objective' (pf004b's own oracle $ORACLE +/-$TOLERANCE)"
fi

#--------------------------------------------------------------------------
# THE SOURCE-ENGINE TAG. The assertion this lane exists for.
#
# pf_LogRayFallback's native detail is
#     role=<site>; engine=<ray-incapable>; source_engine=<the one that answered>; outcome=<status>
# Both names are asserted, because the whole point is that they DIFFER: the
# binding named one engine and the certificate came from another, and a reader
# who could not tell would attribute a cut to an engine that cannot produce one.
#--------------------------------------------------------------------------
fallbacks=0
for d in sub1 sub2; do
  n=$(countre "$WORKDIR/$d.err" 'engine=cuopt; source_engine=clp')
  echo "      $d ray-fallback records: $n"
  fallbacks=$((fallbacks + n))
done
if [ "$fallbacks" -ge 1 ]; then
  ok "ray fallback: $fallbacks record(s) tagging cuopt -> clp as the cut's SOURCE ENGINE"
else
  bad "ray fallback: no 'engine=cuopt; source_engine=clp' record -- the ray-incapable engine's infeasibility was not referred"
fi

# The fallback actually SOLVED, at the fallback role. Without this the record
# above would be satisfied by a decision that logged and did nothing.
fb_solves=0
for d in sub1 sub2; do
  n=$(countre "$WORKDIR/$d.err" 'engine=clp; role=resource_subproblem_lp_fallback')
  fb_solves=$((fb_solves + n))
done
if [ "$fb_solves" -ge 1 ]; then
  ok "ray fallback: clp performed $fb_solves recourse re-solve(s) at the fallback role"
else
  bad "ray fallback: zero 'engine=clp; role=resource_subproblem_lp_fallback' stamps"
fi

# The POSITIVE control that the ray-incapable engine really is the primary. If
# cuopt never ran, the whole lane would be a pfe004h in disguise.
cuopt_solves=0
for d in sub1 sub2; do
  n=$(countre "$WORKDIR/$d.err" 'engine=cuopt; role=resource_subproblem_lp')
  cuopt_solves=$((cuopt_solves + n))
done
if [ "$cuopt_solves" -ge 1 ]; then
  ok "primary: cuopt performed $cuopt_solves recourse solve(s) -- the ray-incapable engine really was the binding's engine"
else
  bad "primary: zero cuopt recourse solves -- the binding named cuopt and something else ran"
fi

#--------------------------------------------------------------------------
# THE CUTS. A Benders master that received NO cuts would solve its own
# unconstrained relaxation and report it as optimal, so the objective alone is
# not evidence the decomposition ran. Both families are asserted, exactly as
# assert_resource.sh and assert_pfe004h.sh do.
#
# EVERY INSTALLED FEASIBILITY CUT IS CLP'S, read from the master's own record of
# it: the master's PF_CUT line of a child's cut ends with source_engine=<the
# engine the child's payload names>. The envelope's count, the master's
# installed feasibility lines and those of them that name clp must agree.
#--------------------------------------------------------------------------
feas="$(jsonval "$RESULTS" provenance.feasibilityCuts)"
optc="$(jsonval "$RESULTS" provenance.optimalityCuts)"
feas_lines=$(countre "$WORKDIR/rmp.out" '^PF_CUT .*kind=feasibility_cut installed=1 ')
feas_clp=$(countre "$WORKDIR/rmp.out" '^PF_CUT .*kind=feasibility_cut installed=1 .* source_engine=clp$')
echo "      cuts: feasibility=$feas optimality=$optc; the master's installed feasibility cut lines $feas_lines, naming clp $feas_clp"
if [ -n "$feas" ] && [ "$feas" -ge 1 ] 2>/dev/null && [ "$feas_lines" = "$feas" ] && [ "$feas_clp" = "$feas" ]; then
  ok "cuts: $feas feasibility cut(s) installed -- and every one of them was built from clp's certificate"
else
  bad "cuts: feasibilityCuts = '$feas' (expected >= 1), the master's record $feas_lines installed, $feas_clp of them naming clp as the source engine (expected all)"
fi
if [ -n "$optc" ] && [ "$optc" -ge 1 ] 2>/dev/null; then
  ok "cuts: $optc optimality cut(s) installed"
else
  bad "cuts: optimalityCuts = '$optc' (expected >= 1)"
fi

#--------------------------------------------------------------------------
# Nothing is rejected by a state machine.
#--------------------------------------------------------------------------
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
  echo "ASSERT PASS  (pfe-fallback) -- $PASS check(s)"
  exit 0
fi
echo "ASSERT FAIL  (pfe-fallback) -- $PASS passed, $FAIL failed"
exit 1
