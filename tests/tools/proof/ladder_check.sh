#!/usr/bin/env bash
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# ladder_check.sh -- run the ladder and prove it decided what the tracked
# record says it decides.
#
# WHAT THIS IS. tests/fixtures/bhs/RESULTS.jsonl is a tracked record: one JSON
# line per configuration of the ladder. It is the second half of the
# byte-stability proof -- the lane pairs cover the end-to-end harness, and these
# rows cover the solve core across the decomposition matrix. A change to a
# status, an objective, a word of proof or a refusal code shows up here and
# nowhere else.
#
# WHAT IT DOES, in order:
#   0. refuses, exit 2, before it makes or changes anything, where the tree is
#      not a git checkout that tracks the record, where a process of the
#      product is running (the runner would count it as a leak in every row),
#      or where the whole-model helper's own lookup finds no Zimpl or neither
#      CBC nor HiGHS;
#   1. refuses to start if the record files are already modified, because step
#      5 restores them with `git checkout --` and would throw that work away;
#   2. normalizes the tracked record (ladder_normalize.py drops wall_s);
#   3. runs tests/tools/bhs/run_ladder.sh --all under `timeout 3600`;
#   4. normalizes the result and diffs it against the tracked normalization;
#   5. RESTORES both record files, pass or fail, so the worktree is clean
#      whatever the verdict.
#
# The ladder REWRITES the record as it goes -- "latest wins", one line per
# config -- which is why the restore in step 5 is not optional and is why this
# script, not the operator, owns it.
#
# ONE AT A TIME. run_ladder.sh is strictly sequential for the same DDS reason
# every lane is; this script adds nothing to that and runs nothing beside it.
#
# Usage:
#   ladder_check.sh [<work-dir>]
#   PF_BUILD_DIR=<other-build> ladder_check.sh [<work-dir>]
#
# <work-dir> holds the three intermediate files (tracked.norm, after.norm,
# ladder.log) and defaults to a fresh mktemp directory, whose path is printed.
# That default directory is removed when the check passes; a failed or
# interrupted run keeps it for diagnosis. A <work-dir> given is always kept.
set -euo pipefail

usage() {
  cat <<'USAGE'
usage: ladder_check.sh [<work-dir>]

  Runs tests/tools/bhs/run_ladder.sh --all, compares the normalized result
  against the tracked tests/fixtures/bhs record, and restores the record.

  <work-dir>   where to put ladder.log, tracked.norm and after.norm
               (default: a fresh mktemp -d, printed on the first line).

  PF_BUILD_DIR, if set, is honored by the ladder's runner.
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

RECORD="tests/fixtures/bhs/RESULTS.jsonl"
TABLE="tests/fixtures/bhs/RESULTS.md"
LADDER="tests/tools/bhs/run_ladder.sh"

# THE REFUSALS, before any work directory is made or any file is changed.
#
# A git checkout of the tree: the record is tested with `git diff` and restored
# with `git checkout --`.
if ! git rev-parse --is-inside-work-tree > /dev/null 2>&1 \
   || ! git ls-files --error-unmatch -- "$RECORD" "$TABLE" > /dev/null 2>&1; then
  echo "ladder_check.sh: $REPO_ROOT is not a git checkout that tracks $RECORD; the check tests and restores the record with git, so it needs a git checkout of the tree: run it from one." >&2
  exit 2
fi

# No run of the product alive: run_config.sh's own test, with its seven names,
# counts any such process after a configuration as that row's leak. Nothing is
# stopped here.
ALIVE="$( { pgrep -l 'pf_(App|RmpService|SubService|RegService|OvrService|Conductor)' 2>/dev/null || true
           pgrep -l 'DCPSInfoRepo' 2>/dev/null || true; } \
         | sed -E 's/^([0-9]+) (.*)$/\2 (pid \1)/' | paste -sd ';' - | sed 's/;/; /g' )"
if [ -n "$ALIVE" ]; then
  echo "ladder_check.sh: a process of the product is running: $ALIVE. The check would count it as a leak in every row; stop it and run the check again." >&2
  exit 2
fi

# The tools the whole-model helper needs, Zimpl and CBC or HiGHS, found by the
# helper's own lookup: its find_tool() and the three lines that call it, read
# from the helper and run here in the environment the helper inherits. Where
# that code cannot be read whole, nothing is refused.
HELPER="tests/tools/monolith_oracle.sh"
LOOKUP=""
[ -f "$HELPER" ] && LOOKUP="$(sed -n '/^find_tool() {$/,/^\[ -x "\$HIGHS" \] || HIGHS=""$/p' "$HELPER")"
CALLS="$(printf '%s\n' "$LOOKUP" | grep -c -E '^(ZIMPL|CBC|HIGHS)="\$\(find_tool ' || true)"
TESTS="$(printf '%s\n' "$LOOKUP" | grep -c -E '^\[ -x "\$(ZIMPL|CBC|HIGHS)" \]' || true)"
if [ "$CALLS" = 3 ] && [ "$TESTS" = 3 ]; then
  MISSING="$(
    ZIMPL=""; CBC=""; HIGHS=""
    eval "$LOOKUP"
    if [ -z "$ZIMPL" ] && [ -z "$CBC" ] && [ -z "$HIGHS" ]; then echo "no Zimpl and neither CBC nor HiGHS"
    elif [ -z "$ZIMPL" ]; then echo "no Zimpl"
    elif [ -z "$CBC" ] && [ -z "$HIGHS" ]; then echo "neither CBC nor HiGHS"
    fi
  )"
  if [ -n "$MISSING" ]; then
    echo "ladder_check.sh: the whole-model helper ($HELPER) finds $MISSING (on the PATH, through PF_ZIMPL_BIN, PF_CBC_BIN or PF_HIGHS_BIN, or in the vendor install); install the missing tool or set its variable, and run the check again." >&2
    exit 2
  fi
fi

if [ -n "${1:-}" ]; then
  WORK="$1"
  OWN_WORK=0
else
  WORK="$(mktemp -d)"
  OWN_WORK=1
fi
mkdir -p "$WORK"
echo "ladder_check.sh: work directory $WORK"

if ! git diff --quiet -- "$RECORD" "$TABLE"; then
  echo "ladder_check.sh: $RECORD or $TABLE is already modified." >&2
  echo "  This script restores both with 'git checkout --' when it finishes," >&2
  echo "  which would discard that. Commit or revert them first." >&2
  exit 2
fi

python3 "$HERE/ladder_normalize.py" "$RECORD" > "$WORK/tracked.norm"
TRACKED_ROWS="$(wc -l < "$WORK/tracked.norm")"
echo "ladder_check.sh: tracked record has $TRACKED_ROWS row(s)"

set +e
timeout 3600 "$LADDER" --all > "$WORK/ladder.log" 2>&1
LADDER_RC=$?
set -e
echo "ladder_check.sh: run_ladder.sh --all rc=$LADDER_RC (log: $WORK/ladder.log)"

python3 "$HERE/ladder_normalize.py" "$RECORD" > "$WORK/after.norm"
AFTER_ROWS="$(wc -l < "$WORK/after.norm")"

DIFF_RC=0
diff -u "$WORK/tracked.norm" "$WORK/after.norm" > "$WORK/ladder.diff" || DIFF_RC=$?
# the rows are compared only if the ladder RAN every one of them: an unchanged record is not a re-run
RAN="$(sed -n -E 's/^run_ladder.sh: ran ([0-9]+) of [0-9]+ selected.*/\1/p' "$WORK/ladder.log" | tail -1)"
echo "ladder_check.sh: the ladder ran ${RAN:-no} configuration(s) of the $TRACKED_ROWS tracked"

# The restore happens whatever the verdict is.
git checkout -- "$RECORD" "$TABLE"
RESTORED="$(git status --porcelain -- tests/fixtures/bhs/ | wc -l)"
echo "ladder_check.sh: records restored; git status -- tests/fixtures/bhs/ has $RESTORED line(s)"

if [ "$DIFF_RC" -eq 0 ] && [ "$AFTER_ROWS" = "$TRACKED_ROWS" ] && [ "${RAN:-0}" = "$TRACKED_ROWS" ]; then
  echo "ladder_check.sh: $AFTER_ROWS/$TRACKED_ROWS identical; normalized diff EMPTY"
  [ "$LADDER_RC" -eq 0 ] || exit 1
  [ "$RESTORED" -eq 0 ] || exit 1
  if [ "$OWN_WORK" = 1 ]; then rm -rf "$WORK"; fi
  exit 0
fi

echo "ladder_check.sh: $AFTER_ROWS row(s) after vs $TRACKED_ROWS tracked; normalized diff NOT empty"
cat "$WORK/ladder.diff"
exit 1
