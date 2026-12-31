//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// THE SUPERVISOR SUITE -- and, first, THE PROBE.
//
// This file opens with the measurement that decides the readiness design.
// Everything after it is the supervisor's own unit surface.
//
// ---------------------------------------------------------------------------
// THE PROBE, AS POSED
// ---------------------------------------------------------------------------
//
//   Can pf_Conductor own a bare OBSERVATION-ONLY participant -- create a
//   participant plus a service-status reader, never entering pf_Submit_Flow in
//   process -- that initializes, observes, and shuts down cleanly across
//   REPEATED deploy cycles in one daemon lifetime?
//
// The probe is self-contained: it forks its own DCPSInfoRepo on a scratch port
// in a scratch directory, runs N create/observe/delete cycles in ONE process
// WITHOUT ever calling TheServiceParticipant->shutdown() between them, and
// reaps the repo. Nothing is launched by hand and no lane's domain or port is
// touched. Q2 spawns the source root's reg/pf_RegService and
// sub1/pf_SubService, or, when PF_BUILD_DIR is set in its environment, the two
// binaries of that build tree staged beside the source root's ini files.
//
// It answers TWO questions, and they are separate on purpose:
//
//   Q1  MECHANISM.  Does repeated create_participant / delete_participant work
//       in one process lifetime with no service-level shutdown between?
//
//   Q2  OBSERVABILITY.  Does an observation-only PF_SERVICE_STATUS reader
//       actually see what a readiness decision would need to see?
//
// Q1 alone is not enough to choose the design, and this is the fact the
// design turns on: pf_ServiceStatus_Writer.h states in its own header that a
// status record "is emitted on failure paths", RELIABLE + VOLATILE, with no
// wait for a matched subscriber. The three service mains
// (the ACE_TMAIN() of App_Rmp_Service.cpp, App_Subprob_Service.cpp and
// App_OverallProblem_Service.cpp) each construct one writer and hand it
// straight to the solver manager or the listener -- there is no startup record
// and no heartbeat anywhere on the channel. So PF_SERVICE_STATUS is SILENT on
// a healthy startup, which is precisely the case a readiness gate has to
// decide. A reader on it could only ever time out.
//
// Readiness in this system is established somewhere else, and the harness has
// always known where: a service is ready when its own startup banner appears
// (tests/e2e/lib.sh pf_lib_wait_for) and when the Register service has
// ACKNOWLEDGED its registration -- one PF_REGISTRY_ACK line per inserted row,
// pf_RegistrationAck.h (pf_lib_wait_for_count). The whole-constellation
// form of the same fact is the registry query, which is what
// pf_App --wait-services re-issues every five seconds
// (pf_Submit_Flow.cpp, run()).
//
// Both questions are MEASURED here rather than argued, and the outcome is
// recorded in docs/design/deployment_supervisor.md.

#include "tests/unit/pf_TestKill.h"
#include "tests/unit/pf_TestSleep.h"
#include "pf_Clock.h"
#include "pf_Chaos.h"
#include "pf_Conductor_DeployPlan.h"
#include "pf_Conductor_Supervisor.h"
#include "pf_Conductor_Child.h"   // pf_Child::Record in sweepEndsADeadConductorsChannel

#include "pf_Json.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <csignal>
#include <sys/resource.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <thread>
#include <vector>

#include <fcntl.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#ifdef PF_SUPERVISOR_DDS_PROBE
#include "pf_Participant.h"
#include "pf_Publisher.h"
#include "pf_ServiceStatus_Writer.h"
#include "pf_Subscriber.h"

#include "MessengerTypeSupportC.h"
#include "MessengerTypeSupportImpl.h"
#endif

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
    }
    else
    {
        ++g_Failures;
        std::cout << "FAIL  " << what << "\n";
    }
}

void checkEqual(const std::string& actual, const std::string& expected, const std::string& what)
{
    ++g_Checks;
    if (actual == expected)
    {
        std::cout << "ok    " << what << "\n";
    }
    else
    {
        ++g_Failures;
        std::cout << "FAIL  " << what << "\n";
        std::cout << "        expected: " << expected << "\n";
        std::cout << "        actual  : " << actual << "\n";
    }
}

/**
 * THE SCRATCH DIRECTORY IS A GUARD. scratchRoot() makes
 * /tmp/pf-supervisor-<pid>-<leaf>; unremoved, every run of this binary would
 * leave its directories behind (138 had gathered on one host, measured). The
 * directory lives as long as the guard a
 * case holds, and the guard's destructor removes it, errors swallowed: the
 * count of such directories is EQUAL before and after
 * `ctest --test-dir build-tests -R '^pf_Conductor_Supervisor$'`.
 */
struct ScratchDir
{
    std::string path;

    explicit ScratchDir(const std::string& leaf)
    {
        const char* base = std::getenv("TMPDIR");
        std::filesystem::path root = (base == nullptr || *base == '\0') ? "/tmp" : base;
        root /= ("pf-supervisor-" + std::to_string(::getpid()) + "-" + leaf);
        std::error_code ec;
        std::filesystem::remove_all(root, ec);
        std::filesystem::create_directories(root, ec);
        path = root.string();
    }

    ~ScratchDir()
    {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }

    ScratchDir(const ScratchDir&) = delete;
    ScratchDir& operator=(const ScratchDir&) = delete;
};

/** The guard a case holds (its path is what the case reads); copy-elided. */
ScratchDir scratchRoot(const std::string& leaf)
{
    return ScratchDir(leaf);
}

//===========================================================================
// THE PROBE
//===========================================================================

#ifdef PF_SUPERVISOR_DDS_PROBE

/** Scratch InfoRepo, forked by this process and therefore ours to signal. */
class ScratchInfoRepo
{
public:
    bool start(const std::string& directory, int port)
    {
        m_Directory = directory;
        m_Port = port;
        std::error_code ec;
        std::filesystem::create_directories(directory, ec);
        const std::string ior = (std::filesystem::path(directory) / "repo.ior").string();
        std::filesystem::remove(ior, ec);

        m_Pid = ::fork();
        if (m_Pid < 0) return false;
        if (m_Pid == 0)
        {
            if (::chdir(directory.c_str()) != 0) ::_exit(127);
            const int log = ::open(
                (directory + "/inforepo.log").c_str(),
                O_WRONLY | O_CREAT | O_APPEND,
                S_IRUSR | S_IWUSR);
            if (log >= 0)
            {
                ::dup2(log, STDOUT_FILENO);
                ::dup2(log, STDERR_FILENO);
                if (log > STDERR_FILENO) ::close(log);
            }
            const std::string endpoint = "iiop://localhost:" + std::to_string(port);
            ::execlp(
                "DCPSInfoRepo",
                "DCPSInfoRepo",
                "-ORBListenEndpoints",
                endpoint.c_str(),
                "-o",
                "repo.ior",
                static_cast<char*>(nullptr));
            ::_exit(127);
        }

        for (int attempt = 0; attempt < 300; ++attempt)
        {
            std::error_code sizeError;
            if (std::filesystem::exists(ior, sizeError) &&
                std::filesystem::file_size(ior, sizeError) > 0U)
            {
                return true;
            }
            int status = 0;
            if (::waitpid(m_Pid, &status, WNOHANG) == m_Pid)
            {
                m_Pid = -1;
                return false;
            }
            pf_TestSleepFor(std::chrono::milliseconds(100));
        }
        return false;
    }

    /** Ours, and only ours: this pid came back from our own fork. */
    void stop()
    {
        if (m_Pid <= 0) return;
        pf_TestKillChild(m_Pid, SIGTERM);
        for (int waited = 0; waited < 50; ++waited)
        {
            int status = 0;
            if (::waitpid(m_Pid, &status, WNOHANG) == m_Pid)
            {
                m_Pid = -1;
                return;
            }
            pf_TestSleepFor(std::chrono::milliseconds(100));
        }
        pf_TestKillChild(m_Pid, SIGKILL);
        int status = 0;
        ::waitpid(m_Pid, &status, 0);
        m_Pid = -1;
    }

    ~ScratchInfoRepo() { stop(); }

private:
    std::string m_Directory;
    int m_Port = 0;
    pid_t m_Pid = -1;
};

struct CycleOutcome
{
    bool participantCreated = false;
    bool readerCreated = false;
    bool writerCreated = false;
    bool sampleObserved = false;
    bool deletedCleanly = false;
};

/**
 * One create / observe / delete cycle.  The writer lives on the SAME
 * participant as the DataReader on purpose: what is under test is whether this
 * process can hold a DDS participant and read the status channel through it,
 * not whether two processes can talk -- the eight enumerated lanes already
 * prove that every time they run.
 */
CycleOutcome runCycle(int domainId, int port, int index)
{
    CycleOutcome outcome;

    const std::string repoArgument = "localhost:" + std::to_string(port);
    std::string program = "pf_supervisor_probe";
    std::string flag = "-DCPSInfoRepo";
    std::vector<char*> argv;
    argv.push_back(program.data());
    argv.push_back(flag.data());
    argv.push_back(const_cast<char*>(repoArgument.c_str()));
    int argc = static_cast<int>(argv.size());

    pf_Domain domain(domainId);
    pf_Participant participant;
    if (participant.setParticipant(&domain, argc, argv.data()) != 0) return outcome;
    if (!participant.getDdsParticipant_var()) return outcome;
    outcome.participantCreated = true;

    pfMessenger::PF_SERVICE_STATUSTypeSupport_var typeSupport;
    DDS::Topic_var topic;
    if (!pf_ServiceStatus_CreateTopic(&participant, typeSupport, topic))
    {
        participant.deleteParticipant();
        return outcome;
    }

    pf_Subscriber subscriber;
    if (subscriber.setSubscriber(&participant) != 0)
    {
        participant.deleteParticipant();
        return outcome;
    }

    DDS::DataReaderQos readerQos;
    subscriber.getSubscriber()->get_default_datareader_qos(readerQos);
    readerQos.reliability.kind = DDS::RELIABLE_RELIABILITY_QOS;
    readerQos.durability.kind = DDS::VOLATILE_DURABILITY_QOS;

    // THE CHAOS KNOB delay_match_ms. Unset, the DataReader is
    // created here, before the writer. Set, the
    // writer comes first and the DataReader is created n ms later on a thread of
    // its own, so a first write that does not wait for its match precedes the
    // reader and is lost, and a write that waits (bounded, longer than n) is
    // delivered. readerReady publishes the two handles to this thread.
    const pf_Chaos& chaos = pf_Chaos::instance();
    DDS::DataReader_var reader;
    pfMessenger::PF_SERVICE_STATUSDataReader_var statusReader;
    std::atomic<bool> readerReady{false};
    const auto createReader = [&]() {
        reader = subscriber.getSubscriber()->create_datareader(
            topic, readerQos, 0, OpenDDS::DCPS::DEFAULT_STATUS_MASK);
        if (reader) statusReader = pfMessenger::PF_SERVICE_STATUSDataReader::_narrow(reader);
        readerReady.store(true, std::memory_order_release);
    };

    if (!chaos.delay_match_ms)
    {
        createReader();
        if (!reader || !statusReader)
        {
            participant.deleteParticipant();
            return outcome;
        }
        outcome.readerCreated = true;
    }

    pf_Publisher publisher;
    if (publisher.setPublisher(&participant) != 0)
    {
        participant.deleteParticipant();
        return outcome;
    }
    pf_ServiceStatus_Writer writer;
    if (writer.setWriter(&participant, &publisher) != 0)
    {
        participant.deleteParticipant();
        return outcome;
    }
    outcome.writerCreated = true;

    std::thread lateReader;
    if (chaos.delay_match_ms)
    {
        pf_Chaos::applied("delay_match_ms", chaos.delay_match_ms);
        lateReader = std::thread([&]() {
            pf_TestSleepFor(std::chrono::milliseconds(chaos.delay_match_ms));
            createReader();
        });
    }

    // Wait for the match before writing: a VOLATILE writer with no matched
    // reader drops the sample, which is documented behaviour and would make
    // this cycle report "not observed" for a reason that is not the one under
    // test.
    //
    // BOTH SIDES, BOUNDED, AND SAID. Matching is
    // asynchronous even inside one participant, and the two halves of one
    // association are announced separately: a wait for the READER's
    // subscription_matched alone would let a write go out
    // before the WRITER had the DataReader in its association set. So it waits,
    // up to 10 s, for the DataReader's subscription_matched AND the writer's
    // publication_matched, and prints what it had (writers/readers) before the
    // first write. TRANSIENT_LOCAL on the status topic would also cure this
    // and is rejected: a late-joining reader would replay old pause acks and
    // failure records into a master's hook.
    DDS::DataWriter_var statusDataWriter =
        publisher.getPublisher()->lookup_datawriter(PF_SERVICE_STATUS_TOPIC_NAME);
    CORBA::Long writersMatched = 0;
    CORBA::Long readersMatched = 0;
    for (int attempt = 0; attempt < 200; ++attempt)
    {
        DDS::SubscriptionMatchedStatus subscription;
        if (readerReady.load(std::memory_order_acquire) && reader &&
            reader->get_subscription_matched_status(subscription) == DDS::RETCODE_OK)
        {
            writersMatched = subscription.current_count;
        }
        DDS::PublicationMatchedStatus publication;
        if (statusDataWriter &&
            statusDataWriter->get_publication_matched_status(publication) == DDS::RETCODE_OK)
        {
            readersMatched = publication.current_count;
        }
        if (writersMatched > 0 && readersMatched > 0) break;
        pf_TestSleepFor(std::chrono::milliseconds(50));
    }
    std::cout << "      cycle " << index << ": matched=" << writersMatched << "/" << readersMatched
              << " before first write\n";

    const std::string detail = "probe cycle " + std::to_string(index);
    writer.publish(0U, 9000U + static_cast<std::uint64_t>(index), "probe-correlation",
                   "state", "probe.cycle", "overall", static_cast<std::uint32_t>(index), detail);

    if (lateReader.joinable()) lateReader.join();
    if (chaos.delay_match_ms)
    {
        if (!reader || !statusReader)
        {
            participant.deleteParticipant();
            return outcome;
        }
        outcome.readerCreated = true;
    }

    for (int attempt = 0; attempt < 200 && !outcome.sampleObserved; ++attempt)
    {
        pfMessenger::PF_SERVICE_STATUSSeq samples;
        DDS::SampleInfoSeq infos;
        const DDS::ReturnCode_t taken = statusReader->take(
            samples, infos, DDS::LENGTH_UNLIMITED,
            DDS::ANY_SAMPLE_STATE, DDS::ANY_VIEW_STATE, DDS::ANY_INSTANCE_STATE);
        if (taken == DDS::RETCODE_OK)
        {
            for (CORBA::ULong i = 0; i < samples.length(); ++i)
            {
                if (!infos[i].valid_data) continue;
                if (detail == static_cast<const char*>(samples[i].detail))
                {
                    outcome.sampleObserved = true;
                }
            }
            statusReader->return_loan(samples, infos);
        }
        if (!outcome.sampleObserved)
        {
            pf_TestSleepFor(std::chrono::milliseconds(50));
        }
    }

    // DELETE THE PARTICIPANT AND NOTHING ELSE.  TheServiceParticipant->
    // shutdown() is never called here: that is the process-global, one-way call
    // whose presence in pf_Submit_Flow::run() makes that run one-shot per process, and a probe
    // that used it could run exactly one cycle and would be measuring the wrong
    // thing.
    participant.deleteParticipant();
    outcome.deletedCleanly = true;
    return outcome;
}

void theProbe()
{
    std::cout << "\n-- THE PROBE: an observation-only participant across repeated cycles --\n";

    const int port = []() {
        const char* raw = std::getenv("PF_SUPERVISOR_PROBE_PORT");
        return (raw == nullptr || *raw == '\0') ? 12351 : std::atoi(raw);
    }();
    const int domainId = []() {
        const char* raw = std::getenv("PF_SUPERVISOR_PROBE_DOMAIN");
        return (raw == nullptr || *raw == '\0') ? 251 : std::atoi(raw);
    }();

    const ScratchDir scratch = scratchRoot("probe");
    const std::string& directory = scratch.path;
    ScratchInfoRepo repo;
    if (!repo.start(directory, port))
    {
        // A missing DCPSInfoRepo is an environment fact, not a probe result, and
        // reporting it as a failure would be reporting a measurement that is
        // never taken.
        std::cout << "SKIP  the probe: no DCPSInfoRepo answered on localhost:" << port << "\n";
        return;
    }
    std::cout << "      scratch InfoRepo on localhost:" << port << ", domain " << domainId << "\n";

    constexpr int kCycles = 3;
    std::vector<CycleOutcome> outcomes;
    for (int cycle = 1; cycle <= kCycles; ++cycle)
    {
        outcomes.push_back(runCycle(domainId, port, cycle));
        std::cout << "      cycle " << cycle
                  << ": participant=" << (outcomes.back().participantCreated ? "yes" : "NO")
                  << " reader=" << (outcomes.back().readerCreated ? "yes" : "NO")
                  << " writer=" << (outcomes.back().writerCreated ? "yes" : "NO")
                  << " observed=" << (outcomes.back().sampleObserved ? "yes" : "NO")
                  << " deleted=" << (outcomes.back().deletedCleanly ? "yes" : "NO") << "\n";
    }
    repo.stop();

    const auto all = [&](bool CycleOutcome::*field) {
        return std::all_of(outcomes.begin(), outcomes.end(),
                           [&](const CycleOutcome& o) { return o.*field; });
    };

    check(all(&CycleOutcome::participantCreated),
          "probe Q1: a participant was created in EVERY cycle of one process lifetime");
    check(all(&CycleOutcome::readerCreated),
          "probe Q1: a PF_SERVICE_STATUS reader was created in every cycle");
    check(all(&CycleOutcome::sampleObserved),
          "probe Q1: the in-process reader OBSERVED the sample in every cycle");
    check(all(&CycleOutcome::deletedCleanly),
          "probe Q1: the participant was deleted in every cycle, with no service shutdown");
}

//---------------------------------------------------------------------------
// PROBE Q2 -- IS THE CHANNEL A "YES" WOULD USE ACTUALLY USABLE?
//
// Q1 says the conductor CAN hold an observation-only participant.  Q2 asks the
// question that decides the design: with a real constellation coming up, does
// an in-process PF_SERVICE_STATUS reader SEE the thing a readiness gate needs
// to see?
//
// The measurement runs a real Register service and a real subproblem service
// through the supervisor, with an in-process status reader listening for the
// whole of their startup, and reports what each source observed:
//
//    * did the supervisor's own gates -- banner, then cmd_REGISTER -- reach
//      ready?
//    * did the PF_SERVICE_STATUS reader see ANYTHING at all?
//
// If the first is yes and the second is zero, then the channel is silent on
// exactly the path a readiness gate has to decide, and a reader on it could
// only ever time out.  That is a stronger fact than Q1 and it is what the
// design follows.
//---------------------------------------------------------------------------

struct Q2Outcome
{
    bool servicesReachedReady = false;
    int statusSamplesObserved = -1;
    std::string failure;
};

Q2Outcome probeQ2(const std::string& sourceRoot, const std::string& buildDir, int domainId, int port)
{
    Q2Outcome outcome;

    const ScratchDir scratch = scratchRoot("q2");
    const std::string& root = scratch.path;

    // With PF_BUILD_DIR the plan stages from this probe's own
    // copy of the two role directories, each carrying the PF_BUILD_DIR binary
    // beside the source root's ini files and fixtures.
    std::string stagingRoot = sourceRoot;
    if (!buildDir.empty())
    {
        stagingRoot = root + "/stage";
        for (const char* role : {"reg", "sub1"})
        {
            const std::string binary = (std::string(role) == "reg") ? "pf_RegService" : "pf_SubService";
            const std::filesystem::path from = std::filesystem::path(sourceRoot) / role;
            const std::filesystem::path into = std::filesystem::path(stagingRoot) / role;
            std::error_code ec;
            std::filesystem::create_directories(into, ec);
            for (const auto& entry : std::filesystem::directory_iterator(from, ec))
            {
                if (entry.path().filename() == binary) continue;
                std::filesystem::copy(entry.path(), into / entry.path().filename(),
                                      std::filesystem::copy_options::recursive |
                                          std::filesystem::copy_options::overwrite_existing,
                                      ec);
                if (ec) break;
            }
            if (!ec)
            {
                std::filesystem::copy_file(std::filesystem::path(buildDir) / binary, into / binary,
                                           std::filesystem::copy_options::overwrite_existing, ec);
            }
            if (ec || !std::filesystem::exists(into / binary, ec))
            {
                outcome.failure = "could not stage " + binary + " from PF_BUILD_DIR=" + buildDir +
                                  " into " + into.string() + (ec ? ": " + ec.message() : std::string());
                return outcome;
            }
        }
        std::cout << "      PF_BUILD_DIR=" << buildDir
                  << ": pf_RegService and pf_SubService staged from it under " << stagingRoot << "\n";
    }

    ScratchInfoRepo repo;
    if (!repo.start(root + "/repo", port))
    {
        outcome.failure = "no DCPSInfoRepo";
        return outcome;
    }

    // The observer joins FIRST, so nothing a service says during startup can
    // be missed for having arrived before the DataReader existed.
    const std::string repoArgument = "localhost:" + std::to_string(port);
    std::string program = "pf_supervisor_probe_q2";
    std::string flag = "-DCPSInfoRepo";
    std::vector<char*> argv;
    argv.push_back(program.data());
    argv.push_back(flag.data());
    argv.push_back(const_cast<char*>(repoArgument.c_str()));
    int argc = static_cast<int>(argv.size());

    pf_Domain domain(domainId);
    pf_Participant participant;
    if (participant.setParticipant(&domain, argc, argv.data()) != 0)
    {
        outcome.failure = "the observer could not create a participant";
        return outcome;
    }

    pfMessenger::PF_SERVICE_STATUSTypeSupport_var typeSupport;
    DDS::Topic_var topic;
    pf_Subscriber subscriber;
    DDS::DataReader_var reader;
    pfMessenger::PF_SERVICE_STATUSDataReader_var statusReader;
    if (pf_ServiceStatus_CreateTopic(&participant, typeSupport, topic) &&
        subscriber.setSubscriber(&participant) == 0)
    {
        DDS::DataReaderQos readerQos;
        subscriber.getSubscriber()->get_default_datareader_qos(readerQos);
        readerQos.reliability.kind = DDS::RELIABLE_RELIABILITY_QOS;
        readerQos.durability.kind = DDS::VOLATILE_DURABILITY_QOS;
        reader = subscriber.getSubscriber()->create_datareader(
            topic, readerQos, 0, OpenDDS::DCPS::DEFAULT_STATUS_MASK);
        if (reader) statusReader = pfMessenger::PF_SERVICE_STATUSDataReader::_narrow(reader);
    }
    if (!statusReader)
    {
        participant.deleteParticipant();
        outcome.failure = "the observer could not create a PF_SERVICE_STATUS reader";
        return outcome;
    }

    // A REAL constellation fragment: the Register service, and one subproblem
    // service that must register with it.  Two processes is enough -- the
    // question is whether a HEALTHY startup says anything on the channel, and
    // a healthy startup of two services answers that as well as eight.
    pf_DeployPlan plan;
    plan.domain = domainId;
    plan.inforepoPort = port;
    plan.infoRepoSpawn = false;          // the probe's own repo is already up
    plan.stagingRoot = stagingRoot;

    pf_DeployAction registerAction;
    registerAction.action = pf_DeployActionKind::Spawn;
    registerAction.serviceRole = "register";
    registerAction.instance = "reg";
    registerAction.binary = "pf_RegService";
    registerAction.stagedDir = stagingRoot + "/reg";
    registerAction.args = {"-DCPSInfoRepo", repoArgument};
    registerAction.domain = domainId;
    registerAction.inforepoPort = port;
    registerAction.readinessKind = pf_DeployReadinessKind::ProcessBanner;
    registerAction.readinessDeadlineSeconds = 30;
    registerAction.bannerDeadlineSeconds = 30;
    plan.actions.push_back(registerAction);

    pf_DeployAction subAction = registerAction;
    subAction.serviceRole = "priceSubproblem";
    subAction.binding = "probe_child/priceSubproblem";
    subAction.instance = "sub1";
    subAction.binary = "pf_SubService";
    subAction.stagedDir = stagingRoot + "/sub1";
    subAction.readinessKind = pf_DeployReadinessKind::RegistryRegistration;
    subAction.readinessDeadlineSeconds = 60;
    plan.actions.push_back(subAction);

    pf_SupervisorOptions options;
    options.runRoot = root + "/runs";
    pf_Conductor_Supervisor supervisor;
    supervisor.configure(options);

    std::string error;
    outcome.servicesReachedReady = supervisor.start(plan, "q2", error);
    if (!outcome.servicesReachedReady) outcome.failure = error;

    // Give the channel a generous window AFTER readiness.  A gate that decided
    // in less time than this would be a gate that measured less than this.
    int observed = 0;
    for (int attempt = 0; attempt < 60; ++attempt)
    {
        pfMessenger::PF_SERVICE_STATUSSeq samples;
        DDS::SampleInfoSeq infos;
        if (statusReader->take(samples, infos, DDS::LENGTH_UNLIMITED, DDS::ANY_SAMPLE_STATE,
                               DDS::ANY_VIEW_STATE, DDS::ANY_INSTANCE_STATE) == DDS::RETCODE_OK)
        {
            for (CORBA::ULong i = 0; i < samples.length(); ++i)
            {
                if (infos[i].valid_data) ++observed;
            }
            statusReader->return_loan(samples, infos);
        }
        pf_TestSleepFor(std::chrono::milliseconds(50));
    }
    outcome.statusSamplesObserved = observed;

    pf_JsonValue drainReport;
    supervisor.drain(drainReport);
    participant.deleteParticipant();
    repo.stop();
    return outcome;
}

void theProbeQ2()
{
    std::cout << "\n-- THE PROBE Q2: is PF_SERVICE_STATUS usable as a readiness gate? --\n";

    // PF_BUILD_DIR, when set, names the build tree whose
    // pf_RegService and pf_SubService this probe spawns; the role directories'
    // ini files and fixtures still come from the source root. The supervisor
    // copies a staged directory whole and execs <copy>/<binary> from it
    // (pf_Conductor_Child::stageDirectory), so a binary's directory is its ini
    // directory: probeQ2() therefore stages its own copy of reg/ and sub1/
    // (everything but the binary) with the PF_BUILD_DIR binary copied in and
    // points the plan at that copy. Unset, the source root. A
    // PF_BUILD_DIR without the two binaries fails the probe by name.
    const std::string sourceRoot = PF_SUPERVISOR_SOURCE_DIR;
    const char* buildDirRaw = std::getenv("PF_BUILD_DIR");
    const std::string buildDir = (buildDirRaw == nullptr) ? "" : buildDirRaw;
    std::error_code ec;
    if (!buildDir.empty())
    {
        for (const char* binary : {"pf_RegService", "pf_SubService"})
        {
            if (!std::filesystem::exists(buildDir + "/" + binary, ec))
            {
                check(false, "probe Q2: PF_BUILD_DIR=" + buildDir + " holds no " + binary +
                                 "; build it there or unset PF_BUILD_DIR");
                return;
            }
        }
    }
    else if (!std::filesystem::exists(sourceRoot + "/reg/pf_RegService", ec) ||
             !std::filesystem::exists(sourceRoot + "/sub1/pf_SubService", ec))
    {
        std::cout << "SKIP  probe Q2: the service directories carry no binaries "
                     "(run ./refresh.sh)\n";
        return;
    }

    const int port = []() {
        const char* raw = std::getenv("PF_SUPERVISOR_PROBE_PORT");
        return ((raw == nullptr || *raw == '\0') ? 12351 : std::atoi(raw)) + 1;
    }();
    const int domainId = []() {
        const char* raw = std::getenv("PF_SUPERVISOR_PROBE_DOMAIN");
        return ((raw == nullptr || *raw == '\0') ? 251 : std::atoi(raw)) + 1;
    }();

    const Q2Outcome outcome = probeQ2(sourceRoot, buildDir, domainId, port);
    if (outcome.statusSamplesObserved < 0)
    {
        // the probe did not observe: its observer or its staging failed. That is a failed probe, never a skip --
        // a skip would pass the very check it did not make
        check(false, "probe Q2: the observation did not run: " + outcome.failure);
        return;
    }

    std::cout << "      supervisor gates reached ready: "
              << (outcome.servicesReachedReady ? "yes" : "NO")
              << (outcome.failure.empty() ? "" : " -- " + outcome.failure) << "\n"
              << "      PF_SERVICE_STATUS samples observed during a healthy startup: "
              << outcome.statusSamplesObserved << "\n";

    check(outcome.servicesReachedReady,
          "probe Q2: banner + cmd_REGISTER DID decide readiness for both services");
    check(outcome.statusSamplesObserved == 0,
          "probe Q2: PF_SERVICE_STATUS said NOTHING across a healthy startup, so a reader on "
          "it could only ever time out");
}

#else

void theProbe()
{
    std::cout << "\n-- THE PROBE: not compiled into this build (PF_SUPERVISOR_DDS_PROBE off) --\n";
}

void theProbeQ2()
{
}

#endif // PF_SUPERVISOR_DDS_PROBE

//===========================================================================
// THE SUPERVISOR'S OWN UNIT SURFACE.  No DDS, no constellation.
//===========================================================================

//--------------------------------------------------------------------------
// Definition builders, in the shape pf_RefusalInventory_Workbench_Tests uses:
// assembled as structs so a case can differ from a valid one in exactly one
// fact, and so nothing here touches the model-file resolution path.
//--------------------------------------------------------------------------

pf_ProblemModelSpec makeModel(const std::string& id, const std::string& text)
{
    pf_ProblemModelSpec model;
    model.id = id;
    model.language = "zimpl";
    model.source.kind = pf_SourceKind::Inline;
    model.source.inlineText = text;
    model.source.resolvedContent = text;
    return model;
}

pf_ProblemDefinition makeFlatPrice(pf_PlacementSpec leafPlacement)
{
    pf_ProblemDefinition problem;
    problem.problemId = "supervisor_plan";
    problem.version = "1.0.0";
    problem.rootNodeId = "fleet";
    problem.models.emplace("rmp_master", makeModel("rmp_master", "# rmp\n"));
    problem.models.emplace("subproblem_model", makeModel("subproblem_model", "# sub\n"));

    pf_ProblemServiceBindingSpec master;
    master.role = pf_ServiceRole::PriceMaster;
    master.modelRef = "rmp_master";
    master.placement.mode = pf_PlacementSpec::Mode::Spawn;
    master.placement.spawn.count = 1U;

    pf_ProblemNodeSpec fleet;
    fleet.id = "fleet";
    fleet.role = pf_ProblemNodeRole::Master;
    fleet.level = 0U;
    fleet.services.emplace(pf_ServiceRole::PriceMaster, master);
    problem.nodes.emplace(fleet.id, fleet);

    pf_ProblemServiceBindingSpec leaf;
    leaf.role = pf_ServiceRole::PriceSubproblem;
    leaf.modelRef = "subproblem_model";
    leaf.placement = leafPlacement;

    pf_ProblemNodeSpec vehicle;
    vehicle.id = "vehicle_1";
    vehicle.role = pf_ProblemNodeRole::Subproblem;
    vehicle.level = 1U;
    vehicle.services.emplace(pf_ServiceRole::PriceSubproblem, leaf);
    problem.nodes.emplace(vehicle.id, vehicle);

    pf_ProblemBoundarySpec boundary;
    boundary.id = "fleet_to_vehicle_1";
    boundary.parentNodeId = "fleet";
    boundary.childNodeId = "vehicle_1";
    boundary.paradigm = pf_DecompositionParadigm::PriceDirected;
    boundary.binding = pf_DecompositionBinding::DantzigWolfe;
    problem.boundaries.emplace(boundary.id, boundary);
    return problem;
}

pf_DeployPlanner::Context makeContext()
{
    pf_DeployPlanner::Context context;
    context.app = "supervisor.plan";
    context.rev = 1;
    context.applicationDirectory = "/staging/app";
    context.domain = 250;
    context.inforepoPort = 12350;
    return context;
}

//--------------------------------------------------------------------------
// Plan determinism, and the shape.
//--------------------------------------------------------------------------

void planIsDeterministic()
{
    std::cout << "\n-- plan: resolution is deterministic and has no side effects --\n";

    pf_PlacementSpec spawn;
    spawn.mode = pf_PlacementSpec::Mode::Spawn;
    spawn.spawn.count = 3U;

    const pf_ProblemDefinition problem = makeFlatPrice(spawn);
    const pf_DeployPlanner::Context context = makeContext();

    const pf_DeployPlan first = pf_DeployPlanner::resolve(problem, context);
    const pf_DeployPlan second = pf_DeployPlanner::resolve(problem, context);

    check(first.ok(), "plan: a spawn definition resolves");
    checkEqual(
        pf_DeployPlanner::toJson(second).dump(2),
        pf_DeployPlanner::toJson(first).dump(2),
        "plan: two resolutions of one definition are BYTE-identical");

    // reg, ovr, rmp, sub1, sub2, sub3 -- the harness's own launch order.
    check(first.actions.size() == 6U, "plan: six actions (reg, ovr, one master, three leaves)");
    if (first.actions.size() == 6U)
    {
        checkEqual(first.actions[0].instance, "reg", "plan: the Register service goes first");
        checkEqual(first.actions[1].instance, "ovr", "plan: OverallProblem second");
        checkEqual(first.actions[2].instance, "rmp", "plan: the master before any subproblem");
        checkEqual(first.actions[3].instance, "sub1", "plan: subproblems in staged-pool order");
        checkEqual(first.actions[5].instance, "sub3", "plan: three leaves get three directories");

        // THE REGISTER SERVICE REGISTERS WITH NOBODY.
        checkEqual(
            pf_DeployPlanner::toString(first.actions[0].readinessKind),
            "process_banner",
            "plan: the Register service is decided by its banner, never by a registration");
        checkEqual(
            pf_DeployPlanner::toString(first.actions[3].readinessKind),
            "registry_registration",
            "plan: a spawned registrant is decided by its cmd_REGISTER");

        // PER-SERVICE DEADLINES, NOT ONE SHARED CLOCK, and two clocks per
        // spawned process because "never started" and "started, never
        // registered" are different failures.
        check(first.actions[3].bannerDeadlineSeconds > 0 &&
                  first.actions[3].readinessDeadlineSeconds > 0 &&
                  first.actions[3].bannerDeadlineSeconds !=
                      first.actions[3].readinessDeadlineSeconds,
              "plan: a spawned service carries TWO distinct clocks of its own");
    }

    check(first.infoRepoSpawn, "plan: a spawn deployment brings its own InfoRepo");

    // NO SIDE EFFECTS.  The staged directories the plan names are not created,
    // not opened, and not required to exist -- resolving a plan is reading.
    std::error_code ec;
    check(!std::filesystem::exists("/staging", ec),
          "plan: resolving created nothing on disk");
}

void planRefusesWhatItCannotStage()
{
    std::cout << "\n-- plan: refusals are stated, never silently narrowed --\n";

    pf_PlacementSpec tooMany;
    tooMany.mode = pf_PlacementSpec::Mode::Spawn;
    tooMany.spawn.count = 4U;                       // the staged pool holds three
    const pf_DeployPlan plan = pf_DeployPlanner::resolve(makeFlatPrice(tooMany), makeContext());
    check(!plan.ok(), "plan: spawning more leaves than there are staged directories is refused");
    check(!plan.actions.empty() == false, "plan: a refused plan carries no actions to half-execute");
    if (!plan.errors.empty())
    {
        check(plan.errors.front().find("refuses to reuse a service id") != std::string::npos,
              "plan: the refusal says WHY -- two services sharing one id is the failure it "
              "prevents");
    }

    pf_PlacementSpec explicitPlacement;
    explicitPlacement.mode = pf_PlacementSpec::Mode::Explicit;
    explicitPlacement.explicitServiceIds.push_back(10038U);
    pf_DeployPlanner::Context badProfile = makeContext();
    badProfile.profile = "kubernetes";
    const pf_DeployPlan refused =
        pf_DeployPlanner::resolve(makeFlatPrice(explicitPlacement), badProfile);
    check(!refused.ok(), "plan: an unknown profile is refused rather than defaulted to local");
}

// THE PLACEMENT A DEPLOYMENT WRITES FOR ONE BINDING (pf_DeployPlacementFor) and
// THE ARM IT STARTS (pf_DeployArmOf), each a named case.
void deployRules(const std::string& which)
{
    if (which == "discover_keeps_query")
    {
        std::cout << "\n-- a discovered binding keeps the author's query --\n";
        pf_DeployAction discover;
        discover.action = pf_DeployActionKind::Discover;
        discover.binding = "child/priceSubproblem";
        discover.queryType = "S";
        const std::vector<const pf_DeployAction*> group = {&discover};
        pf_JsonValue placement;
        check(!pf_DeployPlacementFor(group, placement),
              "deploy: a discovered binding is not rewritten -- the author's query stands");
    }
    if (which == "binding_count")
    {
        std::cout << "\n-- a binding's actions are written together --\n";
        pf_DeployAction first;
        first.action = pf_DeployActionKind::Attach;
        first.serviceIds = {10038U};
        pf_DeployAction second = first;
        second.serviceIds = {10048U};
        pf_JsonValue attached;
        const bool attachedOk = pf_DeployPlacementFor({&first, &second}, attached);
        const pf_JsonValue* ids = attached.findPointer("/explicit/serviceIds");
        check(attachedOk && ids != nullptr && ids->isArray() && ids->asArray().size() == 2U,
              "deploy: two attached actions of one binding give one explicit placement of both ids (" +
                  attached.dump(0) + ")");
        pf_DeployAction spawnA;
        spawnA.action = pf_DeployActionKind::Spawn;
        spawnA.queryType = "S";
        pf_DeployAction spawnB = spawnA;
        spawnA.serviceIds = {10058U};   // the id each spawned process registered, frozen into its action at startup
        spawnB.serviceIds = {10068U};
        pf_JsonValue spawned;
        const bool spawnedOk = pf_DeployPlacementFor({&spawnA, &spawnB}, spawned);
        const pf_JsonValue* spawnedIds = spawned.findPointer("/explicit/serviceIds");
        std::int64_t firstId = 0;
        std::int64_t secondId = 0;
        check(spawnedOk && spawnedIds != nullptr && spawnedIds->isArray() && spawnedIds->asArray().size() == 2U &&
                  spawnedIds->asArray()[0].tryGetInt64(firstId) && firstId == 10058 &&
                  spawnedIds->asArray()[1].tryGetInt64(secondId) && secondId == 10068 &&
                  spawned.findPointer("/query") == nullptr,
              "deploy: two spawned processes of one binding are an explicit placement of both their ids (" +
                  spawned.dump(0) + ")");
    }
    if (which == "stage_not_source" || which == "stage_not_through_link" || which == "stage_write_checked"
        || which == "stage_copy_compared")
    {
        char pattern[] = "/tmp/pf_stage_rules_XXXXXX";
        const char* const made = ::mkdtemp(pattern);
        if (made == nullptr)
        {
            check(false, "stage: a scratch directory");
            return;
        }
        const std::string root = made;
        const std::string tpl = root + "/tpl";
        std::filesystem::create_directories(tpl);
        std::ofstream(tpl + "/pf_SubService") << "#\n";
        std::ofstream(tpl + "/m") << "m\n";
        std::string error;
        if (which == "stage_not_source")
        {
            std::cout << "\n-- a staged copy is never its own source --\n";
            const bool same = pf_Child::stageDirectory(tpl, tpl, "pf_SubService", 250, "", "same", error, 0U);
            check(!same && std::filesystem::exists(tpl + "/m"),
                  "stage: a copy onto its source is refused, and the source stands (" + error + ")");
            const bool over = pf_Child::stageDirectory(tpl, root, "pf_SubService", 250, "", "over", error, 0U);
            check(!over && std::filesystem::exists(tpl + "/m"),
                  "stage: a copy onto its source's parent is refused, and the source stands (" + error + ")");
        }
        if (which == "stage_not_through_link")
        {
            std::cout << "\n-- a generated file is the copy's own, never written through a link --\n";
            std::ofstream(root + "/shared_domain.ini") << "999\n";
            std::filesystem::create_symlink(root + "/shared_domain.ini", tpl + "/pf_Domain_Id.ini");
            const bool staged = pf_Child::stageDirectory(tpl, root + "/copy", "pf_SubService", 250, "", "link", error, 0U);
            std::ifstream shared(root + "/shared_domain.ini");
            std::string sharedText((std::istreambuf_iterator<char>(shared)), std::istreambuf_iterator<char>());
            check(staged && sharedText == "999\n",
                  "stage: the file the template's link names is untouched (" + error + ")");
            check(!std::filesystem::is_symlink(root + "/copy/pf_Domain_Id.ini"),
                  "stage: and the copy's domain file is its own");
        }
        if (which == "stage_write_checked")
        {
            std::cout << "\n-- a generated file not written whole fails the stage --\n";
            // every file this process writes stops at three bytes: the copy's two-byte files fit, the domain's
            // four ("250\n") do not
            std::signal(SIGXFSZ, SIG_IGN);
            struct rlimit saved;
            ::getrlimit(RLIMIT_FSIZE, &saved);
            struct rlimit small = saved;
            small.rlim_cur = 3;
            ::setrlimit(RLIMIT_FSIZE, &small);
            const bool staged = pf_Child::stageDirectory(tpl, root + "/short", "pf_SubService", 250, "", "short", error, 0U);
            ::setrlimit(RLIMIT_FSIZE, &saved);
            check(!staged && error.find("not written whole") != std::string::npos,
                  "stage: a domain file cut short fails the stage, named (" + error + ")");
        }
        if (which == "stage_copy_compared")
        {
            std::cout << "\n-- a spawned copy's binary is the template's, compared before anything runs it --\n";
            {
                std::ofstream bin(tpl + "/pf_SubService", std::ios::binary | std::ios::trunc);
                for (int k = 0; k < 4096; ++k) bin.put(static_cast<char>('a' + (k % 26)));
            }
            std::ofstream(tpl + "/pf_Subprob_Service_Id.ini") << "10028\n";
            ::setenv("PF_TEST_FAULT_STAGE", "corrupt@10028", 1);
            const bool corrupted =
                pf_Child::stageDirectory(tpl, root + "/svc10028", "pf_SubService", 250, "", "svc10028", error, 10028U);
            check(!corrupted && error.find("binary_copy_mismatch") != std::string::npos
                      && error.find("at byte 2049;") != std::string::npos,
                  "stage: a spawned copy whose binary is not its template's is refused, the byte named (" + error + ")");
            std::string otherError;
            const bool other = pf_Child::stageDirectory(tpl, root + "/svc10029", "pf_SubService", 250, "", "svc10029",
                                                        otherError, 10029U);
            check(other, "stage: the hook names one service; another's copy is staged (" + otherError + ")");
            ::unsetenv("PF_TEST_FAULT_STAGE");
            std::string cleanError;
            const bool clean = pf_Child::stageDirectory(tpl, root + "/svc10028", "pf_SubService", 250, "", "svc10028",
                                                        cleanError, 10028U);
            check(clean, "stage: unaltered, the same copy is staged (" + cleanError + ")");
        }
        std::error_code ec;
        std::filesystem::remove_all(root, ec);
    }
    if (which == "kill_and_reap")
    {
        std::cout << "\n-- killAndReap records the exit the process had --\n";
        const pid_t child = ::fork();
        if (child == 0) std::_Exit(7);
        pf_TestSleepFor(std::chrono::milliseconds(300));   // it has exited by itself
        pf_Child::ExitStatus status;
        pf_Child::killAndReap(child, status);
        check(status.exited && status.exitCode == 7 && status.signal == 0,
              "reap: a process that exited 7 before the kill is recorded as exit 7, not killed (code " +
                  std::to_string(status.exitCode) + ")");
    }
    if (which == "participant_never_created")
    {
        std::cout << "\n-- a participant that was never created is never deleted --\n";
        pf_Participant never;
        never.deleteParticipant();
        check(true, "participant: deleting a participant that setParticipant() never created returns");
    }
    if (which == "auto_arm")
    {
        std::cout << "\n-- an auto arm of two processes is started whole --\n";
        pf_PlacementSpec spawnTwo;
        spawnTwo.mode = pf_PlacementSpec::Mode::Spawn;
        spawnTwo.spawn.count = 2U;
        pf_PlacementSpec query;
        query.mode = pf_PlacementSpec::Mode::Query;
        query.query.type = "S";
        query.query.count = 1U;
        pf_PlacementSpec autoPlacement;
        autoPlacement.mode = pf_PlacementSpec::Mode::Auto;
        autoPlacement.alternatives.push_back(spawnTwo);
        autoPlacement.alternatives.push_back(query);
        const pf_DeployPlan plan = pf_DeployPlanner::resolve(makeFlatPrice(autoPlacement), makeContext());
        check(plan.ok(), "deploy: the auto binding plans");
        const pf_DeployAction* primary = nullptr;
        for (const pf_DeployAction& action : plan.actions)
        {
            if (!action.autoAlternatives.empty()) primary = &action;
        }
        check(primary != nullptr, "deploy: the plan carries the auto binding's chain");
        if (primary == nullptr) return;
        const std::vector<pf_DeployAction> arm = pf_DeployArmOf(*primary, primary->autoAlternatives.front());
        checkEqual(std::to_string(arm.size()), "2", "deploy: the spawn arm that wins is two processes, both started");
    }
}

void planRecordsEveryAutoArm()
{
    std::cout << "\n-- plan: an auto binding carries its whole alternative chain --\n";

    pf_PlacementSpec query;
    query.mode = pf_PlacementSpec::Mode::Query;
    query.query.type = "S";
    query.query.count = 1U;
    pf_PlacementSpec spawn;
    spawn.mode = pf_PlacementSpec::Mode::Spawn;
    spawn.spawn.count = 1U;

    pf_PlacementSpec autoPlacement;
    autoPlacement.mode = pf_PlacementSpec::Mode::Auto;
    autoPlacement.alternatives.push_back(query);
    autoPlacement.alternatives.push_back(spawn);

    const pf_DeployPlan plan = pf_DeployPlanner::resolve(makeFlatPrice(autoPlacement), makeContext());
    check(plan.ok(), "plan: an auto binding resolves");
    check(plan.fallbacks.size() == 1U, "plan: exactly one fallback chain, for the auto binding");
    if (plan.fallbacks.size() == 1U)
    {
        check(plan.fallbacks[0].alternatives.size() == 2U,
              "plan: BOTH arms are recorded, not just the one that will be tried first");
        checkEqual(
            pf_DeployPlanner::toString(plan.fallbacks[0].alternatives[0].action),
            "discover",
            "plan: the arms keep the document's ORDER -- query first");
        checkEqual(
            pf_DeployPlanner::toString(plan.fallbacks[0].alternatives[1].action),
            "spawn",
            "plan: spawn is the second arm");
        check(!plan.fallbacks[0].alternatives[0].why.empty(),
              "plan: every arm states WHY it would fire");
    }
}

//--------------------------------------------------------------------------
// Identity: the whole of the never-signal-what-is-not-ours rule.
//--------------------------------------------------------------------------

pid_t forkStub(const std::string& binary, const std::vector<std::string>& args)
{
    const pid_t pid = ::fork();
    if (pid != 0) return pid;

    std::vector<std::string> storage;
    storage.push_back(binary);
    for (const std::string& argument : args) storage.push_back(argument);
    std::vector<char*> argv;
    for (std::string& value : storage) argv.push_back(value.data());
    argv.push_back(nullptr);
    ::execv(binary.c_str(), argv.data());
    ::_exit(127);
    return 0;
}

void identityCheckIsThreeParts()
{
    std::cout << "\n-- identity: pid + start time + argv[0], all three --\n";

    const pid_t pid = forkStub("/bin/sh", {"-c", "sleep 30"});
    check(pid > 0, "identity: the stub child forked");
    if (pid <= 0) return;

    // Wait for the exec so argv[0] has settled; the supervisor does the same.
    for (int waited = 0; waited < 100; ++waited)
    {
        if (pf_Conductor_Supervisor::readCmdline(pid) == "/bin/sh") break;
        pf_TestSleepFor(std::chrono::milliseconds(20));
    }

    const unsigned long long ticks = pf_Conductor_Supervisor::readStartTicks(pid);
    check(ticks != 0ULL, "identity: a live pid has a start time");
    check(pf_Conductor_Supervisor::identityMatches(pid, ticks, "/bin/sh"),
          "identity: the real triple matches");

    // THE PART THAT MAKES IT SOUND.  A recycled pid cannot reproduce the start
    // time, and this is the case that proves the check would catch one.
    check(!pf_Conductor_Supervisor::identityMatches(pid, ticks + 1ULL, "/bin/sh"),
          "identity: a WRONG START TIME is refused -- this is the recycled-pid case");
    check(!pf_Conductor_Supervisor::identityMatches(pid, ticks, "/bin/cat"),
          "identity: a wrong argv[0] is refused");

    pf_TestKillChild(pid, SIGKILL);
    int status = 0;
    ::waitpid(pid, &status, 0);
    check(!pf_Conductor_Supervisor::identityMatches(pid, ticks, "/bin/sh"),
          "identity: a dead pid matches nothing, so a drain would signal nothing");
}

//--------------------------------------------------------------------------
// The drain ladder, against stub children -- one that honours SIGTERM and one
// that refuses it, so BOTH rungs are exercised rather than only the easy one.
//--------------------------------------------------------------------------

void drainLadderReachesBothRungs()
{
    std::cout << "\n-- drain: SIGTERM plus the stdin token, then SIGKILL --\n";

    const ScratchDir scratch = scratchRoot("drain");
    const std::string& root = scratch.path;
    const std::string staging = root + "/staging";
    std::error_code ec;

    // Two staged directories, each holding a copy of /bin/sh under a binary
    // name the banner table does not know -- so the banner gate is a no-op and
    // what is under test is the LADDER rather than a readiness wait.
    for (const char* instance : {"polite", "stubborn"})
    {
        std::filesystem::create_directories(staging + "/" + instance, ec);
        std::filesystem::copy_file(
            "/bin/sh",
            staging + "/" + instance + "/pf_StubChild",
            std::filesystem::copy_options::overwrite_existing,
            ec);
    }

    pf_DeployPlan plan;
    plan.domain = 250;
    plan.inforepoPort = 0;
    plan.infoRepoSpawn = false;
    plan.stagingRoot = staging;

    pf_DeployAction polite;
    polite.action = pf_DeployActionKind::Spawn;
    polite.serviceRole = "stub";
    polite.instance = "polite";
    polite.binary = "pf_StubChild";
    polite.stagedDir = staging + "/polite";
    polite.args = {"-c", "sleep 120"};
    polite.domain = 250;
    polite.readinessKind = pf_DeployReadinessKind::ProcessBanner;
    polite.readinessDeadlineSeconds = 10;
    polite.bannerDeadlineSeconds = 10;
    plan.actions.push_back(polite);

    pf_DeployAction stubborn = polite;
    stubborn.instance = "stubborn";
    stubborn.stagedDir = staging + "/stubborn";
    // Ignores SIGTERM outright, which is what forces the second rung.
    stubborn.args = {"-c", "trap '' TERM; while true; do sleep 1; done"};
    plan.actions.push_back(stubborn);

    pf_SupervisorOptions options;
    options.runRoot = root + "/runs";
    options.terminateGraceSeconds = 2;

    std::vector<pid_t> pids;
    pf_JsonValue report;
    {
        pf_Conductor_Supervisor supervisor;
        supervisor.configure(options);
        std::string error;
        const bool started = supervisor.start(plan, "drain", error);
        check(started, "drain: both stub children started" + (started ? "" : " -- " + error));
        if (!started) return;

        for (const pf_SupervisedProcess& process : supervisor.processes())
        {
            pids.push_back(process.pid);
            check(std::filesystem::exists(process.pidFilePath, ec),
                  "drain: " + process.instance + " has a pidfile while it runs");
        }

        supervisor.drain(report);
    }

    for (const pid_t pid : pids)
    {
        check(::kill(pid, 0) != 0, "drain: pid " + std::to_string(pid) + " is gone afterwards");
    }

    const pf_JsonValue* drained = report.find("drained");
    check(drained != nullptr && drained->isArray() && drained->asArray().size() == 2U,
          "drain: both children are reported drained");

    bool sawSigkillNote = false;
    if (drained != nullptr && drained->isArray())
    {
        for (const pf_JsonValue& entry : drained->asArray())
        {
            const pf_JsonValue* note = entry.find("note");
            std::string text;
            if (note != nullptr && note->tryGetString(text) &&
                text.find("SIGKILL") != std::string::npos)
            {
                sawSigkillNote = true;
            }
        }
    }
    check(sawSigkillNote,
          "drain: the child that ignored SIGTERM was SIGKILLed and the report SAYS SO");

    // The pidfiles go with the processes.
    for (const char* instance : {"polite", "stubborn"})
    {
        check(!std::filesystem::exists(root + "/runs/deploy-drain/" + instance + ".pid", ec),
              "drain: " + std::string(instance) + "'s pidfile was removed");
    }
}

//--------------------------------------------------------------------------
// The stale sweep: it removes RECORDS and signals NOTHING.
//--------------------------------------------------------------------------

void sweepRemovesRecordsAndKillsNothing()
{
    std::cout << "\n-- sweep: dead records removed, live ones left, nothing signalled --\n";

    const ScratchDir scratch = scratchRoot("sweep");
    const std::string& root = scratch.path;
    std::error_code ec;
    std::filesystem::create_directories(root, ec);

    // A LIVE process this "conductor" did not start, with a pidfile that
    // describes it accurately. The sweep must leave it completely alone.
    const pid_t livePid = forkStub("/bin/sh", {"-c", "sleep 30"});
    for (int waited = 0; waited < 100; ++waited)
    {
        if (pf_Conductor_Supervisor::readCmdline(livePid) == "/bin/sh") break;
        pf_TestSleepFor(std::chrono::milliseconds(20));
    }
    const unsigned long long liveTicks = pf_Conductor_Supervisor::readStartTicks(livePid);

    {
        pf_JsonValue::Object record;
        record.emplace("pid", pf_JsonValue(static_cast<std::int64_t>(livePid)));
        record.emplace("startTicks", pf_JsonValue(std::to_string(liveTicks)));
        record.emplace("cmdline", pf_JsonValue(std::string("/bin/sh")));
        record.emplace("instance", pf_JsonValue(std::string("alive")));
        pf_Json::writeFile(root + "/alive.pid", pf_JsonValue(std::move(record)));
    }

    // A dead record: a pid that is gone.
    const pid_t deadPid = forkStub("/bin/sh", {"-c", "exit 0"});
    int status = 0;
    ::waitpid(deadPid, &status, 0);
    {
        pf_JsonValue::Object record;
        record.emplace("pid", pf_JsonValue(static_cast<std::int64_t>(deadPid)));
        record.emplace("startTicks", pf_JsonValue(std::string("123456")));
        record.emplace("cmdline", pf_JsonValue(std::string("/bin/sh")));
        record.emplace("instance", pf_JsonValue(std::string("dead")));
        pf_Json::writeFile(root + "/dead.pid", pf_JsonValue(std::move(record)));
    }

    // A record naming a LIVE pid with the WRONG start time -- the recycled-pid
    // shape. The record is stale, but the process is somebody else's and must
    // not be touched.
    {
        pf_JsonValue::Object record;
        record.emplace("pid", pf_JsonValue(static_cast<std::int64_t>(livePid)));
        record.emplace("startTicks", pf_JsonValue(std::to_string(liveTicks + 7ULL)));
        record.emplace("cmdline", pf_JsonValue(std::string("/bin/sh")));
        record.emplace("instance", pf_JsonValue(std::string("recycled")));
        pf_Json::writeFile(root + "/recycled.pid", pf_JsonValue(std::move(record)));
    }

    const pf_JsonValue report = pf_Conductor_Supervisor::sweepStalePidFiles(root);

    check(!std::filesystem::exists(root + "/dead.pid", ec),
          "sweep: the dead record was removed");
    check(std::filesystem::exists(root + "/alive.pid", ec),
          "sweep: a live, matching record was LEFT ALONE");
    check(!std::filesystem::exists(root + "/recycled.pid", ec),
          "sweep: a record whose start time does not match is stale and its FILE was removed");

    // THE POINT OF THE WHOLE FUNCTION.
    check(::kill(livePid, 0) == 0,
          "sweep: the live process is STILL RUNNING -- sweeping records never signals");
    const pf_JsonValue* signalled = report.find("signalled");
    std::int64_t signalledCount = -1;
    if (signalled != nullptr) signalled->tryGetInt64(signalledCount);
    check(signalledCount == 0, "sweep: the report states that zero processes were signalled");

    pf_TestKillChild(livePid, SIGKILL);
    ::waitpid(livePid, &status, 0);
}

//--------------------------------------------------------------------------
// THE REGISTRATION GATE IS PER SERVICE.  A stub Register (a copy
// of /bin/sh under the Register's binary name, so the real banner and log
// path apply) acknowledges ONE service id twice -- the shape of a restarted
// service's replacement -- and two stub registrants are expected, each with
// its own staged id.  The gate must not let the first service's second line
// stand in for the second service, and its failure must name the second.
//--------------------------------------------------------------------------

struct RegistrationGateRun
{
    bool started = false;
    std::string error;
    /** The staged copy's id file, for a document-named child's run. */
    std::string stagedId;
};

RegistrationGateRun runRegistrationGate(
    const std::string& leaf,
    const std::vector<std::string>& registerLines,
    int registrantDeadlineSeconds)
{
    RegistrationGateRun run;
    const ScratchDir scratch = scratchRoot(leaf);
    const std::string& root = scratch.path;
    const std::string staging = root + "/staging";
    std::error_code ec;

    const std::vector<std::pair<std::string, std::string>> stubs = {
        {"reg", "pf_RegService"}, {"sub1", "pf_SubService"}, {"sub2", "pf_SubService"}};
    for (const auto& stub : stubs)
    {
        std::filesystem::create_directories(staging + "/" + stub.first, ec);
        std::filesystem::copy_file(
            "/bin/sh",
            staging + "/" + stub.first + "/" + stub.second,
            std::filesystem::copy_options::overwrite_existing,
            ec);
    }
    // The ids the two registrants would register with, where the services read them.
    std::ofstream(staging + "/sub1/pf_Subprob_Service_Id.ini") << "10058\n";
    std::ofstream(staging + "/sub2/pf_Subprob_Service_Id.ini") << "10048\n";

    std::string registerScript =
        "echo '" + pf_Conductor_Supervisor::bannerFor("pf_RegService") + "'; sleep 1;";
    for (const std::string& line : registerLines) registerScript += " echo '" + line + "';";
    registerScript += " sleep 120";
    const std::string registrantScript =
        "echo '" + pf_Conductor_Supervisor::bannerFor("pf_SubService") + "'; sleep 120";

    pf_DeployPlan plan;
    plan.domain = 250;
    plan.inforepoPort = 0;
    plan.infoRepoSpawn = false;
    plan.stagingRoot = staging;

    pf_DeployAction registerAction;
    registerAction.action = pf_DeployActionKind::Spawn;
    registerAction.serviceRole = "register";
    registerAction.instance = "reg";
    registerAction.binary = "pf_RegService";
    registerAction.stagedDir = staging + "/reg";
    registerAction.args = {"-c", registerScript};
    registerAction.domain = 250;
    registerAction.readinessKind = pf_DeployReadinessKind::ProcessBanner;
    registerAction.readinessDeadlineSeconds = 10;
    registerAction.bannerDeadlineSeconds = 10;
    plan.actions.push_back(registerAction);

    for (const char* instance : {"sub1", "sub2"})
    {
        pf_DeployAction registrant = registerAction;
        registrant.serviceRole = "priceSubproblem";
        registrant.binding = std::string("regmatch_") + instance + "/priceSubproblem";
        registrant.instance = instance;
        registrant.binary = "pf_SubService";
        registrant.stagedDir = staging + "/" + instance;
        registrant.args = {"-c", registrantScript};
        registrant.readinessKind = pf_DeployReadinessKind::RegistryRegistration;
        registrant.readinessDeadlineSeconds = registrantDeadlineSeconds;
        plan.actions.push_back(registrant);
    }

    pf_SupervisorOptions options;
    options.runRoot = root + "/runs";
    options.terminateGraceSeconds = 2;
    {
        pf_Conductor_Supervisor supervisor;
        supervisor.configure(options);
        run.started = supervisor.start(plan, leaf, run.error);
        pf_JsonValue report;
        supervisor.drain(report);
    }
    std::filesystem::remove_all(root, ec);
    return run;
}

//--------------------------------------------------------------------------
// Deploy restart -- the ladder on the live row, the
// action again into a fresh life, the acknowledgement of THIS id read after
// the restart; the refusals by name.
//--------------------------------------------------------------------------

void restartReplacesARowInPlace()
{
    std::cout << "\n-- restart: the ladder, a fresh life, the acknowledgement after the offset, the refusals --\n";

    const ScratchDir scratch = scratchRoot("restart");
    const std::string& root = scratch.path;
    const std::string staging = root + "/staging";
    std::error_code ec;
    for (const char* instance : {"reg", "sub1"})
    {
        std::filesystem::create_directories(staging + "/" + instance, ec);
        std::filesystem::copy_file("/bin/sh", staging + "/" + instance + "/" + (std::string(instance) == "reg" ? "pf_RegService" : "pf_SubService"),
                                   std::filesystem::copy_options::overwrite_existing, ec);
    }
    std::ofstream(staging + "/sub1/pf_Subprob_Service_Id.ini") << "10058\n";

    // The Register stub acknowledges 10058 at start, and AGAIN 4 s later: the
    // restart's gate must wait for the second acknowledgement (the offset), not
    // open on the first.
    const std::string ack = "PF_REGISTRY_ACK code=registry.service_registered service_id=10058 service_type=S host=- endpoint=-";
    const std::string registerScript =
        "echo '" + pf_Conductor_Supervisor::bannerFor("pf_RegService") + "'; sleep 1; echo '" + ack +
        "'; sleep 4; echo '" + ack + "'; sleep 120";
    // The stub stays the shell (no exec): its argv[0] settles at once and the
    // identity check at the ladder sees the pid it spawned, as the other cases.
    const std::string registrantScript = "echo '" + pf_Conductor_Supervisor::bannerFor("pf_SubService") + "'; sleep 120";

    pf_DeployPlan plan;
    plan.domain = 250;
    plan.inforepoPort = 0;
    plan.infoRepoSpawn = false;
    plan.stagingRoot = staging;

    pf_DeployAction registerAction;
    registerAction.action = pf_DeployActionKind::Spawn;
    registerAction.serviceRole = "register";
    registerAction.instance = "reg";
    registerAction.binary = "pf_RegService";
    registerAction.stagedDir = staging + "/reg";
    registerAction.args = {"-c", registerScript};
    registerAction.domain = 250;
    registerAction.readinessKind = pf_DeployReadinessKind::ProcessBanner;
    registerAction.readinessDeadlineSeconds = 10;
    registerAction.bannerDeadlineSeconds = 10;
    plan.actions.push_back(registerAction);

    pf_DeployAction registrant = registerAction;
    registrant.serviceRole = "priceSubproblem";
    registrant.binding = "restart_sub1/priceSubproblem";
    registrant.instance = "sub1";
    registrant.binary = "pf_SubService";
    registrant.stagedDir = staging + "/sub1";
    registrant.args = {"-c", registrantScript};
    registrant.readinessKind = pf_DeployReadinessKind::RegistryRegistration;
    registrant.readinessDeadlineSeconds = 10;
    plan.actions.push_back(registrant);

    pf_SupervisorOptions options;
    options.runRoot = root + "/runs";
    options.terminateGraceSeconds = 2;

    pf_Conductor_Supervisor supervisor;
    supervisor.configure(options);
    std::string error;
    const bool started = supervisor.start(plan, "restart", error);
    check(started, "restart: the Register stub and the registrant started" + (started ? "" : " -- " + error));
    if (!started)
    {
        pf_JsonValue report;
        supervisor.drain(report);
        return;
    }
    pid_t oldPid = 0;
    for (const pf_SupervisedProcess& process : supervisor.processes())
    {
        if (process.instance == "sub1") oldPid = process.pid;
    }
    check(oldPid > 0 && ::kill(oldPid, 0) == 0, "restart: sub1's first life is alive (pid " + std::to_string(oldPid) + ")");

    // THE REFUSALS, BY NAME.
    {
        pf_JsonValue report;
        std::string refusal;
        check(!supervisor.restart("nobody", report, refusal, error) && refusal == "not_found" &&
                  error.find("no instance 'nobody'") != std::string::npos,
              "restart: an unknown instance is refused by name (not_found): " + error);
    }

    // THE RESTART: the ladder on the live row, the action again, the gate on
    // the Register's SECOND acknowledgement.
    const auto startedAt = pf_RawClock::now();
    pf_JsonValue report;
    std::string refusal;
    const bool restarted = supervisor.restart("sub1", report, refusal, error);
    const long long tookMs = std::chrono::duration_cast<std::chrono::milliseconds>(pf_RawClock::now() - startedAt).count();
    check(restarted, "restart: sub1 restarted" + (restarted ? " in " + std::to_string(tookMs) + " ms" : " -- " + error));
    check(::kill(oldPid, 0) != 0, "restart: the old pid is gone");
    const pf_SupervisedProcess* row = nullptr;
    for (const pf_SupervisedProcess& process : supervisor.processes())
    {
        if (process.instance == "sub1") row = &process;
    }
    check(row != nullptr && row->pid > 0 && row->pid != oldPid && ::kill(row->pid, 0) == 0,
          "restart: the row carries a NEW live pid" + (row ? " (" + std::to_string(row->pid) + ")" : ""));
    check(row != nullptr && row->restartCount == 1, "restart: restartCount 1");
    check(row != nullptr && row->status == pf_SupervisedStatus::Ready && row->readiness == "registry_registration",
          "restart: the row is Ready by the registry registration of THIS id, read after the restart");
    check(row != nullptr && row->workingDirectory == root + "/runs/deploy-restart/sub1.1" &&
              std::filesystem::exists(row->workingDirectory + "/pf_SubService", ec),
          "restart: a FRESH run directory <instance>.1 was staged");
    check(tookMs >= 2000, "restart: the gate waited for the acknowledgement written AFTER the restart (" + std::to_string(tookMs) + " ms >= 2000)");
    std::string drainedBy;
    if (const pf_JsonValue* value = report.find("drainedBy")) value->tryGetString(drainedBy);
    std::int64_t previousPid = 0;
    if (const pf_JsonValue* value = report.find("previousPid")) value->tryGetInt64(previousPid);
    check(drainedBy == "term" && previousPid == oldPid,
          "restart: the report says drainedBy=term and names the previous pid (" + drainedBy + ", " + std::to_string(previousPid) + ")");
    const pf_JsonValue status = supervisor.statusJson();
    check(status.dump(-1).find("\"restartCount\":1") != std::string::npos, "restart: deploy status carries restartCount 1 on the row");

    pf_JsonValue drainReport;
    supervisor.drain(drainReport);
    check(drainReport.dump(-1).find("\"restartCount\":1") != std::string::npos, "restart: the stop report's entry carries restartCount 1");

    // AFTER THE STOP: nothing to restart -- refused by name, no spawn.
    {
        pf_JsonValue afterStop;
        std::string refusalAfterStop;
        std::string errorAfterStop;
        const bool restartedAfterStop = supervisor.restart("sub1", afterStop, refusalAfterStop, errorAfterStop);
        check(!restartedAfterStop && refusalAfterStop == "not_found" && errorAfterStop.find("was stopped") != std::string::npos,
              "restart: after the stop a restart is refused by name (not_found, stopped): " + errorAfterStop);
    }
}

//--------------------------------------------------------------------------
// The sweep ends a DEAD conductor's own channel --
// and nothing else.
//--------------------------------------------------------------------------

void sweepEndsADeadConductorsChannel()
{
    std::cout << "\n-- sweep: a dead conductor's channel is ended after the identity check; a reused pid is not --\n";

    const ScratchDir scratch = scratchRoot("sweep2");
    const std::string& root = scratch.path;
    std::error_code ec;
    std::filesystem::create_directories(root, ec);

    // A conductor that is GONE: a reaped stub's pid, named by the deploy id.
    const pid_t deadConductor = forkStub("/bin/sh", {"-c", "exit 0"});
    int status = 0;
    ::waitpid(deadConductor, &status, 0);
    const std::string deployId = "unit-r1-" + std::to_string(deadConductor) + ".1";

    // THE CHANNEL: a live child of this test, recorded as the dead conductor's
    // ssh client would be (provider launch; the record's cmdline is its argv0).
    const pid_t channelPid = forkStub("/bin/sh", {"-c", "sleep 30"});
    for (int waited = 0; waited < 100; ++waited)
    {
        if (pf_Conductor_Supervisor::readCmdline(channelPid) == "/bin/sh") break;
        pf_TestSleepFor(std::chrono::milliseconds(20));
    }
    const unsigned long long channelTicks = pf_Conductor_Supervisor::readStartTicks(channelPid);
    const auto channelRecord = [&](const std::string& instance, pid_t pid, unsigned long long ticks,
                                   const std::string& cmdline)
    {
        pf_Child::Record record;
        record.pid = pid;
        record.startTicks = ticks;
        record.cmdline = cmdline;
        record.instance = instance;
        record.binary = "pf_SubService";
        record.serviceRole = "priceSubproblem";
        record.deployId = deployId;
        record.startedUtc = "2026-10-21T00:00:00Z";
        record.provider = "launch";
        record.host = "here";
        record.launcher = root + "/no-such-pf_Launch";
        record.remoteRunDir = root + "/remote/" + instance;
        record.onLoss = "keep";
        record.channelPid = pid;
        record.channelStartTicks = ticks;
        record.write(root + "/" + instance + ".pid");
    };
    channelRecord("sub1", channelPid, channelTicks, "/bin/sh");

    // A RECORD WHOSE PID IS REUSED: another live stub, recorded under a
    // cmdline that is not its own (the recycled-pid shape) -- untouched.
    const pid_t reusedPid = forkStub("/bin/sh", {"-c", "sleep 30"});
    for (int waited = 0; waited < 100; ++waited)
    {
        if (pf_Conductor_Supervisor::readCmdline(reusedPid) == "/bin/sh") break;
        pf_TestSleepFor(std::chrono::milliseconds(20));
    }
    channelRecord("sub2", reusedPid, pf_Conductor_Supervisor::readStartTicks(reusedPid), "/usr/bin/ssh");

    const pf_JsonValue report = pf_Conductor_Supervisor::sweepStalePidFiles(root);

    // THE ONE SIGNAL: the channel whose record passed the check is gone.
    bool channelGone = false;
    for (int waited = 0; waited < 50 && !channelGone; ++waited)
    {
        channelGone = ::waitpid(channelPid, &status, WNOHANG) == channelPid;
        if (!channelGone) pf_TestSleepFor(std::chrono::milliseconds(100));
    }
    check(channelGone, "sweep2: the dead conductor's channel (a live sh of this test) was ENDED");
    const pf_JsonValue* ended = report.find("channelsEnded");
    check(ended != nullptr && ended->isArray() && ended->asArray().size() == 1U,
          "sweep2: channelsEnded has one entry");
    if (ended != nullptr && ended->isArray() && !ended->asArray().empty())
    {
        const pf_JsonValue& entry = ended->asArray().front();
        std::int64_t pid = 0;
        if (const pf_JsonValue* value = entry.find("pid")) value->tryGetInt64(pid);
        std::string instance;
        if (const pf_JsonValue* value = entry.find("instance")) value->tryGetString(instance);
        std::string signal;
        if (const pf_JsonValue* value = entry.find("signal")) value->tryGetString(signal);
        check(pid == channelPid && instance == "sub1" && (signal == "SIGTERM" || signal == "SIGKILL"),
              "sweep2: ... naming the pid, the instance and the signal (" + signal + ")");
    }
    std::int64_t signalledCount = -1;
    if (const pf_JsonValue* signalled = report.find("signalled")) signalled->tryGetInt64(signalledCount);
    check(signalledCount == 1, "sweep2: the report's signalled count is 1");

    // THE REUSED PID: alive, and reported as a mismatch.
    check(::kill(reusedPid, 0) == 0, "sweep2: the reused pid's process is STILL RUNNING (untouched)");
    const pf_JsonValue* mismatch = report.find("channelIdentityMismatch");
    check(mismatch != nullptr && mismatch->isArray() && mismatch->asArray().size() == 1U,
          "sweep2: channelIdentityMismatch has one entry (the reused pid)");
    pf_TestKillChild(reusedPid, SIGKILL);
    ::waitpid(reusedPid, &status, 0);
}

void registrationGateMatchesPerService()
{
    std::cout << "\n-- registration gate: matched per service, not counted --\n";

    const std::string ack =
        "PF_REGISTRY_ACK code=registry.service_registered service_id=10058 service_type=S "
        "host=- endpoint=-";
    const RegistrationGateRun twice = runRegistrationGate("regmatch_twice", {ack, ack}, 4);
    check(!twice.started && twice.error.find("sub2") != std::string::npos,
          "registration gate: two expected, one acknowledged twice -> FAILS naming the other "
          "(sub2)" + (twice.started ? std::string(" -- the gate PASSED") : " -- " + twice.error));

    const std::string other =
        "PF_REGISTRY_ACK code=registry.service_registered service_id=10048 service_type=S "
        "host=- endpoint=-";
    const RegistrationGateRun each = runRegistrationGate("regmatch_each", {ack, other}, 4);
    check(each.started,
          "registration gate: two expected, each acknowledged once -> PASSES" +
              (each.started ? std::string() : " -- " + each.error));

    // What a heartbeat leaves in the Register's log names the second service
    // too -- the recreated row's record -- and must not open its gate.
    const std::string heartbeatTrace =
        "{\"severity\":\"info\",\"code\":\"registry.row_recreated\",\"native_detail\":"
        "\"service_id=10048; service_type=S; host=-; endpoint=-\"}";
    const RegistrationGateRun beat =
        runRegistrationGate("regmatch_heartbeat", {ack, heartbeatTrace}, 4);
    check(!beat.started && beat.error.find("sub2") != std::string::npos,
          "registration gate: a heartbeat's line naming the second id never counts -> FAILS "
          "naming sub2" + (beat.started ? std::string(" -- the gate PASSED") : " -- " + beat.error));

    // The acknowledgement reader itself: every acknowledgement, a replacement's included, and
    // nothing that is not one.
    const std::vector<unsigned long long> ids = pf_Conductor_Supervisor::acknowledgedServiceIds(
        ack + "\n" + heartbeatTrace + "\n" + other + " replaced=1\n" +
        "service_id=77 without the mark\n" + ack + "\n");
    check(ids == std::vector<unsigned long long>({10058ULL, 10048ULL, 10058ULL}),
          "acknowledgedServiceIds: 10058, 10048 (replaced=1), 10058 -- the trace and the bare "
          "service_id= read as nothing");
    check(pf_Conductor_Supervisor::serviceIdFileFor("pf_SubService") == "pf_Subprob_Service_Id.ini" &&
              pf_Conductor_Supervisor::serviceIdFileFor("pf_RmpService") == "pf_Rmp_Service_Id.ini" &&
              pf_Conductor_Supervisor::serviceIdFileFor("pf_OvrService") ==
                  "pf_OverallProblem_Service_Id.ini" &&
              pf_Conductor_Supervisor::serviceIdFileFor("pf_RegService").empty(),
          "serviceIdFileFor: the three registrants' id files, none for the Register");
}

// THE LAUNCH ENVIRONMENT. A master is launched with the malloc tunables
// measured to keep its memory flat; a leaf's line, and an
// operator who set their own, are left alone.
void launchTunablesForMastersOnly()
{
    const std::string tunables = "glibc.malloc.arena_max=1:glibc.malloc.trim_threshold=131072";
    checkEqual(pfSupervisorMallocTunables("pf_RmpService", false, false), tunables,
               "a master (pf_RmpService) is launched with the tunables");
    checkEqual(pfSupervisorMallocTunables("pf_SubService", false, false), "",
               "a leaf's launch line is unchanged");
    checkEqual(pfSupervisorMallocTunables("pf_OvrService", false, false), "",
               "the OverallProblem service's line is unchanged");
    checkEqual(pfSupervisorMallocTunables("pf_RmpService", true, false), "",
               "the operator's GLIBC_TUNABLES wins");
    checkEqual(pfSupervisorMallocTunables("pf_RmpService", false, true), "",
               "the operator's MALLOC_ARENA_MAX wins");
}

//--------------------------------------------------------------------------
// A start the build-stamp check refuses leaves NO
// deployment behind.  Nothing is spawned, so there is nothing to show and
// nothing to stop, and the next start is judged on its own merits rather
// than told "already has a deployment".
//--------------------------------------------------------------------------
void stampRefusalLeavesNoDeployment()
{
    std::cout << "\n-- the build-stamp check: a refusal before any spawn leaves no deployment --\n";

    const ScratchDir scratch = scratchRoot("stamp");
    const std::string& root = scratch.path;
    const std::string staging = root + "/staging";
    std::error_code ec;
    std::filesystem::create_directories(staging + "/stub", ec);
    std::filesystem::copy_file(
        "/bin/sh",
        staging + "/stub/pf_StubChild",
        std::filesystem::copy_options::overwrite_existing,
        ec);

    // The launcher of another commit: it answers --version as pf_Launch does,
    // with a commit this supervisor does not carry, and refuses anything else.
    const std::string wrongLauncher = root + "/wrong_launch.sh";
    {
        std::ofstream script(wrongLauncher);
        script << "#!/bin/sh\n"
                  "if [ \"${1:-}\" = --version ]; then echo pf_Launch deadbeef; exit 0; fi\n"
                  "echo \"wrong_launch.sh: refused: $*\" >&2\n"
                  "exit 1\n";
    }
    std::filesystem::permissions(
        wrongLauncher,
        std::filesystem::perms::owner_all | std::filesystem::perms::group_read |
            std::filesystem::perms::group_exec | std::filesystem::perms::others_read |
            std::filesystem::perms::others_exec,
        ec);

    pf_DeployPlan plan;
    plan.domain = 250;
    plan.inforepoPort = 0;
    plan.infoRepoSpawn = false;
    plan.stagingRoot = staging;

    pf_DeployAction stub;
    stub.action = pf_DeployActionKind::Spawn;
    stub.serviceRole = "stub";
    stub.instance = "stub";
    stub.binary = "pf_StubChild";
    stub.stagedDir = staging + "/stub";
    stub.args = {"-c", "sleep 120"};
    stub.domain = 250;
    stub.readinessKind = pf_DeployReadinessKind::ProcessBanner;
    stub.readinessDeadlineSeconds = 10;
    stub.bannerDeadlineSeconds = 10;
    stub.host = "here";
    stub.provider = "launch";
    stub.launcher = wrongLauncher;
    plan.actions.push_back(stub);

    pf_SupervisorOptions options;
    options.runRoot = root + "/runs";
    options.terminateGraceSeconds = 2;
    options.buildStamp = "feedface";

    pf_Conductor_Supervisor supervisor;
    supervisor.configure(options);
    std::string error;
    const bool started = supervisor.start(plan, "stamp", error);
    check(!started, "stamp: the start was refused");
    check(error.find("host here runs commit deadbeef; this conductor is feedface") != std::string::npos,
          "stamp: the refusal names the host and both commits -- " + error);
    check(!supervisor.deployed(), "stamp: the supervisor holds NO deployment afterwards");
    check(supervisor.processes().empty(), "stamp: its table is empty -- nothing was spawned");
    check(!std::filesystem::exists(root + "/runs/deploy-stamp", ec),
          "stamp: the deployment's directory was not left behind");
    const pf_JsonValue status = supervisor.statusJson();
    const pf_JsonValue* deployed = status.find("deployed");
    bool deployedFlag = true;
    check(deployed != nullptr && deployed->tryGetBoolean(deployedFlag) && !deployedFlag,
          "stamp: deploy status says deployed=false");

    // A second start is refused for the same stamp, not for an existing deployment.
    std::string again;
    const bool second = supervisor.start(plan, "stamp2", again);
    check(!second && again.find("already has a deployment") == std::string::npos &&
              again.find("runs commit deadbeef") != std::string::npos,
          "stamp: a second start is refused for the stamp again, not for a deployment that exists -- " + again);
    check(!std::filesystem::exists(root + "/runs/deploy-stamp2", ec),
          "stamp: nor did the second start leave a directory");
}

//--------------------------------------------------------------------------
// ONE deployment per conductor life. A start while
// the first deployment is LIVE is refused; after the stop (drain) the
// start is refused BY NAME -- the deployment is stopped, and a conductor serves
// one deployment in its life (deployment_supervisor.md s9). The stopped
// deployment's record stands for `deploy status`.
//--------------------------------------------------------------------------

void secondStartAfterStopIsRefusedByName()
{
    std::cout << "\n-- one deployment per conductor life: a second start refused live, and by name after the stop --\n";

    const ScratchDir scratch = scratchRoot("life");
    const std::string& root = scratch.path;
    const std::string staging = root + "/staging";
    std::error_code ec;
    std::filesystem::create_directories(staging + "/only", ec);
    std::filesystem::copy_file(
        "/bin/sh", staging + "/only/pf_StubChild", std::filesystem::copy_options::overwrite_existing, ec);

    pf_DeployPlan plan;
    plan.domain = 250;
    plan.inforepoPort = 0;
    plan.infoRepoSpawn = false;
    plan.stagingRoot = staging;

    pf_DeployAction only;
    only.action = pf_DeployActionKind::Spawn;
    only.serviceRole = "stub";
    only.instance = "only";
    only.binary = "pf_StubChild";
    only.stagedDir = staging + "/only";
    only.args = {"-c", "sleep 120"};
    only.domain = 250;
    only.readinessKind = pf_DeployReadinessKind::ProcessBanner;
    only.readinessDeadlineSeconds = 10;
    only.bannerDeadlineSeconds = 10;
    plan.actions.push_back(only);

    pf_SupervisorOptions options;
    options.runRoot = root + "/runs";
    options.terminateGraceSeconds = 2;

    pf_Conductor_Supervisor supervisor;
    supervisor.configure(options);
    std::string error;
    const bool started = supervisor.start(plan, "life1", error);
    check(started, "life: the first deployment started" + (started ? "" : " -- " + error));
    if (!started) return;
    check(supervisor.deployed() && !supervisor.drained(), "life: deployed and not drained while it runs");

    std::string liveError;
    const bool secondLive = supervisor.start(plan, "life2", liveError);
    check(!secondLive && liveError.find("already has a deployment (life1)") != std::string::npos,
          "life: a second start while the first is live is refused as before: " + liveError);

    pf_JsonValue report;
    supervisor.drain(report);
    check(supervisor.deployed() && supervisor.drained(), "life: after the drain the deployment is kept, stopped");

    std::string stoppedError;
    const bool secondStopped = supervisor.start(plan, "life3", stoppedError);
    check(!secondStopped
              && stoppedError.find("deployment (life1) is stopped") != std::string::npos
              && stoppedError.find("serves one deployment in its life") != std::string::npos,
          "life: after the stop a second start is refused BY NAME (stopped; one deployment per conductor life): " + stoppedError);
    check(supervisor.deployId() == "life1" && supervisor.processes().size() == 1U,
          "life: the stopped deployment's record stands (its id and its one row)");
}

//--------------------------------------------------------------------------
// The private copy of a document-named child: its id file rewritten whole to
// the id the document names, a copy that is not a subproblem's refused, a
// master's id file never the target -- and pf_Launch refusing --stage-id
// beside a master role before it copies anything.
//--------------------------------------------------------------------------

std::string readBytes(const std::string& path)
{
    std::ifstream in(path, std::ios::in | std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

/** pf_Launch beside this binary -- the conductor's own rule for its launcher. */
std::string launcherBesideThisBinary()
{
    std::error_code ec;
    const std::filesystem::path self = std::filesystem::read_symlink("/proc/self/exe", ec);
    return ec ? std::string() : (self.parent_path() / "pf_Launch").string();
}

void stagingRewritesTheDocumentId()
{
    std::cout << "\n-- staging: a document-named child's copy carries the document's id --\n";

    const ScratchDir scratch = scratchRoot("stageid");
    const std::string& root = scratch.path;
    std::error_code ec;
    for (const char* name : {"sub1", "rmp", "bare"})
    {
        std::filesystem::create_directories(root + "/" + name, ec);
    }
    std::filesystem::copy_file("/bin/sh", root + "/sub1/pf_SubService",
                               std::filesystem::copy_options::overwrite_existing, ec);
    std::filesystem::copy_file("/bin/sh", root + "/rmp/pf_RmpService",
                               std::filesystem::copy_options::overwrite_existing, ec);
    std::filesystem::copy_file("/bin/sh", root + "/bare/pf_SubService",
                               std::filesystem::copy_options::overwrite_existing, ec);
    // The templates' own one-line shapes: the subproblem's carries an LF, the
    // committed master's does not.
    std::ofstream(root + "/sub1/pf_Subprob_Service_Id.ini", std::ios::binary) << "10058\n";
    std::ofstream(root + "/rmp/pf_Rmp_Service_Id.ini", std::ios::binary) << "1038";

    std::string error;
    check(pf_Child::stageDirectory(root + "/sub1", root + "/runs/svc10028", "pf_SubService", 250, "", "svc10028",
                                   error, 10028U),
          "staging: a subproblem template staged with id 10028" + (error.empty() ? "" : " -- " + error));
    checkEqual(readBytes(root + "/runs/svc10028/pf_Subprob_Service_Id.ini"), "10028\n",
               "staging: the copy's pf_Subprob_Service_Id.ini is rewritten WHOLE to the bare id, one LF");
    checkEqual(readBytes(root + "/sub1/pf_Subprob_Service_Id.ini"), "10058\n",
               "staging: the template's own id file is untouched");

    error.clear();
    check(pf_Child::stageDirectory(root + "/sub1", root + "/runs/sub1", "pf_SubService", 250, "", "sub1", error),
          "staging: with no id the recipe is today's" + (error.empty() ? "" : " -- " + error));
    checkEqual(readBytes(root + "/runs/sub1/pf_Subprob_Service_Id.ini"), "10058\n",
               "staging: ... and the copy keeps the id its template carries");

    error.clear();
    const bool bare = pf_Child::stageDirectory(root + "/bare", root + "/runs/svc10038", "pf_SubService", 250, "",
                                               "svc10038", error, 10038U);
    check(!bare && error.find("holds no pf_Subprob_Service_Id.ini") != std::string::npos,
          "staging: a copy with no subproblem id file is refused by name -- " + error);
    check(!std::filesystem::exists(root + "/runs/svc10038/pf_Subprob_Service_Id.ini", ec),
          "staging: ... and no id file was invented in it");

    error.clear();
    const bool master = pf_Child::stageDirectory(root + "/rmp", root + "/runs/svc1048", "pf_RmpService", 250, "",
                                                 "svc1048", error, 1048U);
    check(!master && error.find("holds no pf_Subprob_Service_Id.ini") != std::string::npos,
          "staging: a master template staged with an id is refused -- " + error);
    checkEqual(readBytes(root + "/runs/svc1048/pf_Rmp_Service_Id.ini"), "1038",
               "staging: ... and the master's id file in the copy is never touched");

    // pf_Launch: --stage-id beside a master --role is refused by name, before any copy.
    const std::string launcher = launcherBesideThisBinary();
    check(!launcher.empty() && std::filesystem::exists(launcher, ec),
          "staging: pf_Launch is beside this binary (" + launcher + ")");
    const std::string into = root + "/runs/rmpcopy";
    const std::string errPath = root + "/launch.err";
    const pid_t pid = ::fork();
    if (pid == 0)
    {
        const int fd = ::open(errPath.c_str(), O_WRONLY | O_CREAT | O_TRUNC, S_IRUSR | S_IWUSR);
        if (fd >= 0) ::dup2(fd, STDERR_FILENO);
        std::vector<std::string> storage = {launcher, "--spawn", "--instance", "svc1048", "--deploy", "stageid",
                                            "--stage-from", root + "/rmp", "--into", into, "--domain", "250",
                                            "--role", "priceMaster", "--stage-id", "1048", "--", "pf_RmpService"};
        std::vector<char*> argv;
        for (std::string& value : storage) argv.push_back(value.data());
        argv.push_back(nullptr);
        ::execv(launcher.c_str(), argv.data());
        ::_exit(127);
    }
    int status = 0;
    ::waitpid(pid, &status, 0);
    const std::string said = readBytes(errPath);
    check(WIFEXITED(status) && WEXITSTATUS(status) == 2 && said.find("--stage-id") != std::string::npos &&
              said.find("priceMaster") != std::string::npos,
          "staging: pf_Launch refuses --stage-id beside the master --role priceMaster by name (exit " +
              std::to_string(WIFEXITED(status) ? WEXITSTATUS(status) : -1) + "): " +
              said.substr(0, said.find('\n')));
    check(!std::filesystem::exists(into, ec), "staging: ... before any copy (no " + into + ")");
}

//--------------------------------------------------------------------------
// The registration gate of a document-named child: it awaits the DOCUMENT'S
// id, not the id its template's file carries -- through pf_Launch, where the
// gate has no local copy to read.
//--------------------------------------------------------------------------

RegistrationGateRun runNamedChildGate(const std::string& leaf, const std::string& acknowledgedId)
{
    RegistrationGateRun run;
    const ScratchDir scratch = scratchRoot(leaf);
    const std::string& root = scratch.path;
    const std::string staging = root + "/staging";
    std::error_code ec;
    for (const auto& stub : std::vector<std::pair<std::string, std::string>>{{"reg", "pf_RegService"},
                                                                           {"sub1", "pf_SubService"}})
    {
        std::filesystem::create_directories(staging + "/" + stub.first, ec);
        std::filesystem::copy_file("/bin/sh", staging + "/" + stub.first + "/" + stub.second,
                                   std::filesystem::copy_options::overwrite_existing, ec);
    }
    // The TEMPLATE's id is not the document's.
    std::ofstream(staging + "/sub1/pf_Subprob_Service_Id.ini") << "10058\n";

    const std::string ack = "PF_REGISTRY_ACK code=registry.service_registered service_id=" + acknowledgedId +
                            " service_type=S host=- endpoint=-";
    const std::string registerScript = "echo '" + pf_Conductor_Supervisor::bannerFor("pf_RegService") +
                                       "'; sleep 1; echo '" + ack + "'; sleep 120";
    const std::string registrantScript =
        "echo '" + pf_Conductor_Supervisor::bannerFor("pf_SubService") + "'; sleep 120";

    pf_DeployPlan plan;
    plan.domain = 250;
    plan.inforepoPort = 0;
    plan.infoRepoSpawn = false;
    plan.stagingRoot = staging;

    pf_DeployAction registerAction;
    registerAction.action = pf_DeployActionKind::Spawn;
    registerAction.serviceRole = "register";
    registerAction.instance = "reg";
    registerAction.binary = "pf_RegService";
    registerAction.stagedDir = staging + "/reg";
    registerAction.args = {"-c", registerScript};
    registerAction.domain = 250;
    registerAction.readinessKind = pf_DeployReadinessKind::ProcessBanner;
    registerAction.readinessDeadlineSeconds = 10;
    registerAction.bannerDeadlineSeconds = 10;
    plan.actions.push_back(registerAction);

    pf_DeployAction child = registerAction;
    child.serviceRole = "priceSubproblem";
    child.binding = "child_10028/priceSubproblem";
    child.instance = "svc10028";
    child.binary = "pf_SubService";
    child.stagedDir = staging + "/sub1";
    child.stageServiceId = 10028U;
    child.args = {"-c", registrantScript};
    child.readinessKind = pf_DeployReadinessKind::RegistryRegistration;
    child.readinessDeadlineSeconds = 4;
    child.host = "here";
    child.provider = "launch";
    child.launcher = launcherBesideThisBinary();
    child.remoteStagedDir = child.stagedDir;
    child.remoteRunDir = root + "/runs/deploy-" + leaf + "/svc10028";
    plan.actions.push_back(child);

    pf_SupervisorOptions options;
    options.runRoot = root + "/runs";
    options.terminateGraceSeconds = 2;
    {
        pf_Conductor_Supervisor supervisor;
        supervisor.configure(options);
        run.started = supervisor.start(plan, leaf, run.error);
        run.stagedId = readBytes(child.remoteRunDir + "/pf_Subprob_Service_Id.ini");
        pf_JsonValue report;
        supervisor.drain(report);
    }
    std::filesystem::remove_all(root, ec);
    return run;
}

void registrationGateAwaitsTheDocumentId()
{
    std::cout << "\n-- registration gate: a document-named child awaits the document's id --\n";

    const RegistrationGateRun document = runNamedChildGate("namedgate_doc", "10028");
    check(document.started,
          "named gate: the Register acknowledges 10028, the child's document id -> PASSES" +
              (document.started ? std::string() : " -- " + document.error));
    checkEqual(document.stagedId, "10028\n",
               "named gate: pf_Launch staged the copy with --stage-id: its id file names 10028");

    const RegistrationGateRun templated = runNamedChildGate("namedgate_tpl", "10058");
    check(!templated.started && templated.error.find("svc10028") != std::string::npos &&
              templated.error.find("service_id=10028") != std::string::npos,
          "named gate: the Register acknowledges only 10058, the TEMPLATE's id -> FAILS naming svc10028 and "
          "service_id=10028" + (templated.started ? std::string(" -- the gate PASSED") : " -- " + templated.error));
}

void supervisorUnits()
{
    launchTunablesForMastersOnly();
    planIsDeterministic();
    planRefusesWhatItCannotStage();
    planRecordsEveryAutoArm();
    identityCheckIsThreeParts();
    drainLadderReachesBothRungs();
    sweepRemovesRecordsAndKillsNothing();
    sweepEndsADeadConductorsChannel();
    registrationGateMatchesPerService();
    stagingRewritesTheDocumentId();
    registrationGateAwaitsTheDocumentId();
    restartReplacesARowInPlace();
    stampRefusalLeavesNoDeployment();
    secondStartAfterStopIsRefusedByName();
}

} // namespace

int main(int argc, char* argv[])
{
    // PF_CHAOS is read ONCE, before the supervisor units fork and
    // before the probe creates any DDS thread (pf_Chaos.h). A refused spec
    // exits with this binary's failure code.
    if (!pf_Chaos::readEnvironmentOnce()) return EXIT_FAILURE;

    std::cout << "pf_Conductor_Supervisor_Tests\n";

    // THE TWO PROBE HALVES CAN BE RUN SEPARATELY, and that is not a
    // convenience: OpenDDS's TheServiceParticipant is a process-global
    // singleton whose InfoRepo endpoint is set by the FIRST
    // TheParticipantFactoryWithArgs call, so Q1 and Q2 in one process share
    // whichever repo Q1 initialized.  Running each alone is what separates
    // "the channel is silent" from "this process is pinned to another repo",
    // and both readings had to be measured rather than argued.
    bool runQ1 = true;
    bool runQ2 = true;
    for (int i = 1; i + 1 < argc; ++i)
    {
        if (std::strcmp(argv[i], "--case") == 0)
        {
            deployRules(argv[i + 1]);
            std::cout << "\nchecks=" << g_Checks << " failures=" << g_Failures << "\n";
            return g_Failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
        }
    }
    for (int i = 1; i < argc; ++i)
    {
        if (std::strcmp(argv[i], "--q1-only") == 0) runQ2 = false;
        if (std::strcmp(argv[i], "--q2-only") == 0) runQ1 = false;
    }

    if (runQ1)
    {
        supervisorUnits();
        theProbe();
    }
    if (runQ2) theProbeQ2();

    std::cout << "\nchecks=" << g_Checks << " failures=" << g_Failures << "\n";
    return g_Failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
