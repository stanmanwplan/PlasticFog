#!/usr/bin/env bash
#
# assert_generalized.sh <workdir>
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# The GENERALIZED-ONLY half of the pf002g lane's assertions. The shared half --
# objective, status, generate-vars, per-subproblem participation, batch-pricing
# overlap, path lengths -- is assert_scenario.sh's, called with scenario
# pf002g, so this script deliberately re-checks none of it.
#
# What is asserted here is the thing no other lane in this harness looks at:
# the results envelope the SUBMITTING APPLICATION actually received and wrote.
# The legacy lanes read rmp.out, which is blind to whether anything ever
# reached the app -- the same class of blind spot section 3b of
# assert_scenario.sh is written to close on the wire's far end.
#
# Callable standalone on any preserved workdir:
#
#   tests/e2e/assert_generalized.sh tests/e2e/.runs/20260811T201500Z-pf002g [pf001g|pf002g]
#
# Exit status: 0 all assertions passed, 1 at least one hard failure, 2 usage.

set -uo pipefail

WORKDIR="${1:-}"
SCENARIO="${2:-pf002g}"
if [ -z "$WORKDIR" ]; then
  echo "usage: assert_generalized.sh <workdir> [pf001g|pf002g]" >&2
  exit 2
fi

# The oracle is the example's own, not this script's invention: each definition's
# metadata.expectedObjective, 4.75 for examples/Pf_001.problem.json and 5.33 for
# examples/Pf_002.problem.json (which the runbook records too). Each matches its
# legacy oracle (pf001, pf002) because it is the same model solved by the same
# constellation; only the submission mechanism differs.
case "$SCENARIO" in
  pf001g) ORACLE_OBJ=4.75 ;;
  pf002g) ORACLE_OBJ=5.33 ;;
  *) echo "assert_generalized.sh: the scenario must be pf001g or pf002g" >&2; exit 2 ;;
esac
TOL=0.005

FAILURES=0
pass() { printf 'PASS  %s\n' "$*"; }
fail() { printf 'FAIL  %s\n' "$*"; FAILURES=$((FAILURES + 1)); }

#--------------------------------------------------------------------------
# 1. The app exited cleanly.
#
#    Exit 3 is "timed out waiting for results" (runbook section 5) and is the
#    exact signature the generalized path produced before the verb attachment
#    became role-aware: the RMP priced, the subproblem services had already
#    consumed a premature cmd_SOLVE and rejected the real prices, no column
#    ever came back, and the app waited out its budget.
#--------------------------------------------------------------------------
ACTUAL_EXIT=$(tr -d '[:space:]' < "$WORKDIR/app_exit_code" 2>/dev/null)
if [ -z "$ACTUAL_EXIT" ]; then
  fail "app exit: no exit code was recorded by the harness"
elif [ "$ACTUAL_EXIT" = "timeout" ]; then
  fail "app exit: the app never exited; it is still waiting, which is the pre-fix generalized-path signature"
elif [ "$ACTUAL_EXIT" = 0 ]; then
  pass "app exit: 0 (the submission completed and a final envelope was received)"
else
  fail "app exit: $ACTUAL_EXIT, expected 0 (3 = timed out waiting for results, 8 = services unavailable)"
fi

#--------------------------------------------------------------------------
# 2. No subproblem service rejected a command.
#
#    state.command_rejected with state=st_RUNNING_SOLVER is the fingerprint of
#    a subproblem that had already been told to solve before any price existed:
#    it parked in st_RUNNING_SOLVER and then refused the genuine
#    ev_reduced_costs_received. Zero is the assertion, on BOTH streams --
#    PF_LOG records go to stderr (pf_Error.h), while the services' own
#    narration goes to stdout, and a run must be clean on each.
#--------------------------------------------------------------------------
REJECTED_TOTAL=0
REJECTED_DETAIL=""
for out in "$WORKDIR"/sub*.out "$WORKDIR"/sub*.err; do
  [ -f "$out" ] || continue
  n=$(grep -acF -- 'state.command_rejected' "$out" 2>/dev/null)
  [ -n "$n" ] || n=0
  if [ "$n" -gt 0 ]; then
    REJECTED_TOTAL=$((REJECTED_TOTAL + n))
    REJECTED_DETAIL="$REJECTED_DETAIL $(basename "$out")=$n"
  fi
done
if [ "$REJECTED_TOTAL" -eq 0 ]; then
  pass "command rejections: 0 state.command_rejected records across every subproblem stream"
else
  fail "command rejections: $REJECTED_TOTAL state.command_rejected record(s) --$REJECTED_DETAIL"
fi

#--------------------------------------------------------------------------
# 3. The results document the app wrote.
#
#    Parsed with python3 rather than grepped: "the envelope parses" is one of
#    the assertions, and a regex over JSON cannot make that claim. jq is not
#    installed on this machine; python3 is, and it is already a build
#    dependency of this tree.
#--------------------------------------------------------------------------
RESULTS_JSON="$WORKDIR/app/results.json"
if [ ! -f "$RESULTS_JSON" ]; then
  fail "results document: $RESULTS_JSON was never written"
else
  pass "results document: present at app/results.json"
  DOC_REPORT=$(python3 - "$RESULTS_JSON" "$ORACLE_OBJ" "$TOL" <<'PY'
import json, sys

path, oracle, tol = sys.argv[1], float(sys.argv[2]), float(sys.argv[3])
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

version = doc.get("schemaVersion")
if version == "pf.results_document.v1":
    ok("results document: schemaVersion is pf.results_document.v1")
else:
    bad("results document: schemaVersion is %r, expected pf.results_document.v1" % version)

if doc.get("final") is True:
    ok("results document: final = true (this is the terminal envelope, not interim progress)")
else:
    bad("results document: final = %r, expected true" % doc.get("final"))

overall = doc.get("overall")
if not isinstance(overall, dict):
    bad("envelope: no 'overall' object -- the app never received a final envelope")
    sys.exit(1 if failures else 0)

status = overall.get("status")
if status == "optimal":
    ok("envelope status: optimal")
else:
    bad("envelope status: %r, expected 'optimal'" % status)

value = overall.get("objectiveValue")
if isinstance(value, (int, float)) and abs(float(value) - oracle) <= tol:
    ok("envelope objective: %.6g (oracle %.6g +/-%.3f)" % (float(value), oracle, tol))
else:
    bad("envelope objective: %r, expected %.6g +/-%.3f" % (value, oracle, tol))

# provenance.pricing is the one-line question "did every block get its column
# from its own subproblem service?" -- "mixed" means at least one block is
# priced by the master's local fallback and the answer, however plausible, is
# not a distributed reproduction.
provenance = overall.get("provenance") or {}
pricing = provenance.get("pricing")
if pricing == "distributed":
    ok("envelope provenance: pricing = distributed")
else:
    bad("envelope provenance: pricing = %r, expected 'distributed'" % pricing)

# substitutedBlocks is nested INSIDE provenance on the wire
# (pf_ResultsEnvelope::toJson() in pf_Results_Types.cpp), not at the envelope's
# top level.
substituted = provenance.get("substitutedBlocks")
if isinstance(substituted, list) and not substituted:
    ok("envelope provenance: substitutedBlocks is empty")
else:
    bad("envelope provenance: substitutedBlocks = %r, expected []" % substituted)

degraded = overall.get("degradedBlocks")
if isinstance(degraded, list) and not degraded:
    ok("envelope degradation: degradedBlocks is empty")
else:
    bad("envelope degradation: degradedBlocks = %r, expected []" % degraded)

errors = overall.get("serviceErrors")
if not errors:
    ok("envelope degradation: no serviceErrors")
else:
    bad("envelope degradation: serviceErrors = %r, expected none" % errors)

correlation = doc.get("correlationId") or ""
if correlation and overall.get("correlationId") == correlation:
    ok("envelope correlation: document and envelope agree (%s)" % correlation)
else:
    bad("envelope correlation: document %r vs envelope %r" % (correlation, overall.get("correlationId")))

sys.exit(1 if failures else 0)
PY
)
  DOC_RC=$?
  printf '%s\n' "$DOC_REPORT"
  if [ "$DOC_RC" != 0 ]; then
    # The python half prints its own per-assertion lines; count them once here
    # so this script's single summary line stays authoritative.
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

echo "----"
if [ "$FAILURES" -eq 0 ]; then
  echo "ASSERT PASS  (pf002g, generalized envelope)"
  exit 0
fi
echo "ASSERT FAIL  (pf002g, generalized envelope): $FAILURES hard assertion(s) failed"
exit 1
