//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_Clock.h"
#include "pf_Conductor_Supervisor.h"

#include "pf_Conductor_Child.h"
#include "pf_Config.h"
#include "pf_PairPreflight.h"
#include "pf_RegistrationAck.h"
#include "pf_Error.h"   // the sweep's channel_ended code

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <sstream>
#include <thread>

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

namespace fs = std::filesystem;

namespace
{

// The clock, the file reader, the identity facts, the private
// copy, the spawn and the drain's stages live in pf_Conductor_Child.h, shared
// with pf_Launch; the supervisor keeps its own names for them.
std::string nowUtc() { return pf_Child::nowUtc(); }

std::string readWholeFile(const std::string& path) { return pf_Child::readWholeFile(path); }

pf_JsonValue stringArray(const std::vector<std::string>& values)
{
    pf_JsonValue::Array array;
    array.reserve(values.size());
    for (const std::string& value : values) array.emplace_back(pf_JsonValue(value));
    return pf_JsonValue(std::move(array));
}

/**
 * Wait for a freshly forked child to have EXEC'd the program we asked for.
 *
 * This exists because of a race that would otherwise poison the identity
 * check: /proc/<pid>/cmdline is the PARENT's argv until execv replaces the
 * image, so a cmdline recorded immediately after fork() records this process's
 * own name.  Every later signal would then be refused against a value that is
 * never right.  Start time is safe to read at once -- it does not change across
 * exec -- but argv[0] has to be waited for.
 */
bool awaitCmdline(pid_t pid, const std::string& expected, int milliseconds)
{
    return pf_Child::awaitCmdline(pid, expected, milliseconds);
}

/**
 * Is anything listening on localhost:<port>?
 *
 * This is the whole of what a discover or attach action can honestly check
 * before a submission: with no InfoRepo there is no discovery, so no service
 * can be registered and no query can resolve.  It is a real answer to a real
 * question, and it is deliberately NOT dressed up as a per-service readiness
 * check -- the status field says which one it is.
 */
bool endpointReachable(const std::string& host, int port)
{
    if (port <= 0) return false;
    const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return false;

    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(static_cast<std::uint16_t>(port));
    // Under a file profile the InfoRepo binds the conductor's
    // address and the probe connects to it; under `local` it is loopback.
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (!host.empty() && ::inet_pton(AF_INET, host.c_str(), &address.sin_addr) != 1)
    {
        ::close(fd);
        return false;
    }

    const bool connected = ::connect(fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0;
    ::close(fd);
    return connected;
}

} // namespace

//---------------------------------------------------------------------------
// Lifetime
//---------------------------------------------------------------------------

pf_Conductor_Supervisor::pf_Conductor_Supervisor() = default;

pf_Conductor_Supervisor::~pf_Conductor_Supervisor()
{
    // A supervisor going out of scope with children still running would leave
    // exactly the orphans this class exists to prevent.
    if (m_Deployed && !m_Drained)
    {
        pf_JsonValue report;
        drain(report);
    }
    for (pf_SupervisedProcess& process : m_Processes)
    {
        if (process.stdinWriteFd >= 0)
        {
            ::close(process.stdinWriteFd);
            process.stdinWriteFd = -1;
        }
    }
}

void pf_Conductor_Supervisor::configure(const pf_SupervisorOptions& options)
{
    m_Options = options;
    if (m_Options.infoRepoBinary.empty()) m_Options.infoRepoBinary = "DCPSInfoRepo";
}

const pf_SupervisorOptions& pf_Conductor_Supervisor::options() const noexcept
{
    return m_Options;
}

const std::vector<pf_SupervisedProcess>& pf_Conductor_Supervisor::processes() const noexcept
{
    return m_Processes;
}

const std::vector<pf_DeployAction>& pf_Conductor_Supervisor::resolvedActions() const noexcept
{
    return m_Resolved;
}

bool pf_Conductor_Supervisor::deployed() const noexcept
{
    return m_Deployed;
}

bool pf_Conductor_Supervisor::drained() const noexcept
{
    return m_Deployed && m_Drained;
}

const std::string& pf_Conductor_Supervisor::deployId() const noexcept
{
    return m_DeployId;
}

const char* pf_Conductor_Supervisor::toString(pf_SupervisedStatus status) noexcept
{
    switch (status)
    {
    case pf_SupervisedStatus::Planned:  return "planned";
    case pf_SupervisedStatus::Spawning: return "spawning";
    case pf_SupervisedStatus::Ready:    return "ready";
    case pf_SupervisedStatus::Bound:    return "bound";
    case pf_SupervisedStatus::Draining: return "draining";
    case pf_SupervisedStatus::Exited:   return "exited";
    }
    return "planned";
}

std::string pf_Conductor_Supervisor::bannerFor(const std::string& binary)
{
    // The SAME table tests/e2e/lib.sh carries (pf_lib_banner_for).  A second
    // spelling of these strings would be a second place for a readiness gate to
    // drift away from the lanes that prove it.
    if (binary == "pf_RegService") return "*  PlasticFog Register Service  *";
    if (binary == "pf_OvrService") return "*  PlasticFog OverallProblem Service  *";
    if (binary == "pf_RmpService") return "*  PlasticFog RMP Service  *";
    if (binary == "pf_SubService") return "*  PlasticFog Subprob Service  *";
    if (binary == "pf_App") return "*  PlasticFog App  *";
    return std::string();
}

//---------------------------------------------------------------------------
// Identity -- the whole of the never-signal-what-is-not-ours rule
//---------------------------------------------------------------------------

// The three parts, through the one spelling pf_Launch uses (pf_Conductor_Child.h).
unsigned long long pf_Conductor_Supervisor::readStartTicks(pid_t pid)
{
    return pf_Child::readStartTicks(pid);
}

std::string pf_Conductor_Supervisor::readCmdline(pid_t pid)
{
    return pf_Child::readCmdline(pid);
}

bool pf_Conductor_Supervisor::identityMatches(
    pid_t pid,
    unsigned long long startTicks,
    const std::string& cmdline)
{
    return pf_Child::identityMatches(pid, startTicks, cmdline);
}

//---------------------------------------------------------------------------
// Staging
//---------------------------------------------------------------------------

bool pf_Conductor_Supervisor::stageDirectory(
    const pf_DeployAction& action,
    const std::string& into,
    std::string& error)
{
    // The one spelling of the private copy, shared with
    // pf_Launch. Under `local` the action carries no address and the copy is
    // the staged directory as it stands; under a file profile the action's
    // address is written into the copy as pf_transport.ini (THE FORM), and a
    // document-named child's copy is given the document's id.
    if (!pf_Child::stageDirectory(
            action.stagedDir, into, action.binary, action.domain, action.address, action.instance, error,
            action.stageServiceId))
    {
        return false;
    }
    // UNDER RTPS DISCOVERY (pf.transport.discovery): the configuration file
    // the action's `-DCPSConfigFile pf_rtps.ini` names, written into the copy
    // -- the text the plan made for this action's host.
    if (m_Discovery == "rtps")
    {
        const std::map<std::string, std::string>::const_iterator text = m_RtpsIniByHost.find(action.host);
        if (text == m_RtpsIniByHost.end())
        {
            error = "the plan carries no RTPS configuration for the host of " + action.instance;
            return false;
        }
        const fs::path rtpsFile = fs::path(into) / "pf_rtps.ini";
        std::error_code linkError;
        if (fs::is_symlink(rtpsFile, linkError) && !fs::remove(rtpsFile, linkError))
        {
            error = "could not remove the link " + rtpsFile.string() +
                    " the template left in the staged " + action.instance;
            return false;
        }
        std::ofstream rtps(rtpsFile.string(), std::ios::out | std::ios::binary);
        if (!rtps)
        {
            error = "could not write pf_rtps.ini into the staged " + action.instance;
            return false;
        }
        rtps << text->second;
        rtps.close();
        if (rtps.fail())
        {
            error = "pf_rtps.ini was not written whole into the staged " + action.instance;
            return false;
        }
    }
    return true;
}

//---------------------------------------------------------------------------
// Spawning
//---------------------------------------------------------------------------

void pf_Conductor_Supervisor::writePidFile(const pf_SupervisedProcess& process) const
{
    if (process.pidFilePath.empty()) return;
    // The record pf_Conductor_Child writes, with its eight fields in their
    // constant order.
    pf_Child::Record record;
    record.pid = process.pid;
    record.startTicks = process.startTicks;
    record.cmdline = process.cmdline;
    record.instance = process.instance;
    record.binary = process.binary;
    record.serviceRole = process.serviceRole;
    record.deployId = m_DeployId;
    record.startedUtc = process.startedUtc;
    // A channel's record names the host, the launcher and the
    // remote identity, so a later conductor's sweep can probe it.
    if (process.isChannel())
    {
        record.provider = process.provider;
        record.host = process.host;
        record.address = process.address;
        record.sshTarget = process.sshTarget;
        record.envScript = process.envScript;
        record.launcher = process.launcher;
        record.remoteRunDir = process.remoteRunDir;
        record.onLoss = process.onLoss;
        record.channelPid = process.pid;
        record.channelStartTicks = process.startTicks;
        record.remotePid = process.remotePid;
        record.remoteStartTicks = process.remoteStartTicks;
        record.remoteCmdline = process.remoteCmdline;
    }
    if (!record.write(process.pidFilePath))
    {
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cerr);
            pf_record << "pf_Conductor: the pid record " << process.pidFilePath
                      << " could not be written; the process runs without it\n";
            std::cerr << pf_record.str();
        }
    }
}

bool pf_Conductor_Supervisor::spawnInfoRepo(const pf_DeployPlan& plan, std::string& error)
{
    pf_SupervisedProcess process;
    process.instance = "inforepo";
    process.serviceRole = "infoRepo";
    process.binary = m_Options.infoRepoBinary;
    process.workingDirectory = (fs::path(m_DeployDirectory) / "inforepo").string();
    process.logPath = (fs::path(m_DeployDirectory) / "inforepo.log").string();
    process.pidFilePath = (fs::path(m_DeployDirectory) / "inforepo.pid").string();
    process.owned = true;
    process.startedUtc = nowUtc();

    std::error_code ec;
    fs::create_directories(process.workingDirectory, ec);
    const std::string ior = (fs::path(process.workingDirectory) / "repo.ior").string();
    fs::remove(ior, ec);

    // Under a file profile the InfoRepo binds the conductor's
    // address (every host's processes point at it); under `local`, localhost.
    const std::string endpoint =
        "iiop://" + (plan.infoRepoAddress.empty() ? std::string("localhost") : plan.infoRepoAddress) +
        ":" + std::to_string(plan.infoRepoPort);

    const pid_t pid = ::fork();
    if (pid < 0)
    {
        error = std::string("fork failed for DCPSInfoRepo: ") + std::strerror(errno);
        return false;
    }
    if (pid == 0)
    {
        if (::chdir(process.workingDirectory.c_str()) != 0) ::_exit(127);
        const int devNull = ::open("/dev/null", O_RDONLY);
        if (devNull >= 0)
        {
            ::dup2(devNull, STDIN_FILENO);
            if (devNull > STDERR_FILENO) ::close(devNull);
        }
        const int log =
            ::open(process.logPath.c_str(), O_WRONLY | O_CREAT | O_APPEND, S_IRUSR | S_IWUSR);
        if (log < 0) ::_exit(127);
        ::dup2(log, STDOUT_FILENO);
        ::dup2(log, STDERR_FILENO);
        if (log > STDERR_FILENO) ::close(log);

        ::execlp(
            m_Options.infoRepoBinary.c_str(),
            m_Options.infoRepoBinary.c_str(),
            "-ORBListenEndpoints",
            endpoint.c_str(),
            "-o",
            "repo.ior",
            static_cast<char*>(nullptr));
        ::_exit(127);
    }

    process.pid = pid;
    process.startTicks = readStartTicks(pid);
    process.cmdline = m_Options.infoRepoBinary;
    awaitCmdline(pid, process.cmdline, 5000);
    process.status = pf_SupervisedStatus::Spawning;
    writePidFile(process);
    m_Processes.push_back(process);

    // GATED ON THE IOR, NOT ON A SLEEP -- the same gate every harness uses.
    pf_SupervisedProcess& tracked = m_Processes.back();
    for (int waited = 0; waited < m_Options.infoRepoDeadlineSeconds * 10; ++waited)
    {
        std::error_code sizeError;
        if (fs::exists(ior, sizeError) && fs::file_size(ior, sizeError) > 0U)
        {
            tracked.status = pf_SupervisedStatus::Ready;
            tracked.readiness = "repo_ior";
            return true;
        }
        int status = 0;
        if (::waitpid(pid, &status, WNOHANG) == pid)
        {
            tracked.status = pf_SupervisedStatus::Exited;
            tracked.hasExitCode = true;
            tracked.exitCode = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
            tracked.failure = "DCPSInfoRepo exited before writing repo.ior";
            error = tracked.failure;
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    tracked.failure = "DCPSInfoRepo did not write a non-empty repo.ior within " +
                      std::to_string(m_Options.infoRepoDeadlineSeconds) + "s";
    error = tracked.failure;
    return false;
}

std::string pfSupervisorMallocTunables(
    const std::string& binary, bool operatorSetsTunables, bool operatorSetsArenaMax)
{
    return pf_Child::mallocTunables(binary, operatorSetsTunables, operatorSetsArenaMax);
}

bool pf_Conductor_Supervisor::spawnAction(
    const pf_DeployAction& action, std::string& error, const std::string& lifeSuffix)
{
    pf_SupervisedProcess process;
    process.instance = action.instance;
    process.serviceRole = action.serviceRole;
    process.binding = action.binding;
    process.binary = action.binary;
    // A restart's life gets a FRESH copy, `<instance>.<n>`; the
    // stream and the pid file stay the instance's.
    process.workingDirectory = (fs::path(m_DeployDirectory) / (action.instance + lifeSuffix)).string();
    process.logPath = (fs::path(m_DeployDirectory) / (action.instance + ".log")).string();
    process.pidFilePath = (fs::path(m_DeployDirectory) / (action.instance + ".pid")).string();
    process.owned = true;
    process.startedUtc = nowUtc();
    // Empty under `local`; the host under a file profile.
    process.provider = action.provider;
    process.host = action.host;
    process.address = action.address;

    if (!stageDirectory(action, process.workingDirectory, error)) return false;

    // THE FIFO ON STDIN.  See the header: closing stdin makes those main loops
    // busy-spin on EOF, and a SIGTERM alone leaves a restart-semantics `cin >>`
    // blocked.  A pipe held open at this end is the same discipline the harness
    // implements with mkfifo, and the drain writes the same real token into it.
    int pipeFds[2] = {-1, -1};
    if (::pipe(pipeFds) != 0)
    {
        error = std::string("could not create a stdin pipe for ") + action.instance + ": " +
                std::strerror(errno);
        return false;
    }

    const std::string executable = (fs::path(process.workingDirectory) / action.binary).string();

    // THE SPAWN, through pf_Conductor_Child -- the one spelling
    // pf_Launch uses: chdir into the copy, stdin on the pipe's read end, stdout
    // and stderr appended to <instance>.log, the exec through `stdbuf -oL -eL`
    // (the services' cout is block-buffered when redirected; stdbuf execs, so
    // the pid stays this fork's and argv[0] settles to the service), and
    // the malloc tunables for a master unless the operator set their
    // own. The log is opened here, O_APPEND.
    const int log = ::open(process.logPath.c_str(), O_WRONLY | O_CREAT | O_APPEND, S_IRUSR | S_IWUSR);
    if (log < 0)
    {
        ::close(pipeFds[0]);
        ::close(pipeFds[1]);
        error = std::string("could not open ") + process.logPath + " for " + action.instance + ": " +
                std::strerror(errno);
        return false;
    }
    pf_Child::SpawnRequest request;
    request.workingDirectory = process.workingDirectory;
    request.executable = executable;
    request.arguments = action.args;
    request.stdinFd = pipeFds[0];
    request.stdoutFd = log;
    request.mallocTunables = pfSupervisorMallocTunables(
        action.binary, std::getenv("GLIBC_TUNABLES") != nullptr, std::getenv("MALLOC_ARENA_MAX") != nullptr);
    request.closeInChild = {pipeFds[1]};
    // The placement's env map, set in the child between fork and exec.
    request.environment = action.env;

    pf_Child::SpawnResult spawned;
    if (!pf_Child::spawn(request, spawned, error))
    {
        ::close(log);
        ::close(pipeFds[0]);
        ::close(pipeFds[1]);
        error = "fork failed for " + action.instance + ": " + error;
        return false;
    }
    ::close(log);
    ::close(pipeFds[0]);
    process.stdinWriteFd = pipeFds[1];
    process.pid = spawned.pid;
    process.startTicks = spawned.startTicks;
    // The EXPECTED argv[0], waited for rather than sampled -- see awaitCmdline.
    process.cmdline = spawned.cmdline;
    process.status = pf_SupervisedStatus::Spawning;
    writePidFile(process);
    m_Processes.push_back(process);

    if (action.binary == "pf_RegService") m_RegisterLogPath = process.logPath;
    return true;
}

//---------------------------------------------------------------------------
// Readiness
//---------------------------------------------------------------------------

bool pf_Conductor_Supervisor::awaitBanner(pf_SupervisedProcess& process, int deadlineSeconds)
{
    const std::string banner = bannerFor(process.binary);
    if (banner.empty()) return true;

    for (int waited = 0; waited < deadlineSeconds * 10; ++waited)
    {
        if (readWholeFile(process.logPath).find(banner) != std::string::npos) return true;

        int status = 0;
        if (::waitpid(process.pid, &status, WNOHANG) == process.pid)
        {
            process.status = pf_SupervisedStatus::Exited;
            process.hasExitCode = true;
            process.exitCode = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
            process.finishedUtc = nowUtc();
            process.failure = process.instance + " (" + process.binary + ") exited with " +
                              std::to_string(process.exitCode) + " before printing its banner";
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    // THE DEADLINE NAMES ITS SERVICE, because an exit code
    // that is right with the explanation missing is the failure class this
    // whole design exists to prevent.
    process.failure = process.instance + " (" + process.binary +
                      ") did not print its startup banner within " +
                      std::to_string(deadlineSeconds) + "s";
    return false;
}

std::string pf_Conductor_Supervisor::serviceIdFileFor(const std::string& binary)
{
    // The files the three registrant mains read their own ids from
    // (App_OverallProblem_Service.cpp, App_Rmp_Service.cpp,
    // App_Subprob_Service.cpp), as tests/e2e/run_resource.sh reads them.
    if (binary == "pf_OvrService") return "pf_OverallProblem_Service_Id.ini";
    if (binary == "pf_RmpService") return "pf_Rmp_Service_Id.ini";
    if (binary == "pf_SubService") return "pf_Subprob_Service_Id.ini";
    return std::string();
}

std::vector<unsigned long long> pf_Conductor_Supervisor::acknowledgedServiceIds(
    const std::string& registerLog)
{
    std::vector<unsigned long long> ids;
    const std::string mark(pf_RegistrationAck::kMark);
    const std::string field(" service_id=");
    std::size_t at = registerLog.find(mark);
    while (at != std::string::npos)
    {
        const std::size_t lineEnd = registerLog.find('\n', at);
        const std::string record = registerLog.substr(
            at, lineEnd == std::string::npos ? std::string::npos : lineEnd - at);
        const std::size_t key = record.find(field);
        if (key != std::string::npos)
        {
            const std::size_t first = key + field.size();
            std::size_t last = first;
            while (last < record.size() && record[last] >= '0' && record[last] <= '9') ++last;
            if (last > first && last - first <= 20U)
            {
                errno = 0;
                const unsigned long long id =
                    std::strtoull(record.substr(first, last - first).c_str(), nullptr, 10);
                if (errno != ERANGE) ids.push_back(id);
            }
        }
        at = registerLog.find(mark, at + mark.size());
    }
    return ids;
}

bool pf_Conductor_Supervisor::awaitRegistration(
    pf_SupervisedProcess& process,
    int deadlineSeconds,
    std::size_t fromOffset)
{

    // MATCHED, NOT COUNTED. The id this registrant registers
    // with is the one it reads -- its own id file, in the directory it is
    // staged into -- and the gate opens on an acknowledgement of THAT id.
    // Counting would let one service's second acknowledgement (a replacement)
    // stand in for another service that never registered, and blame the
    // wrong one when it failed.
    const std::string idFile = serviceIdFileFor(process.binary);
    // A launch or ssh process has no local copy; a pool spawn's id is read
    // from the conductor's OWN staged directory (the same commit, the same id).
    const std::string idPath =
        (fs::path(process.idDirectory.empty() ? process.workingDirectory : process.idDirectory) /
         idFile)
            .string();
    // A DOCUMENT-NAMED CHILD registers with the id its document gave it -- the
    // resolved action's own, which its staging wrote into its copy -- looked
    // up by its instance as restartInstance looks an action up. Every other
    // registrant's id is the one its id file carries.
    unsigned long long serviceId = 0ULL;
    for (const pf_DeployAction& candidate : m_Resolved)
    {
        if (candidate.instance == process.instance && candidate.action == pf_DeployActionKind::Spawn)
        {
            serviceId = candidate.stageServiceId;
        }
    }
    if (serviceId == 0ULL)
    {
        const std::string text = idFile.empty() ? std::string() : readWholeFile(idPath);
        const std::size_t first = text.find_first_not_of(" \t\r\n");
        const std::size_t last = text.find_last_not_of(" \t\r\n");
        const std::string digits =
            first == std::string::npos ? std::string() : text.substr(first, last - first + 1);
        char* end = nullptr;
        errno = 0;
        serviceId = digits.empty() ? 0ULL : std::strtoull(digits.c_str(), &end, 10);
        if (digits.empty() || errno == ERANGE || end == nullptr || *end != '\0' ||
            digits.find_first_not_of("0123456789") != std::string::npos)
        {
            process.failure = process.instance + " (" + process.binary +
                              ") cannot be matched to a registration: no service id could be "
                              "read from " + (idFile.empty() ? process.binary : idPath);
            return false;
        }
    }

    if (serviceId == 0ULL || serviceId > kMaxServiceId)
    {
        process.failure = process.instance + " (" + process.binary +
                          ") has an unrepresentable or zero service id, so its deployment placement cannot be bound";
        return false;
    }
    for (pf_DeployAction& pf_action : m_Resolved)
    {
        if (pf_action.instance == process.instance && pf_action.action == pf_DeployActionKind::Spawn)
        {
            if (!pf_action.serviceIds.empty() &&
                (pf_action.serviceIds.size() != 1U || pf_action.serviceIds.front() != serviceId))
            {
                process.failure = process.instance + " (" + process.binary +
                                  ") reported service id " + std::to_string(serviceId) +
                                  ", but this deployment owns service id " +
                                  std::to_string(pf_action.serviceIds.front());
                return false;
            }
            pf_action.serviceIds = {static_cast<std::uint64_t>(serviceId)};
        }
    }
    if (m_RegisterLogPath.empty())
    {
        process.readinessNote =
            "this deployment does not own a Register service, so its registration could not be "
            "observed here";
        return true;
    }

    for (int waited = 0; waited < deadlineSeconds * 10; ++waited)
    {
        // The Register service's own acknowledgement, read through
        // the header that writes it, so reader and writer cannot disagree; a
        // heartbeat writes none.
        // A restart reads only what the Register wrote AFTER it
        // (its earlier acknowledgement of the same id must not open the gate).
        const std::string registerLog = readWholeFile(m_RegisterLogPath);
        const std::vector<unsigned long long> acknowledged = acknowledgedServiceIds(
            fromOffset < registerLog.size() ? registerLog.substr(fromOffset) : std::string());
        if (std::find(acknowledged.begin(), acknowledged.end(), serviceId) != acknowledged.end())
        {
            return true;
        }

        int status = 0;
        if (::waitpid(process.pid, &status, WNOHANG) == process.pid)
        {
            process.status = pf_SupervisedStatus::Exited;
            process.hasExitCode = true;
            process.exitCode = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
            process.finishedUtc = nowUtc();
            process.failure = process.instance + " (" + process.binary + ") exited with " +
                              std::to_string(process.exitCode) + " before registering";
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    process.failure = process.instance + " (" + process.binary +
                      ") started but never registered with the Register service within " +
                      std::to_string(deadlineSeconds) + "s (no acknowledgement of service_id=" +
                      std::to_string(serviceId) + (fromOffset > 0U ? " after the restart" : "") + ")";
    return false;
}

bool pf_Conductor_Supervisor::awaitInfoRepoReachable(
    pf_SupervisedProcess& process,
    int deadlineSeconds)
{
    for (int waited = 0; waited < deadlineSeconds * 10; ++waited)
    {
        if (endpointReachable(m_InfoRepoAddress, m_InfoRepoPort)) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    process.failure = process.instance.empty() ? process.binding : process.instance;
    process.failure += ": nothing is listening on " +
                       (m_InfoRepoAddress.empty() ? std::string("localhost") : m_InfoRepoAddress) + ":" +
                       std::to_string(m_InfoRepoPort) +
                       ", so no registry exists to resolve this placement against";
    return false;
}

//---------------------------------------------------------------------------
// start
//---------------------------------------------------------------------------

bool pf_Conductor_Supervisor::start(
    const pf_DeployPlan& plan,
    const std::string& deployId,
    std::string& error)
{
    if (!plan.ok())
    {
        error = plan.errors.front();
        return false;
    }
    if (m_Deployed)
    {
        // ONE deployment per conductor life
        // (deployment_supervisor.md s9). A stopped deployment's record is kept
        // for `deploy status`, so the refusal after `deploy stop` says so by
        // name and what to do; a live one is refused as well.
        error = m_Drained
            ? "this conductor's deployment (" + m_DeployId +
                  ") is stopped; a conductor serves one deployment in its life: stop this conductor and start another"
            : "this conductor already has a deployment (" + m_DeployId +
                  "); stop it before starting another";
        return false;
    }

    m_DeployId = deployId;
    m_InfoRepoPort = plan.inforepoPort;
    m_InfoRepoAddress = plan.infoRepoAddress;
    m_OnChannelLoss = plan.deployProfile.onChannelLoss;
    m_Discovery = plan.discovery;
    m_RtpsIniByHost = plan.rtpsIniByHost;
    m_Pairs = plan.pairs;
    m_PairPreflightRan = false;
    m_DeployDirectory = (fs::path(m_Options.runRoot) / ("deploy-" + deployId)).string();
    std::error_code ec;
    // the deployment's directory is this start's only where this start made it: an existing path is refused before
    // anything is staged or logged into it
    const fs::path deployParent = fs::path(m_DeployDirectory).parent_path();
    if (!deployParent.empty()) fs::create_directories(deployParent, ec);
    const bool claimed = !ec && fs::create_directory(m_DeployDirectory, ec);
    if (!claimed)
    {
        error = "could not claim deployment directory " + m_DeployDirectory + ": " +
                (ec ? ec.message() : std::string("the path already exists; nothing was changed"));
        m_DeployDirectory.clear();
        m_DeployId.clear();
        return false;
    }
    m_Deployed = true;
    m_Drained = false;

    //-----------------------------------------------------------------------
    // PHASE 1 -- RESOLVE THE ARMS, before anything is started.
    //
    // An `auto` binding is tried in the document's own order and the FIRST arm
    // that resolves wins; every skipped arm keeps its reason.  This has to
    // happen before any spawning, because whether the infrastructure is needed
    // at all depends on whether any binding falls through to its spawn arm --
    // and bringing up a second InfoRepo beside a live one would split the very
    // discovery a discover arm depends on.
    //-----------------------------------------------------------------------
    std::vector<pf_DeployAction> resolved;
    std::vector<std::string> resolvedArms;
    std::vector<std::vector<std::string>> skippedArms;

    for (const pf_DeployAction& action : plan.actions)
    {
        if (action.autoAlternatives.empty())
        {
            resolved.push_back(action);
            resolvedArms.push_back(std::string());
            skippedArms.emplace_back();
            continue;
        }

        std::vector<std::string> skipped;
        bool chosen = false;
        std::set<std::size_t> armsTried;
        for (const pf_DeployAction& alternative : action.autoAlternatives)
        {
            // an arm is tried once, and the arm that resolves is started whole
            // (pf_DeployArmOf): a spawn of two is two processes
            if (!armsTried.insert(alternative.autoArm).second) continue;
            const std::vector<pf_DeployAction> arm = pf_DeployArmOf(action, alternative);
            if (alternative.action == pf_DeployActionKind::Spawn)
            {
                // The spawn arm always resolves: this deployment is the thing
                // that would make it true.
                for (const pf_DeployAction& member : arm)
                {
                    resolved.push_back(member);
                    resolvedArms.push_back("spawn");
                    skippedArms.push_back(skipped);
                }
                chosen = true;
                break;
            }

            const int budget =
                alternative.armProbeSeconds > 0 ? alternative.armProbeSeconds : 2;
            // UNDER RTPS DISCOVERY there is no InfoRepo endpoint whose
            // reachability could stand for "a registry exists", so a discover
            // or attach arm cannot be shown to resolve: it is skipped, with
            // that reason, and the chain goes on to its next arm.
            if (m_Discovery == "rtps")
            {
                skipped.push_back(
                    std::string(pf_DeployPlanner::toString(alternative.action)) +
                    ": under pf.transport.discovery=rtps there is no InfoRepo endpoint to probe, so this "
                    "arm cannot be shown to resolve");
                continue;
            }
            if (endpointReachable(m_InfoRepoAddress, m_InfoRepoPort))
            {
                for (const pf_DeployAction& member : arm)
                {
                    resolved.push_back(member);
                    resolvedArms.push_back(
                        member.action == pf_DeployActionKind::Discover ? "discover" : "attach");
                    skippedArms.push_back(skipped);
                }
                chosen = true;
                break;
            }
            // Probed, not assumed: the arm is given its (short) budget before
            // it is declared not to have resolved.
            bool reachable = false;
            for (int waited = 0; waited < budget * 10 && !reachable; ++waited)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
                reachable = endpointReachable(m_InfoRepoAddress, m_InfoRepoPort);
            }
            if (reachable)
            {
                for (const pf_DeployAction& member : arm)
                {
                    resolved.push_back(member);
                    resolvedArms.push_back(
                        member.action == pf_DeployActionKind::Discover ? "discover" : "attach");
                    skippedArms.push_back(skipped);
                }
                chosen = true;
                break;
            }

            // THE REASON IS RECORDED, not merely the fact.  "the spawn arm
            // fired" is not an explanation without "and the query arm did not,
            // because nothing is listening".
            skipped.push_back(
                std::string(pf_DeployPlanner::toString(alternative.action)) +
                ": nothing is listening on " +
                (m_InfoRepoAddress.empty() ? std::string("localhost") : m_InfoRepoAddress) + ":" +
                std::to_string(m_InfoRepoPort) + " after " + std::to_string(budget) +
                "s, so there is no registry to resolve this placement against");
        }

        if (!chosen)
        {
            pf_SupervisedProcess process;
            process.serviceRole = action.serviceRole;
            process.binding = action.binding;
            process.status = pf_SupervisedStatus::Exited;
            process.skippedArms = skipped;
            process.failure = action.binding + ": no alternative of its auto placement resolved";
            m_Processes.push_back(process);
            error = process.failure;
            return false;
        }
    }

    m_Resolved = resolved;

    for (pf_DeployAction& pf_action : m_Resolved)
    {
        if (plan.hostMapFile.empty() || pf_action.action != pf_DeployActionKind::Attach ||
            pf_action.instance.empty() || !pf_action.serviceIds.empty()) continue;
        const std::string pf_idFile = serviceIdFileFor(pf_action.binary);
        const std::string pf_idPath = (fs::path(pf_action.stagedDir) / pf_idFile).string();
        const std::string pf_text = pf_idFile.empty() || pf_action.stagedDir.empty()
            ? std::string() : readWholeFile(pf_idPath);
        std::uint64_t pf_id = 0U;
        if (!pf_DeployServiceIdFromText(pf_text, pf_id))
        {
            error = pf_action.instance + " on " + pf_action.host +
                    ": no representable positive service id could be read from " + pf_idPath +
                    " to bind this deployment's placement";
            m_Resolved.clear();
            std::error_code pf_removeError;
            fs::remove(m_DeployDirectory, pf_removeError);
            m_DeployDirectory.clear();
            m_DeployId.clear();
            m_Deployed = false;
            return false;
        }
        pf_action.serviceIds = {pf_id};
    }

    // THE BUILD STAMP CHECK -- every host that will spawn
    // through pf_Launch answers `--version` with this conductor's commit, or
    // the start is refused by name here, before anything is spawned.
    //
    // A REFUSAL HERE IS NOT A FAILED DEPLOYMENT, IT IS ONE THAT NEVER BEGAN.
    // Nothing is in the table and nothing runs, so the state set above is
    // taken back: `deployed` false, no id, the empty directory removed.  A
    // start that fails AFTER spawning keeps what did start, for
    // `deploy status` to show and `deploy stop` to drain; a refused one must
    // not leave a deployment with no processes that only a `deploy stop`
    // could clear (the status not deployed, both censuses 0).
    if (!checkBuildStamps(resolved, error))
    {
        m_Resolved.clear();
        std::error_code removeError;
        fs::remove(m_DeployDirectory, removeError);
        m_DeployDirectory.clear();
        m_DeployId.clear();
        m_Deployed = false;
        return false;
    }

    const bool anySpawnResolved = std::any_of(
        resolved.begin(), resolved.end(), [](const pf_DeployAction& action) {
            return action.action == pf_DeployActionKind::Spawn &&
                   action.serviceRole != "register" && action.serviceRole != "overallProblem";
        });

    //-----------------------------------------------------------------------
    // PHASE 2 -- the infrastructure, and ONLY if something is going to be
    // spawned.  A deployment that resolved every binding onto a running
    // constellation starts nothing at all, InfoRepo included.
    //-----------------------------------------------------------------------
    if (plan.infoRepoSpawn && anySpawnResolved)
    {
        if (!spawnInfoRepo(plan, error)) return false;
    }

    // Registrants are gated on the registration acknowledgement of THEIR OWN
    // service id (pf_RegistrationAck.h): the first output proving a
    // service is discoverable rather than merely running.

    for (std::size_t index = 0; index < resolved.size(); ++index)
    {
        const pf_DeployAction& action = resolved[index];

        // The infrastructure actions the plan carries are skipped outright when
        // nothing is being spawned -- there is no Register service to start for
        // a deployment that starts nothing.
        if (!anySpawnResolved &&
            (action.serviceRole == "register" || action.serviceRole == "overallProblem"))
        {
            continue;
        }

        if (action.action == pf_DeployActionKind::Spawn)
        {
            // Through pf_Launch where the plan placed it so.
            const bool viaLauncher = action.provider == "launch" || action.provider == "ssh";
            if (viaLauncher ? !spawnThroughLauncher(action, error) : !spawnAction(action, error))
            {
                return false;
            }
            pf_SupervisedProcess& process = m_Processes.back();
            process.arm = resolvedArms[index];
            process.skippedArms = skippedArms[index];

            if (!awaitBanner(process, action.bannerDeadlineSeconds > 0
                                          ? action.bannerDeadlineSeconds
                                          : action.readinessDeadlineSeconds))
            {
                error = process.failure;
                return false;
            }

            if (action.readinessKind == pf_DeployReadinessKind::ProcessBanner)
            {
                // The Register service registers with nobody, so its banner IS
                // the decision.  A settling second follows it, the same
                // allowance every harness makes: the banner prints at the top
                // of main, before any DDS setup, so it is a weak gate.
                process.status = pf_SupervisedStatus::Ready;
                process.readiness = "process_banner";
                std::this_thread::sleep_for(std::chrono::seconds(1));
                continue;
            }

            if (!awaitRegistration(process, action.readinessDeadlineSeconds))
            {
                error = process.failure;
                return false;
            }
            process.status = pf_SupervisedStatus::Ready;
            process.readiness = "registry_registration";
            continue;
        }

        // DISCOVER AND ATTACH: nothing is started, nothing is owned, and
        // nothing will ever be signalled.
        pf_SupervisedProcess process;
        process.instance = action.instance;
        process.serviceRole = action.serviceRole;
        process.binding = action.binding;
        process.binary = action.binary;
        process.owned = false;
        process.status = pf_SupervisedStatus::Bound;
        process.arm = resolvedArms[index];
        process.skippedArms = skippedArms[index];
        process.readiness = "registry_query";
        process.readinessNote =
            "this deployment started nothing for this binding and will signal nothing; the "
            "InfoRepo endpoint was checked, and per-service registration is confirmed by the "
            "submission's own registry query, which fails with exit 8 and names every shortfall";
        process.startedUtc = nowUtc();

        if (m_Discovery == "rtps")
        {
            // No InfoRepo endpoint to check under RTPS discovery; the
            // submission's own registry query is the whole confirmation.
            process.readinessNote =
                "this deployment started nothing for this binding and will signal nothing; under RTPS "
                "discovery there is no InfoRepo endpoint to check, and per-service registration is "
                "confirmed by the submission's own registry query, which fails with exit 8 and names "
                "every shortfall";
            m_Processes.push_back(process);
            continue;
        }
        if (!awaitInfoRepoReachable(process, action.readinessDeadlineSeconds))
        {
            m_Processes.push_back(process);
            error = process.failure;
            return false;
        }
        m_Processes.push_back(process);
    }

    // Every row is ready: the pairs, before the deployment is reported so.
    pairPreflight();
    return true;
}

//---------------------------------------------------------------------------
// The pair pre-flight
//---------------------------------------------------------------------------

void pf_Conductor_Supervisor::pairPreflight()
{
    const pf_Config& config = pf_Config::instance();
    const long waitSeconds = config.getLong("pf.hosting.pair_preflight_wait_s");
    const long repairSeconds = config.getLong("pf.hosting.pair_preflight_repair_s");

    // The pairs this supervisor can read: both processes its own, on its own
    // host, alive. Every other pair is counted, not judged.
    const auto localPidOf = [this](const std::string& instance) -> long {
        for (const pf_SupervisedProcess& process : m_Processes)
        {
            if (process.instance != instance) continue;
            if (!process.owned || process.isChannel() || process.pid <= 0) return 0L;
            if (process.status == pf_SupervisedStatus::Exited) return 0L;
            return static_cast<long>(process.pid);
        }
        return 0L;
    };
    std::vector<std::pair<std::string, std::string>> checkable;
    std::size_t notChecked = 0U;
    for (const std::pair<std::string, std::string>& pair : m_Pairs)
    {
        if (localPidOf(pair.first) > 0L && localPidOf(pair.second) > 0L) checkable.push_back(pair);
        else ++notChecked;
    }

    const pf_RawClock::time_point began = pf_RawClock::now();
    const auto sinceMs = [&began]() -> long long {
        return static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(
            pf_RawClock::now() - began).count());
    };
    std::vector<std::string> restarted;
    std::vector<pf_PairMissing> missing;
    std::string phase = "wait";
    long long deadlineMs = waitSeconds * 1000LL;
    while (!checkable.empty())
    {
        std::map<std::string, long> pidOf;
        std::vector<long> pids;
        for (const std::pair<std::string, std::string>& pair : checkable)
        {
            for (const std::string* name : {&pair.first, &pair.second})
            {
                const long pid = localPidOf(*name);
                if (pid > 0L && pidOf.emplace(*name, pid).second) pids.push_back(pid);
            }
        }
        missing = pf_PairPreflight::incomplete(checkable, pidOf, pf_PairPreflight::fromProc(pids));
        if (missing.empty()) break;
        if (sinceMs() < deadlineMs)
        {
            std::this_thread::sleep_for(std::chrono::seconds(1));
            continue;
        }
        if (phase != "wait") break;
        // Each incomplete pair's child, once: nothing has been asked of it yet.
        for (const pf_PairMissing& one : missing)
        {
            if (one.lacks == "process") continue;
            if (std::find(restarted.begin(), restarted.end(), one.child) != restarted.end()) continue;
            pf_JsonValue report;
            std::string refusal;
            std::string restartError;
            restart(one.child, report, refusal, restartError);
            restarted.push_back(one.child);
        }
        phase = "repair";
        deadlineMs = sinceMs() + repairSeconds * 1000LL;
        if (restarted.empty()) break;
    }

    pf_JsonValue::Array missingJson;
    for (const pf_PairMissing& one : missing)
    {
        pf_JsonValue::Object object;
        object.emplace("parent", pf_JsonValue(one.parent));
        object.emplace("child", pf_JsonValue(one.child));
        object.emplace("lacks", pf_JsonValue(one.lacks));
        missingJson.emplace_back(pf_JsonValue(std::move(object)));
    }
    pf_JsonValue::Array restartedJson;
    for (const std::string& name : restarted) restartedJson.emplace_back(pf_JsonValue(name));
    pf_JsonValue::Object record;
    record.emplace("pairs", pf_JsonValue(static_cast<std::int64_t>(m_Pairs.size())));
    record.emplace("checked", pf_JsonValue(static_cast<std::int64_t>(checkable.size())));
    record.emplace("notChecked", pf_JsonValue(static_cast<std::int64_t>(notChecked)));
    record.emplace("complete", pf_JsonValue(static_cast<std::int64_t>(checkable.size() - missing.size())));
    record.emplace("missing", pf_JsonValue(std::move(missingJson)));
    record.emplace("restarted", pf_JsonValue(std::move(restartedJson)));
    record.emplace("phase", pf_JsonValue(phase));
    record.emplace("waitedMs", pf_JsonValue(static_cast<std::int64_t>(sinceMs())));
    record.emplace("waitSeconds", pf_JsonValue(static_cast<std::int64_t>(waitSeconds)));
    record.emplace("repairSeconds", pf_JsonValue(static_cast<std::int64_t>(repairSeconds)));
    record.emplace("outcome", pf_JsonValue(std::string(missing.empty() ? "complete" : "incomplete")));
    m_PairPreflight = pf_JsonValue(std::move(record));
    m_PairPreflightRan = true;
}

//---------------------------------------------------------------------------
// Status
//---------------------------------------------------------------------------

void pf_Conductor_Supervisor::reap()
{
    for (pf_SupervisedProcess& process : m_Processes)
    {
        if (!process.owned || process.pid <= 0) continue;
        if (process.status == pf_SupervisedStatus::Exited) continue;

        pf_Child::ExitStatus status;
        if (!pf_Child::reap(process.pid, status)) continue;

        if (!process.isChannel())
        {
            process.status = pf_SupervisedStatus::Exited;
            process.hasExitCode = true;
            process.exitCode = status.exitCode;
            if (status.signal != 0) process.terminatingSignal = status.signal;
            process.finishedUtc = nowUtc();
            continue;
        }

        // THE CHANNEL EXITED.  With `exited ...` in the
        // launch log it is the SERVICE's exit, carried by its launcher; without
        // it the channel is lost -- the ssh client died, the launcher on its
        // host kept the service (keep) or drains it (drain) -- and the recovery
        // loop (tick()) takes over.  The channel's own exit code is not the
        // service's and is never reported as it.
        if (readLaunchLogExit(process))
        {
            process.status = pf_SupervisedStatus::Exited;
            process.channelState = "exited";
            process.finishedUtc = nowUtc();
            if (process.stdinWriteFd >= 0)
            {
                ::close(process.stdinWriteFd);
                process.stdinWriteFd = -1;
            }
            continue;
        }
        channelLost(process);
    }
}

pf_JsonValue pf_Conductor_Supervisor::statusJson() const
{
    pf_JsonValue::Array rows;
    rows.reserve(m_Processes.size());
    for (const pf_SupervisedProcess& process : m_Processes)
    {
        pf_JsonValue::Object row;
        row.emplace("instance", pf_JsonValue(process.instance));
        row.emplace("serviceRole", pf_JsonValue(process.serviceRole));
        row.emplace("binding", pf_JsonValue(process.binding));
        row.emplace("binary", pf_JsonValue(process.binary));
        row.emplace("owned", pf_JsonValue(process.owned));
        row.emplace("status", pf_JsonValue(std::string(toString(process.status))));
        row.emplace("readiness", pf_JsonValue(process.readiness));
        if (!process.readinessNote.empty())
        {
            row.emplace("readinessNote", pf_JsonValue(process.readinessNote));
        }
        if (process.owned)
        {
            row.emplace("pid", pf_JsonValue(static_cast<std::int64_t>(process.pid)));
            row.emplace("logPath", pf_JsonValue(process.logPath));
            row.emplace("workingDirectory", pf_JsonValue(process.workingDirectory));
            row.emplace("pidFile", pf_JsonValue(process.pidFilePath));
        }
        if (!process.arm.empty()) row.emplace("arm", pf_JsonValue(process.arm));
        // Only once restarted, so an untouched deployment's row carries no count.
        if (process.restartCount > 0) row.emplace("restartCount", pf_JsonValue(static_cast<std::int64_t>(process.restartCount)));
        if (!process.skippedArms.empty())
        {
            row.emplace("skippedArms", stringArray(process.skippedArms));
        }
        // Where it runs, under a file profile; the channel's
        // state for a launch or ssh process.  Nothing under `local`.
        if (!process.provider.empty())
        {
            row.emplace("host", pf_JsonValue(process.host));
            row.emplace("provider", pf_JsonValue(process.provider));
        }
        if (process.isChannel())
        {
            row.emplace("channelPid", pf_JsonValue(static_cast<std::int64_t>(process.pid)));
            row.emplace("remotePid", pf_JsonValue(static_cast<std::int64_t>(process.remotePid)));
            row.emplace("remoteRunDir", pf_JsonValue(process.remoteRunDir));
            row.emplace("channelState", pf_JsonValue(process.channelState));
            row.emplace(
                "reattachCount", pf_JsonValue(static_cast<std::int64_t>(process.reattachCount)));
            if (!process.drainedBy.empty()) row.emplace("drainedBy", pf_JsonValue(process.drainedBy));
            if (!process.channelNote.empty()) row.emplace("channelNote", pf_JsonValue(process.channelNote));
            // When the channel is last lost, and the last attempt.
            if (!process.channelLostUtc.empty()) row.emplace("channelLostUtc", pf_JsonValue(process.channelLostUtc));
            if (!process.lastAttemptUtc.empty()) row.emplace("lastAttemptUtc", pf_JsonValue(process.lastAttemptUtc));
        }
        // ABSENT MEANS NOT OBSERVED.  A running child has no exit code, and
        // emitting 0 for it would be reporting a clean exit that never happened.
        if (process.hasExitCode)
        {
            row.emplace("exitCode", pf_JsonValue(static_cast<std::int64_t>(process.exitCode)));
            if (process.terminatingSignal != 0)
            {
                row.emplace(
                    "signal", pf_JsonValue(static_cast<std::int64_t>(process.terminatingSignal)));
            }
        }
        if (!process.failure.empty()) row.emplace("failure", pf_JsonValue(process.failure));
        row.emplace("startedUtc", pf_JsonValue(process.startedUtc));
        if (!process.finishedUtc.empty())
        {
            row.emplace("finishedUtc", pf_JsonValue(process.finishedUtc));
        }
        rows.emplace_back(pf_JsonValue(std::move(row)));
    }

    std::size_t owned = 0U;
    std::size_t bound = 0U;
    for (const pf_SupervisedProcess& process : m_Processes)
    {
        if (process.owned) ++owned;
        else ++bound;
    }

    pf_JsonValue::Object document;
    document.emplace("deployed", pf_JsonValue(m_Deployed));
    document.emplace("deployId", pf_JsonValue(m_DeployId));
    document.emplace("deployDirectory", pf_JsonValue(m_DeployDirectory));
    document.emplace("processes", pf_JsonValue(std::move(rows)));
    document.emplace("ownedCount", pf_JsonValue(static_cast<std::int64_t>(owned)));
    // The pair pre-flight's record, once it has run with a pair to read.
    if (m_PairPreflightRan && !m_Pairs.empty()) document.emplace("pairPreflight", m_PairPreflight);
    document.emplace("discoveredCount", pf_JsonValue(static_cast<std::int64_t>(bound)));
    return pf_JsonValue(std::move(document));
}

//---------------------------------------------------------------------------
// Drain
//---------------------------------------------------------------------------

void pf_Conductor_Supervisor::drain(pf_JsonValue& report)
{
    pf_JsonValue::Array drained;
    pf_JsonValue::Array leftRunning;
    pf_JsonValue::Array refused;

    reap();

    // STAGE 1 -- SIGTERM, then the stdin token.  Both, in that order, because
    // that is the order the harness proved: the signal sets the stop flag and
    // the token is what lets a restart-semantics `cin >>` observe it.
    //
    // For a launch or ssh process the word `term` goes
    // into the CHANNEL and the launcher on its host runs the same ladder on
    // its own child; a channel lost at stop time is re-attached first, three
    // tries a second apart, and one still lost leaves the service running
    // (keep) with the hand-drain hint -- the never-signal rule at a distance.
    int channelWaitSeconds = 0;
    for (pf_SupervisedProcess& process : m_Processes)
    {
        if (!process.owned || process.pid <= 0) continue;
        if (process.status == pf_SupervisedStatus::Exited) continue;

        if (process.isChannel())
        {
            if (process.channelState != "attached" && !reattachSynchronously(process, 3))
            {
                if (process.status == pf_SupervisedStatus::Exited) continue;
                const std::string hint =
                    process.provider == "ssh"
                        ? "ssh " + process.sshTarget + " bash -c 'source " + process.envScript +
                              " && exec " + process.launcher + " --drain " + process.remoteRunDir + "'"
                        : process.launcher + " --drain " + process.remoteRunDir;
                pf_JsonValue::Object entry;
                entry.emplace("instance", pf_JsonValue(process.instance));
                entry.emplace("pid", pf_JsonValue(static_cast<std::int64_t>(process.pid)));
                entry.emplace("host", pf_JsonValue(process.host));
                entry.emplace("provider", pf_JsonValue(process.provider));
                entry.emplace("remotePid", pf_JsonValue(static_cast<std::int64_t>(process.remotePid)));
                entry.emplace("remoteRunDir", pf_JsonValue(process.remoteRunDir));
                const std::string reason =
                    process.onLoss == "drain"
                        ? "channel lost; pf_Launch drains the service on " + process.host +
                              " (onChannelLoss: drain)"
                        : "host unreachable; the service keeps running on " + process.host +
                              " under pf_Launch (onChannelLoss: keep); drain by hand: " + hint;
                entry.emplace("reason", pf_JsonValue(reason));
                refused.emplace_back(pf_JsonValue(std::move(entry)));
                process.leftRunningRemote = true;
                process.channelNote = reason;
                continue;
            }
            process.status = pf_SupervisedStatus::Draining;
            if (process.stdinWriteFd >= 0)
            {
                const char term[] = "term\n";
                const ssize_t written = ::write(process.stdinWriteFd, term, sizeof(term) - 1U);
                static_cast<void>(written);
            }
            channelWaitSeconds = m_Options.terminateGraceSeconds + m_Options.terminateGraceSeconds + 5;
            continue;
        }

        if (!identityMatches(process.pid, process.startTicks, process.cmdline))
        {
            // NOT OURS ANY MORE.  The pid is either gone or has been recycled
            // onto some other process, and signalling it is exactly the thing
            // this class refuses to do.
            pf_JsonValue::Object entry;
            entry.emplace("instance", pf_JsonValue(process.instance));
            entry.emplace("pid", pf_JsonValue(static_cast<std::int64_t>(process.pid)));
            entry.emplace(
                "reason",
                pf_JsonValue(std::string(
                    "the pid no longer passes the pid + start-time + cmdline identity check, so "
                    "it is not this deployment's child and was not signalled")));
            refused.emplace_back(pf_JsonValue(std::move(entry)));
            process.status = pf_SupervisedStatus::Exited;
            process.finishedUtc = nowUtc();
            continue;
        }

        process.status = pf_SupervisedStatus::Draining;
        // Stage 1 through pf_Conductor_Child, as pf_Launch does it.
        pf_Child::signalTerm(process.pid, process.stdinWriteFd);
    }

    // STAGE 2 -- wait out the grace period, then SIGKILL the survivors.  A
    // local child's grace is terminateGraceSeconds; a channel
    // is waited for longer (its launcher's own grace, and the hop), after the
    // local survivors have been dealt with.
    const int waitSeconds = std::max(m_Options.terminateGraceSeconds, channelWaitSeconds);
    bool localsKilled = false;
    for (int waited = 0; waited < waitSeconds * 10; ++waited)
    {
        reap();
        bool alive = false;
        for (const pf_SupervisedProcess& process : m_Processes)
        {
            if (process.owned && process.status == pf_SupervisedStatus::Draining) alive = true;
        }
        if (!alive) break;
        if (!localsKilled && waited >= m_Options.terminateGraceSeconds * 10)
        {
            localsKilled = true;
            for (pf_SupervisedProcess& process : m_Processes)
            {
                if (!process.owned || process.isChannel()) continue;
                if (process.status != pf_SupervisedStatus::Draining) continue;
                if (!identityMatches(process.pid, process.startTicks, process.cmdline)) continue;
                pf_Child::ExitStatus killedStatus;
                pf_Child::killAndReap(process.pid, killedStatus);
                process.status = pf_SupervisedStatus::Exited;
                process.hasExitCode = true;
                process.terminatingSignal = killedStatus.signal;
                process.exitCode = killedStatus.exitCode;
                process.finishedUtc = nowUtc();
                process.readinessNote = "SIGKILL was required at drain";
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    for (pf_SupervisedProcess& process : m_Processes)
    {
        if (!process.owned || process.status != pf_SupervisedStatus::Draining) continue;
        if (!identityMatches(process.pid, process.startTicks, process.cmdline)) continue;

        if (process.isChannel())
        {
            // The CHANNEL outlived its wait: it is this object's own child and
            // is ended as one -- SIGTERM, two seconds, SIGKILL -- SAID; the
            // remote service's fate is what a probe then reports.
            ::kill(process.pid, SIGTERM);
            pf_Child::ExitStatus channelStatus;
            for (int waited = 0; waited < 20 && !pf_Child::reap(process.pid, channelStatus); ++waited)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
            if (!channelStatus.exited) pf_Child::killAndReap(process.pid, channelStatus);
            process.status = pf_SupervisedStatus::Exited;
            process.channelState = "exited";
            process.finishedUtc = nowUtc();
            if (!readLaunchLogExit(process))
            {
                process.hasExitCode = false;
                process.drainedBy = "none";
            }
            process.channelNote = "the channel (pid " + std::to_string(process.pid) +
                                  ") did not end within the wait and was " +
                                  (channelStatus.signal == SIGKILL ? "SIGKILLed" : "SIGTERMed") +
                                  "; the service on " + process.host + ": " + probeRemote(process);
            continue;
        }

        // Stage 3 through pf_Conductor_Child, as pf_Launch does it.
        pf_Child::ExitStatus killedStatus;
        pf_Child::killAndReap(process.pid, killedStatus);
        process.status = pf_SupervisedStatus::Exited;
        process.hasExitCode = true;
        process.terminatingSignal = killedStatus.signal;
        process.exitCode = killedStatus.exitCode;
        process.finishedUtc = nowUtc();
        // A service needing SIGKILL is a reportable observation, not a silent
        // cleanup detail -- the same judgement every harness teardown makes.
        process.readinessNote = "SIGKILL was required at drain";
    }

    for (pf_SupervisedProcess& process : m_Processes)
    {
        if (process.stdinWriteFd >= 0)
        {
            ::close(process.stdinWriteFd);
            process.stdinWriteFd = -1;
        }

        pf_JsonValue::Object entry;
        entry.emplace("instance", pf_JsonValue(process.instance));
        entry.emplace("serviceRole", pf_JsonValue(process.serviceRole));
        entry.emplace("binding", pf_JsonValue(process.binding));
        if (process.owned)
        {
            if (process.leftRunningRemote)
            {
                // Reported under notSignalled above; its record is KEPT so the
                // next conductor's stale sweep finds the survivor (D-C (5)).
                continue;
            }
            entry.emplace("pid", pf_JsonValue(static_cast<std::int64_t>(process.pid)));
            if (process.hasExitCode)
            {
                entry.emplace(
                    "exitCode", pf_JsonValue(static_cast<std::int64_t>(process.exitCode)));
            }
            if (!process.readinessNote.empty())
            {
                entry.emplace("note", pf_JsonValue(process.readinessNote));
            }
            if (process.restartCount > 0)
            {
                entry.emplace("restartCount", pf_JsonValue(static_cast<std::int64_t>(process.restartCount)));
            }
            // The host, and for a channel the remote exit as its
            // launcher reported it.
            if (!process.provider.empty())
            {
                entry.emplace("host", pf_JsonValue(process.host));
                entry.emplace("provider", pf_JsonValue(process.provider));
            }
            if (process.isChannel())
            {
                entry.emplace("remotePid", pf_JsonValue(static_cast<std::int64_t>(process.remotePid)));
                if (process.hasExitCode)
                {
                    entry.emplace(
                        "remoteExitCode", pf_JsonValue(static_cast<std::int64_t>(process.exitCode)));
                }
                entry.emplace(
                    "drainedBy",
                    pf_JsonValue(process.drainedBy.empty() ? std::string("none") : process.drainedBy));
                if (!process.channelNote.empty())
                {
                    entry.emplace("channelNote", pf_JsonValue(process.channelNote));
                }
            }
            drained.emplace_back(pf_JsonValue(std::move(entry)));

            std::error_code ec;
            fs::remove(process.pidFilePath, ec);
        }
        else
        {
            entry.emplace(
                "reason",
                pf_JsonValue(std::string(
                    "this deployment discovered or attached to this service and never started "
                    "it, so it is left running")));
            leftRunning.emplace_back(pf_JsonValue(std::move(entry)));
        }
    }

    m_Drained = true;

    pf_JsonValue::Object document;
    document.emplace("deployId", pf_JsonValue(m_DeployId));
    document.emplace("drained", pf_JsonValue(std::move(drained)));
    document.emplace("leftRunning", pf_JsonValue(std::move(leftRunning)));
    document.emplace("notSignalled", pf_JsonValue(std::move(refused)));
    report = pf_JsonValue(std::move(document));
}

//---------------------------------------------------------------------------
// deploy restart
//---------------------------------------------------------------------------

bool pf_Conductor_Supervisor::drainOne(pf_SupervisedProcess& process, std::string& drainedBy)
{
    // The ladder of drain(), on ONE row. A channel takes the word `term` (its
    // launcher runs the ladder on its host) and its launch log's `exited` is
    // awaited; a channel that outlives the wait is ended as drain() ends it.
    // A local child takes SIGTERM and the token, the grace, then SIGKILL.
    drainedBy = "none";
    if (process.status == pf_SupervisedStatus::Exited || process.pid <= 0) return true;
    if (process.isChannel())
    {
        if (process.stdinWriteFd >= 0)
        {
            const char term[] = "term\n";
            const ssize_t written = ::write(process.stdinWriteFd, term, sizeof(term) - 1U);
            static_cast<void>(written);
        }
        const int waitSeconds = m_Options.terminateGraceSeconds + m_Options.terminateGraceSeconds + 5;
        for (int waited = 0; waited < waitSeconds * 10; ++waited)
        {
            pf_Child::ExitStatus status;
            if (pf_Child::reap(process.pid, status))
            {
                process.status = pf_SupervisedStatus::Exited;
                process.channelState = "exited";
                process.finishedUtc = nowUtc();
                if (!readLaunchLogExit(process))
                {
                    process.hasExitCode = false;
                    process.drainedBy = "none";
                }
                drainedBy = process.drainedBy.empty() ? std::string("none") : process.drainedBy;
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        if (process.status != pf_SupervisedStatus::Exited)
        {
            ::kill(process.pid, SIGTERM);
            pf_Child::ExitStatus channelStatus;
            for (int waited = 0; waited < 20 && !pf_Child::reap(process.pid, channelStatus); ++waited)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
            if (!channelStatus.exited) pf_Child::killAndReap(process.pid, channelStatus);
            process.status = pf_SupervisedStatus::Exited;
            process.channelState = "exited";
            process.finishedUtc = nowUtc();
            drainedBy = "channel_ended";
        }
        if (process.stdinWriteFd >= 0)
        {
            ::close(process.stdinWriteFd);
            process.stdinWriteFd = -1;
        }
        return true;
    }

    if (!identityMatches(process.pid, process.startTicks, process.cmdline))
    {
        // Not ours any more (gone, or the pid recycled): nothing is signalled.
        process.status = pf_SupervisedStatus::Exited;
        process.finishedUtc = nowUtc();
        drainedBy = "not_ours";
        return true;
    }
    pf_Child::signalTerm(process.pid, process.stdinWriteFd);
    for (int waited = 0; waited < m_Options.terminateGraceSeconds * 10; ++waited)
    {
        pf_Child::ExitStatus status;
        if (pf_Child::reap(process.pid, status))
        {
            process.status = pf_SupervisedStatus::Exited;
            process.hasExitCode = true;
            process.exitCode = status.exitCode;
            process.terminatingSignal = status.signal;
            process.finishedUtc = nowUtc();
            drainedBy = "term";
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    if (process.status != pf_SupervisedStatus::Exited)
    {
        pf_Child::ExitStatus killedStatus;
        pf_Child::killAndReap(process.pid, killedStatus);
        process.status = pf_SupervisedStatus::Exited;
        process.hasExitCode = true;
        process.terminatingSignal = killedStatus.signal;
        process.exitCode = killedStatus.exitCode;
        process.finishedUtc = nowUtc();
        process.readinessNote = "SIGKILL was required at restart";
        drainedBy = "kill";
    }
    if (process.stdinWriteFd >= 0)
    {
        ::close(process.stdinWriteFd);
        process.stdinWriteFd = -1;
    }
    return true;
}

bool pf_Conductor_Supervisor::restart(
    const std::string& instance, pf_JsonValue& report, std::string& refusal, std::string& error)
{
    refusal.clear();
    if (!m_Deployed)
    {
        refusal = "not_found";
        error = "this conductor has no deployment to restart an instance of";
        return false;
    }
    if (m_Drained)
    {
        // A STOPPED deployment has no row to restart: its services were drained
        // and its InfoRepo is gone; a new life here would register with nothing.
        refusal = "not_found";
        error = "the deployment " + m_DeployId + " was stopped; no instance of it can be restarted -- start a deployment first";
        return false;
    }
    std::size_t index = m_Processes.size();
    std::string instances;
    for (std::size_t i = 0U; i < m_Processes.size(); ++i)
    {
        instances += (instances.empty() ? "" : ", ") + m_Processes[i].instance;
        if (m_Processes[i].instance == instance) index = i;
    }
    if (index == m_Processes.size())
    {
        refusal = "not_found";
        error = "no instance '" + instance + "' in deployment " + m_DeployId + " (instances: " + instances + ")";
        return false;
    }
    if (!m_Processes[index].owned)
    {
        refusal = "not_owned";
        error = "instance '" + instance + "' was discovered or attached, not started by this deployment; it is not this conductor's to restart";
        return false;
    }
    if (m_Processes[index].serviceRole == "infoRepo")
    {
        refusal = "inforepo";
        error = "instance '" + instance + "' is the InfoRepo; this build never restarts it (every service would lose its discovery) -- stop the deployment and start it again";
        return false;
    }
    if (m_Processes[index].isChannel() &&
        (m_Processes[index].channelState == "lost" || m_Processes[index].channelState.rfind("reattaching", 0) == 0))
    {
        refusal = "channel";
        error = "instance '" + instance + "' has its channel " + m_Processes[index].channelState +
                "; wait for the re-attach (deploy status shows it) or stop the deployment";
        return false;
    }
    const pf_DeployAction* action = nullptr;
    for (const pf_DeployAction& candidate : m_Resolved)
    {
        if (candidate.instance == instance && candidate.action == pf_DeployActionKind::Spawn) action = &candidate;
    }
    if (action == nullptr)
    {
        refusal = "not_owned";
        error = "instance '" + instance + "' has no spawn action in the resolved plan";
        return false;
    }

    if (action->stageServiceId == 0U && !action->serviceIds.empty())
    {
        const std::string pf_idFile = serviceIdFileFor(action->binary);
        const std::string pf_idPath = (fs::path(action->stagedDir) / pf_idFile).string();
        std::uint64_t pf_id = 0U;
        if (!pf_DeployServiceIdFromText(readWholeFile(pf_idPath), pf_id) ||
            action->serviceIds.size() != 1U || pf_id != action->serviceIds.front())
        {
            refusal = "not_owned";
            error = "instance '" + instance + "' cannot restart: its staged service id no longer matches "
                    "deployment " + m_DeployId + " (expected " + std::to_string(action->serviceIds.front()) +
                    "; read " + std::to_string(pf_id) + "); no process was stopped";
            return false;
        }
    }

    // THE LADDER ON THE LIVE ROW, then the same action again into a fresh life.
    const int life = m_Processes[index].restartCount + 1;
    const bool wasLive = m_Processes[index].status != pf_SupervisedStatus::Exited;
    const pid_t previousPid = m_Processes[index].pid;
    const pid_t previousRemotePid = m_Processes[index].remotePid;
    std::string drainedBy;
    drainOne(m_Processes[index], drainedBy);
    const pf_SupervisedProcess old = m_Processes[index];
    std::error_code registerSizeError;
    const std::uintmax_t registerSize =
        m_RegisterLogPath.empty() ? 0U : fs::file_size(m_RegisterLogPath, registerSizeError);
    const std::size_t registerOffset = registerSizeError ? 0U : static_cast<std::size_t>(registerSize);
    const std::string lifeSuffix = "." + std::to_string(life);
    const std::size_t before = m_Processes.size();
    const bool viaLauncher = action->provider == "launch" || action->provider == "ssh";
    const pf_DeployAction resolved = *action;   // a copy: the spawn may grow m_Processes
    std::string spawnError;
    const bool spawned = viaLauncher ? spawnThroughLauncher(resolved, spawnError, lifeSuffix)
                                     : spawnAction(resolved, spawnError, lifeSuffix);
    if (m_Processes.size() > before)
    {
        // The new row replaces the old one IN PLACE: the same instance, its arm
        // and its skipped arms kept, restartCount + 1.
        pf_SupervisedProcess fresh = m_Processes.back();
        m_Processes.pop_back();
        fresh.arm = old.arm;
        fresh.skippedArms = old.skippedArms;
        fresh.restartCount = life;
        m_Processes[index] = fresh;
    }
    pf_SupervisedProcess& row = m_Processes[index];
    if (!spawned)
    {
        error = spawnError.empty() ? row.failure : spawnError;
        if (row.failure.empty()) row.failure = error;
        buildRestartReport(report, row, drainedBy, wasLive, previousPid, previousRemotePid);
        return false;
    }
    if (!awaitBanner(row, resolved.bannerDeadlineSeconds > 0 ? resolved.bannerDeadlineSeconds
                                                              : resolved.readinessDeadlineSeconds))
    {
        error = row.failure;
        buildRestartReport(report, row, drainedBy, wasLive, previousPid, previousRemotePid);
        return false;
    }
    if (resolved.readinessKind == pf_DeployReadinessKind::ProcessBanner)
    {
        row.status = pf_SupervisedStatus::Ready;
        row.readiness = "process_banner";
        std::this_thread::sleep_for(std::chrono::seconds(1));
    }
    else if (!awaitRegistration(row, resolved.readinessDeadlineSeconds, registerOffset))
    {
        error = row.failure;
        buildRestartReport(report, row, drainedBy, wasLive, previousPid, previousRemotePid);
        return false;
    }
    else
    {
        row.status = pf_SupervisedStatus::Ready;
        row.readiness = "registry_registration";
    }
    buildRestartReport(report, row, drainedBy, wasLive, previousPid, previousRemotePid);
    return true;
}

void pf_Conductor_Supervisor::buildRestartReport(
    pf_JsonValue& report, const pf_SupervisedProcess& row, const std::string& drainedBy, bool wasLive,
    pid_t previousPid, pid_t previousRemotePid) const
{
    pf_JsonValue::Object restarted;
    restarted.emplace("instance", pf_JsonValue(row.instance));
    restarted.emplace("restartCount", pf_JsonValue(static_cast<std::int64_t>(row.restartCount)));
    restarted.emplace("wasLive", pf_JsonValue(wasLive));
    restarted.emplace("drainedBy", pf_JsonValue(drainedBy));
    restarted.emplace("previousPid", pf_JsonValue(static_cast<std::int64_t>(previousPid)));
    if (previousRemotePid > 0) restarted.emplace("previousRemotePid", pf_JsonValue(static_cast<std::int64_t>(previousRemotePid)));
    restarted.emplace("pid", pf_JsonValue(static_cast<std::int64_t>(row.pid)));
    if (row.isChannel()) restarted.emplace("remotePid", pf_JsonValue(static_cast<std::int64_t>(row.remotePid)));
    restarted.emplace("status", pf_JsonValue(std::string(toString(row.status))));
    restarted.emplace("readiness", pf_JsonValue(row.readiness));
    restarted.emplace("runDirectory", pf_JsonValue(row.workingDirectory));
    if (!row.failure.empty()) restarted.emplace("failure", pf_JsonValue(row.failure));
    restarted.emplace("startedUtc", pf_JsonValue(row.startedUtc));
    report = pf_JsonValue(std::move(restarted));
}

//---------------------------------------------------------------------------
// The launch and ssh providers -- helpers
//---------------------------------------------------------------------------

namespace
{

/** `key=` in a protocol line (started, attached, exited), or empty. */
std::string lineField(const std::string& line, const std::string& key)
{
    const std::string marker = key + "=";
    std::size_t at = 0U;
    for (;;)
    {
        at = line.find(marker, at);
        if (at == std::string::npos) return std::string();
        if (at == 0U || line[at - 1U] == ' ') break;
        at += marker.size();
    }
    const std::size_t start = at + marker.size();
    const std::size_t end = line.find(' ', start);
    return line.substr(start, end == std::string::npos ? std::string::npos : end - start);
}

/** The LAST line beginning with `prefix` at or after byte `from`; false when none. */
bool lastLineFrom(const std::string& text, std::size_t from, const std::string& prefix, std::string& line)
{
    bool found = false;
    std::size_t at = from > text.size() ? text.size() : from;
    if (at > 0U && at < text.size() && text[at - 1U] != '\n')
    {
        const std::size_t newline = text.find('\n', at);
        at = newline == std::string::npos ? text.size() : newline + 1U;
    }
    while (at < text.size())
    {
        const std::size_t end = text.find('\n', at);
        const std::string candidate =
            text.substr(at, end == std::string::npos ? std::string::npos : end - at);
        if (candidate.rfind(prefix, 0) == 0)
        {
            line = candidate;
            found = true;
        }
        if (end == std::string::npos) break;
        at = end + 1U;
    }
    return found;
}

std::string lastLinesOf(const std::string& text, int count)
{
    std::vector<std::string> lines;
    std::size_t at = 0U;
    while (at < text.size())
    {
        const std::size_t end = text.find('\n', at);
        const std::string line = text.substr(at, end == std::string::npos ? std::string::npos : end - at);
        if (!line.empty()) lines.push_back(line);
        if (end == std::string::npos) break;
        at = end + 1U;
    }
    std::string out;
    const std::size_t first = lines.size() > static_cast<std::size_t>(count) ? lines.size() - count : 0U;
    for (std::size_t index = first; index < lines.size(); ++index)
    {
        if (!out.empty()) out += " | ";
        out += lines[index];
    }
    return out;
}

std::string joinWords(const std::vector<std::string>& words)
{
    std::string out;
    for (const std::string& word : words)
    {
        if (!out.empty()) out += " ";
        out += word;
    }
    return out;
}

std::string trimmedCopy(std::string text)
{
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r' || text.back() == ' ')) text.pop_back();
    return text;
}

/**
 * The channel's command (D-C (7)): pf_Launch with `launcherArgs` on this host
 * for `launch`; for `ssh` one plain client -- BatchMode, ServerAlive 5 x 3,
 * never -t, never -n -- whose remote command is
 * `bash -c 'source <envScript> && exec <launcher> <launcherArgs>'`, quoted so
 * the remote shell splits no argument (the plan refused one with a space).
 */
std::vector<std::string> channelCommand(
    const std::string& provider,
    const std::string& launcher,
    const std::string& sshTarget,
    const std::string& envScript,
    const std::vector<std::string>& launcherArgs)
{
    std::vector<std::string> argv;
    if (provider == "ssh")
    {
        std::vector<std::string> remote = {"source", envScript, "&&", "exec", launcher};
        remote.insert(remote.end(), launcherArgs.begin(), launcherArgs.end());
        argv = {"ssh", "-o", "BatchMode=yes", "-o", "ServerAliveInterval=5", "-o", "ServerAliveCountMax=3",
                sshTarget, "bash", "-c", "'" + joinWords(remote) + "'"};
    }
    else
    {
        argv.push_back(launcher);
        argv.insert(argv.end(), launcherArgs.begin(), launcherArgs.end());
    }
    return argv;
}

/**
 * Run a command this object forks to its end, bounded, both streams captured.
 * A child that outlives the bound is SIGKILLed (it is this fork's own child)
 * and reported as exit 124.
 */
bool runCapture(const std::vector<std::string>& argv, int timeoutSeconds, std::string& output, int& exitCode)
{
    output.clear();
    exitCode = -1;
    int pipeFds[2] = {-1, -1};
    if (::pipe(pipeFds) != 0) return false;
    const pid_t pid = ::fork();
    if (pid < 0)
    {
        ::close(pipeFds[0]);
        ::close(pipeFds[1]);
        return false;
    }
    if (pid == 0)
    {
        ::close(pipeFds[0]);
        const int devNull = ::open("/dev/null", O_RDONLY);
        if (devNull >= 0)
        {
            ::dup2(devNull, STDIN_FILENO);
            if (devNull > STDERR_FILENO) ::close(devNull);
        }
        ::dup2(pipeFds[1], STDOUT_FILENO);
        ::dup2(pipeFds[1], STDERR_FILENO);
        if (pipeFds[1] > STDERR_FILENO) ::close(pipeFds[1]);
        std::vector<std::string> storage = argv;
        std::vector<char*> args;
        for (std::string& value : storage) args.push_back(value.data());
        args.push_back(nullptr);
        ::execvp(args[0], args.data());
        ::_exit(127);
    }
    ::close(pipeFds[1]);
    const auto deadline = pf_RawClock::now() + std::chrono::seconds(timeoutSeconds);
    bool open = true;
    while (open)
    {
        const auto now = pf_RawClock::now();
        if (now >= deadline) break;
        pollfd waiter{pipeFds[0], POLLIN, 0};
        const int ready = ::poll(
            &waiter, 1,
            static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count()));
        if (ready < 0 && errno == EINTR) continue;
        if (ready <= 0) break;
        char chunk[4096];
        const ssize_t got = ::read(pipeFds[0], chunk, sizeof(chunk));
        if (got <= 0)
        {
            open = false;
            break;
        }
        output.append(chunk, static_cast<std::size_t>(got));
    }
    ::close(pipeFds[0]);
    int status = 0;
    if (open)
    {
        ::kill(pid, SIGKILL);
        ::waitpid(pid, &status, 0);
        exitCode = 124;
        return true;
    }
    for (int waited = 0; waited < 100; ++waited)
    {
        if (::waitpid(pid, &status, WNOHANG) == pid)
        {
            exitCode = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
            return true;
        }
        ::usleep(50000);
    }
    ::kill(pid, SIGKILL);
    ::waitpid(pid, &status, 0);
    exitCode = 137;
    return true;
}

std::size_t fileSizeOf(const std::string& path)
{
    std::error_code ec;
    if (!fs::exists(path, ec)) return 0U;
    const auto size = fs::file_size(path, ec);
    return ec ? 0U : static_cast<std::size_t>(size);
}

} // namespace

//---------------------------------------------------------------------------
// The stale sweep
//---------------------------------------------------------------------------

namespace
{

/** The conductor pid a deploy id carries -- `<app>-r<rev>-<pid>.<seq>-<token>`, or an earlier conductor's
 *  `<app>-r<rev>-<pid>.<seq>` -- or 0. */
pid_t conductorPidOfDeployId(const std::string& deployId)
{
    const std::size_t dot = deployId.rfind('.');
    const std::size_t dash = deployId.rfind('-', dot == std::string::npos ? std::string::npos : dot);
    if (dot == std::string::npos || dash == std::string::npos || dot <= dash + 1U) return 0;
    const std::string digits = deployId.substr(dash + 1U, dot - dash - 1U);
    if (digits.empty() || digits.find_first_not_of("0123456789") != std::string::npos) return 0;
    return static_cast<pid_t>(std::atol(digits.c_str()));
}

/** True when \p pid is alive and is a pf_Conductor by its argv0. */
bool isLiveConductor(pid_t pid)
{
    if (pid <= 0) return false;
    const std::string argv0 = pf_Conductor_Supervisor::readCmdline(pid);
    if (argv0.empty()) return false;
    const std::size_t slash = argv0.rfind('/');
    const std::string base = slash == std::string::npos ? argv0 : argv0.substr(slash + 1U);
    return base == "pf_Conductor";
}

} // namespace

pf_JsonValue pf_Conductor_Supervisor::sweepStalePidFiles(const std::string& runRoot)
{
    pf_JsonValue::Array removed;
    pf_JsonValue::Array kept;
    pf_JsonValue::Array survivors;
    // The channels this sweep ended, and the ones it refused.
    pf_JsonValue::Array channelsEnded;
    pf_JsonValue::Array channelIdentityMismatch;

    std::error_code ec;
    if (!runRoot.empty() && fs::exists(runRoot, ec))
    {
        for (const fs::directory_entry& entry :
             fs::recursive_directory_iterator(runRoot, fs::directory_options::skip_permission_denied, ec))
        {
            if (!entry.is_regular_file(ec)) continue;
            if (entry.path().extension() != ".pid") continue;
            // `<instance>.pfl.pid` is pf_Launch's own record of a
            // service it parents on this host (the `launch` provider); the
            // conductor's record of that process is `<instance>.pid` beside it.
            const std::string name = entry.path().filename().string();
            if (name.size() > 8U && name.compare(name.size() - 8U, 8U, ".pfl.pid") == 0) continue;

            pf_JsonValue record;
            if (!pf_Json::readFile(entry.path().string(), record) || !record.isObject()) continue;

            std::int64_t pid = 0;
            std::string ticksText;
            std::string cmdline;
            if (const pf_JsonValue* value = record.find("pid")) value->tryGetInt64(pid);
            if (const pf_JsonValue* value = record.find("startTicks")) value->tryGetString(ticksText);
            if (const pf_JsonValue* value = record.find("cmdline")) value->tryGetString(cmdline);

            pf_JsonValue::Object row;
            row.emplace("pidFile", pf_JsonValue(entry.path().string()));
            row.emplace("pid", pf_JsonValue(pid));

            // A CHANNEL'S RECORD.  The service lives on
            // its host under pf_Launch; its launcher is asked (`--probe`, over
            // ssh for an ssh host).  Alive: REPORTED as a survivor and kept,
            // signalled 0 -- and not adopted into a new deployment;
            // exited or gone: the record is removed; a host that does not
            // answer: the record is kept and said.
            pf_Child::Record channel;
            if (pf_Child::Record::fromJson(record, channel) &&
                (channel.provider == "launch" || channel.provider == "ssh"))
            {
                // THE SWEEP'S ONE SIGNAL,
                // before the remote probe. The conductor that owned this channel is
                // GONE -- the pid its deploy id carries is dead, or is not a
                // pf_Conductor by its argv0 -- and the CHANNEL pid of the record (this
                // host's own ssh client or launcher, the dead conductor's child) still
                // passes the three-part identity check: it is ended, SIGTERM, two
                // seconds, SIGKILL, and reported under channelsEnded; the launcher on
                // the service's host then logs `channel lost` and keeps the service
                // (keep), which the probe below reports under remoteSurvivors.
                // A channel pid reused by another program (the check fails) is untouched
                // and reported under channelIdentityMismatch. A service's pid is never
                // signalled here; a live conductor's channels are never touched.
                const pid_t ownerPid = conductorPidOfDeployId(channel.deployId);
                if (!isLiveConductor(ownerPid) && channel.channelPid > 0)
                {
                    pf_JsonValue::Object ended;
                    ended.emplace("pid", pf_JsonValue(static_cast<std::int64_t>(channel.channelPid)));
                    ended.emplace("instance", pf_JsonValue(channel.instance));
                    ended.emplace("host", pf_JsonValue(channel.host));
                    ended.emplace("conductorPid", pf_JsonValue(static_cast<std::int64_t>(ownerPid)));
                    const std::string liveCmdline = readCmdline(channel.channelPid);
                    if (liveCmdline.empty())
                    {
                        // Gone already: nothing to end, nothing to report but the probe's.
                    }
                    else if (identityMatches(channel.channelPid, channel.channelStartTicks, channel.cmdline))
                    {
                        ::kill(channel.channelPid, SIGTERM);
                        bool gone = false;
                        for (int waited = 0; waited < 20 && !gone; ++waited)
                        {
                            std::this_thread::sleep_for(std::chrono::milliseconds(100));
                            gone = !identityMatches(channel.channelPid, channel.channelStartTicks, channel.cmdline);
                        }
                        if (!gone) ::kill(channel.channelPid, SIGKILL);
                        ended.emplace("signal", pf_JsonValue(std::string(gone ? "SIGTERM" : "SIGKILL")));
                        // The record, beside the report's entry (pf_Error.h ConductorChannelEnded).
                        {
                            std::ostringstream pf_record;
                            pf_record.copyfmt(std::cerr);
                            pf_record << "pf_Conductor: channel ended code=" << pf_ErrorCodes::ConductorChannelEnded
                                      << " pid=" << channel.channelPid << " instance=" << channel.instance
                                      << " host=" << channel.host << " signal=" << (gone ? "SIGTERM" : "SIGKILL")
                                      << " conductor_pid=" << ownerPid << " utc=" << nowUtc() << "\n";
                            std::cerr << pf_record.str();
                        }
                        channelsEnded.emplace_back(pf_JsonValue(std::move(ended)));
                    }
                    else
                    {
                        ended.emplace("liveCmdline", pf_JsonValue(liveCmdline));
                        ended.emplace(
                            "reason",
                            pf_JsonValue(std::string("the channel pid is alive but is not this record's process (its argv0 "
                                                     "or start time differs); untouched")));
                        channelIdentityMismatch.emplace_back(pf_JsonValue(std::move(ended)));
                    }
                }

                std::string output;
                int exitCode = -1;
                runCapture(
                    channelCommand(channel.provider, channel.launcher, channel.sshTarget, channel.envScript,
                                   {"--probe", channel.remoteRunDir}),
                    30, output, exitCode);
                const std::string verdict = trimmedCopy(output.substr(0, output.find('\n')));
                row.emplace("host", pf_JsonValue(channel.host));
                row.emplace("provider", pf_JsonValue(channel.provider));
                row.emplace("instance", pf_JsonValue(channel.instance));
                row.emplace("remotePid", pf_JsonValue(static_cast<std::int64_t>(channel.remotePid)));
                row.emplace("remoteRunDir", pf_JsonValue(channel.remoteRunDir));
                row.emplace("deployId", pf_JsonValue(channel.deployId));
                row.emplace("probe", pf_JsonValue(verdict));
                row.emplace("probeExit", pf_JsonValue(static_cast<std::int64_t>(exitCode)));
                if (exitCode == 0 && verdict.rfind("alive", 0) == 0)
                {
                    const std::string hint =
                        channel.provider == "ssh"
                            ? "ssh " + channel.sshTarget + " bash -c 'source " + channel.envScript +
                                  " && exec " + channel.launcher + " --drain " + channel.remoteRunDir + "'"
                            : channel.launcher + " --drain " + channel.remoteRunDir;
                    row.emplace(
                        "reason",
                        pf_JsonValue("the service is alive on " + channel.host +
                                     " under pf_Launch; this conductor does not own it and left it "
                                     "untouched (its adoption is row 22's); drain by hand: " + hint));
                    pf_JsonValue::Object survivor;
                    survivor.emplace("host", pf_JsonValue(channel.host));
                    survivor.emplace("instance", pf_JsonValue(channel.instance));
                    survivor.emplace("remotePid", pf_JsonValue(static_cast<std::int64_t>(channel.remotePid)));
                    survivor.emplace("remoteRunDir", pf_JsonValue(channel.remoteRunDir));
                    survivor.emplace("deployId", pf_JsonValue(channel.deployId));
                    survivor.emplace("provider", pf_JsonValue(channel.provider));
                    survivor.emplace("pidFile", pf_JsonValue(entry.path().string()));
                    survivors.emplace_back(pf_JsonValue(std::move(survivor)));
                    kept.emplace_back(pf_JsonValue(std::move(row)));
                }
                else if (exitCode == 0 || exitCode == 3)
                {
                    std::error_code removeError;
                    fs::remove(entry.path(), removeError);
                    row.emplace(
                        "reason",
                        pf_JsonValue("the launcher on " + channel.host + " reports `" + verdict +
                                     "`; the STALE FILE was removed and NOTHING was signalled"));
                    removed.emplace_back(pf_JsonValue(std::move(row)));
                }
                else
                {
                    row.emplace(
                        "reason",
                        pf_JsonValue("unreachable: the probe of " + channel.host + " did not answer (exit " +
                                     std::to_string(exitCode) + "); the record is kept and nothing was signalled"));
                    kept.emplace_back(pf_JsonValue(std::move(row)));
                }
                continue;
            }

            const unsigned long long ticks = std::strtoull(ticksText.c_str(), nullptr, 10);
            const bool alive =
                identityMatches(static_cast<pid_t>(pid), ticks, cmdline);

            if (alive)
            {
                // A LIVE DEPLOYMENT THIS CONDUCTOR DID NOT START.  It is left
                // exactly where it is, and it is certainly not signalled:
                // sweeping is about removing dead RECORDS, never about killing
                // processes.
                row.emplace(
                    "reason",
                    pf_JsonValue(std::string(
                        "the process is alive and still passes the identity check; this "
                        "conductor does not own it and left it untouched")));
                kept.emplace_back(pf_JsonValue(std::move(row)));
            }
            else
            {
                std::error_code removeError;
                fs::remove(entry.path(), removeError);
                row.emplace(
                    "reason",
                    pf_JsonValue(std::string("no process matches this record; the STALE FILE was "
                                             "removed and NOTHING was signalled")));
                removed.emplace_back(pf_JsonValue(std::move(row)));
            }
        }
    }

    pf_JsonValue::Object document;
    document.emplace("runRoot", pf_JsonValue(runRoot));
    document.emplace("removed", pf_JsonValue(std::move(removed)));
    document.emplace("kept", pf_JsonValue(std::move(kept)));
    // The one signal the sweep sends -- a dead conductor's own
    // channels, after the identity check; the count says how many.
    document.emplace("signalled", pf_JsonValue(static_cast<std::int64_t>(channelsEnded.size())));
    if (!channelsEnded.empty()) document.emplace("channelsEnded", pf_JsonValue(std::move(channelsEnded)));
    if (!channelIdentityMismatch.empty())
    {
        document.emplace("channelIdentityMismatch", pf_JsonValue(std::move(channelIdentityMismatch)));
    }
    // Only where there is one, so a `local` conductor's report carries no remoteSurvivors.
    if (!survivors.empty()) document.emplace("remoteSurvivors", pf_JsonValue(std::move(survivors)));
    return pf_JsonValue(std::move(document));
}

//---------------------------------------------------------------------------
// The launch and ssh providers
//---------------------------------------------------------------------------

bool pf_Conductor_Supervisor::checkBuildStamps(
    const std::vector<pf_DeployAction>& resolved, std::string& error)
{
    if (m_Options.buildStamp.empty()) return true;
    std::vector<std::string> checked;
    for (const pf_DeployAction& action : resolved)
    {
        if (action.action != pf_DeployActionKind::Spawn) continue;
        if (action.provider != "launch" && action.provider != "ssh") continue;
        if (std::find(checked.begin(), checked.end(), action.host) != checked.end()) continue;
        checked.push_back(action.host);

        std::string output;
        int exitCode = -1;
        runCapture(
            channelCommand(action.provider, action.launcher, action.sshTarget, action.envScript, {"--version"}),
            30, output, exitCode);
        std::string line;
        const bool answered = exitCode == 0 && lastLineFrom(output, 0U, "pf_Launch ", line);
        if (!answered)
        {
            error = "host " + action.host + ": `" + action.launcher + " --version` did not answer (exit " +
                    std::to_string(exitCode) + "): " + trimmedCopy(output);
            return false;
        }
        const std::string commit = trimmedCopy(line.substr(std::string("pf_Launch ").size()));
        if (commit != m_Options.buildStamp)
        {
            error = "host " + action.host + " runs commit " + commit + "; this conductor is " +
                    m_Options.buildStamp;
            return false;
        }
    }
    return true;
}

bool pf_Conductor_Supervisor::forkChannel(
    const std::vector<std::string>& argv, pf_SupervisedProcess& process, std::string& error)
{
    int pipeFds[2] = {-1, -1};
    if (::pipe(pipeFds) != 0)
    {
        error = std::string("could not create the channel's stdin pipe for ") + process.instance + ": " +
                std::strerror(errno);
        return false;
    }
    // The channel's stdout IS <instance>.log (the service's stream, relayed)
    // and its stderr IS <instance>.launch.log (the protocol lines), both
    // appended, so awaitBanner, the Register's gate, `pf logs` and the router
    // read the same files a local service writes.
    const int out = ::open(process.logPath.c_str(), O_WRONLY | O_CREAT | O_APPEND, S_IRUSR | S_IWUSR);
    const int err = ::open(process.launchLogPath.c_str(), O_WRONLY | O_CREAT | O_APPEND, S_IRUSR | S_IWUSR);
    if (out < 0 || err < 0)
    {
        if (out >= 0) ::close(out);
        if (err >= 0) ::close(err);
        ::close(pipeFds[0]);
        ::close(pipeFds[1]);
        error = "could not open the channel's logs for " + process.instance + ": " + std::strerror(errno);
        return false;
    }
    const pid_t pid = ::fork();
    if (pid < 0)
    {
        ::close(out);
        ::close(err);
        ::close(pipeFds[0]);
        ::close(pipeFds[1]);
        error = std::string("fork failed for the channel of ") + process.instance + ": " + std::strerror(errno);
        return false;
    }
    if (pid == 0)
    {
        ::close(pipeFds[1]);
        ::dup2(pipeFds[0], STDIN_FILENO);
        ::dup2(out, STDOUT_FILENO);
        ::dup2(err, STDERR_FILENO);
        for (const int fd : {pipeFds[0], out, err})
        {
            if (fd > STDERR_FILENO) ::close(fd);
        }
        std::vector<std::string> storage = argv;
        std::vector<char*> args;
        for (std::string& value : storage) args.push_back(value.data());
        args.push_back(nullptr);
        ::execvp(args[0], args.data());
        ::_exit(127);
    }
    ::close(pipeFds[0]);
    ::close(out);
    ::close(err);
    if (process.stdinWriteFd >= 0) ::close(process.stdinWriteFd);
    process.stdinWriteFd = pipeFds[1];
    process.pid = pid;
    process.startTicks = pf_Child::readStartTicks(pid);
    process.cmdline = argv.front();
    pf_Child::awaitCmdline(pid, argv.front(), 5000);
    return true;
}

bool pf_Conductor_Supervisor::spawnThroughLauncher(
    const pf_DeployAction& action, std::string& error, const std::string& lifeSuffix)
{
    pf_SupervisedProcess process;
    process.instance = action.instance;
    process.serviceRole = action.serviceRole;
    process.binding = action.binding;
    process.binary = action.binary;
    process.provider = action.provider;
    process.host = action.host;
    process.address = action.address;
    process.sshTarget = action.sshTarget;
    process.envScript = action.envScript;
    process.launcher = action.launcher;
    // A restart's life gets a FRESH remote run directory,
    // `<remoteRunDir>.<n>`, and its own launch log beside the old one.
    process.remoteRunDir = action.remoteRunDir + lifeSuffix;
    process.onLoss = m_OnChannelLoss.empty() ? "keep" : m_OnChannelLoss;
    // The private copy is pf_Launch's, on its host; the id a pool spawn
    // registers with is read from the conductor's OWN staged directory, and a
    // document-named child's is its action's own (awaitRegistration).
    process.workingDirectory = process.remoteRunDir;
    process.idDirectory = action.stagedDir;
    process.logPath = (fs::path(m_DeployDirectory) / (action.instance + ".log")).string();
    process.launchLogPath = (fs::path(m_DeployDirectory) / (action.instance + lifeSuffix + ".launch.log")).string();
    process.pidFilePath = (fs::path(m_DeployDirectory) / (action.instance + ".pid")).string();
    process.owned = true;
    process.startedUtc = nowUtc();
    process.channelState = "starting";
    process.launchLogScanFrom = fileSizeOf(process.launchLogPath);

    std::vector<std::string> launcherArgs = {
        "--spawn", "--instance", action.instance, "--deploy", m_DeployId,
        "--stage-from", action.remoteStagedDir, "--into", process.remoteRunDir,
        "--domain", std::to_string(action.domain),
        "--on-loss", process.onLoss, "--grace", std::to_string(m_Options.terminateGraceSeconds)};
    if (!action.address.empty())
    {
        launcherArgs.push_back("--advertise");
        launcherArgs.push_back(action.address);
    }
    if (!action.serviceRole.empty())
    {
        launcherArgs.push_back("--role");
        launcherArgs.push_back(action.serviceRole);
    }
    // A document-named child: pf_Launch gives its copy the document's id,
    // through the same recipe the local provider runs.
    if (action.stageServiceId != 0U)
    {
        launcherArgs.push_back("--stage-id");
        launcherArgs.push_back(std::to_string(action.stageServiceId));
    }
    // The placement's env map, `--env NAME=VALUE` per entry --
    // pf_Launch sets each in the CHILD's environment at the fork, never in its
    // own (the plan refused a value the remote shell would split).
    for (const std::pair<std::string, std::string>& pair : action.env)
    {
        launcherArgs.push_back("--env");
        launcherArgs.push_back(pair.first + "=" + pair.second);
    }
    launcherArgs.push_back("--");
    launcherArgs.push_back(action.binary);
    launcherArgs.insert(launcherArgs.end(), action.args.begin(), action.args.end());

    const std::vector<std::string> argv =
        channelCommand(action.provider, action.launcher, action.sshTarget, action.envScript, launcherArgs);
    if (!forkChannel(argv, process, error)) return false;
    process.status = pf_SupervisedStatus::Spawning;
    m_Processes.push_back(process);

    pf_SupervisedProcess& tracked = m_Processes.back();
    if (!awaitStarted(tracked, action.bannerDeadlineSeconds > 0 ? action.bannerDeadlineSeconds : 30))
    {
        writePidFile(tracked);
        error = tracked.failure;
        return false;
    }
    writePidFile(tracked);
    if (action.binary == "pf_RegService") m_RegisterLogPath = tracked.logPath;
    return true;
}

bool pf_Conductor_Supervisor::awaitStarted(pf_SupervisedProcess& process, int deadlineSeconds)
{
    for (int waited = 0; waited < deadlineSeconds * 10; ++waited)
    {
        const std::string text = readWholeFile(process.launchLogPath);
        std::string line;
        if (lastLineFrom(text, process.launchLogScanFrom, "started pid=", line))
        {
            process.remotePid = static_cast<pid_t>(std::atol(lineField(line, "pid").c_str()));
            process.remoteStartTicks = std::strtoull(lineField(line, "ticks").c_str(), nullptr, 10);
            process.remoteCmdline = lineField(line, "cmdline");
            process.remoteHost = lineField(line, "host");
            process.remoteStartedUtcHost = lineField(line, "utc");
            process.channelState = "attached";
            return true;
        }
        pf_Child::ExitStatus status;
        if (pf_Child::reap(process.pid, status))
        {
            process.status = pf_SupervisedStatus::Exited;
            process.channelState = "exited";
            process.hasExitCode = false;
            process.finishedUtc = nowUtc();
            process.failure = process.instance + " (" + process.binary + ") on " + process.host +
                              ": the channel exited " + std::to_string(status.exitCode) +
                              " before pf_Launch reported started; its launch log ends: " +
                              lastLinesOf(text, 3);
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    process.failure = process.instance + " (" + process.binary + ") on " + process.host +
                      ": pf_Launch did not report started within " + std::to_string(deadlineSeconds) + "s";
    return false;
}

bool pf_Conductor_Supervisor::readLaunchLogExit(pf_SupervisedProcess& process)
{
    const std::string text = readWholeFile(process.launchLogPath);
    std::string line;
    if (lastLineFrom(text, process.launchLogScanFrom, "exited code=", line))
    {
        process.hasExitCode = true;
        process.exitCode = std::atoi(lineField(line, "code").c_str());
        const std::string signal = lineField(line, "signal");
        process.terminatingSignal = signal.empty() ? 0 : std::atoi(signal.c_str());
        process.remoteKilled = lineField(line, "killed") == "1";
        const std::string drainedBy = lineField(line, "drainedBy");
        process.drainedBy = drainedBy.empty() ? "none" : drainedBy;
        if (process.remoteKilled) process.readinessNote = "SIGKILL was required at drain (remote)";
        return true;
    }
    if (lastLineFrom(text, process.launchLogScanFrom, "gone", line))
    {
        process.hasExitCode = false;
        process.drainedBy = "none";
        process.failure = process.instance + " on " + process.host +
                          ": pf_Launch's record is gone (no socket and no record at " + process.remoteRunDir + ")";
        return true;
    }
    return false;
}

void pf_Conductor_Supervisor::channelLost(pf_SupervisedProcess& process)
{
    if (process.stdinWriteFd >= 0)
    {
        ::close(process.stdinWriteFd);
        process.stdinWriteFd = -1;
    }
    // THE LINE on the conductor's stderr, and the row's UTC.
    // The first loss says so; a re-attach attempt whose client died says what
    // the client's last line is (the launch log, from the attempt's offset).
    const std::string utc = nowUtc();
    // The first attempt a second after the loss; later ones on the backoff
    // beginReattach() set when it forked the attempt that just failed.
    if (process.reattachAttempt == 0)
    {
        process.channelLostUtc = utc;
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cerr);
            pf_record << "pf_Conductor: channel lost instance=" << process.instance
                      << " host=" << process.host << " utc=" << utc << "\n";
            std::cerr << pf_record.str();
        }
        process.nextReattachAt = pf_RawClock::now() + std::chrono::seconds(1);
    }
    else
    {
        std::string last;
        if (!lastLineFrom(readWholeFile(process.launchLogPath), process.launchLogScanFrom, "", last)
            || last.empty())
        {
            last = "no line";
        }
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cerr);
            pf_record << "pf_Conductor: reattach attempt=" << process.reattachAttempt
                      << " instance=" << process.instance << " utc=" << utc
                      << " result=" << last << "\n";
            std::cerr << pf_record.str();
        }
    }
    process.channelState = "lost";
}

void pf_Conductor_Supervisor::beginReattach(pf_SupervisedProcess& process)
{
    process.reattachAttempt += 1;
    process.lastAttemptUtc = nowUtc();
    const int attempt = process.reattachAttempt;
    const int nextDelaySeconds = attempt >= 5 ? 30 : (2 << (attempt - 1));
    process.nextReattachAt = pf_RawClock::now() + std::chrono::seconds(nextDelaySeconds);
    process.launchLogScanFrom = fileSizeOf(process.launchLogPath);

    std::vector<std::string> launcherArgs;
    if (process.onLoss == "drain")
    {
        // The wrapper drains on its host; a probe reads its exit from the record.
        launcherArgs = {"--probe", process.remoteRunDir};
    }
    else
    {
        // The local log's size is the offset: the attach replays what the lost
        // channel did not deliver, so the local log stays byte for byte the
        // remote one.
        launcherArgs = {"--attach", process.remoteRunDir, "--from", std::to_string(fileSizeOf(process.logPath))};
    }
    const std::vector<std::string> argv =
        channelCommand(process.provider, process.launcher, process.sshTarget, process.envScript, launcherArgs);
    std::string error;
    const std::string stream = process.logPath;
    if (process.onLoss == "drain")
    {
        // A probe's verdict is a protocol line: into the launch log, not the stream.
        pf_SupervisedProcess probe = process;
        probe.logPath = process.launchLogPath;
        if (!forkChannel(argv, probe, error))
        {
            process.channelState = "lost";
            return;
        }
        process.pid = probe.pid;
        process.startTicks = probe.startTicks;
        process.cmdline = probe.cmdline;
        process.stdinWriteFd = probe.stdinWriteFd;
    }
    else if (!forkChannel(argv, process, error))
    {
        process.channelState = "lost";
        return;
    }
    process.channelState = "reattaching " + std::to_string(attempt);
}

bool pf_Conductor_Supervisor::reattachSynchronously(pf_SupervisedProcess& process, int tries)
{
    for (int attempt = 0; attempt < tries; ++attempt)
    {
        if (process.status == pf_SupervisedStatus::Exited) return false;
        beginReattach(process);
        for (int waited = 0; waited < 15; ++waited)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            tick();
            if (process.channelState == "attached") return true;
            if (process.status == pf_SupervisedStatus::Exited) return false;
        }
        if (attempt + 1 < tries) std::this_thread::sleep_for(std::chrono::seconds(1));
    }
    return process.channelState == "attached";
}

std::string pf_Conductor_Supervisor::probeRemote(const pf_SupervisedProcess& process) const
{
    std::string output;
    int exitCode = -1;
    runCapture(
        channelCommand(process.provider, process.launcher, process.sshTarget, process.envScript,
                       {"--probe", process.remoteRunDir}),
        30, output, exitCode);
    const std::string verdict = trimmedCopy(output.substr(0, output.find('\n')));
    return verdict.empty() ? "the probe did not answer (exit " + std::to_string(exitCode) + ")" : verdict;
}

void pf_Conductor_Supervisor::tick()
{
    reap();
    const auto now = pf_RawClock::now();
    for (pf_SupervisedProcess& process : m_Processes)
    {
        if (!process.owned || !process.isChannel()) continue;
        if (process.status == pf_SupervisedStatus::Exited) continue;

        if (process.channelState.rfind("reattaching", 0) == 0)
        {
            const std::string text = readWholeFile(process.launchLogPath);
            std::string line;
            if (lastLineFrom(text, process.launchLogScanFrom, "attached pid=", line))
            {
                // The attempt's result, on the conductor's stderr.
                {
                    std::ostringstream pf_record;
                    pf_record.copyfmt(std::cerr);
                    pf_record << "pf_Conductor: reattach attempt=" << process.reattachAttempt
                              << " instance=" << process.instance << " utc=" << nowUtc()
                              << " result=attached\n";
                    std::cerr << pf_record.str();
                }
                process.channelState = "attached";
                process.reattachCount += 1;
                process.reattachAttempt = 0;
                const std::string pid = lineField(line, "pid");
                if (!pid.empty()) process.remotePid = static_cast<pid_t>(std::atol(pid.c_str()));
                const std::string ticks = lineField(line, "ticks");
                if (!ticks.empty()) process.remoteStartTicks = std::strtoull(ticks.c_str(), nullptr, 10);
                const std::string cmdline = lineField(line, "cmdline");
                if (!cmdline.empty()) process.remoteCmdline = cmdline;
                writePidFile(process);
            }
        }
        if (process.channelState == "lost" && now >= process.nextReattachAt)
        {
            beginReattach(process);
        }
    }
}
