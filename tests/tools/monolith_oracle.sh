#!/usr/bin/env bash
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# monolith_oracle.sh -- THE AGREEMENT PROTOCOL, over every recorded oracle.
#
# For each document in the tree that has a RECORDED ORACLE it runs the real
# pf_App with --dry-run --deep --monolith, compiles the assembled model with
# the tree's Zimpl, solves it with a CLI solver, and prints
#
#   <label>  oracle=<value> monolith=<value> agree=<yes|no> solver=<name>
#
# THE MONOLITH IS A STATUS FIRST. Each CLI solver's own
# status line is read -- CBC's `Result -` / `Optimal -` / `Problem is` lines,
# HiGHS's `Model status :` (LP) or `Status` (MIP) -- and `monolith=` is then
# exactly one of `<value>` (a PROVEN optimum, and only then a number),
# `infeasible`, `unbounded`, or `unknown` (the solver proved nothing: CBC's
# "infeasible or unbounded", a limit, an unreadable log). CBC's unbounded
# claims are read only on an LP with no integer column: on a MIP they speak of
# the relaxation, and HiGHS is asked instead. A document whose monolith has no
# optimum is compared by that WORD, never by a number the solver also printed:
# the line reads `monolith=infeasible`, `monolith=unbounded` or
# `monolith=unknown`, and never `monolith=<the number beside the status>`.
#
# NO CONSTELLATION, NO DDS, NO SOLVER MANAGER AND NO LANE. That is the point:
# the number this prints is obtained by a route that shares nothing with the
# distributed run but the document itself and the staging plan. A lane that
# agrees with itself proves nothing; a lane that agrees with an independently
# solved monolith -- the same status and the same optimum -- is evidence it
# decomposed the right problem, not a proof: a dropped row or a lost
# integrality can leave both equal. Four runtime
# limits were found exactly this way, by hand, and this script is that method
# stated once.
#
# WHAT AN `agree=no` MEANS. It is an AMBER ON THE ASSEMBLER first: the
# assembler is wrong until proven otherwise, and the oracle is never re-pinned
# to make it green. Only when the assembly has been checked by hand does an
# `agree=no` become what those four were -- a document defect or a runtime
# limit.
#
# ---------------------------------------------------------------- THE SKIP
#
# It needs a Zimpl binary and at least one CLI solver. On a machine with
# neither it SKIPS, prints WHY, and exits 77, which its registration reads as
# Skipped: a missing vendor binary is not a statement about this tree's
# arithmetic, and a test that went red for it would teach whoever reads it to
# ignore it, while one that passed would claim a check it did not make.
#
# ------------------------------------------------------------ WHAT IS ABSENT
#
# A document whose placements are QUERY, SPAWN or AUTO is not here, and the
# reason is not this script's: --monolith requires --deep, and --deep refuses
# an unresolved placement (placement.deep_requires_explicit) because a dry run
# mints placeholder service ids while the document's data is keyed by real
# ones. examples/Pf_002.problem.json, tests/fixtures/wb002/* and the pack's
# golden 10 are all in that class, and all three were MEASURED to be, not
# assumed.
#
# Options:
#   --pf-app PATH     pf_App to use. Default: the first of build-tests/, build/
#   --case NAME       run only this label (repeatable). Default: every one.
#   --except NAME     leave this label out (repeatable)
#   --document PATH   run ONE AD-HOC document instead of the inventory. This is
#                     what tests/e2e/run_document.sh --agree calls, so that the
#                     assemble/compile/solve step has ONE implementation in the
#                     tree rather than two that can drift.
#   --source-root DIR the ad-hoc document's source root, staged the lanes' way
#   --staged-root DIR the ad-hoc document's source root, ALREADY staged and used
#                     as it stands (what a lane that just ran already has)
#   --root-model PATH the file to install as Pf.zpl when staging one
#   --oracle VALUE    what to compare the ad-hoc document's monolith against
#   --label NAME      what to call the ad-hoc document in the output
#   --zimpl PATH      the Zimpl binary
#   --cbc PATH        the CBC binary
#   --highs PATH      the HiGHS binary
#   --workdir DIR     scratch root (default: a mktemp -d, removed at exit
#                     unless --keep)
#   --keep            retain the scratch directory, and print its path
#   -h, --help        this text
#
# Output contract (stdout):
#
#   PASS <label> <detail>
#   FAIL <label> <detail>
#   SKIP <label> <reason>
#   ---- one blank line, then the table, then ----
#   MONOLITH_ORACLE_RC=<rc>    always last
#
# Exit status: 0 if every document agreed (or the whole run skipped), 1 if any
# disagreed, 2 on usage or setup, 77 if every document it ran binds an engine
# this machine's runtime cannot execute (pf_App --dry-run --deep refuses it: an
# engine such as cuOpt that this host cannot load): such a row says SKIP, never
# FAIL, and a registration that runs only such rows is Skipped by ctest.

set -u

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
PF_APP=""
WORKDIR=""
KEEP=0
ZIMPL=""
CBC=""
HIGHS=""
ONLY=()
EXCEPT=()
RUNTIME_SKIPS=0
AD_HOC_DOCUMENT=""
AD_HOC_SOURCE_ROOT=""
AD_HOC_STAGED_ROOT=""
AD_HOC_ROOT_MODEL="-"
AD_HOC_ORACLE=""
AD_HOC_LABEL="adhoc"
PRESTAGED_ROOT=""

# The tolerance: RELATIVE to the oracle, 1e-6 with a 1e-9
# floor -- |monolith - oracle| <= max(1e-6 * |oracle|, 1e-9) -- the rule
# run_document.sh, assert_document.sh and tests/tools/bhs/run_config.sh apply.
# An absolute 0.005 would say yes to 6e-7 against 5e-7.

while [ $# -gt 0 ]; do
  case "$1" in
    --pf-app)  PF_APP="${2:-}"; shift 2 ;;
    --case)    ONLY+=("${2:-}"); shift 2 ;;
    --except)  EXCEPT+=("${2:-}"); shift 2 ;;
    --zimpl)   ZIMPL="${2:-}"; shift 2 ;;
    --cbc)     CBC="${2:-}"; shift 2 ;;
    --highs)   HIGHS="${2:-}"; shift 2 ;;
    --workdir) WORKDIR="${2:-}"; shift 2 ;;
    --document)    AD_HOC_DOCUMENT="${2:-}"; shift 2 ;;
    --source-root) AD_HOC_SOURCE_ROOT="${2:-}"; shift 2 ;;
    --staged-root) AD_HOC_STAGED_ROOT="${2:-}"; shift 2 ;;
    --root-model)  AD_HOC_ROOT_MODEL="${2:-}"; shift 2 ;;
    --oracle)      AD_HOC_ORACLE="${2:-}"; shift 2 ;;
    --label)       AD_HOC_LABEL="${2:-}"; shift 2 ;;
    --keep)    KEEP=1; shift ;;
    -h|--help) sed -n '2,62p' "${BASH_SOURCE[0]}"; exit 0 ;;
    *) echo "monolith_oracle.sh: unknown argument '$1'" >&2; exit 2 ;;
  esac
done

#---------------------------------------------------------------------------
# THE INVENTORY.  label | document | sourceRoot | rootModel | oracle
#
# Paths are repo-relative. rootModel `-` means the document's root master is
# INLINE and no Pf.zpl is installed, which is the inline default and what every
# all-inline fixture and every pack golden relies on.
#
# The oracle column is READ FROM SOMEWHERE ELSE IN THE TREE in every case --
# an assert script's ORACLE/ORACLE_OBJ, or the golden's own
# problem.metadata.expectedObjective -- and is transcribed here rather than
# invented. docs/design/monolith_oracle.md s4 carries the citation per row.
#---------------------------------------------------------------------------
INVENTORY="$(cat <<'ROWS'
pfi001|tests/fixtures/pfi001/Pfi_001.problem.json|tests/fixtures/pfi001|-|8.0
pf003m|tests/fixtures/pf003m/Pf_003.problem.json|tests/fixtures/pf003m|tests/fixtures/pf003m/Pf_003.zpl|5.0
pf003m_scopes|tests/fixtures/pf003m/Pf_003_scopes.problem.json|tests/fixtures/pf003m|tests/fixtures/pf003m/Pf_003.zpl|5.0
pf004b|tests/fixtures/pf004b/Pf_004b.problem.json|tests/fixtures/pf004b|tests/fixtures/pf004b/Pf_004b.zpl|40.0
pf005x|tests/fixtures/pf005x/Pf_005x.problem.json|tests/fixtures/pf005x|tests/fixtures/pf005x/Pf_005x.zpl|5.0
pfe001|tests/fixtures/pfe001/Pf_e001.problem.json|tests/fixtures/pfe001|tests/fixtures/pfe001/Pf_e001.zpl|6.0
pfe001_mixed|tests/fixtures/pfe001/Pf_e001_mixed.problem.json|tests/fixtures/pfe001|tests/fixtures/pfe001/Pf_e001.zpl|6.0
pfe001_defaults|tests/fixtures/pfe001/Pf_e001_defaults.problem.json|tests/fixtures/pfe001|tests/fixtures/pfe001/Pf_e001.zpl|6.0
pfe001_certify|tests/fixtures/pfe001/Pf_ecert_certify.problem.json|tests/fixtures/pfe001|tests/fixtures/pfe001/Pf_e001.zpl|6.0
pfe004h|tests/fixtures/pfe004h/Pf_e004h.problem.json|tests/fixtures/pfe004h|tests/fixtures/pfe004h/Pf_e004h.zpl|40.0
pfe004h_fallback|tests/fixtures/pfe004h/Pf_e005c_fallback.problem.json|tests/fixtures/pfe004h|tests/fixtures/pfe004h/Pf_e004h.zpl|40.0
pfe006|tests/fixtures/pfe006/Pf_e006.problem.json|tests/fixtures/pfe006|tests/fixtures/pfe006/Pf_e006.zpl|-61.0
pfe006_farm|tests/fixtures/pfe006/Pf_e006_farm.problem.json|tests/fixtures/pfe006|tests/fixtures/pfe006/Pf_e006.zpl|-61.0
pfe006_debt|tests/fixtures/pfe006/Pf_e006_debt.problem.json|tests/fixtures/pfe006|tests/fixtures/pfe006/Pf_e006.zpl|-61.0
pfe006_sampled|tests/fixtures/pfe006/Pf_e006_sampled.problem.json|tests/fixtures/pfe006|tests/fixtures/pfe006/Pf_e006.zpl|-61.0
pfe006_escalate|tests/fixtures/pfe006/Pf_e006_escalate.problem.json|tests/fixtures/pfe006|tests/fixtures/pfe006/Pf_e006.zpl|-61.0
wb001|tests/fixtures/wb001/Wb_001.problem.json|tests/fixtures/wb001|-|5.0
wb003_repeat|tests/fixtures/wb003/Wb_003_repeat.problem.json|tests/fixtures/wb003|-|5.0
wb003_continuous|tests/fixtures/wb003/Wb_003_continuous.problem.json|tests/fixtures/wb003|-|5.0
wb003_logs|tests/fixtures/wb003/Wb_003_logs.problem.json|tests/fixtures/wb003|-|5.0
wb003_scopes|tests/fixtures/wb003/Wb_003_scopes.problem.json|tests/fixtures/wb003|-|5.0
golden1_flat_dw|promptpack/examples/natural_language/flat_dw/document.json|promptpack/examples/natural_language/flat_dw|-|11.0
golden2_math_form|promptpack/examples/mathematical_form/flat_dw/document.json|promptpack/examples/mathematical_form/flat_dw|-|9.0
golden3_nested_price|promptpack/examples/natural_language/nested_price/document.json|promptpack/examples/natural_language/nested_price|-|6.0
golden4_flat_benders|promptpack/examples/natural_language/flat_benders/document.json|promptpack/examples/natural_language/flat_benders|-|17.0
golden5_foreign_aml|promptpack/examples/foreign_aml/flat_benders/document.json|promptpack/examples/foreign_aml/flat_benders|-|18.0
golden6_mixed|promptpack/examples/natural_language/mixed/document.json|promptpack/examples/natural_language/mixed|-|7.0
golden7_legacy_zimpl|promptpack/examples/legacy_zimpl/flat_dw/document.json|promptpack/examples/legacy_zimpl/flat_dw|-|14.0
golden8_update_applied|promptpack/examples/patch/flat_dw_update/applied.document.json|promptpack/examples/patch/flat_dw_update|-|10.0
golden9_flat_dw_engines|promptpack/examples/natural_language/flat_dw_engines/document.json|promptpack/examples/natural_language/flat_dw_engines|-|19.0
known_limit_benders_stall|tests/fixtures/known_limit_benders_aggregate_stall/case.problem.json|tests/fixtures/known_limit_benders_aggregate_stall|-|17.0
known_limit_dw_four_leaves|tests/fixtures/known_limit_dw_four_leaves/case.problem.json|tests/fixtures/known_limit_dw_four_leaves|-|19.0
known_limit_mid_infeasible|tests/fixtures/known_limit_mid_infeasible_mode/case.problem.json|tests/fixtures/known_limit_mid_infeasible_mode|-|6.0
known_limit_mid_inner_resource|tests/fixtures/known_limit_mid_inner_resource_infeasible/case.problem.json|tests/fixtures/known_limit_mid_inner_resource_infeasible|-|7.0
ROWS
)"

#---------------------------------------------------------------------------
# The binaries.  Explicit flag, then the environment, then PATH, then the
# vendor install roots this tree's own vendoring scripts use.
#---------------------------------------------------------------------------
find_tool() {
  local given="$1" envvar="$2" name="$3"; shift 3
  if [ -n "$given" ]; then printf '%s' "$given"; return 0; fi
  if [ -n "${!envvar:-}" ]; then printf '%s' "${!envvar}"; return 0; fi
  local onpath; onpath="$(command -v "$name" 2>/dev/null || true)"
  if [ -n "$onpath" ]; then printf '%s' "$onpath"; return 0; fi
  local candidate
  for candidate in "$@"; do
    [ -x "$candidate" ] && { printf '%s' "$candidate"; return 0; }
  done
  return 0
}

ZIMPL="$(find_tool "$ZIMPL" PF_ZIMPL_BIN zimpl \
  "$HOME/dev/vendor/install/zimpl/bin/zimpl" \
  "$HOME/dev/vendor/install/zimpl-lib/bin/zimpl")"
CBC="$(find_tool "$CBC" PF_CBC_BIN cbc \
  "${COIN_OR_ROOT:-/nonexistent}/bin/cbc" \
  "${COIN_OR_INSTALL_DIR:-/nonexistent}/bin/cbc" \
  "$HOME/dev/vendor/install/coin-or/bin/cbc")"
HIGHS="$(find_tool "$HIGHS" PF_HIGHS_BIN highs \
  "$HOME/dev/vendor/install/highs/bin/highs")"

[ -x "$ZIMPL" ] || ZIMPL=""
[ -x "$CBC" ]   || CBC=""
[ -x "$HIGHS" ] || HIGHS=""

if [ -z "$PF_APP" ]; then
  for candidate in "$REPO/build-tests/pf_App" "$REPO/build/pf_App"; do
    [ -x "$candidate" ] && { PF_APP="$candidate"; break; }
  done
fi
if [ ! -x "$PF_APP" ]; then
  echo "monolith_oracle.sh: no pf_App (looked for build-tests/, build/); use --pf-app" >&2
  echo "MONOLITH_ORACLE_RC=2"
  exit 2
fi
# Every case runs from a scratch working directory, so a relative --pf-app
# would resolve against that directory and not against the caller's.
PF_APP="$(cd "$(dirname "$PF_APP")" && pwd)/$(basename "$PF_APP")"
for tool in ZIMPL CBC HIGHS; do
  path="${!tool}"
  [ -n "$path" ] || continue
  case "$path" in
    /*) ;;
    *) printf -v "$tool" '%s' "$(cd "$(dirname "$path")" && pwd)/$(basename "$path")" ;;
  esac
done

if [ -z "$ZIMPL" ] || { [ -z "$CBC" ] && [ -z "$HIGHS" ]; }; then
  echo "SKIP monolith_oracle  the agreement protocol needs a Zimpl binary and at"
  echo "SKIP monolith_oracle  least one CLI solver, and this machine has"
  echo "SKIP monolith_oracle    zimpl=${ZIMPL:-<not found>}"
  echo "SKIP monolith_oracle    cbc=${CBC:-<not found>}"
  echo "SKIP monolith_oracle    highs=${HIGHS:-<not found>}"
  echo "SKIP monolith_oracle  Pass --zimpl/--cbc/--highs, or set PF_ZIMPL_BIN,"
  echo "SKIP monolith_oracle  PF_CBC_BIN, PF_HIGHS_BIN. A missing vendor binary is"
  echo "SKIP monolith_oracle  not a statement about this tree's arithmetic."
  echo
  echo "MONOLITH_ORACLE_RC=77"
  exit 77
fi

if [ -z "$WORKDIR" ]; then
  WORKDIR="$(mktemp -d /tmp/pfmonoXXXXXX)"
  OWNS_WORKDIR=1
  trap '[ "$KEEP" = 0 ] && rm -rf "$WORKDIR"' EXIT
else
  mkdir -p "$WORKDIR" || { echo "monolith_oracle.sh: cannot create $WORKDIR" >&2; exit 2; }
  OWNS_WORKDIR=0
fi

echo "INFO  zimpl=$ZIMPL"
[ -n "$CBC" ]   && echo "INFO  cbc=$CBC"
[ -n "$HIGHS" ] && echo "INFO  highs=$HIGHS"

FAILURES=0
CASES=0
TABLE=""

#---------------------------------------------------------------------------
# stage_source_root <srcDir> <rootModelPath|""> <destDir>
#
# deep_inventory.sh's recipe, which is staging_parity.sh's, which is the
# LANE's: the *.zpl and *.data, then every subdirectory the case carries, then
# the root model installed as Pf.zpl.
#---------------------------------------------------------------------------
stage_source_root() {
  local src="$1" rootModel="$2" dest="$3" f sub

  rm -rf "$dest"
  mkdir -p "$dest" || return 1
  for f in "$src"/*.zpl "$src"/*.data; do
    [ -f "$f" ] && cp -f "$f" "$dest/"
  done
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

#---------------------------------------------------------------------------
# THE SOLVE: BOTH SOLVERS WHEN BOTH ARE PRESENT, and the first one that PROVES
# a status (CBC, then HiGHS) is what is reported -- the second is a cross-check
# and a disagreement between them is reported as its own failure, because two
# solvers disagreeing about one LP is a statement about the file rather than
# about the tree.
#
# status_of <solverLog> <cbc|highs> <lpFile>  ->  optimal|infeasible|unbounded|unknown
# objective_of <solverLog> <cbc|highs>        ->  the value, read ONLY when the
#                                                 status is optimal
#---------------------------------------------------------------------------
status_of() {
  local out="$1" kind="$2" lp="$3" word
  if [ "$kind" = cbc ]; then
    if /usr/bin/grep -a -q -E '^(Result - Optimal solution found|Optimal - objective value)' "$out"; then
      echo optimal
    elif /usr/bin/grep -a -q -E '^(Result - (Linear relaxation infeasible|Problem proven infeasible)|Problem is infeasible|Primal infeasible - objective value)' "$out"; then
      echo infeasible
    elif /usr/bin/grep -a -q -E '^(Result - Linear relaxation unbounded|Problem is unbounded|Dual infeasible - objective value)' "$out" \
         && ! /usr/bin/grep -a -q -i -E '^[[:space:]]*(general|generals|integer|integers|binary|binaries)[[:space:]]*$' "$lp"; then
      echo unbounded
    else
      echo unknown
    fi
  else
    word="$(sed -n -E 's/^Model status[[:space:]]*:[[:space:]]*(.*[^[:space:]])[[:space:]]*$/\1/p;'\
's/^[[:space:]]+Status[[:space:]]+(.*[^[:space:]])[[:space:]]*$/\1/p' "$out" | head -1)"
    case "$word" in
      Optimal)    echo optimal ;;
      Infeasible) echo infeasible ;;
      Unbounded)  echo unbounded ;;
      *)          echo unknown ;;
    esac
  fi
}

objective_of() {
  local out="$1" kind="$2"
  if [ "$kind" = cbc ]; then
    sed -n -E 's/^Objective value:[[:space:]]+([-0-9.eE+]+).*/\1/p;'\
's/^Optimal - objective value[[:space:]]+([-0-9.eE+]+).*/\1/p' "$out" | head -1
  else
    sed -n -E 's/^[[:space:]]+([-0-9.eE+]+) \(objective\).*/\1/p;'\
's/^Objective value[[:space:]]*:[[:space:]]*([-0-9.eE+]+).*/\1/p' "$out" | head -1
  fi
}

within_tolerance() {
  # finite numbers only: an infinite reference would take any value within an infinite tolerance
  python3 -c "
import math, sys
try:
    run, ref = float('$1'), float('$2')
    sys.exit(0 if math.isfinite(run) and math.isfinite(ref)
                  and abs(run - ref) <= max(1e-6 * abs(ref), 1e-9) else 1)
except Exception:
    sys.exit(1)" 2>/dev/null
}

# CBC prints its objective with eight decimals: where the tolerance against a reference is finer than that print
# (|reference| below 1e-2), CBC's number cannot decide the comparison. resolvable_by_print <reference>
resolvable_by_print() {
  python3 -c "
import sys
try:
    sys.exit(0 if max(1e-6 * abs(float('$1')), 1e-9) >= 1e-8 else 1)
except Exception:
    sys.exit(1)" 2>/dev/null
}

pf_cbc_print_contains() {
  python3 - "$1" "$2" <<'PY'
import decimal as pf_decimal
import sys as pf_sys
try:
    pf_printed = pf_decimal.Decimal(pf_sys.argv[1])
    pf_precise = pf_decimal.Decimal(pf_sys.argv[2])
    pf_valid = pf_printed.is_finite() and pf_precise.is_finite()
    pf_sys.exit(0 if pf_valid and abs(pf_printed - pf_precise)
                   <= pf_decimal.Decimal("0.000000005") else 1)
except (pf_decimal.InvalidOperation, ValueError):
    pf_sys.exit(1)
PY
}

run_case() {
  local label="$1" document="$2" srcDir="$3" rootModel="$4" oracle="$5"
  local work="$WORKDIR/$label"

  CASES=$((CASES + 1))
  rm -rf "$work"; mkdir -p "$work/mono" "$work/cwd" || return

  if [ -n "$PRESTAGED_ROOT" ]; then
    # A lane that has just run already staged this document's source root, and
    # re-staging it would judge a DIFFERENT directory than the one the run used.
    ln -sfn "$PRESTAGED_ROOT" "$work/root" 2>/dev/null || cp -a "$PRESTAGED_ROOT" "$work/root"
  else
    local rm_arg=""
    [ "$rootModel" != "-" ] && rm_arg="$rootModel"
    if ! stage_source_root "$srcDir" "$rm_arg" "$work/root"; then
      echo "FAIL $label  could not stage the source root"
      FAILURES=$((FAILURES + 1))
      TABLE="$TABLE$(printf '%-32s %-6s %s\n' "$label" "FAIL" "stage failed")"$'\n'
      return
    fi
  fi

  ( cd "$work/cwd" && "$PF_APP" --problem "$document" \
      --source-root "$work/root" --dry-run --deep \
      --monolith "$work/mono/monolith.zpl" \
      > "$work/app.out" 2> "$work/app.err" ; echo $? > "$work/app.rc" )
  local rc; rc="$(cat "$work/app.rc")"
  if [ "$rc" = 4 ] && grep -q 'the current runtime cannot execute every feature it uses' "$work/app.err"; then
    echo "SKIP $label  this machine's runtime cannot execute an engine the document binds (pf_App --dry-run --deep refuses it here)"
    RUNTIME_SKIPS=$((RUNTIME_SKIPS + 1))
    TABLE="$TABLE$(printf '%-32s %-6s %s\n' "$label" "SKIP" "the runtime cannot execute its engine")"$'\n'
    return
  fi
  if [ "$rc" != 0 ] || [ ! -f "$work/mono/monolith.zpl" ]; then
    echo "FAIL $label  pf_App --monolith exited $rc: $(head -2 "$work/app.err" | tr '\n' ' ')"
    FAILURES=$((FAILURES + 1))
    TABLE="$TABLE$(printf '%-32s %-6s %s\n' "$label" "FAIL" "assembler rc=$rc")"$'\n'
    return
  fi

  if ! ( cd "$work/mono" && "$ZIMPL" -t lp -o m monolith.zpl > zimpl.out 2>&1 ) \
     || [ ! -f "$work/mono/m.lp" ]; then
    echo "FAIL $label  the assembled monolith did not compile: $(tail -3 "$work/mono/zimpl.out" | tr '\n' ' ')"
    FAILURES=$((FAILURES + 1))
    TABLE="$TABLE$(printf '%-32s %-6s %s\n' "$label" "FAIL" "zimpl refused the monolith")"$'\n'
    return
  fi

  # Each solver's answer is its STATUS, and a value only beside `optimal`.
  local cbcStatus="" cbcValue="" highsStatus="" highsValue=""
  if [ -n "$CBC" ]; then
    ( cd "$work/mono" && "$CBC" m.lp solve solu /dev/null > cbc.out 2>&1; echo $? > cbc.rc )
    cbcStatus="$(status_of "$work/mono/cbc.out" cbc "$work/mono/m.lp")"
    # a solver that did not end with status 0 proved nothing, whatever its log says
    [ "$(cat "$work/mono/cbc.rc" 2>/dev/null)" = 0 ] || cbcStatus=unknown
    [ "$cbcStatus" = optimal ] && cbcValue="$(objective_of "$work/mono/cbc.out" cbc)"
    [ "$cbcStatus" = optimal ] && [ -z "$cbcValue" ] && cbcStatus=unknown
  fi
  if [ -n "$HIGHS" ]; then
    ( cd "$work/mono" && printf 'mip_rel_gap = 0\nmip_abs_gap = 0\n' > highs.opt && "$HIGHS" --options_file highs.opt m.lp > highs.out 2>&1; echo $? > highs.rc )
    highsStatus="$(status_of "$work/mono/highs.out" highs "$work/mono/m.lp")"
    [ "$(cat "$work/mono/highs.rc" 2>/dev/null)" = 0 ] || highsStatus=unknown
    [ "$highsStatus" = optimal ] && highsValue="$(objective_of "$work/mono/highs.out" highs)"
    [ "$highsStatus" = optimal ] && [ -z "$highsValue" ] && highsStatus=unknown
  fi

  # `value` is what monolith= prints: the proven optimum, or the status word.
  local value="" solver="" second="" secondName="" secondStatus=""
  if [ -n "$CBC" ] && [ "$cbcStatus" != unknown ]; then
    solver=cbc
    value="$cbcStatus"; [ "$cbcStatus" = optimal ] && value="$cbcValue"
    if [ -n "$HIGHS" ] && [ "$highsStatus" != unknown ]; then
      secondName=highs; secondStatus="$highsStatus"
      second="$highsStatus"; [ "$highsStatus" = optimal ] && second="$highsValue"
    fi
  elif [ -n "$HIGHS" ] && [ "$highsStatus" != unknown ]; then
    solver=highs
    value="$highsStatus"; [ "$highsStatus" = optimal ] && value="$highsValue"
  else
    # Neither solver proved anything. That is a status too, and it is printed
    # as one: the lane's comparison turns it into agree=unproven.
    solver=cbc; [ -z "$CBC" ] && solver=highs
    value=unknown
  fi

  if [ -n "$secondName" ] && [ "$secondStatus" != "$cbcStatus" ]; then
    echo "FAIL $label  $solver=$value and $secondName=$second disagree on ONE lp file"
    FAILURES=$((FAILURES + 1))
    TABLE="$TABLE$(printf '%-32s %-6s %s\n' "$label" "FAIL" "solvers disagree")"$'\n'
    return
  fi
  local pf_solver_values_agree=1
  if [ -n "$secondName" ] && [ "$secondStatus" = optimal ]; then
    if resolvable_by_print "$value"; then
      within_tolerance "$second" "$value" || pf_solver_values_agree=0
    else
      pf_cbc_print_contains "$value" "$second" || pf_solver_values_agree=0
    fi
  fi
  if [ "$pf_solver_values_agree" != 1 ]; then
    echo "FAIL $label  $solver=$value and $secondName=$second disagree on ONE lp file"
    FAILURES=$((FAILURES + 1))
    TABLE="$TABLE$(printf '%-32s %-6s %s\n' "$label" "FAIL" "solvers disagree")"$'\n'
    return
  fi

  # Select a value whose printed precision can support the comparison, including an ad-hoc caller's later one.
  if [ "$solver" = cbc ] && [ "$cbcStatus" = optimal ] && ! resolvable_by_print "${oracle:-$value}"; then
    if [ "$secondName" = highs ] && [ "$secondStatus" = optimal ]; then
      value="$second"; solver=highs
    else
      value=unknown
    fi
  fi

  if [ -z "$oracle" ]; then
    # AD-HOC MODE WITH NOTHING TO COMPARE AGAINST. The caller wanted the
    # NUMBER, not a verdict, and inventing one would be worse than saying so.
    echo "PASS $label  monolith=$value solver=$solver (no oracle given)"
    TABLE="$TABLE$(printf '%-32s %-6s %s\n' "$label" "PASS" "monolith=$value solver=$solver")"$'\n'
    return
  fi

  # THE MONOLITH'S STATUS FIRST: a proven optimum is compared by
  # number, a status word by word, and `unknown` proves nothing either way.
  local agree=no
  case "$value" in
    unknown)               agree=unproven ;;
    infeasible|unbounded)  [ "$value" = "$oracle" ] && agree=yes ;;
    *)                     within_tolerance "$value" "$oracle" && agree=yes ;;
  esac

  local detail="oracle=$oracle monolith=$value agree=$agree solver=$solver"
  [ -n "$second" ] && detail="$detail $secondName=$second"

  if [ "$agree" = yes ]; then
    echo "PASS $label  $detail"
    TABLE="$TABLE$(printf '%-32s %-6s %s\n' "$label" "PASS" "$detail")"$'\n'
  else
    # AMBER ON THE ASSEMBLER. The oracle is not the thing under suspicion.
    echo "FAIL $label  $detail -- the ASSEMBLER is wrong until proven otherwise;"
    echo "FAIL $label  check the assembly by hand before doubting the oracle."
    FAILURES=$((FAILURES + 1))
    TABLE="$TABLE$(printf '%-32s %-6s %s\n' "$label" "FAIL" "$detail")"$'\n'
  fi
}

wanted() {
  local x; for x in "${EXCEPT[@]+"${EXCEPT[@]}"}"; do [ "$x" = "$1" ] && return 1; done
  [ "${#ONLY[@]}" -eq 0 ] && return 0
  local n
  for n in "${ONLY[@]}"; do [ "$n" = "$1" ] && return 0; done
  return 1
}

if [ -n "$AD_HOC_DOCUMENT" ]; then
  PRESTAGED_ROOT="$AD_HOC_STAGED_ROOT"
  run_case "$AD_HOC_LABEL" "$AD_HOC_DOCUMENT" "$AD_HOC_SOURCE_ROOT" \
           "$AD_HOC_ROOT_MODEL" "${AD_HOC_ORACLE:-}"
else
  while IFS='|' read -r label document srcDir rootModel oracle; do
    case "${label:-}" in ""|\#*) continue ;; esac
    wanted "$label" || continue
    run_case "$label" "$REPO/$document" "$REPO/$srcDir" \
             "$([ "$rootModel" = "-" ] && printf -- '-' || printf '%s' "$REPO/$rootModel")" \
             "$oracle"
  done <<< "$INVENTORY"
fi

echo
printf '%s' "$TABLE"
echo

RC=0
if [ "$CASES" = "0" ]; then
  echo "monolith_oracle.sh: no document ran" >&2
  RC=2
elif [ "$FAILURES" != "0" ]; then
  echo "$FAILURES of $CASES assembled monolith(s) did not reproduce their oracle"
  RC=1
elif [ "$RUNTIME_SKIPS" != "0" ] && [ "$RUNTIME_SKIPS" = "$CASES" ]; then
  echo "every one of $CASES document(s) binds an engine this machine's runtime cannot execute: skipped"
  RC=77
else
  echo "every one of $CASES assembled monolith(s) reproduced its recorded oracle"
fi

# The scratch line only where the directory is
# kept -- the EXIT trap removes an owned one whatever the outcome.
if [ "$RC" = "0" ] && [ "$KEEP" = "0" ] && [ "$OWNS_WORKDIR" = "1" ]; then
  rm -rf "$WORKDIR"
elif [ "$KEEP" = "1" ]; then
  echo "scratch: $WORKDIR"
fi

echo "MONOLITH_ORACLE_RC=$RC"
exit "$RC"
