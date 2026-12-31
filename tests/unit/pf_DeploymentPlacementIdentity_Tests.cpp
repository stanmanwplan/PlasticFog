//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_DeploymentPlacementIdentity_Tests.cpp -- a resolved deployment is submitted with the explicit ids of every attached and spawned member, frozen at startup --
// never an unrestricted query; a member without a resolved id prevents the rewrite, and a discovered binding keeps its
// authored query.
#include "pf_Conductor_DeployPlan.h"
#include "pf_Conductor_Supervisor.h"

#include <cerrno>
#include <cstdlib>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#include <iostream>
#include <limits>
#include <string>
#include <vector>

namespace
{
bool pf_CheckIds(const char* pf_name, const std::vector<const pf_DeployAction*>& pf_actions,
                 const std::vector<std::uint64_t>& pf_expected)
{
    pf_JsonValue pf_placement = pf_JsonValue::object();
    const bool pf_rewritten = pf_DeployPlacementFor(pf_actions, pf_placement);
    const pf_JsonValue* pf_explicit = pf_placement.find("explicit");
    const pf_JsonValue* pf_ids = pf_explicit == nullptr ? nullptr : pf_explicit->find("serviceIds");
    std::vector<std::uint64_t> pf_actual;
    bool pf_valid = pf_ids != nullptr && pf_ids->isArray();
    if (pf_valid)
    {
        for (const pf_JsonValue& pf_value : pf_ids->asArray())
        {
            std::uint64_t pf_id = 0U;
            if (!pf_value.tryGetUInt64(pf_id)) pf_valid = false;
            pf_actual.push_back(pf_id);
        }
    }
    std::cout << pf_name << " rewritten=" << pf_rewritten
              << " mode=" << (pf_explicit == nullptr ? "query" : "explicit") << " ids=";
    for (const std::uint64_t pf_id : pf_actual) std::cout << pf_id << ',';
    std::cout << '\n';
    return pf_rewritten && pf_valid && pf_actual == pf_expected;
}

bool pf_CheckUnchanged(const char* pf_name, const std::vector<const pf_DeployAction*>& pf_actions)
{
    pf_JsonValue pf_placement = pf_JsonValue::object();
    pf_placement.asObject().emplace("sentinel", pf_JsonValue(true));
    const std::string pf_before = pf_placement.dump(-1);
    const bool pf_rewritten = pf_DeployPlacementFor(pf_actions, pf_placement);
    const bool pf_same = pf_placement.dump(-1) == pf_before;
    std::cout << pf_name << " rewritten=" << pf_rewritten << " unchanged=" << pf_same << '\n';
    return !pf_rewritten && pf_same;
}
}

namespace
{
bool pf_CheckStartupIdentity()
{
    namespace pf_fs = std::filesystem;
    char pf_pattern[] = "/tmp/pf-deploy-id-XXXXXX";
    const char* pf_created = ::mkdtemp(pf_pattern);
    if (pf_created == nullptr) return false;
    const pf_fs::path pf_root(pf_created);
    std::cout << "evidence_directory=" << pf_root.string() << '\n';
    const pf_fs::path pf_template = pf_root / "template";
    pf_fs::create_directory(pf_template);
    pf_fs::copy_file(pf_fs::read_symlink("/proc/self/exe"), pf_template / "pf_SubService");
    { std::ofstream pf_file(pf_template / "pf_Subprob_Service_Id.ini"); pf_file << "10047\n"; }

    const pid_t pf_sentinel = ::fork();
    if (pf_sentinel < 0)
    {
        return false;
    }
    if (pf_sentinel == 0)
    {
        for (;;) ::pause();
    }
    const unsigned long long pf_sentinelTicks = pf_Conductor_Supervisor::readStartTicks(pf_sentinel);
    const std::string pf_sentinelCmdline = pf_Conductor_Supervisor::readCmdline(pf_sentinel);
    bool pf_ok = false;
    try
    {
        pf_Conductor_Supervisor pf_supervisor;
        pf_SupervisorOptions pf_options;
        pf_options.runRoot = (pf_root / "runs").string();
        pf_options.terminateGraceSeconds = 1;
        pf_supervisor.configure(pf_options);
        pf_DeployPlan pf_plan;
        pf_DeployAction pf_action;
        pf_action.action = pf_DeployActionKind::Spawn;
        pf_action.instance = "sub1";
        pf_action.binary = "pf_SubService";
        pf_action.serviceRole = "priceSubproblem";
        pf_action.binding = "leaf/priceSubproblem";
        pf_action.stagedDir = pf_template.string();
        pf_action.readinessKind = pf_DeployReadinessKind::RegistryRegistration;
        pf_action.bannerDeadlineSeconds = 3;
        pf_action.readinessDeadlineSeconds = 3;
        pf_plan.actions.push_back(pf_action);
        std::string pf_error;
        const bool pf_started = pf_supervisor.start(pf_plan, "identity", pf_error);
        std::vector<std::uint64_t> pf_captured;
        if (!pf_supervisor.resolvedActions().empty())
            pf_captured = pf_supervisor.resolvedActions().front().serviceIds;
        std::cout << "startup started=" << pf_started << " captured=";
        for (const std::uint64_t pf_id : pf_captured) std::cout << pf_id << ',';
        std::cout << '\n';
        bool pf_refused = false;
        bool pf_oldAlive = false;
        if (pf_started && !pf_supervisor.processes().empty())
        {
            const pf_SupervisedProcess pf_old = pf_supervisor.processes().front();
            { std::ofstream pf_file(pf_template / "pf_Subprob_Service_Id.ini"); pf_file << "10048\n"; }
            pf_JsonValue pf_report;
            std::string pf_refusal;
            const bool pf_restarted = pf_supervisor.restart("sub1", pf_report, pf_refusal, pf_error);
            pf_oldAlive = pf_Conductor_Supervisor::identityMatches(pf_old.pid, pf_old.startTicks, pf_old.cmdline);
            pf_refused = !pf_restarted && pf_refusal == "not_owned";
            std::cout << "changed_source restarted=" << pf_restarted
                      << " refusal=" << (pf_refusal.empty() ? "-" : pf_refusal)
                      << " old_identity_alive=" << pf_oldAlive << '\n';
        }
        pf_JsonValue pf_report;
        pf_supervisor.drain(pf_report);
        pf_supervisor.drain(pf_report);
        bool pf_exited = true;
        for (const pf_SupervisedProcess& pf_row : pf_supervisor.processes())
            pf_exited = pf_exited && pf_row.status == pf_SupervisedStatus::Exited;
        bool pf_mappedBound = false;
        bool pf_missingRefused = false;
        pf_DeployPlan pf_mappedPlan;
        pf_mappedPlan.discovery = "rtps";
        pf_mappedPlan.hostMapFile = "identity-fixture";
        pf_DeployAction pf_mappedAction;
        pf_mappedAction.action = pf_DeployActionKind::Attach;
        pf_mappedAction.instance = "sub2";
        pf_mappedAction.host = "peer";
        pf_mappedAction.binary = "pf_SubService";
        pf_mappedAction.binding = "leaf/priceSubproblem";
        pf_mappedAction.stagedDir = pf_template.string();
        pf_mappedPlan.actions.push_back(pf_mappedAction);
        {
            pf_Conductor_Supervisor pf_mappedSupervisor;
            pf_mappedSupervisor.configure(pf_options);
            const bool pf_mappedStarted = pf_mappedSupervisor.start(pf_mappedPlan, "mapped", pf_error);
            const bool pf_hasId = !pf_mappedSupervisor.resolvedActions().empty() &&
                pf_mappedSupervisor.resolvedActions().front().serviceIds == std::vector<std::uint64_t>{10048U};
            const bool pf_unowned = !pf_mappedSupervisor.processes().empty() &&
                !pf_mappedSupervisor.processes().front().owned;
            std::cout << "mapped_start started=" << pf_mappedStarted
                      << " expected_id_present=" << pf_hasId << " owned=" << !pf_unowned << '\n';
            pf_mappedBound = pf_mappedStarted && pf_hasId && pf_unowned;
            pf_mappedSupervisor.drain(pf_report);
            pf_mappedSupervisor.drain(pf_report);
        }
        { std::ofstream pf_file(pf_template / "pf_Subprob_Service_Id.ini"); pf_file << "0\n"; }
        {
            pf_Conductor_Supervisor pf_missingSupervisor;
            pf_missingSupervisor.configure(pf_options);
            const bool pf_missingStarted = pf_missingSupervisor.start(pf_mappedPlan, "missing", pf_error);
            const bool pf_directoryExists = pf_fs::exists(pf_root / "runs" / "deploy-missing");
            std::cout << "missing_id started=" << pf_missingStarted
                      << " deployed=" << pf_missingSupervisor.deployed()
                      << " rows=" << pf_missingSupervisor.processes().size()
                      << " directory_exists=" << pf_directoryExists << '\n';
            pf_missingRefused = !pf_missingStarted && !pf_missingSupervisor.deployed() &&
                               pf_missingSupervisor.processes().empty() && !pf_directoryExists;
        }
        const bool pf_sentinelAlive = pf_Conductor_Supervisor::identityMatches(
            pf_sentinel, pf_sentinelTicks, pf_sentinelCmdline);
        std::cout << "cleanup calls=2 owned_exited=" << pf_exited
                  << " sentinel_identity_alive=" << pf_sentinelAlive << '\n';
        pf_ok = pf_started && pf_captured == std::vector<std::uint64_t>{10047U}
                && pf_refused && pf_oldAlive && pf_exited && pf_mappedBound && pf_missingRefused
                && pf_sentinelAlive;
    }
    catch (const std::exception& pf_exception)
    {
        std::cerr << pf_exception.what() << '\n';
    }
    if (pf_Conductor_Supervisor::identityMatches(pf_sentinel, pf_sentinelTicks, pf_sentinelCmdline))
    {
        ::kill(pf_sentinel, SIGTERM);
        while (::waitpid(pf_sentinel, nullptr, 0) < 0 && errno == EINTR) {}
    }
    else
    {
        pf_ok = false;
        ::waitpid(pf_sentinel, nullptr, WNOHANG);
    }
    return pf_ok;
}
}

int main(int pf_argc, char** pf_argv)
{
    if (pf_argc > 0 && std::filesystem::path(pf_argv[0]).filename() == "pf_SubService")
    {
        std::cout << pf_Conductor_Supervisor::bannerFor("pf_SubService") << std::endl;
        for (;;) ::pause();
    }
    ::signal(SIGPIPE, SIG_IGN);
    bool pf_ok = true;
    pf_DeployAction pf_named;
    pf_named.action = pf_DeployActionKind::Spawn;
    pf_named.stageServiceId = 5001U;
    pf_named.queryType = "S";
    pf_ok = pf_CheckIds("named", {&pf_named}, {5001U}) && pf_ok;

    pf_DeployAction pf_pool;
    pf_pool.action = pf_DeployActionKind::Spawn;
    pf_pool.queryType = "S";
    pf_pool.serviceIds = {10047U};
    pf_ok = pf_CheckIds("pool", {&pf_pool}, {10047U}) && pf_ok;

    pf_DeployAction pf_mapped;
    pf_mapped.action = pf_DeployActionKind::Attach;
    pf_mapped.instance = "sub2";
    pf_mapped.serviceIds = {10048U};
    pf_ok = pf_CheckIds("mapped", {&pf_pool, &pf_mapped}, {10047U, 10048U}) && pf_ok;

    pf_mapped.serviceIds.clear();
    pf_ok = pf_CheckUnchanged("unbound_member", {&pf_pool, &pf_mapped}) && pf_ok;

    pf_DeployAction pf_discovered;
    pf_discovered.action = pf_DeployActionKind::Discover;
    pf_ok = pf_CheckUnchanged("discovered", {&pf_discovered}) && pf_ok;

    pf_DeployAction pf_attached;
    pf_attached.action = pf_DeployActionKind::Attach;
    pf_attached.serviceIds = {10047U, 10048U};
    pf_ok = pf_CheckIds("attached", {&pf_attached}, {10047U, 10048U}) && pf_ok;

    pf_named.stageServiceId = static_cast<std::uint64_t>(kMaxServiceId);
    pf_ok = pf_CheckIds("codec_max", {&pf_named}, {static_cast<std::uint64_t>(kMaxServiceId)}) && pf_ok;
    pf_ok = pf_CheckUnchanged("empty", {}) && pf_ok;
    pf_ok = pf_CheckStartupIdentity() && pf_ok;
    return pf_ok ? 0 : 1;
}
