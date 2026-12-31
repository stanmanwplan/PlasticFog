//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_ProblemInput_Manager.h"

#include <algorithm>
#include <map>
#include <utility>

namespace
{

pf_Error makeManagerError(
    pf_ErrorCategory category,
    const char* code,
    std::string message,
    std::string pointer = {})
{
    pf_Error error;
    error.severity = pf_ErrorSeverity::Error;
    error.category = category;
    error.code = code ? code : pf_ErrorCodes::GeneralFailure;
    error.message = std::move(message);
    if (!pointer.empty()) error.context.details["pointer"] = std::move(pointer);
    return error;
}

pf_Status fail(
    pf_ProblemInput_Report& report,
    const std::string& pointer,
    const std::string& diagnosticCode,
    const std::string& message,
    pf_ErrorCategory category = pf_ErrorCategory::State,
    const char* errorCode = pf_ErrorCodes::CommandRejected)
{
    report.error(pointer, diagnosticCode, message);
    return pf_Status::failure(makeManagerError(category, errorCode, message, pointer));
}

std::string pointerJoin(const std::string& base, std::string_view token)
{
    return base + "/" + pf_Json::escapePointerToken(token);
}

void diffJson(
    const pf_JsonValue* previous,
    const pf_JsonValue& current,
    const std::string& pointer,
    std::vector<std::string>& changed)
{
    if (!previous)
    {
        changed.push_back(pointer.empty() ? std::string("/") : pointer);
        return;
    }
    if (*previous == current) return;

    if (previous->isObject() && current.isObject())
    {
        const auto& left = previous->asObject();
        const auto& right = current.asObject();
        auto leftIterator = left.begin();
        auto rightIterator = right.begin();
        while (leftIterator != left.end() || rightIterator != right.end())
        {
            if (rightIterator == right.end() ||
                (leftIterator != left.end() && leftIterator->first < rightIterator->first))
            {
                changed.push_back(pointerJoin(pointer, leftIterator->first));
                ++leftIterator;
            }
            else if (leftIterator == left.end() || rightIterator->first < leftIterator->first)
            {
                changed.push_back(pointerJoin(pointer, rightIterator->first));
                ++rightIterator;
            }
            else
            {
                diffJson(&leftIterator->second,
                         rightIterator->second,
                         pointerJoin(pointer, leftIterator->first),
                         changed);
                ++leftIterator;
                ++rightIterator;
            }
        }
        return;
    }

    if (previous->isArray() && current.isArray())
    {
        const auto& left = previous->asArray();
        const auto& right = current.asArray();
        const std::size_t common = std::min(left.size(), right.size());
        for (std::size_t index = 0U; index < common; ++index)
        {
            diffJson(&left[index], right[index], pointerJoin(pointer, std::to_string(index)), changed);
        }
        if (left.size() != right.size())
        {
            changed.push_back(pointer.empty() ? std::string("/") : pointer);
        }
        return;
    }

    changed.push_back(pointer.empty() ? std::string("/") : pointer);
}

bool tokenEquals(const std::vector<std::string>& tokens, std::size_t index, const char* value)
{
    return index < tokens.size() && tokens[index] == value;
}

void classifyPointer(const std::string& pointer, pf_ProblemInput_ChangeSet& changes)
{
    if (pointer == "/problem/revision") return;

    std::vector<std::string> tokens;
    if (!pf_Json::decodePointer(pointer == "/" ? std::string_view() : std::string_view(pointer), tokens))
    {
        changes.topologyChanged = true;
        return;
    }
    if (tokens.empty())
    {
        changes.topologyChanged = true;
        changes.modelLogicChanged = true;
        changes.dataChanged = true;
        changes.placementChanged = true;
        changes.executionChanged = true;
        changes.metadataChanged = true;
        return;
    }

    // A resource's own metadata (/resources/models/<id>/metadata/..., /resources/data/<id>/metadata/...) describes
    // it and is no part of what is solved: a change there is a metadata change, as it is under /execution.
    if (tokenEquals(tokens, 0U, "resources") && tokenEquals(tokens, 1U, "models"))
    {
        if (tokenEquals(tokens, 3U, "metadata"))
        {
            changes.metadataChanged = true;
            return;
        }
        changes.modelLogicChanged = true;
        if (tokens.size() > 2U) changes.affectedModelIds.insert(tokens[2U]);
        return;
    }
    if (tokenEquals(tokens, 0U, "resources") && tokenEquals(tokens, 1U, "data"))
    {
        if (tokenEquals(tokens, 3U, "metadata"))
        {
            changes.metadataChanged = true;
            return;
        }
        changes.dataChanged = true;
        if (tokens.size() > 2U) changes.affectedDataIds.insert(tokens[2U]);
        return;
    }
    // Each name is read at its position in the schema, never found anywhere in the pointer: an id may be any string
    // (a node or a boundary named metadata), and a metadata object may hold any key (one named placement).
    if (tokenEquals(tokens, 0U, "execution"))
    {
        if (tokenEquals(tokens, 1U, "metadata"))
            changes.metadataChanged = true;
        else
            changes.executionChanged = true;
        return;
    }
    if (tokenEquals(tokens, 0U, "problem"))
    {
        if (!tokenEquals(tokens, 1U, "revision")) changes.metadataChanged = true;
        return;
    }
    if (tokenEquals(tokens, 0U, "topology") && tokenEquals(tokens, 1U, "boundaries"))
    {
        if (tokens.size() > 2U) changes.affectedBoundaryIds.insert(tokens[2U]);
        if (tokenEquals(tokens, 3U, "metadata"))
            changes.metadataChanged = true;
        else
            changes.topologyChanged = true;
        return;
    }
    if (tokenEquals(tokens, 0U, "topology") && tokenEquals(tokens, 1U, "nodes"))
    {
        if (tokens.size() > 2U) changes.affectedNodeIds.insert(tokens[2U]);
        // the node's own field is token 3; a service's field is token 5 (/topology/nodes/<id>/services/<role>/<field>)
        const bool serviceField = tokenEquals(tokens, 3U, "services");
        if (tokenEquals(tokens, 3U, "metadata") || (serviceField && tokenEquals(tokens, 5U, "metadata")))
        {
            changes.metadataChanged = true;
            return;
        }
        if (serviceField && tokenEquals(tokens, 5U, "placement"))
        {
            changes.placementChanged = true;
            return;
        }
        if (serviceField && tokenEquals(tokens, 5U, "modelRef"))
        {
            changes.modelLogicChanged = true;
            return;
        }
        if (serviceField && tokenEquals(tokens, 5U, "dataRefs"))
        {
            changes.dataChanged = true;
            return;
        }
        changes.topologyChanged = true;
        return;
    }
    if (tokenEquals(tokens, 0U, "topology"))
    {
        changes.topologyChanged = true;
        return;
    }

    changes.metadataChanged = true;
}

using SourceKey = std::pair<std::string, std::string>;

struct SourcePatchIntent
{
    bool controlsAllSources = false;
    std::set<SourceKey> controlsWholeSource;
    std::set<SourceKey> controlsHash;
};

void recordJsonPatchMutation(
    std::string_view pointer,
    SourcePatchIntent& intent)
{
    std::vector<std::string> tokens;
    if (!pf_Json::decodePointer(pointer, tokens)) return;
    if (tokens.empty())
    {
        intent.controlsAllSources = true;
        return;
    }
    if (tokens[0U] != "resources") return;
    if (tokens.size() == 1U)
    {
        intent.controlsAllSources = true;
        return;
    }
    if (tokens[1U] != "models" && tokens[1U] != "data") return;
    if (tokens.size() == 2U)
    {
        intent.controlsAllSources = true;
        return;
    }

    const SourceKey key{tokens[1U], tokens[2U]};
    if (tokens.size() == 3U ||
        (tokens.size() == 4U && tokens[3U] == "source"))
    {
        // Replacing/moving a complete resource or source object makes any
        // digest it carries explicit rather than inherited canonical state.
        intent.controlsWholeSource.insert(key);
        return;
    }
    if (tokens.size() == 5U && tokens[3U] == "source" && tokens[4U] == "sha256")
    {
        intent.controlsHash.insert(key);
    }
}

SourcePatchIntent inspectSourcePatchIntent(const pf_ProblemUpdate& update)
{
    SourcePatchIntent intent;
    if (update.mode == pf_ProblemUpdateMode::JsonPatch && update.payload.isArray())
    {
        for (const pf_JsonValue& operationValue : update.payload.asArray())
        {
            if (!operationValue.isObject()) continue;
            const pf_JsonValue* opValue = operationValue.find("op");
            const pf_JsonValue* pathValue = operationValue.find("path");
            if (!opValue || !opValue->isString() ||
                !pathValue || !pathValue->isString() ||
                opValue->asString() == "test")
            {
                continue;
            }
            recordJsonPatchMutation(pathValue->asString(), intent);
            if (opValue->asString() == "move")
            {
                const pf_JsonValue* fromValue = operationValue.find("from");
                if (fromValue && fromValue->isString())
                {
                    recordJsonPatchMutation(fromValue->asString(), intent);
                }
            }
        }
        return intent;
    }

    if (update.mode != pf_ProblemUpdateMode::MergePatch || !update.payload.isObject())
    {
        return intent;
    }

    const pf_JsonValue* resources = update.payload.find("resources");
    if (!resources) return intent;
    if (!resources->isObject())
    {
        intent.controlsAllSources = true;
        return intent;
    }
    for (const char* collectionName : {"models", "data"})
    {
        const pf_JsonValue* collection = resources->find(collectionName);
        if (!collection) continue;
        if (!collection->isObject())
        {
            intent.controlsAllSources = true;
            continue;
        }
        for (const auto& item : collection->asObject())
        {
            if (!item.second.isObject())
            {
                intent.controlsWholeSource.insert({collectionName, item.first});
                continue;
            }
            const pf_JsonValue* source = item.second.find("source");
            if (!source) continue;
            if (!source->isObject())
            {
                intent.controlsWholeSource.insert({collectionName, item.first});
                continue;
            }
            if (source->find("sha256"))
            {
                intent.controlsHash.insert({collectionName, item.first});
            }
        }
    }
    return intent;
}

bool sourceLocatorEqual(
    const pf_JsonValue& left,
    const pf_JsonValue& right)
{
    if (!left.isObject() || !right.isObject()) return false;
    const pf_JsonValue* leftInline = left.find("inline");
    const pf_JsonValue* rightInline = right.find("inline");
    const pf_JsonValue* leftFile = left.find("file");
    const pf_JsonValue* rightFile = right.find("file");
    if ((leftInline != nullptr) != (rightInline != nullptr)) return false;
    if ((leftFile != nullptr) != (rightFile != nullptr)) return false;
    if (leftInline && *leftInline != *rightInline) return false;
    if (leftFile && *leftFile != *rightFile) return false;
    return true;
}

void discardInheritedSourceHashIfLocatorChanged(
    const pf_JsonValue& previousSource,
    pf_JsonValue& candidateSource)
{
    if (sourceLocatorEqual(previousSource, candidateSource) ||
        !previousSource.isObject() || !candidateSource.isObject())
    {
        return;
    }

    const pf_JsonValue* previousHash = previousSource.find("sha256");
    const pf_JsonValue* candidateHash = candidateSource.find("sha256");
    if (previousHash && candidateHash && *previousHash == *candidateHash)
    {
        candidateSource.asObject().erase("sha256");
    }
}

void discardInheritedSourceHashes(
    const pf_JsonValue& previous,
    pf_JsonValue& candidate,
    const pf_ProblemUpdate& update)
{
    const SourcePatchIntent intent = inspectSourcePatchIntent(update);
    if (intent.controlsAllSources) return;

    const pf_JsonValue* previousResources = previous.find("resources");
    pf_JsonValue* candidateResources = candidate.find("resources");
    if (!previousResources || !candidateResources ||
        !previousResources->isObject() || !candidateResources->isObject())
    {
        return;
    }

    for (const char* collectionName : {"models", "data"})
    {
        const pf_JsonValue* previousCollection = previousResources->find(collectionName);
        pf_JsonValue* candidateCollection = candidateResources->find(collectionName);
        if (!previousCollection || !candidateCollection ||
            !previousCollection->isObject() || !candidateCollection->isObject())
        {
            continue;
        }

        for (auto& candidateItem : candidateCollection->asObject())
        {
            const SourceKey key{collectionName, candidateItem.first};
            if (intent.controlsWholeSource.find(key) != intent.controlsWholeSource.end() ||
                intent.controlsHash.find(key) != intent.controlsHash.end())
            {
                continue;
            }
            const pf_JsonValue* previousItem = previousCollection->find(candidateItem.first);
            if (!previousItem || !previousItem->isObject() || !candidateItem.second.isObject())
            {
                continue;
            }
            const pf_JsonValue* previousSource = previousItem->find("source");
            pf_JsonValue* candidateSource = candidateItem.second.find("source");
            if (previousSource && candidateSource)
            {
                discardInheritedSourceHashIfLocatorChanged(
                    *previousSource,
                    *candidateSource);
            }
        }
    }
}

/**
 * Does the subtree rooted at nodeId (the node itself included) contain a node
 * the runtime reports as Solving or Paused?
 *
 * The node itself counts: an update that disturbs a running node is no less
 * disruptive for that node being the one named.  The walk uses an explicit
 * stack and a visited set, so a definition that somehow presented a cycle
 * terminates instead of hanging the validator.
 */
bool subtreeHasRunning(
    const pf_ProblemDefinition& problem,
    const std::string& nodeId,
    const pf_RuntimeTopologySummary& summary)
{
    std::set<std::string> visited;
    std::vector<std::string> stack;
    stack.push_back(nodeId);
    while (!stack.empty())
    {
        const std::string current = std::move(stack.back());
        stack.pop_back();
        if (!visited.insert(current).second) continue;
        if (summary.isRunning(current)) return true;
        for (const pf_ProblemBoundarySpec* boundary : problem.childBoundaries(current))
        {
            stack.push_back(boundary->childNodeId);
        }
    }
    return false;
}

/** The child node of a boundary, taken from whichever document still has it. */
bool boundaryChildNode(
    const pf_ProblemDefinition& base,
    const pf_ProblemDefinition& candidate,
    const std::string& boundaryId,
    std::string& childNodeId)
{
    if (const pf_ProblemBoundarySpec* boundary = base.findBoundary(boundaryId))
    {
        childNodeId = boundary->childNodeId;
        return true;
    }
    if (const pf_ProblemBoundarySpec* boundary = candidate.findBoundary(boundaryId))
    {
        childNodeId = boundary->childNodeId;
        return true;
    }
    return false;
}

bool getProblemIdentity(
    const pf_JsonValue& candidate,
    std::string& problemId,
    std::uint64_t& revision)
{
    if (!candidate.isObject()) return false;
    const pf_JsonValue* schema = candidate.find("schemaVersion");
    if (!schema || !schema->isString() ||
        schema->asString() != PF_PROBLEM_DEFINITION_SCHEMA_VERSION)
    {
        return false;
    }
    const pf_JsonValue* problem = candidate.find("problem");
    if (!problem || !problem->isObject()) return false;
    const pf_JsonValue* id = problem->find("id");
    const pf_JsonValue* revisionValue = problem->find("revision");
    if (!id || !id->isString())
    {
        return false;
    }
    // Revision is optional in the full-definition schema.  Replacement
    // updates may omit it because the manager owns the committed revision.
    revision = 0U;
    if (revisionValue && !revisionValue->tryGetUInt64(revision))
    {
        return false;
    }
    problemId = id->asString();
    return true;
}

} // namespace


pf_ProblemInput_Manager::pf_ProblemInput_Manager(std::size_t maxRememberedUpdateIds)
    : m_MaxRememberedUpdateIds(std::max<std::size_t>(1U, maxRememberedUpdateIds))
{
}

bool pf_ProblemInput_ChangeSet::empty() const noexcept
{
    return !topologyChanged && !modelLogicChanged && !dataChanged &&
           !placementChanged && !executionChanged && !metadataChanged;
}

bool pf_ProblemInput_ChangeSet::affectsSolve() const noexcept
{
    return topologyChanged || modelLogicChanged || dataChanged ||
           placementChanged || executionChanged;
}

pf_Status pf_ProblemInput_Manager::submitText(
    std::string_view jsonText,
    pf_ProblemInput_Commit& commit,
    pf_ProblemInput_Report& report,
    const pf_ProblemInput_Options& options)
{
    pf_ProblemInput_Document document;
    const pf_Status status = pf_ProblemInput::parseDocumentText(jsonText, document, report, options);
    if (!status) return status;
    return dispatchParsedDocument(document, commit, report, options);
}

pf_Status pf_ProblemInput_Manager::submitValue(
    const pf_JsonValue& value,
    pf_ProblemInput_Commit& commit,
    pf_ProblemInput_Report& report,
    const pf_ProblemInput_Options& options)
{
    pf_ProblemInput_Document document;
    const pf_Status status = pf_ProblemInput::parseDocumentValue(value, document, report, options);
    if (!status) return status;
    return dispatchParsedDocument(document, commit, report, options);
}

pf_Status pf_ProblemInput_Manager::submitFile(
    const std::string& fileName,
    pf_ProblemInput_Commit& commit,
    pf_ProblemInput_Report& report,
    pf_ProblemInput_Options options)
{
    pf_ProblemInput_Document document;
    const pf_Status status = pf_ProblemInput::readDocumentFile(fileName, document, report, options);
    if (!status) return status;
    return dispatchParsedDocument(document, commit, report, options);
}

pf_Status pf_ProblemInput_Manager::submitProblem(
    const pf_ProblemDefinition& problem,
    pf_ProblemInput_Commit& commit,
    pf_ProblemInput_Report& report,
    const pf_ProblemInput_Options& options)
{
    pf_ProblemInput_Options parseOptions = options;
    if (parseOptions.sourceRoot.empty()) parseOptions.sourceRoot = problem.sourceRoot;
    pf_ProblemDefinition normalized;
    const pf_Status status = pf_ProblemInput::parseProblemValue(
        pf_ProblemInput::toJson(problem),
        normalized,
        report,
        parseOptions);
    if (!status) return status;
    return commitDefinition(
        std::move(normalized),
        commit,
        report,
        pf_InterruptDirective::Auto,
        true);
}

pf_Status pf_ProblemInput_Manager::dispatchParsedDocument(
    const pf_ProblemInput_Document& document,
    pf_ProblemInput_Commit& commit,
    pf_ProblemInput_Report& report,
    const pf_ProblemInput_Options& options)
{
    if (document.kind == pf_ProblemInput_DocumentKind::ProblemDefinition)
    {
        return commitDefinition(
            document.problem,
            commit,
            report,
            pf_InterruptDirective::Auto,
            true);
    }
    if (document.kind == pf_ProblemInput_DocumentKind::ProblemCommand)
    {
        // The manager owns the DEFINITION. A control command changes no
        // definition state and is executed against running services, so it is
        // refused here rather than silently ignored -- a caller that submitted
        // one to this API has the wrong endpoint, not a no-op.
        return fail(
            report,
            "/command",
            "manager.command_not_submittable",
            "A pf.problem_command.v1 document is a control command, not a definition change; "
            "submit it to the command path instead.");
    }
    return applyUpdate(document.update, commit, report, options);
}

pf_Status pf_ProblemInput_Manager::commitDefinition(
    pf_ProblemDefinition problem,
    pf_ProblemInput_Commit& commit,
    pf_ProblemInput_Report& report,
    pf_InterruptDirective directive,
    bool fullReplacement)
{
    bool shouldDispatchNotifications = false;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        const std::shared_ptr<const pf_ProblemDefinition> previous = m_Active;
        const std::uint64_t previousRevision = previous ? previous->revision : 0U;

        if (previous && previous->problemId == problem.problemId)
        {
            const std::uint64_t expected = previous->revision + 1U;
            if (problem.revision != 0U && problem.revision != expected)
            {
                return fail(
                    report,
                    "/problem/revision",
                    "manager.revision_conflict",
                    "A replacement for the active problem must omit revision (zero) or provide exactly the next revision.");
            }
            problem.revision = expected;
        }
        else if (problem.revision == 0U)
        {
            problem.revision = 1U;
        }

        problem.canonicalDocument = pf_ProblemInput::toJson(problem);
        problem.contentHash = pf_Json::contentHash(problem.canonicalDocument);
        auto next = std::make_shared<pf_ProblemDefinition>(std::move(problem));

        commit = pf_ProblemInput_Commit();
        commit.snapshot = next;
        commit.previousRevision = previousRevision;
        commit.newRevision = next->revision;
        commit.previousContentHash = previous ? previous->contentHash : std::string();
        commit.newContentHash = next->contentHash;
        commit.fullReplacement = fullReplacement;
        commit.interruptDirective = directive;
        commit.changes = describeChanges(
            previous ? &previous->canonicalDocument : nullptr,
            next->canonicalDocument);
        commit.requiresSolveInterrupt = directive == pf_InterruptDirective::Always ||
            (directive == pf_InterruptDirective::Auto && previous && commit.changes.affectsSolve());

        m_Active = next;
        // The replay window is the PROBLEM's: a definition of another problem starts a new one, and a replacement
        // of the same problem keeps the ids its updates have already consumed.
        if (!(previous && previous->problemId == next->problemId))
        {
            m_AppliedUpdateIds.clear();
            m_AppliedUpdateOrder.clear();
        }
        shouldDispatchNotifications = queueNotificationLocked(commit);
    }
    m_Condition.notify_all();
    if (shouldDispatchNotifications) dispatchNotifications();
    return pf_Status::success();
}

pf_Status pf_ProblemInput_Manager::evaluateUpdate(
    const pf_ProblemUpdate& suppliedUpdate,
    pf_ProblemInput_Report& report,
    const pf_ProblemInput_Options& options,
    std::shared_ptr<const pf_ProblemDefinition>& base,
    pf_ProblemUpdate& update,
    pf_ProblemDefinition& parsedCandidate,
    pf_ProblemInput_ChangeSet& changes) const
{
    report.clear();
    base.reset();
    update = pf_ProblemUpdate();
    parsedCandidate = pf_ProblemDefinition();
    changes = pf_ProblemInput_ChangeSet();

    const std::string suppliedSourceRoot = !suppliedUpdate.sourceRoot.empty()
        ? suppliedUpdate.sourceRoot
        : options.sourceRoot;
    pf_ProblemInput_Options updateOptions = options;
    if (updateOptions.sourceRoot.empty()) updateOptions.sourceRoot = suppliedSourceRoot;
    pf_Status status = pf_ProblemInput::parseUpdateValue(
        pf_ProblemInput::toJson(suppliedUpdate),
        update,
        report,
        updateOptions);
    if (!status) return status;
    update.sourceRoot = suppliedSourceRoot;

    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        base = m_Active;
        if (!base)
        {
            return fail(
                report,
                "/update/problemId",
                "manager.no_active_problem",
                "A spot update cannot be applied before a full problem definition is committed.");
        }
        if (m_AppliedUpdateIds.find(update.updateId) != m_AppliedUpdateIds.end())
        {
            return fail(
                report,
                "/update/id",
                "manager.update_replayed",
                "This update ID has already been committed for the active problem.");
        }
    }

    if (update.problemId != base->problemId)
    {
        return fail(
            report,
            "/update/problemId",
            "manager.problem_mismatch",
            "The update targets a different problem from the active snapshot.");
    }
    if (update.baseRevision != base->revision)
    {
        return fail(
            report,
            "/update/baseRevision",
            "manager.revision_conflict",
            "The update baseRevision does not match the active revision.");
    }
    if (!update.baseContentHash.empty() && update.baseContentHash != base->contentHash)
    {
        return fail(
            report,
            "/update/baseContentHash",
            "manager.hash_conflict",
            "The update baseContentHash does not match the active snapshot.");
    }

    pf_JsonValue candidate = base->canonicalDocument;
    std::vector<std::string> requestedPointers;
    if (update.mode == pf_ProblemUpdateMode::JsonPatch)
    {
        status = pf_Json::applyPatch(candidate, update.payload, &requestedPointers);
    }
    else if (update.mode == pf_ProblemUpdateMode::MergePatch)
    {
        status = pf_Json::applyMergePatch(candidate, update.payload, &requestedPointers);
    }
    else
    {
        candidate = update.payload;
        requestedPointers.push_back("/");
        status = pf_Status::success();
    }
    if (!status)
    {
        report.error(
            "/payload",
            "manager.patch_failed",
            status.error() ? status.error()->message : "The update payload could not be applied.");
        return status;
    }

    // sha256 is canonical derived state.  When a patch directly changes an
    // inline source or file reference but leaves the old canonical digest in
    // place, discard only that inherited digest so the new bytes are resolved
    // and pinned.  Unrelated patches retain the pin and therefore detect file
    // drift rather than silently ingesting it.
    if (update.mode != pf_ProblemUpdateMode::Replace)
    {
        discardInheritedSourceHashes(base->canonicalDocument, candidate, update);
    }

    std::string candidateProblemId;
    std::uint64_t candidateRevision = 0U;
    if (!getProblemIdentity(candidate, candidateProblemId, candidateRevision))
    {
        return fail(
            report,
            "/payload",
            "manager.invalid_candidate",
            "The update result is not a pf.problem_definition.v1 document.",
            pf_ErrorCategory::Validation,
            pf_ErrorCodes::InvalidData);
    }
    if (candidateProblemId != base->problemId)
    {
        return fail(
            report,
            "/payload/problem/id",
            "manager.immutable_problem_id",
            "An update cannot change the active problem ID.");
    }
    if (update.mode != pf_ProblemUpdateMode::Replace && candidateRevision != base->revision)
    {
        return fail(
            report,
            "/payload",
            "manager.revision_owned",
            "A patch must not modify /problem/revision; the manager assigns committed revisions.");
    }

    candidate["schemaVersion"] = PF_PROBLEM_DEFINITION_SCHEMA_VERSION;
    candidate["problem"]["id"] = base->problemId;
    candidate["problem"]["revision"] = base->revision + 1U;

    pf_ProblemInput_Options candidateOptions = options;
    if (update.mode == pf_ProblemUpdateMode::Replace && !update.sourceRoot.empty())
        candidateOptions.sourceRoot = update.sourceRoot;
    else
        candidateOptions.sourceRoot = base->sourceRoot;

    status = pf_ProblemInput::parseProblemValue(candidate, parsedCandidate, report, candidateOptions);
    if (!status) return status;

    changes = describeChanges(
        &base->canonicalDocument,
        parsedCandidate.canonicalDocument);
    return pf_Status::success();
}

pf_Status pf_ProblemInput_Manager::applyUpdate(
    const pf_ProblemUpdate& suppliedUpdate,
    pf_ProblemInput_Commit& commit,
    pf_ProblemInput_Report& report,
    const pf_ProblemInput_Options& options)
{
    std::shared_ptr<const pf_ProblemDefinition> base;
    pf_ProblemUpdate update;
    pf_ProblemDefinition parsedCandidate;
    pf_ProblemInput_ChangeSet changes;
    const pf_Status status = evaluateUpdate(
        suppliedUpdate, report, options, base, update, parsedCandidate, changes);
    if (!status) return status;

    // The private hook is reachable only through the regression-test friend
    // accessor.  It remains empty during ordinary application use.
    std::function<void()> beforeCommitHook;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        beforeCommitHook = m_BeforeUpdateCommitHook;
    }
    if (beforeCommitHook) beforeCommitHook();

    bool shouldDispatchNotifications = false;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (!m_Active || m_Active.get() != base.get() ||
            m_Active->revision != base->revision ||
            m_Active->contentHash != base->contentHash)
        {
            return fail(
                report,
                "/update/baseRevision",
                "manager.concurrent_update",
                "The active problem changed while this update was being validated; resubmit against the latest revision.");
        }
        if (m_AppliedUpdateIds.find(update.updateId) != m_AppliedUpdateIds.end())
        {
            return fail(
                report,
                "/update/id",
                "manager.update_replayed",
                "This update ID was committed concurrently.");
        }

        auto next = std::make_shared<pf_ProblemDefinition>(std::move(parsedCandidate));
        commit = pf_ProblemInput_Commit();
        commit.snapshot = next;
        commit.previousRevision = base->revision;
        commit.newRevision = next->revision;
        commit.previousContentHash = base->contentHash;
        commit.newContentHash = next->contentHash;
        commit.fullReplacement = update.mode == pf_ProblemUpdateMode::Replace;
        commit.interruptDirective = update.interrupt;
        commit.changes = changes;
        commit.requiresSolveInterrupt = update.interrupt == pf_InterruptDirective::Always ||
            (update.interrupt == pf_InterruptDirective::Auto && changes.affectsSolve());

        m_Active = next;
        rememberUpdateIdLocked(update.updateId);
        shouldDispatchNotifications = queueNotificationLocked(commit);
    }
    m_Condition.notify_all();
    if (shouldDispatchNotifications) dispatchNotifications();
    return pf_Status::success();
}

pf_Status pf_ProblemInput_Manager::validateUpdateAgainstRuntime(
    const pf_ProblemUpdate& suppliedUpdate,
    const pf_RuntimeTopologySummary& summary,
    pf_ProblemInput_Report& report,
    const pf_ProblemInput_Options& options) const
{
    std::shared_ptr<const pf_ProblemDefinition> base;
    pf_ProblemUpdate update;
    pf_ProblemDefinition candidate;
    pf_ProblemInput_ChangeSet changes;

    // Dry run: the candidate produced here is a local that goes out of scope.
    // U5's optimistic-concurrency rejection lives inside this call and
    // therefore fires before any rule below is consulted.
    const pf_Status evaluated = evaluateUpdate(
        suppliedUpdate, report, options, base, update, candidate, changes);
    if (!evaluated) return evaluated;

    if (summary.problemId != base->problemId)
    {
        return fail(
            report,
            "/problemId",
            "update.runtime_summary_mismatch",
            "The runtime summary describes a different problem from the active snapshot.");
    }
    if (summary.revision != base->revision)
    {
        // A summary from another revision describes a topology this update is
        // not written against, so its run states cannot be trusted to name the
        // right nodes.
        return fail(
            report,
            "/revision",
            "update.stale_runtime_summary",
            "The runtime summary revision does not match the active revision; refresh the "
            "summary before validating an update against it.");
    }

    const bool interruptAuthorized = update.interrupt == pf_InterruptDirective::Always;
    std::size_t violations = 0U;

    // Reported once per rule rather than once per pointer: several pointers
    // under one service (kind and engine, say) are one operator decision, and
    // an operator reading the report needs the decision, not the diff.
    bool reportedParadigm = false;
    bool reportedPlacement = false;
    bool reportedSolver = false;

    for (const std::string& pointer : changes.changedPointers)
    {
        std::vector<std::string> tokens;
        if (!pf_Json::decodePointer(
                pointer == "/" ? std::string_view() : std::string_view(pointer), tokens))
        {
            continue;
        }
        if (tokens.size() < 3U || tokens[0U] != "topology") continue;

        if (tokens[1U] == "boundaries")
        {
            // A whole boundary appearing or disappearing changes the
            // decomposition structure as surely as editing its paradigm does.
            const bool structural = tokens.size() == 3U ||
                tokens[3U] == "paradigm" || tokens[3U] == "binding";
            if (!structural) continue;

            std::string childNodeId;
            if (!boundaryChildNode(*base, candidate, tokens[2U], childNodeId)) continue;
            if (!subtreeHasRunning(*base, childNodeId, summary)) continue;

            ++violations;
            if (interruptAuthorized || reportedParadigm) continue;
            reportedParadigm = true;
            report.error(
                "/topology/boundaries/" + pf_Json::escapePointerToken(tokens[2U]),
                "update.running_paradigm_change",
                "The paradigm or binding of a boundary changed while a node in its child "
                "subtree is solving or paused. Set update.interrupt to 'always' to authorize "
                "interrupting that solve.");
            continue;
        }

        if (tokens[1U] != "nodes") continue;
        const std::string& nodeId = tokens[2U];

        if (tokens.size() == 3U)
        {
            // Present on one side only. Removal of a node whose subtree is
            // running is refused unconditionally: interrupting the solve does
            // not give the orphaned descendants a parent to report to.
            const bool removed = base->findNode(nodeId) != nullptr &&
                                 candidate.findNode(nodeId) == nullptr;
            if (!removed) continue;
            if (!subtreeHasRunning(*base, nodeId, summary)) continue;
            return fail(
                report,
                "/topology/nodes/" + pf_Json::escapePointerToken(nodeId),
                "update.running_node_removal",
                "A node with solving or paused descendants cannot be removed, with or without "
                "an interrupt directive.");
        }

        if (!subtreeHasRunning(*base, nodeId, summary)) continue;

        // a service's placement and solver are its fields at token 5, as the classifier reads them; the same names
        // elsewhere (an id, a key inside metadata) are not a placement or a solver
        const bool serviceField = tokens.size() > 5U && tokens[3U] == "services";
        if (serviceField && tokens[5U] == "placement")
        {
            ++violations;
            if (interruptAuthorized || reportedPlacement) continue;
            reportedPlacement = true;
            report.error(
                "/topology/nodes/" + pf_Json::escapePointerToken(nodeId) + "/services",
                "update.running_placement_change",
                "A placement changed on a subtree that is solving or paused. Set "
                "update.interrupt to 'always' to authorize interrupting that solve.");
            continue;
        }
        if (serviceField && tokens[5U] == "solver" &&
            !(tokens.size() > 6U && tokens[6U] == "limits"))
        {
            ++violations;
            if (interruptAuthorized || reportedSolver) continue;
            reportedSolver = true;
            report.error(
                "/topology/nodes/" + pf_Json::escapePointerToken(nodeId) + "/services",
                "update.running_solver_change",
                "A solver engine or kind changed on a subtree that is solving or paused. Set "
                "update.interrupt to 'always' to authorize interrupting that solve.");
            continue;
        }
        // Everything else under a node -- and every change to models, data, or
        // execution -- is U5: legal against a running solve.
    }

    if (interruptAuthorized && violations != 0U)
    {
        report.warning(
            "/update/interrupt",
            "update.interrupt_authorized",
            "The update disturbs a running subtree and is allowed only because "
            "update.interrupt is 'always'.");
    }

    if (!report.ok())
    {
        return pf_Status::failure(makeManagerError(
            pf_ErrorCategory::State,
            pf_ErrorCodes::CommandRejected,
            "The update is not legal against the current runtime state."));
    }
    return pf_Status::success();
}

std::shared_ptr<const pf_ProblemDefinition> pf_ProblemInput_Manager::snapshot() const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_Active;
}

std::uint64_t pf_ProblemInput_Manager::revision() const noexcept
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_Active ? m_Active->revision : 0U;
}

std::string pf_ProblemInput_Manager::contentHash() const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_Active ? m_Active->contentHash : std::string();
}

std::shared_ptr<const pf_ProblemDefinition> pf_ProblemInput_Manager::waitForRevision(
    std::uint64_t minimumRevision,
    std::chrono::milliseconds timeout) const
{
    std::unique_lock<std::mutex> lock(m_Mutex);
    m_Condition.wait_for(lock, timeout, [&]() {
        return m_Active && m_Active->revision >= minimumRevision;
    });
    return m_Active && m_Active->revision >= minimumRevision ? m_Active : nullptr;
}

void pf_ProblemInput_Manager::setObserver(Observer observer)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_Observer = std::move(observer);
}

void pf_ProblemInput_Manager::clear()
{
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        m_Active.reset();
        m_AppliedUpdateIds.clear();
        m_AppliedUpdateOrder.clear();
    }
    m_Condition.notify_all();
}

void pf_ProblemInput_Manager::setBeforeUpdateCommitHookForTesting(
    std::function<void()> hook)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_BeforeUpdateCommitHook = std::move(hook);
}

void pf_ProblemInput_Manager::rememberUpdateIdLocked(const std::string& updateId)
{
    const auto inserted = m_AppliedUpdateIds.insert(updateId);
    if (!inserted.second) return;

    m_AppliedUpdateOrder.push_back(updateId);
    while (m_AppliedUpdateOrder.size() > m_MaxRememberedUpdateIds)
    {
        m_AppliedUpdateIds.erase(m_AppliedUpdateOrder.front());
        m_AppliedUpdateOrder.pop_front();
    }
}

bool pf_ProblemInput_Manager::queueNotificationLocked(
    const pf_ProblemInput_Commit& commit)
{
    if (!m_Observer) return false;
    m_PendingNotifications.push_back(PendingNotification{m_Observer, commit});
    if (m_DispatchingNotifications) return false;
    m_DispatchingNotifications = true;
    return true;
}

void pf_ProblemInput_Manager::dispatchNotifications() noexcept
{
    for (;;)
    {
        PendingNotification notification;
        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            if (m_PendingNotifications.empty())
            {
                m_DispatchingNotifications = false;
                return;
            }
            notification = std::move(m_PendingNotifications.front());
            m_PendingNotifications.pop_front();
        }

        try
        {
            notification.observer(notification.commit);
        }
        catch (...)
        {
            // An observer cannot roll back an already atomic commit, and the
            // dispatcher must continue delivering later revisions.
        }
    }
}

pf_ProblemInput_ChangeSet pf_ProblemInput_Manager::describeChanges(
    const pf_JsonValue* previous,
    const pf_JsonValue& current)
{
    pf_ProblemInput_ChangeSet result;
    diffJson(previous, current, "", result.changedPointers);
    std::sort(result.changedPointers.begin(), result.changedPointers.end());
    result.changedPointers.erase(
        std::unique(result.changedPointers.begin(), result.changedPointers.end()),
        result.changedPointers.end());
    for (const auto& pointer : result.changedPointers)
    {
        classifyPointer(pointer, result);
    }
    return result;
}
