#!/usr/bin/env bash
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# make_dbg0_copy.sh -- build a copy of this tree at one Debug_Output value,
# out of tree: 0 by default (the name), 1 with --value 1 (the narrated copy).
#
# WHY A COPY AND NOT A RECONFIGURE. Debug_Output is a
# compile definition from the CMake option PF_DEBUG_OUTPUT -- OFF (0) by
# default, in build/ and build-tests/ alike -- so every target recompiles when
# the value changes. Doing that in the worktree means its trees are rebuilt
# twice for every proof, and any run interrupted in the middle leaves a tree
# whose binaries disagree with its cache. A proof at the other value, or a
# clean one at the default, comes from a copy instead.
#
# WHAT IT DOES, in order:
#   1. rsync -a --delete into <copy-dir>, excluding .git, tests/e2e/.runs and
#      EVERY build directory at the tree's root (`/build*/`: build,
#      build-tests, build-batch, and the sanitized build-asan and build-tsan,
#      12.8 GB that the copy never builds from), so the copy is the
#      worktree's source and nothing else. The pattern is anchored at the root
#      and matches directories only: nothing deeper named build* is excluded;
#   2. names the value: --value 0 (the default) or --value 1, which becomes
#      -DPF_DEBUG_OUTPUT=OFF or ON. The copy's sources are the worktree's,
#      byte for byte: nothing in them is edited;
#   3. git init (if needed), git add -A, git commit. The copy MUST be a git
#      repository: the parity tests search with `git grep`, which sees
#      nothing in a directory git does not know about;
#   4. configures both presets on EVERY invocation, each with
#      -DPF_DEBUG_OUTPUT=OFF|ON (a cache left by an earlier run at the other
#      value is reconfigured, never trusted), prints both caches'
#      PF_DEBUG_OUTPUT lines and stops non-zero if either is not the value
#      asked for; then builds `build`, runs refresh.sh, builds `build-tests`;
#   5. prints the two build logs' paths, for warning_count.sh.
#
# The copy is then driven from the WORKTREE, not from inside itself:
#   PF_BUILD_DIR=<copy-dir>/build tests/tools/proof/capture_all.sh <out>
# so the proof uses one copy of the tools against two sets of binaries.
#
# Usage:
#   make_dbg0_copy.sh [--value 0|1] <copy-dir> [<log-dir>]
#
# <log-dir> defaults to <copy-dir>_logs, a sibling, so nothing this script
# writes lands inside the copy and dirties it.
set -euo pipefail

usage() {
  cat <<'USAGE'
usage: make_dbg0_copy.sh [--value 0|1] <copy-dir> [<log-dir>]

  Makes (or refreshes) a copy of this worktree at <copy-dir>, commits it, and
  builds both presets there with Debug_Output at the value given.

  --value     0 (the default: -DPF_DEBUG_OUTPUT=OFF, the shipped value) or
              1 (-DPF_DEBUG_OUTPUT=ON, the narrated build). Both presets are
              configured with it on every run, and both caches must say so.
  <log-dir>   where the configure and build logs go (default: <copy-dir>_logs).

  Drive the copy from the worktree afterward:
    PF_BUILD_DIR=<copy-dir>/build tests/tools/proof/capture_all.sh <out-dir>
USAGE
}

case "${1:-}" in
  -h|--help) usage; exit 0 ;;
esac

VALUE=0
if [ "${1:-}" = "--value" ]; then
  VALUE="${2:-}"
  shift 2 || { usage >&2; exit 2; }
fi
case "$VALUE" in
  0) PF_DEBUG_OUTPUT=OFF ;;
  1) PF_DEBUG_OUTPUT=ON ;;
  *) usage >&2; exit 2 ;;
esac

if [ "$#" -lt 1 ] || [ "$#" -gt 2 ]; then usage >&2; exit 2; fi

DEST="${1%/}"
LOGDIR="${2:-${DEST}_logs}"

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$HERE/../../.." && pwd)"
[ -n "$REPO_ROOT" ] || REPO_ROOT="$(cd "$HERE/../../.." && pwd)"

case "$DEST" in
  "$REPO_ROOT"|"$REPO_ROOT"/*)
    echo "make_dbg0_copy.sh: refusing to write the copy inside the worktree" >&2
    exit 2 ;;
esac

mkdir -p "$DEST" "$LOGDIR"
DEST="$(cd "$DEST" && pwd)"
LOGDIR="$(cd "$LOGDIR" && pwd)"

echo "== 1. rsync $REPO_ROOT/ -> $DEST/"
rsync -a --delete --exclude .git --exclude '/build*/' \
      --exclude 'tests/e2e/.runs' \
      "$REPO_ROOT/" "$DEST/"
echo "RSYNC_RC=0"

echo "== 2. the value: Debug_Output $VALUE (-DPF_DEBUG_OUTPUT=$PF_DEBUG_OUTPUT)"

echo "== 3. git init / add / commit in the copy"
if [ ! -d "$DEST/.git" ]; then
  git -C "$DEST" init -q
fi
git -C "$DEST" add -A
git -C "$DEST" commit -q --allow-empty -m "proof: Debug_Output $VALUE copy"
echo "COPY_HEAD=$(git -C "$DEST" rev-parse --short HEAD)"

echo "== 4. configure (every run, at the value) and build"
echo "-- configuring preset ubuntu-cli-debug"
( cd "$DEST" && cmake --preset ubuntu-cli-debug -DPF_DEBUG_OUTPUT="$PF_DEBUG_OUTPUT" ) \
  > "$LOGDIR/configure_cli.log" 2>&1
echo "-- configuring preset ubuntu-tests"
( cd "$DEST" && cmake --preset ubuntu-tests -DPF_DEBUG_OUTPUT="$PF_DEBUG_OUTPUT" ) \
  > "$LOGDIR/configure_tests.log" 2>&1
CACHE_OK=1
for tree in build build-tests; do
  line="$(/usr/bin/grep -E '^PF_DEBUG_OUTPUT:' "$DEST/$tree/CMakeCache.txt" || true)"
  echo "$tree: ${line:-<no PF_DEBUG_OUTPUT entry>}"
  [ "$line" = "PF_DEBUG_OUTPUT:BOOL=$PF_DEBUG_OUTPUT" ] || CACHE_OK=0
done
if [ "$CACHE_OK" -ne 1 ]; then
  echo "make_dbg0_copy.sh: a cache does not hold PF_DEBUG_OUTPUT:BOOL=$PF_DEBUG_OUTPUT" >&2
  exit 1
fi

( cd "$DEST" && cmake --build build -j5 ) > "$LOGDIR/build_cli.log" 2>&1
tail -1 "$LOGDIR/build_cli.log"
( cd "$DEST" && ./refresh.sh ) > "$LOGDIR/refresh.log" 2>&1
tail -1 "$LOGDIR/refresh.log"
( cd "$DEST" && cmake --build build-tests -j5 ) > "$LOGDIR/build_tests.log" 2>&1
tail -1 "$LOGDIR/build_tests.log"
echo "BUILD${VALUE}_RC=0"

echo "== 5. done"
echo "copy:       $DEST (Debug_Output $VALUE)"
echo "build logs: $LOGDIR/build_cli.log $LOGDIR/build_tests.log"
echo "next:       PF_BUILD_DIR=$DEST/build <this-dir>/capture_all.sh <out-dir>"
