//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// THE CHILD-MASTER-SIDE CERTIFICATE, proven in isolation.
//
// pf_BendersCuts_Tests proves the cut ARITHMETIC. pf_BendersMaster_Tests
// proves the LOOP. This proves the object those two make possible and neither
// contains: that a CONVERGED CONTINUOUS Benders master can answer a Benders
// PARENT with a valid cut of its own -- and that an INTEGER one cannot, and is
// refused rather than believed.
//
// There is no constellation here and no document. The root master, the child
// master and the two recourse leaves are all in this process, and the only
// thing under test is whether pf_BendersMaster::certify() produces a valid
// global underestimator of the child master's value function.
//
// ---------------------------------------------------------------------------
// THE INSTANCE (BOO-SIZE's, verbatim; its three monolith optima, computed
// with cbc, are 2.5, 4.0 and 4.0)
// ---------------------------------------------------------------------------
//
//   ROOT   (Benders):  min 3 g1 + pf_theta        g1 in [0,1] real, or binary
//                      g1 <= 1 ; pf_theta >= 0
//
//   MID    (Benders master over the leaves; g1 arrives PINNED from the root):
//                      min 8 x2 + 1 x3 + pf_theta
//                      x1 + x2 + x3 <= 1
//                      x1 <= 1 ; x2 <= 1 ; x3 <= 1        (ROWS, see below)
//                      x2 + x3 - g1 == 0                  (the parent's column)
//                      g2 - x3 == 0                       (leaf B's column)
//                      pf_theta >= 0
//
//   LEAF A (couples on g1):  min xa   s.t.  xa + 3 g1 >= 2 ,  xa <= 1
//   LEAF B (couples on g2):  min xb   s.t.  xb + 2 g2 >= 1 ,  xb <= 1
//
// BY HAND, and the whole point of the instance is that this function has a
// PROPER INTERVAL DOMAIN and TWO KINKS, so a certificate that is merely a
// constant, or that is tight only by accident, fails the assertions:
//
//   z_mid(y) = y + max(0, 2 - 3y) + max(0, 1 - 2y)   on [1/3, 1]
//            = +infinity                             below 1/3 (leaf A cannot be served)
//
//   root, g1 continuous : min 3y + z_mid(y) = 2.5 at y = 0.5
//   root, g1 binary     :                     4.0 at y = 1
//
// z_mid is never asserted from that formula alone: trueZMid() below solves the
// child subtree as one LP in process, and the grid checks run against THAT.
//
// THE CAPS ARE ROWS AND NOT BOUNDS, DELIBERATELY. The recourse-cost identity
// (rhs - (u'B).y-hat == the converged master objective) holds exactly when
// every non-linking column sits at lower bound 0 with no finite active upper
// bound -- otherwise the reduced-cost term the linking system does not carry
// is nonzero. It is the same fixture discipline the resource LEAF already
// lives under, and the corpus already writes caps as rows for it.
//
// ---------------------------------------------------------------------------
// THE INTEGER TWIN, AND WHY IT MUST STAY REFUSED FOREVER
// ---------------------------------------------------------------------------
//
// The same instance with the mid's option columns declared BINARY. Then
// x2 + x3 == g1 with x binary forces the linking column to an integer VALUE,
// the mid's value function becomes a MIP value function, and its monolith
// optimum is 4.0 -- while its LP relaxation is 2.5.
//
// A MIP master's multipliers do not certify it. They certify the RELAXATION,
// which lies strictly below, so a cut built from them can exclude the true
// optimum. testIntegerTwinWouldGiveTheParentAWrongOptimum() below measures
// exactly that: with the recourse-cost identity PASSING on every cut, a parent
// fed relaxation multipliers reports `optimal` at a number far under the
// monolith's 4.0. That is why the identity check cannot be the guard and
// canCertify() must be, and it is why the integer fixture exists: not as a
// case waiting to be supported, but as the permanent proof of a refusal.

#include "pf_BendersCuts.h"
#include "pf_BendersMaster.h"

#include <coin/OsiClpSolverInterface.hpp>
#include <coin/CoinPackedMatrix.hpp>
#include <coin/CoinPackedVector.hpp>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <map>
#include <string>
#include <vector>

namespace
{

int g_Failures = 0;

void check(bool condition, const std::string& what)
{
    if (!condition)
    {
        std::printf("FAIL: %s\n", what.c_str());
        ++g_Failures;
    }
    else
    {
        std::printf("PASS: %s\n", what.c_str());
    }
}

void checkNear(double actual, double expected, double tolerance, const std::string& what)
{
    if (!(std::fabs(actual - expected) <= tolerance))
    {
        std::printf("FAIL: %s (expected %.12g, got %.12g)\n", what.c_str(), expected, actual);
        ++g_Failures;
    }
    else
    {
        std::printf("PASS: %s (%.12g)\n", what.c_str(), actual);
    }
}

const double kInf = 1.0e30;
const double kInfinity = std::numeric_limits<double>::infinity();

// The mid's columns, in the order every builder below uses.
enum { C_G1 = 0, C_X1 = 1, C_X2 = 2, C_X3 = 3, C_G2 = 4, C_THETA = 5, C_MID_COLS = 6 };

//----------------------------------------------------------------------
// THE MID MASTER, as a file the loop can load.
//
// `integerOptions` is the twin: x1, x2, x3 and g2 declared integer. g1 stays
// continuous because the PARENT pins it by equal bounds and a fractional
// allocation onto an integer column would be inconsistent before the guard
// ever ran -- the twin's integrality is in the columns that DETERMINE g1,
// which is what makes its value function a MIP value function. canCertify() refuses on
// ANY integer column and not only on a linking one, for exactly that reason.
//----------------------------------------------------------------------
std::string writeMidMaster(const char* path, bool integerOptions)
{
    OsiClpSolverInterface builder;

    CoinPackedMatrix matrix(false, 0, 0);
    matrix.setDimensions(0, C_MID_COLS);
    { CoinPackedVector r; r.insert(C_X1, 1.0); r.insert(C_X2, 1.0); r.insert(C_X3, 1.0);
      matrix.appendRow(r); }                                     // mid_pick   <= 1
    { CoinPackedVector r; r.insert(C_X1, 1.0); matrix.appendRow(r); }   // x1_cap <= 1
    { CoinPackedVector r; r.insert(C_X2, 1.0); matrix.appendRow(r); }   // x2_cap <= 1
    { CoinPackedVector r; r.insert(C_X3, 1.0); matrix.appendRow(r); }   // x3_cap <= 1
    { CoinPackedVector r; r.insert(C_X2, 1.0); r.insert(C_X3, 1.0); r.insert(C_G1, -1.0);
      matrix.appendRow(r); }                                     // link_g1 == 0
    { CoinPackedVector r; r.insert(C_G2, 1.0); r.insert(C_X3, -1.0);
      matrix.appendRow(r); }                                     // link_g2 == 0
    { CoinPackedVector r; r.insert(C_THETA, 1.0); matrix.appendRow(r); } // theta_floor >= 0

    const double columnLower[C_MID_COLS] = { 0.0, 0.0, 0.0, 0.0, 0.0, 0.0 };
    const double columnUpper[C_MID_COLS] = { kInf, kInf, kInf, kInf, kInf, kInf };
    const double objective[C_MID_COLS]   = { 0.0, 0.0, 8.0, 1.0, 0.0, 1.0 };
    const double rowLower[7] = { -kInf, -kInf, -kInf, -kInf, 0.0, 0.0, 0.0 };
    const double rowUpper[7] = {   1.0,   1.0,   1.0,   1.0, 0.0, 0.0, kInf };

    builder.loadProblem(matrix, columnLower, columnUpper, objective, rowLower, rowUpper);
    builder.setObjSense(1.0);
    builder.setIntParam(OsiNameDiscipline, 1);
    builder.setColName(C_G1, "g1");
    builder.setColName(C_X1, "x1");
    builder.setColName(C_X2, "x2");
    builder.setColName(C_X3, "x3");
    builder.setColName(C_G2, "g2");
    builder.setColName(C_THETA, "pf_theta");
    builder.setRowName(0, "mid_pick");
    builder.setRowName(1, "x1_cap");
    builder.setRowName(2, "x2_cap");
    builder.setRowName(3, "x3_cap");
    builder.setRowName(4, "link_g1");
    builder.setRowName(5, "link_g2");
    builder.setRowName(6, "theta_floor");

    if (integerOptions)
    {
        builder.setInteger(C_X1);
        builder.setInteger(C_X2);
        builder.setInteger(C_X3);
        builder.setInteger(C_G2);
    }

    builder.writeMps(path, "mps", 0.0);
    return std::string(path) + ".mps";
}

/** The root master: min 3 g1 + pf_theta, g1 real in [0,1] or binary. */
std::string writeRootMaster(const char* path, bool binaryLink)
{
    OsiClpSolverInterface builder;

    CoinPackedMatrix matrix(false, 0, 0);
    matrix.setDimensions(0, 2);                                  // g1, pf_theta
    { CoinPackedVector r; r.insert(0, 1.0); matrix.appendRow(r); }   // g1_cap <= 1
    { CoinPackedVector r; r.insert(1, 1.0); matrix.appendRow(r); }   // theta_floor >= 0

    const double columnLower[2] = { 0.0, 0.0 };
    const double columnUpper[2] = { 1.0, kInf };
    const double objective[2]   = { 3.0, 1.0 };
    const double rowLower[2]    = { -kInf, 0.0 };
    const double rowUpper[2]    = {   1.0, kInf };

    builder.loadProblem(matrix, columnLower, columnUpper, objective, rowLower, rowUpper);
    builder.setObjSense(1.0);
    builder.setIntParam(OsiNameDiscipline, 1);
    builder.setColName(0, "g1");
    builder.setColName(1, "pf_theta");
    builder.setRowName(0, "g1_cap");
    builder.setRowName(1, "theta_floor");
    if (binaryLink) builder.setInteger(0);

    builder.writeMps(path, "mps", 0.0);
    return std::string(path) + ".mps";
}

//----------------------------------------------------------------------
// One recourse leaf, answered exactly as pf_SubprobService answers: build the
// linking system, pin by allocation, solve, extract a ray or the duals, hand
// back a pf_CutPayload. This is a copy of pf_BendersMaster_Tests' Robot with
// this instance's numbers, and it is deliberately a copy: what is under test
// here is the MASTER-side certificate, and the leaf side must be the known-good
// one rather than a shared helper that could drift.
//----------------------------------------------------------------------
class RecourseLeaf
{
public:
    RecourseLeaf(const std::string& ownName, const std::string& linkName,
                 double gain, double need, double cap)
    {
        CoinPackedMatrix matrix(false, 0, 0);
        matrix.setDimensions(0, 2);                              // own, link
        { CoinPackedVector r; r.insert(0, 1.0); r.insert(1, gain); matrix.appendRow(r); }
        { CoinPackedVector r; r.insert(0, 1.0); matrix.appendRow(r); }

        const double columnLower[2] = { 0.0, 0.0 };
        const double columnUpper[2] = { kInf, kInf };
        const double objective[2]   = { 1.0, 0.0 };
        const double rowLower[2]    = { need, -kInf };
        const double rowUpper[2]    = { kInf,   cap };

        m_Solver.loadProblem(matrix, columnLower, columnUpper, objective, rowLower, rowUpper);
        m_Solver.setObjSense(1.0);
        m_Solver.messageHandler()->setLogLevel(0);

        m_NameToColumn[ownName] = 0;
        m_NameToColumn[linkName] = 1;
        m_LinkingNames.push_back(linkName);

        pf_BuildLinkingSystem(m_Solver, m_LinkingNames, m_NameToColumn, m_System, m_RowSense);
    }

    bool answer(const pf_AllocationPayload& allocation,
                pf_CutPayload& payload, bool& feasible, double& quality)
    {
        std::vector<pf_SavedColumnBound> saved;
        if (!pf_FixVariablesByAllocation(m_Solver, allocation, m_NameToColumn, saved))
        {
            return false;
        }

        if (m_Solved) m_Solver.resolve(); else { m_Solver.initialSolve(); m_Solved = true; }

        bool ok = true;
        if (m_Solver.isProvenPrimalInfeasible())
        {
            feasible = false;
            std::vector<double> ray;
            pf_Cut cut;
            pf_RayOrientation orientation;
            // As the service's leaf does: oriented by what it certifies, constructed where the ray certifies
            // nothing, and stamped.
            if (pf_FarkasRayFromSolver(m_Solver, m_RowSense, ray)
                && pf_MakeCertifiedFeasibilityCut(m_Solver, m_System, ray, m_RowSense, allocation, cut, orientation))
            {
                payload = pf_CutPayload();
                payload.kind = pf_CutKind::Feasibility;
                payload.cut = cut;
                pf_StampCertificate(payload, orientation);
                quality = pf_CutViolationAt(cut, allocation);
            }
            else ok = false;
        }
        else if (m_Solver.isProvenOptimal())
        {
            feasible = true;
            quality = m_Solver.getObjValue();
            std::vector<double> duals;
            if (pf_RowDualsFromSolver(m_Solver, m_RowSense, duals))
            {
                if (!pf_MakeOptimalityCut(m_System, duals, m_Solver.getObjValue(), payload))
                {
                    ok = false;
                }
                // The leaf NEVER skips against the master's epigraph, which stands for the TOTAL of
                // every child's recourse: this double sends its cut every round it solves to
                // optimality, as the service does, and the master's aggregate -- formed only when
                // every child gave its term -- decides.
            }
            else ok = false;
        }
        else ok = false;

        pf_RestoreColumnBounds(m_Solver, saved);
        return ok;
    }

private:
    OsiClpSolverInterface m_Solver;
    std::map<std::string, int> m_NameToColumn;
    std::vector<std::string> m_LinkingNames;
    pf_LinkingSystem m_System;
    std::vector<char> m_RowSense;
    bool m_Solved = false;
};

/** One allocation naming one column. */
pf_AllocationPayload allocationOf(const std::string& name, double value, double thetaUpper)
{
    pf_AllocationPayload allocation;
    pf_AllocationValue entry;
    entry.name = name;
    entry.value = value;
    allocation.values.push_back(entry);
    if (thetaUpper < kInf)
    {
        allocation.hasThetaUpperBound = true;
        allocation.thetaUpperBound = thetaUpper;
    }
    return allocation;
}

//----------------------------------------------------------------------
// THE CHILD SUBTREE AS ONE LP -- the in-process monolith the grid checks run
// against, so no claim below rests on the hand formula in the header.
//
// Columns: the mid's six, plus xa and xb. g1 is pinned to `y` by equal bounds.
// Returns +infinity when the subtree cannot serve that allocation.
//----------------------------------------------------------------------
double trueZMid(double y, bool integerOptions)
{
    const int XA = C_MID_COLS;
    const int XB = C_MID_COLS + 1;
    const int cols = C_MID_COLS + 2;

    OsiClpSolverInterface solver;
    CoinPackedMatrix matrix(false, 0, 0);
    matrix.setDimensions(0, cols);
    { CoinPackedVector r; r.insert(C_X1, 1.0); r.insert(C_X2, 1.0); r.insert(C_X3, 1.0);
      matrix.appendRow(r); }
    { CoinPackedVector r; r.insert(C_X1, 1.0); matrix.appendRow(r); }
    { CoinPackedVector r; r.insert(C_X2, 1.0); matrix.appendRow(r); }
    { CoinPackedVector r; r.insert(C_X3, 1.0); matrix.appendRow(r); }
    { CoinPackedVector r; r.insert(C_X2, 1.0); r.insert(C_X3, 1.0); r.insert(C_G1, -1.0);
      matrix.appendRow(r); }
    { CoinPackedVector r; r.insert(C_G2, 1.0); r.insert(C_X3, -1.0); matrix.appendRow(r); }
    { CoinPackedVector r; r.insert(XA, 1.0); r.insert(C_G1, 3.0); matrix.appendRow(r); }
    { CoinPackedVector r; r.insert(XA, 1.0); matrix.appendRow(r); }
    { CoinPackedVector r; r.insert(XB, 1.0); r.insert(C_G2, 2.0); matrix.appendRow(r); }
    { CoinPackedVector r; r.insert(XB, 1.0); matrix.appendRow(r); }

    std::vector<double> columnLower(cols, 0.0);
    std::vector<double> columnUpper(cols, kInf);
    std::vector<double> objective(cols, 0.0);
    objective[C_X2] = 8.0;
    objective[C_X3] = 1.0;
    objective[XA] = 1.0;
    objective[XB] = 1.0;
    columnLower[C_G1] = y;
    columnUpper[C_G1] = y;

    const double rowLower[10] = { -kInf, -kInf, -kInf, -kInf, 0.0, 0.0, 2.0, -kInf, 1.0, -kInf };
    const double rowUpper[10] = {   1.0,   1.0,   1.0,   1.0, 0.0, 0.0, kInf,  1.0, kInf,  1.0 };

    solver.loadProblem(matrix, &columnLower[0], &columnUpper[0], &objective[0],
                       rowLower, rowUpper);
    solver.setObjSense(1.0);
    solver.messageHandler()->setLogLevel(0);
    if (integerOptions)
    {
        solver.setInteger(C_X1); solver.setInteger(C_X2);
        solver.setInteger(C_X3); solver.setInteger(C_G2);
        solver.initialSolve();
        solver.branchAndBound();
    }
    else
    {
        solver.initialSolve();
    }
    if (!solver.isProvenOptimal()) return kInfinity;
    return solver.getObjValue();
}

//----------------------------------------------------------------------
// THE CHILD MASTER, run and certified exactly as a mid would run and certify:
// a FRESH master per allocation (the campaign is built per event by design),
// the parent's allocation pinned BEFORE the first round, the loop run to
// convergence, and then certify().
//----------------------------------------------------------------------
struct MidResult
{
    bool certified = false;
    std::string refusal;                 // set when certify() refused
    pf_CutPayload payload;
    bool feasible = false;
    double quality = 0.0;
    pf_SolveStatus midStatus = pf_SolveStatus::Unknown;
    double midObjective = 0.0;
    double midIncumbent = 0.0;           // the campaign's upper bound: its incumbent's objective
    int midRounds = 0;
    // The campaign's cause, so T3 reads it off this run.
    std::string causeCode;
    std::string causeDetail;
};

// leafCostAbove: leaf A reports its recourse cost that much ABOVE the value its own cut states at the allocation
// (an engine's objective and its duals agree only to a tolerance, and a mid cannot tell which is the truth).
MidResult runMidAndCertify(const std::string& midMpsPath,
                           const std::string& midEngine,
                           const pf_AllocationPayload& fromParent,
                           double leafCostAbove = 0.0)
{
    MidResult result;

    pf_BendersConfig config;
    config.masterMpsPath = midMpsPath;
    config.engine = midEngine;
    config.convergenceTolerance = 1.0e-6;
    config.iterationLimit = 0;           // converged, no round cap

    pf_BendersChild leafA;
    leafA.index = 0; leafA.nodeId = "leaf_a";
    leafA.couplingNames.push_back("g1");
    pf_BendersChild leafB;
    leafB.index = 1; leafB.nodeId = "leaf_b";
    leafB.couplingNames.push_back("g2");
    config.children.push_back(leafA);
    config.children.push_back(leafB);

    pf_BendersMaster mid;
    if (!mid.setup(config))
    {
        result.refusal = "the child master did not set up";
        return result;
    }

    if (!mid.fixParentAllocation(fromParent))
    {
        result.refusal = "the parent allocation could not be fixed";
        return result;
    }

    RecourseLeaf a("xa", "g1", 3.0, 2.0, 1.0);
    RecourseLeaf b("xb", "g2", 2.0, 1.0, 1.0);
    std::vector<pf_AllocationPayload> pending(2);

    pf_BendersOutcome outcome;
    const pf_Status ran = mid.run(
        [&pending](const pf_BendersChild& child, unsigned long,
                   const pf_AllocationPayload& allocation) -> bool
        { pending[static_cast<std::size_t>(child.index)] = allocation; return true; },
        [&a, &b, &pending, leafCostAbove](unsigned long, std::vector<pf_BendersResponse>& responses) -> bool
        {
            responses.clear();
            for (int index = 0; index < 2; ++index)
            {
                pf_BendersResponse response;
                response.childIndex = index;
                RecourseLeaf& leaf = (index == 0) ? a : b;
                response.answered = leaf.answer(pending[static_cast<std::size_t>(index)],
                                                response.payload,
                                                response.subproblemFeasible,
                                                response.qualityMetric);
                if (index == 0 && leafCostAbove != 0.0 && response.answered && response.subproblemFeasible
                    && response.payload.hasRecourseCost)
                {
                    response.payload.recourseCost += leafCostAbove;
                    response.qualityMetric += leafCostAbove;
                }
                responses.push_back(response);
            }
            return true;
        },
        []() {},
        [](const std::string&) {},
        outcome);

    result.midStatus = outcome.status;
    result.midObjective = outcome.lowerBound;
    result.midIncumbent = outcome.upperBound;
    result.midRounds = outcome.iterations;
    // Copied before the early return, so a failed
    // campaign carries its cause too.
    result.causeCode = outcome.causeCode;
    result.causeDetail = outcome.causeDetail;
    if (!ran)
    {
        result.refusal = "the child master's campaign failed";
        mid.restoreParentAllocation();
        return result;
    }

    std::vector<std::string> parentLinking;
    parentLinking.push_back("g1");

    const pf_Status certified =
        mid.certify(parentLinking, result.payload, result.feasible, result.quality);
    result.certified = static_cast<bool>(certified);
    if (!certified && certified.error().has_value())
    {
        result.refusal = certified.error()->message;
    }

    mid.restoreParentAllocation();
    return result;
}

//----------------------------------------------------------------------
// The parent side, UNCHANGED. A plain pf_BendersMaster whose single child's
// collector runs the recipe above -- so what this measures is that a root
// needed nothing new to consume a mid's certificate.
//----------------------------------------------------------------------
struct RootRun
{
    pf_BendersOutcome outcome;
    double g1 = 0.0;
    int certificatesRefused = 0;
};

typedef bool (*ChildAnswerFn)(const pf_AllocationPayload&, pf_CutPayload&, bool&, double&);

template <typename Answerer>
RootRun runRoot(const std::string& rootMpsPath, const std::string& rootEngine,
                Answerer& answerer)
{
    RootRun run;

    pf_BendersConfig config;
    config.masterMpsPath = rootMpsPath;
    config.engine = rootEngine;
    config.convergenceTolerance = 1.0e-6;
    config.iterationLimit = 60;

    pf_BendersChild mid;
    mid.index = 0; mid.nodeId = "mid";
    mid.couplingNames.push_back("g1");
    config.children.push_back(mid);

    pf_BendersMaster root;
    if (!root.setup(config))
    {
        check(false, "the root master sets up");
        return run;
    }

    pf_AllocationPayload pending;
    root.run(
        [&pending](const pf_BendersChild&, unsigned long,
                   const pf_AllocationPayload& allocation) -> bool
        { pending = allocation; return true; },
        [&pending, &answerer, &run](unsigned long,
                                    std::vector<pf_BendersResponse>& responses) -> bool
        {
            responses.clear();
            pf_BendersResponse response;
            response.childIndex = 0;
            response.answered = answerer(pending, response.payload,
                                         response.subproblemFeasible,
                                         response.qualityMetric);
            if (!response.answered) ++run.certificatesRefused;
            responses.push_back(response);
            return true;
        },
        []() {},
        [](const std::string&) {},
        run.outcome);

    for (std::size_t i = 0U; i < run.outcome.primalValues.size(); ++i)
    {
        if (run.outcome.primalValues[i].name == "g1")
        {
            run.g1 = run.outcome.primalValues[i].value;
        }
    }
    return run;
}

/** The mid child as the root's collector sees it: certify, then the epigraph skip. */
class CertifyingMid
{
public:
    CertifyingMid(const std::string& mpsPath, const std::string& engine, double leafCostAbove = 0.0)
        : m_MpsPath(mpsPath), m_Engine(engine), m_LeafCostAbove(leafCostAbove) {}

    bool operator()(const pf_AllocationPayload& allocation, pf_CutPayload& payload,
                    bool& feasible, double& quality)
    {
        const MidResult result = runMidAndCertify(m_MpsPath, m_Engine, allocation, m_LeafCostAbove);
        if (!result.certified)
        {
            m_LastRefusal = result.refusal;
            ++m_Refusals;
            return false;
        }
        payload = result.payload;
        feasible = result.feasible;
        quality = result.quality;

        // The same skip a leaf makes: a cut the master's current epigraph bound
        // already satisfies is not sent, which is what makes "no cut anywhere"
        // a reachable terminating condition.
        if (feasible && allocation.hasThetaUpperBound
            && quality <= allocation.thetaUpperBound + 1.0e-9)
        {
            payload = pf_CutPayload();
        }
        return true;
    }

    int refusals() const { return m_Refusals; }
    const std::string& lastRefusal() const { return m_LastRefusal; }

private:
    std::string m_MpsPath;
    std::string m_Engine;
    double m_LeafCostAbove = 0.0;   // what leaf A's reported cost stands above its row by (the mid's own gap)
    int m_Refusals = 0;
    std::string m_LastRefusal;
};

} // namespace

//*****************************************************************
//*  T1 -- the certificate is a VALID, TIGHT global underestimator *
//*****************************************************************

namespace
{

void testContinuousCertificateIsValidAndTight()
{
    std::printf("\n=== T1a: the continuous child master's certificate, checked against the "
                "in-process monolith\n");
    const std::string midMps = writeMidMaster("pf_bob_mid_cont", false);

    // The allocations the root actually visits, plus the two ends of the domain.
    const double points[] = { 0.0, 1.0 / 3.0, 0.5, 0.6, 0.75, 1.0 };
    // The grid the certificate must underestimate EVERYWHERE.
    const double grid[] = { 0.0, 0.2, 1.0 / 3.0, 0.4, 0.5, 0.6, 2.0 / 3.0, 0.8, 1.0 };

    for (std::size_t p = 0U; p < sizeof(points) / sizeof(points[0]); ++p)
    {
        const double yHat = points[p];
        const pf_AllocationPayload allocation = allocationOf("g1", yHat, kInf);
        const MidResult result = runMidAndCertify(midMps, "clp", allocation);

        char what[256];
        std::snprintf(what, sizeof(what),
                      "the child master certifies at y-hat = %.6g (rounds %d, status %s)",
                      yHat, result.midRounds, pf_SolveStatusToString(result.midStatus));
        check(result.certified, what);
        if (!result.certified)
        {
            std::printf("      refusal: %s\n", result.refusal.c_str());
            continue;
        }

        const double zHat = trueZMid(yHat, false);

        if (result.payload.kind == pf_CutKind::Feasibility)
        {
            // The domain's own boundary, relayed one level up. It must cut off
            // y-hat and must NOT cut off any point the subtree can serve.
            std::snprintf(what, sizeof(what),
                          "y-hat = %.6g is genuinely unserveable (the monolith says so)", yHat);
            check(zHat == kInfinity, what);

            std::snprintf(what, sizeof(what),
                          "the feasibility certificate from y-hat = %.6g CUTS OFF y-hat", yHat);
            check(pf_CutSlackAt(result.payload.cut, allocation) < -1.0e-9, what);

            bool separates = true;
            for (std::size_t g = 0U; g < sizeof(grid) / sizeof(grid[0]); ++g)
            {
                if (trueZMid(grid[g], false) == kInfinity) continue;
                const pf_AllocationPayload probe = allocationOf("g1", grid[g], kInf);
                if (pf_CutSlackAt(result.payload.cut, probe) < -1.0e-7) separates = false;
            }
            std::snprintf(what, sizeof(what),
                          "the feasibility certificate from y-hat = %.6g excludes NO serveable "
                          "point on the grid", yHat);
            check(separates, what);
            continue;
        }

        // An optimality certificate: theta >= rhs - (coeffs . y), i.e. the cut
        // asserts theta >= -slack(y). Validity is z(y) >= -slack(y) EVERYWHERE;
        // tightness is equality at y-hat.
        std::snprintf(what, sizeof(what),
                      "the certificate at y-hat = %.6g is an OPTIMALITY cut carrying the "
                      "recourse cost", yHat);
        check(result.payload.kind == pf_CutKind::Optimality
              && result.payload.hasRecourseCost, what);

        std::snprintf(what, sizeof(what),
                      "its recourse cost is the monolith's z_mid(%.6g)", yHat);
        checkNear(result.payload.recourseCost, zHat, 1.0e-6, what);

        std::snprintf(what, sizeof(what),
                      "its reported quality is the same value (what the parent's upper bound "
                      "adds up) at y-hat = %.6g", yHat);
        checkNear(result.quality, zHat, 1.0e-6, what);

        double worstViolation = 0.0;
        for (std::size_t g = 0U; g < sizeof(grid) / sizeof(grid[0]); ++g)
        {
            const double z = trueZMid(grid[g], false);
            if (z == kInfinity) continue;             // nothing to underestimate
            const pf_AllocationPayload probe = allocationOf("g1", grid[g], kInf);
            const double asserted = -pf_CutSlackAt(result.payload.cut, probe);
            const double violation = asserted - z;    // > 0 means the cut OVERestimates
            if (violation > worstViolation) worstViolation = violation;
        }
        std::snprintf(what, sizeof(what),
                      "the certificate from y-hat = %.6g is a VALID GLOBAL UNDERESTIMATOR of "
                      "z_mid over the grid (worst violation %.3g)", yHat, worstViolation);
        check(worstViolation <= 1.0e-7, what);

        const double assertedAtYHat = -pf_CutSlackAt(result.payload.cut, allocation);
        std::snprintf(what, sizeof(what),
                      "and it is TIGHT at y-hat = %.6g", yHat);
        checkNear(assertedAtYHat, zHat, 1.0e-6, what);
    }
}

//*****************************************************************
//*  T1b/T2 -- the parent reaches the MONOLITH optimum             *
//*****************************************************************

void testContinuousRootReachesTheMonolithOptimum()
{
    std::printf("\n=== T1b: a CONTINUOUS root over the continuous child master -- "
                "monolith oracle 2.5 at g1 = 0.5\n");
    const std::string midMps = writeMidMaster("pf_bob_mid_cont_root", false);
    const std::string rootMps = writeRootMaster("pf_bob_root_cont", false);

    CertifyingMid mid(midMps, "clp");
    const RootRun run = runRoot(rootMps, "clp", mid);

    check(run.outcome.status == pf_SolveStatus::Optimal,
          std::string("the root proves optimality (status was ")
              + pf_SolveStatusToString(run.outcome.status) + ")");
    checkNear(run.outcome.objectiveValue, 2.5, 5.0e-3,
              "the root reaches the cbc monolith optimum 2.5");
    checkNear(run.g1, 0.5, 5.0e-3, "the root's incumbent g1 is the monolith's 0.5");
    check(run.outcome.feasibilityCuts >= 1,
          "a FEASIBILITY certificate reached the root (the child master's own domain "
          "boundary, relayed from its Farkas ray)");
    check(run.outcome.optimalityCuts >= 1,
          "an OPTIMALITY certificate reached the root (the child master's value, from "
          "its converged row duals)");
    check(mid.refusals() == 0, "no certificate was refused on the continuous instance");
}

void testBinaryRootReachesTheMonolithOptimum()
{
    std::printf("\n=== T2: a BINARY root (cbc) over the continuous child master -- "
                "monolith oracle 4.0 at g1 = 1\n");
    const std::string midMps = writeMidMaster("pf_bob_mid_binroot", false);
    const std::string rootMps = writeRootMaster("pf_bob_root_bin", true);

    CertifyingMid mid(midMps, "clp");
    const RootRun run = runRoot(rootMps, "cbc", mid);

    check(run.outcome.status == pf_SolveStatus::Optimal,
          std::string("the root proves optimality (status was ")
              + pf_SolveStatusToString(run.outcome.status) + ")");
    checkNear(run.outcome.objectiveValue, 4.0, 5.0e-3,
              "the root reaches the cbc monolith optimum 4.0");
    checkNear(run.g1, 1.0, 5.0e-3, "the root's incumbent g1 is the monolith's 1");
    check(mid.refusals() == 0,
          "INTEGRALITY AT THE PARENT IS NEVER THE PROBLEM: only the CHILD master's "
          "model is refused, and this root is a MIP");
}

//*****************************************************************
//*  T3 -- the integer twin FAILS CLOSED                           *
//*****************************************************************

void testIntegerTwinRefusesToCertify()
{
    std::printf("\n=== T3: the INTEGER-linked twin refuses to certify\n");
    const std::string midMps = writeMidMaster("pf_bob_mid_int", true);

    // THE d2-ben-clp-clp TRAP, deliberately: the binding says `clp`, so the
    // master's LP branch runs -- on the relaxation. A RELAXATION IS NEVER
    // `optimal`. The round whose relaxation
    // comes back fractional on an integer column ends the campaign in error,
    // engine.master_relaxation, and the campaign never converges on it.
    const pf_AllocationPayload allocation = allocationOf("g1", 0.5, kInf);
    const MidResult result = runMidAndCertify(midMps, "clp", allocation);

    check(result.midStatus == pf_SolveStatus::Error,
          std::string("the integer master's campaign under `clp` ends in ERROR (status ")
              + pf_SolveStatusToString(result.midStatus)
              + ") -- it never converges on the relaxation");
    // The cause, off the same campaign (MidResult carries it).
    std::printf("  T3 cause: %s\n", result.causeDetail.c_str());
    check(result.causeCode == pf_ErrorCodes::EngineMasterRelaxation,
          "its cause is engine.master_relaxation (got '" + result.causeCode + "')");
    check(result.causeDetail.find("engine=clp") != std::string::npos
              && result.causeDetail.find("round ") != std::string::npos
              && result.causeDetail.find("column=") != std::string::npos
              && result.causeDetail.find("value=") != std::string::npos,
          "naming the engine, the fractional round, the column and its value");
    check(trueZMid(0.5, true) == kInfinity,
          "while the model itself cannot serve g1 = 0.5 at all (the integer subtree is "
          "INFEASIBLE there) -- the gap the multipliers would hide");

    check(!result.certified,
          "certify() REFUSES on a master whose compiled model declares integer columns");
    check(!result.refusal.empty(), "and it says why: " + result.refusal);
    check(result.payload.kind == pf_CutKind::None,
          "no cut is produced by the refusal (a refusal is a failure, never an empty cut)");

    // The predicate itself, which is what the document-level refusal will call.
    pf_BendersConfig config;
    config.masterMpsPath = midMps;
    config.engine = "clp";
    pf_BendersMaster master;
    check(static_cast<bool>(master.setup(config)), "the twin's model loads");
    check(master.integerColumnCount() == 4,
          "integerColumnCount() reads the four integer columns off the COMPILED model");
    std::string whyNot;
    check(!master.canCertify(whyNot),
          "canCertify() is false for it, on the model's flags and not on the engine");

    // And the other half of the in-place rule: a continuous model bound to an engine that
    // solves a COPY leaves nothing on the container to read.
    const std::string contMps = writeMidMaster("pf_bob_mid_cont_engine", false);
    pf_BendersConfig cbcConfig;
    cbcConfig.masterMpsPath = contMps;
    cbcConfig.engine = "cbc";
    pf_BendersMaster cbcMaster;
    check(static_cast<bool>(cbcMaster.setup(cbcConfig)), "the continuous model loads under cbc");
    std::string cbcWhyNot;
    check(cbcMaster.integerColumnCount() == 0, "its model declares no integer column");
    check(!cbcMaster.canCertify(cbcWhyNot),
          "but canCertify() is still false, because a non-clp binding solves a copy and "
          "leaves no duals on the container");
}

//*****************************************************************
//*  T5 -- WHY the refusal is mandatory, not stylistic             *
//*****************************************************************

// THE CONTROL, AND IT MUST NEVER BECOME PRODUCT CODE. It builds the very cut
// certify() refuses to build -- an optimality cut from the RELAXATION's
// multipliers of the integer child subtree -- and feeds it to an unmodified
// root. The recourse-cost identity is asserted to PASS on every one of them,
// which is the point: the identity is a true statement about the LP that is
// solved, and that LP is solved correctly. It is the wrong LP.
class RelaxationMid
{
public:
    bool operator()(const pf_AllocationPayload& allocation, pf_CutPayload& payload,
                    bool& feasible, double& quality)
    {
        double yHat = 0.0;
        for (std::size_t i = 0U; i < allocation.values.size(); ++i)
        {
            if (allocation.values[i].name == "g1") yHat = allocation.values[i].value;
        }

        const int XA = C_MID_COLS;
        const int XB = C_MID_COLS + 1;
        const int cols = C_MID_COLS + 2;

        OsiClpSolverInterface solver;
        CoinPackedMatrix matrix(false, 0, 0);
        matrix.setDimensions(0, cols);
        { CoinPackedVector r; r.insert(C_X1, 1.0); r.insert(C_X2, 1.0); r.insert(C_X3, 1.0);
          matrix.appendRow(r); }
        { CoinPackedVector r; r.insert(C_X1, 1.0); matrix.appendRow(r); }
        { CoinPackedVector r; r.insert(C_X2, 1.0); matrix.appendRow(r); }
        { CoinPackedVector r; r.insert(C_X3, 1.0); matrix.appendRow(r); }
        { CoinPackedVector r; r.insert(C_X2, 1.0); r.insert(C_X3, 1.0); r.insert(C_G1, -1.0);
          matrix.appendRow(r); }
        { CoinPackedVector r; r.insert(C_G2, 1.0); r.insert(C_X3, -1.0); matrix.appendRow(r); }
        { CoinPackedVector r; r.insert(XA, 1.0); r.insert(C_G1, 3.0); matrix.appendRow(r); }
        { CoinPackedVector r; r.insert(XA, 1.0); matrix.appendRow(r); }
        { CoinPackedVector r; r.insert(XB, 1.0); r.insert(C_G2, 2.0); matrix.appendRow(r); }
        { CoinPackedVector r; r.insert(XB, 1.0); matrix.appendRow(r); }

        std::vector<double> columnLower(cols, 0.0);
        std::vector<double> columnUpper(cols, kInf);
        std::vector<double> objective(cols, 0.0);
        objective[C_X2] = 8.0; objective[C_X3] = 1.0;
        objective[XA] = 1.0;   objective[XB] = 1.0;

        const double rowLower[10] = { -kInf, -kInf, -kInf, -kInf, 0.0, 0.0, 2.0, -kInf, 1.0, -kInf };
        const double rowUpper[10] = {   1.0,   1.0,   1.0,   1.0, 0.0, 0.0, kInf,  1.0, kInf,  1.0 };

        solver.loadProblem(matrix, &columnLower[0], &columnUpper[0], &objective[0],
                           rowLower, rowUpper);
        solver.setObjSense(1.0);
        solver.messageHandler()->setLogLevel(0);

        std::map<std::string, int> nameToColumn;
        nameToColumn["g1"] = C_G1;
        std::vector<std::string> linking;
        linking.push_back("g1");

        pf_LinkingSystem system;
        std::vector<char> rowSense;
        if (!pf_BuildLinkingSystem(solver, linking, nameToColumn, system, rowSense)) return false;

        std::vector<pf_SavedColumnBound> saved;
        if (!pf_FixVariablesByAllocation(solver, allocation, nameToColumn, saved)) return false;
        solver.initialSolve();

        bool ok = false;
        if (solver.isProvenPrimalInfeasible())
        {
            std::vector<double> ray;
            pf_Cut cut;
            pf_RayOrientation orientation;
            if (pf_FarkasRayFromSolver(solver, rowSense, ray)
                && pf_MakeCertifiedFeasibilityCut(solver, system, ray, rowSense, allocation, cut, orientation))
            {
                payload = pf_CutPayload();
                payload.kind = pf_CutKind::Feasibility;
                payload.cut = cut;
                pf_StampCertificate(payload, orientation);
                feasible = false;
                quality = pf_CutViolationAt(cut, allocation);
                ok = true;
            }
        }
        else if (solver.isProvenOptimal())
        {
            std::vector<double> duals;
            if (pf_RowDualsFromSolver(solver, rowSense, duals)
                && pf_MakeOptimalityCut(system, duals, solver.getObjValue(), payload))
            {
                std::vector<double> values(1, yHat);
                // THE IDENTITY PASSES. Recorded, because it is the reason the
                // identity cannot be the guard.
                if (pf_CheckOptimalityCutIdentity(payload, system, values, 1.0e-6))
                {
                    ++m_IdentityPassed;
                }
                else
                {
                    ++m_IdentityFailed;
                }
                feasible = true;
                quality = solver.getObjValue();
                if (allocation.hasThetaUpperBound
                    && quality <= allocation.thetaUpperBound + 1.0e-9)
                {
                    payload = pf_CutPayload();
                }
                ok = true;
            }
        }

        pf_RestoreColumnBounds(solver, saved);
        return ok;
    }

    int identityPassed() const { return m_IdentityPassed; }
    int identityFailed() const { return m_IdentityFailed; }

private:
    int m_IdentityPassed = 0;
    int m_IdentityFailed = 0;
};

void testIntegerTwinWouldGiveTheParentAWrongOptimum()
{
    std::printf("\n=== T5: the control -- what the refused multipliers would have done\n");

    // The twin's true optimum, from the monolith: min over y of 3y + z_int(y).
    // z_int is +infinity at every fractional y (x binary and x2 + x3 == g1), so
    // the answer is at y = 1 and it is 4.0, as cbc measures it on the twin's
    // monolith.
    const double integerMonolith = 4.0;
    checkNear(trueZMid(1.0, true) + 3.0, integerMonolith, 1.0e-6,
              "the integer twin's monolith optimum is 4.0 (in-process, at g1 = 1)");
    check(trueZMid(0.5, true) == kInfinity,
          "and no fractional allocation is serveable by the integer child at all");

    const std::string rootMps = writeRootMaster("pf_bob_root_t5", false);
    RelaxationMid relaxed;
    const RootRun run = runRoot(rootMps, "clp", relaxed);

    check(run.outcome.status == pf_SolveStatus::Optimal,
          std::string("the root reports `") + pf_SolveStatusToString(run.outcome.status)
              + "` -- confidently");
    check(relaxed.identityPassed() > 0 && relaxed.identityFailed() == 0,
          "the recourse-cost identity PASSED on every one of those cuts");
    std::printf("      root objective %.12g against the twin's true %.12g at g1 = %.12g\n",
                run.outcome.objectiveValue, integerMonolith, run.g1);
    check(run.outcome.objectiveValue < integerMonolith - 1.0e-3,
          "and the answer is WRONG: strictly below the integer twin's monolith optimum, "
          "which is the reason canCertify() must refuse");
}

} // namespace

//----------------------------------------------------------------------
// THE COST A MID SENDS UPWARD FOR ITS PARENT'S INCUMBENT IS ITS OWN
// INCUMBENT'S. A mid converges when its children's recourse stands above its
// epigraph by no more than the tolerance: its lower bound and its incumbent
// then differ by that much. The ROW it sends is the bound's, and the row's
// cost is the value the row takes at the allocation; the cost BESIDE the
// reply is what its parent adds into the parent's own incumbent, and must be
// a cost a point attains.
//----------------------------------------------------------------------
void testMidCertifiesItsIncumbentCost()
{
    std::printf("-- a mid sends its incumbent's cost beside its certificate, and its parent's incumbent adds it\n");
    const double above = 5.0e-7;   // inside the convergence tolerance of 1e-6
    const std::string midMps = writeMidMaster("pf_bob_mid_incumbent", false);
    const MidResult result = runMidAndCertify(midMps, "clp", allocationOf("g1", 0.5, kInf), above);
    check(result.certified, "the continuous mid certifies");
    if (!result.certified) { std::printf("        refusal: %s\n", result.refusal.c_str()); return; }
    std::printf("        lower bound %.17g  incumbent %.17g  row's cost %.17g  cost beside the reply %.17g\n",
                result.midObjective, result.midIncumbent, result.payload.recourseCost, result.quality);
    check(result.midStatus == pf_SolveStatus::Optimal, "the mid's campaign converged");
    check(result.midIncumbent - result.midObjective > 0.5 * above,
          "its incumbent stands above its lower bound, inside the tolerance");
    check(result.payload.hasRecourseCost
              && std::fabs(result.payload.recourseCost - result.midObjective) <= 1.0e-12,
          "the row's cost is the value its row takes at the allocation: the mid's lower bound");
    check(std::fabs(result.quality - result.midIncumbent) <= 1.0e-12,
          "the cost beside the reply is its incumbent's objective: a cost a point of the mid attains");

    // THE PARENT'S SIDE: a root over that mid holds its epigraph against the row and adds the point's cost into
    // its own incumbent, so its incumbent stands above its bound by the mid's own gap.
    const std::string rootMps = writeRootMaster("pf_bob_root_incumbent", false);
    CertifyingMid mid(midMps, "clp", above);
    const RootRun run = runRoot(rootMps, "clp", mid);
    std::printf("        the root over it: status %s  lower bound %.17g  incumbent %.17g\n",
                pf_SolveStatusToString(run.outcome.status), run.outcome.lowerBound, run.outcome.upperBound);
    check(run.outcome.status == pf_SolveStatus::Optimal, "the root over it converges: its epigraph covers the mid's row");
    check(run.outcome.upperBound - run.outcome.lowerBound > 0.5 * above
              && run.outcome.upperBound - run.outcome.lowerBound < 1.5 * above,
          "and its incumbent stands above its bound by the mid's own gap: it added the cost the mid's point attains");
}

int main(int argc, char** argv)
{
    // An argument runs one named case alone.
    if (argc > 1 && std::string(argv[1]) == "incumbent_cost")
    {
        testMidCertifiesItsIncumbentCost();
        std::printf("\n%s  pf_BendersCertificate_Tests incumbent_cost: %d failure(s)\n", g_Failures == 0 ? "PASS" : "FAIL", g_Failures);
        return g_Failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
    }
    testMidCertifiesItsIncumbentCost();
    testContinuousCertificateIsValidAndTight();
    testContinuousRootReachesTheMonolithOptimum();
    testBinaryRootReachesTheMonolithOptimum();
    testIntegerTwinRefusesToCertify();
    testIntegerTwinWouldGiveTheParentAWrongOptimum();

    if (g_Failures != 0)
    {
        std::printf("\npf_BendersCertificate tests FAILED (%d)\n", g_Failures);
        return EXIT_FAILURE;
    }
    std::printf("\npf_BendersCertificate tests passed\n");
    return EXIT_SUCCESS;
}
