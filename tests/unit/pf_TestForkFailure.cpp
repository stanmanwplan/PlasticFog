//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
//  pf_TestForkFailure -- a preload library for the concurrency tests: the
//  process's FIRST fork() fails with EAGAIN and every later one is the C
//  library's. A test that forks two workers and asserts both ran must fail
//  under it, naming the worker that never started.

#include <atomic>
#include <cerrno>
#include <dlfcn.h>
#include <sys/types.h>
#include <unistd.h>

extern "C" pid_t fork(void) noexcept
{
    static std::atomic<bool> pf_first{true};
    if (pf_first.exchange(false))
    {
        errno = EAGAIN;
        return -1;
    }
    using pf_Fork = pid_t (*)();
    const pf_Fork pf_next = reinterpret_cast<pf_Fork>(::dlsym(RTLD_NEXT, "fork"));
    if (pf_next == nullptr)
    {
        errno = EAGAIN;
        return -1;
    }
    return pf_next();
}