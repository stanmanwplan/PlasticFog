//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_Clock.h"
#include "pf_Child_Status_Listener.h"

#include "pf_Error.h"
#include "pf_ServiceStatus_Writer.h"

#include <sstream>
#include <iostream>

void pf_Child_Status_Listener::set_MyServiceId(unsigned long long myServiceId)
{
    m_MyServiceId = myServiceId;
}

void pf_Child_Status_Listener::set_OwnStatusWriterHandle(DDS::InstanceHandle_t handle)
{
    m_OwnStatusWriterHandle.store(handle);
}

std::size_t pf_Child_Status_Listener::takeOwnRecordsDropped(std::size_t& totalOut)
{
    totalOut = m_OwnDroppedTotal.load();
    return m_OwnDropped.exchange(0U);
}

void pf_Child_Status_Listener::setPeerLiveness(pf_PeerLiveness* peers_ptr)
{
    m_Peers_ptr = peers_ptr;
}

void pf_Child_Status_Listener::setOnArrival(
    std::function<void(const pf_ChildStatusRecord&)> hook)
{
    // Under the mutex the arrival path reads the hook
    // under, so a sample can never see a half-assigned std::function; and a
    // record queued before the first hook existed is offered to it once, in
    // arrival order, so the start-up window loses no readiness record.
    std::vector<pf_ChildStatusRecord> beforeTheHook;
    {
        std::lock_guard<std::mutex> guard(m_Mutex);
        m_OnArrival = hook;
        if (!m_HookEverSet && m_OnArrival)
        {
            m_HookEverSet = true;
            beforeTheHook = m_Pending;
        }
    }
    for (const pf_ChildStatusRecord& record : beforeTheHook)
    {
        hook(record);
    }
}

void pf_Child_Status_Listener::queueLocked(const pf_ChildStatusRecord& record)
{
    // THE BOUND. One past kPendingCapacity drops the oldest:
    // one line the first time, a count every time (idleDrain() reports it).
    if (m_Pending.size() >= kPendingCapacity)
    {
        m_Pending.erase(m_Pending.begin());
        m_PendingDroppedTotal++;
        if (!m_PendingBoundLogged)
        {
            m_PendingBoundLogged = true;
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cout);
                pf_record << "PF_CHILD_STATUS pending_bound=" << kPendingCapacity
                          << " reached; the oldest queued record is dropped from here on (counted as pending_dropped)\n";
                std::cout << pf_record.str();
            }
        }
    }
    m_Pending.push_back(record);
}

void pf_Child_Status_Listener::gateOnMembership()
{
    std::lock_guard<std::mutex> guard(m_Mutex);
    m_MembershipGate = true;
}

void pf_Child_Status_Listener::admitChildren(const std::vector<unsigned long long>& children)
{
    std::vector<pf_ChildStatusRecord> released;
    std::function<void(const pf_ChildStatusRecord&)> hook;
    {
        std::lock_guard<std::mutex> guard(m_Mutex);
        bool added = false;
        for (const unsigned long long child : children)
        {
            if (child != m_MyServiceId && m_Members.insert(child).second) added = true;
        }
        if (!added || m_Held.empty())
        {
            return;
        }
        for (std::deque<HeldRecord>::iterator held_it = m_Held.begin(); held_it != m_Held.end();)
        {
            if (m_Members.count(held_it->record.originServiceId) != 0U)
            {
                queueLocked(held_it->record);
                released.push_back(held_it->record);
                held_it = m_Held.erase(held_it);
            }
            else
            {
                held_it++;
            }
        }
        hook = m_OnArrival;
    }
    // Outside the lock, in arrival order, exactly as each would have been
    // offered had its master's module arrived first.
    if (hook)
    {
        for (const pf_ChildStatusRecord& record : released)
        {
            hook(record);
        }
    }
}

void pf_Child_Status_Listener::idleDrain()
{
    const pf_RawClock::time_point now = pf_RawClock::now();
    Counts snapshot;
    {
        std::lock_guard<std::mutex> guard(m_Mutex);
        while (!m_Held.empty()
            && std::chrono::duration_cast<std::chrono::milliseconds>(now - m_Held.front().heldAt).count()
                >= kHoldMilliseconds)
        {
            m_Held.pop_front();
            m_ForeignDroppedTotal++;
        }
        if (m_ForeignDroppedTotal == m_ReportedForeign && m_PendingDroppedTotal == m_ReportedPending)
        {
            return;
        }
        if (m_LastReport != pf_RawClock::time_point{}
            && std::chrono::duration_cast<std::chrono::milliseconds>(now - m_LastReport).count()
                < kReportMilliseconds)
        {
            return;
        }
        m_LastReport = now;
        m_ReportedForeign = m_ForeignDroppedTotal;
        m_ReportedPending = m_PendingDroppedTotal;
        snapshot.pending = m_Pending.size();
        snapshot.held = m_Held.size();
        snapshot.foreignDroppedTotal = m_ForeignDroppedTotal;
        snapshot.pendingDroppedTotal = m_PendingDroppedTotal;
        snapshot.members = m_Members.size();
    }
    {
        std::ostringstream pf_record;
        pf_record.copyfmt(std::cout);
        pf_record << "PF_CHILD_STATUS dropped_foreign=" << snapshot.foreignDroppedTotal
                  << " held=" << snapshot.held
                  << " pending=" << snapshot.pending
                  << " pending_dropped=" << snapshot.pendingDroppedTotal
                  << " members=" << snapshot.members << "\n";
        std::cout << pf_record.str();
    }
}

pf_Child_Status_Listener::Counts pf_Child_Status_Listener::counts() const
{
    std::lock_guard<std::mutex> guard(m_Mutex);
    Counts snapshot;
    snapshot.pending = m_Pending.size();
    snapshot.held = m_Held.size();
    snapshot.foreignDroppedTotal = m_ForeignDroppedTotal;
    snapshot.pendingDroppedTotal = m_PendingDroppedTotal;
    snapshot.members = m_Members.size();
    return snapshot;
}

std::size_t pf_Child_Status_Listener::drainStatuses(std::vector<pf_ChildStatusRecord>& out)
{
    std::lock_guard<std::mutex> guard(m_Mutex);
    if (m_Pending.empty())
    {
        return 0U;
    }
    out.insert(out.end(), m_Pending.begin(), m_Pending.end());
    const std::size_t drained = m_Pending.size();
    m_Pending.clear();
    return drained;
}

void pf_Child_Status_Listener::on_data_available(DDS::DataReader_ptr reader)
{
    pfMessenger::PF_SERVICE_STATUSDataReader_var reader_i =
        pfMessenger::PF_SERVICE_STATUSDataReader::_narrow(reader);

    if (!reader_i)
    {
        PF_RETURN_ERROR_VOID_NATIVE(
            pf_ErrorCategory::Transport,
            pf_ErrorCodes::TransportTypeMismatch,
            "operation=_narrow",
            "Transport entity did not match the expected message type.");
    }

    pfMessenger::PF_SERVICE_STATUS message;
    DDS::SampleInfo info;

    // Drain every available sample per trigger rather than one, for the same
    // reason the commands listener does: OpenDDS serialises callbacks per
    // listener, so leaving samples behind delays them until the next trigger.
    DDS::ReturnCode_t error = reader_i->take_next_sample(message, info);

    while (error == DDS::RETCODE_OK)
    {
        if (info.valid_data)
        {
            pf_ChildStatusRecord record;
            record.originServiceId = message.originServiceId;
            record.correlationId = message.correlationId.in() ? message.correlationId.in() : "";
            record.category = message.category.in() ? message.category.in() : "";
            record.code = message.code.in() ? message.code.in() : "";
            record.scope = message.scope.in() ? message.scope.in() : "";
            record.iterCount = message.iterCount;
            record.detail = message.detail.in() ? message.detail.in() : "";
            record.publicationHandle = info.publication_handle != DDS::HANDLE_NIL
                ? static_cast<long long>(info.publication_handle) : 0LL;

            // INVARIANT 1. A sample MY status writer published
            // is dropped here, before it is queued and before the hook sees
            // it: see the header. The key is the DDS publication identity,
            // not a field of the record -- my republication of a child's
            // outcome carries the child's originServiceId, so no content test
            // below can tell it from the child's own record.
            // The identity is compared as a VALUE against the writer handle
            // snapshotted at setup; nothing here reaches the participant.
            const DDS::InstanceHandle_t ownHandle = m_OwnStatusWriterHandle.load();
            if (info.publication_handle != DDS::HANDLE_NIL
                && ownHandle != DDS::HANDLE_NIL
                && info.publication_handle == ownHandle)
            {
                m_OwnDropped++;
                m_OwnDroppedTotal++;
                // The proof, once per listener: the handle the sample and my
                // status writer share.
                if (!m_OwnProofLogged.exchange(true))
                {
                    PF_LOG_INFO_NATIVE(
                        pf_ErrorCategory::Solver,
                        pf_ErrorCodes::SolverPricingDiag,
                        "phase=status; publication_handle=" << info.publication_handle
                            << "; status_writer_handle=" << ownHandle
                            << "; matched_handle=" << ownHandle
                            << "; origin_service_id=" << record.originServiceId
                            << "; category=" << record.category
                            << "; iteration=" << record.iterCount
                            << "; outcome=own_record_first",
                        "The first status sample this service's own writer published came back to its reader; it and every later one are dropped before the queue.");
                }
                error = reader_i->take_next_sample(message, info);
                continue;
            }

            // THE HANDLE LEARNS ITS ID. A child's status
            // writer is named by the sample's publication_handle and its
            // originServiceId; the pair is what lets a later liveliness status
            // name the child it is about. A new handle for an id marked lost
            // clears the mark (a restarted child). Own records never reach here.
            if (m_Peers_ptr != nullptr && info.publication_handle != DDS::HANDLE_NIL
                && record.originServiceId != 0ULL && record.originServiceId != m_MyServiceId)
            {
                m_Peers_ptr->learn(
                    static_cast<pf_PeerLiveness::Handle>(info.publication_handle), record.originServiceId, true);
            }

            // This service's own records come straight back to it on a
            // broadcast channel. Dropped here, at the earliest point, so that
            // nothing downstream has to remember to check: a mid that relayed
            // its own relay would produce an unbounded chain of ever-longer
            // scopes, and the loop guard is cheapest as an identity test.
            if (record.originServiceId != m_MyServiceId)
            {
                std::function<void(const pf_ChildStatusRecord&)> hook;
                {
                    std::lock_guard<std::mutex> guard(m_Mutex);
                    // THE GATE. On a master, a record
                    // of a service that is not one of its children is held
                    // (bounded, aged by idleDrain()) and offered to nothing
                    // until admitChildren() names its origin; past the hold's
                    // bound the oldest held record is dropped and counted.
                    if (m_MembershipGate && m_Members.count(record.originServiceId) == 0U)
                    {
                        if (m_Held.size() >= kHoldCapacity)
                        {
                            m_Held.pop_front();
                            m_ForeignDroppedTotal++;
                        }
                        HeldRecord held;
                        held.record = record;
                        held.heldAt = pf_RawClock::now();
                        m_Held.push_back(held);
                    }
                    else
                    {
                        queueLocked(record);
                        // The hook is copied under the mutex it is
                        // assigned under, and the copy is what is called.
                        hook = m_OnArrival;
                    }
                }

                // Outside the lock. See the threading note in the header: this
                // is the one call this class makes on the DDS thread, and its
                // only job is to release a pricing wait that is asleep on a
                // reply that a paused child is never going to send.
                if (hook)
                {
                    hook(record);
                }
            }
        }

        error = reader_i->take_next_sample(message, info);
    }
}

void pf_Child_Status_Listener::on_requested_deadline_missed(
    DDS::DataReader_ptr,
    const DDS::RequestedDeadlineMissedStatus&)
{
}

void pf_Child_Status_Listener::on_requested_incompatible_qos(
    DDS::DataReader_ptr,
    const DDS::RequestedIncompatibleQosStatus&)
{
}

void pf_Child_Status_Listener::on_sample_rejected(
    DDS::DataReader_ptr,
    const DDS::SampleRejectedStatus&)
{
}

void pf_Child_Status_Listener::on_liveliness_changed(
    DDS::DataReader_ptr,
    const DDS::LivelinessChangedStatus& status)
{
    // THE MARK. The DataReader requests a 15 s lease
    // against the children's offered 5 s, so a child's silence shows here too,
    // for a child lost before its reply writer ever matched. not_alive_count
    // up -> lost by its lease (frozen, unplugged); alive_count down with no
    // not-alive -> unmatched (a dead process); alive_count up for a handle
    // marked lost -> alive again (a SIGCONT, a plug). A handle no sample has
    // named marks nothing. Logged only when a mark changed: a healthy
    // constellation's start-up matches write nothing here.
    if (m_Peers_ptr == nullptr || status.last_publication_handle == DDS::HANDLE_NIL) return;
    const pf_PeerLiveness::Handle handle = status.last_publication_handle;
    const char* mark = nullptr;
    if (status.not_alive_count_change > 0)
    {
        if (m_Peers_ptr->markLost(handle, pf_PeerTransition::NotAlive)) mark = "lost:not_alive";
    }
    else if (status.alive_count_change < 0)
    {
        if (m_Peers_ptr->markLost(handle, pf_PeerTransition::Unmatched)) mark = "lost:unmatched";
    }
    else if (status.alive_count_change > 0)
    {
        if (m_Peers_ptr->markAlive(handle)) mark = "alive";
    }
    if (mark == nullptr) return;
    PF_LOG_WARNING_NATIVE(
        pf_ErrorCategory::Transport,
        pf_ErrorCodes::TransportLivelinessLost,
        "channel=child_status; alive_count=" << status.alive_count
            << "; not_alive_count=" << status.not_alive_count
            << "; alive_count_change=" << status.alive_count_change
            << "; not_alive_count_change=" << status.not_alive_count_change
            << "; publication_handle=" << status.last_publication_handle
            << "; service_id=" << m_Peers_ptr->idOfHandle(handle)
            << "; mark=" << mark,
        "Liveliness changed on a child's status writer; the master's peer-liveness set was marked.");
}

void pf_Child_Status_Listener::on_subscription_matched(
    DDS::DataReader_ptr,
    const DDS::SubscriptionMatchedStatus& status)
{
    // A status writer that LEFT (current_count_change
    // -1) is a dead or departed child -- marked lost as an UNMATCH when its
    // handle is learned; one matched again is alive. Not logged: a healthy
    // constellation matches at start-up and its records stay as they were.
    if (m_Peers_ptr == nullptr || status.last_publication_handle == DDS::HANDLE_NIL) return;
    const pf_PeerLiveness::Handle handle = status.last_publication_handle;
    if (status.current_count_change < 0) (void)m_Peers_ptr->markLost(handle, pf_PeerTransition::Unmatched);
    else if (status.current_count_change > 0) (void)m_Peers_ptr->markAlive(handle);
}

void pf_Child_Status_Listener::on_sample_lost(
    DDS::DataReader_ptr,
    const DDS::SampleLostStatus& status)
{
    pf_ServiceStatus_RecordLost("master", status);
}

//===========================================================================//
// pf_Child_Status_Reader
//===========================================================================//

pf_Child_Status_Reader::pf_Child_Status_Reader()
{
}

pf_Child_Status_Reader::~pf_Child_Status_Reader()
{
}

pf_Child_Status_Listener* pf_Child_Status_Reader::createListener(unsigned long long myServiceId)
{
    if (m_Listener == nullptr)
    {
        m_Listener = new pf_Child_Status_Listener;
        m_Listener->set_MyServiceId(myServiceId);
        m_ListenerVar = m_Listener;
    }
    return m_Listener;
}

int pf_Child_Status_Reader::setReader(
    unsigned long long myServiceId,
    pf_Participant* participant_ptr,
    pf_Subscriber* subscriber_ptr)
{
    if (participant_ptr == nullptr || subscriber_ptr == nullptr)
    {
        PF_RETURN_ERROR(
            1,
            pf_ErrorCategory::Validation,
            pf_ErrorCodes::InvalidArgument,
            "A child-status reader requires a participant and a subscriber.");
    }

    m_Participant_ptr = participant_ptr;
    m_Subscriber_ptr = subscriber_ptr;

    // The topic is created through the shared helper the writer uses, so both
    // ends of the channel agree by construction rather than by two copies of
    // the same topic name.
    if (!pf_ServiceStatus_CreateTopic(participant_ptr, m_Ts, m_Topic))
    {
        return 1;
    }

    DDS::DataReaderQos readerQos;
    subscriber_ptr->getSubscriber()->get_default_datareader_qos(readerQos);
    readerQos.reliability.kind = DDS::RELIABLE_RELIABILITY_QOS;
    // Volatile, matching the application-side reader: a durable reader joining
    // late would be handed a previous campaign's lifecycle records and would
    // act on a pause that is lifted long ago.
    readerQos.durability.kind = DDS::VOLATILE_DURABILITY_QOS;
    pf_ServiceStatus_KeepHistory(readerQos);
    // The requested half of the children's liveliness
    // contract -- 15 s against their status writers' offered 5 s (the price
    // pair's numbers), so a child's silence is seen on this channel too.
    // OFFERED <= REQUESTED keeps the QoS compatible; the application's own
    // pf_ServiceStatus_Reader keeps its default (infinite) lease, which is
    // compatible with any offer.
    readerQos.liveliness.kind = DDS::AUTOMATIC_LIVELINESS_QOS;
    readerQos.liveliness.lease_duration.sec = 3 * pf_PeerLeaseSeconds;
    readerQos.liveliness.lease_duration.nanosec = 0;

    // The listener createListener() made, when the service
    // installed its hook first; else a new one.
    const bool listenerWasWired = (m_Listener != nullptr);
    (void)createListener(myServiceId);
    // The own-record key -- the status writer's handle -- is
    // handed over by the solver manager once both it and this listener exist
    // (setStatusWriter() / setChildStatusListener()).

    m_DataReader = subscriber_ptr->getSubscriber()->create_datareader(
        m_Topic.in(),
        readerQos,
        m_ListenerVar.in(),
        OpenDDS::DCPS::DEFAULT_STATUS_MASK);

    if (!m_DataReader)
    {
        // A listener the service already wired its hook to stays alive with
        // this wrapper (the caller unwires it); one made here goes, as before.
        if (!listenerWasWired)
        {
            m_Listener = nullptr;
            m_ListenerVar = DDS::DataReaderListener::_nil();
        }
        PF_RETURN_ERROR(
            1,
            pf_ErrorCategory::Transport,
            pf_ErrorCodes::TransportEntityCreationFailed,
            "The PF_SERVICE_STATUS data reader could not be created.");
    }

    return 0;
}

pf_Child_Status_Listener* pf_Child_Status_Reader::getListener()
{
    return m_Listener;
}
