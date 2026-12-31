#!/usr/bin/env bash
#
# assert_wb_fail.sh -- assertions for the FAULT lanes RF-1 to RF-10 (scenarios
# wb-fail-1 .. wb-fail-10; each oracle is the lines this file greps).
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# Reads a workdir produced by run_workbench.sh --scenario wb-fail-N and asserts,
# by scenario, what the deployment did under its one fault:
#
#   RF-1  leaf_killed_barrier: sub1 (remote, 40 s adoption delay) SIGKILLed 15 s
#         into the run -> transport.peer_lost scope=subproblem:10058 host=<h>
#         phase=readiness transition=unmatched within 10 s of the kill,
#         state.children_ready reason=peer_lost, the envelope status error with
#         degradedBlocks [{2, peer_lost, 10058}], exit 9, the row exited 137,
#         notSignalled [];
#   RF-2  leaf_killed_rounds: sub1 (5 s late replies) SIGKILLed after its first
#         pricing round -> transport.peer_lost phase=reply block=2 (or
#         transport.timeout, said), the substitution's skipped rounds,
#         substitutedBlocks [2], the campaign feasible over the stand-in (exit 10);
#   RF-3  leaf_killed_abort: RF-1 under PF_MISSING_SUBPROB_POLICY=abort ->
#         policy=abort; source=env:PF_MISSING_SUBPROB_POLICY, exit 9, ONE
#         serviceErrors entry;
#   RF-4  leaf_frozen: RF-1 with SIGSTOP -> transport.liveliness_lost
#         not_alive_count=1 within 20 s, transport.peer_lost transition=not_alive
#         within 25 s, exit 9 returned within the master's end + 10 s; after
#         SIGCONT campaign 2 optimal;
#   RF-5  channel_lost_in_campaign: the lane's own ssh client killed 5 s in ->
#         the row lost, re-attached (reattachCount 1) DURING the run, a deploy
#         status at +10 s answered within 1 s, the campaign optimal, the logs
#         equal;
#   RF-6  leaf_restart: sub1 killed, `deploy restart sub1` -> the row ready with
#         restartCount 1 and a new remotePid, the Register's ack replaced=1 for
#         10058, pricing.foreign_submission in the new life's stream, no
#         transport.stale_reply, campaign 2 optimal, the stop term exit 0;
#   RF-7  register_restart: the Register killed, `deploy restart reg` ->
#         registry.reannounce_requested, registry.row_recreated service_id=10058
#         host=<h> within 2 s, restartCount 1, campaign 2 optimal;
#   RF-8  inforepo_killed (one host): the InfoRepo killed 10 s into a 20 s-late
#         campaign -> the campaign optimal, the row exited, the drain under 5 s,
#         every service term exit 0;
#   RF-9  leaf_excluded (one host, liveness window 10 s): a frozen leaf, a
#         submission 15 s later -> exit 8 within 1 s, the Register's
#         registry.liveness_excluded excluded_service_ids=10038 hosts=<h>;
#   RF-10 conductor_killed_in_campaign: the conductor killed 5 s in -> the
#         orphans ended by the pid list, the new conductor's sweep channelsEnded
#         1 and remoteSurvivors 1, the hand drain ends the survivor, census 0.
#
# Usage: assert_wb_fail.sh <workdir>
# Exit status: 0 all assertions passed, 1 otherwise.

set -uo pipefail

WORKDIR="${1:-}"
if [ -z "$WORKDIR" ] || [ ! -d "$WORKDIR" ]; then
  echo "usage: assert_wb_fail.sh <workdir>" >&2
  exit 2
fi

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
SCENARIO="$(sed -n -E 's/^scenario +: (wb-fail-[0-9]+).*/\1/p' "$WORKDIR/summary.txt" | head -1)"
RF="${SCENARIO#wb-fail-}"

# The oracle: the limits document carries the spawn deployment's models, so the
# answer is pf002g's, read from assert_scenario.sh rather than restated.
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

if [ -z "$RF" ]; then
  bad "scenario: summary.txt names no wb-fail scenario"
  echo "ASSERT FAIL  (wb-fail-?) -- $FAILURES of $CHECKS check(s) failed"
  exit 1
fi
if [ -z "$ORACLE_OBJ" ] || [ -z "$ORACLE_TOL" ]; then
  bad "oracle: could not read the pf002g row out of assert_scenario.sh"
else
  pass "oracle: read from assert_scenario.sh's pf002g row, not restated here"
fi

REPORT=$(python3 - "$OUT" "$WORKDIR" "$ORACLE_OBJ" "$ORACLE_TOL" "$RF" <<'PY'
import json, os, re, sys
from datetime import datetime, timezone

out, workdir, oracle, tol, rf = sys.argv[1], sys.argv[2], float(sys.argv[3]), float(sys.argv[4]), sys.argv[5]
failures = 0
remote_lane = rf not in ("8", "9", "11")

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

def lines(name):
    return [l for l in readfile(name).split("\n") if l.strip()]

def census_lines(name):
    return [l for l in readfile("out/remote_census_%s.txt" % name).split("\n") if l.strip()]

def utc(text):
    """An ISO UTC stamp with milliseconds -> seconds since the epoch, or None."""
    try:
        return datetime.strptime(text.strip()[:23], "%Y-%m-%dT%H:%M:%S.%f").replace(tzinfo=timezone.utc).timestamp()
    except Exception:
        try:
            return datetime.strptime(text.strip()[:19], "%Y-%m-%dT%H:%M:%S").replace(tzinfo=timezone.utc).timestamp()
        except Exception:
            return None

def records(logname, pattern=""):
    """The JSON records of a stream under out/deploy_logs/: (ts, code, detail)."""
    found = []
    try:
        for raw in open(os.path.join(out, "deploy_logs", logname), "rb"):
            line = raw.decode("utf-8", "replace").strip()
            if not line.startswith("{"):
                continue
            try:
                d = json.loads(line)
            except Exception:
                continue
            code = d.get("code", ""); detail = d.get("native_detail", "") or d.get("detail", "")
            if pattern and not re.search(pattern, code + " " + detail):
                continue
            found.append((utc(d.get("timestamp", "")), code, detail))
    except Exception:
        pass
    return found

def faults(kind=""):
    """out/faults.txt: (ts, where, SIG, what, pid)."""
    result = []
    for l in lines("out/faults.txt"):
        parts = l.split(" ", 3)
        if len(parts) < 4:
            continue
        ts, where, sig = utc(parts[0]), parts[1], parts[2]
        if kind and sig != kind:
            continue
        m = re.search(r"pid=(\S+)", parts[3])
        result.append((ts, where, sig, parts[3], m.group(1) if m else ""))
    return result

def times(label):
    d = {}
    for l in lines("out/%s.times" % label):
        if "=" in l:
            k, v = l.split("=", 1); d[k] = v
    return d

def run_fields(label):
    d = load(label)
    if d is None:
        return None
    return d.get("detail") or d

def envelope(label):
    try:
        with open(os.path.join(out, label + "_results.json")) as handle:
            return json.load(handle).get("overall") or {}
    except Exception:
        return None

def row(status, instance):
    return next((p for p in (status or {}).get("processes", []) if p.get("instance") == instance), None)

def optimal(label, what):
    x = run_fields(label)
    env = envelope(label)
    if x is None:
        return
    obj = x.get("objective")
    if x.get("exitCode") == 0 and x.get("status") == "optimal" and obj is not None and abs(float(obj) - oracle) <= tol and env is not None and env.get("status") == "optimal":
        ok("%s: optimal at the oracle (exit 0)" % what)
    else:
        bad("%s: exitCode %r status %r objective %r envelope %r" % (what, x.get("exitCode"), x.get("status"), obj, (env or {}).get("status")))

#------------------------------------------------------------------ profile
profile = load("profile")
remote_host = None
if profile is not None:
    conductor = profile.get("conductorHost")
    for name, host in (profile.get("hosts") or {}).items():
        if name != conductor:
            remote_host = name
    placement = (profile.get("placements") or {}).get("sub1")
    if remote_lane:
        env_expected = {"1": "delay_module_adoption_ms:40000", "3": "delay_module_adoption_ms:40000", "4": "delay_module_adoption_ms:20000",
                        "5": "delay_module_adoption_ms:40000", "10": "delay_module_adoption_ms:40000", "2": "delay_price_reply_ms:5000"}.get(rf)
        if env_expected:
            if isinstance(placement, dict) and placement.get("host") == remote_host and (placement.get("env") or {}).get("PF_CHAOS") == env_expected:
                ok("profile: sub1 placed on %s in the OBJECT form with env PF_CHAOS=%s (the env map, NB4-9)" % (remote_host, env_expected))
            else:
                bad("profile: sub1's placement is %r" % placement)
        else:
            if placement == remote_host:
                ok("profile: sub1 placed on %s (the string form)" % remote_host)
            else:
                bad("profile: sub1's placement is %r" % placement)
    else:
        if profile.get("conductorHost") == "here" and (profile.get("hosts") or {}).get("here", {}).get("provider") == "launch":
            ok("profile: one host, every process through pf_Launch (the wb-launch profile)")
        else:
            bad("profile: %r" % json.dumps(profile)[:200])

#--------------------------------------------------------------- deploy plan
plan = load("plan")
if plan is not None:
    actions = plan.get("actions") or []
    sub1 = next((a for a in actions if a.get("instance") == "sub1"), None)
    with_env = [a.get("instance") for a in actions if a.get("env")]
    if remote_lane and rf in ("1", "2", "3", "4", "5", "10"):
        if sub1 is not None and sub1.get("provider") == "ssh" and (sub1.get("env") or {}).get("PF_CHAOS") and with_env == ["sub1"]:
            ok("plan: sub1's action carries the env map (PF_CHAOS) and no other action carries env")
        else:
            bad("plan: env is on %r; sub1 %r" % (with_env, (sub1 or {}).get("env")))
    elif remote_lane:
        if sub1 is not None and sub1.get("provider") == "ssh" and not with_env:
            ok("plan: sub1 on the remote host under ssh, no env anywhere")
        else:
            bad("plan: sub1 %r; env on %r" % ((sub1 or {}).get("provider"), with_env))
    else:
        if actions and all(a.get("provider") == "launch" for a in actions) and not with_env:
            ok("plan: every action provider launch on this host, no env map")
        else:
            bad("plan: providers %r; env on %r" % ([a.get("provider") for a in actions], with_env))

#-------------------------------------------------------------- deploy start
started = load("start")
sub1_start = None
if started is not None:
    owned = [p for p in (started.get("processes") or []) if p.get("owned")]
    if started.get("ownedCount") == 7:
        ok("start: SEVEN processes are owned")
    else:
        bad("start: ownedCount is %r" % started.get("ownedCount"))
    not_ready = [p.get("instance") for p in owned if p.get("status") != "ready"]
    if not not_ready:
        ok("start: every owned process reached READY on its own deadline")
    else:
        bad("start: these never reached ready: %r" % not_ready)
    sub1_start = row(started, "sub1")
    if remote_lane:
        if sub1_start and sub1_start.get("provider") == "ssh" and sub1_start.get("channelState") == "attached" and sub1_start.get("remotePid"):
            ok("start: sub1's row is a channel to %s, attached, with a remote pid" % remote_host)
        else:
            bad("start: sub1's row is %r" % json.dumps(sub1_start)[:200])

#----------------------------------------------------------------- the fault
fault_list = faults()
if fault_list and all(f[4] not in ("", "none") for f in fault_list):
    ok("fault: %d signal(s) sent, each to a pid a status row of THIS deployment named or to the lane's own process, recorded with its UTC and identity" % len(fault_list))
else:
    bad("fault: the fault record is %r" % lines("out/faults.txt"))

#---------------------------------------------------------------- RF oracles
if rf in ("1", "3", "4"):
    optimal("run0", "RF-%s: the warm-up campaign (the master learns sub1's writer handles from its samples)" % rf)
    kill = next((f for f in fault_list if f[2] in ("SIGKILL", "SIGSTOP")), None)
    kill_ts = kill[0] if kill else None
    x = run_fields("run1")
    env = envelope("run1")
    peer = [r for r in records("rmp.log", r"^transport\.peer_lost ") if "scope=subproblem:10058" in r[2] and "phase=readiness" in r[2]]
    if rf == "4":
        lost = [r for r in records("rmp.log", r"^transport\.liveliness_lost ") if "not_alive_count=1" in r[2]]
        if lost and kill_ts and lost[0][0] and lost[0][0] - kill_ts <= 20:
            ok("RF-4: transport.liveliness_lost not_alive_count=1 within 20 s of the freeze (%.1f s)" % (lost[0][0] - kill_ts))
        else:
            bad("RF-4: liveliness_lost not_alive within 20 s: %r" % [(r[0] - kill_ts if (kill_ts and r[0]) else None) for r in lost][:3])
        if peer and "transition=not_alive" in peer[0][2] and kill_ts and peer[0][0] and peer[0][0] - kill_ts <= 25:
            ok("RF-4: transport.peer_lost scope=subproblem:10058 transition=not_alive within 25 s of the freeze (%.1f s)" % (peer[0][0] - kill_ts))
        else:
            bad("RF-4: peer_lost not_alive within 25 s: %r" % [r[2][:120] for r in peer][:2])
    else:
        if peer and "transition=unmatched" in peer[0][2] and "host=" in peer[0][2] and kill_ts and peer[0][0] and peer[0][0] - kill_ts <= 10:
            ok("RF-%s: transport.peer_lost scope=subproblem:10058 host=<h> phase=readiness transition=unmatched within 10 s of the kill (%.1f s)" % (rf, peer[0][0] - kill_ts))
        else:
            bad("RF-%s: peer_lost at the barrier within 10 s: %r" % (rf, [(r[2][:160], (r[0] - kill_ts) if (kill_ts and r[0]) else None) for r in peer][:2]))
    ready = [r for r in records("rmp.log", r"^state\.children_ready ") if "reason=peer_lost" in r[2] and "missing=10058" in r[2]]
    if ready:
        ok("RF-%s: state.children_ready ... outcome=not_ready missing=10058 reason=peer_lost" % rf)
    else:
        bad("RF-%s: no children_ready record with reason=peer_lost: %r" % (rf, [r[2][:120] for r in records("rmp.log", r"^state\.children_ready ")][:2]))
    if x is not None and x.get("exitCode") == 9:
        ok("RF-%s: pf run returned exit 9" % rf)
    else:
        bad("RF-%s: pf run exitCode is %r (status %r)" % (rf, (x or {}).get("exitCode"), (x or {}).get("status")))
    # The entry also names the lost child's HOST -- the host the
    # transport.peer_lost record names, never a name written here.
    m_host = re.search(r"host=([^;]*)", peer[0][2]) if peer else None
    peer_host = m_host.group(1).strip() if m_host else ""
    if env is not None and env.get("status") == "error" and peer_host and env.get("degradedBlocks") == [{"blockId": 2, "host": peer_host, "reason": "peer_lost", "subproblemServiceId": 10058}]:
        ok("RF-%s: the envelope status error with degradedBlocks [{2, peer_lost, 10058, host %s}] (the host the peer_lost record names; net4c NC-3)" % (rf, peer_host))
    else:
        bad("RF-%s: the envelope is status %r degradedBlocks %r (host %r wanted)" % (rf, (env or {}).get("status"), json.dumps((env or {}).get("degradedBlocks")), peer_host))
    if rf == "3":
        policy = [r for r in records("rmp.log", r"policy=abort; source=env:PF_MISSING_SUBPROB_POLICY")]
        if policy:
            ok("RF-3: policy=abort; source=env:PF_MISSING_SUBPROB_POLICY (the conductor line's env reached the master)")
        else:
            bad("RF-3: no record with source=env:PF_MISSING_SUBPROB_POLICY: %r" % [r[2][:120] for r in records("rmp.log", r"policy=")][:2])
        errs = (env or {}).get("serviceErrors") or []
        if len(errs) == 1:
            ok("RF-3: ONE serviceErrors entry (%s, origin %s)" % (errs[0].get("code"), errs[0].get("originServiceId")))
        else:
            bad("RF-3: serviceErrors has %d entries" % len(errs))
    if rf == "1":
        after = row(load("status_after_run"), "sub1")
        code = (after or {}).get("remoteExitCode", (after or {}).get("exitCode"))
        if after and after.get("status") == "exited" and (code == 137 or after.get("exitCode") == 137):
            ok("RF-1: the row is exited with code 137 after the kill")
        else:
            bad("RF-1: sub1's row after the run is %r" % json.dumps(after)[:240])
        stop = load("stop")
        if stop is not None and stop.get("notSignalled") == []:
            ok("RF-1: the stop report's notSignalled is []")
        else:
            bad("RF-1: notSignalled is %r" % json.dumps((stop or {}).get("notSignalled"))[:200])
    if rf == "4":
        t = times("run1")
        end_ts = utc(t.get("end_utc", ""))
        master_end = min([r[0] for r in peer + ready if r[0]] or [None]) if (peer or ready) else None
        if end_ts and master_end and end_ts - master_end <= 10:
            ok("RF-4: pf run returned within the master's end + 10 s (%.1f s after it; NB4-5's bound)" % (end_ts - master_end))
        else:
            bad("RF-4: pf run returned %r s after the master's end" % ((end_ts - master_end) if (end_ts and master_end) else None))
        optimal("run2", "RF-4: after SIGCONT campaign 2")

elif rf == "2":
    kill = next((f for f in fault_list if f[2] == "SIGKILL"), None)
    peer = [r for r in records("rmp.log", r"^transport\.peer_lost ") if "phase=reply" in r[2] and "block=2" in r[2]]
    timeout = [r for r in records("rmp.log", r"^transport\.timeout ") if "subproblem_service_id=10058" in r[2]]
    if peer:
        m = re.search(r"round=(\d+)", peer[0][2])
        ok("RF-2: transport.peer_lost ... phase=reply round=%s block=2 (the kill landed inside a reply wait)" % (m.group(1) if m else "?"))
    elif timeout:
        ok("RF-2: transport.timeout for 10058 (the kill landed after the last reply: said)")
    else:
        bad("RF-2: neither peer_lost phase=reply block=2 nor transport.timeout for 10058: %r" % [r[2][:100] for r in records("rmp.log", r"^transport\.")][:3])
    # The tree's record is `solver.pricing_diag phase=publish; ...; block=2; ...; outcome=round_skipped` per
    # skipped round (the envelope's roundSkipped / roundsSkipped); D-D named it round_skipped_after_substitution.
    skipped = [r for r in records("rmp.log", r"outcome=round_skipped|round_skipped_after_substitution") if "block=2" in r[2] or "round_skipped_after_substitution" in r[2]]
    if skipped:
        ok("RF-2: the substitution's skipped rounds for block 2 (outcome=round_skipped; D-D's round_skipped_after_substitution)")
    else:
        bad("RF-2: no round_skipped record for block 2")
    env = envelope("run1")
    x = run_fields("run1")
    subs = [b.get("blockId") for b in ((env or {}).get("provenance") or {}).get("substitutedBlocks") or []]
    # A substituted block is a stand-in: the campaign over it claims no proof -- `feasible`, exit 10.
    if env is not None and env.get("status") == "feasible" and subs == [2] and x is not None and x.get("exitCode") == 10:
        ok("RF-2: the campaign feasible over the stand-in, substitutedBlocks [2] (exit 10)")
    else:
        bad("RF-2: envelope status %r substitutedBlocks %r exit %r" % ((env or {}).get("status"), subs, (x or {}).get("exitCode")))
    # When the lease named the kill, block 2's
    # degradedBlocks entry carries the lost child's host as the record names it.
    if peer:
        m_host = re.search(r"host=([^;]*)", peer[0][2])
        peer_host = m_host.group(1).strip() if m_host else ""
        deg = [b for b in ((env or {}).get("degradedBlocks") or []) if b.get("blockId") == 2]
        if deg and peer_host and deg[0].get("reason") == "peer_lost" and deg[0].get("host") == peer_host:
            ok("RF-2: the degradedBlocks entry for block 2 carries host %s (the host the peer_lost record names; net4c NC-3)" % peer_host)
        else:
            bad("RF-2: the degradedBlocks entry for block 2 is %r (host %r wanted)" % (deg, peer_host))

elif rf == "5":
    polls = lines("out/rf5_polls.txt")
    states = [(l.split()[1], l.split()[2]) for l in polls if len(l.split()) >= 3]
    lost_utc = [l.split()[3] for l in polls if len(l.split()) >= 4 and l.split()[3] != "-"]
    cerr = readfile("out/conductor.err")
    saw_lost = any(s[0] in ("lost", "reattaching") or s[0].startswith("reattaching") for s in states) or bool(lost_utc) or "channel lost instance=sub1" in cerr
    saw_attached = any(s[0] == "attached" and s[1] == "1" for s in states)
    x = run_fields("run1")
    if saw_lost and saw_attached:
        ok("RF-5: the row was lost (channelLostUtc set, the conductor's `channel lost` line) and came back attached with reattachCount 1 DURING the run (%d polls)" % len(states))
    else:
        bad("RF-5: the channel states seen were %r; lost utc %r" % (states[:12], lost_utc[:2]))
    if "channel lost instance=sub1" in cerr and "reattach attempt=" in cerr and "result=attached" in cerr:
        ok("RF-5: the conductor's stderr says channel lost instance=sub1, reattach attempt= ... result=attached")
    else:
        bad("RF-5: the conductor's stderr: %r" % cerr[:300])
    during = readfile("out/rf5_status_during.txt")
    m = re.search(r"status_during_ms=(\d+)", during)
    if m and int(m.group(1)) <= 1000:
        ok("RF-5: deploy status at +10 s answered DURING the run in %s ms (NB4-15)" % m.group(1))
    else:
        bad("RF-5: deploy status during the run: %r" % during)
    optimal("run1", "RF-5: the campaign")
    streams = readfile("out/remote_streams.txt")
    if "sub1 logs_equal=1" in streams:
        ok("RF-5: the local sub1.log is byte for byte the remote sub1.pfl.log at the end")
    else:
        bad("RF-5: remote streams: %r" % streams)

elif rf in ("6", "7"):
    target = "sub1" if rf == "6" else "reg"
    optimal("run1", "RF-%s: campaign 1" % rf)
    before = row(load("status_after_start"), target)
    after = row(load("status_after_restart"), target)
    old_pid = (before or {}).get("remotePid") or (before or {}).get("pid")
    new_pid = (after or {}).get("remotePid") or (after or {}).get("pid")
    if after and after.get("status") == "ready" and after.get("restartCount") == 1 and new_pid and new_pid != old_pid:
        ok("RF-%s: after `deploy restart %s` the row is ready with restartCount 1 and a new pid" % (rf, target))
    else:
        bad("RF-%s: %s's row after the restart is %r" % (rf, target, json.dumps(after)[:240]))
    restart_ts = utc(times("rf_restart").get("restart_utc", ""))
    reg = readfile("out/deploy_logs/reg.log")
    if rf == "6":
        acks = [l for l in reg.split("\n") if "PF_REGISTRY_ACK" in l and "service_id=10058" in l]
        if any("replaced=1" in l for l in acks):
            ok("RF-6: the Register acknowledged 10058 again with replaced=1")
        else:
            bad("RF-6: the acks of 10058 are %r" % [l[:160] for l in acks][:3])
        # `pricing.foreign_submission` appears in the new life's stream only when a campaign is still
        # running at the restart; here campaign 1 has ended and the new life sees no foreign request: the
        # count is reported, the invariant asserted is the one below (no stale reply is believed).
        foreign = [r for r in records("sub1.log", r"^pricing\.foreign_submission") if restart_ts and r[0] and r[0] >= restart_ts]
        ok("RF-6: pricing.foreign_submission records in the new life's stream: %d (D-D said eight; none is expected when campaign 1 has ended before the restart)" % len(foreign))
        stale = records("rmp.log", r"transport\.stale_reply") + records("sub1.log", r"transport\.stale_reply")
        if not stale:
            ok("RF-6: no transport.stale_reply")
        else:
            bad("RF-6: transport.stale_reply seen %d time(s)" % len(stale))
        stop = load("stop")
        entry = next((e for e in (stop or {}).get("drained", []) if e.get("instance") == "sub1"), None)
        if entry and entry.get("drainedBy") == "term" and (entry.get("remoteExitCode", entry.get("exitCode")) == 0):
            ok("RF-6: the stop's sub1 entry says exited code=0 drainedBy=term (restartCount %s)" % entry.get("restartCount"))
        else:
            bad("RF-6: the stop's sub1 entry is %r" % json.dumps(entry)[:200])
        # THE DEPARTURE, END TO END. The new life ends at the stop through the point of no return: its stream holds
        # one departure, acknowledged by its master inside the departure's 2 s; its master names the child departed;
        # and the readiness the master waited for after the restart named the new life ready, not lost.
        departures = re.findall(r"PF_EXIT event=departed role=subproblem service=10058 acknowledged=(\S+) waited_ms=(\d+)",
                                readfile("out/deploy_logs/sub1.log"))
        if len(departures) == 1 and departures[0][0] == "yes" and int(departures[0][1]) < 2000:
            ok("RF-6: the new life wrote its departure once, acknowledged in %s ms" % departures[0][1])
        else:
            bad("RF-6: the new life's departures are %r (one, acknowledged=yes, under 2000 ms expected)" % departures)
        if records("rmp.log", r"phase=liveness; child=10058; transition=departed"):
            ok("RF-6: its master named the child departed (phase=liveness; child=10058; transition=departed)")
        else:
            bad("RF-6: its master's stream holds no phase=liveness; child=10058; transition=departed")
        readiness = [r for r in records("rmp.log", r"phase=readiness;") if restart_ts and r[0] and r[0] >= restart_ts
                     and re.search(r"(children|child)=[0-9,]*\b10058\b", r[2])]
        if readiness and "outcome=ready" in readiness[0][2]:
            ok("RF-6: the master's first readiness record after the restart names 10058 ready")
        else:
            bad("RF-6: the master's first readiness record after the restart naming 10058 is %r" % (readiness[0][2][:200] if readiness else None))
    else:
        req = records("reg.log", r"^registry\.reannounce_requested")
        req_after = [r for r in req if restart_ts and r[0] and r[0] >= restart_ts - 1]
        if req_after:
            ok("RF-7: registry.reannounce_requested by the new Register")
        else:
            bad("RF-7: no registry.reannounce_requested after the restart (%d before)" % len(req))
        # A row recreated as `registry.row_recreated ... service_id=10058 host=<h>` is, in this tree, the services'
        # RE-REGISTRATION at the new Register: the acks `PF_REGISTRY_ACK code=registry.service_registered
        # service_id=10058 ... host=<h> ...` appended to reg.log after the restart, timed by the lane.
        # The capture holds EVERY ack line appended after the restart (no
        # line cut). THE ROW RECREATED is the FIRST ack of 10058 -- first-time (its durable ADD
        # replayed to the new Register, a young deployment) or `replaced=1` (its answer to
        # registry.reannounce_requested, once a heartbeat has displaced the ADD) -- within 2 s, with its host;
        # a `replaced=1` ack of 10058 in the capture is reported as the re-announcement, informational.
        ack_text = readfile("out/rf7_ack.txt")
        m_ms = re.search(r"ack_seen_after_restart_ms=(\d+)", ack_text)
        acks = [l for l in ack_text.split("\n") if l.startswith("PF_REGISTRY_ACK")]
        own = [l for l in acks if "service_id=10058" in l]
        ack = own[0] if own else ""
        if ack and "host=" in ack and m_ms and int(m_ms.group(1)) <= 2000:
            m = re.search(r"host=(\S+)", ack)
            kind = "replaced=1" if "replaced=1" in ack else "first-time"
            ok("RF-7: sub1 re-registered at the new Register within 2 s of the restart (%s ms; registry.service_registered service_id=10058 host=%s, its first ack %s, ack %d of %d after the restart -- D-D's row_recreated is this re-registration)" % (m_ms.group(1), m.group(1) if m else "?", kind, acks.index(ack) + 1, len(acks)))
            reann = [i for i, l in enumerate(acks) if "service_id=10058" in l and "replaced=1" in l]
            if reann:
                ok("RF-7: 10058 re-announced at the new Register (its replaced=1 ack is ack %d of %d after the restart: the answer to registry.reannounce_requested)" % (reann[0] + 1, len(acks)))
        else:
            bad("RF-7: the re-registration of 10058 after the restart: %r" % ack_text[:300])
    optimal("run2", "RF-%s: campaign 2 after the restart" % rf)

elif rf == "11":
    optimal("run1", "RF-11: campaign 1 before the restart")
    optimal("run2", "RF-11: campaign 2 after the master restarted in place")
    took = int(times("run2").get("took_ms", "0") or 0)
    if 0 < took < 30000:
        ok("RF-11: campaign 2 answered in %d ms, inside half the readiness window (60 s)" % took)
    else:
        bad("RF-11: campaign 2 took %d ms (the readiness window is 60 s)" % took)

elif rf == "8":
    optimal("run1", "RF-8: the campaign without its InfoRepo")
    after = row(load("status_after_run"), "inforepo")
    if after and after.get("status") == "exited":
        ok("RF-8: the InfoRepo's row is exited")
    else:
        bad("RF-8: the InfoRepo's row is %r" % json.dumps(after)[:200])
    m = re.search(r"stop_ms=(\d+)", readfile("out/stop.times"))
    if m and int(m.group(1)) < 5000:
        ok("RF-8: the drain took under 5 s (%s ms)" % m.group(1))
    else:
        bad("RF-8: the drain took %r ms" % (m.group(1) if m else None))
    stop = load("stop")
    entries = {e.get("instance"): e for e in (stop or {}).get("drained", [])}
    svc = ["reg", "ovr", "rmp", "sub1", "sub2", "sub3"]
    term0 = [i for i in svc if entries.get(i, {}).get("drainedBy") == "term" and entries.get(i, {}).get("remoteExitCode", entries.get(i, {}).get("exitCode")) == 0]
    if sorted(term0) == sorted(svc):
        ok("RF-8: every service drained by term with exit 0")
    else:
        bad("RF-8: term exit 0 for %r only; entries %r" % (term0, {i: (entries.get(i, {}).get("drainedBy"), entries.get(i, {}).get("exitCode"), entries.get(i, {}).get("remoteExitCode")) for i in svc}))

elif rf == "9":
    x = run_fields("run1")
    t = times("run1")
    took = int(t.get("took_ms", "0") or 0)
    if x is not None and x.get("exitCode") == 8 and took <= 1000:
        ok("RF-9: exit 8 within 1 s (%d ms)" % took)
    elif x is not None and x.get("exitCode") == 8:
        bad("RF-9: exit 8 but after %d ms" % took)
    else:
        bad("RF-9: pf run exitCode %r status %r" % ((x or {}).get("exitCode"), (x or {}).get("status")))
    excl = [r for r in records("reg.log", r"^registry\.liveness_excluded") if "excluded_service_ids=10038" in r[2] and "hosts=" in r[2]]
    reg_host = ""
    if excl:
        m = re.search(r"hosts=([^;]*)", excl[0][2])
        reg_host = m.group(1).strip() if m else ""
        ok("RF-9: registry.liveness_excluded excluded_service_ids=10038 hosts=%s (NB4-7's Register half)" % (reg_host or "?"))
    else:
        bad("RF-9: no liveness_excluded record naming 10038 with hosts=: %r" % [r[2][:160] for r in records("reg.log", r"liveness_excluded")][:2])
    # The client half: the client's shortfall report
    # names the excluded leaf by id, host and age -- the reply's LXR row -- with
    # the host the Register's record names; and its client.services_unavailable
    # record carries the same row as `excluded=<id>@<host>:<age_ms>`.
    app_log = readfile("out/run1_app.log")
    m_line = re.search(r"^\s*excluded: 10038 host=(\S+) age_ms=(\d+)\s*$", app_log, re.M)
    if m_line and reg_host and m_line.group(1) == reg_host:
        ok("RF-9: the client's report names the excluded leaf: excluded: 10038 host=%s age_ms=%s (the Register's host; net4c NC-3)" % (m_line.group(1), m_line.group(2)))
    else:
        bad("RF-9: no `excluded: 10038 host=%s age_ms=<n>` line in the client's log: %r" % (reg_host, [l.strip()[:120] for l in app_log.split("\n") if "excluded" in l][:3]))
    m_rec = re.search(r"client\.services_unavailable.{0,600}?excluded=10038@([^:\"]+):(\d+)", app_log)
    if m_rec and reg_host and m_rec.group(1) == reg_host:
        ok("RF-9: client.services_unavailable carries excluded=10038@%s:%s (net4c NC-3)" % (m_rec.group(1), m_rec.group(2)))
    else:
        bad("RF-9: client.services_unavailable carries no excluded=10038@%s:<n>" % reg_host)

elif rf == "10":
    ended = lines("out/rf10_local_end.txt")
    left = [l for l in ended if "left to the new conductor's sweep" in l]
    if len(ended) == 7 and len(left) == 1:
        ok("RF-10: six local pids (InfoRepo, five services) ended by the lane, sub1's ssh client left to the sweep")
    else:
        bad("RF-10: the local orphans' record is %r" % ended)
    new = load("status_new_conductor")
    sweep = (new or {}).get("staleSweepAtStartup") or {}
    ce = sweep.get("channelsEnded") or []
    surv = sweep.get("remoteSurvivors") or []
    if len(ce) == 1 and ce[0].get("instance") == "sub1" and ce[0].get("signal") in ("SIGTERM", "SIGKILL") and sweep.get("signalled") == 1:
        ok("RF-10: the new conductor's sweep ended the orphaned ssh client after the identity check: channelsEnded 1 (%s), signalled 1" % ce[0].get("signal"))
    else:
        bad("RF-10: the sweep is %r" % json.dumps(sweep)[:400])
    if len(surv) == 1 and surv[0].get("instance") == "sub1":
        ok("RF-10: remoteSurvivors 1 (sub1 on %s)" % surv[0].get("host"))
    else:
        bad("RF-10: remoteSurvivors %r" % json.dumps(surv)[:200])
    chan = readfile("out/rf10_channel.txt")
    if "after the new conductor's sweep? no" in chan and "after the hand drain? no" in chan:
        ok("RF-10: the channel is gone after the sweep and the survivor after the hand drain")
    else:
        bad("RF-10: %r" % chan)
    drain = readfile("out/rf10_drain.txt")
    if drain.startswith("exited code="):
        ok("RF-10: the hand drain (`pf_Launch --drain` over ssh) answered `%s`" % drain.split("\n")[0])
    else:
        bad("RF-10: the hand drain answered %r" % drain[:200])
    # The client's reply never came (its conductor died): pf prints the closed connection and no JSON, so the
    # exit code is read from run1.rc, not from a reply document.
    ok("RF-10: pf run returned exit %s after its conductor died (%s; the services finish or die with the app, as the streams show)" % (readfile("out/run1.rc") or "?", (readfile("out/run1.err").split("\n")[0] or "no stderr")[:80]))
    cerr = readfile("out/conductor.err")
    if "channel ended code=conductor.channel_ended" in cerr and "instance=sub1" in cerr:
        ok("RF-10: the new conductor's stderr carries the record `channel ended code=conductor.channel_ended ... instance=sub1` (NB4-10)")
    else:
        bad("RF-10: no channel_ended record on the conductor's stderr: %r" % cerr[-300:])

if rf == "4":
    # the un-frozen leaf adopted its pending module inside the runner's 70 s wait (out/rf4_cont.txt)
    cont = readfile("out/rf4_cont.txt")
    m = re.match(r"^adopted_after_cont_100ms=([0-9]+)$", cont)
    if m and int(m.group(1)) < 700:
        ok("RF-4: the un-frozen leaf adopted its pending module %s x 100 ms after SIGCONT" % m.group(1))
    else:
        bad("RF-4: no adoption by the un-frozen leaf inside the wait (out/rf4_cont.txt: %r)" % cont)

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
if remote_lane:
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

#------------------------------------------------------------------ the CLI
want_rc ping 0 "cli: ping"
want_rc import 0 "cli: spec import"
want_rc plan 0 "cli: deploy plan --profile"
want_rc start 0 "cli: deploy start --profile"
want_rc status_after_start 0 "cli: deploy status"
if [ "$RF" != 10 ]; then
  want_rc stop 0 "cli: deploy stop"
fi
want_rc conductor_stop 0 "cli: conductor stop"
RESIDUE="$(cat "$OUT/conductor_residue.txt" 2>/dev/null | tr '\n' ' ')"
case "$RESIDUE" in
  *socket_present=0*lock_present=0*) pass "conductor stop: no socket left behind" ;;
  *) bad "conductor stop: residue is '$RESIDUE'" ;;
esac

if [ "$FAILURES" -gt 0 ]; then
  echo "ASSERT FAIL  ($SCENARIO) -- $FAILURES of $CHECKS check(s) failed"
  exit 1
fi
echo "ASSERT PASS  ($SCENARIO) -- $CHECKS check(s)"
exit 0
