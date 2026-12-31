#!/usr/bin/env bash
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# apply.sh -- install (or remove, or report on) the PlasticFog Zimpl patches.
#
#   apply.sh [SOURCE_ROOT]           apply; a no-op if already applied
#   apply.sh --check [SOURCE_ROOT]   report state only, change nothing
#   apply.sh --reverse [SOURCE_ROOT] take the patches back out
#
# SOURCE_ROOT is the Zimpl source root -- the directory that contains
# src/zimpl. Defaults to ~/dev/vendor/src/zimpl-lib.
#
# THERE ARE NO PATCHES YET. patches/ is empty and every mode reports that and
# exits 0 without touching anything. The survey in
# docs/design/zimpl_inprocess_survey.md establishes that the in-process bridge
# needs no vendor modification: the MPS/tbl writers are shipped by upstream
# outside the library (src/CMakeLists.txt:59-70), so they are compiled, not
# patched.
#
# The shape follows vendor_patches/dip/apply.sh, including the part that
# matters: when patches do exist, state is decided from the SHA-256 of each
# touched file, not from whether `patch` happens to succeed. Every file must be
# wholly pristine or wholly patched; a mix, or a hash matching neither, is
# refused rather than guessed at. See README.md for how to add one.
#
# Exit codes:
#   0  the requested state was reached (including "nothing to do")
#   1  refused: sources are in an unrecognised or mixed state
#   2  usage or environment error
#
# This file is ASCII with LF endings.

set -uo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PATCH_DIR="$HERE/patches"

MODE="apply"
case "${1:-}" in
  --check)   MODE="check";   shift ;;
  --reverse) MODE="reverse"; shift ;;
  -h|--help)
    sed -n '4,31p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'
    exit 0 ;;
  --*)
    echo "apply.sh: unknown option '$1'" >&2
    exit 2 ;;
esac

SRC_ROOT="${1:-$HOME/dev/vendor/src/zimpl-lib}"

if [ ! -d "$PATCH_DIR" ]; then
  echo "apply.sh: patch directory not found at $PATCH_DIR" >&2
  exit 2
fi
if [ ! -d "$SRC_ROOT/src/zimpl" ]; then
  echo "apply.sh: $SRC_ROOT does not look like a Zimpl source root (no src/zimpl)" >&2
  exit 2
fi

# file : pristine-sha256 : patched-sha256
# Empty by design. Add one line per patched file when a patch is introduced,
# and keep it in step with the table in README.md.
FILES=()

# Patch files are applied in sorted order; reversed in the opposite order.
declare -a PATCHES=()
while IFS= read -r p; do
  [ -n "$p" ] && PATCHES+=("$p")
done < <(find "$PATCH_DIR" -maxdepth 1 -type f -name '*.patch' | sort)

echo "source root : $SRC_ROOT"
echo "patch dir   : $PATCH_DIR"

if [ "${#PATCHES[@]}" -eq 0 ]; then
  echo "state       : no patches"
  case "$MODE" in
    check)   echo "result      : nothing to report" ;;
    apply)   echo "result      : nothing to apply" ;;
    reverse) echo "result      : nothing to reverse" ;;
  esac
  exit 0
fi

# ---------------------------------------------------------------------------
# From here on there is at least one patch, so the hash table must describe it.
# ---------------------------------------------------------------------------
if [ "${#FILES[@]}" -eq 0 ]; then
  echo "REFUSED: ${#PATCHES[@]} patch file(s) present but the FILES hash table in" >&2
  echo "apply.sh is empty. A patch without recorded pristine/patched hashes cannot" >&2
  echo "be applied idempotently. Fill in FILES and the table in README.md first." >&2
  exit 1
fi

if ! command -v patch >/dev/null 2>&1; then
  echo "apply.sh: 'patch' is not on PATH" >&2
  exit 2
fi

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
  echo "These patches were written against a different revision of the Zimpl sources, or"
  echo "the sources carry other local modifications. Resolve by hand; nothing was changed.$unknownList"
  exit 1
fi

if [ "$nPristine" -gt 0 ] && [ "$nPatched" -gt 0 ]; then
  echo "REFUSED: mixed state -- $nPatched of $total file(s) patched, $nPristine pristine."
  echo "A half-applied patch set is not something this script will guess about. Restore"
  echo "the files to one consistent state and re-run. Nothing was changed."
  exit 1
fi

if [ "$nPatched" = "$total" ]; then
  STATE="patched"
else
  STATE="pristine"
fi

echo "state       : $STATE ($total/$total files, ${#PATCHES[@]} patch file(s))"

case "$MODE" in
  check)
    exit 0
    ;;

  apply)
    if [ "$STATE" = "patched" ]; then
      echo "result      : already applied, nothing to do"
      exit 0
    fi
    for p in "${PATCHES[@]}"; do
      if ! patch -p1 -d "$SRC_ROOT" --dry-run < "$p" >/dev/null 2>&1; then
        echo "REFUSED: $(basename "$p") does not apply cleanly despite matching pristine hashes." >&2
        exit 1
      fi
    done
    for p in "${PATCHES[@]}"; do
      patch -p1 -d "$SRC_ROOT" < "$p" || exit 1
    done
    echo "result      : applied ${#PATCHES[@]} patch file(s)"
    ;;

  reverse)
    if [ "$STATE" = "pristine" ]; then
      echo "result      : not applied, nothing to do"
      exit 0
    fi
    for (( i=${#PATCHES[@]}-1; i>=0; i-- )); do
      if ! patch -p1 -R -d "$SRC_ROOT" --dry-run < "${PATCHES[$i]}" >/dev/null 2>&1; then
        echo "REFUSED: $(basename "${PATCHES[$i]}") does not reverse cleanly despite matching patched hashes." >&2
        exit 1
      fi
    done
    for (( i=${#PATCHES[@]}-1; i>=0; i-- )); do
      patch -p1 -R -d "$SRC_ROOT" < "${PATCHES[$i]}" || exit 1
    done
    echo "result      : reversed ${#PATCHES[@]} patch file(s)"
    ;;
esac

echo
echo "NOTE: libzimpl is a STATIC library. A patch changes the archive, so every"
echo "consumer must be RELINKED, and a header change means recompiled rather than"
echo "merely relinked. Rebuild with the commands in README.md."
exit 0
