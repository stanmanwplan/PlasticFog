#!/usr/bin/env bash
#
# assert_wb_logs.sh -- assertions for the LOG ROUTER lane (scenario wb-logs).
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# Reads a workdir produced by run_workbench.sh --scenario wb-logs. The lane
# spawns a whole constellation (wb002's spawn document) so that the supervisor
# has captured streams to route at all, then drives `pf logs`.
#
# THE FOUR CLAIMS:
#
#   1. FAN-IN LOSES NOTHING. The labelled line count equals the SUM of the two
#      source files' complete-line counts. Counted by the lane out of the files
#      themselves, not read back from the router.
#   2. SILENCE IS REAL. display 'none' is the default and it produces ZERO
#      conductor-side terminal output: the conductor's own stdout is the same
#      size before and after a routing call.
#   3. --level FILTERS STRUCTURED RECORDS ONLY. Unstructured service output --
#      banners, solver chatter, PF_ZIMPL lines -- passes every floor, because
#      guessing a severity for it would drop exactly the lines nobody
#      anticipated.
#   4. A tmux PANE IS A WINDOW ONTO A FILE. It is opened, verified, KILLED, and
#      the run that follows still completes -- no service ever ran inside it.
#
# Usage: assert_wb_logs.sh <workdir>
# Exit status: 0 all assertions passed, 1 otherwise.

set -uo pipefail

WORKDIR="${1:-}"
if [ -z "$WORKDIR" ] || [ ! -d "$WORKDIR" ]; then
  echo "usage: assert_wb_logs.sh <workdir>" >&2
  exit 2
fi

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"

ORACLE_OBJ="$(sed -n -E 's/^[[:space:]]*pf002g\) EXPECTED_OBJ=([0-9.]+).*/\1/p' \
  "$REPO_ROOT/tests/e2e/assert_scenario.sh" | head -1)"
ORACLE_TOL="$(sed -n -E 's/^TOL=([0-9.]+).*/\1/p' \
  "$REPO_ROOT/tests/e2e/assert_scenario.sh" | head -1)"
[ -n "$ORACLE_TOL" ] || ORACLE_TOL="0.005"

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

# THE RETIREMENT ASSERTION, AND IT IS DELIBERATELY NOT A RETURN CODE.
#
# `pf spec validate` exits 0 whether the document is accepted or refused -- the
# verdict is DATA, in the answer's own "valid" field, with the refusal text
# beside it. A retirement asserted on the exit code alone would have passed
# unchanged while the refusal is still firing, which is exactly the way a
# control silently stops testing what it names. This reads the verdict, and on
# a failure it PRINTS THE REFUSAL that is still standing.
want_valid() {
  local label="$1" what="$2" verdict
  CHECKS=$((CHECKS + 1))
  verdict="$(python3 -c '
import json, sys
try:
    d = json.load(open(sys.argv[1]))
except Exception:
    print("unreadable"); raise SystemExit
print("valid" if d.get("valid") else "refused")
for r in (d.get("refusals") or []):
    if "error [" in r:
        print("    " + r)
' "$OUT/$label.json" 2>/dev/null)"
  if [ "$(printf '%s' "$verdict" | head -1)" = "valid" ]; then
    pass "$what"
  else
    FAILURES=$((FAILURES + 1))
    echo "FAIL  $what"
    printf '%s\n' "$verdict" | tail -n +2
  fi
}

if [ -n "$ORACLE_OBJ" ]; then
  pass "oracle: read from assert_scenario.sh's pf002g row, not restated here"
else
  bad "oracle: could not read the pf002g row out of assert_scenario.sh"
  ORACLE_OBJ="5.33"
fi

want_rc start 0 "deploy start: the constellation was spawned"
want_rc import_logs 0 "import: the observability document was stored"
want_valid validate_logs "RETIREMENT: the observability document VALIDATES -- logs.display 'fanin' and logs.persist false execute, and observability.not_executed no longer fires"
want_rc logs_fanin 0 "logs: fan-in over two services answered"
want_rc logs_silent 0 "logs: the silent default answered"
want_rc logs_policy 0 "logs: the document's own policy answered"
want_rc logs_level 0 "logs: --level answered"
want_rc logs_tmux 0 "logs: --terminal tmux answered"
want_rc run_after_pane_killed 0 "run: the submission completed with the tmux pane KILLED"
want_rc stop 0 "deploy stop: the deployment was drained"

# A NAMED SERVICE THAT DOES NOT EXIST IS A FAILURE, not an empty log. An
# operator who mistypes a service name and gets silence has been told nothing.
want_rc logs_missing 1 "logs: an unknown service is REFUSED rather than answered with nothing"

REPORT=$(python3 - "$OUT" "$WORKDIR" "$ORACLE_OBJ" "$ORACLE_TOL" <<'PY'
import json, os, sys

out, workdir, oracle, tol = sys.argv[1], sys.argv[2], float(sys.argv[3]), float(sys.argv[4])
failures = 0

def ok(msg):
    print("PASS  " + msg)

def bad(msg):
    global failures
    failures += 1
    print("FAIL  " + msg)

def load(name):
    """Read one `pf --json` capture.

    Under --follow the CLI prints the lifecycle events as single-line objects
    AHEAD of the pretty-printed reply, so a whole-file parse cannot work. The
    reply always begins at the first line that is exactly "{", because
    printJson uses an indent of 2 and the event lines are compact.
    """
    path = os.path.join(out, name + ".json")
    try:
        text = open(path).read()
    except Exception:
        return None
    try:
        return json.loads(text)
    except Exception:
        pass
    lines = text.split("\n")
    for index, line in enumerate(lines):
        if line == "{":
            try:
                return json.loads("\n".join(lines[index:]))
            except Exception:
                return None
    return None

#--------------------------------------------------------------------------
# 1 -- FAN-IN LOSES NOTHING.
#--------------------------------------------------------------------------
counts = {}
try:
    for line in open(os.path.join(out, "log_source_counts.txt")):
        parts = line.split()
        if len(parts) == 2:
            counts[parts[0]] = parts[1]
except Exception:
    pass

if counts and all(v != "MISSING" for v in counts.values()):
    ok("sources: both named services have a captured stream (%s)"
       % ", ".join("%s=%s" % kv for kv in sorted(counts.items())))
else:
    bad("sources: a named service has no captured stream: %r" % counts)

fanin = load("logs_fanin")
if fanin is None:
    bad("fan-in: no answer to read")
else:
    routed = fanin.get("lineCount")
    total = 0
    numeric = True
    for value in counts.values():
        try:
            total += int(value)
        except Exception:
            numeric = False
    if numeric and routed == total:
        ok("FAN-IN: the labelled line count is %d, EXACTLY the sum of the two source files' "
           "line counts -- nothing lost and nothing invented" % routed)
    else:
        bad("FAN-IN: routed %r lines against a source total of %r" % (routed, total))

    lines = fanin.get("lines") or []
    if lines:
        services = set(entry.get("service") for entry in lines)
        if services == {"sub1", "sub2"}:
            ok("fan-in: every line is attributed to one of the two named services")
        else:
            bad("fan-in: lines are attributed to %r" % services)

        shaped = 0
        for entry in lines:
            text = entry.get("line") or ""
            if text.startswith("[%s|%s|" % (entry.get("service"), entry.get("pid"))):
                shaped += 1
        if shaped == len(lines):
            ok("fan-in: every one of the %d lines carries the [service|pid|utc] label" % len(lines))
        else:
            bad("fan-in: %d of %d lines are unlabelled" % (len(lines) - shaped, len(lines)))

        pids = set(entry.get("pid") for entry in lines)
        if len(pids) == 2 and 0 not in pids:
            ok("fan-in: the label carries each service's REAL pid, which is the field that "
               "separates one incarnation from the next")
        else:
            bad("fan-in: the pids in the labels are %r" % pids)
    else:
        bad("fan-in: no lines were routed at all")

#--------------------------------------------------------------------------
# 2 -- SILENCE.
#--------------------------------------------------------------------------
def read_int(name):
    try:
        return int(open(os.path.join(out, name)).read().strip())
    except Exception:
        return None

before = read_int("conductor_out_before.txt")
after = read_int("conductor_out_after.txt")
if before is not None and after is not None:
    if before == after:
        ok("SILENCE: the conductor's own stdout did not grow by ONE BYTE across a routing call "
           "(%d bytes before and after) -- display 'none' is the default and it is true" % before)
    else:
        bad("SILENCE: the conductor's stdout grew from %d to %d bytes during routing"
            % (before, after))
else:
    bad("SILENCE: the conductor stdout measurement was not taken")

silent = load("logs_silent")
if silent is None:
    bad("silence: no answer to read")
else:
    if silent.get("display") == "none":
        ok("silence: the routing call reports display 'none', which is the default")
    else:
        bad("silence: display is %r" % silent.get("display"))
    if (silent.get("lineCount") or 0) > 0:
        ok("silence: the lines were still ROUTED to the caller -- silent means the conductor "
           "does not print them, not that they are lost")
    else:
        bad("silence: no lines were routed")

#--------------------------------------------------------------------------
# 3 -- THE DOCUMENT'S POLICY, and the ONE warning.
#--------------------------------------------------------------------------
policy = load("logs_policy")
if policy is None:
    bad("policy: no answer to read")
else:
    if policy.get("display") == "fanin":
        ok("policy: display 'fanin' came from the DOCUMENT's observability block, not a flag")
    else:
        bad("policy: display is %r, expected fanin from the document" % policy.get("display"))
    if policy.get("persist") is False:
        ok("policy: persist false came from the document too")
    else:
        bad("policy: persist is %r, expected false" % policy.get("persist"))
    warning = policy.get("persistWarning") or ""
    if warning:
        ok("policy: persist=false is honoured with ONE explicit warning line, not silently")
    else:
        bad("policy: persist=false produced no warning at all")
    source = policy.get("policySource") or ""
    if source.startswith("wb003.logs@"):
        ok("policy: the answer names WHICH revision the policy came from (%s)" % source)
    else:
        bad("policy: policySource is %r" % source)

#--------------------------------------------------------------------------
# 4 -- --level.
#--------------------------------------------------------------------------
filtered = load("logs_level")
if filtered is None:
    bad("level: no answer to read")
else:
    lines = filtered.get("lines") or []
    structured = [entry for entry in lines if entry.get("structured")]
    unstructured = [entry for entry in lines if not entry.get("structured")]
    if all(entry.get("level") in ("error", "fatal") for entry in structured):
        ok("level: every STRUCTURED line kept at an error floor is error or fatal "
           "(%d structured line(s))" % len(structured))
    else:
        bad("level: a structured line below the floor survived")
    if unstructured:
        ok("level: %d UNSTRUCTURED line(s) passed the error floor -- a banner or a solver's "
           "own output is never dropped for want of a severity it does not have"
           % len(unstructured))
    else:
        bad("level: no unstructured lines survived, which would mean the filter guessed")
    # What the floor must KEEP: every structured error or fatal line the unfiltered fan-in holds is in the
    # filtered answer (taken after it, over the same two services). A filter that dropped them all would pass
    # the check above with nothing left to judge.
    if fanin is not None:
        def identity(entry):
            return (entry.get("service"), entry.get("pid"), entry.get("line"))
        kept = set(identity(entry) for entry in structured)
        owed = [entry for entry in (fanin.get("lines") or [])
                if entry.get("structured") and entry.get("level") in ("error", "fatal")]
        lost = [entry for entry in owed if identity(entry) not in kept]
        if lost:
            bad("level: %d of the %d error or fatal line(s) of the unfiltered stream did not survive the error floor"
                % (len(lost), len(owed)))
        else:
            ok("level: every error or fatal line of the unfiltered stream survived the floor (%d)" % len(owed))

    if fanin is not None:
        if (filtered.get("lineCount") or 0) <= (fanin.get("lineCount") or 0):
            ok("level: the filtered fan-in is no larger than the unfiltered one")
        else:
            bad("level: filtering produced MORE lines than not filtering")

#--------------------------------------------------------------------------
# 5 -- tmux.
#--------------------------------------------------------------------------
tmux = load("logs_tmux")
state = {}
try:
    for line in open(os.path.join(out, "tmux_state.txt")):
        if "=" in line:
            key, value = line.strip().split("=", 1)
            state[key] = value
except Exception:
    pass

if tmux is None:
    bad("tmux: no answer to read")
else:
    block = tmux.get("tmux") or {}
    if block.get("presented"):
        ok("tmux: a detached session was opened")
    else:
        bad("tmux: the session was not opened: %r" % block.get("error"))
    if block.get("paneCount") == 2:
        ok("tmux: one pane per source, two in all")
    else:
        bad("tmux: paneCount is %r" % block.get("paneCount"))
    note = block.get("note") or ""
    if "no service runs inside tmux" in note:
        ok("tmux: the answer SAYS that no service runs inside tmux, so a reader is not left "
           "to infer it")
    else:
        bad("tmux: the answer does not state the pane's relationship to the services")

if state.get("session_present") == "1":
    ok("tmux: the session was observed alive by the LANE, not only reported by the conductor")
else:
    bad("tmux: the lane could not find the session")
if state.get("panes") == "2":
    ok("tmux: the lane counted TWO panes in the live session")
else:
    bad("tmux: the lane counted %r panes" % state.get("panes"))
if state.get("session_killed") == "1":
    ok("tmux: the lane KILLED the session mid-run")
else:
    bad("tmux: the session was not killed, so the claim about closing a pane is untested")

#--------------------------------------------------------------------------
# 6 -- THE RUN AFTER THE PANE DIED.
#--------------------------------------------------------------------------
after_run = load("run_after_pane_killed")
if after_run is None:
    bad("run: no answer to read after the pane was killed")
else:
    objective = after_run.get("objective")
    if objective is not None and abs(objective - oracle) <= tol:
        ok("PANE INDEPENDENCE: with the tmux session KILLED, the submission still reached "
           "%.3f against the oracle %.3f (+/-%.3f) -- a pane is a window onto a file and "
           "nothing depends on it" % (objective, oracle, tol))
    else:
        bad("run: objective is %r after the pane was killed, expected %.3f" % (objective, oracle))

#--------------------------------------------------------------------------
# 7 -- persistence, measured. logs.persist=false is a POLICY the conductor
#      reports and warns about; this build does not delete the files early,
#      and the lane says which of the two it observed rather than implying the
#      stronger one.
#--------------------------------------------------------------------------
kept = 0
for name in ("source_sub1.log", "source_sub2.log"):
    if os.path.exists(os.path.join(out, name)):
        kept += 1
if kept == 2:
    ok("persistence: both source streams existed on disk while the deployment was up, which "
       "is what makes the fan-in count checkable at all")
else:
    bad("persistence: only %d of 2 source streams were captured" % kept)

print("PYFAILURES=%d" % failures)
PY
)
echo "$REPORT" | sed '/^PYFAILURES=/d'
PYFAIL="$(echo "$REPORT" | sed -n 's/^PYFAILURES=//p')"
PYCHECKS="$(echo "$REPORT" | /usr/bin/grep -c -E '^(PASS|FAIL)  ')"
CHECKS=$((CHECKS + PYCHECKS))
FAILURES=$((FAILURES + ${PYFAIL:-1}))

#--------------------------------------------------------------------------
# The deployment's own residue, on the wb-spawn rules: nothing this deployment
# started may survive its stop.
#--------------------------------------------------------------------------
if [ -f "$WORKDIR/owned_alive_after_stop.txt" ]; then
  if [ -s "$WORKDIR/owned_alive_after_stop.txt" ]; then
    bad "stop: owned processes are still alive: $(tr '\n' ' ' < "$WORKDIR/owned_alive_after_stop.txt")"
  else
    pass "stop: ZERO owned processes remain, audited against the recorded pid set"
  fi
else
  bad "stop: no post-stop audit was taken"
fi

if [ -f "$WORKDIR/inforepo_after_stop.txt" ]; then
  if /usr/bin/grep -q "inforepo_listening=0" "$WORKDIR/inforepo_after_stop.txt"; then
    pass "stop: the InfoRepo this deployment started is GONE"
  else
    bad "stop: something is still listening on the InfoRepo port"
  fi
else
  bad "stop: the InfoRepo port was not probed after the stop"
fi

if [ -f "$OUT/conductor_residue.txt" ]; then
  if /usr/bin/grep -q "socket_present=0" "$OUT/conductor_residue.txt" && \
     /usr/bin/grep -q "lock_present=0" "$OUT/conductor_residue.txt"; then
    pass "conductor stop: neither socket nor lock survives the daemon"
  else
    bad "conductor stop: residue remains"
  fi
else
  bad "conductor stop: no residue measurement was taken"
fi

echo
if [ "$FAILURES" = 0 ]; then
  echo "ASSERT PASS  (wb-logs, $CHECKS checks)"
  exit 0
fi
echo "ASSERT FAIL  (wb-logs, $FAILURES of $CHECKS checks failed)"
exit 1
