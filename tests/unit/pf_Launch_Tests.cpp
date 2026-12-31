//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_Launch's UNIT: the built pf_Launch driven as a
// child with pipes, exactly as the conductor's channel drives it -- commands
// into its stdin, the stream from its stdout, the protocol lines from its
// stderr -- against stub children (a copy of /bin/sh under a service name).
//
//   spawn of `sleep`: `started pid= ticks= cmdline= host= utc=`, the record's
//   fields, `status` -> alive, `term` -> exited (143, SIGTERM), the socket and
//   the FIFO gone, the record rewritten with the exit;
//   the token path: a child that ignores SIGTERM and reads its stdin leaves on
//   the token "1\n" with its own exit code;
//   `kill` -> SIGKILL, said (`killed=1`, drainedBy=kill);
//   EOF under --on-loss drain: the child gone, `eof_drain` in the launch log;
//   EOF under --on-loss keep: the child ALIVE after EOF, the socket present,
//   `--probe` alive, `--attach --from N` replaying the stream from N byte for
//   byte and bridging `status` and `term`, then `--probe` reading the exit from
//   the record; `--drain` ending a kept launcher by hand; `--probe` of nothing
//   -> gone, exit 3; `--version`.
//
// Links pf_conductor_child (DDS-free) for the record reader and the clock.

#include "tests/unit/pf_TestKill.h"
#include "pf_Clock.h"
#include "pf_BuildStamp.h"
#include "pf_Conductor_Child.h"
#include "tests/unit/pf_TestSleep.h"

#include <algorithm>   // std::find in testEnvReachesTheChildOnly
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <atomic>
#include <cstdio>
#include <thread>
#include <vector>

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

namespace fs = std::filesystem;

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

fs::path g_Scratch;

std::string readText(const std::string& path)
{
    std::ifstream in(path, std::ios::in | std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

/** The value of `key=` in a protocol line, or empty. */
std::string field(const std::string& line, const std::string& key)
{
    const std::size_t at = line.find(" " + key + "=");
    if (at == std::string::npos)
    {
        if (line.rfind(key + "=", 0) != 0) return std::string();
        const std::size_t end = line.find(' ');
        return line.substr(key.size() + 1U, end == std::string::npos ? std::string::npos : end - key.size() - 1U);
    }
    const std::size_t start = at + key.size() + 2U;
    const std::size_t end = line.find(' ', start);
    return line.substr(start, end == std::string::npos ? std::string::npos : end - start);
}

/** A child process with three pipes and line readers with a deadline. */
struct Driven
{
    pid_t pid = -1;
    int stdinW = -1;
    int stdoutR = -1;
    int stderrR = -1;
    std::string outBuffer;
    std::string errBuffer;

    bool start(const std::vector<std::string>& arguments)
    {
        int in[2], out[2], err[2];
        if (::pipe(in) != 0 || ::pipe(out) != 0 || ::pipe(err) != 0) return false;
        pid = ::fork();
        if (pid < 0) return false;
        if (pid == 0)
        {
            ::dup2(in[0], STDIN_FILENO);
            ::dup2(out[1], STDOUT_FILENO);
            ::dup2(err[1], STDERR_FILENO);
            for (int fd : {in[0], in[1], out[0], out[1], err[0], err[1]}) ::close(fd);
            std::vector<std::string> storage;
            storage.push_back(PF_LAUNCH_BINARY);
            for (const std::string& argument : arguments) storage.push_back(argument);
            std::vector<char*> argv;
            for (std::string& value : storage) argv.push_back(value.data());
            argv.push_back(nullptr);
            ::execv(PF_LAUNCH_BINARY, argv.data());
            ::_exit(127);
        }
        ::close(in[0]);
        ::close(out[1]);
        ::close(err[1]);
        stdinW = in[1];
        stdoutR = out[0];
        stderrR = err[0];
        return true;
    }

    /** Pump both output pipes until `buffer` holds a line or the deadline passes. */
    bool readLine(int fd, std::string& buffer, std::string& line, int timeoutMs)
    {
        const auto deadline = pf_RawClock::now() + std::chrono::milliseconds(timeoutMs);
        for (;;)
        {
            const std::size_t newline = buffer.find('\n');
            if (newline != std::string::npos)
            {
                line = buffer.substr(0, newline);
                buffer.erase(0, newline + 1U);
                return true;
            }
            const auto now = pf_RawClock::now();
            if (now >= deadline) return false;
            pollfd waiter{fd, POLLIN, 0};
            const int ready = ::poll(&waiter, 1, static_cast<int>(
                std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count()));
            if (ready <= 0) continue;
            char chunk[4096];
            const ssize_t got = ::read(fd, chunk, sizeof(chunk));
            if (got <= 0) return false;
            buffer.append(chunk, static_cast<std::size_t>(got));
        }
    }
    bool errLine(std::string& line, int timeoutMs)
    {
        line.clear();
        return readLine(stderrR, errBuffer, line, timeoutMs);
    }
    bool outLine(std::string& line, int timeoutMs)
    {
        line.clear();
        return readLine(stdoutR, outBuffer, line, timeoutMs);
    }

    /** Everything stdout has so far (non-blocking drain), appended to outBuffer. */
    std::string drainOut(int settleMs)
    {
        const auto deadline = pf_RawClock::now() + std::chrono::milliseconds(settleMs);
        while (pf_RawClock::now() < deadline)
        {
            pollfd waiter{stdoutR, POLLIN, 0};
            if (::poll(&waiter, 1, 50) <= 0) continue;
            char chunk[4096];
            const ssize_t got = ::read(stdoutR, chunk, sizeof(chunk));
            if (got <= 0) break;
            outBuffer.append(chunk, static_cast<std::size_t>(got));
        }
        return outBuffer;
    }

    void send(const std::string& line)
    {
        const std::string text = line + "\n";
        const ssize_t wrote = ::write(stdinW, text.data(), text.size());
        static_cast<void>(wrote);
    }
    void closeStdin()
    {
        if (stdinW >= 0) ::close(stdinW);
        stdinW = -1;
    }

    /** Wait for the process to exit; -1 when it did not within the deadline. */
    int waitExit(int timeoutMs)
    {
        const auto deadline = pf_RawClock::now() + std::chrono::milliseconds(timeoutMs);
        int status = 0;
        while (pf_RawClock::now() < deadline)
        {
            if (::waitpid(pid, &status, WNOHANG) == pid)
            {
                pid = -1;
                return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
            }
            pf_TestSleepFor(std::chrono::microseconds(20000));
        }
        return -1;
    }
    void closeAll()
    {
        closeStdin();
        if (stdoutR >= 0) ::close(stdoutR);
        if (stderrR >= 0) ::close(stderrR);
        stdoutR = stderrR = -1;
    }
    void killIfAlive()
    {
        if (pid > 0)
        {
            pf_TestKillChild(pid, SIGKILL);
            int status = 0;
            ::waitpid(pid, &status, 0);
            pid = -1;
        }
    }
};

/** Run pf_Launch once (probe, drain, version) and collect its streams and exit. */
struct OneShot
{
    int exitCode = -1;
    std::string out;
    std::string err;
};

OneShot runOnce(const std::vector<std::string>& arguments, int timeoutMs = 15000)
{
    OneShot result;
    Driven driven;
    if (!driven.start(arguments)) return result;
    driven.closeStdin();
    const auto deadline = pf_RawClock::now() + std::chrono::milliseconds(timeoutMs);
    bool outOpen = true;
    bool errOpen = true;
    while ((outOpen || errOpen) && pf_RawClock::now() < deadline)
    {
        pollfd fds[2] = {{driven.stdoutR, POLLIN, 0}, {driven.stderrR, POLLIN, 0}};
        if (::poll(fds, 2, 100) <= 0) continue;
        char chunk[4096];
        if (outOpen && (fds[0].revents & (POLLIN | POLLHUP)) != 0)
        {
            const ssize_t got = ::read(driven.stdoutR, chunk, sizeof(chunk));
            if (got <= 0) outOpen = false;
            else result.out.append(chunk, static_cast<std::size_t>(got));
        }
        if (errOpen && (fds[1].revents & (POLLIN | POLLHUP)) != 0)
        {
            const ssize_t got = ::read(driven.stderrR, chunk, sizeof(chunk));
            if (got <= 0) errOpen = false;
            else result.err.append(chunk, static_cast<std::size_t>(got));
        }
    }
    result.exitCode = driven.waitExit(timeoutMs);
    driven.killIfAlive();
    driven.closeAll();
    return result;
}

std::string stagingFor(const std::string& leaf)
{
    const fs::path staging = g_Scratch / ("staging-" + leaf);
    std::error_code ec;
    fs::create_directories(staging, ec);
    fs::copy_file("/bin/sh", staging / "pf_StubChild", fs::copy_options::overwrite_existing, ec);
    std::ofstream(staging / "marker.txt") << "staged\n";
    return staging.string();
}

std::vector<std::string> spawnArguments(
    const std::string& instance, const std::string& runDir, const std::string& staging,
    const std::string& onLoss, int grace, const std::string& script)
{
    return {"--spawn", "--instance", instance, "--deploy", "unit-1", "--stage-from", staging,
            "--into", runDir, "--domain", "250", "--on-loss", onLoss, "--grace", std::to_string(grace),
            "--role", "stub", "--advertise", "127.0.0.1", "--", "pf_StubChild", "-c", script};
}

std::string trimmed(std::string text)
{
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) text.pop_back();
    return text;
}

//==========================================================================
// 1 -- spawn, started, status, term; the record; the files
//==========================================================================

void testSpawnStatusTerm()
{
    std::cout << "\n-- spawn: started, status, term (SIGTERM), the record, the files --\n";
    const std::string staging = stagingFor("a");
    const std::string runDir = (g_Scratch / "runs" / "deploy-unit-1" / "a").string();

    Driven launcher;
    check(launcher.start(spawnArguments("a", runDir, staging, "drain", 3, "exec sleep 60")), "spawn: pf_Launch forked");
    std::string started;
    check(launcher.errLine(started, 10000), "spawn: a first stderr line arrived");
    check(started.rfind("started pid=", 0) == 0, "spawn: it is `started pid=...`: " + started);
    const pid_t child = static_cast<pid_t>(std::atol(field(started, "pid").c_str()));
    check(child > 0 && ::kill(child, 0) == 0, "spawn: the child pid is alive");
    checkEqual(field(started, "ticks"), std::to_string(pf_Child::readStartTicks(child)),
               "spawn: ticks are the child's /proc start ticks");
    checkEqual(field(started, "cmdline"), runDir + "/pf_StubChild", "spawn: cmdline is the executable in the copy");
    check(!field(started, "host").empty() && !field(started, "utc").empty(), "spawn: host and utc are present");

    std::error_code ec;
    check(fs::exists(runDir + "/marker.txt", ec) && fs::exists(runDir + "/pf_StubChild", ec),
          "spawn: the private copy was staged from --stage-from");
    checkEqual(trimmed(readText(runDir + "/pf_Domain_Id.ini")), "250", "spawn: pf_Domain_Id.ini carries the domain");
    checkEqual(readText(runDir + "/pf_transport.ini"),
               "[common]\nDCPSGlobalTransportConfig=$file\n\n[transport/pf_tcp]\ntransport_type=tcp\nlocal_address=127.0.0.1:\n",
               "spawn: --advertise writes pf_transport.ini in THE FORM");
    check(fs::exists(runDir + "/stdin.fifo", ec), "spawn: the stdin FIFO exists in the copy");
    check(fs::exists(runDir + ".pfl.sock", ec), "spawn: the socket <into>.pfl.sock exists");
    pf_Child::Record record;
    check(pf_Child::Record::read(runDir + ".pfl.pid", record), "spawn: the record <into>.pfl.pid reads");
    check(record.pid == child && record.startTicks == pf_Child::readStartTicks(child) &&
              record.cmdline == runDir + "/pf_StubChild" && record.instance == "a" && record.deployId == "unit-1" &&
              record.binary == "pf_StubChild" && record.serviceRole == "stub" && record.onLoss == "drain" &&
              record.wrapperPid == launcher.pid && record.wrapperStartTicks == pf_Child::readStartTicks(launcher.pid) &&
              !record.host.empty() && !record.startedUtcHost.empty() && record.socketPath == runDir + ".pfl.sock" &&
              !record.hasExit,
          "spawn: the record carries pid, startTicks, cmdline, instance, deployId, binary, role, onLoss, "
          "wrapperPid, wrapperStartTicks, host, startedUtcHost, socket and no exit");

    launcher.send("status");
    std::string reply;
    check(launcher.errLine(reply, 5000) && reply.rfind("alive pid=" + std::to_string(child), 0) == 0,
          "status: alive pid=<n> ...: " + reply);
    launcher.send("nonsense");
    check(launcher.errLine(reply, 5000) && reply == "unknown nonsense", "an unknown line answers `unknown <line>`: " + reply);

    launcher.send("term");
    check(launcher.errLine(reply, 10000) && reply.rfind("exited code=143", 0) == 0 &&
              reply.find(" signal=15") != std::string::npos && reply.find("killed=1") == std::string::npos &&
              reply.find("drainedBy=term") != std::string::npos,
          "term: `exited code=143 signal=15 drainedBy=term` (sh with sleep dies on SIGTERM): " + reply);
    checkEqual(std::to_string(launcher.waitExit(5000)), "0", "term: pf_Launch exits 0");
    check(::kill(child, 0) != 0, "term: the child is gone");
    check(!fs::exists(runDir + ".pfl.sock", ec) && !fs::exists(runDir + "/stdin.fifo", ec),
          "term: the socket and the FIFO were removed");
    check(pf_Child::Record::read(runDir + ".pfl.pid", record) && record.hasExit && record.exitCode == 143 &&
              record.exitSignal == 15 && record.drainedBy == "term" && !record.exitedUtcHost.empty(),
          "term: the record was rewritten with the exit (143, signal 15, drainedBy term, exitedUtcHost)");
    const std::string launchLog = readText(runDir + ".pfl.launch.log");
    check(launchLog.find("started pid=") != std::string::npos && launchLog.find("exited code=143") != std::string::npos,
          "the launch log on this host kept the protocol lines");
    launcher.closeAll();
}

//==========================================================================
// 2 -- the token path, and kill
//==========================================================================

void testTokenAndKill()
{
    std::cout << "\n-- term: the stdin token; kill: SIGKILL said --\n";
    const std::string staging = stagingFor("b");
    {
        const std::string runDir = (g_Scratch / "runs" / "deploy-unit-1" / "b").string();
        Driven launcher;
        // A child that IGNORES SIGTERM and blocks on its stdin: only the token
        // "1\n" into the FIFO lets it leave, with its own exit code.
        check(launcher.start(spawnArguments("b", runDir, staging, "drain", 5,
                                            "trap '' TERM; echo ready; read line; echo token=$line; exit 7")),
              "token: pf_Launch forked");
        std::string line;
        check(launcher.errLine(line, 10000) && line.rfind("started ", 0) == 0, "token: started");
        check(launcher.outLine(line, 10000) && line == "ready", "token: the child's stdout reached the bridge: " + line);
        launcher.send("term");
        check(launcher.outLine(line, 10000) && line == "token=1",
              "token: the child read the token \"1\" from its FIFO: " + line);
        check(launcher.errLine(line, 10000) && line.rfind("exited code=7", 0) == 0 &&
                  line.find("drainedBy=term") != std::string::npos && line.find("killed") == std::string::npos,
              "token: `exited code=7 drainedBy=term` -- the token path, no SIGKILL: " + line);
        checkEqual(std::to_string(launcher.waitExit(5000)), "0", "token: pf_Launch exits 0");
        launcher.closeAll();
    }
    {
        const std::string runDir = (g_Scratch / "runs" / "deploy-unit-1" / "c").string();
        Driven launcher;
        check(launcher.start(spawnArguments("c", runDir, staging, "drain", 5, "exec sleep 60")), "kill: pf_Launch forked");
        std::string line;
        check(launcher.errLine(line, 10000) && line.rfind("started ", 0) == 0, "kill: started");
        const pid_t child = static_cast<pid_t>(std::atol(field(line, "pid").c_str()));
        launcher.send("kill");
        check(launcher.errLine(line, 10000) && line.rfind("exited code=137", 0) == 0 &&
                  line.find(" signal=9") != std::string::npos && line.find(" killed=1") != std::string::npos &&
                  line.find("drainedBy=kill") != std::string::npos,
              "kill: `exited code=137 signal=9 killed=1 drainedBy=kill`: " + line);
        checkEqual(std::to_string(launcher.waitExit(5000)), "0", "kill: pf_Launch exits 0");
        check(::kill(child, 0) != 0, "kill: the child is gone");
        launcher.closeAll();
    }
    {
        // The grace: a child that ignores SIGTERM and never reads is SIGKILLed
        // after --grace seconds, and the line SAYS SO.
        const std::string runDir = (g_Scratch / "runs" / "deploy-unit-1" / "d").string();
        Driven launcher;
        check(launcher.start(spawnArguments("d", runDir, staging, "drain", 1,
                                            "trap '' TERM; while true; do sleep 1; done")),
              "grace: pf_Launch forked");
        std::string line;
        check(launcher.errLine(line, 10000) && line.rfind("started ", 0) == 0, "grace: started");
        const auto at = pf_RawClock::now();
        launcher.send("term");
        check(launcher.errLine(line, 10000) && line.rfind("exited code=137", 0) == 0 &&
                  line.find(" killed=1") != std::string::npos && line.find("drainedBy=term") != std::string::npos,
              "grace: a child that ignores SIGTERM is SIGKILLed after the grace, said: " + line);
        const long long ms = std::chrono::duration_cast<std::chrono::milliseconds>(pf_RawClock::now() - at).count();
        check(ms >= 900 && ms < 5000, "grace: the SIGKILL came after about the grace (" + std::to_string(ms) + " ms)");
        checkEqual(std::to_string(launcher.waitExit(5000)), "0", "grace: pf_Launch exits 0");
        launcher.closeAll();
    }
}

//==========================================================================
// 3 -- EOF under drain
//==========================================================================

void testEofDrain()
{
    std::cout << "\n-- EOF on the channel under --on-loss drain --\n";
    const std::string staging = stagingFor("e");
    const std::string runDir = (g_Scratch / "runs" / "deploy-unit-1" / "e").string();
    Driven launcher;
    check(launcher.start(spawnArguments("e", runDir, staging, "drain", 3, "exec sleep 60")), "eof/drain: pf_Launch forked");
    std::string line;
    check(launcher.errLine(line, 10000) && line.rfind("started ", 0) == 0, "eof/drain: started");
    const pid_t child = static_cast<pid_t>(std::atol(field(line, "pid").c_str()));
    launcher.closeStdin();
    const int exit = launcher.waitExit(10000);
    checkEqual(std::to_string(exit), "0", "eof/drain: pf_Launch exited 0 by itself after the EOF");
    check(::kill(child, 0) != 0, "eof/drain: the child is GONE -- no orphan under drain");
    const std::string launchLog = readText(runDir + ".pfl.launch.log");
    check(launchLog.find("eof_drain pid=" + std::to_string(child) + " code=143 after_ms=") != std::string::npos,
          "eof/drain: `eof_drain pid=<n> code=143 after_ms=<n> utc=<h>` in the launch log");
    pf_Child::Record record;
    check(pf_Child::Record::read(runDir + ".pfl.pid", record) && record.hasExit && record.drainedBy == "eof",
          "eof/drain: the record says drainedBy=eof");
    std::error_code ec;
    check(!fs::exists(runDir + ".pfl.sock", ec), "eof/drain: the socket was removed");
    launcher.closeAll();
}

//==========================================================================
// 4 -- EOF under keep: probe, attach with a replay, drain by hand
//==========================================================================

void testEofKeepAttach()
{
    std::cout << "\n-- EOF under --on-loss keep: the child lives, probe, attach, replay, drain --\n";
    const std::string staging = stagingFor("f");
    const std::string runDir = (g_Scratch / "runs" / "deploy-unit-1" / "f").string();
    Driven launcher;
    check(launcher.start(spawnArguments("f", runDir, staging, "keep", 3, "echo one; echo two; exec sleep 60")),
          "eof/keep: pf_Launch forked");
    std::string line;
    check(launcher.errLine(line, 10000) && line.rfind("started ", 0) == 0, "eof/keep: started");
    const pid_t child = static_cast<pid_t>(std::atol(field(line, "pid").c_str()));
    check(launcher.outLine(line, 10000) && line == "one" && launcher.outLine(line, 10000) && line == "two",
          "eof/keep: the launch bridge received `one` and `two`");
    checkEqual(readText(runDir + ".pfl.log"), "one\ntwo\n", "eof/keep: <into>.pfl.log holds the stream byte for byte");

    launcher.closeAll();   // EOF on its stdin, and its stdout/stderr pipes closed too
    pf_TestSleepFor(std::chrono::microseconds(700000));
    check(launcher.waitExit(10) == -1, "eof/keep: pf_Launch is STILL RUNNING 0.7 s after the EOF");
    check(::kill(child, 0) == 0, "eof/keep: the child is ALIVE -- untouched under keep");
    std::error_code ec;
    check(fs::exists(runDir + ".pfl.sock", ec), "eof/keep: the socket is present for the next bridge");
    check(readText(runDir + ".pfl.launch.log").find("channel lost utc=") != std::string::npos,
          "eof/keep: `channel lost utc=<h>` in the launch log");

    // --probe: alive.
    OneShot probe = runOnce({"--probe", runDir});
    check(probe.exitCode == 0 && probe.out.rfind("alive pid=" + std::to_string(child), 0) == 0,
          "probe: `alive pid=<n> ticks= cmdline=` exit 0: " + trimmed(probe.out));

    // --attach --from 4: the replay is byte for byte the log from offset 4.
    Driven attach;
    check(attach.start({"--attach", runDir, "--from", "4"}), "attach: the client forked");
    check(attach.errLine(line, 10000) && line.rfind("attached pid=" + std::to_string(child), 0) == 0 &&
              line.find("replayFrom=4") != std::string::npos && line.find("since=") != std::string::npos,
          "attach: `attached pid=<n> ... since=<startedUtcHost> replayFrom=4`: " + line);
    checkEqual(attach.drainOut(600), "two\n", "attach: the replay from offset 4 is `two\\n`, byte for byte");
    attach.send("status");
    check(attach.errLine(line, 10000) && line.rfind("alive pid=" + std::to_string(child), 0) == 0,
          "attach: `status` is bridged and answered: " + line);
    attach.send("term");
    check(attach.errLine(line, 10000) && line.rfind("exited code=143", 0) == 0 &&
              line.find("drainedBy=term") != std::string::npos,
          "attach: `term` is bridged; `exited code=143 ... drainedBy=term` comes back: " + line);
    checkEqual(std::to_string(attach.waitExit(10000)), "0", "attach: the client exits 0 after `exited`");
    checkEqual(std::to_string(launcher.waitExit(10000)), "0", "attach: the launcher exits 0 after the drain");
    check(::kill(child, 0) != 0, "attach: the child is gone");
    attach.closeAll();

    // --probe after the exit: from the record.
    probe = runOnce({"--probe", runDir});
    check(probe.exitCode == 0 && trimmed(probe.out) == "exited code=143 drainedBy=term",
          "probe: after the exit, `exited code=143 drainedBy=term` from the record, exit 0: " + trimmed(probe.out));

    // --probe of nothing: gone, exit 3.
    probe = runOnce({"--probe", (g_Scratch / "runs" / "deploy-unit-1" / "never").string()});
    check(probe.exitCode == 3 && trimmed(probe.out) == "gone", "probe: nothing there -> `gone`, exit 3");

    // --attach of an exited one: exit 3 with the record's verdict on stderr.
    OneShot late = runOnce({"--attach", runDir});
    check(late.exitCode == 3 && trimmed(late.err) == "exited code=143 drainedBy=term",
          "attach: an exited launcher -> `exited code=143 drainedBy=term` on stderr, exit 3");
}

void testDrainByHand()
{
    std::cout << "\n-- --drain: the operator ends a kept launcher by hand --\n";
    const std::string staging = stagingFor("g");
    const std::string runDir = (g_Scratch / "runs" / "deploy-unit-1" / "g").string();
    Driven launcher;
    check(launcher.start(spawnArguments("g", runDir, staging, "keep", 3, "exec sleep 60")), "drain: pf_Launch forked");
    std::string line;
    check(launcher.errLine(line, 10000) && line.rfind("started ", 0) == 0, "drain: started");
    const pid_t child = static_cast<pid_t>(std::atol(field(line, "pid").c_str()));
    launcher.closeAll();
    pf_TestSleepFor(std::chrono::microseconds(400000));
    check(::kill(child, 0) == 0, "drain: the child lives on after the channel's EOF (keep)");

    OneShot drain = runOnce({"--drain", runDir});
    check(drain.exitCode == 0 && drain.out.rfind("exited code=143", 0) == 0 && drain.out.find("drainedBy=term") != std::string::npos,
          "drain: `pf_Launch --drain` prints `exited code=143 ... drainedBy=term`, exit 0: " + trimmed(drain.out));
    checkEqual(std::to_string(launcher.waitExit(10000)), "0", "drain: the launcher exited 0");
    check(::kill(child, 0) != 0, "drain: the child is gone");

    drain = runOnce({"--drain", runDir});
    check(drain.exitCode == 3 && trimmed(drain.out) == "exited code=143 drainedBy=term",
          "drain: a second --drain prints the record's exit and exits 3");
}

void testVersionAndUsage()
{
    std::cout << "\n-- --version, and a refused argument --\n";
    OneShot version = runOnce({"--version"});
    checkEqual(trimmed(version.out), std::string("pf_Launch ") + PF_BUILD_STAMP, "--version: `pf_Launch <commit>`");
    check(version.exitCode == 0, "--version: exit 0");
    OneShot bad = runOnce({"--spawn", "--instance", "x"});
    check(bad.exitCode == 2 && bad.err.find("--spawn needs") != std::string::npos,
          "an incomplete --spawn is refused by name, exit 2");
    OneShot loss = runOnce({"--spawn", "--instance", "x", "--deploy", "d", "--stage-from", "/s", "--into", "/i",
                            "--on-loss", "maybe", "--", "b"});
    check(loss.exitCode == 2 && loss.err.find("--on-loss must be keep or drain") != std::string::npos,
          "an --on-loss other than keep or drain is refused by name");
}

} // namespace

//==========================================================================
// --env NAME=VALUE reaches the CHILD's environment only
//==========================================================================

void testEnvReachesTheChildOnly()
{
    std::cout << "\n-- --env: the child sees NAME; pf_Launch's own environ does not --\n";
    const std::string staging = stagingFor("env");
    const std::string runDir = (g_Scratch / "runs" / "deploy-unit-1" / "env").string();

    std::vector<std::string> arguments = spawnArguments("env", runDir, staging, "drain", 3,
                                                        "echo \"ENV_SEEN=$PF_NET4B_UNIT\"; exec sleep 60");
    // `--env` goes before `--`, as the conductor places it.
    const std::vector<std::string>::iterator dash = std::find(arguments.begin(), arguments.end(), std::string("--"));
    arguments.insert(dash, {"--env", "PF_NET4B_UNIT=marker-7"});

    Driven launcher;
    check(launcher.start(arguments), "env: pf_Launch forked with --env PF_NET4B_UNIT=marker-7");
    std::string started;
    check(launcher.errLine(started, 10000) && started.rfind("started pid=", 0) == 0, "env: started: " + started);
    const pid_t child = static_cast<pid_t>(std::atol(field(started, "pid").c_str()));

    // The child's stdout is relayed into <runDir>.pfl.log: the marker arrives there.
    std::string log;
    for (int waited = 0; waited < 100; ++waited)
    {
        log = readText(runDir + ".pfl.log");
        if (log.find("ENV_SEEN=marker-7") != std::string::npos) break;
        pf_TestSleepFor(std::chrono::microseconds(50000));
    }
    check(log.find("ENV_SEEN=marker-7") != std::string::npos, "env: the child's environment carries PF_NET4B_UNIT=marker-7 (its stream says so)");

    // pf_Launch's OWN environment does not.
    const std::string launcherEnviron = readText("/proc/" + std::to_string(launcher.pid) + "/environ");
    check(launcherEnviron.find("PF_NET4B_UNIT=") == std::string::npos,
          "env: /proc/<pf_Launch pid>/environ carries no PF_NET4B_UNIT (set in the child at the fork, never here)");
    check(child > 0 && readText("/proc/" + std::to_string(child) + "/environ").find("PF_NET4B_UNIT=marker-7") != std::string::npos,
          "env: /proc/<child pid>/environ carries it");

    launcher.send("term");
    std::string exited;
    check(launcher.errLine(exited, 10000) && exited.rfind("exited ", 0) == 0, "env: term ends it: " + exited);
    checkEqual(std::to_string(launcher.waitExit(5000)), "0", "env: pf_Launch exits 0");
    launcher.closeAll();
}

long long msSince(const pf_RawClock::time_point& from)
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(pf_RawClock::now() - from).count();
}

// THE FINAL DRAIN IS BOUNDED: a child that exits leaving a helper writing to
// its output every 100 ms does not hold the exit record past the drain's bound.
void testFinalDrainBounded()
{
    std::cout << "\n-- the final drain ends while a descendant still writes --\n";
    const std::string staging = stagingFor("fd");
    const std::string runDir = (g_Scratch / "runs" / "deploy-unit-1" / "fd").string();
    const std::string helperPid = (g_Scratch / "fd_helper.pid").string();
    Driven launcher;
    check(launcher.start(spawnArguments("fd", runDir, staging, "keep", 3,
              "sh -c 'echo $$ > " + helperPid + "; while :; do echo tick; sleep 0.1; done' & exit 0")),
          "drain: pf_Launch forked");
    std::string line;
    check(launcher.errLine(line, 10000) && line.rfind("started ", 0) == 0, "drain: started");
    const auto t0 = pf_RawClock::now();
    bool exited = false;
    while (!exited && msSince(t0) < 12000 && launcher.errLine(line, static_cast<int>(12000 - msSince(t0))))
    {
        exited = (line.rfind("exited code=", 0) == 0);
    }
    const long long tookMs = msSince(t0);
    check(exited && tookMs < 6000, "drain: the exit record comes within the drain's bound while a descendant "
                                   "still writes (" + std::to_string(tookMs) + " ms)");
    long helper = 0;
    std::ifstream(helperPid) >> helper;
    if (helper > 0) ::kill(static_cast<pid_t>(helper), SIGKILL);
    launcher.killIfAlive();
    launcher.closeAll();
}

// A CLIENT THAT STOPS READING LOSES THE BRIDGE: the child floods its output,
// nobody reads the launcher's, and the launcher still answers a probe on its
// socket -- its one loop is not held by the write.
void testSilentReaderLosesTheBridge()
{
    std::cout << "\n-- a client that stops reading loses the bridge, not the launcher --\n";
    const std::string staging = stagingFor("sr");
    const std::string runDir = (g_Scratch / "runs" / "deploy-unit-1" / "sr").string();
    Driven launcher;
    check(launcher.start(spawnArguments("sr", runDir, staging, "keep", 3,
              "while :; do printf '%065536d\\n' 0; done")),
          "silent: pf_Launch forked");
    std::string line;
    check(launcher.errLine(line, 10000) && line.rfind("started ", 0) == 0, "silent: started");
    const pid_t child = static_cast<pid_t>(std::atol(field(line, "pid").c_str()));
    // nobody reads the launcher's stdout from here on
    pf_TestSleepFor(std::chrono::seconds(4));
    const std::string probe = "timeout 10 '" + std::string(PF_LAUNCH_BINARY) + "' --probe '" + runDir + "' 2>&1";
    std::string answer;
    if (FILE* pipe = ::popen(probe.c_str(), "r"))
    {
        char buffer[512];
        while (std::fgets(buffer, sizeof(buffer), pipe) != nullptr) answer += buffer;
        ::pclose(pipe);
    }
    check(answer.find("alive") != std::string::npos,
          "silent: the launcher answers its probe while its client reads nothing (" + trimmed(answer) + ")");
    if (child > 0) ::kill(child, SIGKILL);
    launcher.killIfAlive();
    launcher.closeAll();
}

// THE SOCKET IS AT THE RUN DIRECTORY AS GIVEN: a run directory reached through a link to a directory whose own path
// is long -- its canonical socket path over AF_UNIX's 107 bytes, the given one within them -- is served, its socket
// bound and probed at the given path: the bytes the deploy plan measured.
void testLinkedRunDirectory()
{
    std::cout << "\n-- a run directory reached through a link: the socket is measured and bound as given --\n";
    const std::string staging = stagingFor("ln");
    fs::path target = g_Scratch / "long";
    while ((target / "deploy-unit-1" / "ln.pfl.sock").string().size() <= 120U) target /= "a_segment_of_a_long_path";
    std::error_code ec;
    fs::create_directories(target / "deploy-unit-1", ec);
    const fs::path link = g_Scratch / "ln";
    fs::create_directory_symlink(target, link, ec);
    const std::string runDir = (link / "deploy-unit-1" / "ln").string();
    const std::size_t given = (runDir + ".pfl.sock").size();
    const std::size_t canonical = ((target / "deploy-unit-1" / "ln").string() + ".pfl.sock").size();
    check(given <= 107U && canonical > 107U, "linked: the given socket path is " + std::to_string(given) +
                                                 " bytes, the canonical one " + std::to_string(canonical));
    Driven launcher;
    check(launcher.start(spawnArguments("ln", runDir, staging, "keep", 3, "sleep 30")), "linked: pf_Launch forked");
    std::string line;
    const bool started = launcher.errLine(line, 10000) && line.rfind("started ", 0) == 0;
    check(started, "linked: started, its socket bound at the given path (" + trimmed(line) + ")");
    struct stat socketInfo{};
    check(::lstat((runDir + ".pfl.sock").c_str(), &socketInfo) == 0 && S_ISSOCK(socketInfo.st_mode),
          "linked: the socket is at the given path");
    const pid_t child = started ? static_cast<pid_t>(std::atol(field(line, "pid").c_str())) : 0;
    // the launch channel ends (kept: the launcher stays), so the probe finds no bridge attached
    launcher.closeAll();
    pf_TestSleepFor(std::chrono::microseconds(700000));
    check(launcher.waitExit(10) == -1, "linked: pf_Launch is still running after its channel ended");
    const std::string probe = "timeout 10 '" + std::string(PF_LAUNCH_BINARY) + "' --probe '" + runDir + "' 2>&1";
    std::string answer;
    if (FILE* pipe = ::popen(probe.c_str(), "r"))
    {
        char buffer[512];
        while (std::fgets(buffer, sizeof(buffer), pipe) != nullptr) answer += buffer;
        ::pclose(pipe);
    }
    check(answer.find("alive") != std::string::npos,
          "linked: a probe through the given path is answered (" + trimmed(answer) + ")");
    if (child > 0) ::kill(child, SIGKILL);
    launcher.killIfAlive();
    launcher.closeAll();
}

// AN ATTACH CLIENT HEARS ITS COMMANDS UNDER OUTPUT: the child floods its
// output, the client relays it (drained here as it comes), and a `term` sent
// through the client still reaches the launcher.
// AN ATTACH CLIENT HEARS ITS COMMANDS UNDER OUTPUT: the child floods its output (64 kB lines without a pause), the
// client relays it and its own output is read as a slow terminal reads it (4 kB every 10 ms, far below what the child
// writes, so the client is always behind and the launcher always has backlog for it), and a `term` sent through the
// client still reaches the launcher: its child is gone within the drain's 3 s and well before 12 s. Both sides ran: the
// slow reader read relayed output.
void testAttachHearsItsCommands()
{
    std::cout << "\n-- an attach client's commands reach the launcher while output floods --\n";
    const std::string staging = stagingFor("ac");
    const std::string runDir = (g_Scratch / "runs" / "deploy-unit-1" / "ac").string();
    Driven launcher;
    check(launcher.start(spawnArguments("ac", runDir, staging, "keep", 3,
              "while :; do printf '%065536d\\n' 0; done")),
          "flood: pf_Launch forked");
    std::string line;
    check(launcher.errLine(line, 10000) && line.rfind("started ", 0) == 0, "flood: started");
    const pid_t child = static_cast<pid_t>(std::atol(field(line, "pid").c_str()));
    launcher.closeAll();   // the launch bridge is lost under keep; the socket waits for the next
    pf_TestSleepFor(std::chrono::microseconds(700000));
    Driven attach;
    check(attach.start({"--attach", runDir}), "flood: the attach client forked");
    std::atomic<bool> draining(true);
    std::atomic<long long> relayed(0);
    std::thread drainer([&attach, &draining, &relayed]() {
        char chunk[4096];
        while (draining.load())
        {
            pollfd waiter{attach.stdoutR, POLLIN, 0};
            if (::poll(&waiter, 1, 50) > 0)
            {
                const ssize_t got = ::read(attach.stdoutR, chunk, sizeof(chunk));
                if (got <= 0) break;
                relayed += got;
            }
            pf_TestSleepFor(std::chrono::milliseconds(10));
        }
    });
    pf_TestSleepFor(std::chrono::seconds(1));
    attach.send("term");
    bool exited = false;
    const auto t0 = pf_RawClock::now();
    while (!exited && msSince(t0) < 12000)
    {
        exited = child > 0 && ::kill(child, 0) != 0 && errno == ESRCH;
        if (!exited) pf_TestSleepFor(std::chrono::milliseconds(100));
    }
    const long long tookMs = msSince(t0);
    draining.store(false);
    drainer.join();
    std::cout << "      relayed=" << relayed.load() << " bytes; the child gone after " << tookMs << " ms\n";
    check(relayed.load() > 0, "flood: the client relayed the child's output to its slow reader");
    check(exited, "flood: `term` sent through the client reached the launcher while output flooded (its child is gone)");
    if (child > 0) ::kill(child, SIGKILL);
    attach.killIfAlive();
    attach.closeAll();
    launcher.killIfAlive();
}

int main(int argc, char* argv[])
{
    g_Scratch = fs::temp_directory_path() / ("pf_launch_tests_" + std::to_string(static_cast<long>(::getpid())));
    std::error_code ec;
    fs::remove_all(g_Scratch, ec);
    fs::create_directories(g_Scratch, ec);
    std::cout << "pf_Launch_Tests -- " << PF_LAUNCH_BINARY << " -- scratch " << g_Scratch << "\n";

    const std::string which = (argc > 1) ? argv[1] : "all";
    if (which == "final_drain") testFinalDrainBounded();
    else if (which == "silent_reader") testSilentReaderLosesTheBridge();
    else if (which == "linked_path") testLinkedRunDirectory();
    else if (which == "attach_commands") testAttachHearsItsCommands();
    else if (which != "all")
    {
        std::cout << "unknown case '" << which << "'\n";
        return 2;
    }
    else
    {
        testVersionAndUsage();
        testSpawnStatusTerm();
        testTokenAndKill();
        testEofDrain();
        testEofKeepAttach();
        testDrainByHand();
        testEnvReachesTheChildOnly();
        testFinalDrainBounded();
        testSilentReaderLosesTheBridge();
        testLinkedRunDirectory();
        testAttachHearsItsCommands();
    }

    fs::remove_all(g_Scratch, ec);
    std::cout << "\nchecks=" << g_Checks << " failures=" << g_Failures << "\n";
    return g_Failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
