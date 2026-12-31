//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_Control_Commands_Listener.h"

#include "pf_Error.h"

#include "MessengerTypeSupportC.h"
#include "MessengerTypeSupportImpl.h"

#include <iostream>

void pf_Control_Commands_Listener::set_MyServiceId(unsigned long long myServiceId)
{
    m_MyServiceId = myServiceId;
}

void pf_Control_Commands_Listener::setArrivalHook(ArrivalHook hook)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_ArrivalHook = std::move(hook);
}

std::size_t pf_Control_Commands_Listener::drainCommands(
    std::vector<pfCmd_ns::pfCmd>& out)
{
    std::vector<pfCmd_ns::pfCmd> taken;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        taken.swap(m_Pending);
    }

    const std::size_t drained = taken.size();
    for (std::vector<pfCmd_ns::pfCmd>::iterator it = taken.begin();
         it != taken.end();
         it++)
    {
        out.push_back(*it);
    }
    return drained;
}

void pf_Control_Commands_Listener::on_requested_deadline_missed(
    DDS::DataReader_ptr /*reader*/,
    const DDS::RequestedDeadlineMissedStatus& /*status*/)
{
}

void pf_Control_Commands_Listener::on_requested_incompatible_qos(
    DDS::DataReader_ptr /*reader*/,
    const DDS::RequestedIncompatibleQosStatus& /*status*/)
{
}

void pf_Control_Commands_Listener::on_sample_rejected(
    DDS::DataReader_ptr /*reader*/,
    const DDS::SampleRejectedStatus& /*status*/)
{
}

void pf_Control_Commands_Listener::on_liveliness_changed(
    DDS::DataReader_ptr /*reader*/,
    const DDS::LivelinessChangedStatus& /*status*/)
{
}

void pf_Control_Commands_Listener::on_data_available(DDS::DataReader_ptr reader)
{
#if Debug_Output >= 1
    std::cout << "pf_Control_Commands_Listener::on_data_available\n";
#endif

    pfMessenger::PF_COMMANDSDataReader_var reader_i =
        pfMessenger::PF_COMMANDSDataReader::_narrow(reader);

    if (!reader_i)
    {
        PF_RETURN_ERROR_VOID_NATIVE(
            pf_ErrorCategory::Transport,
            pf_ErrorCodes::TransportTypeMismatch,
            "operation=_narrow",
            "Transport entity did not match the expected message type.");
    }

    pfMessenger::PF_COMMANDS message;
    DDS::SampleInfo info;

    // Drain every available sample per trigger rather than one: a single take
    // per notification strands queued samples until the next arrival wakes the
    // listener again. The same reason the subproblem and register listeners
    // loop here.
    DDS::ReturnCode_t error;

    while ((error = reader_i->take_next_sample(message, info)) == DDS::RETCODE_OK)
    {
        if (!info.valid_data)
        {
            continue;
        }

        // Recipient validation. PF_COMMANDS is keyed on recipient and this
        // reader is created against a content-filtered topic pinned to
        // "recipient=<thisService_id>", so a mismatch here means the filter did
        // not do its job. That is worth a record rather than a silent drop --
        // it is evidence about the transport, not routine traffic -- but it is
        // NOT worth acting on, so the sample is discarded either way.
        if (message.recipient != m_MyServiceId)
        {
            PF_LOG_WARNING_NATIVE(
                pf_ErrorCategory::Validation,
                pf_ErrorCodes::InvalidArgument,
                "recipient=" << message.recipient
                    << "; my_service_id=" << m_MyServiceId,
                "A PF_COMMANDS sample addressed to another service reached this "
                "RMP service's filtered reader; it was discarded.");
            continue;
        }

        // Copy the payloads out of the DDS sample and queue them. Nothing below
        // this point interprets a verb: which commands are legal in which state
        // is the solver machine's question, answered on the service thread by
        // the existing queueHandlers/deferral rules.
        std::vector<pfCmd_ns::pfCmd> batch;
        batch.reserve(message.pf_Command_seq.length());

        for (unsigned int i = 0U; i < message.pf_Command_seq.length(); i++)
        {
            pfCmd_ns::pfCmd payload;
            payload.command = message.pf_Command_seq[i].command;

            const unsigned int optionCount =
                message.pf_Command_seq[i].options.commandOption_seq.length();
            for (unsigned int j = 0U; j < optionCount; j++)
            {
                payload.options.push_back(std::make_pair(
                    std::string(message.pf_Command_seq[i].options.commandOption_seq[j].option.in()),
                    std::string(message.pf_Command_seq[i].options.commandOption_seq[j].value.in())));
            }

            batch.push_back(payload);
        }

        // The hook sees each command before it is queued, so a
        // release does not wait for a service thread that is parked.
        ArrivalHook hook;
        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            hook = m_ArrivalHook;
        }
        if (hook)
        {
            for (const pfCmd_ns::pfCmd& payload : batch)
            {
                hook(payload);
            }
        }

        if (!batch.empty())
        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            for (std::vector<pfCmd_ns::pfCmd>::const_iterator it = batch.begin();
                 it != batch.end();
                 it++)
            {
                m_Pending.push_back(*it);
            }
        }
    }

    if (error != DDS::RETCODE_NO_DATA)
    {
        PF_LOG_ERROR_NATIVE(
            pf_ErrorCategory::Transport,
            pf_ErrorCodes::TransportReadFailed,
            "operation=take_next_sample; return_code=" << error,
            "Transport sample read failed.");
    }
}

void pf_Control_Commands_Listener::on_subscription_matched(
    DDS::DataReader_ptr /*reader*/,
    const DDS::SubscriptionMatchedStatus& /*status*/)
{
}

void pf_Control_Commands_Listener::on_sample_lost(
    DDS::DataReader_ptr /*reader*/,
    const DDS::SampleLostStatus& /*status*/)
{
}
