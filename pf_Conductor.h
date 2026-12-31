//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// THE CONDUCTOR.
//
// A resident orchestrator that owns the catalog handle, the run registry, and
// the verb dispatcher behind the control socket described in
// pf_Conductor_ControlApi.h.  The `pf` CLI is a thin client of this and holds
// no state of its own.
//
// HOW A SUBMISSION REACHES THE RUNTIME.  run.submit and run.command exec the
// STAGED pf_App binary with the flags the end-to-end harness proves, and
// consume the results document it writes; the submission library is not
// linked into this process and called.  The deciding fact is not a preference:
//
//   pf_Submit_Flow::run() ends EVERY path -- all twenty-three of them -- with
//   participant.deleteParticipant() followed by TheServiceParticipant->
//   shutdown().  That second call is OpenDDS's process-global singleton
//   shutdown and it is one-way.  A resident daemon that served one run.submit
//   in-process could not serve a second: the first submission would take the
//   process's whole DDS service down with it.  Making the flow re-entrant
//   means restructuring participant lifetime inside pf_Submit_Flow.cpp.
//
//   Secondarily, pf_Submit_Flow.cpp is a SOURCE OF THE pf_App EXECUTABLE, not
//   a library.  Reaching it would mean either extracting a library out of
//   pf_App's source list or
//   compiling the whole submission path a second time with its DDS and DIP
//   dependencies behind it.
//
// So the conductor does not create a DDS participant.  It holds --domain and
// --inforepo-port as CONFIGURATION, checks the staged application directory's
// pf_Domain_Id.ini against --domain before it will submit anything, and passes
// -DCPSInfoRepo to the child exactly as tests/e2e/run_nested.sh does.  A
// participant created here would join the constellation's discovery for the
// life of the daemon and be used for nothing, which is a claim rather than a
// capability.
//
// REPEATED EXECUTION AND OBSERVATION.  The deploy.*, results.* and logs.*
// verbs are served here, and run records are PERSISTED: pf_run and
// pf_result_event carry them, and a run survives the daemon that produced it.
//
// A CAMPAIGN IS SYNCHRONOUS, AND THAT IS STATED RATHER THAN HIDDEN.  The
// conductor serves one connection at a time (see serve()), and a campaign
// executes its runs on that connection, streaming one event per decision.  So
// `pf campaign status` reports a campaign's recorded rows AFTER it returns, and
// a campaign in flight is observed through the event stream of the call that
// started it.  A background campaign would need a second serving thread and a
// second lock discipline; v1 says what it does instead of implying more.
//
// INGESTION IS EXEC-BASED, BY MEASUREMENT.  Two measured facts between them
// close off an in-conductor DDS reader: PF_SERVICE_STATUS is
// silent across a healthy startup, and TheServiceParticipant pins the FIRST
// InfoRepo endpoint for the life of the process -- so a resident daemon holding
// a participant could not serve a second deployment's InfoRepo at all.  The
// conductor therefore ingests the run directory's own results-document set,
// which is the artifact the run itself wrote, and parses it with the READ-ONLY
// pf_Results_* helpers.  What that gives is DOCUMENT-GRANULAR ingestion: every
// envelope the document carries, exactly once.  It is not a wire tap and does
// not claim to be one; see docs/design/run_policies_results_plane.md.

#pragma once

#include "pf_Clock.h"
#include "pf_Catalog.h"
#include "pf_Conductor_ControlApi.h"
#include "pf_Conductor_DeployPlan.h"
#include "pf_Conductor_LogRouter.h"
#include "pf_Conductor_RunScheduler.h"
#include "pf_Conductor_Supervisor.h"
#include "pf_SubmissionExit.h"   // pf_App's exit mapping, read for a run that ended on a signal

#include <atomic>
#include <chrono>
#include <functional>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include <sys/types.h>

/** Everything the daemon is configured with.  All of it is command-line addressable. */
struct pf_ConductorOptions
{
    /** Empty means pf_ControlApi::socketPath(). */
    std::string socketPath;

    /** Empty means pf_Catalog's own default ($PF_CATALOG_DB, else $HOME/.plasticfog). */
    std::string catalogDatabase;

    /**
     * The staged application directory: the working directory pf_App is run
     * in, and therefore the directory holding pf_App_Service_Id.ini,
     * pf_Register_Service_Id.ini and pf_Domain_Id.ini.  Empty disables
     * run.submit and run.command, which then answer "unavailable" -- a
     * conductor that cannot reach a constellation says so rather than failing
     * at the moment of use.
     */
    std::string applicationDirectory;

    /** Empty means <applicationDirectory>/pf_App. */
    std::string applicationBinary;

    /** Where exports, results documents and child logs go.  Empty means <socket dir>/runs. */
    std::string runRoot;

    /** 0 means "not stated"; a stated domain is CHECKED against the staging. */
    int domain = 0;
    int inforepoPort = 0;

    /**
     * 0 means "not stated", and then run.submit
     * passes pf_App NO --wait, so the definition's execution.results.waitSeconds
     * is the window; a positive value is the --wait every run.submit without its
     * own `wait` argument passes, as the conductor's --wait SEC states it.
     */
    int defaultWaitSeconds = 0;
    int defaultWaitServicesSeconds = 0;

    /**
     * Seconds added to a child's own --wait (and its
     * --wait-services) before the conductor kills it: --child-grace SEC. The
     * deadline is pfChildDeadlineSeconds() below.
     */
    int childGraceSeconds = 60;

    /**
     * Seconds a connection may stay without a complete
     * request line before the conductor closes it with one stderr line and no
     * reply (default 5: a legitimate client sends its one line within
     * milliseconds). 0 disables the bound. The unit sets it short.
     */
    int idleConnectionSeconds = 5;

    /**
     * Seconds a validation's pf_App --dry-run may run before the conductor
     * ends it (default 120); a validation it ends is reported as ended at its
     * deadline, with the child's message.
     */
    int validateSeconds = 120;

    /**
     * Where a SPAWNING deployment copies its private service directories
     * FROM.  Empty means the application directory's parent, which is
     * exactly the layout every harness stages: app/ beside reg/, ovr/, rmp/
     * and sub1..3/.  The supervisor never runs a service in this tree and
     * never writes to it.
     */
    std::string stagingRoot;
};

/** One submission this daemon ran, in memory AND in pf_run. */
struct pf_ConductorRun
{
    std::string runId;
    std::string app;
    std::int64_t rev = 0;
    std::string problemId;
    std::string rootNodeId;

    // CAMPAIGN MEMBERSHIP.  Empty for a one-off run.submit; a campaign's
    // id plus this run's ordinal inside it otherwise.
    std::string campaignId;
    std::int64_t runIndex = 0;

    // THE PROVENANCE PAIR.  contentHash is the STORED identity of the
    // revision; resolvedDocSha256 is the sha256 of the document bytes actually
    // handed to pf_App, which differ whenever a deployment resolved the
    // placements.  The catalog stores intent; the run directory holds the
    // resolution.  Both are recorded because a run described by only one of
    // them is a run nobody can reproduce.
    std::string contentHash;
    std::string resolvedDocSha256;

    /** "carried" | "cold" | "" (not a scheduled run).  The scheduler's decision. */
    std::string warmStart;

    /** Envelopes ingested out of this run's results-document set. */
    std::int64_t ingestedEnvelopes = 0;

    std::string specDirectory;
    std::string documentPath;
    std::string resultsPath;
    std::string snapshotPath;
    std::string logPath;

    int exitCode = 0;
    std::string status;
    /** The results document's proof word (proofStatus); empty where no document carried one. */
    std::string proofStatus;
    bool hasObjective = false;
    double objective = 0.0;
    std::string correlationId;
    std::string startedUtc;
    std::string finishedUtc;
};

/**
 * WHAT A CHILD pf_App'S EXIT
 * MEANS to the conductor, one pure reading per verb so the unit holds them.
 *
 * run.submit: 0 is a success; 11 (completed degraded: optimal, with a block
 * priced by its master in place of its own service) is a SUCCESS WITH A
 * WARNING -- ok, counted in runsSucceeded, consecutiveFailures reset, no
 * fail_fast stop -- because the answer is optimal and complete. Every other exit is a
 * failed run; 12 (halted: a command stopped the campaign) is named in the
 * failure's message.
 */
struct pf_ConductorRunExitReading
{
    bool succeeded = false;
    bool degraded = false;
    /** Added to "pf_App exited N" on a failure, in parentheses; empty: nothing. */
    std::string meaning;
};

/**
 * THE FACTS OF A RESULTS DOCUMENT pf_App's EXIT IS TAKEN FROM: the submission rejected before any result
 * (`rejected`), the final envelope arrived (`overall` present, `final` not false), a service error in that envelope
 * (`overall.serviceErrors`), its status, and its pricing distributed (`overall.provenance.pricing`, else no
 * `substitutedBlocks`). \p read: the document parsed as an object.
 */
struct pf_ConductorDocumentFacts
{
    bool read = false;
    bool rejected = false;
    bool finalArrived = false;
    bool envelopeServiceErrors = false;
    std::string status;
    bool pricingDistributed = true;
};

/**
 * THE EXIT AN ANSWER ON DISK STANDS FOR: what pf_App exits with for the document's facts, by its own mapping
 * (pf_SubmissionExit.h's submissionExit, the one copy): a rejection 9; no final envelope 3; an envelope with a
 * service error 9; else its status's exit, an optimal one whose pricing is not distributed 11. Read where pf_App
 * ended on a signal after it wrote its results document.
 */
inline int pf_ConductorExitForDocument(const pf_ConductorDocumentFacts& facts)
{
    return pf_Submit_Flow::submissionExit(facts.rejected, facts.finalArrived, facts.envelopeServiceErrors,
                                          pf_Submit_Flow::exitForStatusWord(facts.status), facts.pricingDistributed);
}

inline pf_ConductorRunExitReading pf_ConductorReadRunExit(int exitCode)
{
    pf_ConductorRunExitReading reading;
    if (exitCode == 0 || exitCode == 11)
    {
        reading.succeeded = true;
        reading.degraded = exitCode == 11;
        return reading;
    }
    if (exitCode == 12)
    {
        reading.meaning = "halted";
        return reading;
    }
    return reading;
}

/**
 * THE DEADLINE A CHILD pf_App RUNS
 * UNDER: its own --wait window, the services window it may spend before that
 * window even starts (--wait-services), and the conductor's grace -- their
 * SUM. Were the services window passed to the child and NOT added, a
 * run.submit with --wait 5 --wait-services 120 would be killed
 * deadline_exceeded at 65 s inside its own 120 s window. Pure, so the unit
 * holds it; run.command passes 0 services and its own grace of 30. A negative
 * term counts as 0; the sum is clamped to int.
 */
inline int pfChildDeadlineSeconds(
    long long waitSeconds, long long waitServicesSeconds, int childGraceSeconds)
{
    const long long total = (waitSeconds > 0 ? waitSeconds : 0) +
                            (waitServicesSeconds > 0 ? waitServicesSeconds : 0) +
                            (childGraceSeconds > 0 ? childGraceSeconds : 0);
    return total > 2147483647LL ? 2147483647 : static_cast<int>(total);
}

/**
 * run.command: 0 is what it is (published, and acknowledged where the verb
 * acknowledges); 3 is PUBLISHED and NOT ACKNOWLEDGED (command.not_acknowledged:
 * the acknowledgement wait ended unanswered); 9 is published and answered with
 * a target's structured failure; every other exit (4 refused, 6 transport, a
 * signal) is not published. Only 0 is a success, so `pf command`'s own exit
 * for an unacknowledged command stays non-zero.
 */
struct pf_ConductorCommandExitReading
{
    bool succeeded = false;
    bool published = false;
    bool acknowledged = false;
    /** Added to "pf_App --command exited N" on a failure; empty: nothing. */
    std::string meaning;
};

inline pf_ConductorCommandExitReading pf_ConductorReadCommandExit(int exitCode, bool acknowledging)
{
    pf_ConductorCommandExitReading reading;
    if (exitCode == 0)
    {
        reading.succeeded = true;
        reading.published = true;
        reading.acknowledged = acknowledging;
    }
    else if (exitCode == 3)
    {
        reading.published = true;
        reading.meaning = "published, not acknowledged";
    }
    else if (exitCode == 9)
    {
        reading.published = true;
        reading.meaning = "published; a target answered with a structured failure";
    }
    return reading;
}

/**
 * One CAMPAIGN: the activation of one app@rev, executed to its runSpec.
 *
 * Held in memory for the life of the daemon; the RUNS are in the catalog, and
 * they are the durable record.  A campaign row would add a third place for the
 * same facts to disagree, and every question `pf campaign status` answers is
 * answerable from the runs plus the counters the scheduler kept.
 */
struct pf_ConductorCampaign
{
    std::string campaignId;
    std::string app;
    std::int64_t rev = 0;
    std::string mode;
    std::string overlap;
    std::string warmStartPolicy;
    std::string startedUtc;
    std::string finishedUtc;
    std::string stopReason;

    std::uint32_t runsStarted = 0U;
    std::uint32_t runsSucceeded = 0U;
    std::uint32_t runsFailed = 0U;
    std::uint32_t ticksSkipped = 0U;
    std::uint32_t consecutiveFailures = 0U;

    std::vector<std::string> runIds;
};

/**
 * What a child of the conductor ended as -- in the header because a WAITING
 * REPLY (below) completes its child on a later tick of the serving loop.
 * `stopped`: the conductor's own stop ended the child.
 */
struct pf_ConductorChildOutcome
{
    bool spawned = false;
    bool timedOut = false;
    bool stopped = false;
    int exitCode = -1;
    int signalNumber = 0;
    std::string message;
};

class pf_Conductor
{
public:
    pf_Conductor();
    ~pf_Conductor();

    pf_Conductor(const pf_Conductor&) = delete;
    pf_Conductor& operator=(const pf_Conductor&) = delete;

    /** Acquire the lock, open the catalog, bind the socket.  False with a diagnosis. */
    bool start(const pf_ConductorOptions& options, std::string& error);

    /**
     * Rewrite <socket>.lock with THIS process's pid.  main()
     * calls it after detaching, because start() took the lock in the process
     * that is about to fork away: the lock must name the daemon that holds it,
     * or the stale-pid bookkeeping reasons about a process that has exited.
     */
    bool recordLockOwner(std::string& error);

    /** Serve until conductor.stop or a signal.  Returns a process exit code. */
    int serve();

    /** Release the socket and the lock.  Idempotent, and run from the destructor. */
    void shutdown();

    /**
     * Asks the conductor to stop, from any thread: the serving loops leave at their next pass (a quarter of a second at
     * most) and a campaign in progress is stopped with the reason `conductor_stopping`. Safe to call more than once and
     * beside the loops; the request is never withdrawn.
     */
    void requestStop() noexcept;

    const std::string& socketPath() const noexcept;

    /**
     * Answer one request line, returning every line to write back (events plus
     * the terminal reply).  PUBLIC because it is the whole protocol surface:
     * the unit suite drives framing, unknown verbs, version mismatch and
     * capabilities through here with no socket, no catalog and no
     * constellation in the picture.
     */
    std::string answer(const std::string& requestLine);

    /** Usage text, shared by --help and by a bad invocation. */
    static void printUsage();

    /**
     * The pf.problem_command.v1 document `pf command
     * patch --target T --limit KEY=VALUE ...` writes: T is a service id when it
     * is all digits, a node id when the run's snapshot declares a node of that
     * name, else a template (a resources.models id); the limits as given.
     * pf_App --command resolves it against the snapshot and refuses what it
     * cannot place or what no reader reads.
     */
    static pf_JsonValue patchCommandDocument(
        const std::string& commandId,
        const std::string& problemId,
        const std::string& target,
        const pf_JsonValue& limits,
        const std::vector<std::string>& snapshotNodeIds);

    /** Parse argv.  False on a usage error, with the reason in error. */
    static bool parseOptions(
        int argc,
        char* argv[],
        pf_ConductorOptions& options,
        bool& usageRequested,
        bool& foreground,
        std::string& error);

private:
    struct Outcome
    {
        bool ok = true;
        std::string code;
        std::string message;
        pf_JsonValue detail;
        pf_JsonValue data;
        std::vector<pf_JsonValue> events;
        // The verb spawned its child and parked the connection;
        // the reply is written when the child ends (pollWaitingReplies()).
        bool deferred = false;
    };

    /**
     * A WAITING REPLY. A request whose
     * reply waits on a CHILD (run.submit with its wait, run.command's wait)
     * does not hold the serving loop: the child is spawned and the
     * connection kept here with the child's pid, its deadline and the
     * reply's half-built state. pollWaitingReplies(), run from the loop's
     * quarter-second ticks beside the supervisor's, reaps the child and
     * writes the reply on its end (as the synchronous reply reads) or at its
     * deadline (TERM, KILL five seconds later: the deadline_exceeded shape).
     * One thread, no thread per connection; the idle bound
     * (idleConnectionSeconds) closes a connection silent BEFORE a request,
     * never one waiting here;
     * a client whose connection dropped loses its reply and keeps the run's
     * record; `conductor stop` ends the children by the ladder and writes
     * every reply before the socket closes (endWaitingRepliesAtStop()).
     */
    struct WaitingReply
    {
        int fd = -1;
        pf_JsonValue requestId;
        std::string verb;   // run.submit | run.command
        pid_t pid = 0;
        pf_RawClock::time_point started{};
        int deadlineSeconds = 0;
        bool termSent = false;
        pf_RawClock::time_point termAt{};
        std::vector<pf_JsonValue> events;
        // run.submit's half-built state (finishRunSubmit() completes it)
        pf_ConductorRun run;
        long long waitSeconds = 0;
        // run.command's (finishRunCommand())
        pf_JsonValue::Object commandData;
        bool acknowledging = false;
    };

    enum class AnswerResult
    {
        Served,   // the reply is written
        Parked,   // the connection waits in m_Waiting
        Dropped   // the client went away mid-write
    };

    /** Serves one connection; true when it is PARKED (not to be closed). */
    bool serveConnection(int fd);

    /** One request line on a connection: answered at once, or parked with its child. */
    AnswerResult answerOnConnection(int fd, const std::string& requestLine);

    /** The ticks' reap of the waiting replies' children; the deadline ladder. */
    void pollWaitingReplies();
    void completeWaitingReply(WaitingReply& waiting, const pf_ConductorChildOutcome& child);
    void endWaitingRepliesAtStop();
    /** A run.submit or a campaign.start (whose runs are submissions too) that arrived while a run.submit's child is in
     *  flight: held, its connection open, until that run ends, then started in the order held (startHeldSubmits());
     *  answered with a refusal at a stop. */
    struct HeldSubmit
    {
        int fd = -1;
        pf_JsonValue requestId;
        std::string verb = "run.submit";
        pf_JsonValue args;
    };
    std::vector<HeldSubmit> m_HeldSubmits;
    bool submitInFlight() const;
    void startHeldSubmits();

    /** The reply lines of an outcome: its events, then the terminal line. */
    static std::string encodeOutcome(const pf_JsonValue& requestId, const Outcome& outcome);

    Outcome dispatch(const pf_ControlApi::Request& request);

    Outcome verbPing(const pf_JsonValue& args);
    Outcome verbStop(const pf_JsonValue& args);
    Outcome verbCapabilities(const pf_JsonValue& args);
    /**
     * Assemble the prompt pack for one mode, REGENERATING the capability
     * snapshot from this build before it does, so a pack can never carry a
     * capability statement older than the binary that assembled it.
     */
    Outcome verbPromptPackBuild(const pf_JsonValue& args);
    Outcome verbSpecImport(const pf_JsonValue& args);
    Outcome verbSpecShow(const pf_JsonValue& args);
    Outcome verbSpecSearch(const pf_JsonValue& args);
    Outcome verbSpecValidate(const pf_JsonValue& args);
    Outcome verbSpecDiff(const pf_JsonValue& args);
    Outcome verbSpecExport(const pf_JsonValue& args);
    Outcome verbRunSubmit(const pf_JsonValue& args);
    Outcome verbRunCommand(const pf_JsonValue& args);
    // The same verbs with a WAITING REPLY to park the child in
    // (null: the synchronous form, which the campaign loop and answer() use);
    // the completion halves, run on the child's end either way.
    Outcome verbRunSubmit(const pf_JsonValue& args, WaitingReply* deferTo);
    Outcome verbRunCommand(const pf_JsonValue& args, WaitingReply* deferTo);
    void finishRunSubmit(
        pf_ConductorRun& run, long long waitSeconds, const pf_ConductorChildOutcome& child, Outcome& outcome);
    void finishRunCommand(
        const pf_JsonValue::Object& commandData, bool acknowledging, const pf_ConductorChildOutcome& child,
        Outcome& outcome);
    Outcome verbRunStatus(const pf_JsonValue& args);

    // DEPLOYMENT.
    Outcome verbDeployPlan(const pf_JsonValue& args);
    Outcome verbDeployStart(const pf_JsonValue& args);
    Outcome verbDeployStatus(const pf_JsonValue& args);
    Outcome verbDeployStop(const pf_JsonValue& args);
    Outcome verbDeployRestart(const pf_JsonValue& args);

    // REPEATED EXECUTION AND OBSERVATION.
    Outcome verbCampaignStart(const pf_JsonValue& args);
    Outcome verbCampaignStatus(const pf_JsonValue& args);
    Outcome verbResultsQuery(const pf_JsonValue& args);
    Outcome verbResultsFollow(const pf_JsonValue& args);
    Outcome verbLogsTail(const pf_JsonValue& args);

    /**
     * WHAT A RESULTS VERB IS ASKED ABOUT EXISTS: a run named \p runId is one this conductor holds (finished or in
     * flight) or the catalog recorded; an application \p app is one the catalog stores a revision of, or recorded a run
     * under, or a run this conductor holds is under. An empty name asks nothing. False, with \p outcome made
     * `not_found` naming the one that does not exist, as run.status and spec.show answer one.
     */
    bool resultsSubjectExists(const std::string& app, const std::string& runId, Outcome& outcome);

    /**
     * Ingest one run's results-document set into pf_result_event.
     *
     * The root's "overall" envelope is labelled root_final; EVERY non-root
     * scope is labelled intermediate_local, because a master named by
     * execution.results.returnScopes reports on its own subtree and a reader
     * that took a mid's optimum for the problem's would be reading a part as
     * the whole.
     *
     * Idempotent by construction: seq is the ordinal within the document set,
     * so a re-ingest recomputes the same keys and the unique index absorbs
     * them.  Returns the number of envelopes NEWLY persisted.
     */
    std::int64_t ingestRunResults(pf_ConductorRun& run, std::vector<std::string>& diagnostics);

    /** Write (or rewrite) this run's pf_run row.  Silent when no catalog is open. */
    void persistRun(const pf_ConductorRun& run);

    /** The captured streams this conductor can route, owned or discovered. */
    std::vector<pf_LogSource> logSources() const;

    /**
     * Read a stored revision's canonical document back into a definition.
     * External resources are deliberately NOT resolved: a plan is decided by
     * topology and placement, and opening model files to decide where to put a
     * process would make `deploy plan` depend on a filesystem it is only
     * describing.
     */
    bool loadDefinition(
        const std::string& reference,
        std::string& app,
        std::int64_t& rev,
        pf_ProblemDefinition& definition,
        Outcome& failure);

    /** The plan context this conductor's own configuration implies. */
    pf_DeployPlanner::Context planContext(const std::string& app, std::int64_t rev) const;

    /**
     * READ THE PROFILE `--profile` NAMED into the context --
     * the built-in `local` for "local" or none; else the file the name points
     * at ($HOME/.plasticfog/profiles/<name>.json, or the value itself when it
     * carries a slash), its first error by name into context.profileError.
     * Also the conductor's run root and the pf_Launch beside its own binary,
     * which a `launch` host uses. The resolver then places, or refuses.
     */
    void applyProfile(const std::string& profile, pf_DeployPlanner::Context& context) const;

    /**
     * The DDS arguments of the conductor's own pf_App children
     * (run.submit, run.command): `-DCPSInfoRepo localhost:<port>` as always
     * under `local`; under a deployment from a file profile the InfoRepo's
     * address and THE FORM for the conductor's host, the transport file
     * written into the run's directory. A generation or write failure sets
     * \p failure and returns no arguments: the caller starts no child.
     */
    std::vector<std::string> ddsArgumentsFor(const std::string& runDirectory, std::string& failure) const;

    /**
     * Rewrite an EXPORTED document's placements into the form the live
     * deployment resolved them to, and return how many bindings moved.
     *
     * Only the copy inside the run directory is touched; the stored revision is
     * immutable and the fixture on disk is never opened for writing.  Zero when
     * there is no deployment, which is what keeps every path without one byte-identical.
     */
    std::size_t rewritePlacementsForDeployment(const std::string& documentPath, const std::string& app,
                                               std::int64_t rev, std::string& writeError);

    /**
     * Resolve a reference to exactly one revision through pf_Catalog::search,
     * which always returns a RANKED LIST.  A unique top candidate whose match
     * kind is an identity match (exact_revision / exact_app) is used; anything
     * else fails with "ambiguous" and the candidate list attached, so nothing
     * is ever selected silently.
     */
    bool resolveReference(
        const std::string& reference,
        std::string& app,
        std::int64_t& rev,
        Outcome& failure) const;

    bool ensureCatalog(Outcome& failure);
    bool ensureRuntime(Outcome& failure);

    /** Read /problem/id and /topology/rootNodeId out of a document on disk. */
    static bool readProblemIdentity(
        const std::string& documentPath,
        std::string& problemId,
        std::string& rootNodeId);

    /**
     * /execution/results/waitSeconds out of a
     * document on disk, or the codec's default when the document states none.
     */
    static long long readResultsWindow(const std::string& documentPath);

    pf_ConductorOptions m_Options;
    pf_Catalog m_Catalog;
    bool m_CatalogOpen = false;
    std::string m_CatalogError;

    pf_ControlApi::Lock m_Lock;
    pf_ControlApi::Listener m_Listener;

    // Set once, never cleared: by the stop verb on the serving thread, or by requestStop() from any thread. It carries
    // no data of its own -- a reader acts on the flag alone -- so it needs no ordering with any other memory: relaxed.
    std::atomic<bool> m_Stop{false};
    long long m_RunSequence = 0;
    long long m_DeploySequence = 0;
    // This life's token, in every deploy id it forms (pf_DeployPlanner::lifeToken).
    std::string m_LifeToken = pf_DeployPlanner::lifeToken();
    // The definition the standing deployment deployed: its catalog
    // application and revision, and its problem id.
    std::string m_DeployedApp;
    std::int64_t m_DeployedRev = 0;
    std::string m_DeployedProblemId;
    std::uint64_t pf_DeployedDefinitionRevision = 0U;
    std::string pf_DeployedDefinitionHash;

    std::vector<pf_ConductorRun> m_Runs;

    // The connections awaiting a child's end.
    std::vector<WaitingReply> m_Waiting;
    // What a campaign's waits run between their slices (the supervisor's
    // tick); empty outside a campaign.
    std::function<void()> m_CampaignTick;

    // Campaigns are in memory; their runs are in the catalog.
    long long m_CampaignSequence = 0;
    std::vector<pf_ConductorCampaign> m_Campaigns;

    // ONE deployment at a time, stated rather than assumed: a second
    // deploy.start is refused with the first deployment's id in the message,
    // because two deployments sharing one staged pool would share service ids.
    pf_Conductor_Supervisor m_Supervisor;
    pf_DeployPlan m_ActivePlan;
    bool m_HasActivePlan = false;
    pf_JsonValue m_StaleSweep;
};
