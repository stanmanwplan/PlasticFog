//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// Wrong-typed numbers in a resource envelope.
//
// Every number that enters a resource envelope goes through readNumber() in
// pf_ResourceEnvelope_Types.cpp, which fails on anything that is not a JSON
// number, and parse() then refuses the payload. That reader is the only place
// a wrong type can be caught: pf_Cut::wellFormed() and pf_ValidateAllocation()
// test only std::isfinite(), and a type error coerced to 0.0 would be finite --
// a cut whose "rhs" is null would become a master row no child derived, and an
// allocation entry whose "value" is a string a point the master never
// published. The header's division of labour says parse() answers "is this
// JSON of the right shape", and a wrong-typed number is not the right shape.
//
// WHAT THIS FILE CHECKS: a cut rhs, a cut coefficient and an allocation value
// that are not numbers are each REFUSED at parse, and well-formed payloads
// still parse (the controls). Every check passes on today's code.

#include "pf_ResourceEnvelope_Types.h"

#include <iostream>
#include <string>

namespace
{

int g_Checks = 0;
int g_Failures = 0;

void check(bool condition, const std::string& what)
{
    g_Checks++;
    if (!condition)
    {
        g_Failures++;
        std::cout << "FAIL  " << what << "\n";
    }
    else
    {
        std::cout << "ok    " << what << "\n";
    }
}

void refuseCut(const std::string& json, const std::string& what)
{
    pf_CutPayload payload;
    const pf_Status parsed = pf_CutPayload::parse(json, payload);
    std::cout << "      parse -> " << (parsed ? "success" : "failure")
              << "  rhs=" << payload.cut.rhs << "\n        " << json << "\n";
    check(!parsed, what);
}

void refuseAllocation(const std::string& json, const std::string& what)
{
    pf_AllocationPayload payload;
    const pf_Status parsed = pf_AllocationPayload::parse(json, payload);
    std::cout << "      parse -> " << (parsed ? "success" : "failure")
              << "  values=" << payload.values.size();
    if (!payload.values.empty()) std::cout << " first=" << payload.values[0].value;
    std::cout << "\n        " << json << "\n";
    check(!parsed, what);
}

//---------------------------------------------------------------------------
// A cut row whose rhs is not a number.
//---------------------------------------------------------------------------
void testCutRhsMustBeANumber()
{
    refuseCut(
        R"({"schemaVersion":"pf.cut.v1","kind":"feasibility_cut","cut":{)"
        R"("coeffs":[{"name":"y1","value":1}],"rhs":null,"sense":">="}})",
        "a cut whose \"rhs\" is null is REFUSED, not decoded as rhs 0.0");

    refuseCut(
        R"({"schemaVersion":"pf.cut.v1","kind":"feasibility_cut","cut":{)"
        R"("coeffs":[{"name":"y1","value":1}],"rhs":"5","sense":">="}})",
        "a cut whose \"rhs\" is the STRING \"5\" is REFUSED, not decoded "
        "as rhs 0.0");

    refuseCut(
        R"({"schemaVersion":"pf.cut.v1","kind":"feasibility_cut","cut":{)"
        R"("coeffs":[{"name":"y1","value":1}],"rhs":true,"sense":">="}})",
        "a cut whose \"rhs\" is a boolean is REFUSED");
}

//---------------------------------------------------------------------------
// A coefficient whose value is not a number.
//---------------------------------------------------------------------------
void testCutCoefficientMustBeANumber()
{
    refuseCut(
        R"({"schemaVersion":"pf.cut.v1","kind":"feasibility_cut","cut":{)"
        R"("coeffs":[{"name":"y1","value":"1"}],"rhs":2,"sense":">="}})",
        "a cut coefficient whose \"value\" is a string is REFUSED, not "
        "decoded as a zero coefficient");
}

//---------------------------------------------------------------------------
// An allocation value that is not a number. This is the half that
// makes a child solve for a point the master never published.
//---------------------------------------------------------------------------
void testAllocationValueMustBeANumber()
{
    refuseAllocation(
        R"({"schemaVersion":"pf.allocation.v1","values":[{"name":"y1","value":"3"}]})",
        "an allocation entry whose \"value\" is the STRING \"3\" is "
        "REFUSED, not fixed to 0.0");

    refuseAllocation(
        R"({"schemaVersion":"pf.allocation.v1","values":[{"name":"y1","value":null}]})",
        "an allocation entry whose \"value\" is null is REFUSED");
}

//---------------------------------------------------------------------------
// The controls. A repair that refused everything would pass the cases above.
//---------------------------------------------------------------------------
void testWellFormedPayloadsStillParse()
{
    {
        const std::string json =
            R"({"schemaVersion":"pf.cut.v1","kind":"feasibility_cut","cut":{)"
            R"("coeffs":[{"name":"y1","value":1}],"rhs":2,"sense":">="}})";
        pf_CutPayload payload;
        const pf_Status parsed = pf_CutPayload::parse(json, payload);
        check(static_cast<bool>(parsed), "control: a well-formed cut still parses");
        check(payload.cut.rhs == 2.0, "control: its rhs decodes to 2.0");
    }
    {
        const std::string json =
            R"({"schemaVersion":"pf.allocation.v1","values":[{"name":"y1","value":3}]})";
        pf_AllocationPayload payload;
        const pf_Status parsed = pf_AllocationPayload::parse(json, payload);
        check(static_cast<bool>(parsed),
              "control: a well-formed allocation still parses");
        check(payload.values.size() == 1U && payload.values[0].value == 3.0,
              "control: its value decodes to 3.0");
    }
}

} // namespace

int main()
{
    std::cout << "bh2u_ResourceEnvelope_Red test: a wrong-typed JSON number is "
                 "refused at parse, not coerced to 0.0\n";

    testCutRhsMustBeANumber();
    testCutCoefficientMustBeANumber();
    testAllocationValueMustBeANumber();
    testWellFormedPayloadsStillParse();

    std::cout << g_Checks << " checks, " << g_Failures << " failures\n";
    if (g_Failures != 0)
    {
        std::cout << "bh2u_ResourceEnvelope_Red: RED (the finding reproduces)\n";
        return 1;
    }
    std::cout << "bh2u_ResourceEnvelope_Red: GREEN (the finding does not reproduce)\n";
    return 0;
}
