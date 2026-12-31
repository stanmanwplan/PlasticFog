//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// THE LOOP, proven against a hand-computed optimum without a constellation.
//
// pf_BendersCuts_Tests proves the cut ARITHMETIC. This proves what the
// arithmetic is used for: that the loop installs the right cuts, keeps honest
// bounds, and converges to the right answer. The children here are real Clp
// recourse LPs solved in process through the same pf_BendersCuts entry points
// the subproblem service uses, so everything between "the master picks an
// allocation" and "the master proves optimality" is exercised. Only DDS is
// absent.
//
// THE INSTANCE -- the robot-cell shape, two robots.
//
//   master:  min  y1 + y2 + z1 + z2 + theta
//            s.t. y2 + z2 <= 1              (the shared slot)
//                 y1,y2,z1,z2 binary,  theta >= 0
//
//   robot A recourse over (y1,y2), robot B over (z1,z2), each the 2x2 of
//   docs/design/benders_cut_algebra.md section 2:
//
//            min  3 x1 + 5 x2
//            s.t. x1        + 2 g1        >= 4
//                      x2   +        g2  >= 3
//                 x1 + x2               <= 5
//
// RECOURSE COSTS, by hand (the memo works (1,1) in full):
//
//   (1,1): x1 >= 2, x2 >= 2, sum 4 <= 5   -> 3(2) + 5(2) = 16
//   (1,0): x1 >= 2, x2 >= 3, sum 5 <= 5   -> 3(2) + 5(3) = 21
//   (0,1): x1 >= 4, x2 >= 2, sum 6 >  5   -> INFEASIBLE
//   (0,0): x1 >= 4, x2 >= 3, sum 7 >  5   -> INFEASIBLE
//
// so a robot is served only when its first linking variable is 1.
//
// ENUMERATION of the master (both robots need g1 = 1, costing 2; the shared
// slot allows at most one g2):
//
//   (y2,z2) = (0,0):  cost 2 + 21 + 21 = 44
//   (y2,z2) = (1,0):  cost 3 + 16 + 21 = 40      <- optimum
//   (y2,z2) = (0,1):  cost 3 + 21 + 16 = 40      <- optimum (symmetric)
//
// THE OPTIMUM IS 40, and it is strictly better than the 44 a master that
// ignored the shared slot would reach and strictly worse than the 2 + 16 + 16
// = 34 a master that violated it would claim. A loop that installed no
// feasibility cut would stop at y = 0 with an objective of 0; one that
// mis-signed its optimality cuts would not stop at 40. The assertion
// discriminates in both directions.

#include "pf_BendersCuts.h"
#include "pf_BendersMaster.h"
#include "pf_SolverEngine.h"
// The codec's certifier table, header-only, pinned below.
#include "pf_ProblemInput.h"

#include <coin/OsiClpSolverInterface.hpp>
#include <coin/CoinPackedMatrix.hpp>
#include <coin/CoinPackedVector.hpp>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <unistd.h>
#include <limits>
#include <map>
#include <memory>
#include <string>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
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
}

void checkNear(double actual, double expected, double tolerance, const std::string& what)
{
    if (!(std::fabs(actual - expected) <= tolerance))
    {
        std::printf("FAIL: %s (expected %.12g, got %.12g)\n", what.c_str(), expected, actual);
        ++g_Failures;
    }
}

//----------------------------------------------------------------------
// One robot's recourse, solved exactly as pf_SubprobService does it:
// build the linking system, pin by allocation, solve, extract a ray or the
// duals, and hand back a pf_CutPayload.
//----------------------------------------------------------------------
class Robot
{
public:
    Robot(const std::string& firstName, const std::string& secondName)
    {
        CoinPackedMatrix matrix(false, 0, 0);
        matrix.setDimensions(0, 4);   // x1, x2, g1, g2
        {
            CoinPackedVector row; row.insert(0, 1.0); row.insert(2, 2.0);
            matrix.appendRow(row);
        }
        {
            CoinPackedVector row; row.insert(1, 1.0); row.insert(3, 1.0);
            matrix.appendRow(row);
        }
        {
            CoinPackedVector row; row.insert(0, -1.0); row.insert(1, -1.0);
            matrix.appendRow(row);
        }

        const double columnLower[4] = { 0.0, 0.0, 0.0, 0.0 };
        const double columnUpper[4] = { 1.0e30, 1.0e30, 1.0e30, 1.0e30 };
        const double objective[4]   = { 3.0, 5.0, 0.0, 0.0 };
        const double rowLower[3]    = { 4.0, 3.0, -5.0 };
        const double rowUpper[3]    = { 1.0e30, 1.0e30, 1.0e30 };

        m_Solver.loadProblem(matrix, columnLower, columnUpper, objective, rowLower, rowUpper);
        m_Solver.setObjSense(1.0);
        m_Solver.messageHandler()->setLogLevel(0);

        m_NameToColumn["x1"] = 0;
        m_NameToColumn["x2"] = 1;
        m_NameToColumn[firstName] = 2;
        m_NameToColumn[secondName] = 3;

        m_LinkingNames.push_back(firstName);
        m_LinkingNames.push_back(secondName);

        pf_BuildLinkingSystem(m_Solver, m_LinkingNames, m_NameToColumn, m_System, m_RowSense);
    }

    /** The child's whole answer for one allocation. */
    bool answer(const pf_AllocationPayload& allocation,
                pf_CutPayload& payload,
                bool& feasible,
                double& quality)
    {
        std::vector<pf_SavedColumnBound> saved;
        if (!pf_FixVariablesByAllocation(m_Solver, allocation, m_NameToColumn, saved))
        {
            return false;
        }

        // Warm start across rounds: initialSolve once, resolve thereafter.
        if (m_Solved) m_Solver.resolve(); else { m_Solver.initialSolve(); m_Solved = true; }

        bool ok = true;
        if (m_Solver.isProvenPrimalInfeasible())
        {
            feasible = false;
            std::vector<double> ray;
            if (pf_FarkasRayFromSolver(m_Solver, m_RowSense, ray))
            {
                // As the service's leaf does: oriented by what it certifies, constructed where the ray certifies
                // nothing, and stamped.
                pf_Cut cut;
                pf_RayOrientation orientation;
                if (pf_MakeCertifiedFeasibilityCut(m_Solver, m_System, ray, m_RowSense, allocation, cut, orientation))
                {
                    payload = pf_CutPayload();
                    payload.kind = pf_CutKind::Feasibility;
                    payload.cut = cut;
                    pf_StampCertificate(payload, orientation);
                    quality = pf_CutViolationAt(cut, allocation);
                }
                else ok = false;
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

                // The child NEVER skips against the master's TOTAL theta:
                // this double sends its cut every round as the service does,
                // and the master's aggregate decides.
            }
            else ok = false;
        }
        else
        {
            ok = false;
        }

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

/** Writes the cell master as an MPS file the loop can load. */
std::string writeMasterMps(const char* path, double thetaCost = 1.0)
{
    OsiClpSolverInterface builder;

    CoinPackedMatrix matrix(false, 0, 0);
    matrix.setDimensions(0, 5);   // y1, y2, z1, z2, pf_theta
    {
        // the shared slot: y2 + z2 <= 1
        CoinPackedVector row; row.insert(1, 1.0); row.insert(3, 1.0);
        matrix.appendRow(row);
    }

    const double columnLower[5] = { 0.0, 0.0, 0.0, 0.0, 0.0 };
    const double columnUpper[5] = { 1.0, 1.0, 1.0, 1.0, 1.0e30 };
    const double objective[5]   = { 1.0, 1.0, 1.0, 1.0, thetaCost };
    const double rowLower[1]    = { -1.0e30 };
    const double rowUpper[1]    = { 1.0 };

    builder.loadProblem(matrix, columnLower, columnUpper, objective, rowLower, rowUpper);
    builder.setObjSense(1.0);
    // Same name discipline as the loader: without it writeMps() emits
    // synthesized placeholders and the names never reach the file.
    builder.setIntParam(OsiNameDiscipline, 1);
    builder.setInteger(0); builder.setInteger(1);
    builder.setInteger(2); builder.setInteger(3);

    builder.setColName(0, "y1");
    builder.setColName(1, "y2");
    builder.setColName(2, "z1");
    builder.setColName(3, "z2");
    builder.setColName(4, "pf_theta");
    builder.setRowName(0, "shared_slot");

    builder.writeMps(path, "mps", 0.0);
    return std::string(path) + ".mps";
}

//----------------------------------------------------------------------

void testLoopReachesTheHandComputedOptimum()
{
    const std::string mpsPath = writeMasterMps("pf_benders_master_test");

    pf_BendersConfig config;
    config.masterMpsPath = mpsPath;
    config.engine = "cbc";
    config.convergenceTolerance = 1.0e-6;
    config.iterationLimit = 50;

    pf_BendersChild robotA;
    robotA.index = 0; robotA.nodeId = "robot_a";
    robotA.subprobId = 1ULL; robotA.subprobServiceId = 10001ULL;
    robotA.couplingNames.push_back("y1");
    robotA.couplingNames.push_back("y2");

    pf_BendersChild robotB;
    robotB.index = 1; robotB.nodeId = "robot_b";
    robotB.subprobId = 2ULL; robotB.subprobServiceId = 10002ULL;
    robotB.couplingNames.push_back("z1");
    robotB.couplingNames.push_back("z2");

    config.children.push_back(robotA);
    config.children.push_back(robotB);

    pf_BendersMaster master;
    const pf_Status setUp = master.setup(config);
    check(static_cast<bool>(setUp), "the master model loads and declares pf_theta");
    if (!setUp) return;

    // The children, addressed by their own coupling names.
    Robot a("y1", "y2");
    Robot b("z1", "z2");

    std::vector<pf_AllocationPayload> pending(2);
    int roundBoundaryCalls = 0;

    pf_BendersMaster::Publisher publisher =
        [&pending](const pf_BendersChild& child, unsigned long,
                   const pf_AllocationPayload& allocation) -> bool
        {
            pending[static_cast<std::size_t>(child.index)] = allocation;
            return true;
        };

    pf_BendersMaster::Collector collector =
        [&a, &b, &pending](unsigned long, std::vector<pf_BendersResponse>& responses) -> bool
        {
            responses.clear();
            for (int index = 0; index < 2; ++index)
            {
                pf_BendersResponse response;
                response.childIndex = index;
                Robot& robot = (index == 0) ? a : b;
                response.answered = robot.answer(
                    pending[static_cast<std::size_t>(index)],
                    response.payload,
                    response.subproblemFeasible,
                    response.qualityMetric);
                responses.push_back(response);
            }
            return true;
        };

    std::vector<std::string> cutLog;
    pf_BendersOutcome outcome;
    const pf_Status ran = master.run(
        publisher,
        collector,
        [&roundBoundaryCalls]() { ++roundBoundaryCalls; },
        [&cutLog](const std::string& line) { cutLog.push_back(line); },
        outcome);

    check(static_cast<bool>(ran), "the loop runs to completion");
    check(outcome.status == pf_SolveStatus::Optimal,
          std::string("the loop proves optimality (status was ")
              + pf_SolveStatusToString(outcome.status) + ")");

    // THE ORACLE. 40, by the enumeration in this file's header.
    checkNear(outcome.objectiveValue, 40.0, 5.0e-3,
              "the loop reaches the hand-computed optimum of 40");
    checkNear(outcome.upperBound, 40.0, 5.0e-3, "the upper bound closes on 40");
    checkNear(outcome.lowerBound, 40.0, 5.0e-3, "the lower bound closes on 40");
    check(outcome.gap <= 1.0e-3, "the gap closes");

    // The campaign's wall time is filled, not left at 0.0.
    check(outcome.wallSeconds > 0.0,
          "the outcome carries the campaign's wall time (wallSeconds > 0)");

    // BOTH cut families must have fired. A loop that produced only optimality
    // cuts never learned that y1 = 0 is unserveable and would have stopped at
    // an objective of 0; one that produced only feasibility cuts never costed
    // the recourse at all.
    check(outcome.feasibilityCuts >= 1,
          "at least one FEASIBILITY cut fired (the unserveable allocations were cut off)");
    check(outcome.optimalityCuts >= 1,
          "at least one OPTIMALITY cut fired (the recourse was costed)");

    check(roundBoundaryCalls >= outcome.iterations,
          "the round-boundary hook ran at least once per round (this is where pause acts)");
    check(!cutLog.empty(), "the loop emitted a structured cut log");

    // The incumbent must actually respect the shared slot -- the constraint
    // that makes 40 the answer rather than 34.
    double y2 = 0.0;
    double z2 = 0.0;
    for (std::size_t i = 0U; i < outcome.primalValues.size(); ++i)
    {
        if (outcome.primalValues[i].name == "y2") y2 = outcome.primalValues[i].value;
        if (outcome.primalValues[i].name == "z2") z2 = outcome.primalValues[i].value;
    }
    check(y2 + z2 <= 1.0 + 1.0e-6, "the incumbent respects the shared slot");
}

void testMasterWithoutEpigraphVariableIsRefused()
{
    // A master with no pf_theta has nothing for an optimality cut to bound, so
    // the loop would report a lower bound that ignores every recourse cost --
    // confidently, and wrongly. It is refused at setup rather than run.
    OsiClpSolverInterface builder;
    CoinPackedMatrix matrix(false, 0, 0);
    matrix.setDimensions(0, 1);
    { CoinPackedVector row; row.insert(0, 1.0); matrix.appendRow(row); }
    const double columnLower[1] = { 0.0 };
    const double columnUpper[1] = { 1.0 };
    const double objective[1]   = { 1.0 };
    const double rowLower[1]    = { 0.0 };
    const double rowUpper[1]    = { 1.0 };
    builder.loadProblem(matrix, columnLower, columnUpper, objective, rowLower, rowUpper);
    builder.setColName(0, "y1");
    builder.writeMps("pf_benders_no_theta", "mps", 0.0);

    pf_BendersConfig config;
    config.masterMpsPath = "pf_benders_no_theta.mps";
    config.engine = "clp";

    pf_BendersMaster master;
    check(!master.setup(config),
          "a master model with no pf_theta column is REFUSED at setup");
}

void testIterationLimitIsHonestAboutNotConverging()
{
    const std::string mpsPath = writeMasterMps("pf_benders_master_limit");

    pf_BendersConfig config;
    config.masterMpsPath = mpsPath;
    config.engine = "cbc";
    config.convergenceTolerance = 1.0e-9;
    config.iterationLimit = 1;      // deliberately too few

    pf_BendersChild robotA;
    robotA.index = 0; robotA.nodeId = "robot_a";
    robotA.couplingNames.push_back("y1");
    robotA.couplingNames.push_back("y2");
    pf_BendersChild robotB;
    robotB.index = 1; robotB.nodeId = "robot_b";
    robotB.couplingNames.push_back("z1");
    robotB.couplingNames.push_back("z2");
    config.children.push_back(robotA);
    config.children.push_back(robotB);

    pf_BendersMaster master;
    if (!master.setup(config)) { check(false, "the limit case sets up"); return; }

    Robot a("y1", "y2");
    Robot b("z1", "z2");
    std::vector<pf_AllocationPayload> pending(2);

    pf_BendersOutcome outcome;
    master.run(
        [&pending](const pf_BendersChild& child, unsigned long,
                   const pf_AllocationPayload& allocation) -> bool
        { pending[static_cast<std::size_t>(child.index)] = allocation; return true; },
        [&a, &b, &pending](unsigned long, std::vector<pf_BendersResponse>& responses) -> bool
        {
            responses.clear();
            for (int index = 0; index < 2; ++index)
            {
                pf_BendersResponse response;
                response.childIndex = index;
                Robot& robot = (index == 0) ? a : b;
                response.answered = robot.answer(pending[static_cast<std::size_t>(index)],
                                                 response.payload,
                                                 response.subproblemFeasible,
                                                 response.qualityMetric);
                responses.push_back(response);
            }
            return true;
        },
        []() {},
        [](const std::string&) {},
        outcome);

    // STATUS HONESTY. A loop stopped by its limit must not report Optimal.
    check(outcome.status != pf_SolveStatus::Optimal,
          "a loop stopped by its iteration limit does NOT report optimal");
    check(outcome.status == pf_SolveStatus::IterationLimit,
          "it reports iteration_limit, and says so in its diagnostics");
    check(!outcome.diagnostics.empty(),
          "the iteration limit leaves a diagnostic explaining the stop");
}

void testStopRequestHalts()
{
    const std::string mpsPath = writeMasterMps("pf_benders_master_halt");

    pf_BendersConfig config;
    config.masterMpsPath = mpsPath;
    config.engine = "cbc";
    pf_BendersChild robotA;
    robotA.index = 0; robotA.nodeId = "robot_a";
    robotA.couplingNames.push_back("y1");
    robotA.couplingNames.push_back("y2");
    config.children.push_back(robotA);

    pf_BendersMaster master;
    if (!master.setup(config)) { check(false, "the halt case sets up"); return; }

    master.requestStop();

    pf_BendersOutcome outcome;
    master.run(
        [](const pf_BendersChild&, unsigned long, const pf_AllocationPayload&) { return true; },
        [](unsigned long, std::vector<pf_BendersResponse>&) { return true; },
        []() {},
        [](const std::string&) {},
        outcome);

    check(outcome.status == pf_SolveStatus::Halted,
          "a stop requested before the first round halts at the round boundary");
    check(outcome.iterations == 0, "a halted loop ran no round");
}

//----------------------------------------------------------------------
// THE UNBOUNDED MASTER.
//
// A master whose epigraph variable is free below is UNBOUNDED until the first
// optimality cut arrives. The LP master's DualInfeasible is an outcome status,
// not a pf_Status FAILURE that run() returns before any status is set (which
// the envelope would report as error / exit 7); and an integral master keeps
// the cause of a non-Optimal engine status rather than folding it into
// "infeasible".
//----------------------------------------------------------------------

/**
 * One linking variable y1 in [0,1] and pf_theta FREE BELOW, min y1 + theta.
 * \p infeasibleRow adds y1 >= 2, which no y1 in [0,1] satisfies.
 */
std::string writeFreeThetaMasterMps(const char* path, bool infeasibleRow)
{
    OsiClpSolverInterface builder;

    CoinPackedMatrix matrix(false, 0, 0);
    matrix.setDimensions(0, 2);   // y1, pf_theta
    { CoinPackedVector row; row.insert(0, 1.0); matrix.appendRow(row); }

    const double columnLower[2] = { 0.0, -1.0e30 };
    const double columnUpper[2] = { 1.0, 1.0e30 };
    const double objective[2]   = { 1.0, 1.0 };
    const double rowLower[1]    = { infeasibleRow ? 2.0 : -1.0e30 };
    const double rowUpper[1]    = { 1.0e30 };

    builder.loadProblem(matrix, columnLower, columnUpper, objective, rowLower, rowUpper);
    builder.setObjSense(1.0);
    builder.setIntParam(OsiNameDiscipline, 1);
    builder.setInteger(0);
    builder.setColName(0, "y1");
    builder.setColName(1, "pf_theta");
    builder.setRowName(0, "y1_row");

    builder.writeMps(path, "mps", 0.0);
    return std::string(path) + ".mps";
}

/** Runs one master over \p mpsPath with \p engine; the child is never asked. */
bool runFreeThetaMaster(const std::string& mpsPath, const char* engine,
                        pf_BendersOutcome& outcome, int& collectorCalls, bool& ran)
{
    pf_BendersConfig config;
    config.masterMpsPath = mpsPath;
    config.engine = engine;
    config.iterationLimit = 5;

    pf_BendersChild child;
    child.index = 0; child.nodeId = "only_child";
    child.couplingNames.push_back("y1");
    config.children.push_back(child);

    pf_BendersMaster master;
    if (!master.setup(config)) return false;

    collectorCalls = 0;
    const pf_Status status = master.run(
        [](const pf_BendersChild&, unsigned long, const pf_AllocationPayload&) { return true; },
        [&collectorCalls](unsigned long, std::vector<pf_BendersResponse>& responses) -> bool
        { ++collectorCalls; responses.clear(); return true; },
        []() {},
        [](const std::string&) {},
        outcome);
    ran = static_cast<bool>(status);
    return true;
}

bool hasDiagnosticContaining(const pf_BendersOutcome& outcome, const std::string& needle)
{
    for (std::size_t i = 0U; i < outcome.diagnostics.size(); ++i)
    {
        if (outcome.diagnostics[i].find(needle) != std::string::npos) return true;
    }
    return false;
}

void testDualInfeasibleLpMasterIsUnbounded()
{
    const std::string mpsPath = writeFreeThetaMasterMps("pf_benders_master_unbounded", false);

    pf_BendersOutcome outcome;
    int collectorCalls = -1;
    bool ran = false;
    if (!runFreeThetaMaster(mpsPath, "clp", outcome, collectorCalls, ran))
    {
        check(false, "the unbounded LP master sets up");
        return;
    }

    check(ran, "an unbounded master is a VERDICT, so run() returns success");
    check(outcome.status == pf_SolveStatus::Unbounded,
          std::string("a dual-infeasible LP master reports unbounded (status was ")
              + pf_SolveStatusToString(outcome.status) + ")");
    check(hasDiagnosticContaining(outcome,
              "the epigraph variable needs a lower bound until the first optimality cut arrives"),
          "the theta sentence is kept as the diagnostic");
    check(outcome.primalValues.empty(), "an unbounded master publishes no incumbent");
    check(outcome.iterations == 1, "it stops in the round that found it");
    check(collectorCalls == 0, "no allocation is collected from an unbounded master");
    check(outcome.wallSeconds > 0.0, "the early verdict still carries its wall time");
}

void testIntegralMasterKeepsItsCause()
{
    // PrimalInfeasible stays Infeasible (cbc proves the y1 >= 2 row empty).
    {
        const std::string mpsPath =
            writeFreeThetaMasterMps("pf_benders_master_int_infeasible", true);
        pf_BendersOutcome outcome;
        int collectorCalls = -1;
        bool ran = false;
        if (!runFreeThetaMaster(mpsPath, "cbc", outcome, collectorCalls, ran))
        {
            check(false, "the infeasible integral master sets up");
        }
        else
        {
            check(ran, "an infeasible integral master is a verdict, run() returns success");
            check(outcome.status == pf_SolveStatus::Infeasible,
                  std::string("an integral master's primal_infeasible stays infeasible (status was ")
                      + pf_SolveStatusToString(outcome.status) + ")");
        }
    }

    // Any other cause is NOT folded into infeasible. highs is the integral
    // engine that reports more than optimal / primal_infeasible. MEASURED:
    // on this unbounded MIP it answers `unknown` (HiGHS's
    // unbounded-or-infeasible). pf_Engine_Highs PROBES that status -- the relaxation is
    // unbounded and the MIP with a zero objective is feasible, so the MIP is
    // unbounded, proven -- and the integral master reports what the LP master
    // reports for a free theta: unbounded, with the theta sentence.
    {
        const std::string mpsPath =
            writeFreeThetaMasterMps("pf_benders_master_int_unbounded", false);
        pf_BendersOutcome outcome;
        int collectorCalls = -1;
        bool ran = false;
        if (!runFreeThetaMaster(mpsPath, "highs", outcome, collectorCalls, ran))
        {
            check(false, "the unbounded integral master sets up");
        }
        else
        {
            std::printf("integral highs master on a free theta: status=%s\n",
                        pf_SolveStatusToString(outcome.status));
            for (std::size_t i = 0U; i < outcome.diagnostics.size(); ++i)
            {
                std::printf("  diagnostic: %s\n", outcome.diagnostics[i].c_str());
            }
            check(outcome.status != pf_SolveStatus::Infeasible,
                  "an integral master's unbounded cause is not folded into infeasible");
            check(outcome.status == pf_SolveStatus::Unbounded,
                  std::string("an integral master proved unbounded reports unbounded (status was ")
                      + pf_SolveStatusToString(outcome.status) + ")");
            check(hasDiagnosticContaining(outcome,
                      "the epigraph variable needs a lower bound until the first optimality cut arrives"),
                  "the theta sentence is the diagnostic, as for the LP master");
        }
    }
}

} // namespace

//----------------------------------------------------------------------
// THE INCUMBENT UNDER c_theta != 1.
//
// The master objective is c'y + c_theta * theta. An incumbent is c'y plus the
// children's reported recourse, so c'y has to be recovered by subtracting the
// epigraph's CONTRIBUTION, c_theta * theta -- not theta. The two agree only at
// c_theta = 1.0, which is every Benders document in the tree today.
//----------------------------------------------------------------------

void testIncumbentSubtractsTheEpigraphContribution()
{
    // The arithmetic, by hand: objective 10 with theta at 3.
    checkNear(pf_BendersIncumbent(10.0, 3.0, 1.0), 7.0, 1.0e-12,
              "incumbent: c_theta = 1 recovers 10 - 3 = 7 (the control)");
    checkNear(pf_BendersIncumbent(10.0, 3.0, 2.0), 4.0, 1.0e-12,
              "incumbent: c_theta = 2 recovers 10 - 2*3 = 4");
    checkNear(pf_BendersIncumbent(10.0, 3.0, 0.0), 10.0, 1.0e-12,
              "incumbent: c_theta = 0 recovers 10 (theta costs nothing)");
}

// The whole loop on the cell master with the epigraph weighted by thetaCost,
// against the oracle computed by enumeration: every robot must take g1 (x1 + 2
// g1 >= 4 and x1 + x2 <= 5 leave no room otherwise), so its recourse is 21
// without g2 and 16 with it, and the shared slot lets at most one robot take
// g2. The optimum is min(2 + 42 c, 3 + 37 c): 40 at c = 1, 77 at c = 2.
void runWeightedEpigraph(double thetaCost, double oracle, const char* mpsName)
{
    const std::string mpsPath = writeMasterMps(mpsName, thetaCost);

    pf_BendersConfig config;
    config.masterMpsPath = mpsPath;
    config.engine = "cbc";
    config.convergenceTolerance = 1.0e-6;
    config.iterationLimit = 50;

    pf_BendersChild robotA;
    robotA.index = 0; robotA.nodeId = "robot_a";
    robotA.couplingNames.push_back("y1");
    robotA.couplingNames.push_back("y2");
    pf_BendersChild robotB;
    robotB.index = 1; robotB.nodeId = "robot_b";
    robotB.couplingNames.push_back("z1");
    robotB.couplingNames.push_back("z2");
    config.children.push_back(robotA);
    config.children.push_back(robotB);

    pf_BendersMaster master;
    if (!master.setup(config)) { check(false, "the weighted-epigraph master sets up"); return; }
    checkNear(master.thetaObjectiveAsAuthored(), thetaCost, 1.0e-12,
              "the master reads the epigraph coefficient the model declares");

    Robot a("y1", "y2");
    Robot b("z1", "z2");
    std::vector<pf_AllocationPayload> pending(2);

    pf_BendersOutcome outcome;
    const pf_Status ran = master.run(
        [&pending](const pf_BendersChild& child, unsigned long,
                   const pf_AllocationPayload& allocation) -> bool
        { pending[static_cast<std::size_t>(child.index)] = allocation; return true; },
        [&a, &b, &pending](unsigned long, std::vector<pf_BendersResponse>& responses) -> bool
        {
            responses.clear();
            for (int index = 0; index < 2; ++index)
            {
                pf_BendersResponse response;
                response.childIndex = index;
                Robot& robot = (index == 0) ? a : b;
                response.answered = robot.answer(pending[static_cast<std::size_t>(index)],
                                                 response.payload,
                                                 response.subproblemFeasible,
                                                 response.qualityMetric);
                responses.push_back(response);
            }
            return true;
        },
        []() {},
        [](const std::string&) {},
        outcome);

    std::printf("  c_theta=%g: status=%s objective=%.9g upper=%.9g lower=%.9g gap=%.9g rounds=%d\n",
                thetaCost, pf_SolveStatusToString(outcome.status), outcome.objectiveValue,
                outcome.upperBound, outcome.lowerBound, outcome.gap, outcome.iterations);

    check(static_cast<bool>(ran), "the weighted-epigraph loop runs to completion");
    check(outcome.status == pf_SolveStatus::Optimal, "the weighted-epigraph loop proves optimality");
    checkNear(outcome.objectiveValue, oracle, 5.0e-3,
              "the weighted-epigraph loop reaches the enumerated optimum");
    check(outcome.gap >= -1.0e-6, "the weighted-epigraph gap is not negative");
}

void testWeightedEpigraphReachesTheOracle()
{
    runWeightedEpigraph(1.0, 40.0, "pf_benders_master_ctheta1");   // the control
    runWeightedEpigraph(2.0, 77.0, "pf_benders_master_ctheta2");
}

//----------------------------------------------------------------------
// THE LOOP'S CONVERGENCE.
//
// A one-column master (y in [0,1], pf_theta >= thetaLower, min y + pf_theta)
// and children answered by a collector that returns a constant recourse, so each
// case sets UB and LB exactly: round 1 is y = 0, theta at its floor, LB = the
// floor, and UB = the children's recourse total.
//----------------------------------------------------------------------

std::string writeFloorMasterMps(const char* path, double thetaLower)
{
    OsiClpSolverInterface builder;
    CoinPackedMatrix matrix(false, 0, 0);
    matrix.setDimensions(0, 2);   // y, pf_theta
    { CoinPackedVector row; row.insert(0, 1.0); matrix.appendRow(row); }
    const double columnLower[2] = { 0.0, thetaLower };
    const double columnUpper[2] = { 1.0, 1.0e30 };
    const double objective[2]   = { 1.0, 1.0 };
    const double rowLower[1]    = { -1.0e30 };
    const double rowUpper[1]    = { 1.0e30 };
    builder.loadProblem(matrix, columnLower, columnUpper, objective, rowLower, rowUpper);
    builder.setObjSense(1.0);
    builder.setIntParam(OsiNameDiscipline, 1);
    builder.setColName(0, "y");
    builder.setColName(1, "pf_theta");
    builder.setRowName(0, "y_row");
    builder.writeMps(path, "mps", 0.0);
    return std::string(path) + ".mps";
}

/** One child's optimality cut at a constant recourse: theta-share >= recourse. */
pf_BendersResponse constantOptimalityCut(int childIndex, double recourse)
{
    pf_BendersResponse response;
    response.childIndex = childIndex;
    response.answered = true;
    response.subproblemFeasible = true;
    response.qualityMetric = recourse;
    response.payload.kind = pf_CutKind::Optimality;
    response.payload.cut.sense = ">=";
    response.payload.cut.rhs = recourse;
    pf_CutCoefficient theta; theta.name = pf_BendersThetaName(); theta.value = 1.0;
    response.payload.cut.coeffs.push_back(theta);
    pf_CutCoefficient y; y.name = "y"; y.value = 0.0;
    response.payload.cut.coeffs.push_back(y);
    response.payload.hasRecourseCost = true;
    response.payload.recourseCost = recourse;
    return response;
}

/** Runs the floor master with one child per entry of \p recourses. */
pf_BendersOutcome runFloorMaster(const char* mpsName, const char* engine, double thetaLower,
                                 const std::vector<double>& recourses, int iterationLimit,
                                 std::vector<std::string>* cutLog = nullptr)
{
    pf_BendersConfig config;
    config.masterMpsPath = writeFloorMasterMps(mpsName, thetaLower);
    config.engine = engine;
    config.convergenceTolerance = 1.0e-6;
    config.iterationLimit = iterationLimit;
    for (std::size_t c = 0U; c < recourses.size(); ++c)
    {
        pf_BendersChild child;
        child.index = static_cast<int>(c);
        child.nodeId = "child_" + std::to_string(c);
        child.couplingNames.push_back("y");
        config.children.push_back(child);
    }

    pf_BendersOutcome outcome;
    pf_BendersMaster master;
    if (!master.setup(config))
    {
        check(false, std::string(mpsName) + ": the floor master sets up");
        return outcome;
    }
    master.run(
        [](const pf_BendersChild&, unsigned long, const pf_AllocationPayload&) { return true; },
        [&recourses](unsigned long, std::vector<pf_BendersResponse>& responses) -> bool
        {
            responses.clear();
            for (std::size_t c = 0U; c < recourses.size(); ++c)
            {
                responses.push_back(constantOptimalityCut(static_cast<int>(c), recourses[c]));
            }
            return true;
        },
        []() {},
        [cutLog](const std::string& line) { if (cutLog) cutLog->push_back(line); },
        outcome);
    std::printf("  %s: status=%s lower=%.9g upper=%.9g gap=%.9g rounds=%d optimalityCuts=%d\n",
                mpsName, pf_SolveStatusToString(outcome.status), outcome.lowerBound,
                outcome.upperBound, outcome.gap, outcome.iterations, outcome.optimalityCuts);
    for (std::size_t i = 0U; i < outcome.diagnostics.size(); ++i)
    {
        std::printf("    diagnostic: %s\n", outcome.diagnostics[i].c_str());
    }
    return outcome;
}

// theta >= 0 and a recourse of -5: round 1 has LB 0 and UB
// -5, a gap of -5. A signed test would read that as converged and return
// Optimal; it is the invariant violation, status Error, benders.negative_gap.
void testNegativeGapIsAnInvariantViolation()
{
    const pf_BendersOutcome outcome =
        runFloorMaster("pf_benders_master_neggap", "cbc", 0.0, std::vector<double>(1, -5.0), 10);
    check(outcome.status != pf_SolveStatus::Optimal,
          "a round with UB below LB is NOT optimal");
    check(outcome.status == pf_SolveStatus::Error,
          std::string("a negative gap ends the campaign in error (status was ")
              + pf_SolveStatusToString(outcome.status) + ")");
    check(hasDiagnosticContaining(outcome, pf_ErrorCodes::BendersNegativeGap),
          "the one cause is named benders.negative_gap");
    check(hasDiagnosticContaining(outcome, "theta=0, theta's lower bound=0"),
          "the cause names theta and its authored floor");
    checkNear(outcome.gap, -5.0, 1.0e-9, "the gap stays the signed difference");
    check(outcome.iterations == 1, "the round that found it ends the campaign");
}

// The negative gap's boundary: UB = LB - tolerance/2 is inside the tolerance and converges.
void testNegativeGapInsideToleranceConverges()
{
    const pf_BendersOutcome outcome =
        runFloorMaster("pf_benders_master_neggap_tol", "cbc", 0.0, std::vector<double>(1, -5.0e-7), 10);
    check(outcome.status == pf_SolveStatus::Optimal,
          std::string("a gap of -tolerance/2 still converges (status was ")
              + pf_SolveStatusToString(outcome.status) + ")");
}

// Two children each BELOW theta (3 and 4 against a
// floor of 5) with a sum ABOVE it (7). A child that compared its own recourse
// with the total would skip, and the master, with nothing to aggregate, would
// stall Feasible at UB 7, LB 5; the children send every round and the aggregate
// theta >= 7 is violated by 2, installed, and round 2 closes at 7.
void testTheAggregateDecidesForTwoChildren()
{
    std::vector<double> recourses;
    recourses.push_back(3.0);
    recourses.push_back(4.0);
    std::vector<std::string> cutLog;
    const pf_BendersOutcome outcome =
        runFloorMaster("pf_benders_master_two_below", "cbc", 5.0, recourses, 10, &cutLog);
    check(outcome.status == pf_SolveStatus::Optimal,
          std::string("two children below theta, sum above it -> optimal (status was ")
              + pf_SolveStatusToString(outcome.status) + ")");
    checkNear(outcome.objectiveValue, 7.0, 1.0e-9, "the aggregate drives the loop to 7");
    check(outcome.optimalityCuts == 1, "the one aggregate (theta >= 7) was installed");
    bool aggregateInstalled = false;
    for (std::size_t i = 0U; i < cutLog.size(); ++i)
    {
        if (cutLog[i].find("child=<aggregate> kind=optimality_cut installed=1 violation=2") != std::string::npos
            && cutLog[i].find("children=2") != std::string::npos)
        {
            aggregateInstalled = true;
        }
    }
    check(aggregateInstalled, "round 1's aggregate of BOTH children was violated by 2 and installed");
    check(!hasDiagnosticContaining(outcome, "stalled"), "no stall");
}

// One child: its "not violated" is the aggregate's. A recourse equal to
// theta's floor installs nothing and converges in the round, exactly as a
// child-side skip would (the single-child trajectory is the same either way).
void testOneChildAtThetaInstallsNothing()
{
    std::vector<std::string> cutLog;
    const pf_BendersOutcome outcome =
        runFloorMaster("pf_benders_master_one_at_theta", "cbc", 5.0, std::vector<double>(1, 5.0), 10, &cutLog);
    check(outcome.status == pf_SolveStatus::Optimal, "one child at theta converges");
    check(outcome.iterations == 1, "in one round");
    check(outcome.optimalityCuts == 0, "its cut, sent, is not installed (not violated)");
}

// c_theta = 2 and a recourse 8e-7 above theta: the aggregate is
// inside the tolerance (not installed) while the gap, 2 x 8e-7 = 1.6e-6, is
// outside it -- so a convergence test on the gap would refuse while a stall
// test on nothing-installed fired: Feasible. One quantity: Optimal.
void testConvergenceAndStallAgreeAtThetaCostTwo()
{
    OsiClpSolverInterface builder;
    CoinPackedMatrix matrix(false, 0, 0);
    matrix.setDimensions(0, 2);
    { CoinPackedVector row; row.insert(0, 1.0); matrix.appendRow(row); }
    const double columnLower[2] = { 0.0, 0.0 };
    const double columnUpper[2] = { 1.0, 1.0e30 };
    const double objective[2]   = { 1.0, 2.0 };
    const double rowLower[1]    = { -1.0e30 };
    const double rowUpper[1]    = { 1.0e30 };
    builder.loadProblem(matrix, columnLower, columnUpper, objective, rowLower, rowUpper);
    builder.setIntParam(OsiNameDiscipline, 1);
    builder.setColName(0, "y");
    builder.setColName(1, "pf_theta");
    builder.setRowName(0, "y_row");
    builder.writeMps("pf_benders_master_ctheta2_align", "mps", 0.0);

    pf_BendersConfig config;
    config.masterMpsPath = "pf_benders_master_ctheta2_align.mps";
    config.engine = "cbc";
    config.convergenceTolerance = 1.0e-6;
    pf_BendersChild child;
    child.index = 0; child.nodeId = "only"; child.couplingNames.push_back("y");
    config.children.push_back(child);
    pf_BendersMaster master;
    if (!master.setup(config)) { check(false, "the c_theta = 2 master sets up"); return; }

    pf_BendersOutcome outcome;
    master.run(
        [](const pf_BendersChild&, unsigned long, const pf_AllocationPayload&) { return true; },
        [](unsigned long, std::vector<pf_BendersResponse>& responses) -> bool
        { responses.clear(); responses.push_back(constantOptimalityCut(0, 8.0e-7)); return true; },
        []() {},
        [](const std::string&) {},
        outcome);
    std::printf("  c_theta=2 alignment: status=%s gap=%.9g rounds=%d\n",
                pf_SolveStatusToString(outcome.status), outcome.gap, outcome.iterations);
    check(outcome.status == pf_SolveStatus::Optimal,
          std::string("install, convergence and stall read one quantity at c_theta = 2 (status was ")
              + pf_SolveStatusToString(outcome.status) + ")");
    checkNear(outcome.gap, 1.6e-6, 1.0e-12, "the published gap is c_theta x the shortfall");
}

// THE ENGINE DOUBLE: an LP engine whose
// solve SUCCEEDS with status Unknown and iterationLimit=true, objective 0 and a
// correctly sized primal ({0, 0} for y and pf_theta) -- what Clp abandoned or
// HiGHS at a limit hands back, and what no knob makes Clp do on this model.
// Everything but solveLp is the registry's clp (the double is never asked to
// load a model: the container setup() loads is always the registry's).
class LpEngineDouble : public pf_SolverEngineBackend
{
public:
    explicit LpEngineDouble(pf_EngineStatus status) : m_Status(status) {}
    const char* name() const override { return "clp"; }
    pf_EngineCaps caps() const override { return pf_SolverEngineRegistry::create("clp")->caps(); }
    pf_Status solveLp(OsiSolverInterface& model, bool, pf_EngineSolveResult& out) override
    {
        out = pf_EngineSolveResult();
        out.status = m_Status;
        out.iterationLimit = (m_Status != pf_EngineStatus::Optimal);
        out.objective = 0.0;
        out.primal.assign(static_cast<std::size_t>(model.getNumCols()), 0.0);
        return pf_Status::success();
    }
private:
    pf_EngineStatus m_Status;
};

pf_BendersOutcome runLpDoubleMaster(const char* mpsName, pf_EngineStatus status)
{
    pf_BendersConfig config;
    config.masterMpsPath = writeFloorMasterMps(mpsName, 0.0);
    config.engine = "clp";
    config.convergenceTolerance = 1.0e-6;
    config.iterationLimit = 1;
    config.engineFactory = [status](const std::string&) -> std::unique_ptr<pf_SolverEngineBackend>
        { return std::unique_ptr<pf_SolverEngineBackend>(new LpEngineDouble(status)); };
    pf_BendersChild child;
    child.index = 0; child.nodeId = "only"; child.couplingNames.push_back("y");
    config.children.push_back(child);

    pf_BendersOutcome outcome;
    pf_BendersMaster master;
    if (!master.setup(config)) { check(false, std::string(mpsName) + ": sets up"); return outcome; }
    master.run(
        [](const pf_BendersChild&, unsigned long, const pf_AllocationPayload&) { return true; },
        [](unsigned long, std::vector<pf_BendersResponse>& responses) -> bool
        { responses.clear(); responses.push_back(constantOptimalityCut(0, 3.0)); return true; },
        []() {},
        [](const std::string&) {},
        outcome);
    std::printf("  %s: status=%s lower=%.9g upper=%.9g rounds=%d\n", mpsName,
                pf_SolveStatusToString(outcome.status), outcome.lowerBound, outcome.upperBound,
                outcome.iterations);
    for (std::size_t i = 0U; i < outcome.diagnostics.size(); ++i)
    {
        std::printf("    diagnostic: %s\n", outcome.diagnostics[i].c_str());
    }
    return outcome;
}

void testLpMasterWithoutAProofIsNotOptimal()
{
    // The double's Unknown: not a verdict of Optimal, and its objective is
    // never a lower bound. A loop that took LB = 0 from it would go on
    // to its iteration limit exactly as the Optimal control does.
    const pf_BendersOutcome unproven =
        runLpDoubleMaster("pf_benders_master_lp_unknown", pf_EngineStatus::Unknown);
    check(unproven.status == pf_SolveStatus::Error,
          std::string("an LP master solve without a proof is the MIP arm's error (status was ")
              + pf_SolveStatusToString(unproven.status) + ")");
    check(hasDiagnosticContaining(unproven, "engine=clp; termination=unknown"),
          "the error names the engine and its termination");
    check(unproven.lowerBound == -std::numeric_limits<double>::infinity(),
          "the unproven objective was never taken as a lower bound");

    // The Optimal control: the same double proving optimality is accepted.
    const pf_BendersOutcome proven =
        runLpDoubleMaster("pf_benders_master_lp_optimal", pf_EngineStatus::Optimal);
    check(proven.status == pf_SolveStatus::IterationLimit,
          std::string("control: an Optimal LP solve is a verdict; the loop runs to its limit (status was ")
              + pf_SolveStatusToString(proven.status) + ")");
    checkNear(proven.lowerBound, 0.0, 1.0e-12, "control: its objective is the lower bound");
}

// A LOOP TERMINAL REACHES THE ENVELOPE: the outcome's
// named cause becomes ONE service error -- scope as given ("overall" at a
// root), category solver, the code, the detail -- which is what makes the
// application exit 9. An outcome that names no cause yields none.
void testLoopCauseBecomesOneServiceError()
{
    const pf_BendersOutcome negative =
        runFloorMaster("pf_benders_master_cause_neggap", "cbc", 0.0, std::vector<double>(1, -5.0), 10);
    check(negative.causeCode == pf_ErrorCodes::BendersNegativeGap,
          "the negative-gap terminal names its cause on the outcome (got '" + negative.causeCode + "')");
    pf_ResultsServiceError error;
    check(pf_BendersCauseServiceError(negative, 1038U, "overall", error),
          "an outcome with a cause yields a service error");
    check(error.scope == "overall", "its scope is the envelope's, overall at a root");
    check(error.category == "solver", "its category is solver");
    check(error.code == pf_ErrorCodes::BendersNegativeGap, "its code is the cause's");
    check(error.originServiceId == 1038U, "its origin is the master's service");
    check(error.detail.find("BELOW the lower bound") != std::string::npos,
          "its detail is the cause's detail");
    check(error.iterCount == 1U, "it carries the campaign's round count");

    const pf_BendersOutcome unproven =
        runLpDoubleMaster("pf_benders_master_cause_lp_unknown", pf_EngineStatus::Unknown);
    check(unproven.causeCode == pf_ErrorCodes::BendersMasterUnproven,
          "the LP arm's error names benders.master_unproven (got '" + unproven.causeCode + "')");

    const pf_BendersOutcome converged =
        runFloorMaster("pf_benders_master_cause_none", "cbc", 5.0, std::vector<double>(1, 5.0), 10);
    pf_ResultsServiceError none;
    none.code = "untouched";
    check(converged.causeCode.empty(), "a converged loop names no cause");
    check(!pf_BendersCauseServiceError(converged, 1038U, "overall", none) && none.code == "untouched",
          "an outcome without a cause yields no service error");
}

// THE MASTER'S OWN FAILURE HAS ITS OWN
// CODE, ON BOTH ARMS. The MIP double: an integral engine whose solve SUCCEEDS
// with status Unknown. Neither arm leaves causeCode empty (exit 7) or names a
// child's solver.invalid_result.
class MipEngineDouble : public pf_SolverEngineBackend
{
public:
    const char* name() const override { return "cbc"; }
    pf_EngineCaps caps() const override { return pf_SolverEngineRegistry::create("cbc")->caps(); }
    pf_Status solveMip(OsiSolverInterface& model, pf_EngineSolveResult& out) override
    {
        out = pf_EngineSolveResult();
        out.status = pf_EngineStatus::Unknown;
        out.objective = 0.0;
        out.primal.assign(static_cast<std::size_t>(model.getNumCols()), 0.0);
        return pf_Status::success();
    }
};

pf_BendersOutcome runMipDoubleMaster(const char* mpsName)
{
    pf_BendersConfig config;
    config.masterMpsPath = writeFloorMasterMps(mpsName, 0.0);
    config.engine = "cbc";
    config.convergenceTolerance = 1.0e-6;
    config.iterationLimit = 1;
    config.engineFactory = [](const std::string&) -> std::unique_ptr<pf_SolverEngineBackend>
        { return std::unique_ptr<pf_SolverEngineBackend>(new MipEngineDouble()); };
    pf_BendersChild child;
    child.index = 0; child.nodeId = "only"; child.couplingNames.push_back("y");
    config.children.push_back(child);

    pf_BendersOutcome outcome;
    pf_BendersMaster master;
    if (!master.setup(config)) { check(false, std::string(mpsName) + ": sets up"); return outcome; }
    master.run(
        [](const pf_BendersChild&, unsigned long, const pf_AllocationPayload&) { return true; },
        [](unsigned long, std::vector<pf_BendersResponse>& responses) -> bool
        { responses.clear(); responses.push_back(constantOptimalityCut(0, 3.0)); return true; },
        []() {},
        [](const std::string&) {},
        outcome);
    std::printf("  %s: status=%s cause=%s detail=%s\n", mpsName,
                pf_SolveStatusToString(outcome.status), outcome.causeCode.c_str(), outcome.causeDetail.c_str());
    return outcome;
}

void testTheMastersOwnFailureHasItsOwnCode()
{
    const pf_BendersOutcome arms[2] = {
        runMipDoubleMaster("pf_benders_master_unproven_mip"),
        runLpDoubleMaster("pf_benders_master_unproven_lp", pf_EngineStatus::Unknown) };
    const char* const armName[2] = { "the MIP arm", "the LP arm" };
    const char* const fields[2] = { "engine=cbc; termination=unknown", "engine=clp; termination=unknown" };
    for (int arm = 0; arm < 2; ++arm)
    {
        const pf_BendersOutcome& outcome = arms[arm];
        const std::string label = std::string("arm ") + armName[arm];
        check(outcome.status == pf_SolveStatus::Error, label + ": the verdict Error ends the campaign in error");
        check(outcome.causeCode == pf_ErrorCodes::BendersMasterUnproven,
              label + ": the cause is benders.master_unproven (got '" + outcome.causeCode + "')");
        check(outcome.causeCode != pf_ErrorCodes::SolverInvalidResult,
              label + ": never a child's solver.invalid_result");
        check(outcome.causeDetail.find(fields[arm]) != std::string::npos,
              label + ": the detail names the engine and its termination");
        pf_ResultsServiceError error;
        check(pf_BendersCauseServiceError(outcome, 1038U, "overall", error)
                  && error.code == pf_ErrorCodes::BendersMasterUnproven && error.category == "solver"
                  && error.scope == "overall",
              label + ": ONE service error, scope overall, category solver, the code");
    }
}

// The floor master (min y + pf_theta,
// pf_theta >= thetaLower) and ONE child answering a constant recourse whose
// payload reports (or does not report) its provable floor.
pf_BendersOutcome runFloorProofMaster(const char* mpsName, double thetaLower, double recourse,
                                      bool reportsFloor, double floor, const std::string& column,
                                      std::vector<std::string>& cutLog)
{
    pf_BendersConfig config;
    config.masterMpsPath = writeFloorMasterMps(mpsName, thetaLower);
    config.engine = "cbc";
    config.convergenceTolerance = 1.0e-6;
    config.iterationLimit = 10;
    pf_BendersChild child;
    child.index = 0; child.nodeId = "leaf_a"; child.couplingNames.push_back("y");
    config.children.push_back(child);

    pf_BendersOutcome outcome;
    pf_BendersMaster master;
    if (!master.setup(config)) { check(false, std::string(mpsName) + ": sets up"); return outcome; }
    master.run(
        [](const pf_BendersChild&, unsigned long, const pf_AllocationPayload&) { return true; },
        [=](unsigned long, std::vector<pf_BendersResponse>& responses) -> bool
        {
            responses.clear();
            pf_BendersResponse response = constantOptimalityCut(0, recourse);
            if (reportsFloor) pf_StampRecourseFloor(response.payload, floor, column);
            responses.push_back(response);
            return true;
        },
        []() {},
        [&cutLog](const std::string& line) { cutLog.push_back(line); },
        outcome);
    std::printf("  %s: status=%s rounds=%d cause=%s\n", mpsName,
                pf_SolveStatusToString(outcome.status), outcome.iterations, outcome.causeCode.c_str());
    return outcome;
}

bool hasLineContaining(const std::vector<std::string>& lines, const std::string& needle)
{
    for (std::size_t i = 0U; i < lines.size(); ++i)
    {
        if (lines[i].find(needle) != std::string::npos) return true;
    }
    return false;
}

void testTheAuthoredFloorIsProvedAtRoundOne()
{
    const double inf = std::numeric_limits<double>::infinity();

    // xxr5's shape: authored 0, the child reports none (x unbounded above at
    // cost -1) -> the floor cannot be proved: ONE named cause, at round 1.
    std::vector<std::string> log;
    const pf_BendersOutcome none =
        runFloorProofMaster("pf_benders_master_floor_none", 0.0, -5.0, true, -inf, "x", log);
    check(none.status == pf_SolveStatus::Error, "authored 0 over a reported none ends in error");
    check(none.causeCode == pf_ErrorCodes::BendersThetaFloorUnproven,
          "the cause is benders.theta_floor_unproven (got '" + none.causeCode + "')");
    check(none.iterations == 1, "at round 1");
    check(none.causeDetail.find("authored is 0") != std::string::npos
              && none.causeDetail.find("column x") != std::string::npos,
          "the detail names the authored floor and the child's unbounded column");
    check(hasLineContaining(log, "PF_BENDERS_FLOOR round=1 authored=0 reported=none proved=0"),
          "the floor record says what was compared");

    // A finite floor above the sum: authored 0 over a reported -45.
    log.clear();
    const pf_BendersOutcome above =
        runFloorProofMaster("pf_benders_master_floor_above", 0.0, -5.0, true, -45.0, "", log);
    check(above.causeCode == pf_ErrorCodes::BendersThetaFloorUnproven,
          "authored 0 over a reported -45 is not proved");

    // neg-ben-free's shape: authored -1000 over -45 -> proved, and the loop
    // runs to the oracle (-5).
    log.clear();
    const pf_BendersOutcome proved =
        runFloorProofMaster("pf_benders_master_floor_proved", -1000.0, -5.0, true, -45.0, "", log);
    check(proved.status == pf_SolveStatus::Optimal,
          std::string("authored -1000 over -45 is proved and the loop converges (status was ")
              + pf_SolveStatusToString(proved.status) + ")");
    checkNear(proved.objectiveValue, -5.0, 1.0e-9, "to the recourse -5");
    check(hasLineContaining(log, "PF_BENDERS_FLOOR round=1 authored=-1000 reported=-45 proved=1"),
          "the proved floor is recorded");

    // A payload without the field: unknown, no floor terminal. (Authored 0
    // over a recourse of -5 then reaches the negative-gap guard, which is
    // the other of the two guards.)
    log.clear();
    const pf_BendersOutcome unknown =
        runFloorProofMaster("pf_benders_master_floor_unknown", 0.0, -5.0, false, 0.0, "", log);
    check(unknown.causeCode != pf_ErrorCodes::BendersThetaFloorUnproven,
          "an unknown floor ends nothing");
    check(unknown.causeCode == pf_ErrorCodes::BendersNegativeGap,
          "the negative-gap guard still catches the binding floor");
    check(hasLineContaining(log, "reported=unknown proved=unknown"),
          "the unknown floor is recorded as unknown");
}

// rayscale-ben's loop over the floor master (y in [0,1]
// scaled up: the master here is min y + pf_theta with y in [0,10]). The child
// answers a feasibility cut 1e-7 y >= 7e-7 (rayscale's certificate, normalized)
// below y = 7, and above it the recourse 10 - y as the cut theta + y >= 10.
pf_BendersOutcome runRayscaleMaster(const char* mpsName, bool certificateCertifies,
                                    std::vector<std::string>& cutLog)
{
    OsiClpSolverInterface builder;
    CoinPackedMatrix matrix(false, 0, 0);
    matrix.setDimensions(0, 2);
    { CoinPackedVector row; row.insert(0, 1.0); matrix.appendRow(row); }
    const double columnLower[2] = { 0.0, 0.0 };
    const double columnUpper[2] = { 10.0, 1.0e30 };
    const double objective[2]   = { 1.0, 1.0 };
    const double rowLower[1]    = { -1.0e30 };
    const double rowUpper[1]    = { 1.0e30 };
    builder.loadProblem(matrix, columnLower, columnUpper, objective, rowLower, rowUpper);
    builder.setIntParam(OsiNameDiscipline, 1);
    builder.setColName(0, "y");
    builder.setColName(1, "pf_theta");
    builder.setRowName(0, "y_row");
    builder.writeMps(mpsName, "mps", 0.0);

    pf_BendersConfig config;
    config.masterMpsPath = std::string(mpsName) + ".mps";
    config.engine = "clp";
    config.convergenceTolerance = 1.0e-6;   // the default: NOT what installs a certificate
    config.iterationLimit = 8;
    pf_BendersChild child;
    child.index = 0; child.nodeId = "leaf_a"; child.couplingNames.push_back("y");
    config.children.push_back(child);

    pf_BendersOutcome outcome;
    pf_BendersMaster master;
    if (!master.setup(config)) { check(false, std::string(mpsName) + ": sets up"); return outcome; }
    std::vector<pf_AllocationPayload> pending(1);
    master.run(
        [&pending](const pf_BendersChild&, unsigned long, const pf_AllocationPayload& allocation)
        { pending[0] = allocation; return true; },
        [&pending, certificateCertifies](unsigned long, std::vector<pf_BendersResponse>& responses) -> bool
        {
            responses.clear();
            double y = 0.0;
            pending[0].find("y", y);
            pf_BendersResponse response;
            response.childIndex = 0;
            response.answered = true;
            if (y < 7.0 - 1.0e-9)
            {
                response.subproblemFeasible = false;
                response.payload.kind = pf_CutKind::Feasibility;
                response.payload.cut.sense = ">=";
                // A certificate cuts y-hat off; a cut its child failed to
                // orient (y >= -1) is satisfied at y-hat and installs nothing.
                response.payload.cut.rhs = certificateCertifies ? 7.0e-7 : -1.0e-7;
                response.payload.cut.coeffs.push_back({ "y", 1.0e-7 });
            }
            else
            {
                response = constantOptimalityCut(0, 10.0 - y);
                response.payload.cut.rhs = 10.0;
                response.payload.cut.coeffs[1].value = 1.0;
            }
            responses.push_back(response);
            return true;
        },
        []() {},
        [&cutLog](const std::string& line) { cutLog.push_back(line); },
        outcome);
    std::printf("  %s: status=%s objective=%.9g rounds=%d feasibilityCuts=%d cause=%s\n", mpsName,
                pf_SolveStatusToString(outcome.status), outcome.objectiveValue, outcome.iterations,
                outcome.feasibilityCuts, outcome.causeCode.c_str());
    return outcome;
}

void testTheCertificateInstallsAndNoRoundRepeats()
{
    // The certificate, violated by 7e-7 (below the 1e-6 stopping
    // tolerance), is installed at the default and the loop reaches 10.
    std::vector<std::string> log;
    const pf_BendersOutcome rayscale = runRayscaleMaster("pf_benders_master_rayscale", true, log);
    check(rayscale.status == pf_SolveStatus::Optimal,
          std::string("rayscale's certificate is installed and the loop converges (status was ")
              + pf_SolveStatusToString(rayscale.status) + ")");
    checkNear(rayscale.objectiveValue, 10.0, 1.0e-6, "to the oracle 10");
    check(rayscale.feasibilityCuts == 1, "one feasibility cut, installed at round 1");
    check(hasLineContaining(log, "PF_CUT round=1 child=leaf_a kind=feasibility_cut installed=1 violation=7e-07"),
          "round 1 installs the 7e-7 certificate");

    // A rejected certificate (satisfied at y-hat) ends the campaign in
    // ONE round with one named cause, not identical rounds to the cap of 8.
    log.clear();
    const pf_BendersOutcome stuck = runRayscaleMaster("pf_benders_master_noprogress", false, log);
    check(stuck.status == pf_SolveStatus::Error, "a round that installs nothing for an infeasible child is an error");
    check(stuck.causeCode == pf_ErrorCodes::BendersNoProgress,
          "the cause is benders.no_progress (got '" + stuck.causeCode + "')");
    check(stuck.iterations == 1, "in one round, not eight");
    check(stuck.causeDetail.find("child 'leaf_a'") != std::string::npos
              && stuck.causeDetail.find("violation is") != std::string::npos
              && stuck.causeDetail.find("install threshold") != std::string::npos
              && stuck.causeDetail.find("error bound") != std::string::npos,
          "the detail names the child, the violation, the threshold and the violation's error bound");
    check(stuck.causeDetail.find("answered infeasible and no feasibility cut was installed") != std::string::npos
              && stuck.causeDetail.find("reason=no_certificate") != std::string::npos,
          "the no-certificate case keeps its wording and says reason=no_certificate");
}

// xxr2's leaf behind a master over g in [0,10]
// (min -g + pf_theta), so round 1's allocation is g = 10, where xxr2 is
// infeasible (its optimum is g = 9). The child answers each round with the
// shape it is given: the (-1,30) non-certificate (its cut g >= 11 would make
// the master infeasible: a wrong answer believed), a cut pf_ValidateCut
// rejects, or the hand certificate (1,-10) (g <= 9, then feasible at 9).
enum class ChildShape { NonCertificate, RejectedCut, Certificate };

pf_LinkingSystem xxr2LeafSystem()
{
    pf_LinkingSystem system;
    system.linkingNames.push_back("g");
    system.rows.push_back(std::vector<double>{ -1.0 });  system.rowRhs.push_back(-8.0);
    system.rows.push_back(std::vector<double>{ 0.0 });   system.rowRhs.push_back(0.1);
    return system;
}

pf_BendersResponse xxr2Answer(int childIndex, ChildShape shape, const pf_AllocationPayload& allocation)
{
    pf_BendersResponse response;
    response.childIndex = childIndex;
    response.answered = true;
    double g = 0.0;
    allocation.find("g", g);
    if (shape == ChildShape::Certificate && g <= 9.0 + 1.0e-9)
    {
        response.subproblemFeasible = true;
        response.qualityMetric = 0.0;
        response.payload.kind = pf_CutKind::Optimality;
        response.payload.cut.sense = ">=";
        response.payload.cut.rhs = 0.0;
        response.payload.cut.coeffs.push_back({ pf_BendersThetaName(), 1.0 });
        response.payload.cut.coeffs.push_back({ "g", 0.0 });
        response.payload.hasRecourseCost = true;
        response.payload.recourseCost = 0.0;
        return response;
    }
    response.subproblemFeasible = false;
    response.payload.kind = pf_CutKind::Feasibility;
    if (shape == ChildShape::RejectedCut)
    {
        response.payload.cut.sense = ">=";
        response.payload.cut.rhs = std::nan("");   // pf_ValidateCut refuses a non-finite rhs
        response.payload.cut.coeffs.push_back({ "g", 1.0 });
        return response;
    }
    pf_RayOrientation orientation;
    const std::vector<double> ray = (shape == ChildShape::NonCertificate)
        ? std::vector<double>{ -1.0, 30.0 } : std::vector<double>{ 1.0, -10.0 };
    pf_MakeOrientedFeasibilityCut(xxr2LeafSystem(), ray, std::vector<char>{ 'G', 'E' }, allocation,
                                  response.payload.cut, orientation);
    pf_StampCertificate(response.payload, orientation);
    return response;
}

pf_BendersOutcome runXxr2Master(const char* mpsName, const std::vector<ChildShape>& shapes, int iterationLimit,
                                std::vector<std::string>& cutLog, int roundsAfterIncumbentLimit = 0)
{
    OsiClpSolverInterface builder;
    CoinPackedMatrix matrix(false, 0, 0);
    matrix.setDimensions(0, 2);
    { CoinPackedVector row; row.insert(0, 1.0); matrix.appendRow(row); }
    const double columnLower[2] = { 0.0, 0.0 };
    const double columnUpper[2] = { 10.0, 1.0e30 };
    const double objective[2]   = { -1.0, 1.0 };
    const double rowLower[1]    = { -1.0e30 };
    const double rowUpper[1]    = { 1.0e30 };
    builder.loadProblem(matrix, columnLower, columnUpper, objective, rowLower, rowUpper);
    builder.setIntParam(OsiNameDiscipline, 1);
    builder.setColName(0, "g");
    builder.setColName(1, "pf_theta");
    builder.setRowName(0, "g_row");
    builder.writeMps(mpsName, "mps", 0.0);

    pf_BendersConfig config;
    config.masterMpsPath = std::string(mpsName) + ".mps";
    config.engine = "clp";
    config.convergenceTolerance = 1.0e-6;
    config.iterationLimit = iterationLimit;
    config.roundsAfterIncumbentLimit = roundsAfterIncumbentLimit;
    for (std::size_t k = 0U; k < shapes.size(); ++k)
    {
        pf_BendersChild child;
        child.index = static_cast<int>(k);
        child.nodeId = std::string("leaf_") + static_cast<char>('a' + k);
        child.couplingNames.push_back("g");
        config.children.push_back(child);
    }

    pf_BendersOutcome outcome;
    pf_BendersMaster master;
    if (!master.setup(config)) { check(false, std::string(mpsName) + ": sets up"); return outcome; }
    std::vector<pf_AllocationPayload> pending(shapes.size());
    master.run(
        [&pending](const pf_BendersChild& child, unsigned long, const pf_AllocationPayload& allocation)
        { pending[static_cast<std::size_t>(child.index)] = allocation; return true; },
        [&pending, &shapes](unsigned long, std::vector<pf_BendersResponse>& responses) -> bool
        {
            responses.clear();
            for (std::size_t k = 0U; k < shapes.size(); ++k)
            {
                responses.push_back(xxr2Answer(static_cast<int>(k), shapes[k], pending[k]));
            }
            return true;
        },
        []() {},
        [&cutLog](const std::string& line) { cutLog.push_back(line); },
        outcome);
    std::printf("  %s: status=%s rounds=%d feasibilityCuts=%d cause=%s\n", mpsName,
                pf_SolveStatusToString(outcome.status), outcome.iterations, outcome.feasibilityCuts,
                outcome.causeCode.c_str());
    for (std::size_t i = 0U; i < cutLog.size(); ++i)
    {
        if (cutLog[i].compare(0, 6, "PF_CUT") == 0) std::printf("    %s\n", cutLog[i].c_str());
    }
    return outcome;
}

void testANonCertificateIsNeverInstalled()
{
    std::vector<std::string> log;
    const pf_BendersOutcome outcome =
        runXxr2Master("pf_benders_master_noncertificate", std::vector<ChildShape>{ ChildShape::NonCertificate }, 5, log);
    check(hasLineContaining(log, "PF_CUT round=1 child=leaf_a kind=feasibility_cut installed=0")
              && hasLineContaining(log, "reason=invalid_certificate"),
          "the (-1,30) cut is NOT installed: installed=0 reason=invalid_certificate");
    check(outcome.feasibilityCuts == 0, "no feasibility cut went in");
    check(outcome.status != pf_SolveStatus::Infeasible,
          "the master is never made infeasible by a cut that is not a certificate");

    // The control: the hand certificate (1,-10) installs g <= 9 and the loop
    // reaches xxr2's optimum, -9 + 0 (the master's own objective at g = 9).
    log.clear();
    const pf_BendersOutcome control =
        runXxr2Master("pf_benders_master_certificate", std::vector<ChildShape>{ ChildShape::Certificate }, 5, log);
    check(control.status == pf_SolveStatus::Optimal && control.feasibilityCuts == 1,
          std::string("control: a certificate installs and the loop converges (status was ")
              + pf_SolveStatusToString(control.status) + ")");
    checkNear(control.objectiveValue, -9.0, 1.0e-9, "control: at g = 9");

    // The refused non-certificate ends the round, naming the rows.
    check(outcome.status == pf_SolveStatus::Error && outcome.iterations == 1
              && outcome.causeCode == pf_ErrorCodes::BendersNoProgress,
          "a round whose only cut is not a certificate ends by benders.no_progress at round 1");
    check(outcome.causeDetail.find("reason=invalid_certificate") != std::string::npos
              && outcome.causeDetail.find("rows=0") != std::string::npos
              && outcome.causeDetail.find("child 'leaf_a'") != std::string::npos,
          "the detail names the child, the rows and reason=invalid_certificate");
}

// A cut pf_ValidateCut rejects every round ends the round, rather than
// repeating it to the cap with nothing infeasible and nothing installed. A
// round that installs anything beside a rejected cut continues.
void testARejectedCutEndsTheRound()
{
    std::vector<std::string> log;
    const pf_BendersOutcome rejected =
        runXxr2Master("pf_benders_master_rejected", std::vector<ChildShape>{ ChildShape::RejectedCut }, 5, log);
    check(rejected.status == pf_SolveStatus::Error && rejected.causeCode == pf_ErrorCodes::BendersNoProgress,
          std::string("a rejected cut every round ends by benders.no_progress (status was ")
              + pf_SolveStatusToString(rejected.status) + ", cause '" + rejected.causeCode + "')");
    check(rejected.iterations == 1, "at round 1, not at the cap of 5");
    check(rejected.causeDetail.find("reason=rejected_cut") != std::string::npos
              && rejected.causeDetail.find("child 'leaf_a'") != std::string::npos
              && rejected.causeDetail.find("pf_ValidateCut") != std::string::npos,
          "the detail names the child, the validator's refusal and reason=rejected_cut");

    // leaf_a rejected, leaf_b's certificate installs g <= 9 at round 1: progress,
    // no terminal. Round 2 (g = 9): leaf_b answers feasibly, leaf_a's cut is
    // rejected again, nothing is installed (no aggregate forms while a child's
    // answer is refused), and THAT round ends.
    log.clear();
    const pf_BendersOutcome mixed = runXxr2Master(
        "pf_benders_master_rejected_beside",
        std::vector<ChildShape>{ ChildShape::RejectedCut, ChildShape::Certificate }, 5, log);
    check(hasLineContaining(log, "PF_BENDERS_BOUND round=1 lb=-10 ub=inf gap=inf installed=1"),
          "round 1 installed the certificate beside the rejected cut and continued");
    check(mixed.iterations == 2 && mixed.causeCode == pf_ErrorCodes::BendersNoProgress
              && mixed.causeDetail.find("round 2") != std::string::npos
              && mixed.causeDetail.find("reason=rejected_cut") != std::string::npos,
          "the first round that installs nothing ends it (round 2, reason=rejected_cut)");
}

//---------------------------------------------------------------------------
// A one-row master, min y + thetaCost * pf_theta with y in
// [0, 1] (INTEGER when asked) and pf_theta >= 0, written to MPS for setup().
//---------------------------------------------------------------------------
std::string writeReview1MasterMps(const char* mpsName, double thetaCost, bool integerY)
{
    OsiClpSolverInterface builder;
    CoinPackedMatrix matrix(false, 0, 0);
    matrix.setDimensions(0, 2);
    { CoinPackedVector row; row.insert(0, 1.0); matrix.appendRow(row); }
    // notheta-ben's theta_floor: the row that keeps pf_theta in the file when
    // the objective gives it nothing.
    { CoinPackedVector row; row.insert(1, 1.0); matrix.appendRow(row); }
    const double columnLower[2] = { 0.0, 0.0 };
    const double columnUpper[2] = { 1.0, 1.0e30 };
    const double objective[2]   = { 1.0, thetaCost };
    const double rowLower[2]    = { -1.0e30, 0.0 };
    const double rowUpper[2]    = { 1.0e30, 1.0e30 };
    builder.loadProblem(matrix, columnLower, columnUpper, objective, rowLower, rowUpper);
    builder.setIntParam(OsiNameDiscipline, 1);
    builder.setColName(0, "y");
    builder.setColName(1, "pf_theta");
    builder.setRowName(0, "y_row");
    builder.setRowName(1, "theta_floor");
    if (integerY) builder.setInteger(0);
    builder.writeMps(mpsName, "mps", 0.0);
    return std::string(mpsName) + ".mps";
}

pf_BendersOutcome runRootEpigraphMaster(const char* mpsName, double thetaCost, bool isRoot,
                                        int& published)
{
    pf_BendersConfig config;
    config.masterMpsPath = writeReview1MasterMps(mpsName, thetaCost, true);
    config.engine = "cbc";
    config.convergenceTolerance = 1.0e-6;
    config.iterationLimit = 5;
    config.isRoot = isRoot;
    pf_BendersChild child;
    child.index = 0; child.nodeId = "leaf_a"; child.couplingNames.push_back("y");
    config.children.push_back(child);

    published = 0;
    pf_BendersOutcome outcome;
    pf_BendersMaster master;
    if (!master.setup(config)) { check(false, std::string(mpsName) + ": sets up"); return outcome; }
    master.run(
        [&published](const pf_BendersChild&, unsigned long, const pf_AllocationPayload&)
        { ++published; return true; },
        [](unsigned long, std::vector<pf_BendersResponse>& responses) -> bool
        { responses.clear(); responses.push_back(constantOptimalityCut(0, 40.0)); return true; },
        []() {},
        [](const std::string&) {},
        outcome);
    std::printf("  %s: status=%s rounds=%d cause=%s\n", mpsName,
                pf_SolveStatusToString(outcome.status), outcome.iterations, outcome.causeCode.c_str());
    return outcome;
}

// notheta-ben's shape: a resource ROOT whose objective
// gives pf_theta nothing drops the children's recourse (2.0 for 42). The root
// refuses it at round 1, before any master solve or any allocation, with ONE
// named cause that becomes ONE service error; a negative coefficient is
// refused by the same rule and the sign is named. A master that is not the
// root (or a caller that never set the flag) skips the floor proof and runs
// its rounds.
void testARootCostsItsEpigraph()
{
    int published = 0;
    const pf_BendersOutcome zero =
        runRootEpigraphMaster("pf_benders_master_root_theta0", 0.0, true, published);
    check(zero.status == pf_SolveStatus::Error, "a root with c_theta = 0 ends in error");
    check(zero.causeCode == pf_ErrorCodes::BendersRootEpigraphUncosted,
          "the cause is benders.root_epigraph_uncosted (got '" + zero.causeCode + "')");
    check(zero.iterations == 1, "at round 1");
    check(published == 0, "before any allocation is published");
    check(zero.causeDetail.find("round 1") != std::string::npos
              && zero.causeDetail.find("zero (or none)") != std::string::npos,
          "the detail names the round and the zero coefficient");
    pf_ResultsServiceError error;
    check(pf_BendersCauseServiceError(zero, 1038U, "overall", error)
              && error.code == pf_ErrorCodes::BendersRootEpigraphUncosted,
          "ONE service error carries the cause");

    const pf_BendersOutcome negative =
        runRootEpigraphMaster("pf_benders_master_root_thetaneg", -1.0, true, published);
    check(negative.causeCode == pf_ErrorCodes::BendersRootEpigraphUncosted,
          "a negative c_theta is refused by the same rule");
    check(negative.causeDetail.find("NEGATIVE coefficient (-1)") != std::string::npos,
          "and the sign is named");

    const pf_BendersOutcome mid =
        runRootEpigraphMaster("pf_benders_master_mid_theta0", 0.0, false, published);
    check(mid.causeCode != pf_ErrorCodes::BendersRootEpigraphUncosted
              && mid.causeCode != pf_ErrorCodes::BendersThetaFloorUnproven,
          "a zero-cost epigraph that is not a root keeps its skip (got '"
              + mid.causeCode + "')");
    check(published > 0, "and runs its rounds");

    const pf_BendersOutcome costed =
        runRootEpigraphMaster("pf_benders_master_root_theta1", 1.0, true, published);
    check(costed.causeCode != pf_ErrorCodes::BendersRootEpigraphUncosted,
          "a root that costs its epigraph is untouched");
    check(costed.status == pf_SolveStatus::Optimal, "and converges");
    checkNear(costed.objectiveValue, 40.0, 1.0e-9, "to master 0 plus recourse 40");
}

// An LP engine double that PROVES its relaxation
// optimal and answers y = yValue on the master's integer column y, pf_theta 0.
class RelaxationEngineDouble : public pf_SolverEngineBackend
{
public:
    explicit RelaxationEngineDouble(double yValue) : m_Y(yValue) {}
    const char* name() const override { return "clp"; }
    pf_EngineCaps caps() const override { return pf_SolverEngineRegistry::create("clp")->caps(); }
    pf_Status solveLp(OsiSolverInterface& model, bool, pf_EngineSolveResult& out) override
    {
        out = pf_EngineSolveResult();
        out.status = pf_EngineStatus::Optimal;
        out.objective = m_Y;
        out.primal.assign(static_cast<std::size_t>(model.getNumCols()), 0.0);
        out.primal[0] = m_Y;
        return pf_Status::success();
    }
private:
    double m_Y;
};

pf_BendersOutcome runRelaxationMaster(const char* mpsName, double yValue, int& published)
{
    pf_BendersConfig config;
    config.masterMpsPath = writeReview1MasterMps(mpsName, 1.0, true);
    config.engine = "clp";
    config.convergenceTolerance = 1.0e-6;
    config.iterationLimit = 1;
    config.isRoot = true;
    config.engineFactory = [yValue](const std::string&) -> std::unique_ptr<pf_SolverEngineBackend>
        { return std::unique_ptr<pf_SolverEngineBackend>(new RelaxationEngineDouble(yValue)); };
    pf_BendersChild child;
    child.index = 0; child.nodeId = "leaf_a"; child.couplingNames.push_back("y");
    config.children.push_back(child);

    published = 0;
    pf_BendersOutcome outcome;
    pf_BendersMaster master;
    if (!master.setup(config)) { check(false, std::string(mpsName) + ": sets up"); return outcome; }
    master.run(
        [&published](const pf_BendersChild&, unsigned long, const pf_AllocationPayload&)
        { ++published; return true; },
        [](unsigned long, std::vector<pf_BendersResponse>& responses) -> bool
        { responses.clear(); responses.push_back(constantOptimalityCut(0, 3.0)); return true; },
        []() {},
        [](const std::string&) {},
        outcome);
    std::printf("  %s: status=%s rounds=%d cause=%s\n", mpsName,
                pf_SolveStatusToString(outcome.status), outcome.iterations, outcome.causeCode.c_str());
    return outcome;
}

// xx_d1_clp_master_relax's shape: clp at a master over
// integer columns returns y2 = 0.5, and an envelope that believed it would say
// `optimal 37.999...` for 40. A fractional integer column after an Optimal LP verdict ends the
// round in error with ONE named cause naming the engine, the round, the
// column and its value; an INTEGRAL relaxation is the integer optimum and
// takes the Optimal verdict.
void testARelaxationIsNeverOptimal()
{
    int published = 0;
    const pf_BendersOutcome half = runRelaxationMaster("pf_benders_master_relax_half", 0.5, published);
    check(half.status == pf_SolveStatus::Error, "y = 0.5 on an integer column ends in error");
    check(half.causeCode == pf_ErrorCodes::EngineMasterRelaxation,
          "the cause is engine.master_relaxation (got '" + half.causeCode + "')");
    check(half.causeDetail.find("round 1") != std::string::npos
              && half.causeDetail.find("engine=clp") != std::string::npos
              && half.causeDetail.find("column=y") != std::string::npos
              && half.causeDetail.find("value=0.5") != std::string::npos,
          "the detail names the round, the engine, the column and its value");
    check(published == 0, "the fractional point is never published as an allocation");
    pf_ResultsServiceError error;
    check(pf_BendersCauseServiceError(half, 1038U, "overall", error)
              && error.code == pf_ErrorCodes::EngineMasterRelaxation,
          "ONE service error carries the cause");

    const pf_BendersOutcome whole = runRelaxationMaster("pf_benders_master_relax_whole", 1.0, published);
    check(whole.causeCode != pf_ErrorCodes::EngineMasterRelaxation,
          "an integral relaxation is not refused");
    check(whole.status == pf_SolveStatus::IterationLimit && published == 1,
          std::string("it takes the Optimal verdict and runs its round as before (status was ")
              + pf_SolveStatusToString(whole.status) + ")");

    const pf_BendersOutcome close = runRelaxationMaster("pf_benders_master_relax_tol", 1.0 - 5.0e-7, published);
    check(close.causeCode != pf_ErrorCodes::EngineMasterRelaxation,
          "within kIntegralityTolerance (1e-6) a column is integral");
}

//---------------------------------------------------------------------------
// THE CODEC'S CERTIFIER TABLE IS THE REGISTRY'S.
// pf_EngineNameProvesStatuses is a table because the codec cannot link the
// engines; this target links every one of them, so it is where the table is
// compared with caps().proofStatuses for EVERY registered engine -- a new
// engine, or a changed bit, fails here rather than drifting silently.
//---------------------------------------------------------------------------
// A MID'S ROUND CAP COUNTS FROM ITS FIRST FEASIBLE INCUMBENT.
//
// (a) xxr2's certificate shape: round 1 allocates g = 10, the child is
// infeasible and the certificate g <= 9 is installed; round 2 (g = 9) is the
// first round every child answers feasible. Under a plain round cap
// (iterationLimit 1) the loop stops after round 1
// with NO incumbent; with roundsAfterIncumbentLimit 1 the
// feasibility cut costs nothing, round 2 forms the incumbent and the loop
// ends there converged.
//
// (b) the Robot cell under roundsAfterIncumbentLimit 1: the incumbent's OWN
// round counts, so the loop stops at the head of the round after it, status
// IterationLimit, holding that incumbent -- exactly one round after it, however
// many feasibility rounds came first.
void testTheCapCountsFromTheFirstIncumbent()
{
    std::vector<std::string> log;
    const pf_BendersOutcome oldCap = runXxr2Master(
        "pf_benders_master_mid1_oldcap", std::vector<ChildShape>{ ChildShape::Certificate }, 1, log);
    check(oldCap.status == pf_SolveStatus::IterationLimit && oldCap.iterations == 1
              && oldCap.primalValues.empty(),
          "(a) a cap of 1 counted from round 1 stops after the feasibility cut with no incumbent");

    log.clear();
    const pf_BendersOutcome counted = runXxr2Master(
        "pf_benders_master_mid1_counted", std::vector<ChildShape>{ ChildShape::Certificate }, 8, log, 1);
    check(counted.status == pf_SolveStatus::Optimal && counted.iterations == 2
              && !counted.primalValues.empty(),
          std::string("(a) with the cap counted from the incumbent, round 1's feasibility cut does "
                      "not count and round 2 converges with an incumbent (status was ")
              + pf_SolveStatusToString(counted.status) + ")");
    double g = -1.0;
    for (std::size_t i = 0U; i < counted.primalValues.size(); ++i)
    {
        if (counted.primalValues[i].name == "g") g = counted.primalValues[i].value;
    }
    checkNear(g, 9.0, 1.0e-6, "(a) the incumbent is g = 9");

    // (b)
    const std::string mpsPath = writeMasterMps("pf_benders_master_mid1_robots");
    pf_BendersConfig config;
    config.masterMpsPath = mpsPath;
    config.engine = "cbc";
    config.convergenceTolerance = 1.0e-9;
    config.iterationLimit = 50;
    config.roundsAfterIncumbentLimit = 1;
    pf_BendersChild robotA;
    robotA.index = 0; robotA.nodeId = "robot_a";
    robotA.couplingNames.push_back("y1");
    robotA.couplingNames.push_back("y2");
    pf_BendersChild robotB;
    robotB.index = 1; robotB.nodeId = "robot_b";
    robotB.couplingNames.push_back("z1");
    robotB.couplingNames.push_back("z2");
    config.children.push_back(robotA);
    config.children.push_back(robotB);

    pf_BendersMaster master;
    if (!master.setup(config)) { check(false, "(b) the robot cell sets up"); return; }
    Robot a("y1", "y2");
    Robot b("z1", "z2");
    std::vector<pf_AllocationPayload> pending(2);
    std::vector<std::string> boundLog;
    pf_BendersOutcome outcome;
    master.run(
        [&pending](const pf_BendersChild& child, unsigned long,
                   const pf_AllocationPayload& allocation) -> bool
        { pending[static_cast<std::size_t>(child.index)] = allocation; return true; },
        [&a, &b, &pending](unsigned long, std::vector<pf_BendersResponse>& responses) -> bool
        {
            responses.clear();
            for (int index = 0; index < 2; ++index)
            {
                pf_BendersResponse response;
                response.childIndex = index;
                Robot& robot = (index == 0) ? a : b;
                response.answered = robot.answer(pending[static_cast<std::size_t>(index)],
                                                 response.payload,
                                                 response.subproblemFeasible,
                                                 response.qualityMetric);
                responses.push_back(response);
            }
            return true;
        },
        []() {},
        [&boundLog](const std::string& line) { boundLog.push_back(line); },
        outcome);

    // The first round whose bound line carries a finite ub is the incumbent's.
    int firstIncumbentRound = 0;
    for (std::size_t i = 0U; i < boundLog.size() && firstIncumbentRound == 0; ++i)
    {
        if (boundLog[i].compare(0, 16, "PF_BENDERS_BOUND") != 0) continue;
        if (boundLog[i].find("ub=inf") != std::string::npos) continue;
        const std::string::size_type at = boundLog[i].find("round=");
        if (at != std::string::npos) firstIncumbentRound = std::atoi(boundLog[i].c_str() + at + 6);
    }
    std::printf("  (b): status=%s rounds=%d first_incumbent_round=%d\n",
                pf_SolveStatusToString(outcome.status), outcome.iterations, firstIncumbentRound);
    check(firstIncumbentRound > 0 && !outcome.primalValues.empty(),
          "(b) the robot cell forms an incumbent");
    check(outcome.status == pf_SolveStatus::Optimal
              || (outcome.status == pf_SolveStatus::IterationLimit
                  && outcome.iterations == firstIncumbentRound),
          "(b) under a cap of 1 the loop stops at the incumbent's own round (or converged there)");
    check(firstIncumbentRound > 1,
          "(b) and feasibility rounds came first, none of which counted");
}

void testTheCertifierTableIsTheRegistrys()
{
    const std::vector<std::string> names = pf_SolverEngineRegistry::names();
    check(!names.empty(), "the registry lists its engines");
    for (std::size_t i = 0U; i < names.size(); ++i)
    {
        const std::unique_ptr<pf_SolverEngineBackend> engine =
            pf_SolverEngineRegistry::create(names[i]);
        check(engine != nullptr, "registered engine '" + names[i] + "' constructs");
        if (!engine) continue;
        check(engine->caps().proofStatuses == pf_EngineNameProvesStatuses(names[i]),
              "the codec's table agrees with " + names[i] + "'s caps().proofStatuses");
    }
    check(!pf_EngineNameProvesStatuses("cuopt"), "cuopt cannot certify");
    check(pf_EngineNameProvesStatuses("symphony"), "symphony, the default certifier, can");
    check(!pf_EngineNameProvesStatuses("dip") && !pf_EngineNameProvesStatuses("custom"),
          "a name with no adapter has no proof");
}

//---------------------------------------------------------------------------
// A child's feasibility cut names `ghost`, a column the
// master does not declare: installCut() refuses it with LookupFailed, and the
// loop returns that failure. The CAUSE must travel with the outcome -- the
// manager builds the envelope's serviceErrors from pf_BendersCauseServiceError()
// -- so the code and the column name reach the record instead of a generic
// Error (the seam: childIndex 0, answered, subproblemFeasible false).
//---------------------------------------------------------------------------
void testAGhostColumnCutNamesItsCause()
{
    std::vector<std::string> log;
    OsiClpSolverInterface builder;
    CoinPackedMatrix matrix(false, 0, 0);
    matrix.setDimensions(0, 2);
    { CoinPackedVector row; row.insert(0, 1.0); matrix.appendRow(row); }
    const double columnLower[2] = { 0.0, 0.0 };
    const double columnUpper[2] = { 10.0, 1.0e30 };
    const double objective[2]   = { -1.0, 1.0 };
    const double rowLower[1]    = { -1.0e30 };
    const double rowUpper[1]    = { 1.0e30 };
    builder.loadProblem(matrix, columnLower, columnUpper, objective, rowLower, rowUpper);
    builder.setIntParam(OsiNameDiscipline, 1);
    builder.setColName(0, "g");
    builder.setColName(1, "pf_theta");
    builder.setRowName(0, "g_row");
    builder.writeMps("pf_benders_master_ghost", "mps", 0.0);

    pf_BendersConfig config;
    config.masterMpsPath = "pf_benders_master_ghost.mps";
    config.engine = "clp";
    config.convergenceTolerance = 1.0e-6;
    config.iterationLimit = 5;
    pf_BendersChild child;
    child.index = 0; child.nodeId = "leaf_a"; child.couplingNames.push_back("g");
    config.children.push_back(child);

    pf_BendersResponse ghost;
    ghost.childIndex = 0;
    ghost.answered = true;
    ghost.subproblemFeasible = false;
    ghost.payload.kind = pf_CutKind::Feasibility;
    ghost.payload.certificate = true;
    ghost.payload.cut.sense = ">=";
    ghost.payload.cut.rhs = 1.0;
    ghost.payload.cut.coeffs.push_back({ "ghost", 1.0 });
    check(static_cast<bool>(pf_ValidateCut(ghost.payload)),
          "the ghost cut passes pf_ValidateCut (well formed; only the name is foreign)");

    pf_BendersOutcome outcome;
    pf_BendersMaster master;
    if (!master.setup(config)) { check(false, "the ghost master sets up"); return; }
    const pf_Status ran = master.run(
        [](const pf_BendersChild&, unsigned long, const pf_AllocationPayload&) { return true; },
        [&ghost](unsigned long, std::vector<pf_BendersResponse>& responses) -> bool
        { responses.clear(); responses.push_back(ghost); return true; },
        []() {},
        [&log](const std::string& line) { log.push_back(line); },
        outcome);
    const std::string ranCode = (!ran && ran.error()) ? ran.error()->code : std::string();
    const std::string ranMessage = (!ran && ran.error()) ? ran.error()->message : std::string();
    std::printf("  ran=%d code=%s message=%s status=%s cause=%s detail=%s\n",
                static_cast<bool>(ran) ? 1 : 0, ranCode.c_str(), ranMessage.c_str(),
                pf_SolveStatusToString(outcome.status), outcome.causeCode.c_str(),
                outcome.causeDetail.c_str());
    check(!ran && ranCode == pf_ErrorCodes::LookupFailed
              && ranMessage.find("'ghost'") != std::string::npos,
          "run() returns the structured LookupFailed naming 'ghost'");
    check(outcome.causeCode == pf_ErrorCodes::LookupFailed
              && outcome.causeDetail.find("ghost") != std::string::npos,
          "the outcome carries the cause (code and column), not a bare failure");
    pf_ResultsServiceError record;
    check(pf_BendersCauseServiceError(outcome, 1038U, "overall", record)
              && record.code == pf_ErrorCodes::LookupFailed
              && record.detail.find("ghost") != std::string::npos,
          "the envelope's record names the code and the column");
}

//*****************************************************************
//  AN OVER-CEILING RECOURSE IS NO INCUMBENT. min 10 y + theta, y in
//  [0, 1], theta >= 0, the child's recourse Q(y) = 2 - 2 y (its cut
//  theta + 2 y >= 2), theta held to 1 three ways: theta's own upper
//  bound (kind 0), a row theta <= 1 (kind 1), a row y + theta <= 1
//  (kind 2). Round 1 allocates (0, 0), which completes to (0, 2): over
//  the ceiling, not an incumbent, so one round ends at the limit with
//  none (bound 0). Ten rounds reach 6 at (0.5, 1) for kinds 0 and 1,
//  and 10 at y = 1 for kind 2. Under a ceiling of 3 the point (0, 2)
//  is an incumbent at once: 2, then optimal 2.
//*****************************************************************
bool runEpigraphCeilingCase(int kind, double ceiling, int limit, bool hasIncumbent, double expectedObjective,
                            pf_SolveStatus expectedStatus)
{
    // a file of this process and this case alone
    static int caseNumber = 0;
    const std::filesystem::path path = std::filesystem::temp_directory_path()
        / ("pf_epigraph_" + std::to_string(::getpid()) + "_" + std::to_string(++caseNumber) + ".mps");
    {
        std::ofstream file(path);
        file << "NAME          P08\nROWS\n N  COST\n L  YCAP\n";
        if (kind != 0) file << " L  TCAP\n";
        file << "COLUMNS\n    y         COST      10\n    y         YCAP      1\n";
        if (kind == 2) file << "    y         TCAP      1\n";
        file << "    pf_theta  COST      1\n";
        if (kind != 0) file << "    pf_theta  TCAP      1\n";
        file << "RHS\n    RHS       YCAP      1\n";
        if (kind != 0) file << "    RHS       TCAP      " << ceiling << '\n';
        file << "BOUNDS\n LO BND       y         0\n UP BND       y         1\n LO BND       pf_theta  0\n";
        if (kind == 0) file << " UP BND       pf_theta  " << ceiling << '\n';
        file << "ENDATA\n";
        if (!file) { check(false, "the epigraph ceiling's master model is written"); return false; }
    }
    pf_BendersConfig config;
    config.masterMpsPath = path.string();
    config.engine = "clp";
    config.isRoot = true;
    config.iterationLimit = limit;
    pf_BendersChild child;
    child.index = 0;
    child.nodeId = "leaf";
    child.couplingNames.push_back("y");
    config.children.push_back(child);
    pf_BendersMaster master;
    const pf_Status setup = master.setup(config);
    std::filesystem::remove(path);
    if (!setup) { check(false, "the epigraph ceiling's master sets up"); return false; }

    double allocated = 0.0;
    pf_BendersOutcome outcome;
    const pf_Status ran = master.run(
        [&](const pf_BendersChild&, unsigned long, const pf_AllocationPayload& request)
        {
            for (const pf_AllocationValue& value : request.values)
                if (value.name == "y") allocated = value.value;
            return true;
        },
        [&](unsigned long, std::vector<pf_BendersResponse>& replies)
        {
            pf_BendersResponse reply;
            reply.childIndex = 0;
            reply.answered = true;
            reply.subproblemFeasible = true;
            reply.qualityMetric = 2.0 - 2.0 * allocated;
            reply.payload.kind = pf_CutKind::Optimality;
            reply.payload.hasRecourseCost = true;
            reply.payload.recourseCost = reply.qualityMetric;
            reply.payload.hasRecourseFloor = true;
            reply.payload.recourseFloor = 0.0;
            reply.payload.cut.sense = ">=";
            reply.payload.cut.rhs = 2.0;
            reply.payload.cut.coeffs.push_back({ "pf_theta", 1.0 });
            reply.payload.cut.coeffs.push_back({ "y", 2.0 });
            replies.assign(1U, reply);
            return true;
        }, {}, {}, outcome);
    std::cout << "ceiling_kind=" << kind << " ceiling=" << ceiling << " limit=" << limit
              << " status=" << pf_SolveStatusToString(outcome.status) << " objective=" << outcome.objectiveValue
              << " incumbent=" << !outcome.primalValues.empty() << '\n';
    const int before = g_Failures;
    check(static_cast<bool>(ran), "the epigraph ceiling's run returns");
    check(outcome.status == expectedStatus, "the epigraph ceiling's status");
    check(std::fabs(outcome.lowerBound - (limit == 1 ? 0.0 : expectedObjective)) < 1.0e-9,
          "the epigraph ceiling's bound");
    check(!outcome.primalValues.empty() == hasIncumbent, "an incumbent exactly when the point keeps the ceiling");
    if (hasIncumbent)
        check(std::fabs(outcome.objectiveValue - expectedObjective) < 1.0e-9, "the epigraph ceiling's objective");
    else
        check(std::isinf(outcome.upperBound) && outcome.upperBound > 0.0,
              "an over-ceiling point did not become the upper bound");
    return g_Failures == before;
}

void testAnOverCeilingRecourseIsNoIncumbent()
{
    runEpigraphCeilingCase(0, 1.0, 1, false, 0.0, pf_SolveStatus::IterationLimit);
    runEpigraphCeilingCase(1, 1.0, 1, false, 0.0, pf_SolveStatus::IterationLimit);
    runEpigraphCeilingCase(2, 1.0, 1, false, 0.0, pf_SolveStatus::IterationLimit);
    runEpigraphCeilingCase(0, 1.0, 10, true, 6.0, pf_SolveStatus::Optimal);
    runEpigraphCeilingCase(1, 1.0, 10, true, 6.0, pf_SolveStatus::Optimal);
    runEpigraphCeilingCase(2, 1.0, 10, true, 10.0, pf_SolveStatus::Optimal);
    runEpigraphCeilingCase(0, 3.0, 1, true, 2.0, pf_SolveStatus::IterationLimit);
    runEpigraphCeilingCase(0, 3.0, 10, true, 2.0, pf_SolveStatus::Optimal);
}

// THE SNAPPED POINT IS THE POINT. A master with y in [0.2, 1], z held at 0.2, pf_theta >= 0 and the row
// balance: pf_theta - 1e8 y + 1e8 z <= 1. Its engine (a double) answers y = 0.19999999999999998, one rounding under
// its floor -- HiGHS's own answer on such an LP -- z = 0.2, pf_theta = 0. One child, coupled on y, answers recourse 1.
// The raised-epigraph check reads the row at pf_theta = 1: at the engine's y it is 1 + 1e8 x 2.7755575615628914e-17
// = 1 + 2.78e-9, above 1 by more than 1e-9 x max(1, 1), so the point fits no master row and the round forms no
// incumbent; at the snapped y = 0.2 the row is met exactly. So the allocation the child is sent, the row check and the
// plan published all carry y = 0.2, and the snap is recorded.
class FloorRoundingEngineDouble : public pf_SolverEngineBackend
{
public:
    const char* name() const override { return "clp"; }
    pf_EngineCaps caps() const override { return pf_SolverEngineRegistry::create("clp")->caps(); }
    pf_Status solveLp(OsiSolverInterface& model, bool, pf_EngineSolveResult& out) override
    {
        out = pf_EngineSolveResult();
        out.status = pf_EngineStatus::Optimal;
        out.primal.assign(static_cast<std::size_t>(model.getNumCols()), 0.0);
        out.primal[0] = std::nextafter(0.2, 0.0);
        out.primal[1] = 0.2;
        out.primal[2] = 0.0;
        out.objective = out.primal[0];
        return pf_Status::success();
    }
};

void testTheSnappedPointIsThePlan()
{
    const char* const mpsName = "pf_benders_master_snap";
    {
        OsiClpSolverInterface builder;
        CoinPackedMatrix matrix(false, 0, 0);
        matrix.setDimensions(0, 3);
        { CoinPackedVector row; row.insert(0, -1.0e8); row.insert(1, 1.0e8); row.insert(2, 1.0); matrix.appendRow(row); }
        { CoinPackedVector row; row.insert(2, 1.0); matrix.appendRow(row); }
        const double columnLower[3] = { 0.2, 0.2, 0.0 };
        const double columnUpper[3] = { 1.0, 0.2, 1.0e30 };
        const double objective[3]   = { 1.0, 0.0, 1.0 };
        const double rowLower[2]    = { -1.0e30, 0.0 };
        const double rowUpper[2]    = { 1.0, 1.0e30 };
        builder.loadProblem(matrix, columnLower, columnUpper, objective, rowLower, rowUpper);
        builder.setIntParam(OsiNameDiscipline, 1);
        builder.setColName(0, "y");
        builder.setColName(1, "z");
        builder.setColName(2, "pf_theta");
        builder.setRowName(0, "balance");
        builder.setRowName(1, "theta_floor");
        builder.writeMps(mpsName, "mps", 0.0);
    }
    pf_BendersConfig config;
    config.masterMpsPath = std::string(mpsName) + ".mps";
    config.engine = "clp";      // the LP master's path; the double stands in for the engine's answer
    config.convergenceTolerance = 1.0e-6;
    config.iterationLimit = 1;
    config.isRoot = true;
    config.engineFactory = [](const std::string&) -> std::unique_ptr<pf_SolverEngineBackend>
        { return std::unique_ptr<pf_SolverEngineBackend>(new FloorRoundingEngineDouble()); };
    pf_BendersChild child;
    child.index = 0; child.nodeId = "leaf_a"; child.couplingNames.push_back("y");
    config.children.push_back(child);

    double sent = -1.0;
    std::vector<std::string> log;
    pf_BendersOutcome outcome;
    pf_BendersMaster master;
    if (!master.setup(config)) { check(false, "the snap master sets up"); return; }
    master.run(
        [&sent](const pf_BendersChild&, unsigned long, const pf_AllocationPayload& allocation)
        { if (!allocation.values.empty()) sent = allocation.values[0].value; return true; },
        [](unsigned long, std::vector<pf_BendersResponse>& responses) -> bool
        { responses.clear(); responses.push_back(constantOptimalityCut(0, 1.0)); return true; },
        []() {},
        [&log](const std::string& line) { log.push_back(line); },
        outcome);
    double planned = -1.0;
    for (std::size_t k = 0U; k < outcome.primalValues.size(); ++k)
    {
        if (outcome.primalValues[k].name == "y") planned = outcome.primalValues[k].value;
    }
    bool recorded = false;
    double largest = -1.0, ownCost = -1.0, children = -1.0, atMost = -1.0, masterPart = 0.0;
    std::string moves;
    for (std::size_t k = 0U; k < log.size(); ++k)
    {
        if (log[k].find("PF_BENDERS_SNAP round=1 columns=1 largest=") == 0U)
        {
            recorded = true;
            std::sscanf(log[k].c_str(), "PF_BENDERS_SNAP round=1 columns=1 largest=%lf cost_change_at_most=%lf", &largest, &ownCost);
        }
        if (log[k].find("PF_BENDERS_SNAP_COST round=1 ") == 0U)
        {
            double own = -1.0;
            std::sscanf(log[k].c_str(), "PF_BENDERS_SNAP_COST round=1 own=%lf children=%lf cost_change_at_most=%lf master_part=%lf",
                        &own, &children, &atMost, &masterPart);
            const std::string::size_type at = log[k].find(" moves=");
            if (at != std::string::npos) moves = log[k].substr(at + 7U);
        }
    }
    std::printf("  snap cost: largest=%.17g cost_change_at_most=%.17g children=%.17g after the answers=%.17g\n",
                largest, ownCost, children, atMost);
    // y costs 1 and is the one column moved, so the cost the move can change is the move itself; the child's
    // constant cut has no slope on y, so the answers add nothing
    check(largest > 0.0 && ownCost == largest, "the snap's cost figure is |c_y| x |move| = the move (y costs 1)");
    check(children == 0.0 && atMost == ownCost, "after the answers: no slope from a constant cut, the figure unchanged");
    // the master's part of the plan's cost moves by c_y x (the snapped y less the engine's y): y costs 1 and is
    // sent as the snapped 0.2, so the part is the signed move, as large as the largest move
    std::printf("  snap cost: master_part=%.17g moves=%s\n", masterPart, moves.c_str());
    check(std::fabs(masterPart) == largest, "the master's part the snap applied is c_y x the signed move of y");
    check(moves.rfind("y:", 0) == 0U && moves.size() > 6U && moves.compare(moves.size() - 4U, 4U, ":1:0") == 0,
          "the record names the moved column y with its cost 1 and the active cuts' slope 0");
    std::printf("  snap: sent y=%.17g planned y=%.17g status=%s recorded=%d\n", sent, planned,
                pf_SolveStatusToString(outcome.status), recorded ? 1 : 0);
    check(sent == 0.2, "the allocation sent carries y = 0.2, the snapped value");
    check(planned == 0.2, "the plan published carries y = 0.2: the row check met it at the snapped point");
    check(recorded, "the snap is recorded (PF_BENDERS_SNAP round=1 columns=1)");
}

// THE PLAN AND ITS BOUND. A master of a few columns and rows, an engine double that answers a given point (and,
// where the case says so, the solve's row duals or a search bound), one child whose optimality cut
// theta + slope y >= rhs is evaluated at the allocation it is sent: its cost there is rhs - slope x y.
struct PlanColumn { const char* name; double lower, upper, cost; };
struct PlanRow { std::vector<std::pair<int, double> > terms; double lower, upper; const char* name; };

struct PlanAnswer
{
    std::vector<double> point;
    bool hasDuals = false;
    std::vector<double> duals;           // one per row, >= convention
    bool hasBound = false;
    double bound = 0.0;                  // an integer engine's search bound
    bool leavesNothingOnTheModel = false;
};

class PlanEngineDouble : public pf_SolverEngineBackend
{
public:
    PlanEngineDouble(const std::string& name, const PlanAnswer& answer, double objective)
        : m_Name(name), m_Answer(answer), m_Objective(objective) {}
    const char* name() const override { return m_Name.c_str(); }
    pf_EngineCaps caps() const override { return pf_SolverEngineRegistry::create(m_Name)->caps(); }
    bool solvesCallerModel() const override { return !m_Answer.leavesNothingOnTheModel; }
    pf_Status solveLp(OsiSolverInterface&, bool, pf_EngineSolveResult& out) override { return answer(out); }
    pf_Status solveMip(OsiSolverInterface&, pf_EngineSolveResult& out) override { return answer(out); }
private:
    pf_Status answer(pf_EngineSolveResult& out)
    {
        out = pf_EngineSolveResult();
        out.status = pf_EngineStatus::Optimal;
        out.primal = m_Answer.point;
        out.objective = m_Objective;
        out.bound = m_Answer.hasBound ? m_Answer.bound : m_Objective;
        out.hasDuals = m_Answer.hasDuals;
        out.duals = m_Answer.duals;
        return pf_Status::success();
    }
    std::string m_Name;
    PlanAnswer m_Answer;
    double m_Objective;
};

struct PlanRun
{
    pf_BendersOutcome outcome;
    std::vector<std::string> log;
    double sent = std::nan("");
};

void writePlanMaster(const char* mpsName, const std::vector<PlanColumn>& columns, const std::vector<PlanRow>& rows)
{
    OsiClpSolverInterface builder;
    const double inf = builder.getInfinity();
    CoinPackedMatrix matrix(false, 0, 0);
    matrix.setDimensions(0, static_cast<int>(columns.size()));
    std::vector<double> rowLower, rowUpper, lower, upper, cost;
    for (const PlanRow& r : rows)
    {
        CoinPackedVector row;
        for (const std::pair<int, double>& t : r.terms) row.insert(t.first, t.second);
        matrix.appendRow(row);
        rowLower.push_back(r.lower <= -1.0e30 ? -inf : r.lower);
        rowUpper.push_back(r.upper >= 1.0e30 ? inf : r.upper);
    }
    for (const PlanColumn& c : columns)
    {
        lower.push_back(c.lower);
        upper.push_back(c.upper >= 1.0e30 ? inf : c.upper);
        cost.push_back(c.cost);
    }
    builder.loadProblem(matrix, lower.data(), upper.data(), cost.data(), rowLower.data(), rowUpper.data());
    builder.setIntParam(OsiNameDiscipline, 1);
    for (std::size_t j = 0U; j < columns.size(); ++j) builder.setColName(static_cast<int>(j), columns[j].name);
    for (std::size_t i = 0U; i < rows.size(); ++i) builder.setRowName(static_cast<int>(i), rows[i].name);
    builder.writeMps(mpsName, "mps", 0.0);
}

// One round's campaign over the master \p mpsName; \p withDouble false runs the registry's own engine.
PlanRun runPlanCase(const char* mpsName, const char* engine, const std::vector<PlanColumn>& columns,
                    const std::vector<PlanRow>& rows, const PlanAnswer& answer, bool withDouble,
                    double slope, double cutRhs, int iterationLimit = 3)
{
    writePlanMaster(mpsName, columns, rows);
    double objective = 0.0;
    for (std::size_t j = 0U; j < columns.size() && j < answer.point.size(); ++j) objective += columns[j].cost * answer.point[j];
    pf_BendersConfig config;
    config.masterMpsPath = std::string(mpsName) + ".mps";
    config.engine = engine;
    config.convergenceTolerance = 1.0e-6;
    config.iterationLimit = iterationLimit;
    config.isRoot = true;
    if (withDouble)
    {
        const std::string engineName = engine;
        config.engineFactory = [engineName, answer, objective](const std::string&) -> std::unique_ptr<pf_SolverEngineBackend>
            { return std::unique_ptr<pf_SolverEngineBackend>(new PlanEngineDouble(engineName, answer, objective)); };
    }
    pf_BendersChild child;
    child.index = 0; child.nodeId = "leaf_a"; child.couplingNames.push_back("y");
    config.children.push_back(child);
    PlanRun run;
    pf_BendersMaster master;
    if (!master.setup(config)) { check(false, std::string(mpsName) + ": the master sets up"); return run; }
    double* const sent = &run.sent;
    master.run(
        [sent](const pf_BendersChild&, unsigned long, const pf_AllocationPayload& allocation)
        { if (!allocation.values.empty()) *sent = allocation.values[0].value; return true; },
        [sent, slope, cutRhs](unsigned long, std::vector<pf_BendersResponse>& responses) -> bool
        {
            const double recourse = cutRhs - slope * *sent;
            pf_BendersResponse response;
            response.childIndex = 0;
            response.answered = true;
            response.subproblemFeasible = true;
            response.qualityMetric = recourse;
            response.payload.kind = pf_CutKind::Optimality;
            response.payload.cut.sense = ">=";
            response.payload.cut.rhs = cutRhs;
            pf_CutCoefficient theta; theta.name = pf_BendersThetaName(); theta.value = 1.0;
            response.payload.cut.coeffs.push_back(theta);
            pf_CutCoefficient y; y.name = "y"; y.value = slope;
            response.payload.cut.coeffs.push_back(y);
            response.payload.hasRecourseCost = true;
            response.payload.recourseCost = recourse;
            responses.clear();
            responses.push_back(response);
            return true;
        },
        []() {},
        [&run](const std::string& line) { run.log.push_back(line); },
        run.outcome);
    std::printf("  %s: sent y=%.17g status=%s objective=%.17g bound=%.17g gap=%.17g cause=%s\n", mpsName, run.sent,
                pf_SolveStatusToString(run.outcome.status), run.outcome.objectiveValue, run.outcome.lowerBound,
                run.outcome.gap, run.outcome.causeCode.empty() ? "-" : run.outcome.causeCode.c_str());
    if (!run.outcome.causeDetail.empty()) std::printf("    cause detail: %s\n", run.outcome.causeDetail.c_str());
    return run;
}

// The first line of the run's records that begins with \p prefix, or "".
std::string planRecord(const PlanRun& run, const std::string& prefix)
{
    for (const std::string& line : run.log) if (line.compare(0, prefix.size(), prefix) == 0) return line;
    return std::string();
}

// The number a record carries after " <field>=", or NaN.
double planRecordNumber(const std::string& line, const std::string& field)
{
    const std::string::size_type at = line.find(" " + field + "=");
    if (at == std::string::npos) return std::nan("");
    return std::strtod(line.c_str() + at + field.size() + 2U, nullptr);
}

bool planSaid(const PlanRun& run, const std::string& text)
{
    for (const std::string& d : run.outcome.diagnostics) if (d.find(text) != std::string::npos) return true;
    return run.outcome.causeDetail.find(text) != std::string::npos;
}

// THE BOUND STANDS UNDER THE PLAN. Where the master takes its engine's values to their columns' bounds, the plan
// published is the snapped point and its cost; the bound published beside it is a lower bound on what the master can
// reach, never the engine's objective at a point outside the bounds; and the word rests on the two.
void testTheBoundStandsUnderThePlan()
{
    const double big = 1.0e30;
    // 1. LINEAR, THE SNAP RAISES THE MASTER'S OWN COST. y in [0.2, 1] costing 1000, tf: theta >= 1, the engine's
    //    y = 0.2 - 5e-8 with the row's dual 1. The plan is y = 0.2, theta = 1: 1000 x 0.2 + 1 = 201. The bound from the
    //    dual side is u'b plus each column's least term: 1 x 1 + (1000 - 0) x 0.2 + (1 - 1) x theta = 201, rounded
    //    outward; the engine's objective at its own point, 200.99995, is no bound on the plan's 201.
    {
        PlanAnswer a; a.point = { 0.2 - 5.0e-8, 1.0 }; a.hasDuals = true; a.duals = { 1.0 };
        const PlanRun r = runPlanCase("pf_benders_plan_1", "clp", { { "y", 0.2, 1.0, 1000.0 }, { "pf_theta", 0.0, big, 1.0 } },
                                      { { { { 1, 1.0 } }, 1.0, big, "tf" } }, a, true, 0.0, 1.0);
        check(r.outcome.status == pf_SolveStatus::Optimal, "1: the plan is proven optimal");
        checkNear(r.outcome.objectiveValue, 201.0, 1.0e-9, "1: the published objective is the plan's cost 201");
        check(r.outcome.lowerBound <= 201.0 && r.outcome.lowerBound >= 201.0 - 1.0e-9,
              "1: the bound is the dual side's 201, rounded outward, not the engine's 200.99995");
        check(planRecord(r, "PF_BENDERS_LB_SOURCE round=1 source=dual_objective ").size() > 0U,
              "1: the round's record says the bound was made on the dual side");
    }
    // 2. LINEAR, THE SNAP LOWERS THE MASTER'S OWN COST. y in [0, 1] costing 1000, z held at 1, need: y - z >= 0,
    //    tf: theta >= 1; the engine's y = 1 + 5e-8, duals 1000 and 1. The plan is y = 1, theta = 1, cost 1001; the dual
    //    side gives 1000 x 0 + 1 x 1 + (0 + 1000) x z at its value 1 = 1001. The engine's objective, 1001.00005, stands
    //    above the plan by 5e-5: published as the bound, the gap is negative beyond the tolerance.
    {
        PlanAnswer a; a.point = { 1.0 + 5.0e-8, 1.0, 1.0 }; a.hasDuals = true; a.duals = { 1000.0, 1.0 };
        const PlanRun r = runPlanCase("pf_benders_plan_2", "clp",
                                      { { "y", 0.0, 1.0, 1000.0 }, { "z", 1.0, 1.0, 0.0 }, { "pf_theta", 0.0, big, 1.0 } },
                                      { { { { 0, 1.0 }, { 1, -1.0 } }, 0.0, big, "need" }, { { { 2, 1.0 } }, 1.0, big, "tf" } },
                                      a, true, 0.0, 1.0);
        check(r.outcome.status == pf_SolveStatus::Optimal && r.outcome.causeCode.empty(),
              "2: the plan the snap made cheaper is proven optimal, not benders.negative_gap");
        checkNear(r.outcome.objectiveValue, 1001.0, 1.0e-9, "2: the published objective is the snapped plan's 1001");
        check(r.outcome.lowerBound <= 1001.0 && r.outcome.lowerBound >= 1001.0 - 1.0e-9,
              "2: the bound is the dual side's 1001, not the engine's 1001.00005");
    }
    // 3. LINEAR, A STEEP CUT. y in [0.2, 1] costing 1, tf: theta >= 1, the engine's y = 0.2 - 5e-8, the dual 1; the
    //    child's cut theta + 1e6 y >= 200001 costs 1 at the snapped y = 0.2. The plan costs 0.2 + 1 = 1.2 and the dual
    //    side gives 1 + 1 x 0.2 = 1.2: a bound made on the dual side needs no slope figure.
    {
        PlanAnswer a; a.point = { 0.2 - 5.0e-8, 1.0 }; a.hasDuals = true; a.duals = { 1.0 };
        const PlanRun r = runPlanCase("pf_benders_plan_3", "clp", { { "y", 0.2, 1.0, 1.0 }, { "pf_theta", 0.0, big, 1.0 } },
                                      { { { { 1, 1.0 } }, 1.0, big, "tf" } }, a, true, 1.0e6, 200001.0);
        check(r.outcome.status == pf_SolveStatus::Optimal, "3: a steep cut leaves the word optimal");
        checkNear(r.outcome.objectiveValue, 1.2, 1.0e-12, "3: the published objective is the plan's 1.2");
        check(r.outcome.lowerBound <= 1.2 && r.outcome.lowerBound >= 1.2 - 1.0e-9,
              "3: the bound is the dual side's 1.2, not the engine's 1.19999995");
    }
    // 4. INTEGER, THE SNAP LOWERS THE MASTER'S OWN COST: case 2 on the integral path, the engine's search bound its
    //    objective 1001.00005. The bound starts from the search bound, never above the engine's objective, and comes
    //    down by the snap's change to the master's own part, -1000 x 5e-8: 1001. The engine states no tolerance, so the
    //    bound's error figure carries the engines' default 1e-7.
    {
        PlanAnswer a; a.point = { 1.0 + 5.0e-8, 1.0, 1.0 };
        const PlanRun r = runPlanCase("pf_benders_plan_4", "cbc",
                                      { { "y", 0.0, 1.0, 1000.0 }, { "z", 1.0, 1.0, 0.0 }, { "pf_theta", 0.0, big, 1.0 } },
                                      { { { { 0, 1.0 }, { 1, -1.0 } }, 0.0, big, "need" }, { { { 2, 1.0 } }, 1.0, big, "tf" } },
                                      a, true, 0.0, 1.0);
        check(r.sent == 1.0, "4: the integral path sends the snapped y = 1");
        check(r.outcome.status == pf_SolveStatus::Optimal && r.outcome.causeCode.empty(),
              "4: on the integral path the plan the snap made cheaper is proven optimal, not benders.negative_gap");
        checkNear(r.outcome.objectiveValue, 1001.0, 1.0e-9, "4: the published objective is the snapped plan's 1001");
        checkNear(r.outcome.lowerBound, 1001.0, 1.0e-9, "4: the bound comes down with the snap to 1001");
        const std::string source = planRecord(r, "PF_BENDERS_LB_SOURCE round=1 source=search_bound ");
        check(source.size() > 0U, "4: the round's record says the bound is the engine's search bound");
        checkNear(planRecordNumber(source, "engine_tolerance"), 1.0e-7, 1.0e-21,
                  "4: an engine that states no tolerance is taken at the engines' default 1e-7");
        const std::string snap = planRecord(r, "PF_BENDERS_SNAP round=1 ");
        checkNear(planRecordNumber(snap, "bound_part"), -5.0e-5, 1.0e-12, "4: the snap's record names the bound's part -1000 x 5e-8");
    }
    // 5. INTEGER, THE SEARCH BOUND UNDER THE INCUMBENT. Nothing moved; the engine's incumbent costs 201 and its search
    //    proved no more than 201 - 1e-7. The bound published is the search's: the incumbent's cost is not a proof.
    {
        PlanAnswer a; a.point = { 0.2, 1.0 }; a.hasBound = true; a.bound = 201.0 - 1.0e-7;
        const PlanRun r = runPlanCase("pf_benders_plan_5", "cbc", { { "y", 0.2, 1.0, 1000.0 }, { "pf_theta", 0.0, big, 1.0 } },
                                      { { { { 1, 1.0 } }, 1.0, big, "tf" } }, a, true, 0.0, 1.0);
        check(r.outcome.status == pf_SolveStatus::Optimal, "5: a gap of 1e-7 is within the tolerance");
        check(r.outcome.lowerBound == 201.0 - 1.0e-7, "5: the integer master's bound is its engine's search bound");
    }
    // 6. LINEAR, NO DUALS. The engine hands over none and leaves none on the model: no bound can be formed, the bound
    //    is not raised (it stands at minus infinity in the first round), and the word cannot be optimal.
    {
        PlanAnswer a; a.point = { 0.2, 1.0 }; a.leavesNothingOnTheModel = true;
        const PlanRun r = runPlanCase("pf_benders_plan_6", "clp", { { "y", 0.2, 1.0, 1000.0 }, { "pf_theta", 0.0, big, 1.0 } },
                                      { { { { 1, 1.0 } }, 1.0, big, "tf" } }, a, true, 0.0, 1.0);
        check(r.outcome.status == pf_SolveStatus::Feasible, "6: with no bound the converged plan is feasible, not optimal");
        check(std::isinf(r.outcome.lowerBound) && r.outcome.lowerBound < 0.0, "6: no bound is published");
        check(planSaid(r, "its bound is not proven within the tolerance"), "6: the diagnostic says why the word is not optimal");
        check(planRecord(r, "PF_BENDERS_LB_SOURCE round=1 source=carried ").size() > 0U, "6: the record says the bound was carried");
    }
}

// THE INTEGER MASTER'S ENGINE SOLVES A THOUSAND TIMES TIGHTER THAN THE LOOP. With the registry's own engines the
// integer master asks for the loop's tolerance / 1000 (1e-6 / 1000) and the round's record carries the value the
// engine states it held its LPs to.
void testTheIntegerMastersEngineIsTighterThanTheLoop()
{
    const double big = 1.0e30;
    const double asked = 1.0e-6 / 1000.0;
    for (const char* engine : { "cbc", "highs" })
    {
        const std::string mps = std::string("pf_benders_plan_tight_") + engine;
        const PlanRun r = runPlanCase(mps.c_str(), engine, { { "y", 0.2, 1.0, 1000.0 }, { "pf_theta", 0.0, big, 1.0 } },
                                      { { { { 1, 1.0 } }, 1.0, big, "tf" } }, PlanAnswer(), false, 0.0, 1.0);
        check(r.outcome.status == pf_SolveStatus::Optimal, std::string(engine) + ": the integer master's campaign converges");
        checkNear(r.outcome.objectiveValue, 201.0, 1.0e-9, std::string(engine) + ": at 201");
        const std::string source = planRecord(r, "PF_BENDERS_LB_SOURCE round=1 ");
        const double stated = planRecordNumber(source, "engine_tolerance");
        std::printf("  %s: %s\n", engine, source.c_str());
        check(stated == asked, std::string(engine) + ": the engine states the tolerance it was asked for, 1e-6 / 1000");
    }
}

// THE PLAN MEETS EVERY MASTER ROW. The engine's tolerance decides which values are taken to their bounds; the
// contract's row check decides what is published. A plan beyond a master row's side by more than the contract's
// tolerance is no incumbent, and a round that installs nothing ends the campaign with the row named.
void testThePlanMeetsEveryRow()
{
    const double big = 1.0e30;
    // C. THE SNAP TAKES A ROW OUT. y in [0.2, 1] costing 1, z held at 0.2, link: 1e6 z - 1e6 y >= 0.04. The engine's
    //    y = 0.2 - 5e-8 gives link 0.05; the snapped y = 0.2 gives 0, beyond the side by 0.04.
    {
        PlanAnswer a; a.point = { 0.2 - 5.0e-8, 0.2, 1.0 };
        const PlanRun r = runPlanCase("pf_benders_plan_c", "clp",
                                      { { "y", 0.2, 1.0, 1.0 }, { "z", 0.2, 0.2, 0.0 }, { "pf_theta", 0.0, big, 1.0 } },
                                      { { { { 1, 1.0e6 }, { 0, -1.0e6 } }, 0.04, big, "link" }, { { { 2, 1.0 } }, 0.0, big, "theta_floor" } },
                                      a, true, 0.0, 1.0);
        check(r.outcome.status == pf_SolveStatus::Error && r.outcome.causeCode == pf_ErrorCodes::BendersNoProgress,
              "C: a plan the snap takes beyond a row is not published; the campaign ends benders.no_progress");
        check(r.outcome.primalValues.empty(), "C: no incumbent");
        check(planSaid(r, "master row 'link'"), "C: the row is named");
    }
    // C'. NO SNAP, A ROW MISSED INSIDE THE ENGINE'S TOLERANCE. w in [0, 1] costing 1, y in [0, 1] costing 0,
    //    r: y + w <= 1; the engine's y = 0.5 and w = 0.5 + 5e-8, inside every column's bounds: no value is snapped, and
    //    r is passed by 5e-8 -- inside an engine's 1e-7, beyond the contract's 1e-9 x max(1, 1).
    {
        PlanAnswer a; a.point = { 0.5, 0.5 + 5.0e-8, 1.0 };
        const PlanRun r = runPlanCase("pf_benders_plan_c2", "clp",
                                      { { "y", 0.0, 1.0, 0.0 }, { "w", 0.0, 1.0, 1.0 }, { "pf_theta", 0.0, big, 1.0 } },
                                      { { { { 0, 1.0 }, { 1, 1.0 } }, -big, 1.0, "r" }, { { { 2, 1.0 } }, 0.0, big, "theta_floor" } },
                                      a, true, 0.0, 1.0);
        check(r.outcome.status == pf_SolveStatus::Error && r.outcome.causeCode == pf_ErrorCodes::BendersNoProgress,
              "C': a plan beyond a row by more than the contract's tolerance is not published");
        check(planSaid(r, "master row 'r'"), "C': the row is named");
    }
    // The neighbour: the same with w = 0.5, the row met exactly: optimal at 0.5 + 1.
    {
        PlanAnswer a; a.point = { 0.5, 0.5, 1.0 };
        const PlanRun r = runPlanCase("pf_benders_plan_c3", "clp",
                                      { { "y", 0.0, 1.0, 0.0 }, { "w", 0.0, 1.0, 1.0 }, { "pf_theta", 0.0, big, 1.0 } },
                                      { { { { 0, 1.0 }, { 1, 1.0 } }, -big, 1.0, "r" }, { { { 2, 1.0 } }, 0.0, big, "theta_floor" } },
                                      a, true, 0.0, 1.0);
        check(!r.outcome.primalValues.empty(), "the neighbour: a plan that meets every row is the incumbent");
        checkNear(r.outcome.objectiveValue, 1.5, 1.0e-12, "the neighbour: at 0.5 + 1");
    }
}

// A ROW READ THROUGH CANCELLATION. cap: 2^64 y0 + pf_theta - 2^64 y1 <= 0.5 with y0 and y1 held at 1; the engine
// answers pf_theta = 0 and the one child costs 1, so the plan's epigraph is 1 and cap's activity is exactly 1, beyond
// its side 0.5. A row summed in any rounded type -- long double included -- loses the 1 to the 2^64 terms and reads 0.
// The round's point is no incumbent: the campaign of one round ends at its limit with none.
class CancellationEngineDouble : public pf_SolverEngineBackend
{
public:
    const char* name() const override { return "clp"; }
    pf_EngineCaps caps() const override { return pf_SolverEngineRegistry::create("clp")->caps(); }
    pf_Status solveLp(OsiSolverInterface&, bool, pf_EngineSolveResult& out) override
    {
        out = pf_EngineSolveResult();
        out.status = pf_EngineStatus::Optimal;
        out.primal = { 1.0, 0.0, 1.0 };     // y0, pf_theta, y1
        out.objective = 0.0;
        return pf_Status::success();
    }
};

void testTheIncumbentsRowsAreReadThroughCancellation()
{
    const double two64 = std::ldexp(1.0, 64);
    {
        OsiClpSolverInterface builder;
        CoinPackedMatrix matrix(false, 0, 0);
        matrix.setDimensions(0, 3);
        { CoinPackedVector row; row.insert(0, two64); row.insert(1, 1.0); row.insert(2, -two64); matrix.appendRow(row); }
        const double columnLower[3] = { 1.0, 0.0, 1.0 };
        const double columnUpper[3] = { 1.0, 1.0e30, 1.0 };
        const double objective[3]   = { 0.0, 1.0, 0.0 };
        const double rowLower[1]    = { -1.0e30 };
        const double rowUpper[1]    = { 0.5 };
        builder.loadProblem(matrix, columnLower, columnUpper, objective, rowLower, rowUpper);
        builder.setIntParam(OsiNameDiscipline, 1);
        const char* rowNames[2] = { "cap", "obj" };
        const char* columnNames[3] = { "y0", "pf_theta", "y1" };
        builder.writeMpsNative("pf_benders_master_cancellation.mps", rowNames, columnNames, 1, 2, 1.0);
    }
    pf_BendersConfig config;
    config.masterMpsPath = "pf_benders_master_cancellation.mps";
    config.engine = "clp";
    config.convergenceTolerance = 1.0e-6;
    config.iterationLimit = 1;
    config.isRoot = true;
    config.engineFactory = [](const std::string&) -> std::unique_ptr<pf_SolverEngineBackend>
        { return std::unique_ptr<pf_SolverEngineBackend>(new CancellationEngineDouble()); };
    pf_BendersChild child;
    child.index = 0; child.nodeId = "leaf_a"; child.couplingNames.push_back("y0");
    config.children.push_back(child);
    pf_BendersOutcome outcome;
    pf_BendersMaster master;
    if (!master.setup(config)) { check(false, "the cancellation master sets up"); return; }
    master.run(
        [](const pf_BendersChild&, unsigned long, const pf_AllocationPayload&) { return true; },
        [](unsigned long, std::vector<pf_BendersResponse>& responses) -> bool
        {
            pf_BendersResponse response = constantOptimalityCut(0, 1.0);
            response.payload.cut.coeffs[1].name = "y0";
            responses.clear();
            responses.push_back(response);
            return true;
        },
        []() {},
        [](const std::string&) {},
        outcome);
    std::printf("  cancellation: status=%s upper=%.17g incumbent_values=%zu\n", pf_SolveStatusToString(outcome.status),
                outcome.upperBound, outcome.primalValues.size());
    check(outcome.primalValues.empty(), "a point beyond cap by 0.5 is no incumbent, though a rounded sum reads cap at 0");
    check(std::isinf(outcome.upperBound) && outcome.upperBound > 0.0, "no upper bound was formed from it");
}

// THE ROW A MASTER INSTALLS FOR TWO CHILDREN'S CUTS. y declared [-2^41, 0], the master's row cap: y <= -2^40 and its
// objective pf_theta alone put the plan at y = Y = -2^40. Child 0 costs b1 - 0.1 y, child 1 costs -0.2 y, with
// b1 = -0.29999999999999998 x 2^40 (the double below 0.1 + 0.2, times 2^40); their cuts theta + 0.1 y >= b1 and
// theta + 0.2 y >= 0 are exact. At Y the two children together charge exactly T = 2^-15, and the exact sum of their
// rows asks theta >= T there. Summed in doubles the coefficient becomes 0.30000000000000004 and the row asks theta >= 2T:
// a row above every plan's cost, and the campaign ends with its bound above its incumbent. The sum the master installs
// is made valid over the declared bounds: it keeps (Y, T), and the plan's cost is T.
pf_CutPayload twoChildrenCut(double slope, double rhs, double recourse)
{
    const double two40 = std::ldexp(1.0, 40);
    pf_LinkingSystem system;
    system.linkingNames = { "y" };
    system.linkingLower = { -2.0 * two40 };
    system.linkingUpper = { 0.0 };
    system.rowRhs = { rhs };
    system.rows = { { slope } };
    pf_RecourseColumn x;
    x.name = "x"; x.lower = -8.0 * two40; x.upper = std::numeric_limits<double>::infinity(); x.cost = 1.0;
    x.rowIndex = { 0U }; x.rowValue = { 1.0 };
    system.recourseColumns.push_back(x);
    pf_CutPayload payload;
    const pf_Status made = pf_MakeOptimalityCut(system, std::vector<double>{ 1.0 }, std::vector<char>{ 'G' }, recourse, payload);
    check(static_cast<bool>(made), "a child's cut is made");
    return payload;
}

void testTwoChildrensRowKeepsTheirCost()
{
    const double two40 = std::ldexp(1.0, 40);
    const double y0 = -two40;
    const double a1 = 0.1, a2 = 0.2;
    const double below = std::nextafter(a1 + a2, 0.0);
    const double b1 = -below * two40;
    const double t = std::ldexp(1.0, -15);
    {
        OsiClpSolverInterface builder;
        CoinPackedMatrix matrix(false, 0, 0);
        matrix.setDimensions(0, 2);
        { CoinPackedVector row; row.insert(0, 1.0); matrix.appendRow(row); }
        const double columnLower[2] = { -2.0 * two40, -4.0 * two40 };
        const double columnUpper[2] = { 0.0, 1.0e30 };
        const double objective[2]   = { 0.0, 1.0 };
        const double rowLower[1]    = { -1.0e30 };
        const double rowUpper[1]    = { y0 };
        builder.loadProblem(matrix, columnLower, columnUpper, objective, rowLower, rowUpper);
        builder.setIntParam(OsiNameDiscipline, 1);
        const char* rowNames[2] = { "cap", "obj" };
        const char* columnNames[2] = { "y", "pf_theta" };
        builder.writeMpsNative("pf_benders_master_two_children.mps", rowNames, columnNames, 1, 2, 1.0);
    }
    pf_BendersConfig config;
    config.masterMpsPath = "pf_benders_master_two_children.mps";
    config.engine = "clp";
    config.convergenceTolerance = 1.0e-6;
    config.iterationLimit = 6;
    for (int c = 0; c < 2; ++c)
    {
        pf_BendersChild child;
        child.index = c; child.nodeId = "child_" + std::to_string(c); child.couplingNames.push_back("y");
        config.children.push_back(child);
    }
    pf_BendersMaster master;
    if (!master.setup(config)) { check(false, "the two-children master sets up"); return; }
    std::vector<double> sent(2, 0.0);
    std::vector<std::string> log;
    pf_BendersOutcome outcome;
    master.run(
        [&sent](const pf_BendersChild& child, unsigned long, const pf_AllocationPayload& allocation)
        { double y = 0.0; allocation.find("y", y); sent[static_cast<std::size_t>(child.index)] = y; return true; },
        [&](unsigned long, std::vector<pf_BendersResponse>& responses) -> bool
        {
            responses.clear();
            for (int c = 0; c < 2; ++c)
            {
                const double y = sent[static_cast<std::size_t>(c)];
                pf_BendersResponse response;
                response.childIndex = c;
                response.answered = true;
                response.subproblemFeasible = true;
                response.payload = (c == 0) ? twoChildrenCut(a1, b1, b1 - a1 * y) : twoChildrenCut(a2, 0.0, -a2 * y);
                response.qualityMetric = response.payload.recourseCost;
                responses.push_back(response);
            }
            return true;
        },
        []() {},
        [&log](const std::string& line) { log.push_back(line); },
        outcome);
    std::printf("  two children: status=%s lower=%.17g upper=%.17g cause=%s\n", pf_SolveStatusToString(outcome.status),
                outcome.lowerBound, outcome.upperBound, outcome.causeCode.empty() ? "-" : outcome.causeCode.c_str());
    check(outcome.status != pf_SolveStatus::Error && outcome.causeCode != pf_ErrorCodes::BendersNegativeGap,
          "two valid children do not end benders.negative_gap");
    check(outcome.lowerBound <= outcome.upperBound, "the bound stands at or below the incumbent");
    check(outcome.upperBound == t, "the plan costs what the children charge at y = -2^40: 2^-15");
    bool lowered = false;
    for (const std::string& line : log)
    {
        if (line.find("child=<aggregate>") != std::string::npos && line.find(" stored_lowered=") != std::string::npos) lowered = true;
    }
    check(lowered, "the aggregate's record says its row was lowered to hold over the declared bounds");
}

// Three children whose costs are 1e16, 1 and -1e16, a total of 1 that a running sum of doubles reads as 0: the master
// (min y + pf_theta, y in [0, 1], pf_theta >= 0) installs the aggregate and publishes the optimum 1, not 0.
void testCancellingChildCostsKeepTheSmallOne()
{
    std::vector<std::string> log;
    const pf_BendersOutcome outcome =
        runFloorMaster("pf_benders_master_cancelling", "clp", 0.0, { 1.0e16, 1.0, -1.0e16 }, 10, &log);
    std::printf("  cancelling costs: status=%s objective=%.17g rounds=%d\n", pf_SolveStatusToString(outcome.status),
                outcome.objectiveValue, outcome.iterations);
    check(outcome.status == pf_SolveStatus::Optimal, "the campaign converges");
    checkNear(outcome.objectiveValue, 1.0, 1.0e-9, "to the children's total cost 1");
}

// An authored epigraph floor the guard accepts above the children's floor. The child's recourse is
// z(y) = -100000 + 6e-5 (1 - y), its floor -100000; the master is min 2e-5 y + pf_theta, y in [0, 1], with pf_theta's
// floor authored at -99999.99995, 5e-5 above the child's, inside the guard's allowance (1e-9 x 100000). Over the true
// floor the optimum is -99999.99998 at y = 1; under the authored floor the master's optimum is at y = 1/6, where the
// child's cut meets the floor, and the plan published there costs 3.3e-5 more, thirty-three times the loop's
// tolerance, with no gap. The excess is carried into what the bound can be off by: the campaign is feasible, not
// optimal, the figure named. The model file is written with every digit.
std::string writeExcessMasterMps(const char* path, double thetaLower)
{
    OsiClpSolverInterface builder;
    CoinPackedMatrix matrix(false, 0, 0);
    matrix.setDimensions(0, 2);
    { CoinPackedVector row; row.insert(0, 1.0); matrix.appendRow(row); }
    const double columnLower[2] = { 0.0, thetaLower };
    const double columnUpper[2] = { 1.0, 1.0e30 };
    const double objective[2]   = { 2.0e-5, 1.0 };
    const double rowLower[1]    = { -1.0e30 };
    const double rowUpper[1]    = { 1.0e30 };
    builder.loadProblem(matrix, columnLower, columnUpper, objective, rowLower, rowUpper);
    builder.setObjSense(1.0);
    builder.setIntParam(OsiNameDiscipline, 1);
    builder.setColName(0, "y");
    builder.setColName(1, "pf_theta");
    builder.setRowName(0, "y_row");
    const std::string file = std::string(path) + ".mps";
    const char* rowNames[] = { "y_row" };
    const char* columnNames[] = { "y", "pf_theta" };
    builder.writeMpsNative(file.c_str(), rowNames, columnNames, 1);   // extra accuracy: the floor's every digit
    return file;
}

void testAnAcceptedFloorExcessReachesTheWord()
{
    const double floor = -100000.0, slope = 6.0e-5, authored = -99999.99995;
    pf_BendersConfig config;
    config.masterMpsPath = writeExcessMasterMps("pf_benders_master_floor_excess", authored);
    config.engine = "clp";
    config.convergenceTolerance = 1.0e-6;
    config.iterationLimit = 10;
    pf_BendersChild child;
    child.index = 0; child.nodeId = "leaf_a"; child.couplingNames.push_back("y");
    config.children.push_back(child);
    pf_BendersOutcome outcome;
    pf_BendersMaster master;
    if (!master.setup(config)) { check(false, "the excess master sets up"); return; }
    std::vector<std::string> log;
    double y = 0.0;
    master.run(
        [&y](const pf_BendersChild&, unsigned long, const pf_AllocationPayload& allocation)
        {
            allocation.find("y", y);
            return true;
        },
        [&](unsigned long, std::vector<pf_BendersResponse>& responses) -> bool
        {
            responses.clear();
            pf_BendersResponse response;
            response.childIndex = 0;
            response.answered = true;
            response.subproblemFeasible = true;
            response.qualityMetric = floor + slope * (1.0 - y);
            response.payload.kind = pf_CutKind::Optimality;
            response.payload.cut.sense = ">=";
            response.payload.cut.rhs = floor + slope;   // pf_theta + slope y >= floor + slope, exact at every y
            response.payload.cut.coeffs.push_back({ pf_BendersThetaName(), 1.0 });
            response.payload.cut.coeffs.push_back({ "y", slope });
            response.payload.hasRecourseCost = true;
            response.payload.recourseCost = response.qualityMetric;
            pf_StampRecourseFloor(response.payload, floor, "");
            responses.push_back(response);
            return true;
        },
        []() {},
        [&log](const std::string& line) { log.push_back(line); },
        outcome);
    std::printf("  floor excess: status=%s objective=%.17g lower=%.17g rounds=%d\n",
                pf_SolveStatusToString(outcome.status), outcome.objectiveValue, outcome.lowerBound, outcome.iterations);
    bool excessRecorded = false;
    for (const std::string& line : log)
    {
        const std::string::size_type at = line.find("proved=1 excess=");
        if (at != std::string::npos && line.compare(at, 18, "proved=1 excess=0 ") != 0) excessRecorded = true;
    }
    check(excessRecorded, "the guard accepts the floor and records its excess (5e-5)");
    check(outcome.status != pf_SolveStatus::Error, "the campaign ends without an error (no negative gap)");
    check(outcome.status != pf_SolveStatus::Optimal,
          "a plan 3.3e-5 above the optimum is not published optimal (the excess is in the bound's error)");
    std::string diagnostics;
    for (const std::string& d : outcome.diagnostics) diagnostics += d + " | ";
    check(diagnostics.find("bound_error_at_most=") != std::string::npos, "the diagnostic names the bound's error figure");
}

int main(int argc, char** argv)
{
    // One mode per rule the rounds' bound, plan and rows are held to.
    const std::map<std::string, void (*)()> pf_Modes = {
        { "plan_bound_word", testTheBoundStandsUnderThePlan },
        { "engine_tolerance", testTheIntegerMastersEngineIsTighterThanTheLoop },
        { "plan_rows", testThePlanMeetsEveryRow },
        { "incumbent_cancellation", testTheIncumbentsRowsAreReadThroughCancellation },
        { "two_children_sum", testTwoChildrensRowKeepsTheirCost },
        { "cancelling_costs", testCancellingChildCostsKeepTheSmallOne },
        { "floor_excess", testAnAcceptedFloorExcessReachesTheWord },
    };
    if (argc > 1 && pf_Modes.count(argv[1]) != 0U)
    {
        pf_Modes.at(argv[1])();
        std::printf("%s %s\n", argv[1], g_Failures == 0 ? "passed" : "FAILED");
        return g_Failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
    }
    if (argc > 1 && std::string(argv[1]) == "snapped_plan")
    {
        testTheSnappedPointIsThePlan();
        std::printf("%s\n", g_Failures == 0 ? "snapped_plan passed" : "snapped_plan FAILED");
        return g_Failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
    }
    if (argc > 1 && std::string(argv[1]) == "epigraph_ceiling")
    {
        testAnOverCeilingRecourseIsNoIncumbent();
        std::printf("%s\n", g_Failures == 0 ? "epigraph_ceiling passed" : "epigraph_ceiling FAILED");
        return g_Failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
    }
    testLoopReachesTheHandComputedOptimum();
    testMasterWithoutEpigraphVariableIsRefused();
    testIterationLimitIsHonestAboutNotConverging();
    testStopRequestHalts();
    testDualInfeasibleLpMasterIsUnbounded();
    testIntegralMasterKeepsItsCause();
    testIncumbentSubtractsTheEpigraphContribution();
    testWeightedEpigraphReachesTheOracle();
    testNegativeGapIsAnInvariantViolation();
    testNegativeGapInsideToleranceConverges();         // the boundary
    testTheAggregateDecidesForTwoChildren();
    testOneChildAtThetaInstallsNothing();              // one child
    testConvergenceAndStallAgreeAtThetaCostTwo();
    testLpMasterWithoutAProofIsNotOptimal();
    testLoopCauseBecomesOneServiceError();
    testTheAuthoredFloorIsProvedAtRoundOne();
    testTheCertificateInstallsAndNoRoundRepeats();
    testTheMastersOwnFailureHasItsOwnCode();
    testANonCertificateIsNeverInstalled();
    testARejectedCutEndsTheRound();
    testTheCertifierTableIsTheRegistrys();
    testTheCapCountsFromTheFirstIncumbent();
    testARootCostsItsEpigraph();
    testARelaxationIsNeverOptimal();
    testAGhostColumnCutNamesItsCause();

    if (g_Failures != 0)
    {
        std::printf("pf_BendersMaster tests FAILED (%d)\n", g_Failures);
        return EXIT_FAILURE;
    }
    std::printf("pf_BendersMaster tests passed\n");
    return EXIT_SUCCESS;
}
