#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_native_cost_oracle.py -- the nested-price golden's native cost tells its modes apart: its line_plans resource carries a cost, so the
# cost at the deliverable modes is the document's own, not zero at every feasible assignment.
#   pf_native_cost_oracle.py <source root>

import itertools as pf_itertools
import json as pf_json
import pathlib as pf_pathlib
import sys as pf_sys


def pf_rows(pf_text):
    return [pf_line.split() for pf_line in pf_text.splitlines()
            if pf_line.strip() and not pf_line.lstrip().startswith("#")]


pf_root = pf_pathlib.Path(pf_sys.argv[1])
pf_example = pf_root / "promptpack/examples/natural_language/nested_price"
pf_document = pf_json.loads((pf_example / "document.json").read_text())
pf_envelope = pf_json.loads((pf_example / "envelope.json").read_text())
if pf_envelope["payload"]["document"] != pf_document:
    raise SystemExit("document_envelope_equal=0 expected=1")
pf_data = pf_document["resources"]["data"]
pf_modes = {
    (pf_site, pf_mode): (float(pf_cost), float(pf_slots))
    for pf_site, pf_mode, pf_cost, pf_slots
    in pf_rows(pf_data["modes"]["source"]["inline"])
}
pf_costs = {
    (pf_line, pf_plan): float(pf_cost)
    for pf_line, pf_plan, pf_cost
    in pf_rows(pf_data["line_plans"]["source"]["inline"])
}
pf_realizes = pf_rows(pf_data["realizes"]["source"]["inline"])
pf_lines = sorted({pf_line for pf_line, pf_plan in pf_costs})
pf_choices = [[pf_key for pf_key in pf_costs if pf_key[0] == pf_line]
              for pf_line in pf_lines]
pf_inner = []
pf_complete = []
pf_budget = float(pf_rows(pf_data["rmp"]["source"]["inline"])[0][0])
for (pf_site, pf_mode), (pf_hq_cost, pf_slots) in pf_modes.items():
    pf_required = {(pf_line, pf_plan)
                   for pf_owner, pf_name, pf_line, pf_plan in pf_realizes
                   if (pf_owner, pf_name) == (pf_site, pf_mode)}
    for pf_selected in pf_itertools.product(*pf_choices):
        if not pf_required.issubset(pf_selected):
            continue
        if sum(pf_plan in {"p1", "q1"}
               for pf_line, pf_plan in pf_selected) > 1:
            continue
        pf_native = sum(pf_costs[pf_key] for pf_key in pf_selected)
        pf_inner.append((pf_mode, pf_native))
        if pf_slots <= pf_budget:
            pf_complete.append((pf_mode, pf_hq_cost, pf_native))
pf_inner.sort()
pf_complete.sort()
print("inner=%r complete=%r" % (pf_inner, pf_complete))
if pf_inner != [("a", 7.0), ("c", 7.0)]:
    raise SystemExit("native_cost_on_deliverable_modes=0 expected=7")
if pf_complete != [("c", 6.0, 7.0)]:
    raise SystemExit("complete_expected=[('c', 6.0, 7.0)]")
if pf_document["problem"]["metadata"]["expectedObjective"] != "6.0":
    raise SystemExit("root_objective_expected=6.0")
print("native_cost_on_deliverable_modes=7 root_objective=6.0")