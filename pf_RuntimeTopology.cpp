//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_RuntimeTopology.h"
#include "pf_RevisionArtifactLock.h"

#include <cerrno>
#include <sys/stat.h>

#include <algorithm>
#include <map>
#include <set>
#include <utility>

namespace
{

using Object = pf_JsonValue::Object;
using Array = pf_JsonValue::Array;

pf_Error makeSummaryError(const char* code, std::string message, std::string pointer)
{
    pf_Error error;
    error.severity = pf_ErrorSeverity::Error;
    error.category = pf_ErrorCategory::Validation;
    error.code = code ? code : pf_ErrorCodes::InvalidData;
    error.message = std::move(message);
    if (!pointer.empty()) error.context.details["pointer"] = std::move(pointer);
    return error;
}

// the lock on a snapshot's path, or why it could not be taken
pf_Status revisionLockStatus(const pf_RevisionArtifactLock& lock, const std::string& fileName)
{
    if (lock.ownsLock()) return pf_Status::success();
    pf_Error error;
    error.severity = pf_ErrorSeverity::Error;
    error.category = pf_ErrorCategory::State;
    error.code = pf_ErrorCodes::GeneralFailure;
    error.message = "Could not lock revision artifacts: " + lock.errorText();
    error.context.details["file"] = fileName;
    return pf_Status::failure(std::move(error));
}

pf_Status statusFor(const pf_ProblemInput_Report& report)
{
    if (report.ok()) return pf_Status::success();
    for (const auto& diagnostic : report.diagnostics())
    {
        if (diagnostic.level != pf_ProblemInput_DiagnosticLevel::Error) continue;
        return pf_Status::failure(makeSummaryError(
            pf_ErrorCodes::InvalidData,
            diagnostic.message,
            diagnostic.pointer));
    }
    return pf_Status::failure(makeSummaryError(
        pf_ErrorCodes::InvalidData,
        "Runtime-topology validation failed.",
        std::string()));
}

const pf_JsonValue* member(const Object& object, const char* name)
{
    const auto iterator = object.find(name);
    return iterator == object.end() ? nullptr : &iterator->second;
}

bool paradigmFromString(std::string_view text, pf_DecompositionParadigm& value) noexcept
{
    if (text == "price_directed") value = pf_DecompositionParadigm::PriceDirected;
    else if (text == "resource_directed") value = pf_DecompositionParadigm::ResourceDirected;
    else return false;
    return true;
}

bool nodeRoleFromString(std::string_view text, pf_ProblemNodeRole& value) noexcept
{
    if (text == "master") value = pf_ProblemNodeRole::Master;
    else if (text == "mid") value = pf_ProblemNodeRole::Mid;
    else if (text == "subproblem") value = pf_ProblemNodeRole::Subproblem;
    else return false;
    return true;
}

/**
 * Read an optional paradigm.  A member that is present but unreadable is an
 * error rather than a silent absence: "no boundary above this node" and "the
 * boundary above could not be understood" must not collapse into one state.
 */
void readOptionalParadigm(
    const Object& object,
    const char* name,
    const std::string& pointer,
    std::optional<pf_DecompositionParadigm>& output,
    pf_ProblemInput_Report& report)
{
    const pf_JsonValue* value = member(object, name);
    if (!value || value->isNull()) return;
    if (!value->isString())
    {
        report.error(pointer, "schema.type", "A paradigm must be a string.");
        return;
    }
    pf_DecompositionParadigm paradigm = pf_DecompositionParadigm::PriceDirected;
    if (!paradigmFromString(value->asString(), paradigm))
    {
        report.error(pointer, "schema.enum", "A paradigm must be price_directed or resource_directed.");
        return;
    }
    output = paradigm;
}

pf_JsonValue solverToJson(const pf_SolverSpec& solver)
{
    Object object;
    object.emplace("kind", pf_ProblemInput::toString(solver.kind));
    object.emplace("engine", pf_ProblemInput::toString(solver.engine));
    object.emplace("options", solver.options);
    return pf_JsonValue(std::move(object));
}

void parseSolver(
    const pf_JsonValue& value,
    const std::string& pointer,
    pf_SolverSpec& output,
    pf_ProblemInput_Report& report)
{
    if (!value.isObject())
    {
        report.error(pointer, "schema.type", "A solver entry must be an object.");
        return;
    }
    const Object& object = value.asObject();
    if (const pf_JsonValue* kind = member(object, "kind"))
    {
        if (!kind->isString() ||
            !pf_ProblemInput::solverKindFromString(kind->asString(), output.kind))
        {
            report.error(pointer + "/kind", "schema.enum", "Solver kind must be cpu or gpu.");
        }
    }
    if (const pf_JsonValue* engine = member(object, "engine"))
    {
        if (!engine->isString() ||
            !pf_ProblemInput::solverEngineFromString(engine->asString(), output.engine))
        {
            report.error(pointer + "/engine", "schema.enum", "The solver engine is not a known engine.");
        }
    }
    if (const pf_JsonValue* options = member(object, "options"))
    {
        if (!options->isObject())
        {
            report.error(pointer + "/options", "schema.type", "Solver options must be an object.");
        }
        else
        {
            output.options = *options;
        }
    }
}

} // namespace

const pf_RuntimeNodeSummary* pf_RuntimeTopologySummary::findNode(
    const std::string& nodeId) const noexcept
{
    const auto iterator = nodes.find(nodeId);
    return iterator == nodes.end() ? nullptr : &iterator->second;
}

bool pf_RuntimeTopologySummary::isRunning(const std::string& nodeId) const noexcept
{
    const pf_RuntimeNodeSummary* node = findNode(nodeId);
    if (!node) return false;
    return node->runState == pf_NodeRunState::Solving ||
           node->runState == pf_NodeRunState::Paused;
}

const char* pf_RuntimeTopology::toString(pf_NodeRunState value) noexcept
{
    switch (value)
    {
    case pf_NodeRunState::Idle: return "idle";
    case pf_NodeRunState::Setup: return "setup";
    case pf_NodeRunState::Solving: return "solving";
    case pf_NodeRunState::Paused: return "paused";
    case pf_NodeRunState::Stopped: return "stopped";
    case pf_NodeRunState::Failed: return "failed";
    case pf_NodeRunState::Unknown: return "unknown";
    }
    return "unknown";
}

bool pf_RuntimeTopology::runStateFromString(
    std::string_view text,
    pf_NodeRunState& value) noexcept
{
    if (text == "idle") value = pf_NodeRunState::Idle;
    else if (text == "setup") value = pf_NodeRunState::Setup;
    else if (text == "solving") value = pf_NodeRunState::Solving;
    else if (text == "paused") value = pf_NodeRunState::Paused;
    else if (text == "stopped") value = pf_NodeRunState::Stopped;
    else if (text == "failed") value = pf_NodeRunState::Failed;
    else if (text == "unknown") value = pf_NodeRunState::Unknown;
    else return false;
    return true;
}

pf_JsonValue pf_RuntimeTopology::toJson(const pf_RuntimeTopologySummary& summary)
{
    Object nodes;
    for (const auto& item : summary.nodes)
    {
        const pf_RuntimeNodeSummary& node = item.second;
        Object engines;
        for (const auto& engineItem : node.enginesByRole)
        {
            engines.emplace(
                pf_ProblemInput::toString(engineItem.first),
                solverToJson(engineItem.second));
        }
        Array serviceIds;
        for (const std::uint64_t serviceId : node.placementServiceIds)
        {
            serviceIds.emplace_back(serviceId);
        }

        Object nodeObject;
        nodeObject.emplace("role", pf_ProblemInput::toString(node.role));
        // Absent means "no boundary in that direction"; an explicit null would
        // be a second way to say the same thing, so the key is simply omitted.
        if (node.upParadigm)
        {
            nodeObject.emplace("upParadigm", pf_ProblemInput::toString(*node.upParadigm));
        }
        if (node.downParadigm)
        {
            nodeObject.emplace("downParadigm", pf_ProblemInput::toString(*node.downParadigm));
        }
        nodeObject.emplace("enginesByRole", pf_JsonValue(std::move(engines)));
        nodeObject.emplace("placementServiceIds", pf_JsonValue(std::move(serviceIds)));
        // Emitted only when known, so a summary that does not carry the field
        // round-trips byte for byte.
        if (node.modelRefsKnown)
        {
            Array modelRefs;
            for (const std::string& modelRef : node.modelRefs)
            {
                modelRefs.emplace_back(modelRef);
            }
            nodeObject.emplace("modelRefs", pf_JsonValue(std::move(modelRefs)));
        }
        nodeObject.emplace("runState", toString(node.runState));
        nodes.emplace(item.first, pf_JsonValue(std::move(nodeObject)));
    }

    Object root;
    root.emplace("schemaVersion", PF_RUNTIME_TOPOLOGY_SCHEMA_VERSION);
    root.emplace("problemId", summary.problemId);
    root.emplace("revision", summary.revision);
    root.emplace("contentHash", summary.contentHash);
    if (!summary.correlationId.empty())
    {
        root.emplace("correlationId", summary.correlationId);
    }
    if (summary.overallProblemServiceId != 0U)
    {
        root.emplace("overallProblemServiceId", summary.overallProblemServiceId);
    }
    // Emitted only when known.
    if (!summary.resultsWaitSource.empty())
    {
        root.emplace("resultsWaitSeconds", summary.resultsWaitSeconds);
        root.emplace("resultsWaitSource", summary.resultsWaitSource);
    }
    root.emplace("nodes", pf_JsonValue(std::move(nodes)));

    // Emitted only when embedded, so every summary written before this field
    // existed still serializes to exactly the bytes it did before.
    if (summary.problem.isObject() && !summary.problem.asObject().empty())
    {
        root.emplace("problem", summary.problem);
    }
    return pf_JsonValue(std::move(root));
}

pf_Status pf_RuntimeTopology::parseValue(
    const pf_JsonValue& document,
    pf_RuntimeTopologySummary& output,
    pf_ProblemInput_Report& report,
    const pf_ProblemInput_Options& options)
{
    (void)options;
    report.clear();
    output = pf_RuntimeTopologySummary();

    if (!document.isObject())
    {
        report.error("", "schema.type", "A runtime-topology summary must be an object.");
        return statusFor(report);
    }
    const Object& root = document.asObject();

    const pf_JsonValue* schemaVersion = member(root, "schemaVersion");
    if (!schemaVersion || !schemaVersion->isString() ||
        schemaVersion->asString() != PF_RUNTIME_TOPOLOGY_SCHEMA_VERSION)
    {
        report.error(
            "/schemaVersion",
            "schema.unsupported_version",
            "A runtime-topology summary requires schemaVersion pf.runtime_topology.v1.");
        return statusFor(report);
    }

    const pf_JsonValue* problemId = member(root, "problemId");
    if (!problemId || !problemId->isString() || problemId->asString().empty())
    {
        report.error("/problemId", "schema.required", "problemId is required.");
    }
    else
    {
        output.problemId = problemId->asString();
    }
    if (const pf_JsonValue* revision = member(root, "revision"))
    {
        if (!revision->tryGetUInt64(output.revision))
        {
            report.error("/revision", "schema.type", "revision must be a nonnegative integer.");
        }
    }
    else
    {
        report.error("/revision", "schema.required", "revision is required; an absent revision is unknown, not zero.");
    }
    if (const pf_JsonValue* contentHash = member(root, "contentHash"))
    {
        if (!contentHash->isString())
        {
            report.error("/contentHash", "schema.type", "contentHash must be a string.");
        }
        else
        {
            output.contentHash = contentHash->asString();
        }
    }

    if (const pf_JsonValue* correlationId = member(root, "correlationId"))
    {
        if (!correlationId->isString())
        {
            report.error("/correlationId", "schema.type", "correlationId must be a string.");
        }
        else
        {
            output.correlationId = correlationId->asString();
        }
    }

    if (const pf_JsonValue* ovrService = member(root, "overallProblemServiceId"))
    {
        std::uint64_t parsed = 0U;
        if (!ovrService->tryGetUInt64(parsed))
        {
            report.error("/overallProblemServiceId", "schema.type",
                         "overallProblemServiceId must be an unsigned integer.");
        }
        else
        {
            output.overallProblemServiceId = parsed;
        }
    }

    // The window the submission stamped, both fields or none.
    const pf_JsonValue* waitSeconds = member(root, "resultsWaitSeconds");
    const pf_JsonValue* waitSource = member(root, "resultsWaitSource");
    if (waitSeconds != nullptr || waitSource != nullptr)
    {
        std::uint64_t parsed = 0U;
        if (waitSeconds == nullptr || !waitSeconds->tryGetUInt64(parsed))
        {
            report.error("/resultsWaitSeconds", "schema.type",
                         "resultsWaitSeconds must be a nonnegative integer, given with resultsWaitSource.");
        }
        else if (waitSource == nullptr || !waitSource->isString()
                 || (waitSource->asString() != "argument" && waitSource->asString() != "document"))
        {
            report.error("/resultsWaitSource", "schema.enum",
                         "resultsWaitSource must be argument or document, given with resultsWaitSeconds.");
        }
        else
        {
            output.resultsWaitSeconds = parsed;
            output.resultsWaitSource = waitSource->asString();
        }
    }

    // The embedded canonical problem document. Optional, because
    // every summary written before the field existed lacks it; present-but-not-
    // an-object is an error rather than a silent drop, since a caller that
    // asked to validate against it must not be told "no definition embedded"
    // when the truth is "the embedded definition is malformed".
    if (const pf_JsonValue* embedded = member(root, "problem"))
    {
        if (!embedded->isObject())
        {
            report.error("/problem", "schema.type", "The embedded problem document must be an object.");
        }
        else
        {
            output.problem = *embedded;
        }
    }

    const pf_JsonValue* nodes = member(root, "nodes");
    if (!nodes || !nodes->isObject())
    {
        report.error("/nodes", "schema.required", "A nodes object is required.");
        return statusFor(report);
    }

    for (const auto& item : nodes->asObject())
    {
        const std::string pointer = "/nodes/" + pf_Json::escapePointerToken(item.first);
        if (!item.second.isObject())
        {
            report.error(pointer, "schema.type", "A node summary must be an object.");
            continue;
        }
        const Object& nodeObject = item.second.asObject();

        pf_RuntimeNodeSummary node;
        node.nodeId = item.first;

        const pf_JsonValue* role = member(nodeObject, "role");
        if (!role || !role->isString() || !nodeRoleFromString(role->asString(), node.role))
        {
            report.error(pointer + "/role", "schema.enum", "Node role must be master, mid, or subproblem.");
        }
        readOptionalParadigm(nodeObject, "upParadigm", pointer + "/upParadigm", node.upParadigm, report);
        readOptionalParadigm(nodeObject, "downParadigm", pointer + "/downParadigm", node.downParadigm, report);

        if (const pf_JsonValue* engines = member(nodeObject, "enginesByRole"))
        {
            if (!engines->isObject())
            {
                report.error(pointer + "/enginesByRole", "schema.type", "enginesByRole must be an object.");
            }
            else
            {
                for (const auto& engineItem : engines->asObject())
                {
                    const std::string enginePointer =
                        pointer + "/enginesByRole/" + pf_Json::escapePointerToken(engineItem.first);
                    pf_ServiceRole serviceRole = pf_ServiceRole::PriceMaster;
                    if (!pf_ProblemInput::serviceRoleFromString(engineItem.first, serviceRole))
                    {
                        report.error(enginePointer, "schema.enum", "The service role is not a known role.");
                        continue;
                    }
                    pf_SolverSpec solver;
                    solver.engine = pf_ProblemInput::defaultSolverEngineFor(serviceRole);
                    parseSolver(engineItem.second, enginePointer, solver, report);
                    node.enginesByRole.emplace(serviceRole, std::move(solver));
                }
            }
        }

        if (const pf_JsonValue* serviceIds = member(nodeObject, "placementServiceIds"))
        {
            if (!serviceIds->isArray())
            {
                report.error(pointer + "/placementServiceIds", "schema.type", "placementServiceIds must be an array.");
            }
            else
            {
                const Array& array = serviceIds->asArray();
                for (std::size_t index = 0U; index < array.size(); ++index)
                {
                    std::uint64_t serviceId = 0U;
                    if (!array[index].tryGetUInt64(serviceId))
                    {
                        report.error(
                            pointer + "/placementServiceIds/" + std::to_string(index),
                            "schema.type",
                            "A service ID must be a nonnegative integer.");
                        continue;
                    }
                    node.placementServiceIds.push_back(serviceId);
                }
            }
        }

        // The bindings' model ids, when the snapshot carries them.
        if (const pf_JsonValue* modelRefs = member(nodeObject, "modelRefs"))
        {
            if (!modelRefs->isArray())
            {
                report.error(pointer + "/modelRefs", "schema.type", "modelRefs must be an array.");
            }
            else
            {
                const Array& array = modelRefs->asArray();
                for (std::size_t index = 0U; index < array.size(); ++index)
                {
                    if (!array[index].isString())
                    {
                        report.error(
                            pointer + "/modelRefs/" + std::to_string(index),
                            "schema.type",
                            "A model reference must be a string.");
                        continue;
                    }
                    node.modelRefs.push_back(array[index].asString());
                }
                node.modelRefsKnown = true;
            }
        }

        const pf_JsonValue* runState = member(nodeObject, "runState");
        if (runState)
        {
            if (!runState->isString() || !runStateFromString(runState->asString(), node.runState))
            {
                report.error(
                    pointer + "/runState",
                    "schema.enum",
                    "runState must be idle, setup, solving, paused, stopped, failed, or unknown.");
            }
        }

        output.nodes.emplace(item.first, std::move(node));
    }

    return statusFor(report);
}

pf_Status pf_RuntimeTopology::parseText(
    std::string_view jsonText,
    pf_RuntimeTopologySummary& output,
    pf_ProblemInput_Report& report,
    const pf_ProblemInput_Options& options)
{
    report.clear();
    pf_JsonValue value;
    const pf_Status status = pf_Json::parse(jsonText, value, options.json);
    if (!status)
    {
        report.error(
            "",
            "json.parse_failed",
            status.error() ? status.error()->message : "The input is not valid JSON.");
        return status;
    }
    return parseValue(value, output, report, options);
}

pf_Status pf_RuntimeTopology::readFile(
    const std::string& fileName,
    pf_RuntimeTopologySummary& output,
    pf_ProblemInput_Report& report,
    const pf_ProblemInput_Options& options)
{
    report.clear();
    pf_JsonValue document;
    const pf_Status status = pf_Json::readFile(fileName, document, options.json);
    if (!status)
    {
        report.error(
            "",
            "json.file_read_failed",
            status.error() ? status.error()->message : "The JSON file could not be read.");
        return status;
    }
    return parseValue(document, output, report, options);
}

std::string pf_RuntimeTopology::writeText(
    const pf_RuntimeTopologySummary& summary,
    int indent)
{
    return toJson(summary).dump(indent);
}

pf_Status pf_RuntimeTopology::writeFile(
    const std::string& fileName,
    const pf_RuntimeTopologySummary& summary,
    bool overwrite,
    bool atomicWrite,
    int indent)
{
    const pf_RevisionArtifactLock lock(fileName);
    const pf_Status locked = revisionLockStatus(lock, fileName);
    if (!locked) return locked;
    return pf_Json::writeFile(fileName, toJson(summary), overwrite, atomicWrite, indent);
}

bool pf_RuntimeTopology::standsAgainst(
    const pf_RuntimeTopologySummary& onDisk,
    const pf_RuntimeTopologySummary& toWrite)
{
    return !onDisk.correlationId.empty()
        && onDisk.correlationId == toWrite.correlationId
        && onDisk.problemId == toWrite.problemId
        && onDisk.revision > toWrite.revision;
}

pf_Status pf_RuntimeTopology::writeFileUnlessNewer(
    const std::string& fileName,
    const pf_RuntimeTopologySummary& summary,
    std::uint64_t& standingRevision)
{
    standingRevision = 0U;
    const pf_RevisionArtifactLock lock(fileName);
    const pf_Status locked = revisionLockStatus(lock, fileName);
    if (!locked) return locked;
    pf_RuntimeTopologySummary onDisk;
    pf_ProblemInput_Report report;
    const pf_Status readStatus = readFile(fileName, onDisk, report);
    if (!readStatus)
    {
        // an existing file that cannot be read as a snapshot is kept and its read error returned; an absent one is made
        struct stat existing;
        if (::lstat(fileName.c_str(), &existing) == 0 || errno != ENOENT) return readStatus;
    }
    else if (standsAgainst(onDisk, summary))
    {
        standingRevision = onDisk.revision;
        return pf_Status();
    }
    // written directly while the lock is held: writeFile() would take it a second time
    return pf_Json::writeFile(fileName, toJson(summary));
}

pf_RevisionArtifactsResult pf_RuntimeTopology::writeRevisionFiles(
    const std::string& snapshotFile,
    const std::string& definitionFile,
    const pf_RuntimeTopologySummary& summary)
{
    pf_RevisionArtifactsResult result;
    const pf_RevisionArtifactLock lock(snapshotFile);
    result.topologyStatus = revisionLockStatus(lock, snapshotFile);
    if (!result.topologyStatus)
    {
        result.definitionStatus = result.topologyStatus;
        return result;
    }
    // the standing snapshot where a later revision of the same campaign stands, else this one: its definition is
    // what is written beside it
    pf_RuntimeTopologySummary onDisk;
    pf_ProblemInput_Report report;
    const pf_RuntimeTopologySummary* selected = &summary;
    if (readFile(snapshotFile, onDisk, report) && standsAgainst(onDisk, summary))
    {
        selected = &onDisk;
        result.standingRevision = onDisk.revision;
    }
    result.revisionWritten = selected->revision;
    if (!selected->problem.isObject() || selected->problem.asObject().empty())
    {
        report.clear();
        report.error("/problem", "schema.required", "The revision artifact has no embedded definition to write.");
        result.topologyStatus = statusFor(report);
        result.definitionStatus = result.topologyStatus;
        return result;
    }
    if (result.standingRevision == 0U) result.topologyStatus = pf_Json::writeFile(snapshotFile, toJson(summary));
    if (!result.topologyStatus)
    {
        result.definitionStatus = result.topologyStatus;
        return result;
    }
    result.definitionStatus = pf_Json::writeFile(definitionFile, selected->problem);
    return result;
}

pf_RuntimeTopologySummary pf_RuntimeTopology::fromDefinition(
    const pf_ProblemDefinition& problem)
{
    pf_RuntimeTopologySummary summary;
    summary.problemId = problem.problemId;
    summary.revision = problem.revision;
    summary.contentHash = problem.contentHash;

    for (const auto& nodeItem : problem.nodes)
    {
        const pf_ProblemNodeSpec& specification = nodeItem.second;
        pf_RuntimeNodeSummary node;
        node.nodeId = specification.id;
        node.role = specification.role;
        node.runState = pf_NodeRunState::Unknown;

        if (const pf_ProblemBoundarySpec* incoming = problem.parentBoundary(specification.id))
        {
            node.upParadigm = incoming->paradigm;
        }
        // D12 makes the downward direction single-valued, so the first child
        // boundary settles it for the whole node.
        const std::vector<const pf_ProblemBoundarySpec*> outgoing =
            problem.childBoundaries(specification.id);
        if (!outgoing.empty())
        {
            node.downParadigm = outgoing.front()->paradigm;
        }

        for (const auto& serviceItem : specification.services)
        {
            // The template every binding of this node names.
            if (!serviceItem.second.modelRef.empty())
            {
                node.modelRefs.push_back(serviceItem.second.modelRef);
            }
            node.enginesByRole.emplace(serviceItem.first, serviceItem.second.solver);
            // Query placements resolve at submit against the live register, so
            // only explicit IDs are knowable from the definition alone.
            if (serviceItem.second.placement.mode == pf_PlacementSpec::Mode::Explicit)
            {
                for (const std::uint64_t serviceId :
                     serviceItem.second.placement.explicitServiceIds)
                {
                    node.placementServiceIds.push_back(serviceId);
                }
            }
        }
        std::sort(node.placementServiceIds.begin(), node.placementServiceIds.end());
        node.placementServiceIds.erase(
            std::unique(node.placementServiceIds.begin(), node.placementServiceIds.end()),
            node.placementServiceIds.end());
        std::sort(node.modelRefs.begin(), node.modelRefs.end());
        node.modelRefs.erase(std::unique(node.modelRefs.begin(), node.modelRefs.end()), node.modelRefs.end());
        node.modelRefsKnown = true;

        summary.nodes.emplace(specification.id, std::move(node));
    }
    return summary;
}

pf_Status pf_RuntimeTopology::resolvePatch(
    const pf_ProblemCommand& command,
    const pf_ProblemDefinition& problem,
    const pf_RuntimeTopologySummary& snapshot,
    std::vector<pf_PatchAddress>& output,
    pf_ProblemInput_Report& report,
    std::vector<pf_PatchSkip>* skipped)
{
    output.clear();
    if (skipped != nullptr) skipped->clear();

    // THE TARGETS: the three lists' union, in the order named, one entry per
    // placed service id. A target named ONLY through a
    // template (modelRefs) remembers the template; one also named by nodeIds
    // or serviceIds is strict. A target remembers EVERY
    // template that named it, whether or not an id named it too, so that the
    // order of the names in modelRefs decides nothing.
    struct Named
    {
        std::string nodeId;
        std::uint64_t serviceId = 0U;
        std::vector<std::string> modelRefs;   // every template that named it
        bool byId = false;                    // named by nodeIds or serviceIds: strict
    };
    std::vector<Named> named;
    std::set<std::uint64_t> seen;
    const auto add = [&](const std::string& nodeId, std::uint64_t serviceId, const std::string& modelRef = std::string())
    {
        if (seen.insert(serviceId).second)
        {
            Named target;
            target.nodeId = nodeId;
            target.serviceId = serviceId;
            named.push_back(target);
        }
        for (Named& target : named)
        {
            if (target.serviceId != serviceId) continue;
            if (modelRef.empty())
            {
                target.byId = true;
            }
            else if (std::find(target.modelRefs.begin(), target.modelRefs.end(), modelRef) == target.modelRefs.end())
            {
                target.modelRefs.push_back(modelRef);
            }
        }
    };

    for (std::size_t index = 0U; index < command.targets.nodeIds.size(); ++index)
    {
        const std::string& nodeId = command.targets.nodeIds[index];
        const std::string pointer = "/command/targets/nodeIds/" + std::to_string(index);
        const pf_RuntimeNodeSummary* node = snapshot.findNode(nodeId);
        if (node == nullptr)
        {
            report.error(pointer, "command.node_ref",
                         "The patch names node '" + nodeId + "', which the snapshot does not declare.");
            continue;
        }
        if (node->placementServiceIds.empty())
        {
            report.error(pointer, pf_ErrorCodes::CommandTargetUnknown,
                         "Node '" + nodeId + "' has no placed service in the snapshot, so there is no instance to patch.");
            continue;
        }
        for (const std::uint64_t serviceId : node->placementServiceIds) add(nodeId, serviceId);
    }

    for (std::size_t index = 0U; index < command.targets.serviceIds.size(); ++index)
    {
        const std::uint64_t serviceId = command.targets.serviceIds[index];
        std::string placedBy;
        for (const auto& nodeItem : snapshot.nodes)
        {
            const std::vector<std::uint64_t>& placed = nodeItem.second.placementServiceIds;
            if (std::find(placed.begin(), placed.end(), serviceId) != placed.end())
            {
                placedBy = nodeItem.first;
                break;
            }
        }
        if (placedBy.empty())
        {
            report.error("/command/targets/serviceIds/" + std::to_string(index),
                         pf_ErrorCodes::CommandTargetUnknown,
                         "Service id " + std::to_string(serviceId) + " is placed by no node of the snapshot.");
            continue;
        }
        add(placedBy, serviceId);
    }

    bool modelRefsKnown = false;
    for (const auto& nodeItem : snapshot.nodes)
    {
        if (nodeItem.second.modelRefsKnown) modelRefsKnown = true;
    }
    for (std::size_t index = 0U; index < command.targets.modelRefs.size(); ++index)
    {
        const std::string& modelRef = command.targets.modelRefs[index];
        const std::string pointer = "/command/targets/modelRefs/" + std::to_string(index);
        if (!modelRefsKnown)
        {
            report.error(pointer, pf_ErrorCodes::CommandTargetUnknown,
                         "The snapshot was written before patch1 and records no binding's model, so template '"
                             + modelRef + "' cannot be resolved to its instances; name them by nodeIds or "
                             "serviceIds, or resubmit for a current snapshot.");
            continue;
        }
        bool namedAny = false;
        for (const auto& nodeItem : snapshot.nodes)
        {
            const std::vector<std::string>& refs = nodeItem.second.modelRefs;
            if (std::find(refs.begin(), refs.end(), modelRef) == refs.end()) continue;
            for (const std::uint64_t serviceId : nodeItem.second.placementServiceIds)
            {
                add(nodeItem.first, serviceId, modelRef);
                namedAny = true;
            }
        }
        if (!namedAny)
        {
            report.error(pointer, pf_ErrorCodes::CommandTargetUnknown,
                         "Model '" + modelRef + "' is named by no placed binding of the snapshot.");
        }
    }
    if (!report.ok()) return statusFor(report);

    // THE READING RULE: every key the patch carries must have a reader at
    // every target, and the command goes to the target's parent master (it
    // reads the reply limit and relays the target's own keys), or to the
    // root itself for a root's own keys. At a
    // TEMPLATE target a key the instance does not read is skipped there and
    // named; the patch is refused only when no instance of the template reads
    // it (checked after the walk). A resource mid reads
    // innerIterationBound, its round cap.
    std::map<std::string, std::size_t> templateReaders;   // "<modelRef>\n<key>" -> instances that read it
    std::set<std::string> templateSkips;                  // "<modelRef>\n<key>" with at least one skip
    for (const Named& target : named)
    {
        const pf_RuntimeNodeSummary& node = *snapshot.findNode(target.nodeId);
        const pf_ProblemBoundarySpec* parent = problem.parentBoundary(target.nodeId);
        const bool priceMid = node.role == pf_ProblemNodeRole::Mid
            && node.downParadigm && *node.downParadigm == pf_DecompositionParadigm::PriceDirected;
        const bool resourceMid = node.role == pf_ProblemNodeRole::Mid
            && node.downParadigm && *node.downParadigm == pf_DecompositionParadigm::ResourceDirected;
        const std::string where = target.nodeId + "/" + std::to_string(target.serviceId);
        const auto unread = [&](const char* key)
        {
            report.error(
                std::string("/command/limits/") + key,
                pf_ErrorCodes::CommandPatchUnread,
                std::string("`") + key + "` is read by no node of role `"
                    + pf_ProblemInput::toString(node.role) + "` at `" + where + "`");
        };
        pf_LimitValues limits = command.limits;
        struct KeyRule
        {
            const char* key;
            bool* has;
            bool reads;
        };
        KeyRule rules[] = {
            {"replyTimeoutSeconds", &limits.hasReplyTimeoutSeconds, parent != nullptr},
            {"readinessSeconds", &limits.hasReadinessSeconds, node.role != pf_ProblemNodeRole::Subproblem},
            {"innerIterationBound", &limits.hasInnerIterationBound, priceMid || resourceMid},
            {"engineTimeLimitSeconds", &limits.hasEngineTimeLimitSeconds, node.role == pf_ProblemNodeRole::Subproblem},
            {"innerTimeLimitSeconds", &limits.hasInnerTimeLimitSeconds, priceMid},
        };
        bool anyKeyRead = false;
        for (KeyRule& rule : rules)
        {
            if (!*rule.has) continue;
            if (rule.reads)
            {
                anyKeyRead = true;
                for (const std::string& modelRef : target.modelRefs) templateReaders[modelRef + "\n" + rule.key]++;
                continue;
            }
            if (target.byId)
            {
                unread(rule.key);
                continue;
            }
            *rule.has = false;
            for (const std::string& modelRef : target.modelRefs) templateSkips.insert(modelRef + "\n" + rule.key);
            if (skipped != nullptr)
            {
                pf_PatchSkip skip;
                skip.nodeId = target.nodeId;
                skip.serviceId = target.serviceId;
                skip.key = rule.key;
                skip.role = node.role;
                skipped->push_back(skip);
            }
        }
        if (!anyKeyRead) continue;

        std::string readerNodeId = target.nodeId;
        std::vector<std::uint64_t> readers(1U, target.serviceId);
        if (parent != nullptr)
        {
            readerNodeId = parent->parentNodeId;
            const pf_RuntimeNodeSummary* parentNode = snapshot.findNode(readerNodeId);
            readers = parentNode != nullptr ? parentNode->placementServiceIds : std::vector<std::uint64_t>();
            if (readers.empty())
            {
                report.error("/command/targets", pf_ErrorCodes::CommandTargetUnknown,
                             "The parent '" + readerNodeId + "' of '" + where
                                 + "' has no placed service in the snapshot, so no master reads the patch.");
                continue;
            }
        }
        for (const std::uint64_t reader : readers)
        {
            pf_PatchAddress address;
            address.readerServiceId = reader;
            address.readerNodeId = readerNodeId;
            address.targetServiceId = target.serviceId;
            address.targetNodeId = target.nodeId;
            address.targetRole = node.role;
            address.limits = limits;
            output.push_back(address);
        }
    }
    for (const std::string& templateKey : templateSkips)
    {
        if (templateReaders.count(templateKey) != 0U) continue;
        const std::string modelRef = templateKey.substr(0U, templateKey.find('\n'));
        const std::string key = templateKey.substr(templateKey.find('\n') + 1U);
        report.error(
            "/command/limits/" + key,
            pf_ErrorCodes::CommandPatchUnread,
            "`" + key + "` is read by no instance of template `" + modelRef + "`");
    }
    if (!report.ok())
    {
        output.clear();
        if (skipped != nullptr) skipped->clear();
    }
    return statusFor(report);
}
