#!/usr/bin/env bash
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# regack_mark_parity.sh -- the registration acknowledgement's mark is spelled
# ONCE, and this test is what makes that true rather than merely intended.
#
# THE PROBLEM THIS EXISTS FOR. The readiness signal has three consumers in two
# languages: the WRITER (pf_RegService_Commands_Listener.cpp, through
# pf_RegistrationAck::emit), the C++ READER (pf_Conductor_Supervisor's
# registry_registration gate, through pf_RegistrationAck::countAcks) and the
# SHELL readers (nine tests/e2e/run_*.sh harnesses). The first two share a
# header, so they cannot disagree. The shell cannot include a header, so it
# carries a copy -- and a copy is exactly how the OLD mark rotted: nine runners
# carried two different literals between them
# ('Received pfCmd_ns::cmd_REGISTER' and
# 'pf_RegService_Commands_Listener::on_data_available()'), both of them
# Debug_Output-gated debug narration that the product is never supposed to
# depend on.
#
# So the shell copy lives in exactly one place -- PF_LIB_REGISTER_ACK_MARK in
# tests/e2e/marks.sh, which lib.sh sources -- and this test pins it to
# pf_RegistrationAck::kMark and refuses any runner that spells the mark for
# itself. The three harness marks live beside it in the same file and are
# pinned the same way by tests/tools/harness_marks_parity.sh.
#
# THREE CHECKS, and each one is a way the single spelling could be lost:
#
#   1. the header's kMark and lib.sh's PF_LIB_REGISTER_ACK_MARK are byte-equal;
#   2. every tests/e2e/run_*.sh REGISTER_MARK= line is exactly
#      REGISTER_MARK="$PF_LIB_REGISTER_ACK_MARK" -- no literal, anywhere;
#   3. the old debug mark 'Received pfCmd_ns::cmd_REGISTER' survives at exactly
#      ONE site in the tree, the Debug_Output-gated std::cout that writes it.
#      A second occurrence means something started reading it again.  The sweep
#      is --untracked (tracked-ness must not decide the verdict), excludes this
#      script and pf_RegistrationAck_Tests.cpp by path, and drops comment-only
#      lines.
#
# No binaries, no constellation: registered with the fast tool tests' labels as
# ctest pf_RegAckMarkParity, beside pf_StagingParity.

set -uo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
cd "$REPO_ROOT" || exit 1

HEADER="pf_RegistrationAck.h"
LIB="tests/e2e/marks.sh"
DEBUG_MARK_SITE="pf_RegService_Commands_Listener.cpp"

failures=0

fail() {
  echo "FAIL: $*"
  failures=$((failures + 1))
}

# --- 1. the header's mark and the shell's mark ------------------------------

header_mark="$(sed -n 's/^inline constexpr const char\* kMark = "\(.*\)";$/\1/p' "$HEADER")"
if [ -z "$header_mark" ]; then
  fail "$HEADER: no 'inline constexpr const char* kMark = \"...\";' line found"
fi

lib_mark="$(sed -n "s/^PF_LIB_REGISTER_ACK_MARK='\(.*\)'$/\1/p" "$LIB")"
if [ -z "$lib_mark" ]; then
  fail "$LIB: no PF_LIB_REGISTER_ACK_MARK='...' line found"
fi

if [ -n "$header_mark" ] && [ -n "$lib_mark" ]; then
  if [ "$header_mark" = "$lib_mark" ]; then
    echo "PASS  mark spelled once: [$header_mark]"
  else
    fail "the mark has two spellings"
    echo "        $HEADER kMark            : [$header_mark]"
    echo "        $LIB PF_LIB_REGISTER_ACK_MARK: [$lib_mark]"
  fi
fi

# Exactly one definition of each, so neither can be shadowed further down.
header_defs="$(sed -n 's/^inline constexpr const char\* kMark = .*/&/p' "$HEADER" | wc -l)"
[ "$header_defs" = "1" ] || fail "$HEADER defines kMark $header_defs times, want 1"
lib_defs="$(sed -n 's/^PF_LIB_REGISTER_ACK_MARK=.*/&/p' "$LIB" | wc -l)"
[ "$lib_defs" = "1" ] || fail "$LIB defines PF_LIB_REGISTER_ACK_MARK $lib_defs times, want 1"

# --- 2. every runner reads the one constant ---------------------------------

want='REGISTER_MARK="$PF_LIB_REGISTER_ACK_MARK"'
runners_checked=0
runners_wrong=0
while IFS=: read -r file line text; do
  [ -n "$file" ] || continue
  runners_checked=$((runners_checked + 1))
  if [ "$text" != "$want" ]; then
    runners_wrong=$((runners_wrong + 1))
    fail "$file:$line spells the mark itself"
    echo "        found: [$text]"
    echo "        want : [$want]"
  fi
done < <(git grep -n '^REGISTER_MARK=' -- 'tests/e2e/run_*.sh')

if [ "$runners_checked" -eq 0 ]; then
  fail "no REGISTER_MARK= line found in any tests/e2e/run_*.sh -- the sweep is broken"
elif [ "$runners_wrong" -eq 0 ]; then
  echo "PASS  $runners_checked runner(s) read \$PF_LIB_REGISTER_ACK_MARK"
fi

# --- 3. the old debug mark is written, and read by nobody -------------------

# --untracked, so that a file's tracked-ness can never decide this verdict: a
# file still untracked is invisible to a plain git grep, and its commit would
# turn the check red later.
#
# The exclusions are EXPLICIT PATHS, not directories -- this script's own
# narration and the unit test that builds a fake old log are the only files
# that may spell the old mark without writing it, so tests/tools/bhs and every
# other script stay inside the check.
#
# Comment-only lines are dropped before counting: after the file:line: prefix,
# leading blanks followed by //, #, * or /* is narration, not a reader.
old_hits="$(git grep --untracked -n 'Received pfCmd_ns::cmd_REGISTER' -- \
    '*.sh' '*.cpp' '*.h' \
    ':!tests/tools/regack_mark_parity.sh' \
    ':!tests/unit/pf_RegistrationAck_Tests.cpp' \
  | grep -Ev '^[^:]*:[0-9]+:[[:space:]]*(//|#|\*|/\*)')"
old_count="$(printf '%s' "$old_hits" | grep -c . )"
if [ "$old_count" != "1" ]; then
  fail "the old debug mark appears at $old_count site(s), want 1 (the std::cout that writes it)"
  printf '%s\n' "$old_hits" | sed 's/^/        /'
elif ! printf '%s' "$old_hits" | grep -q "^$DEBUG_MARK_SITE:"; then
  fail "the one old-mark site is not $DEBUG_MARK_SITE"
  printf '%s\n' "$old_hits" | sed 's/^/        /'
elif ! printf '%s' "$old_hits" | grep -q 'std::cout'; then
  fail "the one old-mark site is not the std::cout that writes it"
  printf '%s\n' "$old_hits" | sed 's/^/        /'
else
  echo "PASS  the old debug mark survives only where it is written: $(printf '%s' "$old_hits" | cut -d: -f1,2)"
fi

if [ "$failures" -ne 0 ]; then
  echo "regack mark parity: $failures check(s) failed"
  exit 1
fi

echo "regack mark parity: all checks passed"
exit 0
