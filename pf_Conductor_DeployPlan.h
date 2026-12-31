//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// THE DEPLOY PLAN.
//
// Turns a stored revision plus a profile into an ORDERED LIST OF ACTIONS and
// nothing else.  Resolving a plan performs NO side effects: it starts no
// process, opens no socket, creates no directory and touches no registry.
// `pf deploy plan` prints exactly what `pf deploy start` would then execute,
// which is the only way an operator can read a deployment before consenting to
// it.
//
// WHAT AN ACTION IS
//
//   spawn     this deployment starts and OWNS the process
//   discover  the process is expected to be running already and is found
//             through the Register service's query machinery
//   attach    the binding names service ids outright; nothing is searched for
//             and nothing is started
//
// The three come straight from the four placement modes the schema already
// spells: explicit -> attach, query -> discover, spawn -> spawn, and auto ->
// whichever arm wins, with every skipped arm's reason recorded.  A fifth
// concept would be a concept the document cannot express.  Where a profile
// file's placement of an explicit SUBPROBLEM binding says spawn, explicit ->
// spawn instead: one spawn per id the binding names, each owning that
// document id (stageServiceId below).
//
// PER-SERVICE DEADLINES, NOT ONE SHARED CLOCK.
//
// Every action carries its own readiness deadline, because when one clock
// governs a parent and a child, the parent's timer expires while the child
// is still working, the
// parent reports its own timeout, and the child's account of WHY arrives after
// nobody is listening.  The exit code is right and the explanation is missing,
// which is the failure class this whole plan shape exists to prevent.  A
// deadline that fires therefore always NAMES ITS SERVICE.
//
// THE READINESS KIND IS MEASURED, NOT ASSUMED.  See
// docs/design/deployment_supervisor.md and the probe at the top of
// tests/unit/pf_Conductor_Supervisor_Tests.cpp.  The three kinds below are
// what this system can actually observe:
//
//   process_banner        the service's own startup banner appears in the log
//                         this deployment captured.  Exactly what
//                         tests/e2e/lib.sh pf_lib_wait_for gates on.
//   registry_registration the Register service has ACKNOWLEDGED this service:
//                         one PF_REGISTRY_ACK line per row it inserted
//                         (pf_RegistrationAck.h).  Exactly what
//                         pf_lib_wait_for_count gates on, and the first output
//                         proving a service is discoverable rather than merely
//                         running.
//   registry_query        the whole set is confirmed through the registry, by
//                         the same pf.service_query.v1 path pf_App
//                         --wait-services re-issues (pf_Submit_Flow.cpp,
//                         run()).
//
// There is deliberately NO "service_status" kind.  PF_SERVICE_STATUS is a
// FAILURE channel -- pf_ServiceStatus_Writer.h says so in its own header, and
// the three service mains hand their writer straight to a solver manager with
// no startup record anywhere -- so it is silent on exactly the path a
// readiness gate has to decide.  Naming a kind this build cannot observe would
// be the plan claiming a capability it does not have.

#pragma once

#include "pf_Conductor_DeployProfile.h"
#include "pf_HostMap.h"
#include "pf_TransportRtps.h"
#include "pf_Json.h"
#include "pf_ProblemInput.h"

#include <cerrno>
#include <cstdlib>
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

/** How a plan step establishes that its service is ready. */
enum class pf_DeployReadinessKind
{
    ProcessBanner,
    RegistryRegistration,
    RegistryQuery
};

/** What a plan step does about its service. */
enum class pf_DeployActionKind
{
    Spawn,
    Discover,
    Attach
};

/**
 * One alternative of an `auto` binding, carried in the plan whether or not it
 * wins.  An operator reading a plan has to be able to see what WOULD have been
 * tried and why -- "it spawned" is not an explanation without "and the query
 * arm would have fired first if anything had registered".
 */
struct pf_DeployFallback
{
    pf_DeployActionKind action = pf_DeployActionKind::Attach;
    /** Why this arm would fire, stated in the plan rather than at run time. */
    std::string why;
    /** Filled in by the supervisor once an arm has actually been tried. */
    std::string outcome;
};

/** The alternatives of one auto binding, in the order the document wrote them. */
struct pf_DeployFallbackChain
{
    std::string binding;
    std::vector<pf_DeployFallback> alternatives;
};

/** One ordered step of a deployment. */
struct pf_DeployAction
{
    pf_DeployActionKind action = pf_DeployActionKind::Attach;

    /** "register" | "overallProblem" | "priceMaster" | "priceSubproblem" | ... */
    std::string serviceRole;

    /** "<nodeId>/<role>" for a document binding; empty for the infrastructure services. */
    std::string binding;

    /** pf_RegService | pf_OvrService | pf_RmpService | pf_SubService. */
    std::string binary;

    /** The directory this deployment copies from when it spawns. */
    std::string stagedDir;

    /**
     * The document service id a spawned process must OWN: the id an explicit
     * subproblem binding names, when the profile's placement says spawn. The
     * staging writes it into the copy's pf_Subprob_Service_Id.ini and the
     * registration gate awaits it. Zero for every other action, and then not
     * printed -- a pool spawn keeps the id its staged directory carries.
     */
    std::uint64_t stageServiceId = 0U;

    /** Argument vector, exclusive of the binary itself. */
    std::vector<std::string> args;

    int domain = 0;
    int inforepoPort = 0;

    /** Service ids of attached members and of spawned members once their identity is read at startup. */
    std::vector<std::uint64_t> serviceIds;

    /** The registry query this action resolves, for discover. */
    std::string queryType;
    std::uint32_t queryCount = 1U;

    /**
     * The fact that DECIDES readiness for this action, and its own clock.
     * A spawned registrant is ready when the Register service has recorded it;
     * the Register service itself registers with nobody, so its banner is the
     * decision.  Discover and attach are decided by the registry query.
     */
    pf_DeployReadinessKind readinessKind = pf_DeployReadinessKind::ProcessBanner;
    int readinessDeadlineSeconds = 30;

    /**
     * A SECOND, EARLIER per-service clock for a spawned process: how long its
     * own startup banner may take to appear.  Two clocks rather than one
     * because the two failures are different and an operator has to be able to
     * tell them apart -- "it never started" and "it started and never
     * registered" call for completely different next steps.  Zero means the
     * action spawns nothing and the banner clock does not apply.
     */
    int bannerDeadlineSeconds = 0;

    /** The per-run instance name: "reg", "ovr", "rmp", "sub1"... */
    std::string instance;

    /**
     * For an action of an auto binding's chain: the alternative it belongs to,
     * 0 for the first. An arm may be several actions (a spawn of two), and the
     * arm that resolves is started whole.
     */
    std::size_t autoArm = 0U;

    /**
     * The WHOLE ordered chain of an `auto` binding, one fully-formed action per
     * alternative, with this action being a copy of the first.
     *
     * The chain is carried rather than pre-decided because deciding it would
     * mean looking at the registry, and looking at the registry would make
     * `deploy plan` a side effect.  The supervisor tries these in order at
     * START time and records which arm won and why every earlier one did not.
     *
     * A vector of an incomplete type is well defined, and it is the same shape
     * pf_PlacementSpec::alternatives already uses for exactly this reason: one
     * type describes one concept at both depths.  Nesting cannot occur -- the
     * codec refuses a nested auto by name.
     */
    std::vector<pf_DeployAction> autoAlternatives;

    /**
     * Probe budget for an `auto` arm, seconds.  Deliberately SHORT and
     * deliberately not the same number as readinessDeadlineSeconds: trying an
     * arm is a probe that must fail fast so the next arm gets its turn, while
     * a binding that states `query` outright is an operator saying "wait for
     * this", and waiting is then the correct behaviour.
     */
    int armProbeSeconds = 0;

    /**
     * WHERE THIS PROCESS RUNS. Empty under profile `local`, and
     * then not printed, so the local plan carries no host. Under a profile
     * file: the host's name and address, the provider
     * (`local` | `launch` | `ssh`) and, for launch and ssh, the launcher
     * (pf_Launch on that host), the directory pf_Launch stages from and the
     * private copy it makes -- `<runRoot>/deploy-<id>/<instance>`, the `<id>`
     * bound at deploy.start (bindDeployId); for ssh the ssh target and the env
     * script the remote shell sources.
     */
    std::string host;
    std::string address;
    std::string provider;
    std::string launcher;
    std::string remoteStagedDir;
    std::string remoteRunDir;
    std::string sshTarget;
    std::string envScript;

    /**
     * The placement's env map (`NAME`, `VALUE` pairs, by name),
     * set in the CHILD's environment only -- `--env NAME=VALUE` on pf_Launch's
     * line for launch and ssh, setenv between fork and exec for local. Empty
     * for a string placement, and then not printed.
     */
    std::vector<std::pair<std::string, std::string>> env;
};

/** The whole plan. */
struct pf_DeployPlan
{
    std::string app;
    std::int64_t rev = 0;
    std::string profile = "local";
    std::string problemId;
    std::string rootNodeId;

    int domain = 0;
    int inforepoPort = 0;

    bool infoRepoSpawn = false;
    int infoRepoPort = 0;

    /**
     * True when infoRepoSpawn depends on how an `auto` binding resolves.
     *
     * The infrastructure -- InfoRepo, Register, OverallProblem -- is brought up
     * if and only if something is actually going to be spawned, and with an
     * auto binding that is not known until the arms have been tried.  A plan
     * that promised an InfoRepo it might not start, or hid one it might, would
     * be describing a different deployment from the one that runs.
     */
    bool infoRepoConditional = false;

    /** Where a spawned deployment stages its private copies from. */
    std::string stagingRoot;

    /**
     * The profile as read -- the built-in `local`, or a
     * pf.deploy_profile.v1 file (pf_Conductor_DeployProfile.h). Its file, its
     * conductorHost, its hosts and its onChannelLoss are printed only for a
     * file profile.
     */
    pf_DeployProfile deployProfile;

    /** The conductor's host's address under a file profile; empty for `local`. */
    std::string conductorAddress;

    /**
     * Where the InfoRepo binds and where every child is pointed
     * (`-DCPSInfoRepo <address>:<port>`): the conductor's address under a file
     * profile; empty for `local`, where it is `localhost` as it always is.
     */
    std::string infoRepoAddress;

    std::vector<pf_DeployAction> actions;
    std::vector<pf_DeployFallbackChain> fallbacks;

    /**
     * THE DISCOVERY FORM every spawn is started under (the key
     * pf.transport.discovery): "repository" -- a DCPSInfoRepo and
     * `-DCPSInfoRepo <address>:<port>` on every child, as this plan always
     * is -- or "rtps": NO InfoRepo is spawned and every child takes
     * `-DCPSConfigFile pf_rtps.ini`, the file the supervisor writes into its
     * private copy (pf_TransportRtps.h). Printed only under rtps, so a
     * repository plan's bytes are what they were.
     */
    std::string discovery = "repository";

    /**
     * Under rtps: the configuration file's text by host name (the empty name
     * is the conductor's host under `local`); the form (`multicast`, or
     * `unicast_peers` when pf.transport.peers names a file or a profile names
     * hosts); the addresses the peers line names; and what one participant's
     * announcements add to the network, in bytes per second.
     */
    std::map<std::string, std::string> rtpsIniByHost;
    std::string rtpsForm;
    long rtpsPeerAddresses = 0;
    double discoveryBytesPerSecond = 0.0;

    /**
     * THE HOST MAP (the key pf.hosting.host_map; pf_HostMap.h), when one is
     * named: the file, and each host's address by name. Under a map -- and
     * only under the built-in profile `local`; a file profile places by its
     * own hosts and the two are refused together -- every spawn the map
     * leaves on `local` is started in THE FORM for the local address (a
     * transport file with local_address=<address>:, -ORBListenEndpoints
     * iiop://<address>:, the InfoRepo at <address>:<port>), which is what
     * lets a process of another host reach it; and a spawn the map places on
     * ANOTHER host is STATED, NOT STARTED: its action becomes `attach` with
     * its host and address beside it, this deployment starts nothing for it
     * and signals nothing, and the submission's own registry query confirms
     * it. (The map says where; a deploy profile's `ssh` provider is how this
     * supervisor starts a process elsewhere.) Printed only when a map is
     * named.
     */
    std::string hostMapFile;
    std::map<std::string, std::string> hostMapAddresses;

    /**
     * THE PAIRS among the instances this plan spawns, each as (first, second)
     * where the SECOND is the one a repair restarts: for each boundary of the
     * document, (the parent node's master instance, the child node's master
     * instance when the child is a mid, else its subproblem instance); and,
     * when the plan spawns the OverallProblem service, ("ovr", each master and
     * subproblem instance), the pair a module travels on. The supervisor's
     * pair pre-flight reads them (pf_PairPreflight.h): each pair must hold its
     * two TCP links before the deployment is reported ready. A pair with an
     * end a host map places on another host is listed too: the supervisor
     * counts it as not checked (it reads its own host's socket table only).
     */
    std::vector<std::pair<std::string, std::string>> pairs;

    /** Diagnostics the resolver produced.  A non-empty list means no plan. */
    std::vector<std::string> errors;

    bool ok() const noexcept { return errors.empty(); }
};

namespace pf_DeployPlanner
{

const char* toString(pf_DeployActionKind kind) noexcept;
const char* toString(pf_DeployReadinessKind kind) noexcept;

/** Everything the resolver needs that is not in the document. */
struct Context
{
    std::string app;
    std::int64_t rev = 0;
    std::string profile = "local";

    /** The staged application directory; the sibling service directories come from its parent. */
    std::string applicationDirectory;

    /** Where per-service directories are copied FROM.  Empty means the app dir's parent. */
    std::string stagingRoot;

    int domain = 0;
    int inforepoPort = 0;

    /** Per-service readiness deadlines, seconds.  Never one shared clock. */
    int bannerDeadlineSeconds = 30;
    int registrationDeadlineSeconds = 60;
    int registryQueryDeadlineSeconds = 60;

    /** Probe budget for one `auto` arm.  Short by design; see pf_DeployAction. */
    int armProbeSeconds = 2;

    /**
     * The profile `--profile` named, READ BY THE CONDUCTOR
     * before resolve() (localProfile() when none is named); when its file
     * could not be read or did not parse, the first error by name, which
     * becomes the plan's one error.
     */
    pf_DeployProfile deployProfile = pf_DeployProfiles::localProfile();
    std::string profileError;

    /** The conductor's run root: a `launch` action's private copy lives under it. */
    std::string runRoot;

    /** pf_Launch beside the conductor's own binary: a `launch` host's launcher unless the profile names one. */
    std::string launcherDefault;

    /**
     * THE DISCOVERY FORM, resolved by the conductor before resolve()
     * (pf_Config.h, pf_DiscoveryFor(): the key pf.transport.discovery when it
     * is set; else `repository` when an InfoRepo port is named on the
     * command line; else the key's default, `rtps`). "repository" here, so a
     * caller that builds a Context by hand plans what it always planned.
     */
    std::string discovery = "repository";

    /** pf.transport.domain_gain and pf.transport.resend_period_s. */
    int domainGain = 2;
    int resendPeriodSeconds = 1;

    /**
     * pf.transport.peers, READ BY THE CONDUCTOR before resolve(): the hosts
     * of the peers file, or the first error by name (which becomes the plan's
     * one error). Empty and no error: no peers file is named.
     */
    std::vector<pf_RtpsPeerHost> peers;
    std::string peersError;

    /**
     * This host's own address among the peers (the line of the peers file
     * whose address one of this host's interfaces holds). Under a file
     * profile the conductor's host's address is used instead.
     */
    std::string localAddress;

    /**
     * pf.hosting.host_map, READ BY THE CONDUCTOR before resolve(): the file
     * as the key names it (empty: no map), the map, or the first error by
     * name (which becomes the plan's one error).
     */
    std::string hostMapFile;
    pf_HostMapFile hostMap;
    std::string hostMapError;
};

/**
 * Resolve a plan.  Pure: reads the definition and the context and produces a
 * plan value.  On any refusal the plan carries errors and no actions, so a
 * caller cannot half-execute one.
 */
pf_DeployPlan resolve(const pf_ProblemDefinition& definition, const Context& context);

/** The plan as the wire and `pf deploy plan --json` see it.  Deterministic. */
pf_JsonValue toJson(const pf_DeployPlan& plan);

/** Human rendering for `pf deploy plan` with no --json. */
std::string toText(const pf_DeployPlan& plan);

/**
 * Binds the deploy id into every remote run directory. The id
 * (`<app>-r<rev>-<pid>.<seq>-<token>`, deploymentId()) exists only once deploy.start has made it, so
 * a plan prints `<runRoot>/deploy-<id>/<instance>` with the literal `<id>`
 * and the conductor binds it here before the supervisor starts. A plan under
 * `local` is untouched.
 */
void bindDeployId(pf_DeployPlan& plan, const std::string& deployId);

/** AF_UNIX's budget for a socket path: sun_path is 108 bytes with the terminator. */
inline constexpr std::size_t kSocketPathLimit = 107U;

/** The width of a conductor life's token in a deploy id: eight hex digits. */
inline constexpr std::size_t kLifeTokenDigits = 8U;

/**
 * A TOKEN ONE CONDUCTOR'S LIFE ALONE CARRIES: eight hex digits from the system's random source, formed once when the
 * conductor is made. The application, the revision, the process id and the sequence repeat for a conductor given an
 * earlier conductor's process id; with the token beside them each life's deploy ids are its own, so no launcher reads
 * an earlier deployment's claim as its own and no deployment stages into another's directory.
 */
std::string lifeToken();

/**
 * The deploy id `<app>-r<rev>-<pid>.<seq>-<token>`. The process id is the digits between the last '-' and the last '.'
 * before the token, which carries neither: the stale sweep reads it there.
 */
std::string deploymentId(const std::string& app, std::int64_t rev, long long pid, long long sequence,
                         const std::string& token);

} // namespace pf_DeployPlanner

/**
 * The caller supplies the authored placement in placement. A discovered
 * binding resolves to its authored auto arm, query intact; a direct query
 * returns false and leaves the authored placement unchanged. Any other binding
 * resolves to the explicit ids of every attached and spawned member, frozen at
 * startup (a document-named spawn supplies its stageServiceId); false leaves
 * the authored placement unchanged when any member has no resolved id.
 */
bool pf_DeployPlacementFor(const std::vector<const pf_DeployAction*>& actions, pf_JsonValue& placement);

/** Read one positive decimal service id within the codec's representable range. */
inline bool pf_DeployServiceIdFromText(const std::string& pf_text, std::uint64_t& pf_id)
{
    pf_id = 0U;
    const std::size_t pf_first = pf_text.find_first_not_of(" \t\r\n");
    const std::size_t pf_last = pf_text.find_last_not_of(" \t\r\n");
    if (pf_first == std::string::npos) return false;
    const std::string pf_digits = pf_text.substr(pf_first, pf_last - pf_first + 1U);
    if (pf_digits.find_first_not_of("0123456789") != std::string::npos) return false;
    char* pf_end = nullptr;
    errno = 0;
    const unsigned long long pf_value = std::strtoull(pf_digits.c_str(), &pf_end, 10);
    if (errno == ERANGE || pf_end == nullptr || *pf_end != '\0' ||
        pf_value == 0ULL || pf_value > kMaxServiceId) return false;
    pf_id = static_cast<std::uint64_t>(pf_value);
    return true;
}

/**
 * Every action of \p primary's auto chain that belongs to \p alternative's arm, in chain order: what the supervisor
 * starts when that arm resolves.
 */
inline std::vector<pf_DeployAction> pf_DeployArmOf(const pf_DeployAction& primary, const pf_DeployAction& alternative)
{
    std::vector<pf_DeployAction> arm;
    for (const pf_DeployAction& member : primary.autoAlternatives)
    {
        if (member.autoArm == alternative.autoArm) arm.push_back(member);
    }
    return arm;
}
