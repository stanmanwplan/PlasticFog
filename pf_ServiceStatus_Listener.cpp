//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_ServiceStatus_Listener.h"

#include "pf_Results_Gateway.h"

#include "MessengerTypeSupportC.h"
#include "MessengerTypeSupportImpl.h"

#include <sstream>
#include <iostream>

// ---------------------------------------------------------------------------
// pf_ServiceStatus_Listener
// ---------------------------------------------------------------------------

pf_ServiceStatus_Listener::pf_ServiceStatus_Listener(pf_ResultsCollector* collector_ptr)
    : m_Collector_ptr(collector_ptr)
{
}

pf_ServiceStatus_Listener::~pf_ServiceStatus_Listener()
{
}

void pf_ServiceStatus_Listener::on_data_available(DDS::DataReader_ptr reader)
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

    // Drain every available sample per trigger rather than one.
    DDS::ReturnCode_t error = reader_i->take_next_sample(message, info);

    while (error == DDS::RETCODE_OK)
    {
        if (info.valid_data)
        {
            pf_ResultsServiceError serviceError;
            serviceError.originServiceId = message.originServiceId;
            serviceError.category = message.category.in() ? message.category.in() : "";
            serviceError.code = message.code.in() ? message.code.in() : "";
            serviceError.scope = message.scope.in() ? message.scope.in() : "";
            serviceError.iterCount = message.iterCount;
            serviceError.detail = message.detail.in() ? message.detail.in() : "";

            const std::string correlationId =
                message.correlationId.in() ? message.correlationId.in() : "";

            // A readiness record is a child telling ITS
            // master that it adopted a module (docs/design/readiness_barrier.md):
            // a handshake inside the constellation, not a service error and not
            // an account of this application's campaign. It is neither
            // collected nor printed: no document or stream this
            // application writes carries it.
            if (serviceError.code == pf_ErrorCodes::StateModuleAdopted)
            {
                error = reader_i->take_next_sample(message, info);
                continue;
            }

            if (m_Collector_ptr)
            {
                m_Collector_ptr->onServiceStatus(correlationId, serviceError);
            }
            else
            {
                // The legacy demo submission has no collector and no
                // correlation ID, but it is still an application waiting on a
                // solve, and a failure that reaches only some other process's
                // stderr has not reached it.
                //
                // STDERR, not stdout: stdout carries the frozen service
                // banners and harness markers, and the same reasoning that puts
                // the pricing diagnostics on stderr applies here.
                //
                // The line is formatted EXACTLY as pf_Submit_Flow formats its
                // serviceErrors block, so one assertion matches both the legacy
                // and the generalized submission paths.
                {
                    std::ostringstream pf_record;
                    pf_record.copyfmt(std::cerr);
                    pf_record << "  serviceErrors: code=" << serviceError.code
                              << " origin=" << serviceError.originServiceId
                              << " scope=" << serviceError.scope
                              << " category=" << serviceError.category
                              << " iter=" << serviceError.iterCount
                              << " detail=" << serviceError.detail << "\n";
                    std::cerr << pf_record.str();
                }
            }
        }

        error = reader_i->take_next_sample(message, info);
    }

    if (error != DDS::RETCODE_OK && error != DDS::RETCODE_NO_DATA)
    {
        PF_LOG_ERROR_NATIVE(
            pf_ErrorCategory::Transport,
            pf_ErrorCodes::TransportReadFailed,
            "operation=take_next_sample; return_code=" << error,
            "Transport sample read failed.");
    }
}

void pf_ServiceStatus_Listener::on_requested_deadline_missed(
    DDS::DataReader_ptr, const DDS::RequestedDeadlineMissedStatus&)
{
}

void pf_ServiceStatus_Listener::on_requested_incompatible_qos(
    DDS::DataReader_ptr, const DDS::RequestedIncompatibleQosStatus&)
{
}

void pf_ServiceStatus_Listener::on_liveliness_changed(
    DDS::DataReader_ptr, const DDS::LivelinessChangedStatus&)
{
}

void pf_ServiceStatus_Listener::on_subscription_matched(
    DDS::DataReader_ptr, const DDS::SubscriptionMatchedStatus&)
{
}

void pf_ServiceStatus_Listener::on_sample_rejected(
    DDS::DataReader_ptr, const DDS::SampleRejectedStatus&)
{
}

void pf_ServiceStatus_Listener::on_sample_lost(
    DDS::DataReader_ptr, const DDS::SampleLostStatus& status)
{
    pf_ServiceStatus_RecordLost("application", status);
}

// ---------------------------------------------------------------------------
// pf_ServiceStatus_Reader
// ---------------------------------------------------------------------------

pf_ServiceStatus_Reader::pf_ServiceStatus_Reader()
{
}

pf_ServiceStatus_Reader::~pf_ServiceStatus_Reader()
{
}

int pf_ServiceStatus_Reader::setReader(
    pf_Participant* participant_ptr,
    pf_Subscriber* subscriber_ptr,
    pf_ResultsCollector* collector_ptr)
{
    try
    {
        m_Participant_ptr = participant_ptr;
        m_Subscriber_ptr = subscriber_ptr;

        if (subscriber_ptr == nullptr)
        {
            PF_RETURN_ERROR(
                1,
                pf_ErrorCategory::Transport,
                pf_ErrorCodes::TransportEntityCreationFailed,
                "A service-status reader was created without a subscriber.");
        }

        if (!pf_ServiceStatus_CreateTopic(participant_ptr, m_Ts, m_Topic))
        {
            return 1;
        }

        // Deliberately NOT content-filtered on recipient. A producer that has
        // no RT id -- which is every producer on the legacy submission path --
        // broadcasts with recipient 0, and a filter on the app's own id would
        // drop exactly the records this channel exists to deliver. The
        // collector demultiplexes on correlationId instead, which is the field
        // that actually identifies the campaign.
        DDS::DataReaderQos drQos;
        m_Subscriber_ptr->getSubscriber()->get_default_datareader_qos(drQos);
        drQos.reliability.kind = DDS::RELIABLE_RELIABILITY_QOS;
        drQos.durability.kind = DDS::VOLATILE_DURABILITY_QOS;
        pf_ServiceStatus_KeepHistory(drQos);

        m_Listener = new pf_ServiceStatus_Listener(collector_ptr);

        m_DataReader = m_Subscriber_ptr->getSubscriber()->create_datareader(
            m_Topic,
            drQos,
            m_Listener,
            OpenDDS::DCPS::DEFAULT_STATUS_MASK);

        if (!m_DataReader)
        {
            PF_RETURN_ERROR_NATIVE(
                1,
                pf_ErrorCategory::Transport,
                pf_ErrorCodes::TransportEntityCreationFailed,
                "operation=create_datareader; topic=" << PF_SERVICE_STATUS_TOPIC_NAME,
                "Transport reader creation failed.");
        }

        return 0;
    }
    catch (const CORBA::Exception&)
    {
        PF_RETURN_ERROR(
            1,
            pf_ErrorCategory::Transport,
            pf_ErrorCodes::TransportExternalException,
            "Transport middleware raised an exception.");
    }
}
