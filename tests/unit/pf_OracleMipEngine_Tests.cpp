//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_OracleMipEngine_Tests.cpp -- THE ROOT'S FUSED MIP ON THE GPU (pf_OracleMipEngine.h): the engine's point checked,
// admitted with no proof and no bound, or refused with CBC answering the same model; the test hook that alters the point
// before the check. Where CBC answers, its result is compared, field by field, with CBC's alone on the same model: the
// status, the proof, the point, the polished value, the objective and the bound the root's round zero reads -- so the word
// the root publishes is the one it publishes without the GPU engine.
//
//   pf_OracleMipEngine_Tests admitted <cuopt stub>     the stub's integer model: the point admitted (engine_point), the cap
//                                                      and the gap handed over, no proof and no bound, the polish's value;
//                                                      the same under cuopt_heuristics, which hands the heuristics over
//   pf_OracleMipEngine_Tests fractional <cuopt stub>   PF_TEST_FAULT_MIP_POINT=fractional@1038 set by the test: the point
//                                                      refused on its integer column, CBC answering as CBC alone; the hook
//                                                      does not act at another service
//   pf_OracleMipEngine_Tests row <cuopt stub>          PF_TEST_FAULT_MIP_POINT=row@1038: the point refused on its row, CBC
//                                                      answering as CBC alone
//   pf_OracleMipEngine_Tests failed <cuopt stub>       the time limit refused by the library, and the point not read back:
//                                                      no point judged, CBC answering as CBC alone
//   pf_OracleMipEngine_Tests no_interface <stub_lp>    a library without the integer interface: the engine fails, CBC
//                                                      answers as CBC alone
//   pf_OracleMipEngine_Tests unavailable <cuopt stub>  cuOpt made unavailable (PF_CUOPT_FORCE_UNAVAILABLE=1), the probe's
//                                                      refusal of a host without the library or a GPU: CBC answers
//   pf_OracleMipEngine_Tests threw <stub that throws>  the library's solve throws (PF_STUB_THROW=solve, solve_other): the
//                                                      engine's failure recorded with the exception's text, no point
//                                                      judged, CBC answering as CBC alone
//   pf_OracleMipEngine_Tests gpu                       the installed cuOpt on a knapsack and a facility model with
//                                                      continuous assignments: admitted at the optimum found by enumeration;
//                                                      77 (skipped) where cuOpt cannot solve an integer model here
//   pf_OracleMipEngine_Tests gpu_fractional            the same facility model with PF_TEST_FAULT_MIP_POINT=fractional@1038:
//                                                      refused, CBC answering as CBC alone; 77 where cuOpt cannot run

#include "pf_CuOptProbe.h"
#include "pf_OracleMipEngine.h"

#include <coin/CoinPackedMatrix.hpp>
#include <coin/CoinPackedVector.hpp>
#include <coin/OsiClpSolverInterface.hpp>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <limits>
#include <sstream>
#include <string>
#include <unistd.h>
#include <vector>

namespace
{
int pf_failures = 0;
const unsigned long long PF_ROOT = 1038ULL;

void check(bool pf_ok, const std::string& pf_what)
{
    std::printf("%s  %s\n", pf_ok ? "ok  " : "FAIL", pf_what.c_str());
    if (!pf_ok) ++pf_failures;
}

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

/** Three sites (binary, with opening costs) serving four customers, each customer's demand met in full by continuous
 *  assignments, a site serving only when open. */
pf_Dense facility(double pf_infinity, double& pf_best)
{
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
            pf_f.rowLower.push_back(-pf_infinity);
            pf_f.rowUpper.push_back(0.0);
        }
    // the optimum: the best over the site choices of the opening costs plus each customer's cheapest open site
    pf_best = std::numeric_limits<double>::infinity();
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
    return pf_f;
}

std::vector<char> facilityMarks()
{
    std::vector<char> pf_marks(15U, 0);
    for (int pf_i = 0; pf_i < 3; ++pf_i) pf_marks[static_cast<std::size_t>(pf_i)] = 1;
    return pf_marks;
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
    std::snprintf(pf_name, sizeof(pf_name), "/tmp/pf_root_mip_%s_%ld", pf_tag, static_cast<long>(::getpid()));
    std::remove(pf_name);
    return pf_name;
}

int countLines(const std::string& pf_text, const std::string& pf_line)
{
    int pf_n = 0;
    std::istringstream pf_in(pf_text);
    std::string pf_l;
    while (std::getline(pf_in, pf_l)) if (pf_l == pf_line) ++pf_n;
    return pf_n;
}

/** The root's ask: the fused MIP's cap, a gap of zero, the check at the product's tolerances (pf.contract.row_tol's
 *  default, 1e-9 on the side's scale; pf_ContractIntTol(), 1e-6), no polish limit. */
pf_OracleMipEngineAsk askOf(double pf_cap, bool pf_heuristics, const std::string& pf_log, unsigned long long pf_service)
{
    pf_OracleMipEngineAsk pf_ask;
    pf_ask.capSeconds = pf_cap;
    pf_ask.gap = 0.0;
    pf_ask.heuristicsOnly = pf_heuristics;
    pf_ask.logFile = pf_log;
    pf_ask.rowTol = 1.0e-9;
    pf_ask.intTol = 1.0e-6;
    pf_ask.service = pf_service;
    pf_ask.polishLimitSeconds = 0.0;
    return pf_ask;
}

bool sameBits(double pf_a, double pf_b) { return (std::isnan(pf_a) && std::isnan(pf_b)) || pf_a == pf_b; }

/** CBC's answer through the way back against CBC's alone: every field the root's round zero and its bound read. */
void sameAsCbcAlone(const std::string& pf_tag, const OsiClpSolverInterface& pf_model, const std::vector<char>& pf_marks,
                    double pf_cap, double pf_gap, const pf_OracleMipResult& pf_answered)
{
    pf_OracleMipResult pf_alone;
    pf_OracleMipSolve(pf_model, pf_marks, pf_cap, pf_gap, nullptr, pf_alone, 0.0);
    std::ostringstream pf_said;
    pf_said.precision(17);
    pf_said << pf_tag << ": CBC's answer is CBC's alone (status " << pf_answered.status << "/" << pf_alone.status
            << ", proven " << pf_answered.proven << "/" << pf_alone.proven << ", polished " << pf_answered.polished << "/"
            << pf_alone.polished << ", bound " << pf_answered.bound << "/" << pf_alone.bound << ")";
    check(pf_answered.status == pf_alone.status && pf_answered.proven == pf_alone.proven
          && pf_answered.havePoint == pf_alone.havePoint && pf_answered.x == pf_alone.x
          && sameBits(pf_answered.polished, pf_alone.polished) && sameBits(pf_answered.objective, pf_alone.objective)
          && sameBits(pf_answered.bound, pf_alone.bound) && pf_answered.engine == "cbc" && pf_alone.engine == "cbc",
          pf_said.str());
}

int caseAdmitted(const char* pf_lib)
{
    setenv("PF_CUOPT_LIB", pf_lib, 1);
    const std::string pf_params = tempPath("params"), pf_solves = tempPath("solves"), pf_log = tempPath("log");
    setenv("PF_CUOPT_STUB_PARAM_FILE", pf_params.c_str(), 1);
    setenv("PF_STUB_SOLVE_FILE", pf_solves.c_str(), 1);
    OsiClpSolverInterface pf_model;
    load(smallInteger(pf_model.getInfinity()), pf_model);
    const std::vector<char> pf_marks = {1, 1};
    pf_OracleMipResult pf_out;
    pf_OracleMipEngineRecord pf_rec;
    pf_OracleRootMipSolve(pf_model, pf_marks, askOf(7.0, false, pf_log, PF_ROOT), pf_out, pf_rec);
    check(pf_rec.gpu.attempted && pf_rec.gpu.havePoint && pf_rec.gpu.integerColumns == 2L,
          "the model is handed to the engine with both columns integer, and a point comes back");
    check(pf_rec.gpu.status == "optimal", "the engine's termination is recorded (" + pf_rec.gpu.status + ")");
    const std::string pf_handed = readAll(pf_params);
    check(countLines(pf_handed, "time_limit=7") == 1 && countLines(pf_handed, "mip_relative_gap=0") == 1,
          "the fused MIP's cap and gap are handed over by name");
    check(countLines(pf_handed, "log_to_console=false") == 1 && countLines(pf_handed, "log_file=" + pf_log) == 1,
          "the library's log goes to the solve's own file");
    check(pf_handed.find("mip_heuristics_only") == std::string::npos, "no heuristics-only setting under cuopt");
    check(countLines(readAll(pf_solves), "solve") == 1, "one solve is made");
    check(pf_rec.judged.admitted && pf_rec.admitted && pf_rec.why == "admitted" && !pf_rec.fellBack,
          "the check admits the point; CBC is not asked (" + pf_rec.why + ")");
    check(pf_out.status == "engine_point" && pf_out.engine == "cuopt", "the result is the engine's point (" + pf_out.status + ")");
    check(!pf_out.proven, "it is not proven: the engine's termination is not read as a proof");
    check(pf_out.bound == -std::numeric_limits<double>::infinity() && std::isnan(pf_out.gapRel),
          "it carries no bound and no gap: the engine's bound is not read");
    check(pf_out.havePoint && pf_out.polishOk && pf_out.x == std::vector<double>({3.0, 2.0}),
          "the polished point is (3, 2)");
    check(pf_out.polished == 12.0 && pf_out.objective == 12.0, "its value, formed by the product, is 12");

    // cuopt_heuristics: the same, with the heuristics handed over
    std::remove(pf_params.c_str());
    pf_OracleRootMipSolve(pf_model, pf_marks, askOf(7.0, true, pf_log, PF_ROOT), pf_out, pf_rec);
    check(countLines(readAll(pf_params), "mip_heuristics_only=true") == 1 && pf_rec.gpu.engine == "cuopt_heuristics"
          && pf_out.engine == "cuopt_heuristics" && pf_out.status == "engine_point",
          "cuopt_heuristics hands the heuristics over and its point is admitted the same way");
    std::remove(pf_params.c_str());
    std::remove(pf_solves.c_str());
    return pf_failures == 0 ? 0 : 1;
}

int caseFault(const char* pf_lib, const char* pf_kind)
{
    setenv("PF_CUOPT_LIB", pf_lib, 1);
    OsiClpSolverInterface pf_model;
    load(smallInteger(pf_model.getInfinity()), pf_model);
    const std::vector<char> pf_marks = {1, 1};
    pf_OracleMipResult pf_out;
    pf_OracleMipEngineRecord pf_rec;
    pf_OracleRootMipSolve(pf_model, pf_marks, askOf(7.0, false, std::string(), PF_ROOT), pf_out, pf_rec);
    const bool pf_fractional = std::string(pf_kind) == "fractional";
    check(pf_rec.gpu.havePoint && pf_rec.gpu.x == std::vector<double>({3.0, 2.0}),
          "the engine's point is recorded as it came back, (3, 2)");
    if (pf_fractional)
    {
        check(pf_rec.fault == "col=0 from=3 to=2.5", "the hook moves the first integer column by a half (" + pf_rec.fault + ")");
        check(pf_rec.judged.why == "integer_beyond" && pf_rec.judged.intsBeyond == 1L && pf_rec.judged.intDevMax == 0.5,
              "the check refuses the point on its integer column (" + pf_rec.judged.why + ")");
    }
    else
    {
        check(pf_rec.fault == "row=0 col=0 from=3 to=2 activity_from=5 activity_to=4",
              "the hook moves the first column whose move by one puts a row beyond its side (" + pf_rec.fault + ")");
        check(pf_rec.judged.why == "row_beyond" && pf_rec.judged.rowsBeyond == 1L && pf_rec.judged.intsBeyond == 0L
              && pf_rec.judged.boundsBeyond == 0L, "the check refuses the point on its row alone (" + pf_rec.judged.why + ")");
    }
    check(!pf_rec.admitted && pf_rec.why == "point_refused" && pf_rec.fellBack, "the point is refused and CBC answers");
    sameAsCbcAlone(pf_kind, pf_model, pf_marks, 7.0, 0.0, pf_out);
    check(pf_out.status == "optimal" && pf_out.proven && pf_out.x == std::vector<double>({3.0, 2.0}),
          "CBC proves the optimum (3, 2) as it does alone");
    // the hook acts in the service it names and nowhere else
    pf_OracleRootMipSolve(pf_model, pf_marks, askOf(7.0, false, std::string(), PF_ROOT + 10ULL), pf_out, pf_rec);
    check(pf_rec.fault == "-" && pf_rec.admitted && pf_out.status == "engine_point", "at another service the point is admitted");
    return pf_failures == 0 ? 0 : 1;
}

int caseFailed(const char* pf_lib)
{
    setenv("PF_CUOPT_LIB", pf_lib, 1);
    OsiClpSolverInterface pf_model;
    load(smallInteger(pf_model.getInfinity()), pf_model);
    const std::vector<char> pf_marks = {1, 1};
    pf_OracleMipResult pf_out;
    pf_OracleMipEngineRecord pf_rec;
    setenv("PF_STUB_REFUSE_PARAM", "time_limit", 1);
    pf_OracleRootMipSolve(pf_model, pf_marks, askOf(7.0, false, std::string(), PF_ROOT), pf_out, pf_rec);
    check(!pf_rec.admitted && pf_rec.why == "engine_failed" && pf_rec.gpu.status == "refused"
          && pf_rec.gpu.why.find("time_limit=7") != std::string::npos && pf_rec.judged.why == "-" && pf_rec.fellBack,
          "the limit refused: no solve, no point judged, CBC answers (" + pf_rec.gpu.why + ")");
    sameAsCbcAlone("limit refused", pf_model, pf_marks, 7.0, 0.0, pf_out);
    unsetenv("PF_STUB_REFUSE_PARAM");
    setenv("PF_STUB_FAIL_GETTER", "primal", 1);
    pf_OracleRootMipSolve(pf_model, pf_marks, askOf(7.0, false, std::string(), PF_ROOT), pf_out, pf_rec);
    check(!pf_rec.admitted && pf_rec.fellBack && pf_rec.judged.why == "-"
          && (pf_rec.why == "no_point" || pf_rec.why == "engine_failed"),
          "the point not read back: nothing judged, CBC answers (" + pf_rec.why + ")");
    sameAsCbcAlone("no point", pf_model, pf_marks, 7.0, 0.0, pf_out);
    unsetenv("PF_STUB_FAIL_GETTER");
    return pf_failures == 0 ? 0 : 1;
}

int caseEngineAbsent(const char* pf_lib, bool pf_forceUnavailable)
{
    setenv("PF_CUOPT_LIB", pf_lib, 1);
    if (pf_forceUnavailable) setenv("PF_CUOPT_FORCE_UNAVAILABLE", "1", 1);
    OsiClpSolverInterface pf_model;
    load(smallInteger(pf_model.getInfinity()), pf_model);
    const std::vector<char> pf_marks = {1, 1};
    pf_OracleMipResult pf_out;
    pf_OracleMipEngineRecord pf_rec;
    pf_OracleRootMipSolve(pf_model, pf_marks, askOf(7.0, false, std::string(), PF_ROOT), pf_out, pf_rec);
    check(!pf_rec.admitted && pf_rec.why == "engine_failed" && pf_rec.gpu.status == "refused" && pf_rec.fellBack
          && !pf_rec.gpu.why.empty(), "the engine cannot solve the model here: CBC answers (" + pf_rec.gpu.why + ")");
    sameAsCbcAlone(pf_forceUnavailable ? "unavailable" : "no integer interface", pf_model, pf_marks, 7.0, 0.0, pf_out);
    return pf_failures == 0 ? 0 : 1;
}

/** The library's solve throws (the stub that throws, PF_STUB_THROW): the exception does not leave the root's solve, the
 *  engine's failure is recorded with the exception's text, no point is judged, and CBC answers as it does alone; with
 *  nothing thrown the same library's point is admitted. */
int caseThrew(const char* pf_lib)
{
    setenv("PF_CUOPT_LIB", pf_lib, 1);
    OsiClpSolverInterface pf_model;
    load(smallInteger(pf_model.getInfinity()), pf_model);
    const std::vector<char> pf_marks = {1, 1};
    const char* const pf_kinds[2][2] = {{"solve", "exception: the stub's solve threw"}, {"solve_other", "exception: unknown"}};
    for (const auto& pf_kind : pf_kinds)
    {
        const std::string pf_tag = std::string("PF_STUB_THROW=") + pf_kind[0];
        setenv("PF_STUB_THROW", pf_kind[0], 1);
        pf_OracleMipResult pf_out;
        pf_OracleMipEngineRecord pf_rec;
        try
        {
            pf_OracleRootMipSolve(pf_model, pf_marks, askOf(7.0, false, std::string(), PF_ROOT), pf_out, pf_rec);
        }
        catch (...)
        {
            check(false, pf_tag + ": the exception leaves the root's solve");
            continue;
        }
        check(pf_rec.gpu.attempted && !pf_rec.gpu.havePoint && pf_rec.gpu.status == "exception" && pf_rec.gpu.why == pf_kind[1],
              pf_tag + ": the engine's failure is recorded with the exception's text (" + pf_rec.gpu.status + ", "
              + pf_rec.gpu.why + ")");
        check(!pf_rec.admitted && pf_rec.why == "engine_failed" && pf_rec.judged.why == "-" && pf_rec.fellBack,
              pf_tag + ": no point is judged and CBC answers (" + pf_rec.why + ")");
        sameAsCbcAlone(pf_tag, pf_model, pf_marks, 7.0, 0.0, pf_out);
        check(pf_out.status == "optimal" && pf_out.proven && pf_out.x == std::vector<double>({3.0, 2.0}),
              pf_tag + ": CBC proves the optimum (3, 2) as it does alone");
    }
    unsetenv("PF_STUB_THROW");
    pf_OracleMipResult pf_out;
    pf_OracleMipEngineRecord pf_rec;
    pf_OracleRootMipSolve(pf_model, pf_marks, askOf(7.0, false, std::string(), PF_ROOT), pf_out, pf_rec);
    check(pf_rec.admitted && pf_out.status == "engine_point" && pf_out.polished == 12.0,
          "with nothing thrown the same library's point is admitted (" + pf_rec.why + ")");
    return pf_failures == 0 ? 0 : 1;
}

bool deviceCanRun()
{
    const pf_CuOptProbeResult& pf_probed = pf_CuOptProbe::probeCached();
    if (pf_probed.ok && pf_probed.integerInterface) return true;
    std::printf("SKIP  cuOpt cannot solve an integer model here (probe %s, integer interface %d)\n",
                pf_probed.outcome.c_str(), pf_probed.integerInterface ? 1 : 0);
    return false;
}

int caseGpu()
{
    if (!deviceCanRun()) return 77;
    const double pf_inf = OsiClpSolverInterface().getInfinity();
    // a knapsack: maximize value under one weight row, as a minimum of the negated values; eight binary columns
    pf_Dense pf_k;
    pf_k.cost = {-23.0, -31.0, -29.0, -44.0, -53.0, -38.0, -63.0, -85.0};
    pf_k.lower.assign(8U, 0.0);
    pf_k.upper.assign(8U, 1.0);
    pf_k.rows = {{92.0, 57.0, 49.0, 68.0, 60.0, 43.0, 67.0, 84.0}};
    pf_k.rowLower = {-pf_inf};
    pf_k.rowUpper = {165.0};
    double pf_knapsackBest = std::numeric_limits<double>::infinity();
    for (int pf_mask = 0; pf_mask < 256; ++pf_mask)
    {
        double pf_w = 0.0, pf_v = 0.0;
        for (int pf_j = 0; pf_j < 8; ++pf_j)
            if (pf_mask & (1 << pf_j)) { pf_w += pf_k.rows[0][static_cast<std::size_t>(pf_j)]; pf_v += pf_k.cost[static_cast<std::size_t>(pf_j)]; }
        if (pf_w <= 165.0) pf_knapsackBest = std::min(pf_knapsackBest, pf_v);
    }
    double pf_facilityBest = 0.0;
    const pf_Dense pf_f = facility(pf_inf, pf_facilityBest);
    const struct { const char* name; const pf_Dense* model; std::vector<char> marks; double best; } pf_cases[2] = {
        {"knapsack", &pf_k, std::vector<char>(8U, 1), pf_knapsackBest},
        {"facility", &pf_f, facilityMarks(), pf_facilityBest}};
    for (const auto& pf_case : pf_cases)
    {
        OsiClpSolverInterface pf_model;
        load(*pf_case.model, pf_model);
        pf_OracleMipResult pf_out;
        pf_OracleMipEngineRecord pf_rec;
        pf_OracleRootMipSolve(pf_model, pf_case.marks, askOf(60.0, false, tempPath(pf_case.name), PF_ROOT), pf_out, pf_rec);
        std::ostringstream pf_said;
        pf_said.precision(17);
        pf_said << pf_case.name << ": admitted on the device (" << pf_rec.why << ", engine " << pf_rec.gpu.status << " "
                << pf_rec.gpu.version << ", row worst " << pf_rec.judged.rowWorst << ", integer deviation "
                << pf_rec.judged.intDevMax << ", lock held " << pf_rec.gpu.lockHeld << ")";
        check(pf_rec.admitted && pf_out.status == "engine_point" && !pf_out.proven && pf_rec.gpu.lockHeld, pf_said.str());
        std::ostringstream pf_value;
        pf_value.precision(17);
        pf_value << pf_case.name << ": the polished value is the enumerated optimum (" << pf_out.polished << ", " << pf_case.best << ")";
        check(std::fabs(pf_out.polished - pf_case.best) <= 1.0e-9 * std::max(1.0, std::fabs(pf_case.best)), pf_value.str());
    }
    return pf_failures == 0 ? 0 : 1;
}

int caseGpuFractional()
{
    if (!deviceCanRun()) return 77;
    const double pf_inf = OsiClpSolverInterface().getInfinity();
    double pf_best = 0.0;
    OsiClpSolverInterface pf_model;
    load(facility(pf_inf, pf_best), pf_model);
    const std::vector<char> pf_marks = facilityMarks();
    pf_OracleMipResult pf_out;
    pf_OracleMipEngineRecord pf_rec;
    pf_OracleRootMipSolve(pf_model, pf_marks, askOf(60.0, false, tempPath("facility_fractional"), PF_ROOT), pf_out, pf_rec);
    check(pf_rec.gpu.havePoint && pf_rec.fault.rfind("col=", 0) == 0 && pf_rec.judged.why == "integer_beyond"
          && pf_rec.why == "point_refused" && pf_rec.fellBack, "the device's point, altered, is refused and CBC answers (" + pf_rec.fault + ")");
    sameAsCbcAlone("facility", pf_model, pf_marks, 60.0, 0.0, pf_out);
    check(pf_out.status == "optimal" && pf_out.proven && std::fabs(pf_out.polished - pf_best) <= 1.0e-9 * std::max(1.0, std::fabs(pf_best)),
          "CBC proves the enumerated optimum");
    return pf_failures == 0 ? 0 : 1;
}
}   // namespace

int main(int pf_argc, char** pf_argv)
{
    const std::string pf_case = (pf_argc >= 2) ? pf_argv[1] : std::string();
    // every hook and stub knob the cases set is set here, before the product reads any of them once
    unsetenv("PF_CUOPT_FORCE_UNAVAILABLE");
    unsetenv("PF_STUB_FAIL_GETTER");
    unsetenv("PF_STUB_FORCE_TIME_LIMIT");
    unsetenv("PF_STUB_REFUSE_PARAM");
    unsetenv("PF_CUOPT_STUB_PARAM_FILE");
    unsetenv("PF_STUB_SOLVE_FILE");
    unsetenv("PF_STUB_THROW");
    unsetenv("PF_TEST_FAULT_MIP_POINT");
    if (pf_case == "fractional" || pf_case == "gpu_fractional") setenv("PF_TEST_FAULT_MIP_POINT", "fractional@1038", 1);
    if (pf_case == "row") setenv("PF_TEST_FAULT_MIP_POINT", "row@1038", 1);
    if (pf_case == "admitted" && pf_argc == 3) return caseAdmitted(pf_argv[2]);
    if ((pf_case == "fractional" || pf_case == "row") && pf_argc == 3) return caseFault(pf_argv[2], pf_case.c_str());
    if (pf_case == "failed" && pf_argc == 3) return caseFailed(pf_argv[2]);
    if (pf_case == "no_interface" && pf_argc == 3) return caseEngineAbsent(pf_argv[2], false);
    if (pf_case == "unavailable" && pf_argc == 3) return caseEngineAbsent(pf_argv[2], true);
    if (pf_case == "threw" && pf_argc == 3) return caseThrew(pf_argv[2]);
    if (pf_case == "gpu" && pf_argc == 2) return caseGpu();
    if (pf_case == "gpu_fractional" && pf_argc == 2) return caseGpuFractional();
    std::fprintf(stderr, "usage: pf_OracleMipEngine_Tests admitted|fractional|row|failed|no_interface|unavailable|threw <stub library> | gpu | gpu_fractional\n");
    return 2;
}
