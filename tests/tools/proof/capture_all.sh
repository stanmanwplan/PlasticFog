#!/usr/bin/env bash
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# capture_all.sh -- capture the whole 24-lane reference set into one directory.
#
# Twenty-two engine lanes from engine_lanes.txt, then the two run_scenario.sh
# scenarios: 22 x 13 + 2 x 3 = 292 compared files. About 4 minutes (245 s and
# 249 s measured).
#
# STRICTLY SEQUENTIAL, and that is not a convenience. Each lane stands up a
# six- or eight-process DDS constellation on a constant domain and InfoRepo port;
# two at once discover each other and every participation count in both runs is
# a lie. ctest enforces the same thing with RUN_SERIAL and a RESOURCE_LOCK per
# domain; here it is enforced by there being one loop.
#
# No set -e: one lane failing must not end the sweep. A failed lane's exit code
# and ledger are part of the comparison, and a sweep that stopped at lane 7
# would silently prove byte stability over a third of the set.
#
# --retain is for sanitized sweeps: every capture_lane.sh call gets
# --retain, so each lane's workdir -- and with it every service's *.err, which
# is where a sanitizer writes its reports -- survives the extraction. Without
# it the extraction is identical and the workdirs go. The two scenarios
# follow: --retain also passes --keep to both
# capture_scenario.sh calls, which pass it to run_scenario.sh, so a sanitized
# sweep keeps pf001's and pf002's streams by itself.
#
# Usage:
#   capture_all.sh [--retain] <out-dir>
#   PF_BUILD_DIR=<other-build> capture_all.sh [--retain] <out-dir>
set -u

usage() {
  cat <<'USAGE'
usage: capture_all.sh [--retain] <out-dir>

  Captures the 22 engine lanes named in engine_lanes.txt and the two scenarios
  pf001 and pf002 into <out-dir>/<lane>/, sequentially. Takes about 4 minutes.

  --retain   keep every engine lane's workdir (capture_lane.sh --retain) and
             both scenarios' (capture_scenario.sh --keep), so the service
             streams survive; the extraction is unchanged.

  PF_BUILD_DIR, if set, is honored by the runners -- that is how the
  Debug_Output 0 half of the proof is taken without touching the worktree.
USAGE
}

case "${1:-}" in
  -h|--help) usage; exit 0 ;;
esac

RETAIN=()
KEEP=()
if [ "${1:-}" = "--retain" ]; then RETAIN=(--retain); KEEP=(--keep); shift; fi
if [ "$#" -ne 1 ]; then usage >&2; exit 2; fi

PHASE="$1"
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
LANES_FILE="$HERE/engine_lanes.txt"

if [ ! -f "$LANES_FILE" ]; then
  echo "capture_all.sh: no lane list at $LANES_FILE" >&2
  exit 2
fi

mkdir -p "$PHASE"

# Blank lines and '#' comments are not lanes.
LANES="$(/usr/bin/grep -v -E '^[[:space:]]*(#|$)' "$LANES_FILE")"

for L in $LANES; do
  echo "[$(date -u +%H:%M:%S)] lane $L"
  "$HERE/capture_lane.sh" ${RETAIN[@]+"${RETAIN[@]}"} "$PHASE" "$L"
done
for S in pf001 pf002; do
  echo "[$(date -u +%H:%M:%S)] scenario $S"
  "$HERE/capture_scenario.sh" ${KEEP[@]+"${KEEP[@]}"} "$PHASE" "$S"
done
echo "[$(date -u +%H:%M:%S)] DONE $(ls "$PHASE" | wc -l) dirs"
