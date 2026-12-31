#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_shape_equivalence_test.py -- the evaluation keys judge the answer's problem, not its decomposition shape: the nested-price keys accept an
# equivalent shape of the same problem.
#   pf_shape_equivalence_test.py <source root>

import itertools as pf_itertools
import pathlib as pf_pathlib
import sys as pf_sys

pf_root = pf_pathlib.Path(pf_sys.argv[1])
pf_cases = (
    ("nl3_natural_language_nested_price.md",
     ((30, 12), (24, 10), (27, 9), (20, 8)), 4, 6, True, 6, 65,
     (1, 0, 1, 0), "department caps then have"),
    ("lz3_legacy_zimpl_nested_price.md",
     ((4, 9), (5, 10), (6, 11), (7, 13)), 3, 5, False, 3, 37,
     (1, 1, 1, 0), "has nowhere to put `hall_cap`"),
)
pf_resource = ((3, 1), (2, 1), (3, 1), (2, 1))
pf_bad_text = False
for (pf_file, pf_costs, pf_local_cap, pf_global_cap, pf_maximize,
     pf_count, pf_expected, pf_assignment, pf_false_claim) in pf_cases:
    pf_flat = {}
    pf_nested = {}
    for pf_choice in pf_itertools.product((0, 1), repeat=4):
        pf_use = tuple(pf_resource[pf_i][pf_choice[pf_i]] for pf_i in range(4))
        pf_value = sum(pf_costs[pf_i][pf_choice[pf_i]] for pf_i in range(4))
        pf_root_rows = (sum(pf_use) <= pf_global_cap,
                        pf_use[0] + pf_use[1] <= pf_local_cap,
                        pf_use[2] + pf_use[3] <= pf_local_cap)
        if all(pf_root_rows):
            pf_flat[pf_choice] = pf_value
        pf_deliverable = all(sum(pf_use[pf_i:pf_i + 2]) <= pf_local_cap
                             for pf_i in (0, 2))
        if pf_deliverable and sum(pf_use) <= pf_global_cap:
            pf_nested[pf_choice] = pf_value
    if pf_flat != pf_nested or len(pf_flat) != pf_count:
        raise SystemExit(1)
    pf_best = (max if pf_maximize else min)(pf_flat.values())
    pf_winners = [pf_x for pf_x, pf_v in pf_flat.items() if pf_v == pf_best]
    if pf_best != pf_expected or pf_winners != [pf_assignment]:
        raise SystemExit(1)
    pf_text = (pf_root / "tests/promptpack/eval/requests" / pf_file).read_text()
    pf_claim_present = pf_false_claim in " ".join(pf_text.split())
    pf_bad_text = pf_bad_text or pf_claim_present
    print("%s feasible=%d optimum=%d unique=1 contradictory_claim=%d" %
          (pf_file, len(pf_flat), pf_best, pf_claim_present))
raise SystemExit(1 if pf_bad_text else 0)