#!/bin/bash
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# selftest_nodist_expect.sh -- turn the nodist gate self-test into a test that
# PASSES when the thing it proves happens.
#
# PF_E2E_SELFTEST_NODIST=1 reproduces the "lying green" run on demand: pf002
# with a one-second reply timeout and every subproblem service SIGTERMed at the
# RMP's first price publish. DIP then prices the blocks locally with its
# internal CBC fallback and reports the correct objective and the correct path
# lengths while the distributed path never ran; its status word is Feasible,
# the honest one for a campaign priced on stand-ins. Strict
# assertions are SUPPOSED to fail on that run -- that failure is the proof that
# the participation assertion has teeth.
#
# So the scenario's own exit code is inverted here, and inverted carefully.
# WILL_FAIL would accept ANY non-zero exit: a staging error, a missing binary,
# a constellation that never came up, a harness defect -- every one of those also
# exits non-zero and would be recorded as this test passing. That is the
# failure mode this wrapper exists to prevent. It therefore asserts the SHAPE
# of the failure, not merely its presence:
#
#   (a) the scenario exited non-zero;
#   (b) the strict participation assertion is what failed;
#   (c) the kills actually went out at the RMP's first price publish AND every
#       target actually exited, so the run really is the no-distribution run
#       and not some other accident;
#   (d) NOTHING ELSE failed -- any other FAIL line means the run broke for a
#       reason that has nothing to do with what is being proved.
#
# All four must hold. Each prints its own verdict, so a failure here names
# which of the four conditions did not.
#
# The scenario is run under the harness's own timeout (run_scenario.sh
# --timeout, default 300s); this wrapper imposes none of its own.
set -u

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"

STAMP="$(date -u +%Y%m%dT%H%M%SZ)"
WORKDIR="$REPO_ROOT/tests/e2e/.runs/$STAMP-selftest_nodist"
SUMMARY="$WORKDIR/summary.txt"

echo "selftest_nodist_expect: running the nodist gate self-test; strict assertions are EXPECTED to fail"
echo "selftest_nodist_expect: workdir $WORKDIR"

PF_E2E_SELFTEST_NODIST=1 "$REPO_ROOT/tests/e2e/run_scenario.sh" \
  --scenario pf002 --workdir "$WORKDIR"
SCN_RC=$?

echo "----"
FAILED=0

check() {
  # check <ok:0|1> <condition-name> <what-is-expected>
  if [ "$1" = 0 ]; then
    printf 'PASS  %s: %s\n' "$2" "$3"
  else
    printf 'FAIL  %s: %s\n' "$2" "$3"
    FAILED=$((FAILED + 1))
  fi
}

# (a) -- read from the exit code, not from the log.
if [ "$SCN_RC" -ne 0 ]; then
  check 0 "(a) scenario exit" "the scenario exited $SCN_RC, non-zero as required"
else
  check 1 "(a) scenario exit" "the scenario exited 0; the lying-green run was NOT caught"
fi

# The remaining three are read from summary.txt. The SIGTERM lines are written
# there by a background watcher and never reach stdout, so the file is the only
# place all three can be read from.
if [ ! -f "$SUMMARY" ]; then
  check 1 "(b) participation FAIL" "no summary.txt at $SUMMARY"
  check 1 "(c) kills at the price publish" "no summary.txt at $SUMMARY"
  check 1 "(d) no other FAIL line" "no summary.txt at $SUMMARY"
else
  # (b) the strict participation assertion is the one that failed.
  PARTICIPATION_FAILS=$(/usr/bin/grep -acE '^FAIL  participation: ' "$SUMMARY")
  if [ "$PARTICIPATION_FAILS" -ge 1 ]; then
    check 0 "(b) participation FAIL" "$PARTICIPATION_FAILS strict participation assertion(s) failed"
  else
    check 1 "(b) participation FAIL" "no 'FAIL  participation:' line in summary.txt"
  fi

  # (c) the kills went out, at the mark, and every one of them landed. The mark
  #     itself is never spelled here -- tests/e2e/marks.sh owns every mark;
  #     this matches the harness's own prose for the event.
  #
  #     SENT IS NOT LANDED. A child that outlives its
  #     SIGTERM keeps answering, and a run in which the subproblem services
  #     went on answering is the one thing this self-test must never certify:
  #     it would be asserting that the participation check has teeth while
  #     handing it a run that is never toothless. run_scenario.sh's kill
  #     helper appends the outcome -- which signal, after how long -- to each
  #     of these lines, so every one of them has to carry one.
  KILLS=$(/usr/bin/grep -acF "selftest: SIGTERM sent to" "$SUMMARY")
  KILLS_AT_MARK=$(/usr/bin/grep -acF "at the RMP's first price publish" "$SUMMARY" )
  KILLS_CONFIRMED=$(/usr/bin/grep -acE "selftest: SIGTERM sent to .*exited after " "$SUMMARY")
  if [ "$KILLS" -ge 1 ] && [ "$KILLS_AT_MARK" -ge 1 ] && [ "$KILLS_CONFIRMED" = "$KILLS" ]; then
    check 0 "(c) kills at the price publish" "$KILLS SIGTERM(s) sent at the RMP's first price publish, and all $KILLS_CONFIRMED target(s) exited"
    # Quoted here because this is the only place they survive: the workdir is
    # removed when the wrapper passes, and these lines are the whole record of
    # what the injection actually did to each child.
    /usr/bin/grep -aF "selftest: SIGTERM sent to" "$SUMMARY" | sed 's/^ */        /'
  elif [ "$KILLS" -ge 1 ] && [ "$KILLS_AT_MARK" -ge 1 ]; then
    check 1 "(c) kills at the price publish" "$KILLS SIGTERM(s) went out but only $KILLS_CONFIRMED of them record an exit; a subproblem service outlived its kill, so this was not the no-distribution run"
  else
    check 1 "(c) kills at the price publish" "no 'selftest: SIGTERM sent to ... at the RMP's first price publish' line; the run was not the no-distribution run"
  fi

  # (d) nothing else failed. ASSERT FAIL is the scenario's own tally line and
  #     does not start with FAIL, so it is not counted here. The status line is
  #     part of this run's shape: every block is priced on a stand-in, so the
  #     master's block says Feasible (the honest end), and the strict profile,
  #     which wants Optimal, fails on exactly that word.
  HONEST_WORD='FAIL  status: Feasible (expected Optimal)'
  OTHER_FAILS=$(/usr/bin/grep -aE '^FAIL  ' "$SUMMARY" | /usr/bin/grep -avE '^FAIL  participation: ' | /usr/bin/grep -avxF -- "$HONEST_WORD" | /usr/bin/grep -ac . )
  if [ "$OTHER_FAILS" = 0 ] && /usr/bin/grep -aqxF -- "$HONEST_WORD" "$SUMMARY"; then
    check 0 "(d) no other FAIL line" "participation, and the block's honest word Feasible, are the only assertions that failed"
  elif [ "$OTHER_FAILS" = 0 ]; then
    check 1 "(d) no other FAIL line" "the block did not say Feasible: a master that priced every block on a stand-in claimed more than that"
  else
    check 1 "(d) no other FAIL line" "$OTHER_FAILS other FAIL line(s) -- the run broke for an unrelated reason:"
    /usr/bin/grep -aE '^FAIL  ' "$SUMMARY" | /usr/bin/grep -avE '^FAIL  participation: ' | /usr/bin/grep -avxF -- "$HONEST_WORD" | sed 's/^/        /'
  fi
fi

echo "----"
if [ "$FAILED" -eq 0 ]; then
  echo "SELFTEST NODIST PASS  all 4 condition(s) held: the gate self-test failed in exactly the way it is supposed to"
  rm -rf "${WORKDIR:?}"
  exit 0
fi
echo "SELFTEST NODIST FAIL  $FAILED of 4 condition(s) did not hold -- workdir retained: $WORKDIR"
exit 1
