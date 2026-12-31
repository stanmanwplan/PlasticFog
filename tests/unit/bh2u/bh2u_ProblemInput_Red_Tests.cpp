//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// One explicit service id across two child bindings.
//
// The runtime cannot carry two logical children on one service: the graph
// builder makes ONE physical node per unique id, and the RMP's association
// table keeps only the first child that carries an id (pf_Rmp_Module answers
// SUBPROB_EXISTS for the second), so the second child would vanish from the
// decomposition with nothing to say so. The codec therefore refuses it:
// validateProblemSemantics() in pf_ProblemInput.cpp reports
// topology.service_id_duplicate when two nodes place the same explicit
// service id.
//
// WHAT THIS FILE CHECKS: two child bindings naming one explicit service id are
// refused; the same tree with distinct ids is accepted (the control); and a
// single placement that repeats an id is refused, as before. Every check
// passes on today's code.

#include "pf_ProblemInput.h"

#include <cstdint>
#include <iostream>
#include <string>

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

pf_ProblemServiceBindingSpec makeService(
    pf_ServiceRole role,
    const std::string& modelRef,
    std::uint64_t serviceId)
{
    pf_ProblemServiceBindingSpec service;
    service.role = role;
    service.modelRef = modelRef;
    service.solver.engine = pf_ProblemInput::defaultSolverEngineFor(role);
    service.placement.mode = pf_PlacementSpec::Mode::Explicit;
    service.placement.explicitServiceIds.push_back(serviceId);
    return service;
}

//---------------------------------------------------------------------------
// A master with TWO price children. `sharedServiceId` decides whether the two
// children's explicit placements name the same service.
//---------------------------------------------------------------------------
pf_ProblemDefinition makeTwoLeafTree(bool sharedServiceId)
{
    pf_ProblemTextSource source;
    source.kind = pf_SourceKind::Inline;
    source.inlineText = "var x real >= 0;\nminimize c: x;\n";

    pf_ProblemDefinition problem;
    problem.problemId = "bh2u_two_leaves";
    problem.version = "1";
    problem.rootNodeId = "root";

    pf_ProblemModelSpec model;
    model.id = "model";
    model.source = source;
    problem.models.emplace(model.id, model);

    pf_ProblemNodeSpec root;
    root.id = "root";
    root.role = pf_ProblemNodeRole::Master;
    root.level = 0U;
    root.services.emplace(
        pf_ServiceRole::PriceMaster,
        makeService(pf_ServiceRole::PriceMaster, "model", 7001U));
    problem.nodes.emplace(root.id, root);

    pf_ProblemNodeSpec leafA;
    leafA.id = "leaf_a";
    leafA.role = pf_ProblemNodeRole::Subproblem;
    leafA.level = 1U;
    leafA.services.emplace(
        pf_ServiceRole::PriceSubproblem,
        makeService(pf_ServiceRole::PriceSubproblem, "model", 7002U));
    problem.nodes.emplace(leafA.id, leafA);

    pf_ProblemNodeSpec leafB;
    leafB.id = "leaf_b";
    leafB.role = pf_ProblemNodeRole::Subproblem;
    leafB.level = 1U;
    leafB.services.emplace(
        pf_ServiceRole::PriceSubproblem,
        makeService(pf_ServiceRole::PriceSubproblem, "model",
                    sharedServiceId ? 7002U : 7003U));
    problem.nodes.emplace(leafB.id, leafB);

    pf_ProblemBoundarySpec toA;
    toA.id = "root_to_leaf_a";
    toA.parentNodeId = "root";
    toA.childNodeId = "leaf_a";
    toA.paradigm = pf_DecompositionParadigm::PriceDirected;
    toA.binding = pf_DecompositionBinding::DantzigWolfe;
    problem.boundaries.emplace(toA.id, toA);

    pf_ProblemBoundarySpec toB;
    toB.id = "root_to_leaf_b";
    toB.parentNodeId = "root";
    toB.childNodeId = "leaf_b";
    toB.paradigm = pf_DecompositionParadigm::PriceDirected;
    toB.binding = pf_DecompositionBinding::DantzigWolfe;
    problem.boundaries.emplace(toB.id, toB);

    return problem;
}

void reportDiagnostics(const pf_ProblemInput_Report& report)
{
    const std::vector<pf_ProblemInput_Diagnostic>& diagnostics = report.diagnostics();
    std::cout << "      " << diagnostics.size() << " diagnostic(s)";
    for (std::size_t i = 0U; i < diagnostics.size(); ++i)
    {
        std::cout << "\n        " << diagnostics[i].code << " @ "
                  << diagnostics[i].pointer << " -- " << diagnostics[i].message;
    }
    std::cout << "\n";
}

//---------------------------------------------------------------------------
// Two child bindings, one explicit service id.
//---------------------------------------------------------------------------
void testTwoBindingsMayNotShareOneExplicitServiceId()
{
    const pf_JsonValue document =
        pf_ProblemInput::toJson(makeTwoLeafTree(true));

    pf_ProblemInput_Report report;
    pf_ProblemDefinition parsed;
    const pf_Status status =
        pf_ProblemInput::parseProblemValue(document, parsed, report);

    std::cout << "      parseProblemValue -> "
              << (status ? "ACCEPTED" : "refused") << "\n";
    reportDiagnostics(report);

    check(!status,
          "a definition whose two child bindings name the SAME explicit "
          "service id is refused -- the RMP's association table keeps only the "
          "first (pf_Rmp_Module.cpp:365-371) and the caller discards the "
          "SUBPROB_EXISTS that says so, so the second child would silently "
          "vanish from the decomposition");
}

//---------------------------------------------------------------------------
// The control: the same tree with distinct ids must still be accepted. A
// repair that refused every two-leaf tree would fail here.
//---------------------------------------------------------------------------
void testDistinctServiceIdsAreStillAccepted()
{
    const pf_JsonValue document =
        pf_ProblemInput::toJson(makeTwoLeafTree(false));

    pf_ProblemInput_Report report;
    pf_ProblemDefinition parsed;
    const pf_Status status =
        pf_ProblemInput::parseProblemValue(document, parsed, report);

    if (!status) reportDiagnostics(report);
    check(static_cast<bool>(status),
          "control: two children on DISTINCT explicit service ids are accepted");
}

//---------------------------------------------------------------------------
// The within-placement rule, pinned beside the across-binding case so the two
// are read as one rule. A single binding that repeats an id is refused.
//---------------------------------------------------------------------------
void testARepeatedIdInsideOnePlacementIsStillRefused()
{
    pf_ProblemDefinition problem = makeTwoLeafTree(false);
    pf_ProblemNodeSpec& leaf = problem.nodes.at("leaf_a");
    leaf.services.at(pf_ServiceRole::PriceSubproblem)
        .placement.explicitServiceIds.push_back(7002U);

    pf_ProblemInput_Report report;
    pf_ProblemDefinition parsed;
    const pf_Status status = pf_ProblemInput::parseProblemValue(
        pf_ProblemInput::toJson(problem), parsed, report);

    if (!status) reportDiagnostics(report);
    check(!status,
          "control: a single placement that repeats an explicit service id is "
          "still refused");
}

} // namespace

int main()
{
    std::cout << "bh2u_ProblemInput_Red test: explicit service-ID uniqueness is "
                 "checked across every placement in the tree\n";

    testTwoBindingsMayNotShareOneExplicitServiceId();
    testDistinctServiceIdsAreStillAccepted();
    testARepeatedIdInsideOnePlacementIsStillRefused();

    std::cout << g_Checks << " checks, " << g_Failures << " failures\n";
    if (g_Failures != 0)
    {
        std::cout << "bh2u_ProblemInput_Red: RED (the finding reproduces)\n";
        return 1;
    }
    std::cout << "bh2u_ProblemInput_Red: GREEN (the finding does not reproduce)\n";
    return 0;
}
