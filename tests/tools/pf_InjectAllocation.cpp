//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

// pf_InjectAllocation -- fault-injection publisher for the RESOURCE path.
//
// Publishes RESOURCE_ALLOCATION samples on ONE routing key -- the four ids
// given on the command line, the key a resource leaf's watermark is kept by --
// with the iteration counts given, in order, and exits. Its purpose is to
// drive pf_ResourceAllocation_Listener's stale-drop watermark with the IDL's
// mandated wraparound (Messenger.idl: iterCount increments to its maximum and
// is then reset to 1): 0xffffffff then 1 by default, the wrap itself.
// Each sample carries a VALID allocation payload
// (pf.allocation.v1) built from --value NAME=NUMBER, so the leaf that accepts
// it solves it and answers as it answers a master's -- the watermark decides
// before anything else reads the sample, and nothing here forges a cut.
//
// pf_InjectStaleCosts is its model and its sibling: deliberately NOT a
// service -- no register, no subscribe, no main loop. The DDS bootstrap is the
// master's participant/topic/publisher/writer prefix (App_Rmp_Service.cpp)
// with everything else removed, and the writer QoS is the master's allocation
// writer's, so the samples reach the leaf's content-filtered reader on the
// same terms a genuine allocation does.
//
// Built only with -DPF_BUILD_TEST_TOOLS=ON. Not part of any service binary.
//
// Usage (run from a staged service directory, so pf_Domain_Id.ini resolves):
//
//   pf_InjectAllocation --rmp-id N --rmp-service-id N --subprob-id N
//       --subprob-service-id N [--iter-counts N,N,...] [--value NAME=NUMBER]...
//       [--gap-ms N] [-DCPSInfoRepo host:port]
//
//   --iter-counts   defaults to 4294967295,1 (the wrap)
//   --value         repeatable; every sample carries the same values
//   --gap-ms        the pause between two samples (default 300), so the
//                   leaf's records of the two keep their order
//
// Unrecognised arguments are left in argv for the OpenDDS participant factory,
// which is how -DCPSInfoRepo reaches it. PF_INJECT_MATCH_TIMEOUT_MS bounds the
// match wait as it does for pf_InjectStaleCosts (default 30000).
//
// Exit 0 when every sample is written, 1 otherwise, 2 on a usage error.

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

#include "pf_Config.h"
#include "pf_ResourceAllocation_Writer.h"
#include "pf_ResourceEnvelope_Types.h"
#include "pf_Domain.h"
#include "pf_Error.h"
#include "pf_Globals.h"
#include "pf_Participant.h"
#include "pf_Publisher.h"
#include "pf_ServiceId_Manager.h"
#include "pf_Topic.h"

#include "pf_BuildStamp.h"

namespace
{
    struct pf_AllocationInjectorOptions
    {
        unsigned long long rmpId = 0;
        unsigned long long rmpServiceId = 0;
        unsigned long long subprobId = 0;
        unsigned long long subprobServiceId = 0;
        std::vector<unsigned long> iterCounts;
        pf_AllocationPayload payload;
        long gapMs = 300;
        bool complete = false;
    };

    void printUsage()
    {
        std::cerr
            << "usage: pf_InjectAllocation --rmp-id N --rmp-service-id N"
            << " --subprob-id N --subprob-service-id N [--iter-counts N,N,...]"
            << " [--value NAME=NUMBER]... [--gap-ms N] [-DCPSInfoRepo host:port]\n";
    }

    bool parseUnsigned(const std::string& text, unsigned long long& out)
    {
        char* end = nullptr;
        errno = 0;
        const unsigned long long parsed = std::strtoull(text.c_str(), &end, 10);
        if (errno != 0 || end == text.c_str() || *end != '\0') return false;
        out = parsed;
        return true;
    }

    // Consumes the injector's own options out of argv and leaves everything
    // else in place for TheParticipantFactoryWithArgs.
    pf_AllocationInjectorOptions parseOptions(int& argc, ACE_TCHAR** argv)
    {
        pf_AllocationInjectorOptions options;
        int seen = 0;
        int writeIdx = 1;
        bool failed = false;

        for (int readIdx = 1; readIdx < argc; readIdx++)
        {
            const std::string flag(ACE_TEXT_ALWAYS_CHAR(argv[readIdx]));
            const bool own = (flag == "--rmp-id" || flag == "--rmp-service-id" || flag == "--subprob-id"
                || flag == "--subprob-service-id" || flag == "--iter-counts" || flag == "--value"
                || flag == "--gap-ms");
            if (!own)
            {
                argv[writeIdx++] = argv[readIdx];
                continue;
            }
            if (readIdx + 1 >= argc)
            {
                std::cerr << "pf_InjectAllocation: " << flag << " requires a value\n";
                failed = true;
                break;
            }
            const std::string rawValue(ACE_TEXT_ALWAYS_CHAR(argv[++readIdx]));

            if (flag == "--iter-counts")
            {
                options.iterCounts.clear();
                std::string::size_type at = 0;
                while (at <= rawValue.size())
                {
                    const std::string::size_type comma = rawValue.find(',', at);
                    const std::string field = (comma == std::string::npos)
                        ? rawValue.substr(at) : rawValue.substr(at, comma - at);
                    at = (comma == std::string::npos) ? rawValue.size() + 1 : comma + 1;
                    unsigned long long count = 0;
                    if (field.empty() || !parseUnsigned(field, count) || count > 0xffffffffULL)
                    {
                        std::cerr << "pf_InjectAllocation: --iter-counts wants 32-bit unsigned counts, got '"
                                  << rawValue << "'\n";
                        failed = true;
                        break;
                    }
                    options.iterCounts.push_back(static_cast<unsigned long>(count));
                }
                if (failed) break;
                continue;
            }
            if (flag == "--value")
            {
                const std::string::size_type eq = rawValue.find('=');
                char* end = nullptr;
                errno = 0;
                const double number = (eq == std::string::npos) ? 0.0 : std::strtod(rawValue.c_str() + eq + 1, &end);
                if (eq == std::string::npos || eq == 0 || errno != 0 || end == rawValue.c_str() + eq + 1 || *end != '\0')
                {
                    std::cerr << "pf_InjectAllocation: --value wants NAME=NUMBER, got '" << rawValue << "'\n";
                    failed = true;
                    break;
                }
                pf_AllocationValue entry;
                entry.name = rawValue.substr(0, eq);
                entry.value = number;
                options.payload.values.push_back(entry);
                continue;
            }
            if (flag == "--gap-ms")
            {
                unsigned long long gap = 0;
                if (!parseUnsigned(rawValue, gap) || gap > 60000ULL)
                {
                    std::cerr << "pf_InjectAllocation: --gap-ms wants a whole number of milliseconds up to 60000, got '"
                              << rawValue << "'\n";
                    failed = true;
                    break;
                }
                options.gapMs = static_cast<long>(gap);
                continue;
            }

            unsigned long long parsed = 0;
            if (!parseUnsigned(rawValue, parsed))
            {
                std::cerr << "pf_InjectAllocation: " << flag << " needs a whole number, got '" << rawValue << "'\n";
                failed = true;
                break;
            }
            if (flag == "--rmp-id") options.rmpId = parsed;
            else if (flag == "--rmp-service-id") options.rmpServiceId = parsed;
            else if (flag == "--subprob-id") options.subprobId = parsed;
            else options.subprobServiceId = parsed;
            seen++;
        }

        argc = writeIdx;
        argv[argc] = nullptr;
        if (options.iterCounts.empty())
        {
            options.iterCounts.push_back(0xffffffffUL);
            options.iterCounts.push_back(1UL);
        }
        options.complete = !failed && (seen == 4);
        return options;
    }
}

int ACE_TMAIN(int argc, ACE_TCHAR* argv[])
{
    // `pf_InjectAllocation --version` prints `pf_InjectAllocation <commit>` and
    // exits 0 before anything else is read (pf_BuildStamp.h), as every binary does.
    if (argc > 1 && std::strcmp(argv[1], "--version") == 0)
    {
        std::cout << "pf_InjectAllocation " << PF_BUILD_STAMP << "\n";
        return 0;
    }

    const pf_AllocationInjectorOptions options = parseOptions(argc, argv);
    if (!options.complete)
    {
        printUsage();
        return 2;
    }

    try
    {
        // The domain comes from the staged directory exactly as it does for a
        // real service, so the injector always lands on the run's own domain.
        pf_ServiceId_Manager serviceIdManager;
        unsigned long long domain_id = 0;
        if (!serviceIdManager.readServiceId("pf_Domain_Id.ini", domain_id))
        {
            PF_LOG_ERROR_NATIVE(
                pf_ErrorCategory::Configuration,
                pf_ErrorCodes::InvalidConfiguration,
                "path=pf_Domain_Id.ini",
                "The allocation injector could not read the DDS domain ID.");
            return 1;
        }

        pf_Domain* domain_ptr = new (pf_Domain);
        domain_ptr->setDomain(domain_id);

        pf_Participant* participant_ptr = new (pf_Participant);
        if (participant_ptr->setParticipant(domain_ptr, argc, argv) != 0)
        {
            return 1;
        }

        pf_Topic* topic_ResourceAllocation_ptr = new (pf_Topic);
        topic_ResourceAllocation_ptr->setTopic(participant_ptr, pf_Topic::pfTopicType::RESOURCE_ALLOCATION);

        pf_Publisher* publisher_ptr = new (pf_Publisher);
        publisher_ptr->setPublisher(participant_ptr);

        // The master's allocation writer QoS, byte for byte (App_Rmp_Service.cpp,
        // dw_qos_priority: TRANSIENT_LOCAL, priority 63, KEEP_LAST 16, 64 samples
        // per instance, AUTOMATIC liveliness 5 s -- the lease the leaf's reader
        // requests three times).
        DDS::DataWriterQos dw_qos_priority;
        publisher_ptr->getPublisher()->get_default_datawriter_qos(dw_qos_priority);
        dw_qos_priority.durability.kind = DDS::TRANSIENT_LOCAL_DURABILITY_QOS;
        DDS::TransportPriorityQosPolicy transportHighPriority;
        transportHighPriority.value = pf_TransportPriority();   // the product's: 0 (pf_Config.h)
        dw_qos_priority.transport_priority = transportHighPriority;
        dw_qos_priority.history.kind = DDS::KEEP_LAST_HISTORY_QOS;
        dw_qos_priority.history.depth = 16;
        dw_qos_priority.resource_limits.max_samples_per_instance = 64;
        dw_qos_priority.liveliness.kind = DDS::AUTOMATIC_LIVELINESS_QOS;
        dw_qos_priority.liveliness.lease_duration.sec = 5;
        dw_qos_priority.liveliness.lease_duration.nanosec = 0;

        pf_ResourceAllocation_Writer* allocationWriter_ptr = new (pf_ResourceAllocation_Writer);
        if (allocationWriter_ptr->setWriter(
                participant_ptr, topic_ResourceAllocation_ptr, publisher_ptr, dw_qos_priority) != 0)
        {
            return 1;
        }

        // Discovery: the leaf's reader is content-filtered on its own
        // subprobServiceId; a write before the match goes nowhere and would
        // look like a passing injection that proved nothing.
        long matchBudgetMs = 30000;
        const char* const rawBudget = std::getenv("PF_INJECT_MATCH_TIMEOUT_MS");
        if (rawBudget != nullptr && rawBudget[0] != '\0')
        {
            char* budgetEnd = nullptr;
            errno = 0;
            const unsigned long parsedBudget = std::strtoul(rawBudget, &budgetEnd, 10);
            if (errno == 0 && budgetEnd != rawBudget && *budgetEnd == '\0' && parsedBudget > 0)
            {
                matchBudgetMs = static_cast<long>(parsedBudget);
            }
        }

        pfMessenger::RESOURCE_ALLOCATIONDataWriter_var writerVar = allocationWriter_ptr->getWriter();
        if (CORBA::is_nil(writerVar.in()))
        {
            PF_LOG_ERROR_NATIVE(
                pf_ErrorCategory::Transport,
                pf_ErrorCodes::TransportWriteFailed,
                "topic=RESOURCE_ALLOCATION",
                "The allocation injector's writer is nil.");
            return 1;
        }

        DDS::PublicationMatchedStatus matched;
        int matchWaitMs = 0;
        while (matchWaitMs < matchBudgetMs)
        {
            if (writerVar->get_publication_matched_status(matched) == DDS::RETCODE_OK
                && matched.current_count > 0)
            {
                break;
            }
            ACE_OS::sleep(ACE_Time_Value(0, 50 * 1000));
            matchWaitMs += 50;
        }

        if (matched.current_count <= 0)
        {
            DDS::OfferedIncompatibleQosStatus incompatible;
            if (writerVar->get_offered_incompatible_qos_status(incompatible) == DDS::RETCODE_OK
                && incompatible.total_count != 0)
            {
                std::cerr << "pf_InjectAllocation: transport.incompatible_qos last_policy_id="
                          << incompatible.last_policy_id
                          << " total_count=" << incompatible.total_count << "\n";
            }
            PF_LOG_ERROR_NATIVE(
                pf_ErrorCategory::Transport,
                pf_ErrorCodes::TransportDiscoveryFailed,
                "topic=RESOURCE_ALLOCATION; waited_ms=" << matchWaitMs,
                "The allocation injector never matched a RESOURCE_ALLOCATION reader; nothing was injected.");
            return 1;
        }

        std::cerr << "pf_InjectAllocation: matched a RESOURCE_ALLOCATION reader after "
                  << matchWaitMs << " ms\n";

        const std::string payloadJson = options.payload.serialize();

        for (std::size_t index = 0; index < options.iterCounts.size(); ++index)
        {
            if (index > 0 && options.gapMs > 0)
            {
                ACE_OS::sleep(ACE_Time_Value(options.gapMs / 1000, (options.gapMs % 1000) * 1000));
            }

            pfMessenger::RESOURCE_ALLOCATION sample;
            sample.rmpId            = options.rmpId;
            sample.rmpServiceId     = options.rmpServiceId;
            sample.subprobId        = options.subprobId;
            sample.subprobServiceId = options.subprobServiceId;
            sample.iterCount        = static_cast<CORBA::ULong>(options.iterCounts[index]);
            sample.searchNodeId     = 0ULL;
            sample.payloadKind      = PF_PAYLOAD_KIND_ALLOCATION;
            sample.payloadJson      = payloadJson.c_str();

            const DDS::ReturnCode_t written = writerVar->write(sample, DDS::HANDLE_NIL);
            if (written != DDS::RETCODE_OK)
            {
                PF_LOG_ERROR_NATIVE(
                    pf_ErrorCategory::Transport,
                    pf_ErrorCodes::TransportWriteFailed,
                    "return_code=" << written << "; iterCount=" << options.iterCounts[index],
                    "The allocation injector could not publish a sample.");
                return 1;
            }
            std::cerr << "pf_InjectAllocation: published rmpId=" << options.rmpId
                      << " rmpServiceId=" << options.rmpServiceId
                      << " subprobId=" << options.subprobId
                      << " subprobServiceId=" << options.subprobServiceId
                      << " iterCount=" << options.iterCounts[index]
                      << " payloadKind=" << PF_PAYLOAD_KIND_ALLOCATION
                      << " values=" << options.payload.values.size() << "\n";
        }

        // Let the samples leave before the participant is torn down.
        const DDS::Duration_t ackTimeout = { 10, 0 };
        writerVar->wait_for_acknowledgments(ackTimeout);

        participant_ptr->deleteParticipant();
        TheServiceParticipant->shutdown();
        return 0;
    }
    catch (const CORBA::Exception& e)
    {
        e._tao_print_exception("Exception caught in pf_InjectAllocation:");
        return 1;
    }
}
