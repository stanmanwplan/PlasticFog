//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_JsonClose_Tests.cpp -- a JSON file whose close fails is not renamed into place nor reported written: the prior file stays.
//   pf_JsonClose_Tests <a path>
#include "pf_Json.h"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <dlfcn.h>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>

static bool pf_CloseArmed = false;
static int pf_CloseFailures = 0;

extern "C" int fclose(FILE* pf_Stream)
{
    using pf_CloseFunction = int (*)(FILE*);
    static const auto pf_RealClose =
        reinterpret_cast<pf_CloseFunction>(dlsym(RTLD_NEXT, "fclose"));
    if (!pf_RealClose) std::abort();
    const int pf_Result = pf_RealClose(pf_Stream);
    if (pf_CloseArmed)
    {
        pf_CloseArmed = false;
        ++pf_CloseFailures;
        errno = EIO;
        return EOF;
    }
    return pf_Result;
}

static std::string pf_ReadBytes(const std::string& pf_Path)
{
    std::ifstream pf_Input(pf_Path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(pf_Input),
                       std::istreambuf_iterator<char>());
}

int main(int pf_Argc, char** pf_Argv)
{
    if (pf_Argc != 2) return 2;
    const std::string pf_Path = pf_Argv[1];
    if (!pf_Json::writeFile(pf_Path, pf_JsonValue("old"))) return 3;

    pf_CloseArmed = true;
    const pf_Status pf_Written =
        pf_Json::writeFile(pf_Path, pf_JsonValue("new"));
    const bool pf_UnusedFault = pf_CloseArmed;
    pf_CloseArmed = false;
    const bool pf_KeptOld = pf_ReadBytes(pf_Path) == "\"old\"\n";
    const bool pf_NamedError = !pf_Written && pf_Written.error()
        && pf_Written.error()->code == pf_ErrorCodes::FileWriteFailed;
    std::cout << "close_failures=" << pf_CloseFailures
              << " unused_fault=" << pf_UnusedFault
              << " success=" << static_cast<bool>(pf_Written)
              << " write_error=" << pf_NamedError
              << " kept_old=" << pf_KeptOld << '\n';
    int pf_Errors = (pf_CloseFailures != 1 || pf_UnusedFault
                    || !pf_NamedError || !pf_KeptOld) ? 1 : 0;

    const pf_Status pf_Neighbor =
        pf_Json::writeFile(pf_Path, pf_JsonValue("new"));
    const bool pf_HaveNew = pf_ReadBytes(pf_Path) == "\"new\"\n";
    std::cout << "normal_success=" << static_cast<bool>(pf_Neighbor)
              << " have_new=" << pf_HaveNew << '\n';
    if (!pf_Neighbor || !pf_HaveNew) ++pf_Errors;
    std::remove(pf_Path.c_str());
    return pf_Errors == 0 ? 0 : 1;
}
