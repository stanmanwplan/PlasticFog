//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
//  The RESOURCE_RESPONSE listener -- what a resource MASTER hears back.
//
//  Thin, on the same discipline as pf_ResourceAllocation_Listener: decode,
//  check the routing keys, copy by value, hand to the sink, return. Nothing
//  installs an LP row on a DDS receive thread; the master's own thread does
//  that when it drains its response table.
//
//  The ONE deliberate exception is the same one pf_Child_Status_Listener
//  documents and for the same reason: the sink runs on the DDS thread and its
//  only job is to fill a response slot and open its gate. A master blocked in
//  pf_ResponseTable::waitForBlock() cannot drain anything, so the thread that
//  knows the record arrived has to be the one that wakes it.

#pragma once

#include <atomic>
#include <ace/Global_Macros.h>
#include <ace/Log_Msg.h>

#include <dds/DdsDcpsSubscriptionC.h>
#include <dds/DCPS/LocalObject.h>
#include <dds/DCPS/Definitions.h>

#include "MessengerTypeSupportC.h"
#include "MessengerTypeSupportImpl.h"

#include "pf_Globals.h"
#include "pf_PeerLiveness.h"   // the master's peer-liveness set

#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <string>

/**
 * One RESOURCE_RESPONSE sample, taken by value.
 *
 * subproblemFeasible and qualityMetric are lifted out of the JSON into typed
 * fields on the wire (see Messenger.idl) because they are what the master's
 * loop branches on BEFORE it parses anything: an infeasible answer contributes
 * a feasibility cut and no upper bound, a feasible one contributes an
 * optimality cut and a recourse cost that enters the upper bound.
 */
struct pf_ResponseSnapshot
{
    unsigned long long rmpId = 0ULL;
    unsigned long long rmpServiceId = 0ULL;
    unsigned long long subprobId = 0ULL;
    unsigned long long subprobServiceId = 0ULL;
    unsigned long iterCount = 0UL;

    /** Echoed back from the request; reserved, always 0 in this release. */
    unsigned long long searchNodeId = 0ULL;

    std::string payloadKind;   // "feasibility_cut" | "optimality_cut" | "no_cut"
    std::string payloadJson;   // pf.cut.v1
    bool subproblemFeasible = false;
    double qualityMetric = 0.0;
};

class pf_ResourceResponse_Listener
    : public virtual OpenDDS::DCPS::LocalObject<DDS::DataReaderListener>
{
public:

    using Sink = std::function<void(const pf_ResponseSnapshot&)>;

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

    /** Where a decoded response goes. Runs on the DDS thread; must be cheap. */
    void setSink(Sink sink);

    /** This master's own service id, used to drop responses addressed elsewhere. */
    void setRmpServiceId(unsigned long long rmpServiceId);

    /**
     * The master's PEER-LIVENESS SET this
     * listener writes on the DDS thread -- a response LEARNS its writer's
     * handle (publication_handle -> subprobServiceId); the liveliness and
     * matched hooks MARK a learned handle's id lost or alive again. Set after setReader()
     * (App_Rmp_Service.cpp); null marks nothing.
     */
    void setPeerLiveness(pf_PeerLiveness* peers_ptr);

    /**
     * The iteration the master is currently collecting for.
     *
     * The master side drops by EXACT round rather than by high-water mark,
     * which is the one place the two listeners differ. A price master can use
     * a late column from an earlier round -- it is still a valid proposal. A
     * resource master cannot use a late CUT the same way: the cut is derived
     * from a specific allocation, and crediting it to the round in flight
     * would attribute a bound to an allocation that is never sent this round.
     * Late responses are therefore dropped and counted, not absorbed.
     */
    void setCollectingIteration(unsigned long iterCount);

    /** How many responses have been dropped as belonging to another round. */
    unsigned long lateResponseCount() const;

private:

    Sink m_Sink;
    unsigned long long m_RmpServiceId = 0ULL;
    // atomic: installed on the service's thread once its data reader exists, read by that data reader's callbacks
    std::atomic<pf_PeerLiveness*> m_Peers_ptr{nullptr};
    mutable std::mutex m_Mutex;
    unsigned long m_CollectingIteration = 0UL;
    unsigned long m_LateResponses = 0UL;
};
