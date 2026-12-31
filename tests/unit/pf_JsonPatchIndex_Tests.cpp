//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_JsonPatchIndex_Tests.cpp -- a JSON Patch array index is a number only while it is one: the numeric maximum index is an index past the end, refused,
// never the append token.
#include "pf_Json.h"

#include <iostream>
#include <limits>
#include <string>
#include <vector>

static bool pf_CheckAdd(
    const std::string& pf_Path,
    bool pf_WantedStatus,
    const std::string& pf_WantedDocument)
{
    pf_JsonValue pf_Target;
    if (!pf_Json::parse("{\"a\":[3]}", pf_Target)) return false;
    pf_JsonValue pf_Operation = pf_JsonValue::object();
    pf_Operation["op"] = "add";
    pf_Operation["path"] = pf_Path;
    pf_Operation["value"] = 7;
    pf_JsonValue pf_Patch = pf_JsonValue::array();
    pf_Patch.asArray().push_back(std::move(pf_Operation));
    std::vector<std::string> pf_Changes{"unchanged"};
    const pf_Status pf_Result = pf_Json::applyPatch(pf_Target, pf_Patch, &pf_Changes);
    const bool pf_Ok = static_cast<bool>(pf_Result);
    const std::string pf_ActualDocument = pf_Target.dump(-1);
    const std::vector<std::string> pf_WantedChanges = pf_WantedStatus
        ? std::vector<std::string>{pf_Path}
        : std::vector<std::string>{"unchanged"};
    const bool pf_Matches = pf_Ok == pf_WantedStatus &&
        pf_ActualDocument == pf_WantedDocument &&
        pf_Changes == pf_WantedChanges;
    std::cout << "path=" << pf_Path
              << " status=" << (pf_Ok ? 1 : 0)
              << " target=" << pf_ActualDocument
              << " changed=" << (pf_Changes == pf_WantedChanges ? 1 : 0)
              << " match=" << (pf_Matches ? 1 : 0) << '\n';
    return pf_Matches;
}

int main()
{
    const std::string pf_MaxIndex = "/a/" +
        std::to_string(std::numeric_limits<std::size_t>::max());
    bool pf_Ok = pf_CheckAdd(pf_MaxIndex, false, "{\"a\":[3]}");
    pf_Ok = pf_CheckAdd("/a/-", true, "{\"a\":[3,7]}") && pf_Ok;
    pf_Ok = pf_CheckAdd("/a/1", true, "{\"a\":[3,7]}") && pf_Ok;
    pf_Ok = pf_CheckAdd("/a/2", false, "{\"a\":[3]}") && pf_Ok;
    return pf_Ok ? 0 : 1;
}
