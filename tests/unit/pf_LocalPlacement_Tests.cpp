//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// THE LOCAL PLACEMENT DESIGNATION, pinned.
//
// WHAT THIS FILE IS FOR, IN ONE SENTENCE:
//
//   A BLOCK IS MARKED LOCAL ONLY WHERE A LOCAL SOLVE WOULD BE SOUND, AND THE
//   MARK IS VISIBLE ON THE GRAPH.
//
// `placement.local` is the fifth placement kind: it says a role's solve runs
// IN THE PARENT MASTER'S PROCESS. This file pins the schema branch, the codec
// rules, and the graph mark the local solve consumes -- and nothing about the
// solve itself. The mark is held still here because a mistake in it is
// invisible: a document that validates and is then priced by DIP's own stub
// rows produces a WRONG ANSWER wearing correct-looking provenance, which is the
// failure the whole provenance rule exists to prevent.
//
// So the cases below come in three kinds, and all three are needed:
//
//   POSITIVE   the designation parses, canonicalizes, defaults its engine, and
//              lands on the child's module as pf.solve_location=local.
//   CONTROL    the REMOTE sibling in the same document carries no such
//              attribute, and the master carries none either. A one-sided test
//              is passed by an implementation that marks every module.
//   NEGATIVE   each of the seven refusals fires with its OWN code, on a
//              document that is valid in every other respect. "It is refused"
//              is satisfied by a document that is invalid for an unrelated
//              reason, which is how a control silently stops testing what it
//              names -- so every case here is the ACCEPTED base document with
//              exactly one fact changed, and the base's acceptance is asserted
//              first.
//
// WHAT IS DELIBERATELY NOT HERE. Nothing about solving: the local solve runs in
// the master's process, which no unit target links, so it is proved by running
// the real binaries (tests/e2e/run_local_same_answer.sh).
//
// THE FIXTURE. tests/fixtures/lr/local_leaf/definition.problem.json is read
// from disk by the last case, so the document an author would actually write --
// rather than only the in-memory shapes above it -- is what the mark is
// asserted on.

#include "pf_Command.h"
#include "pf_Commands.h"
#include "pf_ProblemGraph_Builder.h"
#include "pf_ProblemInput.h"
#include "pf_Rmp_Module.h"
#include "pf_Subprob_Module.h"

#include <cstdlib>
#include <fstream>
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

//--------------------------------------------------------------------------
// THE BASE DOCUMENT.
//
// Raw JSON TEXT rather than an in-memory pf_ProblemDefinition, and that is a
// requirement rather than a preference: four of the seven refusals are about
// what the DOCUMENT may contain (serviceIds inside a local body, a missing
// blockId, a non-integer one, local as an auto arm) and none of them is
// expressible as a struct at all. Building the struct and serializing it would
// test the emitter, not the parser.
//
// The shape is pfi001's, reduced to what the codec needs: a DW root over two
// leaves, child_a LOCAL and child_b REMOTE. Every case below is this text with
// one placeholder substituted.
//--------------------------------------------------------------------------

const char* const kDocumentTemplate = R"JSON({
  "schemaVersion": "pf.problem_definition.v1",
  "problem": { "id": "lr_local_unit", "version": "1.0.0", "revision": 0,
               "description": "LR step 1 unit base.", "metadata": {} },
  "resources": {
    "models": {
      "m_master": { "language": "zimpl", "source": { "inline": "var PICK binary;\n" }, "metadata": {} },
      "m_child":  { "language": "zimpl", "source": { "inline": "var PICK binary;\n" }, "metadata": {} }
    },
    "data": {}
  },
  "topology": {
    "rootNodeId": "root",
    "nodes": {
      "root": { "role": "master", "level": 0, "services": { "priceMaster": {
        "modelRef": "m_master",
        "solver": { "kind": "cpu", "engine": "dip", "options": {} },
        "placement": { "explicit": { "serviceIds": [1038] } },
        "dataRefs": [], "metadata": {} } }, "metadata": {} },
      "child_a": { "role": "subproblem", "level": 1, "services": { "priceSubproblem": {
        "modelRef": "m_child",
        __CHILD_A__
        "dataRefs": [], "metadata": {} } }, "metadata": {} },
      "child_b": { "role": "subproblem", "level": 1, "services": { "priceSubproblem": {
        "modelRef": "m_child",
        "placement": { "explicit": { "serviceIds": [10048] } },
        "dataRefs": [], "metadata": {} } }, "metadata": {} }
    },
    "boundaries": {
      "root_to_a": { "parentNodeId": "root", "childNodeId": "child_a",
        "paradigm": "__PARADIGM_A__", "binding": "__BINDING_A__",
        "coupling": { "mode": "authoring_convention", "declarations": [] },
        "options": {}, "metadata": {} },
      "root_to_b": { "parentNodeId": "root", "childNodeId": "child_b",
        "paradigm": "price_directed", "binding": "dantzig_wolfe",
        "coupling": { "mode": "authoring_convention", "declarations": [] },
        "options": {}, "metadata": {} }
    }
  },
  "execution": { "maxIterations": 0, "timeLimitSeconds": 0.0,
    "convergenceTolerance": 1e-06, "innerSolvePolicy": "converged",
    "results": { "return": "overall", "output": "results.json", "waitSeconds": 900,
      "variableFilter": [], "interimProgress": false, "returnScopes": ["overall"] },
    "metadata": {} }
})JSON";

std::string substitute(std::string text, const std::string& token, const std::string& value)
{
    const std::size_t at = text.find(token);
    if (at == std::string::npos)
    {
        std::cerr << "TEST BUG: token " << token << " not present in the template\n";
        std::abort();
    }
    return text.replace(at, token.size(), value);
}

// The base document with child_a's binding body substituted in. The boundary
// above child_a stays price-directed unless a case says otherwise, because only
// one case is about the boundary.
std::string documentWith(
    const std::string& childABody,
    const std::string& paradigmA = "price_directed",
    const std::string& bindingA = "dantzig_wolfe")
{
    std::string text = substitute(kDocumentTemplate, "__CHILD_A__", childABody);
    text = substitute(text, "__PARADIGM_A__", paradigmA);
    text = substitute(text, "__BINDING_A__", bindingA);
    return text;
}

// child_a as a plain LOCAL leaf: the accepted base every negative perturbs.
const char* const kLocalBinding =
    "\"placement\": { \"local\": { \"blockId\": 10058 } },";

//--------------------------------------------------------------------------
// TWO MORE BASES, because two of the refusals are about a shape the flat
// template cannot express, and a case built by breaking the flat template into
// that shape would be refused for the BREAKAGE rather than for its subject.
// (That is the failure this file's header names: a control that has silently
// stopped covering what it is called.) So each gets a base that is VALID, and
// each case is that base with the one placement changed.
//--------------------------------------------------------------------------

// A MID: root -> mid -> leaf, the mid being a priceSubproblem to the root AND a
// priceMaster to the leaf, sharing one id as every mid fixture in the tree
// spells it. Valid as written; case 8 turns the mid's SUBPROBLEM binding local.
const char* const kMidTemplate = R"JSON({
  "schemaVersion": "pf.problem_definition.v1",
  "problem": { "id": "lr_local_mid", "version": "1.0.0", "revision": 0,
               "description": "LR step 1 mid base.", "metadata": {} },
  "resources": {
    "models": {
      "m_master": { "language": "zimpl", "source": { "inline": "var PICK binary;\n" }, "metadata": {} },
      "m_mid":    { "language": "zimpl", "source": { "inline": "var PICK binary;\n" }, "metadata": {} },
      "m_child":  { "language": "zimpl", "source": { "inline": "var PICK binary;\n" }, "metadata": {} }
    },
    "data": {}
  },
  "topology": {
    "rootNodeId": "root",
    "nodes": {
      "root": { "role": "master", "level": 0, "services": { "priceMaster": {
        "modelRef": "m_master",
        "solver": { "kind": "cpu", "engine": "dip", "options": {} },
        "placement": { "explicit": { "serviceIds": [1038] } },
        "dataRefs": [], "metadata": {} } }, "metadata": {} },
      "mid": { "role": "mid", "level": 1, "services": {
        "priceSubproblem": {
          "modelRef": "m_mid",
          "solver": { "kind": "cpu", "engine": "highs", "options": {} },
          __MID_PLACEMENT__
          "dataRefs": [], "metadata": {} },
        "priceMaster": {
          "modelRef": "m_mid",
          "solver": { "kind": "cpu", "engine": "dip", "options": {} },
          "placement": { "explicit": { "serviceIds": [1048] } },
          "dataRefs": [], "metadata": {} } }, "metadata": {} },
      "leaf": { "role": "subproblem", "level": 2, "services": { "priceSubproblem": {
        "modelRef": "m_child",
        "solver": { "kind": "cpu", "engine": "highs", "options": {} },
        "placement": { "explicit": { "serviceIds": [10058] } },
        "dataRefs": [], "metadata": {} } }, "metadata": {} }
    },
    "boundaries": {
      "root_to_mid": { "parentNodeId": "root", "childNodeId": "mid",
        "paradigm": "price_directed", "binding": "dantzig_wolfe",
        "coupling": { "mode": "authoring_convention", "declarations": [] },
        "options": {}, "metadata": {} },
      "mid_to_leaf": { "parentNodeId": "mid", "childNodeId": "leaf",
        "paradigm": "price_directed", "binding": "dantzig_wolfe",
        "coupling": { "mode": "authoring_convention", "declarations": [] },
        "options": {}, "metadata": {} }
    }
  },
  "execution": { "maxIterations": 0, "timeLimitSeconds": 0.0,
    "convergenceTolerance": 1e-06, "innerSolvePolicy": "converged",
    "results": { "return": "overall", "output": "results.json", "waitSeconds": 900,
      "variableFilter": [], "interimProgress": false, "returnScopes": ["overall"] },
    "metadata": {} }
})JSON";

// A FLAT RESOURCE tree: a resourceMaster over one resourceSubproblem LEAF
// across a Benders boundary, with the epigraph declared and charged. Valid as
// written -- and the leaf's engine is clp, which the LOCAL engine rule also
// allows, so case 9 changes exactly one fact and draws exactly one code.
const char* const kResourceTemplate = R"JSON({
  "schemaVersion": "pf.problem_definition.v1",
  "problem": { "id": "lr_local_resource", "version": "1.0.0", "revision": 0,
               "description": "LR step 1 resource base.", "metadata": {} },
  "resources": {
    "models": {
      "m_cell": { "language": "zimpl", "source": { "inline":
        "var y1 binary;\nvar pf_theta real >= 0;\nminimize cell_cost: y1 + pf_theta;\nsubto s: y1 <= 1;\n" },
        "metadata": {} },
      "m_robot": { "language": "zimpl", "source": { "inline":
        "var x real >= 0;\nvar g1 real >= 0;\nminimize rc: x;\nsubto need: x + g1 >= 1;\n" },
        "metadata": {} }
    },
    "data": {}
  },
  "topology": {
    "rootNodeId": "cell",
    "nodes": {
      "cell": { "role": "master", "level": 0, "services": { "resourceMaster": {
        "modelRef": "m_cell",
        "solver": { "kind": "cpu", "engine": "cbc", "options": {} },
        "placement": { "explicit": { "serviceIds": [1038] } },
        "dataRefs": [], "metadata": {} } }, "metadata": {} },
      "robot": { "role": "subproblem", "level": 1, "services": { "resourceSubproblem": {
        "modelRef": "m_robot",
        "solver": { "kind": "cpu", "engine": "clp", "options": {} },
        __ROBOT_PLACEMENT__
        "dataRefs": [], "metadata": {} } }, "metadata": {} }
    },
    "boundaries": {
      "cell_to_robot": { "parentNodeId": "cell", "childNodeId": "robot",
        "paradigm": "resource_directed", "binding": "benders",
        "coupling": { "mode": "side_declaration", "declarations": [
          { "couplingKey": "slot_1", "kind": "variable", "parentSymbol": "y1",
            "childSymbol": "g1", "ownerNodeId": "cell", "valueType": "binary", "metadata": {} },
          { "couplingKey": "epigraph", "kind": "variable", "parentSymbol": "pf_theta",
            "childSymbol": "pf_theta", "ownerNodeId": "cell", "metadata": {} }
        ] },
        "options": {}, "metadata": {} }
    }
  },
  "execution": { "maxIterations": 0, "timeLimitSeconds": 0.0,
    "convergenceTolerance": 1e-06, "innerSolvePolicy": "converged",
    "results": { "return": "overall", "output": "results.json", "waitSeconds": 900,
      "variableFilter": [], "interimProgress": false, "returnScopes": ["overall"] },
    "metadata": {} }
})JSON";

bool hasCode(const pf_ProblemInput_Report& report, const std::string& code)
{
    for (const pf_ProblemInput_Diagnostic& diagnostic : report.diagnostics())
    {
        if (diagnostic.code == code) return true;
    }
    return false;
}

std::string pointerOf(const pf_ProblemInput_Report& report, const std::string& code)
{
    for (const pf_ProblemInput_Diagnostic& diagnostic : report.diagnostics())
    {
        if (diagnostic.code == code) return diagnostic.pointer;
    }
    return std::string("<absent>");
}

// A REFUSAL case: the document must be rejected, and with this exact code.
void expectRefusal(
    const std::string& documentText,
    const std::string& label,
    const std::string& code,
    const std::string& pointerSuffix = std::string())
{
    pf_ProblemDefinition parsed;
    pf_ProblemInput_Report report;
    const pf_Status status = pf_ProblemInput::parseProblemText(documentText, parsed, report);

    check(!status.ok(), label + ": the parse reports failure");
    check(hasCode(report, code),
          label + ": refused with '" + code + "' (report: " + report.toText() + ")");
    if (!pointerSuffix.empty())
    {
        const std::string pointer = pointerOf(report, code);
        const bool endsWith =
            pointer.size() >= pointerSuffix.size() &&
            pointer.compare(pointer.size() - pointerSuffix.size(), pointerSuffix.size(), pointerSuffix) == 0;
        check(endsWith,
              label + ": the pointer ends '" + pointerSuffix + "' (got '" + pointer + "')");
    }
}

// An ACCEPTANCE case: the document must parse clean.
bool expectAccept(
    const std::string& documentText,
    const std::string& label,
    pf_ProblemDefinition& parsed)
{
    pf_ProblemInput_Report report;
    const pf_Status status = pf_ProblemInput::parseProblemText(documentText, parsed, report);
    check(status.ok(), label + ": accepted (report: " + report.toText() + ")");
    return status.ok();
}

pf_ProblemGraph_BuildOptions makeOptions()
{
    pf_ProblemGraph_BuildOptions options;
    options.correlationId = 1ULL;
    options.returnToServiceId = 1ULL;
    return options;
}

// The value of one attribute on a module, or "<absent>". Same shape and same
// name as pf_VerbAttachment_Tests' helper, deliberately: the module classes
// have no common attribute base, so the accessor is a template over the
// concrete type, and two spellings of one idea are worth avoiding.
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

pf_Subprob_Module* subproblemModuleFor(
    const pf_ProblemGraph& graph,
    const std::string& nodeId)
{
    const auto found = graph.subproblemByServiceKey.find(
        pf_ProblemGraph_Builder::placementKey(nodeId, pf_ServiceRole::PriceSubproblem));
    return found == graph.subproblemByServiceKey.end() ? nullptr : found->second;
}

//--------------------------------------------------------------------------
// 1. POSITIVE -- the designation parses and canonicalizes.
//--------------------------------------------------------------------------
void caseParseAndCanonicalize()
{
    std::cout << "-- 1. parse, and the canonical round trip\n";
    pf_ProblemDefinition parsed;
    if (!expectAccept(documentWith(kLocalBinding), "local leaf", parsed)) return;

    const pf_ProblemNodeSpec* childA = parsed.findNode("child_a");
    const pf_ProblemNodeSpec* childB = parsed.findNode("child_b");
    if (!childA || !childB) { check(false, "both children parsed"); return; }

    const pf_PlacementSpec& local = childA->services.at(pf_ServiceRole::PriceSubproblem).placement;
    check(local.mode == pf_PlacementSpec::Mode::Local, "child_a's placement mode is Local");
    check(local.localBlockId == 10058ULL, "child_a's block id is 10058");
    check(local.explicitServiceIds.empty(), "a local placement names no service id");

    const pf_PlacementSpec& remote = childB->services.at(pf_ServiceRole::PriceSubproblem).placement;
    check(remote.mode == pf_PlacementSpec::Mode::Explicit, "child_b's placement mode is still Explicit");

    // THE ROUND TRIP. The canonical emission must be exactly the one object,
    // and re-parsing it must give back the same mode and the same id: a kind
    // that parsed but canonicalized to something else would move a document's
    // contentHash on every commit.
    const pf_JsonValue canonical = pf_ProblemInput::toJson(parsed);
    const std::string text = canonical.dump(-1);
    check(text.find("\"local\":{\"blockId\":10058}") != std::string::npos,
          "canonicalizes as {\"local\":{\"blockId\":10058}}");

    pf_ProblemDefinition reparsed;
    pf_ProblemInput_Report reparseReport;
    const pf_Status again =
        pf_ProblemInput::parseProblemValue(canonical, reparsed, reparseReport);
    check(again.ok(), "the canonical document re-parses (report: " + reparseReport.toText() + ")");
    if (again.ok())
    {
        const pf_PlacementSpec& round =
            reparsed.findNode("child_a")->services.at(pf_ServiceRole::PriceSubproblem).placement;
        check(round.mode == pf_PlacementSpec::Mode::Local && round.localBlockId == 10058ULL,
              "the round trip preserves Local and the block id");
    }
}

//--------------------------------------------------------------------------
// 2. POSITIVE -- the local default engine.
//
// The ONE place the placement decides the engine, and it decides it only in
// the absence of a statement. The control is the sibling: child_b omits
// 'solver' in exactly the same way and must still get the priceSubproblem role
// default of symphony, so the change is proved to be local to local bindings.
//--------------------------------------------------------------------------
void caseDefaultEngine()
{
    std::cout << "-- 2. a local binding defaults to highs, a remote one to symphony\n";
    pf_ProblemDefinition parsed;
    if (!expectAccept(documentWith(kLocalBinding), "no solver on either child", parsed)) return;

    const pf_SolverSpec& local =
        parsed.findNode("child_a")->services.at(pf_ServiceRole::PriceSubproblem).solver;
    const pf_SolverSpec& remote =
        parsed.findNode("child_b")->services.at(pf_ServiceRole::PriceSubproblem).solver;

    check(local.engine == pf_SolverEngine::Highs, "the LOCAL child defaults to highs");
    check(remote.engine == pf_SolverEngine::Symphony,
          "the REMOTE child still defaults to symphony (the role default is untouched)");

    // A STATED engine still wins, and is then judged by the engine rule.
    pf_ProblemDefinition stated;
    if (expectAccept(
            documentWith("\"placement\": { \"local\": { \"blockId\": 10058 } },"
                         "\"solver\": { \"kind\": \"cpu\", \"engine\": \"cbc\", \"options\": {} },"),
            "a local binding naming cbc",
            stated))
    {
        check(stated.findNode("child_a")->services.at(pf_ServiceRole::PriceSubproblem)
                  .solver.engine == pf_SolverEngine::Cbc,
              "a stated engine overrides the local default");
    }
}

//--------------------------------------------------------------------------
// 3. POSITIVE + CONTROL -- the graph mark.
//
// This is the mark the local solve consumes.
//--------------------------------------------------------------------------
void caseGraphMark()
{
    std::cout << "-- 3. the builder marks the local block, and only it\n";
    pf_ProblemDefinition parsed;
    if (!expectAccept(documentWith(kLocalBinding), "local leaf", parsed)) return;

    pf_ProblemGraph graph;
    pf_ProblemGraph_Builder builder;
    pf_ProblemInput_Report report;
    const pf_Status built = builder.build(parsed, makeOptions(), graph, report);
    check(built.ok(), "the graph builds (report: " + report.toText() + ")");
    if (!built.ok()) return;

    pf_Subprob_Module* localModule = subproblemModuleFor(graph, "child_a");
    pf_Subprob_Module* remoteModule = subproblemModuleFor(graph, "child_b");
    check(localModule != nullptr, "child_a has a subproblem module");
    check(remoteModule != nullptr, "child_b has a subproblem module");
    if (!localModule || !remoteModule) return;

    check(attributeOf(*localModule, "pf.solve_location") == "local",
          "child_a's module carries pf.solve_location=local");
    check(attributeOf(*remoteModule, "pf.solve_location") == "<absent>",
          "child_b's module carries NO pf.solve_location (the control)");

    const auto master = graph.masterByServiceKey.find(
        pf_ProblemGraph_Builder::placementKey("root", pf_ServiceRole::PriceMaster));
    check(master != graph.masterByServiceKey.end(), "the root has a master module");
    if (master != graph.masterByServiceKey.end())
    {
        check(attributeOf(*master->second, "pf.solve_location") == "<absent>",
              "the MASTER carries no pf.solve_location: nothing on it changes with a local child");
    }

    // THE BLOCK ID IS A GRAPH VERTEX. One physical node per unique id, minted
    // for a block id exactly as for a service id -- this is what makes the id
    // the staging walk returns for this child, and therefore what keeps the
    // walk unchanged in step 2.
    check(graph.physicalNodeByServiceId.find(10058ULL) != graph.physicalNodeByServiceId.end(),
          "a physical node exists for local block 10058");
    check(graph.physicalNodeByServiceId.find(10048ULL) != graph.physicalNodeByServiceId.end(),
          "a physical node exists for remote service 10048");
}

//--------------------------------------------------------------------------
// 4-10. THE NEGATIVES. One fact changed each, on the accepted base.
//--------------------------------------------------------------------------
void caseNegatives()
{
    std::cout << "-- 4. serviceIds inside a local body\n";
    expectRefusal(
        documentWith("\"placement\": { \"local\": { \"blockId\": 10058, \"serviceIds\": [10058] } },"),
        "local + serviceIds",
        "placement.local_service_ids_forbidden",
        "/placement/local/serviceIds");

    // The SIBLING spelling of the same mistake is a different code on purpose:
    // two placement kinds in one placement is the oneOf rule, and it already
    // existed.
    std::cout << "-- 4b. local AND explicit as sibling keys\n";
    expectRefusal(
        documentWith("\"placement\": { \"local\": { \"blockId\": 10058 }, "
                     "\"explicit\": { \"serviceIds\": [10058] } },"),
        "local + explicit siblings",
        "schema.one_of");

    std::cout << "-- 5. a missing blockId\n";
    expectRefusal(
        documentWith("\"placement\": { \"local\": {} },"),
        "local with no blockId",
        "placement.local_missing_block_id",
        "/placement/local/blockId");

    std::cout << "-- 5b. a non-integer blockId\n";
    expectRefusal(
        documentWith("\"placement\": { \"local\": { \"blockId\": \"10058\" } },"),
        "local with a string blockId",
        "schema.type",
        "/placement/local/blockId");

    std::cout << "-- 5c. blockId zero\n";
    expectRefusal(
        documentWith("\"placement\": { \"local\": { \"blockId\": 0 } },"),
        "local with blockId 0",
        "schema.minimum",
        "/placement/local/blockId");

    std::cout << "-- 6. engine symphony on a local binding\n";
    expectRefusal(
        documentWith("\"placement\": { \"local\": { \"blockId\": 10058 } },"
                     "\"solver\": { \"kind\": \"cpu\", \"engine\": \"symphony\", \"options\": {} },"),
        "local + symphony",
        "placement.local_engine_unsupported",
        "/solver/engine");

    std::cout << "-- 7. a local placement on a MASTER role\n";
    {
        // The root's own binding turned local: a master solves by running a
        // campaign, not by answering one pricing request.
        //
        // THIS CASE DRAWS TWO CODES, and that is a property of the subject
        // rather than a loose control. dip is the ONLY engine legal at a price
        // master (solver.engine_role_incompatible enforces it) and dip is not
        // an engine the in-process path can drive, so a local price master
        // necessarily also violates the engine rule. One fact is changed; two
        // rules have something to say about it. The assertion names the code
        // that is this case's subject.
        std::string text = documentWith(kLocalBinding);
        const std::string masterPlacement = "\"placement\": { \"explicit\": { \"serviceIds\": [1038] } },";
        text = substitute(text, masterPlacement, "\"placement\": { \"local\": { \"blockId\": 1038 } },");
        expectRefusal(text, "local on a priceMaster", "placement.local_role_invalid");
    }

    std::cout << "-- 8. a local placement on a MID (a subproblem with children)\n";
    {
        // A REAL MID, from its own valid base: root -> mid -> leaf, the mid
        // carrying both roles on one id. The role stays priceSubproblem and the
        // boundary above it stays price-directed, so this is the LEAFNESS half
        // of the rule alone -- the case that would be missed if the rule were
        // written as "the role must be priceSubproblem" and nothing more.
        pf_ProblemDefinition base;
        expectAccept(substitute(kMidTemplate, "__MID_PLACEMENT__",
                                "\"placement\": { \"explicit\": { \"serviceIds\": [1048] } },"),
                     "the mid base is valid before the one change", base);

        expectRefusal(
            substitute(kMidTemplate, "__MID_PLACEMENT__",
                       "\"placement\": { \"local\": { \"blockId\": 1048 } },"),
            "local on a mid",
            "placement.local_role_invalid",
            "/placement/local");
    }

    std::cout << "-- 9. a local placement under a resource_directed boundary\n";
    {
        // A REAL BENDERS LEAF, from its own valid base. The node is a
        // well-formed resourceSubproblem at a leaf position, so the role rule
        // has nothing to say about it, and its engine is clp, which the local
        // engine rule also allows. One fact changed, one code drawn -- which is
        // what makes the boundary rule worth having as a separate code, and is
        // the outcome the LR plan's own d3-dwben-local-leaf config expects.
        pf_ProblemDefinition base;
        expectAccept(substitute(kResourceTemplate, "__ROBOT_PLACEMENT__",
                                "\"placement\": { \"explicit\": { \"serviceIds\": [10038] } },"),
                     "the resource base is valid before the one change", base);

        expectRefusal(
            substitute(kResourceTemplate, "__ROBOT_PLACEMENT__",
                       "\"placement\": { \"local\": { \"blockId\": 10038 } },"),
            "local under a Benders boundary",
            "placement.local_boundary_invalid",
            "/placement/local");
    }

    std::cout << "-- 10. a solver.guarantee on a local binding\n";
    expectRefusal(
        documentWith("\"placement\": { \"local\": { \"blockId\": 10058 } },"
                     "\"solver\": { \"kind\": \"cpu\", \"engine\": \"highs\", \"options\": {}, "
                     "\"guarantee\": { \"requirement\": \"exact_required\", "
                     "\"onUncertified\": { \"action\": \"refuse\" } } },"),
        "local + guarantee",
        "placement.local_guarantee_unsupported");

    std::cout << "-- 11. local as an 'auto' alternative\n";
    expectRefusal(
        documentWith("\"placement\": { \"auto\": [ { \"local\": { \"blockId\": 10058 } } ] },"),
        "local inside auto",
        "placement.local_in_auto");

    std::cout << "-- 12. a block id colliding with another node's service id\n";
    // ONE NAMESPACE, ONE RULE. The block id and the service id are the same
    // number in the same space -- the builder makes one physical node per
    // unique id either way -- so the EXISTING duplicate rule covers the new
    // spelling, and this asserts that it does rather than that a new rule is
    // written.
    expectRefusal(
        documentWith("\"placement\": { \"local\": { \"blockId\": 10048 } },"),
        "local block 10048 against explicit service 10048",
        "topology.service_id_duplicate");
}

//--------------------------------------------------------------------------
// 13. THE FIXTURE ON DISK.
//
// The in-memory cases above prove the rules; this proves that the document an
// author actually writes -- inline models, file-sourced data, a real oracle --
// carries the mark through the real file path.
//--------------------------------------------------------------------------
void caseFixture()
{
    std::cout << "-- 13. tests/fixtures/lr/local_leaf, from disk\n";
#ifndef PF_PROBLEM_INPUT_SOURCE_DIR
    check(false, "the fixture case needs PF_PROBLEM_INPUT_SOURCE_DIR");
    return;
#else
    const std::string root =
        std::string(PF_PROBLEM_INPUT_SOURCE_DIR) + "/tests/fixtures/lr/local_leaf";
    const std::string path = root + "/definition.problem.json";

    std::ifstream input(path, std::ios::binary);
    if (!input)
    {
        check(false, "the fixture is readable at " + path);
        return;
    }
    std::ostringstream buffer;
    buffer << input.rdbuf();

    pf_ProblemInput_Options options;
    options.sourceRoot = root;
    pf_ProblemDefinition parsed;
    pf_ProblemInput_Report report;
    const pf_Status status =
        pf_ProblemInput::parseProblemText(buffer.str(), parsed, report, options);
    check(status.ok(), "the fixture validates (report: " + report.toText() + ")");
    if (!status.ok()) return;

    const pf_PlacementSpec& local =
        parsed.findNode("child_a")->services.at(pf_ServiceRole::PriceSubproblem).placement;
    check(local.mode == pf_PlacementSpec::Mode::Local && local.localBlockId == 10058ULL,
          "the fixture's child_a is LOCAL on block 10058");

    pf_ProblemGraph graph;
    pf_ProblemGraph_Builder builder;
    pf_ProblemInput_Report buildReport;
    const pf_Status built = builder.build(parsed, makeOptions(), graph, buildReport);
    check(built.ok(), "the fixture's graph builds (report: " + buildReport.toText() + ")");
    if (!built.ok()) return;

    pf_Subprob_Module* localModule = subproblemModuleFor(graph, "child_a");
    pf_Subprob_Module* remoteModule = subproblemModuleFor(graph, "child_b");
    check(localModule && attributeOf(*localModule, "pf.solve_location") == "local",
          "the fixture's child_a module carries pf.solve_location=local");
    check(remoteModule && attributeOf(*remoteModule, "pf.solve_location") == "<absent>",
          "the fixture's child_b module carries none");
    // The compatibility answer is true of the whole feature -- the designation
    // and the local solve both run -- and the assertion is the compatibility
    // RATCHET's witness for this document.
    check(graph.compatibleWithCurrentRuntime,
          "the fixture's graph is compatible: designation, staging and the "
          "in-process solve are all executable on this build");
#endif
}

} // namespace

int main()
{
    std::cout << "placement.local: designation, mark, and refusals\n\n";

    caseParseAndCanonicalize();
    caseDefaultEngine();
    caseGraphMark();
    caseNegatives();
    caseFixture();

    std::cout << "\n" << (g_Checks - g_Failures) << "/" << g_Checks << " checks passed\n";
    return g_Failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
