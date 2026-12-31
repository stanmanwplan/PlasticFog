#!/usr/bin/env bash
#
# assert_resource_burst.sh -- the verdict of run_resource.sh --extra-submissions N
# (lane pf004b-burst).
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# WHAT IT CLAIMS -- BOTH HALVES. A burst of submissions
# at a Benders constellation is admitted one campaign at a time and every
# campaign of it is answered: campaigns 1 and 2 end exit 0, `optimal` at the
# lane's own objective, and every extra submission exit 0, `optimal` at its
# definition's (the third argument: the twin's, in the mixed burst); the root
# publishes their envelopes in submission order; each extra submission is
# told it waits (at least one `PF_SUBMISSION queued` line -- how many is not
# pinned: the root tells it again as the queue moves) and every submission is
# told it started exactly once; each extra application is told it waits
# before the root is resumed (THE OVERLAP: the burst arrives while campaign 2
# is held); and no service drops a request or a module as another
# submission's. THE LEAVES' HALF, for each campaign the root queued and each
# robot: THE HOLD -- the robot's `outcome=module_held` record of that
# submission, then its `outcome=module_held_adopted` record (boundary=release),
# then its first `outcome=module_adopted_published` record, in that order in
# its record stream; that adoption is stamped at or after the root's started
# record of the campaign (the root writes its release record after relaying
# the command, so the release is tied by the robot's own boundary=release
# record, not by two services' clocks); THE ROOT'S NOTES -- no `outcome=noted`
# record of that submission in the root's stream before the root's release of
# it; and I5 -- the first `state.reply_deadline` record with an origin inside
# that campaign reads origin=arrival with a queued_ms within 100 ms of its
# waited_ms (read from the root's started record, the value the application
# prints on a line written in parts; a NOTE where waited_ms is under 300 ms,
# too short to tell a mark from none).
#
# WHAT IT DOES NOT PIN: how many hold lines a robot writes for campaign 2
# (which of its module and its release reaches a robot first is not set),
# how many queued records a submission gets, or any wall time.
#
# Usage: assert_resource_burst.sh <workdir> [<oracle>] [<extra oracle>]
# Exit status: 0 every check held, 1 otherwise.

set -uo pipefail

WORKDIR="${1:-}"
ORACLE="${2:-40.0}"
EXTRA_ORACLE="${3:-$ORACLE}"
MEASURED_ONLY=0

[ -n "$WORKDIR" ] && [ -d "$WORKDIR" ] || { echo "assert_resource_burst.sh: workdir missing" >&2; exit 1; }

python3 - "$WORKDIR" "$ORACLE" "$EXTRA_ORACLE" "$MEASURED_ONLY" <<'PY'
import json, re, sys
workdir, oracle, extra_oracle, measured_only = sys.argv[1], float(sys.argv[2]), float(sys.argv[3]), sys.argv[4] == "1"
TOL = 0.005
failed = []
def ok(msg):   print("PASS  " + msg)
def bad(msg):  print("FAIL  " + msg); failed.append(msg)
def note(msg): print("NOTE  " + msg)
def read(name):
    try:
        with open(workdir + "/" + name, "rb") as handle:
            return handle.read().decode("utf-8", "replace").splitlines()
    except OSError:
        return []
def record(line):
    code = re.search(r'"code":"([^"]+)"', line)
    stamp = re.search(r'"timestamp":"([^"]+)"', line)
    detail = re.search(r'"native_detail":"([^"]*)"', line)
    return (code.group(1) if code else None, stamp.group(1) if stamp else None, detail.group(1) if detail else "")

extra = int((read("burst_extra_submissions") or ["0"])[0].strip() or 0)
campaigns = list(range(1, extra + 3))
def app_dir(k):  return "app" if k == 1 else "app%d" % k
def exit_file(k): return "app_exit_code" if k == 1 else "app%d_exit_code" % k
docs = {}
for k in campaigns:
    try:
        with open("%s/%s/results.json" % (workdir, app_dir(k))) as handle:
            docs[k] = json.load(handle)
    except Exception:
        docs[k] = {}

# 1. Campaigns 1 to 3 end exit 0, optimal at their definition's objective;
#    every later one ends on an envelope (MEASURED_ONLY), its codes NOTEd.
for k in campaigns:
    code = (read(exit_file(k)) or ["none"])[0].strip()
    overall = docs[k].get("overall") or {}
    value = overall.get("objectiveValue")
    want = oracle if k <= 2 else extra_oracle
    good = (code == "0" and overall.get("status") == "optimal"
            and isinstance(value, (int, float)) and abs(value - want) <= TOL)
    if k <= 3 or not measured_only:
        (ok if good else bad)("campaign %d: app exit %s; %s %s (expected optimal %s)" % (k, code, overall.get("status"), value, want))
    else:
        (ok if code not in ("3", "timeout", "none") else bad)(
            "campaign %d: ended on an envelope (app exit %s; %s %s)" % (k, code, overall.get("status"), value))
        for e in docs[k].get("serviceErrors") or []:
            note("campaign %d: serviceErrors code=%s scope=%s (B115)" % (k, e.get("code"), e.get("scope")))

# 2. The root's envelopes in submission order.
cids = {}
for k in campaigns:
    cid = docs[k].get("correlationId")
    if cid:
        cids[cid] = k
served = []
for line in read("rmp.out"):
    m = re.search(r"Published OVERALL_RESULTS to service \d+ \(correlation ([^)]+)\)", line)
    if m and m.group(1) in cids:
        served.append(cids[m.group(1)])
(ok if served == campaigns else bad)("the root served the campaigns in submission order %s (expected %s)" % (served, campaigns))

# 3. The admission records, as each application printed them.
for k in campaigns:
    lines = read("%s.out" % app_dir(k))
    queued = [l.strip() for l in lines if l.startswith("PF_SUBMISSION queued")]
    started = [l.strip() for l in lines if l.startswith("PF_SUBMISSION started")]
    if k >= 3:
        (ok if queued else bad)("campaign %d: told it waits (%d queued line(s))" % (k, len(queued)))
    (ok if len(started) == 1 else bad)("campaign %d: told it started once (%d started line(s))" % (k, len(started)))
    for line in queued + started:
        note("campaign %d: %s" % (k, line[:200]))

# 4. THE OVERLAP: each extra application is told it waits before the root
#    is resumed, so the burst arrives while campaign 2 is held.
trace = read("burst_trace.txt")
def at(prefix):
    for line in trace:
        if line.startswith(prefix):
            return line.rsplit(" at ", 1)[-1]
    return None
resume = at("command resume:")
for line in trace:
    note("trace: %s" % line)
for k in campaigns[2:]:
    seen = at("campaign %d queued line seen" % k)
    (ok if seen and resume and seen <= resume else bad)(
        "the overlap: campaign %d told it waits at %s, the root resumed at %s" % (k, seen, resume))

# 5. Nothing dropped as another submission's.
dropped = 0
for stream in ("rmp", "sub1", "sub2"):
    for line in read(stream + ".err"):
        code, stamp, detail = record(line)
        if code in ("pricing.foreign_submission", "reply.foreign_submission") or "module_held_dropped" in detail:
            dropped += 1
            note("%s: %s %s %s" % (stream, stamp, code, detail[:200]))
(ok if dropped == 0 else bad)("no request and no module dropped as another submission's (%d)" % dropped)

# 6. The leaves' half: each leaf's adoption of each campaign's module against
#    the root's started record of that campaign (written before the relay),
#    each record found by the submission token it names; and the root's own
#    stream read by position (one writer, one order).
releases = {}
release_at = {}
started_tokens = {}
started_stamp = {}
started_at = {}
started_waited = {}
queued_campaigns = set()
noted_at = {}
deadlines = []
for index, line in enumerate(read("rmp.err")):
    code, stamp, detail = record(line)
    if code == "state.subtree_released":
        m = re.search(r"submission=([0-9a-f]+)", detail)
        if m and m.group(1) not in releases:
            releases[m.group(1)] = stamp
            release_at[m.group(1)] = index
    if code == "state.submission_started":
        m = re.search(r"correlation_id=([^;]+); submission=([0-9a-f]+)", detail)
        if m and m.group(1) in cids:
            k = cids[m.group(1)]
            started_tokens[k] = m.group(2)
            started_stamp[k] = stamp
            started_at[k] = index
            w = re.search(r"waited_ms=(\d+)", detail)
            started_waited[k] = int(w.group(1)) if w else None
            if re.search(r"queued=1\b", detail):
                queued_campaigns.add(k)
    if code == "state.module_adopted" and "outcome=noted" in detail:
        m = re.search(r"submission=([0-9a-f]+)", detail)
        if m:
            noted_at.setdefault(m.group(1), []).append(index)
    if code == "state.reply_deadline":
        m = re.search(r"origin=([a-z]+); queued_ms=(\d+)", detail)
        if m:
            deadlines.append((index, m.group(1), int(m.group(2))))
for stream in ("sub1", "sub2"):
    adopted = {}
    order = {}
    held = 0
    for index, line in enumerate(read(stream + ".err")):
        code, stamp, detail = record(line)
        if code != "state.module_adopted":
            continue
        m = re.search(r"submission=([0-9a-f]+)", detail)
        if not m:
            continue
        marks = order.setdefault(m.group(1), {})
        if "outcome=module_adopted_published" in detail and m.group(1) not in adopted:
            adopted[m.group(1)] = stamp
            marks.setdefault("published", index)
        if "outcome=module_held;" in detail:
            held += 1
            marks.setdefault("held", index)
        if "outcome=module_held_adopted;" in detail and "boundary=release" in detail:
            marks.setdefault("released", index)
    note("%s: %d module_held record(s)" % (stream, held))
    for k in campaigns[2:]:
        token = started_tokens.get(k)
        start = started_stamp.get(k)
        adoption = adopted.get(token) if token else None
        after = bool(token and start and adoption and adoption >= start)
        text = "%s: campaign %d (submission %s) adopted at %s, started by the root at %s (released at %s)" % (
            stream, k, token, adoption, start, releases.get(token) if token else None)
        if measured_only:
            note(text + (" -- after its start" if after else " -- NOT after its start"))
        else:
            (ok if after else bad)(text)
    # THE HOLD, for each campaign the root queued.
    for k in sorted(queued_campaigns):
        marks = order.get(started_tokens.get(k), {})
        held_i, released_i, published_i = marks.get("held"), marks.get("released"), marks.get("published")
        good = held_i is not None and released_i is not None and published_i is not None and held_i < released_i < published_i
        (ok if good else bad)("%s: campaign %d held, adopted at its release, then published (record lines %s, %s, %s)" % (
            stream, k, held_i, released_i, published_i))

# THE ROOT'S NOTES and I5, for each campaign the root queued.
for k in sorted(queued_campaigns):
    token = started_tokens.get(k)
    release = release_at.get(token)
    early = [i for i in noted_at.get(token, []) if release is None or i < release]
    (ok if release is not None and not early else bad)(
        "campaign %d: no record of its submission noted at the root before its release (%d early)" % (k, len(early)))
    waited = started_waited.get(k)
    following = [started_at[j] for j in campaigns if j > k and j in started_at]
    end = min(following) if following else None
    first = [d for d in deadlines if d[0] > started_at.get(k, 10 ** 9) and (end is None or d[0] < end)][:1]
    origin, queued_ms = (first[0][1], first[0][2]) if first else (None, None)
    text = "campaign %d: first deadline record origin=%s; queued_ms=%s against waited_ms=%s" % (k, origin, queued_ms, waited)
    if waited is not None and waited < 300:
        note(text + " (waited under 300 ms: a mark cannot be told from none)")
    else:
        (ok if origin == "arrival" and waited is not None and queued_ms is not None and abs(queued_ms - waited) <= 100 else bad)(text)

if measured_only:
    note("MEASURED_ONLY: the leaves' half, the hold, the root's notes and I5 are reported, not asserted")
print("ASSERT %s  (pf004b-burst)" % ("FAIL" if failed else "PASS"))
sys.exit(1 if failed else 0)
PY
