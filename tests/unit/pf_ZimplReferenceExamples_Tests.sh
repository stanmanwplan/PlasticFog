#!/usr/bin/env bash
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_ZimplReferenceExamples_Tests.sh -- THE ZIMPL LANGUAGE REFERENCE'S EXAMPLES COMPILE. Every model under
# examples/zimpl_reference/ is compiled, with the files of its own folder beside it, by the product's in-process Zimpl
# compiler (pf_ZimplParityTool --backend inprocess, the way zimpl -t mps runs it), from a scratch copy of the folder;
# each must exit 0 and write its MPS model. None is left out: the models are found, not listed.
#
# Usage: pf_ZimplReferenceExamples_Tests.sh <pf_ZimplParityTool>
# Exit status: 0 every model compiles, 1 one does not compile or none is found, 2 usage.
set -uo pipefail
TOOL="${1:-}"
[ -x "$TOOL" ] || { echo "pf_ZimplReferenceExamples_Tests.sh: name the pf_ZimplParityTool executable" >&2; exit 2; }
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
REF="$ROOT/examples/zimpl_reference"
SCRATCH="$(mktemp -d "${TMPDIR:-/tmp}/pf_zimpl_reference_XXXXXX")"
trap 'rm -rf "$SCRATCH"' EXIT
fails=0
ran=0
while IFS= read -r zpl; do
  rel="${zpl#"$REF"/}"
  name="$(basename "$zpl")"
  work="$SCRATCH/case_$ran"
  cp -r "$(dirname "$zpl")" "$work"
  ( cd "$work" && "$TOOL" --backend inprocess "$name" -t mps > "$SCRATCH/out_$ran.txt" 2> "$SCRATCH/err_$ran.txt" )
  rc=$?
  mps="$work/${name%.zpl}.mps"
  if [ "$rc" = 0 ] && [ -s "$mps" ]; then
    echo "PASS  $rel: compiles (exit 0; $(grep -c '' "$mps") lines of MPS)"
  else
    echo "FAIL  $rel: exit $rc$([ -s "$mps" ] || echo ', no MPS model written')"
    sed 's/^/      /' "$SCRATCH/err_$ran.txt" | head -5
    fails=$((fails + 1))
  fi
  ran=$((ran + 1))
done < <(find "$REF" -name '*.zpl' | LC_ALL=C sort)
if [ "$ran" = 0 ]; then echo "FAIL  no model found under $REF"; fails=1; fi
echo "RESULT: $([ "$fails" = 0 ] && echo PASS || echo FAIL) ($ran models compiled)"
[ "$fails" = 0 ]
