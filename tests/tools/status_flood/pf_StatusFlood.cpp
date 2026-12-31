//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

// pf_StatusFlood -- a PF_SERVICE_STATUS publisher for the idle-master bound.
//
// Publishes --count records on PF_SERVICE_STATUS, every one from --origin (a
// service id that is nobody's child) with recipient 0 -- a broadcast, which is
// what every master's child-status reader takes, because that reader is not
// content-filtered (pf_Child_Status_Listener.h). By default each record is a
// `state.module_adopted` readiness record whose detail carries a DISTINCT
// submission token (`submission=flood-<i>`), in the grammar the readiness
// table parses (pf_ReadinessTable::formatDetail), so a master that queues or
// notes foreign records grows by one entry per record.
//
// It is deliberately NOT a service: no register, no subscribe, no main loop.
// The DDS bootstrap is pf_InjectStaleCosts's, the topic is created through the
// shared pf_ServiceStatus_CreateTopic() so it matches every reader by
// construction, and the writer is RELIABLE, VOLATILE (the channel's QoS,
// pf_ServiceStatus_Writer.cpp) and KEEP_ALL, so no record is replaced in the
// writer's history before it is sent; the writer waits for acknowledgements
// every --ack-every records so the flood is paced by its readers, not lost.
//
// Built only with -DPF_BUILD_TEST_TOOLS=ON. It is not part of any service
// binary and must never be shipped inside one.
//
// Usage (run from a staged service directory, so pf_Domain_Id.ini resolves to
// the constellation's own domain):
//
//   pf_StatusFlood [--count N] [--origin ID] [--code CODE] [--min-readers N]
//       [--ack-every N] [-DCPSInfoRepo host:port]
//
// One line on stdout at the end:
//   PF_STATUS_FLOOD sent=<n> failed=<n> origin=<id> code=<code>
//       matched_readers=<n> match_ms=<n> elapsed_ms=<n>
// Exit 0 when every record is written, 1 otherwise, 2 on a usage error.

#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <sstream>
#include <string>

#include "pf_Domain.h"
#include "pf_Error.h"
#include "pf_Globals.h"
#include "pf_Participant.h"
#include "pf_Publisher.h"
#include "pf_ReadinessTable.h"
#include "pf_ServiceId_Manager.h"
#include "pf_ServiceStatus_Writer.h"

namespace
{
    struct pf_FloodOptions
    {
        unsigned long long count = 10000ULL;
        unsigned long long origin = 999ULL;
        std::string code = "state.module_adopted";
        unsigned long long minReaders = 1ULL;
        unsigned long long ackEvery = 100ULL;
        bool valid = true;
    };

    void printUsage()
    {
        std::cerr
            << "usage: pf_StatusFlood [--count N] [--origin ID] [--code CODE]"
            << " [--min-readers N] [--ack-every N] [-DCPSInfoRepo host:port]\n";
    }

    // Consumes the tool's own options out of argv and leaves everything else
    // in place for the participant factory, which is how -DCPSInfoRepo
    // reaches it.
    pf_FloodOptions parseOptions(int& argc, ACE_TCHAR** argv)
    {
        pf_FloodOptions options;
        int writeIdx = 1;

        for (int readIdx = 1; readIdx < argc; readIdx++)
        {
            const std::string flag(ACE_TEXT_ALWAYS_CHAR(argv[readIdx]));
            unsigned long long* target = nullptr;
            bool isCode = false;

            if (flag == "--count")            { target = &options.count; }
            else if (flag == "--origin")      { target = &options.origin; }
            else if (flag == "--min-readers") { target = &options.minReaders; }
            else if (flag == "--ack-every")   { target = &options.ackEvery; }
            else if (flag == "--code")        { isCode = true; }

            if (target == nullptr && !isCode)
            {
                argv[writeIdx++] = argv[readIdx];
                continue;
            }

            if (readIdx + 1 >= argc)
            {
                std::cerr << "pf_StatusFlood: " << flag << " requires a value\n";
                options.valid = false;
                return options;
            }

            const std::string rawValue(ACE_TEXT_ALWAYS_CHAR(argv[++readIdx]));
            if (isCode)
            {
                options.code = rawValue;
                continue;
            }

            char* parseEnd = nullptr;
            errno = 0;
            const unsigned long long parsed = std::strtoull(rawValue.c_str(), &parseEnd, 10);
            if (errno != 0 || parseEnd == rawValue.c_str() || *parseEnd != '\0')
            {
                std::cerr << "pf_StatusFlood: " << flag
                          << " needs a whole number, got '" << rawValue << "'\n";
                options.valid = false;
                return options;
            }
            *target = parsed;
        }

        argc = writeIdx;
        argv[argc] = nullptr;
        if (options.ackEvery == 0ULL) options.ackEvery = 1ULL;
        return options;
    }
}

int ACE_TMAIN(int argc, ACE_TCHAR* argv[])
{
    const pf_FloodOptions options = parseOptions(argc, argv);
    if (!options.valid)
    {
        printUsage();
        return 2;
    }

    try
    {
        // The domain comes from the staged directory exactly as it does for a
        // real service, so the flood lands on the run's own domain and can
        // never reach a sibling constellation.
        pf_ServiceId_Manager serviceIdManager;
        unsigned long long domain_id = 0;
        if (!serviceIdManager.readServiceId("pf_Domain_Id.ini", domain_id))
        {
            PF_LOG_ERROR_NATIVE(
                pf_ErrorCategory::Configuration,
                pf_ErrorCodes::InvalidConfiguration,
                "path=pf_Domain_Id.ini",
                "The status flood could not read the DDS domain ID.");
            return 1;
        }

        pf_Domain* domain_ptr = new (pf_Domain);
        domain_ptr->setDomain(domain_id);

        pf_Participant* participant_ptr = new (pf_Participant);
        if (participant_ptr->setParticipant(domain_ptr, argc, argv) != 0)
        {
            return 1;
        }

        pf_Publisher* publisher_ptr = new (pf_Publisher);
        publisher_ptr->setPublisher(participant_ptr);

        pfMessenger::PF_SERVICE_STATUSTypeSupport_var typeSupport;
        DDS::Topic_var topic;
        if (!pf_ServiceStatus_CreateTopic(participant_ptr, typeSupport, topic))
        {
            return 1;
        }

        DDS::DataWriterQos dwQos;
        publisher_ptr->getPublisher()->get_default_datawriter_qos(dwQos);
        dwQos.reliability.kind = DDS::RELIABLE_RELIABILITY_QOS;
        dwQos.durability.kind = DDS::VOLATILE_DURABILITY_QOS;
        dwQos.history.kind = DDS::KEEP_ALL_HISTORY_QOS;
        // The OFFERED half of the liveliness
        // contract on this channel -- AUTOMATIC 5 s, the lease every child's
        // status writer offers (pf_ServiceStatus_Writer.cpp) and the
        // stale-costs injector offers. A master's child-status reader REQUESTS
        // 15 s, and DDS matches a writer only when its offered lease is
        // no longer than the requested one: the default lease is infinite, so
        // without this the tool never matches that reader. OFFERED <= REQUESTED
        // keeps every reader compatible, the application's default-lease
        // reader included.
        dwQos.liveliness.kind = DDS::AUTOMATIC_LIVELINESS_QOS;
        dwQos.liveliness.lease_duration.sec = 5;
        dwQos.liveliness.lease_duration.nanosec = 0;

        DDS::DataWriter_var dataWriter = publisher_ptr->getPublisher()->create_datawriter(
            topic.in(), dwQos, 0, OpenDDS::DCPS::DEFAULT_STATUS_MASK);
        pfMessenger::PF_SERVICE_STATUSDataWriter_var statusWriter =
            pfMessenger::PF_SERVICE_STATUSDataWriter::_narrow(dataWriter.in());
        if (!statusWriter)
        {
            PF_LOG_ERROR(
                pf_ErrorCategory::Transport,
                pf_ErrorCodes::TransportEntityCreationFailed,
                "The status flood could not create its PF_SERVICE_STATUS writer.");
            return 1;
        }

        // Wait for the DataReaders the caller names: every master's child-status
        // reader and every application's status reader on the domain match
        // this writer. Without them the writes succeed locally and reach
        // nobody, which would look like a flood that measured nothing.
        const auto matchStart = std::chrono::steady_clock::now();
        DDS::PublicationMatchedStatus matched;
        matched.current_count = 0;
        for (int waitedMs = 0; waitedMs < 30000; waitedMs += 50)
        {
            if (statusWriter->get_publication_matched_status(matched) == DDS::RETCODE_OK
                && static_cast<unsigned long long>(matched.current_count) >= options.minReaders)
            {
                break;
            }
            ACE_OS::sleep(ACE_Time_Value(0, 50 * 1000));
        }
        const long long matchMs = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - matchStart).count();
        if (static_cast<unsigned long long>(matched.current_count) < options.minReaders)
        {
            // As the stale-costs injector does: say WHY nothing matched
            // when the writer's own QoS is the reason -- the status DDS keeps for
            // an offered policy a reader refused, read once after the wait,
            // before the record the tool prints.
            DDS::OfferedIncompatibleQosStatus incompatible;
            if (statusWriter->get_offered_incompatible_qos_status(incompatible) == DDS::RETCODE_OK
                && incompatible.total_count != 0)
            {
                std::cerr << "pf_StatusFlood: transport.incompatible_qos last_policy_id="
                          << incompatible.last_policy_id
                          << " total_count=" << incompatible.total_count << "\n";
            }
            PF_LOG_ERROR_NATIVE(
                pf_ErrorCategory::Transport,
                pf_ErrorCodes::TransportDiscoveryFailed,
                "topic=" << PF_SERVICE_STATUS_TOPIC_NAME << "; matched=" << matched.current_count
                    << "; wanted=" << options.minReaders << "; waited_ms=" << matchMs,
                "The status flood never matched the readers it was asked to wait for; nothing was sent.");
            return 1;
        }

        std::ostringstream scope;
        scope << "subproblem:" << options.origin;
        const DDS::Duration_t ackTimeout = { 10, 0 };
        const auto floodStart = std::chrono::steady_clock::now();
        unsigned long long sent = 0ULL;
        unsigned long long failed = 0ULL;
        for (unsigned long long i = 0ULL; i < options.count; i++)
        {
            pfMessenger::PF_SERVICE_STATUS message;
            message.recipient = 0ULL;
            message.originServiceId = options.origin;
            message.correlationId = "flood-cid";
            message.category = "state";
            message.code = options.code.c_str();
            message.scope = scope.str().c_str();
            message.iterCount = 0U;
            message.detail = pf_ReadinessTable::formatDetail(
                i + 1ULL, 1U, "flood-cid", "flood-" + std::to_string(i)).c_str();

            if (statusWriter->write(message, DDS::HANDLE_NIL) == DDS::RETCODE_OK)
            {
                sent++;
            }
            else
            {
                failed++;
            }
            if ((i + 1ULL) % options.ackEvery == 0ULL)
            {
                statusWriter->wait_for_acknowledgments(ackTimeout);
            }
        }
        statusWriter->wait_for_acknowledgments(ackTimeout);
        const long long elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - floodStart).count();

        std::cout << "PF_STATUS_FLOOD sent=" << sent << " failed=" << failed
                  << " origin=" << options.origin << " code=" << options.code
                  << " matched_readers=" << matched.current_count
                  << " match_ms=" << matchMs << " elapsed_ms=" << elapsedMs << "\n";

        participant_ptr->deleteParticipant();
        TheServiceParticipant->shutdown();
        return failed == 0ULL ? 0 : 1;
    }
    catch (const CORBA::Exception& e)
    {
        e._tao_print_exception("Exception caught in pf_StatusFlood:");
        return 1;
    }
}
