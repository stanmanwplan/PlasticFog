//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_EngineRules_Tests.cpp -- RULES OF THE ENGINE ADAPTERS' WORDS AND LIMITS, each held on the adapter's own verb.
//
//   pf_EngineRules_Tests cbc_gap            a Cbc tree stopped on a gap wider than arithmetic is not Optimal
//   pf_EngineRules_Tests symphony_lp_limit  SYMPHONY's LP verb runs under the request's time limit
//   pf_EngineRules_Tests cbc_clp_limit      Cbc's tree over a Clp-held model runs under the request's time limit
//   pf_EngineRules_Tests cbc_probe_limit    Cbc's probe of a finished search with no solution keeps to that limit
//   pf_EngineRules_Tests highs_probe_limit  HiGHS's probe of unbounded-or-infeasible keeps to that limit
//   pf_EngineRules_Tests cbc_lp_block       a continuous price block is priced by CBC's MIP verb, to its LP optimum
//   pf_EngineRules_Tests symphony_resolve   SYMPHONY re-solves a container branch and bound solved before, and reports
//                                           the solve's own objective
//   pf_EngineRules_Tests symphony_unrowed   SYMPHONY solves a model whose binary column lies in no row
//   pf_EngineRules_Tests symphony_load      a SYMPHONY load that reads nothing is a failure
//
// The limit cases use models whose solve takes far longer than the second they are given: the 4 x 30 market split
// (a hard integer feasibility question) and a dense 600 x 1200 equality LP.

#include "pf_Engine_Cbc.h"
#include "pf_LeafRules.h"
#include "pf_SolverEngine.h"

#include <coin/CbcModel.hpp>
#include <coin/CoinPackedMatrix.hpp>
#include <coin/CoinPackedVector.hpp>
#include <coin/OsiClpSolverInterface.hpp>
#include <coin/OsiSymSolverInterface.hpp>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <unistd.h>
#include <memory>
#include <string>
#include <vector>

namespace
{

int g_Checks = 0;
int g_Failures = 0;

void check(bool condition, const std::string& what)
{
    g_Checks++;
    if (!condition)
    {
        g_Failures++;
        std::cout << "FAIL  " << what << "\n";
    }
    else
    {
        std::cout << "ok    " << what << "\n";
    }
}

double nowSeconds()
{
    return pf_EngineClockSeconds();   // the product's clock
}

// The market split's rows: 4 equalities over 30 binaries, coefficients from a constant generator, each right-hand side
// half its row's sum.
void marketSplitRows(std::vector<std::vector<double> >& a, std::vector<double>& rhs)
{
    const int rows = 4, binaries = 30;
    unsigned long long state = 7ULL;
    a.assign(rows, std::vector<double>(binaries, 0.0));
    rhs.assign(rows, 0.0);
    for (int i = 0; i < rows; ++i)
    {
        double sum = 0.0;
        for (int j = 0; j < binaries; ++j)
        {
            state = (state * 1103515245ULL + 12345ULL) % 2147483648ULL;
            a[i][j] = static_cast<double>((state >> 8) % 100ULL);
            sum += a[i][j];
        }
        rhs[i] = std::floor(sum / 2.0);
    }
}

// The market split in minimum-deviation form: x = 0 is feasible, the LP bound is 0, and proving the optimum takes
// branch and bound far longer than a second.
void buildMarketSplit(OsiSolverInterface& model)
{
    std::vector<std::vector<double> > a;
    std::vector<double> rhs;
    marketSplitRows(a, rhs);
    const int rows = 4, binaries = 30, columns = binaries + 2 * rows;
    CoinPackedMatrix matrix(false, 0, 0);
    matrix.setDimensions(0, columns);
    for (int i = 0; i < rows; ++i)
    {
        CoinPackedVector row;
        for (int j = 0; j < binaries; ++j) row.insert(j, a[i][j]);
        row.insert(binaries + 2 * i, 1.0);
        row.insert(binaries + 2 * i + 1, -1.0);
        matrix.appendRow(row);
    }
    std::vector<double> lower(columns, 0.0), upper(columns, 1.0), cost(columns, 0.0);
    for (int k = binaries; k < columns; ++k)
    {
        upper[k] = model.getInfinity();
        cost[k] = 1.0;
    }
    model.loadProblem(matrix, lower.data(), upper.data(), cost.data(), rhs.data(), rhs.data());
    for (int j = 0; j < columns; ++j) model.setInteger(j);
}

// A MIP WHOSE RELAXATION IS UNBOUNDED AND WHOSE FEASIBILITY IS HARD: the market split's four equalities over the 30
// binaries, each with a small cost (whether any 0/1 point meets them takes a long search to say), and one more
// column z with no ceiling and a cost of -1, held from below by one row (z >= sum of the binaries - 15) that never
// stops it. Cbc's search over it finishes in a few nodes holding no solution (measured: status 0, secondary 0, 26
// nodes, 3 ms) and HiGHS answers unbounded-or-infeasible; the adapters' probes then ask the feasibility question
// with a zero objective, which is the long search.
void buildUnboundedOverHardFeasibility(OsiSolverInterface& model)
{
    std::vector<std::vector<double> > a;
    std::vector<double> rhs;
    marketSplitRows(a, rhs);
    const int rows = 4, binaries = 30, columns = binaries + 1;
    CoinPackedMatrix matrix(false, 0, 0);
    matrix.setDimensions(0, columns);
    for (int i = 0; i < rows; ++i)
    {
        CoinPackedVector row;
        for (int j = 0; j < binaries; ++j) row.insert(j, a[i][j]);
        matrix.appendRow(row);
    }
    {
        CoinPackedVector row;
        for (int j = 0; j < binaries; ++j) row.insert(j, -1.0);
        row.insert(binaries, 1.0);
        matrix.appendRow(row);
    }
    std::vector<double> lower(columns, 0.0), upper(columns, 1.0), cost(columns, 0.0);
    for (int j = 0; j < binaries; ++j) cost[j] = 1.0 + (j % 5);
    upper[binaries] = model.getInfinity();
    cost[binaries] = -1.0;
    std::vector<double> rowLower(rhs), rowUpper(rhs);
    rowLower.push_back(-15.0);
    rowUpper.push_back(model.getInfinity());
    model.loadProblem(matrix, lower.data(), upper.data(), cost.data(), rowLower.data(), rowUpper.data());
    for (int j = 0; j < binaries; ++j) model.setInteger(j);
}

void buildDenseLp(OsiSolverInterface& model, int rows, int columns)
{
    CoinPackedMatrix matrix(false, 0, 0);
    matrix.setDimensions(0, columns);
    std::vector<double> rhs(rows, 0.0);
    for (int i = 1; i <= rows; ++i)
    {
        CoinPackedVector row;
        double sum = 0.0;
        for (int j = 1; j <= columns; ++j)
        {
            const long long hash =
                ((1LL * i * i * 7919 + 1LL * j * j * 6271 + 1LL * i * j * 104729 + i * 31 + j * 17) % 10007) % 201;
            const double value = static_cast<double>(hash - 100);
            if (value != 0.0) row.insert(j - 1, value);
            sum += value;
        }
        rhs[i - 1] = sum;
        matrix.appendRow(row);
    }
    std::vector<double> lower(columns, 0.0), upper(columns, 10.0), cost(columns, 0.0);
    for (int j = 1; j <= columns; ++j)
    {
        cost[j - 1] = static_cast<double>((((1LL * j * j * 131 + j * 7) % 1009) % 97) - 48);
    }
    model.loadProblem(matrix, lower.data(), upper.data(), cost.data(), rhs.data(), rhs.data());
}

// A small knapsack whose LP bound is fractional: max 5 x1 + 4 x2 + 3 x3 + 7 x4 + 6 x5 over three capacity rows.
void buildKnapsack(OsiClpSolverInterface& model)
{
    const int columns = 5;
    const double weights[3][5] = { { 2.0, 3.0, 1.0, 4.0, 3.0 }, { 4.0, 1.0, 2.0, 3.0, 5.0 }, { 3.0, 4.0, 2.0, 2.0, 4.0 } };
    const double capacity[3] = { 7.0, 8.0, 9.0 };
    const double value[5] = { 5.0, 4.0, 3.0, 7.0, 6.0 };
    CoinPackedMatrix matrix(false, 0, 0);
    matrix.setDimensions(0, columns);
    for (int i = 0; i < 3; ++i)
    {
        CoinPackedVector row;
        for (int j = 0; j < columns; ++j) row.insert(j, weights[i][j]);
        matrix.appendRow(row);
    }
    std::vector<double> lower(columns, 0.0), upper(columns, 1.0), cost(columns, 0.0), rowLower(3, -COIN_DBL_MAX), rowUpper(3, 0.0);
    for (int j = 0; j < columns; ++j) cost[j] = -value[j];
    for (int i = 0; i < 3; ++i) rowUpper[i] = capacity[i];
    model.loadProblem(matrix, lower.data(), upper.data(), cost.data(), rowLower.data(), rowUpper.data());
    for (int j = 0; j < columns; ++j) model.setInteger(j);
    model.messageHandler()->setLogLevel(0);
}

void caseCbcGap()
{
    check(pf_CbcGapStopIsExact(-12.0, -12.0) && pf_CbcGapStopIsExact(-12.0, -12.0 - 1.0e-11),
          "an incumbent at its best possible value, to arithmetic, is a proof");
    check(!pf_CbcGapStopIsExact(-12.0, -14.5), "an incumbent 2.5 above the best possible value is not");
    check(!pf_CbcGapStopIsExact(1000.0, 1000.0 - 1.0e-5), "nor one a hundred-thousandth above it at a magnitude of a thousand");

    // the tree as the adapter builds it: Cbc's own allowable gap, a search that closes
    {
        OsiClpSolverInterface model;
        buildKnapsack(model);
        CbcModel tree(model);
        tree.setLogLevel(0);
        tree.messageHandler()->setLogLevel(0);
        tree.branchAndBound();
        pf_EngineSolveResult out;
        pf_CbcExitToOutcome(tree, model.getNumCols(), out);
        std::cout << "      closed tree: secondary=" << tree.secondaryStatus() << " objective=" << out.objective
                  << " best_possible=" << out.bound << " status=" << pf_EngineStatusName(out.status) << "\n";
        check(out.status == pf_EngineStatus::Optimal && !out.targetGapReached, "a tree that closed is Optimal");
    }
    // a tree told it may stop 100 short of the best possible value: it stops on the gap at its first incumbent
    {
        OsiClpSolverInterface model;
        buildKnapsack(model);
        CbcModel tree(model);
        tree.setLogLevel(0);
        tree.messageHandler()->setLogLevel(0);
        tree.setAllowableGap(100.0);
        tree.branchAndBound();
        pf_EngineSolveResult out;
        pf_CbcExitToOutcome(tree, model.getNumCols(), out);
        std::cout << "      gap-stopped tree: secondary=" << tree.secondaryStatus() << " proven_optimal=" << (tree.isProvenOptimal() ? 1 : 0)
                  << " objective=" << out.objective << " best_possible=" << out.bound
                  << " status=" << pf_EngineStatusName(out.status) << " target_gap_reached=" << (out.targetGapReached ? 1 : 0) << "\n";
        check(tree.secondaryStatus() == 2 && tree.isProvenOptimal(), "Cbc reports the stop on its gap as a finished search");
        check(out.objective - out.bound > 1.0e-6, "the incumbent stands above the best possible value: the search did not close");
        check(out.status != pf_EngineStatus::Optimal, "such a stop is not handed on as Optimal");
        check(out.targetGapReached, "and the result says a gap stop ended it");
        check(!out.primal.empty(), "the incumbent it holds is still handed on");
    }
}

void limitedSolveIsReported(const std::string& what, bool solved, const pf_EngineSolveResult& out, double seconds, double nearSeconds)
{
    std::cout << "      " << what << ": " << seconds << " s, status=" << pf_EngineStatusName(out.status)
              << ", time_limit_reached=" << (out.timeLimit ? 1 : 0) << "\n";
    check(solved, what + ": the limited solve returns (a stop is not a refusal)");
    check(out.timeLimit, what + ": the stop at the request's limit is reported as timeLimit");
    check(out.status != pf_EngineStatus::Optimal, what + ": a solve the limit ended is not Optimal");
    if (nearSeconds > 0.0) check(seconds < nearSeconds, what + ": it stopped near the second it was given");
}

// The objective of a point under the costs a container holds: what a solve's reported value must equal.
double pointValue(OsiSymSolverInterface& model, const std::vector<double>& x)
{
    const double* const cost = model.getObjCoefficients();
    double value = 0.0;
    for (std::size_t j = 0; j < x.size(); ++j) value += cost[j] * x[j];
    return value;
}

// A price leaf's container, at SYMPHONY's defaults (no verbosity set), as the leaf keeps one across rounds: four
// integer columns, two of them in row 0 (3 x0 + 3.5 x2 >= 1.5), two in row 1 (2.25 x0 + 3.5 x1 >= 2.5), and x3 in
// [-1, 2] in no row. Round 1's costs (1, 2, 3, 1) need branch and bound (optimum 2 at (1, 1, 0, -1)); round 2's
// (-1, -1, -1, -1) are solved by SYMPHONY's preprocessor alone (optimum -5 at (1, 1, 1, 2)).
void caseSymphonyResolve()
{
    const std::unique_ptr<pf_SolverEngineBackend> engine = pf_SolverEngineRegistry::create("symphony");
    OsiSymSolverInterface container;
    const CoinBigIndex start[] = {0, 2, 3, 4, 4};
    const int index[] = {0, 1, 1, 0};
    const double value[] = {3.0, 2.25, 3.5, 3.5};
    const double collb[] = {0.0, 0.0, 0.0, -1.0}, colub[] = {1.0, 1.0, 1.0, 2.0}, obj[] = {1.0, 2.0, 3.0, 1.0};
    const double rowlb[] = {1.5, 2.5}, rowub[] = {container.getInfinity(), container.getInfinity()};
    const CoinPackedMatrix matrix(true, 2, 4, 4, value, index, start, 0);
    container.loadProblem(matrix, collb, colub, obj, rowlb, rowub);
    for (int j = 0; j < 4; ++j) container.setInteger(j);
    const double rounds[2][4] = {{1.0, 2.0, 3.0, 1.0}, {-1.0, -1.0, -1.0, -1.0}};
    const double optimum[2] = {2.0, -5.0};
    for (int r = 0; r < 2; ++r)
    {
        for (int j = 0; j < 4; ++j) container.setObjCoeff(j, rounds[r][j]);
        container.setSymParam("granularity", 1e-7);   // as the price leaf restores it before every round
        pf_EngineSolveResult out;
        const bool solved = static_cast<bool>(engine->solveMip(container, out));
        const std::string round = "round " + std::to_string(r + 1);
        check(solved && out.status == pf_EngineStatus::Optimal, round + ": the solve is Optimal");
        check(out.primal.size() == 4U, round + ": the point has the model's four columns");
        if (out.primal.size() != 4U) continue;
        const double atPoint = pointValue(container, out.primal);
        std::cout << "      " << round << ": objective " << out.objective << ", its point's value " << atPoint << "\n";
        check(std::fabs(out.objective - optimum[r]) <= 1e-9, round + ": the objective is the round's optimum");
        check(std::fabs(out.objective - atPoint) <= 1e-9, round + ": the reported objective is the point's value under this round's costs");
    }
}

// The binary column in no row: minimize 4.25 y + 3 x with x <= 1, x integer in [0, 2] and y binary in no row. The
// optimum is 0 at (0, 0); with y's cost -4.25 it is -4.25 at y = 1. The column's bounds are the model's after a solve.
void caseSymphonyUnrowed()
{
    const std::unique_ptr<pf_SolverEngineBackend> engine = pf_SolverEngineRegistry::create("symphony");
    OsiSymSolverInterface container;
    const CoinBigIndex start[] = {0, 1, 1};
    const int index[] = {0};
    const double value[] = {1.0};
    const double collb[] = {0.0, 0.0}, colub[] = {2.0, 1.0}, obj[] = {3.0, 4.25};
    const double rowlb[] = {-container.getInfinity()}, rowub[] = {1.0};
    const CoinPackedMatrix matrix(true, 1, 2, 1, value, index, start, 0);
    container.loadProblem(matrix, collb, colub, obj, rowlb, rowub);
    container.setInteger(0);
    container.setInteger(1);
    const double yCost[2] = {4.25, -4.25};
    const double optimum[2] = {0.0, -4.25};
    for (int r = 0; r < 2; ++r)
    {
        container.setObjCoeff(1, yCost[r]);
        pf_EngineSolveResult out;
        const bool solved = static_cast<bool>(engine->solveMip(container, out));
        const std::string with = "y's cost " + std::to_string(yCost[r]);
        check(solved && out.status == pf_EngineStatus::Optimal, with + ": the solve is Optimal");
        std::cout << "      " << with << ": objective " << out.objective << "\n";
        check(std::fabs(out.objective - optimum[r]) <= 1e-9, with + ": the objective is the model's optimum");
        check(container.getColLower()[1] == 0.0 && container.getColUpper()[1] == 1.0,
              with + ": the binary column's bounds are the model's again after the solve");
    }
}

// A fresh container whose first solve SYMPHONY's preprocessor alone would finish: the costs (-1, -1, -1, -1) on the
// resolve case's model (optimum -5 at (1, 1, 1, 2)). What SYMPHONY prints during the solve is read back from a file
// standard output is pointed at: no line says the problem is infeasible or that no solution came of the solve.
void caseSymphonyQuiet()
{
    const std::unique_ptr<pf_SolverEngineBackend> engine = pf_SolverEngineRegistry::create("symphony");
    OsiSymSolverInterface container;
    const CoinBigIndex start[] = {0, 2, 3, 4, 4};
    const int index[] = {0, 1, 1, 0};
    const double value[] = {3.0, 2.25, 3.5, 3.5};
    const double collb[] = {0.0, 0.0, 0.0, -1.0}, colub[] = {1.0, 1.0, 1.0, 2.0}, obj[] = {-1.0, -1.0, -1.0, -1.0};
    const double rowlb[] = {1.5, 2.5}, rowub[] = {container.getInfinity(), container.getInfinity()};
    const CoinPackedMatrix matrix(true, 2, 4, 4, value, index, start, 0);
    container.loadProblem(matrix, collb, colub, obj, rowlb, rowub);
    for (int j = 0; j < 4; ++j) container.setInteger(j);
    char path[] = "/tmp/pf_engine_rules_symphony_out_XXXXXX";
    const int file = ::mkstemp(path);
    check(file >= 0, "a scratch file is made");
    if (file < 0) return;
    std::cout.flush();
    std::fflush(stdout);
    const int saved = ::dup(STDOUT_FILENO);
    ::dup2(file, STDOUT_FILENO);
    pf_EngineSolveResult out;
    const bool solved = static_cast<bool>(engine->solveMip(container, out));
    std::fflush(stdout);
    ::dup2(saved, STDOUT_FILENO);
    ::close(saved);
    ::close(file);
    std::ifstream printed(path);
    std::string line, said;
    while (std::getline(printed, line))
    {
        if (line.find("infeasible") != std::string::npos || line.find("No Solution Found") != std::string::npos)
            said += "[" + line + "] ";
    }
    std::remove(path);
    check(solved && out.status == pf_EngineStatus::Optimal && std::fabs(out.objective + 5.0) <= 1e-9,
          "the first solve is Optimal at -5");
    std::cout << "      what SYMPHONY printed of infeasibility: " << (said.empty() ? std::string("nothing") : said) << "\n";
    check(said.empty(), "SYMPHONY printed no line of infeasibility or of no solution");
}

// A load that reads nothing: a model file that does not exist, and one that exists and holds no model.
void caseSymphonyLoad()
{
    const std::unique_ptr<pf_SolverEngineBackend> engine = pf_SolverEngineRegistry::create("symphony");
    {
        OsiSymSolverInterface container;
        char arg0[] = "symphony", arg1[] = "-F", arg2[] = "/nonexistent/pf_engine_rules_absent.mps";
        char* argv[] = {arg0, arg1, arg2};
        check(!engine->loadFromArgv(container, 3, argv), "a model file that does not exist is a failed load");
    }
    {
        char name[] = "/tmp/pf_engine_rules_empty_XXXXXX";
        const int fd = ::mkstemp(name);
        check(fd >= 0, "a scratch file is made");
        if (fd >= 0) ::close(fd);
        OsiSymSolverInterface container;
        char arg0[] = "symphony", arg1[] = "-F";
        char* argv[] = {arg0, arg1, name};
        check(!engine->loadFromArgv(container, 3, argv), "a model file that holds no column is a failed load");
        std::remove(name);
    }
}

// A continuous price block under CBC: the rule names the MIP verb for an engine with no LP verb (and the LP verb for
// one that has it), and CBC's MIP verb solves a price container whose model has no integer column to its LP optimum:
// minimize -x - y with x + y <= 1.5, x <= 1, y <= 1 continuous, optimum -1.5.
void caseCbcLpBlock()
{
    const std::unique_ptr<pf_SolverEngineBackend> cbc = pf_SolverEngineRegistry::create("cbc");
    const std::unique_ptr<pf_SolverEngineBackend> clp = pf_SolverEngineRegistry::create("clp");
    check(cbc && clp, "the registry resolves cbc and clp");
    if (!cbc || !clp) return;
    check(pf_PriceSolveUsesMipVerb(false, cbc->caps().lp, cbc->caps().mip), "cbc prices a continuous block by its MIP verb");
    check(!pf_PriceSolveUsesMipVerb(false, clp->caps().lp, clp->caps().mip), "clp prices a continuous block by its LP verb");
    check(pf_PriceSolveUsesMipVerb(true, cbc->caps().lp, cbc->caps().mip), "an integer block is priced by the MIP verb");
    OsiSymSolverInterface container;
    container.setSymParam("verbosity", -2);
    const CoinBigIndex start[] = {0, 1, 2};
    const int index[] = {0, 0};
    const double value[] = {1.0, 1.0};
    const double collb[] = {0.0, 0.0}, colub[] = {1.0, 1.0}, obj[] = {-1.0, -1.0};
    const double rowlb[] = {-container.getInfinity()}, rowub[] = {1.5};
    const CoinPackedMatrix matrix(true, 1, 2, 2, value, index, start, 0);
    container.loadProblem(matrix, collb, colub, obj, rowlb, rowub);
    check(container.getNumIntegers() == 0, "the price container holds no integer column");
    pf_EngineSolveResult out;
    const bool solved = static_cast<bool>(cbc->solveMip(container, out));
    std::cout << "      cbc on the continuous block: status " << pf_EngineStatusName(out.status) << ", objective " << out.objective << "\n";
    check(solved && out.status == pf_EngineStatus::Optimal, "cbc's MIP verb solves the continuous block: Optimal");
    check(std::fabs(out.objective + 1.5) <= 1e-9, "its objective is the LP optimum, -1.5");
}

void caseSymphonyLpLimit()
{
    const std::unique_ptr<pf_SolverEngineBackend> engine = pf_SolverEngineRegistry::create("symphony");
    OsiSymSolverInterface container;
    container.setSymParam("verbosity", -2);
    buildDenseLp(container, 600, 1200);
    engine->timeLimitSeconds = 1.0;
    double before = -1.0;
    container.getSymParam("time_limit", before);
    pf_EngineSolveResult out;
    const double started = nowSeconds();
    const bool solved = static_cast<bool>(engine->solveLp(container, false, out));
    const double seconds = nowSeconds() - started;
    limitedSolveIsReported("symphony, the LP verb, asked for 1 s", solved, out, seconds, 0.0);
    double after = -2.0;
    container.getSymParam("time_limit", after);
    check(after == before, "the container's own time limit is as it was after the solve");
}

void caseCbcClpLimit()
{
    const std::unique_ptr<pf_SolverEngineBackend> engine = pf_SolverEngineRegistry::create("cbc");
    OsiClpSolverInterface container;
    container.messageHandler()->setLogLevel(0);
    buildMarketSplit(container);
    engine->timeLimitSeconds = 1.0;
    pf_EngineSolveResult out;
    const double started = nowSeconds();
    const bool solved = static_cast<bool>(engine->solveMip(container, out));
    const double seconds = nowSeconds() - started;
    limitedSolveIsReported("cbc over a Clp-held model, asked for 1 s", solved, out, seconds, 6.0);
    check(!out.primal.empty(), "the tree stopped there holds its incumbent");
}

void caseCbcProbeLimit()
{
    const std::unique_ptr<pf_SolverEngineBackend> engine = pf_SolverEngineRegistry::create("cbc");
    OsiSymSolverInterface container;
    container.setSymParam("verbosity", -2);
    buildUnboundedOverHardFeasibility(container);
    engine->timeLimitSeconds = 1.0;
    pf_EngineSolveResult out;
    const double started = nowSeconds();
    const bool solved = static_cast<bool>(engine->solveMip(container, out));
    const double seconds = nowSeconds() - started;
    limitedSolveIsReported("cbc, a finished search with no solution over an unbounded relaxation, asked for 1 s", solved, out, seconds, 6.0);
    check(out.status == pf_EngineStatus::Unknown, "a probe the limit ended decides nothing: Unknown, neither infeasible nor unbounded");
}

void caseHighsProbeLimit()
{
    const std::unique_ptr<pf_SolverEngineBackend> engine = pf_SolverEngineRegistry::create("highs");
    OsiSymSolverInterface container;
    container.setSymParam("verbosity", -2);
    buildUnboundedOverHardFeasibility(container);
    engine->timeLimitSeconds = 1.0;
    pf_EngineSolveResult out;
    const double started = nowSeconds();
    const bool solved = static_cast<bool>(engine->solveMip(container, out));
    const double seconds = nowSeconds() - started;
    limitedSolveIsReported("highs, unbounded-or-infeasible, asked for 1 s", solved, out, seconds, 6.0);
    check(out.status == pf_EngineStatus::Unknown, "a probe the limit ended decides nothing: Unknown, neither infeasible nor unbounded");
}

void caseLimitLeft()
{
    check(pf_EngineLimitLeft(0.0, 5.0) == 0.0, "a request with no limit leaves none for a further solve");
    check(pf_EngineLimitLeft(10.0, 4.0) == 6.0, "a limit of 10 s, 4 s spent, leaves 6 s");
    check(pf_EngineLimitLeft(10.0, 10.5) == 1.0e-3 && pf_EngineLimitLeft(10.0, 10.0) == 1.0e-3,
          "a limit already spent is still a limit: the further solve gets a millisecond, never none");
}

}   // namespace

int main(int argc, char** argv)
{
    const std::string which = (argc > 1) ? argv[1] : "";
    if (which == "cbc_gap") caseCbcGap();
    else if (which == "symphony_lp_limit") caseSymphonyLpLimit();
    else if (which == "cbc_clp_limit") caseCbcClpLimit();
    else if (which == "cbc_probe_limit") { caseLimitLeft(); caseCbcProbeLimit(); }
    else if (which == "highs_probe_limit") { caseLimitLeft(); caseHighsProbeLimit(); }
    else if (which == "cbc_lp_block") caseCbcLpBlock();
    else if (which == "symphony_resolve") caseSymphonyResolve();
    else if (which == "symphony_unrowed") caseSymphonyUnrowed();
    else if (which == "symphony_load") caseSymphonyLoad();
    else if (which == "symphony_quiet") caseSymphonyQuiet();
    else
    {
        std::cout << "usage: pf_EngineRules_Tests cbc_gap|symphony_lp_limit|cbc_clp_limit|cbc_probe_limit|highs_probe_limit|"
                     "symphony_resolve|symphony_unrowed|symphony_load|symphony_quiet\n";
        return 2;
    }
    std::cout << g_Checks << " checks, " << g_Failures << " failed\n";
    return g_Failures == 0 ? 0 : 1;
}
