#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_ProvenIntervalKeepsLowerEndpoint_Tests.py -- a round is exact only when no answered block's proven reply carries a
# lower bound below its point beyond the allowance 1e-12 x max(1, |point|); within it the reply stands as proven and the
# bound formed from the round takes the carried bound, never the point.
#
# The round's lambdas (bestValueOf, tokenOf, inexactBlocks, keepCarriedBounds), the allowance and the repeated-request
# guard's read of them are compiled from the product's sources with stand-ins. With 4 and with 16 children answering
# proven at point price 0 and a carried bound -7.5e-6, every block stays inexact and the bound's correction is
# -N x 7.5e-6; a point equal to its bound, a point below its bound and zero minima are exact; a bound with no point is
# inexact; a bound 5e-13 below the point is within the allowance -- exact, each block's best column carrying -5e-13, the
# bound -N x 5e-13, N replies counted, the largest 5e-13 -- and one 2e-12 below is not; at the point 1e6 the allowance
# is 1e-6: a bound 5e-7 below stands, 2e-6 below does not.
#   pf_ProvenIntervalKeepsLowerEndpoint_Tests.py --root <source root> [--compiler <c++>]
import argparse
import pathlib
import subprocess
import tempfile

pf_parser = argparse.ArgumentParser()
pf_parser.add_argument("--root", required=True)
pf_parser.add_argument("--source")
pf_parser.add_argument("--compiler", default="c++")
pf_args = pf_parser.parse_args()
pf_root = pathlib.Path(pf_args.root)
pf_source = pathlib.Path(pf_args.source) if pf_args.source else pf_root / "pf_DecompApp.cpp"

def pf_extract(pf_text, pf_signature, pf_semicolon=False):
    if pf_text.count(pf_signature) != 1:
        raise SystemExit("expected one definition: " + pf_signature)
    pf_begin = pf_text.index(pf_signature)
    pf_open = pf_text.index("{", pf_begin)
    pf_end = pf_open + 1
    pf_depth = 1
    while pf_depth:
        if pf_text[pf_end] == "{":
            pf_depth += 1
        elif pf_text[pf_end] == "}":
            pf_depth -= 1
        pf_end += 1
    if pf_semicolon:
        if pf_text[pf_end] != ";":
            raise SystemExit("expected lambda terminator")
        pf_end += 1
    return pf_text[pf_begin:pf_end]

pf_text = pf_source.read_text()
pf_lambdas = "\n".join(pf_extract(pf_text, pf_signature, True) for pf_signature in (
    "const auto bestValueOf = [&](int b, double& value) -> bool",
    "const auto tokenOf = [&](int b) -> std::string",
    "const auto inexactBlocks = [&]() -> std::vector<int>",
    "const auto keepCarriedBounds = [&](unsigned long& accepted, double& largest)",
))
pf_loopEnd = pf_text.index("pf_ReaskLoopState& ls = m_ReaskLoop[whichBlock];")
pf_loopBegin = pf_text.rfind("const bool inexact =", 0, pf_loopEnd)
if pf_loopBegin < 0 or pf_loopEnd - pf_loopBegin > 500:
    raise SystemExit("expected repeated-request classification")
pf_loopPredicate = pf_text[pf_loopBegin:pf_loopEnd]
pf_proof = pf_extract((pf_root / "pf_RoundExactness.h").read_text(),
    "inline bool pf_ReplyTokenKeepsRoundExact(const std::string& retCodeValue)")
pf_allowance = pf_extract((pf_root / "pf_PricingRules.h").read_text(),
    "inline bool pf_CarriedBoundBelowPoint(double point, double bound)")
pf_term = pf_extract((pf_root / "pf_Contract.h").read_text(),
    "inline bool pf_ContractBlockTerm(bool ownBlock, bool replyStamped, bool replyProven, bool hasBound, double bound,")

pf_support = r'''
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <list>
#include <map>
#include <set>
#include <string>
#include <vector>
constexpr const char* PF_CLAIM_TOKEN_PROVEN = "proven";
struct DecompVar
{
    double pf_price = 0.0;
    double getReducedCost() const { return pf_price; }
    void setReducedCost(double pf_value) { pf_price = pf_value; }
};
using DecompVarList = std::list<DecompVar*>;
'''
pf_before = r'''
int pf_case(int pf_count, double pf_point, double pf_bound,
            int pf_expectedInexact, double pf_expectedBound, const char* pf_name,
            bool pf_havePoint = true, unsigned long pf_expectedAccepted = 0UL, double pf_expectedLargest = 0.0)
{
    std::vector<DecompVar> pf_values(static_cast<std::size_t>(pf_count));
    std::map<int, DecompVarList> varsPerBlock;
    std::set<int> blocksAnswered;
    std::map<int, std::string> roundToken;
    std::map<int, double> roundLb;
    for (int pf_block = 0; pf_block < pf_count; ++pf_block)
    {
        pf_values[static_cast<std::size_t>(pf_block)].pf_price = pf_point;
        if (pf_havePoint) varsPerBlock[pf_block] = {&pf_values[static_cast<std::size_t>(pf_block)]};
        blocksAnswered.insert(pf_block);
        roundToken[pf_block] = "proven";
        roundLb[pf_block] = pf_bound;
    }
'''
pf_after = r'''
    const std::vector<int> pf_inexact = inexactBlocks();
    const std::vector<int>& stillInexact = pf_inexact;
    int pf_loopInexact = 0;
    for (int whichBlock = 0; whichBlock < pf_count; ++whichBlock)
    {
        const std::string tok = tokenOf(whichBlock);
''' + pf_loopPredicate + r'''
        pf_loopInexact += inexact ? 1 : 0;
    }
    unsigned long pf_accepted = 0UL;
    double pf_largest = 0.0;
    keepCarriedBounds(pf_accepted, pf_largest);
    double pf_filedBound = 0.0;
    for (int pf_block = 0; pf_block < pf_count; ++pf_block)
    {
        // an exact round's term is DIP's: its best column's reduced cost, the carried bound where one was kept
        double pf_use = pf_havePoint ? pf_values[static_cast<std::size_t>(pf_block)].pf_price : pf_point;
        if (!pf_inexact.empty())
        {
            if (!pf_ContractBlockTerm(false, true, true, true, pf_bound, pf_havePoint, pf_point, pf_use))
                return 1;
        }
        pf_filedBound += std::min(0.0, pf_use);
    }
    std::cout << std::setprecision(17) << pf_name << " children=" << pf_count
              << " inexact=" << pf_inexact.size() << " expected_inexact=" << pf_expectedInexact
              << " correction=" << pf_filedBound << " expected_correction=" << pf_expectedBound
              << " accepted=" << pf_accepted << " expected_accepted=" << pf_expectedAccepted
              << " largest=" << pf_largest << " expected_largest=" << pf_expectedLargest << '\n';
    if (pf_inexact.size() != static_cast<std::size_t>(pf_expectedInexact)) return 1;
    if (pf_accepted != pf_expectedAccepted || pf_largest != pf_expectedLargest) return 1;
    if (pf_loopInexact != pf_expectedInexact) return 1;
    return std::fabs(pf_filedBound - pf_expectedBound) <= 1.0e-18 ? 0 : 1;
}
int main()
{
    int pf_failures = 0;
    for (const int pf_count : {4, 16})
    {
        const double pf_delta = 7.5e-6;
        pf_failures += pf_case(pf_count, 0.0, -pf_delta, pf_count, -pf_count * pf_delta, "bounded_proven");
        pf_failures += pf_case(pf_count, -pf_delta, -pf_delta, 0, -pf_count * pf_delta, "point_equals_bound");
        pf_failures += pf_case(pf_count, -pf_delta, 0.0, 0, -pf_count * pf_delta, "point_below_bound");
        pf_failures += pf_case(pf_count, 0.0, 0.0, 0, 0.0, "origin_exact");
        pf_failures += pf_case(pf_count, 0.0, -pf_delta, pf_count, -pf_count * pf_delta, "bound_without_point", false);
        pf_failures += pf_case(pf_count, 0.0, -5.0e-13, 0, -pf_count * 5.0e-13, "within_allowance", true,
                               static_cast<unsigned long>(pf_count), 5.0e-13);
        pf_failures += pf_case(pf_count, 0.0, -2.0e-12, pf_count, -pf_count * 2.0e-12, "beyond_allowance");
    }
    // the allowance scales with the point: at 1e6 it is 1e-6 (the terms are not negative: the correction is 0)
    pf_failures += pf_case(4, 1.0e6, 1.0e6 - 5.0e-7, 0, 0.0, "scaled_within", true, 4UL, 1.0e6 - (1.0e6 - 5.0e-7));
    pf_failures += pf_case(4, 1.0e6, 1.0e6 - 2.0e-6, 4, 0.0, "scaled_beyond");
    return pf_failures == 0 ? 0 : 1;
}
'''
with tempfile.TemporaryDirectory(prefix="pf_bounded_round_") as pf_temporary:
    pf_dir = pathlib.Path(pf_temporary)
    pf_cpp = pf_dir / "pf_test.cpp"
    pf_binary = pf_dir / "pf_test"
    pf_cpp.write_text(pf_support + "\n" + pf_proof + "\n" + pf_allowance + "\n" + pf_term + "\n"
                      + pf_before + "\n" + pf_lambdas + "\n" + pf_after)
    subprocess.run([pf_args.compiler, "-std=c++17", "-O0", "-ffp-contract=off",
                    str(pf_cpp), "-o", str(pf_binary)], check=True)
    pf_result = subprocess.run([str(pf_binary)], check=False)
    raise SystemExit(pf_result.returncode)