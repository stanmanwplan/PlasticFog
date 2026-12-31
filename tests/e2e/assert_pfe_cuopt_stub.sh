#!/usr/bin/env bash
#
# assert_pfe_cuopt_stub.sh -- the pfe-cuopt-stub assertions.
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# Usage:
#   assert_pfe_cuopt_stub.sh <workdir>
#
# THE ACCEPTING BRANCH, and it is the half that is easy to forget and
# impossible to do without.
#
# A CONDITIONAL REFUSAL ASSERTED ONLY ON ITS REFUSING SIDE IS SATISFIED BY A
# PROBE HARD-WIRED TO FALSE. That implementation would be indistinguishable
# from a correct one on every machine in the default matrix -- all of which
# lack a GPU -- and the first evidence of the defect would be a GPU box
# refusing a document it can run. So this lane exists to prove the other
# direction: with PF_CUOPT_LIB pointed at the stub, a cuopt document at a
# LEGAL role is ACCEPTED.
#
# THE LANE STOPS AT VALIDATION, DELIBERATELY, AND THIS IS NOT A LIMITATION
# BEING WORKED AROUND.
#
# tests/tools/cuopt_stub does no mathematics -- its README says so first and at
# length. It returns hand-stated constants for two recognized matrix shapes.
# Asking a live constellation to SOLVE through it would prove nothing about the
# adapter's arithmetic and could only produce a number that looked like an
# answer. The stub's purpose is loader, status and refusal wiring, and the
# --dry-run path is exactly as far as that purpose reaches. Everything past
# validation is the gated real-GPU lane's job (--lane cuopt-smoke with
# PF_E2E_CUOPT=1), and nothing else may claim it.
#
# Exit status: 0 PASS, 1 FAIL.

set -uo pipefail

WORKDIR="${1:-}"
[ -n "$WORKDIR" ] && [ -d "$WORKDIR" ] || {
  echo "assert_pfe_cuopt_stub.sh: workdir missing" >&2; exit 1; }

PASS=0
FAIL=0
ok()  { echo "PASS  $*"; PASS=$((PASS + 1)); }
bad() { echo "FAIL  $*"; FAIL=$((FAIL + 1)); }

APP_EXIT="$(cat "$WORKDIR/accept_exit" 2>/dev/null)"
OUT="$WORKDIR/accept.out"
ERR="$WORKDIR/accept.err"

#--------------------------------------------------------------------------
# The acceptance.
#--------------------------------------------------------------------------
if [ "$APP_EXIT" = "0" ]; then
  ok "pf_App exited 0 -- the cuopt document is ACCEPTED when the probe passes"
else
  bad "pf_App exited '$APP_EXIT', expected 0"
fi

# THE FLAG IS THE LOAD-BEARING ASSERTION. addRuntimeNote() sets
# compatibleWithCurrentRuntime false for ANY note, so a document could lose its
# cuopt note and still be refused for an unrelated reason. A lane that checked
# only for the note's absence would call that an acceptance. This is the same
# third-half argument expectAccept() makes in the refusal inventory.
if grep -qF "compatibleWithCurrentRuntime = true" "$OUT" 2>/dev/null; then
  ok "the graph is marked COMPATIBLE, so pf_Submit_Flow would accept it"
else
  bad "the graph was not marked compatible"
fi

if grep -qF "does not execute solver engine 'cuopt'" "$OUT" "$ERR" 2>/dev/null; then
  bad "the cuopt refusal note is STILL present under a passing probe"
else
  ok "the cuopt refusal note is ABSENT under a passing probe"
fi

# NO refusal of any kind. A document that lost its cuopt note and gained a
# different one is not an acceptance.
if grep -qF "would be refused at publish time" "$ERR" "$OUT" 2>/dev/null; then
  bad "the document was refused for some other reason"
else
  ok "no refusal of any kind was reported"
fi

#--------------------------------------------------------------------------
# The engine really is the one under test.
#--------------------------------------------------------------------------
if grep -qF '"engine": "cuopt"' "$WORKDIR/document.json" 2>/dev/null; then
  ok "control: the submitted document really does bind engine 'cuopt'"
else
  bad "control: the submitted document does not bind engine 'cuopt'"
fi

# THE STUB IS ACTUALLY LOADED. Without this, an acceptance could equally mean
# the probe had been wired to true -- the mirror image of the defect this lane
# exists to catch, and it would pass every assertion above.
# The path is kept OUT of the verdict line: it carries the workdir's UTC
# timestamp, and a lane whose output changed every run could not be compared
# x3. run_engines.sh echoes it separately.
STUB="$(cat "$WORKDIR/stub_path" 2>/dev/null)"
if [ -n "$STUB" ] && [ -f "$STUB" ]; then
  ok "control: the stub library was staged and exists"
else
  bad "control: no stub library was staged"
fi

# THE NEGATIVE CONTROL, and it is what makes the acceptance mean something.
# The SAME document, the SAME binary, the SAME invocation -- without the stub
# and with PF_CUOPT_FORCE_UNAVAILABLE=1, which makes the probe answer
# lib_missing before it opens any library -- must be refused.
CONTROL_EXIT="$(cat "$WORKDIR/control_exit" 2>/dev/null)"
if [ "$CONTROL_EXIT" = "4" ]; then
  ok "negative control: the SAME document WITHOUT the stub is refused (exit 4)"
else
  bad "negative control: expected exit 4 without the stub, got '$CONTROL_EXIT'"
fi

if grep -qF "cuopt probe: lib_missing" "$WORKDIR/control.out" "$WORKDIR/control.err" 2>/dev/null; then
  ok "negative control: the refusal names 'lib_missing'"
else
  bad "negative control: the refusal does not name lib_missing"
fi

echo
echo "assert_pfe_cuopt_stub: $PASS passed, $FAIL failed"
[ "$FAIL" -eq 0 ] || exit 1
exit 0
