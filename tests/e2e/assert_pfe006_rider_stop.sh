#!/usr/bin/env bash
#
# assert_pfe006_rider_stop.sh -- A STOP DURING THE RIDER WAIT.
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# Usage:
#   assert_pfe006_rider_stop.sh <workdir>
#
# WHAT THIS LANE IS FOR.
#
# What a stop does to a master waiting on a certify rider is not traceable from
# the source alone: the HALT is honoured at the next round boundary
# (pf_DecompApp.cpp), and the rider wait is not one. control_plane.md s9.2
# says what a stop at a root does elsewhere: it ends the campaign at its next
# round head, halted, exit 12. This lane sends exactly that stop -- a
# pf.problem_command.v1 with verb stop and target `root`, from the
# application's own directory against the campaign's snapshot, as the pf003m
# stop lanes send theirs -- the moment the master's rider to child A is out,
# while the stall hook (PF_PRICING_FORCE_RIDER_STALL=10058, every reply
# withheld) holds that wait open for three 5-second deadlines.
#
# WHAT THE RUN SHOWED, measured and pinned here as the product's own records:
# the stop is PUBLISHED to the root (stop has no
# acknowledgement in this runtime, so the command exits 0 on the publish) and
# then WAITS: the rider loop runs its whole budget -- three deadlines, two
# re-issues, every one withheld -- and the campaign ends by the document's own
# fail_run (solver.rider_timeout_exhausted, status error, exit 9) about 15 s
# after the rider went out; the root applies the queued cmd_HALT AFTER that
# envelope (its halt_to_idle lines follow the publish of the results and
# appear in no stop-free run), so there is no halted envelope and nothing of
# the stop reaches the leaves. The stop neither shortens nor lengthens the
# rider wait. Whether a stop should end a rider wait at once is an open
# question; this lane pins what the tree does. THE BOUND: the
# campaign's end lies inside the rider budget, never past it.
#
# Exit status: 0 PASS, 1 FAIL.

set -uo pipefail

WORKDIR="${1:-}"
[ -n "$WORKDIR" ] && [ -d "$WORKDIR" ] || { echo "assert_pfe006_rider_stop.sh: workdir missing" >&2; exit 1; }

ORACLE_DEADLINE=5
ORACLE_ATTEMPTS=3
ORACLE_REISSUES=2
ORACLE_EXIT=9
ORACLE_CODE="solver.rider_timeout_exhausted"
ORACLE_ROUND=7
ROOT_SERVICE=1038
CHILD_A=10058
CHILD_B=10048
# No clock-step tolerance here: the first-deadline check (1.) reads the
# master's own record of the stop's arrival on its steady clock.

PASS=0
FAIL=0
ok()  { echo "PASS  $*"; PASS=$((PASS + 1)); }
bad() { echo "FAIL  $*"; FAIL=$((FAIL + 1)); }

RESULTS="$WORKDIR/app/results.json"
APP_EXIT="$(cat "$WORKDIR/app_exit_code" 2>/dev/null)"
RMP_ERR="$WORKDIR/rmp.err"
RMP_OUT="$WORKDIR/rmp.out"
CMD_OUT="$WORKDIR/cmd_stop_root.out"
CMD_EXIT="$(cat "$WORKDIR/cmd_stop_root_exit_code" 2>/dev/null)"
CMD_SENT="$(cat "$WORKDIR/cmd_stop_root_sent_utc" 2>/dev/null)"
CMD_DONE="$(cat "$WORKDIR/cmd_stop_root_exit_utc" 2>/dev/null)"

# --- shared readers (the same lines in assert_pfe006_rider_update.sh) ---
count() { pf_c=$(grep -acF -- "$2" "$1" 2>/dev/null); [ -n "$pf_c" ] || pf_c=0; printf '%s' "$pf_c"; }
countre() { pf_c=$(grep -acE -- "$2" "$1" 2>/dev/null); [ -n "$pf_c" ] || pf_c=0; printf '%s' "$pf_c"; }
field_of() { printf '%s' "$1" | grep -aoE "(^|; )$2=[^;\"]*" | head -1 | sed -E "s/^(; )?$2=//"; }
rider_publish_record() {   # $1 service id -> the first rider_publish record to it
  grep -aoE 'phase=rider_publish; round=[0-9]+; block=[0-9]+; subproblem_service_id=[0-9]+; iteration=[0-9]+; outcome=sent' "$RMP_ERR" 2>/dev/null \
    | grep -aF "subproblem_service_id=$1;" | head -1
}
record_utc() {   # $1 a native_detail substring -> the UTC of the first rmp.err record carrying it
  grep -a -F -- "$1" "$RMP_ERR" 2>/dev/null | head -1 | grep -aoE '"timestamp":"[^"]*"' | head -1 | sed -E 's/"timestamp":"([^"]*)"/\1/'
}
last_record_utc() {
  grep -aoE '"timestamp":"[^"]*"' "$RMP_ERR" 2>/dev/null | tail -1 | sed -E 's/"timestamp":"([^"]*)"/\1/'
}
utc_ms() {   # $1 UTC like 2026-10-22T06:17:18.487Z -> milliseconds since the epoch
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
timeout_records() { grep -aoE 'event=rider_timeout; [^"]*' "$RMP_ERR" 2>/dev/null | grep -aF "subproblem_service_id=$1;"; }
cert_event_present() { grep -aqE "block=$1; round=$2; event=$3([^a-z_]|$)" "$RMP_ERR" 2>/dev/null; }
jsonval() {
  python3 - "$RESULTS" "$1" <<'PYEOF' 2>/dev/null
import json, sys
try:
    doc = json.load(open(sys.argv[1]))
except Exception:
    sys.exit(1)
cur = doc.get("overall")
if not isinstance(cur, dict): sys.exit(1)
for key in sys.argv[2].split('.'):
    if not isinstance(cur, dict) or key not in cur: sys.exit(1)
    cur = cur[key]
print(cur)
PYEOF
}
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
envelope_diagnostics() {
  python3 - "$RESULTS" <<'PYEOF' 2>/dev/null
import json, sys
try:
    doc = json.load(open(sys.argv[1]))
except Exception:
    sys.exit(0)
for d in (doc.get("overall") or {}).get("diagnostics") or []:
    print(d)
PYEOF
}

echo "---- pfe006-rider-stop  A STOP AT THE ROOT DURING THE RIDER WAIT (deadline 5.0, retries 2, fail_run; STALL on $CHILD_A) ----"

#--------------------------------------------------------------------------
# 0. THE HOOKS ARE THE ONES THIS LANE CLAIMS.
#--------------------------------------------------------------------------
if [ "${PF_PRICING_FORCE_RIDER_STALL:-}" = "$CHILD_A" ] && [ "${PF_PRICING_FORCE_UNPROVEN:-}" = "$CHILD_A,$CHILD_B" ]; then
  ok "hooks: PF_PRICING_FORCE_RIDER_STALL=$CHILD_A (every rider reply withheld) and PF_PRICING_FORCE_UNPROVEN=$CHILD_A,$CHILD_B"
else
  bad "hooks: STALL='${PF_PRICING_FORCE_RIDER_STALL:-<unset>}' UNPROVEN='${PF_PRICING_FORCE_UNPROVEN:-<unset>}' (expected $CHILD_A and $CHILD_A,$CHILD_B)"
fi

#--------------------------------------------------------------------------
# 1. THE RIDER WAIT IS OPEN WHEN THE STOP IS SENT.
#--------------------------------------------------------------------------
pub="$(rider_publish_record "$CHILD_A")"
pub_utc="$(record_utc "$pub")"
echo "      --- RECORDED: the rider to child A: $pub at $pub_utc; the stop sent $CMD_SENT, its command exited $CMD_DONE ---"
if printf '%s' "$pub" | grep -q "phase=rider_publish; round=$ORACLE_ROUND; "; then
  ok "the master's rider to child A went out at round $ORACLE_ROUND"
else
  bad "no rider_publish to child A at round $ORACLE_ROUND (got '$pub')"
fi
pub_ms="$(utc_ms "$pub_utc")"; sent_ms="$(utc_ms "$CMD_SENT")"
# THE ORDER ON ONE CLOCK. The master writes ONE
# solver.rider_command_arrived record when the stop ARRIVES while a rider wait
# is open, its since_rider_ms on the master's steady clock from the attempt-0
# rider_publish above; the check judges that record (exactly one for child A at
# round $ORACLE_ROUND, attempt 0, inside the first deadline, and its
# monotonic_us agreeing with the rider_publish record's to 1 ms). The hook's
# wall-clock span -- two processes' realtime readings, which WSL2's time sync
# steps -- is RECORDED, not judged.
arr_all="$(grep -a -F '"code":"solver.rider_command_arrived"' "$RMP_ERR" 2>/dev/null \
  | grep -aoE 'command=stop; child=[0-9]+; round=[0-9]+; attempt=[0-9]+; since_rider_ms=-?[0-9]+; monotonic_us=[0-9]+' \
  | grep -aF "child=$CHILD_A;")"
arr_n="$(printf '%s' "$arr_all" | grep -ac 'command=')"
arr="$(printf '%s\n' "$arr_all" | head -1)"
arr_round="$(field_of "$arr" round)"; arr_attempt="$(field_of "$arr" attempt)"
arr_since="$(field_of "$arr" since_rider_ms)"; arr_mono="$(field_of "$arr" monotonic_us)"
pub_mono="$(field_of "$(grep -a -F -- "$pub" "$RMP_ERR" 2>/dev/null | head -1 | grep -aoE 'native_detail":"[^"]*' | sed -E 's/^native_detail":"//')" monotonic_us)"
if [ -n "$pub_ms" ] && [ -n "$sent_ms" ]; then wall_send=$((sent_ms - pub_ms)); else wall_send="?"; fi
echo "      --- RECORDED: the hook's wall-clock span rider->send $wall_send ms (shown, not judged: two processes' realtime clocks, which WSL2's time sync steps) ---"
mono_ms="?"
case "$arr_mono" in ''|*[!0-9]*) ;; *) case "$pub_mono" in ''|*[!0-9]*) ;; *) mono_ms=$(( (arr_mono - pub_mono) / 1000 )) ;; esac ;; esac
if [ "$arr_n" = 1 ] && [ "$arr_round" = "$ORACLE_ROUND" ] && [ "$arr_attempt" = 0 ] \
   && [ -n "$arr_since" ] && [ "$arr_since" -ge 0 ] && [ "$arr_since" -le $((ORACLE_DEADLINE * 1000)) ] \
   && [ "$mono_ms" != "?" ] && [ $((mono_ms - arr_since)) -ge -1 ] && [ $((mono_ms - arr_since)) -le 1 ]; then
  ok "the stop ARRIVED at the master since_rider_ms=$arr_since ms after its rider to child A went out (attempt=$arr_attempt, round $arr_round; monotonic_us $arr_mono - $pub_mono = $mono_ms ms) -- inside the first deadline, while the wait was open, on the master's steady clock"
else
  bad "the stop's arrival: $arr_n solver.rider_command_arrived record(s) command=stop for child A, since_rider_ms='$arr_since' attempt='$arr_attempt' round='$arr_round', monotonic span '$mono_ms' ms (expected exactly one at round $ORACLE_ROUND, attempt=0, since_rider_ms in [0, $((ORACLE_DEADLINE * 1000))], agreeing with the two monotonic_us within 1 ms)"
fi

#--------------------------------------------------------------------------
# 2. THE STOP REACHED THE ROOT: published to node root, the command exit 0.
#--------------------------------------------------------------------------
if [ "$CMD_EXIT" = "0" ]; then
  ok "command stop root: exit 0"
else
  bad "command stop root: exit '$CMD_EXIT' (expected 0)"
fi
if grep -aqF "PF_COMMAND: published stop to node root (service $ROOT_SERVICE)" "$CMD_OUT" 2>/dev/null; then
  ok "command: PF_COMMAND published stop to node root (service $ROOT_SERVICE)"
else
  bad "command: no 'PF_COMMAND: published stop to node root (service $ROOT_SERVICE)' line"
fi
if grep -aqF "stop has no acknowledgement in this runtime" "$CMD_OUT" 2>/dev/null; then
  ok "command: 'stop has no acknowledgement in this runtime; the publish is what was confirmed' -- as control_plane.md says"
else
  bad "command: the no-acknowledgement line is missing"
fi

#--------------------------------------------------------------------------
# 3. THE RIDER WAIT RAN ITS WHOLE BUDGET: the stop did not end it.
#--------------------------------------------------------------------------
echo "      --- RECORDED: every rider_timeout record for child A ---"
timeout_records "$CHILD_A" | sed 's/^/        /'
attempts="$(timeout_records "$CHILD_A" | wc -l | tr -d ' ')"
if [ "$attempts" = "$ORACLE_ATTEMPTS" ]; then
  ok "attempts on child A: $attempts -- the full budget (the first issue plus retries 2), every one withheld; the stop ended none of them"
else
  bad "attempts on child A: $attempts (expected $ORACLE_ATTEMPTS)"
fi
resp="$(timeout_records "$CHILD_A" | while IFS= read -r r; do field_of "$r" response; done | tr '\n' ' ' | sed 's/ $//')"
if [ "$resp" = "retried retried fail_run" ]; then
  ok "response sequence: '$resp' -- the document's own fail_run, reached as on pfe006-rider-fail"
else
  bad "response sequence: '$resp' (expected 'retried retried fail_run')"
fi
reissues=$(countre "$RMP_ERR" "phase=rider_reissue; round=$ORACLE_ROUND; block=[0-9]+; subproblem_service_id=$CHILD_A; iteration=[0-9]+; outcome=sent")
if [ "$reissues" = "$ORACLE_REISSUES" ]; then
  ok "rider re-issues: $reissues -- one per expiry, as without the stop"
else
  bad "rider re-issues: $reissues (expected $ORACLE_REISSUES)"
fi

#--------------------------------------------------------------------------
# 4. THE CAMPAIGN ENDED BY THE RIDER TIMEOUT'S NAME, not the stop's.
#--------------------------------------------------------------------------
if [ "$APP_EXIT" = "$ORACLE_EXIT" ]; then
  ok "app exit: $APP_EXIT (fail_run's exit_ServiceFailure) -- the rider timeout's end, not a halted envelope (12)"
else
  bad "app exit: '$APP_EXIT' (expected $ORACLE_EXIT: the run showed fail_run's end)"
fi
status="$(jsonval status)"
if [ "$status" = "error" ]; then
  ok "envelope status: error"
else
  bad "envelope status: '$status' (expected error)"
fi
echo "      --- RECORDED: every serviceError in the envelope ---"
envelope_errors | sed 's/^/        /'
if envelope_errors | grep -qF "$ORACLE_CODE" && envelope_errors | grep -qF "subproblem:$CHILD_A"; then
  ok "envelope: $ORACLE_CODE naming subproblem:$CHILD_A -- the claim unsettled, named"
else
  bad "envelope: no $ORACLE_CODE naming subproblem:$CHILD_A"
fi
if ! envelope_diagnostics | grep -qi 'halted'; then
  ok "envelope: no 'halted' diagnostic -- the stop produced no envelope of its own"
else
  bad "envelope: a halted diagnostic is present (the stop ended the campaign): $(envelope_diagnostics | grep -i halted | head -1)"
fi
if ! grep -aqF 'event=terminal_settle' "$RMP_ERR" && ! cert_event_present "$CHILD_A" "$ORACLE_ROUND" certified_at_terminal; then
  ok "nothing settled: no terminal_settle stamp, no certified_at_terminal for child A -- silence, stopped or not, is not proof"
else
  bad "a settlement stamp or a certification for child A exists on a run whose rider never answered"
fi

#--------------------------------------------------------------------------
# 5. THE HALT IS APPLIED AFTER THE ENVELOPE, at the idle the campaign's
#    end left: the root's halt_to_idle lines follow the publish of the
#    results (a stop-free run has none), and nothing of the stop reached
#    the leaves (it is not relayed).
#--------------------------------------------------------------------------
pub_line=$(grep -a -n -F 'Published OVERALL_RESULTS' "$RMP_OUT" 2>/dev/null | head -1 | cut -d: -f1)
halt_line=$(grep -a -n -F 'HALT: the RMP solver manager has returned to idle.' "$RMP_OUT" 2>/dev/null | head -1 | cut -d: -f1)
halt_count=$(count "$RMP_OUT" "HALT: the RMP solver manager has returned to idle.")
if [ -n "$pub_line" ] && [ -n "$halt_line" ] && [ "$halt_line" -gt "$pub_line" ] && [ "$halt_count" = 1 ]; then
  ok "root: ONE halt_to_idle (rmp.out line $halt_line) AFTER the results were published (line $pub_line) -- the queued cmd_HALT applied at the idle the fail_run left"
else
  bad "root: halt_to_idle at line '$halt_line' ($halt_count line(s)) against the results publish at line '$pub_line' (expected exactly one, after it)"
fi
leaf_stops=0
for d in sub1 sub2; do
  n=$(count "$WORKDIR/$d.out" "stopped by command"); leaf_stops=$((leaf_stops + n))
done
if [ "$leaf_stops" = 0 ]; then
  ok "leaves: no 'stopped by command' line -- a stop at the root is not relayed"
else
  bad "leaves: $leaf_stops 'stopped by command' line(s) (expected 0)"
fi

#--------------------------------------------------------------------------
# 6. THE BOUND: the campaign's end inside the rider budget, never past it.
#--------------------------------------------------------------------------
# THE BOUND reads the master's monotonic record fields -- the sum
# of the attempts' elapsed_ms (the rider_timeout records gathered above, by the
# same filter and field reader) and the last record's last_reply_age_ms -- in
# the budget's window; the wall-clock span rider->fail_run is RECORDED
# only, since WSL2's time sync steps the guest's realtime clock inside a wait.
end_utc="$(record_utc "code=$ORACLE_CODE")"
end_ms="$(utc_ms "$end_utc")"
elapsed_list="$(timeout_records "$CHILD_A" | while IFS= read -r r; do field_of "$r" elapsed_ms; done | tr '\n' ' ' | sed 's/ $//')"
final_age="$(timeout_records "$CHILD_A" | tail -1 | while IFS= read -r r; do field_of "$r" last_reply_age_ms; done)"
elapsed_sum=0; elapsed_n=0; elapsed_ok=1
for e in $elapsed_list; do
  case "$e" in ''|*[!0-9]*) elapsed_ok=0 ;; *) elapsed_sum=$((elapsed_sum + e)) ;; esac
  elapsed_n=$((elapsed_n + 1))
done
case "$final_age" in ''|*[!0-9]*) elapsed_ok=0 ;; esac
if [ "$elapsed_ok" = 1 ] && [ "$elapsed_n" = "$ORACLE_ATTEMPTS" ] \
   && [ "$elapsed_sum" -ge $((ORACLE_ATTEMPTS * ORACLE_DEADLINE * 1000 - 500)) ] \
   && [ "$elapsed_sum" -le $((ORACLE_ATTEMPTS * ORACLE_DEADLINE * 1000 + 2000)) ] \
   && [ "$final_age" -ge "$elapsed_sum" ]; then
  ok "THE BOUND: the attempts' elapsed_ms sum to $elapsed_sum ms ($elapsed_list), the final last_reply_age_ms $final_age ms -- the three deadlines on the master's monotonic clock, neither cut short nor extended by the stop"
else
  bad "THE BOUND: the attempts' elapsed_ms sum to '$elapsed_sum' ms over $elapsed_n attempt(s) ('$elapsed_list'), the final last_reply_age_ms '$final_age' (expected $ORACLE_ATTEMPTS attempts summing to about $((ORACLE_ATTEMPTS * ORACLE_DEADLINE * 1000)) ms and a final age no smaller)"
fi
if [ -n "$end_ms" ] && [ -n "$pub_ms" ]; then wall_span=$((end_ms - pub_ms)); else wall_span="?"; fi
echo "      --- RECORDED: the wall-clock span rider->fail_run $wall_span ms (shown, not judged: the guest's realtime clock is stepped by WSL2's time sync) ---"

#--------------------------------------------------------------------------
# 7. NO NEW STATE.
#--------------------------------------------------------------------------
rejected=0
for stream in "$WORKDIR"/*.err; do
  [ -f "$stream" ] || continue
  n=$(count "$stream" "state.command_rejected"); rejected=$((rejected + n))
done
if [ "$rejected" = 0 ]; then
  ok "state machines: zero state.command_rejected records on any stream"
else
  bad "state machines: $rejected state.command_rejected record(s)"
fi

echo "----"
if [ "$FAIL" = 0 ]; then
  echo "ASSERT PASS  (pfe006-rider-stop) -- $PASS check(s)"
  exit 0
fi
echo "ASSERT FAIL  (pfe006-rider-stop) -- $FAIL failure(s), $PASS pass(es)"
exit 1
