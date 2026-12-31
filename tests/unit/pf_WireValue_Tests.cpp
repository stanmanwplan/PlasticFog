//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// THE PRICE WIRE CARRIES A DOUBLE.
//
// Every value on the price wire travels in pfMessenger::variable::realValue:
// a column's values UP (SUBPROB_SOLUTION.costs) and the reduced costs DOWN
// (REDUCED_COSTS.prices). The process holds each value as a long double
// (pfVar_ns::varValue, pf_Globals.h) filled from an engine's double, so the
// wire's own type is the only place a value can lose digits on that path.
//
// There is no packer or listener seam to call without DDS: the writers
// (pf_SubprobSolution.cpp, pf_ReducedCosts.cpp) assign the sample's field
// inside their publish call and the listeners read it inside
// on_data_available(). So the unit drives the two things those sites hand
// the wire -- the generated struct's field and the generated serializer --
// and nothing else:
//
//   1. the field: 1.0/3.0 assigned, read back. A 24-bit float reads
//      0.3333333432674408, the nearest float; a double reads 1/3 exactly.
//   2. the wire: a REDUCED_COSTS and a SUBPROB_SOLUTION sample carrying 1/3
//      and a seven-plus-digit value, serialized with the encoding a
//      DataWriter uses (XCDR2) and deserialized, compared bit for bit.
//   3. the fields that are NOT values (binaryValue, integerValue, the keys,
//      iterCount) round-trip unchanged: only the value field is a double.

#include "MessengerTypeSupportImpl.h"

#include <dds/DCPS/Serializer.h>

#include <cstdio>
#include <cstdlib>
#include <string>

namespace
{

int g_Checks = 0;

void check(bool condition, const char* what)
{
    g_Checks++;
    if (!condition)
    {
        std::fprintf(stderr, "FAIL: %s\n", what);
        std::abort();
    }
}

const double kThird = 1.0 / 3.0;
// More than seven significant digits and not a short binary fraction.
const double kLong = 415819405.461;

void fill(pfMessenger::variables& values)
{
    values.variable_seq.length(3);
    values.variable_seq[0].id = 7;
    values.variable_seq[0].type = pfMessenger::REAL;
    values.variable_seq[0].fullName = "P0$20048$z";
    values.variable_seq[0].realValue = kThird;
    values.variable_seq[0].binaryValue = false;
    values.variable_seq[0].integerValue = 0;
    values.variable_seq[1].id = 8;
    values.variable_seq[1].type = pfMessenger::REAL;
    values.variable_seq[1].fullName = "P0$20038$w";
    values.variable_seq[1].realValue = kLong;
    values.variable_seq[1].binaryValue = false;
    values.variable_seq[1].integerValue = 0;
    values.variable_seq[2].id = 9;
    values.variable_seq[2].type = pfMessenger::INTEGER;
    values.variable_seq[2].fullName = "P0$20038$k";
    values.variable_seq[2].realValue = 0.0;
    values.variable_seq[2].binaryValue = true;
    values.variable_seq[2].integerValue = 2147483647;
}

void checkValues(const pfMessenger::variables& values, const char* which)
{
    std::printf("%s realValue[0]=%.17g (1/3=%.17g) realValue[1]=%.17g (%.17g)\n",
                which,
                static_cast<double>(values.variable_seq[0].realValue), kThird,
                static_cast<double>(values.variable_seq[1].realValue), kLong);
    check(values.variable_seq.length() == 3U, "three values survive the wire");
    check(static_cast<double>(values.variable_seq[0].realValue) == kThird,
          "1/3 survives the wire exactly");
    check(static_cast<double>(values.variable_seq[1].realValue) == kLong,
          "a ten-digit value survives the wire exactly");
    check(values.variable_seq[0].id == 7U && values.variable_seq[1].id == 8U
              && values.variable_seq[2].id == 9U,
          "the ids are unchanged");
    check(values.variable_seq[2].type == pfMessenger::INTEGER
              && values.variable_seq[2].binaryValue
              && values.variable_seq[2].integerValue == 2147483647,
          "the fields that are not real values are unchanged");
    check(std::string(values.variable_seq[0].fullName.in()) == "P0$20048$z",
          "the names are unchanged");
}

template <typename Sample>
void roundTrip(const Sample& in, Sample& out)
{
    const OpenDDS::DCPS::Encoding encoding(OpenDDS::DCPS::Encoding::KIND_XCDR2);
    size_t size = 0;
    OpenDDS::DCPS::serialized_size(encoding, size, in);
    ACE_Message_Block block(size);
    OpenDDS::DCPS::Serializer writer(&block, encoding);
    check(writer << in, "the sample serializes");
    OpenDDS::DCPS::Serializer reader(&block, encoding);
    check(reader >> out, "the sample deserializes");
}

void testTheField()
{
    pfMessenger::variable value;
    value.realValue = kThird;
    std::printf("field realValue=%.17g (1/3=%.17g)\n",
                static_cast<double>(value.realValue), kThird);
    check(static_cast<double>(value.realValue) == kThird,
          "the generated field holds 1/3 exactly");
}

void testReducedCostsDown()
{
    pfMessenger::REDUCED_COSTS in;
    in.rmpId = 11;
    in.rmpServiceId = 1038;
    in.subprobId = 12;
    in.subprobServiceId = 20048;
    in.iterCount = 4;
    in.searchNodeId = 0;
    fill(in.prices);
    in.retCode.id = 0;

    pfMessenger::REDUCED_COSTS out;
    roundTrip(in, out);
    check(out.rmpId == 11U && out.rmpServiceId == 1038U && out.subprobId == 12U
              && out.subprobServiceId == 20048U && out.iterCount == 4U,
          "the REDUCED_COSTS keys and iterCount are unchanged");
    checkValues(out.prices, "REDUCED_COSTS");
}

void testColumnUp()
{
    pfMessenger::SUBPROB_SOLUTION in;
    in.rmpId = 11;
    in.rmpServiceId = 1038;
    in.subprobId = 12;
    in.subprobServiceId = 20048;
    in.iterCount = 4;
    in.searchNodeId = 0;
    fill(in.costs);
    in.retCode.id = 0;

    pfMessenger::SUBPROB_SOLUTION out;
    roundTrip(in, out);
    check(out.rmpId == 11U && out.subprobServiceId == 20048U && out.iterCount == 4U,
          "the SUBPROB_SOLUTION keys and iterCount are unchanged");
    checkValues(out.costs, "SUBPROB_SOLUTION");
}

// THE INTEGER VALUE IS 64 BITS.
//
// variable::integerValue is the wire's other value field; the process holds
// it as a long long (pfVar_ns::varValue, pf_Globals.h). Four values outside a
// 32-bit long -- 2^40, -2^40, 2^31 and -2^31 - 1 -- go through the generated
// field and through an XCDR2 round-trip of both samples. A 32-bit field reads
// 2^40 back as 0 and 2^31 as -2147483648.
//
// These checks do not abort: each failure is printed and counted, and main()
// runs them FIRST, so the integer field's verdict is visible whatever the
// real-value checks after it do.

int g_IntegerChecks = 0;
int g_IntegerFailures = 0;

void checkInteger(long long got, long long want, const char* what)
{
    g_IntegerChecks++;
    std::printf("%s: read back %lld (wrote %lld)\n", what, got, want);
    if (got != want)
    {
        std::fprintf(stderr, "FAIL: %s: read back %lld, wrote %lld\n", what, got, want);
        g_IntegerFailures++;
    }
}

const long long kIntegers[] = {
    1LL << 40,
    -(1LL << 40),
    1LL << 31,
    -(1LL << 31) - 1,
};
const unsigned kIntegerCount = sizeof(kIntegers) / sizeof(kIntegers[0]);

void fillIntegers(pfMessenger::variables& values)
{
    values.variable_seq.length(kIntegerCount);
    for (unsigned i = 0; i < kIntegerCount; ++i)
    {
        values.variable_seq[i].id = 100 + i;
        values.variable_seq[i].type = pfMessenger::INTEGER;
        values.variable_seq[i].fullName = "P0$20048$n";
        values.variable_seq[i].realValue = 0.0;
        values.variable_seq[i].binaryValue = false;
        values.variable_seq[i].integerValue = kIntegers[i];
    }
}

// roundTrip()'s serializer, its outcome counted here rather than among
// the real-value checks.
template <typename Sample>
void roundTripIntegers(const Sample& in, Sample& out, const char* which)
{
    const OpenDDS::DCPS::Encoding encoding(OpenDDS::DCPS::Encoding::KIND_XCDR2);
    size_t size = 0;
    OpenDDS::DCPS::serialized_size(encoding, size, in);
    ACE_Message_Block block(size);
    OpenDDS::DCPS::Serializer writer(&block, encoding);
    const bool written = writer << in;
    OpenDDS::DCPS::Serializer reader(&block, encoding);
    const bool read = written && (reader >> out);
    checkInteger(read ? 1 : 0, 1, which);
}

void checkIntegers(const pfMessenger::variables& values, const char* which)
{
    if (values.variable_seq.length() != kIntegerCount)
    {
        checkInteger(values.variable_seq.length(), kIntegerCount, which);
        return;
    }
    for (unsigned i = 0; i < kIntegerCount; ++i)
    {
        checkInteger(values.variable_seq[i].integerValue, kIntegers[i], which);
    }
}

void testIntegerValues()
{
    for (unsigned i = 0; i < kIntegerCount; ++i)
    {
        pfMessenger::variable value;
        value.integerValue = kIntegers[i];
        checkInteger(value.integerValue, kIntegers[i], "field integerValue");
    }

    pfMessenger::REDUCED_COSTS down;
    down.rmpId = 11;
    down.rmpServiceId = 1038;
    down.subprobId = 12;
    down.subprobServiceId = 20048;
    down.iterCount = 4;
    down.searchNodeId = 0;
    fillIntegers(down.prices);
    down.retCode.id = 0;
    pfMessenger::REDUCED_COSTS downOut;
    roundTripIntegers(down, downOut, "REDUCED_COSTS serializes and deserializes");
    checkIntegers(downOut.prices, "REDUCED_COSTS integerValue");

    pfMessenger::SUBPROB_SOLUTION up;
    up.rmpId = 11;
    up.rmpServiceId = 1038;
    up.subprobId = 12;
    up.subprobServiceId = 20048;
    up.iterCount = 4;
    up.searchNodeId = 0;
    fillIntegers(up.costs);
    up.retCode.id = 0;
    pfMessenger::SUBPROB_SOLUTION upOut;
    roundTripIntegers(up, upOut, "SUBPROB_SOLUTION serializes and deserializes");
    checkIntegers(upOut.costs, "SUBPROB_SOLUTION integerValue");

    std::printf("integer values: %d checks, %d failed\n", g_IntegerChecks, g_IntegerFailures);
}

} // namespace

int main()
{
    // Unbuffered, so a FAIL's abort() cannot swallow the value line before it.
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    testIntegerValues();
    testTheField();
    testReducedCostsDown();
    testColumnUp();
    std::printf("pf_WireValue_Tests: %d checks passed\n", g_Checks);
    return g_IntegerFailures == 0 ? 0 : 1;
}
