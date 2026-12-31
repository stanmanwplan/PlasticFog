#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_ResultsVocabularyDocs_Tests.py -- the results guide and the control plane's statuses list the four proof words
# (proven, proven_under_contract, unproven, none) and both contract families (app<tol>, shipped_models); a priced
# stand-in's word is unproven; the objective's presence is read from the field, not from the status.
#   pf_ResultsVocabularyDocs_Tests.py <source root>

from pathlib import Path as pf_Path
import re as pf_re
import sys as pf_sys

pf_root = pf_Path(pf_sys.argv[1]).resolve()


def pf_read(pf_name):
    pf_path = pf_root / pf_name
    if not pf_path.is_file():
        pf_path = pf_root / "spec" / pf_name
    return pf_path.read_text(encoding="utf-8")


def pf_section(pf_text, pf_start, pf_end):
    return pf_text.split(pf_start, 1)[1].split(pf_end, 1)[0]


pf_results = pf_section(pf_read("docs/design/run_policies_results_plane.md"),
                        "### 4.4 Reading a results document", "## 5. Replay equality")
pf_control = pf_section(pf_read("docs/design/control_plane.md"),
                        "**As of eng1b (19.B19b, B94).**", "A policy-free block's")
pf_contract = pf_read("docs/configuration/correctness_contract.md")
pf_when = pf_contract.split("WHEN `proven_under_contract`", 1)[1].split("\n\n", 1)[0]
pf_header = pf_read("pf_Results_Types.h")
pf_objective_end = pf_header.index("    double objectiveValue = 0.0;")
pf_objective_start = pf_header.rfind("    /**", 0, pf_objective_end)
pf_objective = pf_header[pf_objective_start:pf_objective_end]
pf_expected = {"proven", "proven_under_contract", "unproven", "none"}

pf_checks = {
    "results_four_words": set(pf_re.findall(r"`(proven|proven_under_contract|unproven|none)`", pf_results)) == pf_expected,
    "results_contract_named": all(pf_word in pf_results for pf_word in ("`contract`", "`app<tol>`", "`shipped_models`")),
    "control_four_words": set(pf_re.findall(r"`(proven|proven_under_contract|unproven|none)`", pf_control)) == pf_expected,
    "control_contract_names": all(pf_word in pf_control for pf_word in ("contract=app<tol>", "contract=shipped_models")),
    "control_stand_in_truth": "| `feasible`, a stand-in actually priced a block | 10 | `unproven` |" in pf_control and "| `optimal`, a block substituted | 11 | `proven` |" not in pf_control,
    "contract_families": "`app<tol>`" in pf_when and "`shipped_models`" in pf_when,
    "sparse_objective_presence": 'marksAbsent("objectiveValue")' in pf_objective and "sparse" in pf_objective and "zero" in pf_objective,
    "field_presence_not_status": "on an infeasible, unbounded or error result" not in pf_results and "presence from the status alone" in pf_results,
}
for pf_name, pf_ok in pf_checks.items():
    print(f"{pf_name}={int(pf_ok)}")
raise SystemExit(0 if all(pf_checks.values()) else 1)
pf_sys.exit(0 if all(pf_checks.values()) else 1)
