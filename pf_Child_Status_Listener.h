//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// The RMP service's PF_SERVICE_STATUS READER -- the half of the control plane
// that lets a master hear what its children say about themselves.
//
// WHY IT EXISTS. Two things a nested topology cannot do without it:
//
//   1. A paused child answers a pricing request with a status record instead
//      of a solution. Without a reader the parent learns nothing and spends
//      its full reply deadline -- 600 seconds by default -- discovering
//      silence, and then calls a deliberate pause a transport timeout. With a
//      reader the round trip is immediate and the cause is true.
//
//   2. The relay. A mid is the only process that can attribute a grandchild's
//      report to the subtree it belongs to, because it is the only one that
//      knows it is that child's parent. It republishes with its own segment
//      prepended, which is what turns "subproblem:10048" into
//      "subproblem:1048/subproblem:10048" at the application.
//
// THREADING, AND THE ONE DELIBERATE EXCEPTION TO THE THIN-LISTENER RULE.
// on_data_available() decodes, enqueues under a mutex, and returns -- the same
// shape as pf_Control_Commands_Listener. Policy, publishing and relaying all
// happen later, on the service's own thread, in pumpChildStatuses().
//
// The exception is the arrival hook. A parent blocked in
// pf_ReplyTable::waitForBlock() cannot drain anything: it is asleep on that
// slot's gate until a reply lands or the deadline expires. Something has to
// open the gate from outside, and the only thread that knows the record
// arrived is this one. The hook therefore runs on the DDS thread and does
// exactly one thing -- mark the slot -- which is precisely what
// pf_SubprobSolution_Listener has always done from ITS listener thread for the
// same table (pf_ReplyTable.h, "Threading"). It does not solve, does not
// publish, and does not touch the state machine.
//
// ORDERING THE HOOK RELIES ON, stated as a rule: on_data_available()
// pushes the record onto m_Pending BEFORE it calls the hook, so by the time the
// hook opens a slot's gate the record that explains the empty slot is already
// queued, and the collector that wakes and calls pumpChildStatuses() will find
// it. Reversing the two would let the waiter drain an empty queue and call a
// reported failure, or a pause, a transport timeout.
//
// INVARIANT 1: A MASTER NEVER ROUTES OR DRAINS ITS OWN RECORDS.
// PF_SERVICE_STATUS is a broadcast channel and a master both reads and writes
// it. What its own writer publishes -- the republication of a parked outcome,
// a mid's relay of a child record, a lifecycle record -- is for the
// application and for the parent, never for this master, and it carries the
// CHILD's originServiceId, so the id test below cannot see that it is mine. The
// sample's DDS publication identity can: SampleInfo::publication_handle names
// the writer. The service has exactly ONE writer on this topic -- the
// pf_ServiceStatus_Writer App_Rmp_Service.cpp creates (its m_DataWriter and
// m_DataWriter_Status are one DDS entity, the second a _narrow of the first) --
// and every republication, relay and lifecycle record goes through it, so the
// key is that writer's instance handle, snapshotted at setup and compared as a
// value: equal means "I wrote this". Such a sample is dropped BEFORE it is
// queued or offered to the hook -- counted, and never seen by
// pumpChildStatuses(), the hook, the drain or the relay. The parent's reader is
// a different reader in a different participant and still hears every one of
// them.
//
// WHY A HANDLE AND NOT THE PARTICIPANT'S OWN ENTITY QUERY. Asking the
// service's DomainParticipant, on the DDS thread, whether the handle is one of
// its entities takes the participant's entity locks, and the participant's
// teardown runs unlocked against that. The handle comparison touches only an
// atomic this listener owns: no participant reference, no participant lock.

#pragma once

#include "pf_Clock.h"
#include <ace/Global_Macros.h>

#include <dds/DdsDcpsSubscriptionC.h>
#include <dds/DCPS/LocalObject.h>
#include <dds/DCPS/Definitions.h>

#include "MessengerTypeSupportImpl.h"

#include "pf_Participant.h"
#include "pf_PeerLiveness.h"   // the master's peer-liveness set
#include "pf_Subscriber.h"

#include <atomic>
#include <chrono>
#include <deque>
#include <functional>
#include <mutex>
#include <set>
#include <string>
#include <vector>

/**
* One decoded PF_SERVICE_STATUS record.
*
* A private struct rather than pf_ResultsServiceError because this side needs
* the correlation ID as well, and pf_ResultsServiceError deliberately does not
* carry one -- on the application side the correlation is the key the record is
* filed under, not a field of it.
*/
struct pf_ChildStatusRecord
{
    unsigned long long originServiceId = 0ULL;
    std::string correlationId;
    std::string category;
    std::string code;
    std::string scope;
    unsigned long iterCount = 0UL;
    std::string detail;
    long long publicationHandle = 0LL;   // the publication (the writer) the sample came from; 0 where none is known
};

class pf_Child_Status_Listener
    : public virtual OpenDDS::DCPS::LocalObject<DDS::DataReaderListener>
{
public:

    /**
    * The service id this listener answers for. Used only to drop this
    * service's OWN records: PF_SERVICE_STATUS is a broadcast channel, every
    * writer sees its own samples back, and a mid that relayed its own relay
    * would loop.
    */
    void set_MyServiceId(unsigned long long myServiceId);

    /**
    * THE KEY. The service's status writer's
    * own instance handle -- its one writer on this topic. A sample whose
    * publication_handle equals it is written by this service and is dropped
    * before it is queued (the header's INVARIANT 1). Unset (HANDLE_NIL),
    * nothing is dropped by identity.
    */
    void set_OwnStatusWriterHandle(DDS::InstanceHandle_t handle);

    /**
    * How many own samples were dropped since the last call, and
    * resets that count; \p totalOut receives the count since the listener
    * is created.
    */
    std::size_t takeOwnRecordsDropped(std::size_t& totalOut);

    /**
    * Moves every queued record into \p out and empties the queue. Called from
    * the service's own thread; returns the number drained.
    */
    std::size_t drainStatuses(std::vector<pf_ChildStatusRecord>& out);

    // ------------------------------------------------------------------
    // AN IDLE MASTER IS BOUNDED.
    //
    // PF_SERVICE_STATUS is a broadcast channel, and an RMP service sharing a
    // domain with other constellations hears every one of their records.
    // Queued without a bound, they would pile up while nothing drains the
    // queue at idle. So:
    //
    //   THE GATE. On a master (gateOnMembership(), set by App_Rmp_Service.cpp
    //   before the DataReader exists) a record is queued, and offered to the hook,
    //   only when its origin is one of this master's children -- the service
    //   ids of the children of every module it received (admitChildren(),
    //   called with each module's children as it arrives). A record of any
    //   other service is HELD, at most kHoldCapacity of them and each at most
    //   kHoldMilliseconds, because modules go out deepest-first and a child
    //   can report before its master's module has arrived: a held record whose
    //   origin is admitted is released into the queue and the hook, in arrival
    //   order. A record evicted from the hold, or aged out of it, is DROPPED
    //   and counted (dropped_foreign). The application's reader
    //   (pf_Submit_Flow.cpp) never sets the gate and hears every record.
    //
    //   THE BOUND. m_Pending holds at most kPendingCapacity records; one past
    //   it drops the oldest, with one line the first time and a count after.
    //
    //   THE IDLE DRAIN. idleDrain() runs where the idle loop drains the
    //   controls and the mid requests: it ages the hold out and reports
    //   `PF_CHILD_STATUS dropped_foreign=<n> ...` when the counts moved, at
    //   most once per kReportMilliseconds -- never once per record. A
    //   child's own records stay queued for the next campaign's drain.
    // ------------------------------------------------------------------
    static constexpr std::size_t kPendingCapacity = 1024U;
    static constexpr std::size_t kHoldCapacity = 256U;
    static constexpr long long kHoldMilliseconds = 30000;
    static constexpr long long kReportMilliseconds = 10000;

    /** Turns the membership gate on. Called once, before the DataReader exists. */
    void gateOnMembership();

    /** Adds \p children to this master's children and releases every held
     *  record of theirs into the queue and the hook, in arrival order. */
    void admitChildren(const std::vector<unsigned long long>& children);

    /** The idle loop's drain: ages the hold out and reports the counts at a
     *  bounded cadence. Main thread. */
    void idleDrain();

    /** The counts idleDrain() reports. */
    struct Counts
    {
        std::size_t pending = 0U;
        std::size_t held = 0U;
        std::size_t foreignDroppedTotal = 0U;
        std::size_t pendingDroppedTotal = 0U;
        std::size_t members = 0U;
    };
    Counts counts() const;

    /**
    * Invoked on the DDS thread immediately after a record is enqueued, so that
    * a parent asleep on a reply slot can be woken by the record that explains
    * why the reply is not coming. See the threading note at the top of this
    * file: the callback's ONE permitted job is to release that wait.
    *
    * Assigned under m_Mutex, the mutex the arrival path
    * reads it under, and set before the DataReader exists (App_Rmp_Service.cpp
    * wires the listener, then this hook, then the DDS reader:
    * pf_Child_Status_Reader::createListener()). A record queued before the
    * first hook is set is offered to that hook here, in arrival order, so no
    * readiness record is lost to the start-up window.
    */
    void setOnArrival(std::function<void(const pf_ChildStatusRecord&)> hook);

    /**
    * The master's PEER-LIVENESS SET this
    * listener writes on the DDS thread -- every record LEARNS its writer's
    * handle (SampleInfo::publication_handle -> originServiceId), and the
    * liveliness and matched hooks MARK a learned handle's id lost
    * (not_alive_count up: not_alive; alive_count down or current_count_change
    * -1: unmatched) or alive again (alive_count up). Set once, before the
    * DataReader exists (pf_RmpService_Solver_Manager::setChildStatusListener);
    * null -- the application's DataReader -- marks nothing. The DataReader REQUESTS a
    * 15 s lease against the children's offered 5 s, so a child lost before
    * its reply writer ever matched is seen on this channel.
    */
    void setPeerLiveness(pf_PeerLiveness* peers_ptr);

    virtual void on_data_available(DDS::DataReader_ptr reader);

    virtual void on_requested_deadline_missed(
        DDS::DataReader_ptr reader,
        const DDS::RequestedDeadlineMissedStatus& status);

    virtual void on_requested_incompatible_qos(
        DDS::DataReader_ptr reader,
        const DDS::RequestedIncompatibleQosStatus& status);

    virtual void on_sample_rejected(
        DDS::DataReader_ptr reader,
        const DDS::SampleRejectedStatus& status);

    virtual void on_liveliness_changed(
        DDS::DataReader_ptr reader,
        const DDS::LivelinessChangedStatus& status);

    virtual void on_subscription_matched(
        DDS::DataReader_ptr reader,
        const DDS::SubscriptionMatchedStatus& status);

    virtual void on_sample_lost(
        DDS::DataReader_ptr reader,
        const DDS::SampleLostStatus& status);

private:

    unsigned long long m_MyServiceId = 0ULL;

    // Guards m_Pending and m_OnArrival, and is never held across
    // the arrival hook: the hook takes the reply table's locks, and holding
    // two lock hierarchies at once is how a deadlock is written. The arrival
    // path copies the hook under it and calls the copy outside it.
    mutable std::mutex m_Mutex;
    std::vector<pf_ChildStatusRecord> m_Pending;

    // The gate, the members, the hold and the counts; all
    // under m_Mutex.
    struct HeldRecord
    {
        pf_ChildStatusRecord record;
        pf_RawClock::time_point heldAt;
    };
    bool m_MembershipGate = false;
    std::set<unsigned long long> m_Members;
    std::deque<HeldRecord> m_Held;
    std::size_t m_ForeignDroppedTotal = 0U;
    std::size_t m_PendingDroppedTotal = 0U;
    bool m_PendingBoundLogged = false;
    std::size_t m_ReportedForeign = 0U;
    std::size_t m_ReportedPending = 0U;
    pf_RawClock::time_point m_LastReport{};

    /** Queues \p record under the bound; m_Mutex held. */
    void queueLocked(const pf_ChildStatusRecord& record);

    std::function<void(const pf_ChildStatusRecord&)> m_OnArrival;

    // Written once at setup, read on the DDS thread.
    pf_PeerLiveness* m_Peers_ptr = nullptr;
    // Set once the first hook is installed; the records queued
    // before it are offered to that hook once, and never again.
    bool m_HookEverSet = false;

    // Written once at setup, read on the DDS thread.
    std::atomic<DDS::InstanceHandle_t> m_OwnStatusWriterHandle{DDS::HANDLE_NIL};
    std::atomic<std::size_t> m_OwnDropped{0U};
    std::atomic<std::size_t> m_OwnDroppedTotal{0U};
    std::atomic<bool> m_OwnProofLogged{false};
};

/**
* Creates the PF_SERVICE_STATUS reader and its listener for a service that
* CONSUMES the channel. Mirrors pf_Control_Commands_Reader.
*
* Deliberately NOT content-filtered. A child broadcasts with recipient 0 when
* it never received a return-to id, and a "recipient=<me>" filter would drop
* exactly the records this reader exists to catch. Filtering is done in
* pumpChildStatuses(), which knows which service ids are actually its
* children; the transport does not.
*/
class pf_Child_Status_Reader
{
public:

    pf_Child_Status_Reader();
    ~pf_Child_Status_Reader();

    /**
    * Creates the listener WITHOUT a DDS reader, so the
    * service can install its arrival hook before any sample can arrive;
    * setReader() then creates the DataReader with this listener. Returns the
    * listener (the same one getListener() returns). A second call returns the
    * listener the first one created.
    */
    pf_Child_Status_Listener* createListener(unsigned long long myServiceId);

    /** Creates the PF_SERVICE_STATUS reader, with the listener createListener()
     *  made, or with a new one when it is not called (the client's use). */
    [[nodiscard]] int setReader(
        unsigned long long myServiceId,
        pf_Participant* participant_ptr,
        pf_Subscriber* subscriber_ptr);

    /** The listener, so the service can drain on its own thread. */
    pf_Child_Status_Listener* getListener();

private:

    pf_Participant* m_Participant_ptr = nullptr;
    pf_Subscriber* m_Subscriber_ptr = nullptr;
    pfMessenger::PF_SERVICE_STATUSTypeSupport_var m_Ts;
    DDS::Topic_var m_Topic;
    DDS::DataReader_var m_DataReader;
    DDS::DataReaderListener_var m_ListenerVar;
    pf_Child_Status_Listener* m_Listener = nullptr;
};
