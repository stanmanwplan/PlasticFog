#!/usr/bin/env bash
#
# assert_pfe_cuopt_refusal.sh -- the pfe-cuopt-refusal assertions.
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# Usage:
#   assert_pfe_cuopt_refusal.sh <workdir>
#
# WHAT THIS LANE ASSERTS, AND WHY IT IS TWO BRANCHES AND NOT ONE.
#
# Two inventory entries -- `engine cuopt` and `kind
# gpu` -- are CONDITIONAL refusals, not UNCONDITIONAL ones. A conditional has
# two legitimate answers, and this lane owns the refusing side of the pair
# end to end, through the real pf_App binary rather than through a unit
# harness.
#
# BRANCH 1 -- EXECUTABILITY. A document binding engine 'cuopt' at a LEGAL role
# (priceSubproblem) under PF_CUOPT_FORCE_UNAVAILABLE=1. It must be refused with
# exit 4, and the refusal must NAME the probe outcome: `lib_missing`. A refusal
# that said only "unavailable" would make a missing driver, a typo'd symbol
# name and an absent GPU indistinguishable to whoever reads it.
#
# BRANCH 2 -- ROLE. The same engine at a resourceMaster, WITH THE STUB
# AVAILABLE and the probe reporting ok. It must STILL be refused, through the
# standing solver.engine_role_incompatible code. This is the ordering
# rule as an executable claim: the role check fires FIRST, and a legal role
# only then gates on the probe. If the probe were consulted first, this
# document would be accepted -- so branch 2 is the one that would catch a
# reversal, and running it with a WORKING library is the entire point.
#
# WHY --dry-run AND NOT A CONSTELLATION. Both branches are decided before any
# DDS entity exists: pf_Submit_Flow's dry-run path performs the same
# compatibility gate a real submit does (pf_Submit_Flow.cpp, run()) and returns
# the same exit_InvalidProblem. Standing up six processes to observe a refusal
# that happens in validation would add failure modes without adding evidence,
# and the refusal is precisely the thing that guarantees no constellation is
# ever started.
#
# Exit status: 0 PASS, 1 FAIL.

set -uo pipefail

WORKDIR="${1:-}"
[ -n "$WORKDIR" ] && [ -d "$WORKDIR" ] || {
  echo "assert_pfe_cuopt_refusal.sh: workdir missing" >&2; exit 1; }

PASS=0
FAIL=0
ok()  { echo "PASS  $*"; PASS=$((PASS + 1)); }
bad() { echo "FAIL  $*"; FAIL=$((FAIL + 1)); }

# The exit code pf_Submit_Flow.h names exit_InvalidProblem. Pinned as a
# number here because that is what the harness observes.
EXPECT_EXIT=4

#--------------------------------------------------------------------------
# BRANCH 1 -- executability, under FORCE_UNAVAILABLE.
#--------------------------------------------------------------------------
echo "--- branch 1: engine cuopt at a LEGAL role, probe FORCED unavailable ---"

B1_EXIT="$(cat "$WORKDIR/branch1_exit" 2>/dev/null)"
B1_OUT="$WORKDIR/branch1.out"
B1_ERR="$WORKDIR/branch1.err"

if [ "$B1_EXIT" = "$EXPECT_EXIT" ]; then
  ok "branch 1: pf_App exited $EXPECT_EXIT (exit_InvalidProblem)"
else
  bad "branch 1: pf_App exited '$B1_EXIT', expected $EXPECT_EXIT"
fi

if grep -qF "does not execute solver engine 'cuopt'" "$B1_OUT" "$B1_ERR" 2>/dev/null; then
  ok "branch 1: the standing refusal text is present, byte-unchanged"
else
  bad "branch 1: the refusal text \"does not execute solver engine 'cuopt'\" is absent"
fi

# THE NAMED OUTCOME, asserted separately from
# the text above so that the two claims stay independent: that sentence must
# be there AND the cause must be named.
if grep -qF "cuopt probe: lib_missing" "$B1_OUT" "$B1_ERR" 2>/dev/null; then
  ok "branch 1: the refusal NAMES the probe outcome 'lib_missing'"
else
  bad "branch 1: the refusal does not name the probe outcome 'lib_missing'"
fi

if grep -qF "compatibleWithCurrentRuntime = false" "$B1_OUT" 2>/dev/null; then
  ok "branch 1: the graph is marked INCOMPATIBLE"
else
  bad "branch 1: the graph was not marked incompatible"
fi

# NOTHING IS PUBLISHED. The dry-run path creates no participant at all, and
# saying so is worth an assertion: the whole value of refusing at validation is
# that no constellation is ever started.
if grep -qF "no DDS participant is created" "$B1_OUT" 2>/dev/null; then
  ok "branch 1: no DDS participant was created -- the refusal precedes all transport"
else
  bad "branch 1: the dry-run banner is missing, so transport may have been reached"
fi

#--------------------------------------------------------------------------
# BRANCH 2 -- role, WITH the stub available.
#--------------------------------------------------------------------------
echo "--- branch 2: engine cuopt at a resourceMaster, WITH the stub loaded ---"

B2_EXIT="$(cat "$WORKDIR/branch2_exit" 2>/dev/null)"
B2_OUT="$WORKDIR/branch2.out"
B2_ERR="$WORKDIR/branch2.err"

if [ "$B2_EXIT" = "$EXPECT_EXIT" ]; then
  ok "branch 2: pf_App exited $EXPECT_EXIT even with a WORKING library"
else
  bad "branch 2: pf_App exited '$B2_EXIT', expected $EXPECT_EXIT"
fi

# THE STANDING CODE. No code string of its own exists for cuopt: the role
# refusal travels through exactly the rule that already refuses cbc, clp,
# symphony and highs where they do not belong.
if grep -qF "solver.engine_role_incompatible" "$B2_ERR" "$B2_OUT" 2>/dev/null; then
  ok "branch 2: refused through the STANDING solver.engine_role_incompatible code"
else
  bad "branch 2: solver.engine_role_incompatible was not reported"
fi

if grep -qF "/topology/nodes/cell/services/resourceMaster/solver/engine" \
     "$B2_ERR" "$B2_OUT" 2>/dev/null; then
  ok "branch 2: the diagnostic points at the resourceMaster's engine field"
else
  bad "branch 2: the diagnostic does not name the offending pointer"
fi

# THE ORDERING, STATED AS AN ABSENCE. If the probe had been consulted first,
# this document would have been ACCEPTED (the stub reports ok), so no
# executability note can appear here. Its absence is the evidence that the role
# check fired first and short-circuited.
if grep -qF "cuopt probe:" "$B2_ERR" "$B2_OUT" 2>/dev/null; then
  bad "branch 2: an executability note appeared -- the probe was consulted before the role"
else
  ok "branch 2: NO executability note -- the role check fired FIRST (DELTAS (4))"
fi

# And the control that keeps branch 2 honest: the stub really is reachable on
# this run. Without it, branch 2 would be indistinguishable from branch 1 and
# would prove nothing about ordering.
# THE PATH IS DELIBERATELY NOT IN THE VERDICT LINE. It contains the workdir's
# UTC timestamp, which would make this lane's output differ on every run and
# destroy the x3 byte-identity the campaign compares against. The path is
# echoed by run_engines.sh above, where it belongs; the assertion says only
# whether it is there.
if [ -s "$WORKDIR/stub_path" ] && [ -f "$(cat "$WORKDIR/stub_path")" ]; then
  ok "branch 2 control: the stub library was staged and exists"
else
  bad "branch 2 control: no stub library was staged, so 'even with a working library' is unproven"
fi

# AN EXACT COMPARISON, NOT A SUBSTRING MATCH. The first version of this check
# is `grep -qF "ok"`, which also matches the failing value this file writes --
# `not-ok` -- so the control would have passed on exactly the runs it exists to
# catch. Found by review, not by a failing run, which is the point: a control
# that cannot fail is worse than no control, because it reads as evidence.
if [ "$(cat "$WORKDIR/probe_check.txt" 2>/dev/null)" = "ok" ]; then
  ok "branch 2 control: the probe reported 'ok' against that stub"
else
  bad "branch 2 control: the probe did not report 'ok' against the staged stub"
fi

echo
echo "assert_pfe_cuopt_refusal: $PASS passed, $FAIL failed"
[ "$FAIL" -eq 0 ] || exit 1
exit 0
