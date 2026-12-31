#!/usr/bin/env bash
#
# assert_pfe001.sh -- the pfe001 (price-directed ENGINE) assertions.
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# Usage:
#   assert_pfe001.sh <workdir>
#
# WHAT THIS ASSERTS THAT NO INHERITED LANE CAN.
#
# Every inherited price lane resolves the ROLE DEFAULT at its subproblems --
# symphony -- because that is what an absent binding resolves to. So none of
# them can distinguish "the seam
# resolved a name" from "the seam ignored the document and used the name it
# always used". This lane binds solver.engine = highs on BOTH children and then
# asserts, from the structured stream, that highs is the engine that actually
# solved -- and that symphony did not.
#
# WHY THE ENGINE EVIDENCE COMES OFF stderr AND NOT stdout.
#
# pf_LogEngineSolve writes one record per solve into the PF_LOG structured
# stream, which pf_Error.h emits as JSON on stderr. Every harness lane parses
# service STDOUT and several assert on exact line counts, so a stamp printed
# there would be a behaviour change dressed as observability. Reading the .err
# files is therefore not a workaround -- it is the only place the evidence is
# allowed to be, and it is why this lane can prove dispatch without moving a
# single byte the inherited lanes read.
#
# THE OBJECTIVE ALONE PROVES NOTHING. DIP prices an unanswered
# block locally with its internal CBC fallback, and that fallback reproduces
# 6.0 exactly. So participation is asserted as EQUALITY per boundary, exactly
# as assert_nested.sh does, and the engine stamps are asserted separately.
#
# Exit status: 0 PASS, 1 FAIL.

set -uo pipefail

WORKDIR="${1:-}"
[ -n "$WORKDIR" ] && [ -d "$WORKDIR" ] || { echo "assert_pfe001.sh: workdir missing" >&2; exit 1; }

# THE ORACLE. Pf_e001_mono.zpl, hand-flattened and solved independently with the
# vendored SYMPHONY binary (Solution Cost 6.0000000000) and cross-checked with
# the vendored cbc (Objective value 6.00000000). The four-combination hand
# enumeration is in tests/fixtures/pfe001/README.md.
ORACLE="6.0"
TOLERANCE="0.005"

# THE PARTICIPATION INVARIANT IS EQUALITY, NOT A PINNED COUNT.
#
# assert_nested.sh pins EXPECTED_ROOT_ROUNDS=1 because pf003m's root provably
# converges in one round. This instance measured TWO rounds on its first run,
# and pinning a measured round count here would be pinning a property of DIP's
# convergence rather than a property of the decomposition -- a tuning change
# upstream would then fail this lane for a reason that has nothing to do with
# engines, which is what this lane is about.
#
# What the participation guard actually needs is that every block got its column OVER THE
# WIRE, and the observable form of that is: both children answered, and they
# answered the SAME number of times as each other. A block the root priced
# locally with DIP's internal CBC fallback contributes no publication at all, so
# it shows up as a zero or as an inequality. Both halves are required -- equality
# alone would be satisfied by two blocks that both published nothing.
MIN_ROOT_ROUNDS=1

# The product mark this assert counts. Constants only -- this script takes a
# workdir and sources nothing else.
. "$(dirname "${BASH_SOURCE[0]}")/marks.sh"
PUBLISH_MARK="$PF_MARK_SUBPROB_PUBLISH_BEGIN"

PASS=0
FAIL=0
ok()  { echo "PASS  $*"; PASS=$((PASS + 1)); }
bad() { echo "FAIL  $*"; FAIL=$((FAIL + 1)); }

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

echo "---- pfe001 price-directed engine lane ----"

#--------------------------------------------------------------------------
# 1. The run completed and produced an envelope.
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

#--------------------------------------------------------------------------
# 2. The objective, against the hand-flattened monolith.
#--------------------------------------------------------------------------
objective="$(jsonval "$RESULTS" objectiveValue)"
if [ -n "$objective" ] && python3 -c "
import sys
sys.exit(0 if abs(float('$objective') - float('$ORACLE')) <= float('$TOLERANCE') else 1)" 2>/dev/null; then
  ok "envelope objective: $objective (oracle $ORACLE +/-$TOLERANCE)"
else
  bad "envelope objective: '$objective' (oracle $ORACLE +/-$TOLERANCE)"
fi

#--------------------------------------------------------------------------
# 3. Provenance: the pricing is DISTRIBUTED.
#--------------------------------------------------------------------------
pricing="$(jsonval "$RESULTS" provenance.pricing)"
if [ "$pricing" = "distributed" ]; then
  ok "envelope provenance: pricing = distributed"
else
  bad "envelope provenance: pricing = '$pricing' (expected distributed)"
fi

#--------------------------------------------------------------------------
# 4. Participation as EQUALITY -- the participation guard.
#--------------------------------------------------------------------------
A_REPLIES=$(count "$WORKDIR/sub1.out" "$PUBLISH_MARK")
B_REPLIES=$(count "$WORKDIR/sub2.out" "$PUBLISH_MARK")
echo "      participation: child_a published $A_REPLIES, child_b published $B_REPLIES"
if [ "$A_REPLIES" -ge "$MIN_ROOT_ROUNDS" ] && [ "$B_REPLIES" -eq "$A_REPLIES" ]; then
  ok "participation: both children answered over the wire and answered equally ($A_REPLIES each)"
else
  bad "participation: child_a published $A_REPLIES and child_b published $B_REPLIES, expected both >= $MIN_ROOT_ROUNDS and EQUAL. An unequal or partial count means the root answered some block with DIP's local CBC fallback rather than over the wire, and the correct objective above is NOT evidence to the contrary."
fi

#--------------------------------------------------------------------------
# 5. THE ENGINE EVIDENCE. This is the assertion the lane exists for.
#
# pf_LogEngineSolve's native detail is
#     engine=<name>; role=<site>; ms=<n>; status=<s>
# so the engine and the CALL SITE are asserted together: a stamp that named
# highs at some other role would not satisfy this.
#--------------------------------------------------------------------------
for d in sub1 sub2; do
  highs_solves=$(countre "$WORKDIR/$d.err" 'engine=highs; role=price_subproblem_mip')
  symph_solves=$(countre "$WORKDIR/$d.err" 'engine=symphony; role=price_subproblem_mip')
  echo "      $d engine stamps: highs=$highs_solves symphony=$symph_solves"

  if [ "$highs_solves" -ge 1 ]; then
    ok "engine ($d): highs performed $highs_solves price-subproblem solve(s)"
  else
    bad "engine ($d): no 'engine=highs; role=price_subproblem_mip' stamp -- the binding named highs and something else solved"
  fi

  # The negative half. Without it a dispatch that ran BOTH engines and kept
  # whichever answer it liked would satisfy the positive check above.
  if [ "$symph_solves" -eq 0 ]; then
    ok "engine ($d): zero symphony solves -- the role default was not used"
  else
    bad "engine ($d): $symph_solves symphony solve(s) despite a highs binding"
  fi
done

#--------------------------------------------------------------------------
# 6. The price MASTER stayed dip: no engine stamp at a price-master role.
#
# The seam dispatches on priceSubproblem, resourceSubproblem and resourceMaster and
# NEVER at a price master -- AlpsDecompModel::solve() is a coordinator that
# selects its own IP solver internally, so there is no seam site there. If a
# price_master role ever appears in the stamp stream, that statement has
# stopped being true and this lane says so.
#--------------------------------------------------------------------------
master_stamps=$(countre "$WORKDIR/rmp.err" 'role=price_master')
if [ "$master_stamps" -eq 0 ]; then
  ok "dispatch: no engine stamp at a price-master role (dip is pinned there)"
else
  bad "dispatch: $master_stamps engine stamp(s) at a price-master role -- E2 must not dispatch there"
fi

#--------------------------------------------------------------------------
# 7. Nothing is rejected by a state machine.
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
  echo "ASSERT PASS  (pfe001) -- $PASS check(s)"
  exit 0
fi
echo "ASSERT FAIL  (pfe001) -- $PASS passed, $FAIL failed"
exit 1
