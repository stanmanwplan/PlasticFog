//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
//  pf_ZimplSource_Registry -- identity and residency for model and data
//  sources, ruling ZD3.
//
//  THE NO-SECOND-ID-SPACE RULE (a conformance requirement).
//
//    This component mints NO identifier of its own.  Every key it uses comes
//    from a layer that already owns one:
//
//      (modelId, sha256)  from the problem-input layer.  modelId is the
//                         pf_ProblemModelSpec::id / pf_ProblemDataSpec::id as
//                         authored; sha256 is pf_ProblemTextSource::sha256,
//                         which the codec computes as
//                         pf_Hash::sha256(resolvedContent).  When a definition
//                         arrives without it -- an in-memory definition that
//                         never went through the codec -- the registry computes
//                         the SAME function over the SAME bytes.  It does not
//                         invent an alternative.
//      revision           from pf_ProblemDefinition::revision, i.e. the
//                         pf_ProblemInput_Manager's commit counter.
//      nodeId, role       from the topology: pf_ProblemNodeSpec::id and the
//                         pf_ServiceRole key of its service bindings.
//      requestDigest      from pf_ZimplCompiler::digest (the artifact cache's
//                         key; see pf_ZimplArtifact_Cache.h).
//
//    A reviewer checking this rule should find no counter, no UUID, no
//    monotonic handle and no hash of anything other than source bytes anywhere
//    in the implementation.  The only monotonic numbers here are the LRU touch
//    clock and the pin bookkeeping, neither of which is ever exposed, stored,
//    serialized, or used to name anything.
//
//  WHAT IS STORED, AND WHAT IS DERIVED.
//
//    Stored:   the source BYTES, once per distinct (modelId, sha256), and a
//              per-revision copy of the TOPOLOGY (nodes, boundaries, and the
//              revision's modelId -> sha256 map).
//    Derived:  usages (which node, in which role, uses a source) and relations
//              (the boundary-derived master <-> subproblem pairs).  Both are
//              computed on demand from the topology; neither is stored as an
//              index, so neither can go stale relative to the definition it
//              came from.
//
//  PINNING -- TEMPORARY VERSUS PERMANENT RESIDENCY.
//
//    A source is PINNED while some pinned revision still names it.  A pinned
//    entry is never evicted by the byte budget; an unpinned entry is a cache
//    line and may go at any time.  The lifecycle is driven by the commit
//    observer (registerCommitObserver), which matches
//    pf_ProblemInput_Manager::Observer's shape and, on each commit:
//
//      1. ingests the committed snapshot's sources,
//      2. pins the committed revision's source set,
//      3. THEN unpins every earlier revision.
//
//    The order matters and is the whole point: a source carried forward by the
//    new revision is pinned by the new revision before the old revision's pin
//    is dropped, so it never becomes momentarily evictable.  A source the new
//    revision dropped loses its last pin at step 3 and becomes temporary --
//    still servable from memory until the budget wants the space back.
//
//  THREAD SAFETY.  Every public member is safe to call concurrently.  One
//  mutex covers the whole registry; the critical sections are map operations
//  over a structure sized in revisions and sources, not in bytes of model
//  text.
//

#pragma once

#include "pf_ProblemInput.h"
#include "pf_ProblemInput_Manager.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <vector>

/// Which side of the problem definition a source came from.  Not part of the
/// key: two specs that hold identical bytes under identical ids ARE one source.
enum class pf_ZimplSourceKind
{
    Model = 0,
    Data  = 1
};

/// The identity of one source.  Both halves come from the problem-input layer.
struct pf_ZimplSourceKey
{
    std::string modelId;
    std::string sha256;

    bool operator<(const pf_ZimplSourceKey& other) const;
    bool operator==(const pf_ZimplSourceKey& other) const;
    bool operator!=(const pf_ZimplSourceKey& other) const;

    /// "modelId@sha256[0..11]", for diagnostics only.  Never a key.
    std::string display() const;
};

/// One place a source is used.  Derived from the topology on demand.
struct pf_ZimplSourceUsage
{
    std::string    nodeId;
    pf_ServiceRole role = pf_ServiceRole::PriceMaster;

    bool operator<(const pf_ZimplSourceUsage& other) const;
};

/// A read-only view of one registered source.
struct pf_ZimplSourceView
{
    pf_ZimplSourceKey  key;
    pf_ZimplSourceKind kind = pf_ZimplSourceKind::Model;

    /// pf_ProblemModelSpec::language for a model, pf_ProblemDataSpec::format
    /// for a data source.
    std::string language;

    /// The resolved bytes.  Shared, never copied on lookup.
    std::shared_ptr<const std::string> content;

    /// Derived from the newest registered revision that names this source.
    std::vector<pf_ZimplSourceUsage> usages;

    std::uint64_t firstRevision = 0U;
    std::uint64_t lastRevision  = 0U;
    bool          pinned        = false;
    std::size_t   byteSize      = 0U;
};

/// One boundary-derived master <-> subproblem relation.  Derived on demand.
struct pf_ZimplSourceRelation
{
    std::string boundaryId;
    std::string parentNodeId;
    std::string childNodeId;

    /// The model bound at the parent's master role and at the child's
    /// subproblem role for the boundary's paradigm.  Either may be empty if
    /// that node carries no binding for that role.
    std::string parentModelId;
    std::string parentModelSha;
    std::string childModelId;
    std::string childModelSha;

    pf_DecompositionParadigm paradigm = pf_DecompositionParadigm::PriceDirected;
    pf_DecompositionBinding  binding  = pf_DecompositionBinding::DantzigWolfe;
    std::uint64_t            revision = 0U;

    bool operator<(const pf_ZimplSourceRelation& other) const;
};

/// What one registerProblem() call did.  Returned for logging and tests; the
/// registry does not require the caller to look at it.
struct pf_ZimplRegistryIngest
{
    std::uint64_t revision      = 0U;
    std::size_t   sourcesSeen   = 0U;   ///< model + data specs examined
    std::size_t   sourcesAdded  = 0U;   ///< keys not earlier resident
    std::size_t   sourcesSkipped = 0U;  ///< no sha256 and no resolved bytes
    std::size_t   bytesAdded    = 0U;
};

/**
 * The source registry.
 *
 * Construct one per process (or per test).  It is DDS-free, depends only on
 * the problem-input layer, and never touches the filesystem.
 */
class pf_ZimplSource_Registry
{
public:
    /// The environment variable that sets the byte budget, in megabytes.
    static const char* const kBudgetEnvVar;      ///< "PF_ZIMPL_REGISTRY_MB"
    static const std::size_t kDefaultBudgetMb;   ///< 64

    /**
     * byteBudget of 0 means "read kBudgetEnvVar, falling back to
     * kDefaultBudgetMb".  A non-zero value is taken literally, in BYTES, and
     * the environment is not consulted -- that arm exists for tests, which
     * need a budget small enough to force eviction deterministically.
     */
    explicit pf_ZimplSource_Registry(std::size_t byteBudget = 0U);

    ~pf_ZimplSource_Registry();

    pf_ZimplSource_Registry(const pf_ZimplSource_Registry&) = delete;
    pf_ZimplSource_Registry& operator=(const pf_ZimplSource_Registry&) = delete;

    /**
     * Ingest every model and data source of one definition, and record the
     * definition's topology under its revision.
     *
     * Ingestion does not pin by default.  A definition registered with
     * pinRevision false is a cache-warming operation and its sources are
     * immediately evictable.  The commit observer is what makes residency
     * follow the committed revision.
     *
     * pinRevision pins the revision BEFORE the budget is applied, and the
     * commit observer always sets it.  Pinning afterwards would be a race
     * against the registry's own eviction: a working set larger than the
     * budget would be ingested and then partly thrown away microseconds
     * before the pin that is supposed to protect it arrives.
     */
    pf_ZimplRegistryIngest registerProblem(
        const pf_ProblemDefinition& problem,
        bool                        pinRevision = false);

    /// The source with that identity, or nullopt.  A hit touches the entry's
    /// LRU position; a miss does not.
    std::optional<pf_ZimplSourceView> get(
        const std::string& modelId,
        const std::string& sha256) const;

    /// True if the identity is resident.  Does not touch the LRU position.
    bool contains(const std::string& modelId, const std::string& sha256) const;

    /**
     * The boundary-derived relations that involve this model, newest revision
     * that names it.  Derived on demand from the stored topology; nothing
     * about a relation is ever stored.  Sorted by boundaryId.
     */
    std::vector<pf_ZimplSourceRelation> related(const std::string& modelId) const;

    /// Every key resident under that content hash.  Used by the artifact cache
    /// to attribute a compile request's files to registered sources without
    /// inventing an identifier for them.
    std::vector<pf_ZimplSourceKey> keysForContent(const std::string& sha256) const;

    /// Pin every source the revision names.  Unknown revisions are ignored.
    void pin(std::uint64_t revision);

    /// Drop the pin from every revision strictly older than this one.
    void unpinBefore(std::uint64_t revision);

    /// Drop the pin from exactly this revision.
    void unpin(std::uint64_t revision);

    /// True while some pinned revision still names the identity.
    bool isPinned(const std::string& modelId, const std::string& sha256) const;

    /**
     * Unpin and evict at once, whatever the budget says.  The identity is
     * tombstoned, so a later pin() of a revision that names it will not
     * resurrect it; a registerProblem() that supplies the bytes again will.
     *
     * The revisions are untouched, so related() and modelsUsedManifest() still
     * report what the definition said: both are statements about the
     * definition, not about what happens to be in memory.
     *
     * Returns true if the identity is resident.
     */
    bool remove(const std::string& modelId, const std::string& sha256);

    /**
     * Evict unpinned entries, least recently used first, until the resident
     * byte count is within budget.  Called automatically after every
     * registerProblem(); exposed because a caller that has just unpinned a
     * revision may want the space back immediately.
     *
     * Returns the number of entries evicted.
     */
    std::size_t evict();

    /**
     * The ZD3 app-notification artifact: every (model, node, role) the
     * revision uses, with the content hash that is in force.
     *
     * Serialized as a JSON ARRAY of objects carrying the four fields the
     * ruling names -- modelId, sha256, nodeId, role -- plus "kind", which
     * distinguishes a model source from a data source.  The fifth field is
     * additive: a consumer reading only the four named fields is unaffected,
     * and without it the artifact could not describe data provenance at all
     * without overloading "modelId" silently.
     *
     * Deterministic: sorted by (modelId, nodeId, role, kind).  An unknown
     * revision yields "[]".
     */
    std::string modelsUsedManifest(std::uint64_t revision) const;

    /**
     * Write modelsUsedManifest(revision) to a file, atomically (tmp+rename).
     *
     * This is the ONLY member of this class that touches the filesystem, it
     * only ever writes where it is told, and nothing calls it implicitly.
     */
    pf_Status writeModelsUsedManifest(
        std::uint64_t      revision,
        const std::string& path) const;

    /**
     * An observer with pf_ProblemInput_Manager::Observer's exact shape.  Hand
     * it to pf_ProblemInput_Manager::setObserver() and residency follows
     * commits.  The registry must outlive the manager that holds it.
     */
    pf_ProblemInput_Manager::Observer registerCommitObserver();

    // --- accounting, for logs and tests ---

    std::size_t residentBytes() const;
    std::size_t residentCount() const;
    std::size_t pinnedCount() const;
    std::size_t byteBudget() const;
    std::size_t evictionCount() const;
    std::vector<std::uint64_t> revisions() const;
    std::vector<std::uint64_t> pinnedRevisions() const;

    /// Every resident identity, sorted.  Diagnostics and tests.
    std::vector<pf_ZimplSourceKey> keys() const;

    /// Forget everything: entries, revisions, pins, counters.
    void clear();

    /**
     * How many revisions of topology are retained.  Older unpinned revisions
     * are dropped once the count is exceeded, so a long-lived process that
     * commits thousands of updates does not accumulate topology.  A pinned
     * revision is never dropped.
     */
    static const std::size_t kMaxRetainedRevisions;   ///< 16

private:
    struct Entry
    {
        pf_ZimplSourceKind                 kind = pf_ZimplSourceKind::Model;
        std::string                        language;
        std::shared_ptr<const std::string> content;
        std::size_t                        byteSize      = 0U;
        std::uint64_t                      firstRevision = 0U;
        std::uint64_t                      lastRevision  = 0U;
        std::uint64_t                      touch         = 0U;
    };

    struct Revision
    {
        std::uint64_t revision = 0U;
        std::string   problemId;
        std::string   rootNodeId;
        bool          pinned = false;

        std::map<std::string, pf_ProblemNodeSpec>     nodes;
        std::map<std::string, pf_ProblemBoundarySpec> boundaries;

        /// The revision's own view of identity: source id -> sha256, for both
        /// models and data.  This is the revision's source SET.
        std::map<std::string, std::string>            sourceSha;
        std::map<std::string, pf_ZimplSourceKind>     sourceKind;
    };

    bool isPinnedLocked(const pf_ZimplSourceKey& key) const;
    std::size_t evictLocked();
    void trimRevisionsLocked();
    const Revision* newestRevisionNamingLocked(const std::string& modelId) const;
    std::vector<pf_ZimplSourceUsage> usagesLocked(
        const Revision&    revision,
        const std::string& sourceId) const;

    static std::size_t budgetFromEnvironment();

    mutable std::mutex                        m_Mutex;
    std::map<pf_ZimplSourceKey, Entry>        m_Entries;
    std::map<std::uint64_t, Revision>         m_Revisions;
    std::set<pf_ZimplSourceKey>               m_Removed;
    std::size_t                               m_Budget    = 0U;
    std::size_t                               m_Bytes     = 0U;
    std::size_t                               m_Evictions = 0U;
    mutable std::uint64_t                     m_Clock     = 0U;
};
