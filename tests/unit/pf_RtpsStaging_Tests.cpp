//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_RtpsStaging_Tests.cpp -- the supervisor writes pf_rtps.ini as its own private file: a template that is a symlink is never written through
// into its target.
#include "pf_Conductor_Supervisor.h"
#include "pf_Conductor_Child.h"
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <unistd.h>

int main()
{
    namespace pf_fs = std::filesystem;
    char pf_Name[] = "/tmp/pf-rtps-stage-XXXXXX";
    const char* pf_Created = ::mkdtemp(pf_Name);
    if (!pf_Created) return 2;
    const pf_fs::path pf_Base(pf_Created);
    const pf_fs::path pf_Template = pf_Base / "source";
    const pf_fs::path pf_RunRoot = pf_Base / "runs";
    pf_fs::create_directories(pf_Template);
    const pf_fs::path pf_Shared = pf_Base / "shared.ini";
    std::ofstream(pf_Shared) << "shared_original\n";
    std::ofstream(pf_Template / "pf_SubService") << "unused\n";
    pf_fs::create_symlink(pf_Shared, pf_Template / "pf_rtps.ini");
    // the spawn fails after staging on its own: the template's pf_SubService is a text file, not an executable (the
    // deployment directory itself is the supervisor's to claim, so it is not made here)
    bool pf_WantedFailure = false;
    bool pf_SourceKept = false;
    bool pf_PrivateFile = false;
    bool pf_PrivateContent = false;
    {
        pf_Conductor_Supervisor pf_Supervisor;
        pf_SupervisorOptions pf_Options;
        pf_Options.runRoot = pf_RunRoot.string();
        pf_Supervisor.configure(pf_Options);
        pf_DeployPlan pf_Plan;
        pf_Plan.discovery = "rtps";
        pf_Plan.rtpsIniByHost[""] = "private_rtps\n";
        pf_DeployAction pf_Action;
        pf_Action.action = pf_DeployActionKind::Spawn;
        pf_Action.serviceRole = "priceSubproblem";
        pf_Action.binding = "child/priceSubproblem";
        pf_Action.instance = "sub1";
        pf_Action.binary = "pf_SubService";
        pf_Action.stagedDir = pf_Template.string();
        pf_Action.domain = 440;
        pf_Plan.actions.push_back(pf_Action);
        std::string pf_Error;
        // the start fails at the spawned child, after its staging: the staged file is there to be read
        pf_WantedFailure = !pf_Supervisor.start(pf_Plan, "stage", pf_Error)
            && pf_Error.find("sub1 (pf_SubService) exited with") != std::string::npos;
        std::cout << "start_error=" << pf_Error << "\n";
        const pf_fs::path pf_Private = pf_RunRoot / "deploy-stage" / "sub1" / "pf_rtps.ini";
        pf_SourceKept = pf_Child::readWholeFile(pf_Shared.string()) == "shared_original\n";
        pf_PrivateFile = !pf_fs::is_symlink(pf_Private);
        pf_PrivateContent = pf_Child::readWholeFile(pf_Private.string()) == "private_rtps\n";
    }
    pf_fs::remove_all(pf_Base);
    std::cout << "stage_before_spawn=" << pf_WantedFailure
              << " source_unchanged=" << pf_SourceKept
              << " private_file=" << pf_PrivateFile
              << " private_content=" << pf_PrivateContent << "\n";
    return pf_WantedFailure && pf_SourceKept && pf_PrivateFile && pf_PrivateContent ? 0 : 1;
}
