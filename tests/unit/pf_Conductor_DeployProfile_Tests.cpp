//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// THE DEPLOY PROFILE'S UNIT.
//
// Three claims, each against the plan a real document resolves to:
//
//   THE LOCAL GOLDEN.  Under the built-in profile `local` the plan of wb002's
//   spawn document is BYTE FOR BYTE the plan `pf deploy plan --json` prints
//   with no profile: the golden below is a captured baseline run (wb-spawn by
//   hand on domain 272 / port 12472, its staging root /tmp/net3b/base -- a
//   path this test uses as a string and never opens).
//   A profile that leaked one field into the local plan fails here.
//
//   THE TWO-HOST PLAN.  Under a pf.deploy_profile.v1 file placing every
//   priceSubproblem on a second host over ssh, every action carries its host,
//   address and provider, every spawn action's args are THE FORM for its host
//   plus the InfoRepo's address, the ssh actions carry their launcher, staged
//   and run directories, target and env script, and the plan's head carries
//   the profile's file, hosts and loss policy.
//
//   THE ERRORS, BY NAME.  Each defect the profile reader or the resolver refuses, one
//   per case, matched on the words an operator reads.
//
// DDS-free: pf_conductor_deployplan and nothing else, exactly as
// pf_Conductor_Supervisor_Tests' plan cases are.

#include "pf_Conductor_DeployPlan.h"
#include "pf_Conductor_DeployProfile.h"
#include "pf_Json.h"
#include "pf_ProblemInput.h"

#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

namespace
{

int g_Checks = 0;
int g_Failures = 0;

void check(bool condition, const std::string& what)
{
    ++g_Checks;
    if (condition)
    {
        std::cout << "ok    " << what << "\n";
        return;
    }
    ++g_Failures;
    std::cout << "FAIL  " << what << "\n";
}

void checkEqual(const std::string& actual, const std::string& expected, const std::string& what)
{
    ++g_Checks;
    if (actual == expected)
    {
        std::cout << "ok    " << what << "\n";
        return;
    }
    ++g_Failures;
    std::cout << "FAIL  " << what << "\n"
              << "        expected: " << expected << "\n"
              << "        actual  : " << actual << "\n";
}

/** The first line at which two texts differ, for a golden miss. */
std::string firstDifference(const std::string& actual, const std::string& expected)
{
    std::size_t line = 1U;
    std::size_t at = 0U;
    while (at < actual.size() && at < expected.size() && actual[at] == expected[at])
    {
        if (actual[at] == '\n') ++line;
        ++at;
    }
    const auto around = [&](const std::string& text) {
        const std::size_t from = text.rfind('\n', at == 0U ? 0U : at - 1U);
        const std::size_t to = text.find('\n', at);
        return text.substr(from == std::string::npos ? 0U : from + 1U,
                           (to == std::string::npos ? text.size() : to) -
                               (from == std::string::npos ? 0U : from + 1U));
    };
    return "line " + std::to_string(line) + ": actual [" + around(actual) + "] expected [" +
           around(expected) + "]";
}

// The baseline's plan, VERBATIM (its out/plan.json).
const char* const kLocalGolden = R"json({
  "actionCount": 6,
  "actions": [
    {
      "action": "spawn",
      "args": [
        "-DCPSInfoRepo",
        "localhost:12472"
      ],
      "binary": "pf_RegService",
      "binding": "",
      "domain": 272,
      "inforepoPort": 12472,
      "instance": "reg",
      "readiness": {
        "bannerDeadlineSeconds": 30,
        "deadlineSeconds": 30,
        "kind": "process_banner"
      },
      "serviceIds": [],
      "serviceRole": "register",
      "stagedDir": "/tmp/net3b/base/reg"
    },
    {
      "action": "spawn",
      "args": [
        "-DCPSInfoRepo",
        "localhost:12472"
      ],
      "binary": "pf_OvrService",
      "binding": "",
      "domain": 272,
      "inforepoPort": 12472,
      "instance": "ovr",
      "readiness": {
        "bannerDeadlineSeconds": 30,
        "deadlineSeconds": 60,
        "kind": "registry_registration"
      },
      "serviceIds": [],
      "serviceRole": "overallProblem",
      "stagedDir": "/tmp/net3b/base/ovr"
    },
    {
      "action": "spawn",
      "args": [
        "-DCPSInfoRepo",
        "localhost:12472"
      ],
      "binary": "pf_RmpService",
      "binding": "fleet/priceMaster",
      "domain": 272,
      "inforepoPort": 12472,
      "instance": "rmp",
      "queryCount": 1,
      "queryType": "R",
      "readiness": {
        "bannerDeadlineSeconds": 30,
        "deadlineSeconds": 60,
        "kind": "registry_registration"
      },
      "serviceIds": [],
      "serviceRole": "priceMaster",
      "stagedDir": "/tmp/net3b/base/rmp"
    },
    {
      "action": "spawn",
      "args": [
        "-DCPSInfoRepo",
        "localhost:12472"
      ],
      "binary": "pf_SubService",
      "binding": "vehicle_1/priceSubproblem",
      "domain": 272,
      "inforepoPort": 12472,
      "instance": "sub1",
      "queryCount": 1,
      "queryType": "S",
      "readiness": {
        "bannerDeadlineSeconds": 30,
        "deadlineSeconds": 60,
        "kind": "registry_registration"
      },
      "serviceIds": [],
      "serviceRole": "priceSubproblem",
      "stagedDir": "/tmp/net3b/base/sub1"
    },
    {
      "action": "spawn",
      "args": [
        "-DCPSInfoRepo",
        "localhost:12472"
      ],
      "binary": "pf_SubService",
      "binding": "vehicle_2/priceSubproblem",
      "domain": 272,
      "inforepoPort": 12472,
      "instance": "sub2",
      "queryCount": 1,
      "queryType": "S",
      "readiness": {
        "bannerDeadlineSeconds": 30,
        "deadlineSeconds": 60,
        "kind": "registry_registration"
      },
      "serviceIds": [],
      "serviceRole": "priceSubproblem",
      "stagedDir": "/tmp/net3b/base/sub2"
    },
    {
      "action": "spawn",
      "args": [
        "-DCPSInfoRepo",
        "localhost:12472"
      ],
      "binary": "pf_SubService",
      "binding": "vehicle_3/priceSubproblem",
      "domain": 272,
      "inforepoPort": 12472,
      "instance": "sub3",
      "queryCount": 1,
      "queryType": "S",
      "readiness": {
        "bannerDeadlineSeconds": 30,
        "deadlineSeconds": 60,
        "kind": "registry_registration"
      },
      "serviceIds": [],
      "serviceRole": "priceSubproblem",
      "stagedDir": "/tmp/net3b/base/sub3"
    }
  ],
  "app": "wb002.spawn",
  "domain": 272,
  "errors": [],
  "fallbacks": [],
  "infoRepo": {
    "conditional": false,
    "port": 12472,
    "spawn": true
  },
  "inforepoPort": 12472,
  "problemId": "wb_002_spawn",
  "profile": "local",
  "rev": 1,
  "rootNodeId": "fleet",
  "stagingRoot": "/tmp/net3b/base"
}
)json";

pf_ProblemDefinition readWb002Spawn()
{
    const std::filesystem::path fixture =
        std::filesystem::path(PF_DEPLOYPROFILE_SOURCE_DIR) / "tests" / "fixtures" / "wb002";
    pf_ProblemDefinition definition;
    pf_ProblemInput_Report report;
    pf_ProblemInput_Options options;
    // As the conductor reads a stored revision: the topology and the
    // placements decide a plan; no model file is opened.
    options.resolveExternalResources = false;
    options.sourceRoot = fixture.string();
    pf_ProblemInput::readProblemFile(
        (fixture / "Wb_002_spawn.problem.json").string(), definition, report, options);
    return definition;
}

pf_DeployPlanner::Context baselineContext()
{
    pf_DeployPlanner::Context context;
    context.app = "wb002.spawn";
    context.rev = 1;
    context.stagingRoot = "/tmp/net3b/base";
    context.applicationDirectory = "/tmp/net3b/base/app";
    context.domain = 272;
    context.inforepoPort = 12472;
    return context;
}

const char* const kLan2 = R"json(
{ "schemaVersion": "pf.deploy_profile.v1", "name": "lan2", "conductorHost": "hosta",
  "hosts": {
    "hosta": { "address": "198.51.100.3", "provider": "local" },
    "hostb": { "address": "198.51.100.4", "provider": "ssh", "ssh": "hostb",
                "layoutRoot": "/tmp/net3b_nuc/src",
                "runRoot": "/tmp/net3b_nuc/runs",
                "envScript": "/opt/pf/env.sh" } },
  "placements": { "priceSubproblem": "hostb" },
  "defaultHost": "hosta", "infoRepo": { "host": "hosta" }, "onChannelLoss": "keep" }
)json";

bool parseProfile(const std::string& text, pf_DeployProfile& profile, std::string& error)
{
    pf_JsonValue document;
    if (!pf_Json::parse(text, document))
    {
        error = "the test's own JSON does not parse";
        return false;
    }
    return pf_DeployProfiles::parse(document, "/tmp/net3b/profile_pass.json", profile, error);
}

const pf_DeployAction* actionNamed(const pf_DeployPlan& plan, const std::string& instance)
{
    for (const pf_DeployAction& action : plan.actions)
    {
        if (action.instance == instance) return &action;
    }
    return nullptr;
}

std::string joined(const std::vector<std::string>& values)
{
    std::string out;
    for (const std::string& value : values)
    {
        if (!out.empty()) out += " ";
        out += value;
    }
    return out;
}

//==========================================================================
// 1 -- the local golden
//==========================================================================

void testLocalGolden()
{
    std::cout << "\n-- profile local: the plan is byte for byte the baseline's --\n";

    const pf_ProblemDefinition definition = readWb002Spawn();
    check(!definition.rootNodeId.empty(), "golden: the wb002 spawn fixture read (root " + definition.rootNodeId + ")");

    const pf_DeployPlan plan = pf_DeployPlanner::resolve(definition, baselineContext());
    check(plan.ok(), "golden: the local plan resolves");
    check(plan.deployProfile.isLocal(), "golden: the plan's profile is the built-in local");

    const std::string actual = pf_DeployPlanner::toJson(plan).dump(2) + "\n";
    const std::string expected = kLocalGolden;
    ++g_Checks;
    if (actual == expected)
    {
        std::cout << "ok    golden: toJson(plan).dump(2) is BYTE FOR BYTE the baseline's plan.json ("
                  << actual.size() << " bytes)\n";
    }
    else
    {
        ++g_Failures;
        std::cout << "FAIL  golden: the local plan differs from the baseline's -- "
                  << firstDifference(actual, expected) << "\n";
    }

    // No host field, no profileFile, no onChannelLoss anywhere in a local plan.
    for (const char* word : {"\"host\"", "\"address\"", "\"provider\"", "profileFile", "onChannelLoss",
                             "conductorHost", "remoteRunDir", "launcher"})
    {
        check(actual.find(word) == std::string::npos,
              std::string("golden: the local plan carries no '") + word + "'");
    }
    check(actual.find("\"localhost:12472\"") != std::string::npos,
          "golden: every local action still names localhost:<port>");

    // The text form is unchanged in shape too: no host line under local.
    const std::string text = pf_DeployPlanner::toText(plan);
    check(text.find("host ") == std::string::npos && text.find("profileFile") == std::string::npos,
          "golden: the text rendering shows no host under local");
}

//==========================================================================
// 2 -- the two-host plan
//==========================================================================

void testTwoHostPlan()
{
    std::cout << "\n-- a two-host profile: every field of the placed plan --\n";

    pf_DeployProfile profile;
    std::string error;
    check(parseProfile(kLan2, profile, error), "lan2: the profile parses (" + error + ")");
    checkEqual(profile.name, "lan2", "lan2: name");
    checkEqual(profile.conductorHost, "hosta", "lan2: conductorHost");
    checkEqual(profile.hosts.at("hostb").launcher, "/tmp/net3b_nuc/src/build/pf_Launch",
               "lan2: an ssh host's launcher defaults to <layoutRoot>/build/pf_Launch");
    checkEqual(profile.hosts.at("hosta").provider, "local", "lan2: the conductor's host is local");
    checkEqual(profile.onChannelLoss, "keep", "lan2: onChannelLoss keep");

    pf_DeployPlanner::Context context = baselineContext();
    context.profile = "/tmp/net3b/profile_pass.json";
    context.deployProfile = profile;
    context.runRoot = "/tmp/net3b/base/runs";
    context.launcherDefault = "/tmp/net3b/base/bin/pf_Launch";

    const pf_ProblemDefinition definition = readWb002Spawn();
    pf_DeployPlan plan = pf_DeployPlanner::resolve(definition, context);
    check(plan.ok(), "lan2: the plan resolves" + (plan.ok() ? std::string() : " -- " + plan.errors.front()));
    if (!plan.ok()) return;

    checkEqual(plan.profile, "lan2", "lan2: the plan's profile is the file's name");
    checkEqual(plan.deployProfile.file, "/tmp/net3b/profile_pass.json", "lan2: profileFile");
    checkEqual(plan.conductorAddress, "198.51.100.3", "lan2: the conductor's address");
    checkEqual(plan.infoRepoAddress, "198.51.100.3", "lan2: the InfoRepo's address is the conductor's");
    check(plan.actions.size() == 6U, "lan2: six actions, as under local");

    const pf_DeployAction* reg = actionNamed(plan, "reg");
    const pf_DeployAction* rmp = actionNamed(plan, "rmp");
    const pf_DeployAction* sub1 = actionNamed(plan, "sub1");
    const pf_DeployAction* sub3 = actionNamed(plan, "sub3");
    check(reg != nullptr && rmp != nullptr && sub1 != nullptr && sub3 != nullptr, "lan2: reg, rmp, sub1, sub3 present");
    if (reg == nullptr || rmp == nullptr || sub1 == nullptr || sub3 == nullptr) return;

    checkEqual(reg->host + " " + reg->address + " " + reg->provider, "hosta 198.51.100.3 local",
               "lan2: reg is local on the conductor's host");
    checkEqual(joined(reg->args),
               "-DCPSConfigFile pf_transport.ini -ORBListenEndpoints iiop://198.51.100.3: -DCPSInfoRepo 198.51.100.3:12472",
               "lan2: a local action's args are THE FORM for its host plus the InfoRepo's address");
    check(reg->launcher.empty() && reg->remoteRunDir.empty() && reg->sshTarget.empty(),
          "lan2: a local action carries no launcher, remote directory or ssh target");
    checkEqual(rmp->host + " " + rmp->provider, "hosta local", "lan2: the master falls to defaultHost");

    checkEqual(sub1->host + " " + sub1->address + " " + sub1->provider, "hostb 198.51.100.4 ssh",
               "lan2: sub1 is placed on hostb by its role");
    checkEqual(sub1->sshTarget, "hostb", "lan2: sshTarget");
    checkEqual(sub1->launcher, "/tmp/net3b_nuc/src/build/pf_Launch", "lan2: launcher");
    checkEqual(sub1->remoteStagedDir, "/tmp/net3b_nuc/src/sub1", "lan2: remoteStagedDir = <layoutRoot>/<instance>");
    checkEqual(sub1->remoteRunDir, "/tmp/net3b_nuc/runs/deploy-<id>/sub1",
               "lan2: remoteRunDir = <runRoot>/deploy-<id>/<instance> before the id is bound");
    checkEqual(sub1->envScript, "/opt/pf/env.sh", "lan2: envScript");
    checkEqual(joined(sub1->args),
               "-DCPSConfigFile pf_transport.ini -ORBListenEndpoints iiop://198.51.100.4: -DCPSInfoRepo 198.51.100.3:12472",
               "lan2: a remote action's args name ITS address and the conductor's InfoRepo");
    checkEqual(sub1->stagedDir, "/tmp/net3b/base/sub1",
               "lan2: the conductor's own staged directory stays (its id file is the gate's)");
    checkEqual(sub3->host, "hostb", "lan2: every priceSubproblem lands on hostb");

    pf_DeployPlanner::bindDeployId(plan, "wb002.spawn-r1-4242.1");
    checkEqual(actionNamed(plan, "sub1")->remoteRunDir, "/tmp/net3b_nuc/runs/deploy-wb002.spawn-r1-4242.1/sub1",
               "lan2: bindDeployId binds the id into every remote run directory");

    const pf_JsonValue json = pf_DeployPlanner::toJson(plan);
    const std::string dumped = json.dump(2);
    for (const char* needle : {"\"profile\": \"lan2\"", "\"profileFile\": \"/tmp/net3b/profile_pass.json\"",
                               "\"conductorHost\": \"hosta\"", "\"onChannelLoss\": \"keep\"",
                               "\"host\": \"hosta\"", "\"address\": \"198.51.100.3\"",
                               "\"provider\": \"ssh\"", "\"sshTarget\": \"hostb\"",
                               "\"remoteRunDir\": \"/tmp/net3b_nuc/runs/deploy-wb002.spawn-r1-4242.1/sub1\"",
                               "\"launcher\": \"/tmp/net3b_nuc/src/build/pf_Launch\"",
                               "\"envScript\": \"/opt/pf/env.sh\""})
    {
        check(dumped.find(needle) != std::string::npos, std::string("lan2 json: carries ") + needle);
    }
    const pf_JsonValue* infoRepo = json.find("infoRepo");
    check(infoRepo != nullptr && infoRepo->find("host") != nullptr && infoRepo->find("address") != nullptr &&
              infoRepo->find("host")->asString() == "hosta" &&
              infoRepo->find("address")->asString() == "198.51.100.3",
          "lan2 json: infoRepo carries host hosta and address 198.51.100.3");
    const pf_JsonValue* hosts = json.find("hosts");
    check(hosts != nullptr && hosts->isObject() && hosts->asObject().size() == 2U &&
              hosts->find("hostb") != nullptr && hosts->find("hostb")->find("runRoot") != nullptr,
          "lan2 json: hosts carries both hosts with their fields");

    const std::string text = pf_DeployPlanner::toText(plan);
    check(text.find("[sub1]  vehicle_1/priceSubproblem  host hostb (ssh)") != std::string::npos,
          "lan2 text: the host is printed beside the instance");
    check(text.find("host         hostb  198.51.100.4  ssh  ssh hostb") != std::string::npos,
          "lan2 text: the hosts are listed in the head");

    // The launch provider on one host: pf_Launch beside the conductor, the
    // conductor's own staging root and run root.
    pf_DeployProfile launchProfile;
    check(parseProfile(R"json({ "schemaVersion": "pf.deploy_profile.v1", "name": "launch1", "conductorHost": "hosta",
  "hosts": { "hosta": { "address": "198.51.100.3", "provider": "launch" } },
  "placements": { }, "defaultHost": "hosta", "infoRepo": { "host": "hosta" }, "onChannelLoss": "keep" })json",
                       launchProfile, error),
          "launch: the one-host launch profile parses (" + error + ")");
    pf_DeployPlanner::Context launchContext = context;
    launchContext.profile = "/tmp/net3b/profile_launch.json";
    launchContext.deployProfile = launchProfile;
    const pf_DeployPlan launched = pf_DeployPlanner::resolve(definition, launchContext);
    check(launched.ok(), "launch: the plan resolves" + (launched.ok() ? std::string() : " -- " + launched.errors.front()));
    if (launched.ok())
    {
        bool every = true;
        for (const pf_DeployAction& action : launched.actions)
        {
            if (action.provider != "launch" || action.launcher != "/tmp/net3b/base/bin/pf_Launch" ||
                action.remoteStagedDir != action.stagedDir ||
                action.remoteRunDir != "/tmp/net3b/base/runs/deploy-<id>/" + action.instance ||
                action.address != "198.51.100.3")
            {
                every = false;
            }
        }
        check(every, "launch: every action is provider launch with pf_Launch beside the conductor, "
                     "the conductor's staging root and run root, and the conductor's address");
        checkEqual(joined(launched.actions.front().args),
                   "-DCPSConfigFile pf_transport.ini -ORBListenEndpoints iiop://198.51.100.3: -DCPSInfoRepo 198.51.100.3:12472",
                   "launch: the args are THE FORM for the conductor's own address");
    }
}

//==========================================================================
// 3 -- the errors, by name
//==========================================================================

void expectParseError(const std::string& json, const std::string& words, const std::string& what)
{
    pf_DeployProfile profile;
    std::string error;
    const bool parsed = parseProfile(json, profile, error);
    check(!parsed && error.find(words) != std::string::npos,
          what + (parsed ? " -- PARSED" : " -- " + error));
}

void testErrorsByName()
{
    std::cout << "\n-- the errors, each by name --\n";

    expectParseError(R"json({ "schemaVersion": "pf.deploy_profile.v0", "name": "x", "conductorHost": "a", "hosts": { "a": { "address": "1.2.3.4" } } })json",
                     "is not pf.deploy_profile.v1", "error: another schemaVersion is refused by name");
    expectParseError(R"json({ "schemaVersion": "pf.deploy_profile.v1", "name": "x", "conductorHost": "a", "hosts": { "a": { "address": "1.2.3.4" } }, "colour": 1 })json",
                     "unknown key 'colour'", "error: an unknown key is refused by name");
    expectParseError(R"json({ "schemaVersion": "pf.deploy_profile.v1", "name": "x", "conductorHost": "b", "hosts": { "a": { "address": "1.2.3.4" } } })json",
                     "conductorHost 'b' is not in hosts", "error: conductorHost not in hosts");
    expectParseError(R"json({ "schemaVersion": "pf.deploy_profile.v1", "name": "x", "conductorHost": "a", "hosts": { "a": { "address": "1.2.3.4" }, "b": { "address": "1.2.3.5" } } })json",
                     "host b has no ssh target and is not the conductor's host", "error: a host with no ssh that is not the conductor's");
    expectParseError(R"json({ "schemaVersion": "pf.deploy_profile.v1", "name": "x", "conductorHost": "a", "hosts": { "a": { "address": "1.2.3.4" }, "b": { "address": "1.2.3.5", "ssh": "b", "layoutRoot": "/l", "runRoot": "/r", "envScript": "/e" } }, "placements": { "sub1": "c" } })json",
                     "placement 'sub1' names host 'c', which the profile does not define", "error: an unknown host in placements");
    expectParseError(R"json({ "schemaVersion": "pf.deploy_profile.v1", "name": "x", "conductorHost": "a", "hosts": { "a": { "address": "1.2.3.4" }, "b": { "address": "1.2.3.5", "ssh": "b", "layoutRoot": "/l", "runRoot": "/r", "envScript": "/e" } }, "infoRepo": { "host": "b" } })json",
                     "infoRepo.host 'b' is not the conductor's host 'a'", "error: infoRepo.host not the conductor's");
    expectParseError(R"json({ "schemaVersion": "pf.deploy_profile.v1", "name": "x", "conductorHost": "a", "hosts": { "a": { "address": "1.2.3.4" } }, "onChannelLoss": "panic" })json",
                     "onChannelLoss must be keep or drain, not 'panic'", "error: onChannelLoss other than keep or drain");
    expectParseError(R"json({ "schemaVersion": "pf.deploy_profile.v1", "name": "x", "conductorHost": "a", "hosts": { "a": { "address": "1.2.3.4" }, "b": { "address": "1.2.3.5", "ssh": "b", "layoutRoot": "/l", "envScript": "/e" } } })json",
                     "host b (ssh) has no runRoot", "error: an ssh host without its runRoot");
    expectParseError(R"json({ "schemaVersion": "pf.deploy_profile.v1", "name": "x", "conductorHost": "a", "hosts": { "a": { "provider": "local" } } })json",
                     "host a has no address", "error: a host with no address");
    expectParseError(R"json({ "schemaVersion": "pf.deploy_profile.v1", "name": "x", "conductorHost": "a", "hosts": { "a": { "address": "1.2.3.4", "provider": "ssh", "ssh": "a", "layoutRoot": "/l", "runRoot": "/r", "envScript": "/e" } } })json",
                     "the conductor's host a runs under provider local or launch, not ssh", "error: the conductor's host under ssh");
    expectParseError(R"json({ "schemaVersion": "pf.deploy_profile.v1", "name": "local", "conductorHost": "a", "hosts": { "a": { "address": "1.2.3.4" } } })json",
                     "may not be named 'local'", "error: a file profile named local");

    // Unreadable: a path that does not exist, through the profile reader itself.
    {
        pf_DeployProfile profile;
        std::string error;
        check(!pf_DeployProfiles::read("/tmp/net3b/no-such-profile.json", profile, error) &&
                  error.find("cannot be read: no such file") != std::string::npos,
              "error: an unreadable profile file is refused by name (" + error + ")");
    }

    // pathFor: a name, and a path.
    checkEqual(pf_DeployProfiles::pathFor("lan2", "/home/user"), "/home/user/.plasticfog/profiles/lan2.json",
               "pathFor: a name reads $HOME/.plasticfog/profiles/<name>.json");
    checkEqual(pf_DeployProfiles::pathFor("/tmp/net3b/profile_pass.json", "/home/user"), "/tmp/net3b/profile_pass.json",
               "pathFor: a value with a slash is a path");

    // The resolver's own errors need a plan.
    const pf_ProblemDefinition definition = readWb002Spawn();
    pf_DeployProfile lan2;
    std::string error;
    parseProfile(kLan2, lan2, error);

    // The control plane placed elsewhere.
    {
        pf_DeployProfile moved = lan2;
        moved.placements["reg"] = "hostb";
        pf_DeployPlanner::Context context = baselineContext();
        context.profile = "x";
        context.deployProfile = moved;
        const pf_DeployPlan plan = pf_DeployPlanner::resolve(definition, context);
        check(!plan.ok() && plan.errors.front().find("the control plane runs on the conductor's host in this build") != std::string::npos,
              "error: reg placed elsewhere is refused by name" + (plan.ok() ? std::string(" -- RESOLVED") : " -- " + plan.errors.front()));
        check(plan.actions.empty(), "error: a refused plan carries no actions");
    }
    // The AF_UNIX budget on the remote run root.
    {
        pf_DeployProfile deep = lan2;
        deep.hosts["hostb"].runRoot = "/tmp/" + std::string(80, 'd');
        pf_DeployPlanner::Context context = baselineContext();
        context.profile = "x";
        context.deployProfile = deep;
        const pf_DeployPlan plan = pf_DeployPlanner::resolve(definition, context);
        check(!plan.ok() && plan.errors.front().find("over AF_UNIX's budget of 107") != std::string::npos &&
                  plan.errors.front().find(" bytes (") != std::string::npos,
              "error: a run root over AF_UNIX's budget is refused with the byte count" +
                  (plan.ok() ? std::string(" -- RESOLVED") : " -- " + plan.errors.front()));
    }
    // A space the remote shell would split.
    {
        pf_DeployProfile spaced = lan2;
        spaced.hosts["hostb"].envScript = "/home/user/my tools/env.sh";
        pf_DeployPlanner::Context context = baselineContext();
        context.profile = "x";
        context.deployProfile = spaced;
        const pf_DeployPlan plan = pf_DeployPlanner::resolve(definition, context);
        check(!plan.ok() && plan.errors.front().find("which the remote shell would split") != std::string::npos,
              "error: a remote path with a space is refused by name" + (plan.ok() ? std::string(" -- RESOLVED") : " -- " + plan.errors.front()));
    }
    // The conductor read nothing (a non-local name with no profile loaded).
    {
        pf_DeployPlanner::Context context = baselineContext();
        context.profile = "lan2";
        context.profileError = "the profile /nowhere/lan2.json cannot be read: no such file";
        const pf_DeployPlan plan = pf_DeployPlanner::resolve(definition, context);
        check(!plan.ok() && plan.errors.front() == context.profileError,
              "error: the reader's error is the plan's one error, verbatim");
    }
}

} // namespace

//==========================================================================
// The env map
//==========================================================================

const char* const kLan2Env = R"json(
{ "schemaVersion": "pf.deploy_profile.v1", "name": "lan2env", "conductorHost": "hosta",
  "hosts": {
    "hosta": { "address": "198.51.100.3", "provider": "local" },
    "hostb": { "address": "198.51.100.4", "provider": "ssh", "ssh": "hostb",
                "layoutRoot": "/tmp/net3b_nuc/src",
                "runRoot": "/tmp/net3b_nuc/runs",
                "envScript": "/opt/pf/env.sh" } },
  "placements": { "sub1": { "host": "hostb", "env": { "PF_CHAOS": "delay_module_adoption_ms:3000", "PF_NET4B_B": "1" } },
                  "priceSubproblem": "hostb" },
  "defaultHost": "hosta", "infoRepo": { "host": "hosta" }, "onChannelLoss": "keep" }
)json";

void testEnvMap()
{
    std::cout << "\n-- the env map: the object form, its refusals, the plan's env --\n";

    pf_DeployProfile profile;
    std::string error;
    check(parseProfile(kLan2Env, profile, error), "env: the object form parses (" + error + ")");
    checkEqual(profile.placements.count("sub1") ? profile.placements.at("sub1") : std::string("-"), "hostb",
               "env: the object form's host is the placement's host");
    check(profile.placementEnv.count("sub1") == 1U && profile.placementEnv.at("sub1").size() == 2U &&
              profile.placementEnv.at("sub1").at("PF_CHAOS") == "delay_module_adoption_ms:3000",
          "env: sub1's env map carries PF_CHAOS and PF_NET4B_B");
    check(profile.placementEnv.count("priceSubproblem") == 0U, "env: a string placement carries no env");
    check(pf_DeployProfiles::envFor(profile, "sub1", "vehicle_1/priceSubproblem", "priceSubproblem").size() == 2U,
          "envFor: the instance key wins and brings its env");
    check(pf_DeployProfiles::envFor(profile, "sub3", "vehicle_3/priceSubproblem", "priceSubproblem").empty(),
          "envFor: a process placed by the role's string placement gets no env");

    pf_DeployPlanner::Context context = baselineContext();
    context.profile = "/tmp/net3b/profile_env.json";
    context.deployProfile = profile;
    context.runRoot = "/tmp/net3b/base/runs";
    context.launcherDefault = "/tmp/net3b/base/bin/pf_Launch";
    const pf_ProblemDefinition definition = readWb002Spawn();
    const pf_DeployPlan plan = pf_DeployPlanner::resolve(definition, context);
    check(plan.ok(), "env: the plan resolves" + (plan.ok() ? std::string() : " -- " + plan.errors.front()));
    const pf_DeployAction* sub1 = actionNamed(plan, "sub1");
    const pf_DeployAction* sub3 = actionNamed(plan, "sub3");
    check(sub1 != nullptr && sub1->env.size() == 2U && sub1->env.front().first == "PF_CHAOS" &&
              sub1->env.front().second == "delay_module_adoption_ms:3000",
          "env: sub1's action carries its env, by name");
    check(sub3 != nullptr && sub3->env.empty(), "env: sub3's action carries none");
    const std::string json = pf_DeployPlanner::toJson(plan).dump(2);
    check(json.find("\"env\"") != std::string::npos && json.find("delay_module_adoption_ms:3000") != std::string::npos,
          "env: the plan's JSON prints env on the one placement that carries it");
    check(json.find("\"env\"") == json.rfind("\"env\""), "env: ... and on no other action");

    // THE FIVE REFUSALS, BY NAME.
    const auto refused = [&](const char* placements, const char* fragment, const char* what)
    {
        pf_DeployProfile bad;
        std::string why;
        const std::string text = std::string(R"json({ "schemaVersion": "pf.deploy_profile.v1", "name": "x", "conductorHost": "hosta",
  "hosts": { "hosta": { "address": "198.51.100.3", "provider": "local" },
             "hostb": { "address": "198.51.100.4", "provider": "ssh", "ssh": "hostb", "layoutRoot": "/l", "runRoot": "/tmp/r", "envScript": "/e.sh" } },
  "placements": )json") + placements + R"json(, "defaultHost": "hosta", "infoRepo": { "host": "hosta" } })json";
        const bool parsed = parseProfile(text, bad, why);
        check(!parsed && why.find(fragment) != std::string::npos,
              std::string("env refusal: ") + what + (parsed ? " -- PARSED" : " -- " + why));
    };
    refused(R"({ "sub1": { "host": "hostb", "env": "PF_CHAOS=x" } })", "env that is not an object", "an env that is not an object");
    refused(R"({ "sub1": { "host": "hostb", "env": { "PF_CHAOS": 3 } } })", "is not a string", "an env value that is not a string");
    refused(R"({ "sub1": { "host": "hostb", "env": { "9PF": "x" } } })", "is not [A-Za-z_][A-Za-z0-9_]*", "a NAME that is not [A-Za-z_][A-Za-z0-9_]*");
    refused(R"({ "sub1": { "host": "hostb", "env": { "PF_X": "a\nb" } } })", "carries a newline or a NUL", "a VALUE with a newline");
    refused(R"({ "sub1": { "env": { "PF_X": "a" } } })", "names no host", "an object without host");
    refused(R"({ "sub1": { "host": "hostb", "colour": "red" } })", "unknown key 'colour'", "an unknown key inside the object");
}

//==========================================================================
// The spawn key: document-named children the deployment owns
//==========================================================================

/** A committed fixture document, read as the conductor reads a stored revision. */
pf_ProblemDefinition readFixture(const std::string& directory, const std::string& name)
{
    const std::filesystem::path fixture =
        std::filesystem::path(PF_DEPLOYPROFILE_SOURCE_DIR) / "tests" / "fixtures" / directory;
    pf_ProblemDefinition definition;
    pf_ProblemInput_Report report;
    pf_ProblemInput_Options options;
    options.resolveExternalResources = false;
    options.sourceRoot = fixture.string();
    pf_ProblemInput::readProblemFile((fixture / name).string(), definition, report, options);
    return definition;
}

/** The four-child performance exemplar: its children name their own service ids. */
pf_ProblemDefinition readF1Exemplar()
{
    return readFixture("perf/f1_exemplar", "Pf_f1_exemplar.problem.json");
}

/** A one-host launch profile whose placements are the given JSON object. */
std::string namedProfile(const std::string& placements)
{
    return std::string(R"json({ "schemaVersion": "pf.deploy_profile.v1", "name": "named", "conductorHost": "here",
  "hosts": { "here": { "address": "127.0.0.1", "provider": "launch" } },
  "placements": )json") + placements + R"json(,
  "defaultHost": "here", "infoRepo": { "host": "here" }, "onChannelLoss": "keep" })json";
}

pf_DeployPlanner::Context namedContext(const pf_DeployProfile& profile)
{
    pf_DeployPlanner::Context context;
    context.app = "Pf_f1_exemplar";
    context.rev = 1;
    context.profile = "/tmp/deploy/profile_named.json";
    context.deployProfile = profile;
    context.stagingRoot = "/tmp/deploy/base";
    context.applicationDirectory = "/tmp/deploy/base/app";
    context.domain = 260;
    context.inforepoPort = 12360;
    context.runRoot = "/tmp/pf-wb/runs";
    context.launcherDefault = "/tmp/deploy/base/bin/pf_Launch";
    return context;
}

// THE CONVERSION GOLDEN's child, VERBATIM: the first of the four.
const char* const kConvertedChild = R"json({
  "action": "spawn",
  "address": "127.0.0.1",
  "args": [
    "-DCPSConfigFile",
    "pf_transport.ini",
    "-ORBListenEndpoints",
    "iiop://127.0.0.1:",
    "-DCPSInfoRepo",
    "127.0.0.1:12360"
  ],
  "binary": "pf_SubService",
  "binding": "child_10028/priceSubproblem",
  "domain": 260,
  "host": "here",
  "inforepoPort": 12360,
  "instance": "svc10028",
  "launcher": "/tmp/deploy/base/bin/pf_Launch",
  "provider": "launch",
  "queryCount": 1,
  "queryType": "S",
  "readiness": {
    "bannerDeadlineSeconds": 30,
    "deadlineSeconds": 60,
    "kind": "registry_registration"
  },
  "remoteRunDir": "/tmp/pf-wb/runs/deploy-<id>/svc10028",
  "remoteStagedDir": "/tmp/deploy/base/sub1",
  "serviceIds": [],
  "serviceRole": "priceSubproblem",
  "stageServiceId": 10028,
  "stagedDir": "/tmp/deploy/base/sub1"
})json";

// THE SSH CONVERSION GOLDEN's child, VERBATIM: staged from <layoutRoot>/sub1.
const char* const kConvertedSshChild = R"json({
  "action": "spawn",
  "address": "198.51.100.4",
  "args": [
    "-DCPSConfigFile",
    "pf_transport.ini",
    "-ORBListenEndpoints",
    "iiop://198.51.100.4:",
    "-DCPSInfoRepo",
    "198.51.100.3:12360"
  ],
  "binary": "pf_SubService",
  "binding": "child_10058/priceSubproblem",
  "domain": 260,
  "envScript": "/opt/pf/env.sh",
  "host": "hostb",
  "inforepoPort": 12360,
  "instance": "svc10058",
  "launcher": "/tmp/net3b_nuc/src/build/pf_Launch",
  "provider": "ssh",
  "queryCount": 1,
  "queryType": "S",
  "readiness": {
    "bannerDeadlineSeconds": 30,
    "deadlineSeconds": 60,
    "kind": "registry_registration"
  },
  "remoteRunDir": "/tmp/net3b_nuc/runs/deploy-<id>/svc10058",
  "remoteStagedDir": "/tmp/net3b_nuc/src/sub1",
  "serviceIds": [],
  "serviceRole": "priceSubproblem",
  "sshTarget": "hostb",
  "stageServiceId": 10058,
  "stagedDir": "/tmp/deploy/base/sub1"
})json";

/** The plan's action of an instance, as `deploy plan --json` prints it. */
std::string actionJsonOf(const pf_DeployPlan& plan, const std::string& instance)
{
    const pf_JsonValue json = pf_DeployPlanner::toJson(plan);
    const pf_JsonValue* actions = json.find("actions");
    if (actions == nullptr || !actions->isArray()) return std::string();
    for (const pf_JsonValue& action : actions->asArray())
    {
        const pf_JsonValue* name = action.find("instance");
        std::string text;
        if (name != nullptr && name->tryGetString(text) && text == instance) return action.dump(2);
    }
    return std::string();
}

std::size_t countOf(const std::string& text, const std::string& word)
{
    std::size_t count = 0U;
    for (std::size_t at = text.find(word); at != std::string::npos; at = text.find(word, at + word.size())) ++count;
    return count;
}

void testSpawnKey()
{
    std::cout << "\n-- the spawn key: parsed, read per binding, its refusals by name --\n";

    pf_DeployProfile profile;
    std::string error;
    check(parseProfile(namedProfile(R"({ "priceSubproblem": { "host": "here", "spawn": true } })"), profile, error),
          "spawn: a role key's spawn parses (" + error + ")");
    check(profile.placementSpawn.count("priceSubproblem") == 1U && profile.placementSpawn.at("priceSubproblem"),
          "spawn: the role key's spawn reads back true");
    check(pf_DeployProfiles::spawnFor(profile, "", "child_10028/priceSubproblem", "priceSubproblem"),
          "spawnFor: a binding of that role is owned");
    check(!pf_DeployProfiles::spawnFor(profile, "", "root/priceMaster", "priceMaster"),
          "spawnFor: a binding of another role is not");

    pf_DeployProfile overridden;
    check(parseProfile(namedProfile(R"({ "priceSubproblem": { "host": "here", "spawn": true },
                                        "child_10028/priceSubproblem": "here" })"), overridden, error),
          "spawn: a binding key without spawn over a role key with it parses (" + error + ")");
    check(!pf_DeployProfiles::spawnFor(overridden, "", "child_10028/priceSubproblem", "priceSubproblem") &&
              pf_DeployProfiles::spawnFor(overridden, "", "child_10038/priceSubproblem", "priceSubproblem"),
          "spawnFor: the binding key wins -- that binding attaches, its siblings are owned");

    pf_DeployProfile reversed;
    check(parseProfile(namedProfile(R"({ "priceSubproblem": "here",
                                        "child_10028/priceSubproblem": { "host": "here", "spawn": true } })"),
                       reversed, error),
          "spawn: a binding key with spawn over a role key without it parses (" + error + ")");
    check(pf_DeployProfiles::spawnFor(reversed, "", "child_10028/priceSubproblem", "priceSubproblem") &&
              !pf_DeployProfiles::spawnFor(reversed, "", "child_10038/priceSubproblem", "priceSubproblem"),
          "spawnFor: ... the other way -- that binding is owned, its siblings attach");

    pf_DeployProfile stated;
    check(parseProfile(namedProfile(R"({ "priceSubproblem": { "host": "here", "spawn": false } })"), stated, error) &&
              stated.placementSpawn.count("priceSubproblem") == 1U && !stated.placementSpawn.at("priceSubproblem") &&
              !pf_DeployProfiles::spawnFor(stated, "", "child_10028/priceSubproblem", "priceSubproblem"),
          "spawn: a stated false parses and reads as attach");

    // AN INSTANCE KEY CANNOT STEER IT: the planner asks per binding, and the
    // instances are what the conversion makes.
    pf_DeployProfile byInstance;
    check(parseProfile(namedProfile(R"({ "svc10028": { "host": "here", "spawn": true } })"), byInstance, error),
          "spawn: an instance key's spawn parses (" + error + ")");
    const pf_DeployPlan instancePlan = pf_DeployPlanner::resolve(readF1Exemplar(), namedContext(byInstance));
    const std::string instanceJson = pf_DeployPlanner::toJson(instancePlan).dump(2);
    check(instancePlan.ok() && countOf(instanceJson, "\"stageServiceId\"") == 0U &&
              countOf(instanceJson, "\"action\": \"attach\"") == 5U,
          "spawn: an instance key steers no binding -- the five bindings still attach");

    const auto refused = [&](const char* placements, const char* fragment, const char* what) {
        pf_DeployProfile bad;
        std::string why;
        const bool parsed = parseProfile(namedProfile(placements), bad, why);
        check(!parsed && why.find(fragment) != std::string::npos,
              std::string("spawn refusal: ") + what + (parsed ? " -- PARSED" : " -- " + why));
    };
    refused(R"({ "priceSubproblem": { "host": "here", "spawn": "yes" } })",
            "placement 'priceSubproblem' has a spawn that is not a boolean", "a spawn that is not a boolean");
    refused(R"({ "priceSubproblem": { "host": "here", "spawned": true } })",
            "placement 'priceSubproblem' carries an unknown key 'spawned'", "an unknown key is still refused by name");
}

void testConversion()
{
    std::cout << "\n-- the conversion: one spawn per document id; the master, the query and the pool --\n";

    pf_DeployProfile profile;
    std::string error;
    check(parseProfile(namedProfile(R"({ "priceSubproblem": { "host": "here", "spawn": true } })"), profile, error),
          "conversion: the profile parses (" + error + ")");

    // THE CONVERSION GOLDEN.
    const pf_ProblemDefinition f1 = readF1Exemplar();
    check(f1.nodes.size() == 5U, "conversion: the f1 exemplar read (" + std::to_string(f1.nodes.size()) + " nodes)");
    const pf_DeployPlan plan = pf_DeployPlanner::resolve(f1, namedContext(profile));
    check(plan.ok(), "conversion: the plan resolves" + (plan.ok() ? std::string() : " -- " + plan.errors.front()));
    std::vector<std::string> instances;
    for (const pf_DeployAction& action : plan.actions) instances.push_back(action.instance);
    checkEqual(joined(instances), "svc10028 svc10038 svc10048 svc10058",
               "conversion: the root's attach, then four spawns svc10028 to svc10058");
    bool shaped = plan.actions.size() == 5U;
    for (std::size_t i = 1U; shaped && i < plan.actions.size(); ++i)
    {
        const pf_DeployAction& action = plan.actions[i];
        shaped = action.action == pf_DeployActionKind::Spawn &&
                 "svc" + std::to_string(action.stageServiceId) == action.instance &&
                 action.binary == "pf_SubService" && action.stagedDir == "/tmp/deploy/base/sub1" &&
                 action.readinessKind == pf_DeployReadinessKind::RegistryRegistration && action.serviceIds.empty();
    }
    check(shaped, "conversion: each child is a spawn of pf_SubService from the sub1 template, its stageServiceId "
                  "its document id, gated on its registration");
    check(!plan.actions.empty() && plan.actions[0].action == pf_DeployActionKind::Attach &&
              plan.actions[0].serviceIds == std::vector<std::uint64_t>({1038U}),
          "conversion: the root master stays the attach of its id 1038");
    check(!plan.infoRepoSpawn && actionNamed(plan, "reg") == nullptr && actionNamed(plan, "ovr") == nullptr,
          "conversion: no InfoRepo, Register or OverallProblem comes with converted children");
    const std::string converted = actionJsonOf(plan, "svc10028");
    ++g_Checks;
    if (converted == kConvertedChild)
    {
        std::cout << "ok    conversion golden: svc10028's action is BYTE FOR BYTE the golden (" << converted.size()
                  << " bytes)\n";
    }
    else
    {
        ++g_Failures;
        std::cout << "FAIL  conversion golden: svc10028's action differs -- "
                  << firstDifference(converted, kConvertedChild) << "\n";
    }
    checkEqual(std::to_string(countOf(pf_DeployPlanner::toJson(plan).dump(2), "\"stageServiceId\"")), "4",
               "conversion: the plan prints stageServiceId on the four converted actions alone");

    // THE MASTER REFUSAL.
    pf_DeployProfile master;
    parseProfile(namedProfile(R"({ "priceMaster": { "host": "here", "spawn": true } })"), master, error);
    const pf_DeployPlan masterPlan = pf_DeployPlanner::resolve(f1, namedContext(master));
    check(!masterPlan.ok() && masterPlan.actions.empty() &&
              masterPlan.errors.front().find("binding root/priceMaster") != std::string::npos &&
              masterPlan.errors.front().find(
                  "this build spawns subproblem services only; the master stays attached or pool-spawned") !=
                  std::string::npos,
          "conversion: a spawn-marked master placement is a plan error by name -- " +
              (masterPlan.errors.empty() ? std::string("none") : masterPlan.errors.front()));

    // THE QUERY REFUSAL.
    const pf_DeployPlan queryPlan = pf_DeployPlanner::resolve(readFixture("wb002", "Wb_002_query.problem.json"),
                                                              namedContext(profile));
    check(!queryPlan.ok() && queryPlan.actions.empty() &&
              queryPlan.errors.front().find("is placed by a registry query") != std::string::npos &&
              queryPlan.errors.front().find("spawn is for the service ids a document names") != std::string::npos,
          "conversion: spawn asked of a query placement is a plan error by name -- " +
              (queryPlan.errors.empty() ? std::string("none") : queryPlan.errors.front()));

    // THE SSH CONVERSION GOLDEN: the converted children on the second host.
    pf_DeployProfile lan2;
    check(parseProfile(R"json({ "schemaVersion": "pf.deploy_profile.v1", "name": "lan2", "conductorHost": "hosta",
  "hosts": {
    "hosta": { "address": "198.51.100.3", "provider": "local" },
    "hostb": { "address": "198.51.100.4", "provider": "ssh", "ssh": "hostb",
                "layoutRoot": "/tmp/net3b_nuc/src",
                "runRoot": "/tmp/net3b_nuc/runs",
                "envScript": "/opt/pf/env.sh" } },
  "placements": { "priceSubproblem": { "host": "hostb", "spawn": true } },
  "defaultHost": "hosta", "infoRepo": { "host": "hosta" }, "onChannelLoss": "keep" })json", lan2, error),
          "ssh conversion: the two-host profile parses (" + error + ")");
    const pf_DeployPlan sshPlan = pf_DeployPlanner::resolve(f1, namedContext(lan2));
    check(sshPlan.ok(), "ssh conversion: the plan resolves, every socket path inside the budget" +
                            (sshPlan.ok() ? std::string() : " -- " + sshPlan.errors.front()));
    bool fromTemplate = sshPlan.actions.size() == 5U;
    for (std::size_t i = 1U; fromTemplate && i < sshPlan.actions.size(); ++i)
    {
        fromTemplate = sshPlan.actions[i].remoteStagedDir == "/tmp/net3b_nuc/src/sub1";
    }
    check(fromTemplate, "ssh conversion: each child stages from <layoutRoot>/sub1, never <layoutRoot>/svc<id>");
    const std::string sshChild = actionJsonOf(sshPlan, "svc10058");
    ++g_Checks;
    if (sshChild == kConvertedSshChild)
    {
        std::cout << "ok    ssh conversion golden: svc10058's action is BYTE FOR BYTE the golden (" << sshChild.size()
                  << " bytes)\n";
    }
    else
    {
        ++g_Failures;
        std::cout << "FAIL  ssh conversion golden: svc10058's action differs -- "
                  << firstDifference(sshChild, kConvertedSshChild) << "\n";
    }

    // THE POOL UNTOUCHED: a spawn-MODE document under the same profile.
    const pf_DeployPlan poolPlan = pf_DeployPlanner::resolve(readFixture("wb002", "Wb_002_spawn.problem.json"),
                                                             namedContext(profile));
    std::vector<std::string> pooled;
    for (const pf_DeployAction& action : poolPlan.actions) pooled.push_back(action.instance);
    checkEqual(joined(pooled), "reg ovr rmp sub1 sub2 sub3",
               "pool: a spawn-mode document still draws reg, ovr, rmp and sub1 to sub3");
    check(countOf(pf_DeployPlanner::toJson(poolPlan).dump(2), "\"stageServiceId\"") == 0U,
          "pool: no pool action carries a stageServiceId");
    pf_ProblemDefinition four = readFixture("wb002", "Wb_002_spawn.problem.json");
    const auto vehicle = four.nodes.find("vehicle_3");
    if (vehicle != four.nodes.end())
    {
        const auto service = vehicle->second.services.find(pf_ServiceRole::PriceSubproblem);
        if (service != vehicle->second.services.end()) service->second.placement.spawn.count = 2U;
    }
    const pf_DeployPlan exhausted = pf_DeployPlanner::resolve(four, namedContext(profile));
    check(!exhausted.ok() && exhausted.errors.front().find("fixed pool and refuses to reuse a service id") !=
                                 std::string::npos,
          "pool: a fourth leaf is still refused by the fixed-pool message -- " +
              (exhausted.errors.empty() ? std::string("none") : exhausted.errors.front()));
}

//==========================================================================
// 7 -- the discovery form (pf.transport.discovery) and the pairs
//==========================================================================

void testDiscoveryForm()
{
    std::cout << "\n-- the discovery form: rtps takes a configuration file and no InfoRepo; the pairs --\n";

    const pf_ProblemDefinition definition = readWb002Spawn();

    // The repository (a Context built by hand): the plan it always is, and the pairs beside it.
    const pf_DeployPlan repository = pf_DeployPlanner::resolve(definition, baselineContext());
    checkEqual(repository.discovery, "repository", "discovery: a context that names none plans the repository");
    check(repository.infoRepoSpawn && repository.rtpsIniByHost.empty(), "discovery: the repository plan spawns an InfoRepo and carries no RTPS file");
    check(repository.pairs.size() == 7U && repository.pairs[0].first == "rmp" && repository.pairs[0].second == "sub1"
              && repository.pairs[2].second == "sub3",
          "pairs: one per boundary among the spawned instances (rmp with sub1, sub2, sub3)");
    check(repository.pairs.size() == 7U && repository.pairs[3].first == "ovr" && repository.pairs[3].second == "rmp"
              && repository.pairs[6].first == "ovr" && repository.pairs[6].second == "sub3",
          "pairs: and the OverallProblem service with every master and subproblem instance (a module travels there)");
    check(pf_DeployPlanner::toJson(repository).dump(2).find("\"pairs\"") == std::string::npos
              && pf_DeployPlanner::toJson(repository).dump(2).find("\"discovery\"") == std::string::npos,
          "discovery: the repository plan's JSON names neither the pairs nor the form");

    // RTPS, one host, no peers: the multicast form.
    pf_DeployPlanner::Context rtps = baselineContext();
    rtps.discovery = "rtps";
    const pf_DeployPlan multicast = pf_DeployPlanner::resolve(definition, rtps);
    check(multicast.ok(), "rtps: the plan resolves" + (multicast.ok() ? std::string() : " -- " + multicast.errors.front()));
    check(!multicast.infoRepoSpawn && !multicast.infoRepoConditional, "rtps: no InfoRepo is spawned");
    bool everySpawn = !multicast.actions.empty();
    for (const pf_DeployAction& action : multicast.actions)
    {
        if (action.action == pf_DeployActionKind::Spawn && joined(action.args) != "-DCPSConfigFile pf_rtps.ini") everySpawn = false;
    }
    check(everySpawn, "rtps: every spawn, the control plane included, takes -DCPSConfigFile pf_rtps.ini and nothing else");
    checkEqual(multicast.rtpsForm, "multicast", "rtps: the form with no peers is multicast");
    check(multicast.rtpsIniByHost.count("") == 1U
              && multicast.rtpsIniByHost.at("") == "[common]\nDCPSDefaultDiscovery=pf_rtps\n\n[rtps_discovery/pf_rtps]\nDG=2\nPG=2\nResendPeriod=1\n",
          "rtps: the file the supervisor writes is the multicast form, byte for byte");
    const std::string rtpsJson = pf_DeployPlanner::toJson(multicast).dump(2);
    check(rtpsJson.find("\"discovery\": \"rtps\"") != std::string::npos && rtpsJson.find("\"form\": \"multicast\"") != std::string::npos,
          "rtps: the plan's JSON names the form");
    check(pf_DeployPlanner::toText(multicast).find("discovery    rtps (multicast; every spawn takes -DCPSConfigFile pf_rtps.ini; no InfoRepo)") != std::string::npos,
          "rtps: the text rendering says the form in place of the InfoRepo line");

    // RTPS with a peers file: the unicast-peers form for this host.
    pf_DeployPlanner::Context peers = rtps;
    peers.peers = {{"198.51.100.3", 6}, {"198.51.100.4", 2}};
    peers.localAddress = "198.51.100.3";
    const pf_DeployPlan unicast = pf_DeployPlanner::resolve(definition, peers);
    check(unicast.ok() && unicast.rtpsForm == "unicast_peers" && unicast.rtpsPeerAddresses == 32L,
          "rtps + peers: the unicast-peers form, (6 + 12) + (2 + 12) addresses");
    check(unicast.ok() && unicast.rtpsIniByHost.at("").find("SpdpLocalAddress=198.51.100.3\n") != std::string::npos
              && unicast.rtpsIniByHost.at("").find("local_address=198.51.100.3:\n") != std::string::npos
              && unicast.rtpsIniByHost.at("").find("198.51.100.4:" + std::to_string(pf_TransportRtps::spdpUnicastPort(unicast.domain, 2, 0))) != std::string::npos,
          "rtps + peers: every endpoint pinned to this host's address, the other host's ports named");
    check(unicast.ok() && unicast.discoveryBytesPerSecond == 32.0 * 320.0, "rtps + peers: one participant's announcements, bytes per second");

    // The refusals, each by name.
    pf_DeployPlanner::Context unread = rtps;
    unread.peersError = "the peers file /nonexistent cannot be read";
    const pf_DeployPlan refused = pf_DeployPlanner::resolve(definition, unread);
    check(!refused.ok() && refused.errors.front().find("pf.transport.peers: the peers file /nonexistent cannot be read") == 0U
              && refused.actions.empty(),
          "rtps: a peers file that could not be read is the plan's one error, and nothing is planned");
    pf_DeployPlanner::Context many = rtps;
    many.peers = {{"198.51.100.3", 110}, {"198.51.100.4", 110}};
    many.localAddress = "198.51.100.3";
    const pf_DeployPlan cut = pf_DeployPlanner::resolve(definition, many);
    check(!cut.ok() && cut.errors.front().find("4095") != std::string::npos,
          "rtps: peers that would make a line the configuration reader cuts are refused by name");

    // Under a file profile: the conductor's own host (provider local) is planned; a host started through pf_Launch is refused.
    pf_DeployProfile profile;
    std::string error;
    check(parseProfile(kLan2, profile, error), "rtps under lan2: the profile parses");
    pf_DeployPlanner::Context lan2 = rtps;
    lan2.profile = "/tmp/net3b/profile_pass.json";
    lan2.deployProfile = profile;
    lan2.runRoot = "/tmp/net3b/base/runs";
    lan2.launcherDefault = "/tmp/net3b/base/bin/pf_Launch";
    const pf_DeployPlan remote = pf_DeployPlanner::resolve(definition, lan2);
    check(!remote.ok() && remote.errors.front().find("is started through pf_Launch, which does not carry the RTPS configuration file") != std::string::npos,
          "rtps under a profile with an ssh host: refused by name (" + (remote.errors.empty() ? std::string("no error") : remote.errors.front().substr(0U, 70U)) + "...)");
}

//==========================================================================
// 8 -- the host map (pf.hosting.host_map)
//==========================================================================

void testHostMap()
{
    std::cout << "\n-- a host map under `local`: THE FORM on this host, a service elsewhere stated and not started --\n";

    const pf_ProblemDefinition definition = readWb002Spawn();
    pf_DeployPlanner::Context context = baselineContext();
    context.hostMapFile = "/tmp/net3b/hosts.map";
    std::string error;
    check(pf_HostMap::parse("host local address=198.51.100.3\nhost host-b address=198.51.100.4\nplace sub3 host-b\n",
                            context.hostMap, error),
          "map: the test's map parses (" + error + ")");

    const pf_DeployPlan plan = pf_DeployPlanner::resolve(definition, context);
    check(plan.ok(), "map: the plan resolves" + (plan.ok() ? std::string() : " -- " + plan.errors.front()));
    if (!plan.ok()) return;
    check(plan.deployProfile.isLocal(), "map: the profile is still the built-in local");
    checkEqual(plan.hostMapFile, "/tmp/net3b/hosts.map", "map: the plan names the file");
    checkEqual(plan.conductorAddress, "198.51.100.3", "map: this host's address is the map's `local`");
    checkEqual(plan.infoRepoAddress, "198.51.100.3", "map: the InfoRepo binds this host's address");
    check(plan.infoRepoSpawn, "map: the InfoRepo is still spawned here");

    const pf_DeployAction* reg = actionNamed(plan, "reg");
    const pf_DeployAction* sub1 = actionNamed(plan, "sub1");
    const pf_DeployAction* sub3 = actionNamed(plan, "sub3");
    check(reg != nullptr && sub1 != nullptr && sub3 != nullptr, "map: reg, sub1, sub3 present");
    if (reg == nullptr || sub1 == nullptr || sub3 == nullptr) return;
    checkEqual(joined(reg->args),
               "-DCPSConfigFile pf_transport.ini -ORBListenEndpoints iiop://198.51.100.3: -DCPSInfoRepo 198.51.100.3:12472",
               "map: a spawn on this host takes THE FORM for the local address");
    checkEqual(sub1->host + " " + sub1->address + " " + sub1->provider, "local 198.51.100.3 local",
               "map: a service no line names is spawned on local");
    check(sub1->action == pf_DeployActionKind::Spawn, "map: ... and is still a spawn");
    check(sub3->action == pf_DeployActionKind::Attach && sub3->host == "host-b" && sub3->address == "198.51.100.4" &&
              sub3->provider.empty() && sub3->args.empty() && sub3->stagedDir == "/tmp/net3b/base/sub3" &&
              sub3->readinessKind == pf_DeployReadinessKind::RegistryQuery && sub3->bannerDeadlineSeconds == 0,
          "map: a service placed on another host is stated with its host and address and is not started (attach, registry "
          "query; its staged source kept, where the start reads the id it must register)");
    bool parentPair = false, moduleLink = false;
    for (const std::pair<std::string, std::string>& pair : plan.pairs)
    {
        if (pair.first == "rmp" && pair.second == "sub3") parentPair = true;
        if (pair.first == "ovr" && pair.second == "sub3") moduleLink = true;
    }
    check(parentPair && moduleLink, "map: the pairs still name the service placed elsewhere (the supervisor counts them as not checked)");

    const std::string json = pf_DeployPlanner::toJson(plan).dump(2);
    check(json.find("\"hostMap\"") != std::string::npos && json.find("\"file\": \"/tmp/net3b/hosts.map\"") != std::string::npos &&
              json.find("\"host-b\": \"198.51.100.4\"") != std::string::npos && json.find("\"host\": \"host-b\"") != std::string::npos,
          "map json: the hostMap object, its hosts and the placed action's host");
    const std::string text = pf_DeployPlanner::toText(plan);
    check(text.find("hostMap      /tmp/net3b/hosts.map") != std::string::npos &&
              text.find("attach  priceSubproblem [sub3]  vehicle_3/priceSubproblem  host host-b (198.51.100.4; not started from here)") != std::string::npos,
          "map text: the file, and the service stated on the other host\n" + text);
    check(pf_DeployPlanner::toJson(pf_DeployPlanner::resolve(definition, baselineContext())).dump(2).find("hostMap") == std::string::npos,
          "map: a plan with no map prints no hostMap");

    // under rtps: the peers are the map's hosts, each with the services stated on it
    pf_DeployPlanner::Context rtps = context;
    rtps.discovery = "rtps";
    const pf_DeployPlan unicast = pf_DeployPlanner::resolve(definition, rtps);
    std::vector<pf_RtpsPeerHost> expected(2U);
    expected[0].address = "198.51.100.3";
    expected[0].participants = 5;
    expected[1].address = "198.51.100.4";
    expected[1].participants = 1;
    check(unicast.ok() && unicast.rtpsForm == "unicast_peers" &&
              unicast.rtpsPeerAddresses == pf_TransportRtps::peerAddressCount(expected),
          "map + rtps: the unicast-peers form over the map's two hosts (5 services here, 1 there)" +
              (unicast.ok() ? std::string() : " -- " + unicast.errors.front()));
    check(unicast.ok() && unicast.rtpsIniByHost.count("local") == 1U && unicast.rtpsIniByHost.count("") == 1U &&
              unicast.rtpsIniByHost.at("local").find("198.51.100.3") != std::string::npos,
          "map + rtps: this host's configuration file pins its endpoints to the local address");

    // the refusals, by name
    {
        pf_DeployPlanner::Context bad = baselineContext();
        bad.hostMapFile = "/tmp/net3b/hosts.map";
        bad.hostMapError = "the host map /tmp/net3b/hosts.map cannot be read";
        const pf_DeployPlan refused = pf_DeployPlanner::resolve(definition, bad);
        check(!refused.ok() && refused.errors.front() == "pf.hosting.host_map: the host map /tmp/net3b/hosts.map cannot be read" &&
                  refused.actions.empty(),
              "map error: the conductor's reading error is the plan's one error");
    }
    {
        pf_DeployPlanner::Context bad = context;
        check(pf_HostMap::parse("host local address=198.51.100.3\nhost host-b address=198.51.100.4\nplace ovr host-b\n",
                                bad.hostMap, error), "map error: a map that places ovr parses");
        const pf_DeployPlan refused = pf_DeployPlanner::resolve(definition, bad);
        check(!refused.ok() && refused.errors.front().find("the control plane runs where the map is read") != std::string::npos &&
                  refused.actions.empty(),
              "map error: the OverallProblem service placed elsewhere is refused by name");
    }
    {
        pf_DeployProfile profile;
        check(parseProfile(kLan2, profile, error), "map error: lan2 parses");
        pf_DeployPlanner::Context bad = context;
        bad.profile = "/tmp/net3b/profile_pass.json";
        bad.deployProfile = profile;
        bad.runRoot = "/tmp/net3b/base/runs";
        bad.launcherDefault = "/tmp/net3b/base/bin/pf_Launch";
        const pf_DeployPlan refused = pf_DeployPlanner::resolve(definition, bad);
        check(!refused.ok() && refused.errors.front().find("each of the two says where a process runs; name one") != std::string::npos,
              "map error: a host map and a file profile together are refused by name");
    }
}

// A CONDUCTOR'S LIFE IS IN ITS DEPLOY IDS: two lives given the same process id, at the same sequence, form two ids;
// the token is eight hex digits; the plan's widest id is at least as long as any id a life forms.
void testDeployIdCarriesTheLife()
{
    const std::string first = pf_DeployPlanner::lifeToken(), second = pf_DeployPlanner::lifeToken();
    const auto hex = [](const std::string& t) {
        return t.size() == pf_DeployPlanner::kLifeTokenDigits && t.find_first_not_of("0123456789abcdef") == std::string::npos;
    };
    check(hex(first) && hex(second), "deploy id: a life's token is eight hex digits (" + first + ", " + second + ")");
    const std::string one = pf_DeployPlanner::deploymentId("app", 3, 4242, 1, first);
    const std::string other = pf_DeployPlanner::deploymentId("app", 3, 4242, 1, second);
    check(one == "app-r3-4242.1-" + first, "deploy id: the form is <app>-r<rev>-<pid>.<seq>-<token> (" + one + ")");
    check(one != other, "deploy id: two lives given one process id form two ids (" + one + ", " + other + ")");
    const std::string widest = pf_DeployPlanner::deploymentId("app", 3, 9999999, 999, std::string(8, 'f'));
    check(widest.size() >= pf_DeployPlanner::deploymentId("app", 3, 9999999, 999, first).size(),
          "deploy id: the plan's widest id is at least as long as a formed one");
}

int main(int argc, char** argv)
{
    std::cout << "pf_Conductor_DeployProfile_Tests\n";
    if (argc > 1 && std::string(argv[1]) == "deploy_id_life")
    {
        testDeployIdCarriesTheLife();
        std::cout << "\nchecks=" << g_Checks << " failures=" << g_Failures << "\n";
        return g_Failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
    }
    testDeployIdCarriesTheLife();
    testLocalGolden();
    testTwoHostPlan();
    testErrorsByName();
    testEnvMap();
    testSpawnKey();
    testConversion();
    testDiscoveryForm();
    testHostMap();
    std::cout << "\nchecks=" << g_Checks << " failures=" << g_Failures << "\n";
    return g_Failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
