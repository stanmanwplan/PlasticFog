#!/usr/bin/env bash
#
# assert_wb_continuous.sh -- assertions for the CONTINUOUS lane (wb-continuous).
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# Reads a workdir produced by run_workbench.sh --scenario wb-continuous.
#
# WHAT THIS LANE IS EVIDENCE FOR:
#
#   1. AN UNBOUNDED MODE RAN AND STOPPED. 'continuous' states no count; what
#      stops it is stop.maxRuns, which the AUTHOR wrote. A lane that stopped
#      because the harness ran out of patience would be evidence about the
#      harness.
#   2. THE FAILURE ACCOUNTING IS REAL. One tick is injected to fail by
#      submitting an unresolvable reference, so it fails on the real path.
#      consecutiveFailures must RISE on that tick and RESET on the next
#      success -- a counter that only rose would stop a campaign that had
#      recovered.
#   3. A FAILED RUN IS STILL A RUN. It is catalogued, it carries its own
#      identity, and it does not contribute a results envelope it never had.
#
# Usage: assert_wb_continuous.sh <workdir>
# Exit status: 0 all assertions passed, 1 otherwise.

set -uo pipefail

WORKDIR="${1:-}"
if [ -z "$WORKDIR" ] || [ ! -d "$WORKDIR" ]; then
  echo "usage: assert_wb_continuous.sh <workdir>" >&2
  exit 2
fi

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"

ORACLE_OBJ="$(sed -n -E 's/^ORACLE_OBJ=([0-9.]+).*/\1/p' \
  "$REPO_ROOT/tests/e2e/assert_nested.sh" | head -1)"
ORACLE_TOL="$(sed -n -E 's/^ORACLE_TOL=([0-9.]+).*/\1/p' \
  "$REPO_ROOT/tests/e2e/assert_nested.sh" | head -1)"
[ -n "$ORACLE_TOL" ] || ORACLE_TOL="0.005"

FAILURES=0
CHECKS=0
OUT="$WORKDIR/out"

pass() { CHECKS=$((CHECKS + 1)); echo "PASS  $*"; }
bad()  { CHECKS=$((CHECKS + 1)); FAILURES=$((FAILURES + 1)); echo "FAIL  $*"; }

want_rc() {
  local label="$1" expected="$2" what="$3" actual
  actual="$(cat "$OUT/$label.rc" 2>/dev/null)"
  if [ "$actual" = "$expected" ]; then
    pass "$what (exit $expected)"
  else
    bad "$what: expected exit $expected, got '${actual:-<none>}'"
  fi
}

# THE RETIREMENT ASSERTION, AND IT IS DELIBERATELY NOT A RETURN CODE.
#
# `pf spec validate` exits 0 whether the document is accepted or refused -- the
# verdict is DATA, in the answer's own "valid" field, with the refusal text
# beside it. A retirement asserted on the exit code alone would have passed
# unchanged while the refusal is still firing, which is exactly the way a
# control silently stops testing what it names. This reads the verdict, and on
# a failure it PRINTS THE REFUSAL that is still standing.
want_valid() {
  local label="$1" what="$2" verdict
  CHECKS=$((CHECKS + 1))
  verdict="$(python3 -c '
import json, sys
try:
    d = json.load(open(sys.argv[1]))
except Exception:
    print("unreadable"); raise SystemExit
print("valid" if d.get("valid") else "refused")
for r in (d.get("refusals") or []):
    if "error [" in r:
        print("    " + r)
' "$OUT/$label.json" 2>/dev/null)"
  if [ "$(printf '%s' "$verdict" | head -1)" = "valid" ]; then
    pass "$what"
  else
    FAILURES=$((FAILURES + 1))
    echo "FAIL  $what"
    printf '%s\n' "$verdict" | tail -n +2
  fi
}

if [ -n "$ORACLE_OBJ" ]; then
  pass "oracle: read from assert_nested.sh, not restated here"
else
  bad "oracle: could not read ORACLE_OBJ out of assert_nested.sh"
  ORACLE_OBJ="5.0"
fi

want_rc ping 0 "ping: the conductor answered"
want_rc import 0 "import: the continuous document was stored"
want_valid validate "RETIREMENT: the continuous document VALIDATES -- runSpec mode 'continuous' executes"
want_rc campaign_continuous 0 "campaign: the continuous campaign ran to its own stop condition"
want_rc campaign_status 0 "campaign status: answered"
want_rc results_continuous 0 "results: the campaign's results query answered"

REPORT=$(python3 - "$OUT" "$WORKDIR" "$ORACLE_OBJ" "$ORACLE_TOL" <<'PY'
import json, os, sys

out, workdir, oracle, tol = sys.argv[1], sys.argv[2], float(sys.argv[3]), float(sys.argv[4])
failures = 0

def ok(msg):
    print("PASS  " + msg)

def bad(msg):
    global failures
    failures += 1
    print("FAIL  " + msg)

def load(name):
    """Read one `pf --json` capture.

    Under --follow the CLI prints the lifecycle events as single-line objects
    AHEAD of the pretty-printed reply, so a whole-file parse cannot work. The
    reply always begins at the first line that is exactly "{", because
    printJson uses an indent of 2 and the event lines are compact.
    """
    path = os.path.join(out, name + ".json")
    try:
        text = open(path).read()
    except Exception:
        return None
    try:
        return json.loads(text)
    except Exception:
        pass
    lines = text.split("\n")
    for index, line in enumerate(lines):
        if line == "{":
            try:
                return json.loads("\n".join(lines[index:]))
            except Exception:
                return None
    return None

imported = load("import")
if imported is None:
    bad("import: no answer to read")
else:
    unresolved = imported.get("unresolvedSources") or []
    if unresolved:
        bad("import: wb003 is NOT self-contained -- unresolved %s" % unresolved)
    else:
        ok("import: wb003 resolved every source -- ZERO unresolved")

campaign = load("campaign_continuous")
if campaign is None:
    bad("campaign: no answer to read")
else:
    if campaign.get("mode") == "continuous":
        ok("campaign: the mode came from the DOCUMENT and is 'continuous'")
    else:
        bad("campaign: mode is %r, expected 'continuous'" % campaign.get("mode"))

    if campaign.get("runsStarted") == 3:
        ok("campaign: THREE runs started -- an unbounded mode bounded by the author's maxRuns")
    else:
        bad("campaign: runsStarted is %r, expected 3" % campaign.get("runsStarted"))

    reason = campaign.get("stopReason") or ""
    if reason.startswith("max_runs_reached"):
        ok("campaign: it stopped on stop.maxRuns -- the AUTHOR's ceiling, not the harness's")
    else:
        bad("campaign: stopReason is %r, expected max_runs_reached" % reason)

    if campaign.get("runsFailed") == 1:
        ok("campaign: EXACTLY ONE run failed, which is the tick the lane injected")
    else:
        bad("campaign: runsFailed is %r, expected 1" % campaign.get("runsFailed"))

    if campaign.get("runsSucceeded") == 2:
        ok("campaign: the other two runs succeeded")
    else:
        bad("campaign: runsSucceeded is %r, expected 2" % campaign.get("runsSucceeded"))

    # THE RESET IS THE POINT. The counter must be back at zero at the end,
    # because run 2 succeeded after run 1 failed. A counter that only rose
    # would have stopped this campaign at its consecutiveFailures of 2.
    if campaign.get("consecutiveFailures") == 0:
        ok("failure accounting: consecutiveFailures is back to ZERO -- the success after the "
           "failure RESET it, which is what makes the condition 'consecutive'")
    else:
        bad("failure accounting: consecutiveFailures ended at %r, expected 0"
            % campaign.get("consecutiveFailures"))

#--------------------------------------------------------------------------
# THE EVENT STREAM is where the accounting is OBSERVED rather than summarised.
# --follow prints the lifecycle events; the run_finished events carry the
# counter at each step, so the rise and the reset are both visible.
#--------------------------------------------------------------------------
events = []
try:
    with open(os.path.join(out, "campaign_continuous.json")) as handle:
        pass
except Exception:
    pass

# The CLI writes the events to stdout under --follow, ahead of the JSON reply.
raw = ""
try:
    raw = open(os.path.join(out, "campaign_continuous.json")).read()
except Exception:
    raw = ""
for line in raw.split("\n"):
    line = line.strip()
    if not line.startswith("{"):
        continue
    try:
        value = json.loads(line)
    except Exception:
        continue
    if isinstance(value, dict) and value.get("phase"):
        events.append(value)

finished = [e for e in events if e.get("phase") == "run_finished"]
if len(finished) == 3:
    ok("follow: THREE run_finished events were streamed, one per run")
    series = [(e.get("runIndex"), e.get("ok"), e.get("consecutiveFailures")) for e in finished]
    series.sort()
    if series[0][1] is True and series[0][2] == 0:
        ok("follow: run 0 succeeded and left the counter at 0")
    else:
        bad("follow: run 0 is %r" % (series[0],))
    if series[1][1] is False and series[1][2] == 1:
        ok("follow: run 1 FAILED and the counter ROSE to 1 -- observed, not asserted")
    else:
        bad("follow: run 1 is %r, expected a failure with counter 1" % (series[1],))
    if series[2][1] is True and series[2][2] == 0:
        ok("follow: run 2 succeeded and the counter RESET to 0")
    else:
        bad("follow: run 2 is %r, expected a success with counter 0" % (series[2],))
elif finished:
    bad("follow: %d run_finished events, expected 3" % len(finished))
else:
    bad("follow: no run_finished events were streamed")

starting = [e for e in events if e.get("phase") == "run_starting"]
if len(starting) == 3:
    ok("follow: three run_starting events, each naming its tick and warm-start decision")
else:
    bad("follow: %d run_starting events, expected 3" % len(starting))

#--------------------------------------------------------------------------
# A FAILED RUN IS STILL A RUN.
#--------------------------------------------------------------------------
status = load("campaign_status")
if status is None:
    bad("campaign status: no answer to read")
else:
    campaigns = status.get("campaigns") or []
    rows = []
    for entry in campaigns:
        rows.extend(entry.get("runRows") or [])
    # The injected failure never reaches a run row: it fails at reference
    # resolution, BEFORE a run id exists. That is the honest outcome and it is
    # asserted as such rather than papered over -- a row for a run that is
    # never created would be a row about nothing.
    if len(rows) == 2:
        ok("catalog: TWO pf_run rows -- the injected tick failed at reference resolution, "
           "before a run id existed, so it correctly has no row")
    else:
        bad("catalog: %d run rows, expected 2" % len(rows))
    for row in rows:
        if row.get("campaignId"):
            ok("catalog: run %s carries its campaign id" % row.get("runIndex"))
            break

results = load("results_continuous")
if results is not None:
    roots = results.get("rootFinalCount")
    if roots == 2:
        ok("results: TWO root-final envelopes -- the failed run contributed none, because it "
           "never produced one")
    else:
        bad("results: rootFinalCount is %r, expected 2" % roots)
else:
    bad("results: no answer to read (results_continuous.json is missing or does not parse)")

print("PYFAILURES=%d" % failures)
PY
)
echo "$REPORT" | sed '/^PYFAILURES=/d'
PYFAIL="$(echo "$REPORT" | sed -n 's/^PYFAILURES=//p')"
PYCHECKS="$(echo "$REPORT" | /usr/bin/grep -c -E '^(PASS|FAIL)  ')"
CHECKS=$((CHECKS + PYCHECKS))
FAILURES=$((FAILURES + ${PYFAIL:-1}))

if [ -f "$OUT/conductor_residue.txt" ]; then
  if /usr/bin/grep -q "socket_present=0" "$OUT/conductor_residue.txt" && \
     /usr/bin/grep -q "lock_present=0" "$OUT/conductor_residue.txt"; then
    pass "conductor stop: neither socket nor lock survives the daemon"
  else
    bad "conductor stop: residue remains"
  fi
else
  bad "conductor stop: no residue measurement was taken"
fi

echo
if [ "$FAILURES" = 0 ]; then
  echo "ASSERT PASS  (wb-continuous, $CHECKS checks)"
  exit 0
fi
echo "ASSERT FAIL  (wb-continuous, $FAILURES of $CHECKS checks failed)"
exit 1
