#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_StandInEndClaimsNothing_Tests.py -- an infeasible or unbounded end over a stand-in claims nothing of the original
# problem: the envelope's status is `unknown` and its note says so, and a mid whose inner search ended infeasible over a
# stand-in replies no proof of an empty block.
#
# The manager's stand-in block (pf_RmpService_Solver_Manager.cpp, `const bool ownStandIn`), the two contract rules it
# reads (pf_Contract.h) and the mid's two conditions for a proven empty block (`proofStoodBefore` and the proved-empty
# branch) are compiled from the product's sources with stand-ins:
#   own_infeasible      own stand-in, infeasible: unknown, "no conclusion is claimed for the original problem"
#   below_unbounded     a stand-in a master below reported, unbounded: unknown
#   no_stand_in         no stand-in, infeasible: infeasible, nothing noted
#   override            a mandatory child proven empty (the override status), own stand-in, infeasible: unchanged
#   mid_own / mid_below an inner end infeasible over the mid's own stand-in, or one below it: no proof of an empty block
#   mid_exact           over exact children only: the proof stands (the control)
#   pf_StandInEndClaimsNothing_Tests.py --root <source root> [--compiler <c++>]
import argparse
import pathlib
import subprocess
import tempfile

pf_parser = argparse.ArgumentParser()
pf_parser.add_argument("--root", required=True)
pf_parser.add_argument("--compiler", default="c++")
pf_args = pf_parser.parse_args()
pf_root = pathlib.Path(pf_args.root)


def pf_braced(pf_text, pf_open):
    pf_depth = 0
    pf_at = pf_open
    while True:
        if pf_text[pf_at] == "{":
            pf_depth += 1
        elif pf_text[pf_at] == "}":
            pf_depth -= 1
            if pf_depth == 0:
                return pf_text[pf_open:pf_at + 1]
        pf_at += 1


def pf_function(pf_text, pf_signature):
    if pf_text.count(pf_signature) != 1:
        raise SystemExit("expected one definition: " + pf_signature)
    pf_begin = pf_text.index(pf_signature)
    pf_open = pf_text.index("{", pf_begin)
    return pf_text[pf_begin:pf_open] + pf_braced(pf_text, pf_open)


pf_manager = (pf_root / "pf_RmpService_Solver_Manager.cpp").read_text()
pf_marker = "const bool ownStandIn = (decompApp_ptr != nullptr && decompApp_ptr->standInPriced());"
if pf_manager.count(pf_marker) != 1:
    raise SystemExit("expected one stand-in block")
pf_block = pf_braced(pf_manager, pf_manager.rindex("{", 0, pf_manager.index(pf_marker)))
pf_stood_at = pf_manager.index("const bool proofStoodBefore = innerInfeasible")
pf_stood = pf_manager[pf_stood_at:pf_manager.index(";", pf_stood_at) + 1]
pf_proved_marker = "if (innerInfeasible\n\t\t\t\t&& !m_PfDecompApp_ptr->standInPriced()"
if pf_manager.count(pf_proved_marker) != 1:
    raise SystemExit("expected one proved-empty branch")
pf_proved_at = pf_manager.index(pf_proved_marker) + len("if ")
pf_depth = 0
pf_end = pf_proved_at
while True:
    if pf_manager[pf_end] == "(":
        pf_depth += 1
    elif pf_manager[pf_end] == ")":
        pf_depth -= 1
        if pf_depth == 0:
            break
    pf_end += 1
pf_proved = pf_manager[pf_proved_at:pf_end + 1]
pf_contract = (pf_root / "pf_Contract.h").read_text()
pf_rules = pf_function(pf_contract, "inline bool pf_ContractStandInBoundStands(") + "\n" + \
    pf_contract[pf_contract.index("inline bool pf_ContractValueInHand(double value)"):].split("\n", 1)[0] + "\n"

pf_support = r"""
#include <cmath>
#include <iostream>
#include <limits>
#include <sstream>
#include <string>
#include <vector>
#define PF_WORD_BOUND_SOURCE_NONE          "bound_source=none"
#define PF_WORD_STAND_IN                   "stand_in="
constexpr const char* PF_CLAIM_TOKEN_PROVEN = "proven";
enum class pf_SolveStatus { Unknown, Optimal, Feasible, Infeasible, Unbounded, TimeLimit, IterationLimit, Halted, Error };
struct pf_StandInEntry { unsigned long long subproblemServiceId = 0ULL; };
struct pf_StandInEnvelope
{
    pf_SolveStatus status = pf_SolveStatus::Unknown;
    std::vector<pf_StandInEntry> substitutedBlocks;
    double bestBound = 0.0;
    double gap = 0.0;
    std::vector<std::string> diagnostics;
};
struct pf_SubstitutionBelow { std::vector<unsigned long long> path; };
struct pf_StandInBelowList
{
    std::vector<pf_SubstitutionBelow> pf_entries;
    const std::vector<pf_SubstitutionBelow>& entriesFor(const std::string&) const { return pf_entries; }
};
struct pf_StandInApp
{
    bool pf_own = false;
    long long pf_belowFirst = -1LL;
    bool standInPriced() const { return pf_own; }
    long long standInBelowFirstRound() const { return pf_belowFirst; }
    std::string standInServices() const { return "301"; }
    bool windowBest(double& pf_bound, long long& pf_round) const { pf_bound = 5.0; pf_round = 1LL; return true; }
    bool standInBoundHave() const { return true; }
    long long standInFirstRound() const { return 3LL; }
    std::string standInBoundSource() const { return "window"; }
};
struct pf_StandInHonest { bool valid = false; bool budgetHit = false; long unguarded = 0L; };
const char* pf_MidReplyToken(bool, bool, bool) { return PF_CLAIM_TOKEN_PROVEN; }
"""
pf_program = pf_support + pf_rules + r"""
struct pf_EndCase
{
    pf_SolveStatus status;
    std::vector<std::string> notes;
};
pf_EndCase pf_end(bool pf_own, long long pf_belowFirst, pf_SolveStatus pf_status, bool useOverrideStatus)
{
    pf_StandInApp pf_app;
    pf_app.pf_own = pf_own;
    pf_app.pf_belowFirst = pf_belowFirst;
    const pf_StandInApp* const decompApp_ptr = &pf_app;
    pf_StandInEnvelope envelope;
    envelope.status = pf_status;
    pf_StandInBelowList m_SubstitutionsBelow;
    if (pf_belowFirst >= 0LL) m_SubstitutionsBelow.pf_entries.push_back(pf_SubstitutionBelow{{200ULL, 302ULL}});
    const auto campaignToken = []() { return std::string("aaaaaaaaaaaaaaaa"); };
    bool pfUnknownCarries = false;
    const unsigned long long m_RmpServiceId = 1038ULL;
    const bool m_IsMid = false;
""" + pf_block + r"""
    (void)pfUnknownCarries;
    return pf_EndCase{envelope.status, envelope.diagnostics};
}
bool pf_midProof(bool pf_own, long long pf_belowFirst)
{
    pf_StandInApp pf_app;
    pf_app.pf_own = pf_own;
    pf_app.pf_belowFirst = pf_belowFirst;
    const pf_StandInApp* const m_PfDecompApp_ptr = &pf_app;
    const bool innerInfeasible = true;
    const bool truncatedInner = false;
    const bool innerClaimsProven = true;
    const pf_StandInHonest honest;
    """ + pf_stood + r"""
    const bool pf_proved = """ + pf_proved + r""";
    return proofStoodBefore || pf_proved;
}
int main()
{
    int pf_failures = 0;
    const auto pf_named = [](pf_SolveStatus pf_s) {
        return pf_s == pf_SolveStatus::Unknown ? "unknown" : pf_s == pf_SolveStatus::Infeasible ? "infeasible"
             : pf_s == pf_SolveStatus::Unbounded ? "unbounded" : pf_s == pf_SolveStatus::Feasible ? "feasible" : "other";
    };
    const auto pf_says = [](const pf_EndCase& pf_c, const std::string& pf_words) {
        for (const std::string& pf_note : pf_c.notes) if (pf_note.find(pf_words) != std::string::npos) return true;
        return false;
    };
    const pf_EndCase pf_ownInf = pf_end(true, -1LL, pf_SolveStatus::Infeasible, false);
    const pf_EndCase pf_belowUnb = pf_end(false, 2LL, pf_SolveStatus::Unbounded, false);
    const pf_EndCase pf_none = pf_end(false, -1LL, pf_SolveStatus::Infeasible, false);
    const pf_EndCase pf_override = pf_end(true, -1LL, pf_SolveStatus::Infeasible, true);
    std::cout << "own_infeasible status=" << pf_named(pf_ownInf.status) << " notes=" << pf_ownInf.notes.size() << "\n"
              << "below_unbounded status=" << pf_named(pf_belowUnb.status) << "\n"
              << "no_stand_in status=" << pf_named(pf_none.status) << " notes=" << pf_none.notes.size() << "\n"
              << "override status=" << pf_named(pf_override.status) << "\n";
    if (pf_ownInf.status != pf_SolveStatus::Unknown
        || !pf_says(pf_ownInf, "no conclusion is claimed for the original problem")) ++pf_failures;
    if (pf_belowUnb.status != pf_SolveStatus::Unknown) ++pf_failures;
    if (pf_none.status != pf_SolveStatus::Infeasible || !pf_none.notes.empty()) ++pf_failures;
    if (pf_override.status != pf_SolveStatus::Infeasible) ++pf_failures;
    const bool pf_midOwn = pf_midProof(true, -1LL), pf_midBelow = pf_midProof(false, 2LL), pf_midExact = pf_midProof(false, -1LL);
    std::cout << "mid_own proof=" << pf_midOwn << " mid_below proof=" << pf_midBelow << " mid_exact proof=" << pf_midExact << "\n";
    if (pf_midOwn || pf_midBelow || !pf_midExact) ++pf_failures;
    std::cout << (pf_failures == 0 ? "stand-in end: GREEN" : "stand-in end: RED") << "\n";
    return pf_failures == 0 ? 0 : 1;
}
"""
with tempfile.TemporaryDirectory(prefix="pf_stand_in_end_") as pf_temporary:
    pf_dir = pathlib.Path(pf_temporary)
    pf_cpp = pf_dir / "pf_test.cpp"
    pf_binary = pf_dir / "pf_test"
    pf_cpp.write_text(pf_program)
    subprocess.run([pf_args.compiler, "-std=c++17", "-O0", str(pf_cpp), "-o", str(pf_binary)], check=True)
    pf_result = subprocess.run([str(pf_binary)], check=False)
    raise SystemExit(pf_result.returncode)
