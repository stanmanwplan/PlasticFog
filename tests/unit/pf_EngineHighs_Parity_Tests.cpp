//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// CROSS-ENGINE PARITY for HiGHS.
//
// The math gate (pf_EngineHighs_MathGate_Tests) proved HiGHS's orientation on a
// 2x2 that is worked by hand. This target proves the ADAPTER -- pf_Engine_Highs
// as the registry actually constructs it -- against clp and cbc on a larger
// instance, and it is the drift check on the gate: the gate stated the
// normalization rule in its own code, pf_Engine_Highs restates it in the
// product, and if the two ever disagree the numbers here stop matching.
//
// THE ASYMMETRY IS THE POINT (PASS DELTAS (4)). The HiGHS duals are read
// THROUGH the new pf_EngineSolveResult transport; the Clp duals are read the
// naked Osi way, off the model, exactly as today's call sites read them. So
// this file compares the NEW path against the ESTABLISHED one rather than
// comparing the new path with itself.
//
// WHY THE INSTANCE IS NON-DEGENERATE, AND WHY THAT MATTERS MORE THAN ITS SIZE.
// Two LP solvers agree on the optimal OBJECTIVE of any well-posed LP, but they
// need not agree on the DUALS: a primal-degenerate optimum has a whole face of
// optimal dual solutions and each solver may legitimately return a different
// vertex of it. Comparing duals across engines is therefore only meaningful on
// an instance whose dual optimum is UNIQUE. The instance below is built so
// that it is -- every primal variable is strictly positive and every row is
// tight with a strictly positive dual (strict complementarity), which forces
// uniqueness on both sides. That property is asserted, not assumed, so a future
// edit that perturbs the data into degeneracy fails loudly here instead of
// producing a mysterious dual mismatch.

#include "pf_BendersCuts.h"
#include "pf_ProblemInput.h"
#include "pf_SolverEngine.h"

#include <coin/OsiClpSolverInterface.hpp>
#include <coin/CoinPackedMatrix.hpp>
#include <coin/CoinPackedVector.hpp>

#include <cmath>
#include <cstdio>
#include <cstdlib>   // setenv/unsetenv, to pin the cuopt probe's REFUSING branch
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace
{

int g_Failures = 0;

void check(bool condition, const char* what)
{
    if (!condition)
    {
        std::printf("FAIL: %s\n", what);
        ++g_Failures;
    }
}

void checkNear(double actual, double expected, double tolerance, const char* what)
{
    if (!(std::fabs(actual - expected) <= tolerance))
    {
        std::printf("FAIL: %s (expected %.12g, got %.12g, tol %.1e)\n",
                    what, expected, actual, tolerance);
        ++g_Failures;
    }
}

//*****************************************************************
//*  THE PARITY INSTANCE, worked by hand                           *
//*****************************************************************
//
//   min   5 x1 + 6 x2 + 8 x3
//   r1:   2 x1 + 1 x2 + 1 x3  >= 10
//   r2:   1 x1 + 3 x2 + 2 x3  >= 15
//   r3:   1 x1 + 1 x2 + 4 x3  >= 12
//   x >= 0
//
// PRIMAL. All three rows are tight at the optimum, so the optimal x solves
//
//     2a +  b +  c = 10
//      a + 3b + 2c = 15
//      a +  b + 4c = 12
//
//   from r1:  c = 10 - 2a - b
//   into r2:  a + 3b + 20 - 4a - 2b = 15  ->  -3a + b = -5   ->  b = 3a - 5
//   into r3:  a + b + 40 - 8a - 4b = 12   ->  7a + 3b = 28
//   substitute: 7a + 9a - 15 = 28  ->  16a = 43
//
//     x1 = 43/16 = 2.6875
//     x2 = 3(43/16) - 5 = 49/16 = 3.0625
//     x3 = 10 - 2(43/16) - 49/16 = 25/16 = 1.5625     -- all STRICTLY POSITIVE
//
//     objective = 5(2.6875) + 6(3.0625) + 8(1.5625)
//               = 13.4375 + 18.375 + 12.5 = 44.3125
//
// DUAL. Every x_j is strictly positive, so every reduced cost is zero and the
// duals solve A'u = c exactly:
//
//     2u1 +  u2 +  u3 = 5
//      u1 + 3u2 +  u3 = 6
//      u1 + 2u2 + 4u3 = 8
//
//   (1)-(2):  u1 - 2u2 = -1        ->  u1 = 2u2 - 1
//   into (1): 5u2 + u3 = 7         ->  u3 = 7 - 5u2
//   into (3): (2u2-1) + 2u2 + 28 - 20u2 = 8  ->  -16u2 = -19
//
//     u2 = 19/16 = 1.1875
//     u1 = 2(19/16) - 1 = 22/16 = 1.375
//     u3 = 7 - 5(19/16) = 17/16 = 1.0625              -- all STRICTLY POSITIVE
//
//   CHECK (strong duality):  u'b = 1.375(10) + 1.1875(15) + 1.0625(12)
//                                = 13.75 + 17.8125 + 12.75 = 44.3125  = primal
//
// Strictly positive x AND strictly positive u is strict complementarity, so
// BOTH optima are unique and a cross-solver dual comparison is well posed.

const double kPrimalX1 = 2.6875;
const double kPrimalX2 = 3.0625;
const double kPrimalX3 = 1.5625;
const double kObjective = 44.3125;
const double kDualU1 = 1.375;
const double kDualU2 = 1.1875;
const double kDualU3 = 1.0625;

void buildParityModel(OsiClpSolverInterface& solver, bool integral)
{
    CoinPackedMatrix matrix(false, 0, 0);
    matrix.setDimensions(0, 3);
    { CoinPackedVector row; row.insert(0, 2.0); row.insert(1, 1.0); row.insert(2, 1.0);
      matrix.appendRow(row); }
    { CoinPackedVector row; row.insert(0, 1.0); row.insert(1, 3.0); row.insert(2, 2.0);
      matrix.appendRow(row); }
    { CoinPackedVector row; row.insert(0, 1.0); row.insert(1, 1.0); row.insert(2, 4.0);
      matrix.appendRow(row); }

    const double columnLower[3] = { 0.0, 0.0, 0.0 };
    const double columnUpper[3] = { 1.0e30, 1.0e30, 1.0e30 };
    const double objective[3]   = { 5.0, 6.0, 8.0 };
    const double rowLower[3]    = { 10.0, 15.0, 12.0 };
    const double rowUpper[3]    = { 1.0e30, 1.0e30, 1.0e30 };

    solver.loadProblem(matrix, columnLower, columnUpper, objective, rowLower, rowUpper);
    solver.setObjSense(1.0);
    solver.messageHandler()->setLogLevel(0);

    if (integral)
    {
        for (int j = 0; j < 3; ++j) solver.setInteger(j);
    }
}

//*****************************************************************
//*  1. LP parity -- objective and duals                           *
//*****************************************************************

void testLpObjectiveAndDualParity()
{
    const std::unique_ptr<pf_SolverEngineBackend> clp = pf_SolverEngineRegistry::create("clp");
    const std::unique_ptr<pf_SolverEngineBackend> highs = pf_SolverEngineRegistry::create("highs");
    check(clp != NULL, "the registry constructs clp");
    check(highs != NULL, "the registry constructs highs");
    if (!clp || !highs) return;

    //---------------- Clp, through the seam, duals read the NAKED Osi way ----
    OsiClpSolverInterface clpModel;
    buildParityModel(clpModel, false);

    pf_EngineSolveResult clpResult;
    check(static_cast<bool>(clp->solveLp(clpModel, false, clpResult)),
          "clp solves the parity LP through the seam");
    check(clpResult.status == pf_EngineStatus::Optimal, "clp proves the parity LP optimal");

    // The hand-computed optimum, so two identically broken engines still fail.
    checkNear(clpResult.objective, kObjective, 1.0e-6,
              "clp objective is 44.3125 (hand-computed)");

    std::vector<char> rowSense(3, 'G');
    std::vector<double> clpDuals;
    check(static_cast<bool>(pf_RowDualsFromSolver(clpModel, rowSense, clpDuals)),
          "clp duals are read the naked Osi way, off the model");

    //---------------- HiGHS, duals read THROUGH THE NEW TRANSPORT -----------
    OsiClpSolverInterface highsModel;
    buildParityModel(highsModel, false);

    pf_EngineSolveResult highsResult;
    check(static_cast<bool>(highs->solveLp(highsModel, false, highsResult)),
          "highs solves the parity LP through the seam");
    check(highsResult.status == pf_EngineStatus::Optimal,
          "highs proves the parity LP optimal");

    checkNear(highsResult.objective, kObjective, 1.0e-6,
              "highs objective is 44.3125 (hand-computed)");

    // THE TRANSPORT ITSELF -- this is the surface PASS DELTAS (4) added.
    check(highsResult.hasDuals, "THE TRANSPORT: highs FILLED result.duals");
    check(highsResult.duals.size() == 3U, "THE TRANSPORT: one dual per row travelled");
    check(highsResult.hasReducedCosts, "THE TRANSPORT: highs filled result.reducedCosts");
    check(highsResult.reducedCosts.size() == 3U,
          "THE TRANSPORT: one reduced cost per column travelled");
    check(!highsResult.hasRay,
          "THE TRANSPORT: no Farkas ray travels from a FEASIBLE solve");

    //---------------- the comparisons ---------------------------------------
    checkNear(highsResult.objective, clpResult.objective, 1.0e-6,
              "PARITY: clp and highs LP objectives agree to 1e-6");

    // NON-DEGENERACY, asserted rather than assumed -- see the header. Without
    // this the dual comparison below would not be well posed.
    check(highsResult.primal.size() == 3U, "highs returns three primal values");
    if (highsResult.primal.size() == 3U)
    {
        checkNear(highsResult.primal[0], kPrimalX1, 1.0e-6, "highs x1 = 2.6875 (hand-computed)");
        checkNear(highsResult.primal[1], kPrimalX2, 1.0e-6, "highs x2 = 3.0625 (hand-computed)");
        checkNear(highsResult.primal[2], kPrimalX3, 1.0e-6, "highs x3 = 1.5625 (hand-computed)");
        for (std::size_t j = 0U; j < 3U; ++j)
        {
            check(highsResult.primal[j] > 1.0e-9,
                  "NON-DEGENERACY: every primal variable is strictly positive");
        }
    }

    if (highsResult.duals.size() == 3U)
    {
        // The hand-computed duals, pinned on the transport path.
        checkNear(highsResult.duals[0], kDualU1, 1.0e-6, "highs dual u1 = 1.375 (hand-computed)");
        checkNear(highsResult.duals[1], kDualU2, 1.0e-6, "highs dual u2 = 1.1875 (hand-computed)");
        checkNear(highsResult.duals[2], kDualU3, 1.0e-6, "highs dual u3 = 1.0625 (hand-computed)");
        for (std::size_t i = 0U; i < 3U; ++i)
        {
            check(highsResult.duals[i] > 1.0e-9,
                  "NON-DEGENERACY: every row dual is strictly positive (strict complementarity)");
        }
    }

    check(clpDuals.size() == highsResult.duals.size(),
          "PARITY: clp and highs report the same number of duals");
    for (std::size_t i = 0U; i < clpDuals.size() && i < highsResult.duals.size(); ++i)
    {
        // THE CROSS-CHECK PASS DELTAS (4) REQUIRES: highs duals THROUGH the new
        // transport equal clp duals read the naked Osi way, same convention.
        checkNear(highsResult.duals[i], clpDuals[i], 1.0e-6,
                  "PARITY: a highs dual (via transport) equals clp's (via the model)");
    }

    // Strong duality on the transported values, checked independently of clp.
    if (highsResult.duals.size() == 3U)
    {
        const double dualObjective = highsResult.duals[0] * 10.0
                                   + highsResult.duals[1] * 15.0
                                   + highsResult.duals[2] * 12.0;
        checkNear(dualObjective, kObjective, 1.0e-6,
                  "the transported duals satisfy strong duality against 44.3125");
    }

    // Every variable is basic and strictly positive, so every reduced cost is
    // zero. This is what makes the duals unique, so it is worth pinning.
    for (std::size_t j = 0U; j < highsResult.reducedCosts.size(); ++j)
    {
        checkNear(highsResult.reducedCosts[j], 0.0, 1.0e-6,
                  "a reduced cost is zero at this strictly-interior optimum");
    }
}

/**
 * The transport must also carry a RAY, and only when there is one to carry.
 * The infeasible instance is the parity model with a contradictory bound.
 */
void testInfeasibleLpTransportsARay()
{
    const std::unique_ptr<pf_SolverEngineBackend> highs = pf_SolverEngineRegistry::create("highs");
    if (!highs) { check(false, "the registry constructs highs"); return; }

    OsiClpSolverInterface model;
    buildParityModel(model, false);
    // x1 <= 0 while row1 needs 2x1 + x2 + x3 >= 10 is still satisfiable, so the
    // contradiction is made explicit instead: cap every column at zero.
    for (int j = 0; j < 3; ++j) model.setColUpper(j, 0.0);

    pf_EngineSolveResult result;
    check(static_cast<bool>(highs->solveLp(model, false, result)),
          "highs solves the infeasible parity LP through the seam");
    check(result.status == pf_EngineStatus::PrimalInfeasible,
          "highs proves the capped parity LP INFEASIBLE");
    check(result.hasRay, "THE TRANSPORT: a Farkas ray travelled from the infeasible solve");
    check(result.ray.size() == 3U, "THE TRANSPORT: the ray carries one entry per row");
    check(!result.hasDuals || result.duals.size() == 3U,
          "THE TRANSPORT: duals, if reported at all, are still one per row");

    // Oriented into this build's convention: non-negative on >= rows.
    for (std::size_t i = 0U; i < result.ray.size(); ++i)
    {
        check(result.ray[i] >= -1.0e-9,
              "the transported ray is non-negative on every >= row");
    }

    // And it must actually build a cut -- the transport's whole purpose.
    pf_LinkingSystem system;
    system.linkingNames.push_back("y1");
    system.rows.push_back(std::vector<double>{ 1.0 });  system.rowRhs.push_back(10.0);
    system.rows.push_back(std::vector<double>{ 1.0 });  system.rowRhs.push_back(15.0);
    system.rows.push_back(std::vector<double>{ 1.0 });  system.rowRhs.push_back(12.0);

    pf_Cut cut;
    check(static_cast<bool>(pf_MakeFeasibilityCut(system, result.ray, cut)),
          "the TRANSPORTED ray builds a feasibility cut with no further handling");
}

//*****************************************************************
//*  2. MIP parity -- cbc vs highs, EXACT                          *
//*****************************************************************

void testMipObjectiveParity()
{
    const std::unique_ptr<pf_SolverEngineBackend> cbc = pf_SolverEngineRegistry::create("cbc");
    const std::unique_ptr<pf_SolverEngineBackend> highs = pf_SolverEngineRegistry::create("highs");
    if (!cbc || !highs) { check(false, "the registry constructs cbc and highs"); return; }

    OsiClpSolverInterface cbcModel;
    buildParityModel(cbcModel, true);
    pf_EngineSolveResult cbcResult;
    check(static_cast<bool>(cbc->solveMip(cbcModel, cbcResult)),
          "cbc solves the parity MIP through the seam");
    check(cbcResult.status == pf_EngineStatus::Optimal, "cbc proves the parity MIP optimal");

    OsiClpSolverInterface highsModel;
    buildParityModel(highsModel, true);
    pf_EngineSolveResult highsResult;
    check(static_cast<bool>(highs->solveMip(highsModel, highsResult)),
          "highs solves the parity MIP through the seam");
    check(highsResult.status == pf_EngineStatus::Optimal, "highs proves the parity MIP optimal");

    // EXACTLY equal, as required: both are reporting the optimal
    // value of the same well-posed integer program, so anything other than
    // equality is one of them being wrong.
    check(cbcResult.objective == highsResult.objective,
          "PARITY: cbc and highs MIP objectives are EXACTLY equal");

    // Independent checks, so two identically wrong engines still fail:
    // the integer optimum cannot beat the LP relaxation of a minimisation.
    check(highsResult.objective >= kObjective - 1.0e-9,
          "the MIP optimum is not better than the LP bound 44.3125");

    // and the reported point must be integral and feasible.
    check(highsResult.primal.size() == 3U, "highs returns three MIP primal values");
    if (highsResult.primal.size() == 3U)
    {
        const double x1 = highsResult.primal[0];
        const double x2 = highsResult.primal[1];
        const double x3 = highsResult.primal[2];
        for (std::size_t j = 0U; j < 3U; ++j)
        {
            const double v = highsResult.primal[j];
            check(std::fabs(v - std::floor(v + 0.5)) <= 1.0e-6,
                  "a highs MIP variable is integral");
        }
        check(2.0 * x1 + x2 + x3 >= 10.0 - 1.0e-6, "the MIP point satisfies row 1");
        check(x1 + 3.0 * x2 + 2.0 * x3 >= 15.0 - 1.0e-6, "the MIP point satisfies row 2");
        check(x1 + x2 + 4.0 * x3 >= 12.0 - 1.0e-6, "the MIP point satisfies row 3");
        checkNear(5.0 * x1 + 6.0 * x2 + 8.0 * x3, highsResult.objective, 1.0e-6,
                  "the reported MIP objective is the cost of the reported point");
    }

    // NO DUALS FROM A MIP, from either engine. b&b multipliers certify nothing
    // (benders_binding.md s7.2), and HiGHS says dual_valid=false itself.
    check(!highsResult.hasDuals, "highs transports NO duals from a MIP solve");
    check(!highsResult.hasRay, "highs transports NO ray from a MIP solve");
}

//*****************************************************************
//*  3. The snapshot, and the refusal that still stands            *
//*****************************************************************

// THE SNAPSHOT LISTS highs AS EXECUTABLE, asserted on the highs slice: a
// retirement is proved by the case that pins it, never by removing that case
// (the rule in workbench_contract.md s3.1).
//
// The slice discipline is the reason this is a sharp
// test: the substring runs from highs's key to symphony's, so an
// "executable":true belonging to a DIFFERENT engine cannot satisfy it.
void testDescribeAllListsHighsAsExecutable()
{
    const std::string snapshot = pf_SolverEngineRegistry::describeAll();

    check(snapshot.find("\"highs\"") != std::string::npos,
          "describeAll NAMES highs");
    check(pf_SolverEngineRegistry::isRegistered("highs"),
          "highs is registered in the backend registry");
    check(pf_SolverEngineRegistry::isExecutable("highs"),
          "highs IS executable -- registered and permitted now agree");

    // The snapshot must say so too, in the object that belongs to highs. The
    // slice runs from highs's key to the start of the next engine's, so an
    // "executable":false belonging to a DIFFERENT engine cannot satisfy this.
    const std::string::size_type highsAt = snapshot.find("\"highs\"");
    const std::string::size_type nextAt  = snapshot.find("\"symphony\"");
    check(highsAt != std::string::npos && nextAt != std::string::npos && highsAt < nextAt,
          "the snapshot keeps sorted order with highs before symphony");
    if (highsAt != std::string::npos && nextAt != std::string::npos && highsAt < nextAt)
    {
        const std::string highsObject = snapshot.substr(highsAt, nextAt - highsAt);
        check(highsObject.find("\"executable\":true") != std::string::npos,
              "describeAll reports highs with executable:true");
        check(highsObject.find("\"dualRays\":true") != std::string::npos,
              "describeAll reports highs with dualRays:true (the math gate's finding)");
        check(highsObject.find("\"gpu\":false") != std::string::npos,
              "describeAll reports highs with gpu:false");
    }

    // The three that DO execute still say so, so this test cannot pass by
    // reporting everything as unexecutable.
    check(pf_SolverEngineRegistry::isExecutable("clp"), "clp is still executable");
    check(pf_SolverEngineRegistry::isExecutable("cbc"), "cbc is still executable");
    check(pf_SolverEngineRegistry::isExecutable("symphony"), "symphony is still executable");

    check(snapshot.find("\"dip\"") == std::string::npos,
          "the snapshot still does NOT name dip");
}

/**
 * THE RATCHET CHECK: a document naming engine highs is accepted. Per-binding
 * dispatch runs highs at priceSubproblem, resourceSubproblem and
 * resourceMaster, and pfe001, pfe004h and pfe-mixed run it.
 *
 * The note pf_ProblemGraph_Builder emits is composed from
 * solverEngineIsExecutable() and toString(), so this pins the ABSENCE of
 * that sentence for highs. pf_RefusalInventory_Tests owns the message text,
 * and its entry 6 asserts ACCEPTANCE on a legal-role binding.
 *
 * ASSERTED HERE SO THE RATCHET CANNOT WIDEN SILENTLY: cuopt is refused at a
 * price master and at a resource master (and wherever its availability probe
 * fails), and highs is refused AT A PRICE MASTER -- executable means "this
 * build can run it somewhere", not "here".
 */
void testSubmitOfAnEngineHighsDocumentIsAccepted()
{
    check(pf_ProblemInput::solverEngineIsExecutable(pf_SolverEngine::Highs),
          "THE REFUSAL IS RETIRED: a document naming engine highs is executable");

    check(std::string(pf_ProblemInput::toString(pf_SolverEngine::Highs)) == "highs",
          "the acceptance names the engine 'highs', the spelling the note carried");

    // THE ROLE TABLE IS THE OTHER HALF OF THE RETIREMENT.
    // Executable is engine-wide; legality is per role. highs is dispatched at
    // three roles and never at a price master, where dip is pinned, so it must
    // be legal at exactly those three and refused at the fourth. Retiring the
    // engine without constraining the role would leave a document
    // ACCEPTED at a price master and then silently rerouted through DIP, which
    // is the failure the inventory exists to prevent.
    check(pf_ProblemInput::solverEngineAllowedForRole(
              pf_SolverEngine::Highs, pf_ServiceRole::PriceSubproblem),
          "highs is legal at a price subproblem (lanes pfe001, pfe-mixed)");
    check(pf_ProblemInput::solverEngineAllowedForRole(
              pf_SolverEngine::Highs, pf_ServiceRole::ResourceSubproblem),
          "highs is legal at a resource subproblem");
    check(pf_ProblemInput::solverEngineAllowedForRole(
              pf_SolverEngine::Highs, pf_ServiceRole::ResourceMaster),
          "highs is legal at a resource master");
    check(!pf_ProblemInput::solverEngineAllowedForRole(
              pf_SolverEngine::Highs, pf_ServiceRole::PriceMaster),
          "highs is REFUSED at a price master -- dip is pinned there");

    // cuopt is NOT in the unconstrained set, and its refusal is CONDITIONAL
    // (the probe). A name that can run somewhere is constrained by role, as
    // highs is, and THE PAIRING RULE keeps the role entries with the
    // executability they constrain.
    check(!pf_ProblemInput::solverEngineAllowedForRole(
              pf_SolverEngine::CuOpt, pf_ServiceRole::PriceMaster),
          "cuopt is REFUSED at a price master -- dip is pinned there");
    check(!pf_ProblemInput::solverEngineAllowedForRole(
              pf_SolverEngine::CuOpt, pf_ServiceRole::ResourceMaster),
          "cuopt is REFUSED at a resource master -- caps().mip is false");
    check(pf_ProblemInput::solverEngineAllowedForRole(
              pf_SolverEngine::CuOpt, pf_ServiceRole::PriceSubproblem),
          "cuopt IS legal at a price subproblem");
    check(pf_ProblemInput::solverEngineAllowedForRole(
              pf_SolverEngine::CuOpt, pf_ServiceRole::ResourceSubproblem),
          "cuopt IS legal at a resource subproblem");

    // CUSTOM IS THE ONLY NAME IN THE UNCONSTRAINED SET. Asserted so a change
    // that emptied it, or that quietly put cuopt back, fails here.
    check(pf_ProblemInput::solverEngineAllowedForRole(
              pf_SolverEngine::Custom, pf_ServiceRole::PriceMaster),
          "custom is the SOLE remaining role-unconstrained name");

    // THE EXECUTABILITY REFUSAL IS CONDITIONAL, and this suite pins the
    // REFUSING branch: it is not handed a stub (the stubs are
    // PF_BUILD_TEST_TOOLS artefacts and this target does not depend on that
    // option), so it forces the probe and asserts the refusal that a machine
    // without cuOpt gets. The ACCEPTING branch is pinned in
    // pf_EngineCuOpt_Loader_Tests, which is built when the tools are.
    //
    // Forcing rather than relying on this machine having no GPU is the point:
    // an assertion that passed only on a GPU-less host would start failing on a
    // developer's workstation and be deleted rather than understood.
    ::setenv("PF_CUOPT_FORCE_UNAVAILABLE", "1", 1);
    check(!pf_ProblemInput::solverEngineIsExecutable(pf_SolverEngine::CuOpt),
          "THE REFUSAL STILL STANDS when the probe fails: cuopt is not executable");
    check(pf_SolverEngineRegistry::isExecutable("cuopt")
              == pf_ProblemInput::solverEngineIsExecutable(pf_SolverEngine::CuOpt),
          "probe failing: the E-side and codec-side cuopt answers AGREE");

    // The GPU KIND rides on the same probe, so it is a question with two
    // possible answers rather than one.
    check(!pf_ProblemInput::solverKindIsExecutable(pf_SolverKind::Gpu),
          "kind gpu is NOT executable when the probe fails");
    check(pf_ProblemInput::solverKindIsExecutable(pf_SolverKind::Cpu),
          "kind cpu is always executable");
    ::unsetenv("PF_CUOPT_FORCE_UNAVAILABLE");

    // And the ones that were already executable still are -- a ratchet that
    // silently widened would fail here.
    check(pf_ProblemInput::solverEngineIsExecutable(pf_SolverEngine::Clp),
          "clp is still executable at submit");
    check(pf_ProblemInput::solverEngineIsExecutable(pf_SolverEngine::Cbc),
          "cbc is still executable at submit");
    check(pf_ProblemInput::solverEngineIsExecutable(pf_SolverEngine::Symphony),
          "symphony is still executable at submit");
    check(pf_ProblemInput::solverEngineIsExecutable(pf_SolverEngine::Dip),
          "dip is still executable at submit");

    // THE TWO REGISTRIES AGREE: the backend exists AND the permission exists,
    // so a change that un-registered the backend while leaving the document
    // layer permissive (or the reverse) fails here.
    check(pf_SolverEngineRegistry::isRegistered("highs")
              && pf_ProblemInput::solverEngineIsExecutable(pf_SolverEngine::Highs),
          "highs is BUILT and PERMITTED, asserted explicitly");

    // The E-side and the codec side must give the SAME answer. They are two
    // functions in two files; this is what stops them drifting apart.
    check(pf_SolverEngineRegistry::isExecutable("highs")
              == pf_ProblemInput::solverEngineIsExecutable(pf_SolverEngine::Highs),
          "the E-side and codec-side executability answers agree for highs");
}

} // namespace

int main()
{
    std::printf("pf_EngineHighs_Parity_Tests -- pf_Engine_Highs against clp and cbc\n");

    testLpObjectiveAndDualParity();
    testInfeasibleLpTransportsARay();
    testMipObjectiveParity();
    testDescribeAllListsHighsAsExecutable();
    testSubmitOfAnEngineHighsDocumentIsAccepted();

    if (g_Failures == 0)
    {
        std::printf("PASS  cross-engine parity: objectives, duals through the new transport, "
                    "and the standing highs refusal\n");
        return 0;
    }
    std::printf("FAIL  %d assertion(s) in the HiGHS parity suite\n", g_Failures);
    return 1;
}
