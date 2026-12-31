//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_ConductorStopFlag_Tests.cpp -- THE CONDUCTOR'S STOP FLAG IS ONE ANY THREAD MAY SET. requestStop() is public and
// may be called from a thread other than the one that serves; the flag it sets is read by the serving thread at every
// pass of its loops. A plain bool written on one thread and read on another is a data race by the language's rule,
// whatever a given machine does with it, so the flag's own type is held here (access control is off for this file),
// and a stop requested on one thread is seen by a loop on another.

#include "pf_Conductor.h"

#include <atomic>
#include <iostream>
#include <thread>
#include <type_traits>

static_assert(std::is_same<decltype(pf_Conductor::m_Stop), std::atomic<bool>>::value,
              "pf_Conductor::m_Stop is written by requestStop() from another thread: it must be an atomic flag");
static_assert(std::atomic<bool>::is_always_lock_free, "the flag is read at every pass of the serving loops");

int main()
{
    int failures = 0;
    for (int round = 0; round < 200; ++round)
    {
        pf_Conductor conductor;   // never started: no socket, no catalog, no child
        std::atomic<bool> seen(false);
        std::thread reader([&conductor, &seen]() {
            while (!conductor.m_Stop.load(std::memory_order_relaxed)) std::this_thread::yield();
            seen.store(true);
        });
        conductor.requestStop();
        reader.join();
        if (!seen.load()) ++failures;
    }
    std::cout << (failures == 0 ? "ok    " : "FAIL  ")
              << "a stop requested on one thread is seen by a loop on another, 200 times\n";
    std::cout << "checks=1 failures=" << failures << "\n";
    return failures == 0 ? 0 : 1;
}
