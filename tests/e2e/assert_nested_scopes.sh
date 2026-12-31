#!/usr/bin/env bash
#
# assert_nested_scopes.sh <workdir>
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# The assertions for the RETURN-SCOPES lane pf003m-scopes, run by
# `tests/e2e/run_nested.sh --scopes-lane`. Kept out of the harness so a
# preserved workdir can be re-asserted without a 9-process constellation:
#
#   tests/e2e/assert_nested_scopes.sh tests/e2e/.runs/<UTC>-pf003m
#
# WHY THIS LANE IS A DIFFERENT DEFINITION AND NOT A DIFFERENT CODE PATH.
#
# tests/fixtures/pf003m/Pf_003_scopes.problem.json is Pf_003.problem.json with
# exactly one field changed -- execution.results.returnScopes names the mid
# line_m as well as "overall" -- plus a distinct problem id and description.
# Same models, same topology, same placements, same data, same oracle. So the
# ONLY thing this lane can observe that the plain nested lane cannot is the
# consequence of per-master results return, which is what makes the comparison
# between the two lanes evidence rather than coincidence.
#
# THE THREE CLAIMS, AND WHY EACH NEEDS ITS OWN CHECK.
#
#   1. The MID PUBLISHED. run_nested.sh's plain lane asserts the mid publishes
#      NOTHING when no scope names it, which is the negative control this lane
#      is the positive of. Without asserting the publish at the mid's own
#      stream, an empty nodeResults could not be told apart from an envelope
#      that is published and lost.
#
#   2. It published UNDER ITS OWN SCOPE. An envelope from the mid carrying
#      scope "overall" would be collected as the campaign's answer and would
#      race the root's real one -- reporting a subtree's objective as the whole
#      problem's. So the scope string is asserted verbatim, not merely the
#      presence of a second envelope.
#
#   3. The OVERALL ANSWER DID NOT MOVE. Per-master return must be additive:
#      5.0 is still the oracle, the root still published exactly one envelope,
#      and provenance.pricing is still "distributed". A lane that grew a
#      nodeResults array while the objective drifted would have proved the
#      wrong thing.
#
# Exit status: 0 all assertions passed, 1 at least one hard failure, 2 usage.

set -uo pipefail

WORKDIR="${1:-}"
if [ -z "$WORKDIR" ]; then
  echo "usage: assert_nested_scopes.sh <workdir>" >&2
  exit 2
fi

# The oracle is the plain lane's oracle, unchanged and deliberately so: naming
# a second return scope must not change what the problem is.
ORACLE_OBJ=5.0
ORACLE_TOL=0.005

# The mid's logical node id, from the fixture. The envelope scope the mid must
# publish under is the results-scope spelling of it (pf_Results_Types.h).
MID_NODE_ID="line_m"
MID_SCOPE="node:${MID_NODE_ID}"

FAILURES=0
pass() { printf 'PASS  %s\n' "$*"; }
fail() { printf 'FAIL  %s\n' "$*"; FAILURES=$((FAILURES + 1)); }

count_in() {
  local have
  have=$(grep -acF -- "$2" "$1" 2>/dev/null)
  [ -n "$have" ] || have=0
  printf '%s' "$have"
}

#--------------------------------------------------------------------------
# 1. The app exited cleanly.
#--------------------------------------------------------------------------
ACTUAL_EXIT=$(tr -d '[:space:]' < "$WORKDIR/app_exit_code" 2>/dev/null)
if [ -z "$ACTUAL_EXIT" ]; then
  fail "app exit: no exit code was recorded by the harness"
elif [ "$ACTUAL_EXIT" = "timeout" ]; then
  fail "app exit: the app never exited; it is still waiting for an envelope"
elif [ "$ACTUAL_EXIT" = 0 ]; then
  pass "app exit: 0 (the scoped nested submission completed)"
else
  fail "app exit: $ACTUAL_EXIT, expected 0"
fi

#--------------------------------------------------------------------------
# 2. No service rejected a command, on any stream.
#--------------------------------------------------------------------------
REJECTED_TOTAL=0
for stream in "$WORKDIR"/*.err "$WORKDIR"/*.out; do
  [ -f "$stream" ] || continue
  n=$(count_in "$stream" 'state.command_rejected')
  REJECTED_TOTAL=$((REJECTED_TOTAL + n))
done
if [ "$REJECTED_TOTAL" -eq 0 ]; then
  pass "command rejections: 0 state.command_rejected records across every stream"
else
  fail "command rejections: $REJECTED_TOTAL state.command_rejected record(s)"
fi

#--------------------------------------------------------------------------
# 3. THE POSITIVE CONTROL: the mid published at least one envelope.
#
#    The plain lane asserts this count is ZERO. One field changed in the
#    definition; this count changing with it is the claim.
#
#    "At least one" and not "exactly one" is deliberate and is a statement
#    about what a mid IS. A mid completes an inner campaign on every pricing
#    round of its parent, and each completion reaches the publish path, so the
#    count is a function of how many rounds the root took -- a scheduling fact,
#    not a contract. What IS a contract is that the application ends up with
#    ONE entry for the node, which section 5 asserts against the document.
#--------------------------------------------------------------------------
if [ ! -f "$WORKDIR/rmp2.out" ]; then
  fail "mid envelope: rmp2.out not found"
else
  MID_ENVELOPES=$(count_in "$WORKDIR/rmp2.out" "Published OVERALL_RESULTS")
  if [ "$MID_ENVELOPES" -ge 1 ]; then
    pass "mid envelope: the mid published OVERALL_RESULTS (returnScopes names $MID_NODE_ID)"
  else
    fail "mid envelope: the mid published 0 envelopes; returnScopes names $MID_NODE_ID, so it must publish"
  fi
fi

#--------------------------------------------------------------------------
# 4. The root still published exactly one.
#
#    Per-master return adds a publisher; it must not add a second ROOT answer.
#--------------------------------------------------------------------------
if [ ! -f "$WORKDIR/rmp.out" ]; then
  fail "root envelope: rmp.out not found"
else
  ROOT_ENVELOPES=$(count_in "$WORKDIR/rmp.out" "Published OVERALL_RESULTS")
  if [ "$ROOT_ENVELOPES" -eq 1 ]; then
    pass "root envelope: the root published exactly 1 OVERALL_RESULTS"
  else
    fail "root envelope: the root published $ROOT_ENVELOPES envelope(s), expected 1"
  fi
fi

#--------------------------------------------------------------------------
# 5. The results document: nodeResults carries the mid, and overall is intact.
#--------------------------------------------------------------------------
RESULTS_JSON="$WORKDIR/app/results.json"
if [ ! -f "$RESULTS_JSON" ]; then
  fail "results document: $RESULTS_JSON was never written"
else
  pass "results document: present at app/results.json"
  DOC_REPORT=$(python3 - "$RESULTS_JSON" "$ORACLE_OBJ" "$ORACLE_TOL" \
                          "$MID_NODE_ID" "$MID_SCOPE" <<'PY'
import json, sys

path, oracle, tol = sys.argv[1], float(sys.argv[2]), float(sys.argv[3])
mid_node, mid_scope = sys.argv[4], sys.argv[5]
failures = 0

def ok(msg):
    print("PASS  " + msg)

def bad(msg):
    global failures
    failures += 1
    print("FAIL  " + msg)

try:
    with open(path, "r") as handle:
        doc = json.load(handle)
except Exception as exc:                      # noqa: BLE001 - reported, not raised
    print("FAIL  results document: does not parse as JSON (%s)" % exc)
    sys.exit(1)

ok("results document: parses as JSON")

if doc.get("schemaVersion") == "pf.results_document.v1":
    ok("results document: schemaVersion is pf.results_document.v1 (per-master return is additive)")
else:
    bad("results document: schemaVersion = %r" % doc.get("schemaVersion"))

# --- the overall answer is untouched -------------------------------------
overall = doc.get("overall")
if not isinstance(overall, dict):
    bad("envelope: no 'overall' object -- the app never received a final envelope")
    sys.exit(1)

if overall.get("status") == "optimal":
    ok("overall status: optimal")
else:
    bad("overall status: %r, expected 'optimal'" % overall.get("status"))

value = overall.get("objectiveValue")
if isinstance(value, (int, float)) and abs(float(value) - oracle) <= tol:
    ok("overall objective: %.6g (oracle %.6g +/-%.3f, unchanged by naming a second scope)"
       % (float(value), oracle, tol))
else:
    bad("overall objective: %r, expected %.6g +/-%.3f" % (value, oracle, tol))

if overall.get("scope") == "overall":
    ok("overall scope: 'overall' (the root still answers as the whole problem)")
else:
    bad("overall scope: %r, expected 'overall'" % overall.get("scope"))

pricing = (overall.get("provenance") or {}).get("pricing")
if pricing == "distributed":
    ok("overall provenance: pricing = distributed")
else:
    bad("overall provenance: pricing = %r, expected 'distributed'" % pricing)

# --- the mid's own envelope arrived --------------------------------------
nodes = doc.get("nodeResults")
if not isinstance(nodes, list):
    bad("nodeResults: absent or not an array -- the mid's envelope never reached the document")
    sys.exit(1)

ok("nodeResults: present as an array")

if len(nodes) == 1:
    ok("nodeResults: exactly 1 entry (one per named non-root scope, however many rounds the mid ran)")
else:
    bad("nodeResults: %d entries, expected 1" % len(nodes))

entry = nodes[0] if nodes else {}

if entry.get("nodePath") == mid_node:
    ok("nodeResults[0].nodePath: %s" % mid_node)
else:
    bad("nodeResults[0].nodePath: %r, expected %r" % (entry.get("nodePath"), mid_node))

if entry.get("scope") == mid_scope:
    ok("nodeResults[0].scope: %s (the mid spoke under its OWN scope, not 'overall')" % mid_scope)
else:
    bad("nodeResults[0].scope: %r, expected %r" % (entry.get("scope"), mid_scope))

mid_env = entry.get("envelope")
if not isinstance(mid_env, dict):
    bad("nodeResults[0].envelope: absent or not an object")
    sys.exit(1)

if mid_env.get("scope") == mid_scope:
    ok("nodeResults[0].envelope.scope: %s (agrees with the entry's own scope)" % mid_scope)
else:
    bad("nodeResults[0].envelope.scope: %r, expected %r" % (mid_env.get("scope"), mid_scope))

if mid_env.get("final") is True:
    ok("nodeResults[0].envelope.final: true")
else:
    bad("nodeResults[0].envelope.final: %r, expected true" % mid_env.get("final"))

# --- the mid's own per-node provenance -----------------------------------
#
# The mid is the only process that can state its own DOWNWARD paradigm -- the
# parent neither knows nor cares, which is the composition invariant -- so this
# entry is where that fact has to live.
per_node = (mid_env.get("provenance") or {}).get("perNode")
if not isinstance(per_node, list) or not per_node:
    bad("nodeResults[0].envelope.provenance.perNode: absent or empty; a mid must state its own entry")
else:
    ok("nodeResults[0].envelope.provenance.perNode: present with %d entry/entries" % len(per_node))
    self_entry = per_node[0]
    if self_entry.get("paradigm") == "price_directed":
        ok("mid perNode[0].paradigm: price_directed (pf003m's mid drives price-directed children)")
    else:
        bad("mid perNode[0].paradigm: %r, expected 'price_directed'"
            % self_entry.get("paradigm"))
    if self_entry.get("innerTruncated") is False:
        ok("mid perNode[0].innerTruncated: false (innerSolvePolicy is 'converged')")
    else:
        bad("mid perNode[0].innerTruncated: %r, expected false" % self_entry.get("innerTruncated"))
    if self_entry.get("substitutedBlocks") == []:
        ok("mid perNode[0].substitutedBlocks: [] (nothing failed under the mid)")
    else:
        bad("mid perNode[0].substitutedBlocks: %r, expected []"
            % self_entry.get("substitutedBlocks"))

# --- the root's own document must NOT have grown a perNode array ---------
#
# Nothing failed anywhere, so the root observed no intermediate node, and a
# flat-clean root writes no array at all. Asserting the ABSENCE here is what
# keeps "absent means not observed" from quietly becoming "absent means clean":
# if the root started emitting a self-entry, this would catch it.
if "perNode" not in (overall.get("provenance") or {}):
    ok("overall provenance: no perNode array (the root observed no intermediate node)")
else:
    bad("overall provenance: perNode = %r, expected absent on a clean run"
        % (overall.get("provenance") or {}).get("perNode"))

sys.exit(1 if failures else 0)
PY
)
  DOC_RC=$?
  printf '%s\n' "$DOC_REPORT"
  if [ "$DOC_RC" != 0 ]; then
    n=$(printf '%s\n' "$DOC_REPORT" | grep -c '^FAIL')
    # A checker that ended without naming a failure ended on an exception, not on a verdict: that is one
    # failure, said here.
    if [ "${n:-0}" -lt 1 ]; then
      n=1
      echo "FAIL  results document: the checker ended with status $DOC_RC and named no failure"
    fi
    FAILURES=$((FAILURES + n))
  fi
fi

#--------------------------------------------------------------------------
# Verdict
#--------------------------------------------------------------------------
if [ "$FAILURES" -eq 0 ]; then
  echo "ASSERT PASS  (pf003m-scopes)"
  exit 0
fi
echo "ASSERT FAIL  (pf003m-scopes): $FAILURES hard assertion(s) failed"
exit 1
