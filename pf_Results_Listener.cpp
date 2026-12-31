//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************


#include "pf_Results_Listener.h"
#include "pf_Error.h"
#include "MessengerTypeSupportC.h"
#include "MessengerTypeSupportImpl.h"

#include <sstream>
#include <iostream>

void
pf_Results_Listener::on_requested_deadline_missed(
    DDS::DataReader_ptr /*reader*/,
    const DDS::RequestedDeadlineMissedStatus& /*status*/)
{
}

void
pf_Results_Listener::on_requested_incompatible_qos(
    DDS::DataReader_ptr /*reader*/,
    const DDS::RequestedIncompatibleQosStatus& /*status*/)
{
}

void
pf_Results_Listener::on_sample_rejected(
    DDS::DataReader_ptr /*reader*/,
    const DDS::SampleRejectedStatus& /*status*/)
{
}

void
pf_Results_Listener::on_liveliness_changed(
    DDS::DataReader_ptr /*reader*/,
    const DDS::LivelinessChangedStatus& /*status*/)
{
}

void
pf_Results_Listener::on_data_available(DDS::DataReader_ptr reader)
{
    pfMessenger::OVERALL_RESULTSDataReader_var reader_i =
        pfMessenger::OVERALL_RESULTSDataReader::_narrow(reader);

    if (!reader_i) {
        PF_RETURN_ERROR_VOID_NATIVE(
            pf_ErrorCategory::Transport,
            pf_ErrorCodes::TransportTypeMismatch,
            "operation=_narrow",
            "Transport entity did not match the expected message type.");
    }

    pfMessenger::OVERALL_RESULTS message;
    DDS::SampleInfo info;

    // Drain every available sample per trigger rather than one.
    DDS::ReturnCode_t error = reader_i->take_next_sample(message, info);

    while (error == DDS::RETCODE_OK)
    {

#if Display_Timing == 1
        std::cout << "\npf_Results_Listener::on_data_available()\n";
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cout);
            pf_record << "SampleInfo.sample_rank = " << info.sample_rank << std::endl;
            std::cout << pf_record.str();
            std::cout.flush();
        }
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cout);
            pf_record << "SampleInfo.instance_state = " << info.instance_state << std::endl;
            std::cout << pf_record.str();
            std::cout.flush();
        }
        std::cout << "Time = ";
        time_t now;
        now = time(0);
        char* dt;
        dt = ctime(&now);
        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cout);
            pf_record << "The time in milliseconds is: " << dt << std::endl;
            std::cout << pf_record.str();
            std::cout.flush();
        }
        std::cout << "\n";
#endif

        /*
        // current date/time based on current system
        time_t t = time(0);

        // convert t to string form
        char* dt = ctime(&t);

        {
            std::ostringstream pf_record;
            pf_record.copyfmt(std::cout);
            pf_record << "The time in milliseconds is: " << dt << std::endl;
            std::cout << pf_record.str();
            std::cout.flush();
        }

        std::cout << "\n";
        */

        if (info.valid_data)
        {
            // The correlation ID is a typed wire field, so it is available even
            // when the payload turns out to be undecodable.
            const pf_ErrorContextScope resultsScope(
                PF_ERROR_CONTEXT()
                    .correlationId(message.correlationId.in()
                        ? message.correlationId.in() : "")
                    .moduleId(message.overallProblemId)
                    .serviceId(message.recipient));

            pf_ResultsEnvelope envelope;
            const pf_Status decoded = pf_ResultsCollector::decode(message, envelope);
            if (!decoded)
            {
                // A malformed payload must not stop the DataReader: log the
                // routing fields, which are typed and therefore still
                // trustworthy, and carry on with the next sample.
                PF_LOG_ERROR_NATIVE(
                    pf_ErrorCategory::Data,
                    pf_ErrorCodes::InvalidData,
                    "correlation_id=" << message.correlationId.in()
                        << "; overall_problem_id=" << message.overallProblemId
                        << "; scope=" << message.scope.in(),
                    "A results envelope could not be decoded and was discarded.");
            }
            else if (m_Collector_ptr)
            {
                m_Collector_ptr->onEnvelope(envelope);
            }
            else
            {
                {
                    std::ostringstream pf_record;
                    pf_record.copyfmt(std::cout);
                    pf_record << "OVERALL_RESULTS received for overall problem "
                              << message.overallProblemId << " (correlation "
                              << message.correlationId.in() << "): "
                              << envelope.toSummaryText() << "\n";
                    std::cout << pf_record.str();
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

void
pf_Results_Listener::setCollector(pf_ResultsCollector* collector_ptr)
{
    m_Collector_ptr = collector_ptr;
}

pf_ResultsCollector*
pf_Results_Listener::getCollector()
{
    return m_Collector_ptr;
}

void
pf_Results_Listener::on_subscription_matched(
    DDS::DataReader_ptr /*reader*/,
    const DDS::SubscriptionMatchedStatus& /*status*/)
{
}

void
pf_Results_Listener::on_sample_lost(
    DDS::DataReader_ptr /*reader*/,
    const DDS::SampleLostStatus& /*status*/)
{
}
