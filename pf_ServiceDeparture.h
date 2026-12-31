//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_ServiceDeparture.h -- A SERVICE'S DEPARTURE. At its orderly end a service tells every master that reads its
// statuses that it is going: one status, state.service_departed (recipient 0, as its other statuses to its masters
// go), written after its records are flushed and its work is done, and waited on for its acknowledgment for at most
// pf_DepartureAckWaitMs; its instances are disposed by its participant's teardown, which follows. A master that reads
// it releases the child at once, as it releases a lost one (pf_PeerLiveness::markDeparted), never waiting on the
// child's liveness lease. Then comes the point of no return (pf_ExitGuard.h).
//
// The record:  PF_EXIT event=departed role=<role> service=<id> acknowledged=yes|timeout|no|not_written waited_ms=<t>

#ifndef PF_SERVICE_DEPARTURE_H
#define PF_SERVICE_DEPARTURE_H

#include "pf_Clock.h"
#include "pf_Error.h"
#include "pf_ServiceStatus_Writer.h"

#include <chrono>
#include <iostream>
#include <sstream>
#include <string>

/** How long a departing service waits for its departure status's acknowledgment. */
inline constexpr long pf_DepartureAckWaitMs = 2000;

inline void pf_WriteDeparture(pf_ServiceStatus_Writer* writer, unsigned long long serviceId, const std::string& scope,
                              const char* role)
{
    // the records this service wrote are on its streams before its masters are told that it is going
    std::cout.flush();
    std::cerr.flush();
    const pf_RawClock::time_point started = pf_RawClock::now();
    const char* acknowledged = "not_written";
    if (writer != nullptr && writer->dataWriter() != nullptr)
    {
        const int published = writer->publish(
            0ULL, serviceId, std::string(),
            pf_ServiceStatus_Writer::categoryToString(pf_ErrorCategory::State),
            pf_ErrorCodes::StateServiceDeparted, scope, 0U,
            std::string("departure; order=orderly; role=") + role);
        if (published == 0)
        {
            DDS::Duration_t wait;
            wait.sec = static_cast<CORBA::Long>(pf_DepartureAckWaitMs / 1000L);
            wait.nanosec = static_cast<CORBA::ULong>((pf_DepartureAckWaitMs % 1000L) * 1000000L);
            const DDS::ReturnCode_t rc = writer->dataWriter()->wait_for_acknowledgments(wait);
            acknowledged = (rc == DDS::RETCODE_OK) ? "yes" : (rc == DDS::RETCODE_TIMEOUT ? "timeout" : "no");
        }
    }
    std::ostringstream line;
    line << "PF_EXIT event=departed role=" << role << " service=" << serviceId << " acknowledged=" << acknowledged
         << " waited_ms="
         << std::chrono::duration_cast<std::chrono::milliseconds>(pf_RawClock::now() - started).count() << "\n";
    std::cout << line.str();
    std::cout.flush();
}

#endif
