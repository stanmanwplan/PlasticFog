//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_Conductor_Child.h"
#include "pf_TestFault.h"

#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <algorithm>
#include <cstdint>
#include <iostream>
#include <vector>
#include <sstream>
#include <thread>

#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <unistd.h>

namespace fs = std::filesystem;

namespace pf_Child
{

std::string nowUtc()
{
    const std::time_t seconds = std::time(nullptr);
    std::tm broken{};
    gmtime_r(&seconds, &broken);
    char buffer[32] = {0};
    std::strftime(buffer, sizeof(buffer), "%Y-%m-%dT%H:%M:%SZ", &broken);
    return std::string(buffer);
}

std::string nowUtcMillis()
{
    timeval now{};
    ::gettimeofday(&now, nullptr);
    std::tm broken{};
    const std::time_t seconds = now.tv_sec;
    gmtime_r(&seconds, &broken);
    char buffer[40] = {0};
    std::strftime(buffer, sizeof(buffer), "%Y-%m-%dT%H:%M:%S", &broken);
    std::string millis = std::to_string(static_cast<long>(now.tv_usec / 1000) % 1000L);
    while (millis.size() < 3U) millis = "0" + millis;
    return std::string(buffer) + "." + millis + "Z";
}

std::string readWholeFile(const std::string& path)
{
    std::ifstream in(path, std::ios::in | std::ios::binary);
    if (!in) return std::string();
    std::ostringstream buffer;
    buffer << in.rdbuf();
    return buffer.str();
}

std::string hostName()
{
    char name[256] = {0};
    if (::gethostname(name, sizeof(name) - 1U) != 0) return std::string();
    return std::string(name);
}

//---------------------------------------------------------------------------
// Identity
//---------------------------------------------------------------------------

unsigned long long readStartTicks(pid_t pid)
{
    if (pid <= 0) return 0ULL;
    const std::string stat = readWholeFile("/proc/" + std::to_string(pid) + "/stat");
    if (stat.empty()) return 0ULL;

    // Field 2 is the comm, parenthesized, and MAY CONTAIN SPACES AND
    // PARENTHESES.  Splitting on whitespace from the left is the classic defect
    // here; the reliable anchor is the LAST ')' in the line, after which the
    // fields are plain.  Field 22 (starttime) is then the 20th token.
    const std::size_t close = stat.rfind(')');
    if (close == std::string::npos) return 0ULL;

    std::istringstream rest(stat.substr(close + 1U));
    std::string token;
    for (int index = 0; index < 20; ++index)
    {
        if (!(rest >> token)) return 0ULL;
    }
    return std::strtoull(token.c_str(), nullptr, 10);
}

std::string readCmdline(pid_t pid)
{
    if (pid <= 0) return std::string();
    const std::string raw = readWholeFile("/proc/" + std::to_string(pid) + "/cmdline");
    if (raw.empty()) return std::string();
    const std::size_t end = raw.find('\0');
    return end == std::string::npos ? raw : raw.substr(0, end);
}

bool identityMatches(pid_t pid, unsigned long long startTicks, const std::string& cmdline)
{
    if (pid <= 0) return false;
    if (::kill(pid, 0) != 0) return false;

    // THE START TIME IS WHAT MAKES THIS SOUND.  A pid is a reusable integer, so
    // "the pid is alive" proves nothing about whose it is; the boot-relative
    // start time is the one field a recycled pid cannot reproduce.  The cmdline
    // is checked as well, so a recycled pid would have to be recycled at the
    // same jiffy AND be running the same binary.
    if (readStartTicks(pid) != startTicks) return false;
    if (!cmdline.empty() && readCmdline(pid) != cmdline) return false;
    return true;
}

bool awaitCmdline(pid_t pid, const std::string& expected, int milliseconds)
{
    for (int waited = 0; waited * 20 < milliseconds; ++waited)
    {
        if (readCmdline(pid) == expected) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return false;
}

//---------------------------------------------------------------------------
// Staging
//---------------------------------------------------------------------------

std::string transportFileText(const std::string& address)
{
    // tests/e2e/lib.sh pf_lib_address_args, byte for byte: `$file` is literal,
    // OpenDDS's own name for the file's transports.
    return "[common]\nDCPSGlobalTransportConfig=$file\n\n[transport/pf_tcp]\ntransport_type=tcp\n"
           "local_address=" + address + ":\n";
}

namespace
{

// The first byte (counted from 1, as cmp counts) at which two files differ, 0 when they are the same; a file shorter
// than the other differs at the byte past its end. False where either cannot be read.
bool firstDifferingByte(const fs::path& left, const fs::path& right, std::uintmax_t& byte)
{
    std::ifstream a(left, std::ios::binary), b(right, std::ios::binary);
    if (!a || !b) return false;
    std::vector<char> bufferA(1U << 20U), bufferB(1U << 20U);
    std::uintmax_t offset = 0U;
    for (;;)
    {
        a.read(bufferA.data(), static_cast<std::streamsize>(bufferA.size()));
        b.read(bufferB.data(), static_cast<std::streamsize>(bufferB.size()));
        const std::size_t gotA = static_cast<std::size_t>(a.gcount()), gotB = static_cast<std::size_t>(b.gcount());
        const std::size_t common = std::min(gotA, gotB);
        for (std::size_t k = 0U; k < common; ++k)
        {
            if (bufferA[k] != bufferB[k])
            {
                byte = offset + k + 1U;
                return true;
            }
        }
        if (gotA != gotB)
        {
            byte = offset + common + 1U;
            return true;
        }
        if (gotA == 0U)
        {
            byte = 0U;
            return true;
        }
        offset += gotA;
    }
}

} // namespace

bool stageDirectory(
    const std::string& from,
    const std::string& into,
    const std::string& binary,
    int domain,
    const std::string& advertiseAddress,
    const std::string& label,
    std::string& error,
    std::uint64_t serviceId)
{
    if (from.empty())
    {
        error = "action " + label + " has no staged directory to copy from";
        return false;
    }
    std::error_code ec;
    if (!fs::exists(from, ec) || !fs::is_directory(from, ec))
    {
        error = "no staged directory at " + from + " to copy " + label + " from";
        return false;
    }

    // THE COPY IS NEVER ITS SOURCE: the destination is removed whole before the
    // copy, so a destination that is the source, holds it or lies inside it is
    // refused before anything is removed.
    {
        const fs::path source = fs::weakly_canonical(fs::path(from), ec);
        const fs::path destination = fs::weakly_canonical(fs::path(into), ec);
        const std::string sourceText = source.string() + "/";
        const std::string destinationText = destination.string() + "/";
        if (sourceText.compare(0, destinationText.size(), destinationText) == 0
            || destinationText.compare(0, sourceText.size(), sourceText) == 0)
        {
            error = "the staged copy of " + label + " at " + into + " is or holds its source " + from +
                    ", or lies inside it; nothing was removed";
            return false;
        }
    }
    fs::remove_all(into, ec);
    fs::create_directories(into, ec);
    fs::copy(
        from,
        into,
        fs::copy_options::recursive | fs::copy_options::overwrite_existing |
            fs::copy_options::copy_symlinks,
        ec);
    if (ec)
    {
        error = "could not stage " + label + " from " + from + ": " + ec.message();
        return false;
    }

    const fs::path executable = fs::path(into) / binary;
    if (!fs::exists(executable, ec))
    {
        error = "the staged copy of " + label + " holds no " + binary +
                "; run ./refresh.sh so the service directories carry their binaries";
        return false;
    }
    // THE COPY THAT RUNS IS THE TEMPLATE'S: a copied binary is compared with its template's byte for byte before
    // anything runs it, and a difference is refused by the words the harness's own copy check uses -- the spawned
    // copies are the binaries that run on the wide shapes, and the harness compares only the template it staged.
    // A binary the template links to is the template's own file and is not copied.
    if (!fs::is_symlink(executable, ec))
    {
        if (serviceId != 0U && pf_TestFaultStageIs("corrupt", serviceId))
        {
            std::fstream corrupt(executable, std::ios::binary | std::ios::in | std::ios::out);
            const std::uintmax_t size = fs::file_size(executable, ec);
            if (corrupt && !ec && size > 0U)
            {
                const std::streamoff middle = static_cast<std::streamoff>(size / 2U);
                corrupt.seekg(middle);
                const int original = corrupt.get();
                corrupt.seekp(middle);
                corrupt.put(static_cast<char>(original ^ 0x01));
                {
                    std::ostringstream pf_record;
                    pf_record.copyfmt(std::cerr);
                    pf_record << "PF_TEST_FAULT event=stage_corrupt service=" << serviceId << " byte=" << (middle + 1)
                              << "\n";
                    std::cerr << pf_record.str();
                }
            }
        }
        std::uintmax_t differing = 0U;
        const fs::path templateBinary = fs::path(from) / binary;
        if (!firstDifferingByte(templateBinary, executable, differing))
        {
            error = "the staged copy of " + label + " could not be compared with its template's " + binary + " (" +
                    templateBinary.string() + "): nothing of it runs";
            return false;
        }
        if (differing != 0U)
        {
            error = "binary_copy_mismatch: the staged copy of " + label + "'s " + binary + " (" +
                    executable.string() + ") differs from its template's (" + templateBinary.string() + ") at byte " +
                    std::to_string(differing) + "; nothing of it runs";
            return false;
        }
    }
    // a binary the template links to is left as its owner set it: the
    // permission change would follow the link into the shared file
    if (!fs::is_symlink(executable, ec))
    {
        fs::permissions(
            executable,
            fs::perms::owner_exec | fs::perms::owner_read | fs::perms::owner_write,
            fs::perm_options::add,
            ec);
    }

    // A GENERATED FILE IS THE COPY'S OWN: a link the template left at its path
    // is removed first, so the write lands in the copy and never in the file
    // the link names; and a write that did not reach its file fails the stage.
    const auto ownFile = [&](const fs::path& path) -> bool
    {
        std::error_code linkEc;
        if (fs::is_symlink(path, linkEc) && !fs::remove(path, linkEc))
        {
            error = "could not remove the link " + path.string() + " the template left in the staged " + label;
            return false;
        }
        return true;
    };

    // The domain, one line, LF only, exactly as every harness writes it.
    {
        if (!ownFile(fs::path(into) / "pf_Domain_Id.ini")) return false;
        std::ofstream domainFile(
            (fs::path(into) / "pf_Domain_Id.ini").string(), std::ios::out | std::ios::binary);
        if (!domainFile)
        {
            error = "could not write pf_Domain_Id.ini into the staged " + label;
            return false;
        }
        domainFile << domain << "\n";
        domainFile.close();
        if (domainFile.fail())
        {
            error = "pf_Domain_Id.ini was not written whole into the staged " + label;
            return false;
        }
    }

    // THE FORM, when this process advertises an address.
    if (!advertiseAddress.empty())
    {
        if (!ownFile(fs::path(into) / "pf_transport.ini")) return false;
        std::ofstream transport(
            (fs::path(into) / "pf_transport.ini").string(), std::ios::out | std::ios::binary);
        if (!transport)
        {
            error = "could not write pf_transport.ini into the staged " + label;
            return false;
        }
        transport << transportFileText(advertiseAddress);
        transport.close();
        if (transport.fail())
        {
            error = "pf_transport.ini was not written whole into the staged " + label;
            return false;
        }
    }

    // THE DOCUMENT'S ID, for a document-named subproblem the deployment owns:
    // the copy's own pf_Subprob_Service_Id.ini rewritten WHOLE -- the bare
    // decimal, one line, LF, the shape the template's file has and the
    // service's id reader reads. A copy without that file is not a
    // subproblem's; a master's id file is never the target.
    if (serviceId != 0U)
    {
        const fs::path idFile = fs::path(into) / "pf_Subprob_Service_Id.ini";
        if (!fs::is_regular_file(idFile, ec))
        {
            error = "the staged copy of " + label + " holds no pf_Subprob_Service_Id.ini, so it is not a "
                    "subproblem service's and its id is not set to " + std::to_string(serviceId);
            return false;
        }
        if (!ownFile(idFile)) return false;
        std::ofstream idOut(idFile.string(), std::ios::out | std::ios::binary | std::ios::trunc);
        if (!idOut)
        {
            error = "could not write pf_Subprob_Service_Id.ini into the staged " + label;
            return false;
        }
        idOut << serviceId << "\n";
        idOut.close();
        if (idOut.fail())
        {
            error = "pf_Subprob_Service_Id.ini was not written whole into the staged " + label;
            return false;
        }
    }
    return true;
}

//---------------------------------------------------------------------------
// Spawning
//---------------------------------------------------------------------------

std::string mallocTunables(const std::string& binary, bool operatorSetsTunables, bool operatorSetsArenaMax)
{
    if (binary != "pf_RmpService" || operatorSetsTunables || operatorSetsArenaMax) return std::string();
    return "glibc.malloc.arena_max=1:glibc.malloc.trim_threshold=131072";
}

bool spawn(const SpawnRequest& request, SpawnResult& result, std::string& error)
{
    const pid_t pid = ::fork();
    if (pid < 0)
    {
        error = std::string("fork failed: ") + std::strerror(errno);
        return false;
    }
    if (pid == 0)
    {
        if (!request.workingDirectory.empty() && ::chdir(request.workingDirectory.c_str()) != 0)
        {
            ::_exit(127);
        }
        for (const int fd : request.closeInChild)
        {
            if (fd >= 0) ::close(fd);
        }

        if (request.stdinFd >= 0)
        {
            ::dup2(request.stdinFd, STDIN_FILENO);
            if (request.stdinFd > STDERR_FILENO) ::close(request.stdinFd);
        }
        else
        {
            const int devNull = ::open("/dev/null", O_RDONLY);
            if (devNull >= 0)
            {
                ::dup2(devNull, STDIN_FILENO);
                if (devNull > STDERR_FILENO) ::close(devNull);
            }
        }
        if (request.stdoutFd >= 0)
        {
            ::dup2(request.stdoutFd, STDOUT_FILENO);
            ::dup2(request.stderrFd >= 0 ? request.stderrFd : request.stdoutFd, STDERR_FILENO);
            if (request.stdoutFd > STDERR_FILENO) ::close(request.stdoutFd);
            if (request.stderrFd > STDERR_FILENO) ::close(request.stderrFd);
        }
        else if (request.stderrFd >= 0)
        {
            ::dup2(request.stderrFd, STDERR_FILENO);
            if (request.stderrFd > STDERR_FILENO) ::close(request.stderrFd);
        }

        // LINE BUFFERING, THROUGH `stdbuf`, EXACTLY AS THE HARNESS DOES IT: the
        // services' std::cout sites are block-buffered when redirected, so a
        // readiness banner can sit unflushed well past the event a gate waits
        // for.  stdbuf EXECs its target, so the pid stays the one this fork
        // returned and /proc/<pid>/cmdline settles to the service's own path.
        std::vector<std::string> storage;
        storage.push_back("stdbuf");
        storage.push_back("-oL");
        storage.push_back("-eL");
        storage.push_back(request.executable);
        for (const std::string& argument : request.arguments) storage.push_back(argument);

        std::vector<char*> argv;
        argv.reserve(storage.size() + 1U);
        for (std::string& value : storage) argv.push_back(value.data());
        argv.push_back(nullptr);

        if (!request.mallocTunables.empty())
        {
            ::setenv("GLIBC_TUNABLES", request.mallocTunables.c_str(), 1);
        }
        // The placement's env map, in the child only.
        for (const std::pair<std::string, std::string>& pair : request.environment)
        {
            ::setenv(pair.first.c_str(), pair.second.c_str(), 1);
        }
        ::execvp("stdbuf", argv.data());
        ::_exit(127);
    }

    result.pid = pid;
    result.startTicks = readStartTicks(pid);
    // The EXPECTED argv[0], waited for rather than sampled -- see awaitCmdline.
    result.cmdline = request.executable;
    result.cmdlineSettled = awaitCmdline(pid, request.executable, 5000);
    return true;
}

//---------------------------------------------------------------------------
// The drain's stages
//---------------------------------------------------------------------------

void signalTerm(pid_t pid, int stdinWriteFd)
{
    if (pid <= 0) return;
    // SIGTERM, then the stdin token.  Both, in that order, because that is
    // the order the harness proved: the signal sets the stop flag and the
    // token is what lets a restart-semantics `cin >>` observe it.
    ::kill(pid, SIGTERM);
    if (stdinWriteFd >= 0)
    {
        // A CHILD THAT HAS CLOSED ITS STDIN (or exited) makes this write fail with EPIPE, and the write raises SIGPIPE
        // in the process that makes it: the signal is blocked on this thread for the write and one it raised is
        // consumed, so a stop never ends the process that sends it, whatever that process does with SIGPIPE.
        sigset_t pipeOnly;
        sigset_t before;
        sigemptyset(&pipeOnly);
        sigaddset(&pipeOnly, SIGPIPE);
        pthread_sigmask(SIG_BLOCK, &pipeOnly, &before);
        const char token[] = "1\n";
        const ssize_t written = ::write(stdinWriteFd, token, sizeof(token) - 1U);
        if (written < 0 && errno == EPIPE)
        {
            const struct timespec none = {0, 0};
            (void)sigtimedwait(&pipeOnly, nullptr, &none);
        }
        pthread_sigmask(SIG_SETMASK, &before, nullptr);
    }
}

bool reap(pid_t pid, ExitStatus& status)
{
    if (pid <= 0) return false;
    int raw = 0;
    if (::waitpid(pid, &raw, WNOHANG) != pid) return false;
    status.exited = true;
    if (WIFEXITED(raw))
    {
        status.exitCode = WEXITSTATUS(raw);
        status.signal = 0;
    }
    else if (WIFSIGNALED(raw))
    {
        status.signal = WTERMSIG(raw);
        status.exitCode = 128 + status.signal;
    }
    return true;
}

void killAndReap(pid_t pid, ExitStatus& status)
{
    if (pid <= 0) return;
    ::kill(pid, SIGKILL);
    int raw = 0;
    pid_t reaped = -1;
    do
    {
        reaped = ::waitpid(pid, &raw, 0);
    } while (reaped < 0 && errno == EINTR);
    status.exited = true;
    // THE EXIT THE REAPED STATUS SAYS: a process that ended by itself before
    // the kill keeps its own code; one not reaped here is recorded as killed
    if (reaped == pid && WIFEXITED(raw))
    {
        status.signal = 0;
        status.exitCode = WEXITSTATUS(raw);
    }
    else if (reaped == pid && WIFSIGNALED(raw))
    {
        status.signal = WTERMSIG(raw);
        status.exitCode = 128 + status.signal;
    }
    else
    {
        status.signal = SIGKILL;
        status.exitCode = 128 + SIGKILL;
    }
}

//---------------------------------------------------------------------------
// The record
//---------------------------------------------------------------------------

namespace
{

void putString(pf_JsonValue::Object& object, const char* key, const std::string& value)
{
    if (!value.empty()) object.emplace(key, pf_JsonValue(value));
}

void putPid(pf_JsonValue::Object& object, const char* key, pid_t value)
{
    if (value > 0) object.emplace(key, pf_JsonValue(static_cast<std::int64_t>(value)));
}

void putTicks(pf_JsonValue::Object& object, const char* key, unsigned long long value)
{
    if (value != 0ULL) object.emplace(key, pf_JsonValue(std::to_string(value)));
}

void getString(const pf_JsonValue& value, const char* key, std::string& out)
{
    if (const pf_JsonValue* found = value.find(key)) found->tryGetString(out);
}

void getPid(const pf_JsonValue& value, const char* key, pid_t& out)
{
    std::int64_t raw = 0;
    if (const pf_JsonValue* found = value.find(key))
    {
        if (found->tryGetInt64(raw)) out = static_cast<pid_t>(raw);
    }
}

void getTicks(const pf_JsonValue& value, const char* key, unsigned long long& out)
{
    std::string text;
    if (const pf_JsonValue* found = value.find(key))
    {
        if (found->tryGetString(text)) out = std::strtoull(text.c_str(), nullptr, 10);
    }
}

} // namespace

pf_JsonValue Record::toJson() const
{
    pf_JsonValue::Object object;
    // The supervisor's eight fields, always, exactly as it always wrote them.
    object.emplace("pid", pf_JsonValue(static_cast<std::int64_t>(pid)));
    object.emplace("startTicks", pf_JsonValue(std::to_string(startTicks)));
    object.emplace("cmdline", pf_JsonValue(cmdline));
    object.emplace("instance", pf_JsonValue(instance));
    object.emplace("binary", pf_JsonValue(binary));
    object.emplace("serviceRole", pf_JsonValue(serviceRole));
    object.emplace("deployId", pf_JsonValue(deployId));
    object.emplace("startedUtc", pf_JsonValue(startedUtc));

    // The deployment's host fields, only where set.
    putString(object, "provider", provider);
    putString(object, "host", host);
    putString(object, "address", address);
    putString(object, "sshTarget", sshTarget);
    putString(object, "envScript", envScript);
    putString(object, "launcher", launcher);
    putString(object, "remoteRunDir", remoteRunDir);
    putString(object, "onLoss", onLoss);
    putPid(object, "channelPid", channelPid);
    putTicks(object, "channelStartTicks", channelStartTicks);
    putPid(object, "remotePid", remotePid);
    putTicks(object, "remoteStartTicks", remoteStartTicks);
    putString(object, "remoteCmdline", remoteCmdline);
    putPid(object, "wrapperPid", wrapperPid);
    putTicks(object, "wrapperStartTicks", wrapperStartTicks);
    putString(object, "startedUtcHost", startedUtcHost);
    putString(object, "socket", socketPath);
    if (hasExit)
    {
        object.emplace("exitCode", pf_JsonValue(static_cast<std::int64_t>(exitCode)));
        if (exitSignal != 0) object.emplace("signal", pf_JsonValue(static_cast<std::int64_t>(exitSignal)));
        if (killed) object.emplace("killed", pf_JsonValue(true));
        putString(object, "drainedBy", drainedBy);
        putString(object, "exitedUtcHost", exitedUtcHost);
    }
    return pf_JsonValue(std::move(object));
}

bool Record::fromJson(const pf_JsonValue& value, Record& record)
{
    if (!value.isObject()) return false;
    Record out;
    getPid(value, "pid", out.pid);
    getTicks(value, "startTicks", out.startTicks);
    getString(value, "cmdline", out.cmdline);
    getString(value, "instance", out.instance);
    getString(value, "binary", out.binary);
    getString(value, "serviceRole", out.serviceRole);
    getString(value, "deployId", out.deployId);
    getString(value, "startedUtc", out.startedUtc);
    getString(value, "provider", out.provider);
    getString(value, "host", out.host);
    getString(value, "address", out.address);
    getString(value, "sshTarget", out.sshTarget);
    getString(value, "envScript", out.envScript);
    getString(value, "launcher", out.launcher);
    getString(value, "remoteRunDir", out.remoteRunDir);
    getString(value, "onLoss", out.onLoss);
    getPid(value, "channelPid", out.channelPid);
    getTicks(value, "channelStartTicks", out.channelStartTicks);
    getPid(value, "remotePid", out.remotePid);
    getTicks(value, "remoteStartTicks", out.remoteStartTicks);
    getString(value, "remoteCmdline", out.remoteCmdline);
    getPid(value, "wrapperPid", out.wrapperPid);
    getTicks(value, "wrapperStartTicks", out.wrapperStartTicks);
    getString(value, "startedUtcHost", out.startedUtcHost);
    getString(value, "socket", out.socketPath);
    if (const pf_JsonValue* exitValue = value.find("exitCode"))
    {
        std::int64_t code = 0;
        if (exitValue->tryGetInt64(code))
        {
            out.hasExit = true;
            out.exitCode = static_cast<int>(code);
        }
    }
    if (const pf_JsonValue* signalValue = value.find("signal"))
    {
        std::int64_t signal = 0;
        if (signalValue->tryGetInt64(signal)) out.exitSignal = static_cast<int>(signal);
    }
    if (const pf_JsonValue* killedValue = value.find("killed"))
    {
        killedValue->tryGetBoolean(out.killed);
    }
    getString(value, "drainedBy", out.drainedBy);
    getString(value, "exitedUtcHost", out.exitedUtcHost);
    record = out;
    return true;
}

bool Record::write(const std::string& path) const
{
    if (path.empty()) return false;
    return static_cast<bool>(pf_Json::writeFile(path, toJson()));
}

bool Record::read(const std::string& path, Record& record)
{
    pf_JsonValue value;
    if (!pf_Json::readFile(path, value)) return false;
    return fromJson(value, record);
}

} // namespace pf_Child
