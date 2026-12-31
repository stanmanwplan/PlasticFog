//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// THE PROCESS SUPERVISOR.
//
// Executes a pf_DeployPlan: stages private copies, starts the processes the
// plan says to start, waits for each one's OWN readiness on its OWN deadline,
// and drains what it started.
//
// ---------------------------------------------------------------------------
// THE ONE INVARIANT EVERYTHING ELSE SERVES
// ---------------------------------------------------------------------------
//
//   THIS CLASS NEVER SIGNALS A PROCESS IT DID NOT START.
//
// Not "tries not to".  Every signal goes to a pid that came back from this
// object's own fork() and that still passes a three-part identity check --
// pid, start time, and argv[0] -- read out of /proc at the moment of the
// signal.  A pid is a reusable integer: between the moment a child dies and
// the moment a drain runs, the kernel is free to hand that number to something
// else entirely, and a supervisor that skipped the check would eventually
// SIGKILL an unrelated process belonging to the operator.  The start time is
// what makes the check sound: it is the one field a recycled pid cannot
// reproduce.
//
// The same rule is why a DISCOVERED service is never touched.  A deployment
// that attached to a constellation somebody else is running has no claim on
// it, and `deploy stop` reports those services as left-running rather than
// tidying up something that is never its property.
//
// ---------------------------------------------------------------------------
// THE STAGING IS THE HARNESS'S, GENERALIZED
// ---------------------------------------------------------------------------
//
// tests/e2e/run_scenario.sh, run_generalized.sh and run_nested.sh stage this
// constellation the same way, and every green lane is
// evidence for that recipe rather than for a new one.  So the supervisor does
// what they do, in the same order and for the same reasons:
//
//   * a PRIVATE COPY of each service directory, never the tracked tree, and
//     never build/ as a working directory;
//   * pf_Domain_Id.ini written into each copy so the deployment lands on its
//     own domain (LF only, one line);
//   * DCPSInfoRepo FIRST when the plan says to spawn one, gated on a non-empty
//     repo.ior rather than on a sleep;
//   * -DCPSInfoRepo localhost:<port> on every child;
//   * dependency order Register -> OverallProblem -> masters -> subproblems;
//   * STDIN HELD OPEN ON A FIFO.  This is not a detail.  pf_App,
//     pf_RegService and pf_OvrService block in `cin >>`, and std::signal
//     installs with restart semantics, so a SIGTERM alone leaves the read
//     blocked; but closing stdin instead is worse, because EOF turns those
//     main loops into 100%-CPU busy spins.  The harness holds a fifo open and
//     writes a real token ("1\n", because operator>> skips whitespace and a
//     bare newline leaves the read blocked).  So does this.
//
// ---------------------------------------------------------------------------
// READINESS, AND WHAT THIS BUILD CAN HONESTLY CHECK
// ---------------------------------------------------------------------------
//
// See docs/design/deployment_supervisor.md for the probe that decided this.
// In short: PF_SERVICE_STATUS is a failure channel and is silent on a healthy
// startup, so it cannot decide readiness; and this build has NO resolve-only
// mode of pf_App, so there is no non-perturbing registry probe short of a
// submission.  What the supervisor can therefore check, it checks properly:
//
//   spawned process   its own startup banner in the log THIS deployment
//                     captured (its own clock), and then its REGISTRATION
//                     ACKNOWLEDGEMENT (pf_RegistrationAck.h) in the Register
//                     service log THIS deployment owns (a second, separate
//                     clock) -- the acknowledgement of ITS OWN service id,
//                     read from its staged id file (matched, not
//                     counted).  Two clocks because "it never started" and "it
//                     started and never registered" are different failures
//                     needing different next steps.
//   discovered/attached
//                     the InfoRepo endpoint is reachable, on its own clock --
//                     with no InfoRepo there is no discovery at all and no
//                     service can be registered, which is a real answer.
//                     Per-service registration is then confirmed by the
//                     submission's own registry query, which fails with
//                     exit_ServicesUnavailable (8) and a missing-services
//                     report naming each shortfall.  The status says so
//                     rather than claiming a check that is not made.
//
// ---------------------------------------------------------------------------
// RESTART POLICY: NONE, IN V1
// ---------------------------------------------------------------------------
//
// A child that exits is recorded as exited with its code and is not restarted.
// Restart with backoff is a roadmap item and is named as one; a v1 that
// restarted silently would hide exactly the failure a deployment exists to
// surface.

#pragma once

#include "pf_Clock.h"
#include "pf_Conductor_DeployPlan.h"
#include "pf_Json.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include <sys/types.h>

/**
 * THE MALLOC TUNABLES A MASTER IS
 * LAUNCHED UNDER. An idle RMP service's RSS grows about 115
 * bytes per foreign PF_SERVICE_STATUS sample under glibc's default arenas and
 * stays flat under one arena with a 128 KiB trim threshold. The value to put in
 * GLIBC_TUNABLES for a master (pf_RmpService, the root's and every mid's
 * binary) -- exactly glibc.malloc.arena_max=1:glibc.malloc.trim_threshold=131072
 * -- or empty: for any other binary (a leaf's line carries none), and when the
 * operator's environment already sets GLIBC_TUNABLES or MALLOC_ARENA_MAX (the
 * operator's setting wins). Pure, so the unit holds it.
 */
std::string pfSupervisorMallocTunables(
    const std::string& binary, bool operatorSetsTunables, bool operatorSetsArenaMax);

/** Where one supervised process is in its life. */
enum class pf_SupervisedStatus
{
    Planned,
    Spawning,
    Ready,
    Bound,     // discovered or attached: not ours, not started, not signalled
    Draining,
    Exited
};

/** One process this deployment knows about, owned or not. */
struct pf_SupervisedProcess
{
    std::string instance;      // "reg", "ovr", "rmp", "sub1", "inforepo"
    std::string serviceRole;
    std::string binding;
    std::string binary;
    std::string workingDirectory;
    std::string logPath;
    std::string pidFilePath;

    /** True only when this object's own fork() produced the pid. */
    bool owned = false;

    pid_t pid = 0;
    unsigned long long startTicks = 0ULL;
    std::string cmdline;

    pf_SupervisedStatus status = pf_SupervisedStatus::Planned;
    bool hasExitCode = false;
    int exitCode = 0;
    int terminatingSignal = 0;

    /** Which arm of an auto binding produced this, and why the others did not. */
    std::string arm;
    std::vector<std::string> skippedArms;

    /** How readiness is decided, or why it cannot be. */
    std::string readiness;
    std::string readinessNote;

    /** Non-empty when a deadline fired.  ALWAYS names the service. */
    std::string failure;

    std::string startedUtc;
    std::string finishedUtc;

    /** Held open so the child's `cin >>` never sees EOF; closed at drain. */
    int stdinWriteFd = -1;

    //-----------------------------------------------------------------------
    // A PROCESS STARTED THROUGH pf_Launch -- on this host under
    // the `launch` provider, on another under `ssh`. `pid`, `startTicks` and
    // `cmdline` are then the CHANNEL's: the local child this object forked
    // (pf_Launch itself, or the ssh client whose remote command it is), the
    // only pid this object ever signals. The service's own identity on its
    // host comes from the launcher's `started` line (remotePid, ...) and is
    // never signalled from here: `term` is written into the channel and the
    // launcher drains its own child. Under `local` every field below is empty.
    //-----------------------------------------------------------------------
    std::string provider;          // "" (local) | "local" | "launch" | "ssh"
    std::string host;
    std::string address;
    std::string sshTarget;
    std::string envScript;
    std::string launcher;
    std::string remoteRunDir;
    std::string onLoss;            // keep | drain
    std::string launchLogPath;     // <deploy>/<instance>.launch.log -- the channel's stderr
    std::string idDirectory;       // where the registrant's id file is read: the staged source for launch and ssh
    pid_t remotePid = 0;
    unsigned long long remoteStartTicks = 0ULL;
    std::string remoteCmdline;
    std::string remoteHost;
    std::string remoteStartedUtcHost;
    std::string channelState;      // attached | lost | reattaching <n> | exited
    int reattachCount = 0;
    int reattachAttempt = 0;
    int restartCount = 0;          // how many times `deploy restart` re-ran this row's action
    pf_RawClock::time_point nextReattachAt{};
    std::string channelLostUtc;    // the last loss's UTC, on the row
    std::string lastAttemptUtc;    // the last re-attach attempt's UTC
    std::size_t launchLogScanFrom = 0U;   // the launch log is read from here for started/attached/exited
    bool remoteKilled = false;
    std::string drainedBy;         // term | eof | kill | none
    std::string channelNote;       // what became of the channel itself at the drain
    bool leftRunningRemote = false; // the drain could not reach it (keep): reported, never signalled

    bool isChannel() const noexcept { return provider == "launch" || provider == "ssh"; }
};

struct pf_SupervisorOptions
{
    /** Root under which per-deployment directories are made. */
    std::string runRoot;

    /** The DCPSInfoRepo executable.  Empty means "DCPSInfoRepo", found on PATH. */
    std::string infoRepoBinary;

    /** Seconds SIGTERM plus a stdin token is given before SIGKILL. */
    int terminateGraceSeconds = 10;

    /** Seconds a spawned DCPSInfoRepo is given to write a non-empty repo.ior. */
    int infoRepoDeadlineSeconds = 15;

    /**
     * This conductor's own build stamp (pf_BuildStamp.h). Before
     * the first `launch` or `ssh` spawn of a deployment, each such host's
     * `pf_Launch --version` is compared with it and a difference refuses the
     * start by name, nothing spawned. Empty disables the check (the units).
     */
    std::string buildStamp;
};

class pf_Conductor_Supervisor
{
public:
    pf_Conductor_Supervisor();
    ~pf_Conductor_Supervisor();

    pf_Conductor_Supervisor(const pf_Conductor_Supervisor&) = delete;
    pf_Conductor_Supervisor& operator=(const pf_Conductor_Supervisor&) = delete;

    void configure(const pf_SupervisorOptions& options);
    const pf_SupervisorOptions& options() const noexcept;

    /**
     * Execute a plan.  Returns false with a diagnosis on the first readiness
     * deadline that fires; the deadline message ALWAYS names its service, and
     * whatever is started stays recorded so `deploy status` and `deploy stop`
     * can both see it.
     */
    bool start(const pf_DeployPlan& plan, const std::string& deployId, std::string& error);

    /** The live table. */
    const std::vector<pf_SupervisedProcess>& processes() const noexcept;

    /**
     * The actions as ACTUALLY RESOLVED -- one per binding, with each auto
     * binding collapsed onto the arm that won.
     *
     * This is what makes a deployed submission honest: a deployment IS the
     * placement resolution, so the document that is submitted afterwards
     * carries the resolved form rather than the authored one.  Without it, a
     * `spawn` placement would reach pf_Submit_Flow, which resolves placements
     * against the registry and has no concept of starting anything -- it would
     * fail with exit_PlacementUnresolved against processes that are up and
     * registered, which is the worst kind of wrong answer.
     */
    const std::vector<pf_DeployAction>& resolvedActions() const noexcept;

    /** Refresh exit codes for owned children without blocking. */
    void reap();

    /**
     * reap(), then THE RECOVERY LOOP for channels: a
     * channel that exited without an `exited` line is `lost`; under `keep` a
     * new client is forked with `--attach <remoteRunDir> --from <the local
     * log's size>` at 1, 2, 4, 8, 16 and then every 30 s until it reports
     * `attached` (the row `reattaching <n>`, then `attached`, reattachCount +
     * 1) or `exited`/`gone` (Exited); under `drain` a `--probe` on the same
     * schedule until it reports the wrapper's own exit. Called by the
     * conductor's serving loop when it is idle and by deploy.status; cheap,
     * never blocking.
     */
    void tick();

    pf_JsonValue statusJson() const;

    /**
     * Drain: SIGTERM plus the stdin token, then SIGKILL, per-stage timeouts.
     * ONLY pidfile-verified children of this object are signalled; everything
     * else is reported as left running.  Idempotent.
     */
    void drain(pf_JsonValue& report);

    /**
     * `deploy restart <instance>`.
     * Re-runs the instance's resolved ACTION: the drain ladder on the live row
     * first (term, the grace, kill -- said in the report), the same staged
     * copy, a FRESH run directory `<instance>.<restartCount>` (the stream
     * `<instance>.log` appended, a channel's new launch log beside the old),
     * readiness awaited on the row's own deadlines with the Register's
     * acknowledgement of THIS id read after the restart's offset in its log;
     * the row keeps its place with restartCount + 1, its pid, remote pid,
     * channel and startedUtc replaced. REFUSED BY NAME (\p refusal says which:
     * not_found, not_owned, inforepo, channel) for an unknown instance, a row the
     * deployment does not own, the InfoRepo, a row whose channel is lost or
     * re-attaching. Never automatic: an operator's verb.
     */
    bool restart(const std::string& instance, pf_JsonValue& report, std::string& refusal, std::string& error);

    bool deployed() const noexcept;
    /**
     * True once drain() ran -- the deployment is
     * STOPPED and its record kept (deployed() stays true); a second start is
     * refused by name: one deployment per conductor life.
     */
    bool drained() const noexcept;
    const std::string& deployId() const noexcept;

    /**
     * On conductor start: read every pidfile under runRoot and remove the ones
     * whose process is gone.  KILLS NOTHING.  A pidfile whose pid is alive and
     * still passes the identity check belongs to a live deployment this
     * conductor did not start, and is left exactly where it is.
     */
    static pf_JsonValue sweepStalePidFiles(const std::string& runRoot);

    /**
     * The three-part identity check, exposed because it is the whole of the
     * never-signal-what-is-not-ours rule and therefore has its own tests.
     */
    static bool identityMatches(
        pid_t pid,
        unsigned long long startTicks,
        const std::string& cmdline);

    /** /proc/<pid>/stat field 22.  0 when the process is gone. */
    static unsigned long long readStartTicks(pid_t pid);

    /** /proc/<pid>/cmdline argv[0].  Empty when the process is gone. */
    static std::string readCmdline(pid_t pid);

    static const char* toString(pf_SupervisedStatus status) noexcept;

    /** The startup banner a given binary prints, from tests/e2e/lib.sh's table. */
    static std::string bannerFor(const std::string& binary);

    /**
     * The file a registrant binary reads its own service id
     * from, in its working directory -- the id it registers with. Empty for a
     * binary that registers nothing.
     */
    static std::string serviceIdFileFor(const std::string& binary);

    /**
     * The service ids a Register's log acknowledges -- the
     * service_id= of every PF_REGISTRY_ACK record, a first ADD's or a
     * replacement's, in log order and with repeats. Nothing else names an
     * acknowledged id: not a heartbeat, not a recreated row, not narration.
     */
    static std::vector<unsigned long long> acknowledgedServiceIds(const std::string& registerLog);

private:
    bool spawnInfoRepo(const pf_DeployPlan& plan, std::string& error);
    bool spawnAction(const pf_DeployAction& action, std::string& error, const std::string& lifeSuffix = std::string());
    // The drain ladder on ONE row, for a restart; \p drainedBy says term | kill | channel_ended | none.
    bool drainOne(pf_SupervisedProcess& process, std::string& drainedBy);
    void buildRestartReport(
        pf_JsonValue& report, const pf_SupervisedProcess& row, const std::string& drainedBy, bool wasLive,
        pid_t previousPid, pid_t previousRemotePid) const;
    bool stageDirectory(const pf_DeployAction& action, const std::string& into, std::string& error);
    bool awaitBanner(pf_SupervisedProcess& process, int deadlineSeconds);
    // \p fromOffset -- a restart reads the Register's acknowledgements written after it.
    bool awaitRegistration(pf_SupervisedProcess& process, int deadlineSeconds, std::size_t fromOffset = 0U);
    bool awaitInfoRepoReachable(pf_SupervisedProcess& process, int deadlineSeconds);

    /**
     * THE PAIR PRE-FLIGHT (pf_PairPreflight.h), run by start() once every row
     * is ready and before the deployment is reported so: every
     * parent-and-child pair of the plan among the processes this supervisor
     * spawned on its own host must hold its two TCP links. A pair still
     * incomplete after pf.hosting.pair_preflight_wait_s has its CHILD
     * restarted (restart(), once per child) and the tables are read again for
     * up to pf.hosting.pair_preflight_repair_s. Whatever the end, start()
     * goes on; the record (statusJson()'s pairPreflight) says what is found.
     * A pair with a process on another host, or one this deployment does not
     * own, is counted `notChecked`.
     */
    void pairPreflight();

    void writePidFile(const pf_SupervisedProcess& process) const;

    // The launch and ssh providers.
    bool checkBuildStamps(const std::vector<pf_DeployAction>& resolved, std::string& error);
    bool spawnThroughLauncher(const pf_DeployAction& action, std::string& error, const std::string& lifeSuffix = std::string());
    bool forkChannel(const std::vector<std::string>& argv, pf_SupervisedProcess& process, std::string& error);
    bool awaitStarted(pf_SupervisedProcess& process, int deadlineSeconds);
    bool readLaunchLogExit(pf_SupervisedProcess& process);
    void channelLost(pf_SupervisedProcess& process);
    void beginReattach(pf_SupervisedProcess& process);
    bool reattachSynchronously(pf_SupervisedProcess& process, int tries);
    std::string probeRemote(const pf_SupervisedProcess& process) const;

    pf_SupervisorOptions m_Options;
    std::string m_DeployId;
    std::string m_DeployDirectory;
    bool m_Deployed = false;
    bool m_Drained = false;
    int m_InfoRepoPort = 0;
    std::string m_InfoRepoAddress;   // empty under `local` (localhost), the conductor's address under a profile
    std::string m_OnChannelLoss;     // the plan's onChannelLoss (keep | drain)
    std::string m_RegisterLogPath;
    std::vector<pf_SupervisedProcess> m_Processes;
    std::vector<pf_DeployAction> m_Resolved;

    // The plan's discovery form ("repository" | "rtps"), and under rtps the
    // configuration file's text by host name, written into each private copy
    // as pf_rtps.ini (pf_TransportRtps.h).
    std::string m_Discovery = "repository";
    std::map<std::string, std::string> m_RtpsIniByHost;

    // The plan's parent-and-child pairs, and the pre-flight's record.
    std::vector<std::pair<std::string, std::string>> m_Pairs;
    pf_JsonValue m_PairPreflight;
    bool m_PairPreflightRan = false;
};
