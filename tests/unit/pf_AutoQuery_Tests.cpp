//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_AutoQuery_Tests.cpp -- a discovered auto-query arm is resolved in the submitted document: its authored query copied intact, a direct
// query left as authored.
#include "pf_Conductor_DeployPlan.h"
#include "pf_Json.h"
#include <iostream>

int main()
{
    pf_JsonValue pf_Authored;
    if (!pf_Json::parse(R"({"auto":[{"explicit":{"serviceIds":[17]}},{"query":{"type":"S","count":2,"requireCapabilities":["cpu"],"availableOnly":false,"selection":"newest"}},{"spawn":{"count":2}}]})", pf_Authored)) return 2;
    pf_JsonValue pf_Placement = pf_Authored;
    pf_DeployAction pf_Action;
    pf_Action.action = pf_DeployActionKind::Discover;
    pf_Action.autoArm = 1;
    const bool pf_Resolved = pf_DeployPlacementFor({&pf_Action}, pf_Placement);
    const bool pf_Exact = pf_Placement == pf_Authored.find("auto")->asArray()[1];
    pf_JsonValue pf_Supported;
    if (!pf_Json::parse(R"({"auto":[{"query":{"type":"S","count":1}},{"spawn":{"count":1}}]})", pf_Supported)) return 2;
    const pf_JsonValue pf_SupportedExpected = pf_Supported.find("auto")->asArray()[0];
    pf_DeployAction pf_SupportedAction = pf_Action;
    pf_SupportedAction.autoArm = 0;
    const bool pf_SupportedResolved = pf_DeployPlacementFor({&pf_SupportedAction}, pf_Supported)
        && pf_Supported == pf_SupportedExpected;
    pf_JsonValue pf_Plain = pf_Authored.find("auto")->asArray()[1];
    const pf_JsonValue pf_PlainBefore = pf_Plain;
    const bool pf_PlainKept = !pf_DeployPlacementFor({&pf_Action}, pf_Plain) && pf_Plain == pf_PlainBefore;
    pf_DeployAction pf_First;
    pf_First.action = pf_DeployActionKind::Spawn;
    pf_First.queryType = "S";
    pf_First.queryCount = 1;
    pf_DeployAction pf_Second = pf_First;
    // spawned members are placed by the ids frozen at their startup (merged with the deployment's identity rule): a
    // member with no resolved id leaves the authored placement as it is, members with their staged ids are placed by them
    pf_JsonValue pf_Spawned;
    if (!pf_Json::parse(R"({"spawn":{"count":2}})", pf_Spawned)) return 2;
    const pf_JsonValue pf_SpawnedBefore = pf_Spawned;
    const bool pf_UnresolvedKept = !pf_DeployPlacementFor({&pf_First, &pf_Second}, pf_Spawned) && pf_Spawned == pf_SpawnedBefore;
    pf_First.stageServiceId = 21U;
    pf_Second.stageServiceId = 23U;
    pf_JsonValue pf_WantedSpawned;
    if (!pf_Json::parse(R"({"explicit":{"serviceIds":[21,23]}})", pf_WantedSpawned)) return 2;
    const bool pf_SpawnResolved = pf_DeployPlacementFor({&pf_First, &pf_Second}, pf_Spawned) && pf_Spawned == pf_WantedSpawned;
    const std::int64_t pf_Count = pf_SpawnResolved ? 2 : 0;
    pf_First.stageServiceId = 0U;
    pf_Second.stageServiceId = 0U;
    pf_First.action = pf_DeployActionKind::Attach;
    pf_First.serviceIds = {17};
    pf_Second.action = pf_DeployActionKind::Attach;
    pf_Second.serviceIds = {19};
    pf_JsonValue pf_Attached;
    pf_JsonValue pf_WantedIds;
    if (!pf_Json::parse(R"({"explicit":{"serviceIds":[17,19]}})", pf_WantedIds)) return 2;
    const bool pf_AttachKept = pf_DeployPlacementFor({&pf_First, &pf_Second}, pf_Attached)
        && pf_Attached == pf_WantedIds;
    std::cout << "auto_resolved=" << pf_Resolved << " query_preserved=" << pf_Exact
              << " supported_query_resolved=" << pf_SupportedResolved
              << " direct_query_unchanged=" << pf_PlainKept << " unresolved_spawn_kept=" << pf_UnresolvedKept
              << " spawned_explicit=" << pf_Count
              << " explicit_ids_preserved=" << pf_AttachKept << "\n";
    return pf_Resolved && pf_Exact && pf_SupportedResolved && pf_PlainKept && pf_UnresolvedKept && pf_SpawnResolved
        && pf_Count == 2 && pf_AttachKept ? 0 : 1;
}
