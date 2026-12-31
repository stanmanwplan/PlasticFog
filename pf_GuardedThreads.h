//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_GuardedThreads.h -- WORK ON OTHER THREADS WHOSE FAILURE COMES BACK TO THE CALLER.
//
// An exception that leaves a thread's entry function ends the process, and so does a joinable thread destroyed by
// a stack that is unwinding for another reason. A campaign's failure handler is on the campaign's thread: work done
// beside it catches at its entry, is joined on every path, and hands what it caught to the calling thread.

#ifndef PF_GUARDED_THREADS_H
#define PF_GUARDED_THREADS_H

#include <atomic>
#include <cstddef>
#include <exception>
#include <functional>
#include <mutex>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

/**
 * ONE TASK BESIDE THE CALLER. start() runs it on a thread of its own (on the calling thread, there and then, when no
 * thread can be started); wait() returns once it has ended; rethrowFailure() throws on the calling thread what the
 * task threw. The destructor waits, so a caller that leaves early does not leave a running thread behind.
 */
class pf_SideTask
{
public:
    pf_SideTask() = default;
    pf_SideTask(const pf_SideTask&) = delete;
    pf_SideTask& operator=(const pf_SideTask&) = delete;
    ~pf_SideTask() { wait(); }

    template <typename Task> void start(Task task)
    {
        wait();
        m_Failure = nullptr;
        try
        {
            m_Thread = std::thread([this, task]() mutable { run(task); });
        }
        catch (const std::system_error&)
        {
            run(task);
        }
    }

    void wait()
    {
        if (m_Thread.joinable()) m_Thread.join();
    }

    /** After wait(): the task's exception, thrown here once. */
    void rethrowFailure()
    {
        wait();
        if (!m_Failure) return;
        const std::exception_ptr failure = m_Failure;
        m_Failure = nullptr;
        std::rethrow_exception(failure);
    }

    bool failed() const { return static_cast<bool>(m_Failure); }

private:
    template <typename Task> void run(Task& task)
    {
        try { task(); }
        catch (...) { m_Failure = std::current_exception(); }
    }

    std::thread m_Thread;
    std::exception_ptr m_Failure;
};

/**
 * call(i) FOR EVERY i IN [0, count), on up to `workers` threads; returns when every call has ended. The first
 * exception a call throws stops the calls not yet begun and is rethrown here, on the calling thread, after every
 * thread has been joined. A thread that cannot be started is done without: the threads already running take its
 * share and the calling thread takes what is left. startThread(body) makes one thread running body.
 */
template <typename Call, typename Starter>
void pf_RunOnWorkersStartedBy(std::size_t count, std::size_t workers, Call call, Starter startThread)
{
    std::atomic<std::size_t> next(0U);
    std::atomic<bool> stop(false);
    std::mutex failureMutex;
    std::exception_ptr failure;
    const auto body = [&]()
    {
        for (;;)
        {
            if (stop.load()) break;
            const std::size_t i = next.fetch_add(1U);
            if (i >= count) break;
            try { call(i); }
            catch (...)
            {
                std::lock_guard<std::mutex> lock(failureMutex);
                if (!failure) failure = std::current_exception();
                stop.store(true);
            }
        }
    };

    std::vector<std::thread> pool;
    struct pf_JoinAll
    {
        std::vector<std::thread>& threads;
        ~pf_JoinAll() { for (std::thread& t : threads) if (t.joinable()) t.join(); }
    };
    {
        pf_JoinAll joinAll{pool};
        pool.reserve(workers);
        bool everyThreadStarted = true;
        try
        {
            for (std::size_t w = 0U; w < workers; w++) pool.push_back(startThread(body));
        }
        catch (const std::system_error&)
        {
            everyThreadStarted = false;
        }
        if (!everyThreadStarted || workers == 0U) body();
    }
    if (failure) std::rethrow_exception(failure);
}

/** The same on threads of the host. */
template <typename Call>
void pf_RunOnWorkers(std::size_t count, std::size_t workers, Call call)
{
    pf_RunOnWorkersStartedBy(count, workers, std::move(call),
                             [](const std::function<void()>& body) { return std::thread(body); });
}

#endif
