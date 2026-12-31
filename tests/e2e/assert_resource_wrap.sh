#!/usr/bin/env bash
#
# assert_resource_wrap.sh -- THE RESOURCE PATH'S WRAPPED ITERATION COUNT.
# The verdict of
# run_resource.sh --allocation-wrap TOOL (lane pf004b-wrap).
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# WHAT IT CLAIMS. Messenger.idl mandates that iterCount increments to its
# maximum and is then reset to 1, and the resource leaf's watermark honours
# that reset as the price path's does: of two allocations on robot A's own
# routing key, 0xffffffff then 1, the second is ACCEPTED, and says so in the
# listener's wrap_accepted record. A watermark that discarded the reset would
# log "Discarded a stale resource allocation." with iterCount=1;
# lastIter=4294967295 (measured). This asserter pins:
#
#   the tool matched         pf_InjectAllocation matched robot A's reader and
#                            published both samples (exit 0; between.err)
#   the first sample         taken up by the leaf: its cut mark at round
#                            4294967295 (the leaf solves what it accepts)
#   the second sample        accepted as the wrap -- the record
#                            `phase=resource_allocation; ... iterCount=1;
#                            lastIter=4294967295; outcome=wrap_accepted` and
#                            the cut mark at round 1 after the first -- and
#                            NEVER discarded as stale
#   the master               rejects both answers by name as answers to
#                            allocations it never sent (PF_RESOURCE_STALE ...
#                            no outstanding request) and writes no
#                            transport.stale_reply record
#   the next campaign        optimal at the lane's own oracle, exit 0
#                            (between_verdict's check, repeated here): a
#                            campaign that meets no fault is unchanged
#
# Usage: assert_resource_wrap.sh <workdir> [<oracle>]
# Exit status: 0 every check held, 1 otherwise.

set -uo pipefail

WORKDIR="${1:-}"
ORACLE="${2:-40.0}"
TOLERANCE="0.005"
[ -n "$WORKDIR" ] && [ -d "$WORKDIR" ] || { echo "assert_resource_wrap.sh: workdir missing" >&2; exit 1; }

PASS=0
FAIL=0
ok()   { echo "PASS  $*"; PASS=$((PASS + 1)); }
bad()  { echo "FAIL  $*"; FAIL=$((FAIL + 1)); }

WRAP_MAX=4294967295
ROBOT_A_DIR="sub1"
ROBOT_A_ID=10058
SUB_OUT="$WORKDIR/$ROBOT_A_DIR.out"
SUB_ERR="$WORKDIR/$ROBOT_A_DIR.err"
RMP_OUT="$WORKDIR/rmp.out"
RMP_ERR="$WORKDIR/rmp.err"
TOOL_ERR="$WORKDIR/between.err"
TOOL_OUT="$WORKDIR/between.out"

count()   { pf_c=$(grep -acF -- "$2" "$1" 2>/dev/null); [ -n "$pf_c" ] || pf_c=0; printf '%s' "$pf_c"; }
countre() { pf_c=$(grep -acE -- "$2" "$1" 2>/dev/null); [ -n "$pf_c" ] || pf_c=0; printf '%s' "$pf_c"; }
line_of() { grep -a -n -F -- "$2" "$1" 2>/dev/null | head -1 | cut -d: -f1; }
overall() {
  python3 - "$1" "$2" <<'PYEOF' 2>/dev/null
import json, sys
try:
    with open(sys.argv[1]) as f:
        print(json.load(f)["overall"][sys.argv[2]])
except Exception:
    sys.exit(1)
PYEOF
}
near() {
  python3 -c "
import sys
try:
    sys.exit(0 if abs(float('$1') - float('$2')) <= $TOLERANCE else 1)
except Exception:
    sys.exit(1)" 2>/dev/null
}

echo "---- resource wrap lane assertions (pf004b-wrap; FI-7, B-008) ----"

#--------------------------------------------------------------------------
# 1. The tool matched robot A's reader and published both samples.
#--------------------------------------------------------------------------
key="$(cat "$WORKDIR/wrap_key.txt" 2>/dev/null | tr '\n' ' ')"
echo "      key (rmpId rmpServiceId subprobId subprobServiceId): $key"
if [ "$(cat "$WORKDIR/between_exit_code" 2>/dev/null)" = "0" ]; then
  ok "tool: pf_InjectAllocation exit 0"
else
  bad "tool: exit '$(cat "$WORKDIR/between_exit_code" 2>/dev/null)' (expected 0)"
fi
matched="$(grep -a -o -E 'pf_InjectAllocation: matched a RESOURCE_ALLOCATION reader after [0-9]+ ms' "$TOOL_ERR" 2>/dev/null | head -1)"
if [ -n "$matched" ]; then
  ok "tool: $matched"
else
  bad "tool: no 'matched a RESOURCE_ALLOCATION reader after <n> ms' line"
fi
if [ "$(countre "$TOOL_ERR" "pf_InjectAllocation: published .* subprobServiceId=$ROBOT_A_ID iterCount=$WRAP_MAX ")" = 1 ] \
   && [ "$(countre "$TOOL_ERR" "pf_InjectAllocation: published .* subprobServiceId=$ROBOT_A_ID iterCount=1 ")" = 1 ]; then
  ok "tool: published two samples to $ROBOT_A_ID, iterCount $WRAP_MAX then 1"
else
  bad "tool: the two published lines (iterCount $WRAP_MAX then 1) are not both there"
fi

#--------------------------------------------------------------------------
# 2. THE LEAF'S WATERMARK: the first sample taken up, the second ACCEPTED as
#    the wrap and taken up, never discarded.
#--------------------------------------------------------------------------
echo "      --- RECORDED: robot A's records of the two samples ---"
grep -a -E "Discarded a stale resource allocation|outcome=wrap_accepted" "$SUB_ERR" 2>/dev/null | grep -a -o -E 'native_detail":"[^"]*' | sed 's/^/        /'
grep -a -E "^PF_CUT_SENT: subproblem service $ROBOT_A_ID round ($WRAP_MAX|1) " "$SUB_OUT" 2>/dev/null | sed 's/^/        /'
first_line="$(line_of "$SUB_OUT" "PF_CUT_SENT: subproblem service $ROBOT_A_ID round $WRAP_MAX ")"
if [ -n "$first_line" ]; then
  ok "first sample: taken up and answered -- PF_CUT_SENT at round $WRAP_MAX (sub1.out line $first_line)"
else
  bad "first sample: no PF_CUT_SENT at round $WRAP_MAX on robot A"
fi
wrap_rec="$(grep -a 'outcome=wrap_accepted' "$SUB_ERR" 2>/dev/null | grep -a -o -E 'native_detail":"[^"]*' | head -1)"
if printf '%s' "$wrap_rec" | grep -qE "phase=resource_allocation; rmpId=[0-9]+; subprobServiceId=$ROBOT_A_ID; iterCount=1; lastIter=$WRAP_MAX; outcome=wrap_accepted"; then
  ok "second sample: ACCEPTED as the wrap -- ${wrap_rec#native_detail\":\"}"
else
  bad "second sample: no wrap_accepted record for iterCount=1 after lastIter=$WRAP_MAX (got '$wrap_rec')"
fi
discards="$(grep -a 'Discarded a stale resource allocation' "$SUB_ERR" 2>/dev/null | grep -a -c "iterCount=1; lastIter=$WRAP_MAX")"
if [ "$discards" = 0 ]; then
  ok "second sample: NOT discarded as stale (B-008's RED record is absent)"
else
  bad "second sample: discarded as stale $discards time(s) -- B-008's defect (iterCount=1; lastIter=$WRAP_MAX)"
fi
second_line="$(grep -a -n -F "PF_CUT_SENT: subproblem service $ROBOT_A_ID round 1 " "$SUB_OUT" 2>/dev/null | awk -F: -v f="${first_line:-0}" '$1 > f {print $1; exit}')"
if [ -n "$first_line" ] && [ -n "$second_line" ]; then
  ok "second sample: taken up and answered -- PF_CUT_SENT at round 1 (sub1.out line $second_line), after the first"
else
  bad "second sample: no PF_CUT_SENT at round 1 after the first sample's (line '$first_line')"
fi

#--------------------------------------------------------------------------
# 3. THE MASTER: both answers rejected by name, nothing stale recorded.
#--------------------------------------------------------------------------
if [ "$(count "$RMP_OUT" "PF_RESOURCE_STALE: subproblem service $ROBOT_A_ID iteration $WRAP_MAX rejected (no outstanding request).")" = 1 ] \
   && [ "$(count "$RMP_OUT" "PF_RESOURCE_STALE: subproblem service $ROBOT_A_ID iteration 1 rejected (no outstanding request).")" = 1 ]; then
  ok "master: both answers rejected by name -- PF_RESOURCE_STALE ... no outstanding request, once each"
else
  bad "master: the two PF_RESOURCE_STALE lines (iteration $WRAP_MAX and 1, no outstanding request) are not both there once"
fi
if [ "$(count "$RMP_ERR" '"code":"transport.stale_reply"')" = 0 ]; then
  ok "master: no transport.stale_reply record"
else
  bad "master: $(count "$RMP_ERR" '"code":"transport.stale_reply"') transport.stale_reply record(s)"
fi

#--------------------------------------------------------------------------
# 4. THE NEXT CAMPAIGN, unchanged: optimal at the oracle, exit 0.
#--------------------------------------------------------------------------
app2_exit="$(cat "$WORKDIR/app2_exit_code" 2>/dev/null)"
status2="$(overall "$WORKDIR/app2/results.json" status)"
objective2="$(overall "$WORKDIR/app2/results.json" objectiveValue)"
if [ "$app2_exit" = 0 ] && [ "$status2" = "optimal" ] && near "$objective2" "$ORACLE"; then
  ok "campaign 2: optimal $objective2 (oracle $ORACLE), app exit 0 -- a campaign that meets no fault is unchanged"
else
  bad "campaign 2: exit '$app2_exit' status '$status2' objective '$objective2' (expected 0, optimal, $ORACLE)"
fi

echo "----"
if [ "$FAIL" -eq 0 ]; then
  echo "ASSERT PASS  (pf004b-wrap) -- $PASS check(s)"
  exit 0
fi
echo "ASSERT FAIL  (pf004b-wrap) -- $PASS passed, $FAIL failed"
exit 1
