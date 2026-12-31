#!/usr/bin/env bash
#
# assert_document.sh <workdir> [<oracle>]
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# The DOCUMENT LANE's assertions.
#
# WHAT IT CAN AND CANNOT ASSERT, AND WHY THAT IS THE POINT.
#
# Every other assert in this directory knows its instance: assert_generalized.sh
# hardcodes ORACLE_OBJ=5.33, assert_inline.sh hardcodes ORACLE=8.0. They can
# therefore check the number without being told it. This one is handed an
# ARBITRARY document, so the oracle is a PARAMETER and the run is a
# MEASUREMENT -- which is exactly what corpus.md s4 says the ten goldens lack:
#
#   "An oracle in this corpus is a claim about arithmetic, checkable by a reader
#    against the enumeration beside it, and it is not a claim that the runtime
#    reproduces it."
#
# So the checks split in two:
#
#   (a) the INSTANCE-INDEPENDENT ones, which hold of any correct run of any
#       document and are asserted unconditionally: the app exited 0, an envelope
#       exists, the status is optimal, the pricing is distributed, no state
#       machine rejected a command, no compile is handed an empty entry name;
#
#   (b) the PARTICIPATION invariant, which is asserted as EQUALITY over the
#       directories the LANE created rather than against a pinned count. That is
#       assert_pfe001.sh's and assert_inline.sh's own reasoning: "pinning a
#       measured round count would pin a property of DIP's convergence rather
#       than of the decomposition", and the objective alone proves nothing
#       because DIP prices an unanswered block locally with its internal CBC
#       fallback.
#
# THE ORACLE IS NOT A CHECK HERE. When one is given, the comparison is printed
# by the lane as `oracle=<v> agree=<yes|no>` and the LANE decides the verdict.
# A disagreement is a QUESTION for the review, not this script's to adjudicate:
# which side is wrong -- the hand enumeration or the runtime -- is a judgement,
# and an assert that failed on it would invite editing the golden to go green.
#
# Callable standalone on any preserved workdir:
#
#   tests/e2e/assert_document.sh tests/e2e/.runs/20260817T201500Z-doc 11.0
#
# Exit status: 0 all assertions passed, 1 at least one hard failure, 2 usage.

set -uo pipefail

WORKDIR="${1:-}"
ORACLE="${2:-}"

if [ -z "$WORKDIR" ] || [ ! -d "$WORKDIR" ]; then
  echo "usage: assert_document.sh <workdir> [<oracle>]" >&2
  exit 2
fi

# RELATIVE, |run - oracle| <= max(1e-6 * |oracle|, 1e-9) --
# the rule run_document.sh and tests/tools/bhs/run_config.sh apply.
TOLERANCE="1e-6 relative, 1e-9 floor"
MIN_ROUNDS=1

# THE PARTICIPATION MARK IS PARADIGM-DEPENDENT, and this lane meets both
# paradigms, so it cannot use one mark the way a single-shape assert can.
#
#   a PRICE child answers with a pf_SubprobSolution -- assert_inline.sh and
#   assert_pfe001.sh count $PF_MARK_SUBPROB_PUBLISH_BEGIN;
#   a RESOURCE child answers with a CUT -- assert_resource.sh counts
#   "PF_CUT_SENT:" per child (assert_resource.sh's PF_CUT_SENT count).
#
# Counting the price mark on a Benders child reports zero participation for a
# child that answered twice, which is a false CLAIM about the document. The
# role each leaf plays is in derived.txt, so the mark is chosen per leaf.
#
# marks.sh is constants only and proof_word.sh reads the document's proof word -- this script takes a workdir and sources nothing
# else.
. "$(dirname "${BASH_SOURCE[0]}")/marks.sh"
PRICE_MARK="$PF_MARK_SUBPROB_PUBLISH_BEGIN"
RESOURCE_MARK="PF_CUT_SENT:"

PASS=0
FAIL=0
ok()  { echo "PASS  $*"; PASS=$((PASS + 1)); }
bad() { echo "FAIL  $*"; FAIL=$((FAIL + 1)); }
note() { echo "INFO  $*"; }

RESULTS="$WORKDIR/app/results.json"
APP_EXIT="$(cat "$WORKDIR/app_exit_code" 2>/dev/null)"
DERIVED="$WORKDIR/derived.txt"

count() { pf_c=$(grep -acF -- "$2" "$1" 2>/dev/null); [ -n "$pf_c" ] || pf_c=0; printf '%s' "$pf_c"; }
# A REFUSAL BY A MACHINE HOLDING A PROBLEM: a state.command_rejected record a state machine wrote (its detail names the
# machine) outside st_NONE. A machine in st_NONE holds no problem: what it refuses there is a replay to a service that has
# just started, or a command after a setup the run's own refusal ended. A record under the code that names no machine (a
# master's abort escalation) is no machine's refusal.
live_refusals() { pf_l=$(grep -aF 'state.command_rejected' "$1" 2>/dev/null | grep -aF 'machine=' | grep -avF 'state=st_NONE' | grep -c ''); printf '%s' "${pf_l:-0}"; }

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

echo "---- document lane ----"

#--------------------------------------------------------------------------
# 1. The run completed and produced an envelope.
#
# Exit 3 is "timed out waiting for results" (runbook section 5) and is the
# signature of a campaign that priced but never reached the application.
#--------------------------------------------------------------------------
if [ "$APP_EXIT" = "0" ]; then
  ok "app exit: 0"
else
  bad "app exit: '$APP_EXIT' (expected 0; 3 is 'timed out waiting for results')"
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
# 1b. THE PROOF WORD (proof_word.sh: the document's top-level proofStatus).
#     An optimum is claimed with a word, and where the lane expects an optimum
#     the document carries the word the lane expects -- `proven`, unless the lane
#     names another (the runner's --expect-proof, PF_E2E_EXPECT_PROOF here). A
#     weaker word, another word or none fails the run. The runner's expect modes
#     set this check aside where they expect no optimum.
#--------------------------------------------------------------------------
. "$(dirname "${BASH_SOURCE[0]}")/proof_word.sh"
expected_word="${PF_E2E_EXPECT_PROOF:-proven}"
word="$(document_proof_word "$RESULTS")"
if [ -n "$word" ] && [ "$word" = "$expected_word" ]; then
  ok "proof word: $word"
else
  bad "proof word: '${word:-<none>}' (expected $expected_word)"
fi

#--------------------------------------------------------------------------
# 2. The objective, REPORTED. The oracle comparison is the lane's verdict, not
#    this script's -- see the header.
#--------------------------------------------------------------------------
objective="$(jsonval "$RESULTS" objectiveValue)"
if python3 - "$RESULTS" <<'PYOBJ' 2>/dev/null
import json as pf_json
import math as pf_math
import sys as pf_sys
try:
    with open(pf_sys.argv[1]) as pf_handle:
        pf_value = pf_json.load(pf_handle)["overall"]["objectiveValue"]
    pf_valid = type(pf_value) in (int, float) and pf_math.isfinite(pf_value) and abs(pf_value) < 1.0e30
except Exception:
    pf_valid = False
pf_sys.exit(0 if pf_valid else 1)
PYOBJ
then
  ok "envelope objective: $objective (measured)"
else
  bad "envelope objective: '${objective:-<absent>}' is not a numeric value in hand in the envelope"
fi

# STATUS FIRST -- the ONE rule run_document.sh prints as
# oracle=/monolith= and tests/tools/bhs/run_config.sh records: a run `optimal`
# compares the numbers; `infeasible`/`unbounded` agrees iff the oracle is that
# word; any other status is UNPROVEN, never agreement, whatever the number --
# the lane's `oracle=<v> agree=unproven`.
if [ -n "$ORACLE" ] && { [ -n "$objective" ] || [ -n "$status" ]; }; then
  verdict="$(python3 - "${status:-none}" "${objective:-none}" "$ORACLE" <<'PYEOF' 2>/dev/null || echo no
import sys
status, run, oracle = sys.argv[1:4]
if status not in ("optimal", "infeasible", "unbounded") or oracle == "unknown":
    print("unproven")
elif status != "optimal":
    print("yes" if oracle == status else "no")
else:
    try:
        print("yes" if abs(float(run) - float(oracle))
                       <= max(1e-6 * abs(float(oracle)), 1e-9) else "no")
    except ValueError:
        print("no")
PYEOF
)"
  measured="$objective"; how="$TOLERANCE"
  if [ "$status" = infeasible ] || [ "$status" = unbounded ]; then
    measured="$status"; how="by status"
  fi
  case "$verdict" in
    yes) note "oracle: measured $measured agrees with the hand oracle $ORACLE ($how)" ;;
    unproven) note "oracle: the run's status '$status' proves nothing, so measured $objective is UNPROVEN against the hand oracle $ORACLE -- an incumbent at a limit is not an answer, however close" ;;
    *) note "oracle: measured $measured DISAGREES with the hand oracle $ORACLE ($how) -- this is a FINDING for the review, and which side is wrong is the review's to decide" ;;
  esac
fi

#--------------------------------------------------------------------------
# 3. Provenance: the pricing is DISTRIBUTED.
#--------------------------------------------------------------------------
pricing="$(jsonval "$RESULTS" provenance.pricing)"
# the root's own role, from the derivation record: SERVICE=<dir> <id> <node> <role> ...
root_role="$(awk -v root="$(sed -n 's/^ROOT_NODE=//p' "$DERIVED" 2>/dev/null)" '$1 ~ /^SERVICE=/ && $3 == root && $4 ~ /Master$/ {print $4; exit}' "$DERIVED" 2>/dev/null)"
if [ "$pricing" = "distributed" ]; then
  ok "envelope provenance: pricing = distributed"
elif [ -z "$pricing" ] && [ "$root_role" = "resourceMaster" ]; then
  note "envelope provenance: no pricing field (a resource-directed root reports none)"
elif [ -z "$pricing" ]; then
  bad "envelope provenance: no pricing field, and the root is a ${root_role:-<unknown role>}, not a resource-directed root (expected distributed)"
else
  bad "envelope provenance: pricing = '$pricing' (expected distributed)"
fi

#--------------------------------------------------------------------------
# 4. Participation as EQUALITY -- the participation guard, over the LEAF directories the
#    lane derived from the document rather than over a hardcoded list.
#
# Leaves under the SAME master must answer equally. Leaves under DIFFERENT
# masters need not: a mid runs its own campaign at its own cadence, so equality
# is asserted per master group. The groups come from derived.txt, which the lane
# wrote from the document.
#--------------------------------------------------------------------------
if [ -f "$DERIVED" ]; then
  ok "derivation record: present at derived.txt"

  leafrows="$(/usr/bin/grep '^SERVICE=sub' "$DERIVED")"
  if [ -z "$leafrows" ]; then
    note "participation: the document declares no leaf subproblem service -- nothing to compare"
  else
    total=0
    minc=""
    maxc=""
    detail=""
    while IFS=$'\t' read -r head sid nodeId role modelRef lvl; do
      d="${head#SERVICE=}"
      [ -n "$d" ] || continue
      case "$role" in
        resourceSubproblem) mark="$RESOURCE_MARK" ;;
        *)                  mark="$PRICE_MARK" ;;
      esac
      n=$(count "$WORKDIR/$d.out" "$mark")
      detail="$detail $d($role)=$n"
      total=$((total + n))
      [ -z "$minc" ] && minc=$n
      [ -z "$maxc" ] && maxc=$n
      [ "$n" -lt "$minc" ] && minc=$n
      [ "$n" -gt "$maxc" ] && maxc=$n
    done <<EOFROWS
$leafrows
EOFROWS
    note "participation:$detail"
    if [ "$minc" -ge "$MIN_ROUNDS" ]; then
      ok "participation: every leaf answered over the wire at least $MIN_ROUNDS time(s) (min $minc, max $maxc)"
    else
      bad "participation: a leaf answered $minc time(s). A PRICE leaf that never answered means the master priced its block with DIP's local CBC fallback, and a correct objective above is NOT evidence to the contrary (finding F25); a RESOURCE leaf that never answered means the master installed no cut from it."
    fi
  fi
else
  bad "derivation record: missing at derived.txt"
fi

#--------------------------------------------------------------------------
# 5. The compile is named. An empty entry name is the exact failure the
#    inline default prevents, and its diagnostic is unmistakable, so asserting
#    its ABSENCE keeps the regression pinned for every inline document this lane
#    is ever pointed at.
#--------------------------------------------------------------------------
empty_name=0
for f in "$WORKDIR"/rmp*.out "$WORKDIR"/rmp*.err "$WORKDIR"/ovr.out "$WORKDIR"/ovr.err; do
  [ -f "$f" ] || continue
  n=$(count "$f" "entryFileName rejected")
  empty_name=$((empty_name + n))
done
if [ "$empty_name" -eq 0 ]; then
  ok "naming: zero 'entryFileName rejected' diagnostics -- every compile unit carried a name"
else
  bad "naming: $empty_name 'entryFileName rejected' diagnostic(s) -- a model reached the compiler unnamed"
fi

#--------------------------------------------------------------------------
# 6. Nothing is rejected by a state machine, on any stream the lane created.
#--------------------------------------------------------------------------
rejected=0
live=0
for f in "$WORKDIR"/rmp*.out "$WORKDIR"/rmp*.err "$WORKDIR"/sub*.out "$WORKDIR"/sub*.err "$WORKDIR"/ovr.out "$WORKDIR"/ovr.err; do
  [ -f "$f" ] || continue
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

#--------------------------------------------------------------------------
# 7. No compile failed inside a live service. The reviewer checks this before a
#    run; asserting it again from the RUN's own streams is how the lane proves
#    the reviewer's verdict and the runtime's agree.
#--------------------------------------------------------------------------
compile_failed=0
for f in "$WORKDIR"/rmp*.err "$WORKDIR"/sub*.err; do
  [ -f "$f" ] || continue
  n=$(count "$f" "ExternalProcessFailed")
  compile_failed=$((compile_failed + n))
done
if [ "$compile_failed" -eq 0 ]; then
  ok "compiles: zero ExternalProcessFailed records -- every staged unit compiled inside its service"
else
  bad "compiles: $compile_failed ExternalProcessFailed record(s) -- a unit the reviewer accepted failed inside a live service"
fi

echo "----"
if [ "$FAIL" -eq 0 ]; then
  echo "ASSERT PASS  (document) -- $PASS check(s)"
  exit 0
fi
echo "ASSERT FAIL  (document) -- $PASS passed, $FAIL failed"
exit 1
