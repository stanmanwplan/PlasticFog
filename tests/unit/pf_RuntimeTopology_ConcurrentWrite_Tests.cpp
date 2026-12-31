//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_RuntimeTopology_ConcurrentWrite_Tests.cpp -- the runtime topology's snapshot writers are ordered: an older revision never replaces a newer one (rename and
// flock wrapped at link time to interleave them).
#include "pf_RuntimeTopology.h"

#include <cerrno>
#include <cstdlib>
#include <iostream>
#include <string>
#include <sys/file.h>
#include <sys/wait.h>
#include <unistd.h>

namespace
{
int pf_writer = 0;
int pf_ready[2];
int pf_release[2];
int pf_boundary[2];

void pf_require(bool pf_ok, const char* pf_name)
{
    if (!pf_ok)
    {
        std::cerr << pf_name << "=failed\n";
        std::exit(1);
    }
}

void pf_send(int pf_fd, char pf_token)
{
    ssize_t pf_count;
    do { pf_count = ::write(pf_fd, &pf_token, 1U); }
    while (pf_count < 0 && errno == EINTR);
    pf_require(pf_count == 1, "pipe_write");
}

char pf_receive(int pf_fd)
{
    char pf_token = 0;
    ssize_t pf_count;
    do { pf_count = ::read(pf_fd, &pf_token, 1U); }
    while (pf_count < 0 && errno == EINTR);
    pf_require(pf_count == 1, "pipe_read");
    return pf_token;
}

pf_RuntimeTopologySummary pf_summary(std::uint64_t pf_revision)
{
    pf_RuntimeTopologySummary pf_value;
    pf_value.problemId = "p";
    pf_value.correlationId = "campaign";
    pf_value.revision = pf_revision;
    return pf_value;
}
}

extern "C" int __real_rename(const char*, const char*);
extern "C" int __real_flock(int, int);

extern "C" int __wrap_rename(const char* pf_from, const char* pf_to)
{
    if (pf_writer == 1)
    {
        pf_send(pf_ready[1], 'r');
        pf_receive(pf_release[0]);
    }
    const int pf_result = __real_rename(pf_from, pf_to);
    if (pf_writer == 2) pf_send(pf_boundary[1], 'r');
    return pf_result;
}

// The newer writer's first exclusive request is the boundary the parent waits for. The writer's wait is bounded, so it
// asks without blocking and asks again; only its first request is signalled.
extern "C" int __wrap_flock(int pf_fd, int pf_operation)
{
    static bool pf_signalled = false;
    if (pf_writer == 2 && (pf_operation & LOCK_EX) != 0 && !pf_signalled)
    {
        pf_signalled = true;
        pf_send(pf_boundary[1], 'l');
    }
    return __real_flock(pf_fd, pf_operation);
}

int main()
{
    ::alarm(20U);
    char pf_directory[] = "/tmp/pf-topology-order-XXXXXX";
    pf_require(::mkdtemp(pf_directory) != nullptr, "temp_directory");
    const std::string pf_path = std::string(pf_directory) + "/snapshot.json";
    pf_require(static_cast<bool>(pf_RuntimeTopology::writeFile(pf_path, pf_summary(1U))), "initial_write");
    pf_require(::pipe(pf_ready) == 0, "ready_pipe");
    pf_require(::pipe(pf_release) == 0, "release_pipe");
    pf_require(::pipe(pf_boundary) == 0, "boundary_pipe");
    const pid_t pf_older = ::fork();
    pf_require(pf_older >= 0, "older_fork");
    if (pf_older == 0)
    {
        ::alarm(15U);
        pf_writer = 1;
        std::uint64_t pf_standing = 0U;
        const bool pf_ok = static_cast<bool>(pf_RuntimeTopology::writeFileUnlessNewer(
            pf_path, pf_summary(1U), pf_standing));
        ::_exit(pf_ok ? 0 : 2);
    }
    pf_receive(pf_ready[0]);
    const pid_t pf_newer = ::fork();
    pf_require(pf_newer >= 0, "newer_fork");
    if (pf_newer == 0)
    {
        ::alarm(15U);
        pf_writer = 2;
        std::uint64_t pf_standing = 0U;
        const bool pf_ok = static_cast<bool>(pf_RuntimeTopology::writeFileUnlessNewer(
            pf_path, pf_summary(2U), pf_standing));
        ::_exit(pf_ok ? 0 : 2);
    }
    pf_receive(pf_boundary[0]);
    pf_send(pf_release[1], 'g');
    int pf_oldStatus = 0;
    int pf_newStatus = 0;
    pf_require(::waitpid(pf_older, &pf_oldStatus, 0) == pf_older, "older_wait");
    pf_require(::waitpid(pf_newer, &pf_newStatus, 0) == pf_newer, "newer_wait");
    pf_RuntimeTopologySummary pf_final;
    pf_ProblemInput_Report pf_report;
    pf_require(static_cast<bool>(pf_RuntimeTopology::readFile(pf_path, pf_final, pf_report)), "final_read");
    const int pf_oldExit = WIFEXITED(pf_oldStatus) ? WEXITSTATUS(pf_oldStatus) : -1;
    const int pf_newExit = WIFEXITED(pf_newStatus) ? WEXITSTATUS(pf_newStatus) : -1;
    std::cout << "older_exit=" << pf_oldExit << " newer_exit=" << pf_newExit
              << " final_revision=" << pf_final.revision << '\n';
    ::unlink(pf_path.c_str());
    ::unlink((pf_path + ".lock").c_str());
    ::rmdir(pf_directory);
    return pf_oldExit == 0 && pf_newExit == 0 && pf_final.revision == 2U ? 0 : 1;
}
