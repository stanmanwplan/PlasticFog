//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_CuOptMip_Tests.cpp -- THE ADAPTER'S INTEGER SOLVE (pf_Engine_CuOpt::solveMipRaw) and the product's check of its
// point (pf_MipPointCheck.h). A small integer model is handed over with its variable types, the time limit is handed to
// the library by name, the primal point alone comes back, and the product's own check admits it; the relaxation's point
// of the same model is refused by the same check.
//
//   pf_CuOptMip_Tests stub <cuopt stub>       the stub's integer model: the point (3, 2) handed back and admitted; the
//                                             limit and the gap handed over; the same matrix with continuous columns
//                                             is another problem; the relaxation's point (3, 1.5) refused
//   pf_CuOptMip_Tests no_interface <stub_lp>  a library without the integer interface (cuOptIsMIP): refused by name,
//                                             no solve made
//   pf_CuOptMip_Tests limit <cuopt stub>      the time limit refused by the library: no solve made; marks not one per
//                                             column: refused before the library is opened; cuOptIsMIP failing: no solve
//   pf_CuOptMip_Tests gpu                     the installed cuOpt (PF_CUOPT_LIB): three small integer models, a knapsack
//                                             and a facility model among them, each solved on the device and its point
//                                             admitted by the check at the value found by enumeration; 77 (skipped)
//                                             where the probe does not pass

#include "pf_CuOptProbe.h"
#include "pf_Engine_CuOpt.h"
#include "pf_MipPointCheck.h"

#include <coin/CoinPackedMatrix.hpp>
#include <coin/CoinPackedVector.hpp>
#include <coin/OsiClpSolverInterface.hpp>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <fstream>
#include <limits>
#include <sstream>
#include <string>
#include <sys/file.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace
{
int pf_failures = 0;

void check(bool pf_ok, const std::string& pf_what)
{
    std::printf("%s  %s\n", pf_ok ? "ok  " : "FAIL", pf_what.c_str());
    if (!pf_ok) ++pf_failures;
}

// The contract's defaults (pf.contract.row_tol, pf_ContractIntTol()): the tolerances the root judges with.
const double PF_ROW_TOL = 1.0e-9;
const double PF_INT_TOL = 1.0e-6;

/** A model from dense rows: costs, column bounds, rows as (coefficients, lower, upper). */
struct pf_Dense
{
    std::vector<double> cost, lower, upper;
    std::vector<std::vector<double> > rows;
    std::vector<double> rowLower, rowUpper;
};

void load(const pf_Dense& pf_d, OsiClpSolverInterface& pf_model)
{
    const int pf_cols = static_cast<int>(pf_d.cost.size());
    CoinPackedMatrix pf_matrix(false, 0, 0);
    pf_matrix.setDimensions(0, pf_cols);
    for (std::size_t pf_i = 0U; pf_i < pf_d.rows.size(); ++pf_i)
    {
        CoinPackedVector pf_row;
        for (int pf_j = 0; pf_j < pf_cols; ++pf_j)
            if (pf_d.rows[pf_i][static_cast<std::size_t>(pf_j)] != 0.0) pf_row.insert(pf_j, pf_d.rows[pf_i][static_cast<std::size_t>(pf_j)]);
        pf_matrix.appendRow(pf_row);
    }
    pf_model.messageHandler()->setLogLevel(0);
    pf_model.loadProblem(pf_matrix, pf_d.lower.data(), pf_d.upper.data(), pf_d.cost.data(), pf_d.rowLower.data(),
                         pf_d.rowUpper.data());
}

/** The stub's integer model: minimize 2x + 3y, x + y >= 4.5, 0 <= x <= 3, 0 <= y <= 10, x and y integer. */
pf_Dense smallInteger(double pf_infinity)
{
    pf_Dense pf_d;
    pf_d.cost = {2.0, 3.0};
    pf_d.lower = {0.0, 0.0};
    pf_d.upper = {3.0, 10.0};
    pf_d.rows = {{1.0, 1.0}};
    pf_d.rowLower = {4.5};
    pf_d.rowUpper = {pf_infinity};
    return pf_d;
}

std::string readAll(const std::string& pf_path)
{
    std::ifstream pf_in(pf_path.c_str());
    std::ostringstream pf_s;
    pf_s << pf_in.rdbuf();
    return pf_s.str();
}

std::string tempPath(const char* pf_tag)
{
    char pf_name[256];
    std::snprintf(pf_name, sizeof(pf_name), "/tmp/pf_cuopt_mip_%s_%ld", pf_tag, static_cast<long>(::getpid()));
    std::remove(pf_name);
    return pf_name;
}

void clearStubEnv()
{
    unsetenv("PF_CUOPT_FORCE_UNAVAILABLE");
    unsetenv("PF_STUB_FAIL_GETTER");
    unsetenv("PF_STUB_FORCE_TIME_LIMIT");
    unsetenv("PF_STUB_REFUSE_PARAM");
    unsetenv("PF_CUOPT_STUB_PARAM_FILE");
    unsetenv("PF_STUB_SOLVE_FILE");
}

int countLines(const std::string& pf_text, const std::string& pf_line)
{
    int pf_n = 0;
    std::istringstream pf_in(pf_text);
    std::string pf_l;
    while (std::getline(pf_in, pf_l)) if (pf_l == pf_line) ++pf_n;
    return pf_n;
}

int caseStub(const char* pf_lib)
{
    clearStubEnv();
    setenv("PF_CUOPT_LIB", pf_lib, 1);
    const std::string pf_params = tempPath("params"), pf_solves = tempPath("solves");
    setenv("PF_CUOPT_STUB_PARAM_FILE", pf_params.c_str(), 1);
    setenv("PF_STUB_SOLVE_FILE", pf_solves.c_str(), 1);
    OsiClpSolverInterface pf_model;
    load(smallInteger(pf_model.getInfinity()), pf_model);
    const std::vector<char> pf_marks = {1, 1};
    const std::vector<std::pair<std::string, std::string> > pf_parameters = {{"time_limit", "7"}, {"mip_relative_gap", "0"}};
    pf_Engine_CuOpt::MipRawResult pf_raw;
    const pf_Status pf_st = pf_Engine_CuOpt::solveMipRaw(pf_model, pf_marks, pf_parameters, pf_raw);
    check(pf_st.ok(), "the stub's integer model is solved (" + (pf_st.error() ? pf_st.error()->message : std::string("ok")) + ")");
    check(pf_raw.integerColumns == 2L, "both columns are handed over as integer");
    check(pf_raw.havePoint && pf_raw.primal.size() == 2U, "one value per column comes back");
    check(pf_raw.havePoint && pf_raw.primal[0] == 3.0 && pf_raw.primal[1] == 2.0, "the point is the integer optimum (3, 2)");
    check(pf_raw.terminationName == "optimal", "the termination is recorded (" + pf_raw.terminationName + ")");
    check(pf_raw.version == "99.9.9", "the library's version is recorded (" + pf_raw.version + ")");
    const std::string pf_handed = readAll(pf_params);
    check(countLines(pf_handed, "time_limit=7") == 1, "the time limit is handed to the library by name");
    check(countLines(pf_handed, "mip_relative_gap=0") == 1, "the gap is handed to the library by name");
    check(pf_raw.accepted.size() == 2U && pf_raw.refused.empty(), "both parameters are recorded as accepted");
    check(countLines(readAll(pf_solves), "solve") == 1, "one solve is made");
    const pf_MipPointJudgement pf_judged = pf_JudgeMipPoint(pf_model, pf_marks, pf_raw.primal, PF_ROW_TOL, PF_INT_TOL);
    check(pf_judged.admitted && pf_judged.why == "admitted", "the product's check admits the point (" + pf_judged.why + ")");
    check(pf_judged.value == 12.0, "the product forms the point's value, 12");

    // The relaxation's optimum of the same model, (3, 1.5): the check refuses it on its integer column.
    const pf_MipPointJudgement pf_relaxed = pf_JudgeMipPoint(pf_model, pf_marks, {3.0, 1.5}, PF_ROW_TOL, PF_INT_TOL);
    check(!pf_relaxed.admitted && pf_relaxed.why == "integer_beyond" && pf_relaxed.intsBeyond == 1L
          && pf_relaxed.intWorstColumn == 1 && pf_relaxed.intDevMax == 0.5,
          "the relaxation's point (3, 1.5) is refused on column 1 by 0.5 (" + pf_relaxed.why + ")");
    // A point off a row: (3, 1) is integral and 0.5 short of the row's side.
    const pf_MipPointJudgement pf_short = pf_JudgeMipPoint(pf_model, pf_marks, {3.0, 1.0}, PF_ROW_TOL, PF_INT_TOL);
    // the residual is measured from the enclosure of the activity, rounded outward: 0.5 to within its last places
    check(!pf_short.admitted && pf_short.why == "row_beyond" && pf_short.rowsBeyond == 1L && pf_short.rowWorstIndex == 0
          && std::fabs(pf_short.rowWorst - 0.5) <= 1.0e-12,
          "an integral point 0.5 short of the row is refused (" + pf_short.why + ")");

    // The same matrix with its columns marked continuous is another problem: the stub recognizes the integer model by
    // its types, so the solve it is handed fails.
    pf_Engine_CuOpt::MipRawResult pf_continuous;
    const pf_Status pf_st2 = pf_Engine_CuOpt::solveMipRaw(pf_model, std::vector<char>{0, 0}, pf_parameters, pf_continuous);
    check(!pf_st2.ok() && pf_continuous.integerColumns == 0L && !pf_continuous.havePoint,
          "with no column marked, the variable types handed over are continuous and the stub's integer answer is not given");
    std::remove(pf_params.c_str());
    std::remove(pf_solves.c_str());
    clearStubEnv();
    return pf_failures == 0 ? 0 : 1;
}

int caseNoInterface(const char* pf_lib)
{
    clearStubEnv();
    setenv("PF_CUOPT_LIB", pf_lib, 1);
    const std::string pf_solves = tempPath("solves_lp");
    setenv("PF_STUB_SOLVE_FILE", pf_solves.c_str(), 1);
    check(pf_CuOptProbe::probeCached().ok, "the library without the integer interface passes the probe");
    check(!pf_CuOptProbe::probeCached().integerInterface, "the probe records no integer interface");
    OsiClpSolverInterface pf_model;
    load(smallInteger(pf_model.getInfinity()), pf_model);
    pf_Engine_CuOpt::MipRawResult pf_raw;
    const pf_Status pf_st = pf_Engine_CuOpt::solveMipRaw(pf_model, std::vector<char>{1, 1}, {{"time_limit", "7"}}, pf_raw);
    const std::string pf_message = pf_st.error() ? pf_st.error()->message : std::string();
    check(!pf_st.ok() && pf_message.find("cuOptIsMIP") != std::string::npos,
          "the integer solve is refused, naming the interface (" + pf_message + ")");
    check(countLines(readAll(pf_solves), "solve") == 0, "no solve is made");
    // the same library still solves the stub's LP
    OsiClpSolverInterface pf_lp;
    pf_Dense pf_a;
    pf_a.cost = {2.0, 2.0};
    pf_a.lower = {0.0, 0.0};
    pf_a.upper = {10.0, 10.0};
    pf_a.rows = {{1.0, 1.0}};
    pf_a.rowLower = {3.0};
    pf_a.rowUpper = {pf_lp.getInfinity()};
    load(pf_a, pf_lp);
    pf_Engine_CuOpt::RawResult pf_lpRaw;
    const pf_Status pf_lpSt = pf_Engine_CuOpt::solveLpRaw(pf_lp, {}, pf_lpRaw);
    check(pf_lpSt.ok() && pf_lpRaw.optimal && pf_lpRaw.objective == 6.0, "the same library solves an LP");
    std::remove(pf_solves.c_str());
    clearStubEnv();
    return pf_failures == 0 ? 0 : 1;
}

int caseLimit(const char* pf_lib)
{
    clearStubEnv();
    setenv("PF_CUOPT_LIB", pf_lib, 1);
    const std::string pf_solves = tempPath("solves_limit");
    setenv("PF_STUB_SOLVE_FILE", pf_solves.c_str(), 1);
    OsiClpSolverInterface pf_model;
    load(smallInteger(pf_model.getInfinity()), pf_model);
    const std::vector<char> pf_marks = {1, 1};

    setenv("PF_STUB_REFUSE_PARAM", "time_limit", 1);
    pf_Engine_CuOpt::MipRawResult pf_raw;
    pf_Status pf_st = pf_Engine_CuOpt::solveMipRaw(pf_model, pf_marks, {{"time_limit", "7"}, {"mip_relative_gap", "0"}}, pf_raw);
    std::string pf_message = pf_st.error() ? pf_st.error()->message : std::string();
    check(!pf_st.ok() && pf_message.find("time_limit=7") != std::string::npos,
          "a refused time limit: the call fails naming it (" + pf_message + ")");
    check(pf_raw.refused.size() == 1U && pf_raw.refused[0] == "time_limit=7" && pf_raw.accepted.size() == 1U,
          "the refused limit and the accepted gap are recorded");
    check(countLines(readAll(pf_solves), "solve") == 0, "no solve is made without the time limit");
    unsetenv("PF_STUB_REFUSE_PARAM");

    pf_st = pf_Engine_CuOpt::solveMipRaw(pf_model, std::vector<char>{1}, {{"time_limit", "7"}}, pf_raw);
    pf_message = pf_st.error() ? pf_st.error()->message : std::string();
    check(!pf_st.ok() && pf_message.find("one mark per column") != std::string::npos,
          "marks that are not one per column are refused (" + pf_message + ")");

    setenv("PF_STUB_FAIL_GETTER", "is_mip", 1);
    pf_st = pf_Engine_CuOpt::solveMipRaw(pf_model, pf_marks, {{"time_limit", "7"}}, pf_raw);
    pf_message = pf_st.error() ? pf_st.error()->message : std::string();
    check(!pf_st.ok() && pf_message.find("cuOptIsMIP failed") != std::string::npos,
          "the library unable to say whether it holds a mixed-integer problem: no solve (" + pf_message + ")");
    check(countLines(readAll(pf_solves), "solve") == 0, "still no solve is made");
    unsetenv("PF_STUB_FAIL_GETTER");

    pf_st = pf_Engine_CuOpt::solveMipRaw(pf_model, pf_marks, {{"time_limit", "7"}}, pf_raw);
    check(pf_st.ok() && countLines(readAll(pf_solves), "solve") == 1, "with the limit taken the solve is made");
    std::remove(pf_solves.c_str());
    clearStubEnv();
    return pf_failures == 0 ? 0 : 1;
}

/** The best value of a model with every column integer and bounded, by enumeration over its integer points. */
double enumerate(const pf_Dense& pf_d)
{
    const std::size_t pf_n = pf_d.cost.size();
    std::vector<double> pf_x(pf_d.lower);
    double pf_best = std::numeric_limits<double>::infinity();
    for (;;)
    {
        bool pf_feasible = true;
        for (std::size_t pf_i = 0U; pf_i < pf_d.rows.size() && pf_feasible; ++pf_i)
        {
            double pf_a = 0.0;
            for (std::size_t pf_j = 0U; pf_j < pf_n; ++pf_j) pf_a += pf_d.rows[pf_i][pf_j] * pf_x[pf_j];
            if (pf_a < pf_d.rowLower[pf_i] - 1.0e-12 || pf_a > pf_d.rowUpper[pf_i] + 1.0e-12) pf_feasible = false;
        }
        if (pf_feasible)
        {
            double pf_v = 0.0;
            for (std::size_t pf_j = 0U; pf_j < pf_n; ++pf_j) pf_v += pf_d.cost[pf_j] * pf_x[pf_j];
            if (pf_v < pf_best) pf_best = pf_v;
        }
        std::size_t pf_k = 0U;
        while (pf_k < pf_n && pf_x[pf_k] >= pf_d.upper[pf_k]) { pf_x[pf_k] = pf_d.lower[pf_k]; ++pf_k; }
        if (pf_k == pf_n) break;
        pf_x[pf_k] += 1.0;
    }
    return pf_best;
}

void solveOnDevice(const std::string& pf_name, const pf_Dense& pf_d, const std::vector<char>& pf_marks, double pf_expected)
{
    OsiClpSolverInterface pf_model;
    load(pf_d, pf_model);
    pf_Engine_CuOpt::MipRawResult pf_raw;
    const pf_Status pf_st = pf_Engine_CuOpt::solveMipRaw(pf_model, pf_marks,
                                                         {{"time_limit", "60"}, {"mip_relative_gap", "0"}, {"log_to_console", "false"}}, pf_raw);
    check(pf_st.ok(), pf_name + ": solved on the device (" + (pf_st.error() ? pf_st.error()->message : pf_raw.terminationName) + ")");
    check(pf_raw.havePoint, pf_name + ": a point comes back");
    if (!pf_raw.havePoint) return;
    const pf_MipPointJudgement pf_judged = pf_JudgeMipPoint(pf_model, pf_marks, pf_raw.primal, PF_ROW_TOL, PF_INT_TOL);
    char pf_line[512];
    std::snprintf(pf_line, sizeof(pf_line), "%s: the check admits the point (%s; row worst %.3g, integer deviation %.3g, "
                  "value %.17g, enumerated %.17g, version %s, termination %s)", pf_name.c_str(), pf_judged.why.c_str(),
                  pf_judged.rowWorst, pf_judged.intDevMax, pf_judged.value, pf_expected, pf_raw.version.c_str(),
                  pf_raw.terminationName.c_str());
    check(pf_judged.admitted, pf_line);
    check(std::fabs(pf_judged.value - pf_expected) <= 1.0e-9 * std::max(1.0, std::fabs(pf_expected)),
          pf_name + ": its value is the enumerated optimum");
}

int caseGpu()
{
    clearStubEnv();
    const pf_CuOptProbeResult& pf_probed = pf_CuOptProbe::probeCached();
    if (!pf_probed.ok || !pf_probed.integerInterface)
    {
        std::printf("SKIP  cuOpt cannot solve an integer model here (probe %s, integer interface %d)\n",
                    pf_probed.outcome.c_str(), pf_probed.integerInterface ? 1 : 0);
        return 77;
    }
    // the host's GPU lock (pf.oracle.gpu_lock's default), held across the three solves
    const int pf_lock = ::open("/tmp/pf_gpu.lock", O_RDWR | O_CREAT, 0666);
    if (pf_lock >= 0 && ::flock(pf_lock, LOCK_EX) != 0)
    {
        ::close(pf_lock);
        std::printf("FAIL  the host's GPU lock could not be taken\n");
        return 1;
    }
    const double pf_inf = OsiClpSolverInterface().getInfinity();
    // 1. the stub's model
    solveOnDevice("small", smallInteger(pf_inf), {1, 1}, 12.0);
    // 2. a knapsack: maximize value under one weight row, as a minimum of the negated values; eight binary columns
    pf_Dense pf_k;
    pf_k.cost = {-23.0, -31.0, -29.0, -44.0, -53.0, -38.0, -63.0, -85.0};
    pf_k.lower.assign(8U, 0.0);
    pf_k.upper.assign(8U, 1.0);
    pf_k.rows = {{92.0, 57.0, 49.0, 68.0, 60.0, 43.0, 67.0, 84.0}};
    pf_k.rowLower = {-pf_inf};
    pf_k.rowUpper = {165.0};
    solveOnDevice("knapsack", pf_k, std::vector<char>(8U, 1), enumerate(pf_k));
    // 3. a facility model with continuous assignments: three sites (binary, opening costs) serving four customers,
    // each customer's demand met in full, a site serving only when open; the optimum of the mixed model is the best
    // over the site choices of the opening costs plus each customer's cheapest open site.
    pf_Dense pf_f;
    const double pf_open[3] = {12.0, 9.5, 14.25};
    const double pf_serve[3][4] = {{3.0, 7.5, 6.0, 9.0}, {8.0, 2.5, 7.0, 4.5}, {5.5, 6.0, 1.5, 3.0}};
    for (int pf_i = 0; pf_i < 3; ++pf_i) pf_f.cost.push_back(pf_open[pf_i]);
    for (int pf_i = 0; pf_i < 3; ++pf_i)
        for (int pf_j = 0; pf_j < 4; ++pf_j) pf_f.cost.push_back(pf_serve[pf_i][pf_j]);
    pf_f.lower.assign(15U, 0.0);
    pf_f.upper.assign(15U, 1.0);
    for (int pf_j = 0; pf_j < 4; ++pf_j)
    {
        std::vector<double> pf_row(15U, 0.0);
        for (int pf_i = 0; pf_i < 3; ++pf_i) pf_row[static_cast<std::size_t>(3 + 4 * pf_i + pf_j)] = 1.0;
        pf_f.rows.push_back(pf_row);
        pf_f.rowLower.push_back(1.0);
        pf_f.rowUpper.push_back(1.0);
    }
    for (int pf_i = 0; pf_i < 3; ++pf_i)
        for (int pf_j = 0; pf_j < 4; ++pf_j)
        {
            std::vector<double> pf_row(15U, 0.0);
            pf_row[static_cast<std::size_t>(3 + 4 * pf_i + pf_j)] = 1.0;
            pf_row[static_cast<std::size_t>(pf_i)] = -1.0;
            pf_f.rows.push_back(pf_row);
            pf_f.rowLower.push_back(-pf_inf);
            pf_f.rowUpper.push_back(0.0);
        }
    double pf_best = std::numeric_limits<double>::infinity();
    for (int pf_mask = 1; pf_mask < 8; ++pf_mask)
    {
        double pf_v = 0.0;
        for (int pf_i = 0; pf_i < 3; ++pf_i) if (pf_mask & (1 << pf_i)) pf_v += pf_open[pf_i];
        for (int pf_j = 0; pf_j < 4; ++pf_j)
        {
            double pf_c = std::numeric_limits<double>::infinity();
            for (int pf_i = 0; pf_i < 3; ++pf_i) if (pf_mask & (1 << pf_i)) pf_c = std::min(pf_c, pf_serve[pf_i][pf_j]);
            pf_v += pf_c;
        }
        pf_best = std::min(pf_best, pf_v);
    }
    std::vector<char> pf_fmarks(15U, 0);
    for (int pf_i = 0; pf_i < 3; ++pf_i) pf_fmarks[static_cast<std::size_t>(pf_i)] = 1;
    solveOnDevice("facility", pf_f, pf_fmarks, pf_best);
    if (pf_lock >= 0)
    {
        ::flock(pf_lock, LOCK_UN);
        ::close(pf_lock);
    }
    return pf_failures == 0 ? 0 : 1;
}
}   // namespace

int main(int pf_argc, char** pf_argv)
{
    const std::string pf_case = (pf_argc >= 2) ? pf_argv[1] : std::string();
    if (pf_case == "stub" && pf_argc == 3) return caseStub(pf_argv[2]);
    if (pf_case == "no_interface" && pf_argc == 3) return caseNoInterface(pf_argv[2]);
    if (pf_case == "limit" && pf_argc == 3) return caseLimit(pf_argv[2]);
    if (pf_case == "gpu" && pf_argc == 2) return caseGpu();
    std::fprintf(stderr, "usage: pf_CuOptMip_Tests stub|no_interface|limit <stub library> | gpu\n");
    return 2;
}
