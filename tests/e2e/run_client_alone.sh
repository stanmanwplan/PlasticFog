#!/usr/bin/env bash
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# run_client_alone.sh -- THE APPLICATION ALONE.
#
# pf_App --problem DOC with nothing else started: no DCPSInfoRepo and no
# service. It answers what the client does when its transport cannot exist
# (a participant that could not be created ends exit 6 with
# transport.initialization_failed, never a signal). The workdir rule, the
# launch line and the EXIT trap are run_document.sh's, cut to one process.
#
# Usage:
#   tests/e2e/run_client_alone.sh --problem DOC --source-root DIR --domain N
#       --inforepo-port P --wait S --expect-exit N --expect-stderr ERE
#       [--workdir DIR] [--keep] [--inforepo [--service reg|ovr]]
#       [--command DOC --against SNAPSHOT | --update DOC --against SNAPSHOT]
# Exit status: 0 PASS, 1 FAIL, 2 usage error.
#
# Optional: --inforepo starts a DCPSInfoRepo
# on localhost:P first; --service NAME (reg or ovr) then starts that ONE
# service as run_document.sh launches it (its tracked directory, the build's
# binary, the domain, a held-open stdin); --command DOC or --update DOC with
# --against SNAPSHOT runs pf_App --command / --update in place of --problem
# (the snapshot copied into app/ first, so nothing is written beside the
# tracked one). Without them the script runs pf_App alone, as above.

# Deliberately no `set -e`: every failure path must reach the teardown trap.
set -uo pipefail
REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
. "$REPO_ROOT/tests/e2e/lib.sh"
BUILD_DIR="${PF_BUILD_DIR:-$REPO_ROOT/build}"

PROBLEM=""; SOURCE_ROOT=""; DOMAIN=260; INFOREPO_PORT=12360; WAIT=60
EXPECT_EXIT=""; EXPECT_STDERR=""; WORKDIR=""; KEEP=0
INFOREPO=0; SERVICE=""; COMMAND_DOC=""; UPDATE_DOC=""; AGAINST=""

usage() { sed -n '12,16p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//' >&2; exit 2; }

while [ $# -gt 0 ]; do
  case "$1" in
    --problem)       PROBLEM="${2:-}"; shift 2 ;;
    --source-root)   SOURCE_ROOT="${2:-}"; shift 2 ;;
    --domain)        DOMAIN="${2:-}"; shift 2 ;;
    --inforepo-port) INFOREPO_PORT="${2:-}"; shift 2 ;;
    --wait)          WAIT="${2:-}"; shift 2 ;;
    --expect-exit)   EXPECT_EXIT="${2:-}"; shift 2 ;;
    --expect-stderr) EXPECT_STDERR="${2:-}"; shift 2 ;;
    --workdir)       WORKDIR="${2:-}"; WORKDIR_SUPPLIED=1; shift 2 ;;
    --keep)          KEEP=1; shift ;;
    --inforepo)      INFOREPO=1; shift ;;
    --service)       SERVICE="${2:-}"; shift 2 ;;
    --command)       COMMAND_DOC="${2:-}"; shift 2 ;;
    --update)        UPDATE_DOC="${2:-}"; shift 2 ;;
    --against)       AGAINST="${2:-}"; shift 2 ;;
    -h|--help)       usage ;;
    *) echo "run_client_alone.sh: unknown argument '$1'" >&2; usage ;;
  esac
done

MODE=problem; [ -n "$COMMAND_DOC" ] && MODE=command; [ -n "$UPDATE_DOC" ] && MODE=update
if [ "$MODE" != problem ]; then
  { [ -z "$COMMAND_DOC" ] || [ -z "$UPDATE_DOC" ]; } && [ -z "$PROBLEM" ] && [ -f "$AGAINST" ] \
    || { echo "run_client_alone.sh: --command or --update, with --against SNAPSHOT and no --problem" >&2; usage; }
  PROBLEM="$COMMAND_DOC$UPDATE_DOC"
  AGAINST="$(cd "$(dirname "$AGAINST")" && pwd)/$(basename "$AGAINST")"
fi
case "$SERVICE" in ""|reg|ovr) ;; *) echo "run_client_alone.sh: --service takes reg or ovr" >&2; usage ;; esac
[ -z "$SERVICE" ] || [ "$INFOREPO" = 1 ] || { echo "run_client_alone.sh: --service needs --inforepo" >&2; usage; }
[ -f "$PROBLEM" ] || { echo "run_client_alone.sh: no document at '$PROBLEM'" >&2; usage; }
[ -d "$SOURCE_ROOT" ] || { echo "run_client_alone.sh: no source root at '$SOURCE_ROOT'" >&2; usage; }
for n in "$DOMAIN" "$INFOREPO_PORT" "$WAIT" "$EXPECT_EXIT"; do
  [[ "$n" =~ ^[0-9]+$ ]] || { echo "run_client_alone.sh: --domain, --inforepo-port, --wait and --expect-exit want whole numbers" >&2; usage; }
done
PROBLEM="$(cd "$(dirname "$PROBLEM")" && pwd)/$(basename "$PROBLEM")"
SOURCE_ROOT="$(cd "$SOURCE_ROOT" && pwd)"

[ -n "$WORKDIR" ] || WORKDIR="$REPO_ROOT/tests/e2e/.runs/$(date -u +%Y%m%dT%H%M%SZ)-alone"
mkdir -p "$WORKDIR" || exit 1
WORKDIR="$(cd "$WORKDIR" && pwd)"
case "$WORKDIR" in
  "$REPO_ROOT/tests/e2e/.runs/"*) pf_lib_prune_runs "$REPO_ROOT/tests/e2e/.runs" "${PF_RUNS_KEEP:-20}" || true ;;
esac

APP_PID=""; INFOREPO_PID=""; SERVICE_PID=""
teardown() {
  if [ -n "$APP_PID" ] && kill -0 "$APP_PID" 2>/dev/null; then
    echo "  SIGKILL required: app (pid $APP_PID)" | tee -a "$WORKDIR/summary.txt"
    kill -KILL "$APP_PID" 2>/dev/null
    { wait "$APP_PID"; } 2>/dev/null
  fi
  # The service, then the InfoRepo, each TERM then KILL, by pid.
  for pid in $SERVICE_PID $INFOREPO_PID; do
    kill -TERM "$pid" 2>/dev/null
    for _ in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20; do kill -0 "$pid" 2>/dev/null || break; sleep 0.1; done
    kill -0 "$pid" 2>/dev/null && kill -KILL "$pid" 2>/dev/null
    { wait "$pid"; } 2>/dev/null
  done
}
# An interrupt or a termination tears the lane down and ends it (130, 143): a handler that returned into the
# script would let its later steps start what the teardown has just stopped.
trap teardown EXIT
trap 'teardown; exit 130' INT
trap 'teardown; exit 143' TERM

# The application's directory, staged as run_document.sh stages app/: the
# tracked directory (its three .ini files), the build's pf_App, the domain.
rm -rf "${WORKDIR:?}/app"
cp -a "$REPO_ROOT/app" "$WORKDIR/app" || { echo "FAIL: could not stage app" >&2; exit 1; }
pf_lib_install_binary "$BUILD_DIR/pf_App" "$WORKDIR/app" || { echo "FAIL: $PF_LIB_INSTALL_ERROR" >&2; exit 1; }
printf '%s\n' "$DOMAIN" > "$WORKDIR/app/pf_Domain_Id.ini"
if [ "$INFOREPO" != 1 ]; then
echo "--- the application alone (no DCPSInfoRepo on localhost:$INFOREPO_PORT, domain $DOMAIN) ---" \
  | tee "$WORKDIR/summary.txt"
else
  echo "--- the application with a DCPSInfoRepo on localhost:$INFOREPO_PORT${SERVICE:+ and $SERVICE alone} (domain $DOMAIN, $MODE) ---" \
    | tee "$WORKDIR/summary.txt"
  ( cd "$WORKDIR" && exec stdbuf -oL -eL DCPSInfoRepo -ORBListenEndpoints "iiop://localhost:$INFOREPO_PORT" -o repo.ior ) \
    > "$WORKDIR/inforepo.out" 2> "$WORKDIR/inforepo.err" &
  INFOREPO_PID=$!
  for _ in $(seq 150); do [ -s "$WORKDIR/repo.ior" ] && break; sleep 0.1; done
  [ -s "$WORKDIR/repo.ior" ] || { echo "FAIL: DCPSInfoRepo never wrote repo.ior" | tee -a "$WORKDIR/summary.txt" >&2; exit 1; }
  echo "  launched DCPSInfoRepo pid=$INFOREPO_PID; repo.ior present" | tee -a "$WORKDIR/summary.txt"
fi
if [ -n "$SERVICE" ]; then
  rm -rf "${WORKDIR:?}/$SERVICE"
  cp -a "$REPO_ROOT/$SERVICE" "$WORKDIR/$SERVICE" || { echo "FAIL: could not stage $SERVICE" >&2; exit 1; }
  pf_lib_install_binary "$BUILD_DIR/$(pf_lib_binary_for "$SERVICE")" "$WORKDIR/$SERVICE" \
    || { echo "FAIL: $PF_LIB_INSTALL_ERROR" >&2; exit 1; }
  printf '%s\n' "$DOMAIN" > "$WORKDIR/$SERVICE/pf_Domain_Id.ini"
  mkfifo "$WORKDIR/$SERVICE.fifo" && exec {SERVICE_FD}<>"$WORKDIR/$SERVICE.fifo" || exit 1
  ( cd "$WORKDIR/$SERVICE" && exec stdbuf -oL -eL "./$(pf_lib_binary_for "$SERVICE")" -DCPSInfoRepo "localhost:$INFOREPO_PORT" ) \
    <&"$SERVICE_FD" > "$WORKDIR/$SERVICE.out" 2> "$WORKDIR/$SERVICE.err" &
  SERVICE_PID=$!
  pf_lib_wait_for "$WORKDIR/$SERVICE.out" "$(pf_lib_banner_for "$SERVICE")" 30 "$SERVICE startup banner" \
    || { echo "FAIL: $SERVICE did not start" | tee -a "$WORKDIR/summary.txt" >&2; exit 1; }
  sleep 2
  echo "  launched $SERVICE pid=$SERVICE_PID alone" | tee -a "$WORKDIR/summary.txt"
fi
APP_ARGS=(--problem "$PROBLEM" --source-root "$SOURCE_ROOT" --wait "$WAIT" --out results.json)
if [ "$MODE" != problem ]; then
  cp -f "$AGAINST" "$WORKDIR/app/against.topology.json" || exit 1
  APP_ARGS=("--$MODE" "$PROBLEM" --against against.topology.json --wait "$WAIT")
  [ "$MODE" = update ] && APP_ARGS+=(--source-root "$SOURCE_ROOT")
fi

START=$(date +%s)
( cd "$WORKDIR/app" && exec stdbuf -oL -eL ./pf_App "${APP_ARGS[@]}" -DCPSInfoRepo "localhost:$INFOREPO_PORT" ) \
  < /dev/null > "$WORKDIR/app.out" 2> "$WORKDIR/app.err" &
APP_PID=$!
echo "  launched app (pf_App) pid=$APP_PID" | tee -a "$WORKDIR/summary.txt"

waited=0
while [ "$waited" -lt $(((WAIT + 60) * 10)) ] && kill -0 "$APP_PID" 2>/dev/null; do
  sleep 0.1
  waited=$((waited + 1))
done
if kill -0 "$APP_PID" 2>/dev/null; then APP_EXIT_CODE="timeout"
else wait "$APP_PID" 2>/dev/null; APP_EXIT_CODE=$?; APP_PID=""; fi
printf '%s\n' "$APP_EXIT_CODE" > "$WORKDIR/app_exit_code"
[ "$INFOREPO" = 1 ] && { teardown; SERVICE_PID=""; INFOREPO_PID=""; }
echo "  app exited with '$APP_EXIT_CODE' after $(( $(date +%s) - START ))s" | tee -a "$WORKDIR/summary.txt"

fails=0
verdict() { echo "$1" | tee -a "$WORKDIR/summary.txt"; case "$1" in FAIL*) fails=$((fails + 1)) ;; esac; }
if [ "$APP_EXIT_CODE" = "$EXPECT_EXIT" ]; then verdict "PASS  app exit: $APP_EXIT_CODE"
else verdict "FAIL  app exit: '$APP_EXIT_CODE' (expected $EXPECT_EXIT)"; fi
if [[ "$APP_EXIT_CODE" =~ ^[0-9]+$ ]] && [ "$APP_EXIT_CODE" -lt 128 ]; then verdict "PASS  no signal"
else verdict "FAIL  the application ended on a signal or did not end ('$APP_EXIT_CODE')"; fi
if [ -n "$EXPECT_STDERR" ]; then
  if /usr/bin/grep -aqE -- "$EXPECT_STDERR" "$WORKDIR/app.err"; then verdict "PASS  stderr matches $EXPECT_STDERR"
  else verdict "FAIL  stderr does not match $EXPECT_STDERR"; fi
fi
/usr/bin/grep -a -h -E 'initialization_failed|ERROR|Segmentation' "$WORKDIR/app.err" | head -6 | cut -c1-300 \
  | sed 's/^/NOTE  app.err: /' | tee -a "$WORKDIR/summary.txt"

if [ "$INFOREPO" = 1 ]; then
  /usr/bin/grep -a -h -o -E '(command|transport|client|registry)\.[a-z_]+.{0,160}' "$WORKDIR/app.err" | head -4 \
    | sed 's/^/NOTE  app.err code: /' | tee -a "$WORKDIR/summary.txt"
fi
if [ "$fails" != 0 ]; then
  echo "RESULT: FAIL (the application alone, $(basename "$PROBLEM")) -- workdir retained: $WORKDIR" | tee -a "$WORKDIR/summary.txt" >&2
  exit 1
fi
echo "RESULT: PASS (the application alone, $(basename "$PROBLEM"))" | tee -a "$WORKDIR/summary.txt"
if [ "$KEEP" = 1 ]; then echo "workdir retained: $WORKDIR"
else echo "removing workdir (pass --keep to retain): $WORKDIR"; pf_lib_remove_workdir "$WORKDIR" "${WORKDIR_SUPPLIED:-0}"; fi
exit 0
