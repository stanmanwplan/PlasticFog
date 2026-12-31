//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_DeploymentSubmitsItsOwnServices_Tests.cpp -- what a deployment's placement for its spawned services asks of the
// Register, asked of a registry database: a live service of the same type that another deployment registered is never
// in the answer, and a frozen service of this deployment is left out and named by the liveness window, as the
// submission's shortfall report names it (exit 8, `excluded=<id>@<host>:<age_ms>`). The request is the one the query
// contract (pf_service_query.schema.json) states for the placement written: its type and count for a query, and for an
// explicit placement its type, its service ids and their number.
//   pf_DeploymentSubmitsItsOwnServices_Tests
#include "pf_Conductor_DeployPlan.h"
#include "pf_Json.h"
#include "pf_RegistryQueryHandler.h"

#include <sqlite3.h>
#include <stdlib.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

namespace
{
int g_checks = 0;
int g_failures = 0;

void check(bool condition, const std::string& what)
{
    ++g_checks;
    if (!condition) ++g_failures;
    std::cout << (condition ? "PASS: " : "FAIL: ") << what << "\n";
}

bool registerService(sqlite3* database, unsigned long long id, const std::string& host)
{
    pf_ServiceRecord record;
    record.id = id;
    record.type = "S";
    record.host = host;
    record.endpoint = "tcp://" + host + ":12540";
    std::string error;
    const bool ok = pf_RegistryQueryHandler::insertService(database, record, error);
    if (!ok) std::cout << "insertService " << id << ": " << error << "\n";
    return ok;
}

// The request a submission sends for one placement of the priceSubproblem role (registry type S).
std::string requestFor(const pf_JsonValue& placement)
{
    pf_JsonValue document = pf_JsonValue::object();
    document["schemaVersion"] = std::string("pf.service_query.v1");
    document["name"] = std::string("leaf/priceSubproblem");
    document["availableOnly"] = true;
    if (const pf_JsonValue* query = placement.find("query"))
    {
        std::string type = "S";
        std::uint64_t count = 0U;
        if (const pf_JsonValue* value = query->find("type")) value->tryGetString(type);
        if (const pf_JsonValue* value = query->find("count")) value->tryGetUInt64(count);
        document["type"] = type;
        document["count"] = count;
    }
    else if (const pf_JsonValue* explicitBlock = placement.find("explicit"))
    {
        const pf_JsonValue* ids = explicitBlock->find("serviceIds");
        document["type"] = std::string("S");
        document["count"] = static_cast<std::uint64_t>(ids != nullptr && ids->isArray() ? ids->asArray().size() : 0U);
        if (ids != nullptr) document["serviceIds"] = *ids;
    }
    return document.dump(-1);
}

pf_DeployAction spawnOf(const std::string& instance, std::uint64_t id)
{
    pf_DeployAction action;
    action.action = pf_DeployActionKind::Spawn;
    action.instance = instance;
    action.binary = "pf_SubService";
    action.serviceRole = "priceSubproblem";
    action.binding = "leaf/priceSubproblem";
    action.stageServiceId = id;
    return action;
}
} // namespace

int main()
{
    namespace fs = std::filesystem;
    char pattern[] = "/tmp/pf-deploy-own-XXXXXX";
    const char* created = ::mkdtemp(pattern);
    if (created == nullptr)
    {
        std::cout << "FAIL: no scratch directory\n";
        return 1;
    }
    const fs::path root(created);
    sqlite3* database = nullptr;
    if (sqlite3_open((root / "pf_ServicesRepo.db").string().c_str(), &database) != SQLITE_OK)
    {
        std::cout << "FAIL: the registry database could not be opened\n";
        return 1;
    }
    std::string error;
    check(pf_RegistryQueryHandler::ensureSchema(database, error), "the registry schema is created");

    // Another deployment's live leaf, registered first and with the lowest id; this deployment's three spawned leaves,
    // the third frozen: its last heartbeat two hours old, beyond any liveness window (at most 3600 s).
    const bool rows = registerService(database, 10048ULL, "otherhost") && registerService(database, 10058ULL, "thishost")
        && registerService(database, 10068ULL, "thishost") && registerService(database, 10078ULL, "thishost");
    check(rows, "four leaves are registered");
    check(sqlite3_exec(database,
                       "UPDATE PF_SERVICES_V2 SET LAST_HEARTBEAT = strftime('%Y-%m-%dT%H:%M:%fZ','now','-7200 seconds')"
                       " WHERE ID = 10078;",
                       nullptr, nullptr, nullptr) == SQLITE_OK,
          "the third leaf of this deployment is frozen (its heartbeat two hours old)");

    const pf_DeployAction sub1 = spawnOf("sub1", 10058ULL);
    const pf_DeployAction sub2 = spawnOf("sub2", 10068ULL);
    const pf_DeployAction sub3 = spawnOf("sub3", 10078ULL);
    pf_JsonValue placement = pf_JsonValue::object();
    const bool rewritten = pf_DeployPlacementFor({&sub1, &sub2, &sub3}, placement);
    const std::string request = requestFor(placement);
    std::cout << "placement " << placement.dump(-1) << "\nrequest " << request << "\n";
    check(rewritten, "the deployment writes a placement for its three spawned leaves");

    (void)pf_RegistryQueryHandler::takeLivenessExclusions();
    std::vector<pf_ServiceRecord> answer;
    const bool answered = pf_RegistryQueryHandler::handleQuery(database, request, answer, error);
    const std::vector<pf_RegistryQueryHandler::LivenessExclusion> exclusions =
        pf_RegistryQueryHandler::takeLivenessExclusions();
    std::cout << "answered " << answered << " (" << error << ") ids";
    bool foreign = false;
    std::vector<unsigned long long> answerIds;
    for (const pf_ServiceRecord& record : answer)
    {
        std::cout << " " << record.id;
        answerIds.push_back(record.id);
        if (record.id == 10048ULL) foreign = true;
    }
    std::sort(answerIds.begin(), answerIds.end());
    std::cout << "\nexclusions " << exclusions.size();
    for (const pf_RegistryQueryHandler::LivenessExclusion& exclusion : exclusions)
    {
        for (std::size_t i = 0; i < exclusion.excludedIds.size(); ++i)
        {
            std::cout << " " << exclusion.excludedIds[i] << "@"
                      << (i < exclusion.excludedHosts.size() ? exclusion.excludedHosts[i] : std::string("?"));
        }
    }
    std::cout << "\n";

    check(answered, "the Register answers the request the placement makes");
    check(!foreign, "the answer holds no service of another deployment (10048 is not in it)");
    check(answerIds == std::vector<unsigned long long>({10058ULL, 10068ULL}),
          "the answer holds this deployment's two live leaves, 10058 and 10068");
    check(exclusions.size() == 1U && exclusions.front().excludedIds == std::vector<unsigned long long>({10078ULL})
              && exclusions.front().excludedHosts == std::vector<std::string>({"thishost"}),
          "the frozen leaf of this deployment is left out and named, 10078 on thishost, for the shortfall's report");

    // The Register's reading of a by-id request: accepted with its ids, and refused when they cannot name services.
    pf_ServiceQuery parsed;
    check(pf_RegistryQueryHandler::parseQuery(
              "{\"schemaVersion\":\"pf.service_query.v1\",\"type\":\"S\",\"count\":2,\"serviceIds\":[10058,10068]}",
              parsed, error),
          "a request that names its services is accepted");
    const char* const refused[] = {
        "{\"schemaVersion\":\"pf.service_query.v1\",\"type\":\"S\",\"count\":1,\"serviceIds\":[]}",
        "{\"schemaVersion\":\"pf.service_query.v1\",\"type\":\"S\",\"count\":1,\"serviceIds\":[0]}",
        "{\"schemaVersion\":\"pf.service_query.v1\",\"type\":\"S\",\"count\":2,\"serviceIds\":[10058,10058]}",
        "{\"schemaVersion\":\"pf.service_query.v1\",\"type\":\"S\",\"count\":2,\"serviceIds\":[10058]}",
        "{\"schemaVersion\":\"pf.service_query.v1\",\"type\":\"S\",\"count\":1,\"serviceIds\":[\"10058\"]}",
        "{\"schemaVersion\":\"pf.service_query.v1\",\"type\":\"S\",\"count\":1,\"serviceIds\":[9223372036854775808]}"};
    int refusals = 0;
    for (const char* text : refused)
    {
        pf_ServiceQuery ignored;
        std::string why;
        if (!pf_RegistryQueryHandler::parseQuery(text, ignored, why)) ++refusals;
        std::cout << "refused? " << text << " -> " << why << "\n";
    }
    check(refusals == 6, "an empty list, a zero id, a repeated id, a count other than the ids' number, a string id "
                         "and an id beyond the registry's range are each refused");

    // An authored query keeps its meaning: any two live leaves of the type.
    std::vector<pf_ServiceRecord> anyTwo;
    const bool queried = pf_RegistryQueryHandler::handleQuery(
        database, "{\"schemaVersion\":\"pf.service_query.v1\",\"type\":\"S\",\"count\":2,\"availableOnly\":true}", anyTwo,
        error);
    bool anyTwoLive = queried && anyTwo.size() == 2U;
    for (const pf_ServiceRecord& record : anyTwo) anyTwoLive = anyTwoLive && record.id != 10078ULL;
    check(anyTwoLive, "a query that names no service still returns any two live leaves of its type");

    sqlite3_close(database);
    std::error_code ignored;
    fs::remove_all(root, ignored);
    std::cout << g_checks << " checks, " << g_failures << " failed\n";
    return g_failures == 0 ? 0 : 1;
}
