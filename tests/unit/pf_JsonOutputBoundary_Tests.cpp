//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_JsonOutputBoundary_Tests.cpp -- a JSON output path is written only where it names one regular file: a name holding a NUL is refused, never truncated
// to a different file. Driven by tests/e2e/assert_json_output_boundary.py.
#include "pf_Json.h"

#include <cstdio>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

static std::string pf_ReadRegular(const std::string& pf_Path)
{
    std::ifstream pf_Input(pf_Path, std::ios::binary);
    std::ostringstream pf_Text;
    pf_Text << pf_Input.rdbuf();
    return pf_Text.str();
}

int main(int pf_Argc, char** pf_Argv)
{
    if (pf_Argc != 3) return 2;
    const std::string pf_Mode = pf_Argv[1];
    const std::string pf_Root = pf_Argv[2];
    const std::string pf_Target = pf_Root + "/output.json";
    const std::string pf_Missing = pf_Root + "/missing.json";
    std::string pf_Path = pf_Target;
    if (pf_Mode == "fifo")
    {
        if (::mkfifo(pf_Target.c_str(), 0600) != 0) return 2;
    }
    else if (pf_Mode == "dangling")
    {
        if (::symlink(pf_Missing.c_str(), pf_Target.c_str()) != 0) return 2;
    }
    else if (pf_Mode == "existing" || pf_Mode == "nul")
    {
        std::ofstream pf_Output(pf_Target, std::ios::binary);
        pf_Output << "{\"old\":1}\n";
        pf_Output.close();
        if (!pf_Output) return 2;
        if (pf_Mode == "nul") pf_Path += std::string(1U, '\0') + "suffix";
    }
    else if (pf_Mode != "absent") return 2;

    pf_JsonValue pf_Document = pf_JsonValue::object();
    pf_Document["new"] = 1;
    const bool pf_Written = static_cast<bool>(pf_Json::writeFile(
        pf_Path, pf_Document, pf_Mode == "nul", true));
    struct stat pf_Info{};
    const bool pf_Present = ::lstat(pf_Target.c_str(), &pf_Info) == 0;
    bool pf_Preserved = false;
    if (pf_Mode == "fifo") pf_Preserved = pf_Present && S_ISFIFO(pf_Info.st_mode);
    else if (pf_Mode == "dangling")
    {
        struct stat pf_Absent{};
        pf_Preserved = pf_Present && S_ISLNK(pf_Info.st_mode) &&
            ::lstat(pf_Missing.c_str(), &pf_Absent) != 0;
    }
    else if (pf_Mode != "absent")
    {
        pf_Preserved = pf_ReadRegular(pf_Target) == "{\"old\":1}\n";
    }
    bool pf_Exact = false;
    if (pf_Mode == "absent")
    {
        pf_JsonValue pf_ReadBack;
        pf_Exact = static_cast<bool>(pf_Json::readFile(pf_Target, pf_ReadBack)) &&
            pf_ReadBack == pf_Document;
    }
    const bool pf_Matches = pf_Mode == "absent"
        ? pf_Written && pf_Exact
        : !pf_Written && pf_Preserved;
    std::cout << "case=" << pf_Mode << " written=" << pf_Written
              << " preserved=" << pf_Preserved << " exact=" << pf_Exact
              << " match=" << pf_Matches << '\n';
    std::remove(pf_Target.c_str());
    return pf_Matches ? 0 : 1;
}
