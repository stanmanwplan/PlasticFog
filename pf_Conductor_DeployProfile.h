//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// THE DEPLOY PROFILE: WHERE A DEPLOYMENT'S PROCESSES RUN, kept OUTSIDE the
// document.
//
// A problem document says what runs (the topology, the bindings, their
// placement modes); a PROFILE says on which host each spawned process runs and
// how that host is reached. The two are kept apart so a stored revision stays
// host-free and portable: the same revision deploys on one host under the
// built-in profile `local` and across two under a file.
//
//   pf deploy plan|start <app[@rev]> --profile NAME|PATH
//
// `local` is built in and reads no file: the single-host shape, every process
// on the conductor's host by a plain fork and exec.
// Any other value names a file -- $HOME/.plasticfog/profiles/<NAME>.json, or
// the value itself when it carries a slash -- of schema pf.deploy_profile.v1:
//
//   { "schemaVersion": "pf.deploy_profile.v1", "name": "lan2",
//     "conductorHost": "hosta",
//     "hosts": {
//       "hosta": { "address": "198.51.100.3", "provider": "local" },
//       "hostb": { "address": "198.51.100.4", "provider": "ssh", "ssh": "hostb",
//                   "layoutRoot": "/opt/pf/src",
//                   "runRoot": "/tmp/pf-runs",
//                   "envScript": "/opt/pf/env.sh" } },
//     "placements": { "priceSubproblem": "hostb" },
//     "defaultHost": "hosta", "infoRepo": { "host": "hosta" },
//     "onChannelLoss": "keep" }
//
// THE HOSTS. Each carries the address its processes advertise (THE FORM: a
// transport file with local_address=<address>: and -ORBListenEndpoints
// iiop://<address>:, never -DCPSDefaultAddress) and a PROVIDER:
//
//   local    the conductor's host, a plain fork and exec (its default);
//   launch   the conductor's host through pf_Launch, no ssh -- the remote
//            path's single-host twin, so every host's suite proves the wrapper;
//   ssh      another host: one plain ssh client per process, pf_Launch the
//            service's parent there (`ssh`, `layoutRoot`, `runRoot` and
//            `envScript` required; `launcher` defaults to
//            <layoutRoot>/build/pf_Launch -- the same commit built there).
//
// THE PLACEMENTS are keyed by instance (sub1), by binding
// (vehicle_1/priceSubproblem) or by service role (priceSubproblem); the most
// specific key wins, and a process no key names lands on defaultHost. A
// placement in the object form may say `"spawn": true`: the explicit,
// document-named subproblem services of the bindings it wins are then
// SPAWNED on its host, each under the id the document gives it, instead of
// attached (pf_Conductor_DeployPlan.cpp). The planner reads it per binding,
// so a binding or a role key decides it, never an instance key -- the
// instances are what the conversion makes. The CONTROL PLANE -- the Register, the OverallProblem service, the InfoRepo and
// the conductor's own pf_App -- runs on the conductor's host in this build:
// the Register's acknowledgement log is read there, and a placement of reg or
// ovr elsewhere is refused by name.
//
// THE LOSS POLICY. `onChannelLoss` says what pf_Launch does when the channel
// to its conductor is lost: `keep` (the default) leaves the service running
// and the conductor re-attaches; `drain` ends
// it (SIGTERM, the stdin token, a grace, SIGKILL). Both are stated in the plan.
//
// EVERY ERROR IS STATED BY NAME, BEFORE ANY SPAWN: a file that is unreadable
// or not this schema, an unknown key, a host without an address, a host with
// no ssh target that is not the conductor's, a conductorHost not in hosts, an
// infoRepo.host that is not the conductor's, a placement naming an undefined
// host, a spawn that is not a boolean, an onChannelLoss that is neither keep
// nor drain. The plan adds its own (pf_Conductor_DeployPlan.cpp): the control
// plane placed elsewhere, a spawn on a master's binding or on one a registry
// query places, a path over AF_UNIX's budget (with the byte count), an
// argument the remote shell would split.
//
// DDS-FREE, like the plan it feeds: <string>, <map>, pf_Json and nothing else.

#pragma once

#include "pf_Json.h"

#include <map>
#include <string>

/** One host of a deploy profile. */
struct pf_DeployProfileHost
{
    std::string name;

    /** The address this host's processes advertise (THE FORM). Required. */
    std::string address;

    /** "local" | "launch" | "ssh". */
    std::string provider;

    /** The ssh target (`ssh <target>`), for provider ssh. */
    std::string ssh;

    /** <layoutRoot>/<instance> is the staged directory pf_Launch copies from there (ssh). */
    std::string layoutRoot;

    /** <runRoot>/deploy-<id>/<instance> is the private copy pf_Launch makes there (ssh). */
    std::string runRoot;

    /** Sourced by the remote shell before pf_Launch runs (ssh). */
    std::string envScript;

    /**
     * pf_Launch on that host. Default <layoutRoot>/build/pf_Launch for ssh; for
     * launch, the one beside the conductor's own binary (the plan says which).
     */
    std::string launcher;
};

/** A profile as read: the built-in `local`, or a pf.deploy_profile.v1 file. */
struct pf_DeployProfile
{
    std::string schemaVersion;

    /** "local" for the built-in profile; the file's own name otherwise. */
    std::string name = "local";

    /** The file this profile is read from; empty for the built-in `local`. */
    std::string file;

    std::string conductorHost;

    /** Ordered by name, so the plan's rendering of them is deterministic. */
    std::map<std::string, pf_DeployProfileHost> hosts;

    /** instance | binding | serviceRole -> host name. */
    std::map<std::string, std::string> placements;

    /**
     * The env map of a placement
     * written in the object form `{"host": "<h>", "env": {"NAME": "VALUE"}}`,
     * by the same key as placements; absent for the string form and for an
     * object without env. It reaches the CHILD's environment and nothing
     * else (not pf_Launch's, not the conductor's).
     */
    std::map<std::string, std::map<std::string, std::string>> placementEnv;

    /**
     * The spawn of a placement written in the object form
     * `{"host": "<h>", "spawn": true}`, by the same key as placements; absent
     * for the string form and for an object without spawn, which attach. True
     * means the deployment OWNS the explicit, document-named subproblem
     * services the key wins: it spawns them on that host under their own ids.
     */
    std::map<std::string, bool> placementSpawn;

    std::string defaultHost;
    std::string infoRepoHost;

    /** "keep" (default) | "drain". */
    std::string onChannelLoss = "keep";

    /** The built-in profile: no file, no hosts, today's single-host shape. */
    bool isLocal() const noexcept { return file.empty() && hosts.empty(); }

    /** The conductor's host, or nullptr for `local`. */
    const pf_DeployProfileHost* conductor() const noexcept
    {
        const auto found = hosts.find(conductorHost);
        return found == hosts.end() ? nullptr : &found->second;
    }
};

namespace pf_DeployProfiles
{

inline constexpr const char* kSchemaVersion = "pf.deploy_profile.v1";

/** The built-in profile. */
pf_DeployProfile localProfile();

/**
 * Where `--profile VALUE` reads from: VALUE itself when it carries a slash,
 * else <home>/.plasticfog/profiles/<VALUE>.json. "local" names no file.
 */
std::string pathFor(const std::string& value, const std::string& home);

/**
 * Read a profile file. False with the FIRST error by name -- the file
 * unreadable, not JSON, not pf.deploy_profile.v1, or any check parse() makes.
 */
bool read(const std::string& path, pf_DeployProfile& profile, std::string& error);

/**
 * Check and load a profile document. `path` is for the messages only. Every
 * defect is refused by name; a profile that parses is one the plan can place
 * against (the plan's own checks follow in pf_DeployPlanner::resolve).
 */
bool parse(
    const pf_JsonValue& document,
    const std::string& path,
    pf_DeployProfile& profile,
    std::string& error);

/**
 * The host a process lands on: its instance's placement, else its binding's,
 * else its role's, else defaultHost. Returns the host name through `hostName`
 * and the host, or nullptr when the chosen name is not a host of the profile
 * (parse() refuses that, so a parsed profile never yields nullptr).
 */
/**
 * The env map of the placement key that won for a process --
 * the same most-specific key hostFor() chooses -- or an empty map.
 */
std::map<std::string, std::string> envFor(
    const pf_DeployProfile& profile,
    const std::string& instance,
    const std::string& binding,
    const std::string& serviceRole);

const pf_DeployProfileHost* hostFor(
    const pf_DeployProfile& profile,
    const std::string& instance,
    const std::string& binding,
    const std::string& serviceRole,
    std::string& hostName);

/**
 * Whether the placement key that won for a process says `"spawn": true` --
 * the same most-specific key hostFor() chooses -- and false when that key
 * carries no spawn or no key names the process. The planner asks it per
 * binding, with no instance.
 */
bool spawnFor(
    const pf_DeployProfile& profile,
    const std::string& instance,
    const std::string& binding,
    const std::string& serviceRole);

/** The hosts as `deploy plan --json` prints them: name -> the fields as read, the provider resolved. */
pf_JsonValue hostsJson(const pf_DeployProfile& profile);

} // namespace pf_DeployProfiles
