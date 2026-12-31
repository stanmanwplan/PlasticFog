//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// Unit tests for pf_RegistrationAck.h -- the Register service's registration
// acknowledgement, the one production readiness signal.
//
// WHY THIS TEST EXISTS. A registration signal written by Debug_Output-gated
// narration is not compiled at `Debug_Output 0`, so a conductor supervisor
// and e2e runners reading it would see nothing deploy. The signal is one
// unconditional, flushed stdout record written AFTER the registry row is
// committed.
//
// WRITER AND READER ARE THE SAME HEADER, WHICH IS THE POINT. The listener calls
// emit(); the supervisor calls countAcks(); tests/e2e/lib.sh carries the one
// shell copy of the mark and tests/tools/regack_mark_parity.sh pins it to this
// header. So writer/reader agreement is by CONSTRUCTION, and this test pins the
// construction: the exact bytes of the record, the mark's relationship to the
// code, and that countAcks() counts ONLY
// acknowledgements, never the debug narration and never a heartbeat.
//
// This target links NOTHING: pf_RegistrationAck.h is std-types-only so that the
// deliberately DDS-free supervisor library can include it, and pf_Error.h is
// likewise independent of OpenDDS. Same shape as pf_TerminalSettle_Tests.

#include "pf_RegistrationAck.h"

#include "pf_Error.h"
#include "pf_ErrorCapture.h"

#include <cstdlib>
#include <iostream>
#include <sstream>
#include <string>

namespace
{

int g_Checks = 0;

void check(bool condition, const char* what)
{
    g_Checks++;
    if (!condition)
    {
        std::cout << "FAILED: " << what << "\n";
        std::exit(1);
    }
}

// 1. THE EXACT RECORD. Field order is constant and the separator is a single
//    space, because every consumer reads the line with a literal-string grep and
//    a human reads it in a tail.
void testFormatIsExact()
{
    const std::string line = pf_RegistrationAck::format(1025ULL, "O", "h", "e");
    check(line ==
            "PF_REGISTRY_ACK code=registry.service_registered "
            "service_id=1025 service_type=O host=h endpoint=e",
        "format() writes the fixed field order with single-space separators");

    check(line.rfind(pf_RegistrationAck::kMark, 0) == 0,
        "the record BEGINS with kMark -- the mark is the line's prefix");

    check(line.find('\n') == std::string::npos,
        "format() carries no line terminator of its own");
}

// 2. THE MARK IS THE CODE. One spelling, composed rather than copied, and the
//    code string is registered in pf_Error.h so the name is reserved once.
void testMarkAndCodeAgree()
{
    check(std::string(pf_RegistrationAck::kMark) ==
            std::string("PF_REGISTRY_ACK code=") + pf_RegistrationAck::kCode,
        "kMark is 'PF_REGISTRY_ACK code=' followed by kCode");

    check(std::string(pf_RegistrationAck::kCode) ==
            std::string(pf_ErrorCodes::RegistryServiceRegistered),
        "kCode equals pf_ErrorCodes::RegistryServiceRegistered");
}

// 3. THE COUNT IS OF ACKNOWLEDGEMENTS, AND OF NOTHING ELSE.
//
//    This is the defect a reader of the debug narration has, made executable.
//    The narration ('Received pfCmd_ns::cmd_REGISTER') is printed before the
//    database write, whatever the outcome, and a HEARTBEAT is a cmd_REGISTER
//    too -- so a retained run showed 16 such lines for 4 registrants and a
//    count of them could be satisfied by an earlier service's heartbeat. The synthetic log
//    below carries the banner, three acknowledgements, five old debug lines and
//    the heartbeat-era callback narration. The answer is THREE.
void testCountAcksSeesOnlyAcknowledgements()
{
    std::ostringstream log;
    log << "\n*********************************\n"
        << "*  PlasticFog Register Service  *\n"
        << "*********************************\n";

    log << "\npf_RegService_Commands_Listener::on_data_available()\n";
    log << "Received pfCmd_ns::cmd_REGISTER\n";
    pf_RegistrationAck::emit(log, 1025ULL, "O", "host-a", "endpoint-a");

    log << "\npf_RegService_Commands_Listener::on_data_available()\n";
    log << "Received pfCmd_ns::cmd_REGISTER\n";
    pf_RegistrationAck::emit(log, 1038ULL, "R", "host-b", "endpoint-b");

    // Two heartbeats from services already registered: the old mark counts
    // them, the acknowledgement does not.
    log << "\npf_RegService_Commands_Listener::on_data_available()\n";
    log << "Received pfCmd_ns::cmd_REGISTER\n";
    log << "\npf_RegService_Commands_Listener::on_data_available()\n";
    log << "Received pfCmd_ns::cmd_REGISTER\n";

    log << "\npf_RegService_Commands_Listener::on_data_available()\n";
    log << "Received pfCmd_ns::cmd_REGISTER\n";
    pf_RegistrationAck::emit(log, 10058ULL, "S", "host-c", "endpoint-c");

    const std::string text = log.str();

    check(pf_RegistrationAck::countAcks(text) == 3U,
        "countAcks() counts the three acknowledgements and nothing else");

    // The old mark is present five times in the same text -- the measurement
    // that says the two counts are genuinely different questions.
    std::size_t oldMarks = 0U;
    const std::string oldMark = "Received pfCmd_ns::cmd_REGISTER";
    for (std::size_t at = text.find(oldMark); at != std::string::npos;
         at = text.find(oldMark, at + oldMark.size()))
    {
        ++oldMarks;
    }
    check(oldMarks == 5U,
        "the same text carries FIVE occurrences of the old debug mark");

    check(pf_RegistrationAck::countAcks(std::string()) == 0U,
        "an empty log counts zero");
}

// 4. SANITISE. Every value byte <= 0x20 or == 0x7f becomes '_', and an empty
//    value becomes '-', so the record is always exactly one line of
//    space-separated key=value and never a field that reads as nothing.
void testSanitizeKeepsTheRecordOnOneLine()
{
    check(pf_RegistrationAck::sanitize("a b\n") == "a_b_",
        "a space and a newline both become '_'");
    check(pf_RegistrationAck::sanitize("") == "-",
        "an empty value is written as '-'");
    check(pf_RegistrationAck::sanitize(std::string("a\x7f" "b")) == "a_b",
        "DEL (0x7f) becomes '_'");
    check(pf_RegistrationAck::sanitize("plain-host:1234") == "plain-host:1234",
        "ordinary printable values pass through unchanged");

    const std::string line = pf_RegistrationAck::format(7ULL, "", "a b", "");
    check(line ==
            "PF_REGISTRY_ACK code=registry.service_registered "
            "service_id=7 service_type=- host=a_b endpoint=-",
        "format() sanitises every value field");
}

// 5. EMIT. One insertion of a pre-built string plus LF, then a flush, so the
//    record cannot be split by the stream and does not depend on stdbuf.
void testEmitWritesOneTerminatedLine()
{
    std::ostringstream out;
    pf_RegistrationAck::emit(out, 1025ULL, "O", "h", "e");
    const std::string written = out.str();

    check(written == pf_RegistrationAck::format(1025ULL, "O", "h", "e") + "\n",
        "emit() writes exactly format() plus one LF");
    check(!written.empty() && written[written.size() - 1U] == '\n',
        "emit() ends in LF");
    check(pf_RegistrationAck::countAcks(written) == 1U,
        "what emit() wrote is what countAcks() counts");
}

// 6. THE STAMP FIELD. After the constant order and after
//    replaced=1: the mark still begins the line, countAcks still counts one,
//    and a registrant without a stamp is written ` stamp=-`.
void testStampFieldFollowsTheRecord()
{
    check(pf_RegistrationAck::stampField("5ac230f") == " stamp=5ac230f",
        "stampField() is ' stamp=' followed by the sanitised stamp");
    check(pf_RegistrationAck::stampField("") == " stamp=-",
        "stampField() of no stamp is ' stamp=-'");
    const std::string line = pf_RegistrationAck::format(1025ULL, "O", "h", "e") + " replaced=1" +
                             pf_RegistrationAck::stampField("5ac230f");
    check(line ==
            "PF_REGISTRY_ACK code=registry.service_registered "
            "service_id=1025 service_type=O host=h endpoint=e replaced=1 stamp=5ac230f",
        "the stamp field follows replaced=1 at the END of the record");
    check(line.rfind(pf_RegistrationAck::kMark, 0) == 0, "the mark still begins the line");
    check(pf_RegistrationAck::countAcks(line + "\n") == 1U, "countAcks() still counts exactly one");
}

// 7. THE FIRST-CAUSE CAPTURE that pf_Error.h's logger feeds. While a capture
//    scope is open on a thread, the FIRST record of severity error or worse
//    logged on that thread is copied into its capture: a warning before it is
//    not, an error after it is not. A nested scope captures its own and,
//    closed, restores the outer one; with no scope open nothing is captured.
//    (PF_LOG_LEVEL is read once per process, so a record it filters cannot be
//    staged here for one record and restored.)
void testErrorCaptureKeepsTheFirstError()
{
    pf_ErrorCapture first;
    {
        pf_ErrorCaptureScope scope(first);
        PF_LOG_WARNING(pf_ErrorCategory::Validation, pf_ErrorCodes::RegistryServiceRegistered, "a warning first");
        PF_LOG_ERROR_NATIVE(pf_ErrorCategory::Compile, pf_ErrorCodes::CompileFailed, "site=a", "error A");
        PF_LOG_ERROR(pf_ErrorCategory::Validation, pf_ErrorCodes::RegistryServiceRegistered, "error B");
    }
    check(first.captured, "capture: an error logged under an open scope is captured");
    check(first.code == pf_ErrorCodes::CompileFailed,
        "capture: the FIRST error's code -- not the warning's before it, not the error's after it");
    check(first.category == "compile", "capture: the first error's category");
    check(first.message == "error A", "capture: the first error's message");
    check(first.nativeDetail == "site=a", "capture: the first error's native detail");

    pf_ErrorCapture outer;
    pf_ErrorCapture inner;
    {
        pf_ErrorCaptureScope outerScope(outer);
        {
            pf_ErrorCaptureScope innerScope(inner);
            PF_LOG_ERROR(pf_ErrorCategory::Data, pf_ErrorCodes::CompileFailed, "error C");
        }
        check(inner.captured && inner.message == "error C", "capture: a nested scope captures its own");
        check(!outer.captured, "capture: the outer scope did not see the nested scope's error");
        PF_LOG_ERROR(pf_ErrorCategory::State, pf_ErrorCodes::RegistryServiceRegistered, "error D");
    }
    check(outer.captured && outer.message == "error D" && outer.category == "state",
        "capture: the nested scope, closed, restored the outer one, which captures a later error");
    check(inner.message == "error C", "capture: the closed nested scope captured nothing more");

    pf_ErrorCapture none;
    {
        pf_ErrorCaptureScope scope(none);
    }
    PF_LOG_ERROR(pf_ErrorCategory::Compile, pf_ErrorCodes::CompileFailed, "error E");
    check(!none.captured, "capture: with no scope open nothing is captured");
    check(outer.message == "error D", "capture: nor by a capture whose scope is closed");
}

} // namespace

int main()
{
    testFormatIsExact();
    testMarkAndCodeAgree();
    testCountAcksSeesOnlyAcknowledgements();
    testSanitizeKeepsTheRecordOnOneLine();
    testEmitWritesOneTerminatedLine();
    testStampFieldFollowsTheRecord();
    testErrorCaptureKeepsTheFirstError();

    std::cout << "pf_RegistrationAck tests passed (" << g_Checks << " checks)\n";
    return 0;
}
