#!/usr/bin/env bash
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# highs_vendor.sh -- clone, PIN, build and install HiGHS for the engine seam.
#
#   highs_vendor.sh            clone/fetch, check out the pin, build, install
#   highs_vendor.sh --check    report state only, change nothing
#   highs_vendor.sh --rebuild  force a fresh configure+build even if installed
#   highs_vendor.sh --tsan     the TSan-instrumented archive for build-tsan
#
# IDEMPOTENT. Re-running it when the pin is already checked out and already
# installed does nothing but re-report. The expensive steps are each guarded by
# a check of what is already on disk, so this is safe to run from a clean shell
# or from a script that is not sure whether vendoring has happened.
#
# ------------------------------------------------------------------ THE PIN
#
#   Project      HiGHS (ERGO-Code)
#   Upstream     https://github.com/ERGO-Code/HiGHS
#   Release tag  v1.15.1        <-- the LATEST STABLE RELEASE TAG
#   Commit       04024d701f79feb8e2f18bc3df0dffc04ef05088
#   Commit date  2026-07-02 09:42:37 +0300
#   Subject      Merge pull request #3127 from ERGO-Code/latest
#   License      MIT -- LICENSE.txt at the source root; after a run this
#                install carries it at
#                ~/dev/vendor/install/highs/share/highs/LICENSE.txt
#
# WHY THE TAG AND NOT A BRANCH. The Zimpl pin (vendor_patches/zimpl/README.md)
# falls back to a commit hash because the version it needs is
# unreleased. HiGHS has a real release tag carrying the version this build
# wants, so the pin is the TAG, resolved to a commit hash here so that a
# retagged upstream cannot silently move the build.
#
# WHY MIT MATTERS HERE. The rest of this build links COIN-OR (EPL) components.
# HiGHS is MIT, which is why it can be linked beside them without changing the
# release boundary story; the license file path is recorded above and printed
# by --check precisely so that story has a citable artifact rather than a
# recollection.
#
# WHY STATIC AND PIC. Static (BUILD_SHARED_LIBS=OFF) so nothing has to be found
# on LD_LIBRARY_PATH at service start -- the harness launches services from a
# refreshed directory and a shared HiGHS would be one more thing to stage.
# Position-independent (CMAKE_POSITION_INDEPENDENT_CODE=ON) because the static
# archive is linked into targets that are themselves built PIC, and a non-PIC
# archive fails to link into them.
#
# THE SOURCE IS NEVER EDITED. This script clones and builds pristine upstream.
# If PlasticFog ever needs a HiGHS modification it belongs in vendor_patches/
# as a tracked, reversible artifact, exactly as dip/ and zimpl/ do it.
#
# NOTHING HERE IS COMMITTED. Both trees live under ~/dev/vendor, outside every
# repository, so `git status` in the worktree never sees them.
#
# Exit codes:
#   0  the requested state is reached (including "nothing to do")
#   1  the build or install failed
#   2  usage or environment error
#
# This file is ASCII with LF endings.

set -uo pipefail

HIGHS_TAG="v1.15.1"
HIGHS_COMMIT="04024d701f79feb8e2f18bc3df0dffc04ef05088"
HIGHS_UPSTREAM="https://github.com/ERGO-Code/HiGHS"

VENDOR_ROOT="${VENDOR_ROOT:-$HOME/dev/vendor}"
SRC_DIR="$VENDOR_ROOT/src/highs"
BUILD_DIR="$SRC_DIR/build-pf"
INSTALL_DIR="$VENDOR_ROOT/install/highs"

JOBS="${JOBS:-5}"

MODE="install"
case "${1:-}" in
  --check)   MODE="check" ;;
  --rebuild) MODE="rebuild" ;;
  --tsan)    MODE="tsan" ;;
  -h|--help) sed -n '4,61p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'; exit 0 ;;
  "")        ;;
  *)         echo "highs_vendor.sh: unknown argument '$1'" >&2; exit 2 ;;
esac

say() { echo "highs_vendor: $*"; }

# The artifact that proves an install happened: the static archive plus the
# public header. Checking for BOTH means a half-finished install is not
# mistaken for a finished one.
installed() {
  [ -f "$INSTALL_DIR/include/highs/Highs.h" ] && \
  { [ -f "$INSTALL_DIR/lib/libhighs.a" ] || [ -f "$INSTALL_DIR/lib64/libhighs.a" ]; }
}

checked_out_pin() {
  [ -d "$SRC_DIR/.git" ] || return 1
  local head
  head="$(git -C "$SRC_DIR" rev-parse HEAD 2>/dev/null)" || return 1
  [ "$head" = "$HIGHS_COMMIT" ]
}

#*****************************************************************
#*  --check                                                      *
#*****************************************************************

if [ "$MODE" = "check" ]; then
  say "pin        : $HIGHS_TAG ($HIGHS_COMMIT)"
  say "source     : $SRC_DIR"
  if checked_out_pin; then say "source     : AT THE PIN"
  elif [ -d "$SRC_DIR/.git" ]; then say "source     : present but NOT at the pin ($(git -C "$SRC_DIR" rev-parse HEAD))"
  else say "source     : absent"; fi
  say "install    : $INSTALL_DIR"
  if installed; then say "install    : PRESENT"; else say "install    : absent"; fi
  if [ -f "$INSTALL_DIR/share/highs/LICENSE.txt" ]; then
    say "license    : $INSTALL_DIR/share/highs/LICENSE.txt"
  elif [ -f "$SRC_DIR/LICENSE.txt" ]; then
    say "license    : $SRC_DIR/LICENSE.txt (source tree)"
  else
    say "license    : NOT FOUND"
  fi
  say "export     : export HIGHS_INSTALL_DIR=\$HOME/dev/vendor/install/highs"
  exit 0
fi

#*****************************************************************
#*  clone / fetch / pin                                          *
#*****************************************************************

command -v git   >/dev/null 2>&1 || { echo "highs_vendor: git not found"   >&2; exit 2; }
command -v cmake >/dev/null 2>&1 || { echo "highs_vendor: cmake not found" >&2; exit 2; }

mkdir -p "$VENDOR_ROOT/src" "$VENDOR_ROOT/install" || exit 2

if [ ! -d "$SRC_DIR/.git" ]; then
  say "cloning $HIGHS_UPSTREAM -> $SRC_DIR"
  git clone --quiet "$HIGHS_UPSTREAM" "$SRC_DIR" || { echo "highs_vendor: clone failed" >&2; exit 1; }
fi

if ! checked_out_pin; then
  say "fetching tags and checking out $HIGHS_TAG"
  git -C "$SRC_DIR" fetch --quiet --tags origin || true
  git -C "$SRC_DIR" checkout --quiet --detach "$HIGHS_COMMIT" || {
    echo "highs_vendor: cannot check out the pin $HIGHS_COMMIT" >&2; exit 1; }
fi

# The pin is verified after checkout rather than assumed from it: a retagged
# upstream would check out cleanly and be the wrong code.
ACTUAL="$(git -C "$SRC_DIR" rev-parse HEAD)"
if [ "$ACTUAL" != "$HIGHS_COMMIT" ]; then
  echo "highs_vendor: REFUSING -- source is at $ACTUAL, pin is $HIGHS_COMMIT" >&2
  exit 1
fi
say "source at the pin: $HIGHS_TAG ($HIGHS_COMMIT)"

#*****************************************************************
#*  --tsan: the TSan-instrumented archive for build-tsan         *
#*****************************************************************

# build-tsan links THIS archive, never the ordinary one. An
# uninstrumented static HiGHS hides every plain load and store inside it from
# TSan, so its own release/acquire hand-offs read as races. The ubuntu-tsan
# preset names it as
# $HIGHS_TSAN_INSTALL_DIR/lib/libhighs.a.
#
# The recipe is tests/tools/sanitizer/README.md's "The instrumented HiGHS": the
# same pinned source, this script's options (Release, static, PIC,
# BUILD_TESTING OFF, ZLIB OFF) with the ordinary build's cached options, the
# ubuntu-tsan preset's flags, and build-tsan's compilers -- GCC, so one TSan
# runtime is in the process; read from build-tsan's cache when it exists,
# /usr/bin/cc and /usr/bin/c++ otherwise. The ordinary prefix is not touched.
#
#   HIGHS_TSAN_INSTALL_DIR  the prefix (default ~/dev/vendor/install/highs-tsan)
#   HIGHS_TSAN_BUILD_DIR    the build tree (default <source>/build-pf-tsan)
if [ "$MODE" = "tsan" ]; then
  TSAN_INSTALL_DIR="${HIGHS_TSAN_INSTALL_DIR:-$HOME/dev/vendor/install/highs-tsan}"
  TSAN_BUILD_DIR="${HIGHS_TSAN_BUILD_DIR:-$SRC_DIR/build-pf-tsan}"
  TSAN_CACHE="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)/build-tsan/CMakeCache.txt"
  TSAN_CC="/usr/bin/cc"
  TSAN_CXX="/usr/bin/c++"
  if [ -f "$TSAN_CACHE" ]; then
    v="$(sed -n 's/^CMAKE_C_COMPILER:FILEPATH=//p' "$TSAN_CACHE")"; [ -n "$v" ] && TSAN_CC="$v"
    v="$(sed -n 's/^CMAKE_CXX_COMPILER:FILEPATH=//p' "$TSAN_CACHE")"; [ -n "$v" ] && TSAN_CXX="$v"
  fi
  if [ -f "$TSAN_INSTALL_DIR/include/highs/Highs.h" ] && [ -f "$TSAN_INSTALL_DIR/lib/libhighs.a" ]; then
    say "already installed at $TSAN_INSTALL_DIR (remove it to rebuild)"
    exit 0
  fi
  TSAN_CFLAGS="-fsanitize=thread -fno-omit-frame-pointer -g"
  TSAN_LDFLAGS="-fsanitize=thread -Wl,--copy-dt-needed-entries"
  say "configuring (static, PIC, Release, TSan; $TSAN_CC, $TSAN_CXX) -> $TSAN_BUILD_DIR"
  cmake -S "$SRC_DIR" -B "$TSAN_BUILD_DIR" -G "Unix Makefiles" \
        -DCMAKE_BUILD_TYPE=Release \
        -DBUILD_SHARED_LIBS=OFF \
        -DCMAKE_POSITION_INDEPENDENT_CODE=ON \
        -DBUILD_TESTING=OFF \
        -DZLIB=OFF \
        -DFAST_BUILD=ON -DHIGHSINT64=OFF -DHIGHS_NO_DEFAULT_THREADS=OFF \
        -DHIPO=OFF -DCUPDLP_GPU=OFF -DBUILD_CXX=ON -DBUILD_CXX_EXE=ON -DBUILD_EXAMPLES=ON \
        -DBUILD_SHARED_EXTRAS_LIB=ON \
        -DCMAKE_C_COMPILER="$TSAN_CC" -DCMAKE_CXX_COMPILER="$TSAN_CXX" \
        -DCMAKE_C_FLAGS="$TSAN_CFLAGS" -DCMAKE_CXX_FLAGS="$TSAN_CFLAGS" \
        -DCMAKE_EXE_LINKER_FLAGS="$TSAN_LDFLAGS" \
        -DCMAKE_SHARED_LINKER_FLAGS="$TSAN_LDFLAGS" \
        -DCMAKE_MODULE_LINKER_FLAGS="$TSAN_LDFLAGS" \
        -DCMAKE_INSTALL_PREFIX="$TSAN_INSTALL_DIR" >/dev/null || {
    echo "highs_vendor: configure (--tsan) failed" >&2; exit 1; }
  say "building -j$JOBS"
  cmake --build "$TSAN_BUILD_DIR" -j"$JOBS" >/dev/null || {
    echo "highs_vendor: build (--tsan) failed" >&2; exit 1; }
  say "installing -> $TSAN_INSTALL_DIR"
  cmake --install "$TSAN_BUILD_DIR" >/dev/null || {
    echo "highs_vendor: install (--tsan) failed" >&2; exit 1; }
  mkdir -p "$TSAN_INSTALL_DIR/share/highs"
  cp -f "$SRC_DIR/LICENSE.txt" "$TSAN_INSTALL_DIR/share/highs/LICENSE.txt" || {
    echo "highs_vendor: could not stage LICENSE.txt" >&2; exit 1; }
  [ -f "$TSAN_INSTALL_DIR/lib/libhighs.a" ] || {
    echo "highs_vendor: install produced no lib/libhighs.a" >&2; exit 1; }
  say "done."
  say "pin     : $HIGHS_TAG ($HIGHS_COMMIT)"
  say "archive : $TSAN_INSTALL_DIR/lib/libhighs.a"
  say ""
  say "The ubuntu-tsan preset reads it through (the build refuses a missing path):"
  say "  export HIGHS_TSAN_INSTALL_DIR=$TSAN_INSTALL_DIR"
  exit 0
fi

#*****************************************************************
#*  build + install                                              *
#*****************************************************************

if installed && [ "$MODE" != "rebuild" ]; then
  say "already installed at $INSTALL_DIR (pass --rebuild to force)"
  say "license: $INSTALL_DIR/share/highs/LICENSE.txt"
  exit 0
fi

# THE BUILD FLAGS, recorded here because the report has to quote them.
#   BUILD_SHARED_LIBS=OFF                 static
#   CMAKE_POSITION_INDEPENDENT_CODE=ON    PIC
#   CMAKE_BUILD_TYPE=Release              optimised; this is a solver
#   BUILD_TESTING=OFF                     upstream's own suite is not this
#                                         build's gate -- the math gate is
#   ZLIB=OFF                              drop an optional dependency the
#                                         adapter never exercises
say "configuring (static, PIC, Release) -> $BUILD_DIR"
cmake -S "$SRC_DIR" -B "$BUILD_DIR" \
      -DCMAKE_BUILD_TYPE=Release \
      -DBUILD_SHARED_LIBS=OFF \
      -DCMAKE_POSITION_INDEPENDENT_CODE=ON \
      -DBUILD_TESTING=OFF \
      -DZLIB=OFF \
      -DCMAKE_INSTALL_PREFIX="$INSTALL_DIR" >/dev/null || {
  echo "highs_vendor: configure failed" >&2; exit 1; }

say "building -j$JOBS"
cmake --build "$BUILD_DIR" -j"$JOBS" >/dev/null || {
  echo "highs_vendor: build failed" >&2; exit 1; }

say "installing -> $INSTALL_DIR"
cmake --install "$BUILD_DIR" >/dev/null || {
  echo "highs_vendor: install failed" >&2; exit 1; }

# The license travels with the install. An installed solver whose license text
# is only in a build tree somebody may delete is a release-boundary claim with
# no artifact behind it.
mkdir -p "$INSTALL_DIR/share/highs"
cp -f "$SRC_DIR/LICENSE.txt" "$INSTALL_DIR/share/highs/LICENSE.txt" || {
  echo "highs_vendor: could not stage LICENSE.txt" >&2; exit 1; }

installed || { echo "highs_vendor: install produced no libhighs.a/Highs.h" >&2; exit 1; }

say "done."
say "pin     : $HIGHS_TAG ($HIGHS_COMMIT)"
say "license : $INSTALL_DIR/share/highs/LICENSE.txt"
say ""
say "Add this to your environment (the build hard-requires it):"
say "  export HIGHS_INSTALL_DIR=\$HOME/dev/vendor/install/highs"
exit 0
