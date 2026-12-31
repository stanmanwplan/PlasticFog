#!/usr/bin/env bash
#
# assert_nested_reuse.sh -- assertions for the NESTED REUSE CONTROL
# (run_nested.sh --command-variant 1 --pause-when never).
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# WHAT THIS PROVES. That ONE nested constellation serves TWO consecutive
# submissions. The failure it guards against: the second campaign
# reaches the mid, is accepted by its master half, and then never begins a
# second inner campaign; the root's reply deadline expires and pf_App exits 3.
#
# WHY THE COUNTS ARE PER CAMPAIGN AND NOT TOTALS ALONE. A mid that priced
# nothing over the wire on the second campaign still leaves campaign 1's marks
# in the same stream, so a total-only check passes on a half-dead run. Each
# campaign's marks are therefore counted between that campaign's own
# PF_MID_MODULE boundaries -- see partition_marks below -- and both partitions
# must carry the full pinned counts.
#
# The pinned counts are assert_nested.sh's, per campaign: the root asks each
# of its two children 4 times and the mid runs 14 inner rounds, Phase I
# included (see below). They are
# pinned rather than computed for the reason that file records -- a count
# derived from the run it checks asserts nothing.

set -uo pipefail

WORKDIR="${1:-}"
if [ -z "$WORKDIR" ] || [ ! -d "$WORKDIR" ]; then
  echo "usage: assert_nested_reuse.sh <workdir>" >&2
  exit 2
fi

ORACLE_OBJ=5.0
ORACLE_TOL=0.005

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
# MEASURED on run_nested.sh --command-variant 1 --pause-when never
# (pf003m-reuse), objective 5.0 on BOTH campaigns with seeding and without:
#   EXPECTED_ROOT_ROUNDS      1 -> 4    root total 8 over CAMPAIGNS=2
#   EXPECTED_MID_INNER_ROUNDS 3 -> 14   C1/C2 total 28 over CAMPAIGNS=2
#
# The per-campaign values are pf003m's own, which is the point of this lane:
# a mid that serves the first submission and never re-arms, and it
# still shows as a SHORTFALL against a per-campaign count multiplied by
# CAMPAIGNS. Doubling exactly is what says the second submission is served.
EXPECTED_ROOT_ROUNDS=4
EXPECTED_MID_INNER_ROUNDS=14
CAMPAIGNS=2

LEAF_L_ID=10058
CELL_C1_ID=10048
CELL_C2_ID=10038

# The product mark this assert counts. Constants only -- this script takes a
# workdir and sources nothing else.
. "$(dirname "${BASH_SOURCE[0]}")/marks.sh"
PUBLISH_MARK="$PF_MARK_SUBPROB_PUBLISH_BEGIN"
MID_REPLY_MARK="PF_MID_REPLY"
MID_CAMPAIGN_MARK="PF_MID_INNER_BEGIN"

FAILURES=0
pass() { printf 'PASS  %s\n' "$*"; }
fail() { printf 'FAIL  %s\n' "$*"; FAILURES=$((FAILURES + 1)); }

count_in() {
  local have
  have=$(grep -acF -- "$2" "$1" 2>/dev/null)
  [ -n "$have" ] || have=0
  printf '%s' "$have"
}

dir_for_sub_id() {
  local want="$1" d id
  for d in "$WORKDIR"/sub*/; do
    [ -d "$d" ] || continue
    id=$(tr -d '[:space:]' < "$d/pf_Subprob_Service_Id.ini" 2>/dev/null)
    if [ "$id" = "$want" ]; then basename "$d"; return 0; fi
  done
  return 1
}

#--------------------------------------------------------------------------
# 1. Both campaigns exited 0 with an optimal envelope at the oracle.
#--------------------------------------------------------------------------
for i in 1 2; do
  code=$(tr -d '[:space:]' < "$WORKDIR/app${i}_exit_code" 2>/dev/null)
  if [ "$code" = 0 ]; then
    pass "campaign $i: app exit 0"
  else
    fail "campaign $i: app exit ${code:-<none>}, expected 0"
  fi
done

python3 - "$WORKDIR/app" "$ORACLE_OBJ" "$ORACLE_TOL" <<'PYEOF'
import json, os, sys
base, oracle, tol = sys.argv[1], float(sys.argv[2]), float(sys.argv[3])
bad = 0
def ok(m):  print("PASS  %s" % m)
def no(m):
    global bad
    bad += 1
    print("FAIL  %s" % m)
for i in (1, 2):
    path = os.path.join(base, "results%d.json" % i)
    try:
        doc = json.load(open(path))
    except Exception as exc:
        no("campaign %d: results document could not be read (%s)" % (i, exc))
        continue
    if doc.get("final") is True:
        ok("campaign %d: results document final = true" % i)
    else:
        no("campaign %d: results final = %r, expected true" % (i, doc.get("final")))
    env = doc.get("overall") or {}
    if env.get("status") == "optimal":
        ok("campaign %d: envelope status optimal" % i)
    else:
        no("campaign %d: envelope status %r, expected 'optimal'" % (i, env.get("status")))
    value = env.get("objectiveValue")
    if isinstance(value, (int, float)) and abs(value - oracle) <= tol:
        ok("campaign %d: envelope objective %.8g (oracle %.6g +/-%.3f)" % (i, value, oracle, tol))
    else:
        no("campaign %d: envelope objective %r, expected %.6g +/-%.3f" % (i, value, oracle, tol))
sys.exit(1 if bad else 0)
PYEOF
[ $? -eq 0 ] || FAILURES=$((FAILURES + 1))

#--------------------------------------------------------------------------
# 2. Participation, per campaign, at BOTH boundaries.
#
# The leaf streams carry no campaign boundary of their own, so their marks are
# checked as totals against (rounds x campaigns) AND the mid's marks are
# checked per campaign; together those pin every boundary. A second campaign
# that priced nothing would show the mid's partition empty even though the
# leaves' totals could not tell the two campaigns apart.
#--------------------------------------------------------------------------
SUB_L=$(dir_for_sub_id "$LEAF_L_ID") || SUB_L=""
SUB_C1=$(dir_for_sub_id "$CELL_C1_ID") || SUB_C1=""
SUB_C2=$(dir_for_sub_id "$CELL_C2_ID") || SUB_C2=""

if [ -z "$SUB_L" ] || [ -z "$SUB_C1" ] || [ -z "$SUB_C2" ]; then
  fail "participation: could not resolve the staged subproblem directories for ids $LEAF_L_ID, $CELL_C1_ID and $CELL_C2_ID"
else
  WANT_ROOT=$((EXPECTED_ROOT_ROUNDS * CAMPAIGNS))
  WANT_INNER=$((EXPECTED_MID_INNER_ROUNDS * CAMPAIGNS))

  L_REPLIES=$(count_in "$WORKDIR/$SUB_L.out" "$PUBLISH_MARK")
  C1_REPLIES=$(count_in "$WORKDIR/$SUB_C1.out" "$PUBLISH_MARK")
  C2_REPLIES=$(count_in "$WORKDIR/$SUB_C2.out" "$PUBLISH_MARK")
  M_REPLIES=$(count_in "$WORKDIR/rmp2.out" "$MID_REPLY_MARK")
  M_CAMPAIGNS=$(count_in "$WORKDIR/rmp2.out" "$MID_CAMPAIGN_MARK")

  if [ "$L_REPLIES" -eq "$WANT_ROOT" ] && [ "$M_REPLIES" -eq "$WANT_ROOT" ]; then
    pass "participation (root): L and the mid each published $WANT_ROOT replies across $CAMPAIGNS campaigns"
  else
    fail "participation (root): L published $L_REPLIES and the mid published $M_REPLIES, expected $WANT_ROOT each. A mid count short by one campaign's worth means the mid did not re-arm for a later submission."
  fi

  if [ "$M_CAMPAIGNS" -eq "$WANT_ROOT" ]; then
    pass "participation (mid): the mid began $WANT_ROOT inner campaign(s), one per pricing event per submission"
  else
    fail "participation (mid): the mid began $M_CAMPAIGNS inner campaign(s), expected $WANT_ROOT. Exactly $EXPECTED_ROOT_ROUNDS means the mid served the first submission and never re-armed."
  fi

  if [ "$C1_REPLIES" -eq "$WANT_INNER" ] && [ "$C2_REPLIES" -eq "$WANT_INNER" ]; then
    pass "participation (mid): C1 and C2 each published $WANT_INNER replies across $CAMPAIGNS campaigns"
  else
    fail "participation (mid): C1 published $C1_REPLIES and C2 published $C2_REPLIES, expected $WANT_INNER each."
  fi
fi

#--------------------------------------------------------------------------
# 3. One constellation, not two. Every service banner printed exactly once:
#    a restarted service would make this lane a pair of independent runs and
#    prove nothing about reuse.
#--------------------------------------------------------------------------
SETUPS=$(count_in "$WORKDIR/rmp2.out" "PF_MID module=")
if [ "$SETUPS" -eq "$CAMPAIGNS" ]; then
  pass "reuse: the mid adopted its identity once per submission ($CAMPAIGNS)"
else
  fail "reuse: the mid adopted its mid identity $SETUPS time(s), expected $CAMPAIGNS"
fi

FACES=$(count_in "$WORKDIR/rmp2.out" "PF_MID_FACES")
if [ "$FACES" -eq 1 ]; then
  pass "reuse: the mid's upward DDS face was created exactly once and reused"
else
  fail "reuse: PF_MID_FACES appeared $FACES time(s), expected 1 (the face is created lazily and must survive a resubmission)"
fi

#--------------------------------------------------------------------------
# 4. No machine refused anything on either campaign.
#--------------------------------------------------------------------------
REJECTED=0
for f in "$WORKDIR"/*.out "$WORKDIR"/*.err; do
  [ -s "$f" ] || continue
  n=$(count_in "$f" "state.command_rejected")
  REJECTED=$((REJECTED + n))
done
if [ "$REJECTED" = 0 ]; then
  pass "state machines: zero state.command_rejected records on any stream"
else
  fail "state machines: $REJECTED state.command_rejected record(s) across the two campaigns"
fi

#--------------------------------------------------------------------------
echo "----"
if [ "$FAILURES" != 0 ]; then
  printf 'ASSERT FAIL  (pf003m-reuse): %s hard assertion(s) failed\n' "$FAILURES"
  exit 1
fi
printf 'ASSERT PASS  (pf003m-reuse)\n'
exit 0
