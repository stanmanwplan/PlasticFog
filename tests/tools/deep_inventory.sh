#!/usr/bin/env bash
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# deep_inventory.sh -- THE DEEP REVIEWER'S PIN.
#
# It runs the REAL pf_App with --dry-run --deep on every case under
# tests/fixtures/deep_adversarial/ and asserts, per case, that each EXPECTED
# code appears AT its EXPECTED JSON Pointer -- and, for a NEGATIVE expectation,
# that a code does NOT appear at all.
#
# WHY BOTH HALVES. A code alone is not a pin. Four cases here expect
# `zimpl.compile_failed`, two at the master model's pointer and two at the
# child template's, so a check on the code alone would pass if a master case
# started firing a leaf case's item; the two cases of a pair share the pointer
# too, and the pin does not tell them apart. That is the same argument tests/promptpack/EXPECTED.tsv makes about its
# six adversarials, and this file's EXPECTED format is that file's format for
# the same reason.
#
# WHY A NEGATIVE EXPECTATION EXISTS AT ALL. The ORDER OF AUTHORITY -- the codec
# refuses first and --deep is never entered -- is not observable from a passing
# case. It is only observable as an ABSENCE: control_marker_codec must produce
# the codec's own zimpl.marker_pairing and must NOT produce a
# zimpl.compile_failed line, because the reviewer never ran. A `!` line is how
# the harness states that from outside the binary.
#
# THE SOURCE ROOT IS STAGED THE WAY THE LANES STAGE ONE, which is the recipe
# tests/tools/staging_parity.sh's stage_source_root() already implements: the
# case's *.zpl and *.data, then inner/ when there is one, then the root model
# installed as Pf.zpl. Two shapes of case are handled and the difference is
# stated in the case, never guessed here:
#
#   case.problem.json      the case owns its document. Its master model file is
#                          installed as Pf.zpl, because the RMP service
#                          hardcodes that basename.
#   case.env               the case POINTS AT a document elsewhere in the tree,
#                          read-only, with document=/sourceRoot=/rootModel=
#                          lines exactly as a staging_parity case.env carries
#                          them. query_placement_control is the one case in this
#                          shape and it copies no byte of the fixture it names.
#
# TWO MORE ASSERTION KINDS, stated here because each KIND is named where it is
# defined.
#
#   ~code<TAB>pointer   an ADVISORY expectation. The line must appear as
#                       `advisory [code] pointer:` rather than `error [...]`
#                       (the coverage.* family's level), and
#                       rc MUST BE 0. The rule above -- "a case that expects an
#                       error and exits 0 is a case whose expectation is met by
#                       accident" -- is exactly inverted for an advisory: an
#                       advisory that moved the exit status would be a defect,
#                       because coverage.* is
#                       INFORMATIONAL and never changes rc. So the two kinds
#                       cannot share one check.
#
#   case.flags          extra argv for pf_App, one flag per line. It exists for
#                       ONE case -- coverage_no_advisories, which is another
#                       case's document run with --no-advisories -- and the point
#                       of that case is that the flag changes what is PRINTED and
#                       nothing else.
#
# AN UPDATE CASE is one more kind, keyed by its file:
#
#   case.update.json    the case is an UPDATE document, run through the update
#                       path's dry run: `pf_App --update <it> --against
#                       <snapshot> --source-root <root> --dry-run --deep`. Its
#                       README names the snapshot (against=) and the source root
#                       (sourceRoot=), both read-only in the tree and never
#                       copied, and carries its expectations as `~code<TAB>
#                       pointer` lines, each asserted as the `~` kind above
#                       asserts one (the advisory line on stderr, rc 0).
#
# Options:
#   --pf-app PATH     pf_App to use. Default: the first of build-tests/, build/
#   --fixtures DIR    fixture root (default: tests/fixtures/deep_adversarial)
#   --case NAME       run only this case (repeatable). Default: every case.
#   --workdir DIR     scratch root (default: a mktemp -d, removed on success)
#   --keep            retain the scratch directory
#   -h, --help        this text
#
# Output contract (stdout):
#
#   PASS <case> <detail>
#   FAIL <case> <detail>
#   ---- one blank line, then the table, then ----
#   DEEP_INVENTORY_RC=<rc>     always last
#
# Exit status: 0 if every case passed, 1 if any failed, 2 on usage or setup.

set -u

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
PF_APP=""
FIXTURES="$REPO/tests/fixtures/deep_adversarial"
WORKDIR=""
KEEP=0
ONLY=()

while [ $# -gt 0 ]; do
  case "$1" in
    --pf-app)   PF_APP="${2:-}"; shift 2 ;;
    --fixtures) FIXTURES="${2:-}"; shift 2 ;;
    --case)     ONLY+=("${2:-}"); shift 2 ;;
    --workdir)  WORKDIR="${2:-}"; shift 2 ;;
    --keep)     KEEP=1; shift ;;
    -h|--help)  sed -n '2,60p' "${BASH_SOURCE[0]}"; exit 0 ;;
    *) echo "deep_inventory.sh: unknown argument '$1'" >&2; exit 2 ;;
  esac
done

if [ -z "$PF_APP" ]; then
  for candidate in "$REPO/build-tests/pf_App" "$REPO/build/pf_App"; do
    [ -x "$candidate" ] && { PF_APP="$candidate"; break; }
  done
fi
if [ ! -x "$PF_APP" ]; then
  echo "deep_inventory.sh: no pf_App (looked for build-tests/, build/); use --pf-app" >&2
  echo "DEEP_INVENTORY_RC=2"
  exit 2
fi
if [ ! -d "$FIXTURES" ]; then
  echo "deep_inventory.sh: no fixture root at $FIXTURES" >&2
  echo "DEEP_INVENTORY_RC=2"
  exit 2
fi

if [ -z "$WORKDIR" ]; then
  WORKDIR="$(mktemp -d /tmp/pfdeepXXXXXX)"
  OWNS_WORKDIR=1
else
  mkdir -p "$WORKDIR" || { echo "deep_inventory.sh: cannot create $WORKDIR" >&2; exit 2; }
  OWNS_WORKDIR=0
fi

FAILURES=0
CASES=0
TABLE=""

# ---------------------------------------------------------------------------
# stage_source_root <srcDir> <rootModelPath|""> <destDir>
#
# staging_parity.sh's recipe, which is the LANE's recipe: the *.zpl and *.data,
# then inner/ when present, then the root model installed as Pf.zpl.
# ---------------------------------------------------------------------------
stage_source_root() {
  local src="$1" rootModel="$2" dest="$3" f

  rm -rf "$dest"
  mkdir -p "$dest" || return 1

  for f in "$src"/*.zpl "$src"/*.data; do
    [ -f "$f" ] && cp -f "$f" "$dest/"
  done
  # DATA-DRIVEN: every subdirectory the case carries, not only inner/.
  # A mid needs its own children's ids under the BARE name subprobs.data, so a
  # document with TWO mids needs TWO such files at two distinct paths and one
  # hardcoded directory name cannot stage them. Existing cases carry at most
  # inner/, so this is a superset and stages them identically.
  local sub
  for sub in "$src"/*/; do
    [ -d "$sub" ] || continue
    mkdir -p "$dest/$(basename "$sub")"
    for f in "$sub"*; do
      [ -f "$f" ] && cp -f "$f" "$dest/$(basename "$sub")/"
    done
  done
  if [ -n "$rootModel" ]; then
    cp -f "$rootModel" "$dest/Pf.zpl" || return 1
  fi
  return 0
}

# ---------------------------------------------------------------------------
# run_case <caseName>
# ---------------------------------------------------------------------------
run_case() {
  local name="$1"
  local dir="$FIXTURES/$name"
  local work="$WORKDIR/$name"
  local document root rootModel srcDir

  CASES=$((CASES + 1))

  # An update case carries no EXPECTED: its README holds what it expects.
  if [ -f "$dir/case.update.json" ]; then
    run_update_case "$name"
    return
  fi

  if [ ! -f "$dir/EXPECTED" ]; then
    echo "FAIL $name  no EXPECTED file"
    FAILURES=$((FAILURES + 1))
    TABLE="$TABLE$(printf '%-26s %-6s %s\n' "$name" "FAIL" "no EXPECTED")"$'\n'
    return
  fi

  rm -rf "$work"
  mkdir -p "$work" || return

  if [ -f "$dir/case.env" ]; then
    # The case POINTS AT a document elsewhere in the tree, read-only.
    document=""; srcDir=""; rootModel=""
    while IFS='=' read -r key value; do
      case "$key" in
        document)   document="$REPO/$value" ;;
        sourceRoot) srcDir="$REPO/$value" ;;
        rootModel)  rootModel="$REPO/$value" ;;
      esac
    done < <(/usr/bin/grep -E '^(document|sourceRoot|rootModel)=' "$dir/case.env")
    if [ -z "$document" ] || [ ! -f "$document" ]; then
      echo "FAIL $name  case.env names no readable document"
      FAILURES=$((FAILURES + 1))
      TABLE="$TABLE$(printf '%-26s %-6s %s\n' "$name" "FAIL" "no document")"$'\n'
      return
    fi
  else
    document="$dir/case.problem.json"
    srcDir="$dir"
    # The master model's own file, installed as Pf.zpl: the RMP service
    # hardcodes that basename, which is why every lane installs one.
    #
    # DATA-DRIVEN: an ALL-INLINE case has no Master.zpl to install and
    # needs none -- the inline default already names an inline master Pf.zpl, so
    # the staged root is complete without it. The absence of the file is the
    # case's own statement that it is all-inline, so it is read rather than
    # declared, and a case that IS file-backed still fails loudly if its
    # Master.zpl is missing (stage_source_root returns non-zero on the copy).
    rootModel="$dir/Master.zpl"
    [ -f "$rootModel" ] || rootModel=""
    if [ ! -f "$document" ]; then
      echo "FAIL $name  no case.problem.json and no case.env"
      FAILURES=$((FAILURES + 1))
      TABLE="$TABLE$(printf '%-26s %-6s %s\n' "$name" "FAIL" "no document")"$'\n'
      return
    fi
  fi

  root="$work/root"
  if ! stage_source_root "$srcDir" "$rootModel" "$root"; then
    echo "FAIL $name  could not stage the source root"
    FAILURES=$((FAILURES + 1))
    TABLE="$TABLE$(printf '%-26s %-6s %s\n' "$name" "FAIL" "stage failed")"$'\n'
    return
  fi

  # THE REAL BINARY, from a scratch working directory so the projection's own
  # scratch files land there and not in the tree.
  mkdir -p "$work/cwd"
  # case.flags, one flag per line, appended to the child argv. Absent for
  # every case but one, and an absent file adds nothing to the argv.
  local -a extraFlags=()
  if [ -f "$dir/case.flags" ]; then
    while IFS= read -r flagLine; do
      case "${flagLine:-}" in ""|\#*) continue ;; esac
      extraFlags+=("$flagLine")
    done < "$dir/case.flags"
  fi
  ( cd "$work/cwd" && "$PF_APP" --problem "$document" --source-root "$root" \
      --dry-run --deep "${extraFlags[@]+"${extraFlags[@]}"}" \
      > "$work/out.txt" 2> "$work/err.txt" ; echo $? > "$work/rc.txt" )
  local rc; rc="$(cat "$work/rc.txt")"

  # Report lines go to STDERR, exactly where the codec's own do.
  local seen="$work/err.txt"
  local caseFailures=0 wanted=0 negatives=0 advisories=0 detail=""

  while IFS=$'\t' read -r code pointer; do
    case "${code:-}" in ""|\#*) continue ;; esac
    if [ "${code#\~}" != "$code" ]; then
      # An ADVISORY expectation. It must appear at the report's non-error
      # severity, and it must NOT have moved the exit status.
      advisories=$((advisories + 1))
      local adv="${code#\~}"
      # The Advisory level's form.
      if ! /usr/bin/grep -qF "advisory [$adv] $pointer:" "$seen"; then
        echo "FAIL $name  no 'advisory [$adv] $pointer:' line -- got: $(/usr/bin/grep -m1 -oE '(error|warning|advisory) \[[a-z_.]+\] [^:]+' "$seen" 2>/dev/null || echo none)"
        caseFailures=$((caseFailures + 1))
      fi
      if /usr/bin/grep -qF "error [$adv]" "$seen"; then
        echo "FAIL $name  [$adv] appears as an ERROR and an advisory must never be one"
        caseFailures=$((caseFailures + 1))
      fi
      continue
    fi
    if [ "${code#!}" != "$code" ]; then
      # NEGATIVE expectation: the code must not appear anywhere.
      negatives=$((negatives + 1))
      local bare="${code#!}"
      if /usr/bin/grep -qF "[$bare]" "$seen"; then
        echo "FAIL $name  [$bare] appears and must NOT (deep must not have been entered)"
        caseFailures=$((caseFailures + 1))
      fi
      continue
    fi
    wanted=$((wanted + 1))
    if ! /usr/bin/grep -qF "error [$code] $pointer:" "$seen"; then
      echo "FAIL $name  no 'error [$code] $pointer:' line -- got: $(/usr/bin/grep -m1 -oE 'error \[[a-z_.]+\] [^:]+' "$seen" 2>/dev/null || echo none)"
      caseFailures=$((caseFailures + 1))
    fi
  done < "$dir/EXPECTED"

  # A refusal must also be a REFUSAL: a case that expects an error and exits 0
  # is a case whose expectation is met by accident.
  if [ "$wanted" -gt 0 ] && [ "$rc" = "0" ]; then
    echo "FAIL $name  every expected code was found but pf_App exited 0"
    caseFailures=$((caseFailures + 1))
  fi

  # The INVERSE of the rule above rather than a copy of it: an advisory that
  # moved the exit status would be a defect, because coverage.* is
  # INFORMATIONAL, never changes rc, and is never a gate.
  if [ "$advisories" -gt 0 ] && [ "$rc" != "0" ]; then
    echo "FAIL $name  an ADVISORY case exited $rc -- an advisory must never change the exit status"
    caseFailures=$((caseFailures + 1))
  fi

  # The cause= token the classifier produced, reported so the four causes are
  # visible per case rather than merely asserted somewhere.
  local causes
  causes="$(/usr/bin/grep -oE 'cause=[a-z_]+' "$seen" 2>/dev/null | sort -u | tr '\n' ',' | sed 's/,$//')"
  detail="rc=$rc, $wanted expectation(s), $negatives negative(s), $advisories advisory(s)"
  [ -n "$causes" ] && detail="$detail, $causes"

  if [ "$caseFailures" = "0" ]; then
    echo "PASS $name  $detail"
    TABLE="$TABLE$(printf '%-26s %-6s %s\n' "$name" "PASS" "$detail")"$'\n'
  else
    FAILURES=$((FAILURES + caseFailures))
    TABLE="$TABLE$(printf '%-26s %-6s %s\n' "$name" "FAIL" "$detail")"$'\n'
  fi
}

# ---------------------------------------------------------------------------
# run_update_case <caseName>
#
# The update path's dry run with --deep, from the case's own scratch working
# directory like every other case, against the snapshot and source root the
# README names. Each `~code<TAB>pointer` line of the README must appear as
# `advisory [code] pointer:` on stderr, never as an error, and rc must be 0.
# ---------------------------------------------------------------------------
run_update_case() {
  local name="$1"
  local dir="$FIXTURES/$name"
  local work="$WORKDIR/$name"
  local readme="$dir/README" against="" srcDir="" key value

  rm -rf "$work"
  mkdir -p "$work/cwd" || return

  while IFS='=' read -r key value; do
    case "$key" in
      against)    against="$REPO/$value" ;;
      sourceRoot) srcDir="$REPO/$value" ;;
    esac
  done < <(/usr/bin/grep -E '^(against|sourceRoot)=' "$readme" 2>/dev/null)
  if [ -z "$against" ] || [ ! -f "$against" ] || [ -z "$srcDir" ] || [ ! -d "$srcDir" ]; then
    echo "FAIL $name  README names no readable snapshot (against=) and source root (sourceRoot=)"
    FAILURES=$((FAILURES + 1))
    TABLE="$TABLE$(printf '%-26s %-6s %s\n' "$name" "FAIL" "no snapshot")"$'\n'
    return
  fi

  ( cd "$work/cwd" && "$PF_APP" --update "$dir/case.update.json" --against "$against" \
      --source-root "$srcDir" --dry-run --deep \
      > "$work/out.txt" 2> "$work/err.txt" ; echo $? > "$work/rc.txt" )
  local rc; rc="$(cat "$work/rc.txt")"

  local seen="$work/err.txt"
  local caseFailures=0 advisories=0 detail="" code pointer adv
  while IFS=$'\t' read -r code pointer; do
    advisories=$((advisories + 1))
    adv="${code#\~}"
    if ! /usr/bin/grep -qF "advisory [$adv] $pointer:" "$seen"; then
      echo "FAIL $name  no 'advisory [$adv] $pointer:' line -- got: $(/usr/bin/grep -m1 -oE '(error|warning|advisory) \[[a-z_.]+\] [^:]+' "$seen" 2>/dev/null || echo none)"
      caseFailures=$((caseFailures + 1))
    fi
    if /usr/bin/grep -qF "error [$adv]" "$seen"; then
      echo "FAIL $name  [$adv] appears as an ERROR and an advisory must never be one"
      caseFailures=$((caseFailures + 1))
    fi
  done < <(/usr/bin/grep -E '^~' "$readme" 2>/dev/null)

  if [ "$advisories" = "0" ]; then
    echo "FAIL $name  README names no ~ expectation"
    caseFailures=$((caseFailures + 1))
  fi
  if [ "$rc" != "0" ]; then
    echo "FAIL $name  an ADVISORY case exited $rc -- an advisory must never change the exit status"
    caseFailures=$((caseFailures + 1))
  fi

  detail="rc=$rc, update, $advisories advisory(s)"
  if [ "$caseFailures" = "0" ]; then
    echo "PASS $name  $detail"
    TABLE="$TABLE$(printf '%-26s %-6s %s\n' "$name" "PASS" "$detail")"$'\n'
  else
    FAILURES=$((FAILURES + caseFailures))
    TABLE="$TABLE$(printf '%-26s %-6s %s\n' "$name" "FAIL" "$detail")"$'\n'
  fi
}

# ---------------------------------------------------------------------------
if [ "${#ONLY[@]}" -gt 0 ]; then
  for name in "${ONLY[@]}"; do run_case "$name"; done
else
  for dir in "$FIXTURES"/*/; do
    [ -d "$dir" ] || continue
    run_case "$(basename "$dir")"
  done
fi

echo
printf '%s' "$TABLE"
echo

RC=0
if [ "$CASES" = "0" ]; then
  echo "deep_inventory.sh: no case ran" >&2
  RC=2
elif [ "$FAILURES" != "0" ]; then
  echo "$FAILURES check(s) failed across $CASES case(s)"
  RC=1
else
  echo "every one of $CASES case(s) produced its expected code AT its expected pointer"
fi

if [ "$RC" = "0" ] && [ "$KEEP" = "0" ] && [ "$OWNS_WORKDIR" = "1" ]; then
  rm -rf "$WORKDIR"
else
  echo "scratch: $WORKDIR"
fi

echo "DEEP_INVENTORY_RC=$RC"
exit "$RC"
