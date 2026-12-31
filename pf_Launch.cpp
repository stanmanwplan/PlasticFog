//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_Launch -- THE LAUNCHER: the parent of ONE PlasticFog service on its host.
//
// The conductor runs on one host and holds no DDS participant. A service on
// another host is started over one plain ssh client whose remote command is
// this binary; a service on the conductor's own host under the `launch`
// provider is started by forking this binary directly. Either way pf_Launch
// is the service's PARENT on its host: it stages the private copy, holds the
// stdin FIFO, forks and execs the service through stdbuf, relays its stream
// into one file, signals ONLY the pid its own fork returned, and answers a
// four-word protocol on a channel -- its stdin and stdout at launch, an
// `--attach` client's socket later. A lost channel does not end the service
// unless the deployment said so.
//
//   pf_Launch --spawn --instance <i> --deploy <id> --stage-from <dir> --into <runDir>
//             --domain <n> [--advertise <address>] [--on-loss keep|drain] [--grace <s>]
//             [--role <serviceRole>] [--stage-id <n>] -- <binary> [<argument> ...]
//
//     stages <dir> under <runDir> (pf_Conductor_Child::stageDirectory:
//     pf_Domain_Id.ini, pf_transport.ini in THE FORM when --advertise is
//     given, and the copy's pf_Subprob_Service_Id.ini rewritten to <n> when
//     --stage-id is given -- a document-named subproblem's id; refused beside a
//     master --role, before any copy), makes <runDir>/stdin.fifo and holds it
//     open read-write, forks <runDir>/<binary> <arguments> through stdbuf
//     -oL -eL with stdin on the
//     FIFO and stdout+stderr into one pipe, and relays that pipe BYTE FOR BYTE
//     into <runDir>.pfl.log -- the one source of the stream. A BRIDGE (the
//     launch channel, or an attach client) receives the stream by tailing that
//     file from an offset, so replay and live are one reader and nothing is
//     duplicated or lost. Its protocol lines go to the bridge's error side:
//       started pid=<n> ticks=<n> cmdline=<argv0> host=<hostname> utc=<host time>
//     once the cmdline has settled; it writes <runDir>.pfl.pid (the record:
//     pid, startTicks, cmdline, host, wrapperPid, wrapperStartTicks,
//     startedUtcHost, deployId, instance, onLoss, socket) and listens on
//     <runDir>.pfl.sock (AF_UNIX, mode 0600; a path over 107 bytes is refused
//     with its byte count). The `.pfl.` infix keeps these files apart from the
//     conductor's <instance>.log, .launch.log and .pid on one host.
//
//     The bridge's lines, on its input:
//       status        -> alive pid=<n> ticks=<n> cmdline=<argv0>
//                        | exited code=<n> [signal=<n>] [killed=1] drainedBy=<x>
//       term          -> SIGTERM, the token "1\n" into the FIFO, --grace seconds
//                        (default 10), then SIGKILL and killed=1; then exited,
//                        the socket and the FIFO removed, the record rewritten
//                        with the exit, pf_Launch exits 0
//       kill          -> SIGKILL and the same, drainedBy=kill
//       from <offset> -> attached pid=<n> ticks=<n> cmdline=<argv0> host=<h>
//                        since=<startedUtcHost> replayFrom=<offset>, then the
//                        stream from that offset
//       anything else -> unknown <line>
//
//     THE CHANNEL'S LOSS (EOF on the bridge's input, or a write to it failing):
//       --on-loss drain  SIGTERM, the token, the grace, SIGKILL;
//                        `eof_drain pid=<n> code=<n> after_ms=<n> utc=<h>` into
//                        <runDir>.pfl.launch.log; the record drainedBy=eof; exit 0
//       --on-loss keep   `channel lost utc=<h>` into the launch log, the bridge
//                        dropped, the child UNTOUCHED, the loop goes on: the
//                        stream into the file, the socket accepting the next
//                        bridge. A child that exits while no bridge is attached:
//                        `exited ...` into the launch log and the record, the
//                        socket removed, exit 0.
//
//   pf_Launch --attach <runDir> [--from <offset>]
//     connects to <runDir>.pfl.sock, sends `from <offset>` (0 when absent),
//     bridges its own stdin to the socket and the socket's stream to its stdout,
//     the protocol lines to its stderr. Over the socket the two are framed
//     (one type byte, a four-byte length, the bytes: 'O' the stream, 'E' a
//     protocol line) -- a private wire between two copies of this binary; the
//     ssh channel itself carries two plain streams. Exit 0 when the bridge ends
//     by `exited`, 2 when the socket closed otherwise (the launcher died),
//     3 when the socket is absent (`gone`, or `exited code=<n> drainedBy=<x>`
//     from the record, on stderr).
//
//   pf_Launch --probe <runDir>
//     alive pid=<n> ticks=<n> cmdline=<argv0> (the socket answered status) |
//     exited code=<n> drainedBy=<x> (from the record) | gone (no record);
//     exit 0 | 0 | 3.
//
//   pf_Launch --drain <runDir>
//     attaches, sends term, waits for exited, prints it on stdout, exits 0;
//     gone / exited -> prints that, exits 3. The operator's tool, and the way a
//     service that survived its conductor (onChannelLoss keep) is ended by
//     hand; no later deployment adopts it.
//
//   pf_Launch --version      pf_Launch <commit>
//
// NEVER a signal to a pid this process did not fork; never OpenDDS's
// default-address option (THE FORM is the transport file);
// no DDS, no ORB: pf_Conductor_Child, pf_Json, std and POSIX.

#include "pf_Clock.h"
#include "pf_BuildStamp.h"
#include "pf_Conductor_Child.h"
#include "pf_Json.h"

#include <sstream>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/un.h>
#include <unistd.h>

namespace fs = std::filesystem;

namespace
{

constexpr std::size_t kSocketPathLimit = 107U;
constexpr int kDefaultGraceSeconds = 10;
constexpr int kPollMillis = 200;
constexpr std::size_t pf_MaxLaunchFrameBytes = 16U * 1024U * 1024U;

enum class Mode
{
    None,
    Spawn,
    Attach,
    Probe,
    Drain,
    Version,
    Help
};

struct Options
{
    Mode mode = Mode::None;
    std::string instance;
    std::string deployId;
    std::string stageFrom;
    std::string into;
    int domain = 0;
    std::string advertise;
    std::string onLoss = "keep";
    int graceSeconds = kDefaultGraceSeconds;
    std::string role;
    /** `--stage-id N`: the document's id the staged subproblem copy is given; 0 when absent. */
    std::uint64_t stageId = 0U;
    /** `--env NAME=VALUE`, repeatable; set in the CHILD at the fork, never here. */
    std::vector<std::pair<std::string, std::string>> env;
    std::vector<std::string> command;
    std::string runDir;
    std::size_t fromOffset = 0U;
    std::string error;
};

void printUsage(std::ostream& out)
{
    out << "Usage:\n"
        << "  pf_Launch --spawn --instance I --deploy ID --stage-from DIR --into RUNDIR --domain N\n"
        << "            [--advertise ADDRESS] [--on-loss keep|drain] [--grace SEC] [--role ROLE]\n"
        << "            [--stage-id N]           (the staged subproblem copy's id, rewritten to N)\n"
        << "            [--env NAME=VALUE ...]   (set in the service's environment only)\n"
        << "            -- BINARY [ARGUMENT ...]\n"
        << "  pf_Launch --attach RUNDIR [--from OFFSET]\n"
        << "  pf_Launch --probe RUNDIR\n"
        << "  pf_Launch --drain RUNDIR\n"
        << "  pf_Launch --version | --help\n"
        << "\n"
        << "The parent of one PlasticFog service on its host: it stages the private copy,\n"
        << "holds the stdin FIFO, forks the service through stdbuf, relays its stream into\n"
        << "RUNDIR.pfl.log, answers status | term | kill | from OFFSET on its channel, and\n"
        << "signals only the pid its own fork returned. See pf_Launch.cpp's header.\n";
}

bool parseOptions(int argc, char* argv[], Options& options)
{
    for (int i = 1; i < argc; ++i)
    {
        const std::string argument = argv[i];
        const auto next = [&](std::string& target) -> bool {
            if (i + 1 >= argc)
            {
                options.error = argument + " needs a value";
                return false;
            }
            target = argv[++i];
            return true;
        };
        if (argument == "--")
        {
            for (int j = i + 1; j < argc; ++j) options.command.emplace_back(argv[j]);
            break;
        }
        if (argument == "--spawn") { options.mode = Mode::Spawn; }
        else if (argument == "--attach") { options.mode = Mode::Attach; if (!next(options.runDir)) return false; }
        else if (argument == "--probe") { options.mode = Mode::Probe; if (!next(options.runDir)) return false; }
        else if (argument == "--drain") { options.mode = Mode::Drain; if (!next(options.runDir)) return false; }
        else if (argument == "--version") { options.mode = Mode::Version; }
        else if (argument == "--help" || argument == "-h") { options.mode = Mode::Help; }
        else if (argument == "--instance") { if (!next(options.instance)) return false; }
        else if (argument == "--deploy") { if (!next(options.deployId)) return false; }
        else if (argument == "--stage-from") { if (!next(options.stageFrom)) return false; }
        else if (argument == "--into") { if (!next(options.into)) return false; }
        else if (argument == "--advertise") { if (!next(options.advertise)) return false; }
        else if (argument == "--on-loss") { if (!next(options.onLoss)) return false; }
        else if (argument == "--role") { if (!next(options.role)) return false; }
        else if (argument == "--stage-id")
        {
            // A document's service id: a positive decimal, nothing else.
            std::string text;
            if (!next(text)) return false;
            errno = 0;
            const unsigned long long value = std::strtoull(text.c_str(), nullptr, 10);
            if (text.empty() || text.find_first_not_of("0123456789") != std::string::npos || errno == ERANGE ||
                value == 0ULL)
            {
                options.error = "--stage-id needs a positive service id, not '" + text + "'";
                return false;
            }
            options.stageId = static_cast<std::uint64_t>(value);
        }
        else if (argument == "--env")
        {
            // NAME=VALUE for the child's environment; never this process's.
            std::string text;
            if (!next(text)) return false;
            const std::size_t equals = text.find('=');
            if (equals == std::string::npos || equals == 0U)
            {
                options.error = "--env needs NAME=VALUE, not '" + text + "'";
                return false;
            }
            options.env.emplace_back(text.substr(0, equals), text.substr(equals + 1U));
        }
        else if (argument == "--domain" || argument == "--grace" || argument == "--from")
        {
            std::string text;
            if (!next(text)) return false;
            char* end = nullptr;
            const long long value = std::strtoll(text.c_str(), &end, 10);
            if (text.empty() || end == nullptr || *end != '\0' || value < 0)
            {
                options.error = argument + " needs a non-negative number, not '" + text + "'";
                return false;
            }
            if (argument == "--domain") options.domain = static_cast<int>(value);
            else if (argument == "--grace") options.graceSeconds = static_cast<int>(value);
            else options.fromOffset = static_cast<std::size_t>(value);
        }
        else
        {
            options.error = "unknown argument '" + argument + "'";
            return false;
        }
    }
    if (options.mode == Mode::Spawn)
    {
        if (options.instance.empty() || options.deployId.empty() || options.stageFrom.empty() ||
            options.into.empty() || options.command.empty())
        {
            options.error = "--spawn needs --instance, --deploy, --stage-from, --into and a command after --";
            return false;
        }
        if (options.onLoss != "keep" && options.onLoss != "drain")
        {
            options.error = "--on-loss must be keep or drain, not '" + options.onLoss + "'";
            return false;
        }
        // --stage-id gives a SUBPROBLEM's copy the id its document names; a
        // master's identity is never rewritten, so the pair is refused here,
        // before anything is copied.
        if (options.stageId != 0U && (options.role == "priceMaster" || options.role == "resourceMaster"))
        {
            options.error = "--stage-id sets a subproblem copy's id and is refused beside the master --role " +
                            options.role;
            return false;
        }
    }
    else if (options.mode == Mode::None)
    {
        options.error = "one of --spawn, --attach, --probe, --drain, --version is needed";
        return false;
    }
    return true;
}

//---------------------------------------------------------------------------
// Bytes
//---------------------------------------------------------------------------

bool writeAll(int fd, const char* data, std::size_t size)
{
    // A NON-BLOCKING DESCRIPTOR (the bridge's) is waited on for at most two
    // seconds a call: a reader that stops reading fails the write, and this
    // process's one loop goes on.
    const auto deadline = pf_RawClock::now() + std::chrono::seconds(2);
    std::size_t sent = 0U;
    while (sent < size)
    {
        const ssize_t wrote = ::write(fd, data + sent, size - sent);
        if (wrote < 0)
        {
            if (errno == EINTR) continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK)
            {
                const long long left = std::chrono::duration_cast<std::chrono::milliseconds>(
                                           deadline - pf_RawClock::now()).count();
                if (left <= 0) return false;
                pollfd waiter{fd, POLLOUT, 0};
                (void)::poll(&waiter, 1, static_cast<int>(left));
                continue;
            }
            return false;
        }
        if (wrote == 0) return false;
        sent += static_cast<std::size_t>(wrote);
    }
    return true;
}

/** One frame of the attach socket: type, big-endian length, bytes. */
bool writeFrame(int fd, char type, const char* data, std::size_t size)
{
    if ((type != 'O' && type != 'E') || size > pf_MaxLaunchFrameBytes) return false;
    char head[5];
    head[0] = type;
    head[1] = static_cast<char>((size >> 24) & 0xffU);
    head[2] = static_cast<char>((size >> 16) & 0xffU);
    head[3] = static_cast<char>((size >> 8) & 0xffU);
    head[4] = static_cast<char>(size & 0xffU);
    if (!writeAll(fd, head, sizeof(head))) return false;
    return size == 0U || writeAll(fd, data, size);
}

std::string socketPathFor(const std::string& runDir) { return runDir + ".pfl.sock"; }
std::string logPathFor(const std::string& runDir) { return runDir + ".pfl.log"; }
std::string launchLogPathFor(const std::string& runDir) { return runDir + ".pfl.launch.log"; }
std::string recordPathFor(const std::string& runDir) { return runDir + ".pfl.pid"; }

bool fillAddress(const std::string& path, sockaddr_un& address, std::string& error)
{
    if (path.size() > kSocketPathLimit)
    {
        error = "the socket path is too long for AF_UNIX (" + std::to_string(path.size()) +
                " bytes, limit " + std::to_string(kSocketPathLimit) + "): " + path;
        return false;
    }
    std::memset(&address, 0, sizeof(address));
    address.sun_family = AF_UNIX;
    std::memcpy(address.sun_path, path.c_str(), path.size());
    return true;
}

int connectTo(const std::string& path, std::string& error)
{
    sockaddr_un address;
    if (!fillAddress(path, address, error)) return -1;
    const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0)
    {
        error = std::string("socket: ") + std::strerror(errno);
        return -1;
    }
    if (::connect(fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0)
    {
        error = std::string("connect: ") + std::strerror(errno);
        ::close(fd);
        return -1;
    }
    return fd;
}

void appendLine(const std::string& path, const std::string& line)
{
    std::ofstream out(path, std::ios::out | std::ios::app | std::ios::binary);
    out << line << "\n";
}

std::string exitLine(const pf_Child::ExitStatus& status, bool killed, const std::string& drainedBy)
{
    std::string line = "exited code=" + std::to_string(status.exitCode);
    if (status.signal != 0) line += " signal=" + std::to_string(status.signal);
    if (killed) line += " killed=1";
    line += " drainedBy=" + (drainedBy.empty() ? std::string("none") : drainedBy);
    return line;
}

std::string recordExitLine(const pf_Child::Record& record)
{
    std::string line = "exited code=" + std::to_string(record.exitCode);
    line += " drainedBy=" + (record.drainedBy.empty() ? std::string("none") : record.drainedBy);
    return line;
}

//---------------------------------------------------------------------------
// --spawn
//---------------------------------------------------------------------------

struct Bridge
{
    int in = -1;     // commands arrive here
    int out = -1;    // the stream goes here
    int err = -1;    // the protocol lines go here
    bool framed = false;
    bool attached = false;
    std::size_t offset = 0U;
    std::string inBuffer;
};

class Launcher
{
public:
    explicit Launcher(const Options& options) : m_Options(options) {}
    ~Launcher()
    {
        if (pf_RunClaimFd >= 0) ::close(pf_RunClaimFd);
    }
    int run();

private:
    bool pf_claimRunDirectory(std::string& pf_Error);
    bool stageAndSpawn(std::string& error);
    bool listen(std::string& error);
    void pf_CloseSocket();
    void say(const std::string& line);
    void loseBridge(const char* why);
    void dropBridge();
    void relayChild(bool drainToEof);
    // The attached client's backlog: at most kBridgeChunksPerCycle chunks per call, so that the loop reads the client's
    // commands between them; every chunk where `all` (the stream's end).
    void flushBridge(bool all = false);
    void handleLine(const std::string& line);
    void beginDrain(const std::string& drainedBy);
    void acceptBridge();
    void finish();
    void writeRecord();

    Options m_Options;
    pf_Child::Record m_Record;
    std::string m_LogPath;
    std::string m_LaunchLogPath;
    std::string m_RecordPath;
    std::string m_SocketPath;
    std::string m_FifoPath;
    std::string m_Executable;
    std::string m_Host;

    int m_ChildOut = -1;   // the child's stdout+stderr pipe, read end
    int m_FifoFd = -1;     // the child's stdin FIFO, held read-write
    int m_LogWriteFd = -1; // <into>.pfl.log, O_APPEND
    int m_LogReadFd = -1;  // the same file, for the bridges' tailing
    int m_ListenFd = -1;
    struct stat pf_SocketIdentity{};   // the socket this launcher bound, removed only while it is still that file
    bool pf_OwnsSocket = false;
    int pf_RunClaimFd = -1;
    std::size_t m_LogSize = 0U;

    pid_t m_Child = -1;
    bool m_ChildExited = false;
    pf_Child::ExitStatus m_Exit;
    bool m_Killed = false;
    std::string m_DrainedBy;

    bool m_HaveBridge = false;
    Bridge m_Bridge;

    bool m_Draining = false;
    pf_RawClock::time_point m_DrainDeadline;
    pf_RawClock::time_point m_LossAt;
    bool m_LostWhileKeeping = false;
    // An append to the log failed (said once, in relayChild()).
    bool m_LogShort = false;
};

void Launcher::writeRecord()
{
    if (!m_Record.write(m_RecordPath))
    {
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cerr);
            pf_record << "pf_Launch: the record " << m_RecordPath << " could not be written\n";
            std::cerr << pf_record.str();
        }
    }
}

void Launcher::say(const std::string& line)
{
    // Every protocol line is kept in the launch log on this host too, so the
    // channel's loss loses no account of what happened here.
    appendLine(m_LaunchLogPath, line);
    if (!m_HaveBridge) return;
    bool ok;
    if (m_Bridge.framed) ok = writeFrame(m_Bridge.err, 'E', line.data(), line.size());
    else ok = writeAll(m_Bridge.err, (line + "\n").data(), line.size() + 1U);
    if (!ok) loseBridge("write failed");
}

void Launcher::dropBridge()
{
    if (!m_HaveBridge) return;
    if (m_Bridge.framed)
    {
        if (m_Bridge.in >= 0) ::close(m_Bridge.in);
    }
    else
    {
        // The launch channel: fds 0, 1 and 2 are parked on /dev/null so a
        // stray write can never reach a channel that is gone.
        const int devNull = ::open("/dev/null", O_RDWR);
        if (devNull >= 0)
        {
            ::dup2(devNull, STDIN_FILENO);
            ::dup2(devNull, STDOUT_FILENO);
            ::dup2(devNull, STDERR_FILENO);
            if (devNull > STDERR_FILENO) ::close(devNull);
        }
    }
    m_HaveBridge = false;
    m_Bridge = Bridge();
}

void Launcher::loseBridge(const char* why)
{
    if (!m_HaveBridge) return;
    dropBridge();
    if (m_ChildExited) return;
    if (m_Options.onLoss == "drain")
    {
        if (!m_Draining)
        {
            m_LossAt = pf_RawClock::now();
            appendLine(m_LaunchLogPath, std::string("channel lost (") + why + "), draining utc=" + pf_Child::nowUtcMillis());
            beginDrain("eof");
        }
    }
    else
    {
        m_LostWhileKeeping = true;
        appendLine(m_LaunchLogPath, std::string("channel lost utc=") + pf_Child::nowUtcMillis() + " (" + why +
                                        "); the service keeps running (onLoss keep), the socket accepts the next bridge");
    }
}

void Launcher::beginDrain(const std::string& drainedBy)
{
    if (m_Draining || m_ChildExited) return;
    m_Draining = true;
    m_DrainedBy = drainedBy;
    pf_Child::signalTerm(m_Child, m_FifoFd);
    m_DrainDeadline = pf_RawClock::now() + std::chrono::seconds(m_Options.graceSeconds);
}

bool Launcher::pf_claimRunDirectory(std::string& pf_Error)
{
    const std::string pf_ClaimPath = m_Options.into + ".pfl.lock";
    pf_RunClaimFd = ::open(pf_ClaimPath.c_str(), O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW,
                           S_IRUSR | S_IWUSR);
    if (pf_RunClaimFd < 0)
    {
        pf_Error = "could not open the launch claim " + pf_ClaimPath + ": " + std::strerror(errno);
        return false;
    }
    struct stat pf_ClaimInfo{};
    if (::fstat(pf_RunClaimFd, &pf_ClaimInfo) != 0 || !S_ISREG(pf_ClaimInfo.st_mode))
    {
        pf_Error = "the launch claim is not a readable regular file: " + pf_ClaimPath;
        return false;
    }
    if (::flock(pf_RunClaimFd, LOCK_EX | LOCK_NB) != 0)
    {
        pf_Error = "the launch directory is already owned: " + m_Options.into;
        return false;
    }
    const std::string pf_ClaimOwner = "pf.launch.owner.v1\n" + std::to_string(m_Options.deployId.size()) +
                                      ":" + m_Options.deployId + std::to_string(m_Options.instance.size()) +
                                      ":" + m_Options.instance;
    if (::fstat(pf_RunClaimFd, &pf_ClaimInfo) != 0)
    {
        pf_Error = "could not inspect the locked launch claim: " + pf_ClaimPath;
        return false;
    }
    bool pf_HasClaim = pf_ClaimInfo.st_size != 0;
    if (pf_HasClaim)
    {
        if (pf_ClaimInfo.st_size != static_cast<off_t>(pf_ClaimOwner.size()))
        {
            pf_Error = "the launch claim is malformed or belongs to another deployment or instance: " + pf_ClaimPath;
            return false;
        }
        std::string pf_PreviousOwner(pf_ClaimOwner.size(), '\0');
        std::size_t pf_Read = 0U;
        while (pf_Read < pf_PreviousOwner.size())
        {
            const ssize_t pf_Count = ::pread(pf_RunClaimFd, &pf_PreviousOwner[pf_Read],
                                             pf_PreviousOwner.size() - pf_Read, static_cast<off_t>(pf_Read));
            if (pf_Count < 0 && errno == EINTR) continue;
            if (pf_Count <= 0)
            {
                pf_Error = "could not read the launch claim whole: " + pf_ClaimPath;
                return false;
            }
            pf_Read += static_cast<std::size_t>(pf_Count);
        }
        if (pf_PreviousOwner != pf_ClaimOwner)
        {
            pf_Error = "the launch claim is malformed or belongs to another deployment or instance: " + pf_ClaimPath;
            return false;
        }
    }
    bool pf_MatchingRecord = false;
    pf_Child::Record pf_Previous;
    if (pf_Child::Record::read(m_RecordPath, pf_Previous))
    {
        if (pf_Previous.deployId != m_Options.deployId || pf_Previous.instance != m_Options.instance)
        {
            pf_Error = "the launch record belongs to another deployment or instance: " + m_RecordPath;
            return false;
        }
        pf_MatchingRecord = true;
        if (!pf_Previous.hasExit && pf_Child::identityMatches(
                pf_Previous.pid, pf_Previous.startTicks, pf_Previous.cmdline))
        {
            pf_Error = "the recorded service is still running at " + m_Options.into +
                       " (pid " + std::to_string(pf_Previous.pid) + ")";
            return false;
        }
    }
    else
    {
        struct stat pf_RecordInfo{};
        if (::lstat(m_RecordPath.c_str(), &pf_RecordInfo) == 0 || errno != ENOENT)
        {
            pf_Error = "the existing launch record could not be read: " + m_RecordPath;
            return false;
        }
    }
    if (!pf_HasClaim && !pf_MatchingRecord)
    {
        for (const std::string& pf_Path : {m_Options.into, m_LogPath, m_LaunchLogPath, m_SocketPath})
        {
            struct stat pf_Existing{};
            if (::lstat(pf_Path.c_str(), &pf_Existing) == 0 || errno != ENOENT)
            {
                pf_Error = "the launch path exists without an ownership record and was not changed: " + pf_Path;
                return false;
            }
        }
    }
    if (!pf_HasClaim)
    {
        std::size_t pf_Written = 0U;
        while (pf_Written < pf_ClaimOwner.size())
        {
            const ssize_t pf_Count = ::pwrite(pf_RunClaimFd, pf_ClaimOwner.data() + pf_Written,
                                              pf_ClaimOwner.size() - pf_Written, static_cast<off_t>(pf_Written));
            if (pf_Count < 0 && errno == EINTR) continue;
            if (pf_Count <= 0)
            {
                pf_Error = "could not write the launch claim whole: " + pf_ClaimPath;
                return false;
            }
            pf_Written += static_cast<std::size_t>(pf_Count);
        }
        if (::fsync(pf_RunClaimFd) != 0)
        {
            pf_Error = "could not persist the launch claim: " + pf_ClaimPath;
            return false;
        }
    }
    return true;
}

bool Launcher::stageAndSpawn(std::string& error)
{
    const std::string binary = m_Options.command.front();
    if (!pf_Child::stageDirectory(
            m_Options.stageFrom, m_Options.into, binary, m_Options.domain, m_Options.advertise,
            m_Options.instance, error, m_Options.stageId))
    {
        return false;
    }

    m_FifoPath = (fs::path(m_Options.into) / "stdin.fifo").string();
    ::unlink(m_FifoPath.c_str());
    if (::mkfifo(m_FifoPath.c_str(), S_IRUSR | S_IWUSR) != 0)
    {
        error = std::string("could not make ") + m_FifoPath + ": " + std::strerror(errno);
        return false;
    }
    m_FifoFd = ::open(m_FifoPath.c_str(), O_RDWR | O_CLOEXEC);
    if (m_FifoFd < 0)
    {
        error = std::string("could not open ") + m_FifoPath + ": " + std::strerror(errno);
        return false;
    }

    m_LogWriteFd = ::open(m_LogPath.c_str(), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, S_IRUSR | S_IWUSR);
    m_LogReadFd = ::open(m_LogPath.c_str(), O_RDONLY | O_CLOEXEC);
    if (m_LogWriteFd < 0 || m_LogReadFd < 0)
    {
        error = std::string("could not open ") + m_LogPath + ": " + std::strerror(errno);
        return false;
    }
    struct stat info;
    if (::fstat(m_LogWriteFd, &info) == 0) m_LogSize = static_cast<std::size_t>(info.st_size);

    int pipeFds[2] = {-1, -1};
    if (::pipe2(pipeFds, O_CLOEXEC) != 0)
    {
        error = std::string("could not make the child's pipe: ") + std::strerror(errno);
        return false;
    }

    m_Executable = (fs::path(m_Options.into) / binary).string();
    pf_Child::SpawnRequest request;
    request.workingDirectory = m_Options.into;
    request.executable = m_Executable;
    request.arguments.assign(m_Options.command.begin() + 1, m_Options.command.end());
    request.stdinFd = m_FifoFd;
    request.stdoutFd = pipeFds[1];
    request.mallocTunables = pf_Child::mallocTunables(
        binary, std::getenv("GLIBC_TUNABLES") != nullptr, std::getenv("MALLOC_ARENA_MAX") != nullptr);
    request.closeInChild = {pipeFds[0], m_LogWriteFd, m_LogReadFd};
    // `--env` reaches the child between fork and exec, never this launcher.
    request.environment = m_Options.env;

    pf_Child::SpawnResult result;
    const std::string startedUtc = pf_Child::nowUtcMillis();
    if (!pf_Child::spawn(request, result, error))
    {
        ::close(pipeFds[0]);
        ::close(pipeFds[1]);
        return false;
    }
    ::close(pipeFds[1]);
    m_ChildOut = pipeFds[0];
    m_Child = result.pid;

    m_Host = pf_Child::hostName();
    m_Record.pid = result.pid;
    m_Record.startTicks = result.startTicks;
    m_Record.cmdline = result.cmdline;
    m_Record.instance = m_Options.instance;
    m_Record.binary = binary;
    m_Record.serviceRole = m_Options.role;
    m_Record.deployId = m_Options.deployId;
    m_Record.startedUtc = startedUtc;
    m_Record.host = m_Host;
    m_Record.wrapperPid = ::getpid();
    m_Record.wrapperStartTicks = pf_Child::readStartTicks(::getpid());
    m_Record.startedUtcHost = startedUtc;
    m_Record.onLoss = m_Options.onLoss;
    m_Record.socketPath = m_SocketPath;
    writeRecord();
    return true;
}

void Launcher::pf_CloseSocket()
{
    if (m_ListenFd >= 0)
    {
        ::close(m_ListenFd);
        m_ListenFd = -1;
    }
    if (pf_OwnsSocket)
    {
        struct stat pf_current{};
        if (::lstat(m_SocketPath.c_str(), &pf_current) == 0 &&
            S_ISSOCK(pf_current.st_mode) &&
            pf_current.st_dev == pf_SocketIdentity.st_dev &&
            pf_current.st_ino == pf_SocketIdentity.st_ino)
        {
            ::unlink(m_SocketPath.c_str());
        }
        pf_OwnsSocket = false;
    }
}

bool Launcher::listen(std::string& error)
{
    sockaddr_un address;
    if (!fillAddress(m_SocketPath, address, error)) return false;
    struct stat pf_EndpointInfo{};
    if (::lstat(m_SocketPath.c_str(), &pf_EndpointInfo) == 0)
    {
        if (!S_ISSOCK(pf_EndpointInfo.st_mode))
        {
            error = "the launch endpoint is not a socket and was not removed: " + m_SocketPath;
            return false;
        }
        const int pf_ProbeFd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
        if (pf_ProbeFd < 0)
        {
            error = "could not probe the existing launch endpoint " + m_SocketPath;
            return false;
        }
        const int pf_Connected = ::connect(pf_ProbeFd, reinterpret_cast<sockaddr*>(&address), sizeof(address));
        const int pf_ConnectError = errno;
        ::close(pf_ProbeFd);
        if (pf_Connected == 0 || pf_ConnectError != ECONNREFUSED)
        {
            error = "the existing launch endpoint is live or could not be proved stale: " + m_SocketPath;
            return false;
        }
        if (::unlink(m_SocketPath.c_str()) != 0)
        {
            error = "could not remove the stale launch socket " + m_SocketPath + ": " + std::strerror(errno);
            return false;
        }
    }
    else if (errno != ENOENT)
    {
        error = "could not inspect the launch endpoint " + m_SocketPath + ": " + std::strerror(errno);
        return false;
    }
    m_ListenFd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (m_ListenFd < 0)
    {
        error = std::string("socket: ") + std::strerror(errno);
        return false;
    }
    if (::bind(m_ListenFd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0)
    {
        error = "could not bind " + m_SocketPath + ": " + std::strerror(errno);
        pf_CloseSocket();
        return false;
    }
    if (::lstat(m_SocketPath.c_str(), &pf_SocketIdentity) != 0 ||
        !S_ISSOCK(pf_SocketIdentity.st_mode))
    {
        error = "the bound launcher socket could not be identified: " + m_SocketPath;
        pf_CloseSocket();
        return false;
    }
    pf_OwnsSocket = true;
    if (::chmod(m_SocketPath.c_str(), S_IRUSR | S_IWUSR) != 0)
    {
        error = "could not set the launcher socket permissions: " + m_SocketPath;
        pf_CloseSocket();
        return false;
    }
    if (::listen(m_ListenFd, 4) != 0)
    {
        error = "could not listen on " + m_SocketPath + ": " + std::strerror(errno);
        pf_CloseSocket();
        return false;
    }
    return true;
}

void Launcher::relayChild(bool drainToEof)
{
    char buffer[65536];
    // The final drain (after the child exited) is BOUNDED: a grandchild the
    // service left behind may still hold the pipe's write end, and a plain read
    // would then wait for it rather than for the service. The drain ends at EOF,
    // or two seconds after it began -- whatever a descendant still writes, read
    // on every pass, so output that never pauses cannot hold the exit record.
    const auto deadline = pf_RawClock::now() + std::chrono::seconds(2);
    for (;;)
    {
        if (drainToEof)
        {
            if (pf_RawClock::now() >= deadline) return;
            pollfd waiter{m_ChildOut, POLLIN, 0};
            const int ready = ::poll(&waiter, 1, 200);
            if (ready < 0 && errno == EINTR) continue;
            if (ready <= 0)
            {
                if (pf_RawClock::now() >= deadline) return;
                continue;
            }
        }
        const ssize_t got = ::read(m_ChildOut, buffer, sizeof(buffer));
        if (got < 0)
        {
            if (errno == EINTR) continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK) return;
            return;
        }
        if (got == 0)
        {
            // EOF: every writer of the pipe is gone.
            ::close(m_ChildOut);
            m_ChildOut = -1;
            return;
        }
        if (m_LogWriteFd >= 0)
        {
            if (writeAll(m_LogWriteFd, buffer, static_cast<std::size_t>(got)))
            {
                m_LogSize += static_cast<std::size_t>(got);
            }
            else if (!m_LogShort)
            {
                // said once: the bytes read from the child are not in the log
                m_LogShort = true;
                {
                    std::ostringstream pf_record;
                    pf_record.copyfmt(std::cerr);
                    pf_record << "pf_Launch: the log could not be appended (" << std::strerror(errno)
                              << "); the child's output from byte " << m_LogSize << " on is not in it\n";
                    std::cerr << pf_record.str();
                }
            }
        }
        flushBridge();
        if (!drainToEof) return;
    }
}

void Launcher::flushBridge(bool all)
{
    if (!m_HaveBridge || !m_Bridge.attached) return;
    char buffer[65536];
    // A client slower than the child's output always has backlog: the loop serves its commands between bounded
    // flushes (it polls the bridge for room while backlog remains), never after the whole backlog.
    constexpr int kBridgeChunksPerCycle = 4;
    int chunks = 0;
    while (m_Bridge.offset < m_LogSize && (all || chunks++ < kBridgeChunksPerCycle))
    {
        const std::size_t want = std::min(sizeof(buffer), m_LogSize - m_Bridge.offset);
        const ssize_t got = ::pread(m_LogReadFd, buffer, want, static_cast<off_t>(m_Bridge.offset));
        if (got <= 0) return;
        bool ok;
        if (m_Bridge.framed) ok = writeFrame(m_Bridge.out, 'O', buffer, static_cast<std::size_t>(got));
        else ok = writeAll(m_Bridge.out, buffer, static_cast<std::size_t>(got));
        if (!ok)
        {
            loseBridge("stream write failed");
            return;
        }
        m_Bridge.offset += static_cast<std::size_t>(got);
    }
}

void Launcher::handleLine(const std::string& rawLine)
{
    std::string line = rawLine;
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
    if (line.empty()) return;

    if (line == "status")
    {
        if (m_ChildExited) say(exitLine(m_Exit, m_Killed, m_DrainedBy));
        else
            say("alive pid=" + std::to_string(m_Child) + " ticks=" + std::to_string(m_Record.startTicks) +
                " cmdline=" + m_Record.cmdline);
        return;
    }
    if (line == "term")
    {
        if (!m_ChildExited) beginDrain("term");
        return;
    }
    if (line == "kill")
    {
        if (!m_ChildExited)
        {
            m_Draining = true;
            m_DrainedBy = "kill";
            pf_Child::killAndReap(m_Child, m_Exit);
            m_Killed = true;
            m_ChildExited = true;
        }
        return;
    }
    if (line.rfind("from ", 0) == 0)
    {
        const std::size_t offset =
            static_cast<std::size_t>(std::strtoull(line.c_str() + 5, nullptr, 10));
        m_Bridge.offset = std::min(offset, m_LogSize);
        m_Bridge.attached = true;
        say("attached pid=" + std::to_string(m_Child) + " ticks=" + std::to_string(m_Record.startTicks) +
            " cmdline=" + m_Record.cmdline + " host=" + m_Host + " since=" + m_Record.startedUtcHost +
            " replayFrom=" + std::to_string(m_Bridge.offset));
        flushBridge();
        return;
    }
    say("unknown " + line);
}

void Launcher::acceptBridge()
{
    const int fd = ::accept4(m_ListenFd, nullptr, nullptr, SOCK_CLOEXEC);
    if (fd < 0) return;
    if (m_HaveBridge)
    {
        const char busy[] = "busy: a bridge is attached";
        writeFrame(fd, 'E', busy, sizeof(busy) - 1U);
        ::close(fd);
        return;
    }
    m_HaveBridge = true;
    m_Bridge = Bridge();
    m_Bridge.in = fd;
    m_Bridge.out = fd;
    m_Bridge.err = fd;
    // non-blocking: a write to a client that stopped reading gives up (writeAll)
    {
        const int flags = ::fcntl(fd, F_GETFL, 0);
        if (flags >= 0) (void)::fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    }
    m_Bridge.framed = true;
    m_Bridge.attached = false;
    m_LostWhileKeeping = false;
    appendLine(m_LaunchLogPath, "bridge accepted utc=" + pf_Child::nowUtcMillis());
}

void Launcher::finish()
{
    // The last of the stream, then the exit line, the record, and the files.
    if (m_ChildOut >= 0) relayChild(true);
    flushBridge(true);
    const std::string line = exitLine(m_Exit, m_Killed, m_DrainedBy);
    m_Record.hasExit = true;
    m_Record.exitCode = m_Exit.exitCode;
    m_Record.exitSignal = m_Exit.signal;
    m_Record.killed = m_Killed;
    m_Record.drainedBy = m_DrainedBy.empty() ? "none" : m_DrainedBy;
    m_Record.exitedUtcHost = pf_Child::nowUtcMillis();
    writeRecord();
    if (m_DrainedBy == "eof")
    {
        const long long afterMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                      pf_RawClock::now() - m_LossAt)
                                      .count();
        appendLine(m_LaunchLogPath, "eof_drain pid=" + std::to_string(m_Child) + " code=" +
                                        std::to_string(m_Exit.exitCode) + " after_ms=" + std::to_string(afterMs) +
                                        " utc=" + pf_Child::nowUtcMillis());
    }
    say(line);
    pf_CloseSocket();
    if (m_FifoFd >= 0) ::close(m_FifoFd);
    ::unlink(m_FifoPath.c_str());
    if (m_HaveBridge && m_Bridge.framed && m_Bridge.in >= 0) ::close(m_Bridge.in);
}

int Launcher::run()
{
    // Its own session: a SIGHUP from a parent's terminal, or sshd's session
    // cleanup, never reaches it (a process that is already a session leader,
    // as the remote command of an ssh session is, stays one). SIGHUP and
    // SIGPIPE are ignored: the channel's loss is read as EOF or a failed write.
    ::setsid();
    std::signal(SIGHUP, SIG_IGN);
    std::signal(SIGPIPE, SIG_IGN);

    std::error_code pf_PathError;
    fs::path pf_RequestedPath = fs::path(m_Options.into).lexically_normal();
    while (pf_RequestedPath.filename().empty() && pf_RequestedPath != pf_RequestedPath.root_path())
        pf_RequestedPath = pf_RequestedPath.parent_path();
    if (fs::is_symlink(pf_RequestedPath, pf_PathError))
    {
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cerr);
            pf_record << "pf_Launch: --into must name a private directory, not a symlink: " << m_Options.into << "\n";
            std::cerr << pf_record.str();
        }
        return 2;
    }
    pf_PathError.clear();
    fs::path pf_RunPath = fs::weakly_canonical(pf_RequestedPath, pf_PathError);
    while (pf_RunPath.filename().empty() && pf_RunPath != pf_RunPath.root_path())
        pf_RunPath = pf_RunPath.parent_path();
    if (pf_PathError || pf_RunPath.empty() || pf_RunPath == pf_RunPath.root_path())
    {
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cerr);
            pf_record << "pf_Launch: could not resolve a private run directory at " << m_Options.into << "\n";
            std::cerr << pf_record.str();
        }
        return 2;
    }
    m_Options.into = pf_RunPath.string();
    m_LogPath = logPathFor(m_Options.into);
    m_LaunchLogPath = launchLogPathFor(m_Options.into);
    m_RecordPath = recordPathFor(m_Options.into);
    // THE SOCKET IS AT THE RUN DIRECTORY AS GIVEN -- absolute and lexically normal, never resolved through a link:
    // the deploy plan measures that path against AF_UNIX's budget, and every attach, probe and drain connects
    // through it. A directory reached through a link has a canonical path of another length, which neither of them
    // sees. The claim, the record and the logs stay on the canonical path, one per directory however it is spelt.
    m_SocketPath = socketPathFor(fs::absolute(pf_RequestedPath, pf_PathError).lexically_normal().string());

    std::string error;
    {
        sockaddr_un probe;
        if (!fillAddress(m_SocketPath, probe, error))
        {
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cerr);
                pf_record << "pf_Launch: " << error << "\n";
                std::cerr << pf_record.str();
            }
            return 2;
        }
    }
    std::error_code ec;
    fs::create_directories(fs::path(m_Options.into).parent_path(), ec);
    if (ec)
    {
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cerr);
            pf_record << "pf_Launch: could not create the run parent: " << ec.message() << "\n";
            std::cerr << pf_record.str();
        }
        return 2;
    }
    if (!pf_claimRunDirectory(error) || !listen(error))
    {
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cerr);
            pf_record << "pf_Launch: " << error << "\n";
            std::cerr << pf_record.str();
        }
        return 2;
    }
    if (!stageAndSpawn(error))
    {
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cerr);
            pf_record << "pf_Launch: " << error << "\n";
            std::cerr << pf_record.str();
        }
        pf_CloseSocket();
        return 2;
    }

    // The launch channel: stdin for commands, stdout for the stream, stderr
    // for the protocol lines -- attached from offset 0.
    m_HaveBridge = true;
    m_Bridge.in = STDIN_FILENO;
    m_Bridge.out = STDOUT_FILENO;
    m_Bridge.err = STDERR_FILENO;
    // non-blocking stream: a channel that stops reading gives up the write
    // (writeAll); the protocol lines on stderr stay as they are
    {
        const int flags = ::fcntl(STDOUT_FILENO, F_GETFL, 0);
        if (flags >= 0) (void)::fcntl(STDOUT_FILENO, F_SETFL, flags | O_NONBLOCK);
    }
    m_Bridge.framed = false;
    m_Bridge.attached = true;
    m_Bridge.offset = 0U;

    say("started pid=" + std::to_string(m_Child) + " ticks=" + std::to_string(m_Record.startTicks) +
        " cmdline=" + m_Record.cmdline + " host=" + m_Host + " utc=" + m_Record.startedUtcHost);

    for (;;)
    {
        pollfd fds[3];
        int count = 0;
        int childIndex = -1;
        int bridgeIndex = -1;
        int listenIndex = -1;
        if (m_ChildOut >= 0)
        {
            childIndex = count;
            fds[count++] = pollfd{m_ChildOut, POLLIN, 0};
        }
        if (m_HaveBridge && m_Bridge.in >= 0)
        {
            bridgeIndex = count;
            const bool backlog = m_Bridge.attached && m_Bridge.out == m_Bridge.in && m_Bridge.offset < m_LogSize;
            fds[count++] = pollfd{m_Bridge.in, static_cast<short>(POLLIN | (backlog ? POLLOUT : 0)), 0};
        }
        if (m_ListenFd >= 0)
        {
            listenIndex = count;
            fds[count++] = pollfd{m_ListenFd, POLLIN, 0};
        }
        const int ready = ::poll(fds, static_cast<nfds_t>(count), kPollMillis);
        if (ready < 0 && errno != EINTR) break;

        if (ready > 0)
        {
            if (childIndex >= 0 && (fds[childIndex].revents & (POLLIN | POLLHUP | POLLERR)) != 0)
            {
                relayChild(false);
            }
            if (bridgeIndex >= 0 && (fds[bridgeIndex].revents & (POLLIN | POLLHUP | POLLERR)) != 0)
            {
                char buffer[4096];
                const ssize_t got = ::read(m_Bridge.in, buffer, sizeof(buffer));
                if (got <= 0)
                {
                    if (!(got < 0 && (errno == EINTR || errno == EAGAIN))) loseBridge("EOF");
                }
                else
                {
                    m_Bridge.inBuffer.append(buffer, static_cast<std::size_t>(got));
                    std::size_t newline;
                    while ((newline = m_Bridge.inBuffer.find('\n')) != std::string::npos)
                    {
                        const std::string line = m_Bridge.inBuffer.substr(0, newline);
                        m_Bridge.inBuffer.erase(0, newline + 1U);
                        handleLine(line);
                        if (!m_HaveBridge) break;
                    }
                }
            }
            if (listenIndex >= 0 && (fds[listenIndex].revents & POLLIN) != 0)
            {
                acceptBridge();
            }
            if (bridgeIndex >= 0 && m_HaveBridge && (fds[bridgeIndex].revents & POLLOUT) != 0)
            {
                flushBridge();
            }
        }

        if (!m_ChildExited && pf_Child::reap(m_Child, m_Exit))
        {
            m_ChildExited = true;
        }
        if (!m_ChildExited && m_Draining && pf_RawClock::now() >= m_DrainDeadline)
        {
            pf_Child::killAndReap(m_Child, m_Exit);
            m_Killed = true;
            m_ChildExited = true;
        }
        if (m_ChildExited)
        {
            finish();
            return 0;
        }
    }
    return 1;
}

//---------------------------------------------------------------------------
// --attach, --probe, --drain
//---------------------------------------------------------------------------

/** Read one frame; false on EOF or error. */
bool readFrame(int fd, std::string& buffer, char& type, std::string& payload)
{
    bool pf_Started = !buffer.empty();
    auto pf_Deadline = pf_RawClock::now() + std::chrono::seconds(2);
    for (;;)
    {
        std::size_t pf_Required = 5U;
        if (buffer.size() >= 5U)
        {
            const std::size_t size = (static_cast<std::size_t>(static_cast<unsigned char>(buffer[1])) << 24) |
                                     (static_cast<std::size_t>(static_cast<unsigned char>(buffer[2])) << 16) |
                                     (static_cast<std::size_t>(static_cast<unsigned char>(buffer[3])) << 8) |
                                     static_cast<std::size_t>(static_cast<unsigned char>(buffer[4]));
            if ((buffer[0] != 'O' && buffer[0] != 'E') || size > pf_MaxLaunchFrameBytes) return false;
            pf_Required = 5U + size;
            if (buffer.size() >= pf_Required)
            {
                type = buffer[0];
                payload = buffer.substr(5U, size);
                buffer.erase(0, 5U + size);
                return true;
            }
        }
        int pf_WaitMs = -1;
        if (pf_Started)
        {
            const auto pf_Left = std::chrono::duration_cast<std::chrono::milliseconds>(
                pf_Deadline - pf_RawClock::now()).count();
            if (pf_Left <= 0) return false;
            pf_WaitMs = static_cast<int>(pf_Left);
        }
        pollfd pf_Waiter{fd, POLLIN, 0};
        const int pf_Ready = ::poll(&pf_Waiter, 1, pf_WaitMs);
        if (pf_Ready < 0 && errno == EINTR) continue;
        if (pf_Ready <= 0 || (pf_Waiter.revents & (POLLIN | POLLHUP)) == 0) return false;
        char chunk[65536];
        const std::size_t pf_Remaining = pf_Required - buffer.size();
        const std::size_t pf_Count = pf_Remaining < sizeof(chunk) ? pf_Remaining : sizeof(chunk);
        const ssize_t got = ::read(fd, chunk, pf_Count);
        if (got < 0)
        {
            if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) continue;
            return false;
        }
        if (got == 0) return false;
        if (!pf_Started)
        {
            pf_Started = true;
            pf_Deadline = pf_RawClock::now() + std::chrono::seconds(2);
        }
        buffer.append(chunk, static_cast<std::size_t>(got));
    }
}

/** When the socket is absent: the record's verdict on stderr; the exit code. */
int absentVerdict(const std::string& runDir, std::ostream& out)
{
    pf_Child::Record record;
    if (pf_Child::Record::read(recordPathFor(runDir), record) && record.hasExit)
    {
        out << recordExitLine(record) << "\n";
        return 3;
    }
    out << "gone\n";
    return 3;
}

int runAttach(const Options& options)
{
    std::string error;
    const int fd = connectTo(socketPathFor(options.runDir), error);
    if (fd < 0) return absentVerdict(options.runDir, std::cerr);

    std::signal(SIGPIPE, SIG_IGN);
    const std::string from = "from " + std::to_string(options.fromOffset) + "\n";
    if (!writeAll(fd, from.data(), from.size()))
    {
        std::cerr << "gone\n";
        ::close(fd);
        return 3;
    }

    std::string frames;
    bool exitedSeen = false;
    bool stdinOpen = true;
    for (;;)
    {
        pollfd fds[2];
        int count = 0;
        fds[count++] = pollfd{fd, POLLIN, 0};
        if (stdinOpen) fds[count++] = pollfd{STDIN_FILENO, POLLIN, 0};
        const int ready = ::poll(fds, static_cast<nfds_t>(count), -1);
        if (ready < 0)
        {
            if (errno == EINTR) continue;
            break;
        }
        if ((fds[0].revents & (POLLIN | POLLHUP | POLLERR)) != 0)
        {
            char type = 0;
            std::string payload;
            if (!readFrame(fd, frames, type, payload))
            {
                ::close(fd);
                return exitedSeen ? 0 : 2;
            }
            if (type == 'O')
            {
                if (!writeAll(STDOUT_FILENO, payload.data(), payload.size())) break;
            }
            else
            {
                payload += "\n";
                writeAll(STDERR_FILENO, payload.data(), payload.size());
                if (payload.rfind("exited ", 0) == 0) exitedSeen = true;
            }
            // Frames already buffered are decoded before the next poll.
            while (frames.size() >= 5U)
            {
                const std::size_t size = (static_cast<std::size_t>(static_cast<unsigned char>(frames[1])) << 24) |
                                         (static_cast<std::size_t>(static_cast<unsigned char>(frames[2])) << 16) |
                                         (static_cast<std::size_t>(static_cast<unsigned char>(frames[3])) << 8) |
                                         static_cast<std::size_t>(static_cast<unsigned char>(frames[4]));
                if ((frames[0] != 'O' && frames[0] != 'E') || size > pf_MaxLaunchFrameBytes)
                {
                    ::close(fd);
                    return 2;
                }
                if (frames.size() < 5U + size) break;
                const char kind = frames[0];
                std::string bytes = frames.substr(5U, size);
                frames.erase(0, 5U + size);
                if (kind == 'O') writeAll(STDOUT_FILENO, bytes.data(), bytes.size());
                else
                {
                    bytes += "\n";
                    writeAll(STDERR_FILENO, bytes.data(), bytes.size());
                    if (bytes.rfind("exited ", 0) == 0) exitedSeen = true;
                }
            }
        }
        // stdin is served in the same turn as the socket: under continuous output the socket is readable at every
        // poll, and a loop that went back to poll after it would never read the operator's command
        if (count > 1 && (fds[1].revents & (POLLIN | POLLHUP | POLLERR)) != 0)
        {
            char buffer[4096];
            const ssize_t got = ::read(STDIN_FILENO, buffer, sizeof(buffer));
            if (got <= 0)
            {
                // The conductor's side is gone: close the bridge so the
                // launcher reads EOF and applies its loss policy.
                stdinOpen = false;
                ::shutdown(fd, SHUT_WR);
                ::close(fd);
                return exitedSeen ? 0 : 2;
            }
            if (!writeAll(fd, buffer, static_cast<std::size_t>(got)))
            {
                ::close(fd);
                return exitedSeen ? 0 : 2;
            }
        }
    }
    ::close(fd);
    return exitedSeen ? 0 : 2;
}

/** Send one line, wait for the first 'E' frame (or, for --drain, the exited line). */
int askLauncher(const Options& options, const std::string& command, bool untilExited, std::ostream& out)
{
    std::string error;
    const int fd = connectTo(socketPathFor(options.runDir), error);
    if (fd < 0)
    {
        pf_Child::Record record;
        if (pf_Child::Record::read(recordPathFor(options.runDir), record) && record.hasExit)
        {
            out << recordExitLine(record) << "\n";
            return untilExited ? 3 : 0;
        }
        out << "gone\n";
        return 3;
    }
    std::signal(SIGPIPE, SIG_IGN);
    const std::string from = "from 0\n";
    const std::string line = command + "\n";
    // `from` first, so the launcher knows the bridge; the stream it replays is
    // read and dropped here -- a probe and a drain want the protocol lines.
    if (!writeAll(fd, from.data(), from.size()) || !writeAll(fd, line.data(), line.size()))
    {
        ::close(fd);
        out << "gone\n";
        return 3;
    }
    std::string frames;
    for (;;)
    {
        char type = 0;
        std::string payload;
        if (!readFrame(fd, frames, type, payload))
        {
            ::close(fd);
            out << "closed\n";
            return 2;
        }
        if (type != 'E') continue;
        if (payload.rfind("attached ", 0) == 0) continue;
        if (untilExited && payload.rfind("exited ", 0) != 0) continue;
        out << payload << "\n";
        ::close(fd);
        return 0;
    }
}

int runProbe(const Options& options)
{
    return askLauncher(options, "status", false, std::cout);
}

int runDrain(const Options& options)
{
    return askLauncher(options, "term", true, std::cout);
}

} // namespace

int main(int argc, char* argv[])
{
    if (argc > 1 && std::strcmp(argv[1], "--version") == 0)
    {
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cout);
            pf_record << "pf_Launch " << PF_BUILD_STAMP << "\n";
            std::cout << pf_record.str();
        }
        return 0;
    }
    Options options;
    if (!parseOptions(argc, argv, options))
    {
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cerr);
            pf_record << "pf_Launch: " << options.error << "\n\n";
            std::cerr << pf_record.str();
        }
        printUsage(std::cerr);
        return 2;
    }
    switch (options.mode)
    {
    case Mode::Version:
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cout);
            pf_record << "pf_Launch " << PF_BUILD_STAMP << "\n";
            std::cout << pf_record.str();
        }
        return 0;
    case Mode::Help:
        printUsage(std::cout);
        return 0;
    case Mode::Spawn:
    {
        Launcher launcher(options);
        return launcher.run();
    }
    case Mode::Attach:
        return runAttach(options);
    case Mode::Probe:
        return runProbe(options);
    case Mode::Drain:
        return runDrain(options);
    case Mode::None:
        break;
    }
    printUsage(std::cerr);
    return 2;
}
