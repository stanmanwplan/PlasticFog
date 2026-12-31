//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
//  The RESOURCE_ALLOCATION listener -- what a resource subproblem hears.
//
//  THIN: decode, validate the
//  routing keys, copy the payload BY VALUE, enqueue, return. Nothing solves,
//  publishes or touches a state machine on a DDS receive thread. The solve
//  happens on the service's own thread when the event is dequeued, exactly as
//  pf_ReducedCosts_Listener hands a pf_ReducedCostsSnapshot to the same queue.
//
//  It differs from pf_ReducedCosts_Listener in one deliberate way: it takes a
//  std::function sink rather than a pointer to the solver manager. The price
//  listener's header includes pf_SubprobService_Solver_Manager.h and needs a
//  forward declaration to break the cycle it creates; a sink has no cycle to
//  break, and it is what lets this class be linked into a target that has no
//  manager at all.
//
//  THE WATERMARK. The same stale-drop rule the price path uses applies here
//  and for the same reason (see pf_Utilize_ReducedCosts.h): an allocation from
//  a previous round -- or a previous campaign -- can arrive after the next one
//  has begun, and solving it burns a recourse LP on a question nobody is still
//  asking. The watermark is kept per routing key and rejects anything not
//  STRICTLY NEWER. pf_AllocationWatermark_Tests pins the rejection directly.
//
//  HOW THE PRODUCER HOLDS UP ITS END. What makes the watermark correct is the
//  other end: the master never reissues
//  a round number. pf_RmpService_Solver_Manager::m_ResourceRoundHighWater keeps
//  the count across a mid's successive pf_BendersMaster objects, exactly as the
//  price path keeps its counter on pf_Rmp_Module across successive
//  pf_DecompApp objects, so "higher" means "newer" without exception; a
//  producer that restarted at round 1 would have every leaf correctly discard
//  the lot. resetIterationWatermarks() is the documented escape hatch for
//  a producer that genuinely restarts, and is tested, but nothing calls it:
//  no new module arrives between a mid's two campaigns, so the leaf's setup
//  point (the block guarded on carriesSetupCommand in
//  pf_SubprobService_Solver_Manager::manage()) would not reach that shape.

#pragma once

#include <ace/Global_Macros.h>
#include <ace/Log_Msg.h>

#include <dds/DdsDcpsSubscriptionC.h>
#include <dds/DCPS/LocalObject.h>
#include <dds/DCPS/Definitions.h>

#include "MessengerTypeSupportC.h"
#include "MessengerTypeSupportImpl.h"

#include "pf_Globals.h"
#include "pf_Command.h"
#include "pf_Commands.h"

#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <vector>

/**
 * One RESOURCE_ALLOCATION sample, taken by value.
 *
 * Everything is held by value because the listener returns as soon as it has
 * enqueued: nothing may point back into a DDS sample or into the DataReader's
 * buffers.
 */
struct pf_AllocationSnapshot
{
    unsigned long long rmpId = 0ULL;
    unsigned long long rmpServiceId = 0ULL;
    unsigned long long subprobId = 0ULL;
    unsigned long long subprobServiceId = 0ULL;
    unsigned long iterCount = 0UL;

    /** Reserved ALPS search-tree node id; the response echoes it unchanged. */
    unsigned long long searchNodeId = 0ULL;

    std::string payloadKind;
    std::string payloadJson;

    /** Commands that rode along, copied by value (R6 ownership inoculation). */
    std::vector<pfCmd_ns::pfCmd> commands;
};

class pf_ResourceAllocation_Listener
    : public virtual OpenDDS::DCPS::LocalObject<DDS::DataReaderListener>
{
public:

    using Sink = std::function<void(const pf_AllocationSnapshot&)>;

    virtual void on_requested_deadline_missed(
        DDS::DataReader_ptr reader, const DDS::RequestedDeadlineMissedStatus& status);
    virtual void on_requested_incompatible_qos(
        DDS::DataReader_ptr reader, const DDS::RequestedIncompatibleQosStatus& status);
    virtual void on_sample_rejected(
        DDS::DataReader_ptr reader, const DDS::SampleRejectedStatus& status);
    virtual void on_liveliness_changed(
        DDS::DataReader_ptr reader, const DDS::LivelinessChangedStatus& status);
    virtual void on_data_available(DDS::DataReader_ptr reader);
    virtual void on_subscription_matched(
        DDS::DataReader_ptr reader, const DDS::SubscriptionMatchedStatus& status);
    virtual void on_sample_lost(
        DDS::DataReader_ptr reader, const DDS::SampleLostStatus& status);

    /** Where a decoded allocation goes. Called on the DDS thread; must be cheap. */
    void setSink(Sink sink);

    /** This service's own id, used to drop samples addressed elsewhere. */
    void setSubprobServiceId(unsigned long long subprobServiceId);

    /**
     * Clears every per-key iteration watermark.
     *
     * Called when a new module carrying cmd_SETUP arrives, because a new
     * campaign restarts the master's counter and a watermark carried over
     * would make the new campaign's FIRST allocation look stale -- so the
     * child would answer nothing and the master would wait out its reply
     * deadline.
     */
    void resetIterationWatermarks();

    /**
     * THE STALE DROP, as one decision: true to solve this allocation, false to
     * discard it. Records the accepted number as the new watermark.
     *
     * One function, so the safety property can be asserted directly rather
     * than only through a constellation. The rule is deliberately strict: an
     * allocation is accepted only if
     * its iterCount is STRICTLY GREATER than the highest already accepted for
     * its routing key, so a reply from a prior round -- or a prior campaign --
     * arriving late is refused however plausible it looks. A key seen for the
     * first time always passes; there is nothing yet to be stale against.
     *
     * The producer's side of the same contract is that it never reissues a
     * round number: see pf_RmpService_Solver_Manager::m_ResourceRoundHighWater.
     * That holds for one producer PROCESS. A master that starts again counts
     * its rounds from one, and it is a new writer: \p writerInstance is the
     * transport's handle of the writer that sent the sample (0: not known),
     * and a change of writer starts the key's watermark afresh -- another
     * writer's rounds are not the stale ones of the writer before it. A
     * restart (a writer the key has never heard, counting at or below the
     * key's watermark) retires the writer it replaced until
     * resetIterationWatermarks(): a delayed sample of that writer is dropped
     * and counted (pf_IdentityDrops.h) and never resets the current writer's
     * count. Any other change of writer retires no one.
     */
    bool acceptIteration(
        unsigned long long rmpId,
        unsigned long long rmpServiceId,
        unsigned long long subprobId,
        unsigned long long subprobServiceId,
        unsigned long iterCount,
        long long writerInstance = 0LL);

private:

    struct Key
    {
        unsigned long long rmpId = 0ULL;
        unsigned long long rmpServiceId = 0ULL;
        unsigned long long subprobId = 0ULL;
        unsigned long long subprobServiceId = 0ULL;

        bool operator<(const Key& other) const;
    };

    Sink m_Sink;
    unsigned long long m_SubprobServiceId = 0ULL;
    std::mutex m_Mutex;
    std::map<Key, unsigned long> m_Watermarks;
    std::map<Key, long long> m_Writers;   // the writer each key's watermark is last heard from
    // The writers each key has seen replaced (one per restart of its producer), until resetIterationWatermarks().
    std::map<Key, std::set<long long>> m_RetiredWriters;
    // The writers each key has heard, the current one included (one per writer the key hears), until
    // resetIterationWatermarks().
    std::map<Key, std::set<long long>> m_HeardWriters;
};
