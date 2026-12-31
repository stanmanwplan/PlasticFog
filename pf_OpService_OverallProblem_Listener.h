//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include <ace/Global_Macros.h>

#include <ace/Log_Msg.h>
#include <ace/OS_NS_stdlib.h>

#include "MessengerTypeSupportC.h"
#include "MessengerTypeSupportImpl.h"

#include <dds/DdsDcpsSubscriptionC.h>
#include <dds/DCPS/LocalObject.h>
#include <dds/DCPS/Definitions.h>

#include "pf_Globals.h"
#include <sstream>

#include "pf_Graph.h"
#include "pf_Rmp_Writer.h"
#include "pf_Subprob_Writer.h"
#include "pf_Rmp_Module.h"
#include "pf_Subprob_Module.h"
#include "pf_OverallProblem_Handoff.h"

#include <thread>

class pf_ServiceStatus_Writer;

/** The samples the listener hands to the service main. */
typedef pf_SampleHandoffQueue<pfMessenger::OVERALL_PROBLEM> pf_OverallProblemHandoffQueue;

class pf_OpService_OverallProblem_Listener
    : public virtual OpenDDS::DCPS::LocalObject<DDS::DataReaderListener>
{
private:

    pf_Rmp_Writer* m_Rmp_Writer_ptr = nullptr;
    pf_Subprob_Writer* m_Subprob_Writer_ptr = nullptr;

public:

    /**
     * Installs this service's PF_SERVICE_STATUS writer (producer P3 -- the
     * NACK channel).
     *
     * Static because the listener instance is created inside
     * pf_OpService_OverallProblem_Reader::setReader() and the service main
     * never holds a pointer to it. One listener exists per process.
     */
    static void setStatusWriter(pf_ServiceStatus_Writer* writer_ptr);

    /**
     * Publishes a rejection for a submission this service cannot distribute,
     * with scope "overall" so that the submitting application short-circuits
     * its results wait instead of timing out against a solve that is never
     * started.
     *
     * \p correlationId is the rejected sample's campaign CID
     * (pf_OverallProblemCorrelationId, pf_OverallProblem_Handoff.h). The
     * collector ends a campaign only on a NACK that names it; an empty one is
     * a broadcast diagnostic and is sent only when the sample yields no CID.
     */
    static void publishNack(
        const char* code,
        unsigned long long overallProblemId,
        unsigned long long recipient,
        const std::string& correlationId,
        const std::string& detail);

    /**
     * The queue on_data_available() hands each valid sample to,
     * and the thread that drains it -- the caller, the service main -- which
     * is the only thread distribute() runs on. Static for the reason
     * setStatusWriter() is; set BEFORE the DataReader exists (a durable sample can
     * arrive inside create_datareader()), and cleared after the participant's
     * teardown.
     */
    static void setHandoffQueue(pf_OverallProblemHandoffQueue* queue_ptr);

    /**
     * ONE sample, distributed to the end on the calling
     * thread -- the graph reconstructed under a guard (a reader that throws or
     * fails is a NACK, graph.reconstruct_failed, and the service goes on), the
     * hierarchy and the plan checked, every module published and every NACK
     * sent from here. Never called from a DDS callback.
     */
    static void distribute(
        const pfMessenger::OVERALL_PROBLEM& ovrMessage,
        pf_Rmp_Writer* rmpWriter_ptr,
        pf_Subprob_Writer* subprobWriter_ptr);

    pf_OpService_OverallProblem_Listener(pf_Rmp_Writer* rmpWriter_ptr, pf_Subprob_Writer* subprobWriter_ptr);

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

    void setSubprobWriter(pf_Subprob_Writer* subprobWriter_ptr);

    pf_Subprob_Writer* getSubprobWriter();

    void setRmpWriter(pf_Rmp_Writer* rmpWriter_ptr);

    pf_Rmp_Writer* getRmpWriter();
};




