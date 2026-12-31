//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_OracleEngine.cpp -- pf_OracleEngine.h: the engine solve of a coordinator's fused LP, the sign check,
// and the host-wide GPU lock. Which engine a node takes is the key pf.oracle.engine's rule (pf_Oracle.h).

#include "pf_Clock.h"
#include "pf_OracleEngine.h"
#include "pf_EngineContract.h"   // the application contract over an engine's point: its state, proof word, per-constraint tolerance and TolZero rule

#include "pf_Engine_CuOpt.h"
#include "pf_PointRules.h"
#include "pf_RowActivity.h"
#include "pf_RowCheck.h"

#include <coin/CoinPackedMatrix.hpp>
#include <coin/OsiClpSolverInterface.hpp>
#include <coin/OsiSolverInterface.hpp>

#include <Highs.h>

#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <exception>
#include <limits>
#include <sstream>

namespace
{
double msSince(const pf_RawClock::time_point& t0)
{
    return std::chrono::duration<double, std::milli>(pf_RawClock::now() - t0).count();
}

/** A3: the lock, held for the object's life. */
struct GpuLock
{
    int fd = -1;
    double waitMs = 0.0;
    bool held = false;
    explicit GpuLock(const std::string& path)
    {
        if (path.empty()) return;
        fd = ::open(path.c_str(), O_RDWR | O_CREAT, 0666);
        if (fd < 0) return;
        const pf_RawClock::time_point t0 = pf_RawClock::now();
        if (::flock(fd, LOCK_EX) == 0) held = true;
        waitMs = msSince(t0);
    }
    ~GpuLock()
    {
        if (fd >= 0)
        {
            if (held) ::flock(fd, LOCK_UN);
            ::close(fd);
        }
    }
};

std::string join(const std::vector<std::string>& v)
{
    if (v.empty()) return "-";
    std::string s;
    for (std::size_t i = 0U; i < v.size(); ++i) { if (i) s += ","; s += v[i]; }
    return s;
}

/** An exception out of the engine's call, for the record of the engine's failure: "exception: " and its own text on one
 *  line with no double quote, or "exception: unknown" where it is no std::exception or says nothing. Called in a
 *  handler, where it is the exception in flight. */
std::string thrownWhy()
{
    std::string text;
    try { throw; }
    catch (const std::exception& e) { text = e.what(); }
    catch (...) {}
    for (std::size_t i = 0U; i < text.size(); ++i)
        if (text[i] == '"' || text[i] == '\n' || text[i] == '\r') text[i] = ' ';
    return "exception: " + (text.empty() ? std::string("unknown") : text);
}

/** The checks every engine's answer goes through: A x against the rows, x against the bounds, the rc convention. */
void checkAnswer(const OsiSolverInterface* si, pf_EngineSolve& out)
{
    const int rows = si->getNumRows(), cols = si->getNumCols();
    if (static_cast<int>(out.x.size()) != cols || static_cast<int>(out.y.size()) != rows) return;
    const double* rlb = si->getRowLower();
    const double* rub = si->getRowUpper();
    double worst = 0.0;
    long nviol = 0L;
    const double appTol = pf_EnginePointAccept();   // the application contract's tolerance (0 = unset: nothing below is counted)
    long nviolApp = 0L;
    const double pf_infinity = si->getInfinity();
    // Each row is judged by pf_RowCheck.h at tol x max(1, |side|) on each side: its outward enclosure decides where it
    // can, a side it leaves uncertain is settled by the row's exact activity, and the rows so settled are recorded.
    pf_RowExactTally pf_exactStrict, pf_exactContract;
    for (int pf_rowIndex = 0; pf_rowIndex < rows; ++pf_rowIndex)
    {
        const CoinShallowPackedVector pf_row = si->getMatrixByRow()->getVector(pf_rowIndex);
        const auto pf_terms = [&pf_row, &out](const auto& add)
        {
            for (int pf_term = 0; pf_term < pf_row.getNumElements(); ++pf_term)
                add(pf_row.getElements()[pf_term], out.x[static_cast<std::size_t>(pf_row.getIndices()[pf_term])]);
        };
        const bool pf_hasLower = rlb[pf_rowIndex] > -pf_infinity, pf_hasUpper = rub[pf_rowIndex] < pf_infinity;
        const auto pf_judge = [&](double pf_tolerance)
        {
            return pf_JudgeRow(pf_terms,
                pf_hasLower, rlb[pf_rowIndex], pf_tolerance * std::max(1.0, std::fabs(rlb[pf_rowIndex])),
                pf_hasUpper, rub[pf_rowIndex], pf_tolerance * std::max(1.0, std::fabs(rub[pf_rowIndex])));
        };
        const auto pf_sideTolerance = [&](const pf_RowJudgement& pf_judged, double pf_tolerance)
        {
            return pf_tolerance * std::max(1.0, std::fabs(pf_judged.lowerSide ? rlb[pf_rowIndex] : rub[pf_rowIndex]));
        };
        const pf_RowJudgement pf_strict = pf_judge(1.0e-9);
        pf_exactStrict.add(pf_strict, std::to_string(pf_rowIndex), pf_sideTolerance(pf_strict, 1.0e-9));
        worst = std::max(worst, pf_strict.residual);
        if (pf_strict.violated) ++nviol;
        if (appTol > 0.0)
        {
            const pf_RowJudgement pf_contract = pf_judge(appTol);
            pf_exactContract.add(pf_contract, std::to_string(pf_rowIndex), pf_sideTolerance(pf_contract, appTol));
            if (pf_contract.violated) ++nviolApp;
        }
    }
    pf_exactStrict.record("engine_answer");
    pf_exactContract.record("engine_answer_contract");
    out.primalViolMax = worst;
    out.primalViolRows = nviol;
    const double* clb = si->getColLower();
    const double* cub = si->getColUpper();
    double bworst = 0.0;
    long bviol = 0L, bviolApp = 0L;
    for (int j = 0; j < cols; ++j)
    {
        const double xj = out.x[static_cast<std::size_t>(j)];
        double v = 0.0, at = 0.0;
        if (clb[j] > -si->getInfinity() && xj < clb[j]) { v = clb[j] - xj; at = clb[j]; }
        if (cub[j] < si->getInfinity() && xj > cub[j] && xj - cub[j] > v) { v = xj - cub[j]; at = cub[j]; }
        if (!std::isfinite(xj)) v = pf_PointDistanceOutside(xj, clb[j], cub[j]);
        bworst = std::max(bworst, v);
        const double bside = std::max(1.0, std::fabs(at));
        if (v > 1.0e-9 * bside) bviol++;
        if (appTol > 0.0 && v > appTol * bside) bviolApp++;
    }
    out.boundViolMax = bworst;
    out.boundViolRows = bviol;
    out.appTol = appTol;
    out.primalViolRowsApp = (appTol > 0.0) ? nviolApp : -1L;
    out.boundViolRowsApp = (appTol > 0.0) ? bviolApp : -1L;
    // the convention: rc against c - A'y and c + A'y
    if (static_cast<int>(out.rc.size()) == cols)
    {
        std::vector<double> aty(static_cast<std::size_t>(cols), 0.0);
        si->getMatrixByRow()->transposeTimes(out.y.data(), aty.data());
        const double* c = si->getObjCoefficients();
        double plus = 0.0, minus = 0.0;
        for (int j = 0; j < cols; ++j)
        {
            const double plusAt = std::fabs(out.rc[static_cast<std::size_t>(j)] - (c[j] - aty[static_cast<std::size_t>(j)]));
            const double minusAt = std::fabs(out.rc[static_cast<std::size_t>(j)] - (c[j] + aty[static_cast<std::size_t>(j)]));
            // a difference that is not a number agrees with neither convention
            plus = std::max(plus, std::isfinite(plusAt) ? plusAt : std::numeric_limits<double>::infinity());
            minus = std::max(minus, std::isfinite(minusAt) ? minusAt : std::numeric_limits<double>::infinity());
        }
        out.rcPlusDiff = plus;
        out.rcMinusDiff = minus;
        out.signFromRc = (plus <= minus) ? 1 : -1;
    }
}

/** The CLP cross-check: a clone of the fused LP solved by CLP, its duals beside the engine's. */
void clpCrossCheck(const OsiSolverInterface* si, pf_EngineSolve& out)
{
    const pf_RawClock::time_point t0 = pf_RawClock::now();
    OsiSolverInterface* const c = si->clone(true);
    if (c == nullptr) return;
    c->messageHandler()->setLogLevel(0);
    c->setHintParam(OsiDoReducePrint, true, OsiHintTry);
    c->initialSolve();
    out.clpChecked = true;
    out.clpMs = msSince(t0);
    if (c->isProvenOptimal())
    {
        out.clpObjective = c->getObjValue();
        const double* y = c->getRowPrice();
        const int rows = c->getNumRows();
        if (static_cast<int>(out.y.size()) == rows && y != nullptr)
        {
            double maxd = 0.0;
            long both = 0L, agree = 0L;
            for (int r = 0; r < rows; ++r)
            {
                maxd = std::max(maxd, std::fabs(out.y[static_cast<std::size_t>(r)] - y[r]));
                if (std::fabs(y[r]) > 1.0e-6 && std::fabs(out.y[static_cast<std::size_t>(r)]) > 1.0e-6)
                {
                    both++;
                    if ((y[r] > 0.0) == (out.y[static_cast<std::size_t>(r)] > 0.0)) agree++;
                }
            }
            out.clpYMaxDiff = maxd;
            out.clpRowsBoth = both;
            out.clpSignAgree = (both > 0L) ? static_cast<double>(agree) / static_cast<double>(both) : std::numeric_limits<double>::quiet_NaN();
        }
    }
    delete c;
}

/** Two values the same to the bit. */
bool sameBits(double a, double b)
{
    return std::memcmp(&a, &b, sizeof(double)) == 0;
}

/** A finite bound or side at or beyond HiGHS's infinity threshold, which HiGHS would read as infinite. */
bool outsideHighsRange(const OsiSolverInterface* si, double nativeInfinity)
{
    const auto outside = [si, nativeInfinity](const double* bounds, int count)
    {
        for (int i = 0; i < count; ++i)
        {
            const double magnitude = std::fabs(bounds[i]);
            if (std::isfinite(bounds[i]) && magnitude < si->getInfinity() && magnitude >= nativeInfinity) return true;
        }
        return false;
    };
    return outside(si->getColLower(), si->getNumCols()) || outside(si->getColUpper(), si->getNumCols())
        || outside(si->getRowLower(), si->getNumRows()) || outside(si->getRowUpper(), si->getNumRows());
}

/** The fused LP as HiGHS reads it: the OSI's infinities as HiGHS's. */
double highsLower(const OsiSolverInterface* si, double v) { return (v <= -si->getInfinity()) ? -kHighsInf : v; }
double highsUpper(const OsiSolverInterface* si, double v) { return (v >= si->getInfinity()) ? kHighsInf : v; }

/**
 * THE ROOT'S KEPT HiGHS (pf_RootStart.h): `h` holds this LP's structure. Each cost, column bound and row side that
 * differs from `si`'s is set from it (changeColsCost, changeColsBounds, changeRowsBounds), and the basis HiGHS holds
 * stays: its next run starts from it, without presolve. False when HiGHS refuses a change.
 */
bool refreshKeptHighs(Highs& h, const OsiSolverInterface* si)
{
    const int rows = si->getNumRows(), cols = si->getNumCols();
    const HighsLp& lp = h.getLp();
    std::vector<HighsInt> set;
    std::vector<double> lower, upper;
    const double* c = si->getObjCoefficients();
    for (int j = 0; j < cols; ++j)
    {
        if (!sameBits(c[j], lp.col_cost_[static_cast<std::size_t>(j)]))
        {
            set.push_back(static_cast<HighsInt>(j));
            lower.push_back(c[j]);
        }
    }
    if (!set.empty() && h.changeColsCost(static_cast<HighsInt>(set.size()), set.data(), lower.data()) != HighsStatus::kOk)
        return false;
    set.clear();
    lower.clear();
    for (int j = 0; j < cols; ++j)
    {
        const double lo = highsLower(si, si->getColLower()[j]), up = highsUpper(si, si->getColUpper()[j]);
        if (!sameBits(lo, lp.col_lower_[static_cast<std::size_t>(j)]) || !sameBits(up, lp.col_upper_[static_cast<std::size_t>(j)]))
        {
            set.push_back(static_cast<HighsInt>(j));
            lower.push_back(lo);
            upper.push_back(up);
        }
    }
    if (!set.empty()
        && h.changeColsBounds(static_cast<HighsInt>(set.size()), set.data(), lower.data(), upper.data()) != HighsStatus::kOk)
        return false;
    set.clear();
    lower.clear();
    upper.clear();
    for (int r = 0; r < rows; ++r)
    {
        const double lo = highsLower(si, si->getRowLower()[r]), up = highsUpper(si, si->getRowUpper()[r]);
        if (!sameBits(lo, lp.row_lower_[static_cast<std::size_t>(r)]) || !sameBits(up, lp.row_upper_[static_cast<std::size_t>(r)]))
        {
            set.push_back(static_cast<HighsInt>(r));
            lower.push_back(lo);
            upper.push_back(up);
        }
    }
    if (!set.empty()
        && h.changeRowsBounds(static_cast<HighsInt>(set.size()), set.data(), lower.data(), upper.data()) != HighsStatus::kOk)
        return false;
    return true;
}

/** The fused LP held in `si` as HiGHS reads it. */
HighsLp highsLpOf(const OsiSolverInterface* si)
{
    const int rows = si->getNumRows(), cols = si->getNumCols();
    HighsLp lp;
    lp.num_col_ = cols;
    lp.num_row_ = rows;
    lp.sense_ = (si->getObjSense() < 0.0) ? ObjSense::kMaximize : ObjSense::kMinimize;
    const double* c = si->getObjCoefficients();
    lp.col_cost_.assign(c, c + cols);
    lp.col_lower_.resize(static_cast<std::size_t>(cols));
    lp.col_upper_.resize(static_cast<std::size_t>(cols));
    for (int j = 0; j < cols; ++j)
    {
        lp.col_lower_[static_cast<std::size_t>(j)] = highsLower(si, si->getColLower()[j]);
        lp.col_upper_[static_cast<std::size_t>(j)] = highsUpper(si, si->getColUpper()[j]);
    }
    lp.row_lower_.resize(static_cast<std::size_t>(rows));
    lp.row_upper_.resize(static_cast<std::size_t>(rows));
    for (int r = 0; r < rows; ++r)
    {
        lp.row_lower_[static_cast<std::size_t>(r)] = highsLower(si, si->getRowLower()[r]);
        lp.row_upper_[static_cast<std::size_t>(r)] = highsUpper(si, si->getRowUpper()[r]);
    }
    const CoinPackedMatrix* const M = si->getMatrixByCol();
    lp.a_matrix_.format_ = MatrixFormat::kColwise;
    lp.a_matrix_.num_col_ = cols;
    lp.a_matrix_.num_row_ = rows;
    lp.a_matrix_.start_.clear();
    lp.a_matrix_.index_.clear();
    lp.a_matrix_.value_.clear();
    lp.a_matrix_.start_.reserve(static_cast<std::size_t>(cols) + 1U);
    const CoinBigIndex* starts = M->getVectorStarts();
    const int* lengths = M->getVectorLengths();
    const int* indices = M->getIndices();
    const double* elements = M->getElements();
    for (int j = 0; j < cols; ++j)
    {
        lp.a_matrix_.start_.push_back(static_cast<HighsInt>(lp.a_matrix_.value_.size()));
        for (int k = 0; k < lengths[j]; ++k)
        {
            lp.a_matrix_.index_.push_back(static_cast<HighsInt>(indices[starts[j] + k]));
            lp.a_matrix_.value_.push_back(elements[starts[j] + k]);
        }
    }
    lp.a_matrix_.start_.push_back(static_cast<HighsInt>(lp.a_matrix_.value_.size()));
    return lp;
}

/** False, with out.why, where HiGHS would not keep a finite bound or side of `si` finite (its infinity threshold). */
bool withinHighsRange(Highs& h, const OsiSolverInterface* si, pf_EngineSolve& out)
{
    double pf_nativeInfinity = 0.0;
    if (h.getOptionValue("infinite_bound", pf_nativeInfinity) != HighsStatus::kOk || !(pf_nativeInfinity > 0.0))
    {
        out.why = "highs did not report its bound range";
        return false;
    }
    if (outsideHighsRange(si, pf_nativeInfinity))
    {
        out.why = "highs cannot preserve a finite model bound at its infinity threshold";
        return false;
    }
    return true;
}

bool solveHighs(OsiSolverInterface* si, pf_EngineSolve& out, pf_RootHold* hold)
{
    const int rows = si->getNumRows(), cols = si->getNumCols();
    const ObjSense sense = (si->getObjSense() < 0.0) ? ObjSense::kMaximize : ObjSense::kMinimize;
    out.limitS = pf_OracleEngineSecondsFor(static_cast<long>(rows));   // by the LP's rows unless a limit is named
    // THE ROOT'S KEPT OBJECT (pf_RootStart.h), where it holds this LP's structure: the same generation and shape
    std::shared_ptr<Highs> h;
    if (hold != nullptr && hold->highs && hold->model != 0UL && hold->highsModel == hold->model)
    {
        const HighsLp& kept = hold->highs->getLp();
        if (kept.num_col_ == cols && kept.num_row_ == rows && kept.sense_ == sense)
        {
            h = hold->highs;
            if (!withinHighsRange(*h, si, out)) return false;
            if (refreshKeptHighs(*h, si))
            {
                out.start = "warm";
                out.startWhy = "kept";
            }
            else
            {
                h.reset();   // HiGHS refused a change: the LP is passed whole, as for a first solve
            }
        }
    }
    HighsStatus rs = HighsStatus::kError;
    for (int attempt = 0; attempt < 2; ++attempt)
    {
        if (!h)
        {
            if (hold != nullptr) hold->highs.reset();   // the object of another LP goes before this one is made
            h = std::make_shared<Highs>();
            if (!withinHighsRange(*h, si, out)) return false;
            h->setOptionValue("output_flag", false);
            if (h->passModel(highsLpOf(si)) != HighsStatus::kOk) { out.why = "highs refused the model"; return false; }
            if (hold != nullptr)
            {
                hold->highs = h;
                hold->highsModel = hold->model;
                if (out.startWhy == "-") out.startWhy = "new";
            }
        }
        h->setOptionValue("time_limit", out.limitS);
        h->zeroAllClocks();   // the limit is this solve's: HiGHS's run clock adds up every run of one object
        const pf_RawClock::time_point t0 = pf_RawClock::now();
        rs = h->run();
        out.solveMs = msSince(t0);
        // a warm solve that does not end optimal is solved again cold, as a first solve is: the cold path
        if (out.start == "warm" && (rs == HighsStatus::kError || h->getModelStatus() != HighsModelStatus::kOptimal))
        {
            out.start = "cold";
            out.startWhy = "kept_ended_" + ((rs == HighsStatus::kError) ? std::string("error")
                                                                          : h->modelStatusToString(h->getModelStatus()));
            out.warmMs = out.solveMs;
            h.reset();
            continue;
        }
        break;
    }
    if (rs == HighsStatus::kError) { out.why = "highs failed while solving"; return false; }
    out.method = "highs_default";
    out.status = h->modelStatusToString(h->getModelStatus());
    out.optimal = (h->getModelStatus() == HighsModelStatus::kOptimal);
    out.timedOut = (h->getModelStatus() == HighsModelStatus::kTimeLimit);   // the limit ended the solve: engine_timeout=1
    out.iterations = h->getInfo().simplex_iteration_count;
    const HighsSolution& sol = h->getSolution();
    if (sol.value_valid)
    {
        out.objective = h->getInfo().objective_function_value;
        out.x = sol.col_value;
    }
    if (sol.dual_valid)
    {
        out.y = sol.row_dual;
        out.rc = sol.col_dual;
    }
    out.haveValues = sol.value_valid && sol.dual_valid;
    return true;
}

bool solveCuOpt(OsiSolverInterface* si, const pf_EngineChoice& choice, pf_EngineSolve& out, pf_RootHold* hold)
{
    std::vector<std::pair<std::string, std::string> > params;
    const bool pdlp = (choice.engine == pf_OracleEngine::CuOptPdlp);
    params.push_back(std::make_pair("method", pdlp ? "1" : "3"));   // CUOPT_METHOD_PDLP 1, CUOPT_METHOD_BARRIER 3
    params.push_back(std::make_pair("presolve", "0"));
    params.push_back(std::make_pair("log_to_console", "false"));
    // The library's own log of this solve goes to a file, so that a solve that does not converge leaves a trace.
    if (!choice.logFile.empty()) params.push_back(std::make_pair("log_file", choice.logFile));
    out.logFile = choice.logFile;
    {
        std::ostringstream s;
        out.limitS = pf_OracleGpuEngineSeconds();   // 300 s unless a limit is named: the rows' form is the exact engine's
        s << out.limitS;
        params.push_back(std::make_pair("time_limit", s.str()));
    }
    if (pf_OracleEngineTol() > 0.0)
    {
        std::ostringstream t;
        t.precision(17);
        t << pf_OracleEngineTol();
        const char* names[6] = { "absolute_primal_tolerance", "relative_primal_tolerance", "absolute_dual_tolerance",
                                 "relative_dual_tolerance", "absolute_gap_tolerance", "relative_gap_tolerance" };
        for (int i = 0; i < 6; ++i) params.push_back(std::make_pair(names[i], t.str()));
    }
    // pf_EngineContract.h, pf.oracle.engine_pcr=on (the key's default; off = nothing is added): PDLP stops on each
    // constraint's own residual, the form of PlasticFog's row check.
    if (pdlp && pf_OracleEnginePerConstraint()) params.push_back(std::make_pair("per_constraint_residual", "true"));
    // pf_RootStart.h: PDLP is given the point of the root's last answer where that answer is of this LP's structure
    pf_Engine_CuOpt::RawStart start;
    const pf_Engine_CuOpt::RawStart* given = nullptr;
    if (hold != nullptr)
    {
        if (!hold->givePoint) out.startWhy = hold->withheld;
        else if (!pdlp) out.startWhy = "barrier";   // the setters serve PDLP alone
        else if (hold->model == 0UL || hold->pointModel != hold->model) out.startWhy = "no_point";
        else
        {
            start.primal = &hold->x;
            start.duals = &hold->y;
            given = &start;
        }
    }
    pf_Engine_CuOpt::RawResult raw;
    GpuLock lock(pf_GpuLockPath());
    out.lockWaitMs = lock.waitMs;
    out.lockHeld = lock.held;
    const pf_RawClock::time_point t0 = pf_RawClock::now();
    // an exception out of the engine's call is the engine's failure, recorded with its text below; the way back
    // (pf_ExactFallback.h) answers the same LP
    pf_Status st;
    std::string thrown;
    try { st = pf_Engine_CuOpt::solveLpRaw(*si, params, raw, given); }
    catch (...) { thrown = thrownWhy(); }
    out.solveMs = msSince(t0);
    if (given != nullptr)
    {
        out.startWhy = raw.start;   // given | setters_missing | size_mismatch | refused_primal | refused_dual
        // refused_dual: the primal is handed over and the duals are not
        out.start = raw.startGiven ? "warm" : (raw.start == "refused_dual" ? "primal" : "cold");
    }
    out.method = pdlp ? "pdlp" : "barrier";
    out.paramsApplied = join(raw.accepted);
    out.paramsRefused = join(raw.refused);
    out.version = raw.version;
    out.presolve = -1;
    for (std::size_t i = 0U; i < raw.accepted.size(); ++i) if (raw.accepted[i] == "presolve=0") out.presolve = 0;
    if (!thrown.empty())
    {
        out.why = thrown;
        out.status = "exception";
        return false;
    }
    if (!st.ok())
    {
        out.why = st.error() ? st.error()->message : std::string("refused");
        out.status = "refused";
        return false;
    }
    out.status = raw.terminationName;
    out.optimal = raw.optimal;
    // the limit ended the solve when the engine says so by name, or returned without an optimum having used its limit
    out.timedOut = !raw.optimal && (raw.terminationName.find("ime") != std::string::npos
                                    || (out.limitS > 0.0 && out.solveMs >= 1000.0 * out.limitS));
    out.haveValues = raw.haveValues;
    out.objective = raw.objective;
    if (raw.haveDualObjective) out.dualObjective = raw.dualObjective;
    out.engineSolveS = raw.solveTimeSeconds;
    out.x = raw.primal;
    out.y = raw.duals;
    out.rc = raw.reducedCosts;
    return true;
}

/**
 * PF_TEST_FAULT_WARM=corrupt (pf_TestFault.h): the warm answer's first column with a finite bound is put outside that
 * bound by max(1, |bound|), before the check judges the point.
 */
void corruptWarmAnswer(const OsiSolverInterface* si, pf_EngineSolve& out)
{
    const int cols = std::min(si->getNumCols(), static_cast<int>(out.x.size()));
    for (int j = 0; j < cols; ++j)
    {
        const double up = si->getColUpper()[j], lo = si->getColLower()[j];
        double to = 0.0;
        if (up < si->getInfinity()) to = up + std::max(1.0, std::fabs(up));
        else if (lo > -si->getInfinity()) to = lo - std::max(1.0, std::fabs(lo));
        else continue;
        std::ostringstream moved;
        moved.precision(17);
        moved << "col=" << j << " from=" << out.x[static_cast<std::size_t>(j)] << " to=" << to;
        out.x[static_cast<std::size_t>(j)] = to;
        out.corrupted = moved.str();
        return;
    }
}
}   // namespace

bool pf_EngineSolveFused(OsiSolverInterface* si, const pf_EngineChoice& choice, pf_EngineSolve& out, pf_RootHold* hold)
{
    out = pf_EngineSolve();
    out.engine = choice.name();
    // THE CHOICE ON THE RECORD: the reset above drops the choice the caller filed, so under
    // `auto` with cuOpt chosen every solve and seed record would read `engine_chosen=fixed engine_rows=0 engine_threshold=0`. The
    // choice is this function's argument: its reason, its rows and its threshold are copied here, for every engine.
    out.chosenBy = choice.chosenBy; out.rowsAtChoice = choice.rows; out.threshold = choice.threshold;
    if (si == nullptr) { out.why = "no LP"; return false; }
    bool ok = false;
    if (choice.engine == pf_OracleEngine::Highs) ok = solveHighs(si, out, hold);
    else if (choice.cuopt()) ok = solveCuOpt(si, choice, out, hold);
    else { out.why = "not an engine of this file"; return false; }
    const bool startedWarm = (hold != nullptr && choice.cuopt() && out.start != "cold");
    if (!ok && !startedWarm) return false;
    if (ok && hold != nullptr && hold->corruptWarmPoint && choice.cuopt() && out.start == "warm" && out.haveValues)
        corruptWarmAnswer(si, out);
    if (ok && out.haveValues) checkAnswer(si, out);
    // pf_RootStart.h: a GPU solve that started from the point given and whose answer the check refuses, or that did not
    // end optimal, is solved again without the point -- the path a cold start takes, judged after it as any solve is
    if (startedWarm && (!ok || !out.optimal || pf_EnginePointRefused(out)))
    {
        std::ostringstream note;
        note.precision(9);
        // a warm solve that threw keeps the exception's status and its text (solveCuOpt): the engine's failure
        const bool threw = !ok && out.status == "exception";
        note << "warm_status=" << ((ok || threw) ? out.status : std::string("refused"))
             << " warm_optimal=" << (out.optimal ? 1 : 0)
             << " warm_rows_beyond_tol=" << out.primalViolRowsApp << " warm_bounds_beyond_tol=" << out.boundViolRowsApp
             << " warm_rows_beyond_1e-9=" << out.primalViolRows << " warm_bounds_beyond_1e-9=" << out.boundViolRows
             << " warm_iterations=" << out.iterations;
        if (threw) note << " warm_why=\"" << out.why << "\"";
        const std::string why = (ok && out.optimal) ? "warm_refused" : "warm_failed";
        const std::string corrupted = out.corrupted;
        const double warmMs = out.solveMs;
        pf_EngineChoice cold = choice;
        const std::string::size_type dot = cold.logFile.rfind(".log");
        if (dot != std::string::npos) cold.logFile.insert(dot, "_cold");
        const bool givePoint = hold->givePoint;
        const std::string withheld = hold->withheld;
        hold->givePoint = false;
        hold->withheld = why;
        out = pf_EngineSolve();
        out.engine = choice.name();
        out.chosenBy = choice.chosenBy; out.rowsAtChoice = choice.rows; out.threshold = choice.threshold;
        const bool coldOk = solveCuOpt(si, cold, out, hold);
        hold->givePoint = givePoint;
        hold->withheld = withheld;
        if (!coldOk) return false;
        out.start = "cold";
        out.warmMs = warmMs;
        out.warmNote = note.str();
        out.corrupted = corrupted;
        if (out.haveValues) checkAnswer(si, out);
    }
    // THE CLP CROSS-CHECK, once per process, where CLP's own cost allows it (engine_sign_check)
    static bool checkedOnce = false;
    if (!checkedOnce && out.haveValues && si->getNumRows() <= pf_OracleEngineCheckRows())
    {
        checkedOnce = true;
        clpCrossCheck(si, out);
    }
    return true;
}

bool pf_EngineSolveFusedMip(const OsiSolverInterface& lp, const std::vector<char>& integer, double capSeconds, double gap,
                            bool heuristicsOnly, const std::string& logFile, pf_EngineMipSolve& out)
{
    out = pf_EngineMipSolve();
    out.engine = heuristicsOnly ? "cuopt_heuristics" : "cuopt";
    out.limitS = capSeconds;
    out.gap = gap;
    out.logFile = logFile;
    std::vector<std::pair<std::string, std::string> > params;
    {
        std::ostringstream s;
        s.precision(17);
        s << capSeconds;
        params.push_back(std::make_pair("time_limit", s.str()));
    }
    {
        std::ostringstream g;
        g.precision(17);
        g << gap;
        params.push_back(std::make_pair("mip_relative_gap", g.str()));
    }
    if (heuristicsOnly) params.push_back(std::make_pair("mip_heuristics_only", "true"));
    params.push_back(std::make_pair("log_to_console", "false"));
    // the library's own log of this solve goes to a file, so that a solve leaves a trace
    if (!logFile.empty()) params.push_back(std::make_pair("log_file", logFile));
    pf_Engine_CuOpt::MipRawResult raw;
    GpuLock lock(pf_GpuLockPath());
    out.lockWaitMs = lock.waitMs;
    out.lockHeld = lock.held;
    const pf_RawClock::time_point t0 = pf_RawClock::now();
    // an exception out of the engine's call is the engine's failure, recorded with its text below; CBC answers the same
    // model (pf_OracleRootMipSolve)
    pf_Status st;
    std::string thrown;
    try { st = pf_Engine_CuOpt::solveMipRaw(lp, integer, params, raw); }
    catch (...) { thrown = thrownWhy(); }
    out.solveMs = msSince(t0);
    out.attempted = true;
    out.paramsApplied = join(raw.accepted);
    out.paramsRefused = join(raw.refused);
    out.version = raw.version;
    out.integerColumns = raw.integerColumns;
    out.engineSolveS = raw.solveTimeSeconds;
    if (!thrown.empty())
    {
        out.why = thrown;
        out.status = "exception";
        return false;
    }
    if (!st.ok())
    {
        out.why = st.error() ? st.error()->message : std::string("refused");
        out.status = "refused";
        return false;
    }
    out.status = raw.terminationName;
    out.havePoint = raw.havePoint;
    if (raw.havePoint) out.x = raw.primal;
    return true;
}

bool pf_EngineCarryKept(const OsiSolverInterface* si, const pf_EngineChoice& choice, const pf_RootHold& hold, pf_EngineSolve& out)
{
    out = pf_EngineSolve();
    out.engine = choice.name();
    out.chosenBy = choice.chosenBy; out.rowsAtChoice = choice.rows; out.threshold = choice.threshold;
    if (si == nullptr || static_cast<int>(hold.x.size()) != si->getNumCols() || static_cast<int>(hold.y.size()) != si->getNumRows())
    {
        out.why = "no kept answer of this LP's size";
        return false;
    }
    out.status = hold.answerStatus.empty() ? std::string("-") : hold.answerStatus;
    out.optimal = true;
    out.haveValues = true;
    out.objective = hold.answerObjective;
    out.x = hold.x;
    out.y = hold.y;
    out.iterations = 0L;
    out.solveMs = 0.0;
    out.start = "none";
    out.startWhy = "unchanged";
    if (!choice.clp()) checkAnswer(si, out);
    return true;
}
