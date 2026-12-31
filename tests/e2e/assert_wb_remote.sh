#!/usr/bin/env bash
#
# assert_wb_remote.sh -- assertions for the REMOTE lanes RL-1 to RL-7 (scenarios
# wb-remote-1 .. wb-remote-7).
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# Reads a workdir produced by run_workbench.sh --scenario wb-remote-N and
# asserts, by scenario, what the deployment did across two hosts:
#
#   RL-1  sub1 on the remote host: ownedCount 7, one row provider ssh attached,
#         the run optimal (the oracle read from assert_scenario.sh), its stop
#         drainedBy=term, the remote census 0 at the end;
#   RL-2  sub1, sub2, sub3 remote: three channels, the same answer, three term;
#   RL-3  the remote sub1 SIGSTOPped before the stop: the drain's term cannot
#         end a stopped process, so SIGKILL at a distance, SAID (killed=1 on
#         the launcher's record, the stop report's remote SIGKILL note);
#   RL-4  the ssh client killed under keep: the row lost then attached with
#         reattachCount 1 within 30 s, the remote pid unchanged, the run
#         optimal AFTER the re-attach, the local log byte for byte the remote;
#   RL-5  a launcher at another commit: the start refused by name before any
#         spawn, both censuses 0, the InfoRepo not started;
#   RL-6  the ssh client killed under drain: the remote service gone (eof_drain
#         on its host), the row exited with drainedBy=eof, the run without
#         sub1 ending in an error reply or a status other than optimal, the
#         stop reporting it exited;
#   RL-7  the conductor killed: the remote service survives, the local orphans
#         but sub1's ssh client ended by the lane, a new conductor's sweep
#         REPORTS the survivor and ends that client (signalled 1), the hand
#         drain ends the survivor, both censuses 0.
#
# Usage: assert_wb_remote.sh <workdir>
# Exit status: 0 all assertions passed, 1 otherwise.

set -uo pipefail

WORKDIR="${1:-}"
if [ -z "$WORKDIR" ] || [ ! -d "$WORKDIR" ]; then
  echo "usage: assert_wb_remote.sh <workdir>" >&2
  exit 2
fi

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
SCENARIO="$(sed -n -E 's/^scenario +: (wb-remote-[1-7]).*/\1/p' "$WORKDIR/summary.txt" | head -1)"
RL="${SCENARIO#wb-remote-}"

ORACLE_OBJ="$(sed -n -E 's/^[[:space:]]*pf002g\) EXPECTED_OBJ=([0-9.]+).*/\1/p' \
  "$REPO_ROOT/tests/e2e/assert_scenario.sh" | head -1)"
ORACLE_TOL="$(sed -n -E 's/^TOL=([0-9.]+).*/\1/p' \
  "$REPO_ROOT/tests/e2e/assert_scenario.sh" | head -1)"

FAILURES=0
CHECKS=0
OUT="$WORKDIR/out"

pass() { CHECKS=$((CHECKS + 1)); echo "PASS  $*"; }
bad()  { CHECKS=$((CHECKS + 1)); FAILURES=$((FAILURES + 1)); echo "FAIL  $*"; }

want_rc() {
  local label="$1" expected="$2" what="$3" actual
  actual="$(cat "$OUT/$label.rc" 2>/dev/null)"
  if [ "$actual" = "$expected" ]; then
    pass "$what (exit $expected)"
  else
    bad "$what: expected exit $expected, got '${actual:-<none>}'"
  fi
}

if [ -z "$RL" ]; then
  bad "scenario: summary.txt names no wb-remote scenario"
  echo "ASSERT FAIL  (wb-remote-?) -- $FAILURES of $CHECKS check(s) failed"
  exit 1
fi
if [ -z "$ORACLE_OBJ" ] || [ -z "$ORACLE_TOL" ]; then
  bad "oracle: could not read the pf002g row out of assert_scenario.sh"
else
  pass "oracle: read from assert_scenario.sh's pf002g row, not restated here"
fi

REPORT=$(python3 - "$OUT" "$WORKDIR" "$ORACLE_OBJ" "$ORACLE_TOL" "$RL" <<'PY'
import json, os, re, sys

out, workdir, oracle, tol, rl = sys.argv[1], sys.argv[2], float(sys.argv[3]), float(sys.argv[4]), sys.argv[5]
failures = 0

def ok(msg):
    print("PASS  " + msg)

def bad(msg):
    global failures
    failures += 1
    print("FAIL  " + msg)

def load(label):
    try:
        with open(os.path.join(out, label + ".json")) as handle:
            return json.load(handle)
    except Exception as exc:                       # noqa: BLE001 - reported, not raised
        bad("%s: its --json answer is unreadable (%s)" % (label, exc))
        return None

def readfile(name):
    try:
        with open(os.path.join(workdir, name)) as handle:
            return handle.read().strip()
    except Exception:
        return ""

def census_lines(name):
    text = readfile("out/remote_census_%s.txt" % name)
    return [l for l in text.split("\n") if l.strip()]

profile = load("profile")
remote_host = None
if profile is not None:
    conductor = profile.get("conductorHost")
    for name, host in (profile.get("hosts") or {}).items():
        if name != conductor:
            remote_host = name
    ok("profile: the lane's profile names conductor %s and remote host %s" % (conductor, remote_host))
expected_remote = ["sub1", "sub2", "sub3"] if rl == "2" else ["sub1"]

#--------------------------------------------------------------- deploy plan
plan = load("plan")
if plan is not None:
    actions = plan.get("actions") or []
    remote = [a for a in actions if a.get("provider") == "ssh"]
    if sorted(a.get("instance") for a in remote) == expected_remote and all(a.get("host") == remote_host for a in remote):
        ok("plan: %s placed on %s under provider ssh, the rest on the conductor's host" % (", ".join(expected_remote), remote_host))
    else:
        bad("plan: remote actions are %r" % [(a.get("instance"), a.get("host")) for a in remote])
    local = [a for a in actions if a.get("provider") == "local"]
    if len(local) + len(remote) == 6 and all(a.get("instance") in ("reg", "ovr", "rmp", "sub1", "sub2", "sub3") for a in local):
        ok("plan: the control plane and the other leaves are local on the conductor's host")
    else:
        bad("plan: local actions are %r" % [a.get("instance") for a in local])
    info = plan.get("infoRepo") or {}
    if info.get("host") == plan.get("conductorHost") and info.get("address"):
        ok("plan: the InfoRepo binds the conductor's address %s" % info.get("address"))
    else:
        bad("plan: infoRepo is %r" % info)
    if remote and all(a.get("args", [None])[-1] == "%s:%s" % (info.get("address"), plan.get("inforepoPort")) and a.get("args", [None])[3] == "iiop://%s:" % a.get("address") for a in remote):
        ok("plan: every remote action advertises ITS host and points at the conductor's InfoRepo")
    else:
        bad("plan: remote args are %r" % [a.get("args") for a in remote][:1])
    if rl == "5":
        if remote and all((a.get("launcher") or "").endswith("/wb-remote-5/wrong_launch.sh") for a in remote):
            ok("plan: RL-5's launcher is the wrong one the lane wrote on the remote host")
        else:
            bad("plan: RL-5's launcher is %r" % [a.get("launcher") for a in remote])
    if rl == "6":
        if plan.get("onChannelLoss") == "drain":
            ok("plan: RL-6's loss policy is drain")
        else:
            bad("plan: onChannelLoss is %r" % plan.get("onChannelLoss"))
    elif plan.get("onChannelLoss") == "keep":
        ok("plan: the loss policy is keep")
    else:
        bad("plan: onChannelLoss is %r" % plan.get("onChannelLoss"))

if readfile("census_before.txt") == "0" and readfile("census_after_plan.txt") == "0":
    ok("plan: resolving a plan started NOTHING here (census 0 before and after)")
else:
    bad("plan: the local census moved across deploy plan: %r -> %r" % (readfile("census_before.txt"), readfile("census_after_plan.txt")))
if len(census_lines("before")) == 0:
    ok("plan: the remote census was EMPTY before the deployment")
else:
    bad("plan: the remote host already ran %r" % census_lines("before"))

#------------------------------------------------------------ RL-5: refused
if rl == "5":
    started = load("start")
    message = (started or {}).get("message") or ""
    if readfile("out/start.rc") == "1" and ("runs commit deadbeef; this conductor is" in message) and ("host %s" % remote_host) in message:
        ok("RL-5: deploy start was REFUSED by name (exit 1, %s): %s" % ((started or {}).get("code"), message[:160]))
    else:
        bad("RL-5: start exit %r, reply %r" % (readfile("out/start.rc"), json.dumps(started)[:300]))
    owned_in_reply = [p for p in ((started or {}).get("processes") or []) if p.get("owned")]
    if started is not None and not owned_in_reply and (started.get("ownedCount") in (0, None)):
        ok("RL-5: nothing was spawned -- the reply's table holds no owned process")
    else:
        bad("RL-5: the reply shows %r" % [(p.get("instance"), p.get("pid")) for p in owned_in_reply])
    if readfile("census_after_start.txt") == "0":
        ok("RL-5: the local census is 0 after the refusal")
    else:
        bad("RL-5: the local census after the refusal is %r" % readfile("census_after_start.txt"))
    if len(census_lines("after_refusal")) == 0:
        ok("RL-5: the remote census is 0 after the refusal")
    else:
        bad("RL-5: the remote host runs %r" % census_lines("after_refusal"))
    if readfile("out/rl5_inforepo.txt") == "inforepo_listening=0":
        ok("RL-5: the InfoRepo was NOT started (the check comes before any spawn)")
    else:
        bad("RL-5: %r" % readfile("out/rl5_inforepo.txt"))
    status = load("status_after_refusal")
    if status is not None and status.get("deployed") is False and not [p for p in status.get("processes", []) if p.get("owned")]:
        ok("RL-5: deploy status after the refusal: deployed false, no owned process")
    else:
        bad("RL-5: deploy status after the refusal is %r" % json.dumps(status)[:300])
    print("__FAILURES__=%d" % failures)
    sys.exit(0)

#-------------------------------------------------------------- deploy start
started = load("start")
sub1 = None
if started is not None:
    processes = started.get("processes") or []
    owned = [p for p in processes if p.get("owned")]
    if started.get("ownedCount") == 7:
        ok("start: SEVEN processes are owned")
    else:
        bad("start: ownedCount is %r" % started.get("ownedCount"))
    remote_rows = [p for p in owned if p.get("provider") == "ssh"]
    if sorted(p.get("instance") for p in remote_rows) == expected_remote and all(p.get("host") == remote_host for p in remote_rows):
        ok("start: %d row(s) host=%s provider=ssh" % (len(remote_rows), remote_host))
    else:
        bad("start: remote rows are %r" % [(p.get("instance"), p.get("host"), p.get("provider")) for p in remote_rows])
    if remote_rows and all(p.get("channelState") == "attached" and p.get("reattachCount") == 0 and p.get("channelPid") and p.get("remotePid") for p in remote_rows):
        ok("start: every remote row is attached (reattachCount 0) with a channel pid and a remote pid")
    else:
        bad("start: remote rows are %r" % [(p.get("channelState"), p.get("channelPid"), p.get("remotePid")) for p in remote_rows])
    not_ready = [p.get("instance") for p in owned if p.get("status") != "ready"]
    if not not_ready:
        ok("start: every owned process reached READY on its own deadline")
    else:
        bad("start: these never reached ready: %r" % not_ready)
    for p in remote_rows:
        if p.get("instance") == "sub1":
            sub1 = p
after_start = readfile("census_after_start.txt")
if after_start == str(6 - len(expected_remote)):
    ok("start: %s local service processes are live here" % after_start)
else:
    bad("start: the local census after deploy start is %r" % after_start)
remote_after = census_lines("after_start")
if len(remote_after) == 2 * len(expected_remote) and sum(1 for l in remote_after if "pf_Launch" in l) == len(expected_remote):
    ok("start: the remote census shows %d pf_Launch and %d service(s)" % (len(expected_remote), len(expected_remote)))
else:
    bad("start: the remote census is %r" % remote_after)

#------------------------------------------------------------- the channel
if rl in ("4", "6"):
    poll = readfile("out/channel_poll.txt").split("\n")
    states = [re.search(r"ms (\S+)", l).group(1) if re.search(r"ms (\S+)", l) else "" for l in poll]
    if "lost" in states or any(s.startswith("reattaching") for s in states):
        ok("channel: the row was seen `lost`/`reattaching` after the client's SIGKILL (%d polls)" % len(poll))
    else:
        bad("channel: the poll never saw lost: %r" % states)
    after = load("status_after_channel")
    row = None
    if after is not None:
        rows = [p for p in after.get("processes", []) if p.get("instance") == "sub1"]
        row = rows[0] if rows else None
    if rl == "4":
        last_ms = int(re.match(r"\+(\d+) ms", poll[-1]).group(1)) if poll and re.match(r"\+(\d+) ms", poll[-1]) else 999999
        if row and row.get("channelState") == "attached" and row.get("reattachCount") == 1:
            ok("RL-4: the row is attached again with reattachCount 1")
        else:
            bad("RL-4: the row is %r" % (row and {k: row.get(k) for k in ("channelState", "reattachCount", "channelPid", "remotePid")}))
        if last_ms <= 30000:
            ok("RL-4: re-attached within 30 s (%d ms)" % last_ms)
        else:
            bad("RL-4: the poll ended at %d ms" % last_ms)
        if row and sub1 and row.get("remotePid") == sub1.get("remotePid") and row.get("channelPid") != sub1.get("channelPid"):
            ok("RL-4: the remote service never restarted (remotePid %s unchanged); the channel is a new client" % row.get("remotePid"))
        else:
            bad("RL-4: pids before/after %r / %r" % (sub1 and (sub1.get("channelPid"), sub1.get("remotePid")), row and (row.get("channelPid"), row.get("remotePid"))))
        if readfile("out/rl4_cmp.txt").startswith("logs_equal=1"):
            ok("RL-4: right after the re-attach the local sub1.log was BYTE FOR BYTE the remote sub1.pfl.log (%s)" % readfile("out/rl4_cmp.txt"))
        else:
            bad("RL-4: right after the re-attach: %r" % readfile("out/rl4_cmp.txt"))
        end = [l for l in readfile("out/remote_streams.txt").split("\n") if l.startswith("sub1 ")]
        if end and "logs_equal=1" in end[0]:
            ok("RL-4: at the END (after the run and the stop) the local sub1.log is BYTE FOR BYTE the remote sub1.pfl.log (%s)" % end[0])
        else:
            bad("RL-4: at the end: %r" % end)
    else:
        if row and row.get("status") == "exited" and row.get("drainedBy") == "eof":
            ok("RL-6: the row is exited with drainedBy=eof")
        else:
            bad("RL-6: the row is %r" % (row and {k: row.get(k) for k in ("status", "channelState", "drainedBy", "exitCode")}))
        rlog = readfile("out/remote/sub1.pfl.launch.log")
        m = re.search(r"eof_drain pid=(\d+) code=(\d+) after_ms=(\d+)", rlog)
        if m:
            ok("RL-6: the remote launch log carries `eof_drain pid=%s code=%s after_ms=%s`" % m.groups())
        else:
            bad("RL-6: no eof_drain in the remote launch log: %r" % rlog[-300:])
        if "alive? no" in readfile("summary.txt"):
            ok("RL-6: the remote service is GONE after the loss (no orphan under drain)")
        else:
            bad("RL-6: the remote service's fate: %r" % [l for l in readfile("summary.txt").split("\n") if "alive?" in l])

#----------------------------------------------------------------------- run
if rl in ("1", "2", "3", "4"):
    submitted = load("run")
    if submitted is not None:
        if submitted.get("exitCode") == 0 and submitted.get("status") == "optimal":
            ok("run: the submission exited 0, optimal")
        else:
            bad("run: exit %r status %r" % (submitted.get("exitCode"), submitted.get("status")))
        value = submitted.get("objective")
        if isinstance(value, (int, float)) and abs(float(value) - oracle) <= tol:
            ok("run: objective %.6g with %d leaf(s) on %s (oracle %.6g +/-%.3f)" % (float(value), len(expected_remote), remote_host, oracle, tol))
        else:
            bad("run: objective %r, expected %.6g +/-%.3f" % (value, oracle, tol))
elif rl == "6":
    submitted = load("run")
    if submitted is not None:
        if "message" in submitted and "status" not in submitted:
            ok("RL-6: the run without sub1 ended with an error reply (exit %s): %s -- %s" % (readfile("out/run.rc"), submitted.get("code"), (submitted.get("message") or "")[:120]))
        elif submitted.get("status") and submitted.get("status") != "optimal":
            ok("RL-6: the run without sub1 ended: status %r, exitCode %r, timedOut %r (pf exit %s)" % (submitted.get("status"), submitted.get("exitCode"), submitted.get("timedOut"), readfile("out/run.rc")))
        else:
            bad("RL-6: the run reported %r" % {k: submitted.get(k) for k in ("status", "exitCode", "objective", "timedOut")})

#------------------------------------------------------------------ RL-3
if rl == "3":
    if "stopped" in readfile("out/rl3_sigstop.txt"):
        ok("RL-3: SIGSTOP was sent to the remote sub1 the status row named: %s" % readfile("out/rl3_sigstop.txt").replace("\n", " "))
    else:
        bad("RL-3: %r" % readfile("out/rl3_sigstop.txt"))

#---------------------------------------------------------------- deploy stop
stopped = load("stop")
if rl != "7" and stopped is not None:
    drained = stopped.get("drained") or []
    remote_entries = [e for e in drained if e.get("provider") == "ssh"]
    if len(drained) == 7:
        ok("stop: all seven owned processes are reported")
    else:
        bad("stop: %d process(es) reported drained, expected 7" % len(drained))
    if rl in ("1", "2", "4"):
        if sorted(e.get("instance") for e in remote_entries) == expected_remote and all(e.get("drainedBy") == "term" and e.get("remoteExitCode") == 0 for e in remote_entries):
            ok("stop: %s drainedBy=term, remote exit 0" % ", ".join(expected_remote))
        else:
            bad("stop: remote entries are %r" % [(e.get("instance"), e.get("drainedBy"), e.get("remoteExitCode"), e.get("note")) for e in remote_entries])
    if rl == "3":
        e = remote_entries[0] if remote_entries else {}
        if e.get("drainedBy") == "term" and "SIGKILL was required at drain (remote)" in (e.get("note") or ""):
            ok("RL-3: the stop report says `SIGKILL was required at drain (remote)`, drainedBy=term, remote exit %r (128+9 as pf_Child reads a signal death)" % e.get("remoteExitCode"))
        else:
            bad("RL-3: the remote entry is %r" % {k: e.get(k) for k in ("drainedBy", "note", "remoteExitCode", "exitCode")})
        rlog = readfile("out/remote/sub1.pfl.launch.log")
        m = re.search(r"exited code=(\d+) signal=9 killed=1 drainedBy=term", rlog)
        if m:
            ok("RL-3: the remote launch log says `exited code=%s signal=9 killed=1 drainedBy=term`" % m.group(1))
        else:
            bad("RL-3: the remote launch log: %r" % rlog[-200:])
    if rl == "6":
        e = remote_entries[0] if remote_entries else {}
        if e.get("drainedBy") == "eof":
            ok("RL-6: the stop reports sub1 exited with drainedBy=eof")
        else:
            bad("RL-6: the remote entry is %r" % {k: e.get(k) for k in ("drainedBy", "exitCode", "remoteExitCode")})
    if not (stopped.get("notSignalled") or []):
        ok("stop: nothing under notSignalled")
    else:
        bad("stop: notSignalled is %r" % stopped.get("notSignalled"))

#------------------------------------------------------------------ RL-7
if rl == "7":
    surv = readfile("out/rl7_survivor.txt").split("\n")
    if surv and "alive 5 s after the conductor's death? yes" in surv[0]:
        ok("RL-7: the remote service survived its conductor's death (keep)")
    else:
        bad("RL-7: %r" % surv)
    ended = [l for l in readfile("out/rl7_local_end.txt").split("\n") if l.strip()]
    # Six ended by the lane, the channel LEFT to the sweep.
    left = [l for l in ended if "left to the new conductor's sweep" in l]
    if len(ended) == 7 and len(left) == 1 and all(("gone after TERM" in l) or ("SIGKILL after 10 s" in l) or ("already gone" in l) or ("left to the new conductor's sweep" in l) for l in ended):
        ok("RL-7: six local pids (InfoRepo, five services) ended by the lane, sub1's ssh client left to the sweep: %s" % "; ".join(ended))
    else:
        bad("RL-7: the local orphans' record is %r" % ended)
    new = load("status_new_conductor")
    sweep = (new or {}).get("staleSweepAtStartup") or {}
    survivors = sweep.get("remoteSurvivors") or []
    channels_ended = sweep.get("channelsEnded") or []
    if len(survivors) == 1 and survivors[0].get("instance") == "sub1" and survivors[0].get("host") == remote_host and sweep.get("signalled") == 1:
        ok("RL-7: the new conductor's sweep REPORTS the survivor (host %s, remotePid %s, %s), signalled 1 (the channel)" % (survivors[0].get("host"), survivors[0].get("remotePid"), survivors[0].get("remoteRunDir")))
    else:
        bad("RL-7: the sweep is %r" % json.dumps(sweep)[:400])
    # THE ONE SIGNAL -- the dead conductor's own ssh
    # client, ended after the identity check and named.
    channel_line = next((l for l in surv if "the orphaned channel" in l and "after the new conductor's sweep?" in l), "")
    if len(channels_ended) == 1 and channels_ended[0].get("instance") == "sub1" and channels_ended[0].get("signal") in ("SIGTERM", "SIGKILL") and channel_line.endswith("no"):
        ok("RL-7: channelsEnded names sub1's ssh client (pid %s, %s) and it is gone after the sweep" % (channels_ended[0].get("pid"), channels_ended[0].get("signal")))
    else:
        bad("RL-7: channelsEnded is %r; the channel line: %r" % (channels_ended, channel_line))
    drain = readfile("out/rl7_drain.txt")
    if drain.startswith("exited code="):
        ok("RL-7: the hand drain (`pf_Launch --drain` over ssh) answered `%s`" % drain.split("\n")[0])
    else:
        bad("RL-7: the hand drain answered %r" % drain[:200])
    if len(surv) > 1 and "alive after the hand drain? no" in surv[-1]:
        ok("RL-7: the remote service is gone after the hand drain")
    else:
        bad("RL-7: %r" % surv)

#----------------------------------------------------------------- the end
alive = readfile("owned_alive_after_stop.txt")
# the check's file missing (or not a file) says nothing about the owned processes: it is not "none alive"
if not os.path.isfile(os.path.join(workdir, "owned_alive_after_stop.txt")):
    bad("end: the audit of the owned processes (owned_alive_after_stop.txt) is missing: nothing says they are gone")
elif alive == "":
    ok("end: ZERO owned processes remain here, audited against the recorded pid set")
else:
    bad("end: these owned processes are still alive: %r" % alive.replace("\n", "; "))
if readfile("census_after_stop.txt") == "0":
    ok("end: the local census is back to zero")
else:
    bad("end: the local census is %r" % readfile("census_after_stop.txt"))
if len(census_lines("after_stop")) == 0:
    ok("end: the remote census is ZERO")
else:
    bad("end: the remote host still runs %r" % census_lines("after_stop"))
if readfile("inforepo_after_stop.txt") == "inforepo_listening=0":
    ok("end: the InfoRepo is gone")
else:
    bad("end: something still listens on the InfoRepo port")

print("__FAILURES__=%d" % failures)
PY
)

echo "$REPORT" | grep -v '^__FAILURES__='
PY_FAILURES="$(printf '%s\n' "$REPORT" | sed -n -E 's/^__FAILURES__=([0-9]+)$/\1/p')"
PY_CHECKS="$(printf '%s\n' "$REPORT" | grep -c -E '^(PASS|FAIL)  ')"
CHECKS=$((CHECKS + PY_CHECKS))
FAILURES=$((FAILURES + ${PY_FAILURES:-1}))

want_rc ping   0 "cli: ping"
want_rc import 0 "cli: spec import"
want_rc plan   0 "cli: deploy plan --profile"
if [ "$RL" = 5 ]; then
  want_rc start 1 "cli: deploy start --profile (refused)"
else
  want_rc start 0 "cli: deploy start --profile"
  want_rc status_after_start 0 "cli: deploy status"
fi
case "$RL" in
  1|2|3|4) want_rc run 0 "cli: run --wait" ;;
esac
if [ "$RL" != 7 ] && [ "$RL" != 5 ]; then
  want_rc stop 0 "cli: deploy stop"
fi
want_rc conductor_stop 0 "cli: conductor stop"

if grep -qx 'socket_present=0' "$OUT/conductor_residue.txt" 2>/dev/null; then
  pass "conductor stop: no socket left behind"
else
  bad "conductor stop: a socket was left behind"
fi

if [ "$FAILURES" != 0 ]; then
  echo "ASSERT FAIL  ($SCENARIO) -- $FAILURES of $CHECKS check(s) failed"
  exit 1
fi

echo "ASSERT PASS  ($SCENARIO) -- $CHECKS check(s)"
exit 0
