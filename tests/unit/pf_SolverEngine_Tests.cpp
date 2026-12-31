//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// THE ENGINE SEAM's own target.
//
// The seam claims three things, and each is asserted here rather than argued:
//
//   1. THE REGISTRY RESOLVES what it says it resolves, and -- the load-bearing
//      half -- does NOT resolve "dip". A registry that quietly accepted "dip"
//      would hand a caller a coordinator through an engine handle.
//   2. THE CAPABILITIES ARE TRUE. Every bit is checked against what the wrapped
//      code actually exposes, and where the honest answer is "no" it is
//      asserted as no. cbc reports duals=false and warm starts=false; symphony
//      reports warm starts=false. Those are the interesting bits, because they
//      are the ones a plausible-looking wrapper would get wrong by being
//      generous.
//   3. THE WRAP CHANGES NO ARITHMETIC. One LP is solved TWICE -- once through a
//      naked OsiClpSolverInterface, as a call site without the seam would, and
//      once through the registry -- and the status, the objective, the primal
//      solution and the row duals must agree to 1e-9. This is the test that
//      would fail if a wrapper reordered a setting or dropped a tolerance.
//
// The LP is small and its optimum is computed by hand below, so a run in which
// BOTH paths were broken the same way still fails.

#include "pf_SolverEngine.h"

// The ONE function the codec and every caps() share.
#include "pf_EngineCapabilityFacts.h"
#include "pf_Engine_Cbc.h"

// The failure-detail grammar every reported solver failure uses.
#include "pf_SolverFailureDetail.h"

#include <coin/CbcModel.hpp>
#include <coin/CoinPackedMatrix.hpp>
#include <coin/CoinPackedVector.hpp>
#include <coin/OsiClpSolverInterface.hpp>
#include <coin/OsiSymSolverInterface.hpp>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

namespace
{

int g_Failures = 0;
const double kTolerance = 1.0e-9;

void check(bool condition, const char* what)
{
    if (!condition)
    {
        std::printf("FAIL: %s\n", what);
        ++g_Failures;
    }
}

void checkNear(double actual, double expected, const char* what)
{
    if (!(std::fabs(actual - expected) <= kTolerance))
    {
        std::printf("FAIL: %s (expected %.12g, got %.12g)\n", what, expected, actual);
        ++g_Failures;
    }
}

//---------------------------------------------------------------------------
// THE SHARED INSTANCE.
//
//   minimize   3 x0 + 5 x1
//   subject to  x0 +   x1 >= 4      (r0)
//                     2 x1 >= 6      (r1)
//               x0, x1 >= 0
//
// By hand: r1 forces x1 >= 3. With x1 = 3, r0 needs x0 >= 1. Cost is
// 3(1) + 5(3) = 18. Raising x1 above 3 costs 5 and saves at most 3, so the
// optimum is x = (1, 3) with objective 18. Both duals are non-zero at the
// optimum (r0 is tight and r1 is tight), which is what makes the dual
// comparison below discriminating rather than a comparison of two zeros.
//---------------------------------------------------------------------------
void buildInstance(OsiSolverInterface& model)
{
    const int    numCols = 2;
    const int    numRows = 2;
    const double objective[] = { 3.0, 5.0 };
    const double colLower[]  = { 0.0, 0.0 };
    const double colUpper[]  = { 1.0e30, 1.0e30 };
    const double rowLower[]  = { 4.0, 6.0 };
    const double rowUpper[]  = { 1.0e30, 1.0e30 };

    CoinPackedMatrix matrix(false, 0, 0);
    matrix.setDimensions(0, numCols);

    CoinPackedVector r0;
    r0.insert(0, 1.0);
    r0.insert(1, 1.0);
    matrix.appendRow(r0);

    CoinPackedVector r1;
    r1.insert(1, 2.0);
    matrix.appendRow(r1);

    check(matrix.getNumRows() == numRows, "the instance has two rows");

    model.loadProblem(matrix, colLower, colUpper, objective, rowLower, rowUpper);
    model.setObjSense(1.0);
}

//---------------------------------------------------------------------------
// 1. The registry.
//---------------------------------------------------------------------------
void testRegistryResolvesTheThreeEngines()
{
    const std::unique_ptr<pf_SolverEngineBackend> clp = pf_SolverEngineRegistry::create("clp");
    const std::unique_ptr<pf_SolverEngineBackend> cbc = pf_SolverEngineRegistry::create("cbc");
    const std::unique_ptr<pf_SolverEngineBackend> sym = pf_SolverEngineRegistry::create("symphony");

    check(clp != NULL, "the registry resolves clp");
    check(cbc != NULL, "the registry resolves cbc");
    check(sym != NULL, "the registry resolves symphony");

    if (clp) check(std::string(clp->name()) == "clp", "clp reports its own name");
    if (cbc) check(std::string(cbc->name()) == "cbc", "cbc reports its own name");
    if (sym) check(std::string(sym->name()) == "symphony", "symphony reports its own name");

    check(pf_SolverEngineRegistry::isRegistered("clp"), "clp is registered");
    check(pf_SolverEngineRegistry::isRegistered("cbc"), "cbc is registered");
    check(pf_SolverEngineRegistry::isRegistered("symphony"), "symphony is registered");
}

void testRegistryRefusesDipAndUnknownNames()
{
    // THE POINT OF THE WHOLE EXCLUSION. DIP is a coordinator; resolving it here
    // would hand a caller something that runs a decomposition through a handle
    // that promises to solve a matrix.
    check(!pf_SolverEngineRegistry::isRegistered("dip"), "dip is NOT registered");
    check(pf_SolverEngineRegistry::create("dip") == NULL, "the registry will not construct dip");

    // highs IS REGISTERED AND EXECUTABLE. The cases that pinned it "not
    // registered yet" and then "registered but NOT executable" are turned over
    // rather than removed -- a retirement is proved instead of merely no longer
    // contradicted (workbench_contract.md s3.1). Per-binding dispatch runs it at
    // priceSubproblem, resourceSubproblem and resourceMaster (lanes pfe001,
    // pfe004h and pfe-mixed), so the statement is the SHARPER one -- registered
    // AND executable AND still absent from the price master's engine table.
    //
    // The price-master half of that statement is asserted in
    // pf_EngineHighs_Parity_Tests rather than here, and deliberately: it is a
    // question for pf_ProblemInput::solverEngineAllowedForRole(), and this
    // target links only the engine backends and COIN-OR -- not
    // pf_problem_input. Asserting it here would mean adding a library to this
    // target to test something that is not this target's subject.
    check(pf_SolverEngineRegistry::isRegistered("highs"), "highs IS registered");
    check(pf_SolverEngineRegistry::isExecutable("highs"),
          "highs IS executable -- the submit refusal is retired");
    // cuopt is REGISTERED, and its executability is CONDITIONAL.
    //
    // There is NO build-time dependency on cuOpt, so the adapter is compiled in
    // on every machine and registration is unconditional.
    //
    // THE EXECUTABILITY HALF is the one answer in this registry that depends on
    // the MACHINE. Both branches are pinned
    // here rather than one, because a probe wired to a constant would satisfy
    // either branch alone. The environment is moved between them; the probe
    // caches on exactly these variables, so this measures twice rather than
    // reading one answer twice.
    check(pf_SolverEngineRegistry::isRegistered("cuopt"),
          "cuopt IS registered -- the adapter is compiled in unconditionally");

    ::setenv("PF_CUOPT_FORCE_UNAVAILABLE", "1", 1);
    check(!pf_SolverEngineRegistry::isExecutable("cuopt"),
          "cuopt is NOT executable when the probe fails (branch 1 of 2)");
    ::unsetenv("PF_CUOPT_FORCE_UNAVAILABLE");

    // Branch 2 -- the ACCEPTANCE branch -- needs a loadable stub, and this
    // target is not handed one: the stubs are PF_BUILD_TEST_TOOLS artefacts and
    // wiring them here would make this target depend on a tools option it has
    // never needed. It is asserted in pf_EngineCuOpt_Loader_Tests instead,
    // which is built precisely when both options are on and which pins BOTH
    // branches plus the codec-side agreement. Recorded rather than silently
    // omitted, as the price-master half of the highs assertion is recorded
    // above.
    check(!pf_SolverEngineRegistry::isRegistered(""), "the empty name is not registered");
    check(!pf_SolverEngineRegistry::isRegistered("CLP"), "resolution is case-sensitive");
    check(pf_SolverEngineRegistry::create("CLP") == NULL, "an uppercase name does not resolve");
}

//---------------------------------------------------------------------------
// 2. Capability truthfulness.
//---------------------------------------------------------------------------
void testCapsAreTruthful()
{
    const std::unique_ptr<pf_SolverEngineBackend> clp = pf_SolverEngineRegistry::create("clp");
    const std::unique_ptr<pf_SolverEngineBackend> cbc = pf_SolverEngineRegistry::create("cbc");
    const std::unique_ptr<pf_SolverEngineBackend> sym = pf_SolverEngineRegistry::create("symphony");
    if (!clp || !cbc || !sym) return;

    const pf_EngineCaps clpCaps = clp->caps();
    const pf_EngineCaps cbcCaps = cbc->caps();
    const pf_EngineCaps symCaps = sym->caps();

    // clp: the LP engine, and the only one that answers duals and rays. Both
    // are exercised for real by pf_BendersCuts_Tests through the very same
    // interface, which is what entitles this to say yes.
    check(clpCaps.lp,              "clp: lp");
    check(!clpCaps.mip,            "clp: NOT mip -- an integral master goes to cbc");
    check(clpCaps.duals,           "clp: duals");
    check(clpCaps.dualRays,        "clp: dualRays");
    check(clpCaps.warmStartPrimal, "clp: warmStartPrimal -- resolve() after initialSolve()");
    check(clpCaps.warmStartDual,   "clp: warmStartDual");
    check(clpCaps.proofStatuses,   "clp: proofStatuses");

    // cbc: TESTED FOR WHAT IS TRUE, DOCUMENTED FOR WHAT IS NOT. A
    // branch-and-bound solve publishes no dual certificate, and this engine
    // holds no model between solves, so there is nothing to warm-start from.
    check(cbcCaps.mip,              "cbc: mip");
    check(!cbcCaps.duals,           "cbc: NOT duals -- b&b certifies no value function");
    check(!cbcCaps.dualRays,        "cbc: NOT dualRays");
    check(!cbcCaps.warmStartPrimal, "cbc: NOT warmStartPrimal -- a fresh tree per solve");
    check(!cbcCaps.warmStartDual,   "cbc: NOT warmStartDual");

    // cbc owns no interface, and that is asserted rather than left implicit:
    // it is the fresh-instance rule.
    check(cbc->createOsi(false) == NULL, "cbc hands back no owned interface");

    // symphony: no warm start, and that is SYMPHONY's property.
    check(symCaps.mip,              "symphony: mip");
    check(!symCaps.warmStartPrimal, "symphony: NOT warmStartPrimal");
    check(!symCaps.warmStartDual,   "symphony: NOT warmStartDual");
    check(!symCaps.duals,           "symphony: NOT duals");
    check(symCaps.proofStatuses,    "symphony: proofStatuses");

    // No engine claims a GPU. The refusal inventory keeps `kind: gpu` refused,
    // and the snapshot has to agree with it.
    check(!clpCaps.gpu && !cbcCaps.gpu && !symCaps.gpu, "no engine claims gpu");
}

void testUnsupportedVerbsRefuseRatherThanSilentlySucceed()
{
    const std::unique_ptr<pf_SolverEngineBackend> cbc = pf_SolverEngineRegistry::create("cbc");
    if (!cbc) return;

    OsiClpSolverInterface model;
    model.messageHandler()->setLogLevel(0);
    buildInstance(model);

    // cbc does not solve an owned LP -- it has no owned anything. A no-op that
    // returned success would report a zero objective as an answer.
    pf_EngineSolveResult result;
    const pf_Status refused = cbc->solveLp(model, false, result);
    check(!refused, "cbc REFUSES solveLp rather than silently succeeding");

    const std::unique_ptr<pf_SolverEngineBackend> clp = pf_SolverEngineRegistry::create("clp");
    if (!clp) return;
    pf_EngineSolveResult mipResult;
    const pf_Status mipRefused = clp->solveMip(model, mipResult);
    check(!mipRefused, "clp REFUSES solveMip rather than silently succeeding");
}

//---------------------------------------------------------------------------
// 3. Naked path versus wrapped path.
//---------------------------------------------------------------------------
void testNakedAndWrappedAgreeOnOneLp()
{
    // (a) THE NAKED PATH, written exactly as pf_BendersMaster::solveMaster()
    // and pf_SubprobService_Solver_Manager::runResourceSolve() wrote it before
    // the seam.
    OsiClpSolverInterface naked;
    naked.messageHandler()->setLogLevel(0);
    buildInstance(naked);
    naked.initialSolve();

    check(naked.isProvenOptimal(), "naked path proves optimality");
    checkNear(naked.getObjValue(), 18.0, "naked path reaches the hand-computed optimum");

    const int nakedCols = naked.getNumCols();
    const std::vector<double> nakedPrimal(naked.getColSolution(),
                                          naked.getColSolution() + nakedCols);
    const std::vector<double> nakedDuals(naked.getRowPrice(),
                                         naked.getRowPrice() + naked.getNumRows());

    // (b) THE WRAPPED PATH, through the registry.
    const std::unique_ptr<pf_SolverEngineBackend> engine = pf_SolverEngineRegistry::create("clp");
    check(engine != NULL, "the registry resolves clp for the parity check");
    if (!engine) return;

    OsiSolverInterface* const owned = engine->createOsi(false);
    check(owned != NULL, "clp hands back an owned interface");
    if (owned == NULL) return;

    buildInstance(*owned);

    pf_EngineSolveResult result;
    const pf_Status solved = engine->solveLp(*owned, false, result);
    check(static_cast<bool>(solved), "the wrapped solve reports success");
    check(result.status == pf_EngineStatus::Optimal, "the wrapped solve proves optimality");

    // The three comparisons that matter.
    checkNear(result.objective, naked.getObjValue(), "objective: wrapped == naked");
    checkNear(result.objective, 18.0, "objective: wrapped reaches the hand-computed optimum");

    check(result.primal.size() == nakedPrimal.size(), "primal: same column count");
    if (result.primal.size() == nakedPrimal.size())
    {
        for (std::size_t i = 0U; i < nakedPrimal.size(); ++i)
        {
            checkNear(result.primal[i], nakedPrimal[i], "primal: wrapped == naked");
        }
    }
    // Pinned to the hand computation as well, so two identically broken paths
    // still fail.
    if (result.primal.size() == 2U)
    {
        checkNear(result.primal[0], 1.0, "primal: x0 == 1 by hand");
        checkNear(result.primal[1], 3.0, "primal: x1 == 3 by hand");
    }

    // DUALS ARE READ FROM THE MODEL, which is the documented contract: the
    // pf_BendersCuts helpers take an OsiSolverInterface& and this is how a
    // caller reaches them. Comparing them proves the wrap did not disturb the
    // basis the cut algebra depends on.
    const std::vector<double> wrappedDuals(owned->getRowPrice(),
                                           owned->getRowPrice() + owned->getNumRows());
    check(wrappedDuals.size() == nakedDuals.size(), "duals: same row count");
    if (wrappedDuals.size() == nakedDuals.size())
    {
        for (std::size_t i = 0U; i < nakedDuals.size(); ++i)
        {
            checkNear(wrappedDuals[i], nakedDuals[i], "duals: wrapped == naked");
        }
    }

    delete owned;
}

void testWarmStartPathAgreesToo()
{
    // The second solve is the one the campaign actually spends its time in, so
    // the warm path is compared as well as the cold one.
    const std::unique_ptr<pf_SolverEngineBackend> engine = pf_SolverEngineRegistry::create("clp");
    if (!engine) return;

    OsiSolverInterface* const owned = engine->createOsi(false);
    if (owned == NULL) return;
    buildInstance(*owned);

    pf_EngineSolveResult cold;
    engine->solveLp(*owned, false, cold);

    pf_EngineSolveResult warm;
    const pf_Status solved = engine->solveLp(*owned, true, warm);

    check(static_cast<bool>(solved), "the warm re-solve reports success");
    check(warm.status == pf_EngineStatus::Optimal, "the warm re-solve proves optimality");
    checkNear(warm.objective, cold.objective, "warm re-solve matches the cold objective");
    checkNear(warm.objective, 18.0, "warm re-solve still reaches 18");

    delete owned;
}

void testNameDisciplineIsAppliedOnlyWhenAsked()
{
    // The two clp sites differ in exactly this, and the difference is the whole
    // reason createOsi takes a flag rather than always setting the discipline.
    //
    // MEASURED, AND IT CORRECTS A COMMENT. pf_BendersMaster::setup() says "Osi
    // defaults to discipline 0"; this vendored OsiClpSolverInterface actually
    // comes up at 1 already, so the master's explicit setIntParam is a no-op
    // and the resource child -- which never sets it -- runs at discipline
    // 1 throughout. The flag is carried through the wrapper rather than
    // dropped: it is what the site asked for, the assertion below pins the
    // behaviour that is really there, and a future engine whose default differs
    // would then get what the master intended.
    const std::unique_ptr<pf_SolverEngineBackend> engine = pf_SolverEngineRegistry::create("clp");
    if (!engine) return;

    OsiSolverInterface* const disciplined = engine->createOsi(true);
    OsiSolverInterface* const plain       = engine->createOsi(false);
    check(disciplined != NULL && plain != NULL, "both interfaces are constructed");

    if (disciplined != NULL && plain != NULL)
    {
        int disciplinedValue = -1;
        int plainValue = -1;
        disciplined->getIntParam(OsiNameDiscipline, disciplinedValue);
        plain->getIntParam(OsiNameDiscipline, plainValue);

        check(disciplinedValue == 1, "createOsi(true) yields name discipline 1");

        // Asserted as EQUAL rather than as 0, because 1 is what this build
        // does. Writing 0 here would be asserting the comment instead of the
        // code, which is the failure this target exists to prevent.
        check(plainValue == 1,
              "createOsi(false) leaves OsiClp's own default, which is 1 in this build");
        check(disciplinedValue == plainValue,
              "the flag changes nothing for clp in this build -- measured, not assumed");
    }

    delete disciplined;
    delete plain;
}

//---------------------------------------------------------------------------
// 4. describeAll determinism.
//---------------------------------------------------------------------------
void testDescribeAllIsDeterministic()
{
    const std::string first  = pf_SolverEngineRegistry::describeAll();
    const std::string second = pf_SolverEngineRegistry::describeAll();

    check(first == second, "describeAll is byte-identical across calls");
    check(!first.empty(), "describeAll produces a snapshot");

    // Sorted, constant order -- a consumer diffing two snapshots must not see a
    // reordering reported as a change.
    const std::vector<std::string> names = pf_SolverEngineRegistry::names();
    // Five engines. The sorted-order assertion is pinned, never relaxed:
    // cuopt sorts between clp and highs, so a registry that appended
    // instead of inserting fails here. That is the whole value of pinning the
    // order rather than the set.
    check(names.size() == 5U, "five engines are registered (cuopt among them)");
    if (names.size() == 5U)
    {
        check(names[0] == "cbc" && names[1] == "clp" && names[2] == "cuopt"
                  && names[3] == "highs" && names[4] == "symphony",
              "names() is sorted");
    }

    const std::string::size_type cbcAt = first.find("\"cbc\"");
    const std::string::size_type clpAt = first.find("\"clp\"");
    const std::string::size_type symAt = first.find("\"symphony\"");
    check(cbcAt != std::string::npos, "the snapshot names cbc");
    check(clpAt != std::string::npos, "the snapshot names clp");
    check(symAt != std::string::npos, "the snapshot names symphony");
    check(cbcAt < clpAt && clpAt < symAt, "the snapshot keeps names() order");

    check(first.find("\"dip\"") == std::string::npos,
          "the snapshot does NOT name dip");

    // The capability keys are all present, so a consumer can rely on the shape.
    check(first.find("\"warmStartPrimal\"") != std::string::npos, "snapshot carries warmStartPrimal");
    check(first.find("\"proofStatuses\"")   != std::string::npos, "snapshot carries proofStatuses");
    check(first.find("\"gpu\"")             != std::string::npos, "snapshot carries gpu");
}

void testStatusNamesAreStable()
{
    check(std::string(pf_EngineStatusName(pf_EngineStatus::Optimal)) == "optimal",
          "status name: optimal");
    check(std::string(pf_EngineStatusName(pf_EngineStatus::PrimalInfeasible)) == "primal_infeasible",
          "status name: primal_infeasible");
    check(std::string(pf_EngineStatusName(pf_EngineStatus::DualInfeasible)) == "dual_infeasible",
          "status name: dual_infeasible");
    check(std::string(pf_EngineStatusName(pf_EngineStatus::NotSolved)) == "not_solved",
          "status name: not_solved");
}

} // namespace

//--------------------------------------------------------------------------
// THE ONE-FUNCTION INVARIANT, AND THE PROOF-STATUS SPLIT.
//--------------------------------------------------------------------------

void testDualRaysComesFromTheSharedFunction()
{
    // WHY THIS ASSERTION EXISTS WHEN THE ANSWER IS STRUCTURAL.
    //
    // Every pf_Engine_*::caps() already sets dualRays by CALLING
    // pf_EngineNameSupportsDualRays(), so today this cannot fail -- and that is
    // the point of arranging it that way rather than the reason to skip the
    // check. What this catches is an engine added LATER that hardcodes its own
    // bit: the loop below asks the registry for every name it knows, so a sixth
    // engine is covered the day it is registered without anyone remembering to
    // extend this test.
    //
    // The hazard is real and it is silent. pf_ProblemInput.cpp refuses a
    // ray-incapable engine at a resource child from this same function. Two
    // tables that disagreed would mean validation accepting a binding the
    // runtime cannot certify, or refusing one it can, with nothing failing.
    const std::vector<std::string> names = pf_SolverEngineRegistry::names();
    for (std::size_t index = 0U; index < names.size(); ++index)
    {
        const std::unique_ptr<pf_SolverEngineBackend> engine =
            pf_SolverEngineRegistry::create(names[index]);
        if (!engine)
        {
            check(false, "registry: create() returned NULL for a name it lists");
            continue;
        }
        check(engine->caps().dualRays == pf_EngineNameSupportsDualRays(names[index]),
              ("dualRays agrees with pf_EngineCapabilityFacts.h for " + names[index]).c_str());
    }

    // The VALUES, pinned by name. The loop above proves agreement; without this
    // it would also be satisfied by a function and a caps() that were wrong in
    // the same direction.
    check(pf_EngineNameSupportsDualRays("clp"),      "facts: clp reports dualRays");
    check(pf_EngineNameSupportsDualRays("highs"),    "facts: highs reports dualRays (measured)");
    check(!pf_EngineNameSupportsDualRays("cbc"),     "facts: cbc does NOT");
    check(!pf_EngineNameSupportsDualRays("symphony"),"facts: symphony does NOT");
    check(!pf_EngineNameSupportsDualRays("cuopt"),   "facts: cuopt does NOT -- the C API exposes no certificate getter");

    // The SAFE default. An unknown name must be ray-INCAPABLE: treating it as
    // capable would accept a binding at a resource child that then failed at run
    // time with no certificate, which is the outcome the refusal exists to move
    // forward to submit.
    check(!pf_EngineNameSupportsDualRays("dip"),      "facts: dip is not ray-capable");
    check(!pf_EngineNameSupportsDualRays("custom"),   "facts: custom is not ray-capable");
    check(!pf_EngineNameSupportsDualRays("hihgs"),    "facts: a MISSPELLING defaults to NOT ray-capable");
    check(!pf_EngineNameSupportsDualRays(""),         "facts: the empty name defaults to NOT ray-capable");
}

void testProofStatusSplitsTheEnginesTheWayCertificationNeeds()
{
    // pf_EngineSolveIsProven() is what decides whether a pricing round may close
    // the loop. BOTH halves of it are asserted here, because a predicate that
    // consulted only one would look correct on the CPU matrix.
    const std::vector<std::string> names = pf_SolverEngineRegistry::names();
    for (std::size_t index = 0U; index < names.size(); ++index)
    {
        const std::unique_ptr<pf_SolverEngineBackend> engine =
            pf_SolverEngineRegistry::create(names[index]);
        if (!engine) continue;
        const pf_EngineCaps caps = engine->caps();

        // HALF ONE: a non-Optimal status is NEVER a proof, whatever the engine
        // claims about its own proof vocabulary. A time limit is not a theorem.
        check(!pf_EngineSolveIsProven(caps, pf_EngineStatus::Unknown),
              ("unproven on Unknown: " + names[index]).c_str());
        check(!pf_EngineSolveIsProven(caps, pf_EngineStatus::NotSolved),
              ("unproven on NotSolved: " + names[index]).c_str());

        // HALF TWO: on Optimal, the answer is the engine's own proofStatuses bit.
        check(pf_EngineSolveIsProven(caps, pf_EngineStatus::Optimal) == caps.proofStatuses,
              ("Optimal is proved exactly when proofStatuses is true: " + names[index]).c_str());
    }

    // THE SPLIT THAT MAKES CERTIFICATION REACHABLE AT ALL. cuopt is the one
    // engine in this registry with no measured proof vocabulary, so every empty
    // round it produces is uncertified on its own merits and needs no test hook.
    // Everything else answers TRUE, which is why the CPU lanes need
    // PF_PRICING_FORCE_UNPROVEN to reach the branch -- and why every inherited
    // lane is byte-stable by construction rather than by exemption.
    const std::unique_ptr<pf_SolverEngineBackend> cuopt =
        pf_SolverEngineRegistry::create("cuopt");
    check(cuopt && !cuopt->caps().proofStatuses,
          "cuopt reports NO proof statuses -- its rounds are uncertified without any hook");
    for (std::size_t index = 0U; index < names.size(); ++index)
    {
        if (names[index] == "cuopt") continue;
        const std::unique_ptr<pf_SolverEngineBackend> engine =
            pf_SolverEngineRegistry::create(names[index]);
        check(engine && engine->caps().proofStatuses,
              ("every other engine reports proof statuses: " + names[index]).c_str());
    }

    // The proofStatus vocabulary, spelled exactly as the envelope carries it.
    check(std::string(PF_PROOF_STATUS_PROVED) == "proved", "vocabulary: proved");
    check(std::string(PF_PROOF_STATUS_UNPROVEN) == "unproven", "vocabulary: unproven");
    check(std::string(PF_PROOF_STATUS_NOT_APPLICABLE) == "not_applicable",
          "vocabulary: not_applicable");
}

//--------------------------------------------------------------------------
// THE FAILURE-DETAIL GRAMMAR.
//
// The detail a leaf puts on the wire when its solve fails is parsed by later
// readers (the master reads `termination=`), so its shape is pinned here, without
// DDS: the constant prefix first, then engine / termination / the engine's own
// message, then rmp_id / iteration; fields split on "; "; no value ever
// carries a ';'.
//--------------------------------------------------------------------------
namespace
{

std::vector<std::string> splitDetail(const std::string& detail)
{
    std::vector<std::string> fields;
    std::string::size_type begin = 0;
    for (;;)
    {
        const std::string::size_type at = detail.find("; ", begin);
        if (at == std::string::npos)
        {
            fields.push_back(detail.substr(begin));
            return fields;
        }
        fields.push_back(detail.substr(begin, at - begin));
        begin = at + 2;
    }
}

} // namespace

void testFailureDetailGrammar()
{
    // THE MEASURED CASE: d2-dw-leaf-cbc, cbc refusing the OsiSym container.
    const std::string full = pf_BuildSolverFailureDetail(
        "the local subproblem solve failed", "cbc", "not_solved",
        "The resource master is not held in the expected solver interface.",
        989566333956235745ULL, 1UL);
    check(full ==
          "the local subproblem solve failed; engine=cbc; termination=not_solved; "
          "The resource master is not held in the expected solver interface.; "
          "rmp_id=989566333956235745; iteration=1",
          "detail: the full grammar, in order, for a refusal");

    const std::vector<std::string> fields = splitDetail(full);
    check(fields.size() == 6U, "detail: a split on '; ' recovers exactly six fields");
    if (fields.size() == 6U)
    {
        check(fields[0] == "the local subproblem solve failed", "detail: the fixed prefix is first");
        check(fields[1] == "engine=cbc", "detail: engine= is the first new field");
        check(fields[2] == "termination=not_solved", "detail: termination= follows it");
        check(fields[3] == "The resource master is not held in the expected solver interface.",
              "detail: the engine's own message is last among the new fields");
        check(fields[4] == "rmp_id=989566333956235745", "detail: rmp_id= stays second to last");
        check(fields[5] == "iteration=1", "detail: iteration= stays last");
    }

    // NO ';' IN ANY VALUE, and the record stays one line.
    const std::string hostile = pf_BuildSolverFailureDetail(
        "prefix; with a separator", "odd;name", "not;a;status",
        "first line; second\nthird\r", 7ULL, 3UL);
    check(hostile ==
          "prefix, with a separator; engine=odd,name; termination=not,a,status; "
          "first line, second third ; rmp_id=7; iteration=3",
          "detail: ';' becomes ',' and CR/LF become a blank in every value");
    check(splitDetail(hostile).size() == 6U,
          "detail: a sanitised message cannot add a field");
    check(hostile.find('\n') == std::string::npos && hostile.find('\r') == std::string::npos,
          "detail: the record stays one line");

    // THE OMISSIONS. Engine only (no termination known), and nothing at all --
    // the latter is the constant prefix alone, byte for byte.
    check(pf_BuildSolverFailureDetail("the resource subproblem solve failed", "clp", "", "",
                                      11ULL, 4UL) ==
              "the resource subproblem solve failed; engine=clp; rmp_id=11; iteration=4",
          "detail: an empty termination and message are omitted");
    check(pf_BuildSolverFailureDetail("the local subproblem solve failed", "", "", "",
                                      11ULL, 4UL) ==
              "the local subproblem solve failed; rmp_id=11; iteration=4",
          "detail: with no engine fields it is the plain detail exactly");
    check(pf_BuildSolverFailureDetail("the local subproblem solve failed", "", "",
                                      "The price subproblem has no prices payload.", 1ULL, 2UL) ==
              "the local subproblem solve failed; The price subproblem has no prices payload.; "
              "rmp_id=1; iteration=2",
          "detail: a message with no engine still sits before rmp_id");

    // The engine half on its own, for a diagnostic with no request.
    check(pf_SolverEngineFields("cbc", "not_solved") == "engine=cbc; termination=not_solved",
          "fields: engine= then termination=");
    check(pf_SolverEngineFields("highs", "") == "engine=highs", "fields: termination omitted");
    check(pf_SolverEngineFields("", "") == "", "fields: nothing known, nothing written");

    // The termination values are the engine-status names, spelled as the
    // solver.engine_solve stamp spells them, so one reader parses both.
    check(pf_SolverEngineFields("cbc", pf_EngineStatusName(pf_EngineStatus::NotSolved)) ==
              "engine=cbc; termination=not_solved",
          "fields: termination uses pf_EngineStatusName's spelling");
}

// THE PROOF FIELD. A mid that completed the proof of
// its child's infeasibility claim says so with `proof=confirmed`; nothing else
// writes the field, and absent reads as `claimed`, so the root still re-proves
// a leaf's claim and no leaf detail carries the field.
void testFailureDetailProofField()
{
    // Emitted only when given, right after termination=.
    const std::string confirmed = pf_BuildSolverFailureDetail(
        "the mid's inner campaign failed", "dip_cbc_fallback", "primal_infeasible",
        "block 1 (subproblem service 20048) proved its pricing subproblem infeasible",
        42ULL, 1UL, "confirmed");
    check(confirmed ==
          "the mid's inner campaign failed; engine=dip_cbc_fallback; termination=primal_infeasible; "
          "proof=confirmed; block 1 (subproblem service 20048) proved its pricing subproblem "
          "infeasible; rmp_id=42; iteration=1",
          "proof: written after termination= when given");
    check(pf_BuildSolverFailureDetail("the local subproblem solve failed", "symphony",
                                      "primal_infeasible", "m", 1ULL, 2UL)
              == "the local subproblem solve failed; engine=symphony; termination=primal_infeasible; "
                 "m; rmp_id=1; iteration=2",
          "proof: omitted when not given -- the leaf's detail is unchanged");

    // The parser reads it; absent means claimed.
    pf_SolverFailureDetailFields fields;
    check(pf_ParseSolverFailureDetail(confirmed, fields)
              && fields.termination == "primal_infeasible" && fields.proof == "confirmed"
              && fields.engine == "dip_cbc_fallback" && fields.iterCount == 1UL
              && fields.message == "block 1 (subproblem service 20048) proved its pricing "
                                   "subproblem infeasible",
          "proof: parsed, and the message after it is still the message");
    pf_SolverFailureDetailFields leaf;
    check(pf_ParseSolverFailureDetail(
              pf_BuildSolverFailureDetail("the local subproblem solve failed", "symphony",
                                          "primal_infeasible", "m", 1ULL, 2UL),
              leaf)
              && leaf.proof == "claimed",
          "proof: absent reads as claimed");
    pf_SolverFailureDetailFields bare;
    check(pf_ParseSolverFailureDetail(
              pf_BuildSolverFailureDetail("p", "", "", "", 3ULL, 4UL, "confirmed"), bare)
              && bare.proof == "confirmed" && bare.engine.empty() && bare.termination.empty(),
          "proof: stands on its own when engine and termination are absent");
    check(pf_SolverEngineFields("dip", "unknown", "confirmed")
              == "engine=dip; termination=unknown; proof=confirmed",
          "fields: proof= is the third engine field");
}

// THE PARSER IS THE BUILDER'S INVERSE. The master
// reads a child's claim off `termination=`, so every shape the builder writes
// must come back field for field, and anything the builder did not write --
// the master's own republished no-solution detail, an empty string, a detail
// with its tail cut off -- must be refused rather than half-read.
void testFailureDetailParserInvertsTheBuilder()
{
    // THE MEASURED CLAIM: d2-state-infeasible's leaf 20048 at iteration 2.
    pf_SolverFailureDetailFields claim;
    check(pf_ParseSolverFailureDetail(
              pf_BuildSolverFailureDetail(
                  "the local subproblem solve failed", "symphony", "primal_infeasible",
                  "The symphony engine proved the subproblem to be primal infeasible.",
                  8911620549692488750ULL, 2UL),
              claim),
          "parse: the measured primal-infeasible detail parses");
    check(claim.prefix == "the local subproblem solve failed", "parse: the prefix");
    check(claim.engine == "symphony", "parse: engine=");
    check(claim.termination == "primal_infeasible", "parse: termination= is the claim");
    check(claim.message == "The symphony engine proved the subproblem to be primal infeasible.",
          "parse: the engine's message");
    check(claim.rmpId == 8911620549692488750ULL, "parse: rmp_id=");
    check(claim.iterCount == 2UL, "parse: iteration=");

    // Every omission the builder makes comes back as an empty field.
    pf_SolverFailureDetailFields fields;
    check(pf_ParseSolverFailureDetail(
              pf_BuildSolverFailureDetail("the resource subproblem solve failed", "clp", "", "",
                                          11ULL, 4UL),
              fields)
              && fields.engine == "clp" && fields.termination.empty() && fields.message.empty()
              && fields.rmpId == 11ULL && fields.iterCount == 4UL,
          "parse: engine only");
    check(pf_ParseSolverFailureDetail(
              pf_BuildSolverFailureDetail("the local subproblem solve failed", "", "", "",
                                          11ULL, 4UL),
              fields)
              && fields.engine.empty() && fields.termination.empty() && fields.message.empty(),
          "parse: the plain shape, no engine fields");
    check(pf_ParseSolverFailureDetail(
              pf_BuildSolverFailureDetail("the local subproblem solve failed", "", "",
                                          "The price subproblem has no prices payload.", 1ULL, 2UL),
              fields)
              && fields.engine.empty() && fields.termination.empty()
              && fields.message == "The price subproblem has no prices payload.",
          "parse: a message with no engine");
    check(pf_ParseSolverFailureDetail(
              pf_BuildSolverFailureDetail("prefix; with a separator", "odd;name", "not;a;status",
                                          "first line; second\nthird\r", 7ULL, 3UL),
              fields)
              && fields.prefix == "prefix, with a separator" && fields.engine == "odd,name"
              && fields.termination == "not,a,status"
              && fields.message == "first line, second third " && fields.iterCount == 3UL,
          "parse: sanitised values come back as the builder wrote them");

    // NOT THE GRAMMAR, so no claim. The master's own republication of a
    // no-solution outcome (recordNoSolution) comes back on the same channel.
    check(!pf_ParseSolverFailureDetail(
              "block=1; round=1; cause=reported_failure; waited_ms=1", fields),
          "parse: the master's own no-solution detail is refused");
    check(!pf_ParseSolverFailureDetail("", fields), "parse: empty is refused");
    check(!pf_ParseSolverFailureDetail(
              "the local subproblem solve failed; engine=cbc; termination=primal_infeasible",
              fields),
          "parse: a detail without rmp_id / iteration is refused");
    check(!pf_ParseSolverFailureDetail(
              "the local subproblem solve failed; rmp_id=x; iteration=2", fields),
          "parse: a non-numeric rmp_id is refused");
    check(!pf_ParseSolverFailureDetail(
              "p; engine=a; termination=b; m1; m2; rmp_id=1; iteration=2", fields),
          "parse: two message fields cannot have come from the builder");
}

//---------------------------------------------------------------------------
// cbc AT A PRICE LEAF: THE CONTAINER IS
// SYMPHONY'S, AND cbc SOLVES IT BY READING IT.
//
// The price container is an OsiSymSolverInterface that no engine may
// replace; the leaf hands it to the bound engine's solveMip() and then reads
// the column back off it with getColSolution(). A cbc that cast the container
// to OsiClpSolverInterface would refuse it ("The resource master is not held
// in the expected solver interface."), termination not_solved.
//
//   minimize   -2 x0 - x1
//   subject to  2 x0 + 2 x1 <= 3
//               x0, x1 in {0, 1, 2, 3, 4, 5}
//
// By hand: the row allows x0 + x1 <= 1.5, so an integral point has
// x0 + x1 <= 1. (1, 0) costs -2 and (0, 1) costs -1, so the integral
// optimum is x = (1, 0) with objective -2. The LP relaxation reaches
// (1.5, 0) at -3, which is what makes the integrality marking load-bearing:
// a copy that dropped it would report -3.
//---------------------------------------------------------------------------
void testCbcSolvesASymphonyPriceContainer()
{
    OsiSymSolverInterface sym;

    const double infinity    = sym.getInfinity();
    const double objective[] = { -2.0, -1.0 };
    const double colLower[]  = { 0.0, 0.0 };
    const double colUpper[]  = { 5.0, 5.0 };
    const double rowLower[]  = { -infinity };
    const double rowUpper[]  = { 3.0 };

    CoinPackedMatrix matrix(false, 0, 0);
    matrix.setDimensions(0, 2);

    CoinPackedVector r0;
    r0.insert(0, 2.0);
    r0.insert(1, 2.0);
    matrix.appendRow(r0);

    sym.loadProblem(matrix, colLower, colUpper, objective, rowLower, rowUpper);
    sym.setObjSense(1.0);
    sym.setInteger(0);
    sym.setInteger(1);

    check(sym.getNumCols() == 2, "cbc@Sym: the container holds two columns");
    check(sym.getNumIntegers() == 2, "cbc@Sym: the container marks both columns integral");

    // Constructed the way the leaf constructs it (pf_SubprobService_Solver_Manager
    // resolves the binding's engine through the registry).
    const std::unique_ptr<pf_SolverEngineBackend> cbc = pf_SolverEngineRegistry::create("cbc");
    check(cbc != NULL, "cbc@Sym: the registry resolves cbc");
    if (!cbc) return;

    pf_EngineSolveResult out;
    const pf_Status solved = cbc->solveMip(sym, out);

    if (!solved)
    {
        std::printf("  cbc@Sym refusal: %s\n",
            solved.error() ? solved.error()->message.c_str() : "(no message)");
    }
    std::printf("  cbc@Sym: termination=%s objective=%.12g\n",
        pf_EngineStatusName(out.status), out.objective);

    check(static_cast<bool>(solved), "cbc@Sym: solveMip accepts a SYMPHONY container");
    check(out.status == pf_EngineStatus::Optimal, "cbc@Sym: the solve is optimal");
    checkNear(out.objective, -2.0, "cbc@Sym: the integral optimum is -2");
    check(out.primal.size() == 2U, "cbc@Sym: one primal value per column");
    check(cbc->solvesCallerModel(), "cbc@Sym: solvesCallerModel() stays true");

    // The leaf reads the column off the container, so the answer has to be
    // THERE, not only in `out`.
    const double* const published = sym.getColSolution();
    check(published != NULL, "cbc@Sym: the container carries a column solution");
    if (published != NULL)
    {
        checkNear(published[0], 1.0, "cbc@Sym: x0 = 1 is published onto the container");
        checkNear(published[1], 0.0, "cbc@Sym: x1 = 0 is published onto the container");
    }
}

//---------------------------------------------------------------------
// A CBC TREE THAT STOPPED ON A LIMIT PROVED NOTHING.
//
// pf_CbcExitToOutcome() is the one read of a finished Cbc tree. These cases
// build the tree themselves, exactly as solveFreshTree() does (a bare CbcModel
// over an OsiClp model, log level 0), stop it on a limit, and hand it to the
// function. The limit is asserted to have been hit FIRST, from Cbc's own
// predicates, so a case can only pass for the reason it names. Two controls run
// the same models to completion: a proven optimum, and a proven infeasibility.
//---------------------------------------------------------------------

// A 0-1 knapsack whose LP relaxation is fractional, so the tree must branch:
// maximize sum v_i x_i subject to sum w_i x_i <= 26, written as a minimization.
void buildKnapsack(OsiClpSolverInterface& model)
{
    const int n = 12;
    const double weight[n] = { 7, 9, 11, 5, 13, 8, 6, 10, 12, 4, 3, 14 };
    const double value[n]  = { 9, 11, 14, 6, 17, 10, 7, 12, 15, 5, 4, 18 };
    std::vector<double> objective(n), colLower(n, 0.0), colUpper(n, 1.0);
    CoinPackedVector row;
    for (int j = 0; j < n; ++j)
    {
        objective[static_cast<std::size_t>(j)] = -value[j];
        row.insert(j, weight[j]);
    }
    CoinPackedMatrix matrix(false, 0, 0);
    matrix.setDimensions(0, n);
    matrix.appendRow(row);
    const double rowLower[] = { -model.getInfinity() };
    const double rowUpper[] = { 26.0 };
    model.loadProblem(matrix, &colLower[0], &colUpper[0], &objective[0], rowLower, rowUpper);
    model.setObjSense(1.0);
    for (int j = 0; j < n; ++j) model.setInteger(j);
    model.messageHandler()->setLogLevel(0);
}

// Integer-infeasible by parity and LP-feasible: 2 x_1 + ... + 2 x_8 = 7.
void buildParity(OsiClpSolverInterface& model)
{
    const int n = 8;
    std::vector<double> objective(n, 1.0), colLower(n, 0.0), colUpper(n, 1.0);
    CoinPackedVector row;
    for (int j = 0; j < n; ++j) row.insert(j, 2.0);
    CoinPackedMatrix matrix(false, 0, 0);
    matrix.setDimensions(0, n);
    matrix.appendRow(row);
    const double rowLower[] = { 7.0 };
    const double rowUpper[] = { 7.0 };
    model.loadProblem(matrix, &colLower[0], &colUpper[0], &objective[0], rowLower, rowUpper);
    model.setObjSense(1.0);
    for (int j = 0; j < n; ++j) model.setInteger(j);
    model.messageHandler()->setLogLevel(0);
}

enum class CbcStop { None, Nodes, Solutions };

pf_EngineSolveResult solveAndRead(OsiClpSolverInterface& model, CbcStop stop, const char* label)
{
    CbcModel tree(model);
    tree.setLogLevel(0);
    tree.messageHandler()->setLogLevel(0);
    if (stop == CbcStop::Nodes) tree.setMaximumNodes(0);
    if (stop == CbcStop::Solutions) tree.setMaximumSolutions(1);
    tree.branchAndBound();

    std::printf("  %s: cbc status=%d secondary=%d provenOptimal=%d provenInfeasible=%d "
                "nodeLimit=%d solutionLimit=%d incumbent=%s\n",
        label, tree.status(), tree.secondaryStatus(),
        tree.isProvenOptimal() ? 1 : 0, tree.isProvenInfeasible() ? 1 : 0,
        tree.isNodeLimitReached() ? 1 : 0, tree.isSolutionLimitReached() ? 1 : 0,
        tree.bestSolution() != NULL ? "yes" : "no");

    if (stop == CbcStop::Nodes)
    {
        check(tree.isNodeLimitReached() && !tree.isProvenOptimal() && !tree.isProvenInfeasible(),
              "cbc exit: precondition -- the tree stopped on its node limit, proving nothing");
    }
    if (stop == CbcStop::Solutions)
    {
        check(tree.isSolutionLimitReached() && !tree.isProvenOptimal(),
              "cbc exit: precondition -- the tree stopped on its solution limit, unproven");
    }

    pf_EngineSolveResult out;
    pf_CbcExitToOutcome(tree, model.getNumCols(), out);
    std::printf("  %s: outcome termination=%s iterationLimit=%d timeLimit=%d abandoned=%d "
                "primal=%zu\n",
        label, pf_EngineStatusName(out.status), out.iterationLimit ? 1 : 0,
        out.timeLimit ? 1 : 0, out.abandoned ? 1 : 0, out.primal.size());
    return out;
}

void testCbcLimitExitIsNotAProof()
{
    const std::unique_ptr<pf_SolverEngineBackend> cbc = pf_SolverEngineRegistry::create("cbc");
    check(cbc != NULL, "cbc exit: the registry resolves cbc");
    if (!cbc) return;
    const pf_EngineCaps caps = cbc->caps();

    // CONTROL 1: run to completion, a proven optimum -- Optimal and proved.
    {
        OsiClpSolverInterface model;
        buildKnapsack(model);
        const pf_EngineSolveResult out = solveAndRead(model, CbcStop::None, "knapsack, no limit");
        check(out.status == pf_EngineStatus::Optimal, "cbc exit: a finished tree is Optimal");
        check(pf_EngineSolveIsProven(caps, out.status), "cbc exit: a finished tree is proved");
        checkNear(out.objective, -33.0, "cbc exit: the knapsack optimum is 33 (as -33)");
    }

    // CONTROL 2: run to completion, a proven infeasibility. A
    // finished search with no solution (Cbc secondary 0) is a proof only over
    // a bounded relaxation, which the engine establishes and the bare map
    // cannot, so the control runs through the engine; the map's own answer for
    // this tree is asserted in testCbcMapAsksUnboundedFirst().
    {
        OsiClpSolverInterface model;
        buildParity(model);
        pf_EngineSolveResult out;
        check(static_cast<bool>(cbc->solveMip(model, out)), "cbc exit: the engine solves parity");
        std::printf("  parity through the engine: termination=%s\n", pf_EngineStatusName(out.status));
        check(out.status == pf_EngineStatus::PrimalInfeasible,
              "cbc exit: a proven infeasibility is PrimalInfeasible");
    }

    // (a) A SOLUTION limit with an incumbent. The incumbent is real;
    // the claim that it is optimal is not.
    {
        OsiClpSolverInterface model;
        buildKnapsack(model);
        const pf_EngineSolveResult out = solveAndRead(model, CbcStop::Solutions, "knapsack, 1 solution");
        check(out.status != pf_EngineStatus::Optimal,
              "cbc exit: a solution-limited tree is NOT reported Optimal");
        check(out.status != pf_EngineStatus::PrimalInfeasible,
              "cbc exit: a solution-limited tree is NOT reported PrimalInfeasible");
        check(out.iterationLimit, "cbc exit: the outcome says a count limit stopped the tree");
        check(!pf_EngineSolveIsProven(caps, out.status),
              "cbc exit: a solution-limited tree is UNPROVEN");
    }

    // (b) A NODE limit with no incumbent. No
    // solution is found, and that is not a proof that none exists.
    {
        OsiClpSolverInterface model;
        buildParity(model);
        const pf_EngineSolveResult out = solveAndRead(model, CbcStop::Nodes, "parity, 0 nodes");
        check(out.status != pf_EngineStatus::PrimalInfeasible,
              "cbc exit: a node-limited tree is NOT reported PrimalInfeasible");
        check(out.status != pf_EngineStatus::Optimal,
              "cbc exit: a node-limited tree is NOT reported Optimal");
        check(out.iterationLimit, "cbc exit: the outcome says the node limit stopped the tree");
        check(!pf_EngineSolveIsProven(caps, out.status),
              "cbc exit: a node-limited tree is UNPROVEN");
    }
}

//---------------------------------------------------------------------
// AN ALL-ZERO OPTIMUM IS A PROVED POINT ON EVERY ENGINE.
//
// A "returned no values" branch that fired on the LENGTH OF THE PACKED VECTOR
// would fire whenever the optimum is the origin. What the
// engine itself says about that point is measured here, on the leaf's own
// container (OsiSym) for the three MIP engines and on OsiClp for clp's LP arm:
//
//   minimize  x0 + 2 x1   subject to  x0 + x1 <= 1,  x in {0,1}^2
//
// By hand the optimum is x = (0, 0), objective 0. Every engine must answer
// Optimal with a column solution of one value per column -- transported in
// out.primal, or, for an engine that solves the caller's model, on the
// container -- and every value zero. So the engine's STATUS, not the packed
// vector, is what says there is a point: the origin is one.
//---------------------------------------------------------------------
void loadOriginInstance(OsiSolverInterface& model, bool integral)
{
    const double infinity    = model.getInfinity();
    const double objective[] = { 1.0, 2.0 };
    const double colLower[]  = { 0.0, 0.0 };
    const double colUpper[]  = { 1.0, 1.0 };
    const double rowLower[]  = { -infinity };
    const double rowUpper[]  = { 1.0 };

    CoinPackedMatrix matrix(false, 0, 0);
    matrix.setDimensions(0, 2);
    CoinPackedVector r0;
    r0.insert(0, 1.0);
    r0.insert(1, 1.0);
    matrix.appendRow(r0);

    model.loadProblem(matrix, colLower, colUpper, objective, rowLower, rowUpper);
    model.setObjSense(1.0);
    if (integral)
    {
        model.setInteger(0);
        model.setInteger(1);
    }
}

void checkOriginAnswer(const char* engineName, pf_SolverEngineBackend& engine,
                       OsiSolverInterface& model, const pf_Status& solved,
                       const pf_EngineSolveResult& out)
{
    const std::string label(engineName);
    std::printf("  origin@%s: termination=%s objective=%.12g transported=%zu solvesCallerModel=%d\n",
        engineName, pf_EngineStatusName(out.status), out.objective, out.primal.size(),
        engine.solvesCallerModel() ? 1 : 0);

    check(static_cast<bool>(solved), (label + ": the all-zero optimum is a successful solve").c_str());
    check(out.status == pf_EngineStatus::Optimal, (label + ": the all-zero optimum is Optimal").c_str());
    checkNear(out.objective, 0.0, (label + ": the all-zero optimum costs 0").c_str());

    const double* point = NULL;
    if (out.primal.size() == 2U)
    {
        point = out.primal.data();
    }
    else if (out.primal.empty() && engine.solvesCallerModel())
    {
        point = model.getColSolution();
    }
    check(point != NULL, (label + ": a column solution of one value per column exists").c_str());
    if (point != NULL)
    {
        checkNear(point[0], 0.0, (label + ": x0 = 0 at the origin").c_str());
        checkNear(point[1], 0.0, (label + ": x1 = 0 at the origin").c_str());
    }
}

void testAllZeroOptimumIsAProvedPoint()
{
    const char* const mipEngines[] = { "highs", "cbc", "symphony" };
    for (std::size_t engine_idx = 0; engine_idx < 3U; ++engine_idx)
    {
        const char* const engineName = mipEngines[engine_idx];
        const std::unique_ptr<pf_SolverEngineBackend> engine =
            pf_SolverEngineRegistry::create(engineName);
        check(engine != NULL, "the registry resolves the engine for the origin case");
        if (!engine) continue;

        OsiSymSolverInterface sym;
        loadOriginInstance(sym, true);
        pf_EngineSolveResult out;
        const pf_Status solved = engine->solveMip(sym, out);
        checkOriginAnswer(engineName, *engine, sym, solved, out);
    }

    const std::unique_ptr<pf_SolverEngineBackend> clp = pf_SolverEngineRegistry::create("clp");
    check(clp != NULL, "the registry resolves clp for the origin case");
    if (clp)
    {
        OsiClpSolverInterface lp;
        loadOriginInstance(lp, false);
        pf_EngineSolveResult out;
        const pf_Status solved = clp->solveLp(lp, false, out);
        checkOriginAnswer("clp", *clp, lp, solved, out);
    }
}

//---------------------------------------------------------------------
// THE ENGINE SEAMS. Each block below pins one rule,
// built over OsiClp models exactly as testCbcLimitExitIsNotAProof() builds
// its trees.
//---------------------------------------------------------------------

// gap-highs-dw's leaf 20048: 17 k1 + 41 k2 + 59 k3 + 49 k4 == 100 over the
// bounds 3, 2, 3, 2 has exactly two integer points, (0,1,1,0) at -100010 and
// (3,0,0,1) at -100015. Unbounded=true adds unb-dw's ray column instead:
// x1 + x2 + x3 == 1 over binaries, q >= 0 with cost -1, q - x1 - x2 - x3 >= -1.
void buildTwoPointKnapsack(OsiClpSolverInterface& model)
{
    const int n = 4;
    const double weight[n] = { 17, 41, 59, 49 };
    const double cost[n]   = { -17005, -41006, -59004, -49000 };
    const double upper[n]  = { 3, 2, 3, 2 };
    std::vector<double> objective(cost, cost + n), colLower(n, 0.0), colUpper(upper, upper + n);
    CoinPackedVector row;
    for (int j = 0; j < n; ++j) row.insert(j, weight[j]);
    CoinPackedMatrix matrix(false, 0, 0);
    matrix.setDimensions(0, n);
    matrix.appendRow(row);
    const double rowLower[] = { 100.0 };
    const double rowUpper[] = { 100.0 };
    model.loadProblem(matrix, &colLower[0], &colUpper[0], &objective[0], rowLower, rowUpper);
    model.setObjSense(1.0);
    for (int j = 0; j < n; ++j) model.setInteger(j);
    model.messageHandler()->setLogLevel(0);
}

void buildUnboundedBlock(OsiClpSolverInterface& model)
{
    const int n = 4;
    const double infinity = model.getInfinity();
    std::vector<double> objective = { 1.0, 3.0, 5.0, -1.0 };
    std::vector<double> colLower(n, 0.0);
    std::vector<double> colUpper = { 1.0, 1.0, 1.0, infinity };
    CoinPackedVector pick;
    pick.insert(0, 1.0); pick.insert(1, 1.0); pick.insert(2, 1.0);
    CoinPackedVector slack;
    slack.insert(0, -1.0); slack.insert(1, -1.0); slack.insert(2, -1.0); slack.insert(3, 1.0);
    CoinPackedMatrix matrix(false, 0, 0);
    matrix.setDimensions(0, n);
    matrix.appendRow(pick);
    matrix.appendRow(slack);
    const double rowLower[] = { 1.0, -1.0 };
    const double rowUpper[] = { 1.0, infinity };
    model.loadProblem(matrix, &colLower[0], &colUpper[0], &objective[0], rowLower, rowUpper);
    model.setObjSense(1.0);
    for (int j = 0; j < 3; ++j) model.setInteger(j);
    model.messageHandler()->setLogLevel(0);
}

// HiGHS's default mip_rel_gap 1e-4 lets it stop at -100010 (measured).
void testHighsProvesOnlyAtZeroGap()
{
    const std::unique_ptr<pf_SolverEngineBackend> highs = pf_SolverEngineRegistry::create("highs");
    check(highs != NULL, "the registry resolves highs");
    if (!highs) return;
    OsiClpSolverInterface model;
    buildTwoPointKnapsack(model);
    pf_EngineSolveResult out;
    check(static_cast<bool>(highs->solveMip(model, out)), "highs solves the two-point block");
    std::printf("  two-point block: highs status=%s objective=%.17g primal=%zu\n",
        pf_EngineStatusName(out.status), out.objective, out.primal.size());
    check(out.status == pf_EngineStatus::Optimal, "the two-point block is Optimal");
    checkNear(out.objective, -100015.0, "Optimal is the minimiser -100015, not -100010");
    check(out.primal.size() == 4U && std::fabs(out.primal[0] - 3.0) < 1e-6
              && std::fabs(out.primal[3] - 1.0) < 1e-6,
          "the minimiser is (3,0,0,1)");
}

// kUnboundedOrInfeasible is probed.
void testHighsUnboundedMipBlockIsProbed()
{
    const std::unique_ptr<pf_SolverEngineBackend> highs = pf_SolverEngineRegistry::create("highs");
    check(highs != NULL, "the registry resolves highs");
    if (!highs) return;
    OsiClpSolverInterface model;
    buildUnboundedBlock(model);
    pf_EngineSolveResult out;
    check(static_cast<bool>(highs->solveMip(model, out)), "highs solves the unbounded block");
    std::printf("  unbounded block: highs status=%s\n", pf_EngineStatusName(out.status));
    check(out.status == pf_EngineStatus::DualInfeasible,
          "a feasible MIP with an unbounded relaxation is DualInfeasible (proved)");
}

// The cbc map asks unbounded before infeasible, and a finished
// search with no solution is decided by the engine's probe, not by the map.
void testCbcMapAsksUnboundedFirst()
{
    const std::unique_ptr<pf_SolverEngineBackend> cbc = pf_SolverEngineRegistry::create("cbc");
    check(cbc != NULL, "the registry resolves cbc");
    if (!cbc) return;

    // The map alone over parity: secondary 0, no incumbent -- not a proof by itself.
    {
        OsiClpSolverInterface model;
        buildParity(model);
        const pf_EngineSolveResult out = solveAndRead(model, CbcStop::None, "parity, the map alone");
        check(out.status == pf_EngineStatus::Unknown,
              "the map alone does not call a finished empty search a proof");
    }
    // The map alone over an infeasible ROOT RELAXATION (x1 + x2 >= 3, binaries): secondary 1, a proof.
    {
        OsiClpSolverInterface model;
        CoinPackedVector row;
        row.insert(0, 1.0);
        row.insert(1, 1.0);
        CoinPackedMatrix matrix(false, 0, 0);
        matrix.setDimensions(0, 2);
        matrix.appendRow(row);
        const double colLower[] = { 0.0, 0.0 };
        const double colUpper[] = { 1.0, 1.0 };
        const double objective[] = { 1.0, 1.0 };
        const double rowLower[] = { 3.0 };
        const double rowUpper[] = { model.getInfinity() };
        model.loadProblem(matrix, colLower, colUpper, objective, rowLower, rowUpper);
        model.setInteger(0);
        model.setInteger(1);
        model.messageHandler()->setLogLevel(0);
        const pf_EngineSolveResult out = solveAndRead(model, CbcStop::None, "relaxation infeasible, the map alone");
        check(out.status == pf_EngineStatus::PrimalInfeasible,
              "a root relaxation proved infeasible is PrimalInfeasible from the map");
    }
    // unb-dw's block through the engine: Cbc's finished empty search, the
    // relaxation unbounded, the zero-objective MIP feasible -> DualInfeasible.
    {
        OsiClpSolverInterface model;
        buildUnboundedBlock(model);
        pf_EngineSolveResult out;
        check(static_cast<bool>(cbc->solveMip(model, out)), "cbc solves the unbounded block");
        std::printf("  unbounded block: cbc status=%s\n", pf_EngineStatusName(out.status));
        check(out.status == pf_EngineStatus::DualInfeasible,
              "an unbounded MIP block is DualInfeasible, never PrimalInfeasible");
    }
}

//---------------------------------------------------------------------
// THE REQUEST'S TIME LIMIT IS HONOURED, PER ENGINE.
//
// pf_SolverEngineBackend::timeLimitSeconds is the request the price leaf
// makes; each wrapper sets its own engine's limit from it and reports the stop
// in out.timeLimit. Measured on the leaf's own container (OsiSym), as the leaf
// solves: a 4 x 30 market split in minimum-deviation form (coefficients from a
// seeded LCG, integer deviations) for the three MIP engines -- x = 0 is always
// feasible, the LP bound is 0, proving the optimum takes branch and bound far
// longer than 1 s -- and a dense 600 x 1200 equality LP for clp. Each solve,
// asked for 1 s, must stop near 1 s with timeLimit set, a status that is not
// Optimal (so never proved), and, on a MIP engine, a point to answer.
//---------------------------------------------------------------------
void buildMarketSplit(OsiSolverInterface& model)
{
    const int rows = 4, binaries = 30, columns = binaries + 2 * rows;
    unsigned long long state = 7ULL;
    std::vector<std::vector<double>> a(rows, std::vector<double>(binaries, 0.0));
    std::vector<double> rhs(rows, 0.0);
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
    CoinPackedMatrix matrix(false, 0, 0);
    matrix.setDimensions(0, columns);
    for (int i = 0; i < rows; ++i)
    {
        CoinPackedVector row;
        for (int j = 0; j < binaries; ++j) row.insert(j, a[i][j]);
        row.insert(binaries + 2 * i, 1.0);       // the positive deviation
        row.insert(binaries + 2 * i + 1, -1.0);  // the negative deviation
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

void testTheRequestedTimeLimitIsHonoured()
{
    const char* const engines[4] = {"highs", "cbc", "symphony", "clp"};
    for (int e = 0; e < 4; ++e)
    {
        const std::unique_ptr<pf_SolverEngineBackend> engine = pf_SolverEngineRegistry::create(engines[e]);
        check(engine != NULL, "the registry resolves the engine");
        if (!engine) continue;
        const bool lp = std::string(engines[e]) == "clp";
        OsiSymSolverInterface container;
        container.setSymParam("verbosity", -2);
        if (lp) buildDenseLp(container, 600, 1200);
        else buildMarketSplit(container);
        check(engine->timeLimitSeconds == 0.0, "a fresh engine carries no time limit");
        engine->timeLimitSeconds = 1.0;

        pf_EngineSolveResult out;
        const double started = pf_EngineClockSeconds();
        const bool solved = lp ? static_cast<bool>(engine->solveLp(container, false, out))
                               : static_cast<bool>(engine->solveMip(container, out));
        const double seconds = pf_EngineClockSeconds() - started;
        const double* const point = !out.primal.empty() ? out.primal.data() : container.getColSolution();
        std::printf("  %s, asked for 1 s: %.2f s, termination=%s, time_limit_reached=%d, point=%s\n",
                    engines[e], seconds, pf_EngineStatusName(out.status), out.timeLimit ? 1 : 0,
                    point != NULL ? "yes" : "no");
        check(solved, "the limited solve returns (a stop is not a refusal)");
        check(out.timeLimit, "the stop at the requested limit is reported as timeLimit");
        check(out.status != pf_EngineStatus::Optimal && !pf_EngineSolveIsProven(engine->caps(), out.status),
              "a time-limited solve is never Optimal and never proved");
        check(seconds < 4.0, "the engine stopped near the requested second");
        if (!lp) check(point != NULL, "a MIP engine stopped there holds its incumbent");
    }
}

int main()
{
    testRegistryResolvesTheThreeEngines();
    testRegistryRefusesDipAndUnknownNames();
    testCapsAreTruthful();
    testUnsupportedVerbsRefuseRatherThanSilentlySucceed();
    testNakedAndWrappedAgreeOnOneLp();
    testWarmStartPathAgreesToo();
    testNameDisciplineIsAppliedOnlyWhenAsked();
    testDescribeAllIsDeterministic();
    testStatusNamesAreStable();
    testDualRaysComesFromTheSharedFunction();
    testProofStatusSplitsTheEnginesTheWayCertificationNeeds();
    testFailureDetailGrammar();
    testFailureDetailParserInvertsTheBuilder();
    testFailureDetailProofField();
    testCbcSolvesASymphonyPriceContainer();
    testCbcLimitExitIsNotAProof();
    testAllZeroOptimumIsAProvedPoint();
    testHighsProvesOnlyAtZeroGap();
    testHighsUnboundedMipBlockIsProbed();
    testCbcMapAsksUnboundedFirst();
    testTheRequestedTimeLimitIsHonoured();

    if (g_Failures != 0)
    {
        std::printf("pf_SolverEngineBackend tests FAILED (%d)\n", g_Failures);
        return EXIT_FAILURE;
    }
    std::printf("pf_SolverEngineBackend tests passed\n");
    return EXIT_SUCCESS;
}
