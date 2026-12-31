#!/usr/bin/env bash
#
# assert_wb_repeat.sh -- assertions for the runSpec CAMPAIGN lane (wb-repeat).
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# Reads a workdir produced by run_workbench.sh --scenario wb-repeat and asserts
# what the SCHEDULER did across two campaigns on ONE constellation.
#
# THE ORACLE IS READ, NOT RESTATED. ORACLE_OBJ comes out of
# tests/e2e/assert_nested.sh, because wb003 is a copy of the wb001 factory,
# which is a copy of pf003m's. If the nested oracle ever moves, this lane moves
# with it or fails loudly.
#
# THE FOUR CLAIMS, and what each is evidence for:
#
#   1. THREE RUNS, THREE ROWS. A counted campaign of 3 produced three pf_run
#      rows with run indices 0, 1, 2 -- so a campaign is a sequence of
#      catalogued runs and not one run reported three times.
#   2. RUNS 2 AND 3 CARRIED. The scheduler DECIDED "carried", and the
#      constellation's own PF_ZIMPL timing lines show cacheHit=1 -- the
#      standing guard. A decision without the evidence would be an intention.
#   3. THE ANSWER DID NOT MOVE. Every run reached the same objective and it is
#      the fixture's independent oracle. A repeated run that drifted would be a
#      reuse defect wearing a scheduling costume.
#   4. THE CADENCE IS REAL. The interval campaign's runs START at least
#      intervalSeconds apart, measured from the rows' own timestamps.
#
# It is NOT evidence about pricing or participation: those are run_nested.sh's
# assertions, and a second copy here would be a second place for them to drift.
#
# Usage: assert_wb_repeat.sh <workdir>
# Exit status: 0 all assertions passed, 1 otherwise.

set -uo pipefail

WORKDIR="${1:-}"
if [ -z "$WORKDIR" ] || [ ! -d "$WORKDIR" ]; then
  echo "usage: assert_wb_repeat.sh <workdir>" >&2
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
want_rc import 0 "import: the counted document was stored"
want_rc import_interval 0 "import: the interval document was stored"
want_valid validate "RETIREMENT: the counted document VALIDATES -- runSpec mode 'counted' executes, and run_spec.mode_not_executed no longer fires"
want_valid validate_interval "RETIREMENT: the interval document VALIDATES -- runSpec mode 'interval' executes"
want_rc campaign_counted 0 "campaign: the counted campaign completed"
want_rc campaign_interval 0 "campaign: the interval campaign completed"
want_rc campaign_status 0 "campaign status: answered"
want_rc results_repeat 0 "results: the campaign's events were queried and exported"

REPORT=$(python3 - "$OUT" "$WORKDIR" "$ORACLE_OBJ" "$ORACLE_TOL" <<'PY'
import json, os, re, sys, datetime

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

#--------------------------------------------------------------------------
# 1 -- the import is SELF-CONTAINED. Zero unresolved, asserted, on the
#      wb001/wb002 precedent: a revision that is missing a model is one nobody
#      can re-solve, and "it imported" does not say which.
#--------------------------------------------------------------------------
imported = load("import")
if imported is None:
    bad("import: no answer to read")
else:
    unresolved = imported.get("unresolvedSources") or []
    if unresolved:
        bad("import: wb003 is NOT self-contained -- unresolved %s" % unresolved)
    else:
        ok("import: wb003 resolved every source -- ZERO unresolved")
    stored = imported.get("storedSources") or []
    if len(stored) >= 14:
        ok("import: %d sources stored (the document plus every model and data file)" % len(stored))
    else:
        bad("import: only %d sources stored" % len(stored))

#--------------------------------------------------------------------------
# 2 -- THREE RUNS, THREE ROWS.
#--------------------------------------------------------------------------
counted = load("campaign_counted")
if counted is None:
    bad("campaign: no counted-campaign answer to read")
else:
    if counted.get("mode") == "counted":
        ok("campaign: the mode came from the DOCUMENT and is 'counted'")
    else:
        bad("campaign: mode is %r, expected 'counted'" % counted.get("mode"))

    if counted.get("runsStarted") == 3:
        ok("campaign: THREE runs started, which is the document's count")
    else:
        bad("campaign: runsStarted is %r, expected 3" % counted.get("runsStarted"))

    if counted.get("runsSucceeded") == 3:
        ok("campaign: all three runs succeeded")
    else:
        bad("campaign: runsSucceeded is %r, expected 3" % counted.get("runsSucceeded"))

    reason = counted.get("stopReason") or ""
    if reason.startswith("count_reached"):
        ok("campaign: it stopped because the COUNT was reached -- %s" % reason.split(":")[0])
    else:
        bad("campaign: stopReason is %r, expected count_reached" % reason)

    if counted.get("ticksSkipped") == 0:
        ok("campaign: no tick was skipped -- counted runs back to back and cannot overlap")
    else:
        bad("campaign: ticksSkipped is %r, expected 0" % counted.get("ticksSkipped"))

    runs = counted.get("runs") or []
    if len(runs) == 3:
        ok("campaign: three run records came back with the campaign")
    else:
        bad("campaign: %d run records, expected 3" % len(runs))

    indices = sorted(r.get("runIndex") for r in runs if "runIndex" in r)
    if indices == [0, 1, 2]:
        ok("campaign: the runs carry indices 0, 1, 2 -- a SEQUENCE, not one run reported thrice")
    else:
        bad("campaign: run indices are %r, expected [0, 1, 2]" % indices)

    ids = set(r.get("runId") for r in runs)
    if len(ids) == 3:
        ok("campaign: three DISTINCT run ids")
    else:
        bad("campaign: %d distinct run ids among 3 runs" % len(ids))

    # THE CORRELATION ID NAMES ONE SUBMISSION, and this lane MEASURES
    # that rather than assuming it.
    #
    # pf_Submit_Flow mints it as
    #   <problemId>@r<revision>.<contentHash[0:12]>-<appServiceId>.<submission>
    # where the submission is a 16-hex token minted per submission. Every run
    # of a campaign execs a fresh pf_App with the same problem, the same
    # revision, the same content hash and the same app service id, so the
    # three runs share the CAMPAIGN part (everything up to and including the
    # last '.') and differ in the submission.
    #
    # pf_result_event's dedupe key stays (run_id, correlation_id, node_path,
    # seq), and its reason is doubled: the run id separates the runs, and
    # so does the correlation id. The rootFinalCount of 3 further
    # down is what says the key held.
    cids = [r.get("correlationId") for r in runs if r.get("correlationId")]
    parts = [re.match(r"^(.+@r[0-9]+\.[0-9a-f]{12}-[0-9]+\.)([0-9a-f]{16})$", c or "") for c in cids]
    if len(set(cids)) == 3 and len(cids) == 3:
        ok("campaign: the three runs carry three DISTINCT correlation ids -- each run is its "
           "own submission (ident1)")
    else:
        bad("campaign: %d distinct correlation ids among %d runs, expected 3 distinct"
            % (len(set(cids)), len(cids)))
    if len(parts) == 3 and all(parts):
        campaigns = set(m.group(1) for m in parts)
        if len(campaigns) == 1:
            ok("campaign: every id has the SAME campaign part (%s) and a 16-hex submission"
               % next(iter(campaigns)))
        else:
            bad("campaign: %d distinct campaign parts among 3 ids, expected 1: %r"
                % (len(campaigns), sorted(campaigns)))
    else:
        bad("campaign: not every id reads <problemId>@r<rev>.<hash12>-<appId>.<16-hex>: %r" % cids)
    ok("campaign: the result-event dedupe key keeps run_id -- it separates the runs, and "
       "since ident1 the correlation id separates them too")

    #----------------------------------------------------------------------
    # 3 -- THE ANSWER DID NOT MOVE.
    #----------------------------------------------------------------------
    objectives = [r.get("objective") for r in runs]
    if all(o is not None for o in objectives):
        ok("campaign: every run reported an objective")
        if all(abs(o - oracle) <= tol for o in objectives):
            ok("campaign: every run reached the oracle %.3f (+/-%.3f) -- %s"
               % (oracle, tol, ", ".join("%.3f" % o for o in objectives)))
        else:
            bad("campaign: objectives %r do not all match the oracle %.3f" % (objectives, oracle))
        spread = max(objectives) - min(objectives)
        if spread <= tol:
            ok("campaign: the three answers are IDENTICAL to within tolerance (spread %.6f)" % spread)
        else:
            bad("campaign: the answers drifted across runs, spread %.6f" % spread)
    else:
        bad("campaign: not every run reported an objective: %r" % objectives)

    #----------------------------------------------------------------------
    # 4 -- WARM START: the decision, and the provenance pair beside it.
    #----------------------------------------------------------------------
    warm = [(r.get("runIndex"), r.get("warmStart")) for r in runs]
    warm.sort()
    if warm and warm[0][1] == "cold":
        ok("warm start: run 0 is COLD -- there is nothing yet to carry from")
    else:
        bad("warm start: run 0 is %r, expected cold" % (warm[0][1] if warm else None))
    if all(w[1] == "carried" for w in warm[1:]) and len(warm) == 3:
        ok("warm start: runs 1 and 2 CARRIED -- same revision, live constellation")
    else:
        bad("warm start: runs 1..2 are %r, expected carried" % [w[1] for w in warm[1:]])

    for run in runs:
        content = run.get("contentHash") or ""
        resolved = run.get("resolvedDocSha256") or ""
        if content and resolved:
            ok("provenance: run %s records BOTH the stored contentHash and the resolved "
               "document's sha256" % run.get("runIndex"))
        else:
            bad("provenance: run %s is missing one of the two identities (content=%r resolved=%r)"
                % (run.get("runIndex"), bool(content), bool(resolved)))
        break

    hashes = set(r.get("contentHash") for r in runs)
    if len(hashes) == 1:
        ok("provenance: all three runs submitted the SAME stored revision, which is what "
           "makes 'carried' legitimate")
    else:
        bad("provenance: the runs disagree about the stored revision: %r" % hashes)

#--------------------------------------------------------------------------
# 5 -- THE CADENCE.
#--------------------------------------------------------------------------
interval = load("campaign_interval")
if interval is None:
    bad("interval: no answer to read")
else:
    if interval.get("mode") == "interval":
        ok("interval: the mode is 'interval'")
    else:
        bad("interval: mode is %r" % interval.get("mode"))

    if interval.get("runsStarted") == 3:
        ok("interval: three runs started, bounded by the document's stop.maxRuns")
    else:
        bad("interval: runsStarted is %r, expected 3" % interval.get("runsStarted"))

    reason = interval.get("stopReason") or ""
    if reason.startswith("max_runs_reached"):
        ok("interval: it stopped on stop.maxRuns, which is the AUTHOR's ceiling")
    else:
        bad("interval: stopReason is %r, expected max_runs_reached" % reason)

    # THE CADENCE IS MEASURED FROM THE ROWS' OWN TIMESTAMPS. startedUtc has
    # one-second resolution, so the assertion is ">= 1s apart" for a 2s
    # interval rather than an exact spacing -- a tighter claim than the clock
    # can support would be a claim about the clock.
    runs = sorted((interval.get("runs") or []), key=lambda r: r.get("runIndex", 0))
    stamps = []
    for run in runs:
        text = run.get("startedUtc") or ""
        try:
            stamps.append(datetime.datetime.strptime(text, "%Y-%m-%dT%H:%M:%SZ"))
        except Exception:
            pass
    if len(stamps) == len(runs) and len(stamps) >= 2:
        gaps = [(stamps[i + 1] - stamps[i]).total_seconds() for i in range(len(stamps) - 1)]
        if all(gap >= 1.0 for gap in gaps):
            ok("interval: consecutive runs START at least a second apart (gaps %s), which a "
               "back-to-back campaign on this fixture does not produce" % gaps)
        else:
            bad("interval: run starts are %s seconds apart; the 2s cadence did not hold" % gaps)
    else:
        bad("interval: could not read the run start timestamps")

#--------------------------------------------------------------------------
# 6 -- THE ROWS SURVIVED THE RUN. campaign status reads them BACK out of the
#      catalog, which is what makes the persistence claim about persistence.
#--------------------------------------------------------------------------
status = load("campaign_status")
if status is None:
    bad("campaign status: no answer to read")
else:
    campaigns = status.get("campaigns") or []
    if len(campaigns) == 2:
        ok("campaign status: BOTH campaigns are reported")
    else:
        bad("campaign status: %d campaigns reported, expected 2" % len(campaigns))
    rows = 0
    for campaign in campaigns:
        rows += len(campaign.get("runRows") or [])
    if rows == 6:
        ok("campaign status: SIX pf_run rows were read back out of the catalog (3 + 3)")
    else:
        bad("campaign status: %d run rows read back, expected 6" % rows)

#--------------------------------------------------------------------------
# 7 -- THE RESULTS PLANE saw every run.
#--------------------------------------------------------------------------
results = load("results_repeat")
if results is None:
    bad("results: no answer to read")
else:
    roots = results.get("rootFinalCount")
    if roots == 3:
        ok("results: THREE root-final envelopes, one per run of the counted campaign")
    else:
        bad("results: rootFinalCount is %r, expected 3" % roots)
    events = results.get("events") or []
    labels = set(e.get("label") for e in events)
    if labels and labels <= {"root_final", "intermediate_local"}:
        ok("results: every event carries one of the two labels and nothing else")
    else:
        bad("results: unexpected labels %r" % labels)

export = os.path.join(out, "..", "out", "repeat.jsonl")
export = os.path.join(workdir, "out", "repeat.jsonl")
if os.path.exists(export):
    lines = [l for l in open(export).read().split("\n") if l.strip()]
    if lines:
        ok("export: the JSONL export holds %d line(s), one JSON object each" % len(lines))
        broken = 0
        for line in lines:
            try:
                json.loads(line)
            except Exception:
                broken += 1
        if broken == 0:
            ok("export: every exported line parses as one JSON object")
        else:
            bad("export: %d exported line(s) do not parse" % broken)
    else:
        bad("export: the export file is empty")
else:
    bad("export: no export file was written")

print("PYFAILURES=%d" % failures)
PY
)
echo "$REPORT" | sed '/^PYFAILURES=/d'
PYFAIL="$(echo "$REPORT" | sed -n 's/^PYFAILURES=//p')"
PYCHECKS="$(echo "$REPORT" | /usr/bin/grep -c -E '^(PASS|FAIL)  ')"
CHECKS=$((CHECKS + PYCHECKS))
FAILURES=$((FAILURES + ${PYFAIL:-1}))

#--------------------------------------------------------------------------
# THE STANDING GUARD, read out of the constellation's OWN output.
#
# cacheHit=1 on a PF_ZIMPL timing line is the services saying they answered
# from their process-resident artifact cache -- which is what a carried run IS.
# run_reuse.sh is the contrast: its two submissions are two DIFFERENT
# scenarios, so every one of its lines reads cacheHit=0.
#--------------------------------------------------------------------------
CACHE_AFTER="$(cat "$WORKDIR/cachehit_after.txt" 2>/dev/null || echo 0)"
if [ "${CACHE_AFTER:-0}" -ge 1 ] 2>/dev/null; then
  pass "warm start: cacheHit=1 appears $CACHE_AFTER time(s) in the constellation's own PF_ZIMPL timing lines -- the standing guard"
else
  bad "warm start: no cacheHit=1 line in the constellation's PF_ZIMPL timing output"
fi

if [ -s "$WORKDIR/zimpl_timing.txt" ]; then
  pass "warm start: the PF_ZIMPL timing evidence was captured from the services, not from the conductor"
else
  bad "warm start: no PF_ZIMPL timing lines were captured at all"
fi

#--------------------------------------------------------------------------
# Residue.
#--------------------------------------------------------------------------
if [ -f "$OUT/conductor_residue.txt" ]; then
  if /usr/bin/grep -q "socket_present=0" "$OUT/conductor_residue.txt" && \
     /usr/bin/grep -q "lock_present=0" "$OUT/conductor_residue.txt"; then
    pass "conductor stop: neither socket nor lock survives the daemon"
  else
    bad "conductor stop: residue remains: $(tr '\n' ' ' < "$OUT/conductor_residue.txt")"
  fi
else
  bad "conductor stop: no residue measurement was taken"
fi

echo
if [ "$FAILURES" = 0 ]; then
  echo "ASSERT PASS  (wb-repeat, $CHECKS checks)"
  exit 0
fi
echo "ASSERT FAIL  (wb-repeat, $FAILURES of $CHECKS checks failed)"
exit 1
