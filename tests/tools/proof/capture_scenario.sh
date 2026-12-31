#!/usr/bin/env bash
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# capture_scenario.sh -- the extraction for ONE run_scenario.sh scenario.
#
# pf001 and pf002 are lanes like any other, but they take a different runner
# and a different verdict vocabulary: run_scenario.sh prints PASS/FAIL lines as
# well as ASSERT/RESULT, and it has no retained workdir to walk. So the
# extraction is three compared files rather than thirteen:
#
#   lane_rc.txt           the runner's exit code
#   verdict_lines.txt     every ASSERT/RESULT/PASS/FAIL line, bare second
#                         counts normalized to Ns
#   registered_lines.txt  every "registered (N total)" line, in order (
#                         a scenario that registers nothing leaves it empty,
#                         and an empty file is still a compared file)
#
# There is no output_pf_count.txt here: that census counts inside a retained
# workdir, and a scenario has none.
#
# Those three files, over the two scenarios, are 6 of the 292 pairs; the
# twenty-two engine lanes supply the other 286.
#
# No set -e, for the same reason capture_lane.sh has none: a failing scenario
# must be recorded, not fatal, and the verdict grep matches nothing on a run
# that died before its first assertion.
#
# --keep is for sanitized sweeps: it is passed to run_scenario.sh as
# its own --keep, so the scenario's workdir -- and every service's *.err, where
# a sanitizer writes its reports -- survives, and the workdir's path is written
# to <out-dir>/<scenario>/workdir.txt (not a compared file). Without it the
# runner's argv and the extraction are unchanged by it.
#
# Usage:
#   capture_scenario.sh [--keep] <out-dir> <scenario>
#
# PF_BUILD_DIR is honored by run_scenario.sh (run_scenario.sh's BUILD_DIR
# line).
set -u

usage() {
  cat <<'USAGE'
usage: capture_scenario.sh [--keep] <out-dir> <scenario>

  Runs tests/e2e/run_scenario.sh --scenario <scenario> under `timeout 900` and
  writes the extraction into <out-dir>/<scenario>/.

  --keep     pass --keep to run_scenario.sh, so the scenario's workdir and its
             service streams survive; its path goes to workdir.txt. The
             extraction is unchanged.

  PF_BUILD_DIR, if set, is honored by the runner.
USAGE
}

case "${1:-}" in
  -h|--help) usage; exit 0 ;;
esac

KEEP=()
if [ "${1:-}" = "--keep" ]; then KEEP=(--keep); shift; fi
if [ "$#" -ne 2 ]; then usage >&2; exit 2; fi

PHASE="$1"; SCN="$2"

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$HERE/../../.." && pwd)"
[ -n "$REPO_ROOT" ] || REPO_ROOT="$(cd "$HERE/../../.." && pwd)"
cd "$REPO_ROOT" || exit 1

OUT="$PHASE/$SCN"; mkdir -p "$OUT"
pgrep -a pf_ > "$OUT/pgrep_before.txt" 2>/dev/null
timeout 900 tests/e2e/run_scenario.sh --scenario "$SCN" ${KEEP[@]+"${KEEP[@]}"} > "$OUT/lane.log" 2>&1
echo "$?" > "$OUT/lane_rc.txt"
if [ "${#KEEP[@]}" -gt 0 ]; then
  /usr/bin/grep -a -m1 -E '^workdir +: ' "$OUT/lane.log" | sed -E 's/^workdir +: //' > "$OUT/workdir.txt"
fi
pgrep -a pf_ > "$OUT/pgrep_after.txt" 2>/dev/null
/usr/bin/grep -aE '^(ASSERT|RESULT|PASS|FAIL)' "$OUT/lane.log" | sed -E 's/\b[0-9]+s\b/Ns/g' > "$OUT/verdict_lines.txt"
# The registration lines, in order, stripped.
/usr/bin/grep -a 'registered (' "$OUT/lane.log" | sed -E 's/^[[:space:]]+//; s/[[:space:]]+$//' > "$OUT/registered_lines.txt"
