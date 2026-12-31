//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_ExitGuard_Tests.cpp -- after the point of no return the process ends with the code it is ending with, whatever
// the vendor's shutdown does: each case runs in a child armed with code 7, and the child's exit status and its one
// PF_EXIT record line are read back.
//   segv        a SIGSEGV inside the shutdown          -> 7, outcome=signal signal=11
//   abort       an abort() inside it (glibc's way out)  -> 7, outcome=signal signal=6
//   hang        it never returns, limit 300 ms         -> 7 after at least 300 ms and well before 3 s, limit_reached
//   completed   it returns after 50 ms                  -> the process goes on (it returns 3), outcome=completed ms>=50
//   after       a SIGSEGV after it returned (the static destruction that follows) -> 7, two records: completed, signal
//   exception   it throws                               -> the process goes on (3), outcome=exception
//   pf_ExitGuard_Tests <case>

#include "pf_Clock.h"
#include "pf_ExitGuard.h"
#include "tests/unit/pf_TestSleep.h"

#include <chrono>
#include <cstdio>
#include <iostream>
#include <stdexcept>
#include <string>
#include <sys/wait.h>
#include <unistd.h>

namespace
{
int g_Failures = 0;

void check(bool condition, const std::string& what)
{
    if (!condition) ++g_Failures;
    std::cout << (condition ? "ok    " : "FAIL  ") << what << "\n";
}

// Runs `body` in a child whose stdout is a pipe; returns its exit status (-1 for a signal) and what it wrote.
int inChild(void (*body)(), std::string& output, long long& tookMs)
{
    int pipeFds[2];
    if (::pipe(pipeFds) != 0) return -2;
    const auto started = pf_RawClock::now();
    const pid_t child = ::fork();
    if (child == 0)
    {
        ::dup2(pipeFds[1], STDOUT_FILENO);
        ::close(pipeFds[0]);
        ::close(pipeFds[1]);
        body();
        std::cout.flush();
        ::_exit(3);
    }
    ::close(pipeFds[1]);
    char buffer[4096];
    ssize_t got;
    while ((got = ::read(pipeFds[0], buffer, sizeof(buffer))) > 0) output.append(buffer, static_cast<std::size_t>(got));
    ::close(pipeFds[0]);
    int status = 0;
    ::waitpid(child, &status, 0);
    tookMs = std::chrono::duration_cast<std::chrono::milliseconds>(pf_RawClock::now() - started).count();
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

void caseSegv()
{
    pf_ExitGuard::arm(7, "test");
    pf_ExitGuard::runVendorShutdown([]() { std::raise(SIGSEGV); }, std::chrono::milliseconds(5000));
}

void caseAbort()
{
    pf_ExitGuard::arm(7, "test");
    pf_ExitGuard::runVendorShutdown([]() { std::abort(); }, std::chrono::milliseconds(5000));
}

void caseHang()
{
    pf_ExitGuard::arm(7, "test");
    pf_ExitGuard::runVendorShutdown([]() { for (;;) ::pause(); }, std::chrono::milliseconds(300));
}

void caseCompleted()
{
    pf_ExitGuard::arm(7, "test");
    pf_ExitGuard::runVendorShutdown([]() { pf_TestSleepFor(std::chrono::microseconds(50000)); }, std::chrono::milliseconds(5000));
}

void caseAfter()
{
    pf_ExitGuard::arm(7, "test");
    pf_ExitGuard::runVendorShutdown([]() {}, std::chrono::milliseconds(5000));
    std::raise(SIGSEGV);
}

void caseAfterHang()
{
    pf_ExitGuard::arm(7, "test");
    pf_ExitGuard::runVendorShutdown([]() {}, std::chrono::milliseconds(5000), std::chrono::milliseconds(300));
    for (;;) ::pause();   // what a static destructor that never returns does
}

void caseException()
{
    pf_ExitGuard::arm(7, "test");
    pf_ExitGuard::runVendorShutdown([]() { throw std::runtime_error("the vendor's shutdown threw"); },
                                    std::chrono::milliseconds(5000));
}

bool has(const std::string& output, const std::string& text) { return output.find(text) != std::string::npos; }

int lines(const std::string& output, const std::string& prefix)
{
    int n = 0;
    std::size_t at = 0;
    while ((at = output.find(prefix, at)) != std::string::npos) { ++n; at += prefix.size(); }
    return n;
}
} // namespace

int main(int argc, char** argv)
{
    const std::string which = argc > 1 ? argv[1] : "";
    std::string output;
    long long tookMs = 0;
    const std::string head = "PF_EXIT event=vendor_shutdown role=test ";
    if (which == "segv")
    {
        const int status = inChild(caseSegv, output, tookMs);
        std::cout << "      status=" << status << " output=" << output;
        check(status == 7, "a SIGSEGV inside the shutdown ends the process with the armed code 7");
        check(has(output, head + "outcome=signal signal=11 ") && has(output, " code=7\n") && lines(output, "PF_EXIT") == 1,
              "one record line names the signal");
    }
    else if (which == "abort")
    {
        const int status = inChild(caseAbort, output, tookMs);
        std::cout << "      status=" << status << " output=" << output;
        check(status == 7, "an abort inside the shutdown ends the process with the armed code 7, never 134");
        check(has(output, head + "outcome=signal signal=6 ") && lines(output, "PF_EXIT") == 1, "one record line names it");
    }
    else if (which == "hang")
    {
        const int status = inChild(caseHang, output, tookMs);
        std::cout << "      status=" << status << " took_ms=" << tookMs << " output=" << output;
        check(status == 7 && tookMs >= 300 && tookMs < 3000, "a shutdown that never returns ends at its limit with code 7");
        check(has(output, head + "outcome=limit_reached ") && has(output, " limit_ms=300 ") && lines(output, "PF_EXIT") == 1,
              "one record line names the limit");
    }
    else if (which == "completed")
    {
        const int status = inChild(caseCompleted, output, tookMs);
        std::cout << "      status=" << status << " output=" << output;
        check(status == 3, "a shutdown that returns lets the process go on to its own end (3)");
        const std::size_t at = output.find(" ms=");
        const long long ms = at == std::string::npos ? -1 : std::atoll(output.c_str() + at + 4);
        check(has(output, head + "outcome=completed ") && ms >= 50 && lines(output, "PF_EXIT") == 1,
              "one record line names its duration, at least its 50 ms");
    }
    else if (which == "after")
    {
        const int status = inChild(caseAfter, output, tookMs);
        std::cout << "      status=" << status << " output=" << output;
        check(status == 7, "a signal after the shutdown returned (the static destruction) still ends with code 7");
        check(has(output, head + "outcome=completed ") && has(output, head + "outcome=signal signal=11 ")
                  && lines(output, "PF_EXIT") == 2,
              "two records: the shutdown completed, then the signal");
    }
    else if (which == "after_hang")
    {
        const int status = inChild(caseAfterHang, output, tookMs);
        std::cout << "      status=" << status << " took_ms=" << tookMs << " output=" << output;
        check(status == 7 && tookMs >= 300 && tookMs < 3000,
              "a hang after the shutdown returned (the static destruction) ends at the remainder's limit with code 7");
        check(has(output, head + "outcome=completed ")
                  && has(output, "PF_EXIT event=after_shutdown role=test outcome=limit_reached ") && has(output, " limit_ms=300 ")
                  && lines(output, "PF_EXIT") == 2,
              "two records: the shutdown completed, then the remainder's limit");
    }
    else if (which == "exception")
    {
        const int status = inChild(caseException, output, tookMs);
        std::cout << "      status=" << status << " output=" << output;
        check(status == 3, "a shutdown that throws lets the process go on to its own end (3)");
        check(has(output, head + "outcome=exception ") && lines(output, "PF_EXIT") == 1, "one record line names it");
    }
    else
    {
        std::cout << "usage: pf_ExitGuard_Tests segv|abort|hang|completed|after|exception\n";
        return 2;
    }
    std::cout << (g_Failures == 0 ? "passed\n" : "FAILED\n");
    return g_Failures == 0 ? 0 : 1;
}
