#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_RoundZeroFilesOnlyCheckedPoints_Tests.py -- a linear root's round zero files a point only where the hook approves it.
#
# The offers of the linear root's round zero (pf_DecompAlgoPC::pfOfferAtRoundZero, pf_DecompAlgoPC.h) and the tail of
# DIP's feasibility hook (pf_DecompApp::APPisUserFeasible, pf_DecompApp.cpp) are compiled from the product's source
# with stand-ins for the candidate check's verdicts and for DIP's own members, under the address and undefined-behavior
# sanitizers. A point the check refuses on a row, a point it refuses on an armed copy row, and a point whose check
# validated a repaired point in its place are never filed: DIP's list, its incumbent and its upper bound stay as they
# were. A point refused leaves the next one to be offered; the first point the hook approves is filed once, through
# DIP's own members, and nothing is offered after it.   pf_RoundZeroFilesOnlyCheckedPoints_Tests.py <source root>
"""The linear root's round-zero offers and the hook's tail, compiled from the product's source."""

import os
import pathlib
import subprocess
import sys
import tempfile


def pf_body_end(pf_source, pf_open):
    """The index just past the brace that closes the one at pf_open."""
    pf_depth = 0
    for pf_index in range(pf_open, len(pf_source)):
        if pf_source[pf_index] == "{":
            pf_depth += 1
        elif pf_source[pf_index] == "}":
            pf_depth -= 1
            if pf_depth == 0:
                return pf_index + 1
    raise ValueError("unbalanced braces")


def pf_offers(pf_source):
    pf_signature = "    void pfOfferAtRoundZero(pf_DecompApp* pfApp, int n)\n"
    pf_start = pf_source.index(pf_signature)
    pf_open = pf_source.index("{", pf_start + len(pf_signature) - 1)
    pf_stop = pf_body_end(pf_source, pf_open)
    return "void pf_DecompAlgoPC::pfOfferAtRoundZero(pf_DecompApp* pfApp, int n)\n" + pf_source[pf_open:pf_stop] + "\n"


def pf_admission_tail(pf_source):
    pf_function = pf_source.index("bool pf_DecompApp::APPisUserFeasible(")
    pf_start = pf_source.index("    if (pf_ContractPointCheck())", pf_function)
    pf_stop = pf_source.index("\n}\n", pf_start) + len("\n}\n")
    return (
        "bool pf_DecompApp::APPisUserFeasible(const double* x, int numCols, double)\n{\n"
        + pf_source[pf_start:pf_stop]
    )


pf_cpp_prefix = r'''
#include <cmath>
#include <iostream>
#include <limits>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

enum class pf_RoundZeroOffer { none, exact_point, admitted_point };

struct pf_CandidateInfo
{
    bool ok = false;
    bool useExact = false;
    std::vector<double> exactX;
    double value = 0.0;
    std::string where;
};

bool pf_ContractPointCheck() { return true; }

class pf_DecompApp
{
public:
    // the candidate check's verdict on each point, by its one coordinate
    std::map<double, pf_CandidateInfo> pf_verdicts;
    pf_CandidateInfo pf_unknown;
    int pf_asked = 0;
    const pf_CandidateInfo& checkCandidate(const double* pf_x, int, const char*)
    {
        pf_asked++;
        const std::map<double, pf_CandidateInfo>::const_iterator pf_found = pf_verdicts.find(pf_x[0]);
        return pf_found == pf_verdicts.end() ? pf_unknown : pf_found->second;
    }
    bool APPisUserFeasible(const double* x, int numCols, double pf_tolerance);
    // the step's two points; the order of the offers (the rule itself is held on its own in pf_ContractRules_Tests)
    std::vector<double> pf_exact;
    std::vector<double> pf_admitted;
    bool pf_haveExact = false;
    const std::vector<double>* roundZeroExactPoint() const { return pf_haveExact ? &pf_exact : nullptr; }
    const std::vector<double>& roundZeroAdmittedPoint() const { return pf_admitted; }
    pf_RoundZeroOffer roundZeroOffer(bool pf_dipHolds, double, double pf_exactValue, double pf_admittedValue)
    {
        if (pf_dipHolds) return pf_RoundZeroOffer::none;
        if (!std::isnan(pf_exactValue)) return pf_RoundZeroOffer::exact_point;
        if (!std::isnan(pf_admittedValue)) return pf_RoundZeroOffer::admitted_point;
        return pf_RoundZeroOffer::none;
    }
    std::vector<std::pair<pf_RoundZeroOffer, bool> > pf_offered;
    void roundZeroOffered(pf_RoundZeroOffer pf_way, double, bool pf_filed) { pf_offered.emplace_back(pf_way, pf_filed); }
};

class DecompSolution
{
public:
    DecompSolution(const int pf_size, const double* pf_values, const double* pf_cost)
        : pf_x(pf_values, pf_values + pf_size)
    {
        for (int pf_j = 0; pf_j < pf_size; pf_j++) pf_quality += pf_cost[pf_j] * pf_values[pf_j];
    }
    const double* getValues() const { return pf_x.data(); }
    double getQuality() const { return pf_quality; }
private:
    std::vector<double> pf_x;
    double pf_quality = 0.0;
};

struct pf_TestParam { double TolZero = 1.0e-9; };
struct pf_TestNodeStats { std::pair<double, double> objBest{-1.0e75, 1.0e75}; };

class DecompAlgo
{
public:
    virtual ~DecompAlgo() { for (DecompSolution* pf_point : m_xhatIPFeas) delete pf_point; }
    std::vector<DecompSolution*> m_xhatIPFeas;
    DecompSolution* m_xhatIPBest = nullptr;
    pf_TestNodeStats m_nodeStats;
    pf_TestParam m_param;
    pf_DecompApp* m_app = nullptr;
    int pf_boundCalls = 0;
    double pf_cost[1] = {1000.0};
    void setObjBoundIP(const double pf_bound)
    {
        pf_boundCalls++;
        m_nodeStats.objBest.second = pf_bound;
    }
    bool isIPFeasible(const double*) { return true; }   // DIP's own tolerances pass every point here
    const double* getOrigObjective() const { return pf_cost; }
};

class pf_DecompAlgoPC : public DecompAlgo
{
public:
    void pfOfferAtRoundZero(pf_DecompApp* pfApp, int n);
};
'''

pf_cpp_suffix = r'''
namespace
{
int pf_failures = 0;
void pf_check(bool pf_condition, const std::string& pf_what)
{
    if (!pf_condition) pf_failures++;
    std::cout << (pf_condition ? "ok    " : "FAIL  ") << pf_what << '\n';
}

const double pf_exactX = 1.0;          // the exact point the check validated at the node, value 1000
const double pf_admittedX = 1.0000002; // the admitted engine point, value 1000.0002

pf_CandidateInfo pf_accepted()
{
    pf_CandidateInfo pf_info;
    pf_info.ok = true;
    return pf_info;
}

pf_CandidateInfo pf_refused(const char* pf_where)
{
    pf_CandidateInfo pf_info;
    pf_info.where = pf_where;
    return pf_info;
}

pf_CandidateInfo pf_repaired()
{
    pf_CandidateInfo pf_info;
    pf_info.ok = true;
    pf_info.useExact = true;
    pf_info.exactX = {1.0};
    return pf_info;
}

void pf_scene(const std::string& pf_name, const pf_CandidateInfo& pf_onExact, const pf_CandidateInfo& pf_onAdmitted,
              int pf_wantFiled, double pf_wantValue, int pf_wantOffers)
{
    pf_DecompApp pf_app;
    pf_app.pf_haveExact = true;
    pf_app.pf_exact = {pf_exactX};
    pf_app.pf_admitted = {pf_admittedX};
    pf_app.pf_verdicts[pf_exactX] = pf_onExact;
    pf_app.pf_verdicts[pf_admittedX] = pf_onAdmitted;
    pf_DecompAlgoPC pf_algo;
    pf_algo.m_app = &pf_app;
    pf_algo.pfOfferAtRoundZero(&pf_app, 1);
    const int pf_filed = static_cast<int>(pf_algo.m_xhatIPFeas.size());
    pf_check(pf_filed == pf_wantFiled, pf_name + ": " + std::to_string(pf_filed) + " point(s) filed");
    pf_check(static_cast<int>(pf_app.pf_offered.size()) == pf_wantOffers,
             pf_name + ": " + std::to_string(pf_app.pf_offered.size()) + " offer(s) made");
    int pf_filedOffers = 0;
    for (const std::pair<pf_RoundZeroOffer, bool>& pf_offer : pf_app.pf_offered) pf_filedOffers += pf_offer.second ? 1 : 0;
    pf_check(pf_filedOffers == pf_wantFiled, pf_name + ": the offers' records say " + std::to_string(pf_filedOffers) + " filed");
    if (pf_wantFiled == 0)
    {
        pf_check(pf_algo.m_xhatIPBest == nullptr && pf_algo.pf_boundCalls == 0 && pf_algo.m_nodeStats.objBest.second == 1.0e75,
                 pf_name + ": DIP holds no incumbent and its upper bound is as it was");
    }
    else
    {
        pf_check(pf_algo.m_xhatIPBest != nullptr && pf_algo.m_xhatIPBest->getQuality() == pf_wantValue && pf_algo.pf_boundCalls == 1
                     && pf_algo.m_nodeStats.objBest.second == pf_wantValue,
                 pf_name + ": the point filed is DIP's incumbent, its upper bound that point's value");
    }
}
}

int main()
{
    pf_scene("the exact point refused on a row, the admitted point on an armed copy row",
             pf_refused("core:rmp_b@37"), pf_refused("copy_row:block3:cap@12"), 0, 0.0, 2);
    pf_scene("the exact point's check validated a repaired point in its place, the admitted point refused on a row",
             pf_repaired(), pf_refused("core:rmp_ba@8"), 0, 0.0, 2);
    pf_scene("the admitted point's check validated a repaired point in its place",
             pf_refused("core:rmp_b@37"), pf_repaired(), 0, 0.0, 2);
    pf_scene("the exact point refused, the admitted point approved", pf_refused("core:rmp_b@37"), pf_accepted(), 1,
             1000.0 * pf_admittedX, 2);
    pf_scene("the exact point approved: filed, nothing offered after it", pf_accepted(), pf_accepted(), 1, 1000.0, 1);
    std::cout << pf_failures << " failed\n";
    return pf_failures == 0 ? 0 : 1;
}
'''


def pf_main():
    if len(sys.argv) != 2:
        raise SystemExit("usage: pf_RoundZeroFilesOnlyCheckedPoints_Tests.py SOURCE_ROOT")
    pf_root = pathlib.Path(sys.argv[1])
    pf_app_source = (pf_root / "pf_DecompApp.cpp").read_text()
    pf_algo_source = (pf_root / "pf_DecompAlgoPC.h").read_text()
    with tempfile.TemporaryDirectory(prefix="pf_round_zero_offers_") as pf_directory:
        pf_directory = pathlib.Path(pf_directory)
        pf_cpp = pf_directory / "pf_round_zero_offers.cpp"
        pf_program = pf_directory / "pf_round_zero_offers"
        pf_cpp.write_text(pf_cpp_prefix + pf_admission_tail(pf_app_source) + pf_offers(pf_algo_source) + pf_cpp_suffix)
        subprocess.run(
            ["c++", "-std=c++17", "-Wall", "-Wextra", "-pedantic", "-g", "-fsanitize=address,undefined",
             "-fno-sanitize-recover=all", str(pf_cpp), "-o", str(pf_program)], check=True
        )
        # the sanitizers' runtime is linked into the program and must come first: a library the caller preloads
        # (LD_PRELOAD) is not handed to it
        pf_environment = {key: value for key, value in os.environ.items() if key != "LD_PRELOAD"}
        pf_completed = subprocess.run([str(pf_program)], check=False, env=pf_environment)
        return pf_completed.returncode


if __name__ == "__main__":
    raise SystemExit(pf_main())
