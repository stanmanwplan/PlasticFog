//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// THE REFUSAL INVENTORY -- ENGINES ENTRIES.
//
// OWNERSHIP, and it is the reason this file is separate from
// tests/unit/pf_RefusalInventory_Workbench_Tests.cpp rather than a section of
// it: this file holds ENGINE refusals only, so it is extended without ever
// having to reconcile a Workbench edit inside it. A Workbench refusal belongs
// in the Workbench file.
//
// WHAT THIS FILE IS FOR, IN ONE SENTENCE:
//
//   A SILENT CAPABILITY CLAIM CANNOT APPEAR WITHOUT FAILING A NAMED TEST.
//
// THE INVENTORY THIS FILE OWNS (docs/design/we_campaign_close.md, its inventory):
//
//    E1  solver.guarantee present            RETIRED   lanes pfe-certify and pfe-fallback
//    E2  cuopt in a MIP-requiring position   REFUSAL   NOT conditional
//    E3  clp or cuopt at a price leaf over   REFUSAL   the REVIEWER's, not the codec's --
//        an INTEGRAL compiled block model              see inventoryLpOnlyEngineAtAnIntegralPriceLeaf()
//
// E2 IS DELIBERATELY NOT CONDITIONAL, unlike the cuopt/gpu entries in
// pf_RefusalInventory_Tests. Those two move with the machine;
// this one does not. Installing cuOpt and plugging in a GPU makes a cuopt
// document executable -- it does not give the engine seam a MIP. Keeping the two
// kinds apart is why this entry lives here as a REFUSAL and not there as a
// CONDITIONAL.
//
// The engine highs / cuopt / kind gpu entries are NOT here. They are NOTES
// emitted during graph projection and they are pinned by
// tests/unit/pf_RefusalInventory_Tests.cpp (inventoryEnginesAndKinds).
// Duplicating them here would create a second place to retire them from,
// which is exactly the failure the inventory exists to prevent.
//
// ON KIND. E1 is NOTE-shaped in nature -- a guarantee is a valid thing to ask
// for. Retired, its case is FLIPPED -- it asserts that the guarantee is
// honoured -- never deleted.
//
// The two accompanying cases are not decoration. E1 pins the RATCHET; the
// SEMANTIC rules beside it (a fallback needs an engine, and that engine must
// be legal for the role) are separate rulings that survive its retirement,
// and a file that pinned only the ratchet would lose them the moment it flips.

// THE REFUSAL INVENTORY IS THREE FILES, AND THIS IS ONE OF THEM.
//
//   THIS FILE          E1 (solver.guarantee, RETIRED -- lanes
//                      pfe-certify and pfe-fallback) and E2 (cuopt in a
//                      MIP-requiring position), plus the semantic
//                      rulings that survive E1's retirement and the two
//                      ray-capability refusals.
//   tests/unit/pf_RefusalInventory_Tests.cpp
//                      the twelve capability-expansion entries, including the
//                      cuopt/gpu CONDITIONALS 7 and 8.
//   tests/unit/pf_RefusalInventory_Workbench_Tests.cpp
//                      the six WORKBENCH entries, all retired.
//
// WHY E2 NEVER RETIRES ON HARDWARE. Entries 7 and 8 are AVAILABILITY refusals
// and they move: a real libcuopt-cu13 on a real GPU makes a cuopt document
// executable, and both gated lanes run green (measured). E2 does not move and
// must not: installing hardware does not give the engine seam a MIP. The control
// below that refuses cuopt at a resourceMaster with a WORKING library is the
// assertion that keeps the two kinds apart.
//
// The two ray-capability codes -- solver.guarantee_ray_capability_required
// and solver.guarantee_fallback_ray_incapable -- are CAPABILITY refusals that
// are also document errors, so they are not ratchet entries and are not
// scheduled to retire. Retiring either would mean a new ray-capable ENGINE,
// which widens what may be bound; it does not retire the rule.
//
// The reconciled table across all three files is
// docs/design/we_campaign_close.md section 2.

#include "pf_Json.h"
#include "pf_ProblemInput.h"

// E3 needs the REVIEWER, and the reviewer needs the Zimpl compiler: this file is
// compiled twice. pf_RefusalInventory_Engines_Tests links the codec and nothing
// else; pf_RefusalInventory_Engines_Reviewer_Tests
// compiles this same file with PF_INVENTORY_REVIEWER, links pf_DeepCheck.cpp
// beside it and runs every entry PLUS E3. So E3 lives in the inventory that
// owns engine refusals rather than in a second place to retire it from, and
// the codec-only binary's cases are the same in both builds.
#ifdef PF_INVENTORY_REVIEWER
#include "pf_DeepCheck.h"
#include "pf_StagingPlan.h"

#include <cstdio>
#include <map>
#endif

#include <cstdlib>
#include <iostream>
#include <sstream>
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

void checkEqual(const std::string& actual, const std::string& expected, const std::string& what)
{
    g_Checks++;
    if (actual != expected)
    {
        g_Failures++;
        std::cout << "FAIL  " << what << "\n";
        std::cout << "        expected: " << expected << "\n";
        std::cout << "        actual  : " << actual << "\n";
    }
    else
    {
        std::cout << "ok    " << what << "\n";
    }
}

pf_ProblemModelSpec makeModel(const std::string& id, const std::string& text)
{
    pf_ProblemModelSpec model;
    model.id = id;
    model.language = "zimpl";
    model.source.kind = pf_SourceKind::Inline;
    model.source.inlineText = text;
    model.source.resolvedContent = text;
    return model;
}

pf_ProblemServiceBindingSpec makeService(
    pf_ServiceRole role,
    const std::string& modelRef,
    std::uint64_t explicitServiceId)
{
    pf_ProblemServiceBindingSpec service;
    service.role = role;
    service.modelRef = modelRef;
    service.solver.engine = pf_ProblemInput::defaultSolverEngineFor(role);
    service.placement.mode = pf_PlacementSpec::Mode::Explicit;
    service.placement.explicitServiceIds.push_back(explicitServiceId);
    return service;
}

// A flat price tree, valid in every respect: the base each case perturbs by
// exactly one fact.
pf_ProblemDefinition makeFlatPrice()
{
    pf_ProblemDefinition problem;
    problem.problemId = "refusal_inventory_engines";
    problem.version = "1.0.0";
    problem.rootNodeId = "fleet";
    problem.models.emplace("rmp_master", makeModel("rmp_master", "# rmp\n"));
    problem.models.emplace("subproblem_model", makeModel("subproblem_model", "# sub\n"));

    pf_ProblemNodeSpec fleet;
    fleet.id = "fleet";
    fleet.role = pf_ProblemNodeRole::Master;
    fleet.level = 0U;
    fleet.services.emplace(
        pf_ServiceRole::PriceMaster,
        makeService(pf_ServiceRole::PriceMaster, "rmp_master", 1038U));
    problem.nodes.emplace(fleet.id, fleet);

    pf_ProblemNodeSpec vehicle;
    vehicle.id = "vehicle_1";
    vehicle.role = pf_ProblemNodeRole::Subproblem;
    vehicle.level = 1U;
    vehicle.services.emplace(
        pf_ServiceRole::PriceSubproblem,
        makeService(pf_ServiceRole::PriceSubproblem, "subproblem_model", 10038U));
    problem.nodes.emplace(vehicle.id, vehicle);

    pf_ProblemBoundarySpec boundary;
    boundary.id = "fleet_to_vehicle_1";
    boundary.parentNodeId = "fleet";
    boundary.childNodeId = "vehicle_1";
    boundary.paradigm = pf_DecompositionParadigm::PriceDirected;
    boundary.binding = pf_DecompositionBinding::DantzigWolfe;
    problem.boundaries.emplace(boundary.id, boundary);
    return problem;
}

pf_ProblemServiceBindingSpec& leafBinding(pf_ProblemDefinition& problem)
{
    return problem.nodes.at("vehicle_1").services.at(pf_ServiceRole::PriceSubproblem);
}

// A flat RESOURCE tree, for entry E2, because that
// entry is about a MIP-REQUIRING POSITION and the price shape above has none.
//
// The resourceMaster is the only role in this build that performs an integral
// solve (pf_BendersMaster::solveMaster()'s integral branch), so it is where a
// cuopt binding meets caps().mip == false. A case built on the price shape
// could not reach the question at all.
pf_ProblemDefinition makeFlatResource()
{
    pf_ProblemDefinition problem;
    problem.problemId = "refusal_inventory_engines_resource";
    problem.version = "1.0.0";
    problem.rootNodeId = "cell";
    problem.models.emplace("cell_master", makeModel("cell_master", "# cell\n"));
    problem.models.emplace("robot_model", makeModel("robot_model", "# robot\n"));

    pf_ProblemNodeSpec cell;
    cell.id = "cell";
    cell.role = pf_ProblemNodeRole::Master;
    cell.level = 0U;
    cell.services.emplace(
        pf_ServiceRole::ResourceMaster,
        makeService(pf_ServiceRole::ResourceMaster, "cell_master", 1038U));
    problem.nodes.emplace(cell.id, cell);

    pf_ProblemNodeSpec robot;
    robot.id = "robot";
    robot.role = pf_ProblemNodeRole::Subproblem;
    robot.level = 1U;
    robot.services.emplace(
        pf_ServiceRole::ResourceSubproblem,
        makeService(pf_ServiceRole::ResourceSubproblem, "robot_model", 10038U));
    problem.nodes.emplace(robot.id, robot);

    pf_ProblemBoundarySpec boundary;
    boundary.id = "cell_to_robot";
    boundary.parentNodeId = "cell";
    boundary.childNodeId = "robot";
    boundary.paradigm = pf_DecompositionParadigm::ResourceDirected;
    boundary.binding = pf_DecompositionBinding::Benders;
    boundary.couplingMode = pf_CouplingDiscoveryMode::SideDeclaration;

    pf_CouplingDeclaration slot;
    slot.couplingKey = "slot_1";
    slot.kind = pf_CouplingKind::Variable;
    slot.parentSymbol = "y1";
    slot.childSymbol = "g1";
    slot.ownerNodeId = "cell";
    slot.valueType = "binary";
    boundary.couplingDeclarations.push_back(slot);

    pf_CouplingDeclaration epigraph;
    epigraph.couplingKey = "epigraph";
    epigraph.kind = pf_CouplingKind::Variable;
    epigraph.parentSymbol = "pf_theta";
    epigraph.childSymbol = "pf_theta";
    epigraph.ownerNodeId = "cell";
    boundary.couplingDeclarations.push_back(epigraph);

    problem.boundaries.emplace(boundary.id, boundary);
    return problem;
}

pf_ProblemInput_Report validate(const pf_ProblemDefinition& problem)
{
    const pf_JsonValue document = pf_ProblemInput::toJson(problem);
    pf_ProblemDefinition parsed;
    pf_ProblemInput_Report report;
    pf_ProblemInput_Options options;
    options.resolveExternalResources = false;
    const pf_Status status = pf_ProblemInput::parseProblemValue(document, parsed, report, options);
    // the parser's verdict is its status: a refusal fails and an acceptance succeeds, and the diagnostics agree with it
    check(static_cast<bool>(status) == report.ok(),
          "the parser's status agrees with its diagnostics (" + std::string(status ? "accepted" : "refused") + ")");
    return report;
}

/**
 * Canonical bytes are stable across a round trip.
 *
 * Canonical-document against canonical-document, NOT hand-built struct against
 * parsed struct: the codec computes and emits an inline source's sha256 when
 * it resolves it, so a struct assembled in memory without one is legitimately
 * not yet in canonical form. The claim is that once a document IS canonical,
 * canonicalizing it again changes not one byte.
 */
void checkCanonicalStable(const pf_ProblemDefinition& problem, const std::string& what)
{
    pf_ProblemInput_Options options;
    options.resolveExternalResources = false;

    pf_ProblemDefinition first;
    pf_ProblemInput_Report firstReport;
    const pf_Status firstStatus = pf_ProblemInput::parseProblemValue(
        pf_ProblemInput::toJson(problem), first, firstReport, options);
    check(static_cast<bool>(firstStatus), what + ": the document parses before its canonical round trip");

    pf_ProblemDefinition second;
    pf_ProblemInput_Report secondReport;
    const pf_Status secondStatus = pf_ProblemInput::parseProblemValue(
        first.canonicalDocument, second, secondReport, options);
    check(static_cast<bool>(secondStatus), what + ": its canonical form parses again");

    checkEqual(second.canonicalDocument.dump(2), first.canonicalDocument.dump(2), what);
}

std::vector<pf_ProblemInput_Diagnostic> errorsOf(const pf_ProblemInput_Report& report)
{
    std::vector<pf_ProblemInput_Diagnostic> errors;
    for (const pf_ProblemInput_Diagnostic& diagnostic : report.diagnostics())
    {
        if (diagnostic.level == pf_ProblemInput_DiagnosticLevel::Error)
        {
            errors.push_back(diagnostic);
        }
    }
    return errors;
}

bool hasError(
    const pf_ProblemInput_Report& report,
    const std::string& code,
    const std::string& pointer)
{
    for (const pf_ProblemInput_Diagnostic& diagnostic : report.diagnostics())
    {
        if (diagnostic.level == pf_ProblemInput_DiagnosticLevel::Error &&
            diagnostic.code == code && diagnostic.pointer == pointer)
        {
            return true;
        }
    }
    return false;
}

// A code-only variant, for the RETIREMENT assertions:
// "this code is gone" is a statement about the code wherever it might appear,
// and pinning it to one pointer would let the retired refusal survive at a
// different pointer and still read as retired.
bool hasErrorCode(const pf_ProblemInput_Report& report, const std::string& code)
{
    for (const pf_ProblemInput_Diagnostic& diagnostic : report.diagnostics())
    {
        if (diagnostic.level == pf_ProblemInput_DiagnosticLevel::Error &&
            diagnostic.code == code)
        {
            return true;
        }
    }
    return false;
}

//--------------------------------------------------------------------------
// The control: without it, every case below could be passing on an unrelated
// defect in the shared builder.
//--------------------------------------------------------------------------

void controlBaseIsValid()
{
    std::cout << "\n-- control: base definition is valid --\n";
    const pf_ProblemInput_Report report = validate(makeFlatPrice());
    const std::vector<pf_ProblemInput_Diagnostic> errors = errorsOf(report);
    check(errors.empty(), "base definition: no errors");
    if (!errors.empty()) std::cout << "        report:\n" << report.toText();
}

//--------------------------------------------------------------------------
// E1 -- solver.guarantee present. RETIRED.
//--------------------------------------------------------------------------

void inventorySolverGuarantee()
{
    std::cout << "\n-- E1  solver.guarantee --\n";
    pf_ProblemDefinition problem = makeFlatPrice();
    pf_SolverGuarantee& guarantee = leafBinding(problem).solver.guarantee;
    guarantee.present = true;
    // Every field left at its documented default, so the ONLY thing this
    // document asks for that the runtime cannot do is the guarantee itself.
    // A 'best_effort' or a fallback here would add a second fact.

    //----------------------------------------------------------------------
    // RETIRED, AND PROVED RETIRED: the case is FLIPPED, never deleted.
    //
    // THE ASSERTION IS STRICTLY SHARPER than a bare "no errors", which would
    // also be satisfied by a build that had lost the guarantee on the way
    // through: the round-trip and byte-stability checks below stay, and the
    // ABSENCE OF THE RETIRED CODE (solver.guarantee_not_executed) is asserted
    // BY NAME -- an unrelated refusal appearing here must not be able to
    // masquerade as the retired one having been removed.
    //----------------------------------------------------------------------
    const pf_ProblemInput_Report report = validate(problem);
    const std::vector<pf_ProblemInput_Diagnostic> errors = errorsOf(report);
    check(errors.empty(), "E1 guarantee RETIRED: a guarantee at its defaults is ACCEPTED");
    if (!errors.empty())
    {
        std::cout << "        report:\n" << report.toText();
    }
    check(
        !hasErrorCode(report, "solver.guarantee_not_executed"),
        "E1 guarantee RETIRED: solver.guarantee_not_executed is gone BY NAME");

    // The block survives the round trip whole: a refusal is not a reason to
    // lose what the author wrote, and the runtime reads it.
    const pf_JsonValue document = pf_ProblemInput::toJson(problem);
    pf_ProblemDefinition parsed;
    pf_ProblemInput_Report parseReport;
    pf_ProblemInput_Options options;
    options.resolveExternalResources = false;
    pf_ProblemInput::parseProblemValue(document, parsed, parseReport, options);
    const pf_SolverGuarantee& roundTripped =
        parsed.nodes.at("vehicle_1").services.at(pf_ServiceRole::PriceSubproblem).solver.guarantee;
    check(roundTripped.present, "E1 guarantee: present survives");
    checkEqual(roundTripped.requirement, "exact_required", "E1 guarantee: requirement survives");
    checkEqual(roundTripped.onUncertifiedAction, "refuse", "E1 guarantee: action survives");
    checkCanonicalStable(problem, "E1 guarantee: canonical bytes are stable across the round trip");

    // The byte-stability half: a solver that never named a guarantee emits no
    // guarantee key, so no existing definition's contentHash moves.
    const pf_JsonValue bare = pf_ProblemInput::toJson(makeFlatPrice());
    const pf_JsonValue* topology = bare.find("topology");
    check(topology != nullptr, "E1 control: topology present");
    if (topology != nullptr)
    {
        const pf_JsonValue* nodes = topology->find("nodes");
        const pf_JsonValue* node = nodes != nullptr ? nodes->find("vehicle_1") : nullptr;
        const pf_JsonValue* services = node != nullptr ? node->find("services") : nullptr;
        const pf_JsonValue* binding =
            services != nullptr ? services->find("priceSubproblem") : nullptr;
        const pf_JsonValue* solver = binding != nullptr ? binding->find("solver") : nullptr;
        check(solver != nullptr, "E1 control: solver present");
        check(solver != nullptr && solver->find("guarantee") == nullptr,
              "E1 control: guarantee absent when not stated");
    }
}

//--------------------------------------------------------------------------
// The two SEMANTIC rules beside E1. These are not ratchet entries: they hold
// with E1 retired, and a file that pinned only the ratchet would lose them
// the moment E1 flipped.
//--------------------------------------------------------------------------

void guaranteeFallbackNeedsAnEngine()
{
    std::cout << "\n-- semantic: fallback requires an engine --\n";
    pf_ProblemDefinition problem = makeFlatPrice();
    pf_SolverGuarantee& guarantee = leafBinding(problem).solver.guarantee;
    guarantee.present = true;
    guarantee.onUncertifiedAction = "fallback";
    guarantee.hasFallbackEngine = false;

    const pf_ProblemInput_Report report = validate(problem);
    check(
        hasError(
            report,
            "solver.guarantee_fallback_engine_required",
            "/topology/nodes/vehicle_1/services/priceSubproblem/solver/guarantee/onUncertified"),
        "fallback with no engine is refused by name");
    // The ratchet refusal does not fire alongside the semantic one, and the
    // SEMANTIC rule must refuse on its own -- which is the whole reason this
    // case exists separately from E1: a file that pinned only the ratchet
    // would lose the semantic rules the moment its entries flipped. So the
    // assertion is that the ratchet code is ABSENT, the sharper of the two: it
    // proves the refusal above came from the SEMANTIC rule and not from the
    // ratchet incidentally covering it.
    check(
        !hasErrorCode(report, "solver.guarantee_not_executed"),
        "the ratchet refusal is RETIRED and the semantic rule refused on its own");
}

void guaranteeFallbackEngineMustSuitTheRole()
{
    std::cout << "\n-- semantic: fallback engine must be legal for the role --\n";

    // dip drives a Dantzig-Wolfe master and has no meaning on a subproblem, so
    // it is exactly the engine a priceSubproblem cannot fall back onto. The
    // engine/role table is the existing one; this rule reuses it rather than
    // stating a second, drifting copy.
    {
        pf_ProblemDefinition problem = makeFlatPrice();
        pf_SolverGuarantee& guarantee = leafBinding(problem).solver.guarantee;
        guarantee.present = true;
        guarantee.onUncertifiedAction = "fallback";
        guarantee.hasFallbackEngine = true;
        guarantee.fallbackEngine = pf_SolverEngine::Dip;

        const pf_ProblemInput_Report report = validate(problem);
        check(
            hasError(
                report,
                "solver.guarantee_fallback_engine_role_incompatible",
                "/topology/nodes/vehicle_1/services/priceSubproblem/solver/guarantee/"
                "onUncertified/engine"),
            "dip as a priceSubproblem fallback is refused by name");
    }

    // The paired control: cbc IS legal on a priceSubproblem, so the same
    // document with a legal engine is ACCEPTED. Without this the case above
    // would be satisfied by any refusal at all.
    //
    // With the ratchet retired the same document draws NO error -- a sharper
    // control than "exactly one error, the ratchet's": it distinguishes "the
    // role check passed" from "the role check passed and nothing else objected".
    {
        pf_ProblemDefinition problem = makeFlatPrice();
        pf_SolverGuarantee& guarantee = leafBinding(problem).solver.guarantee;
        guarantee.present = true;
        guarantee.onUncertifiedAction = "fallback";
        guarantee.hasFallbackEngine = true;
        guarantee.fallbackEngine = pf_SolverEngine::Cbc;

        const pf_ProblemInput_Report report = validate(problem);
        const std::vector<pf_ProblemInput_Diagnostic> errors = errorsOf(report);
        check(errors.empty(), "cbc fallback: a role-LEGAL fallback is ACCEPTED");
        if (!errors.empty())
        {
            std::cout << "        report:\n" << report.toText();
        }
    }
}

//--------------------------------------------------------------------------
// E2 -- THE cuOpt SEAM-MIP REFUSAL.
//
// THE SECOND ENTRY THIS FILE OWNS.
//
// WHAT IT PINS: a cuopt binding in a MIP-REQUIRING POSITION is refused, and it
// is refused BECAUSE the engine seam's MIP solve is refused for cuopt --
// caps().mip is false: a seam solve hands its caller the engine's status, and
// cuOpt's claim of optimality for an integer model is not taken. cuOpt's
// integer answer is taken at a coordinator's root alone
// (pf.oracle.engine_gpu_mip), where the product judges its point, and that is
// not a position a document binds. The resourceMaster is the only role that
// performs an integral solve (pf_BendersMaster::solveMaster()'s integral
// branch), so it is the position where the question actually arises.
//
// WHY IT IS A SEPARATE ENTRY FROM 7 AND 8 IN pf_RefusalInventory_Tests, which
// are CONDITIONAL: this one is NOT conditional and must never become so. It is
// a CAPABILITY refusal, not an availability one. Installing cuOpt and plugging
// in a GPU makes entries 7 and 8 flip to acceptance; it does not and must not
// make this one flip, because the seam still has no MIP. Wiring the probe
// to this refusal would widen a capability claim on the
// strength of hardware, which is the exact confusion the two-question split --
// "can this build run it at all" versus "can it run it HERE" -- exists to
// prevent.
//
// NO DOCUMENT OPTION BINDS cuOpt'S INTEGER SOLVE TO A ROLE. There is no flag,
// no parse path and no branch for one, and this entry is what will have to be
// flipped -- never deleted -- if one is ever built.
//
// The refusal travels through the STANDING solver.engine_role_incompatible
// code. No new code string: the role table is where mip=false is expressed,
// and deriving the refusal from the capability rather than restating it beside
// it is the shape engine_seam.md s8.5 argues for.
void inventoryCuOptMipBeta()
{
    std::cout << "\n-- E2. cuopt in a MIP-requiring position --\n";

    // THE REFUSAL, at a resourceMaster.
    {
        pf_ProblemDefinition problem = makeFlatResource();
        problem.nodes.at("cell").services.at(pf_ServiceRole::ResourceMaster)
            .solver.engine = pf_SolverEngine::CuOpt;

        const pf_ProblemInput_Report report = validate(problem);
        check(hasError(report,
                       "solver.engine_role_incompatible",
                       "/topology/nodes/cell/services/resourceMaster/solver/engine"),
              "cuopt at a resourceMaster is REFUSED (caps().mip is false)");
    }

    // IT IS THE MIP, NOT THE ENGINE. The paired control: the SAME shape with
    // cbc -- which does have a MIP -- is accepted at that master. Without this
    // the case above would be satisfied by a table that refused cuopt
    // everywhere, or by a resourceMaster that refused every engine.
    {
        pf_ProblemDefinition problem = makeFlatResource();
        problem.nodes.at("cell").services.at(pf_ServiceRole::ResourceMaster)
            .solver.engine = pf_SolverEngine::Cbc;

        const pf_ProblemInput_Report report = validate(problem);
        check(!hasError(report,
                        "solver.engine_role_incompatible",
                        "/topology/nodes/cell/services/resourceMaster/solver/engine"),
              "control: cbc at the SAME resourceMaster is accepted -- it is the MIP, "
              "not the role");
    }

    // AND IT IS THE POSITION, NOT THE ENGINE. The second control: cuopt at a
    // resourceSUBproblem, which solves an LP, is legal. A table that refused
    // cuopt outright would fail here.
    {
        pf_ProblemDefinition problem = makeFlatResource();
        problem.nodes.at("robot").services.at(pf_ServiceRole::ResourceSubproblem)
            .solver.engine = pf_SolverEngine::CuOpt;

        const pf_ProblemInput_Report report = validate(problem);
        check(!hasError(report,
                        "solver.engine_role_incompatible",
                        "/topology/nodes/robot/services/resourceSubproblem/solver/engine"),
              "control: cuopt at a resourceSUBproblem is legal -- that position solves an LP");
    }

    // THE REFUSAL DOES NOT MOVE WITH THE HARDWARE. Taken again with the probe
    // FORCED unavailable and then with the stub loaded: both must refuse. This
    // is what makes "capability, not availability" a tested claim rather than a
    // comment, and it is DELTAS (4)'s ordering seen from the other side.
    {
        ::setenv("PF_CUOPT_FORCE_UNAVAILABLE", "1", 1);
        pf_ProblemDefinition problem = makeFlatResource();
        problem.nodes.at("cell").services.at(pf_ServiceRole::ResourceMaster)
            .solver.engine = pf_SolverEngine::CuOpt;
        check(hasError(validate(problem),
                       "solver.engine_role_incompatible",
                       "/topology/nodes/cell/services/resourceMaster/solver/engine"),
              "cuopt at a resourceMaster: refused with the probe FORCED unavailable");
        ::unsetenv("PF_CUOPT_FORCE_UNAVAILABLE");
    }

#ifdef PF_CUOPT_STUB_PATH
    {
        ::setenv("PF_CUOPT_LIB", PF_CUOPT_STUB_PATH, 1);
        pf_ProblemDefinition problem = makeFlatResource();
        problem.nodes.at("cell").services.at(pf_ServiceRole::ResourceMaster)
            .solver.engine = pf_SolverEngine::CuOpt;
        check(hasError(validate(problem),
                       "solver.engine_role_incompatible",
                       "/topology/nodes/cell/services/resourceMaster/solver/engine"),
              "cuopt at a resourceMaster: STILL refused with a WORKING library -- "
              "this refusal is a capability, not an availability");
        ::unsetenv("PF_CUOPT_LIB");
    }
#else
    std::cout << "     (the working-library half SKIPPED: configure with"
                 " -DPF_BUILD_TEST_TOOLS=ON to pin it)\n";
#endif
}

#ifdef PF_INVENTORY_REVIEWER
//--------------------------------------------------------------------------
// E3 -- AN LP-ONLY ENGINE AT A PRICE LEAF OVER AN INTEGRAL BLOCK MODEL.
// A REFUSAL, and it is the REVIEWER's.
//
// clp has no MIP solve: pf_Engine_Clp::caps().mip is false ("an integral
// master is handed to cbc instead"), so a clp binding at a priceSubproblem
// whose block model is integral fails EVERY pricing request with "Engine 'clp'
// does not solve a MIP." -- and the campaign does not hang on that, it
// SUBSTITUTES: bhs d2-dw-leaf-clp reads SOLVE-MATCH 4.0 by
// dip_cbc_fallback with pricing mixed. A wrong configuration answered by
// degradation. The Capability Statement says a definition outside the
// verified set "does not produce a wrong answer -- it is refused", and this
// entry is where that sentence is made true for this binding.
//
// WHY --deep AND NOT THE CODEC. Whether the block model is integral is a fact
// about the COMPILED model; the document says `clp` and cannot say whether
// the template it names declares a binary column. Z44 already reads the
// compiled model for the resource side (zimpl.integer_recourse_column); this
// rule stands beside it for the price side.
//
// THE CONTROLS ARE THE ENTRY. The refusal alone would be satisfied by a rule
// that refused clp at every price leaf, or refused every engine over an
// integral block. So: the same integral model under symphony (a MIP engine)
// is ACCEPTED; the same clp binding over the RELAXED model is ACCEPTED; and
// the rule is the capability's, not clp's: cuopt, whose caps().mip is false
// too, is REFUSED over the integral model -- its binding carrying the
// terminal-only certification policy, so the document is sound in every
// other respect and the refusal is this rule's -- and ACCEPTED over the
// relaxed one.
//--------------------------------------------------------------------------

/// The root price master, in the bhs templates' shape: two binary interface
/// columns and ONE block row per child, generated over the per-child id set so
/// the block generator can route it. The leaf's compiled model -- its master's
/// stub prefaced to its template -- therefore carries the two binary columns.
const char* const kE3Master =
    "set subprob_ids := {read \"subprobs.data\" as \"<1s>\"};\n"
    "set choices := { <\"10038\",\"a\">, <\"10038\",\"b\"> };\n"
    "var PICK[choices] %s;\n"
    "minimize cost: sum <s,c> in choices with <s> in subprob_ids do (PICK[s,c]);\n"
    "#@begin_constraints\n"
    "subto rmp_001: sum <s,c> in choices: PICK[s,c] <= 1;\n"
    "#@end_constraints\n"
    "include \"Sub_01.zpl\";\n";

const char* const kE3Template =
    "subto sub000_001: forall <s> in subprob_ids with card({<s,c> in choices}) > 0 do\n"
    "  sum <s,c> in choices: PICK[s,c] == 1;\n";

pf_ProblemInput_Report reviewE3(pf_SolverEngine engine, bool integral,
                                bool advisories = false,
                                bool terminalOnlyPolicy = false)
{
    pf_ProblemDefinition problem = makeFlatPrice();
    leafBinding(problem).solver.engine = engine;
    if (terminalOnlyPolicy)
    {
        // Pf_e006_debt_cuopt's policy: a certifier that proves settles the
        // claims of an engine that reports no proof status.
        pf_SolverGuarantee& guarantee = leafBinding(problem).solver.guarantee;
        guarantee.present                = true;
        guarantee.requirement            = "exact_required";
        guarantee.certification.present  = true;
        guarantee.certification.mode     = "terminal_only";
        guarantee.certification.seed     = 20260816U;
    }

    char master[512];
    std::snprintf(master, sizeof master, kE3Master,
                  integral ? "binary" : "real >= 0 <= 1");

    pf_StagingPlan::pf_StagingInput input;

    pf_StagingPlan::NodeView root;
    root.role        = pf_StagingPlan::NodeRole::RootMaster;
    root.serviceId   = 1038ULL;
    root.moduleId    = 900ULL;
    root.entryName   = "Pf.zpl";
    root.sourceBytes = master;
    root.level       = 0U;
    input.nodes.push_back(root);

    pf_StagingPlan::NodeView leaf;
    leaf.role         = pf_StagingPlan::NodeRole::PriceLeaf;
    leaf.serviceId    = 10038ULL;
    leaf.moduleId     = 500ULL;
    leaf.entryName    = "Sub_01.zpl";
    leaf.sourceBytes  = kE3Template;
    leaf.rmpModuleId  = 900ULL;
    leaf.rmpServiceId = 1038ULL;
    leaf.level        = 1U;
    pf_StagingPlan::DataItem ids;
    ids.carriedName  = "subprobs.data";
    ids.bytes        = "10038\n";
    ids.perServiceId = true;
    leaf.masterCarriedData.push_back(ids);
    leaf.leafCarriedData.push_back(ids);
    input.nodes.push_back(leaf);

    input.nodes[0].children.push_back(1U);
    input.masterOrder.push_back(0U);

    const pf_StagingPlan::pf_StagingPlanResult plan = pf_StagingPlan::build(input);

    pf_ProblemInput_Report report;
    pf_DeepCheck::run(plan, std::map<unsigned long long, std::string>(),
                      problem.problemId, problem,
                      !advisories /* default none: an advisory is not a verdict */,
                      std::string(), report);
    return report;
}

void inventoryLpOnlyEngineAtAnIntegralPriceLeaf()
{
    std::cout << "\n-- E3. clp at a price leaf over an INTEGRAL block model (--deep) --\n";

    const std::string pointer =
        "/topology/nodes/vehicle_1/services/priceSubproblem/solver/engine";

    // THE REFUSAL.
    {
        const pf_ProblemInput_Report report = reviewE3(pf_SolverEngine::Clp, true);
        check(hasError(report, "solver.engine_mip_capability_required", pointer),
              "E3: clp at a priceSubproblem over an integral block model is REFUSED "
              "at --deep with solver.engine_mip_capability_required");
        check(errorsOf(report).size() == 1U,
              "E3: and that is the ONLY error -- the document is otherwise sound");
        if (errorsOf(report).size() != 1U) std::cout << "        report:\n" << report.toText();
        for (const pf_ProblemInput_Diagnostic& diagnostic : report.diagnostics())
        {
            if (diagnostic.code != "solver.engine_mip_capability_required") continue;
            check(diagnostic.message.find("'clp'") != std::string::npos &&
                  diagnostic.message.find("vehicle_1") != std::string::npos &&
                  diagnostic.message.find("2 integer column") != std::string::npos,
                  "E3: the message names the engine, the block and the integer-column count");
            check(diagnostic.message.find("SYMPHONY") == std::string::npos &&
                  diagnostic.message.find("symphony") == std::string::npos,
                  "E3: the message names the engine that is bound, never SYMPHONY");
        }
    }

    // IT IS THE ENGINE: the same integral block under a MIP engine is accepted.
    {
        const pf_ProblemInput_Report report = reviewE3(pf_SolverEngine::Symphony, true);
        check(errorsOf(report).empty(),
              "E3 control: symphony over the SAME integral block model is ACCEPTED");
        if (!errorsOf(report).empty()) std::cout << "        report:\n" << report.toText();
    }

    // IT IS THE MODEL: the same clp binding over the relaxed block is accepted.
    {
        const pf_ProblemInput_Report report = reviewE3(pf_SolverEngine::Clp, false);
        check(errorsOf(report).empty(),
              "E3 control: clp over the RELAXED block model is ACCEPTED");
        if (!errorsOf(report).empty()) std::cout << "        report:\n" << report.toText();
    }

    // THE SCOPE IS THE CAPABILITY: cuopt's caps().mip is false too, so cuopt
    // over the same integral block is REFUSED by this rule. Its binding
    // carries the terminal-only certification policy, so the document is
    // sound in every other respect and the one error is this rule's.
    {
        const pf_ProblemInput_Report report =
            reviewE3(pf_SolverEngine::CuOpt, true, false, true);
        check(hasError(report, "solver.engine_mip_capability_required", pointer),
              "E3 scope: cuopt over the integral block model IS refused by this rule, "
              "at its engine pointer");
        check(errorsOf(report).size() == 1U,
              "E3 scope: and that is the ONLY error -- the policy-carrying document is "
              "otherwise sound");
        if (errorsOf(report).size() != 1U) std::cout << "        report:\n" << report.toText();
        for (const pf_ProblemInput_Diagnostic& diagnostic : report.diagnostics())
        {
            if (diagnostic.code != "solver.engine_mip_capability_required") continue;
            check(diagnostic.message.find("'cuopt'") != std::string::npos &&
                  diagnostic.message.find("vehicle_1") != std::string::npos,
                  "E3 scope: the message names cuopt and the block");
        }
    }

    // AND IT IS THE MODEL FOR cuopt TOO: the same policy-carrying cuopt binding
    // over the relaxed block is accepted.
    {
        const pf_ProblemInput_Report report =
            reviewE3(pf_SolverEngine::CuOpt, false, false, true);
        check(errorsOf(report).empty(),
              "E3 scope control: cuopt over the RELAXED block model is ACCEPTED");
        if (!errorsOf(report).empty()) std::cout << "        report:\n" << report.toText();
    }

    // THE ADVISORY DOES NOT NAME A REFUSED BINDING. With the
    // coverage advisory ON, the refused clp binding carries the refusal and no
    // coverage.unproven_shape item; the same clp binding over the relaxed
    // model -- accepted, and clp@priceSubproblem@1 still unproven -- does
    // carry it, so the skip is the refusal's doing and not the table's.
    {
        std::size_t advisoriesAt = 0U;
        const pf_ProblemInput_Report refused = reviewE3(pf_SolverEngine::Clp, true, true);
        for (const pf_ProblemInput_Diagnostic& diagnostic : refused.diagnostics())
        {
            if (diagnostic.code == "coverage.unproven_shape" && diagnostic.pointer == pointer)
                ++advisoriesAt;
        }
        check(hasError(refused, "solver.engine_mip_capability_required", pointer) &&
              advisoriesAt == 0U,
              "E3 advisory: the refused clp binding carries the refusal and NO "
              "coverage.unproven_shape item");
        if (advisoriesAt != 0U) std::cout << "        report:\n" << refused.toText();

        std::size_t controlAt = 0U;
        const pf_ProblemInput_Report accepted = reviewE3(pf_SolverEngine::Clp, false, true);
        for (const pf_ProblemInput_Diagnostic& diagnostic : accepted.diagnostics())
        {
            if (diagnostic.code == "coverage.unproven_shape" && diagnostic.pointer == pointer)
                ++controlAt;
        }
        check(errorsOf(accepted).empty() && controlAt == 1U,
              "E3 advisory control: the ACCEPTED clp binding over the relaxed model still "
              "carries its one coverage.unproven_shape item");
        if (controlAt != 1U) std::cout << "        report:\n" << accepted.toText();
    }
}
#endif // PF_INVENTORY_REVIEWER

} // namespace

//--------------------------------------------------------------------------
// THE THREE SEMANTIC RULES, ASSERTED ON THE ACCEPT SIDE.
//
// docs/design/workbench_contract.md s3.3 lists these as DOCUMENT ERRORS rather
// than withheld capabilities, which survive the guarantee's retirement. Two of
// the three have cases above; this adds the third and asserts all of them
// with the ratchet GONE, where each rule has to refuse ON ITS OWN. With the
// ratchet present every one of these documents would draw
// solver.guarantee_not_executed as well, and "it is refused" would be
// evidence about the ratchet and not about the rule.
//--------------------------------------------------------------------------

void guaranteeSemanticsSurviveTheRetirement()
{
    std::cout << "\n-- semantics survive the retirement --\n";

    // RULE 1 -- the requirement VOCABULARY.
    {
        pf_ProblemDefinition problem = makeFlatPrice();
        pf_SolverGuarantee& guarantee = leafBinding(problem).solver.guarantee;
        guarantee.present = true;
        guarantee.requirement = "mostly_exact";

        const pf_ProblemInput_Report report = validate(problem);
        check(!errorsOf(report).empty(),
              "rule 1: a requirement outside {exact_required, best_effort} is STILL refused");
        check(!hasErrorCode(report, "solver.guarantee_not_executed"),
              "rule 1: and it is refused by the SEMANTIC rule, not by the retired ratchet");
    }

    // RULE 1 control -- both legal spellings are accepted, so the rule above is
    // refusing the vocabulary rather than the block.
    {
        pf_ProblemDefinition problem = makeFlatPrice();
        pf_SolverGuarantee& guarantee = leafBinding(problem).solver.guarantee;
        guarantee.present = true;
        guarantee.requirement = "best_effort";
        check(errorsOf(validate(problem)).empty(),
              "rule 1 control: best_effort is ACCEPTED");
    }

    // RULE 2 -- the onUncertified ACTION vocabulary.
    {
        pf_ProblemDefinition problem = makeFlatPrice();
        pf_SolverGuarantee& guarantee = leafBinding(problem).solver.guarantee;
        guarantee.present = true;
        guarantee.onUncertifiedAction = "escalate";

        const pf_ProblemInput_Report report = validate(problem);
        check(!errorsOf(report).empty(),
              "rule 2: an action outside {fallback, refuse} is STILL refused");
        check(!hasErrorCode(report, "solver.guarantee_not_executed"),
              "rule 2: and it is refused by the SEMANTIC rule, not by the retired ratchet");
    }

    // RULE 3 -- fallback ENGINE ROLE LEGALITY, through the existing table.
    // The dip case above proves the refusal; this proves it stands alone.
    {
        pf_ProblemDefinition problem = makeFlatPrice();
        pf_SolverGuarantee& guarantee = leafBinding(problem).solver.guarantee;
        guarantee.present = true;
        guarantee.onUncertifiedAction = "fallback";
        guarantee.hasFallbackEngine = true;
        guarantee.fallbackEngine = pf_SolverEngine::Dip;

        const pf_ProblemInput_Report report = validate(problem);
        check(hasErrorCode(report, "solver.guarantee_fallback_engine_role_incompatible"),
              "rule 3: a role-illegal fallback engine is STILL refused through the role table");
        check(!hasErrorCode(report, "solver.guarantee_not_executed"),
              "rule 3: and it is refused by the SEMANTIC rule, not by the retired ratchet");
    }
}

//--------------------------------------------------------------------------
// THE RAY-CAPABILITY RULE.
//
// A resource child on cuopt cannot produce a feasibility cut (engine_cuopt.md
// s5.1), so such a binding is refused at submit rather than accepted to fail
// at run time.
//
// THE CASE THAT MATTERS MOST IS THE THIRD ONE: ROLE-LEGAL, CAPABILITY-REFUSED.
// cuopt IS legal at a resourceSubproblem, so a guarantee naming cuopt as the
// fallback passes the role table cleanly -- and must be refused anyway, because
// legality and capability are different questions. A check of the role table
// alone would accept it.
//--------------------------------------------------------------------------

void rayCapabilityAtAResourceChild()
{
    std::cout << "\n-- recourse ray capability --\n";

    // (a) A ray-incapable engine with NO guarantee at all.
    {
        pf_ProblemDefinition problem = makeFlatResource();
        problem.nodes.at("robot").services.at(pf_ServiceRole::ResourceSubproblem)
            .solver.engine = pf_SolverEngine::CuOpt;

        const pf_ProblemInput_Report report = validate(problem);
        check(hasErrorCode(report, "solver.guarantee_ray_capability_required"),
              "no guarantee: a ray-incapable engine at a resource child is REFUSED");

        // The message must NAME the capability. A capability refusal that does
        // not say which capability is a bisect, not a diagnostic.
        bool named = false;
        for (const pf_ProblemInput_Diagnostic& diagnostic : report.diagnostics())
        {
            if (diagnostic.code == "solver.guarantee_ray_capability_required" &&
                diagnostic.message.find("dualRays") != std::string::npos)
            {
                named = true;
            }
        }
        check(named, "no guarantee: the refusal NAMES dualRays");
    }

    // (b) THE CONTROL. The SAME document with a ray-capable fallback named is
    // ACCEPTED -- two documents differing in exactly one fact.
    {
        pf_ProblemDefinition problem = makeFlatResource();
        pf_ProblemServiceBindingSpec& binding =
            problem.nodes.at("robot").services.at(pf_ServiceRole::ResourceSubproblem);
        binding.solver.engine = pf_SolverEngine::CuOpt;
        binding.solver.guarantee.present = true;
        binding.solver.guarantee.onUncertifiedAction = "fallback";
        binding.solver.guarantee.hasFallbackEngine = true;
        binding.solver.guarantee.fallbackEngine = pf_SolverEngine::Clp;

        const pf_ProblemInput_Report report = validate(problem);
        check(errorsOf(report).empty(),
              "control: the SAME binding WITH a ray-capable fallback is ACCEPTED");
        if (!errorsOf(report).empty())
        {
            std::cout << "        report:\n" << report.toText();
        }
    }

    // (c) THE DELTAS (4) CASE: ROLE-LEGAL, CAPABILITY-REFUSED.
    {
        pf_ProblemDefinition problem = makeFlatResource();
        pf_ProblemServiceBindingSpec& binding =
            problem.nodes.at("robot").services.at(pf_ServiceRole::ResourceSubproblem);
        binding.solver.engine = pf_SolverEngine::Clp;          // primary IS ray-capable
        binding.solver.guarantee.present = true;
        binding.solver.guarantee.onUncertifiedAction = "fallback";
        binding.solver.guarantee.hasFallbackEngine = true;
        binding.solver.guarantee.fallbackEngine = pf_SolverEngine::CuOpt;

        const pf_ProblemInput_Report report = validate(problem);

        // THE ORDERING HALF, and it is the one that would catch a lazy
        // implementation: cuopt is LEGAL at this role, so the role code must NOT
        // be what refused this document.
        check(!hasErrorCode(report, "solver.guarantee_fallback_engine_role_incompatible"),
              "role-legal: cuopt IS legal at a resourceSubproblem, so the ROLE table did not refuse it");
        check(hasErrorCode(report, "solver.guarantee_fallback_ray_incapable"),
              "capability-refused: and it is refused ANYWAY, on the capability");

        bool named = false;
        for (const pf_ProblemInput_Diagnostic& diagnostic : report.diagnostics())
        {
            if (diagnostic.code == "solver.guarantee_fallback_ray_incapable" &&
                diagnostic.message.find("dualRays") != std::string::npos)
            {
                named = true;
            }
        }
        check(named, "capability-refused: the refusal NAMES dualRays");
    }

    // (d) A PRICE child is untouched. The rule is stated where the certificate
    // is actually produced, and a rule applied more widely than its reason would
    // refuse documents for a capability they never needed.
    {
        pf_ProblemDefinition problem = makeFlatPrice();
        pf_SolverGuarantee& guarantee = leafBinding(problem).solver.guarantee;
        guarantee.present = true;
        guarantee.onUncertifiedAction = "fallback";
        guarantee.hasFallbackEngine = true;
        guarantee.fallbackEngine = pf_SolverEngine::Symphony;   // dualRays FALSE

        const pf_ProblemInput_Report report = validate(problem);
        check(errorsOf(report).empty(),
              "scope: a ray-INCAPABLE fallback at a PRICE child is accepted -- no cut is derived there");
    }
}

//==========================================================================
// ENTRIES S1, S2, S3 AND THE TWO SEMANTIC RULES BESIDE THEM.
//
// WHY THESE CASES BUILD A JSON DOCUMENT INSTEAD OF A pf_ProblemDefinition.
// The two blocks -- solver.speculation and
// solver.guarantee.certification -- are written in the JSON and parsed by
// validateDocument(), so each case goes through the codec's own reading of
// the fields as a document states them. Both blocks have struct members
// (pf_SolverSpeculation and pf_SolverCertification, pf_ProblemInput.h), and
// an accepted block is carried into them, as the S1 case asserts for the
// farm.
//
// THE RATCHET CASES BELOW ARE FLIPPED, never deleted: they assert the farm and
// the policy are HONOURED. The four semantic checks and the acceptance case
// survive both retirements unchanged, which is exactly why they are asserted
// on their own merits here rather than folded into the ratchet cases.
//==========================================================================

pf_ProblemInput_Report validateDocument(const pf_JsonValue& document)
{
    pf_ProblemDefinition parsed;
    pf_ProblemInput_Report report;
    pf_ProblemInput_Options options;
    options.resolveExternalResources = false;
    const pf_Status status = pf_ProblemInput::parseProblemValue(document, parsed, report, options);
    // the parser's verdict is its status: a refusal fails and an acceptance succeeds, and the diagnostics agree with it
    check(static_cast<bool>(status) == report.ok(),
          "the parser's status agrees with its diagnostics (" + std::string(status ? "accepted" : "refused") + ")");
    return report;
}

/** A well-formed speculation block: four columns, a 5% perturbation, seed 7. */
pf_JsonValue makeSpeculation()
{
    pf_JsonValue::Object perturbation;
    perturbation.emplace("epsilon", pf_JsonValue(0.05));
    perturbation.emplace("seed", pf_JsonValue(static_cast<std::uint64_t>(7)));
    pf_JsonValue::Object speculation;
    speculation.emplace("columns", pf_JsonValue(static_cast<std::uint64_t>(4)));
    speculation.emplace("perturbation", pf_JsonValue(std::move(perturbation)));
    return pf_JsonValue(std::move(speculation));
}

/** A certification block naming one mode, with no sampleRate and no seed. */
pf_JsonValue makeCertification(const std::string& mode)
{
    pf_JsonValue::Object policy;
    policy.emplace("mode", pf_JsonValue(mode));
    pf_JsonValue::Object certification;
    certification.emplace("policy", pf_JsonValue(std::move(policy)));
    return pf_JsonValue(std::move(certification));
}

/** Put `speculation` on the solver object at `servicePointer`. */
void injectSpeculation(pf_JsonValue& document, const std::string& servicePointer)
{
    pf_JsonValue* solver = document.findPointer(servicePointer + "/solver");
    check(solver != nullptr && solver->isObject(),
          std::string("fixture: a solver object exists at ") + servicePointer);
    if (!solver || !solver->isObject()) return;
    solver->asObject().emplace("speculation", makeSpeculation());
}

/**
 * Put a guarantee carrying `certification` on the solver object at
 * `servicePointer`. The guarantee itself is ACCEPTED -- entry E1 is retired
 * -- so anything this document is refused for is the certification block's.
 */
void injectCertification(
    pf_JsonValue& document,
    const std::string& servicePointer,
    pf_JsonValue certification)
{
    pf_JsonValue* guarantee = document.findPointer(servicePointer + "/solver/guarantee");
    check(guarantee != nullptr && guarantee->isObject(),
          std::string("fixture: a guarantee object exists at ") + servicePointer);
    if (!guarantee || !guarantee->isObject()) return;
    guarantee->asObject().emplace("certification", std::move(certification));
}

/** A flat price tree whose leaf binding already carries a defaulted guarantee. */
pf_ProblemDefinition makeFlatPriceWithGuarantee()
{
    pf_ProblemDefinition problem = makeFlatPrice();
    leafBinding(problem).solver.guarantee.present = true;
    return problem;
}

const char* const kPriceChild  = "/topology/nodes/vehicle_1/services/priceSubproblem";
const char* const kPriceMaster = "/topology/nodes/fleet/services/priceMaster";

//--------------------------------------------------------------------------
// The riderTimeout fixtures.
//--------------------------------------------------------------------------

const char* const kPriceChildB = "/topology/nodes/vehicle_2/services/priceSubproblem";

// THE TWO RATCHET MESSAGES, quoted here in full rather than matched by
// substring: the whole sentence is the pin.
const char* const kT1Message =
    "The current runtime does not execute a rider-timeout response: it waits one "
    "full subproblem reply deadline (PF_SUBPROB_REPLY_TIMEOUT_SECONDS, default 600 "
    "seconds) and, when no reply arrives, leaves the claim unsettled -- it does not "
    "retry, and it takes no exhaustion response at all. The definition is valid and "
    "refused at submit. The refusal retires in pass FR3, lanes pfe006-rider-fail, "
    "pfe006-rider-recover and pfe006-rider-departed.";

const char* const kT2Message =
    "The current runtime does not execute a rider-timeout response, and mid-run "
    "substitution on the failure-response machinery is not implemented: there is no "
    "way to swap what a run does on exhaustion once that run has started. The "
    "definition is valid and refused at submit. The refusal retires in a FUTURE "
    "campaign; NO PASS IS SCHEDULED to retire it.";

/** A riderTimeout block from three already-typed JSON values. */
pf_JsonValue makeRiderTimeoutRaw(
    pf_JsonValue deadlineSeconds,
    pf_JsonValue retries,
    pf_JsonValue onExhaustion)
{
    pf_JsonValue::Object block;
    block.emplace("deadlineSeconds", std::move(deadlineSeconds));
    block.emplace("retries", std::move(retries));
    block.emplace("onExhaustion", std::move(onExhaustion));
    return pf_JsonValue(std::move(block));
}

/** The WELL-FORMED block: 30 seconds, 2 retries, and the named response. */
pf_JsonValue makeRiderTimeout(const std::string& onExhaustion)
{
    return makeRiderTimeoutRaw(
        pf_JsonValue(30.0),
        pf_JsonValue(static_cast<std::uint64_t>(2)),
        pf_JsonValue(onExhaustion));
}

/**
 * A certification block naming one mode and carrying a riderTimeout. A
 * 'sampled' mode is given its rate, because 'sampled' with no rate is the
 * SEMANTIC certification refusal that never retires and would answer a
 * different question here.
 */
pf_JsonValue makeCertificationWithRider(const std::string& mode, pf_JsonValue riderTimeout)
{
    pf_JsonValue::Object policy;
    policy.emplace("mode", pf_JsonValue(mode));
    if (mode == "sampled") policy.emplace("sampleRate", pf_JsonValue(0.25));
    pf_JsonValue::Object certification;
    certification.emplace("policy", pf_JsonValue(std::move(policy)));
    certification.emplace("riderTimeout", std::move(riderTimeout));
    return pf_JsonValue(std::move(certification));
}

/**
 * A TWO-CHILD price tree, both children carrying a defaulted guarantee.
 *
 * Each child draws its own error, a claim a one-child fixture cannot
 * distinguish from "the document draws one error".
 */
pf_ProblemDefinition makeTwoChildPriceWithGuarantee()
{
    pf_ProblemDefinition problem = makeFlatPrice();

    pf_ProblemNodeSpec second;
    second.id = "vehicle_2";
    second.role = pf_ProblemNodeRole::Subproblem;
    second.level = 1U;
    second.services.emplace(
        pf_ServiceRole::PriceSubproblem,
        makeService(pf_ServiceRole::PriceSubproblem, "subproblem_model", 10039U));
    problem.nodes.emplace(second.id, second);

    pf_ProblemBoundarySpec boundary;
    boundary.id = "fleet_to_vehicle_2";
    boundary.parentNodeId = "fleet";
    boundary.childNodeId = "vehicle_2";
    boundary.paradigm = pf_DecompositionParadigm::PriceDirected;
    boundary.binding = pf_DecompositionBinding::DantzigWolfe;
    problem.boundaries.emplace(boundary.id, boundary);

    problem.nodes.at("vehicle_1").services.at(pf_ServiceRole::PriceSubproblem)
           .solver.guarantee.present = true;
    problem.nodes.at("vehicle_2").services.at(pf_ServiceRole::PriceSubproblem)
           .solver.guarantee.present = true;
    return problem;
}

/** A one-child document whose certification carries the given riderTimeout. */
pf_JsonValue riderDocument(const std::string& mode, pf_JsonValue riderTimeout)
{
    pf_JsonValue document = pf_ProblemInput::toJson(makeFlatPriceWithGuarantee());
    injectCertification(document, kPriceChild,
                        makeCertificationWithRider(mode, std::move(riderTimeout)));
    return document;
}

const std::string kRiderPointer =
    std::string(kPriceChild) + "/solver/guarantee/certification/riderTimeout";

//--------------------------------------------------------------------------
// THE TWO SEMANTIC RULES. NEITHER RETIRES, and both are asserted in BOTH
// DIRECTIONS -- a rule asserted only where it fires is satisfied by a
// predicate hard-wired to true, which is the lesson entries 7 and 8 of
// pf_RefusalInventory_Tests were rebuilt around.
//--------------------------------------------------------------------------

void speculationRoleAndCapability()
{
    std::cout << "\n-- semantic: speculation role and lp capability (never retire) --\n";

    // (a) REFUSING BRANCH, role. A price MASTER receives no reduced-cost
    //     vector, so there is nothing for a farm to perturb there.
    {
        pf_JsonValue document = pf_ProblemInput::toJson(makeFlatPrice());
        injectSpeculation(document, kPriceMaster);
        const pf_ProblemInput_Report report = validateDocument(document);
        check(hasError(report, "solver.speculation_role_incompatible",
                       std::string(kPriceMaster) + "/solver/speculation"),
              "role rule: speculation at a priceMaster is refused by ROLE");
        check(!hasErrorCode(report, "solver.speculation_not_executed"),
              "role rule: the RATCHET did not fire -- legality is decided first");
        check(!hasErrorCode(report, "solver.speculation_lp_capability_required"),
              "role rule: and the CAPABILITY code did not fire either");
    }

    // (b) ACCEPTING BRANCH, role. The same block at a price SUBPROBLEM passes
    //     the role rule; the only thing wrong with it is that this build
    //     cannot execute it.
    {
        pf_JsonValue document = pf_ProblemInput::toJson(makeFlatPrice());
        injectSpeculation(document, kPriceChild);
        const pf_ProblemInput_Report report = validateDocument(document);
        check(!hasErrorCode(report, "solver.speculation_role_incompatible"),
              "role rule, ACCEPTING BRANCH: a priceSubproblem passes the role rule");
    }

    // (c) REFUSING BRANCH, capability. 'custom' names no adapter in this build,
    //     so its capabilities do not include lp. It is ROLE-LEGAL at a price
    //     subproblem and refused anyway -- the ROLE-LEGAL, CAPABILITY-REFUSED
    //     shape the ray-capability rule has for dualRays.
    {
        pf_ProblemDefinition problem = makeFlatPrice();
        leafBinding(problem).solver.engine = pf_SolverEngine::Custom;
        pf_JsonValue document = pf_ProblemInput::toJson(problem);
        injectSpeculation(document, kPriceChild);
        const pf_ProblemInput_Report report = validateDocument(document);
        check(hasError(report, "solver.speculation_lp_capability_required",
                       std::string(kPriceChild) + "/solver/speculation"),
              "capability rule: an engine without lp is refused by CAPABILITY");
        check(!hasErrorCode(report, "solver.speculation_role_incompatible"),
              "capability rule: the ROLE code did NOT fire -- the role is legal");
        check(!hasErrorCode(report, "solver.engine_role_incompatible"),
              "capability rule: nor did the engine/role table -- custom is legal here");
        check(!hasErrorCode(report, "solver.speculation_not_executed"),
              "capability rule: the RATCHET did not fire either");

        bool named = false;
        for (const pf_ProblemInput_Diagnostic& diagnostic : report.diagnostics())
        {
            if (diagnostic.code == "solver.speculation_lp_capability_required" &&
                diagnostic.message.find("lp capability") != std::string::npos)
            {
                named = true;
            }
        }
        check(named, "capability rule: the refusal NAMES the lp capability");
    }

    // (d) ACCEPTING BRANCH, capability. symphony is the price subproblem's own
    //     role default and reports lp, so the capability rule stays silent.
    {
        pf_JsonValue document = pf_ProblemInput::toJson(makeFlatPrice());
        injectSpeculation(document, kPriceChild);
        const pf_ProblemInput_Report report = validateDocument(document);
        check(!hasErrorCode(report, "solver.speculation_lp_capability_required"),
              "capability rule, ACCEPTING BRANCH: symphony reports lp and passes");
    }

    // (e) THE CONTROL. Neither code appears anywhere near a document that
    //     carries no speculation block at all.
    {
        const pf_ProblemInput_Report report = validate(makeFlatPrice());
        check(!hasErrorCode(report, "solver.speculation_role_incompatible") &&
              !hasErrorCode(report, "solver.speculation_lp_capability_required") &&
              !hasErrorCode(report, "solver.speculation_not_executed"),
              "control: a document with no speculation block draws none of the three");
    }
}

//--------------------------------------------------------------------------
// S1 -- solver.speculation on a semantically LEGAL binding. RETIRED, lane
// pfe006-farm: FLIPPED, NOT DELETED.
//
// The identical document is ACCEPTED, and accepted for the right reason: it
// draws NO diagnostic of any kind, the two semantic rules that never retire
// are measured NOT to have fired on the way through, and the block ARRIVES IN
// THE STRUCT with the values the document stated. The last half is what makes
// this an acceptance rather than an absence of a refusal -- a codec that
// silently dropped the block would satisfy "no error" perfectly.
//--------------------------------------------------------------------------

void inventorySpeculationFarm()
{
    std::cout << "\n-- S1  solver.speculation (RETIRED, lane pfe006-farm) --\n";
    pf_JsonValue document = pf_ProblemInput::toJson(makeFlatPrice());
    injectSpeculation(document, kPriceChild);

    const pf_ProblemInput_Report report = validateDocument(document);
    const std::vector<pf_ProblemInput_Diagnostic> errors = errorsOf(report);
    check(errors.empty(), "S1 speculation RETIRED: the document draws NO error");
    if (!errors.empty()) std::cout << "        report:\n" << report.toText();

    check(!hasErrorCode(report, "solver.speculation_not_executed"),
          "S1 speculation RETIRED: solver.speculation_not_executed is never emitted again");
    check(!hasErrorCode(report, "solver.speculation_role_incompatible"),
          "S1 speculation RETIRED: the ROLE rule did not fire on the way through");
    check(!hasErrorCode(report, "solver.speculation_lp_capability_required"),
          "S1 speculation RETIRED: the CAPABILITY rule did not fire on the way through");

    // THE CARRIAGE, which is the half that makes this an acceptance: the
    // block has a struct member beside the machinery that reads it, so the
    // accepted document must arrive with its values.
    pf_ProblemDefinition parsed;
    pf_ProblemInput_Report parseReport;
    pf_ProblemInput_Options options;
    options.resolveExternalResources = false;
    const pf_Status status =
        pf_ProblemInput::parseProblemValue(document, parsed, parseReport, options);
    check(status.ok(), "S1 speculation RETIRED: the document parses without error");

    const pf_SolverSpeculation& farm =
        parsed.nodes.at("vehicle_1")
              .services.at(pf_ServiceRole::PriceSubproblem)
              .solver.speculation;
    check(farm.present, "S1 carriage: the speculation block reached the struct");
    check(farm.columns == 4U, "S1 carriage: columns == 4");
    check(farm.epsilon == 0.05, "S1 carriage: epsilon == 0.05");
    check(farm.seed == 7ULL, "S1 carriage: seed == 7");

    // AND IT SURVIVES CANONICALIZATION. A field with a reader is a field
    // canonical bytes must not lose, so the exported document carries the block
    // and re-importing it produces the identical struct.
    const pf_JsonValue exported = pf_ProblemInput::toJson(parsed);
    const pf_JsonValue* exportedFarm =
        exported.findPointer(std::string(kPriceChild) + "/solver/speculation");
    check(exportedFarm != nullptr && exportedFarm->isObject(),
          "S1 carriage: the canonical document EMITS the speculation block");

    pf_ProblemDefinition reparsed;
    pf_ProblemInput_Report reparseReport;
    pf_ProblemInput::parseProblemValue(exported, reparsed, reparseReport, options);
    checkEqual(pf_ProblemInput::toJson(reparsed).dump(2), exported.dump(2),
               "S1 carriage: the canonical form is a FIXED POINT of export-import-export");

    // THE NO-CARRIAGE HALF: a binding that names no farm materializes nothing
    // in the canonical bytes.
    const pf_JsonValue plain = pf_ProblemInput::toJson(makeFlatPrice());
    check(plain.findPointer(std::string(kPriceChild) + "/solver/speculation") == nullptr,
          "S1 carriage: an ABSENT speculation block is NOT materialized");
}

//--------------------------------------------------------------------------
// S2 and S3 -- the two certification modes, both RETIRED.
//
// ONE CODE, TWO ENTRIES: the run_spec.mode_not_executed precedent, where the
// Workbench entries W3, W4 and W5 are three entries behind one code,
// distinguished by the mode the message names and retired by different lanes.
//--------------------------------------------------------------------------

void inventoryCertificationModes()
{
    std::cout << "\n-- S2/S3  certification modes -- RETIRED --\n";

    // RATCHET ENTRIES S2 AND S3, RETIRED:
    //   S2: mode 'terminal_only', lane pfe006-debt.
    //   S3: mode 'sampled',       lanes pfe006-sampled and pfe006-escalate.
    //
    // Both modes are ACCEPTED and EXECUTED: no error at all, and the ratchet
    // code solver.certification_mode_not_executed never emitted -- plus the
    // carriage the retirements made possible.
    //
    // THE TWO SEMANTIC RULES ARE NOT TOUCHED BY THIS. 'sampled' with no rate and
    // a rate beside a non-sampling mode are semantic document errors that never
    // retire; they are pinned in certificationAlwaysIsAccepted() below.

    // S2 -- terminal_only: ACCEPTED, and CARRIED.
    {
        pf_JsonValue document = pf_ProblemInput::toJson(makeFlatPriceWithGuarantee());
        injectCertification(document, kPriceChild, makeCertification("terminal_only"));
        const pf_ProblemInput_Report report = validateDocument(document);
        check(errorsOf(report).empty(),
              "S2 terminal_only: ACCEPTED -- no errors (was: exactly one)");
        if (!errorsOf(report).empty()) std::cout << "        report:\n" << report.toText();
        check(!hasErrorCode(report, "solver.certification_mode_not_executed"),
              "S2 terminal_only: solver.certification_mode_not_executed is NEVER emitted again");

        pf_ProblemDefinition parsed;
        pf_ProblemInput_Report parsedReport;
        pf_ProblemInput_Options options;
        options.resolveExternalResources = false;
        pf_ProblemInput::parseProblemValue(document, parsed, parsedReport, options);
        const pf_SolverCertification& policy =
            parsed.nodes.at("vehicle_1").services.at(pf_ServiceRole::PriceSubproblem)
                  .solver.guarantee.certification;
        check(policy.present, "S2 terminal_only: the block ARRIVES IN THE STRUCT");
        checkEqual(policy.mode, std::string("terminal_only"), "S2 terminal_only: the mode");
        check(!policy.hasSampleRate, "S2 terminal_only: no sampleRate, and none invented");

        const pf_JsonValue emitted = pf_ProblemInput::toJson(parsed);
        const pf_JsonValue* emittedMode = emitted.findPointer(
            std::string(kPriceChild) + "/solver/guarantee/certification/policy/mode");
        check(emittedMode != nullptr && emittedMode->isString() &&
                  emittedMode->asString() == "terminal_only",
              "S2 terminal_only: the canonical document EMITS the policy");
    }

    // S3 -- sampled: ACCEPTED, and CARRIED. A rate is supplied, because
    // 'sampled' with no rate is the SEMANTIC refusal that never retires and
    // would answer a different question here.
    {
        pf_JsonValue::Object policyIn;
        policyIn.emplace("mode", pf_JsonValue(std::string("sampled")));
        policyIn.emplace("sampleRate", pf_JsonValue(0.25));
        pf_JsonValue::Object certification;
        certification.emplace("policy", pf_JsonValue(std::move(policyIn)));

        pf_JsonValue document = pf_ProblemInput::toJson(makeFlatPriceWithGuarantee());
        injectCertification(document, kPriceChild, pf_JsonValue(std::move(certification)));
        const pf_ProblemInput_Report report = validateDocument(document);
        check(errorsOf(report).empty(),
              "S3 sampled: ACCEPTED -- no errors (was: exactly one)");
        if (!errorsOf(report).empty()) std::cout << "        report:\n" << report.toText();
        check(!hasErrorCode(report, "solver.certification_mode_not_executed"),
              "S3 sampled: solver.certification_mode_not_executed is NEVER emitted again");

        pf_ProblemDefinition parsed;
        pf_ProblemInput_Report parsedReport;
        pf_ProblemInput_Options options;
        options.resolveExternalResources = false;
        pf_ProblemInput::parseProblemValue(document, parsed, parsedReport, options);
        const pf_SolverCertification& policy =
            parsed.nodes.at("vehicle_1").services.at(pf_ServiceRole::PriceSubproblem)
                  .solver.guarantee.certification;
        check(policy.present, "S3 sampled: the block ARRIVES IN THE STRUCT");
        checkEqual(policy.mode, std::string("sampled"), "S3 sampled: the mode");
        check(policy.hasSampleRate && policy.sampleRate == 0.25,
              "S3 sampled: the sampleRate survives as the IDENTICAL double");

        // The canonical form is IDEMPOTENT: export -> import -> export.
        pf_ProblemDefinition reparsed;
        pf_ProblemInput_Report reparsedReport;
        pf_ProblemInput::parseProblemValue(
            parsed.canonicalDocument, reparsed, reparsedReport, options);
        checkEqual(reparsed.canonicalDocument.dump(2), parsed.canonicalDocument.dump(2),
                   "S3 sampled: the canonical document is a FIXED POINT");
    }

    // AND THE NO-CARRIAGE HALF, still true: a guarantee that names NO
    // certification block does not materialize one, so every document written
    // before this member existed canonicalizes to the bytes it always did.
    {
        const pf_JsonValue bare = pf_ProblemInput::toJson(makeFlatPriceWithGuarantee());
        check(bare.findPointer(
                  std::string(kPriceChild) + "/solver/guarantee/certification") == nullptr,
              "no-carriage: an ABSENT certification block is NOT materialized");
    }
}

//--------------------------------------------------------------------------
// THE ACCEPTANCE, and the sampleRate pairing rule that survives both
// retirements. Neither is a ratchet entry.
//--------------------------------------------------------------------------

void certificationAlwaysIsAccepted()
{
    std::cout << "\n-- acceptance: policy.mode 'always', and the sampleRate pairing --\n";

    // (a) mode 'always' is ACCEPTED, and it is accepted because it says what
    //     this build already does: it refers every uncertified round to an
    //     exact engine inline.
    const pf_ProblemDefinition base = makeFlatPriceWithGuarantee();
    pf_JsonValue document = pf_ProblemInput::toJson(base);
    injectCertification(document, kPriceChild, makeCertification("always"));
    const pf_ProblemInput_Report report = validateDocument(document);
    check(errorsOf(report).empty(), "always: ACCEPTED -- no errors");
    if (!errorsOf(report).empty()) std::cout << "        report:\n" << report.toText();
    check(!hasErrorCode(report, "solver.certification_mode_not_executed"),
          "always: the ratchet code did NOT fire");

    // (b) AND THE ACCEPTANCE IS EXACT. 'always' is semantically identical to
    //     the block being absent, so the canonical bytes of the document that
    //     carries it are the canonical bytes of the document that does not.
    //     This is the whole justification for not carrying the block: the one
    //     accepted form is the one form whose omission loses nothing.
    {
        pf_ProblemDefinition withBlock;
        pf_ProblemInput_Report withReport;
        pf_ProblemInput_Options options;
        options.resolveExternalResources = false;
        pf_ProblemInput::parseProblemValue(document, withBlock, withReport, options);

        pf_ProblemDefinition withoutBlock;
        pf_ProblemInput_Report withoutReport;
        pf_ProblemInput::parseProblemValue(
            pf_ProblemInput::toJson(base), withoutBlock, withoutReport, options);

        checkEqual(withBlock.canonicalDocument.dump(2),
                   withoutBlock.canonicalDocument.dump(2),
                   "always: canonical bytes are IDENTICAL to the same document without it");
        checkEqual(withBlock.contentHash, withoutBlock.contentHash,
                   "always: and so is the contentHash");
    }

    // (c) A seed beside 'always' is a WARNING, not an error -- inert rather
    //     than unsound, on solver.guarantee_fallback_engine_unused's grounds.
    {
        pf_JsonValue::Object policy;
        policy.emplace("mode", pf_JsonValue(std::string("always")));
        policy.emplace("seed", pf_JsonValue(static_cast<std::uint64_t>(11)));
        pf_JsonValue::Object certification;
        certification.emplace("policy", pf_JsonValue(std::move(policy)));

        pf_JsonValue seeded = pf_ProblemInput::toJson(base);
        injectCertification(seeded, kPriceChild, pf_JsonValue(std::move(certification)));
        const pf_ProblemInput_Report seededReport = validateDocument(seeded);
        check(errorsOf(seededReport).empty(), "always + seed: still ACCEPTED");
        bool warned = false;
        for (const pf_ProblemInput_Diagnostic& diagnostic : seededReport.diagnostics())
        {
            if (diagnostic.level == pf_ProblemInput_DiagnosticLevel::Warning &&
                diagnostic.code == "solver.certification_seed_unused")
            {
                warned = true;
            }
        }
        check(warned, "always + seed: warned as solver.certification_seed_unused");
    }

    // (d) THE PAIRING RULE, DIRECTION ONE: 'sampled' with no rate names no
    //     probability at all.
    {
        pf_JsonValue document2 = pf_ProblemInput::toJson(base);
        injectCertification(document2, kPriceChild, makeCertification("sampled"));
        const pf_ProblemInput_Report report2 = validateDocument(document2);
        check(hasErrorCode(report2, "solver.certification_sample_rate_required"),
              "pairing: mode 'sampled' with no sampleRate is refused");
    }

    // (e) THE PAIRING RULE, DIRECTION TWO: a rate beside a mode that never
    //     samples is a number nothing would read. Asserted on 'always', where
    //     the ratchet is silent, so the pairing rule is the only thing that
    //     can have refused it.
    {
        pf_JsonValue::Object policy;
        policy.emplace("mode", pf_JsonValue(std::string("always")));
        policy.emplace("sampleRate", pf_JsonValue(0.5));
        pf_JsonValue::Object certification;
        certification.emplace("policy", pf_JsonValue(std::move(policy)));

        pf_JsonValue document3 = pf_ProblemInput::toJson(base);
        injectCertification(document3, kPriceChild, pf_JsonValue(std::move(certification)));
        const pf_ProblemInput_Report report3 = validateDocument(document3);
        check(hasErrorCode(report3, "solver.certification_sample_rate_not_applicable"),
              "pairing: a sampleRate beside mode 'always' is refused");
        check(!hasErrorCode(report3, "solver.certification_mode_not_executed"),
              "pairing: and the ratchet stayed silent -- 'always' is accepted");
    }
}

//--------------------------------------------------------------------------
// THE riderTimeout SEMANTIC RULES, PAIRING and DOMAIN. NEITHER RETIRES,
// and both are asserted in BOTH DIRECTIONS -- a rule asserted only where it
// fires is satisfied by a predicate hard-wired to true.
//--------------------------------------------------------------------------

void riderTimeoutPairingAndDomains()
{
    std::cout << "\n-- semantic: riderTimeout pairing and domains (never retire) --\n";

    // (a) PAIRING, REFUSING BRANCH ONE: beside mode 'always'. 'always' defers
    //     nothing and therefore issues no rider, so there is no exchange for a
    //     deadline to time.
    {
        const pf_ProblemInput_Report report =
            validateDocument(riderDocument("always", makeRiderTimeout("fail_run")));
        check(hasError(report, "solver.rider_timeout_pairing", kRiderPointer),
              "pairing (always): refused as solver.rider_timeout_pairing");
        check(!hasErrorCode(report, "solver.rider_timeout_not_executed"),
              "pairing (always): THE RATCHET STAYED SILENT -- legality is decided first");
        check(!hasErrorCode(report, "solver.rider_timeout_domain"),
              "pairing (always): and the DOMAIN code did not fire either");
    }

    // (b) PAIRING, REFUSING BRANCH TWO: inside a certification block that
    //     states no policy mode at all. The certification block is refused in
    //     its own right; the pairing rule must fire ANYWAY, which is why it is
    //     read before the policy is.
    {
        pf_JsonValue::Object certification;
        certification.emplace("riderTimeout", makeRiderTimeout("fail_run"));
        pf_JsonValue document = pf_ProblemInput::toJson(makeFlatPriceWithGuarantee());
        injectCertification(document, kPriceChild, pf_JsonValue(std::move(certification)));
        const pf_ProblemInput_Report report = validateDocument(document);
        check(hasError(report, "solver.rider_timeout_pairing", kRiderPointer),
              "pairing (no policy): refused, on the path where the policy read gives up");
        check(!hasErrorCode(report, "solver.rider_timeout_not_executed"),
              "pairing (no policy): the ratchet stayed silent");
    }

    // (c) PAIRING, REFUSING BRANCH THREE: no certification block around it at
    //     all. It draws schema.unknown_property too and both are true -- but
    //     the unknown-property report is conditional on rejectUnknownProperties
    //     and the pairing rule is not, which is the hole this closes.
    {
        pf_JsonValue document = pf_ProblemInput::toJson(makeFlatPriceWithGuarantee());
        pf_JsonValue* guarantee =
            document.findPointer(std::string(kPriceChild) + "/solver/guarantee");
        check(guarantee != nullptr && guarantee->isObject(),
              "fixture: a guarantee object exists for the misplacement case");
        if (guarantee && guarantee->isObject())
        {
            guarantee->asObject().emplace("riderTimeout", makeRiderTimeout("fail_run"));
        }
        const pf_ProblemInput_Report report = validateDocument(document);
        check(hasError(report, "solver.rider_timeout_pairing",
                       std::string(kPriceChild) + "/solver/guarantee/riderTimeout"),
              "pairing (no certification block): refused at the GUARANTEE pointer");
        check(!hasErrorCode(report, "solver.rider_timeout_not_executed"),
              "pairing (no certification block): the ratchet stayed silent");
    }

    // (d) PAIRING, ACCEPTING BRANCH, both deferring modes. The pairing rule
    //     passes and the ONLY thing left wrong with the document is that this
    //     build cannot execute the block -- which is the ratchet, asserted in
    //     inventoryRiderTimeout() below.
    for (const char* mode : {"terminal_only", "sampled"})
    {
        const pf_ProblemInput_Report report =
            validateDocument(riderDocument(mode, makeRiderTimeout("fail_run")));
        check(!hasErrorCode(report, "solver.rider_timeout_pairing"),
              std::string("pairing, ACCEPTING BRANCH: mode '") + mode +
                  "' pairs with a riderTimeout");
    }

    // (e) THE DOMAINS, every refusing case the contract names.
    {
        struct DomainCase
        {
            pf_JsonValue deadlineSeconds;
            pf_JsonValue retries;
            pf_JsonValue onExhaustion;
            const char*  what;
        };
        std::vector<DomainCase> cases;
        cases.push_back({pf_JsonValue(0.0), pf_JsonValue(static_cast<std::uint64_t>(2)),
                         pf_JsonValue(std::string("fail_run")), "deadlineSeconds 0"});
        cases.push_back({pf_JsonValue(-1.0), pf_JsonValue(static_cast<std::uint64_t>(2)),
                         pf_JsonValue(std::string("fail_run")), "deadlineSeconds -1"});
        cases.push_back({pf_JsonValue(30.0), pf_JsonValue(static_cast<std::int64_t>(-1)),
                         pf_JsonValue(std::string("fail_run")), "retries -1"});
        cases.push_back({pf_JsonValue(30.0), pf_JsonValue(1.5),
                         pf_JsonValue(std::string("fail_run")), "retries 1.5"});
        cases.push_back({pf_JsonValue(30.0), pf_JsonValue(static_cast<std::uint64_t>(2)),
                         pf_JsonValue(std::string("explode")), "onExhaustion 'explode'"});

        for (const DomainCase& item : cases)
        {
            const pf_ProblemInput_Report report = validateDocument(
                riderDocument("terminal_only",
                              makeRiderTimeoutRaw(item.deadlineSeconds, item.retries,
                                                  item.onExhaustion)));
            check(hasErrorCode(report, "solver.rider_timeout_domain"),
                  std::string("domain: ") + item.what + " is refused");
            check(!hasErrorCode(report, "solver.rider_timeout_not_executed"),
                  std::string("domain: ") + item.what +
                      " -- and the RATCHET stayed silent, the block is not well formed");
        }
    }

    // (f) THE DOMAINS, ACCEPTING BRANCH. The boundary values the domains
    //     admit: the smallest positive deadline and a zero retry count. Both
    //     pass every domain rule, so the only refusal left is the ratchet.
    {
        const pf_ProblemInput_Report report = validateDocument(
            riderDocument("terminal_only",
                          makeRiderTimeoutRaw(pf_JsonValue(1e-300),
                                              pf_JsonValue(static_cast<std::uint64_t>(0)),
                                              pf_JsonValue(std::string("degrade")))));
        check(!hasErrorCode(report, "solver.rider_timeout_domain"),
              "domain, ACCEPTING BRANCH: a tiny positive deadline and 0 retries pass");
        check(hasErrorCode(report, "solver.rider_timeout_not_executed"),
              "domain, ACCEPTING BRANCH: so the RATCHET is what refuses it");
    }
}

//--------------------------------------------------------------------------
// T1 and T2 -- the two unexecutable rider-timeout responses.
//
// ONE CODE, TWO ENTRIES, the S2/S3 precedent applied unchanged: the code
// answers "which rule refused this", the inventory answers which lane retires
// it. T1 is RETIRED; T2 waits on a future campaign and nothing is scheduled,
// which its message says rather than implies.
//--------------------------------------------------------------------------

void inventoryRiderTimeout()
{
    std::cout << "\n-- T1/T2  riderTimeout onExhaustion -- T1 RETIRED --\n";

    const std::string riderA =
        std::string(kPriceChild)  + "/solver/guarantee/certification/riderTimeout";
    const std::string riderB =
        std::string(kPriceChildB) + "/solver/guarantee/certification/riderTimeout";

    // THE CONTROL: the same two-child tree, the same deferring policy, and NO
    // riderTimeout is ACCEPTED. Without it both cases below could be passing on
    // a defect in the two-child fixture rather than on the ratchet.
    {
        pf_JsonValue document = pf_ProblemInput::toJson(makeTwoChildPriceWithGuarantee());
        injectCertification(document, kPriceChild,  makeCertification("terminal_only"));
        injectCertification(document, kPriceChildB, makeCertification("terminal_only"));
        const pf_ProblemInput_Report report = validateDocument(document);
        check(errorsOf(report).empty(),
              "control: the two-child deferring document with NO riderTimeout is accepted");
        if (!errorsOf(report).empty()) std::cout << "        report:\n" << report.toText();
    }

    // RATCHET ENTRY T1, RETIRED.
    //   T1: onExhaustion 'fail_run', lanes pfe006-rider-fail,
    //       pfe006-rider-recover and pfe006-rider-departed.
    //
    // A fail_run block draws no error at all, on both children, and the
    // ratchet code solver.rider_timeout_not_executed is never emitted for
    // fail_run. The retired refusal said the runtime "does not retry, and it
    // takes no exhaustion response at all"; the detector, the retry loop, the
    // fail_run response, the failure record and the evidence seam are the
    // runtime's, and the three lanes above run them. T2 below re-runs.

    // T1 -- onExhaustion 'fail_run': ACCEPTED, on BOTH children.
    {
        pf_JsonValue document = pf_ProblemInput::toJson(makeTwoChildPriceWithGuarantee());
        injectCertification(document, kPriceChild,
                            makeCertificationWithRider("terminal_only",
                                                       makeRiderTimeout("fail_run")));
        injectCertification(document, kPriceChildB,
                            makeCertificationWithRider("sampled",
                                                       makeRiderTimeout("fail_run")));
        const pf_ProblemInput_Report report = validateDocument(document);
        const std::vector<pf_ProblemInput_Diagnostic> errors = errorsOf(report);
        check(errors.empty(), "T1 fail_run: ACCEPTED -- no errors (was: one per child)");
        if (!errors.empty()) std::cout << "        report:\n" << report.toText();

        check(!hasError(report, "solver.rider_timeout_not_executed", riderA),
              "T1 fail_run: child A draws the ratchet NEVER AGAIN, at its own pointer");
        check(!hasError(report, "solver.rider_timeout_not_executed", riderB),
              "T1 fail_run: child B draws the ratchet NEVER AGAIN, at its own pointer");
        check(!hasErrorCode(report, "solver.rider_timeout_pairing"),
              "T1 fail_run: the pairing rule still does not fire on a well-paired block");
        check(!hasErrorCode(report, "solver.rider_timeout_domain"),
              "T1 fail_run: nor does the domain rule on a well-formed one");
    }

    // T2 -- onExhaustion 'degrade'. The same shape, the other message, and no
    // pass named because none is scheduled.
    {
        pf_JsonValue document = pf_ProblemInput::toJson(makeTwoChildPriceWithGuarantee());
        injectCertification(document, kPriceChild,
                            makeCertificationWithRider("terminal_only",
                                                       makeRiderTimeout("degrade")));
        injectCertification(document, kPriceChildB,
                            makeCertificationWithRider("sampled",
                                                       makeRiderTimeout("degrade")));
        const pf_ProblemInput_Report report = validateDocument(document);
        const std::vector<pf_ProblemInput_Diagnostic> errors = errorsOf(report);
        check(errors.size() == 2U, "T2 degrade: exactly one error PER CHILD");
        if (errors.size() != 2U) std::cout << "        report:\n" << report.toText();

        check(hasError(report, "solver.rider_timeout_not_executed", riderA),
              "T2 degrade: child A -- the code AND the block's pointer path");
        check(hasError(report, "solver.rider_timeout_not_executed", riderB),
              "T2 degrade: child B -- its own error at its own pointer");

        for (const pf_ProblemInput_Diagnostic& diagnostic : errors)
        {
            checkEqual(diagnostic.message, std::string(kT2Message),
                       "T2 degrade: THE MESSAGE, VERBATIM");
        }
        check(std::string(kT2Message).find("NO PASS IS SCHEDULED") != std::string::npos,
              "T2 degrade: the message says NO PASS IS SCHEDULED, rather than naming one");
        // T1 is retired, so no message makes its retiring promise; kT1Message
        // is kept above, unreferenced by any live assertion, as the record of
        // exactly what is promised.
        //
        // T2's own naming check below re-runs, because T2 has not retired and
        // its message still has to be honest about that.
    }

    // ACCEPTANCE UNCHANGED, and this is the defaults-off proof in the unit
    // suite: a policy document WITHOUT a riderTimeout draws no new error and no
    // new warning, and does not materialize the member.
    {
        for (const char* mode : {"always", "terminal_only", "sampled"})
        {
            pf_JsonValue document = pf_ProblemInput::toJson(makeFlatPriceWithGuarantee());
            pf_JsonValue::Object policy;
            policy.emplace("mode", pf_JsonValue(std::string(mode)));
            if (std::string(mode) == "sampled") policy.emplace("sampleRate", pf_JsonValue(0.25));
            pf_JsonValue::Object certification;
            certification.emplace("policy", pf_JsonValue(std::move(policy)));
            injectCertification(document, kPriceChild, pf_JsonValue(std::move(certification)));

            const pf_ProblemInput_Report report = validateDocument(document);
            check(errorsOf(report).empty(),
                  std::string("acceptance unchanged: mode '") + mode +
                      "' with NO riderTimeout is still accepted");
            if (!errorsOf(report).empty()) std::cout << "        report:\n" << report.toText();

            bool riderDiagnostic = false;
            for (const pf_ProblemInput_Diagnostic& diagnostic : report.diagnostics())
            {
                if (diagnostic.code.find("rider_timeout") != std::string::npos)
                {
                    riderDiagnostic = true;
                }
            }
            check(!riderDiagnostic,
                  std::string("acceptance unchanged: mode '") + mode +
                      "' draws NO rider_timeout diagnostic of any level");

            pf_ProblemDefinition parsed;
            pf_ProblemInput_Report parsedReport;
            pf_ProblemInput_Options options;
            options.resolveExternalResources = false;
            pf_ProblemInput::parseProblemValue(document, parsed, parsedReport, options);
            check(parsed.canonicalDocument.findPointer(
                      std::string(kPriceChild) +
                      "/solver/guarantee/certification/riderTimeout") == nullptr,
                  std::string("no-carriage: mode '") + mode +
                      "' does not materialize a riderTimeout");
        }
    }
}

//===========================================================================//
// THE FORCE-UNPROVEN HOOK'S ID-LIST GRAMMAR.
//
// WHAT THIS IS AND WHAT IT IS NOT, said first, because the distinction decides
// exactly how much the cases below are worth.
//
// The hook itself lives in a member function of pf_SubprobService_Solver_
// Manager.cpp, inside a DDS-linked service. This binary links pf_problem_input
// and nothing else, so it CANNOT call the shipped predicate. What follows is
// therefore a SPECIFICATION MIRROR: the loop below is a copy of the one the
// hook runs -- identical statement for statement except that a match returns
// true here, where the hook clears m_LastPriceProven and breaks -- and the
// cases pin the grammar -- membership, non-membership, surrounding
// whitespace, empty elements, and the single-id form -- plus that "1" is an
// ordinary value matching nothing.
//
// THE BEHAVIOURAL PROOF OF THE SHIPPED PARSE IS ELSEWHERE, and it is stronger
// than anything this binary could assert: lanes pfe006-debt, pfe006-sampled
// and pfe006-escalate run the real service under
// PF_PRICING_FORCE_UNPROVEN=10058,10048 and settle BYTE-IDENTICALLY to their
// recorded shas. The mirror exists so the grammar's EDGE cases -- which no
// lane exercises -- are named and pinned rather than left to the next
// reader's guess.
//
// Factoring the predicate into a header both the service and this binary can
// include would let this mirror be DELETED in favour of the real thing.
//===========================================================================//
bool hookForcesUnprovenMirror(const char* forced, unsigned long long serviceId)
{
    if (forced == NULL || *forced == '\0')
    {
        return false;
    }

    std::ostringstream mine;
    mine << serviceId;

    const std::string forcedList(forced);
    std::string::size_type elementBegin = 0;
    while (elementBegin <= forcedList.size())
    {
        std::string::size_type comma = forcedList.find(',', elementBegin);
        if (comma == std::string::npos)
        {
            comma = forcedList.size();
        }

        std::string element = forcedList.substr(elementBegin, comma - elementBegin);
        const std::string::size_type firstKept = element.find_first_not_of(" \t");
        if (firstKept != std::string::npos)
        {
            const std::string::size_type lastKept = element.find_last_not_of(" \t");
            element = element.substr(firstKept, (lastKept - firstKept) + 1);
            if (mine.str() == element)
            {
                return true;
            }
        }

        elementBegin = comma + 1;
    }

    return false;
}

void hookIdListGrammar()   // semantic, never retires
{
    std::cout << "\n-- PF_PRICING_FORCE_UNPROVEN takes an id-list --\n";

    // MEMBERSHIP, at every position of the list.
    check(hookForcesUnprovenMirror("10058,10048", 10058ULL),
          "membership: 10058 is named by '10058,10048' (first element)");
    check(hookForcesUnprovenMirror("10058,10048", 10048ULL),
          "membership: 10048 is named by '10058,10048' (last element)");
    check(hookForcesUnprovenMirror("10099,10058,10048", 10058ULL),
          "membership: 10058 is named by '10099,10058,10048' (interior element)");

    // NON-MEMBERSHIP, including the two ways a sloppy parse would say yes:
    // a prefix of an element and an element that merely contains the id.
    check(!hookForcesUnprovenMirror("10058,10048", 10099ULL),
          "non-membership: 10099 is not named by '10058,10048'");
    check(!hookForcesUnprovenMirror("1005", 10058ULL),
          "non-membership: '1005' is a prefix of the id, not the id");
    check(!hookForcesUnprovenMirror("110058", 10058ULL),
          "non-membership: '110058' contains the id and is still not a match");
    check(!hookForcesUnprovenMirror("100580", 10058ULL),
          "non-membership: '100580' contains the id and is still not a match");

    // THE SINGLE-ID FORM, as a one-element list.
    check(hookForcesUnprovenMirror("10058", 10058ULL),
          "single id: '10058' names 10058");
    check(!hookForcesUnprovenMirror("10058", 10048ULL),
          "single id: '10058' leaves 10048 a CONTROL, which is pfe-certify's design");

    // WHITESPACE around an element is trimmed; the element is what remains.
    check(hookForcesUnprovenMirror(" 10058 , 10048 ", 10048ULL),
          "whitespace: ' 10058 , 10048 ' names 10048");
    check(hookForcesUnprovenMirror("\t10058\t", 10058ULL),
          "whitespace: tabs around a single element are trimmed");
    check(!hookForcesUnprovenMirror("   ", 10058ULL),
          "whitespace: a list of blanks names nobody");

    // EMPTY ELEMENTS are skipped, wherever they fall.
    check(hookForcesUnprovenMirror("10058,,10048,", 10048ULL),
          "empty elements: '10058,,10048,' still names 10048");
    check(hookForcesUnprovenMirror(",10058", 10058ULL),
          "empty elements: a leading comma does not hide the id after it");
    check(!hookForcesUnprovenMirror(",,", 10058ULL),
          "empty elements: ',,' names nobody");
    check(!hookForcesUnprovenMirror("", 10058ULL),
          "empty value: an empty string names nobody");
    check(!hookForcesUnprovenMirror(NULL, 10058ULL),
          "unset value: an absent variable names nobody");

    // "1" IS NOT A WILDCARD: it behaves like any other non-matching id. This
    // case is the ratchet: a reinstated wildcard fails here first.
    check(!hookForcesUnprovenMirror("1", 10058ULL),
          "RETIRED: '1' is no longer a wildcard -- it names no child");
    check(!hookForcesUnprovenMirror("1", 10048ULL),
          "RETIRED: '1' does not reach the second child either");
    check(hookForcesUnprovenMirror("1,10058", 10058ULL),
          "RETIRED: '1' inside a list is just an id that matches nothing; 10058 still matches");
}

int main()
{
    std::cout << "pf_RefusalInventory_Engines_Tests\n";
    controlBaseIsValid();
    inventorySolverGuarantee();
    guaranteeFallbackNeedsAnEngine();
    guaranteeFallbackEngineMustSuitTheRole();
    inventoryCuOptMipBeta();
    guaranteeSemanticsSurviveTheRetirement();
    rayCapabilityAtAResourceChild();
    speculationRoleAndCapability();             // semantic, never retires
    inventorySpeculationFarm();                 // entry S1
    inventoryCertificationModes();              // entries S2 and S3
    certificationAlwaysIsAccepted();            // acceptance + pairing
    riderTimeoutPairingAndDomains();            // semantic, never retire
    inventoryRiderTimeout();                    // entries T1 and T2
    hookIdListGrammar();                        // semantic, never retires
#ifdef PF_INVENTORY_REVIEWER
    inventoryLpOnlyEngineAtAnIntegralPriceLeaf(); // entry E3 (reviewer build only)
#endif

    std::cout << "\nchecks=" << g_Checks << " failures=" << g_Failures << "\n";
    return g_Failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
