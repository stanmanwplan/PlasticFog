//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
// Rules that hold across processes and builds, each a named test:
//
//   json_tmp      two processes writing one JSON destination atomically never
//                 share a temporary file: every read finds a whole document,
//                 and no temporary is left beside it
//   build_stamp   the build stamp is one length on every clone: the first
//                 seven characters of the commit (or `unknown`)

#include "pf_BuildStamp.h"
#include "pf_Json.h"

#include <cerrno>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <string>

#include <sys/wait.h>
#include <unistd.h>

namespace
{

int g_checks = 0;
int g_failures = 0;

void check(bool condition, const std::string& name)
{
    ++g_checks;
    if (condition)
    {
        std::cout << "ok    " << name << "\n";
    }
    else
    {
        ++g_failures;
        std::cout << "FAIL  " << name << "\n";
    }
}

void caseJsonTmp()
{
    char pattern[] = "/tmp/pf_process_rules_XXXXXX";
    const char* const made = ::mkdtemp(pattern);
    if (made == nullptr)
    {
        check(false, "json_tmp: a scratch directory");
        return;
    }
    const std::filesystem::path directory(made);
    const std::string destination = (directory / "shared.json").string();
    const std::string pad(4096, 'x');
    pid_t writers[2];
    for (int who = 0; who < 2; ++who)
    {
        writers[who] = ::fork();
        if (writers[who] == 0)
        {
            int broken = 0;
            for (int round = 0; round < 300; ++round)
            {
                pf_JsonValue::Object object;
                object.emplace("writer", pf_JsonValue(static_cast<std::int64_t>(who)));
                object.emplace("round", pf_JsonValue(static_cast<std::int64_t>(round)));
                object.emplace("pad", pf_JsonValue(pad));
                if (!pf_Json::writeFile(destination, pf_JsonValue(std::move(object)), true, true)) ++broken;
                pf_JsonValue back;
                if (!pf_Json::readFile(destination, back) || !back.isObject()) ++broken;
            }
            std::_Exit(broken == 0 ? 0 : 1);
        }
    }
    bool whole = true;
    for (int who = 0; who < 2; ++who)
    {
        if (writers[who] <= 0)
        {
            whole = false;
            continue;
        }
        int status = 0;
        pid_t pf_reaped;
        do
        {
            pf_reaped = ::waitpid(writers[who], &status, 0);
        } while (pf_reaped < 0 && errno == EINTR);
        whole = whole && pf_reaped == writers[who] && WIFEXITED(status) && WEXITSTATUS(status) == 0;
    }
    check(whole, "json_tmp: two processes writing one destination read a whole document every time");
    std::size_t siblings = 0U;
    for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator(directory))
    {
        if (entry.path().filename().string() != "shared.json") ++siblings;
    }
    check(siblings == 0U, "json_tmp: and leave no temporary beside it (" + std::to_string(siblings) + " left)");
    std::error_code ec;
    std::filesystem::remove_all(directory, ec);
}

void caseBuildStamp()
{
    const std::string stamp = PF_BUILD_STAMP;
    check(stamp == "unknown" || stamp.size() == 7U,
          "build_stamp: the stamp is seven characters or unknown ('" + stamp + "')");
}

} // namespace

int main(int argc, char* argv[])
{
    const std::string which = (argc > 1) ? argv[1] : "all";
    bool known = false;
    if (which == "all" || which == "json_tmp") { caseJsonTmp(); known = true; }
    if (which == "all" || which == "build_stamp") { caseBuildStamp(); known = true; }
    if (!known)
    {
        std::cout << "unknown case '" << which << "'\n";
        return 2;
    }
    std::cout << g_checks << " checks, " << g_failures << " failed\n";
    return g_failures == 0 ? 0 : 1;
}
