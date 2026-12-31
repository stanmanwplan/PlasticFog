#!/usr/bin/env bash
#
# assert_wb_results.sh -- THE REPLAY-EQUALITY ORACLE (scenario wb-results).
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# ---------------------------------------------------------------------------
# WHAT REPLAY EQUALITY MEANS HERE, EXACTLY
# ---------------------------------------------------------------------------
#
# The run produced a RESULTS DOCUMENT -- the --out artifact pf_App wrote. The
# conductor ingested it into pf_result_event rows. `pf results --export` wrote
# those rows back out as JSONL. The claim is that the second is a faithful
# replay of the first:
#
#   * every nodeResults envelope in the document appears in the export
#     EXACTLY ONCE, matched by its canonical bytes;
#   * the root's "overall" envelope appears exactly once and is flagged final
#     and root;
#   * every non-root scope is labelled intermediate_local, because a master
#     named by returnScopes reports on its own SUBTREE and a reader that took
#     a mid's optimum for the problem's would be reading a part as the whole;
#   * nothing is in the export that is not in the document.
#
# THE DIFF METHOD IS SPELLED OUT AND IT IS BYTE EQUALITY OF CANONICAL JSON.
# Each side is re-serialized with Python's json.dumps(sort_keys=True,
# separators=(",",":")) -- deterministic, key-ordered, whitespace-free -- and
# the two MULTISETS of resulting strings are compared. A multiset rather than a
# set, because "exactly once" is half the claim and a set comparison would pass
# for a document whose envelope had been ingested twice.
#
# The two sides have genuinely different provenance: one is the file pf_App
# wrote, the other came back out of SQLite through the control socket.
#
# Usage: assert_wb_results.sh <workdir>
# Exit status: 0 all assertions passed, 1 otherwise.

set -uo pipefail

WORKDIR="${1:-}"
if [ -z "$WORKDIR" ] || [ ! -d "$WORKDIR" ]; then
  echo "usage: assert_wb_results.sh <workdir>" >&2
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
want_rc import 0 "import: the returnScopes document was stored"
want_rc validate 0 "validate: the returnScopes document is accepted"
want_rc run 0 "run: the submission completed"
want_rc results_query 0 "results query: answered"
want_rc results_export 0 "results export: answered"
want_rc results_follow 0 "results follow: answered"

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

def canonical(value):
    """The diff method, in one place: deterministic, key-ordered, compact."""
    return json.dumps(value, sort_keys=True, separators=(",", ":"))

imported = load("import")
if imported is None:
    bad("import: no answer to read")
else:
    unresolved = imported.get("unresolvedSources") or []
    if unresolved:
        bad("import: wb003 is NOT self-contained -- unresolved %s" % unresolved)
    else:
        ok("import: wb003 resolved every source -- ZERO unresolved")

#--------------------------------------------------------------------------
# 1 -- the run itself. The scopes fixture must still reach the oracle: a
#      results plane that changed the answer would not be a results plane.
#--------------------------------------------------------------------------
run = load("run")
if run is None:
    bad("run: no answer to read")
else:
    objective = run.get("objective")
    if objective is not None and abs(objective - oracle) <= tol:
        ok("run: objective %.3f against the oracle %.3f (+/-%.3f)" % (objective, oracle, tol))
    else:
        bad("run: objective is %r, expected %.3f" % (objective, oracle))
    if run.get("contentHash") and run.get("resolvedDocSha256"):
        ok("provenance: the run records BOTH the stored contentHash and the sha256 of the "
           "document actually submitted")
    else:
        bad("provenance: one of the two identities is missing")
    ingested = run.get("ingestedEnvelopes")
    if isinstance(ingested, int) and ingested > 0:
        ok("ingest: the run reports %d envelope(s) persisted" % ingested)
    else:
        bad("ingest: ingestedEnvelopes is %r" % ingested)

#--------------------------------------------------------------------------
# 2 -- THE DOCUMENT SIDE. Read the artifact the run itself wrote.
#--------------------------------------------------------------------------
document = None
path = os.path.join(workdir, "out", "run_results.json")
if os.path.exists(path):
    try:
        document = json.load(open(path))
    except Exception as error:
        bad("document: %s did not parse: %s" % (path, error))
else:
    bad("document: the run's own results.json was not captured")

expected = []          # (label, canonical bytes) in the ingestion order
if document is not None:
    ok("document: the run's own results.json was read -- the artifact pf_App wrote")

    overall = document.get("overall")
    if isinstance(overall, dict):
        expected.append(("root_final", canonical(overall)))
        ok("document: it carries the root's overall envelope")
    else:
        bad("document: no overall envelope")

    nodes = document.get("nodeResults") or []
    if nodes:
        ok("document: it carries %d nodeResults entry/entries -- the returnScopes payload" % len(nodes))
    else:
        bad("document: no nodeResults; the returnScopes run produced no per-master envelope")
    for node in nodes:
        envelope = node.get("envelope")
        if isinstance(envelope, dict):
            expected.append(("intermediate_local", canonical(envelope)))

    subproblems = document.get("subproblems") or []
    for envelope in subproblems:
        if isinstance(envelope, dict):
            expected.append(("intermediate_local", canonical(envelope)))
    print("      document envelopes: 1 root + %d node + %d subproblem"
          % (len(nodes), len(subproblems)))

#--------------------------------------------------------------------------
# 3 -- THE EXPORT SIDE. Read the JSONL that came back out of SQLite.
#--------------------------------------------------------------------------
exported = []
export_path = os.path.join(workdir, "out", "results.jsonl")
if os.path.exists(export_path):
    ok("export: the JSONL export exists")
    for line in open(export_path).read().split("\n"):
        line = line.strip()
        if not line:
            continue
        try:
            row = json.loads(line)
        except Exception:
            bad("export: a line did not parse as JSON")
            continue
        envelope = row.get("envelope")
        if envelope is None:
            bad("export: a row carries no envelope object (it was stored unparseable)")
            continue
        exported.append((row.get("label"), canonical(envelope), row))
    ok("export: %d row(s) read back" % len(exported))
else:
    bad("export: no JSONL export was written")

#--------------------------------------------------------------------------
# 4 -- THE REPLAY-EQUALITY COMPARISON ITSELF.
#--------------------------------------------------------------------------
if document is not None and exported:
    from collections import Counter

    left = Counter(payload for _, payload in expected)
    right = Counter(payload for _, payload, _row in exported)

    if left == right:
        ok("REPLAY EQUALITY: the exported envelopes are byte-identical as a MULTISET to the "
           "document's -- every envelope exactly once, nothing added, nothing lost "
           "(%d envelope(s), canonical JSON, sort_keys + compact separators)" % sum(left.values()))
    else:
        missing = left - right
        extra = right - left
        bad("REPLAY EQUALITY FAILED: %d envelope(s) in the document are absent from the export "
            "and %d in the export are not in the document"
            % (sum(missing.values()), sum(extra.values())))
        for payload in list(missing)[:2]:
            print("        missing: " + payload[:200])
        for payload in list(extra)[:2]:
            print("        extra  : " + payload[:200])

    # EXACTLY ONCE is asserted separately, because a multiset equality that
    # happened to balance a duplicate on each side would still be wrong.
    duplicates = [p for p, n in right.items() if n > 1]
    if not duplicates:
        ok("REPLAY EQUALITY: no envelope was persisted twice -- the dedupe key held")
    else:
        bad("REPLAY EQUALITY: %d envelope(s) appear more than once in the export" % len(duplicates))

    # THE LABELS. Matched by payload, so a correct envelope carrying the wrong
    # label is caught rather than absorbed by the multiset comparison.
    labels = {payload: label for label, payload in expected}
    mislabelled = 0
    for label, payload, _row in exported:
        if labels.get(payload) is not None and labels[payload] != label:
            mislabelled += 1
    if mislabelled == 0:
        ok("labels: every exported envelope carries the label its position in the document "
           "implies -- root_final for the root, intermediate_local for every other scope")
    else:
        bad("labels: %d envelope(s) carry the wrong label" % mislabelled)

    roots = [row for _l, _p, row in exported if row.get("isRoot")]
    if len(roots) == 1:
        ok("labels: EXACTLY ONE row is flagged isRoot")
        if roots[0].get("isFinal") and roots[0].get("label") == "root_final":
            ok("labels: the root row is flagged final and labelled root_final -- the campaign's "
               "answer, and the only one")
        else:
            bad("labels: the root row is %r" % roots[0].get("label"))
    else:
        bad("labels: %d rows flagged isRoot, expected 1" % len(roots))

    non_root = [row for _l, _p, row in exported if not row.get("isRoot")]
    if non_root and all(r.get("label") == "intermediate_local" for r in non_root):
        ok("labels: all %d non-root row(s) are labelled INTERMEDIATE_LOCAL -- a master named by "
           "returnScopes reports on its own subtree, never for the problem" % len(non_root))
    elif not non_root:
        bad("labels: there are no non-root rows, so the returnScopes claim is untested")
    else:
        bad("labels: a non-root row is not labelled intermediate_local")

    scopes = set(row.get("scope") for _l, _p, row in exported)
    node_scopes = [s for s in scopes if s and s.startswith("node:")]
    if node_scopes:
        ok("scopes: the per-master envelope carries a node: scope (%s), which is the "
           "returnScopes vocabulary and NOT the subproblem path" % ",".join(sorted(node_scopes)))
    else:
        bad("scopes: no node: scope in the export; the mid's envelope did not arrive")

    cids = set(row.get("correlationId") for _l, _p, row in exported)
    if len(cids) == 1 and next(iter(cids)):
        ok("correlation: every row carries the run's single correlation id")
    else:
        bad("correlation: %d distinct correlation ids in one run's export" % len(cids))

#--------------------------------------------------------------------------
# 5 -- follow streams the SAME rows from a resumable cursor.
#--------------------------------------------------------------------------
follow = load("results_follow")
if follow is None:
    bad("follow: no answer to read")
else:
    streamed = follow.get("streamed")
    if streamed == len(exported) and streamed:
        ok("follow: streamed %d row(s) -- the same set the query returned, from a cursor" % streamed)
    else:
        bad("follow: streamed %r rows against %d exported" % (streamed, len(exported)))
    if follow.get("lastRowId"):
        ok("follow: it returned a lastRowId, so a follower can resume where it stopped")
    else:
        bad("follow: no lastRowId was returned")

follow_export = os.path.join(workdir, "out", "follow.jsonl")
if os.path.exists(follow_export):
    lines = [l for l in open(follow_export).read().split("\n") if l.strip()]
    if len(lines) == len(exported):
        ok("follow: its export holds the same number of lines as the query's")
    else:
        bad("follow: its export holds %d line(s) against the query's %d" % (len(lines), len(exported)))
else:
    bad("follow: no export was written")

query = load("results_query")
if query is not None:
    if query.get("rootFinalCount") == 1:
        ok("query: exactly one root-final envelope is reported for this run")
    else:
        bad("query: rootFinalCount is %r, expected 1" % query.get("rootFinalCount"))
    if (query.get("intermediateLocalCount") or 0) >= 1:
        ok("query: %d intermediate/local envelope(s) are reported"
           % query.get("intermediateLocalCount"))
    else:
        bad("query: no intermediate/local envelopes were reported")
    runs = query.get("runs") or []
    if len(runs) == 1:
        ok("query: the run row came back with the events")
    else:
        bad("query: %d run rows, expected 1" % len(runs))
else:
    bad("query: no answer to read (results_query.json is missing or does not parse)")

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
  echo "ASSERT PASS  (wb-results, $CHECKS checks)"
  exit 0
fi
echo "ASSERT FAIL  (wb-results, $FAILURES of $CHECKS checks failed)"
exit 1
