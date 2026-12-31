#!/usr/bin/env bash
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# assert_scenario.sh <workdir> <pf001|pf002|pf001g|pf002g> [strict|degraded]
#
# Asserts the known-good regression values against a completed run's rmp.out.
# Callable standalone on any preserved workdir:
#
#   tests/e2e/assert_scenario.sh tests/e2e/.runs/20260808T012345Z-pf002 pf002
#
# Every numeric assertion carries a +/-0.005 tolerance: path lengths print with
# floating-point accumulation noise (1.48000002, not 1.48).
#
# Modes:
#   strict    (default) the full known-good reproduction.
#   degraded  a run in which run_scenario.sh --degrade killed one subproblem
#             service mid-solve. The solve must still complete, and report
#             Feasible (the dead leaf's block is priced on the master's own
#             copy of it), and the RMP must have RECORDED the degradation on its
#             stderr. The known-good objective is deliberately NOT asserted:
#             with a block priced locally by CBC instead of by SYMPHONY the
#             answer is not required to be 5.33, and a degraded run that
#             happened to land on 5.33 must never be counted as a reproduction
#             of it.

set -uo pipefail

WORKDIR="${1:-}"
SCENARIO="${2:-}"
MODE="${3:-strict}"

if [ -z "$WORKDIR" ] || [ -z "$SCENARIO" ]; then
  echo "usage: assert_scenario.sh <workdir> <pf001|pf002|pf001g|pf002g> [strict|degraded]" >&2
  exit 2
fi

case "$MODE" in
  strict|degraded|unavailable|abort) ;;
  *) echo "assert_scenario.sh: mode must be strict, degraded, unavailable or abort" >&2; exit 2 ;;
esac

TOL=0.005
# Per-scenario known-good values. EXPECTED_REPLIES_PER_SUB is how many
# SUBPROB_SOLUTION replies each subproblem service publishes across one healthy
# solve -- one per pricing request it is asked to answer. Established from a
# clean baseline run and recorded here, beside the objective, so section 3b
# below carries no scenario literals of its own.
#
# EVERY DIP CAMPAIGN STARTS IN PHASE I, and these counts follow from that.
#
# With InitVarsLimit=0 DIP does not seed its master by solving each block's
# LOCAL rows -- the parent's stub of that child -- with its built-in IP. Such
# manufactured columns are unsound for a MID child, whose subtree adds rows
# the parent's copy never had (d3-dwdw-symphony reports
# `optimal 4.0` against a true optimum of 6.0 with them). So DIP begins from its
# artificial columns and must PRICE its way to a feasible master before it can
# start improving one. Every round of that Phase I is a real pricing exchange
# with a real subproblem service, which is what these counts count.
#
# EACH VALUE BELOW IS MEASURED FROM A GREEN RUN OF THIS LANE WITH InitVarsLimit=0, and
# the value with seeding is recorded beside it. Not one has been loosened to a `>=` or a
# range: an inequality here would stop distinguishing "the wire is used" from
# "the wire is used as often as this problem needs", which is the only thing
# the pin is for. The OBJECTIVES DID NOT MOVE -- that is the evidence that the
# extra rounds are the same computation reached by a sounder route.
#
# MEASURED:  pf001  5 -> 7   (run_scenario.sh --scenario pf001, and run_reuse.sh,
#                             which shares this pin: sub1/sub2/sub3 all 7)
#            pf002  7 -> 8   (run_scenario.sh --scenario pf002)
#            pf002g 7 -> 9   (run_generalized.sh)
#            pf001g 7        (run_generalized.sh --scenario pf001g)
case "$SCENARIO" in
  pf001) EXPECTED_OBJ=4.75; EXPECTED_PATHS=""; EXPECTED_REPLIES_PER_SUB=7 ;;
  pf002) EXPECTED_OBJ=5.33; EXPECTED_PATHS="1.18 1.48 1.49"; EXPECTED_REPLIES_PER_SUB=8 ;;
  # pf002g is the GENERALIZED submission of the same model: examples/
  # Pf_002.problem.json against app/Pf_002.zpl, driven by run_generalized.sh.
  # The oracle is therefore pf002's -- same constellation, same model, same
  # answer -- and the runbook records it independently. It is a
  # separate row rather than an alias because the submission MECHANISM differs,
  # and a green legacy run must never be able to stand in for a generalized one.
  # EXPECTED_REPLIES_PER_SUB is derived from this lane's first green run, not
  # copied from pf002.
  pf002g) EXPECTED_OBJ=5.33; EXPECTED_PATHS="1.18 1.48 1.49"; EXPECTED_REPLIES_PER_SUB=9 ;;
  # pf001g is the generalized submission of the first example (examples/Pf_001.problem.json, its own app/Pf_001.zpl):
  # pf001's oracle, and its own measured count.
  pf001g) EXPECTED_OBJ=4.75; EXPECTED_PATHS=""; EXPECTED_REPLIES_PER_SUB=7 ;;
  *) echo "assert_scenario.sh: scenario must be pf001, pf002, pf001g or pf002g" >&2; exit 2 ;;
esac

FAILURES=0
pass() { printf 'PASS  %s\n' "$*"; }
fail() { printf 'FAIL  %s\n' "$*"; FAILURES=$((FAILURES + 1)); }
warn() { printf 'WARN  %s\n' "$*"; }

#--------------------------------------------------------------------------
# MODE unavailable: the services-unavailable fast-fail check.
#
# This mode asserts a PROCESS EXIT, not a solve, so it runs on its own and
# returns before any of the solve assertions below. There is no rmp.out to
# read, no objective, and no participation to count: the app is supposed to
# have died before it published anything at all.
#
# What is being proved is the FAILURE MODE: a constellation missing a required
# service fails fast, with its own exit code and a report naming what is
# missing and the liveness window that is applied -- not an app that hangs
# until the solve timeout and then reports "timed out", true of the symptom,
# useless as a diagnosis, and indistinguishable from a service that died
# mid-solve.
#--------------------------------------------------------------------------
if [ "$MODE" = "unavailable" ]; then
  ACTUAL=$(tr -d '[:space:]' < "$WORKDIR/app_exit_code" 2>/dev/null)
  EXPECTED=$(tr -d '[:space:]' < "$WORKDIR/app_exit_expected" 2>/dev/null)
  ELAPSED=$(tr -d '[:space:]' < "$WORKDIR/app_exit_seconds" 2>/dev/null)
  BUDGET=$(tr -d '[:space:]' < "$WORKDIR/app_exit_budget" 2>/dev/null)
  [ -n "$EXPECTED" ] || EXPECTED=8
  [ -n "$BUDGET" ] || BUDGET=40

  if [ -z "$ACTUAL" ]; then
    fail "services-unavailable: no app exit code was recorded by the harness"
  elif [ "$ACTUAL" = "timeout" ]; then
    fail "services-unavailable: the app did NOT exit within ${BUDGET}s; it is still hanging, which is exactly the behaviour this check exists to catch"
  elif [ "$ACTUAL" = "$EXPECTED" ]; then
    pass "services-unavailable: the app exited $ACTUAL (exit_ServicesUnavailable) after ${ELAPSED}s, within the ${BUDGET}s budget"
  else
    fail "services-unavailable: the app exited $ACTUAL, expected $EXPECTED (exit_ServicesUnavailable)"
  fi

  # The exit code alone would pass if the app fast-failed for some unrelated
  # reason, so the diagnostic block itself is asserted.
  APP_ERR="$WORKDIR/app.err"
  APP_OUT="$WORKDIR/app.out"
  if [ ! -f "$APP_ERR" ] && [ ! -f "$APP_OUT" ]; then
    fail "services-unavailable: neither app.err nor app.out found in $WORKDIR"
  else
    APP_STREAM=$(cat "$APP_ERR" "$APP_OUT" 2>/dev/null)
    if printf '%s' "$APP_STREAM" | grep -aqF 'required services are not available'; then
      pass "services-unavailable: the app printed the missing-services block"
    else
      fail "services-unavailable: the app did not print the missing-services block"
    fi

    # The type that --omit removed must be named with its counts, or the block
    # is a header with nothing in it.
    if printf '%s' "$APP_STREAM" | grep -aqE "type 'S'.*requested [0-9]+, received [0-9]+, missing [0-9]+"; then
      pass "services-unavailable: the block names type 'S' with requested/received/missing counts"
    else
      fail "services-unavailable: the block does not name type 'S' with its requested/received counts"
    fi

    if printf '%s' "$APP_STREAM" | grep -aqF 'liveness window in effect'; then
      pass "services-unavailable: the block reports the liveness window in effect"
    else
      fail "services-unavailable: the block does not report the liveness window in effect"
    fi
  fi

  echo "----"
  if [ "$FAILURES" -eq 0 ]; then
    echo "ASSERT PASS  ($SCENARIO, $MODE)"
    exit 0
  fi
  echo "ASSERT FAIL  ($SCENARIO, $MODE): $FAILURES hard assertion(s) failed"
  exit 1
fi

#--------------------------------------------------------------------------
# MODE abort: the Abort policy's outcome (design memo ruling P4).
#
# NO OBJECTIVE IS ASSERTED, and that is the point rather than a concession.
# Abort means the solve is terminated because a block's configured policy said
# a master-side approximation of it is not acceptable. DIP still unwinds locally
# afterwards and still prints a number, and asserting that number would be
# asserting exactly the confidently-wrong answer the policy exists to refuse.
#
# What IS asserted:
#   - the RMP recorded an abort decision naming the failed subproblem;
#   - the failure travelled app-ward as data;
#   - the solve terminated EARLY, i.e. fewer pricing rounds than a healthy run.
#
# The application-side half of P4 -- pf_Submit_Flow returning
# exit_ServiceFailure (9) -- is NOT asserted here, and the reason is recorded
# rather than hidden: this harness drives the LEGACY .zpl submission, and
# App.cpp has no exit codes at all. The exit-code mechanism itself is proven by
# the 'unavailable' mode, which does drive the generalized path.
#--------------------------------------------------------------------------
if [ "$MODE" = "abort" ]; then
  RMP_ERR="$WORKDIR/rmp.err"
  ABORTED_NAME=""
  [ -f "$WORKDIR/degraded_service" ] && ABORTED_NAME=$(tr -d '[:space:]' < "$WORKDIR/degraded_service")

  if [ -z "$ABORTED_NAME" ]; then
    fail "abort: $WORKDIR/degraded_service is missing or empty, so the failed service is unknown"
  elif [ ! -f "$RMP_ERR" ]; then
    fail "abort: rmp.err not found at $RMP_ERR"
  else
    SERVICE_ID=$(tr -d '[:space:]' < "$WORKDIR/$ABORTED_NAME/pf_Subprob_Service_Id.ini" 2>/dev/null)
    if [ -z "$SERVICE_ID" ]; then
      fail "abort: could not read $ABORTED_NAME's service id"
    else
      # 1. The policy actually resolved to abort for THIS service.
      if grep -aF 'policy=abort' "$RMP_ERR" 2>/dev/null \
         | grep -aqE "subproblem_service_id[\"=:[:space:]]+\"?${SERVICE_ID}([^0-9]|$)"; then
        pass "abort: the RMP resolved policy=abort for $ABORTED_NAME (service id $SERVICE_ID)"
      else
        fail "abort: no record showing policy=abort resolved for $ABORTED_NAME (service id $SERVICE_ID) in $RMP_ERR"
      fi

      # 2. The machine is told to terminate, not to substitute.
      if grep -aqF 'resolved_state=st_NONE' "$RMP_ERR" 2>/dev/null; then
        pass "abort: the solver state machine resolved the policy to st_NONE (row RMP-18's outcome)"
      else
        fail "abort: no 'resolved_state=st_NONE' record in $RMP_ERR; the machine was not driven to idle"
      fi

      # 3. The failure reached the application as data.
      APP_ERR="$WORKDIR/app.err"
      APP_OUT="$WORKDIR/app.out"
      if cat "$APP_ERR" "$APP_OUT" 2>/dev/null \
         | grep -aF 'serviceErrors' \
         | grep -aqE "(origin|originServiceId)[\"=:[:space:]]+\"?${SERVICE_ID}([^0-9]|$)"; then
        pass "abort: the app received a serviceErrors entry naming $ABORTED_NAME (service id $SERVICE_ID)"
      else
        fail "abort: no serviceErrors entry naming $ABORTED_NAME (service id $SERVICE_ID) reached the app"
      fi

      # 4. The solve stopped early. A healthy pf002 prices 7 rounds; an aborted
      #    one must price strictly fewer, or nothing is actually terminated.
      ROUNDS=$(grep -aF 'solver.pricing_diag' "$RMP_ERR" 2>/dev/null \
               | grep -aoE 'round=[0-9]+' | sed 's/round=//' | sort -n | tail -1)
      [ -n "$ROUNDS" ] || ROUNDS=0
      if [ "$ROUNDS" -gt 0 ] && [ "$ROUNDS" -lt "$EXPECTED_REPLIES_PER_SUB" ]; then
        pass "abort: the solve terminated early -- $ROUNDS pricing round(s) against $EXPECTED_REPLIES_PER_SUB for a healthy run"
      else
        fail "abort: the solve ran $ROUNDS pricing round(s); a healthy run prices $EXPECTED_REPLIES_PER_SUB, so nothing was terminated"
      fi
    fi
  fi

  echo "----"
  echo "INFO  abort mode asserts no objective by design; see the mode note in this script."
  if [ "$FAILURES" -eq 0 ]; then
    echo "ASSERT PASS  ($SCENARIO, $MODE)"
    exit 0
  fi
  echo "ASSERT FAIL  ($SCENARIO, $MODE): $FAILURES hard assertion(s) failed"
  exit 1
fi

RMP_OUT="$WORKDIR/rmp.out"
if [ ! -f "$RMP_OUT" ]; then
  echo "FAIL  rmp.out not found at $RMP_OUT" >&2
  exit 2
fi

# near <a> <b> <tol> -- floating-point comparison with tolerance.
near() {
  awk -v a="$1" -v b="$2" -v t="$3" 'BEGIN { d = a - b; if (d < 0) d = -d; exit !(d <= t) }'
}

#--------------------------------------------------------------------------
# 0. WHO IS KILLED, AND WHAT EVERY SUBPROBLEM PUBLISHED.
#
#    Read here, before the first assertion, because the degraded profile's
#    precondition below needs them and section 3b's participation counts are
#    the same counts. The product mark is owned by tests/e2e/marks.sh, which
#    is the only thing this script sources; it takes a workdir and nothing
#    else.
#--------------------------------------------------------------------------
. "$(dirname "${BASH_SOURCE[0]}")/marks.sh"
PUBLISH_MARK="$PF_MARK_SUBPROB_PUBLISH_BEGIN"

SUBNAMES=()
for d in "$WORKDIR"/sub*/; do
  [ -d "$d" ] || continue
  SUBNAMES+=("$(basename "$d")")
done

# Under --degrade one service is SIGTERMed mid-solve and is expected to stop
# answering. Read here rather than reusing section 5's copy: section 5 runs
# after this one and only in degraded mode.
KILLED_NAME=""
[ -f "$WORKDIR/degraded_service" ] && KILLED_NAME=$(tr -d "[:space:]" < "$WORKDIR/degraded_service")

# The killed service's numeric id, for the overlap check in section 3c: that
# service's last window never closes, and a half-open window must not be
# allowed to satisfy an overlap assertion.
KILLED_SERVICE_ID=""
if [ -n "$KILLED_NAME" ]; then
  KILLED_SERVICE_ID=$(tr -d "[:space:]" < "$WORKDIR/$KILLED_NAME/pf_Subprob_Service_Id.ini" 2>/dev/null)
fi

# One count per subproblem service, taken once and read twice.
declare -A PUBLISH_COUNT=()
for name in "${SUBNAMES[@]}"; do
  count=0
  if [ -f "$WORKDIR/$name.out" ]; then
    count=$(grep -acF -- "$PUBLISH_MARK" "$WORKDIR/$name.out" 2>/dev/null)
    [ -n "$count" ] || count=0
  fi
  PUBLISH_COUNT["$name"]=$count
done

#--------------------------------------------------------------------------
# 0b. degraded mode only: THE FAULT LANDED. The precondition of everything
#     the degraded profile goes on to assert.
#
#     A degraded run can fail its two consequence checks --
#     no transport.timeout record, no serviceErrors entry -- and both
#     fail for the right reason: the injection loses its race, sub1
#     answers all eight rounds, and there is no degradation to record. Read
#     from the bottom of the output that is indistinguishable from a solver
#     that stopped reporting timeouts, which is a defect of an entirely
#     different magnitude.
#
#     So the consequences are not asked about until the fault itself is
#     established, and it is established from two independent things:
#
#       the counts   the target published STRICTLY FEWER cost replies than
#                    every survivor. Not "fewer than a healthy run": the
#                    survivors ARE this run's healthy reference, and comparing
#                    against them needs no scenario literal;
#       the exit     run_scenario.sh records the signal that ended the target
#                    and how long it took. A count that happens to be low with
#                    no exit behind it is a different run, not this one.
#
#     A failure here reads as what it is -- the harness did not manage to
#     injure the constellation -- and never as a solver regression.
#--------------------------------------------------------------------------
if [ "$MODE" = "degraded" ]; then
  KILLED_COUNT=0
  LOWEST_SURVIVOR=""
  for name in "${SUBNAMES[@]}"; do
    if [ "$name" = "$KILLED_NAME" ]; then
      KILLED_COUNT="${PUBLISH_COUNT[$name]}"
    elif [ -z "$LOWEST_SURVIVOR" ] || [ "${PUBLISH_COUNT[$name]}" -lt "$LOWEST_SURVIVOR" ]; then
      LOWEST_SURVIVOR="${PUBLISH_COUNT[$name]}"
    fi
  done

  # The harness's own record of the kill, not a product mark: "exited after"
  # is written by run_scenario.sh's kill helper, once, for the target it is
  # given. Unanchored, like every other match in this harness.
  EXIT_RECORDED=0
  grep -aqE 'degrade:.*exited after' "$WORKDIR/summary.txt" 2>/dev/null && EXIT_RECORDED=1

  if [ -z "$KILLED_NAME" ]; then
    fail "fault landed: $WORKDIR/degraded_service is missing or empty, so the injection target is unknown"
  elif [ -z "$LOWEST_SURVIVOR" ]; then
    fail "fault landed: $KILLED_NAME published $KILLED_COUNT cost reply/replies and no surviving subproblem service was staged to compare it against"
  elif [ "$(tr -d '[:space:]' < "$WORKDIR/degrade_mode" 2>/dev/null)" = "liar" ]; then
    # THE LIAR IS NEVER KILLED. The fault landed when the target
    # published strictly fewer cost replies than every survivor (its adoption-time
    # pricing round at most) AND no exit is recorded for it -- alive, silent.
    if [ "$KILLED_COUNT" -lt "$LOWEST_SURVIVOR" ] && [ "$EXIT_RECORDED" = 0 ]; then
      pass "fault landed (liar): $KILLED_NAME published $KILLED_COUNT cost reply/replies, survivors $LOWEST_SURVIVOR, and no exit was recorded -- it stayed alive and withheld its replies"
    else
      fail "fault landed (liar): $KILLED_NAME published $KILLED_COUNT cost reply/replies, survivors $LOWEST_SURVIVOR, exit recorded $EXIT_RECORDED -- the liar either answered or died"
    fi
  elif [ "$KILLED_COUNT" -ge "$LOWEST_SURVIVOR" ]; then
    fail "fault landed: $KILLED_NAME published $KILLED_COUNT cost reply/replies, survivors $LOWEST_SURVIVOR -- the injection did not land: the target answered every round. Nothing below this line is evidence about the product."
  elif [ "$EXIT_RECORDED" = 0 ]; then
    fail "fault landed: $KILLED_NAME published $KILLED_COUNT cost reply/replies, survivors $LOWEST_SURVIVOR -- the injection did not land: the summary records no exit for the target, so the low count is not this kill's doing"
  else
    pass "fault landed: $KILLED_NAME published $KILLED_COUNT cost reply/replies, survivors $LOWEST_SURVIVOR"
  fi
fi

#--------------------------------------------------------------------------
# 1. Objective value.
#    Emitted by libAlps as "Alps0261I Best solution found had quality %g and
#    is found at depth %d". Matched on the message text so the Alps message
#    code is not load-bearing. The last occurrence is the final answer.
#--------------------------------------------------------------------------
OBJ=$(grep -aF 'Best solution found had quality' "$RMP_OUT" 2>/dev/null \
      | tail -1 \
      | sed -n 's/.*Best solution found had quality \([-0-9.eE+]*\).*/\1/p')

if [ -z "$OBJ" ]; then
  fail "objective: no 'Best solution found had quality' line in rmp.out"
elif [ "$MODE" = "degraded" ]; then
  # Value asserted present, never compared. See the mode note in the header.
  pass "objective: $OBJ (degraded mode: presence only, value not compared)"
elif near "$OBJ" "$EXPECTED_OBJ" "$TOL"; then
  pass "objective: $OBJ (expected $EXPECTED_OBJ +/-$TOL)"
else
  fail "objective: $OBJ (expected $EXPECTED_OBJ +/-$TOL)"
fi

# 1b. The bound the legacy path prints (`BestLB = <v>`, five decimals: DecompAuto() in pf_RmpService_Solver_Manager.cpp;
#     the legacy path writes no envelope, so no more digits are published), against the hand oracle at the objective's
#     tolerance. The last occurrence is the final answer.
BEST_LB=$(grep -aE '^BestLB +=' "$RMP_OUT" 2>/dev/null | tail -1 | sed -n 's/^BestLB *= *\([-0-9.eE+]*\).*/\1/p')
BOUND_WORD=$(grep -aE '^Status[[:space:]]*=' "$RMP_OUT" 2>/dev/null | tail -1 | sed -n 's/^Status[[:space:]]*=[[:space:]]*\([A-Za-z]*\).*/\1/p')
if [ "$MODE" = "degraded" ] || [ "$BOUND_WORD" != "Optimal" ]; then
  :   # no optimum published, so no bound to hold to the oracle: the status is judged below
elif [ -z "$BEST_LB" ]; then
  fail "bound: no 'BestLB =' value in rmp.out"
elif near "$BEST_LB" "$EXPECTED_OBJ" "$TOL"; then
  pass "bound: BestLB $BEST_LB (expected $EXPECTED_OBJ +/-$TOL, the five decimals the legacy path prints)"
else
  fail "bound: BestLB $BEST_LB (expected $EXPECTED_OBJ +/-$TOL)"
fi

#--------------------------------------------------------------------------
# 2. Solution status: the word the campaign's own records earned.
#    DecompAuto() in pf_RmpService_Solver_Manager.cpp prints "Status        = " and the
#    word on the same line. Matched tolerantly of column spacing.
#      strict    Optimal. Any other word -- notably Infeasible, which is how
#                a broken distributed run ends -- is a failure.
#      degraded  Feasible. The dead (or silent) leaf's block is priced on
#                the master's own copy of it, and a campaign that finishes
#                over a stand-in claims no proof of the original problem (the
#                honest end).
#--------------------------------------------------------------------------
STATUS=$(grep -aE '^Status[[:space:]]*=' "$RMP_OUT" 2>/dev/null \
         | tail -1 \
         | sed -n 's/^Status[[:space:]]*=[[:space:]]*\([A-Za-z]*\).*/\1/p')

EXPECTED_STATUS="Optimal"
[ "$MODE" = "degraded" ] && EXPECTED_STATUS="Feasible"   # over a stand-in the block claims no proof (see above)
if [ -z "$STATUS" ]; then
  fail "status: no 'Status =' line in the DECOMP Solution Info block"
elif [ "$STATUS" = "$EXPECTED_STATUS" ]; then
  pass "status: $STATUS"
else
  fail "status: $STATUS (expected $EXPECTED_STATUS)"
fi

#--------------------------------------------------------------------------
# 3. Distributed pricing actually happened.
#    "Total Generate Vars   =    <time> <pct> <count> <avg>" -- the third
#    numeric field after '=' is the call count. Under a pricing
#    defect this would be 1, so count >= 2 is the direct signal that
#    distributed columns are entering the master.
#
#    Hard for BOTH scenarios. The prompt allowed downgrading pf001 to a warning
#    only if pf001 legitimately produced a lower count on repeated runs; the
#    observed counts are 5 (pf001) and 7 (pf002) on every Phase 2 run, so that
#    condition never triggered.
#--------------------------------------------------------------------------
GENVARS=$(grep -aF 'Total Generate Vars' "$RMP_OUT" 2>/dev/null \
          | tail -1 \
          | sed 's/.*=//' \
          | awk '{print $3}')

if [ "$MODE" = "degraded" ]; then
  # Reported, not asserted: once a block falls back to local CBC pricing the
  # call count no longer measures what this check is written to measure.
  warn "generate-vars count: ${GENVARS:-<absent>} (degraded mode: not asserted)"
elif [ -z "$GENVARS" ]; then
  fail "generate-vars count: no 'Total Generate Vars' row in rmp.out"
elif awk -v n="$GENVARS" 'BEGIN { exit !(n >= 2) }'; then
  pass "generate-vars count: $GENVARS (>= 2, distributed columns entering the master)"
else
  fail "generate-vars count: $GENVARS (expected >= 2)"
fi

#--------------------------------------------------------------------------
# 3b. Every subproblem service actually took part.
#
#     Sections 1-4 are all blind to whether the distributed path ran at all.
#     DIP prices a block locally with CBC whenever the application returns no
#     column, and that fallback reproduces the known-good answer EXACTLY: a run
#     has been observed reporting objective 5.33, status Optimal, the right
#     generate-vars count and the right three path lengths while every single
#     REDUCED_COSTS write is failing and no subproblem service had published
#     one reply. The harness asserted the answer; DIP reproduced the answer;
#     nothing asserted the wire.
#
#     So assert the traffic directly, at the far end of it. Each subproblem
#     service must have published its cost reply the expected number of times.
#     The subproblem set is derived from the staged sub* directories in the
#     workdir rather than hardcoded, so a scenario with a different block count
#     needs no change here.
#--------------------------------------------------------------------------
if [ "${#SUBNAMES[@]}" -eq 0 ]; then
  fail "participation: no staged sub* directories under $WORKDIR, so the subproblem set could not be derived"
else
  for name in "${SUBNAMES[@]}"; do
    subOut="$WORKDIR/$name.out"
    # Counted once, in section 0, so this check and the degraded precondition
    # can never disagree about what a service published.
    count="${PUBLISH_COUNT[$name]}"

    if [ "$MODE" = "degraded" ]; then
      # Counts are all reported; only the survivors are asserted, and only for
      # presence. A degraded run has no expected reply count.
      echo "INFO  participation: $name published $count cost reply/replies"
      if [ "$name" = "$KILLED_NAME" ]; then
        : # killed mid-solve by design; it stops answering and that is the test
      elif [ ! -f "$subOut" ]; then
        fail "participation: $name.out not found at $subOut"
      elif [ "$count" -ge 1 ]; then
        pass "participation: $name survived the fault and published $count cost reply/replies"
      else
        fail "participation: $name was not the killed service yet published 0 cost replies, so the distributed path never ran for it"
      fi
    elif [ ! -f "$subOut" ]; then
      fail "participation: $name.out not found at $subOut"
    elif [ "$count" -eq 0 ]; then
      fail "participation: $name published 0 \"$PUBLISH_MARK\", so the distributed path did not run for this service. DIP prices an unanswered block locally with its internal CBC fallback and that reproduces the known-good objective exactly, so a correct answer above is NOT evidence that $name took part."
    elif [ "$count" -eq "$EXPECTED_REPLIES_PER_SUB" ]; then
      pass "participation: $name published $count cost replies (expected $EXPECTED_REPLIES_PER_SUB)"
    else
      fail "participation: $name published $count cost replies, expected exactly $EXPECTED_REPLIES_PER_SUB. An unequal or partial count means some blocks were answered by DIP's local CBC fallback rather than over the wire."
    fi
  done
fi

#--------------------------------------------------------------------------
# 3c. Batch pricing actually overlapped the remote solves.
#
#     The whole point of the batch pre-hook is that a pricing round publishes
#     every block's request before it waits for any reply, so the subproblem
#     services solve concurrently. "It got the right answer faster" is not
#     evidence of that -- a serial publish on a fast machine looks the same.
#
#     So measure it. pf_DecompApp emits one solver.pricing_diag record per
#     publish and per reply, each carrying round, block and a monotonic
#     microsecond stamp, and this check reconstructs the [publish, reply]
#     window of every block in every round. Two windows overlap when each
#     block's request went out before the other's reply came back. With an
#     explicit batch publish that is not scheduling luck; its absence is a defect.
#
#     Silent when no diagnostics are present. There is no serial-publish
#     control: the serial path does not exist, and PF_BATCH_PRICING=0 is
#     refused.
#--------------------------------------------------------------------------
RMP_ERR_DIAG="$WORKDIR/rmp.err"
DIAG_COUNT=0
if [ -f "$RMP_ERR_DIAG" ]; then
  DIAG_COUNT=$(grep -acF 'solver.pricing_diag' "$RMP_ERR_DIAG" 2>/dev/null)
  [ -n "$DIAG_COUNT" ] || DIAG_COUNT=0
fi

if [ "$DIAG_COUNT" -gt 0 ]; then
  # For each round: the widest overlapping pair, the number of blocks that
  # answered, and the round's wall clock (last reply minus first publish).
  # EXCLUDE_KILLED lets the degraded profile drop the SIGTERMed service, whose
  # window never closes and must not be allowed to satisfy the check.
  OVERLAP_REPORT=$(
    awk -v excludeService="${KILLED_SERVICE_ID:-}" '
      match($0, /phase=[a-z]+; round=[0-9]+; block=[0-9]+; subproblem_service_id=[0-9]+; iteration=[0-9]+; outcome=[a-z_]+; monotonic_us=[0-9]+/) {
        rec = substr($0, RSTART, RLENGTH)
        n = split(rec, parts, "; ")
        delete f
        for (i = 1; i <= n; i++) {
          split(parts[i], kv, "=")
          f[kv[1]] = kv[2]
        }
        if (excludeService != "" && f["subproblem_service_id"] == excludeService) next

        key = f["round"] SUBSEP f["block"]
        if (f["phase"] == "publish" && f["outcome"] == "sent") {
          pub[key] = f["monotonic_us"]
          blocks[f["round"] SUBSEP f["block"]] = f["block"]
          rounds[f["round"]] = 1
        } else if (f["phase"] == "reply") {
          rep[key] = f["monotonic_us"]
          if (f["outcome"] == "filled") filled[key] = 1
        }
        next
      }
      END {
        overlapRounds = 0
        bestRound = ""; bestA = ""; bestB = ""; bestUs = 0
        for (r in rounds) {
          nb = 0
          delete bl
          for (k in pub) {
            split(k, kk, SUBSEP)
            if (kk[1] == r && (k in rep)) { bl[++nb] = kk[2] }
          }
          roundOverlap = 0
          for (i = 1; i <= nb; i++) {
            for (j = i + 1; j <= nb; j++) {
              ka = r SUBSEP bl[i]; kb = r SUBSEP bl[j]
              # windows overlap when each request went out before the other
              # reply came back
              if (pub[ka] < rep[kb] && pub[kb] < rep[ka]) {
                roundOverlap = 1
                lo = (pub[ka] > pub[kb]) ? pub[ka] : pub[kb]
                hi = (rep[ka] < rep[kb]) ? rep[ka] : rep[kb]
                if (hi - lo > bestUs) {
                  bestUs = hi - lo; bestRound = r; bestA = bl[i]; bestB = bl[j]
                }
              }
            }
          }
          if (roundOverlap) overlapRounds++
          # round wall clock
          minPub = ""; maxRep = ""
          for (k in pub) {
            split(k, kk, SUBSEP)
            if (kk[1] != r) continue
            if (minPub == "" || pub[k] < minPub) minPub = pub[k]
            if (k in rep) { if (maxRep == "" || rep[k] > maxRep) maxRep = rep[k] }
          }
          if (minPub != "" && maxRep != "") span[r] = maxRep - minPub
          nRounds++
        }
        totalSpan = 0; spanCount = 0
        for (r in span) { totalSpan += span[r]; spanCount++ }
        printf "%d %d %s %s %s %d %d\n", nRounds, overlapRounds,
               (bestRound == "" ? "-" : bestRound),
               (bestA == "" ? "-" : bestA),
               (bestB == "" ? "-" : bestB),
               bestUs,
               (spanCount > 0 ? int(totalSpan / spanCount) : 0)
      }
    ' "$RMP_ERR_DIAG"
  )

  read -r DIAG_ROUNDS DIAG_OVERLAP_ROUNDS DIAG_BEST_ROUND DIAG_BEST_A DIAG_BEST_B DIAG_BEST_US DIAG_MEAN_SPAN_US <<< "$OVERLAP_REPORT"
  [ -n "${DIAG_ROUNDS:-}" ] || DIAG_ROUNDS=0
  [ -n "${DIAG_OVERLAP_ROUNDS:-}" ] || DIAG_OVERLAP_ROUNDS=0

  echo "INFO  batch pricing: $DIAG_ROUNDS round(s) with diagnostics; mean round span ${DIAG_MEAN_SPAN_US:-0} us"

  if [ "$DIAG_OVERLAP_ROUNDS" -ge 1 ]; then
    # The verdict is how many rounds overlapped; that is what this assertion
    # decided and all it says. Which round is widest, which two blocks it
    # is, and by how many microseconds they overlapped all vary run to run
    # on the same binaries, so they are narration and go beneath the verdict,
    # indented, where nothing reads them as a result.
    pass "pricing overlap: $DIAG_OVERLAP_ROUNDS of $DIAG_ROUNDS round(s) overlapped"
    echo "      widest: round $DIAG_BEST_ROUND, blocks $DIAG_BEST_A and $DIAG_BEST_B shared ${DIAG_BEST_US} us"
  else
    fail "pricing overlap: no round had two blocks whose [publish, reply] windows overlap, so the batch hook published $DIAG_ROUNDS round(s) but the remote solves still ran one after another"
  fi
fi

#--------------------------------------------------------------------------
# 4. pf002 only: the three path lengths.
#    Variable names in the "Optimal Solution is" block are MPS-mangled
#    (PATH_L@0..PATH_L@2), so the assertion is on the sorted multiset of
#    values, never on names.
#--------------------------------------------------------------------------
#    A bare PATH_L@ match is not safe: a real rmp.out carries ~24 additional
#    matrix-dump rows of the form "176 PATH_L@0 sub000@9 1", where PATH_L@0 is
#    field 2 rather than field 1. Extraction is therefore anchored to the text
#    of the LAST "Optimal Solution is" block, consistent with the tail -1 used
#    for the objective, status and generate-vars checks, and the value count is
#    asserted rather than trimmed with tail. The block is headed "Best Solution
#    is" where the status word is not Optimal: the header says what the status
#    line said.
if [ -n "$EXPECTED_PATHS" ] && [ "$MODE" = "strict" ]; then
  SOLUTION_BLOCK=$(awk '
    /(Optimal|Best) Solution is/                          { buf = ""; capturing = 1; next }
    capturing && /(Optimal|Best) Solution can be found/   { capturing = 0; next }
    capturing                                      { buf = buf $0 "\n" }
    END                                            { printf "%s", buf }
  ' "$RMP_OUT" 2>/dev/null)

  if [ -z "$SOLUTION_BLOCK" ]; then
    fail "path lengths: no 'Optimal Solution is' or 'Best Solution is' block in rmp.out"
    PATHVALS=()
  else
    mapfile -t PATHVALS < <(
      printf '%s\n' "$SOLUTION_BLOCK" \
        | awk '$1 ~ /^PATH_L@[0-9]+$/ && $2 ~ /^-?[0-9]+\.?[0-9]*([eE][-+]?[0-9]+)?$/ { print $2 }' \
        | sort -g
    )
  fi

  if [ -z "$SOLUTION_BLOCK" ]; then
    : # already reported above
  elif [ "${#PATHVALS[@]}" -ne 3 ]; then
    fail "path lengths: found ${#PATHVALS[@]} PATH_L@ values in the last solution block, expected 3"
  else
    read -r -a WANT <<< "$EXPECTED_PATHS"
    ok=1
    for i in 0 1 2; do
      near "${PATHVALS[$i]}" "${WANT[$i]}" "$TOL" || ok=0
    done
    if [ "$ok" = 1 ]; then
      pass "path lengths: ${PATHVALS[*]} (expected ${WANT[*]} +/-$TOL each)"
    else
      fail "path lengths: ${PATHVALS[*]} (expected ${WANT[*]} +/-$TOL each)"
    fi
  fi
fi

#--------------------------------------------------------------------------
# 5. degraded mode only: the degradation must have been RECORDED.
#
#    The point of the fault-injection run is not that the solve survives -- DIP
#    prices the orphaned block locally with CBC and would survive silently. The
#    point is that the RMP emits a structured transport.timeout record naming
#    the service that stopped answering, so a degraded answer is never mistaken
#    for a healthy one.
#
#    Structured records go to stderr (pf_Error.h writes them to std::cerr), and
#    run_scenario.sh captures each service's stderr to <name>.err, so this reads
#    rmp.err rather than rmp.out. One record per line, so both the code and the
#    service id must appear on the SAME line.
#--------------------------------------------------------------------------
if [ "$MODE" = "degraded" ]; then
  RMP_ERR="$WORKDIR/rmp.err"
  DEGRADED_NAME=""
  [ -f "$WORKDIR/degraded_service" ] && DEGRADED_NAME=$(tr -d '[:space:]' < "$WORKDIR/degraded_service")
  # THE PRE-SOLVE ARM. A target killed BEFORE
  # the solve never adopts the campaign's module, so the RMP names it at its
  # readiness window -- transport.children_not_ready scope=subproblem:<id>,
  # Abort by the built-in default -- and never by a reply timeout; the two
  # consequence checks below read the code the run's mode ends in. The mode is
  # run_scenario.sh's <workdir>/degrade_mode (first-reply when absent).
  DEGRADE_MODE="first-reply"
  [ -f "$WORKDIR/degrade_mode" ] && DEGRADE_MODE=$(tr -d '[:space:]' < "$WORKDIR/degrade_mode")
  DEGRADE_CODE_ALT=""
  DEGRADE_ID_PATTERN_PREFIX_ALT=""
  if [ "$DEGRADE_MODE" = "pre-solve" ]; then
    DEGRADE_CODE="transport.children_not_ready"
    DEGRADE_ID_PATTERN_PREFIX="subproblem:"
  else
    DEGRADE_CODE="transport.timeout"
    DEGRADE_ID_PATTERN_PREFIX="subproblem_service_id[\"=:[:space:]]+\"?"
    # A target whose writers UNMATCHED before the reply
    # deadline (a SIGTERMed leaf's orderly exit, a SIGKILLed one about 2 s
    # later) is named by THE BOUND, not the deadline: the RMP's record is
    # transport.peer_lost scope=subproblem:<id> ... transition=unmatched, within
    # one 100 ms slice of the unmatch, and the block is priced as a reply
    # timeout is -- the envelope's code stays transport.timeout (the wire
    # status check below), its degradedBlocks reason peer_lost. The RMP's
    # record is either; a target that stays matched but silent still writes
    # the deadline's transport.timeout.
    DEGRADE_CODE_ALT="transport.peer_lost"
    DEGRADE_ID_PATTERN_PREFIX_ALT="scope=subproblem:"
  fi

  if [ -z "$DEGRADED_NAME" ]; then
    fail "degradation record: $WORKDIR/degraded_service is missing or empty, so the killed service is unknown"
  elif [ ! -f "$RMP_ERR" ]; then
    fail "degradation record: rmp.err not found at $RMP_ERR"
  else
    SERVICE_ID=$(tr -d '[:space:]' < "$WORKDIR/$DEGRADED_NAME/pf_Subprob_Service_Id.ini" 2>/dev/null)
    if [ -z "$SERVICE_ID" ]; then
      fail "degradation record: could not read $DEGRADED_NAME's service id from $WORKDIR/$DEGRADED_NAME/pf_Subprob_Service_Id.ini"
    else
      # Accept either the native-detail form (subproblem_service_id=10048) or
      # the JSON details form ("subproblem_service_id":"10048"); pf_Error.h
      # copies key=value segments into details on a best-effort basis and the
      # assertion should not depend on which one won.
      RECORD=$(grep -aF "$DEGRADE_CODE" "$RMP_ERR" 2>/dev/null \
               | grep -aE "${DEGRADE_ID_PATTERN_PREFIX}${SERVICE_ID}([^0-9]|$)" \
               | head -1)
      RECORD_CODE="$DEGRADE_CODE"
      if [ -z "$RECORD" ] && [ -n "$DEGRADE_CODE_ALT" ]; then
        RECORD=$(grep -aF "$DEGRADE_CODE_ALT" "$RMP_ERR" 2>/dev/null \
                 | grep -aE "${DEGRADE_ID_PATTERN_PREFIX_ALT}${SERVICE_ID}([^0-9]|$)" \
                 | head -1)
        RECORD_CODE="$DEGRADE_CODE_ALT"
      fi
      if [ -n "$RECORD" ]; then
        pass "degradation record: $RECORD_CODE naming $DEGRADED_NAME (service id $SERVICE_ID) present on the RMP's stderr (mode $DEGRADE_MODE)"
      else
        fail "degradation record: no $DEGRADE_CODE${DEGRADE_CODE_ALT:+ or $DEGRADE_CODE_ALT} record naming $DEGRADED_NAME (service id $SERVICE_ID) in $RMP_ERR (mode $DEGRADE_MODE)"
      fi
    fi
  fi

  # THE LYING CHILD (mode liar). The target is
  # never killed: it adopted, said so, and withheld every reply. The reply limit
  # named it (the record above, transport.timeout) and nothing else did -- the
  # liveliness lease must NOT fire for a child that is alive -- and the
  # Substitute policy's round-skip followed, so the campaign ended Feasible with
  # the block priced locally (the degraded profile reads the objective's
  # presence, not its value; the legacy application has no exit code to read).
  if [ "$DEGRADE_MODE" = "liar" ] && [ -n "$DEGRADED_NAME" ] && [ -f "$RMP_ERR" ]; then
    LIAR_ID=$(tr -d '[:space:]' < "$WORKDIR/$DEGRADED_NAME/pf_Subprob_Service_Id.ini" 2>/dev/null)
    if grep -aF 'transport.peer_lost' "$RMP_ERR" 2>/dev/null | grep -aqE "scope=subproblem:${LIAR_ID}([^0-9]|$)"; then
      fail "liar: the lease named $DEGRADED_NAME (transport.peer_lost) although it was alive; the limit, not the lease, must bound a liar"
    else
      pass "liar: no transport.peer_lost names $DEGRADED_NAME -- the liar is alive, the lease did not fire; the reply limit bounded it"
    fi
    if grep -aF 'outcome=round_skipped' "$RMP_ERR" 2>/dev/null | grep -aqE "subproblem_service_id=${LIAR_ID}([^0-9]|$)"; then
      pass "liar: Substitute's round-skip followed (solver.pricing_diag ... outcome=round_skipped for service id $LIAR_ID)"
    else
      fail "liar: no round_skipped record for service id $LIAR_ID in $RMP_ERR"
    fi
    LIAR_APPLIED=$(grep -ac 'chaos=lie_ready_without_reply applied' "$WORKDIR/$DEGRADED_NAME.err" 2>/dev/null)
    [ -n "$LIAR_APPLIED" ] || LIAR_APPLIED=0
    if [ "$LIAR_APPLIED" -ge 1 ]; then
      pass "liar: $DEGRADED_NAME logged the fault applied ($LIAR_APPLIED withheld reply(ies))"
    else
      fail "liar: $DEGRADED_NAME never logged chaos=lie_ready_without_reply applied"
    fi
    LIAR_ADOPTED=$(grep -ac 'module_adopted_published' "$WORKDIR/$DEGRADED_NAME.err" 2>/dev/null)
    [ -n "$LIAR_ADOPTED" ] || LIAR_ADOPTED=0
    if [ "$LIAR_ADOPTED" -ge 1 ]; then
      pass "liar: $DEGRADED_NAME published state.module_adopted (it said it was ready)"
    else
      fail "liar: $DEGRADED_NAME never published state.module_adopted"
    fi
    # The legacy pf002 application prints its objective and ends at teardown (no
    # exit code of its own, no envelope file): the substitution's evidence is the
    # master's -- the block is resolved as a REPLY TIMEOUT, never as a peer loss.
    if grep -aF 'cause=reply_timeout' "$RMP_ERR" 2>/dev/null | grep -aqE "subproblem_service_id=${LIAR_ID}([^0-9]|$)"; then
      pass "liar: the master resolved $DEGRADED_NAME's block as a reply timeout (solver.pricing_diag ... cause=reply_timeout for service id $LIAR_ID), and the campaign ended above"
    else
      fail "liar: no cause=reply_timeout record for service id $LIAR_ID in $RMP_ERR"
    fi
  fi

  # Informational: stale-reply rejections are expected but not required. A
  # SIGTERMed service simply stops answering; whether a late reply also races
  # the next arm depends on timing.
  STALE_COUNT=$(grep -acF 'transport.stale_reply' "$RMP_ERR" 2>/dev/null)
  [ -n "$STALE_COUNT" ] || STALE_COUNT=0
  echo "INFO  stale-reply rejections on the RMP's stderr: $STALE_COUNT"

  #------------------------------------------------------------------------
  # 5b. The failure must have travelled APP-WARD as data.
  #
  #     The check above proves the RMP knew. It does not prove anybody else
  #     did, and that distinction is the whole point of the PF_SERVICE_STATUS
  #     topic: without it a subproblem that died mid-solve would reach the
  #     submitting application as SILENCE, with the only evidence in another
  #     process's stderr.
  #
  #     The app's stream is app.err, not app.out: status records are written
  #     to stderr for the same reason the pricing diagnostics are --
  #     stdout carries the frozen banners and harness markers (R5). Both
  #     streams are captured by run_scenario.sh, so no redirect is needed.
  #
  #     Both the code and the killed service's id must appear on the SAME
  #     line, so a transport.timeout about some other service cannot satisfy
  #     this.
  #------------------------------------------------------------------------
  APP_ERR="$WORKDIR/app.err"
  APP_OUT="$WORKDIR/app.out"
  if [ -z "$DEGRADED_NAME" ]; then
    : # already reported above
  elif [ ! -f "$APP_ERR" ] && [ ! -f "$APP_OUT" ]; then
    fail "wire status: neither app.err nor app.out found in $WORKDIR"
  else
    SERVICE_ID=$(tr -d '[:space:]' < "$WORKDIR/$DEGRADED_NAME/pf_Subprob_Service_Id.ini" 2>/dev/null)
    if [ -z "$SERVICE_ID" ]; then
      fail "wire status: could not read $DEGRADED_NAME's service id"
    else
      WIRE_RECORD=$(cat "$APP_ERR" "$APP_OUT" 2>/dev/null \
                    | grep -aF 'serviceErrors' \
                    | grep -aF "$DEGRADE_CODE" \
                    | grep -aE "(origin|originServiceId)[\"=:[:space:]]+\"?${SERVICE_ID}([^0-9]|$)" \
                    | head -1)
      if [ -n "$WIRE_RECORD" ]; then
        pass "wire status: the app received a serviceErrors entry with code $DEGRADE_CODE naming $DEGRADED_NAME (service id $SERVICE_ID)"
      else
        fail "wire status: no serviceErrors entry with code $DEGRADE_CODE naming $DEGRADED_NAME (service id $SERVICE_ID) in the app's captured output; the failure did not travel app-ward as data"
      fi
    fi
  fi
fi

#--------------------------------------------------------------------------
# 6. --inject-stale runs only: the injected reply must have been REJECTED.
#
#    Strict mode is deliberately still in force above, so the objective, the
#    status and the three path lengths have already been asserted. That is the
#    whole point: a stale reply that is correctly rejected must leave the
#    known-good answer untouched. This adds the positive evidence that the
#    rejection actually happened rather than the sample simply going missing.
#--------------------------------------------------------------------------
if [ -f "$WORKDIR/injected_stale" ]; then
  RMP_ERR="$WORKDIR/rmp.err"
  # The record must name the PUBLISHED sample -- the
  # quadruple and the iteration run_scenario.sh wrote into injected_stale after
  # the tool's publish -- never merely exist, and never the tool's own line. An
  # empty file means the tool published nothing.
  INJ_RMP=$(sed -n 's/^rmpId=\([0-9]*\) .*/\1/p' "$WORKDIR/injected_stale" 2>/dev/null)
  INJ_RMPSVC=$(sed -n 's/.* rmpServiceId=\([0-9]*\) .*/\1/p' "$WORKDIR/injected_stale" 2>/dev/null)
  INJ_SUB=$(sed -n 's/.* subprobId=\([0-9]*\) .*/\1/p' "$WORKDIR/injected_stale" 2>/dev/null)
  INJ_SUBSVC=$(sed -n 's/.* subprobServiceId=\([0-9]*\) .*/\1/p' "$WORKDIR/injected_stale" 2>/dev/null)
  INJ_ITER=$(sed -n 's/.* iterCount=\([0-9]*\)$/\1/p' "$WORKDIR/injected_stale" 2>/dev/null)
  if [ ! -f "$RMP_ERR" ]; then
    fail "stale-reply rejection: rmp.err not found at $RMP_ERR"
  elif [ -z "$INJ_RMP" ] || [ -z "$INJ_RMPSVC" ] || [ -z "$INJ_SUB" ] || [ -z "$INJ_SUBSVC" ] || [ -z "$INJ_ITER" ]; then
    fail "stale-reply rejection: nothing was injected ($WORKDIR/injected_stale names no published sample; see summary.txt's inject-stale line)"
  else
    STALE_RECORD=$(grep -aF 'transport.stale_reply' "$RMP_ERR" 2>/dev/null \
      | grep -aE "got_rmp_id=${INJ_RMP};.*got_rmp_service_id=${INJ_RMPSVC};.*got_subprob_id=${INJ_SUB};.*got_subprob_service_id=${INJ_SUBSVC};.*got_iteration=${INJ_ITER}([^0-9]|$)" \
      | head -1)
    if [ -n "$STALE_RECORD" ]; then
      pass "stale-reply rejection: the RMP rejected the PUBLISHED sample by name (transport.stale_reply with rmp_id $INJ_RMP, rmp_service_id $INJ_RMPSVC, subprob_id $INJ_SUB, subprob_service_id $INJ_SUBSVC, iteration $INJ_ITER)"
    else
      fail "stale-reply rejection: no transport.stale_reply record in $RMP_ERR names the published sample (rmp_id $INJ_RMP, subprob_service_id $INJ_SUBSVC, iteration $INJ_ITER): the sample was not rejected, or never arrived"
    fi
  fi
fi

#--------------------------------------------------------------------------
echo "----"
if [ "$FAILURES" -eq 0 ]; then
  echo "ASSERT PASS  ($SCENARIO, $MODE)"
  exit 0
fi
echo "ASSERT FAIL  ($SCENARIO, $MODE): $FAILURES hard assertion(s) failed"
exit 1
