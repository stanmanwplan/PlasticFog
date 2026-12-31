//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// sym_granularity -- a SYMPHONY granularity probe. README.md beside this file.
//
// THE QUESTION. The price leaf keeps ONE OsiSymSolverInterface for its life
// (pf_SubprobService_Solver_Manager.h, m_OsiSymph): loaded once per campaign
// from the MPS, its objective zeroed and re-stamped with each round's reduced
// costs, and solved through the "symphony" engine the registry creates per
// solve. SYMPHONY files `granularity` (the gcd of the integer objective
// coefficients, minus 1e-7) the first time it solves a non-zero objective and
// recomputes it only while the parameter is still at its default
// (master.c:1055-1077). Does a later solve on the same environment fathom
// against the first objective's granularity?
//
// WHAT THIS RUNS. The leaf's own call sequence, through the leaf's own seam:
// pf_SolverEngineRegistry::create("symphony"), loadFromArgv() with the
// leaf's argv shape ("symphony" "-F" <mps>), every coefficient zeroed with
// setObjCoeff(i, 0), the round's costs stamped with setObjCoeff, the default
// granularity restored (omitted under --frozen, which mirrors a leaf that
// does not restore it), then the engine's solveMip() -- exactly runSymphony()'s
// order. Two rounds:
//
//   round 1: integer costs        (granularity g = their gcd - 1e-7)
//   round 2: fractional costs     (the round whose answer is checked)
//
// THE SAME ENVIRONMENT solves both. THE CONTROL solves round 1, then calls
// reset() and loadFromArgv() again (the certifier's fresh-container path,
// pf_SubprobService_Solver_Manager.cpp), then solves round 2. The exact
// round-2 optimum is also enumerated here, by brute force over the 2^n
// points, so neither SYMPHONY answer is its own oracle.
//
// THE COST. The two candidate mechanisms for a fresh granularity are timed
// on their own:
// restoring the granularity parameter (setSymParam) against a reset() and a
// reload of the MPS (the per-campaign path), each averaged over many calls.
//
// Exit status: 0 when the second solve equals the control and the exact
// optimum, 1 when it does not (the RED), 2 on a setup failure.

#include "pf_SolverEngine.h"

#include <coin/OsiSymSolverInterface.hpp>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

namespace
{

// A covering knapsack over binaries: minimise c'x subject to w'x >= W.
const int kItems = 6;
const double kWeights[kItems]    = { 13, 3, 8, 11, 14, 3 };
const double kDemand             = 23;
// Round 1: integer costs with gcd 3, so SYMPHONY files g = 3 - 1e-7.
const double kRound1Cost[kItems] = { 21, 27, 6, 9, 6, 9 };
// Round 2: fractional costs. Its optimum (33.54) and the point a search
// fathoming at g = 3 settles for (35.00) lie 1.46 apart, inside g.
const double kRound2Cost[kItems] = { 17.69, 4.91, 11.70, 16.82, 18.16, 4.15 };

const char* const kMpsName = "sym_granularity.mps";

bool writeMps(const std::string& path)
{
    std::ofstream out(path.c_str());
    if (!out) return false;
    out << "NAME          SYMGRAN\n";
    out << "ROWS\n";
    out << " N  obj\n";
    out << " G  demand\n";
    out << "COLUMNS\n";
    out << "    MARKER                 'MARKER'                 'INTORG'\n";
    for (int j = 0; j < kItems; ++j)
    {
        out << "    x" << j << "        obj       " << kRound1Cost[j]
            << "   demand    " << kWeights[j] << "\n";
    }
    out << "    MARKER                 'MARKER'                 'INTEND'\n";
    out << "RHS\n";
    out << "    rhs       demand    " << kDemand << "\n";
    out << "BOUNDS\n";
    for (int j = 0; j < kItems; ++j)
    {
        out << " UP bnd       x" << j << "        1\n";
    }
    out << "ENDATA\n";
    return static_cast<bool>(out);
}

// The exact optimum of one round, by enumeration.
double enumerate(const double* cost, std::vector<int>& best)
{
    double bestValue = 1e300;
    for (int mask = 0; mask < (1 << kItems); ++mask)
    {
        double weight = 0.0;
        double value = 0.0;
        for (int j = 0; j < kItems; ++j)
        {
            if (mask & (1 << j)) { weight += kWeights[j]; value += cost[j]; }
        }
        if (weight >= kDemand && value < bestValue)
        {
            bestValue = value;
            best.assign(kItems, 0);
            for (int j = 0; j < kItems; ++j) best[j] = (mask >> j) & 1;
        }
    }
    return bestValue;
}

struct Argv
{
    std::vector<char> path;
    char arg0[9];
    char arg1[3];
    char* argv[3];

    explicit Argv(const std::string& mps)
        : path(mps.begin(), mps.end())
    {
        path.push_back('\0');
        std::snprintf(arg0, sizeof(arg0), "%s", "symphony");
        std::snprintf(arg1, sizeof(arg1), "%s", "-F");
        argv[0] = arg0;
        argv[1] = arg1;
        argv[2] = path.data();
    }
};

bool load(OsiSymSolverInterface& sym, const std::string& mps)
{
    const std::unique_ptr<pf_SolverEngineBackend> engine =
        pf_SolverEngineRegistry::create("symphony");
    if (!engine) return false;
    Argv args(mps);
    return static_cast<bool>(engine->loadFromArgv(sym, 3, args.argv));
}

double granularityOf(OsiSymSolverInterface& sym)
{
    double value = -1.0;
    sym.getSymParam("granularity", value);
    return value;
}

// --frozen: mirror the leaf as it stood at 58f8d52 (no granularity restore).
bool g_Frozen = false;

// runSymphony()'s per-round order: zero every coefficient, stamp the round's
// costs, restore SYMPHONY's default granularity (the line after the
// re-stamp loop in pf_SubprobService_Solver_Manager::runSymphony(); omitted
// under --frozen), solve through a freshly created engine.
bool solveRound(OsiSymSolverInterface& sym, const double* cost, const char* label,
                double& objective)
{
    const int columns = sym.getNumCols();
    for (int j = 0; j < columns; ++j) sym.setObjCoeff(j, 0);
    for (int j = 0; j < columns; ++j) sym.setObjCoeff(j, cost[j]);
    if (!g_Frozen) sym.setSymParam("granularity", 1e-7);

    const std::unique_ptr<pf_SolverEngineBackend> engine =
        pf_SolverEngineRegistry::create("symphony");
    if (!engine) return false;
    pf_EngineSolveResult result;
    const pf_Status solved = engine->solveMip(sym, result);
    if (!solved) return false;

    objective = result.objective;
    std::printf("%s status=%s objective=%.17g granularity=%.17g x=",
                label, pf_EngineStatusName(result.status), result.objective,
                granularityOf(sym));
    for (std::size_t j = 0; j < result.primal.size(); ++j)
    {
        std::printf("%s%.0f", j ? "," : "", result.primal[j]);
    }
    std::printf("\n");
    return result.status == pf_EngineStatus::Optimal;
}

} // namespace

int main(int argc, char** argv)
{
    g_Frozen = (argc > 1 && std::string(argv[1]) == "--frozen");
    std::printf("mode=%s\n", g_Frozen ? "frozen (the leaf at 58f8d52)" : "the leaf as built");
    if (!writeMps(kMpsName))
    {
        std::printf("SETUP FAIL cannot write %s\n", kMpsName);
        return 2;
    }

    std::vector<int> exactPoint;
    const double exact1 = enumerate(kRound1Cost, exactPoint);
    std::printf("exact round1 objective=%.17g\n", exact1);
    const double exact2 = enumerate(kRound2Cost, exactPoint);
    std::printf("exact round2 objective=%.17g x=", exact2);
    for (int j = 0; j < kItems; ++j) std::printf("%s%d", j ? "," : "", exactPoint[j]);
    std::printf("\n");

    // THE LEAF: one environment, two rounds.
    OsiSymSolverInterface same;
    if (!load(same, kMpsName)) { std::printf("SETUP FAIL load\n"); return 2; }
    std::printf("same    loaded       granularity=%.17g\n", granularityOf(same));
    double same1 = 0.0;
    double same2 = 0.0;
    if (!solveRound(same, kRound1Cost, "same    round1", same1)) { std::printf("SETUP FAIL same round1\n"); return 2; }
    if (!solveRound(same, kRound2Cost, "same    round2", same2)) { std::printf("SETUP FAIL same round2\n"); return 2; }

    // THE CONTROL: round 1, then reset() and a reload, then round 2.
    OsiSymSolverInterface control;
    if (!load(control, kMpsName)) { std::printf("SETUP FAIL load control\n"); return 2; }
    double control1 = 0.0;
    double control2 = 0.0;
    if (!solveRound(control, kRound1Cost, "control round1", control1)) { std::printf("SETUP FAIL control round1\n"); return 2; }
    control.reset();
    if (!load(control, kMpsName)) { std::printf("SETUP FAIL reload control\n"); return 2; }
    std::printf("control reloaded     granularity=%.17g\n", granularityOf(control));
    if (!solveRound(control, kRound2Cost, "control round2", control2)) { std::printf("SETUP FAIL control round2\n"); return 2; }

    // THE COST of each candidate mechanism, on its own.
    const int kTimed = 200;
    OsiSymSolverInterface timed;
    if (!load(timed, kMpsName)) { std::printf("SETUP FAIL load timed\n"); return 2; }
    const auto paramStart = std::chrono::steady_clock::now();
    for (int i = 0; i < kTimed; ++i) timed.setSymParam("granularity", 1e-7);
    const auto paramEnd = std::chrono::steady_clock::now();
    const auto resetStart = std::chrono::steady_clock::now();
    for (int i = 0; i < kTimed; ++i)
    {
        timed.reset();
        if (!load(timed, kMpsName)) { std::printf("SETUP FAIL timed reload\n"); return 2; }
    }
    const auto resetEnd = std::chrono::steady_clock::now();
    const double paramUs = std::chrono::duration<double, std::micro>(paramEnd - paramStart).count() / kTimed;
    const double resetUs = std::chrono::duration<double, std::micro>(resetEnd - resetStart).count() / kTimed;
    std::printf("cost setSymParam_us=%.3f reset_reload_us=%.3f calls=%d\n", paramUs, resetUs, kTimed);

    const bool equal = std::fabs(same2 - control2) <= 1e-9 && std::fabs(control2 - exact2) <= 1e-9;
    std::printf("SUMMARY second=%.17g control=%.17g exact=%.17g difference=%.17g verdict=%s\n",
                same2, control2, exact2, same2 - control2, equal ? "EQUAL" : "DIFFERS");
    return equal ? 0 : 1;
}
