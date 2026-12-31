//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// THE CHILD MODULE: one spelling of what a parent
// does to a PlasticFog service process, used by BOTH the conductor's
// supervisor (pf_Conductor_Supervisor.cpp, the `local` provider) and
// pf_Launch (the service's parent on a remote host, or on this host under the
// `launch` provider). One module, so the drain, the identity check, the
// private copy and the pid record cannot drift between the two.
//
//   THE PRIVATE COPY   stageDirectory(): a copy of the staged service
//                      directory, the binary made executable,
//                      pf_Domain_Id.ini written (one line, LF), -- when an
//                      address is given -- pf_transport.ini in THE FORM
//                      (local_address=<address>: as the one TCP
//                      transport; never -DCPSDefaultAddress), and -- when a
//                      service id is given (the plan's stageServiceId,
//                      pf_Launch's --stage-id) -- the copy's
//                      pf_Subprob_Service_Id.ini rewritten whole to that id:
//                      a document-named subproblem's identity, never a
//                      master's.
//   THE SPAWN          spawn(): fork, chdir into the copy, stdin on the fd the
//                      parent holds (a pipe or a FIFO: the services block in
//                      `cin >>` and EOF would spin them), stdout and stderr
//                      where the parent says, GLIBC_TUNABLES for a master,
//                      exec through `stdbuf -oL -eL` (the services' cout is
//                      block-buffered when redirected; stdbuf execs, so the
//                      pid stays the fork's and argv[0] settles to the
//                      service), then the identity facts: the start ticks
//                      (/proc/<pid>/stat field 22) and the cmdline waited for.
//   THE IDENTITY       identityMatches(): pid + start ticks + argv[0], read
//                      out of /proc at the moment of a signal -- the whole of
//                      the never-signal-what-is-not-ours rule.
//   THE DRAIN          its three stages as functions: signalTerm() (SIGTERM,
//                      then the token "1\n" into the held stdin), reap()
//                      (waitpid WNOHANG) and killAndReap() (SIGKILL, said).
//                      The supervisor runs the stages across its children
//                      with one grace; pf_Launch runs them on its one child.
//   THE RECORD         Record: the pid file the supervisor writes beside a
//                      child (its eight fields) and the record pf_Launch writes beside
//                      its copy (`<into>.pfl.pid`, the same fields and the
//                      launcher's own: host, wrapperPid, wrapperStartTicks,
//                      startedUtcHost, onLoss, socket; the exit once it has
//                      one). Fields that are not set are not written.
//
// DDS-free: pf_Json, std and POSIX, nothing else.

#pragma once

#include "pf_Json.h"

#include <cstdint>
#include <string>
#include <vector>

#include <sys/types.h>

namespace pf_Child
{

/** "%Y-%m-%dT%H:%M:%SZ", this host's clock. */
std::string nowUtc();

/** "%Y-%m-%dT%H:%M:%S.mmmZ", this host's clock. */
std::string nowUtcMillis();

std::string readWholeFile(const std::string& path);

/** gethostname(), empty when it cannot be read. */
std::string hostName();

//---------------------------------------------------------------------------
// Identity
//---------------------------------------------------------------------------

/** /proc/<pid>/stat field 22.  0 when the process is gone. */
unsigned long long readStartTicks(pid_t pid);

/** /proc/<pid>/cmdline argv[0].  Empty when the process is gone. */
std::string readCmdline(pid_t pid);

/** pid alive AND its start ticks AND (when given) its argv[0] as recorded. */
bool identityMatches(pid_t pid, unsigned long long startTicks, const std::string& cmdline);

/**
 * Wait for a freshly forked child to have EXEC'd the program asked for:
 * /proc/<pid>/cmdline is the PARENT's argv until execv replaces the image.
 */
bool awaitCmdline(pid_t pid, const std::string& expected, int milliseconds);

//---------------------------------------------------------------------------
// Staging
//---------------------------------------------------------------------------

/** THE FORM's transport file for an address (tests/e2e/lib.sh pf_lib_address_args). */
std::string transportFileText(const std::string& address);

/**
 * The private copy of `from` under `into` (removed first), `binary` made
 * executable, pf_Domain_Id.ini `<domain>`, and pf_transport.ini in THE FORM
 * when `advertiseAddress` is not empty. When `serviceId` is not zero the
 * copy's pf_Subprob_Service_Id.ini is rewritten whole to it -- the bare
 * decimal, one line, LF, the template file's own shape -- and a copy holding
 * no such file is refused by name (its template is not a subproblem's); no
 * other id file is ever written. `label` names the instance in the errors,
 * which are the supervisor's own words.
 */
bool stageDirectory(
    const std::string& from,
    const std::string& into,
    const std::string& binary,
    int domain,
    const std::string& advertiseAddress,
    const std::string& label,
    std::string& error,
    std::uint64_t serviceId = 0U);

//---------------------------------------------------------------------------
// Spawning
//---------------------------------------------------------------------------

/**
 * The malloc tunables a MASTER is launched
 * under -- glibc.malloc.arena_max=1:glibc.malloc.trim_threshold=131072 for
 * pf_RmpService unless the operator's environment sets GLIBC_TUNABLES or
 * MALLOC_ARENA_MAX; empty for every other binary.
 */
std::string mallocTunables(const std::string& binary, bool operatorSetsTunables, bool operatorSetsArenaMax);

struct SpawnRequest
{
    /** The child's working directory (its private copy). */
    std::string workingDirectory;

    /** The executable: argv[0], and the cmdline waited for. */
    std::string executable;
    std::vector<std::string> arguments;

    /** dup2'd onto the child's stdin; -1 means /dev/null. The parent keeps its own copy. */
    int stdinFd = -1;

    /** dup2'd onto stdout and, when stderrFd is -1, onto stderr; -1 leaves the parent's. */
    int stdoutFd = -1;
    int stderrFd = -1;

    /** GLIBC_TUNABLES for the child when not empty. */
    std::string mallocTunables;

    /** Descriptors the child closes before exec (the parent's ends of its pipes). */
    std::vector<int> closeInChild;

    /** Set in the CHILD between fork and exec (setenv), never in the parent. */
    std::vector<std::pair<std::string, std::string>> environment;
};

struct SpawnResult
{
    pid_t pid = -1;
    unsigned long long startTicks = 0ULL;

    /** The executable, as the identity check compares it. */
    std::string cmdline;

    /** awaitCmdline() saw argv[0] settle within its wait. */
    bool cmdlineSettled = false;
};

/** fork and exec through `stdbuf -oL -eL`; false with a diagnosis when fork fails. */
bool spawn(const SpawnRequest& request, SpawnResult& result, std::string& error);

//---------------------------------------------------------------------------
// The drain's stages
//---------------------------------------------------------------------------

struct ExitStatus
{
    bool exited = false;
    int exitCode = 0;
    int signal = 0;
};

/** Stage 1: SIGTERM, then the token "1\n" into the held stdin (when the fd is >= 0). */
void signalTerm(pid_t pid, int stdinWriteFd);

/** Stage 2's poll: waitpid WNOHANG; true when the child is reaped (exitCode 128+signal for a signal). */
bool reap(pid_t pid, ExitStatus& status);

/** Stage 3: SIGKILL and a blocking waitpid; status says SIGKILL (137). */
void killAndReap(pid_t pid, ExitStatus& status);

//---------------------------------------------------------------------------
// The record
//---------------------------------------------------------------------------

struct Record
{
    // The supervisor's eight fields, as its pid file always wrote them.
    pid_t pid = 0;
    unsigned long long startTicks = 0ULL;
    std::string cmdline;
    std::string instance;
    std::string binary;
    std::string serviceRole;
    std::string deployId;
    std::string startedUtc;

    // A channel's record (the supervisor's, for launch and ssh).
    std::string provider;
    std::string host;
    std::string address;
    std::string sshTarget;
    std::string envScript;
    std::string launcher;
    std::string remoteRunDir;
    std::string onLoss;
    pid_t channelPid = 0;
    unsigned long long channelStartTicks = 0ULL;
    pid_t remotePid = 0;
    unsigned long long remoteStartTicks = 0ULL;
    std::string remoteCmdline;

    // pf_Launch's own (`<into>.pfl.pid`).
    pid_t wrapperPid = 0;
    unsigned long long wrapperStartTicks = 0ULL;
    std::string startedUtcHost;
    std::string socketPath;

    // The exit, once there is one.
    bool hasExit = false;
    int exitCode = 0;
    int exitSignal = 0;
    bool killed = false;
    std::string drainedBy;
    std::string exitedUtcHost;

    pf_JsonValue toJson() const;
    static bool fromJson(const pf_JsonValue& value, Record& record);
    bool write(const std::string& path) const;
    static bool read(const std::string& path, Record& record);
};

} // namespace pf_Child
