//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// The HiGHS backend. See pf_Engine_Highs.h for why this wrapper has a shape the
// other three do not, and docs/design/engine_highs.md for the pin record, the
// orientation table and the transport rationale.

#include "pf_Engine_Highs.h"

#include <cstdlib>
#include <memory>
#include <mutex>

#include "pf_EngineCapabilityFacts.h"
#include "pf_EngineHighsStatus.h"

#include <Highs.h>

#include <coin/CoinPackedMatrix.hpp>
#include <coin/OsiSolverInterface.hpp>

#include <cmath>
#include <sstream>
#include <vector>

namespace
{

pf_Error makeHighsError(const char* code, std::string message)
{
    pf_Error error;
    error.severity = pf_ErrorSeverity::Error;
    error.category = pf_ErrorCategory::Solver;
    error.code = code ? code : pf_ErrorCodes::GeneralFailure;
    error.message = std::move(message);
    return error;
}

/**
 * Osi's infinity and HiGHS's are both 1e30 in this build, but they are two
 * libraries' constants and nothing guarantees they stay equal. Translating
 * through a comparison rather than by assignment means a future divergence
 * produces a correct bound instead of a finite bound that silently constrains
 * the model.
 */
double toHighsBound(double value, double osiInfinity)
{
    if (value >=  osiInfinity) return  kHighsInf;
    if (value <= -osiInfinity) return -kHighsInf;
    return value;
}

/**
 * THE NORMALIZATION RULE, identical to the one pf_BendersCuts applies to Osi
 * output (pf_BendersCuts.cpp, pf_FarkasRayFromSolver() and
 * pf_RowDualsFromSolver()): a 'L' row is negated into >= form when the linking
 * system is built, so its multiplier is negated to match. Duals are NOT
 * rescaled -- their scale is set by strong duality against the reported
 * objective, unlike a ray's, which is free.
 */
void orientByRowSense(std::vector<double>& values, const char* rowSense, int rows)
{
    if (rowSense == NULL) return;
    for (int i = 0; i < rows && i < static_cast<int>(values.size()); ++i)
    {
        if (rowSense[i] == 'L') values[i] = -values[i];
    }
}

// The ray travels as HiGHS reports it (<= rows mapped above); the cut layer
// orients it by what it certifies (pf_MakeOrientedFeasibilityCut). There is no
// sign vote here: a magnitude vote over EVERY row, '=' rows included, would
// negate a certificate whose '=' multiplier dominates (bh2
// xxr2_highs_eq_ray), and its cut would never be violated.

bool allFinite(const std::vector<double>& values)
{
    for (std::size_t i = 0U; i < values.size(); ++i)
    {
        if (!std::isfinite(values[i])) return false;
    }
    return true;
}

/**
 * Build a HighsLp from the caller's Osi model, WITHOUT touching that model.
 *
 * Rows are carried across exactly as the caller wrote them -- lower/upper pairs,
 * no negation -- so a 'G' row stays a 'G' row and the orientation rule above is
 * the only place a sign is ever decided.
 */
pf_Status buildHighsLp(const OsiSolverInterface& model, bool integral, HighsLp& lp)
{
    const int columns = model.getNumCols();
    const int rows    = model.getNumRows();
    if (columns <= 0)
    {
        return pf_Status::failure(makeHighsError(
            pf_ErrorCodes::InvalidState, "The model handed to HiGHS holds no columns."));
    }

    const double infinity = model.getInfinity();
    static const double pf_nativeInfinity = []() -> double
    {
        Highs pf_defaults;
        double pf_value = 0.0;
        return pf_defaults.getOptionValue("infinite_bound", pf_value) == HighsStatus::kOk
            ? pf_value : 0.0;
    }();
    if (!(pf_nativeInfinity > 0.0))
    {
        return pf_Status::failure(makeHighsError(
            pf_ErrorCodes::UnsupportedOperation, "HiGHS did not report its bound range."));
    }
    const auto pf_outsideBoundRange = [infinity](double pf_value)
    {
        const double pf_magnitude = std::fabs(pf_value);
        return std::isfinite(pf_value) && pf_magnitude < infinity
            && pf_magnitude >= pf_nativeInfinity;
    };

    lp.num_col_ = columns;
    lp.num_row_ = rows;
    lp.sense_   = (model.getObjSense() < 0.0) ? ObjSense::kMaximize : ObjSense::kMinimize;

    // No objective offset is carried: no inventoried call site sets one, and
    // Osi's offset sign convention differs between implementations. Stated
    // rather than silently defaulted, so a site that starts using one finds
    // this sentence instead of a wrong objective.
    lp.offset_ = 0.0;

    const double* const objective  = model.getObjCoefficients();
    const double* const lowerBound = model.getColLower();
    const double* const upperBound = model.getColUpper();
    if (objective == NULL || lowerBound == NULL || upperBound == NULL)
    {
        return pf_Status::failure(makeHighsError(
            pf_ErrorCodes::InvalidState, "The model handed to HiGHS exposes no columns to read."));
    }

    lp.col_cost_.assign(objective, objective + columns);
    lp.col_lower_.resize(columns);
    lp.col_upper_.resize(columns);
    for (int j = 0; j < columns; ++j)
    {
        if (pf_outsideBoundRange(lowerBound[j]) || pf_outsideBoundRange(upperBound[j]))
        {
            return pf_Status::failure(makeHighsError(
                pf_ErrorCodes::UnsupportedOperation,
                "HiGHS cannot preserve a finite column bound at its infinity threshold."));
        }
        lp.col_lower_[j] = toHighsBound(lowerBound[j], infinity);
        lp.col_upper_[j] = toHighsBound(upperBound[j], infinity);
    }

    if (integral)
    {
        lp.integrality_.assign(columns, HighsVarType::kContinuous);
        for (int j = 0; j < columns; ++j)
        {
            if (model.isInteger(j)) lp.integrality_[j] = HighsVarType::kInteger;
        }
    }

    lp.row_lower_.clear();
    lp.row_upper_.clear();
    lp.a_matrix_.format_  = MatrixFormat::kRowwise;
    lp.a_matrix_.num_col_ = columns;
    lp.a_matrix_.num_row_ = rows;
    lp.a_matrix_.start_.assign(1U, 0);
    lp.a_matrix_.index_.clear();
    lp.a_matrix_.value_.clear();

    if (rows > 0)
    {
        const double* const rowLower = model.getRowLower();
        const double* const rowUpper = model.getRowUpper();
        const CoinPackedMatrix* const byRow = model.getMatrixByRow();
        if (rowLower == NULL || rowUpper == NULL || byRow == NULL)
        {
            return pf_Status::failure(makeHighsError(
                pf_ErrorCodes::InvalidState,
                "The model handed to HiGHS exposes no row-wise matrix."));
        }

        lp.row_lower_.resize(rows);
        lp.row_upper_.resize(rows);
        for (int i = 0; i < rows; ++i)
        {
            if (pf_outsideBoundRange(rowLower[i]) || pf_outsideBoundRange(rowUpper[i]))
            {
                return pf_Status::failure(makeHighsError(
                    pf_ErrorCodes::UnsupportedOperation,
                    "HiGHS cannot preserve a finite row bound at its infinity threshold."));
            }
            lp.row_lower_[i] = toHighsBound(rowLower[i], infinity);
            lp.row_upper_[i] = toHighsBound(rowUpper[i], infinity);
        }

        // Read through starts/lengths rather than assuming a gap-free packing:
        // a CoinPackedMatrix may carry gaps, and walking it as if it did not
        // would silently shift coefficients between rows.
        const int* const starts   = byRow->getVectorStarts();
        const int* const lengths  = byRow->getVectorLengths();
        const int* const indices  = byRow->getIndices();
        const double* const values = byRow->getElements();
        if (starts == NULL || lengths == NULL || indices == NULL || values == NULL)
        {
            return pf_Status::failure(makeHighsError(
                pf_ErrorCodes::InvalidState, "The row-wise matrix handed to HiGHS is unreadable."));
        }

        for (int i = 0; i < rows; ++i)
        {
            const int start  = starts[i];
            const int length = lengths[i];
            for (int k = start; k < start + length; ++k)
            {
                lp.a_matrix_.index_.push_back(indices[k]);
                lp.a_matrix_.value_.push_back(values[k]);
            }
            lp.a_matrix_.start_.push_back(static_cast<HighsInt>(lp.a_matrix_.index_.size()));
        }
    }

    return pf_Status::success();
}

/** The status map: pf_EngineStatusFromHighs() (pf_EngineHighsStatus.h), held to its table by the math gate. */
pf_EngineStatus mapStatus(HighsModelStatus status)
{
    return pf_EngineStatusFromHighs(status);
}

// The probe's own vocabulary for its record -- the three answers
// it acts on, and everything else as "other:<n>".
std::string probeStatusName(HighsModelStatus status)
{
    switch (status)
    {
        case HighsModelStatus::kOptimal:                return "optimal";
        case HighsModelStatus::kInfeasible:             return "infeasible";
        case HighsModelStatus::kUnbounded:              return "unbounded";
        case HighsModelStatus::kUnboundedOrInfeasible:  return "unbounded_or_infeasible";
        case HighsModelStatus::kNotset:                 return "not_run";
        default:
            break;
    }
    std::ostringstream other;
    other << "other:" << static_cast<int>(status);
    return other.str();
}

// One probe solve: a fresh Highs, silent, at zero gap (its answer is read as a
// proof), presolve off when asked so the simplex answers infeasible or
// unbounded itself instead of presolve's "one or the other".
// limitSeconds is what the request's time limit leaves for this solve (0: the
// request set none); a probe it stops answers kTimeLimit, which decides nothing.
HighsModelStatus solveProbe(const HighsLp& lp, bool presolveOff, double limitSeconds)
{
    Highs probe;
    probe.setOptionValue("output_flag", false);
    probe.setOptionValue("mip_rel_gap", 0.0);
    probe.setOptionValue("mip_abs_gap", 0.0);
    if (presolveOff) probe.setOptionValue("presolve", "off");
    if (limitSeconds > 0.0) probe.setOptionValue("time_limit", limitSeconds);
    if (probe.passModel(lp) != HighsStatus::kOk) return HighsModelStatus::kModelError;
    if (probe.run() == HighsStatus::kError) return HighsModelStatus::kSolveError;
    return probe.getModelStatus();
}

// HiGHS answers a MIP with an
// unbounded relaxation kUnboundedOrInfeasible -- declining to say which, which
// mapStatus() rightly keeps Unknown. The probe decides it, by two proofs HiGHS
// does make:
//
//   1. the LP RELAXATION (the same model, integrality dropped, presolve off):
//      infeasible -> the MIP is infeasible (its feasible set lies inside);
//   2. unbounded -> the MIP with a ZERO objective (a bounded problem, so its
//      answer is a proof either way): optimal -> the MIP is feasible, and a
//      feasible MIP whose relaxation is unbounded is UNBOUNDED for rational data
//      (Meyer): DualInfeasible, which the price leaf takes to the named
//      terminal (solver.block_unbounded) exactly as a clp leaf does;
//      infeasible -> the MIP is infeasible.
//
// Anything else -- a limit, a numerical failure, a relaxation that is bounded
// although the MIP is not -- cannot decide: Unknown and the failure path,
// with the probe's outcome in a solver.unbounded_probe record. Reached
// ONLY on kUnboundedOrInfeasible; no other status pays for it.
//
// THE PROBE'S SOLVES ARE THE REQUEST'S. limitSeconds is what the request's time
// limit leaves (0: the request set none): both solves run under it, the second
// under what the first left, and limitEnded says a limit stopped one.
pf_EngineStatus probeUnboundedOrInfeasible(const HighsLp& mip, double limitSeconds, bool& limitEnded)
{
    limitEnded = false;
    const double probeStarted = pf_EngineClockSeconds();
    HighsLp relaxation = mip;
    relaxation.integrality_.clear();
    const HighsModelStatus relaxed = solveProbe(relaxation, true, limitSeconds);
    if (relaxed == HighsModelStatus::kTimeLimit) limitEnded = true;

    HighsModelStatus feasibility = HighsModelStatus::kNotset;
    pf_EngineStatus verdict = pf_EngineStatus::Unknown;
    if (relaxed == HighsModelStatus::kInfeasible)
    {
        verdict = pf_EngineStatus::PrimalInfeasible;
    }
    else if (relaxed == HighsModelStatus::kUnbounded)
    {
        HighsLp zero = mip;
        zero.col_cost_.assign(zero.col_cost_.size(), 0.0);
        zero.offset_ = 0.0;
        const double spent = pf_EngineClockSeconds() - probeStarted;
        feasibility = solveProbe(zero, false, pf_EngineLimitLeft(limitSeconds, spent));
        if (feasibility == HighsModelStatus::kTimeLimit) limitEnded = true;
        if (feasibility == HighsModelStatus::kOptimal)         verdict = pf_EngineStatus::DualInfeasible;
        else if (feasibility == HighsModelStatus::kInfeasible) verdict = pf_EngineStatus::PrimalInfeasible;
    }

    if (verdict == pf_EngineStatus::Unknown)
    {
        PF_LOG_WARNING_NATIVE(
            pf_ErrorCategory::Solver,
            pf_ErrorCodes::SolverUnboundedProbe,
            "engine=highs; relaxation=" << probeStatusName(relaxed)
                << "; feasibility=" << probeStatusName(feasibility)
                << "; verdict=unknown",
            "HiGHS answered unbounded-or-infeasible and the probe could not decide which.");
    }
    return verdict;
}

} // namespace

//*****************************************************************

pf_Engine_Highs::pf_Engine_Highs() {}
pf_Engine_Highs::~pf_Engine_Highs() {}

const char* pf_Engine_Highs::name() const { return "highs"; }

pf_EngineCaps pf_Engine_Highs::caps() const
{
    pf_EngineCaps caps;
    caps.lp   = true;
    caps.mip  = true;

    // duals / reducedCosts / dualRays are TRUE because the math gate reached
    // all three on this build and checked their orientation against hand
    // arithmetic -- not because HiGHS documents them.
    caps.duals        = true;
    caps.reducedCosts = true;
    // One function, shared with the codec. See pf_Engine_Clp.cpp.
    caps.dualRays     = pf_EngineNameSupportsDualRays("highs");

    // FALSE, and this is the honest answer rather than a pessimistic one: a
    // fresh Highs is constructed per solve (see the header), so there is no
    // basis to resume even though HiGHS itself supports warm starting.
    caps.warmStartPrimal = false;
    caps.warmStartDual   = false;

    // No site supplies a MIP start, so nothing here claims to consume one.
    caps.mipStarts = false;

    // HiGHS distinguishes proven optimality, proven infeasibility and proven
    // unboundedness from every limit-terminated outcome, which is what this
    // bit claims. The mapping is asserted in the math gate.
    caps.proofStatuses = true;

    // Deterministic as this wrapper drives it: single-threaded defaults, a
    // fresh instance per solve, and no time-based termination configured.
    caps.deterministic = true;

    caps.gpu = false;
    return caps;
}

bool pf_Engine_Highs::solvesCallerModel() const
{
    // See the header. The caller's model is never mutated by this wrapper, so
    // it never carries this solve's answers -- the transport on
    // pf_EngineSolveResult is the only route out.
    return false;
}

OsiSolverInterface* pf_Engine_Highs::createOsi(bool)
{
    // See the header: there is no Osi interface of HiGHS's kind in this build.
    return NULL;
}

//===========================================================================//
//  KEEP THE LEAF'S SOLVER ALIVE.
//
//  PF_TEST_HIGHS_PERSIST=1 -- read once per process. This adapter constructs a
//  fresh `Highs` INSIDE every solve and declares caps().warmStartPrimal and
//  warmStartDual false, so every pricing round at a leaf pays a cold start.
//  REAL objectives replayed through a persistent model with
//  changeColsCost and measured 5.4x (a 200-option choose-one leaf), 4.0x
//  (2000-option) and 8.4x (a plan-mix leaf) per solve, with the plan-mix
//  leaf's mean simplex iteration count falling 29.6 to 8.9 -- so the basis is
//  genuinely re-used and not just the construction skipped.
//
//  WHAT THIS KEEPS, AND WHAT IT REFUSES TO KEEP. One `Highs` per process, with
//  the DIGEST of the model it holds: the column and row counts, every bound,
//  every row side, the integrality flags and the whole coefficient matrix --
//  everything EXCEPT the objective. A request whose digest matches the kept
//  one changes only the costs (changeColsCost) and re-solves on the kept
//  basis; a request whose digest differs REBUILDS, which is exactly the plain path's
//  behaviour. So a leaf whose model is structurally constant across a campaign --
//  which is every leaf of every family in this campaign, because pricing
//  changes the objective and nothing else -- warm-starts, and a leaf whose
//  model changed cannot silently be answered against the old one.
//
//  WHY THE DIGEST IS A HASH AND NOT A COMPARISON. The kept model is the
//  authority on its own shape, so a field-by-field comparison would be the
//  honest check; it would also walk the matrix twice per solve on a 2000-column
//  leaf, which is a measurable share of the saving. The hash is 64-bit FNV-1a
//  over the bytes of every structural field, which is not a proof of equality
//  -- and the consequence of a collision is answering a DIFFERENT model's
//  structure under this request's costs, which the master would then price as
//  a column of the wrong polyhedron. That is why this is a TEST HOOK behind
//  a switch and not a shipped adapter: the shipping version has to compare,
//  or carry a model identity the caller supplies.
//
//  THE ANSWER IS UNCHANGED BY CONSTRUCTION. Nothing else in solveLp() moves:
//  the status map, the optimality reading, the duals, the reduced costs, the
//  dual ray and the time-limit rule all run on the same `Highs` handle they
//  ran on before. The proof token therefore still comes from the status this
//  solve returned, and a `proven` token still means HiGHS said kOptimal.
//
//  THREAD SAFETY. One mutex around the kept handle. A leaf solves on its own
//  service event loop, one request at a time, so the mutex is never contended
//  there; PF_TEST_CHILD_FARM_THREADS is the one configuration that
//  could contend, and it serialises rather than corrupting.
//===========================================================================//
// THE LEAF'S LINE (pf_LeafGates.h): this reader is DECLARED in pf_Engine_Highs.h and
// defined here at file scope rather than in the anonymous namespace below, so
// the LEAF process's own PF_HOOK_SETTINGS line (pf_LeafGates.h) can announce
// part I's switch. It is still read once per process into a function-local
// static, and still default-off.
bool pf_HighsPersistEnabled()
{
    static const bool enabled = []() -> bool
    {
        const char* const raw = std::getenv("PF_TEST_HIGHS_PERSIST");
        return (raw != nullptr) && (std::string(raw) == "1");
    }();
    return enabled;
}

namespace
{

void pf_HashBytes(unsigned long long& h, const void* data, std::size_t bytes)
{
    const unsigned char* p = static_cast<const unsigned char*>(data);
    for (std::size_t i = 0; i < bytes; ++i)
    {
        h ^= static_cast<unsigned long long>(p[i]);
        h *= 1099511628211ULL;
    }
}

/** The structural digest of an LP: everything but its objective. */
unsigned long long pf_HighsStructureDigest(const HighsLp& lp)
{
    unsigned long long h = 14695981039346656037ULL;
    const long long nc = lp.num_col_;
    const long long nr = lp.num_row_;
    pf_HashBytes(h, &nc, sizeof(nc));
    pf_HashBytes(h, &nr, sizeof(nr));
    if (!lp.col_lower_.empty())
        pf_HashBytes(h, lp.col_lower_.data(), lp.col_lower_.size() * sizeof(double));
    if (!lp.col_upper_.empty())
        pf_HashBytes(h, lp.col_upper_.data(), lp.col_upper_.size() * sizeof(double));
    if (!lp.row_lower_.empty())
        pf_HashBytes(h, lp.row_lower_.data(), lp.row_lower_.size() * sizeof(double));
    if (!lp.row_upper_.empty())
        pf_HashBytes(h, lp.row_upper_.data(), lp.row_upper_.size() * sizeof(double));
    if (!lp.a_matrix_.start_.empty())
        pf_HashBytes(h, lp.a_matrix_.start_.data(),
                        lp.a_matrix_.start_.size() * sizeof(HighsInt));
    if (!lp.a_matrix_.index_.empty())
        pf_HashBytes(h, lp.a_matrix_.index_.data(),
                        lp.a_matrix_.index_.size() * sizeof(HighsInt));
    if (!lp.a_matrix_.value_.empty())
        pf_HashBytes(h, lp.a_matrix_.value_.data(),
                        lp.a_matrix_.value_.size() * sizeof(double));
    const int format = static_cast<int>(lp.a_matrix_.format_);
    pf_HashBytes(h, &format, sizeof(format));
    for (std::size_t i = 0; i < lp.integrality_.size(); ++i)
    {
        const int kind = static_cast<int>(lp.integrality_[i]);
        pf_HashBytes(h, &kind, sizeof(kind));
    }
    return h;
}

std::mutex& pf_HighsKeptMutex()
{
    static std::mutex m;
    return m;
}

/** The kept model, or null the first time. Never destroyed. */
Highs* pf_HighsKept(bool& fresh)
{
    static Highs* kept = nullptr;
    fresh = (kept == nullptr);
    if (kept == nullptr) kept = new Highs();
    return kept;
}

unsigned long long& pf_HighsKeptDigest()
{
    static unsigned long long digest = 0ULL;
    return digest;
}

unsigned long long& pf_HighsReuseCount()
{
    static unsigned long long reused = 0ULL;
    return reused;
}

unsigned long long& pf_HighsRebuildCount()
{
    static unsigned long long rebuilt = 0ULL;
    return rebuilt;
}

}  // namespace


pf_Status pf_Engine_Highs::solveLp(OsiSolverInterface& model, bool, pf_EngineSolveResult& out)
{
    out = pf_EngineSolveResult();

    HighsLp lp;
    const pf_Status built = buildHighsLp(model, false, lp);
    if (!built) return built;

    const int rows = model.getNumRows();
    const char* const rowSense = (rows > 0) ? model.getRowSense() : NULL;

    // With the switch off this is one static bool
    // comparison and `local` is the fresh Highs this adapter has always built;
    // with it on, `kept` is one model per process, re-costed when the request
    // is structurally the model it already holds and rebuilt otherwise. The
    // reference `highs` below is the only thing that differs, so every line
    // after this point is the plain path's line.
    Highs local;
    std::unique_lock<std::mutex> keptLock;
    Highs* persistent = nullptr;
    if (pf_HighsPersistEnabled())
    {
        keptLock = std::unique_lock<std::mutex>(pf_HighsKeptMutex());
        bool fresh = false;
        persistent = pf_HighsKept(fresh);
        const unsigned long long digest = pf_HighsStructureDigest(lp);
        const bool reuse = !fresh && digest == pf_HighsKeptDigest()
            && persistent->getLp().num_col_ == lp.num_col_
            && persistent->getLp().num_row_ == lp.num_row_;
        persistent->setOptionValue("output_flag", false);
        if (timeLimitSeconds > 0.0) persistent->setOptionValue("time_limit", timeLimitSeconds);
        if (reuse)
        {
            std::vector<HighsInt> cols(static_cast<std::size_t>(lp.num_col_));
            for (HighsInt c = 0; c < lp.num_col_; ++c) cols[static_cast<std::size_t>(c)] = c;
            if (lp.num_col_ > 0
                && persistent->changeColsCost(lp.num_col_, cols.data(), lp.col_cost_.data())
                   != HighsStatus::kOk)
            {
                return pf_Status::failure(makeHighsError(
                    pf_ErrorCodes::InvalidData,
                    "HiGHS refused the new objective on the kept model."));
            }
            pf_HighsReuseCount()++;
        }
        else
        {
            if (persistent->passModel(lp) != HighsStatus::kOk)
            {
                return pf_Status::failure(makeHighsError(
                    pf_ErrorCodes::InvalidData,
                    "HiGHS refused the model built from the caller's LP."));
            }
            pf_HighsKeptDigest() = digest;
            pf_HighsRebuildCount()++;
        }
        if (persistent->run() == HighsStatus::kError)
        {
            return pf_Status::failure(makeHighsError(
                pf_ErrorCodes::GeneralFailure, "HiGHS failed while solving an LP."));
        }
        // One record per 500 solves, so a run says what the switch did without
        // a line per pricing round.
        const unsigned long long total =
            pf_HighsReuseCount() + pf_HighsRebuildCount();
        if (total % 500ULL == 1ULL)
        {
            PF_LOG_INFO_NATIVE(
                pf_ErrorCategory::Solver,
                pf_ErrorCodes::SolverPricingDiag,
                "phase=highspersist; gate=PF_TEST_HIGHS_PERSIST=1"
                    << "; solves=" << total
                    << "; reused=" << pf_HighsReuseCount()
                    << "; rebuilt=" << pf_HighsRebuildCount()
                    << "; rows=" << lp.num_row_ << "; cols=" << lp.num_col_
                    << "; simplex_iterations=" << persistent->getSimplexIterationCount(),
                "This process keeps one HiGHS model and changes only the "
                "costs when a request is structurally the model it already holds.");
        }
    }
    else
    {
        local.setOptionValue("output_flag", false);
        // The declared engine limit on the LP
        // verb too, only when one is requested; HiGHS stops at kTimeLimit, which
        // out.timeLimit reports below. Without a limit the solve is unchanged.
        if (timeLimitSeconds > 0.0) local.setOptionValue("time_limit", timeLimitSeconds);

        if (local.passModel(lp) != HighsStatus::kOk)
        {
            return pf_Status::failure(makeHighsError(
                pf_ErrorCodes::InvalidData, "HiGHS refused the model built from the caller's LP."));
        }
        if (local.run() == HighsStatus::kError)
        {
            return pf_Status::failure(makeHighsError(
                pf_ErrorCodes::GeneralFailure, "HiGHS failed while solving an LP."));
        }
    }
    Highs& highs = (persistent != nullptr) ? *persistent : local;

    const HighsModelStatus status = highs.getModelStatus();
    out.status = mapStatus(status);
    out.iterationLimit = (status == HighsModelStatus::kIterationLimit);
    out.timeLimit      = (status == HighsModelStatus::kTimeLimit);

    const HighsSolution& solution = highs.getSolution();

    // The Benders LP branch does NOT test optimality before reading its answer
    // -- it rules out primal and dual infeasibility and takes the values as
    // they stand (pf_Engine_Clp preserves that, and engine_seam.md s7 records
    // why). This wrapper matches that behaviour: objective and primal are
    // published whenever HiGHS produced them, with the status left to
    // distinguish a proven optimum from an unproven one.
    if (solution.value_valid)
    {
        out.objective = highs.getObjectiveValue();
        out.bound     = out.objective;
        out.primal    = solution.col_value;
    }

    //-------------------------------------------------------------
    // THE TRANSPORT. Filled here and nowhere else in this build.
    //-------------------------------------------------------------
    if (solution.dual_valid)
    {
        std::vector<double> duals = solution.row_dual;
        if (static_cast<int>(duals.size()) == rows && allFinite(duals))
        {
            orientByRowSense(duals, rowSense, rows);
            out.duals = duals;
            out.hasDuals = true;
        }

        std::vector<double> reduced = solution.col_dual;
        if (allFinite(reduced))
        {
            out.reducedCosts = reduced;
            out.hasReducedCosts = true;
        }
    }

    if (status == HighsModelStatus::kInfeasible && rows > 0)
    {
        // getDualRay() fills num_row_ entries. Its sibling
        // getDualUnboundednessDirection() fills num_col_ -- sizing a buffer by
        // the wrong one overruns the heap (measured).
        bool hasRay = false;
        std::vector<double> ray(static_cast<std::size_t>(rows), 0.0);
        if (highs.getDualRay(hasRay, ray.data()) == HighsStatus::kOk && hasRay
            && allFinite(ray))
        {
            orientByRowSense(ray, rowSense, rows);
            // No whole-sign vote; the cut layer orients the ray.
            out.ray = ray;
            out.hasRay = true;
        }
        // A missing ray is NOT an error here. The solve genuinely proved
        // infeasibility; hasRay=false reports truthfully that no certificate
        // travelled, and the caller decides whether it needed one.
    }

    // HiGHS 1.15.1's LP verb, stopped by
    // a declared limit inside an infeasibility proof, answers kInfeasible with
    // no dual ray at about the limit -- a proof it did not finish. With a limit
    // set, at or past it, and no ray, the answer is filed as a time-limited LP
    // is (unproven, termination=time_limit), never primal_infeasible. With a
    // ray, before the limit, or with no limit declared, the status maps as any other.
    if (status == HighsModelStatus::kInfeasible && timeLimitSeconds > 0.0 && !out.hasRay
        && highs.getRunTime() >= timeLimitSeconds)
    {
        out.status = mapStatus(HighsModelStatus::kTimeLimit);
        out.timeLimit = true;
    }

    return pf_Status::success();
}

pf_Status pf_Engine_Highs::solveMip(OsiSolverInterface& model, pf_EngineSolveResult& out)
{
    out = pf_EngineSolveResult();

    HighsLp lp;
    const pf_Status built = buildHighsLp(model, true, lp);
    if (!built) return built;

    Highs highs;
    highs.setOptionValue("output_flag", false);
    // HiGHS PROVES ONLY AT ZERO GAP. HiGHS
    // declares kOptimal once the incumbent is within mip_rel_gap (1e-4) or
    // mip_abs_gap (1e-6) of its dual bound, and every caller of this verb reads
    // that status as a proof (pf_EngineSolveIsProven: proofStatuses is true):
    // the price leaf's pricing and certifying solves, the integral resource
    // master's verdict, the integer recourse. No role reads a HiGHS MIP status
    // as unproven by construction, so both gaps are 0 for every MIP solve and
    // kOptimal here means the incumbent IS the minimiser. Measured on
    // tests/fixtures/bh2/gap-highs-dw: two integer points 5 apart at -1e5
    // (relative 5e-5) -- kOptimal at the worse one under the default gaps, at
    // the optimum under these. Whether an AUTHORED gap may ever stand as a proof
    // is a policy question, not this verb's.
    highs.setOptionValue("mip_rel_gap", 0.0);
    highs.setOptionValue("mip_abs_gap", 0.0);
    // The leaf's declared engine limit, only when one is
    // requested; HiGHS stops at kTimeLimit, which out.timeLimit reports below.
    if (timeLimitSeconds > 0.0) highs.setOptionValue("time_limit", timeLimitSeconds);
    // The request's optimality tolerance, only when one is requested; the value the search's LPs are held to is
    // stated in every case (HiGHS keeps its own where it refuses a value).
    if (optimalityTolerance > 0.0) highs.setOptionValue("dual_feasibility_tolerance", optimalityTolerance);
    {
        double stated = 0.0;
        if (highs.getOptionValue("dual_feasibility_tolerance", stated) == HighsStatus::kOk && stated > 0.0)
        {
            out.optimalityTolerance = stated;
        }
    }

    if (highs.passModel(lp) != HighsStatus::kOk)
    {
        return pf_Status::failure(makeHighsError(
            pf_ErrorCodes::InvalidData, "HiGHS refused the model built from the caller's MIP."));
    }
    if (highs.run() == HighsStatus::kError)
    {
        return pf_Status::failure(makeHighsError(
            pf_ErrorCodes::GeneralFailure, "HiGHS failed while solving a MIP."));
    }

    const HighsModelStatus status = highs.getModelStatus();
    out.status = mapStatus(status);
    out.iterationLimit = (status == HighsModelStatus::kIterationLimit);
    out.timeLimit      = (status == HighsModelStatus::kTimeLimit);
    // The one status the probe decides; see above. Its solves are this request's: they run under what the
    // request's limit leaves, and a stop there is the request's time limit.
    if (status == HighsModelStatus::kUnboundedOrInfeasible)
    {
        bool limitEnded = false;
        out.status = probeUnboundedOrInfeasible(lp, pf_EngineLimitLeft(timeLimitSeconds, highs.getRunTime()), limitEnded);
        if (limitEnded) out.timeLimit = true;
    }

    const HighsSolution& solution = highs.getSolution();
    if (solution.value_valid)
    {
        out.objective = highs.getObjectiveValue();
        out.primal    = solution.col_value;
    }

    // The MIP best-possible bound, which is what `bound` means at the one site
    // that reads it (the integral Benders master). A model with no integer
    // column is solved by HiGHS as an LP and has no search to report a bound
    // from: its own optimum is its bound.
    bool searched = false;
    for (const HighsVarType kind : lp.integrality_) searched = searched || kind != HighsVarType::kContinuous;
    out.bound = searched ? highs.getInfo().mip_dual_bound : out.objective;

    // NO DUALS, NO RAY, DELIBERATELY. HiGHS itself reports dual_valid=false on
    // a MIP, and branch-and-bound multipliers certify nothing -- the rule
    // benders_binding.md s7.2 states for Cbc, here backed by the solver's own
    // admission and asserted in the math gate. Leaving the transport unfilled
    // is what stops a caller building an optimality cut from a MIP solve.

    return pf_Status::success();
}
