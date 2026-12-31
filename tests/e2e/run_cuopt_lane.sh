#!/usr/bin/env bash
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# run_cuopt_lane.sh -- the six real-cuOpt lanes
# of tests/e2e/run_engines.sh as registered tests (label `cuopt`).
#
#   tests/e2e/run_cuopt_lane.sh <lane> [run_engines.sh's own options]
#   <lane>: cuopt-smoke | cuopt-roles-smoke | pfe006-debt-cuopt | pfe006-farm-cuopt
#           | pfe006-sampled-cuopt | pfe004h-cuopt
#
# FIRST THE PRODUCT'S OWN QUESTION: can a cuopt binding execute here? A
# scratch staging of pfe006's models with Pf_e006_debt_cuopt.problem.json (a
# cuopt document review accepts, on continuous models) is dry-run by this
# build's pf_App from inside that scratch directory, which is then removed:
#   - exit 0: the lane runs, as
#       env PF_E2E_CUOPT=1 tests/e2e/run_engines.sh --lane <lane> [options]
#     (the lane's own gate is the one switch this script sets);
#   - refused, naming the probe (`cuopt probe: <outcome>`): ONE line,
#       SKIP (<lane>): cuOpt cannot run here (cuopt probe: <outcome>)
#     and exit 77, which the test's SKIP_RETURN_CODE makes ctest report as
#     Skipped -- a machine without cuOpt neither fails these lanes nor passes
#     them;
#   - anything else: the dry run's first error lines, exit 1.
#
# It sets PF_E2E_CUOPT and nothing else: no library path, no preload, no wait
# knob. What the probe finds is what the session gives (PF_CUOPT_LIB, the
# loader's search, a preloaded CUDA runtime). docs/design/engine_cuopt.md s7.
#
# Exit status: run_engines.sh's own (0 PASS, 1 FAIL), 77 skipped, 2 usage.

set -uo pipefail

usage() {
  echo "usage: tests/e2e/run_cuopt_lane.sh <cuopt-smoke|cuopt-roles-smoke|pfe006-debt-cuopt|pfe006-farm-cuopt|pfe006-sampled-cuopt|pfe004h-cuopt> [run_engines.sh options]" >&2
  exit 2
}

LANE="${1:-}"
case "$LANE" in
  cuopt-smoke|cuopt-roles-smoke|pfe006-debt-cuopt|pfe006-farm-cuopt|pfe006-sampled-cuopt|pfe004h-cuopt) shift ;;
  *) usage ;;
esac

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
BUILD_DIR="${PF_BUILD_DIR:-$REPO_ROOT/build}"
FIXTURE="$REPO_ROOT/tests/fixtures/pfe006"

SCRATCH="$(mktemp -d /tmp/pfcuoptXXXXXX)" || { echo "run_cuopt_lane.sh: mktemp failed" >&2; exit 1; }
staged=1
cp -f "$FIXTURE/Pf_e006.zpl" "$SCRATCH/Pf.zpl" || staged=0
for f in Sub_01.zpl choices.data rmp.data subprobs.data Pf_e006_debt_cuopt.problem.json; do
  cp -f "$FIXTURE/$f" "$SCRATCH/" || staged=0
done
probe_rc=1
if [ "$staged" = 1 ]; then
  ( cd "$SCRATCH" && exec "$BUILD_DIR/pf_App" --problem "$SCRATCH/Pf_e006_debt_cuopt.problem.json" \
      --source-root "$SCRATCH" --dry-run ) > "$SCRATCH/probe.out" 2> "$SCRATCH/probe.err"
  probe_rc=$?
fi
outcome="$(sed -n 's/.*(cuopt probe: \([A-Za-z_:]*\)).*/\1/p' "$SCRATCH/probe.out" "$SCRATCH/probe.err" 2>/dev/null | head -1)"
errors="$(cat "$SCRATCH/probe.err" 2>/dev/null | head -5)"
case "$SCRATCH" in
  /tmp/pfcuopt?*) rm -rf -- "$SCRATCH" ;;
esac

if [ "$staged" = 1 ] && [ "$probe_rc" = 0 ]; then
  exec env PF_E2E_CUOPT=1 "$REPO_ROOT/tests/e2e/run_engines.sh" --lane "$LANE" "$@"
fi
if [ "$staged" = 1 ] && [ -n "$outcome" ]; then
  echo "SKIP ($LANE): cuOpt cannot run here (cuopt probe: $outcome)"
  exit 77
fi
echo "run_cuopt_lane.sh ($LANE): the probe's dry run did not answer (staged=$staged, exit $probe_rc):" >&2
printf '%s\n' "$errors" >&2
exit 1
