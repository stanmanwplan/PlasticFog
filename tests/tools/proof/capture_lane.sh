#!/usr/bin/env bash
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# capture_lane.sh -- the extraction for ONE engine lane.
#
# WHAT THIS IS. Every byte-stability proof
# rests on the same idea: run a lane, and reduce its run to a small set of files
# that contain everything the lane decided and nothing that varies between two
# identical runs. Those files are what compare.py compares. Wall times, pids,
# workdir names and log ordering are not in them; verdicts, ledger events,
# refusal codes, the result envelope and the exit code are.
#
# THE THIRTEEN COMPARED FILES, and why each one is in the set:
#   lane_rc.txt            the runner's exit code -- the coarsest verdict
#   verdict_lines.txt      every ASSERT/RESULT line, with bare second counts
#                          normalized to Ns (a 6s run and a 7s run are the same
#                          verdict)
#   registered_lines.txt   every "registered (N total)" line, in order -- the
#                          registration ack, a product record; a file of its own
#                          lets the reference be a fixture instead of a whole
#                          log.
#   d7_stamp.txt           the terminal settle events, sorted unique
#   d7_ledger.txt          the native_detail ledger: block, round, event
#   d7_rider_timeout.txt   rider timeout events, with the two elapsed-time
#                          fields dropped
#   d7_code_count.txt      how many times solver.rider_timeout_exhausted fired
#   d7_envelope.txt        the result envelope: (code, scope) pairs, status, proofStatus, objective and bound;
#                          empty for a run that started no application
#   d7_verdicts.txt        the summary file's own PASS/FAIL lines
#   d7_empty_notice.txt    count of the empty-result notice, whichever engine
#                          ran ('The <name> engine completed its solve ...')
#   d7_p2_failure.txt      count of the P2 "returned no values" failure, over
#                          the service streams
#   d7_invalid_result.txt  count of solver.invalid_result, over the service
#                          streams
#   output_pf_count.txt    how many Output_Pf files the run left behind -- a
#                          compared invariant: 0 in every engine lane.
#
# THE SERVICE STREAMS. The two failure counts read every
# <workdir>/*.err EXCEPT app.err. app.err is the client's: pf_App prints a
# `-- serviceErrors (N) --` block there that lists the PF_SERVICE_STATUS
# records it happened to receive live before the final envelope arrived, and
# then the envelope's own. How many live records made it in first is DDS
# cross-topic delivery order at the client -- on lr-remote-abort one capture in
# eight read 3 instead of 4 -- not a decision any service took. The envelope is
# the contract, and it is already compared (d7_envelope.txt). The services' own
# streams are what these two counts measure.
# d7_empty_notice.txt reads sub*.err and never included app.err.
#
# Two files are written and NOT compared: workdir.txt (the run's own workdir
# path, which differs by construction) and lane.log (the whole runner log,
# kept for diagnosis -- nothing reads it, and it is not part of a
# stored reference).
#
# WHY THERE IS NO set -e. A lane that fails is data. Its exit code goes in
# lane_rc.txt and the extraction runs anyway, because a failing lane's ledger
# is exactly what a comparison needs to see. Half the greps here legitimately
# match nothing (a lane with no rider has no rider_timeout events) and return
# non-zero for it. Under set -e this script would stop at the first quiet lane.
#
# Usage:
#   capture_lane.sh [--retain] <out-dir> <lane>
#
# PF_BUILD_DIR is honored -- not by this script, but by run_engines.sh, which
# reads it (run_engines.sh's BUILD_DIR line). That is how the Debug_Output 0
# proof works: the tools stay in the worktree and PF_BUILD_DIR points at the
# copy's build.
set -u

usage() {
  cat <<'USAGE'
usage: capture_lane.sh [--retain] <out-dir> <lane>

  Runs tests/e2e/run_engines.sh --lane <lane> --keep under `timeout 900` and
  writes the extraction into <out-dir>/<lane>/.

  --retain   keep the run's workdir (default: delete it after extracting).

  PF_BUILD_DIR, if set, is honored by the runner.
USAGE
}

case "${1:-}" in
  -h|--help) usage; exit 0 ;;
esac

RETAIN=0
if [ "${1:-}" = "--retain" ]; then RETAIN=1; shift; fi
if [ "$#" -ne 2 ]; then usage >&2; exit 2; fi

PHASE="$1"; LANE="$2"

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$HERE/../../.." && pwd)"
[ -n "$REPO_ROOT" ] || REPO_ROOT="$(cd "$HERE/../../.." && pwd)"
cd "$REPO_ROOT" || exit 1

OUT="$PHASE/$LANE"
mkdir -p "$OUT"
pgrep -a pf_ > "$OUT/pgrep_before.txt" 2>/dev/null
LOG="$OUT/lane.log"
timeout 900 tests/e2e/run_engines.sh --lane "$LANE" --keep > "$LOG" 2>&1
RC=$?
echo "$RC" > "$OUT/lane_rc.txt"
pgrep -a pf_ > "$OUT/pgrep_after.txt" 2>/dev/null
/usr/bin/grep -aE '^(ASSERT|RESULT)' "$LOG" | sed -E 's/\b[0-9]+s\b/Ns/g' > "$OUT/verdict_lines.txt"
# The registration lines, in order, stripped: compare.py reads them here and
# never opens the log. Written before the workdir check, so a lane that
# dies without one still contributes its registration record.
/usr/bin/grep -a 'registered (' "$LOG" | sed -E 's/^[[:space:]]+//; s/[[:space:]]+$//' > "$OUT/registered_lines.txt"
W=$(/usr/bin/grep -aoE 'workdir\(s\) retained: .*' "$LOG" | tail -1 | sed -E 's/^workdir\(s\) retained: //' | awk '{print $1}')
echo "$W" > "$OUT/workdir.txt"
if [ -z "$W" ] || [ ! -d "$W" ]; then echo "NO_WORKDIR" > "$OUT/ERROR.txt"; exit 0; fi
/usr/bin/grep -a -oE 'event=terminal_settle[^"]*' "$W/rmp.err" 2>/dev/null | sort -u > "$OUT/d7_stamp.txt"
/usr/bin/grep -a -oE '"native_detail":"block=[0-9]+; round=[0-9]+; event=[a-z_]+[^"]*' "$W/rmp.err" 2>/dev/null > "$OUT/d7_ledger.txt"
/usr/bin/grep -a -oE 'event=rider_timeout[^"]*' "$W/rmp.err" 2>/dev/null | sed -E 's/; (elapsed_ms|last_reply_age_ms)=-?[0-9]+//g' > "$OUT/d7_rider_timeout.txt"
/usr/bin/grep -a -c 'code=solver.rider_timeout_exhausted' "$W/rmp.err" > "$OUT/d7_code_count.txt" 2>/dev/null
# THE ENVELOPE'S DECISIONS: the (code, scope) pairs, the status, the document's proof word, the objective and the
# bound (a change to any of them is a change to what the system decided). A run that started no application (a lane
# that only validates its documents: its workdir holds no app_exit_code, the runner's record of the application's
# end) records no envelope, an empty file. A run that started one and left no envelope that can be read is an error
# of the capture, never an empty file that would match another's.
if [ ! -e "$W/app_exit_code" ]; then
  : > "$OUT/d7_envelope.txt"
elif ! python3 -c "import json,sys;d=json.load(open(sys.argv[1]));o=d['overall'];print(json.dumps([(e['code'],e['scope']) for e in o.get('serviceErrors',[])]), o['status'], d.get('proofStatus'), json.dumps(o.get('objectiveValue')), json.dumps(o.get('bestBound')))" "$W/app/results.json" > "$OUT/d7_envelope.txt" 2>"$OUT/d7_envelope.err"; then
  echo "ENVELOPE_UNREADABLE $(head -1 "$OUT/d7_envelope.err")" > "$OUT/ERROR.txt"
fi
/usr/bin/grep -aE '^(ASSERT (PASS|FAIL)|PASS|FAIL) ' "$W/summary.txt" > "$OUT/d7_verdicts.txt" 2>/dev/null
# The service streams: every .err of the workdir except the client's app.err
# (see the header).
service_streams() {
  local f
  for f in "$W"/*.err; do
    [ "$(basename "$f")" = app.err ] || cat "$f"
  done 2>/dev/null
}
# The empty-result notice and the P2 failure on the wire.
cat "$W"/sub*.err 2>/dev/null | /usr/bin/grep -a -c -E 'The [^ ]+ engine completed its solve without returning any values' > "$OUT/d7_empty_notice.txt"
service_streams | /usr/bin/grep -a -c -E 'The [^ ]+ engine returned no values for this subproblem' > "$OUT/d7_p2_failure.txt"
service_streams | /usr/bin/grep -a -c 'solver.invalid_result' > "$OUT/d7_invalid_result.txt"
# The Output_Pf census, counted before the workdir goes: a compared file,
# 0 in every engine lane.
find "$W" -name Output_Pf | wc -l > "$OUT/output_pf_count.txt"
# A FAILED lane keeps its first workdir, as the runners
# keep a failed run's: it is the evidence. A capture failure is a STOP, and the
# workdir is read instead of re-running the lane.
if [ "$RETAIN" -eq 0 ] && [ "$RC" -eq 0 ]; then rm -rf "$W"; fi
# A lane with a second workdir names it on the same
# retained line (pfe-mixed's <stamp>-pfe-mixed-defaults); W above is only the
# first. The others go too, on a PASSING lane only -- a failed lane's are
# evidence -- and only a <stamp>-<name> directory under tests/e2e/.runs.
if [ "$RETAIN" -eq 0 ] && [ "$RC" -eq 0 ]; then
  for W2 in $(/usr/bin/grep -aoE 'workdir\(s\) retained: .*' "$LOG" | tail -1 | sed -E 's/^workdir\(s\) retained: //'); do
    [ "$W2" = "$W" ] && continue
    case "$W2" in */tests/e2e/.runs/[0-9]*Z-*) rm -rf -- "$W2" ;; esac
  done
fi
