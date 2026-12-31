#!/usr/bin/env bash
#
# assert_cuopt_smoke.sh -- the GATED real-GPU cuOpt smoke assertions.
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# Usage:
#   assert_cuopt_smoke.sh <workdir>
#
# THIS IS THE ONLY LANE THAT CAN PROVE THE ADAPTER IS CORRECT, and it is
# therefore the only one whose absence has to be stated rather than glossed.
#
# Everything else about the adapter is proven against tests/tools/cuopt_stub,
# which does no mathematics and whose symbol names were written from the SAME
# hand-derived declaration subset the adapter uses. The stub and the adapter
# agreeing is INTERNAL CONSISTENCY -- it says nothing about whether
# pf_cuopt_c_decls.h matches NVIDIA's shipping cuopt_c.h, and nothing about
# whether cuOpt returns the right numbers through it.
#
# Two claims live here and nowhere else:
#
#   1. THE DECLARATION SUBSET IS RIGHT. A real libcuopt loads, every REQUIRED
#      symbol resolves against the real export table, and the probe reports
#      `ok`. A wrong name in the subset surfaces as symbol_mismatch:<name>.
#
#   2. THE ARITHMETIC IS RIGHT. The LP RELAXATION of pfe001's matrix under
#      engine:cuopt reaches the SAME objective as highs AND as clp, to 1e-4,
#      on the IDENTICAL staged instance, every leg's price solves Optimal; the
#      highs and clp legs end optimal and the cuopt leg feasible, because
#      cuopt's emptiness claims carry no proof (its proof is withheld). Parity
#      against already-proven engines rather than against a constant of this
#      lane's own is the point: an adapter wrong in the same direction as its
#      own expected value would pass a self-referential check. THREE-WAY,
#      because two engines can be wrong in the same direction; clp is the
#      independent CPU reference that closes that gap on a relaxed instance,
#      where pfe001's MIP hand oracle cannot.
#
#      WHY THE RELAXATION. cuopt's caps().mip is FALSE and its
#      solveMip() refuses BY NAME, so a lane that pointed it at pfe001's
#      `binary` interface columns would ask the engine for the one thing it
#      says it cannot do. A supervised smoke measured exactly
#      that: stamps reading status=not_solved and a campaign that stalled to
#      its timeout. The models are therefore staged LP-RELAXED -- in COPIES,
#      never in the committed fixture -- and section 0 proves both halves of
#      that on every run.
#
# WHY IT IS GATED, AND WHY --lane all NEVER INCLUDES IT. It needs a GPU, a
# driver and a cuOpt install, none of which exist on the default matrix's
# machines. A lane that failed everywhere it could not run would be disabled
# within a week and would then be proving nothing while appearing to.
#
# Exit status: 0 PASS, 1 FAIL.

set -uo pipefail

WORKDIR="${1:-}"
[ -n "$WORKDIR" ] && [ -d "$WORKDIR" ] || {
  echo "assert_cuopt_smoke.sh: workdir missing" >&2; exit 1; }

PASS=0
FAIL=0
ok()  { echo "PASS  $*"; PASS=$((PASS + 1)); }
bad() { echo "FAIL  $*"; FAIL=$((FAIL + 1)); }

# THE PARITY TOLERANCE. 1e-4. Loose enough for a
# first-order method (PDLP is not a simplex and does not return a vertex to
# machine precision), tight enough that a wrong model or a wrong sign cannot
# hide inside it.
TOLERANCE="0.0001"

#--------------------------------------------------------------------------
# 0. THE STAGING IS THE LP RELAXATION, AND THE FIXTURE IS UNTOUCHED.
#
# A supervised smoke measured this lane pointing an engine
# whose caps().mip is FALSE at pfe001's integral price subproblems, so the lane
# stages LP-RELAXED COPIES. Two things have to be true for that to mean
# anything, and neither is taken on trust:
#
#   * the COPIES really carry no integrality left, and
#   * the COMMITTED models are not what got relaxed.
#
# The second is checked against `git show HEAD:` rather than against a
# remembered checksum, so it cannot be satisfied by an expectation that went
# stale beside the file it describes.
#
# ASSERTED FIRST, ahead of the probe, for the same reason the no-stub control
# is asserted before any claim that depends on it: every number below is a
# number about the wrong instance if this section fails.
#--------------------------------------------------------------------------
echo "--- the relaxed staging ---"

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"

# THE STAGED COPIES CARRY NO INTEGRALITY. Matched inside a `var` statement, the
# same anchor the staging function relaxes on, so the two cannot disagree about
# what an integrality declaration is.
#
# ONLY THE MODELS THIS LANE ACTUALLY RUNS, and that list is derived rather than
# globbed. run_constellation stages the repo's WHOLE app/ directory before
# installing the lane's own models over it, so app/ also holds Pf_001.zpl,
# Pf_002.zpl and subprob.zpl -- template models belonging to other scenarios,
# which this lane never compiles and which are of course still integral. The
# first real run of this check globbed app/*.zpl and named all three: a true
# statement about the wrong files. The list below comes from the COMPOSED
# FIXTURE instead -- every model the staging relaxed, plus the root under the
# name run_constellation installs it as.
STAGED_MODELS=""
for f in "$WORKDIR"/fixture/*.zpl; do
  [ -f "$f" ] || continue
  STAGED_MODELS="$STAGED_MODELS $f"
  base="$(basename "$f")"
  [ -f "$WORKDIR/app/$base" ] && STAGED_MODELS="$STAGED_MODELS $WORKDIR/app/$base"
done
[ -f "$WORKDIR/app/Pf.zpl" ] && STAGED_MODELS="$STAGED_MODELS $WORKDIR/app/Pf.zpl"

STAGED_ZPL=0
INTEGRAL_LEFT=""
for f in $STAGED_MODELS; do
  STAGED_ZPL=$((STAGED_ZPL + 1))
  if /usr/bin/grep -Eq '^[[:space:]]*var[[:space:]][^;]*(binary|integer)' "$f"; then
    INTEGRAL_LEFT="$INTEGRAL_LEFT $(basename "$f")"
  fi
done

if [ "$STAGED_ZPL" -eq 0 ]; then
  bad "staging: no staged .zpl was found under $WORKDIR -- the relaxation cannot be checked"
elif [ -n "$INTEGRAL_LEFT" ]; then
  bad "staging: integrality survives in the STAGED models:$INTEGRAL_LEFT"
else
  ok "staging: $STAGED_ZPL staged model(s), and NOT ONE carries a binary/integer declaration"
fi

# THE RELAXATION REALLY HAPPENED. An empty evidence file would mean the staging
# copied clean models rather than relaxing dirty ones, which is the same
# outcome for a different reason and must not read as success.
if [ -s "$WORKDIR/relaxation.txt" ]; then
  ok "staging: the relaxation recorded $(/usr/bin/grep -c '^-   ' "$WORKDIR/relaxation.txt") \
substitution(s); see $WORKDIR/relaxation.txt"
else
  bad "staging: no relaxation evidence at $WORKDIR/relaxation.txt -- nothing was relaxed"
fi

# THE COMMITTED FIXTURE IS BYTE-IDENTICAL TO HEAD. R6: the relaxation happens
# at STAGING time, never to a committed model.
FIXTURE_DRIFT=""
for rel in tests/fixtures/pfe001/Pf_e001.zpl \
           tests/fixtures/pfe001/Sub_01.zpl \
           tests/fixtures/pfe001/choices.data \
           tests/fixtures/pfe001/rmp.data \
           tests/fixtures/pfe001/subprobs.data; do
  have="$(sha256sum < "$REPO_ROOT/$rel" | cut -d' ' -f1)"
  want="$(git -C "$REPO_ROOT" show "HEAD:$rel" | sha256sum | cut -d' ' -f1)"
  [ "$have" = "$want" ] || FIXTURE_DRIFT="$FIXTURE_DRIFT $rel"
done
if [ -z "$FIXTURE_DRIFT" ]; then
  ok "staging: all 5 committed pfe001 model files are byte-identical to HEAD"
else
  bad "staging: the COMMITTED fixture was modified:$FIXTURE_DRIFT -- the relaxation must \
happen in the staged copy and nowhere else"
fi

#--------------------------------------------------------------------------
# 1. The probe reached a REAL library.
#--------------------------------------------------------------------------
echo "--- the real library ---"

PROBE_OUTCOME="$(cat "$WORKDIR/probe_outcome" 2>/dev/null)"
if [ "$PROBE_OUTCOME" = "ok" ]; then
  ok "the probe reports 'ok' against the real cuOpt install"
else
  bad "the probe reports '$PROBE_OUTCOME', expected 'ok' -- see docs/design/engine_cuopt.md s3"
fi

# THE DECLARATION SUBSET IS THE THING BEING VERIFIED HERE. A symbol_mismatch is
# not a machine problem; it is a defect in pf_cuopt_c_decls.h, and it is named
# so the remedy is a two-minute edit rather than a bisect.
case "$PROBE_OUTCOME" in
  symbol_mismatch:*)
    bad "DECLARATION SUBSET DEFECT: ${PROBE_OUTCOME#symbol_mismatch:} is not exported by the "\
"real libcuopt. Correct pf_cuopt_c_decls.h and re-run."
    ;;
esac

STUB_USED="$(cat "$WORKDIR/stub_used" 2>/dev/null)"
if [ "$STUB_USED" = "no" ]; then
  ok "control: NO stub was on PF_CUOPT_LIB -- this ran against a real install"
else
  bad "control: a stub was staged, so this lane is not testing a real library"
fi

#--------------------------------------------------------------------------
# 2. The document is ACCEPTED and SOLVED.
#--------------------------------------------------------------------------
echo "--- acceptance and solve ---"

# EVERY STAMP COUNT IN THIS FILE COMES THROUGH HERE, so the way this lane reads
# the structured stream is stated once instead of four times. R5: stderr only,
# never stdout, exactly as every other engine lane reads them.
stamps() {
  local d="$1" re="$2" f n total=0
  for f in "$d"/*.err; do
    [ -f "$f" ] || continue
    n=$(/usr/bin/grep -acE -- "$re" "$f" 2>/dev/null); [ -n "$n" ] || n=0
    total=$((total + n))
  done
  printf '%s' "$total"
}

APP_EXIT="$(cat "$WORKDIR/app_exit_code" 2>/dev/null)"
# cuopt's emptiness claims carry no proof and stay unproven after the re-ask, so the proof is withheld: exit 10
if [ "$APP_EXIT" = "10" ]; then
  ok "pf_App exited 10"
else
  bad "pf_App exited '$APP_EXIT', expected 10"
fi

# THE BOUND BESIDE THE WORD: a campaign whose proof is withheld publishes a bestBound that is valid or none. When
# present it may not exceed the relaxed optimum, pfe001's hand oracle (section 3 checks the relaxation keeps it);
# when absent the envelope says so (absent=bestBound). Read from the envelope as the runner reads its objective.
PFE001_ORACLE="$(sed -n 's/^ORACLE="\(.*\)"$/\1/p' "$(dirname "${BASH_SOURCE[0]}")/assert_pfe001.sh" | head -1)"
CUOPT_BOUND="$(python3 - "$WORKDIR/app/results.json" "$PFE001_ORACLE" <<'PYEOF' 2>/dev/null
import json, sys
try:
    overall = json.load(open(sys.argv[1]))["overall"]
    oracle = float(sys.argv[2])
except Exception:
    print("unreadable"); sys.exit(0)
bound = overall.get("bestBound")
if bound is not None:
    try:
        value = float(bound)   # a value in hand is below 1e30 in magnitude, as the contract's guards read one
        print(("valid %r" if abs(value) < 1.0e30 and value <= oracle + 0.005 else "above %r") % bound)
    except Exception:
        print("unreadable %r" % bound)
elif any("absent=bestBound" in str(d) for d in overall.get("diagnostics") or []):
    print("absent")
else:
    print("unstated")
PYEOF
)"
case "$CUOPT_BOUND" in
  valid*) ok "envelope bestBound: ${CUOPT_BOUND#valid } -- a valid bound, not above the ORACLE $PFE001_ORACLE (+0.005)" ;;
  absent) ok "envelope bestBound: absent, and the envelope says so (absent=bestBound)" ;;
  above*) bad "envelope bestBound: ${CUOPT_BOUND#above } is above the ORACLE $PFE001_ORACLE (+0.005) -- not a valid bound" ;;
  *)      bad "envelope bestBound: '$CUOPT_BOUND' -- neither a valid bound nor an absence the envelope states" ;;
esac

# SOLVE RECORDS ONLY: the engine layer's stamp is `engine=cuopt; role=...`, and
# the anchor keeps the `candidate_engine=cuopt;` certification lines and the
# pricing-round records out of the count.
CUOPT_SOLVES="$(stamps "$WORKDIR" '(^|[^_a-z])engine=cuopt; role=')"
if [ "$CUOPT_SOLVES" -gt 0 ]; then
  ok "cuopt actually solved: $CUOPT_SOLVES engine stamp(s) on the structured stream"
else
  bad "no engine=cuopt stamp appeared -- the binding did not reach the runtime"
fi

# AND THE ENGINE IT REPLACED DID NOT RUN. The positive alone would be satisfied
# by a dispatch that ran both engines, which is the control every engine lane
# carries. Pf_ecuopt_legal carries the terminal-only
# policy, so symphony runs as the CERTIFIER of the closing
# claims, each solve announced by a `candidate_engine=cuopt;
# certifying_engine=symphony` record. The control is therefore the one
# assert_cuopt_roles_smoke.sh holds: at least one certification recorded, and
# no symphony SOLVE record at the children beyond the certifications recorded.
SYMPHONY_SOLVES=0
CERTIFICATIONS=0
for f in "$WORKDIR"/sub*.err; do
  [ -f "$f" ] || continue
  n=$(/usr/bin/grep -acF "engine=symphony; role=price_subproblem" "$f" 2>/dev/null); [ -n "$n" ] || n=0
  SYMPHONY_SOLVES=$((SYMPHONY_SOLVES + n))
  n=$(/usr/bin/grep -acF "candidate_engine=cuopt; certifying_engine=symphony" "$f" 2>/dev/null); [ -n "$n" ] || n=0
  CERTIFICATIONS=$((CERTIFICATIONS + n))
done
if [ "$CERTIFICATIONS" -lt 1 ]; then
  bad "control: zero cuopt->symphony certification records -- the terminal-only policy certified nothing"
elif [ "$SYMPHONY_SOLVES" -le "$CERTIFICATIONS" ]; then
  ok "control: $SYMPHONY_SOLVES symphony solve(s) at the children against $CERTIFICATIONS certification(s) -- symphony only certified; cuopt priced"
else
  bad "control: $SYMPHONY_SOLVES symphony solve(s) at the children but only $CERTIFICATIONS certification(s) -- symphony ran as a candidate"
fi

# THE STATUS ON cuopt's OWN STAMP, not on any stamp anywhere in the workdir.
# Read from the stamp that carries engine=cuopt, because a lane must not be
# able to pass this check on the strength of some other engine having
# succeeded.
CUOPT_OPTIMAL="$(stamps "$WORKDIR" 'engine=cuopt;.*status=optimal')"
if [ "$CUOPT_OPTIMAL" -gt 0 ]; then
  ok "cuopt reported status=optimal on $CUOPT_OPTIMAL of its $CUOPT_SOLVES stamp(s)"
else
  bad "no engine=cuopt stamp reported status=optimal (cuopt stamps seen: $CUOPT_SOLVES)"
fi

# THE ROLE THE RELAXATION EXISTS TO PROVE, read at the dispatch site.
#
# A price subproblem carrying no integrality is an LP, and the stamp is where
# that is either visible or not.
#
# The dispatch site (pf_SubprobService_Solver_Manager.cpp, runSymphony())
# calls solveLp() for a model with no integer column and stamps
# role=price_subproblem_lp, solveMip() and role=price_subproblem_mip
# otherwise. See docs/design/engines_close.md s4.1.
CUOPT_LP_ROLE="$(stamps "$WORKDIR" 'engine=cuopt;.*role=price_subproblem_lp')"
if [ "$CUOPT_LP_ROLE" -gt 0 ]; then
  ok "role: $CUOPT_LP_ROLE cuopt stamp(s) read role=price_subproblem_lp -- the relaxation \
reached the dispatch site"
else
  bad "role: no cuopt stamp reads role=price_subproblem_lp. The staged model carries no \
integrality (section 0), so the dispatch site should have stamped the LP role -- \
docs/design/engines_close.md s4.1"
fi

#--------------------------------------------------------------------------
# 3. THREE-WAY PARITY, on the IDENTICAL relaxed instance.
#
# WHY THREE AND NOT TWO. Parity against one engine is satisfied by two engines
# wrong in the same direction. pfe001's hand oracle of 6.0 would close that gap
# -- but that is a MIP oracle and this lane runs the RELAXATION, so the
# closure has to come from a second INDEPENDENT solver on the relaxed instance.
# clp is a different codebase from HiGHS, is role-legal at a price subproblem
# by the role table, and is handed the SAME staged directory the other two are.
#--------------------------------------------------------------------------
echo "--- three-way parity on the relaxed instance ---"

CUOPT_OBJ="$(cat "$WORKDIR/cuopt_objective" 2>/dev/null)"
HIGHS_OBJ="$(cat "$WORKDIR/highs_objective" 2>/dev/null)"
CLP_OBJ="$(cat "$WORKDIR/clp_objective" 2>/dev/null)"
HIGHS_DIR="$(cat "$WORKDIR/highs_workdir" 2>/dev/null)"
CLP_DIR="$(cat "$WORKDIR/clp_workdir" 2>/dev/null)"

# Printed before the verdicts, and empty is printed as empty: a leg that
# produced no number must never look like a leg that produced one.
echo "  objectives -- cuopt='$CUOPT_OBJ' highs='$HIGHS_OBJ' clp='$CLP_OBJ'"

within() {
  python3 -c "
import sys
try:
    sys.exit(0 if abs(float('$1') - float('$2')) <= float('$3') else 1)
except Exception:
    sys.exit(1)
" 2>/dev/null
}

for peer in "highs:$HIGHS_OBJ" "clp:$CLP_OBJ"; do
  peer_name="${peer%%:*}"
  peer_obj="${peer#*:}"
  if [ -n "$CUOPT_OBJ" ] && [ -n "$peer_obj" ]; then
    if within "$CUOPT_OBJ" "$peer_obj" "$TOLERANCE"; then
      ok "parity: cuopt $CUOPT_OBJ equals $peer_name $peer_obj within $TOLERANCE"
    else
      bad "PARITY FAILED: cuopt $CUOPT_OBJ vs $peer_name $peer_obj, tolerance $TOLERANCE"
    fi
  else
    bad "parity vs $peer_name could not be evaluated: cuopt='$CUOPT_OBJ' $peer_name='$peer_obj'"
  fi
done

# ...AND ALL THREE REACHED AN ANSWER, their price solves Optimal. Two legs that
# both failed would agree on an empty objective, and the comparison above would
# then be comparing two absences to each other. Each leg is asked separately, in
# its own workdir.
for leg in "cuopt:$WORKDIR" "highs:$HIGHS_DIR" "clp:$CLP_DIR"; do
  leg_name="${leg%%:*}"
  leg_dir="${leg#*:}"
  if [ -z "$leg_dir" ] || [ ! -d "$leg_dir" ]; then
    bad "status: the $leg_name leg has no workdir recorded -- that leg did not run"
    continue
  fi
  leg_exit="$(cat "$leg_dir/app_exit_code" 2>/dev/null)"
  leg_optimal="$(stamps "$leg_dir" 'role=price_subproblem_.*status=optimal')"
  leg_want=0
  # cuopt's emptiness claims carry no proof and stay unproven after the re-ask, so the proof is withheld: exit 10
  [ "$leg_name" = "cuopt" ] && leg_want=10
  if [ "$leg_exit" = "$leg_want" ] && [ "$leg_optimal" -gt 0 ]; then
    ok "status: the $leg_name leg exited $leg_exit with $leg_optimal Optimal price-subproblem solve(s)"
  else
    bad "status: the $leg_name leg exited '$leg_exit' (expected $leg_want) with $leg_optimal Optimal \
price-subproblem solve(s)"
  fi
done

# THE RELAXATION IS EXACT ON THIS INSTANCE, and it is CHECKED rather than
# asserted in prose. Substituting the equality rows, pfe001's relaxed objective
# is 10 - 3*a1 - 4*b1 over a1 + b1 <= 1 with both in [0,1]; the maximum of
# 3*a1 + 4*b1 there is 4, attained at the INTEGRAL vertex (0,1). So the relaxed
# optimum is 6.0 -- pfe001's own hand oracle, unmoved.
#
# Checked on the HIGHS leg, because that is the leg whose number is independent
# of the cuopt adapter. This is NOT the parity claim; it is the
# guard that says the staging relaxed the instance instead of replacing it with
# a different problem, and it is the one place the MIP oracle still belongs.
ORACLE="$(sed -n 's/^ORACLE="\(.*\)"$/\1/p' \
  "$(dirname "${BASH_SOURCE[0]}")/assert_pfe001.sh" | head -1)"
if [ -z "$ORACLE" ]; then
  bad "the pfe001 oracle could not be read out of assert_pfe001.sh"
elif [ -z "$HIGHS_OBJ" ]; then
  bad "exactness: the highs leg produced no objective, so the relaxation is unchecked"
elif within "$HIGHS_OBJ" "$ORACLE" "0.005"; then
  ok "exactness: the relaxed instance solves to $HIGHS_OBJ on highs -- pfe001's own hand \
oracle $ORACLE, so the relaxation did not move the problem"
else
  bad "exactness: the relaxed instance solves to $HIGHS_OBJ on highs, NOT the hand oracle \
$ORACLE. The relaxation moved the problem -- re-derive before trusting any parity above."
fi

echo
echo "assert_cuopt_smoke: $PASS passed, $FAIL failed"
[ "$FAIL" -eq 0 ] || exit 1
exit 0
