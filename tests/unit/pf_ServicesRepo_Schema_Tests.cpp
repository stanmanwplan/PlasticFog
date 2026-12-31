//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
// Unit tests for the Registration Service schema, mutation, and structured
// query layer (Productization Plan II.4).
//
// These tests need the full OpenDDS configure even though nothing here speaks
// DDS: pf_ServicesRepo.h includes pf_Service.h, which pulls in OpenDDS/ACE and
// the generated Messenger types. That is a property of the current tree, not
// something these tests work around.
//
// Isolation is by working directory. pf_ServicesRepo hardcodes the relative
// path "pf_ServicesRepo.db", and its constructor deletes any existing file, so
// each section runs in its own temporary directory and starts from nothing.

// these checks are assert()s, and a check is never compiled away: a build that defines NDEBUG keeps them
#undef NDEBUG
#include "pf_Heartbeat.h"
#include "pf_RegistryQueryHandler.h"
#include "pf_ServicesRepo.h"

#include <sqlite3.h>

#include <algorithm>
#include <cassert>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

#include <unistd.h>

namespace fs = std::filesystem;

namespace
{

// The three request shapes the application composes today. They are frozen:
// a parallel workstream depends on them continuing to resolve unchanged.
const char* const FROZEN_QUERY_O = "select * from PF_SERVICES where TYPE = 'O' LIMIT 1;";
const char* const FROZEN_QUERY_R = "select * from PF_SERVICES where TYPE = 'R' LIMIT 1;";
const char* const FROZEN_QUERY_S = "select * from PF_SERVICES where TYPE = 'S' LIMIT 3;";

fs::path g_TestRoot;

void enterSection(const char* name)
{
    const fs::path directory = g_TestRoot / name;
    std::error_code ignored;
    fs::remove_all(directory, ignored);
    fs::create_directories(directory);
    fs::current_path(directory);
}

std::string sourceDirectory()
{
#ifdef PF_REGDB_SOURCE_DIR
    return std::string(PF_REGDB_SOURCE_DIR);
#else
    return std::string(".");
#endif
}

void registerService(
    pf_ServicesRepo& repository,
    unsigned long long id,
    const char* type,
    bool available = true,
    const char* host = "",
    const char* endpoint = "",
    const char* capabilities = nullptr)
{
    pf_Service service;
    service.setId(id);
    service.setType(type);
    service.setAvailability(available);
    service.setHost(host);
    service.setEndpoint(endpoint);
    if (capabilities)
    {
        service.addServiceOption("u_capabilities", capabilities);
    }
    repository.addService(&service);
}

/** Run raw SQL against a database file and return column 0 in row order. */
std::vector<std::string> queryColumnZero(const std::string& databasePath, const char* sql)
{
    std::vector<std::string> values;
    sqlite3* database = nullptr;
    assert(sqlite3_open(databasePath.c_str(), &database) == SQLITE_OK);

    sqlite3_stmt* statement = nullptr;
    assert(sqlite3_prepare_v2(database, sql, -1, &statement, nullptr) == SQLITE_OK);
    while (sqlite3_step(statement) == SQLITE_ROW)
    {
        const unsigned char* text = sqlite3_column_text(statement, 0);
        values.push_back(text ? reinterpret_cast<const char*>(text) : "");
    }
    sqlite3_finalize(statement);
    sqlite3_close(database);
    return values;
}

/** Build a database with the pre-change two-column schema and contents. */
void createLegacyDatabase(const std::string& databasePath)
{
    sqlite3* database = nullptr;
    assert(sqlite3_open(databasePath.c_str(), &database) == SQLITE_OK);
    const char* sql =
        "CREATE TABLE PF_SERVICES(ID TEXT PRIMARY KEY NOT NULL, TYPE TEXT NOT NULL);"
        "INSERT INTO PF_SERVICES(ID, TYPE) VALUES"
        "  ('1025','O'),('1038','R'),('10058','S'),('10048','S'),('10038','S');";
    assert(sqlite3_exec(database, sql, nullptr, nullptr, nullptr) == SQLITE_OK);
    sqlite3_close(database);
}

std::vector<unsigned long long> sortedIdsFor(
    const std::unordered_multimap<std::string, unsigned long long>& services,
    const std::string& name)
{
    std::vector<unsigned long long> ids;
    const auto range = services.equal_range(name);
    for (auto it = range.first; it != range.second; ++it)
    {
        ids.push_back(it->second);
    }
    std::sort(ids.begin(), ids.end());
    return ids;
}

std::string scalar(const std::string& databasePath, const char* sql)
{
    const std::vector<std::string> values = queryColumnZero(databasePath, sql);
    return values.empty() ? std::string("<none>") : values.front();
}

/**
 * Extract the single instance embedded in pf_service_query.schema.json.
 * Reading it from the file is the point: if the contract and the handler ever
 * drift apart, this test fails rather than the other track discovering it.
 */
std::string schemaEmbeddedExample()
{
    const std::string path = sourceDirectory() + "/pf_service_query.schema.json";
    std::ifstream input(path, std::ios::binary);
    assert(input && "pf_service_query.schema.json must be readable");
    std::stringstream buffer;
    buffer << input.rdbuf();
    const std::string schema = buffer.str();

    const std::size_t examples = schema.find("\"examples\"");
    assert(examples != std::string::npos && "the schema must embed an example");
    const std::size_t open = schema.find('{', examples);
    assert(open != std::string::npos);

    std::size_t depth = 0;
    for (std::size_t i = open; i < schema.size(); ++i)
    {
        if (schema[i] == '{')
        {
            ++depth;
        }
        else if (schema[i] == '}')
        {
            if (--depth == 0)
            {
                return schema.substr(open, i - open + 1);
            }
        }
    }
    assert(false && "the embedded example is not a balanced JSON object");
    return std::string();
}

std::string queryJson(const char* body)
{
    return std::string("{\"schemaVersion\":\"pf.service_query.v1\",") + body + "}";
}

// ---------------------------------------------------------------------------

void testSchemaCreation()
{
    enterSection("schema_creation");
    pf_ServicesRepo repository;

    assert(scalar("pf_ServicesRepo.db",
        "SELECT type FROM sqlite_master WHERE name='PF_SERVICES_V2';") == "table");
    assert(scalar("pf_ServicesRepo.db",
        "SELECT type FROM sqlite_master WHERE name='PF_SERVICES';") == "view");
    assert(scalar("pf_ServicesRepo.db",
        "SELECT name FROM sqlite_master WHERE name='IX_PF_SERVICES_V2_TYPE';")
        == "IX_PF_SERVICES_V2_TYPE");

    // Every column the design calls for is present.
    for (const char* column : {"ID", "TYPE", "NAME", "HOST", "ENDPOINT", "AVAILABLE",
                               "CAPABILITIES", "OPTIONS", "REGISTERED_AT",
                               "LAST_HEARTBEAT", "STATUS"})
    {
        const std::string sql =
            std::string("SELECT COUNT(*) FROM pragma_table_info('PF_SERVICES_V2') WHERE name='")
            + column + "';";
        assert(scalar("pf_ServicesRepo.db", sql.c_str()) == "1");
    }
}

void testLegacyMigration()
{
    enterSection("legacy_migration");

    // A database that predates the widened schema, in the file the repository
    // will open. The repository constructor deletes it, so the migration is
    // driven directly here -- which is also the honest shape of the thing:
    // under delete-on-start the migration cannot fire in production at all.
    createLegacyDatabase("migrate.db");

    sqlite3* database = nullptr;
    assert(sqlite3_open("migrate.db", &database) == SQLITE_OK);
    std::string error;
    assert(pf_RegistryQueryHandler::ensureSchema(database, error));
    sqlite3_close(database);

    assert(scalar("migrate.db", "SELECT COUNT(*) FROM PF_SERVICES_V2;") == "5");
    assert(scalar("migrate.db", "SELECT TYPE FROM PF_SERVICES_V2 WHERE ID=1038;") == "R");
    assert(scalar("migrate.db", "SELECT STATUS FROM PF_SERVICES_V2 WHERE ID=1038;") == "registered");
    // Migrated rows are stamped in ISO-8601, matching the canonical model.
    assert(scalar("migrate.db",
        "SELECT REGISTERED_AT LIKE '____-__-__T__:__:__.___Z' FROM PF_SERVICES_V2 WHERE ID=1038;")
        == "1");
    // The legacy table's name resolves to the view.
    assert(scalar("migrate.db",
        "SELECT type FROM sqlite_master WHERE name='PF_SERVICES';") == "view");

    // ensureSchema is idempotent, including on a database with no legacy table.
    assert(sqlite3_open("migrate.db", &database) == SQLITE_OK);
    assert(pf_RegistryQueryHandler::ensureSchema(database, error));
    sqlite3_close(database);
    assert(scalar("migrate.db", "SELECT COUNT(*) FROM PF_SERVICES_V2;") == "5");
}

void testFullPayloadRoundTrip()
{
    enterSection("full_payload");
    pf_ServicesRepo repository;

    pf_Service service;
    service.setId(10058);
    service.setType("S");
    service.setAvailability(true);
    service.setName("subprob-one");
    service.setHost("node-a");
    service.setEndpoint("iiop://localhost:4321");
    service.addServiceOption("u_capabilities", "zimpl, symphony");
    service.addServiceOption("u_region", "west");
    service.addServiceOption("u_rack", "7");
    repository.addService(&service);

    assert(scalar("pf_ServicesRepo.db", "SELECT TYPE FROM PF_SERVICES_V2 WHERE ID=10058;") == "S");
    assert(scalar("pf_ServicesRepo.db", "SELECT NAME FROM PF_SERVICES_V2 WHERE ID=10058;") == "subprob-one");
    assert(scalar("pf_ServicesRepo.db", "SELECT HOST FROM PF_SERVICES_V2 WHERE ID=10058;") == "node-a");
    assert(scalar("pf_ServicesRepo.db", "SELECT ENDPOINT FROM PF_SERVICES_V2 WHERE ID=10058;")
        == "iiop://localhost:4321");
    assert(scalar("pf_ServicesRepo.db", "SELECT AVAILABLE FROM PF_SERVICES_V2 WHERE ID=10058;") == "1");
    assert(scalar("pf_ServicesRepo.db", "SELECT STATUS FROM PF_SERVICES_V2 WHERE ID=10058;") == "registered");

    // u_capabilities becomes the capability array, whitespace trimmed; every
    // other u_* pair becomes an OPTIONS entry with the prefix removed.
    assert(scalar("pf_ServicesRepo.db", "SELECT CAPABILITIES FROM PF_SERVICES_V2 WHERE ID=10058;")
        == "[\"zimpl\",\"symphony\"]");
    assert(scalar("pf_ServicesRepo.db", "SELECT OPTIONS FROM PF_SERVICES_V2 WHERE ID=10058;")
        == "{\"rack\":\"7\",\"region\":\"west\"}");
    assert(scalar("pf_ServicesRepo.db", "SELECT REGISTERED_AT <> '' FROM PF_SERVICES_V2 WHERE ID=10058;") == "1");
}

void testReAddReplacesRow()
{
    enterSection("duplicate_id");
    pf_ServicesRepo repository;

    registerService(repository, 4242, "S", true, "first-host");
    registerService(repository, 4242, "S", true, "second-host");

    assert(scalar("pf_ServicesRepo.db", "SELECT COUNT(*) FROM PF_SERVICES_V2 WHERE ID=4242;") == "1");
    // The re-ADD REPLACES the row -- every column from the new ADD, the old
    // host overwritten -- rather than being ignored as a duplicate.
    assert(scalar("pf_ServicesRepo.db", "SELECT HOST FROM PF_SERVICES_V2 WHERE ID=4242;") == "second-host");
}

// addService() REPORTS WHETHER A ROW IS INSERTED.
//
// The Register service acknowledges a registration with one stdout record
// (pf_RegistrationAck.h), and the acknowledgement must mean "a row exists" --
// so it is emitted on the return value of this call and on nothing else. A
// `void` call that returned silently on an open failure, on a duplicate and
// on an insert failure alike could not carry the fact.
//
// Both halves are asserted here because both are what the acknowledgement
// promises: the FIRST add inserts and says so, and the identical SECOND add
// REPLACES the row and says so, with the replacement flag set -- see
// testReAddReplacesRow above for the row-level half of the same fact.
void testAddServiceReportsInsertion()
{
    enterSection("add_reports_insertion");
    pf_ServicesRepo repository;

    pf_Service service;
    service.setId(4243);
    service.setType("S");
    service.setAvailability(true);
    service.setHost("first-host");
    service.setEndpoint("first-endpoint");

    assert(repository.addService(&service) == true);

    // The same service again replaces its row and is
    // acknowledged as a replacement -- a restart in place, or the answer to a
    // re-announcement request, cannot be told from a duplicate by its content.
    bool replaced = false;
    assert(repository.addService(&service, &replaced) == true);
    assert(replaced);

    assert(scalar("pf_ServicesRepo.db", "SELECT COUNT(*) FROM PF_SERVICES_V2 WHERE ID=4243;") == "1");

    // A null service is never insertable and says so rather than returning
    // silently.
    assert(repository.addService(nullptr) == false);
}

void testHeartbeatUpdateAndRemove()
{
    enterSection("mutations");
    pf_ServicesRepo repository;

    registerService(repository, 10058, "S", true, "node-a");
    assert(scalar("pf_ServicesRepo.db", "SELECT STATUS FROM PF_SERVICES_V2 WHERE ID=10058;") == "registered");

    // Heartbeat promotes registered -> active.
    repository.heartbeatService(10058);
    assert(scalar("pf_ServicesRepo.db", "SELECT STATUS FROM PF_SERVICES_V2 WHERE ID=10058;") == "active");
    assert(scalar("pf_ServicesRepo.db", "SELECT LAST_HEARTBEAT <> '' FROM PF_SERVICES_V2 WHERE ID=10058;") == "1");

    // A deactivated service is never resurrected by a heartbeat.
    repository.setServiceStatus(10058, "deactivated");
    repository.heartbeatService(10058);
    assert(scalar("pf_ServicesRepo.db", "SELECT STATUS FROM PF_SERVICES_V2 WHERE ID=10058;") == "deactivated");
    // ... and while deactivated it is invisible to the frozen queries.
    assert(queryColumnZero("pf_ServicesRepo.db", FROZEN_QUERY_S).empty());
    repository.setServiceStatus(10058, "active");

    // UPDATE applies the whole payload, unlike a duplicate ADD.
    pf_Service updated;
    updated.setId(10058);
    updated.setType("S");
    updated.setAvailability(false);
    updated.setHost("node-b");
    repository.modifyService(&updated);
    assert(scalar("pf_ServicesRepo.db", "SELECT HOST FROM PF_SERVICES_V2 WHERE ID=10058;") == "node-b");
    assert(scalar("pf_ServicesRepo.db", "SELECT AVAILABLE FROM PF_SERVICES_V2 WHERE ID=10058;") == "0");

    // REMOVE addressed by ID, which the pre-change branch could not do at all.
    repository.deleteService(10058ULL);
    assert(scalar("pf_ServicesRepo.db", "SELECT COUNT(*) FROM PF_SERVICES_V2 WHERE ID=10058;") == "0");

    // Removing an unregistered ID is a no-op, not a failure or a crash.
    repository.deleteService(999999ULL);
    // The null-pointer paths must not dereference.
    repository.deleteService(static_cast<pf_Service*>(nullptr));
    repository.modifyService(nullptr);
    repository.addService(nullptr);
}

void testFrozenQueryCompatibility()
{
    enterSection("frozen_queries");

    // The pre-change world, reproduced exactly.
    createLegacyDatabase("legacy.db");

    // The post-change world, same five services registered in the same order.
    pf_ServicesRepo repository;
    registerService(repository, 1025, "O");
    registerService(repository, 1038, "R");
    registerService(repository, 10058, "S");
    registerService(repository, 10048, "S");
    registerService(repository, 10038, "S");

    // (a) The frozen statements still resolve, and return the same ROW SET.
    for (const char* sql : {FROZEN_QUERY_O, FROZEN_QUERY_R, FROZEN_QUERY_S})
    {
        std::vector<std::string> before = queryColumnZero("legacy.db", sql);
        std::vector<std::string> after = queryColumnZero("pf_ServicesRepo.db", sql);
        assert(!after.empty());
        std::sort(before.begin(), before.end());
        std::sort(after.begin(), after.end());
        assert(before == after);
    }

    // (b) The single-row shapes are identical in order as well as content.
    assert(queryColumnZero("legacy.db", FROZEN_QUERY_O)
        == queryColumnZero("pf_ServicesRepo.db", FROZEN_QUERY_O));
    assert(queryColumnZero("legacy.db", FROZEN_QUERY_R)
        == queryColumnZero("pf_ServicesRepo.db", FROZEN_QUERY_R));

    // (c) The three-row shape returns the same services in a DIFFERENT order,
    //     asserted explicitly so the change is visible rather than incidental.
    //     A TEXT ID would make rowid a separate insertion counter; V2 ID
    //     is INTEGER PRIMARY KEY and therefore is the rowid, so rows come back
    //     by ascending ID. Nothing may depend on an insertion order: it is a DDS
    //     registration race read through an unordered_multimap.
    const std::vector<std::string> legacyOrder = queryColumnZero("legacy.db", FROZEN_QUERY_S);
    const std::vector<std::string> currentOrder = queryColumnZero("pf_ServicesRepo.db", FROZEN_QUERY_S);
    assert((legacyOrder == std::vector<std::string>{"10058", "10048", "10038"}));
    assert((currentOrder == std::vector<std::string>{"10038", "10048", "10058"}));

    // (d) End to end through the real reply path the listener uses.
    const std::vector<std::string> queries = {FROZEN_QUERY_O, FROZEN_QUERY_R, FROZEN_QUERY_S};
    const std::vector<std::string> names =
        {"My OverallProblem Service", "My RMP Service", "My Subprob Services"};
    const auto resolved = repository.retrieveServices(queries, names);
    assert((sortedIdsFor(resolved, "My OverallProblem Service") == std::vector<unsigned long long>{1025}));
    assert((sortedIdsFor(resolved, "My RMP Service") == std::vector<unsigned long long>{1038}));
    assert((sortedIdsFor(resolved, "My Subprob Services")
        == std::vector<unsigned long long>{10038, 10048, 10058}));
}

void testStructuredQueries()
{
    enterSection("structured_queries");
    pf_ServicesRepo repository;

    registerService(repository, 10038, "S", true,  "node-a", "", "zimpl,symphony");
    registerService(repository, 10048, "S", true,  "node-b", "", "zimpl,symphony");
    registerService(repository, 10058, "S", true,  "node-c", "", "zimpl");
    registerService(repository, 10068, "S", false, "node-d", "", "zimpl,symphony");
    registerService(repository, 1038,  "R", true,  "node-e", "", "dip");

    const std::string name = "My Subprob Services";
    auto run = [&](const std::string& json) {
        return repository.retrieveServicesByQuery({json}, {name});
    };

    // Happy path, and count acting as the limit.
    assert(sortedIdsFor(run(queryJson(R"("type":"S","count":3)")), name).size() == 3U);
    assert(sortedIdsFor(run(queryJson(R"("type":"S","count":1)")), name).size() == 1U);

    // availableOnly, both ways.
    assert(sortedIdsFor(run(queryJson(R"("type":"S","count":9,"availableOnly":true)")), name).size() == 3U);
    assert(sortedIdsFor(run(queryJson(R"("type":"S","count":9,"availableOnly":false)")), name).size() == 4U);

    // Capability filter.
    assert((sortedIdsFor(run(queryJson(R"("type":"S","count":9,"requireCapabilities":["symphony"])")), name)
        == std::vector<unsigned long long>{10038, 10048}));
    assert(sortedIdsFor(run(queryJson(R"("type":"S","count":9,"requireCapabilities":["zimpl","symphony"])")), name).size() == 2U);
    assert(sortedIdsFor(run(queryJson(R"("type":"S","count":9,"requireCapabilities":["nonesuch"])")), name).empty());

    // A short result is success, matching the legacy path: the requester
    // decides whether a shortfall matters.
    assert(sortedIdsFor(run(queryJson(R"("type":"S","count":99)")), name).size() == 3U);
    assert(sortedIdsFor(run(queryJson(R"("type":"O","count":1)")), name).empty());

    // The deprecated rf.* schema version is accepted as an alias.
    assert(sortedIdsFor(
        run(R"({"schemaVersion":"rf.service_query.v1","type":"S","count":1})"), name).size() == 1U);

    // Rejections. Each returns no services for that name.
    const std::vector<std::string> rejected = {
        "{ not json",
        queryJson(R"("type":"S","count":1,"typo":true)"),
        R"({"schemaVersion":"pf.service_query.v2","type":"S","count":1})",
        R"({"type":"S","count":1})",
        queryJson(R"("type":"S'; DROP TABLE PF_SERVICES_V2;--","count":1)"),
        queryJson(R"("type":"S","count":1,"requireCapabilities":["a'; DROP TABLE PF_SERVICES_V2;--"])"),
        queryJson(R"("type":"S","count":0)"),
        queryJson(R"("type":"S","count":1025)"),
        queryJson(R"("type":"S","count":1,"selection":"least_loaded")")
    };
    for (const std::string& json : rejected)
    {
        assert(sortedIdsFor(run(json), name).empty());
    }

    // Nothing above reached SQL: the table and every row survived.
    assert(scalar("pf_ServicesRepo.db", "SELECT COUNT(*) FROM PF_SERVICES_V2;") == "5");
    assert(sortedIdsFor(run(queryJson(R"("type":"S","count":9)")), name).size() == 3U);
}

/**
 * Freshness filtering.
 *
 * availableOnly means AVAILABLE and not-deactivated and FRESH, where fresh
 * is "LAST_HEARTBEAT within PF_LIVENESS_WINDOW_SECONDS". Without the
 * freshness half a dead-but-registered service would be indistinguishable
 * from a live one.
 *
 * LAST_HEARTBEAT values are pre-seeded directly in the test database rather
 * than produced by waiting: the window's default is 30 s, and a test that
 * proved staleness by sleeping for 30 s would be a test nobody runs. Seeding
 * also lets the boundary be placed exactly, which a sleep cannot do.
 */
void testLivenessFreshness()
{
    enterSection("liveness_freshness");
    pf_ServicesRepo repository;

    registerService(repository, 10038, "S", true, "node-a", "", "zimpl");
    registerService(repository, 10048, "S", true, "node-b", "", "zimpl");
    registerService(repository, 10058, "S", true, "node-c", "", "zimpl");

    const std::string name = "My Subprob Services";
    auto run = [&](const std::string& json) {
        return repository.retrieveServicesByQuery({json}, {name});
    };

    // The window in force for this test. Set before the first query in this
    // process reaches livenessWindowSeconds(), which caches on first use.
    const long window = pf_RegistryQueryHandler::livenessWindowSeconds();
    assert(window >= 5L);

    // Registration writes LAST_HEARTBEAT = the current time, so all three start fresh. This
    // is the property the constellation depends on at startup: a service is
    // discoverable the moment it registers, without waiting for a heartbeat.
    assert((sortedIdsFor(run(queryJson(R"("type":"S","count":9,"availableOnly":true)")), name)
        == std::vector<unsigned long long>{10038, 10048, 10058}));

    // Seed one row stale, one exactly ON the window edge, and leave one fresh.
    //
    // The edge row is placed at exactly -window seconds. The predicate is
    // LAST_HEARTBEAT >= the current time - window, i.e. inclusive, so the edge row is
    // INCLUDED -- but the current time advances between the seeding statement and the
    // query, so an exactly-edge row would drift out within milliseconds. The
    // edge is therefore seeded a whole second inside the window and a second
    // row a whole second outside it, which pins the boundary from both sides
    // without depending on how fast the test runs.
    auto seedHeartbeat = [](unsigned long long id, const char* modifier) {
        sqlite3* database = nullptr;
        assert(sqlite3_open("pf_ServicesRepo.db", &database) == SQLITE_OK);
        const std::string sql =
            "UPDATE PF_SERVICES_V2"
            "   SET LAST_HEARTBEAT = strftime('%Y-%m-%dT%H:%M:%fZ','now','" + std::string(modifier) + "')"
            " WHERE ID = " + std::to_string(id) + ";";
        char* error = nullptr;
        assert(sqlite3_exec(database, sql.c_str(), nullptr, nullptr, &error) == SQLITE_OK);
        sqlite3_free(error);
        sqlite3_close(database);
    };

    const std::string justInside = "-" + std::to_string(window - 1) + " seconds";
    const std::string justOutside = "-" + std::to_string(window + 1) + " seconds";

    seedHeartbeat(10038, justInside.c_str());   // inside the window by 1 s
    seedHeartbeat(10048, justOutside.c_str());  // outside the window by 1 s
    // 10058 keeps its registration-time heartbeat and stays plainly fresh.

    // Fresh rows are returned; the stale row is excluded.
    (void)pf_RegistryQueryHandler::takeLivenessExclusions();
    assert((sortedIdsFor(run(queryJson(R"("type":"S","count":9,"availableOnly":true)")), name)
        == std::vector<unsigned long long>{10038, 10058}));

    // The short query above recorded whom its
    // freshness predicate left out -- the stale row alone, its age past the
    // window -- and the take empties the list. The answer is unchanged.
    {
        const std::vector<pf_RegistryQueryHandler::LivenessExclusion> taken =
            pf_RegistryQueryHandler::takeLivenessExclusions();
        assert(taken.size() == 1U);
        assert(taken[0].serviceType == "S" && taken[0].requested == 9U && taken[0].granted == 2U);
        assert((taken[0].excludedIds == std::vector<unsigned long long>{10048}));
        assert(taken[0].windowSeconds == window && taken[0].oldestAgeMs >= window * 1000LL);
        assert(pf_RegistryQueryHandler::takeLivenessExclusions().empty());
        const std::string detail = pf_RegistryQueryHandler::livenessExclusionDetail(taken[0], 1012ULL, "abcd");
        assert(detail.find("requester=1012; request_id=abcd; service_type=S; requested=9; granted=2; excluded=1; "
                           "excluded_service_ids=10048; window_seconds=") == 0U);
        pf_RegistryQueryHandler::LivenessExclusion many = taken[0];
        many.excludedIds.clear();
        for (unsigned long long id = 1U; id <= 18U; ++id) many.excludedIds.push_back(id);
        assert(pf_RegistryQueryHandler::livenessExclusionDetail(many, 1ULL, "").find(
                   "request_id=-;") != std::string::npos);
        assert(pf_RegistryQueryHandler::livenessExclusionDetail(many, 1ULL, "").find(
                   "excluded_service_ids=1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,+2;") != std::string::npos);
        // A query that left nothing out records nothing, and a report with
        // nothing recorded writes no option.
        (void)run(queryJson(R"("type":"S","count":2,"availableOnly":true)"));
        assert(pf_RegistryQueryHandler::reportLivenessExclusions(1ULL, "x").empty());
    }

    // availableOnly=false returns rows REGARDLESS of freshness. This is what
    // makes an operator able to see a service that has died, rather than having
    // it silently vanish from every view.
    assert((sortedIdsFor(run(queryJson(R"("type":"S","count":9,"availableOnly":false)")), name)
        == std::vector<unsigned long long>{10038, 10048, 10058}));

    // A heartbeat brings the stale service straight back, and promotes it from
    // 'registered' to 'active' on the way.
    repository.heartbeatService(10048);
    assert((sortedIdsFor(run(queryJson(R"("type":"S","count":9,"availableOnly":true)")), name)
        == std::vector<unsigned long long>{10038, 10048, 10058}));
    assert(scalar("pf_ServicesRepo.db", "SELECT STATUS FROM PF_SERVICES_V2 WHERE ID = 10048;")
        == "active");

    // A deactivated service is excluded by availableOnly even while fresh: the
    // status test is the operator's kill switch and freshness cannot override
    // it. A heartbeat does not resurrect it either.
    {
        sqlite3* database = nullptr;
        assert(sqlite3_open("pf_ServicesRepo.db", &database) == SQLITE_OK);
        std::string error;
        assert(pf_RegistryQueryHandler::setStatus(database, 10058, "deactivated", error));
        sqlite3_close(database);
    }
    repository.heartbeatService(10058);
    assert((sortedIdsFor(run(queryJson(R"("type":"S","count":9,"availableOnly":true)")), name)
        == std::vector<unsigned long long>{10038, 10048}));
    assert(scalar("pf_ServicesRepo.db", "SELECT STATUS FROM PF_SERVICES_V2 WHERE ID = 10058;")
        == "deactivated");
}

void testSelectionSemantics()
{
    enterSection("selection");
    sqlite3* database = nullptr;
    assert(sqlite3_open("pf_ServicesRepo.db", &database) == SQLITE_OK);
    std::string error;
    assert(pf_RegistryQueryHandler::ensureSchema(database, error));

    // Distinct registration stamps, oldest first.
    for (unsigned long long id : {10038ULL, 10048ULL, 10058ULL})
    {
        pf_ServiceRecord record;
        record.id = id;
        record.type = "S";
        assert(pf_RegistryQueryHandler::insertService(database, record, error));
    }

    std::vector<pf_ServiceRecord> out;
    assert(pf_RegistryQueryHandler::handleQuery(database,
        R"({"schemaVersion":"pf.service_query.v1","type":"S","count":1,"selection":"newest"})",
        out, error));
    assert(out.size() == 1U && out.front().id == 10058ULL);

    // 'any' promises no order, so only membership is asserted.
    assert(pf_RegistryQueryHandler::handleQuery(database,
        R"({"schemaVersion":"pf.service_query.v1","type":"S","count":3,"selection":"any"})",
        out, error));
    assert(out.size() == 3U);

    sqlite3_close(database);
}

void testUnrepresentableIdRejected()
{
    enterSection("id_width");
    pf_ServicesRepo repository;

    // Service IDs are unsigned 64-bit on the wire but the ID column is a signed
    // SQLite INTEGER. A value above INT64_MAX must be refused, not wrapped: a
    // negative ID would render as "-92233...", which strtoull() silently
    // accepts and wraps into a different, very large ID.
    registerService(repository, 18446744073709551615ULL, "S");
    assert(scalar("pf_ServicesRepo.db", "SELECT COUNT(*) FROM PF_SERVICES_V2;") == "0");
    assert(scalar("pf_ServicesRepo.db", "SELECT COUNT(*) FROM PF_SERVICES_V2 WHERE ID < 0;") == "0");

    // The largest representable ID is accepted.
    registerService(repository, 9223372036854775807ULL, "S");
    assert(scalar("pf_ServicesRepo.db", "SELECT COUNT(*) FROM PF_SERVICES_V2;") == "1");
}

void testSchemaContractExample()
{
    enterSection("schema_contract");

    // The contract file and the handler must agree. Reading the example from
    // the file means this fails if either side drifts.
    const std::string example = schemaEmbeddedExample();

    pf_ServiceQuery parsed;
    std::string error;
    assert(pf_RegistryQueryHandler::parseQuery(example, parsed, error));

    assert(parsed.schemaVersion == pf_RegistryQueryHandler::QuerySchemaVersion);
    assert(parsed.type == "S");
    assert(parsed.count == 3U);
    assert(parsed.availableOnly);
    assert(parsed.selection == pf_RegistryQueryHandler::SelectionAny);
    assert(parsed.name == "My Subprob Services");
    assert((parsed.requireCapabilities == std::vector<std::string>{"zimpl", "symphony"}));
}

} // namespace

// THE HEARTBEAT AND THE WINDOW, CHECKED TOGETHER.
// The one pure rule (a window under three heartbeats is too short) and the
// silent environment read both sides use; the defaults (10 and 30) and the
// liveness lane's values (1 and 5) warn of nothing.
void testHeartbeatWindowRule()
{
    assert(!pfHeartbeatWindowTooShort(10L, 30L));   // the defaults: exactly three
    assert(!pfHeartbeatWindowTooShort(1L, 5L));     // pf_e2e_liveness-excluded
    assert(pfHeartbeatWindowTooShort(60L, 30L));    // a heartbeat past the window: live services left out
    assert(pfHeartbeatWindowTooShort(11L, 30L));    // one second over
    assert(!pfHeartbeatWindowTooShort(300L, 3600L));

    ::setenv("PF_HYGIENE1_SECONDS", "60", 1);
    assert(pfEnvironmentSeconds("PF_HYGIENE1_SECONDS", 10L, 1L, 300L) == 60L);
    ::setenv("PF_HYGIENE1_SECONDS", "0", 1);
    assert(pfEnvironmentSeconds("PF_HYGIENE1_SECONDS", 10L, 1L, 300L) == 1L);      // clamped up
    ::setenv("PF_HYGIENE1_SECONDS", "9999", 1);
    assert(pfEnvironmentSeconds("PF_HYGIENE1_SECONDS", 10L, 1L, 300L) == 300L);    // clamped down
    ::setenv("PF_HYGIENE1_SECONDS", "abc", 1);
    assert(pfEnvironmentSeconds("PF_HYGIENE1_SECONDS", 10L, 1L, 300L) == 10L);     // not a number
    ::unsetenv("PF_HYGIENE1_SECONDS");
    assert(pfEnvironmentSeconds("PF_HYGIENE1_SECONDS", 30L, 5L, 3600L) == 30L);    // unset
    std::cout << "  heartbeat/window rule: defaults and the liveness lane quiet, 60/30 too short\n";
}

int main()
{
    std::error_code ignored;
    g_TestRoot = fs::temp_directory_path()
        / ("pf_regdb_tests_" + std::to_string(static_cast<long long>(::getpid())));
    fs::remove_all(g_TestRoot, ignored);
    fs::create_directories(g_TestRoot);

    testSchemaCreation();
    testLegacyMigration();
    testFullPayloadRoundTrip();
    testReAddReplacesRow();
    testAddServiceReportsInsertion();
    testHeartbeatUpdateAndRemove();
    testFrozenQueryCompatibility();
    testStructuredQueries();
    testLivenessFreshness();
    testSelectionSemantics();
    testUnrepresentableIdRejected();
    testSchemaContractExample();
    testHeartbeatWindowRule();

    fs::current_path(fs::temp_directory_path());
    fs::remove_all(g_TestRoot, ignored);

    std::cout << "pf_ServicesRepo schema and structured-query tests passed\n";
    return 0;
}
