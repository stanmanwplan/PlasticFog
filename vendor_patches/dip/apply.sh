#!/usr/bin/env bash
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# apply.sh -- install (or remove, or report on) the DIP batch pricing hook.
#
#   apply.sh [SOURCE_ROOT]        apply the patch; a no-op if already applied
#   apply.sh --check [SOURCE_ROOT]  report state only, change nothing
#   apply.sh --reverse [SOURCE_ROOT] take the patch back out
#
# SOURCE_ROOT is the DIP source root -- the directory that contains Dip/src.
# Defaults to ~/dev/vendor/coin-or/Dip.
#
# Idempotent by construction: state is decided from the SHA-256 of the three
# patched files, not from whether `patch` happens to succeed. Every file must
# be wholly pristine or wholly patched; a mix, or a hash matching neither, is
# refused rather than guessed at. See README.md for the hash table.
#
# Exit codes:
#   0  the requested state was reached (including "already there")
#   1  refused: sources are in an unrecognised or mixed state
#   2  usage or environment error

set -uo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PATCH_FILE="$HERE/0001-batch-pricing-hook.patch"

MODE="apply"
case "${1:-}" in
  --check)   MODE="check";   shift ;;
  --reverse) MODE="reverse"; shift ;;
  -h|--help)
    sed -n '2,20p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'
    exit 0 ;;
  --*)
    echo "apply.sh: unknown option '$1'" >&2
    exit 2 ;;
esac

SRC_ROOT="${1:-$HOME/dev/vendor/coin-or/Dip}"

if [ ! -f "$PATCH_FILE" ]; then
  echo "apply.sh: patch file not found at $PATCH_FILE" >&2
  exit 2
fi
if [ ! -d "$SRC_ROOT/Dip/src" ]; then
  echo "apply.sh: $SRC_ROOT does not look like a DIP source root (no Dip/src)" >&2
  exit 2
fi
if ! command -v patch >/dev/null 2>&1; then
  echo "apply.sh: 'patch' is not on PATH" >&2
  exit 2
fi

# file : pristine-sha256 : patched-sha256
FILES=(
  "Dip/src/DecompApp.h:cd4df415fefd8174325aa48f02a8cb42a4c3388724fb4c5d54930fc0713883ab:b74e2702a60b1c22aee5cee85f8c84ac7551d78612bae2b5480d70d832e6310a"
  "Dip/src/DecompAlgo.h:3ea7aac1b2659a82e41bc308e06bce44da9631c09ec1a5e140ea11cbb921ec60:07b6b79c5bf1942c4eca2da4f7b515d382d4ff32b30786b92f4fb9c78da5407f"
  "Dip/src/DecompAlgo.cpp:6b13d3b7a2f727a456fc387f59fd3b3d1532cbe1e703e422df55924ae229ca60:3a2f6323872d12b21962a751da102ea7b18633ab515fecca16219705998ad068"
)

nPristine=0
nPatched=0
nUnknown=0
unknownList=""

for spec in "${FILES[@]}"; do
  rel="${spec%%:*}"
  rest="${spec#*:}"
  wantPristine="${rest%%:*}"
  wantPatched="${rest#*:}"
  path="$SRC_ROOT/$rel"

  if [ ! -f "$path" ]; then
    echo "apply.sh: missing source file $path" >&2
    exit 2
  fi

  have="$(sha256sum "$path" | cut -d' ' -f1)"
  case "$have" in
    "$wantPristine") nPristine=$((nPristine + 1)) ;;
    "$wantPatched")  nPatched=$((nPatched + 1)) ;;
    *)               nUnknown=$((nUnknown + 1))
                     unknownList="$unknownList
  $rel
    expected pristine $wantPristine
    or       patched  $wantPatched
    found             $have" ;;
  esac
done

total="${#FILES[@]}"

if [ "$nUnknown" -gt 0 ]; then
  echo "REFUSED: $nUnknown of $total file(s) match neither the pristine nor the patched hash."
  echo "This patch was written against a different revision of the DIP sources, or the"
  echo "sources carry other local modifications. Resolve by hand; nothing was changed.$unknownList"
  exit 1
fi

if [ "$nPristine" -gt 0 ] && [ "$nPatched" -gt 0 ]; then
  echo "REFUSED: mixed state -- $nPatched of $total file(s) patched, $nPristine pristine."
  echo "A half-applied patch is not something this script will guess about. Restore the"
  echo "three files to one consistent state and re-run. Nothing was changed."
  exit 1
fi

if [ "$nPatched" = "$total" ]; then
  STATE="patched"
else
  STATE="pristine"
fi

echo "source root : $SRC_ROOT"
echo "state       : $STATE ($total/$total files)"

case "$MODE" in
  check)
    exit 0
    ;;

  apply)
    if [ "$STATE" = "patched" ]; then
      echo "result      : already applied, nothing to do"
      exit 0
    fi
    if ! patch -p1 -d "$SRC_ROOT" --dry-run < "$PATCH_FILE" >/dev/null 2>&1; then
      echo "REFUSED: the patch does not apply cleanly despite matching pristine hashes." >&2
      exit 1
    fi
    patch -p1 -d "$SRC_ROOT" < "$PATCH_FILE" || exit 1
    echo "result      : applied"
    ;;

  reverse)
    if [ "$STATE" = "pristine" ]; then
      echo "result      : not applied, nothing to do"
      exit 0
    fi
    if ! patch -p1 -R -d "$SRC_ROOT" --dry-run < "$PATCH_FILE" >/dev/null 2>&1; then
      echo "REFUSED: the patch does not reverse cleanly despite matching patched hashes." >&2
      exit 1
    fi
    patch -p1 -R -d "$SRC_ROOT" < "$PATCH_FILE" || exit 1
    echo "result      : reversed"
    ;;
esac

echo
echo "NOTE: the DIP build is configured with --disable-dependency-tracking, so a"
echo "header change does NOT trigger recompilation. This patch changes two headers"
echo "and alters the vtable of DecompAlgo/DecompApp. Rebuild with 'make clean' first"
echo "or the library will link cleanly and hang at runtime. See README.md."
exit 0
