//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include "pf_ServiceStatus_Writer.h"

#include "pf_Subscriber.h"

class pf_ResultsCollector;

/**
 * Subscribes to PF_SERVICE_STATUS and folds arrivals into a pf_ResultsCollector,
 * which is what puts a remote failure into the submitting application's final
 * printout instead of leaving it in some other process's stderr.
 *
 * The listener is thin by construction: it decodes the sample,
 * hands it to the collector and returns. No solve state is touched here.
 */
class pf_ServiceStatus_Listener
    : public virtual OpenDDS::DCPS::LocalObject<DDS::DataReaderListener>
{
public:

    explicit pf_ServiceStatus_Listener(pf_ResultsCollector* collector_ptr);
    virtual ~pf_ServiceStatus_Listener();

    virtual void on_data_available(DDS::DataReader_ptr reader);

    virtual void on_requested_deadline_missed(
        DDS::DataReader_ptr, const DDS::RequestedDeadlineMissedStatus&);
    virtual void on_requested_incompatible_qos(
        DDS::DataReader_ptr, const DDS::RequestedIncompatibleQosStatus&);
    virtual void on_liveliness_changed(
        DDS::DataReader_ptr, const DDS::LivelinessChangedStatus&);
    virtual void on_subscription_matched(
        DDS::DataReader_ptr, const DDS::SubscriptionMatchedStatus&);
    virtual void on_sample_rejected(
        DDS::DataReader_ptr, const DDS::SampleRejectedStatus&);
    virtual void on_sample_lost(
        DDS::DataReader_ptr, const DDS::SampleLostStatus&);

private:

    pf_ResultsCollector* m_Collector_ptr = nullptr;
};

/**
 * Creates the PF_SERVICE_STATUS reader and its listener. Mirrors
 * pf_ServiceStatus_Writer: type registration, topic and reader in one call.
 */
class pf_ServiceStatus_Reader
{
public:

    pf_ServiceStatus_Reader();
    ~pf_ServiceStatus_Reader();

    [[nodiscard]] int setReader(
        pf_Participant* participant_ptr,
        pf_Subscriber* subscriber_ptr,
        pf_ResultsCollector* collector_ptr);

private:

    pf_Participant* m_Participant_ptr = nullptr;
    pf_Subscriber* m_Subscriber_ptr = nullptr;
    pfMessenger::PF_SERVICE_STATUSTypeSupport_var m_Ts;
    DDS::Topic_var m_Topic;
    DDS::DataReader_var m_DataReader;
    DDS::DataReaderListener_var m_Listener;
};
