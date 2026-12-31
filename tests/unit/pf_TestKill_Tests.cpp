//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_TestKill_Tests.cpp -- a test's cleanup never signals more than the child it started: what a failed fork()
// returns (-1), and 0, reach no kill().

#include "tests/unit/pf_TestKill.h"

#include <iostream>
#include <string>
#include <vector>

namespace
{
std::vector<pid_t> g_Signalled;
int record(pid_t pid, int) { g_Signalled.push_back(pid); return 0; }
int g_Failures = 0;
void check(bool condition, const std::string& what)
{
    if (!condition) g_Failures++;
    std::cout << (condition ? "ok    " : "FAIL  ") << what << "\n";
}
}

int main()
{
    const bool failedFork = pf_TestKillChild(static_cast<pid_t>(-1), SIGKILL, record);
    check(!failedFork && g_Signalled.empty(), "a failed fork()'s -1 is not signalled (kill(-1) is every process the caller may signal)");
    const bool group = pf_TestKillChild(static_cast<pid_t>(0), SIGKILL, record);
    check(!group && g_Signalled.empty(), "pid 0 is not signalled (kill(0) is the caller's own process group)");
    const bool child = pf_TestKillChild(static_cast<pid_t>(4242), SIGTERM, record);
    check(child && g_Signalled.size() == 1U && g_Signalled[0] == 4242, "a child's pid is signalled, once");
    std::cout << (g_Failures == 0 ? "PASS" : "FAILED") << "\n";
    return g_Failures == 0 ? 0 : 1;
}
