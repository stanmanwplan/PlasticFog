//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_SnapshotOrder_Tests.cpp -- the final snapshot's writers are ordered by the snapshot's lock: an older revision never renames over a newer
// one between its check and its rename; both writers scheduled against each other and observed.
#include "pf_RuntimeTopology.h"
#include <chrono>
#include <cerrno>
#include <condition_variable>
#include <filesystem>
#include <iostream>
#include <mutex>
#include <sys/file.h>
#include <thread>
#include <unistd.h>

namespace
{
std::mutex pf_Mutex;
std::condition_variable pf_Condition;
bool pf_OldAtRename = false;
bool pf_ReleaseOld = false;
bool pf_NewDone = false;
bool pf_NewBlockedOnLock = false;
thread_local bool pf_PauseRename = false;
thread_local bool pf_ObserveLock = false;
}

// The newer writer's exclusive request, observed: one that finds the lock held is the schedule this test needs. The
// writer's wait is bounded, so it asks without blocking and asks again; such a request is answered as the kernel
// answered it, and a blocking one then blocks.
extern "C" int __real_flock(int, int);
extern "C" int __wrap_flock(int pf_Descriptor, int pf_Operation)
{
    if (pf_ObserveLock && (pf_Operation & LOCK_EX) != 0)
    {
        const int pf_Result = __real_flock(pf_Descriptor, pf_Operation | LOCK_NB);
        if (pf_Result == 0) return 0;
        const int pf_Error = errno;
        if (pf_Error != EWOULDBLOCK && pf_Error != EAGAIN) return pf_Result;
        {
            std::lock_guard<std::mutex> pf_Lock(pf_Mutex);
            pf_NewBlockedOnLock = true;
            pf_Condition.notify_all();
        }
        if ((pf_Operation & LOCK_NB) != 0)
        {
            errno = pf_Error;
            return pf_Result;
        }
    }
    return __real_flock(pf_Descriptor, pf_Operation);
}

extern "C" int __real_rename(const char*, const char*);
extern "C" int __wrap_rename(const char* pf_From, const char* pf_To)
{
    if (pf_PauseRename)
    {
        std::unique_lock<std::mutex> pf_Lock(pf_Mutex);
        pf_OldAtRename = true;
        pf_Condition.notify_all();
        pf_Condition.wait(pf_Lock, [] { return pf_ReleaseOld; });
    }
    return __real_rename(pf_From, pf_To);
}

int main()
{
    char pf_Directory[] = "/tmp/pf-snapshot-order-XXXXXX";
    if (::mkdtemp(pf_Directory) == nullptr) return 2;
    const std::string pf_Path = std::string(pf_Directory) + "/result.topology.json";
    pf_RuntimeTopologySummary pf_Old;
    pf_Old.problemId = "order";
    pf_Old.correlationId = "order@r1.hash-1.token";
    pf_Old.revision = 1U;
    pf_RuntimeTopologySummary pf_New = pf_Old;
    pf_New.revision = 2U;
    std::uint64_t pf_Standing = 0U;
    if (!pf_RuntimeTopology::writeFileUnlessNewer(pf_Path, pf_Old, pf_Standing)) return 2;
    bool pf_OldOk = false;
    bool pf_NewOk = false;
    std::thread pf_OldWriter([&]
    {
        pf_PauseRename = true;
        std::uint64_t pf_Revision = 0U;
        pf_OldOk = static_cast<bool>(
            pf_RuntimeTopology::writeFileUnlessNewer(pf_Path, pf_Old, pf_Revision));
    });
    {
        std::unique_lock<std::mutex> pf_Lock(pf_Mutex);
        if (!pf_Condition.wait_for(pf_Lock, std::chrono::seconds(5), [] { return pf_OldAtRename; }))
        {
            pf_ReleaseOld = true;
            pf_Condition.notify_all();
            pf_Lock.unlock();
            pf_OldWriter.join();
            std::filesystem::remove_all(pf_Directory);
            return 2;
        }
    }
    std::thread pf_NewWriter([&]
    {
        pf_ObserveLock = true;
        std::uint64_t pf_Revision = 0U;
        pf_NewOk = static_cast<bool>(
            pf_RuntimeTopology::writeFileUnlessNewer(pf_Path, pf_New, pf_Revision));
        std::lock_guard<std::mutex> pf_Lock(pf_Mutex);
        pf_NewDone = true;
        pf_Condition.notify_all();
    });
    bool pf_ScheduleObserved = false;
    {
        std::unique_lock<std::mutex> pf_Lock(pf_Mutex);
        pf_ScheduleObserved = pf_Condition.wait_for(pf_Lock, std::chrono::seconds(5),
            [] { return pf_NewDone || pf_NewBlockedOnLock; });
        pf_ReleaseOld = true;
        pf_Condition.notify_all();
    }
    pf_OldWriter.join();
    pf_NewWriter.join();
    pf_RuntimeTopologySummary pf_Read;
    pf_ProblemInput_Report pf_Report;
    const bool pf_ReadOk = static_cast<bool>(pf_RuntimeTopology::readFile(pf_Path, pf_Read, pf_Report));
    std::cout << "old_write=" << pf_OldOk << " new_write=" << pf_NewOk
              << " final_revision=" << pf_Read.revision << " expected=2\n";
    bool pf_Ok = pf_ScheduleObserved && pf_OldOk && pf_NewOk && pf_ReadOk && pf_Read.revision == 2U;
    pf_Standing = 0U;
    pf_Ok = static_cast<bool>(pf_RuntimeTopology::writeFileUnlessNewer(pf_Path, pf_Old, pf_Standing)) && pf_Ok;
    pf_Ok = pf_Standing == 2U && pf_Ok;
    pf_Old.correlationId = "other@r1.hash-1.token";
    pf_Standing = 0U;
    pf_Ok = static_cast<bool>(pf_RuntimeTopology::writeFileUnlessNewer(pf_Path, pf_Old, pf_Standing)) && pf_Ok;
    pf_Ok = pf_Standing == 0U && pf_Ok;
    pf_Ok = static_cast<bool>(pf_RuntimeTopology::readFile(pf_Path, pf_Read, pf_Report)) && pf_Ok;
    pf_Ok = pf_Read.revision == 1U && pf_Read.correlationId == pf_Old.correlationId && pf_Ok;
    std::filesystem::remove_all(pf_Directory);
    return pf_Ok ? 0 : 1;
}
