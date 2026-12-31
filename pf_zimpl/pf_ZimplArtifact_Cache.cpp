//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
//  pf_ZimplArtifact_Cache -- implementation.  See the header for the ZD4
//  no-writes-during-rounds contract, single-flight and pin-follows-source.
//
//  Every filesystem call in this translation unit is reachable only from
//  persistSnapshot() or loadSnapshot(), and both refuse before touching
//  anything when persistMode() is Never.  There is no other path.
//

#include "pf_ZimplArtifact_Cache.h"

#include "pf_Hash.h"
#include "pf_Json.h"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <sys/stat.h>
#include <sys/types.h>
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

bool isDigest(const std::string& value)
{
    return pf_Hash::isSha256(value);
}

bool makeDirectory(const std::string& path)
{
    if (path.empty())
        return false;

    struct stat info;

    if (::stat(path.c_str(), &info) == 0)
        return S_ISDIR(info.st_mode);

    return ::mkdir(path.c_str(), 0700) == 0;
}

/// mkdir -p, for the snapshot root and its artifacts/<digest> children.
bool makeDirectories(const std::string& path)
{
    std::string partial;

    for (std::size_t index = 0U; index < path.size(); ++index)
    {
        partial.push_back(path[index]);

        if (path[index] == '/' && partial != "/")
        {
            const std::string directory = partial.substr(0, partial.size() - 1U);

            if (!directory.empty() && !makeDirectory(directory))
                return false;
        }
    }

    return makeDirectory(path);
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

bool readWholeFile(const std::string& path, std::string& bytes)
{
    bytes.clear();

    FILE* const file = std::fopen(path.c_str(), "rb");

    if (file == NULL)
        return false;

    char        buffer[8192];
    std::size_t read = 0U;

    while ((read = std::fread(buffer, 1, sizeof(buffer), file)) > 0U)
        bytes.append(buffer, read);

    const bool failed = std::ferror(file) != 0;

    (void)std::fclose(file);

    return !failed;
}

std::string stringMember(const pf_JsonValue& object, const char* key)
{
    const pf_JsonValue* const found = object.find(key);

    std::string value;

    if (found != NULL)
        (void)found->tryGetString(value);

    return value;
}

} // namespace

const char* const pf_ZimplArtifact_Cache::kBudgetEnvVar    = "PF_ZIMPL_CACHE_MB";
const char* const pf_ZimplArtifact_Cache::kPersistEnvVar   = "PF_ZIMPL_PERSIST";
const std::size_t pf_ZimplArtifact_Cache::kDefaultBudgetMb = 128U;
const char* const pf_ZimplArtifact_Cache::kManifestName    = "manifest.json";
const char* const pf_ZimplArtifact_Cache::kSnapshotSchema  = "pf.zimpl.artifact_cache.v1";

// -------------------------------------------------------------------------
// construction
// -------------------------------------------------------------------------

std::size_t pf_ZimplArtifact_Cache::budgetFromEnvironment()
{
    const char* const raw = std::getenv(kBudgetEnvVar);

    std::size_t megabytes = kDefaultBudgetMb;

    if (raw != NULL && raw[0] != '\0')
    {
        char*                    end   = NULL;
        const unsigned long long value = std::strtoull(raw, &end, 10);

        if (end != NULL && *end == '\0' && value > 0ULL && value <= 65536ULL)
            megabytes = static_cast<std::size_t>(value);
    }

    return megabytes * 1024U * 1024U;
}

pf_ZimplArtifact_Cache::pf_ZimplArtifact_Cache(
    pf_ZimplSource_Registry* registry,
    std::size_t              byteBudget)
    : m_Registry(registry)
    , m_Budget(byteBudget != 0U ? byteBudget : budgetFromEnvironment())
{
}

pf_ZimplArtifact_Cache::~pf_ZimplArtifact_Cache()
{
}

std::size_t pf_ZimplArtifact_Cache::measure(const pf_ZimplCompileResult& result)
{
    std::size_t bytes = 0U;

    for (const pf_ZimplArtifact& artifact : result.artifacts)
        bytes += artifact.bytes.size() + artifact.logicalName.size();

    for (const std::string& diagnostic : result.diagnostics)
        bytes += diagnostic.size();

    return bytes;
}

// -------------------------------------------------------------------------
// lookup and single flight
// -------------------------------------------------------------------------

bool pf_ZimplArtifact_Cache::get(
    const std::string&     digest,
    pf_ZimplCompileResult& result) const
{
    std::lock_guard<std::mutex> guard(m_Mutex);

    const std::map<std::string, SlotPtr>::const_iterator found = m_Slots.find(digest);

    if (found == m_Slots.end() || !found->second->ready)
        return false;

    found->second->touch = ++m_Clock;

    m_Stats.hits++;

    result = found->second->result;

    return true;
}

void pf_ZimplArtifact_Cache::publishLocked(
    const SlotPtr&     slot,
    const std::string& digest)
{
    // The staging directory, if there is one, belongs to the compile that
    // produced it and not to every later caller that gets this result back.
    slot->result.stagingPath.clear();

    slot->bytes    = measure(slot->result);
    slot->ready    = true;
    slot->inFlight = false;
    slot->touch    = ++m_Clock;

    const bool retain = !slot->invalidated && (slot->result.ok || m_RetainFailures);

    if (retain)
    {
        m_Bytes += slot->bytes;
    }
    else
    {
        // Waiters already hold the shared_ptr, so they still see the result;
        // the next request for this digest recompiles. Only THIS slot leaves:
        // an invalidated flight's digest may already hold a newer one.
        const std::map<std::string, SlotPtr>::iterator current = m_Slots.find(digest);
        if (current != m_Slots.end() && current->second == slot) m_Slots.erase(current);
    }

    slot->published.notify_all();

    if (retain)
        (void)evictLocked();
}

pf_ZimplCompileResult pf_ZimplArtifact_Cache::putIfAbsent(
    const std::string&                    digest,
    const Producer&                       producer,
    const std::vector<pf_ZimplSourceKey>& sources)
{
    std::unique_lock<std::mutex> lock(m_Mutex);

    for (;;)
    {
        const std::map<std::string, SlotPtr>::iterator found = m_Slots.find(digest);

        if (found != m_Slots.end())
        {
            const SlotPtr slot = found->second;

            if (slot->ready)
            {
                slot->touch = ++m_Clock;
                m_Stats.hits++;
                return slot->result;
            }

            if (slot->inFlight)
            {
                m_Stats.waits++;

                slot->published.wait(lock, [&slot]()
                {
                    return slot->ready || slot->failed;
                });

                if (slot->ready)
                {
                    m_Stats.hits++;
                    return slot->result;
                }

                // The flight's producer threw.  Try again as the producer.
                continue;
            }
        }

        const SlotPtr slot = std::make_shared<Slot>();

        slot->inFlight = true;
        slot->sources  = sources;

        m_Slots[digest] = slot;

        m_Stats.misses++;
        m_Stats.producerCalls++;

        lock.unlock();

        pf_ZimplCompileResult produced;

        try
        {
            produced = producer();
        }
        catch (...)
        {
            lock.lock();

            slot->inFlight = false;
            slot->failed   = true;

            {
                const std::map<std::string, SlotPtr>::iterator current = m_Slots.find(digest);
                if (current != m_Slots.end() && current->second == slot) m_Slots.erase(current);
            }

            slot->published.notify_all();

            lock.unlock();

            throw;
        }

        lock.lock();

        slot->result = std::move(produced);

        publishLocked(slot, digest);

        return slot->result;
    }
}

std::vector<pf_ZimplSourceKey> pf_ZimplArtifact_Cache::attributeSources(
    const pf_ZimplCompileRequest& request) const
{
    std::set<pf_ZimplSourceKey> attributed;

    if (m_Registry != NULL)
    {
        for (int pass = 0; pass < 2; ++pass)
        {
            const std::vector<pf_ZimplVirtualFile>& files =
                pass == 0 ? request.sourceFiles : request.dataFiles;

            for (const pf_ZimplVirtualFile& file : files)
            {
                // The content hash is the problem-input layer's function over
                // the same bytes; nothing new is minted here.
                const std::vector<pf_ZimplSourceKey> keys =
                    m_Registry->keysForContent(pf_Hash::sha256(file.bytes));

                attributed.insert(keys.begin(), keys.end());
            }
        }
    }

    return std::vector<pf_ZimplSourceKey>(attributed.begin(), attributed.end());
}

pf_ZimplCompileResult pf_ZimplArtifact_Cache::compileCached(
    pf_ZimplCompiler&             compiler,
    const pf_ZimplCompileRequest& request)
{
    return compileCached(compiler, request, attributeSources(request));
}

pf_ZimplCompileResult pf_ZimplArtifact_Cache::compileCached(
    pf_ZimplCompiler&                     compiler,
    const pf_ZimplCompileRequest&         request,
    const std::vector<pf_ZimplSourceKey>& sources)
{
    // Hybrid hands the caller a directory it then owns.  A cached result has
    // no such directory, so the request is compiled and not cached.  See the
    // header.
    if (request.storageMode == pf_ZimplStorageMode::Hybrid)
        return compiler.compile(request);

    const std::string digest = pf_ZimplCompiler::digest(request);

    pf_ZimplCompiler* const target = &compiler;

    return putIfAbsent(
        digest,
        [target, &request]()
        {
            return target->compile(request);
        },
        sources);
}

// -------------------------------------------------------------------------
// pinning and residency
// -------------------------------------------------------------------------

bool pf_ZimplArtifact_Cache::isPinnedLocked(const Slot& slot) const
{
    if (m_Registry == NULL || slot.sources.empty())
        return false;

    for (const pf_ZimplSourceKey& source : slot.sources)
    {
        if (!m_Registry->isPinned(source.modelId, source.sha256))
            return false;
    }

    return true;
}

std::size_t pf_ZimplArtifact_Cache::evictLocked()
{
    std::size_t evicted = 0U;

    while (m_Bytes > m_Budget)
    {
        std::map<std::string, SlotPtr>::iterator victim = m_Slots.end();

        for (std::map<std::string, SlotPtr>::iterator it = m_Slots.begin();
             it != m_Slots.end();
             ++it)
        {
            if (!it->second->ready)
                continue;

            if (isPinnedLocked(*it->second))
                continue;

            if (victim == m_Slots.end() || it->second->touch < victim->second->touch)
                victim = it;
        }

        if (victim == m_Slots.end())
            break;

        m_Bytes -= victim->second->bytes;

        m_Slots.erase(victim);

        evicted++;
        m_Stats.evictions++;
    }

    return evicted;
}

std::size_t pf_ZimplArtifact_Cache::evict()
{
    std::lock_guard<std::mutex> guard(m_Mutex);

    return evictLocked();
}

std::size_t pf_ZimplArtifact_Cache::invalidateByModel(const std::string& modelId)
{
    std::lock_guard<std::mutex> guard(m_Mutex);

    std::size_t dropped = 0U;

    std::map<std::string, SlotPtr>::iterator it = m_Slots.begin();

    while (it != m_Slots.end())
    {
        bool matches = false;

        for (const pf_ZimplSourceKey& source : it->second->sources)
        {
            if (source.modelId == modelId)
            {
                matches = true;
                break;
            }
        }

        if (!matches)
        {
            ++it;
            continue;
        }

        if (!it->second->ready)
        {
            // IN FLIGHT: it leaves the cache here, so a request from here on
            // compiles afresh, and its result is not kept when it lands.
            it->second->invalidated = true;
            it = m_Slots.erase(it);
            dropped++;
            m_Stats.invalidations++;
            continue;
        }

        m_Bytes -= it->second->bytes;

        it = m_Slots.erase(it);

        dropped++;
        m_Stats.invalidations++;
    }

    return dropped;
}

bool pf_ZimplArtifact_Cache::invalidateDigest(const std::string& digest)
{
    std::lock_guard<std::mutex> guard(m_Mutex);

    const std::map<std::string, SlotPtr>::iterator found = m_Slots.find(digest);

    if (found == m_Slots.end())
        return false;

    if (!found->second->ready)
    {
        // in flight: as invalidateByModel()
        found->second->invalidated = true;
        m_Slots.erase(found);
        m_Stats.invalidations++;
        return true;
    }

    m_Bytes -= found->second->bytes;

    m_Slots.erase(found);

    m_Stats.invalidations++;

    return true;
}

void pf_ZimplArtifact_Cache::retainFailures(bool retain)
{
    std::lock_guard<std::mutex> guard(m_Mutex);

    m_RetainFailures = retain;
}

// -------------------------------------------------------------------------
// persistence, ruling ZD4
// -------------------------------------------------------------------------

pf_ZimplPersistMode pf_ZimplArtifact_Cache::persistMode()
{
    const char* const raw = std::getenv(kPersistEnvVar);

    if (raw != NULL && std::strcmp(raw, "api") == 0)
        return pf_ZimplPersistMode::Api;

    return pf_ZimplPersistMode::Never;
}

const char* pf_ZimplArtifact_Cache::kindName(pf_ZimplArtifact::Kind kind)
{
    switch (kind)
    {
    case pf_ZimplArtifact::Kind::Mps:        return "mps";
    case pf_ZimplArtifact::Kind::Tbl:        return "tbl";
    case pf_ZimplArtifact::Kind::StdoutText: return "stdout";
    case pf_ZimplArtifact::Kind::StderrText: return "stderr";
    }

    return "mps";
}

bool pf_ZimplArtifact_Cache::kindFromName(
    const std::string&      name,
    pf_ZimplArtifact::Kind& kind)
{
    if (name == "mps")    { kind = pf_ZimplArtifact::Kind::Mps;        return true; }
    if (name == "tbl")    { kind = pf_ZimplArtifact::Kind::Tbl;        return true; }
    if (name == "stdout") { kind = pf_ZimplArtifact::Kind::StdoutText; return true; }
    if (name == "stderr") { kind = pf_ZimplArtifact::Kind::StderrText; return true; }

    return false;
}

const char* pf_ZimplArtifact_Cache::backendName(pf_ZimplBackendKind backend)
{
    return backend == pf_ZimplBackendKind::CliProcess ? "cli" : "inprocess";
}

bool pf_ZimplArtifact_Cache::backendFromName(
    const std::string&   name,
    pf_ZimplBackendKind& backend)
{
    if (name == "cli")       { backend = pf_ZimplBackendKind::CliProcess; return true; }
    if (name == "inprocess") { backend = pf_ZimplBackendKind::InProcess;  return true; }

    return false;
}

pf_Status pf_ZimplArtifact_Cache::persistSnapshot(const std::string& dir) const
{
    if (persistMode() != pf_ZimplPersistMode::Api)
    {
        // Nothing above this line has touched the filesystem, and nothing
        // below it runs.  This is the ZD4 default.
        return pf_Status::failure(makeError(
            pf_ErrorCategory::Configuration,
            pf_ErrorCodes::UnsupportedOperation,
            std::string("Artifact-cache persistence is disabled.  Set ") +
                kPersistEnvVar + "=api to allow persistSnapshot()."));
    }

    if (dir.empty())
    {
        return pf_Status::failure(makeError(
            pf_ErrorCategory::Validation,
            pf_ErrorCodes::InvalidArgument,
            "A snapshot directory is required."));
    }

    // A stable copy of the entries, so the snapshot is not racing compiles.
    std::vector<std::pair<std::string, SlotPtr> > entries;

    {
        std::lock_guard<std::mutex> guard(m_Mutex);

        for (const std::pair<const std::string, SlotPtr>& slot : m_Slots)
        {
            if (slot.second->ready)
                entries.push_back(std::make_pair(slot.first, slot.second));
        }
    }

    const std::string artifactsRoot = dir + "/artifacts";

    if (!makeDirectories(artifactsRoot))
    {
        return pf_Status::failure(makeError(
            pf_ErrorCategory::FileSystem,
            pf_ErrorCodes::FileCreateFailed,
            "Cannot create the snapshot directory " + artifactsRoot + "."));
    }

    pf_JsonValue manifest = pf_JsonValue::object();

    manifest["schemaVersion"] = std::string(kSnapshotSchema);

    pf_JsonValue entryArray = pf_JsonValue::array();

    for (const std::pair<std::string, SlotPtr>& entry : entries)
    {
        if (!isDigest(entry.first))
            continue;   // never let a non-digest name a directory

        const std::string entryDir = artifactsRoot + "/" + entry.first;

        if (!makeDirectories(entryDir))
        {
            return pf_Status::failure(makeError(
                pf_ErrorCategory::FileSystem,
                pf_ErrorCodes::FileCreateFailed,
                "Cannot create " + entryDir + "."));
        }

        pf_JsonValue record = pf_JsonValue::object();

        record["digest"]     = entry.first;
        record["ok"]         = entry.second->result.ok;
        record["backend"]    = std::string(backendName(entry.second->result.backendUsed));
        record["exitStatus"] = static_cast<std::int64_t>(entry.second->result.exitStatus);

        pf_JsonValue diagnostics = pf_JsonValue::array();

        for (const std::string& diagnostic : entry.second->result.diagnostics)
            diagnostics.asArray().push_back(pf_JsonValue(diagnostic));

        record["diagnostics"] = diagnostics;

        pf_JsonValue sources = pf_JsonValue::array();

        for (const pf_ZimplSourceKey& source : entry.second->sources)
        {
            pf_JsonValue object = pf_JsonValue::object();

            object["modelId"] = source.modelId;
            object["sha256"]  = source.sha256;

            sources.asArray().push_back(object);
        }

        record["sources"] = sources;

        pf_JsonValue artifacts = pf_JsonValue::array();

        for (std::size_t index = 0U; index < entry.second->result.artifacts.size(); ++index)
        {
            const pf_ZimplArtifact& artifact = entry.second->result.artifacts[index];

            const std::string relative =
                "artifacts/" + entry.first + "/" + std::to_string(index);

            std::string failure;

            if (!writeFileAtomically(dir + "/" + relative, artifact.bytes, failure))
            {
                return pf_Status::failure(makeError(
                    pf_ErrorCategory::FileSystem,
                    pf_ErrorCodes::FileWriteFailed,
                    "Cannot write a snapshot artifact: " + failure));
            }

            pf_JsonValue object = pf_JsonValue::object();

            object["kind"]        = std::string(kindName(artifact.kind));
            object["logicalName"] = artifact.logicalName;
            object["sha256"]      = pf_Hash::sha256(artifact.bytes);
            object["byteSize"]    = static_cast<std::uint64_t>(artifact.bytes.size());
            object["file"]        = relative;

            artifacts.asArray().push_back(object);
        }

        record["artifacts"] = artifacts;

        entryArray.asArray().push_back(record);
    }

    manifest["entries"] = entryArray;

    std::string failure;

    // Renamed LAST: a reader either sees the previous manifest or this one.
    if (!writeFileAtomically(dir + "/" + kManifestName, manifest.dump(2) + "\n", failure))
    {
        return pf_Status::failure(makeError(
            pf_ErrorCategory::FileSystem,
            pf_ErrorCodes::FileWriteFailed,
            "Cannot write the snapshot manifest: " + failure));
    }

    return pf_Status::success();
}

pf_Status pf_ZimplArtifact_Cache::loadSnapshot(const std::string& dir)
{
    if (persistMode() != pf_ZimplPersistMode::Api)
    {
        return pf_Status::failure(makeError(
            pf_ErrorCategory::Configuration,
            pf_ErrorCodes::UnsupportedOperation,
            std::string("Artifact-cache persistence is disabled.  Set ") +
                kPersistEnvVar + "=api to allow loadSnapshot()."));
    }

    std::string manifestText;

    if (!readWholeFile(dir + "/" + kManifestName, manifestText))
    {
        return pf_Status::failure(makeError(
            pf_ErrorCategory::FileSystem,
            pf_ErrorCodes::FileReadFailed,
            "Cannot read " + dir + "/" + kManifestName + "."));
    }

    pf_JsonValue manifest;

    const pf_Status parsed = pf_Json::parse(manifestText, manifest);

    if (!parsed.ok())
        return parsed;

    if (stringMember(manifest, "schemaVersion") != kSnapshotSchema)
    {
        return pf_Status::failure(makeError(
            pf_ErrorCategory::Validation,
            pf_ErrorCodes::InvalidData,
            "Unexpected artifact-cache snapshot schema version."));
    }

    const pf_JsonValue* const entries = manifest.find("entries");

    if (entries == NULL || !entries->isArray())
    {
        return pf_Status::failure(makeError(
            pf_ErrorCategory::Validation,
            pf_ErrorCodes::InvalidData,
            "The artifact-cache snapshot has no entries array."));
    }

    // Built completely before anything is published, so a corrupt snapshot
    // leaves the live cache exactly as it stands.
    std::map<std::string, SlotPtr> loaded;

    for (const pf_JsonValue& record : entries->asArray())
    {
        const std::string digest = stringMember(record, "digest");

        if (!isDigest(digest))
        {
            return pf_Status::failure(makeError(
                pf_ErrorCategory::Validation,
                pf_ErrorCodes::InvalidData,
                "The artifact-cache snapshot names a non-digest entry."));
        }

        const SlotPtr slot = std::make_shared<Slot>();

        slot->ready = true;

        slot->result.requestDigest = digest;
        slot->result.ok            = false;

        const pf_JsonValue* const okValue = record.find("ok");

        if (okValue != NULL)
            (void)okValue->tryGetBoolean(slot->result.ok);

        pf_ZimplBackendKind backend = pf_ZimplBackendKind::InProcess;

        (void)backendFromName(stringMember(record, "backend"), backend);

        slot->result.backendUsed = backend;

        const pf_JsonValue* const exitValue = record.find("exitStatus");

        std::int64_t exitStatus = 0;

        if (exitValue != NULL && exitValue->tryGetInt64(exitStatus))
            slot->result.exitStatus = static_cast<int>(exitStatus);

        const pf_JsonValue* const diagnostics = record.find("diagnostics");

        if (diagnostics != NULL && diagnostics->isArray())
        {
            for (const pf_JsonValue& diagnostic : diagnostics->asArray())
            {
                std::string text;

                if (diagnostic.tryGetString(text))
                    slot->result.diagnostics.push_back(text);
            }
        }

        const pf_JsonValue* const sources = record.find("sources");

        if (sources != NULL && sources->isArray())
        {
            for (const pf_JsonValue& source : sources->asArray())
            {
                pf_ZimplSourceKey key;

                key.modelId = stringMember(source, "modelId");
                key.sha256  = stringMember(source, "sha256");

                if (!key.modelId.empty() && pf_Hash::isSha256(key.sha256))
                    slot->sources.push_back(key);
            }
        }

        const pf_JsonValue* const artifacts = record.find("artifacts");

        if (artifacts != NULL && artifacts->isArray())
        {
            for (const pf_JsonValue& entry : artifacts->asArray())
            {
                const std::string relative = stringMember(entry, "file");

                if (relative.empty() || relative.find("..") != std::string::npos)
                {
                    return pf_Status::failure(makeError(
                        pf_ErrorCategory::Validation,
                        pf_ErrorCodes::InvalidData,
                        "The artifact-cache snapshot names an unsafe path."));
                }

                pf_ZimplArtifact artifact;

                if (!kindFromName(stringMember(entry, "kind"), artifact.kind))
                {
                    return pf_Status::failure(makeError(
                        pf_ErrorCategory::Validation,
                        pf_ErrorCodes::InvalidData,
                        "The artifact-cache snapshot names an unknown artifact kind."));
                }

                artifact.logicalName = stringMember(entry, "logicalName");

                if (!readWholeFile(dir + "/" + relative, artifact.bytes))
                {
                    return pf_Status::failure(makeError(
                        pf_ErrorCategory::FileSystem,
                        pf_ErrorCodes::FileReadFailed,
                        "Cannot read the snapshot artifact " + relative + "."));
                }

                if (pf_Hash::sha256(artifact.bytes) != stringMember(entry, "sha256"))
                {
                    return pf_Status::failure(makeError(
                        pf_ErrorCategory::Validation,
                        pf_ErrorCodes::InvalidData,
                        "The snapshot artifact " + relative + " does not match its hash."));
                }

                slot->result.artifacts.push_back(artifact);
            }
        }

        slot->bytes = measure(slot->result);

        loaded[digest] = slot;
    }

    std::lock_guard<std::mutex> guard(m_Mutex);

    for (const std::pair<const std::string, SlotPtr>& entry : loaded)
    {
        const std::map<std::string, SlotPtr>::iterator existing = m_Slots.find(entry.first);

        if (existing != m_Slots.end())
        {
            if (!existing->second->ready)
                continue;   // a live flight beats a snapshot

            m_Bytes -= existing->second->bytes;
            m_Slots.erase(existing);
        }

        entry.second->touch = ++m_Clock;

        m_Bytes += entry.second->bytes;

        m_Slots[entry.first] = entry.second;
    }

    (void)evictLocked();

    return pf_Status::success();
}

// -------------------------------------------------------------------------
// accounting
// -------------------------------------------------------------------------

std::size_t pf_ZimplArtifact_Cache::residentBytes() const
{
    std::lock_guard<std::mutex> guard(m_Mutex);

    return m_Bytes;
}

std::size_t pf_ZimplArtifact_Cache::residentCount() const
{
    std::lock_guard<std::mutex> guard(m_Mutex);

    std::size_t count = 0U;

    for (const std::pair<const std::string, SlotPtr>& slot : m_Slots)
    {
        if (slot.second->ready)
            count++;
    }

    return count;
}

std::size_t pf_ZimplArtifact_Cache::pinnedCount() const
{
    std::lock_guard<std::mutex> guard(m_Mutex);

    std::size_t count = 0U;

    for (const std::pair<const std::string, SlotPtr>& slot : m_Slots)
    {
        if (slot.second->ready && isPinnedLocked(*slot.second))
            count++;
    }

    return count;
}

std::size_t pf_ZimplArtifact_Cache::byteBudget() const
{
    std::lock_guard<std::mutex> guard(m_Mutex);

    return m_Budget;
}

pf_ZimplCacheStats pf_ZimplArtifact_Cache::stats() const
{
    std::lock_guard<std::mutex> guard(m_Mutex);

    return m_Stats;
}

std::vector<std::string> pf_ZimplArtifact_Cache::digests() const
{
    std::vector<std::string> result;

    std::lock_guard<std::mutex> guard(m_Mutex);

    for (const std::pair<const std::string, SlotPtr>& slot : m_Slots)
    {
        if (slot.second->ready)
            result.push_back(slot.first);
    }

    return result;
}

void pf_ZimplArtifact_Cache::clear()
{
    std::lock_guard<std::mutex> guard(m_Mutex);

    m_Slots.clear();

    m_Bytes = 0U;
}
