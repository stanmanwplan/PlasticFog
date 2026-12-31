//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// Unit tests for role-aware verb attachment in pf_ProblemGraph_Builder
// (design memo docs/design/generalized_verb_attachment.md).
//
// WHAT THIS EXISTS TO CATCH. An attachCommands() that attached cmd_SETUP AND
// cmd_SOLVE to every module it built would send a subproblem module to its
// service carrying an order to solve. Under Dantzig-Wolfe a subproblem solves
// in RESPONSE TO PRICES: told to solve before any reduced costs exist, it
// reports state.invalid, parks in st_RUNNING_SOLVER, and then rejects the
// genuine ev_reduced_costs_received when the prices do arrive. Every block goes
// unanswered and the submitting application times out (exit 3).
//
// The end-to-end proof is tests/e2e/run_generalized.sh; this file is the fast
// one, and it asserts the TABLE rather than a symptom:
//
//   PriceMaster        -> { cmd_SETUP, cmd_SOLVE }   RT/CID on the cmd_SOLVE
//   ResourceMaster     -> { cmd_SETUP, cmd_SOLVE }   RT/CID on the cmd_SOLVE
//   PriceSubproblem    -> { cmd_SETUP }              no options
//   ResourceSubproblem -> { cmd_SETUP }              no options
//
// with one exception: a MASTER role on a MID node gets
// { cmd_SETUP } alone, and its RT/CID ride that cmd_SETUP. A mid is driven by
// prices on both faces -- see testMidNodePair() for why an unasked campaign at
// a mid is not merely wasteful but wrong.
//
// Definitions are built in memory rather than read from examples/: the schema
// codec resolves model and data SOURCE FILES relative to a source root, and
// this test is about verbs, not about file resolution. Building the structs
// directly also lets the nested case be constructed exactly, which is what
// makes the mid-node assertion a real check instead of a restatement.
//
// The dangling-temporary rule from docs/design/pf_commands_ownership.md
// section 3d applies here too and is obeyed throughout: getCommands() returns
// a pf_Commands BY VALUE that owns its clones, so the container is bound to a
// named local before any view is taken from it. Taking the view off the
// temporary would leave every pointer dangling before first use.

#include "pf_Command.h"
#include "pf_Commands.h"
#include "pf_ProblemGraph_Builder.h"
#include "pf_Rmp_Module.h"
#include "pf_Subprob_Module.h"

#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <map>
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
}

const char* verbName(int command)
{
    switch (command)
    {
        case pfCmd_ns::cmd_SETUP: return "cmd_SETUP";
        case pfCmd_ns::cmd_SOLVE: return "cmd_SOLVE";
        default:                  return "other";
    }
}

std::string join(const std::vector<std::string>& items)
{
    std::string text = "{";
    for (std::size_t index = 0U; index < items.size(); ++index)
    {
        if (index != 0U) text += ", ";
        text += items[index];
    }
    return text + "}";
}

// The verb set a module carries, in attachment order. Bound to a named
// pf_Commands first -- see the header note on section 3d.
template <typename Module>
std::vector<std::string> verbsOf(Module& module)
{
    pf_Commands commands = module.getCommands();
    const std::vector<pf_Command*> view = commands.getCommands();
    std::vector<std::string> verbs;
    for (pf_Command* command_ptr : view)
    {
        if (!command_ptr) continue;
        verbs.push_back(verbName(command_ptr->getCmd()));
    }
    return verbs;
}

// Every option on every command the module carries, flattened to "key=value".
template <typename Module>
std::vector<std::string> optionsOf(Module& module)
{
    pf_Commands commands = module.getCommands();
    const std::vector<pf_Command*> view = commands.getCommands();
    std::vector<std::string> options;
    for (pf_Command* command_ptr : view)
    {
        if (!command_ptr) continue;
        const pfCmd_ns::opts entries = command_ptr->getCmdOptions();
        for (const auto& entry : entries)
        {
            options.push_back(std::string(entry.first) + "=" + std::string(entry.second));
        }
    }
    std::sort(options.begin(), options.end());
    return options;
}

template <typename Module>
void expectVerbs(
    Module* module,
    const std::string& label,
    const std::vector<std::string>& expected)
{
    if (!module)
    {
        check(false, label + ": module was not built");
        return;
    }
    const std::vector<std::string> actual = verbsOf(*module);
    const bool matched = actual == expected;
    check(matched, label + ": verbs are " + join(actual) + ", expected " + join(expected));
    if (matched)
    {
        std::cout << "ok    " << label << " -> " << join(actual) << "\n";
    }
}

//--------------------------------------------------------------------------
// Definition builders
//--------------------------------------------------------------------------

pf_ProblemServiceBindingSpec makeService(
    pf_ServiceRole role,
    const std::string& modelRef,
    std::uint64_t explicitServiceId)
{
    pf_ProblemServiceBindingSpec service;
    service.role = role;
    service.modelRef = modelRef;
    // The struct's own default engine cannot be role-aware; the codec seeds it
    // per role on the way in, and a hand-built binding must do the same or it
    // stamps DIP onto a subproblem module.
    service.solver.engine = pf_ProblemInput::defaultSolverEngineFor(role);
    // Explicit placement keeps the test independent of the Register service:
    // the builder's query arm needs resolvedPlacements supplied by the caller,
    // and that resolution is not what is under test here.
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

// The flat shape the runbook's problem describes, and the one pf002g runs:
// one root price master, three leaf price subproblems, three boundaries.
pf_ProblemDefinition makeFlatProblem()
{
    pf_ProblemDefinition problem;
    problem.problemId = "verb_attachment_flat";
    problem.version = "1.0.0";
    problem.rootNodeId = "fleet";
    problem.models.emplace("rmp_master", makeModel("rmp_master", "# rmp"));
    problem.models.emplace("subproblem_model", makeModel("subproblem_model", "# sub"));

    pf_ProblemNodeSpec fleet;
    fleet.id = "fleet";
    fleet.role = pf_ProblemNodeRole::Master;
    fleet.level = 0U;
    fleet.services.emplace(
        pf_ServiceRole::PriceMaster,
        makeService(pf_ServiceRole::PriceMaster, "rmp_master", 1038U));
    problem.nodes.emplace(fleet.id, fleet);

    const std::uint64_t subproblemServiceIds[3] = { 10038U, 10048U, 10058U };
    for (int index = 0; index < 3; ++index)
    {
        pf_ProblemNodeSpec vehicle;
        vehicle.id = "vehicle_" + std::to_string(index + 1);
        vehicle.role = pf_ProblemNodeRole::Subproblem;
        vehicle.level = 1U;
        vehicle.services.emplace(
            pf_ServiceRole::PriceSubproblem,
            makeService(
                pf_ServiceRole::PriceSubproblem,
                "subproblem_model",
                subproblemServiceIds[index]));
        problem.nodes.emplace(vehicle.id, vehicle);
        problem.boundaries.emplace(
            "fleet_to_" + vehicle.id,
            makeBoundary("fleet_to_" + vehicle.id, "fleet", vehicle.id));
    }
    return problem;
}

// The nested shape: plant -> line_a (Mid) -> cell_1. line_a carries BOTH a
// PriceSubproblem binding (it is the plant's child) and a PriceMaster binding
// (it is cell_1's master), so the builder creates two modules for it and each
// must resolve under its own role.
//
// Both of line_a's halves are placed on the SAME service id, which the v1 mid
// rule requires: one process holds the inner model that the master half prices
// over and the subproblem half reports on. The two modules are still distinct
// -- that is what this file asserts -- they are simply co-located.
pf_ProblemDefinition makeNestedProblem()
{
    pf_ProblemDefinition problem;
    problem.problemId = "verb_attachment_nested";
    problem.version = "1.0.0";
    problem.rootNodeId = "plant";
    problem.models.emplace("master_model", makeModel("master_model", "# master"));
    problem.models.emplace("sub_model", makeModel("sub_model", "# sub"));

    pf_ProblemNodeSpec plant;
    plant.id = "plant";
    plant.role = pf_ProblemNodeRole::Master;
    plant.level = 0U;
    plant.services.emplace(
        pf_ServiceRole::PriceMaster,
        makeService(pf_ServiceRole::PriceMaster, "master_model", 2001U));
    problem.nodes.emplace(plant.id, plant);

    pf_ProblemNodeSpec lineA;
    lineA.id = "line_a";
    lineA.role = pf_ProblemNodeRole::Mid;
    lineA.level = 1U;
    lineA.services.emplace(
        pf_ServiceRole::PriceSubproblem,
        makeService(pf_ServiceRole::PriceSubproblem, "sub_model", 2002U));
    lineA.services.emplace(
        pf_ServiceRole::PriceMaster,
        makeService(pf_ServiceRole::PriceMaster, "master_model", 2002U));
    problem.nodes.emplace(lineA.id, lineA);

    pf_ProblemNodeSpec cell;
    cell.id = "cell_1";
    cell.role = pf_ProblemNodeRole::Subproblem;
    cell.level = 2U;
    cell.services.emplace(
        pf_ServiceRole::PriceSubproblem,
        makeService(pf_ServiceRole::PriceSubproblem, "sub_model", 2004U));
    problem.nodes.emplace(cell.id, cell);

    problem.boundaries.emplace(
        "plant_to_line_a", makeBoundary("plant_to_line_a", "plant", "line_a"));
    problem.boundaries.emplace(
        "line_a_to_cell_1", makeBoundary("line_a_to_cell_1", "line_a", "cell_1"));
    return problem;
}

pf_ProblemGraph_BuildOptions makeOptions()
{
    pf_ProblemGraph_BuildOptions options;
    options.attachSetupAndSolveCommands = true;
    options.requireResolvedPlacements = true;
    options.serializeGraph = false;
    options.correlationId = "verb_attachment@r0.deadbeefcafe-1012.1";
    options.returnToServiceId = 1012U;
    return options;
}

bool build(
    const pf_ProblemDefinition& problem,
    const pf_ProblemGraph_BuildOptions& options,
    pf_ProblemGraph& graph)
{
    pf_ProblemGraph_Builder builder;
    pf_ProblemInput_Report report;
    const pf_Status status = builder.build(problem, options, graph, report);
    if (!status.ok())
    {
        std::cout << "FAIL  build failed: " << report.toText() << "\n";
        g_Failures++;
    }
    g_Checks++;
    return status.ok();
}

//--------------------------------------------------------------------------
// Cases
//--------------------------------------------------------------------------

// Case 1 -- the flat runbook shape: master gets both verbs, every subproblem
// gets cmd_SETUP alone.
void testFlatTopology()
{
    std::cout << "-- flat topology (1 price master + 3 price subproblems)\n";
    const pf_ProblemDefinition problem = makeFlatProblem();
    pf_ProblemGraph graph;
    if (!build(problem, makeOptions(), graph)) return;

    check(graph.rmpModules.size() == 1U,
          "flat: exactly one master module was built (got " +
          std::to_string(graph.rmpModules.size()) + ")");
    check(graph.subproblemModules.size() == 3U,
          "flat: exactly three subproblem modules were built (got " +
          std::to_string(graph.subproblemModules.size()) + ")");

    const std::vector<std::string> masterVerbs = { "cmd_SETUP", "cmd_SOLVE" };
    const std::vector<std::string> subproblemVerbs = { "cmd_SETUP" };

    expectVerbs(
        graph.masterByServiceKey.count(
            pf_ProblemGraph_Builder::placementKey("fleet", pf_ServiceRole::PriceMaster))
            ? graph.masterByServiceKey.at(
                  pf_ProblemGraph_Builder::placementKey("fleet", pf_ServiceRole::PriceMaster))
            : nullptr,
        "flat fleet/priceMaster",
        masterVerbs);

    for (int index = 1; index <= 3; ++index)
    {
        const std::string node = "vehicle_" + std::to_string(index);
        const std::string key =
            pf_ProblemGraph_Builder::placementKey(node, pf_ServiceRole::PriceSubproblem);
        expectVerbs(
            graph.subproblemByServiceKey.count(key)
                ? graph.subproblemByServiceKey.at(key)
                : nullptr,
            "flat " + node + "/priceSubproblem",
            subproblemVerbs);
    }

    // The graph's own command owners must match what is attached: two for the
    // master, one per subproblem. A mismatch here means a command is attached
    // to a module without the graph adopting it (a leak) or adopted without
    // being attached (a stray).
    check(graph.commands.size() == 5U,
          "flat: pf_ProblemGraph owns 5 commands (2 master + 3 subproblem), got " +
          std::to_string(graph.commands.size()));
}

// Case 2 -- RT and CID travel only where a cmd_SOLVE does.
//
// They are read exclusively from the RMP module's command set
// (pf_RmpService_Solver_Manager::publishOverallResults() ->
// pf_Results_FindReturnTo() in pf_Results_Gateway.cpp), so a subproblem
// carrying either would be carrying an option nothing reads -- and on a
// cmd_SOLVE it would actively break the solve.
void testResultOptionsAreMasterOnly()
{
    std::cout << "-- RT/CID placement\n";
    const pf_ProblemDefinition problem = makeFlatProblem();
    pf_ProblemGraph graph;
    if (!build(problem, makeOptions(), graph)) return;

    pf_Rmp_Module* master = graph.masterByServiceKey.at(
        pf_ProblemGraph_Builder::placementKey("fleet", pf_ServiceRole::PriceMaster));
    const std::vector<std::string> masterOptions = optionsOf(*master);
    const std::vector<std::string> expected = {
        "CID=verb_attachment@r0.deadbeefcafe-1012.1",
        "RT=1012"
    };
    check(masterOptions == expected,
          "RT/CID: the master carries " + join(masterOptions) + ", expected " + join(expected));

    for (int index = 1; index <= 3; ++index)
    {
        const std::string node = "vehicle_" + std::to_string(index);
        pf_Subprob_Module* subproblem = graph.subproblemByServiceKey.at(
            pf_ProblemGraph_Builder::placementKey(node, pf_ServiceRole::PriceSubproblem));
        const std::vector<std::string> options = optionsOf(*subproblem);
        check(options.empty(),
              "RT/CID: " + node + " carries no command options (got " + join(options) + ")");
    }
}

template <typename Module>
std::string attributeOf(Module& module, const std::string& name)
{
    const std::vector<std::pair<std::string, std::string>> attributes = module.getAttributes();
    for (const auto& entry : attributes)
    {
        if (entry.first == name) return entry.second;
    }
    return std::string("<absent>");
}

bool graphHasNote(const pf_ProblemGraph& graph, const std::string& fragment)
{
    for (const std::string& note : graph.runtimeCompatibilityNotes)
    {
        if (note.find(fragment) != std::string::npos) return true;
    }
    return false;
}

// Case 3 -- the mid-node pair, constructed directly.
//
// line_a is a Mid node with one module per role. The builder additionally
// couples the two (setIsSubprob(true) on the master half), so this case also
// pins that the coupling does not disturb either verb set.
void testMidNodePair()
{
    std::cout << "-- nested topology (mid node carrying both roles)\n";
    const pf_ProblemDefinition problem = makeNestedProblem();
    pf_ProblemGraph graph;
    if (!build(problem, makeOptions(), graph)) return;

    const std::string midMasterKey =
        pf_ProblemGraph_Builder::placementKey("line_a", pf_ServiceRole::PriceMaster);
    const std::string midSubproblemKey =
        pf_ProblemGraph_Builder::placementKey("line_a", pf_ServiceRole::PriceSubproblem);

    check(graph.masterByServiceKey.count(midMasterKey) == 1U,
          "nested: line_a's master half was built");
    check(graph.subproblemByServiceKey.count(midSubproblemKey) == 1U,
          "nested: line_a's subproblem half was built");
    if (graph.masterByServiceKey.count(midMasterKey) != 1U ||
        graph.subproblemByServiceKey.count(midSubproblemKey) != 1U)
    {
        return;
    }

    pf_Rmp_Module* midMaster = graph.masterByServiceKey.at(midMasterKey);
    pf_Subprob_Module* midSubproblem = graph.subproblemByServiceKey.at(midSubproblemKey);

    check(midMaster->getIsSubprob(),
          "nested: line_a's master half is flagged as the nested-RMP seam");

    // NEITHER HALF OF A MID CARRIES cmd_SOLVE. A mid is driven by prices
    // on both faces: its inner campaign exists only to answer the column its
    // parent asked for. A cmd_SOLVE on the master half would start an unasked
    // campaign at cmd_SETUP time -- against the mid's own native objective,
    // which is the wrong objective for pricing -- and, because masters are
    // published deepest-first, that campaign would still be in flight when the
    // parent's first reduced costs arrived.
    expectVerbs(midMaster, "nested line_a/priceMaster", { "cmd_SETUP" });
    expectVerbs(midSubproblem, "nested line_a/priceSubproblem", { "cmd_SETUP" });
    expectVerbs(
        graph.masterByServiceKey.at(
            pf_ProblemGraph_Builder::placementKey("plant", pf_ServiceRole::PriceMaster)),
        "nested plant/priceMaster",
        { "cmd_SETUP", "cmd_SOLVE" });
    expectVerbs(
        graph.subproblemByServiceKey.at(
            pf_ProblemGraph_Builder::placementKey("cell_1", pf_ServiceRole::PriceSubproblem)),
        "nested cell_1/priceSubproblem",
        { "cmd_SETUP" });

    // 1 root master x 2 verbs + 1 mid master x 1 verb + 2 subproblems x 1 verb.
    check(graph.commands.size() == 5U,
          "nested: pf_ProblemGraph owns 5 commands, got " +
          std::to_string(graph.commands.size()));

    // The sub half is marked so the distribution pass can tell it from a leaf:
    // it is carried by its master half's RMP_MODULE and is never published on
    // its own.
    check(attributeOf(*midSubproblem, "pf.mid_sub_half") == "1",
          "nested: line_a's subproblem half is marked pf.mid_sub_half");

    // The inner-campaign policy reaches the runtime on the master half, which
    // is the half that runs the campaign.  makeNestedProblem leaves
    // execution.innerSolvePolicy at its "converged" default, so that is the
    // value that must land; the bound attribute belongs only to
    // bounded_iterations and must be absent here.
    check(attributeOf(*midMaster, "pf.inner_solve_policy") == "converged",
          "nested: line_a's master half carries the default inner solve policy");
    check(attributeOf(*midMaster, "pf.inner_iteration_bound") == "<absent>",
          "nested: a converged policy stamps no iteration bound");

    // THE UPWARD INTERFACE reaches the runtime on the same half and by
    // the same route as the policy above, because it governs the same campaign:
    // it is the set of columns the mid's reply to its parent may name. Here it
    // is ABSENT, and correctly so -- makeNestedProblem's models are the
    // placeholders "# master" and "# sub", which declare no variable, so the
    // closure rule's interface set is empty and an empty set is spelled as
    // absence (pf_GraphMap cannot round-trip an empty attribute value).
    // testMidInterfaceClosure() below stamps a real one.
    check(attributeOf(*midMaster, "pf.upward_interface_symbols") == "<absent>",
          "nested: a mid whose parent declares no variable carries no upward interface");

    // Not on the sub half, and not on a leaf.  Only the half that runs an
    // inner campaign carries the policy that governs one.
    check(attributeOf(*midSubproblem, "pf.inner_solve_policy") == "<absent>",
          "nested: the sub half carries no inner solve policy");
    check(attributeOf(*midSubproblem, "pf.upward_interface_symbols") == "<absent>",
          "nested: the sub half carries no upward interface");
    {
        const std::string leafKey =
            pf_ProblemGraph_Builder::placementKey("cell_1", pf_ServiceRole::PriceSubproblem);
        if (graph.subproblemByServiceKey.count(leafKey) == 1U)
        {
            check(attributeOf(*graph.subproblemByServiceKey.at(leafKey),
                              "pf.inner_solve_policy") == "<absent>",
                  "nested: a leaf subproblem carries no inner solve policy");
            check(attributeOf(*graph.subproblemByServiceKey.at(leafKey),
                              "pf.upward_interface_symbols") == "<absent>",
                  "nested: a leaf subproblem carries no upward interface");
        }
    }

    // And the bounded case does stamp the bound, from the same document field.
    {
        pf_ProblemDefinition bounded = makeNestedProblem();
        bounded.execution.innerSolvePolicy = "bounded_iterations";
        bounded.execution.innerIterationBound = 3U;
        pf_ProblemGraph boundedGraph;
        if (build(bounded, makeOptions(), boundedGraph) &&
            boundedGraph.masterByServiceKey.count(midMasterKey) == 1U)
        {
            pf_Rmp_Module* boundedMaster =
                boundedGraph.masterByServiceKey.at(midMasterKey);
            check(attributeOf(*boundedMaster, "pf.inner_solve_policy") ==
                      "bounded_iterations",
                  "nested: a bounded policy is stamped verbatim");
            check(attributeOf(*boundedMaster, "pf.inner_iteration_bound") == "3",
                  "nested: a bounded policy stamps its iteration bound");
        }
        else
        {
            check(false, "nested: the bounded-policy variant built");
        }
    }

    // THE GATE: a nested topology carries no mid-runtime note. The RMP service
    // creates the mid's upward face, runs a second state machine on the frozen
    // CSV's Subprob table and answers its parent with a column from a real
    // inner campaign, so a mid whose only exotic feature IS the nesting is
    // executable and carries NO note at all. The solver and returnScopes
    // defaults contribute none, which is what makes the count assertion below
    // sharp: a single note reappearing here is a regression, whatever it says.
    //
    // The end-to-end proof is tests/e2e/run_nested.sh reaching the 5.0 oracle
    // on a five-node nested constellation, three consecutive runs
    // byte-identical -- not this file.
    check(graph.compatibleWithCurrentRuntime,
          "nested: a mid topology is executable by the current runtime");
    check(!graphHasNote(graph, "mid-node runtime is not yet implemented"),
          "nested: the mid-node runtime note is retired");
    check(graph.runtimeCompatibilityNotes.empty(),
          "nested: no note stands against a purely nested topology (got " +
          std::to_string(graph.runtimeCompatibilityNotes.size()) + ")");
}

// Case 3b -- the interface-closure rule.
//
// The reconciliation ruling says a mid's inner model at runtime is compiled
// from the mid's MASTER-HALF source alone; the parent's stub of the mid is
// never spliced in. That is only safe if the two agree on the interface names,
// and the builder is where that agreement is checkable before anything runs.
//
// The two cases below differ by ONE renamed declaration, which is the failure
// this rule exists for: an author who renames the mid's interface variable
// gets a build-time refusal naming the missing name instead of a constellation
// that prices the wrong question and returns a plausible column.
void testMidInterfaceClosure()
{
    std::cout << "-- mid interface closure\n";

    // The root declares the interface columns the parent will price. The mid's
    // sub half adds nothing of its own, exactly as pf003m's Sub_01.zpl does.
    const std::string rootSource =
        "var PICK[choices] binary;\n"
        "minimize total_cost: sum <s,c> in choices: PICK[s,c];\n"
        "#@begin_constraints\n"
        "subto rmp_001: sum <s,c> in choices: PICK[s,c] <= 1;\n"
        "#@end_constraints\n"
        "include \"Sub_01.zpl\";\n";
    const std::string subSource =
        "subto sub000_001: forall <s> in subprob_ids do sum <s,c> in choices: PICK[s,c] == 1;\n";

    // ACCEPT: the mid's master half declares PICK itself, plus its own inner
    // columns. This is pf003m's shape.
    {
        pf_ProblemDefinition problem = makeNestedProblem();
        problem.problemId = "verb_attachment_closure_ok";
        problem.models.at("master_model").source.inlineText = rootSource;
        problem.models.at("master_model").source.resolvedContent = rootSource;
        problem.models.at("sub_model").source.inlineText = subSource;
        problem.models.at("sub_model").source.resolvedContent = subSource;

        const std::string midSource =
            "var PICK[mid_options] binary;\n"
            "var CPICK[inner_choices] binary;\n"
            "minimize mid_inner: sum <s,c> in inner_choices: CPICK[s,c];\n";
        pf_ProblemModelSpec midModel = makeModel("mid_master_model", midSource);
        problem.models.emplace("mid_master_model", midModel);
        problem.nodes.at("line_a").services.at(pf_ServiceRole::PriceMaster).modelRef =
            "mid_master_model";

        pf_ProblemGraph graph;
        pf_ProblemGraph_Builder builder;
        pf_ProblemInput_Report report;
        const pf_Status status = builder.build(problem, makeOptions(), graph, report);
        check(status.ok(),
              "closure: a mid whose master half declares the interface builds (" +
              report.toText() + ")");

        // AND THE VALIDATED SET IS CARRIED, not discarded. The rule
        // above computes the parent's declared interface symbols in order to
        // check the mid declares them; the runtime needs the very same set to
        // key its upward reply on, and a resource-directed mid has no other way
        // to recover it (it runs no genBlockFile, so it has no structural
        // interface set of its own). Without the stamp the mid would reply on
        // its DOWNWARD coupling names, the parent could map none of them and
        // would discard every column the mid sent.
        const std::string midMasterKey =
            pf_ProblemGraph_Builder::placementKey("line_a", pf_ServiceRole::PriceMaster);
        if (graph.masterByServiceKey.count(midMasterKey) == 1U)
        {
            check(attributeOf(*graph.masterByServiceKey.at(midMasterKey),
                              "pf.upward_interface_symbols") == "PICK",
                  "closure: the validated interface set is stamped on the master half");
        }
        else
        {
            check(false, "closure: line_a's master half was built");
        }
    }

    // REJECT: one renamed interface variable. The master half declares MPICK
    // where the parent's stub declares PICK, so the reduced costs the parent
    // will send name a column the inner model does not have.
    {
        pf_ProblemDefinition problem = makeNestedProblem();
        problem.problemId = "verb_attachment_closure_bad";
        problem.models.at("master_model").source.inlineText = rootSource;
        problem.models.at("master_model").source.resolvedContent = rootSource;
        problem.models.at("sub_model").source.inlineText = subSource;
        problem.models.at("sub_model").source.resolvedContent = subSource;

        const std::string midSource =
            "var MPICK[mid_options] binary;\n"
            "var CPICK[inner_choices] binary;\n"
            "minimize mid_inner: sum <s,c> in inner_choices: CPICK[s,c];\n";
        pf_ProblemModelSpec midModel = makeModel("mid_master_model", midSource);
        problem.models.emplace("mid_master_model", midModel);
        problem.nodes.at("line_a").services.at(pf_ServiceRole::PriceMaster).modelRef =
            "mid_master_model";

        pf_ProblemGraph graph;
        pf_ProblemGraph_Builder builder;
        pf_ProblemInput_Report report;
        const pf_Status status = builder.build(problem, makeOptions(), graph, report);
        g_Checks++;
        check(!status.ok(), "closure: one renamed interface variable is refused");

        const std::string text = report.toText();
        check(text.find("topology.mid_interface_unresolved") != std::string::npos,
              "closure: the refusal carries the topology.mid_interface_unresolved code");
        check(text.find("PICK") != std::string::npos,
              "closure: the refusal names the unresolved variable");
    }

    // A commented-out declaration is not a declaration. Without this the rule
    // would be satisfiable by a comment, which is the one way a source-level
    // name scan can be quietly wrong.
    {
        pf_ProblemDefinition problem = makeNestedProblem();
        problem.problemId = "verb_attachment_closure_comment";
        problem.models.at("master_model").source.inlineText = rootSource;
        problem.models.at("master_model").source.resolvedContent = rootSource;
        problem.models.at("sub_model").source.inlineText = subSource;
        problem.models.at("sub_model").source.resolvedContent = subSource;

        const std::string midSource =
            "# var PICK[mid_options] binary;\n"
            "var CPICK[inner_choices] binary;\n";
        pf_ProblemModelSpec midModel = makeModel("mid_master_model", midSource);
        problem.models.emplace("mid_master_model", midModel);
        problem.nodes.at("line_a").services.at(pf_ServiceRole::PriceMaster).modelRef =
            "mid_master_model";

        pf_ProblemGraph graph;
        pf_ProblemGraph_Builder builder;
        pf_ProblemInput_Report report;
        const pf_Status status = builder.build(problem, makeOptions(), graph, report);
        g_Checks++;
        check(!status.ok(),
              "closure: a commented-out declaration does not satisfy the rule");
    }
}

// Case 3b -- the v1 one-service rule, from the failing side.
//
// The rule exists because a mid's two halves share one inner model. Splitting
// them across services is therefore not a degraded configuration to warn
// about; it is a topology the runtime cannot execute, and the builder refuses
// it rather than projecting something that would silently price the wrong
// thing.
void testMidPlacementMismatchIsRefused()
{
    std::cout << "-- nested topology (mid halves split across services)\n";
    pf_ProblemDefinition problem = makeNestedProblem();

    // Move ONLY the master half; everything else about the definition is the
    // shape that just built successfully above.
    problem.nodes.at("line_a").services.at(pf_ServiceRole::PriceMaster) =
        makeService(pf_ServiceRole::PriceMaster, "master_model", 2003U);

    pf_ProblemGraph graph;
    pf_ProblemInput_Report report;
    pf_ProblemGraph_Builder builder;
    const pf_Status built = builder.build(problem, makeOptions(), graph, report);

    check(!built, "split mid: the build fails");
    check(report.toText().find("graph.mid_placement_mismatch") != std::string::npos,
          "split mid: the failure is diagnosed as graph.mid_placement_mismatch");
}

// Case 4 -- the resource-directed roles resolve on the same axis.
//
// ResourceMaster and ResourceSubproblem are projected onto pf_Rmp_Module and
// pf_Subprob_Module respectively, and the table keys on the SERVICE ROLE, not
// on the module type it lands in, so both must follow their own row.
void testResourceRoles()
{
    std::cout << "-- resource-directed roles\n";
    pf_ProblemDefinition problem = makeFlatProblem();
    problem.problemId = "verb_attachment_resource";

    pf_ProblemNodeSpec& fleet = problem.nodes.at("fleet");
    fleet.services.clear();
    fleet.services.emplace(
        pf_ServiceRole::ResourceMaster,
        makeService(pf_ServiceRole::ResourceMaster, "rmp_master", 1038U));

    for (int index = 1; index <= 3; ++index)
    {
        pf_ProblemNodeSpec& vehicle = problem.nodes.at("vehicle_" + std::to_string(index));
        const std::uint64_t serviceId =
            vehicle.services.at(pf_ServiceRole::PriceSubproblem)
                   .placement.explicitServiceIds.front();
        vehicle.services.clear();
        vehicle.services.emplace(
            pf_ServiceRole::ResourceSubproblem,
            makeService(pf_ServiceRole::ResourceSubproblem, "subproblem_model", serviceId));
    }
    for (auto& boundaryItem : problem.boundaries)
    {
        boundaryItem.second.paradigm = pf_DecompositionParadigm::ResourceDirected;
    }

    pf_ProblemGraph graph;
    if (!build(problem, makeOptions(), graph)) return;

    expectVerbs(
        graph.masterByServiceKey.at(
            pf_ProblemGraph_Builder::placementKey("fleet", pf_ServiceRole::ResourceMaster)),
        "resource fleet/resourceMaster",
        { "cmd_SETUP", "cmd_SOLVE" });
    for (int index = 1; index <= 3; ++index)
    {
        const std::string node = "vehicle_" + std::to_string(index);
        expectVerbs(
            graph.subproblemByServiceKey.at(
                pf_ProblemGraph_Builder::placementKey(node, pf_ServiceRole::ResourceSubproblem)),
            "resource " + node + "/resourceSubproblem",
            { "cmd_SETUP" });
    }
}

// Case 5 -- attachSetupAndSolveCommands=false still suppresses everything.
//
// That is the --dry-run shape. Role awareness must not have turned a global
// off switch into a per-role one.
void testAttachmentDisabled()
{
    std::cout << "-- attachment disabled\n";
    const pf_ProblemDefinition problem = makeFlatProblem();
    pf_ProblemGraph_BuildOptions options = makeOptions();
    options.attachSetupAndSolveCommands = false;

    pf_ProblemGraph graph;
    if (!build(problem, options, graph)) return;

    expectVerbs(
        graph.masterByServiceKey.at(
            pf_ProblemGraph_Builder::placementKey("fleet", pf_ServiceRole::PriceMaster)),
        "disabled fleet/priceMaster",
        {});
    for (int index = 1; index <= 3; ++index)
    {
        const std::string node = "vehicle_" + std::to_string(index);
        expectVerbs(
            graph.subproblemByServiceKey.at(
                pf_ProblemGraph_Builder::placementKey(node, pf_ServiceRole::PriceSubproblem)),
            "disabled " + node + "/priceSubproblem",
            {});
    }
    check(graph.commands.empty(),
          "disabled: pf_ProblemGraph owns no commands, got " +
          std::to_string(graph.commands.size()));
}

// Case 5b -- attachSolveCommand=false is the UPDATE shape.
//
// pf_App --update builds its graph this way: every module keeps the cmd_SETUP
// that adopts it, the master's RT/CID ride on that cmd_SETUP, and no master
// carries a cmd_SOLVE -- an update republishes and does not solve.
void testUpdateShapeSolvesNothing()
{
    std::cout << "-- update shape (attachSolveCommand=false)\n";
    const pf_ProblemDefinition problem = makeFlatProblem();
    pf_ProblemGraph_BuildOptions options = makeOptions();
    options.attachSolveCommand = false;

    pf_ProblemGraph graph;
    if (!build(problem, options, graph)) return;

    pf_Rmp_Module* master = graph.masterByServiceKey.at(
        pf_ProblemGraph_Builder::placementKey("fleet", pf_ServiceRole::PriceMaster));
    expectVerbs(master, "update fleet/priceMaster", { "cmd_SETUP" });
    const std::vector<std::string> expected = {
        "CID=verb_attachment@r0.deadbeefcafe-1012.1",
        "RT=1012"
    };
    check(optionsOf(*master) == expected,
          "update: the master's cmd_SETUP carries " + join(optionsOf(*master)) + ", expected " + join(expected));
    for (int index = 1; index <= 3; ++index)
    {
        const std::string node = "vehicle_" + std::to_string(index);
        expectVerbs(
            graph.subproblemByServiceKey.at(
                pf_ProblemGraph_Builder::placementKey(node, pf_ServiceRole::PriceSubproblem)),
            "update " + node + "/priceSubproblem",
            { "cmd_SETUP" });
    }
}

// Case 6 -- the negative assertion, stated on its own.
//
// Every other case asserts an expected set; this one asserts the absence that
// broke the generalized path, over every subproblem module in both topologies,
// so a future change that reintroduces cmd_SOLVE to a subproblem fails here by
// name rather than as a set mismatch.
void testNoSubproblemEverCarriesSolve()
{
    std::cout << "-- no subproblem carries cmd_SOLVE\n";
    const pf_ProblemDefinition problems[2] = { makeFlatProblem(), makeNestedProblem() };
    const char* labels[2] = { "flat", "nested" };

    for (int which = 0; which < 2; ++which)
    {
        pf_ProblemGraph graph;
        if (!build(problems[which], makeOptions(), graph)) continue;

        for (const auto& entry : graph.subproblemByServiceKey)
        {
            const std::vector<std::string> verbs = verbsOf(*entry.second);
            const bool carriesSolve =
                std::find(verbs.begin(), verbs.end(), "cmd_SOLVE") != verbs.end();
            check(!carriesSolve,
                  std::string(labels[which]) + " " + entry.first +
                  ": a subproblem module carries cmd_SOLVE, which is the defect this "
                  "pass closed -- a subproblem solves in response to prices");
        }
    }
}

//--------------------------------------------------------------------------
// Capability-expansion stamping (D2 solver specification, D4 results scopes).
//
// The builder is where a schema capability becomes something the graph carries.
// These cases assert the ATTRIBUTES and the compatibility notes, which is the
// only externally visible evidence that a definition-level selection survived
// the projection onto the legacy module types.
//--------------------------------------------------------------------------

// Case 7 -- the role default reaches the graph, per role.
void testSolverAttributesAreStamped()
{
    std::cout << "-- solver attribute stamping\n";
    const pf_ProblemDefinition problem = makeFlatProblem();
    pf_ProblemGraph graph;
    if (!build(problem, makeOptions(), graph)) return;

    pf_Rmp_Module* master = graph.masterByServiceKey.at(
        pf_ProblemGraph_Builder::placementKey("fleet", pf_ServiceRole::PriceMaster));
    check(attributeOf(*master, "pf.solver.engine") == "dip",
          "solver: the price master is stamped dip (got " +
          attributeOf(*master, "pf.solver.engine") + ")");
    check(attributeOf(*master, "pf.solver.kind") == "cpu",
          "solver: the price master is stamped cpu");

    for (int index = 1; index <= 3; ++index)
    {
        const std::string node = "vehicle_" + std::to_string(index);
        pf_Subprob_Module* subproblem = graph.subproblemByServiceKey.at(
            pf_ProblemGraph_Builder::placementKey(node, pf_ServiceRole::PriceSubproblem));
        check(attributeOf(*subproblem, "pf.solver.engine") == "symphony",
              "solver: " + node + " is stamped symphony (got " +
              attributeOf(*subproblem, "pf.solver.engine") + ")");
    }

    // A default-solver problem is not made incompatible by its engines: every
    // engine in play is one the services actually link.
    check(!graphHasNote(graph, "solver engine"),
          "solver: a role-default problem adds no engine compatibility note");
    check(!graphHasNote(graph, "GPU solvers"),
          "solver: a CPU problem adds no GPU compatibility note");
}

// Case 8 -- opaque options travel, and the ratchet fires for what the runtime
// cannot execute.
void testSolverOptionsAndRuntimeNotes()
{
    std::cout << "-- solver options and compatibility notes\n";

    // THIS CASE IS DETERMINISTIC. The GPU note is CONDITIONAL, so on a machine
    // with a cuOpt install and a device this document would be ACCEPTED and
    // every assertion below would fail -- for a correct reason, which is the
    // worst kind of flaky test.
    //
    // So the refusing branch is PINNED rather than inherited from the host's
    // hardware. The accepting branch is its own case below: a conditional
    // needs both, and a case that silently depended on the absence of a GPU
    // would be pinning neither.
    ::setenv("PF_CUOPT_FORCE_UNAVAILABLE", "1", 1);

    pf_ProblemDefinition problem = makeFlatProblem();
    problem.problemId = "verb_attachment_solver";

    auto& masterSolver =
        problem.nodes.at("fleet").services.at(pf_ServiceRole::PriceMaster).solver;
    masterSolver.kind = pf_SolverKind::Gpu;
    pf_JsonValue::Object options;
    options.emplace("threads", static_cast<std::uint64_t>(8U));
    options.emplace("emphasis", "optimality");
    masterSolver.options = pf_JsonValue(std::move(options));

    // HIGHS IS LINKED AND EXECUTABLE, and legal at a price subproblem -- the
    // role this case uses -- though refused at a price master, where dip is
    // pinned; so the binding below parses.
    //
    // The GPU kind above is what makes this document incompatible, and the
    // highs engine contributes no note -- so the GPU note carries the flag
    // ALONE, and the two checks below say exactly that: incompatible, and not
    // for this reason.
    problem.nodes.at("vehicle_1").services.at(pf_ServiceRole::PriceSubproblem)
           .solver.engine = pf_SolverEngine::Highs;

    pf_ProblemGraph graph;
    if (!build(problem, makeOptions(), graph)) return;

    pf_Rmp_Module* master = graph.masterByServiceKey.at(
        pf_ProblemGraph_Builder::placementKey("fleet", pf_ServiceRole::PriceMaster));
    check(attributeOf(*master, "pf.solver.kind") == "gpu",
          "solver options: the GPU selection is stamped");
    check(attributeOf(*master, "pf.solver.opt.threads") == "8",
          "solver options: a numeric option is stamped as its compact JSON (got " +
          attributeOf(*master, "pf.solver.opt.threads") + ")");
    check(attributeOf(*master, "pf.solver.opt.emphasis") == "optimality",
          "solver options: a string option is stamped unquoted (got " +
          attributeOf(*master, "pf.solver.opt.emphasis") + ")");

    check(!graph.compatibleWithCurrentRuntime,
          "solver notes: a GPU problem is STILL marked incompatible with this runtime");
    check(graphHasNote(graph, "does not execute GPU solvers"),
          "solver notes: the GPU kind is named in a note, and now carries the flag alone");
    check(!graphHasNote(graph, "solver engine 'highs'"),
          "solver notes: the engine-highs note is RETIRED -- highs executes");
    check(graphHasNote(graph, "GPU solvers"),
          "solver notes: the GPU selection is named in a note");

    // AND THE CAUSE IS NAMED. The note carries the probe's outcome string,
    // appended so every fragment above matches byte for byte.
    check(graphHasNote(graph, "cuopt probe: lib_missing"),
          "solver notes: the GPU note NAMES the probe outcome");

    ::unsetenv("PF_CUOPT_FORCE_UNAVAILABLE");
}

// Case 8b -- THE ACCEPTING BRANCH of the same conditional.
//
// The other half of the case above, and it is a separate case rather than a
// second half of the one above because it asserts the opposite outcome about
// the same document. Pinning only the refusal would be satisfied by a probe
// hard-wired to false -- indistinguishable from a correct implementation on
// every machine in the default matrix, which is precisely why it has to be
// tested somewhere that has no GPU.
//
// Requires the stub, so it is compiled only when the tools are built. A
// unit-tests-only configure loses this case rather than silently reporting a
// pass it did not earn, and says so.
void testGpuIsAcceptedWhenTheProbePasses()
{
#ifdef PF_CUOPT_STUB_PATH
    std::cout << "-- solver notes: a GPU document is ACCEPTED when the probe passes (E3)\n";

    ::setenv("PF_CUOPT_LIB", PF_CUOPT_STUB_PATH, 1);

    pf_ProblemDefinition problem = makeFlatProblem();
    problem.problemId = "verb_attachment_solver_gpu_ok";

    auto& masterSolver =
        problem.nodes.at("fleet").services.at(pf_ServiceRole::PriceMaster).solver;
    masterSolver.kind = pf_SolverKind::Gpu;

    pf_ProblemGraph graph;
    if (!build(problem, makeOptions(), graph))
    {
        ::unsetenv("PF_CUOPT_LIB");
        return;
    }

    // The kind is STILL STAMPED -- acceptance is not the same as forgetting
    // what the document asked for.
    pf_Rmp_Module* master = graph.masterByServiceKey.at(
        pf_ProblemGraph_Builder::placementKey("fleet", pf_ServiceRole::PriceMaster));
    check(attributeOf(*master, "pf.solver.kind") == "gpu",
          "GPU accepted: the GPU selection is still stamped");

    check(!graphHasNote(graph, "does not execute GPU solvers"),
          "GPU accepted: the GPU refusal note is ABSENT when the probe passes");

    // THE FLAG IS THE ONE THAT MATTERS. addRuntimeNote() sets it false for ANY
    // note, so a document could lose its GPU note and still be refused for an
    // unrelated reason -- and a test checking only the note would call that an
    // acceptance. This is the same third-half argument expectAccept() makes in
    // the refusal inventory.
    check(graph.compatibleWithCurrentRuntime,
          "GPU accepted: the graph is marked COMPATIBLE, so pf_Submit_Flow accepts it");

    ::unsetenv("PF_CUOPT_LIB");
#else
    std::cout << "-- solver notes: GPU accepting branch SKIPPED"
                 " (configure with -DPF_BUILD_TEST_TOOLS=ON to pin it)\n";
#endif
}

// Case 9 -- results scopes.
//
// "overall" means the root, so the default leaves exactly one scoped master.
// Naming a mid node scopes its master half as well.
void testResultsScopeStamping()
{
    std::cout << "-- results scope stamping\n";
    {
        const pf_ProblemDefinition problem = makeNestedProblem();
        pf_ProblemGraph graph;
        if (!build(problem, makeOptions(), graph)) return;

        pf_Rmp_Module* root = graph.masterByServiceKey.at(
            pf_ProblemGraph_Builder::placementKey("plant", pf_ServiceRole::PriceMaster));
        pf_Rmp_Module* mid = graph.masterByServiceKey.at(
            pf_ProblemGraph_Builder::placementKey("line_a", pf_ServiceRole::PriceMaster));
        check(attributeOf(*root, "pf.results.return_scope") == "true",
              "results scope: the default scopes the root master");
        check(attributeOf(*mid, "pf.results.return_scope") == "<absent>",
              "results scope: the default does not scope a mid master (got " +
              attributeOf(*mid, "pf.results.return_scope") + ")");
        check(!graphHasNote(graph, "Per-master results return"),
              "results scope: the default adds no per-master note");

        // RT and CID are on the scoped master's cmd_SOLVE, which is what makes
        // the scope attribute mean something on the wire.
        const std::vector<std::string> expected = {
            "CID=verb_attachment@r0.deadbeefcafe-1012.1",
            "RT=1012"
        };
        check(optionsOf(*root) == expected,
              "results scope: the root master's cmd_SOLVE carries RT and CID");
    }

    {
        pf_ProblemDefinition problem = makeNestedProblem();
        problem.problemId = "verb_attachment_scopes";
        problem.execution.results.returnScopes = {"overall", "line_a"};

        pf_ProblemGraph graph;
        if (!build(problem, makeOptions(), graph)) return;

        pf_Rmp_Module* root = graph.masterByServiceKey.at(
            pf_ProblemGraph_Builder::placementKey("plant", pf_ServiceRole::PriceMaster));
        pf_Rmp_Module* mid = graph.masterByServiceKey.at(
            pf_ProblemGraph_Builder::placementKey("line_a", pf_ServiceRole::PriceMaster));
        check(attributeOf(*root, "pf.results.return_scope") == "true",
              "results scope: \"overall\" still scopes the root");
        check(attributeOf(*mid, "pf.results.return_scope") == "true",
              "results scope: a named mid node scopes its master half");

        const std::vector<std::string> expected = {
            "CID=verb_attachment@r0.deadbeefcafe-1012.1",
            "RT=1012"
        };
        // A mid master has no cmd_SOLVE to hang the route on, so RT and CID
        // ride its cmd_SETUP instead. What has to hold is that they are on the
        // module's command SET, because that is what the results gateway's
        // option lookup scans (pf_Results_Gateway.cpp, findCommandOption()) --
        // a scoped mid that could not name its return service could not return
        // an envelope at all, which would make execution.results.returnScopes
        // silently meaningless for exactly the node kind it is widened to
        // cover.
        check(optionsOf(*mid) == expected,
              "results scope: the scoped mid master's command set carries RT and CID");

        // THE RATCHET: note A3 is RETIRED, so these two checks assert its
        // absence.
        //
        // They are FLIPPED rather than deleted, and that is the point of
        // keeping them: a retired note must be proved absent, or the retirement
        // is only a claim about a line of code that is absent. What earns it
        // is tests/e2e/run_nested.sh --scopes-lane -- the same constellation and
        // the same oracle of 5.0, with returnScopes naming the mid, three runs
        // byte-identical -- and what these two lines add is that a definition
        // naming a second scope PASSES the compatibility gate instead of
        // being refused at submit.
        check(graph.compatibleWithCurrentRuntime,
              "results scope: extra scopes leave the graph compatible (note A3 retired)");
        check(!graphHasNote(graph, "Per-master results return"),
              "results scope: the per-master note is gone: returnScopes executes");
    }
}

// Case 10 -- THE RESOURCE RATCHET, at unit level.
//
// The e2e evidence for the retirement is tests/e2e/run_resource.sh reaching an
// independent oracle three times. This is the OTHER half: that the retirement
// is scoped to exactly the shape that lane proves, and to nothing adjacent to
// it. A note is retired by a green lane; a note is kept by this test.
//
// The three cases below differ from each other in ONE fact each, so a failure
// names which condition of resourceBoundaryIsExecutable() moved.
void testResourceRatchetIsFlatShapeOnly()
{
    std::cout << "-- resource ratchet (flat shape only)\n";

    // Builds fleet(resourceMaster) over three vehicle(resourceSubproblem)
    // nodes, which is exactly pf004b's shape with three children instead of
    // two.
    const auto makeResourceProblem = []() {
        pf_ProblemDefinition problem = makeFlatProblem();
        problem.problemId = "verb_attachment_resource_ratchet";

        pf_ProblemNodeSpec& fleet = problem.nodes.at("fleet");
        fleet.services.clear();
        fleet.services.emplace(
            pf_ServiceRole::ResourceMaster,
            makeService(pf_ServiceRole::ResourceMaster, "rmp_master", 1038U));

        for (int index = 1; index <= 3; ++index)
        {
            pf_ProblemNodeSpec& vehicle = problem.nodes.at("vehicle_" + std::to_string(index));
            const std::uint64_t serviceId =
                vehicle.services.at(pf_ServiceRole::PriceSubproblem)
                       .placement.explicitServiceIds.front();
            vehicle.services.clear();
            vehicle.services.emplace(
                pf_ServiceRole::ResourceSubproblem,
                makeService(pf_ServiceRole::ResourceSubproblem, "subproblem_model", serviceId));
        }
        for (auto& boundaryItem : problem.boundaries)
        {
            boundaryItem.second.paradigm = pf_DecompositionParadigm::ResourceDirected;
            boundaryItem.second.binding = pf_DecompositionBinding::Benders;
        }
        return problem;
    };

    // (a) THE FLAT SHAPE. Retired: the graph is compatible and carries none of
    // the three resource notes.
    {
        pf_ProblemGraph graph;
        if (!build(makeResourceProblem(), makeOptions(), graph)) return;

        check(graph.compatibleWithCurrentRuntime,
              "ratchet: a FLAT resource/benders tree is compatible with this runtime");
        check(!graphHasNote(graph, "only price-directed RMP/subproblem execution"),
              "ratchet: the price-directed-only note is retired for the flat shape");
        check(!graphHasNote(graph, "no resource-master module"),
              "ratchet: the resource-master projection note is retired for the flat shape");
        check(!graphHasNote(graph, "no resource-subproblem module"),
              "ratchet: the resource-subproblem projection note is retired for the flat shape");
        check(!graphHasNote(graph, "does not execute this boundary binding"),
              "ratchet: benders is no longer refused as an unexecutable binding");

        // The ATTRIBUTE is not retired with the note, and that distinction is
        // the point: it remains a true description of the projection, and the
        // RMP manager reads it. Only the REFUSAL went away.
        pf_Rmp_Module* master = graph.masterByServiceKey.at(
            pf_ProblemGraph_Builder::placementKey("fleet", pf_ServiceRole::ResourceMaster));
        check(attributeOf(*master, "pf.runtime_projection") == "resource_master_as_rmp_module",
              "ratchet: the projection ATTRIBUTE survives the note's retirement");
    }

    // (b) LAGRANGIAN. One fact differs -- the binding -- and it must still
    // refuse. This is the control that proves the retirement is about the
    // binding that is BUILT rather than about non-Dantzig-Wolfe bindings in
    // general.
    {
        pf_ProblemDefinition lagrangian = makeResourceProblem();
        lagrangian.problemId = "verb_attachment_resource_lagrangian";
        for (auto& boundaryItem : lagrangian.boundaries)
        {
            boundaryItem.second.binding = pf_DecompositionBinding::Lagrangian;
        }

        pf_ProblemGraph graph;
        if (!build(lagrangian, makeOptions(), graph)) return;

        check(!graph.compatibleWithCurrentRuntime,
              "ratchet: a LAGRANGIAN resource tree is still refused");
        check(graphHasNote(graph, "does not execute this boundary binding"),
              "ratchet: the lagrangian refusal names the binding");
    }

    // (c) A MID CHILD. One fact differs -- vehicle_1 becomes a mid with a child
    // of its own -- and the whole graph must go back to refusing. A mid child
    // would have to answer an allocation by running an inner campaign and
    // folding the result into a cut, and nothing does that.
    {
        pf_ProblemDefinition nested = makeResourceProblem();
        nested.problemId = "verb_attachment_resource_nested";
        nested.nodes.at("vehicle_1").role = pf_ProblemNodeRole::Mid;
        nested.nodes.at("vehicle_1").services.emplace(
            pf_ServiceRole::ResourceMaster,
            makeService(pf_ServiceRole::ResourceMaster, "rmp_master",
                        nested.nodes.at("vehicle_1")
                              .services.at(pf_ServiceRole::ResourceSubproblem)
                              .placement.explicitServiceIds.front()));

        pf_ProblemNodeSpec grandchild;
        grandchild.id = "wheel_1";
        grandchild.role = pf_ProblemNodeRole::Subproblem;
        grandchild.level = 2U;
        grandchild.services.emplace(
            pf_ServiceRole::ResourceSubproblem,
            makeService(pf_ServiceRole::ResourceSubproblem, "subproblem_model", 20058U));
        nested.nodes.emplace(grandchild.id, grandchild);

        pf_ProblemBoundarySpec inner;
        inner.id = "vehicle_1_to_wheel_1";
        inner.parentNodeId = "vehicle_1";
        inner.childNodeId = "wheel_1";
        inner.paradigm = pf_DecompositionParadigm::ResourceDirected;
        inner.binding = pf_DecompositionBinding::Benders;
        nested.boundaries.emplace(inner.id, inner);

        pf_ProblemGraph graph;
        if (!build(nested, makeOptions(), graph)) return;

        check(!graph.compatibleWithCurrentRuntime,
              "ratchet: a resource boundary whose child is a MID is still refused");
        check(graphHasNote(graph, "only price-directed RMP/subproblem execution"),
              "ratchet: the nested resource shape keeps the price-directed-only note");
    }
}

} // namespace

// Case 11 -- execution.maxIterations reaches the ROOT master.
//
// The RMP manager reads pf.execution.max_iterations, and the builder stamps it
// from the document's key. It is the OUTER cap, so it goes on the root master
// alone -- a mid's inner campaign is governed by innerSolvePolicy -- and only
// when positive, so a document without the key builds a graph without it.
void testMaxIterationsIsStampedOnTheRootOnly()
{
    std::cout << "-- execution.maxIterations stamping (root master only)\n";
    const std::string rootKey =
        pf_ProblemGraph_Builder::placementKey("plant", pf_ServiceRole::PriceMaster);
    const std::string midMasterKey =
        pf_ProblemGraph_Builder::placementKey("line_a", pf_ServiceRole::PriceMaster);
    const std::string midSubproblemKey =
        pf_ProblemGraph_Builder::placementKey("line_a", pf_ServiceRole::PriceSubproblem);
    const std::string leafKey =
        pf_ProblemGraph_Builder::placementKey("cell_1", pf_ServiceRole::PriceSubproblem);
    {
        pf_ProblemDefinition problem = makeNestedProblem();
        problem.execution.maxIterations = 1U;
        pf_ProblemGraph graph;
        if (!build(problem, makeOptions(), graph)) return;

        check(attributeOf(*graph.masterByServiceKey.at(rootKey), "pf.execution.max_iterations") == "1",
              "maxIterations 1: the root master carries pf.execution.max_iterations=1 (got " +
              attributeOf(*graph.masterByServiceKey.at(rootKey), "pf.execution.max_iterations") + ")");
        check(attributeOf(*graph.masterByServiceKey.at(midMasterKey), "pf.execution.max_iterations") == "<absent>",
              "maxIterations 1: a mid's master half does not carry it (innerSolvePolicy governs it)");
        check(attributeOf(*graph.subproblemByServiceKey.at(midSubproblemKey), "pf.execution.max_iterations") == "<absent>",
              "maxIterations 1: a mid's sub half does not carry it");
        check(attributeOf(*graph.subproblemByServiceKey.at(leafKey), "pf.execution.max_iterations") == "<absent>",
              "maxIterations 1: a leaf does not carry it");
    }
    {
        pf_ProblemDefinition problem = makeNestedProblem();
        problem.execution.maxIterations = 0U;
        pf_ProblemGraph graph;
        if (!build(problem, makeOptions(), graph)) return;

        check(attributeOf(*graph.masterByServiceKey.at(rootKey), "pf.execution.max_iterations") == "<absent>",
              "maxIterations 0: nothing is stamped (0 means unlimited)");
    }
}

// Case 12 -- execution.timeLimitSeconds, the same wire.
//
// It rides
// the same three sites -- this stamp, the RMP manager's read, one DIP
// parameter -- with the same root-only, positive-only rule. The value must
// round-trip: a constant six-decimal rendering would turn 1e-7 into "0.000000",
// which the manager's reader would take for unlimited.
void testTimeLimitIsStampedOnTheRootOnly()
{
    std::cout << "-- execution.timeLimitSeconds stamping (root master only)\n";
    const std::string rootKey =
        pf_ProblemGraph_Builder::placementKey("plant", pf_ServiceRole::PriceMaster);
    const std::string midMasterKey =
        pf_ProblemGraph_Builder::placementKey("line_a", pf_ServiceRole::PriceMaster);
    const std::string leafKey =
        pf_ProblemGraph_Builder::placementKey("cell_1", pf_ServiceRole::PriceSubproblem);
    {
        pf_ProblemDefinition problem = makeNestedProblem();
        problem.execution.timeLimitSeconds = 0.001;
        pf_ProblemGraph graph;
        if (!build(problem, makeOptions(), graph)) return;

        const std::string stamped =
            attributeOf(*graph.masterByServiceKey.at(rootKey), "pf.execution.time_limit_seconds");
        check(stamped != "<absent>" && std::atof(stamped.c_str()) == 0.001,
              "timeLimitSeconds 0.001: the root master carries it and it round-trips (got " +
              stamped + ")");
        // A Dantzig-Wolfe mid's master half
        // carries it too -- its inner campaigns' time cap composes it.
        check(std::atof(attributeOf(*graph.masterByServiceKey.at(midMasterKey), "pf.execution.time_limit_seconds")
                            .c_str()) == 0.001,
              "timeLimitSeconds 0.001: a Dantzig-Wolfe mid's master half carries it too");
        check(attributeOf(*graph.subproblemByServiceKey.at(leafKey), "pf.execution.time_limit_seconds") == "<absent>",
              "timeLimitSeconds 0.001: a leaf does not carry it");
    }
    {
        pf_ProblemDefinition problem = makeNestedProblem();
        problem.execution.timeLimitSeconds = 1.0e-7;
        pf_ProblemGraph graph;
        if (!build(problem, makeOptions(), graph)) return;
        const std::string stamped =
            attributeOf(*graph.masterByServiceKey.at(rootKey), "pf.execution.time_limit_seconds");
        check(std::atof(stamped.c_str()) == 1.0e-7,
              "timeLimitSeconds 1e-7: the stamp is not rounded to zero (got " + stamped + ")");
    }
    {
        pf_ProblemDefinition problem = makeNestedProblem();
        problem.execution.timeLimitSeconds = 0.0;
        pf_ProblemGraph graph;
        if (!build(problem, makeOptions(), graph)) return;
        check(attributeOf(*graph.masterByServiceKey.at(rootKey), "pf.execution.time_limit_seconds") == "<absent>",
              "timeLimitSeconds 0: nothing is stamped (0 means unlimited)");
        check(attributeOf(*graph.masterByServiceKey.at(midMasterKey), "pf.execution.time_limit_seconds") == "<absent>",
              "timeLimitSeconds 0: nothing is stamped on the mid either");
    }
}

int main()
{
    std::cout << "pf_VerbAttachment_Tests\n";

    testFlatTopology();
    testResultOptionsAreMasterOnly();
    testMidNodePair();
    testMidInterfaceClosure();
    testMidPlacementMismatchIsRefused();
    testResourceRoles();
    testResourceRatchetIsFlatShapeOnly();
    testAttachmentDisabled();
    testUpdateShapeSolvesNothing();
    testNoSubproblemEverCarriesSolve();
    testSolverAttributesAreStamped();
    testSolverOptionsAndRuntimeNotes();
    testGpuIsAcceptedWhenTheProbePasses();   // the accepting branch
    testResultsScopeStamping();
    testMaxIterationsIsStampedOnTheRootOnly();
    testTimeLimitIsStampedOnTheRootOnly();

    std::cout << "----\n";
    if (g_Failures == 0)
    {
        std::cout << "PASS  pf_VerbAttachment_Tests: " << g_Checks << " check(s)\n";
        return EXIT_SUCCESS;
    }
    std::cout << "FAIL  pf_VerbAttachment_Tests: " << g_Failures
              << " of " << g_Checks << " check(s) failed\n";
    return EXIT_FAILURE;
}
