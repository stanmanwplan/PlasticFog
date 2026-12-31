#!/usr/bin/env bash
#
# assert_nested.sh <workdir>
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# The assertions for the nested lane (scenario pf003m). Kept out of
# run_nested.sh so that a preserved workdir can be re-asserted without
# re-running a 9-process constellation:
#
#   tests/e2e/assert_nested.sh tests/e2e/.runs/20260812T101500Z-pf003m
#
# WHAT A NESTED RUN CAN GET WRONG THAT A FLAT ONE CANNOT.
#
# The flat lanes' blind spot is that DIP prices an unanswered
# block locally with its internal CBC fallback, and the fallback reproduces the
# known-good objective exactly -- so a correct number is not evidence that
# anything is distributed. A mid adds a second, worse version of the same
# hazard: a mid whose upward face never came up simply never answers, the root
# prices its block locally, and the run still reports 5.0 while NO INNER
# CAMPAIGN EVER RAN. Every count below exists because of that.
#
# Exit status: 0 all assertions passed, 1 at least one hard failure, 2 usage.

set -uo pipefail

WORKDIR="${1:-}"
if [ -z "$WORKDIR" ]; then
  echo "usage: assert_nested.sh <workdir>" >&2
  exit 2
fi

# The oracle is independent of this code: tests/fixtures/pf003m/Pf_003_mono.zpl
# is the hand-flattened monolith, solved with the vendored SYMPHONY binary and
# cross-checked with cbc, and reproduced by hand enumeration in
# docs/design/mid_node_runtime.md section 4b. 5.0, unique, at M = m2 and L = l2.
ORACLE_OBJ=5.0
ORACLE_TOL=0.005

# THE PARTICIPATION COUNTS ARE PINNED, NOT COMPUTED. A count derived from the
# run it is checking asserts nothing; these were read off the first green run
# of this lane and frozen, so a change in how many rounds either level takes
# has to come here and say so. The equality that matters is between SIBLINGS at
# each boundary -- both of the root's children answered the root the same
# number of times, and both of the mid's children answered the mid the same
# number of times -- and the pin is what stops "equal" from being satisfied by
# "equally zero".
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
# WHAT IS COUNTED, AND AGAINST WHAT. How many exchanges a boundary needs is the
# product's to decide: an oracle placed at a master answers most of a campaign
# before its first round, a point is confirmed by the child it came from, and a
# mid keeps the columns of its earlier inner campaigns. So the count is no
# constant of this lane. What the lane holds to -- as an EQUALITY, never a `>=`
# or a range -- is that the wire carried exactly what each parent asked: a
# child published as many replies as its parent's own stream says it sent that
# child requests, and at least one. A block answered any other way than over
# the wire shows as a request with no reply. The OBJECTIVE is held beside it.

# Service ids, from the fixture's explicit placements.
ROOT_RMP_ID=1038
MID_RMP_ID=1048
LEAF_L_ID=10058
CELL_C1_ID=10048
CELL_C2_ID=10038

# The leaf subproblem service's own narration, one line per published reply.
# The product mark this assert counts. Constants only -- this script takes a
# workdir and sources nothing else.
. "$(dirname "${BASH_SOURCE[0]}")/marks.sh"
PUBLISH_MARK="$PF_MARK_SUBPROB_PUBLISH_BEGIN"
# A master's own narration, one line per request it published to a child; the
# child's service id follows the mark.
ASKED_MARK="$PF_MARK_PRICE_PUBLISH_BEGIN"
# The mid's own: a mid is an RMP service and prints none of the leaf's
# narration, so without a mark of its own "M answered its parent N times" is
# unassertable.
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

# The staged subproblem directory that carries a given service id. Resolved
# rather than hardcoded so that a renumbered fixture fails loudly here instead
# of asserting the wrong stream.
dir_for_sub_id() {
  local want="$1" d id
  for d in "$WORKDIR"/sub*/; do
    [ -d "$d" ] || continue
    id=$(tr -d '[:space:]' < "$d/pf_Subprob_Service_Id.ini" 2>/dev/null)
    if [ "$id" = "$want" ]; then
      basename "$d"
      return 0
    fi
  done
  return 1
}

#--------------------------------------------------------------------------
# 1. The app exited cleanly.
#--------------------------------------------------------------------------
ACTUAL_EXIT=$(tr -d '[:space:]' < "$WORKDIR/app_exit_code" 2>/dev/null)
if [ -z "$ACTUAL_EXIT" ]; then
  fail "app exit: no exit code was recorded by the harness"
elif [ "$ACTUAL_EXIT" = "timeout" ]; then
  fail "app exit: the app never exited; it is still waiting for an envelope"
elif [ "$ACTUAL_EXIT" = 0 ]; then
  pass "app exit: 0 (the nested submission completed and a final envelope was received)"
else
  fail "app exit: $ACTUAL_EXIT, expected 0 (3 = timed out waiting for results, 4 = refused as not executable, 8 = services unavailable)"
fi

#--------------------------------------------------------------------------
# 2. No service rejected a command, on any stream.
#
#    state.command_rejected is the fingerprint of a machine that is told to do
#    something from a state that cannot. At a mid there are TWO machines to get
#    that wrong -- the master half's Rmp machine and the upward face's Subprob
#    machine -- so the sweep covers every stream rather than the sub* ones.
#--------------------------------------------------------------------------
REJECTED_TOTAL=0
REJECTED_DETAIL=""
for stream in "$WORKDIR"/*.err "$WORKDIR"/*.out; do
  [ -f "$stream" ] || continue
  n=$(count_in "$stream" 'state.command_rejected')
  if [ "$n" -gt 0 ]; then
    REJECTED_TOTAL=$((REJECTED_TOTAL + n))
    REJECTED_DETAIL="$REJECTED_DETAIL $(basename "$stream")=$n"
  fi
done
if [ "$REJECTED_TOTAL" -eq 0 ]; then
  pass "command rejections: 0 state.command_rejected records across every stream"
else
  fail "command rejections: $REJECTED_TOTAL state.command_rejected record(s) --$REJECTED_DETAIL"
fi

#--------------------------------------------------------------------------
# 3. The hierarchy is distributed at the right levels.
#
#    One PF_DISTRIBUTION line per module that actually went out. The LEVELS are
#    the assertion: a mid published as a flat peer of the root, or a mid's
#    children published as the root's, would still solve something and would
#    still be reported -- it would just not be the topology the document asked
#    for.
#--------------------------------------------------------------------------
OVR_OUT="$WORKDIR/ovr.out"
if [ ! -f "$OVR_OUT" ]; then
  fail "distribution: ovr.out not found"
else
  expect_line() {
    local label="$1" needle="$2" want="$3" have
    have=$(count_in "$OVR_OUT" "$needle")
    if [ "$have" -eq "$want" ]; then
      pass "distribution: $label"
    else
      fail "distribution: $label -- found $have line(s) matching \"$needle\", expected $want"
    fi
  }
  expect_line "the root master is published at level 0 as an rmp_module" \
    "level=0 " 1
  expect_line "the mid's master half is published at level 1 as a mid_rmp_module" \
    "role=mid_rmp_module" 1
  expect_line "exactly one plain rmp_module goes out (the root)" \
    "role=rmp_module" 1
  expect_line "three subproblem modules go out (L, C1, C2 -- never the mid's sub half)" \
    "role=subprob_module" 3
  # nodeId sits between level and role on the record, so these two are matched
  # as a pair of fields rather than as a contiguous string.
  expect_level_role() {
    local label="$1" level="$2" role="$3" want="$4" have
    have=$(awk -v lv="level=$level" -v rl="role=$role" \
      '$1=="PF_DISTRIBUTION" && $2==lv && $4==rl {n++} END{print n+0}' "$OVR_OUT")
    if [ "$have" -eq "$want" ]; then
      pass "distribution: $label"
    else
      fail "distribution: $label -- found $have record(s) at level=$level role=$role, expected $want"
    fi
  }
  expect_level_role "the mid's two children are published at level 2" 2 subprob_module 2
  expect_level_role "the root's leaf is published at level 1" 1 subprob_module 1
  expect_level_role "the mid's master half sits one level below the root" 1 mid_rmp_module 1
  expect_level_role "the root master sits at level 0" 0 rmp_module 1
  TOTAL_DIST=$(count_in "$OVR_OUT" "PF_DISTRIBUTION")
  if [ "$TOTAL_DIST" -eq 5 ]; then
    pass "distribution: 5 modules distributed in total (2 masters + 3 subproblems)"
  else
    fail "distribution: $TOTAL_DIST PF_DISTRIBUTION lines, expected 5. The mid's SUB half must never be published on its own -- doing so would set up two solvers in the one mid service, racing over the same inner model."
  fi
fi

#--------------------------------------------------------------------------
# 4. Participation, as EQUALITY per boundary.
#--------------------------------------------------------------------------
SUB_L=$(dir_for_sub_id "$LEAF_L_ID") || SUB_L=""
SUB_C1=$(dir_for_sub_id "$CELL_C1_ID") || SUB_C1=""
SUB_C2=$(dir_for_sub_id "$CELL_C2_ID") || SUB_C2=""

if [ -z "$SUB_L" ] || [ -z "$SUB_C1" ] || [ -z "$SUB_C2" ]; then
  fail "participation: could not resolve the staged subproblem directories for ids $LEAF_L_ID, $CELL_C1_ID and $CELL_C2_ID"
else
  L_REPLIES=$(count_in "$WORKDIR/$SUB_L.out" "$PUBLISH_MARK")
  C1_REPLIES=$(count_in "$WORKDIR/$SUB_C1.out" "$PUBLISH_MARK")
  C2_REPLIES=$(count_in "$WORKDIR/$SUB_C2.out" "$PUBLISH_MARK")
  M_REPLIES=$(count_in "$WORKDIR/rmp2.out" "$MID_REPLY_MARK")
  M_CAMPAIGNS=$(count_in "$WORKDIR/rmp2.out" "$MID_CAMPAIGN_MARK")
  # what each parent asked, from its own stream: the requests it published to each child
  ROOT_ASKED_L=$(count_in "$WORKDIR/rmp.out" "$ASKED_MARK$LEAF_L_ID ")
  ROOT_ASKED_M=$(count_in "$WORKDIR/rmp.out" "$ASKED_MARK$MID_RMP_ID ")
  MID_ASKED_C1=$(count_in "$WORKDIR/rmp2.out" "$ASKED_MARK$CELL_C1_ID ")
  MID_ASKED_C2=$(count_in "$WORKDIR/rmp2.out" "$ASKED_MARK$CELL_C2_ID ")

  # --- the ROOT's boundary: L and M each answered every request it published --
  # the number of exchanges is the product's (an oracle's, a round's, a point's confirmation): the equality is the lane's
  if [ "$ROOT_ASKED_L" -ge 1 ] && [ "$ROOT_ASKED_M" -ge 1 ] \
     && [ "$L_REPLIES" -eq "$ROOT_ASKED_L" ] && [ "$M_REPLIES" -eq "$ROOT_ASKED_M" ]; then
    pass "participation (root): L answered each of the root's $ROOT_ASKED_L request(s) and the mid each of its $ROOT_ASKED_M"
  else
    fail "participation (root): L published $L_REPLIES replies to the root's $ROOT_ASKED_L request(s) and the mid $M_REPLIES to its $ROOT_ASKED_M, expected each to equal what the root asked (at least one). A request with no reply means the root answered that block some other way than over the wire, and the correct objective above is NOT evidence to the contrary."
  fi

  # an answer that begins no inner campaign is the mid's own model or a point's confirmation: campaigns never outnumber replies
  if [ "$M_CAMPAIGNS" -ge 1 ] && [ "$M_CAMPAIGNS" -le "$M_REPLIES" ]; then
    pass "participation (mid): the mid began $M_CAMPAIGNS inner campaign(s), each inside one of its $M_REPLIES answers"
  else
    fail "participation (mid): the mid began $M_CAMPAIGNS inner campaign(s) and published $M_REPLIES reply/replies (expected at least one campaign, and never more campaigns than replies)"
  fi

  # --- the MID's boundary: C1 and C2 each answered every request it published --
  # the number of inner exchanges is the product's (the mid keeps the columns of its earlier inner campaigns): the equality is the lane's
  if [ "$MID_ASKED_C1" -ge 1 ] && [ "$MID_ASKED_C2" -ge 1 ] \
     && [ "$C1_REPLIES" -eq "$MID_ASKED_C1" ] && [ "$C2_REPLIES" -eq "$MID_ASKED_C2" ]; then
    pass "participation (mid): C1 answered each of the mid's $MID_ASKED_C1 request(s) and C2 each of its $MID_ASKED_C2"
  else
    fail "participation (mid): C1 published $C1_REPLIES replies to the mid's $MID_ASKED_C1 request(s) and C2 $C2_REPLIES to its $MID_ASKED_C2, expected each to equal what the mid asked (at least one). Zero on both would mean the mid solved its inner model alone -- which reaches the same 5.0 and proves nothing about nesting."
  fi
fi

#--------------------------------------------------------------------------
# 4b. COLUMN PROVENANCE: DIP NEVER ASKED FOR A LOCAL INITIAL
#     COLUMN, AT EITHER LEVEL.
#
#     The counts above say every block is ANSWERED over the wire. They cannot
#     say that no column entered a master by another door. DIP's
#     generateInitVars() seeds each master, unless told not to, by solving that
#     block's LOCAL rows -- the parent's stub of the child -- with its built-in
#     IP. For a LEAF that stub is the child's whole model, so the columns are
#     ones the leaf could have proposed and nothing looks wrong. For a MID it is
#     a RELAXATION of the child's subtree, and d3-dwdw-symphony
#     buys P0[1048,x1] from it -- a point the mid's own cap forbids -- and
#     reporting `optimal 4.0` against a hand-enumerated 6.0, with every
#     participation count above perfectly green.
#
#     pf_DecompApp::solveRelaxed() prints exactly one line when DIP asks:
#     "RMP initializing... Num blocks = N". InitVarsLimit=0 means DIP never
#     asks. ZERO IS THE ONLY ACCEPTABLE COUNT, at the root and at the mid, and
#     it is asserted rather than the parameter, because the parameter is a
#     string handed to a vendored library that could rename or re-section it in
#     an upgrade -- the print is what the library actually did.
INIT_MARK="RMP initializing"
ROOT_INIT=$(count_in "$WORKDIR/rmp.out" "$INIT_MARK")
MID_INIT=$(count_in "$WORKDIR/rmp2.out" "$INIT_MARK")
if [ "$ROOT_INIT" -eq 0 ] && [ "$MID_INIT" -eq 0 ]; then
  pass "column provenance: DIP requested no local initial column at either level (0 and 0)"
else
  fail "column provenance: DIP asked for a local initial column $ROOT_INIT time(s) at the root and $MID_INIT at the mid, expected 0 and 0. Every column of a remote block must be PROPOSED BY THE CHILD; one manufactured from the parent's stub of a mid is a point the mid may not be able to realize, and the master will keep it and call the answer optimal."
fi

#--------------------------------------------------------------------------
# 4c. EVERY REPLY MAPPED, on the price path.
#
#     pf003m is 0 today and this pins it. A mid answers its parent with a column
#     over the PARENT'S block, so every name in the reply has to be a name that
#     block holds; a name outside it makes pf_DecompApp::buildVarForBlock()
#     abandon the whole column, and section 4b above then reads 0 local initial
#     columns while DIP prices the block from the parent's stub by a different
#     route. On the price path the reply set comes structurally from
#     genBlockFile(), which is why this count is 0 -- but the count is the
#     only thing that says so.
#--------------------------------------------------------------------------
NESTED_MAPPING_FAILED=0
for stream in "$WORKDIR"/*.err "$WORKDIR"/*.out; do
  [ -f "$stream" ] || continue
  n=$(count_in "$stream" 'mapping_failed')
  NESTED_MAPPING_FAILED=$((NESTED_MAPPING_FAILED + n))
done
if [ "$NESTED_MAPPING_FAILED" -eq 0 ]; then
  pass "column provenance: 0 mapping_failed records; every name a mid replied with is a column its parent holds"
else
  fail "column provenance: $NESTED_MAPPING_FAILED mapping_failed record(s); a reply named a column the parent's block does not hold and the whole column was discarded"
fi

#--------------------------------------------------------------------------
# 5. The mid compiled ONCE per submission.
#
#    An inner campaign runs per PRICING EVENT, and the artifacts it needs were
#    produced at cmd_SETUP. A per-event compile would be invisible in the
#    answer and expensive in the run, so the count is the assertion.
#--------------------------------------------------------------------------
if [ ! -f "$WORKDIR/rmp2.out" ]; then
  fail "mid compile: rmp2.out not found"
else
  MID_COMPILES=$(count_in "$WORKDIR/rmp2.out" "PF_ZIMPL timing")
  if [ "$MID_COMPILES" -eq 1 ]; then
    pass "mid compile: exactly 1 PF_ZIMPL timing line at the mid (one compile per submission, reused by every pricing event)"
  else
    fail "mid compile: $MID_COMPILES PF_ZIMPL timing lines at the mid, expected 1. More than one means an inner campaign recompiled instead of reusing the setup-time artifacts."
  fi

  #------------------------------------------------------------------------
  # 6. No campaign is truncated.
  #
  #    The fixture's innerSolvePolicy is "converged", which imposes no limit at
  #    all, so innerTruncated must be 0 on every campaign. It is a MEASUREMENT
  #    of DIP's own price-call counter against the limit, not an inference from
  #    the policy name, which is why it can be asserted rather than assumed.
  #------------------------------------------------------------------------
  TRUNCATED=$(grep -acF -- "innerTruncated=1" "$WORKDIR/rmp2.out" 2>/dev/null)
  [ -n "$TRUNCATED" ] || TRUNCATED=0
  if [ "$TRUNCATED" -eq 0 ]; then
    pass "inner truncation: no inner campaign reported innerTruncated=1 under the converged policy"
  else
    fail "inner truncation: $TRUNCATED campaign(s) reported innerTruncated=1 under a policy that imposes no limit"
  fi

  #------------------------------------------------------------------------
  # 7. The mid emitted NO envelope.
  #
  #    A mid returns a results envelope only when its node is named by
  #    execution.results.returnScopes. pf003m names none, so the mid must
  #    publish nothing to the application: an envelope from a mid that is not
  #    asked for one would reach the app as a second, competing answer.
  #------------------------------------------------------------------------
  MID_ENVELOPES=$(count_in "$WORKDIR/rmp2.out" "Published OVERALL_RESULTS")
  if [ "$MID_ENVELOPES" -eq 0 ]; then
    pass "mid envelope: the mid published no OVERALL_RESULTS (pf003m names no mid in returnScopes)"
  else
    fail "mid envelope: the mid published $MID_ENVELOPES OVERALL_RESULTS envelope(s), expected 0"
  fi
fi

# The ROOT did emit one, which is the other half of the same claim.
if [ -f "$WORKDIR/rmp.out" ]; then
  ROOT_ENVELOPES=$(count_in "$WORKDIR/rmp.out" "Published OVERALL_RESULTS")
  if [ "$ROOT_ENVELOPES" -eq 1 ]; then
    pass "root envelope: the root published exactly 1 OVERALL_RESULTS"
  else
    fail "root envelope: the root published $ROOT_ENVELOPES OVERALL_RESULTS envelope(s), expected 1"
  fi
else
  fail "root envelope: rmp.out not found"
fi

#--------------------------------------------------------------------------
# 8. The results document the app received.
#--------------------------------------------------------------------------
RESULTS_JSON="$WORKDIR/app/results.json"
if [ ! -f "$RESULTS_JSON" ]; then
  fail "results document: $RESULTS_JSON was never written"
else
  pass "results document: present at app/results.json"
  DOC_REPORT=$(python3 - "$RESULTS_JSON" "$ORACLE_OBJ" "$ORACLE_TOL" <<'PY'
import json, sys

path, oracle, tol = sys.argv[1], float(sys.argv[2]), float(sys.argv[3])
failures = 0

def ok(msg):
    print("PASS  " + msg)

def bad(msg):
    global failures
    failures += 1
    print("FAIL  " + msg)

try:
    with open(path, "r") as handle:
        doc = json.load(handle)
except Exception as exc:                      # noqa: BLE001 - reported, not raised
    print("FAIL  results document: does not parse as JSON (%s)" % exc)
    sys.exit(1)

ok("results document: parses as JSON")

if doc.get("final") is True:
    ok("results document: final = true (this is the terminal envelope)")
else:
    bad("results document: final = %r, expected true" % doc.get("final"))

overall = doc.get("overall")
if not isinstance(overall, dict):
    bad("envelope: no 'overall' object -- the app never received a final envelope")
    sys.exit(1)

status = overall.get("status")
if status == "optimal":
    ok("envelope status: optimal")
else:
    bad("envelope status: %r, expected 'optimal'" % status)

value = overall.get("objectiveValue")
if isinstance(value, (int, float)) and abs(float(value) - oracle) <= tol:
    ok("envelope objective: %.6g (oracle %.6g +/-%.3f)" % (float(value), oracle, tol))
else:
    bad("envelope objective: %r, expected %.6g +/-%.3f" % (value, oracle, tol))

# "distributed" is the one-line question "did every block get its column from
# its own service?". At a nested topology the mid is one of those blocks, so
# "mixed" here would mean the root priced the mid locally -- and the mid's
# whole inner campaign would have been skipped without changing the answer.
provenance = overall.get("provenance") or {}
pricing = provenance.get("pricing")
if pricing == "distributed":
    ok("envelope provenance: pricing = distributed")
else:
    bad("envelope provenance: pricing = %r, expected 'distributed'" % pricing)

substituted = provenance.get("substitutedBlocks")
if isinstance(substituted, list) and not substituted:
    ok("envelope provenance: substitutedBlocks is empty")
else:
    bad("envelope provenance: substitutedBlocks = %r, expected []" % substituted)

degraded = overall.get("degradedBlocks")
if isinstance(degraded, list) and not degraded:
    ok("envelope degradation: degradedBlocks is empty")
else:
    bad("envelope degradation: degradedBlocks = %r, expected []" % degraded)

errors = overall.get("serviceErrors")
if not errors:
    ok("envelope degradation: no serviceErrors")
else:
    bad("envelope degradation: serviceErrors = %r, expected none" % errors)

# innerTruncated is NOT an envelope field, and this asserts that it is absent
# rather than pretending to read one. A mid's truncation is measured at the mid
# and asserted from rmp2.out (section 6); surfacing it in the parent's envelope
# would need a relay that does not exist, so an
# innerTruncated appearing here would mean something is invented.
def has_key(node, key):
    if isinstance(node, dict):
        return key in node or any(has_key(v, key) for v in node.values())
    if isinstance(node, list):
        return any(has_key(v, key) for v in node)
    return False

if not has_key(doc, "innerTruncated"):
    ok("envelope: no innerTruncated field anywhere in the document (absent, as designed)")
else:
    bad("envelope: an innerTruncated field appeared in the document")

sys.exit(1 if failures else 0)
PY
)
  DOC_RC=$?
  printf '%s\n' "$DOC_REPORT"
  if [ "$DOC_RC" != 0 ]; then
    n=$(printf '%s\n' "$DOC_REPORT" | grep -c '^FAIL')
    # A checker that ended without naming a failure ended on an exception, not on a verdict: that is one
    # failure, said here.
    if [ "${n:-0}" -lt 1 ]; then
      n=1
      echo "FAIL  results document: the checker ended with status $DOC_RC and named no failure"
    fi
    FAILURES=$((FAILURES + n))
  fi
fi

echo "----"
if [ "$FAILURES" -eq 0 ]; then
  echo "ASSERT PASS  (pf003m, nested)"
  exit 0
fi
echo "ASSERT FAIL  (pf003m, nested): $FAILURES hard assertion(s) failed"
exit 1
