//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_Conductor_DeployPlan.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <random>
#include <filesystem>
#include <map>
#include <sstream>

namespace
{

/**
 * THE INSTANCE POOLS.
 *
 * A spawn plan does NOT invent service ids.  It takes the staged service
 * directories in a constant order and lets each keep the id its own
 * pf_*_Service_Id.ini already carries -- which is exactly what
 * tests/e2e/run_generalized.sh and run_nested.sh stage, and therefore exactly
 * the constellation the eight enumerated lanes have proved for six passes.
 *
 * Inventing an id would mean inventing a registry entry, and a supervisor whose
 * first act is to make up an identity is a supervisor whose failures are
 * unattributable.  Running out of pool entries is a PLAN ERROR stated by name,
 * never a silent reuse: two services sharing one id is the one failure mode
 * that looks like success until the answers are wrong.
 */
const std::vector<std::string>& masterPool()
{
    // ONE ENTRY, AND THAT IS A MEASUREMENT RATHER THAN A LIMIT CHOSEN HERE:
    // the repository stages exactly one RMP directory.  The nested lanes' rmp2
    // is made at run time by copying rmp/ and rewriting its service id, which
    // is an id the HARNESS chose (1048).  The staging rewrites a staged copy's
    // id only to one the DOCUMENT names, and only for a subproblem, so nothing
    // here invents a registry identity, and a second master spawn is refused
    // by name.  Adding a second staged directory is what widens this.
    static const std::vector<std::string> pool = {"rmp"};
    return pool;
}

const std::vector<std::string>& subproblemPool()
{
    static const std::vector<std::string> pool = {"sub1", "sub2", "sub3"};
    return pool;
}

/**
 * THE TEMPLATE a document-named subproblem is staged from. Every such child is
 * a copy of this one staged directory with ONE file changed -- its
 * pf_Subprob_Service_Id.ini, rewritten to the id the document names
 * (pf_Child::stageDirectory) -- so one template serves them all.
 */
const char* subproblemTemplate()
{
    return "sub1";
}

/**
 * The staged directory an action copies from, by name: a pool spawn's own
 * instance (sub1 IS a directory), the template for a document-named child
 * (svc<id> names none; its copy's id is rewritten where it is staged).
 */
std::string stagedSourceOf(const pf_DeployAction& action)
{
    return action.stageServiceId != 0U ? std::filesystem::path(action.stagedDir).filename().string()
                                       : action.instance;
}

std::string binaryForRole(pf_ServiceRole role)
{
    switch (role)
    {
    case pf_ServiceRole::PriceMaster:        return "pf_RmpService";
    case pf_ServiceRole::ResourceMaster:     return "pf_RmpService";
    case pf_ServiceRole::PriceSubproblem:    return "pf_SubService";
    case pf_ServiceRole::ResourceSubproblem: return "pf_SubService";
    }
    return std::string();
}

bool roleIsMaster(pf_ServiceRole role)
{
    return role == pf_ServiceRole::PriceMaster || role == pf_ServiceRole::ResourceMaster;
}

/**
 * The registry's own type letter, taken from the SAME table pf_Submit_Flow
 * uses (roleLetter, pf_Submit_Flow.cpp).  A master is hosted by an RMP service
 * and a subproblem by a subproblem service, whichever paradigm drives them, so
 * there are two letters and no third to invent.
 */
const char* typeLetterForRole(pf_ServiceRole role)
{
    return roleIsMaster(role) ? "R" : "S";
}

pf_JsonValue stringArray(const std::vector<std::string>& values)
{
    pf_JsonValue::Array array;
    array.reserve(values.size());
    for (const std::string& value : values) array.emplace_back(pf_JsonValue(value));
    return pf_JsonValue(std::move(array));
}

pf_JsonValue idArray(const std::vector<std::uint64_t>& values)
{
    pf_JsonValue::Array array;
    array.reserve(values.size());
    for (const std::uint64_t value : values)
    {
        array.emplace_back(pf_JsonValue(static_cast<std::int64_t>(value)));
    }
    return pf_JsonValue(std::move(array));
}

/** The action an alternative resolves to, and the sentence that explains it. */
pf_DeployActionKind kindForMode(pf_PlacementSpec::Mode mode)
{
    switch (mode)
    {
    case pf_PlacementSpec::Mode::Explicit: return pf_DeployActionKind::Attach;
    case pf_PlacementSpec::Mode::Query:    return pf_DeployActionKind::Discover;
    case pf_PlacementSpec::Mode::Spawn:    return pf_DeployActionKind::Spawn;
    case pf_PlacementSpec::Mode::Auto:     return pf_DeployActionKind::Attach;
    // a local placement deploys no process
    case pf_PlacementSpec::Mode::Local:    return pf_DeployActionKind::Attach;
    }
    return pf_DeployActionKind::Attach;
}

std::string whyForAlternative(const pf_PlacementSpec& alternative)
{
    switch (alternative.mode)
    {
    case pf_PlacementSpec::Mode::Explicit:
        return "the named service ids are live in the registry";
    case pf_PlacementSpec::Mode::Query:
        return "the registry answers this query with at least the count it asks for";
    case pf_PlacementSpec::Mode::Spawn:
        return "no earlier arm resolved, so this deployment starts and owns the processes";
    case pf_PlacementSpec::Mode::Auto:
        return "unreachable: auto may not nest";
    // a local placement deploys no process
    case pf_PlacementSpec::Mode::Local:
        return std::string();
    }
    return std::string();
}

} // namespace

namespace pf_DeployPlanner
{

const char* toString(pf_DeployActionKind kind) noexcept
{
    switch (kind)
    {
    case pf_DeployActionKind::Spawn:    return "spawn";
    case pf_DeployActionKind::Discover: return "discover";
    case pf_DeployActionKind::Attach:   return "attach";
    }
    return "attach";
}

const char* toString(pf_DeployReadinessKind kind) noexcept
{
    switch (kind)
    {
    case pf_DeployReadinessKind::ProcessBanner:        return "process_banner";
    case pf_DeployReadinessKind::RegistryRegistration: return "registry_registration";
    case pf_DeployReadinessKind::RegistryQuery:        return "registry_query";
    }
    return "process_banner";
}

pf_DeployPlan resolve(const pf_ProblemDefinition& definition, const Context& context)
{
    pf_DeployPlan plan;
    plan.app = context.app;
    plan.rev = context.rev;
    plan.profile = context.profile;
    plan.problemId = definition.problemId;
    plan.rootNodeId = definition.rootNodeId;
    plan.domain = context.domain;
    plan.inforepoPort = context.inforepoPort;

    // A PROFILE IS A FILE, OR THE BUILT-IN `local`. The conductor
    // read the file the name points at before this call; an error it met is
    // the plan's one error, stated by name, and nothing is placed.
    if (context.profile != "local")
    {
        if (!context.profileError.empty())
        {
            plan.errors.push_back(context.profileError);
            return plan;
        }
        if (context.deployProfile.isLocal())
        {
            plan.errors.push_back(
                "deploy profile '" + context.profile +
                "' was not read; the conductor reads a profile file before it plans");
            return plan;
        }
        plan.deployProfile = context.deployProfile;
        plan.profile = plan.deployProfile.name;
        const pf_DeployProfileHost* conductor = plan.deployProfile.conductor();
        plan.conductorAddress = conductor == nullptr ? std::string() : conductor->address;
        plan.infoRepoAddress = plan.conductorAddress;
    }

    // THE HOST MAP (pf.hosting.host_map), read by the conductor before this
    // call. Its error is the plan's one error; with a file profile it is
    // refused -- each of the two says where a process runs.
    if (!context.hostMapFile.empty())
    {
        if (!context.hostMapError.empty())
        {
            plan.errors.push_back("pf.hosting.host_map: " + context.hostMapError);
            return plan;
        }
        if (!plan.deployProfile.isLocal())
        {
            plan.errors.push_back(
                "pf.hosting.host_map names " + context.hostMapFile + " and the deploy profile '" + plan.profile +
                "' is a file: each of the two says where a process runs; name one");
            return plan;
        }
        const std::map<std::string, std::string>::const_iterator local = context.hostMap.addressOf.find("local");
        if (local == context.hostMap.addressOf.end())
        {
            plan.errors.push_back("pf.hosting.host_map: the map names no `host local address=<A>`");
            return plan;
        }
        plan.hostMapFile = context.hostMapFile;
        plan.hostMapAddresses = context.hostMap.addressOf;
        plan.conductorAddress = local->second;
        plan.infoRepoAddress = local->second;
    }

    plan.stagingRoot = context.stagingRoot;
    if (plan.stagingRoot.empty() && !context.applicationDirectory.empty())
    {
        plan.stagingRoot =
            std::filesystem::path(context.applicationDirectory).parent_path().string();
    }

    //-----------------------------------------------------------------------
    // Walk the bindings in DEPENDENCY ORDER: masters before subproblems, and
    // within each rank in the document's own node order, which pf_ProblemInput
    // keeps in a std::map and is therefore deterministic.  The order below is
    // the harness's launch order generalized -- reg, ovr, then masters, then
    // subproblems -- and it is the order every green lane has ever used.
    //-----------------------------------------------------------------------
    struct Binding
    {
        std::string nodeId;
        pf_ServiceRole role;
        const pf_ProblemServiceBindingSpec* spec;
    };
    std::vector<Binding> masters;
    std::vector<Binding> subproblems;

    for (const auto& nodeEntry : definition.nodes)
    {
        for (const auto& serviceEntry : nodeEntry.second.services)
        {
            const Binding binding{nodeEntry.first, serviceEntry.first, &serviceEntry.second};
            if (roleIsMaster(serviceEntry.first)) masters.push_back(binding);
            else subproblems.push_back(binding);
        }
    }

    std::vector<Binding> ordered;
    ordered.insert(ordered.end(), masters.begin(), masters.end());
    ordered.insert(ordered.end(), subproblems.begin(), subproblems.end());

    //-----------------------------------------------------------------------
    // Resolve each binding's placement into ONE action, recording the whole
    // alternative chain for an auto binding whether or not the first arm wins.
    //-----------------------------------------------------------------------
    std::vector<pf_DeployAction> bindingActions;
    bool anySpawn = false;
    bool anyConditionalSpawn = false;
    std::size_t masterCursor = 0;
    std::size_t subproblemCursor = 0;

    /**
     * Turn ONE placement into one or more fully-formed actions.  Shared by the
     * plain path and by each arm of an auto chain, so an arm is described in
     * exactly the same vocabulary a stated placement is -- there is no second,
     * weaker notion of "what an alternative would have been".
     */
    const auto buildActions =
        [&](const pf_PlacementSpec& placement,
            const Binding& binding,
            const std::string& bindingName,
            std::vector<pf_DeployAction>& into) -> bool {
        pf_DeployAction action;
        action.action = kindForMode(placement.mode);
        action.serviceRole = pf_ProblemInput::toString(binding.role);
        action.binding = bindingName;
        action.domain = context.domain;
        action.inforepoPort = context.inforepoPort;

        // THE PROFILE'S SPAWN, read for this binding: a binding or a role key
        // decides it, never an instance key (the instances below are its output).
        const bool ownedByProfile =
            !plan.deployProfile.isLocal() &&
            pf_DeployProfiles::spawnFor(plan.deployProfile, std::string(), bindingName, action.serviceRole);

        switch (placement.mode)
        {
        case pf_PlacementSpec::Mode::Explicit:
            // A DOCUMENT-NAMED CHILD THE DEPLOYMENT OWNS: each id the binding
            // names becomes one spawn of that id, staged from the template with
            // its copy's id rewritten to the document's and gated on that id's
            // registration. No control plane comes with it -- wherever an
            // explicit document is placed, its control plane already runs.
            if (ownedByProfile)
            {
                if (roleIsMaster(binding.role))
                {
                    plan.errors.push_back(
                        "binding " + bindingName + " is a master whose profile placement says spawn: "
                        "this build spawns subproblem services only; the master stays attached or pool-spawned");
                    return false;
                }
                for (const std::uint64_t id : placement.explicitServiceIds)
                {
                    pf_DeployAction each = action;
                    each.action = pf_DeployActionKind::Spawn;
                    each.instance = "svc" + std::to_string(id);
                    each.binary = binaryForRole(binding.role);
                    each.queryType = typeLetterForRole(binding.role);
                    each.queryCount = 1U;
                    each.stagedDir =
                        plan.stagingRoot.empty()
                            ? std::string()
                            : (std::filesystem::path(plan.stagingRoot) / subproblemTemplate()).string();
                    each.stageServiceId = id;
                    each.args = {"-DCPSInfoRepo",
                                 "localhost:" + std::to_string(context.inforepoPort)};
                    each.readinessKind = pf_DeployReadinessKind::RegistryRegistration;
                    each.readinessDeadlineSeconds = context.registrationDeadlineSeconds;
                    each.bannerDeadlineSeconds = context.bannerDeadlineSeconds;
                    into.push_back(each);
                }
                return true;
            }
            action.serviceIds = placement.explicitServiceIds;
            action.readinessKind = pf_DeployReadinessKind::RegistryQuery;
            action.readinessDeadlineSeconds = context.registryQueryDeadlineSeconds;
            into.push_back(action);
            return true;

        case pf_PlacementSpec::Mode::Query:
            if (ownedByProfile)
            {
                plan.errors.push_back(
                    "binding " + bindingName + " is placed by a registry query and its profile placement says "
                    "spawn; spawn is for the service ids a document names");
                return false;
            }
            action.queryType = placement.query.type.empty()
                                   ? std::string(typeLetterForRole(binding.role))
                                   : placement.query.type;
            action.queryCount = placement.query.count;
            action.readinessKind = pf_DeployReadinessKind::RegistryQuery;
            action.readinessDeadlineSeconds = context.registryQueryDeadlineSeconds;
            into.push_back(action);
            return true;

        case pf_PlacementSpec::Mode::Spawn:
        {
            const std::vector<std::string>& pool =
                roleIsMaster(binding.role) ? masterPool() : subproblemPool();
            std::size_t& cursor = roleIsMaster(binding.role) ? masterCursor : subproblemCursor;

            const std::uint32_t count = placement.spawn.count == 0U ? 1U : placement.spawn.count;
            if (cursor + count > pool.size())
            {
                plan.errors.push_back(
                    "binding " + bindingName + " asks to spawn " + std::to_string(count) +
                    " process(es) but only " + std::to_string(pool.size() - cursor) +
                    " staged directory/directories of that kind remain; this build stages a "
                    "fixed pool and refuses to reuse a service id");
                return false;
            }

            // ONE ACTION PER PROCESS, so every spawned process has its own
            // directory, its own pidfile and its own deadline.  A single action
            // covering N processes would carry one clock for N failures, which
            // is exactly the shape this plan refuses.
            for (std::uint32_t index = 0; index < count; ++index)
            {
                pf_DeployAction each = action;
                each.instance = pool[cursor];
                each.binary = binaryForRole(binding.role);
                // THE TYPE LETTER A SPAWNED SERVICE WILL ANSWER AS.  Carried on
                // a spawn action too, because once the process is up and
                // registered, the binding it serves is resolved through the
                // registry like any other -- see the placement rewrite in
                // pf_Conductor::verbRunSubmit.
                each.queryType = typeLetterForRole(binding.role);
                each.queryCount = 1U;
                each.stagedDir =
                    plan.stagingRoot.empty()
                        ? std::string()
                        : (std::filesystem::path(plan.stagingRoot) / each.instance).string();
                each.args = {"-DCPSInfoRepo",
                             "localhost:" + std::to_string(context.inforepoPort)};
                each.readinessKind = pf_DeployReadinessKind::RegistryRegistration;
                each.readinessDeadlineSeconds = context.registrationDeadlineSeconds;
                each.bannerDeadlineSeconds = context.bannerDeadlineSeconds;
                into.push_back(each);
                cursor += 1U;
            }
            return true;
        }

        case pf_PlacementSpec::Mode::Auto:
            plan.errors.push_back(
                "binding " + bindingName + " holds a nested auto, which the codec refuses by "
                "name and which therefore cannot reach here");
            return false;

        // a local placement deploys no process
        case pf_PlacementSpec::Mode::Local:
            return false;
        }
        return false;
    };

    for (const Binding& binding : ordered)
    {
        const std::string bindingName =
            binding.nodeId + "/" + pf_ProblemInput::toString(binding.role);
        const pf_PlacementSpec& placement = binding.spec->placement;

        if (placement.mode != pf_PlacementSpec::Mode::Auto)
        {
            std::vector<pf_DeployAction> built;
            if (!buildActions(placement, binding, bindingName, built)) continue;
            if (placement.mode == pf_PlacementSpec::Mode::Spawn) anySpawn = true;
            bindingActions.insert(bindingActions.end(), built.begin(), built.end());
            continue;
        }

        if (placement.alternatives.empty())
        {
            plan.errors.push_back("binding " + bindingName + " is auto with no alternatives");
            continue;
        }

        // THE WHOLE CHAIN IS BUILT, not just the arm that will be tried first.
        // An operator reading a plan has to see what WOULD be tried, and the
        // supervisor needs every arm in hand to try them in order.
        pf_DeployFallbackChain chain;
        chain.binding = bindingName;
        std::vector<pf_DeployAction> armActions;
        bool armFailed = false;

        std::size_t armIndex = 0U;
        for (const pf_PlacementSpec& alternative : placement.alternatives)
        {
            std::vector<pf_DeployAction> built;
            if (!buildActions(alternative, binding, bindingName, built))
            {
                armFailed = true;
                break;
            }
            for (pf_DeployAction& one : built)
            {
                one.armProbeSeconds = context.armProbeSeconds;
                one.autoArm = armIndex;
                armActions.push_back(one);
            }
            ++armIndex;
            if (alternative.mode == pf_PlacementSpec::Mode::Spawn) anyConditionalSpawn = true;

            pf_DeployFallback fallback;
            fallback.action = kindForMode(alternative.mode);
            fallback.why = whyForAlternative(alternative);
            chain.alternatives.push_back(fallback);
        }
        if (armFailed) continue;

        plan.fallbacks.push_back(chain);

        pf_DeployAction primary = armActions.front();
        primary.autoAlternatives = armActions;
        bindingActions.push_back(primary);
    }

    if (!plan.errors.empty()) return plan;

    //-----------------------------------------------------------------------
    // THE INFRASTRUCTURE IS SPAWNED ONLY IF SOMETHING ELSE IS.
    //
    // A pure discover/attach deployment must start NOTHING -- not a service,
    // not the InfoRepo -- because everything it binds to is already running and
    // starting a second InfoRepo would split the very discovery it depends on.
    // Any spawn at all, on the other hand, needs a registry to register with
    // and an OverallProblem service to submit through, so the two come with it.
    //-----------------------------------------------------------------------
    if (anySpawn || anyConditionalSpawn)
    {
        plan.infoRepoSpawn = true;
        plan.infoRepoPort = context.inforepoPort;
        // CONDITIONAL when the only spawn in sight is an auto ARM: whether the
        // infrastructure is needed at all is not known until the arms have been
        // tried, and a plan that promised an InfoRepo it might not start would
        // be describing a different deployment from the one that runs.
        plan.infoRepoConditional = !anySpawn && anyConditionalSpawn;

        pf_DeployAction registerAction;
        registerAction.action = pf_DeployActionKind::Spawn;
        registerAction.serviceRole = "register";
        registerAction.instance = "reg";
        registerAction.binary = "pf_RegService";
        registerAction.stagedDir =
            plan.stagingRoot.empty()
                ? std::string()
                : (std::filesystem::path(plan.stagingRoot) / "reg").string();
        registerAction.args = {"-DCPSInfoRepo",
                               "localhost:" + std::to_string(context.inforepoPort)};
        registerAction.domain = context.domain;
        registerAction.inforepoPort = context.inforepoPort;
        // THE REGISTER SERVICE REGISTERS WITH NOBODY, so its banner is the only
        // readiness fact there is for it.  Naming registry_registration here
        // would be a deadlock dressed as a gate.
        registerAction.readinessKind = pf_DeployReadinessKind::ProcessBanner;
        registerAction.readinessDeadlineSeconds = context.bannerDeadlineSeconds;
        registerAction.bannerDeadlineSeconds = context.bannerDeadlineSeconds;

        pf_DeployAction overallAction = registerAction;
        overallAction.serviceRole = "overallProblem";
        overallAction.instance = "ovr";
        overallAction.binary = "pf_OvrService";
        overallAction.stagedDir =
            plan.stagingRoot.empty()
                ? std::string()
                : (std::filesystem::path(plan.stagingRoot) / "ovr").string();
        overallAction.readinessKind = pf_DeployReadinessKind::RegistryRegistration;
        overallAction.readinessDeadlineSeconds = context.registrationDeadlineSeconds;

        plan.actions.push_back(registerAction);
        plan.actions.push_back(overallAction);
    }

    plan.actions.insert(plan.actions.end(), bindingActions.begin(), bindingActions.end());

    if (plan.actions.empty())
    {
        plan.errors.push_back("the definition declares no service bindings to deploy");
    }

    //-----------------------------------------------------------------------
    // THE PLACEMENT ONTO HOSTS, under a file profile only.
    //
    // Every spawn action -- the control plane included -- is given its host,
    // its address, its provider and, for launch and ssh, where pf_Launch stages
    // from and copies to; every spawn action's args become THE FORM for ITS
    // host plus the InfoRepo's address (a transport file with
    // local_address=<address>: as -DCPSConfigFile, -ORBListenEndpoints
    // iiop://<address>:, never OpenDDS's default-address option). The control plane runs on
    // the conductor's host in this build (the Register's acknowledgement log is
    // read there); a path pf_Launch would bind a socket under is checked
    // against AF_UNIX's budget with its byte count; an argument
    // or path the remote shell would split is refused. All of it before any
    // spawn, and none of it under `local`.
    //-----------------------------------------------------------------------
    if (plan.ok() && !plan.deployProfile.isLocal())
    {
        const pf_DeployProfile& profile = plan.deployProfile;
        const std::string infoRepoArgument =
            plan.infoRepoAddress + ":" + std::to_string(context.inforepoPort);
        // The longest deploy id this plan could be started under, for the budget: a seven-digit pid, a three-digit
        // sequence and a life's token.
        const std::string widestDeployId =
            deploymentId(plan.app, plan.rev, 9999999LL, 999LL, std::string(kLifeTokenDigits, 'f'));

        const auto hasSpace = [](const std::string& text) {
            return text.find_first_of(" \t\r\n") != std::string::npos;
        };

        const auto place = [&](pf_DeployAction& action) {
            if (action.action != pf_DeployActionKind::Spawn) return;
            std::string hostName;
            const pf_DeployProfileHost* host =
                pf_DeployProfiles::hostFor(profile, action.instance, action.binding, action.serviceRole, hostName);
            if (host == nullptr)
            {
                plan.errors.push_back(
                    "placement of " + action.instance + " names host '" + hostName +
                    "', which the profile does not define");
                return;
            }
            action.host = host->name;
            action.address = host->address;
            action.provider = host->provider;
            // The placement's env map, by the key that won.
            action.env.clear();
            for (const auto& pair :
                 pf_DeployProfiles::envFor(profile, action.instance, action.binding, action.serviceRole))
            {
                action.env.emplace_back(pair.first, pair.second);
            }
            action.args = {"-DCPSConfigFile", "pf_transport.ini",
                           "-ORBListenEndpoints", "iiop://" + host->address + ":",
                           "-DCPSInfoRepo", infoRepoArgument};

            if ((action.serviceRole == "register" || action.serviceRole == "overallProblem") &&
                host->name != profile.conductorHost)
            {
                plan.errors.push_back(
                    action.instance + " (" + action.serviceRole + ") is placed on " + host->name +
                    "; the control plane runs on the conductor's host in this build (" +
                    profile.conductorHost + ")");
                return;
            }

            std::string runRoot;
            if (host->provider == "launch")
            {
                action.launcher = host->launcher.empty() ? context.launcherDefault : host->launcher;
                action.remoteStagedDir = action.stagedDir;
                runRoot = context.runRoot;
            }
            else if (host->provider == "ssh")
            {
                action.launcher = host->launcher;
                action.sshTarget = host->ssh;
                action.envScript = host->envScript;
                action.remoteStagedDir =
                    (std::filesystem::path(host->layoutRoot) / stagedSourceOf(action)).string();
                runRoot = host->runRoot;
            }
            if (host->provider == "launch" || host->provider == "ssh")
            {
                if (action.launcher.empty())
                {
                    plan.errors.push_back(
                        "no pf_Launch is known for host " + host->name + " (" + host->provider +
                        "); set its launcher in the profile");
                    return;
                }
                action.remoteRunDir =
                    (std::filesystem::path(runRoot) / "deploy-<id>" / action.instance).string();
                const std::string socketPath =
                    (std::filesystem::path(runRoot) / ("deploy-" + widestDeployId) /
                     (action.instance + ".pfl.sock"))
                        .string();
                if (socketPath.size() > kSocketPathLimit)
                {
                    plan.errors.push_back(
                        "the pf_Launch socket of " + action.instance + " on " + host->name +
                        " would be " + std::to_string(socketPath.size()) + " bytes (" + socketPath +
                        "), over AF_UNIX's budget of " + std::to_string(kSocketPathLimit) +
                        "; use a shorter runRoot");
                    return;
                }
            }
            if (host->provider == "ssh")
            {
                for (const std::string* text : {&action.launcher, &action.remoteStagedDir,
                                                &action.remoteRunDir, &action.envScript,
                                                &action.sshTarget})
                {
                    if (hasSpace(*text))
                    {
                        plan.errors.push_back(
                            "a path of " + action.instance + " on " + host->name + " carries a space (" +
                            *text + "), which the remote shell would split");
                        return;
                    }
                }
                for (const std::string& argument : action.args)
                {
                    if (hasSpace(argument))
                    {
                        plan.errors.push_back(
                            "an argument of " + action.instance + " on " + host->name +
                            " carries a space (" + argument + "), which the remote shell would split");
                        return;
                    }
                }
                // An env value goes on the launcher's line as
                // `--env NAME=VALUE`, under the same rule.
                for (const std::pair<std::string, std::string>& pair : action.env)
                {
                    if (hasSpace(pair.first + "=" + pair.second))
                    {
                        plan.errors.push_back(
                            "an env value of " + action.instance + " on " + host->name + " carries a space (" +
                            pair.first + "=" + pair.second + "), which the remote shell would split");
                        return;
                    }
                }
            }
        };

        for (pf_DeployAction& action : plan.actions)
        {
            place(action);
            for (pf_DeployAction& alternative : action.autoAlternatives) place(alternative);
        }
        if (!plan.errors.empty()) plan.actions.clear();
    }

    //-----------------------------------------------------------------------
    // THE PLACEMENT FROM A HOST MAP (pf.hosting.host_map), under `local`.
    //
    // A spawn the map leaves on `local` -- the control plane always -- is
    // given the local host's address and THE FORM for it, exactly as a file
    // profile's `local` provider gives it. A spawn the map places on another
    // host is STATED, NOT STARTED: the action becomes `attach` with the host
    // and its address, nothing is staged or signalled for it here, and its
    // readiness is the submission's own registry query. The Register and the
    // OverallProblem service are never placed: refused by name.
    //-----------------------------------------------------------------------
    if (plan.ok() && !plan.hostMapFile.empty())
    {
        const std::string infoRepoArgument =
            plan.infoRepoAddress + ":" + std::to_string(context.inforepoPort);
        const auto place = [&](pf_DeployAction& action) {
            if (action.action != pf_DeployActionKind::Spawn) return;
            const std::string hostName =
                pf_HostMap::hostOf(context.hostMap, action.instance, action.stageServiceId);
            const std::map<std::string, std::string>::const_iterator address =
                context.hostMap.addressOf.find(hostName);
            if (address == context.hostMap.addressOf.end())
            {
                plan.errors.push_back(
                    "pf.hosting.host_map places " + action.instance + " on " + hostName +
                    ", a host it does not define");
                return;
            }
            action.host = hostName;
            action.address = address->second;
            if (hostName == "local")
            {
                action.provider = "local";
                action.args = {"-DCPSConfigFile", "pf_transport.ini",
                               "-ORBListenEndpoints", "iiop://" + action.address + ":",
                               "-DCPSInfoRepo", infoRepoArgument};
                return;
            }
            if (action.serviceRole == "register" || action.serviceRole == "overallProblem")
            {
                plan.errors.push_back(
                    "pf.hosting.host_map places " + action.instance + " (" + action.serviceRole + ") on " +
                    hostName + "; the control plane runs where the map is read");
                return;
            }
            action.action = pf_DeployActionKind::Attach;
            action.args.clear();
            if (action.stageServiceId != 0U) action.serviceIds = {action.stageServiceId};
            action.readinessKind = pf_DeployReadinessKind::RegistryQuery;
            action.readinessDeadlineSeconds = context.registryQueryDeadlineSeconds;
            action.bannerDeadlineSeconds = 0;
        };
        for (pf_DeployAction& action : plan.actions)
        {
            place(action);
            for (pf_DeployAction& alternative : action.autoAlternatives) place(alternative);
        }
        if (!plan.errors.empty()) plan.actions.clear();
    }

    //-----------------------------------------------------------------------
    // THE PARENT-AND-CHILD PAIRS among the spawned instances, one per
    // boundary: the parent node's master instance and the child node's master
    // instance when the child is a mid, else its subproblem instance. The
    // supervisor's pair pre-flight reads them once every row is ready.
    //-----------------------------------------------------------------------
    if (plan.ok())
    {
        std::map<std::string, std::vector<std::string>> mastersOf;
        std::map<std::string, std::vector<std::string>> leavesOf;
        // An instance of this plan: one it spawns, or one a host map states on another host.
        const auto isInstance = [&plan](const pf_DeployAction& action) {
            if (action.binding.empty()) return false;
            if (action.action == pf_DeployActionKind::Spawn) return true;
            return !plan.hostMapFile.empty() && !action.host.empty() && !action.instance.empty();
        };
        for (const pf_DeployAction& action : plan.actions)
        {
            if (!isInstance(action)) continue;
            const std::string node = action.binding.substr(0U, action.binding.find('/'));
            (action.binary == "pf_RmpService" ? mastersOf : leavesOf)[node].push_back(action.instance);
        }
        for (const auto& boundary : definition.boundaries)
        {
            const auto parents = mastersOf.find(boundary.second.parentNodeId);
            if (parents == mastersOf.end()) continue;
            const auto childMasters = mastersOf.find(boundary.second.childNodeId);
            const auto childLeaves = leavesOf.find(boundary.second.childNodeId);
            const std::vector<std::string>* children =
                childMasters != mastersOf.end() ? &childMasters->second
                    : (childLeaves != leavesOf.end() ? &childLeaves->second : nullptr);
            if (children == nullptr) continue;
            for (const std::string& parent : parents->second)
            {
                for (const std::string& child : *children) plan.pairs.emplace_back(parent, child);
            }
        }
        // THE DISTRIBUTION PAIRS: the OverallProblem service with every master
        // and every subproblem service this plan spawns -- a module travels on
        // each, and a stand-up can leave one without its link exactly as it
        // can a parent and a child (measured: one of 64 leaves of an
        // 82-service stand-up; the module's own gate named it 30 s into the
        // submission, which ended there).
        bool spawnsOverallProblem = false;
        for (const pf_DeployAction& action : plan.actions)
        {
            if (action.action == pf_DeployActionKind::Spawn && action.serviceRole == "overallProblem") spawnsOverallProblem = true;
        }
        if (spawnsOverallProblem)
        {
            for (const pf_DeployAction& action : plan.actions)
            {
                if (!isInstance(action)) continue;
                plan.pairs.emplace_back("ovr", action.instance);
            }
        }
    }

    //-----------------------------------------------------------------------
    // THE DISCOVERY FORM (pf.transport.discovery).
    //
    // `repository`: the plan above, unchanged. `rtps`: no DCPSInfoRepo is
    // spawned, and every spawn -- the control plane included -- takes
    // `-DCPSConfigFile pf_rtps.ini`, a file the supervisor writes into the
    // spawn's private copy. Its text is the multicast form on one host with
    // no peers file, and the unicast-peers form (pf_TransportRtps.h) when
    // pf.transport.peers names a file or a profile names hosts: then each
    // host's file pins every endpoint to that host's address and names every
    // host's SPDP ports. Refused by name: a peers file that could not be read,
    // a peers line the configuration reader would cut, and a host started
    // through pf_Launch, which does not carry the file in this build.
    //-----------------------------------------------------------------------
    plan.discovery = context.discovery;
    if (plan.ok() && context.discovery == "rtps")
    {
        if (!context.peersError.empty())
        {
            plan.errors.push_back("pf.transport.peers: " + context.peersError);
            plan.actions.clear();
            return plan;
        }
        plan.infoRepoSpawn = false;
        plan.infoRepoConditional = false;

        // The hosts the peers line names: the peers file's, else -- under a
        // file profile -- the profile's hosts with the participants this plan
        // spawns on each.
        std::vector<pf_RtpsPeerHost> peers = context.peers;
        if (peers.empty() && !plan.deployProfile.isLocal())
        {
            for (const auto& host : plan.deployProfile.hosts)
            {
                pf_RtpsPeerHost peer;
                peer.address = host.second.address;
                for (const pf_DeployAction& action : plan.actions)
                {
                    if (action.action == pf_DeployActionKind::Spawn && action.host == host.first) peer.participants += 1;
                }
                peers.push_back(peer);
            }
        }
        // Under a host map with no peers file: the map's hosts, each with the
        // services this plan states on it (started here or elsewhere).
        if (peers.empty() && !plan.hostMapFile.empty())
        {
            for (const std::pair<const std::string, std::string>& host : plan.hostMapAddresses)
            {
                pf_RtpsPeerHost peer;
                peer.address = host.second;
                for (const pf_DeployAction& action : plan.actions)
                {
                    if (action.host == host.first) peer.participants += 1;
                }
                peers.push_back(peer);
            }
        }
        plan.rtpsForm = peers.empty() ? "multicast" : "unicast_peers";
        plan.rtpsPeerAddresses = peers.empty() ? 0L : pf_TransportRtps::peerAddressCount(peers);

        const auto fileFor = [&](const std::string& hostName, const std::string& address) -> bool {
            if (plan.rtpsIniByHost.find(hostName) != plan.rtpsIniByHost.end()) return true;
            std::string text;
            std::string error;
            if (!pf_TransportRtps::rtpsIniText(
                    plan.domain, context.domainGain, context.resendPeriodSeconds,
                    peers.empty() ? std::string() : address, peers, 0, text, error))
            {
                plan.errors.push_back("pf.transport.discovery=rtps: " + error);
                return false;
            }
            plan.rtpsIniByHost.emplace(hostName, text);
            plan.discoveryBytesPerSecond = pf_TransportRtps::discoveryBytesPerSecond(text);
            return true;
        };

        const auto toRtps = [&](pf_DeployAction& action) {
            if (action.action != pf_DeployActionKind::Spawn) return;
            if (action.provider == "launch" || action.provider == "ssh")
            {
                plan.errors.push_back(
                    "pf.transport.discovery=rtps: " + action.instance + " on " + action.host + " (" +
                    action.provider + ") is started through pf_Launch, which does not carry the RTPS "
                    "configuration file in this build; the conductor's RTPS form is built for its own "
                    "host's spawns (provider local)");
                return;
            }
            const std::string address =
                !action.address.empty() ? action.address
                    : (!plan.conductorAddress.empty() ? plan.conductorAddress : context.localAddress);
            if (!fileFor(action.host, address)) return;
            action.args = {"-DCPSConfigFile", "pf_rtps.ini"};
        };
        for (pf_DeployAction& action : plan.actions)
        {
            toRtps(action);
            for (pf_DeployAction& alternative : action.autoAlternatives) toRtps(alternative);
        }
        // The conductor's own host's file, for its own pf_App children, even
        // when this plan spawns nothing there.
        if (plan.errors.empty())
        {
            fileFor(std::string(), !plan.conductorAddress.empty() ? plan.conductorAddress : context.localAddress);
        }
        if (!plan.errors.empty())
        {
            plan.actions.clear();
            plan.rtpsIniByHost.clear();
        }
    }
    return plan;
}

std::string lifeToken()
{
    std::random_device source;
    const std::uint32_t value = static_cast<std::uint32_t>(source());
    char digits[kLifeTokenDigits + 1U];
    std::snprintf(digits, sizeof(digits), "%08x", static_cast<unsigned>(value));
    return std::string(digits);
}

std::string deploymentId(const std::string& app, std::int64_t rev, long long pid, long long sequence,
                         const std::string& token)
{
    return app + "-r" + std::to_string(rev) + "-" + std::to_string(pid) + "." + std::to_string(sequence) + "-" + token;
}

void bindDeployId(pf_DeployPlan& plan, const std::string& deployId)
{
    const std::string token = "<id>";
    const auto bind = [&](pf_DeployAction& action) {
        const std::size_t at = action.remoteRunDir.find(token);
        if (at != std::string::npos) action.remoteRunDir.replace(at, token.size(), deployId);
    };
    for (pf_DeployAction& action : plan.actions)
    {
        bind(action);
        for (pf_DeployAction& alternative : action.autoAlternatives) bind(alternative);
    }
}

namespace
{

/**
 * One action as JSON.  `includeChain` is false for an alternative, because the
 * codec refuses a nested auto by name and an arm therefore never carries a
 * chain of its own -- one level, stated once.
 */
pf_JsonValue actionJson(const pf_DeployAction& action, bool includeChain)
{
    pf_JsonValue::Object readiness;
    readiness.emplace(
        "kind", pf_JsonValue(std::string(pf_DeployPlanner::toString(action.readinessKind))));
    readiness.emplace(
        "deadlineSeconds",
        pf_JsonValue(static_cast<std::int64_t>(action.readinessDeadlineSeconds)));
    if (action.bannerDeadlineSeconds > 0)
    {
        readiness.emplace(
            "bannerDeadlineSeconds",
            pf_JsonValue(static_cast<std::int64_t>(action.bannerDeadlineSeconds)));
    }

    pf_JsonValue::Object entry;
    entry.emplace("action", pf_JsonValue(std::string(pf_DeployPlanner::toString(action.action))));
    entry.emplace("serviceRole", pf_JsonValue(action.serviceRole));
    entry.emplace("binding", pf_JsonValue(action.binding));
    entry.emplace("binary", pf_JsonValue(action.binary));
    entry.emplace("stagedDir", pf_JsonValue(action.stagedDir));
    entry.emplace("instance", pf_JsonValue(action.instance));
    entry.emplace("args", stringArray(action.args));
    entry.emplace("domain", pf_JsonValue(static_cast<std::int64_t>(action.domain)));
    entry.emplace("inforepoPort", pf_JsonValue(static_cast<std::int64_t>(action.inforepoPort)));
    entry.emplace("serviceIds", idArray(action.serviceIds));
    if (!action.queryType.empty())
    {
        entry.emplace("queryType", pf_JsonValue(action.queryType));
        entry.emplace("queryCount", pf_JsonValue(static_cast<std::int64_t>(action.queryCount)));
    }
    if (action.stageServiceId != 0U)
    {
        entry.emplace("stageServiceId", pf_JsonValue(static_cast<std::int64_t>(action.stageServiceId)));
    }
    if (action.armProbeSeconds > 0)
    {
        entry.emplace(
            "armProbeSeconds", pf_JsonValue(static_cast<std::int64_t>(action.armProbeSeconds)));
    }
    // The host fields, only where a profile placed the action --
    // so a `local` plan prints none of them.
    if (!action.provider.empty() || !action.host.empty())
    {
        entry.emplace("host", pf_JsonValue(action.host));
        entry.emplace("address", pf_JsonValue(action.address));
        // No provider for an action a host map states on another host: this
        // deployment does not start it.
        if (!action.provider.empty()) entry.emplace("provider", pf_JsonValue(action.provider));
        if (!action.launcher.empty()) entry.emplace("launcher", pf_JsonValue(action.launcher));
        if (!action.remoteStagedDir.empty())
        {
            entry.emplace("remoteStagedDir", pf_JsonValue(action.remoteStagedDir));
        }
        if (!action.remoteRunDir.empty()) entry.emplace("remoteRunDir", pf_JsonValue(action.remoteRunDir));
        if (!action.sshTarget.empty()) entry.emplace("sshTarget", pf_JsonValue(action.sshTarget));
        if (!action.envScript.empty()) entry.emplace("envScript", pf_JsonValue(action.envScript));
    }
    // The env map, only where a placement carries one.
    if (!action.env.empty())
    {
        pf_JsonValue::Object env;
        for (const std::pair<std::string, std::string>& pair : action.env) env.emplace(pair.first, pf_JsonValue(pair.second));
        entry.emplace("env", pf_JsonValue(std::move(env)));
    }
    entry.emplace("readiness", pf_JsonValue(std::move(readiness)));

    if (includeChain && !action.autoAlternatives.empty())
    {
        pf_JsonValue::Array chain;
        chain.reserve(action.autoAlternatives.size());
        for (const pf_DeployAction& alternative : action.autoAlternatives)
        {
            chain.emplace_back(actionJson(alternative, false));
        }
        entry.emplace("autoAlternatives", pf_JsonValue(std::move(chain)));
    }
    return pf_JsonValue(std::move(entry));
}

} // namespace

pf_JsonValue toJson(const pf_DeployPlan& plan)
{
    pf_JsonValue::Array actions;
    actions.reserve(plan.actions.size());
    for (const pf_DeployAction& action : plan.actions)
    {
        actions.emplace_back(actionJson(action, true));
    }

    pf_JsonValue::Array fallbacks;
    fallbacks.reserve(plan.fallbacks.size());
    for (const pf_DeployFallbackChain& chain : plan.fallbacks)
    {
        pf_JsonValue::Array alternatives;
        for (const pf_DeployFallback& alternative : chain.alternatives)
        {
            pf_JsonValue::Object object;
            object.emplace("action", pf_JsonValue(std::string(toString(alternative.action))));
            object.emplace("why", pf_JsonValue(alternative.why));
            if (!alternative.outcome.empty())
            {
                object.emplace("outcome", pf_JsonValue(alternative.outcome));
            }
            alternatives.emplace_back(pf_JsonValue(std::move(object)));
        }
        pf_JsonValue::Object object;
        object.emplace("binding", pf_JsonValue(chain.binding));
        object.emplace("alternatives", pf_JsonValue(std::move(alternatives)));
        fallbacks.emplace_back(pf_JsonValue(std::move(object)));
    }

    pf_JsonValue::Object infoRepo;
    infoRepo.emplace("spawn", pf_JsonValue(plan.infoRepoSpawn));
    infoRepo.emplace("port", pf_JsonValue(static_cast<std::int64_t>(plan.infoRepoPort)));
    // CONDITIONAL IS SAID OUT LOUD.  "spawn: true, conditional: true" means the
    // InfoRepo comes up only if no earlier arm of an auto binding resolves; a
    // plan that printed a bare true would be promising a process it might never
    // start.
    infoRepo.emplace("conditional", pf_JsonValue(plan.infoRepoConditional));
    // Under a file profile the InfoRepo binds the conductor's
    // address, and the plan says so; `local` prints neither field.
    if (!plan.deployProfile.isLocal())
    {
        infoRepo.emplace("host", pf_JsonValue(plan.deployProfile.infoRepoHost));
        infoRepo.emplace("address", pf_JsonValue(plan.infoRepoAddress));
    }

    pf_JsonValue::Object document;
    document.emplace("app", pf_JsonValue(plan.app));
    document.emplace("rev", pf_JsonValue(plan.rev));
    document.emplace("profile", pf_JsonValue(plan.profile));
    if (!plan.deployProfile.isLocal())
    {
        document.emplace("profileFile", pf_JsonValue(plan.deployProfile.file));
        document.emplace("conductorHost", pf_JsonValue(plan.deployProfile.conductorHost));
        document.emplace("hosts", pf_DeployProfiles::hostsJson(plan.deployProfile));
        document.emplace("onChannelLoss", pf_JsonValue(plan.deployProfile.onChannelLoss));
    }
    document.emplace("problemId", pf_JsonValue(plan.problemId));
    document.emplace("rootNodeId", pf_JsonValue(plan.rootNodeId));
    document.emplace("domain", pf_JsonValue(static_cast<std::int64_t>(plan.domain)));
    document.emplace("inforepoPort", pf_JsonValue(static_cast<std::int64_t>(plan.inforepoPort)));
    document.emplace("stagingRoot", pf_JsonValue(plan.stagingRoot));
    document.emplace("infoRepo", pf_JsonValue(std::move(infoRepo)));
    // THE HOST MAP, said only when one is named.
    if (!plan.hostMapFile.empty())
    {
        pf_JsonValue::Object hosts;
        for (const std::pair<const std::string, std::string>& host : plan.hostMapAddresses)
        {
            hosts.emplace(host.first, pf_JsonValue(host.second));
        }
        pf_JsonValue::Object hostMap;
        hostMap.emplace("file", pf_JsonValue(plan.hostMapFile));
        hostMap.emplace("hosts", pf_JsonValue(std::move(hosts)));
        hostMap.emplace("infoRepoAddress", pf_JsonValue(plan.infoRepoAddress));
        document.emplace("hostMap", pf_JsonValue(std::move(hostMap)));
    }
    // THE DISCOVERY FORM, said only when it is not the repository's, so a
    // repository plan prints the bytes it always printed.
    if (plan.discovery == "rtps")
    {
        pf_JsonValue::Object rtps;
        rtps.emplace("file", pf_JsonValue(std::string("pf_rtps.ini")));
        rtps.emplace("form", pf_JsonValue(plan.rtpsForm));
        rtps.emplace("peerAddresses", pf_JsonValue(static_cast<std::int64_t>(plan.rtpsPeerAddresses)));
        rtps.emplace("discoveryBytesPerSecond", pf_JsonValue(plan.discoveryBytesPerSecond));
        document.emplace("discovery", pf_JsonValue(plan.discovery));
        document.emplace("rtps", pf_JsonValue(std::move(rtps)));
    }
    // (The parent-and-child pairs are not printed here: a plan under the
    // repository form prints the bytes it always printed. The supervisor's
    // status carries them, in its pairPreflight record.)
    document.emplace("actions", pf_JsonValue(std::move(actions)));
    document.emplace("actionCount", pf_JsonValue(static_cast<std::int64_t>(plan.actions.size())));
    document.emplace("fallbacks", pf_JsonValue(std::move(fallbacks)));
    document.emplace("errors", stringArray(plan.errors));
    return pf_JsonValue(std::move(document));
}


std::string toText(const pf_DeployPlan& plan)
{
    std::ostringstream out;
    out << "plan " << plan.app << "@" << plan.rev << "  profile " << plan.profile << "\n"
        << "  problem      " << plan.problemId << "  root " << plan.rootNodeId << "\n"
        << "  domain       " << plan.domain << " / inforepo port " << plan.inforepoPort << "\n";
    if (plan.discovery == "rtps")
    {
        // No InfoRepo under RTPS discovery; the form and what it costs instead.
        out << "  discovery    rtps (" << plan.rtpsForm << "; every spawn takes -DCPSConfigFile pf_rtps.ini";
        if (plan.rtpsPeerAddresses > 0) out << "; " << plan.rtpsPeerAddresses << " peer addresses";
        out << "; no InfoRepo)\n";
    }
    else
    {
        out << "  infoRepo     " << (plan.infoRepoSpawn ? "spawn" : "expected to be running");
        if (!plan.deployProfile.isLocal())
        {
            out << " on " << plan.deployProfile.infoRepoHost << " (" << plan.infoRepoAddress << ")";
        }
        out << "\n";
    }
    if (!plan.deployProfile.isLocal())
    {
        out << "  profileFile  " << plan.deployProfile.file << "\n"
            << "  conductor    " << plan.deployProfile.conductorHost << "  onChannelLoss "
            << plan.deployProfile.onChannelLoss << "\n";
        for (const auto& entry : plan.deployProfile.hosts)
        {
            out << "  host         " << entry.first << "  " << entry.second.address << "  "
                << entry.second.provider;
            if (!entry.second.ssh.empty()) out << "  ssh " << entry.second.ssh;
            out << "\n";
        }
    }

    if (!plan.hostMapFile.empty())
    {
        out << "  hostMap      " << plan.hostMapFile << "\n";
        for (const std::pair<const std::string, std::string>& host : plan.hostMapAddresses)
        {
            out << "  host         " << host.first << "  " << host.second
                << (host.first == "local" ? "  (this host)" : "  (stated, not started from here)") << "\n";
        }
    }

    if (!plan.errors.empty())
    {
        out << "  REFUSED\n";
        for (const std::string& error : plan.errors) out << "    " << error << "\n";
        return out.str();
    }

    out << "  actions      " << plan.actions.size() << "\n";
    for (const pf_DeployAction& action : plan.actions)
    {
        out << "    " << toString(action.action) << "  " << action.serviceRole;
        if (!action.instance.empty()) out << " [" << action.instance << "]";
        if (!action.binding.empty()) out << "  " << action.binding;
        // The host beside each instance, under a file profile.
        if (!action.provider.empty())
        {
            out << "  host " << action.host << " (" << action.provider << ")";
        }
        else if (!action.host.empty())
        {
            out << "  host " << action.host << " (" << action.address << "; not started from here)";
        }
        out << "\n      readiness  " << toString(action.readinessKind) << ", deadline "
            << action.readinessDeadlineSeconds << "s";
        if (action.bannerDeadlineSeconds > 0)
        {
            out << " (banner " << action.bannerDeadlineSeconds << "s)";
        }
        out << "\n";
    }

    for (const pf_DeployFallbackChain& chain : plan.fallbacks)
    {
        out << "  fallbacks for " << chain.binding << "\n";
        for (const pf_DeployFallback& alternative : chain.alternatives)
        {
            out << "    " << toString(alternative.action) << " -- " << alternative.why << "\n";
        }
    }
    return out.str();
}

} // namespace pf_DeployPlanner

bool pf_DeployPlacementFor(const std::vector<const pf_DeployAction*>& actions, pf_JsonValue& placement)
{
    std::vector<std::uint64_t> attachedIds;
    for (const pf_DeployAction* action : actions)
    {
        if (action->action == pf_DeployActionKind::Discover)
        {
            const pf_JsonValue* pf_Alternatives = placement.find("auto");
            if (pf_Alternatives == nullptr || !pf_Alternatives->isArray() ||
                action->autoArm >= pf_Alternatives->asArray().size()) return false;
            pf_JsonValue pf_Resolved = pf_Alternatives->asArray()[action->autoArm];
            const pf_JsonValue* pf_Query = pf_Resolved.find("query");
            if (pf_Query == nullptr || !pf_Query->isObject()) return false;
            placement = std::move(pf_Resolved);
            return true;
        }
        if (!action->serviceIds.empty())
        {
            attachedIds.insert(attachedIds.end(), action->serviceIds.begin(), action->serviceIds.end());
        }
        else if (action->action == pf_DeployActionKind::Spawn && action->stageServiceId != 0U)
        {
            attachedIds.push_back(action->stageServiceId);
        }
        else
        {
            return false;
        }
    }
    if (actions.empty()) return false;
    placement = pf_JsonValue::object();
    if (!attachedIds.empty())
    {
        pf_JsonValue::Array ids;
        for (const std::uint64_t id : attachedIds) ids.emplace_back(pf_JsonValue(static_cast<std::int64_t>(id)));
        pf_JsonValue::Object explicitBlock;
        explicitBlock.emplace("serviceIds", pf_JsonValue(std::move(ids)));
        placement.asObject().emplace("explicit", pf_JsonValue(std::move(explicitBlock)));
        return true;
    }
    return false;
}
