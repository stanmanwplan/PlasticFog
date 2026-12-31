//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// An engine that advertises LP must solve one.
//
// The capability snapshot states what each adapter does, and the codec reads
// the same fact: solverEngineNameSupportsLp() in pf_ProblemInput.cpp names the
// engines a document may bind where an LP path runs. pf_Engine_Cbc overrides
// only solveMip(), so an LP solve reaches pf_SolverEngineBackend::solveLp()'s
// unconditional refusal; its caps() therefore reports lp = false, and the
// codec does not accept cbc at an LP role. An engine that advertised lp
// without solving one would pass validation and setup and fail at its first
// solve.
//
// This is NOT the createOsi() refusal: createOsi() returns NULL by design --
// "it must own no model" -- and that says nothing about solveLp; caps.lp is a
// separate claim.
//
// WHAT THIS FILE CHECKS: clp solves the tiny LP (the control that proves the
// harness); cbc either does not advertise caps().lp or solves the LP; and cbc
// still solves a MIP. Every check passes on today's code.

#include "pf_SolverEngine.h"

#include <coin/OsiClpSolverInterface.hpp>
#include <coin/CoinPackedMatrix.hpp>
#include <coin/CoinPackedVector.hpp>

#include <iostream>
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

//---------------------------------------------------------------------------
// A trivially small, obviously feasible LP:
//
//     min  x + y     s.t.  x + y >= 2,   0 <= x,y <= 10
//
// optimum 2. Held in Clp, which is the interface every engine in this build is
// handed for a resource recourse solve.
//---------------------------------------------------------------------------
void buildTinyLp(OsiClpSolverInterface& solver)
{
    CoinPackedMatrix matrix(false, 0, 0);
    matrix.setDimensions(0, 2);

    const double columnLower[2] = { 0.0, 0.0 };
    const double columnUpper[2] = { 10.0, 10.0 };
    const double objective[2]   = { 1.0, 1.0 };

    solver.loadProblem(matrix, columnLower, columnUpper, objective, NULL, NULL);

    CoinPackedVector row;
    row.insert(0, 1.0);
    row.insert(1, 1.0);
    solver.addRow(row, 2.0, COIN_DBL_MAX);

    solver.messageHandler()->setLogLevel(0);
}

void reportCaps(const std::string& name, const pf_EngineCaps& caps)
{
    std::cout << "      " << name << ": caps.lp=" << (caps.lp ? "true" : "false")
              << " caps.mip=" << (caps.mip ? "true" : "false") << "\n";
}

//---------------------------------------------------------------------------
// The clp control first, so the harness itself is proven: the same tiny LP,
// through the same registry seam, must solve.
//
// A sweep over EVERY registered engine is not used: symphony
// also refuses this call, but for a different and legitimate reason -- its
// solveLp requires an OsiSymSolverInterface and it is handed a Clp one -- and
// neither symphony nor cbc overrides createOsi(), so no test can hand symphony
// an interface of its own kind. Only cbc is dispatched a Clp model by the
// runtime (pf_SubprobService_Solver_Manager::runResourceSolve() passes
// *m_ResourceSolver_ptr, and pf_BendersMaster holds its master in Clp), so cbc
// is the case this file states.
//---------------------------------------------------------------------------
void testClpSolvesTheTinyLp()
{
    const std::unique_ptr<pf_SolverEngineBackend> clp =
        pf_SolverEngineRegistry::create("clp");
    check(static_cast<bool>(clp), "control: the registry constructs 'clp'");
    if (!clp) return;

    reportCaps("clp", clp->caps());

    OsiClpSolverInterface solver;
    buildTinyLp(solver);

    pf_EngineSolveResult result;
    const pf_Status solved = clp->solveLp(solver, false, result);
    check(static_cast<bool>(solved), "control: clp solves the tiny LP");
    if (solved)
    {
        std::cout << "        clp solveLp status=" << pf_EngineStatusName(result.status)
                  << " objective=" << result.objective << "\n";
        check(result.objective > 1.999 && result.objective < 2.001,
              "control: at the hand-computed optimum 2");
    }
}

//---------------------------------------------------------------------------
// The same claim stated where the codec reads it, so the failure names the
// engine the schema reads. This is the assertion cbc is held to: either it
// solves an LP, or caps.lp is false and the codec does not accept it at an LP
// role. caps.lp is false.
//---------------------------------------------------------------------------
void testCbcInParticular()
{
    const std::unique_ptr<pf_SolverEngineBackend> cbc =
        pf_SolverEngineRegistry::create("cbc");
    check(static_cast<bool>(cbc), "the registry constructs 'cbc'");
    if (!cbc) return;

    const pf_EngineCaps caps = cbc->caps();
    reportCaps("cbc", caps);

    OsiClpSolverInterface solver;
    buildTinyLp(solver);

    pf_EngineSolveResult result;
    const pf_Status solved = cbc->solveLp(solver, false, result);
    if (!solved)
    {
        std::cout << "        cbc solveLp refused: " << (solved.error() ? solved.error()->message : std::string("(no message)")) << "\n";
    }

    check(!caps.lp || static_cast<bool>(solved),
          "cbc advertises caps().lp == true and the schema accepts it at "
          "a continuous price child and at every resource child "
          "(pf_ProblemInput.cpp:1536, :6273, :6277), so cbc->solveLp() must "
          "succeed rather than inherit the base refusal");

    if (solved)
    {
        check(result.status == pf_EngineStatus::Optimal,
              "and the tiny LP is solved to a proven optimum");
        check(result.objective > 1.999 && result.objective < 2.001,
              "at the hand-computed optimum 2");
    }
}

//---------------------------------------------------------------------------
// The control: cbc's MIP surface is the one it really has, and it works with
// caps.lp false.
//---------------------------------------------------------------------------
void testCbcStillSolvesAMip()
{
    const std::unique_ptr<pf_SolverEngineBackend> cbc =
        pf_SolverEngineRegistry::create("cbc");
    if (!cbc) return;

    OsiClpSolverInterface solver;
    buildTinyLp(solver);
    solver.setInteger(0);
    solver.setInteger(1);

    pf_EngineSolveResult result;
    const pf_Status solved = cbc->solveMip(solver, result);
    check(static_cast<bool>(solved), "control: cbc solves the MIP it is for");
    if (solved)
    {
        check(result.status == pf_EngineStatus::Optimal,
              "control: and reports it Optimal");
    }
}

} // namespace

int main()
{
    std::cout << "bh2u_SolverEngine_Red test: cbc either does not advertise "
                 "caps().lp or solves the LP\n";

    testClpSolvesTheTinyLp();
    testCbcInParticular();
    testCbcStillSolvesAMip();

    std::cout << g_Checks << " checks, " << g_Failures << " failures\n";
    if (g_Failures != 0)
    {
        std::cout << "bh2u_SolverEngine_Red: RED (the finding reproduces)\n";
        return 1;
    }
    std::cout << "bh2u_SolverEngine_Red: GREEN (the finding does not reproduce)\n";
    return 0;
}
