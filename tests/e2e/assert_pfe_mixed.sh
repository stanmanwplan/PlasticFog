#!/usr/bin/env bash
#
# assert_pfe_mixed.sh -- the pfe-mixed (per-binding ENGINE) assertions.
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# Usage:
#   assert_pfe_mixed.sh <mixed-workdir> <defaults-workdir>
#
# WHY THIS LANE EXISTS SEPARATELY FROM pfe001.
#
# pfe001 proves HiGHS can price a block. It cannot prove the selection is PER
# BINDING, because both of its children resolve the same name -- a dispatch that
# read the document once and applied one engine to every subproblem in the
# process would satisfy every assertion pfe001 makes.
#
# Here the two children resolve DIFFERENT names in ONE campaign, against ONE
# master, in ONE constellation: child_a (service 10058, staged as sub1) on
# symphony and child_b (service 10048, staged as sub2) on highs. A dispatch that
# is per-process, per-build or per-anything-but-binding has to be wrong about
# one of them, and the four cross-checks below are what catch it: each child is
# asserted BOTH for the engine it should have used AND for the absence of the
# other child's engine.
#
# THE OBJECTIVE IS COMPARED AGAINST A REAL RUN, NOT A CONSTANT.
#
# The lane runs the same document twice -- once mixed, once with no solver block
# anywhere so every engine is the role default -- and asserts the two objectives
# are identical. Comparing against a remembered number would let both runs be
# wrong together; comparing two runs of the same instance is what makes this an
# engine-equality assertion. The oracle is asserted as well, so a pair that
# agreed with each other and with nothing else still fails.
#
# Exit status: 0 PASS, 1 FAIL.

set -uo pipefail

MIXED_DIR="${1:-}"
DEFAULTS_DIR="${2:-}"

[ -n "$MIXED_DIR" ] && [ -d "$MIXED_DIR" ] \
  || { echo "assert_pfe_mixed.sh: mixed workdir missing" >&2; exit 1; }
[ -n "$DEFAULTS_DIR" ] && [ -d "$DEFAULTS_DIR" ] \
  || { echo "assert_pfe_mixed.sh: defaults workdir missing" >&2; exit 1; }

# The same instance as pfe001, so the same oracle. See
# tests/fixtures/pfe001/README.md for the four-combination enumeration.
ORACLE="6.0"
TOLERANCE="0.005"

PASS=0
FAIL=0
ok()  { echo "PASS  $*"; PASS=$((PASS + 1)); }
bad() { echo "FAIL  $*"; FAIL=$((FAIL + 1)); }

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

echo "---- pfe-mixed per-binding engine lane ----"

MIXED_RESULTS="$MIXED_DIR/app/results.json"
DEFAULTS_RESULTS="$DEFAULTS_DIR/app/results.json"

#--------------------------------------------------------------------------
# 1. Both runs completed.
#--------------------------------------------------------------------------
for pair in "mixed:$MIXED_DIR" "defaults:$DEFAULTS_DIR"; do
  label="${pair%%:*}"
  dir="${pair#*:}"
  rc="$(cat "$dir/app_exit_code" 2>/dev/null)"
  if [ "$rc" = "0" ]; then
    ok "app exit ($label): 0"
  else
    bad "app exit ($label): '$rc' (expected 0)"
  fi
done

for pair in "mixed:$MIXED_RESULTS" "defaults:$DEFAULTS_RESULTS"; do
  label="${pair%%:*}"
  f="${pair#*:}"
  if [ -f "$f" ]; then
    ok "results document ($label): present"
  else
    bad "results document ($label): missing at $f"
  fi
done

#--------------------------------------------------------------------------
# 2. THE PER-BINDING EVIDENCE. This is what the lane exists for.
#
#    sub1 (child_a, 10058) -> symphony, and NOT highs
#    sub2 (child_b, 10048) -> highs,    and NOT symphony
#
# Both halves of each pair are asserted. The positive alone would be satisfied
# by a dispatch that ran both engines everywhere.
#--------------------------------------------------------------------------
a_symph=$(countre "$MIXED_DIR/sub1.err" 'engine=symphony; role=price_subproblem_mip')
a_highs=$(countre "$MIXED_DIR/sub1.err" 'engine=highs; role=price_subproblem_mip')
b_symph=$(countre "$MIXED_DIR/sub2.err" 'engine=symphony; role=price_subproblem_mip')
b_highs=$(countre "$MIXED_DIR/sub2.err" 'engine=highs; role=price_subproblem_mip')

echo "      mixed engine stamps: sub1 symphony=$a_symph highs=$a_highs | sub2 symphony=$b_symph highs=$b_highs"

if [ "$a_symph" -ge 1 ]; then
  ok "engine (sub1 / child_a): symphony performed $a_symph solve(s) as its binding names"
else
  bad "engine (sub1 / child_a): no symphony stamp despite a symphony binding"
fi
if [ "$a_highs" -eq 0 ]; then
  ok "engine (sub1 / child_a): zero highs solves -- the other child's engine did not leak in"
else
  bad "engine (sub1 / child_a): $a_highs highs solve(s) despite a symphony binding"
fi

if [ "$b_highs" -ge 1 ]; then
  ok "engine (sub2 / child_b): highs performed $b_highs solve(s) as its binding names"
else
  bad "engine (sub2 / child_b): no highs stamp despite a highs binding"
fi
if [ "$b_symph" -eq 0 ]; then
  ok "engine (sub2 / child_b): zero symphony solves -- the role default did not override the binding"
else
  bad "engine (sub2 / child_b): $b_symph symphony solve(s) despite a highs binding"
fi

# The control run must resolve the role default at BOTH children, because it
# names no engine at all. Without this, "symphony ran at sub1" in the mixed run
# would not distinguish a binding that is honoured from one that is ignored.
d_a_symph=$(countre "$DEFAULTS_DIR/sub1.err" 'engine=symphony; role=price_subproblem_mip')
d_b_symph=$(countre "$DEFAULTS_DIR/sub2.err" 'engine=symphony; role=price_subproblem_mip')
d_highs=$(( $(countre "$DEFAULTS_DIR/sub1.err" 'engine=highs;') + $(countre "$DEFAULTS_DIR/sub2.err" 'engine=highs;') ))
echo "      defaults engine stamps: sub1 symphony=$d_a_symph | sub2 symphony=$d_b_symph | highs anywhere=$d_highs"

if [ "$d_a_symph" -ge 1 ] && [ "$d_b_symph" -ge 1 ] && [ "$d_highs" -eq 0 ]; then
  ok "engine (defaults control): both children resolved the role default symphony, zero highs solves"
else
  bad "engine (defaults control): sub1 symphony=$d_a_symph sub2 symphony=$d_b_symph highs=$d_highs (expected >=1, >=1, 0)"
fi

#--------------------------------------------------------------------------
# 3. THE OBJECTIVES ARE IDENTICAL, and both match the oracle.
#--------------------------------------------------------------------------
mixed_obj="$(jsonval "$MIXED_RESULTS" objectiveValue)"
defaults_obj="$(jsonval "$DEFAULTS_RESULTS" objectiveValue)"
echo "      objectives: mixed=$mixed_obj defaults=$defaults_obj oracle=$ORACLE"

if [ -n "$mixed_obj" ] && [ -n "$defaults_obj" ] && python3 -c "
import sys
sys.exit(0 if abs(float('$mixed_obj') - float('$defaults_obj')) <= float('$TOLERANCE') else 1)" 2>/dev/null; then
  ok "objective equality: the mixed run and the all-defaults run of the SAME document agree ($mixed_obj vs $defaults_obj)"
else
  bad "objective equality: mixed='$mixed_obj' defaults='$defaults_obj' -- an engine change moved the answer"
fi

for pair in "mixed:$mixed_obj" "defaults:$defaults_obj"; do
  label="${pair%%:*}"
  value="${pair#*:}"
  if [ -n "$value" ] && python3 -c "
import sys
sys.exit(0 if abs(float('$value') - float('$ORACLE')) <= float('$TOLERANCE') else 1)" 2>/dev/null; then
    ok "envelope objective ($label): $value (oracle $ORACLE +/-$TOLERANCE)"
  else
    bad "envelope objective ($label): '$value' (oracle $ORACLE +/-$TOLERANCE)"
  fi
done

#--------------------------------------------------------------------------
# 4. Both runs were genuinely distributed and genuinely optimal.
#--------------------------------------------------------------------------
for pair in "mixed:$MIXED_RESULTS" "defaults:$DEFAULTS_RESULTS"; do
  label="${pair%%:*}"
  f="${pair#*:}"
  status="$(jsonval "$f" status)"
  pricing="$(jsonval "$f" provenance.pricing)"
  if [ "$status" = "optimal" ]; then
    ok "envelope status ($label): optimal"
  else
    bad "envelope status ($label): '$status' (expected optimal)"
  fi
  if [ "$pricing" = "distributed" ]; then
    ok "envelope provenance ($label): pricing = distributed"
  else
    bad "envelope provenance ($label): pricing = '$pricing' (expected distributed)"
  fi
done

#--------------------------------------------------------------------------
# 5. Nothing is rejected by a state machine, in either run.
#--------------------------------------------------------------------------
rejected=0
live=0
for dir in "$MIXED_DIR" "$DEFAULTS_DIR"; do
  for f in "$dir"/rmp.out "$dir"/rmp.err "$dir"/sub1.out "$dir"/sub1.err "$dir"/sub2.out "$dir"/sub2.err; do
    n=$(count "$f" "state.command_rejected")
    rejected=$((rejected + n))
    live=$((live + $(live_refusals "$f")))
  done
done
if [ "$rejected" -eq 0 ]; then
  ok "state machines: zero state.command_rejected records across both runs"
elif [ "$live" -eq 0 ]; then
  ok "state machines: no command refused by a machine holding a problem ($rejected record(s) of a machine in st_NONE or naming none)"
else
  bad "state machines: $live state.command_rejected record(s)"
fi

echo "----"
if [ "$FAIL" -eq 0 ]; then
  echo "ASSERT PASS  (pfe-mixed) -- $PASS check(s)"
  exit 0
fi
echo "ASSERT FAIL  (pfe-mixed) -- $PASS passed, $FAIL failed"
exit 1
