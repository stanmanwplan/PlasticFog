#!/usr/bin/env bash
#
# assert_lr_remote_abort_chaos.sh -- the knob's half of the verdict of
# `run_engines.sh --lane lr-remote-abort --chaos rmp=<spec>`.
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# WHAT IT CLAIMS, on top of assert_lr_remote_abort.sh (which the lane runs
# first, unchanged): the chaos fault the lane set FIRED, and the abort's
# terminal event is CONSUMED by the state machine rather than refused.
#
#   1. `chaos=delay_terminal_event_ms applied` appears in rmp.err when the spec
#      names that fault -- a knob that silently did nothing would make every
#      other line here meaningless.
#   2. exactly one recordAbortEscalation in rmp.err: the abort under test. It
#      is logged under the error CODE state.command_rejected (it always has
#      been), so it is counted by function, not by code.
#   3. no reportRejected record at st_NONE on any stream: an abort that reset
#      the machine before the solver thread's terminal event arrived would
#      show one refusal per abort; the knob holds that event back 1500 ms and
#      the machine waits for it.
#   4. no other state.command_rejected record anywhere.
#
# Usage: assert_lr_remote_abort_chaos.sh <workdir> <spec>
# Exit status: 0 every check held, 1 otherwise.

set -uo pipefail

WORKDIR="${1:-}"
SPEC="${2:-}"
[ -n "$WORKDIR" ] && [ -d "$WORKDIR" ] || { echo "assert_lr_remote_abort_chaos.sh: workdir missing" >&2; exit 1; }

PASS=0
FAIL=0
ok()  { echo "PASS  $*"; PASS=$((PASS + 1)); }
bad() { echo "FAIL  $*"; FAIL=$((FAIL + 1)); }
count() { local n; n=$(/usr/bin/grep -a -c -F -- "$2" "$1" 2>/dev/null); echo "${n:-0}"; }

echo "---- lr-remote-abort chaos assertions ($SPEC) ----"

case "$SPEC" in
  *delay_terminal_event_ms*)
    fired="$(count "$WORKDIR/rmp.err" 'chaos=delay_terminal_event_ms applied')"
    if [ "$fired" -ge 1 ]; then
      ok "chaos: the RMP applied delay_terminal_event_ms ($fired line(s): $(/usr/bin/grep -a -m1 -F 'chaos=delay_terminal_event_ms applied' "$WORKDIR/rmp.err"))"
    else
      bad "chaos: no 'chaos=delay_terminal_event_ms applied' line in rmp.err -- the knob did not fire"
    fi
    ;;
esac

escalations="$(count "$WORKDIR/rmp.err" 'recordAbortEscalation')"
if [ "$escalations" = 1 ]; then
  ok "abort: exactly one recordAbortEscalation in rmp.err"
else
  bad "abort: $escalations recordAbortEscalation record(s) in rmp.err, expected 1"
fi

refused_idle=0
rejected=0
for stream in "$WORKDIR"/*.err "$WORKDIR"/*.out; do
  [ -f "$stream" ] || continue
  n=$(/usr/bin/grep -a -F -- 'state.command_rejected' "$stream" 2>/dev/null | /usr/bin/grep -a -F -- 'reportRejected' \
        | /usr/bin/grep -a -c -F -- 'state=st_NONE')
  refused_idle=$((refused_idle + ${n:-0}))
  rejected=$((rejected + $(count "$stream" 'state.command_rejected')))
done
if [ "$refused_idle" = 0 ]; then
  ok "terminal event: consumed -- 0 refusals at st_NONE on any stream (B65)"
else
  bad "terminal event: $refused_idle refusal(s) at st_NONE -- the abort reset the machine before the terminal event"
  /usr/bin/grep -a -h -F 'state=st_NONE' "$WORKDIR"/*.err 2>/dev/null | /usr/bin/grep -a -F 'reportRejected' \
    | /usr/bin/grep -a -o '"native_detail":"[^"]*"' | sed 's/^/INFO  /'
fi
if [ "$rejected" = "$escalations" ]; then
  ok "command rejections: $rejected record(s), each the abort's own escalation; no refusal otherwise"
else
  bad "command rejections: $rejected state.command_rejected record(s) against $escalations escalation(s)"
fi

echo "----"
if [ "$FAIL" -eq 0 ]; then
  echo "ASSERT PASS  (lr-remote-abort-chaos) -- $PASS check(s)"
  exit 0
fi
echo "ASSERT FAIL  (lr-remote-abort-chaos) -- $PASS passed, $FAIL failed"
exit 1
