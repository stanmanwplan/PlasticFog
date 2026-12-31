#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_PhaseOneBoundFormation_Tests.py -- the phase-I bound a node closed infeasible over inexact replies is judged by is
# formed with each block's lower endpoint: the phase-I master's objective plus, per block, min(0, term - alpha), the
# term the lower of a reply's carried bound and its point, a proven reply's point, and no bound at all where a block has
# neither.
#
# The round's phase-I block (pf_DecompApp.cpp, `double phase1Bound`), its lambdas (alphaOf, bestValueOf, tokenOf), the
# block term (pf_ContractBlockTerm), the proof word's reading and the rule that judges the bound
# (pf_InexactInfeasibilityHolds) are compiled from the product's sources with stand-ins. Phase I, the master's objective
# 1.0, alpha 0 for both blocks; block A proven at 0.5; block B inner_truncated with the point 0.2:
#   bound_holds       B's carried bound -0.9: the bound is 1.0 - 0.9, above DIP's PhaseIObjTol 0.0005: it holds
#   bound_fails       B's carried bound -1.2: the bound is 1.0 - 1.2, below it: it does not hold
#   no_term           B carries neither a proof nor a bound: no bound is formed
# A block's point in place of its lower endpoint, or the blocks' terms dropped, reads 1.0 in all three.
#   pf_PhaseOneBoundFormation_Tests.py --root <source root> [--compiler <c++>]
import argparse
import pathlib
import subprocess
import tempfile

pf_parser = argparse.ArgumentParser()
pf_parser.add_argument("--root", required=True)
pf_parser.add_argument("--compiler", default="c++")
pf_args = pf_parser.parse_args()
pf_root = pathlib.Path(pf_args.root)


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


pf_text = (pf_root / "pf_DecompApp.cpp").read_text()
pf_lambdas = "\n".join(pf_extract(pf_text, pf_signature, True) for pf_signature in (
    "const auto alphaOf = [&](int b) -> double",
    "const auto bestValueOf = [&](int b, double& value) -> bool",
    "const auto tokenOf = [&](int b) -> std::string",
))
pf_block = pf_extract(pf_text, "double phase1Bound = -std::numeric_limits<double>::infinity();")
pf_proof = pf_extract((pf_root / "pf_RoundExactness.h").read_text(),
    "inline bool pf_ReplyTokenKeepsRoundExact(const std::string& retCodeValue)")
pf_term = pf_extract((pf_root / "pf_Contract.h").read_text(),
    "inline bool pf_ContractBlockTerm(bool ownBlock, bool replyStamped, bool replyProven, bool hasBound, double bound,")
pf_holds = pf_extract((pf_root / "pf_PricingRules.h").read_text(),
    "inline bool pf_InexactInfeasibilityHolds(bool infeasible, bool phase1, double phase1Bound, double phaseIObjTol)")

pf_support = r"""
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <limits>
#include <list>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>
constexpr const char* PF_CLAIM_TOKEN_PROVEN = "proven";
struct DecompVar
{
    double pf_price = 0.0;
    double getReducedCost() const { return pf_price; }
};
using DecompVarList = std::list<DecompVar*>;
namespace pf_HarnessMarks
{
inline std::string formatFullPrecision(double pf_value)
{
    std::ostringstream pf_out;
    pf_out << std::setprecision(17) << pf_value;
    return pf_out.str();
}
}
struct pf_StandInAlgo
{
    double pf_masterObjective = 0.0;
    double getMasterObjValue() const { return pf_masterObjective; }
    int getNodeIndex() const { return 0; }
};
struct pf_StandInGuard
{
    bool budgetHit = false;
};
bool pf_InexactGuardEnabled() { return true; }
"""
pf_before = r"""
// One round at a node in phase I, nothing improving: block 0 (A) and block 1 (B), both children's.
double pf_round(bool pf_bHasBound, double pf_bBound, const char* pf_bToken)
{
    const std::size_t guardBaseRows = 0U;
    const bool m_HaveCapturedDuals = false;
    const std::vector<double> m_CapturedDuals;
    std::vector<DecompVar> pf_values(2U);
    pf_values[0].pf_price = 0.5;
    pf_values[1].pf_price = 0.2;
    std::map<int, DecompVarList> varsPerBlock;
    varsPerBlock[0] = {&pf_values[0]};
    varsPerBlock[1] = {&pf_values[1]};
    std::map<int, std::string> roundToken;
    roundToken[0] = "proven";
    roundToken[1] = pf_bToken;
    std::map<int, double> roundLb;
    if (pf_bHasBound) roundLb[1] = pf_bBound;
    const std::vector<int> blocks = {0, 1};
    const std::set<int> m_LocalBlocks;
    const std::vector<int> stillInexact = {1};
    const bool improvingNow = false;
    const bool guardPhase1 = true;
    pf_StandInAlgo pf_algo;
    pf_algo.pf_masterObjective = 1.0;
    const pf_StandInAlgo* const guardAlgo = &pf_algo;
    const int pf_masterStandIn = 0;
    const int* const guardMaster = &pf_masterStandIn;
    pf_StandInGuard m_Guard;
    const int m_BatchRound = 3;
"""
pf_after = r"""
    return phase1Bound;
}
int pf_case(const char* pf_name, bool pf_bHasBound, double pf_bBound, const char* pf_bToken, bool pf_expectFormed,
            double pf_expectBound, bool pf_expectHolds)
{
    const double pf_bound = pf_round(pf_bHasBound, pf_bBound, pf_bToken);
    const bool pf_formed = pf_bound > -std::numeric_limits<double>::infinity();
    const bool pf_holdsNow = pf_InexactInfeasibilityHolds(true, true, pf_bound, 0.0005);
    std::cout << std::setprecision(17) << pf_name << " formed=" << pf_formed << " bound=" << pf_bound
              << " holds=" << pf_holdsNow << " expected_formed=" << pf_expectFormed
              << " expected_bound=" << pf_expectBound << " expected_holds=" << pf_expectHolds << "\n";
    if (pf_formed != pf_expectFormed || pf_holdsNow != pf_expectHolds) return 1;
    return (!pf_expectFormed || pf_bound == pf_expectBound) ? 0 : 1;
}
int main()
{
    int pf_failures = 0;
    pf_failures += pf_case("bound_holds", true, -0.9, "inner_truncated", true, 1.0 + (-0.9), true);
    pf_failures += pf_case("bound_fails", true, -1.2, "inner_truncated", true, 1.0 + (-1.2), false);
    pf_failures += pf_case("no_term", false, 0.0, "inner_truncated", false, 0.0, false);
    std::cout << (pf_failures == 0 ? "phase-I bound: GREEN" : "phase-I bound: RED") << "\n";
    return pf_failures == 0 ? 0 : 1;
}
"""
with tempfile.TemporaryDirectory(prefix="pf_phase_one_bound_") as pf_temporary:
    pf_dir = pathlib.Path(pf_temporary)
    pf_cpp = pf_dir / "pf_test.cpp"
    pf_binary = pf_dir / "pf_test"
    pf_cpp.write_text(pf_support + "\n" + pf_proof + "\n" + pf_term + "\n" + pf_holds + "\n" + pf_before + "\n"
                      + pf_lambdas + "\n" + pf_block + "\n" + pf_after)
    subprocess.run([pf_args.compiler, "-std=c++17", "-O0", "-ffp-contract=off",
                    str(pf_cpp), "-o", str(pf_binary)], check=True)
    pf_result = subprocess.run([str(pf_binary)], check=False)
    raise SystemExit(pf_result.returncode)
