//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
// Standalone tests for the DDS-free problem-input library.

// these checks are assert()s, and a check is never compiled away: a build that defines NDEBUG keeps them
#undef NDEBUG
#include "pf_ProblemInput_Manager.h"
#include "pf_RuntimeTopology.h"

#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstdlib>   // setenv/unsetenv, to pin the cuopt probe's refusing branch
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

namespace
{

std::string examplePath(const char* name)
{
#ifdef PF_PROBLEM_INPUT_SOURCE_DIR
    return std::string(PF_PROBLEM_INPUT_SOURCE_DIR) + "/examples/" + name;
#else
    return std::string("examples/") + name;
#endif
}

// The nested-mixed schema-legality document, kept among the fixtures. Its promotion chain couples through variables:
// a resource boundary's coupling column is a declared variable, and a chain keeps one kind.
std::string legalityFixturePath()
{
#ifdef PF_PROBLEM_INPUT_SOURCE_DIR
    return std::string(PF_PROBLEM_INPUT_SOURCE_DIR) + "/tests/fixtures/pf_problem_nested_mixed_legality.json";
#else
    return std::string("tests/fixtures/pf_problem_nested_mixed_legality.json");
#endif
}

void require(const pf_Status& status, const pf_ProblemInput_Report& report)
{
    if (!status)
    {
        std::cerr << report.toText();
        if (status.error()) std::cerr << status.error()->message << '\n';
        std::abort();
    }
}

void writeTextFile(const std::filesystem::path& path, const std::string& text)
{
    std::filesystem::create_directories(path.parent_path());
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    assert(output);
    output << text;
    assert(output);
}

bool hasDiagnostic(const pf_ProblemInput_Report& report, const std::string& code)
{
    for (const auto& diagnostic : report.diagnostics())
    {
        if (diagnostic.code == code) return true;
    }
    return false;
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

pf_ProblemBoundarySpec makePriceBoundary(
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

/**
 * A three-level price-directed tree, used for command target expansion and for
 * the update-vs-running rules.
 *
 *   root
 *     +-- mid_a          (Mid: price subproblem upward, price master downward)
 *     |     +-- leaf_a1
 *     |     +-- leaf_a2
 *     +-- mid_b
 *           +-- leaf_b1
 *
 * Boundary IDs are ordered e1..e5 so the child vector of every parent is in the
 * intended left-to-right order: boundaries live in an ordered map, so the ID
 * order IS the traversal order and the expected pre-order below is exact
 * rather than incidental.
 */
pf_ProblemDefinition makeThreeLevelTree()
{
    pf_ProblemDefinition problem;
    problem.problemId = "three_level_tree";
    problem.version = "1.0.0";
    problem.rootNodeId = "root";

    pf_ProblemModelSpec master;
    master.id = "master_model";
    master.source.kind = pf_SourceKind::Inline;
    master.source.inlineText = "var m real >= 0;\nminimize mc: m;\n";
    problem.models.emplace(master.id, master);

    pf_ProblemModelSpec sub;
    sub.id = "sub_model";
    sub.source.kind = pf_SourceKind::Inline;
    sub.source.inlineText = "var s real >= 0;\nminimize sc: s;\n";
    problem.models.emplace(sub.id, sub);

    pf_ProblemNodeSpec root;
    root.id = "root";
    root.role = pf_ProblemNodeRole::Master;
    root.level = 0U;
    root.services.emplace(
        pf_ServiceRole::PriceMaster,
        makeService(pf_ServiceRole::PriceMaster, "master_model", 5001U));
    problem.nodes.emplace(root.id, root);

    const char* midIds[2] = {"mid_a", "mid_b"};
    std::uint64_t serviceId = 5100U;
    for (int index = 0; index < 2; ++index)
    {
        pf_ProblemNodeSpec mid;
        mid.id = midIds[index];
        mid.role = pf_ProblemNodeRole::Mid;
        mid.level = 1U;
        mid.services.emplace(
            pf_ServiceRole::PriceSubproblem,
            makeService(pf_ServiceRole::PriceSubproblem, "sub_model", serviceId++));
        mid.services.emplace(
            pf_ServiceRole::PriceMaster,
            makeService(pf_ServiceRole::PriceMaster, "master_model", serviceId++));
        problem.nodes.emplace(mid.id, mid);
    }

    const char* leafIds[3] = {"leaf_a1", "leaf_a2", "leaf_b1"};
    for (int index = 0; index < 3; ++index)
    {
        pf_ProblemNodeSpec leaf;
        leaf.id = leafIds[index];
        leaf.role = pf_ProblemNodeRole::Subproblem;
        leaf.level = 2U;
        leaf.services.emplace(
            pf_ServiceRole::PriceSubproblem,
            makeService(pf_ServiceRole::PriceSubproblem, "sub_model", serviceId++));
        problem.nodes.emplace(leaf.id, leaf);
    }

    problem.boundaries.emplace("e1_root_mid_a", makePriceBoundary("e1_root_mid_a", "root", "mid_a"));
    problem.boundaries.emplace("e2_root_mid_b", makePriceBoundary("e2_root_mid_b", "root", "mid_b"));
    problem.boundaries.emplace("e3_mid_a_leaf_a1", makePriceBoundary("e3_mid_a_leaf_a1", "mid_a", "leaf_a1"));
    problem.boundaries.emplace("e4_mid_a_leaf_a2", makePriceBoundary("e4_mid_a_leaf_a2", "mid_a", "leaf_a2"));
    problem.boundaries.emplace("e5_mid_b_leaf_b1", makePriceBoundary("e5_mid_b_leaf_b1", "mid_b", "leaf_b1"));
    return problem;
}

pf_ProblemCommand makeCommand(
    const std::string& id,
    const std::string& problemId,
    pf_ProblemCommandVerb verb)
{
    pf_ProblemCommand command;
    command.commandId = id;
    command.problemId = problemId;
    command.verb = verb;
    return command;
}

/** A JSON-patch update carrying one operation. */
pf_ProblemUpdate makePatchUpdate(
    const std::string& id,
    const std::string& problemId,
    std::uint64_t baseRevision,
    pf_JsonValue::Array operations,
    pf_InterruptDirective interrupt = pf_InterruptDirective::Auto)
{
    pf_ProblemUpdate update;
    update.updateId = id;
    update.problemId = problemId;
    update.baseRevision = baseRevision;
    update.mode = pf_ProblemUpdateMode::JsonPatch;
    update.interrupt = interrupt;
    update.payload = pf_JsonValue(std::move(operations));
    return update;
}

pf_JsonValue makeOperation(
    const char* op,
    const std::string& path,
    const pf_JsonValue& value)
{
    pf_JsonValue::Object operation;
    operation.emplace("op", op);
    operation.emplace("path", path);
    operation.emplace("value", value);
    return pf_JsonValue(std::move(operation));
}

pf_JsonValue makeRemoveOperation(const std::string& path)
{
    pf_JsonValue::Object operation;
    operation.emplace("op", "remove");
    operation.emplace("path", path);
    return pf_JsonValue(std::move(operation));
}

std::string joinIds(const std::vector<std::string>& ids)
{
    std::string text;
    for (std::size_t index = 0U; index < ids.size(); ++index)
    {
        if (index != 0U) text += ",";
        text += ids[index];
    }
    return text;
}

//---------------------------------------------------------------------------
// The codec's interim guards, read against a scratch copy of the
// bh2 fixture smoke-d2-dw with ONE edit applied to its files.
//---------------------------------------------------------------------------
std::string readWhole(const std::filesystem::path& path)
{
    std::ifstream input(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
}

void replaceAll(std::string& text, const std::string& from, const std::string& to)
{
    for (std::size_t at = text.find(from); at != std::string::npos; at = text.find(from, at + to.size()))
    {
        text.replace(at, from.size(), to);
    }
}

// A copy of smoke-d2-dw under root/tag with every occurrence of `from`
// replaced by `to` in the document, Pf.zpl and subprobs.data (the template
// is renamed with it), then subprobs.data overwritten when `subprobs` is set.
pf_ProblemInput_Report readSmokeVariant(
    const std::filesystem::path& root,
    const std::string& tag,
    const std::string& from,
    const std::string& to,
    const std::string* subprobs = nullptr)
{
    namespace fs = std::filesystem;
#ifdef PF_PROBLEM_INPUT_SOURCE_DIR
    const fs::path source = fs::path(PF_PROBLEM_INPUT_SOURCE_DIR) / "tests/fixtures/bh2/smoke-d2-dw";
#else
    const fs::path source = fs::path("tests/fixtures/bh2/smoke-d2-dw");
#endif
    const fs::path dir = root / tag;
    fs::create_directories(dir);
    for (const char* name : {"definition.problem.json", "Pf.zpl", "subprobs.data", "L0_sub.zpl"})
    {
        std::string text = readWhole(source / name);
        std::string target = name;
        if (!from.empty())
        {
            if (std::string(name) != "L0_sub.zpl") replaceAll(text, from, to);
            replaceAll(target, from, to);
        }
        if (subprobs != nullptr && std::string(name) == "subprobs.data") text = *subprobs;
        // A JSON document spells a tab as \t; the file name on disk carries it.
        if (std::string(name) == "definition.problem.json") replaceAll(text, "\t", "\\t");
        writeTextFile(dir / target, text);
    }
    pf_ProblemDefinition parsed;
    pf_ProblemInput_Report report;
    (void)pf_ProblemInput::readProblemFile((dir / "definition.problem.json").string(), parsed, report);
    return report;
}

std::string reportLine(const pf_ProblemInput_Report& report, const std::string& code)
{
    for (const auto& diagnostic : report.diagnostics())
    {
        if (diagnostic.code == code) return diagnostic.message;
    }
    return std::string();
}

// A source file name with whitespace or a comma.
void testFileNameIsOneGraphMapField(const std::filesystem::path& root)
{
    const pf_ProblemInput_Report clean = readSmokeVariant(root, "fn_clean", "", "");
    if (!clean.ok()) std::cerr << clean.toText();
    assert(clean.ok());

    const pf_ProblemInput_Report space = readSmokeVariant(root, "fn_space", "L0_sub.zpl", "L0 sub.zpl");
    assert(hasDiagnostic(space, "resource.file_name_invalid"));
    assert(reportLine(space, "resource.file_name_invalid").find("'L0 sub.zpl' contains a space") != std::string::npos);

    const pf_ProblemInput_Report tab = readSmokeVariant(root, "fn_tab", "L0_sub.zpl", "L0\tsub.zpl");
    assert(hasDiagnostic(tab, "resource.file_name_invalid"));
    assert(reportLine(tab, "resource.file_name_invalid").find("contains a tab") != std::string::npos);

    const pf_ProblemInput_Report comma = readSmokeVariant(root, "fn_comma", "L0_sub.zpl", "L0,sub.zpl");
    assert(hasDiagnostic(comma, "resource.file_name_invalid"));
    assert(reportLine(comma, "resource.file_name_invalid").find("contains a comma") != std::string::npos);
    // The file still resolves: no read failure beside the refusal.
    assert(!hasDiagnostic(comma, "source.read_failed"));
}

// An explicit service id above 2^63-1.
void testServiceIdBound(const std::filesystem::path& root)
{
    const pf_ProblemInput_Report atBound =
        readSmokeVariant(root, "id_max", "20048", "9223372036854775807");
    if (!atBound.ok()) std::cerr << atBound.toText();
    assert(atBound.ok());

    const pf_ProblemInput_Report above =
        readSmokeVariant(root, "id_2p63", "20048", "9223372036854775808");
    assert(hasDiagnostic(above, "placement.service_id_out_of_range"));
    const std::string line = reportLine(above, "placement.service_id_out_of_range");
    assert(line.find("9223372036854775808 exceeds 9223372036854775807") != std::string::npos);

    const pf_ProblemInput_Report top =
        readSmokeVariant(root, "id_2p64m1", "20048", "18446744073709551615");
    assert(hasDiagnostic(top, "placement.service_id_out_of_range"));
    assert(reportLine(top, "placement.service_id_out_of_range").find("18446744073709551615") !=
           std::string::npos);
}

// A per_service_id resource lists ids only.
void testPerServiceIdContentIsIdsOnly(const std::filesystem::path& root)
{
    const std::string twoColumns = "20048 3.5\n20038\n";
    const pf_ProblemInput_Report refused =
        readSmokeVariant(root, "psid_two_columns", "", "", &twoColumns);
    assert(hasDiagnostic(refused, "data.per_service_id_content"));
    const std::string line = reportLine(refused, "data.per_service_id_content");
    assert(line.find("line 1 reads `20048 3.5`") != std::string::npos);

    const std::string blanks = "20048\n\n  20038 \r\n\r\n";
    const pf_ProblemInput_Report accepted =
        readSmokeVariant(root, "psid_blanks", "", "", &blanks);
    if (!accepted.ok()) std::cerr << accepted.toText();
    assert(accepted.ok());

    const std::string crlf = "20048\r\n20038\r\n";
    assert(readSmokeVariant(root, "psid_crlf", "", "", &crlf).ok());

    const std::string word = "20048\nleaf_b\n";
    const pf_ProblemInput_Report named = readSmokeVariant(root, "psid_word", "", "", &word);
    assert(reportLine(named, "data.per_service_id_content").find("line 2 reads `leaf_b`") !=
           std::string::npos);
}

} // namespace

// solver.limits on a binding, resources.models.<id>.limits
// as the template default, perServiceId as the instance override; the
// resolution per key; the bounds; the refusals; the byte-stability contract.
void testLimits()
{
    const pf_JsonValue base = pf_ProblemInput::toJson(makeThreeLevelTree());
    const std::string leafA1 = "/topology/nodes/leaf_a1/services/priceSubproblem/solver";
    const std::string leafA2 = "/topology/nodes/leaf_a2/services/priceSubproblem/solver";
    const std::string midA = "/topology/nodes/mid_a/services/priceMaster/solver";

    // A document declaring nothing canonicalizes with no 'limits' anywhere.
    pf_ProblemDefinition plain;
    pf_ProblemInput_Report plainReport;
    require(pf_ProblemInput::parseProblemValue(base, plain, plainReport), plainReport);
    assert(plain.canonicalDocument.dump(0).find("\"limits\"") == std::string::npos);

    // The template default 7 (and readiness 9) on sub_model; leaf_a1's binding
    // 3 with its own instance 5104 -> 2; mid_a's master an inner bound 1.
    pf_JsonValue document = base;
    pf_JsonValue modelLimits = pf_JsonValue::object();
    modelLimits["replyTimeoutSeconds"] = pf_JsonValue(std::uint64_t(7));
    modelLimits["readinessSeconds"] = pf_JsonValue(std::uint64_t(9));
    (*document.findPointer("/resources/models/sub_model"))["limits"] = modelLimits;
    pf_JsonValue bindingLimits = pf_JsonValue::object();
    bindingLimits["replyTimeoutSeconds"] = pf_JsonValue(std::uint64_t(3));
    pf_JsonValue instance = pf_JsonValue::object();
    instance["replyTimeoutSeconds"] = pf_JsonValue(std::uint64_t(2));
    pf_JsonValue instances = pf_JsonValue::object();
    instances["5104"] = instance;
    bindingLimits["perServiceId"] = instances;
    (*document.findPointer(leafA1))["limits"] = bindingLimits;
    pf_JsonValue midLimits = pf_JsonValue::object();
    midLimits["innerIterationBound"] = pf_JsonValue(std::uint64_t(1));
    (*document.findPointer(midA))["limits"] = midLimits;

    pf_ProblemDefinition declared;
    pf_ProblemInput_Report declaredReport;
    require(pf_ProblemInput::parseProblemValue(document, declared, declaredReport), declaredReport);
    assert(declared.contentHash != plain.contentHash);

    const pf_ProblemServiceBindingSpec& a1 =
        declared.findNode("leaf_a1")->services.at(pf_ServiceRole::PriceSubproblem);
    const pf_ProblemServiceBindingSpec& a2 =
        declared.findNode("leaf_a2")->services.at(pf_ServiceRole::PriceSubproblem);
    const pf_ProblemServiceBindingSpec& mid =
        declared.findNode("mid_a")->services.at(pf_ServiceRole::PriceMaster);

    const pf_ResolvedLimits atInstance = pf_ProblemInput::resolveLimits(declared, a1, 5104U);
    assert(atInstance.replyTimeoutSeconds.declared && atInstance.replyTimeoutSeconds.value == 2U);
    assert(atInstance.replyTimeoutSeconds.source == pf_LimitSource::Instance);
    // Per key independently: the instance names no readiness, so the model's.
    assert(atInstance.readinessSeconds.declared && atInstance.readinessSeconds.value == 9U);
    assert(atInstance.readinessSeconds.source == pf_LimitSource::Model);

    const pf_ResolvedLimits atBinding = pf_ProblemInput::resolveLimits(declared, a1, 0U);
    assert(atBinding.replyTimeoutSeconds.value == 3U);
    assert(atBinding.replyTimeoutSeconds.source == pf_LimitSource::Binding);

    const pf_ResolvedLimits atModel = pf_ProblemInput::resolveLimits(declared, a2, 5105U);
    assert(atModel.replyTimeoutSeconds.declared && atModel.replyTimeoutSeconds.value == 7U);
    assert(atModel.replyTimeoutSeconds.source == pf_LimitSource::Model);
    assert(!atModel.innerIterationBound.declared);
    assert(atModel.innerIterationBound.source == pf_LimitSource::Document);

    const pf_ResolvedLimits atMid = pf_ProblemInput::resolveLimits(declared, mid, 5101U);
    assert(atMid.innerIterationBound.declared && atMid.innerIterationBound.value == 1U);
    assert(!atMid.replyTimeoutSeconds.declared);
    assert(atMid.replyTimeoutSeconds.source == pf_LimitSource::Environment);
    assert(std::string(pf_ProblemInput::toString(atMid.replyTimeoutSeconds.source)) == "environment");

    // The canonical round trip keeps every declared key and nothing else.
    pf_ProblemDefinition again;
    pf_ProblemInput_Report againReport;
    require(pf_ProblemInput::parseProblemValue(declared.canonicalDocument, again, againReport), againReport);
    assert(again.canonicalDocument.dump(2) == declared.canonicalDocument.dump(2));
    assert(again.contentHash == declared.contentHash);
    assert(declared.canonicalDocument.findPointer(leafA1 + "/limits/perServiceId/5104/replyTimeoutSeconds") != nullptr);
    assert(declared.canonicalDocument.findPointer(leafA1 + "/limits/readinessSeconds") == nullptr);
    assert(declared.canonicalDocument.findPointer("/resources/models/sub_model/limits/readinessSeconds") != nullptr);

    // The refusals: each one key, each its code.
    struct Refusal { std::string pointer; std::string key; pf_JsonValue value; std::string code; };
    std::vector<Refusal> refusals;
    refusals.push_back({leafA1 + "/limits", "replyTimeoutSeconds", pf_JsonValue(std::uint64_t(0)), "schema.minimum"});
    refusals.push_back({leafA1 + "/limits", "replyTimeoutSeconds", pf_JsonValue(std::uint64_t(86401)), "schema.maximum"});
    refusals.push_back({leafA1 + "/limits", "readinessSeconds", pf_JsonValue(std::uint64_t(3601)), "schema.maximum"});
    refusals.push_back({leafA1 + "/limits", "innerIterationBound", pf_JsonValue(std::uint64_t(0)), "schema.minimum"});
    refusals.push_back({leafA1 + "/limits", "replyTimeoutSeconds", pf_JsonValue("3"), "schema.type"});
    // The two time limits are keys too, each [1, 86400].
    refusals.push_back({leafA1 + "/limits", "engineTimeLimitSeconds", pf_JsonValue(std::uint64_t(0)), "schema.minimum"});
    refusals.push_back({leafA1 + "/limits", "engineTimeLimitSeconds", pf_JsonValue(std::uint64_t(86401)), "schema.maximum"});
    refusals.push_back({midA + "/limits", "innerTimeLimitSeconds", pf_JsonValue(std::uint64_t(0)), "schema.minimum"});
    refusals.push_back({midA + "/limits", "innerTimeLimitSeconds", pf_JsonValue(std::uint64_t(86401)), "schema.maximum"});
    refusals.push_back({leafA1 + "/limits", "engineTimeLimitSeconds", pf_JsonValue("2"), "schema.type"});
    refusals.push_back({leafA1 + "/limits/perServiceId", "05104", pf_JsonValue::object(), "schema.type"});
    refusals.push_back({leafA1 + "/limits/perServiceId", "leaf", pf_JsonValue::object(), "schema.type"});
    refusals.push_back({"/resources/models/sub_model/limits", "perServiceId", pf_JsonValue::object(), "schema.unknown_property"});
    for (const Refusal& refusal : refusals)
    {
        pf_JsonValue bad = document;
        (*bad.findPointer(refusal.pointer))[refusal.key] = refusal.value;
        pf_ProblemDefinition refused;
        pf_ProblemInput_Report refusedReport;
        const pf_Status status = pf_ProblemInput::parseProblemValue(bad, refused, refusedReport);
        const bool named = hasDiagnostic(refusedReport, refusal.code);
        std::cout << "limits1 refusal " << refusal.pointer << "/" << refusal.key << ": "
                  << (status ? "accepted" : "refused") << " " << refusal.code
                  << (named ? " named" : " NOT named") << "\n";
        assert(!status);
        assert(named);
    }
}

// THE TWO TIME LIMITS, resolved as the other limit keys are --
// instance, else binding, else model, per key -- with no default of last
// resort (undeclared, nothing is limited), round-tripped canonically, and
// emitted only where declared.
void testTimeLimits()
{
    const pf_JsonValue base = pf_ProblemInput::toJson(makeThreeLevelTree());
    const std::string leafA1 = "/topology/nodes/leaf_a1/services/priceSubproblem/solver";
    const std::string midA = "/topology/nodes/mid_a/services/priceMaster/solver";

    pf_JsonValue document = base;
    pf_JsonValue modelLimits = pf_JsonValue::object();
    modelLimits["engineTimeLimitSeconds"] = pf_JsonValue(std::uint64_t(9));
    (*document.findPointer("/resources/models/sub_model"))["limits"] = modelLimits;
    pf_JsonValue bindingLimits = pf_JsonValue::object();
    bindingLimits["engineTimeLimitSeconds"] = pf_JsonValue(std::uint64_t(2));
    pf_JsonValue instance = pf_JsonValue::object();
    instance["engineTimeLimitSeconds"] = pf_JsonValue(std::uint64_t(4));
    pf_JsonValue instances = pf_JsonValue::object();
    instances["5104"] = instance;
    bindingLimits["perServiceId"] = instances;
    (*document.findPointer(leafA1))["limits"] = bindingLimits;
    pf_JsonValue midLimits = pf_JsonValue::object();
    midLimits["innerTimeLimitSeconds"] = pf_JsonValue(std::uint64_t(60));
    (*document.findPointer(midA))["limits"] = midLimits;

    pf_ProblemDefinition declared;
    pf_ProblemInput_Report declaredReport;
    require(pf_ProblemInput::parseProblemValue(document, declared, declaredReport), declaredReport);

    const pf_ProblemServiceBindingSpec& a1 =
        declared.findNode("leaf_a1")->services.at(pf_ServiceRole::PriceSubproblem);
    const pf_ProblemServiceBindingSpec& a2 =
        declared.findNode("leaf_a2")->services.at(pf_ServiceRole::PriceSubproblem);
    const pf_ProblemServiceBindingSpec& mid =
        declared.findNode("mid_a")->services.at(pf_ServiceRole::PriceMaster);

    const pf_ResolvedLimits atInstance = pf_ProblemInput::resolveLimits(declared, a1, 5104U);
    assert(atInstance.engineTimeLimitSeconds.declared && atInstance.engineTimeLimitSeconds.value == 4U);
    assert(atInstance.engineTimeLimitSeconds.source == pf_LimitSource::Instance);
    const pf_ResolvedLimits atBinding = pf_ProblemInput::resolveLimits(declared, a1, 0U);
    assert(atBinding.engineTimeLimitSeconds.value == 2U);
    assert(atBinding.engineTimeLimitSeconds.source == pf_LimitSource::Binding);
    const pf_ResolvedLimits atModel = pf_ProblemInput::resolveLimits(declared, a2, 5105U);
    assert(atModel.engineTimeLimitSeconds.declared && atModel.engineTimeLimitSeconds.value == 9U);
    assert(atModel.engineTimeLimitSeconds.source == pf_LimitSource::Model);
    assert(!atModel.innerTimeLimitSeconds.declared);
    const pf_ResolvedLimits atMid = pf_ProblemInput::resolveLimits(declared, mid, 5101U);
    assert(atMid.innerTimeLimitSeconds.declared && atMid.innerTimeLimitSeconds.value == 60U);
    assert(atMid.innerTimeLimitSeconds.source == pf_LimitSource::Binding);
    assert(!atMid.engineTimeLimitSeconds.declared);

    pf_ProblemDefinition again;
    pf_ProblemInput_Report againReport;
    require(pf_ProblemInput::parseProblemValue(declared.canonicalDocument, again, againReport), againReport);
    assert(again.contentHash == declared.contentHash);
    assert(declared.canonicalDocument.findPointer(leafA1 + "/limits/perServiceId/5104/engineTimeLimitSeconds") != nullptr);
    assert(declared.canonicalDocument.findPointer(midA + "/limits/innerTimeLimitSeconds") != nullptr);
    assert(declared.canonicalDocument.findPointer(leafA1 + "/limits/innerTimeLimitSeconds") == nullptr);
    std::cout << "limits2 time limits: instance 4, binding 2, model 9, mid 60 -- resolved and round-tripped\n";
}

// THE PRICING-CALL CEILING, a master's limit, resolved as
// the other limit keys are -- instance, else binding, else model -- in
// [1, 1000000000], round-tripped canonically and emitted only where declared;
// the minimum, the maximum and an unknown key beside it refused by name.
void testPricingCallCeiling()
{
    const pf_JsonValue base = pf_ProblemInput::toJson(makeThreeLevelTree());
    const std::string root = "/topology/nodes/root/services/priceMaster/solver";
    const std::string midA = "/topology/nodes/mid_a/services/priceMaster/solver";

    // The template default 50000 on master_model; the root's binding 200;
    // mid_a's master instance 5101 -> 1000000000, the largest the key takes.
    pf_JsonValue document = base;
    pf_JsonValue modelLimits = pf_JsonValue::object();
    modelLimits["pricingCallCeiling"] = pf_JsonValue(std::uint64_t(50000));
    (*document.findPointer("/resources/models/master_model"))["limits"] = modelLimits;
    pf_JsonValue rootLimits = pf_JsonValue::object();
    rootLimits["pricingCallCeiling"] = pf_JsonValue(std::uint64_t(200));
    (*document.findPointer(root))["limits"] = rootLimits;
    pf_JsonValue instance = pf_JsonValue::object();
    instance["pricingCallCeiling"] = pf_JsonValue(std::uint64_t(1000000000));
    pf_JsonValue instances = pf_JsonValue::object();
    instances["5101"] = instance;
    pf_JsonValue midLimits = pf_JsonValue::object();
    midLimits["perServiceId"] = instances;
    (*document.findPointer(midA))["limits"] = midLimits;

    pf_ProblemDefinition declared;
    pf_ProblemInput_Report declaredReport;
    require(pf_ProblemInput::parseProblemValue(document, declared, declaredReport), declaredReport);

    const pf_ProblemServiceBindingSpec& rootMaster =
        declared.findNode("root")->services.at(pf_ServiceRole::PriceMaster);
    const pf_ProblemServiceBindingSpec& midAMaster =
        declared.findNode("mid_a")->services.at(pf_ServiceRole::PriceMaster);
    const pf_ProblemServiceBindingSpec& midBMaster =
        declared.findNode("mid_b")->services.at(pf_ServiceRole::PriceMaster);
    const pf_ProblemServiceBindingSpec& leaf =
        declared.findNode("leaf_a1")->services.at(pf_ServiceRole::PriceSubproblem);

    const pf_ResolvedLimits atBinding = pf_ProblemInput::resolveLimits(declared, rootMaster, 5001U);
    assert(atBinding.pricingCallCeiling.declared && atBinding.pricingCallCeiling.value == 200U);
    assert(atBinding.pricingCallCeiling.source == pf_LimitSource::Binding);
    const pf_ResolvedLimits atInstance = pf_ProblemInput::resolveLimits(declared, midAMaster, 5101U);
    assert(atInstance.pricingCallCeiling.declared && atInstance.pricingCallCeiling.value == 1000000000U);
    assert(atInstance.pricingCallCeiling.source == pf_LimitSource::Instance);
    const pf_ResolvedLimits atModel = pf_ProblemInput::resolveLimits(declared, midBMaster, 5103U);
    assert(atModel.pricingCallCeiling.declared && atModel.pricingCallCeiling.value == 50000U);
    assert(atModel.pricingCallCeiling.source == pf_LimitSource::Model);
    assert(!pf_ProblemInput::resolveLimits(declared, leaf, 5104U).pricingCallCeiling.declared);

    pf_ProblemDefinition again;
    pf_ProblemInput_Report againReport;
    require(pf_ProblemInput::parseProblemValue(declared.canonicalDocument, again, againReport), againReport);
    assert(again.canonicalDocument.dump(2) == declared.canonicalDocument.dump(2));
    assert(again.contentHash == declared.contentHash);
    assert(declared.canonicalDocument.findPointer(root + "/limits/pricingCallCeiling") != nullptr);
    assert(declared.canonicalDocument.findPointer(midA + "/limits/perServiceId/5101/pricingCallCeiling") != nullptr);
    assert(declared.canonicalDocument.findPointer("/resources/models/master_model/limits/pricingCallCeiling") != nullptr);
    assert(declared.canonicalDocument.findPointer(midA + "/limits/pricingCallCeiling") == nullptr);

    // The refusals: each one key, each its code.
    struct Refusal { std::string pointer; std::string key; pf_JsonValue value; std::string code; };
    std::vector<Refusal> refusals;
    refusals.push_back({root + "/limits", "pricingCallCeiling", pf_JsonValue(std::uint64_t(0)), "schema.minimum"});
    refusals.push_back({root + "/limits", "pricingCallCeiling", pf_JsonValue(std::uint64_t(1000000001)), "schema.maximum"});
    refusals.push_back({midA + "/limits/perServiceId/5101", "pricingCallCeiling", pf_JsonValue(std::uint64_t(0)), "schema.minimum"});
    refusals.push_back({"/resources/models/master_model/limits", "pricingCallCeiling", pf_JsonValue(std::uint64_t(1000000001)), "schema.maximum"});
    refusals.push_back({root + "/limits", "pricingCallCeiling", pf_JsonValue("200"), "schema.type"});
    refusals.push_back({root + "/limits", "pricingCallCeilings", pf_JsonValue(std::uint64_t(200)), "schema.unknown_property"});
    for (const Refusal& refusal : refusals)
    {
        pf_JsonValue bad = document;
        (*bad.findPointer(refusal.pointer))[refusal.key] = refusal.value;
        pf_ProblemDefinition refused;
        pf_ProblemInput_Report refusedReport;
        const pf_Status status = pf_ProblemInput::parseProblemValue(bad, refused, refusedReport);
        const bool named = hasDiagnostic(refusedReport, refusal.code);
        std::cout << "pricing-call ceiling refusal " << refusal.pointer << "/" << refusal.key << ": "
                  << (status ? "accepted" : "refused") << " " << refusal.code
                  << (named ? " named" : " NOT named") << "\n";
        assert(!status);
        assert(named);
    }
    std::cout << "pricing-call ceiling: binding 200, instance 1000000000, model 50000 -- resolved and round-tripped\n";
}

// THE PATCH VERB'S GRAMMAR AND ITS RESOLUTION. The
// document parses with its three target forms and its limits (a binding's
// limit ranges); every refusal is named; and against a snapshot of the three-level
// tree (5001 root; mid_a 5100/5101, mid_b 5102/5103; leaves 5104-5106, every
// leaf and every mid's subproblem half on sub_model, every master half on
// master_model) each target resolves to (its parent master, itself), a key no
// reader at a target reads is command.patch_unread, an unknown target
// command.target_unknown, and a snapshot without modelRefs refuses a template
// by name while still resolving nodes and instances.
void testPatchCommand()
{
    const auto parse = [](const std::string& text, pf_ProblemCommand& command, pf_ProblemInput_Report& report)
    {
        return pf_ProblemInput::parseCommandText(text, command, report);
    };
    const auto doc = [](const std::string& targets, const std::string& limits, const std::string& extra)
    {
        return std::string("{\"schemaVersion\": \"pf.problem_command.v1\", \"command\": {\"id\": \"p1\", "
                           "\"problemId\": \"three_level_tree\", \"verb\": \"patch\", \"targets\": ")
            + targets + (limits.empty() ? std::string() : ", \"limits\": " + limits) + extra + "}}";
    };

    // ACCEPTED: the three target forms, the five keys, a round trip.
    pf_ProblemCommand command;
    pf_ProblemInput_Report report;
    require(parse(doc("{\"nodeIds\": [\"mid_a\"], \"serviceIds\": [5104], \"modelRefs\": [\"master_model\"]}",
                      "{\"replyTimeoutSeconds\": 20}", ""), command, report), report);
    assert(command.verb == pf_ProblemCommandVerb::Patch);
    assert(command.targets.nodeIds.size() == 1U && command.targets.serviceIds.size() == 1U
           && command.targets.serviceIds.front() == 5104ULL && command.targets.modelRefs.size() == 1U);
    assert(command.limitsPresent && command.limits.hasReplyTimeoutSeconds && command.limits.replyTimeoutSeconds == 20U);
    pf_ProblemCommand again;
    require(parse(pf_ProblemInput::writeCommandText(command, 2), again, report), report);
    assert(pf_ProblemInput::writeCommandText(again, 2) == pf_ProblemInput::writeCommandText(command, 2));
    require(parse(doc("{\"serviceIds\": [5104]}", "{\"engineTimeLimitSeconds\": 1, \"innerTimeLimitSeconds\": 9, "
                      "\"readinessSeconds\": 3, \"innerIterationBound\": 2}", ""), command, report), report);
    assert(command.limits.hasEngineTimeLimitSeconds && command.limits.hasInnerTimeLimitSeconds
           && command.limits.hasReadinessSeconds && command.limits.hasInnerIterationBound);

    // REFUSED, each by name.
    const struct { const char* name; std::string text; const char* code; } refusals[] = {
        {"the verb's old list", "{\"schemaVersion\": \"pf.problem_command.v1\", \"command\": {\"id\": \"p1\", "
                                "\"problemId\": \"t\", \"verb\": \"patchx\", \"targets\": {\"all\": true}}}", "schema.enum"},
        {"targets.all", doc("{\"all\": true}", "{\"replyTimeoutSeconds\": 20}", ""), "schema.one_of"},
        {"no target", doc("{}", "{\"replyTimeoutSeconds\": 20}", ""), "schema.min_items"},
        {"applyToChildren", doc("{\"nodeIds\": [\"mid_a\"]}", "{\"replyTimeoutSeconds\": 20}", ", \"applyToChildren\": true"), "schema.const"},
        {"no limits", doc("{\"nodeIds\": [\"mid_a\"]}", "", ""), "schema.required"},
        {"empty limits", doc("{\"nodeIds\": [\"mid_a\"]}", "{}", ""), "schema.required"},
        {"perServiceId", doc("{\"nodeIds\": [\"mid_a\"]}", "{\"replyTimeoutSeconds\": 20, \"perServiceId\": {}}", ""), "schema.unknown_property"},
        {"below the range", doc("{\"nodeIds\": [\"mid_a\"]}", "{\"replyTimeoutSeconds\": 0}", ""), "schema.minimum"},
        {"above the range", doc("{\"nodeIds\": [\"mid_a\"]}", "{\"engineTimeLimitSeconds\": 86401}", ""), "schema.maximum"},
        {"limits on pause", "{\"schemaVersion\": \"pf.problem_command.v1\", \"command\": {\"id\": \"p1\", "
                            "\"problemId\": \"t\", \"verb\": \"pause\", \"targets\": {\"nodeIds\": [\"mid_a\"]}, "
                            "\"limits\": {\"replyTimeoutSeconds\": 20}}}", "schema.unknown_property"},
        {"serviceIds on pause", "{\"schemaVersion\": \"pf.problem_command.v1\", \"command\": {\"id\": \"p1\", "
                                "\"problemId\": \"t\", \"verb\": \"pause\", \"targets\": {\"serviceIds\": [5104]}}}", "schema.unknown_property"},
    };
    for (const auto& refusal : refusals)
    {
        pf_ProblemCommand refused;
        pf_ProblemInput_Report refusedReport;
        const bool accepted = static_cast<bool>(parse(refusal.text, refused, refusedReport));
        if (accepted || !hasDiagnostic(refusedReport, refusal.code))
        {
            std::cerr << "patch refusal '" << refusal.name << "' not named " << refusal.code << ":\n"
                      << refusedReport.toText();
        }
        assert(!accepted);
        assert(hasDiagnostic(refusedReport, refusal.code));
    }

    // THE RESOLUTION, against a snapshot that carries modelRefs.
    const pf_ProblemDefinition tree = makeThreeLevelTree();
    pf_RuntimeTopologySummary snapshot = pf_RuntimeTopology::fromDefinition(tree);
    assert(snapshot.nodes.at("leaf_a1").modelRefsKnown);
    assert(snapshot.nodes.at("leaf_a1").modelRefs == std::vector<std::string>({"sub_model"}));
    assert(snapshot.nodes.at("mid_a").modelRefs == std::vector<std::string>({"master_model", "sub_model"}));
    pf_RuntimeTopologySummary reparsed;
    const std::string snapshotText = pf_RuntimeTopology::writeText(snapshot, 2);
    require(pf_RuntimeTopology::parseText(snapshotText, reparsed, report), report);
    assert(pf_RuntimeTopology::writeText(reparsed, 2) == snapshotText);
    assert(reparsed.nodes.at("mid_b").modelRefsKnown);

    const auto resolve = [&](const std::string& targets, const std::string& limits,
                             const pf_RuntimeTopologySummary& against,
                             std::vector<pf_PatchAddress>& addresses, pf_ProblemInput_Report& resolveReport)
    {
        pf_ProblemCommand patch;
        require(parse(doc(targets, limits, ""), patch, resolveReport), resolveReport);
        return static_cast<bool>(pf_RuntimeTopology::resolvePatch(patch, tree, against, addresses, resolveReport));
    };
    std::vector<pf_PatchAddress> addresses;

    // nodeIds: a mid's reply limit is its parent's (the root), once per instance.
    assert(resolve("{\"nodeIds\": [\"mid_a\"]}", "{\"replyTimeoutSeconds\": 20}", snapshot, addresses, report));
    assert(addresses.size() == 2U);
    for (const pf_PatchAddress& address : addresses)
    {
        assert(address.readerServiceId == 5001ULL && address.readerNodeId == "root");
        assert(address.targetNodeId == "mid_a" && address.targetRole == pf_ProblemNodeRole::Mid);
        assert(address.limits.replyTimeoutSeconds == 20U);
    }
    // serviceIds: a leaf's engine limit goes to its parent (mid_a, both halves), to relay.
    assert(resolve("{\"serviceIds\": [5104]}", "{\"engineTimeLimitSeconds\": 1}", snapshot, addresses, report));
    assert(addresses.size() == 2U && addresses[0].targetServiceId == 5104ULL && addresses[0].targetNodeId == "leaf_a1"
           && addresses[0].readerNodeId == "mid_a" && addresses[0].readerServiceId == 5100ULL
           && addresses[1].readerServiceId == 5101ULL);
    // modelRefs: master_model names the root and both mids; readiness is every master's own;
    // the union with a named node is de-duplicated by service id.
    assert(resolve("{\"modelRefs\": [\"master_model\"], \"nodeIds\": [\"root\"]}", "{\"readinessSeconds\": 7}",
                   snapshot, addresses, report));
    assert(addresses.size() == 5U);
    assert(addresses[0].targetServiceId == 5001ULL && addresses[0].readerServiceId == 5001ULL);
    // A leaf's model names the mids' subproblem halves too: the engine is read by no mid.
    // The template takes the instances that read
    // the key (the leaves, each through its parent) and names the mids it skips.
    {
        pf_ProblemCommand templatePatch;
        require(parse(doc("{\"modelRefs\": [\"sub_model\"]}", "{\"engineTimeLimitSeconds\": 1}", ""), templatePatch, report), report);
        std::vector<pf_PatchSkip> skips;
        pf_ProblemInput_Report templateReport;
        assert(pf_RuntimeTopology::resolvePatch(templatePatch, tree, snapshot, addresses, templateReport, &skips));
        assert(!addresses.empty());
        for (const pf_PatchAddress& address : addresses)
        {
            assert(address.targetRole == pf_ProblemNodeRole::Subproblem && address.limits.hasEngineTimeLimitSeconds);
        }
        assert(!skips.empty());
        bool skippedMidA = false;
        for (const pf_PatchSkip& skip : skips)
        {
            assert(skip.role == pf_ProblemNodeRole::Mid && skip.key == "engineTimeLimitSeconds");
            if (skip.nodeId == "mid_a" && skip.serviceId == 5100ULL) skippedMidA = true;
        }
        assert(skippedMidA);
        // A key NO instance of the template reads is still refused, by the
        // template's name: master_model is the root's and the mids' masters,
        // and no master reads a leaf's engine limit.
        pf_ProblemCommand unreadPatch;
        require(parse(doc("{\"modelRefs\": [\"master_model\"]}", "{\"engineTimeLimitSeconds\": 4}", ""), unreadPatch, report), report);
        pf_ProblemInput_Report unreadReport;
        assert(!pf_RuntimeTopology::resolvePatch(unreadPatch, tree, snapshot, addresses, unreadReport, &skips));
        assert(hasDiagnostic(unreadReport, "command.patch_unread") && addresses.empty() && skips.empty());
        assert(unreadReport.toText().find("`engineTimeLimitSeconds` is read by no instance of template `master_model`")
               != std::string::npos);
        // nodeIds stay strict: the mid named by id is refused, as built.
        assert(!resolve("{\"nodeIds\": [\"mid_a\"]}", "{\"engineTimeLimitSeconds\": 1}", snapshot, addresses, report));
        assert(report.toText().find("`engineTimeLimitSeconds` is read by no node of role `mid` at `mid_a/5100`")
               != std::string::npos);
        // A RESOURCE mid reads innerIterationBound
        // (its round cap); innerTimeLimitSeconds stays Dantzig-Wolfe only.
        pf_RuntimeTopologySummary resourceMid = snapshot;
        resourceMid.nodes.at("mid_b").downParadigm = pf_DecompositionParadigm::ResourceDirected;
        assert(resolve("{\"nodeIds\": [\"mid_b\"]}", "{\"innerIterationBound\": 2}", resourceMid, addresses, report));
        assert(!addresses.empty() && addresses[0].readerServiceId == 5001ULL);
        assert(!resolve("{\"nodeIds\": [\"mid_b\"]}", "{\"innerTimeLimitSeconds\": 3}", resourceMid, addresses, report));
        assert(hasDiagnostic(report, "command.patch_unread"));
    }
    // EVERY template that names a
    // target counts it, whatever the order of the names and whether or not an
    // id names it too. On a snapshot shaped as pf003m is -- mid_a's two halves
    // on master_model and sub_model, leaf_a1 on sub_model alone, the root and
    // the other nodes on models of their own -- three shapes:
    {
        int b113Failures = 0;
        const auto expect = [&b113Failures](bool holds, const char* what)
        {
            if (!holds)
            {
                std::cerr << "FAIL  " << what << "\n";
                ++b113Failures;
            }
        };
        pf_RuntimeTopologySummary shaped = snapshot;
        for (auto& item : shaped.nodes) item.second.modelRefs = std::vector<std::string>({item.first + "_model"});
        shaped.nodes.at("mid_a").modelRefs = std::vector<std::string>({"master_model", "sub_model"});
        shaped.nodes.at("leaf_a1").modelRefs = std::vector<std::string>({"sub_model"});
        const auto shape = [&](const std::string& targets, const std::string& limits,
                               std::vector<pf_PatchSkip>& skips, pf_ProblemInput_Report& shapeReport)
        {
            pf_ProblemCommand patch;
            require(parse(doc(targets, limits, ""), patch, shapeReport), shapeReport);
            return static_cast<bool>(
                pf_RuntimeTopology::resolvePatch(patch, tree, shaped, addresses, shapeReport, &skips));
        };
        // Two templates that share an instance, for a key the shared instance
        // reads (the mid's own round bound): resolved in both orders for
        // mid_a, the leaf skipped once and named.
        for (const char* targets : {"{\"modelRefs\": [\"master_model\", \"sub_model\"]}",
                                    "{\"modelRefs\": [\"sub_model\", \"master_model\"]}"})
        {
            std::vector<pf_PatchSkip> skips;
            pf_ProblemInput_Report shapeReport;
            const bool resolved = shape(targets, "{\"innerIterationBound\": 3}", skips, shapeReport);
            if (!resolved) std::cerr << "B113 shape (i) " << targets << ":\n" << shapeReport.toText();
            expect(resolved, "cuopt1 CU-5 (i): two templates sharing a reading instance resolve in either order");
            expect(addresses.size() == 2U && addresses[0].targetNodeId == "mid_a" && addresses[1].targetNodeId == "mid_a",
                   "cuopt1 CU-5 (i): the patch reaches the shared instance's two halves");
            expect(skips.size() == 1U && skips[0].nodeId == "leaf_a1" && skips[0].key == "innerIterationBound",
                   "cuopt1 CU-5 (i): the leaf is skipped once and named");
        }
        // The same two templates for a key the shared instance does NOT read
        // (a leaf's engine limit): refused in both orders, by the template no
        // instance of which reads it.
        for (const char* targets : {"{\"modelRefs\": [\"sub_model\", \"master_model\"]}",
                                    "{\"modelRefs\": [\"master_model\", \"sub_model\"]}"})
        {
            std::vector<pf_PatchSkip> skips;
            pf_ProblemInput_Report shapeReport;
            const bool resolved = shape(targets, "{\"engineTimeLimitSeconds\": 1}", skips, shapeReport);
            expect(!resolved && addresses.empty() && skips.empty()
                       && shapeReport.toText().find("`engineTimeLimitSeconds` is read by no instance of template `master_model`")
                              != std::string::npos
                       && shapeReport.toText().find("template `sub_model`") == std::string::npos,
                   "cuopt1 CU-5 (ii): a template none of whose instances reads the key is refused in either order");
        }
        // A template named beside one of its instances by id: the instance
        // counts as a reader of the template, so the template's other
        // instance is skipped, not the patch refused.
        {
            std::vector<pf_PatchSkip> skips;
            pf_ProblemInput_Report shapeReport;
            const bool resolved = shape("{\"nodeIds\": [\"leaf_a1\"], \"modelRefs\": [\"sub_model\"]}",
                                        "{\"engineTimeLimitSeconds\": 1}", skips, shapeReport);
            if (!resolved) std::cerr << "B113 shape (iii):\n" << shapeReport.toText();
            expect(resolved && !addresses.empty() && addresses[0].targetNodeId == "leaf_a1",
                   "cuopt1 CU-5 (iii): a template named beside its instance by id counts that instance");
            expect(skips.size() == 2U && skips[0].nodeId == "mid_a" && skips[1].nodeId == "mid_a",
                   "cuopt1 CU-5 (iii): the template's other instance is skipped and named");
        }
        // The id still decides alone where it names an instance that does not
        // read the key: strict, as built.
        {
            std::vector<pf_PatchSkip> skips;
            pf_ProblemInput_Report shapeReport;
            expect(!shape("{\"nodeIds\": [\"mid_a\"], \"modelRefs\": [\"sub_model\"]}", "{\"engineTimeLimitSeconds\": 1}",
                          skips, shapeReport)
                       && shapeReport.toText().find("`engineTimeLimitSeconds` is read by no node of role `mid` at `mid_a/5100`")
                              != std::string::npos,
                   "cuopt1 CU-5: an instance named by id stays strict");
        }
        assert(b113Failures == 0);
    }
    // The other unread keys: a leaf's inner time, a root's reply, a leaf's readiness.
    assert(!resolve("{\"nodeIds\": [\"leaf_a1\"]}", "{\"innerTimeLimitSeconds\": 4}", snapshot, addresses, report));
    assert(hasDiagnostic(report, "command.patch_unread"));
    assert(!resolve("{\"nodeIds\": [\"root\"]}", "{\"replyTimeoutSeconds\": 4}", snapshot, addresses, report));
    assert(report.toText().find("`replyTimeoutSeconds` is read by no node of role `master` at `root/5001`")
           != std::string::npos);
    assert(!resolve("{\"nodeIds\": [\"leaf_b1\"]}", "{\"readinessSeconds\": 4}", snapshot, addresses, report));
    assert(hasDiagnostic(report, "command.patch_unread"));
    // A mid reads its own inner keys; the patch goes to its parent to be relayed.
    assert(resolve("{\"nodeIds\": [\"mid_b\"]}", "{\"innerIterationBound\": 2, \"innerTimeLimitSeconds\": 3}",
                   snapshot, addresses, report));
    assert(addresses.size() == 2U && addresses[0].readerServiceId == 5001ULL);
    // Unknown targets.
    assert(!resolve("{\"serviceIds\": [9999]}", "{\"replyTimeoutSeconds\": 4}", snapshot, addresses, report));
    assert(hasDiagnostic(report, "command.target_unknown"));
    assert(!resolve("{\"modelRefs\": [\"no_such_model\"]}", "{\"replyTimeoutSeconds\": 4}", snapshot, addresses, report));
    assert(hasDiagnostic(report, "command.target_unknown"));
    assert(!resolve("{\"nodeIds\": [\"ghost\"]}", "{\"replyTimeoutSeconds\": 4}", snapshot, addresses, report));
    assert(hasDiagnostic(report, "command.node_ref"));

    // A snapshot without modelRefs: nodes and instances resolve, a template is refused by name.
    pf_RuntimeTopologySummary older = snapshot;
    for (auto& item : older.nodes)
    {
        item.second.modelRefs.clear();
        item.second.modelRefsKnown = false;
    }
    assert(pf_RuntimeTopology::writeText(older, 2).find("\"modelRefs\"") == std::string::npos);
    assert(resolve("{\"nodeIds\": [\"leaf_a1\"], \"serviceIds\": [5105]}", "{\"replyTimeoutSeconds\": 4}",
                   older, addresses, report));
    assert(addresses.size() == 4U);
    assert(!resolve("{\"modelRefs\": [\"sub_model\"]}", "{\"replyTimeoutSeconds\": 4}", older, addresses, report));
    assert(hasDiagnostic(report, "command.target_unknown"));
    assert(report.toText().find("template 'sub_model'") != std::string::npos);
}

// THE SNAPSHOT'S WINDOW. Both
// fields round-trip; a summary that records none writes neither; one
// without the other, a negative or a third source word is
// refused by name.
void testSnapshotWindow()
{
    pf_ProblemInput_Report report;
    pf_RuntimeTopologySummary summary = pf_RuntimeTopology::fromDefinition(makeThreeLevelTree());
    const std::string older = pf_RuntimeTopology::writeText(summary, 2);
    assert(older.find("resultsWait") == std::string::npos);
    pf_RuntimeTopologySummary reparsed;
    require(pf_RuntimeTopology::parseText(older, reparsed, report), report);
    assert(reparsed.resultsWaitSource.empty() && pf_RuntimeTopology::writeText(reparsed, 2) == older);

    summary.resultsWaitSeconds = 45U;
    summary.resultsWaitSource = "argument";
    const std::string known = pf_RuntimeTopology::writeText(summary, 2);
    assert(known.find("\"resultsWaitSeconds\": 45") != std::string::npos);
    assert(known.find("\"resultsWaitSource\": \"argument\"") != std::string::npos);
    require(pf_RuntimeTopology::parseText(known, reparsed, report), report);
    assert(reparsed.resultsWaitSeconds == 45U && reparsed.resultsWaitSource == "argument");
    assert(pf_RuntimeTopology::writeText(reparsed, 2) == known);

    pf_JsonValue document;
    require(pf_Json::parse(known, document), report);
    const auto refused = [&](const pf_JsonValue& changed, const char* pointer)
    {
        pf_RuntimeTopologySummary out;
        pf_ProblemInput_Report refusal;
        const bool ok = static_cast<bool>(pf_RuntimeTopology::parseValue(changed, out, refusal));
        return !ok && refusal.toText().find(pointer) != std::string::npos;
    };
    pf_JsonValue noSource = document;
    noSource.asObject().erase("resultsWaitSource");
    assert(refused(noSource, "/resultsWaitSource"));
    pf_JsonValue noSeconds = document;
    noSeconds.asObject().erase("resultsWaitSeconds");
    assert(refused(noSeconds, "/resultsWaitSeconds"));
    pf_JsonValue thirdWord = document;
    thirdWord["resultsWaitSource"] = std::string("environment");
    assert(refused(thirdWord, "/resultsWaitSource"));
    pf_JsonValue negative = document;
    negative["resultsWaitSeconds"] = -5;
    assert(refused(negative, "/resultsWaitSeconds"));
}

// A RESULTS WINDOW OF 0 IS REFUSED.
// The codec refuses execution.results.waitSeconds 0 (publish
// and leave), schema.minimum at its pointer; the same document with 1 is
// accepted.
void testResultsWindowZero()
{
    for (const std::uint32_t window : {0U, 1U})
    {
        pf_ProblemDefinition problem = makeThreeLevelTree();
        problem.execution.results.waitSeconds = window;
        pf_ProblemDefinition parsed;
        pf_ProblemInput_Report report;
        const bool accepted = static_cast<bool>(
            pf_ProblemInput::parseProblemValue(pf_ProblemInput::toJson(problem), parsed, report));
        bool named = false;
        for (const auto& diagnostic : report.diagnostics())
        {
            if (diagnostic.code == "schema.minimum" && diagnostic.pointer == "/execution/results/waitSeconds")
            {
                named = true;
            }
        }
        if (window == 0U)
        {
            assert(!accepted && named);
        }
        else
        {
            assert(accepted && report.ok() && !named && parsed.execution.results.waitSeconds == 1U);
        }
    }
}

int main()
{
    namespace fs = std::filesystem;
    const fs::path temporaryRoot = fs::temp_directory_path() / "pf_problem_input_tests";
    std::error_code cleanupError;
    fs::remove_all(temporaryRoot, cleanupError);
    fs::create_directories(temporaryRoot);

    pf_ProblemInput_Report report;
    pf_ProblemDefinition parsed;
    // The schema-legality case (mixed paradigms at one depth) is a fixture;
    // the manager chain below submits the shipped nested example and its two
    // updates.
    require(
        pf_ProblemInput::readProblemFile(
            legalityFixturePath(),
            parsed,
            report),
        report);
    assert(parsed.problemId == "microfactory_mixed_nested_demo");
    assert(parsed.nodes.size() == 3U);
    assert(parsed.boundaries.size() == 2U);
    assert(!parsed.contentHash.empty());
    assert(parsed.findNode("line_a") != nullptr);
    assert(parsed.findNode("line_a")->role == pf_ProblemNodeRole::Mid);
    pf_ProblemDefinition shipped;   // and the shipped nested example, its sources under examples/nested_mixed/
    require(pf_ProblemInput::readProblemFile(examplePath("pf_problem_nested_mixed.example.json"), shipped, report), report);
    assert(shipped.problemId == "factory_nested_mixed" && shipped.findNode("line_a")->role == pf_ProblemNodeRole::Mid);

    const std::string roundTrip = pf_ProblemInput::writeProblemText(parsed, 2);
    pf_ProblemDefinition reparsed;
    require(pf_ProblemInput::parseProblemText(roundTrip, reparsed, report), report);
    assert(reparsed.contentHash == parsed.contentHash);

    // Persistent-file write/read uses the same canonical representation.
    const fs::path persistedPath = temporaryRoot / "persisted_problem.json";
    require(pf_ProblemInput::writeProblemFile(persistedPath.string(), parsed), report);
    pf_ProblemDefinition persisted;
    require(pf_ProblemInput::readProblemFile(persistedPath.string(), persisted, report), report);
    assert(persisted.contentHash == parsed.contentHash);

    // Two updates of the schema-legality document, inline (examples/ holds
    // the updates of the shipped example).
    const char* const oldSpotUpdate = R"({
  "schemaVersion": "pf.problem_update.v1",
  "update": {
    "id": "update_line_price_logic_0001",
    "problemId": "microfactory_mixed_nested_demo",
    "baseRevision": 1,
    "mode": "json_patch",
    "interrupt": "auto",
    "description": "Replace only the line-level price-master Zimpl logic."
  },
  "payload": [
    {
      "op": "replace",
      "path": "/resources/models/line_price_master/source/inline",
      "value": "var line_capacity real >= 0;\nvar reserve real >= 0;\nminimize line_master_cost: line_capacity + 0.1 * reserve;\n"
    }
  ]
}
)";
    const char* const oldMergeUpdate = R"({
  "schemaVersion": "pf.problem_update.v1",
  "update": {
    "id": "update_execution_limit_0002",
    "problemId": "microfactory_mixed_nested_demo",
    "baseRevision": 2,
    "mode": "merge_patch",
    "interrupt": "auto",
    "description": "Change only the solve time limit."
  },
  "payload": {
    "execution": {
      "timeLimitSeconds": 90.0
    }
  }
}
)";

    pf_ProblemInput_Manager manager;
    pf_ProblemInput_Commit firstCommit;
    require(
        manager.submitFile(
            legalityFixturePath(),
            firstCommit,
            report),
        report);
    assert(firstCommit.newRevision == 1U);
    assert(manager.revision() == 1U);
    assert(!firstCommit.requiresSolveInterrupt);

    pf_ProblemInput_Commit secondCommit;
    require(manager.submitText(oldSpotUpdate, secondCommit, report), report);
    assert(secondCommit.newRevision == 2U);
    assert(secondCommit.changes.modelLogicChanged);
    assert(secondCommit.requiresSolveInterrupt);
    assert(secondCommit.snapshot->models.at("line_price_master").source.resolvedContent.find("reserve") != std::string::npos);

    pf_ProblemInput_Commit thirdCommit;
    require(manager.submitText(oldMergeUpdate, thirdCommit, report), report);
    assert(thirdCommit.newRevision == 3U);
    assert(thirdCommit.changes.executionChanged);
    assert(thirdCommit.snapshot->execution.timeLimitSeconds == 90.0);

    // A stale/replayed update is rejected without changing the active snapshot.
    pf_ProblemUpdate replay;
    require(pf_ProblemInput::parseUpdateText(oldMergeUpdate, replay, report), report);
    pf_ProblemInput_Commit rejected;
    const pf_Status rejectedStatus = manager.applyUpdate(replay, rejected, report);
    assert(!rejectedStatus);
    assert(manager.revision() == 3U);

    // Strict JSON rejects duplicate object keys; permissive mode keeps the last.
    pf_JsonValue duplicate;
    assert(!pf_Json::parse("{\"a\":1,\"a\":2}", duplicate));
    pf_JsonParseOptions permissive;
    permissive.rejectDuplicateObjectKeys = false;
    require(pf_Json::parse("{\"a\":1,\"a\":2}", duplicate, permissive), report);
    std::uint64_t duplicateValue = 0U;
    assert(duplicate.at("a").tryGetUInt64(duplicateValue));
    assert(duplicateValue == 2U);

    // RFC 8259 JSON text must be valid UTF-8, including when strings contain
    // raw non-ASCII bytes rather than escaped Unicode code points.
    const std::string validUtf8 = std::string("{\"x\":\"") +
                                  "\xE2\x98\x83" + "\"}";
    pf_JsonValue utf8Value;
    assert(pf_Json::parse(validUtf8, utf8Value));
    assert(utf8Value.at("x").asString().size() == 3U);
    std::string invalidUtf8 = "{\"x\":\"";
    invalidUtf8.push_back(static_cast<char>(0xC0U)); // overlong UTF-8 lead
    invalidUtf8 += "\"}";
    assert(!pf_Json::parse(invalidUtf8, utf8Value));

    // JSON Patch numeric tests compare exact integral values to binary64
    // values without first rounding the integer through double.
    pf_JsonValue numericTarget;
    pf_JsonValue numericPatch;
    assert(pf_Json::parse("{\"n\":9007199254740993}", numericTarget));
    assert(pf_Json::parse(
        "[{\"op\":\"test\",\"path\":\"/n\","
        "\"value\":9007199254740992.0}]",
        numericPatch));
    const pf_JsonValue originalNumericTarget = numericTarget;
    assert(!pf_Json::applyPatch(numericTarget, numericPatch));
    assert(numericTarget == originalNumericTarget);

    // A typed replacement can obtain a new file-resource root from call options.
    const fs::path replacementRoot = temporaryRoot / "replacement";
    writeTextFile(
        replacementRoot / "models" / "line_price_master.zpl",
        "var line_capacity real >= 0;\nminimize replacement_cost: 2 * line_capacity;\n");
    pf_ProblemDefinition replacement = *manager.snapshot();
    auto& replacementSource = replacement.models.at("line_price_master").source;
    replacementSource = pf_ProblemTextSource();
    replacementSource.kind = pf_SourceKind::File;
    replacementSource.file = "models/line_price_master.zpl";

    pf_ProblemUpdate replacementUpdate;
    replacementUpdate.updateId = "replace_with_file_root";
    replacementUpdate.problemId = replacement.problemId;
    replacementUpdate.baseRevision = manager.revision();
    replacementUpdate.mode = pf_ProblemUpdateMode::Replace;
    replacementUpdate.payload = pf_ProblemInput::toJson(replacement);
    // Full replacement documents may omit revision; the manager assigns it.
    replacementUpdate.payload["problem"].asObject().erase("revision");
    pf_ProblemInput_Options replacementOptions;
    replacementOptions.sourceRoot = replacementRoot.string();
    pf_ProblemInput_Commit replacementCommit;
    require(
        manager.applyUpdate(replacementUpdate, replacementCommit, report, replacementOptions),
        report);
    assert(replacementCommit.newRevision == 4U);
    assert(replacementCommit.fullReplacement);
    assert(replacementCommit.snapshot->models.at("line_price_master").source.resolvedContent.find("replacement_cost") != std::string::npos);

    // A file-backed resource cannot escape sourceRoot through a symbolic link.
    const fs::path confinedRoot = temporaryRoot / "confined";
    const fs::path outsideModel = temporaryRoot / "outside_model.zpl";
    fs::create_directories(confinedRoot / "models");
    writeTextFile(outsideModel, "var escaped real >= 0;\nminimize c: escaped;\n");
    std::error_code symlinkError;
    fs::create_symlink(outsideModel, confinedRoot / "models" / "escape.zpl", symlinkError);
    if (!symlinkError)
    {
        pf_ProblemDefinition escaped = parsed;
        auto& escapedSource = escaped.models.at("line_price_master").source;
        escapedSource = pf_ProblemTextSource();
        escapedSource.kind = pf_SourceKind::File;
        escapedSource.file = "models/escape.zpl";
        pf_ProblemInput_Options confinedOptions;
        confinedOptions.sourceRoot = confinedRoot.string();
        pf_ProblemDefinition rejectedEscape;
        assert(!pf_ProblemInput::parseProblemValue(
            pf_ProblemInput::toJson(escaped), rejectedEscape, report, confinedOptions));
        bool foundRootEscape = false;
        for (const auto& diagnostic : report.diagnostics())
        {
            if (diagnostic.code == "source.root_escape") foundRootEscape = true;
        }
        assert(foundRootEscape);
    }

    // A disconnected/cyclic topology mutation is rejected transactionally.
    pf_ProblemUpdate invalid;
    invalid.updateId = "invalid_topology_update";
    invalid.problemId = manager.snapshot()->problemId;
    invalid.baseRevision = manager.revision();
    invalid.mode = pf_ProblemUpdateMode::JsonPatch;
    invalid.interrupt = pf_InterruptDirective::Auto;
    pf_JsonValue::Object operation;
    operation.emplace("op", "replace");
    operation.emplace("path", "/topology/boundaries/site_to_line_a/parentNodeId");
    operation.emplace("value", "line_a");
    pf_JsonValue::Array patch;
    patch.emplace_back(pf_JsonValue(std::move(operation)));
    invalid.payload = pf_JsonValue(std::move(patch));
    assert(!manager.applyUpdate(invalid, rejected, report));
    assert(manager.revision() == 4U);

    // Legacy flat packages are imported as one-level price-directed trees.
    const fs::path legacyRoot = temporaryRoot / "legacy";
    writeTextFile(legacyRoot / "rmp.zpl", "var x real >= 0;\nminimize c: x;\n");
    writeTextFile(legacyRoot / "sub.zpl", "var y real >= 0;\nminimize c: y;\n");
    writeTextFile(legacyRoot / "demand.dat", "param demand := 1;\n");
    const std::string legacyManifest = R"JSON({
  "schemaVersion": "rf.problem_package.v1",
  "package": {"id": "legacy_demo", "version": "1"},
  "rmp": {
    "source": "rmp.zpl",
    "placement": {"explicit": {"serviceIds": [11]}},
    "data": [{"file": "demand.dat", "distribute": "all_nodes"}]
  },
  "subproblems": [
    {
      "id": "sub_a",
      "source": "sub.zpl",
      "placement": {"explicit": {"serviceIds": [12]}},
      "data": []
    }
  ]
})JSON";
    const fs::path legacyManifestPath = legacyRoot / "package.json";
    writeTextFile(legacyManifestPath, legacyManifest);
    pf_ProblemDefinition legacy;
    require(pf_ProblemInput::readProblemFile(legacyManifestPath.string(), legacy, report), report);
    assert(legacy.importedFromLegacyPackage);
    assert(legacy.rootNodeId == "root");
    assert(legacy.nodes.size() == 2U);
    assert(legacy.boundaries.size() == 1U);
    assert(legacy.models.at("legacy.rmp").source.resolvedContent.find("var x") != std::string::npos);

    const auto waited = manager.waitForRevision(4U, std::chrono::milliseconds(1));
    assert(waited && waited->revision == 4U);

    //----------------------------------------------------------------------
    // D2 -- solver specification.
    //----------------------------------------------------------------------

    // The nested-mixed example states no solver anywhere, so every binding must
    // come back carrying its ROLE default. That is what makes "omit it" and
    // "state the role default" the same document.
    assert(parsed.findNode("site")->services.at(pf_ServiceRole::ResourceMaster)
               .solver.engine == pf_SolverEngine::Cbc);
    assert(parsed.findNode("line_a")->services.at(pf_ServiceRole::ResourceSubproblem)
               .solver.engine == pf_SolverEngine::Clp);
    assert(parsed.findNode("line_a")->services.at(pf_ServiceRole::PriceMaster)
               .solver.engine == pf_SolverEngine::Dip);
    assert(parsed.findNode("cell_a")->services.at(pf_ServiceRole::PriceSubproblem)
               .solver.engine == pf_SolverEngine::Symphony);
    assert(parsed.findNode("site")->services.at(pf_ServiceRole::ResourceMaster)
               .solver.kind == pf_SolverKind::Cpu);

    // Defaults are materialized in canonical JSON, so a re-parse of the emitted
    // document is byte-identical -- the round trip is stable, not merely
    // lossless.
    {
        const pf_JsonValue canonical = pf_ProblemInput::toJson(parsed);
        assert(canonical.at("topology").at("nodes").at("site").at("services")
                        .at("resourceMaster").at("solver").at("engine").asString() == "cbc");
        const pf_JsonValue::Array& emittedScopes =
            canonical.at("execution").at("results").at("returnScopes").asArray();
        assert(emittedScopes.size() == 1U);
        assert(emittedScopes.front().asString() == "overall");
        pf_ProblemDefinition again;
        require(pf_ProblemInput::parseProblemValue(canonical, again, report), report);
        assert(pf_ProblemInput::writeProblemText(again, 2) ==
               pf_ProblemInput::writeProblemText(parsed, 2));
    }

    // An explicit non-default engine and opaque options survive the round trip
    // on every role that accepts them.
    {
        pf_ProblemDefinition solverProblem = makeThreeLevelTree();
        solverProblem.problemId = "solver_round_trip";
        auto& leafSolver =
            solverProblem.nodes.at("leaf_a1").services.at(pf_ServiceRole::PriceSubproblem).solver;
        leafSolver.engine = pf_SolverEngine::Cbc;
        pf_JsonValue::Object leafOptions;
        leafOptions.emplace("threads", static_cast<std::uint64_t>(4U));
        leafOptions.emplace("emphasis", "feasibility");
        leafSolver.options = pf_JsonValue(std::move(leafOptions));

        pf_ProblemDefinition solverParsed;
        require(
            pf_ProblemInput::parseProblemValue(
                pf_ProblemInput::toJson(solverProblem), solverParsed, report),
            report);
        const auto& round =
            solverParsed.findNode("leaf_a1")->services.at(pf_ServiceRole::PriceSubproblem).solver;
        assert(round.engine == pf_SolverEngine::Cbc);
        std::uint64_t threads = 0U;
        assert(round.options.at("threads").tryGetUInt64(threads));
        assert(threads == 4U);
        assert(round.options.at("emphasis").asString() == "feasibility");
        assert(solverParsed.findNode("root")->services.at(pf_ServiceRole::PriceMaster)
                   .solver.engine == pf_SolverEngine::Dip);
    }

    // Solver options are opaque in SHAPE but must be
    // stampable -- a scalar whose key and text carry no ',' and no whitespace.
    {
        const auto withLeafOptions = [](pf_JsonValue::Object options)
        {
            pf_ProblemDefinition problem = makeThreeLevelTree();
            problem.problemId = "solver_options_stampable";
            problem.nodes.at("leaf_a1").services.at(pf_ServiceRole::PriceSubproblem)
                .solver.options = pf_JsonValue(std::move(options));
            return pf_ProblemInput::toJson(problem);
        };
        const std::string leafOptionsPointer =
            "/topology/nodes/leaf_a1/services/priceSubproblem/solver/options/";
        const auto refusedAt = [](const pf_ProblemInput_Report& refused, const std::string& at)
        {
            for (const auto& diagnostic : refused.diagnostics())
            {
                if (diagnostic.code == "solver.options_rejected" && diagnostic.pointer == at)
                    return true;
            }
            return false;
        };

        {
            pf_JsonValue::Object nested;
            nested.emplace("rel", 0.1);
            pf_JsonValue::Object options;
            options.emplace("gap", pf_JsonValue(std::move(nested)));
            pf_ProblemDefinition refusedProblem;
            pf_ProblemInput_Report refused;
            assert(!pf_ProblemInput::parseProblemValue(
                withLeafOptions(std::move(options)), refusedProblem, refused));
            assert(refusedAt(refused, leafOptionsPointer + "gap"));   // an object value
        }
        {
            pf_JsonValue::Object options;
            options.emplace("note", "a b, c");
            pf_ProblemDefinition refusedProblem;
            pf_ProblemInput_Report refused;
            assert(!pf_ProblemInput::parseProblemValue(
                withLeafOptions(std::move(options)), refusedProblem, refused));
            assert(refusedAt(refused, leafOptionsPointer + "note"));  // a comma in a value
        }
        {
            pf_JsonValue::Object options;
            options.emplace("max threads", static_cast<std::uint64_t>(2U));
            pf_ProblemDefinition refusedProblem;
            pf_ProblemInput_Report refused;
            assert(!pf_ProblemInput::parseProblemValue(
                withLeafOptions(std::move(options)), refusedProblem, refused));
            assert(refusedAt(refused, leafOptionsPointer + "max threads"));  // whitespace in a key
        }
        {
            pf_JsonValue::Object options;
            options.emplace("threads", static_cast<std::uint64_t>(2U));
            options.emplace("presolve", true);
            options.emplace("gap", 0.1);
            options.emplace("emphasis", "optimality");
            pf_ProblemDefinition accepted;
            pf_ProblemInput_Report acceptedReport;
            require(pf_ProblemInput::parseProblemValue(
                        withLeafOptions(std::move(options)), accepted, acceptedReport),
                    acceptedReport);
            assert(!hasDiagnostic(acceptedReport, "solver.options_rejected"));  // scalars pass
        }
    }

    // The certifying engine of a price child must prove.
    {
        const auto certifiedBy = [](bool fallback, bool named, pf_SolverEngine engine)
        {
            pf_ProblemDefinition problem = makeThreeLevelTree();
            problem.problemId = "certifier_must_prove";
            pf_SolverGuarantee& guarantee = problem.nodes.at("leaf_a1").services
                .at(pf_ServiceRole::PriceSubproblem).solver.guarantee;
            guarantee.present = true;
            guarantee.onUncertifiedAction = fallback ? "fallback" : "refuse";
            guarantee.hasFallbackEngine = named;
            guarantee.fallbackEngine = engine;
            pf_ProblemDefinition parsedProblem;
            pf_ProblemInput_Report certifierReport;
            (void)pf_ProblemInput::parseProblemValue(
                pf_ProblemInput::toJson(problem), parsedProblem, certifierReport);
            return certifierReport;
        };

        const pf_ProblemInput_Report cuopt = certifiedBy(true, true, pf_SolverEngine::CuOpt);
        assert(hasDiagnostic(cuopt, "solver.certifier_cannot_prove"));          // refused
        bool pointed = false;
        for (const auto& diagnostic : cuopt.diagnostics())
        {
            if (diagnostic.code == "solver.certifier_cannot_prove" &&
                diagnostic.pointer ==
                    "/topology/nodes/leaf_a1/services/priceSubproblem/solver/guarantee/onUncertified/engine" &&
                diagnostic.message.find("leaf_a1") != std::string::npos &&
                diagnostic.message.find("cuopt") != std::string::npos)
            {
                pointed = true;
            }
        }
        assert(pointed);                                                          // child and engine named

        const pf_ProblemInput_Report symphony = certifiedBy(true, true, pf_SolverEngine::Symphony);
        assert(symphony.ok() && !hasDiagnostic(symphony, "solver.certifier_cannot_prove"));

        // No certifier named and no fallback action: the default (symphony)
        // certifies, and nothing is refused.
        const pf_ProblemInput_Report byDefault = certifiedBy(false, false, pf_SolverEngine::Clp);
        assert(byDefault.ok() && !hasDiagnostic(byDefault, "solver.certifier_cannot_prove"));
    }

    // A price child on an engine that cannot
    // prove needs a certifier that proves, or best_effort.
    {
        const auto pricedBy = [](pf_SolverEngine engine, const char* shape)
        {
            pf_ProblemDefinition problem = makeThreeLevelTree();
            problem.problemId = "price_engine_must_close";
            pf_SolverSpec& solver = problem.nodes.at("leaf_a1").services
                .at(pf_ServiceRole::PriceSubproblem).solver;
            solver.engine = engine;
            pf_SolverGuarantee& guarantee = solver.guarantee;
            const std::string which(shape);
            if (which != "none") guarantee.present = true;
            if (which == "best_effort") guarantee.requirement = "best_effort";
            if (which == "fallback_highs" || which == "fallback_cuopt")
            {
                guarantee.onUncertifiedAction = "fallback";
                guarantee.hasFallbackEngine = true;
                guarantee.fallbackEngine = (which == "fallback_highs") ? pf_SolverEngine::Highs : pf_SolverEngine::CuOpt;
            }
            if (which == "policy")
            {
                guarantee.certification.present = true;
                guarantee.certification.mode = "terminal_only";
            }
            pf_ProblemDefinition parsedProblem;
            pf_ProblemInput_Report priceReport;
            (void)pf_ProblemInput::parseProblemValue(
                pf_ProblemInput::toJson(problem), parsedProblem, priceReport);
            return priceReport;
        };
        const char* const code = "solver.price_engine_cannot_prove";

        const pf_ProblemInput_Report bare = pricedBy(pf_SolverEngine::CuOpt, "none");
        bool named = false;
        for (const auto& diagnostic : bare.diagnostics())
        {
            if (diagnostic.code == code &&
                diagnostic.pointer == "/topology/nodes/leaf_a1/services/priceSubproblem/solver/engine" &&
                diagnostic.message.find("leaf_a1") != std::string::npos &&
                diagnostic.message.find("cuopt") != std::string::npos &&
                diagnostic.message.find("best_effort") != std::string::npos)
            {
                named = true;
            }
        }
        assert(named);                                                              // block, engine, ways out
        assert(hasDiagnostic(pricedBy(pf_SolverEngine::CuOpt, "exact_refuse"), code)); // refuse certifies nothing
        assert(!hasDiagnostic(pricedBy(pf_SolverEngine::CuOpt, "best_effort"), code));
        assert(!hasDiagnostic(pricedBy(pf_SolverEngine::CuOpt, "fallback_highs"), code));
        assert(!hasDiagnostic(pricedBy(pf_SolverEngine::CuOpt, "policy"), code));   // symphony certifies
        assert(hasDiagnostic(pricedBy(pf_SolverEngine::CuOpt, "fallback_cuopt"), code));
        assert(!hasDiagnostic(pricedBy(pf_SolverEngine::Highs, "none"), code));      // a proving engine
    }

    // A certification or speculation policy on a MID's
    // priceSubproblem binding is refused, naming the node and the policy; the
    // same policy on a leaf's binding is accepted.
    {
        const auto withPolicy = [](const char* nodeId, bool certify, bool speculate)
        {
            pf_ProblemDefinition problem = makeThreeLevelTree();
            problem.problemId = "policy_mid_binding";
            pf_SolverSpec& solver = problem.nodes.at(nodeId).services
                .at(pf_ServiceRole::PriceSubproblem).solver;
            if (certify)
            {
                solver.guarantee.present = true;
                solver.guarantee.certification.present = true;
                solver.guarantee.certification.mode = "terminal_only";
            }
            if (speculate)
            {
                solver.speculation.present = true;
                solver.speculation.columns = 3U;
                solver.speculation.epsilon = 0.05;
            }
            pf_ProblemDefinition parsedProblem;
            pf_ProblemInput_Report policyReport;
            (void)pf_ProblemInput::parseProblemValue(
                pf_ProblemInput::toJson(problem), parsedProblem, policyReport);
            return policyReport;
        };
        const auto named = [](const pf_ProblemInput_Report& report, const char* pointer,
                              const char* policy)
        {
            for (const auto& diagnostic : report.diagnostics())
            {
                if (diagnostic.code == "policy.mid_binding" && diagnostic.pointer == pointer &&
                    diagnostic.message.find("'mid_a'") != std::string::npos &&
                    diagnostic.message.find(policy) != std::string::npos &&
                    diagnostic.message.find("LEAVES") != std::string::npos)
                {
                    return true;
                }
            }
            return false;
        };

        const pf_ProblemInput_Report midCertified = withPolicy("mid_a", true, false);
        assert(named(midCertified,
                     "/topology/nodes/mid_a/services/priceSubproblem/solver/guarantee/certification",
                     "certification policy"));
        const pf_ProblemInput_Report midSpeculates = withPolicy("mid_a", false, true);
        assert(named(midSpeculates,
                     "/topology/nodes/mid_a/services/priceSubproblem/solver/speculation",
                     "speculation policy"));
        const pf_ProblemInput_Report leafCertified = withPolicy("leaf_a1", true, false);
        assert(!hasDiagnostic(leafCertified, "policy.mid_binding"));
        const pf_ProblemInput_Report leafSpeculates = withPolicy("leaf_a1", false, true);
        assert(!hasDiagnostic(leafSpeculates, "policy.mid_binding"));
        const pf_ProblemInput_Report none = withPolicy("mid_a", false, false);
        assert(!hasDiagnostic(none, "policy.mid_binding"));
    }

    // Every role accepts each engine its table allows, and the forward-looking
    // engines are legal on all four.
    {
        const struct { pf_ServiceRole role; pf_SolverEngine engine; } allowed[] = {
            {pf_ServiceRole::PriceMaster, pf_SolverEngine::Dip},
            {pf_ServiceRole::ResourceMaster, pf_SolverEngine::Cbc},
            {pf_ServiceRole::ResourceMaster, pf_SolverEngine::Clp},
            {pf_ServiceRole::PriceSubproblem, pf_SolverEngine::Symphony},
            {pf_ServiceRole::PriceSubproblem, pf_SolverEngine::Clp},
            {pf_ServiceRole::PriceSubproblem, pf_SolverEngine::Cbc},
            {pf_ServiceRole::ResourceSubproblem, pf_SolverEngine::Clp},
            {pf_ServiceRole::ResourceSubproblem, pf_SolverEngine::Cbc},
        };
        for (const auto& entry : allowed)
        {
            assert(pf_ProblemInput::solverEngineAllowedForRole(entry.engine, entry.role));
        }
        const pf_ServiceRole everyRole[4] = {
            pf_ServiceRole::PriceMaster,
            pf_ServiceRole::PriceSubproblem,
            pf_ServiceRole::ResourceMaster,
            pf_ServiceRole::ResourceSubproblem};
        // CUSTOM IS THE ONLY ROLE-UNCONSTRAINED ENGINE.
        //
        // An engine that is executable but role-unconstrained would be ACCEPTED
        // at a price master and then silently rerouted through DIP, which adds
        // no dispatch site there. highs is executable, and cuopt is executable
        // WHENEVER THE PROBE PASSES -- on a machine with a GPU and a cuOpt
        // install a role-unconstrained cuopt would be accepted at a price master
        // and rerouted the same way -- so both answer to the per-role table, and
        // this case asserts that sharper statement.
        //
        // That a refusal happens to stand on THIS machine is not a defence.
        // The role table must be right on the machine where the engine runs,
        // and the table is deliberately probe-INDEPENDENT so that validation
        // gives the same answer everywhere.
        //
        // CUSTOM stays: it names no adapter, so there is nothing
        // to probe for and nothing to dispatch to.
        const pf_SolverEngine forwardLooking[1] = {pf_SolverEngine::Custom};
        for (const pf_ServiceRole role : everyRole)
        {
            for (const pf_SolverEngine engine : forwardLooking)
            {
                assert(pf_ProblemInput::solverEngineAllowedForRole(engine, role));
            }
            assert(pf_ProblemInput::solverEngineIsExecutable(
                pf_ProblemInput::defaultSolverEngineFor(role)));
        }

        // HIGHS, per role. Legal at the three roles it is dispatched on and
        // REFUSED at the price master, where dip is pinned. Both halves are
        // asserted: a table that accepted highs everywhere and a table that
        // refused it everywhere would each satisfy only one of them.
        assert(pf_ProblemInput::solverEngineAllowedForRole(
            pf_SolverEngine::Highs, pf_ServiceRole::PriceSubproblem));
        assert(pf_ProblemInput::solverEngineAllowedForRole(
            pf_SolverEngine::Highs, pf_ServiceRole::ResourceSubproblem));
        assert(pf_ProblemInput::solverEngineAllowedForRole(
            pf_SolverEngine::Highs, pf_ServiceRole::ResourceMaster));
        assert(!pf_ProblemInput::solverEngineAllowedForRole(
            pf_SolverEngine::Highs, pf_ServiceRole::PriceMaster));

        // And highs is EXECUTABLE, which is the engine-wide half of the
        // same retirement.
        assert(pf_ProblemInput::solverEngineIsExecutable(pf_SolverEngine::Highs));

        // CUOPT, per role. Legal at the two subproblem roles and REFUSED
        // at both masters -- resourceMaster because caps().mip is false and no
        // integral solve is available, priceMaster because dip is pinned.
        // All four are asserted: a table that accepted cuopt everywhere and one
        // that refused it everywhere would each satisfy only half of them.
        assert(pf_ProblemInput::solverEngineAllowedForRole(
            pf_SolverEngine::CuOpt, pf_ServiceRole::PriceSubproblem));
        assert(pf_ProblemInput::solverEngineAllowedForRole(
            pf_SolverEngine::CuOpt, pf_ServiceRole::ResourceSubproblem));
        assert(!pf_ProblemInput::solverEngineAllowedForRole(
            pf_SolverEngine::CuOpt, pf_ServiceRole::ResourceMaster));
        assert(!pf_ProblemInput::solverEngineAllowedForRole(
            pf_SolverEngine::CuOpt, pf_ServiceRole::PriceMaster));

        // THE ROLE TABLE DOES NOT CONSULT THE PROBE, and that is asserted here
        // rather than assumed: the four answers above are taken again with the
        // probe FORCED unavailable and must be identical. This is DELTAS (4)'s
        // ordering rule -- role first, then probe -- expressed as the property
        // that makes it meaningful. A validator whose role answers moved with
        // the machine would give a GPU box and a CI box different verdicts on a
        // document that is wrong on both.
        {
            ::setenv("PF_CUOPT_FORCE_UNAVAILABLE", "1", 1);
            assert(pf_ProblemInput::solverEngineAllowedForRole(
                pf_SolverEngine::CuOpt, pf_ServiceRole::PriceSubproblem));
            assert(pf_ProblemInput::solverEngineAllowedForRole(
                pf_SolverEngine::CuOpt, pf_ServiceRole::ResourceSubproblem));
            assert(!pf_ProblemInput::solverEngineAllowedForRole(
                pf_SolverEngine::CuOpt, pf_ServiceRole::ResourceMaster));
            assert(!pf_ProblemInput::solverEngineAllowedForRole(
                pf_SolverEngine::CuOpt, pf_ServiceRole::PriceMaster));

            // And the EXECUTABILITY half does move -- refused when the probe
            // fails, which is the branch this target can reach. The accepting
            // branch is pinned in pf_EngineCuOpt_Loader_Tests, which is handed
            // a stub.
            assert(!pf_ProblemInput::solverEngineIsExecutable(pf_SolverEngine::CuOpt));
            assert(!pf_ProblemInput::solverKindIsExecutable(pf_SolverKind::Gpu));
            assert(pf_ProblemInput::solverKindIsExecutable(pf_SolverKind::Cpu));
            ::unsetenv("PF_CUOPT_FORCE_UNAVAILABLE");
        }
    }

    //----------------------------------------------------------------------
    // D12 -- downward-paradigm uniformity.
    //----------------------------------------------------------------------

    // The legal case, stated positively: line_a is a RESOURCE subproblem to its
    // parent and a PRICE master to its child. Differing UP versus DOWN is the
    // nested-mixed shape and stays valid.
    assert(parsed.parentBoundary("line_a")->paradigm ==
           pf_DecompositionParadigm::ResourceDirected);
    assert(parsed.childBoundaries("line_a").size() == 1U);
    assert(parsed.childBoundaries("line_a").front()->paradigm ==
           pf_DecompositionParadigm::PriceDirected);

    // Single-child and childless nodes are trivially uniform.
    {
        pf_ProblemDefinition trivial;
        require(
            pf_ProblemInput::parseProblemValue(
                pf_ProblemInput::toJson(makeThreeLevelTree()), trivial, report),
            report);
        assert(trivial.childBoundaries("leaf_a1").empty());
        assert(trivial.childBoundaries("mid_b").size() == 1U);
    }

    //----------------------------------------------------------------------
    // D4 -- results scopes.
    //----------------------------------------------------------------------
    {
        pf_ProblemDefinition scoped = makeThreeLevelTree();
        scoped.problemId = "results_scopes";
        // A mid node is a legal scope: its master half reports for its subtree.
        scoped.execution.results.returnScopes = {"overall", "mid_a"};
        pf_ProblemDefinition scopedParsed;
        require(
            pf_ProblemInput::parseProblemValue(
                pf_ProblemInput::toJson(scoped), scopedParsed, report),
            report);
        assert(scopedParsed.execution.results.returnScopes.size() == 2U);
        assert(scopedParsed.execution.results.returnScopes[0U] == "overall");
        assert(scopedParsed.execution.results.returnScopes[1U] == "mid_a");
        // Round trip from the CANONICAL document: a hand-built definition has
        // no resolved-source digests, which the codec computes on the way in,
        // so idempotence holds after the first parse rather than
        // before it.
        pf_ProblemDefinition scopedAgain;
        require(
            pf_ProblemInput::parseProblemValue(
                pf_ProblemInput::toJson(scopedParsed), scopedAgain, report),
            report);
        assert(pf_ProblemInput::writeProblemText(scopedAgain, 2) ==
               pf_ProblemInput::writeProblemText(scopedParsed, 2));
        assert(scopedAgain.contentHash == scopedParsed.contentHash);
    }

    //----------------------------------------------------------------------
    // D3 -- the control-command document.
    //----------------------------------------------------------------------

    pf_ProblemDefinition tree;
    require(
        pf_ProblemInput::parseProblemValue(
            pf_ProblemInput::toJson(makeThreeLevelTree()), tree, report),
        report);

    // A command parses on its own: no definition in the document, and the
    // generic document reader dispatches it by schemaVersion.
    {
        const std::string commandText = R"JSON({
  "schemaVersion": "pf.problem_command.v1",
  "command": {
    "id": "start_all",
    "problemId": "three_level_tree",
    "baseRevision": 0,
    "verb": "start",
    "targets": {"all": true},
    "options": {"reason": "operator"}
  }
})JSON";
        pf_ProblemInput_Document document;
        require(pf_ProblemInput::parseDocumentText(commandText, document, report), report);
        assert(document.kind == pf_ProblemInput_DocumentKind::ProblemCommand);
        assert(document.command.commandId == "start_all");
        assert(document.command.verb == pf_ProblemCommandVerb::Start);
        assert(document.command.targets.all);
        assert(document.command.hasBaseRevision);
        assert(document.command.baseRevision == 0U);
        assert(!document.command.applyToChildren);
        assert(document.command.options.at("reason").asString() == "operator");

        // Round trip: re-emitting and re-parsing yields identical text, and a
        // pinned baseRevision of zero survives -- it is not confused with the
        // absent case.
        const std::string emitted = pf_ProblemInput::writeCommandText(document.command, 2);
        pf_ProblemCommand reparsedCommand;
        require(pf_ProblemInput::parseCommandText(emitted, reparsedCommand, report), report);
        assert(reparsedCommand.hasBaseRevision);
        assert(pf_ProblemInput::writeCommandText(reparsedCommand, 2) == emitted);
    }

    // An absent baseRevision stays absent through the round trip.
    {
        pf_ProblemCommand pause = makeCommand("pause_mid_a", "three_level_tree",
                                              pf_ProblemCommandVerb::Pause);
        pause.targets.nodeIds.push_back("mid_a");
        pf_ProblemCommand reparsedPause;
        require(
            pf_ProblemInput::parseCommandValue(
                pf_ProblemInput::toJson(pause), reparsedPause, report),
            report);
        assert(!reparsedPause.hasBaseRevision);
        assert(pf_ProblemInput::toJson(reparsedPause).at("command").find("baseRevision") == nullptr);
    }

    // The accept matrix.
    {
        pf_ProblemCommand start = makeCommand("c_start", "three_level_tree",
                                              pf_ProblemCommandVerb::Start);
        start.targets.nodeIds.push_back("root");
        require(pf_ProblemInput::validateCommand(start, tree, report), report);

        // A mid does carry a master half
        // -- which is why it passes the master-role check -- but that master
        // half carries NO app-attached cmd_SOLVE: the mid's solve is driven by
        // its parent's pricing, one inner campaign per request. There is
        // therefore no campaign for 'start' to begin, and accepting the verb
        // would publish a cmd_SOLVE the mid is not built to receive.
        //
        // The REJECT unit. Its companion accept unit is `start` against the
        // root, immediately above: the pair is what proves the rule discriminates
        // by role rather than simply refusing the verb.
        pf_ProblemCommand startMid = makeCommand("c_start_mid", "three_level_tree",
                                                 pf_ProblemCommandVerb::Start);
        startMid.targets.nodeIds.push_back("mid_a");
        assert(!pf_ProblemInput::validateCommand(startMid, tree, report));
        assert(hasDiagnostic(report, "command.start_on_mid"));

        // Asking a mid for RESULTS stays legal: a mid named in
        // execution.results.returnScopes does publish an envelope, and that is a
        // different question from whether it can be started.
        pf_ProblemCommand results = makeCommand("c_results", "three_level_tree",
                                                pf_ProblemCommandVerb::RequestResults);
        results.targets.nodeIds.push_back("mid_b");
        require(pf_ProblemInput::validateCommand(results, tree, report), report);

        // pause, resume, stop, and halt are legal against a leaf.
        const pf_ProblemCommandVerb anyNodeVerbs[4] = {
            pf_ProblemCommandVerb::Pause,
            pf_ProblemCommandVerb::Resume,
            pf_ProblemCommandVerb::Stop,
            pf_ProblemCommandVerb::Halt};
        for (const pf_ProblemCommandVerb verb : anyNodeVerbs)
        {
            pf_ProblemCommand command = makeCommand(
                std::string("c_leaf_") + pf_ProblemInput::toString(verb),
                "three_level_tree",
                verb);
            command.targets.nodeIds.push_back("leaf_a1");
            require(pf_ProblemInput::validateCommand(command, tree, report), report);
        }

        // A matching pin is accepted; the tree's revision is zero here.
        pf_ProblemCommand pinned = makeCommand("c_pinned", "three_level_tree",
                                               pf_ProblemCommandVerb::Stop);
        pinned.targets.all = true;
        pinned.hasBaseRevision = true;
        pinned.baseRevision = tree.revision;
        require(pf_ProblemInput::validateCommand(pinned, tree, report), report);
    }

    // applyToChildren against targets.all is redundant but legal: a warning,
    // and the status still succeeds.
    {
        pf_ProblemCommand redundant = makeCommand("c_redundant", "three_level_tree",
                                                  pf_ProblemCommandVerb::Stop);
        redundant.targets.all = true;
        redundant.applyToChildren = true;
        require(pf_ProblemInput::validateCommand(redundant, tree, report), report);
        assert(report.hasWarnings());
        assert(hasDiagnostic(report, "command.redundant_apply_to_children"));
    }

    // Target expansion over the three-level tree.
    {
        pf_ProblemCommand all = makeCommand("c_all", "three_level_tree",
                                            pf_ProblemCommandVerb::Stop);
        all.targets.all = true;
        assert(joinIds(pf_ProblemInput::expandTargets(all, tree)) ==
               "root,mid_a,leaf_a1,leaf_a2,mid_b,leaf_b1");

        pf_ProblemCommand subtree = makeCommand("c_subtree", "three_level_tree",
                                                pf_ProblemCommandVerb::Stop);
        subtree.targets.nodeIds.push_back("mid_a");
        assert(joinIds(pf_ProblemInput::expandTargets(subtree, tree)) == "mid_a");
        subtree.applyToChildren = true;
        assert(joinIds(pf_ProblemInput::expandTargets(subtree, tree)) ==
               "mid_a,leaf_a1,leaf_a2");

        // Two named targets, no expansion: declaration order is preserved even
        // though it is not the tree order.
        pf_ProblemCommand pair = makeCommand("c_pair", "three_level_tree",
                                             pf_ProblemCommandVerb::Pause);
        pair.targets.nodeIds.push_back("mid_b");
        pair.targets.nodeIds.push_back("mid_a");
        assert(joinIds(pf_ProblemInput::expandTargets(pair, tree)) == "mid_b,mid_a");

        // Overlapping targets expand exactly once: root's subtree already
        // covers mid_a, so mid_a contributes nothing on its second appearance.
        pf_ProblemCommand overlapping = makeCommand("c_overlap", "three_level_tree",
                                                    pf_ProblemCommandVerb::Stop);
        overlapping.targets.nodeIds.push_back("root");
        overlapping.targets.nodeIds.push_back("mid_a");
        overlapping.applyToChildren = true;
        assert(joinIds(pf_ProblemInput::expandTargets(overlapping, tree)) ==
               "root,mid_a,leaf_a1,leaf_a2,mid_b,leaf_b1");

        // A leaf expands to itself with or without the flag.
        pf_ProblemCommand leaf = makeCommand("c_leaf", "three_level_tree",
                                             pf_ProblemCommandVerb::Stop);
        leaf.targets.nodeIds.push_back("leaf_b1");
        leaf.applyToChildren = true;
        assert(joinIds(pf_ProblemInput::expandTargets(leaf, tree)) == "leaf_b1");
    }

    //----------------------------------------------------------------------
    // D11 -- runtime summary types and the update-vs-running rules.
    //----------------------------------------------------------------------

    // The summary round-trips, including the optional paradigms that are
    // ABSENT at the root and at a leaf.
    {
        pf_RuntimeTopologySummary summary = pf_RuntimeTopology::fromDefinition(tree);
        summary.nodes.at("leaf_a1").runState = pf_NodeRunState::Solving;
        summary.nodes.at("mid_a").runState = pf_NodeRunState::Paused;
        summary.nodes.at("root").runState = pf_NodeRunState::Setup;

        assert(!summary.nodes.at("root").upParadigm);
        assert(summary.nodes.at("root").downParadigm ==
               pf_DecompositionParadigm::PriceDirected);
        assert(summary.nodes.at("mid_a").upParadigm ==
               pf_DecompositionParadigm::PriceDirected);
        assert(!summary.nodes.at("leaf_a1").downParadigm);
        assert(summary.nodes.at("leaf_a1").enginesByRole.at(pf_ServiceRole::PriceSubproblem)
                   .engine == pf_SolverEngine::Symphony);
        assert(summary.isRunning("leaf_a1"));
        assert(summary.isRunning("mid_a"));
        assert(!summary.isRunning("root"));
        assert(!summary.isRunning("leaf_b1")); // Unknown is not running.
        assert(!summary.isRunning("no_such_node"));

        const std::string summaryText = pf_RuntimeTopology::writeText(summary, 2);
        pf_RuntimeTopologySummary reparsedSummary;
        require(pf_RuntimeTopology::parseText(summaryText, reparsedSummary, report), report);
        assert(pf_RuntimeTopology::writeText(reparsedSummary, 2) == summaryText);
        assert(reparsedSummary.nodes.size() == tree.nodes.size());
        assert(!reparsedSummary.nodes.at("root").upParadigm);
        assert(reparsedSummary.nodes.at("leaf_a1").runState == pf_NodeRunState::Solving);

        const fs::path summaryPath = temporaryRoot / "runtime_topology.json";
        require(pf_RuntimeTopology::writeFile(summaryPath.string(), summary), report);
        pf_RuntimeTopologySummary fromDisk;
        require(pf_RuntimeTopology::readFile(summaryPath.string(), fromDisk, report), report);
        assert(pf_RuntimeTopology::writeText(fromDisk, 2) == summaryText);

        // A summary with NO embedded document carries no "problem" key: the
        // keys are additive, so this
        // is what stops the new artifact from rewriting old ones.
        assert(summaryText.find("\"problem\"") == std::string::npos);
        assert(summaryText.find("\"correlationId\"") == std::string::npos);
    }

    //----------------------------------------------------------------------
    // The topology SNAPSHOT: write, read back, and validate a
    // control command against the document embedded in it.
    //
    // This is the part of the --command path that is reachable without DDS,
    // and it is the part that decides whether a command is published at all.
    // The transport half is proven by the pf003m-cmd lane's negative controls.
    //----------------------------------------------------------------------
    {
        pf_RuntimeTopologySummary snapshot = pf_RuntimeTopology::fromDefinition(tree);
        snapshot.problem = tree.canonicalDocument;
        snapshot.correlationId = "three_level_tree@r0.abcdef012345-42.1";
        snapshot.nodes.at("leaf_a1").placementServiceIds.clear();
        snapshot.nodes.at("leaf_a1").placementServiceIds.push_back(10048ULL);
        snapshot.nodes.at("leaf_a1").runState = pf_NodeRunState::Paused;

        assert(snapshot.problem.isObject());
        assert(!snapshot.problem.asObject().empty());

        // Round-trip through TEXT and through a FILE, and require both to be
        // byte-identical to the original serialization. An embedded document
        // that survived the write but not the read would be discovered by the
        // first operator to run --command against a real constellation,
        // which is the wrong place to discover it.
        const std::string snapshotText = pf_RuntimeTopology::writeText(snapshot, 2);
        assert(snapshotText.find("\"problem\"") != std::string::npos);
        assert(snapshotText.find("\"correlationId\"") != std::string::npos);

        pf_RuntimeTopologySummary reparsed;
        require(pf_RuntimeTopology::parseText(snapshotText, reparsed, report), report);
        assert(pf_RuntimeTopology::writeText(reparsed, 2) == snapshotText);
        assert(reparsed.correlationId == snapshot.correlationId);
        assert(reparsed.nodes.at("leaf_a1").placementServiceIds.size() == 1U);
        assert(reparsed.nodes.at("leaf_a1").placementServiceIds.front() == 10048ULL);
        assert(reparsed.nodes.at("leaf_a1").runState == pf_NodeRunState::Paused);

        const fs::path snapshotPath = temporaryRoot / "campaign.results.json.topology.json";
        require(pf_RuntimeTopology::writeFile(snapshotPath.string(), snapshot), report);
        pf_RuntimeTopologySummary fromSnapshotFile;
        require(
            pf_RuntimeTopology::readFile(snapshotPath.string(), fromSnapshotFile, report),
            report);
        assert(pf_RuntimeTopology::writeText(fromSnapshotFile, 2) == snapshotText);

        // VALIDATE-AGAINST. The definition is recovered from the snapshot
        // alone -- no definition file is consulted -- with resource resolution
        // off, because the models and data the document names belong to the
        // submitting run's source root and this invocation may not share it.
        pf_ProblemInput_Options embeddedOptions;
        embeddedOptions.resolveExternalResources = false;
        embeddedOptions.checkZimplMarkers = false;

        pf_ProblemDefinition recovered;
        require(
            pf_ProblemInput::parseProblemValue(
                fromSnapshotFile.problem, recovered, report, embeddedOptions),
            report);
        assert(recovered.problemId == tree.problemId);
        assert(recovered.nodes.size() == tree.nodes.size());
        assert(recovered.rootNodeId == tree.rootNodeId);

        // Accept: pause a leaf that exists.
        pf_ProblemCommand pauseLeaf = makeCommand(
            "c_snapshot_pause", "three_level_tree", pf_ProblemCommandVerb::Pause);
        pauseLeaf.targets.nodeIds.push_back("leaf_a1");
        require(pf_ProblemInput::validateCommand(pauseLeaf, recovered, report), report);
        assert(joinIds(pf_ProblemInput::expandTargets(pauseLeaf, recovered)) == "leaf_a1");

        // The snapshot is what turns a node ID into a wire address. Both
        // negative controls the pf003m-cmd lane runs are decided HERE, before
        // any DDS entity exists, which is why they cost no transport activity.
        {
            const pf_RuntimeNodeSummary* const placed = fromSnapshotFile.findNode("leaf_a1");
            assert(placed != nullptr);
            assert(placed->placementServiceIds.front() == 10048ULL);
            assert(fromSnapshotFile.findNode("no_such_node") == nullptr);
        }

        // Reject 1: a nonexistent node. This is the lane's first negative
        // control, and the app turns this report into exit 4.
        {
            pf_ProblemCommand ghost = makeCommand(
                "c_snapshot_ghost", "three_level_tree", pf_ProblemCommandVerb::Pause);
            ghost.targets.nodeIds.push_back("no_such_node");
            pf_ProblemInput_Report ghostReport;
            assert(!pf_ProblemInput::validateCommand(ghost, recovered, ghostReport));
            assert(hasDiagnostic(ghostReport, "command.node_ref"));
        }

        // Reject 2: start against a mid. The lane's second negative control.
        {
            pf_ProblemCommand startMid = makeCommand(
                "c_snapshot_start_mid", "three_level_tree", pf_ProblemCommandVerb::Start);
            startMid.targets.nodeIds.push_back("mid_a");
            pf_ProblemInput_Report midReport;
            assert(!pf_ProblemInput::validateCommand(startMid, recovered, midReport));
            assert(hasDiagnostic(midReport, "command.start_on_mid"));
        }

        // A snapshot whose embedded document is absent is not a snapshot a
        // command can be validated against, and the app refuses rather than
        // falling back to a definition file that may have changed since.
        {
            pf_RuntimeTopologySummary shapeOnly = pf_RuntimeTopology::fromDefinition(tree);
            assert(!shapeOnly.problem.isObject() || shapeOnly.problem.asObject().empty());
        }
    }

    // The rules themselves, each with an accept case and a reject case.
    {
        pf_ProblemInput_Manager runtimeManager;
        pf_ProblemInput_Commit treeCommit;
        require(
            runtimeManager.submitProblem(makeThreeLevelTree(), treeCommit, report),
            report);
        const std::uint64_t revision = runtimeManager.revision();
        assert(revision == 1U);

        pf_RuntimeTopologySummary running =
            pf_RuntimeTopology::fromDefinition(*runtimeManager.snapshot());
        running.nodes.at("leaf_a1").runState = pf_NodeRunState::Solving;
        pf_RuntimeTopologySummary quiet =
            pf_RuntimeTopology::fromDefinition(*runtimeManager.snapshot());
        quiet.nodes.at("leaf_b1").runState = pf_NodeRunState::Solving;

        const auto operationsFor = [](pf_JsonValue operation) {
            pf_JsonValue::Array operations;
            operations.emplace_back(std::move(operation));
            return operations;
        };

        // U1 -- a binding change on a boundary whose child subtree is solving.
        const pf_JsonValue bindingChange = makeOperation(
            "replace", "/topology/boundaries/e3_mid_a_leaf_a1/binding",
            pf_JsonValue(std::string("lagrangian")));
        assert(!runtimeManager.validateUpdateAgainstRuntime(
            makePatchUpdate("u1_reject", "three_level_tree", revision,
                            operationsFor(bindingChange)),
            running, report));
        assert(hasDiagnostic(report, "update.running_paradigm_change"));
        // Accept: the same edit where nothing in leaf_a1's subtree is running.
        require(
            runtimeManager.validateUpdateAgainstRuntime(
                makePatchUpdate("u1_accept_quiet", "three_level_tree", revision,
                                operationsFor(bindingChange)),
                quiet, report),
            report);
        // Accept: interrupt=always authorizes disturbing the solve.
        require(
            runtimeManager.validateUpdateAgainstRuntime(
                makePatchUpdate("u1_accept_always", "three_level_tree", revision,
                                operationsFor(bindingChange),
                                pf_InterruptDirective::Always),
                running, report),
            report);
        assert(hasDiagnostic(report, "update.interrupt_authorized"));

        // U2 -- a placement change on a running subtree.
        const pf_JsonValue placementChange = makeOperation(
            "replace",
            "/topology/nodes/leaf_a1/services/priceSubproblem/placement/explicit/serviceIds/0",
            pf_JsonValue(static_cast<std::uint64_t>(5999U)));
        assert(!runtimeManager.validateUpdateAgainstRuntime(
            makePatchUpdate("u2_reject", "three_level_tree", revision,
                            operationsFor(placementChange)),
            running, report));
        assert(hasDiagnostic(report, "update.running_placement_change"));
        require(
            runtimeManager.validateUpdateAgainstRuntime(
                makePatchUpdate("u2_accept", "three_level_tree", revision,
                                operationsFor(placementChange),
                                pf_InterruptDirective::Always),
                running, report),
            report);

        // U3 -- a solver change on a running subtree. CLP is a legal engine for
        // a price subproblem, so this is refused for the RUNTIME reason, not
        // because the definition became invalid.
        const pf_JsonValue solverChange = makeOperation(
            "replace", "/topology/nodes/leaf_a1/services/priceSubproblem/solver/engine",
            pf_JsonValue(std::string("clp")));
        assert(!runtimeManager.validateUpdateAgainstRuntime(
            makePatchUpdate("u3_reject", "three_level_tree", revision,
                            operationsFor(solverChange)),
            running, report));
        assert(hasDiagnostic(report, "update.running_solver_change"));
        require(
            runtimeManager.validateUpdateAgainstRuntime(
                makePatchUpdate("u3_accept", "three_level_tree", revision,
                                operationsFor(solverChange)),
                quiet, report),
            report);

        // U4 -- removing a node with running descendants. A node and its parent
        // boundary go together, or the tree stops being a tree.
        pf_JsonValue::Array removal;
        removal.emplace_back(makeRemoveOperation("/topology/nodes/leaf_a1"));
        removal.emplace_back(makeRemoveOperation("/topology/boundaries/e3_mid_a_leaf_a1"));
        assert(!runtimeManager.validateUpdateAgainstRuntime(
            makePatchUpdate("u4_reject", "three_level_tree", revision, removal),
            running, report));
        assert(hasDiagnostic(report, "update.running_node_removal"));
        // Not waivable: interrupt=always does not help, because the orphaned
        // descendants still have no parent to report to.
        assert(!runtimeManager.validateUpdateAgainstRuntime(
            makePatchUpdate("u4_reject_always", "three_level_tree", revision, removal,
                            pf_InterruptDirective::Always),
            running, report));
        assert(hasDiagnostic(report, "update.running_node_removal"));
        // Accept: the same removal while nothing in that subtree runs.
        require(
            runtimeManager.validateUpdateAgainstRuntime(
                makePatchUpdate("u4_accept", "three_level_tree", revision, removal),
                quiet, report),
            report);

        // U5 -- model-only and execution-only changes are legal against a live
        // solve, with no interrupt directive needed.
        const pf_JsonValue modelChange = makeOperation(
            "replace", "/resources/models/sub_model/source/inline",
            pf_JsonValue(std::string("var s real >= 0;\nminimize sc: 2 * s;\n")));
        require(
            runtimeManager.validateUpdateAgainstRuntime(
                makePatchUpdate("u5_model", "three_level_tree", revision,
                                operationsFor(modelChange)),
                running, report),
            report);
        const pf_JsonValue executionChange = makeOperation(
            "replace", "/execution/timeLimitSeconds", pf_JsonValue(45.0));
        require(
            runtimeManager.validateUpdateAgainstRuntime(
                makePatchUpdate("u5_execution", "three_level_tree", revision,
                                operationsFor(executionChange)),
                running, report),
            report);

        // U5 -- the optimistic-concurrency rejection still fires FIRST: a stale
        // baseRevision is refused before any runtime rule is consulted, so the
        // report names the conflict and not the paradigm change.
        assert(!runtimeManager.validateUpdateAgainstRuntime(
            makePatchUpdate("u5_stale", "three_level_tree", revision + 1U,
                            operationsFor(bindingChange)),
            running, report));
        assert(hasDiagnostic(report, "manager.revision_conflict"));
        assert(!hasDiagnostic(report, "update.running_paradigm_change"));

        // A summary from another revision cannot be trusted to name the right
        // nodes and is refused as a basis.
        pf_RuntimeTopologySummary stale = running;
        stale.revision = revision + 7U;
        assert(!runtimeManager.validateUpdateAgainstRuntime(
            makePatchUpdate("u5_stale_summary", "three_level_tree", revision,
                            operationsFor(modelChange)),
            stale, report));
        assert(hasDiagnostic(report, "update.stale_runtime_summary"));

        // The dry run committed nothing: every call above left the manager on
        // the revision it started from.
        assert(runtimeManager.revision() == revision);
        assert(runtimeManager.snapshot()->findNode("leaf_a1") != nullptr);
        assert(runtimeManager.snapshot()->boundaries.at("e3_mid_a_leaf_a1").binding ==
               pf_DecompositionBinding::DantzigWolfe);

        // ...and an update the dry run accepted still applies for real, with
        // the same ID it is validated under.
        pf_ProblemInput_Commit realCommit;
        require(
            runtimeManager.applyUpdate(
                makePatchUpdate("u5_model", "three_level_tree", revision,
                                operationsFor(modelChange)),
                realCommit, report),
            report);
        assert(realCommit.newRevision == revision + 1U);
    }

    //----------------------------------------------------------------------
    // The workbench/engines contract blocks, ACCEPTED.
    //
    // The paired REJECT units live in pf_ProblemInput_Adversarial_Tests.cpp.
    // These are the other half: every new block parses, canonicalizes, and
    // round-trips BYTE-STABLY, and -- the property the whole pass rests on --
    // a definition that states none of them canonicalizes to exactly the bytes
    // it did before they existed.
    //
    // Several of these documents are REFUSED by the compatibility ratchet, and
    // that is not what is under test here: the assertions below are about the
    // codec, so they read the canonical document rather than the status. A
    // refusal is not a reason to lose what the author wrote, and a build that
    // retires the refusal will need every byte of it.
    //----------------------------------------------------------------------
    {
        // The BYTE-STABILITY BASELINE: a document that states none of the
        // keys the cases below add. Its hash
        // is captured here and every case below is measured against it.
        const pf_ProblemDefinition base = makeThreeLevelTree();
        pf_ProblemDefinition baseParsed;
        require(
            pf_ProblemInput::parseProblemValue(
                pf_ProblemInput::toJson(base), baseParsed, report),
            report);
        const std::string baseCanonical = baseParsed.canonicalDocument.dump(2);
        const std::string baseHash = baseParsed.contentHash;

        // None of the three top-level keys appears, and neither does
        // solver.guarantee. Absent is not empty: an emitted-but-empty block
        // would move every existing definition's contentHash.
        assert(baseParsed.canonicalDocument.find("runSpec") == nullptr);
        assert(baseParsed.canonicalDocument.find("observability") == nullptr);
        assert(baseParsed.canonicalDocument.find("catalog") == nullptr);
        assert(baseParsed.canonicalDocument.at("topology").at("nodes").at("root")
                          .at("services").at("priceMaster").at("solver")
                          .find("guarantee") == nullptr);
        assert(!baseParsed.runSpec.present);
        assert(!baseParsed.observability.present);
        assert(!baseParsed.catalog.present);

        // A canonicalized definition canonicalizes again to the same bytes.
        {
            pf_ProblemDefinition again;
            require(
                pf_ProblemInput::parseProblemValue(
                    baseParsed.canonicalDocument, again, report),
                report);
            assert(again.canonicalDocument.dump(2) == baseCanonical);
            assert(again.contentHash == baseHash);
        }

        // -- runSpec, accepted at mode 'once' and round-tripped whole. Every
        // default is materialized INSIDE a present block, so two spellings of
        // the same schedule hash alike; the block itself is still emitted only
        // when stated, which is what keeps the baseline above stable.
        {
            pf_ProblemDefinition problem = makeThreeLevelTree();
            problem.runSpec.present = true;
            problem.runSpec.mode = "once";
            problem.runSpec.overlap = "queue";
            problem.runSpec.warmStart.policy = "cold";
            problem.runSpec.stop.consecutiveFailures = 7U;
            problem.runSpec.stop.hasMaxRuns = true;
            problem.runSpec.stop.maxRuns = 12U;

            pf_ProblemDefinition parsedRunSpec;
            require(
                pf_ProblemInput::parseProblemValue(
                    pf_ProblemInput::toJson(problem), parsedRunSpec, report),
                report);
            assert(parsedRunSpec.runSpec.present);
            assert(parsedRunSpec.runSpec.mode == "once");
            assert(parsedRunSpec.runSpec.overlap == "queue");
            assert(parsedRunSpec.runSpec.warmStart.policy == "cold");
            assert(parsedRunSpec.runSpec.warmStart.fallback == "cold");
            assert(parsedRunSpec.runSpec.stop.consecutiveFailures == 7U);
            assert(parsedRunSpec.runSpec.stop.hasMaxRuns);
            assert(parsedRunSpec.runSpec.stop.maxRuns == 12U);
            // Stating a schedule CHANGES the document, and therefore the hash.
            assert(parsedRunSpec.contentHash != baseHash);

            pf_ProblemDefinition again;
            require(
                pf_ProblemInput::parseProblemValue(
                    parsedRunSpec.canonicalDocument, again, report),
                report);
            assert(again.canonicalDocument.dump(2) ==
                   parsedRunSpec.canonicalDocument.dump(2));
            assert(again.contentHash == parsedRunSpec.contentHash);
        }

        // -- runSpec 'counted' with its count, and 'interval' with its period:
        // the two conditionally-required fields, accepted when supplied. The
        // companion field is emitted ONLY for the mode that reads it, so
        // 'counted' carries no intervalSeconds key at all.
        {
            pf_ProblemDefinition problem = makeThreeLevelTree();
            problem.runSpec.present = true;
            problem.runSpec.mode = "counted";
            problem.runSpec.hasCount = true;
            problem.runSpec.count = 4U;

            pf_ProblemDefinition parsedCounted;
            pf_ProblemInput_Report countedReport;
            pf_ProblemInput::parseProblemValue(
                pf_ProblemInput::toJson(problem), parsedCounted, countedReport);
            assert(parsedCounted.runSpec.mode == "counted");
            assert(parsedCounted.runSpec.hasCount);
            assert(parsedCounted.runSpec.count == 4U);
            assert(!parsedCounted.runSpec.hasIntervalSeconds);
            const pf_JsonValue& counted = parsedCounted.canonicalDocument.at("runSpec");
            assert(counted.find("count") != nullptr);
            assert(counted.find("intervalSeconds") == nullptr);
        }
        {
            pf_ProblemDefinition problem = makeThreeLevelTree();
            problem.runSpec.present = true;
            problem.runSpec.mode = "interval";
            problem.runSpec.hasIntervalSeconds = true;
            problem.runSpec.intervalSeconds = 90.0;

            pf_ProblemDefinition parsedInterval;
            pf_ProblemInput_Report intervalReport;
            pf_ProblemInput::parseProblemValue(
                pf_ProblemInput::toJson(problem), parsedInterval, intervalReport);
            assert(parsedInterval.runSpec.mode == "interval");
            assert(parsedInterval.runSpec.hasIntervalSeconds);
            assert(parsedInterval.runSpec.intervalSeconds == 90.0);
            assert(!parsedInterval.runSpec.hasCount);
            const pf_JsonValue& interval = parsedInterval.canonicalDocument.at("runSpec");
            assert(interval.find("intervalSeconds") != nullptr);
            assert(interval.find("count") == nullptr);
        }

        // -- observability, accepted at the documented defaults and round-
        // tripped whole. The defaults describe what the runtime already does,
        // which is exactly why this document is accepted rather than refused.
        {
            pf_ProblemDefinition problem = makeThreeLevelTree();
            problem.observability.present = true;

            pf_ProblemDefinition parsedObservability;
            require(
                pf_ProblemInput::parseProblemValue(
                    pf_ProblemInput::toJson(problem), parsedObservability, report),
                report);
            assert(parsedObservability.observability.present);
            assert(parsedObservability.observability.results.stream);
            assert(parsedObservability.observability.results.include ==
                   std::vector<std::string>{"overall"});
            assert(parsedObservability.observability.logs.display == "none");
            assert(parsedObservability.observability.logs.persist);
            assert(parsedObservability.contentHash != baseHash);

            pf_ProblemDefinition again;
            require(
                pf_ProblemInput::parseProblemValue(
                    parsedObservability.canonicalDocument, again, report),
                report);
            assert(again.canonicalDocument.dump(2) ==
                   parsedObservability.canonicalDocument.dump(2));
        }

        // -- catalog, accepted populated. INERT: never refused, and preserved
        // exactly, because a block that is never refused but quietly dropped
        // would be worse than one that is refused.
        {
            pf_ProblemDefinition problem = makeThreeLevelTree();
            problem.catalog.present = true;
            problem.catalog.applicationId = "microfactory.router-2";
            problem.catalog.title = "Microfactory Router";
            problem.catalog.tags = {"logistics", "nightly"};

            pf_ProblemDefinition parsedCatalog;
            require(
                pf_ProblemInput::parseProblemValue(
                    pf_ProblemInput::toJson(problem), parsedCatalog, report),
                report);
            assert(parsedCatalog.catalog.present);
            assert(parsedCatalog.catalog.applicationId == "microfactory.router-2");
            assert(parsedCatalog.catalog.title == "Microfactory Router");
            assert(parsedCatalog.catalog.tags ==
                   std::vector<std::string>({"logistics", "nightly"}));
            assert(parsedCatalog.contentHash != baseHash);

            pf_ProblemDefinition again;
            require(
                pf_ProblemInput::parseProblemValue(
                    parsedCatalog.canonicalDocument, again, report),
                report);
            assert(again.canonicalDocument.dump(2) ==
                   parsedCatalog.canonicalDocument.dump(2));
            assert(again.contentHash == parsedCatalog.contentHash);
        }

        // -- placement.spawn round-trips whole, refusal notwithstanding.
        {
            pf_ProblemDefinition problem = makeThreeLevelTree();
            pf_PlacementSpec& placement =
                problem.nodes.at("leaf_a1").services.at(pf_ServiceRole::PriceSubproblem).placement;
            placement = pf_PlacementSpec();
            placement.mode = pf_PlacementSpec::Mode::Spawn;
            placement.spawn.count = 3U;
            pf_JsonValue::Object launcherOptions;
            launcherOptions.emplace("binary", std::string("pf_SubService"));
            placement.spawn.options = pf_JsonValue(std::move(launcherOptions));

            pf_ProblemDefinition parsedSpawn;
            pf_ProblemInput_Report spawnReport;
            pf_ProblemInput::parseProblemValue(
                pf_ProblemInput::toJson(problem), parsedSpawn, spawnReport);
            const pf_PlacementSpec& roundTripped =
                parsedSpawn.nodes.at("leaf_a1")
                           .services.at(pf_ServiceRole::PriceSubproblem).placement;
            assert(roundTripped.mode == pf_PlacementSpec::Mode::Spawn);
            assert(roundTripped.spawn.count == 3U);
            // 'options' is opaque by contract, exactly as solver options are:
            // it is carried through untouched, not interpreted.
            assert(roundTripped.spawn.options.isObject());
            assert(roundTripped.spawn.options.at("binary").asString() == "pf_SubService");

            pf_ProblemDefinition again;
            pf_ProblemInput_Report againReport;
            pf_ProblemInput::parseProblemValue(
                parsedSpawn.canonicalDocument, again, againReport);
            assert(again.canonicalDocument.dump(2) == parsedSpawn.canonicalDocument.dump(2));
        }

        // -- placement.auto round-trips whole, in ORDER, refusal
        // notwithstanding. Order is the entire meaning of the list.
        {
            pf_ProblemDefinition problem = makeThreeLevelTree();
            pf_PlacementSpec& placement =
                problem.nodes.at("leaf_a1").services.at(pf_ServiceRole::PriceSubproblem).placement;
            placement = pf_PlacementSpec();
            placement.mode = pf_PlacementSpec::Mode::Auto;
            pf_PlacementSpec first;
            first.mode = pf_PlacementSpec::Mode::Explicit;
            first.explicitServiceIds.push_back(6001U);
            pf_PlacementSpec second;
            second.mode = pf_PlacementSpec::Mode::Query;
            second.query.type = "S";
            second.query.count = 2U;
            second.query.requireCapabilities.push_back("gpu");
            pf_PlacementSpec third;
            third.mode = pf_PlacementSpec::Mode::Spawn;
            third.spawn.count = 3U;
            placement.alternatives.push_back(first);
            placement.alternatives.push_back(second);
            placement.alternatives.push_back(third);

            pf_ProblemDefinition parsedAuto;
            pf_ProblemInput_Report autoReport;
            pf_ProblemInput::parseProblemValue(
                pf_ProblemInput::toJson(problem), parsedAuto, autoReport);
            const pf_PlacementSpec& roundTripped =
                parsedAuto.nodes.at("leaf_a1")
                          .services.at(pf_ServiceRole::PriceSubproblem).placement;
            assert(roundTripped.mode == pf_PlacementSpec::Mode::Auto);
            assert(roundTripped.alternatives.size() == 3U);
            assert(roundTripped.alternatives[0].mode == pf_PlacementSpec::Mode::Explicit);
            assert(roundTripped.alternatives[0].explicitServiceIds ==
                   std::vector<std::uint64_t>{6001U});
            assert(roundTripped.alternatives[1].mode == pf_PlacementSpec::Mode::Query);
            assert(roundTripped.alternatives[1].query.type == "S");
            assert(roundTripped.alternatives[1].query.count == 2U);
            assert(roundTripped.alternatives[2].mode == pf_PlacementSpec::Mode::Spawn);
            assert(roundTripped.alternatives[2].spawn.count == 3U);

            pf_ProblemDefinition again;
            pf_ProblemInput_Report againReport;
            pf_ProblemInput::parseProblemValue(
                parsedAuto.canonicalDocument, again, againReport);
            assert(again.canonicalDocument.dump(2) == parsedAuto.canonicalDocument.dump(2));
        }

        // -- solver.guarantee round-trips whole, refusal notwithstanding, and
        // a fallback engine legal for the role is carried with it.
        {
            pf_ProblemDefinition problem = makeThreeLevelTree();
            pf_SolverGuarantee& guarantee =
                problem.nodes.at("leaf_a1")
                       .services.at(pf_ServiceRole::PriceSubproblem).solver.guarantee;
            guarantee.present = true;
            guarantee.requirement = "best_effort";
            guarantee.onUncertifiedAction = "fallback";
            guarantee.hasFallbackEngine = true;
            guarantee.fallbackEngine = pf_SolverEngine::Cbc;

            pf_ProblemDefinition parsedGuarantee;
            pf_ProblemInput_Report guaranteeReport;
            pf_ProblemInput::parseProblemValue(
                pf_ProblemInput::toJson(problem), parsedGuarantee, guaranteeReport);
            const pf_SolverGuarantee& roundTripped =
                parsedGuarantee.nodes.at("leaf_a1")
                               .services.at(pf_ServiceRole::PriceSubproblem).solver.guarantee;
            assert(roundTripped.present);
            assert(roundTripped.requirement == "best_effort");
            assert(roundTripped.onUncertifiedAction == "fallback");
            assert(roundTripped.hasFallbackEngine);
            assert(roundTripped.fallbackEngine == pf_SolverEngine::Cbc);
            // The role-compatibility rule passed: cbc IS legal on a price
            // subproblem, so the only complaint is the ratchet's.
            assert(!hasDiagnostic(
                guaranteeReport, "solver.guarantee_fallback_engine_role_incompatible"));
            assert(!hasDiagnostic(
                guaranteeReport, "solver.guarantee_fallback_engine_required"));

            pf_ProblemDefinition again;
            pf_ProblemInput_Report againReport;
            pf_ProblemInput::parseProblemValue(
                parsedGuarantee.canonicalDocument, again, againReport);
            assert(again.canonicalDocument.dump(2) ==
                   parsedGuarantee.canonicalDocument.dump(2));
        }

        //------------------------------------------------------------------
        // THE CONTRACT -- the speculation and certification blocks.
        //
        // The certification cases below assemble their fields in the
        // JSON. 'always' is the default inline certification, so a document
        // that states it has the canonical bytes of one that does not; the
        // other two modes, terminal_only and sampled, are accepted and
        // CARRIED into pf_SolverCertification, and their case pins the
        // carriage.
        //
        // THE SPECULATION CASE IS DIFFERENT: the farm executes, so the
        // block has a reader and therefore a struct member and a canonical
        // emission, and the case below pins acceptance and carriage.
        //------------------------------------------------------------------
        const std::string sfChild = "/topology/nodes/leaf_a1/services/priceSubproblem";

        // -- solver.speculation on a LEGAL binding, RETIRED (lane pfe006-farm):
        //    the document is ACCEPTED, the two semantic rules do not fire, the
        //    block ARRIVES in the struct with the values the document stated,
        //    and it survives canonicalization -- while a binding that names no
        //    farm materializes nothing in the canonical bytes.
        {
            pf_JsonValue document = pf_ProblemInput::toJson(makeThreeLevelTree());
            pf_JsonValue* solver = document.findPointer(sfChild + "/solver");
            assert(solver != nullptr && solver->isObject());

            pf_JsonValue::Object perturbation;
            perturbation.emplace("epsilon", pf_JsonValue(0.05));
            perturbation.emplace("seed", pf_JsonValue(static_cast<std::uint64_t>(7)));
            pf_JsonValue::Object speculation;
            speculation.emplace("columns", pf_JsonValue(static_cast<std::uint64_t>(4)));
            speculation.emplace("perturbation", pf_JsonValue(std::move(perturbation)));
            solver->asObject().emplace("speculation", pf_JsonValue(std::move(speculation)));

            pf_ProblemDefinition parsedFarm;
            pf_ProblemInput_Report farmReport;
            const pf_Status farmStatus =
                pf_ProblemInput::parseProblemValue(document, parsedFarm, farmReport);
            assert(farmStatus.ok());
            assert(!hasDiagnostic(farmReport, "solver.speculation_not_executed"));
            assert(!hasDiagnostic(farmReport, "solver.speculation_role_incompatible"));
            assert(!hasDiagnostic(farmReport, "solver.speculation_lp_capability_required"));

            // THE CARRIAGE. "No error" alone would be satisfied by a codec that
            // silently dropped the block.
            const pf_SolverSpeculation& farm =
                parsedFarm.nodes.at("leaf_a1")
                          .services.at(pf_ServiceRole::PriceSubproblem)
                          .solver.speculation;
            assert(farm.present);
            assert(farm.columns == 4U);
            assert(farm.epsilon == 0.05);
            assert(farm.seed == 7ULL);

            // THE ROUND TRIP, byte for byte at the canonical form.
            const pf_JsonValue exported = pf_ProblemInput::toJson(parsedFarm);
            const pf_JsonValue* exportedFarm =
                exported.findPointer(sfChild + "/solver/speculation");
            assert(exportedFarm != nullptr && exportedFarm->isObject());

            pf_ProblemDefinition reparsed;
            pf_ProblemInput_Report reparseReport;
            pf_ProblemInput::parseProblemValue(exported, reparsed, reparseReport);
            assert(pf_ProblemInput::toJson(reparsed).dump(2) == exported.dump(2));

            const pf_SolverSpeculation& reparsedFarm =
                reparsed.nodes.at("leaf_a1")
                        .services.at(pf_ServiceRole::PriceSubproblem)
                        .solver.speculation;
            assert(reparsedFarm.present);
            assert(reparsedFarm.columns == farm.columns);
            assert(reparsedFarm.epsilon == farm.epsilon);
            assert(reparsedFarm.seed == farm.seed);

            // AN OMITTED SEED DEFAULTS TO 0 AND IS THEN MATERIALIZED, which is
            // what makes two spellings of one farm hash alike.
            {
                pf_JsonValue seedless = pf_ProblemInput::toJson(makeThreeLevelTree());
                pf_JsonValue* seedlessSolver = seedless.findPointer(sfChild + "/solver");
                assert(seedlessSolver != nullptr && seedlessSolver->isObject());
                pf_JsonValue::Object bareP;
                bareP.emplace("epsilon", pf_JsonValue(0.05));
                pf_JsonValue::Object bareS;
                bareS.emplace("columns", pf_JsonValue(static_cast<std::uint64_t>(4)));
                bareS.emplace("perturbation", pf_JsonValue(std::move(bareP)));
                seedlessSolver->asObject().emplace("speculation", pf_JsonValue(std::move(bareS)));

                pf_ProblemDefinition parsedSeedless;
                pf_ProblemInput_Report seedlessReport;
                const pf_Status seedlessStatus = pf_ProblemInput::parseProblemValue(
                    seedless, parsedSeedless, seedlessReport);
                assert(seedlessStatus.ok());
                const pf_SolverSpeculation& bareFarm =
                    parsedSeedless.nodes.at("leaf_a1")
                                  .services.at(pf_ServiceRole::PriceSubproblem)
                                  .solver.speculation;
                assert(bareFarm.present);
                assert(bareFarm.seed == 0ULL);
                const pf_JsonValue* emittedSeed = pf_ProblemInput::toJson(parsedSeedless)
                    .findPointer(sfChild + "/solver/speculation/perturbation/seed");
                assert(emittedSeed != nullptr);
            }

            // THE NO-CARRIAGE HALF: an ABSENT block is not materialized, so it
            // moves no document's contentHash.
            const pf_JsonValue plain = pf_ProblemInput::toJson(makeThreeLevelTree());
            assert(plain.findPointer(sfChild + "/solver/speculation") == nullptr);
        }

        // -- solver.guarantee.certification with mode 'always' is ACCEPTED,
        //    and the acceptance is EXACT: 'always' is the default inline certification, so
        //    the canonical bytes of the document that carries it are the
        //    canonical bytes of the document that does not.
        {
            pf_ProblemDefinition problem = makeThreeLevelTree();
            problem.nodes.at("leaf_a1")
                   .services.at(pf_ServiceRole::PriceSubproblem)
                   .solver.guarantee.present = true;

            const pf_JsonValue plain = pf_ProblemInput::toJson(problem);
            pf_JsonValue document = plain;
            pf_JsonValue* guarantee = document.findPointer(sfChild + "/solver/guarantee");
            assert(guarantee != nullptr && guarantee->isObject());
            pf_JsonValue::Object policy;
            policy.emplace("mode", pf_JsonValue(std::string("always")));
            pf_JsonValue::Object certification;
            certification.emplace("policy", pf_JsonValue(std::move(policy)));
            guarantee->asObject().emplace(
                "certification", pf_JsonValue(std::move(certification)));

            pf_ProblemDefinition parsedAlways;
            pf_ProblemInput_Report alwaysReport;
            require(
                pf_ProblemInput::parseProblemValue(document, parsedAlways, alwaysReport),
                alwaysReport);

            pf_ProblemDefinition parsedPlain;
            pf_ProblemInput_Report plainReport;
            require(
                pf_ProblemInput::parseProblemValue(plain, parsedPlain, plainReport),
                plainReport);
            assert(parsedAlways.canonicalDocument.dump(2) ==
                   parsedPlain.canonicalDocument.dump(2));
            assert(parsedAlways.contentHash == parsedPlain.contentHash);

            // And the canonical document round-trips, as every accepted shape
            // in this suite must.
            pf_ProblemDefinition again;
            pf_ProblemInput_Report againReport;
            pf_ProblemInput::parseProblemValue(
                parsedAlways.canonicalDocument, again, againReport);
            assert(again.canonicalDocument.dump(2) ==
                   parsedAlways.canonicalDocument.dump(2));

            // -- and the OTHER TWO MODES (ratchet entries S2 and S3, RETIRED)
            //    are ACCEPTED and CARRIED: no certification_mode_not_executed,
            //    neither pairing rule fired, and the carriage below.
            for (const char* mode : {"terminal_only", "sampled"})
            {
                pf_JsonValue accepted = plain;
                pf_JsonValue* acceptedGuarantee =
                    accepted.findPointer(sfChild + "/solver/guarantee");
                assert(acceptedGuarantee != nullptr && acceptedGuarantee->isObject());
                pf_JsonValue::Object acceptedPolicy;
                acceptedPolicy.emplace("mode", pf_JsonValue(std::string(mode)));
                if (std::string(mode) == "sampled")
                {
                    acceptedPolicy.emplace("sampleRate", pf_JsonValue(0.25));
                }
                pf_JsonValue::Object acceptedCertification;
                acceptedCertification.emplace("policy", pf_JsonValue(std::move(acceptedPolicy)));
                acceptedGuarantee->asObject().emplace(
                    "certification", pf_JsonValue(std::move(acceptedCertification)));

                pf_ProblemDefinition parsedAccepted;
                pf_ProblemInput_Report acceptedReport;
                const pf_Status acceptedStatus =
                    pf_ProblemInput::parseProblemValue(accepted, parsedAccepted, acceptedReport);
                assert(acceptedStatus.ok());
                assert(!hasDiagnostic(
                    acceptedReport, "solver.certification_mode_not_executed"));
                // The pairing rule still did not fire, exactly as before.
                assert(!hasDiagnostic(
                    acceptedReport, "solver.certification_sample_rate_required"));
                assert(!hasDiagnostic(
                    acceptedReport, "solver.certification_sample_rate_not_applicable"));

                // THE CARRIAGE: the block ARRIVES IN THE STRUCT.
                const pf_SolverCertification& policyOut =
                    parsedAccepted.nodes.at("leaf_a1")
                                  .services.at(pf_ServiceRole::PriceSubproblem)
                                  .solver.guarantee.certification;
                assert(policyOut.present);
                assert(policyOut.mode == std::string(mode));
                if (std::string(mode) == "sampled")
                {
                    assert(policyOut.hasSampleRate);
                    assert(policyOut.sampleRate == 0.25);
                }
                else
                {
                    assert(!policyOut.hasSampleRate);
                }

                // AND IT IS EMITTED, because it is not 'always' and therefore
                // is not semantically identical to an absent block.
                const pf_JsonValue emitted = pf_ProblemInput::toJson(parsedAccepted);
                const pf_JsonValue* emittedMode = emitted.findPointer(
                    sfChild + "/solver/guarantee/certification/policy/mode");
                assert(emittedMode != nullptr);
                assert(emittedMode->asString() == std::string(mode));
                // An omitted seed defaults to 0 and is then MATERIALIZED, so
                // two spellings of one policy hash alike.
                assert(emitted.findPointer(
                    sfChild + "/solver/guarantee/certification/policy/seed") != nullptr);

                // The canonical form is IDEMPOTENT.
                pf_ProblemDefinition reparsed;
                pf_ProblemInput_Report reparsedReport;
                pf_ProblemInput::parseProblemValue(
                    parsedAccepted.canonicalDocument, reparsed, reparsedReport);
                assert(reparsed.canonicalDocument.dump(2) ==
                       parsedAccepted.canonicalDocument.dump(2));
            }

            // THE NO-CARRIAGE HALF: a guarantee that names NO certification
            // block does not materialize one.
            assert(plain.findPointer(sfChild + "/solver/guarantee/certification") == nullptr);

            //--------------------------------------------------------------
            // riderTimeout, ratchet entry T1, at the PARSE level, RETIRED: the
            // document is ACCEPTED and the block CARRIED, mirroring the
            // certification carriage case a few lines up field for field: the
            // struct, the canonical emission, the contentHash's IDEMPOTENCE, and
            // then T2 -- which is REFUSED, and total.
            //--------------------------------------------------------------
            {
                pf_JsonValue accepted = plain;
                pf_JsonValue* acceptedGuarantee =
                    accepted.findPointer(sfChild + "/solver/guarantee");
                assert(acceptedGuarantee != nullptr && acceptedGuarantee->isObject());

                pf_JsonValue::Object riderPolicy;
                riderPolicy.emplace("mode", pf_JsonValue(std::string("terminal_only")));
                pf_JsonValue::Object riderBlock;
                riderBlock.emplace("deadlineSeconds", pf_JsonValue(30.0));
                riderBlock.emplace("retries", pf_JsonValue(static_cast<std::uint64_t>(2)));
                riderBlock.emplace("onExhaustion", pf_JsonValue(std::string("fail_run")));
                pf_JsonValue::Object riderCertification;
                riderCertification.emplace("policy", pf_JsonValue(std::move(riderPolicy)));
                riderCertification.emplace("riderTimeout", pf_JsonValue(std::move(riderBlock)));
                acceptedGuarantee->asObject().emplace(
                    "certification", pf_JsonValue(std::move(riderCertification)));

                pf_ProblemDefinition parsedAccepted;
                pf_ProblemInput_Report acceptedReport;
                const pf_Status acceptedStatus =
                    pf_ProblemInput::parseProblemValue(accepted, parsedAccepted, acceptedReport);
                // ACCEPTED.
                assert(acceptedStatus.ok());
                assert(!hasDiagnostic(acceptedReport, "solver.rider_timeout_not_executed"));
                // The two SEMANTIC rules do not fire:
                // they never retire, and this document is never the sort they
                // refuse.
                assert(!hasDiagnostic(acceptedReport, "solver.rider_timeout_pairing"));
                assert(!hasDiagnostic(acceptedReport, "solver.rider_timeout_domain"));

                // THE CARRIAGE, LINK 1: the block ARRIVES IN THE STRUCT, beside
                // the policy it is paired with.
                const pf_SolverCertification& riderOut =
                    parsedAccepted.nodes.at("leaf_a1")
                                  .services.at(pf_ServiceRole::PriceSubproblem)
                                  .solver.guarantee.certification;
                assert(riderOut.present);
                assert(riderOut.mode == std::string("terminal_only"));
                assert(riderOut.hasRiderTimeout);
                assert(riderOut.riderDeadlineSeconds == 30.0);
                assert(riderOut.riderRetries == 2ULL);
                assert(riderOut.riderOnExhaustion == std::string("fail_run"));

                // THE CARRIAGE, CANONICAL EMISSION: all three fields reach the
                // canonical document, because all three are REQUIRED when the
                // block is present and none of them has a second spelling.
                const pf_JsonValue emittedRider = pf_ProblemInput::toJson(parsedAccepted);
                const std::string riderAt =
                    sfChild + "/solver/guarantee/certification/riderTimeout";
                const pf_JsonValue* emittedDeadline =
                    emittedRider.findPointer(riderAt + "/deadlineSeconds");
                const pf_JsonValue* emittedRetries =
                    emittedRider.findPointer(riderAt + "/retries");
                const pf_JsonValue* emittedOnExhaustion =
                    emittedRider.findPointer(riderAt + "/onExhaustion");
                assert(emittedDeadline != nullptr);
                assert(emittedRetries != nullptr);
                assert(emittedOnExhaustion != nullptr);
                assert(emittedOnExhaustion->asString() == std::string("fail_run"));

                // THE CONTENTHASH IS IDEMPOTENT. Canonicalizing the canonical
                // document moves not one byte and not one bit of the hash --
                // which is what makes the block SURVIVE a store-and-export
                // round trip rather than merely appear in one emission.
                pf_ProblemDefinition riderAgain;
                pf_ProblemInput_Report riderAgainReport;
                pf_ProblemInput::parseProblemValue(
                    parsedAccepted.canonicalDocument, riderAgain, riderAgainReport);
                assert(riderAgain.canonicalDocument.dump(2) ==
                       parsedAccepted.canonicalDocument.dump(2));
                assert(riderAgain.contentHash == parsedAccepted.contentHash);
                // And the re-parse carries the same three values, so the
                // idempotence holds OF THE BLOCK and not only of the bytes
                // around it.
                const pf_SolverCertification& riderReparsed =
                    riderAgain.nodes.at("leaf_a1")
                              .services.at(pf_ServiceRole::PriceSubproblem)
                              .solver.guarantee.certification;
                assert(riderReparsed.hasRiderTimeout);
                assert(riderReparsed.riderDeadlineSeconds == 30.0);
                assert(riderReparsed.riderRetries == 2ULL);
                assert(riderReparsed.riderOnExhaustion == std::string("fail_run"));
            }

            // T2 -- onExhaustion 'degrade' -- IS STILL REFUSED, and the refusal
            // is still TOTAL. This is the half of the retired block above that
            // did NOT become false, re-made against the entry that survives:
            // ratchet entry T2 retires in a future campaign and no pass is
            // scheduled, so a degrade document is refused at submit and carries
            // NOTHING -- not the rider block, and not the certification block
            // beside it either.
            {
                pf_JsonValue refusedT2 = plain;
                pf_JsonValue* refusedGuarantee =
                    refusedT2.findPointer(sfChild + "/solver/guarantee");
                assert(refusedGuarantee != nullptr && refusedGuarantee->isObject());

                pf_JsonValue::Object t2Policy;
                t2Policy.emplace("mode", pf_JsonValue(std::string("terminal_only")));
                pf_JsonValue::Object t2Block;
                t2Block.emplace("deadlineSeconds", pf_JsonValue(30.0));
                t2Block.emplace("retries", pf_JsonValue(static_cast<std::uint64_t>(2)));
                t2Block.emplace("onExhaustion", pf_JsonValue(std::string("degrade")));
                pf_JsonValue::Object t2Certification;
                t2Certification.emplace("policy", pf_JsonValue(std::move(t2Policy)));
                t2Certification.emplace("riderTimeout", pf_JsonValue(std::move(t2Block)));
                refusedGuarantee->asObject().emplace(
                    "certification", pf_JsonValue(std::move(t2Certification)));

                pf_ProblemDefinition parsedRefused;
                pf_ProblemInput_Report refusedReport;
                const pf_Status refusedStatus =
                    pf_ProblemInput::parseProblemValue(refusedT2, parsedRefused, refusedReport);
                assert(!refusedStatus);
                assert(hasDiagnostic(refusedReport, "solver.rider_timeout_not_executed"));
                assert(!hasDiagnostic(refusedReport, "solver.rider_timeout_pairing"));
                assert(!hasDiagnostic(refusedReport, "solver.rider_timeout_domain"));
                assert(!parsedRefused.nodes.at("leaf_a1")
                                     .services.at(pf_ServiceRole::PriceSubproblem)
                                     .solver.guarantee.certification.present);
                // AND THE CARRIAGE IS TOTAL IN THE SAME DIRECTION: a refused
                // rider block reaches the member no more than a refused policy
                // does. This is the staging object at the foot of
                // validateSolverCertification() doing its job.
                assert(!parsedRefused.nodes.at("leaf_a1")
                                     .services.at(pf_ServiceRole::PriceSubproblem)
                                     .solver.guarantee.certification.hasRiderTimeout);
            }

            // THE ABSENT BLOCK IS IDEMPOTENT. A document with a certification
            // policy and NO riderTimeout is accepted, canonicalizes without the
            // member, and canonicalizing it again moves not one byte -- which
            // is the whole of the defaults-off claim inside the codec.
            {
                pf_JsonValue kept = plain;
                pf_JsonValue* keptGuarantee = kept.findPointer(sfChild + "/solver/guarantee");
                assert(keptGuarantee != nullptr && keptGuarantee->isObject());
                pf_JsonValue::Object keptPolicy;
                keptPolicy.emplace("mode", pf_JsonValue(std::string("terminal_only")));
                pf_JsonValue::Object keptCertification;
                keptCertification.emplace("policy", pf_JsonValue(std::move(keptPolicy)));
                keptGuarantee->asObject().emplace(
                    "certification", pf_JsonValue(std::move(keptCertification)));

                pf_ProblemDefinition parsedKept;
                pf_ProblemInput_Report keptReport;
                require(
                    pf_ProblemInput::parseProblemValue(kept, parsedKept, keptReport),
                    keptReport);
                assert(!hasDiagnostic(keptReport, "solver.rider_timeout_not_executed"));
                assert(!hasDiagnostic(keptReport, "solver.rider_timeout_pairing"));
                assert(!hasDiagnostic(keptReport, "solver.rider_timeout_domain"));
                assert(parsedKept.canonicalDocument.findPointer(
                           sfChild + "/solver/guarantee/certification/riderTimeout") == nullptr);

                pf_ProblemDefinition keptAgain;
                pf_ProblemInput_Report keptAgainReport;
                pf_ProblemInput::parseProblemValue(
                    parsedKept.canonicalDocument, keptAgain, keptAgainReport);
                assert(keptAgain.canonicalDocument.dump(2) ==
                       parsedKept.canonicalDocument.dump(2));
                assert(keptAgain.contentHash == parsedKept.contentHash);
            }
        }

        // And the baseline is unmoved by all of the above: the same definition
        // that opened this block still canonicalizes to the same bytes.
        {
            pf_ProblemDefinition final;
            require(
                pf_ProblemInput::parseProblemValue(
                    pf_ProblemInput::toJson(makeThreeLevelTree()), final, report),
                report);
            assert(final.canonicalDocument.dump(2) == baseCanonical);
            assert(final.contentHash == baseHash);
        }
    }

    testFileNameIsOneGraphMapField(temporaryRoot / "smoke_variants");
    testServiceIdBound(temporaryRoot / "smoke_variants");
    testPerServiceIdContentIsIdsOnly(temporaryRoot / "smoke_variants");
    testLimits();
    testTimeLimits();
    testPricingCallCeiling();
    testPatchCommand();
    testSnapshotWindow();
    testResultsWindowZero();

    fs::remove_all(temporaryRoot, cleanupError);
    std::cout << "pf_ProblemInput tests passed\n";
    return 0;
}
