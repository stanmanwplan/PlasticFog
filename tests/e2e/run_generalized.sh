#!/usr/bin/env bash
#
# run_generalized.sh -- the GENERALIZED submission lane (scenarios pf001g and pf002g).
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# WHAT THIS IS, AND WHY IT IS NOT run_scenario.sh WITH A FLAG.
#
# run_scenario.sh drives the LEGACY demo path: it stages app/Pf_00N.zpl as
# app/Pf.zpl and launches `pf_App --demo`, so App.cpp's hardcoded graph is what
# solves. Every one of its modes except --mode unavailable is that shape.
#
# This script drives the generalized submission path: the
# app is launched with --problem, so pf_Submit_Flow projects a
# pf.problem_definition.v1 document into a graph, resolves placements against
# the Register service, submits, and WAITS for a results envelope to come back
# over DDS. That envelope -- the app-received result -- is the flagship API's
# only output, and this lane asserts it: a correct objective on the RMP is
# not evidence that anything reached the application.
#
# Constellation staging, launch gating and teardown follow run_scenario.sh's
# discipline exactly, and the pure helpers come from lib.sh. Only the app step
# differs, which is the whole point of the lane.
#
# Usage:
#   tests/e2e/run_generalized.sh                       # pf002g, domain 250, port 12350
#   tests/e2e/run_generalized.sh --scenario pf001g     # the first example, examples/Pf_001.problem.json
#   tests/e2e/run_generalized.sh --keep
#   tests/e2e/assert_scenario.sh <workdir> pf002g      # shared checks alone
#
# Exit status: 0 PASS, 1 FAIL, 2 usage error.

# Deliberately no `set -e`: every failure path must reach the teardown trap.
set -uo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
. "$REPO_ROOT/tests/e2e/lib.sh"

BUILD_DIR="${PF_BUILD_DIR:-$REPO_ROOT/build}"

# The scenario id. It is NOT pf002: same model and same oracle, different
# submission mechanism, and conflating the two would let a green legacy run
# stand in for a generalized one.
SCENARIO="pf002g"

# The runbook's existing artefacts. This lane authors no problem definition of
# its own -- it runs the example its scenario names (chosen after the arguments), so a drift between the runbook
# and the harness is a harness failure rather than an invisible divergence.

DOMAIN=250
INFOREPO_PORT=12350
TIMEOUT=300
WORKDIR=""
KEEP=0

# Services that publish cmd_REGISTER to the register service, in launch order.
REGISTRANTS=(ovr rmp sub1 sub2 sub3)
REGISTER_MARK="$PF_LIB_REGISTER_ACK_MARK"

usage() {
  cat >&2 <<'USAGE'
Usage: run_generalized.sh [options]

  --scenario S             pf001g (examples/Pf_001.problem.json) or pf002g (examples/Pf_002.problem.json, the default)
  --domain N               DDS domain id                    (default 250)
  --inforepo-port P        DCPSInfoRepo TCP port            (default 12350)
  --timeout S              Seconds to wait for the campaign (default 300)
  --workdir DIR            Staging directory                (default tests/e2e/.runs/<UTC>-pf002g)
  --keep                   Retain the workdir on success (always retained on failure)

Runs the generalized submission path
against a private constellation, and asserts the solve, the distributed
participation, and the results envelope the application actually received.
USAGE
  exit 2
}

while [ $# -gt 0 ]; do
  case "$1" in
    --scenario)      SCENARIO="${2:-}"; shift 2 ;;
    --domain)        DOMAIN="${2:-}"; shift 2 ;;
    --inforepo-port) INFOREPO_PORT="${2:-}"; shift 2 ;;
    --timeout)       TIMEOUT="${2:-}"; shift 2 ;;
    --workdir)       WORKDIR="${2:-}"; WORKDIR_SUPPLIED=1; shift 2 ;;
    --keep)          KEEP=1; shift ;;
    -h|--help)       usage ;;
    *) echo "run_generalized.sh: unknown argument '$1'" >&2; usage ;;
  esac
done

# Each example document names its own master model (app/Pf_001.zpl, app/Pf_002.zpl), read from the staged app
# directory as shipped.
case "$SCENARIO" in
  pf001g) PROBLEM_DEF="examples/Pf_001.problem.json" ;;
  pf002g) PROBLEM_DEF="examples/Pf_002.problem.json" ;;
  *) echo "run_generalized.sh: --scenario must be pf001g or pf002g" >&2; usage ;;
esac

if [ -z "$WORKDIR" ]; then
  WORKDIR="$REPO_ROOT/tests/e2e/.runs/$(date -u +%Y%m%dT%H%M%SZ)-$SCENARIO"
fi
mkdir -p "$WORKDIR" || exit 1
WORKDIR="$(cd "$WORKDIR" && pwd)"

# HYG: the retention policy (lib.sh, pf_lib_prune_runs), called as this
# run's own workdir exists and is the newest. It writes to stderr only.
case "$WORKDIR" in
  "$REPO_ROOT/tests/e2e/.runs/"*) pf_lib_prune_runs "$REPO_ROOT/tests/e2e/.runs" "${PF_RUNS_KEEP:-20}" || true ;;
esac

#--------------------------------------------------------------------------
# Teardown -- runs on every exit path
#--------------------------------------------------------------------------
declare -a PIDS=()
declare -a PIDNAMES=()
declare -a FIFO_FDS=()
INFOREPO_PID=""
RMP_PID=""
APP_PID=""
TORN_DOWN=0

teardown() {
  [ "$TORN_DOWN" = 1 ] && return
  TORN_DOWN=1

  echo "--- teardown ---" | tee -a "$WORKDIR/summary.txt"

  local i
  for i in "${!PIDS[@]}"; do
    kill -TERM "${PIDS[$i]}" 2>/dev/null
  done

  # pf_App, pf_RegService and pf_OvrService block in `cin >>`, and std::signal
  # installs with restart semantics, so the blocked read resumes rather than
  # failing. It must be a real token: operator>> skips whitespace, so a bare
  # newline leaves the read blocked and the process has to be SIGKILLed.
  local fd
  for fd in "${FIFO_FDS[@]}"; do
    printf '1\n' >&"$fd" 2>/dev/null
  done

  local waited=0
  while [ "$waited" -lt 100 ]; do
    local alive=0
    for i in "${!PIDS[@]}"; do
      kill -0 "${PIDS[$i]}" 2>/dev/null && alive=1
    done
    [ "$alive" = 0 ] && break
    sleep 0.1
    waited=$((waited + 1))
  done

  # A service needing SIGKILL is a reportable observation, not a silent detail.
  for i in "${!PIDS[@]}"; do
    if kill -0 "${PIDS[$i]}" 2>/dev/null; then
      echo "  SIGKILL required: ${PIDNAMES[$i]} (pid ${PIDS[$i]})" | tee -a "$WORKDIR/summary.txt"
      kill -KILL "${PIDS[$i]}" 2>/dev/null
    fi
  done

  if [ -n "$INFOREPO_PID" ]; then
    kill -TERM "$INFOREPO_PID" 2>/dev/null
    waited=0
    while [ "$waited" -lt 50 ] && kill -0 "$INFOREPO_PID" 2>/dev/null; do
      sleep 0.1
      waited=$((waited + 1))
    done
    if kill -0 "$INFOREPO_PID" 2>/dev/null; then
      echo "  SIGKILL required: DCPSInfoRepo (pid $INFOREPO_PID)" | tee -a "$WORKDIR/summary.txt"
      kill -KILL "$INFOREPO_PID" 2>/dev/null
    fi
  fi

  for i in "${!PIDS[@]}"; do { wait "${PIDS[$i]}"; } 2>/dev/null; done
  [ -n "$INFOREPO_PID" ] && { wait "$INFOREPO_PID"; } 2>/dev/null

  # `exec {fd}>&-` would treat fd as a *name* to assign, not a number to close.
  for fd in "${FIFO_FDS[@]}"; do eval "exec ${fd}>&-" 2>/dev/null; done

  echo "  teardown complete" | tee -a "$WORKDIR/summary.txt"
}
# An interrupt or a termination tears the lane down and ends it (130, 143): a handler that returned into the
# script would let its later steps start what the teardown has just stopped.
trap teardown EXIT
trap 'teardown; exit 130' INT
trap 'teardown; exit 143' TERM

fail() {
  echo "FAIL: $*" | tee -a "$WORKDIR/summary.txt" >&2
  echo "--- tail of every stream ---" | tee -a "$WORKDIR/summary.txt"
  local f
  for f in "$WORKDIR"/*.out "$WORKDIR"/*.err; do
    [ -s "$f" ] || continue
    {
      echo "=== $(basename "$f") (last 40 lines) ==="
      tail -40 "$f"
    } | tee -a "$WORKDIR/summary.txt"
  done
  echo "workdir retained: $WORKDIR" | tee -a "$WORKDIR/summary.txt" >&2
  exit 1
}

#--------------------------------------------------------------------------
# Stage
#--------------------------------------------------------------------------
RUN_START=$(date +%s)
: > "$WORKDIR/summary.txt"
{
  echo "scenario      : $SCENARIO (generalized submission, $PROBLEM_DEF)"
  echo "domain        : $DOMAIN"
  echo "inforepo port : $INFOREPO_PORT"
  echo "timeout       : ${TIMEOUT}s"
  echo "workdir       : $WORKDIR"
  echo "build dir     : $BUILD_DIR"
  echo "repo HEAD     : $(git -C "$REPO_ROOT" rev-parse HEAD)"
  echo "started       : $(date -u +%Y-%m-%dT%H:%M:%SZ)"
} | tee -a "$WORKDIR/summary.txt"

echo "--- staging ---" | tee -a "$WORKDIR/summary.txt"
for d in app reg ovr rmp sub1 sub2 sub3; do
  rm -rf "${WORKDIR:?}/$d"
  cp -a "$REPO_ROOT/$d" "$WORKDIR/$d" || fail "could not stage $d"
  pf_lib_install_binary "$BUILD_DIR/$(pf_lib_binary_for "$d")" "$WORKDIR/$d" \
    || fail "$PF_LIB_INSTALL_ERROR"
  printf '%s\n' "$DOMAIN" > "$WORKDIR/$d/pf_Domain_Id.ini"
done

[ -f "$REPO_ROOT/$PROBLEM_DEF" ] || fail "$PROBLEM_DEF is missing from the repo"
cp -f "$REPO_ROOT/$PROBLEM_DEF" "$WORKDIR/app/" \
  || fail "could not stage $PROBLEM_DEF"

echo "  staged 7 directories; staged $(basename "$PROBLEM_DEF"); domain=$DOMAIN" \
  | tee -a "$WORKDIR/summary.txt"

mkdir -p "$WORKDIR/stdin"

#--------------------------------------------------------------------------
# Launch
#--------------------------------------------------------------------------
# stdbuf -oL -eL: the services' std::cout sites are block-buffered when
# redirected, so a readiness marker can sit unflushed in a 4 KB buffer well
# past the event. No production code is modified.
launch() {
  local name="$1"
  shift
  local bin fifo fd
  bin="$(pf_lib_binary_for "$name")"
  fifo="$WORKDIR/stdin/$name.fifo"

  rm -f "$fifo"
  mkfifo "$fifo" || fail "could not create fifo for $name"
  # O_RDWR keeps the FIFO open for the process lifetime without blocking, so
  # the service's `cin` never sees EOF; EOF turns the main loops into
  # 100%-CPU busy spins.
  exec {fd}<>"$fifo" || fail "could not open fifo for $name"
  FIFO_FDS+=("$fd")

  ( cd "$WORKDIR/$name" && exec stdbuf -oL -eL "./$bin" "$@" -DCPSInfoRepo "localhost:$INFOREPO_PORT" ) \
    <&"$fd" > "$WORKDIR/$name.out" 2> "$WORKDIR/$name.err" &

  local pid=$!
  PIDS+=("$pid")
  PIDNAMES+=("$name")
  [ "$name" = "rmp" ] && RMP_PID="$pid"
  [ "$name" = "app" ] && APP_PID="$pid"
  echo "$name $pid" >> "$WORKDIR/pids"
  echo "  launched $name ($bin) pid=$pid" | tee -a "$WORKDIR/summary.txt"
}

echo "--- launch ---" | tee -a "$WORKDIR/summary.txt"

( cd "$WORKDIR" && exec stdbuf -oL -eL DCPSInfoRepo \
    -ORBListenEndpoints "iiop://localhost:$INFOREPO_PORT" -o repo.ior ) \
  > "$WORKDIR/inforepo.out" 2> "$WORKDIR/inforepo.err" &
INFOREPO_PID=$!
echo "inforepo $INFOREPO_PID" >> "$WORKDIR/pids"
echo "  launched DCPSInfoRepo pid=$INFOREPO_PID on localhost:$INFOREPO_PORT" \
  | tee -a "$WORKDIR/summary.txt"

waited=0
while [ "$waited" -lt 150 ]; do
  [ -s "$WORKDIR/repo.ior" ] && break
  sleep 0.1
  waited=$((waited + 1))
done
[ -s "$WORKDIR/repo.ior" ] || fail "DCPSInfoRepo never wrote a non-empty repo.ior"
echo "  repo.ior present" | tee -a "$WORKDIR/summary.txt"

launch reg
pf_lib_wait_for "$WORKDIR/reg.out" "$(pf_lib_banner_for reg)" 30 "reg startup banner" \
  || fail "reg did not start"
# The register service must be listening before anything registers with it. Its
# banner prints at the top of main, before any DDS setup, so it is a weak gate
# and a settling second follows it -- the same allowance run_scenario.sh makes.
sleep 1

# Each registrant is gated on the CUMULATIVE cmd_REGISTER count in reg.out,
# which is the first output proving the service is actually discoverable.
expected_registrations=0
for name in "${REGISTRANTS[@]}"; do
  launch "$name"
  pf_lib_wait_for "$WORKDIR/$name.out" "$(pf_lib_banner_for "$name")" 30 "$name startup banner" \
    || fail "$name did not start"
  expected_registrations=$((expected_registrations + 1))
  pf_lib_wait_for_count "$WORKDIR/reg.out" "$REGISTER_MARK" "$expected_registrations" 60 \
    "$name registration in reg.out" \
    || fail "$name never registered with the register service"
  echo "  $name registered (${expected_registrations} total)" | tee -a "$WORKDIR/summary.txt"
done

#--------------------------------------------------------------------------
# Submit -- the runbook's submission, verbatim in shape
#--------------------------------------------------------------------------
# --out is a bare name so results.json lands in the app's cwd, which is the
# STAGED app directory. The tracked tree is never written to.
echo "--- submitting (generalized path, wait ${TIMEOUT}s) ---" | tee -a "$WORKDIR/summary.txt"
launch app \
  --problem "$WORKDIR/app/$(basename "$PROBLEM_DEF")" \
  --source-root "$WORKDIR/app" \
  --wait "$TIMEOUT" \
  --out results.json

# The wait is on the PROCESS, not on a log marker. The app's whole contract on
# this path is: submit, wait for the envelope, write it, exit -- so its exit is
# the completion event, and a marker-based wait would be asserting a proxy for
# the thing this lane exists to measure.
waited=0
app_exited=0
while [ "$waited" -lt $((TIMEOUT * 10)) ]; do
  if ! kill -0 "$APP_PID" 2>/dev/null; then
    app_exited=1
    break
  fi
  sleep 0.1
  waited=$((waited + 1))
done

if [ "$app_exited" = 1 ]; then
  # `wait` on an already-reaped pid returns 127, so reap it here, once.
  wait "$APP_PID" 2>/dev/null
  APP_EXIT_CODE=$?
else
  APP_EXIT_CODE="timeout"
fi
printf '%s\n' "$APP_EXIT_CODE" > "$WORKDIR/app_exit_code"

RUN_END=$(date +%s)
ELAPSED=$((RUN_END - RUN_START))
echo "wall clock    : ${ELAPSED}s" | tee -a "$WORKDIR/summary.txt"
echo "  app exited with '$APP_EXIT_CODE' after ${ELAPSED}s" | tee -a "$WORKDIR/summary.txt"

# Let the RMP finish flushing its solution block before teardown. The app can
# exit on the envelope a moment before the RMP's own stdout is complete.
sleep 2

teardown

#--------------------------------------------------------------------------
# Assert
#--------------------------------------------------------------------------
echo "--- asserting ---" | tee -a "$WORKDIR/summary.txt"

# The shared checks -- objective, status, generate-vars, per-subproblem
# participation, batch-pricing overlap, path lengths -- come from the legacy
# strict lane's own assert script, called with this lane's scenario row. Using
# the same script rather than a copy is what makes "exactly as the legacy
# strict lane applies it" true rather than aspirational.
"$REPO_ROOT/tests/e2e/assert_scenario.sh" "$WORKDIR" "$SCENARIO" strict 2>&1 \
  | tee -a "$WORKDIR/summary.txt"
SHARED_RC="${PIPESTATUS[0]}"

# The generalized-only half: the app-received envelope, and the command-
# rejection signature that the role-aware verb attachment closed.
"$REPO_ROOT/tests/e2e/assert_generalized.sh" "$WORKDIR" "$SCENARIO" 2>&1 \
  | tee -a "$WORKDIR/summary.txt"
GEN_RC="${PIPESTATUS[0]}"

if [ "$SHARED_RC" != 0 ] || [ "$GEN_RC" != 0 ]; then
  echo "RESULT: FAIL ($SCENARIO, ${ELAPSED}s) -- workdir retained: $WORKDIR" \
    | tee -a "$WORKDIR/summary.txt" >&2
  exit 1
fi

echo "RESULT: PASS ($SCENARIO, ${ELAPSED}s)" | tee -a "$WORKDIR/summary.txt"
if [ "$KEEP" = 1 ]; then
  echo "workdir retained: $WORKDIR"
else
  echo "removing workdir (pass --keep to retain): $WORKDIR"
  pf_lib_remove_workdir "$WORKDIR" "${WORKDIR_SUPPLIED:-0}"
fi
exit 0
