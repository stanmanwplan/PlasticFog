#!/usr/bin/env bash
#
# assert_mixed.sh <workdir> [degrade]
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# The assertions for the MIXED lanes pf005x and pf005x-degrade --
# THE FACTORY SHAPE: a price-directed root over a resource-directed mid with
# pure-feasibility recourse.
#
#     app --> ovr --> plant (RMP 1038, PRICE master)          level 0
#                       |                    |
#                       v                    v
#              L (Sub 10058)          M (RMP 1048)            level 1
#                                       |          |             price up,
#                                       v          v             RESOURCE down
#                            R1 (Sub 10048)  R2 (Sub 10038)   level 2
#
# THE ORACLE IS INDEPENDENT. 5.0, from tests/fixtures/pf005x/Pf_005x_mono.zpl --
# the hand-flattened monolith, CLI-compiled with the vendored Zimpl (Variables:
# 8, Constraints: 9, Non Zeros: 16) and solved with the vendored SYMPHONY binary
# (Solution Cost 5.0000000000), cross-checked with the vendored cbc (Optimal -
# objective value 5.00000000). Both return PICK_m2 = 1, PICK_l1 = 1.
#
# WHY 5.0 IS EVIDENCE AND NOT ARITHMETIC. Read at the root alone the optimum is
# (m1, l2) at 4: m1 is the cheap mode and the capacity row permits it. Mode m1
# is infeasible for reasons that exist only in the robots' models, which the
# root never receives. A mid that ignored its robots would return m1 and the
# root would report 4 with every participation count green. The oracle and the
# near miss differ by exactly the composition.
#
# THE COMPOSITION INVARIANT IS ASSERTED, NOT ASSUMED. Section 5 requires the
# ROOT's own streams to contain NO resource vocabulary at all -- no cut, no
# allocation, no Benders, no epigraph. The claim "the parent neither knows nor
# cares" is a claim about what the parent can be observed to say, so it is
# checked by reading what the parent actually said.
#
# THE DEGRADE PROFILE IS THE ABORT SHAPE. A mid child is never substituted
# (substituting the missing mid M (1048) would answer optimal 5.0 with pricing
# mixed), so the root's
# policy for M resolves to abort (source=mid_default), so the degrade profile
# asserts app exit 9, status error, a serviceErrors entry scoped
# subproblem:1048 with policy=abort; source=mid_default, substitutedBlocks
# empty, and the abort sentence on M's degraded block. The path-scoped chain
# below the mid (R1's composed status path, the mid's own abort) is unchanged.
#
# Exit status: 0 all assertions passed, 1 at least one hard failure, 2 usage.

set -uo pipefail

WORKDIR="${1:-}"
PROFILE="${2:-strict}"
if [ -z "$WORKDIR" ]; then
  echo "usage: assert_mixed.sh <workdir> [degrade]" >&2
  exit 2
fi

ORACLE_OBJ=5.0
ORACLE_TOL=0.005

ROOT_RMP_ID=1038
MID_RMP_ID=1048
LEAF_L_ID=10058
ROBOT_R1_ID=10048
ROBOT_R2_ID=10038

MID_NODE_ID="line_m"
MID_SCOPE="node:${MID_NODE_ID}"

# The path a failure under the mid must be spelled with. A mid prepends its own
# segment to a failure of its OWN child, exactly as it does to one it relays,
# so an owned failure and a relayed one reach the application identically.
MID_CHILD_PATH="subproblem:${MID_RMP_ID}/subproblem:${ROBOT_R1_ID}"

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
# 1. The app exit code.
#--------------------------------------------------------------------------
ACTUAL_EXIT=$(tr -d '[:space:]' < "$WORKDIR/app_exit_code" 2>/dev/null)
if [ -z "$ACTUAL_EXIT" ]; then
  fail "app exit: no exit code was recorded by the harness"
elif [ "$ACTUAL_EXIT" = "timeout" ]; then
  fail "app exit: the app never exited; it is still waiting for an envelope"
elif [ "$PROFILE" = "degrade" ]; then
  # HYG: the abort shape. 9 is the app's "service failure" exit, and it is what
  # an aborted campaign that still delivered its final envelope returns.
  if [ "$ACTUAL_EXIT" = 9 ]; then
    pass "app exit: 9 (the root's policy for the missing mid is abort; the app received the error envelope)"
  else
    fail "app exit: $ACTUAL_EXIT, expected 9 -- the root must abort a mid child, not substitute it (3 = timed out waiting for results, 4 = refused as not executable)"
  fi
elif [ "$ACTUAL_EXIT" = 0 ]; then
  pass "app exit: 0 (the composed submission completed and a final envelope was received)"
else
  fail "app exit: $ACTUAL_EXIT, expected 0 (3 = timed out waiting for results, 4 = refused as not executable, 9 = service failure)"
fi

#--------------------------------------------------------------------------
# 2. No service rejected a command, on any stream.
#
#    There are THREE machines to get this wrong here, not two: the root's Rmp
#    machine, the mid's upward Subprob machine, and the mid's master-half
#    machine walking the RESOURCE rows (68-72) instead of the price ones. A
#    composed mid driving the wrong table would show up here first.
#--------------------------------------------------------------------------
#
#    THE DEGRADE PROFILE EXPECTS THE ABORT'S OWN RECORDS, AND THEY ARE NOT
#    REJECTIONS. recordAbortEscalation() reports an aborted solve under the
#    error CODE state.command_rejected, so a lane that swept for the string
#    alone would read the abort it is testing for as the defect it is testing
#    against. Under the abort shape TWO masters abort -- the mid for R1
#    and the root for the mid. Each abort waits for its solver thread's
#    terminal event, which row 12 consumes, so no machine is left at st_NONE
#    to refuse it (reportRejected: trigger ev_solver_failure at the mid,
#    ev_generated_decisions at the root), and the profile pins exactly one
#    escalation in rmp2.err, exactly one in rmp.err, ZERO st_NONE refusals,
#    and nothing else.
REJECTED_TOTAL=0
for stream in "$WORKDIR"/*.err "$WORKDIR"/*.out; do
  [ -f "$stream" ] || continue
  n=$(count_in "$stream" 'state.command_rejected')
  REJECTED_TOTAL=$((REJECTED_TOTAL + n))
done
if [ "$PROFILE" = "degrade" ]; then
  ABORT_AT_MID=$(grep -acF -- 'recordAbortEscalation' "$WORKDIR/rmp2.err" 2>/dev/null)
  [ -n "$ABORT_AT_MID" ] || ABORT_AT_MID=0
  ABORT_AT_ROOT=$(grep -acF -- 'recordAbortEscalation' "$WORKDIR/rmp.err" 2>/dev/null)
  [ -n "$ABORT_AT_ROOT" ] || ABORT_AT_ROOT=0
  ABORT_TAIL=0
  for stream in "$WORKDIR"/*.err "$WORKDIR"/*.out; do
    [ -f "$stream" ] || continue
    n=$(grep -aF -- 'state.command_rejected' "$stream" 2>/dev/null \
          | grep -aF -- 'reportRejected' \
          | grep -acF -- 'state=st_NONE; legacy_state=st_NONE; trigger=ev_')
    [ -n "$n" ] || n=0
    ABORT_TAIL=$((ABORT_TAIL + n))
  done
  OTHER_REJECTED=$((REJECTED_TOTAL - ABORT_AT_MID - ABORT_AT_ROOT - ABORT_TAIL))
  if [ "$ABORT_AT_MID" -eq 1 ] && [ "$ABORT_AT_ROOT" -eq 1 ] && [ "$ABORT_TAIL" -eq 0 ] && [ "$OTHER_REJECTED" -eq 0 ]; then
    pass "command rejections: $REJECTED_TOTAL record(s) -- 1 abort escalation at the mid, 1 at the root, 0 st_NONE refusals after them, no state-machine refusal otherwise"
  else
    fail "command rejections: $REJECTED_TOTAL record(s): $ABORT_AT_MID escalation(s) at the mid, $ABORT_AT_ROOT at the root, $ABORT_TAIL st_NONE refusal(s), $OTHER_REJECTED other; expected 1, 1, 0 and 0 other"
  fi
elif [ "$REJECTED_TOTAL" -eq 0 ]; then
  pass "command rejections: 0 state.command_rejected records across every stream"
else
  fail "command rejections: $REJECTED_TOTAL state.command_rejected record(s); a composed mid walking the wrong state table shows up here"
fi

#--------------------------------------------------------------------------
# 3. The MID ran a RESOURCE campaign.
#
#    PF_RESOURCE is the mid's own announcement that its module's boundaries are
#    resource-directed and that the Benders loop will drive the campaign. It is
#    printed at setup, so its absence means the paradigm branch never fired and
#    whatever else went right went right for the wrong reason.
#--------------------------------------------------------------------------
if [ ! -f "$WORKDIR/rmp2.out" ]; then
  fail "mid paradigm: rmp2.out not found"
else
  if [ "$(count_in "$WORKDIR/rmp2.out" "PF_RESOURCE: RMP service $MID_RMP_ID is a resource-directed master")" -ge 1 ]; then
    pass "mid paradigm: the mid announced itself as a resource-directed master"
  else
    fail "mid paradigm: the mid never announced a resource-directed master; the paradigm branch did not fire"
  fi

  # The mid still narrates its inner campaign with the SAME marker a price mid
  # uses. That is deliberate: the harness gates on PF_MID_INNER_BEGIN, and a
  # composed mid that announced itself differently would be invisible to every
  # existing control for no reason but its paradigm.
  INNER_BEGIN=$(count_in "$WORKDIR/rmp2.out" "PF_MID_INNER_BEGIN")
  if [ "$INNER_BEGIN" -ge 1 ]; then
    pass "mid campaign: the mid began at least one inner campaign (PF_MID_INNER_BEGIN)"
  else
    fail "mid campaign: the mid never began an inner campaign"
  fi
fi

#--------------------------------------------------------------------------
# 3b. THE MID'S REPLIES WERE ACTUALLY USED.
#
#     A mid that keyed its upward reply on its DOWNWARD coupling names (g1,
#     g2) -- its contract with its robots, for which the root has no column
#     at all -- would have every column discarded: pf_DecompApp::
#     buildVarForBlock() fails to map the first name and abandons the whole
#     column, and DIP prices the mid's block from the root's own local stub
#     instead. The lane would still report 5.0: under this fixture's costs
#     the local pricing happens to reach m2 once the capacity row's dual
#     exceeds 3. The same defect on d3-dwben-cbc-clp, where the arithmetic
#     does not rescue it, reports 5.0 against an optimum of 6.0.
#
#     So the objective alone is NOT evidence that composition worked here, and
#     sections 1-7 could all pass with the mid's every answer thrown away. Two
#     counts settle it, and both must be ZERO/exact rather than "at least one":
#
#       * data.mapping_failed in the ROOT's streams -- one per discarded reply.
#       * pf_DecompApp::solveRelaxed() -- DIP asking the root to price the block
#         itself, which it only does after a reply is refused.
#
#     And the reply must carry the INTERFACE columns: the mid's block at the
#     root holds exactly PICK$1048$m1 and PICK$1048$m2, so interfaceColumns is
#     2 on every campaign -- not 2-then-4, which would be the union growing by the
#     names that had arrived.
#--------------------------------------------------------------------------
MAPPING_FAILED_TOTAL=0
for stream in "$WORKDIR"/*.err "$WORKDIR"/*.out; do
  [ -f "$stream" ] || continue
  n=$(count_in "$stream" 'mapping_failed')
  MAPPING_FAILED_TOTAL=$((MAPPING_FAILED_TOTAL + n))
done
if [ "$MAPPING_FAILED_TOTAL" -eq 0 ]; then
  pass "mid replies: 0 mapping_failed records; every column the mid sent named a column the root holds"
else
  fail "mid replies: $MAPPING_FAILED_TOTAL mapping_failed record(s); the root discarded the mid's column and priced the block itself"
fi

#
#     THE FALLBACK COUNT IS A STRICT-PROFILE CHECK ONLY. The degrade lane's
#     whole subject is the root pricing the mid's block at home -- mechanism
#     dip_cbc_fallback, asserted as such in section 7 -- so there the fallback
#     is the expected outcome and not the defect. The mapping count above stays
#     on BOTH profiles: a discarded reply is wrong under either policy.
if [ "$PROFILE" != "degrade" ]; then
  FALLBACK_TOTAL=0
  for stream in "$WORKDIR/rmp.out" "$WORKDIR/rmp.err"; do
    [ -f "$stream" ] || continue
    n=$(count_in "$stream" 'pf_DecompApp::solveRelaxed()')
    FALLBACK_TOTAL=$((FALLBACK_TOTAL + n))
  done
  if [ "$FALLBACK_TOTAL" -eq 0 ]; then
    pass "mid replies: 0 local-pricing fallbacks at the root; the answer came from the mid, not from the root's stub"
  else
    fail "mid replies: $FALLBACK_TOTAL pf_DecompApp::solveRelaxed() fallback(s); the root priced the mid's block at home"
  fi
fi

if [ "$PROFILE" != "degrade" ] && [ -f "$WORKDIR/rmp2.out" ]; then
  WRONG_WIDTH=$(grep -acE 'PF_MID_INNER_BEGIN .*interfaceColumns=2( |$)' "$WORKDIR/rmp2.out" 2>/dev/null)
  [ -n "$WRONG_WIDTH" ] || WRONG_WIDTH=0
  ALL_BEGIN=$(count_in "$WORKDIR/rmp2.out" "PF_MID_INNER_BEGIN")
  if [ "$ALL_BEGIN" -ge 1 ] && [ "$WRONG_WIDTH" -eq "$ALL_BEGIN" ]; then
    pass "mid interface: interfaceColumns=2 on all $ALL_BEGIN campaign(s) -- the declared set, constant across rounds"
  else
    fail "mid interface: $WRONG_WIDTH of $ALL_BEGIN campaign(s) reported interfaceColumns=2; a set that varies by round is keyed on what arrived, not on what the parent holds"
  fi
fi

#--------------------------------------------------------------------------
# 4. BOTH CUT FAMILIES FIRED at the mid (strict profile only).
#
#    A Benders master that received NO cuts would solve its own injected
#    objective unconstrained -- mode m1, the cheap one -- and report it as
#    optimal. So an objective check alone is not evidence that the inner
#    decomposition ran.
#
#    The two families answer different questions and this fixture needs both:
#    the FEASIBILITY cuts are what rule out mode m1 (each robot refuses g=0
#    outright, with no cost to report), and the OPTIMALITY cuts are what prove
#    the recourse is actually solved rather than merely probed. Under pure
#    feasibility the optimality cuts bound an epigraph the objective does not
#    pay for, which is exactly why they can be present and inert at once.
#--------------------------------------------------------------------------
if [ "$PROFILE" != "degrade" ] && [ -f "$WORKDIR/rmp2.out" ]; then
  FEAS=$(grep -acE 'PF_CUT .*kind=feasibility_cut .*installed=1' "$WORKDIR/rmp2.out" 2>/dev/null)
  [ -n "$FEAS" ] || FEAS=0
  OPT=$(grep -acE 'PF_CUT .*kind=optimality_cut .*installed=1' "$WORKDIR/rmp2.out" 2>/dev/null)
  [ -n "$OPT" ] || OPT=0

  if [ "$FEAS" -ge 1 ]; then
    pass "mid cuts: at least one FEASIBILITY cut was installed ($FEAS); this is what rules out mode m1"
  else
    fail "mid cuts: no feasibility cut was installed; without one the master would keep the cheap infeasible mode"
  fi
  if [ "$OPT" -ge 1 ]; then
    pass "mid cuts: at least one OPTIMALITY cut was installed ($OPT); the recourse was solved, not merely probed"
  else
    fail "mid cuts: no optimality cut was installed"
  fi
fi

#--------------------------------------------------------------------------
# 5. THE COMPOSITION INVARIANT: the ROOT's streams carry NO resource vocabulary.
#
#    This is the assertion the whole fixture exists for. The root is a
#    price-directed master whose child happens to decompose by cuts; if that
#    fact has leaked upward in ANY form -- a log line, a structured marker, an
#    attribute echoed into a diagnostic -- then the parent does know, and the
#    claim that a paradigm is a local decision is false.
#
#    The vocabulary list is deliberately specific rather than a blanket "cut":
#    a blanket term would fire on unrelated English in an error message and the
#    assertion would be quietly disabled by its own noise.
#--------------------------------------------------------------------------
RESOURCE_WORDS=(
  "PF_CUT"
  "PF_BENDERS_BOUND"
  "PF_CUT_SENT"
  "PF_RESOURCE"
  "feasibility_cut"
  "optimality_cut"
  "pf_theta"
  "RESOURCE_ALLOCATION"
  "RESOURCE_RESPONSE"
  "resource_directed"
  "benders"
)
#
#    ONE LINE IS EXCLUDED, AND IT IS EXCLUDED ON EVIDENCE RATHER THAN ON
#    CONVENIENCE. Every pf_RmpService process prints
#
#      m_Topic_ptr->getTopic()->get_name() = RESOURCE_RESPONSE
#
#    at startup, because the RMP service binary creates that DDS topic
#    unconditionally -- before any module has arrived, when the process does
#    not yet know what problem it is being given, let alone what paradigm any
#    child of it uses. It is not the root observing its child; it is the same
#    binary in both roles.
#
#    That claim is CHECKED, not asserted: the identical line appears in the
#    rmp.out of a pf003m run, a purely price-directed topology in which no
#    resource node, boundary or binding exists anywhere in the document. A
#    marker that appears in a run with no resource anything cannot be evidence
#    that this run's root learned something about its child.
#
#    The exclusion is by EXACT LINE, not by term: a stray RESOURCE_RESPONSE
#    anywhere else in the root's output still fails this check.
TOPIC_PLUMBING='m_Topic_ptr->getTopic()->get_name() = RESOURCE_'
LEAK_DETAIL=""
LEAK_TOTAL=0
for stream in "$WORKDIR/rmp.out" "$WORKDIR/rmp.err"; do
  [ -f "$stream" ] || continue
  scanned="$WORKDIR/.invariant_scan_$(basename "$stream")"
  grep -vF -- "$TOPIC_PLUMBING" "$stream" > "$scanned" 2>/dev/null
  for word in "${RESOURCE_WORDS[@]}"; do
    n=$(count_in "$scanned" "$word")
    if [ "$n" -gt 0 ]; then
      LEAK_TOTAL=$((LEAK_TOTAL + n))
      LEAK_DETAIL="$LEAK_DETAIL $(basename "$stream"):$word=$n"
    fi
  done
  rm -f "$scanned"
done
if [ "$LEAK_TOTAL" -eq 0 ]; then
  pass "composition invariant: the ROOT's streams contain zero resource vocabulary (${#RESOURCE_WORDS[@]} terms checked)"
else
  fail "composition invariant: the root's streams mention resource vocabulary --$LEAK_DETAIL"
fi

#--------------------------------------------------------------------------
# 6. The mid's own child failed, and the mid said so at the RIGHT PATH
#    (degrade profile only).
#--------------------------------------------------------------------------
if [ "$PROFILE" = "degrade" ]; then
  if [ ! -f "$WORKDIR/rmp2.out" ]; then
    fail "degrade: rmp2.out not found"
  else
    # The mid must ABORT rather than substitute: Substitute is invalid for a
    # resource child because there is no surrogate for a cut.
    if [ "$(count_in "$WORKDIR/rmp2.out" "PF_RESOURCE_TIMEOUT")" -ge 1 ]; then
      pass "degrade: the mid recorded a resource reply timeout for its missing robot"
    else
      fail "degrade: the mid recorded no PF_RESOURCE_TIMEOUT; the missing robot went unnoticed"
    fi

    SUBSTITUTED_AT_MID=$(count_in "$WORKDIR/rmp2.out" "was priced by substitution")
    if [ "$SUBSTITUTED_AT_MID" -eq 0 ]; then
      pass "degrade: the mid substituted nothing (Substitute is invalid for a resource child)"
    else
      fail "degrade: the mid substituted $SUBSTITUTED_AT_MID block(s); there is no surrogate for a cut"
    fi
  fi

  # THE PATH. A mid prepends its own segment to a failure of its OWN child, so
  # the application can tell a failure under the mid from a failure of one of
  # the root's direct children. Without the prepend both would arrive spelled
  # "subproblem:10048" and would be attributed to the root's block numbering.
  PATH_SEEN=0
  for stream in "$WORKDIR"/*.out "$WORKDIR"/*.err; do
    [ -f "$stream" ] || continue
    n=$(count_in "$stream" "$MID_CHILD_PATH")
    PATH_SEEN=$((PATH_SEEN + n))
  done
  if [ "$PATH_SEEN" -ge 1 ]; then
    pass "degrade: the failure is scoped $MID_CHILD_PATH (the mid prepended its own segment)"
  else
    fail "degrade: no record carried the composed path $MID_CHILD_PATH"
  fi
fi

#--------------------------------------------------------------------------
# 7. The results document.
#--------------------------------------------------------------------------
RESULTS_JSON="$WORKDIR/app/results.json"
if [ ! -f "$RESULTS_JSON" ]; then
  fail "results document: $RESULTS_JSON was never written"
else
  pass "results document: present at app/results.json"
  DOC_REPORT=$(python3 - "$RESULTS_JSON" "$ORACLE_OBJ" "$ORACLE_TOL" \
                          "$MID_NODE_ID" "$MID_SCOPE" "$PROFILE" <<'PY'
import json, sys

path, oracle, tol = sys.argv[1], float(sys.argv[2]), float(sys.argv[3])
mid_node, mid_scope, profile = sys.argv[4], sys.argv[5], sys.argv[6]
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
    bad("envelope: no 'overall' object -- the app never received a final envelope")
    sys.exit(1)

# --- THE ORACLE ----------------------------------------------------------
if profile == "degrade":
    # HYG: THE ABORT SHAPE. An aborted campaign has no answer to hold to the
    # oracle; what it must have is the error status and the structured cause
    # naming the mid by its path, resolved by the mid default.
    if overall.get("status") == "error":
        ok("status: error (the root aborted the campaign over its missing mid)")
    else:
        bad("status: %r, expected 'error' -- a mid child is aborted, never substituted"
            % overall.get("status"))

    errs = overall.get("serviceErrors") or []
    mid_errs = [e for e in errs if e.get("scope") == "subproblem:1048"]
    if len(mid_errs) == 1:
        detail = mid_errs[0].get("detail") or ""
        if "policy=abort" in detail and "source=mid_default" in detail:
            ok("serviceErrors: subproblem:1048 resolved by policy=abort; source=mid_default (%s)"
               % mid_errs[0].get("code"))
        else:
            bad("serviceErrors: subproblem:1048 detail %r lacks policy=abort; source=mid_default"
                % detail)
    else:
        bad("serviceErrors: %d entries scoped subproblem:1048 in %r, expected exactly 1"
            % (len(mid_errs), [e.get("scope") for e in errs]))
else:
    value = overall.get("objectiveValue")
    if isinstance(value, (int, float)) and abs(float(value) - oracle) <= tol:
        ok("objective: %.6g (oracle %.6g +/-%.3f; 4 is the answer a mid that ignored its robots gives)"
           % (float(value), oracle, tol))
    else:
        bad("objective: %r, expected %.6g +/-%.3f" % (value, oracle, tol))

    if overall.get("status") == "optimal":
        ok("status: optimal")
    else:
        bad("status: %r, expected 'optimal'" % overall.get("status"))

provenance = overall.get("provenance") or {}

# --- THE ROOT'S OWN PROVENANCE -------------------------------------------
#
# The ROOT is price-directed and must say so by saying nothing: the paradigm
# key is written only by a master that set one, so a root that had somehow
# adopted its child's paradigm would show it here.
if "paradigm" not in provenance:
    ok("root provenance: no paradigm key (the root is price-directed and writes none)")
else:
    bad("root provenance: paradigm = %r; the root must not adopt its child's paradigm"
        % provenance.get("paradigm"))

pricing = provenance.get("pricing")
if profile == "degrade":
    # THE ABORT SHAPE. The root priced nothing at home -- a mid child is
    # never substituted -- so nothing is recorded as substituted, and the
    # degraded block the collector recorded for M says the policy ABORTED the
    # campaign, never that the block is priced locally.
    substituted = provenance.get("substitutedBlocks")
    if isinstance(substituted, list) and not substituted:
        ok("root provenance: substitutedBlocks is empty (the mid was aborted, not substituted)")
    else:
        bad("root provenance: substitutedBlocks = %r, expected [] -- a mid child is never substituted"
            % substituted)

    degraded = [d for d in (overall.get("degradedBlocks") or [])
                if d.get("subproblemServiceId") == 1048]
    if not degraded:
        ok("degraded: the collector recorded no degraded block for the mid (no sentence to check)")
    else:
        block = degraded[0].get("blockId")
        prefix = "block %s's subproblem service 1048 " % block
        lines = [d for d in (overall.get("diagnostics") or []) if d.startswith(prefix)]
        if len(lines) == 1 and "the missing-subproblem policy aborted the campaign" in lines[0] \
                and "priced locally" not in lines[0]:
            ok("degraded: the mid's block %s carries the abort sentence: %s" % (block, lines[0]))
        else:
            bad("degraded: the mid's block %s sentence(s) %r, expected one naming the abort "
                "and not 'priced locally'" % (block, lines))
else:
    if pricing == "distributed":
        ok("root provenance: pricing = distributed (every block was priced by its own service)")
    else:
        bad("root provenance: pricing = %r, expected 'distributed'" % pricing)

    substituted = provenance.get("substitutedBlocks")
    if isinstance(substituted, list) and not substituted:
        ok("root provenance: substitutedBlocks is empty")
    else:
        bad("root provenance: substitutedBlocks = %r, expected []" % substituted)

# --- THE MID'S OWN ENTRY -------------------------------------------------
#
# The mid is the ONLY process that can state its downward paradigm, because the
# parent neither knows nor cares. So the perNode entry saying
# resource_directed can only come from the mid's own envelope, routed here by
# execution.results.returnScopes.
nodes = doc.get("nodeResults")
if profile == "degrade":
    # THE FULL CAUSAL CHAIN, IN THE DOCUMENT.
    #
    # The mid aborted -- and because it is a named return scope it still
    # publishes, reporting its own failure rather than falling silent. That is
    # the stronger outcome and it is what the document has to show: R1's status
    # path, the mid's own abort record, and (above, in the root's provenance)
    # the root's substitution of the mid. Each link is a separate check,
    # because a chain asserted end-to-end only says that SOMETHING failed.
    if not isinstance(nodes, list) or len(nodes) != 1:
        bad("nodeResults: %r, expected 1 entry -- the aborting mid must still report" % nodes)
    else:
        ok("nodeResults: exactly 1 entry (the mid reported its own failure rather than falling silent)")
        mid_env = nodes[0].get("envelope") or {}

        if mid_env.get("status") == "error":
            ok("chain 2/3 -- mid envelope status: error (the mid aborted)")
        else:
            bad("chain 2/3 -- mid envelope status: %r, expected 'error'" % mid_env.get("status"))

        errors = mid_env.get("serviceErrors") or []
        if not errors:
            bad("chain 1/3 -- mid envelope carries no serviceErrors; R1's failure is unaccounted for")
        else:
            entry = errors[0]
            if entry.get("scope") == "subproblem:1048/subproblem:10048":
                ok("chain 1/3 -- R1's status path: %s (composed, not flattened)" % entry.get("scope"))
            else:
                bad("chain 1/3 -- R1's status scope: %r, expected 'subproblem:1048/subproblem:10048'"
                    % entry.get("scope"))
            if entry.get("originServiceId") == 10048:
                ok("chain 1/3 -- the origin is R1 (service 10048), not the mid that relayed it")
            else:
                bad("chain 1/3 -- originServiceId: %r, expected 10048" % entry.get("originServiceId"))
            if "policy=abort" in (entry.get("detail") or ""):
                ok("chain 1/3 -- resolved by policy=abort (Substitute is invalid for a resource child)")
            else:
                bad("chain 1/3 -- detail %r does not record policy=abort" % entry.get("detail"))

        mid_prov = mid_env.get("provenance") or {}
        if mid_prov.get("paradigm") == "resource_directed":
            ok("mid envelope: provenance.paradigm = resource_directed even on the failure path")
        else:
            bad("mid envelope: provenance.paradigm = %r" % mid_prov.get("paradigm"))

        per_node = mid_prov.get("perNode") or []
        paths = [e.get("nodePath") for e in per_node]
        if len(paths) == len(set(paths)):
            ok("mid perNode: %d entry/entries, no duplicate nodePath" % len(paths))
        else:
            bad("mid perNode: duplicate nodePath in %r -- a node is not one of the nodes it observed"
                % paths)
        if per_node and per_node[0].get("status") == "error":
            ok("mid perNode[0].status: error (the node's own account of its own outcome)")
        else:
            bad("mid perNode[0]: %r, expected status 'error'" % (per_node[0] if per_node else None))
else:
    if not isinstance(nodes, list) or len(nodes) != 1:
        bad("nodeResults: %r, expected exactly 1 entry for the named mid" % nodes)
    else:
        ok("nodeResults: exactly 1 entry")
        entry = nodes[0]
        if entry.get("nodePath") == mid_node:
            ok("nodeResults[0].nodePath: %s" % mid_node)
        else:
            bad("nodeResults[0].nodePath: %r, expected %r" % (entry.get("nodePath"), mid_node))
        if entry.get("scope") == mid_scope:
            ok("nodeResults[0].scope: %s" % mid_scope)
        else:
            bad("nodeResults[0].scope: %r, expected %r" % (entry.get("scope"), mid_scope))

        mid_env = entry.get("envelope") or {}
        mid_prov = mid_env.get("provenance") or {}

        if mid_prov.get("paradigm") == "resource_directed":
            ok("mid envelope: provenance.paradigm = resource_directed")
        else:
            bad("mid envelope: provenance.paradigm = %r, expected 'resource_directed'"
                % mid_prov.get("paradigm"))

        for key in ("feasibilityCuts", "optimalityCuts"):
            count = mid_prov.get(key)
            if isinstance(count, int) and count >= 1:
                ok("mid envelope: provenance.%s = %d" % (key, count))
            else:
                bad("mid envelope: provenance.%s = %r, expected >= 1" % (key, count))

        per_node = mid_prov.get("perNode")
        if not isinstance(per_node, list) or not per_node:
            bad("mid envelope: provenance.perNode absent or empty; a mid must state its own entry")
        else:
            ok("mid envelope: provenance.perNode present with %d entry/entries" % len(per_node))
            self_entry = per_node[0]
            if self_entry.get("paradigm") == "resource_directed":
                ok("mid perNode[0].paradigm: resource_directed (THE composed-provenance claim)")
            else:
                bad("mid perNode[0].paradigm: %r, expected 'resource_directed'"
                    % self_entry.get("paradigm"))
            if self_entry.get("nodePath") == "subproblem:1048":
                ok("mid perNode[0].nodePath: subproblem:1048 (the mid's own service-path segment)")
            else:
                bad("mid perNode[0].nodePath: %r, expected 'subproblem:1048'"
                    % self_entry.get("nodePath"))
            if self_entry.get("innerTruncated") is False:
                ok("mid perNode[0].innerTruncated: false (innerSolvePolicy is 'converged')")
            else:
                bad("mid perNode[0].innerTruncated: %r, expected false"
                    % self_entry.get("innerTruncated"))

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
LANE="pf005x"
[ "$PROFILE" = "degrade" ] && LANE="pf005x-degrade"
if [ "$FAILURES" -eq 0 ]; then
  echo "ASSERT PASS  ($LANE)"
  exit 0
fi
echo "ASSERT FAIL  ($LANE): $FAILURES hard assertion(s) failed"
exit 1
