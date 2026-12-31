#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_PublicModelTrustDocs_Tests.py -- the oracle page, the capability statement and the contract header qualify their
# guarantees by the models they trust: a shipped model that differs from the true one can certify a wrong plan, probe
# agreement does not prove model identity, and a copy bound is valid only if the copies are relaxations.
#   pf_PublicModelTrustDocs_Tests.py <source root>
import pathlib as pf_pathlib
import sys as pf_sys


def pf_require(pf_condition, pf_message):
    if not pf_condition:
        raise AssertionError(pf_message)


def pf_read(pf_root, pf_name):
    return " ".join((pf_root / pf_name).read_text(encoding="utf-8").split())


def pf_main():
    pf_root = pf_pathlib.Path(pf_sys.argv[1])
    pf_true_plans = [(0, 0), (2, 0), (1, 10), (1, 1)]
    pf_shipped_plans = pf_true_plans[:3]
    pf_true_optimum = min(pf_cost for pf_t, pf_cost in pf_true_plans if pf_t == 1)
    pf_shipped_optimum = min(pf_cost for pf_t, pf_cost in pf_shipped_plans if pf_t == 1)
    pf_price = 0
    pf_true_price = min(pf_cost - pf_price * pf_t for pf_t, pf_cost in pf_true_plans)
    pf_shipped_price = min(pf_cost - pf_price * pf_t for pf_t, pf_cost in pf_shipped_plans)
    pf_require((pf_true_optimum, pf_shipped_optimum, pf_true_price, pf_shipped_price) ==
               (1, 10, 0, 0), "model-trust witness differs")
    pf_require((1, 10) in pf_true_plans, "certified plan must be truly feasible")
    pf_require((0, 0) in pf_shipped_plans and (2, 0) in pf_shipped_plans,
               "the shipped LP must retain its zero-cost t=1 convex combination")
    pf_neighbor_optimum = min(pf_cost for pf_t, pf_cost in pf_true_plans if pf_t == 1)
    pf_require(pf_neighbor_optimum == pf_true_optimum == 1, "faithful model neighbor differs")
    pf_true_copy_optimum = min([0, 1])
    pf_false_copy_bound = min([1])
    pf_require((pf_true_copy_optimum, pf_false_copy_bound) == (0, 1),
               "copy-relaxation witness differs")

    pf_oracle = pf_read(pf_root, "docs/configuration/oracle_and_engines.md")
    pf_capability = pf_read(pf_root, "docs/capability_statement.md")
    pf_header = pf_read(pf_root, "pf_Contract.h")
    pf_require("The oracle cannot make a campaign wrong" not in pf_oracle,
               "unconditional oracle guarantee remains")
    pf_require("A definition outside the verified set does not produce a wrong answer" not in pf_capability,
               "unconditional capability guarantee remains")
    pf_require("it cannot make one wrong" not in pf_header,
               "unconditional copy declaration guarantee remains")
    for pf_text in (pf_oracle, pf_capability):
        pf_require("Probe agreement does not prove model identity" in pf_text,
                   "model identity qualification is missing")
    pf_require("valid_if=copies_are_relaxations" in pf_header and
               "validity depends on the declaration being true" in pf_header,
               "copy bound condition is missing")
    print("true_optimum=1 shipped_optimum=10 true_price=0 shipped_price=0 "
          "true_copy_optimum=0 false_copy_bound=1 public_qualifications=3")
    return 0


if __name__ == "__main__":
    try:
        pf_sys.exit(pf_main())
    except (AssertionError, OSError, IndexError) as pf_error:
        print(str(pf_error), file=pf_sys.stderr)
        pf_sys.exit(1)