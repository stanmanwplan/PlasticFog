//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_JsonOutputOwnership_Tests.cpp -- an atomic JSON write uses a temporary sibling it creates exclusively: a sibling it does not own is never truncated,
// and the target keeps its prior content when the write cannot complete.
#include "pf_Json.h"
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>
#include <unistd.h>

static std::string pf_Read(const std::string& pf_Path)
{
    std::ifstream pf_In(pf_Path, std::ios::binary);
    std::ostringstream pf_Text;
    pf_Text << pf_In.rdbuf();
    return pf_Text.str();
}

int main()
{
    char pf_Directory[] = "/tmp/pf-p19-output-XXXXXX";
    if (::mkdtemp(pf_Directory) == nullptr) return 2;
    const std::string pf_Target = std::string(pf_Directory) + "/result.json";
    std::ostringstream pf_Name;
    pf_Name << pf_Target << ".tmp." << std::dec << static_cast<long>(::getpid()) << "." << std::hex
            << std::hash<std::thread::id>{}(std::this_thread::get_id()) << ".1";
    const std::string pf_Temporary = pf_Name.str();
    { std::ofstream pf_Out(pf_Target); pf_Out << "{\"old\":1}\n"; }
    { std::ofstream pf_Out(pf_Temporary); pf_Out << "OTHER-WRITE\n"; }
    pf_JsonValue pf_Document = pf_JsonValue::object();
    pf_Document["new"] = 1;
    const bool pf_Written = static_cast<bool>(pf_Json::writeFile(pf_Target, pf_Document));
    const bool pf_TargetKept = pf_Read(pf_Target) == "{\"old\":1}\n";
    const bool pf_TemporaryKept = pf_Read(pf_Temporary) == "OTHER-WRITE\n";
    std::cout << "collision: written=" << pf_Written << " target_kept=" << pf_TargetKept
              << " temporary_kept=" << pf_TemporaryKept << '\n';
    const std::string pf_Neighbor = std::string(pf_Directory) + "/neighbor.json";
    const bool pf_NeighborWritten = static_cast<bool>(pf_Json::writeFile(pf_Neighbor, pf_Document));
    pf_JsonValue pf_ReadBack;
    const bool pf_Exact = static_cast<bool>(pf_Json::readFile(pf_Neighbor, pf_ReadBack))
        && pf_ReadBack == pf_Document;
    std::cout << "neighbor: written=" << pf_NeighborWritten << " exact=" << pf_Exact << '\n';
    std::remove(pf_Target.c_str());
    std::remove(pf_Temporary.c_str());
    std::remove(pf_Neighbor.c_str());
    ::rmdir(pf_Directory);
    return !pf_Written && pf_TargetKept && pf_TemporaryKept && pf_NeighborWritten && pf_Exact ? 0 : 1;
}
