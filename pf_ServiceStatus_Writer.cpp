//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_ServiceStatus_Writer.h"

#include "MessengerTypeSupportC.h"
#include "MessengerTypeSupportImpl.h"

#include "pf_PeerLiveness.h"   // pf_PeerLeaseSeconds

#include <iostream>

const char* const PF_SERVICE_STATUS_TOPIC_NAME = "PF_SERVICE_STATUS";

namespace
{
    // Kept as a file-local alias so the body below reads as a static helper's
    // would; the exported name is what the reading side links against.
    bool createStatusTopic(
        pf_Participant* participant_ptr,
        pfMessenger::PF_SERVICE_STATUSTypeSupport_var& typeSupport,
        DDS::Topic_var& topic)
    {
        return pf_ServiceStatus_CreateTopic(participant_ptr, typeSupport, topic);
    }
}


void pf_ServiceStatus_RecordLost(const char* reader, const DDS::SampleLostStatus& status)
{
    PF_LOG_WARNING_NATIVE(
        pf_ErrorCategory::Transport,
        pf_ErrorCodes::TransportReadFailed,
        "operation=history; topic=" << PF_SERVICE_STATUS_TOPIC_NAME << "; reader=" << reader
            << "; lost=" << status.total_count_change << "; lost_total=" << status.total_count
            << "; history_depth=" << pf_ServiceStatusHistoryDepth,
        "Status samples were replaced in this reader's history before they were read.");
}

bool pf_ServiceStatus_CreateTopic(
    pf_Participant* participant_ptr,
    pfMessenger::PF_SERVICE_STATUSTypeSupport_var& typeSupport,
    DDS::Topic_var& topic)
{
        if (participant_ptr == nullptr)
        {
            PF_LOG_ERROR(
                pf_ErrorCategory::Transport,
                pf_ErrorCodes::TransportEntityCreationFailed,
                "A service-status endpoint was created without a participant.");
            return false;
        }

        typeSupport = new pfMessenger::PF_SERVICE_STATUSTypeSupportImpl;
        if (typeSupport->register_type(participant_ptr->getDdsParticipant_var(), "")
            != DDS::RETCODE_OK)
        {
            PF_LOG_ERROR_NATIVE(
                pf_ErrorCategory::Transport,
                pf_ErrorCodes::TransportTypeRegistrationFailed,
                "operation=register_type; topic=" << PF_SERVICE_STATUS_TOPIC_NAME,
                "Transport message type registration failed.");
            return false;
        }

        CORBA::String_var typeName = typeSupport->get_type_name();

        topic = participant_ptr->getDdsParticipant_var()->create_topic(
            PF_SERVICE_STATUS_TOPIC_NAME,
            typeName,
            TOPIC_QOS_DEFAULT,
            0,
            OpenDDS::DCPS::DEFAULT_STATUS_MASK);

        if (!topic)
        {
            PF_LOG_ERROR_NATIVE(
                pf_ErrorCategory::Transport,
                pf_ErrorCodes::TransportEntityCreationFailed,
                "operation=create_topic; topic=" << PF_SERVICE_STATUS_TOPIC_NAME,
                "Transport topic creation failed.");
            return false;
        }

        return true;
}

// ---------------------------------------------------------------------------
// pf_ServiceStatus_Writer
// ---------------------------------------------------------------------------

pf_ServiceStatus_Writer::pf_ServiceStatus_Writer()
{
}

pf_ServiceStatus_Writer::~pf_ServiceStatus_Writer()
{
}

const char* pf_ServiceStatus_Writer::categoryToString(pf_ErrorCategory category) noexcept
{
    switch (category)
    {
    case pf_ErrorCategory::General:       return "general";
    case pf_ErrorCategory::Configuration: return "configuration";
    case pf_ErrorCategory::Validation:    return "validation";
    case pf_ErrorCategory::State:         return "state";
    case pf_ErrorCategory::Transport:     return "transport";
    case pf_ErrorCategory::Data:          return "data";
    case pf_ErrorCategory::Persistence:   return "persistence";
    case pf_ErrorCategory::FileSystem:    return "filesystem";
    case pf_ErrorCategory::Compile:       return "compile";
    case pf_ErrorCategory::Solver:        return "solver";
    case pf_ErrorCategory::Internal:      return "internal";
    }
    return "general";
}

int pf_ServiceStatus_Writer::setWriter(
    pf_Participant* participant_ptr,
    pf_Publisher* publisher_ptr)
{
    try
    {
        m_Participant_ptr = participant_ptr;
        m_Publisher_ptr = publisher_ptr;

        if (publisher_ptr == nullptr)
        {
            PF_RETURN_ERROR(
                1,
                pf_ErrorCategory::Transport,
                pf_ErrorCodes::TransportEntityCreationFailed,
                "A service-status writer was created without a publisher.");
        }

        if (!createStatusTopic(participant_ptr, m_Ts, m_Topic))
        {
            return 1;
        }

        // Reliable, but volatile, for the same reason OVERALL_RESULTS is: a
        // status record is meaningful only to a live waiter, and durable
        // history would replay a previous campaign's failure to a late-joining
        // application that had nothing to do with it.
        DDS::DataWriterQos dwQos;
        m_Publisher_ptr->getPublisher()->get_default_datawriter_qos(dwQos);
        dwQos.reliability.kind = DDS::RELIABLE_RELIABILITY_QOS;
        dwQos.durability.kind = DDS::VOLATILE_DURABILITY_QOS;
        pf_ServiceStatus_KeepHistory(dwQos);
        // The OFFERED half of the liveliness contract on
        // this channel -- AUTOMATIC 5 s (the price pair's number), so a master's
        // status reader (requesting 15 s) sees a child's
        // silence here too, for a child lost before its reply writer matched.
        // OFFERED <= REQUESTED keeps every reader compatible, the application's
        // default-lease reader included.
        dwQos.liveliness.kind = DDS::AUTOMATIC_LIVELINESS_QOS;
        dwQos.liveliness.lease_duration.sec = pf_PeerLeaseSeconds;
        dwQos.liveliness.lease_duration.nanosec = 0;

        m_DataWriter = m_Publisher_ptr->getPublisher()->create_datawriter(
            m_Topic,
            dwQos,
            0,
            OpenDDS::DCPS::DEFAULT_STATUS_MASK);

        if (!m_DataWriter)
        {
            PF_RETURN_ERROR_NATIVE(
                1,
                pf_ErrorCategory::Transport,
                pf_ErrorCodes::TransportEntityCreationFailed,
                "operation=create_datawriter; topic=" << PF_SERVICE_STATUS_TOPIC_NAME,
                "Transport writer creation failed.");
        }

        m_DataWriter_Status = pfMessenger::PF_SERVICE_STATUSDataWriter::_narrow(m_DataWriter);
        if (!m_DataWriter_Status)
        {
            PF_RETURN_ERROR_NATIVE(
                1,
                pf_ErrorCategory::Transport,
                pf_ErrorCodes::TransportTypeMismatch,
                "operation=_narrow; topic=" << PF_SERVICE_STATUS_TOPIC_NAME,
                "Transport entity did not match the expected message type.");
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

bool pf_ServiceStatus_Writer::ready() const
{
    return m_DataWriter_Status.in() != nullptr;
}

DDS::InstanceHandle_t pf_ServiceStatus_Writer::instanceHandle() const
{
    return CORBA::is_nil(m_DataWriter.in()) ? DDS::HANDLE_NIL : m_DataWriter->get_instance_handle();
}

int pf_ServiceStatus_Writer::publish(
    std::uint64_t recipient,
    std::uint64_t originServiceId,
    const std::string& correlationId,
    const std::string& category,
    const std::string& code,
    const std::string& scope,
    std::uint32_t iterCount,
    const std::string& detail)
{
    if (!ready())
    {
        // Not an error at every call site: a service main that has not created
        // the channel still runs, it simply cannot escalate. Reported at
        // warning so a missing channel is visible without being fatal.
        PF_LOG_WARNING_NATIVE(
            pf_ErrorCategory::Transport,
            pf_ErrorCodes::TransportWriteFailed,
            "code=" << code << "; scope=" << scope
                << "; origin_service_id=" << originServiceId,
            "A service status could not be published because no status writer is configured.");
        return 1;
    }

    try
    {
        pfMessenger::PF_SERVICE_STATUS message;
        message.recipient = recipient;
        message.originServiceId = originServiceId;
        message.correlationId = correlationId.c_str();
        message.category = category.c_str();
        message.code = code.c_str();
        message.scope = scope.c_str();
        message.iterCount = iterCount;
        message.detail = detail.c_str();

        const DDS::InstanceHandle_t instanceHandle =
            m_DataWriter_Status->register_instance(message);

        const DDS::ReturnCode_t error = m_DataWriter_Status->write(message, instanceHandle);
        if (error != DDS::RETCODE_OK)
        {
            PF_RETURN_ERROR_NATIVE(
                1,
                pf_ErrorCategory::Transport,
                pf_ErrorCodes::TransportWriteFailed,
                "operation=write; return_code=" << error << "; code=" << code,
                "A service status sample could not be written.");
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

