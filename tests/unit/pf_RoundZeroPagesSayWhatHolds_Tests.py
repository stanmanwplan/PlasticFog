#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_RoundZeroPagesSayWhatHolds_Tests.py -- the pages that state the close at round zero on a linear root's incumbent
# say what the code requires and no more: the master's own value is set aside there whether or not its point passed the
# point check; a count of the campaigns closed at round zero reads both of the lines that record a close; and the word
# asserts what the checks and the close hold, each at its own tolerance -- every row and every bound at the point check's,
# every armed copy row at the copy-row tolerance, the value within the close's absolute tolerance of L(u*) -- and not a
# value at or above the exact optimum; and an answer at the contract's 1e-9 that closed at its seeds closed under the
# close of the contract's section, its absolute clause at the larger of the strict test's and the contract's scale, not
# under the strict test as it stands, and one that closed by pricing after the admission closed under the search's own
# stop. Each text is read with its comment markers and line breaks removed, and a table's
# escaped bar as a bar, so a sentence wrapped across lines or set in a table reads as one.
#   pf_RoundZeroPagesSayWhatHolds_Tests.py <source root>

import pathlib as pf_pathlib
import re as pf_re
import sys as pf_sys

pf_Contract = "docs/configuration/correctness_contract.md"
pf_Engines = "docs/configuration/oracle_and_engines.md"
# a close at round zero is on one of two lines: the close on the master's value or the close on the incumbent
pf_CountBoth = ("A count of the campaigns closed at round zero reads both lines: `PF_ORACLE_INTEGER event=round_zero ... "
                "closed=1` and `PF_SEEDS_CLOSE event=decided ... closed=1`")
# what the word asserts where the node closes on its incumbent, and what it does not: the rows and bounds at the point
# check's tolerance, each on its own scale (pf_ContractCandidateRowTolScale); the armed copy rows at pf_ContractCopyRowTol
# x max(1, max|x_b|); the value within pf_ContractSeedsCloseTol of L(u*) at a root
pf_AssertsRows = ("the word asserts that the published point holds every row and every bound within "
                  "`pf.contract.row_tol` or the contract's tolerance, `pf.oracle.point_contract`, whichever is larger, "
                  "each on its own scale (")
pf_AssertsCopyAndValue = ("section 4, the point check), every armed copy row within the copy-row tolerance, "
                          "`1e-6 x max(1, max|x_b|)`, and that its value lies within the close's absolute tolerance of "
                          "L(u*), the larger of 1e-6 and `tol x max(1, |master|)`; it does not assert that the value is "
                          "at or above the exact optimum.")
# an answer at pf.oracle.point_contract=1e-9: the close it closed under where it closed at its seeds, the stop it
# closed under where it closed by pricing after the admission, and the seven as measured against 1e-6
pf_ClosedUnder = ("Where it closed at its seeds, its bound is valid, and it closed under the close as this section gives "
                  "it (the close, above), the absolute clause at the larger of the strict test's (1e-6 at a root, 1e-5 "
                  "at a mid) and `tol x max(1, |master|)`.")
pf_ClosedByPricing = ("Where it closed by pricing after the admission, its bound is valid, the point it publishes is the "
                      "last candidate the point check accepted, at the same 1e-9, and it closed under the search's own "
                      "stop")
pf_SevenAgainstStrict = ("Measured on the release commit over the seven revisions named below, four incumbents lie "
                         "within 1e-6 of L(u*), and the other three lie 1.237e-06 and, twice, 1.589e-06 above it, each "
                         "within its own tolerance.")
# L(u*) is formed from the children's answers as computed: the seven answers' objectives against direct exact solves
pf_Measured = ("the seven answers' objectives lie between 1.975e-11 and 1.686e-10, relative, from the optimum of a direct "
               "exact solve of the same model")
# and, measured on an earlier build, how far L(u*) itself lay above the direct optimum: the evidence that the word does
# not assert a value at or above the exact optimum
pf_MeasuredEarlier = ("Measured on an earlier build against six direct exact solves of these root models, L(u*) lay above "
                      "the direct optimum in two, by 3.0e-07 and 3.8e-08.")

# (file, sentence the text must not hold): a master's point said to have missed the check, which the step does not
# read; the bound the close reads called valid, where it is L(u*) as computed; every row, bound and armed copy row
# said to be held at the contract's tolerance, and the value at that tolerance x max(1, |master|), where each has its own
pf_Withdrawn = [
    (pf_Contract, "its point missed the point check, so its value bounds nothing"),
    (pf_Contract, "closed on its incumbent's own value and the valid bound"),
    (pf_Engines, "within the same absolute tolerance of the valid bound, either side"),
    (pf_Contract, "every row, bound and armed copy row within the contract's tolerance"),
    (pf_Engines, "every row, bound and armed copy row within the contract's tolerance"),
    (pf_Contract, "and that its value lies within that tolerance x max(1, |master|) of L(u*)"),
    (pf_Engines, "and that its value lies within that tolerance x max(1, |master|) of L(u*)"),
    (pf_Engines, "and it closed under the strict test as it stands"),
]
# (file, sentence the text must hold)
pf_Stated = [
    (pf_Contract, "The master's own value is set aside there whether or not its point passed the point check"),
    (pf_Contract, "where it passed and lies above L(u*) by more than that tolerance, a checked point nearer the bound is "
                  "offered"),
    (pf_Contract, pf_CountBoth),
    (pf_Engines, pf_CountBoth),
    (pf_Contract, pf_AssertsRows), (pf_Contract, pf_AssertsCopyAndValue), (pf_Contract, pf_Measured),
    (pf_Contract, pf_MeasuredEarlier),
    (pf_Engines, pf_AssertsRows), (pf_Engines, pf_AssertsCopyAndValue), (pf_Engines, pf_Measured),
    (pf_Engines, pf_MeasuredEarlier),
    (pf_Engines, pf_ClosedUnder), (pf_Engines, pf_ClosedByPricing), (pf_Engines, pf_SevenAgainstStrict),
]


def pf_text(pf_root, pf_name):
    pf_raw = (pf_root / pf_name).read_text(encoding="utf-8")
    pf_raw = pf_re.sub(r"(?m)^\s*(?:/\*\*|\*/|\*|//+)\s?", " ", pf_raw)
    return " ".join(pf_raw.replace("\\|", "|").split())


def pf_main():
    pf_root = pf_pathlib.Path(pf_sys.argv[1])
    pf_texts = {}
    pf_failures = 0
    for pf_name, pf_sentence in pf_Withdrawn:
        pf_body = pf_texts.setdefault(pf_name, pf_text(pf_root, pf_name))
        pf_held = pf_sentence in pf_body
        print("withdrawn=%d %s :: %s" % (int(not pf_held), pf_name, pf_sentence[:70]))
        pf_failures += int(pf_held)
    for pf_name, pf_sentence in pf_Stated:
        pf_body = pf_texts.setdefault(pf_name, pf_text(pf_root, pf_name))
        pf_held = pf_sentence in pf_body
        print("stated=%d %s :: %s" % (int(pf_held), pf_name, pf_sentence[:70]))
        pf_failures += int(not pf_held)
    print("failures=%d" % pf_failures)
    return 0 if pf_failures == 0 else 1


if __name__ == "__main__":
    try:
        pf_sys.exit(pf_main())
    except (OSError, IndexError) as pf_error:
        print(str(pf_error), file=pf_sys.stderr)
        pf_sys.exit(1)
