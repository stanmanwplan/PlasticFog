#!/usr/bin/env bash
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# capture_envelope_cases.sh -- the lane capture's envelope rule, held on stand-in runs.
#
# WHAT IT HOLDS. capture_lane.sh reduces a run's result document to d7_envelope.txt. A run that started no
# application (a lane that only validates its documents: its workdir holds no app_exit_code, the runner's record of the
# application's end) records no envelope, an empty file, and no error. A run that started one and left no readable
# document is an error of the capture (ERROR.txt, ENVELOPE_UNREADABLE), and compare.py fails the comparison on it even
# against a reference whose envelope file is empty. A run with a readable document records its five fields.
#
# HOW. The tree's own capture_lane.sh is copied into a scratch tree beside a stand-in tests/e2e/run_engines.sh, which
# writes each case's workdir and names it on the line the real runners print; the copy takes that scratch tree as its
# root from its own location, as it takes the real tree. No binary and no constellation runs, so it takes the fast
# tool tests' labels and runs as ctest pf_ProofCaptureFailsOnlyAnUnreadableEnvelope.
#
# Usage:
#   capture_envelope_cases.sh
set -uo pipefail

usage() {
  cat <<'USAGE'
usage: capture_envelope_cases.sh

  Runs this directory's capture_lane.sh on four stand-in runs (no application; an application with no document; an
  application with a document that does not parse; an application with a readable document) and compare.py on the
  first two against a reference with an empty envelope. Exit 0 when every case holds.
USAGE
}

case "${1:-}" in
  -h|--help) usage; exit 0 ;;
esac
if [ "$#" -ne 0 ]; then usage >&2; exit 2; fi

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
SCRATCH="$(mktemp -d)" || exit 1
trap 'rm -rf "$SCRATCH"' EXIT

PASS=0
FAIL=0
ok()  { echo "PASS  $*"; PASS=$((PASS + 1)); }
bad() { echo "FAIL  $*"; FAIL=$((FAIL + 1)); }

TREE="$SCRATCH/tree"
mkdir -p "$TREE/tests/tools/proof" "$TREE/tests/e2e"
cp "$HERE/capture_lane.sh" "$TREE/tests/tools/proof/capture_lane.sh"
cat > "$TREE/tests/e2e/run_engines.sh" <<'RUNNER'
#!/usr/bin/env bash
# A stand-in runner: --lane <case> writes that case's workdir and names it as the runners do.
lane=""
while [ "$#" -gt 0 ]; do
  case "$1" in --lane) lane="$2"; shift 2 ;; *) shift ;; esac
done
w="$(cd "$(dirname "$0")" && pwd)/.runs/$lane"
rm -rf "$w" && mkdir -p "$w"
: > "$w/rmp.err"
: > "$w/summary.txt"
case "$lane" in
  no-application)
    mkdir -p "$w/accept"; echo 0 > "$w/accept_exit" ;;
  no-document)
    mkdir -p "$w/app"; echo 0 > "$w/app_exit_code" ;;
  unparsable)
    mkdir -p "$w/app"; echo 0 > "$w/app_exit_code"; printf '{"overall": ' > "$w/app/results.json" ;;
  readable)
    mkdir -p "$w/app"; echo 0 > "$w/app_exit_code"
    printf '%s\n' '{"proofStatus": "proven", "overall": {"status": "optimal", "serviceErrors": [], "objectiveValue": 40.0, "bestBound": 40.0}}' > "$w/app/results.json" ;;
esac
echo "RESULT: PASS ($lane, 0s)"
echo "workdir(s) retained: $w"
RUNNER
chmod +x "$TREE/tests/tools/proof/capture_lane.sh" "$TREE/tests/e2e/run_engines.sh"

OUT="$SCRATCH/out"
for c in no-application no-document unparsable readable; do
  "$TREE/tests/tools/proof/capture_lane.sh" "$OUT" "$c" > /dev/null 2>&1
done

# A run that started no application: an empty envelope and no error.
if [ -f "$OUT/no-application/d7_envelope.txt" ] && [ ! -s "$OUT/no-application/d7_envelope.txt" ] \
   && [ ! -e "$OUT/no-application/ERROR.txt" ]; then
  ok "no application: the envelope file is empty and the capture records no error"
else
  bad "no application: envelope $(wc -c < "$OUT/no-application/d7_envelope.txt" 2>/dev/null || echo absent) byte(s), ERROR.txt '$(cat "$OUT/no-application/ERROR.txt" 2>/dev/null | head -c 120)' (expected an empty file and no ERROR.txt)"
fi
# A run that started one and left no document, or one that does not parse: an error of the capture.
for c in no-document unparsable; do
  if grep -q '^ENVELOPE_UNREADABLE' "$OUT/$c/ERROR.txt" 2>/dev/null; then
    ok "$c: the capture records ENVELOPE_UNREADABLE"
  else
    bad "$c: no ENVELOPE_UNREADABLE in ERROR.txt ('$(cat "$OUT/$c/ERROR.txt" 2>/dev/null | head -c 120)')"
  fi
done
# A readable document: its five fields, and no error.
env_line="$(cat "$OUT/readable/d7_envelope.txt" 2>/dev/null)"
if [ "$env_line" = "[] optimal proven 40.0 40.0" ] && [ ! -e "$OUT/readable/ERROR.txt" ]; then
  ok "readable: the envelope's five fields ('$env_line') and no error"
else
  bad "readable: envelope '$env_line', ERROR.txt '$(cat "$OUT/readable/ERROR.txt" 2>/dev/null | head -c 120)' (expected '[] optimal proven 40.0 40.0' and no ERROR.txt)"
fi

# The comparison: a reference holding the no-application capture as lane x, against the same capture and against the
# no-document capture under the same name.
mkdir -p "$SCRATCH/ref" "$SCRATCH/same" "$SCRATCH/broken"
cp -r "$OUT/no-application" "$SCRATCH/ref/x"
cp -r "$OUT/no-application" "$SCRATCH/same/x"
cp -r "$OUT/no-document" "$SCRATCH/broken/x"
python3 "$HERE/compare.py" --pairs 13 "$SCRATCH/ref" "$SCRATCH/same" > "$SCRATCH/same.txt" 2>&1
rc=$?
if [ "$rc" = 0 ] && grep -q '^pairs=13 differing=0$' "$SCRATCH/same.txt"; then
  ok "comparison: a run with no application against the same reads identical (exit 0)"
else
  bad "comparison: a run with no application against the same exits $rc: $(head -3 "$SCRATCH/same.txt" | tr '\n' ' ')"
fi
python3 "$HERE/compare.py" --pairs 13 "$SCRATCH/ref" "$SCRATCH/broken" > "$SCRATCH/broken.txt" 2>&1
rc=$?
if [ "$rc" = 1 ] && grep -q '^CAPTURE ERROR: broken/x' "$SCRATCH/broken.txt"; then
  ok "comparison: an application that left no readable document fails it (exit 1, CAPTURE ERROR), the empty envelope files equal"
else
  bad "comparison: an application with no document against an empty reference exits $rc: $(head -3 "$SCRATCH/broken.txt" | tr '\n' ' ')"
fi

echo "capture envelope cases: $PASS passed, $FAIL failed"
[ "$FAIL" -eq 0 ]
