#!/usr/bin/env bash
#
# run_inline.sh -- the ALL-INLINE submission lane (scenario pfi001).
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# WHAT THIS IS, AND WHY IT IS NOT run_generalized.sh WITH A FLAG.
#
# run_generalized.sh drives the generalized submission path against a document
# whose models are FILE sources: it installs app/Pf_002.zpl as app/Pf.zpl before
# launching, and the definition's rmp_master model names "Pf.zpl" by that name.
# Every other price lane in this tree does the same. So none of them can
# distinguish "the runtime executed the document" from "the runtime executed the
# file the harness happened to stage".
#
# This lane submits tests/fixtures/pfi001/Pfi_001.problem.json, in which EVERY
# model is INLINE and no model file exists anywhere in the fixture. It therefore
# INSTALLS NO MODEL FILE -- the one staging step every other price lane performs
# is deliberately absent here, and the lane fails if a .zpl reaches app/. The
# models travel in the document, and what makes them executable is the
# graph-builder default: an inline master's source-code file name becomes
# Pf.zpl and an inline child's becomes <modelId>.zpl, which is also the name the
# master's include line carries.
#
# Constellation staging, launch gating and teardown follow run_generalized.sh's
# discipline exactly, and the pure helpers come from lib.sh. Only the staging of
# the model source differs -- by being absent -- which is the whole point of the
# lane.
#
# The oracle is 8.0, hand-derived over all four option combinations in
# tests/fixtures/pfi001/README.md.
#
# Usage:
#   tests/e2e/run_inline.sh                            # domain 250, port 12350
#   tests/e2e/run_inline.sh --keep
#   tests/e2e/assert_inline.sh <workdir>               # the assertions alone
#
# Exit status: 0 PASS, 1 FAIL, 2 usage error.

# Deliberately no `set -e`: every failure path must reach the teardown trap.
set -uo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
. "$REPO_ROOT/tests/e2e/lib.sh"

BUILD_DIR="${PF_BUILD_DIR:-$REPO_ROOT/build}"

# The scenario id. It is NOT pfe001: same flat price shape and the same
# constellation, a different instance and a different SOURCE KIND, and
# conflating the two would let a green file-sourced run stand in for an inline
# one.
SCENARIO="pfi001"

FIXTURE_DIR="$REPO_ROOT/tests/fixtures/pfi001"
PROBLEM_DEF="Pfi_001.problem.json"

# The instance data, staged beside the document because --source-root points at
# app/. THERE IS NO MODEL FILE IN THIS LIST, and there is none in the fixture.
EXTRAS="subprobs.data rmp.data choices.data"

DOMAIN=250
INFOREPO_PORT=12350
TIMEOUT=300
WORKDIR=""
KEEP=0

# Services that publish cmd_REGISTER to the register service, in launch order.
REGISTRANTS=(ovr rmp sub1 sub2)
REGISTER_MARK="$PF_LIB_REGISTER_ACK_MARK"

usage() {
  cat >&2 <<'USAGE'
Usage: run_inline.sh [options]

  --domain N               DDS domain id                    (default 250)
  --inforepo-port P        DCPSInfoRepo TCP port            (default 12350)
  --timeout S              Seconds to wait for the campaign (default 300)
  --workdir DIR            Staging directory                (default tests/e2e/.runs/<UTC>-pfi001)
  --keep                   Retain the workdir on success (always retained on failure)

Runs the ALL-INLINE document tests/fixtures/pfi001/Pfi_001.problem.json against
a private constellation, installing no model file, and asserts the solve, the
distributed participation, and the results envelope the application received.
USAGE
  exit 2
}

while [ $# -gt 0 ]; do
  case "$1" in
    --domain)        DOMAIN="${2:-}"; shift 2 ;;
    --inforepo-port) INFOREPO_PORT="${2:-}"; shift 2 ;;
    --timeout)       TIMEOUT="${2:-}"; shift 2 ;;
    --workdir)       WORKDIR="${2:-}"; WORKDIR_SUPPLIED=1; shift 2 ;;
    --keep)          KEEP=1; shift ;;
    -h|--help)       usage ;;
    *) echo "run_inline.sh: unknown argument '$1'" >&2; usage ;;
  esac
done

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
  echo "scenario      : $SCENARIO (ALL-INLINE submission, $PROBLEM_DEF)"
  echo "fixture       : $FIXTURE_DIR"
  echo "root model    : (none -- every model is INLINE in the document)"
  echo "domain        : $DOMAIN"
  echo "inforepo port : $INFOREPO_PORT"
  echo "timeout       : ${TIMEOUT}s"
  echo "workdir       : $WORKDIR"
  echo "build dir     : $BUILD_DIR"
  echo "repo HEAD     : $(git -C "$REPO_ROOT" rev-parse HEAD)"
  echo "started       : $(date -u +%Y-%m-%dT%H:%M:%SZ)"
} | tee -a "$WORKDIR/summary.txt"

echo "--- staging ---" | tee -a "$WORKDIR/summary.txt"
for d in app reg ovr rmp sub1 sub2; do
  rm -rf "${WORKDIR:?}/$d"
  cp -a "$REPO_ROOT/$d" "$WORKDIR/$d" || fail "could not stage $d"
  pf_lib_install_binary "$BUILD_DIR/$(pf_lib_binary_for "$d")" "$WORKDIR/$d" \
    || fail "$PF_LIB_INSTALL_ERROR"
  printf '%s\n' "$DOMAIN" > "$WORKDIR/$d/pf_Domain_Id.ini"
done

# THE STEP THAT IS DELIBERATELY MISSING.
#
# Every other price lane installs its root model here -- `cp $FIXTURE/Pf_00N.zpl
# app/Pf.zpl` -- because the RMP service hardcodes the Pf.tbl/Pf.mps basename
# and the document names "Pf.zpl" as a FILE source. This document names no file
# at all, so there is nothing to install, and the name Pf.zpl is supplied by the
# graph builder's inline default instead of by this line.
#
# `cp -a` above copies the tracked app/ directory, which carries the demo
# models, so app/ is scrubbed of every .zpl before the document is staged. That
# turns "the lane installed no model" from a claim about this script into a
# property of the directory the app actually reads.
rm -f "$WORKDIR"/app/*.zpl
[ -z "$(find "$WORKDIR/app" -maxdepth 1 -name '*.zpl' -print -quit)" ] \
  || fail "app/ still holds a .zpl after the scrub -- this lane must install no model file"

[ -d "$FIXTURE_DIR" ] || fail "$FIXTURE_DIR is missing from the repo"
if [ -n "$(find "$FIXTURE_DIR" -maxdepth 1 -name '*.zpl' -print -quit)" ]; then
  fail "$FIXTURE_DIR contains a .zpl -- pfi001 is the ALL-INLINE fixture and must ship no model file"
fi

cp -f "$FIXTURE_DIR/$PROBLEM_DEF" "$WORKDIR/app/" \
  || fail "could not stage $PROBLEM_DEF"

for extra in $EXTRAS; do
  cp -f "$FIXTURE_DIR/$extra" "$WORKDIR/app/" \
    || fail "could not stage $extra"
done

echo "  staged 6 directories; installed NO model file; staged $PROBLEM_DEF and $EXTRAS; domain=$DOMAIN" \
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
# and a settling second follows it -- the same allowance run_generalized.sh makes.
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
# Submit
#--------------------------------------------------------------------------
# --out is a bare name so results.json lands in the app's cwd, which is the
# STAGED app directory. The tracked tree is never written to.
echo "--- submitting (all-inline document, wait ${TIMEOUT}s) ---" | tee -a "$WORKDIR/summary.txt"
launch app \
  --problem "$WORKDIR/app/$PROBLEM_DEF" \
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

"$REPO_ROOT/tests/e2e/assert_inline.sh" "$WORKDIR" 2>&1 \
  | tee -a "$WORKDIR/summary.txt"
ASSERT_RC="${PIPESTATUS[0]}"

if [ "$ASSERT_RC" != 0 ]; then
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
