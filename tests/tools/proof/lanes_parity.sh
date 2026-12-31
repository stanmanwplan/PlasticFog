#!/usr/bin/env bash
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# lanes_parity.sh -- engine_lanes.txt and CMakeLists.txt name the same lanes,
# in the same order.
#
# THE PROBLEM THIS EXISTS FOR. tests/tools/proof/engine_lanes.txt is what
# capture_all.sh sweeps; PF_E2E_ENGINE_LANES in CMakeLists.txt is what ctest
# runs. They are two spellings of one list, and the failure mode of two
# spellings is silent: add a lane to the suite and forget this file, and every
# later byte-stability proof covers 22 engine lanes while the suite runs 23,
# reports pairs=292 as it always has, and the new lane is never compared. Nothing goes
# red. The proof just quietly stops covering the thing it is there for.
#
# ORDER IS CHECKED TOO, not because the sweep depends on it -- it does not --
# but because an order difference is the cheapest evidence that one list is
# edited and the other patched to match rather than kept in step.
#
# No binaries and no constellation, so this takes the fast tool tests' labels
# and runs as ctest pf_ProofLanesParity, beside pf_HarnessMarksParity.
#
# Usage:
#   lanes_parity.sh [<lanes-file>]
#
# <lanes-file> defaults to engine_lanes.txt beside this script. Passing one
# explicitly is how the test's own RED is demonstrated: point it at a copy with
# a lane removed and it must fail.
set -euo pipefail

usage() {
  cat <<'USAGE'
usage: lanes_parity.sh [<lanes-file>]

  Checks that <lanes-file> (default: engine_lanes.txt beside this script)
  lists exactly the lanes in CMakeLists.txt's PF_E2E_ENGINE_LANES, in order.
USAGE
}

case "${1:-}" in
  -h|--help) usage; exit 0 ;;
esac

if [ "$#" -gt 1 ]; then usage >&2; exit 2; fi

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$HERE/../../.." && pwd)"
[ -n "$REPO_ROOT" ] || REPO_ROOT="$(cd "$HERE/../../.." && pwd)"
cd "$REPO_ROOT"

LANES_FILE="${1:-$HERE/engine_lanes.txt}"
CMAKE_FILE="CMakeLists.txt"

if [ ! -f "$LANES_FILE" ]; then
  echo "FAIL: no lane list at $LANES_FILE"
  exit 1
fi

# The file's lanes: everything that is not blank and not a comment.
FILE_LANES="$(/usr/bin/grep -v -E '^[[:space:]]*(#|$)' "$LANES_FILE" | awk '{print $1}')"

# CMake's lanes: the body of set(PF_E2E_ENGINE_LANES ... ), up to the closing
# paren, which the last entry carries. Stop at the first close so the later
# foreach(... IN LISTS PF_E2E_ENGINE_LANES) line cannot be mistaken for it.
CMAKE_LANES="$(awk '
  /^[[:space:]]*set\(PF_E2E_ENGINE_LANES[[:space:]]*$/ { inblock = 1; next }
  inblock {
    line = $0
    sub(/\)[[:space:]]*$/, "", line)
    gsub(/^[[:space:]]+/, "", line)
    gsub(/[[:space:]]+$/, "", line)
    if (line != "") print line
    if ($0 ~ /\)[[:space:]]*$/) exit
  }
' "$CMAKE_FILE")"

if [ -z "$CMAKE_LANES" ]; then
  echo "FAIL: no set(PF_E2E_ENGINE_LANES ...) block found in $CMAKE_FILE"
  echo "      -- the block moved or was renamed; this check is blind until it is found again"
  exit 1
fi

FILE_N="$(printf '%s\n' "$FILE_LANES" | /usr/bin/grep -c . || true)"
CMAKE_N="$(printf '%s\n' "$CMAKE_LANES" | /usr/bin/grep -c . || true)"

if [ "$FILE_LANES" != "$CMAKE_LANES" ]; then
  echo "FAIL: $LANES_FILE and $CMAKE_FILE's PF_E2E_ENGINE_LANES differ"
  echo "      $LANES_FILE: $FILE_N lane(s); $CMAKE_FILE: $CMAKE_N lane(s)"
  echo "      ('<' only in the file, '>' only in CMakeLists.txt)"
  diff <(printf '%s\n' "$FILE_LANES") <(printf '%s\n' "$CMAKE_LANES") \
    | sed 's/^/        /' || true
  exit 1
fi

echo "PASS  $FILE_N engine lane(s), same names and same order in"
echo "      $LANES_FILE and $CMAKE_FILE"
echo "proof lanes parity: all checks passed"
exit 0
