#!/usr/bin/env bash
#
# assert_nested_degrade.sh <workdir> <substitute|abort>
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# The assertions for the NESTED FAULT MATRIX: pf003m with cell C1
# -- a child of the MID, not of the root -- killed before the solve.
#
#   tests/e2e/run_nested.sh --degrade C1 --degrade-mode pre-solve \
#                           --degrade-policy substitute
#   tests/e2e/run_nested.sh --degrade C1 --degrade-mode pre-solve \
#                           --degrade-policy abort
#
# WHAT A NESTED FAULT ADDS THAT A FLAT ONE CANNOT EXPRESS.
#
# A flat fault lane injects at a child of the ROOT, where one
# policy decision resolves the failure. Here there are TWO, they are taken by
# two different processes, and they are INDEPENDENT:
#
#   1. the MID decides what to do about its missing child C1;
#   2. the ROOT decides what to do about the mid, which is a different question
#      with a different answer available -- the mid may have recovered.
#
# The two variants below hold the injection constant and vary only those
# decisions, which is what makes the pair a matrix rather than two anecdotes.
#
#   substitute  the mid substitutes C1 and answers its parent normally. The
#               root sees a healthy child, the campaign completes, and the
#               oracle still holds because pf003m's stub is complete for C1's
#               block. What must NOT be lost is the record: the substitution
#               happened under M, and the document has to say so at that path.
#               The mid says so ON ITS ANSWER too, so the
#               root's envelope reads pricing mixed; and a campaign that
#               finishes over a stand-in claims no proof of the original
#               problem: status feasible, no bound, the app exits 10 (the
#               checks read that).
#
#   abort       the mid aborts, and the root is configured to abort on the mid.
#               The app exits 9 and the status names the failure by its full
#               path rather than by C1's id alone -- which is the whole point of
#               a path vocabulary, because "subproblem:10048" on its own is
#               indistinguishable from a failure of one of the root's own
#               children.
#
# Exit status: 0 all assertions passed, 1 at least one hard failure, 2 usage.

set -uo pipefail

WORKDIR="${1:-}"
VARIANT="${2:-}"
if [ -z "$WORKDIR" ] || { [ "$VARIANT" != "substitute" ] && [ "$VARIANT" != "abort" ]; }; then
  echo "usage: assert_nested_degrade.sh <workdir> <substitute|abort>" >&2
  exit 2
fi

ORACLE_OBJ=5.0
ORACLE_TOL=0.005

ROOT_RMP_ID=1038
MID_RMP_ID=1048
CELL_C1_ID=10048
# b119 judges the mid's measured wait against its record's own
# window_ms plus this granularity. waited_ms is a difference of the raw clock
# (pf_RawClock, pf_Clock.h: the deadline is on the same clock) truncated to ms
# by duration_cast (pf_RmpService_Solver_Manager.cpp: `waitedMs =`
# `duration_cast<milliseconds>(pf_RawClock::now() - waitStarted)`), and the
# wait's slices, at most pfStopSlice() = 100 ms, never end past the deadline:
# what passes window_ms is the 1 ms truncation step and the last wait_until's
# wake-up (waited_ms=60001 against window_ms=60000, for one).
WAIT_GRANULARITY_MS=10

# The path a failure of the mid's own child must carry by the time it reaches
# the application. The mid prepends its own segment to a failure it OWNS, just
# as it does to one it relays, so an owned and a relayed failure are spelled
# identically -- and neither can be mistaken for a failure of one of the root's
# direct children.
MID_CHILD_PATH="subproblem:${MID_RMP_ID}/subproblem:${CELL_C1_ID}"

FAILURES=0
pass() { printf 'PASS  %s\n' "$*"; }
fail() { printf 'FAIL  %s\n' "$*"; FAILURES=$((FAILURES + 1)); }

count_in() {
  local have
  have=$(grep -acF -- "$2" "$1" 2>/dev/null)
  [ -n "$have" ] || have=0
  printf '%s' "$have"
}

#--------------------------------------------------------------------------
# 1. The app exit code -- the variant's headline.
#--------------------------------------------------------------------------
ACTUAL_EXIT=$(tr -d '[:space:]' < "$WORKDIR/app_exit_code" 2>/dev/null)
if [ "$VARIANT" = "substitute" ]; then
  # 10, not 0 and not 11: the mid priced C1's block on its own copy of it and
  # reports that on its answer, the root's envelope carries it (pricing mixed),
  # and a campaign that finishes over a stand-in claims no proof of the original
  # problem -- status feasible, and pf_App exits 10 as for every unproven
  # answer. Measured: exit 10, feasible 5.0, the substitution at
  # subproblem:1048/subproblem:10048.
  if [ "$ACTUAL_EXIT" = 10 ]; then
    pass "app exit: 10 (the mid priced its missing child's block itself, said so on its answer, and the campaign claims no proof)"
  else
    fail "app exit: $ACTUAL_EXIT, expected 10 (feasible over a stand-in) under the mid's substitute policy"
  fi
else
  if [ "$ACTUAL_EXIT" = 9 ]; then
    pass "app exit: 9 exit_ServiceFailure (the root aborted on the mid, as configured)"
  else
    fail "app exit: $ACTUAL_EXIT, expected 9 under root-side abort"
  fi
fi

#--------------------------------------------------------------------------
# 2. The MID actually noticed. Without this the rest could be true for the
#    wrong reason -- a mid that never priced C1 at all would also produce no
#    reply from it.
#--------------------------------------------------------------------------
if [ ! -f "$WORKDIR/rmp2.out" ]; then
  fail "mid: rmp2.out not found"
else
  if [ "$(count_in "$WORKDIR/rmp2.out" "PF_MID_INNER_BEGIN")" -ge 1 ]; then
    pass "mid: at least one inner campaign began, so C1 was genuinely asked"
  else
    fail "mid: no inner campaign began; the missing reply proves nothing"
  fi
fi

#--------------------------------------------------------------------------
# 3. The variant's own mechanism, at the MID.
#--------------------------------------------------------------------------
if [ "$VARIANT" = "substitute" ]; then
  # PF_MID_SUBSTITUTED is the mid's own narration of a decision it took about
  # its OWN child. It is not the same as the root's substitutedBlocks, and the
  # difference is the whole subject of this lane.
  SUBS_AT_MID=$(count_in "$WORKDIR/rmp2.out" "PF_MID_SUBSTITUTED")
  if [ "$SUBS_AT_MID" -ge 1 ]; then
    pass "mid: substituted its missing child and published a path-scoped record ($SUBS_AT_MID)"
  else
    fail "mid: recorded no substitution; the default policy did not resolve C1"
  fi
else
  ABORT_AT_MID=$(grep -acF -- 'recordAbortEscalation' "$WORKDIR/rmp2.err" 2>/dev/null)
  [ -n "$ABORT_AT_MID" ] || ABORT_AT_MID=0
  if [ "$ABORT_AT_MID" -ge 1 ]; then
    pass "mid: escalated an abort for its missing child"
  else
    fail "mid: recorded no abort escalation under PF_SUBPROB_POLICY_${CELL_C1_ID}=abort"
  fi
fi

#--------------------------------------------------------------------------
# 4. THE PATH. Asserted in both variants, because it is the property the
#    nesting adds and it must hold whichever way the failure is resolved.
#--------------------------------------------------------------------------
PATH_SEEN=0
for stream in "$WORKDIR"/*.out "$WORKDIR"/*.err; do
  [ -f "$stream" ] || continue
  n=$(count_in "$stream" "$MID_CHILD_PATH")
  PATH_SEEN=$((PATH_SEEN + n))
done
if [ "$PATH_SEEN" -ge 1 ]; then
  pass "path: the failure is scoped $MID_CHILD_PATH (the mid prepended its own segment)"
else
  fail "path: no record carried the composed path $MID_CHILD_PATH; a failure under the mid is indistinguishable from one of the root's own children"
fi

#--------------------------------------------------------------------------
# 4b. ONE WAIT, THEN THE MISSED-WINDOW SET. The mid
#     waits for C1 ONCE -- its first inner campaign's window closes
#     (missing=10048, waited_ms up to 60000) or the peer lease marks C1 lost
#     inside it (reason=peer_lost, within the lease) -- and every later inner
#     campaign names C1 at once: waited_ms=0; reason=missed_earlier_window.
#     Waiting the whole window in every inner campaign costs four
#     60 s waits, 245 s. Under abort there is no later inner campaign.
#--------------------------------------------------------------------------
MID_ERR="$WORKDIR/rmp2.err"
if [ ! -f "$MID_ERR" ]; then
  fail "b119: rmp2.err not found at $MID_ERR"
else
  C1_WAITS=$(grep -a 'state.children_ready' "$MID_ERR" | grep -a 'outcome=not_ready' \
             | grep -aE "missing=([0-9]+,)*${CELL_C1_ID}([^0-9]|$)")
  FIRST_WAITS=$(printf '%s\n' "$C1_WAITS" | grep -a -v 'reason=missed_earlier_window' | grep -a -c 'state.children_ready')
  LATER_WAITS=$(printf '%s\n' "$C1_WAITS" | grep -a -c 'reason=missed_earlier_window')
  FIRST_LINE=$(printf '%s\n' "$C1_WAITS" | grep -a -v 'reason=missed_earlier_window' | head -1)
  FIRST_MS=$(printf '%s' "$FIRST_LINE" | grep -a -o 'waited_ms=[0-9]*' | head -1 | cut -d= -f2)
  FIRST_REASON=$(printf '%s' "$FIRST_LINE" | grep -a -o 'reason=[a-z_]*' | head -1 | cut -d= -f2)
  # The window is the same record's window_ms, never a literal.
  FIRST_WINDOW_MS=$(printf '%s' "$FIRST_LINE" | grep -a -o 'window_ms=[0-9]*' | head -1 | cut -d= -f2)
  if [ "$FIRST_WAITS" = 1 ] && [ -n "$FIRST_MS" ] && [ -n "$FIRST_WINDOW_MS" ] \
     && [ "$FIRST_MS" -le $((FIRST_WINDOW_MS + WAIT_GRANULARITY_MS)) ]; then
    pass "b119: the mid waited for C1 ONCE: waited_ms=$FIRST_MS (${FIRST_REASON:-the window}; window_ms=$FIRST_WINDOW_MS, granularity $WAIT_GRANULARITY_MS ms)"
  else
    fail "b119: the mid's records of a wait for C1 number $FIRST_WAITS (expected exactly 1), waited_ms=${FIRST_MS:-?} (expected at most window_ms=${FIRST_WINDOW_MS:-?} + $WAIT_GRANULARITY_MS ms)"
  fi
  if [ "$VARIANT" = "substitute" ]; then
    if [ "$LATER_WAITS" -ge 1 ]; then
      pass "b119: every later inner campaign named C1 at once ($LATER_WAITS record(s) with waited_ms=0; reason=missed_earlier_window)"
    else
      fail "b119: no later inner campaign carried waited_ms=0; reason=missed_earlier_window for C1"
    fi
  else
    pass "b119: under abort the first window ends the campaign ($LATER_WAITS later record(s), none required)"
  fi
  LATER_WAITED=$(printf '%s\n' "$C1_WAITS" | grep -a 'reason=missed_earlier_window' | grep -a -v 'waited_ms=0;' | grep -a -c 'state.children_ready')
  if [ "$LATER_WAITED" -ge 1 ]; then
    fail "b119: $LATER_WAITED missed_earlier_window record(s) waited (not waited_ms=0)"
  fi
fi

#--------------------------------------------------------------------------
# 5. The results document.
#--------------------------------------------------------------------------
RESULTS_JSON="$WORKDIR/app/results.json"
if [ ! -f "$RESULTS_JSON" ]; then
  if [ "$VARIANT" = "abort" ]; then
    pass "results document: not written (the campaign aborted before a final envelope)"
  else
    fail "results document: $RESULTS_JSON was never written"
  fi
else
  pass "results document: present at app/results.json"
  DOC_REPORT=$(python3 - "$RESULTS_JSON" "$ORACLE_OBJ" "$ORACLE_TOL" "$VARIANT" "$MID_CHILD_PATH" <<'PY'
import json, sys

path, oracle, tol = sys.argv[1], float(sys.argv[2]), float(sys.argv[3])
variant, mid_child_path = sys.argv[4], sys.argv[5]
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

overall = doc.get("overall")
if not isinstance(overall, dict):
    if variant == "abort":
        ok("envelope: no 'overall' object (the campaign aborted)")
        sys.exit(0)
    bad("envelope: no 'overall' object")
    sys.exit(1)

provenance = overall.get("provenance") or {}

if variant == "substitute":
    # THE ORACLE STILL HOLDS. pf003m's stub is complete for C1's block, so the
    # mid's local pricing reproduces the column C1 would have returned. That is
    # what makes Substitute sound HERE and is exactly the condition ruling P3
    # attaches to it -- not a general property of substitution.
    value = overall.get("objectiveValue")
    if isinstance(value, (int, float)) and abs(float(value) - oracle) <= tol:
        ok("objective: %.6g (oracle %.6g +/-%.3f; the mid's stub is complete for C1's block)"
           % (float(value), oracle, tol))
    else:
        bad("objective: %r, expected %.6g +/-%.3f" % (value, oracle, tol))

    # THE WORD AND THE BOUND OVER A STAND-IN. The mid priced C1's block on its
    # own copy of it, so the campaign claims no proof of the original problem:
    # status feasible. Every bound the root holds is formed over the mid's
    # model or its answers, so none is the original problem's and none is
    # published: bestBound is null.
    if overall.get("status") == "feasible":
        ok("status: feasible (over a stand-in the campaign claims no proof)")
    else:
        bad("status: %r, expected 'feasible' (a campaign that finishes over a stand-in claims no proof)"
            % overall.get("status"))
    if overall.get("bestBound") is None:
        ok("bestBound: none (no bound held over a stand-in below is the original problem's)")
    else:
        bad("bestBound: %r, expected none over a stand-in below" % overall.get("bestBound"))

    # THE ROOT SEES A HEALTHY CHILD. The mid answered, so from the root's side
    # nothing is substituted -- and that is the honest reading, not a gap: the
    # root's own pricing really is distributed. The record of what happened
    # under the mid lives in the per-node array, at the mid's path.
    if provenance.get("pricing") == "mixed":
        ok("root provenance: pricing = mixed (the mid answered with its substitution on it; notify2 carries it into the root's envelope, DESIGN_FAILURE_POLICY.md: mixed iff substitutedBlocks is non-empty)")
    else:
        bad("root provenance: pricing = %r, expected 'mixed' (the mid's substitution reported upward)" % provenance.get("pricing"))

    # THE SUBSTITUTION LANDS IN THE DOCUMENT AT THE CORRECT PATH.
    #
    # Not in the root's envelope -- the root substituted nothing and must not
    # claim otherwise -- but in the campaign's collected status records, which
    # is the only channel a mid that publishes no envelope of its own can reach
    # the application through. The path is what makes it attributable: spelled
    # "subproblem:10048" alone it would be indistinguishable from a failure of
    # one of the ROOT's own children.
    errors = doc.get("serviceErrors")
    if not isinstance(errors, list) or not errors:
        bad("results document: no serviceErrors; the substitution under the mid left no record")
    else:
        ok("results document: serviceErrors present with %d record(s)" % len(errors))
        matches = [e for e in errors
                   if e.get("scope") == mid_child_path
                   and e.get("code") == "solver.subproblem_substituted"]
        if matches:
            ok("results document: the substitution is recorded at %s (the RIGHT PATH)"
               % mid_child_path)
            entry = matches[0]
            if entry.get("originServiceId") == 10048:
                ok("results document: the substituted child is C1 (service 10048)")
            else:
                bad("results document: originServiceId = %r, expected 10048"
                    % entry.get("originServiceId"))
            if "policy=substitute" in (entry.get("detail") or ""):
                ok("results document: resolved by policy=substitute at the mid")
            else:
                bad("results document: detail %r does not record policy=substitute"
                    % entry.get("detail"))
            if "mechanism=dip_cbc_fallback" in (entry.get("detail") or ""):
                ok("results document: mechanism=dip_cbc_fallback (priced at the MID, not remotely)")
            else:
                bad("results document: detail %r does not record the mechanism"
                    % entry.get("detail"))
        else:
            bad("results document: no substitution record at %s; scopes present: %r"
                % (mid_child_path, [e.get("scope") for e in errors]))
else:
    if overall.get("status") == "error":
        ok("envelope status: error (the root aborted on the mid)")
    else:
        bad("envelope status: %r, expected 'error'" % overall.get("status"))

    errors = overall.get("serviceErrors") or []
    scopes = [e.get("scope") for e in errors]
    if any(s == "subproblem:1048" for s in scopes):
        ok("root serviceErrors: the root's own abort names the mid (subproblem:1048)")
    else:
        bad("root serviceErrors: scopes %r carry no entry for the mid" % scopes)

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

#--------------------------------------------------------------------------
# Verdict
#--------------------------------------------------------------------------
if [ "$FAILURES" -eq 0 ]; then
  echo "ASSERT PASS  (pf003m-degrade-$VARIANT)"
  exit 0
fi
echo "ASSERT FAIL  (pf003m-degrade-$VARIANT): $FAILURES hard assertion(s) failed"
exit 1
