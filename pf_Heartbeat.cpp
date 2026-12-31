//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_Heartbeat.h"

#include "pf_BuildStamp.h"
#include "pf_Command.h"
#include "pf_Commands.h"
#include "pf_DdsWaits.h"
#include "pf_Commands_Writer.h"
#include "pf_Error.h"
#include "pf_ReannounceGate.h"
#include "pf_StopWait.h"

#include <dds/DCPS/transport/framework/TransportConfig.h>
#include <dds/DCPS/transport/framework/TransportRegistry.h>
#include <dds/DCPS/transport/tcp/TcpInst.h>
#include <dds/DCPS/transport/tcp/TcpInst_rch.h>

#include <chrono>
#include <cstdlib>
#include <mutex>
#include <string>

#include <unistd.h>

namespace
{
    const long PF_HEARTBEAT_SECONDS_DEFAULT = 10L;
    const long PF_HEARTBEAT_SECONDS_MIN = 1L;
    const long PF_HEARTBEAT_SECONDS_MAX = 300L;

    /** How finely the inter-heartbeat sleep is sliced, for a prompt join. */
    const int PF_HEARTBEAT_SLICE_MILLISECONDS = 100;

    /**
     * How long a heartbeat waits for a matched reader before it
     * is skipped with its warning -- pf_Commands::publish()'s own 60 s,
     * waited here in stop slices.
     */
    const long PF_HEARTBEAT_MATCH_WAIT_SECONDS = PF_DDS_MATCH_WAIT_SECONDS;

    /**
     * The process's announcement (pf_Heartbeat::announceAs()).
     * Written by the service main before the heartbeat thread starts and read
     * by that thread, so it is copied out under its mutex.
     */
    struct pf_Announcement
    {
        unsigned long long serviceId = 0ULL;
        std::string serviceType;
        std::string host;
        std::string endpoint;
        pf_Commands_Writer* commandsWriter_ptr = nullptr;
    };

    std::mutex& announcementMutex()
    {
        static std::mutex mutex;
        return mutex;
    }

    pf_Announcement& announcementSlot()
    {
        static pf_Announcement announcement;
        return announcement;
    }

    pf_Announcement currentAnnouncement()
    {
        std::lock_guard<std::mutex> lock(announcementMutex());
        return announcementSlot();
    }

    /**
     * The machine's hostname, as this process reads it.
     * Empty when it cannot be read; the acknowledgement then shows "-".
     */
    std::string readHostName()
    {
        char name[256] = {0};
        if (::gethostname(name, sizeof(name) - 1U) != 0)
        {
            return std::string();
        }
        return std::string(name);
    }

    /**
     * The DDS transport address this process's participant
     * advertises to its peers -- the TCP transport's locator, "<host>:<port>"
     * with the port its acceptor is given (OpenDDS TcpInst), spelled
     * "tcp://<host>:<port>". Read after the participant's writers exist, so
     * the transport is configured. Empty when no TCP instance advertises one.
     */
    std::string readTransportEndpoint()
    {
        const OpenDDS::DCPS::TransportConfig_rch config = TheTransportRegistry->global_config();
        if (config.is_nil())
        {
            return std::string();
        }
        for (const OpenDDS::DCPS::TransportInst_rch& instance : config->instances_)
        {
            const OpenDDS::DCPS::TcpInst_rch tcp =
                OpenDDS::DCPS::dynamic_rchandle_cast<OpenDDS::DCPS::TcpInst>(instance);
            if (!tcp.is_nil())
            {
                const std::string address = tcp->get_locator_address();
                if (!address.empty())
                {
                    return "tcp://" + address;
                }
            }
        }
        return std::string();
    }

    /**
     * The announcement's fields as options, after whatever the command already
     * carries -- the ADD's "A", or the heartbeat's "B". The ADD and every
     * heartbeat call this one function, so they cannot drift apart.
     */
    void addAnnouncementOptions(pf_Command& command, const pf_Announcement& announcement)
    {
        if (!announcement.serviceType.empty())
        {
            command.addCmdOption("T", announcement.serviceType);
        }
        // Where the service is, under the letters the
        // Register reads (pf_RegService_Commands_Listener.cpp, "H" and "P").
        if (!announcement.host.empty())
        {
            command.addCmdOption("H", announcement.host);
        }
        if (!announcement.endpoint.empty())
        {
            command.addCmdOption("P", announcement.endpoint);
        }
        // THE BUILD STAMP -- the short
        // commit this binary is built from (pf_BuildStamp.h) -- under the
        // letter V, on the ADD and on every heartbeat, so the Register records
        // it and warns, never refuses, when a registrant's commit differs from
        // its own (registry.build_stamp_mismatch). A Register that predates
        // the letter ignores it as it ignores any option it does not read.
        command.addCmdOption("V", PF_BUILD_STAMP);
    }
}

void pf_Heartbeat::announceAs(
    unsigned long long serviceId,
    const std::string& serviceType,
    pf_Commands_Writer* commandsWriter_ptr)
{
    std::lock_guard<std::mutex> lock(announcementMutex());
    pf_Announcement& announcement = announcementSlot();
    announcement.serviceId = serviceId;
    announcement.serviceType = serviceType;
    announcement.host = readHostName();
    announcement.endpoint = readTransportEndpoint();
    announcement.commandsWriter_ptr = commandsWriter_ptr;
}

/**
 * The re-announcement request's reader -- listener-less, on a
 * content-filtered PF_COMMANDS topic pinned to recipient 0, on the
 * participant and topic of the registration writer. Created by start(),
 * polled by run(), deleted by stop(). With it, the gate
 * that decides which Register's request is answered, by the publication that
 * sent it (pf_ReannounceGate.h).
 */
struct pf_Heartbeat::RequestReader
{
    DDS::DomainParticipant_var participant;
    DDS::ContentFilteredTopic_var topic;
    DDS::Subscriber_var subscriber;
    pfMessenger::PF_COMMANDSDataReader_var reader;
    pf_ReannounceGate gate;
};

pf_Command* pf_Heartbeat::registrationCommand()
{
    const pf_Announcement announcement = currentAnnouncement();
    pf_Command* add_ptr = new pf_Command;
    add_ptr->setCmd(pfCmd_ns::cmd_REGISTER);
    add_ptr->addCmdOption("A", std::to_string(announcement.serviceId));
    addAnnouncementOptions(*add_ptr, announcement);
    return add_ptr;
}

long pf_Heartbeat::intervalSeconds()
{
    // A function-local static is initialised on first use and its
    // initialisation is thread-safe, so the getenv, the parse and the single
    // log line all happen exactly once no matter how many services in one
    // process reach this point.
    static const long seconds = []() -> long
    {
        const char* const raw = std::getenv("PF_HEARTBEAT_SECONDS");
        if (raw == nullptr || raw[0] == '\0')
        {
            return PF_HEARTBEAT_SECONDS_DEFAULT;
        }

        char* end = nullptr;
        const long parsed = std::strtol(raw, &end, 10);

        if (end == raw || (end != nullptr && *end != '\0'))
        {
            PF_LOG_WARNING_NATIVE(
                pf_ErrorCategory::Configuration,
                pf_ErrorCodes::InvalidConfiguration,
                "variable=PF_HEARTBEAT_SECONDS; value=" << raw
                    << "; default_seconds=" << PF_HEARTBEAT_SECONDS_DEFAULT,
                "The heartbeat interval could not be parsed; the default is used instead.");
            return PF_HEARTBEAT_SECONDS_DEFAULT;
        }

        if (parsed < PF_HEARTBEAT_SECONDS_MIN || parsed > PF_HEARTBEAT_SECONDS_MAX)
        {
            const long clamped =
                (parsed < PF_HEARTBEAT_SECONDS_MIN)
                    ? PF_HEARTBEAT_SECONDS_MIN
                    : PF_HEARTBEAT_SECONDS_MAX;
            PF_LOG_WARNING_NATIVE(
                pf_ErrorCategory::Configuration,
                pf_ErrorCodes::InvalidConfiguration,
                "variable=PF_HEARTBEAT_SECONDS; requested_seconds=" << parsed
                    << "; clamped_seconds=" << clamped,
                "The heartbeat interval was outside the supported range and was clamped.");
            return clamped;
        }

        return parsed;
    }();
    // A registrant checks its period against the window
    // its own environment gives, once.
    static const bool windowChecked =
        (pfWarnHeartbeatWindowOnce(seconds, pfEnvironmentLivenessWindowSeconds()), true);
    (void)windowChecked;

    return seconds;
}

pf_Heartbeat::pf_Heartbeat()
{
}

pf_Heartbeat::~pf_Heartbeat()
{
    stop();
}

void pf_Heartbeat::start(
    pf_Commands_Writer* commandsWriter_ptr,
    unsigned long long registerServiceId,
    unsigned long long thisServiceId,
    const std::atomic<int>* stopFlag_ptr)
{
    if (m_Started)
    {
        return;
    }

    if (commandsWriter_ptr == nullptr)
    {
        PF_LOG_WARNING_NATIVE(
            pf_ErrorCategory::Transport,
            pf_ErrorCodes::TransportEntityCreationFailed,
            "service_id=" << thisServiceId,
            "No registration command writer is available, so this service will publish no "
            "heartbeats and will age out of freshness-filtered queries.");
        return;
    }

    m_CommandsWriter_ptr = commandsWriter_ptr;
    m_RegisterServiceId = registerServiceId;
    m_ThisServiceId = thisServiceId;
    m_StopFlag_ptr = stopFlag_ptr;
    m_Stop.store(false);
    m_Started = true;

    PF_LOG_INFO_NATIVE(
        pf_ErrorCategory::Configuration,
        pf_ErrorCodes::InvalidConfiguration,
        "service_id=" << thisServiceId
            << "; register_service_id=" << registerServiceId
            << "; interval_seconds=" << intervalSeconds(),
        "Heartbeat publication started.");

    // Before the thread starts, so run() never sees it change.
    openRequestReader();

    m_Thread = std::thread(&pf_Heartbeat::run, this);
}

void pf_Heartbeat::stop()
{
    if (!m_Started)
    {
        return;
    }

    m_Stop.store(true);
    if (m_Thread.joinable())
    {
        m_Thread.join();
    }
    closeRequestReader();
    m_Started = false;
}

void pf_Heartbeat::run()
{
    const long interval = intervalSeconds();

    while (true)
    {
        // Sliced so that a stop observed while idle returns promptly, rather
        // than after a whole heartbeat period.
        for (long elapsedMilliseconds = 0L;
             elapsedMilliseconds < interval * 1000L;
             elapsedMilliseconds += PF_HEARTBEAT_SLICE_MILLISECONDS)
        {
            if (stopping())
            {
                return;
            }
            // A restarted Register's request is answered within
            // one slice, not at the next heartbeat.
            answerReannounceRequests();
            std::this_thread::sleep_for(
                std::chrono::milliseconds(PF_HEARTBEAT_SLICE_MILLISECONDS));
        }

        if (stopping())
        {
            return;
        }

        // The "B" verb, exactly as pf_RegService_Commands_Listener parses it:
        // a cmd_REGISTER whose first option is letter "B", value = the decimal
        // service id. It is a NONE-state verb, so it comes first. The
        // announcement's fields follow it -- what the ADD
        // carries -- so a Register that lost this row recreates it from here.
        //
        // The pf_Command and pf_Commands are built fresh on this thread every
        // time. pf_Commands owns no writer state that the main thread shares --
        // only the DDS writer itself is shared, and DataWriter::write() is
        // thread-safe -- so this cannot race the main thread's own publishes.
        pf_Command heartbeatCommand;
        heartbeatCommand.setCmd(pfCmd_ns::cmd_REGISTER);
        heartbeatCommand.addCmdOption("B", std::to_string(m_ThisServiceId));
        const pf_Announcement announcement = currentAnnouncement();
        if (announcement.serviceId == m_ThisServiceId)
        {
            addAnnouncementOptions(heartbeatCommand, announcement);
        }

        pf_Commands heartbeatCommands;
        // clone(): pf_Commands takes ownership of what it is given, and
        // heartbeatCommand is an automatic object on this thread's stack.
        heartbeatCommands.addCommand(heartbeatCommand.clone());
        heartbeatCommands.setRecipient(m_RegisterServiceId);

        // THE PUBLISH IS BOUNDED BY THE DRAIN.
        // pf_Commands::publish() waits up to 60 s for a matched reader, in a
        // WaitSet no stop flag reaches, and stop() joins this thread; so the
        // match is waited for HERE first, in the stop slices, with both stop
        // flags read between them, and publish() is called only once a reader
        // is matched -- its own wait then returns at once. The same 60 s
        // bound, the same warning when it passes. (Measured: the
        // service's own filtered PF_COMMANDS reader matches this writer, so
        // the count is not 0 while the participant lives -- the bound is the
        // drain's rule, kept whatever matches.)
        const pf_StopWaitResult matched = pfPollUntilOrStop(
            [this]() { return matchedReaderCount() != 0; },
            [this]() { return stopping(); },
            std::chrono::seconds(PF_HEARTBEAT_MATCH_WAIT_SECONDS));
        if (matched == pf_StopWaitResult::Stopped)
        {
            return;
        }

        if (matched != pf_StopWaitResult::Opened
            || heartbeatCommands.publish(m_CommandsWriter_ptr->getWriter()) != 0)
        {
            // Reported and swallowed. A missed heartbeat is recoverable by the
            // next one, and a service that killed itself because the registry
            // is briefly unreachable would be a worse failure than the one it
            // is reporting.
            PF_LOG_WARNING_NATIVE(
                pf_ErrorCategory::Transport,
                pf_ErrorCodes::TransportWriteFailed,
                "service_id=" << m_ThisServiceId
                    << "; register_service_id=" << m_RegisterServiceId,
                "A heartbeat could not be published; liveness will be refreshed by the next one.");
        }
    }
}

bool pf_Heartbeat::stopping() const
{
    return m_Stop.load() || pfStopRequested(m_StopFlag_ptr);
}

long pf_Heartbeat::matchedReaderCount() const
{
    DDS::PublicationMatchedStatus status;
    pfMessenger::PF_COMMANDSDataWriter_var* const writer_ptr = m_CommandsWriter_ptr->getWriter();
    if (writer_ptr == nullptr || CORBA::is_nil(writer_ptr->in())
        || (*writer_ptr)->get_publication_matched_status(status) != DDS::RETCODE_OK)
    {
        return -1L;
    }
    return static_cast<long>(status.current_count);
}

void pf_Heartbeat::openRequestReader()
{
    pfMessenger::PF_COMMANDSDataWriter_var* const writer_ptr = m_CommandsWriter_ptr->getWriter();
    if (writer_ptr == nullptr || CORBA::is_nil(writer_ptr->in()))
    {
        return;
    }

    std::unique_ptr<RequestReader> request(new RequestReader);
    const std::string topicName = "pf_Heartbeat_Reannounce_" + std::to_string(m_ThisServiceId);
    try
    {
        DDS::Publisher_var publisher = (*writer_ptr)->get_publisher();
        request->participant = publisher->get_participant();
        DDS::Topic_var registrationTopic = (*writer_ptr)->get_topic();
        DDS::StringSeq noParameters;
        request->topic = request->participant->create_contentfilteredtopic(
            topicName.c_str(), registrationTopic.in(), "recipient=0", noParameters);
        request->subscriber = request->participant->create_subscriber(
            SUBSCRIBER_QOS_DEFAULT, 0, OpenDDS::DCPS::DEFAULT_STATUS_MASK);
        if (!CORBA::is_nil(request->topic.in()) && !CORBA::is_nil(request->subscriber.in()))
        {
            DDS::DataReaderQos qos;
            request->subscriber->get_default_datareader_qos(qos);
            qos.reliability.kind = DDS::RELIABLE_RELIABILITY_QOS;
            qos.durability.kind = DDS::TRANSIENT_LOCAL_DURABILITY_QOS;
            DDS::DataReader_var reader = request->subscriber->create_datareader(
                request->topic.in(), qos, 0, OpenDDS::DCPS::DEFAULT_STATUS_MASK);
            request->reader = pfMessenger::PF_COMMANDSDataReader::_narrow(reader.in());
        }
    }
    catch (const CORBA::Exception&)
    {
        request->reader = pfMessenger::PF_COMMANDSDataReader::_nil();
    }

    if (CORBA::is_nil(request->reader.in()))
    {
        // Reported and survived: the rows a restarted Register lost still come
        // back from this service's heartbeats, only not at once.
        PF_LOG_WARNING_NATIVE(
            pf_ErrorCategory::Transport,
            pf_ErrorCodes::TransportEntityCreationFailed,
            "service_id=" << m_ThisServiceId << "; topic=" << topicName,
            "The re-announcement request's reader could not be created; a restarted Register "
            "will recreate this service's row from its next heartbeat instead.");
    }
    m_Request = std::move(request);
    if (CORBA::is_nil(m_Request->reader.in()))
    {
        closeRequestReader();
    }
}

void pf_Heartbeat::answerReannounceRequests()
{
    if (!m_Request || CORBA::is_nil(m_Request->reader.in()))
    {
        return;
    }

    pfMessenger::PF_COMMANDSSeq samples;
    DDS::SampleInfoSeq infos;
    if (m_Request->reader->take(samples, infos, DDS::LENGTH_UNLIMITED, DDS::ANY_SAMPLE_STATE,
            DDS::ANY_VIEW_STATE, DDS::ANY_INSTANCE_STATE) != DDS::RETCODE_OK)
    {
        return;
    }

    const pf_Announcement announcement = currentAnnouncement();
    for (CORBA::ULong i = 0U; i < samples.length(); ++i)
    {
        if (!infos[i].valid_data)
        {
            continue;
        }
        for (CORBA::ULong c = 0U; c < samples[i].pf_Command_seq.length(); ++c)
        {
            const pfMessenger::pf_Command& command = samples[i].pf_Command_seq[c];
            if (command.command != pfCmd_ns::cmd_REGISTER
                || command.options.commandOption_seq.length() == 0U
                || std::string(command.options.commandOption_seq[0].option.in()) != "W")
            {
                continue;
            }
            const std::string requestedBy = command.options.commandOption_seq[0].value.in();

            // Not this service's Register: nothing to say.
            if (requestedBy != std::to_string(m_RegisterServiceId)
                || announcement.serviceId != m_ThisServiceId)
            {
                continue;
            }

            // Answered by the DDS publication that sent
            // it, never by comparing the Register's clock with this host's.
            // The first publication heard is the Register this service's own
            // ADD went to (the DataReader opens after the ADD; the writer is
            // durable), and is not answered; a restarted Register is a new
            // writer, answered once (pf_ReannounceGate.h, its known limit).
            if (!m_Request->gate.shouldAnswer(static_cast<long long>(infos[i].publication_handle)))
            {
                continue;
            }

            pf_Commands answer;
            answer.addCommand(registrationCommand());
            answer.setRecipient(m_RegisterServiceId);
            const int returnCode = answer.publish(m_CommandsWriter_ptr->getWriter());
            PF_LOG_INFO_NATIVE(
                pf_ErrorCategory::State,
                pf_ErrorCodes::RegistryReannounced,
                "service_id=" << m_ThisServiceId << "; register_service_id=" << m_RegisterServiceId
                    << "; return_code=" << returnCode,
                "This service answered its Register's re-announcement request with its ADD.");
        }
    }
    m_Request->reader->return_loan(samples, infos);
}

void pf_Heartbeat::closeRequestReader()
{
    if (!m_Request)
    {
        return;
    }
    if (!CORBA::is_nil(m_Request->subscriber.in()))
    {
        if (!CORBA::is_nil(m_Request->reader.in()))
        {
            m_Request->subscriber->delete_datareader(m_Request->reader.in());
        }
        if (!CORBA::is_nil(m_Request->participant.in()))
        {
            m_Request->participant->delete_subscriber(m_Request->subscriber.in());
        }
    }
    if (!CORBA::is_nil(m_Request->participant.in()) && !CORBA::is_nil(m_Request->topic.in()))
    {
        m_Request->participant->delete_contentfilteredtopic(m_Request->topic.in());
    }
    m_Request.reset();
}
