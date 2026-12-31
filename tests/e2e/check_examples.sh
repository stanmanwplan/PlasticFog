#!/usr/bin/env bash
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# check_examples.sh --
# THE SHIPPED EXAMPLES CONFORM. Every example under examples/ is dry-run by
# the pf_App given (--dry-run: validated, staged, resolved nothing, no DDS
# entity) from a scratch directory, and must exit 0; none is left out:
#
#   a problem    `pf_App --problem <it> --source-root <its root> --dry-run`
#                (Pf_001 and Pf_002: app; the nested example: examples, its
#                models under examples/nested_mixed/);
#   an update    `pf_App --update <it> --against <its snapshot> --source-root
#                <its root> --dry-run` -- the two updates are written against
#                the nested example, and examples/nested_mixed/ keeps the
#                snapshot a live submission of it wrote;
#   the radio station's document (its models in examples/radio_station/) and
#                its four generated forms, each from its own folder.
#
# Every JSON file under examples/, each folder included, is a case or is named
# with what holds it: the radio station's spawn form (refused by the submission
# path by name; pf_SpawnFormRefusalSaysWhatItNeeds), its launcher profile (not
# a problem document) and the updates' snapshot. A shipped example this check
# neither runs nor names fails it. The Zimpl language reference's models are
# compiled by pf_ZimplReferenceExamples_Tests.sh.
#
# Usage: tests/e2e/check_examples.sh --pf-app PATH
# Exit status: 0 every dry-runnable example passes, 1 one failed, 2 usage.

set -uo pipefail
REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
PF_APP=""
while [ $# -gt 0 ]; do
  case "$1" in
    --pf-app) PF_APP="${2:-}"; shift 2 ;;
    *) echo "check_examples.sh: unknown argument '$1'" >&2; exit 2 ;;
  esac
done
[ -x "$PF_APP" ] || { echo "check_examples.sh: --pf-app must name an executable" >&2; exit 2; }

# The examples and the source root each one's file references resolve against;
# an update names the snapshot it is checked against as a third field.
SNAPSHOT="examples/nested_mixed/pf_problem_nested_mixed.topology.json"
CASES=(
  "Pf_001.problem.json app"
  "Pf_002.problem.json app"
  "pf_problem_nested_mixed.example.json examples"
  "pf_problem_merge_update.example.json examples $SNAPSHOT"
  "pf_problem_spot_update.example.json examples $SNAPSHOT"
  "radio_station/radio.problem.json examples/radio_station"
  "radio_station/from_ampl/radio.problem.json examples/radio_station/from_ampl"
  "radio_station/from_flat_zimpl/radio.problem.json examples/radio_station/from_flat_zimpl"
  "radio_station/from_math/radio.problem.json examples/radio_station/from_math"
  "radio_station/from_natural_language/radio.problem.json examples/radio_station/from_natural_language"
)
# Named, not run: the file and what holds it.
SKIPPED=(
  "radio_station/radio_spawn.problem.json the spawn form, refused by the submission path by name (pf_SpawnFormRefusalSaysWhatItNeeds)"
  "radio_station/launcher.profile.json a launcher profile, not a problem document"
  "nested_mixed/pf_problem_nested_mixed.topology.json the snapshot the two updates are checked against"
)

SCRATCH="$(mktemp -d /tmp/pfexamplesXXXXXX)"
trap 'rm -rf "$SCRATCH"' EXIT
fails=0
listed=0
for entry in "${CASES[@]}"; do
  set -- $entry
  doc="$1"; root="$2"; against="${3:-}"; listed=$((listed + 1))
  dir="$SCRATCH/${doc%%.*}"; mkdir -p "$dir"
  if [ -n "$against" ]; then
    ( cd "$dir" && "$PF_APP" --update "$REPO_ROOT/examples/$doc" --against "$REPO_ROOT/$against" \
        --source-root "$REPO_ROOT/$root" --dry-run > out.txt 2> err.txt )
  else
    ( cd "$dir" && "$PF_APP" --problem "$REPO_ROOT/examples/$doc" --source-root "$REPO_ROOT/$root" --dry-run \
        > out.txt 2> err.txt )
  fi
  rc=$?
  if [ "$rc" = 0 ]; then
    echo "PASS  $doc: --dry-run exit 0${against:+ (against the snapshot)}"
  else
    echo "FAIL  $doc: --dry-run exit $rc"
    sed 's/^/      /' "$dir/err.txt" | head -5
    fails=$((fails + 1))
  fi
done
for entry in "${SKIPPED[@]+"${SKIPPED[@]}"}"; do
  listed=$((listed + 1))
  echo "SKIP  ${entry%% *}: ${entry#* }"
done
# Every JSON file under examples/, each folder included, is either a case or named.
while IFS= read -r path; do
  name="${path#"$REPO_ROOT"/examples/}"
  known=0
  for entry in "${CASES[@]}" "${SKIPPED[@]+"${SKIPPED[@]}"}"; do [ "${entry%% *}" = "$name" ] && known=1; done
  if [ "$known" = 0 ]; then echo "FAIL  $name: a shipped example this check neither runs nor names"; fails=$((fails + 1)); fi
done < <(find "$REPO_ROOT/examples" -name '*.json' | LC_ALL=C sort)
echo "RESULT: $([ "$fails" = 0 ] && echo PASS || echo FAIL) ($listed examples: ${#CASES[@]} dry-run, ${#SKIPPED[@]} left out by name)"
[ "$fails" = 0 ]
