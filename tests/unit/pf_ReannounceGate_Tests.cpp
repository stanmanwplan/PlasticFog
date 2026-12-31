//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// Unit tests for pf_ReannounceGate.h -- which re-announcement request a
// service's heartbeat answers, decided by the DDS publication that sent it.
//
// WHY THIS TEST EXISTS. Comparing the Register's clock (the request's source
// timestamp) with the service's own (its announcement) would be, across two
// hosts, a comparison of two clocks. So pf_Heartbeat answers by the
// gate: the first publication heard is the Register the service's ADD went to
// and is not answered; the same publication again is not answered; another
// publication -- a restarted Register -- is answered once. Answering every
// request is not an option: a second ADD prints a second acknowledgement mark,
// which the runners count.
//
// This target links NOTHING: pf_ReannounceGate.h includes no DDS header. Same
// shape as pf_RegistrationAck_Tests.

#include "pf_ReannounceGate.h"

#include <cstdlib>
#include <iostream>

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

// 1. THE FIRST PUBLICATION IS THE REGISTER THE ADD WENT TO. Its request is
//    replayed to every late reader by the durable writer, and is not answered.
void testFirstHandleIsNotAnswered()
{
    pf_ReannounceGate gate;
    check(!gate.shouldAnswer(17LL), "the first handle seen is recorded and not answered");
}

// 2. THE SAME PUBLICATION AGAIN. Nothing new: not answered, however often.
void testSameHandleIsNotAnswered()
{
    pf_ReannounceGate gate;
    gate.shouldAnswer(17LL);
    check(!gate.shouldAnswer(17LL), "the recorded handle again is not answered");
    check(!gate.shouldAnswer(17LL), "the recorded handle a third time is not answered");
}

// 3. A RESTARTED REGISTER is a new writer: answered once, then not again.
void testSecondHandleIsAnsweredOnce()
{
    pf_ReannounceGate gate;
    gate.shouldAnswer(17LL);
    check(gate.shouldAnswer(18LL), "a second handle is answered");
    check(!gate.shouldAnswer(18LL), "the second handle again is not answered");
    check(!gate.shouldAnswer(18LL), "the second handle a third time is not answered");
}

// 4. A SECOND RESTART: the third publication is answered too.
void testThirdHandleIsAnswered()
{
    pf_ReannounceGate gate;
    gate.shouldAnswer(17LL);
    gate.shouldAnswer(18LL);
    check(gate.shouldAnswer(19LL), "a third handle is answered");
    check(!gate.shouldAnswer(19LL), "the third handle again is not answered");
}

// 5. EVERY VALUE IS AN ORDINARY HANDLE. 0 is DDS's HANDLE_NIL, and the gate
//    gives it no meaning of its own; a negative value is a value.
void testZeroAndNegativeAreOrdinary()
{
    pf_ReannounceGate zeroFirst;
    check(!zeroFirst.shouldAnswer(0LL), "0 as the first handle is recorded and not answered");
    check(!zeroFirst.shouldAnswer(0LL), "0 again is not answered");
    check(zeroFirst.shouldAnswer(-5LL), "a negative handle after 0 is answered");
    check(!zeroFirst.shouldAnswer(-5LL), "the negative handle again is not answered");
    check(zeroFirst.shouldAnswer(0LL), "0 after another handle is answered");

    pf_ReannounceGate negativeFirst;
    check(!negativeFirst.shouldAnswer(-1LL), "a negative first handle is recorded and not answered");
    check(negativeFirst.shouldAnswer(0LL), "0 after a negative handle is answered");
}

} // namespace

int main()
{
    testFirstHandleIsNotAnswered();
    testSameHandleIsNotAnswered();
    testSecondHandleIsAnsweredOnce();
    testThirdHandleIsAnswered();
    testZeroAndNegativeAreOrdinary();

    std::cout << "pf_ReannounceGate tests passed (" << g_Checks << " checks)\n";
    return 0;
}
