//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_DeployProfile_PersistedTypes_Tests.cpp -- a saved profile whose field has the wrong type is refused by name, never read as the default.
#include "pf_Conductor_DeployProfile.h"

#include <iostream>
#include <string>

int main()
{
    pf_JsonValue pf_base;
    if (!pf_Json::parse(
        "{\"schemaVersion\":\"pf.deploy_profile.v1\",\"name\":\"lan\",\"conductorHost\":\"h\","
        "\"hosts\":{\"h\":{\"address\":\"127.0.0.1\"}}}", pf_base)) return 2;
    struct pf_Case
    {
        const char* pf_container;
        const char* pf_key;
    };
    const pf_Case pf_cases[] = {
        {"top", "defaultHost"}, {"top", "onChannelLoss"}, {"infoRepo", "host"},
        {"host", "provider"}, {"host", "ssh"}, {"host", "layoutRoot"},
        {"host", "runRoot"}, {"host", "envScript"}, {"host", "launcher"}
    };
    bool pf_all = true;
    for (const pf_Case& pf_case : pf_cases)
    {
        pf_JsonValue pf_document = pf_base;
        const std::string pf_container = pf_case.pf_container;
        if (pf_container == "top") pf_document[pf_case.pf_key] = false;
        if (pf_container == "host") pf_document["hosts"]["h"][pf_case.pf_key] = false;
        if (pf_container == "infoRepo")
        {
            pf_document["infoRepo"] = pf_JsonValue::object();
            pf_document["infoRepo"]["host"] = false;
        }
        pf_DeployProfile pf_profile;
        std::string pf_error;
        const bool pf_accepted = pf_DeployProfiles::parse(pf_document, "profile.json", pf_profile, pf_error);
        const bool pf_named = pf_error.find(pf_case.pf_key) != std::string::npos &&
            pf_error.find("is not a string") != std::string::npos;
        std::cout << "field=" << pf_container << '/' << pf_case.pf_key
                  << " accepted=" << pf_accepted << " named=" << pf_named << '\n';
        pf_all = pf_all && !pf_accepted && pf_named;
    }
    pf_DeployProfile pf_profile;
    std::string pf_error;
    const bool pf_default = pf_DeployProfiles::parse(pf_base, "profile.json", pf_profile, pf_error);
    pf_all = pf_all && pf_default && pf_profile.onChannelLoss == "keep";
    std::cout << "absent_accepted=" << pf_default << " policy=" << pf_profile.onChannelLoss << '\n';
    pf_base["onChannelLoss"] = "drain";
    const bool pf_explicit = pf_DeployProfiles::parse(pf_base, "profile.json", pf_profile, pf_error);
    std::cout << "drain_accepted=" << pf_explicit << " policy=" << pf_profile.onChannelLoss << '\n';
    return pf_all && pf_explicit && pf_profile.onChannelLoss == "drain" ? 0 : 1;
}
