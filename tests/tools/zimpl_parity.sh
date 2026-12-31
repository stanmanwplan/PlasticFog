#!/usr/bin/env bash
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# zimpl_parity.sh -- byte-for-byte parity between a Zimpl backend and the
# committed CLI golden outputs.
#
# The in-process Zimpl bridge replaces a fork/exec of the zimpl(1) binary. The
# only acceptance criterion that means anything is that it produces the SAME
# BYTES: pf_RmpService reads Pf.tbl to build the DIP block file and Pf.mps to
# build the master, so a one-character difference in a generated name is a
# silently wrong decomposition, not a cosmetic diff.
#
# This script is backend-agnostic. It stages a case's inputs into a scratch
# directory, runs the backend there, and compares what landed against
# tests/fixtures/zimpl_parity/<case>/golden. The backend is any command that
# accepts "<entry> <args>" in the working directory:
#
#   tests/tools/zimpl_parity.sh                        # CLI against its own goldens
#   tests/tools/zimpl_parity.sh --backend inprocess    # the in-process bridge
#   tests/tools/zimpl_parity.sh --backend cli          # the CLI through the facade
#   tests/tools/zimpl_parity.sh --case rmp_pf002 --keep
#
# With no --backend the harness runs `zimpl`, which is a self-check: the CLI
# must still reproduce the goldens it produced. Keep that check after the
# bridge lands -- it catches a vendor CLI upgrade that changes output silently.
#
# The two named backends run pf_ZimplParityTool, which drives one
# pf_ZimplCompiler backend per invocation. `inprocess` is the linked Zimpl
# front end; `cli` is the same facade fork/exec'ing zimpl(1), which is what the
# services do today. Both must reproduce the goldens byte for byte.
#
# Two assertions apply to the in-process backend only, and they are properties
# of compiling inside a service rather than in a throwaway process:
#
#   * stdout must be EMPTY for every case. The CLI prints a banner from main();
#     an in-process compile that printed anything would be printing into a
#     service's log.
#   * the golden stderr is NOT compared. Zimpl's diagnostics are captured and
#     returned as data, and the bridge adds a structured summary line, so the
#     bytes on stderr are deliberately not the CLI's. The stderr golden stays a
#     CLI-backend assertion.
#
# Options:
#   --backend CMD    command to run (default: zimpl). May contain arguments.
#                    The words `cli` and `inprocess` select pf_ZimplParityTool.
#   --tool PATH      pf_ZimplParityTool to use for those two backends.
#                    Default: the first of $PF_TEST_TOOLS_DIR (when set),
#                    build-tests/, build/ or $PATH.
#   --case NAME      run only this case (repeatable). Default: every case.
#   --fixtures DIR   fixture root (default: tests/fixtures/zimpl_parity)
#   --workdir DIR    scratch root (default: a mktemp -d, removed on success)
#   --keep           retain the scratch directory
#   --determinism    run each case TWICE and require the two runs to agree,
#                    in addition to comparing against the goldens
#   -h, --help       this text
#
# Output contract (stdout):
#
#   PASS <case> <detail>
#   FAIL <case> <detail>
#   ---- one blank line, then the table, then ----
#   ZIMPL_PARITY_RC=<rc>     always last
#
# Exit status: 0 if every case passed, 1 if any failed, 2 on usage or
# environment error.
#
# This file is ASCII with LF endings.

set -uo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
if [ -z "$REPO_ROOT" ]; then
  echo "zimpl_parity.sh: not inside a git work tree" >&2
  echo "ZIMPL_PARITY_RC=2"
  exit 2
fi

BACKEND="zimpl"
BACKEND_KIND="external"
TOOL=""
FIXTURES="$REPO_ROOT/tests/fixtures/zimpl_parity"
WORKROOT=""
KEEP=0
DETERMINISM=0
declare -a ONLY=()

usage() {
  sed -n '2,67p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'
}

while [ $# -gt 0 ]; do
  case "$1" in
    --backend)     BACKEND="${2:-}"; shift 2 ;;
    --tool)        TOOL="${2:-}"; shift 2 ;;
    --case)        ONLY+=("${2:-}"); shift 2 ;;
    --fixtures)    FIXTURES="${2:-}"; shift 2 ;;
    --workdir)     WORKROOT="${2:-}"; shift 2 ;;
    --keep)        KEEP=1; shift ;;
    --determinism) DETERMINISM=1; shift ;;
    -h|--help)     usage; exit 0 ;;
    *)
      echo "zimpl_parity.sh: unknown option '$1'" >&2
      echo "ZIMPL_PARITY_RC=2"
      exit 2 ;;
  esac
done

# The two named backends are pf_ZimplParityTool with a --backend switch. The
# tool is a build product, so it is looked for where this tree builds it before
# falling back to PATH; --tool overrides. $PF_TEST_TOOLS_DIR, when
# set, is searched first -- the test tools of another build.
case "$BACKEND" in
  cli|inprocess)
    BACKEND_KIND="$BACKEND"
    if [ -z "$TOOL" ]; then
      for candidate in \
        ${PF_TEST_TOOLS_DIR:+"$PF_TEST_TOOLS_DIR/pf_ZimplParityTool"} \
        "$REPO_ROOT/build-tests/pf_ZimplParityTool" \
        "$REPO_ROOT/build/pf_ZimplParityTool" \
        "$(command -v pf_ZimplParityTool 2>/dev/null)"
      do
        if [ -n "$candidate" ] && [ -x "$candidate" ]; then
          TOOL="$candidate"
          break
        fi
      done
    fi
    if [ -z "$TOOL" ] || [ ! -x "$TOOL" ]; then
      echo "zimpl_parity.sh: pf_ZimplParityTool not found (searched \$PF_TEST_TOOLS_DIR=${PF_TEST_TOOLS_DIR:-unset}, build-tests/, build/, PATH); build it or pass --tool" >&2
      echo "ZIMPL_PARITY_RC=2"
      exit 2
    fi
    BACKEND="$TOOL --backend $BACKEND_KIND"
    ;;
esac

if [ ! -d "$FIXTURES" ]; then
  echo "zimpl_parity.sh: fixture root not found: $FIXTURES" >&2
  echo "ZIMPL_PARITY_RC=2"
  exit 2
fi

# The backend may carry arguments, so resolve only its first word.
BACKEND_BIN="${BACKEND%% *}"
if ! command -v "$BACKEND_BIN" >/dev/null 2>&1 && [ ! -x "$BACKEND_BIN" ]; then
  echo "zimpl_parity.sh: backend not executable: $BACKEND_BIN" >&2
  echo "ZIMPL_PARITY_RC=2"
  exit 2
fi

if [ -z "$WORKROOT" ]; then
  WORKROOT="$(mktemp -d "${TMPDIR:-/tmp}/zimpl_parity.XXXXXX")" || {
    echo "zimpl_parity.sh: could not create a scratch directory" >&2
    echo "ZIMPL_PARITY_RC=2"
    exit 2
  }
  MADE_WORKROOT=1
else
  mkdir -p "$WORKROOT" || {
    echo "zimpl_parity.sh: could not create $WORKROOT" >&2
    echo "ZIMPL_PARITY_RC=2"
    exit 2
  }
  MADE_WORKROOT=0
fi

# ---------------------------------------------------------------------------
# Case discovery
# ---------------------------------------------------------------------------
declare -a CASES=()
for d in "$FIXTURES"/*/; do
  [ -f "$d/case.env" ] || continue
  name="$(basename "$d")"
  if [ "${#ONLY[@]}" -gt 0 ]; then
    keep=0
    for o in "${ONLY[@]}"; do [ "$o" = "$name" ] && keep=1; done
    [ "$keep" = 1 ] || continue
  fi
  CASES+=("$name")
done

if [ "${#CASES[@]}" -eq 0 ]; then
  echo "zimpl_parity.sh: no cases selected under $FIXTURES" >&2
  echo "ZIMPL_PARITY_RC=2"
  exit 2
fi

# ---------------------------------------------------------------------------
# run_once <case> <pass-number> -> populates $WORKROOT/<case>.<pass>
# ---------------------------------------------------------------------------
run_once() {
  local name="$1" pass="$2"
  local src="$FIXTURES/$name"
  local dst="$WORKROOT/$name.$pass"

  rm -rf "${dst:?}"
  mkdir -p "$dst" || return 2
  cp "$src/inputs/." -r "$dst/" 2>/dev/null || cp "$src/inputs"/* "$dst/" || return 2

  (
    cd "$dst" || exit 2
    # Word splitting of $BACKEND and $CASE_ARGS is deliberate: both are
    # command lines, not filenames.
    # shellcheck disable=SC2086
    $BACKEND $CASE_ENTRY $CASE_ARGS > stdout.txt 2> stderr.txt
    echo $? > exit_status.txt
  )
  return 0
}

# ---------------------------------------------------------------------------
# Run
# ---------------------------------------------------------------------------
declare -a RESULTS=()
failed=0

echo "backend  : $BACKEND"
echo "fixtures : $FIXTURES"
echo "scratch  : $WORKROOT"
echo

for name in "${CASES[@]}"; do
  src="$FIXTURES/$name"

  CASE_TITLE=""
  CASE_ENTRY=""
  CASE_ARGS=""
  CASE_OUTPUTS=""
  CASE_EXPECT_EXIT=0
  CASE_COMPARE_STDOUT=0
  CASE_COMPARE_STDERR=0
  CASE_EXPECT_NO_OUTPUT=""
  # shellcheck disable=SC1090
  . "$src/case.env"

  if [ -z "$CASE_ENTRY" ]; then
    echo "FAIL $name  case.env does not set CASE_ENTRY"
    RESULTS+=("FAIL|$name|case.env does not set CASE_ENTRY")
    failed=1
    continue
  fi

  if ! run_once "$name" 1; then
    echo "FAIL $name  could not stage the case"
    RESULTS+=("FAIL|$name|could not stage the case")
    failed=1
    continue
  fi
  dst="$WORKROOT/$name.1"

  detail=""
  ok=1

  # Exit status.
  got_exit="$(cat "$dst/exit_status.txt" 2>/dev/null)"
  want_exit="$CASE_EXPECT_EXIT"
  if [ -f "$src/golden/exit_status.txt" ]; then
    want_exit="$(tr -d '[:space:]' < "$src/golden/exit_status.txt")"
  fi
  if [ "$got_exit" != "$want_exit" ]; then
    ok=0
    detail="${detail}exit=$got_exit want=$want_exit; "
  fi

  # Declared output files, byte for byte.
  for f in $CASE_OUTPUTS; do
    if [ ! -f "$dst/$f" ]; then
      ok=0
      detail="${detail}$f not produced; "
      continue
    fi
    if [ ! -f "$src/golden/$f" ]; then
      ok=0
      detail="${detail}$f has no golden; "
      continue
    fi
    if ! cmp -s "$dst/$f" "$src/golden/$f"; then
      ok=0
      detail="${detail}$f differs; "
    fi
  done

  # Files that must NOT appear.
  for f in $CASE_EXPECT_NO_OUTPUT; do
    if [ -e "$dst/$f" ]; then
      ok=0
      detail="${detail}$f was written and should not have been; "
    fi
  done

  # Streams.
  #
  # The in-process backend is held to a different, stricter contract: nothing
  # on stdout at all, and its stderr is its own (captured diagnostics plus a
  # structured summary), so the CLI's stderr golden does not apply to it.
  if [ "$BACKEND_KIND" = inprocess ]; then
    if [ -s "$dst/stdout.txt" ]; then
      ok=0
      detail="${detail}stdout was not empty ($(wc -c < "$dst/stdout.txt") bytes); "
    fi
  elif [ "$CASE_COMPARE_STDERR" = 1 ]; then
    if ! cmp -s "$dst/stderr.txt" "$src/golden/stderr.txt"; then
      ok=0
      detail="${detail}stderr differs; "
    fi
  fi
  if [ "$CASE_COMPARE_STDOUT" = 1 ]; then
    if ! cmp -s "$dst/stdout.txt" "$src/golden/stdout.txt"; then
      ok=0
      detail="${detail}stdout differs; "
    fi
  fi

  # Optional second run: the backend must agree with itself.
  if [ "$DETERMINISM" = 1 ]; then
    if run_once "$name" 2; then
      if ! diff -r -q "$WORKROOT/$name.1" "$WORKROOT/$name.2" >/dev/null 2>&1; then
        ok=0
        detail="${detail}run 1 and run 2 disagree; "
      fi
    else
      ok=0
      detail="${detail}second run could not be staged; "
    fi
  fi

  if [ "$ok" = 1 ]; then
    n=0
    for f in $CASE_OUTPUTS; do n=$((n + 1)); done
    detail="$n output file(s) byte-identical, exit=$got_exit"
    if [ "$BACKEND_KIND" = inprocess ]; then
      detail="$detail, stdout empty"
      [ "$CASE_COMPARE_STDERR" = 1 ] && detail="$detail, stderr golden n/a (in-process)"
    else
      [ "$CASE_COMPARE_STDERR" = 1 ] && detail="$detail, stderr byte-identical"
    fi
    [ "$DETERMINISM" = 1 ] && detail="$detail, deterministic over 2 runs"
    echo "PASS $name  $detail"
    RESULTS+=("PASS|$name|$detail")
  else
    detail="${detail%; }"
    echo "FAIL $name  $detail"
    RESULTS+=("FAIL|$name|$detail")
    failed=1
  fi
done

# ---------------------------------------------------------------------------
# Table
# ---------------------------------------------------------------------------
echo
printf '%-6s %-14s %s\n' "RESULT" "CASE" "DETAIL"
printf '%-6s %-14s %s\n' "------" "--------------" "------"
for r in "${RESULTS[@]}"; do
  printf '%-6s %-14s %s\n' "${r%%|*}" "$(echo "$r" | cut -d'|' -f2)" "$(echo "$r" | cut -d'|' -f3-)"
done
echo

rc=0
[ "$failed" = 1 ] && rc=1

if [ "$KEEP" = 1 ] || [ "$rc" != 0 ]; then
  echo "scratch retained: $WORKROOT"
elif [ "$MADE_WORKROOT" = 1 ]; then
  rm -rf "${WORKROOT:?}"
fi

printf 'ZIMPL_PARITY_RC=%s\n' "$rc"
exit "$rc"
