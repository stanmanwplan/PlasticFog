#!/usr/bin/env bash
#
# run_workbench.sh -- the WORKBENCH lane (scenario wb-basic).
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# WHAT THIS IS.
#
# Every other lane in this harness drives pf_App directly. This one drives the
# FRONT END: a thin `pf` CLI speaking JSON Lines over a Unix-domain socket to a
# resident pf_Conductor, which is the thing that reaches the runtime. The
# constellation underneath is byte-for-byte the one run_nested.sh stages --
# nine processes, two RMP services, one mid -- because the point of the lane
# is that the FRONT END reaches the same answer, not that a new topology does.
#
#     pf  --(JSON Lines / AF_UNIX)-->  pf_Conductor  --(exec)-->  pf_App
#                                            |                      |
#                                       pf_Catalog              DDS/OpenDDS
#
# THE CONSTELLATION IS STAGED EXACTLY AS run_nested.sh STAGES IT, with ONE
# deliberate difference: wb001's models and data are NOT copied into app/. They
# come out of the catalog. run.submit exports the revision into the run
# directory and points pf_App's --source-root at that export, so a green lane
# is evidence that a revision stored by `pf spec import` is sufficient on its
# own to re-solve. A lane that also staged the fixture into app/ could not tell
# the two apart.
#
# app/ is NOT empty of models, and the asserter says so rather than pretending
# otherwise: it is a copy of the repository's app/, which carries the pf001 and
# pf002 demo models including a Pf.zpl of its own. assert_wb_basic.sh therefore
# asserts the claim that actually distinguishes the sources -- that none of
# wb001's own resources are in app/, and that the Pf.zpl that IS there is a
# different file from wb001's.
#
# THE ORACLE IS NOT RESTATED HERE. assert_wb_basic.sh reads ORACLE_OBJ out of
# assert_nested.sh, so the two lanes cannot drift: if the nested oracle ever
# moves, this lane moves with it or fails loudly.
#
# WHY THE CONDUCTOR IS LAUNCHED LIKE A SERVICE. It is held on a fifo, its pid
# is recorded, and it is torn down by the same trap every other process is --
# the lib.sh convention. It is started with --foreground precisely so that it
# STAYS the process the harness tracks; a detached daemon would be a process
# this script started and could not account for.
#
# THE CATALOG IS A SCRATCH DATABASE UNDER THE RUN DIRECTORY. No run of this
# lane reads or writes the user's real catalog or the user's real control
# socket: PF_CATALOG_DB and --socket both point inside $WORKDIR.
#
# THE SCENARIOS (the DEFAULT IS wb-basic, so the BARE INVOCATION runs it).
#
#   wb-basic     the front end over the nested pf003m
#                constellation the harness itself stages.
#   wb-spawn     NO harness-started constellation. `pf deploy start` spawns
#                everything -- InfoRepo, Register, OverallProblem, the RMP and
#                three subproblem services -- and `pf deploy stop` drains
#                exactly what it started.
#   wb-discover  the harness pre-starts the constellation exactly as
#                run_generalized.sh does; the document's bindings use `query`,
#                so the deployment ATTACHES and spawns nothing, and stopping it
#                leaves the harness's services running.
#   wb-auto      bindings use auto [query, spawn] against an EMPTY registry, so
#                the query arm fails and the spawn arm fires -- and the query
#                arm's reason is recorded rather than merely implied.
#
# FOUR MORE split along one line: three drive the
# SCHEDULER and the RESULTS PLANE over the nested constellation the harness
# stages, and one drives the LOG ROUTER over a constellation the deployment
# spawned, because captured per-service streams exist only where the supervisor
# started the processes.
#
#   wb-repeat     a runSpec CAMPAIGN: counted count=3 with warm start carried,
#                 then a second campaign on a 2-second interval. Three pf_run
#                 rows per campaign, the same objective every run, and
#                 cacheHit=1 on the carried ones -- the standing guard.
#   wb-continuous continuous bounded by stop.maxRuns=3 with ONE injected
#                 failing tick, so the consecutiveFailures accounting is
#                 observed rising and resetting rather than asserted.
#   wb-results    the REPLAY-EQUALITY oracle: a returnScopes run's exported
#                 JSONL, canonicalized, against the results document the run
#                 itself wrote. Every envelope exactly once, the root's
#                 flagged final, every non-root scope labelled
#                 intermediate/local.
#   wb-logs       a SPAWNED deployment, then `pf logs`: fan-in labelling over
#                 two services, the silent default proved silent, and a tmux
#                 pane killed mid-lane to show that nothing depends on it.
#
# THE PROVIDER LANES. `pf deploy start` takes a
# PROFILE FILE (--profile, pf_Conductor_DeployProfile.h) that places each
# spawned process on a host under a provider; these lanes write their own
# profile under the workdir and run the wb002 spawn deployment through it.
#
#   wb-launch     every process on this host through pf_Launch (provider
#                 `launch`, address 127.0.0.1 in THE FORM): the remote path's
#                 single-host twin -- the conductor's child is the launcher,
#                 the service the launcher's; the stream relayed into the same
#                 <instance>.log; `deploy stop` drained through the channel
#                 (drainedBy=term). Registered ungated as pf_e2e_wb_launch.
#   wb-named      the DOCUMENT-NAMED CHILDREN: the committed four-child
#                 performance exemplar (tests/fixtures/perf/f1_exemplar), whose
#                 children name their service ids outright, deployed through a
#                 profile whose priceSubproblem placement says "spawn": true.
#                 The harness stands up the InfoRepo, the Register, the
#                 OverallProblem service and the root master at the document's
#                 own ids; `pf deploy start` spawns the four children through
#                 pf_Launch on this host, each staged from sub1/ with its id
#                 file rewritten to the document's id. The lane gates the four
#                 registrations itself (the deployment owns no Register) and
#                 the run meets the exemplar's manifest oracle
#                 (assert_wb_named.sh). Registered ungated as pf_e2e_wb_named.
#   wb-remote-1 .. wb-remote-7
#                 the two-host lanes RL-1 to RL-7 (docs/design/deployment_
#                 supervisor.md s11): they take a BASE profile (--profile FILE:
#                 hosts, conductorHost, infoRepo, onChannelLoss) and write the
#                 placements each needs; registered under label `remote`,
#                 Skipped (exit 77) when PF_REMOTE_PROFILE names no readable
#                 file.
#   wb-fail-1 .. wb-fail-10
#                 the FAULT lanes RF-1 to RF-10 on the
#                 wb002 LIMITS document -- one fault each (a leaf killed at the
#                 barrier or in a round, frozen, its channel or its conductor
#                 killed, a leaf or the Register restarted, the InfoRepo
#                 killed, a leaf excluded by the Register's liveness window),
#                 placed by the pid a status row of THIS deployment named;
#                 RF-1..7 and RF-10 on the remote host (the same gate), RF-8
#                 and RF-9 on this host through pf_Launch (assert_wb_fail.sh).
#
# WHY THE CAMPAIGN LANES DO NOT SPAWN. This build stages exactly ONE RMP
# directory, so a NESTED topology cannot be spawned at all
# -- and the fixture the results oracle needs is the nested returnScopes
# copy, because only a MID holds an envelope of its own. The campaign lanes
# therefore run against the constellation this harness starts, which is what
# wb-basic does too. What "spawned" would add is who started the
# processes, and that is exactly what wb-spawn and wb-logs already prove.
#
# THE SOCKET LIVES OUTSIDE THE WORKDIR. A socket inside $WORKDIR would make its
# path length depend on where the repository is checked out (86 bytes in one
# checkout and 110 in another were measured, against the AF_UNIX limit of
# 107). Every scenario defaults its control socket to a SHORT per-run path
# (/tmp/pf-wb-<UTC>/conductor.sock, created 0700 and removed at teardown), and
# staging performs a PATH-BUDGET CHECK that fails fast with the byte count if
# any socket path would exceed the limit. The WORKDIR is
# tests/e2e/.runs/<UTC>-<scenario>, and --workdir overrides it.
#
# Usage:
#   tests/e2e/run_workbench.sh                        # wb-basic, domain 250, port 12350
#   tests/e2e/run_workbench.sh --scenario wb-spawn
#   tests/e2e/run_workbench.sh --keep
#
# Exit status: 0 PASS, 1 FAIL, 2 usage error.
#
# Deliberately no `set -e`, the run_engines.sh model: every failure path must
# reach the teardown trap, so an exit status is produced by the assertion step
# rather than by the first command that happened to fail.

# Deliberately no `set -e`: every failure path must reach the teardown trap.
set -uo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
. "$REPO_ROOT/tests/e2e/lib.sh"

BUILD_DIR="${PF_BUILD_DIR:-$REPO_ROOT/build}"

SCENARIO="wb-basic"
FIXTURE_DIR="$REPO_ROOT/tests/fixtures/wb001"
PROBLEM_DEF="Wb_001.problem.json"
APP_ID="wb001.nested"

DOMAIN=250
INFOREPO_PORT=12350
TIMEOUT=300
WORKDIR=""
SOCK_DIR=""
KEEP=0
# The base deploy profile of a wb-remote lane (--profile FILE), and the
# per-scenario profile the lane writes and passes to `pf deploy plan|start`.
BASE_PROFILE=""
LANE_PROFILE=""

# THE AF_UNIX PATH BUDGET. sockaddr_un.sun_path is 108 bytes including the
# terminator, so 107 is the longest path that can be bound. Spelled once, and
# checked rather than hoped for.
SOCKET_PATH_LIMIT=107

# M's service id, and the model install rule, are the nested lane's. rmp2 is M.
MID_SERVICE_ID=1048
ROOT_MODEL_SRC="Pf.zpl"

REGISTRANTS=(ovr rmp rmp2 sub1 sub2 sub3)
REGISTER_MARK="$PF_LIB_REGISTER_ACK_MARK"

usage() {
  cat >&2 <<'USAGE'
Usage: run_workbench.sh [options]

  --scenario NAME          wb-basic (default) | wb-spawn | wb-discover | wb-auto
                           | wb-repeat | wb-continuous | wb-results | wb-logs
                           | wb-launch | wb-named | wb-remote-1 .. wb-remote-7
                           | wb-fail-1 .. wb-fail-11 (net4b: the fault lanes)
  --profile FILE           The BASE deploy profile of a wb-remote lane (its hosts,
                           conductorHost, infoRepo, onChannelLoss); the lane writes
                           its own placements into a copy under the workdir.
                           wb-launch needs none (it writes a one-host profile).
  --domain N               DDS domain id                    (default 250)
  --inforepo-port P        DCPSInfoRepo TCP port            (default 12350)
  --timeout S              Seconds to wait for the campaign (default 300)
  --workdir DIR            Staging directory                (default tests/e2e/.runs/<UTC>-<scenario>)
  --sock-dir DIR           Control-socket directory         (default /tmp/pf-wb-<UTC>)
                           The socket lives OUTSIDE the workdir so its path
                           cannot depend on the checkout depth; see TW-F1 in
                           the header. A directory long enough to push the
                           socket past AF_UNIX's 107 bytes is refused at
                           staging with the byte count.
  --keep                   Retain the workdir on success (always retained on failure)

wb-basic  drives the front end over the nested pf003m constellation the harness
          stages: spec import -> spec validate -> run --wait -> command ->
          conductor stop.
wb-spawn  starts NOTHING itself; `pf deploy start` spawns the whole
          constellation and `pf deploy stop` drains exactly what it started.
wb-discover  pre-starts the constellation as run_generalized.sh does; the
          deployment attaches and spawns nothing.
wb-auto   auto [query, spawn] against an empty registry: the spawn arm fires.
wb-repeat runSpec counted x3 then interval 2s, warm start carried, on the
          nested constellation this harness starts.
wb-continuous  continuous bounded by stop.maxRuns with one injected failing
          tick, so consecutiveFailures is observed rather than asserted.
wb-results  the replay-equality oracle over a returnScopes run.
wb-logs   a spawned deployment, then `pf logs`: fan-in, silence, tmux.
wb-launch every process through pf_Launch on this host (provider launch).
wb-named  the f1 exemplar's four document-named children spawned through
          pf_Launch under their own ids, over the constellation the harness stages.
wb-remote-N  the two-host lanes RL-1..7 against the base profile's remote host.

Exit status: 0 PASS, 1 FAIL, 2 usage error.
USAGE
}

while [ $# -gt 0 ]; do
  case "$1" in
    --scenario)      SCENARIO="${2:-}";      shift 2 ;;
    --sock-dir)      SOCK_DIR="${2:-}"; SOCK_DIR_SUPPLIED=1; shift 2 ;;
    --domain)        DOMAIN="${2:-}";        shift 2 ;;
    --inforepo-port) INFOREPO_PORT="${2:-}"; shift 2 ;;
    --timeout)       TIMEOUT="${2:-}";       shift 2 ;;
    --workdir)       WORKDIR="${2:-}"; WORKDIR_SUPPLIED=1; shift 2 ;;
    --profile)       BASE_PROFILE="${2:-}";  shift 2 ;;
    --keep)          KEEP=1;                 shift ;;
    -h|--help)       usage; exit 0 ;;
    *) echo "unknown argument: $1" >&2; usage; exit 2 ;;
  esac
done

#--------------------------------------------------------------------------
# The scenario, and what it changes.
#
# ONLY the fixture, the document and the drive step differ. The staging, the
# launch discipline, the teardown trap and the assertion contract are one
# shape, which is what makes a green wb-spawn evidence about DEPLOYMENT rather
# than about a second harness.
#--------------------------------------------------------------------------
# NAME=VALUE pairs a scenario puts on its conductor's line (`env ... pf_Conductor`),
# inherited by every process the deployment spawns on this host; empty for every other scenario.
declare -a CONDUCTOR_ENV=()

case "$SCENARIO" in
  wb-basic)
    FIXTURE_DIR="$REPO_ROOT/tests/fixtures/wb001"
    PROBLEM_DEF="Wb_001.problem.json"
    APP_ID="wb001.nested"
    ASSERTER="assert_wb_basic.sh"
    ;;
  wb-spawn)
    FIXTURE_DIR="$REPO_ROOT/tests/fixtures/wb002"
    PROBLEM_DEF="Wb_002_spawn.problem.json"
    APP_ID="wb002.spawn"
    ASSERTER="assert_wb_spawn.sh"
    ;;
  wb-discover)
    FIXTURE_DIR="$REPO_ROOT/tests/fixtures/wb002"
    PROBLEM_DEF="Wb_002_query.problem.json"
    APP_ID="wb002.query"
    ASSERTER="assert_wb_discover.sh"
    ;;
  wb-auto)
    FIXTURE_DIR="$REPO_ROOT/tests/fixtures/wb002"
    PROBLEM_DEF="Wb_002_auto.problem.json"
    APP_ID="wb002.auto"
    ASSERTER="assert_wb_auto.sh"
    ;;
  # The three campaign/results scenarios stage the NESTED
  # constellation exactly as wb-basic does -- same nine processes, same rmp2,
  # same oracle of 5.0 -- because what is under test is the scheduler and the
  # results plane, not a second topology.
  wb-repeat)
    FIXTURE_DIR="$REPO_ROOT/tests/fixtures/wb003"
    PROBLEM_DEF="Wb_003_repeat.problem.json"
    APP_ID="wb003.repeat"
    ASSERTER="assert_wb_repeat.sh"
    ;;
  wb-continuous)
    FIXTURE_DIR="$REPO_ROOT/tests/fixtures/wb003"
    PROBLEM_DEF="Wb_003_continuous.problem.json"
    APP_ID="wb003.continuous"
    ASSERTER="assert_wb_continuous.sh"
    ;;
  wb-results)
    FIXTURE_DIR="$REPO_ROOT/tests/fixtures/wb003"
    PROBLEM_DEF="Wb_003_scopes.problem.json"
    APP_ID="wb003.scopes"
    ASSERTER="assert_wb_results.sh"
    ;;
  # wb-logs is the ONE of the four that spawns, because the supervisor's
  # captured per-service streams are the thing the router routes and they
  # exist only where the supervisor started the process.
  wb-logs)
    FIXTURE_DIR="$REPO_ROOT/tests/fixtures/wb002"
    PROBLEM_DEF="Wb_002_spawn.problem.json"
    APP_ID="wb002.spawn"
    ASSERTER="assert_wb_logs.sh"
    ;;
  # The launch provider on this host -- the wb002 spawn
  # deployment, every process the child of pf_Launch.
  wb-launch)
    FIXTURE_DIR="$REPO_ROOT/tests/fixtures/wb002"
    PROBLEM_DEF="Wb_002_spawn.problem.json"
    APP_ID="wb002.spawn"
    ASSERTER="assert_wb_launch.sh"
    ;;
  # The document-named children -- the four-child performance exemplar,
  # its children spawned by the deployment under their document ids. The app
  # id is the import's own: the file stem.
  wb-named)
    FIXTURE_DIR="$REPO_ROOT/tests/fixtures/perf/f1_exemplar"
    PROBLEM_DEF="Pf_f1_exemplar.problem.json"
    APP_ID="Pf_f1_exemplar"
    ASSERTER="assert_wb_named.sh"
    ;;
  # The two-host lanes RL-1 to RL-7, each the wb002 spawn
  # deployment against the base profile's remote host (assert_wb_remote.sh).
  wb-remote-1|wb-remote-2|wb-remote-3|wb-remote-4|wb-remote-5|wb-remote-6|wb-remote-7)
    FIXTURE_DIR="$REPO_ROOT/tests/fixtures/wb002"
    PROBLEM_DEF="Wb_002_spawn.problem.json"
    APP_ID="wb002.spawn"
    ASSERTER="assert_wb_remote.sh"
    # THE GATE (the cuOpt lanes' pattern):
    # the base profile is --profile FILE, else $PF_REMOTE_PROFILE. Neither
    # naming a readable file prints ONE SKIP line and exits 77, which the
    # registration's SKIP_RETURN_CODE makes ctest report as Skipped -- a host
    # with no second host neither fails these lanes nor passes them.
    [ -n "$BASE_PROFILE" ] || BASE_PROFILE="${PF_REMOTE_PROFILE:-}"
    if [ -z "$BASE_PROFILE" ] || [ ! -r "$BASE_PROFILE" ]; then
      echo "SKIP ($SCENARIO): PF_REMOTE_PROFILE names no readable deploy profile (${BASE_PROFILE:-unset}); pass --profile FILE or set it"
      exit 77
    fi
    ;;
  # THE FAULT LANES RF-1 to RF-10 -- the wb002 LIMITS
  # deployment (readiness 60 s, reply 90 s) with ONE fault each; RF-1 to RF-7 and
  # RF-10 need the remote host (the RL lanes' gate), RF-8 and RF-9 run on this
  # host alone through pf_Launch; RF-3, RF-8 and RF-9 put a variable on the
  # conductor's line (assert_wb_fail.sh).
  wb-fail-1|wb-fail-2|wb-fail-3|wb-fail-4|wb-fail-5|wb-fail-6|wb-fail-7|wb-fail-8|wb-fail-9|wb-fail-10|wb-fail-11)
    FIXTURE_DIR="$REPO_ROOT/tests/fixtures/wb002"
    PROBLEM_DEF="Wb_002_limits.problem.json"
    APP_ID="wb002.limits"
    ASSERTER="assert_wb_fail.sh"
    case "$SCENARIO" in
      wb-fail-3) CONDUCTOR_ENV=(PF_MISSING_SUBPROB_POLICY=abort) ;;
      wb-fail-8) CONDUCTOR_ENV=(PF_CHAOS=delay_module_adoption_ms:20000) ;;
      wb-fail-9) CONDUCTOR_ENV=(PF_LIVENESS_WINDOW_SECONDS=10) ;;
    esac
    case "$SCENARIO" in
      wb-fail-8|wb-fail-9|wb-fail-11) ;;
      *)
        [ -n "$BASE_PROFILE" ] || BASE_PROFILE="${PF_REMOTE_PROFILE:-}"
        if [ -z "$BASE_PROFILE" ] || [ ! -r "$BASE_PROFILE" ]; then
          echo "SKIP ($SCENARIO): PF_REMOTE_PROFILE names no readable deploy profile (${BASE_PROFILE:-unset}); pass --profile FILE or set it"
          exit 77
        fi ;;
    esac
    ;;
  *)
    echo "run_workbench.sh: --scenario must be wb-basic, wb-spawn, wb-discover, wb-auto, wb-repeat, wb-continuous, wb-results, wb-logs, wb-launch, wb-named, wb-remote-1..7 or wb-fail-1..11" >&2
    usage
    exit 2
    ;;
esac

RUN_STAMP="$(date -u +%Y%m%dT%H%M%SZ)"

if [ -z "$WORKDIR" ]; then
  WORKDIR="$REPO_ROOT/tests/e2e/.runs/$RUN_STAMP-$SCENARIO"
fi
mkdir -p "$WORKDIR" || exit 1
WORKDIR="$(cd "$WORKDIR" && pwd)"

# HYG: the retention policy (lib.sh, pf_lib_prune_runs), called as this
# run's own workdir exists and is the newest. It writes to stderr only.
case "$WORKDIR" in
  "$REPO_ROOT/tests/e2e/.runs/"*) pf_lib_prune_runs "$REPO_ROOT/tests/e2e/.runs" "${PF_RUNS_KEEP:-20}" || true ;;
esac

#--------------------------------------------------------------------------
# TW-F1: THE SOCKET DIRECTORY, AND THE PATH BUDGET.
#
# The socket is deliberately NOT under $WORKDIR. The workdir sits inside the
# checkout, so its depth is a property of where somebody cloned the repository,
# and binding an AF_UNIX socket under it made the lane's success depend on that
# -- measured at 86 bytes in one checkout and 110 in another, against a limit
# of 107.
#
# The budget is CHECKED, with the byte count in the message, in the same style
# the conductor's own diagnostic uses. A refusal here costs a second; the
# failure it replaces cost an investigation.
#--------------------------------------------------------------------------
if [ -z "$SOCK_DIR" ]; then
  SOCK_DIR="/tmp/pf-wb-$RUN_STAMP-$$"
fi
mkdir -p "$SOCK_DIR" || { echo "run_workbench.sh: could not create $SOCK_DIR" >&2; exit 1; }
# a socket directory the caller named is the caller's: its mode and its contents are left as they are
[ "${SOCK_DIR_SUPPLIED:-0}" = 1 ] || chmod 700 "$SOCK_DIR" 2>/dev/null

check_socket_budget() {
  local path="$1" label="$2" bytes
  bytes=${#path}
  if [ "$bytes" -gt "$SOCKET_PATH_LIMIT" ]; then
    echo "run_workbench.sh: the $label socket path is too long for AF_UNIX (${bytes} bytes, limit ${SOCKET_PATH_LIMIT}): $path" >&2
    echo "run_workbench.sh: pass a shorter --sock-dir; the socket does not have to live near the workdir" >&2
    return 1
  fi
  echo "  socket budget ok: $label is ${bytes} of ${SOCKET_PATH_LIMIT} bytes" >> "$WORKDIR/socket_budget.txt"
  return 0
}

: > "$WORKDIR/socket_budget.txt"
check_socket_budget "$SOCK_DIR/conductor.sock" "control" || exit 1
check_socket_budget "$SOCK_DIR/probe.sock" "autostart-probe" || exit 1

#--------------------------------------------------------------------------
# Teardown -- runs on every exit path
#--------------------------------------------------------------------------
declare -a PIDS=()
declare -a PIDNAMES=()
declare -a FIFO_FDS=()
INFOREPO_PID=""
AUTOSTART_PID=""
CONDUCTOR_PID=""
TORN_DOWN=0

# remote_census -- `ssh <target> pgrep -a pf_`: the count, and the lines.
# Defined BEFORE teardown() and the run-root guard: the guard's refusal exits
# through the EXIT trap, whose teardown calls it.
remote_census() {
  ssh -n -o BatchMode=yes -o ConnectTimeout=10 "$REMOTE_TARGET" 'pgrep -a pf_ ; pgrep -a pf_Launch' 2>/dev/null \
    | sort -u > "$WORKDIR/out/remote_census_${1}.txt"
  wc -l < "$WORKDIR/out/remote_census_${1}.txt"
}

teardown() {
  [ "$TORN_DOWN" = 1 ] && return
  TORN_DOWN=1

  echo "--- teardown ---" | tee -a "$WORKDIR/summary.txt"

  # THE AUTOSTART PROBE'S DAEMON IS ACCOUNTED FOR EVEN IF IT IS NOT STOPPED.
  # It detaches by design, so it is not in PIDS; a probe that failed halfway
  # would otherwise leave a conductor running after this script exits.
  if [ -n "$AUTOSTART_PID" ] && kill -0 "$AUTOSTART_PID" 2>/dev/null; then
    echo "  autostart probe daemon $AUTOSTART_PID was still alive; stopping it" \
      | tee -a "$WORKDIR/summary.txt"
    kill -TERM "$AUTOSTART_PID" 2>/dev/null
  fi

  local i
  for i in "${!PIDS[@]}"; do
    kill -TERM "${PIDS[$i]}" 2>/dev/null
  done

  # pf_App, pf_RegService and pf_OvrService block in `cin >>`, and std::signal
  # installs with restart semantics, so the blocked read resumes rather than
  # failing. It must be a real token.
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

  for fd in "${FIFO_FDS[@]}"; do eval "exec ${fd}>&-" 2>/dev/null; done

  # THE REMOTE HOST. Every launcher this lane's deployment
  # started there is asked to drain (`--drain`, which answers `gone` or the
  # exit when it already ended) -- the run directories the status rows named
  # are in remote_rundirs.txt -- and the remote run root is removed by its
  # path. Nothing else on that host is touched.
  if [ -n "${REMOTE_TARGET:-}" ] && [ -n "${REMOTE_RUNROOT:-}" ]; then
    if [ -s "$WORKDIR/out/remote_rundirs.txt" ]; then
      while read -r rd; do
        [ -n "$rd" ] || continue
        echo "  remote drain of $rd: $(remote_launcher --drain "$rd" | head -1)" | tee -a "$WORKDIR/summary.txt"
      done < "$WORKDIR/out/remote_rundirs.txt"
    fi
    echo "  remote census at teardown: $(remote_census teardown) line(s)" | tee -a "$WORKDIR/summary.txt"
    case "$REMOTE_RUNROOT" in
      /tmp/*)
        # Only a root whose marker carries THIS lane's stamp.
        marker_now=$(ssh -n -o BatchMode=yes -o ConnectTimeout=10 "$REMOTE_TARGET" "cat '$REMOTE_RUNROOT/.pf_lane_run_root' 2>/dev/null" 2>/dev/null)
        if [ -n "${LANE_RUN_ROOT_STAMP:-}" ] && [ "$marker_now" = "$LANE_RUN_ROOT_STAMP" ]; then
          ssh -o BatchMode=yes -o ConnectTimeout=10 "$REMOTE_TARGET" "rm -rf '${REMOTE_RUNROOT}'" 2>/dev/null \
            && echo "  remote run root $REMOTE_RUNROOT removed (its marker was this lane's)" | tee -a "$WORKDIR/summary.txt"
        else
          echo "  remote run root $REMOTE_RUNROOT is not this lane's; left in place" | tee -a "$WORKDIR/summary.txt"
        fi ;;
      *) echo "  remote run root $REMOTE_RUNROOT is not under /tmp and was left in place" | tee -a "$WORKDIR/summary.txt" ;;
    esac
  fi

  # THE SHORT SOCKET DIRECTORY IS THIS RUN'S, so this run removes it. It is
  # named with a UTC stamp and this shell's pid, so no other run can be inside
  # it, and rm is guarded by the same :? every workdir removal in this harness
  # uses.
  # A socket directory the caller named (--sock-dir) is the caller's and is kept.
  if [ -n "${SOCK_DIR:-}" ] && [ -d "$SOCK_DIR" ] && [ "${SOCK_DIR_SUPPLIED:-0}" != 1 ]; then
    rm -rf "${SOCK_DIR:?}"
  fi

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
  echo "scenario      : $SCENARIO (front end over the nested constellation)"
  echo "domain        : $DOMAIN"
  echo "inforepo port : $INFOREPO_PORT"
  echo "timeout       : ${TIMEOUT}s"
  echo "workdir       : $WORKDIR"
  echo "build dir     : $BUILD_DIR"
  echo "repo HEAD     : $(git -C "$REPO_ROOT" rev-parse HEAD)"
  echo "started       : $(date -u +%Y-%m-%dT%H:%M:%SZ)"
} | tee -a "$WORKDIR/summary.txt"

echo "--- staging ---" | tee -a "$WORKDIR/summary.txt"

SERVICE_DIRS=(app reg ovr rmp sub1 sub2 sub3)
for d in "${SERVICE_DIRS[@]}"; do
  rm -rf "${WORKDIR:?}/$d"
  cp -a "$REPO_ROOT/$d" "$WORKDIR/$d" || fail "could not stage $d"
done

# rmp2 is the NESTED lane's second RMP service, and only wb-basic runs a nested
# topology. The deployment scenarios are pf002-shaped -- one master, three
# leaves -- so staging an rmp2 for them would stage a service nothing places.
case "$SCENARIO" in
  wb-basic|wb-repeat|wb-continuous|wb-results) NESTED_SCENARIO=1 ;;
  *) NESTED_SCENARIO=0 ;;
esac

if [ "$NESTED_SCENARIO" = 1 ]; then
  rm -rf "${WORKDIR:?}/rmp2"
  cp -a "$REPO_ROOT/rmp" "$WORKDIR/rmp2" || fail "could not stage rmp2"
  printf '%s\n' "$MID_SERVICE_ID" > "$WORKDIR/rmp2/pf_Rmp_Service_Id.ini" \
    || fail "could not set rmp2's service id"
  SERVICE_DIRS+=(rmp2)
fi

for d in "${SERVICE_DIRS[@]}"; do
  pf_lib_install_binary "$BUILD_DIR/$(pf_lib_binary_for "$d")" "$WORKDIR/$d" \
    || fail "$PF_LIB_INSTALL_ERROR"
  printf '%s\n' "$DOMAIN" > "$WORKDIR/$d/pf_Domain_Id.ini"
done

# THE STAGED TREE IS ALSO THE SUPERVISOR'S STAGING ROOT. A spawning deployment
# copies reg/, ovr/, rmp/ and sub1..3/ out of here into its own per-run
# directories -- private copies of private copies -- and never runs a service in
# this tree. That is the same discipline this harness has always applied to
# $REPO_ROOT, one level down.

# NOTHING FROM THE FIXTURE IS COPIED INTO app/. See the header: the models
# reach pf_App from a catalog export, and staging them here as well would make
# a green lane unable to distinguish the two sources.
mkdir -p "$WORKDIR/bin" "$WORKDIR/spec" "$WORKDIR/out"
for b in pf pf_Conductor; do
  pf_lib_install_binary "$BUILD_DIR/$b" "$WORKDIR/bin" || fail "$PF_LIB_INSTALL_ERROR"
done

# THE PROVIDER LANES carry pf_Launch beside the conductor --
# the `launch` provider's default launcher is the one beside pf_Conductor --
# and write the profile `pf deploy plan|start --profile` reads. wb-launch: one
# host, this one, every process through pf_Launch, THE FORM at 127.0.0.1 (the
# address pf_e2e_address_options proved on one host). A wb-remote lane: the
# base profile's hosts, conductorHost, infoRepo and onChannelLoss, with the
# placements the scenario needs (set below, where each scenario is driven).
case "$SCENARIO" in
  wb-launch|wb-named|wb-remote-*|wb-fail-*)
    pf_lib_install_binary "$BUILD_DIR/pf_Launch" "$WORKDIR/bin" || fail "$PF_LIB_INSTALL_ERROR"
    LANE_PROFILE="$WORKDIR/profile.json"
    ;;
esac
# THE REMOTE HOST'S FIELDS, read once from the base profile --
# the first host that is not the conductor's: its name, ssh target, launcher,
# env script and run root. The lane's own profile is the base profile with the
# placements its scenario needs (and, for RL-5 and RL-6, the launcher or the
# loss policy it tests), written below where the scenario is driven.
REMOTE_HOST=""; REMOTE_TARGET=""; REMOTE_LAUNCHER=""; REMOTE_ENV=""; REMOTE_RUNROOT=""; REMOTE_ADDRESS=""
case "$SCENARIO" in
  wb-remote-*|wb-fail-1|wb-fail-2|wb-fail-3|wb-fail-4|wb-fail-5|wb-fail-6|wb-fail-7|wb-fail-10)
    eval "$(python3 - "$BASE_PROFILE" <<'PY'
import json, shlex, sys
p = json.load(open(sys.argv[1]))
conductor = p.get("conductorHost", "")
for name, host in (p.get("hosts") or {}).items():
    if name != conductor and host.get("provider", "ssh") == "ssh":
        layout = host.get("layoutRoot", "")
        print("REMOTE_HOST=%s" % shlex.quote(name))
        print("REMOTE_TARGET=%s" % shlex.quote(host.get("ssh", "")))
        print("REMOTE_LAUNCHER=%s" % shlex.quote(host.get("launcher") or (layout + "/build/pf_Launch")))
        print("REMOTE_ENV=%s" % shlex.quote(host.get("envScript", "")))
        print("REMOTE_RUNROOT=%s" % shlex.quote(host.get("runRoot", "")))
        print("REMOTE_ADDRESS=%s" % shlex.quote(host.get("address", "")))
        break
PY
)"
    [ -n "$REMOTE_TARGET" ] && [ -n "$REMOTE_RUNROOT" ] \
      || fail "the base profile $BASE_PROFILE names no ssh host beside the conductor's"
    echo "  remote host: $REMOTE_HOST ($REMOTE_ADDRESS) via ssh $REMOTE_TARGET; launcher $REMOTE_LAUNCHER; run root $REMOTE_RUNROOT" \
      | tee -a "$WORKDIR/summary.txt"
    ;;
esac

# THE RUN-ROOT MARKER. A lane owns the remote run
# root it is given only when it makes it: before any spawn it writes
# <REMOTE_RUNROOT>/.pf_lane_run_root carrying its own stamp, and it REFUSES a
# root that already exists WITHOUT the marker (somebody else's: a hand run's,
# an install's /tmp/pf-runs); the teardown removes the root only when the
# marker carries THIS lane's stamp, else says it left it in place.
LANE_RUN_ROOT_STAMP="net4b-lane-$RUN_STAMP-$$"
if [ -n "${REMOTE_TARGET:-}" ] && [ -n "${REMOTE_RUNROOT:-}" ]; then
  marker_state=$(ssh -n -o BatchMode=yes -o ConnectTimeout=10 "$REMOTE_TARGET" \
    "if [ -e '$REMOTE_RUNROOT/.pf_lane_run_root' ]; then echo marker; elif [ -e '$REMOTE_RUNROOT' ]; then echo unmarked; else echo absent; fi" 2>/dev/null)
  case "$marker_state" in
    unmarked)
      fail "remote run root $REMOTE_RUNROOT exists and is not a lane's (no .pf_lane_run_root); refusing to run on it" ;;
    marker|absent)
      ssh -n -o BatchMode=yes -o ConnectTimeout=10 "$REMOTE_TARGET" \
        "mkdir -p '$REMOTE_RUNROOT' && printf '%s\\n' '$LANE_RUN_ROOT_STAMP' > '$REMOTE_RUNROOT/.pf_lane_run_root'" 2>/dev/null \
        || fail "could not write the run-root marker $REMOTE_RUNROOT/.pf_lane_run_root on $REMOTE_TARGET"
      echo "  remote run root $REMOTE_RUNROOT: marker written ($LANE_RUN_ROOT_STAMP; it was $marker_state)" | tee -a "$WORKDIR/summary.txt" ;;
    *)
      fail "could not read the remote run root's marker on $REMOTE_TARGET (got '$marker_state')" ;;
  esac
fi

# remote_launcher -- run pf_Launch on the remote host the way the conductor does
# (D-C (7)). `-n`: ssh must not read the caller's stdin, which inside a
# `while read` loop is the list being read.
remote_launcher() {
  ssh -n -o BatchMode=yes -o ConnectTimeout=10 "$REMOTE_TARGET" bash -c "'source $REMOTE_ENV && exec $REMOTE_LAUNCHER $*'" 2>&1
}

# write_lane_profile <placements-json> [<key>=<json-value> ...] -- the lane's
# profile from the base profile. A BASE placement's env map is
# carried over to the lane's placement of the same service on the same host,
# the lane's own entries (its chaos faults) winning on a key clash; a base
# placement without env, or on another host, changes nothing; the lane's
# hosts and placements are otherwise its own.
write_lane_profile() {
  python3 - "$BASE_PROFILE" "$LANE_PROFILE" "$@" <<'PY' || fail "could not write the lane's profile"
import json, sys
p = json.load(open(sys.argv[1]))
lane = json.loads(sys.argv[3])
for service, spec in lane.items():
    base = (p.get("placements") or {}).get(service)
    if not isinstance(base, dict) or not isinstance(base.get("env"), dict):
        continue
    host = spec if isinstance(spec, str) else spec.get("host")
    if base.get("host") != host:
        continue
    env = dict(base["env"])
    if isinstance(spec, dict):
        env.update(spec.get("env") or {})
        spec["env"] = env
    else:
        lane[service] = {"host": host, "env": env}
p["placements"] = lane
for extra in sys.argv[4:]:
    key, value = extra.split("=", 1)
    if key.startswith("hosts."):
        _, host, field = key.split(".", 2)
        p["hosts"][host][field] = json.loads(value)
    else:
        p[key] = json.loads(value)
json.dump(p, open(sys.argv[2], "w"), indent=1)
PY
}

# THE FAULT LANES' HELPERS -- rows, faults, the
# background run. A fault goes ONLY to a pid a status row of THIS deployment
# named (a remote pid over ssh after `ps -o pid,lstart,cmd` read it back) or
# to the lane's own conductor or ssh client; every fault is recorded with its
# UTC in out/faults.txt before it is sent.
rf_now_ms() { date +%s%N | cut -c1-13; }
rf_utc() { date -u +%Y-%m-%dT%H:%M:%S.%3NZ; }
# rf_record_rows <status.json> -- owned_pids.txt (every owned pid), out/channels.txt and out/remote_rundirs.txt (the ssh rows), out/rows.txt
# (instance pid remotePid channelPid provider status) for the pid a fault needs.
rf_record_rows() {
  python3 - "$1" "$WORKDIR" <<'PY'
import json, sys
try:
    d = json.load(open(sys.argv[1]))
except Exception:
    sys.exit(0)
owned = open(sys.argv[2] + "/owned_pids.txt", "w")
channels = open(sys.argv[2] + "/out/channels.txt", "w")
rundirs = open(sys.argv[2] + "/out/remote_rundirs.txt", "w")
rows = open(sys.argv[2] + "/out/rows.txt", "w")
for p in d.get("processes", []):
    if p.get("owned") and p.get("pid"):
        owned.write("%s %s\n" % (p["instance"], p["pid"]))
    if p.get("provider") == "ssh":
        channels.write("%s %s %s %s\n" % (p["instance"], p.get("channelPid"), p.get("remotePid"), p.get("remoteRunDir")))
        rundirs.write("%s\n" % p.get("remoteRunDir"))
    rows.write("%s %s %s %s %s %s\n" % (p.get("instance"), p.get("pid") or "-", p.get("remotePid") or "-", p.get("channelPid") or "-", p.get("provider") or "local", p.get("status")))
PY
}
# rf_service_pid <instance> -- the SERVICE's pid of a row: remotePid under launch|ssh, pid under local.
rf_service_pid() {
  awk -v i="$1" '$1==i { print ($3 != "-") ? $3 : $2 }' "$WORKDIR/out/rows.txt" | head -1
}
# rf_fault <local|remote> <SIG> <what> <pid> -- the identity read back, then the signal; both recorded.
rf_fault() {
  local where="$1" sig="$2" what="$3" pid="$4" ident
  if [ -z "$pid" ] || [ "$pid" = "-" ]; then echo "  FAULT SKIPPED: no pid for $what" | tee -a "$WORKDIR/summary.txt"; echo "$(rf_utc) $where SIG$sig $what pid=none" >> "$WORKDIR/out/faults.txt"; return 1; fi
  if [ "$where" = remote ]; then
    ident="$(ssh -n -o BatchMode=yes -o ConnectTimeout=10 "$REMOTE_TARGET" "ps -o pid,lstart,cmd -p $pid 2>/dev/null | tail -1 | cut -c1-120")"
  else
    ident="$(ps -o pid,lstart,cmd -p "$pid" 2>/dev/null | tail -1 | cut -c1-120)"
  fi
  echo "$(rf_utc) $where SIG$sig $what pid=$pid ident=$ident" >> "$WORKDIR/out/faults.txt"
  echo "  $(date -u +%H:%M:%S.%3N) SIG$sig to $what ($where pid $pid)" | tee -a "$WORKDIR/summary.txt"
  if [ "$where" = remote ]; then
    ssh -n -o BatchMode=yes -o ConnectTimeout=10 "$REMOTE_TARGET" "kill -$sig $pid" 2>/dev/null
  else
    kill "-$sig" "$pid" 2>/dev/null
  fi
}
# rf_run_bg <label> -- `pf run` in the background, its submission time kept; rf_run_wait <label> waits and records the end.
rf_run_bg() {
  RF_RUN_LABEL="$1"
  RF_RUN_T0=$(rf_now_ms)
  echo "submit_utc=$(rf_utc)" > "$WORKDIR/out/$1.times"
  "$PF" --json --no-autostart --socket "$SOCK" run "$APP_ID@1" --wait "$TIMEOUT" \
    > "$WORKDIR/out/$1.json" 2> "$WORKDIR/out/$1.err" &
  RF_RUN_PID=$!
  echo "  pf run $APP_ID@1 --wait $TIMEOUT started in the background (pid $RF_RUN_PID)" | tee -a "$WORKDIR/summary.txt"
}
rf_run_wait() {
  local rc
  wait "$RF_RUN_PID"; rc=$?
  printf '%s\n' "$rc" > "$WORKDIR/out/$RF_RUN_LABEL.rc"
  echo "end_utc=$(rf_utc)" >> "$WORKDIR/out/$RF_RUN_LABEL.times"
  echo "took_ms=$(( $(rf_now_ms) - RF_RUN_T0 ))" >> "$WORKDIR/out/$RF_RUN_LABEL.times"
  echo "  pf run $APP_ID@1 -> exit $rc after $(( $(rf_now_ms) - RF_RUN_T0 )) ms" | tee -a "$WORKDIR/summary.txt"
}
# rf_run_fg <label> -- a foreground run, timed the same way.
rf_run_fg() { rf_run_bg "$1"; rf_run_wait; }
# rf_copy_results <label> -- the envelope and the app's log the reply named, into out/.
rf_copy_results() {
  python3 - "$WORKDIR/out/$1.json" "$WORKDIR/out" "$1" <<'PY'
import json, shutil, sys
try:
    d = json.load(open(sys.argv[1]))
except Exception:
    sys.exit(0)
x = d.get("detail") or d
for key, name in (("resultsPath", "results"), ("logPath", "app")):
    p = x.get(key)
    if p:
        try:
            shutil.copyfile(p, "%s/%s_%s.%s" % (sys.argv[2], sys.argv[3], name, "json" if name == "results" else "log"))
        except Exception:
            pass
PY
}
# rf_rmp_since <code-regex> -- the deployment's rmp.log records (the relayed stream), for the summary.
rf_rmp_grep() { grep -a -o -E "\"code\": *\"$1\"[^}]{0,200}" "$DEP/rmp.log" 2>/dev/null | head -${2:-2}; }

if [ "$SCENARIO" = "wb-launch" ] || [ "$SCENARIO" = "wb-fail-8" ] || [ "$SCENARIO" = "wb-fail-9" ] \
   || [ "$SCENARIO" = "wb-fail-11" ]; then
  cat > "$LANE_PROFILE" <<'PROFILE' || fail "could not write the lane's profile"
{ "schemaVersion": "pf.deploy_profile.v1", "name": "wb-launch", "conductorHost": "here",
  "hosts": { "here": { "address": "127.0.0.1", "provider": "launch" } },
  "placements": { },
  "defaultHost": "here", "infoRepo": { "host": "here" }, "onChannelLoss": "keep" }
PROFILE
  echo "  wrote the lane's profile: every process on this host through pf_Launch" \
    | tee -a "$WORKDIR/summary.txt"
fi
# wb-named: the same one host, its priceSubproblem placement saying spawn --
# the document's explicit children become the deployment's own processes.
if [ "$SCENARIO" = "wb-named" ]; then
  cat > "$LANE_PROFILE" <<'PROFILE' || fail "could not write the lane's profile"
{ "schemaVersion": "pf.deploy_profile.v1", "name": "wb-named", "conductorHost": "here",
  "hosts": { "here": { "address": "127.0.0.1", "provider": "launch" } },
  "placements": { "priceSubproblem": { "host": "here", "spawn": true } },
  "defaultHost": "here", "infoRepo": { "host": "here" }, "onChannelLoss": "keep" }
PROFILE
  echo "  wrote the lane's profile: the document's subproblem children spawned on this host through pf_Launch" \
    | tee -a "$WORKDIR/summary.txt"
fi

# The IMPORT SOURCE: the self-contained fixture, copied whole so the import
# reads a directory this run owns rather than the source tree.
cp -a "$FIXTURE_DIR/." "$WORKDIR/spec/" || fail "could not stage the wb001 fixture"
# wb-named: the exemplar's document names its master model Pf.zpl, and its
# directory carries that model as Pf_f1_exemplar.zpl; installed under the name
# the document reads, in the staged copy alone.
if [ "$SCENARIO" = "wb-named" ]; then
  cp -f "$WORKDIR/spec/Pf_f1_exemplar.zpl" "$WORKDIR/spec/$ROOT_MODEL_SRC" \
    || fail "could not install the exemplar's $ROOT_MODEL_SRC"
fi
[ -f "$WORKDIR/spec/$ROOT_MODEL_SRC" ] \
  || fail "the $SCENARIO fixture is not self-contained: no $ROOT_MODEL_SRC"

# wb-logs DRIVES a flat spawned deployment (wb002) and takes its OBSERVABILITY
# POLICY from a wb003 document. The two live in separate source roots because
# each is self-contained in its own right: merging them would put two different
# Pf.zpl models in one directory, and a fixture whose model depends on which
# document you read it with is not self-contained at all.
if [ "$SCENARIO" = "wb-logs" ]; then
  mkdir -p "$WORKDIR/spec3"
  cp -a "$REPO_ROOT/tests/fixtures/wb003/." "$WORKDIR/spec3/" \
    || fail "could not stage the wb003 fixture"
  echo "  staged the wb003 fixture into spec3/ for its observability policy" \
    | tee -a "$WORKDIR/summary.txt"
fi

echo "  staged ${#SERVICE_DIRS[@]} service directories; domain=$DOMAIN" \
  | tee -a "$WORKDIR/summary.txt"
[ "$NESTED_SCENARIO" = 1 ] && \
  echo "  rmp2 service id = $MID_SERVICE_ID" | tee -a "$WORKDIR/summary.txt"
echo "  staged the $(basename "$FIXTURE_DIR") fixture into spec/ ($(find "$WORKDIR/spec" -type f | wc -l) file(s)); app/ holds NO models from it" \
  | tee -a "$WORKDIR/summary.txt"
cat "$WORKDIR/socket_budget.txt" | tee -a "$WORKDIR/summary.txt"

mkdir -p "$WORKDIR/stdin"

PF="$WORKDIR/bin/pf"
CONDUCTOR_BIN="$WORKDIR/bin/pf_Conductor"
SOCK="$SOCK_DIR/conductor.sock"
CATALOG_DB="$WORKDIR/catalog.sqlite"
RUN_ROOT="$WORKDIR/runs"
# THE PROVIDER LANES' RUN ROOT IS SHORT -- the socket-budget rule, one level
# further. pf_Launch binds an AF_UNIX socket at <runRoot>/deploy-<id>/<instance>
# .pfl.sock, so under the launch provider the conductor's run root must leave
# room for it inside the 107-byte budget, which a run root inside the checkout
# (its depth a property of where the repository is cloned) does not; the plan
# refuses such a root by name with the byte count. The run root therefore lives
# beside the socket, under the short per-run directory, and its deployment logs
# are copied into the workdir before the directory goes at teardown.
case "$SCENARIO" in
  wb-launch|wb-named|wb-remote-*|wb-fail-*)
    RUN_ROOT="$SOCK_DIR/runs"
    mkdir -p "$RUN_ROOT" || fail "could not create $RUN_ROOT"
    ;;
esac

declare -a LAUNCH_ENV=(env)

#--------------------------------------------------------------------------
# Launch
#--------------------------------------------------------------------------
launch() {
  local name="$1"
  shift
  local bin fifo fd
  bin="$(pf_lib_binary_for "$name")"
  fifo="$WORKDIR/stdin/$name.fifo"

  rm -f "$fifo"
  mkfifo "$fifo" || fail "could not create fifo for $name"
  exec {fd}<>"$fifo" || fail "could not open fifo for $name"
  FIFO_FDS+=("$fd")

  ( cd "$WORKDIR/$name" && exec stdbuf -oL -eL "${LAUNCH_ENV[@]}" "./$bin" "$@" \
      -DCPSInfoRepo "localhost:$INFOREPO_PORT" ) \
    <&"$fd" > "$WORKDIR/$name.out" 2> "$WORKDIR/$name.err" &

  local pid=$!
  PIDS+=("$pid")
  PIDNAMES+=("$name")
  echo "$name $pid" >> "$WORKDIR/pids"
  echo "  launched $name ($bin) pid=$pid" | tee -a "$WORKDIR/summary.txt"
}

# The conductor is launched with the SAME discipline: a fifo on stdin, its
# streams captured, its pid recorded, and --foreground so that the pid the
# harness tracks is the pid that serves.
launch_conductor() {
  local fifo fd
  fifo="$WORKDIR/stdin/conductor.fifo"
  rm -f "$fifo"
  mkfifo "$fifo" || fail "could not create fifo for the conductor"
  exec {fd}<>"$fifo" || fail "could not open fifo for the conductor"
  FIFO_FDS+=("$fd")

  ( cd "$WORKDIR" && exec stdbuf -oL -eL env "PF_CATALOG_DB=$CATALOG_DB" "${CONDUCTOR_ENV[@]}" \
      "$CONDUCTOR_BIN" \
        --foreground \
        --socket "$SOCK" \
        --catalog-db "$CATALOG_DB" \
        --app-dir "$WORKDIR/app" \
        --run-root "$RUN_ROOT" \
        --staging-root "$WORKDIR" \
        --domain "$DOMAIN" \
        --inforepo-port "$INFOREPO_PORT" ) \
    <&"$fd" > "$WORKDIR/conductor.out" 2> "$WORKDIR/conductor.err" &

  local pid=$!
  CONDUCTOR_PID="$pid"
  PIDS+=("$pid")
  PIDNAMES+=("conductor")
  echo "conductor $pid" >> "$WORKDIR/pids"
  echo "  launched conductor (pf_Conductor) pid=$pid" | tee -a "$WORKDIR/summary.txt"
}

# pf_run <label> <args...> -- one CLI invocation, recorded.
#
# Every invocation is --json and --no-autostart: the conductor is already
# running and tracked, and a CLI that quietly started a SECOND one would leave
# a process this harness never sees.
pf_run() {
  local label="$1"
  shift
  local rc
  "$PF" --json --no-autostart --socket "$SOCK" "$@" \
    > "$WORKDIR/out/$label.json" 2> "$WORKDIR/out/$label.err"
  rc=$?
  printf '%s\n' "$rc" > "$WORKDIR/out/$label.rc"
  echo "  pf $* -> exit $rc" | tee -a "$WORKDIR/summary.txt"
  return 0
}

echo "--- autostart probe ---" | tee -a "$WORKDIR/summary.txt"

#--------------------------------------------------------------------------
# THE AUTOSTART PROBE, run before the constellation exists.
#
# It needs no DDS and no catalog of consequence: what is under test is that a
# missing socket makes `pf` START a conductor, that --no-autostart makes the
# same situation a stated failure instead, and that `pf conductor stop` leaves
# neither socket nor lock behind. Running it first also means the main
# conductor's socket has never existed when the suppression case is measured.
#--------------------------------------------------------------------------
PROBE_SOCK="$SOCK_DIR/probe.sock"

"$PF" --json --no-autostart --socket "$PROBE_SOCK" ping \
  > "$WORKDIR/out/autostart_suppressed.json" 2> "$WORKDIR/out/autostart_suppressed.err"
printf '%s\n' "$?" > "$WORKDIR/out/autostart_suppressed.rc"

PF_CONDUCTOR_BIN="$CONDUCTOR_BIN" "$PF" --json --socket "$PROBE_SOCK" \
  --catalog-db "$WORKDIR/probe.sqlite" --run-root "$WORKDIR/probe-runs" ping \
  > "$WORKDIR/out/autostart_spawn.json" 2> "$WORKDIR/out/autostart_spawn.err"
printf '%s\n' "$?" > "$WORKDIR/out/autostart_spawn.rc"

AUTOSTART_PID="$(python3 -c 'import json,sys
try:
    print(json.load(open(sys.argv[1])).get("pid",""))
except Exception:
    print("")' "$WORKDIR/out/autostart_spawn.json")"
echo "  autostarted conductor pid=${AUTOSTART_PID:-none}" | tee -a "$WORKDIR/summary.txt"

# The daemon outlives the CLI that started it: this is a SECOND process asking.
"$PF" --json --no-autostart --socket "$PROBE_SOCK" ping \
  > "$WORKDIR/out/autostart_survives.json" 2> "$WORKDIR/out/autostart_survives.err"
printf '%s\n' "$?" > "$WORKDIR/out/autostart_survives.rc"

"$PF" --json --no-autostart --socket "$PROBE_SOCK" conductor stop \
  > "$WORKDIR/out/autostart_stop.json" 2> "$WORKDIR/out/autostart_stop.err"
printf '%s\n' "$?" > "$WORKDIR/out/autostart_stop.rc"

# THE RESIDUE IS MEASURED AFTER THE PROCESS IS GONE, not after the socket is.
# The daemon unlinks the socket and then the lock, so a check that raced the
# gap between the two would report a lock "left behind" that is being removed
# as it is read. Waiting on the pid is waiting for the fact, not for a symptom.
waited=0
while [ "$waited" -lt 200 ]; do
  [ -n "$AUTOSTART_PID" ] && kill -0 "$AUTOSTART_PID" 2>/dev/null || break
  sleep 0.1
  waited=$((waited + 1))
done
{
  [ -e "$PROBE_SOCK" ]      && echo "probe_socket_present=1" || echo "probe_socket_present=0"
  [ -e "$PROBE_SOCK.lock" ] && echo "probe_lock_present=1"   || echo "probe_lock_present=0"
} > "$WORKDIR/out/autostart_residue.txt"
if [ -n "$AUTOSTART_PID" ] && ! kill -0 "$AUTOSTART_PID" 2>/dev/null; then
  AUTOSTART_PID=""
fi

echo "--- launch ---" | tee -a "$WORKDIR/summary.txt"

#--------------------------------------------------------------------------
# WHO BRINGS THE CONSTELLATION UP.
#
#   wb-basic     the harness does, as it always has (nested pf003m).
#   wb-discover  the harness does, exactly as run_generalized.sh does -- that
#                is the whole point: the deployment must ATTACH to a
#                constellation it did not start.
#   wb-spawn     NOBODY. `pf deploy start` is the thing under test, and a lane
#                that pre-started even an InfoRepo would be handing the
#                supervisor half its job.
#   wb-auto      NOBODY, and that is the test: an EMPTY registry is what
#                makes the query arm fail and the spawn arm fire.
#   wb-named     the harness brings up the CONTROL PLANE and the ROOT MASTER,
#                at the document's own ids (rmp/'s staged id is the root's
#                1038); the deployment spawns the children, nothing else.
#--------------------------------------------------------------------------
HARNESS_STARTS_CONSTELLATION=0
case "$SCENARIO" in
  wb-basic|wb-discover|wb-named) HARNESS_STARTS_CONSTELLATION=1 ;;
  # The campaign and results lanes need a constellation to submit to REPEATEDLY,
  # and the reuse claim they make is about services that stay up across
  # submissions -- which is exactly what this harness stages.
  wb-repeat|wb-continuous|wb-results) HARNESS_STARTS_CONSTELLATION=1 ;;
esac

if [ "$HARNESS_STARTS_CONSTELLATION" = 0 ]; then
  echo "  this scenario starts NOTHING: the deployment under test does it" \
    | tee -a "$WORKDIR/summary.txt"
fi

if [ "$HARNESS_STARTS_CONSTELLATION" = 1 ]; then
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
sleep 1

# wb-discover stages the FLAT pf002 constellation run_generalized.sh stages:
# one RMP, three subproblem services. rmp2 exists only in the nested lane.
if [ "$SCENARIO" = "wb-discover" ]; then
  REGISTRANTS=(ovr rmp sub1 sub2 sub3)
fi
# wb-named: the OverallProblem service and the root master alone -- the four
# children are the deployment's, spawned from sub1/ under the document's ids.
if [ "$SCENARIO" = "wb-named" ]; then
  REGISTRANTS=(ovr rmp)
fi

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
fi   # HARNESS_STARTS_CONSTELLATION

# THE PROCESS CENSUS, taken BEFORE the deployment exists.
#
# wb-discover asserts that `pf deploy start` spawned nothing, and "nothing" has
# to be measured against a number rather than asserted. The census counts OUR
# staged binaries by their absolute paths -- never a bare pattern, which would
# reach the sibling worktrees' constellations.
# TWO EXACT SOURCES, NEVER A BARE PATTERN.
#
# The harness's own services are counted BY PID, out of the array the launcher
# records -- exact by construction, and necessary because those children are
# exec'd as "./pf_RegService" from their working directory, so their argv[0] is
# relative and no path pattern can see them. (Measured: a $WORKDIR-anchored
# pgrep reported 0 while six services were plainly running.)
#
# The supervisor's children are counted by ABSOLUTE PATH under this run's own
# run root, because it execs them by absolute path. Both halves are confined to
# this run, so neither can reach a sibling worktree's constellation -- the rule
# this harness follows.
census() {
  local total=0 i count
  for i in "${!PIDS[@]}"; do
    case "${PIDNAMES[$i]}" in
      conductor|app*) continue ;;
    esac
    kill -0 "${PIDS[$i]}" 2>/dev/null && total=$((total + 1))
  done
  count=$(pgrep -c -f "^$RUN_ROOT/.*/pf_(Reg|Ovr|Rmp|Sub)Service" 2>/dev/null || true)
  [ -n "$count" ] || count=0
  printf '%s' $((total + count))
}
census > "$WORKDIR/census_before.txt"
echo "  process census before the deployment: $(cat "$WORKDIR/census_before.txt")" \
  | tee -a "$WORKDIR/summary.txt"

launch_conductor
waited=0
while [ "$waited" -lt 200 ]; do
  [ -S "$SOCK" ] && break
  sleep 0.05
  waited=$((waited + 1))
done
[ -S "$SOCK" ] || fail "the conductor never bound $SOCK"
echo "  conductor socket present" | tee -a "$WORKDIR/summary.txt"

#--------------------------------------------------------------------------
# Drive the front end
#--------------------------------------------------------------------------
#--------------------------------------------------------------------------
# wb-basic -- kept VERBATIM. The bare invocation of this script must execute
# byte for byte its proven sequence, so the whole of it lives inside
# this branch rather than being refactored into a shape shared with
# the deployment scenarios. Two sequences that must not drift are better kept
# apart than merged behind flags; the same judgement lib.sh records about
# launch and teardown.
#--------------------------------------------------------------------------
if [ "$SCENARIO" = "wb-basic" ]; then

  echo "--- driving the front end ---" | tee -a "$WORKDIR/summary.txt"

  pf_run ping ping
  pf_run capabilities_1 capabilities
  pf_run capabilities_2 capabilities

  pf_run import "spec" "import" "$WORKDIR/spec/$PROBLEM_DEF" --author wb-basic --note "the workbench lane"

  # DELTAS (4)(c): re-importing byte-identical content APPENDS a revision, and
  # the answer has to SAY that the content is unchanged.
  pf_run reimport "spec" "import" "$WORKDIR/spec/$PROBLEM_DEF" --author wb-basic --note "identical resubmission"

  pf_run show_summary "spec" "show" "$APP_ID" --view summary
  pf_run search "spec" "search" workbench
  pf_run diff "spec" "diff" "$APP_ID@1" "$APP_ID@2"
  pf_run export "spec" "export" "$APP_ID@1" --out "$WORKDIR/out/exported"

  # NON-INTERACTIVE AMBIGUITY. A free-text reference is not an identity match,
  # so it must FAIL with exit 4 and the candidate list -- never a silent pick.
  pf_run ambiguous "spec" "show" "factory" --view summary

  pf_run validate "spec" "validate" "$APP_ID@1"

  echo "--- submitting through the conductor (wait ${TIMEOUT}s) ---" | tee -a "$WORKDIR/summary.txt"
  pf_run run run "$APP_ID@1" --wait "$TIMEOUT"

  pf_run status status

  # THE COMMAND ROUND TRIP. `stop` is the verb under test; `pause` is run
  # beside it because the two have DIFFERENT acknowledgement semantics in this
  # runtime and a lane that measured only one would not show the difference.
  pf_run command_stop command stop --target line_m --wait 10
  pf_run command_pause command pause --target cell_c1 --wait 10

elif [ "$SCENARIO" = "wb-repeat" ]; then

  #----------------------------------------------------------------------
  # wb-repeat -- THE runSpec EXECUTOR, two campaigns on ONE constellation.
  #
  # Campaign 1 is mode counted, count 3: three runs back to back, runs 2 and 3
  # carrying over the re-arm/reuse path. Campaign 2 is mode interval,
  # intervalSeconds 2, stop.maxRuns 3, which is the SAME machinery on a
  # cadence -- and the cadence is the thing a counted campaign cannot state,
  # because the schema refuses intervalSeconds beside a count.
  #
  # THE STANDING GUARD IS cacheHit=1, read out of the constellation's OWN
  # PF_ZIMPL timing lines rather than out of anything the conductor says about
  # itself. A scheduler that reported "carried" while the services recompiled
  # from scratch would be reporting an intention.
  #----------------------------------------------------------------------
  echo "--- driving the front end (wb-repeat) ---" | tee -a "$WORKDIR/summary.txt"

  pf_run ping ping
  pf_run capabilities_1 capabilities

  pf_run import "spec" "import" "$WORKDIR/spec/$PROBLEM_DEF" --author wb-repeat --note "the counted campaign"
  pf_run import_interval "spec" "import" "$WORKDIR/spec/Wb_003_interval.problem.json" \
    --author wb-repeat --note "the interval arm"

  pf_run validate "spec" "validate" "$APP_ID@1"
  pf_run validate_interval "spec" "validate" "wb003.interval@1"

  # The cacheHit evidence is taken as a BEFORE and AFTER count, so a line left
  # over from staging cannot be read as a carried run's.
  /usr/bin/grep -c "cacheHit=1" "$WORKDIR"/rmp.out "$WORKDIR"/sub1.out 2>/dev/null \
    > "$WORKDIR/cachehit_before.txt" || true

  echo "--- campaign 1: counted x3 (wait ${TIMEOUT}s) ---" | tee -a "$WORKDIR/summary.txt"
  pf_run campaign_counted campaign start "$APP_ID@1" --wait "$TIMEOUT" --budget 600 --follow

  echo "--- campaign 2: interval 2s, maxRuns 3 ---" | tee -a "$WORKDIR/summary.txt"
  pf_run campaign_interval campaign start "wb003.interval@1" --wait "$TIMEOUT" --budget 600 --follow

  pf_run campaign_status campaign status
  pf_run results_repeat results "$APP_ID" --export "$WORKDIR/out/repeat.jsonl"

  # AFTER, over the whole constellation: every service that compiled a module
  # twice should have answered the second time from its own cache.
  cat "$WORKDIR"/rmp.out "$WORKDIR"/rmp2.out "$WORKDIR"/sub1.out "$WORKDIR"/sub2.out \
      "$WORKDIR"/sub3.out 2>/dev/null \
    | /usr/bin/grep "PF_ZIMPL timing" > "$WORKDIR/zimpl_timing.txt" || true
  {
    /usr/bin/grep -c "cacheHit=1" "$WORKDIR/zimpl_timing.txt" 2>/dev/null || echo 0
  } > "$WORKDIR/cachehit_after.txt"
  echo "  PF_ZIMPL cacheHit=1 lines after both campaigns: $(cat "$WORKDIR/cachehit_after.txt")" \
    | tee -a "$WORKDIR/summary.txt"

elif [ "$SCENARIO" = "wb-continuous" ]; then

  #----------------------------------------------------------------------
  # wb-continuous -- an UNBOUNDED mode made runnable by the author's own
  # ceiling, with ONE injected failing tick.
  #
  # The failure is injected by submitting an unresolvable reference on the
  # named tick, so the run fails on the REAL path for a real reason. A hook
  # that short-circuited the submission would prove the counter increments and
  # nothing about whether a failing run is recognised as one.
  #----------------------------------------------------------------------
  echo "--- driving the front end (wb-continuous) ---" | tee -a "$WORKDIR/summary.txt"

  pf_run ping ping
  pf_run import "spec" "import" "$WORKDIR/spec/$PROBLEM_DEF" --author wb-continuous --note "the continuous campaign"
  pf_run validate "spec" "validate" "$APP_ID@1"

  echo "--- campaign: continuous, maxRuns 3, tick 1 injected to fail ---" \
    | tee -a "$WORKDIR/summary.txt"
  pf_run campaign_continuous campaign start "$APP_ID@1" --wait "$TIMEOUT" --budget 600 \
    --fail-tick 1 --follow

  pf_run campaign_status campaign status
  pf_run results_continuous results "$APP_ID"

elif [ "$SCENARIO" = "wb-results" ]; then

  #----------------------------------------------------------------------
  # wb-results -- THE REPLAY-EQUALITY ORACLE.
  #
  # One returnScopes run, then `pf results --export`. The exported JSONL,
  # canonicalized, must equal the results document the run itself wrote:
  # every envelope exactly once, the root's flagged final, every non-root
  # scope labelled intermediate/local. The comparison is made by the asserter
  # against the run directory's own results.json -- the artifact pf_App wrote
  # and the conductor read -- so the two sides have genuinely different
  # provenance.
  #----------------------------------------------------------------------
  echo "--- driving the front end (wb-results) ---" | tee -a "$WORKDIR/summary.txt"

  pf_run ping ping
  pf_run import "spec" "import" "$WORKDIR/spec/$PROBLEM_DEF" --author wb-results --note "the returnScopes lane"
  pf_run validate "spec" "validate" "$APP_ID@1"

  echo "--- submitting through the conductor (wait ${TIMEOUT}s) ---" | tee -a "$WORKDIR/summary.txt"
  pf_run run run "$APP_ID@1" --wait "$TIMEOUT"

  pf_run results_query results "$APP_ID"
  pf_run results_export results "$APP_ID" --export "$WORKDIR/out/results.jsonl"
  pf_run results_follow results "$APP_ID" --follow --export "$WORKDIR/out/follow.jsonl"
  pf_run results_root results "$APP_ID"
  pf_run status status

  # THE RUN DIRECTORY'S OWN DOCUMENT, copied out before teardown so the
  # asserter compares against the artifact rather than against a path.
  find "$RUN_ROOT" -name results.json -print0 2>/dev/null \
    | xargs -0 -I{} cp {} "$WORKDIR/out/run_results.json" 2>/dev/null || true

elif [[ "$SCENARIO" == wb-fail-* ]]; then

  #----------------------------------------------------------------------
  # THE FAULT LANES RF-1 to RF-10 -- the wb002
  # limits deployment (readiness 60 s, reply 90 s) with sub1 on the base
  # profile's remote host under the env map where the scenario needs a fault
  # there (RF-8 and RF-9 on one host, the wb-launch profile), ONE fault each:
  # to the pid a status row of THIS deployment named (a remote pid over ssh,
  # a local pid here), or to the lane's own conductor or ssh client. Every
  # oracle line is assert_wb_fail.sh's to grep; the lane records what it did
  # (out/faults.txt, out/<run>.times) and copies the deployment's logs and the
  # envelope into out/ before the short run root goes at teardown.
  #----------------------------------------------------------------------
  echo "--- driving the front end ($SCENARIO) ---" | tee -a "$WORKDIR/summary.txt"
  RF="${SCENARIO#wb-fail-}"
  RF_REMOTE=1; case "$RF" in 8|9|11) RF_REMOTE=0 ;; esac
  if [ "$RF_REMOTE" = 1 ]; then
    case "$RF" in
      1|3|5|10)   write_lane_profile '{"sub1": {"host": "'"$REMOTE_HOST"'", "env": {"PF_CHAOS": "delay_module_adoption_ms:40000"}}}' ;;
      # RF-4's delay is 20 s, not 40: a deployment's SECOND campaign on a delayed
      # leaf takes the delay twice (the module held to the request boundary, then
      # delayed again), and campaign 2 after SIGCONT must still fit the 60 s
      # window; the freeze at +15 s lands inside the 20 s delay as it did the 40.
      4)          write_lane_profile '{"sub1": {"host": "'"$REMOTE_HOST"'", "env": {"PF_CHAOS": "delay_module_adoption_ms:20000"}}}' ;;
      2)          write_lane_profile '{"sub1": {"host": "'"$REMOTE_HOST"'", "env": {"PF_CHAOS": "delay_price_reply_ms:5000"}}}' ;;
      *)          write_lane_profile '{"sub1": "'"$REMOTE_HOST"'"}' ;;
    esac
    echo "  remote census before: $(remote_census before) line(s)" | tee -a "$WORKDIR/summary.txt"
  fi
  cp "$LANE_PROFILE" "$WORKDIR/out/profile.json"
  echo "  conductor env: ${CONDUCTOR_ENV[*]:-none}" | tee -a "$WORKDIR/summary.txt"
  : > "$WORKDIR/out/faults.txt"

  pf_run ping ping
  pf_run import "spec" "import" "$WORKDIR/spec/$PROBLEM_DEF" --author "$SCENARIO" --note "the $SCENARIO lane"
  pf_run plan deploy plan "$APP_ID@1" --profile "$LANE_PROFILE"
  census > "$WORKDIR/census_after_plan.txt"
  pf_run start deploy start "$APP_ID@1" --profile "$LANE_PROFILE"
  pf_run status_after_start deploy status
  rf_record_rows "$WORKDIR/out/status_after_start.json"
  echo "  owned processes: $(wc -l < "$WORKDIR/owned_pids.txt"); channels: $(tr '\n' ';' < "$WORKDIR/out/channels.txt")" | tee -a "$WORKDIR/summary.txt"
  census > "$WORKDIR/census_after_start.txt"
  if [ "$RF_REMOTE" = 1 ]; then
    echo "  process census after deploy start: $(cat "$WORKDIR/census_after_start.txt"); remote: $(remote_census after_start) line(s)" | tee -a "$WORKDIR/summary.txt"
  else
    echo "  process census after deploy start: $(cat "$WORKDIR/census_after_start.txt")" | tee -a "$WORKDIR/summary.txt"
  fi
  read -r _ SUB1_CHANNEL SUB1_REMOTE SUB1_RUNDIR < <(grep '^sub1 ' "$WORKDIR/out/channels.txt" 2>/dev/null || echo "sub1 - - -")
  mkdir -p "$WORKDIR/out/remote" "$WORKDIR/out/deploy_logs"
  DEP="$(find "$RUN_ROOT" -maxdepth 1 -type d -name 'deploy-*' 2>/dev/null | head -1)"
  RF_STOP_MS=""

  case "$RF" in
    1|3|4)
      # S1 / S2 / S3: the leaf on the other host killed (or frozen) INSIDE the
      # barrier its 40 s adoption delay holds open, 15 s after the submission.
      # THE WARM-UP CAMPAIGN FIRST (run0): the master learns a child's writer
      # handles from the samples it publishes, and a leaf that has never adopted
      # has published none -- a lease never ends a wait for
      # a child whose handle has no learned id (the window names it). After run0
      # sub1's status and reply handles are known, and the kill inside run1's
      # barrier is marked by the lease.
      rf_run_fg run0
      rf_copy_results run0
      rf_run_bg run1
      sleep 15
      sig=KILL; [ "$RF" = 4 ] && sig=STOP
      rf_fault remote "$sig" "sub1 (the remote leaf)" "$SUB1_REMOTE"
      rf_run_wait
      pf_run status_after_run deploy status
      rf_copy_results run1
      echo "  rmp records: $(rf_rmp_grep 'transport.peer_lost' 1 | cut -c1-200)" | tee -a "$WORKDIR/summary.txt"
      if [ "$RF" = 4 ]; then
        # the count before the leaf resumes: an adoption it logs at once is then one more, never part of the baseline
        adopted_before=$(grep -a -c '"state.module_adopted"' "$DEP/sub1.log" 2>/dev/null); adopted_before=${adopted_before:-0}
        rf_fault remote CONT "sub1 (the frozen leaf, un-frozen)" "$SUB1_REMOTE"
        # The un-frozen leaf first serves what it is doing: its 40 s-delayed
        # adoption of campaign 1's module, logged in its relayed stream; a
        # submission before that adoption would meet another 40 s on top and
        # miss the 60 s window (and the Register's liveness window had excluded
        # the frozen leaf: its next heartbeat lifts that). So the lane waits for
        # the adoption record (up to 70 s), then a heartbeat interval.
        w=0
        while [ "$w" -lt 700 ]; do adopted_now=$(grep -a -c '"state.module_adopted"' "$DEP/sub1.log" 2>/dev/null); [ "${adopted_now:-0}" -gt "$adopted_before" ] && break; sleep 0.1; w=$((w+1)); done
        echo "  sub1 adopted its pending module $w x 100 ms after SIGCONT" | tee -a "$WORKDIR/summary.txt"
        # a wait that ran out is not an adoption: the record says timeout, and the asserter fails on it
        if [ "$w" -ge 700 ]; then echo "adopted_after_cont_100ms=timeout" > "$WORKDIR/out/rf4_cont.txt"; else echo "adopted_after_cont_100ms=$w" > "$WORKDIR/out/rf4_cont.txt"; fi
        sleep 12
        rf_run_fg run2
        rf_copy_results run2
      fi ;;
    2)
      # S1b: the leaf killed in a ROUND -- after its FIRST reply of this campaign
      # reached the master (a leaf logs a pricing round at adoption too, so the
      # master's `phase=reply; round=1; block=2; ... outcome=filled` is the
      # mark; each of sub1's replies is 5 s late).
      rf_run_bg run1
      w=0
      while [ "$w" -lt 1200 ]; do grep -a -q 'phase=reply; round=1; block=2; subproblem_service_id=10058; iteration=0; outcome=filled' "$DEP/rmp.log" 2>/dev/null && break; sleep 0.1; w=$((w+1)); done
      echo "  sub1's first reply of the campaign reached the master after $w x 100 ms" | tee -a "$WORKDIR/summary.txt"
      echo "first_round_seen_after_100ms=$w" > "$WORKDIR/out/rf2_mark.txt"
      rf_fault remote KILL "sub1 (the remote leaf, after its first reply)" "$SUB1_REMOTE"
      rf_run_wait
      pf_run status_after_run deploy status
      rf_copy_results run1
      echo "  rmp records: $(rf_rmp_grep 'transport.(peer_lost|timeout)' 1 | cut -c1-200)" | tee -a "$WORKDIR/summary.txt" ;;
    5)
      # S8: the lane's OWN ssh client (sub1's channel) killed 5 s into the run;
      # `deploy status` at +10 s answered during the run; the
      # re-attach read from the polls the lane keeps each second.
      rf_run_bg run1
      sleep 5
      rf_fault local KILL "sub1's channel (the lane's own ssh client)" "$SUB1_CHANNEL"
      # The row's channel state polled from the kill on, twice a second (the
      # re-attach took about 1 s when the lane first ran); the +10 s `deploy
      # status` is the timed one (answered during the run).
      : > "$WORKDIR/out/rf5_polls.txt"; n=0; timed=0
      while kill -0 "$RF_RUN_PID" 2>/dev/null && [ "$n" -lt 300 ]; do
        if [ "$timed" = 0 ] && [ $(( $(rf_now_ms) - RF_RUN_T0 )) -ge 10000 ]; then
          t0=$(rf_now_ms); pf_run status_during deploy status; echo "status_during_ms=$(( $(rf_now_ms) - t0 ))" > "$WORKDIR/out/rf5_status_during.txt"
          echo "  deploy status at +10 s answered in $(( $(rf_now_ms) - t0 )) ms" | tee -a "$WORKDIR/summary.txt"; timed=1
        fi
        "$PF" --json --no-autostart --socket "$SOCK" deploy status > "$WORKDIR/out/rf5_poll.json" 2>/dev/null
        python3 -c 'import json,sys; d=json.load(open(sys.argv[1])); p=next((p for p in d.get("processes",[]) if p.get("instance")=="sub1"), {}); print(sys.argv[2], p.get("channelState"), p.get("reattachCount"), p.get("channelLostUtc") or "-")' "$WORKDIR/out/rf5_poll.json" "$(rf_utc)" >> "$WORKDIR/out/rf5_polls.txt" 2>/dev/null
        sleep 0.5; n=$((n+1))
      done
      rf_run_wait
      pf_run status_after_run deploy status
      rf_copy_results run1
      echo "  sub1's channel states seen during the run: $(awk '{print $2"/"$3}' "$WORKDIR/out/rf5_polls.txt" | uniq | tr '\n' ' ')" | tee -a "$WORKDIR/summary.txt" ;;
    6|7)
      # S9 / S10: campaign 1, the leaf (or the Register) killed, `deploy restart`,
      # campaign 2 served by the new life.
      rf_run_fg run1
      rf_copy_results run1
      if [ "$RF" = 6 ]; then target=sub1; pid="$SUB1_REMOTE"; where=remote; else target=reg; pid="$(rf_service_pid reg)"; where=local; fi
      rf_fault "$where" KILL "$target" "$pid"
      sleep 3
      pf_run status_after_kill deploy status
      echo "restart_utc=$(rf_utc)" > "$WORKDIR/out/rf_restart.times"
      reg_lines_before=$(wc -l < "$DEP/reg.log" 2>/dev/null || echo 0)
      t0=$(rf_now_ms); pf_run restart deploy restart "$target"; echo "restart_ms=$(( $(rf_now_ms) - t0 ))" >> "$WORKDIR/out/rf_restart.times"
      if [ "$RF" = 7 ]; then
        # The re-registration of sub1 (10058) at the NEW Register, read as the
        # FIRST ack line of 10058 appended to reg.log after the restart; the
        # time it took. After that ack a settle of
        # 2 s lets the later acks land (at a young deployment every service is
        # acked twice -- its durable ADD replayed, then its answer to
        # registry.reannounce_requested), and the capture keeps EVERY ack line
        # appended after the restart: no cut.
        w=0
        while [ "$w" -lt 100 ]; do tail -n +$((reg_lines_before + 1)) "$DEP/reg.log" 2>/dev/null | grep -a -q 'PF_REGISTRY_ACK code=registry.service_registered service_id=10058' && break; sleep 0.1; w=$((w+1)); done
        ack_ms=$(( $(rf_now_ms) - t0 ))
        echo "  the new Register's ack of 10058 seen $(( $(rf_now_ms) - t0 )) ms after the restart was sent" | tee -a "$WORKDIR/summary.txt"
        sleep 2
        { echo "ack_seen_after_restart_ms=$ack_ms"; tail -n +$((reg_lines_before + 1)) "$DEP/reg.log" 2>/dev/null | grep -a 'PF_REGISTRY_ACK'; } > "$WORKDIR/out/rf7_ack.txt"
      fi
      pf_run status_after_restart deploy status
      rf_record_rows "$WORKDIR/out/status_after_restart.json"
      read -r _ SUB1_CHANNEL SUB1_REMOTE SUB1_RUNDIR < <(grep '^sub1 ' "$WORKDIR/out/channels.txt" 2>/dev/null || echo "sub1 - - -")
      sleep 2
      rf_run_fg run2
      rf_copy_results run2 ;;
    8)
      # S13: one host, every leaf 20 s late to adopt; the InfoRepo killed 10 s
      # into the run; the campaign completes without it; the drain is timed.
      rf_run_bg run1
      sleep 10
      rf_fault local KILL "the InfoRepo" "$(rf_service_pid inforepo)"
      rf_run_wait
      pf_run status_after_run deploy status
      rf_copy_results run1 ;;
    11)
      # The master restarted in place between two runs: campaign 1, `deploy
      # restart rmp`, campaign 2 at once; the new master adopts its last module
      # again and releases its children into it, they say again that they hold
      # it, and campaign 2 is answered within seconds, not after the readiness
      # window (60 s).
      rf_run_fg run1
      rf_copy_results run1
      pid="$(rf_service_pid rmp)"
      echo "$(rf_utc) local RESTART the master (rmp) pid=${pid:-none} ident=$(ps -o pid,lstart,cmd -p "${pid:-0}" 2>/dev/null | tail -1 | cut -c1-120)" >> "$WORKDIR/out/faults.txt"
      t0=$(rf_now_ms); pf_run restart deploy restart rmp; echo "restart_ms=$(( $(rf_now_ms) - t0 ))" > "$WORKDIR/out/rf_restart.times"
      rf_run_fg run2
      rf_copy_results run2
      pf_run status_after_run deploy status ;;
    9)
      # S5 twin: one host, the Register's liveness window 10 s; a local leaf
      # frozen, 15 s later a submission -> the Register leaves it out, exit 8.
      rf_fault local STOP "sub3 (a local leaf)" "$(rf_service_pid sub3)"
      sleep 15
      rf_run_fg run1
      rf_copy_results run1
      pf_run status_after_run deploy status
      rf_fault local CONT "sub3 (un-frozen)" "$(rf_service_pid sub3)"
      sleep 1 ;;
    10)
      # S14: the lane's own conductor killed 5 s into the run; the orphans
      # ended by the pid list as RL-7 does (the channel left to the sweep); a
      # NEW conductor on the same socket path reports channelsEnded and the
      # survivor; the hand drain ends the survivor.
      rf_run_bg run1
      sleep 5
      OLD_CONDUCTOR="$CONDUCTOR_PID"
      rf_fault local KILL "the lane's own conductor" "$OLD_CONDUCTOR"
      rf_run_wait
      sleep 5
      : > "$WORKDIR/out/rf10_local_end.txt"
      while read -r oinstance opid; do
        [ -n "$opid" ] || continue
        if [ "$opid" = "$SUB1_CHANNEL" ]; then echo "$oinstance $opid left to the new conductor's sweep (the channel)" >> "$WORKDIR/out/rf10_local_end.txt"; continue; fi
        kill -0 "$opid" 2>/dev/null || { echo "$oinstance $opid already gone" >> "$WORKDIR/out/rf10_local_end.txt"; continue; }
        kill -TERM "$opid" 2>/dev/null
        w=0; while [ "$w" -lt 100 ] && kill -0 "$opid" 2>/dev/null; do sleep 0.1; w=$((w+1)); done
        if kill -0 "$opid" 2>/dev/null; then kill -KILL "$opid" 2>/dev/null; echo "$oinstance $opid SIGKILL after 10 s" >> "$WORKDIR/out/rf10_local_end.txt"; else echo "$oinstance $opid gone after TERM ($w x100ms)" >> "$WORKDIR/out/rf10_local_end.txt"; fi
      done < "$WORKDIR/owned_pids.txt"
      echo "  local orphans ended ($(wc -l < "$WORKDIR/out/rf10_local_end.txt") recorded pids): $(tr '\n' ';' < "$WORKDIR/out/rf10_local_end.txt")" | tee -a "$WORKDIR/summary.txt"
      launch_conductor
      waited=0
      while [ "$waited" -lt 200 ]; do
        "$PF" --json --no-autostart --socket "$SOCK" ping > /dev/null 2>&1 && break
        sleep 0.05; waited=$((waited + 1))
      done
      echo "  the new conductor answered ping after $waited x 50 ms" | tee -a "$WORKDIR/summary.txt"
      pf_run status_new_conductor deploy status
      sleep 1
      echo "  the orphaned channel $SUB1_CHANNEL alive after the new conductor's sweep? $(kill -0 "$SUB1_CHANNEL" 2>/dev/null && echo yes || echo no)" | tee -a "$WORKDIR/summary.txt" | tee "$WORKDIR/out/rf10_channel.txt" > /dev/null
      python3 -c 'import json,sys; d=json.load(open(sys.argv[1])); s=d.get("staleSweepAtStartup",{}); print("  sweep: kept", len(s.get("kept",[])), "removed", len(s.get("removed",[])), "signalled", s.get("signalled"), "channelsEnded", len(s.get("channelsEnded",[])), "remoteSurvivors", len(s.get("remoteSurvivors",[])))' "$WORKDIR/out/status_new_conductor.json" | tee -a "$WORKDIR/summary.txt"
      remote_launcher --drain "$SUB1_RUNDIR" > "$WORKDIR/out/rf10_drain.txt" 2>&1
      echo "  hand drain of $SUB1_RUNDIR: $(head -1 "$WORKDIR/out/rf10_drain.txt")" | tee -a "$WORKDIR/summary.txt"
      sleep 1
      echo "  remote sub1 ($SUB1_REMOTE) alive after the hand drain? $(ssh -n -o BatchMode=yes "$REMOTE_TARGET" "kill -0 $SUB1_REMOTE 2>/dev/null && echo yes || echo no")" | tee -a "$WORKDIR/summary.txt" | tee -a "$WORKDIR/out/rf10_channel.txt" > /dev/null ;;
  esac

  pf_run status status
  t0=$(rf_now_ms); pf_run stop deploy stop; RF_STOP_MS=$(( $(rf_now_ms) - t0 ))
  echo "stop_ms=$RF_STOP_MS" > "$WORKDIR/out/stop.times"
  echo "  deploy stop took $RF_STOP_MS ms" | tee -a "$WORKDIR/summary.txt"

  : > "$WORKDIR/owned_alive_after_stop.txt"
  while read -r oinstance opid; do
    [ -n "$opid" ] || continue
    if kill -0 "$opid" 2>/dev/null; then
      printf '%s %s\n' "$oinstance" "$opid" >> "$WORKDIR/owned_alive_after_stop.txt"
    fi
  done < "$WORKDIR/owned_pids.txt"
  census > "$WORKDIR/census_after_stop.txt"
  if [ "$RF_REMOTE" = 1 ]; then
    echo "  process census after deploy stop: $(cat "$WORKDIR/census_after_stop.txt"); remote: $(remote_census after_stop) line(s)" | tee -a "$WORKDIR/summary.txt"
    for rd in $(cat "$WORKDIR/out/remote_rundirs.txt" 2>/dev/null); do
      inst="${rd##*/}"
      scp -q -o BatchMode=yes "$REMOTE_TARGET:$rd.pfl.launch.log" "$WORKDIR/out/remote/$inst.pfl.launch.log" 2>/dev/null
      scp -q -o BatchMode=yes "$REMOTE_TARGET:$rd.pfl.pid" "$WORKDIR/out/remote/$inst.pfl.pid" 2>/dev/null
      scp -q -o BatchMode=yes "$REMOTE_TARGET:$rd.pfl.log" "$WORKDIR/out/remote/$inst.pfl.log" 2>/dev/null
      base="${inst%%.*}"
      if [ -n "$DEP" ] && [ -f "$DEP/$base.log" ] && [ -f "$WORKDIR/out/remote/$inst.pfl.log" ]; then
        if cmp -s "$DEP/$base.log" "$WORKDIR/out/remote/$inst.pfl.log"; then
          echo "$inst logs_equal=1 bytes=$(wc -c < "$DEP/$base.log")" >> "$WORKDIR/out/remote_streams.txt"
        else
          echo "$inst logs_equal=0 local=$(wc -c < "$DEP/$base.log") remote=$(wc -c < "$WORKDIR/out/remote/$inst.pfl.log")" >> "$WORKDIR/out/remote_streams.txt"
        fi
      fi
    done
    [ -f "$WORKDIR/out/remote_streams.txt" ] && echo "  remote streams at the end: $(tr '\n' ' ' < "$WORKDIR/out/remote_streams.txt")" | tee -a "$WORKDIR/summary.txt"
  else
    echo "  process census after deploy stop: $(cat "$WORKDIR/census_after_stop.txt")" | tee -a "$WORKDIR/summary.txt"
  fi
  if [ -n "$DEP" ]; then
    cp "$DEP"/*.log "$WORKDIR/out/deploy_logs/" 2>/dev/null
    cp "$DEP"/*.pid "$WORKDIR/out/deploy_logs/" 2>/dev/null
    ls "$DEP" > "$WORKDIR/out/deploy_ls.txt" 2>/dev/null
  fi
  cp "$WORKDIR/conductor.err" "$WORKDIR/out/conductor.err" 2>/dev/null
  if (exec 3<>"/dev/tcp/localhost/$INFOREPO_PORT") 2>/dev/null; then
    echo "inforepo_listening=1" > "$WORKDIR/inforepo_after_stop.txt"; exec 3<&- 2>/dev/null
  else
    echo "inforepo_listening=0" > "$WORKDIR/inforepo_after_stop.txt"
  fi

elif [[ "$SCENARIO" == wb-remote-* ]]; then

  #----------------------------------------------------------------------
  # THE REMOTE LANES RL-1 to RL-7 -- the wb002 spawn
  # deployment with one or three leaves on the base profile's remote host
  # (docs/design/deployment_supervisor.md s11). The ONLY remote signal a lane
  # sends is RL-3's SIGSTOP, to the pid a status row of THIS deployment named;
  # RL-4 and RL-6 kill the lane's own ssh client (the channel), RL-7 the
  # lane's own conductor. Every remote fact is read through the launcher's
  # files, scp'd under out/remote/.
  #----------------------------------------------------------------------
  echo "--- driving the front end ($SCENARIO) ---" | tee -a "$WORKDIR/summary.txt"
  RL="${SCENARIO#wb-remote-}"
  case "$RL" in
    2) write_lane_profile '{"priceSubproblem": "'"$REMOTE_HOST"'"}' ;;
    5) # THE WRONG LAUNCHER: a script at another commit, written here, copied
       # under the remote run root (which the teardown removes), its --version
       # read back once over ssh so the lane knows what the conductor will see.
       WRONG="$REMOTE_RUNROOT/wb-remote-5/wrong_launch.sh"
       printf '%s\n' '#!/usr/bin/env bash' \
         '# RL-5: the launcher of another commit. --version answers like pf_Launch; anything else is refused.' \
         'if [ "${1:-}" = --version ]; then echo "pf_Launch deadbeef"; exit 0; fi' \
         'echo "wrong_launch.sh: refused: $*" >&2' \
         'exit 1' > "$WORKDIR/out/wrong_launch.sh"
       chmod 755 "$WORKDIR/out/wrong_launch.sh"
       ssh -o BatchMode=yes -o ConnectTimeout=10 "$REMOTE_TARGET" "mkdir -p '$REMOTE_RUNROOT/wb-remote-5'" \
         && scp -q -o BatchMode=yes "$WORKDIR/out/wrong_launch.sh" "$REMOTE_TARGET:$WRONG" \
         && ssh -o BatchMode=yes "$REMOTE_TARGET" "'$WRONG' --version" > "$WORKDIR/out/rl5_wrong_launcher.txt" 2>&1 \
         || fail "could not place the wrong launcher on $REMOTE_TARGET"
       echo "  wrote $WRONG on $REMOTE_TARGET; its --version: $(cat "$WORKDIR/out/rl5_wrong_launcher.txt")" | tee -a "$WORKDIR/summary.txt"
       write_lane_profile '{"sub1": "'"$REMOTE_HOST"'"}' "hosts.$REMOTE_HOST.launcher=\"$WRONG\"" ;;
    6) write_lane_profile '{"sub1": "'"$REMOTE_HOST"'"}' 'onChannelLoss="drain"' ;;
    *) write_lane_profile '{"sub1": "'"$REMOTE_HOST"'"}' ;;
  esac
  cp "$LANE_PROFILE" "$WORKDIR/out/profile.json"
  echo "  remote census before: $(remote_census before) line(s)" | tee -a "$WORKDIR/summary.txt"

  pf_run ping ping
  pf_run import "spec" "import" "$WORKDIR/spec/$PROBLEM_DEF" --author "$SCENARIO" --note "the $SCENARIO lane"
  pf_run plan deploy plan "$APP_ID@1" --profile "$LANE_PROFILE"
  census > "$WORKDIR/census_after_plan.txt"
  pf_run start deploy start "$APP_ID@1" --profile "$LANE_PROFILE"
  pf_run status_after_start deploy status

  # The owned pids, the channels and the remote run directories, WHILE the
  # deployment is up: the post-stop check and the teardown read them.
  python3 - "$WORKDIR/out/status_after_start.json" "$WORKDIR" <<'PY'
import json, sys
try:
    d = json.load(open(sys.argv[1]))
except Exception:
    sys.exit(0)
owned = open(sys.argv[2] + "/owned_pids.txt", "w")
channels = open(sys.argv[2] + "/out/channels.txt", "w")
rundirs = open(sys.argv[2] + "/out/remote_rundirs.txt", "w")
for p in d.get("processes", []):
    if p.get("owned") and p.get("pid"):
        owned.write("%s %s\n" % (p["instance"], p["pid"]))
    if p.get("provider") == "ssh":
        channels.write("%s %s %s %s\n" % (p["instance"], p.get("channelPid"), p.get("remotePid"), p.get("remoteRunDir")))
        rundirs.write("%s\n" % p.get("remoteRunDir"))
PY
  echo "  owned processes: $(wc -l < "$WORKDIR/owned_pids.txt"); channels: $(tr '\n' ';' < "$WORKDIR/out/channels.txt")" | tee -a "$WORKDIR/summary.txt"
  census > "$WORKDIR/census_after_start.txt"
  echo "  process census after deploy start: $(cat "$WORKDIR/census_after_start.txt"); remote: $(remote_census after_start) line(s)" | tee -a "$WORKDIR/summary.txt"

  read -r _ SUB1_CHANNEL SUB1_REMOTE SUB1_RUNDIR < <(grep '^sub1 ' "$WORKDIR/out/channels.txt" 2>/dev/null || echo "sub1 - - -")
  mkdir -p "$WORKDIR/out/remote"

  if [ "$RL" = 5 ]; then
    # Refused by name before any spawn: nothing to run; the censuses say so.
    echo "  start refused (expected), exit $(cat "$WORKDIR/out/start.rc"): $(python3 -c 'import json,sys; d=json.load(open(sys.argv[1])); print(d.get("code"), "--", d.get("message"))' "$WORKDIR/out/start.json" 2>/dev/null)" | tee -a "$WORKDIR/summary.txt"
    pf_run status_after_refusal deploy status
    echo "  remote census after the refusal: $(remote_census after_refusal) line(s)" | tee -a "$WORKDIR/summary.txt"
    { echo "inforepo_listening=$( (exec 3<>"/dev/tcp/localhost/$INFOREPO_PORT") 2>/dev/null && echo 1 || echo 0)"; } > "$WORKDIR/out/rl5_inforepo.txt"
  fi

  if [ "$RL" = 3 ] && [ "$SUB1_REMOTE" != - ]; then
    # THE ONE REMOTE SIGNAL A LANE MAY SEND: SIGSTOP to the pid THIS
    # deployment's status row named as sub1's remote pid.
    pf_run run run "$APP_ID@1" --wait "$TIMEOUT"
    ssh -o BatchMode=yes "$REMOTE_TARGET" "kill -STOP $SUB1_REMOTE && echo stopped $SUB1_REMOTE && cat /proc/$SUB1_REMOTE/stat | cut -d' ' -f3" > "$WORKDIR/out/rl3_sigstop.txt" 2>&1
    echo "  SIGSTOP to the remote sub1 ($SUB1_REMOTE): $(tr '\n' ' ' < "$WORKDIR/out/rl3_sigstop.txt")" | tee -a "$WORKDIR/summary.txt"
  elif [ "$RL" = 4 ] || [ "$RL" = 6 ]; then
    # THE CHANNEL LOST: the lane SIGKILLs its OWN ssh client (channelPid), then
    # polls `deploy status` each second: RL-4 (keep) until the row is attached
    # again with reattachCount 1; RL-6 (drain) until the row is exited.
    T0=$(date +%s%N)
    kill -KILL "$SUB1_CHANNEL" 2>/dev/null && echo "  $(date -u +%H:%M:%S.%3N) SIGKILL to the ssh client $SUB1_CHANNEL (sub1's channel)" | tee -a "$WORKDIR/summary.txt"
    : > "$WORKDIR/out/channel_poll.txt"
    for i in $(seq 1 60); do
      sleep 1
      "$PF" --json --no-autostart --socket "$SOCK" deploy status > "$WORKDIR/out/status_poll.json" 2>/dev/null
      ST=$(python3 -c 'import json,sys; d=json.load(open(sys.argv[1])); p=[p for p in d["processes"] if p["instance"]=="sub1"][0]; print("%s channel=%s remote=%s r=%s status=%s drainedBy=%s" % (p.get("channelState"), p.get("channelPid"), p.get("remotePid"), p.get("reattachCount"), p.get("status"), p.get("drainedBy")))' "$WORKDIR/out/status_poll.json" 2>/dev/null)
      echo "+$(( ($(date +%s%N)-T0)/1000000 )) ms $ST" >> "$WORKDIR/out/channel_poll.txt"
      case "$RL:$ST" in
        4:attached*r=1*) break ;;
        6:exited*|6:*status=exited*) break ;;
      esac
    done
    echo "  channel poll ended after $(( ($(date +%s%N)-T0)/1000000 )) ms: $ST" | tee -a "$WORKDIR/summary.txt"
    cp "$WORKDIR/out/status_poll.json" "$WORKDIR/out/status_after_channel.json"
    if [ "$RL" = 4 ]; then
      sleep 1
      scp -q -o BatchMode=yes "$REMOTE_TARGET:$SUB1_RUNDIR.pfl.log" "$WORKDIR/out/remote/sub1.pfl.log" 2>/dev/null
      DEP="$(find "$RUN_ROOT" -maxdepth 1 -type d -name 'deploy-*' | head -1)"
      if cmp -s "$DEP/sub1.log" "$WORKDIR/out/remote/sub1.pfl.log"; then echo "logs_equal=1 bytes=$(wc -c < "$DEP/sub1.log")"; else echo "logs_equal=0 local=$(wc -c < "$DEP/sub1.log" 2>/dev/null) remote=$(wc -c < "$WORKDIR/out/remote/sub1.pfl.log" 2>/dev/null)"; fi > "$WORKDIR/out/rl4_cmp.txt"
      echo "  $(cat "$WORKDIR/out/rl4_cmp.txt")" | tee -a "$WORKDIR/summary.txt"
      pf_run run run "$APP_ID@1" --wait "$TIMEOUT"
    else
      sleep 1
      scp -q -o BatchMode=yes "$REMOTE_TARGET:$SUB1_RUNDIR.pfl.launch.log" "$WORKDIR/out/remote/sub1.pfl.launch.log" 2>/dev/null
      scp -q -o BatchMode=yes "$REMOTE_TARGET:$SUB1_RUNDIR.pfl.pid" "$WORKDIR/out/remote/sub1.pfl.pid" 2>/dev/null
      echo "  remote launch log: $(grep -a -E 'eof_drain|channel lost|exited' "$WORKDIR/out/remote/sub1.pfl.launch.log" | tr '\n' ' ')" | tee -a "$WORKDIR/summary.txt"
      echo "  remote sub1 ($SUB1_REMOTE) alive? $(ssh -o BatchMode=yes "$REMOTE_TARGET" "kill -0 $SUB1_REMOTE 2>/dev/null && echo yes || echo no")" | tee -a "$WORKDIR/summary.txt"
      # The run without sub1 ends by name; a short wait bounds the lane.
      pf_run run run "$APP_ID@1" --wait 20
    fi
  elif [ "$RL" = 7 ]; then
    # THE CONDUCTOR DIES. SIGKILL to the lane's own conductor; the remote
    # service survives (keep); the local services, orphaned, are ended by the
    # lane by the pids the saved status row gave; a NEW conductor in the same
    # socket directory reports the survivor at its stale sweep; the lane
    # drains it by hand; the new conductor is stopped.
    OLD_CONDUCTOR="$CONDUCTOR_PID"
    kill -KILL "$OLD_CONDUCTOR" && echo "  $(date -u +%H:%M:%S.%3N) SIGKILL to the conductor $OLD_CONDUCTOR" | tee -a "$WORKDIR/summary.txt"
    sleep 5
    echo "  remote sub1 ($SUB1_REMOTE) alive 5 s after the conductor's death? $(ssh -o BatchMode=yes "$REMOTE_TARGET" "kill -0 $SUB1_REMOTE 2>/dev/null && echo yes || echo no")" | tee -a "$WORKDIR/summary.txt" | tee "$WORKDIR/out/rl7_survivor.txt"
    echo "  the orphaned channel $SUB1_CHANNEL (ssh client) alive? $(kill -0 "$SUB1_CHANNEL" 2>/dev/null && echo yes || echo no)" | tee -a "$WORKDIR/summary.txt"
    # The local orphans, by the recorded pids: SIGTERM, 10 s, SIGKILL said.
    # The orphaned CHANNEL (sub1's ssh client) is LEFT to the
    # new conductor's stale sweep, which ends a dead conductor's own channels
    # after the identity check and reports them under channelsEnded; the
    # lane does not kill it. The other six pids, the
    # InfoRepo's and five services', are the lane's to end.
    : > "$WORKDIR/out/rl7_local_end.txt"
    while read -r oinstance opid; do
      [ -n "$opid" ] || continue
      if [ "$opid" = "$SUB1_CHANNEL" ]; then echo "$oinstance $opid left to the new conductor's sweep (the channel)" >> "$WORKDIR/out/rl7_local_end.txt"; continue; fi
      kill -0 "$opid" 2>/dev/null || { echo "$oinstance $opid already gone" >> "$WORKDIR/out/rl7_local_end.txt"; continue; }
      kill -TERM "$opid" 2>/dev/null
      w=0; while [ "$w" -lt 100 ] && kill -0 "$opid" 2>/dev/null; do sleep 0.1; w=$((w+1)); done
      if kill -0 "$opid" 2>/dev/null; then kill -KILL "$opid" 2>/dev/null; echo "$oinstance $opid SIGKILL after 10 s" >> "$WORKDIR/out/rl7_local_end.txt"; else echo "$oinstance $opid gone after TERM ($w x100ms)" >> "$WORKDIR/out/rl7_local_end.txt"; fi
    done < "$WORKDIR/owned_pids.txt"
    echo "  local orphans ended ($(wc -l < "$WORKDIR/out/rl7_local_end.txt") recorded pids): $(tr '\n' ';' < "$WORKDIR/out/rl7_local_end.txt")" | tee -a "$WORKDIR/summary.txt"
    # THE NEW CONDUCTOR in the same socket directory: the dead one's socket
    # file and lock are left for it -- taking a proved-dead socket over is the
    # conductor's own job (a refused connect), not the lane's.
    launch_conductor
    # THE DEAD CONDUCTOR'S SOCKET FILE IS STILL THERE, so its presence proves
    # nothing; the new conductor is up when it answers a ping (it takes the
    # proved-dead socket over on its way up).
    waited=0
    while [ "$waited" -lt 200 ]; do
      "$PF" --json --no-autostart --socket "$SOCK" ping > /dev/null 2>&1 && break
      sleep 0.05; waited=$((waited + 1))
    done
    echo "  the new conductor answered ping after $waited x 50 ms" | tee -a "$WORKDIR/summary.txt"
    pf_run status_new_conductor deploy status
    # The sweep ended the orphaned channel; the lane reads it.
    sleep 1
    echo "  the orphaned channel $SUB1_CHANNEL alive after the new conductor's sweep? $(kill -0 "$SUB1_CHANNEL" 2>/dev/null && echo yes || echo no)" | tee -a "$WORKDIR/summary.txt" | tee -a "$WORKDIR/out/rl7_survivor.txt" > /dev/null
    python3 -c 'import json,sys; d=json.load(open(sys.argv[1])); s=d.get("staleSweepAtStartup",{}); print("  sweep: kept", len(s.get("kept",[])), "removed", len(s.get("removed",[])), "signalled", s.get("signalled"), "remoteSurvivors", json.dumps(s.get("remoteSurvivors")))' "$WORKDIR/out/status_new_conductor.json" | tee -a "$WORKDIR/summary.txt"
    remote_launcher --drain "$SUB1_RUNDIR" > "$WORKDIR/out/rl7_drain.txt" 2>&1
    echo "  hand drain of $SUB1_RUNDIR: $(head -1 "$WORKDIR/out/rl7_drain.txt")" | tee -a "$WORKDIR/summary.txt"
    sleep 1
    echo "  remote sub1 ($SUB1_REMOTE) alive after the hand drain? $(ssh -o BatchMode=yes "$REMOTE_TARGET" "kill -0 $SUB1_REMOTE 2>/dev/null && echo yes || echo no")" | tee -a "$WORKDIR/summary.txt" | tee -a "$WORKDIR/out/rl7_survivor.txt"
  else
    pf_run run run "$APP_ID@1" --wait "$TIMEOUT"
  fi

  pf_run status status
  if [ "$RL" != 7 ] && [ "$RL" != 5 ]; then
    pf_run stop deploy stop
  fi
  # RL-7's new conductor owns nothing: its stop answers not_found, recorded.
  [ "$RL" = 7 ] && pf_run stop deploy stop
  [ "$RL" = 5 ] && pf_run stop deploy stop

  : > "$WORKDIR/owned_alive_after_stop.txt"
  while read -r oinstance opid; do
    [ -n "$opid" ] || continue
    if kill -0 "$opid" 2>/dev/null; then
      printf '%s %s\n' "$oinstance" "$opid" >> "$WORKDIR/owned_alive_after_stop.txt"
    fi
  done < "$WORKDIR/owned_pids.txt"
  census > "$WORKDIR/census_after_stop.txt"
  echo "  process census after deploy stop: $(cat "$WORKDIR/census_after_stop.txt"); remote: $(remote_census after_stop) line(s)" | tee -a "$WORKDIR/summary.txt"
  DEP="$(find "$RUN_ROOT" -maxdepth 1 -type d -name 'deploy-*' 2>/dev/null | head -1)"
  for rd in $(cat "$WORKDIR/out/remote_rundirs.txt" 2>/dev/null); do
    inst="${rd##*/}"
    scp -q -o BatchMode=yes "$REMOTE_TARGET:$rd.pfl.launch.log" "$WORKDIR/out/remote/$inst.pfl.launch.log" 2>/dev/null
    scp -q -o BatchMode=yes "$REMOTE_TARGET:$rd.pfl.pid" "$WORKDIR/out/remote/$inst.pfl.pid" 2>/dev/null
    scp -q -o BatchMode=yes "$REMOTE_TARGET:$rd.pfl.log" "$WORKDIR/out/remote/$inst.pfl.log" 2>/dev/null
    # The channel's stdout (<instance>.log here) against the stream the launcher
    # kept (<remoteRunDir>.pfl.log there), both final after the stop.
    if [ -n "$DEP" ] && [ -f "$DEP/$inst.log" ] && [ -f "$WORKDIR/out/remote/$inst.pfl.log" ]; then
      if cmp -s "$DEP/$inst.log" "$WORKDIR/out/remote/$inst.pfl.log"; then
        echo "$inst logs_equal=1 bytes=$(wc -c < "$DEP/$inst.log")" >> "$WORKDIR/out/remote_streams.txt"
      else
        echo "$inst logs_equal=0 local=$(wc -c < "$DEP/$inst.log") remote=$(wc -c < "$WORKDIR/out/remote/$inst.pfl.log")" >> "$WORKDIR/out/remote_streams.txt"
      fi
    fi
  done
  [ -f "$WORKDIR/out/remote_streams.txt" ] && echo "  remote streams at the end: $(tr '\n' ' ' < "$WORKDIR/out/remote_streams.txt")" | tee -a "$WORKDIR/summary.txt"
  if [ -n "$DEP" ]; then
    mkdir -p "$WORKDIR/out/deploy_logs"
    cp "$DEP"/*.log "$WORKDIR/out/deploy_logs/" 2>/dev/null
    cp "$DEP"/*.pid "$WORKDIR/out/deploy_logs/" 2>/dev/null
  fi
  if (exec 3<>"/dev/tcp/localhost/$INFOREPO_PORT") 2>/dev/null; then
    echo "inforepo_listening=1" > "$WORKDIR/inforepo_after_stop.txt"; exec 3<&- 2>/dev/null
  else
    echo "inforepo_listening=0" > "$WORKDIR/inforepo_after_stop.txt"
  fi

else

echo "--- driving the front end ($SCENARIO) ---" | tee -a "$WORKDIR/summary.txt"

#--------------------------------------------------------------------------
# THE DEPLOYMENT SCENARIOS.
#
# One sequence for all three, because the three differ in the DOCUMENT they
# import and in what is running underneath -- not in what the operator does.
# That is the claim the lanes exist to make: `pf deploy start` is one verb
# whose behaviour follows the placement the author wrote.
#--------------------------------------------------------------------------
  pf_run ping ping
  pf_run capabilities_1 capabilities

  pf_run import "spec" "import" "$WORKDIR/spec/$PROBLEM_DEF" --author "$SCENARIO" --note "the $SCENARIO lane"

  # THE PLAN IS READ BEFORE ANYTHING IS STARTED, and it must have no side
  # effects: the census below is taken again after it.
  #
  # A provider lane names its profile; every other scenario's line has none.
  declare -a PROFILE_ARGS=()
  if [ -n "$LANE_PROFILE" ]; then
    PROFILE_ARGS=(--profile "$LANE_PROFILE")
  fi
  pf_run plan deploy plan "$APP_ID@1" "${PROFILE_ARGS[@]}"
  census > "$WORKDIR/census_after_plan.txt"

  pf_run start deploy start "$APP_ID@1" "${PROFILE_ARGS[@]}"
  pf_run status_after_start deploy status

  # The owned pid set, recorded WHILE the deployment is up, so the post-stop
  # check compares against a measured list rather than a pattern.
  python3 -c 'import json,sys
try:
    d=json.load(open(sys.argv[1]))
except Exception:
    sys.exit(0)
for p in d.get("processes",[]):
    if p.get("owned") and p.get("pid"):
        print("%s %s" % (p["instance"], p["pid"]))' \
    "$WORKDIR/out/status_after_start.json" > "$WORKDIR/owned_pids.txt"
  echo "  owned processes: $(wc -l < "$WORKDIR/owned_pids.txt")" | tee -a "$WORKDIR/summary.txt"

  census > "$WORKDIR/census_after_start.txt"
  echo "  process census after deploy start: $(cat "$WORKDIR/census_after_start.txt")" \
    | tee -a "$WORKDIR/summary.txt"

  #----------------------------------------------------------------------
  # wb-named: THE REGISTRATIONS, gated by the lane. The deployment owns no
  # Register -- the harness started it -- so the supervisor's own gate can
  # only say that it could not observe one; the lane waits instead for the
  # Register's acknowledgement of each document id the plan spawned, in
  # reg.out, before it submits. Then the id file of each staged copy and of
  # the template, read here because the short run root goes at teardown.
  #----------------------------------------------------------------------
  if [ "$SCENARIO" = "wb-named" ]; then
    NAMED_IDS="$(python3 -c 'import json,sys
try:
    d=json.load(open(sys.argv[1]))
except Exception:
    sys.exit(0)
print(" ".join(str(a["stageServiceId"]) for a in d.get("actions",[]) if a.get("stageServiceId")))' \
      "$WORKDIR/out/plan.json")"
    echo "  document ids the plan spawns: ${NAMED_IDS:-none}" | tee -a "$WORKDIR/summary.txt"
    for id in $NAMED_IDS; do
      pf_lib_wait_for "$WORKDIR/reg.out" "$REGISTER_MARK service_id=$id " 60 "the registration of $id in reg.out" \
        || fail "service $id never registered with the harness's register service"
      echo "  service $id registered" | tee -a "$WORKDIR/summary.txt"
    done
    DEPLOY_LOG_DIR="$(find "$RUN_ROOT" -maxdepth 1 -type d -name 'deploy-*' 2>/dev/null | head -1)"
    echo "run_root=$RUN_ROOT" > "$WORKDIR/out/launch_files.txt"
    echo "deploy_dir=$DEPLOY_LOG_DIR" >> "$WORKDIR/out/launch_files.txt"
    mkdir -p "$WORKDIR/out/staged"
    cp "$WORKDIR/sub1/pf_Subprob_Service_Id.ini" "$WORKDIR/out/staged/template.pf_Subprob_Service_Id.ini" 2>/dev/null
    printf 'template %s\n' "$(cat "$WORKDIR/sub1/pf_Subprob_Service_Id.ini" 2>/dev/null)" > "$WORKDIR/out/staged_ids.txt"
    for id in $NAMED_IDS; do
      cp "$DEPLOY_LOG_DIR/svc$id/pf_Subprob_Service_Id.ini" "$WORKDIR/out/staged/svc$id.pf_Subprob_Service_Id.ini" 2>/dev/null
      printf 'svc%s %s\n' "$id" "$(cat "$DEPLOY_LOG_DIR/svc$id/pf_Subprob_Service_Id.ini" 2>/dev/null)" \
        >> "$WORKDIR/out/staged_ids.txt"
    done
    echo "  staged ids: $(tr '\n' ' ' < "$WORKDIR/out/staged_ids.txt")" | tee -a "$WORKDIR/summary.txt"
  fi

  echo "--- submitting through the conductor (wait ${TIMEOUT}s) ---" | tee -a "$WORKDIR/summary.txt"
  pf_run run run "$APP_ID@1" --wait "$TIMEOUT"

  pf_run status status

  #----------------------------------------------------------------------
  # THE INTERPLAY GUARD (wb-auto only).
  #
  # SIGKILL one subproblem service that this deployment OWNS, then ask the
  # deployment about it. The supervisor must record the exit -- a supervisor
  # that reported a dead child as ready would be the failure this whole table
  # exists to surface -- and `deploy stop` must then NOT signal that pid again,
  # because it no longer passes the identity check.
  #
  # The kill is done BY THE LANE, and only against a pid the deployment itself
  # reported as owned; it is never a pattern sweep.
  #----------------------------------------------------------------------
  if [ "$SCENARIO" = "wb-auto" ]; then
    VICTIM_INSTANCE=""
    VICTIM_PID=""
    while read -r oinstance opid; do
      case "$oinstance" in
        sub3) VICTIM_INSTANCE="$oinstance"; VICTIM_PID="$opid" ;;
      esac
    done < "$WORKDIR/owned_pids.txt"
    if [ -n "$VICTIM_PID" ]; then
      echo "--- interplay guard: SIGKILL $VICTIM_INSTANCE (pid $VICTIM_PID), which this deployment owns ---" \
        | tee -a "$WORKDIR/summary.txt"
      kill -KILL "$VICTIM_PID" 2>/dev/null
      printf '%s %s\n' "$VICTIM_INSTANCE" "$VICTIM_PID" > "$WORKDIR/victim.txt"
      # Wait for the fact, not for a clock: the pid being gone is what the
      # supervisor is about to be asked to have noticed.
      waited=0
      while [ "$waited" -lt 100 ] && kill -0 "$VICTIM_PID" 2>/dev/null; do
        sleep 0.1
        waited=$((waited + 1))
      done
      pf_run status_after_kill deploy status
    fi
  fi

  #----------------------------------------------------------------------
  # wb-logs -- THE ROUTER, while the deployment is UP.
  #
  # Four claims, each measured rather than asserted:
  #   1. fan-in over two services labels every line and loses none: the
  #      labelled count equals the sum of the two source files' line counts;
  #   2. the DEFAULT is silent -- display none produces zero terminal output
  #      from the conductor while the persisted files plainly exist;
  #   3. --level filters STRUCTURED records and passes everything else;
  #   4. a tmux pane is a window onto a file: it is killed here, and the lane
  #      still completes, because no service ever ran inside it.
  #----------------------------------------------------------------------
  if [ "$SCENARIO" = "wb-logs" ]; then
    echo "--- log routing ---" | tee -a "$WORKDIR/summary.txt"

    # The observability POLICY comes from a document, not from a flag.
    pf_run import_logs "spec" "import" "$WORKDIR/spec3/Wb_003_logs.problem.json" \
      --author wb-logs --note "the observability policy"
    pf_run validate_logs "spec" "validate" "wb003.logs@1"

    # The two services whose streams are fanned in. Named explicitly so the
    # assertion can count their source files rather than infer a set.
    pf_run logs_fanin logs --service sub1,sub2

    # THE SOURCE FILES, counted by the lane itself, on the same lines the
    # router would have read: complete lines only.
    DEPLOY_LOG_DIR="$(find "$RUN_ROOT" -type d -name 'deploy-*' 2>/dev/null | head -1)"
    : > "$WORKDIR/out/log_source_counts.txt"
    for svc in sub1 sub2; do
      f="$(find "$RUN_ROOT" -name "$svc.log" 2>/dev/null | head -1)"
      if [ -n "$f" ] && [ -f "$f" ]; then
        printf '%s %s\n' "$svc" "$(/usr/bin/grep -c '' "$f")" \
          >> "$WORKDIR/out/log_source_counts.txt"
        cp "$f" "$WORKDIR/out/source_$svc.log"
      else
        printf '%s %s\n' "$svc" "MISSING" >> "$WORKDIR/out/log_source_counts.txt"
      fi
    done
    echo "  source line counts: $(tr '\n' ' ' < "$WORKDIR/out/log_source_counts.txt")" \
      | tee -a "$WORKDIR/summary.txt"

    # THE SILENT DEFAULT. The conductor's own stdout is captured in
    # conductor.out; its size is recorded before and after a routing call so
    # "zero conductor-side terminal emission" is a measurement.
    wc -c < "$WORKDIR/conductor.out" > "$WORKDIR/out/conductor_out_before.txt"
    pf_run logs_silent logs --service sub1,sub2
    wc -c < "$WORKDIR/conductor.out" > "$WORKDIR/out/conductor_out_after.txt"

    # THE DOCUMENT'S POLICY, applied by naming the revision.
    pf_run logs_policy logs "wb003.logs@1" --service sub1,sub2

    pf_run logs_level logs --service sub1,sub2 --level error
    pf_run logs_missing logs --service no_such_service

    # tmux: opened, verified, then a pane is KILLED and the deployment is
    # asked whether anything changed.
    pf_run logs_tmux logs --service sub1,sub2 --terminal tmux
    TMUX_SESSION="$(python3 -c 'import json,sys
try:
    d=json.load(open(sys.argv[1]))
    print(d.get("tmux",{}).get("session",""))
except Exception:
    print("")' "$WORKDIR/out/logs_tmux.json")"
    {
      echo "session=$TMUX_SESSION"
      if [ -n "$TMUX_SESSION" ] && tmux has-session -t "$TMUX_SESSION" 2>/dev/null; then
        echo "session_present=1"
        echo "panes=$(tmux list-panes -t "$TMUX_SESSION" 2>/dev/null | wc -l)"
        tmux kill-session -t "$TMUX_SESSION" 2>/dev/null
        echo "session_killed=1"
      else
        echo "session_present=0"
        echo "panes=0"
        echo "session_killed=0"
      fi
    } > "$WORKDIR/out/tmux_state.txt"
    echo "  tmux: $(tr '\n' ' ' < "$WORKDIR/out/tmux_state.txt")" | tee -a "$WORKDIR/summary.txt"

    # THE RUN THAT MUST COMPLETE WITH THE PANE GONE. Closing a window onto a
    # file cannot change what the file's writer is doing, and this is where
    # that stops being an argument.
    pf_run run_after_pane_killed run "$APP_ID@1" --wait "$TIMEOUT"
    pf_run status_after_pane status
  fi

  #----------------------------------------------------------------------
  # wb-launch: THE LAUNCHER'S OWN FILES, copied out before the drain so
  # the asserter can hold them against the conductor's: <instance>.pfl.log
  # (the stream the launcher relayed) against <instance>.log (the channel's
  # stdout), and the launcher's records.
  #----------------------------------------------------------------------
  if [ "$SCENARIO" = "wb-launch" ]; then
    DEPLOY_LOG_DIR="$(find "$RUN_ROOT" -maxdepth 1 -type d -name 'deploy-*' 2>/dev/null | head -1)"
    echo "run_root=$RUN_ROOT" > "$WORKDIR/out/launch_files.txt"
    echo "deploy_dir=$DEPLOY_LOG_DIR" >> "$WORKDIR/out/launch_files.txt"
    ls "$DEPLOY_LOG_DIR" >> "$WORKDIR/out/launch_files.txt" 2>/dev/null
    for svc in reg ovr rmp sub1 sub2 sub3; do
      if [ -f "$DEPLOY_LOG_DIR/$svc.pfl.log" ] && [ -f "$DEPLOY_LOG_DIR/$svc.log" ]; then
        if cmp -s "$DEPLOY_LOG_DIR/$svc.pfl.log" "$DEPLOY_LOG_DIR/$svc.log"; then
          echo "$svc streams_equal=1" >> "$WORKDIR/out/launch_streams.txt"
        else
          echo "$svc streams_equal=0" >> "$WORKDIR/out/launch_streams.txt"
        fi
      else
        echo "$svc streams_equal=missing" >> "$WORKDIR/out/launch_streams.txt"
      fi
    done
    echo "  launcher streams: $(tr '\n' ' ' < "$WORKDIR/out/launch_streams.txt")" | tee -a "$WORKDIR/summary.txt"
  fi

  pf_run stop deploy stop

  # wb-launch and wb-named: the launchers' records after the drain (the exit
  # each wrote), and every log of the deployment, into the workdir: the short run root goes
  # with the socket directory at teardown.
  if { [ "$SCENARIO" = "wb-launch" ] || [ "$SCENARIO" = "wb-named" ]; } && [ -n "${DEPLOY_LOG_DIR:-}" ]; then
    mkdir -p "$WORKDIR/out/pfl" "$WORKDIR/out/deploy_logs"
    cp "$DEPLOY_LOG_DIR"/*.pfl.pid "$DEPLOY_LOG_DIR"/*.launch.log "$WORKDIR/out/pfl/" 2>/dev/null
    cp "$DEPLOY_LOG_DIR"/*.log "$WORKDIR/out/deploy_logs/" 2>/dev/null
  fi

  # THE POST-STOP CHECK. Every pid the deployment OWNED must be gone, and the
  # check is `kill -0` on the recorded pids rather than a pattern sweep: a
  # pattern would reach the sibling worktrees' constellations, and this harness
  # refuses to do that.
  : > "$WORKDIR/owned_alive_after_stop.txt"
  while read -r oinstance opid; do
    [ -n "$opid" ] || continue
    if kill -0 "$opid" 2>/dev/null; then
      printf '%s %s\n' "$oinstance" "$opid" >> "$WORKDIR/owned_alive_after_stop.txt"
    fi
  done < "$WORKDIR/owned_pids.txt"

  census > "$WORKDIR/census_after_stop.txt"
  echo "  process census after deploy stop: $(cat "$WORKDIR/census_after_stop.txt")" \
    | tee -a "$WORKDIR/summary.txt"

  # Is anything still listening where the InfoRepo is? For a spawning
  # deployment the answer must be no; for a discovering one the harness's own
  # InfoRepo is still there and must be.
  if (exec 3<>"/dev/tcp/localhost/$INFOREPO_PORT") 2>/dev/null; then
    echo "inforepo_listening=1" > "$WORKDIR/inforepo_after_stop.txt"
    exec 3<&- 2>/dev/null
  else
    echo "inforepo_listening=0" > "$WORKDIR/inforepo_after_stop.txt"
  fi

fi

pf_run conductor_stop conductor stop

# Same discipline as the probe above: wait for the conductor process to be
# gone, then measure what it left.
waited=0
while [ "$waited" -lt 200 ]; do
  [ -n "$CONDUCTOR_PID" ] && kill -0 "$CONDUCTOR_PID" 2>/dev/null || break
  sleep 0.1
  waited=$((waited + 1))
done
{
  [ -e "$SOCK" ]      && echo "socket_present=1" || echo "socket_present=0"
  [ -e "$SOCK.lock" ] && echo "lock_present=1"   || echo "lock_present=0"
} > "$WORKDIR/out/conductor_residue.txt"

RUN_END=$(date +%s)
ELAPSED=$((RUN_END - RUN_START))
echo "wall clock    : ${ELAPSED}s" | tee -a "$WORKDIR/summary.txt"

sleep 2
teardown

#--------------------------------------------------------------------------
# Assert
#
# Every line printed from here on is part of the lane's ASSERTION OUTPUT, which
# three consecutive runs must produce byte for byte. Nothing timing-derived,
# no pids, no paths, no wall clocks.
#--------------------------------------------------------------------------
echo "--- asserting ---" | tee -a "$WORKDIR/summary.txt"

"$REPO_ROOT/tests/e2e/$ASSERTER" "$WORKDIR" 2>&1 \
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
