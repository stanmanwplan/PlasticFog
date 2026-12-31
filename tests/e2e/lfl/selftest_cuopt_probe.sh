#!/usr/bin/env bash
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# selftest_cuopt_probe.sh -- run_lfl.sh's `needs cuopt` probe skips a case only where the product's dry run says cuOpt
# cannot run here, naming the probe's outcome (lib_missing, symbol_mismatch:<name>, no_gpu), and fails it on any other
# failure of the dry run. The case x_lp_gpu_root_contract is taken to its probe four times, the lane itself stubbed out
# (PF_E2E_LFL_DRIVER: a driver that leaves a mark where it is reached and exits 2), so nothing runs on the wire:
#   1. the build's own pf_App with PF_CUOPT_FORCE_UNAVAILABLE=1 (its probe answers lib_missing): skipped, exit 77;
#   2. a pf_App that cannot start (a loader's message, exit 127): failed, exit 2, the exit named;
#   3. no pf_App in the build directory: failed, exit 2;
#   4. a pf_App whose dry run passes: the probe lets the case through to the driver.
#   selftest_cuopt_probe.sh <pf_App of the build>

set -uo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
RUNNER="$HERE/run_lfl.sh"
APP="${1:?usage: selftest_cuopt_probe.sh <pf_App of the build>}"
BUILD="$(cd "$(dirname "$APP")" && pwd)"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/pf_cuopt_probe_XXXXXX")" || exit 2
trap 'rm -rf -- "$WORK"' EXIT

mkdir -p "$WORK/broken" "$WORK/empty" "$WORK/passing" "$WORK/driver"
printf '#!/bin/sh\necho "pf_App: error while loading shared libraries: libcuopt.so: cannot open shared object file" >&2\nexit 127\n' \
  > "$WORK/broken/pf_App"
printf '#!/bin/sh\necho "dry run: the definition is valid"\nexit 0\n' > "$WORK/passing/pf_App"
printf '#!/bin/sh\ntouch "%s/driver/reached"\necho "stub driver: the lane is not run"\nexit 2\n' "$WORK" > "$WORK/driver/perf_run.sh"
chmod 755 "$WORK/broken/pf_App" "$WORK/passing/pf_App" "$WORK/driver/perf_run.sh"

failed=0
# run_case <tag> <build dir> [VAR=VALUE...]: the runner's exit, its output kept in $WORK/<tag>.out
run_case() {
  local tag="$1" build="$2"; shift 2
  env "$@" PF_BUILD_DIR="$build" PF_E2E_LFL_DRIVER="$WORK/driver/perf_run.sh" \
    "$RUNNER" --case x_lp_gpu_root_contract --domain 440 --inforepo-port 12540 --workroot "$WORK/root_$tag" \
    > "$WORK/$tag.out" 2>&1
}
check() {
  if [ "$1" = 0 ]; then echo "ok    $2"; else echo "FAIL  $2"; failed=$((failed + 1)); fi
}

run_case unavailable "$BUILD" PF_CUOPT_FORCE_UNAVAILABLE=1; rc=$?
echo "  1. cuOpt unavailable: exit $rc :: $(grep -a 'SKIP\|FAIL' "$WORK/unavailable.out" | head -1)"
check "$([ "$rc" = 77 ] && grep -aq 'cuopt probe: lib_missing' "$WORK/unavailable.out"; echo $?)" \
  "a dry run that says cuOpt cannot run here (lib_missing) skips the case, exit 77"

run_case broken "$WORK/broken"; rc=$?
echo "  2. a pf_App that cannot start: exit $rc :: $(grep -a 'SKIP\|FAIL' "$WORK/broken.out" | head -1)"
check "$([ "$rc" = 2 ] && grep -aq 'FAIL .*exit 127' "$WORK/broken.out"; echo $?)" \
  "a dry run that fails without naming a probe outcome fails the case, exit 2, its exit named"

run_case empty "$WORK/empty"; rc=$?
echo "  3. no pf_App: exit $rc :: $(grep -a 'SKIP\|FAIL' "$WORK/empty.out" | head -1)"
check "$([ "$rc" = 2 ] && ! grep -aq '^SKIP' "$WORK/empty.out"; echo $?)" \
  "a build directory with no pf_App fails the case, exit 2, never skips it"

rm -f "$WORK/driver/reached"
run_case passing "$WORK/passing"; rc=$?
echo "  4. a dry run that passes: exit $rc :: $(grep -a 'SKIP\|FAIL' "$WORK/passing.out" | head -1)"
check "$([ -e "$WORK/driver/reached" ] && ! grep -aq '^SKIP' "$WORK/passing.out"; echo $?)" \
  "a dry run that passes lets the case through to its lane"

echo "cuopt probe: $((4 - failed)) passed, $failed failed"
[ "$failed" = 0 ]
