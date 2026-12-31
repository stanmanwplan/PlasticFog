#!/usr/bin/env bash
#
# assert_cuopt_roles_smoke.sh -- the GATED cuopt-roles-smoke assertions.
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# Usage:
#   assert_cuopt_roles_smoke.sh <workdir>
#
# On a machine without cuOpt the lane prints SKIPPED (gated) and nothing here
# runs. The models are staged LP-RELAXED: the price dispatch site
# (pf_SubprobService_Solver_Manager.cpp, runSymphony()) calls solveLp() for a
# model with no integer column and stamps role=price_subproblem_lp, and
# cuopt's caps().mip is FALSE, so a MIP dispatch would stamp
#
#     engine=cuopt; role=price_subproblem_mip; ...; status=not_solved
#
# and no certification record -- a solver REFUSAL is not an uncertified
# round, and only the second one is referred. The lane therefore checks that
# cuopt solved, in the LP role, before it reads the guarantee records.
# docs/design/engines_close.md s4.1.
#
# Everything below is therefore a live check, and the checks that fail name the
# defect rather than being relaxed to match it.
#
# WHAT THIS LANE ADDS OVER cuopt-smoke.
#
# cuopt-smoke asks whether cuopt computes the right number at a price
# subproblem. THIS lane asks the guarantee question: does cuopt work as a CANDIDATE
# engine under a guarantee -- i.e. does its uncertified answer get referred to an
# exact engine, and is the exact engine's answer the one that reaches the master?
#
# cuopt is the only engine in this registry that answers caps().proofStatuses
# FALSE, so on a real device every one of its empty pricing rounds is uncertified
# with NO test hook at all. That is the property this lane exists to observe, and
# it is the one thing PF_PRICING_FORCE_UNPROVEN can only simulate.
#
# Exit status: 0 PASS, 1 FAIL.

set -uo pipefail

WORKDIR="${1:-}"
[ -n "$WORKDIR" ] && [ -d "$WORKDIR" ] || { echo "assert_cuopt_roles_smoke.sh: workdir missing" >&2; exit 1; }

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"

# THE VALUE THIS LANE IS COMPARED AGAINST, and why it is the smoke lane's.
#
# Both gated lanes stage LP-RELAXED copies of pfe001's models,
# through the SAME stage_relaxed_pfe001() in run_engines.sh. So the instance
# here is the instance cuopt-smoke triangulated against highs AND clp, and the
# number that triangulation lands on is pfe001's own oracle -- the relaxation
# is exact on this fixture, which assert_cuopt_smoke.sh CHECKS rather than
# assumes (its exactness guard, on the highs leg).
#
# Reading the oracle out of assert_pfe001.sh keeps one copy of the constant;
# the tolerance is the campaign's 1e-4, not the 0.005 a hand-rounded MIP
# oracle would need, because this lane is measured against a triangulated LP
# value.
ORACLE="$(sed -n 's/^ORACLE="\(.*\)"$/\1/p' "$REPO_ROOT/tests/e2e/assert_pfe001.sh" | head -1)"
TOLERANCE="0.0001"
if [ -z "$ORACLE" ]; then
  echo "FAIL  oracle: could not read ORACLE from tests/e2e/assert_pfe001.sh" >&2
  exit 1
fi

PASS=0
FAIL=0
ok()  { echo "PASS  $*"; PASS=$((PASS + 1)); }
bad() { echo "FAIL  $*"; FAIL=$((FAIL + 1)); }

RESULTS="$WORKDIR/app/results.json"
APP_EXIT="$(cat "$WORKDIR/app_exit_code" 2>/dev/null)"
STUB_USED="$(cat "$WORKDIR/stub_used" 2>/dev/null)"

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

echo "---- cuopt-roles-smoke: cuopt as a CANDIDATE engine under a guarantee ----"

#--------------------------------------------------------------------------
# 0. THE STAGING IS THE LP RELAXATION, AND THE FIXTURE IS UNTOUCHED (E 3b).
#
# The same control assert_cuopt_smoke.sh applies, for the same reason and on
# the same staging function: this lane's objective is compared against the
# value the smoke lane triangulated, and that comparison is about a different
# problem entirely if the models here were not relaxed the same way.
#--------------------------------------------------------------------------
# ONLY THE MODELS THIS LANE RUNS. See the same block in assert_cuopt_smoke.sh:
# run_constellation stages the repo's whole app/ directory first, so app/*.zpl
# also matches template models this lane never compiles. The list is derived
# from the composed fixture instead of globbed.
staged_models=""
for f in "$WORKDIR"/fixture/*.zpl; do
  [ -f "$f" ] || continue
  staged_models="$staged_models $f"
  base="$(basename "$f")"
  [ -f "$WORKDIR/app/$base" ] && staged_models="$staged_models $WORKDIR/app/$base"
done
[ -f "$WORKDIR/app/Pf.zpl" ] && staged_models="$staged_models $WORKDIR/app/Pf.zpl"

staged_zpl=0
integral_left=""
for f in $staged_models; do
  staged_zpl=$((staged_zpl + 1))
  if /usr/bin/grep -Eq '^[[:space:]]*var[[:space:]][^;]*(binary|integer)' "$f"; then
    integral_left="$integral_left $(basename "$f")"
  fi
done
if [ "$staged_zpl" -eq 0 ]; then
  bad "staging: no staged .zpl found under $WORKDIR -- the relaxation cannot be checked"
elif [ -n "$integral_left" ]; then
  bad "staging: integrality survives in the STAGED models:$integral_left"
else
  ok "staging: $staged_zpl staged model(s), and NOT ONE carries a binary/integer declaration"
fi

if [ -s "$WORKDIR/relaxation.txt" ]; then
  ok "staging: the relaxation recorded $(/usr/bin/grep -c '^-   ' "$WORKDIR/relaxation.txt") \
substitution(s); see $WORKDIR/relaxation.txt"
else
  bad "staging: no relaxation evidence at $WORKDIR/relaxation.txt -- nothing was relaxed"
fi

fixture_drift=""
for rel in tests/fixtures/pfe001/Pf_e001.zpl \
           tests/fixtures/pfe001/Sub_01.zpl \
           tests/fixtures/pfe001/choices.data \
           tests/fixtures/pfe001/rmp.data \
           tests/fixtures/pfe001/subprobs.data; do
  have="$(sha256sum < "$REPO_ROOT/$rel" | cut -d' ' -f1)"
  want="$(git -C "$REPO_ROOT" show "HEAD:$rel" | sha256sum | cut -d' ' -f1)"
  [ "$have" = "$want" ] || fixture_drift="$fixture_drift $rel"
done
if [ -z "$fixture_drift" ]; then
  ok "staging: all 5 committed pfe001 model files are byte-identical to HEAD"
else
  bad "staging: the COMMITTED fixture was modified:$fixture_drift -- the relaxation must \
happen in the staged copy and nowhere else"
fi

#--------------------------------------------------------------------------
# 0. NO STUB. Asserted FIRST, because every claim below is worthless if the
#    library under test is one of ours. This is the same guard
#    assert_cuopt_smoke.sh applies for the same reason.
#--------------------------------------------------------------------------
if [ "$STUB_USED" = "no" ]; then
  ok "library: PF_CUOPT_LIB does not name a stub -- a REAL cuOpt was loaded"
else
  bad "library: a stub was on PF_CUOPT_LIB ('$STUB_USED'). This lane's whole purpose is a real library; with a stub it is a slower copy of pfe-fallback."
fi

#--------------------------------------------------------------------------
# 1. The campaign CONVERGED, and on the smoke lane's triangulated value.
#--------------------------------------------------------------------------
if [ "$APP_EXIT" = "0" ]; then
  ok "app exit: 0"
else
  bad "app exit: '$APP_EXIT' (expected 0)"
fi

objective="$(jsonval "$RESULTS" objectiveValue)"
if [ -n "$objective" ] && python3 -c "
import sys
sys.exit(0 if abs(float('$objective') - float('$ORACLE')) <= float('$TOLERANCE') else 1)" 2>/dev/null; then
  ok "envelope objective: $objective (the relaxed instance's triangulated value $ORACLE +/-$TOLERANCE)"
else
  bad "envelope objective: '$objective' (the relaxed instance's triangulated value $ORACLE +/-$TOLERANCE)"
fi

#--------------------------------------------------------------------------
# 2. cuopt ACTUALLY RAN as the candidate, at the price site.
#--------------------------------------------------------------------------
# ROLE-AGNOSTIC ON PURPOSE. This check asks whether the ENGINE the binding
# names is the engine that ran; which role string the dispatch site stamps is a
# separate question, asked separately below so a failure there cannot be read
# as "cuopt never ran" and vice versa.
cuopt_solves=0
for d in sub1 sub2; do
  cuopt_solves=$((cuopt_solves + $(countre "$WORKDIR/$d.err" 'engine=cuopt; role=price_subproblem')))
done
if [ "$cuopt_solves" -ge 1 ]; then
  ok "candidate: cuopt performed $cuopt_solves price-subproblem solve(s)"
else
  bad "candidate: zero cuopt price-subproblem stamps -- the binding named cuopt and something else ran"
fi

# THE LP ROLE, which is what the relaxed staging exists to produce: the
# dispatch site calls solveLp() and stamps role=price_subproblem_lp for a
# model with no integer column (pf_SubprobService_Solver_Manager.cpp,
# runSymphony()). docs/design/engines_close.md s4.1.
cuopt_lp=0
for d in sub1 sub2; do
  cuopt_lp=$((cuopt_lp + $(countre "$WORKDIR/$d.err" 'engine=cuopt; role=price_subproblem_lp')))
done
if [ "$cuopt_lp" -ge 1 ]; then
  ok "role: $cuopt_lp cuopt stamp(s) read role=price_subproblem_lp on the relaxed instance"
else
  bad "role: no cuopt stamp reads role=price_subproblem_lp although the staged model carries \
no integrality (section 0) -- docs/design/engines_close.md s4.1"
fi

#--------------------------------------------------------------------------
# 3. THE GUARANTEE CLAIM, AND THE ONE NO HOOK CAN SIMULATE.
#
# PF_PRICING_FORCE_UNPROVEN is NOT set on this lane, and that is deliberate: on a
# real device cuopt's rounds are uncertified because caps().proofStatuses is
# FALSE, not because a test variable said so. A certification record here is
# therefore evidence about the ENGINE rather than about the harness.
#--------------------------------------------------------------------------
if [ -n "${PF_PRICING_FORCE_UNPROVEN:-}" ]; then
  bad "hook: PF_PRICING_FORCE_UNPROVEN is set. It must NOT be on this lane -- with it set, a certification record proves nothing about cuopt."
else
  ok "hook: PF_PRICING_FORCE_UNPROVEN is NOT set -- any certification below is the engine's own doing"
fi

certs=0
for d in sub1 sub2; do
  certs=$((certs + $(countre "$WORKDIR/$d.err" \
    'candidate_engine=cuopt; certifying_engine=symphony; trigger=no_improving_column_unproven')))
done
if [ "$certs" -ge 1 ]; then
  ok "certification: $certs round(s) referred from cuopt to symphony with no test hook set"
else
  bad "certification: no 'candidate_engine=cuopt; certifying_engine=symphony' record. cuopt answers caps().proofStatuses FALSE, so every empty round it produces must be referred."
fi

sym_solves=0
for d in sub1 sub2; do
  sym_solves=$((sym_solves + $(countre "$WORKDIR/$d.err" 'engine=symphony; role=price_subproblem')))
done
if [ "$sym_solves" -ge 1 ]; then
  ok "certification: symphony performed $sym_solves certifying solve(s)"
else
  bad "certification: zero symphony solves -- the referral was logged but no certification solve ran"
fi

# SYMPHONY APPEARS ONLY AS THE CERTIFIER, and the evidence has to be indirect
# because it cannot be read off the role.
#
# The certifying solve runs through the SAME dispatch site as the candidate's,
# by design -- m_PriceEngineOverride is resolved there precisely so the
# certification takes the identical code path -- so the certifier's stamp
# carries the same role string a candidate solve would. The role therefore
# cannot separate them, and asserting on it would be asserting on a string that
# does not carry the distinction.
#
# What CAN be said is that every symphony solve is ACCOUNTED FOR by a referral:
# each certification record triggers exactly one certifying solve, so a
# symphony solve in excess of the certification count is a symphony solve that
# nothing referred -- i.e. symphony running as a CANDIDATE, which is exactly
# what this control exists to exclude.
# AND IT REFUSES TO PASS VACUOUSLY. With no certification record at all the
# bound below is 0 <= 0, which is true and says nothing: a run where the
# candidate never solved would otherwise report this control as evidence that
# symphony stayed out of the candidate role. It has to have something to bound.
if [ "$certs" -lt 1 ]; then
  bad "control: zero certification records, so this control has nothing to bound -- it \
must NOT be read as evidence that symphony stayed out of the candidate role"
elif [ "$sym_solves" -le "$certs" ]; then
  ok "control: $sym_solves symphony solve(s) against $certs certification record(s) -- every \
symphony solve was REFERRED; none ran in the candidate role"
else
  bad "control: $sym_solves symphony solve(s) but only $certs certification record(s) -- \
$((sym_solves - certs)) symphony solve(s) that nothing referred, i.e. symphony ran as a candidate"
fi

#--------------------------------------------------------------------------
# 4. THE PROBE AGREED. A wrong name in the hand-derived declaration subset
#    surfaces here as symbol_mismatch, and it is a DECLARATION defect rather
#    than a machine problem. Named as such so whoever reads it corrects the right file.
#--------------------------------------------------------------------------
if grep -qF "symbol_mismatch" "$WORKDIR"/*.err 2>/dev/null; then
  bad "probe: symbol_mismatch reported. This is a DECLARATION DEFECT in pf_cuopt_c_decls.h, not a machine problem -- correct the name there (docs/design/engine_cuopt.md s3.1) and re-run."
else
  ok "probe: no symbol_mismatch -- every required symbol resolved against the real export table"
fi

echo "----"
if [ "$FAIL" -eq 0 ]; then
  echo "ASSERT PASS  (cuopt-roles-smoke) -- $PASS check(s)"
  exit 0
fi
echo "ASSERT FAIL  (cuopt-roles-smoke) -- $PASS passed, $FAIL failed"
exit 1
