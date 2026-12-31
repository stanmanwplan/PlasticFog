#!/usr/bin/env bash
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# run_reuse.sh -- the constellation-reuse regression.
#
# THE CLAIM UNDER TEST. The RMP service is durable: its main loop manages more
# than one pf_Rmp_Module, so a second submission needs no restart of the
# constellation. This script asserts it: ONE set of service processes serves
# TWO sequential solves, of two DIFFERENT scenarios, and every service pid is
# the same at the end as at the beginning.
#
# It fails on any restart, any wrong objective, or any process death.
#
# WHY THE LEGACY SUBMISSION PATH. This harness drives the LEGACY .zpl
# submission -- the same one run_scenario.sh drives and the same one the
# runbook re-validates in its section 4 -- because the thing being proven here
# is RMP DURABILITY, and the submission mechanism is the trigger for that, not
# the subject of it. The assertions are rmp-output-side.
#
# WHAT COUNTS AS "THE CONSTELLATION". InfoRepo plus the six long-lived services
# (reg, ovr, rmp, sub1, sub2, sub3). pf_App is a submitting CLIENT and runs once
# per submission -- on both the legacy and the generalized path it publishes and
# then exits or waits, so no path keeps it resident across submissions. The
# runbook has the same shape: terminals 1-7 stay up while the app is launched
# per submission in terminal 8. Only the six services plus InfoRepo are held to
# pid stability.
#
# Usage: run_reuse.sh [--domain N] [--inforepo-port P] [--timeout S]
#                     [--workdir DIR] [--keep]

# Deliberately no `set -e`: every failure path must reach the teardown trap.
set -uo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
. "$(dirname "${BASH_SOURCE[0]}")/lib.sh"

BUILD_DIR="${PF_BUILD_DIR:-$REPO_ROOT/build}"

DOMAIN=250
INFOREPO_PORT=12350
TIMEOUT=300
WORKDIR=""
KEEP=0

# The two submissions, in order: scenario name, its model source, and the
# objective assert_scenario.sh will hold that segment to.
SUBMISSIONS=("pf001:Pf_001.zpl" "pf002:Pf_002.zpl")

# The services that must survive both submissions.
SERVICES=(reg ovr rmp sub1 sub2 sub3)
REGISTRANTS=(ovr rmp sub1 sub2 sub3)

usage() {
  cat >&2 <<'USAGE'
Usage: run_reuse.sh [options]

  --domain N               DDS domain id                    (default 250)
  --inforepo-port P        DCPSInfoRepo TCP port            (default 12350)
  --timeout S              Seconds to wait for each solve   (default 300)
  --workdir DIR            Staging directory                (default tests/e2e/.runs/<UTC>-reuse)
  --keep                   Retain the workdir on success (always retained on failure)

Brings the 7-process constellation up ONCE, then submits pf001 and pf002 to it
in sequence and asserts 4.75/Optimal and 5.33/Optimal against the two segments
of the RMP's output, plus pid stability across both solves.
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
    *) echo "run_reuse.sh: unknown argument '$1'" >&2; usage ;;
  esac
done

if [ -z "$WORKDIR" ]; then
  WORKDIR="$REPO_ROOT/tests/e2e/.runs/$(date -u +%Y%m%dT%H%M%SZ)-reuse"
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
APP_PID=""
APP_FD=""
TORN_DOWN=0

teardown() {
  [ "$TORN_DOWN" = 1 ] && return
  TORN_DOWN=1

  echo "--- teardown ---" | tee -a "$WORKDIR/summary.txt"

  # Any app still running from a submission that failed part way.
  if [ -n "$APP_PID" ] && kill -0 "$APP_PID" 2>/dev/null; then
    kill -TERM "$APP_PID" 2>/dev/null
  fi

  local i
  for i in "${!PIDS[@]}"; do
    kill -TERM "${PIDS[$i]}" 2>/dev/null
  done

  # pf_App, pf_RegService and pf_OvrService block in `cin >>`, and std::signal
  # installs with restart semantics, so the blocked read resumes and the stop
  # flag is not observed until input arrives. It must be a real token, not a
  # bare newline: those reads extract an int or a char and operator>> skips
  # leading whitespace, so "\n" alone leaves the read blocked.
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
: > "$WORKDIR/summary.txt"
{
  echo "harness       : run_reuse.sh (constellation reuse)"
  echo "submissions   : ${SUBMISSIONS[*]}"
  echo "domain        : $DOMAIN"
  echo "inforepo port : $INFOREPO_PORT"
  echo "timeout       : ${TIMEOUT}s per solve"
  echo "workdir       : $WORKDIR"
  echo "build dir     : $BUILD_DIR"
  echo "repo HEAD     : $(git -C "$REPO_ROOT" rev-parse HEAD)"
  echo "started       : $(date -u +%Y-%m-%dT%H:%M:%SZ)"
} | tee -a "$WORKDIR/summary.txt"

echo "--- staging ---" | tee -a "$WORKDIR/summary.txt"
for d in app "${SERVICES[@]}"; do
  rm -rf "${WORKDIR:?}/$d"
  cp -a "$REPO_ROOT/$d" "$WORKDIR/$d" || fail "could not stage $d"
  pf_lib_install_binary "$BUILD_DIR/$(pf_lib_binary_for "$d")" "$WORKDIR/$d" \
    || fail "$PF_LIB_INSTALL_ERROR"
  printf '%s\n' "$DOMAIN" > "$WORKDIR/$d/pf_Domain_Id.ini"
done
echo "  staged 7 directories; domain=$DOMAIN" | tee -a "$WORKDIR/summary.txt"

mkdir -p "$WORKDIR/stdin"

#--------------------------------------------------------------------------
# Launch helpers
#--------------------------------------------------------------------------

# launch_service <name> -- a long-lived service. Its pid is recorded and must
# survive to teardown.
launch_service() {
  local name="$1"
  local bin fifo fd
  bin="$(pf_lib_binary_for "$name")"
  fifo="$WORKDIR/stdin/$name.fifo"

  rm -f "$fifo"
  mkfifo "$fifo" || fail "could not create fifo for $name"
  # O_RDWR keeps the FIFO open for the process lifetime without blocking, so the
  # service's `cin` never sees EOF. EOF here would turn the main loops into
  # 100%-CPU busy spins.
  exec {fd}<>"$fifo" || fail "could not open fifo for $name"
  FIFO_FDS+=("$fd")

  # stdbuf -oL: ~1,600 std::cout sites are block-buffered when redirected to a
  # file, so readiness banners and completion markers can sit unflushed.
  ( cd "$WORKDIR/$name" && exec stdbuf -oL -eL "./$bin" -DCPSInfoRepo "localhost:$INFOREPO_PORT" ) \
    <&"$fd" > "$WORKDIR/$name.out" 2> "$WORKDIR/$name.err" &

  local pid=$!
  PIDS+=("$pid")
  PIDNAMES+=("$name")
  echo "$name $pid" >> "$WORKDIR/pids"
  echo "  launched $name ($bin) pid=$pid" | tee -a "$WORKDIR/summary.txt"
}

# feed_service <name> -- one token into a service's stdin.
feed_service() {
  local name="$1" i
  for i in "${!PIDNAMES[@]}"; do
    if [ "${PIDNAMES[$i]}" = "$name" ]; then
      printf '1\n' >&"${FIFO_FDS[$i]}" 2>/dev/null
      return 0
    fi
  done
}

#--------------------------------------------------------------------------
# Launch the constellation -- ONCE
#--------------------------------------------------------------------------
echo "--- launch (once, for both submissions) ---" | tee -a "$WORKDIR/summary.txt"
: > "$WORKDIR/pids"
RUN_START=$(date +%s)

( cd "$WORKDIR" && exec stdbuf -oL -eL DCPSInfoRepo \
    -ORBListenEndpoints "iiop://localhost:$INFOREPO_PORT" -o repo.ior ) \
  > "$WORKDIR/inforepo.out" 2> "$WORKDIR/inforepo.err" &
INFOREPO_PID=$!
echo "inforepo $INFOREPO_PID" >> "$WORKDIR/pids"
echo "  launched DCPSInfoRepo pid=$INFOREPO_PID on localhost:$INFOREPO_PORT" \
  | tee -a "$WORKDIR/summary.txt"

waited=0
while [ ! -s "$WORKDIR/repo.ior" ] && [ "$waited" -lt 150 ]; do
  kill -0 "$INFOREPO_PID" 2>/dev/null || fail "DCPSInfoRepo exited during startup"
  sleep 0.1
  waited=$((waited + 1))
done
[ -s "$WORKDIR/repo.ior" ] || fail "repo.ior did not appear within 15s"
echo "  repo.ior present" | tee -a "$WORKDIR/summary.txt"

REGISTER_MARK="$PF_LIB_REGISTER_ACK_MARK"

launch_service reg
pf_lib_wait_for "$WORKDIR/reg.out" "$(pf_lib_banner_for reg)" 30 "reg startup banner" \
  || fail "reg did not start"
# App_Register_Service.cpp consumes one stdin token before installing its signal
# handlers; this is what lets it later shut down through its own cleanup path.
feed_service reg
sleep 1

expected_registrations=0
for name in "${REGISTRANTS[@]}"; do
  launch_service "$name"
  pf_lib_wait_for "$WORKDIR/$name.out" "$(pf_lib_banner_for "$name")" 30 "$name startup banner" \
    || fail "$name did not start"
  expected_registrations=$((expected_registrations + 1))
  pf_lib_wait_for_count "$WORKDIR/reg.out" "$REGISTER_MARK" "$expected_registrations" 60 \
    "$name registration in reg.out" \
    || fail "$name never registered with the register service"
  echo "  $name registered (${expected_registrations} total)" | tee -a "$WORKDIR/summary.txt"
done

# The pid set that must not change. Captured AFTER every service is up and
# registered, so a service that died during startup is caught here rather than
# being silently absent from the comparison.
declare -a BASELINE_PIDS=()
for i in "${!PIDNAMES[@]}"; do
  BASELINE_PIDS+=("${PIDNAMES[$i]}=${PIDS[$i]}")
done
BASELINE_INFOREPO_PID="$INFOREPO_PID"
{
  echo "--- baseline service pids (must be unchanged at the end) ---"
  printf '  %s\n' "${BASELINE_PIDS[@]}"
  echo "  inforepo=$BASELINE_INFOREPO_PID"
} | tee -a "$WORKDIR/summary.txt"

# check_pids_alive <label> -- every recorded service pid still exists, and is
# still the pid recorded. Run between submissions and at the end, because a
# service that dies and is not restarted would otherwise only show up as a
# missing objective much later.
check_pids_alive() {
  local label="$1" entry name pid bad=0
  for entry in "${BASELINE_PIDS[@]}"; do
    name="${entry%%=*}"
    pid="${entry#*=}"
    if ! kill -0 "$pid" 2>/dev/null; then
      echo "  PID CHECK FAIL ($label): $name (pid $pid) is not alive" \
        | tee -a "$WORKDIR/summary.txt"
      bad=1
    fi
  done
  if ! kill -0 "$BASELINE_INFOREPO_PID" 2>/dev/null; then
    echo "  PID CHECK FAIL ($label): DCPSInfoRepo (pid $BASELINE_INFOREPO_PID) is not alive" \
      | tee -a "$WORKDIR/summary.txt"
    bad=1
  fi
  [ "$bad" = 0 ] || return 1
  echo "  pid check ($label): all ${#BASELINE_PIDS[@]} services + InfoRepo alive on their original pids" \
    | tee -a "$WORKDIR/summary.txt"
  return 0
}

# report_rmp_rss <label> -- the RMP service's resident-set figures, recorded
# after each campaign.
#
# WHY IT IS HERE, AND WHAT IT IS NOT. valgrind is not installed on this machine,
# so the leak evidence for the pf_Command payload ownership has
# to come from somewhere else. A durable RMP that runs two campaigns in one
# process is the natural place: whatever the command path leaks per campaign
# accumulates here and nowhere else in the harness.
#
# VmHWM is the PEAK resident set, so it never falls; VmRSS is the current one.
# Both are printed because only the pair is interpretable -- a flat VmHWM
# across two campaigns says the second campaign added no new high-water mark,
# which is the property a per-campaign leak would break.
#
# It is REPORTED, never asserted. Resident set is allocator- and
# machine-dependent, and the command payloads are a small share of an RMP that
# also holds a DIP model, so an assertion on the number would be a flaky test
# dressed up as a guarantee.
report_rmp_rss() {
  local label="$1" entry pid=""
  # The pid is read from the recorded baseline rather than passed in, so
  # this cannot drift from the process the pid check just verified.
  for entry in "${BASELINE_PIDS[@]}"; do
    case "$entry" in (rmp=*) pid="${entry#*=}" ;; esac
  done
  if [ -z "$pid" ]; then
    echo "  rmp rss ($label): no rmp pid in the baseline" | tee -a "$WORKDIR/summary.txt"
    return 0
  fi
  local statusfile="/proc/$pid/status"
  if [ ! -r "$statusfile" ]; then
    echo "  rmp rss ($label): /proc/$pid/status is not readable" | tee -a "$WORKDIR/summary.txt"
    return 0
  fi
  local hwm rss
  hwm=$(awk '/^VmHWM:/ {print $2 " " $3}' "$statusfile" 2>/dev/null)
  rss=$(awk '/^VmRSS:/ {print $2 " " $3}' "$statusfile" 2>/dev/null)
  echo "  rmp rss ($label): VmHWM=${hwm:-unknown} VmRSS=${rss:-unknown}" \
    | tee -a "$WORKDIR/summary.txt"
  printf '%s VmHWM=%s VmRSS=%s\n' "$label" "${hwm:-unknown}" "${rss:-unknown}" \
    >> "$WORKDIR/rmp_rss"
  return 0
}

#--------------------------------------------------------------------------
# The submissions
#--------------------------------------------------------------------------
DONE_MARK='============== DECOMP Solution Info [END  ]:'
ALT_MARK='Alps0261I '

# Lines of rmp.out/rmp.err/sub*.out already consumed by earlier submissions, so
# each segment can be cut out afterwards.
#
# The logs are SPLIT BY OFFSET rather than rotated on disk. Renaming rmp.out
# between submissions would not work: the RMP service holds the file open, so it
# would keep appending to the same inode under its new name and the second
# solve's output would land in the first solve's file.
declare -A CONSUMED_LINES=()

file_lines() {
  local f="$1"
  [ -f "$f" ] || { printf '0'; return; }
  wc -l < "$f" | tr -d ' '
}

submission_index=0
for spec in "${SUBMISSIONS[@]}"; do
  scenario="${spec%%:*}"
  scenario_src="${spec#*:}"
  submission_index=$((submission_index + 1))

  echo "--- submission $submission_index: $scenario ($scenario_src) ---" \
    | tee -a "$WORKDIR/summary.txt"

  # Where each stream stood before this submission.
  for f in rmp.out rmp.err app.out app.err sub1.out sub2.out sub3.out; do
    CONSUMED_LINES["$f"]=$(file_lines "$WORKDIR/$f")
  done

  # Install the scenario. pf_App reads Pf.zpl from its cwd at submission time
  # and ships the source inside the RMP module, so swapping the file between
  # submissions is what makes the second solve a DIFFERENT problem -- which is
  # the point: the RMP must re-run Zimpl and rebuild, not replay run 1.
  cp -f "$REPO_ROOT/app/$scenario_src" "$WORKDIR/app/Pf.zpl" \
    || fail "could not install $scenario_src as app/Pf.zpl"
  echo "  installed $scenario_src as app/Pf.zpl" | tee -a "$WORKDIR/summary.txt"

  # Services must still be healthy BEFORE we submit, or a failure below would be
  # misattributed to this submission.
  check_pids_alive "before submission $submission_index" \
    || fail "a service died before submission $submission_index"

  # The app: a fresh process per submission, appending to the same app.out.
  app_fifo="$WORKDIR/stdin/app$submission_index.fifo"
  rm -f "$app_fifo"
  mkfifo "$app_fifo" || fail "could not create app fifo"
  exec {APP_FD}<>"$app_fifo" || fail "could not open app fifo"
  FIFO_FDS+=("$APP_FD")

  ( cd "$WORKDIR/app" && exec stdbuf -oL -eL ./pf_App --demo -DCPSInfoRepo "localhost:$INFOREPO_PORT" ) \
    <&"$APP_FD" >> "$WORKDIR/app.out" 2>> "$WORKDIR/app.err" &
  APP_PID=$!
  echo "  launched app (pf_App) pid=$APP_PID for submission $submission_index" \
    | tee -a "$WORKDIR/summary.txt"

  # The app publishes the overall problem automatically once it has resolved its
  # services; no operator input triggers the solve.
  pf_lib_wait_for_count "$WORKDIR/app.out" "$PF_MARK_APP_SERVICES_RETRIEVED" "$submission_index" 180 \
    "app service-discovery reply (submission $submission_index)" \
    || fail "app never received a UTILIZE reply on submission $submission_index"

  # Done when the completion marker has appeared once per submission so far.
  echo "  solving (timeout ${TIMEOUT}s)..." | tee -a "$WORKDIR/summary.txt"
  SOLVE_START=$(date +%s)
  waited=0
  solved=0
  while [ "$waited" -lt $((TIMEOUT * 10)) ]; do
    have_done=$(pf_lib_count_matches "$WORKDIR/rmp.out" "$DONE_MARK")
    have_alt=$(pf_lib_count_matches "$WORKDIR/rmp.out" "$ALT_MARK")
    if [ "$have_done" -ge "$submission_index" ] || [ "$have_alt" -ge "$submission_index" ]; then
      solved=1
      break
    fi
    sleep 0.1
    waited=$((waited + 1))
  done
  SOLVE_ELAPSED=$(( $(date +%s) - SOLVE_START ))

  [ "$solved" = 1 ] \
    || fail "submission $submission_index ($scenario): no solution block $submission_index in rmp.out within ${TIMEOUT}s"
  echo "  solve $submission_index completed in ${SOLVE_ELAPSED}s" | tee -a "$WORKDIR/summary.txt"

  # Let the RMP flush the rest of its solution block before the segment is cut.
  sleep 2

  # Retire this submission's app so the next one does not collide with it on the
  # same service id. The services stay up -- that is the whole point.
  if kill -0 "$APP_PID" 2>/dev/null; then
    printf '1\n' >&"$APP_FD" 2>/dev/null
    kill -TERM "$APP_PID" 2>/dev/null
    app_waited=0
    while [ "$app_waited" -lt 100 ] && kill -0 "$APP_PID" 2>/dev/null; do
      printf '1\n' >&"$APP_FD" 2>/dev/null
      sleep 0.1
      app_waited=$((app_waited + 1))
    done
    kill -0 "$APP_PID" 2>/dev/null && kill -KILL "$APP_PID" 2>/dev/null
  fi
  { wait "$APP_PID"; } 2>/dev/null
  APP_PID=""
  echo "  app for submission $submission_index retired" | tee -a "$WORKDIR/summary.txt"

  # Services must have survived the solve.
  check_pids_alive "after submission $submission_index" \
    || fail "a service died during submission $submission_index"

  # Recorded while the service is still alive -- /proc disappears with it.
  report_rmp_rss "after submission $submission_index"

  #------------------------------------------------------------------------
  # Cut this submission's segment into its own assertion view, so
  # assert_scenario.sh can be reused unchanged.
  #------------------------------------------------------------------------
  ASSERT_DIR="$WORKDIR/assert$submission_index"
  rm -rf "${ASSERT_DIR:?}"
  mkdir -p "$ASSERT_DIR" || fail "could not create $ASSERT_DIR"

  for f in rmp.out rmp.err app.out app.err sub1.out sub2.out sub3.out; do
    start=$(( ${CONSUMED_LINES["$f"]} + 1 ))
    if [ -f "$WORKDIR/$f" ]; then
      tail -n "+$start" "$WORKDIR/$f" > "$ASSERT_DIR/$f" 2>/dev/null
    else
      : > "$ASSERT_DIR/$f"
    fi
  done

  # assert_scenario.sh derives the subproblem set from the staged sub* dirs and
  # reads each service id from them, so mirror just those files.
  for s in sub1 sub2 sub3; do
    mkdir -p "$ASSERT_DIR/$s"
    cp -f "$WORKDIR/$s/pf_Subprob_Service_Id.ini" "$ASSERT_DIR/$s/" 2>/dev/null
  done

  echo "  segment $submission_index: $(wc -l < "$ASSERT_DIR/rmp.out") rmp.out line(s) captured" \
    | tee -a "$WORKDIR/summary.txt"

  #------------------------------------------------------------------------
  # Assert this submission, strictly.
  #------------------------------------------------------------------------
  echo "--- asserting submission $submission_index ($scenario, strict) ---" \
    | tee -a "$WORKDIR/summary.txt"
  "$REPO_ROOT/tests/e2e/assert_scenario.sh" "$ASSERT_DIR" "$scenario" strict 2>&1 \
    | tee -a "$WORKDIR/summary.txt"
  rc="${PIPESTATUS[0]}"
  [ "$rc" = 0 ] || fail "submission $submission_index ($scenario) failed its strict assertions"

  # Degradation must be EMPTY on the second submission: a reused RMP that had
  # quietly lost a subproblem service could still reach a plausible objective by
  # pricing locally, and that must not count as a reuse.
  DEGRADED_COUNT=$(pf_lib_count_matches "$ASSERT_DIR/rmp.err" 'transport.timeout')
  if [ "$DEGRADED_COUNT" -eq 0 ]; then
    echo "PASS  degradation: submission $submission_index recorded no transport.timeout" \
      | tee -a "$WORKDIR/summary.txt"
  else
    fail "submission $submission_index recorded $DEGRADED_COUNT transport.timeout record(s); a degraded solve is not a valid reuse"
  fi
done

#--------------------------------------------------------------------------
# The reuse assertions proper
#--------------------------------------------------------------------------
echo "--- reuse assertions ---" | tee -a "$WORKDIR/summary.txt"
REUSE_FAILURES=0

# 1. The RMP served both solves without restarting. Its banner prints once per
#    process, so a second banner means the process is replaced.
RMP_BANNERS=$(pf_lib_count_matches "$WORKDIR/rmp.out" "$(pf_lib_banner_for rmp)")
if [ "$RMP_BANNERS" -eq 1 ]; then
  echo "PASS  reuse: the RMP printed its startup banner exactly once across both solves" \
    | tee -a "$WORKDIR/summary.txt"
else
  echo "FAIL  reuse: the RMP printed its startup banner $RMP_BANNERS times, so it restarted" \
    | tee -a "$WORKDIR/summary.txt"
  REUSE_FAILURES=$((REUSE_FAILURES + 1))
fi

# 2. Two solves really did land in one RMP log.
SOLVE_COUNT=$(pf_lib_count_matches "$WORKDIR/rmp.out" "$ALT_MARK")
if [ "$SOLVE_COUNT" -ge 2 ]; then
  echo "PASS  reuse: $SOLVE_COUNT solve completion marker(s) in a single RMP output stream" \
    | tee -a "$WORKDIR/summary.txt"
else
  echo "FAIL  reuse: only $SOLVE_COUNT solve completion marker(s) in the RMP output stream" \
    | tee -a "$WORKDIR/summary.txt"
  REUSE_FAILURES=$((REUSE_FAILURES + 1))
fi

# 3. Every recorded service pid is unchanged and alive, right up to teardown.
if check_pids_alive "final"; then
  echo "PASS  reuse: every service pid is unchanged and alive after both submissions" \
    | tee -a "$WORKDIR/summary.txt"
else
  echo "FAIL  reuse: at least one service pid changed or died" | tee -a "$WORKDIR/summary.txt"
  REUSE_FAILURES=$((REUSE_FAILURES + 1))
fi

{
  echo "--- final service pids ---"
  for entry in "${BASELINE_PIDS[@]}"; do
    name="${entry%%=*}"
    pid="${entry#*=}"
    if kill -0 "$pid" 2>/dev/null; then
      echo "  $name pid=$pid ALIVE (unchanged)"
    else
      echo "  $name pid=$pid DEAD"
    fi
  done
} | tee -a "$WORKDIR/summary.txt"

RUN_END=$(date +%s)
ELAPSED=$((RUN_END - RUN_START))
echo "wall clock    : ${ELAPSED}s" | tee -a "$WORKDIR/summary.txt"

teardown

echo "----" | tee -a "$WORKDIR/summary.txt"
if [ "$REUSE_FAILURES" != 0 ]; then
  echo "RESULT: FAIL (reuse, ${ELAPSED}s): $REUSE_FAILURES reuse assertion(s) failed -- workdir retained: $WORKDIR" \
    | tee -a "$WORKDIR/summary.txt" >&2
  exit 1
fi

echo "RESULT: PASS (reuse, ${ELAPSED}s) -- one constellation, two solves, 4.75 then 5.33" \
  | tee -a "$WORKDIR/summary.txt"
if [ "$KEEP" = 1 ]; then
  echo "workdir retained: $WORKDIR"
else
  echo "removing workdir (pass --keep to retain): $WORKDIR"
  pf_lib_remove_workdir "$WORKDIR" "${WORKDIR_SUPPLIED:-0}"
fi
exit 0
