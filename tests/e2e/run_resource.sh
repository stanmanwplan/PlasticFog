#!/usr/bin/env bash
#
# run_resource.sh -- the RESOURCE-DIRECTED (Benders) lane, scenario pf004b.
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# WHY THIS IS ITS OWN HARNESS AND NOT A FLAG ON run_nested.sh.
#
# The deciding fact is that these two
# scripts do not share a topology, a paradigm, or an assertion set:
#
#   * run_nested.sh runs NINE processes over TWO RMP services with a mid in
#     the middle, and already carries three lanes inside itself (the plain
#     nested lane, two control-plane variants, and the spot-update lane). Its
#     staging exists to create rmp2 and give it the mid's id.
#   * pf004b is FLAT -- one RMP service, two subproblem services, no mid, no
#     rmp2 -- and its assertions are about CUTS, an epigraph variable and a
#     paradigm provenance field, none of which exist on the price path.
#
# Folding the resource paradigm into the nested price harness would give one
# script both paradigms and four topologies. This mirrors the judgement
# run_generalized.sh already records about run_scenario.sh: a different shape
# gets its own harness, and the PURE helpers are shared through lib.sh.
#
#     app --> ovr --> cell (RMP service 1038, resource master)
#                       |                    |
#                       v                    v
#              robot_a (Sub 10058)   robot_b (Sub 10048)
#
# THE ORACLE IS INDEPENDENT. 40.0, from tests/fixtures/pf004b/Pf_004b_mono.zpl
# -- the hand-flattened monolith, CLI-compiled with the vendored Zimpl and
# solved with the vendored SYMPHONY binary (Solution Cost 40.0000000000),
# cross-checked with the vendored cbc (Objective value 40.00000000). A
# standalone loop reached the same 40 against a hand enumeration, which is a
# CROSS-CHECK on the oracle rather than the oracle itself.
#
# WHY THE CUT ASSERTIONS ARE THE POINT. A Benders master that received NO cuts
# at all would solve its own unconstrained relaxation -- every slot at zero,
# pf_theta at its lower bound -- and report the result as optimal. So a plain
# objective check is not evidence that the decomposition ran. This lane asserts
# that at least one FEASIBILITY cut and at least one OPTIMALITY cut were
# installed, because the two families answer different questions: without a
# feasibility cut the master would stop at the all-zero allocation with an
# objective of 0, and without an optimality cut pf_theta would never leave zero
# and the recourse would be free.
#
# THE SPOT-UPDATE LANE pf004b-upd.
#
# run_nested.sh --update-lane (V2) updates a PRICE topology; this arm updates a
# RESOURCE one, whose republish set must not come back EMPTY
# (pf_RepublishSet_Tests). It runs
# `pf_App --update` against THIS constellation, in run_nested.sh's order: solve
# the base document, apply a pf.problem_update.v1 built in the workdir that
# changes ONE coefficient of robot A's model (5 * xa2 -> 6 * xa2, so the optimum
# moves 40 -> 42), then submit the committed definition to the SAME services.
# Its oracle is the TWIN: tests/e2e/run_document.sh on the committed definition
# alone, on a constellation of its own, after this one is torn down. The
# verdict is tests/e2e/assert_resource_update.sh's.
#
# Usage:
#   tests/e2e/run_resource.sh                            # domain 250, port 12350
#   tests/e2e/run_resource.sh --degrade robot_b          # the Abort lane
#   tests/e2e/run_resource.sh --update-lane              # the spot-update lane
#   tests/e2e/run_resource.sh --keep
#   tests/e2e/run_resource.sh --restart-register         # the Register restarted
#   tests/e2e/run_resource.sh --restart-service robot_a  # robot A restarted
#   tests/e2e/run_resource.sh --between-campaigns CMD    # CMD between two campaigns
#   tests/e2e/run_resource.sh --extra-submissions N      # a burst while the root holds campaign 2
#
# Exit status: 0 PASS, 1 FAIL, 2 usage error.

# Deliberately no `set -e`: every failure path must reach the teardown trap.
set -uo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
. "$REPO_ROOT/tests/e2e/lib.sh"

BUILD_DIR="${PF_BUILD_DIR:-$REPO_ROOT/build}"
FIXTURE_DIR="$REPO_ROOT/tests/fixtures/pf004b"
PROBLEM_DEF="Pf_004b.problem.json"
SCENARIO="pf004b"

DOMAIN=250
INFOREPO_PORT=12350
TIMEOUT=300
WORKDIR=""
KEEP=0

# The DEGRADE lane. One robot is killed BEFORE the first round, so the master
# never receives its cut. Under the resource failure rule that is an Abort --
# Substitute is invalid for a resource child, because there is no surrogate for
# a cut -- and the run must fail loudly rather than converge to a number.
DEGRADE=""

# The SPOT-UPDATE lane; see the header.
UPDATE_LANE=0
# The update lane's two measurement options. Both
# are --update-lane options; unset, the lane runs without them.
UPDATE_OVR_ABSENT=0
UPDATE_CHAOS=""
# With --update-lane, the update document the
# lane applies in place of the robot A revision, and the lane's verdict is
# exec_update_verdict's (an execution change: the root named, adopted and
# carried by the committed definition). Empty: the robot A revision.
UPDATE_DOC=""

# The two RESTART lanes. Between the first campaign and a
# second campaign of the same definition on the same constellation,
# --restart-register ends the Register service by its pid and relaunches it
# with its own launch line; --restart-service ends one robot the same way
# and relaunches it. Unset, neither runs.
RESTART_REGISTER=0
RESTART_SERVICE=""

# THE BETWEEN LANE. CMD runs once, through bash -c,
# from the staged rmp/ directory (its pf_Domain_Id.ini names this
# constellation's domain), after the first campaign and before a second
# campaign of the same definition, with the constellation idle. Its exit and
# its streams are kept beside the lane's (between.out, between.err,
# between_exit_code), and the root's RSS is read before and after it. Unset,
# nothing runs between them.
BETWEEN_CAMPAIGNS=""
# THE WRAP LANE. With
# --allocation-wrap TOOL, after the first campaign and with the constellation
# idle, TOOL (tests/tools/pf_InjectAllocation) is run from the staged rmp/
# directory as --between-campaigns runs its command, publishing two
# RESOURCE_ALLOCATION samples on robot A's own routing key -- the ids read
# from the campaign's adoption lines (rmp.out, sub1.out), the coupling values
# from the staged document's cell_to_robot_a declarations -- with iterCount
# 0xffffffff then 1, the IDL's mandated wrap; then a second campaign of the
# same definition. The verdict is between_verdict's (the tool's exit 0,
# campaign 2 at the oracle) plus tests/e2e/assert_resource_wrap.sh's (what
# the leaf's watermark did with each sample). Empty = off.
ALLOCATION_WRAP=""
# THE KILLED-LEAF LANE.
# With --kill-after-first-cut robot_a|robot_b, that robot is ended by SIGKILL
# -- by its pid from this runner's own record, the UTC written first to
# kill_utc, RF-2's shape -- the moment its first cut mark (PF_CUT_SENT) is on
# its stdout, so the master's next allocation to it is awaited by a child that
# is gone; the verdict is tests/e2e/assert_resource_killed.sh's. The reply
# deadline on every launch line is DEGRADE_TIMEOUT (20 s), as the degrade
# lane's, so the lease's bound (about 2 s to unmatch) is measured against a
# deadline longer than itself. Empty = off.
KILL_AFTER_FIRST_CUT=""
# The victim's reply delay on the kill lane (PF_CHAOS=delay_price_reply_ms, the
# knob's cut site): 2 s, so the kill placed after its first cut lands inside
# its second round, and the asserter's bounds (3 s to the mark, 5 s to the end)
# are measured against a wait that is open.
KILL_DELAY_MS=2000

# THE STALE LANE. After every registration, the
# OverallProblem service -- the one service this submission QUERIES the
# Register for (the robots and the root are placed explicitly, never queried)
# -- is ended by SIGKILL (its Register row stays) and the lane waits past the
# liveness window (PF_LIVENESS_WINDOW_SECONDS from the caller's line, default
# 30) plus 3 s; the submission must then end exit 8 with the Register's
# registry.liveness_excluded naming that service and the client's
# client.services_unavailable counting it. Unset, off.
STALE_SERVICE=""

# THE BURST. After the first campaign the
# root (cell) is paused, campaign 2 is submitted and held in the root's pause
# loop at its first round boundary (the Benders round hook), and N
# further submissions of the lane's own definition -- or of FILE, with
# --extra-definition FILE (THE MIXED BURST) -- are sent, each by its own
# application (app3 .. app<N+2>, its own output files and exit code); once
# each leaf has received the N modules (at most 60 s) the root is resumed and
# every campaign is awaited in submission order: run_nested.sh's module
# burst, with the root as the held master. The verdict is
# tests/e2e/assert_resource_burst.sh's. 0 = off.
# With --extra-definition FILE, each model file FILE names is
# staged from FILE's own directory (else from the lane's own app/), and
# --extra-oracle VALUE is the objective the extra submissions must reach (the
# asserter's third argument; without it, the lane's own oracle).
EXTRA_SUBMISSIONS=0
EXTRA_DEFINITION=""
EXTRA_ORACLE=""
BURST_HOLD_SECONDS=60
# With --extra-submissions,
# --update-during-pause FILE applies FILE (pf_App --update, against the first
# campaign's snapshot) while the root holds campaign 2 -- between the pause's
# acknowledgement and the resume -- and waits for the update's own exit before
# the resume. The verdict is the update's (update_refused_verdict; the lane
# pf_e2e_pf004b_update_during_burst). Empty = off.
UPDATE_DURING_PAUSE=""
# With --extra-submissions, --stop NAME sends a stop
# (pf.problem_command.v1, verb stop) to node NAME while the root holds
# campaign 2 -- between the pause's acknowledgement and the resume, as
# --update-during-pause sends an update -- and the verdict is the stop's
# (stop_robot_verdict). Empty = off.
STOP_TARGET=""

ORACLE="40.0"
TOLERANCE="0.005"

# The registrants, in launch order. Two subproblem services, not three: the
# fixture has two robots and a third idle service would only add a peer that
# never appears in any assertion.
REGISTRANTS=(ovr rmp sub1 sub2)

# The env prefix every service is launched with, exactly as run_scenario.sh
# applies it: an `env` prefix on each child rather than an export into this
# shell, so a strict run in the same shell afterwards is unaffected.
declare -a LAUNCH_ENV=(env)

# The degraded lane's reply deadline. The DEFAULT deadline is long enough that
# a dead child would outlast the app's own --wait, and the run would report a
# results timeout (exit 3) instead of the Abort the failure rule specifies --
# measured, not assumed: the first degrade run did exactly that. 20s is the
# same value the price degrade lane uses.
DEGRADE_TIMEOUT=20

ROBOT_A_DIR="sub1"     # service id 10058
ROBOT_B_DIR="sub2"     # service id 10048

usage() {
  cat <<'EOF'
run_resource.sh -- the resource-directed (Benders) lane, scenario pf004b.

  --domain N               DDS domain id                    (default 250)
  --inforepo-port P        DCPSInfoRepo TCP port            (default 12350)
  --timeout S              Seconds to wait for the campaign (default 300)
  --workdir DIR            Staging directory
  --keep                   Retain the workdir on success
  --degrade robot_a|robot_b
                           Kill that robot before the first round and assert the
                           Abort outcome instead of the converged one.
  --update-lane            Run the SPOT-UPDATE lane pf004b-upd: solve, apply a
                           pf.problem_update.v1 that changes one coefficient of
                           robot A's model, solve the committed definition on
                           the same services, and compare it with a fresh solve
                           of that definition alone (the twin).
  --update-ovr-absent      update1 (R1), with --update-lane: end the
                           OverallProblem service by its pid after the first
                           campaign and before the update.
  --update-chaos SPEC      update1 (R2), with --update-lane: PF_CHAOS=SPEC on
                           every service's line (the fault sites it names
                           exist only in the service that owns them).
  --update-doc FILE        exec-update1 (EU-1), with --update-lane: apply FILE
                           (a pf.problem_update.v1 whose only change is under
                           /execution) in place of the robot A revision; the
                           verdict is exec_update_verdict's.
  --restart-register       reg1 (R1): after the first campaign and one heartbeat
                           interval, end the Register by its pid, relaunch it
                           with its own launch line, wait one more interval and
                           submit the same definition again.
  --restart-service robot_a|robot_b
                           reg1 (R2): after the first campaign, end that robot
                           by its pid, relaunch it with its own launch line and
                           submit the same definition again.
  --between-campaigns CMD  admit1 (A-4): after the first campaign, run CMD once
                           (bash -c, from the staged rmp/ directory; the
                           environment carries PF_BETWEEN_WORKDIR,
                           PF_BETWEEN_INFOREPO, PF_BETWEEN_DOMAIN and
                           PF_BETWEEN_ROOT_PID) with the constellation idle,
                           then submit the same definition again; the verdict
                           is CMD's exit 0 and campaign 2 at the oracle.
  --allocation-wrap TOOL   net4e (NE-3; FI-7, B-008): after the first campaign,
                           run TOOL (pf_InjectAllocation) from the staged rmp/
                           directory against robot A's own routing key with
                           iterCount 0xffffffff then 1 (the IDL's wrap), then
                           submit the same definition again; the verdict is
                           the between lane's plus assert_resource_wrap.sh's.
  --kill-after-first-cut robot_a|robot_b
                           net4e (NE-5): SIGKILL that robot by its pid the
                           moment its first cut mark is on its stdout (the UTC
                           written first), the reply deadline 20 s on every
                           line; the verdict is assert_resource_killed.sh's:
                           the master's resource wait ends by the lease, not
                           the deadline.
  --stale-service ovr       notify1b (NB-5): SIGKILL the OverallProblem service
                           after every registration, wait past the liveness
                           window, submit; the verdict is exit 8 and the two
                           liveness records.
  --extra-submissions N    admit2 (AD-1): after the first campaign, pause the
                           root, submit campaign 2 (held at the root's first
                           round boundary) and N more submissions of the
                           definition (app3 .. app<N+2>), resume the root once
                           each leaf has received them (at most 60 s), await
                           every campaign; the verdict is
                           assert_resource_burst.sh's (THE BURST).
  --extra-definition FILE  admit2 (AD-1), with --extra-submissions: the N extra
                           submissions are of FILE (THE MIXED BURST); each model
                           file FILE names is staged from FILE's own directory,
                           else from the lane's own (admit3, AT-1 b).
  --extra-oracle VALUE     admit3 (AT-1 b), with --extra-definition: the objective
                           the extra submissions must reach (default: the
                           lane's own oracle).
  --update-during-pause FILE
                           notify2b (NB-6 e), with --extra-submissions: apply
                           FILE (pf_App --update) while the root holds campaign
                           2, and resume after the update has exited. The
                           verdict is the update's (update_refused_verdict);
                           the updater's exit is a NOTE line.
  --stop NAME              admit5 (AG-3 d), with --extra-submissions: stop node
                           NAME (a robot) while the root holds campaign 2; the
                           verdict is the stop's: NAME resolved at once under
                           the cause stopped, campaign 2 halted, exit 12.
EOF
  exit 2
}

while [ $# -gt 0 ]; do
  case "$1" in
    --domain)        DOMAIN="${2:-}"; shift 2 ;;
    --inforepo-port) INFOREPO_PORT="${2:-}"; shift 2 ;;
    --timeout)       TIMEOUT="${2:-}"; shift 2 ;;
    --workdir)       WORKDIR="${2:-}"; WORKDIR_SUPPLIED=1; shift 2 ;;
    --keep)          KEEP=1; shift ;;
    --degrade)       DEGRADE="${2:-}"; shift 2 ;;
    --update-lane)   UPDATE_LANE=1; shift ;;
    --update-ovr-absent) UPDATE_OVR_ABSENT=1; shift ;;
    --update-chaos)  UPDATE_CHAOS="${2:-}"; shift 2 ;;
    --update-doc)    UPDATE_DOC="${2:-}"; shift 2 ;;
    --restart-register) RESTART_REGISTER=1; shift ;;
    --restart-service) RESTART_SERVICE="${2:-}"; shift 2 ;;
    --between-campaigns) BETWEEN_CAMPAIGNS="${2:-}"; shift 2 ;;
    --allocation-wrap) ALLOCATION_WRAP="${2:-}"; shift 2 ;;
    --kill-after-first-cut) KILL_AFTER_FIRST_CUT="${2:-}"; shift 2 ;;
    --stale-service) STALE_SERVICE="${2:-}"; shift 2 ;;
    --extra-submissions) EXTRA_SUBMISSIONS="${2:-}"; shift 2 ;;
    --extra-definition) EXTRA_DEFINITION="${2:-}"; shift 2 ;;
    --extra-oracle) EXTRA_ORACLE="${2:-}"; shift 2 ;;
    --update-during-pause) UPDATE_DURING_PAUSE="${2:-}"; shift 2 ;;
    --stop)          STOP_TARGET="${2:-}"; shift 2 ;;
    -h|--help)       usage ;;
    *) echo "run_resource.sh: unknown argument '$1'" >&2; usage ;;
  esac
done

case "$DEGRADE" in
  ""|robot_a|robot_b) ;;
  *) echo "run_resource.sh: --degrade takes robot_a or robot_b" >&2; usage ;;
esac

if [ "$UPDATE_LANE" != 1 ] && { [ "$UPDATE_OVR_ABSENT" = 1 ] || [ -n "$UPDATE_CHAOS" ]; }; then
  echo "run_resource.sh: --update-ovr-absent and --update-chaos are --update-lane options" >&2
  usage
fi

if [ -n "$UPDATE_DOC" ]; then
  [ "$UPDATE_LANE" = 1 ] || { echo "run_resource.sh: --update-doc is an --update-lane option" >&2; usage; }
  [ -s "$UPDATE_DOC" ] || { echo "run_resource.sh: --update-doc: no such document '$UPDATE_DOC'" >&2; usage; }
  UPDATE_DOC="$(cd "$(dirname "$UPDATE_DOC")" && pwd)/$(basename "$UPDATE_DOC")"
fi

if [ "$UPDATE_LANE" = 1 ] && [ -n "$DEGRADE" ]; then
  echo "run_resource.sh: --update-lane and --degrade are separate lanes" >&2
  usage
fi

case "$RESTART_SERVICE" in
  ""|robot_a|robot_b) ;;
  *) echo "run_resource.sh: --restart-service takes robot_a or robot_b" >&2; usage ;;
esac

if { [ "$RESTART_REGISTER" = 1 ] || [ -n "$RESTART_SERVICE" ]; } \
   && { [ "$UPDATE_LANE" = 1 ] || [ -n "$DEGRADE" ] || { [ "$RESTART_REGISTER" = 1 ] && [ -n "$RESTART_SERVICE" ]; }; }; then
  echo "run_resource.sh: --restart-register and --restart-service are lanes of their own" >&2
  usage
fi

if [ -n "$BETWEEN_CAMPAIGNS" ] \
   && { [ "$UPDATE_LANE" = 1 ] || [ -n "$DEGRADE" ] || [ "$RESTART_REGISTER" = 1 ] || [ -n "$RESTART_SERVICE" ]; }; then
  echo "run_resource.sh: --between-campaigns is a lane of its own" >&2
  usage
fi

case "$KILL_AFTER_FIRST_CUT" in
  ""|robot_a|robot_b) ;;
  *) echo "run_resource.sh: --kill-after-first-cut takes robot_a or robot_b" >&2; usage ;;
esac
if [ -n "$KILL_AFTER_FIRST_CUT" ] \
   && { [ "$UPDATE_LANE" = 1 ] || [ -n "$DEGRADE" ] || [ "$RESTART_REGISTER" = 1 ] || [ -n "$RESTART_SERVICE" ] || [ -n "$BETWEEN_CAMPAIGNS" ] || [ -n "$ALLOCATION_WRAP" ]; }; then
  echo "run_resource.sh: --kill-after-first-cut is a lane of its own" >&2
  usage
fi
case "$STALE_SERVICE" in
  ""|ovr) ;;
  *) echo "run_resource.sh: --stale-service takes ovr" >&2; usage ;;
esac
if [ -n "$STALE_SERVICE" ] \
   && { [ "$UPDATE_LANE" = 1 ] || [ -n "$DEGRADE" ] || [ "$RESTART_REGISTER" = 1 ] || [ -n "$RESTART_SERVICE" ] || [ -n "$BETWEEN_CAMPAIGNS" ]; }; then
  echo "run_resource.sh: --stale-service is a lane of its own" >&2
  usage
fi

if ! [[ "$EXTRA_SUBMISSIONS" =~ ^[0-9]+$ ]]; then
  echo "run_resource.sh: --extra-submissions wants a whole number, got '$EXTRA_SUBMISSIONS'" >&2
  usage
fi
if [ "$EXTRA_SUBMISSIONS" -gt 0 ] \
   && { [ "$UPDATE_LANE" = 1 ] || [ -n "$DEGRADE" ] || [ "$RESTART_REGISTER" = 1 ] || [ -n "$RESTART_SERVICE" ] || [ -n "$BETWEEN_CAMPAIGNS" ] || [ -n "$STALE_SERVICE" ]; }; then
  echo "run_resource.sh: --extra-submissions is a lane of its own" >&2
  usage
fi
if [ -n "$EXTRA_DEFINITION" ]; then
  [ "$EXTRA_SUBMISSIONS" -gt 0 ] || { echo "run_resource.sh: --extra-definition is an --extra-submissions option" >&2; usage; }
  [ -s "$EXTRA_DEFINITION" ] || { echo "run_resource.sh: --extra-definition: no such document '$EXTRA_DEFINITION'" >&2; usage; }
  EXTRA_DEFINITION="$(cd "$(dirname "$EXTRA_DEFINITION")" && pwd)/$(basename "$EXTRA_DEFINITION")"
fi
if [ -n "$EXTRA_ORACLE" ]; then
  [ -n "$EXTRA_DEFINITION" ] || { echo "run_resource.sh: --extra-oracle is an --extra-definition option" >&2; usage; }
  [[ "$EXTRA_ORACLE" =~ ^-?[0-9]+(\.[0-9]+)?$ ]] || { echo "run_resource.sh: --extra-oracle wants a number, got '$EXTRA_ORACLE'" >&2; usage; }
fi

if [ -n "$UPDATE_DURING_PAUSE" ]; then
  [ "$EXTRA_SUBMISSIONS" -gt 0 ] || { echo "run_resource.sh: --update-during-pause is an --extra-submissions option" >&2; usage; }
  [ -s "$UPDATE_DURING_PAUSE" ] || { echo "run_resource.sh: --update-during-pause: no such document '$UPDATE_DURING_PAUSE'" >&2; usage; }
  UPDATE_DURING_PAUSE="$(cd "$(dirname "$UPDATE_DURING_PAUSE")" && pwd)/$(basename "$UPDATE_DURING_PAUSE")"
fi
if [ -n "$STOP_TARGET" ]; then
  [ "$EXTRA_SUBMISSIONS" -gt 0 ] || { echo "run_resource.sh: --stop is an --extra-submissions option" >&2; usage; }
  [[ "$STOP_TARGET" =~ ^[A-Za-z0-9_]+$ ]] || { echo "run_resource.sh: --stop wants a node id, got '$STOP_TARGET'" >&2; usage; }
fi

LANE="$SCENARIO"
[ -n "$DEGRADE" ] && LANE="$SCENARIO-degrade"
[ "$UPDATE_LANE" = 1 ] && LANE="$SCENARIO-upd"
[ "$RESTART_REGISTER" = 1 ] && LANE="$SCENARIO-regrestart"
[ -n "$RESTART_SERVICE" ] && LANE="$SCENARIO-svcrestart"
[ -n "$ALLOCATION_WRAP" ] && LANE="$SCENARIO-wrap"
[ -n "$KILL_AFTER_FIRST_CUT" ] && LANE="$SCENARIO-killed"
[ -n "$BETWEEN_CAMPAIGNS" ] && LANE="$SCENARIO-between"
[ -n "$UPDATE_DOC" ] && LANE="$SCENARIO-execupd"
[ -n "$STALE_SERVICE" ] && LANE="$SCENARIO-stale"
[ "$EXTRA_SUBMISSIONS" -gt 0 ] && LANE="$SCENARIO-burst"
# The label follows the definition -- a burst
# whose extra definition stands at a LATER revision than the lane's own is the
# later burst; any other extra definition, the mixed burst.
if [ -n "$EXTRA_DEFINITION" ]; then
  LANE="$SCENARIO-burst-mixed"
  python3 -c 'import json, sys
rev = lambda path: int((json.load(open(path)).get("problem") or {}).get("revision") or 0)
sys.exit(0 if rev(sys.argv[1]) > rev(sys.argv[2]) else 1)' "$EXTRA_DEFINITION" "$FIXTURE_DIR/$PROBLEM_DEF" 2>/dev/null \
    && LANE="$SCENARIO-burst-later"
fi
[ -n "$STOP_TARGET" ] && LANE="$SCENARIO-stop-$STOP_TARGET"

if [ -z "$WORKDIR" ]; then
  WORKDIR="$REPO_ROOT/tests/e2e/.runs/$(date -u +%Y%m%dT%H%M%SZ)-$LANE"
fi
mkdir -p "$WORKDIR"

# HYG: the retention policy (lib.sh, pf_lib_prune_runs), called as this
# run's own workdir exists and is the newest. It writes to stderr only.
case "$WORKDIR" in
  "$REPO_ROOT/tests/e2e/.runs/"*) pf_lib_prune_runs "$REPO_ROOT/tests/e2e/.runs" "${PF_RUNS_KEEP:-20}" || true ;;
esac

REGISTER_MARK="$PF_LIB_REGISTER_ACK_MARK"

# Set BEFORE any launch, because the deadline that matters is the one the RMP
# service reads from its OWN environment at startup -- a variable exported after
# the services are running reaches none of them.
if [ -n "$DEGRADE" ]; then
  LAUNCH_ENV+=("PF_SUBPROB_REPLY_TIMEOUT_SECONDS=$DEGRADE_TIMEOUT")
fi
# The killed-leaf lane takes the degrade lane's deadline, for the
# same reason it takes it and one more: the bound the lease gives must be
# measured against a deadline longer than itself.
if [ -n "$KILL_AFTER_FIRST_CUT" ]; then
  LAUNCH_ENV+=("PF_SUBPROB_REPLY_TIMEOUT_SECONDS=$DEGRADE_TIMEOUT")
fi
# The knob, on the line, before any launch.
if [ -n "$UPDATE_CHAOS" ]; then
  LAUNCH_ENV+=("PF_CHAOS=$UPDATE_CHAOS")
  echo "  update-chaos: PF_CHAOS=$UPDATE_CHAOS" >> "$WORKDIR/summary.txt"
fi

PIDS=()
PIDNAMES=()
FIFO_FDS=()
APP_PID=""
INFOREPO_PID=""
APP_EXIT_CODE=""

teardown() {
  echo "--- teardown ---" | tee -a "$WORKDIR/summary.txt"
  local i pid
  for i in "${!PIDS[@]}"; do
    pid="${PIDS[$i]}"
    kill -0 "$pid" 2>/dev/null && kill -TERM "$pid" 2>/dev/null
  done
  sleep 1
  for i in "${!PIDS[@]}"; do
    pid="${PIDS[$i]}"
    kill -0 "$pid" 2>/dev/null && kill -KILL "$pid" 2>/dev/null
  done
  [ -n "$INFOREPO_PID" ] && kill -KILL "$INFOREPO_PID" 2>/dev/null
  local fd
  for fd in "${FIFO_FDS[@]}"; do
    eval "exec $fd>&-" 2>/dev/null
  done
  PIDS=()
  FIFO_FDS=()
  INFOREPO_PID=""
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
  echo "scenario      : $LANE (resource-directed submission, tests/fixtures/pf004b)"
  echo "domain        : $DOMAIN"
  echo "inforepo port : $INFOREPO_PORT"
  echo "timeout       : ${TIMEOUT}s"
  echo "workdir       : $WORKDIR"
  echo "build dir     : $BUILD_DIR"
  echo "oracle        : $ORACLE (Pf_004b_mono.zpl, vendored SYMPHONY, cross-checked with cbc)"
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

# Pf_004b.zpl is installed as Pf.zpl: the RMP service hardcodes the Zimpl output
# basename for the ROOT model, and the definition's cell_master refers to
# "Pf.zpl" by that name. The robot models keep their own names, which travel on
# the wire in each module's source-file field.
cp -f "$FIXTURE_DIR"/Robot_A.zpl "$FIXTURE_DIR"/Robot_B.zpl "$WORKDIR/app/" \
  || fail "could not stage the pf004b robot models"
cp -f "$FIXTURE_DIR/Pf_004b.zpl" "$WORKDIR/app/Pf.zpl" \
  || fail "could not install Pf_004b.zpl as app/Pf.zpl"
cp -f "$FIXTURE_DIR/$PROBLEM_DEF" "$WORKDIR/app/" || fail "could not stage $PROBLEM_DEF"

echo "  staged 6 directories; installed Pf_004b.zpl as app/Pf.zpl; domain=$DOMAIN" \
  | tee -a "$WORKDIR/summary.txt"

#--------------------------------------------------------------------------
# --update-lane: THE REVISION, built here and never tracked.
#
# ONE coefficient of ONE child's model: robot A's xa2 costs 6 instead of 5.
# Hand arithmetic (the fixture's own enumeration, re-done): robot A's recourse
# becomes 18 at (y1,y2)=(1,1) and 24 at (1,0); robot B's is unchanged, 16 and
# 21. So (y2,z2)=(1,0) costs 3+18+21 = 42, (0,1) 3+24+16 = 43, (0,0) 2+24+21 =
# 47: the optimum moves from 40 to 42 and stops being symmetric. The oracle is
# still the twin, not this comment.
#
# The update is run_nested.sh's update_c2.json in shape: a json_patch that
# replaces a file source with an inline copy, interrupt=never, against the
# revision the first submission commits (1).
#--------------------------------------------------------------------------
if [ "$UPDATE_LANE" = 1 ]; then
  python3 - "$FIXTURE_DIR/Robot_A.zpl" "$WORKDIR/revision_Robot_A.zpl" \
      "$WORKDIR/app/update_robot_a.json" <<'PY' || fail "could not build the revision"
import json, sys
text = open(sys.argv[1]).read()
old = "minimize robot_a_cost: 3 * xa1 + 5 * xa2;"
if text.count(old) != 1:
    sys.exit("the robot A objective line is not where the revision expects it")
revised = text.replace(old, "minimize robot_a_cost: 3 * xa1 + 6 * xa2;")
open(sys.argv[2], "w").write(revised)
update = {
    "schemaVersion": "pf.problem_update.v1",
    "update": {
        "id": "pf_004b_update_robot_a_xa2",
        "problemId": "pf_004b_robot_cell",
        "baseRevision": 1,
        "mode": "json_patch",
        "interrupt": "never",
        "description": "Robot A's xa2 costs 6 instead of 5: one coefficient of one "
                       "child's model (TIDY-2, B68). The optimum moves from 40 to 42.",
    },
    "payload": [
        {"op": "remove", "path": "/resources/models/robot_a_model/source/file"},
        {"op": "add", "path": "/resources/models/robot_a_model/source/inline",
         "value": revised},
    ],
}
json.dump(update, open(sys.argv[3], "w"), indent=2)
PY
  echo "  built the revision: app/update_robot_a.json (robot A: 5 * xa2 -> 6 * xa2)" \
    | tee -a "$WORKDIR/summary.txt"
fi
# --update-doc replaces the document the update step
# applies (app/update_robot_a.json, the name run_update_lane() passes).
if [ -n "$UPDATE_DOC" ]; then
  cp -f "$UPDATE_DOC" "$WORKDIR/app/update_robot_a.json" || fail "could not stage --update-doc $UPDATE_DOC"
  cp -f "$UPDATE_DOC" "$WORKDIR/app/update_doc.json"
  echo "  --update-doc: app/update_robot_a.json is $UPDATE_DOC" | tee -a "$WORKDIR/summary.txt"
fi

mkdir -p "$WORKDIR/stdin"

#--------------------------------------------------------------------------
# Launch
#--------------------------------------------------------------------------
launch() {
  local name="$1"
  shift
  local bin fifo fd
  bin="$(pf_lib_binary_for "$name")"
  # --update-lane's second app (and the burst's apps). lib.sh's table
  # names app only.
  [ -z "$bin" ] && [[ "$name" =~ ^app[0-9]+$ ]] && bin="pf_App"
  fifo="$WORKDIR/stdin/$name.fifo"

  rm -f "$fifo"
  mkfifo "$fifo" || fail "could not create fifo for $name"
  exec {fd}<>"$fifo" || fail "could not open fifo for $name"
  FIFO_FDS+=("$fd")

  # The kill lane's victim alone carries the reply delay, as an
  # env prefix on its one launch line -- a pf004b round is about 1 ms long,
  # and a kill placed after the victim's first cut must land inside a round.
  local -a launch_env=("${LAUNCH_ENV[@]}")
  if [ -n "$KILL_AFTER_FIRST_CUT" ]; then
    local victim_dir="$ROBOT_A_DIR"
    [ "$KILL_AFTER_FIRST_CUT" = "robot_b" ] && victim_dir="$ROBOT_B_DIR"
    [ "$name" = "$victim_dir" ] && launch_env+=("PF_CHAOS=delay_price_reply_ms:$KILL_DELAY_MS")
  fi

  ( cd "$WORKDIR/$name" && exec "${launch_env[@]}" stdbuf -oL -eL "./$bin" "$@" -DCPSInfoRepo "localhost:$INFOREPO_PORT" ) \
    <&"$fd" > "$WORKDIR/$name.out" 2> "$WORKDIR/$name.err" &

  local pid=$!
  PIDS+=("$pid")
  PIDNAMES+=("$name")
  [ "$name" = "app" ] && APP_PID="$pid"
  echo "$name $pid" >> "$WORKDIR/pids"
  echo "  launched $name ($bin) pid=$pid" | tee -a "$WORKDIR/summary.txt"
}

pid_of() {
  local want="$1" i
  for i in "${!PIDNAMES[@]}"; do
    if [ "${PIDNAMES[$i]}" = "$want" ]; then printf '%s' "${PIDS[$i]}"; return 0; fi
  done
  return 1
}

echo "--- launch ---" | tee -a "$WORKDIR/summary.txt"

( cd "$WORKDIR" && exec stdbuf -oL -eL DCPSInfoRepo \
    -ORBListenEndpoints "iiop://localhost:$INFOREPO_PORT" -o repo.ior ) \
  > "$WORKDIR/inforepo.out" 2> "$WORKDIR/inforepo.err" &
INFOREPO_PID=$!
echo "inforepo $INFOREPO_PID" >> "$WORKDIR/pids"

waited=0
while [ "$waited" -lt 150 ]; do
  [ -s "$WORKDIR/repo.ior" ] && break
  sleep 0.1
  waited=$((waited + 1))
done
[ -s "$WORKDIR/repo.ior" ] || fail "DCPSInfoRepo never wrote a non-empty repo.ior"

launch reg
pf_lib_wait_for "$WORKDIR/reg.out" "$(pf_lib_banner_for reg)" 30 "reg startup banner" \
  || fail "reg did not start"
sleep 1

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
# The DEGRADE injection.
#
# The robot is killed BEFORE the app submits, so it is absent from the very
# first round rather than dying part way through one. That is the sharper test
# of the failure rule: there is no partial answer to fall back on and no
# ambiguity about whether the master "nearly" had a cut.
#--------------------------------------------------------------------------
if [ -n "$DEGRADE" ]; then
  victim_dir="$ROBOT_A_DIR"
  [ "$DEGRADE" = "robot_b" ] && victim_dir="$ROBOT_B_DIR"
  victim_pid="$(pid_of "$victim_dir")" || fail "no pid for $victim_dir"
  victim_id=$(tr -d '[:space:]' < "$WORKDIR/$victim_dir/pf_Subprob_Service_Id.ini")
  printf '%s\n' "$victim_id" > "$WORKDIR/degraded_service_id"
  echo "--- degrade: killing $DEGRADE ($victim_dir, service $victim_id, pid $victim_pid) before the first round ---" \
    | tee -a "$WORKDIR/summary.txt"
  kill -KILL "$victim_pid" 2>/dev/null
  sleep 1
fi

# The stale service, ended so that its row stays, and the
# wait past the window that makes the Register leave it out.
if [ -n "$STALE_SERVICE" ]; then
  stale_dir="ovr"
  stale_pid="$(pid_of "$stale_dir")" || fail "no pid for $stale_dir"
  stale_id=$(tr -d '[:space:]' < "$WORKDIR/$stale_dir/pf_OverallProblem_Service_Id.ini")
  printf '%s\n' "$stale_id" > "$WORKDIR/stale_service_id"
  stale_wait=$(( ${PF_LIVENESS_WINDOW_SECONDS:-30} + 3 ))
  echo "--- stale: SIGKILL $STALE_SERVICE ($stale_dir, service $stale_id, pid $stale_pid); waiting ${stale_wait}s past the liveness window ---" \
    | tee -a "$WORKDIR/summary.txt"
  kill -KILL "$stale_pid" 2>/dev/null
  sleep "$stale_wait"
fi

#--------------------------------------------------------------------------
# --update-lane: the update and the second campaign, against the RUNNING
# constellation (run_nested.sh's run_update_lane(), in order).
#
# The first campaign has ENDED when this runs, so the update meets idle
# services: the root adopts at once, and a resource leaf -- which hears no end
# of a campaign that succeeded -- refuses a selective update by name and keeps
# the model it served; run_nested.sh's deferral ordering is the price path's
# claim and not this lane's. The adoption lines are copied aside BEFORE the
# second submission, because that submission carries revision-2 modules to
# every service and each prints its own `PF_UPDATE adopted` line for them:
# only a line written before it is evidence about the UPDATE.
#--------------------------------------------------------------------------
wait_for_adoption() {
  local dir="$1" sid="$2" waited=0
  while [ "$waited" -lt 600 ]; do
    /usr/bin/grep -aq "PF_UPDATE adopted service=$sid revision=2" "$WORKDIR/$dir.out" 2>/dev/null \
      && return 0
    # the leaf's named refusal ends the wait as an adoption would
    /usr/bin/grep -aqE "outcome=module_refused; reason=resource_campaign_not_ended; service_id=$sid;" \
      "$WORKDIR/$dir.err" "$WORKDIR/$dir.out" 2>/dev/null && return 0
    sleep 0.1
    waited=$((waited + 1))
  done
  return 1
}

run_update_lane() {
  local snapshot="results.json.topology.json" rc sid d
  [ -s "$WORKDIR/app/$snapshot" ] \
    || fail "the first campaign wrote no topology snapshot at app/$snapshot"

  # The selected OverallProblem service ended by its pid.
  if [ "$UPDATE_OVR_ABSENT" = 1 ]; then
    local ovr_pid
    ovr_pid="$(pid_of ovr)" || fail "no pid for ovr"
    kill "$ovr_pid" 2>/dev/null
    wait "$ovr_pid" 2>/dev/null
    echo "  update-ovr-absent: ovr (pid $ovr_pid) ended before the update" | tee -a "$WORKDIR/summary.txt"
  fi

  echo "--- update (pf_App --update, against app/$snapshot) ---" | tee -a "$WORKDIR/summary.txt"
  ( cd "$WORKDIR/app" && exec stdbuf -oL -eL ./pf_App \
      --update update_robot_a.json \
      --against "$snapshot" \
      --source-root "$WORKDIR/app" \
      --out results_upd \
      -DCPSInfoRepo "localhost:$INFOREPO_PORT" ) \
    > "$WORKDIR/upd.out" 2> "$WORKDIR/upd.err"
  rc=$?
  printf '%s\n' "$rc" > "$WORKDIR/upd_exit_code"
  echo "  update: exit $rc" | tee -a "$WORKDIR/summary.txt"

  # Bounded, and not a verdict: the assert reads what arrived.
  if [ "$rc" = 0 ]; then
    for d in rmp sub1; do
      # A republish set that names no
      # leaf gives robot A nothing to adopt, so no adoption is waited for.
      if [ "$d" = sub1 ] && ! /usr/bin/grep -aq '^PF_REPUBLISH .*role=subprob_module' "$WORKDIR/upd.out"; then
        echo "  sub1: the republish set names no leaf; no adoption is waited for" | tee -a "$WORKDIR/summary.txt"
        continue
      fi
      case "$d" in
        rmp) sid=$(tr -d '[:space:]' < "$WORKDIR/rmp/pf_Rmp_Service_Id.ini") ;;
        *)   sid=$(tr -d '[:space:]' < "$WORKDIR/$d/pf_Subprob_Service_Id.ini") ;;
      esac
      wait_for_adoption "$d" "$sid" \
        || echo "  $d (service $sid) printed neither an adoption of revision 2 nor a refusal within 60s" \
             | tee -a "$WORKDIR/summary.txt"
    done
  fi
  for d in rmp sub1 sub2; do
    /usr/bin/grep -a "PF_UPDATE adopted" "$WORKDIR/$d.out" > "$WORKDIR/adopt_before_submit_$d.txt" 2>/dev/null
  done

  # The second campaign: the committed definition, submitted to the SAME
  # services from app2/ (so its results.json cannot overwrite the first's).
  [ -s "$WORKDIR/app/results_upd.problem.json" ] || {
    echo "  the update wrote no committed definition; no second campaign" | tee -a "$WORKDIR/summary.txt"
    return 0
  }
  rm -rf "${WORKDIR:?}/app2"
  cp -a "$REPO_ROOT/app" "$WORKDIR/app2" || fail "could not stage app2"
  pf_lib_install_binary "$BUILD_DIR/pf_App" "$WORKDIR/app2" || fail "$PF_LIB_INSTALL_ERROR"
  printf '%s\n' "$DOMAIN" > "$WORKDIR/app2/pf_Domain_Id.ini"
  rm -f "$WORKDIR"/app2/*.zpl
  cp -f "$WORKDIR/app/Pf.zpl" "$WORKDIR/app/Robot_A.zpl" "$WORKDIR/app/Robot_B.zpl" \
        "$WORKDIR/app/results_upd.problem.json" "$WORKDIR/app2/" \
    || fail "could not stage the committed definition into app2"

  echo "--- second campaign (the committed definition, same constellation) ---" \
    | tee -a "$WORKDIR/summary.txt"
  launch app2 \
    --problem "$WORKDIR/app2/results_upd.problem.json" \
    --source-root "$WORKDIR/app2" \
    --wait "$TIMEOUT" \
    --out results.json
  local app2_pid waited=0 app2_exit="timeout"
  app2_pid="$(pid_of app2)"
  while [ "$waited" -lt $((TIMEOUT * 10)) ]; do
    if ! kill -0 "$app2_pid" 2>/dev/null; then
      wait "$app2_pid" 2>/dev/null
      app2_exit=$?
      break
    fi
    sleep 0.1
    waited=$((waited + 1))
  done
  printf '%s\n' "$app2_exit" > "$WORKDIR/app2_exit_code"
  echo "  second app exited with '$app2_exit'" | tee -a "$WORKDIR/summary.txt"
  sleep 2
}

#--------------------------------------------------------------------------
# THE RESTART LANES (--restart-register, --restart-service).
#
# Run after the first campaign, against the RUNNING constellation. The wait is
# pf_Heartbeat.cpp's interval (PF_HEARTBEAT_SECONDS, default 10) plus 2 s: any
# window that long holds a heartbeat of every live registrant, so each one's
# last sample to the Register is a heartbeat and no longer its ADD -- the
# state under test. The ended process's streams are kept beside the new
# ones as <name>.life1.out / <name>.life1.err.
#--------------------------------------------------------------------------
restart_interval() {
  local s="${PF_HEARTBEAT_SECONDS:-10}"
  case "$s" in ''|*[!0-9]*) s=10 ;; esac
  printf '%s' "$s"
}

# The registry's rows, read from the Register's own database file.
restart_registry_rows() {
  python3 - "$WORKDIR/reg/pf_ServicesRepo.db" <<'PY'
import sqlite3, sys
try:
    db = sqlite3.connect("file:%s?mode=ro" % sys.argv[1], uri=True)
    rows = db.execute("SELECT ID, TYPE, HOST, ENDPOINT, STATUS FROM PF_SERVICES_V2 ORDER BY ID").fetchall()
except Exception as error:
    print("rows=unreadable (%s)" % error)
    sys.exit(0)
print("rows=%d ids=%s" % (len(rows), ",".join(str(r[0]) for r in rows) or "-"))
for r in rows:
    print("row id=%s type=%s host=%s endpoint=%s status=%s" % r)
PY
}

# The four registrants' ids, from their own ini files: "<dir>=<id>" per line.
restart_registrant_ids() {
  local d f
  for d in "${REGISTRANTS[@]}"; do
    case "$d" in
      ovr) f="pf_OverallProblem_Service_Id.ini" ;;
      rmp) f="pf_Rmp_Service_Id.ini" ;;
      *)   f="pf_Subprob_Service_Id.ini" ;;
    esac
    printf '%s=%s\n' "$d" "$(tr -d '[:space:]' < "$WORKDIR/$d/$f")"
  done
}

# End one service by its pid (kill, then wait), keep its streams, relaunch it
# with its own launch line, and leave the new pid where pid_of finds it.
restart_by_pid() {
  local name="$1" old_pid rc i
  old_pid="$(pid_of "$name")" || fail "no pid for $name"
  kill "$old_pid" 2>/dev/null
  wait "$old_pid" 2>/dev/null
  rc=$?
  echo "  $name (pid $old_pid) ended by its pid: exit $rc" | tee -a "$WORKDIR/summary.txt"
  mv -f "$WORKDIR/$name.out" "$WORKDIR/$name.life1.out" 2>/dev/null
  mv -f "$WORKDIR/$name.err" "$WORKDIR/$name.life1.err" 2>/dev/null
  for i in "${!PIDNAMES[@]}"; do
    if [ "${PIDNAMES[$i]}" = "$name" ] && [ "${PIDS[$i]}" = "$old_pid" ]; then
      unset 'PIDS[i]' 'PIDNAMES[i]'
    fi
  done
  launch "$name"
  pf_lib_wait_for "$WORKDIR/$name.out" "$(pf_lib_banner_for "$name")" 30 "$name startup banner" \
    || fail "$name did not restart"
}

run_restart_lane() {
  local interval rid dir before after waited line
  interval="$(restart_interval)"
  echo "--- restart lane: one heartbeat interval (${interval}s + 2s, pf_Heartbeat.cpp) ---" \
    | tee -a "$WORKDIR/summary.txt"
  sleep $((interval + 2))
  echo "  reg before the restart: $(pf_lib_count_matches "$WORKDIR/reg.out" "$REGISTER_MARK") acknowledged rows (a row's status=active is the Register's own record of that service's first heartbeat)" \
    | tee -a "$WORKDIR/summary.txt"
  restart_registrant_ids > "$WORKDIR/registrant_ids.txt"
  restart_registry_rows | sed 's/^/  registry before: /' | tee -a "$WORKDIR/summary.txt"

  if [ "$RESTART_REGISTER" = 1 ]; then
    echo "--- restart-register: the Register ended by its pid and relaunched ---" | tee -a "$WORKDIR/summary.txt"
    restart_by_pid reg
    echo "  waiting rediscovery plus one heartbeat interval (${interval}s + 2s)" | tee -a "$WORKDIR/summary.txt"
    sleep $((interval + 2))
    restart_registry_rows | sed 's/^/  registry after: /' | tee -a "$WORKDIR/registry_after.txt" \
      | tee -a "$WORKDIR/summary.txt"
  else
    dir="$ROBOT_A_DIR"
    [ "$RESTART_SERVICE" = robot_b ] && dir="$ROBOT_B_DIR"
    rid=$(tr -d '[:space:]' < "$WORKDIR/$dir/pf_Subprob_Service_Id.ini")
    printf '%s\n' "$rid" > "$WORKDIR/restarted_service_id"
    before=$(pf_lib_count_matches "$WORKDIR/reg.out" "$REGISTER_MARK service_id=$rid ")
    echo "--- restart-service: $RESTART_SERVICE ($dir, service $rid) ended by its pid and relaunched ---" \
      | tee -a "$WORKDIR/summary.txt"
    restart_by_pid "$dir"
    waited=0
    after="$before"
    while [ "$waited" -lt 200 ]; do
      after=$(pf_lib_count_matches "$WORKDIR/reg.out" "$REGISTER_MARK service_id=$rid ")
      [ "$after" -gt "$before" ] && break
      sleep 0.1
      waited=$((waited + 1))
    done
    if [ "$after" -gt "$before" ]; then
      echo "  re-ADD of $rid acknowledged ($before -> $after acknowledgements)" | tee -a "$WORKDIR/summary.txt"
    else
      echo "  re-ADD of $rid NOT acknowledged within 20s ($before acknowledgements)" | tee -a "$WORKDIR/summary.txt"
    fi
    restart_registry_rows | sed 's/^/  registry after: /' | tee -a "$WORKDIR/registry_after.txt" \
      | tee -a "$WORKDIR/summary.txt"
  fi

  echo "  the Register's registration lines since the restart:" | tee -a "$WORKDIR/summary.txt"
  /usr/bin/grep -a -h -E "PF_REGISTRY_ACK|row_recreated|reannounce|not registered|already exists" \
      "$WORKDIR/reg.out" "$WORKDIR/reg.err" 2>/dev/null | cut -c1-400 | sed 's/^/    /' \
    | tee -a "$WORKDIR/summary.txt"
  for line in $(cut -d= -f1 "$WORKDIR/registrant_ids.txt"); do
    /usr/bin/grep -a -h -E "reannounce" "$WORKDIR/$line.out" "$WORKDIR/$line.err" 2>/dev/null \
      | cut -c1-400 | sed "s/^/    $line: /" | tee -a "$WORKDIR/summary.txt"
  done

  # The second campaign: the same definition, submitted to the same
  # constellation from app2/ (so its results.json cannot overwrite the first's).
  rm -rf "${WORKDIR:?}/app2"
  cp -a "$REPO_ROOT/app" "$WORKDIR/app2" || fail "could not stage app2"
  pf_lib_install_binary "$BUILD_DIR/pf_App" "$WORKDIR/app2" || fail "$PF_LIB_INSTALL_ERROR"
  printf '%s\n' "$DOMAIN" > "$WORKDIR/app2/pf_Domain_Id.ini"
  rm -f "$WORKDIR"/app2/*.zpl
  cp -f "$WORKDIR/app/Pf.zpl" "$WORKDIR/app/Robot_A.zpl" "$WORKDIR/app/Robot_B.zpl" \
        "$WORKDIR/app/$PROBLEM_DEF" "$WORKDIR/app2/" \
    || fail "could not stage the definition into app2"
  echo "--- second campaign (the same definition, same constellation) ---" | tee -a "$WORKDIR/summary.txt"
  launch app2 \
    --problem "$WORKDIR/app2/$PROBLEM_DEF" \
    --source-root "$WORKDIR/app2" \
    --wait "$TIMEOUT" \
    --out results.json
  local app2_pid app2_exit="timeout"
  app2_pid="$(pid_of app2)"
  waited=0
  while [ "$waited" -lt $((TIMEOUT * 10)) ]; do
    if ! kill -0 "$app2_pid" 2>/dev/null; then
      wait "$app2_pid" 2>/dev/null
      app2_exit=$?
      break
    fi
    sleep 0.1
    waited=$((waited + 1))
  done
  printf '%s\n' "$app2_exit" > "$WORKDIR/app2_exit_code"
  echo "  second app exited with '$app2_exit'" | tee -a "$WORKDIR/summary.txt"
  /usr/bin/grep -a -h -E "exit_ServicesUnavailable|shortfall|ServicesUnavailable|could not be resolved|unresolved" \
      "$WORKDIR/app2.out" "$WORKDIR/app2.err" 2>/dev/null | head -6 | cut -c1-300 | sed 's/^/    app2: /' \
    | tee -a "$WORKDIR/summary.txt"
  sleep 2
}

# The --update-doc lane's own verdict. The update's only
# change is under /execution, so the set is the ROOT alone (pf004b has no
# mid), named execution_changed, distributed and adopted at revision 2; the
# revision-2 snapshot and the committed definition carry the document's
# values; no robot adopted anything; the committed definition then completes
# on the same services and its twin agrees. PASS/FAIL lines, as the asserts
# write; the NOTE lines are measurements.
exec_update_verdict() {
  local fails=0 rc line count modules module rmp_id
  echo "---- exec-update lane assertions ($LANE) ----"
  rc=$(cat "$WORKDIR/upd_exit_code" 2>/dev/null)
  if [ "$rc" = 0 ]; then echo "PASS  update: exit 0"; else echo "FAIL  update: exit '$rc' (expected 0)"; fails=$((fails + 1)); fi
  /usr/bin/grep -a -h -E 'names no module|is read by no node' "$WORKDIR/upd.err" 2>/dev/null | head -4 | sed 's/^/NOTE  update: /'
  line=$(/usr/bin/grep -a -E '^PF_UPDATE delivered: .* answered update\.distributed \(revision=2; modules=[0-9]+\)' "$WORKDIR/upd.out" 2>/dev/null | head -1)
  modules=$(printf '%s' "$line" | sed -n -E 's/.*modules=([0-9]+)\).*/\1/p')
  if [ -n "$line" ]; then echo "PASS  update.distributed revision=2; modules=$modules"; else echo "FAIL  no update.distributed revision=2 answer"; fails=$((fails + 1)); fi
  count=$(/usr/bin/grep -ac '^PF_REPUBLISH level=' "$WORKDIR/upd.out" 2>/dev/null)
  line=$(/usr/bin/grep -a -E '^PF_REPUBLISH level=0 nodeId=cell moduleId=[0-9]+ role=rmp_module revision=2 reason=execution_changed$' "$WORKDIR/upd.out" 2>/dev/null | head -1)
  if [ "$count" = 1 ] && [ -n "$line" ] && [ "$modules" = 1 ]; then
    echo "PASS  the set is the root alone: $line"
  else
    echo "FAIL  the set: $count PF_REPUBLISH line(s), modules=${modules:-?}, root line '${line:-none}' (expected the root alone, reason execution_changed)"; fails=$((fails + 1))
  fi
  /usr/bin/grep -a -E '^PF_REPUBLISH_WALK execution:' "$WORKDIR/upd.out" 2>/dev/null | head -3 | sed 's/^/NOTE  /'
  module=$(printf '%s' "$line" | sed -n -E 's/.* moduleId=([0-9]+) .*/\1/p')
  rmp_id=$(tr -d '[:space:]' < "$WORKDIR/rmp/pf_Rmp_Service_Id.ini")
  if [ -n "$module" ] && /usr/bin/grep -aq "^PF_UPDATE adopted service=$rmp_id revision=2 module=$module\$" "$WORKDIR/adopt_before_submit_rmp.txt" 2>/dev/null; then
    echo "PASS  the root (service $rmp_id) adopted module $module at revision 2"
  else
    echo "FAIL  the root (service $rmp_id) printed no adoption of module '${module:-?}' at revision 2"; fails=$((fails + 1))
  fi
  for d in sub1 sub2; do
    if /usr/bin/grep -aq "revision=2" "$WORKDIR/adopt_before_submit_$d.txt" 2>/dev/null; then
      echo "FAIL  $d adopted a revision-2 module (an execution change names no leaf)"; fails=$((fails + 1))
    else
      echo "PASS  $d adopted nothing"
    fi
  done
  if [ ! -s "$WORKDIR/app/results_upd.topology.json" ] || [ ! -s "$WORKDIR/app/results_upd.problem.json" ]; then
    echo "FAIL  no revision-2 snapshot or committed definition was written (app/results_upd.*)"; fails=$((fails + 1))
  elif python3 - "$WORKDIR/app/update_doc.json" "$WORKDIR/app/results_upd.topology.json" "$WORKDIR/app/results_upd.problem.json" <<'PY2'
import json, sys
update = json.load(open(sys.argv[1]))
snapshot = json.load(open(sys.argv[2]))
committed = json.load(open(sys.argv[3]))
bad = 0
def leaves(node, path):
    if isinstance(node, dict):
        for key, value in node.items():
            yield from leaves(value, path + [key])
    else:
        yield path, node
def at(doc, path):
    for key in path:
        doc = doc[key]
    return doc
print("NOTE  snapshot revision %s" % snapshot.get("revision"))
if snapshot.get("revision") != 2:
    bad += 1
for path, value in leaves(update["payload"], []):
    for name, doc in (("snapshot", snapshot["problem"]), ("committed", committed)):
        try:
            got = at(doc, path)
        except (KeyError, TypeError):
            got = "<absent>"
        same = got == value
        print("%s  %s /%s = %s (the document's %s)" % ("PASS" if same else "FAIL", name, "/".join(path), got, value))
        bad += 0 if same else 1
sys.exit(1 if bad else 0)
PY2
  then :; else fails=$((fails + 1)); fi
  rc=$(cat "$WORKDIR/app2_exit_code" 2>/dev/null)
  local status objective
  status=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["overall"]["status"])' "$WORKDIR/app2/results.json" 2>/dev/null)
  objective=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["overall"]["objectiveValue"])' "$WORKDIR/app2/results.json" 2>/dev/null)
  echo "NOTE  campaign 2 (the committed definition): exit ${rc:-?} status=${status:-?} objective=${objective:-?}"
  echo "NOTE  twin: exit $(cat "$WORKDIR/twin_exit_code" 2>/dev/null); $(/usr/bin/grep -a -h -E '^RESULT' "$WORKDIR/twin.log" 2>/dev/null | tail -1)"
  /usr/bin/grep -a -h -E 'status=|objective' "$WORKDIR/twin.log" 2>/dev/null | head -2 | sed 's/^/NOTE  twin: /'
  if [ -n "$status" ] && [ "$(cat "$WORKDIR/twin_exit_code" 2>/dev/null)" = 0 ]; then
    echo "PASS  campaign 2 ended on an envelope ($status) and the twin passed"
  else
    echo "FAIL  campaign 2 status '${status:-none}', twin exit '$(cat "$WORKDIR/twin_exit_code" 2>/dev/null)'"; fails=$((fails + 1))
  fi
  echo "---- $fails failure(s) ----"
  [ "$fails" -eq 0 ]
}

# The restart lanes' own verdict: the second campaign completed on the same
# definition, and the registry is whole (R1) or the restarted robot's re-ADD
# is acknowledged as a replacement (R2). PASS/FAIL lines, as the asserts write.
restart_verdict() {
  local fails=0 status objective d id by
  echo "---- restart lane assertions ($LANE) ----"
  if [ "$(cat "$WORKDIR/app2_exit_code" 2>/dev/null)" = "0" ]; then
    echo "PASS  campaign 2: app exit 0"
  else
    echo "FAIL  campaign 2: app exit '$(cat "$WORKDIR/app2_exit_code" 2>/dev/null)' (expected 0)"; fails=$((fails + 1))
  fi
  status=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["overall"]["status"])' \
             "$WORKDIR/app2/results.json" 2>/dev/null)
  objective=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["overall"]["objectiveValue"])' \
                "$WORKDIR/app2/results.json" 2>/dev/null)
  if [ "$status" = "optimal" ] && python3 -c "import sys; sys.exit(0 if abs(float('$objective') - float('$ORACLE')) <= float('$TOLERANCE') else 1)" 2>/dev/null; then
    echo "PASS  campaign 2: $status $objective (oracle $ORACLE)"
  else
    echo "FAIL  campaign 2: status '$status' objective '$objective' (expected optimal $ORACLE)"; fails=$((fails + 1))
  fi
  if [ "$RESTART_REGISTER" = 1 ]; then
    while IFS='=' read -r d id; do
      if /usr/bin/grep -aq -E "^  registry after: row id=$id " "$WORKDIR/registry_after.txt" 2>/dev/null; then
        by="none"
        /usr/bin/grep -aq -E "registry\.row_recreated.*service_id=$id([^0-9]|$)" "$WORKDIR/reg.err" "$WORKDIR/reg.out" 2>/dev/null \
          && by="heartbeat"
        if /usr/bin/grep -aq -F "$REGISTER_MARK service_id=$id " "$WORKDIR/reg.out" 2>/dev/null; then
          [ "$by" = "none" ] && by="announcement" || by="$by, then its announcement"
        fi
        echo "PASS  registry after the restart: $d ($id) has a row (recreated by: $by)"
      else
        echo "FAIL  registry after the restart: $d ($id) has no row"; fails=$((fails + 1))
      fi
    done < "$WORKDIR/registrant_ids.txt"
  else
    id="$(cat "$WORKDIR/restarted_service_id" 2>/dev/null)"
    if /usr/bin/grep -aq -E "service_id=$id .* replaced=1" "$WORKDIR/reg.out" 2>/dev/null; then
      echo "PASS  restart-service: $id's re-ADD acknowledged as a replacement (replaced=1)"
    else
      echo "FAIL  restart-service: no acknowledgement of $id's re-ADD with replaced=1"; fails=$((fails + 1))
    fi
  fi
  echo "----"
  [ "$fails" -eq 0 ] && { echo "ASSERT PASS  (restart)"; return 0; }
  echo "ASSERT FAIL  (restart) -- $fails failed"
  return 1
}

#--------------------------------------------------------------------------
# THE BETWEEN LANE. CMD between the first campaign
# and a second campaign of the same definition, with the constellation idle.
#--------------------------------------------------------------------------
# THE WRAP INJECTION, built here from the first
# campaign's own ids and run through run_between_lane() exactly as the status
# flood is. The routing key is the one robot A's watermark is kept by: the
# root's module id and service id, robot A's module id and service id, read
# from the two `PF_UPDATE adopted` lines campaign 1 wrote; the values are the
# document's own coupling symbols for robot A (every declaration but the
# epigraph binding, which no allocation carries), each pinned at 1, so the leaf
# that accepts a sample solves it as it solves a master's.
build_allocation_wrap_command() {
  local rmp_module sub_module rmp_sid sub_sid values v
  rmp_sid=$(tr -d '[:space:]' < "$WORKDIR/rmp/pf_Rmp_Service_Id.ini")
  sub_sid=$(tr -d '[:space:]' < "$WORKDIR/$ROBOT_A_DIR/pf_Subprob_Service_Id.ini")
  rmp_module=$(/usr/bin/grep -a -o -E "^PF_UPDATE adopted service=$rmp_sid revision=1 module=[0-9]+" "$WORKDIR/rmp.out" 2>/dev/null | head -1 | sed -E 's/.*module=//')
  sub_module=$(/usr/bin/grep -a -o -E "^PF_UPDATE adopted service=$sub_sid revision=1 module=[0-9]+" "$WORKDIR/$ROBOT_A_DIR.out" 2>/dev/null | head -1 | sed -E 's/.*module=//')
  [ -n "$rmp_module" ] && [ -n "$sub_module" ] \
    || fail "the wrap lane could not read the campaign's module ids (root $rmp_sid: '$rmp_module', robot A $sub_sid: '$sub_module')"
  values=$(python3 - "$WORKDIR/app/$PROBLEM_DEF" <<'PY'
import json, sys
doc = json.load(open(sys.argv[1]))
for key, boundary in doc["topology"]["boundaries"].items():
    if boundary.get("childNodeId") != "robot_a":
        continue
    for d in boundary["coupling"].get("declarations", []):
        if d.get("couplingKey") == "epigraph":
            continue
        print("--value %s=1" % d["parentSymbol"])
PY
)
  [ -n "$values" ] || fail "the wrap lane found no coupling symbols for robot_a in $PROBLEM_DEF"
  printf '%s\n' "$rmp_module" "$rmp_sid" "$sub_module" "$sub_sid" > "$WORKDIR/wrap_key.txt"
  BETWEEN_CAMPAIGNS="$ALLOCATION_WRAP --rmp-id $rmp_module --rmp-service-id $rmp_sid --subprob-id $sub_module --subprob-service-id $sub_sid --iter-counts 4294967295,1 $(printf '%s ' $values)-DCPSInfoRepo localhost:$INFOREPO_PORT"
  echo "  wrap: key rmpId=$rmp_module rmpServiceId=$rmp_sid subprobId=$sub_module subprobServiceId=$sub_sid; $(printf '%s ' $values)" | tee -a "$WORKDIR/summary.txt"
  # The leaf's verdicts on the two samples arrive on its own thread after the
  # tool exits: wait for the second sample's record (accepted or discarded),
  # up to 10 s, before the second campaign begins, so the records of the two
  # cannot be read as the next campaign's.
  WRAP_SETTLE_PATTERN='iterCount=1; lastIter=4294967295'
}

wrap_wait_for_records() {
  local waited=0
  while [ "$waited" -lt 100 ]; do
    /usr/bin/grep -a -q -E "$WRAP_SETTLE_PATTERN" "$WORKDIR/$ROBOT_A_DIR.err" 2>/dev/null && return 0
    sleep 0.1
    waited=$((waited + 1))
  done
  echo "  wrap: no record of the second sample on robot A within 10 s" | tee -a "$WORKDIR/summary.txt"
  return 0
}

between_rss_kb() {
  local pid="$1"
  awk '/^VmRSS:/ { print $2 }' "/proc/$pid/status" 2>/dev/null || true
}

run_between_lane() {
  local root_pid rss_before rss_after rc waited
  root_pid="$(pid_of rmp)" || fail "no pid for rmp"
  rss_before="$(between_rss_kb "$root_pid")"
  echo "--- between campaigns: $BETWEEN_CAMPAIGNS ---" | tee -a "$WORKDIR/summary.txt"
  ( cd "$WORKDIR/rmp" && PF_BETWEEN_WORKDIR="$WORKDIR" \
      PF_BETWEEN_INFOREPO="localhost:$INFOREPO_PORT" \
      PF_BETWEEN_DOMAIN="$DOMAIN" \
      PF_BETWEEN_ROOT_PID="$root_pid" \
      exec bash -c "$BETWEEN_CAMPAIGNS" ) > "$WORKDIR/between.out" 2> "$WORKDIR/between.err"
  rc=$?
  printf '%s\n' "$rc" > "$WORKDIR/between_exit_code"
  rss_after="$(between_rss_kb "$root_pid")"
  echo "  between: exit $rc; root rss_kb before=${rss_before:-?} after=${rss_after:-?}" \
    | tee -a "$WORKDIR/summary.txt"
  /usr/bin/grep -a -h -E "^PF_" "$WORKDIR/between.out" 2>/dev/null | head -20 | cut -c1-300 \
    | sed 's/^/    between: /' | tee -a "$WORKDIR/summary.txt"
  # A status flood (tests/tools/status_flood): the idle root reports its
  # child-status counters at most every 10 s and only when they moved
  # (pf_Child_Status_Listener's kReportMilliseconds), so its line is awaited,
  # up to 30 s, until it accounts for what is sent.
  local sent have
  sent=$(/usr/bin/grep -a -o -E '^PF_STATUS_FLOOD sent=[0-9]+ failed=0' "$WORKDIR/between.out" 2>/dev/null \
           | sed -E 's/.*sent=([0-9]+).*/\1/' | awk '{ t += $1 } END { if (NR) print t }')
  if [ -n "$sent" ]; then
    waited=0
    while [ "$waited" -lt 300 ]; do
      have=$(/usr/bin/grep -a -E '^PF_CHILD_STATUS dropped_foreign=' "$WORKDIR/rmp.out" 2>/dev/null | tail -1 \
               | sed -n -E 's/.*dropped_foreign=([0-9]+) held=([0-9]+).*/\1 \2/p' | awk '{ print $1 + $2 }')
      [ -n "$have" ] && [ "$have" -ge "$sent" ] && break
      sleep 0.1
      waited=$((waited + 1))
    done
    echo "  root counters account for ${have:-0} of $sent after $((waited / 10))s" | tee -a "$WORKDIR/summary.txt"
  fi
  # The wrap injection waits for the leaf's verdict on its second sample.
  [ -n "$ALLOCATION_WRAP" ] && wrap_wait_for_records
  sleep 2

  rm -rf "${WORKDIR:?}/app2"
  cp -a "$REPO_ROOT/app" "$WORKDIR/app2" || fail "could not stage app2"
  pf_lib_install_binary "$BUILD_DIR/pf_App" "$WORKDIR/app2" || fail "$PF_LIB_INSTALL_ERROR"
  printf '%s\n' "$DOMAIN" > "$WORKDIR/app2/pf_Domain_Id.ini"
  rm -f "$WORKDIR"/app2/*.zpl
  cp -f "$WORKDIR/app/Pf.zpl" "$WORKDIR/app/Robot_A.zpl" "$WORKDIR/app/Robot_B.zpl" \
        "$WORKDIR/app/$PROBLEM_DEF" "$WORKDIR/app2/" \
    || fail "could not stage the definition into app2"
  echo "--- second campaign (the same definition, same constellation) ---" | tee -a "$WORKDIR/summary.txt"
  launch app2 \
    --problem "$WORKDIR/app2/$PROBLEM_DEF" \
    --source-root "$WORKDIR/app2" \
    --wait "$TIMEOUT" \
    --out results.json
  local app2_pid app2_exit="timeout"
  app2_pid="$(pid_of app2)"
  waited=0
  while [ "$waited" -lt $((TIMEOUT * 10)) ]; do
    if ! kill -0 "$app2_pid" 2>/dev/null; then
      wait "$app2_pid" 2>/dev/null
      app2_exit=$?
      break
    fi
    sleep 0.1
    waited=$((waited + 1))
  done
  printf '%s\n' "$app2_exit" > "$WORKDIR/app2_exit_code"
  echo "  second app exited with '$app2_exit'" | tee -a "$WORKDIR/summary.txt"
  /usr/bin/grep -a -h -E "^PF_CHILD_STATUS" "$WORKDIR/rmp.out" 2>/dev/null | tail -1 | cut -c1-300 \
    | sed 's/^/  root: /' | tee -a "$WORKDIR/summary.txt"
  sleep 2
}

# The between lane's own verdict: CMD exited 0 and the second campaign
# completed on the same definition at the oracle. PASS/FAIL lines, as the
# asserts write.
between_verdict() {
  local fails=0 status objective
  echo "---- between lane assertions ($LANE) ----"
  if [ "$(cat "$WORKDIR/between_exit_code" 2>/dev/null)" = "0" ]; then
    echo "PASS  between campaigns: CMD exit 0"
  else
    echo "FAIL  between campaigns: CMD exit '$(cat "$WORKDIR/between_exit_code" 2>/dev/null)' (expected 0)"; fails=$((fails + 1))
  fi
  if [ "$(cat "$WORKDIR/app2_exit_code" 2>/dev/null)" = "0" ]; then
    echo "PASS  campaign 2: app exit 0"
  else
    echo "FAIL  campaign 2: app exit '$(cat "$WORKDIR/app2_exit_code" 2>/dev/null)' (expected 0)"; fails=$((fails + 1))
  fi
  status=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["overall"]["status"])' \
             "$WORKDIR/app2/results.json" 2>/dev/null)
  objective=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["overall"]["objectiveValue"])' \
                "$WORKDIR/app2/results.json" 2>/dev/null)
  if [ "$status" = "optimal" ] && python3 -c "import sys; sys.exit(0 if abs(float('$objective') - float('$ORACLE')) <= float('$TOLERANCE') else 1)" 2>/dev/null; then
    echo "PASS  campaign 2: $status $objective (oracle $ORACLE)"
  else
    echo "FAIL  campaign 2: status '$status' objective '$objective' (expected optimal $ORACLE)"; fails=$((fails + 1))
  fi
  # A status flood between the campaigns (tests/tools/status_flood): every
  # foreign record is accounted for at the idle root -- dropped and counted,
  # or held inside the bound -- none is made a member (the members are the
  # root's two robots), nothing pending is dropped (the root's last
  # PF_CHILD_STATUS line).
  local sent counters dropped held pdropped members
  sent=$(/usr/bin/grep -a -o -E '^PF_STATUS_FLOOD sent=[0-9]+ failed=0' "$WORKDIR/between.out" 2>/dev/null \
           | sed -E 's/.*sent=([0-9]+).*/\1/' | awk '{ t += $1 } END { if (NR) print t }')
  if [ -n "$sent" ]; then
    counters=$(/usr/bin/grep -a -E '^PF_CHILD_STATUS ' "$WORKDIR/rmp.out" 2>/dev/null | tail -1)
    dropped=$(printf '%s' "$counters" | sed -n -E 's/.*dropped_foreign=([0-9]+).*/\1/p')
    held=$(printf '%s' "$counters" | sed -n -E 's/.* held=([0-9]+).*/\1/p')
    pdropped=$(printf '%s' "$counters" | sed -n -E 's/.*pending_dropped=([0-9]+).*/\1/p')
    members=$(printf '%s' "$counters" | sed -n -E 's/.*members=([0-9]+).*/\1/p')
    if [ -n "$dropped" ] && [ -n "$held" ] && [ $((dropped + held)) -ge "$sent" ] \
       && [ "${pdropped:-x}" = 0 ] && [ "${members:-x}" = 2 ]; then
      echo "PASS  status flood: $sent foreign records sent; the idle root dropped $dropped and holds $held, pending_dropped=$pdropped, members=$members"
    else
      echo "FAIL  status flood: $sent foreign records sent; root counters '${counters:-none}'"; fails=$((fails + 1))
    fi
  fi
  echo "----"
  [ "$fails" -eq 0 ] && { echo "ASSERT PASS  (between)"; return 0; }
  echo "ASSERT FAIL  (between) -- $fails failed"
  return 1
}

#--------------------------------------------------------------------------
# THE BURST. Run after the first campaign, against the
# RUNNING constellation. The pause and resume documents are written into the
# workdir from pf003m's C1 command fixtures with the node, the problem and the
# command id changed; no fixture is touched. Every step is written to
# burst_trace.txt with its UTC time, which the verdict reads.
#--------------------------------------------------------------------------
burst_trace() {
  printf '%s at %s\n' "$1" "$(date -u +%H:%M:%S.%3N)" >> "$WORKDIR/burst_trace.txt"
}

burst_wait_line() {
  local file="$1" text="$2" limit="$3" waited=0
  while [ "$waited" -lt "$limit" ]; do
    /usr/bin/grep -aqF -- "$text" "$WORKDIR/$file" 2>/dev/null && return 0
    sleep 0.1
    waited=$((waited + 1))
  done
  return 1
}

burst_command() {
  local label="$1" doc="$2" rc
  ( cd "$WORKDIR/app" && exec stdbuf -oL -eL ./pf_App \
      --command "$doc" \
      --against results.json.topology.json \
      --wait 10 \
      -DCPSInfoRepo "localhost:$INFOREPO_PORT" ) \
    > "$WORKDIR/cmd_$label.out" 2> "$WORKDIR/cmd_$label.err"
  rc=$?
  printf '%s\n' "$rc" > "$WORKDIR/cmd_${label}_exit_code"
  burst_trace "command $label: exit $rc"
  echo "  command $label: exit $rc" | tee -a "$WORKDIR/summary.txt"
}

burst_stage_app() {
  local index="$1" definition="$2" model from
  rm -rf "${WORKDIR:?}/app$index"
  cp -a "$REPO_ROOT/app" "$WORKDIR/app$index" || fail "could not stage app$index"
  pf_lib_install_binary "$BUILD_DIR/pf_App" "$WORKDIR/app$index" || fail "$PF_LIB_INSTALL_ERROR"
  printf '%s\n' "$DOMAIN" > "$WORKDIR/app$index/pf_Domain_Id.ini"
  rm -f "$WORKDIR"/app"$index"/*.zpl
  cp -f "$definition" "$WORKDIR/app$index/" || fail "could not stage the definition into app$index"
  # Each model file the definition names, from its own
  # directory, else from the lane's own (Pf.zpl is installed there only).
  for model in $(python3 -c 'import json, sys
models = json.load(open(sys.argv[1]))["resources"]["models"].values()
print("\n".join(sorted({m["source"]["file"] for m in models if m.get("source", {}).get("file")})))' "$definition"); do
    from="$(dirname "$definition")/$model"
    [ -f "$from" ] || from="$WORKDIR/app/$model"
    cp -f "$from" "$WORKDIR/app$index/" || fail "could not stage $model into app$index"
  done
}

burst_launch() {
  local index="$1" definition="$2"
  burst_stage_app "$index" "$definition"
  launch "app$index" \
    --problem "$WORKDIR/app$index/$(basename "$definition")" \
    --source-root "$WORKDIR/app$index" \
    --wait "$TIMEOUT" \
    --out results.json
  burst_trace "campaign $index launched"
}

burst_await() {
  local index="$1" pid waited=0 code="timeout"
  pid="$(pid_of "app$index")" || fail "no pid for app$index"
  while [ "$waited" -lt $((TIMEOUT * 10)) ]; do
    if ! kill -0 "$pid" 2>/dev/null; then
      wait "$pid" 2>/dev/null
      code=$?
      break
    fi
    sleep 0.1
    waited=$((waited + 1))
  done
  printf '%s\n' "$code" > "$WORKDIR/app${index}_exit_code"
  burst_trace "campaign $index exited $code"
  echo "  campaign $index: app exited '$code'" | tee -a "$WORKDIR/summary.txt"
}

# THE STOP AT A ROBOT. With --stop NAME, NAME (a robot)
# is stopped while the root holds campaign 2; the verdict is the resource face
# of the stop verdict: the root resolves the stopped robot AT
# ONCE (PF_RESOURCE_REPORTED_STOP, its wait far below the collection deadline)
# under the cause stopped, and under the robot's policy abort campaign 2 ends
# halted, exit 12, its diagnostics naming the robot, with no service error in
# its envelope; campaign 1 before it is the lane's own, and every campaign
# after it ends on an envelope.
stop_robot_verdict() {
  python3 - "$WORKDIR" "$EXTRA_SUBMISSIONS" "$ORACLE" "$STOP_TARGET" <<'PY'
import glob, json, os, re, sys
workdir, extra, oracle, target = sys.argv[1], int(sys.argv[2]), float(sys.argv[3]), sys.argv[4]
TOL = 0.005
AT_ONCE_MS = 10000
failed = []
def ok(msg):  print("PASS  " + msg)
def bad(msg): print("FAIL  " + msg); failed.append(msg)
def read(name):
    try:
        with open(os.path.join(workdir, name), "rb") as handle:
            return handle.read().decode("utf-8", "replace").splitlines()
    except OSError:
        return []
def doc(index):
    try:
        with open(os.path.join(workdir, "app" if index == 1 else "app%d" % index, "results.json")) as handle:
            return json.load(handle)
    except Exception:
        return {}
def code(index):
    return (read("app_exit_code" if index == 1 else "app%d_exit_code" % index) or ["none"])[0].strip()
stopped = []
for stream in sorted(glob.glob(os.path.join(workdir, "sub*.out"))):
    for line in read(os.path.basename(stream)):
        m = re.match(r"PF_CONTROL: subproblem (\d+) stopped by command;", line)
        if m and m.group(1) not in stopped:
            stopped.append(m.group(1))
(ok if len(stopped) == 1 else bad)("one robot stopped (%s); --stop names %s" % (stopped or "-", target))
sid = stopped[0] if stopped else "?"
o1 = doc(1).get("overall") or {}
good1 = code(1) == "0" and o1.get("status") == "optimal" and abs((o1.get("objectiveValue") or 0) - oracle) <= TOL
(ok if good1 else bad)("campaign 1: app exit %s; %s %s (expected optimal %s)" % (code(1), o1.get("status"), o1.get("objectiveValue"), oracle))
waits = [int(m.group(1)) for m in (re.search(r"^PF_RESOURCE_REPORTED_STOP: subproblem service %s was stopped by command and did not answer round \d+ \(child_reported_state\) after (\d+) ms\.$" % re.escape(sid), l) for l in read("rmp.out")) if m]
(ok if len(waits) == 1 and waits[0] < AT_ONCE_MS else bad)(
    "the root resolved %s at once: PF_RESOURCE_REPORTED_STOP after %s ms (expected one line, under %d ms)" % (sid, waits or "-", AT_ONCE_MS))
o2 = doc(2).get("overall") or {}
diag = " | ".join(o2.get("diagnostics") or [])
(ok if code(2) == "12" and o2.get("status") == "halted" else bad)("campaign 2: app exit %s; status %s (expected halted, exit 12)" % (code(2), o2.get("status")))
(ok if ("halted: a stop (cmd_HALT) ended subproblem service %s " % sid) in diag else bad)("campaign 2: the diagnostics name the stopped robot %s" % sid)
(ok if not (o2.get("serviceErrors") or []) else bad)("campaign 2: the envelope carries no service error (%d)" % len(o2.get("serviceErrors") or []))
causes = [e.get("detail") or "" for e in doc(2).get("serviceErrors") or [] if str(e.get("originServiceId")) == sid]
(ok if any("cause=stopped" in d for d in causes) else bad)("campaign 2: the record of %s carries the cause stopped (%s)" % (sid, [d[:60] for d in causes] or "-"))
for index in range(3, extra + 3):
    oi = doc(index).get("overall") or {}
    (ok if code(index) not in ("3", "timeout", "none") else bad)(
        "campaign %d: ended on an envelope (app exit %s; %s %s)" % (index, code(index), oi.get("status"), oi.get("objectiveValue")))
sys.exit(1 if failed else 0)
PY
}

# THE UPDATE DURING
# THE BURST (pf_e2e_pf004b_update_during_burst). With --update-during-pause the
# update reaches the constellation while the root holds campaign 2 and campaign
# 3 waits behind it -- busy where it can be seen -- so every service the update
# republishes to (the PF_REPUBLISH lines of upd_pause.out: the root and robot A)
# REFUSES it (`PF_UPDATE refused service=<id> revision=<n> reason=<why>`: the
# root for its queued submissions, robot A because its parent has not ended the
# campaign it answers), no service adopts its revision, and campaign 1
# and every campaign after it answer from the definition they were submitted
# against (the lane's oracle). The updater's exit is the frozen client's,
# recorded in a NOTE line, not judged.
update_refused_verdict() {
  python3 - "$WORKDIR" "$EXTRA_SUBMISSIONS" "$ORACLE" <<'PY'
import glob, json, os, re, sys
workdir, extra, oracle = sys.argv[1], int(sys.argv[2]), float(sys.argv[3])
TOL = 0.005
failed = []
def ok(msg):  print("PASS  " + msg)
def bad(msg): print("FAIL  " + msg); failed.append(msg)
def read(name):
    try:
        with open(os.path.join(workdir, name), "rb") as handle:
            return handle.read().decode("utf-8", "replace").splitlines()
    except OSError:
        return []
def doc(index):
    try:
        with open(os.path.join(workdir, "app" if index == 1 else "app%d" % index, "results.json")) as handle:
            return json.load(handle)
    except Exception:
        return {}
def code(index):
    return (read("app_exit_code" if index == 1 else "app%d_exit_code" % index) or ["none"])[0].strip()
try:
    with open(os.path.join(workdir, "app", "update_pause.json")) as handle:
        revision = int((json.load(handle).get("update") or {}).get("baseRevision") or 0) + 1
except Exception:
    revision = 0
republished = [l for l in read("upd_pause.out") if l.startswith("PF_REPUBLISH level=")]
streams = ["rmp.out"] + sorted(os.path.basename(p) for p in glob.glob(os.path.join(workdir, "sub*.out")))
refused, adopted = {}, []
for stream in streams:
    for line in read(stream):
        m = re.match(r"PF_UPDATE refused service=(\d+) revision=(\d+) reason=(queued_submissions|resource_campaign_not_ended)$", line)
        if m and int(m.group(2)) == revision:
            refused[m.group(1)] = stream
        if re.match(r"PF_UPDATE adopted service=\d+ revision=%d " % revision, line):
            adopted.append("%s: %s" % (stream, line))
(ok if revision and republished else bad)("the update (revision %d) was delivered to %d module(s) (PF_REPUBLISH lines of upd_pause.out)" % (revision, len(republished)))
(ok if republished and len(refused) == len(republished) and "rmp.out" in refused.values() else bad)(
    "every service it reached refused it: %d PF_UPDATE refused line(s) at revision %d (%s), %d republished" % (len(refused), revision, ",".join("%s=%s" % (s, f) for s, f in sorted(refused.items())) or "-", len(republished)))
(ok if not adopted else bad)("no service adopted revision %d (%d PF_UPDATE adopted line(s)%s)" % (revision, len(adopted), ("; " + adopted[0]) if adopted else ""))
for index in range(1, extra + 3):
    o = doc(index).get("overall") or {}
    good = code(index) == "0" and o.get("status") == "optimal" and abs((o.get("objectiveValue") or 0) - oracle) <= TOL
    (ok if good else bad)("campaign %d: app exit %s; %s %s (expected optimal %s, the model it was submitted against)" % (index, code(index), o.get("status"), o.get("objectiveValue"), oracle))
print("NOTE  the updater: exit %s (the frozen client's; %s)" % ((read("upd_pause_exit_code") or ["none"])[0].strip(), ([l for l in read("upd_pause.out") if l.startswith("PF_UPDATE delivered")] or ["no PF_UPDATE delivered line"])[0][:160]))
print("ASSERT %s  (update_refused)" % (("FAIL -- %d failed" % len(failed)) if failed else "PASS"))
sys.exit(1 if failed else 0)
PY
}

run_burst_lane() {
  local rmp_id verb k d last="$((EXTRA_SUBMISSIONS + 2))" extra waited have want
  rmp_id=$(tr -d '[:space:]' < "$WORKDIR/rmp/pf_Rmp_Service_Id.ini")
  extra="${EXTRA_DEFINITION:-$WORKDIR/app/$PROBLEM_DEF}"
  : > "$WORKDIR/burst_trace.txt"
  printf '%s\n' "$EXTRA_SUBMISSIONS" > "$WORKDIR/burst_extra_submissions"
  printf '%s\n' "$extra" > "$WORKDIR/burst_extra_definition"
  [ -s "$WORKDIR/app/results.json.topology.json" ] \
    || fail "the first campaign wrote no topology snapshot at app/results.json.topology.json"
  for verb in pause resume; do
    sed -e 's/"cell_c1"/"cell"/' -e "s/\"pf_003_${verb}_c1\"/\"pf_004b_${verb}_cell\"/" \
        -e 's/"pf_003_nested"/"pf_004b_robot_cell"/' \
      "$REPO_ROOT/tests/fixtures/pf003m/${verb}_c1.json" > "$WORKDIR/app/${verb}_cell.json" \
      || fail "could not write the $verb document for cell"
    /usr/bin/grep -qF '"cell"' "$WORKDIR/app/${verb}_cell.json" \
      && /usr/bin/grep -qF '"pf_004b_robot_cell"' "$WORKDIR/app/${verb}_cell.json" \
      || fail "the $verb document does not name cell of pf_004b_robot_cell"
  done

  echo "--- burst: pause the root (cell), before campaign 2 exists ---" | tee -a "$WORKDIR/summary.txt"
  burst_command pause pause_cell.json
  burst_wait_line rmp.out "PF_CONTROL: RMP $rmp_id will pause" 300 \
    || fail "the root never acknowledged the pause; campaign 2 would not be held"
  burst_trace "observed $rmp_id will pause"

  echo "--- burst: campaign 2 (held at the root's first round boundary) ---" | tee -a "$WORKDIR/summary.txt"
  burst_launch 2 "$WORKDIR/app/$PROBLEM_DEF"
  if burst_wait_line rmp.out "PF_CONTROL: RMP $rmp_id is paused at a round boundary" 600; then
    burst_trace "observed $rmp_id held in its pause loop"
  else
    burst_trace "$rmp_id never entered its pause loop within 60 s"
  fi
  for d in sub1 sub2; do
    wc -l < "$WORKDIR/$d.out" | tr -d ' ' > "$WORKDIR/burst_${d}_out_offset"
    wc -l < "$WORKDIR/$d.err" | tr -d ' ' > "$WORKDIR/burst_${d}_err_offset"
  done

  for k in $(seq 3 "$last"); do
    echo "--- burst: campaign $k (the root holds campaign 2) ---" | tee -a "$WORKDIR/summary.txt"
    burst_launch "$k" "$extra"
    burst_wait_line "app$k.out" "Awaiting results for up to" 300 || true
    burst_trace "campaign $k submission observed"
  done

  # The hold ends once each leaf has received the N modules -- a hold record
  # or a published adoption for each, in its record stream after the root
  # entered its pause loop (a record is one write, whether the
  # leaf holds the module or adopts it on arrival) -- and each extra
  # application has been told it waits, or after 60 s.
  burst_trace "holding up to ${BURST_HOLD_SECONDS} s"
  waited=0
  while [ "$waited" -lt $((BURST_HOLD_SECONDS * 10)) ]; do
    have=1
    for d in sub1 sub2; do
      want=$(cat "$WORKDIR/burst_${d}_err_offset")
      [ "$(tail -n +"$((want + 1))" "$WORKDIR/$d.err" 2>/dev/null \
            | /usr/bin/grep -a -c -E 'outcome=module_held;|outcome=module_adopted_published')" -ge "$EXTRA_SUBMISSIONS" ] || have=0
    done
    for k in $(seq 3 "$last"); do
      /usr/bin/grep -aq '^PF_SUBMISSION queued' "$WORKDIR/app$k.out" 2>/dev/null || have=0
    done
    [ "$have" = 1 ] && break
    sleep 0.1
    waited=$((waited + 1))
  done
  for k in $(seq 3 "$last"); do
    /usr/bin/grep -aq '^PF_SUBMISSION queued' "$WORKDIR/app$k.out" 2>/dev/null \
      && burst_trace "campaign $k queued line seen"
  done
  burst_trace "hold ended after $((waited / 10)) s (modules and queued lines all seen: $have)"
  # The update, applied while the root holds campaign
  # 2, against the first campaign's snapshot; the resume waits for its exit.
  if [ -n "$UPDATE_DURING_PAUSE" ]; then
    cp -f "$UPDATE_DURING_PAUSE" "$WORKDIR/app/update_pause.json" || fail "could not stage --update-during-pause"
    echo "--- burst: update during the pause (pf_App --update, against app/results.json.topology.json) ---" \
      | tee -a "$WORKDIR/summary.txt"
    burst_trace "update during the pause issued"
    ( cd "$WORKDIR/app" && exec stdbuf -oL -eL ./pf_App \
        --update update_pause.json \
        --against results.json.topology.json \
        --source-root "$WORKDIR/app" \
        --out results_pause_upd \
        -DCPSInfoRepo "localhost:$INFOREPO_PORT" ) \
      > "$WORKDIR/upd_pause.out" 2> "$WORKDIR/upd_pause.err"
    printf '%s\n' "$?" > "$WORKDIR/upd_pause_exit_code"
    burst_trace "update during the pause: exit $(cat "$WORKDIR/upd_pause_exit_code")"
    echo "  update during the pause: exit $(cat "$WORKDIR/upd_pause_exit_code")" | tee -a "$WORKDIR/summary.txt"
    /usr/bin/grep -a -E '^PF_UPDATE|^PF_REPUBLISH' "$WORKDIR/upd_pause.out" 2>/dev/null | head -12 \
      | sed 's/^/NOTE  update during the pause: /' | tee -a "$WORKDIR/summary.txt"
  fi
  # The stop, sent as the update above is, by its own command.
  if [ -n "$STOP_TARGET" ]; then
    printf '{\n  "schemaVersion": "pf.problem_command.v1",\n  "command": {\n    "id": "pf_004b_stop_%s",\n    "problemId": "pf_004b_robot_cell",\n    "verb": "stop",\n    "targets": {\n      "nodeIds": ["%s"]\n    },\n    "applyToChildren": false\n  }\n}\n' \
      "$STOP_TARGET" "$STOP_TARGET" > "$WORKDIR/app/stop_$STOP_TARGET.json" || fail "could not write the stop document"
    echo "--- burst: stop $STOP_TARGET during the pause ---" | tee -a "$WORKDIR/summary.txt"
    burst_command stop "stop_$STOP_TARGET.json"
  fi
  burst_command resume resume_cell.json

  for k in $(seq 2 "$last"); do
    burst_await "$k"
  done
  sleep 2
}

#--------------------------------------------------------------------------
# Submit
#--------------------------------------------------------------------------
echo "--- submitting (resource-directed path, wait ${TIMEOUT}s) ---" | tee -a "$WORKDIR/summary.txt"

launch app \
  --problem "$WORKDIR/app/$PROBLEM_DEF" \
  --source-root "$WORKDIR/app" \
  --wait "$TIMEOUT" \
  --out results.json

waited=0
app_exited=0
# THE KILL, placed by the victim's own first cut mark -- read off
# its stdout each poll until it is there -- then SIGKILL by the pid this
# runner recorded, the UTC written first (RF-2's shape); once.
kill_done=0
kill_tick=0
kill_dir=""
kill_pid=""
kill_id=""
if [ -n "$KILL_AFTER_FIRST_CUT" ]; then
  kill_dir="$ROBOT_A_DIR"
  [ "$KILL_AFTER_FIRST_CUT" = "robot_b" ] && kill_dir="$ROBOT_B_DIR"
  kill_pid="$(pid_of "$kill_dir")" || fail "no pid for $kill_dir"
  kill_id=$(tr -d '[:space:]' < "$WORKDIR/$kill_dir/pf_Subprob_Service_Id.ini")
  printf '%s\n' "$kill_id" > "$WORKDIR/killed_service_id"
fi
while [ "$waited" -lt $((TIMEOUT * 10)) ]; do
  if ! kill -0 "$APP_PID" 2>/dev/null; then
    app_exited=1
    break
  fi
  if [ -n "$KILL_AFTER_FIRST_CUT" ] && [ "$kill_done" = 0 ] \
     && /usr/bin/grep -a -q "^PF_CUT_SENT: subproblem service $kill_id round " "$WORKDIR/$kill_dir.out" 2>/dev/null; then
    date -u +%Y-%m-%dT%H:%M:%S.%3NZ > "$WORKDIR/kill_utc"
    kill -KILL "$kill_pid" 2>/dev/null
    kill_done=1
    echo "--- kill-after-first-cut: SIGKILL $KILL_AFTER_FIRST_CUT ($kill_dir, service $kill_id, pid $kill_pid) at $(cat "$WORKDIR/kill_utc") after its first PF_CUT_SENT ---" \
      | tee -a "$WORKDIR/summary.txt"
  fi
  # The kill lane polls every 10 ms until the kill is placed: a pf004b
  # campaign is about 150 ms long, so a 100 ms poll can miss the window
  # between the victim's first cut and the application's exit (measured:
  # a run at that poll killed nothing). The wait's own accounting stays in
  # 100 ms units.
  if [ -n "$KILL_AFTER_FIRST_CUT" ] && [ "$kill_done" = 0 ]; then
    sleep 0.01
    kill_tick=$((kill_tick + 1))
    [ $((kill_tick % 10)) = 0 ] && waited=$((waited + 1))
    continue
  fi
  sleep 0.1
  waited=$((waited + 1))
done

if [ "$app_exited" = 1 ]; then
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

# Let the RMP finish flushing before teardown.
sleep 2
[ "$UPDATE_LANE" = 1 ] && run_update_lane
{ [ "$RESTART_REGISTER" = 1 ] || [ -n "$RESTART_SERVICE" ]; } && run_restart_lane
[ -n "$BETWEEN_CAMPAIGNS" ] && run_between_lane
if [ -n "$ALLOCATION_WRAP" ]; then
  build_allocation_wrap_command
  run_between_lane
fi
[ "$EXTRA_SUBMISSIONS" -gt 0 ] && run_burst_lane
teardown

# The trap has done its work. Disarmed here so the exit path -- which may remove
# the workdir -- does not run a second teardown that writes into a summary file
# that is no longer there.
trap - EXIT INT TERM

#--------------------------------------------------------------------------
# Assert
#--------------------------------------------------------------------------
#--------------------------------------------------------------------------
# --update-lane: THE TWIN, a fresh solve of the committed definition alone, on
# its own constellation (the wire is free: this one is torn down),
# driven through run_document.sh because the definition is a
# document with an inline robot A and file models in app/.
#--------------------------------------------------------------------------
if [ "$UPDATE_LANE" = 1 ] && [ -s "$WORKDIR/app/results_upd.problem.json" ]; then
  echo "--- twin (run_document.sh on the committed definition alone) ---" \
    | tee -a "$WORKDIR/summary.txt"
  PF_RUNS_KEEP=0 "$REPO_ROOT/tests/e2e/run_document.sh" \
      --problem "$WORKDIR/app/results_upd.problem.json" \
      --source-root "$WORKDIR/app" \
      --domain "$DOMAIN" --inforepo-port "$INFOREPO_PORT" --timeout "$TIMEOUT" \
      --workdir "$WORKDIR/twin" --keep \
    > "$WORKDIR/twin.log" 2>&1
  printf '%s\n' "$?" > "$WORKDIR/twin_exit_code"
  echo "  twin: exit $(cat "$WORKDIR/twin_exit_code")" | tee -a "$WORKDIR/summary.txt"
  RUN_END=$(date +%s)
  ELAPSED=$((RUN_END - RUN_START))
fi

# The stale lane's verdict -- exit 8, the Register's
# record naming the service, the client's record counting it.
if [ -n "$STALE_SERVICE" ]; then
  echo "--- asserting (stale) ---" | tee -a "$WORKDIR/summary.txt"
  stale_fails=0
  stale_verdict() { echo "$1" | tee -a "$WORKDIR/summary.txt"; case "$1" in FAIL*) stale_fails=$((stale_fails + 1)) ;; esac; }
  if [ "$APP_EXIT_CODE" = 8 ]; then stale_verdict "PASS  app exit: 8"; else stale_verdict "FAIL  app exit: '$APP_EXIT_CODE' (expected 8)"; fi
  if /usr/bin/grep -aq 'liveness window in effect' "$WORKDIR/app.err"; then stale_verdict "PASS  shortfall report printed"
  else stale_verdict "FAIL  no shortfall report"; fi
  stale_reg="$(/usr/bin/grep -a -h 'registry.liveness_excluded' "$WORKDIR/reg.out" "$WORKDIR/reg.err" 2>/dev/null | head -1)"
  if printf '%s' "$stale_reg" | /usr/bin/grep -qE "excluded=1; excluded_service_ids=$stale_id;"; then
    stale_verdict "PASS  registry.liveness_excluded names $stale_id"
  else stale_verdict "FAIL  no registry.liveness_excluded naming $stale_id"; fi
  stale_app="$(/usr/bin/grep -a -h 'client.services_unavailable' "$WORKDIR/app.err" 2>/dev/null | head -1)"
  if printf '%s' "$stale_app" | /usr/bin/grep -qE 'liveness_excluded=1;'; then
    stale_verdict "PASS  client.services_unavailable liveness_excluded=1"
  else stale_verdict "FAIL  no client.services_unavailable with liveness_excluded=1"; fi
  echo "NOTE  reg: ${stale_reg:-none}" | cut -c1-400 | tee -a "$WORKDIR/summary.txt"
  echo "NOTE  app: ${stale_app:-none}" | cut -c1-400 | tee -a "$WORKDIR/summary.txt"
  if [ "$stale_fails" != 0 ]; then
    echo "RESULT: FAIL ($LANE, ${ELAPSED}s) -- workdir retained: $WORKDIR" | tee -a "$WORKDIR/summary.txt" >&2
    exit 1
  fi
  echo "RESULT: PASS ($LANE, ${ELAPSED}s)" | tee -a "$WORKDIR/summary.txt"
  if [ "$KEEP" = 1 ]; then echo "workdir retained: $WORKDIR"
  else echo "removing workdir (pass --keep to retain): $WORKDIR"; pf_lib_remove_workdir "$WORKDIR" "${WORKDIR_SUPPLIED:-0}"; fi
  exit 0
fi

# The --update-doc lane's verdict is exec_update_verdict,
# in place of assert_resource_update.sh (whose checks are the robot A
# revision's).
if [ -n "$UPDATE_DOC" ]; then
  echo "--- asserting ---" | tee -a "$WORKDIR/summary.txt"
  exec_update_verdict 2>&1 | tee -a "$WORKDIR/summary.txt"
  if [ "${PIPESTATUS[0]}" != 0 ]; then
    echo "RESULT: FAIL ($LANE, ${ELAPSED}s) -- workdir retained: $WORKDIR" \
      | tee -a "$WORKDIR/summary.txt" >&2
    exit 1
  fi
  echo "RESULT: PASS ($LANE, ${ELAPSED}s)" | tee -a "$WORKDIR/summary.txt"
  if [ "$KEEP" = 1 ]; then
    echo "workdir retained: $WORKDIR"
  else
    echo "removing workdir (pass --keep to retain): $WORKDIR"
    pf_lib_remove_workdir "$WORKDIR" "${WORKDIR_SUPPLIED:-0}"
  fi
  exit 0
fi

echo "--- asserting ---" | tee -a "$WORKDIR/summary.txt"
if [ "$UPDATE_LANE" = 1 ]; then
  "$REPO_ROOT/tests/e2e/assert_resource_update.sh" "$WORKDIR" "$ORACLE" 2>&1 \
    | tee -a "$WORKDIR/summary.txt"
elif [ -n "$DEGRADE" ]; then
  "$REPO_ROOT/tests/e2e/assert_resource.sh" "$WORKDIR" degrade "$DEGRADE" 2>&1 \
    | tee -a "$WORKDIR/summary.txt"
elif [ -n "$KILL_AFTER_FIRST_CUT" ]; then
  "$REPO_ROOT/tests/e2e/assert_resource_killed.sh" "$WORKDIR" 2>&1 \
    | tee -a "$WORKDIR/summary.txt"
else
  "$REPO_ROOT/tests/e2e/assert_resource.sh" "$WORKDIR" strict 2>&1 \
    | tee -a "$WORKDIR/summary.txt"
fi
ASSERT_RC="${PIPESTATUS[0]}"
if [ "$RESTART_REGISTER" = 1 ] || [ -n "$RESTART_SERVICE" ]; then
  restart_verdict 2>&1 | tee -a "$WORKDIR/summary.txt"
  [ "${PIPESTATUS[0]}" = 0 ] || ASSERT_RC=1
fi
if [ -n "$BETWEEN_CAMPAIGNS" ]; then
  between_verdict 2>&1 | tee -a "$WORKDIR/summary.txt"
  [ "${PIPESTATUS[0]}" = 0 ] || ASSERT_RC=1
fi
# The wrap lane's own verdict beside the between lane's.
if [ -n "$ALLOCATION_WRAP" ]; then
  "$REPO_ROOT/tests/e2e/assert_resource_wrap.sh" "$WORKDIR" "$ORACLE" 2>&1 | tee -a "$WORKDIR/summary.txt"
  [ "${PIPESTATUS[0]}" = 0 ] || ASSERT_RC=1
fi
if [ "$EXTRA_SUBMISSIONS" -gt 0 ] && [ -n "$STOP_TARGET" ]; then
  echo "burst wall clock: $(( $(date +%s) - RUN_START ))s" | tee -a "$WORKDIR/summary.txt"
  stop_robot_verdict 2>&1 | tee -a "$WORKDIR/summary.txt"
  [ "${PIPESTATUS[0]}" = 0 ] || ASSERT_RC=1
elif [ "$EXTRA_SUBMISSIONS" -gt 0 ] && [ -n "$UPDATE_DURING_PAUSE" ]; then
  echo "burst wall clock: $(( $(date +%s) - RUN_START ))s" | tee -a "$WORKDIR/summary.txt"
  update_refused_verdict 2>&1 | tee -a "$WORKDIR/summary.txt"
  [ "${PIPESTATUS[0]}" = 0 ] || ASSERT_RC=1
elif [ "$EXTRA_SUBMISSIONS" -gt 0 ]; then
  echo "burst wall clock: $(( $(date +%s) - RUN_START ))s" | tee -a "$WORKDIR/summary.txt"
  "$REPO_ROOT/tests/e2e/assert_resource_burst.sh" "$WORKDIR" "$ORACLE" ${EXTRA_ORACLE:+"$EXTRA_ORACLE"} 2>&1 \
    | tee -a "$WORKDIR/summary.txt"
  [ "${PIPESTATUS[0]}" = 0 ] || ASSERT_RC=1
fi

if [ "$ASSERT_RC" != 0 ]; then
  echo "RESULT: FAIL ($LANE, ${ELAPSED}s) -- workdir retained: $WORKDIR" \
    | tee -a "$WORKDIR/summary.txt" >&2
  exit 1
fi

echo "RESULT: PASS ($LANE, ${ELAPSED}s)" | tee -a "$WORKDIR/summary.txt"
if [ "$KEEP" = 1 ]; then
  echo "workdir retained: $WORKDIR"
else
  echo "removing workdir (pass --keep to retain): $WORKDIR"
  pf_lib_remove_workdir "$WORKDIR" "${WORKDIR_SUPPLIED:-0}"
fi
exit 0
