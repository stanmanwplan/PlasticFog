//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
//  pf_ZimplArtifact_Cache -- compiled artifacts, keyed by Z1's requestDigest.
//  Rulings ZD3 (residency follows the source registry's pins) and ZD4
//  (persistence timing).
//
//  ====================================================================
//  THE NO-WRITES-DURING-ROUNDS CONTRACT (ruling ZD4), stated verbatim:
//
//    "The artifact cache performs NO filesystem write during a solve.  It
//     writes only when persistSnapshot() is called explicitly by the
//     application, and only when PF_ZIMPL_PERSIST is set to 'api'.  There is
//     no periodic flush, no write-behind, no write-on-eviction, no
//     write-on-shutdown and no temporary spill file.  With PF_ZIMPL_PERSIST
//     unset or set to 'never', persistSnapshot() refuses and the cache is a
//     pure in-memory structure that cannot touch the filesystem on any code
//     path."
//  ====================================================================
//
//  KEYS.  The only key is pf_ZimplCompiler::digest(request) -- 64 lowercase
//  hex, SHA-256 over the request's file bytes, defines, options, the pinned
//  Zimpl commit and the bridge revision.  Contributing sources are named by
//  the registry's (modelId, sha256).  Nothing here mints an identifier;
//  see pf_ZimplSource_Registry.h for the full rule.
//
//  SINGLE FLIGHT.  Two threads that ask for the same digest at the same time
//  produce ONE compile.  The second blocks on a per-entry condition variable
//  until the first publishes, then returns the first's result.  This is not a
//  performance nicety: the Zimpl front end is a process-global singleton
//  serialized behind one mutex, so without single-flight the
//  second thread would queue behind the first and then repeat work whose
//  answer it is already waiting for.
//
//  PIN FOLLOWS SOURCE.  An artifact whose contributing sources are ALL pinned
//  in the registry is itself pinned and is never evicted by the byte budget.
//  When the last contributing source loses its pin -- which is what a commit
//  to a new revision does to the sources it dropped -- the artifact becomes an
//  ordinary LRU candidate.  An artifact with no attributed sources is never
//  pinned.
//
//  FAILURES ARE NOT RETAINED.  A compile that returns ok == false collapses
//  the concurrent flight (both callers get the one failure) but is then
//  dropped, so the next request recompiles.  A failure can be environmental --
//  a missing data file, a clamp, a resource limit -- and pinning a transient
//  failure to a digest for the life of the process would be a worse error
//  than recompiling.  Set retainFailures(true) to keep them.
//
//  THREAD SAFETY.  Every public member is safe to call concurrently.  The
//  producer runs OUTSIDE the cache mutex; only the bookkeeping is serialized.
//

#pragma once

#include "pf_ZimplCompiler.h"
#include "pf_ZimplSource_Registry.h"

#include "pf_Error.h"

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

/// ZD4's two persistence modes.  There is deliberately no third.
enum class pf_ZimplPersistMode
{
    /// The default.  persistSnapshot() and loadSnapshot() both refuse.
    Never = 0,
    /// Persistence happens if, when and where the application asks for it.
    Api = 1
};

/// What the cache did while serving a request.  Counters only; no identity.
struct pf_ZimplCacheStats
{
    std::uint64_t hits          = 0U;  ///< served from a ready entry
    std::uint64_t misses        = 0U;  ///< became the producer
    std::uint64_t waits         = 0U;  ///< blocked on someone else's flight
    std::uint64_t producerCalls = 0U;  ///< compiles actually performed
    std::uint64_t evictions     = 0U;
    std::uint64_t invalidations = 0U;
};

/**
 * The artifact cache.
 *
 * A cache constructed without a registry still works: it caches and evicts by
 * LRU, and nothing is ever pinned.  With a registry it also attributes each
 * request's files to registered sources, which is what makes pin-follows-source
 * possible.
 */
class pf_ZimplArtifact_Cache
{
public:
    static const char* const kBudgetEnvVar;     ///< "PF_ZIMPL_CACHE_MB"
    static const char* const kPersistEnvVar;    ///< "PF_ZIMPL_PERSIST"
    static const std::size_t kDefaultBudgetMb;  ///< 128
    static const char* const kManifestName;     ///< "manifest.json"
    static const char* const kSnapshotSchema;   ///< "pf.zimpl.artifact_cache.v1"

    /**
     * registry may be null.  byteBudget of 0 means "read kBudgetEnvVar,
     * falling back to kDefaultBudgetMb"; a non-zero value is taken literally,
     * in BYTES, for tests that need eviction to be deterministic.
     *
     * The registry, if given, must outlive the cache.
     */
    explicit pf_ZimplArtifact_Cache(
        pf_ZimplSource_Registry* registry   = NULL,
        std::size_t              byteBudget = 0U);

    ~pf_ZimplArtifact_Cache();

    pf_ZimplArtifact_Cache(const pf_ZimplArtifact_Cache&) = delete;
    pf_ZimplArtifact_Cache& operator=(const pf_ZimplArtifact_Cache&) = delete;

    /// The producer a putIfAbsent() caller supplies.  Runs outside the mutex.
    using Producer = std::function<pf_ZimplCompileResult()>;

    /**
     * Non-blocking peek.  True only if a READY entry exists; an in-flight
     * digest is a miss here, because get() is for callers that want to know
     * whether the answer is already sitting there, not for callers that want
     * the answer.  A hit refreshes the entry's LRU position.
     */
    bool get(const std::string& digest, pf_ZimplCompileResult& result) const;

    /**
     * Single-flight get-or-produce.
     *
     * The first caller for a digest runs the producer; concurrent callers for
     * the same digest block until it publishes and then return its result.
     * sources are the contributing (modelId, sha256) identities, used for
     * pin-follows-source and invalidateByModel(); an empty list means "not
     * attributable", which makes the entry permanently unpinned.
     */
    pf_ZimplCompileResult putIfAbsent(
        const std::string&                    digest,
        const Producer&                       producer,
        const std::vector<pf_ZimplSourceKey>& sources = std::vector<pf_ZimplSourceKey>());

    /**
     * The convenience the facade could not carry: digest -> cache -> compile
     * -> put, with the contributing sources attributed from the registry.
     *
     * It lives here rather than on pf_ZimplCompiler because the compiler is a
     * stateless facade over a process-global singleton and this is state; a
     * caller that wants no cache keeps calling compiler.compile() and is
     * completely unaffected.
     *
     * A pf_ZimplStorageMode::Hybrid request BYPASSES the cache and compiles
     * every time.  Hybrid's contract is that the caller owns a real staging
     * directory that the compile just produced, and a cached result cannot
     * honour that: the second caller would receive a stagingPath naming a
     * directory the first caller already owns, or -- worse -- one it has
     * since removed.  Bypassing is the only answer that keeps the contract,
     * and it is visible in stats() as neither a hit nor a miss.
     */
    pf_ZimplCompileResult compileCached(
        pf_ZimplCompiler&             compiler,
        const pf_ZimplCompileRequest& request);

    /// As above, with the contributing sources supplied rather than derived.
    pf_ZimplCompileResult compileCached(
        pf_ZimplCompiler&                     compiler,
        const pf_ZimplCompileRequest&         request,
        const std::vector<pf_ZimplSourceKey>& sources);

    /**
     * The sources of a request, attributed through the registry by content
     * hash.  Empty without a registry.  Deterministic and sorted.
     */
    std::vector<pf_ZimplSourceKey> attributeSources(
        const pf_ZimplCompileRequest& request) const;

    /**
     * Drop every entry that a source with this modelId contributed to, at any
     * content hash, pinned or not.
     *
     * Invalidation beats pinning on purpose: a spot update means the artifact
     * is WRONG, and a wrong artifact that is pinned is the worst of the four
     * combinations.  Returns the number of entries dropped.
     */
    std::size_t invalidateByModel(const std::string& modelId);

    /// Drop one digest, if present.  Returns true if it is.
    bool invalidateDigest(const std::string& digest);

    /// Evict unpinned entries, least recently used first, back within budget.
    std::size_t evict();

    /// Whether failed compiles are retained.  Default false; see the header.
    void retainFailures(bool retain);

    // --- persistence, ruling ZD4 ---

    /**
     * The mode in force, read from PF_ZIMPL_PERSIST on every call so a test
     * (or an operator restarting a service) sees the change without a rebuild.
     * Anything other than "api" -- unset, empty, "never", a typo -- is Never.
     */
    static pf_ZimplPersistMode persistMode();

    /**
     * Write {manifest.json, artifacts by digest} under dir, atomically: every
     * file is written to a .tmp sibling and renamed, and manifest.json is
     * renamed LAST, so a reader either sees the previous snapshot or the new
     * one and never a half-written mixture.
     *
     * Refuses with pf_ErrorCodes::UnsupportedOperation, WRITING NOTHING, when
     * persistMode() is Never.  Nothing in this class calls it.
     */
    pf_Status persistSnapshot(const std::string& dir) const;

    /**
     * Read a snapshot written by persistSnapshot().  Every artifact's bytes
     * are verified against the hash recorded in the manifest; a mismatch fails
     * the load and leaves the cache untouched.  Loaded entries are ready and
     * unpinned until their sources are pinned in the registry.
     *
     * Refuses when persistMode() is Never: "never" means no persistence, not
     * "write never but read anyway".
     */
    pf_Status loadSnapshot(const std::string& dir);

    // --- accounting ---

    std::size_t residentBytes() const;
    std::size_t residentCount() const;
    std::size_t pinnedCount() const;
    std::size_t byteBudget() const;
    pf_ZimplCacheStats stats() const;
    std::vector<std::string> digests() const;
    void clear();

private:
    struct Slot
    {
        bool                           ready    = false;
        bool                           inFlight = false;
        bool                           failed   = false;   ///< producer threw
        bool                           invalidated = false; ///< invalidated in flight: its result is not kept
        pf_ZimplCompileResult          result;
        std::vector<pf_ZimplSourceKey> sources;
        std::size_t                    bytes = 0U;
        std::uint64_t                  touch = 0U;
        std::condition_variable        published;
    };

    using SlotPtr = std::shared_ptr<Slot>;

    bool isPinnedLocked(const Slot& slot) const;
    std::size_t evictLocked();
    void publishLocked(const SlotPtr& slot, const std::string& digest);

    static std::size_t budgetFromEnvironment();
    static std::size_t measure(const pf_ZimplCompileResult& result);
    static const char* kindName(pf_ZimplArtifact::Kind kind);
    static bool kindFromName(const std::string& name, pf_ZimplArtifact::Kind& kind);
    static const char* backendName(pf_ZimplBackendKind backend);
    static bool backendFromName(const std::string& name, pf_ZimplBackendKind& backend);

    mutable std::mutex             m_Mutex;
    std::map<std::string, SlotPtr> m_Slots;
    pf_ZimplSource_Registry*       m_Registry = NULL;
    std::size_t                    m_Budget   = 0U;
    std::size_t                    m_Bytes    = 0U;
    bool                           m_RetainFailures = false;
    mutable std::uint64_t          m_Clock    = 0U;
    mutable pf_ZimplCacheStats     m_Stats;
};
