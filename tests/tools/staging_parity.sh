#!/usr/bin/env bash
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# staging_parity.sh -- byte-for-byte parity between what the runtime STAGES and
# the frozen goldens in tests/fixtures/staging_parity/.
#
# Where zimpl_parity.sh freezes the COMPILE (inputs -> artifacts), this freezes
# the STAGING: what the distribution decided each service should compile. The
# boundary between them is the pf_ZimplCompileRequest itself.
#
# TWO MODES, AND NEITHER READS THE OTHER'S OUTPUT. That is the design, not an
# accident: the goldens are captured from the runtime, independently of the code
# under test, and they are the anchor both sides are compared to.
#
#   --mode plan     pf_App --dry-run --dump-staging over the case's DOCUMENT.
#                   This is the PROJECTION side: the plan, run through the real
#                   binary, with no constellation, no socket and no solver.
#                   Registered as ctest pf_StagingParity.
#
#   --mode redump   the case's LANE, run under PF_ZIMPL_DUMP_DIR, its output
#                   reshaped into the goldens' <serviceId>_<role>/ form. This
#                   is the RUNTIME side, and it is what guards the two solver
#                   managers' own request assembly against drift.
#                   Registered as ctest pf_StagingRedump.
#
# A case is eligible for --mode plan when its case.env carries document=, and
# for --mode redump when it carries lane=. flat_pf002 has a lane and no
# document -- run_scenario.sh --scenario pf002 launches `pf_App --demo`, the
# built-in demonstration, so the generalized path never runs and there is nothing for a
# projection to project -- so it is SKIPPED by --mode plan, and the skip is
# printed rather than silent.
#
# THE STAGED SOURCE ROOT (--mode plan). case.env's sourceRoot= is DESCRIPTIVE:
# it says where the document's files live, and it contains no Pf.zpl. Every
# document names its root model "Pf.zpl" and the LANE is what installs one
# (run_nested.sh's Pf.zpl install and its siblings). So this harness does the
# same thing the lane does -- copy the fixture's models and data into a scratch
# root, then install rootModel= as Pf.zpl there -- and rootModel= exists in
# case.env for exactly this reason.
#
# Options:
#   --mode plan|redump   which side to run (default: plan)
#   --case NAME          run only this case (repeatable). Default: every case.
#   --pf-app PATH        pf_App to use in plan mode. Default: the first of
#                        build-tests/, build/ or PATH.
#   --fixtures DIR       fixture root (default: tests/fixtures/staging_parity)
#   --workdir DIR        scratch root (default: a mktemp -d, removed on success)
#   --keep               retain the scratch directory
#   -h, --help           this text
#
# Output contract (stdout):
#
#   PASS <case> <detail>
#   FAIL <case> <detail>
#   SKIP <case> <reason>
#   ---- one blank line, then the table, then ----
#   STAGING_PARITY_RC=<rc>     always last
#
# Exit status: 0 if every eligible case passed, 1 if any failed, 2 on usage or
# environment error. A SKIP does not fail the run.
#
# This file is ASCII with LF endings.

set -uo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
if [ -z "$REPO_ROOT" ]; then
  echo "staging_parity.sh: not inside a git work tree" >&2
  echo "STAGING_PARITY_RC=2"
  exit 2
fi

MODE="plan"
PF_APP=""
FIXTURES="$REPO_ROOT/tests/fixtures/staging_parity"
WORKROOT=""
KEEP=0
declare -a ONLY=()

usage() {
  sed -n '2,66p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'
}

while [ $# -gt 0 ]; do
  case "$1" in
    --mode)     MODE="${2:-}"; shift 2 ;;
    --case)     ONLY+=("${2:-}"); shift 2 ;;
    --pf-app)   PF_APP="${2:-}"; shift 2 ;;
    --fixtures) FIXTURES="${2:-}"; shift 2 ;;
    --workdir)  WORKROOT="${2:-}"; shift 2 ;;
    --keep)     KEEP=1; shift ;;
    -h|--help)  usage; exit 0 ;;
    *)
      echo "staging_parity.sh: unknown option '$1'" >&2
      echo "STAGING_PARITY_RC=2"
      exit 2 ;;
  esac
done

case "$MODE" in
  plan|redump) ;;
  *)
    echo "staging_parity.sh: --mode must be plan or redump, not '$MODE'" >&2
    echo "STAGING_PARITY_RC=2"
    exit 2 ;;
esac

if [ ! -d "$FIXTURES" ]; then
  echo "staging_parity.sh: fixture root not found: $FIXTURES" >&2
  echo "STAGING_PARITY_RC=2"
  exit 2
fi

if [ "$MODE" = plan ] && [ -z "$PF_APP" ]; then
  for candidate in \
    "$REPO_ROOT/build-tests/pf_App" \
    "$REPO_ROOT/build/pf_App" \
    "$(command -v pf_App 2>/dev/null)"
  do
    if [ -n "$candidate" ] && [ -x "$candidate" ]; then
      PF_APP="$candidate"
      break
    fi
  done
fi

if [ "$MODE" = plan ] && { [ -z "$PF_APP" ] || [ ! -x "$PF_APP" ]; }; then
  echo "staging_parity.sh: pf_App not found; build it or pass --pf-app" >&2
  echo "STAGING_PARITY_RC=2"
  exit 2
fi

# The binary is invoked from a scratch working directory, so a relative --pf-app
# would resolve against the wrong place and fail with 127.
if [ "$MODE" = plan ]; then
  case "$PF_APP" in
    /*) ;;
    *)  PF_APP="$(cd "$(dirname "$PF_APP")" && pwd)/$(basename "$PF_APP")" ;;
  esac
fi

if [ -z "$WORKROOT" ]; then
  WORKROOT="$(mktemp -d "${TMPDIR:-/tmp}/staging_parity.XXXXXX")" || {
    echo "staging_parity.sh: could not create a scratch directory" >&2
    echo "STAGING_PARITY_RC=2"
    exit 2
  }
  MADE_WORKROOT=1
else
  mkdir -p "$WORKROOT" || {
    echo "staging_parity.sh: could not create $WORKROOT" >&2
    echo "STAGING_PARITY_RC=2"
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
  echo "staging_parity.sh: no cases selected under $FIXTURES" >&2
  echo "STAGING_PARITY_RC=2"
  exit 2
fi

# read_key <case.env> <key>  -- the value of a plain KEY=VALUE line
read_key() {
  /usr/bin/sed -n "s/^$2=//p" "$1" | head -1
}

# ---------------------------------------------------------------------------
# stage_source_root <sourceRoot> <rootModel> <dest>
#
# What the lane does, in the same order: the fixture's models and data, then
# the inner/ directory when there is one, then the root model installed as
# Pf.zpl. Nothing else from the fixture reaches the document's resolver.
# ---------------------------------------------------------------------------
stage_source_root() {
  local src="$1" rootModel="$2" dest="$3" f

  mkdir -p "$dest" || return 1

  for f in "$src"/*.zpl "$src"/*.data; do
    [ -f "$f" ] && cp -f "$f" "$dest/"
  done
  if [ -d "$src/inner" ]; then
    mkdir -p "$dest/inner"
    for f in "$src/inner"/*; do
      [ -f "$f" ] && cp -f "$f" "$dest/inner/"
    done
  fi

  cp -f "$rootModel" "$dest/Pf.zpl" || return 1
  return 0
}

# ---------------------------------------------------------------------------
# reshape_dump <rawDir> <outDir>
#
# <serviceId>/m<moduleId>-c<seq>/ -> <serviceId>_<role>/, with role read from
# the unit's own request.txt. If one service produced more than one campaign
# directory the LOWEST seq is taken and the fact is reported, so a silent pick
# is impossible.
# ---------------------------------------------------------------------------
reshape_dump() {
  local raw="$1" out="$2" svcdir svc unit first n role note=""

  mkdir -p "$out" || return 1

  for svcdir in "$raw"/*/; do
    [ -d "$svcdir" ] || continue
    svc="$(basename "$svcdir")"
    n=0
    first=""
    for unit in "$svcdir"m*-c*/; do
      [ -f "$unit/request.txt" ] || continue
      n=$((n + 1))
      [ -z "$first" ] && first="$unit"
    done
    [ -n "$first" ] || continue
    if [ "$n" -gt 1 ]; then
      note="${note}service $svc produced $n campaign dirs, took $(basename "$first"); "
    fi
    role="$(read_key "$first/request.txt" role)"
    if [ -z "$role" ]; then
      note="${note}no role in $svc request.txt; "
      continue
    fi
    mkdir -p "$out/${svc}_${role}"
    cp -R "$first"/. "$out/${svc}_${role}/"
  done

  RESHAPE_NOTE="$note"
  return 0
}

# ---------------------------------------------------------------------------
# Run
# ---------------------------------------------------------------------------
declare -a RESULTS=()
failed=0

echo "mode     : $MODE"
[ "$MODE" = plan ] && echo "pf_App   : $PF_APP"
echo "fixtures : $FIXTURES"
echo "scratch  : $WORKROOT"
echo

for name in "${CASES[@]}"; do
  src="$FIXTURES/$name"
  env_file="$src/case.env"

  document="$(read_key "$env_file" document)"
  sourceRoot="$(read_key "$env_file" sourceRoot)"
  rootModel="$(read_key "$env_file" rootModel)"
  lane="$(read_key "$env_file" lane)"

  detail=""
  ok=1

  if [ "$MODE" = plan ]; then
    # flat_pf002's document= line is prose saying it has none; a real document
    # value is a path that exists under the tree.
    if [ -z "$document" ] || [ ! -f "$REPO_ROOT/$document" ]; then
      echo "SKIP $name  (legacy .ini lane, no document)"
      RESULTS+=("SKIP|$name|legacy .ini lane, no document")
      continue
    fi
    if [ -z "$rootModel" ] || [ ! -f "$REPO_ROOT/$rootModel" ]; then
      echo "FAIL $name  case.env rootModel= is missing or does not exist"
      RESULTS+=("FAIL|$name|case.env rootModel= missing")
      failed=1
      continue
    fi

    rm -rf "${WORKROOT:?}/$name"
    mkdir -p "$WORKROOT/$name/cwd"

    if ! stage_source_root "$REPO_ROOT/$sourceRoot" "$REPO_ROOT/$rootModel" \
                           "$WORKROOT/$name/root"; then
      echo "FAIL $name  could not stage the source root"
      RESULTS+=("FAIL|$name|could not stage the source root")
      failed=1
      continue
    fi

    # From a scratch working directory: the graph writer and the graph-map
    # round trip both drop temporary files beside the process.
    (
      cd "$WORKROOT/$name/cwd" || exit 2
      "$PF_APP" --problem "$REPO_ROOT/$document" \
                --source-root "$WORKROOT/$name/root" \
                --dry-run --dump-staging "$WORKROOT/$name/out" \
        > "$WORKROOT/$name/pf_app.out" 2> "$WORKROOT/$name/pf_app.err"
      echo $? > "$WORKROOT/$name/exit_status.txt"
    )
    rc="$(cat "$WORKROOT/$name/exit_status.txt" 2>/dev/null)"
    if [ "$rc" != 0 ]; then
      ok=0
      detail="${detail}pf_App --dry-run exited $rc; "
    fi
    outdir="$WORKROOT/$name/out"

  else
    if [ -z "$lane" ]; then
      echo "SKIP $name  (no lane)"
      RESULTS+=("SKIP|$name|no lane")
      continue
    fi

    rm -rf "${WORKROOT:?}/$name"
    mkdir -p "$WORKROOT/$name"

    # PF_ZIMPL_DUMP_DIR is applied PER INVOCATION and never exported: the
    # unset path is the state every campaign matrix run proves.
    (
      cd "$REPO_ROOT" || exit 2
      # shellcheck disable=SC2086
      env PF_ZIMPL_DUMP_DIR="$WORKROOT/$name/raw" $lane \
        > "$WORKROOT/$name/lane.out" 2>&1
      echo $? > "$WORKROOT/$name/exit_status.txt"
    )
    rc="$(cat "$WORKROOT/$name/exit_status.txt" 2>/dev/null)"
    if [ "$rc" != 0 ]; then
      ok=0
      detail="${detail}lane exited $rc; "
    fi

    RESHAPE_NOTE=""
    reshape_dump "$WORKROOT/$name/raw" "$WORKROOT/$name/out"
    [ -n "$RESHAPE_NOTE" ] && detail="${detail}${RESHAPE_NOTE}"
    outdir="$WORKROOT/$name/out"
  fi

  # The verdict: diff -r must print NOTHING.
  if [ ! -d "$outdir" ]; then
    ok=0
    detail="${detail}nothing was written; "
  else
    diffout="$(diff -r -x .gitkeep "$src/golden" "$outdir" 2>&1)"
    if [ -n "$diffout" ]; then
      ok=0
      detail="${detail}$(printf '%s' "$diffout" | wc -l) diff line(s); "
      printf '%s\n' "$diffout" | head -20 | sed 's/^/     /'
    fi
  fi

  if [ "$ok" = 1 ]; then
    units="$(ls -1 "$outdir" | wc -l)"
    files="$(find "$outdir" -type f | wc -l)"
    blocks="$(find "$outdir" -name blocks.txt | wc -l)"
    detail="$units unit(s), $files file(s), $blocks blocks.txt, byte-identical"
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
printf '%-6s %-18s %s\n' "RESULT" "CASE" "DETAIL"
printf '%-6s %-18s %s\n' "------" "------------------" "------"
for r in "${RESULTS[@]}"; do
  printf '%-6s %-18s %s\n' "${r%%|*}" "$(echo "$r" | cut -d'|' -f2)" "$(echo "$r" | cut -d'|' -f3-)"
done
echo

rc=0
[ "$failed" = 1 ] && rc=1

if [ "$KEEP" = 1 ] || [ "$rc" != 0 ]; then
  echo "scratch retained: $WORKROOT"
elif [ "$MADE_WORKROOT" = 1 ]; then
  rm -rf "${WORKROOT:?}"
fi

printf 'STAGING_PARITY_RC=%s\n' "$rc"
exit "$rc"
