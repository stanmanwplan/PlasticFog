//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

// DDS-free unit tests for the resource-directed payload pair (ruling D9).
//
// These payloads are decoded inside DDS listener callbacks on both the master
// and the subproblem paths, so the two properties that matter are that a round
// trip preserves every field and that malformed input produces a failed
// pf_Status rather than an exception.
//
// The malformed cases are chosen to be DISCRIMINATING rather than decorative:
// each one is a way the payload could be wrong that would otherwise reach the
// master's LP and corrupt it silently -- a cut decoded as an allocation, an
// optimality cut with no recourse cost, a row with an unknown sense.

#include "pf_ResourceEnvelope_Types.h"

#include <cstdio>
#include <cstdlib>
#include <string>

namespace
{

int g_Failures = 0;

void check(bool condition, const char* what)
{
    if (!condition)
    {
        std::printf("FAIL: %s\n", what);
        ++g_Failures;
    }
}

bool nearly(double a, double b)
{
    const double difference = a > b ? a - b : b - a;
    return difference < 1.0e-9;
}

pf_AllocationPayload makeAllocation()
{
    pf_AllocationPayload allocation;
    allocation.values.push_back({ "y_r1_slotA", 1.0 });
    allocation.values.push_back({ "y_r1_slotB", 0.0 });
    allocation.values.push_back({ "cap_r1", 7.5 });
    return allocation;
}

pf_CutPayload makeOptimalityCut()
{
    pf_CutPayload payload;
    payload.kind = pf_CutKind::Optimality;
    payload.cut.coeffs.push_back({ "pf_theta", 1.0 });
    payload.cut.coeffs.push_back({ "y_r1_slotA", -3.5 });
    payload.cut.rhs = -2.25;
    payload.cut.sense = ">=";
    payload.hasRecourseCost = true;
    payload.recourseCost = 1.25;
    payload.diagnostics.push_back("dual basis stable");
    return payload;
}

//*****************************************************************

void testAllocationRoundTrip()
{
    const pf_AllocationPayload original = makeAllocation();
    pf_AllocationPayload decoded;

    const pf_Status parsed = pf_AllocationPayload::parse(original.serialize(), decoded);
    check(static_cast<bool>(parsed), "an allocation round-trips");
    check(decoded.schemaVersion == PF_ALLOCATION_SCHEMA_VERSION,
          "the allocation schema version survives the round trip");
    check(decoded.values.size() == 3U, "every allocation value survives");
    check(decoded.values[0].name == "y_r1_slotA", "allocation value names survive in order");
    check(nearly(decoded.values[2].value, 7.5), "allocation values survive exactly");
    check(!decoded.hasThetaUpperBound,
          "an allocation written without a theta bound decodes without one");

    check(static_cast<bool>(pf_ValidateAllocation(decoded)), "a populated allocation validates");
}

void testAllocationThetaBoundIsOptionalAndByteStable()
{
    pf_AllocationPayload withoutBound = makeAllocation();
    pf_AllocationPayload withBound = makeAllocation();
    withBound.hasThetaUpperBound = true;
    withBound.thetaUpperBound = 12.0;

    // The optional field must be ABSENT, not null and not zero, when unset:
    // that is what lets a payload written before the field existed serialize
    // to exactly the bytes it did before.
    check(withoutBound.serialize().find("thetaUpperBound") == std::string::npos,
          "an unset thetaUpperBound is absent from the bytes");
    check(withBound.serialize().find("thetaUpperBound") != std::string::npos,
          "a set thetaUpperBound is present in the bytes");

    pf_AllocationPayload decoded;
    check(static_cast<bool>(pf_AllocationPayload::parse(withBound.serialize(), decoded)),
          "an allocation with a theta bound round-trips");
    check(decoded.hasThetaUpperBound, "the theta bound's presence survives");
    check(nearly(decoded.thetaUpperBound, 12.0), "the theta bound's value survives");
}

void testAllocationLookup()
{
    const pf_AllocationPayload allocation = makeAllocation();
    double value = -1.0;
    check(allocation.find("cap_r1", value) && nearly(value, 7.5),
          "an allocation looks a name up by the model's own spelling");
    check(!allocation.find("cap_r2", value),
          "an allocation reports a name it does not carry rather than defaulting it");
}

void testCutRoundTrip()
{
    const pf_CutPayload original = makeOptimalityCut();
    pf_CutPayload decoded;

    const pf_Status parsed = pf_CutPayload::parse(original.serialize(), decoded);
    check(static_cast<bool>(parsed), "an optimality cut round-trips");
    check(decoded.kind == pf_CutKind::Optimality, "the cut family survives");
    check(std::string(decoded.payloadKind()) == PF_PAYLOAD_KIND_OPTIMALITY_CUT,
          "the payloadKind spelling matches the family");
    check(decoded.cut.coeffs.size() == 2U, "every cut coefficient survives");
    check(decoded.cut.coeffs[1].name == "y_r1_slotA", "cut coefficient names survive in order");
    check(nearly(decoded.cut.coeffs[1].value, -3.5),
          "a NEGATIVE cut coefficient survives with its sign");
    check(nearly(decoded.cut.rhs, -2.25), "a negative rhs survives with its sign");
    check(decoded.cut.sense == ">=", "the cut sense survives");
    check(decoded.hasRecourseCost && nearly(decoded.recourseCost, 1.25),
          "the recourse cost survives");
    check(decoded.diagnostics.size() == 1U, "cut diagnostics survive");
    check(static_cast<bool>(pf_ValidateCut(decoded)), "a complete optimality cut validates");
}

void testFeasibilityCutNeedsNoRecourseCost()
{
    pf_CutPayload payload;
    payload.kind = pf_CutKind::Feasibility;
    payload.cut.coeffs.push_back({ "y_r1_slotA", 2.0 });
    payload.cut.rhs = 4.0;
    payload.cut.sense = "<=";

    pf_CutPayload decoded;
    check(static_cast<bool>(pf_CutPayload::parse(payload.serialize(), decoded)),
          "a feasibility cut round-trips");
    check(decoded.kind == pf_CutKind::Feasibility, "the feasibility family survives");
    check(decoded.cut.sense == "<=", "a <= sense survives");
    check(!decoded.hasRecourseCost, "a feasibility cut carries no recourse cost");
    check(static_cast<bool>(pf_ValidateCut(decoded)),
          "a feasibility cut validates WITHOUT a recourse cost");
}

void testNoCutIsAValidAnswer()
{
    pf_CutPayload payload;   // kind defaults to None
    pf_CutPayload decoded;
    check(static_cast<bool>(pf_CutPayload::parse(payload.serialize(), decoded)),
          "a no_cut answer round-trips");
    check(decoded.kind == pf_CutKind::None, "no_cut decodes as None");
    check(std::string(decoded.payloadKind()) == PF_PAYLOAD_KIND_NO_CUT,
          "no_cut's payloadKind spelling is no_cut");
    check(static_cast<bool>(pf_ValidateCut(decoded)),
          "no_cut validates: having nothing to add is a complete answer");
}

//*****************************************************************
//  Rejection. Each case below is a way the payload could be wrong
//  that would otherwise reach the master LP unnoticed.
//*****************************************************************

void testCutDecodedAsAllocationIsRejected()
{
    // The discriminating case. Both payloads are JSON objects with a
    // schemaVersion, and a cut decoded leniently as an allocation would yield
    // an EMPTY values[] -- an allocation of nothing, which the master would
    // publish and every child would answer with a vacuous cut.
    const std::string cutBytes = makeOptimalityCut().serialize();
    pf_AllocationPayload decoded;
    check(!pf_AllocationPayload::parse(cutBytes, decoded),
          "a cut payload is REFUSED by the allocation decoder, not read as empty");
}

void testAllocationDecodedAsCutIsRejected()
{
    const std::string allocationBytes = makeAllocation().serialize();
    pf_CutPayload decoded;
    check(!pf_CutPayload::parse(allocationBytes, decoded),
          "an allocation payload is REFUSED by the cut decoder");
}

void testMalformedInputNeverThrows()
{
    static const char* const junk[] = {
        "",
        "   ",
        "null",
        "[]",
        "{",
        "\"a string\"",
        "{\"schemaVersion\":\"pf.allocation.v2\",\"values\":[]}",
        "{\"schemaVersion\":\"pf.allocation.v1\"}",
        "{\"schemaVersion\":\"pf.allocation.v1\",\"values\":42}",
        "{\"schemaVersion\":\"pf.allocation.v1\",\"values\":[7]}",
        "{\"schemaVersion\":\"pf.cut.v1\",\"kind\":\"sideways_cut\",\"cut\":{}}",
        "{\"schemaVersion\":\"pf.cut.v1\",\"kind\":\"optimality_cut\"}",
        "{\"schemaVersion\":\"pf.cut.v1\",\"kind\":\"feasibility_cut\",\"cut\":{\"coeffs\":[9]}}"
    };

    for (const char* const text : junk)
    {
        pf_AllocationPayload allocation;
        pf_CutPayload cut;
        const pf_Status a = pf_AllocationPayload::parse(text, allocation);
        const pf_Status c = pf_CutPayload::parse(text, cut);
        // EACH DECODER REFUSES IT. A row that names a schema is wrong for the decoder of that schema, which is
        // the one that would let it through to the master's LP; "at least one of the two refused" would be
        // satisfied by the OTHER decoder's refusal of a schema that is not its own.
        const std::string row(text);
        if (row.find("pf.allocation") != std::string::npos)
        {
            check(!a, "a malformed allocation row is refused by the allocation decoder, without throwing");
        }
        if (row.find("pf.cut") != std::string::npos)
        {
            check(!c, "a malformed cut row is refused by the cut decoder, without throwing");
        }
        check(!a && !c, "malformed input is refused by both decoders without throwing");
    }
    check(true, "no malformed input threw");
}

void testValidationRejectsWhatParsingAccepts()
{
    // An allocation that pins nothing PARSES -- it is well-formed JSON of the
    // right shape -- but must not travel: the child would solve its own
    // relaxation and answer with a cut that constrains nothing, which is a
    // silently wasted round rather than a visible fault.
    pf_AllocationPayload empty;
    pf_AllocationPayload decodedEmpty;
    check(static_cast<bool>(pf_AllocationPayload::parse(empty.serialize(), decodedEmpty)),
          "an allocation with no values PARSES");
    check(!pf_ValidateAllocation(decodedEmpty),
          "an allocation with no values FAILS VALIDATION");

    // An optimality cut with no recourse cost parses, and would silently
    // understate the master's upper bound and let it declare convergence early.
    pf_CutPayload noRecourse = makeOptimalityCut();
    noRecourse.hasRecourseCost = false;
    pf_CutPayload decodedNoRecourse;
    check(static_cast<bool>(pf_CutPayload::parse(noRecourse.serialize(), decodedNoRecourse)),
          "an optimality cut without a recourse cost PARSES");
    check(!decodedNoRecourse.hasRecourseCost,
          "the decoder reports the recourse cost as ABSENT rather than defaulting it to zero");
    check(!pf_ValidateCut(decodedNoRecourse),
          "an optimality cut without a recourse cost FAILS VALIDATION");

    // An unknown sense parses into the struct and must not become an LP row.
    pf_CutPayload badSense = makeOptimalityCut();
    badSense.cut.sense = "==";
    check(!pf_ValidateCut(badSense), "a cut with an unknown sense FAILS VALIDATION");

    // A row with no coefficients is not a constraint.
    pf_CutPayload noCoeffs = makeOptimalityCut();
    noCoeffs.cut.coeffs.clear();
    check(!pf_ValidateCut(noCoeffs), "a cut with no coefficients FAILS VALIDATION");

    // An unnamed coefficient cannot be resolved to a master column.
    pf_CutPayload unnamed = makeOptimalityCut();
    unnamed.cut.coeffs[0].name.clear();
    check(!pf_ValidateCut(unnamed), "a cut with an unnamed coefficient FAILS VALIDATION");

    pf_AllocationPayload unnamedValue = makeAllocation();
    unnamedValue.values[1].name.clear();
    check(!pf_ValidateAllocation(unnamedValue),
          "an allocation with an unnamed value FAILS VALIDATION");
}

} // namespace

int main()
{
    testAllocationRoundTrip();
    testAllocationThetaBoundIsOptionalAndByteStable();
    testAllocationLookup();
    testCutRoundTrip();
    testFeasibilityCutNeedsNoRecourseCost();
    testNoCutIsAValidAnswer();
    testCutDecodedAsAllocationIsRejected();
    testAllocationDecodedAsCutIsRejected();
    testMalformedInputNeverThrows();
    testValidationRejectsWhatParsingAccepts();

    if (g_Failures != 0)
    {
        std::printf("pf_ResourceEnvelope_Types tests FAILED (%d)\n", g_Failures);
        return EXIT_FAILURE;
    }
    std::printf("pf_ResourceEnvelope_Types tests passed\n");
    return EXIT_SUCCESS;
}
