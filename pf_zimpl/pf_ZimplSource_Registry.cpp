//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
//  pf_ZimplSource_Registry -- implementation.  See the header for ruling ZD3,
//  the no-second-ID-space rule and the pinning lifecycle.
//

#include "pf_ZimplSource_Registry.h"

#include "pf_Hash.h"
#include "pf_Json.h"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <utility>

namespace
{

pf_Error makeError(
    pf_ErrorCategory category,
    const char*      code,
    std::string      message)
{
    pf_Error error;
    error.severity = pf_ErrorSeverity::Error;
    error.category = category;
    error.code     = code ? code : pf_ErrorCodes::GeneralFailure;
    error.message  = std::move(message);
    return error;
}

/// The bytes a source resolves to.
///
/// The codec fills resolvedContent for every source it parses.  A definition
/// assembled in memory -- a test, an LLM tool, a future app that builds the
/// structure directly -- may only have set inlineText, so that is the
/// fallback.  Nothing else is consulted: the registry never reads a file.
const std::string& resolvedBytes(const pf_ProblemTextSource& source)
{
    if (!source.resolvedContent.empty())
        return source.resolvedContent;

    return source.inlineText;
}

/// The identity half that is a hash.
///
/// This is the problem-input layer's sha256 when the layer supplied
/// one, and otherwise the SAME function over the SAME bytes the layer would
/// have hashed (pf_ProblemInput.cpp: output.sha256 = sha256(resolvedContent)).
std::string identityHash(const pf_ProblemTextSource& source)
{
    if (pf_Hash::isSha256(source.sha256))
        return source.sha256;

    const std::string& bytes = resolvedBytes(source);

    if (bytes.empty())
        return std::string();

    return pf_Hash::sha256(bytes);
}

bool writeFileAtomically(
    const std::string& path,
    const std::string& bytes,
    std::string&       failure)
{
    const std::string temporary = path + ".tmp";

    FILE* const file = std::fopen(temporary.c_str(), "wb");

    if (file == NULL)
    {
        failure = "cannot open " + temporary + ": " + std::strerror(errno);
        return false;
    }

    const bool wrote =
        bytes.empty() ||
        std::fwrite(bytes.data(), 1, bytes.size(), file) == bytes.size();

    const bool closed = std::fclose(file) == 0;

    if (!wrote || !closed)
    {
        failure = "cannot write " + temporary;
        (void)std::remove(temporary.c_str());
        return false;
    }

    if (std::rename(temporary.c_str(), path.c_str()) != 0)
    {
        failure = "cannot rename " + temporary + " to " + path + ": " +
                  std::strerror(errno);
        (void)std::remove(temporary.c_str());
        return false;
    }

    return true;
}

} // namespace

// -------------------------------------------------------------------------
// keys
// -------------------------------------------------------------------------

bool pf_ZimplSourceKey::operator<(const pf_ZimplSourceKey& other) const
{
    if (modelId != other.modelId)
        return modelId < other.modelId;

    return sha256 < other.sha256;
}

bool pf_ZimplSourceKey::operator==(const pf_ZimplSourceKey& other) const
{
    return modelId == other.modelId && sha256 == other.sha256;
}

bool pf_ZimplSourceKey::operator!=(const pf_ZimplSourceKey& other) const
{
    return !(*this == other);
}

std::string pf_ZimplSourceKey::display() const
{
    return modelId + "@" + sha256.substr(0, std::min<std::size_t>(12U, sha256.size()));
}

bool pf_ZimplSourceUsage::operator<(const pf_ZimplSourceUsage& other) const
{
    if (nodeId != other.nodeId)
        return nodeId < other.nodeId;

    return static_cast<int>(role) < static_cast<int>(other.role);
}

bool pf_ZimplSourceRelation::operator<(const pf_ZimplSourceRelation& other) const
{
    return boundaryId < other.boundaryId;
}

// -------------------------------------------------------------------------
// construction
// -------------------------------------------------------------------------

const char* const  pf_ZimplSource_Registry::kBudgetEnvVar        = "PF_ZIMPL_REGISTRY_MB";
const std::size_t  pf_ZimplSource_Registry::kDefaultBudgetMb     = 64U;
const std::size_t  pf_ZimplSource_Registry::kMaxRetainedRevisions = 16U;

std::size_t pf_ZimplSource_Registry::budgetFromEnvironment()
{
    const char* const raw = std::getenv(kBudgetEnvVar);

    std::size_t megabytes = kDefaultBudgetMb;

    if (raw != NULL && raw[0] != '\0')
    {
        char*                   end   = NULL;
        const unsigned long long value = std::strtoull(raw, &end, 10);

        // A malformed or absurd setting falls back to the default rather than
        // failing a service's construction over an environment typo.
        if (end != NULL && *end == '\0' && value > 0ULL && value <= 65536ULL)
            megabytes = static_cast<std::size_t>(value);
    }

    return megabytes * 1024U * 1024U;
}

pf_ZimplSource_Registry::pf_ZimplSource_Registry(std::size_t byteBudget)
    : m_Budget(byteBudget != 0U ? byteBudget : budgetFromEnvironment())
{
}

pf_ZimplSource_Registry::~pf_ZimplSource_Registry()
{
}

// -------------------------------------------------------------------------
// ingestion
// -------------------------------------------------------------------------

pf_ZimplRegistryIngest pf_ZimplSource_Registry::registerProblem(
    const pf_ProblemDefinition& problem,
    bool                        pinRevision)
{
    pf_ZimplRegistryIngest ingest;

    ingest.revision = problem.revision;

    std::lock_guard<std::mutex> guard(m_Mutex);

    Revision revision;

    revision.revision   = problem.revision;
    revision.problemId  = problem.problemId;
    revision.rootNodeId = problem.rootNodeId;
    revision.nodes      = problem.nodes;
    revision.boundaries = problem.boundaries;
    revision.pinned     = pinRevision;

    // A re-registration of a revision that is already pinned keeps its pin.
    const std::map<std::uint64_t, Revision>::const_iterator existing =
        m_Revisions.find(problem.revision);

    if (existing != m_Revisions.end() && existing->second.pinned)
        revision.pinned = true;

    struct Incoming
    {
        const std::string*          id;
        const pf_ProblemTextSource* source;
        const std::string*          language;
        pf_ZimplSourceKind          kind;
    };

    std::vector<Incoming> incoming;

    incoming.reserve(problem.models.size() + problem.data.size());

    for (const std::pair<const std::string, pf_ProblemModelSpec>& model : problem.models)
    {
        const Incoming item = { model.second.id.empty() ? &model.first : &model.second.id,
                                &model.second.source,
                                &model.second.language,
                                pf_ZimplSourceKind::Model };
        incoming.push_back(item);
    }

    for (const std::pair<const std::string, pf_ProblemDataSpec>& data : problem.data)
    {
        const Incoming item = { data.second.id.empty() ? &data.first : &data.second.id,
                                &data.second.source,
                                &data.second.format,
                                pf_ZimplSourceKind::Data };
        incoming.push_back(item);
    }

    for (const Incoming& item : incoming)
    {
        ingest.sourcesSeen++;

        const std::string hash = identityHash(*item.source);

        if (hash.empty())
        {
            // No hash the problem-input layer would recognise and no bytes to
            // derive one from.  Minting something here is exactly what the no-second-ID-space rule
            // forbids, so the source is skipped and counted.
            ingest.sourcesSkipped++;
            continue;
        }

        revision.sourceSha[*item.id]  = hash;
        revision.sourceKind[*item.id] = item.kind;

        pf_ZimplSourceKey key;

        key.modelId = *item.id;
        key.sha256  = hash;

        m_Removed.erase(key);

        const std::string& bytes = resolvedBytes(*item.source);

        const std::map<pf_ZimplSourceKey, Entry>::iterator found = m_Entries.find(key);

        if (found != m_Entries.end())
        {
            found->second.lastRevision = std::max(found->second.lastRevision, problem.revision);
            found->second.touch        = ++m_Clock;

            // A definition that pinned a hash without carrying the bytes must
            // not erase bytes that are already resident.
            if (!bytes.empty() && found->second.content->empty())
            {
                m_Bytes -= found->second.byteSize;
                found->second.content  = std::make_shared<const std::string>(bytes);
                found->second.byteSize = bytes.size();
                m_Bytes += found->second.byteSize;
                ingest.bytesAdded += bytes.size();
            }
            continue;
        }

        Entry entry;

        entry.kind          = item.kind;
        entry.language      = *item.language;
        entry.content       = std::make_shared<const std::string>(bytes);
        entry.byteSize      = bytes.size();
        entry.firstRevision = problem.revision;
        entry.lastRevision  = problem.revision;
        entry.touch         = ++m_Clock;

        m_Bytes += entry.byteSize;

        m_Entries.emplace(key, std::move(entry));

        ingest.sourcesAdded++;
        ingest.bytesAdded += bytes.size();
    }

    m_Revisions[problem.revision] = std::move(revision);

    trimRevisionsLocked();
    (void)evictLocked();

    return ingest;
}

// -------------------------------------------------------------------------
// lookup
// -------------------------------------------------------------------------

std::optional<pf_ZimplSourceView> pf_ZimplSource_Registry::get(
    const std::string& modelId,
    const std::string& sha256) const
{
    pf_ZimplSourceKey key;

    key.modelId = modelId;
    key.sha256  = sha256;

    std::lock_guard<std::mutex> guard(m_Mutex);

    const std::map<pf_ZimplSourceKey, Entry>::const_iterator found = m_Entries.find(key);

    if (found == m_Entries.end())
        return std::nullopt;

    // A hit is a use: the LRU order is about demand, not about ingestion.
    const_cast<Entry&>(found->second).touch = ++m_Clock;

    pf_ZimplSourceView view;

    view.key           = key;
    view.kind          = found->second.kind;
    view.language      = found->second.language;
    view.content       = found->second.content;
    view.firstRevision = found->second.firstRevision;
    view.lastRevision  = found->second.lastRevision;
    view.byteSize      = found->second.byteSize;
    view.pinned        = isPinnedLocked(key);

    const Revision* const revision = newestRevisionNamingLocked(modelId);

    if (revision != NULL)
        view.usages = usagesLocked(*revision, modelId);

    return view;
}

bool pf_ZimplSource_Registry::contains(
    const std::string& modelId,
    const std::string& sha256) const
{
    pf_ZimplSourceKey key;

    key.modelId = modelId;
    key.sha256  = sha256;

    std::lock_guard<std::mutex> guard(m_Mutex);

    return m_Entries.find(key) != m_Entries.end();
}

std::vector<pf_ZimplSourceKey> pf_ZimplSource_Registry::keysForContent(
    const std::string& sha256) const
{
    std::vector<pf_ZimplSourceKey> keys;

    if (sha256.empty())
        return keys;

    std::lock_guard<std::mutex> guard(m_Mutex);

    for (const std::pair<const pf_ZimplSourceKey, Entry>& entry : m_Entries)
    {
        if (entry.first.sha256 == sha256)
            keys.push_back(entry.first);
    }

    return keys;
}

std::vector<pf_ZimplSourceKey> pf_ZimplSource_Registry::keys() const
{
    std::vector<pf_ZimplSourceKey> keys;

    std::lock_guard<std::mutex> guard(m_Mutex);

    keys.reserve(m_Entries.size());

    for (const std::pair<const pf_ZimplSourceKey, Entry>& entry : m_Entries)
        keys.push_back(entry.first);

    return keys;
}

// -------------------------------------------------------------------------
// derivation
// -------------------------------------------------------------------------

const pf_ZimplSource_Registry::Revision*
pf_ZimplSource_Registry::newestRevisionNamingLocked(const std::string& modelId) const
{
    for (std::map<std::uint64_t, Revision>::const_reverse_iterator it = m_Revisions.rbegin();
         it != m_Revisions.rend();
         ++it)
    {
        if (it->second.sourceSha.find(modelId) != it->second.sourceSha.end())
            return &it->second;
    }

    return NULL;
}

std::vector<pf_ZimplSourceUsage> pf_ZimplSource_Registry::usagesLocked(
    const Revision&    revision,
    const std::string& sourceId) const
{
    std::set<pf_ZimplSourceUsage> usages;

    for (const std::pair<const std::string, pf_ProblemNodeSpec>& node : revision.nodes)
    {
        for (const std::pair<const pf_ServiceRole, pf_ProblemServiceBindingSpec>& service :
                 node.second.services)
        {
            bool used = service.second.modelRef == sourceId;

            if (!used)
            {
                for (const std::string& dataRef : service.second.dataRefs)
                {
                    if (dataRef == sourceId)
                    {
                        used = true;
                        break;
                    }
                }
            }

            if (!used)
                continue;

            pf_ZimplSourceUsage usage;

            usage.nodeId = node.first;
            usage.role   = service.first;

            usages.insert(usage);
        }
    }

    return std::vector<pf_ZimplSourceUsage>(usages.begin(), usages.end());
}

std::vector<pf_ZimplSourceRelation> pf_ZimplSource_Registry::related(
    const std::string& modelId) const
{
    std::vector<pf_ZimplSourceRelation> relations;

    std::lock_guard<std::mutex> guard(m_Mutex);

    const Revision* const revision = newestRevisionNamingLocked(modelId);

    if (revision == NULL)
        return relations;

    for (const std::pair<const std::string, pf_ProblemBoundarySpec>& boundary :
             revision->boundaries)
    {
        const pf_ServiceRole masterRole =
            pf_ProblemInput::masterRoleFor(boundary.second.paradigm);
        const pf_ServiceRole subRole =
            pf_ProblemInput::subproblemRoleFor(boundary.second.paradigm);

        pf_ZimplSourceRelation relation;

        relation.boundaryId   = boundary.first;
        relation.parentNodeId = boundary.second.parentNodeId;
        relation.childNodeId  = boundary.second.childNodeId;
        relation.paradigm     = boundary.second.paradigm;
        relation.binding      = boundary.second.binding;
        relation.revision     = revision->revision;

        const std::map<std::string, pf_ProblemNodeSpec>::const_iterator parent =
            revision->nodes.find(boundary.second.parentNodeId);
        const std::map<std::string, pf_ProblemNodeSpec>::const_iterator child =
            revision->nodes.find(boundary.second.childNodeId);

        if (parent != revision->nodes.end())
        {
            const std::map<pf_ServiceRole, pf_ProblemServiceBindingSpec>::const_iterator
                binding = parent->second.services.find(masterRole);

            if (binding != parent->second.services.end())
                relation.parentModelId = binding->second.modelRef;
        }

        if (child != revision->nodes.end())
        {
            const std::map<pf_ServiceRole, pf_ProblemServiceBindingSpec>::const_iterator
                binding = child->second.services.find(subRole);

            if (binding != child->second.services.end())
                relation.childModelId = binding->second.modelRef;
        }

        if (relation.parentModelId != modelId && relation.childModelId != modelId)
            continue;

        const std::map<std::string, std::string>::const_iterator parentSha =
            revision->sourceSha.find(relation.parentModelId);
        const std::map<std::string, std::string>::const_iterator childSha =
            revision->sourceSha.find(relation.childModelId);

        if (parentSha != revision->sourceSha.end())
            relation.parentModelSha = parentSha->second;

        if (childSha != revision->sourceSha.end())
            relation.childModelSha = childSha->second;

        relations.push_back(relation);
    }

    std::sort(relations.begin(), relations.end());

    return relations;
}

// -------------------------------------------------------------------------
// pinning
// -------------------------------------------------------------------------

bool pf_ZimplSource_Registry::isPinnedLocked(const pf_ZimplSourceKey& key) const
{
    if (m_Removed.find(key) != m_Removed.end())
        return false;

    for (const std::pair<const std::uint64_t, Revision>& revision : m_Revisions)
    {
        if (!revision.second.pinned)
            continue;

        const std::map<std::string, std::string>::const_iterator named =
            revision.second.sourceSha.find(key.modelId);

        if (named != revision.second.sourceSha.end() && named->second == key.sha256)
            return true;
    }

    return false;
}

void pf_ZimplSource_Registry::pin(std::uint64_t revision)
{
    std::lock_guard<std::mutex> guard(m_Mutex);

    const std::map<std::uint64_t, Revision>::iterator found = m_Revisions.find(revision);

    if (found == m_Revisions.end())
        return;

    found->second.pinned = true;
}

void pf_ZimplSource_Registry::unpin(std::uint64_t revision)
{
    std::lock_guard<std::mutex> guard(m_Mutex);

    const std::map<std::uint64_t, Revision>::iterator found = m_Revisions.find(revision);

    if (found == m_Revisions.end())
        return;

    found->second.pinned = false;
}

void pf_ZimplSource_Registry::unpinBefore(std::uint64_t revision)
{
    std::lock_guard<std::mutex> guard(m_Mutex);

    for (std::pair<const std::uint64_t, Revision>& entry : m_Revisions)
    {
        if (entry.first < revision)
            entry.second.pinned = false;
    }

    trimRevisionsLocked();
}

bool pf_ZimplSource_Registry::isPinned(
    const std::string& modelId,
    const std::string& sha256) const
{
    pf_ZimplSourceKey key;

    key.modelId = modelId;
    key.sha256  = sha256;

    std::lock_guard<std::mutex> guard(m_Mutex);

    return isPinnedLocked(key);
}

// -------------------------------------------------------------------------
// residency
// -------------------------------------------------------------------------

bool pf_ZimplSource_Registry::remove(
    const std::string& modelId,
    const std::string& sha256)
{
    pf_ZimplSourceKey key;

    key.modelId = modelId;
    key.sha256  = sha256;

    std::lock_guard<std::mutex> guard(m_Mutex);

    // A tombstone, not an edit to the revisions.  isPinnedLocked() consults
    // it, so a later pin() of a revision that names this identity will not
    // resurrect it; registerProblem() clears it, so a definition that supplies
    // the bytes again does.
    //
    // The revisions themselves -- topology AND source set -- are deliberately
    // left alone, because they are the record of what a definition SAID.
    // Striking the identity out of them would make related() and
    // modelsUsedManifest() answer differently depending on what happened to be
    // in memory, and those two are statements about the definition.
    m_Removed.insert(key);

    const std::map<pf_ZimplSourceKey, Entry>::iterator found = m_Entries.find(key);

    if (found == m_Entries.end())
        return false;

    m_Bytes -= found->second.byteSize;

    m_Entries.erase(found);

    return true;
}

std::size_t pf_ZimplSource_Registry::evictLocked()
{
    std::size_t evicted = 0U;

    while (m_Bytes > m_Budget)
    {
        std::map<pf_ZimplSourceKey, Entry>::iterator victim = m_Entries.end();

        for (std::map<pf_ZimplSourceKey, Entry>::iterator it = m_Entries.begin();
             it != m_Entries.end();
             ++it)
        {
            if (isPinnedLocked(it->first))
                continue;

            if (victim == m_Entries.end() || it->second.touch < victim->second.touch)
                victim = it;
        }

        // Everything left is pinned.  The budget is a target, not a promise:
        // a pinned working set larger than the budget stays resident, because
        // the alternative is dropping a source a live revision still needs.
        if (victim == m_Entries.end())
            break;

        m_Bytes -= victim->second.byteSize;

        m_Entries.erase(victim);

        evicted++;
        m_Evictions++;
    }

    return evicted;
}

std::size_t pf_ZimplSource_Registry::evict()
{
    std::lock_guard<std::mutex> guard(m_Mutex);

    return evictLocked();
}

void pf_ZimplSource_Registry::trimRevisionsLocked()
{
    while (m_Revisions.size() > kMaxRetainedRevisions)
    {
        std::map<std::uint64_t, Revision>::iterator victim = m_Revisions.end();

        for (std::map<std::uint64_t, Revision>::iterator it = m_Revisions.begin();
             it != m_Revisions.end();
             ++it)
        {
            if (it->second.pinned)
                continue;

            victim = it;
            break;
        }

        if (victim == m_Revisions.end())
            break;

        m_Revisions.erase(victim);
    }
}

// -------------------------------------------------------------------------
// the ZD3 manifest
// -------------------------------------------------------------------------

std::string pf_ZimplSource_Registry::modelsUsedManifest(std::uint64_t revision) const
{
    std::lock_guard<std::mutex> guard(m_Mutex);

    const std::map<std::uint64_t, Revision>::const_iterator found =
        m_Revisions.find(revision);

    if (found == m_Revisions.end())
        return "[]";

    struct Row
    {
        std::string modelId;
        std::string sha256;
        std::string nodeId;
        std::string role;
        std::string kind;

        bool operator<(const Row& other) const
        {
            if (modelId != other.modelId) return modelId < other.modelId;
            if (nodeId  != other.nodeId)  return nodeId  < other.nodeId;
            if (role    != other.role)    return role    < other.role;
            return kind < other.kind;
        }
    };

    std::set<Row> rows;

    for (const std::pair<const std::string, pf_ProblemNodeSpec>& node : found->second.nodes)
    {
        for (const std::pair<const pf_ServiceRole, pf_ProblemServiceBindingSpec>& service :
                 node.second.services)
        {
            const char* const role = pf_ProblemInput::toString(service.first);

            if (!service.second.modelRef.empty())
            {
                Row row;

                row.modelId = service.second.modelRef;
                row.nodeId  = node.first;
                row.role    = role;
                row.kind    = "model";

                const std::map<std::string, std::string>::const_iterator sha =
                    found->second.sourceSha.find(row.modelId);

                if (sha != found->second.sourceSha.end())
                    row.sha256 = sha->second;

                rows.insert(row);
            }

            for (const std::string& dataRef : service.second.dataRefs)
            {
                if (dataRef.empty())
                    continue;

                Row row;

                row.modelId = dataRef;
                row.nodeId  = node.first;
                row.role    = role;
                row.kind    = "data";

                const std::map<std::string, std::string>::const_iterator sha =
                    found->second.sourceSha.find(row.modelId);

                if (sha != found->second.sourceSha.end())
                    row.sha256 = sha->second;

                rows.insert(row);
            }
        }
    }

    pf_JsonValue manifest = pf_JsonValue::array();

    pf_JsonValue::Array& array = manifest.asArray();

    for (const Row& row : rows)
    {
        pf_JsonValue object = pf_JsonValue::object();

        object["modelId"] = row.modelId;
        object["sha256"]  = row.sha256;
        object["nodeId"]  = row.nodeId;
        object["role"]    = row.role;
        object["kind"]    = row.kind;

        array.push_back(object);
    }

    return manifest.dump(2);
}

pf_Status pf_ZimplSource_Registry::writeModelsUsedManifest(
    std::uint64_t      revision,
    const std::string& path) const
{
    if (path.empty())
    {
        return pf_Status::failure(makeError(
            pf_ErrorCategory::Validation,
            pf_ErrorCodes::InvalidArgument,
            "A models-used manifest path is required."));
    }

    const std::string bytes = modelsUsedManifest(revision);

    std::string failure;

    if (!writeFileAtomically(path, bytes + "\n", failure))
    {
        return pf_Status::failure(makeError(
            pf_ErrorCategory::FileSystem,
            pf_ErrorCodes::FileWriteFailed,
            "Cannot write the models-used manifest: " + failure));
    }

    return pf_Status::success();
}

// -------------------------------------------------------------------------
// the commit observer
// -------------------------------------------------------------------------

pf_ProblemInput_Manager::Observer pf_ZimplSource_Registry::registerCommitObserver()
{
    pf_ZimplSource_Registry* const self = this;

    return [self](const pf_ProblemInput_Commit& commit)
    {
        if (!commit.snapshot)
            return;

        // 1. ingest AND pin the new revision in one step -- the pin has to be
        //    in force before the budget is applied, or a large commit would
        //    evict the very sources it just committed.  2. only THEN unpin
        //    every earlier revision, so a source carried forward is pinned by
        //    the new revision before the old revision's pin is dropped and is
        //    never momentarily evictable.
        (void)self->registerProblem(*commit.snapshot, true);

        self->unpinBefore(commit.newRevision);

        // The prior revision's sources are unpinned; reclaiming their
        // space is the budget's business, so ask for it here rather than
        // waiting for the next ingest.
        (void)self->evict();
    };
}

// -------------------------------------------------------------------------
// accounting
// -------------------------------------------------------------------------

std::size_t pf_ZimplSource_Registry::residentBytes() const
{
    std::lock_guard<std::mutex> guard(m_Mutex);

    return m_Bytes;
}

std::size_t pf_ZimplSource_Registry::residentCount() const
{
    std::lock_guard<std::mutex> guard(m_Mutex);

    return m_Entries.size();
}

std::size_t pf_ZimplSource_Registry::pinnedCount() const
{
    std::lock_guard<std::mutex> guard(m_Mutex);

    std::size_t pinned = 0U;

    for (const std::pair<const pf_ZimplSourceKey, Entry>& entry : m_Entries)
    {
        if (isPinnedLocked(entry.first))
            pinned++;
    }

    return pinned;
}

std::size_t pf_ZimplSource_Registry::byteBudget() const
{
    std::lock_guard<std::mutex> guard(m_Mutex);

    return m_Budget;
}

std::size_t pf_ZimplSource_Registry::evictionCount() const
{
    std::lock_guard<std::mutex> guard(m_Mutex);

    return m_Evictions;
}

std::vector<std::uint64_t> pf_ZimplSource_Registry::revisions() const
{
    std::vector<std::uint64_t> result;

    std::lock_guard<std::mutex> guard(m_Mutex);

    result.reserve(m_Revisions.size());

    for (const std::pair<const std::uint64_t, Revision>& revision : m_Revisions)
        result.push_back(revision.first);

    return result;
}

std::vector<std::uint64_t> pf_ZimplSource_Registry::pinnedRevisions() const
{
    std::vector<std::uint64_t> result;

    std::lock_guard<std::mutex> guard(m_Mutex);

    for (const std::pair<const std::uint64_t, Revision>& revision : m_Revisions)
    {
        if (revision.second.pinned)
            result.push_back(revision.first);
    }

    return result;
}

void pf_ZimplSource_Registry::clear()
{
    std::lock_guard<std::mutex> guard(m_Mutex);

    m_Entries.clear();
    m_Revisions.clear();
    m_Removed.clear();

    m_Bytes     = 0U;
    m_Evictions = 0U;
}
