#!/usr/bin/env bash
#
# proof_word.sh -- THE RESULTS DOCUMENT'S PROOF WORD, read where the document keeps it. Sourced by the asserters.
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# The results document says whether its answer is a proof in ONE place: the TOP-LEVEL field `proofStatus`, in four
# words (pf_Vocabulary.h): `none`, `unproven`, `proven`, `proven_under_contract`. It is not a field of `overall`, and
# `proved` is not one of its words (that is a per-node entry's spelling, under provenance). An asserter that looks
# anywhere else, or compares with any other word, reads nothing and passes whatever the document claims.
#
#   document_proof_word <results.json>   prints the document's word; prints NOTHING when the file cannot be read,
#                                        is not an object, or carries no top-level proofStatus
#   proof_word_known <word>              status 0 when the word is one of the document's four
#   proof_word_withheld <word>           status 0 when the document claims NO proof: `none` or `unproven`. An empty
#                                        or unknown word is not a withheld proof: it is a document that did not say.

document_proof_word() {
  python3 - "$1" <<'PYEOF' 2>/dev/null
import json, sys
try:
    doc = json.load(open(sys.argv[1]))
except Exception:
    sys.exit(0)
if not isinstance(doc, dict):
    sys.exit(0)
word = doc.get("proofStatus")
if isinstance(word, str):
    print(word)
PYEOF
}

proof_word_known() {
  case "${1:-}" in
    none|unproven|proven|proven_under_contract) return 0 ;;
    *) return 1 ;;
  esac
}

proof_word_withheld() {
  case "${1:-}" in
    none|unproven) return 0 ;;
    *) return 1 ;;
  esac
}
