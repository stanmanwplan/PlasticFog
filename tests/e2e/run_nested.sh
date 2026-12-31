#!/usr/bin/env bash
#
# run_nested.sh -- the NESTED submission lane (scenario pf003m).
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# WHAT THIS IS, AND WHY IT IS NOT run_generalized.sh WITH A FLAG.
#
# Every other lane in this harness runs a FLAT topology: one master, N leaf
# subproblems, one level of pricing. This one runs a MID -- a node that is a
# subproblem to its parent and a master to its own children at the same time --
# and that changes the constellation's shape, not just its data:
#
#     app --> ovr --> plant (RMP service 1038)              level 0
#                       |                 |
#                       v                 v
#                 L (Sub 10058)     M (RMP service 1048)    level 1
#                                     |            |
#                                     v            v
#                              C1 (Sub 10048)  C2 (Sub 10038)  level 2
#
# TWO RMP services, not one; three subproblem services under two different
# masters; and one service (1048) that holds both halves of M, which the v1
# one-service rule requires because the two halves share a single inner model.
# The staging, the launch order and the assertions all differ from the flat
# lanes for that reason, so this is its own harness rather than a mode of
# another one -- the same judgement run_generalized.sh records about
# run_scenario.sh.
#
# THE ORACLE IS INDEPENDENT. 5.0, from tests/fixtures/pf003m/Pf_003_mono.zpl --
# the hand-flattened monolith, solved with the vendored SYMPHONY binary and
# cross-checked with cbc, and reproduced by hand enumeration in
# docs/design/mid_node_runtime.md section 4b. The optimum is unique
# (M = m2, L = l2) and is strictly worse than the sum of the independent
# per-child minima, so a run that failed to coordinate could not reach it.
#
# WHY THE PARTICIPATION CHECKS ARE THE POINT. DIP prices an
# unanswered block locally with its internal CBC fallback, and that fallback
# reproduces the known-good objective exactly. A correct 5.0 is therefore NOT
# evidence that anything is distributed, and at a mid it is not even evidence
# that the mid ran an inner campaign: a mid whose upward face never came up
# would simply never answer, and the root would price its block locally and
# still report 5.0. So this lane asserts the traffic at both levels, and
# asserts it as EQUALITY per boundary -- each of the root's two children
# answered exactly as many times as the root asked, and each of the mid's two
# children answered exactly as many times as the mid asked.
#
# Usage:
#   tests/e2e/run_nested.sh                        # domain 250, port 12350
#   tests/e2e/run_nested.sh --keep
#
# Exit status: 0 PASS, 1 FAIL, 2 usage error.

# Deliberately no `set -e`: every failure path must reach the teardown trap.
set -uo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
. "$REPO_ROOT/tests/e2e/lib.sh"

BUILD_DIR="${PF_BUILD_DIR:-$REPO_ROOT/build}"

SCENARIO="pf003m"
FIXTURE_DIR="$REPO_ROOT/tests/fixtures/pf003m"
PROBLEM_DEF="Pf_003.problem.json"

DOMAIN=250
INFOREPO_PORT=12350
TIMEOUT=300
WORKDIR=""
KEEP=0

# 0 = the plain nested lane. 1 or 2 = the CONTROL-PLANE scenario
# which drives pf_App --command against the live constellation.
COMMAND_VARIANT=0

# 1 = the SPOT-UPDATE lane pf003m-upd.
UPDATE_LANE=0
# With --update-lane, the update document the lane
# applies in place of update_c2.json. Empty: update_c2.json.
UPDATE_DOC=""
# With --update-lane, `pf_App --command start` at the root
# against the update's snapshot, after solve 1 and before the negative
# controls; the root's next results line is awaited. 0 = off.
START_AFTER_UPDATE=0

# 1 = the RETURN-SCOPES lane pf003m-scopes. Same constellation,
# same models, same oracle; the ONLY change is that
# execution.results.returnScopes names the mid as well as "overall", so the mid
# publishes its own envelope and the application lands it in the results
# document's nodeResults array. Because the fixture differs from the plain one
# in exactly that field, anything this lane sees and the plain lane does not is
# attributable to per-master return and to nothing else.
SCOPES_LANE=0

#---------------------------------------------------------------------------
# 1 = the MIXED lane pf005x -- THE FACTORY SHAPE.
#
# WHY THIS LIVES IN run_nested.sh AND NOT IN A SIBLING.
#
# run_resource.sh records the standing rule: a different SHAPE gets its own
# harness. pf005x is not a different shape. It is the identical constellation
# this script already stages -- nine processes, two RMP services, three
# subproblem services, the same explicit service ids (root 1038, mid 1048, and
# 10058/10048/10038 below), one mid in the middle -- and the only thing that
# differs is which paradigm that mid drives DOWNWARD.
#
# That is exactly the fact the composition invariant says nobody above the mid
# should have to care about. A harness that needed its own staging, its own
# launch order and its own service map because a child three levels down
# solves by cuts instead of by columns would be evidence AGAINST the invariant.
# Reusing this one is the harness-level statement of it, and the only things
# the flag actually changes are the fixture directory, the root model source,
# and the asserter.
#---------------------------------------------------------------------------
MIXED_LANE=0

# The mixed lane's fault injection: the name of a robot to kill before the
# solve, or empty. Only robot_r1 is used by the pf005x-degrade lane.
MIXED_DEGRADE=""

# The degraded lane's reply deadline, applied as an `env` prefix on each
# service exactly as run_scenario.sh and run_resource.sh apply it. The DEFAULT
# deadline outlasts the app's own --wait, so a dead child would produce a
# results timeout (exit 3) instead of the Abort the failure rule specifies --
# measured, not assumed.
MIXED_DEGRADE_TIMEOUT=20

#---------------------------------------------------------------------------
# THE NESTED FAULT MATRIX -- pf003m with a failure UNDER the mid.
#
# A flat fault lane injects at a leaf of the ROOT. This one
# injects at a leaf of the MID, which is the case a nested topology adds and a
# flat one cannot express: the failure has to be resolved TWICE, once by the
# mid for its own child and once by the root for the mid, and the two decisions
# are independent.
#
# PRE-SOLVE ONLY, AND THE REASON IS MEASURED RATHER THAN PREFERRED. The
# alternative mode kills the victim once it has published its first reply, and
# on this fixture the batch pricing path outruns that window -- the campaign is
# over before the kill lands. tests/e2e/README.md records the same timing for
# the flat degraded lane, and it holds here too. So the mode is
# set at pre-solve and stated here rather than offered as a choice that only
# ever has one safe value.
#
# NESTED_DEGRADE_POLICY selects which half of the matrix runs:
#
#   substitute  the mid's default. M substitutes C1, the campaign completes,
#               and the substitution must land in the ROOT's document at the
#               path that names it as having happened under M.
#   abort       M aborts on C1, and the ROOT is configured to abort on M. The
#               app exits 9 and the status is path-scoped.
#
# Both are delivered through PF_SUBPROB_POLICY_<serviceId>, which is the REAL
# precedence chain's environment level -- pf003m states no onMissingSubproblem
# on any boundary, so no attribute outranks it. A lane that set the policy some
# other way would be testing a mechanism the runtime does not use.
NESTED_DEGRADE=""
NESTED_DEGRADE_MODE="pre-solve"
NESTED_DEGRADE_POLICY="substitute"

# The ROOT's reply deadline on a fault lane.
#
# DEFAULTS SHORT, and is lengthened only where the root is genuinely waiting for
# a mid that is alive and working. On every other fault lane the mid is going to
# abort and never answer, so a long root deadline does not help it -- it simply
# pushes the root's own resolution past the application's --wait and turns a
# clean exit into a results timeout. Measured: with 120s here the pf005x-degrade
# lane went from 25s and green to 126s and exit 3, three times.
ROOT_REPLY_DEADLINE=20

# When the pause is published, relative to the campaign it is meant to affect:
#
#   before-solve  after a completed campaign, before the next one is submitted
#   mid-solve     from a watcher that fires on an OBSERVED PF_MID_INNER_BEGIN
#                 while the campaign is running
#   never         no command at all: the NESTED REUSE CONTROL, two consecutive
#                 campaigns on one constellation. See "THE REUSE CONTROL" below.
#   before-submit L is paused, and its ack observed, BEFORE the campaign
#                 under test is submitted, so the root's first request to it
#                 meets a paused leaf. A lane of its own: no
#                 --command-variant. See "THE PAUSE-BEFORE-SUBMIT LANE".
#
# See "TIMING, MEASURED" below for why before-solve is the default.
PAUSE_WHEN="before-solve"

# Which node before-submit pauses: leaf_l (default -- the root's
# own child) or cell_c1 (the MID's child, from the
# C1 fixtures as they are). Only meaningful with --pause-when before-submit.
PAUSE_TARGET="leaf_l"
PAUSE_TARGET_SET=0
# Seconds the mid-solve pause is held before variant 2's
# resume. Empty = the resume follows the observed pause at once.
PAUSE_HOLD_SECONDS=""
CHAOS_ARG=""
# --service-env SERVICE=VAR=VALUE (repeatable) and --expect-abort CODE.
SERVICE_ENV_ARGS=()
EXPECT_ABORT=""
# --expect-window-exhausted, the verdict of a
# master whose share of the window runs out in the 5 s hold
# shape. Empty = off.
EXPECT_WINDOW_EXHAUSTED=""
# Milliseconds after campaign 1's submission is observed at
# which application 1 is sent SIGTERM (a client that leaves while its campaign
# runs). Empty = off: campaign 1 is awaited.
APP1_KILL_AFTER_MS=""
# A resume of the paused target issued this many ms after
# campaign 2 is launched, whatever the target (distinct from the before-submit resume
# after convergence). Empty = off: the mode's own gate decides.
RESUME_AFTER_MS=""
# The campaigns' window -- pf_App --wait, which overrides the
# document's execution.results.waitSeconds and is stamped on every master as
# pf.results.waitSeconds -- apart from --timeout, which keeps bounding the
# runner's own waits. Empty = --timeout.
WINDOW_SECONDS=""
# An update document applied DURING a master's hold of
# campaign 2 (--pause-target line_m or plant with --pause-hold-seconds),
# against campaign 2's snapshot; after campaign 2 the definition the update
# committed is submitted as campaign 3. Empty = off.
UPDATE_DURING_HOLD=""
ROOT_UPDATE_VERDICT=""
# With --update-during-hold, the service id the mid
# must report retained (PF_READINESS_RETAINED ... retained_child=<id>) and the
# one it must not (the child the update republished). Empty = off.
EXPECT_RETAINED=""
EXPECT_BOUNDS=""
EXPECT_REPUBLISHED=""
# A control command document (a patch) issued DURING a
# master's hold of campaign 2 (--pause-target line_m or plant with
# --pause-hold-seconds), against campaign 2's snapshot; after campaign 2 the
# definition is submitted again as campaign 3 (a new campaign token). Empty =
# off.
COMMAND_DURING_HOLD=""
# THE STOP LANE. --stop NAME (cell_c1, the mid's
# child, or line_m, the mid) with --pause-when before-submit --pause-target
# plant --pause-hold-seconds N: while the root holds campaign 2 at its first
# round head -- every child has adopted, no request has gone out -- a `stop`
# aimed at NAME (cmd_HALT on the wire), written into the workdir from the
# lane's own ids as its pause documents are, against campaign 2's snapshot;
# then the resume, campaign 2 awaited, and the definition again as campaign 3
# (the next submission finds an ordinary node). --stop-policy P: substitute
# (the default) or abort -- C1's policy at the mid, through
# PF_SUBPROB_POLICY_<id> as --degrade-policy delivers it. The verdict is the
# one stop_verdict states. Empty = off.
STOP_TARGET=""
STOP_POLICY="substitute"
# With --pause-target line_m or plant and
# --pause-hold-seconds, N further submissions of the definition -- campaigns 3
# to N+2 -- issued one after another while the master holds campaign 2 (THE
# MODULE BURST), each awaited in turn after campaign 2. 0 = off.
EXTRA_SUBMISSIONS=0
# With --extra-submissions, the extra submissions are
# of FILE (staged into app/ from its own directory, with each model file it
# names) where it is given; of the lane's own definition where not.
EXTRA_DEFINITION=""
# `pf_App --command start` at the root (plant) against
# campaign 1's OWN snapshot. Without --update-lane: one campaign, then the
# start (THE START LANE); with --update-lane: after solve 1 and its update,
# beside --start-after-update's start against the update's snapshot.
# `update` is --start-after-update. Empty = off.
START_AGAINST=""
# With --update-lane --start-against submission, after the
# start: pf_App --command request_results against campaign 1's own snapshot,
# addressed to the root (plant), and the verdict that it is served (exit 0,
# the entry appended to results1.json's nodeResults[]). 0 = off.
REQUEST_RESULTS_AFTER_START=0
# With --update-lane --start-against
# submission, the start is EXPECTED REFUSED by the root (command.start_after_update)
# -- at st_COMPLETED (`completed`, after a selective update) or at st_READY
# (`ready`, after an update of the root): the runner does not wait for a
# result of the start, only for the root's refusal line, and the verdict
# gains THE REFUSED START (start_refused_verdict). Empty = off.
EXPECT_START_REFUSED=""
# --command request_results runs one campaign and then asks
# for its results (THE REQUEST-RESULTS LANE). --return-scopes names the nodes
# (comma-separated) added to the staged definition's returnScopes and
# addressed by the command; empty = the root, plant. --twice asks twice.
COMMAND_VERB=""
RETURN_SCOPES=""
COMMAND_TWICE=0
COMMAND_WAIT=10

# The oracle and the participation equalities live in assert_nested.sh, so
# that a preserved workdir can be re-asserted without this harness.
#
# Services that publish cmd_REGISTER, in launch order. rmp2 is M.
REGISTRANTS=(ovr rmp rmp2 sub1 sub2 sub3)
REGISTER_MARK="$PF_LIB_REGISTER_ACK_MARK"

# M's service id. The fixture places both of M's halves here, and the lane
# rewrites the staged rmp2 directory's id file to match.
MID_SERVICE_ID=1048
# The root's (plant's) service id, from the tracked rmp/.
ROOT_SERVICE_ID=1038

# The mid's own narration, spelled here as well as in assert_nested.sh because
# the command scenario GATES on it: nothing in that scenario waits on a clock,
# so the marker has to be readable by the harness and not only by the asserter.
MID_CAMPAIGN_MARK="PF_MID_INNER_BEGIN"

# cell_c1's service id, from the fixture's explicit placement. The command
# scenario pauses this node.
CELL_C1_ID=10048

# Robot R1's service id in the pf005x fixture. It is deliberately the SAME id
# cell_c1 carries in pf003m: the two fixtures place the same nine processes at
# the same ids, so the staging and the launch map are shared and only the
# models behind them differ.
ROBOT_R1_ID=10048

usage() {
  cat >&2 <<'USAGE'
Usage: run_nested.sh [options]

  --domain N               DDS domain id                    (default 250)
  --inforepo-port P        DCPSInfoRepo TCP port            (default 12350)
  --timeout S              Seconds to wait for the campaign (default 300)
  --workdir DIR            Staging directory                (default tests/e2e/.runs/<UTC>-pf003m)
  --keep                   Retain the workdir on success (always retained on failure)
  --command-variant N      Run the CONTROL-PLANE scenario instead of the plain
                           lane. 1 = pause -> substitute; 2 = pause, then resume
                           -> re-inclusion. Both also run the two negative
                           controls. See "THE COMMAND SCENARIO" below.
  --degrade NAME           Fault injection UNDER THE MID (N6 Task 5). NAME is C1.
                           Runs the constellation with a 20s subproblem reply
                           deadline and SIGKILLs C1 before the solve starts, so
                           the mid must resolve a missing child of its own and
                           the root must then resolve the mid.
  --degrade-mode MODE      pre-solve only. Offered so the invocation reads like
                           run_scenario.sh's, and rejected for any other value:
                           the batch pricing path outruns a first-reply kill on
                           this fixture. See the header.
  --degrade-policy P       substitute (default) or abort. substitute exercises
                           the mid's default resolution and asserts the
                           substitution lands at the right path in the ROOT's
                           document with the oracle intact; abort configures the
                           mid to abort on C1 AND the root to abort on M, and
                           asserts app exit 9 with a path-scoped status.
  --mixed-lane             Run the MIXED lane pf005x (N6 Task 4) -- THE FACTORY
                           SHAPE: a price-directed root over a resource-directed
                           mid with pure-feasibility recourse. Same nine-process
                           constellation and the same service ids as pf003m; only
                           the fixture and the asserter change. Oracle 5.0.
  --mixed-degrade NAME     With --mixed-lane, kill NAME (robot_r1) before the
                           solve so the mid's Benders loop loses a child. The
                           mid must Abort -- Substitute is invalid for a resource
                           child -- and the ROOT must resolve block M by its own
                           configured policy. Lane pf005x-degrade.
  --scopes-lane            Run the RETURN-SCOPES lane pf003m-scopes (N6 Task 2)
                           instead of the plain lane: the same nested
                           constellation submitted from Pf_003_scopes.problem.json,
                           whose returnScopes names the mid line_m as well as
                           "overall". Asserts that the mid published its own
                           envelope scoped node:line_m and that it arrived in
                           the results document's nodeResults array, with the
                           overall answer unchanged at 5.0.
  --update-lane            Run the SPOT-UPDATE lane pf003m-upd (N4 Task 4)
                           instead of the plain lane: one constellation, two
                           solves, a pf.problem_update.v1 applied between them
                           against the RUNNING first solve.
  --update-doc FILE        update1 (R4), with --update-lane: apply FILE in
                           place of update_c2.json (the lane's assertions are
                           update_c2.json's; a measurement option).
  --start-after-update     pause1 (R5), with --update-lane: after solve 1, issue
                           pf_App --command start at the root (plant) against
                           the update's snapshot, await the root's next
                           results line (bounded by the window + 30 s), then
                           continue as the lane does. NOTE lines report what
                           the command and every service did; a measurement
                           option.
  --pause-when WHEN        before-solve (default), mid-solve, never, or
                           before-submit. Only before-solve is deterministic at
                           this fixture's timescale; see the measured timings in
                           the header comment. `never` issues no command at all
                           and runs the NESTED REUSE CONTROL instead: two
                           consecutive campaigns on one constellation, both
                           asserted. `before-submit` is its own lane
                           (pf003m-pause-before-submit, no --command-variant):
                           L is paused BEFORE the campaign under test is
                           submitted, so a live request meets a paused leaf.
  --pause-target NODE      before-submit only: leaf_l (default; the root's own
                           child, lane pf003m-pause-before-submit) or cell_c1
                           (the mid's child, lane pf003m-pause-before-submit-c1;
                           its verdict reads the MID's stream); results1: or a
                           MASTER, line_m (the mid) or plant (the root), held in
                           its own pause loop (the master verdict). Any other
                           value is refused.
  --pause-hold-seconds N   mid-solve with --command-variant 2: hold the pause N
                           whole seconds after it is observed, then resume
                           (default: resume at once). results1: also
                           before-submit with --pause-target line_m or plant:
                           hold N seconds after the master says it is paused at
                           a round boundary of campaign 2, then resume.
  --resume-after-ms N      results1: before-submit only: issue the resume of the
                           paused target N ms after campaign 2 is launched,
                           mid-campaign, instead of on the mode's own gate.
  --window-seconds N       results1: the campaigns' window, pf_App --wait N (it
                           overrides the document's waitSeconds and is stamped
                           on every master as pf.results.waitSeconds); the
                           runner's own waits keep --timeout.
  --update-during-hold FILE
                           pause1 (R4): with --pause-target line_m or plant and
                           --pause-hold-seconds: while the master holds
                           campaign 2, apply FILE (pf_App --update) against
                           campaign 2's snapshot; after campaign 2, submit the
                           definition the update committed as campaign 3.
                           NOTE lines report the leaves' and the mid's
                           adoption lines, the pricing.foreign_submission
                           records and campaign 3's result.
  --expect-retained ID     close2a (update1 R6), with --update-during-hold: the
                           verdict also requires the mid's
                           PF_READINESS_RETAINED line naming retained_child=ID.
  --expect-republished ID  close2a (update1 R6), with --update-during-hold: the
                           verdict also requires that no PF_READINESS_RETAINED
                           line names retained_child=ID (the child the update
                           republished).
  --command-during-hold FILE
                           patch1 (R2): with --pause-target line_m or plant and
                           --pause-hold-seconds, without --update-during-hold:
                           while the master holds campaign 2, pf_App --command
                           FILE against campaign 2's snapshot (cmd_patch_hold.*);
                           after campaign 2, the definition again as campaign
                           3. Its verdict: the command exit 0 and the root's
                           state.rmp_patched during the hold, the root's waits
                           after the resume taking the patch (limit_source=patch),
                           campaigns 2 and 3 optimal as campaign 1, campaign 3's
                           waits without it (the token scope).
  --root-update-verdict    update2b (U-3): with --update-during-hold and
                           --pause-target plant: the verdict of an update that
                           republishes the root and the mid (limits2b: the
                           document's time limit reaches both; in place of update2's
                           mid verdict): the root adopted it after its resume
                           and before campaign 3,
                           carried campaign 2's price iteration into it
                           (PF_ROOT_ITER_CARRIED), and nothing was dropped stale.
  --stop NAME              notify2b (19.B42): with --pause-target plant and
                           --pause-hold-seconds: a `stop` aimed at NAME
                           (cell_c1, line_m or plant, the root itself) while the
                           root holds campaign 2, after every child adopted it
                           and before any request; then the resume, and the
                           definition again as campaign 3. The verdict is THE
                           STOP (stop_verdict): a stop of the root ends campaign
                           2 halted, exit 12, at once.
  --stop-policy P          notify2b, with --stop cell_c1: substitute (default;
                           campaign 2 completes without C1, feasible, exit 10,
                           C1's block listed with the cause stopped) or abort
                           (campaign 2 ends halted, exit 12, the diagnostics
                           naming C1).
                           A stopped mid is a mid child, never substituted
                           (B51): --stop line_m ends halted, exit 12.
  --extra-submissions N    seams2 (R2): with --pause-target line_m or plant and
                           --pause-hold-seconds: while the master holds
                           campaign 2, submit the definition N more times
                           (campaigns 3..N+2), each after the previous one's
                           submission is observed; after campaign 2 each is
                           awaited in turn. The verdict is THE MODULE BURST
                           (burst_verdict): every campaign optimal at the
                           oracle, in submission order, no RMP module
                           discarded on any master.
  --extra-definition FILE  admit5 (AG-2 a), with --extra-submissions: the N
                           extra submissions are of FILE; FILE and each model
                           file it names are staged into app/ from FILE's own
                           directory (a name app/ already holds with other
                           bytes is refused).
  --start-against WHICH    seams2 (R5): `submission` -- pf_App --command start
                           at the root (plant) against campaign 1's own
                           snapshot: without --update-lane after one campaign
                           (THE START LANE), with --update-lane after solve 1
                           and its update; `update` is --start-after-update.
                           NOTE lines report what the command and every
                           service did; a measurement option.
  --request-results-after-start
                           admit1 (R2): with --update-lane --start-against
                           submission: after the start, request_results at the
                           root (plant) against campaign 1's own snapshot; the
                           verdict gains that it is served (exit 0 and the
                           entry appended to results1.json's nodeResults[]).
  --expect-start-refused WHERE
                           admit2 (AD-4 b): with --update-lane --start-against
                           submission: the root refuses the start
                           (command.start_after_update) at st_COMPLETED
                           (WHERE=completed) or st_READY (WHERE=ready); the
                           runner waits only for the root's refusal line, not
                           for a result, and the verdict gains THE REFUSED
                           START (the line once, the guard's record, nothing
                           solved after the start, the start's exit 0). Under
                           ready the update's verdict is that of the document
                           the lane ran (--update-doc), not update_c2.json's.
  --command VERB          results1: request_results only -- THE REQUEST-RESULTS
                           LANE: one campaign, then pf_App --command
                           request_results against its snapshot (default the
                           root, plant); asserts exit 0 and the appended
                           nodeResults[] entries.
  --return-scopes LIST     results1, with --command: comma-separated node ids
                           added to the staged definition's returnScopes and
                           addressed by the command instead of plant.
  --twice                  results1, with --command: ask twice; the two replies'
                           degradedBlocks and localBlocks must be equal.
  --command-wait S         results1, with --command: the command's --wait
                           (default 10).
  --chaos SERVICE=SPEC     SEAM-1b: put PF_CHAOS=SPEC on ONE service's launch line
                           (SERVICE: reg | ovr | rmp | rmp2 | sub1 | sub2 | sub3,
                           or, SEAM-1e, app1 | app2: campaign 1's or campaign
                           2's pf_App; results1: cmd_pause | cmd_resume, the
                           command processes), as an `env` prefix, never exported -- the shape of
                           run_engines.sh's option. --pause-when before-submit
                           only; the verdict gains assert_nested_chaos.sh's.
                           docs/design/chaos_mode.md is the contract.
  --service-env SERVICE=VAR=VALUE
                           SEAM-1c: put VAR=VALUE on ONE service's launch line,
                           the shape of --chaos (repeatable). VAR is
                           PF_SUBPROB_REPLY_TIMEOUT_SECONDS, PF_BATCH_PRICING or the
                           configuration key pf.hosting.ready_timeout_s (the
                           readiness window; it reaches that one service as
                           PF_CONFIG), and VALUE whole seconds; anything else
                           is refused (PF_CHAOS goes through --chaos; the
                           retired PF_SUBPROB_READY_TIMEOUT_SECONDS is refused
                           by name). --pause-when before-submit only.
  --expect-bounds FILE=B[,FILE=B...]
                           each named envelope of the lane (app/results1.json,
                           app/results2.json, ...) publishes the bound B TO THE
                           DIGIT (the shortest text that reads back to the same
                           number; '-' when none is published); every envelope's
                           bound is printed whether or not it is asked.
  --expect-abort CODE      SEAM-1c: the lane's verdict is the named abort
                           instead of the solve -- assert_nested_abort.sh:
                           every campaign ends in the abort envelope (app exit
                           9) naming ONLY the --chaos service's node with CODE
                           (transport.children_not_ready or transport.timeout),
                           inside a bounded wall time, with no SIGKILL.
                           Requires --chaos rmp2=... (the mid: the one child in
                           this constellation whose default policy is Abort).
  --expect-window-exhausted  notify1 (update2b Q7), with --pause-when
                           before-submit and --window-seconds: every campaign
                           ends error, app exit 9, and the application
                           RECEIVED transport.window_exhausted naming the mid
                           (subproblem:<mid>), never its own
                           client.results_timeout.
  --app1-kill-after-ms N   ident1 (SY-003): SIGTERM application 1 N ms after
                           its submission is observed (its "Awaiting results"
                           line), then continue at once as the mode does.
                           --pause-when before-submit only. Default off.
                           results1 (ident1 Q3): the verdict is then THE CLIENT
                           LEAVES (client_leaves_verdict; lane
                           pf003m-client-leaves).

Runs the NESTED scenario pf003m against a private 9-process constellation
(1 InfoRepo, 1 Reg, 1 Ovr, 2 RMP, 3 Sub, 1 App) and asserts the solve, the
two-level distributed participation, the mid's per-submission compile count,
and the results envelope the application received.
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
    --command-variant) COMMAND_VARIANT="${2:-}"; shift 2 ;;
    --update-lane)     UPDATE_LANE=1; shift ;;
    --update-doc)      UPDATE_DOC="${2:-}"; shift 2 ;;
    --start-after-update) START_AFTER_UPDATE=1; shift ;;
    --scopes-lane)     SCOPES_LANE=1; shift ;;
    --mixed-lane)      MIXED_LANE=1; shift ;;
    --mixed-degrade)   MIXED_DEGRADE="${2:-}"; shift 2 ;;
    --degrade)         NESTED_DEGRADE="${2:-}"; shift 2 ;;
    --degrade-mode)    NESTED_DEGRADE_MODE="${2:-}"; shift 2 ;;
    --degrade-policy)  NESTED_DEGRADE_POLICY="${2:-}"; shift 2 ;;
    --pause-when)      PAUSE_WHEN="${2:-}"; shift 2 ;;
    --pause-target)    PAUSE_TARGET="${2:-}"; PAUSE_TARGET_SET=1; shift 2 ;;
    --pause-hold-seconds) PAUSE_HOLD_SECONDS="${2:-}"; shift 2 ;;
    --chaos)           CHAOS_ARG="${2:-}"; shift 2 ;;
    --service-env)     SERVICE_ENV_ARGS+=("${2:-}"); shift 2 ;;
    --expect-abort)    EXPECT_ABORT="${2:-}"; shift 2 ;;
    --expect-window-exhausted) EXPECT_WINDOW_EXHAUSTED=1; shift ;;
    --app1-kill-after-ms) APP1_KILL_AFTER_MS="${2:-}"; shift 2 ;;
    --resume-after-ms) RESUME_AFTER_MS="${2:-}"; shift 2 ;;
    --window-seconds)  WINDOW_SECONDS="${2:-}"; shift 2 ;;
    --update-during-hold) UPDATE_DURING_HOLD="${2:-}"; shift 2 ;;
    --expect-retained) EXPECT_RETAINED="${2:-}"; shift 2 ;;   # close2a (update1 R6)
    --expect-bounds)   EXPECT_BOUNDS="${2:-}"; shift 2 ;;
    --expect-republished) EXPECT_REPUBLISHED="${2:-}"; shift 2 ;;   # close2a (update1 R6)
    --command-during-hold) COMMAND_DURING_HOLD="${2:-}"; shift 2 ;;
    --stop)            STOP_TARGET="${2:-}"; shift 2 ;;
    --stop-policy)     STOP_POLICY="${2:-}"; shift 2 ;;
    --root-update-verdict) ROOT_UPDATE_VERDICT=1; shift ;;
    --extra-submissions) EXTRA_SUBMISSIONS="${2:-}"; shift 2 ;;
    --extra-definition) EXTRA_DEFINITION="${2:-}"; shift 2 ;;
    --start-against)   START_AGAINST="${2:-}"; shift 2 ;;
    --request-results-after-start) REQUEST_RESULTS_AFTER_START=1; shift ;;
    --expect-start-refused) EXPECT_START_REFUSED="${2:-}"; shift 2 ;;
    --command)         COMMAND_VERB="${2:-}"; shift 2 ;;
    --return-scopes)   RETURN_SCOPES="${2:-}"; shift 2 ;;
    --twice)           COMMAND_TWICE=1; shift ;;
    --command-wait)    COMMAND_WAIT="${2:-}"; shift 2 ;;
    -h|--help)       usage ;;
    *) echo "run_nested.sh: unknown argument '$1'" >&2; usage ;;
  esac
done

# THE BOUNDS, TO THE DIGIT: every envelope the lane's campaigns wrote (app/results*.json) prints its bestBound as the
# shortest text that reads back to the same number ('-' when none is published); --expect-bounds FILE=B[,FILE=B...]
# gates on the files it names, as the like-for-like lanes' `expect bound` does. Called before every RESULT: PASS.
envelope_bound() {   # <results.json>
  python3 -I -c 'import json, sys
try:
    v = json.load(open(sys.argv[1]))["overall"].get("bestBound")
    print("-" if v is None else (repr(v) if isinstance(v, float) else v))
except Exception:
    print("unread")' "$1" 2>/dev/null || echo unread
}
bounds_gate() {   # <lane name>
  local f b want pin held=1
  for f in "$WORKDIR"/app/results*.json; do
    [ -f "$f" ] || continue
    case "$f" in *.topology.json|*.problem.json) continue ;; esac
    echo "bound $(basename "$f")=$(envelope_bound "$f")" | tee -a "$WORKDIR/summary.txt"
  done
  if [ -n "$EXPECT_BOUNDS" ]; then
    IFS=',' read -ra pins <<< "$EXPECT_BOUNDS"
    for pin in "${pins[@]}"; do
      f="${pin%%=*}"; want="${pin#*=}"
      b="$(envelope_bound "$WORKDIR/app/$f")"
      if [ "$b" = "$want" ]; then echo "PASS  bound $f = $want"; else echo "FAIL  bound $f = $b, asked $want"; held=0; fi
    done
  fi
  if [ "$held" != 1 ]; then
    echo "RESULT: FAIL ($1, ${ELAPSED}s) -- a bound is not the one asked (--expect-bounds) -- workdir(s) retained: $WORKDIR" \
      | tee -a "$WORKDIR/summary.txt" >&2
    return 1
  fi
  return 0
}

# The return-scopes lane submits a DIFFERENT DEFINITION, not the same one with
# a flag. That is the whole design of the lane: the two fixtures differ
# in exactly one field (plus the problem id and its description), so the lane
# compares two documents rather than two code paths.
if [ "$SCOPES_LANE" = 1 ]; then
  PROBLEM_DEF="Pf_003_scopes.problem.json"
fi

# The mixed lane points every fixture-derived name at pf005x. Nothing about the
# constellation itself moves -- see the MIXED_LANE header comment.
ROOT_MODEL_SRC="Pf_003.zpl"
if [ "$MIXED_LANE" = 1 ]; then
  SCENARIO="pf005x"
  FIXTURE_DIR="$REPO_ROOT/tests/fixtures/pf005x"
  PROBLEM_DEF="Pf_005x.problem.json"
  ROOT_MODEL_SRC="Pf_005x.zpl"
fi

# Rejected rather than silently coerced: an unknown value used to fall through
# to before-solve, so a misspelt mode reported a run it did not make.
case "$PAUSE_WHEN" in
  before-solve|mid-solve|never|before-submit) ;;
  *) echo "run_nested.sh: --pause-when must be before-solve, mid-solve, never or before-submit" >&2; usage ;;
esac
if [ "$PAUSE_WHEN" = "before-submit" ] && [ "$COMMAND_VARIANT" != 0 ]; then
  echo "run_nested.sh: --pause-when before-submit is its own lane; it takes no --command-variant" >&2
  usage
fi
# Refused, not ignored: an ignored target would run leaf_l and report it as
# whatever is asked for.
case "$PAUSE_TARGET" in
  leaf_l|cell_c1|line_m|plant) ;;
  *) echo "run_nested.sh: --pause-target must be leaf_l, cell_c1, line_m or plant" >&2; usage ;;
esac
if [ "$PAUSE_TARGET_SET" = 1 ] && [ "$PAUSE_WHEN" != "before-submit" ]; then
  echo "run_nested.sh: --pause-target is a --pause-when before-submit option" >&2
  usage
fi
if [ -n "$PAUSE_HOLD_SECONDS" ]; then
  case "$PAUSE_HOLD_SECONDS" in
    *[!0-9]*) echo "run_nested.sh: --pause-hold-seconds wants whole seconds, got '$PAUSE_HOLD_SECONDS'" >&2; usage ;;
  esac
  if { [ "$PAUSE_WHEN" != "mid-solve" ] || [ "$COMMAND_VARIANT" != 2 ]; } \
     && ! { [ "$PAUSE_WHEN" = "before-submit" ] && { [ "$PAUSE_TARGET" = line_m ] || [ "$PAUSE_TARGET" = plant ]; }; }; then
    echo "run_nested.sh: --pause-hold-seconds is a --pause-when mid-solve --command-variant 2 option, or before-submit with --pause-target line_m or plant" >&2
    usage
  fi
fi
# Options refused outside their modes.
if [ -n "$RESUME_AFTER_MS" ]; then
  if ! [[ "$RESUME_AFTER_MS" =~ ^[0-9]+$ ]]; then
    echo "run_nested.sh: --resume-after-ms wants whole milliseconds, got '$RESUME_AFTER_MS'" >&2; usage
  fi
  if [ "$PAUSE_WHEN" != "before-submit" ] || [ -n "$PAUSE_HOLD_SECONDS" ]; then
    echo "run_nested.sh: --resume-after-ms is a --pause-when before-submit option (not with --pause-hold-seconds)" >&2; usage
  fi
fi
if [ -n "$WINDOW_SECONDS" ] && ! [[ "$WINDOW_SECONDS" =~ ^[0-9]+$ ]]; then
  echo "run_nested.sh: --window-seconds wants whole seconds, got '$WINDOW_SECONDS'" >&2; usage
fi
if [ "$START_AFTER_UPDATE" = 1 ] && [ "$UPDATE_LANE" != 1 ]; then
  echo "run_nested.sh: --start-after-update is an --update-lane option" >&2; usage
fi
if [ -n "$UPDATE_DURING_HOLD" ]; then
  if [ "$PAUSE_WHEN" != "before-submit" ] || { [ "$PAUSE_TARGET" != line_m ] && [ "$PAUSE_TARGET" != plant ]; } \
     || [ -z "$PAUSE_HOLD_SECONDS" ]; then
    echo "run_nested.sh: --update-during-hold is a --pause-when before-submit option with --pause-target line_m or plant and --pause-hold-seconds" >&2; usage
  fi
  [ -s "$UPDATE_DURING_HOLD" ] || { echo "run_nested.sh: --update-during-hold: no such document '$UPDATE_DURING_HOLD'" >&2; usage; }
  UPDATE_DURING_HOLD="$(cd "$(dirname "$UPDATE_DURING_HOLD")" && pwd)/$(basename "$UPDATE_DURING_HOLD")"
fi
# The retained/republished pair, service ids, refused
# outside --update-during-hold.
for pair in "--expect-retained:$EXPECT_RETAINED" "--expect-republished:$EXPECT_REPUBLISHED"; do
  value="${pair#*:}"
  [ -n "$value" ] || continue
  if ! [[ "$value" =~ ^[0-9]+$ ]]; then
    echo "run_nested.sh: ${pair%%:*} wants a service id (digits), got '$value'" >&2; usage
  fi
  if [ -z "$UPDATE_DURING_HOLD" ]; then
    echo "run_nested.sh: ${pair%%:*} is an --update-during-hold option" >&2; usage
  fi
done
if [ -n "$COMMAND_DURING_HOLD" ]; then
  if [ "$PAUSE_WHEN" != "before-submit" ] || { [ "$PAUSE_TARGET" != line_m ] && [ "$PAUSE_TARGET" != plant ]; } \
     || [ -z "$PAUSE_HOLD_SECONDS" ] || [ -n "$UPDATE_DURING_HOLD" ]; then
    echo "run_nested.sh: --command-during-hold is a --pause-when before-submit option with --pause-target line_m or plant and --pause-hold-seconds, without --update-during-hold" >&2; usage
  fi
  [ -s "$COMMAND_DURING_HOLD" ] || { echo "run_nested.sh: --command-during-hold: no such document '$COMMAND_DURING_HOLD'" >&2; usage; }
  COMMAND_DURING_HOLD="$(cd "$(dirname "$COMMAND_DURING_HOLD")" && pwd)/$(basename "$COMMAND_DURING_HOLD")"
fi
if [ -n "$STOP_TARGET" ]; then
  case "$STOP_TARGET" in
    cell_c1|line_m|plant) ;;
    *) echo "run_nested.sh: --stop takes cell_c1, line_m or plant" >&2; usage ;;
  esac
  if [ "$PAUSE_WHEN" != "before-submit" ] || [ "$PAUSE_TARGET" != plant ] || [ -z "$PAUSE_HOLD_SECONDS" ] \
     || [ -n "$UPDATE_DURING_HOLD" ] || [ -n "$COMMAND_DURING_HOLD" ] || [ "$EXTRA_SUBMISSIONS" != 0 ]; then
    echo "run_nested.sh: --stop is a --pause-when before-submit option with --pause-target plant and --pause-hold-seconds, without --update-during-hold, --command-during-hold or --extra-submissions" >&2; usage
  fi
fi
case "$STOP_POLICY" in
  substitute|abort) ;;
  *) echo "run_nested.sh: --stop-policy must be substitute or abort" >&2; usage ;;
esac
if [ "$STOP_POLICY" != substitute ] && [ "$STOP_TARGET" != cell_c1 ]; then
  echo "run_nested.sh: --stop-policy is a --stop cell_c1 option" >&2; usage
fi
if [ "$ROOT_UPDATE_VERDICT" = 1 ] && { [ -z "$UPDATE_DURING_HOLD" ] || [ "$PAUSE_TARGET" != plant ]; }; then
  echo "run_nested.sh: --root-update-verdict is an --update-during-hold option with --pause-target plant" >&2; usage
fi
if ! [[ "$EXTRA_SUBMISSIONS" =~ ^[0-9]+$ ]]; then
  echo "run_nested.sh: --extra-submissions wants a whole number, got '$EXTRA_SUBMISSIONS'" >&2; usage
fi
if [ "$EXTRA_SUBMISSIONS" -gt 0 ]; then
  if [ "$PAUSE_WHEN" != "before-submit" ] || { [ "$PAUSE_TARGET" != line_m ] && [ "$PAUSE_TARGET" != plant ]; } \
     || [ -z "$PAUSE_HOLD_SECONDS" ] || [ -n "$UPDATE_DURING_HOLD" ]; then
    echo "run_nested.sh: --extra-submissions is a --pause-when before-submit option with --pause-target line_m or plant and --pause-hold-seconds, without --update-during-hold" >&2; usage
  fi
fi
if [ -n "$EXTRA_DEFINITION" ]; then
  [ "$EXTRA_SUBMISSIONS" -gt 0 ] || { echo "run_nested.sh: --extra-definition is an --extra-submissions option" >&2; usage; }
  [ -s "$EXTRA_DEFINITION" ] || { echo "run_nested.sh: --extra-definition: no such document '$EXTRA_DEFINITION'" >&2; usage; }
  EXTRA_DEFINITION="$(cd "$(dirname "$EXTRA_DEFINITION")" && pwd)/$(basename "$EXTRA_DEFINITION")"
fi
if [ "$REQUEST_RESULTS_AFTER_START" = 1 ] && { [ "$UPDATE_LANE" != 1 ] || [ "$START_AGAINST" != submission ]; }; then
  echo "run_nested.sh: --request-results-after-start is an --update-lane --start-against submission option" >&2; usage
fi
case "$EXPECT_START_REFUSED" in
  "") ;;
  completed|ready)
    if [ "$UPDATE_LANE" != 1 ] || [ "$START_AGAINST" != submission ]; then
      echo "run_nested.sh: --expect-start-refused is an --update-lane --start-against submission option" >&2; usage
    fi ;;
  *) echo "run_nested.sh: --expect-start-refused takes completed or ready, got '$EXPECT_START_REFUSED'" >&2; usage ;;
esac
case "$START_AGAINST" in
  "") ;;
  update)
    [ "$UPDATE_LANE" = 1 ] || { echo "run_nested.sh: --start-against update is an --update-lane option" >&2; usage; }
    START_AFTER_UPDATE=1; START_AGAINST="" ;;
  submission)
    if [ "$UPDATE_LANE" != 1 ] && { [ "$PAUSE_WHEN" != "before-solve" ] || [ "$COMMAND_VARIANT" != 0 ] \
         || [ -n "$COMMAND_VERB" ] || [ "$SCOPES_LANE" = 1 ] || [ "$MIXED_LANE" = 1 ] || [ -n "$NESTED_DEGRADE" ]; }; then
      echo "run_nested.sh: --start-against submission is its own lane (or an --update-lane option); it takes no other mode" >&2; usage
    fi ;;
  *) echo "run_nested.sh: --start-against takes submission or update, got '$START_AGAINST'" >&2; usage ;;
esac
if [ -n "$COMMAND_VERB" ]; then
  if [ "$COMMAND_VERB" != "request_results" ]; then
    echo "run_nested.sh: --command takes request_results" >&2; usage
  fi
  if [ "$PAUSE_WHEN" != "before-solve" ] || [ "$COMMAND_VARIANT" != 0 ]; then
    echo "run_nested.sh: --command is its own lane; it takes no --pause-when or --command-variant" >&2; usage
  fi
  if ! [[ "$COMMAND_WAIT" =~ ^[0-9]+$ ]]; then
    echo "run_nested.sh: --command-wait wants whole seconds, got '$COMMAND_WAIT'" >&2; usage
  fi
elif [ -n "$RETURN_SCOPES" ] || [ "$COMMAND_TWICE" = 1 ]; then
  echo "run_nested.sh: --return-scopes and --twice are --command options" >&2; usage
fi

if [ -n "$MIXED_DEGRADE" ] && [ "$MIXED_LANE" != 1 ]; then
  echo "run_nested.sh: --mixed-degrade requires --mixed-lane" >&2
  usage
fi

# --chaos SERVICE=SPEC. The spec itself is judged by the service,
# which refuses anything it does not define (chaos.invalid_spec); this only
# splits it and refuses a service this runner does not launch, or a lane whose
# verdict does not read the chaos assert.
CHAOS_SERVICE=""
CHAOS_SPEC=""
if [ -n "$CHAOS_ARG" ]; then
  CHAOS_SERVICE="${CHAOS_ARG%%=*}"
  CHAOS_SPEC="${CHAOS_ARG#*=}"
  # app1 and app2 are the two application processes, campaign 1's
  # and campaign 2's (start_campaign's names); the spec rides on that
  # campaign's pf_App launch line.
  case "$CHAOS_SERVICE" in
    reg|ovr|rmp|rmp2|sub1|sub2|sub3|app1|app2|cmd_pause|cmd_resume) ;;
    *) echo "run_nested.sh: --chaos wants SERVICE=SPEC with SERVICE one of reg ovr rmp rmp2 sub1 sub2 sub3 app1 app2 cmd_pause cmd_resume, got '$CHAOS_ARG'" >&2; usage ;;
  esac
  if [ -z "$CHAOS_SPEC" ] || [ "$CHAOS_SPEC" = "$CHAOS_ARG" ]; then
    echo "run_nested.sh: --chaos wants SERVICE=SPEC, got '$CHAOS_ARG'" >&2; usage
  fi
  if [ "$PAUSE_WHEN" != "before-submit" ]; then
    echo "run_nested.sh: --chaos is a --pause-when before-submit option" >&2; usage
  fi
fi

# --service-env SERVICE=VAR=VALUE. Three names and whole numbers,
# nothing else: the reply deadline, the readiness window and PF_BATCH_PRICING (whose 0 a master refuses) are what a
# named-error lane has to place on one service's line; PF_CHAOS has --chaos.
for spec in "${SERVICE_ENV_ARGS[@]}"; do
  svc="${spec%%=*}"
  rest="${spec#*=}"
  var="${rest%%=*}"
  val="${rest#*=}"
  if [ "$rest" = "$spec" ] || [ "$val" = "$rest" ]; then
    echo "run_nested.sh: --service-env wants SERVICE=VAR=VALUE, got '$spec'" >&2; usage
  fi
  case "$svc" in
    reg|ovr|rmp|rmp2|sub1|sub2|sub3) ;;
    *) echo "run_nested.sh: --service-env SERVICE must be one of reg ovr rmp rmp2 sub1 sub2 sub3, got '$spec'" >&2; usage ;;
  esac
  case "$var" in
    PF_SUBPROB_REPLY_TIMEOUT_SECONDS|pf.hosting.ready_timeout_s|PF_BATCH_PRICING) ;;
    PF_SUBPROB_READY_TIMEOUT_SECONDS) echo "run_nested.sh: PF_SUBPROB_READY_TIMEOUT_SECONDS is retired and no service reads it: the readiness window is the key pf.hosting.ready_timeout_s (default 1200); write --service-env $svc=pf.hosting.ready_timeout_s=$val" >&2; usage ;;
    *) echo "run_nested.sh: --service-env VAR must be PF_SUBPROB_REPLY_TIMEOUT_SECONDS, PF_BATCH_PRICING or the key pf.hosting.ready_timeout_s, got '$spec' (PF_CHAOS goes through --chaos)" >&2; usage ;;
  esac
  if ! [[ "$val" =~ ^[0-9]+$ ]]; then
    echo "run_nested.sh: --service-env VALUE must be whole seconds, got '$spec'" >&2; usage
  fi
  if [ "$PAUSE_WHEN" != "before-submit" ]; then
    echo "run_nested.sh: --service-env is a --pause-when before-submit option" >&2; usage
  fi
done

# --expect-abort CODE. The named child is the --chaos service, and it
# must be the mid: in pf003m the mid is the one child whose default policy is
# Abort (mid_default), so a named error for it ends the campaign.
EXPECT_ABORT_CHILD=""
if [ -n "$EXPECT_ABORT" ]; then
  if ! [[ "$EXPECT_ABORT" =~ ^[a-z_]+\.[a-z_]+$ ]]; then
    echo "run_nested.sh: --expect-abort wants an error code (e.g. transport.children_not_ready), got '$EXPECT_ABORT'" >&2; usage
  fi
  if [ "$PAUSE_WHEN" != "before-submit" ] || [ "$CHAOS_SERVICE" != "rmp2" ]; then
    echo "run_nested.sh: --expect-abort is a --pause-when before-submit option and names the --chaos service, which must be rmp2" >&2; usage
  fi
  EXPECT_ABORT_CHILD="$MID_SERVICE_ID"
fi

if [ -n "$EXPECT_WINDOW_EXHAUSTED" ] && { [ "$PAUSE_WHEN" != "before-submit" ] || [ -z "$WINDOW_SECONDS" ]; }; then
  echo "run_nested.sh: --expect-window-exhausted is a --pause-when before-submit option with --window-seconds" >&2; usage
fi

if [ -n "$APP1_KILL_AFTER_MS" ]; then
  if ! [[ "$APP1_KILL_AFTER_MS" =~ ^[0-9]+$ ]]; then
    echo "run_nested.sh: --app1-kill-after-ms wants whole milliseconds, got '$APP1_KILL_AFTER_MS'" >&2; usage
  fi
  if [ "$PAUSE_WHEN" != "before-submit" ]; then
    echo "run_nested.sh: --app1-kill-after-ms is a --pause-when before-submit option" >&2; usage
  fi
fi

if [ -n "$NESTED_DEGRADE" ]; then
  if [ "$NESTED_DEGRADE" != "C1" ]; then
    echo "run_nested.sh: --degrade takes C1 (the only child of the mid this matrix injects at)" >&2
    usage
  fi
  # Rejected rather than silently coerced. A lane that accepted first-reply and
  # then behaved as pre-solve would report a mode it did not run.
  if [ "$NESTED_DEGRADE_MODE" != "pre-solve" ]; then
    echo "run_nested.sh: --degrade-mode must be pre-solve on the nested matrix (the batch path outruns first-reply)" >&2
    usage
  fi
  case "$NESTED_DEGRADE_POLICY" in
    substitute|abort) ;;
    *) echo "run_nested.sh: --degrade-policy must be substitute or abort" >&2; usage ;;
  esac
fi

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

  # HOW EACH SERVICE ENDED. A service that is asked to stop returns 0 from its main; any other status -- 139 a
  # segmentation fault, 134 an abort, 137 the KILL above -- is named here, and the count is the run's record.
  local st abnormal=0
  for i in "${!PIDS[@]}"; do
    st=0; { wait "${PIDS[$i]}"; st=$?; } 2>/dev/null
    # (an application's exit code is its run's verdict and is reported where it exits: not counted here)
    case "${PIDNAMES[$i]}" in app*) continue ;; esac
    if [ "$st" != 0 ] && [ "$st" != 127 ]; then
      abnormal=$((abnormal + 1))
      echo "  exit status $st: ${PIDNAMES[$i]} (pid ${PIDS[$i]})" | tee -a "$WORKDIR/summary.txt"
    fi
  done
  echo "PF_E2E_EXIT services=${#PIDS[@]} abnormal=$abnormal" | tee -a "$WORKDIR/summary.txt"
  [ -n "$INFOREPO_PID" ] && { wait "$INFOREPO_PID"; } 2>/dev/null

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
  echo "workdir(s) retained: $WORKDIR" | tee -a "$WORKDIR/summary.txt" >&2
  exit 1
}

#--------------------------------------------------------------------------
# Stage
#--------------------------------------------------------------------------
RUN_START=$(date +%s)
: > "$WORKDIR/summary.txt"
{
  echo "scenario      : $SCENARIO (nested submission, tests/fixtures/pf003m)"
  echo "domain        : $DOMAIN"
  echo "inforepo port : $INFOREPO_PORT"
  echo "timeout       : ${TIMEOUT}s"
  echo "workdir       : $WORKDIR"
  echo "build dir     : $BUILD_DIR"
  [ -n "$CHAOS_SPEC" ] && echo "chaos         : $CHAOS_SERVICE=$CHAOS_SPEC (on $CHAOS_SERVICE's launch line)"
  echo "repo HEAD     : $(git -C "$REPO_ROOT" rev-parse HEAD)"
  echo "started       : $(date -u +%Y-%m-%dT%H:%M:%SZ)"
} | tee -a "$WORKDIR/summary.txt"

echo "--- staging ---" | tee -a "$WORKDIR/summary.txt"

# rmp2 is staged from the tracked rmp directory and then given M's service id.
# There is no tracked rmp2/: a second RMP service differs from the first ONLY
# in that id, and a second checked-in directory would be a copy that drifts.
for d in app reg ovr rmp sub1 sub2 sub3; do
  rm -rf "${WORKDIR:?}/$d"
  cp -a "$REPO_ROOT/$d" "$WORKDIR/$d" || fail "could not stage $d"
done
rm -rf "${WORKDIR:?}/rmp2"
cp -a "$REPO_ROOT/rmp" "$WORKDIR/rmp2" || fail "could not stage rmp2"
printf '%s\n' "$MID_SERVICE_ID" > "$WORKDIR/rmp2/pf_Rmp_Service_Id.ini" \
  || fail "could not set rmp2's service id"

for d in app reg ovr rmp rmp2 sub1 sub2 sub3; do
  pf_lib_install_binary "$BUILD_DIR/$(pf_lib_binary_for "$d")" "$WORKDIR/$d" \
    || fail "$PF_LIB_INSTALL_ERROR"
  printf '%s\n' "$DOMAIN" > "$WORKDIR/$d/pf_Domain_Id.ini"
done

# The app's --source-root. The fixture's models and data go here, and Pf_003.zpl
# is installed as Pf.zpl: the RMP service hardcodes the Zimpl output basename
# (Pf.tbl / Pf.mps / Pf.block) for the ROOT model, and the definition's
# rmp_master refers to "Pf.zpl" by that name.
#
# M's model is NOT renamed. Its basename travels on the wire in the module's
# own source-file field, so a mid compiles M_rmp.zpl under that name.
cp -f "$FIXTURE_DIR"/*.zpl "$WORKDIR/app/" || fail "could not stage the $SCENARIO models"
cp -f "$FIXTURE_DIR"/*.data "$WORKDIR/app/" || fail "could not stage the $SCENARIO data"
if [ "$MIXED_LANE" != 1 ]; then
  # pf003m's mid runs a block generator and therefore needs its own children's
  # collection under the bare name subprobs.data. A RESOURCE master runs no
  # block generator, so pf005x has no inner/ directory and needs none.
  mkdir -p "$WORKDIR/app/inner"
  cp -f "$FIXTURE_DIR/inner/subprobs.data" "$WORKDIR/app/inner/" \
    || fail "could not stage inner/subprobs.data"
  cp -f "$FIXTURE_DIR"/update_*.json "$WORKDIR/app/" || fail "could not stage the update fixtures"
fi
cp -f "$FIXTURE_DIR/$ROOT_MODEL_SRC" "$WORKDIR/app/Pf.zpl" \
  || fail "could not install $ROOT_MODEL_SRC as app/Pf.zpl"
cp -f "$FIXTURE_DIR/$PROBLEM_DEF" "$WORKDIR/app/" || fail "could not stage $PROBLEM_DEF"
# The extra definition and each model file it names, from its
# own directory; a name app/ already holds is kept when the bytes agree and
# refused when they do not (the lane's own models are never overwritten).
if [ -n "$EXTRA_DEFINITION" ]; then
  for extra_file in "$(basename "$EXTRA_DEFINITION")" $(python3 -c 'import json, sys
models = json.load(open(sys.argv[1]))["resources"]["models"].values()
print("\n".join(sorted({m["source"]["file"] for m in models if m.get("source", {}).get("file")})))' "$EXTRA_DEFINITION"); do
    extra_from="$(dirname "$EXTRA_DEFINITION")/$extra_file"
    [ -f "$extra_from" ] || continue
    if [ -f "$WORKDIR/app/$extra_file" ]; then
      cmp -s "$extra_from" "$WORKDIR/app/$extra_file" \
        || fail "--extra-definition: $extra_file differs from the lane's own app/$extra_file"
    else
      cp -f "$extra_from" "$WORKDIR/app/" || fail "could not stage $extra_file for --extra-definition"
    fi
  done
  echo "  staged the extra definition $(basename "$EXTRA_DEFINITION") (--extra-definition)" | tee -a "$WORKDIR/summary.txt"
fi
# The return scopes, rewritten in the STAGED copy only; the
# fixture is never touched.
if [ -n "$RETURN_SCOPES" ]; then
  python3 - "$WORKDIR/app/$PROBLEM_DEF" "$RETURN_SCOPES" <<'PY' \
    || fail "could not rewrite the staged $PROBLEM_DEF"
import json, sys
path, scopes = sys.argv[1], sys.argv[2]
with open(path) as handle:
    doc = json.load(handle)
doc["execution"]["results"]["returnScopes"] = ["overall"] + [s for s in scopes.split(",") if s]
with open(path, "w") as handle:
    json.dump(doc, handle, indent=2)
    handle.write("\n")
PY
  echo "  staged definition rewritten: returnScopes=overall,$RETURN_SCOPES" | tee -a "$WORKDIR/summary.txt"
fi

echo "  staged 8 directories; rmp2 service id = $MID_SERVICE_ID; installed Pf_003.zpl as app/Pf.zpl; domain=$DOMAIN" \
  | tee -a "$WORKDIR/summary.txt"

mkdir -p "$WORKDIR/stdin"

# The env prefix every service is launched with. `env` alone is a no-op, so
# every existing lane launches byte-for-byte the command it launched before --
# an `env` prefix on each child rather than an export into this shell, exactly
# as run_scenario.sh and run_resource.sh apply it, so a strict run in the same
# shell afterwards is unaffected.
declare -a LAUNCH_ENV=(env)
# The mixed lane's deadline is applied per service too, below: pf005x's root
# is waiting for a mid whose robot is dead, and the same asymmetry applies.
if [ -n "$NESTED_DEGRADE" ]; then
  # THE ROOT'S DEADLINE DEPENDS ON WHAT IT IS WAITING FOR.
  #
  # substitute: the mid is alive and spending ~20s resolving C1, then answers.
  #             The root must outwait that, so 120s.
  # abort:      the mid will NEVER answer. The root's deadline is then the clock
  #             on the whole run, and it has to expire early enough to leave
  #             room for the root to unwind its campaign and publish a terminal
  #             envelope before the application's own --wait runs out. Measured:
  #             at 120s the root aborted correctly and the app still timed out
  #             at 180s with exit 3, reporting "no result" for a run that had a
  #             perfectly good structured cause waiting to be sent.
  # THE ROOT MUST OUTWAIT ITS CHILD IN BOTH VARIANTS, for two different
  # reasons, and the margins differ accordingly.
  #
  #   substitute: the mid is ALIVE and spends ~20s resolving C1 before it
  #               answers normally. The root must still be listening. 120s.
  #   abort:      the mid gives up at 20s and REPORTS -- it publishes a
  #               path-scoped status naming subproblem:<mid>/subproblem:<C1>.
  #               If the root's own deadline expires at the same instant, the
  #               root publishes its terminal envelope, the app exits 9, and
  #               the mid's account of WHY arrives after the app is gone. The
  #               exit code would be right and the explanation missing, which
  #               is the failure this whole matrix exists to prevent. So the
  #               root waits long enough for the child to speak first -- and,
  #               as an aborted root publishes a terminal envelope, short
  #               enough to leave the application's --wait untouched. 45s.
  if [ "$NESTED_DEGRADE_POLICY" = "substitute" ]; then
    ROOT_REPLY_DEADLINE=120
  else
    ROOT_REPLY_DEADLINE=45
  fi

  # The MID's policy for its own child C1.
  LAUNCH_ENV+=("PF_SUBPROB_POLICY_${CELL_C1_ID}=${NESTED_DEGRADE_POLICY}")
  if [ "$NESTED_DEGRADE_POLICY" = "abort" ]; then
    # AND the ROOT's policy for the mid. The two decisions are independent --
    # that independence is the property the abort variant exists to show -- so
    # the second one has to be configured rather than inferred from the first.
    LAUNCH_ENV+=("PF_SUBPROB_POLICY_${MID_SERVICE_ID}=abort")
  fi
fi
# --stop-policy, C1's policy at the mid, through the
# same environment level --degrade-policy uses. Not set for the default
# (substitute is the mid's default for C1, as the c1 pause lanes run it).
if [ -n "$STOP_TARGET" ] && [ "$STOP_POLICY" != substitute ]; then
  LAUNCH_ENV+=("PF_SUBPROB_POLICY_${CELL_C1_ID}=${STOP_POLICY}")
fi

#---------------------------------------------------------------------------
# THE TWO REPLY DEADLINES, AND WHY THEY MUST DIFFER.
#
# PF_SUBPROB_REPLY_TIMEOUT_SECONDS is per PROCESS, and on the nested fault
# matrix the two RMP processes are waiting for different things:
#
#   the MID waits for C1, which is dead. It must give up quickly, because
#   giving up IS the behaviour under test.
#
#   the ROOT waits for the MID, which is alive and is spending that time
#   resolving its own child. It must NOT give up.
#
# With one shared deadline the root's timer expires while the mid is still
# working, the root substitutes the mid, and the run reports a cascade in which
# the mid's own decision is invisible -- measured on the first attempt, where
# the root substituted block 0 and the document showed pricing=mixed with no
# record of anything having happened under the mid at all.
#
# So the deadline is set PER SERVICE: short at the mid, long at the root. That
# is not a workaround for a test, it is the correct configuration of a nested
# system, and it is the reason the two are separate variables.
pf_reply_deadline_for() {
  case "$1" in
    rmp2) printf '%s' "$MIXED_DEGRADE_TIMEOUT" ;;   # the mid: give up on C1 fast
    rmp)  printf '%s' "$ROOT_REPLY_DEADLINE" ;;     # the root: wait for the mid
    *)    printf '%s' "$MIXED_DEGRADE_TIMEOUT" ;;
  esac
}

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

  # Per-service env on top of the shared prefix. Only the fault lanes add
  # anything; every other lane launches exactly the command it always did.
  local -a service_env=("${LAUNCH_ENV[@]}")
  if [ -n "$MIXED_DEGRADE" ] || [ -n "$NESTED_DEGRADE" ]; then
    service_env+=("PF_SUBPROB_REPLY_TIMEOUT_SECONDS=$(pf_reply_deadline_for "$name")")
  fi
  # THE CONFIGURATION KEYS OF THIS ONE SERVICE (pf_Config.h: PF_CONFIG is the one
  # door): whatever PF_CONFIG this shell carries, then the keys named below.
  local service_keys="${PF_CONFIG:-}"
  case "$service_keys" in @*) service_keys="$(sed -e 's/#.*$//' "${service_keys#@}" 2>/dev/null | /usr/bin/grep -a '=' | tr '\n' ';')"; service_keys="${service_keys%;}" ;; esac
  # Under the ABORT half the MID must name C1 before the root's 45 s deadline
  # for the mid (above). Its readiness window for C1 defaults to 1,200 s
  # (pf.hosting.ready_timeout_s), far later than that, and with it the root
  # times out on the mid first and the mid's
  # path-scoped account never comes (measured: the root's transport.timeout at
  # 45.0 s, exit 9 at 49 s, no record under the mid). The mid's window is 20 s
  # here -- the "gives up at 20 s" the deadline comment above describes.
  # THE DEGRADE LANES WERE BUILT ON A 60 s READINESS WINDOW (the default it had
  # before the key): their deadlines for the mid, and what their verdicts read
  # of the mid's one wait for C1, are sized to it. They say so here.
  if [ -n "$MIXED_DEGRADE" ] || [ -n "$NESTED_DEGRADE" ]; then
    service_keys="${service_keys:+$service_keys;}pf.hosting.ready_timeout_s=60"
  fi
  if [ -n "$NESTED_DEGRADE" ] && [ "$NESTED_DEGRADE_POLICY" = "abort" ] && [ "$name" = "rmp2" ]; then
    service_keys="${service_keys:+$service_keys;}pf.hosting.ready_timeout_s=20"
  fi
  # --chaos reaches the ONE service it names, on its own line.
  [ -n "$CHAOS_SERVICE" ] && [ "$name" = "$CHAOS_SERVICE" ] && service_env+=("PF_CHAOS=$CHAOS_SPEC")
  # --service-env, the same way: a variable on the line, a key into this service's PF_CONFIG.
  local spec
  for spec in "${SERVICE_ENV_ARGS[@]}"; do
    [ "${spec%%=*}" = "$name" ] || continue
    case "${spec#*=}" in
      pf.*) service_keys="${service_keys:+$service_keys;}${spec#*=}" ;;
      *)    service_env+=("${spec#*=}") ;;
    esac
  done
  [ "$service_keys" != "${PF_CONFIG:-}" ] && service_env+=("PF_CONFIG=$service_keys")

  ( cd "$WORKDIR/$name" && exec stdbuf -oL -eL "${service_env[@]}" "./$bin" "$@" \
      -DCPSInfoRepo "localhost:$INFOREPO_PORT" ) \
    <&"$fd" > "$WORKDIR/$name.out" 2> "$WORKDIR/$name.err" &

  local pid=$!
  PIDS+=("$pid")
  PIDNAMES+=("$name")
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
# THE COMMAND SCENARIO
#
# Runs one constellation through several campaigns, publishing
# pf.problem_command.v1 documents between them with pf_App --command.
#
# WHY ONE CAMPAIGN IS ENOUGH, AND IT IS THE ONE UNDER TEST. --command addresses
# services through the snapshot a --problem run wrote (<out>.topology.json,
# ruling D11), and pf_App writes that snapshot TWICE: once immediately after the
# OverallProblem is published, before any result exists, and again at completion
# (pf_Submit_Flow.cpp, SnapshotPhase Initial and Final). The initial write is
# the revision an operator uses to address a RUNNING solve, so the campaign
# under test is also the campaign that produces the snapshot it is addressed
# through -- which is what the scenario gates on.
#
# TIMING, MEASURED. --pause-when mid-solve is implemented, gated on an OBSERVED
# PF_MID_INNER_BEGIN line and never on a sleep, and it does not work at this
# fixture's timescale: M's whole inner campaign -- three rounds -- completes in
# single-digit milliseconds, while a pf_App process needs about a second to
# reach its first publish (participant creation, discovery, snapshot parse).
# The command therefore lands after the campaign it is aimed at has already
# converged. The mode
# is kept because it is the measurement, and the default is before-solve
# because that is the one that is deterministic. No sleep is used to close the
# gap in either mode: papering over the race would hide the measurement.
#--------------------------------------------------------------------------

# Assertion-visible names, so the assert script never has to know a path.
CMD_TRACE="$WORKDIR/command_trace.txt"

# One campaign, started but NOT waited for: the commands below have to be
# issued while it is still running, which is the entire point of the scenario.
CAMPAIGN_PID=""
CAMPAIGN_INDEX=""
start_campaign() {
  local index="$1" outfile="$2"
  # The definition to submit. Defaults to the fixture's, so every existing
  # caller is unchanged; the update lane's second solve passes the document the
  # update committed, which is the only way to submit revision 2.
  local definition="${3:-$PROBLEM_DEF}"
  local fifo fd

  fifo="$WORKDIR/stdin/app$index.fifo"
  rm -f "$fifo"
  mkfifo "$fifo" || fail "could not create fifo for app$index"
  exec {fd}<>"$fifo" || fail "could not open fifo for app$index"
  FIFO_FDS+=("$fd")

  # --chaos app<index>=SPEC reaches this campaign's pf_App, on its
  # own line (an env prefix); every other launch is unchanged by it.
  local -a app_env=()
  [ "$CHAOS_SERVICE" = "app$index" ] && app_env=(env "PF_CHAOS=$CHAOS_SPEC")

  ( cd "$WORKDIR/app" && exec stdbuf -oL -eL "${app_env[@]}" ./pf_App \
      --problem "$WORKDIR/app/$definition" \
      --source-root "$WORKDIR/app" \
      --wait "${WINDOW_SECONDS:-$TIMEOUT}" \
      --out "$outfile" \
      -DCPSInfoRepo "localhost:$INFOREPO_PORT" ) \
    <&"$fd" > "$WORKDIR/app$index.out" 2> "$WORKDIR/app$index.err" &
  CAMPAIGN_PID=$!
  CAMPAIGN_INDEX="$index"
  PIDS+=("$CAMPAIGN_PID")
  PIDNAMES+=("app$index")
  printf 'campaign %s launched at %s\n' "$index" "$(date -u +%H:%M:%S.%3N)" >> "$CMD_TRACE"
  echo "  campaign $index: app pid=$CAMPAIGN_PID -> $outfile" | tee -a "$WORKDIR/summary.txt"
}

await_campaign() {
  local index="$CAMPAIGN_INDEX" waited=0 rc
  while [ "$waited" -lt $((TIMEOUT * 10)) ]; do
    kill -0 "$CAMPAIGN_PID" 2>/dev/null || break
    sleep 0.1
    waited=$((waited + 1))
  done
  if kill -0 "$CAMPAIGN_PID" 2>/dev/null; then
    printf '%s\n' "timeout" > "$WORKDIR/app${index}_exit_code"
    kill -KILL "$CAMPAIGN_PID" 2>/dev/null
    { wait "$CAMPAIGN_PID"; } 2>/dev/null
    return 1
  fi
  wait "$CAMPAIGN_PID" 2>/dev/null
  rc=$?
  printf '%s\n' "$rc" > "$WORKDIR/app${index}_exit_code"
  printf 'campaign %s exited %s at %s\n' "$index" "$rc" "$(date -u +%H:%M:%S.%3N)" >> "$CMD_TRACE"
  echo "  campaign $index: app exited $rc" | tee -a "$WORKDIR/summary.txt"
  return 0
}

# Blocks until cell_c1's own narration says the pause is in force. Gating the
# resume on the PAUSED node rather than on a clock is what keeps variant 2 from
# resuming something that is never paused.
wait_for_pause_observed() {
  local limit="${1:-300}" waited=0 d
  d=$(dir_for_sub_id "$CELL_C1_ID") || return 1
  while [ "$waited" -lt "$limit" ]; do
    if grep -qaF "PF_CONTROL: subproblem $CELL_C1_ID paused" "$WORKDIR/$d.out" 2>/dev/null; then
      printf 'observed cell_c1 paused at %s\n' "$(date -u +%H:%M:%S.%3N)" >> "$CMD_TRACE"
      return 0
    fi
    sleep 0.02
    waited=$((waited + 1))
  done
  printf 'cell_c1 pause NEVER observed within limit\n' >> "$CMD_TRACE"
  return 1
}

# The staged subproblem directory carrying a given service id, resolved rather
# than hardcoded so a renumbered fixture fails loudly instead of watching the
# wrong stream.
dir_for_sub_id() {
  local want="$1" d id
  for d in "$WORKDIR"/sub*/; do
    [ -d "$d" ] || continue
    id=$(tr -d '[:space:]' < "$d/pf_Subprob_Service_Id.ini" 2>/dev/null)
    if [ "$id" = "$want" ]; then basename "$d"; return 0; fi
  done
  return 1
}

# One control command. Records the exit code and the invocation's own output
# under a label the assert script reads.
issue_command() {
  local label="$1" cmdfile="$2" snapshot="$3" waitsec="$4"
  local rc
  # --chaos cmd_<label>=SPEC reaches this command's pf_App only.
  local -a cmd_env=()
  [ "$CHAOS_SERVICE" = "cmd_$label" ] && cmd_env=(env "PF_CHAOS=$CHAOS_SPEC")

  ( cd "$WORKDIR/app" && exec stdbuf -oL -eL "${cmd_env[@]}" ./pf_App \
      --command "$cmdfile" \
      --against "$snapshot" \
      --wait "$waitsec" \
      -DCPSInfoRepo "localhost:$INFOREPO_PORT" ) \
    > "$WORKDIR/cmd_$label.out" 2> "$WORKDIR/cmd_$label.err"
  rc=$?
  printf '%s\n' "$rc" > "$WORKDIR/cmd_${label}_exit_code"
  {
    printf 'command %s: exit %s at %s\n' "$label" "$rc" "$(date -u +%H:%M:%S.%3N)"
  } >> "$CMD_TRACE"
  echo "  command $label: exit $rc" | tee -a "$WORKDIR/summary.txt"
  return 0
}

# The marker gate. Blocks until rmp2.out has shown the mid begin at least
# <count> inner campaigns. This is the OBSERVED-marker discipline the task
# requires: nothing in this lane waits on a clock to decide that something has
# happened.
wait_for_mid_campaigns() {
  local count="$1" limit="${2:-600}" waited=0 have
  while [ "$waited" -lt "$limit" ]; do
    have=$(grep -acF -- "$MID_CAMPAIGN_MARK" "$WORKDIR/rmp2.out" 2>/dev/null)
    [ -n "$have" ] || have=0
    if [ "$have" -ge "$count" ]; then
      printf 'observed %s x%s at %s\n' "$MID_CAMPAIGN_MARK" "$have" "$(date -u +%H:%M:%S.%3N)" \
        >> "$CMD_TRACE"
      return 0
    fi
    sleep 0.05
    waited=$((waited + 1))
  done
  return 1
}

# Blocks until the app has written the INITIAL topology snapshot, which it does
# the moment the OverallProblem is on the wire. That file appearing is the
# observed event meaning "this campaign exists and is addressable" -- the
# earliest such event there is, and the one the commands below are gated on.
wait_for_snapshot() {
  local path="$1" limit="${2:-1200}" waited=0
  while [ "$waited" -lt "$limit" ]; do
    if [ -s "$path" ]; then
      printf 'observed initial snapshot at %s\n' "$(date -u +%H:%M:%S.%3N)" >> "$CMD_TRACE"
      return 0
    fi
    sleep 0.02
    waited=$((waited + 1))
  done
  return 1
}

#--------------------------------------------------------------------------
# THE NESTED REUSE CONTROL (--pause-when never).
#
# TWO consecutive campaigns on ONE constellation, with no control command
# anywhere near them. That is the whole scenario: it isolates "does a nested
# constellation serve a second submission" from "did a command break it".
#
# It separates the two: the same two campaigns with no command must both
# answer, so a failure here is the nested constellation and not the command
# path. Flat reuse is run_reuse.sh's.
#
# It is the standing guard for nested reuse: both
# campaigns must reach the 5.0 oracle with full participation at BOTH
# boundaries, and the counts are asserted as per-campaign totals so a second
# campaign that silently priced nothing over the wire cannot pass by inheriting
# campaign 1's numbers.
#--------------------------------------------------------------------------
run_reuse_control() {
  : > "$CMD_TRACE"

  local index
  for index in 1 2; do
    echo "--- campaign $index (nested reuse control) ---" | tee -a "$WORKDIR/summary.txt"
    start_campaign "$index" "results$index.json"
    # Deliberately NOT `|| fail`: a campaign that never exits records the
    # literal exit code "timeout" and the asserter reports it in the lane's own
    # assertion output. Aborting here would replace the evidence with a
    # harness message and lose the second campaign's streams.
    await_campaign || true
  done
}


#--------------------------------------------------------------------------
# THE SPOT-UPDATE LANE pf003m-upd.
#
# ONE constellation, TWO solves, and a pf.problem_update.v1 applied BETWEEN
# them -- issued while the first solve is still running, which is the whole
# claim: an update executes against a RUNNING system, not against a stopped
# one.
#
# THE ORDER IS THE EVIDENCE. The update is gated on the initial topology
# snapshot appearing, which is the earliest moment the campaign is addressable
# (the same gate the command lane uses and for the same reason). It carries
# interrupt=never, so nothing is halted: the republished modules arrive at
# services that are mid-campaign, and each one adopts at the first state where
# a cmd_SETUP is legal. "Deferred, then adopted after completion" is therefore
# a claim about LOG-LINE ORDERING, and that is exactly how it is asserted.
#
# WHY SOLVE #2 IS A SUBMISSION AND NOT A RESTART. Nothing in the update path
# carries a cmd_SOLVE, on either paradigm: pf_App --update
# builds its graph with attachSolveCommand = false, so even a master the walk-up
# reaches is set up and never told to solve (here the walk stops at the mid and
# the ROOT is not republished at all). The update therefore writes the committed
# definition beside its snapshot, and solve #2 submits THAT document: revision 2,
# the same constellation, the same pids.
#--------------------------------------------------------------------------
UPD_TRACE=""

# One pf_App --update invocation, with its exit code and streams recorded under
# a label the assert script reads.
issue_update() {
  local label="$1" updfile="$2" snapshot="$3" outbase="$4"
  local rc

  # AN OPTIONAL 5TH ARGUMENT: an environment for this ONE invocation.
  #
  # THE PROBLEM IT SOLVES.  The smuggle negative control below submits an update
  # carrying solver.kind = gpu and requires pf_App to REFUSE it at the
  # compatibility gate (exit 4).  That refusal is inventory entry 8, a
  # CONDITIONAL: it is an AVAILABILITY refusal and it MOVES WITH THE MACHINE.  On
  # a machine with a real cuOpt install and a GPU the probe answers ok, `kind:
  # gpu` is genuinely executable, the update is legitimately ACCEPTED, and the
  # control would fail -- not because the gate is broken, but because the
  # feature it smuggles is not refused there (measured with libcuopt-cu13 26.8.0
  # ambient: exit 0).
  #
  # WHY THIS IS THE REMEDY AND NOT A SOFTENED ASSERTION.  The control's subject is
  # THE GATE, not the GPU.  Making the assertion tolerate exit 0 would turn a
  # negative control into a vacuous pass.  So the lane DRIVES the probe state it
  # needs instead of depending on the machine's, using the one-directional
  # PF_CUOPT_FORCE_UNAVAILABLE hook (it can only ever make the runtime report
  # LESS capability, never more) -- the design
  # tests/unit/pf_RefusalInventory_Tests.cpp uses for entries 7 and 8, driving
  # BOTH probe states explicitly.  The control is machine-INDEPENDENT and tests
  # the gate on every machine.  It is scoped to this ONE invocation, so every
  # other update in the lane -- including the real one -- still runs in the
  # machine's own ambient world.
  local -a probe_env=()
  if [ "${5:-}" = "force-cuopt-unavailable" ]; then
    probe_env=(PF_CUOPT_FORCE_UNAVAILABLE=1)
  fi

  ( cd "$WORKDIR/app" && exec env "${probe_env[@]}" stdbuf -oL -eL ./pf_App \
      --update "$updfile" \
      --against "$snapshot" \
      --source-root "$WORKDIR/app" \
      --out "$outbase" \
      -DCPSInfoRepo "localhost:$INFOREPO_PORT" ) \
    > "$WORKDIR/upd_$label.out" 2> "$WORKDIR/upd_$label.err"
  rc=$?
  printf '%s\n' "$rc" > "$WORKDIR/upd_${label}_exit_code"
  printf 'update %s: exit %s at %s\n' "$label" "$rc" "$(date -u +%H:%M:%S.%3N)" >> "$UPD_TRACE"
  echo "  update $label: exit $rc" | tee -a "$WORKDIR/summary.txt"
  return 0
}

# Service pids, recorded before and after so the lane can assert that one
# constellation served both solves. A restarted service would make this two
# independent runs and prove nothing about updating a live system.
record_pids() {
  local tag="$1" i
  : > "$WORKDIR/pids_$tag.txt"
  for i in "${!PIDS[@]}"; do
    case "${PIDNAMES[$i]}" in
      app*) continue ;;
    esac
    printf '%s %s\n' "${PIDNAMES[$i]}" "${PIDS[$i]}" >> "$WORKDIR/pids_$tag.txt"
  done
  sort -o "$WORKDIR/pids_$tag.txt" "$WORKDIR/pids_$tag.txt"
}

run_update_lane() {
  # ONE trace, not two. start_campaign/await_campaign append to CMD_TRACE, so
  # pointing both names at the same file is what puts the campaign's timestamps
  # and the update's into a single ordered record -- which is the whole basis of
  # the interrupt=never assertion.
  UPD_TRACE="$WORKDIR/update_trace.txt"
  CMD_TRACE="$UPD_TRACE"
  : > "$UPD_TRACE"

  record_pids before

  local snapshot1="results1.json.topology.json"
  local snapshot1_path="$WORKDIR/app/$snapshot1"
  rm -f "$snapshot1_path"

  #------------------------------------------------------------------
  # Solve #1, at revision 1. Started and NOT waited for: the update below
  # has to be issued into a campaign that is still running.
  #------------------------------------------------------------------
  echo "--- solve 1 (revision 1) ---" | tee -a "$WORKDIR/summary.txt"
  start_campaign 1 results1.json

  wait_for_snapshot "$snapshot1_path" \
    || fail "the app never wrote an initial topology snapshot at app/$snapshot1"

  #------------------------------------------------------------------
  # THE UPDATE, against the RUNNING solve. interrupt=never, so nothing is
  # halted and the services defer.
  #------------------------------------------------------------------
  # --update-doc names the document applied here.
  local apply_doc="update_c2.json"
  if [ -n "$UPDATE_DOC" ]; then
    cp -f "$UPDATE_DOC" "$WORKDIR/app/update1_apply.json" \
      || fail "could not stage --update-doc $UPDATE_DOC"
    apply_doc="update1_apply.json"
  fi
  issue_update apply "$apply_doc" "$snapshot1" results2

  await_campaign || true
  [ "$START_AFTER_UPDATE" = 1 ] && start_after_update
  [ "$START_AGAINST" = submission ] && start_against_snapshot "$snapshot1"
  [ -n "$EXPECT_START_REFUSED" ] && start_refused_mark rr
  [ "$REQUEST_RESULTS_AFTER_START" = 1 ] && request_results_after_start "$snapshot1"

  #------------------------------------------------------------------
  # The negative controls, all three against the NEW snapshot. None of them
  # publishes anything, so none can perturb the constellation.
  #------------------------------------------------------------------
  local snapshot2="results2.topology.json"
  issue_update stale   update_stale.json         "$snapshot2" results_stale
  issue_update wrongid update_wrong_problem.json "$snapshot2" results_wrongid
  issue_update smuggle update_smuggle.json       "$snapshot2" results_smuggle force-cuopt-unavailable

  #------------------------------------------------------------------
  # Solve #2, at revision 2, from the definition the update committed.
  #------------------------------------------------------------------
  [ -n "$EXPECT_START_REFUSED" ] && start_refused_mark solve2
  echo "--- solve 2 (revision 2) ---" | tee -a "$WORKDIR/summary.txt"
  start_campaign 2 results3.json "results2.problem.json"
  await_campaign || true

  record_pids after
}

# `start` at the running root after a selective update,
# against the update's snapshot -- what it does, measured. The command
# document is start_mid.json with its target and id changed; no fixture is
# touched. The stream offsets let the notes read only what followed it.
start_after_update() {
  local snapshot2="results2.topology.json" before have waited=0 limit s
  sed -e 's/"line_m"/"plant"/' -e 's/"pf_003_start_mid"/"pf_003_start_plant"/' \
    "$FIXTURE_DIR/start_mid.json" > "$WORKDIR/app/start_plant.json" \
    || fail "could not write the start document for plant"
  grep -qF '"plant"' "$WORKDIR/app/start_plant.json" || fail "the start document does not name plant"
  for s in rmp rmp2 sub1 sub2 sub3; do
    wc -l < "$WORKDIR/$s.out" | tr -d ' ' > "$WORKDIR/start_${s}_out_offset"
    wc -l < "$WORKDIR/$s.err" | tr -d ' ' > "$WORKDIR/start_${s}_err_offset"
  done
  before=$(grep -acF 'Published OVERALL_RESULTS' "$WORKDIR/rmp.out" 2>/dev/null)
  [ -n "$before" ] || before=0
  echo "--- start at plant, against the update's snapshot ---" | tee -a "$WORKDIR/summary.txt"
  issue_command start start_plant.json "$snapshot2" 60
  limit=$(( (${WINDOW_SECONDS:-$TIMEOUT} + 30) * 10 ))
  while [ "$waited" -lt "$limit" ]; do
    have=$(grep -acF 'Published OVERALL_RESULTS' "$WORKDIR/rmp.out" 2>/dev/null)
    [ -n "$have" ] || have=0
    [ "$have" -gt "$before" ] && break
    sleep 0.1
    waited=$((waited + 1))
  done
  printf 'start: root results lines %s -> %s at %s\n' "$before" "${have:-0}" "$(date -u +%H:%M:%S.%3N)" >> "$CMD_TRACE"
}
start_after_update_notes() {
  python3 - "$WORKDIR" <<'PY2'
import re, sys
workdir = sys.argv[1]
def read(name):
    try:
        with open(workdir + "/" + name, "rb") as handle:
            return handle.read().decode("utf-8", "replace").splitlines()
    except OSError:
        return []
def offset(name):
    return int((read(name) or ["0"])[0] or 0)
code = (read("cmd_start_exit_code") or ["none"])[0].strip()
print("NOTE  start command exit %s" % code)
for line in read("cmd_start.out"):
    if line.startswith(("PF_COMMAND", "ERROR", "  ")) or "start" in line:
        print("NOTE  cmd_start.out %s" % line[:200])
for line in read("cmd_start.err")[:6]:
    print("NOTE  cmd_start.err %s" % line[:200])
for line in read("update_trace.txt"):
    if line.startswith(("command start", "start:", "campaign ")):
        print("NOTE  trace %s" % line)
for s in ("rmp", "rmp2", "sub1", "sub2", "sub3"):
    out = read(s + ".out")[offset("start_%s_out_offset" % s):]
    err = read(s + ".err")[offset("start_%s_err_offset" % s):]
    for line in out:
        if line.startswith(("PF_UPDATE", "Published OVERALL_RESULTS", "PF_CAMPAIGN", "PF_CONTROL")) or "rerun" in line:
            print("NOTE  %s after start: %s" % (s, line[:260]))
    codes = {}
    for line in err:
        m = re.search(r'"code":"([a-z_.]+)"', line)
        if m and m.group(1) not in ("transport.liveliness_lost", "solver.pricing_diag", "state.reply_deadline"):
            codes[m.group(1)] = codes.get(m.group(1), 0) + 1
    print("NOTE  %s records after start: %s" % (s, sorted(codes.items())))
    for line in err:
        if '"code":"pricing.foreign_submission"' in line or '"code":"transport.timeout"' in line:
            m = re.search(r'"code":"([^"]+)".*"native_detail":"([^"]*)"', line)
            print("NOTE  %s %s %s" % (s, m.group(1), m.group(2)[:220]))
            break
PY2
}

run_command_scenario() {
  : > "$CMD_TRACE"
  cp -f "$FIXTURE_DIR"/pause_c1.json "$FIXTURE_DIR"/resume_c1.json \
        "$FIXTURE_DIR"/pause_ghost.json "$FIXTURE_DIR"/start_mid.json \
        "$WORKDIR/app/" || fail "could not stage the command fixtures"

  local snapshot="results1.json.topology.json"
  local snapshot_path="$WORKDIR/app/$snapshot"
  rm -f "$snapshot_path"

  #------------------------------------------------------------------
  # ONE campaign, which is also the campaign that produces the snapshot.
  # That is possible because the app writes the snapshot at PUBLISH time as
  # well as at completion.
  #------------------------------------------------------------------
  echo "--- campaign 1 (under test) ---" | tee -a "$WORKDIR/summary.txt"
  start_campaign 1 results1.json

  wait_for_snapshot "$snapshot_path" \
    || fail "the app never wrote an initial topology snapshot at app/$snapshot"

  #------------------------------------------------------------------
  # The pause, against the RUNNING campaign. Issued FIRST and with nothing
  # between it and the gate: every millisecond between the snapshot appearing
  # and this publish is a millisecond of the campaign it is racing. The
  # negative controls run afterwards -- they publish nothing and cannot
  # perturb anything, so they have no claim on the front of the queue.
  #------------------------------------------------------------------
  if [ "$PAUSE_WHEN" = "mid-solve" ]; then
    # Gated on the mid having BEGUN its inner campaign. This is the literal
    # reading of the task, and it is the one that loses the race: see the
    # measured timings in the header.
    wait_for_mid_campaigns 1 300 \
      && issue_command pause pause_c1.json "$snapshot" 10
  elif [ "$PAUSE_WHEN" != "never" ]; then
    # Gated on the snapshot, which is the earliest observable moment in the
    # campaign's life. No sleep, and no clock: the gate above returned because
    # a file the app wrote appeared.
    issue_command pause pause_c1.json "$snapshot" 10
  fi

  #------------------------------------------------------------------
  # Variant 2 -- the resume, issued as soon as the pause is known to have
  # taken effect at C1 (its own narration is the gate).
  #------------------------------------------------------------------
  if [ "$COMMAND_VARIANT" = 2 ]; then
    wait_for_pause_observed 300
    if [ -n "$PAUSE_HOLD_SECONDS" ]; then
      printf 'holding the pause %ss from %s\n' "$PAUSE_HOLD_SECONDS" "$(date -u +%H:%M:%S.%3N)" >> "$CMD_TRACE"
      sleep "$PAUSE_HOLD_SECONDS"
    fi
    issue_command resume resume_c1.json "$snapshot" 10
  fi

  #------------------------------------------------------------------
  # The negative controls. Nothing is published by either: both are decided
  # against the snapshot before a DDS participant exists, which is why they
  # can run alongside a live campaign without perturbing it.
  #------------------------------------------------------------------
  issue_command ghost    pause_ghost.json "$snapshot" 5
  issue_command startmid start_mid.json   "$snapshot" 5

  await_campaign 1
}

#--------------------------------------------------------------------------
# THE PAUSE-BEFORE-SUBMIT LANE pf003m-pause-before-submit.
#
# WHY IT EXISTS. The command variants cannot put a pause on a LIVE request:
# the campaign converges before the command lands ("TIMING, MEASURED"), so the
# leaf publishes only command acks and the request gate never fires. This lane
# closes the race from the other side -- the pause is in force BEFORE the
# campaign under test exists -- so the first request to the paused leaf meets
# it paused, and the leaf answers with a pause record stamped with that
# request's iteration.
#
# WHY L AND NOT C1. L (Sub 10058, node leaf_l) is the ROOT's own child, so its
# degradation is recorded in the root's envelope -- the document the
# application receives. C1 is the mid's child: a paused C1 degrades the mid's
# inner campaigns, whose envelope pf003m does not return (returnScopes names
# only "overall"), and every root request starts a fresh inner campaign that
# meets the pause again (measured with C1 first).
#
# WHY TWO CAMPAIGNS. --command addresses services through a topology snapshot
# written by a previous --problem run (pf_App --command's own usage text), so
# the lane runs one plain campaign first, for its snapshot and as the
# undegraded objective the paused campaign is compared with. The nested reuse
# control proves a second campaign on one constellation is sound.
#
# THE ORDER. Campaign 1 completes. PAUSE is sent to leaf_l and L's own
# narration (`PF_CONTROL: subproblem 10058 paused`) is the gate. Campaign 2 is
# submitted. RESUME is sent once the ROOT's stream shows the pause routed onto
# L's slot (`outcome=pause_routed` for 10058), or after a bounded 60 s if that
# line never appears; the trace says which.
#
# The pause and resume documents are written into the workdir from the C1
# fixtures with the node id and command id changed; no fixture is touched.
#
# --pause-target cell_c1 runs the same order against C1 with the C1
# fixtures as they are, and reads the MID's stream (rmp2.err): every root
# request starts a fresh inner campaign whose first request to C1 meets the
# pause, so the mid is where a pause command ack, its echoes and the per-inner-
# campaign guard clear can be counted. The root's envelope is only the oracle
# there (returnScopes `overall`: the mid's degradation is not returned).
#
# THE VERDICT is pause_before_submit_verdict() below, beside the mode it
# judges.
#--------------------------------------------------------------------------
LEAF_L_ID=10058
PBS_ROUTED_MARK="outcome=pause_routed"

wait_for_leaf_paused() {
  local id="$1" limit="${2:-1500}" waited=0 d
  d=$(dir_for_sub_id "$id") || return 1
  while [ "$waited" -lt "$limit" ]; do
    if grep -qaF "PF_CONTROL: subproblem $id paused" "$WORKDIR/$d.out" 2>/dev/null; then
      printf 'observed %s paused at %s\n' "$id" "$(date -u +%H:%M:%S.%3N)" >> "$CMD_TRACE"
      return 0
    fi
    sleep 0.02
    waited=$((waited + 1))
  done
  printf '%s pause NEVER observed within limit\n' "$id" >> "$CMD_TRACE"
  return 1
}

wait_for_pause_routed() {
  local id="$1" limit="${2:-3000}" stream="${3:-rmp}" waited=0
  while [ "$waited" -lt "$limit" ]; do
    if grep -aF "$PBS_ROUTED_MARK" "$WORKDIR/$stream.err" 2>/dev/null \
       | grep -qaF "subproblem_service_id=$id;"; then
      printf 'observed %s route %s pause at %s\n' "$stream" "$id" "$(date -u +%H:%M:%S.%3N)" >> "$CMD_TRACE"
      return 0
    fi
    sleep 0.02
    waited=$((waited + 1))
  done
  printf '%s never logged a %s pause routing within the bound; resuming anyway\n' "$stream" "$id" >> "$CMD_TRACE"
  return 1
}

run_pause_before_submit() {
  : > "$CMD_TRACE"
  local verb target_id routed_stream doc_suffix
  if [ "$PAUSE_TARGET" = "cell_c1" ]; then
    target_id="$CELL_C1_ID"
    routed_stream="rmp2"
    doc_suffix="c1"
    cp -f "$FIXTURE_DIR/pause_c1.json" "$FIXTURE_DIR/resume_c1.json" "$WORKDIR/app/" \
      || fail "could not stage the C1 command fixtures"
  elif [ "$PAUSE_TARGET" = "line_m" ] || [ "$PAUSE_TARGET" = "plant" ]; then
    # A MASTER. line_m is the mid (rmp2), plant the root (rmp).
    if [ "$PAUSE_TARGET" = "line_m" ]; then
      target_id="$MID_SERVICE_ID"; routed_stream="rmp2"
    else
      target_id="$ROOT_SERVICE_ID"; routed_stream="rmp"
    fi
    doc_suffix="$PAUSE_TARGET"
    for verb in pause resume; do
      sed -e "s/\"cell_c1\"/\"$PAUSE_TARGET\"/" -e "s/\"pf_003_${verb}_c1\"/\"pf_003_${verb}_$PAUSE_TARGET\"/" \
        "$FIXTURE_DIR/${verb}_c1.json" > "$WORKDIR/app/${verb}_$PAUSE_TARGET.json" \
        || fail "could not write the $verb document for $PAUSE_TARGET"
      grep -qF "\"$PAUSE_TARGET\"" "$WORKDIR/app/${verb}_$PAUSE_TARGET.json" \
        || fail "the $verb document does not name $PAUSE_TARGET"
    done
  else
    target_id="$LEAF_L_ID"
    routed_stream="rmp"
    doc_suffix="leaf_l"
    for verb in pause resume; do
      sed -e 's/"cell_c1"/"leaf_l"/' -e "s/\"pf_003_${verb}_c1\"/\"pf_003_${verb}_leaf_l\"/" \
        "$FIXTURE_DIR/${verb}_c1.json" > "$WORKDIR/app/${verb}_leaf_l.json" \
        || fail "could not write the $verb document for leaf_l"
      grep -qF '"leaf_l"' "$WORKDIR/app/${verb}_leaf_l.json" \
        || fail "the $verb document does not name leaf_l"
    done
  fi

  echo "--- campaign 1 (undegraded; produces the snapshot) ---" | tee -a "$WORKDIR/summary.txt"
  start_campaign 1 results1.json
  if [ -n "$APP1_KILL_AFTER_MS" ]; then
    # Application 1 leaves while its campaign runs. The snapshot
    # is written before the "Awaiting results" line, so the steps below have it.
    local kw=0
    while [ "$kw" -lt 3000 ] && ! grep -qaF 'Awaiting results for up to' "$WORKDIR/app1.out" 2>/dev/null; do
      kill -0 "$CAMPAIGN_PID" 2>/dev/null || break
      sleep 0.01
      kw=$((kw + 1))
    done
    printf 'campaign 1 submission observed at %s\n' "$(date -u +%H:%M:%S.%3N)" >> "$CMD_TRACE"
    sleep "$(awk -v ms="$APP1_KILL_AFTER_MS" 'BEGIN { printf "%.3f", ms / 1000 }')"
    kill -TERM "$CAMPAIGN_PID" 2>/dev/null
    printf 'campaign 1 sent SIGTERM at %s\n' "$(date -u +%H:%M:%S.%3N)" >> "$CMD_TRACE"
  fi
  await_campaign || true

  local snapshot1="results1.json.topology.json"
  [ -s "$WORKDIR/app/$snapshot1" ] \
    || fail "campaign 1 wrote no topology snapshot at app/$snapshot1"

  echo "--- pause $PAUSE_TARGET, before the campaign under test exists ---" | tee -a "$WORKDIR/summary.txt"
  issue_command pause "pause_$doc_suffix.json" "$snapshot1" 10
  if [ "$PAUSE_TARGET" = "line_m" ] || [ "$PAUSE_TARGET" = "plant" ]; then
    wait_for_master_paused "$target_id" "$routed_stream" 1500 \
      || fail "$PAUSE_TARGET never acknowledged the pause; the campaign under test would not meet a paused master"
  else
    wait_for_leaf_paused "$target_id" 1500 \
      || fail "$PAUSE_TARGET never acknowledged the pause; the campaign under test would not meet a paused leaf"
  fi

  # Stream line counts at the moment of submission, so the verdict reads only
  # what campaign 2 produced.
  local d
  if [ "$PAUSE_TARGET" = "line_m" ] || [ "$PAUSE_TARGET" = "plant" ]; then
    d="$routed_stream"
  else
    d=$(dir_for_sub_id "$target_id") || fail "no staged directory carries $PAUSE_TARGET's id"
  fi
  wc -l < "$WORKDIR/$d.out" | tr -d ' ' > "$WORKDIR/pbs_leaf_offset"
  for d2 in sub1 sub2 sub3; do
    wc -l < "$WORKDIR/$d2.err" | tr -d ' ' > "$WORKDIR/pbs_${d2}_err_offset"
  done
  wc -l < "$WORKDIR/rmp.err" | tr -d ' ' > "$WORKDIR/pbs_root_offset"
  wc -l < "$WORKDIR/rmp2.err" | tr -d ' ' > "$WORKDIR/pbs_mid_offset"

  echo "--- campaign 2 (under test; $PAUSE_TARGET is paused) ---" | tee -a "$WORKDIR/summary.txt"
  start_campaign 2 results2.json

  # Under --expect-abort the campaign ends in its abort before any
  # request reaches the paused node, so there is no pause routing to gate the
  # resume on; the resume follows the campaign's end instead of a 60 s bound.
  if [ -n "$EXPECT_ABORT" ]; then
    await_campaign || true
    issue_command resume "resume_$doc_suffix.json" "$snapshot1" 10
    return 0
  fi

  if [ -n "$RESUME_AFTER_MS" ]; then
    # The resume mid-campaign, on a clock measured from
    # campaign 2's launch.
    sleep "$(awk -v ms="$RESUME_AFTER_MS" 'BEGIN { printf "%.3f", ms / 1000 }')"
    printf 'resume after %s ms issued at %s\n' "$RESUME_AFTER_MS" "$(date -u +%H:%M:%S.%3N)" >> "$CMD_TRACE"
    issue_command resume "resume_$doc_suffix.json" "$snapshot1" 10
    await_campaign || true
    return 0
  fi
  if [ "$PAUSE_TARGET" = "line_m" ] || [ "$PAUSE_TARGET" = "plant" ]; then
    # The master holds campaign 2 in its own pause loop.
    wait_for_master_held "$target_id" "$routed_stream" 3000 || true
    [ -n "$UPDATE_DURING_HOLD" ] && update_during_hold_apply
    [ -n "$COMMAND_DURING_HOLD" ] && command_during_hold_apply
    [ -n "$STOP_TARGET" ] && stop_during_hold_apply
    [ "$EXTRA_SUBMISSIONS" -gt 0 ] && burst_submit
    if [ -n "$PAUSE_HOLD_SECONDS" ]; then
      printf 'holding %s s from %s\n' "$PAUSE_HOLD_SECONDS" "$(date -u +%H:%M:%S.%3N)" >> "$CMD_TRACE"
      sleep "$PAUSE_HOLD_SECONDS"
    fi
    issue_command resume "resume_$doc_suffix.json" "$snapshot1" 10
    await_campaign || true
    [ -n "$UPDATE_DURING_HOLD" ] && update_during_hold_campaign3
    [ -n "$COMMAND_DURING_HOLD" ] && command_during_hold_campaign3
    [ -n "$STOP_TARGET" ] && command_during_hold_campaign3
    [ "$EXTRA_SUBMISSIONS" -gt 0 ] && burst_await
    return 0
  fi

  wait_for_pause_routed "$target_id" 3000 "$routed_stream" || true
  issue_command resume "resume_$doc_suffix.json" "$snapshot1" 10

  await_campaign || true
}

# The update applied while the master holds campaign 2, on
# campaign 2's snapshot (its leaves serve campaign 2 when it lands), and the
# definition it committed submitted as campaign 3 once campaign 2 has ended.
update_during_hold_apply() {
  local snapshot2="results2.json.topology.json" waited=0
  UPD_TRACE="$CMD_TRACE"
  while [ "$waited" -lt 1500 ] && [ ! -s "$WORKDIR/app/$snapshot2" ]; do
    sleep 0.02
    waited=$((waited + 1))
  done
  [ -s "$WORKDIR/app/$snapshot2" ] || fail "campaign 2 wrote no topology snapshot at app/$snapshot2"
  cp -f "$UPDATE_DURING_HOLD" "$WORKDIR/app/update_hold.json" \
    || fail "could not stage --update-during-hold $UPDATE_DURING_HOLD"
  echo "--- update during the hold (against campaign 2's snapshot) ---" | tee -a "$WORKDIR/summary.txt"
  issue_update hold update_hold.json "$snapshot2" results_hold
}
# The command issued while the master holds campaign 2, on
# campaign 2's snapshot (its correlation names campaign 2's token), and the
# definition submitted again as campaign 3 once campaign 2 has ended.
command_during_hold_apply() {
  local snapshot2="results2.json.topology.json" waited=0
  while [ "$waited" -lt 1500 ] && [ ! -s "$WORKDIR/app/$snapshot2" ]; do
    sleep 0.02
    waited=$((waited + 1))
  done
  [ -s "$WORKDIR/app/$snapshot2" ] || fail "campaign 2 wrote no topology snapshot at app/$snapshot2"
  cp -f "$COMMAND_DURING_HOLD" "$WORKDIR/app/patch_hold.json" \
    || fail "could not stage --command-during-hold $COMMAND_DURING_HOLD"
  echo "--- command during the hold (against campaign 2's snapshot) ---" | tee -a "$WORKDIR/summary.txt"
  issue_command patch_hold patch_hold.json "$snapshot2" 20
}
# The stop, aimed at STOP_TARGET while the root
# holds campaign 2 (every child adopted it, no request out), against campaign
# 2's snapshot; its document written here from the lane's own ids, as the
# pause documents are.
stop_during_hold_apply() {
  local snapshot2="results2.json.topology.json" waited=0
  while [ "$waited" -lt 1500 ] && [ ! -s "$WORKDIR/app/$snapshot2" ]; do
    sleep 0.02
    waited=$((waited + 1))
  done
  [ -s "$WORKDIR/app/$snapshot2" ] || fail "campaign 2 wrote no topology snapshot at app/$snapshot2"
  sed -e 's/"verb": "pause"/"verb": "stop"/' -e "s/\"pf_003_pause_c1\"/\"pf_003_stop_$STOP_TARGET\"/" \
      -e "s/\"cell_c1\"/\"$STOP_TARGET\"/" \
    "$FIXTURE_DIR/pause_c1.json" > "$WORKDIR/app/stop_hold.json" \
    || fail "could not write the stop document for $STOP_TARGET"
  grep -qF '"verb": "stop"' "$WORKDIR/app/stop_hold.json" && grep -qF "\"$STOP_TARGET\"" "$WORKDIR/app/stop_hold.json" \
    || fail "the stop document does not name $STOP_TARGET with the verb stop"
  echo "--- stop $STOP_TARGET during the hold (against campaign 2's snapshot) ---" | tee -a "$WORKDIR/summary.txt"
  issue_command stop_hold stop_hold.json "$snapshot2" 20
}
command_during_hold_campaign3() {
  echo "--- campaign 3 (the definition again: a new campaign token) ---" | tee -a "$WORKDIR/summary.txt"
  start_campaign 3 results3.json
  await_campaign || true
}
# THE PATCH-DURING-HOLD VERDICT, only under --command-during-hold:
# the command exit 0 with the master's record printed; the root's
# state.rmp_patched (relayed=-: a parent-read key is never relayed) before it
# is released; the root's waits after the release taking the patched limit
# (limit_seconds=<n>; limit_source=patch); campaigns 2 and 3 exit 0, optimal,
# as campaign 1; campaign 3's waits without a patch source (the token scope).
command_during_hold_verdict() {
  python3 - "$WORKDIR" <<'PY5'
import json, re, sys
workdir = sys.argv[1]
def read(name):
    try:
        with open(workdir + "/" + name, "rb") as handle:
            return handle.read().decode("utf-8", "replace").splitlines()
    except OSError:
        return []
failed = False
def verdict(ok, text):
    global failed
    print("%s  %s" % ("PASS" if ok else "FAIL", text))
    failed = failed or not ok
def stamp(line):
    m = re.search(r'"timestamp":"[0-9-]+T([0-9:.]+)', line)
    return m.group(1) if m else ""
code = (read("cmd_patch_hold_exit_code") or ["none"])[0].strip()
verdict(code == "0", "command during the hold: exit %s" % code)
printed = [l for l in read("cmd_patch_hold.out") if "state.rmp_patched" in l]
verdict(bool(printed), "the client printed the master's record: %s" % (printed[0][:200] if printed else "none"))
trace = read("command_trace.txt")
launched3 = ""
for line in trace:
    m = re.match(r"campaign 3 launched at (\S+)", line)
    if m:
        launched3 = m.group(1)
patched = [l for l in read("rmp.err") if '"code":"state.rmp_patched"' in l]
verdict(len(patched) == 1 and "relayed=-" in patched[0] and "applies_from=next_wait" in patched[0],
        "the root's state.rmp_patched (%d): %s" % (len(patched), re.search(r'"native_detail":"([^"]*)"', patched[0]).group(1) if patched else "none"))
out = read("rmp.out")
released = [l for l in out if " released from pause; beginning the next round." in l]
verdict(bool(released), "the root was released from its pause")
deadlines = [l for l in read("rmp.err") if "phase=deadline; window_seconds=" in l]
c2 = [l for l in deadlines if launched3 and stamp(l) < launched3 and stamp(patched[0] if patched else "") <= stamp(l)]
c3 = [l for l in deadlines if launched3 and stamp(l) >= launched3]
taken = [l for l in c2 if "limit_source=patch" in l]
def detail(l):
    m = re.search(r'"native_detail":"([^"]*)"', l)
    return m.group(1) if m else l[:200]
verdict(bool(taken), "campaign 2's waits after the patch took it (%d of %d): %s" % (len(taken), len(c2), detail(taken[0]) if taken else "none"))
leaked = [l for l in c3 if "limit_source=patch" in l]
verdict(bool(c3) and not leaked, "campaign 3's waits carry no patch (%d of %d; the token scope)%s" % (
    len(leaked), len(c3), (": " + detail(c3[0])) if c3 else ""))
docs = {}
for index in ("1", "2", "3"):
    try:
        with open(workdir + "/app/results%s.json" % index) as handle:
            docs[index] = json.load(handle)["overall"]
    except Exception:
        docs[index] = {}
for index in ("2", "3"):
    code = (read("app%s_exit_code" % index) or ["none"])[0].strip()
    status, value, first = docs[index].get("status"), docs[index].get("objectiveValue"), docs["1"].get("objectiveValue")
    close = isinstance(value, (int, float)) and isinstance(first, (int, float)) and abs(value - first) <= 0.005
    verdict(code == "0" and status == "optimal" and close,
            "campaign %s: exit %s status %s objective %s (campaign 1: %s)" % (index, code, status, value, first))
sys.exit(1 if failed else 0)
PY5
}
update_during_hold_campaign3() {
  if [ ! -s "$WORKDIR/app/results_hold.problem.json" ]; then
    echo "  campaign 3: not submitted (the update committed no definition)" | tee -a "$WORKDIR/summary.txt"
    return 0
  fi
  echo "--- campaign 3 (the definition the update committed) ---" | tee -a "$WORKDIR/summary.txt"
  start_campaign 3 results3.json "results_hold.problem.json"
  await_campaign || true
}
# The verdict of an update the master adopts inside the
# campaign it serves, only under --update-during-hold: the update delivered;
# campaign 3 (the definition it committed) ends as campaign 1 did; the mid
# carried campaign 2's price iteration across its adoption (PF_MID_ITER_CARRIED);
# each of the mid's children noted under revision 2 at the mid (it adopted the
# update's module at its own boundary and re-announced); no child of the mid
# dropped one of the mid's prices as stale or foreign. Exit 1 on any FAIL.
update_during_hold_verdict() {
  # Under --root-update-verdict, the root's verdict instead.
  if [ "$ROOT_UPDATE_VERDICT" = 1 ]; then update_during_hold_root_verdict; return $?; fi
  # argv 2 and 3 are --expect-retained and
  # --expect-republished, empty when not given (their checks then do not run).
  python3 - "$WORKDIR" "$EXPECT_RETAINED" "$EXPECT_REPUBLISHED" <<'PY3'
import json, re, sys
workdir = sys.argv[1]
def read(name):
    try:
        with open(workdir + "/" + name, "rb") as handle:
            return handle.read().decode("utf-8", "replace").splitlines()
    except OSError:
        return []
def records(stream):
    out = []
    for line in read(stream + ".err"):
        if not line.startswith("{"):
            continue
        try:
            out.append(json.loads(line))
        except ValueError:
            pass
    return out
failed = False
def verdict(ok, text):
    global failed
    print("%s  %s" % ("PASS" if ok else "FAIL", text))
    failed = failed or not ok
mid = None
for line in read("summary.txt"):
    m = re.search(r"rmp2 service id = (\d+)", line)
    if m:
        mid = m.group(1)
code = (read("upd_hold_exit_code") or ["none"])[0].strip()
verdict(code == "0", "update during the hold: exit %s" % code)
def overall(index):
    try:
        with open(workdir + "/app/results%s.json" % index) as handle:
            return json.load(handle)["overall"]
    except Exception:
        return {}
first, third = overall("1"), overall("3")
code3 = (read("app3_exit_code") or ["none"])[0].strip()
verdict(code3 == "0", "campaign 3: app exit %s" % code3)
verdict(third.get("status") == first.get("status") and third.get("status") is not None,
        "campaign 3: status %s (campaign 1: %s)" % (third.get("status"), first.get("status")))
try:
    close = abs(float(third.get("objectiveValue")) - float(first.get("objectiveValue"))) <= 0.005
except (TypeError, ValueError):
    close = False
verdict(close, "campaign 3: objective %s, campaign 1 %s (+/-0.005)" % (
    third.get("objectiveValue"), first.get("objectiveValue")))
carried = [l for l in read("rmp2.out") if l.startswith("PF_MID_ITER_CARRIED service=%s " % mid)
           and not l.rstrip().endswith(" iter=0")]   # hygiene1 (HY-6): campaign 2's carry, not an iter=0 one
verdict(len(carried) >= 1, "the mid %s carried campaign 2's iteration across its adoption: %s" % (
    mid, carried[0] if carried else "no PF_MID_ITER_CARRIED line"))
children = []
for record in records("rmp2"):
    details = record.get("details") or {}
    if record.get("code") == "state.module_adopted" and details.get("outcome") == "noted" \
            and details.get("revision") == "2" and details.get("child_service_id") not in children:
        children.append(details.get("child_service_id"))
verdict(len(children) >= 2, "the mid noted its children under revision 2: %s" % (",".join(children) or "none"))
dropped = []
for stream in ("sub1", "sub2", "sub3"):
    for record in records(stream):
        details = record.get("details") or {}
        if record.get("code") in ("transport.stale_reply", "pricing.foreign_submission") \
                and details.get("rmp_service_id") == mid:
            dropped.append("%s %s %s" % (stream, record.get("timestamp"), record.get("code")))
verdict(not dropped, "no child of the mid dropped a price of the mid's (%d: %s)" % (len(dropped), dropped[:2]))
# The mixed shape -- the child the update did not
# republish counted ready under its old token, the one it republished not.
wantRetained, wantRepublished = sys.argv[2], sys.argv[3]
if wantRetained or wantRepublished:
    retainedLines = [l for l in read("rmp2.out") if l.startswith("PF_READINESS_RETAINED ")]
    retainedIds = [m.group(1) for m in (re.search(r" retained_child=(\d+) ", l) for l in retainedLines) if m]
    for line in retainedLines:
        print("NOTE  rmp2 %s" % line)
if wantRetained:
    verdict(wantRetained in retainedIds, "the mid retained child %s (PF_READINESS_RETAINED retained_child: %s)" % (
        wantRetained, ",".join(retainedIds) or "none"))
if wantRepublished:
    verdict(wantRepublished not in retainedIds, "the mid did not retain the republished child %s (retained_child: %s)" % (
        wantRepublished, ",".join(retainedIds) or "none"))
for line in read("rmp2.out"):
    if line.startswith("PF_CHILD_STATUS dropped_foreign="):
        print("NOTE  rmp2 %s" % line)
sys.exit(1 if failed else 0)
PY3
}
# THE ROOT'S VERDICT, only under --update-verdict root
# (an update that republishes the root, applied while the root holds
# campaign 2): the update delivered and named the root and the mid (
# execution.timeLimitSeconds is stamped on the root and on every
# Dantzig-Wolfe mid), the mid adopting it before campaign 3; the root
# deferred nothing inside campaign 2 and adopted the update's module after
# its resume from the pause and before campaign 3 started; campaign 3
# ends as campaign 1 did; no node dropped a price as stale or foreign; the
# root carried campaign 2's price iteration into the update's module, which
# keeps campaign 2's correlation id (PF_ROOT_ITER_CARRIED).
update_during_hold_root_verdict() {
  python3 - "$WORKDIR" <<'PY4'
import json, re, sys
workdir = sys.argv[1]
def read(name):
    try:
        with open(workdir + "/" + name, "rb") as handle:
            return handle.read().decode("utf-8", "replace").splitlines()
    except OSError:
        return []
def records(stream):
    out = []
    for line in read(stream + ".err"):
        if not line.startswith("{"):
            continue
        try:
            out.append(json.loads(line))
        except ValueError:
            pass
    return out
failed = False
def verdict(ok, text):
    global failed
    print("%s  %s" % ("PASS" if ok else "FAIL", text))
    failed = failed or not ok
root = None
for line in read("rmp.out"):
    m = re.match(r"PF_ADMISSION started service=(\d+) ", line)
    if m:
        root = m.group(1)
        break
code = (read("upd_hold_exit_code") or ["none"])[0].strip()
verdict(code == "0", "update during the hold: exit %s" % code)
republished = [l for l in read("upd_hold.out") if l.startswith("PF_REPUBLISH level=")]
named = sorted("%s/%s" % (m.group(1), m.group(2))
               for m in (re.search(r" nodeId=(\S+) .*role=(\S+) ", l) for l in republished) if m)
both = named == ["line_m/mid_rmp_module", "plant/rmp_module"] and \
    all("reason=execution_changed" in l for l in republished)
verdict(both, "the update republished the root and the mid: %s" % (republished or "no PF_REPUBLISH line"))
mid = None
for line in read("summary.txt"):
    m = re.search(r"rmp2 service id = (\d+)", line)
    if m:
        mid = m.group(1)
midOut = read("rmp2.out")
midAdopted = [i for i, l in enumerate(midOut) if l.startswith("PF_UPDATE adopted service=%s revision=2 " % mid)]
midReleases = [i for i, l in enumerate(midOut) if l.startswith("PF_ADMISSION release service=%s " % mid)]
verdict(bool(midAdopted) and len(midReleases) >= 2 and midAdopted[0] < midReleases[-1],
        "the mid %s adopted revision 2 before campaign 3's release (lines: adopted %s, releases %s)" % (
            mid, midAdopted[:1], midReleases))
# The mid says its carried iteration at that adoption, iter=0 included.
midCarried = [l for l in midOut[midAdopted[0]:] if l.startswith("PF_MID_ITER_CARRIED service=%s " % mid)][:1] if midAdopted else []
verdict(bool(midCarried), "the mid %s said its carry at its revision-2 adoption: %s" % (mid, midCarried[0] if midCarried else "no PF_MID_ITER_CARRIED line"))
out = read("rmp.out")
deferred = [l for l in out if l.startswith("PF_UPDATE deferred service=%s " % root)]
verdict(not deferred, "the root deferred nothing inside campaign 2 (%d PF_UPDATE deferred)" % len(deferred))
released = [i for i, l in enumerate(out) if " released from pause; beginning the next round." in l]
adopted = [i for i, l in enumerate(out) if l.startswith("PF_UPDATE adopted service=%s revision=2 " % root)]
started = [i for i, l in enumerate(out) if l.startswith("PF_ADMISSION started service=%s " % root)]
idle = bool(released and adopted and len(started) >= 3 and released[0] < adopted[0] < started[2])
verdict(idle, "the root %s adopted revision 2 after its resume and before campaign 3 (lines: resume %s, adopted %s, campaign 3 %s)" % (
    root, released[:1], adopted[:1], started[2:3]))
def overall(index):
    try:
        with open(workdir + "/app/results%s.json" % index) as handle:
            return json.load(handle)["overall"]
    except Exception:
        return {}
first, third = overall("1"), overall("3")
code3 = (read("app3_exit_code") or ["none"])[0].strip()
verdict(code3 == "0", "campaign 3: app exit %s" % code3)
verdict(third.get("status") == first.get("status") and third.get("status") is not None,
        "campaign 3: status %s (campaign 1: %s)" % (third.get("status"), first.get("status")))
try:
    close = abs(float(third.get("objectiveValue")) - float(first.get("objectiveValue"))) <= 0.005
except (TypeError, ValueError):
    close = False
verdict(close, "campaign 3: objective %s, campaign 1 %s (+/-0.005)" % (
    third.get("objectiveValue"), first.get("objectiveValue")))
dropped = []
for stream in ("rmp2", "sub1", "sub2", "sub3"):
    for record in records(stream):
        if record.get("code") in ("transport.stale_reply", "pricing.foreign_submission"):
            dropped.append("%s %s %s" % (stream, record.get("timestamp"), record.get("code")))
verdict(not dropped, "no node below the root dropped a price as stale or foreign (%d: %s)" % (len(dropped), dropped[:2]))
campaign2 = None
if len(started) >= 2:
    m = re.search(r"correlation_id=\S*?\.([0-9a-f]+) ", out[started[1]])
    campaign2 = m.group(1) if m else None
carried = [l for l in out if l.startswith("PF_ROOT_ITER_CARRIED service=%s " % root)
           and campaign2 is not None and (" campaign=%s " % campaign2) in l]
verdict(len(carried) >= 1, "the root %s carried campaign 2's iteration into the update's module: %s" % (
    root, carried[0] if carried else "no PF_ROOT_ITER_CARRIED line for campaign %s" % campaign2))
sys.exit(1 if failed else 0)
PY4
}
update_during_hold_notes() {
  python3 - "$WORKDIR" <<'PY2'
import json, re, sys
workdir = sys.argv[1]
def read(name):
    try:
        with open(workdir + "/" + name, "rb") as handle:
            return handle.read().decode("utf-8", "replace").splitlines()
    except OSError:
        return []
code = (read("upd_hold_exit_code") or ["none"])[0].strip()
print("NOTE  update during the hold: exit %s" % code)
for line in read("command_trace.txt"):
    if line.startswith(("update hold:", "campaign 2 ", "campaign 3 ", "command resume:", "holding ")):
        print("NOTE  trace %s" % line)
for stream in ("sub1", "sub2", "sub3", "rmp2", "rmp"):
    for line in read(stream + ".out"):
        if line.startswith("PF_UPDATE"):
            print("NOTE  %s %s" % (stream, line))
    foreign = [l for l in read(stream + ".err") if '"code":"pricing.foreign_submission"' in l]
    for line in foreign[:4]:
        m = re.search(r'"timestamp":"([^"]+)".*"native_detail":"([^"]*)"', line)
        print("NOTE  %s pricing.foreign_submission %s %s" % (stream, m.group(1) if m else "?", m.group(2) if m else ""))
    print("NOTE  %s pricing.foreign_submission records: %d" % (stream, len(foreign)))
for index in ("2", "3"):
    try:
        with open(workdir + "/app/results%s.json" % index) as handle:
            doc = json.load(handle)["overall"]
    except Exception:
        doc = {}
    code = (read("app%s_exit_code" % index) or ["none"])[0].strip()
    print("NOTE  campaign %s exit %s status=%s objective=%s serviceErrors=%s" % (
        index, code, doc.get("status"), doc.get("objectiveValue"),
        [(e.get("code"), e.get("originServiceId")) for e in doc.get("serviceErrors") or []]))
PY2
}

# A master's own narration of the pause command, and of the
# pause loop it enters at campaign 2's first round boundary.
# THE MODULE BURST. While the master holds campaign 2, the
# definition is submitted N more times (campaigns 3..N+2), each launched after
# the previous one's submission is observed, so every master receives a
# module while it is busy and the next while that one waits. Campaign 2 stays
# the awaited campaign until the resume; each extra one is awaited after it.
BURST_PIDS=()
burst_submit() {
  local c2_pid="$CAMPAIGN_PID" c2_index="$CAMPAIGN_INDEX" k kw
  for k in $(seq 3 $((EXTRA_SUBMISSIONS + 2))); do
    echo "--- campaign $k (the burst; the master holds campaign 2) ---" | tee -a "$WORKDIR/summary.txt"
    start_campaign "$k" "results$k.json" "${EXTRA_DEFINITION:+$(basename "$EXTRA_DEFINITION")}"
    BURST_PIDS[$k]="$CAMPAIGN_PID"
    kw=0
    while [ "$kw" -lt 3000 ] && ! grep -qaF 'Awaiting results for up to' "$WORKDIR/app$k.out" 2>/dev/null; do
      kill -0 "$CAMPAIGN_PID" 2>/dev/null || break
      sleep 0.01
      kw=$((kw + 1))
    done
    printf 'campaign %s submission observed at %s\n' "$k" "$(date -u +%H:%M:%S.%3N)" >> "$CMD_TRACE"
  done
  CAMPAIGN_PID="$c2_pid"
  CAMPAIGN_INDEX="$c2_index"
}
burst_await() {
  local k
  for k in $(seq 3 $((EXTRA_SUBMISSIONS + 2))); do
    CAMPAIGN_PID="${BURST_PIDS[$k]}"
    CAMPAIGN_INDEX="$k"
    await_campaign || true
  done
}
# THE LATER BURST AT A MID. With --extra-definition, the
# extra submissions are of another definition (a later revision of the lane's
# problem): every campaign must answer from ITS OWN definition -- campaign 2 at
# campaign 1's objective, each extra one at FILE's metadata.expectedObjective
# -- and the mid must have HELD each extra campaign's module while it served
# campaign 2 (its PF_ADMISSION held line at FILE's revision), so that release
# is not relayed early. The root serves them in submission order.
burst_later_verdict() {
  python3 - "$WORKDIR" "$EXTRA_SUBMISSIONS" "$EXTRA_DEFINITION" <<'PY'
import json, re, sys
workdir, extra, extra_def = sys.argv[1], int(sys.argv[2]), sys.argv[3]
TOL = 0.005
failed = []
def ok(msg):  print("PASS  " + msg)
def bad(msg): print("FAIL  " + msg); failed.append(msg)
def read(name):
    try:
        with open(workdir + "/" + name, "rb") as handle:
            return handle.read().decode("utf-8", "replace").splitlines()
    except OSError:
        return []
problem = json.load(open(extra_def)).get("problem") or {}
extra_rev = int(problem.get("revision") or 0)
extra_oracle = float((problem.get("metadata") or {}).get("expectedObjective"))
campaigns = [str(i) for i in range(1, extra + 3)]
docs = {}
for index in campaigns:
    try:
        with open(workdir + "/app/results%s.json" % index) as handle:
            docs[index] = json.load(handle)
    except Exception:
        docs[index] = {}
own = (docs["1"].get("overall") or {}).get("objectiveValue")
for index in campaigns:
    code = (read("app%s_exit_code" % index) or ["none"])[0].strip()
    overall = docs[index].get("overall") or {}
    want = own if index in ("1", "2") else extra_oracle
    value = overall.get("objectiveValue")
    good = (code == "0" and overall.get("status") == "optimal" and isinstance(value, (int, float))
            and isinstance(want, (int, float)) and abs(value - want) <= TOL)
    (ok if good else bad)("campaign %s: app exit %s; %s %s (expected optimal %s, %s)" % (
        index, code, overall.get("status"), value, want,
        "its own definition" if index in ("1", "2") else "the extra definition's"))
mid_ids = [l.strip() for l in read("rmp2/pf_Rmp_Service_Id.ini") if l.strip()]
mid = mid_ids[0] if mid_ids else "1048"
held = set()
for line in read("rmp2.out"):
    m = re.search(r"PF_ADMISSION held service=%s revision=%d module=\d+ campaign=\S+ held=(\S+) position=" % (re.escape(mid), extra_rev), line)
    if m:
        held.add(m.group(1))
for index in campaigns[2:]:
    cid = docs[index].get("correlationId") or ""
    token = cid.rsplit(".", 1)[-1] if cid else ""
    (ok if token and token in held else bad)(
        "the mid %s held campaign %s's module (revision %d, submission %s) while it served campaign 2" % (mid, index, extra_rev, token or "-"))
cids = {}
for index in campaigns:
    cid = docs[index].get("correlationId")
    if cid:
        cids[cid] = int(index)
served = []
for line in read("rmp.out"):
    m = re.search(r"Published OVERALL_RESULTS to service \d+ \(correlation ([^)]+)\)", line)
    if m and m.group(1) in cids:
        served.append(cids[m.group(1)])
want_order = [int(i) for i in campaigns]
(ok if served == want_order else bad)("the root served the campaigns in submission order %s (expected %s)" % (served, want_order))
sys.exit(1 if failed else 0)
PY
}

burst_verdict() {
  python3 - "$WORKDIR" "$EXTRA_SUBMISSIONS" <<'PY'
import json, re, sys
workdir, extra = sys.argv[1], int(sys.argv[2])
TOL = 0.005
failed = []
def ok(msg):  print("PASS  " + msg)
def bad(msg): print("FAIL  " + msg); failed.append(msg)
def read(name):
    try:
        with open(workdir + "/" + name, "rb") as handle:
            return handle.read().decode("utf-8", "replace").splitlines()
    except OSError:
        return []
campaigns = [str(i) for i in range(1, extra + 3)]
docs = {}
for index in campaigns:
    code = (read("app%s_exit_code" % index) or ["none"])[0].strip()
    if index == "1":
        (ok if code == "0" else bad)("campaign 1: app exit %s" % code)
    try:
        with open(workdir + "/app/results%s.json" % index) as handle:
            docs[index] = json.load(handle)
    except Exception:
        docs[index] = {}
oracle = (docs["1"].get("overall") or {}).get("objectiveValue")
overall1 = docs["1"].get("overall") or {}
good1 = overall1.get("status") == "optimal" and isinstance(oracle, (int, float))
(ok if good1 else bad)("campaign 1 (before the burst): %s %s" % (overall1.get("status"), oracle))
# Every campaign of the burst ENDS ON AN ENVELOPE -- a named outcome, never the
# results timeout (exit 3) a discarded module left its application in. Whether
# each is optimal is NOT this lane's verdict: while the master holds campaign 2
# its leaves (and later the mid) adopt every newer module of the same revision
# on arrival, so the older campaigns' requests are dropped as
# pricing.foreign_submission; NOTE lines name it.
for index in campaigns[1:]:
    code = (read("app%s_exit_code" % index) or ["none"])[0].strip()
    overall = docs[index].get("overall") or {}
    (ok if code not in ("3", "timeout", "none") else bad)(
        "campaign %s: ended on an envelope (app exit %s; %s %s)" % (index, code, overall.get("status"), overall.get("objectiveValue")))
    for e in docs[index].get("serviceErrors") or []:
        print("NOTE  campaign %s: serviceErrors code=%s origin=%s scope=%s" % (index, e.get("code"), e.get("originServiceId"), e.get("scope")))
for stream in ("rmp", "rmp2"):
    lost = [l for l in read(stream + ".err") if "did not collect the previous RMP module" in l]
    (ok if not lost else bad)("%s: no RMP module discarded (%d)" % (stream, len(lost)))
# Served in order: the root published each campaign's final envelope in the
# order the campaigns were submitted (its OVERALL_RESULTS lines, matched to
# each application's correlation id).
cids = {}
for index in campaigns:
    cid = docs[index].get("correlationId")
    if cid:
        cids[cid] = int(index)
served = []
for line in read("rmp.out"):
    m = re.search(r"Published OVERALL_RESULTS to service \d+ \(correlation ([^)]+)\)", line)
    if m and m.group(1) in cids:
        served.append(cids[m.group(1)])
# Past the root's bound (16 waiting behind campaign 2, so
# campaign 19 on) a submission is refused, and the root serves the others.
refused_expected = [i for i in campaigns if int(i) >= 19]
expected = [int(i) for i in campaigns if i not in refused_expected]
(ok if served == expected else bad)("the root served the campaigns in submission order %s (expected %s)" % (served, expected))
# No starvation: while the master holds campaign 2 and the burst's modules
# arrive, no master declares a matched peer not alive -- the RMP's one inbound
# DDS thread keeps serving its DataReaders (a listener that spins it for 60 s
# sends every peer not alive at the 15 s lease).
hold_from = resume_at = None
for line in read("command_trace.txt"):
    m = re.match(r"holding \d+ s from (\S+)", line)
    if m: hold_from = m.group(1)
    m = re.match(r"command resume: exit \S+ at (\S+)", line)
    if m: resume_at = m.group(1)
for stream in ("rmp", "rmp2"):
    lost = []
    for line in read(stream + ".err"):
        if '"code":"transport.liveliness_lost"' in line and "not_alive_count_change=1" in line:
            t = re.search(r'"timestamp":"[^T]*T([0-9:.]+)', line)
            if t and hold_from and resume_at and hold_from <= t.group(1) <= resume_at:
                lost.append(t.group(1))
    (ok if hold_from and resume_at and not lost else bad)(
        "%s: no matched peer went not alive during the hold %s..%s (%d)" % (stream, hold_from, resume_at, len(lost)))
for line in read("command_trace.txt"):
    if line.startswith(("campaign ", "holding ", "command ")):
        print("NOTE  trace: %s" % line)
for index in campaigns[1:]:
    for stream in ("rmp", "rmp2", "sub1", "sub2", "sub3"):
        n = sum(1 for line in read(stream + ".err") if '"code":"pricing.foreign_submission"' in line)
        if n and index == campaigns[1]:
            print("NOTE  %s: pricing.foreign_submission records %d" % (stream, n))
for stream in ("rmp", "rmp2"):
    for line in read(stream + ".err"):
        if "did not collect the previous RMP module" in line or "outcome=module_refused" in line:
            m = re.search(r'"timestamp":"([^"]+)".*"native_detail":"([^"]*)"', line)
            print("NOTE  %s: %s %s" % (stream, m.group(1) if m else "?", (m.group(2) if m else line)[:220]))
    for line in read(stream + ".out"):
        if line.startswith("PF_RMP_MODULE_QUEUED"):
            print("NOTE  %s: %s" % (stream, line.strip()[:220]))
# ONE CAMPAIGN AT A TIME, NONE LOST. Every campaign of
# the burst is SERVED: app exit 0 and optimal at the oracle, each with its own
# envelope. Each submission that waited holds its queued record (pf_App's
# `PF_SUBMISSION queued position=<n> ahead=<n>` line; campaign k waits behind
# campaign 2 and k-3 others, so position=k-2 and ahead=k-2) and every
# submission its started record; and no leaf and no mid dropped a request as
# another campaign's.
for index in refused_expected:
    code = (read("app%s_exit_code" % index) or ["none"])[0].strip()
    codes = [e.get("code") for e in docs[index].get("serviceErrors") or []]
    stamps = [re.search(r'"timestamp":"[^T]*T([0-9:.]+)', l) for l in read("app%s.err" % index)]
    stamps = [m.group(1) for m in stamps if m]
    def secs(t):
        h, mi, se = t.split(":")
        return int(h) * 3600 + int(mi) * 60 + float(se)
    span = (secs(stamps[-1]) - secs(stamps[0])) if len(stamps) >= 2 else None
    good = code == "9" and "state.submission_refused" in codes and span is not None and span <= 10.0
    (ok if good else bad)("campaign %s: refused at once (app exit %s; codes %s; %s s from its first record to its last)" % (
        index, code, codes, "%.3f" % span if span is not None else "?"))
for index in [i for i in campaigns[1:] if i not in refused_expected]:
    code = (read("app%s_exit_code" % index) or ["none"])[0].strip()
    overall = docs[index].get("overall") or {}
    value = overall.get("objectiveValue")
    good = (code == "0" and overall.get("status") == "optimal" and isinstance(oracle, (int, float))
            and isinstance(value, (int, float)) and abs(value - oracle) <= TOL)
    (ok if good else bad)("campaign %s: served (app exit %s; %s %s; oracle %s)" % (
        index, code, overall.get("status"), value, oracle))
for index in campaigns:
    lines = read("app%s.out" % index)
    queued = [l.strip() for l in lines if l.startswith("PF_SUBMISSION queued")]
    started = [l.strip() for l in lines if l.startswith("PF_SUBMISSION started")]
    if index in refused_expected:
        (ok if not queued and not started else bad)("campaign %s: refused, so no queued and no started record (%d, %d)" % (
            index, len(queued), len(started)))
        continue
    if int(index) >= 3:
        want = int(index) - 2
        m = re.search(r"position=(\d+) ahead=(\d+)", queued[0]) if queued else None
        got = (int(m.group(1)), int(m.group(2))) if m else None
        (ok if got == (want, want) else bad)(
            "campaign %s: queued record position=%s ahead=%s (expected %d and %d)" % (
                index, got[0] if got else "none", got[1] if got else "none", want, want))
    (ok if len(started) == 1 else bad)("campaign %s: started record (%d)" % (index, len(started)))
    for line in queued[:1] + started[:1]:
        print("NOTE  campaign %s: %s" % (index, line[:220]))
foreign_total = 0
for stream in ("rmp", "rmp2", "sub1", "sub2", "sub3"):
    foreign_total += sum(1 for line in read(stream + ".err") if '"code":"pricing.foreign_submission"' in line)
(ok if foreign_total == 0 else bad)("no pricing.foreign_submission at the mid or any leaf (%d)" % foreign_total)
print("ASSERT %s  (pf003m-module-burst)" % ("FAIL" if failed else "PASS"))
sys.exit(1 if failed else 0)
PY
}

# request_results at the root (plant) against campaign 1's own
# snapshot, after the start -- the completed campaign must still be servable
# whatever the start did. The document is run_request_results()'s with its
# own id, so its entry in results1.json's nodeResults[] is told apart.
request_results_after_start() {
  local snapshot="$1" problem_id
  problem_id=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["problem"]["id"])' "$WORKDIR/app/$PROBLEM_DEF")
  python3 - "$WORKDIR/app/request_results_after_start.json" "$problem_id" <<'PY2' \
    || fail "could not write the request_results document"
import json, sys
path, problem_id = sys.argv[1], sys.argv[2]
doc = {"schemaVersion": "pf.problem_command.v1",
       "command": {"id": "pf_003_request_results_after_start", "problemId": problem_id,
                   "verb": "request_results",
                   "targets": {"nodeIds": ["plant"]},
                   "applyToChildren": False}}
with open(path, "w") as handle:
    json.dump(doc, handle, indent=2)
    handle.write("\n")
PY2
  echo "--- request_results to plant, after the start ---" | tee -a "$WORKDIR/summary.txt"
  issue_command rr_after_start request_results_after_start.json "$snapshot" 10
}
request_results_after_start_verdict() {
  python3 - "$WORKDIR" <<'PY2'
import json, sys
workdir = sys.argv[1]
failed = []
def ok(msg):  print("PASS  " + msg)
def bad(msg): print("FAIL  " + msg); failed.append(msg)
def read(name):
    try:
        with open(workdir + "/" + name, "rb") as handle:
            return handle.read().decode("utf-8", "replace").splitlines()
    except OSError:
        return []
code = (read("cmd_rr_after_start_exit_code") or ["none"])[0].strip()
(ok if code == "0" else bad)("request_results after the start: exit %s" % code)
for line in read("cmd_rr_after_start.out") + read("cmd_rr_after_start.err"):
    if line.startswith(("PF_COMMAND: ack", "PF_COMMAND: NO ACK", "Appended", "  serviceErrors:", "ERROR")):
        print("NOTE  request_results after the start: %s" % line.strip()[:220])
try:
    with open(workdir + "/app/results1.json") as handle:
        doc = json.load(handle)
except Exception:
    doc = {}
appended = [e for e in doc.get("nodeResults") or [] if e.get("commandId") == "pf_003_request_results_after_start"]
(ok if appended else bad)("request_results after the start: %d nodeResults entr(ies) appended to results1.json (expected at least 1)" % len(appended))
for e in appended:
    env = e.get("envelope") or {}
    print("NOTE  appended producer=%s scope=%s status=%s objective=%s"
          % (e.get("producerServiceId"), env.get("scope"), env.get("status"), env.get("objectiveValue")))
print("ASSERT %s  (request-results-after-start)" % ("FAIL" if failed else "PASS"))
sys.exit(1 if failed else 0)
PY2
}

# THE REFUSED START. The root's stream offsets
# at a point after the start (rr: before request_results; solve2: before
# solve 2 is submitted), so the verdict reads only what followed the start.
start_refused_mark() {
  local tag="$1"
  wc -l < "$WORKDIR/rmp.out" | tr -d ' ' > "$WORKDIR/refused_${tag}_out_offset"
  wc -l < "$WORKDIR/rmp.err" | tr -d ' ' > "$WORKDIR/refused_${tag}_err_offset"
  wc -l < "$WORKDIR/rmp2.out" | tr -d ' ' > "$WORKDIR/refused_${tag}_mid_out_offset"
}
# The verdict: the root's refusal line for WHERE, whole, exactly once; the
# guard's record (command.start_after_update, trigger=cmd_SOLVE,
# outcome=rejected) after the start; nothing solved between the start and the
# next thing the lane sends (request_results with --request-results-after-start,
# whose served results are request_results_after_start_verdict's; else solve
# 2): no root envelope, no inner campaign begun at the mid; and the start's
# sender exit 0 -- a refused start exits 0 at its sender, asserted as it is.
start_refused_verdict() {
  python3 - "$WORKDIR" "$EXPECT_START_REFUSED" "$ROOT_SERVICE_ID" "$REQUEST_RESULTS_AFTER_START" <<'PY2'
import sys
workdir, where, root, rr = sys.argv[1], sys.argv[2], sys.argv[3], sys.argv[4]
failed = []
def ok(msg):  print("PASS  " + msg)
def bad(msg): print("FAIL  " + msg); failed.append(msg)
def read(name):
    try:
        with open(workdir + "/" + name, "rb") as handle:
            return handle.read().decode("utf-8", "replace").splitlines()
    except OSError:
        return []
def offset(name):
    return int((read(name) or ["0"])[0] or 0)
tail = "the campaign stays completed." if where == "completed" else "the master stays ready."
line = "PF_CONTROL: RMP %s refused start (command.start_after_update); %s" % (root, tail)
out, err, mid = read("rmp.out"), read("rmp.err"), read("rmp2.out")
whole = [l for l in out if l == line]
(ok if len(whole) == 1 else bad)("the root's refusal line, whole, exactly once (%d): %s" % (len(whole), line))
start_out, start_err = offset("start_rmp_out_offset"), offset("start_rmp_err_offset")
(ok if line in out[start_out:] else bad)("the refusal line follows the start (rmp.out line %d on)" % (start_out + 1))
guard = [l for l in err[start_err:] if '"code":"command.start_after_update"' in l
         and "trigger=cmd_SOLVE" in l and "outcome=rejected" in l]
(ok if guard else bad)("the guard's record after the start: command.start_after_update trigger=cmd_SOLVE outcome=rejected (%d)" % len(guard))
end = "rr" if rr == "1" else "solve2"
end_out, end_mid = offset("refused_%s_out_offset" % end), offset("refused_%s_mid_out_offset" % end)
start_mid = offset("start_rmp2_out_offset")
envelopes = [l for l in out[start_out:end_out] if "Published OVERALL_RESULTS" in l]
inner = [l for l in mid[start_mid:end_mid] if "PF_MID_INNER_BEGIN" in l]
(ok if not envelopes and not inner else bad)(
    "nothing solved between the start and %s: %d root envelope(s), %d inner campaign(s) begun at the mid"
    % ("request_results" if rr == "1" else "solve 2", len(envelopes), len(inner)))
code = (read("cmd_start_exit_code") or ["none"])[0].strip()
(ok if code == "0" else bad)("the start's sender: exit %s (a refused start exits 0 at its sender, as it is)" % code)
for l in guard[:1]:
    print("NOTE  guard: %s" % l[:300])
print("ASSERT %s  (start-refused-%s)" % ("FAIL" if failed else "PASS", where))
sys.exit(1 if failed else 0)
PY2
}

# Under --expect-start-refused ready, the update the lane
# ran is the root's (--update-doc
# tests/fixtures/bh2/exec-update-pf003m/update_root_caps.json), and its
# verdict is that document's, as the client prints it: the set is the root and
# the mid, reason execution_changed, two
# modules; the root adopted revision 2 before the start; both solves optimal
# at the oracle; the three negative controls exit 4.
start_refused_update_verdict() {
  python3 - "$WORKDIR" "$ROOT_SERVICE_ID" <<'PY2'
import json, re, sys
workdir, root = sys.argv[1], sys.argv[2]
TOL = 0.005                      # assert_nested.sh's ORACLE_TOL
failed = []
def ok(msg):  print("PASS  " + msg)
def bad(msg): print("FAIL  " + msg); failed.append(msg)
def read(name):
    try:
        with open(workdir + "/" + name, "rb") as handle:
            return handle.read().decode("utf-8", "replace").splitlines()
    except OSError:
        return []
for index, doc in (("1", "results1.json"), ("2", "results3.json")):
    code = (read("app%s_exit_code" % index) or ["none"])[0].strip()
    try:
        with open(workdir + "/app/" + doc) as handle:
            overall = json.load(handle).get("overall") or {}
    except Exception:
        overall = {}
    value = overall.get("objectiveValue")
    good = code == "0" and overall.get("status") == "optimal" and isinstance(value, (int, float)) and abs(value - 5.0) <= TOL
    (ok if good else bad)("solve %s: app exit %s; %s %s (oracle 5.0)" % (index, code, overall.get("status"), value))
code = (read("upd_apply_exit_code") or ["none"])[0].strip()
(ok if code == "0" else bad)("update (the root's): exit %s" % code)
upd = read("upd_apply.out")
want = ["PF_REPUBLISH level=0 nodeId=plant moduleId=%s role=rmp_module revision=2 reason=execution_changed",
        "PF_REPUBLISH level=1 nodeId=line_m moduleId=%s role=mid_rmp_module revision=2 reason=execution_changed"]
got = [l.strip() for l in upd if l.startswith("PF_REPUBLISH level=")]
shape = [re.sub(r"moduleId=\d+", "moduleId=%s", l) for l in got]
(ok if shape == want else bad)("republish set: the root and the mid, execution_changed (%d line(s): %s)" % (len(got), "; ".join(got)))
count = [l.strip() for l in upd if l.startswith("PF_REPUBLISH_COUNT")]
(ok if count == ["PF_REPUBLISH_COUNT 2"] else bad)("republish count: %s" % (count or "none"))
out = read("rmp.out")
start = int((read("start_rmp_out_offset") or ["0"])[0] or 0)
adopted = [i for i, l in enumerate(out) if l.startswith("PF_UPDATE adopted service=%s revision=2 " % root)]
(ok if adopted and adopted[0] < start else bad)(
    "the root adopted revision 2 before the start (rmp.out line %s; the start at line %d)" % (adopted[0] + 1 if adopted else "none", start + 1))
for label in ("stale", "wrongid", "smuggle"):
    code = (read("upd_%s_exit_code" % label) or ["none"])[0].strip()
    (ok if code == "4" else bad)("negative control (%s): exit %s (expected 4)" % (label, code))
print("ASSERT %s  (pf003m-upd-root)" % ("FAIL" if failed else "PASS"))
sys.exit(1 if failed else 0)
PY2
}

# `start` at the root (plant) against campaign 1's own
# snapshot -- what it does, measured. start_after_update()'s shape with the
# snapshot as a parameter; the command document is start_mid.json with its
# target and id changed, no fixture touched. The stream offsets let the notes
# (start_after_update_notes(), which reads update_trace.txt) read only what
# followed it.
start_against_snapshot() {
  local snapshot="$1" before have waited=0 limit s
  sed -e 's/"line_m"/"plant"/' -e 's/"pf_003_start_mid"/"pf_003_start_plant"/' \
    "$FIXTURE_DIR/start_mid.json" > "$WORKDIR/app/start_plant.json" \
    || fail "could not write the start document for plant"
  grep -qF '"plant"' "$WORKDIR/app/start_plant.json" || fail "the start document does not name plant"
  for s in rmp rmp2 sub1 sub2 sub3; do
    wc -l < "$WORKDIR/$s.out" | tr -d ' ' > "$WORKDIR/start_${s}_out_offset"
    wc -l < "$WORKDIR/$s.err" | tr -d ' ' > "$WORKDIR/start_${s}_err_offset"
  done
  before=$(grep -acF 'Published OVERALL_RESULTS' "$WORKDIR/rmp.out" 2>/dev/null)
  [ -n "$before" ] || before=0
  echo "--- start at plant, against $snapshot ---" | tee -a "$WORKDIR/summary.txt"
  issue_command start start_plant.json "$snapshot" 60
  limit=$(( (${WINDOW_SECONDS:-$TIMEOUT} + 30) * 10 ))
  if [ "$(cat "$WORKDIR/cmd_start_exit_code" 2>/dev/null)" != 0 ]; then
    limit=0
  fi
  # A start the lane expects refused has no result to wait
  # for; the runner waits (at most 30 s) for the root's refusal line instead.
  if [ -n "$EXPECT_START_REFUSED" ]; then
    limit=0
    while [ "$waited" -lt 300 ]; do
      grep -aqF "PF_CONTROL: RMP $ROOT_SERVICE_ID refused start (command.start_after_update)" "$WORKDIR/rmp.out" 2>/dev/null && break
      sleep 0.1
      waited=$((waited + 1))
    done
    printf 'start: refusal line awaited %s ms at %s\n' "$((waited * 100))" "$(date -u +%H:%M:%S.%3N)" >> "$CMD_TRACE"
    waited=0
  fi
  while [ "$waited" -lt "$limit" ]; do
    have=$(grep -acF 'Published OVERALL_RESULTS' "$WORKDIR/rmp.out" 2>/dev/null)
    [ -n "$have" ] || have=0
    [ "$have" -gt "$before" ] && break
    sleep 0.1
    waited=$((waited + 1))
  done
  printf 'start: root results lines %s -> %s at %s\n' "$before" "${have:-$before}" "$(date -u +%H:%M:%S.%3N)" >> "$CMD_TRACE"
}
run_start_lane() {
  CMD_TRACE="$WORKDIR/update_trace.txt"
  : > "$CMD_TRACE"
  echo "--- campaign 1 (its snapshot is the start's) ---" | tee -a "$WORKDIR/summary.txt"
  start_campaign 1 results1.json
  await_campaign || true
  [ -s "$WORKDIR/app/results1.json.topology.json" ] \
    || fail "campaign 1 wrote no topology snapshot at app/results1.json.topology.json"
  start_against_snapshot results1.json.topology.json
}

wait_for_master_paused() {
  local id="$1" stream="$2" limit="${3:-1500}" waited=0
  while [ "$waited" -lt "$limit" ]; do
    if grep -qaF "PF_CONTROL: RMP $id will pause" "$WORKDIR/$stream.out" 2>/dev/null; then
      printf 'observed %s paused at %s\n' "$id" "$(date -u +%H:%M:%S.%3N)" >> "$CMD_TRACE"
      return 0
    fi
    sleep 0.02
    waited=$((waited + 1))
  done
  printf '%s pause NEVER observed within limit\n' "$id" >> "$CMD_TRACE"
  return 1
}
wait_for_master_held() {
  local id="$1" stream="$2" limit="${3:-3000}" waited=0
  while [ "$waited" -lt "$limit" ]; do
    if grep -qaF "PF_CONTROL: RMP $id is paused at a round boundary" "$WORKDIR/$stream.out" 2>/dev/null; then
      printf 'observed %s held in its pause loop at %s\n' "$id" "$(date -u +%H:%M:%S.%3N)" >> "$CMD_TRACE"
      return 0
    fi
    sleep 0.02
    waited=$((waited + 1))
  done
  printf '%s never entered its pause loop within the bound; resuming anyway\n' "$id" >> "$CMD_TRACE"
  return 1
}

pause_before_submit_verdict() {
  local d
  d=$(dir_for_sub_id "$LEAF_L_ID") || { echo "FAIL  staging: no directory carries L's id"; return 1; }
  python3 - "$WORKDIR" "$d" "$LEAF_L_ID" <<'PY'
import json, re, sys
workdir, leafdir, leaf = sys.argv[1], sys.argv[2], sys.argv[3]
TOL = 0.005                      # assert_nested.sh's ORACLE_TOL
failed = []
def ok(msg):  print("PASS  " + msg)
def bad(msg): print("FAIL  " + msg); failed.append(msg)
def read(name):
    with open(workdir + "/" + name, "rb") as handle:
        return handle.read().decode("utf-8", "replace").splitlines()

# a campaign that finishes over a stand-in for the paused or stopped block claims no proof of the original
# problem: it ends feasible, exit 10 (the honest end); exit 11 is an optimal answer with a substituted block
for index, want in (("1", "0"), ("2", "10")):
    code = read("app%s_exit_code" % index)[0].strip()
    (ok if code == want else bad)("campaign %s: app exit %s" % (index, code))
for label in ("pause", "resume"):
    code = read("cmd_%s_exit_code" % label)[0].strip()
    (ok if code == "0" else bad)("command %s: exit %s" % (label, code))

# The leaf's request-gate records for campaign 2, with the iteration each
# answers. Every one must carry a real iteration: 0 is what an ack carries.
leaf_from = int(read("pbs_leaf_offset")[0])
gate = re.compile(r"PF_CONTROL: subproblem %s is paused; answering the pricing request \(iteration (\d+)\)" % leaf)
leaf_iters = [int(m.group(1)) for m in (gate.search(l) for l in read(leafdir + ".out")[leaf_from:]) if m]
if leaf_iters and all(i != 0 for i in leaf_iters):
    ok("leaf: %d request-gate pause record(s), iteration(s) %s, none 0" % (len(leaf_iters), leaf_iters))
else:
    bad("leaf: request-gate pause records %r (expected at least one, none with iteration 0)" % leaf_iters)

# The root's routing lines for L in campaign 2: exactly one per request-gate
# record, at that record's iteration. The root's own republication of each
# pause carries the same triple and must route nothing.
#
# A line at iteration 0 would be the COMMAND ACK's path, not a request's: a
# master drops its own records before the hook, and an ack that released no
# request parks nothing, so the count is ASSERTED to be 0 (measured otherwise:
# a pre-submit ack parked by the first drain as a Paused outcome with
# iterCount 0, and the root routing its own republication of it).
root_from = int(read("pbs_root_offset")[0])
routed = []
for line in read("rmp.err")[root_from:]:
    m = re.search(r"phase=reply; block=(-?\d+); subproblem_service_id=%s; iteration=(\d+); outcome=pause_routed" % leaf, line)
    if m:
        routed.append(int(m.group(2)))
request_routed = [i for i in routed if i != 0]
if request_routed and request_routed == leaf_iters:
    ok("root: one pause routing line per request-gate record (%d), iteration(s) %s; the echo routed nothing"
       % (len(request_routed), request_routed))
else:
    bad("root: request pause routing iterations %r, leaf request-gate iterations %r (expected equal)"
        % (request_routed, leaf_iters))
at_zero = len(routed) - len(request_routed)
(ok if at_zero == 0 else bad)("root: %d pause routing line(s) at iteration 0 (expected 0: an ack is routed only at the iteration it released)"
    % at_zero)
# What the root did with the command ack, counted: a Paused outcome
# parked at iteration 0, and the hook's and the drain's ack lines.
root_tail = read("rmp.err")[root_from:]
def count(pattern):
    rx = re.compile(pattern)
    return sum(1 for l in root_tail if rx.search(l))
# A skip record (cause=paused at iteration 0) is followed by its
# `outcome=round_skipped` line for the same round and block, and is a skipped
# round, not a park.
zero_parks = 0
for index, line in enumerate(root_tail):
    m = re.search(r"event=no_solution; block=(-?\d+); subproblem_service_id=%s; cause=paused; round=(\d+); iteration=0;" % leaf, line)
    if m:
        skip = "phase=publish; round=%s; block=%s; subproblem_service_id=%s;" % (m.group(2), m.group(1), leaf)
        if not any(skip in a and "outcome=round_skipped" in a for a in root_tail[index + 1:index + 6]):
            zero_parks += 1
print("NOTE  root: %d no_solution park(s) at iteration 0 for L; pause_ack_observed %d; pause_ack_not_parked %d"
      % (zero_parks,
         count(r"subproblem_service_id=%s; iteration=0; outcome=pause_ack_observed" % leaf),
         count(r"subproblem_service_id=%s; iteration=0; round=\d+; outcome=pause_ack_not_parked" % leaf)))

docs = {}
for index in ("1", "2"):
    with open(workdir + "/app/results%s.json" % index) as handle:
        docs[index] = json.load(handle)["overall"]
for index in ("1", "2"):
    status = docs[index].get("status")
    # a campaign that finishes over a stand-in for the paused or stopped block claims no proof of the original
    # problem: feasible
    (ok if status == ("optimal" if index == "1" else "feasible") else bad)("campaign %s: status %s" % (index, status))
v1, v2 = docs["1"].get("objectiveValue"), docs["2"].get("objectiveValue")
if isinstance(v1, (int, float)) and isinstance(v2, (int, float)) and abs(v1 - v2) <= TOL:
    ok("objective: paused campaign %.6g, undegraded campaign %.6g (+/-%.3f)" % (v2, v1, TOL))
else:
    bad("objective: paused campaign %r, undegraded campaign %r" % (v2, v1))

d1, d2 = docs["1"].get("degradedBlocks") or [], docs["2"].get("degradedBlocks") or []
(ok if not d1 else bad)("campaign 1: no degraded block (%r)" % d1)
first = d2[0] if d2 else {}
if str(first.get("subproblemServiceId")) == leaf and first.get("reason") == "child_reported_state":
    ok("campaign 2: degradedBlocks[0] is L's block %s, reason child_reported_state" % first.get("blockId"))
else:
    bad("campaign 2: degradedBlocks %r (expected [0] on L with reason child_reported_state)" % d2)
reasons = sorted(set(e.get("reason") for e in d2))
(ok if reasons == ["child_reported_state"] else bad)("campaign 2: degraded reasons %s (no reply_timeout)" % reasons)

# L's substitution counts one skipped round per round the root actually
# skipped L -- one `outcome=round_skipped` line each. A pause ack's own park
# counted by recordSubstitution() as a second Paused outcome for one request
# makes the envelope say 4 against 3 such lines; asserted, so
# that artifact stays gone.
subs = [e for e in (docs["2"].get("provenance") or {}).get("substitutedBlocks") or []
        if str(e.get("subproblemServiceId")) == leaf]
skip_rx = re.compile(r"phase=publish; round=\d+; block=-?\d+; subproblem_service_id=%s; iteration=\d+; outcome=round_skipped" % leaf)
skip_lines = sum(1 for l in root_tail if skip_rx.search(l))
got_skipped = subs[0].get("roundsSkipped") if subs else None
(ok if got_skipped == skip_lines else bad)(
    "campaign 2: L's substitutedBlocks roundsSkipped %r = %d round_skipped line(s) for L" % (got_skipped, skip_lines))

print("ASSERT %s  (pf003m-pause-before-submit)" % ("FAIL" if failed else "PASS"))
sys.exit(1 if failed else 0)
PY
}

# The verdict for --pause-target cell_c1. It reads the MID's stream:
# C1 is the mid's child, and every root request starts a fresh inner campaign
# whose first request to C1 meets the pause. The leaf's request gate says which
# iterations it answered; the mid must route exactly one pause per such
# iteration and park exactly one Paused outcome per such iteration -- none at
# iteration 0 (a command ack released nothing) and none at an iteration the
# leaf never answered (a stale or echoed request pause). The root's envelope is
# the oracle only: pf003m's returnScopes is `overall`, so the mid's degradation
# is not returned and the root's degradedBlocks is []. The mid
# names C1's block on its answer (the SUBSTITUTED
# option), so campaign 2's root envelope lists it in substitutedBlocks -- C1's
# id, cause paused -- and it ends feasible, exit 10; campaign 1 lists none, exit 0.
# THE STOP VERDICT.
# Campaign 1 and campaign 3 (the definition again, after the
# stop) exit 0, optimal, nothing listed. Campaign 2, a stop aimed at the
# node while the root held it: under substitute (C1) it COMPLETES without the
# node -- feasible, exit 10, at campaign 1's objective, pricing mixed, C1's
# block the one entry with the cause stopped, the mid's park and its
# PF_MID_SUBSTITUTED naming the cause; under abort (C1), or at a mid (never
# substituted), it ends HALTED -- exit 12, status halted, no
# serviceErrors in the envelope, the diagnostics naming the stopped service.
# Either way the stopped node said so ONCE and answered at least one request
# with the code, at that request's iteration.
stop_verdict() {
  local d target_id
  if [ "$STOP_TARGET" = cell_c1 ]; then
    target_id="$CELL_C1_ID"
    d=$(dir_for_sub_id "$CELL_C1_ID") || { echo "FAIL  staging: no directory carries C1's id"; return 1; }
  elif [ "$STOP_TARGET" = plant ]; then
    target_id="$ROOT_SERVICE_ID"; d="rmp"
  else
    target_id="$MID_SERVICE_ID"; d="rmp2"
  fi
  python3 - "$WORKDIR" "$d" "$target_id" "$STOP_TARGET" "$STOP_POLICY" <<'PYS'
import json, re, sys
workdir, nodedir, target, name, policy = sys.argv[1:6]
TOL = 0.005                      # assert_nested.sh's ORACLE_TOL
halted = not (name == "cell_c1" and policy == "substitute")
failed = []
def ok(msg):  print("PASS  " + msg)
def bad(msg): print("FAIL  " + msg); failed.append(msg)
def read(fname):
    try:
        with open(workdir + "/" + fname, "rb") as handle:
            return handle.read().decode("utf-8", "replace").splitlines()
    except OSError:
        return []
# a campaign that finishes over a stand-in for the paused or stopped block claims no proof of the original
# problem: it ends feasible, exit 10 (the honest end); exit 11 is an optimal answer with a substituted block
for index, want in (("1", "0"), ("2", "12" if halted else "10"), ("3", "0")):
    code = (read("app%s_exit_code" % index) or ["none"])[0].strip()
    (ok if code == want else bad)("campaign %s: app exit %s (expected %s)" % (index, code, want))
code = (read("cmd_stop_hold_exit_code") or ["none"])[0].strip()
(ok if code == "0" else bad)("command stop %s: exit %s" % (name, code))
who = "subproblem" if name == "cell_c1" else "RMP"
if name == "plant":
    # the root's own stop: said once, as a campaign in flight that ends with a final halted envelope
    said = [l for l in read(nodedir + ".out")
            if l.startswith("HALT: the root's campaign in flight ends with a final halted envelope.")]
    bare, gate = said, []
else:
    said = [l for l in read(nodedir + ".out")
            if l.startswith("PF_CONTROL: %s %s stopped by command; answering requests with state.subproblem_stopped and not solving." % (who, target))]
    bare = [l for l in said if " iteration=" not in l]
    gate = [int(m.group(1)) for m in (re.search(r" iteration=(\d+) correlation_id=", l) for l in said) if m]
(ok if len(bare) == 1 else bad)("%s (%s): the stop said %d time(s) (expected once)" % (name, target, len(bare)))
if name == "plant":
    pass
elif name == "cell_c1":
    (ok if gate and all(i != 0 for i in gate) else bad)(
        "%s: request(s) answered state.subproblem_stopped at iteration(s) %s (expected at least one, none 0)" % (name, gate))
else:
    print("NOTE  %s: request(s) answered state.subproblem_stopped at iteration(s) %s" % (name, gate))
docs = {}
for index in ("1", "2", "3"):
    try:
        with open(workdir + "/app/results%s.json" % index) as handle:
            docs[index] = json.load(handle).get("overall") or {}
    except (OSError, ValueError):
        docs[index] = {}
def subs(index):
    return [(e.get("subproblemServiceId"), e.get("cause"))
            for e in (docs[index].get("provenance") or {}).get("substitutedBlocks") or []]
for index in ("1", "3"):
    (ok if docs[index].get("status") == "optimal" and subs(index) == [] else bad)(
        "campaign %s: status %r, substitutedBlocks %r (expected optimal, none)" % (index, docs[index].get("status"), subs(index)))
v1, v2 = docs["1"].get("objectiveValue"), docs["2"].get("objectiveValue")
if not halted:
    # a campaign that finishes over a stand-in for the paused or stopped block claims no proof of the original
    # problem: feasible
    (ok if docs["2"].get("status") == "feasible" else bad)("campaign 2: status %r (expected feasible)" % docs["2"].get("status"))
    if isinstance(v1, (int, float)) and isinstance(v2, (int, float)) and abs(v1 - v2) <= TOL:
        ok("campaign 2: objective %.6g, campaign 1 %.6g (+/-%.3f)" % (v2, v1, TOL))
    else:
        bad("campaign 2: objective %r, campaign 1 %r" % (v2, v1))
    pricing = (docs["2"].get("provenance") or {}).get("pricing")
    (ok if pricing == "mixed" else bad)("campaign 2: pricing %r (expected mixed)" % pricing)
    (ok if subs("2") == [(int(target), "stopped")] else bad)(
        "campaign 2: substitutedBlocks %r (expected C1's one entry, cause stopped)" % subs("2"))
    mid = read("rmp2.out")
    named = [l for l in mid if l.startswith("PF_MID_SUBSTITUTED ") and l.endswith("cause=stopped")]
    (ok if named else bad)("mid: PF_MID_SUBSTITUTED with the cause stopped (%d line(s))" % len(named))
else:
    status = docs["2"].get("status")
    (ok if status == "halted" else bad)("campaign 2: status %r (expected halted)" % status)
    errors = docs["2"].get("serviceErrors") or []
    (ok if errors == [] else bad)("campaign 2: envelope serviceErrors %d (expected none: an operator's stop is not a failure)" % len(errors))
    diag = " | ".join(docs["2"].get("diagnostics") or [])
    if name == "plant":
        (ok if "halted: a stop (cmd_HALT) reached the root" in diag else bad)(
            "campaign 2: diagnostics name the stop that reached the root: %s" % diag[:300])
    else:
        (ok if "halted: a stop (cmd_HALT)" in diag and target in diag else bad)(
            "campaign 2: diagnostics name the stop and service %s: %s" % (target, diag[:300]))
if name != "plant":
    parks = [l for l in read("rmp2.err" if name == "cell_c1" else "rmp.err")
             if "event=no_solution" in l and "subproblem_service_id=%s;" % target in l and "cause=stopped" in l]
    (ok if parks else bad)("%s's parent parked the cause stopped (%d record(s))" % (name, len(parks)))
print("ASSERT %s  (pf003m-stop-%s-%s)" % ("FAIL" if failed else "PASS", name, policy))
sys.exit(1 if failed else 0)
PYS
}

pause_before_submit_c1_verdict() {
  local d
  d=$(dir_for_sub_id "$CELL_C1_ID") || { echo "FAIL  staging: no directory carries C1's id"; return 1; }
  python3 - "$WORKDIR" "$d" "$CELL_C1_ID" <<'PY'
import collections, json, re, sys
workdir, leafdir, leaf = sys.argv[1], sys.argv[2], sys.argv[3]
TOL = 0.005                      # assert_nested.sh's ORACLE_TOL
failed = []
def ok(msg):  print("PASS  " + msg)
def bad(msg): print("FAIL  " + msg); failed.append(msg)
def read(name):
    with open(workdir + "/" + name, "rb") as handle:
        return handle.read().decode("utf-8", "replace").splitlines()

# a campaign that finishes over a stand-in for the paused or stopped block claims no proof of the original
# problem: it ends feasible, exit 10 (the honest end); exit 11 is an optimal answer with a substituted block
for index, want in (("1", "0"), ("2", "10")):
    code = read("app%s_exit_code" % index)[0].strip()
    (ok if code == want else bad)("campaign %s: app exit %s" % (index, code))
for label in ("pause", "resume"):
    code = read("cmd_%s_exit_code" % label)[0].strip()
    (ok if code == "0" else bad)("command %s: exit %s" % (label, code))

leaf_from = int(read("pbs_leaf_offset")[0])
gate = re.compile(r"PF_CONTROL: subproblem %s is paused; answering the pricing request \(iteration (\d+)\)" % leaf)
leaf_iters = [int(m.group(1)) for m in (gate.search(l) for l in read(leafdir + ".out")[leaf_from:]) if m]
if leaf_iters and all(i != 0 for i in leaf_iters):
    ok("leaf C1: %d request-gate pause record(s), iteration(s) %s, none 0" % (len(leaf_iters), leaf_iters))
else:
    bad("leaf C1: request-gate pause records %r (expected at least one, none with iteration 0)" % leaf_iters)
want = collections.Counter(leaf_iters)

# The mid's stream for campaign 2. An inner campaign begins where the mid
# publishes round 1 to C1's block (sent, or round-skipped).
mid_from = int(read("pbs_mid_offset")[0])
mid = read("rmp2.err")[mid_from:]
route_rx = re.compile(r"phase=reply; block=-?\d+; subproblem_service_id=%s; iteration=(\d+); outcome=pause_routed" % leaf)
park_rx = re.compile(r"event=no_solution; block=(-?\d+); subproblem_service_id=%s; cause=paused; round=(\d+); iteration=(\d+);" % leaf)
begin_rx = re.compile(r"phase=publish; round=1; block=-?\d+; subproblem_service_id=%s;" % leaf)
# A substituted block's per-round skip record is also an event=no_solution line
# and carries the substitution's own cause (paused) at iteration 0.
# It is a skipped ROUND, not a park: its (block, round) has an
# `outcome=round_skipped` publish line right after it, and a block that is
# skipped in a round is never asked in it, so no park can share that pair.
skip_rx = re.compile(r"phase=publish; round=(\d+); block=(-?\d+); subproblem_service_id=%s; iteration=\d+; outcome=round_skipped" % leaf)
lines = list(mid)
routed, parks, per_campaign, zero_per_campaign = [], [], [], []
for index, line in enumerate(lines):
    if begin_rx.search(line):
        per_campaign.append(0)
        zero_per_campaign.append(0)
    m = route_rx.search(line)
    if m:
        routed.append(int(m.group(1)))
    m = park_rx.search(line)
    if m:
        # The skip arm writes its round_skipped line right after the record;
        # a few lines of look-ahead absorb another thread's interleaving.
        for ahead in lines[index + 1:index + 6]:
            n = skip_rx.search(ahead)
            if n and n.group(1) == m.group(2) and n.group(2) == m.group(1):
                m = None
                break
    if m:
        parks.append(int(m.group(3)))
        if per_campaign:
            per_campaign[-1] += 1
            if int(m.group(3)) == 0:
                zero_per_campaign[-1] += 1
print("NOTE  mid: pause routing sequence %s" % routed)
print("NOTE  mid: paused parks per inner campaign %s, of them at iteration 0 %s" % (per_campaign, zero_per_campaign))
at_zero = [i for i in routed if i == 0]
outside = [i for i in routed if i != 0 and i not in want]
(ok if not at_zero else bad)("mid: %d pause routing line(s) at iteration 0 (expected 0)" % len(at_zero))
(ok if not outside else bad)("mid: pause routing line(s) at iterations the leaf never answered %s (expected none)" % outside)
got = collections.Counter(i for i in routed if i != 0)
(ok if got == want else bad)("mid: pause routing per leaf iteration %s, leaf %s (expected exactly one each)"
    % (sorted(got.elements()), sorted(want.elements())))
park_zero = [i for i in parks if i == 0]
(ok if not park_zero else bad)("mid: %d paused park(s) at iteration 0 (expected 0)" % len(park_zero))
gotp = collections.Counter(i for i in parks if i != 0)
(ok if gotp == want else bad)("mid: paused parks per leaf iteration %s, leaf %s (expected exactly one each)"
    % (sorted(gotp.elements()), sorted(want.elements())))
def count(pattern):
    rx = re.compile(pattern)
    return sum(1 for l in mid if rx.search(l))
dropped = [int(m.group(1)) for m in (re.search(r"outcome=own_record_dropped; count=(\d+)", l) for l in mid) if m]
print("NOTE  mid: pause_ack_observed %d; pause_ack_not_parked %d; pause_not_outstanding %d; own_record_dropped counts %s"
      % (count(r"subproblem_service_id=%s; iteration=0; outcome=pause_ack_observed" % leaf),
         count(r"subproblem_service_id=%s; iteration=0; round=\d+; outcome=pause_ack_not_parked" % leaf),
         count(r"subproblem_service_id=%s; iteration=\d+;( round=\d+;)? outcome=pause_not_outstanding" % leaf),
         dropped))

docs = {}
for index in ("1", "2"):
    with open(workdir + "/app/results%s.json" % index) as handle:
        docs[index] = json.load(handle)["overall"]
for index in ("1", "2"):
    status = docs[index].get("status")
    # a campaign that finishes over a stand-in for the paused or stopped block claims no proof of the original
    # problem: feasible
    (ok if status == ("optimal" if index == "1" else "feasible") else bad)("campaign %s: root status %s" % (index, status))
v1, v2 = docs["1"].get("objectiveValue"), docs["2"].get("objectiveValue")
if isinstance(v1, (int, float)) and isinstance(v2, (int, float)) and abs(v1 - v2) <= TOL:
    ok("objective: paused campaign %.6g, undegraded campaign %.6g (+/-%.3f)" % (v2, v1, TOL))
else:
    bad("objective: paused campaign %r, undegraded campaign %r" % (v2, v1))
for index in ("1", "2"):
    blocks = docs[index].get("degradedBlocks")
    (ok if blocks == [] else bad)("campaign %s: root degradedBlocks %r (expected [] under returnScopes overall)"
        % (index, blocks))
subs = {}
for index in ("1", "2"):
    subs[index] = [(e.get("subproblemServiceId"), e.get("cause"))
                   for e in (docs[index].get("provenance") or {}).get("substitutedBlocks") or []]
(ok if subs["1"] == [] and subs["2"] == [(int(leaf), "paused")] else bad)(
    "root substitutedBlocks: campaign 1 %r, campaign 2 %r (expected [] and C1's one entry, cause paused)"
    % (subs["1"], subs["2"]))

print("ASSERT %s  (pf003m-pause-before-submit-c1)" % ("FAIL" if failed else "PASS"))
sys.exit(1 if failed else 0)
PY
}

# THE WINDOW EXHAUSTED IN CAMPAIGN TIME. The
# terminal and the window-expiry code as the application RECEIVES it: every
# campaign app exit 9 and status error; its document holds
# transport.window_exhausted at the mid's scope (the mid's own share of the
# window ran out) and the envelope the mid's solver.invalid_result naming it;
# the application's own window never ran out (no client.results_timeout).
window_exhausted_verdict() {
  python3 - "$WORKDIR" "$MID_SERVICE_ID" <<'PYEOF'
import glob, json, os, re, sys
workdir, mid = sys.argv[1], sys.argv[2]
failed = []
def verdict(good, text):
    print("%s  %s" % ("PASS" if good else "FAIL", text))
    if not good: failed.append(text)
campaigns = sorted(int(m.group(1)) for m in (re.match(r"app(\d+)_exit_code$", os.path.basename(p))
                   for p in glob.glob(workdir + "/app*_exit_code")) if m)
verdict(len(campaigns) >= 2, "campaigns run: %s" % campaigns)
for index in campaigns:
    code = open("%s/app%d_exit_code" % (workdir, index)).read().strip()
    verdict(code == "9", "campaign %d: app exit %s (9: the abort envelope arrived)" % (index, code))
    try:
        doc = json.load(open("%s/app/results%d.json" % (workdir, index)))
    except Exception as error:
        verdict(False, "campaign %d: no results document (%s)" % (index, error)); continue
    overall = doc.get("overall") or {}
    verdict(overall.get("status") == "error", "campaign %d: envelope status %s" % (index, overall.get("status")))
    received = [e for e in doc.get("serviceErrors") or [] if e.get("code") == "transport.window_exhausted"]
    verdict(any(e.get("scope") == "subproblem:%s" % mid for e in received),
            "campaign %d: the application received transport.window_exhausted at subproblem:%s (%d record(s))" % (index, mid, len(received)))
    for e in received[:1]:
        m = re.search(r"window_seconds=(\d+); elapsed_ms=(\d+)", e.get("detail", ""))
        if m: print("NOTE  campaign %d: window_seconds=%s elapsed_ms=%s" % (index, m.group(1), m.group(2)))
    mids = [e for e in overall.get("serviceErrors") or [] if e.get("code") == "solver.invalid_result"
            and e.get("scope") == "subproblem:%s" % mid and "window_exhausted" in e.get("detail", "")]
    verdict(bool(mids), "campaign %d: the envelope names the mid's solver.invalid_result ending window_exhausted" % index)
    own = [e for e in doc.get("serviceErrors") or [] if e.get("code") == "client.results_timeout"]
    verdict(not own, "campaign %d: the application's own window did not run out (no client.results_timeout)" % index)
print("ASSERT %s  (pf003m-window-exhausted)" % ("FAIL" if failed else "PASS"))
sys.exit(1 if failed else 0)
PYEOF
}

# The verdict for --app1-kill-after-ms: THE CLIENT
# LEAVES. Application 1 is sent SIGTERM while its campaign runs (its exit 143
# is the kill, named); application 2 then submits the same definition and must
# complete on ITS OWN envelope -- exit 10, feasible at the oracle over a
# stand-in for the paused leaf's block, the results document under the
# correlation id application 2 minted -- having dropped
# campaign 1's left-behind final as another submission's
# (results.foreign_submission, scope=overall; final=1). Both commands are
# acknowledged. Registered as pf_e2e_pf003m_client_leaves.
client_leaves_verdict() {
  python3 - "$WORKDIR" "$APP1_KILL_AFTER_MS" <<'PY'
import json, re, sys
workdir, kill_ms = sys.argv[1], sys.argv[2]
ORACLE, TOL = 5.0, 0.005
failed = []
def ok(msg):  print("PASS  " + msg)
def bad(msg): print("FAIL  " + msg); failed.append(msg)
def read(name):
    try:
        with open(workdir + "/" + name, "rb") as handle:
            return handle.read().decode("utf-8", "replace").splitlines()
    except OSError:
        return []
code1 = (read("app1_exit_code") or ["none"])[0].strip()
(ok if code1 == "143" else bad)("campaign 1: app exit %s (143: application 1 was sent SIGTERM %s ms after its submission)" % (code1, kill_ms))
code2 = (read("app2_exit_code") or ["none"])[0].strip()
# a campaign that finishes over a stand-in for the paused or stopped block claims no proof of the original
# problem: it ends feasible, exit 10 (the honest end); exit 11 is an optimal answer with a substituted block
(ok if code2 == "10" else bad)("campaign 2: app exit %s" % code2)
for label in ("pause", "resume"):
    code = (read("cmd_%s_exit_code" % label) or ["none"])[0].strip()
    (ok if code == "0" else bad)("command %s: exit %s" % (label, code))
try:
    with open(workdir + "/app/results2.json") as handle:
        doc2 = json.load(handle)
except Exception:
    doc2 = {}
overall = doc2.get("overall") or {}
status, value = overall.get("status"), overall.get("objectiveValue")
# a campaign that finishes over a stand-in for the paused or stopped block claims no proof of the original
# problem: feasible
(ok if status == "feasible" else bad)("campaign 2: status %s" % status)
(ok if isinstance(value, (int, float)) and abs(value - ORACLE) <= TOL else bad)(
    "campaign 2: objective %r (oracle %.1f +/-%.3f)" % (value, ORACLE, TOL))
minted = None
for line in read("app2.out"):
    m = re.match(r"\s*correlationId\s*=\s*(\S+)", line)
    if m:
        minted = m.group(1)
        break
(ok if minted and doc2.get("correlationId") == minted else bad)(
    "campaign 2: completed on its own envelope (the results document's correlation id is the one application 2 minted)")
foreign = [l for l in read("app2.err")
           if "results.foreign_submission" in l and "scope=overall; final=1" in l
           and (minted is None or ("expected_correlation_id=" + minted) in l)]
(ok if foreign else bad)("campaign 2: application 2 dropped campaign 1's final envelope as another submission's (%d results.foreign_submission record(s))" % len(foreign))
print("ASSERT %s  (pf003m-client-leaves)" % ("FAIL" if failed else "PASS"))
sys.exit(1 if failed else 0)
PY
}

# The verdict for --pause-target line_m or plant: a MASTER held
# in its own pause loop. Both campaigns complete optimal at the undegraded
# objective, both commands are acknowledged, and no healthy child's wait of
# campaign 2 ends in transport.timeout after the resume (the pause
# stops the campaign clock). NOTE lines carry what the lanes measure.
pause_master_verdict() {
  python3 - "$WORKDIR" "$PAUSE_TARGET" <<'PY'
import json, re, sys
workdir, target = sys.argv[1], sys.argv[2]
TOL = 0.005
failed = []
def ok(msg):  print("PASS  " + msg)
def bad(msg): print("FAIL  " + msg); failed.append(msg)
def read(name):
    try:
        with open(workdir + "/" + name, "rb") as handle:
            return handle.read().decode("utf-8", "replace").splitlines()
    except OSError:
        return []
for index in ("1", "2"):
    code = (read("app%s_exit_code" % index) or ["none"])[0].strip()
    (ok if code == "0" else bad)("campaign %s: app exit %s" % (index, code))
for label in ("pause", "resume"):
    code = (read("cmd_%s_exit_code" % label) or ["none"])[0].strip()
    (ok if code == "0" else bad)("command %s: exit %s" % (label, code))
docs = {}
for index in ("1", "2"):
    try:
        with open(workdir + "/app/results%s.json" % index) as handle:
            docs[index] = json.load(handle)["overall"]
    except Exception:
        docs[index] = {}
for index in ("1", "2"):
    status = docs[index].get("status")
    (ok if status == "optimal" else bad)("campaign %s: status %s" % (index, status))
v1, v2 = docs["1"].get("objectiveValue"), docs["2"].get("objectiveValue")
if isinstance(v1, (int, float)) and isinstance(v2, (int, float)) and abs(v1 - v2) <= TOL:
    ok("objective: paused campaign %.6g, undegraded campaign %.6g (+/-%.3f)" % (v2, v1, TOL))
else:
    bad("objective: paused campaign %r, undegraded campaign %r" % (v2, v1))
timeouts = []
for stream in ("rmp", "rmp2"):
    for line in read(stream + ".err"):
        if '"code":"transport.timeout"' in line:
            m = re.search(r'"timestamp":"([^"]+)"', line)
            sid = re.search(r"subproblem_service_id=(\d+)|child_service_id=(\d+)|service_id=(\d+)", line)
            timeouts.append("%s %s %s" % (stream, m.group(1) if m else "?", (sid.group(0) if sid else "?")))
(ok if not timeouts else bad)("no transport.timeout on a master stream (%d: %s)" % (len(timeouts), timeouts))
stream = "rmp2" if target == "line_m" else "rmp"
for line in read(stream + ".err"):
    m = re.search(r"phase=deadline; outcome=clock_resumed; held_ms=(\d+); paused_ms_total=(\d+)", line)
    if m:
        print("NOTE  %s: clock_resumed held_ms=%s paused_ms_total=%s" % (stream, m.group(1), m.group(2)))
waits = []
for line in read(stream + ".err"):
    m = re.search(r"phase=deadline;[^\"]*(wait=[a-z_]+)[^\"]*remaining_ms=(-?\d+)", line)
    if m:
        waits.append("%s remaining_ms=%s" % (m.group(1), m.group(2)))
for w in (waits[:3] + (["..."] if len(waits) > 6 else []) + waits[-3:]) if len(waits) > 6 else waits:
    print("NOTE  %s: %s (of %d deadline records)" % (stream, w, len(waits)))
for s2 in ("rmp", "rmp2"):
    for line in read(s2 + ".err"):
        if '"code":"transport.window_exhausted"' in line:
            m = re.search(r'"native_detail":"([^"]*)"', line)
            print("NOTE  %s: transport.window_exhausted %s" % (s2, m.group(1) if m else ""))
errs = docs["2"].get("serviceErrors") or []
print("NOTE  campaign 2: serviceErrors %s" % [(e.get("code"), e.get("originServiceId"), e.get("scope")) for e in errs])
print("NOTE  campaign 2: substitutedBlocks %s" % (docs["2"].get("provenance") or {}).get("substitutedBlocks"))
print("ASSERT %s  (pf003m-pause-master-%s)" % ("FAIL" if failed else "PASS", target))
sys.exit(1 if failed else 0)
PY
}

# What the resume, master-pause and window options measure, printed after the mode's own
# verdict and only when one of them is given, so no registered lane's output
# moves: the campaign-2 substitutions (reincludedAtRound), the serviceErrors
# the application received, the root's publish lines and the leaves'
# solver.pricing_round stamps after the resume, and the mid's relays.
results1_notes() {
  python3 - "$WORKDIR" <<'PY'
import json, re, sys
workdir = sys.argv[1]
def read(name):
    try:
        with open(workdir + "/" + name, "rb") as handle:
            return handle.read().decode("utf-8", "replace").splitlines()
    except OSError:
        return []
try:
    with open(workdir + "/app/results2.json") as handle:
        doc = json.load(handle)["overall"]
except Exception:
    doc = {}
print("NOTE  campaign 2 status=%s objective=%s rounds=%s" % (doc.get("status"), doc.get("objectiveValue"), doc.get("rounds")))
for entry in (doc.get("provenance") or {}).get("substitutedBlocks") or []:
    print("NOTE  substitutedBlocks block=%s service=%s cause=%s firstRound=%s roundsSkipped=%s reincludedAtRound=%s"
          % (entry.get("blockId"), entry.get("subproblemServiceId"), entry.get("cause"), entry.get("firstRound"),
             entry.get("roundsSkipped"), entry.get("reincludedAtRound", -1)))
for e in doc.get("serviceErrors") or []:
    print("NOTE  app serviceErrors code=%s origin=%s scope=%s" % (e.get("code"), e.get("originServiceId"), e.get("scope")))
resume_at = None
for line in read("command_trace.txt"):
    m = re.match(r"command resume: exit (\S+) at (\S+)", line)
    if m:
        resume_at = m.group(2)
        print("NOTE  resume command exit %s at %s" % (m.group(1), m.group(2)))
root_from = int((read("pbs_root_offset") or ["0"])[0])
for line in read("rmp.err")[root_from:]:
    m = re.search(r'"timestamp":"[^T]*T([^"Z]+)Z?".*phase=publish; round=(\d+); block=(-?\d+); subproblem_service_id=(\d+);[^"]*outcome=([a-z_]+)', line)
    if m and m.group(5) != "published":
        print("NOTE  root publish %s round=%s block=%s service=%s outcome=%s" % m.groups())
for line in read("rmp.out")[:] + read("rmp2.out"):
    if "re-included" in line or "PF_MID_RELAY" in line:
        print("NOTE  %s" % line.strip())
for sub in ("sub1", "sub2", "sub3"):
    offset = int((read("pbs_%s_err_offset" % sub) or ["0"])[0])
    stamps = []
    for line in read(sub + ".err")[offset:]:
        if '"code":"solver.pricing_round"' in line:
            t = re.search(r'"timestamp":"[^T]*T([^"Z]+)', line)
            sid = re.search(r"subproblem_service_id=(\d+)", line)
            stamps.append((t.group(1) if t else "?", sid.group(1) if sid else "?"))
    after = [s for s in stamps if resume_at and s[0] > resume_at]
    print("NOTE  %s solver.pricing_round in campaign 2: %d (after the resume %s: %d; service %s)"
          % (sub, len(stamps), resume_at, len(after), stamps[0][1] if stamps else "-"))
PY
}

#--------------------------------------------------------------------------
# THE REQUEST-RESULTS LANE. One campaign; then pf_App --command
# request_results against its snapshot, addressed to the root (plant) or to
# the --return-scopes nodes; once, or twice with --twice. The command appends
# the envelopes it collected to results1.json's nodeResults[]. Verdict: every
# command exit 0 and appended one entry per target; --twice: the two replies'
# degradedBlocks and localBlocks equal.
#--------------------------------------------------------------------------
run_request_results() {
  : > "$CMD_TRACE"
  echo "--- campaign 1 (the solve whose results are requested) ---" | tee -a "$WORKDIR/summary.txt"
  start_campaign 1 results1.json
  await_campaign || true
  local snapshot1="results1.json.topology.json"
  [ -s "$WORKDIR/app/$snapshot1" ] \
    || fail "campaign 1 wrote no topology snapshot at app/$snapshot1"
  local problem_id targets
  problem_id=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["problem"]["id"])' "$WORKDIR/app/$PROBLEM_DEF")
  targets="${RETURN_SCOPES:-plant}"
  python3 - "$WORKDIR/app/request_results.json" "$problem_id" "$targets" <<'PY' \
    || fail "could not write the request_results document"
import json, sys
path, problem_id, targets = sys.argv[1], sys.argv[2], sys.argv[3]
doc = {"schemaVersion": "pf.problem_command.v1",
       "command": {"id": "pf_003_request_results", "problemId": problem_id,
                   "verb": "request_results",
                   "targets": {"nodeIds": [t for t in targets.split(",") if t]},
                   "applyToChildren": False}}
with open(path, "w") as handle:
    json.dump(doc, handle, indent=2)
    handle.write("\n")
PY
  cp -f "$WORKDIR/app/results1.json" "$WORKDIR/app/results1_before.json"
  echo "--- request_results to $targets ---" | tee -a "$WORKDIR/summary.txt"
  issue_command request_results request_results.json "$snapshot1" "$COMMAND_WAIT"
  if [ "$COMMAND_TWICE" = 1 ]; then
    echo "--- request_results to $targets, again ---" | tee -a "$WORKDIR/summary.txt"
    issue_command request_results_2 request_results.json "$snapshot1" "$COMMAND_WAIT"
  fi
}

request_results_verdict() {
  python3 - "$WORKDIR" "${RETURN_SCOPES:-plant}" "$COMMAND_TWICE" <<'PY'
import json, sys
workdir, targets, twice = sys.argv[1], sys.argv[2], sys.argv[3] == "1"
failed = []
def ok(msg):  print("PASS  " + msg)
def bad(msg): print("FAIL  " + msg); failed.append(msg)
def read(name):
    try:
        with open(workdir + "/" + name, "rb") as handle:
            return handle.read().decode("utf-8", "replace").splitlines()
    except OSError:
        return []
code = (read("app1_exit_code") or ["none"])[0].strip()
(ok if code == "0" else bad)("campaign 1: app exit %s" % code)
labels = ["request_results"] + (["request_results_2"] if twice else [])
for label in labels:
    code = (read("cmd_%s_exit_code" % label) or ["none"])[0].strip()
    (ok if code == "0" else bad)("command %s: exit %s" % (label, code))
    for line in read("cmd_%s.out" % label):
        if line.startswith("PF_COMMAND: ack") or line.startswith("PF_COMMAND: NO ACK") or line.startswith("Appended"):
            print("NOTE  %s: %s" % (label, line.strip()))
try:
    with open(workdir + "/app/results1.json") as handle:
        doc = json.load(handle)
except Exception:
    doc = {}
entries = doc.get("nodeResults") or []
appended = [e for e in entries if e.get("commandId") == "pf_003_request_results"]
want = len([t for t in targets.split(",") if t]) * len(labels)
(ok if len(appended) >= want else bad)("results1.json: %d nodeResults entr(ies) appended by the command (expected at least %d)" % (len(appended), want))
for e in appended:
    env = e.get("envelope") or {}
    print("NOTE  appended producer=%s scope=%s status=%s objective=%s degradedBlocks=%s localBlocks=%s"
          % (e.get("producerServiceId"), env.get("scope"), env.get("status"), env.get("objectiveValue"),
             json.dumps(env.get("degradedBlocks", [])), json.dumps(env.get("localBlocks", []))))
if twice and len(appended) >= 2:
    a, b = appended[0].get("envelope") or {}, appended[-1].get("envelope") or {}
    same = (a.get("degradedBlocks", []) == b.get("degradedBlocks", []) and a.get("localBlocks", []) == b.get("localBlocks", []))
    (ok if same else bad)("the two replies carry the same degradedBlocks and localBlocks")
    try:
        with open(workdir + "/app/results1_before.json") as handle:
            own = json.load(handle).get("overall") or {}
    except Exception:
        own = {}
    mine = own.get("degradedBlocks", []) == a.get("degradedBlocks", []) and own.get("localBlocks", []) == a.get("localBlocks", [])
    (ok if mine else bad)("and the campaign's own envelope's (%s / %s)"
        % (json.dumps(own.get("degradedBlocks", [])), json.dumps(own.get("localBlocks", []))))
print("ASSERT %s  (pf003m-request-results)" % ("FAIL" if failed else "PASS"))
sys.exit(1 if failed else 0)
PY
}

#--------------------------------------------------------------------------
# Submit
#--------------------------------------------------------------------------
if [ -n "$COMMAND_VERB" ]; then
  LANE_NAME="pf003m-request-results"
  run_request_results

  RUN_END=$(date +%s)
  ELAPSED=$((RUN_END - RUN_START))
  echo "wall clock    : ${ELAPSED}s" | tee -a "$WORKDIR/summary.txt"

  sleep 2
  teardown

  echo "--- asserting ---" | tee -a "$WORKDIR/summary.txt"
  request_results_verdict 2>&1 | tee -a "$WORKDIR/summary.txt"
  ASSERT_RC="${PIPESTATUS[0]}"
  if [ "$ASSERT_RC" != 0 ]; then
    echo "RESULT: FAIL ($LANE_NAME, ${ELAPSED}s) -- workdir(s) retained: $WORKDIR" \
      | tee -a "$WORKDIR/summary.txt" >&2
    exit 1
  fi
  bounds_gate "$LANE_NAME" || exit 1
  echo "RESULT: PASS ($LANE_NAME, ${ELAPSED}s)" | tee -a "$WORKDIR/summary.txt"
  if [ "$KEEP" = 1 ]; then
    echo "workdir(s) retained: $WORKDIR"
  else
    echo "removing workdir (pass --keep to retain): $WORKDIR"
    pf_lib_remove_workdir "$WORKDIR" "${WORKDIR_SUPPLIED:-0}"
  fi
  exit 0
fi

if [ "$PAUSE_WHEN" = "before-submit" ]; then
  LANE_NAME="pf003m-pause-before-submit"
  [ "$PAUSE_TARGET" = "cell_c1" ] && LANE_NAME="pf003m-pause-before-submit-c1"
  [ "$PAUSE_TARGET" = "line_m" ] && LANE_NAME="pf003m-pause-master-line_m"
  [ "$PAUSE_TARGET" = "plant" ] && LANE_NAME="pf003m-pause-master-plant"
  [ -n "$APP1_KILL_AFTER_MS" ] && LANE_NAME="pf003m-client-leaves"
  [ -n "$EXPECT_WINDOW_EXHAUSTED" ] && LANE_NAME="pf003m-window-exhausted"
  [ "$EXTRA_SUBMISSIONS" -gt 0 ] && LANE_NAME="pf003m-module-burst"
  [ -n "$EXTRA_DEFINITION" ] && LANE_NAME="pf003m-burst-later"
  [ -n "$COMMAND_DURING_HOLD" ] && LANE_NAME="pf003m-patch-during-hold"
  [ -n "$STOP_TARGET" ] && LANE_NAME="pf003m-stop-${STOP_TARGET}-${STOP_POLICY}"
  run_pause_before_submit

  RUN_END=$(date +%s)
  ELAPSED=$((RUN_END - RUN_START))
  echo "wall clock    : ${ELAPSED}s" | tee -a "$WORKDIR/summary.txt"

  sleep 2
  teardown

  echo "--- asserting ---" | tee -a "$WORKDIR/summary.txt"
  if [ -n "$EXPECT_ABORT" ]; then
    # The named abort is the verdict, not the solve.
    "$REPO_ROOT/tests/e2e/assert_nested_abort.sh" "$WORKDIR" "$EXPECT_ABORT" "$EXPECT_ABORT_CHILD" "$ELAPSED" 2>&1 \
      | tee -a "$WORKDIR/summary.txt"
  elif [ -n "$EXPECT_WINDOW_EXHAUSTED" ]; then
    # The window exhausted in campaign time.
    window_exhausted_verdict 2>&1 | tee -a "$WORKDIR/summary.txt"
  elif [ -n "$APP1_KILL_AFTER_MS" ]; then
    client_leaves_verdict 2>&1 | tee -a "$WORKDIR/summary.txt"
  elif [ "$EXTRA_SUBMISSIONS" -gt 0 ] && [ -n "$EXTRA_DEFINITION" ]; then
    burst_later_verdict 2>&1 | tee -a "$WORKDIR/summary.txt"
  elif [ "$EXTRA_SUBMISSIONS" -gt 0 ]; then
    burst_verdict 2>&1 | tee -a "$WORKDIR/summary.txt"
  elif [ -n "$STOP_TARGET" ]; then
    # The stop is the verdict, not the hold.
    stop_verdict 2>&1 | tee -a "$WORKDIR/summary.txt"
  elif [ "$PAUSE_TARGET" = "line_m" ] || [ "$PAUSE_TARGET" = "plant" ]; then
    pause_master_verdict 2>&1 | tee -a "$WORKDIR/summary.txt"
  elif [ "$PAUSE_TARGET" = "cell_c1" ]; then
    pause_before_submit_c1_verdict 2>&1 | tee -a "$WORKDIR/summary.txt"
  else
    pause_before_submit_verdict 2>&1 | tee -a "$WORKDIR/summary.txt"
  fi
  ASSERT_RC="${PIPESTATUS[0]}"
  # The measurements, only under their options.
  if [ -n "$RESUME_AFTER_MS" ] || [ "$PAUSE_TARGET" = "line_m" ] || [ "$PAUSE_TARGET" = "plant" ] || [ -n "$WINDOW_SECONDS" ]; then
    results1_notes 2>&1 | tee -a "$WORKDIR/summary.txt"
  fi
  # The update's measurements, only under its option.
  if [ -n "$UPDATE_DURING_HOLD" ]; then
    update_during_hold_notes 2>&1 | tee -a "$WORKDIR/summary.txt"
    # Its verdict, only under its option.
    update_during_hold_verdict 2>&1 | tee -a "$WORKDIR/summary.txt"
    [ "${PIPESTATUS[0]}" = 0 ] || ASSERT_RC=1
  fi
  # The patch's verdict, only under its option.
  if [ -n "$COMMAND_DURING_HOLD" ]; then
    command_during_hold_verdict 2>&1 | tee -a "$WORKDIR/summary.txt"
    [ "${PIPESTATUS[0]}" = 0 ] || ASSERT_RC=1
  fi

  # Under --chaos the lane's verdict gains the knob's.
  if [ -n "$CHAOS_SPEC" ]; then
    "$REPO_ROOT/tests/e2e/assert_nested_chaos.sh" "$WORKDIR" "$CHAOS_SERVICE" "$CHAOS_SPEC" 2>&1 \
      | tee -a "$WORKDIR/summary.txt"
    [ "${PIPESTATUS[0]}" = 0 ] || ASSERT_RC=1
  fi

  if [ "$ASSERT_RC" != 0 ]; then
    echo "RESULT: FAIL ($LANE_NAME, ${ELAPSED}s) -- workdir(s) retained: $WORKDIR" \
      | tee -a "$WORKDIR/summary.txt" >&2
    exit 1
  fi

  bounds_gate "$LANE_NAME" || exit 1
  echo "RESULT: PASS ($LANE_NAME, ${ELAPSED}s)" | tee -a "$WORKDIR/summary.txt"
  if [ "$KEEP" = 1 ]; then
    echo "workdir(s) retained: $WORKDIR"
  else
    echo "removing workdir (pass --keep to retain): $WORKDIR"
    pf_lib_remove_workdir "$WORKDIR" "${WORKDIR_SUPPLIED:-0}"
  fi
  exit 0
fi

# THE START LANE. One campaign, then `start` at the root
# against its own snapshot; the verdict is campaign 1's, the start's outcome
# is the NOTE lines (a measurement).
if [ "$START_AGAINST" = submission ] && [ "$UPDATE_LANE" != 1 ]; then
  LANE_NAME="pf003m-start"
  run_start_lane

  RUN_END=$(date +%s)
  ELAPSED=$((RUN_END - RUN_START))
  echo "wall clock    : ${ELAPSED}s" | tee -a "$WORKDIR/summary.txt"

  sleep 2
  teardown

  echo "--- asserting ---" | tee -a "$WORKDIR/summary.txt"
  ASSERT_RC=0
  if [ "$(cat "$WORKDIR/app1_exit_code" 2>/dev/null)" = 0 ]; then
    echo "PASS  campaign 1: app exit 0" | tee -a "$WORKDIR/summary.txt"
  else
    echo "FAIL  campaign 1: app exit $(cat "$WORKDIR/app1_exit_code" 2>/dev/null)" | tee -a "$WORKDIR/summary.txt"
    ASSERT_RC=1
  fi
  # THE RERUN -- exactly one more envelope of the
  # root after the start, optimal at campaign 1's objective, and the start's
  # sender exit 0 (the envelope line is written whole; no Debug_Output line).
  python3 - "$WORKDIR" <<'PY3' 2>&1 | tee -a "$WORKDIR/summary.txt"
import json, re, sys
workdir = sys.argv[1]
def read(name):
    try:
        with open(workdir + "/" + name, "rb") as handle:
            return handle.read().decode("utf-8", "replace").splitlines()
    except OSError:
        return []
try:
    first = json.load(open(workdir + "/app/results1.json")).get("overall") or {}
except Exception:
    first = {}
code = (read("cmd_start_exit_code") or ["none"])[0].strip()
offset = int((read("start_rmp_out_offset") or ["0"])[0] or 0)
envelopes = [l for l in read("rmp.out")[offset:] if l.startswith("Published OVERALL_RESULTS ")]
m = re.search(r"status=([a-z_]+); objective=([^;]+);", envelopes[0]) if len(envelopes) == 1 else None
want = first.get("objectiveValue")
good = bool(m) and m.group(1) == "optimal" and isinstance(want, (int, float)) and abs(float(m.group(2)) - want) <= 0.005
print("%s  the rerun: %d envelope(s) of the root after the start; %s (campaign 1: %s %s)" % (
    "PASS" if good else "FAIL", len(envelopes), m.group(0) if m else "-", first.get("status"), want))
print("%s  the start's sender: exit %s" % ("PASS" if code == "0" else "FAIL", code))
sys.exit(0 if good and code == "0" else 1)
PY3
  [ "${PIPESTATUS[0]}" = 0 ] || ASSERT_RC=1
  start_after_update_notes 2>&1 | tee -a "$WORKDIR/summary.txt"

  if [ "$ASSERT_RC" != 0 ]; then
    echo "RESULT: FAIL ($LANE_NAME, ${ELAPSED}s) -- workdir(s) retained: $WORKDIR" \
      | tee -a "$WORKDIR/summary.txt" >&2
    exit 1
  fi
  bounds_gate "$LANE_NAME" || exit 1
  echo "RESULT: PASS ($LANE_NAME, ${ELAPSED}s)" | tee -a "$WORKDIR/summary.txt"
  if [ "$KEEP" = 1 ]; then
    echo "workdir(s) retained: $WORKDIR"
  else
    echo "removing workdir (pass --keep to retain): $WORKDIR"
    pf_lib_remove_workdir "$WORKDIR" "${WORKDIR_SUPPLIED:-0}"
  fi
  exit 0
fi

if [ "$UPDATE_LANE" = 1 ]; then
  LANE_NAME="pf003m-upd"
  ASSERTER="$REPO_ROOT/tests/e2e/assert_nested_upd.sh"
  ASSERT_ARG=""
  run_update_lane

  RUN_END=$(date +%s)
  ELAPSED=$((RUN_END - RUN_START))
  echo "wall clock    : ${ELAPSED}s" | tee -a "$WORKDIR/summary.txt"

  sleep 2
  teardown

  echo "--- asserting ---" | tee -a "$WORKDIR/summary.txt"
  if [ "$EXPECT_START_REFUSED" = ready ]; then
    # The update the lane ran is not update_c2.json, so its
    # verdict is that document's (start_refused_update_verdict), never
    # assert_nested_upd.sh's.
    start_refused_update_verdict 2>&1 | tee -a "$WORKDIR/summary.txt"
  else
    "$ASSERTER" "$WORKDIR" 2>&1 | tee -a "$WORKDIR/summary.txt"
  fi
  ASSERT_RC="${PIPESTATUS[0]}"
  # The refused start, only under its option.
  if [ -n "$EXPECT_START_REFUSED" ]; then
    start_refused_verdict 2>&1 | tee -a "$WORKDIR/summary.txt"
    [ "${PIPESTATUS[0]}" = 0 ] || ASSERT_RC=1
  fi
  # The start's measurements, only under its option.
  if [ "$START_AFTER_UPDATE" = 1 ]; then
    start_after_update_notes 2>&1 | tee -a "$WORKDIR/summary.txt"
  fi
  if [ "$START_AGAINST" = submission ] && [ "$START_AFTER_UPDATE" != 1 ]; then
    start_after_update_notes 2>&1 | tee -a "$WORKDIR/summary.txt"
  fi
  # The request after the start, only under its option.
  if [ "$REQUEST_RESULTS_AFTER_START" = 1 ]; then
    request_results_after_start_verdict 2>&1 | tee -a "$WORKDIR/summary.txt"
    [ "${PIPESTATUS[0]}" = 0 ] || ASSERT_RC=1
  fi

  if [ "$ASSERT_RC" != 0 ]; then
    echo "RESULT: FAIL ($LANE_NAME, ${ELAPSED}s) -- workdir(s) retained: $WORKDIR" \
      | tee -a "$WORKDIR/summary.txt" >&2
    exit 1
  fi

  bounds_gate "$LANE_NAME" || exit 1
  echo "RESULT: PASS ($LANE_NAME, ${ELAPSED}s)" | tee -a "$WORKDIR/summary.txt"
  if [ "$KEEP" = 1 ]; then
    echo "workdir(s) retained: $WORKDIR"
  else
    echo "removing workdir (pass --keep to retain): $WORKDIR"
    pf_lib_remove_workdir "$WORKDIR" "${WORKDIR_SUPPLIED:-0}"
  fi
  exit 0
fi

if [ "$COMMAND_VARIANT" != 0 ]; then
  if [ "$PAUSE_WHEN" = "never" ]; then
    LANE_NAME="pf003m-reuse"
    ASSERTER="$REPO_ROOT/tests/e2e/assert_nested_reuse.sh"
    ASSERT_ARG=""
    run_reuse_control
  else
    LANE_NAME="pf003m-cmd v$COMMAND_VARIANT"
    ASSERTER="$REPO_ROOT/tests/e2e/assert_nested_cmd.sh"
    ASSERT_ARG="$COMMAND_VARIANT"
    run_command_scenario
  fi

  RUN_END=$(date +%s)
  ELAPSED=$((RUN_END - RUN_START))
  echo "wall clock    : ${ELAPSED}s" | tee -a "$WORKDIR/summary.txt"

  sleep 2
  teardown

  echo "--- asserting ---" | tee -a "$WORKDIR/summary.txt"
  "$ASSERTER" "$WORKDIR" $ASSERT_ARG 2>&1 \
    | tee -a "$WORKDIR/summary.txt"
  ASSERT_RC="${PIPESTATUS[0]}"

  if [ "$ASSERT_RC" != 0 ]; then
    echo "RESULT: FAIL ($LANE_NAME, ${ELAPSED}s) -- workdir(s) retained: $WORKDIR" \
      | tee -a "$WORKDIR/summary.txt" >&2
    exit 1
  fi

  bounds_gate "$LANE_NAME" || exit 1
  echo "RESULT: PASS ($LANE_NAME, ${ELAPSED}s)" | tee -a "$WORKDIR/summary.txt"
  if [ "$KEEP" = 1 ]; then
    echo "workdir(s) retained: $WORKDIR"
  else
    echo "removing workdir (pass --keep to retain): $WORKDIR"
    pf_lib_remove_workdir "$WORKDIR" "${WORKDIR_SUPPLIED:-0}"
  fi
  exit 0
fi

#--------------------------------------------------------------------------
# THE MIXED LANE'S FAULT INJECTION.
#
# The victim is killed BEFORE the submission, and the reason is the one
# measured on run_resource.sh: a resource child that must not answer has to be
# gone before the master's first round, because the mid's Benders loop opens
# with an allocation to every child and a child killed after that opening is a
# race against the reply deadline rather than a controlled fault.
#
# From the ROOT's point of view this is still mid-solve: the root's campaign is
# running, and it is the MID's inner round that loses a participant. What the
# lane observes is therefore the full causal chain -- R1 silent, M aborting
# because Substitute is invalid for a resource child, and the ROOT resolving
# block M by its own configured policy -- and every step of it is deterministic.
#--------------------------------------------------------------------------
VICTIM_ID=""
[ -n "$MIXED_DEGRADE" ]  && VICTIM_ID="$ROBOT_R1_ID"
[ -n "$NESTED_DEGRADE" ] && VICTIM_ID="$CELL_C1_ID"

if [ -n "$VICTIM_ID" ]; then
  victim_dir=""
  for d in sub1 sub2 sub3; do
    id=$(tr -d '[:space:]' < "$WORKDIR/$d/pf_Subprob_Service_Id.ini" 2>/dev/null)
    [ "$id" = "$VICTIM_ID" ] && victim_dir="$d"
  done
  [ -n "$victim_dir" ] || fail "no staged subproblem directory carries service id $VICTIM_ID"

  victim_pid=""
  while read -r pname ppid; do
    [ "$pname" = "$victim_dir" ] && victim_pid="$ppid"
  done < "$WORKDIR/pids"
  [ -n "$victim_pid" ] || fail "no pid recorded for $victim_dir"

  printf '%s\n' "$VICTIM_ID" > "$WORKDIR/degraded_service_id"
  echo "--- degrade: killing ${MIXED_DEGRADE}${NESTED_DEGRADE} ($victim_dir, service $VICTIM_ID, pid $victim_pid) before the solve ---" \
    | tee -a "$WORKDIR/summary.txt"
  kill -KILL "$victim_pid" 2>/dev/null
  sleep 1
fi

echo "--- submitting (nested path, wait ${TIMEOUT}s) ---" | tee -a "$WORKDIR/summary.txt"
launch app \
  --problem "$WORKDIR/app/$PROBLEM_DEF" \
  --source-root "$WORKDIR/app" \
  --wait "$TIMEOUT" \
  --out results.json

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

# TASK 5 COST ACCOUNTING, taken BEFORE teardown because a dead process has no
# /proc entry. VmHWM is the kernel's own peak-resident-set watermark, which is
# the figure that matters for "what does a mid cost": a mid holds one abandoned
# pf_DecompApp per pricing event on top of the one per submission a root pays,
# and peak RSS is where that shows up.
#
# Deliberately written to a file and echoed BEFORE the assertion section: the
# numbers vary run to run, and the assertion output must not.
: > "$WORKDIR/cost.txt"
while read -r cost_name cost_pid; do
  [ -r "/proc/$cost_pid/status" ] || continue
  cost_hwm=$(awk '/^VmHWM:/ {print $2}' "/proc/$cost_pid/status" 2>/dev/null)
  [ -n "$cost_hwm" ] || continue
  printf '%s VmHWM_kB=%s\n' "$cost_name" "$cost_hwm" >> "$WORKDIR/cost.txt"
done < "$WORKDIR/pids"
{
  echo "--- cost (peak resident set, before teardown) ---"
  cat "$WORKDIR/cost.txt"
  for cost_stream in rmp rmp2; do
    printf '%s PF_DECOMPAPP retirements: ' "$cost_stream"
    grep -acF -- 'PF_DECOMPAPP ' "$WORKDIR/$cost_stream.out" 2>/dev/null || echo 0
  done
  grep -hF 'PF_DECOMPAPP ' "$WORKDIR/rmp2.out" 2>/dev/null | tail -1
} | tee -a "$WORKDIR/summary.txt"

# Let both RMP services finish flushing before teardown.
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

# The return-scopes lane runs the identical constellation and the identical
# submission flow; only the definition and therefore the asserter differ.
PLAIN_ASSERTER="$REPO_ROOT/tests/e2e/assert_nested.sh"
PLAIN_LANE_NAME="$SCENARIO"
PLAIN_ASSERT_ARG=""
if [ "$SCOPES_LANE" = 1 ]; then
  PLAIN_ASSERTER="$REPO_ROOT/tests/e2e/assert_nested_scopes.sh"
  PLAIN_LANE_NAME="pf003m-scopes"
fi
if [ "$MIXED_LANE" = 1 ]; then
  PLAIN_ASSERTER="$REPO_ROOT/tests/e2e/assert_mixed.sh"
  PLAIN_LANE_NAME="pf005x"
  if [ -n "$MIXED_DEGRADE" ]; then
    PLAIN_LANE_NAME="pf005x-degrade"
    PLAIN_ASSERT_ARG="degrade"
  fi
fi
if [ -n "$NESTED_DEGRADE" ]; then
  PLAIN_ASSERTER="$REPO_ROOT/tests/e2e/assert_nested_degrade.sh"
  PLAIN_LANE_NAME="pf003m-degrade-$NESTED_DEGRADE_POLICY"
  PLAIN_ASSERT_ARG="$NESTED_DEGRADE_POLICY"
fi

"$PLAIN_ASSERTER" "$WORKDIR" $PLAIN_ASSERT_ARG 2>&1 \
  | tee -a "$WORKDIR/summary.txt"
ASSERT_RC="${PIPESTATUS[0]}"

if [ "$ASSERT_RC" != 0 ]; then
  echo "RESULT: FAIL ($PLAIN_LANE_NAME, ${ELAPSED}s) -- workdir(s) retained: $WORKDIR" \
    | tee -a "$WORKDIR/summary.txt" >&2
  exit 1
fi

bounds_gate "$PLAIN_LANE_NAME" || exit 1
echo "RESULT: PASS ($PLAIN_LANE_NAME, ${ELAPSED}s)" | tee -a "$WORKDIR/summary.txt"
if [ "$KEEP" = 1 ]; then
  echo "workdir(s) retained: $WORKDIR"
else
  echo "removing workdir (pass --keep to retain): $WORKDIR"
  pf_lib_remove_workdir "$WORKDIR" "${WORKDIR_SUPPLIED:-0}"
fi
exit 0
