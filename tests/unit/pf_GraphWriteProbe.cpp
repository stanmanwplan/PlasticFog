//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_GraphWriteProbe.cpp -- a preloaded library that fails the update's graph write on cue, for pf_UpdateGraphWrite_Tests.py.
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <csignal>
#include <dlfcn.h>
#include <sys/resource.h>

namespace
{
std::atomic<unsigned> pf_MapWrites{0U};
using pf_OpenFile = FILE* (*)(const char*, const char*);

FILE* pf_Observe(FILE* pf_File, const char* pf_Path, const char* pf_Mode)
{
    const std::size_t pf_Length = pf_Path == nullptr ? 0U : std::strlen(pf_Path);
    if (pf_File != nullptr && pf_Mode != nullptr && pf_Mode[0] == 'w'
        && pf_Length >= 5U && std::strcmp(pf_Path + pf_Length - 5U, ".gmap") == 0
        && std::strstr(pf_Path, "pf_graph_update_probe_graph") != nullptr)
    {
        const unsigned pf_Number = ++pf_MapWrites;
        std::fprintf(stderr, "PF_GRAPH_IO_PROBE map=%u path=%s\n", pf_Number, pf_Path);
        const char* const pf_Fail = std::getenv("PF_GRAPH_IO_PROBE_FAIL");
        if (pf_Number == 2U && pf_Fail != nullptr && std::strcmp(pf_Fail, "1") == 0)
        {
            struct rlimit pf_Limit;
            if (::getrlimit(RLIMIT_FSIZE, &pf_Limit) != 0) std::_Exit(91);
            pf_Limit.rlim_cur = 0;
            if (std::signal(SIGXFSZ, SIG_IGN) == SIG_ERR
                || ::setrlimit(RLIMIT_FSIZE, &pf_Limit) != 0) std::_Exit(92);
            std::fprintf(stderr, "PF_GRAPH_IO_PROBE armed=1\n");
        }
    }
    return pf_File;
}
}

extern "C" FILE* pf_ObservedFopen(const char* pf_Path, const char* pf_Mode)
    __asm__("fopen");
extern "C" FILE* pf_ObservedFopen64(const char* pf_Path, const char* pf_Mode)
    __asm__("fopen64");

extern "C" FILE* pf_ObservedFopen(const char* pf_Path, const char* pf_Mode)
{
    static const pf_OpenFile pf_Next =
        reinterpret_cast<pf_OpenFile>(::dlsym(RTLD_NEXT, "fopen"));
    if (pf_Next == nullptr) std::_Exit(90);
    return pf_Observe(pf_Next(pf_Path, pf_Mode), pf_Path, pf_Mode);
}

extern "C" FILE* pf_ObservedFopen64(const char* pf_Path, const char* pf_Mode)
{
    static const pf_OpenFile pf_Next =
        reinterpret_cast<pf_OpenFile>(::dlsym(RTLD_NEXT, "fopen64"));
    if (pf_Next == nullptr) std::_Exit(90);
    return pf_Observe(pf_Next(pf_Path, pf_Mode), pf_Path, pf_Mode);
}
