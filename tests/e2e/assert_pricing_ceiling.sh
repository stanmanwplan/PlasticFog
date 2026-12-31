#!/usr/bin/env bash
#
# assert_pricing_ceiling.sh -- A DECLARED PRICING-CALL CEILING, ENDING A ROOT'S
# CAMPAIGN AS A LIMIT.
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# Usage:
#   assert_pricing_ceiling.sh [--keep] [--domain N] [--inforepo-port P]
#
# WHAT THIS LANE IS FOR.
#
# A master's pricing-call ceiling is a document limit: a master binding's
# solver.limits.pricingCallCeiling, stamped on the master's module as
# pf.limits.pricingCallCeiling and applied by the RMP service when it adopts
# the module, in place of the module's default of 10000. This lane proves the
# document's value reaches the module live: it runs
# tests/fixtures/known_limit_pricing_ceiling/case.problem.json -- a flat root
# over four children whose root master binding declares a ceiling LOW enough
# to end the campaign after its first pricing round -- through
# tests/e2e/run_document.sh in its expected-status mode, keeps the workdir,
# and reads the run's own records.
#
# THE ORACLES, each a statement of the mechanism rather than a number read off
# an earlier run. The declared ceiling is READ FROM THE DOCUMENT, never
# restated here.
#
#   run_document.sh exit 0       its expect mode held: --expect-status
#                                unknown, --expect-app-exit 7, and the
#                                two --expect-line records below on rmp's
#                                streams.
#   app exit 7                   the exit of an envelope that is neither an
#                                answer nor a limit with values: the ceiling
#                                ends the campaign after its first pricing
#                                round, before any bound or checked incumbent
#                                is formed, so nothing is published as one.
#   status unknown               the envelope's overall.status: a ceiling with
#                                no running result invents no bound (with one,
#                                the word is iteration_limit with its values).
#   no bound, no objective       overall.bestBound and overall.objectiveValue
#                                are absent.
#   the ceiling in the envelope  overall.diagnostics carries ONE
#                                `solver.pricing_ceiling: ceiling=<c>;
#                                iteration=<n>` with <c> the declared value and
#                                <n> above it: the round after the ceiling is
#                                refused, so at least one full round ran.
#                                execution.maxIterations is 0 on the document,
#                                so no other iteration cap is set, and only the
#                                ceiling carries solver.pricing_ceiling.
#   the master's own records     rmp.err carries ONE adoption record
#                                `outcome=pricing_ceiling_set` naming
#                                ceiling=<c>, ceiling_source=binding and
#                                role=root, and ONE terminal record
#                                `phase=terminal; outcome=pricing_ceiling`
#                                whose detail matches the envelope's.
#
# The workdir is removed on PASS unless --keep is given, and kept on FAIL.
# Every PASS/FAIL line carries only what the assertion decided; run-to-run
# values go on indented narration lines.
#
# Exit status: 0 PASS, 1 FAIL, 2 usage.

set -uo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
FIXTURE="$REPO_ROOT/tests/fixtures/known_limit_pricing_ceiling"
DOC="$FIXTURE/case.problem.json"

KEEP=0
DOMAIN=260
PORT=12360
while [ $# -gt 0 ]; do
  case "$1" in
    --keep)          KEEP=1; shift ;;
    --domain)        DOMAIN="${2:-}"; shift 2 ;;
    --inforepo-port) PORT="${2:-}"; shift 2 ;;
    *) echo "usage: assert_pricing_ceiling.sh [--keep] [--domain N] [--inforepo-port P]" >&2; exit 2 ;;
  esac
done

DECLARED="$(python3 - "$DOC" <<'PY' 2>/dev/null
import json, sys
with open(sys.argv[1]) as handle:
    doc = json.load(handle)
root = doc["topology"]["nodes"][doc["topology"]["rootNodeId"]]["services"]["priceMaster"]
print(int(root["solver"]["limits"]["pricingCallCeiling"]))
PY
)"
if ! [[ "$DECLARED" =~ ^[1-9][0-9]*$ ]]; then
  echo "FAIL  the document: no root master binding declaring solver.limits.pricingCallCeiling in $DOC"
  exit 1
fi

WORKDIR="$REPO_ROOT/tests/e2e/.runs/$(date -u +%Y%m%dT%H%M%SZ)-pricing-ceiling"
echo "assert_pricing_ceiling.sh: the declared ceiling $DECLARED; workdir $WORKDIR"

"$REPO_ROOT/tests/e2e/run_document.sh" \
    --problem "$DOC" --source-root "$FIXTURE" \
    --domain "$DOMAIN" --inforepo-port "$PORT" --timeout 120 \
    --expect-status unknown --expect-app-exit 7 \
    --expect-line "rmp=outcome=pricing_ceiling_set; .*ceiling=$DECLARED; ceiling_source=binding; role=root" \
    --expect-line "rmp=phase=terminal; outcome=pricing_ceiling; detail=solver\.pricing_ceiling: ceiling=$DECLARED; iteration=[0-9]+" \
    --workdir "$WORKDIR" --keep
RUN_RC=$?

REPORT=$(python3 - "$WORKDIR" "$DECLARED" "$RUN_RC" <<'PY'
import json, os, re, sys

workdir, declared, run_rc = sys.argv[1], int(sys.argv[2]), sys.argv[3]
failures = 0

def ok(msg):
    print("PASS  " + msg)

def bad(msg):
    global failures
    failures += 1
    print("FAIL  " + msg)

def note(msg):
    print("        " + msg)

if run_rc == "0":
    ok("run_document.sh: its expected-status mode held (exit 0)")
else:
    bad("run_document.sh: exit %s, not 0" % run_rc)

try:
    with open(os.path.join(workdir, "app_exit_code")) as handle:
        app_exit = handle.read().strip()
except OSError:
    app_exit = "<none>"
if app_exit == "7":
    ok("app exit: 7, no answer and no limit with values")
else:
    bad("app exit: %s, not 7" % app_exit)

try:
    with open(os.path.join(workdir, "app", "results.json")) as handle:
        overall = json.load(handle).get("overall") or {}
except Exception as exc:                       # noqa: BLE001 - reported, not raised
    overall = {}
    bad("envelope: app/results.json is unreadable (%s)" % exc)
status = overall.get("status")
if status == "unknown":
    ok("envelope status: unknown")
else:
    bad("envelope status: %r, not unknown" % status)
if overall.get("bestBound") is None and overall.get("objectiveValue") is None:
    ok("no bound and no objective: none was formed before the ceiling")
else:
    bad("the envelope carries bestBound=%r objectiveValue=%r where none was formed"
        % (overall.get("bestBound"), overall.get("objectiveValue")))

terminal = re.compile(r"solver\.pricing_ceiling: ceiling=([0-9]+); iteration=([0-9]+)")
found = []
for line in overall.get("diagnostics") or []:
    m = terminal.search(line)
    if m:
        found.append((int(m.group(1)), int(m.group(2)), line))
envelope_iteration = None
if len(found) == 1 and found[0][0] == declared and found[0][1] > declared:
    envelope_iteration = found[0][1]
    ok("the envelope's diagnostics carry ONE solver.pricing_ceiling at the declared ceiling, the iteration above it")
    note(found[0][2])
else:
    bad("the envelope's solver.pricing_ceiling diagnostics are %r (declared %d)" % ([f[2] for f in found], declared))

records = []
try:
    with open(os.path.join(workdir, "rmp.err"), errors="replace") as handle:
        for line in handle:
            line = line.strip()
            if not line.startswith("{"):
                continue
            try:
                records.append(json.loads(line))
            except ValueError:
                continue
except OSError as exc:
    bad("rmp.err is unreadable (%s)" % exc)
details = [r.get("native_detail") or "" for r in records]

adopted = [d for d in details if "outcome=pricing_ceiling_set;" in d]
want = re.compile(r"; ceiling=%d; ceiling_source=binding; role=root$" % declared)
if len(adopted) == 1 and want.search(adopted[0]):
    ok("rmp.err: ONE adoption record names the declared ceiling, its source binding, role root")
    note(adopted[0])
else:
    bad("rmp.err: the adoption records are %r" % adopted)

ended = [d for d in details if d.startswith("phase=terminal; outcome=pricing_ceiling;")]
m = terminal.search(ended[0]) if len(ended) == 1 else None
if m and int(m.group(1)) == declared and envelope_iteration is not None and int(m.group(2)) == envelope_iteration:
    ok("rmp.err: ONE terminal record, its ceiling and iteration the envelope's")
    note(ended[0])
else:
    bad("rmp.err: the terminal records are %r" % ended)

print("FAILURES=%d" % failures)
PY
)
echo "$REPORT"

if [ "$(printf '%s\n' "$REPORT" | sed -n 's/^FAILURES=//p')" = 0 ]; then
  echo "RESULT: PASS (the declared pricing-call ceiling $DECLARED, read live)"
  if [ "$KEEP" = 1 ]; then
    echo "workdir retained: $WORKDIR"
  else
    echo "removing workdir (pass --keep to retain): $WORKDIR"
    rm -rf "${WORKDIR:?}"
  fi
  exit 0
fi
echo "RESULT: FAIL -- workdir retained: $WORKDIR"
exit 1
