//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <mutex>
#include <utility>
#include <vector>

/**
 * THE SAMPLE HANDOFF QUEUE -- one producer thread hands samples to one
 * consumer thread, oldest first (in a header of its own, so the RMP service
 * does not include the front door's).
 *
 * A DDS listener's on_data_available() runs on an OpenDDS thread under the
 * reader's locks: it takes the sample, push()es it and returns; the service
 * main takes what is queued, oldest first, and serves each sample to the end
 * before it looks at the next. pf_UtilizeReplyQueue
 * (pf_RegService_Commands_Listener.h) is the pattern: the same guard, the same
 * wake, the same drain.
 *
 * Two users: the OverallProblem service's front door (pf_OverallProblem_Handoff.h:
 * push() and waitAndTakeAll(), unbounded) and the RMP service's module handoff
 * (pf_Utilize_Rmp.h: tryPush() with a bound and tryTakeOne(), one
 * module per turn of the service loop).
 */
template <typename Sample>
class pf_SampleHandoffQueue
{
public:
    void push(Sample sample)
    {
        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            m_Samples.push_back(std::move(sample));
        }
        m_Ready.notify_one();
    }

    /**
     * The BOUNDED push. Queues \p sample unless \p capacity
     * samples already wait (0: no bound), and returns whether it did;
     * \p depthOut receives the number waiting after the call. A refused sample
     * is the caller's to name and to free.
     */
    bool tryPush(Sample sample, std::size_t capacity, std::size_t& depthOut)
    {
        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            if (capacity != 0U && m_Samples.size() >= capacity)
            {
                depthOut = m_Samples.size();
                return false;
            }
            m_Samples.push_back(std::move(sample));
            depthOut = m_Samples.size();
        }
        m_Ready.notify_one();
        return true;
    }

    /** Waits up to \p timeout for a sample; returns every queued sample, oldest first. */
    std::vector<Sample> waitAndTakeAll(std::chrono::milliseconds timeout)
    {
        std::unique_lock<std::mutex> lock(m_Mutex);
        m_Ready.wait_for(lock, timeout, [this] { return !m_Samples.empty(); });
        std::vector<Sample> taken;
        taken.reserve(m_Samples.size());
        while (!m_Samples.empty())
        {
            taken.push_back(std::move(m_Samples.front()));
            m_Samples.pop_front();
        }
        return taken;
    }

    /** Takes the OLDEST queued sample without waiting; false when none is queued. */
    bool tryTakeOne(Sample& out)
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (m_Samples.empty())
        {
            return false;
        }
        out = std::move(m_Samples.front());
        m_Samples.pop_front();
        return true;
    }

    /** How many samples wait. */
    std::size_t size() const
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        return m_Samples.size();
    }

private:
    mutable std::mutex m_Mutex;
    std::condition_variable m_Ready;
    std::deque<Sample> m_Samples;
};
