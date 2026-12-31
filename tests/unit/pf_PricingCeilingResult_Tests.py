#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_PricingCeilingResult_Tests.py -- a root that reaches its pricing-call ceiling publishes the running result it
# holds, and invents none.
#
# The pricing-ceiling handler of pf_RmpService_Solver_Manager::dipSolver -- from its result's parameters to its
# publication -- is compiled from the product's source with stand-ins for the application and the publisher:
#   no valid bound and no checked point          -> unknown, no bound (never a bound of 0)
#   a held bound 0 and an accepted point at 0     -> iteration_limit, bound 0, objective 0
#   a held bound -10, no point                    -> iteration_limit, bound -10 (the neighbor: a genuine ceiling)
#   an own stand-in, its pre-substitution bound -12 kept before its first stand-in round -> bound -12
#   a stand-in below, no point                    -> unknown, no bound
#   pf_PricingCeilingResult_Tests.py <source root> [c++]
import pathlib
import subprocess
import sys
import tempfile

BEGIN = "\t\t\tDecompMainParam ceilingParam;"
PUBLISH = "\t\t\tpublishOverallResults("

STANDINS = r'''
#include <cmath>
#include <iostream>
#include <limits>
#include <string>
#include <utility>
#include <vector>
#define PF_LOG_INFO_NATIVE(category, code, detail, message) do { } while (0)
enum class pf_ErrorCategory { Solver };
namespace pf_ErrorCodes { static const char* const SolverPricingCeiling = "solver.pricing_ceiling"; static const char* const MidPricingCeiling = "mid"; }
enum class pf_SolveStatus { Unknown, IterationLimit, Feasible, Optimal };
struct DecompMainParam { double bestLB = 0.0, bestUB = 0.0, timeSetupReal = 0.0, timeSolveReal = 0.0; };
struct pf_ResultsVariable { std::string name; double value = 0.0; };
struct pf_ErrorBoundState { bool boundValid = false; double bound = 0.0; bool haveIncumbent = false;
    double incumbentValue = 0.0; std::vector<std::pair<std::string, double> > incumbentNamed; };
inline bool pf_ContractValueInHand(double value) { return std::isfinite(value) && std::fabs(value) < 1.0e+30; }
inline bool pf_ContractStandInBoundStands(bool have, long long round, long long standInFirst, long long belowFirst)
{
    if (!have || round < 0) return false;
    if (standInFirst >= 0 && round >= standInFirst) return false;
    if (belowFirst >= 0 && round >= belowFirst) return false;
    return true;
}
struct pf_App
{
    pf_ErrorBoundState held; bool ownStandIn = false; long long below = -1, first = -1;
    bool windowHave = false; double windowBound = 0.0; long long windowRound = -1;
    std::vector<pf_ResultsVariable> primal; bool accepted = false;
    const pf_ErrorBoundState& errorBound() const { return held; }
    bool standInPriced() const { return ownStandIn; }
    long long standInBelowFirstRound() const { return below; }
    long long standInFirstRound() const { return first; }
    bool windowBest(double& bound, long long& round) const { bound = windowBound; round = windowRound; return windowHave; }
    void setStandInBound(bool, double, const std::string&) {}
    void setPrimalValues(std::vector<pf_ResultsVariable> values) { primal = std::move(values); }
    void setIncumbentAccepted(bool value) { accepted = value; }
};
struct pf_Rmp { std::string pricingCeilingDetail() const { return std::string(); } };
struct pf_Pending { pf_App* decompApp_ptr = nullptr; DecompMainParam mainParam; pf_SolveStatus overrideStatus = pf_SolveStatus::Unknown;
    bool useOverrideStatus = false; std::string failureDiagnostic; bool valid = false; };
struct pf_Ceiling { std::string message() const { return "pricing ceiling 1 reached"; } };
struct pf_Manager
{
    pf_App* m_PfDecompApp_ptr = nullptr; bool m_IsMid = false; pf_Rmp* m_RmpToSolve_ptr = nullptr; pf_Pending m_PendingSolveOutcome;
    pf_SolveStatus published = pf_SolveStatus::Optimal; DecompMainParam publishedParam;
    void noteMidTerminal(const char*, const char*, const std::string&) {}
    void publishOverallResults(pf_App*, const DecompMainParam& param, pf_SolveStatus status, bool, const std::string&)
    { published = status; publishedParam = param; }
    int run(const pf_Ceiling& ex)
    {
        int results = 0;
'''

MAIN = r'''
        return results;
    }
};

int main()
{
    const double inf = std::numeric_limits<double>::infinity();
    int failures = 0;
    const auto report = [&](const char* name, bool ok, const pf_Manager& m) {
        std::cout << (ok ? "ok    " : "FAIL  ") << name << ": status=" << static_cast<int>(m.published)
                  << " bound=" << m.publishedParam.bestLB << " objective=" << m.publishedParam.bestUB << "\n";
        if (!ok) ++failures;
    };
    { pf_App a; pf_Manager m; m.m_PfDecompApp_ptr = &a; m.run(pf_Ceiling());
      report("nothing_held", m.published == pf_SolveStatus::Unknown && !pf_ContractValueInHand(m.publishedParam.bestLB), m); }
    { pf_App a; a.held.boundValid = true; a.held.bound = 0.0; a.held.haveIncumbent = true; a.held.incumbentValue = 0.0;
      pf_Manager m; m.m_PfDecompApp_ptr = &a; m.run(pf_Ceiling());
      report("bound_and_point_at_zero", m.published == pf_SolveStatus::IterationLimit && m.publishedParam.bestLB == 0.0
             && m.publishedParam.bestUB == 0.0 && a.accepted, m); }
    { pf_App a; a.held.boundValid = true; a.held.bound = -10.0; pf_Manager m; m.m_PfDecompApp_ptr = &a; m.run(pf_Ceiling());
      report("held_bound", m.published == pf_SolveStatus::IterationLimit && m.publishedParam.bestLB == -10.0, m); }
    { pf_App a; a.held.boundValid = true; a.held.bound = -5.0; a.ownStandIn = true; a.first = 5; a.windowHave = true;
      a.windowBound = -12.0; a.windowRound = 3; pf_Manager m; m.m_PfDecompApp_ptr = &a; m.run(pf_Ceiling());
      report("own_stand_in", m.published == pf_SolveStatus::IterationLimit && m.publishedParam.bestLB == -12.0, m); }
    { pf_App a; a.held.boundValid = true; a.held.bound = -5.0; a.below = 2; pf_Manager m; m.m_PfDecompApp_ptr = &a; m.run(pf_Ceiling());
      report("stand_in_below", m.published == pf_SolveStatus::Unknown && !pf_ContractValueInHand(m.publishedParam.bestLB), m); }
    (void)inf;
    return failures == 0 ? 0 : 1;
}
'''


def region(text):
    begin = text.index(BEGIN)
    publish = text.index(PUBLISH, begin)
    end = text.index(";", publish) + 1
    return text[begin:end]


def main():
    root = pathlib.Path(sys.argv[1])
    cxx = sys.argv[2] if len(sys.argv) > 2 else "c++"
    source = STANDINS + region((root / "pf_RmpService_Solver_Manager.cpp").read_text()) + MAIN
    with tempfile.TemporaryDirectory(prefix="pf_pricing_ceiling_") as tmp:
        unit = pathlib.Path(tmp) / "case.cpp"
        binary = pathlib.Path(tmp) / "case"
        unit.write_text(source)
        subprocess.run([cxx, "-std=c++17", str(unit), "-o", str(binary)], check=True)
        return subprocess.run([str(binary)], check=False).returncode


if __name__ == "__main__":
    raise SystemExit(main())
