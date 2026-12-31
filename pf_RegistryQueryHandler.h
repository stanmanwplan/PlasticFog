//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include <cstddef>
#include <map>
#include <string>
#include <utility>
#include <vector>

struct sqlite3;

/**
 * Server-side registry schema and mutation layer for the Register Service
 * (Productization Plan II.4).  It owns the PF_SERVICES_V2 data definition, the
 * one-shot migration from the legacy two-column PF_SERVICES table, and every
 * mutation the cmd_REGISTER branch performs.
 *
 * Two properties are deliberate and are the reason this unit exists:
 *
 *   1. Every statement it composes is parameterized (sqlite3_prepare_v2 plus
 *      binds).  No caller value is ever concatenated into SQL text.  The
 *      legacy raw-SQL passthrough in pf_ServicesRepo::retrieveServices() is
 *      unaffected and continues to execute client-supplied statements
 *      verbatim during the deprecation window.
 *
 *   2. It has no OpenDDS, ACE, or generated-Messenger dependency, so it can be
 *      compiled and unit-tested without the DDS toolchain.  Do not include
 *      pf_Service.h or any DDS header here.
 *
 * Connection lifecycle: the handler is stateless and every entry point takes
 * the sqlite3 handle as a parameter.  pf_ServicesRepo opens and
 * closes the database around each operation; no database
 * connection outlives a single call or crosses a DDS listener callback.
 *
 * Timestamps are ISO-8601 UTC text (strftime '%Y-%m-%dT%H:%M:%fZ'), matching
 * the canonical rf_service/rf_service_instance model so that migration onto it
 * requires no conversion.  The format sorts lexicographically in chronological
 * order, so ORDER BY on these columns is chronological.
 */
struct pf_ServiceRecord
{
    unsigned long long id = 0ULL;
    std::string type;
    std::string name;
    std::string host;
    std::string endpoint;
    bool available = true;
    std::vector<std::string> capabilities;

    /**
     * User-defined options carried by "u_<name>" command options, with the
     * "u_" prefix removed.  Persisted as a JSON object in the OPTIONS column,
     * whose landing zone in the canonical model is rf_service_option.
     */
    std::map<std::string, std::string> options;

    std::string registeredAt;
    std::string lastHeartbeat;
    std::string status;
};

/**
 * A parsed and validated pf.service_query.v1 document, as carried by the "Q"
 * option of cmd_REQUEST.  Five of its fields correspond one-for-one with
 * pf_PlacementQuery in the problem-input schema layer; 'name' is the sixth and
 * is not a service name -- it is the requester-chosen grouping label that keys
 * the cmd_UTILIZE reply, the same role the legacy "N" option plays.
 */
struct pf_ServiceQuery
{
    std::string schemaVersion;
    std::string name;
    std::string type;
    unsigned int count = 1U;
    bool availableOnly = true;
    std::vector<std::string> requireCapabilities;
    std::string selection = "any";

    /**
     * The services the query may return, by id; empty when any service of the
     * type may be returned.  A requester that places services by id asks for
     * exactly those, so the freshness predicate, the shortfall and its
     * exclusion record apply to them and to no other service of the type.
     * When present, 'count' equals their number.
     */
    std::vector<unsigned long long> serviceIds;
};

class pf_RegistryQueryHandler
{
public:
    /** Lifecycle values of the STATUS column (Node Service Substrate spec). */
    static constexpr const char* StatusRegistered = "registered";
    static constexpr const char* StatusActive = "active";
    static constexpr const char* StatusDeactivated = "deactivated";

    /** Upper bound on a single persisted user-defined option value. */
    static constexpr std::size_t MaxOptionValueBytes = 4096U;

    /**
     * Accepted schemaVersion values for a "Q" query document.  The rf.* form
     * is the pre-naming-reversion spelling and is accepted as a deprecated
     * alias, mirroring how the problem-input layer treats its own legacy
     * identifiers.
     */
    static constexpr const char* QuerySchemaVersion = "pf.service_query.v1";
    static constexpr const char* LegacyQuerySchemaVersion = "rf.service_query.v1";

    /**
     * Supported 'selection' values.  These are exactly what the handler
     * implements; the JSON Schema contract advertises the same two and no
     * more.  pf_PlacementQuery also defines "least_loaded", which is rejected
     * here because the framework has no load telemetry to rank on -- it is
     * unimplementable today, not merely unimplemented, and quietly serving
     * something else would misrepresent the placement the caller asked for.
     */
    static constexpr const char* SelectionAny = "any";
    static constexpr const char* SelectionNewest = "newest";

    /** Inclusive upper bound on a query's requested service count. */
    static constexpr unsigned int MaxQueryCount = 1024U;

    /**
     * Create PF_SERVICES_V2 and its index, migrate a legacy PF_SERVICES table
     * if one is present, and (re)create the PF_SERVICES compatibility view.
     * Idempotent.  Returns false with 'error' set on failure.
     *
     * The compatibility view is what keeps the frozen client queries working:
     * "select * from PF_SERVICES where TYPE = 'X' LIMIT n;" continues to
     * resolve, and its first column remains the decimal service ID, which is
     * the only column pf_ServicesRepo::retrieveServices() reads.
     */
    static bool ensureSchema(sqlite3* database, std::string& error);

    /**
     * Parse and validate a pf.service_query.v1 document.  Every diagnostic it
     * produces is safe to return to the requester: it names the offending
     * field, never the database.
     */
    static bool parseQuery(
        const std::string& queryJson,
        pf_ServiceQuery& query,
        std::string& error);

    /**
     * Execute a validated query and append the matching services to 'out',
     * newest-first when the selection asks for it.
     *
     * Reply semantics deliberately match the legacy raw-SQL path: up to
     * 'count' records are returned, possibly fewer, and a short or empty
     * result is success, not failure.  The caller decides whether a shortfall
     * matters, exactly as App.cpp does today against the "S" path.  Returning
     * an error here instead would make the two query paths disagree about what
     * a partial match means, which is a divergence the migrating client would
     * discover at integration time.
     *
     * On failure 'out' is left empty rather than partially populated.
     */
    static bool executeQuery(
        sqlite3* database,
        const pf_ServiceQuery& query,
        std::vector<pf_ServiceRecord>& out,
        std::string& error);

    /**
     * The freshness window applied by availableOnly, from
     * PF_LIVENESS_WINDOW_SECONDS, default 30, clamped to [5, 3600]. Resolved
     * once per process and logged.
     *
     * The default is three times pf_Heartbeat's default 10 s period, so a
     * service must miss three consecutive heartbeats before a query stops
     * seeing it.
     */
    static long livenessWindowSeconds();

    /**
     * livenessWindowSeconds() as a SQLite date modifier, e.g. "-30 seconds".
     * Bound as a statement parameter, never interpolated.
     */
    static std::string livenessWindowModifier();

    /**
     * WHOM A QUERY LEFT OUT FOR ITS
     * HEARTBEAT. When an availableOnly query falls short of its count,
     * executeQuery() also reads the registered, available rows of its type
     * (and capabilities) whose last heartbeat is older than the window -- the
     * rows the freshness predicate left out -- and records them here. The
     * record changes nothing about whom a query leaves out.
     * A query that names its services reads only those.
     */
    struct LivenessExclusion
    {
        std::string serviceType;
        unsigned int requested = 0U;
        std::size_t granted = 0U;
        std::vector<unsigned long long> excludedIds;
        // Each excluded row's HOST and age, parallel to
        // excludedIds (the reply's LXR rows; the record's hosts= list).
        std::vector<std::string> excludedHosts;
        std::vector<long long> excludedAgesMs;
        long windowSeconds = 0L;
        long long oldestAgeMs = 0LL;
    };

    /** The exclusions recorded since the last take, in query order; empties the list. */
    static std::vector<LivenessExclusion> takeLivenessExclusions();

    /**
     * The detail of registry.liveness_excluded: requester, request_id,
     * service_type, requested, granted, excluded, excluded_service_ids (at
     * most 16, then +<n>), window_seconds, oldest_age_ms.
     */
    static std::string livenessExclusionDetail(
        const LivenessExclusion& exclusion, unsigned long long requester, const std::string& requestId);

    /**
     * The Register's request handler, after its queries: ONE
     * registry.liveness_excluded record per exclusion taken, and the reply
     * options that carry the count per service type -- LX=<type>=<n>, the
     * largest of that type's exclusions -- written only where a service is
     * left out. Empty when nothing is.
     */
    static std::vector<std::pair<std::string, std::string>> reportLivenessExclusions(
        unsigned long long requester, const std::string& requestId);

    /** The reply option that carries a type's count. */
    static constexpr const char* LivenessExcludedOption = "LX";

    /**
     * The reply option that names ONE excluded
     * row, `LXR=<id>@<host>:<age_ms>` -- additive beside LX, at most 16 per
     * exclusion (the record's bound), inside pf.service_query.v1.
     */
    static constexpr const char* LivenessExcludedRowOption = "LXR";

    /** parseQuery() followed by executeQuery(). */
    static bool handleQuery(
        sqlite3* database,
        const std::string& queryJson,
        std::vector<pf_ServiceRecord>& out,
        std::string& error);

    /** Probe for an existing registration without mutating anything. */
    static bool serviceExists(
        sqlite3* database,
        unsigned long long id,
        bool& exists,
        std::string& error);

    /** Insert a new registration.  Fails if the ID is already present. */
    static bool insertService(
        sqlite3* database,
        const pf_ServiceRecord& record,
        std::string& error);

    /**
     * REPLACE the row an ADD names -- every column from the
     * new ADD (type, name, host, endpoint, availability, capabilities,
     * options), its registration and heartbeat times set to the current time and its
     * status to 'registered', as a first ADD sets them. A service that
     * restarts in place, or answers a re-announcement request, is registered
     * anew. Inserts when the id is not held.
     */
    static bool replaceService(
        sqlite3* database,
        const pf_ServiceRecord& record,
        std::string& error);

    /** Insert, or update every mutable column when the ID already exists. */
    static bool upsertService(
        sqlite3* database,
        const pf_ServiceRecord& record,
        std::string& error);

    static bool removeService(
        sqlite3* database,
        unsigned long long id,
        std::string& error);

    /**
     * Record liveness.  Promotes STATUS from "registered" to "active" on the
     * first heartbeat; a deactivated service is never resurrected by one.
     */
    static bool heartbeat(
        sqlite3* database,
        unsigned long long id,
        std::string& error);

    /**
     * A heartbeat that carries its service's ADD fields
     * (pf_Heartbeat.h). An id the registry holds is refreshed exactly as
     * heartbeat() refreshes it. An id it does not hold -- the database of a
     * Register that restarted, which recreates it on construction -- is
     * INSERTED from the heartbeat's fields and then refreshed the same way,
     * so a live service's row comes back with the first heartbeat the new
     * Register hears; 'recreated' says which happened. A heartbeat with no
     * type (a registrant that sends only the "B") is plain heartbeat().
     */
    static bool heartbeatUpsert(
        sqlite3* database,
        const pf_ServiceRecord& record,
        bool& recreated,
        std::string& error);

    static bool setStatus(
        sqlite3* database,
        unsigned long long id,
        const std::string& status,
        std::string& error);

    /**
     * Field validation shared by the mutation and (from Phase 3) query paths.
     * These run before any value reaches SQLite; parameterization removes the
     * injection risk, and these bound the data model besides.
     */
    static bool isValidTypeCode(const std::string& type);
    static bool isValidCapabilityToken(const std::string& capability);
    static bool isValidOptionName(const std::string& optionName);
    static bool isValidStatus(const std::string& status);

    /**
     * Service IDs travel the wire as unsigned long long, but the V2 ID column
     * is a SQLite INTEGER, which is signed 64-bit.  A value above INT64_MAX
     * cannot be stored without wrapping to a negative number, which would then
     * be read back through strtoull() as a different, very large ID.  Such a
     * registration is rejected rather than silently corrupted.
     */
    static bool isRepresentableId(unsigned long long id);

    /** Compact (single-line) JSON serialization for the two document columns. */
    static std::string capabilitiesToJson(const std::vector<std::string>& capabilities);
    static std::string optionsToJson(const std::map<std::string, std::string>& options);
};
