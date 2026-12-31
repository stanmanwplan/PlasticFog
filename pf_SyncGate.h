//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include <chrono>
#include <condition_variable>
#include <mutex>

/**
 * Condition-variable gate that replaces the volatile-flag plus usleep(0)
 * spin-wait used to hand off between a DDS listener thread and a waiting
 * application thread.
 *
 * The gate carries the happens-before edge that the spin relied on the
 * ready-flag store to provide: a signaller must publish its payload before
 * calling open(), and a waiter may read that payload once waitFor() returns
 * true.  Both the store and the load are ordered by m_Mutex.
 *
 * Usage (waiter):                 Usage (signaller, in a DDS callback):
 *     pf_SyncGate gate;               utilize->setUtilizeMap(map);
 *     if (!gate.waitFor(                  // payload first...
 *             std::chrono::seconds(30)))  gate.open();
 *     {                                   // ...then the gate.
 *         // timed out
 *     }
 *
 * Every member is safe to call from any thread, including a DDS listener
 * callback.  open() is idempotent.
 */
class pf_SyncGate
{
public:
    pf_SyncGate() = default;
    pf_SyncGate(const pf_SyncGate&) = delete;
    pf_SyncGate& operator=(const pf_SyncGate&) = delete;

    /** Open the gate and wake every waiter. Idempotent. */
    void open()
    {
        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            m_Open = true;
        }
        m_Condition.notify_all();
    }

    /** Re-arm the gate for reuse, for example between registry round trips. */
    void reset()
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        m_Open = false;
    }

    bool isOpen() const
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        return m_Open;
    }

    /**
     * Block until the gate opens or the timeout expires.  Returns true when
     * the gate opened.  Prefer this over wait() on every production path so a
     * silent peer cannot hang the caller.
     */
    template <class Rep, class Period>
    bool waitFor(const std::chrono::duration<Rep, Period>& timeout)
    {
        std::unique_lock<std::mutex> lock(m_Mutex);
        return m_Condition.wait_for(lock, timeout, [this] { return m_Open; });
    }

    /** Block until the gate opens.  Unbounded; prefer waitFor(). */
    void wait()
    {
        std::unique_lock<std::mutex> lock(m_Mutex);
        m_Condition.wait(lock, [this] { return m_Open; });
    }

private:
    mutable std::mutex m_Mutex;
    std::condition_variable m_Condition;
    bool m_Open = false;
};
