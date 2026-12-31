//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

// pf_InjectStaleCosts -- fault-injection publisher for the RMP reply path.
//
// Publishes exactly ONE SUBPROB_SOLUTION sample carrying cmd_UTILIZE and the
// correlation ids given on the command line, then exits. Its purpose is to
// impersonate a subproblem service replying with the wrong iterCount, so that
// pf_SubprobSolution_Listener's expected-reply validation can be exercised against a live
// RMP instead of only in review.
//
// It is deliberately NOT a service: no register, no subscribe, no main loop.
// The DDS bootstrap below is the participant/topic/publisher/writer prefix of
// App_Subprob_Service.cpp with everything else removed, and the writer QoS is
// copied from that file so the sample reaches the same reader on the same terms
// a genuine reply would.
//
// Built only with -DPF_BUILD_TEST_TOOLS=ON. It is not part of any service
// binary and must never be shipped inside one.
//
// Usage (run from the staged subproblem directory, so pf_Domain_Id.ini resolves):
//
//   pf_InjectStaleCosts --rmp-id N --rmp-service-id N --subprob-id N
//       --subprob-service-id N --iter-count N [-DCPSInfoRepo host:port]
//
// Unrecognised arguments are left in argv for the OpenDDS participant factory,
// which is how -DCPSInfoRepo reaches it.

#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>

#include "pf_Config.h"
#include "pf_Command.h"
#include "pf_Commands.h"
#include "pf_SubprobSolution.h"
#include "pf_SubprobSolution_Writer.h"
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
    struct pf_InjectorOptions
    {
        unsigned long long rmpId = 0;
        unsigned long long rmpServiceId = 0;
        unsigned long long subprobId = 0;
        unsigned long long subprobServiceId = 0;
        unsigned long iterCount = 0;
        bool complete = false;
    };

    void printUsage()
    {
        std::cerr
            << "usage: pf_InjectStaleCosts --rmp-id N --rmp-service-id N"
            << " --subprob-id N --subprob-service-id N --iter-count N"
            << " [-DCPSInfoRepo host:port]\n";
    }

    // Consumes the injector's own options out of argv and leaves everything
    // else in place for TheParticipantFactoryWithArgs.
    pf_InjectorOptions parseOptions(int& argc, ACE_TCHAR** argv)
    {
        pf_InjectorOptions options;
        int seen = 0;
        int writeIdx = 1;

        for (int readIdx = 1; readIdx < argc; readIdx++)
        {
            const std::string flag(ACE_TEXT_ALWAYS_CHAR(argv[readIdx]));
            unsigned long long* target64 = nullptr;
            unsigned long* target32 = nullptr;

            if (flag == "--rmp-id")                   { target64 = &options.rmpId; }
            else if (flag == "--rmp-service-id")      { target64 = &options.rmpServiceId; }
            else if (flag == "--subprob-id")          { target64 = &options.subprobId; }
            else if (flag == "--subprob-service-id")  { target64 = &options.subprobServiceId; }
            else if (flag == "--iter-count")          { target32 = &options.iterCount; }

            if (target64 == nullptr && target32 == nullptr)
            {
                argv[writeIdx++] = argv[readIdx];
                continue;
            }

            if (readIdx + 1 >= argc)
            {
                std::cerr << "pf_InjectStaleCosts: " << flag << " requires a value\n";
                options.complete = false;
                return options;
            }

            const std::string rawValue(ACE_TEXT_ALWAYS_CHAR(argv[++readIdx]));
            char* parseEnd = nullptr;
            errno = 0;
            const unsigned long long parsed =
                std::strtoull(rawValue.c_str(), &parseEnd, 10);

            if (errno != 0 || parseEnd == rawValue.c_str() || *parseEnd != '\0')
            {
                std::cerr << "pf_InjectStaleCosts: " << flag
                          << " needs a whole number, got '" << rawValue << "'\n";
                options.complete = false;
                return options;
            }

            if (target64 != nullptr)
            {
                *target64 = parsed;
            }
            else
            {
                *target32 = static_cast<unsigned long>(parsed);
            }
            seen++;
        }

        argc = writeIdx;
        argv[argc] = nullptr;
        options.complete = (seen == 5);
        return options;
    }
}

int ACE_TMAIN(int argc, ACE_TCHAR* argv[])
{
    // `pf_InjectStaleCosts --version` prints `pf_InjectStaleCosts <commit>` and exits 0 before
    // anything else is read (pf_BuildStamp.h, generated at configure time).
    if (argc > 1 && std::strcmp(argv[1], "--version") == 0)
    {
        std::cout << "pf_InjectStaleCosts " << PF_BUILD_STAMP << "\n";
        return 0;
    }

    const pf_InjectorOptions options = parseOptions(argc, argv);
    if (!options.complete)
    {
        printUsage();
        return 2;
    }

    try
    {
        // The domain comes from the staged directory exactly as it does for a
        // real service, so the injector always lands on the run's own domain
        // and can never reach a sibling constellation.
        pf_ServiceId_Manager serviceIdManager;
        unsigned long long domain_id = 0;
        if (!serviceIdManager.readServiceId("pf_Domain_Id.ini", domain_id))
        {
            PF_LOG_ERROR_NATIVE(
                pf_ErrorCategory::Configuration,
                pf_ErrorCodes::InvalidConfiguration,
                "path=pf_Domain_Id.ini",
                "The stale-cost injector could not read the DDS domain ID.");
            return 1;
        }

        pf_Domain* domain_ptr = new (pf_Domain);
        domain_ptr->setDomain(domain_id);

        pf_Participant* participant_ptr = new (pf_Participant);
        if (participant_ptr->setParticipant(domain_ptr, argc, argv) != 0)
        {
            return 1;
        }

        pf_Topic* topic_SubprobSolution_ptr = new (pf_Topic);
        topic_SubprobSolution_ptr->setTopic(participant_ptr, pf_Topic::pfTopicType::SUBPROB_SOLUTION);

        pf_Publisher* publisher_ptr = new (pf_Publisher);
        publisher_ptr->setPublisher(participant_ptr);

        // Same writer QoS the subproblem service uses for its cost replies.
        DDS::DataWriterQos dw_qos_priority;
        publisher_ptr->getPublisher()->get_default_datawriter_qos(dw_qos_priority);
        dw_qos_priority.durability.kind = DDS::TRANSIENT_LOCAL_DURABILITY_QOS;
        DDS::TransportPriorityQosPolicy transportHighPriority;
        transportHighPriority.value = pf_TransportPriority();   // the product's: 0 (pf_Config.h)
        dw_qos_priority.transport_priority = transportHighPriority;
        // The writer OFFERS the leaf's own liveliness (App_Subprob_Service.cpp,
        // ACE_TMAIN()). The RMP's SUBPROB_SOLUTION reader REQUESTS AUTOMATIC
        // liveliness with a 15 s lease (App_Rmp_Service.cpp, ACE_TMAIN()), and
        // DDS matches a writer only when its offered lease is no longer than
        // the requested one: the default lease is infinite, so without this the
        // tool never matches.
        dw_qos_priority.liveliness.kind = DDS::AUTOMATIC_LIVELINESS_QOS;
        dw_qos_priority.liveliness.lease_duration.sec = 5;
        dw_qos_priority.liveliness.lease_duration.nanosec = 0;

        pf_SubprobSolution_Writer* subprobSolutionWriter_ptr = new (pf_SubprobSolution_Writer);
        subprobSolutionWriter_ptr->setWriter(
            participant_ptr,
            topic_SubprobSolution_ptr,
            publisher_ptr,
            dw_qos_priority);

        // Give discovery time to match the RMP's filtered SUBPROB_SOLUTION
        // reader. Without a matched reader the write succeeds locally and the
        // sample goes nowhere, which would look like a passing injection that
        // proved nothing.
        // Discovery latency is the whole difficulty with this tool: a cold
        // participant joining a domain whose RMP is mid-solve takes far longer
        // to match than one joining a settled constellation. The budget is
        // therefore generous and configurable, and the elapsed time is
        // reported so a harness can be tuned against a measurement instead of
        // a guess.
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

        DDS::PublicationMatchedStatus matched;
        int matchWaitMs = 0;
        while (matchWaitMs < matchBudgetMs)
        {
            if (subprobSolutionWriter_ptr->getWriter()->get_publication_matched_status(matched)
                == DDS::RETCODE_OK
                && matched.current_count > 0)
            {
                break;
            }
            ACE_OS::sleep(ACE_Time_Value(0, 50 * 1000));
            matchWaitMs += 50;
        }

        if (matched.current_count <= 0)
        {
            // Say WHY nothing matched when the writer's own QoS
            // is the reason -- the status DDS keeps for an offered policy a
            // reader refused, read once after the wait, before the record the
            // tool prints.
            DDS::OfferedIncompatibleQosStatus incompatible;
            if (subprobSolutionWriter_ptr->getWriter()->get_offered_incompatible_qos_status(incompatible)
                    == DDS::RETCODE_OK
                && incompatible.total_count != 0)
            {
                std::cerr << "pf_InjectStaleCosts: transport.incompatible_qos last_policy_id="
                          << incompatible.last_policy_id
                          << " total_count=" << incompatible.total_count << "\n";
            }
            PF_LOG_ERROR_NATIVE(
                pf_ErrorCategory::Transport,
                pf_ErrorCodes::TransportDiscoveryFailed,
                "topic=SUBPROB_SOLUTION; waited_ms=" << matchWaitMs,
                "The stale-cost injector never matched a SUBPROB_SOLUTION reader; nothing was injected.");
            return 1;
        }

        // One cost variable, not zero: an empty reply is rejected further down
        // solveRelaxed() by the empty_reply guard, and this tool must be
        // rejected by the expected-reply validation instead.
        pfVar_ns::decisionVars injectedSubprobSolution;
        pfVar_ns::var aVar;
        aVar.id = 0;
        aVar.fullName = "pf_InjectStaleCosts";
        aVar.type = pfVar_ns::varType::REAL;
        aVar.value.realValue = 0.0;
        injectedSubprobSolution.varValues.push_back(aVar);

        pf_Command* cmdUtil_ptr = new pf_Command;
        cmdUtil_ptr->setCmd(pfCmd_ns::cmd_UTILIZE);
        pf_Commands cmdsUtil;
        cmdsUtil.addCommand(cmdUtil_ptr);

        pf_SubprobSolution staleSubprobSolution;
        staleSubprobSolution.clearSubprobSolution();
        staleSubprobSolution.setRmpId(options.rmpId);
        staleSubprobSolution.setRmpServiceId(options.rmpServiceId);
        staleSubprobSolution.setSubprobId(options.subprobId);
        staleSubprobSolution.setSubprobServiceId(options.subprobServiceId);
        staleSubprobSolution.setIterCount(static_cast<int>(options.iterCount));
        staleSubprobSolution.setSubprobSolution(injectedSubprobSolution);
        staleSubprobSolution.setCommands(cmdsUtil);

        pfMessenger::SUBPROB_SOLUTIONDataWriter_var writerVar = subprobSolutionWriter_ptr->getWriter();
        const int publishResult = staleSubprobSolution.publish(&writerVar);
        if (publishResult != 0)
        {
            PF_LOG_ERROR_NATIVE(
                pf_ErrorCategory::Transport,
                pf_ErrorCodes::TransportWriteFailed,
                "return_code=" << publishResult,
                "The stale-cost injector could not publish its sample.");
            return 1;
        }

        // Let the sample leave before the participant is torn down.
        const DDS::Duration_t ackTimeout = { 10, 0 };
        subprobSolutionWriter_ptr->getWriter()->wait_for_acknowledgments(ackTimeout);

        std::cerr << "pf_InjectStaleCosts: matched a SUBPROB_SOLUTION reader after "
                  << matchWaitMs << " ms\n";
        std::cerr << "pf_InjectStaleCosts: published rmpId=" << options.rmpId
                  << " rmpServiceId=" << options.rmpServiceId
                  << " subprobId=" << options.subprobId
                  << " subprobServiceId=" << options.subprobServiceId
                  << " iterCount=" << options.iterCount << "\n";

        participant_ptr->deleteParticipant();
        TheServiceParticipant->shutdown();
        return 0;
    }
    catch (const CORBA::Exception& e)
    {
        e._tao_print_exception("Exception caught in pf_InjectStaleCosts:");
        return 1;
    }
}
