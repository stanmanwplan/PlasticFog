#!/usr/bin/env bash
#
# assert_resource_killed.sh -- THE RESOURCE WAIT READS THE LEASE. The verdict of
# run_resource.sh --kill-after-first-cut robot_a (lane pf004b-killed).
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# WHAT IT CLAIMS. The master's PRICE wait reads its peer-liveness set each
# slice (pf_ReplyTable::waitForBlock's predicate): a child whose writer
# unmatched or whose lease expired ends the wait at once, by name. The RESOURCE
# wait (pf_ResponseTable::waitForChild) does the same, shape for shape; without
# it a resource child killed inside a round is waited for to the reply deadline
# (measured: PF_RESOURCE_TIMEOUT after the 20 s deadline on this lane):
#
#   the kill          robot A ended by SIGKILL after its first cut mark (the
#                     runner's kill_utc, written first)
#   the record        transport.peer_lost scope=subproblem:10058; host=<h>;
#                     phase=reply; round=<r>; block=<b>; lease_s=5;
#                     transition=unmatched -- within 3 s of the kill (a local
#                     kill unmatches in about 2 s)
#   the line          `PF_RESOURCE_PEER_LOST: subproblem service 10058 was`
#                     `lost in round <r> (transition=unmatched; host=<h>)`
#                     after <ms> ms. -- and NO PF_RESOURCE_TIMEOUT line
#   the outcome       event=no_solution ... cause=reply_timeout with the
#                     detail peer_lost; transition=unmatched; host=<h> --
#                     resolved exactly as the resource timeout is: a resource
#                     child's policy is Abort, the campaign ends error, exit 9,
#                     no block substituted
#   THE BOUND         the wait ended within 5 s of the kill, where the
#                     deadline on this lane is 20 s (the lane's launch lines;
#                     the document declares none; the path's default 600 s)
#
# Usage: assert_resource_killed.sh <workdir>
# Exit status: 0 every check held, 1 otherwise.

set -uo pipefail

WORKDIR="${1:-}"
[ -n "$WORKDIR" ] && [ -d "$WORKDIR" ] || { echo "assert_resource_killed.sh: workdir missing" >&2; exit 1; }

PASS=0
FAIL=0
ok()   { echo "PASS  $*"; PASS=$((PASS + 1)); }
bad()  { echo "FAIL  $*"; FAIL=$((FAIL + 1)); }

DEADLINE_S=20
LEASE_BOUND_MS=3000
# THE LEASE judges a span between two processes' realtime readings (the
# runner's kill_utc against the master's peer_lost record), which WSL2's time
# sync steps inside a wait (measured: 0.553 and 0.656 s backward on the rider
# lanes, about 0.45 s on another); its upper bound is widened by this
# tolerance, above the largest step measured. Its lower bound, 0, is two
# seconds from the span, and a backward step only shrinks the span.
CLOCK_STEP_TOL_MS=750
END_BOUND_MS=5000
RMP_OUT="$WORKDIR/rmp.out"
RMP_ERR="$WORKDIR/rmp.err"
RESULTS="$WORKDIR/app/results.json"
APP_EXIT="$(cat "$WORKDIR/app_exit_code" 2>/dev/null)"
VICTIM="$(cat "$WORKDIR/killed_service_id" 2>/dev/null)"
KILL_UTC="$(cat "$WORKDIR/kill_utc" 2>/dev/null)"

count()   { pf_c=$(grep -acF -- "$2" "$1" 2>/dev/null); [ -n "$pf_c" ] || pf_c=0; printf '%s' "$pf_c"; }
utc_ms() {
  python3 - "$1" <<'PYEOF' 2>/dev/null
import sys, datetime
s = sys.argv[1].strip()
try:
    if s.endswith('Z'): s = s[:-1]
    dt = datetime.datetime.fromisoformat(s)
    print(int(dt.replace(tzinfo=datetime.timezone.utc).timestamp() * 1000))
except Exception:
    print("")
PYEOF
}
record_with() {   # $1 a substring -> the first rmp.err record's timestamp and native_detail
  grep -a -F -- "$1" "$RMP_ERR" 2>/dev/null | head -1 | grep -a -o -E '"timestamp":"[^"]*"|native_detail":"[^"]*' | paste - - | sed -E 's/"timestamp":"([^"]*)"\tnative_detail":"/\1 /'
}
overall() {
  python3 - "$RESULTS" "$1" <<'PYEOF' 2>/dev/null
import json, sys
try:
    print(json.load(open(sys.argv[1]))["overall"][sys.argv[2]])
except Exception:
    sys.exit(1)
PYEOF
}

echo "---- resource killed-leaf lane assertions (pf004b-killed; NB4-6's resource half) ----"
echo "      victim: service $VICTIM, SIGKILL at $KILL_UTC"

#--------------------------------------------------------------------------
# 1. The kill is placed after the victim's first cut.
#--------------------------------------------------------------------------
if [ -n "$VICTIM" ] && [ -n "$KILL_UTC" ] && [ "$(count "$WORKDIR/sub1.out" "PF_CUT_SENT: subproblem service $VICTIM round 1 ")" -ge 1 ]; then
  ok "the kill: robot A ($VICTIM) sent its round-1 cut, then was SIGKILLed at $KILL_UTC"
else
  bad "the kill: victim '$VICTIM', kill_utc '$KILL_UTC', round-1 cut $(count "$WORKDIR/sub1.out" "PF_CUT_SENT: subproblem service $VICTIM round 1 ")"
fi
kill_ms="$(utc_ms "$KILL_UTC")"

#--------------------------------------------------------------------------
# 2. THE LEASE ENDED THE WAIT: transport.peer_lost, phase=reply, unmatched,
#    within 3 s of the kill.
#--------------------------------------------------------------------------
lost="$(record_with "code\":\"transport.peer_lost")"
lost_utc="${lost%% *}"
lost_detail="${lost#* }"
echo "      --- RECORDED: $lost ---"
if printf '%s' "$lost_detail" | grep -qE "^scope=subproblem:$VICTIM; host=[^;]+; phase=reply; round=[0-9]+; block=[0-9]+; lease_s=5; transition=unmatched; timeout_seconds=$DEADLINE_S"; then
  ok "transport.peer_lost: scope=subproblem:$VICTIM, phase=reply, lease_s=5, transition=unmatched, timeout_seconds=$DEADLINE_S -- the record the price path writes, on the resource face"
else
  bad "transport.peer_lost: '$lost_detail' (expected scope=subproblem:$VICTIM; host=; phase=reply; round=; block=; lease_s=5; transition=unmatched; timeout_seconds=$DEADLINE_S)"
fi
lost_ms="$(utc_ms "$lost_utc")"
if [ -n "$kill_ms" ] && [ -n "$lost_ms" ] && [ "$lost_ms" -ge "$kill_ms" ] && [ $((lost_ms - kill_ms)) -le $((LEASE_BOUND_MS + CLOCK_STEP_TOL_MS)) ]; then   # close1 (time1 Q2)
  ok "THE LEASE: peer_lost $((lost_ms - kill_ms)) ms after the kill (bound $LEASE_BOUND_MS ms: a local kill unmatches in about 2 s; clock-step tolerance $CLOCK_STEP_TOL_MS ms)"
else
  bad "THE LEASE: peer_lost at '$lost_utc' against the kill at '$KILL_UTC' (expected within $LEASE_BOUND_MS ms, within the clock-step tolerance of $CLOCK_STEP_TOL_MS ms)"
fi
peer_line="$(grep -a -o -E "^PF_RESOURCE_PEER_LOST: subproblem service $VICTIM was lost in round [0-9]+ \(transition=unmatched; host=[^)]+\) after [0-9]+ ms\." "$RMP_OUT" 2>/dev/null | head -1)"
if [ -n "$peer_line" ]; then
  ok "master stdout: $peer_line"
else
  bad "master stdout: no PF_RESOURCE_PEER_LOST line naming service $VICTIM with transition=unmatched"
fi
if [ "$(count "$RMP_OUT" "PF_RESOURCE_TIMEOUT: subproblem service $VICTIM")" = 0 ]; then
  ok "master stdout: NO PF_RESOURCE_TIMEOUT for $VICTIM -- the deadline was never waited out"
else
  bad "master stdout: PF_RESOURCE_TIMEOUT for $VICTIM -- the wait ran to the deadline (the RED)"
fi

#--------------------------------------------------------------------------
# 3. RESOLVED AS THE TIMEOUT IS, with peer_lost as the reason: Abort.
#--------------------------------------------------------------------------
nosol="$(record_with "event=no_solution")"
nosol_detail="${nosol#* }"
echo "      --- RECORDED: $nosol ---"
if printf '%s' "$nosol_detail" | grep -qE "^event=no_solution; block=[-0-9]+; subproblem_service_id=$VICTIM; cause=reply_timeout; "; then
  ok "outcome: event=no_solution for $VICTIM with cause=reply_timeout -- the resource timeout's own cause"
else
  bad "outcome: '$nosol_detail' (expected event=no_solution ... subproblem_service_id=$VICTIM; cause=reply_timeout)"
fi
# The reason rides the outcome's detail onto the published status record and
# so into the envelope's serviceErrors entry (recordNoSolution appends it to
# a reply-timeout outcome whose detail begins peer_lost).
envelope_errors() {
  python3 - "$RESULTS" <<'PYEOF' 2>/dev/null
import json, sys
try:
    doc = json.load(open(sys.argv[1]))
except Exception:
    sys.exit(0)
for e in (doc.get("overall") or {}).get("serviceErrors") or []:
    print("code=%s scope=%s detail=%s" % (e.get("code"), e.get("scope"), e.get("detail")))
PYEOF
}
echo "      --- RECORDED: every serviceError in the envelope ---"
envelope_errors | sed 's/^/        /'
if envelope_errors | grep -qE "^code=transport.timeout scope=subproblem:$VICTIM detail=policy=abort; .*; peer_lost; transition=unmatched; host=[^;]+\$"; then
  ok "envelope: transport.timeout for subproblem:$VICTIM under policy=abort with the reason peer_lost; transition=unmatched; host=<h> -- the timeout's own entry, the reason named"
else
  bad "envelope: no transport.timeout entry for subproblem:$VICTIM carrying 'peer_lost; transition=unmatched; host='"
fi
if [ "$APP_EXIT" = "9" ]; then
  ok "app exit: 9 -- Abort, a resource child's only policy, as the timeout resolves"
else
  bad "app exit: '$APP_EXIT' (expected 9)"
fi
status="$(overall status)"
if [ -n "$status" ] && [ "$status" != "optimal" ]; then
  ok "envelope status: $status -- not optimal, nothing believed"
else
  bad "envelope status: '$status' (expected an error status, never optimal)"
fi
if [ "$(count "$RMP_OUT" "priced by substitution")" = 0 ]; then
  ok "no block was substituted (Substitute is invalid for a resource child)"
else
  bad "a resource child was substituted"
fi

#--------------------------------------------------------------------------
# 4. THE BOUND: the wait ended within 5 s of the kill, against a 20 s deadline.
#--------------------------------------------------------------------------
end_ms="$(utc_ms "${nosol%% *}")"
if [ -n "$kill_ms" ] && [ -n "$end_ms" ] && [ "$end_ms" -ge "$kill_ms" ] && [ $((end_ms - kill_ms)) -le "$END_BOUND_MS" ]; then
  ok "THE BOUND: the wait ended $((end_ms - kill_ms)) ms after the kill (bound $END_BOUND_MS ms; the deadline on this lane $DEADLINE_S s, the path's default 600 s)"
else
  bad "THE BOUND: the outcome at '${nosol%% *}' against the kill at '$KILL_UTC' (expected within $END_BOUND_MS ms)"
fi

echo "----"
if [ "$FAIL" -eq 0 ]; then
  echo "ASSERT PASS  (pf004b-killed) -- $PASS check(s)"
  exit 0
fi
echo "ASSERT FAIL  (pf004b-killed) -- $PASS passed, $FAIL failed"
exit 1
