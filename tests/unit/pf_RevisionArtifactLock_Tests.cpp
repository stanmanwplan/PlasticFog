//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_RevisionArtifactLock_Tests.cpp -- the revision artifacts' lock survives its holder's crash: with the holder
// killed, the next writer takes the lock within 5 s; and a writer waits for another's lock a bounded time: with the
// lock held by another process for good, a writer allowed 300 ms refuses after at least 300 ms (and well before ten
// seconds), naming the lock's path and the process holding it.
//   pf_RevisionArtifactLock_Tests <a snapshot path> [bounded]
#include "pf_Clock.h"
#include "pf_RevisionArtifactLock.h"
#include <chrono>
#include <csignal>
#include <iostream>
#include <string>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <unistd.h>

// the lock held by a child for good, a second writer bounded to 300 ms
int pf_boundedWait(const char* pf_snapshot)
{
    int pf_ready[2];
    if (::pipe(pf_ready) != 0) return 2;
    const pid_t pf_parent = ::getpid();
    const pid_t pf_child = ::fork();
    if (pf_child < 0) return 2;
    if (pf_child == 0)
    {
        // the holder ends with this test whatever ends it -- its alarm included -- so the lock and the test's output
        // are never held after the test is gone
        ::prctl(PR_SET_PDEATHSIG, SIGKILL);
        if (::getppid() != pf_parent) ::_exit(2);
        ::close(pf_ready[0]);
        const pf_RevisionArtifactLock pf_lock(pf_snapshot);
        const char pf_state = pf_lock.ownsLock() ? '1' : '0';
        if (::write(pf_ready[1], &pf_state, 1) != 1) ::_exit(2);
        for (;;) ::pause();
    }
    ::close(pf_ready[1]);
    char pf_state = '0';
    const ssize_t pf_count = ::read(pf_ready[0], &pf_state, 1);
    if (pf_count != 1 || pf_state != '1') { ::kill(pf_child, SIGKILL); ::waitpid(pf_child, nullptr, 0); return 2; }
    ::alarm(20);
    const pf_RawClock::time_point pf_started = pf_RawClock::now();
    const pf_RevisionArtifactLock pf_second(pf_snapshot, std::chrono::milliseconds(300));
    const long long pf_waited = std::chrono::duration_cast<std::chrono::milliseconds>(
        pf_RawClock::now() - pf_started).count();
    ::alarm(0);
    const std::string pf_text = pf_second.errorText();
    ::kill(pf_child, SIGKILL);
    ::waitpid(pf_child, nullptr, 0);
    const bool pf_namesPath = pf_text.find(std::string(pf_snapshot) + ".lock") != std::string::npos;
    const bool pf_namesHolder = pf_text.find("process " + std::to_string(pf_child)) != std::string::npos;
    std::cout << "second_owns=" << (pf_second.ownsLock() ? 1 : 0) << " waited_out=" << (pf_second.waitedOut() ? 1 : 0)
              << " waited_ms=" << pf_waited << " names_path=" << (pf_namesPath ? 1 : 0) << " names_holder="
              << (pf_namesHolder ? 1 : 0) << " text=" << pf_text << '\n';
    return (!pf_second.ownsLock() && pf_second.waitedOut() && pf_waited >= 300 && pf_waited < 9000 && pf_namesPath
            && pf_namesHolder) ? 0 : 1;
}

int main(int pf_argc, char** pf_argv)
{
    if (pf_argc == 3 && std::string(pf_argv[2]) == "bounded") return pf_boundedWait(pf_argv[1]);
    if (pf_argc != 2) return 2;
    int pf_ready[2];
    if (::pipe(pf_ready) != 0) return 2;
    const pid_t pf_child = ::fork();
    if (pf_child < 0) return 2;
    if (pf_child == 0)
    {
        ::close(pf_ready[0]);
        const pf_RevisionArtifactLock pf_lock(pf_argv[1]);
        const char pf_state = pf_lock.ownsLock() ? '1' : '0';
        if (::write(pf_ready[1], &pf_state, 1) != 1) ::_exit(2);
        for (;;) ::pause();
    }
    ::close(pf_ready[1]);
    char pf_state = '0';
    const ssize_t pf_count = ::read(pf_ready[0], &pf_state, 1);
    const int pf_killed = ::kill(pf_child, SIGKILL);
    int pf_status = 0;
    const pid_t pf_waited = ::waitpid(pf_child, &pf_status, 0);
    if (pf_count != 1 || pf_state != '1' || pf_killed != 0 || pf_waited != pf_child) return 2;
    ::alarm(5);
    const pf_RevisionArtifactLock pf_recovered(pf_argv[1]);
    ::alarm(0);
    std::cout << "lock_reacquired=" << (pf_recovered.ownsLock() ? 1 : 0) << '\n';
    return pf_recovered.ownsLock() ? 0 : 1;
}
