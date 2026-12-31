//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_RegistrationAck.h -- THE REGISTRATION ACKNOWLEDGEMENT, spelled exactly
// once, as plain std types.
//
// WHY IT EXISTS. The PRODUCT reads registration: pf_Conductor_Supervisor's
// registry_registration gate counts it, and nine tests/e2e/run_*.sh runners
// wait on it. The Register's Debug_Output-gated `std::cout` in
// pf_RegService_Commands_Listener.cpp --
//
//     Received pfCmd_ns::cmd_REGISTER
//
// -- cannot be that signal. At `Debug_Output 0` the line is not compiled, and
// a readiness signal that a diagnostics switch can turn off is not a
// readiness signal.
//
// Nor is it the registry's fact. The debug line prints BEFORE the
// database write and whatever its outcome, and a HEARTBEAT is a cmd_REGISTER
// too (pf_Heartbeat.cpp, every 10 s), so a retained run shows 16 such lines
// for 4 registrants and a cumulative gate could be satisfied by an earlier
// service's heartbeat.
//
// THE SIGNAL. One unconditional, flushed stdout line, written by the Register
// service only after the INSERT is committed:
//
//     PF_REGISTRY_ACK code=registry.service_registered service_id=1025
//         service_type=O host=<h> endpoint=<e>
//
// Line present => row exists. Field order is constant; values are sanitised so the
// record is always exactly one line of space-separated key=value.
//
// WHY A HEADER, AND WHY THIS ONE HAS NO DEPENDENCIES. The WRITER is the Register
// service (OpenDDS); the READER is pf_conductor_supervisor, a library that is
// deliberately DDS-FREE (its CMakeLists.txt block). The mark
// they must agree on therefore lives where neither drags anything into the
// other: <string>, <ostream>, <cstddef>, and nothing else -- not even
// pf_Error.h. The code STRING is registered in pf_Error.h as
// pf_ErrorCodes::RegistryServiceRegistered so the name is reserved once;
// tests/unit/pf_RegistrationAck_Tests.cpp pins the two together.
//
// THE THIRD CONSUMER is the shell. tests/e2e/lib.sh carries the single shell
// copy of kMark as PF_LIB_REGISTER_ACK_MARK, and tests/tools/regack_mark_parity.sh
// is a ctest that fails if that literal and this one ever diverge.
//
// WHAT IS DELIBERATELY NOT HERE. UPDATE, REMOVE and HEARTBEAT acknowledge
// nothing, and a DUPLICATE add acknowledges nothing: the count must equal the
// number of rows inserted, so there is exactly one line per inserted row. This
// header also does not decide readiness -- it formats a record and counts
// records; awaitRegistration() in pf_Conductor_Supervisor.cpp decides.

#ifndef PF_REGISTRATION_ACK_H
#define PF_REGISTRATION_ACK_H

#include <cstddef>
#include <ostream>
#include <string>

namespace pf_RegistrationAck
{

/** The code string. Registered in pf_Error.h as pf_ErrorCodes::RegistryServiceRegistered. */
inline constexpr const char* kCode = "registry.service_registered";

/**
 * THE MARK -- what every consumer counts, and the record's prefix.
 *
 * MUST equal PF_LIB_REGISTER_ACK_MARK in tests/e2e/lib.sh;
 * tests/tools/regack_mark_parity.sh checks it.
 */
inline constexpr const char* kMark = "PF_REGISTRY_ACK code=registry.service_registered";

/**
 * One field value, made safe for a single-line key=value record.
 *
 * Every byte <= 0x20 (space and every control character, LF included) or == 0x7f
 * becomes '_'; an empty value becomes "-" rather than nothing, so a reader never
 * meets `host= endpoint=x` and has to guess where the field ended.
 */
inline std::string sanitize(const std::string& value)
{
    if (value.empty()) return std::string("-");

    std::string safe(value);
    for (std::size_t at = 0U; at < safe.size(); ++at)
    {
        const unsigned char byte = static_cast<unsigned char>(safe[at]);
        if (byte <= 0x20U || byte == 0x7fU) safe[at] = '_';
    }
    return safe;
}

/**
 * THE STAMP FIELD, ` stamp=<commit>`, appended at the END of
 * the record -- after ` replaced=1` where that is present -- so every reader
 * of the mark and of the constant fields reads the line as it reads one without
 * it.
 * A registrant that sent no stamp (an older build) is written ` stamp=-`.
 */
inline std::string stampField(const std::string& stamp)
{
    return " stamp=" + sanitize(stamp);
}

/** The record, without a line terminator. Field order is constant. */
inline std::string format(
    unsigned long long serviceId,
    const std::string& serviceType,
    const std::string& host,
    const std::string& endpoint)
{
    std::string record(kMark);
    record += " service_id=";
    record += std::to_string(serviceId);
    record += " service_type=";
    record += sanitize(serviceType);
    record += " host=";
    record += sanitize(host);
    record += " endpoint=";
    record += sanitize(endpoint);
    return record;
}

/**
 * Write the record and flush.
 *
 * ONE insertion of a pre-built string, so the stream cannot interleave another
 * thread's narration into the middle of the record, and an explicit flush, so
 * the signal does not wait on a full buffer or on the caller being run under
 * stdbuf.
 */
inline void emit(
    std::ostream& out,
    unsigned long long serviceId,
    const std::string& serviceType,
    const std::string& host,
    const std::string& endpoint)
{
    out << (format(serviceId, serviceType, host, endpoint) + "\n");
    out.flush();
}

/**
 * Acknowledgements in a captured log -- non-overlapping occurrences of kMark.
 *
 * This is the supervisor's gate and the runners' gate. It counts rows inserted
 * since this Register service started, and it counts NOTHING else: not the old
 * debug narration, and not a heartbeat.
 */
inline std::size_t countAcks(const std::string& logText)
{
    const std::string mark(kMark);
    if (mark.empty()) return 0U;

    std::size_t count = 0U;
    std::size_t at = logText.find(mark);
    while (at != std::string::npos)
    {
        ++count;
        at = logText.find(mark, at + mark.size());
    }
    return count;
}

} // namespace pf_RegistrationAck

#endif // PF_REGISTRATION_ACK_H
