//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_SupervisorDeploymentDirectory_Tests.cpp -- the supervisor claims its deployment directory exclusively: a pre-existing deploy-<id> path is refused by name with
// nothing staged or logged into it.
#include "pf_Conductor_Supervisor.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

int main()
{
    namespace pf_fs = std::filesystem;
    char pf_pattern[] = "/tmp/pf-deploy-dir-XXXXXX";
    const char* pf_created = ::mkdtemp(pf_pattern);
    if (pf_created == nullptr) return 2;
    const pf_fs::path pf_root(pf_created);
    std::cout << "evidence_directory=" << pf_root.string() << '\n';
    const pf_fs::path pf_old = pf_root / "deploy-reused";
    pf_fs::create_directory(pf_old);
    const pf_fs::path pf_sentinel = pf_old / "sentinel.txt";
    { std::ofstream pf_file(pf_sentinel); pf_file << "keep\n"; }
    bool pf_ok = true;
    pf_SupervisorOptions pf_options;
    pf_options.runRoot = pf_root.string();
    pf_options.terminateGraceSeconds = 0;
    pf_DeployPlan pf_plan;
    for (int pf_attempt = 1; pf_attempt <= 2; ++pf_attempt)
    {
        pf_Conductor_Supervisor pf_supervisor;
        pf_supervisor.configure(pf_options);
        std::string pf_error;
        const bool pf_started = pf_supervisor.start(pf_plan, "reused", pf_error);
        std::ifstream pf_input(pf_sentinel);
        std::ostringstream pf_bytes;
        pf_bytes << pf_input.rdbuf();
        const bool pf_kept = pf_bytes.str() == "keep\n";
        const bool pf_named = pf_error.find("deploy-reused") != std::string::npos;
        std::cout << "attempt=" << pf_attempt << " started=" << pf_started
                  << " deployed=" << pf_supervisor.deployed()
                  << " owned_rows=" << pf_supervisor.processes().size()
                  << " sentinel_kept=" << pf_kept << " error_names_path=" << pf_named << '\n';
        pf_ok = !pf_started && !pf_supervisor.deployed() && pf_supervisor.processes().empty()
                && pf_kept && pf_named && pf_ok;
    }
    {
        pf_Conductor_Supervisor pf_supervisor;
        pf_supervisor.configure(pf_options);
        std::string pf_error;
        const bool pf_started = pf_supervisor.start(pf_plan, "fresh", pf_error);
        std::cout << "fresh started=" << pf_started
                  << " deployed=" << pf_supervisor.deployed()
                  << " owned_rows=" << pf_supervisor.processes().size() << '\n';
        pf_ok = pf_started && pf_supervisor.deployed() && pf_supervisor.processes().empty() && pf_ok;
        pf_JsonValue pf_report;
        pf_supervisor.drain(pf_report);
        pf_supervisor.drain(pf_report);
        std::cout << "fresh drained=" << pf_supervisor.drained() << '\n';
        pf_ok = pf_supervisor.drained() && pf_ok;
    }
    return pf_ok ? 0 : 1;
}
