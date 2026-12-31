//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// The resource-directed master loop. See pf_BendersMaster.h for why it lives
// outside DIP, and docs/design/benders_cut_algebra.md for the cut algebra it
// installs but does not compute.

#include "pf_Clock.h"
#include "pf_BendersMaster.h"

#include "pf_BendersCuts.h"
#include "pf_Contract.h"
#include "pf_ResourceRules.h"          // the aggregate row's rule
#include "pf_ExactSum.h"               // the children's totals, summed exactly
#include "pf_ObjectiveFloor.h"          // the children's floors, summed exactly
#include "pf_RowCheck.h"               // a row the snap moved, judged at the snapped point
#include "pf_SolverEngine.h"
#include "pf_SolverFailureDetail.h"   // engine=<name>; termination=<status>

#include <coin/OsiClpSolverInterface.hpp>
#include <coin/CbcModel.hpp>
#include <coin/CoinPackedVector.hpp>
#include <coin/CoinMpsIO.hpp>

#include <algorithm>
#include <iomanip>
#include <atomic>
#include <chrono>
#include <cmath>
#include <limits>
#include <memory>
#include <sstream>

namespace
{

pf_Error makeMasterError(const char* code, std::string message)
{
    pf_Error error;
    error.severity = pf_ErrorSeverity::Error;
    error.category = pf_ErrorCategory::Solver;
    error.code = code ? code : pf_ErrorCodes::GeneralFailure;
    error.message = std::move(message);
    return error;
}

double nowSeconds()
{
    return std::chrono::duration_cast<std::chrono::duration<double> >(
               pf_RawClock::now().time_since_epoch()).count();
}

// The epigraph's floor as the model authored it. Zimpl
// writes `var pf_theta real >= f;` as the column's lower bound and the fixtures'
// `subto theta_floor: pf_theta >= f;` as a ONE-TERM ROW, and either binds, so
// the floor is the higher of the two. Read before any cut is installed: every
// cut row this loop adds is a row too, and none of them is authored.
double authoredThetaFloor(const OsiSolverInterface& solver, int thetaColumn)
{
    const double infinity = solver.getInfinity();
    double floor = solver.getColLower()[thetaColumn];
    if (floor <= -infinity) floor = -std::numeric_limits<double>::infinity();

    const CoinPackedMatrix* const rows = solver.getMatrixByRow();
    if (rows == nullptr) return floor;
    const double* const rowLower = solver.getRowLower();
    const double* const rowUpper = solver.getRowUpper();
    for (int row = 0; row < solver.getNumRows(); ++row)
    {
        const CoinShallowPackedVector vector = rows->getVector(row);
        if (vector.getNumElements() != 1 || vector.getIndices()[0] != thetaColumn) continue;
        const double coefficient = vector.getElements()[0];
        double implied = -std::numeric_limits<double>::infinity();
        if (coefficient > 0.0 && rowLower[row] > -infinity) implied = rowLower[row] / coefficient;
        if (coefficient < 0.0 && rowUpper[row] < infinity)  implied = rowUpper[row] / coefficient;
        if (implied > floor) floor = implied;
    }
    return floor;
}

// Zimpl's spelling of an objective constant: `10 + ...`
// compiles to a column pinned at 1 whose .tbl record is
//     zimpl <tab> v <tab> 5 <tab> __ObjO@5 <tab> "@@ObjOffset"
// (pf_BendersCuts.cpp; pf_BlockPlan_Tests.cpp's const-dw listing).
// "@@" cannot begin an author's identifier, so the name is Zimpl's alone.
const char* const kPfZimplObjectiveOffsetName = "@@ObjOffset";

// A cut the master cannot install -- installCut()'s
// LookupFailed for a column the model does not declare -- ends the loop with
// that failure returned, and the cause rides the outcome -- the one
// place the envelope's serviceErrors reads a loop cause from -- with the child
// and the round beside the column the refusal names, so the envelope names
// it instead of a generic Error.
void pfCarryInstallFailure(const pf_Status& installed, const std::string& childLabel,
                           unsigned long iterCount, pf_BendersOutcome& outcome)
{
    outcome.status = pf_SolveStatus::Error;
    outcome.causeCode = installed.error() ? installed.error()->code
                                          : std::string(pf_ErrorCodes::GeneralFailure);
    std::ostringstream detail;
    detail << (installed.error() ? installed.error()->message : std::string("installCut failed"))
           << "; child='" << childLabel << "'; round=" << iterCount;
    outcome.causeDetail = detail.str();
    outcome.diagnostics.push_back(outcome.causeDetail);
}

// What a master engine's own claim of optimality can be off by, as the bound's error figure takes it, where the engine
// states nothing: the dual feasibility tolerance the master's engines state as their default (Clp's and HiGHS's 1e-7),
// the companion of the primal tolerance a value is taken to its bound by (pf_AllocationAtBound).
const double kEngineOptimalityTolerance = 1.0e-7;

// HOW MUCH TIGHTER THAN THE LOOP THE INTEGER MASTER'S ENGINE SOLVES. The engine's tolerance enters the bound's error
// figure, which the campaign's word adds to its gap; held a thousand times tighter than the loop's tolerance, it weighs
// at most a thousandth of the tolerance the word is judged by.
const double kMasterEngineTighterThanLoop = 1000.0;

bool pf_BendersRaisedThetaFitsMaster(
    const OsiSolverInterface& pf_Solver, int pf_ThetaColumn,
    const std::vector<double>& pf_Point, double pf_Recourse,
    std::string& pf_Reason)
{
    pf_Reason.clear();
    if (!std::isfinite(pf_Recourse))
    {
        pf_Reason = "the recourse cost is not finite";
        return false;
    }
    if (pf_Recourse <= pf_Point[static_cast<std::size_t>(pf_ThetaColumn)]) return true;
    const long double pf_Tolerance = pf_ContractRowTol();
    const double pf_Infinity = pf_Solver.getInfinity();
    const double pf_Upper = pf_Solver.getColUpper()[pf_ThetaColumn];
    if (pf_Upper < pf_Infinity
        && static_cast<long double>(pf_Recourse) > static_cast<long double>(pf_Upper)
            + pf_Tolerance * std::max(1.0L, std::fabs(static_cast<long double>(pf_Recourse))))
    {
        pf_Reason = "the recourse cost exceeds the epigraph column's upper bound";
        return false;
    }

    const CoinPackedMatrix* const pf_Rows = pf_Solver.getMatrixByRow();
    if (pf_Rows == nullptr) return true;
    for (int pf_Row = 0; pf_Row < pf_Solver.getNumRows(); ++pf_Row)
    {
        const CoinShallowPackedVector pf_Vector = pf_Rows->getVector(pf_Row);
        double pf_ThetaCoefficient = 0.0;
        for (int pf_Entry = 0; pf_Entry < pf_Vector.getNumElements(); ++pf_Entry)
        {
            if (pf_Vector.getIndices()[pf_Entry] == pf_ThetaColumn) pf_ThetaCoefficient += pf_Vector.getElements()[pf_Entry];
        }
        const double pf_LowerSide = pf_Solver.getRowLower()[pf_Row];
        const double pf_UpperSide = pf_Solver.getRowUpper()[pf_Row];
        // the side a raised epigraph can pass: the upper one where its coefficient is positive, the lower where negative
        const bool pf_JudgeUpper = pf_ThetaCoefficient > 0.0 && pf_UpperSide < pf_Infinity;
        const bool pf_JudgeLower = pf_ThetaCoefficient < 0.0 && pf_LowerSide > -pf_Infinity;
        if (!pf_JudgeUpper && !pf_JudgeLower) continue;
        // judged as every point check judges a row (pf_RowCheck.h): the enclosure of the activity decides where it can,
        // the exact activity where it cannot; a sum in a wider type is still a rounded sum
        const auto pf_Terms = [&](const auto& pf_Add)
        {
            for (int pf_Entry = 0; pf_Entry < pf_Vector.getNumElements(); ++pf_Entry)
            {
                const int pf_Column = pf_Vector.getIndices()[pf_Entry];
                pf_Add(pf_Vector.getElements()[pf_Entry],
                       pf_Column == pf_ThetaColumn ? pf_Recourse : pf_Point[static_cast<std::size_t>(pf_Column)]);
            }
        };
        const double pf_RowTolerance = pf_ContractRowTol();
        const pf_RowJudgement pf_Judged = pf_JudgeRow(
            pf_Terms, pf_JudgeLower, pf_LowerSide, pf_RowTolerance * std::max(1.0, std::fabs(pf_LowerSide)),
            pf_JudgeUpper, pf_UpperSide, pf_RowTolerance * std::max(1.0, std::fabs(pf_UpperSide)));
        if (pf_Judged.violated)
        {
            pf_Reason = "the recourse cost violates master row '" + pf_Solver.getRowName(pf_Row) + "'";
            return false;
        }
    }
    return true;
}

/**
 * THE PLAN, JUDGED ON EVERY MASTER ROW. The engine's tolerance decides which values are taken to their columns' bounds
 * (takeSolutionToBounds); the contract decides what is published. The point published -- the master's values at its
 * columns' bounds where they were taken there, the epigraph at the greater of its own value and the children's cost --
 * is judged on every master row that has a side, as every point check judges a row (pf_RowCheck.h), at the contract's
 * row tolerance x max(1, |side|) and with no allowance from the engine's own tolerance. false, the row named, where the
 * point is beyond a side.
 */
bool pf_BendersPlanFitsMaster(
    const OsiSolverInterface& pf_Solver, int pf_ThetaColumn,
    const std::vector<double>& pf_Point, double pf_Recourse,
    std::string& pf_Reason)
{
    pf_Reason.clear();
    const CoinPackedMatrix* const pf_Rows = pf_Solver.getMatrixByRow();
    if (pf_Rows == nullptr) return true;
    const double pf_Infinity = pf_Solver.getInfinity();
    const double pf_Tolerance = pf_ContractRowTol();
    const double pf_Theta = std::max(pf_Point[static_cast<std::size_t>(pf_ThetaColumn)], pf_Recourse);
    for (int pf_Row = 0; pf_Row < pf_Solver.getNumRows(); ++pf_Row)
    {
        const CoinShallowPackedVector pf_Vector = pf_Rows->getVector(pf_Row);
        const double pf_LowerSide = pf_Solver.getRowLower()[pf_Row];
        const double pf_UpperSide = pf_Solver.getRowUpper()[pf_Row];
        const bool pf_HasLower = pf_LowerSide > -pf_Infinity, pf_HasUpper = pf_UpperSide < pf_Infinity;
        if (!pf_HasLower && !pf_HasUpper) continue;
        const auto pf_Terms = [&](const auto& pf_Add)
        {
            for (int pf_Entry = 0; pf_Entry < pf_Vector.getNumElements(); ++pf_Entry)
            {
                const int pf_Column = pf_Vector.getIndices()[pf_Entry];
                pf_Add(pf_Vector.getElements()[pf_Entry],
                       pf_Column == pf_ThetaColumn ? pf_Theta : pf_Point[static_cast<std::size_t>(pf_Column)]);
            }
        };
        const pf_RowJudgement pf_Judged = pf_JudgeRow(
            pf_Terms, pf_HasLower, pf_LowerSide, pf_Tolerance * std::max(1.0, std::fabs(pf_LowerSide)),
            pf_HasUpper, pf_UpperSide, pf_Tolerance * std::max(1.0, std::fabs(pf_UpperSide)));
        if (pf_Judged.violated)
        {
            pf_Reason = "the plan violates master row '" + pf_Solver.getRowName(pf_Row) + "'";
            return false;
        }
    }
    return true;
}

// Whether a child's answer says, in one of its own diagnostics, what begins with `prefix`.
bool pfPayloadSays(const pf_CutPayload& payload, const std::string& prefix)
{
    for (std::size_t n = 0U; n < payload.diagnostics.size(); ++n)
    {
        if (payload.diagnostics[n].compare(0, prefix.size(), prefix) == 0) return true;
    }
    return false;
}

} // namespace

// Not `masterObjective - theta`, which recovers c'y only when theta's
// objective coefficient is exactly 1.0: at c_theta = 2 that closes on a
// NEGATIVE gap and reports Optimal at the wrong objective
// (pf_BendersMaster_Tests: 44 against an enumerated 77). Every Benders
// document in the tree declares c_theta = 1.0 at
// a root, where the two forms agree exactly; a mid's epigraph costs 0 after
// injectObjective(), where the subtraction is 0 * theta.
double pf_BendersIncumbent(double masterObjective, double theta, double cTheta)
{
    return masterObjective - cTheta * theta;
}

double pf_BendersCertifiedCost(double lowerBound, double incumbentObjective)
{
    if (!std::isfinite(incumbentObjective)) return lowerBound;
    return std::max(lowerBound, incumbentObjective);
}

bool pf_BendersCauseServiceError(
    const pf_BendersOutcome& outcome,
    std::uint64_t            originServiceId,
    const std::string&       scope,
    pf_ResultsServiceError&  error)
{
    if (outcome.causeCode.empty()) return false;
    error = pf_ResultsServiceError();
    error.originServiceId = originServiceId;
    error.category = "solver";
    error.code = outcome.causeCode;
    error.scope = scope;
    error.iterCount = static_cast<std::uint32_t>(outcome.iterations < 0 ? 0 : outcome.iterations);
    error.detail = outcome.causeDetail;
    return true;
}

bool pf_ProjectMidAllocation(
    const pf_BendersOutcome&               outcome,
    const std::set<std::string>&           interfaceNames,
    std::vector<pf_ResultsVariable>&       column)
{
    column.clear();
    if (outcome.status != pf_SolveStatus::Optimal &&
        outcome.status != pf_SolveStatus::Feasible &&
        outcome.status != pf_SolveStatus::IterationLimit)
    {
        return false;
    }
    // D10: no feasible incumbent, no column -- at every status.
    if (outcome.primalValues.empty()) return false;

    std::map<std::string, double> valueByName;
    for (std::size_t index = 0U; index < outcome.primalValues.size(); ++index)
    {
        valueByName[outcome.primalValues[index].name] = outcome.primalValues[index].value;
    }
    for (std::set<std::string>::const_iterator name = interfaceNames.begin();
         name != interfaceNames.end();
         ++name)
    {
        pf_ResultsVariable entry;
        entry.name = *name;
        entry.value = 0.0;
        const std::map<std::string, double>::const_iterator found = valueByName.find(*name);
        if (found != valueByName.end()) entry.value = found->second;
        column.push_back(entry);
    }
    return true;
}

pf_BendersMaster::pf_BendersMaster()
{
}

pf_BendersMaster::~pf_BendersMaster()
{
    delete m_Solver;
    m_Solver = nullptr;
}

void pf_BendersMaster::setRoundBase(unsigned long roundBase)
{
    // See pf_BendersMaster.h: this is the price path's module-scoped counter
    // (pf_DecompApp.cpp, buildReducedCostsForBlock(), advancing
    // pf_Rmp_Module::m_IterCount) applied to the resource path, so a fresh
    // master per campaign does not restart the number every leaf's stale
    // watermark is comparing against.
    m_RoundBase = roundBase;
}

void pf_BendersMaster::requestStop()
{
    m_StopRequested = true;
}

const std::map<std::string, int>& pf_BendersMaster::nameToColumn() const
{
    return m_NameToColumn;
}

pf_Status pf_BendersMaster::setup(const pf_BendersConfig& config)
{
    m_Config = config;
    m_StopRequested = false;

    // THE CERTIFICATE'S STATE IS PART OF THE MODEL, so it is discarded with
    // it. A master re-set-up onto a different model must not be able to
    // certify from the previous one's campaign.
    m_ParentAllocation = pf_AllocationPayload();
    m_ParentBounds.clear();
    m_ParentAllocationFixed = false;
    m_LastStatus = pf_SolveStatus::Unknown;
    m_LastMasterObjective = 0.0;
    m_LastIncumbentObjective = 0.0;

    delete m_Solver;
    m_Solver = nullptr;

    // THE MASTER IS ALWAYS HELD IN Clp, AND Cbc RUNS OVER IT PER ROUND.
    //
    // Not the obvious arrangement, and it is here because the obvious one is
    // broken. OsiCbcSolverInterface caches a CbcModel built when it first
    // solves, and rows added afterwards do not reach that cache: with the two
    // feasibility cuts of round 1 installed, it reported a manifestly feasible
    // master INFEASIBLE (measured, not inferred -- y1 = z1 = 1 satisfies both
    // rows by inspection). A Benders master grows by rows on every round, so
    // that is not a corner case here, it is the main path.
    //
    // Holding the master in OsiClpSolverInterface -- which handles addRow
    // correctly -- and constructing a FRESH CbcModel over it each round when
    // the master is integral costs one tree per round and is what makes the
    // loop's answer trustworthy. The same arrangement serves a pure-LP master
    // by simply not building the tree.
    // --- pf_engine seam begin ---
    // The container is ALWAYS clp, for the reason stated immediately above;
    // m_Config.engine decides whether a Cbc tree runs OVER it, not what holds
    // it. That predicate is unchanged, so the same documents take the same
    // branch they took before the seam.
    const std::unique_ptr<pf_SolverEngineBackend> container =
        pf_SolverEngineRegistry::create("clp");
    if (!container)
    {
        return pf_Status::failure(makeMasterError(
            pf_ErrorCodes::LookupFailed,
            "The 'clp' solver engine is not registered."));
    }
    m_Solver = container->createOsi(true);
    m_MasterIsIntegral = (m_Config.engine != "clp");
    // --- pf_engine seam end ---

    // NAME DISCIPLINE. Osi defaults to discipline 0, under which getColName()
    // synthesizes "C0000"-style placeholders and the model's real column names
    // are never read back from the MPS. Every cut this loop installs is
    // resolved BY NAME, so without this the epigraph column could not be found
    // and no coefficient could be placed. Discipline 1 ("lazy") keeps the
    // names the file carried.
    //
    // It is applied by the `true` argument to createOsi() above. The rule moved
    // into pf_Engine_Clp WITH its reason attached, because the resource child
    // deliberately does NOT set it and a wrapper that always did would have
    // changed that site instead of wrapping it.

    if (m_Config.masterMpsPath.empty())
    {
        return pf_Status::failure(makeMasterError(
            pf_ErrorCodes::InvalidData, "The resource master has no compiled model to load."));
    }

    // READ THROUGH CoinMpsIO RATHER THAN OsiSolverInterface::readMps().
    //
    // Not a style choice. Osi's readMps() forwards to the concrete
    // implementation, and OsiCbcSolverInterface does not carry the column
    // names through -- getColName() comes back with synthesized "C0000"
    // placeholders whatever the name discipline is set to, which is checked
    // here rather than assumed. Every cut this loop installs is resolved BY
    // NAME, so losing them is not a cosmetic problem: the epigraph column
    // could not be found and no coefficient could be placed.
    //
    // CoinMpsIO always exposes the file's own names, so the map below is built
    // from the FILE and then stamped onto whichever solver the engine chose.
    CoinMpsIO mps;
    mps.messageHandler()->setLogLevel(0);
    const int readError = mps.readMps(m_Config.masterMpsPath.c_str(), "");
    if (readError != 0)
    {
        return pf_Status::failure(makeMasterError(
            pf_ErrorCodes::ParseFailed,
            "The resource master model could not be read from '" + m_Config.masterMpsPath + "'."));
    }

    // --- pf_engine seam begin ---
    const pf_Status loaded = container->loadFromMps(*m_Solver, mps);
    if (!loaded) return loaded;
    // --- pf_engine seam end ---

    // Integrality as the file declared it. A master whose binary corridor
    // variables came back continuous would hand its children fractional
    // allocations, and a cut derived at a fractional point is valid for a
    // point the master can never actually choose.
    for (int column = 0; column < mps.getNumCols(); ++column)
    {
        if (mps.isInteger(column)) m_Solver->setInteger(column);
    }

    // Name -> column, from the model's own column names. Built from the MODEL
    // rather than from the definition document, so a cut can only ever name a
    // column that actually exists.
    m_NameToColumn.clear();
    const int columns = m_Solver->getNumCols();
    for (int column = 0; column < columns; ++column)
    {
        const char* const name = mps.columnName(column);
        const std::string spelling = (name != NULL) ? name : "";
        if (!spelling.empty())
        {
            m_NameToColumn[spelling] = column;
            m_Solver->setColName(column, spelling);
        }
    }
    // The rows' names, from the file too: a row a check refuses is named as its author wrote it.
    for (int row = 0; row < mps.getNumRows() && row < m_Solver->getNumRows(); ++row)
    {
        const char* const name = mps.rowName(row);
        if (name != NULL && name[0] != '\0') m_Solver->setRowName(row, name);
    }

    // The .tbl aliases, registered ALONGSIDE the MPS spellings and never over
    // them. Zimpl abbreviates a long name in the MPS it writes and records the
    // pairing in the .tbl; a coupling authored under the long name would
    // otherwise resolve to no column. An alias that would shadow a real MPS
    // column is skipped rather than applied, because the file's own name is the
    // one the matrix is actually indexed by.
    for (std::map<std::string, std::string>::const_iterator alias =
             m_Config.tblNameToMpsName.begin();
         alias != m_Config.tblNameToMpsName.end(); ++alias)
    {
        if (m_NameToColumn.find(alias->first) != m_NameToColumn.end()) continue;
        const std::map<std::string, int>::const_iterator target =
            m_NameToColumn.find(alias->second);
        if (target == m_NameToColumn.end()) continue;
        m_NameToColumn[alias->first] = target->second;
    }

    std::map<std::string, int>::const_iterator theta =
        m_NameToColumn.find(pf_BendersThetaName());
    if (theta == m_NameToColumn.end() && !m_Config.epigraphName.empty())
    {
        // The side_declaration route. Reached only when the model itself does
        // not declare pf_theta, so a model that declares it can never have its
        // epigraph silently redirected by a document.
        theta = m_NameToColumn.find(m_Config.epigraphName);
    }
    if (theta == m_NameToColumn.end())
    {
        // Refused rather than synthesized. A master with no epigraph column
        // has nothing for an optimality cut to bound, so the loop would report
        // a lower bound that ignores every recourse cost -- confidently, and
        // wrongly. See pf_BendersMaster.h.
        return pf_Status::failure(makeMasterError(
            pf_ErrorCodes::InvalidData,
            "The resource master model declares no epigraph variable '"
                + std::string(pf_BendersThetaName())
                + "'. Declare it in the master model, or bind it through a "
                  "side_declaration coupling entry."));
    }
    m_ThetaColumn = theta->second;

    // pf_theta ALWAYS resolves, whichever route found the column.
    //
    // pf_BendersCuts spells the epigraph coefficient "pf_theta" by
    // construction, and it must: the child derives the cut and has no way to
    // know what the master's document called that column. When the
    // side_declaration route bound a differently named column, registering the
    // canonical spelling here is what keeps installCut() a pure name lookup
    // instead of a lookup with an epigraph special case -- and a special case
    // is exactly where a term gets silently dropped.
    m_NameToColumn[pf_BendersThetaName()] = m_ThetaColumn;

    // Captured BEFORE any injection can overwrite it. Once
    // injectObjective() has run, every coefficient is the parent's price or
    // zero, and the model's own declaration is unrecoverable -- so the one
    // moment it can be read is here.
    m_ThetaObjectiveAsAuthored = m_Solver->getObjCoefficients()[m_ThetaColumn];

    // Named by the negative-gap terminal, read while the model is
    // still the one the author wrote.
    m_ThetaFloorAsAuthored = authoredThetaFloor(*m_Solver, m_ThetaColumn);
    m_FloorExcessAccepted = 0.0;

    // This master's own floor, as a resource parent's child.
    m_RecourseFloorAsAuthored = pf_ModelObjectiveFloor(
        *m_Solver, m_NameToColumn, m_RecourseFloorUnboundedColumn);

    return pf_Status::success();
}

double pf_BendersMaster::thetaObjectiveAsAuthored() const
{
    return m_ThetaObjectiveAsAuthored;
}

pf_Status pf_BendersMaster::injectObjective(
    const std::vector<std::pair<std::string, double> >& costsByName,
    std::vector<std::string>& matchedNames)
{
    matchedNames.clear();

    if (m_Solver == NULL)
    {
        return pf_Status::failure(makeMasterError(
            pf_ErrorCodes::InvalidState,
            "An objective was injected into a resource master that has not been set up."));
    }

    // ZERO EVERY COLUMN FIRST, then place the parent's prices. Doing it in this
    // order is what makes "zero elsewhere" a property of the code rather than
    // an assumption about which columns the parent happened to name: a column
    // the parent stopped pricing this round falls back to zero automatically
    // instead of keeping last round's price.
    const int columns = m_Solver->getNumCols();
    for (int column = 0; column < columns; ++column)
    {
        m_Solver->setObjCoeff(column, 0.0);
    }

    std::vector<std::string> unmatched;
    for (std::size_t index = 0U; index < costsByName.size(); ++index)
    {
        const std::string& name = costsByName[index].first;

        std::map<std::string, int>::const_iterator found = m_NameToColumn.find(name);
        if (found == m_NameToColumn.end())
        {
            unmatched.push_back(name);
            continue;
        }

        // The epigraph is never priced. A parent cannot know that this child
        // decomposes further, let alone that it carries an epigraph column, so
        // a price landing on pf_theta could only come from a name collision --
        // and honouring it would put the mid's recourse into the parent's
        // column at a coefficient nobody chose.
        if (found->second == m_ThetaColumn)
        {
            unmatched.push_back(name);
            continue;
        }

        m_Solver->setObjCoeff(found->second, costsByName[index].second);
        matchedNames.push_back(name);
    }

    if (!unmatched.empty())
    {
        std::string detail;
        for (std::size_t index = 0U; index < unmatched.size(); ++index)
        {
            if (index != 0U) detail += ", ";
            detail += unmatched[index];
        }
        return pf_Status::failure(makeMasterError(
            pf_ErrorCodes::InvalidData,
            "A parent priced interface variable(s) the resource master does not carry "
            "as linking columns: " + detail +
            ". The parent and this mid disagree about the interface, so no column "
            "could be priced for the question the parent actually asked."));
    }

    // AN EMPTY REQUEST AND AN UNMATCHED ONE ARE NOT THE SAME
    // THING, and only the second is a fault.
    //
    // A NON-EMPTY vector that names no column this master carries really is
    // an interface disagreement, and answering it would price a different
    // question; that alone is refused here.
    //
    // A request where the parent priced NOTHING -- an empty
    // vector, so nothing to match -- is, under column provenance, the normal
    // Phase-I request at every level, and its meaning is "every reduced cost
    // on your columns is zero, so return any point of your feasible set". An
    // identically-zero objective is the
    // CORRECT objective for that question, not a symptom; every coefficient
    // has already been zeroed above, which is what the request asked for. A
    // leaf answers it and a resource mid must too.
    if (matchedNames.empty() && !costsByName.empty())
    {
        return pf_Status::failure(makeMasterError(
            pf_ErrorCodes::InvalidData,
            "A parent's reduced costs matched no linking column of the resource master, "
            "so the injected objective would be identically zero and the column returned "
            "would be an arbitrary feasible allocation rather than a priced one."));
    }

    return pf_Status::success();
}

//*****************************************************************
//*  THE CHILD-MASTER-SIDE CERTIFICATE                            *
//*****************************************************************
//
// See pf_BendersMaster.h for what this object is and why the integer case
// must fail closed. Everything below is the LEAF's recipe -- the one
// pf_SubprobService_Solver_Manager runs over a recourse LP -- executed over
// this master's own container. Not one line of pf_BendersCuts changes for it,
// and that is the claim being made: a converged continuous Benders master is,
// to its parent, exactly a subproblem whose value function happens to have
// been computed by another Benders loop.

int pf_BendersMaster::integerColumnCount() const
{
    if (m_Solver == nullptr) return 0;

    int count = 0;
    const int columns = m_Solver->getNumCols();
    for (int column = 0; column < columns; ++column)
    {
        if (m_Solver->isInteger(column)) ++count;
    }
    return count;
}

bool pf_BendersMaster::canCertify(std::string& whyNot) const
{
    whyNot.clear();

    if (m_Solver == nullptr)
    {
        whyNot = "A resource master that has not been set up cannot certify.";
        return false;
    }

    // CONTINUITY IS READ OFF THE COMPILED MODEL RATHER THAN OFF THE ENGINE.
    //
    // "Not provably continuous" is refused, so the test is on the flags the
    // MPS carried and that setup() stamped onto the container. Every column,
    // not only the linking ones: an integer column anywhere makes z(y) a MIP
    // value function, and the duals of its relaxation underestimate it
    // strictly rather than support it.
    const int integers = integerColumnCount();
    if (integers > 0)
    {
        std::ostringstream why;
        why << "The child master's compiled model declares " << integers
            << " integer column(s), so its multipliers certify a relaxation and "
               "not the model. A cut built from them can cut off the true optimum, "
               "and the recourse-cost identity would not catch it.";
        whyNot = why.str();
        return false;
    }

    // The container is Clp whatever the binding says, but only the `clp`
    // binding SOLVES it in place (m_MasterIsIntegral is (engine != "clp"), and
    // every other engine runs a fresh instance over a copy per round and
    // leaves nothing on the container). So a non-clp binding has no duals to
    // read, and reading the container anyway would return whatever the last
    // in-place solve left -- a stale answer, which is worse than none.
    if (m_MasterIsIntegral)
    {
        whyNot = "The child master binds engine '" + m_Config.engine
               + "', which solves a copy rather than the container, so the "
                 "converged master leaves no duals to certify from. Only 'clp' "
                 "certifies.";
        return false;
    }

    return true;
}

pf_Status pf_BendersMaster::fixParentAllocation(const pf_AllocationPayload& allocation)
{
    if (m_Solver == nullptr)
    {
        return pf_Status::failure(makeMasterError(
            pf_ErrorCodes::InvalidState,
            "A parent allocation was fixed on a resource master that has not been set up."));
    }
    if (m_ParentAllocationFixed)
    {
        return pf_Status::failure(makeMasterError(
            pf_ErrorCodes::InvalidState,
            "A parent allocation is already fixed on this resource master; restore it first."));
    }

    std::vector<pf_SavedColumnBound> saved;
    const pf_Status fixed =
        pf_FixVariablesByAllocation(*m_Solver, allocation, m_NameToColumn, saved);
    if (!fixed) return fixed;

    m_ParentBounds = saved;
    m_ParentAllocation = allocation;
    m_ParentAllocationFixed = true;
    return pf_Status::success();
}

pf_Status pf_BendersMaster::restoreParentAllocation()
{
    if (!m_ParentAllocationFixed) return pf_Status::success();

    const pf_Status restored = pf_RestoreColumnBounds(*m_Solver, m_ParentBounds);
    m_ParentBounds.clear();
    m_ParentAllocationFixed = false;
    return restored;
}

pf_Status pf_BendersMaster::certify(
    const std::vector<std::string>& parentLinkingNames,
    pf_CutPayload&                  payload,
    bool&                           feasible,
    double&                         quality)
{
    payload = pf_CutPayload();
    feasible = false;
    quality = 0.0;

    // THE GUARD RUNS FIRST, and it returns a FAILURE rather than an empty
    // cut. An empty payload would reach the parent as "this child had nothing
    // to add this round", which is a legitimate and terminating answer; a
    // refusal must be loud, because the shape it refuses is one that otherwise
    // produces a confident wrong optimum.
    std::string whyNot;
    if (!canCertify(whyNot))
    {
        return pf_Status::failure(makeMasterError(
            pf_ErrorCodes::UnsupportedOperation, whyNot));
    }

    if (!m_ParentAllocationFixed)
    {
        return pf_Status::failure(makeMasterError(
            pf_ErrorCodes::InvalidState,
            "A resource master was asked to certify without a parent allocation fixed, "
            "so there is no y-hat the certificate would be about."));
    }

    // ONLY Optimal AND Infeasible CERTIFY. An iteration limit, a time limit, a
    // halt or the stall exit each leave a master objective that is a BOUND on
    // z(y-hat) and not its value; a cut asserting theta >= that bound at the
    // parent would be an underestimator of nothing the parent can rely on.
    if (m_LastStatus != pf_SolveStatus::Optimal
        && m_LastStatus != pf_SolveStatus::Infeasible)
    {
        return pf_Status::failure(makeMasterError(
            pf_ErrorCodes::InvalidState,
            std::string("A resource master whose campaign ended '")
                + pf_SolveStatusToString(m_LastStatus)
                + "' has not proved its own value at the allocation and certifies nothing."));
    }

    if (parentLinkingNames.empty())
    {
        return pf_Status::failure(makeMasterError(
            pf_ErrorCodes::InvalidArgument,
            "A certificate was requested over no linking columns."));
    }

    // BUILT HERE, OVER THE GROWN ROW SET. Every cut this master installed for
    // its own children is a row of the LP whose duals are about to be read.
    pf_LinkingSystem system;
    std::vector<char> rowSense;
    const pf_Status built = pf_BuildLinkingSystem(
        *m_Solver, parentLinkingNames, m_NameToColumn, system, rowSense);
    if (!built) return built;
    // A free column of this master's takes, in the optimality certificate, the bounds its rows imply over the parent's
    // linking columns' DECLARED bounds: the ones saved when the allocation is applied, never the applied values, so the
    // bounds hold at every allocation the parent may send.
    {
        const double* const lowerNow = m_Solver->getColLower();
        const double* const upperNow = m_Solver->getColUpper();
        const double solverInfinity = m_Solver->getInfinity();
        std::vector<double> linkingLower, linkingUpper;
        for (std::size_t n = 0U; n < parentLinkingNames.size(); ++n)
        {
            const std::map<std::string, int>::const_iterator column = m_NameToColumn.find(parentLinkingNames[n]);
            double lower = -solverInfinity, upper = solverInfinity;
            if (column != m_NameToColumn.end() && lowerNow != NULL && upperNow != NULL)
            {
                lower = lowerNow[column->second];
                upper = upperNow[column->second];
                for (std::size_t s = 0U; s < m_ParentBounds.size(); ++s)
                {
                    if (m_ParentBounds[s].column != column->second) continue;
                    lower = m_ParentBounds[s].lower;
                    upper = m_ParentBounds[s].upper;
                }
            }
            linkingLower.push_back((lower <= -solverInfinity) ? -std::numeric_limits<double>::infinity() : lower);
            linkingUpper.push_back((upper >= solverInfinity) ? std::numeric_limits<double>::infinity() : upper);
        }
        // the declared bounds are also the domain every cut's stored row is made valid over
        system.linkingLower = linkingLower;
        system.linkingUpper = linkingUpper;
        (void)pf_ImplyRecourseBounds(system, rowSense, linkingLower, linkingUpper);
    }

    if (m_LastStatus == pf_SolveStatus::Infeasible)
    {
        // THE FEASIBILITY CERTIFICATE. The cut-augmented master excluded every
        // allocation of its own, at this y-hat -- which is the statement "no
        // choice of mine serves your allocation", and it is relayed upward as
        // the same >= row a leaf relays.
        std::vector<double> ray;
        const pf_Status got = pf_FarkasRayFromSolver(*m_Solver, rowSense, ray);
        if (!got) return got;

        // Oriented by what it certifies at the parent's
        // allocation, exactly as a leaf's is; constructed from this
        // master's own rows where the engine's ray certifies nothing.
        pf_Cut cut;
        pf_RayOrientation orientation;
        const pf_Status made = pf_MakeCertifiedFeasibilityCut(
            *m_Solver, system, ray, rowSense, m_ParentAllocation, cut, orientation,
            (m_Config.timeLimitSeconds > 0.0) ? m_Config.timeLimitSeconds : 0.0);
        if (!made) return made;

        payload.kind = pf_CutKind::Feasibility;
        payload.cut = cut;
        pf_StampCertificate(payload, orientation);
        pf_StampRecourseFloor(payload, m_RecourseFloorAsAuthored, m_RecourseFloorUnboundedColumn);
        feasible = false;
        quality = pf_CutViolationAt(cut, m_ParentAllocation);
        return pf_Status::success();
    }

    // THE OPTIMALITY CERTIFICATE. recourseCost is the CONVERGED MASTER'S OWN
    // objective -- this master's native cost plus its epigraph, which at
    // convergence IS its children's recourse -- so it is z(y-hat) entire, and
    // it is taken from the solver rather than recomputed for the same reason
    // the leaf's is: a recomputation would substitute a model for the one that
    // is actually solved.
    std::vector<double> duals;
    const pf_Status got = pf_RowDualsFromSolver(*m_Solver, rowSense, duals);
    if (!got) return got;

    const pf_Status made =
        pf_MakeOptimalityCut(system, duals, rowSense, m_LastMasterObjective, payload);
    if (!made) return made;

    // THE IDENTITY, CHECKED HERE AS THE LEAF CHECKS IT -- and it is NOT the
    // integer guard. It says the duals and the reported objective agree about
    // the LP that is solved; canCertify() is what says that LP is the right
    // problem. Both are needed and neither substitutes for the other.
    std::vector<double> allocationValues(system.linkingCount(), 0.0);
    for (std::size_t n = 0U; n < system.linkingNames.size(); ++n)
    {
        for (std::size_t v = 0U; v < m_ParentAllocation.values.size(); ++v)
        {
            if (m_ParentAllocation.values[v].name == system.linkingNames[n])
            {
                allocationValues[n] = m_ParentAllocation.values[v].value;
                break;
            }
        }
    }
    if (!pf_CheckOptimalityCutIdentity(payload, system, allocationValues, 1.0e-6))
    {
        return pf_Status::failure(makeMasterError(
            pf_ErrorCodes::InvalidData,
            "The child master's row duals and its converged objective disagree: the "
            "optimality cut evaluated at the allocation does not reproduce the master's "
            "own value, so the cut would move the parent's bound to a value nothing "
            "supports."));
    }

    pf_StampRecourseFloor(payload, m_RecourseFloorAsAuthored, m_RecourseFloorUnboundedColumn);
    feasible = true;
    // TWO COSTS GO UPWARD, AND THEY ARE NOT ONE NUMBER. The row's cost (payload.recourseCost) is this master's
    // lower bound: the value the row takes at the allocation, which the parent's loop holds its epigraph
    // against. The cost beside the reply is what the parent adds into its own incumbent, and an incumbent is
    // made of costs some point attains: this master's incumbent's. At convergence the two differ by this
    // master's own gap, which is its epigraph's weight times at most the convergence tolerance.
    quality = pf_BendersCertifiedCost(m_LastMasterObjective, m_LastIncumbentObjective);
    return pf_Status::success();
}

pf_Status pf_BendersMaster::solveMaster(
    double& objectiveValue, MasterVerdict& verdict, std::string& verdictCause)
{
    objectiveValue = 0.0;
    verdict = MasterVerdict::Error;
    verdictCause.clear();

    if (m_Solver == nullptr)
    {
        return pf_Status::failure(makeMasterError(
            pf_ErrorCodes::InvalidState, "The resource master was not set up."));
    }

    m_Solution.clear();
    m_SolveBound = 0.0;
    m_SolveBoundFormed = false;
    m_SolveBoundIsDual = !m_MasterIsIntegral;
    m_SolveBoundNote.clear();
    m_EngineOptimalityTolerance = kEngineOptimalityTolerance;

    if (m_MasterIsIntegral)
    {
        // A FRESH tree per round. See setup(): rows added to a cached
        // CbcModel are not seen by it, and a Benders master grows by rows
        // every round. Building the model over the Clp interface each time is
        // what keeps the answer correct; the LP itself is still warm inside
        // Clp.
        //
        // The allocation must be an INTEGRAL point where the model says
        // integral: a cut derived at a fractional allocation is valid for a
        // point the master can never actually choose, so it would constrain
        // the search without ever being tight.
        // --- pf_engine seam begin ---
        // cbc holds no model, so the fresh tree is unavoidable rather than
        // remembered: pf_Engine_Cbc::solveMip() constructs one per call and has
        // nowhere to cache it. The dynamic_cast that guards the Clp identity
        // moved into the wrapper with the rest of the block.
        //
        // THE GENERALIZED FRESH-INSTANCE RULE.
        //
        // The engine is a SELECTION, and cbc's rule is generalized rather than
        // relaxed: WHATEVER
        // engine the binding names, a FRESH INSTANCE is constructed here on
        // every round and discarded at the end of it. Nothing survives a round
        // boundary, so no engine can carry a stale tree or basis across the
        // added rows -- which is the property that made the cbc arrangement
        // correct, stated as a rule instead of as a consequence of one
        // wrapper's shape.
        //
        // THE CONTAINER STAYS Clp (the standing correctness rule; see setup()).
        // m_Solver is the Clp interface and it is the only thing that
        // accumulates cuts. The selected engine never owns it and never
        // replaces it: a non-Osi engine such as highs performs this round's
        // integral solve by READING the container -- pf_Engine_Highs builds a
        // HighsLp from it, solves the HiGHS copy, and leaves m_Solver untouched
        // -- the arrangement the HiGHS adapter is proved in. Correctness
        // over speed: highs cannot warm start and caps() says so in advance,
        // and oracle equality on the pfe004h lane is the gate that matters.
        const std::string masterEngineName = m_Config.engine;
        const std::unique_ptr<pf_SolverEngineBackend> engine =
            m_Config.engineFactory ? m_Config.engineFactory(masterEngineName)
                                   : pf_SolverEngineRegistry::create(masterEngineName);
        if (!engine)
        {
            // ENGINE CONSTRUCTION FAILURE, mapped onto the EXISTING path: a
            // failed master solve returns a failure pf_Status from
            // solveMaster(), the campaign abandons, and the machine reaches
            // st_NONE by the abort semantics. No new
            // machine row -- the CSV stays frozen at 76.
            return pf_Status::failure(makeMasterError(
                pf_ErrorCodes::LookupFailed,
                "The '" + masterEngineName + "' solver engine is not registered."));
        }

        const double startedAt = nowSeconds();
        pf_EngineSolveResult result;
        engine->optimalityTolerance = m_Config.convergenceTolerance / kMasterEngineTighterThanLoop;
        const pf_Status solved = engine->solveMip(*m_Solver, result);
        if (result.optimalityTolerance > 0.0) m_EngineOptimalityTolerance = result.optimalityTolerance;
        pf_LogEngineSolve(engine->name(), "resource_master_mip", startedAt, result.status);
        if (!solved) return solved;

        if (result.status != pf_EngineStatus::Optimal)
        {
            // THE CAUSE IS KEPT. Folding every non-Optimal status into
            // "feasible stays false" would publish an unbounded or unfinished
            // integral master as infeasible; only a proof of primal
            // infeasibility is that.
            switch (result.status)
            {
            case pf_EngineStatus::PrimalInfeasible:
                verdict = MasterVerdict::Infeasible;
                break;
            case pf_EngineStatus::DualInfeasible:
                verdict = MasterVerdict::Unbounded;
                break;
            case pf_EngineStatus::Optimal:
            case pf_EngineStatus::NotSolved:
            case pf_EngineStatus::Unknown:
                verdict = MasterVerdict::Error;
                break;
            }
            verdictCause = pf_SolverEngineFields(engine->name(), pf_EngineStatusName(result.status));
            return pf_Status::success();
        }

        objectiveValue = result.objective;
        m_Solution = result.primal;
        // THE INTEGER MASTER'S BOUND IS ITS ENGINE'S: the global lower bound of the engine's own search, which every
        // integer engine reports beside its incumbent (pf_EngineSolveResult::bound), never above the incumbent's cost.
        if (std::isfinite(result.bound))
        {
            m_SolveBound = std::min(result.bound, result.objective);
            m_SolveBoundFormed = true;
        }
        else
        {
            m_SolveBoundNote = "the engine reported no finite bound from its search";
        }
        takeSolutionToBounds();
        verdict = MasterVerdict::Optimal;
        return pf_Status::success();
        // --- pf_engine seam end ---
    }

    // Pure-LP master: resolve() after the first round, so the warm start
    // across an added row is what keeps a long loop from paying for a cold
    // solve each time.
    // --- pf_engine seam begin ---
    // The warm/cold DECISION stays here. It is the master's own question --
    // "are there rows, and did the last solve prove optimal" -- and it is not
    // the question the resource child asks, so the wrapper takes the answer
    // rather than inventing it.
    const bool warmStart = (m_Solver->getNumRows() > 0 && m_Solver->isProvenOptimal());

    // The SAME engine the binding named, reading the same Clp
    // container, per the rule stated in the integral branch above.
    // m_MasterIsIntegral is (m_Config.engine != "clp"), so reaching this branch
    // already PROVES the selection is clp -- writing m_Config.engine rather
    // than the literal makes both branches say the same thing about where the
    // engine comes from, and it is provably the identity on every binding this
    // build accepts rather than merely equal today.
    const std::string masterEngineName = m_Config.engine;
    const std::unique_ptr<pf_SolverEngineBackend> engine =
        m_Config.engineFactory ? m_Config.engineFactory(masterEngineName)
                               : pf_SolverEngineRegistry::create(masterEngineName);
    if (!engine)
    {
        return pf_Status::failure(makeMasterError(
            pf_ErrorCodes::LookupFailed,
            "The '" + masterEngineName + "' solver engine is not registered."));
    }

    const double startedAt = nowSeconds();
    pf_EngineSolveResult result;
    const pf_Status solved = engine->solveLp(*m_Solver, warmStart, result);
    pf_LogEngineSolve(engine->name(), "resource_master_lp", startedAt, result.status);
    if (!solved) return solved;

    if (result.status == pf_EngineStatus::PrimalInfeasible)
    {
        verdict = MasterVerdict::Infeasible;     // the caller decides
        verdictCause = pf_SolverEngineFields(engine->name(), pf_EngineStatusName(result.status));
        return pf_Status::success();
    }
    if (result.status == pf_EngineStatus::DualInfeasible)
    {
        // An unbounded master before any optimality cut is normal -- theta is
        // free below -- but the caller must know, so it is reported rather
        // than silently treated as optimal: as a VERDICT, not as a pf_Status
        // failure, which would make run() return before setting any status
        // and publish the campaign as error / exit 7 with an empty
        // diagnostic. run() ends the campaign Unbounded with the theta
        // sentence as its diagnostic.
        verdict = MasterVerdict::Unbounded;
        verdictCause = pf_SolverEngineFields(engine->name(), pf_EngineStatusName(result.status));
        return pf_Status::success();
    }

    // THE LP ARM IS THE MIP ARM. Only a
    // PROOF of optimality is a verdict of Optimal. Taking the
    // objective and the primal of any solve not proven infeasible or
    // unbounded would let a Clp solve that is abandoned or hit a limit (status
    // Unknown, objective and primal still filled -- pf_Engine_Clp::solveLp
    // keeps them, rightly, and says so) become a LOWER BOUND the loop closes
    // its gap against. The
    // integral branch above refuses that case; this is the
    // same verdict for the same status: Error, with the engine and its
    // termination named, and no objective read.
    if (result.status != pf_EngineStatus::Optimal)
    {
        verdict = MasterVerdict::Error;
        verdictCause = pf_SolverEngineFields(engine->name(), pf_EngineStatusName(result.status));
        return pf_Status::success();
    }

    // A RELAXATION IS NEVER `optimal`. clp at a master
    // with integer columns (recorded at setup, setInteger() above) solves the
    // LP relaxation. When that solution is integral it IS the integer optimum
    // -- the ladder's clp-master rows -- and nothing changes; when an integer
    // column is fractional beyond the MIP engines' own tolerance it is a
    // bound, and the round ends with the column and its value named.
    for (int column = 0; column < m_Solver->getNumCols(); ++column)
    {
        if (!m_Solver->isInteger(column)) continue;
        if (static_cast<std::size_t>(column) >= result.primal.size()) break;
        const double value = result.primal[static_cast<std::size_t>(column)];
        if (std::fabs(value - std::round(value)) <= kIntegralityTolerance) continue;
        std::ostringstream cause;
        cause << pf_SolverEngineFields(engine->name(), pf_EngineStatusName(result.status))
              << "; column=" << m_Solver->getColName(column) << "; value=" << value;
        verdict = MasterVerdict::Relaxation;
        verdictCause = cause.str();
        return pf_Status::success();
    }

    objectiveValue = result.objective;
    m_Solution = result.primal;
    // THE LINEAR MASTER'S BOUND IS MADE ON THE DUAL SIDE (pf_ModelDualBound) from the solve's row duals: the engine's
    // transport where it filled one, else read off the container where the engine solves it. Where neither gives
    // duals, or no bound can be formed from them, the solve gives no bound and says why.
    {
        std::vector<double> duals;
        pf_Status read = pf_Status::success();
        if (result.hasDuals)
        {
            duals = result.duals;
        }
        else if (engine->solvesCallerModel())
        {
            const int rows = m_Solver->getNumRows();
            const char* const senses = m_Solver->getRowSense();
            if (rows > 0 && senses != NULL)
            {
                read = pf_RowDualsFromSolver(*m_Solver, std::vector<char>(senses, senses + rows), duals);
            }
        }
        else
        {
            read = pf_Status::failure(makeMasterError(
                pf_ErrorCodes::UnsupportedOperation,
                "the engine reported no row duals and leaves none on the model"));
        }
        if (read)
        {
            const pf_Status bounded = pf_ModelDualBound(*m_Solver, duals, m_SolveBound, m_SolveBoundNote);
            m_SolveBoundFormed = static_cast<bool>(bounded);
        }
        else
        {
            m_SolveBoundNote = read.error() ? read.error()->message : std::string("no row duals");
        }
    }
    takeSolutionToBounds();
    verdict = MasterVerdict::Optimal;
    return pf_Status::success();
    // --- pf_engine seam end ---
}

void pf_BendersMaster::takeSolutionToBounds()
{
    m_SnappedColumns = 0U;
    m_SnappedLargest = 0.0;
    m_SnappedCost = 0.0;
    m_SnapCostShift = 0.0;
    m_SnapMoves.clear();
    if (m_Solver == nullptr) return;
    const double* const lower = m_Solver->getColLower();
    const double* const upper = m_Solver->getColUpper();
    const double* const cost = m_Solver->getObjCoefficients();
    if (lower == NULL || upper == NULL) return;
    const double infinity = m_Solver->getInfinity();
    const std::size_t columns = std::min(m_Solution.size(), static_cast<std::size_t>(m_Solver->getNumCols()));
    for (std::size_t j = 0U; j < columns; ++j)
    {
        const double at = pf_AllocationAtBound(m_Solution[j], lower[j], upper[j], infinity);
        if (at == m_Solution[j]) continue;
        const double move = at - m_Solution[j];
        m_SnappedLargest = std::max(m_SnappedLargest, std::fabs(move));
        if (cost != NULL)
        {
            m_SnappedCost += std::fabs(cost[j]) * std::fabs(move);
            m_SnapCostShift += cost[j] * move;
        }
        m_SnapMoves.push_back(std::make_pair(static_cast<int>(j), move));
        m_Solution[j] = at;
        ++m_SnappedColumns;
    }
}

pf_Status pf_BendersMaster::installCut(const pf_Cut& cut)
{
    CoinPackedVector row;
    for (std::size_t i = 0U; i < cut.coeffs.size(); ++i)
    {
        const pf_CutCoefficient& coefficient = cut.coeffs[i];
        const std::map<std::string, int>::const_iterator found =
            m_NameToColumn.find(coefficient.name);
        if (found == m_NameToColumn.end())
        {
            // NOT dropped. A missing term means the child and the master
            // disagree about the coupling, and a row installed without it
            // would constrain something other than what the child derived.
            return pf_Status::failure(makeMasterError(
                pf_ErrorCodes::LookupFailed,
                "A cut names '" + coefficient.name
                    + "', which the resource master's model does not declare."));
        }
        row.insert(found->second, coefficient.value);
    }

    // Every cut this build produces is a ">=" row (memo section 1), so the
    // upper bound is infinite. The sense is still read rather than assumed,
    // because pf_Cut carries it and a silent disagreement here would be a
    // sign error installed as a constraint.
    if (cut.sense == ">=")
    {
        m_Solver->addRow(row, cut.rhs, m_Solver->getInfinity());
    }
    else if (cut.sense == "<=")
    {
        m_Solver->addRow(row, -m_Solver->getInfinity(), cut.rhs);
    }
    else
    {
        return pf_Status::failure(makeMasterError(
            pf_ErrorCodes::InvalidData,
            "A cut carries the unknown sense '" + cut.sense + "'."));
    }
    return pf_Status::success();
}

pf_Status pf_BendersMaster::run(
    Publisher publisher,
    Collector collector,
    RoundBoundaryHook roundBoundaryHook,
    CutLogSink cutLogSink,
    pf_BendersOutcome& outcome)
{
    outcome = pf_BendersOutcome();

    if (m_Solver == nullptr)
    {
        return pf_Status::failure(makeMasterError(
            pf_ErrorCodes::InvalidState, "The resource master was not set up."));
    }

    const double startedAt = nowSeconds();

    // THE WALL CLOCK IS STAMPED ON EVERY RETURN from here on --
    // the normal exit and each early `return` (a failed master solve, a
    // lookup failure, an invalid or uninstallable cut) alike -- so a scope
    // guard rather than an assignment before each return: a return added later
    // cannot forget it. The only return that leaves 0.0 is the refusal above,
    // which starts no campaign.
    struct WallClockStamp
    {
        pf_BendersOutcome& stamped;
        const double since;
        ~WallClockStamp() { stamped.wallSeconds = nowSeconds() - since; }
    } const wallClockStamp{outcome, startedAt};

    double lowerBound = -std::numeric_limits<double>::infinity();
    double upperBound = std::numeric_limits<double>::infinity();
    std::vector<pf_ResultsVariable> incumbent;

    // The round number is MONOTONIC ACROSS THIS MASTER'S CAMPAIGNS,
    // because it starts where the previous campaign left off rather than at 1.
    // outcome.iterations still counts THIS campaign's rounds from zero, so the
    // iterationLimit below stays a per-campaign cap.
    unsigned long iterCount = m_RoundBase;

    // The authored floor is proved once per campaign.
    bool floorChecked = false;

    // Rounds that ended holding an incumbent, the count
    // roundsAfterIncumbentLimit caps.
    int incumbentRounds = 0;

    // execution.convergenceTolerance is
    // validated and hashed and NOT applied: the RMP manager reads
    // pf.execution.convergence_tolerance, but no builder stamps it (only
    // max_iterations and time_limit_seconds reach the root master), so the
    // loop stops at its default. Recorded ONCE per service, with the value
    // applied. The feasibility-cut install test reads neither.
    static std::atomic<bool> s_ToleranceRecorded(false);
    if (cutLogSink && !s_ToleranceRecorded.exchange(true))
    {
        std::ostringstream line;
        line << "PF_BENDERS_OPTION code=execution.option_not_applied"
             << " key=execution.convergenceTolerance stopping_tolerance_applied="
             << m_Config.convergenceTolerance
             << " (no attribute carries the document's value to the resource master; BND-D)";
        cutLogSink(line.str());
    }

    for (;;)
    {
        // THE ROUND BOUNDARY. The one instant at which "the in-flight round
        // has completed and the next has not started" is true, which is the
        // semantics cmd_PAUSE is defined against. Blocking here holds the
        // solve state in place and starts no round, exactly as
        // awaitResumeAtRoundBoundary() does on the price side.
        if (roundBoundaryHook) roundBoundaryHook();

        if (m_StopRequested)
        {
            outcome.status = pf_SolveStatus::Halted;
            break;
        }
        if (m_Config.iterationLimit > 0
            && outcome.iterations >= m_Config.iterationLimit)
        {
            outcome.status = pf_SolveStatus::IterationLimit;
            outcome.diagnostics.push_back(
                "The resource master reached its iteration limit before the bounds closed.");
            break;
        }
        if (m_Config.roundsAfterIncumbentLimit > 0
            && incumbentRounds >= m_Config.roundsAfterIncumbentLimit)
        {
            outcome.status = pf_SolveStatus::IterationLimit;
            outcome.diagnostics.push_back(
                "The resource master reached its round cap, counted from its first feasible "
                "incumbent, before the bounds closed.");
            break;
        }
        if (m_Config.timeLimitSeconds > 0.0
            && (nowSeconds() - startedAt) >= m_Config.timeLimitSeconds)
        {
            outcome.status = pf_SolveStatus::TimeLimit;
            outcome.diagnostics.push_back(
                "The resource master reached its time limit before the bounds closed.");
            break;
        }

        ++iterCount;
        ++outcome.iterations;

        // A ROOT COSTS ITS EPIGRAPH, checked at round 1
        // before any master solve -- beside the floor check below, and
        // ahead of the solve because a negative coefficient would first make
        // the master unbounded. The reviewer's Z53 is the same rule; this is
        // its twin for a submission, which the deep review never sees.
        if (outcome.iterations == 1 && m_Config.isRoot && !(m_ThetaObjectiveAsAuthored > 0.0))
        {
            outcome.status = pf_SolveStatus::Error;
            std::ostringstream cause;
            cause << pf_ErrorCodes::BendersRootEpigraphUncosted << ": round " << iterCount
                  << ": the resource ROOT master's objective gives its epigraph column ";
            if (m_ThetaObjectiveAsAuthored == 0.0)
                cause << "a coefficient of zero (or none)";
            else
                cause << "a NEGATIVE coefficient (" << m_ThetaObjectiveAsAuthored << ")";
            cause << ", so every child's recourse cost would be "
                  << (m_ThetaObjectiveAsAuthored == 0.0 ? "dropped" : "rewarded")
                  << " and the master's own optimum published as the answer. Fix: add `+ pf_theta`"
                     " to the root's objective (Z53 refuses the same document at pf_App --dry-run"
                     " --deep).";
            outcome.diagnostics.push_back(cause.str());
            outcome.causeCode = pf_ErrorCodes::BendersRootEpigraphUncosted;
            outcome.causeDetail = cause.str();
            break;
        }

        double masterObjective = 0.0;
        MasterVerdict masterVerdict = MasterVerdict::Error;
        std::string masterVerdictCause;
        const pf_Status solved = solveMaster(masterObjective, masterVerdict, masterVerdictCause);
        if (!solved) return solved;
        if (m_SnappedColumns > 0U && cutLogSink)
        {
            std::ostringstream line;
            line << std::setprecision(17) << "PF_BENDERS_SNAP round=" << iterCount << " columns=" << m_SnappedColumns
                 << " largest=" << m_SnappedLargest << " cost_change_at_most=" << m_SnappedCost
                 << " bound_part=" << ((m_SnapCostShift < 0.0) ? m_SnapCostShift : 0.0);
            cutLogSink(line.str());
        }

        if (masterVerdict == MasterVerdict::Unbounded)
        {
            // A final answer about THIS master, not a failure
            // of the loop: nothing bounds theta yet, so no allocation is worth
            // publishing. The tail below leaves objective and bound infinite,
            // which the envelope writes as 0.0 (finiteOrZero), status carrying
            // the meaning; exitCodeForStatus maps Unbounded to 2.
            outcome.status = pf_SolveStatus::Unbounded;
            outcome.diagnostics.push_back(
                "The resource master is unbounded; the epigraph variable needs a lower bound "
                "until the first optimality cut arrives.");
            break;
        }

        if (masterVerdict == MasterVerdict::Error)
        {
            // An integral master whose engine finished
            // with neither a solution nor a proof -- and an
            // LP master whose engine finished without a proof. Not infeasible -- nothing
            // is proved -- so the campaign ends in error and says which
            // engine and which termination.
            outcome.status = pf_SolveStatus::Error;
            outcome.diagnostics.push_back(
                "The resource master's solve ended without a solution or a proof: "
                + masterVerdictCause + ".");
            // The error reaches the envelope, on BOTH arms, and with the
            // master's own code -- a child's solver.invalid_result is never this.
            outcome.causeCode = pf_ErrorCodes::BendersMasterUnproven;
            outcome.causeDetail = outcome.diagnostics.back();
            break;
        }

        if (masterVerdict == MasterVerdict::Relaxation)
        {
            // Handled where Error is -- the campaign
            // ends in error with ONE named cause (the loop's service error, exit 9).
            outcome.status = pf_SolveStatus::Error;
            std::ostringstream cause;
            cause << pf_ErrorCodes::EngineMasterRelaxation << ": round " << iterCount
                  << ": the resource master's LP engine solved the RELAXATION of a model with"
                     " integer columns and an integer column came back fractional ("
                  << masterVerdictCause << "), so its objective bounds the problem and is not"
                     " its answer. Fix: select `cbc` or `highs` at this master.";
            outcome.diagnostics.push_back(cause.str());
            outcome.causeCode = pf_ErrorCodes::EngineMasterRelaxation;
            outcome.causeDetail = cause.str();
            break;
        }

        if (masterVerdict == MasterVerdict::Infeasible)
        {
            // The accumulated feasibility cuts have excluded everything. That
            // is a real and final answer about the problem, not a failure of
            // the loop.
            outcome.status = pf_SolveStatus::Infeasible;
            outcome.diagnostics.push_back(
                "The resource master became infeasible: the accumulated feasibility cuts "
                "exclude every allocation.");
            break;
        }

        // THE ROUND'S BOUND. A linear master's is a lower bound made on the dual side: the repaired dual objective of
        // this solve (pf_ModelDualBound). The master only tightens from round to round, so the best bound any round
        // proved stands, and a round whose duals gave none carries the last one forward. An integer master's is its
        // engine's: the global lower bound of the engine's own search where the engine reports one, never above the
        // engine's objective, and lowered with the snap where taking the engine's values to their columns' bounds makes
        // the master's own part cheaper (the sum of c_j x move_j is negative) -- the engine's numbers are then those of
        // a point outside the bounds and stand above the cost of the plan published beside them.
        const bool boundIsDualSide = m_SolveBoundIsDual;
        if (boundIsDualSide)
        {
            if (m_SolveBoundFormed) lowerBound = std::max(lowerBound, m_SolveBound);
        }
        else
        {
            lowerBound = m_SolveBoundFormed ? std::min(m_SolveBound, masterObjective) : masterObjective;
            if (m_SnappedColumns > 0U && m_SnapCostShift < 0.0) lowerBound += m_SnapCostShift;
        }
        if (cutLogSink)
        {
            std::ostringstream line;
            line << std::setprecision(17) << "PF_BENDERS_LB_SOURCE round=" << iterCount << " source="
                 << (boundIsDualSide ? (m_SolveBoundFormed ? "dual_objective" : "carried")
                                     : (m_SolveBoundFormed ? "search_bound" : "engine_objective"))
                 << " bound=" << lowerBound << " engine_objective=" << masterObjective;
            if (!boundIsDualSide) line << " engine_tolerance=" << m_EngineOptimalityTolerance;
            if (!m_SolveBoundNote.empty()) line << " note=" << m_SolveBoundNote;
            cutLogSink(line.str());
        }

        const double* const solution = m_Solution.data();
        const double thetaValue = solution[m_ThetaColumn];

        // Build one allocation per child, restricted to that child's coupling
        // names (see pf_BendersChild::couplingNames for why the restriction is
        // load-bearing).
        std::vector<pf_AllocationPayload> allocations(m_Config.children.size());
        for (std::size_t c = 0U; c < m_Config.children.size(); ++c)
        {
            const pf_BendersChild& child = m_Config.children[c];
            pf_AllocationPayload& allocation = allocations[c];
            for (std::size_t n = 0U; n < child.couplingNames.size(); ++n)
            {
                const std::map<std::string, int>::const_iterator found =
                    m_NameToColumn.find(child.couplingNames[n]);
                if (found == m_NameToColumn.end())
                {
                    return pf_Status::failure(makeMasterError(
                        pf_ErrorCodes::LookupFailed,
                        "Child '" + child.nodeId + "' couples on '" + child.couplingNames[n]
                            + "', which the resource master's model does not declare."));
                }
                pf_AllocationValue value;
                value.name = child.couplingNames[n];
                value.value = solution[found->second];
                allocation.values.push_back(value);
            }
            // The epigraph bound the master is currently working against. It
            // never enters a cut's arithmetic, and
            // it decides nothing at the child either: a child comparing ITS OWN
            // recourse with this TOTAL and skipping would let two children each
            // sit below theta while their sum is above it. Every child
            // sends its cut and the aggregate below decides. It is published all
            // the same, so the wire keeps its shape.
            allocation.hasThetaUpperBound = true;
            allocation.thetaUpperBound = thetaValue;

            const pf_Status valid = pf_ValidateAllocation(allocation);
            if (!valid) return valid;
        }

        // Publish. A child whose allocation could not be put on the wire is
        // treated as unanswered and reaches the same failure policy a timeout
        // reaches -- there is no separate write-failure path here, because a
        // resource child that did not receive its allocation and one that did
        // not answer are indistinguishable to the master and must be resolved
        // the same way.
        for (std::size_t c = 0U; c < m_Config.children.size(); ++c)
        {
            if (!publisher(m_Config.children[c], iterCount, allocations[c]))
            {
                outcome.diagnostics.push_back(
                    "The allocation for child '" + m_Config.children[c].nodeId
                        + "' could not be published.");
            }
        }

        std::vector<pf_BendersResponse> responses;
        if (!collector(iterCount, responses))
        {
            outcome.status = pf_SolveStatus::Error;
            outcome.diagnostics.push_back("A resource round could not be collected.");
            break;
        }

        // THE AUTHORED FLOOR IS PROVED,
        // ONCE, at the first round in which every child answered: theta's
        // floor as the model authored it must be at or below the sum of the
        // floors the children report (each child's objective constant plus
        // min(c*lb, c*ub) per column -- Z52's arithmetic, which runs only at
        // --dry-run --deep; this is the same rule for an unreviewed
        // submission). A floor above the sum can bind silently (bh2 xxr5:
        // optimal 0.0 against -5 with a ZERO gap, which the negative-gap
        // guard below cannot see), so it ends the campaign with one named
        // cause. A child that reports no floor makes the sum unknown: nothing
        // is proved and nothing ends. A master whose epigraph costs nothing
        // (a mid under a price parent) is skipped, as Z52 skips it.
        if (!floorChecked && m_ThetaObjectiveAsAuthored != 0.0
            && responses.size() == m_Config.children.size())
        {
            bool everyAnswered = true;
            for (std::size_t r = 0U; r < responses.size(); ++r)
            {
                if (!responses[r].answered) everyAnswered = false;
            }
            if (everyAnswered)
            {
                floorChecked = true;
                const double infinity = std::numeric_limits<double>::infinity();
                bool known = true;
                pf_FloorSum reportedSum;   // the children's floors summed exactly, taken at or below
                std::ostringstream perChild;
                for (std::size_t r = 0U; r < responses.size(); ++r)
                {
                    const pf_BendersResponse& response = responses[r];
                    const std::string label =
                        (response.childIndex >= 0
                         && static_cast<std::size_t>(response.childIndex) < m_Config.children.size())
                            ? m_Config.children[response.childIndex].nodeId
                            : std::string("<unknown>");
                    if (r != 0U) perChild << ", ";
                    perChild << label << '=';
                    if (!response.payload.hasRecourseFloor)
                    {
                        known = false;
                        perChild << "unknown";
                        continue;
                    }
                    if (!std::isfinite(response.payload.recourseFloor))
                    {
                        reportedSum.add(-infinity);
                        perChild << "none (an unbounded negative direction, column "
                                 << response.payload.recourseFloorUnboundedColumn << ")";
                        continue;
                    }
                    reportedSum.add(response.payload.recourseFloor);
                    perChild << response.payload.recourseFloor;
                }
                const double reported = reportedSum.atOrBelow();

                const double authored = m_ThetaFloorAsAuthored;
                const bool proved = !known
                    || authored == -infinity
                    || (reported != -infinity
                        && authored <= reported + 1.0e-9 * std::max(1.0, std::fabs(reported)));
                // AN ACCEPTED EXCESS IS AN ERROR THE BOUND CAN CARRY. A floor the guard accepts above the children's
                // floor (inside its allowance) may raise the master's bound by that excess at the epigraph's weight:
                // it is carried into bound_error_at_most, rounded up, so that the word follows it.
                m_FloorExcessAccepted = 0.0;
                if (known && proved && authored != -infinity && reported != -infinity && authored > reported)
                {
                    m_FloorExcessAccepted = std::nextafter(authored - reported, infinity);
                }

                if (cutLogSink)
                {
                    std::ostringstream line;
                    line << "PF_BENDERS_FLOOR round=" << iterCount << " authored=";
                    if (authored == -infinity) line << "none"; else line << authored;
                    line << " reported=";
                    if (!known) line << "unknown";
                    else if (reported == -infinity) line << "none";
                    else line << reported;
                    line << " proved=" << (known ? (proved ? "1" : "0") : "unknown")
                         << " excess=" << m_FloorExcessAccepted
                         << " children=" << perChild.str();
                    cutLogSink(line.str());
                }

                if (!proved)
                {
                    outcome.status = pf_SolveStatus::Error;
                    std::ostringstream cause;
                    cause << pf_ErrorCodes::BendersThetaFloorUnproven << ": round " << iterCount
                          << ": the epigraph's floor as authored is " << authored
                          << ", and the floor the children's objectives and column bounds prove is ";
                    if (reported == -infinity) cause << "none"; else cause << reported;
                    cause << " (" << perChild.str() << "). A floor above the children's total"
                             " recourse binds silently: theta cannot follow a lower total, no"
                             " optimality cut bites, and the loop stops at the master's own argmin"
                             " (a wrong `optimal`, or benders.negative_gap). Fix: ";
                    if (reported == -infinity)
                        cause << "give the children's negative-cost columns finite bounds so a floor"
                                 " can be proved, then give pf_theta that floor";
                    else
                        cause << "give pf_theta the lower bound " << reported
                              << " (and the same in any one-term row on it)";
                    cause << " (Z52 refuses the same document at pf_App --dry-run --deep).";
                    outcome.diagnostics.push_back(cause.str());
                    outcome.causeCode = pf_ErrorCodes::BendersThetaFloorUnproven;
                    outcome.causeDetail = cause.str();
                    break;
                }
            }
        }

        // ---- consume the round ----
        //
        // SINGLE-CUT (AGGREGATED) OPTIMALITY, and this is a correctness rule
        // rather than a tuning choice.
        //
        // The master carries ONE epigraph variable, pf_theta, standing for the
        // TOTAL recourse cost of all children. Installing each child's
        // optimality cut as its own row would make theta bound only the
        // LARGEST child's cost -- every row reads "theta >= my cost", and a
        // set of such rows is satisfied by the maximum, not the sum. The
        // master would then converge to c'y + max_k z_k(y), report it as
        // optimal, and be wrong by exactly the other children's costs.
        //
        // So the round's optimality cuts are SUMMED into one row before
        // installation:
        //
        //     theta + sum_k (u_k'B_k).y  >=  sum_k u_k'b_k
        //
        // which is valid because each summand is valid and theta stands for
        // the sum. It is added only when EVERY child answered and every one
        // is feasible -- a missing or infeasible child contributes no bound,
        // and summing what is left would understate the total.
        //
        // FEASIBILITY cuts are NOT aggregated. Each one is a statement about
        // one child's own recourse ("no allocation satisfying this is
        // serveable by me"), carries no theta term, and is strictly stronger
        // installed separately.
        int installedThisRound = 0;
        bool everyChildAnswered = true;
        bool everyChildFeasible = true;
        std::map<std::string, double> childSlopes;   // the sum over the optimality cuts of |coefficient|, by column
        double recourseTotal = 0.0;   // what the children's rows ask of the epigraph: the loop's own quantity
        double incumbentCostTotal = 0.0;   // what the children's points cost: the incumbent's (pf_ResourceRules.h)
        // the same two totals summed exactly: children's costs of opposite sign cancel without taking a small one with
        // them; the two doubles are read from them once every child's answer is in (below)
        pf_ExactSum recourseExact;
        pf_ExactSum incumbentCostExact;

        // What the
        // no-progress terminal needs: whether a child did NOT answer feasibly
        // -- infeasible with no installable certificate, a cut pf_ValidateCut
        // rejected, or a non-certificate -- and the first such child,
        // what it did, what is measured and the reason.
        bool anyChildNotFeasible = false;
        std::string stuckChild;
        std::string stuckWhat;
        std::string stuckMeasure;
        std::string stuckReason;

        std::map<std::string, double> aggregatedCoefficients;
        double aggregatedRhs = 0.0;
        int aggregatedTerms = 0;
        std::vector<pf_Cut> aggregatedRows;   // the round's optimality cuts as their children stored them

        for (std::size_t r = 0U; r < responses.size(); ++r)
        {
            const pf_BendersResponse& response = responses[r];
            const std::string childLabel =
                (response.childIndex >= 0
                 && static_cast<std::size_t>(response.childIndex) < m_Config.children.size())
                    ? m_Config.children[response.childIndex].nodeId
                    : std::string("<unknown>");

            if (!response.answered)
            {
                everyChildAnswered = false;
                everyChildFeasible = false;
                continue;
            }

            if (response.payload.kind == pf_CutKind::None)
            {
                if (response.subproblemFeasible)
                {
                    recourseTotal += response.qualityMetric;
                    incumbentCostTotal += response.qualityMetric;
                    recourseExact.add(response.qualityMetric);
                    incumbentCostExact.add(response.qualityMetric);
                }
                else
                {
                    everyChildFeasible = false;
                    anyChildNotFeasible = true;   // and no certificate
                    if (stuckChild.empty())
                    {
                        stuckChild = childLabel;
                        stuckWhat = "answered infeasible and no feasibility cut was installed";
                        stuckMeasure = "it sent no certificate at all";
                        stuckReason = "no_certificate";
                    }
                }
                if (cutLogSink)
                {
                    std::ostringstream line;
                    line << "PF_CUT round=" << iterCount << " child=" << childLabel
                         << " kind=no_cut installed=0";
                    cutLogSink(line.str());
                }
                continue;
            }

            const pf_Status valid = pf_ValidateCut(response.payload);
            if (!valid)
            {
                // A malformed cut is refused rather than installed. Installing
                // it would corrupt the master LP; dropping it silently would
                // let the loop converge to a bound nothing supports.
                everyChildAnswered = false;
                everyChildFeasible = false;
                outcome.diagnostics.push_back(
                    "Child '" + childLabel + "' returned a cut that failed validation.");
                // Neither infeasible nor installed, and the
                // same cut next round: this child did not answer feasibly.
                anyChildNotFeasible = true;
                if (stuckChild.empty())
                {
                    stuckChild = childLabel;
                    stuckWhat = "sent a cut that failed validation and nothing was installed";
                    stuckMeasure = std::string("pf_ValidateCut: ")
                                 + (valid.error() ? valid.error()->message : std::string("refused"));
                    stuckReason = "rejected_cut";
                }
                continue;
            }

            // THE CHILDREN'S PROOFS, COUNTED: an answer whose certificate the child constructed, and one whose
            // duals it repaired, as the payload's own diagnostic says.
            const bool constructedAnswer = pfPayloadSays(response.payload, "certificate_constructed:");
            const bool repairedAnswer = pfPayloadSays(response.payload, "duals_repaired=");
            if (response.payload.kind == pf_CutKind::Feasibility)
            {
                ++outcome.feasibilityAnswers;
                if (constructedAnswer) ++outcome.constructedCertificates;
            }
            else if (response.payload.kind == pf_CutKind::Optimality)
            {
                ++outcome.optimalityAnswers;
                if (repairedAnswer) ++outcome.repairedDuals;
            }

            // A CUT MARKED NOT-A-CERTIFICATE IS NEVER
            // INSTALLED. Its ray has a materially wrong-signed multiplier, so
            // the cut can cut off allocations the child could serve: installing
            // it is a wrong answer believed. The child did not answer feasibly.
            if (!response.payload.certificate)
            {
                everyChildFeasible = false;
                anyChildNotFeasible = true;
                std::string why = "its ray is not a certificate";
                for (std::size_t n = 0U; n < response.payload.diagnostics.size(); ++n)
                {
                    if (response.payload.diagnostics[n].compare(0, 18, "certificate=false ") == 0)
                    {
                        why = response.payload.diagnostics[n];
                        break;
                    }
                }
                pf_FeasibilityCutTest measuredTest;
                const bool measurable =
                    response.childIndex >= 0
                    && static_cast<std::size_t>(response.childIndex) < allocations.size();
                if (measurable)
                {
                    measuredTest = pf_TestFeasibilityCut(
                        response.payload.cut,
                        allocations[static_cast<std::size_t>(response.childIndex)]);
                }
                if (stuckChild.empty())
                {
                    std::ostringstream measure;
                    measure << why;
                    if (measurable)
                    {
                        measure << "; the cut's violation at the allocation is " << measuredTest.violation
                                << " against the install threshold " << measuredTest.threshold;
                    }
                    stuckChild = childLabel;
                    stuckWhat = "sent a feasibility cut that is not a certificate and nothing was installed";
                    stuckMeasure = measure.str();
                    stuckReason = "invalid_certificate";
                }
                if (cutLogSink)
                {
                    std::ostringstream line;
                    line << "PF_CUT round=" << iterCount << " child=" << childLabel
                         << " kind=" << pf_CutKindToString(response.payload.kind)
                         << " installed=0 violation=" << measuredTest.violation
                         << " rhs=" << response.payload.cut.rhs
                         << " coeffs=" << response.payload.cut.coeffs.size();
                    if (measurable) line << " threshold=" << measuredTest.threshold;
                    line << " reason=invalid_certificate";
                    const std::string sourceEngine = pf_CutSourceEngine(response.payload);
                    if (!sourceEngine.empty()) line << " source_engine=" << sourceEngine;
                    cutLogSink(line.str());
                }
                continue;
            }

            if (response.payload.kind == pf_CutKind::Feasibility)
            {
                everyChildFeasible = false;
                anyChildNotFeasible = true;
            }
            else if (response.payload.hasRecourseCost)
            {
                const double answerCost = pf_AnswerCostForIncumbent(response.payload.recourseCost, response.qualityMetric);
                recourseTotal += response.payload.recourseCost;
                incumbentCostTotal += answerCost;
                recourseExact.add(response.payload.recourseCost);
                incumbentCostExact.add(answerCost);
            }

            // INSTALL ONLY WHAT IS VIOLATED. A cut that the current master
            // solution already satisfies adds a row and changes nothing, and
            // fifty such rows are what turn a converging loop into a slow one.
            // The violation is measured against the allocation that produced
            // the cut, which is the point the cut is derived at.
            double violation = 0.0;
            bool violated = false;
            pf_FeasibilityCutTest certificate;   // measured when measurable
            bool measured = false;

            if (response.payload.kind == pf_CutKind::Optimality)
            {
                // ACCUMULATED, not installed here. See the aggregation note at
                // the top of this block: one row per child would make theta
                // bound the maximum child cost rather than the total.
                for (std::size_t i = 0U; i < response.payload.cut.coeffs.size(); ++i)
                {
                    const pf_CutCoefficient& coefficient = response.payload.cut.coeffs[i];
                    if (coefficient.name == pf_BendersThetaName()) continue;
                    childSlopes[coefficient.name] += std::fabs(coefficient.value);
                    aggregatedCoefficients[coefficient.name] += coefficient.value;
                }
                aggregatedRhs += response.payload.cut.rhs;
                ++aggregatedTerms;
                aggregatedRows.push_back(response.payload.cut);

                // Reported per child for the log, against this child's own
                // share of the epigraph bound. It does not decide anything;
                // the aggregate's violation does.
                violation = response.payload.recourseCost;
            }
            else
            {
                // A feasibility cut names no theta term, so its violation is
                // measured purely on the allocation that produced it, and it
                // is installed on its own -- separately is strictly stronger.
                //
                // "The allocation that produced it" means THIS child's, and
                // when the response does not identify a child -- childIndex
                // defaults to -1 -- there is no such allocation. Substituting
                // child zero's is not a fallback but a different question, and
                // it is answered quietly rather than loudly: pf_CutSlackAt()
                // contributes zero for a name an allocation does not carry, so
                // the measurement comes back as -rhs, and a genuinely violated
                // cut with a negative rhs reads as satisfied and is dropped.
                // The cut is a statement about one child's own recourse and is
                // valid wherever it is measured, so the unmeasurable case
                // installs it and records why -- a redundant row costs a row;
                // an abandoned certificate costs the answer. This is the same
                // condition the child label already handles honestly at the
                // top of this loop, where it yields "<unknown>" rather than
                // child zero's name.
                if (response.childIndex >= 0
                    && static_cast<std::size_t>(response.childIndex) < allocations.size())
                {
                    // THE INSTALL TEST IS
                    // SCALE-INVARIANT AND IS NOT THE STOPPING TOLERANCE: the
                    // violation against 1e-9 of the cut's own magnitude at
                    // the allocation (pf_TestFeasibilityCut). The stopping
                    // tolerance is a statement about bounds:
                    // a certificate mixing row scales 1 and 1e-7,
                    // normalized by its largest multiplier, is violated by
                    // 7e-7 -- below it -- and would be dropped every round (bh2
                    // rayscale-ben: iteration_limit against 10).
                    certificate = pf_TestFeasibilityCut(
                        response.payload.cut,
                        allocations[static_cast<std::size_t>(response.childIndex)]);
                    measured = true;
                    violation = certificate.violation;
                    violated = certificate.installable;
                    // A name this master does not declare is the coupling's disagreement, not a gap in the
                    // allocation: the install names it (LookupFailed), as it does for any cut.
                    if (!certificate.allocationComplete
                        && m_NameToColumn.find(certificate.missingName) == m_NameToColumn.end())
                    {
                        violated = true;
                    }
                }
                else
                {
                    violated = true;
                    outcome.diagnostics.push_back(
                        "A feasibility cut arrived from child '" + childLabel
                            + "' without a usable child index, so the round could not "
                              "measure it against the allocation that produced it. It "
                              "is installed unmeasured rather than dropped.");
                }

                if (violated)
                {
                    const pf_Status installed = installCut(response.payload.cut);
                    if (!installed)
                    {
                        // The failure is RETURNED and its
                        // cause travels with the outcome, so the envelope's
                        // serviceErrors names it (pf_BendersCauseServiceError()).
                        pfCarryInstallFailure(installed, childLabel, iterCount, outcome);
                        return installed;
                    }
                    ++installedThisRound;
                    ++outcome.feasibilityCuts;
                }
                else if (stuckChild.empty())
                {
                    std::ostringstream measure;
                    measure << "its certificate's violation is " << certificate.violation
                            << " against the install threshold " << certificate.threshold
                            << " (" << pf_FeasibilityCutRelativeThreshold()
                            << " of the cut's magnitude " << certificate.scale << " at the allocation)"
                            << " plus the error bound of its own computation " << certificate.error;
                    if (!certificate.allocationComplete)
                    {
                        measure << "; the allocation carries no finite value for '" << certificate.missingName << "'";
                    }
                    stuckChild = childLabel;
                    stuckWhat = "answered infeasible and no feasibility cut was installed";
                    stuckReason = "no_certificate";
                    stuckMeasure = measure.str();
                }
            }

            if (cutLogSink)
            {
                std::ostringstream line;
                line << "PF_CUT round=" << iterCount << " child=" << childLabel
                     << " kind=" << pf_CutKindToString(response.payload.kind)
                     << " installed=" << (violated ? 1 : 0)
                     << " violation=" << violation
                     << " rhs=" << response.payload.cut.rhs
                     << " coeffs=" << response.payload.cut.coeffs.size();
                if (response.payload.hasRecourseCost)
                {
                    line << " recourse=" << response.payload.recourseCost;
                }
                if (measured) line << " threshold=" << certificate.threshold;
                if (constructedAnswer) line << " constructed=1";
                if (repairedAnswer) line << " repaired=1";
                const std::string sourceEngine = pf_CutSourceEngine(response.payload);
                if (!sourceEngine.empty()) line << " source_engine=" << sourceEngine;
                cutLogSink(line.str());
            }
        }

        // THE ONE QUANTITY. The install test, the
        // convergence test and the stall test all read the aggregate recourse
        // less theta, UNSCALED, against the one convergence tolerance. Unscaled
        // because the optimality cuts bound theta by the unweighted recourse
        // (pf_BendersIncumbent's note), so this is the quantity a cut can
        // close; scaling it by c_theta would also switch a c_theta = 0 mid's
        // optimality cuts off and change its trajectory, and at c_theta = 1 --
        // every root in the tree -- the two readings are the same number. The
        // published gap is c_theta times it at the round that forms the
        // incumbent, so a converged gap is within c_theta x tolerance.
        if (recourseExact.known()) recourseTotal = recourseExact.value();
        if (incumbentCostExact.known()) incumbentCostTotal = incumbentCostExact.value();
        const double shortfall = recourseTotal - thetaValue;

        // THE AGGREGATED OPTIMALITY CUT, once per round.
        //
        // Added only when every child answered and every one is feasible:
        // a missing or infeasible child contributes no bound to the total, and
        // summing what is left would understate it and let the loop stop
        // early on a lower bound nothing supports.
        //
        // Its violation is the honest one: the row implies
        // theta >= aggregatedRhs - (aggregated coefficients).y-hat, which by
        // the memo's identity summed over children is exactly the total
        // recourse cost, so the row bites precisely when theta is below what
        // the children actually cost.
        // ... and only when every child gave its term (pf_ResourceRules.h): the epigraph stands for the sum.
        if (pf_AggregateRowStands(aggregatedTerms, m_Config.children.size(), everyChildAnswered, everyChildFeasible))
        {
            pf_Cut aggregate;
            aggregate.sense = ">=";
            aggregate.rhs = aggregatedRhs;

            pf_CutCoefficient theta;
            theta.name = pf_BendersThetaName();
            theta.value = 1.0;
            aggregate.coeffs.push_back(theta);

            for (std::map<std::string, double>::const_iterator it = aggregatedCoefficients.begin();
                 it != aggregatedCoefficients.end(); ++it)
            {
                pf_CutCoefficient coefficient;
                coefficient.name = it->first;
                coefficient.value = it->second;
                aggregate.coeffs.push_back(coefficient);
            }

            // THE SUM IS A STORED ROW TOO. Each child's row holds over its declared domain; a sum formed in doubles
            // rounds once more, and the row installed must hold wherever the exact sum of the children's rows does. It
            // is formed by the cut layer's rule for a stored row (pf_SumOptimalityCuts) over THIS master's declared
            // bounds of the columns the cuts name -- the bounds as authored: a pinned parent column's are the ones saved
            // when its allocation is applied. A cut that names a column this master does not declare keeps the plain
            // sum: the install below refuses it by name.
            std::string aggregateNote;
            {
                const double* const lowerNow = m_Solver->getColLower();
                const double* const upperNow = m_Solver->getColUpper();
                const double solverInfinity = m_Solver->getInfinity();
                std::vector<std::string> names;
                std::vector<double> declaredLower, declaredUpper;
                bool everyNameDeclared = (lowerNow != NULL && upperNow != NULL);
                for (std::map<std::string, double>::const_iterator it = aggregatedCoefficients.begin();
                     everyNameDeclared && it != aggregatedCoefficients.end(); ++it)
                {
                    const std::map<std::string, int>::const_iterator column = m_NameToColumn.find(it->first);
                    if (column == m_NameToColumn.end())
                    {
                        everyNameDeclared = false;
                        break;
                    }
                    double lower = lowerNow[column->second], upper = upperNow[column->second];
                    for (std::size_t s = 0U; s < m_ParentBounds.size(); ++s)
                    {
                        if (m_ParentBounds[s].column != column->second) continue;
                        lower = m_ParentBounds[s].lower;
                        upper = m_ParentBounds[s].upper;
                    }
                    names.push_back(it->first);
                    declaredLower.push_back((lower <= -solverInfinity) ? -std::numeric_limits<double>::infinity() : lower);
                    declaredUpper.push_back((upper >= solverInfinity) ? std::numeric_limits<double>::infinity() : upper);
                }
                if (everyNameDeclared && !names.empty())
                {
                    pf_Cut stored;
                    const pf_Status summed =
                        pf_SumOptimalityCuts(aggregatedRows, names, declaredLower, declaredUpper, stored, aggregateNote);
                    if (!summed)
                    {
                        outcome.status = pf_SolveStatus::Error;
                        std::ostringstream cause;
                        cause << pf_ErrorCodes::BendersNoProgress << ": round " << iterCount
                              << ": the sum of the children's optimality cuts cannot be stored as a row that holds over"
                                 " this master's declared column bounds ("
                              << (summed.error() ? summed.error()->message : std::string("refused"))
                              << "), so nothing is installed and the next round would be this round again."
                                 " reason=unbounded_rounding";
                        outcome.diagnostics.push_back(cause.str());
                        outcome.causeCode = pf_ErrorCodes::BendersNoProgress;
                        outcome.causeDetail = cause.str();
                        break;
                    }
                    aggregate = stored;
                }
            }

            const double aggregateViolation = shortfall;
            const bool aggregateViolated = aggregateViolation > m_Config.convergenceTolerance;

            if (aggregateViolated)
            {
                const pf_Status installed = installCut(aggregate);
                if (!installed)
                {
                    pfCarryInstallFailure(installed, "<aggregate>", iterCount, outcome);
                    return installed;
                }
                ++installedThisRound;
                ++outcome.optimalityCuts;
            }

            if (cutLogSink)
            {
                std::ostringstream line;
                line << "PF_CUT round=" << iterCount << " child=<aggregate>"
                     << " kind=optimality_cut"
                     << " installed=" << (aggregateViolated ? 1 : 0)
                     << " violation=" << aggregateViolation
                     << " rhs=" << aggregate.rhs
                     << " coeffs=" << aggregate.coeffs.size()
                     << " recourse=" << recourseTotal
                     << " children=" << aggregatedTerms << aggregateNote;
                cutLogSink(line.str());
            }
        }

        if (installedThisRound == 0) ++outcome.roundsWithNoCut;

        // ---- the bounds ----
        //
        // LB is the master objective: theta underestimates the recourse until
        // the optimality cuts have caught up, so the master is a relaxation.
        //
        // UB is only defined when EVERY child answered and every one of them
        // is feasible: an allocation one child cannot serve is not a feasible
        // point of the real problem, and an allocation a child never answered
        // for has an unknown cost. Forming an incumbent from either would
        // report an upper bound nothing supports.
        bool pf_RoundPointFitsMaster = false;
        std::string pf_RoundPointRefusal;
        // THE SNAP'S COST AFTER THE CHILDREN ANSWER: the moved columns' moves times their cost in this master and, at
        // the epigraph's weight, their slopes in the children's costs -- the coefficients the children's active cuts
        // (their optimality cuts of this round, formed at the snapped allocation) carry, summed in magnitude -- so how far
        // the cost of the published plan can stand from the cost at the values the engine returned; and the change the
        // snap makes to the master's own part. Each moved column is named with its signed move, its cost and its slope.
        // WHAT THE ROUND'S BOUND CAN BE OFF BY (bound_error_at_most). A bound made on the dual side carries no figure:
        // it rests neither on the engine's claim of optimality nor on the values the engine returned. An integer
        // master's carries the optimality tolerance its engine solved with, as the engine states it, and, where the
        // solve's values were moved, the children's slope figure -- the bound carries the engine's epigraph at the
        // values it returned, the plan the children's costs at the snapped ones. The campaign's word reads it (below).
        // An epigraph floor accepted above the children's floor adds its excess at the epigraph's weight, on either
        // side: the master the bound is read from holds that floor.
        double boundErrorAtMost = (boundIsDualSide ? 0.0 : m_EngineOptimalityTolerance)
            + m_FloorExcessAccepted * std::fabs(m_Solver->getObjCoefficients()[m_ThetaColumn]);
        if (m_SnappedColumns > 0U)
        {
            const double* const costs = m_Solver->getObjCoefficients();
            const double epigraphWeight = std::fabs(costs[m_ThetaColumn]);
            double childrenCost = 0.0;
            std::ostringstream moves;
            moves << std::setprecision(17);
            for (const std::pair<int, double>& moved : m_SnapMoves)
            {
                const std::string name = m_Solver->getColName(moved.first);
                const std::map<std::string, double>::const_iterator found = childSlopes.find(name);
                const double slope = found != childSlopes.end() ? found->second : 0.0;
                childrenCost += epigraphWeight * slope * std::fabs(moved.second);
                moves << (moves.tellp() > 0 ? "," : "") << name << ":" << moved.second << ":" << costs[moved.first] << ":"
                      << slope;
            }
            if (!boundIsDualSide) boundErrorAtMost += childrenCost;
            if (cutLogSink)
            {
                std::ostringstream line;
                line << std::setprecision(17) << "PF_BENDERS_SNAP_COST round=" << iterCount << " own=" << m_SnappedCost
                     << " children=" << childrenCost << " cost_change_at_most=" << (m_SnappedCost + childrenCost)
                     << " master_part=" << m_SnapCostShift << " slope=active_cuts bound_error_at_most="
                     << boundErrorAtMost << " moves=" << moves.str();
                cutLogSink(line.str());
            }
        }
        if (everyChildAnswered && everyChildFeasible)
        {
            // The recourse enters the objective at the weight
            // the epigraph carries, so it is added back at that weight too. At
            // c_theta = 1.0 both products are exact and the candidate is
            // bit-identical to (masterObjective - thetaValue) +
            // recourseTotal; at a mid (c_theta = 0 after injection, the
            // pure-feasibility rule) the candidate is the priced objective alone.
            // The costs added are the children's POINTS' costs: a leaf's is its row's value at the allocation,
            // the same number; a child master's is its incumbent's, which may stand above its row.
            const double thetaCost = m_Solver->getObjCoefficients()[m_ThetaColumn];
            // THE PLAN'S COST AT THE SNAPPED ALLOCATION. The master's part is the engine's objective less the epigraph,
            // moved, where a column moved, by what the snap changed in the master's own columns (the sum of c_j x
            // move_j); the children's part is their costs at the allocation they executed.
            double candidate = pf_BendersIncumbent(masterObjective, thetaValue, thetaCost);
            if (m_SnappedColumns > 0U) candidate += m_SnapCostShift;
            candidate += thetaCost * incumbentCostTotal;
            pf_RoundPointFitsMaster = pf_BendersRaisedThetaFitsMaster(
                *m_Solver, m_ThetaColumn, m_Solution, incumbentCostTotal, pf_RoundPointRefusal);
            // ... and the plan is judged on every master row: what is published is what the contract's row check
            // passes, never what the engine's tolerance alone kept inside a row
            if (pf_RoundPointFitsMaster)
            {
                pf_RoundPointFitsMaster = pf_BendersPlanFitsMaster(
                    *m_Solver, m_ThetaColumn, m_Solution, incumbentCostTotal, pf_RoundPointRefusal);
            }
            if (pf_RoundPointFitsMaster && candidate < upperBound)
            {
                upperBound = candidate;
                incumbent.clear();
                // THE PRIMAL IS THE AUTHOR'S COLUMNS. The
                // objective constant's column is in m_NameToColumn twice -- its
                // MPS spelling (__ObjO@5) and its .tbl alias (@@ObjOffset) -- and
                // the author declared neither; both are the one column the
                // alias names, so that column is skipped under every name.
                const std::map<std::string, int>::const_iterator offset =
                    m_NameToColumn.find(kPfZimplObjectiveOffsetName);
                const int offsetColumn = (offset != m_NameToColumn.end()) ? offset->second : -1;
                for (std::map<std::string, int>::const_iterator it = m_NameToColumn.begin();
                     it != m_NameToColumn.end(); ++it)
                {
                    if (it->first == pf_BendersThetaName()) continue;
                    if (it->second == offsetColumn) continue;
                    pf_ResultsVariable variable;
                    variable.name = it->first;
                    variable.value = solution[it->second];
                    incumbent.push_back(variable);
                }
            }
        }

        if (everyChildAnswered && everyChildFeasible
            && !pf_RoundPointFitsMaster && installedThisRound == 0)
        {
            outcome.status = pf_SolveStatus::Error;
            outcome.causeCode = pf_ErrorCodes::BendersNoProgress;
            outcome.causeDetail = "No admissible resource incumbent and no new cut: "
                + pf_RoundPointRefusal + ".";
            outcome.diagnostics.push_back(outcome.causeDetail);
            break;
        }

        // This round counts against the cap only if it ends
        // holding an incumbent -- the round that formed it included.
        if (!incumbent.empty()) ++incumbentRounds;

        const double gap =
            (upperBound == std::numeric_limits<double>::infinity()
             || lowerBound == -std::numeric_limits<double>::infinity())
                ? std::numeric_limits<double>::infinity()
                : (upperBound - lowerBound);

        if (cutLogSink)
        {
            std::ostringstream line;
            line << "PF_BENDERS_BOUND round=" << iterCount
                 << " lb=" << lowerBound
                 << " ub=" << (upperBound == std::numeric_limits<double>::infinity()
                                   ? std::string("inf")
                                   : std::to_string(upperBound))
                 << " gap=" << (gap == std::numeric_limits<double>::infinity()
                                    ? std::string("inf") : std::to_string(gap))
                 << " installed=" << installedThisRound;
            cutLogSink(line.str());
        }

        // NO SILENT SPIN. A round in which a child answered
        // infeasible and no feasibility cut went in leaves the master exactly
        // where it is: the next round would publish the same allocation, get
        // the same answer and install the same nothing, to the iteration cap
        // (bh2 xxr2_highs_eq_ray and rayscale-ben measure identical rounds to 5
        // and 8). It ends here with one named cause instead. A round that DID
        // install a certificate is progress, and the cap keeps its meaning
        // for those.
        //
        // The rule covers ANY round in which NOTHING is
        // installed -- no feasibility cut and no aggregate -- while a child
        // did not answer feasibly: infeasible without an installable
        // certificate (no_certificate), a cut pf_ValidateCut rejected
        // (rejected_cut), or a cut marked not-a-certificate
        // (invalid_certificate). A round that installed anything, and a round
        // in which every child answered feasibly, are untouched; convergence
        // and the stall below keep their own rules.
        if (anyChildNotFeasible && installedThisRound == 0)
        {
            outcome.status = pf_SolveStatus::Error;
            std::ostringstream cause;
            cause << pf_ErrorCodes::BendersNoProgress << ": round " << iterCount << ": child '"
                  << stuckChild << "' " << stuckWhat << "; "
                  << stuckMeasure << ". The next round would be this round again, so the"
                     " campaign ends here rather than at the iteration limit. reason="
                  << stuckReason;
            outcome.diagnostics.push_back(cause.str());
            outcome.causeCode = pf_ErrorCodes::BendersNoProgress;
            outcome.causeDetail = cause.str();
            break;
        }

        // A NEGATIVE GAP IS AN INVARIANT VIOLATION, NEVER A
        // CONVERGENCE. LB is a relaxation's value and UB a feasible point's
        // cost, so UB below LB means one of them is not what it claims. One way
        // a correct loop gets here is an epigraph floor that binds above
        // the recourse theta stands for: theta cannot follow a negative total
        // down, so LB carries the floor while the incumbent carries the real
        // recourse. The signed test below alone would read that as
        // `gap <= tolerance` and declare Optimal (neg-ben: optimal -1.0 against -5). The campaign
        // ends Error with ONE named cause; the gap stays signed in the outcome.
        if (gap < -m_Config.convergenceTolerance)
        {
            outcome.status = pf_SolveStatus::Error;
            std::ostringstream cause;
            cause << pf_ErrorCodes::BendersNegativeGap << ": round " << iterCount
                  << " has the upper bound " << upperBound << " BELOW the lower bound "
                  << lowerBound << " (gap " << gap << ", tolerance "
                  << m_Config.convergenceTolerance << "); theta=" << thetaValue
                  << ", theta's lower bound=";
            if (m_ThetaFloorAsAuthored == -std::numeric_limits<double>::infinity())
                cause << "none";
            else
                cause << m_ThetaFloorAsAuthored;
            cause << ". A floor on the epigraph above the children's total recourse binds"
                     " silently and is one way a correct loop reaches this: give pf_theta"
                     " a lower bound at or below the sum of the children's lowest recourse"
                     " costs (pf_App --dry-run --deep proves one).";
            outcome.diagnostics.push_back(cause.str());
            outcome.causeCode = pf_ErrorCodes::BendersNegativeGap;
            outcome.causeDetail = cause.str();
            break;
        }

        // CONVERGENCE: a full round that added nothing anywhere AND whose
        // aggregate recourse theta already covers (the install test's own
        // quantity). With every child answered and feasible each sent its cut,
        // so the aggregate is formed and "nothing installed" already
        // means shortfall <= tolerance; the test says so rather than relying on
        // it. The gap it implies is c_theta x shortfall at this round's
        // incumbent -- closed at c_theta = 1, and never negative (the
        // negative-gap test above).
        if (installedThisRound == 0
            && shortfall <= m_Config.convergenceTolerance
            && everyChildAnswered
            && everyChildFeasible)
        {
            // THE WORD RESTS ON THE BOUND. The round converged on its epigraph. The campaign is proven where the gap,
            // with what the bound can be off by added to it (bound_error_at_most), lies within the loop's tolerance at
            // the epigraph's weight -- the published gap is the epigraph's weight times the loop's one quantity; beyond
            // it the incumbent stands as feasible, not proven, and the figure is named.
            const double provenWithin = m_Config.convergenceTolerance
                * std::max(1.0, std::fabs(m_Solver->getObjCoefficients()[m_ThetaColumn]));
            if (gap + boundErrorAtMost <= provenWithin)
            {
                outcome.status = pf_SolveStatus::Optimal;
            }
            else
            {
                outcome.status = pf_SolveStatus::Feasible;
                std::ostringstream unproven;
                unproven << std::setprecision(17) << "The resource loop converged on its epigraph, but its bound is not"
                            " proven within the tolerance: gap " << gap << " plus bound_error_at_most=" << boundErrorAtMost
                         << " exceeds " << provenWithin << ". The incumbent is feasible but not proven optimal.";
                outcome.diagnostics.push_back(unproven.str());
            }
            break;
        }

        // A round in which nothing is installed while theta is still short of
        // the recourse is a stall, and it must not loop forever: nothing in the
        // next round would differ. By the same arithmetic as the two tests
        // above it is reachable only when no aggregate is formed -- a child
        // that answered no_cut, which no child of this build does --
        // so it is kept as the loop's defensive terminal, not a path.
        if (installedThisRound == 0 && everyChildAnswered && everyChildFeasible)
        {
            outcome.status = pf_SolveStatus::Feasible;
            outcome.diagnostics.push_back(
                "The resource loop stalled: a full round added no cut while the bounds "
                "were still apart. The incumbent is feasible but not proven optimal.");
            break;
        }
    }

    // NO INCUMBENT IS NOT A CLOSED GAP. An upper bound exists only when some
    // round had every child answered and every one feasible; on the
    // iteration-limit, time-limit and halted exits there may never have been
    // one. Collapsing the missing bound to 0.0 published gap 0.0, upperBound
    // 0.0 and the master RELAXATION's lower bound as objectiveValue -- which
    // this header documents as "the incumbent's true cost" -- so a consumer
    // read a converged solve at a value the problem has no feasible point for,
    // and 0.0 is a legal objective rather than a sentinel. The honest values
    // are the ones the loop itself carries and the cut log already prints as
    // "inf". Where they must reach a wire, pf_Results_Types.cpp's
    // finiteOrZero() is the single place that decides what JSON does with an
    // infinity, and the status field carries the meaning there.
    outcome.lowerBound     = lowerBound;
    outcome.upperBound     = upperBound;
    outcome.objectiveValue = upperBound;
    outcome.gap            = upperBound - lowerBound;
    outcome.primalValues = incumbent;

    if (outcome.status == pf_SolveStatus::Unknown)
    {
        outcome.status = pf_SolveStatus::Error;
    }

    // WHAT THE CERTIFICATE READS AFTER THIS RETURNS. The container already
    // holds the converged master -- the LP plus every installed cut, in its
    // solved state, because rows are added only inside installCut() and the
    // loop exits immediately after the bounds test with no solve behind it.
    // These two scalars are the part that is NOT in the container: how the
    // campaign ended, and the master objective it ended on. certify() refuses
    // on anything but Optimal or Infeasible, so recording every status here is
    // what makes that refusal possible rather than an assumption.
    m_LastStatus = outcome.status;
    m_LastMasterObjective = lowerBound;
    m_LastIncumbentObjective = upperBound;
    return pf_Status::success();
}
