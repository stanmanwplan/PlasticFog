#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_FarmGuideMatchesTheDesign_Tests.py -- the speculative farming user guide describes the document's engine attribute
# as the design page does (where it comes from), and rejected_cost as what it is in this build (always 0, no child
# reduced-cost claim to compare, not evidence); the source binds the attribute and verifies a column without a child's
# claim.
#   pf_FarmGuideMatchesTheDesign_Tests.py <source root>

import pathlib
import re
import sys

pf_root = pathlib.Path(sys.argv[1])
pf_guide = (pf_root / "docs/design/speculative_farming_user_guide.md").read_text()
pf_design = (pf_root / "docs/design/speculative_farming.md").read_text()
pf_source = (pf_root / "pf_DecompApp.cpp").read_text()

def pf_cell(pf_text, pf_field):
    pf_rows = [pf_row for pf_row in pf_text.splitlines() if pf_row.startswith("| `" + pf_field + "` |")]
    if len(pf_rows) != 1:
        raise RuntimeError("field row is not unique: " + pf_field)
    return pf_rows[0].split("|", 2)[2].rsplit("|", 1)[0].strip()

# the guide names the design page beside its section number; the design names the section alone
pf_engine = re.sub(r"\(`speculative_farming\.md` (section \d+(?:\.\d+)*)\)", r"(\1)", pf_cell(pf_guide, "engine"))
pf_engine_ok = pf_engine == pf_cell(pf_design, "engine")
pf_cost_ok = ("always 0 in this build" in pf_cell(pf_guide, "rejected_cost")
              and "no child reduced-cost claim to compare" in pf_cell(pf_guide, "rejected_cost")
              and "is not evidence" in pf_guide
              and "no reduced cost of the child's own" in pf_design)
pf_binding_ok = 'else if (field == "engine")  spec.engine = attribute_it->second;' in pf_source
pf_calls = []
for pf_match in re.finditer(r"pf_VerifyColumn\s*\(", pf_source):
    pf_depth = 1
    pf_count = 1
    pf_pos = pf_match.end()
    pf_start = pf_pos
    while pf_depth:
        pf_char = pf_source[pf_pos]
        if pf_char in "([{":
            pf_depth += 1
        elif pf_char in ")]}":
            pf_depth -= 1
        elif pf_char == "," and pf_depth == 1:
            pf_count += 1
        pf_pos += 1
    if pf_source[pf_start:pf_pos - 1].strip():
        pf_calls.append(pf_count)
pf_no_claim = bool(pf_calls) and all(pf_count == 5 for pf_count in pf_calls)
print("engine_provenance=" + str(int(pf_engine_ok)))
print("cost_interpretation=" + str(int(pf_cost_ok)))
print("document_engine_producer=" + str(int(pf_binding_ok)))
print("verifier_without_child_claim=" + str(int(pf_no_claim)))
raise SystemExit(0 if pf_engine_ok and pf_cost_ok and pf_binding_ok and pf_no_claim else 1)
sys.exit(0 if (pf_engine_ok and pf_cost_ok and pf_binding_ok and pf_no_claim) else 1)
