//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include <ace/Global_Macros.h>

#include <dds/DdsDcpsSubscriptionC.h>
#include <dds/DCPS/LocalObject.h>
#include <dds/DCPS/Definitions.h>

#include "pf_Globals.h"
#include "pf_ServicesRepo.h"
#include "pf_Command.h"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

/**
 * One UTILIZE reply the Register service owes a requester: the addressee and
 * the answer, exactly as the listener built them.
 */
struct pf_UtilizeReply
{
    unsigned long long recipient = 0ULL;
    std::unique_ptr<pf_Command> utilize;
};

/**
 * The Register service's UTILIZE replies, from the listener that answers a
 * REQUEST to the service main that publishes the answer.
 *
 * NO PUBLISH FROM A LISTENER. on_data_available() runs on an OpenDDS thread,
 * under the DataReader's locks. A write() from there runs OpenDDS's writer path
 * on the DataReader's thread: TSan reports a destroyed locked mutex, an unlock of
 * an unlocked one and a use-after-free on that thread, and a two-mutex
 * cycle inside DataWriterImpl_T::write whose both edges are that thread.
 * So the listener only queues; the main thread drains the queue
 * and publishes each reply, in the order queued, with the same content.
 *
 * push() wakes a waiting drain at once, so a reply leaves within microseconds
 * of being queued; the drain's timeout bounds only how promptly the main
 * loop notices its stop flag.
 */
class pf_UtilizeReplyQueue
{
public:
    void push(pf_UtilizeReply reply)
    {
        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            m_Replies.push_back(std::move(reply));
        }
        m_Ready.notify_one();
    }

    /** Waits up to \p timeout for a reply; returns every queued reply, oldest first. */
    std::vector<pf_UtilizeReply> waitAndTakeAll(std::chrono::milliseconds timeout)
    {
        std::unique_lock<std::mutex> lock(m_Mutex);
        m_Ready.wait_for(lock, timeout, [this] { return !m_Replies.empty(); });
        std::vector<pf_UtilizeReply> taken;
        taken.reserve(m_Replies.size());
        while (!m_Replies.empty())
        {
            taken.push_back(std::move(m_Replies.front()));
            m_Replies.pop_front();
        }
        return taken;
    }

private:
    std::mutex m_Mutex;
    std::condition_variable m_Ready;
    std::deque<pf_UtilizeReply> m_Replies;
};


/**
 * THE LOOKUP REPLIES ON THEIR WAY OUT. A reply leaves this outbox when its
 * publish SUCCEEDED, never when it is taken off the queue: one whose publish
 * failed is kept in its place and offered again on the next pass, and after
 * PF_LOOKUP_REPLY_ATTEMPTS failures it is handed to `abandon` -- named, once
 * -- and dropped. Replies to one recipient leave in the order they were
 * queued: once one of them has failed in a pass, the later ones for that
 * recipient wait behind it for the next pass. A reply to another recipient
 * is not held up by it.
 */
constexpr unsigned PF_LOOKUP_REPLY_ATTEMPTS = 5U;

template <typename Reply>
class pf_ReplyOutbox
{
public:
    void add(unsigned long long recipient, Reply reply)
    {
        m_Held.push_back(Held{recipient, std::move(reply), 0U});
    }

    /**
     * One pass: publish(recipient, reply) is true when the reply left;
     * abandon(recipient, attempts) is told of a reply given up. Returns how
     * many replies left in this pass.
     */
    template <typename Publish, typename Abandon>
    std::size_t drain(Publish&& publish, Abandon&& abandon)
    {
        std::size_t left = 0U;
        std::vector<unsigned long long> failedThisPass;
        for (typename std::deque<Held>::iterator held = m_Held.begin(); held != m_Held.end();)
        {
            if (std::find(failedThisPass.begin(), failedThisPass.end(), held->recipient) != failedThisPass.end())
            {
                ++held;
                continue;
            }
            if (publish(held->recipient, held->reply))
            {
                held = m_Held.erase(held);
                ++left;
                continue;
            }
            held->attempts++;
            if (held->attempts >= PF_LOOKUP_REPLY_ATTEMPTS)
            {
                abandon(held->recipient, held->attempts);
                held = m_Held.erase(held);
                continue;
            }
            failedThisPass.push_back(held->recipient);
            ++held;
        }
        return left;
    }

    std::size_t held() const { return m_Held.size(); }

private:
    struct Held
    {
        unsigned long long recipient;
        Reply reply;
        unsigned attempts;
    };
    std::deque<Held> m_Held;
};


class pf_RegService_Commands_Listener
    : public virtual OpenDDS::DCPS::LocalObject<DDS::DataReaderListener>
{
private:
    pf_ServicesRepo* m_ServicesRepo_ptr = new pf_ServicesRepo();
    pf_UtilizeReplyQueue* m_ReplyQueue_ptr = nullptr;
    enum RegState {ADD,UPDATE,REMOVE,HEARTBEAT,NONE};

public:

    /**
     * Frees the services repository this listener makes as
     * a member (closing its database). The listener dies with its reader,
     * which the participant's teardown deletes, so nothing reads the
     * repository any more.
     */
    ~pf_RegService_Commands_Listener();

    void set_ReplyQueue(pf_UtilizeReplyQueue* replyQueue_ptr);

    /** Does this listener's repository hold its own new database (pf_ServicesRepo::ready())? */
    bool repositoryReady() const { return m_ServicesRepo_ptr != nullptr && m_ServicesRepo_ptr->ready(); }

    virtual void on_requested_deadline_missed
    (
        DDS::DataReader_ptr reader,
        const DDS::RequestedDeadlineMissedStatus& status
    );

    virtual void on_requested_incompatible_qos
    (
        DDS::DataReader_ptr reader,
        const DDS::RequestedIncompatibleQosStatus& status
    );

    virtual void on_sample_rejected
    (
        DDS::DataReader_ptr reader,
        const DDS::SampleRejectedStatus& status
    );

    virtual void on_liveliness_changed
    (
        DDS::DataReader_ptr reader,
        const DDS::LivelinessChangedStatus& status
    );

    virtual void on_data_available
    (
        DDS::DataReader_ptr reader
    );

    virtual void on_subscription_matched
    (
        DDS::DataReader_ptr reader,
        const DDS::SubscriptionMatchedStatus& status
    );

    virtual void on_sample_lost
    (
        DDS::DataReader_ptr reader,
        const DDS::SampleLostStatus& status
    );
};


