#!/usr/bin/env bash
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# run_scenario.sh -- PlasticFog end-to-end regression harness (Track A).
#
# Stages a private copy of the seven service directories, launches the full
# 8-process DDS constellation against an isolated domain/InfoRepo port, waits
# for the RMP to finish its solve, and hands the workdir to assert_scenario.sh.
#
# The tracked repo directories are never written to and never used as a cwd.
#
# See README.md for the interface, the domain/port allocation table, and the
# teardown protocol.

# Deliberately no `set -e`: every failure path must reach the teardown trap.
set -uo pipefail

#--------------------------------------------------------------------------
# Defaults
#--------------------------------------------------------------------------
REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"

# The product marks this harness waits on, counts and scrapes. Sourced HERE,
# at the top, because the three marks are assigned in the defaults below --
# long before lib.sh is sourced further down.
. "$(dirname "${BASH_SOURCE[0]}")/marks.sh"

# Where the freshly built service binaries come from. Overridable so a run can
# be staged from a scratch build tree -- e.g. a tree linked against a patched
# vendor prefix -- without touching the default build/ or this script:
#
#   PF_BUILD_DIR=$PWD/build-batch tests/e2e/run_scenario.sh --scenario pf002 ...
#
# NOTE for such runs: the service binaries carry RUNPATH, not RPATH, so a
# LD_LIBRARY_PATH already pointing at another COIN-OR prefix takes precedence
# over the RUNPATH baked in at link time and the run silently loads the wrong
# libDecomp. Prepend the intended prefix's lib directory to LD_LIBRARY_PATH
# before invoking this script.
BUILD_DIR="${PF_BUILD_DIR:-$REPO_ROOT/build}"

SCENARIO=""
DOMAIN=200
INFOREPO_PORT=12346
# --inforepo-host H, the address the InfoRepo
# listens on and every process is pointed at; --advertise A, the address every
# process advertises to its peers, by the transport file lib.sh's
# pf_lib_address_args writes. Defaults localhost and none: the added
# arguments are an array that is empty unless A is given.
INFOREPO_HOST=localhost
ADVERTISE=""
PF_ADDRESS_ARGS=()
TIMEOUT=300
WORKDIR=""
KEEP=0
OMIT=""
DEGRADE=""
CHAOS_ARG=""   # net4b (NB4-19): --chaos SERVICE=SPEC, run_nested.sh's SEAM-1b shape

# Per-subproblem missing-subproblem policy (--policy NAME=VALUE, repeatable).
#
# WHICH MECHANISM THIS USES, AND WHY. This harness drives the LEGACY submission
# path: it stages app/Pf_00N.zpl as app/Pf.zpl and launches `pf_App --demo`,
# the built-in demonstration, so pf_Submit_Flow's generalized path never runs and no
# pf.problem_definition.v1 document exists to carry the per-subproblem policy
# ATTRIBUTE. Injecting the attribute is therefore not possible here.
#
# --policy consequently uses the per-service ENVIRONMENT override,
# PF_SUBPROB_POLICY_<serviceId>, which is level 2 of the precedence chain in
# docs/design/DESIGN_FAILURE_POLICY.md P5:
#
#   per-subproblem attribute > per-subproblem env > global env > default
#
# The service id is resolved from the STAGED tree, not hardcoded: each staged
# sub*/pf_Subprob_Service_Id.ini holds the id that service will register under
# (sub1=10058, sub2=10048, sub3=10038 today, but the file is read rather than
# assumed). The override is exported to every service because the RMP is what
# applies it, and the harness's own environment is never modified.
declare -a POLICY_SPECS=()

# Fault injection (--degrade). The reply timeout handed to the constellation:
# long enough that a healthy subproblem always answers inside it, short enough
# that a dead one is declared missing in seconds rather than at the ten-minute
# operational default.
DEGRADE_TIMEOUT=20

# The subproblem-side mark that one cost reply is about to go out. Killing on
# the FIRST occurrence means the RMP has already consumed a real distributed
# column from this service, so the run exercises loss mid-solve rather than a
# service that never worked at all. The mark is emitted at the same site the old
# Debug_Output print sat at and still BEFORE the write, so the fault lands in
# exactly the same place at every Debug_Output level, 0 included.
DEGRADE_MARK="$PF_MARK_SUBPROB_PUBLISH_BEGIN"

# When the kill happens.
#
#   first-reply  (default) SIGTERM the target the moment it has published its
#                first cost reply, so the run exercises loss MID-SOLVE against
#                a service that demonstrably worked.
#   pre-solve    SIGTERM the target as soon as it has registered, before the
#                app triggers the solve, so it answers nothing at all.
#
# pre-solve exists because batch pricing made first-reply unreliable rather
# than wrong. Measured on this machine: pf002's whole distributed pricing phase
# is about 40 ms serial and about 20 ms batched, while the watcher's
# log-to-signal latency is roughly 25 ms. Serially the kill usually lands
# around round 4 of 7; batched it usually lands after the last round, and the
# "degraded" run is then not degraded at all -- it passes every strict check
# and asserts nothing. A fault injector that silently injects nothing is worse
# than one that is explicit about when it fires, so batch degrade runs use
# pre-solve and say so.
DEGRADE_WHEN="first-reply"

# pre-solve burns one reply timeout per round for the dead block, so its
# timeout is shorter than the first-reply one: a healthy subproblem answers in
# single-digit milliseconds, and 5 s is still three orders of magnitude of
# headroom, while 20 s would make a 7-round pf002 run take well over two
# minutes.
DEGRADE_PRESOLVE_TIMEOUT=5

# THE KILL DISCIPLINE, shared by --degrade and the gate self-test.
#
# A fault injector that sends a signal has not injected a fault; it has asked
# for one. A degrade run can ask and lose: sub1
# answers all eight rounds, and the run fails on the two assertions that
# check what the fault CAUSED -- with nothing to record, because nothing had
# happened. That run's own logs give the width of the window: sub1's eight
# pricing rounds ran from 22:20:52.252Z to 22:20:52.276Z, twenty-four
# milliseconds end to end, so every millisecond of harness latency is most of
# a round and a signal that is merely sent is a coin toss.
#
# The kill is therefore a sequence, not a signal:
#
#   SIGTERM   the graceful path stays exercised: the same signal teardown
#             sends, so the service still leaves through its own cleanup;
#   grace     PF_E2E_KILL_GRACE_MS (default 250) for the target to go;
#   SIGKILL   for a target still there when the grace expires;
#   confirm   the pid is then polled until it is really gone, and if it is not,
#             the RUN FAILS. A "degraded" run whose target is still answering
#             is not a degraded run and must never reach the assertions.
#
# A run that needed SIGKILL is not a failure; it is recorded. The summary line
# says which signal ended the target and how long it took.
KILL_GRACE_MS="${PF_E2E_KILL_GRACE_MS:-250}"

# How long the escalation itself is given before the run is failed. Generous on
# purpose: a process that has been SIGKILLed and is still there two seconds
# later is not slow, it is wedged in uninterruptible I/O, and the run has
# nothing left worth asserting.
KILL_CONFIRM_MS=2000

# Set to 1 around a kill performed on the main shell's own thread of control,
# where the line belongs on the run's stdout as well as in summary.txt. The
# watchers leave it 0: they run in the background, and their output would
# interleave with the run's narration.
PF_KILL_ECHO=0

# Assertion profile handed to assert_scenario.sh; --degrade switches it.
ASSERT_MODE="strict"

# --mode unavailable: the services-unavailable fast-fail check.
#
# This is the ONE mode that drives the GENERALIZED submission path, and it has
# to: exit_ServicesUnavailable is a pf_Submit_Flow exit code, and the legacy
# App.cpp demo has no exit codes and no count enforcement at all. The app is
# therefore launched with --problem, and the run asserts the PROCESS EXIT CODE
# rather than a solve.
#
# Nothing is expected to solve here. The point is that a constellation missing a
# required service FAILS FAST with a diagnosis, instead of hanging until the
# solve timeout and reporting "timed out" -- which is true of the symptom and
# useless as a diagnosis.
UNAVAILABLE=0

# The generalized problem document used by that mode. It is the schema-level
# equivalent of the pf002 scenario, so the placement counts it asks for (one R,
# three S) are exactly the ones --omit sub2 breaks.
UNAVAILABLE_PROBLEM="examples/Pf_002.problem.json"

# How long to give the app to fail. It must exceed the registry reply timeout
# (30s, pf_Submit_Flow.cpp PF_REGISTRY_REPLY_TIMEOUT_SECONDS) plus startup, and
# must be well under the solve timeout so that a HANG is caught as a failure of
# this check rather than being absorbed by the outer wait.
UNAVAILABLE_EXIT_TIMEOUT=40

# The exit code pf_Submit_Flow returns for a count shortfall.
UNAVAILABLE_EXPECTED_EXIT=8

# Stale-reply injection (--inject-stale). Publishes one SUBPROB_SOLUTION sample
# with correct correlation ids and a wildly out-of-band iterCount, to prove the
# RMP rejects it instead of accepting it as this iteration's column.
#
# Ungated: the tool offers the leaf's own liveliness lease, so it matches a
# settled constellation at once and the RMP rejects its sample by name whether
# or not a round is in flight (`transport.stale_reply`). The lane
# pf_e2e_pf002_inject_stale is registered. See tests/e2e/README.md.
INJECT_STALE=0
INJECT_TARGET="sub1"
INJECT_ITER=999999
INJECT_MARK="$PF_MARK_PRICE_PUBLISH_BEGIN"

# Hard wall on the injector process itself, so a tool that hangs cannot hold the
# run open. It must exceed the tool's own discovery budget, or the tool is
# killed mid-search and the run reports "nothing injected" for the wrong reason.
INJECT_HARD_TIMEOUT="${PF_E2E_INJECT_HARD_TIMEOUT:-45}"

# Where the tool is. It is built only with -DPF_BUILD_TEST_TOOLS=ON, which the
# default build preset does not set and the tests preset does, so the tool is
# normally present in build-tests/ and absent from build/. One constant directory
# would report "not built" for a tool that IS built, so the lookup walks the
# places it can actually be, in order of how explicit each one is, and the run
# records
# which of them answered:
#
#   PF_INJECT_TOOL   the documented override; honoured first, and alone
#   PF_TEST_TOOLS_DIR  the directory that holds the test tools of
#                    another build (a copy's build-tests/, say), searched FIRST
#                    when it is set; the places below follow
#   $BUILD_DIR       whatever build tree this run is already using, so
#                    PF_BUILD_DIR moves the injector with everything else
#   build-tests/     the tests preset, where PF_BUILD_TEST_TOOLS=ON is set
#   build/           the default preset; last, and the name kept in the error
INJECT_TOOL="${PF_INJECT_TOOL:-}"
INJECT_TOOL_FROM="PF_INJECT_TOOL"
if [ -z "$INJECT_TOOL" ]; then
  for pf_inject_cand in \
    ${PF_TEST_TOOLS_DIR:+"$PF_TEST_TOOLS_DIR/pf_InjectStaleCosts"} \
    "$BUILD_DIR/pf_InjectStaleCosts" \
    "$REPO_ROOT/build-tests/pf_InjectStaleCosts" \
    "$REPO_ROOT/build/pf_InjectStaleCosts"
  do
    if [ -x "$pf_inject_cand" ]; then
      INJECT_TOOL="$pf_inject_cand"
      INJECT_TOOL_FROM="search"
      if [ -n "${PF_TEST_TOOLS_DIR:-}" ] && [ "$pf_inject_cand" = "$PF_TEST_TOOLS_DIR/pf_InjectStaleCosts" ]; then
        INJECT_TOOL_FROM="PF_TEST_TOOLS_DIR"
      fi
      break
    fi
  done
  # Nothing found: name the default-preset path, so the error reads the way it
  # always has rather than naming whichever directory the loop tried last.
  [ -n "$INJECT_TOOL" ] || INJECT_TOOL="$REPO_ROOT/build/pf_InjectStaleCosts"
fi

# Gate self-test (PF_E2E_SELFTEST_NODIST=1). NOT a scenario and not reachable
# from the command line: it exists only to prove that the participation
# assertion in assert_scenario.sh can fail, by reproducing on demand the exact
# run that assertion is written to catch.
#
# It launches pf002 normally with a one-second subproblem reply timeout, then
# SIGTERMs all three subproblem services the instant the RMP publishes its
# first price request -- before any reply can exist. Every block then times out
# in about a second, DIP prices all of them locally with its internal CBC
# fallback, and the solve completes with the CORRECT objective and the correct
# path lengths (its status word Feasible: it is priced on stand-ins) while no
# subproblem service published a
# single cost reply. That is the lying-green run: strict mode must FAIL, and
# must fail on the participation check specifically.
#
# Deliberately not tied to the pf_ReducedCosts instance-handle defect it guards
# against: that defect's behaviour depends on stack layout, so its return
# cannot be made to fail on demand. This mode forces the blind spot directly
# instead.
SELFTEST_NODIST="${PF_E2E_SELFTEST_NODIST:-0}"
SELFTEST_TIMEOUT=1
SELFTEST_MARK="$PF_MARK_PRICE_PUBLISH_BEGIN"

# Services that publish cmd_REGISTER to the register service, in launch order.
REGISTRANTS=(ovr rmp sub1 sub2 sub3)

# Per-service startup banner. M2: pf_App's banner does NOT contain the word
# "Service", so a single shared regex cannot be used.
banner_for() {
  case "$1" in
    reg)  printf '%s' '*  PlasticFog Register Service  *' ;;
    ovr)  printf '%s' '*  PlasticFog OverallProblem Service  *' ;;
    rmp)  printf '%s' '*  PlasticFog RMP Service  *' ;;
    sub1|sub2|sub3) printf '%s' '*  PlasticFog Subprob Service  *' ;;
    app)  printf '%s' '*  PlasticFog App  *' ;;
  esac
}

binary_for() {
  case "$1" in
    reg)  printf '%s' 'pf_RegService' ;;
    ovr)  printf '%s' 'pf_OvrService' ;;
    rmp)  printf '%s' 'pf_RmpService' ;;
    sub1|sub2|sub3) printf '%s' 'pf_SubService' ;;
    app)  printf '%s' 'pf_App' ;;
  esac
}

#--------------------------------------------------------------------------
# Argument parsing
#--------------------------------------------------------------------------
usage() {
  cat >&2 <<'USAGE'
Usage: run_scenario.sh --scenario pf001|pf002 [options]

  --scenario pf001|pf002   Required. Installs app/Pf_001.zpl or Pf_002.zpl as Pf.zpl.
  --domain N               DDS domain id                    (default 200)
  --inforepo-port P        DCPSInfoRepo TCP port            (default 12346)
  --inforepo-host H        InfoRepo host (bind and connect) (default localhost)
  --advertise A            Address all processes advertise  (default none; given, writes pf_transport.ini)
  --timeout S              Seconds to wait for the solve    (default 300)
  --workdir DIR            Staging directory                (default tests/e2e/.runs/<UTC>)
  --keep                   Retain the workdir on success (always retained on failure)
  --omit NAME[,NAME...]    Do not launch these services. Test-the-test hook for the
                           negative check; e.g. --omit sub2.
  --inject-stale           Fault injection; publishes one SUBPROB_SOLUTION sample
                           with correct ids and iterCount=999999 during the
                           solve, and additionally asserts that the RMP logged a
                           transport.stale_reply rejection naming the PUBLISHED
                           ids and iteration (B38). Requires a
                           pf_InjectStaleCosts built with
                           -DPF_BUILD_TEST_TOOLS=ON, which is the tests preset:
                           $PF_TEST_TOOLS_DIR (when set), $PF_BUILD_DIR,
                           build-tests/ and build/ are searched in that order,
                           and PF_INJECT_TOOL overrides the search outright.
                           Assertions stay strict: the run must still
                           reproduce the known-good objective.
  --degrade-mode MODE      first-reply (default) kills the --degrade target once it
                           has published one real cost reply; pre-solve kills it
                           before the solve starts, so it answers nothing. Use
                           pre-solve when batch pricing makes the mid-solve window
                           too short to hit reliably; see tests/e2e/README.md.
                           liar (net4b, NB4-19) kills nothing: the target's line
                           carries --chaos NAME=lie_ready_without_reply, so it
                           adopts, says so and withholds every reply; the reply
                           limit names it, the liveliness lease does not.
  --chaos SERVICE=SPEC     net4b (NB4-19): put PF_CHAOS=SPEC on ONE service's launch
                           line (reg, ovr, rmp, sub1, sub2, sub3 or app); the
                           service judges the spec (chaos_mode.md).
  --mode unavailable       Services-unavailable fast-fail check. Launches the app
                           on the GENERALIZED submission path (--problem) and
                           asserts that it exits exit_ServicesUnavailable (8) with
                           a missing-services block, instead of hanging to the
                           solve timeout. Combine with --omit sub2. Nothing
                           solves in this mode and no objective is asserted.
  --policy NAME=VALUE      Repeatable. Sets the missing-subproblem policy for one
                           subproblem service; NAME is sub1, sub2 or sub3 and
                           VALUE is substitute, abort, or retry[:N[:MS]][:then=P].
                           Delivered as PF_SUBPROB_POLICY_<serviceId>, with the
                           id read from the staged sub*/pf_Subprob_Service_Id.ini
                           -- this harness drives the LEGACY .zpl submission, so
                           the per-subproblem attribute of the generalized path
                           does not exist here. See DESIGN_FAILURE_POLICY.md P5.
  --degrade NAME           Fault injection; NAME is sub1, sub2 or sub3. Runs the
                           constellation with a 20s subproblem reply timeout and
                           SIGTERMs NAME as soon as it has published its first
                           cost reply, escalating to SIGKILL if it is still there
                           after PF_E2E_KILL_GRACE_MS (default 250) and failing
                           the run outright if it never leaves -- the summary
                           line records which signal ended it and after how long.
                           Implies the "degraded" assertion profile,
                           which deliberately does NOT check the known-good
                           objective: a degraded run is not a reproduction.
USAGE
  exit 2
}

while [ $# -gt 0 ]; do
  case "$1" in
    --scenario)      SCENARIO="${2:-}"; shift 2 ;;
    --domain)        DOMAIN="${2:-}"; shift 2 ;;
    --inforepo-port) INFOREPO_PORT="${2:-}"; shift 2 ;;
    --inforepo-host)
      INFOREPO_HOST="${2:-}"
      [ -n "$INFOREPO_HOST" ] || { echo "run_scenario.sh: --inforepo-host wants a host or address" >&2; usage; }
      shift 2 ;;
    --advertise)
      ADVERTISE="${2:-}"
      [ -n "$ADVERTISE" ] || { echo "run_scenario.sh: --advertise wants an address" >&2; usage; }
      shift 2 ;;
    --timeout)       TIMEOUT="${2:-}"; shift 2 ;;
    --workdir)       WORKDIR="${2:-}"; WORKDIR_SUPPLIED=1; shift 2 ;;
    --keep)          KEEP=1; shift ;;
    --omit)          OMIT="${2:-}"; shift 2 ;;
    --degrade)       DEGRADE="${2:-}"; shift 2 ;;
    --policy)        POLICY_SPECS+=("${2:-}"); shift 2 ;;
    --mode)
      case "${2:-}" in
        unavailable) UNAVAILABLE=1; ASSERT_MODE="unavailable" ;;
        abort)       ASSERT_MODE="abort" ;;
        *) echo "run_scenario.sh: --mode must be 'unavailable' or 'abort'" >&2; usage ;;
      esac
      shift 2 ;;
    --degrade-mode)  DEGRADE_WHEN="${2:-}"; shift 2 ;;
    --chaos)         CHAOS_ARG="${2:-}"; shift 2 ;;
    --inject-stale)  INJECT_STALE=1; shift ;;
    -h|--help)       usage ;;
    *) echo "run_scenario.sh: unknown argument '$1'" >&2; usage ;;
  esac
done

case "$SCENARIO" in
  pf001) SCENARIO_SRC="Pf_001.zpl" ;;
  pf002) SCENARIO_SRC="Pf_002.zpl" ;;
  *) echo "run_scenario.sh: --scenario must be pf001 or pf002" >&2; usage ;;
esac

case "$DEGRADE" in
  "")             ;;
  sub1|sub2|sub3)
    # --mode abort is more specific than --degrade's default profile and wins:
    # an aborted solve is not a degraded one, and asserting the degraded profile
    # against it would require a completed solve that abort deliberately prevents.
    [ "$ASSERT_MODE" = "abort" ] || ASSERT_MODE="degraded" ;;
  *) echo "run_scenario.sh: --degrade must be sub1, sub2 or sub3" >&2; usage ;;
esac

case "$DEGRADE_WHEN" in
  first-reply|pre-solve|liar) ;;
  *) echo "run_scenario.sh: --degrade-mode must be first-reply, pre-solve or liar" >&2; usage ;;
esac

# --chaos SERVICE=SPEC -- PF_CHAOS=SPEC on ONE service's
# launch line (run_nested.sh's shape). The spec itself is judged by the
# service, which refuses anything it does not define (chaos.invalid_spec); this
# only splits it and refuses a service this runner does not launch. Mode liar:
# the --degrade target is not killed at all -- its line carries
# lie_ready_without_reply, so it adopts, says so, and withholds every reply.
CHAOS_SERVICE=""
CHAOS_SPEC=""
if [ -n "$CHAOS_ARG" ]; then
  CHAOS_SERVICE="${CHAOS_ARG%%=*}"
  CHAOS_SPEC="${CHAOS_ARG#*=}"
  case "$CHAOS_SERVICE" in
    reg|ovr|rmp|sub1|sub2|sub3|app) ;;
    *) echo "run_scenario.sh: --chaos wants SERVICE=SPEC with SERVICE one of reg ovr rmp sub1 sub2 sub3 app, got '$CHAOS_ARG'" >&2; usage ;;
  esac
  if [ -z "$CHAOS_SPEC" ] || [ "$CHAOS_SPEC" = "$CHAOS_ARG" ]; then
    echo "run_scenario.sh: --chaos wants SERVICE=SPEC, got '$CHAOS_ARG'" >&2; usage
  fi
fi
if [ "$DEGRADE_WHEN" = "liar" ] && { [ -z "$DEGRADE" ] || [ "$CHAOS_SERVICE" != "$DEGRADE" ] || [ "$CHAOS_SPEC" != "lie_ready_without_reply" ]; }; then
  echo "run_scenario.sh: --degrade-mode liar wants --degrade NAME and --chaos NAME=lie_ready_without_reply on the same service" >&2; usage
fi

if [ -z "$DEGRADE" ] && [ "$DEGRADE_WHEN" != "first-reply" ]; then
  echo "run_scenario.sh: --degrade-mode has no meaning without --degrade" >&2
  usage
fi

# The grace window is arithmetic in the kill helper, so a non-numeric value has
# to be refused here rather than turned into a silently skipped grace.
case "$KILL_GRACE_MS" in
  ""|*[!0-9]*)
    echo "run_scenario.sh: PF_E2E_KILL_GRACE_MS must be a whole number of milliseconds (got '$KILL_GRACE_MS')" >&2
    exit 2 ;;
esac

if [ "$INJECT_STALE" = 1 ]; then
  # No environment gate (the gate line reads 0 for it): the injector's writer
  # offers the leaf's own liveliness lease, so it matches the RMP reader's 15 s
  # request at once (the default infinite lease does not match), and the lane
  # pf_e2e_pf002_inject_stale runs ungated.
  if [ ! -x "$INJECT_TOOL" ]; then
    echo "run_scenario.sh: --inject-stale needs pf_InjectStaleCosts at $INJECT_TOOL" >&2
    echo "  build it with: cmake -S . -B build-tools -DPF_BUILD_TEST_TOOLS=ON && cmake --build build-tools --target pf_InjectStaleCosts" >&2
    echo "  searched, in order: \$PF_TEST_TOOLS_DIR (${PF_TEST_TOOLS_DIR:-unset}), \$PF_BUILD_DIR ($BUILD_DIR), $REPO_ROOT/build-tests, $REPO_ROOT/build" >&2
    echo "  then re-run with PF_INJECT_TOOL=<path-to-pf_InjectStaleCosts>" >&2
    exit 2
  fi
fi

case "$SELFTEST_NODIST" in
  0) ;;
  1)
    if [ "$SCENARIO" != pf002 ]; then
      echo "run_scenario.sh: PF_E2E_SELFTEST_NODIST=1 is defined against pf002 only" >&2
      exit 2
    fi
    if [ -n "$DEGRADE" ] || [ "$INJECT_STALE" = 1 ]; then
      echo "run_scenario.sh: PF_E2E_SELFTEST_NODIST=1 cannot be combined with --degrade or --inject-stale" >&2
      exit 2
    fi
    ;;
  *)
    echo "run_scenario.sh: PF_E2E_SELFTEST_NODIST must be 0 or 1 (got '$SELFTEST_NODIST')" >&2
    exit 2
    ;;
esac

if [ -z "$WORKDIR" ]; then
  WORKDIR="$REPO_ROOT/tests/e2e/.runs/$(date -u +%Y%m%dT%H%M%SZ)-$SCENARIO"
fi
mkdir -p "$WORKDIR" || exit 1
WORKDIR="$(cd "$WORKDIR" && pwd)"

# HYG: the retention policy (lib.sh, pf_lib_prune_runs), called as this
# run's own workdir exists and is the newest. It writes to stderr only. This
# script sources lib.sh further down, for the reason given there, so the policy
# is sourced in a subshell here and leaves nothing behind.
case "$WORKDIR" in
  "$REPO_ROOT/tests/e2e/.runs/"*)
    ( . "$REPO_ROOT/tests/e2e/lib.sh" && pf_lib_prune_runs "$REPO_ROOT/tests/e2e/.runs" "${PF_RUNS_KEEP:-20}" ) || true ;;
esac

is_omitted() {
  case ",$OMIT," in (*",$1,"*) return 0 ;; esac
  return 1
}

#--------------------------------------------------------------------------
# Teardown -- runs on every exit path
#--------------------------------------------------------------------------
declare -a PIDS=()
declare -a PIDNAMES=()
declare -a FIFO_FDS=()
INFOREPO_PID=""
RMP_PID=""
APP_PID=""
DEGRADE_PID=""
DEGRADE_WATCHER_PID=""
INJECT_WATCHER_PID=""
SELFTEST_WATCHER_PID=""
TORN_DOWN=0

# Environment prefix applied to every service. `env` with no assignments is a
# no-op passthrough, so the single launch line below stays single. Under
# --degrade the reply-timeout override is appended here and nowhere else: the
# harness's own environment is never modified, so a later strict run in the
# same shell cannot inherit the short timeout.
declare -a LAUNCH_ENV=(env)

teardown() {
  [ "$TORN_DOWN" = 1 ] && return
  TORN_DOWN=1

  echo "--- teardown ---" | tee -a "$WORKDIR/summary.txt"

  # Retire the fault-injection watcher first. Left running it could SIGTERM a
  # pid that the sweep below is already reaping, or outlive the run entirely.
  if [ -n "$DEGRADE_WATCHER_PID" ]; then
    kill -TERM "$DEGRADE_WATCHER_PID" 2>/dev/null
    { wait "$DEGRADE_WATCHER_PID"; } 2>/dev/null
    DEGRADE_WATCHER_PID=""
  fi

  # Same treatment for the gate self-test's watcher, and for the same reason:
  # it holds three service pids and must not outlive the sweep below.
  if [ -n "$SELFTEST_WATCHER_PID" ]; then
    kill -TERM "$SELFTEST_WATCHER_PID" 2>/dev/null
    { wait "$SELFTEST_WATCHER_PID"; } 2>/dev/null
    SELFTEST_WATCHER_PID=""
  fi

  # The injector is short-lived and `timeout`-bounded, so this waits for it
  # rather than killing it: a half-published sample would be a worse artefact
  # than two extra seconds of teardown.
  if [ -n "$INJECT_WATCHER_PID" ]; then
    { wait "$INJECT_WATCHER_PID"; } 2>/dev/null
    INJECT_WATCHER_PID=""
  fi

  # SIGTERM every recorded service PID. Only by PID: a pattern-based sweep
  # would reach the sibling worktrees' constellations.
  local i
  for i in "${!PIDS[@]}"; do
    kill -TERM "${PIDS[$i]}" 2>/dev/null
  done

  # pf_App's legacy menu blocks in `cin >>` (App.cpp), and
  # std::signal installs with restart semantics, so the blocked read resumes and
  # the stop flag is not observed until input arrives. pf_RegService and
  # pf_OvrService do not read stdin (their loops wait on a 200 ms bound); the
  # token below is harmless to them.
  #
  # It must be a real token, not a bare newline: those reads extract an int or
  # a char, and operator>> skips leading whitespace, so "\n" alone leaves the
  # read blocked and the process has to be SIGKILLed. "1" matches pf_App's
  # "Continue" case and falls through the switch in the other two, so all three
  # loops iterate once, observe g_StopRequested, and exit through their own
  # deleteParticipant() + shutdown() path.
  local fd
  for fd in "${FIFO_FDS[@]}"; do
    printf '1\n' >&"$fd" 2>/dev/null
  done

  # Wait up to 10s for graceful exits.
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

  # SIGKILL survivors and name them: a service needing SIGKILL is a reportable
  # observation, not a silent cleanup detail.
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

  # Reaping a SIGKILLed child makes the shell emit an asynchronous
  # "<pid> Killed  ( cd ... )" job notification; suppress that log noise, since
  # every SIGKILL is already reported by name above.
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
  echo "scenario      : $SCENARIO ($SCENARIO_SRC)"
  echo "domain        : $DOMAIN"
  echo "inforepo port : $INFOREPO_PORT"
  echo "timeout       : ${TIMEOUT}s"
  echo "workdir       : $WORKDIR"
  echo "build dir     : $BUILD_DIR"
  echo "repo HEAD     : $(git -C "$REPO_ROOT" rev-parse HEAD)"
  [ -n "$OMIT" ] && echo "omitted       : $OMIT"
  [ -n "$DEGRADE" ] && echo "degrade       : $DEGRADE (mode $DEGRADE_WHEN, reply timeout ${DEGRADE_TIMEOUT}s)"
  [ -n "$CHAOS_SPEC" ] && echo "chaos         : $CHAOS_SERVICE=$CHAOS_SPEC (on $CHAOS_SERVICE's launch line)"
  [ "$INJECT_STALE" = 1 ] && echo "inject-stale  : $INJECT_TARGET, iterCount=$INJECT_ITER"
  [ "$SELFTEST_NODIST" = 1 ] && echo "selftest      : nodist (gate self-test; strict assertions are EXPECTED to fail)"
  echo "assert mode   : $ASSERT_MODE"
  echo "started       : $(date -u +%Y-%m-%dT%H:%M:%SZ)"
} | tee -a "$WORKDIR/summary.txt"

echo "--- staging ---" | tee -a "$WORKDIR/summary.txt"
# lib.sh's pure helpers, here for the one copy step every runner shares (pf_lib_install_binary); it is sourced again
# further down for the registration mark, which defines nothing differently.
. "$REPO_ROOT/tests/e2e/lib.sh"
for d in app reg ovr rmp sub1 sub2 sub3; do
  rm -rf "${WORKDIR:?}/$d"
  cp -a "$REPO_ROOT/$d" "$WORKDIR/$d" || fail "could not stage $d"
  # Fresh binary from build/ -- removes the stale-copy failure class entirely.
  pf_lib_install_binary "$BUILD_DIR/$(binary_for "$d")" "$WORKDIR/$d" \
    || fail "$PF_LIB_INSTALL_ERROR"
  # Isolate this worktree's constellation onto its own domain.
  printf '%s\n' "$DOMAIN" > "$WORKDIR/$d/pf_Domain_Id.ini"
done

# Install the scenario explicitly. app/Pf.zpl in the repo is content-identical
# to Pf_002.zpl apart from a header comment; it is never trusted.
cp -f "$REPO_ROOT/app/$SCENARIO_SRC" "$WORKDIR/app/Pf.zpl" \
  || fail "could not install $SCENARIO_SRC as app/Pf.zpl"

# The services-unavailable mode submits the generalized document, so stage it
# beside the model sources it references.
if [ "$UNAVAILABLE" = 1 ]; then
  [ -f "$REPO_ROOT/$UNAVAILABLE_PROBLEM" ] \
    || fail "--mode unavailable needs $UNAVAILABLE_PROBLEM in the repo"
  cp -f "$REPO_ROOT/$UNAVAILABLE_PROBLEM" "$WORKDIR/app/" \
    || fail "could not stage $UNAVAILABLE_PROBLEM"
  echo "  staged $(basename "$UNAVAILABLE_PROBLEM") for the generalized submission" \
    | tee -a "$WORKDIR/summary.txt"
fi
echo "  staged 7 directories; installed $SCENARIO_SRC as app/Pf.zpl; domain=$DOMAIN" \
  | tee -a "$WORKDIR/summary.txt"

# Resolve --policy specs as the tree is staged: the service ids live in
# the staged .ini files, so they are read rather than assumed.
if [ "${#POLICY_SPECS[@]}" -gt 0 ]; then
  for spec in "${POLICY_SPECS[@]}"; do
    case "$spec" in
      *=*) ;;
      *) fail "--policy expects NAME=VALUE (got '$spec')" ;;
    esac
    pname="${spec%%=*}"
    pvalue="${spec#*=}"
    case "$pname" in
      sub1|sub2|sub3) ;;
      *) fail "--policy NAME must be sub1, sub2 or sub3 (got '$pname')" ;;
    esac
    [ -n "$pvalue" ] || fail "--policy $pname= has an empty value"

    idfile="$WORKDIR/$pname/pf_Subprob_Service_Id.ini"
    [ -f "$idfile" ] || fail "--policy $pname: no $idfile in the staged tree"
    pid_value="$(tr -d '[:space:]' < "$idfile")"
    case "$pid_value" in
      ''|*[!0-9]*) fail "--policy $pname: '$idfile' does not hold a decimal service id" ;;
    esac

    LAUNCH_ENV+=("PF_SUBPROB_POLICY_${pid_value}=${pvalue}")
    printf '%s %s %s\n' "$pname" "$pid_value" "$pvalue" >> "$WORKDIR/policies"
    echo "  policy: $pname (service id $pid_value) -> $pvalue (PF_SUBPROB_POLICY_${pid_value})" \
      | tee -a "$WORKDIR/summary.txt"
  done
fi

if [ -n "$DEGRADE" ]; then
  if [ "$DEGRADE_WHEN" = "pre-solve" ]; then
    DEGRADE_TIMEOUT="$DEGRADE_PRESOLVE_TIMEOUT"
    # A target killed before the solve is named at the RMP's READINESS WINDOW.
    # This mode runs on a 60 s window (below the default of the key
    # pf.hosting.ready_timeout_s, whose default is 1,200 s), and says so here.
    case "${PF_CONFIG:-}" in
      @*) ;;   # a keys file is the caller's own statement
      *)  LAUNCH_ENV+=("PF_CONFIG=${PF_CONFIG:+$PF_CONFIG;}pf.hosting.ready_timeout_s=60") ;;
    esac
  fi
  LAUNCH_ENV+=("PF_SUBPROB_REPLY_TIMEOUT_SECONDS=$DEGRADE_TIMEOUT")
  # assert_scenario.sh resolves the killed service's numeric id from the staged
  # tree, so a preserved workdir stays self-describing and the assert script
  # keeps its three-argument interface.
  printf '%s\n' "$DEGRADE" > "$WORKDIR/degraded_service"
  # The mode beside the target, so assert_scenario.sh's
  # degraded profile reads the vocabulary the run ends in -- transport.timeout
  # for a kill after the first reply, transport.children_not_ready for one
  # before the solve (the readiness window names the child).
  printf '%s\n' "$DEGRADE_WHEN" > "$WORKDIR/degrade_mode"
  if [ "$DEGRADE_WHEN" = "liar" ]; then
    echo "  degrade: $DEGRADE will adopt, say so and withhold every reply (mode liar); reply timeout ${DEGRADE_TIMEOUT}s" \
      | tee -a "$WORKDIR/summary.txt"
  elif [ "$DEGRADE_WHEN" = "pre-solve" ]; then
    echo "  degrade: $DEGRADE will be killed before the solve starts (mode pre-solve); reply timeout ${DEGRADE_TIMEOUT}s" \
      | tee -a "$WORKDIR/summary.txt"
  else
    echo "  degrade: $DEGRADE will be killed after its first cost reply; reply timeout ${DEGRADE_TIMEOUT}s" \
      | tee -a "$WORKDIR/summary.txt"
  fi
fi

if [ "$SELFTEST_NODIST" = 1 ]; then
  LAUNCH_ENV+=("PF_SUBPROB_REPLY_TIMEOUT_SECONDS=$SELFTEST_TIMEOUT")
  echo "  selftest: all subproblem services will be killed at the RMP's first price publish; reply timeout ${SELFTEST_TIMEOUT}s" \
    | tee -a "$WORKDIR/summary.txt"
fi

if [ "$INJECT_STALE" = 1 ]; then
  # assert_scenario.sh adds the stale-reply assertion when it sees this file,
  # so a preserved workdir carries its own assertion profile.
  : > "$WORKDIR/injected_stale"
  echo "  inject-stale: armed; tool=$INJECT_TOOL (from $INJECT_TOOL_FROM), target=$INJECT_TARGET, iterCount=$INJECT_ITER" \
    | tee -a "$WORKDIR/summary.txt"
fi

mkdir -p "$WORKDIR/stdin"

#--------------------------------------------------------------------------
# Launch helpers
#--------------------------------------------------------------------------

# wait_for <file> <literal-string> <seconds> <label>
wait_for() {
  local file="$1" needle="$2" limit="$3" label="$4"
  local waited=0
  while [ "$waited" -lt $((limit * 10)) ]; do
    if [ -f "$file" ] && grep -aqF -- "$needle" "$file" 2>/dev/null; then
      return 0
    fi
    sleep 0.1
    waited=$((waited + 1))
  done
  echo "  timed out after ${limit}s waiting for: $label" | tee -a "$WORKDIR/summary.txt"
  return 1
}

# wait_for_count <file> <literal-string> <n> <seconds> <label>
wait_for_count() {
  local file="$1" needle="$2" want="$3" limit="$4" label="$5"
  local waited=0 have=0
  while [ "$waited" -lt $((limit * 10)) ]; do
    # `grep -c` prints its count and exits 1 when the count is zero, so a
    # `|| echo 0` fallback would append a second zero and break every numeric
    # comparison below. Take the output as-is and normalise an empty result.
    have=$(grep -acF -- "$needle" "$file" 2>/dev/null)
    [ -n "$have" ] || have=0
    [ "$have" -ge "$want" ] && return 0
    sleep 0.1
    waited=$((waited + 1))
  done
  echo "  timed out after ${limit}s waiting for: $label (have $have, want $want)" \
    | tee -a "$WORKDIR/summary.txt"
  return 1
}

# Extra per-service arguments. Only the app takes any: --demo, the built-in
# demonstration this harness drives, or, in the services-unavailable mode, the
# generalized submission of the staged document.
extra_args_for() {
  if [ "$1" = "app" ] && [ "$UNAVAILABLE" = 1 ]; then
    printf '%s\n' "--problem" "$WORKDIR/app/$(basename "$UNAVAILABLE_PROBLEM")" \
                  "--source-root" "$WORKDIR/app" "--wait" "10"
  elif [ "$1" = "app" ]; then
    printf '%s\n' "--demo"
  fi
}

# launch <name>
# stdbuf -oL -eL: the services' ~1,600 std::cout sites are block-buffered when
# redirected to a file, so readiness banners and the completion marker can sit
# unflushed in a 4 KB buffer. Line buffering makes every gate in this script
# observable without touching production code.
launch() {
  local name="$1"
  local bin fifo fd
  bin="$(binary_for "$name")"
  fifo="$WORKDIR/stdin/$name.fifo"

  rm -f "$fifo"
  mkfifo "$fifo" || fail "could not create fifo for $name"
  # O_RDWR keeps the FIFO open for the process lifetime without blocking, so
  # the service's `cin` never sees EOF. EOF here would turn the main loops into
  # 100%-CPU busy spins.
  exec {fd}<>"$fifo" || fail "could not open fifo for $name"
  FIFO_FDS+=("$fd")

  local -a extra=()
  local line
  while IFS= read -r line; do extra+=("$line"); done < <(extra_args_for "$name")

  # The one service --chaos names gets PF_CHAOS on its line.
  local -a envp=("${LAUNCH_ENV[@]}")
  if [ -n "$CHAOS_SPEC" ] && [ "$name" = "$CHAOS_SERVICE" ]; then envp+=("PF_CHAOS=$CHAOS_SPEC"); fi
  ( cd "$WORKDIR/$name" && exec "${envp[@]}" stdbuf -oL -eL "./$bin" "${extra[@]+"${extra[@]}"}" \
      "${PF_ADDRESS_ARGS[@]+"${PF_ADDRESS_ARGS[@]}"}" -DCPSInfoRepo "$INFOREPO_HOST:$INFOREPO_PORT" ) \
    <&"$fd" > "$WORKDIR/$name.out" 2> "$WORKDIR/$name.err" &

  local pid=$!
  PIDS+=("$pid")
  PIDNAMES+=("$name")
  [ "$name" = "rmp" ] && RMP_PID="$pid"
  [ "$name" = "app" ] && APP_PID="$pid"
  [ -n "$DEGRADE" ] && [ "$name" = "$DEGRADE" ] && DEGRADE_PID="$pid"
  echo "$name $pid" >> "$WORKDIR/pids"
  echo "  launched $name ($bin) pid=$pid" | tee -a "$WORKDIR/summary.txt"
}

# pf_now_ms -- milliseconds since the epoch, into PF_NOW_MS.
#
# Sets a variable instead of printing one, and reads EPOCHREALTIME instead of
# calling date: both a command substitution and an external command cost a
# fork, and this is called immediately BEFORE a signal whose whole window is a
# few tens of milliseconds wide. `date` remains the fallback for a shell
# without EPOCHREALTIME (bash < 5).
PF_NOW_MS=0
pf_now_ms() {
  local t="${EPOCHREALTIME:-}"
  if [ -n "$t" ]; then
    t="${t/./}"
    PF_NOW_MS=$(( t / 1000 ))
  else
    PF_NOW_MS=$(date +%s%3N)
  fi
}

# pf_pid_gone <pid> -- true once that process has actually left.
#
# NOT `kill -0` on its own. Every target is a CHILD of this shell and children
# are reaped in teardown and nowhere else, so a service that has already exited
# sits as a zombie until then -- and `kill -0` succeeds on a zombie. A grace
# poll built on `kill -0` would therefore never observe a graceful exit, would
# escalate to SIGKILL every single time, and would then report "did not exit"
# about a process that left on the first signal. /proc reports the state that
# actually distinguishes the two; `kill -0` is the fallback for a system
# without it.
pf_pid_gone() {
  local pid="$1" stat state
  if [ -r "/proc/$pid/stat" ]; then
    stat=$(< "/proc/$pid/stat")
    [ -n "$stat" ] || return 0
    # Field 3, the state, after the comm in parentheses -- stripped to the LAST
    # ") " so a comm containing a parenthesis cannot shift the field.
    state="${stat##*) }"
    state="${state%% *}"
    [ "$state" = "Z" ] && return 0
    return 1
  fi
  kill -0 "$pid" 2>/dev/null && return 1
  return 0
}

# pf_kill_say <line> -- record one kill line.
#
# summary.txt always; stdout as well when PF_KILL_ECHO=1, which only the main
# shell's own kill sets. A watcher's line would otherwise interleave with the
# run's narration on a stream nothing reads it from.
pf_kill_say() {
  if [ "${PF_KILL_ECHO:-0}" = 1 ]; then
    echo "$1" | tee -a "$WORKDIR/summary.txt"
  else
    echo "$1" >> "$WORKDIR/summary.txt"
  fi
}

# pf_confirm_exit <pid> <term-sent-ms> <prefix> -- the half of the kill that
# happens after the signal: grace, escalation, and proof that the pid is gone.
#
# Writes exactly one line, which is the truthful one:
#
#   <prefix>; exited after <ms> ms on <TERM|KILL>
#
# The elapsed time is measured from the SIGTERM, so a KILL line's number
# includes the grace it is given first. A target that survives even the
# escalation gets the other line -- "; target did not exit" -- and a marker
# file the run reads as a hard failure.
#
# Returns 0 when the target is gone, 1 when it is not.
pf_confirm_exit() {
  local pid="$1" started="$2" prefix="$3"
  local signal="TERM" waited=0 elapsed

  while [ "$waited" -lt "$KILL_GRACE_MS" ]; do
    pf_pid_gone "$pid" && break
    sleep 0.005
    waited=$((waited + 5))
  done

  if ! pf_pid_gone "$pid"; then
    kill -KILL "$pid" 2>/dev/null
    signal="KILL"
    waited=0
    while [ "$waited" -lt "$KILL_CONFIRM_MS" ]; do
      pf_pid_gone "$pid" && break
      sleep 0.01
      waited=$((waited + 10))
    done
  fi

  pf_now_ms
  elapsed=$((PF_NOW_MS - started))

  if pf_pid_gone "$pid"; then
    pf_kill_say "$prefix; exited after ${elapsed} ms on ${signal}"
    return 0
  fi

  pf_kill_say "$prefix; target did not exit"
  echo "$prefix" >> "$WORKDIR/kill_unconfirmed"
  return 1
}

# pf_kill_and_confirm <pid> <prefix> -- SIGTERM, then the sequence above.
#
# The one place in this harness that kills a service outside teardown. It is
# handed a single pid, never a pattern: a pattern-based sweep would reach the
# sibling worktrees' constellations.
pf_kill_and_confirm() {
  local pid="$1" prefix="$2" started
  pf_now_ms
  started="$PF_NOW_MS"
  kill -TERM "$pid" 2>/dev/null
  pf_confirm_exit "$pid" "$started" "$prefix"
}

# degrade_watcher <name> <pid> -- the fault injection.
#
# NOT a 0.1s poll loop in the style of wait_for() above: the whole pf002 solve
# runs in about 1.5s, and a poll loop measured at ~200ms of latency reliably
# landed the SIGTERM AFTER the solve had already finished, injecting nothing.
# `tail -F` blocks on inotify instead and reacts in about a millisecond, which
# is what puts the kill inside the solve.
#
# THE KILL HAPPENS INSIDE THE PIPELINE, in the block that reads the matched
# line, because a kill after the pipeline would wait for it, and a pipeline
# is not finished when `grep -m1` matches: bash waits
# for `tail` too, and `tail` only learns its reader is gone when it next writes
# into the closed pipe. While the target is mid-solve it is flooding its own
# stdout, so that write is preceded by a backlog -- measured here at 13 to 16
# ms, against a pricing phase 24 ms wide. Reading the line and killing from the
# consumer costs 0.2 ms.
#
# Termination is still bounded on both sides: `grep -m1` exits on the first
# match and closes the pipe, which takes the tail down with SIGPIPE, and
# `timeout` caps the case where the marker never appears at all. So no
# descendant can outlive the run even though teardown only knows this
# function's own pid.
#
# PIPESTATUS, not the pipeline's status: `set -o pipefail` is in force at the
# top of this script, so the SIGPIPE that kills the tail (141) would otherwise
# mask the consumer's success (0) and every injected fault would be reported as
# "marker never appeared".
#
# SIGTERM is the same signal teardown uses, so the service dies through its own
# cleanup path; the RMP simply stops getting answers from it.
degrade_watcher() {
  local name="$1" pid="$2"
  local out="$WORKDIR/$name.out"
  local matched_line=""

  timeout "$TIMEOUT" tail -n +1 -F "$out" 2>/dev/null \
    | grep -a --line-buffered -m1 -F -- "$DEGRADE_MARK" \
    | {
        IFS= read -r matched_line
        case "$matched_line" in
          *"$DEGRADE_MARK"*) ;;
          *) exit 1 ;;
        esac
        pf_kill_and_confirm "$pid" \
          "  degrade: $name published a cost reply; SIGTERM sent to pid $pid" \
          || exit 2
        exit 0
      }
  local killed="${PIPESTATUS[2]}"

  # 0 gone, 2 still there: either way the kill went out and the helper has
  # already recorded what followed. Anything else means no match at all.
  case "$killed" in
    0|2) ;;
    *) echo "  degrade: '$DEGRADE_MARK' never appeared in $name.out; no kill performed" \
         >> "$WORKDIR/summary.txt" ;;
  esac
  return 0
}

# selftest_nodist_watcher -- the gate self-test's fault injection.
#
# One watcher, three kills. Blocks on rmp.out with the same `tail -F` + `grep
# -m1` + kill-from-the-consumer construction degrade_watcher uses, and for the
# same reason: anything slower is too slow to land inside a solve this short.
# It fires on the RMP's FIRST price publish, so the SIGTERMs go out before any
# subproblem has had the chance to answer, and every block is left to time out.
#
# All three SIGTERMs go out first and the confirmations follow, rather than one
# target being carried through its whole grace window before the next is
# signalled: the premise of this self-test is that no subproblem answers, and
# staggering the signals by a grace window each would hand the later ones a
# round to answer in.
#
# PIDS/PIDNAMES are read from the fork-time copy of this shell's arrays. The
# watcher is armed after every service has launched, so both are complete.
selftest_nodist_watcher() {
  local out="$WORKDIR/rmp.out"
  local matched_line=""
  local -a killed_i=() killed_t=()

  timeout "$TIMEOUT" tail -n +1 -F "$out" 2>/dev/null \
    | grep -a --line-buffered -m1 -F -- "$SELFTEST_MARK" \
    | {
        IFS= read -r matched_line
        case "$matched_line" in
          *"$SELFTEST_MARK"*) ;;
          *) exit 1 ;;
        esac

        local i
        for i in "${!PIDNAMES[@]}"; do
          case "${PIDNAMES[$i]}" in
            sub*)
              pf_now_ms
              kill -TERM "${PIDS[$i]}" 2>/dev/null
              killed_i+=("$i")
              killed_t+=("$PF_NOW_MS")
              ;;
          esac
        done

        local j rc=0
        for j in "${!killed_i[@]}"; do
          i="${killed_i[$j]}"
          pf_confirm_exit "${PIDS[$i]}" "${killed_t[$j]}" \
            "  selftest: SIGTERM sent to ${PIDNAMES[$i]} (pid ${PIDS[$i]}) at the RMP's first price publish" \
            || rc=2
        done
        exit "$rc"
      }
  local killed="${PIPESTATUS[2]}"

  case "$killed" in
    0|2) ;;
    *) echo "  selftest: '$SELFTEST_MARK' never appeared in rmp.out; no kills performed" \
         >> "$WORKDIR/summary.txt" ;;
  esac
  return 0
}
# inject_stale_watcher -- publishes one deliberately stale cost reply.
#
# Blocks on rmp.out the same way degrade_watcher blocks on the subproblem's
# stdout, then reads the correlation quadruple out of the TARGET SUBPROBLEM's
# own stdout. That is the authoritative source: the subproblem prints the exact
# four ids it parrots back to the RMP, whereas the directory names do not map to
# service ids at all (sub1's service id is 10058, not 10038).
#
# The iterCount is the only thing deliberately wrong, so the reply is correlated
# to a real request and can only be rejected by the iteration check -- or, if
# the RMP has since armed a different block, by the id check. Either rejection
# emits transport.stale_reply, which is what is asserted.
inject_stale_watcher() {
  local out="$WORKDIR/rmp.out"
  local targetOut="$WORKDIR/$INJECT_TARGET.out"

  timeout "$TIMEOUT" tail -n +1 -F "$out" 2>/dev/null \
    | grep -aqm1 -F -- "$INJECT_MARK"
  if [ "${PIPESTATUS[1]}" != 0 ]; then
    echo "  inject-stale: '$INJECT_MARK' never appeared in rmp.out; nothing injected" \
      >> "$WORKDIR/summary.txt"
    return 0
  fi

  local waited=0 rmpId="" rmpSvcId="" subId="" subSvcId=""
  while [ "$waited" -lt 300 ]; do
    # ONE mark carries the whole correlation quadruple, so one sed reads all
    # four ids from the same line and they cannot come from four different
    # replies. Deliberately UNANCHORED: at Debug_Output 1 the surrounding debug
    # prints leave unterminated lines, so the mark is not guaranteed column 0.
    read -r rmpId rmpSvcId subId subSvcId <<< "$(sed -n \
      "s/.*${PF_MARK_SUBPROB_PUBLISH_BEGIN}\([0-9][0-9]*\) rmp_service=\([0-9][0-9]*\) subprob_module=\([0-9][0-9]*\) subprob_service=\([0-9][0-9]*\) iter=.*/\1 \2 \3 \4/p" \
      "$targetOut" 2>/dev/null | head -1)"
    if [ -n "$rmpId" ] && [ -n "$rmpSvcId" ] && [ -n "$subId" ] && [ -n "$subSvcId" ]; then
      break
    fi
    sleep 0.1
    waited=$((waited + 1))
  done

  if [ -z "$rmpId" ] || [ -z "$rmpSvcId" ] || [ -z "$subId" ] || [ -z "$subSvcId" ]; then
    echo "  inject-stale: $INJECT_TARGET never printed a full correlation block; nothing injected" \
      >> "$WORKDIR/summary.txt"
    return 0
  fi

  # cwd is a staged service directory so the tool resolves pf_Domain_Id.ini and
  # therefore always lands on this run's own domain.
  ( cd "$WORKDIR/rmp" && exec timeout "$INJECT_HARD_TIMEOUT" "$INJECT_TOOL" \
      --rmp-id "$rmpId" \
      --rmp-service-id "$rmpSvcId" \
      --subprob-id "$subId" \
      --subprob-service-id "$subSvcId" \
      --iter-count "$INJECT_ITER" \
      "${PF_ADDRESS_ARGS[@]+"${PF_ADDRESS_ARGS[@]}"}" \
      -DCPSInfoRepo "$INFOREPO_HOST:$INFOREPO_PORT" ) \
    > "$WORKDIR/inject_stale.out" 2> "$WORKDIR/inject_stale.err"
  local rc=$?

  # This line says what happened: a line reading "published ..." whatever the
  # tool's exit would narrate a run that injected nothing as a successful
  # injection, with a trailing "(exit 1)" its only clue. On failure quote the
  # tool's OWN structured code rather than guessing at the cause.
  if [ "$rc" = 0 ]; then
    echo "  inject-stale: tool exit=$rc; published rmpId=$rmpId rmpServiceId=$rmpSvcId subprobId=$subId subprobServiceId=$subSvcId iterCount=$INJECT_ITER" \
      >> "$WORKDIR/summary.txt"
    # The PUBLISHED quadruple and iteration, for the
    # asserter -- it must find the RMP's rejection of THIS sample, never the
    # tool's own line.
    printf 'rmpId=%s rmpServiceId=%s subprobId=%s subprobServiceId=%s iterCount=%s\n' \
      "$rmpId" "$rmpSvcId" "$subId" "$subSvcId" "$INJECT_ITER" > "$WORKDIR/injected_stale"
  else
    local code
    code=$(/usr/bin/grep -ao '"code":"[^"]*"' "$WORKDIR/inject_stale.err" 2>/dev/null \
             | head -1 | sed -e 's/^"code":"//' -e 's/"$//')
    [ -n "$code" ] || code="no code reported; see inject_stale.err"
    echo "  inject-stale: tool exit=$rc; nothing injected ($code)" \
      >> "$WORKDIR/summary.txt"
  fi
  return 0
}

# feed <name> -- write one newline into a service's stdin.
feed() {
  local name="$1" i
  for i in "${!PIDNAMES[@]}"; do
    if [ "${PIDNAMES[$i]}" = "$name" ]; then
      printf '\n' >&"${FIFO_FDS[$i]}" 2>/dev/null
      return 0
    fi
  done
}

#--------------------------------------------------------------------------
# Launch the constellation
#--------------------------------------------------------------------------
echo "--- launch ---" | tee -a "$WORKDIR/summary.txt"
: > "$WORKDIR/pids"
RUN_START=$(date +%s)

( cd "$WORKDIR" && exec stdbuf -oL -eL DCPSInfoRepo \
    -ORBListenEndpoints "iiop://$INFOREPO_HOST:$INFOREPO_PORT" -o repo.ior ) \
  > "$WORKDIR/inforepo.out" 2> "$WORKDIR/inforepo.err" &
INFOREPO_PID=$!
echo "inforepo $INFOREPO_PID" >> "$WORKDIR/pids"
echo "  launched DCPSInfoRepo pid=$INFOREPO_PID on $INFOREPO_HOST:$INFOREPO_PORT" \
  | tee -a "$WORKDIR/summary.txt"

waited=0
while [ ! -s "$WORKDIR/repo.ior" ] && [ "$waited" -lt 150 ]; do
  kill -0 "$INFOREPO_PID" 2>/dev/null || fail "DCPSInfoRepo exited during startup"
  sleep 0.1
  waited=$((waited + 1))
done
[ -s "$WORKDIR/repo.ior" ] || fail "repo.ior did not appear within 15s"
echo "  repo.ior present" | tee -a "$WORKDIR/summary.txt"

# run_scenario.sh keeps its own stateful machinery (lib.sh says why), so it
# sources lib.sh for the pure helpers only -- here, for the one spelling of
# the registration acknowledgement.
. "$REPO_ROOT/tests/e2e/lib.sh"
REGISTER_MARK="$PF_LIB_REGISTER_ACK_MARK"

# --advertise -- the run's transport file (lib.sh is sourced only here,
# and the InfoRepo above takes none), and the arguments every service, app and
# tool line below takes before its -DCPSInfoRepo.
if [ -n "$ADVERTISE" ]; then
  while IFS= read -r arg; do PF_ADDRESS_ARGS+=("$arg"); done \
    < <(pf_lib_address_args "$WORKDIR" "$ADVERTISE")
  [ "${#PF_ADDRESS_ARGS[@]}" -gt 0 ] || fail "could not write $WORKDIR/pf_transport.ini"
  echo "  advertise: $ADVERTISE ($WORKDIR/pf_transport.ini)" | tee -a "$WORKDIR/summary.txt"
fi

# 1. Register service.
if ! is_omitted reg; then
  launch reg
  wait_for "$WORKDIR/reg.out" "$(banner_for reg)" 30 "reg startup banner" \
    || fail "reg did not start"
  # App_Register_Service.cpp does not read stdin, so this newline is not read;
  # the runner feeds every service the same way.
  feed reg
  sleep 1
fi

# 2. Registrants, gated on the register service actually recording each one.
#    The startup banner prints before any DDS setup, so it proves only that the
#    process started; the cumulative REGISTER count in reg.out proves the
#    service is discoverable by the app.
expected_registrations=0
for name in "${REGISTRANTS[@]}"; do
  is_omitted "$name" && { echo "  SKIPPED (--omit): $name" | tee -a "$WORKDIR/summary.txt"; continue; }
  launch "$name"
  wait_for "$WORKDIR/$name.out" "$(banner_for "$name")" 30 "$name startup banner" \
    || fail "$name did not start"
  expected_registrations=$((expected_registrations + 1))
  wait_for_count "$WORKDIR/reg.out" "$REGISTER_MARK" "$expected_registrations" 60 \
    "$name registration in reg.out" \
    || fail "$name never registered with the register service"
  echo "  $name registered (${expected_registrations} total)" | tee -a "$WORKDIR/summary.txt"
done

# 2b. Fault injection, armed before the app triggers the solve so the very
#     first cost reply from the target is caught.
if [ -n "$DEGRADE" ]; then
  if [ -z "$DEGRADE_PID" ]; then
    fail "--degrade $DEGRADE was requested but that service was never launched"
  fi
  if [ "$DEGRADE_WHEN" = "liar" ]; then
    # Nothing is killed and nothing is armed -- the target's
    # own line carries the fault, and the reply limit is what ends the wait.
    echo "  degrade: $DEGRADE lies (mode liar): PF_CHAOS=$CHAOS_SPEC on its line, nothing killed, nothing armed" \
      | tee -a "$WORKDIR/summary.txt"
  elif [ "$DEGRADE_WHEN" = "pre-solve" ]; then
    # Deterministic: the target is already registered, so the RMP still maps a
    # block to it and still expects it to answer, but it is gone before the
    # first price message is published. No race, nothing to time -- and
    # the word "gone" is load-bearing: this runs on the main shell's
    # own thread of control, so the app is not launched until the pid has been
    # confirmed to have left. A SIGTERM that has only been SENT leaves a target
    # that can still answer the first rounds.
    PF_KILL_ECHO=1
    pf_kill_and_confirm "$DEGRADE_PID" \
      "  degrade: SIGTERM sent to $DEGRADE (pid $DEGRADE_PID) before the solve; it will answer nothing" \
      || fail "target did not exit: $DEGRADE (pid $DEGRADE_PID) survived SIGTERM and SIGKILL"
    PF_KILL_ECHO=0
  else
    degrade_watcher "$DEGRADE" "$DEGRADE_PID" &
    DEGRADE_WATCHER_PID=$!
    echo "  degrade watcher armed on $DEGRADE (pid $DEGRADE_PID), watcher pid=$DEGRADE_WATCHER_PID" \
      | tee -a "$WORKDIR/summary.txt"
  fi
fi

# 2b-i. Gate self-test, armed in the same window and for the same reason: the
#       kill has to land on the RMP's very first price publish.
if [ "$SELFTEST_NODIST" = 1 ]; then
  selftest_nodist_watcher &
  SELFTEST_WATCHER_PID=$!
  echo "  selftest watcher armed, watcher pid=$SELFTEST_WATCHER_PID" \
    | tee -a "$WORKDIR/summary.txt"
fi

# 2c. Stale-reply injection, armed before the solve starts for the same reason.
if [ "$INJECT_STALE" = 1 ]; then
  inject_stale_watcher &
  INJECT_WATCHER_PID=$!
  echo "  inject-stale watcher armed, watcher pid=$INJECT_WATCHER_PID" \
    | tee -a "$WORKDIR/summary.txt"
fi

# 3. App last: it requests services from reg, then publishes the overall
#    problem automatically (App.cpp, ACE_TMAIN()). No operator input triggers
#    the solve.
if ! is_omitted app; then
  launch app

  # The generalized submission path prints its own banner
  # ("*  PlasticFog App -- submission  *"), and in this mode the app is
  # EXPECTED to die within a second or two of printing it -- so waiting on a
  # banner would be racing a process that is doing exactly what the check wants.
  # The wait below is on the process itself, which cannot race.
  if [ "$UNAVAILABLE" != 1 ]; then
    wait_for "$WORKDIR/app.out" "$(banner_for app)" 30 "app startup banner" \
      || fail "app did not start"
  fi

  if [ "$UNAVAILABLE" = 1 ]; then
    # Nothing solves here. What is being measured is that the app DIES, quickly,
    # with the right exit code -- so the wait is on the process, not on a marker.
    echo "  app launched on the generalized path; awaiting a fast fail (<= ${UNAVAILABLE_EXIT_TIMEOUT}s)" \
      | tee -a "$WORKDIR/summary.txt"

    UNAVAILABLE_WAIT_START=$(date +%s)
    waited=0
    app_exited=0
    while [ "$waited" -lt $((UNAVAILABLE_EXIT_TIMEOUT * 10)) ]; do
      if ! kill -0 "$APP_PID" 2>/dev/null; then
        app_exited=1
        break
      fi
      sleep 0.1
      waited=$((waited + 1))
    done

    if [ "$app_exited" = 1 ]; then
      # `wait` on an already-reaped pid returns 127, so reap it here, once, and
      # record the real status.
      wait "$APP_PID" 2>/dev/null
      APP_EXIT_CODE=$?
    else
      APP_EXIT_CODE="timeout"
    fi

    UNAVAILABLE_ELAPSED=$(( $(date +%s) - UNAVAILABLE_WAIT_START ))
    printf '%s\n' "$APP_EXIT_CODE" > "$WORKDIR/app_exit_code"
    printf '%s\n' "$UNAVAILABLE_EXPECTED_EXIT" > "$WORKDIR/app_exit_expected"
    printf '%s\n' "$UNAVAILABLE_ELAPSED" > "$WORKDIR/app_exit_seconds"
    printf '%s\n' "$UNAVAILABLE_EXIT_TIMEOUT" > "$WORKDIR/app_exit_budget"
    echo "  app exited with '$APP_EXIT_CODE' after ${UNAVAILABLE_ELAPSED}s (expected $UNAVAILABLE_EXPECTED_EXIT)" \
      | tee -a "$WORKDIR/summary.txt"
  else
    wait_for "$WORKDIR/app.out" "$PF_MARK_APP_SERVICES_RETRIEVED" 60 "app service-discovery reply" \
      || fail "app never received a UTILIZE reply from the register service"
    echo "  app received its service list" | tee -a "$WORKDIR/summary.txt"
  fi
fi

#--------------------------------------------------------------------------
# Wait for the solve
#--------------------------------------------------------------------------
# The services-unavailable mode has already produced its whole result: the app
# dies before any problem is submitted, so there is no solve to wait for and
# waiting for one would just burn the solve timeout proving that.
if [ "$UNAVAILABLE" = 1 ]; then
  RUN_END=$(date +%s)
  ELAPSED=$((RUN_END - RUN_START))
  echo "wall clock    : ${ELAPSED}s" | tee -a "$WORKDIR/summary.txt"
  teardown

  echo "--- asserting ---" | tee -a "$WORKDIR/summary.txt"
  "$REPO_ROOT/tests/e2e/assert_scenario.sh" "$WORKDIR" "$SCENARIO" "$ASSERT_MODE" 2>&1 \
    | tee -a "$WORKDIR/summary.txt"
  rc="${PIPESTATUS[0]}"

  if [ "$rc" != 0 ]; then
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
fi

echo "--- solving (timeout ${TIMEOUT}s) ---" | tee -a "$WORKDIR/summary.txt"
DONE_MARK='============== DECOMP Solution Info [END  ]:'
ALT_MARK='Alps0261I '

waited=0
solved=0
while [ "$waited" -lt $((TIMEOUT * 10)) ]; do
  if grep -aqF -- "$DONE_MARK" "$WORKDIR/rmp.out" 2>/dev/null \
     || grep -aqF -- "$ALT_MARK" "$WORKDIR/rmp.out" 2>/dev/null; then
    solved=1
    break
  fi
  # If the RMP itself has died there is nothing left to wait for.
  if [ -n "$RMP_PID" ] && ! kill -0 "$RMP_PID" 2>/dev/null; then
    echo "  rmp exited before producing a solution block" | tee -a "$WORKDIR/summary.txt"
    break
  fi
  # A watcher that could not get rid of its target stops the run here rather
  # than at the end of it: whatever this solve is doing, it is not being done
  # against the constellation the fault injection described.
  if [ -e "$WORKDIR/kill_unconfirmed" ]; then
    fail "target did not exit:$(tr '\n' ';' < "$WORKDIR/kill_unconfirmed")"
  fi
  sleep 0.1
  waited=$((waited + 1))
done

RUN_END=$(date +%s)
ELAPSED=$((RUN_END - RUN_START))
echo "wall clock    : ${ELAPSED}s" | tee -a "$WORKDIR/summary.txt"

[ "$solved" = 1 ] || fail "no DECOMP solution block in rmp.out within ${TIMEOUT}s"
echo "  solve completed in ${ELAPSED}s" | tee -a "$WORKDIR/summary.txt"

# Let the RMP finish flushing the solution block before we tear it down.
#
# Widening this window does NOT help --inject-stale, and that is measured rather
# than assumed: the RMP process exits on its own once the solve is written, so
# its SUBPROB_SOLUTION reader is gone about a second and a half after the first
# block is priced no matter what this script sleeps for. See the --inject-stale
# note in tests/e2e/README.md.
sleep 2

# Do not tear down with the injector still in flight: the sample it is about to
# publish is the thing being asserted.
if [ -n "$INJECT_WATCHER_PID" ]; then
  { wait "$INJECT_WATCHER_PID"; } 2>/dev/null
  INJECT_WATCHER_PID=""
fi

teardown

# The last word on the injection, after the watchers have been retired and
# their confirmations are final. A target that never left is still answering
# while the run is being asserted, so there is nothing here to assert: the
# degraded profile's consequence checks would be reading a healthy solve.
if [ -e "$WORKDIR/kill_unconfirmed" ]; then
  fail "target did not exit:$(tr '\n' ';' < "$WORKDIR/kill_unconfirmed")"
fi

# The kill lines are written into summary.txt by a background watcher and have
# never reached stdout. A passing run removes its workdir, so without this echo
# the only record of what the injection actually did -- which signal ended the
# target, and after how long -- is removed with it, and a lane that runs under
# ctest can never be asked how its faults landed. Echoed, not tee'd: they are
# already in the file.
if [ -n "$DEGRADE" ] || [ "$SELFTEST_NODIST" = 1 ]; then
  grep -aE 'SIGTERM sent|no kill performed|no kills performed|target did not exit' \
    "$WORKDIR/summary.txt" 2>/dev/null
fi

#--------------------------------------------------------------------------
# Assert
#--------------------------------------------------------------------------
echo "--- asserting ---" | tee -a "$WORKDIR/summary.txt"
"$REPO_ROOT/tests/e2e/assert_scenario.sh" "$WORKDIR" "$SCENARIO" "$ASSERT_MODE" 2>&1 \
  | tee -a "$WORKDIR/summary.txt"
rc="${PIPESTATUS[0]}"

if [ "$rc" != 0 ]; then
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
