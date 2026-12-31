//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
// Rules of the Zimpl compiler and its cache, each a named test:
//
//   capture_names    an input is never named like a file the compiler captures
//                    its output under, in either backend: the request is
//                    refused, by name, before anything is compiled
//   cache_in_flight  an invalidation reaches a compile still in flight: its
//                    result is not kept, and the next request compiles afresh

#include "pf_ZimplArtifact_Cache.h"
#include "pf_ZimplCompiler.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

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

bool mentions(const pf_ZimplCompileResult& result, const std::string& text)
{
    for (const std::string& line : result.diagnostics)
    {
        if (line.find(text) != std::string::npos) return true;
    }
    return false;
}

void caseCaptureNames()
{
    const char* const reserved[] = {"pf_zimpl_stdout.txt", "pf_zimpl_stderr.txt", "pf_zimpl_stdout.tmp",
                                    "pf_zimpl_stderr.tmp"};
    const pf_ZimplBackendKind backends[] = {pf_ZimplBackendKind::InProcess, pf_ZimplBackendKind::CliProcess};
    for (pf_ZimplBackendKind backend : backends)
    {
        const std::unique_ptr<pf_ZimplCompiler> compiler = pf_ZimplCompiler::create(backend);
        const std::string which = (backend == pf_ZimplBackendKind::CliProcess) ? "cli" : "in-process";
        for (const char* name : reserved)
        {
            pf_ZimplCompileRequest request;
            request.entryFileName = "model.zpl";
            request.sourceFiles.push_back(pf_ZimplVirtualFile{"model.zpl",
                                                              "param c[{1}] := read \"" + std::string(name)
                                                                  + "\" as \"<1n> 2n\";\nvar x >= 0;\n"
                                                                    "minimize cost: c[1] * x;\n"});
            request.dataFiles.push_back(pf_ZimplVirtualFile{name, "1 3\n"});
            const pf_ZimplCompileResult result = compiler->compile(request);
            check(!result.ok && mentions(result, "\"" + std::string(name) + "\" rejected: the compiler captures"),
                  which + ": an input named " + name + " is refused by name");
        }
        // control: the same request with an ordinary name is not refused for its name
        pf_ZimplCompileRequest plain;
        plain.entryFileName = "model.zpl";
        plain.sourceFiles.push_back(pf_ZimplVirtualFile{
            "model.zpl", "param c[{1}] := read \"costs.dat\" as \"<1n> 2n\";\nvar x >= 0;\nminimize cost: c[1] * x;\n"});
        plain.dataFiles.push_back(pf_ZimplVirtualFile{"costs.dat", "1 3\n"});
        const pf_ZimplCompileResult result = compiler->compile(plain);
        check(!mentions(result, "rejected: the compiler captures"), which + ": control: costs.dat is not refused");
    }
}

void caseCacheInFlight()
{
    pf_ZimplArtifact_Cache cache;
    const std::vector<pf_ZimplSourceKey> sources = {pf_ZimplSourceKey{"rmp_master", "aa"}};
    std::mutex mutex;
    std::condition_variable changed;
    bool entered = false;
    bool release = false;
    std::atomic<int> produced(0);
    const pf_ZimplArtifact_Cache::Producer blocking = [&]()
    {
        std::unique_lock<std::mutex> lock(mutex);
        entered = true;
        changed.notify_all();
        changed.wait(lock, [&]() { return release; });
        ++produced;
        pf_ZimplCompileResult result;
        result.ok = true;
        return result;
    };
    std::thread flight([&]() { (void)cache.putIfAbsent("digest-1", blocking, sources); });
    {
        std::unique_lock<std::mutex> lock(mutex);
        changed.wait(lock, [&]() { return entered; });
    }
    const std::size_t dropped = cache.invalidateByModel("rmp_master");
    {
        std::lock_guard<std::mutex> lock(mutex);
        release = true;
    }
    changed.notify_all();
    flight.join();
    check(dropped == 1U, "the invalidation reaches the compile in flight");
    pf_ZimplCompileResult kept;
    check(!cache.get("digest-1", kept), "and the flight's result is not kept when it lands");
    const pf_ZimplArtifact_Cache::Producer counting = [&]()
    {
        ++produced;
        pf_ZimplCompileResult result;
        result.ok = true;
        return result;
    };
    (void)cache.putIfAbsent("digest-1", counting, sources);
    check(produced.load() == 2, "the next request compiles afresh");
}

} // namespace

int main(int argc, char* argv[])
{
    const std::string which = (argc > 1) ? argv[1] : "all";
    bool known = false;
    if (which == "all" || which == "capture_names") { caseCaptureNames(); known = true; }
    if (which == "all" || which == "cache_in_flight") { caseCacheInFlight(); known = true; }
    if (!known)
    {
        std::cout << "unknown case '" << which << "'\n";
        return 2;
    }
    std::cout << g_checks << " checks, " << g_failures << " failed\n";
    return g_failures == 0 ? 0 : 1;
}
