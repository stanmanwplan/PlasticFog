//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_ZimplMaterialize_Tests.cpp -- WHERE MODEL FILES LIVE IN SHARED MEMORY.
//
//   pf_ZimplMaterialize_Tests per_process   two processes of one service and one module keep their own files
//   pf_ZimplMaterialize_Tests swept         a starting campaign removes the files of a process of its service that has gone
//   pf_ZimplMaterialize_Tests per_account   the compiler stages under the account's own root
//
// The cases use the real shared-memory root of the account running them (no override is set) and remove what they
// make.
#include "pf_ZimplSeam.h"
#include "pf_ZimplCompiler.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>

#include <dirent.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

namespace
{
int g_Failures = 0;

void check(bool condition, const std::string& what)
{
    std::cout << (condition ? "  ok    " : "  FAIL  ") << what << "\n";
    if (!condition) g_Failures++;
}

std::string readAll(const std::string& path)
{
    std::ifstream in(path, std::ios::binary);
    std::ostringstream s;
    s << in.rdbuf();
    return s.str();
}

// The account's own root in shared memory, as the product names it: /dev/shm/pf_zimpl-<effective uid>.
std::string accountRoot()
{
    return "/dev/shm/pf_zimpl-" + std::to_string(static_cast<unsigned long>(::geteuid()));
}

// A service id no running service holds, unique to this test process.
std::string testService()
{
    return "990" + std::to_string(static_cast<long>(::getpid()));
}

// Two processes of one service set up the same module's campaign: each keeps the file it wrote.
void casePerProcess()
{
    ::unsetenv("PF_ZIMPL_MATERIALIZE_DIR");
    const std::string service = testService();
    pf_ZimplSeam::MaterializeDir mine;
    std::string error;
    bool fallback = false;
    check(mine.open(service, "m7-c1", error, fallback), "this process opens its campaign directory (" + error + ")");
    check(mine.write("Pf.mps", "this process's model\n", error), "this process writes its model file (" + error + ")");
    const pid_t child = ::fork();
    if (child == 0)
    {
        pf_ZimplSeam::MaterializeDir theirs;
        std::string e;
        bool f = false;
        const bool ok = theirs.open(service, "m7-c1", e, f) && theirs.write("Pf.mps", "another process's model\n", e);
        theirs.close();
        ::_exit(ok ? 0 : 1);
    }
    int status = 0;
    ::waitpid(child, &status, 0);
    check(WIFEXITED(status) && WEXITSTATUS(status) == 0, "another process of the same service wrote and removed its own file");
    std::cout << "      this process's directory: " << mine.path() << "\n";
    check(mine.path().find("/p" + std::to_string(static_cast<long>(::getpid())) + "/") != std::string::npos,
          "the directory is this process's own");
    check(readAll(mine.path() + "/Pf.mps") == "this process's model\n",
          "this process's model file is still the one it wrote");
    mine.close();
}

// A process of the service that has gone left its campaign directory: the next campaign set up for the service
// removes it, and leaves a running process's directory alone.
void caseSwept()
{
    ::unsetenv("PF_ZIMPL_MATERIALIZE_DIR");
    const std::string service = testService();
    const pid_t gone = ::fork();
    if (gone == 0) ::_exit(0);
    ::waitpid(gone, nullptr, 0);
    const std::string serviceDir = accountRoot() + "/run/" + service;
    const std::string goneDir = serviceDir + "/p" + std::to_string(static_cast<long>(gone));
    const std::string liveDir = serviceDir + "/p1";   // pid 1 runs for the life of the host
    ::mkdir(accountRoot().c_str(), 0700);
    ::mkdir((accountRoot() + "/run").c_str(), 0700);
    ::mkdir(serviceDir.c_str(), 0700);
    ::mkdir(goneDir.c_str(), 0700);
    ::mkdir((goneDir + "/m7-c1").c_str(), 0700);
    std::ofstream(goneDir + "/m7-c1/Pf.mps") << "a gone process's model\n";
    ::mkdir(liveDir.c_str(), 0700);
    pf_ZimplSeam::MaterializeDir dir;
    std::string error;
    bool fallback = false;
    check(dir.open(service, "m7-c2", error, fallback), "a campaign directory opens (" + error + ")");
    struct stat st;
    check(::stat(goneDir.c_str(), &st) != 0, "the gone process's directory and its file are removed");
    check(::stat(liveDir.c_str(), &st) == 0, "a running process's directory is left alone");
    ::rmdir(liveDir.c_str());
    dir.close();
    check(::stat(serviceDir.c_str(), &st) != 0, "the service's directory goes with its last campaign");
    // what this case made, whatever the verdicts above
    ::unlink((goneDir + "/m7-c1/Pf.mps").c_str());
    ::rmdir((goneDir + "/m7-c1").c_str());
    ::rmdir(goneDir.c_str());
    ::rmdir(serviceDir.c_str());
}

// The compiler stages under the account's own root, which is private to the account.
void casePerAccount()
{
    const std::unique_ptr<pf_ZimplCompiler> compiler = pf_ZimplCompiler::create(pf_ZimplBackendKind::InProcess);
    check(compiler != nullptr, "the in-process compiler is created");
    if (!compiler) return;
    pf_ZimplCompileRequest request;
    request.entryFileName = "m.zpl";
    request.storageMode = pf_ZimplStorageMode::Hybrid;
    request.context.problemId = "materialize";
    request.context.serviceId = "pf_ZimplMaterialize_Tests";
    request.context.requestId = "per_account";
    pf_ZimplVirtualFile file;
    file.logicalName = "m.zpl";
    file.bytes = "var x <= 3;\nmaximize o: x;\nsubto c: x <= 2;\n";
    request.sourceFiles.push_back(file);
    const pf_ZimplCompileResult result = compiler->compile(request);
    check(result.ok, "a model compiles");
    std::cout << "      staging path: " << result.stagingPath << "\n";
    check(result.stagingPath.rfind(accountRoot() + "/", 0) == 0, "the staging directory is under the account's own root");
    // the caller owns a kept staging directory, so the caller removes it
    if (DIR* const dir = ::opendir(result.stagingPath.c_str()))
    {
        while (const dirent* const entry = ::readdir(dir))
        {
            const std::string name = entry->d_name;
            if (name != "." && name != "..") (void)::unlink((result.stagingPath + "/" + name).c_str());
        }
        ::closedir(dir);
    }
    if (!result.stagingPath.empty()) (void)::rmdir(result.stagingPath.c_str());
    struct stat st;
    check(::lstat(accountRoot().c_str(), &st) == 0 && S_ISDIR(st.st_mode) && st.st_uid == ::geteuid()
              && (st.st_mode & 077) == 0,
          "the account's root is a directory of this account's, closed to others");
}
}  // namespace

int main(int argc, char** argv)
{
    const std::string which = (argc > 1) ? argv[1] : "";
    if (which == "per_process") casePerProcess();
    else if (which == "swept") caseSwept();
    else if (which == "per_account") casePerAccount();
    else
    {
        std::cout << "usage: pf_ZimplMaterialize_Tests per_process|swept|per_account\n";
        return 2;
    }
    std::cout << (g_Failures == 0 ? "PASS" : "FAIL") << " (" << g_Failures << " failure(s))\n";
    return g_Failures == 0 ? 0 : 1;
}
