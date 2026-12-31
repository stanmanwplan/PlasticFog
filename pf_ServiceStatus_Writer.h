//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include "pf_Error.h"
#include "pf_Participant.h"
#include "pf_Publisher.h"

#include "MessengerTypeSupportImpl.h"

#include <cstdint>
#include <string>

/** The PF_SERVICE_STATUS topic name, spelled once so no endpoint can drift. */
extern const char* const PF_SERVICE_STATUS_TOPIC_NAME;

/**
 * Registers the PF_SERVICE_STATUS type and creates its topic on
 * \p participant_ptr. Shared by the writer and the DataReader so that both sides
 * agree by construction rather than by two copies of the same string. Returns
 * false after reporting through the structured error macros.
 */
bool pf_ServiceStatus_CreateTopic(
    pf_Participant* participant_ptr,
    pfMessenger::PF_SERVICE_STATUSTypeSupport_var& typeSupport,
    DDS::Topic_var& topic);

/**
 * THE HISTORY EVERY END OF THE CHANNEL KEEPS. The topic's key is the
 * recipient, so the statuses of every origin to one recipient share one
 * instance; under the default history (KEEP_LAST, depth 1) one origin's status
 * could replace another's before a reader took it. Every writer and reader
 * of the channel keeps the last pf_ServiceStatusHistoryDepth samples of an
 * instance: 512, three statuses from each of the 161 services of the largest
 * tree measured (an 8,192-device tree, docs/configuration/transport_and_hosting.md)
 * before a reader takes them, with room to spare. KEEP_LAST never blocks a
 * writer. A sample a reader's history replaces before it is read is lost:
 * each reader's listener counts it and records it (on_sample_lost). The key
 * stays the recipient: an instance per origin would change the wire type.
 */
inline constexpr long pf_ServiceStatusHistoryDepth = 512;

template <class EndpointQos>
void pf_ServiceStatus_KeepHistory(EndpointQos& qos)
{
    qos.history.kind = DDS::KEEP_LAST_HISTORY_QOS;
    qos.history.depth = pf_ServiceStatusHistoryDepth;
}

/** Records statuses a reader's history replaced before they were read (\p reader names which). */
void pf_ServiceStatus_RecordLost(const char* reader, const DDS::SampleLostStatus& status);

/**
 * Writes PF_SERVICE_STATUS samples, so that a failure or a degradation reaches
 * its coordinator and the submitting application AS DATA rather than as silence
 * (docs/design/DESIGN_FAILURE_POLICY.md, ruling P4).
 *
 * Unlike pf_Results_Writer this class creates its own type registration, topic
 * and writer, so a service main adds a status channel in one call and no
 * existing topic plumbing has to change.
 *
 * It deliberately does NOT block waiting for a matched subscriber, which is
 * what pf_Commands::publish() does. A status record is emitted on failure
 * paths, often while a solve is unwinding, and blocking there for the
 * publication-matched timeout would turn "nobody is listening" into "the
 * service hangs while reporting that it failed". With RELIABLE + VOLATILE and
 * no matched reader the sample is simply dropped, which is the correct
 * behaviour for a channel whose whole purpose is to inform a live waiter.
 */
class pf_ServiceStatus_Writer
{
public:

    pf_ServiceStatus_Writer();
    ~pf_ServiceStatus_Writer();

    /**
     * Registers the type, creates the PF_SERVICE_STATUS topic and creates the
     * writer. Returns 0 on success; every failure is reported through the
     * structured error macros first.
     */
    int setWriter(pf_Participant* participant_ptr, pf_Publisher* publisher_ptr);

    /** True once setWriter() has succeeded. */
    bool ready() const;

    /**
     * The writer's DDS instance handle, or HANDLE_NIL before
     * setWriter() has succeeded. A reader in the same participant sees exactly
     * this value as SampleInfo::publication_handle on every sample this writer
     * publishes; the child-status listener logs the two side by side once, as
     * the proof that its own-record filter keys on the right writer.
     */
    DDS::InstanceHandle_t instanceHandle() const;

    /** The DDS writer (the update answer walks its matched subscriptions), nil before setWriter(). */
    DDS::DataWriter_ptr dataWriter() const { return m_DataWriter.in(); }

    /**
     * Publishes one status record.
     *
     * \p recipient is the return-to service ID when one is known; 0 broadcasts
     * to any subscribed collector, which is the correct value on paths where
     * the RT option is never supplied (the legacy demo submission).
     *
     * Returns 0 on success. A failure is reported and returned but never
     * throws: this is the channel that reports failures, so it must not become
     * a second failure of its own.
     */
    int publish(
        std::uint64_t recipient,
        std::uint64_t originServiceId,
        const std::string& correlationId,
        const std::string& category,
        const std::string& code,
        const std::string& scope,
        std::uint32_t iterCount,
        const std::string& detail);

    /** The pf_Error category spelling used in the wire record. */
    static const char* categoryToString(pf_ErrorCategory category) noexcept;

private:

    pf_Participant* m_Participant_ptr = nullptr;
    pf_Publisher* m_Publisher_ptr = nullptr;
    pfMessenger::PF_SERVICE_STATUSTypeSupport_var m_Ts;
    DDS::Topic_var m_Topic;
    DDS::DataWriter_var m_DataWriter;
    pfMessenger::PF_SERVICE_STATUSDataWriter_var m_DataWriter_Status;
};

