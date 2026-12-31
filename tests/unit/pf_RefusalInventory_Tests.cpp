//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// THE REFUSAL INVENTORY -- pinned by name.
//
// WHAT THIS FILE IS FOR, IN ONE SENTENCE:
//
//   A SILENT CAPABILITY CLAIM CANNOT APPEAR WITHOUT FAILING A NAMED TEST.
//
// A retirement from the compatibility ratchet is proved by a green lane. The
// other half -- that everything this build DECLINES is still declined -- has
// no lane: a refusal produces no output and costs nothing to lose, so a
// future edit that widens a predicate by one condition retires a refusal by
// accident, and nothing anywhere says so. The document simply starts being
// accepted, and the first evidence is a wrong answer from a constellation that
// should never have been started.
//
// So the list below is CONSTANT, and each entry asserts the EXACT diagnostic -- a
// note's own text or a refusal's own code -- rather than merely that
// something is refused. "It is refused" is satisfied by a document that is
// invalid for an unrelated reason, which is how a control silently stops
// testing what it names. Every case here is therefore built to be valid in
// every respect EXCEPT the one under test.
//
// THE TWO KINDS OF ENTRY:
//
//   NOTE     a runtimeCompatibilityNote. The document is VALID and the runtime
//            cannot execute it. pf_Submit_Flow refuses it at publish.
//   REFUSAL  a diagnostic code. The document asks for something UNSOUND, and
//            it is rejected at parse or at build.
//
// AND A THIRD KIND:
//
//   CONDITIONAL  the document is VALID, and whether the runtime executes it is
//            MEASURED at validation time rather than set at build time. Both
//            answers are legitimate, so an entry of this kind pins BOTH -- the
//            refusal AND the acceptance. One alone is worth nothing: a
//            conditional asserted only on its refusing branch is satisfied by a
//            probe hard-wired to false, which looks identical to a correct
//            implementation on every machine that lacks the hardware.
//
// Entries 7 and 8 are of this kind, and they exist because cuopt's adapter is
// compiled in on every machine while the library and device it needs may be on
// none of them.
//
// THE INVENTORY:
//
//    1  resource-over-price mid                        NOTE
//    2  lagrangian binding                             NOTE
//    3  primal_subgradient binding                     NOTE
//    4  integer resource recourse                      REFUSAL
//    5  Substitute on a resource child                 REFUSAL
//    6  engine highs                                   RETIRED
//    7  engine cuopt                                   CONDITIONAL
//    8  kind gpu                                       CONDITIONAL
//    9  hybrid downward mixing                         REFUSAL
//   10  returnScopes naming a non-master               REFUSAL
//   11  price-over-resource mid, nonzero pf_theta      REFUSAL
//   12  nested-RESOURCE tree (Benders over Benders)    CONDITIONAL (12a/b/c)
//
// Entry 11 guards the factory shape, which executes only with a PRICE-directed
// boundary above the resource subtree; entry 12, a resource boundary above a
// resource boundary, is refused but for the one shape its case 12b accepts.

// THE REFUSAL INVENTORY IS THREE FILES, AND THIS IS ONE OF THEM.
//
//   THIS FILE          the twelve capability-expansion entries listed above.
//   tests/unit/pf_RefusalInventory_Workbench_Tests.cpp
//                      the six WORKBENCH entries W1-W6, all RETIRED, plus
//                      four positive controls.
//   tests/unit/pf_RefusalInventory_Engines_Tests.cpp
//                      the two ENGINES entries E1 (RETIRED) and E2 (the
//                      cuopt MIP-beta, never scheduled to retire), plus the
//                      semantic and ray-capability rulings.
//
// A refusal is pinned in exactly ONE of the three. Two places to retire one
// refusal from is the failure the inventory exists to prevent, which is why
// entries 6, 7 and 8 live HERE and are deliberately not duplicated into the
// engines file.
//
// SEMANTIC RULES PINNED OUTSIDE ALL THREE, so a reader looking for them here
// does not conclude they are unpinned: pf_ProblemInput_Adversarial_Tests.cpp
// (placement.auto_empty, placement.auto_nested, the four count/interval
// applicability codes, catalog.application_id, solver.engine_role_incompatible)
// and tests/promptpack/EXPECTED.tsv, which asserts code AND JSON Pointer
// through the REAL validator (a03, a04, a06 among them).
//
// ENTRIES 7 AND 8 ARE MACHINE-INDEPENDENT BY DESIGN, so a real cuOpt install
// leaves them unchanged. Each drives BOTH
// probe states explicitly -- the refusing branch through the force flag, the
// accepting branch through the stub -- rather than depending on what happens to
// be installed on the machine running the suite.
//
// The reconciled table across all three files, with kind, retiring pass and
// roadmap line for every entry, is docs/design/we_campaign_close.md section 2.

#include "pf_Command.h"
#include "pf_Commands.h"
#include "pf_ProblemGraph_Builder.h"
#include "pf_Rmp_Module.h"
#include "pf_Subprob_Module.h"

#include <cstdlib>
#include <iostream>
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

//--------------------------------------------------------------------------
// Definition builders. In memory rather than from examples/, for the reason
// pf_VerbAttachment_Tests records: the codec resolves model SOURCE FILES
// against a source root, and none of these cases are about file resolution.
// Building the structs directly is also what lets each case differ from a
// valid one in exactly ONE fact.
//--------------------------------------------------------------------------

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

pf_ProblemBoundarySpec makeBoundary(
    const std::string& id,
    const std::string& parent,
    const std::string& child)
{
    pf_ProblemBoundarySpec boundary;
    boundary.id = id;
    boundary.parentNodeId = parent;
    boundary.childNodeId = child;
    boundary.paradigm = pf_DecompositionParadigm::PriceDirected;
    boundary.binding = pf_DecompositionBinding::DantzigWolfe;
    return boundary;
}

pf_ProblemNodeSpec makeNode(
    const std::string& id,
    pf_ProblemNodeRole role,
    std::uint32_t level)
{
    pf_ProblemNodeSpec node;
    node.id = id;
    node.role = role;
    node.level = level;
    return node;
}

// A FLAT price tree: one root master, one leaf. Valid in every respect, and
// the base every entry below perturbs by exactly one fact.
pf_ProblemDefinition makeFlatPrice()
{
    pf_ProblemDefinition problem;
    problem.problemId = "refusal_inventory_flat";
    problem.version = "1.0.0";
    problem.rootNodeId = "fleet";
    problem.models.emplace("rmp_master", makeModel("rmp_master", "# rmp"));
    problem.models.emplace("subproblem_model", makeModel("subproblem_model", "# sub"));

    pf_ProblemNodeSpec fleet = makeNode("fleet", pf_ProblemNodeRole::Master, 0U);
    fleet.services.emplace(
        pf_ServiceRole::PriceMaster,
        makeService(pf_ServiceRole::PriceMaster, "rmp_master", 1038U));
    problem.nodes.emplace(fleet.id, fleet);

    pf_ProblemNodeSpec vehicle = makeNode("vehicle_1", pf_ProblemNodeRole::Subproblem, 1U);
    vehicle.services.emplace(
        pf_ServiceRole::PriceSubproblem,
        makeService(pf_ServiceRole::PriceSubproblem, "subproblem_model", 10038U));
    problem.nodes.emplace(vehicle.id, vehicle);

    problem.boundaries.emplace(
        "fleet_to_vehicle_1", makeBoundary("fleet_to_vehicle_1", "fleet", "vehicle_1"));
    return problem;
}

// A FLAT RESOURCE tree, an executable shape. Its master model declares
// pf_theta and pays for it -- a flat resource master SHOULD charge its own
// recourse -- which is why entry 11 has to build a different tree.
pf_ProblemDefinition makeFlatResource()
{
    pf_ProblemDefinition problem;
    problem.problemId = "refusal_inventory_flat_resource";
    problem.version = "1.0.0";
    problem.rootNodeId = "cell";
    problem.models.emplace(
        "cell_master",
        makeModel("cell_master",
                  "var y1 binary;\nvar pf_theta real >= 0;\n"
                  "minimize cell_cost: y1 + pf_theta;\nsubto s: y1 <= 1;\n"));
    problem.models.emplace(
        "robot_model",
        makeModel("robot_model",
                  "var x real >= 0;\nvar g1 real >= 0;\n"
                  "minimize rc: x;\nsubto need: x + g1 >= 1;\n"));

    pf_ProblemNodeSpec cell = makeNode("cell", pf_ProblemNodeRole::Master, 0U);
    cell.services.emplace(
        pf_ServiceRole::ResourceMaster,
        makeService(pf_ServiceRole::ResourceMaster, "cell_master", 1038U));
    problem.nodes.emplace(cell.id, cell);

    pf_ProblemNodeSpec robot = makeNode("robot", pf_ProblemNodeRole::Subproblem, 1U);
    robot.services.emplace(
        pf_ServiceRole::ResourceSubproblem,
        makeService(pf_ServiceRole::ResourceSubproblem, "robot_model", 10038U));
    problem.nodes.emplace(robot.id, robot);

    pf_ProblemBoundarySpec boundary = makeBoundary("cell_to_robot", "cell", "robot");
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

// THE FACTORY SHAPE: price root -> mid -> resource leaf. This is the shape this build
// EXECUTES, so it is the base for entry 11 (which breaks only the epigraph's
// objective) and for entry 1 and entry 12 (which invert the boundary above).
//
// midMasterModel is a parameter so that entry 11 can supply an otherwise
// identical model whose objective charges the epigraph.
pf_ProblemDefinition makeFactoryShape(const std::string& midMasterModel)
{
    pf_ProblemDefinition problem;
    problem.problemId = "refusal_inventory_factory";
    problem.version = "1.0.0";
    problem.rootNodeId = "plant";
    problem.models.emplace("root_master", makeModel("root_master", "var PICK binary;\n"));
    problem.models.emplace("sub_model", makeModel("sub_model", "var PICK binary;\n"));
    problem.models.emplace("mid_master", makeModel("mid_master", midMasterModel));
    problem.models.emplace(
        "robot_model",
        makeModel("robot_model",
                  "var x real >= 0;\nvar g1 real >= 0;\n"
                  "minimize rc: x;\nsubto need: x + g1 >= 1;\n"));

    pf_ProblemNodeSpec plant = makeNode("plant", pf_ProblemNodeRole::Master, 0U);
    plant.services.emplace(
        pf_ServiceRole::PriceMaster,
        makeService(pf_ServiceRole::PriceMaster, "root_master", 1038U));
    problem.nodes.emplace(plant.id, plant);

    // The MID carries both faces on one service, as the v1 one-service rule
    // requires: price subproblem upward, RESOURCE master downward.
    pf_ProblemNodeSpec lineM = makeNode("line_m", pf_ProblemNodeRole::Mid, 1U);
    lineM.services.emplace(
        pf_ServiceRole::PriceSubproblem,
        makeService(pf_ServiceRole::PriceSubproblem, "sub_model", 1048U));
    lineM.services.emplace(
        pf_ServiceRole::ResourceMaster,
        makeService(pf_ServiceRole::ResourceMaster, "mid_master", 1048U));
    problem.nodes.emplace(lineM.id, lineM);

    pf_ProblemNodeSpec robot = makeNode("robot_r1", pf_ProblemNodeRole::Subproblem, 2U);
    robot.services.emplace(
        pf_ServiceRole::ResourceSubproblem,
        makeService(pf_ServiceRole::ResourceSubproblem, "robot_model", 10048U));
    problem.nodes.emplace(robot.id, robot);

    problem.boundaries.emplace(
        "plant_to_line_m", makeBoundary("plant_to_line_m", "plant", "line_m"));

    pf_ProblemBoundarySpec down = makeBoundary("line_m_to_robot_r1", "line_m", "robot_r1");
    down.paradigm = pf_DecompositionParadigm::ResourceDirected;
    down.binding = pf_DecompositionBinding::Benders;
    down.couplingMode = pf_CouplingDiscoveryMode::SideDeclaration;

    pf_CouplingDeclaration slot;
    slot.couplingKey = "capacity_1";
    slot.kind = pf_CouplingKind::Variable;
    slot.parentSymbol = "g1";
    slot.childSymbol = "g1";
    slot.ownerNodeId = "line_m";
    slot.valueType = "binary";
    down.couplingDeclarations.push_back(slot);

    pf_CouplingDeclaration epigraph;
    epigraph.couplingKey = "epigraph";
    epigraph.kind = pf_CouplingKind::Variable;
    epigraph.parentSymbol = "pf_theta";
    epigraph.childSymbol = "pf_theta";
    epigraph.ownerNodeId = "line_m";
    down.couplingDeclarations.push_back(epigraph);

    problem.boundaries.emplace(down.id, down);
    return problem;
}

// The mid master as the executable factory shape declares it: PURE FEASIBILITY.
// pf_theta is declared, is bounded below, and is ABSENT from the objective.
const char* pureFeasibilityMidMaster()
{
    return "var PICK binary;\nvar g1 binary;\nvar pf_theta real >= 0;\n"
           "minimize mid_alloc: PICK;\n"
           "subto link: g1 == PICK;\nsubto theta_floor: pf_theta >= 0;\n";
}

// The same model with ONE difference: the epigraph is charged.
const char* chargedRecourseMidMaster()
{
    return "var PICK binary;\nvar g1 binary;\nvar pf_theta real >= 0;\n"
           "minimize mid_alloc: PICK + pf_theta;\n"
           "subto link: g1 == PICK;\nsubto theta_floor: pf_theta >= 0;\n";
}

pf_ProblemGraph_BuildOptions makeOptions()
{
    pf_ProblemGraph_BuildOptions options;
    options.attachSetupAndSolveCommands = true;
    options.requireResolvedPlacements = true;
    options.serializeGraph = false;
    options.correlationId = "refusal_inventory@r0.abcdefabcdef-1012.1";
    options.returnToServiceId = 1012U;
    return options;
}

//--------------------------------------------------------------------------
// The two assertion primitives.
//--------------------------------------------------------------------------

bool graphHasNote(const pf_ProblemGraph& graph, const std::string& fragment)
{
    for (const std::string& note : graph.runtimeCompatibilityNotes)
    {
        if (note.find(fragment) != std::string::npos) return true;
    }
    return false;
}

std::string notesOf(const pf_ProblemGraph& graph)
{
    std::string text;
    for (const std::string& note : graph.runtimeCompatibilityNotes)
    {
        if (!text.empty()) text += " | ";
        text += note;
    }
    return text.empty() ? std::string("<none>") : text;
}

// A NOTE entry. The document must BUILD (it is valid) and must carry the exact
// note AND be marked incompatible -- the second half matters because a note
// that did not set the flag would be a comment rather than a refusal.
void expectNote(
    const pf_ProblemDefinition& problem,
    const std::string& label,
    const std::string& noteFragment)
{
    pf_ProblemGraph graph;
    pf_ProblemGraph_Builder builder;
    pf_ProblemInput_Report report;
    const pf_Status status = builder.build(problem, makeOptions(), graph, report);

    if (!status.ok())
    {
        // A case that fails to BUILD is not testing the note it names -- it is
        // rejected for something else, and the control has silently stopped
        // covering its subject. Reported as a failure rather than accepted as
        // "refused, near enough".
        check(false, label + ": expected the note '" + noteFragment +
                     "' but the definition was REFUSED at build: " + report.toText());
        return;
    }

    check(graphHasNote(graph, noteFragment),
          label + ": carries the note '" + noteFragment + "' (notes: " + notesOf(graph) + ")");
    check(!graph.compatibleWithCurrentRuntime,
          label + ": the graph is marked incompatible, so pf_Submit_Flow refuses it");
}

// AN ACCEPTANCE entry, for the RETIRED case.
//
// The mirror image of expectNote(), and it asserts all three halves of what
// retirement means, because any one of them alone would be satisfiable by a
// broken build:
//
//   1. the document BUILDS (it is valid either way);
//   2. it carries NO note containing the retired fragment;
//   3. compatibleWithCurrentRuntime is TRUE, which is the field
//      pf_Submit_Flow actually gates on (pf_Submit_Flow.cpp, runUpdate() and run()).
//
// (3) is the one that matters most. addRuntimeNote() sets that flag false for
// ANY note, so a document could lose its engine note and still be refused
// because of an unrelated one -- and a test that checked only (2) would call
// that a retirement.
void expectAccept(
    const pf_ProblemDefinition& problem,
    const std::string& label,
    const std::string& retiredNoteFragment)
{
    pf_ProblemGraph graph;
    pf_ProblemGraph_Builder builder;
    pf_ProblemInput_Report report;
    const pf_Status status = builder.build(problem, makeOptions(), graph, report);

    if (!status.ok())
    {
        check(false, label + ": expected ACCEPTANCE but the definition was REFUSED at build: " +
                     report.toText());
        return;
    }

    check(!graphHasNote(graph, retiredNoteFragment),
          label + ": carries NO '" + retiredNoteFragment + "' note (notes: " + notesOf(graph) + ")");
    check(graph.compatibleWithCurrentRuntime,
          label + ": the graph is marked COMPATIBLE, so pf_Submit_Flow accepts it (notes: " +
              notesOf(graph) + ")");
}

// A BUILD-TIME REFUSAL entry: the builder must reject with this exact code.
void expectBuildRefusal(
    const pf_ProblemDefinition& problem,
    const std::string& label,
    const std::string& code)
{
    pf_ProblemGraph graph;
    pf_ProblemGraph_Builder builder;
    pf_ProblemInput_Report report;
    const pf_Status status = builder.build(problem, makeOptions(), graph, report);

    if (status.ok())
    {
        check(false, label + ": expected build refusal '" + code + "' but the build SUCCEEDED");
        return;
    }
    bool found = false;
    for (const pf_ProblemInput_Diagnostic& diagnostic : report.diagnostics())
    {
        if (diagnostic.code == code) found = true;
    }
    check(found, label + ": refused with '" + code + "' (report: " + report.toText() + ")");
}

// A VALIDATION REFUSAL entry: the codec must reject with this exact code.
void expectValidationRefusal(
    const pf_ProblemDefinition& problem,
    const std::string& label,
    const std::string& code)
{
    pf_ProblemInput_Report report;
    pf_ProblemDefinition parsed;
    const pf_Status status =
        pf_ProblemInput::parseProblemValue(pf_ProblemInput::toJson(problem), parsed, report);

    bool found = false;
    for (const pf_ProblemInput_Diagnostic& diagnostic : report.diagnostics())
    {
        if (diagnostic.code == code) found = true;
    }
    check(found, label + ": rejected with '" + code + "' (report: " + report.toText() + ")");
    check(!status.ok(), label + ": the parse reports failure");
}

//--------------------------------------------------------------------------
// THE INVENTORY
//--------------------------------------------------------------------------

// 1. RESOURCE-OVER-PRICE MID. The mirror image of the factory shape: the
//    boundary ABOVE the mid is resource-directed and the one below it is
//    price-directed. A parent that allocates cannot price, and this build has
//    no path that turns an allocation into an inner pricing campaign.
void inventoryResourceOverPriceMid()
{
    std::cout << "-- 1. resource-over-price mid\n";
    pf_ProblemDefinition problem = makeFactoryShape(pureFeasibilityMidMaster());
    problem.problemId = "refusal_resource_over_price";

    // Invert both boundaries: resource above, price below.
    pf_ProblemBoundarySpec& above = problem.boundaries.at("plant_to_line_m");
    above.paradigm = pf_DecompositionParadigm::ResourceDirected;
    above.binding = pf_DecompositionBinding::Benders;

    pf_ProblemBoundarySpec& below = problem.boundaries.at("line_m_to_robot_r1");
    below.paradigm = pf_DecompositionParadigm::PriceDirected;
    below.binding = pf_DecompositionBinding::DantzigWolfe;
    below.couplingMode = pf_CouplingDiscoveryMode::AuthoringConvention;
    below.couplingDeclarations.clear();

    // The roles have to follow the paradigms or the boundary would be refused
    // for a role mismatch instead of for the shape.
    pf_ProblemNodeSpec& plant = problem.nodes.at("plant");
    plant.services.clear();
    plant.services.emplace(
        pf_ServiceRole::ResourceMaster,
        makeService(pf_ServiceRole::ResourceMaster, "root_master", 1038U));

    pf_ProblemNodeSpec& mid = problem.nodes.at("line_m");
    mid.services.clear();
    mid.services.emplace(
        pf_ServiceRole::ResourceSubproblem,
        makeService(pf_ServiceRole::ResourceSubproblem, "sub_model", 1048U));
    mid.services.emplace(
        pf_ServiceRole::PriceMaster,
        makeService(pf_ServiceRole::PriceMaster, "mid_master", 1048U));

    pf_ProblemNodeSpec& robot = problem.nodes.at("robot_r1");
    robot.services.clear();
    robot.services.emplace(
        pf_ServiceRole::PriceSubproblem,
        makeService(pf_ServiceRole::PriceSubproblem, "robot_model", 10048U));

    expectNote(problem, "resource-over-price mid",
               "The current OverallProblem listener implements only price-directed");
}

// 2 and 3. NON-BENDERS, NON-DANTZIG-WOLFE BINDINGS.
//
// Both are stated on a PRICE-directed boundary rather than a resource one, and
// that is deliberate for the same control: a
// lagrangian binding on a resource_directed paradigm is refused EARLIER, at
// boundary.binding_mismatch, so the probe never reaches the gate it exists to
// test. A price-directed tree with the binding swapped is the shape that
// reaches it.
void inventoryUnexecutedBindings()
{
    std::cout << "-- 2. lagrangian binding\n";
    {
        pf_ProblemDefinition problem = makeFlatPrice();
        problem.problemId = "refusal_lagrangian";
        problem.boundaries.at("fleet_to_vehicle_1").binding =
            pf_DecompositionBinding::Lagrangian;
        expectNote(problem, "lagrangian binding",
                   "does not execute this boundary binding");
    }

    std::cout << "-- 3. primal_subgradient binding\n";
    {
        pf_ProblemDefinition problem = makeFlatPrice();
        problem.problemId = "refusal_primal_subgradient";
        problem.boundaries.at("fleet_to_vehicle_1").binding =
            pf_DecompositionBinding::PrimalSubgradient;
        expectNote(problem, "primal_subgradient binding",
                   "does not execute this boundary binding");
    }
}

// 4. INTEGER RESOURCE RECOURSE. Benders cuts come from LP duality; integer
//    recourse has none, so the cuts would be INVALID rather than weak -- and
//    an invalid cut is adopted as a constraint and reported as optimal.
void inventoryIntegerRecourse()
{
    std::cout << "-- 4. integer resource recourse\n";
    pf_ProblemDefinition problem = makeFlatResource();
    problem.problemId = "refusal_integer_recourse";
    problem.nodes.at("robot").services.at(pf_ServiceRole::ResourceSubproblem)
        .solver.engine = pf_SolverEngine::Cbc;
    expectValidationRefusal(problem, "integer resource recourse",
                            "problem.integer_resource_recourse");
}

// 5. SUBSTITUTE ON A RESOURCE CHILD. There is no surrogate for a cut, so a
//    substituted child would either exclude feasible allocations or bound
//    nothing -- and both would be reported as optimal.
void inventorySubstituteOnResourceChild()
{
    std::cout << "-- 5. Substitute on a resource child\n";
    pf_ProblemDefinition problem = makeFlatResource();
    problem.problemId = "refusal_substitute_resource";
    pf_JsonValue options = pf_JsonValue::object();
    options["onMissingSubproblem"] = std::string("substitute");
    problem.boundaries.at("cell_to_robot").options = options;
    expectValidationRefusal(problem, "Substitute on a resource child",
                            "boundary.substitute_invalid_for_resource");
}

// 6, 7, 8. ENGINES AND KINDS THIS BUILD DOES NOT LINK.
void inventoryEnginesAndKinds()
{
    // ENTRY 6 IS RETIRED: FLIPPED, NEVER DELETED.
    //
    // engine highs is dispatched at priceSubproblem, resourceSubproblem and
    // resourceMaster, proved by three lanes --
    //
    //     pfe001      two price subproblems on highs, oracle 6.0 from the
    //                 hand-flattened monolith
    //     pfe004h     resource master + both recourse children on highs,
    //                 against pf004b's OWN oracle of 40.0
    //     pfe-mixed   one campaign, sub1 on symphony and sub2 on highs, with
    //                 the objective identical to the all-defaults run
    //
    // -- so the case asserts ACCEPTANCE: a retirement is proved by flipping
    // the case that pinned it (workbench_contract.md s3.1). Deleting it would
    // leave nothing asserting that highs is accepted, and the next regression
    // would be silent.
    //
    // THE BINDING IS AT A LEGAL ROLE, DELIBERATELY. highs is executable at the
    // three roles it dispatches on and NOT at a price master, where dip
    // is pinned; a highs-on-priceMaster document is refused, by the
    // standing solver.engine_role_incompatible rule, and that rejection is
    // asserted in the ADVERSARIAL suite rather than here -- this file's subject
    // is the runtime-compatibility ratchet, not the role table.
    std::cout << "-- 6. engine highs -- RETIRED at E2, asserted as ACCEPTED\n";
    {
        pf_ProblemDefinition problem = makeFlatPrice();
        problem.problemId = "retired_engine_highs";
        problem.nodes.at("vehicle_1").services.at(pf_ServiceRole::PriceSubproblem)
            .solver.engine = pf_SolverEngine::Highs;
        expectAccept(problem, "engine highs (RETIRED)",
                     "does not execute solver engine 'highs'");
    }

    // ENTRIES 7 AND 8 ARE **CONDITIONAL**, NEITHER DELETED NOR RETIRED.
    //
    // This is a THIRD kind of entry, and it is worth naming because the two the
    // header describes first -- NOTE and REFUSAL -- both assume the answer is a
    // property of the BUILD. cuopt breaks that: the adapter is compiled in on
    // every machine (there
    // is no build-time dependency on cuOpt anywhere), and whether a document
    // naming it may run depends on a shared library and a CUDA device that this
    // build never links and may not find.
    //
    //   CONDITIONAL  the document is VALID, and whether the runtime executes it
    //                is MEASURED at validation time by pf_CuOptProbe. Both
    //                answers are legitimate, so BOTH are pinned.
    //
    // WHY BOTH BRANCHES, and this is the load-bearing part: an entry that
    // asserted only the refusal would be satisfied by a probe hard-wired to
    // false -- which is exactly the regression a conditional entry invites,
    // and it would look identical to a correct implementation on every
    // GPU-less machine in the matrix. An entry that asserted only the
    // acceptance would miss the opposite wiring. Neither alone is worth
    // anything; the pair is the whole test.
    //
    // THE NOTE TEXT IS A CONSTANT PREFIX. The probe outcome is APPENDED to these
    // notes -- "(cuopt probe: lib_missing)" -- rather than rewritten, precisely
    // so the fragments asserted below match byte for byte. The refusing halves
    // of entries 7 and 8 therefore pin the note's own text, which is what makes
    // "the refusal stands" a claim about behaviour and not about wording.
    std::cout << "-- 7. engine cuopt -- CONDITIONAL at E3\n";
    {
        // BRANCH 1 of 2: the probe fails -> the note stands, byte-identical.
        // Forced rather than inferred from this machine's hardware, so the case
        // means the same thing on a developer's GPU workstation.
        ::setenv("PF_CUOPT_FORCE_UNAVAILABLE", "1", 1);
        pf_ProblemDefinition problem = makeFlatPrice();
        problem.problemId = "refusal_engine_cuopt";
        problem.nodes.at("vehicle_1").services.at(pf_ServiceRole::PriceSubproblem)
            .solver.engine = pf_SolverEngine::CuOpt;
        expectNote(problem, "engine cuopt (probe FAILING)",
                   "does not execute solver engine 'cuopt'");

        // The appended cause, asserted separately so the fragment above stays
        // exactly what it is and this is an ADDITION rather than a change.
        pf_ProblemGraph graph;
        pf_ProblemGraph_Builder builder;
        pf_ProblemInput_Report report;
        if (builder.build(problem, makeOptions(), graph, report).ok())
        {
            check(graphHasNote(graph, "cuopt probe: lib_missing"),
                  "engine cuopt: the note NAMES the probe outcome (notes: " +
                      notesOf(graph) + ")");
        }
        ::unsetenv("PF_CUOPT_FORCE_UNAVAILABLE");
    }

#ifdef PF_CUOPT_STUB_PATH
    {
        // BRANCH 2 of 2: the probe passes -> the document is ACCEPTED.
        //
        // The binding is at a LEGAL role (priceSubproblem), deliberately, for
        // the reason entry 6 records: cuopt's role table refuses both master
        // roles, and a case bound at one of those would be refused by the ROLE
        // rule and would tell us nothing about executability. THE PAIRING RULE
        // means those two questions are genuinely separate, and this case
        // is about the second one.
        ::setenv("PF_CUOPT_LIB", PF_CUOPT_STUB_PATH, 1);
        pf_ProblemDefinition problem = makeFlatPrice();
        problem.problemId = "accepted_engine_cuopt";
        problem.nodes.at("vehicle_1").services.at(pf_ServiceRole::PriceSubproblem)
            .solver.engine = pf_SolverEngine::CuOpt;
        expectAccept(problem, "engine cuopt (probe OK, via the stub)",
                     "does not execute solver engine 'cuopt'");
        ::unsetenv("PF_CUOPT_LIB");
    }
#else
    std::cout << "     (accepting branch SKIPPED: configure with -DPF_BUILD_TEST_TOOLS=ON"
                 " to pin it)\n";
#endif

    std::cout << "-- 8. kind gpu -- CONDITIONAL at E3\n";
    {
        // BRANCH 1 of 2: the probe fails -> the GPU note stands.
        ::setenv("PF_CUOPT_FORCE_UNAVAILABLE", "1", 1);
        pf_ProblemDefinition problem = makeFlatPrice();
        problem.problemId = "refusal_kind_gpu";
        problem.nodes.at("vehicle_1").services.at(pf_ServiceRole::PriceSubproblem)
            .solver.kind = pf_SolverKind::Gpu;
        expectNote(problem, "kind gpu (probe FAILING)", "does not execute GPU solvers");
        ::unsetenv("PF_CUOPT_FORCE_UNAVAILABLE");
    }

#ifdef PF_CUOPT_STUB_PATH
    {
        // BRANCH 2 of 2: the probe passes -> a GPU document is ACCEPTED.
        //
        // The kind rides on the SAME probe as the engine, because this build's
        // only GPU-capable adapter is cuopt and a `gpu` kind is a request for
        // it by capability rather than by name.
        ::setenv("PF_CUOPT_LIB", PF_CUOPT_STUB_PATH, 1);
        pf_ProblemDefinition problem = makeFlatPrice();
        problem.problemId = "accepted_kind_gpu";
        problem.nodes.at("vehicle_1").services.at(pf_ServiceRole::PriceSubproblem)
            .solver.kind = pf_SolverKind::Gpu;
        expectAccept(problem, "kind gpu (probe OK, via the stub)",
                     "does not execute GPU solvers");
        ::unsetenv("PF_CUOPT_LIB");
    }
#else
    std::cout << "     (accepting branch SKIPPED: configure with -DPF_BUILD_TEST_TOOLS=ON"
                 " to pin it)\n";
#endif
}

// 9. HYBRID DOWNWARD MIXING -- both paradigms below ONE node (ruling D12).
//
//    A per-node hybrid master has no module shape, no solver-manager path and
//    no wire representation. Note that this is the restriction on the DOWNWARD
//    direction only: a mid that is resource-directed upward and price-directed
//    downward is a different question, and entry 1 covers it.
void inventoryHybridDownwardMixing()
{
    std::cout << "-- 9. hybrid downward mixing\n";
    pf_ProblemDefinition problem = makeFlatPrice();
    problem.problemId = "refusal_hybrid_downward";

    problem.models.emplace(
        "robot_model",
        makeModel("robot_model", "var x real >= 0;\nminimize rc: x;\nsubto n: x >= 0;\n"));

    pf_ProblemNodeSpec robot = makeNode("robot_r1", pf_ProblemNodeRole::Subproblem, 1U);
    robot.services.emplace(
        pf_ServiceRole::ResourceSubproblem,
        makeService(pf_ServiceRole::ResourceSubproblem, "robot_model", 10048U));
    problem.nodes.emplace(robot.id, robot);

    // The root already has a PRICE-directed child; this second one is
    // RESOURCE-directed. One node, two downward paradigms.
    problem.nodes.at("fleet").services.emplace(
        pf_ServiceRole::ResourceMaster,
        makeService(pf_ServiceRole::ResourceMaster, "rmp_master", 1038U));

    pf_ProblemBoundarySpec down = makeBoundary("fleet_to_robot_r1", "fleet", "robot_r1");
    down.paradigm = pf_DecompositionParadigm::ResourceDirected;
    down.binding = pf_DecompositionBinding::Benders;
    problem.boundaries.emplace(down.id, down);

    expectValidationRefusal(problem, "hybrid downward mixing",
                            "topology.mixed_downward_paradigms");
}

// 10. returnScopes NAMING A NON-MASTER. "overall" is the root; any other entry
//     must name a declared node carrying a master-side service role. A leaf
//     holds no results envelope of its own, so scoping one to it would be a
//     request nothing could ever satisfy.
void inventoryReturnScopeNonMaster()
{
    std::cout << "-- 10. returnScopes naming a non-master\n";
    pf_ProblemDefinition problem = makeFlatPrice();
    problem.problemId = "refusal_scope_non_master";
    problem.execution.results.returnScopes = { "overall", "vehicle_1" };
    expectValidationRefusal(problem, "returnScopes naming a non-master",
                            "results.scope_not_master");
}

// 11. PRICE-OVER-RESOURCE MID WITH A NONZERO pf_theta OBJECTIVE.
//
//     THE CONTROL COMES FIRST, and it is the half that makes this a test of
//     the rule rather than of the shape: the identical tree with a
//     pure-feasibility mid master must BUILD and carry no note at all. Without
//     it, a build that refused every factory shape for an unrelated reason
//     would pass the rejection half and look correct.
void inventoryRecourseCostPromotion()
{
    std::cout << "-- 11. price-over-resource mid with a nonzero pf_theta objective\n";

    {
        // ACCEPT: pure feasibility. This is the shape pf005x runs.
        pf_ProblemGraph graph;
        pf_ProblemGraph_Builder builder;
        pf_ProblemInput_Report report;
        const pf_ProblemDefinition problem = makeFactoryShape(pureFeasibilityMidMaster());
        const pf_Status status = builder.build(problem, makeOptions(), graph, report);
        check(status.ok(),
              "recourse cost: the PURE-FEASIBILITY factory shape builds (" + report.toText() + ")");
        if (status.ok())
        {
            check(graph.compatibleWithCurrentRuntime,
                  "recourse cost: the pure-feasibility factory shape is EXECUTABLE");
        }
    }

    {
        // REJECT: the epigraph is charged. One token differs in one model.
        pf_ProblemDefinition problem = makeFactoryShape(chargedRecourseMidMaster());
        problem.problemId = "refusal_recourse_cost";
        expectBuildRefusal(problem, "recourse-cost promotion",
                           "boundary.recourse_cost_not_supported");
    }
}

// 12. A NESTED-RESOURCE TREE -- Benders over Benders. **CONDITIONAL**, and the
//     condition is the point of the entry.
//
//     A FLAT NOTE would rest on the ground that "nothing here relays an
//     allocation through an intermediate resource node, and a cut coming back
//     would be derived against a model the master never saw". For ONE shape
//     both halves of that sentence are false: a mid holds a
//     RESOURCE_ALLOCATION reader and a RESOURCE_RESPONSE writer of its own, and
//     what it sends up is built from the row duals of its OWN converged Benders
//     master -- a valid global underestimator of its whole value function,
//     measured tight at every allocation in pf_BendersCertificate_Tests and
//     driven end to end to the monolith optimum by the d3-boben-clp-clp fixture.
//
//     SO THE ENTRY IS BOTH BRANCHES, PINNED TOGETHER. What separates them
//     is midCertifiesToResourceParent() in pf_ProblemGraph_Builder.cpp, and the
//     three cases below name three of its conditions:
//
//       12a  the mid's epigraph carries NO objective cost -> REFUSED. This is
//            the epigraph-cost rule INVERTING with the parent's method. Under a PRICE
//            parent a costed epigraph is refused (entry 1, and Z46); under a
//            RESOURCE parent an UNCOSTED one is, because the mid's native
//            objective IS the recourse its parent's epigraph stands for, and a
//            zero coefficient would make the certificate under-report it.
//       12b  costed epigraph, `clp` at the mid's resource master -> ACCEPTED.
//       12c  the same document with `cbc` there -> REFUSED. The container is
//            always Clp, but only the `clp` binding solves it IN PLACE; every
//            other engine solves a copy and leaves no duals on the object the
//            certificate is read from.
//
//     WHAT THIS ENTRY DELIBERATELY DOES NOT TEST IS INTEGRALITY, the condition
//     the whole shape's soundness rests on. It is not knowable at this layer --
//     the builder holds model TEXT, and integrality lives in the compiled MPS.
//     It is refused at the two layers that can read the compiled flags: Z44
//     `zimpl.integer_recourse_column` at `--deep` (measured on the
//     d3-boben-int fixture, which names its four integer columns), and
//     pf_BendersMaster::canCertify() at runtime, which is AUTHORITATIVE and is
//     asked before any campaign. pf_BendersCertificate_Tests T3 asserts
//     canCertify() is false for that master, and T5 measures what the refusal
//     withholds: a parent fed those multipliers reports 2.5 as `optimal`
//     against the model's true 4.0.
void inventoryNestedResourceTree()
{
    std::cout << "-- 12a. nested-RESOURCE tree, epigraph NOT costed -- REFUSED\n";
    pf_ProblemDefinition problem = makeFactoryShape(pureFeasibilityMidMaster());
    problem.problemId = "refusal_nested_resource";

    // Make the boundary ABOVE the mid resource-directed too, so the mid is a
    // resource child of a resource master -- and promote the leaf to a mid so
    // the resource boundary's child is not a leaf either.
    pf_ProblemBoundarySpec& above = problem.boundaries.at("plant_to_line_m");
    above.paradigm = pf_DecompositionParadigm::ResourceDirected;
    above.binding = pf_DecompositionBinding::Benders;

    pf_ProblemNodeSpec& plant = problem.nodes.at("plant");
    plant.services.clear();
    plant.services.emplace(
        pf_ServiceRole::ResourceMaster,
        makeService(pf_ServiceRole::ResourceMaster, "root_master", 1038U));

    pf_ProblemNodeSpec& mid = problem.nodes.at("line_m");
    mid.services.clear();
    mid.services.emplace(
        pf_ServiceRole::ResourceSubproblem,
        makeService(pf_ServiceRole::ResourceSubproblem, "sub_model", 1048U));
    mid.services.emplace(
        pf_ServiceRole::ResourceMaster,
        makeService(pf_ServiceRole::ResourceMaster, "mid_master", 1048U));

    expectNote(problem, "nested-resource tree, uncosted epigraph",
               "The current OverallProblem listener implements only price-directed");

    // 12b -- THE ACCEPTED BRANCH. The same topology, with the ONE model
    // difference the predicate turns on (chargedRecourseMidMaster() is
    // pureFeasibilityMidMaster() plus `+ pf_theta` in the objective) and `clp`
    // bound at the mid's resource master.
    std::cout << "-- 12b. nested-RESOURCE tree, epigraph costed + clp -- ACCEPTED\n";
    pf_ProblemDefinition admitted = makeFactoryShape(chargedRecourseMidMaster());
    admitted.problemId = "accepted_nested_resource";

    pf_ProblemBoundarySpec& admittedAbove = admitted.boundaries.at("plant_to_line_m");
    admittedAbove.paradigm = pf_DecompositionParadigm::ResourceDirected;
    admittedAbove.binding = pf_DecompositionBinding::Benders;

    pf_ProblemNodeSpec& admittedPlant = admitted.nodes.at("plant");
    admittedPlant.services.clear();
    admittedPlant.services.emplace(
        pf_ServiceRole::ResourceMaster,
        makeService(pf_ServiceRole::ResourceMaster, "root_master", 1038U));

    pf_ProblemNodeSpec& admittedMid = admitted.nodes.at("line_m");
    admittedMid.services.clear();
    admittedMid.services.emplace(
        pf_ServiceRole::ResourceSubproblem,
        makeService(pf_ServiceRole::ResourceSubproblem, "sub_model", 1048U));

    // THE BINDING IS STATED, not defaulted: defaultSolverEngineFor() gives a
    // resource master `cbc`, and 12c below is that default left in place.
    pf_ProblemServiceBindingSpec admittedMidMaster =
        makeService(pf_ServiceRole::ResourceMaster, "mid_master", 1048U);
    admittedMidMaster.solver.engine = pf_SolverEngine::Clp;
    admittedMid.services.emplace(pf_ServiceRole::ResourceMaster, admittedMidMaster);

    expectAccept(admitted, "nested-resource tree, costed epigraph + clp",
                 "The current OverallProblem listener implements only price-directed");

    // 12c -- THE SAME DOCUMENT, cbc at the mid. One field.
    std::cout << "-- 12c. nested-RESOURCE tree, epigraph costed + cbc -- REFUSED\n";
    pf_ProblemDefinition wrongEngine = admitted;
    wrongEngine.problemId = "refusal_nested_resource_cbc";
    wrongEngine.nodes.at("line_m").services.at(pf_ServiceRole::ResourceMaster)
        .solver.engine = pf_SolverEngine::Cbc;

    expectNote(wrongEngine, "nested-resource tree, costed epigraph + cbc",
               "The current OverallProblem listener implements only price-directed");
}

} // namespace

int main()
{
    std::cout << "pf_RefusalInventory_Tests -- what this build honestly declines\n";

    inventoryResourceOverPriceMid();
    inventoryUnexecutedBindings();
    inventoryIntegerRecourse();
    inventorySubstituteOnResourceChild();
    inventoryEnginesAndKinds();
    inventoryHybridDownwardMixing();
    inventoryReturnScopeNonMaster();
    inventoryRecourseCostPromotion();
    inventoryNestedResourceTree();

    std::cout << "----\n";
    if (g_Failures != 0)
    {
        std::cout << "FAIL  pf_RefusalInventory_Tests: " << g_Failures
                  << " of " << g_Checks << " check(s) failed\n";
        return EXIT_FAILURE;
    }
    std::cout << "PASS  pf_RefusalInventory_Tests: " << g_Checks << " check(s)\n";
    return EXIT_SUCCESS;
}
