#!/usr/bin/env bash
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# harness_marks_parity.sh -- the three harness marks are spelled ONCE, they are
# the only thing the harness reads, and this test is what makes that true rather
# than merely intended.
#
# THE PROBLEM THIS EXISTS FOR. The harness once depended on thirteen strings
# written ONLY inside `#if Debug_Output == 1` regions: at Debug_Output 0 the
# app gate timed out, every participation count read zero and the farm lane
# could not read a price vector -- while the run itself had done everything
# right. Worse, the strings were debug narration: any rewording of one would
# have broken the harness with no warning, because nothing connected the print
# to the script that reads it.
#
# Three unconditional marks replace all thirteen, spelled
# once in C++ (pf_HarnessMarks.h) and once in shell (tests/e2e/marks.sh). This
# test is the thing that keeps them one.
#
# FOUR CHECKS, and each one is a way the single spelling could be lost:
#
#   1. each header k...Mark and its PF_MARK_... in marks.sh are byte-equal, and
#      each is defined exactly once, so neither can be shadowed further down;
#   2. no consumer spells a mark for itself -- the mark NAMES appear only in
#      marks.sh and in this script -- and every mark defined is actually read by
#      at least one consumer through its variable, so a mark cannot quietly
#      become dead while the script that reads it goes back to a debug string;
#   3. each of the thirteen retired strings survives ONLY where it is written:
#      a std::cout in its writer file -- on the line itself, or into the record
#      the same block then writes whole with one std::cout insertion (the
#      one-write form: pf_record << "..." up to std::cout << pf_record.str(),
#      no other record begun between) -- plus a declared allow-list of sites that
#      merely contain the text without writing it. No .sh and no .py may hit at
#      all -- that is the regression this test exists to catch;
#   4. the header's format functions carry the field keys in the order the
#      consumers parse them, so a reordered record fails here rather than in a
#      lane three hours later.
#
# WHY THE NEEDLES ARE BARE, AND WHY THERE IS AN ALLOW-LIST. Spelling a needle
# with its C++ opening quote would separate the writer from pf_GraphMap.cpp's
# mid-sentence error prose for free -- but it would also stop this test seeing a
# shell consumer, which spells the string in SINGLE quotes or in none at all.
# Reader detection is the whole point of check 3, so the needles stay bare and
# the handful of sites that contain the text without writing it are declared,
# one extended regular expression per row.
#
# CHECK 3'S CONVENTIONS, all three of them learned from pf_RegAckMarkParity
# going red on bh/base:
#   * --untracked, so a file's tracked-ness can never decide the verdict;
#   * exclusions are EXPLICIT PATHS -- this script, which must spell all
#     thirteen needles -- never whole directories, so every other script stays
#     inside the check;
#   * comment-only lines are dropped: after the file:line: prefix, leading
#     blanks followed by //, #, * or /* is narration, not a reader.
#
# WHAT THIS TEST CANNOT SEE, stated. A consumer that spells a retired string as
# a REGEX with escapes (`aMessage\.iterCount`) is not a substring hit -- that is
# a blind spot (two such consumers were once missed this way). Check 2's
# second half is the guard that covers it from the
# other side: if a consumer went back to a debug string, the mark it abandoned
# would have no reader and check 2 would fail.
#
# No binaries, no constellation: registered with the fast tool tests' labels as
# ctest pf_HarnessMarksParity, beside pf_RegAckMarkParity.

set -uo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
cd "$REPO_ROOT" || exit 1

HEADER="pf_HarnessMarks.h"
MARKS="tests/e2e/marks.sh"
SELF="tests/tools/harness_marks_parity.sh"

failures=0

fail() {
  echo "FAIL: $*"
  failures=$((failures + 1))
}

# Drop the comment-only lines from a file:line:text stream.
drop_comments() {
  grep -Ev '^[^:]*:[0-9]+:[[:space:]]*(//|#|\*|/\*)'
}

# --- 1. the header's marks and the shell's marks ----------------------------
#
# Field order: <header constant> <shell constant>. The three marks, and nothing
# else, are what the two languages must agree on.
MARK_PAIRS='kAppServicesRetrievedMark PF_MARK_APP_SERVICES_RETRIEVED
kSubprobPublishBeginMark PF_MARK_SUBPROB_PUBLISH_BEGIN
kPricePublishBeginMark PF_MARK_PRICE_PUBLISH_BEGIN'

marks_agreed=0
while read -r cpp_name sh_name; do
  [ -n "$cpp_name" ] || continue

  cpp_value="$(sed -n "s/^inline constexpr const char\* ${cpp_name} *= *\"\(.*\)\";\$/\1/p" "$HEADER")"
  if [ -z "$cpp_value" ]; then
    fail "$HEADER: no 'inline constexpr const char* $cpp_name = \"...\";' line found"
    continue
  fi

  sh_value="$(sed -n "s/^${sh_name}='\(.*\)'\$/\1/p" "$MARKS")"
  if [ -z "$sh_value" ]; then
    fail "$MARKS: no $sh_name='...' line found"
    continue
  fi

  if [ "$cpp_value" != "$sh_value" ]; then
    fail "$cpp_name has two spellings"
    echo "        $HEADER $cpp_name: [$cpp_value]"
    echo "        $MARKS $sh_name: [$sh_value]"
    continue
  fi

  # Exactly one definition of each, so neither can be shadowed further down.
  cpp_defs="$(grep -c "^inline constexpr const char\* ${cpp_name} *=" "$HEADER")"
  [ "$cpp_defs" = "1" ] || fail "$HEADER defines $cpp_name $cpp_defs times, want 1"
  sh_defs="$(grep -c "^${sh_name}=" "$MARKS")"
  [ "$sh_defs" = "1" ] || fail "$MARKS defines $sh_name $sh_defs times, want 1"

  echo "PASS  mark spelled once: [$cpp_value]"
  marks_agreed=$((marks_agreed + 1))
done <<< "$MARK_PAIRS"

[ "$marks_agreed" = "3" ] || fail "only $marks_agreed of 3 marks agree between $HEADER and $MARKS"

# --- 2. no consumer spells a mark, and every mark has a reader --------------
#
# Field order: <mark name> <shell constant>. The NAME is what a consumer would
# be tempted to paste; the CONSTANT is how it must reach it instead.
MARK_NAMES='PF_APP_SERVICES_RETRIEVED PF_MARK_APP_SERVICES_RETRIEVED
PF_SUBPROB_PUBLISH_BEGIN PF_MARK_SUBPROB_PUBLISH_BEGIN
PF_PRICE_PUBLISH_BEGIN PF_MARK_PRICE_PUBLISH_BEGIN'

while read -r mark_name sh_name; do
  [ -n "$mark_name" ] || continue

  spellers="$(git grep --untracked -n -F "$mark_name" -- 'tests/e2e/*.sh' 'tests/tools/**' \
      ":!$SELF" ":!$MARKS" | drop_comments)"
  if [ -n "$spellers" ]; then
    fail "$mark_name is spelled outside $MARKS -- a consumer carries its own copy"
    printf '%s\n' "$spellers" | sed 's/^/        /'
  fi

  readers="$(git grep --untracked -n -F "\$$sh_name" -- 'tests/e2e/*.sh' \
      ":!$MARKS" | drop_comments)"
  reader_count="$(printf '%s' "$readers" | grep -c . )"
  if [ "$reader_count" -eq 0 ]; then
    fail "$sh_name is defined but NO consumer reads it -- the mark is dead and something else is being read instead"
  else
    echo "PASS  $mark_name: spelled only in $MARKS, read by $reader_count consumer line(s)"
  fi
done <<< "$MARK_NAMES"

# --- 3. the thirteen retired strings are written, and read by nobody --------
#
# One row per RETIRED D2 ROW, thirteen of them (rows 9 and 27 are the same
# literal read two different ways -- the kill trigger and the participation
# count -- so the thirteen rows carry twelve distinct literals).
#
# Fields, separated by @@:
#   <D2 row> @@ <needle> @@ <writer files> @@ <allowed reader files> @@ <allowed non-writer ERE>
#
# A hit is accounted for when it matches the allowed non-writer ERE, or is a
# std::cout in a declared writer file (either form of check 3), or is in a
# declared allowed reader file.
# Anything else fails. Row 30 has no writer at all: the string it names is
# assembled at run time from a literal plus a topic name, so the only place the
# contiguous text exists is assert_mixed.sh's leak-scan EXCLUSION filter, which
# removes a known-benign line and reads nothing.
OLD_STRINGS='8@@Retrieved Services:@@App.cpp@@@@
9@@About to publish pf_SubprobSolution@@pf_SubprobService_Solver_Manager.cpp@@@@
27@@About to publish pf_SubprobSolution@@pf_SubprobService_Solver_Manager.cpp@@@@
10@@About to call m_ReducedCosts_ptr->publish()@@pf_DecompApp.cpp@@@@
11@@pf_Rmp_Module ID:@@pf_SubprobService_Solver_Manager.cpp@@@@^pf_GraphMap\.cpp:[0-9]+:.*PF_GRAPH_MAP_ERROR
12@@RMP Service ID:@@pf_SubprobService_Solver_Manager.cpp@@@@
13@@pf_Subprob_Module ID:@@pf_SubprobService_Solver_Manager.cpp@@@@^pf_GraphMap\.cpp:[0-9]+:.*PF_GRAPH_MAP_ERROR
14@@Subprob Service ID:@@pf_SubprobService_Solver_Manager.cpp@@@@
28@@Price Full Name @@pf_ReducedCosts.cpp@@@@
29@@Price realValue @@pf_ReducedCosts.cpp@@@@
31@@aMessage.subprobServiceId = @@pf_ReducedCosts.cpp pf_SubprobSolution.cpp@@@@^pf_(ReducedCosts|SubprobSolution)\.cpp:[0-9]+:.*aMessage\.subprobServiceId = m_SubprobServiceId;
32@@aMessage.iterCount = @@pf_ReducedCosts.cpp pf_SubprobSolution.cpp@@@@^pf_(ReducedCosts|SubprobSolution)\.cpp:[0-9]+:.*aMessage\.iterCount = m_IterCount;
30@@m_Topic_ptr->getTopic()->get_name() = RESOURCE_@@@@tests/e2e/assert_mixed.sh@@'

# A literal inserted into the line's record at <file>:<line> that the same block writes whole: the first record written
# after that line is written before any other record is begun.
written_whole() {
  awk -v from="$2" '
    NR > from && /std::ostringstream pf_record;/ { exit }
    NR > from && /std::cout << pf_record\.str\(\);/ { found = 1; exit }
    END { exit found ? 0 : 1 }' "$1"
}

rows_checked=0
rows_clean=0
while IFS= read -r row_spec; do
  [ -n "$row_spec" ] || continue
  rows_checked=$((rows_checked + 1))

  row="${row_spec%%@@*}";            rest="${row_spec#*@@}"
  needle="${rest%%@@*}";             rest="${rest#*@@}"
  writers="${rest%%@@*}";            rest="${rest#*@@}"
  readers="${rest%%@@*}"
  allowed_ere="${rest#*@@}"

  hits="$(git grep --untracked -n -F "$needle" -- '*.sh' '*.cpp' '*.h' '*.py' \
      ":!$SELF" | drop_comments)"

  row_bad=0
  writer_files_seen=""
  while IFS= read -r hit; do
    [ -n "$hit" ] || continue
    hit_file="${hit%%:*}"

    if [ -n "$allowed_ere" ] && printf '%s' "$hit" | grep -Eq "$allowed_ere"; then
      continue                      # declared: contains the text, writes nothing
    fi

    case " $readers " in
      *" $hit_file "*) continue ;;  # declared: the one allowed reader
    esac

    case " $writers " in
      *" $hit_file "*)
        if printf '%s' "$hit" | grep -q 'std::cout'; then
          writer_files_seen="$writer_files_seen $hit_file"
          continue
        fi
        hit_rest="${hit#*:}"; hit_line="${hit_rest%%:*}"
        if printf '%s' "$hit" | grep -q 'pf_record <<' && written_whole "$hit_file" "$hit_line"; then
          writer_files_seen="$writer_files_seen $hit_file"
          continue
        fi
        ;;
    esac

    if [ "$row_bad" -eq 0 ]; then
      fail "D2 row $row: '$needle' is spelled where it is neither written nor allowed"
      row_bad=1
    fi
    printf '        %s\n' "$hit"
  done <<< "$hits"

  for want_writer in $writers; do
    case " $writer_files_seen " in
      *" $want_writer "*) ;;
      *)
        fail "D2 row $row: '$needle' is no longer written by a std::cout in $want_writer"
        row_bad=1
        ;;
    esac
  done

  [ "$row_bad" -eq 0 ] && rows_clean=$((rows_clean + 1))
done <<< "$OLD_STRINGS"

if [ "$rows_checked" != "13" ]; then
  fail "the retired-string table has $rows_checked rows, want 13 -- the sweep is broken"
elif [ "$rows_clean" = "13" ]; then
  echo "PASS  all 13 retired string(s) survive only where they are written"
fi

# --- 4. the record's field order is the order the consumers parse -----------
#
# run_scenario.sh's sed reads rmp_service, subprob_module, subprob_service then
# iter out of the subproblem record; assert_pfe006_farm.sh's python reads iter,
# n, fp then fpx out of the price record. Each record's FIRST key is inside its
# mark (check 1 pins that), so what is listed here is every key after it.
#
# Field order: <format function> <expected keys after the mark, space separated>
FIELD_ORDER='formatAppServicesRetrieved
formatSubprobPublishBegin rmp_service subprob_module subprob_service iter
formatPricePublishBegin iter n fp fpx'

while IFS= read -r order_spec; do
  [ -n "$order_spec" ] || continue
  fn="${order_spec%% *}"
  if [ "$fn" = "$order_spec" ]; then want_keys=""; else want_keys="${order_spec#* }"; fi

  body="$(awk -v fn="$fn" '
    index($0, "inline std::string " fn "(") { inside = 1 }
    inside { print }
    inside && $0 == "}" { exit }' "$HEADER")"

  if [ -z "$body" ]; then
    fail "$HEADER: no body found for $fn()"
    continue
  fi

  got_keys="$(printf '%s\n' "$body" \
    | sed -n 's/.*record += " \([A-Za-z_]*\)=";.*/\1/p' | tr '\n' ' ')"
  got_keys="$(printf '%s' "$got_keys" | sed 's/ *$//')"

  if [ "$got_keys" != "$want_keys" ]; then
    fail "$fn() writes its keys in the wrong order"
    echo "        found: [$got_keys]"
    echo "        want : [$want_keys]"
  else
    echo "PASS  $fn() keys after the mark: [$got_keys]"
  fi
done <<< "$FIELD_ORDER"

if [ "$failures" -ne 0 ]; then
  echo "harness marks parity: $failures check(s) failed"
  exit 1
fi

echo "harness marks parity: all checks passed"
exit 0
