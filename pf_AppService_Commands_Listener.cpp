//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************


#if LINUX == 1
#include <sstream>
#include <unistd.h>
#endif

#if WINDOWS == 1
#include <windows.h>
#endif


#include "pf_AppService_Commands_Listener.h"
#include "pf_Error.h"
#include "MessengerTypeSupportC.h"
#include "MessengerTypeSupportImpl.h"

#include <utility>
#include <vector>

void pf_AppService_Commands_Listener::on_requested_deadline_missed
(
    DDS::DataReader_ptr /*reader*/,
    const DDS::RequestedDeadlineMissedStatus& /*status*/
)
{
}

void pf_AppService_Commands_Listener::on_requested_incompatible_qos
(
    DDS::DataReader_ptr /*reader*/,
    const DDS::RequestedIncompatibleQosStatus& /*status*/
)
{
}

void pf_AppService_Commands_Listener::on_sample_rejected
(
    DDS::DataReader_ptr /*reader*/,
    const DDS::SampleRejectedStatus& /*status*/
)
{
}

void pf_AppService_Commands_Listener::on_liveliness_changed
(
    DDS::DataReader_ptr /*reader*/,
    const DDS::LivelinessChangedStatus& /*status*/
)
{
}

void pf_AppService_Commands_Listener::on_data_available(DDS::DataReader_ptr reader)
{
#if Debug_Output >= 1
    std::cout << "\npf_AppService_Commands_Listener::on_data_available()\n";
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
    // listener again.
    DDS::ReturnCode_t error;

    while ((error = reader_i->take_next_sample(message, info)) == DDS::RETCODE_OK)
    {
        // Registry replies carry no correlation ID of their own, so the
        // recipient is what attributes structured records below to this app.
        const pf_ErrorContextScope commandsScope(
            PF_ERROR_CONTEXT().serviceId(message.recipient));

#if Display_Timing == 1
        std::cout << "\npf_AppService_Commands_Listener::on_data_available()\n";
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

        if (info.valid_data)
        {
            // The reply target, loaded ONCE per sample from
            // its slot; every use below is of this copy, which keeps the
            // pf_Utilize alive even if the application retires the slot
            // meanwhile.
            const std::shared_ptr<pf_Utilize> utilize_ptr = m_Utilize.load();

            for (unsigned int i = 0; i < message.pf_Command_seq.length(); i++)
            {
                switch (message.pf_Command_seq[i].command)
                {
                case pfCmd_ns::cmd_REQUEST:
#if Debug_Output >= 1
                    std::cout << "REQUEST command: Should NOT be here!\n";
                    {
                        std::ostringstream pf_record;
                        pf_record.copyfmt(std::cout);
                        pf_record << "command = " << message.pf_Command_seq[i].command << "\n";
                        std::cout << pf_record.str();
                    }
                    for (unsigned int j = 0; j < message.pf_Command_seq[i].options.commandOption_seq.length(); j++)
                    {
                        {
                            std::ostringstream pf_record;
                            pf_record.copyfmt(std::cout);
                            pf_record << "Option " << j << " = " << message.pf_Command_seq[i].options.commandOption_seq[j].option << "\n";
                            std::cout << pf_record.str();
                        }
                        {
                            std::ostringstream pf_record;
                            pf_record.copyfmt(std::cout);
                            pf_record << "Option value " << j << " = " << message.pf_Command_seq[i].options.commandOption_seq[j].value << "\n";
                            std::cout << pf_record.str();
                        }
                    }
#endif
                    break;

                case pfCmd_ns::cmd_UTILIZE:
                    // The reply target must exist before the reply can be stored.
                    //
                    // This is reachable, and it is not defensive padding. The
                    // Register service publishes its UTILIZE reply on a
                    // TRANSIENT_LOCAL writer, so a SECOND pf_App started against a
                    // constellation that already served a first one is handed the
                    // previous reply as durable history -- delivered synchronously
                    // inside create_datareader(), which App.cpp calls well before it
                    // calls setUtilize() (App.cpp, ACE_TMAIN()). The slot is still
                    // null at that instant and every use below would dereference it.
                    //
                    // Dropping the sample is the correct handling, not merely the
                    // safe one: it belongs to a previous app process's request, this
                    // process has not asked for anything yet, and the reply to its
                    // own request arrives later on the same reader -- by which time
                    // the wiring is complete. m_UtilizeGate_ptr is guarded
                    // this way below; this is the same guard on the other pointer.
                    if (utilize_ptr == nullptr)
                    {
                        PF_LOG_WARNING(
                            pf_ErrorCategory::State,
                            pf_ErrorCodes::InvalidState,
                            "A UTILIZE reply arrived before this application wired up its "
                            "utilization target, so it belongs to an earlier request and "
                            "is discarded.");
                        break;
                    }

                    // THE GATE OPENS ONLY ON THE REPLY TO THIS
                    // APPLICATION'S OWN QUERY. The Register echoes the query's
                    // request id (option REQ) on its reply, and pf_Utilize
                    // accepts a reply only when that id is the one outstanding.
                    // Anything else -- above all the Register's TRANSIENT_LOCAL
                    // copy of the PREVIOUS application's reply, which a reader
                    // matched after gate.reset() would otherwise open the gate on -- is
                    // dropped with a record and changes nothing. The map, the
                    // ready flag and the gate are set in pf_Utilize::acceptReply
                    // in the order the shared-object rule requires (the payload before the gate).
                    {
                        std::vector<std::pair<std::string, std::string>> options;
                        for (unsigned int j = 0; j < message.pf_Command_seq[i].options.commandOption_seq.length(); j++)
                        {
                            const char* const option = message.pf_Command_seq[i].options.commandOption_seq[j].option.in();
                            const char* const value = message.pf_Command_seq[i].options.commandOption_seq[j].value.in();
                            options.emplace_back(option ? option : "", value ? value : "");
                        }

                        const pf_UtilizeReplyOutcome outcome = utilize_ptr->acceptReply(options, m_UtilizeGate_ptr);
                        if (!outcome.accepted)
                        {
                            PF_LOG_WARNING_NATIVE(
                                pf_ErrorCategory::State,
                                pf_ErrorCodes::RegistryStaleReply,
                                "request_id=" << (outcome.requestId.empty() ? std::string("-") : outcome.requestId)
                                    << "; expected_request_id="
                                    << (outcome.expectedRequestId.empty() ? std::string("-") : outcome.expectedRequestId),
                                "A UTILIZE reply to another request arrived and was dropped: the registry gate "
                                "opens only on the reply to this application's own query.");
                            break;
                        }
                        if (outcome.staleReadyReset)
                        {
                            // A true duplicate of this application's own reply.
                            PF_LOG_WARNING(
                                pf_ErrorCategory::State,
                                pf_ErrorCodes::InvalidState,
                                "A UTILIZE command arrived while the prior utilization result was still marked ready; the stale ready flag will be reset.");
                        }
                    }
                    break;

                case pfCmd_ns::cmd_SETUP:
#if Debug_Output >= 1
                    std::cout << "SETUP command: Should NOT be here!\n";
                    {
                        std::ostringstream pf_record;
                        pf_record.copyfmt(std::cout);
                        pf_record << "command = " << message.pf_Command_seq[i].command << "\n";
                        std::cout << pf_record.str();
                    }
                    for (unsigned int j = 0; j < message.pf_Command_seq[i].options.commandOption_seq.length(); j++)
                    {
                        {
                            std::ostringstream pf_record;
                            pf_record.copyfmt(std::cout);
                            pf_record << "Option " << j << " = " << message.pf_Command_seq[i].options.commandOption_seq[j].option << "\n";
                            std::cout << pf_record.str();
                        }
                        {
                            std::ostringstream pf_record;
                            pf_record.copyfmt(std::cout);
                            pf_record << "Option value " << j << " = " << message.pf_Command_seq[i].options.commandOption_seq[j].value << "\n";
                            std::cout << pf_record.str();
                        }
                    }
#endif
                    break;

                case pfCmd_ns::cmd_SOLVE:
#if Debug_Output >= 1
                    std::cout << "SOLVE command: Should NOT be here!\n";
                    {
                        std::ostringstream pf_record;
                        pf_record.copyfmt(std::cout);
                        pf_record << "command = " << message.pf_Command_seq[i].command << "\n";
                        std::cout << pf_record.str();
                    }
                    for (unsigned int j = 0; j < message.pf_Command_seq[i].options.commandOption_seq.length(); j++)
                    {
                        {
                            std::ostringstream pf_record;
                            pf_record.copyfmt(std::cout);
                            pf_record << "Option " << j << " = " << message.pf_Command_seq[i].options.commandOption_seq[j].option << "\n";
                            std::cout << pf_record.str();
                        }
                        {
                            std::ostringstream pf_record;
                            pf_record.copyfmt(std::cout);
                            pf_record << "Option value " << j << " = " << message.pf_Command_seq[i].options.commandOption_seq[j].value << "\n";
                            std::cout << pf_record.str();
                        }
                    }
#endif
                    break;

                default:
#if Debug_Output >= 1
                    std::cout << "Unrecognized command: Should NOT be here!\n";
                    {
                        std::ostringstream pf_record;
                        pf_record.copyfmt(std::cout);
                        pf_record << "command = " << message.pf_Command_seq[i].command << "\n";
                        std::cout << pf_record.str();
                    }
                    for (unsigned int j = 0; j < message.pf_Command_seq[i].options.commandOption_seq.length(); j++)
                    {
                        {
                            std::ostringstream pf_record;
                            pf_record.copyfmt(std::cout);
                            pf_record << "Option " << j << " = " << message.pf_Command_seq[i].options.commandOption_seq[j].option << "\n";
                            std::cout << pf_record.str();
                        }
                        {
                            std::ostringstream pf_record;
                            pf_record.copyfmt(std::cout);
                            pf_record << "Option value " << j << " = " << message.pf_Command_seq[i].options.commandOption_seq[j].value << "\n";
                            std::cout << pf_record.str();
                        }
                    }
#endif
                    break;
                }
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

void pf_AppService_Commands_Listener::on_subscription_matched(
    DDS::DataReader_ptr /*reader*/,
    const DDS::SubscriptionMatchedStatus& /*status*/)
{
}

void pf_AppService_Commands_Listener::on_sample_lost(
    DDS::DataReader_ptr /*reader*/,
    const DDS::SampleLostStatus& /*status*/)
{
}

void pf_AppService_Commands_Listener::setUtil(std::shared_ptr<pf_Utilize> utilize_ptr)
{
    m_Utilize.store(std::move(utilize_ptr));
}

std::shared_ptr<pf_Utilize> pf_AppService_Commands_Listener::getUtil()
{
    return m_Utilize.load();
}

void pf_AppService_Commands_Listener::setUtilizeGate(pf_SyncGate* gate_ptr)
{
    m_UtilizeGate_ptr = gate_ptr;
}

pf_SyncGate* pf_AppService_Commands_Listener::getUtilizeGate()
{
    return m_UtilizeGate_ptr;
}
