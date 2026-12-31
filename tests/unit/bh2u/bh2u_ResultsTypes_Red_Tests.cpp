//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// The substitution sentinels across a round trip.
//
// pf_ResultsSubstitution carries "-1 means not set" sentinels in signed
// fields (blockId, firstRound, and the reversible-skip fields beside them).
// They are encoded as signed integers and decoded in pf_Results_Types.cpp
// through signedOr(), which keeps a negative value. An unsigned reader would
// refuse a negative integer and decode -1 as 0 -- a real block id and a real
// round -- so a substitution whose block and round were never determined
// would read as "block 0 is substituted, first at round 0". Both -1 defaults
// are reachable at run time: blockForChildService() answers -1 for a service
// missing from the block snapshot, and a substitution relayed from a mid
// (publishOverallResults() in pf_RmpService_Solver_Manager.cpp) leaves
// firstRound unset.
//
// WHAT THIS FILE CHECKS: a substitution left at its defaults, and the
// reversible-skip sentinel, survive a round trip; genuine values still round
// trip; and block 0 stays distinguishable from the sentinel. Every check
// passes on today's code.

#include "pf_Results_Types.h"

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

pf_ResultsEnvelope withOneSubstitution(const pf_ResultsSubstitution& block)
{
    pf_ResultsEnvelope envelope;
    envelope.correlationId = "bh2u-ao-019";
    envelope.status = pf_SolveStatus::Feasible;
    envelope.substitutedBlocks.push_back(block);
    return envelope;
}

//---------------------------------------------------------------------------
// A substitution left at its documented defaults must decode as it is
// encoded. The record is the provenance ruling P3 exists to keep honest.
//---------------------------------------------------------------------------
void testUnattributedSubstitutionKeepsItsSentinels()
{
    pf_ResultsSubstitution block;                 // blockId == -1, firstRound == -1
    block.subproblemServiceId = 10048U;
    block.cause = "reply_timeout";
    block.policy = "abort";

    const std::string wire = withOneSubstitution(block).serialize();

    pf_ResultsEnvelope decoded;
    const pf_Status parsed = pf_ResultsEnvelope::parse(wire, decoded);
    check(static_cast<bool>(parsed), "the envelope round-trips");
    check(decoded.substitutedBlocks.size() == 1U,
          "the substitution record survives the round trip");
    if (decoded.substitutedBlocks.empty()) return;

    const pf_ResultsSubstitution& back = decoded.substitutedBlocks[0];
    std::cout << "      encoded blockId=-1 firstRound=-1; decoded blockId="
              << back.blockId << " firstRound=" << back.firstRound << "\n";
    std::cout << "      wire form: " << wire.substr(0, 400) << "\n";

    check(back.blockId == -1,
          "a substitution whose block was never determined decodes as "
          "blockId -1, NOT as block 0");
    check(back.firstRound == -1,
          "a substitution whose round was never determined decodes as "
          "firstRound -1, NOT as round 0");
}

//---------------------------------------------------------------------------
// The same for the reversible-skip sentinel documented beside them, so a
// decoder that kept only two of the three signed fields is caught.
//---------------------------------------------------------------------------
void testGenuineValuesStillRoundTrip()
{
    pf_ResultsSubstitution block;
    block.blockId = 3;
    block.firstRound = 7;
    block.subproblemServiceId = 10048U;
    block.cause = "paused";
    block.policy = "substitute";
    block.roundsSkipped = 2;

    const std::string wire = withOneSubstitution(block).serialize();

    pf_ResultsEnvelope decoded;
    check(static_cast<bool>(pf_ResultsEnvelope::parse(wire, decoded)),
          "control: an attributed substitution round-trips");
    if (decoded.substitutedBlocks.empty()) return;

    const pf_ResultsSubstitution& back = decoded.substitutedBlocks[0];
    check(back.blockId == 3, "control: a genuine blockId 3 decodes as 3");
    check(back.firstRound == 7, "control: a genuine firstRound 7 decodes as 7");
    check(back.roundsSkipped == 2, "control: roundsSkipped 2 decodes as 2");
    check(back.cause == "paused", "control: the cause survives");
}

//---------------------------------------------------------------------------
// Block 0 is a REAL block id. Pinning it proves the two cases above are about
// a lost sentinel and not about a decoder that mangles small integers.
//---------------------------------------------------------------------------
void testBlockZeroIsStillDistinguishable()
{
    pf_ResultsSubstitution block;
    block.blockId = 0;
    block.firstRound = 0;
    block.cause = "reply_timeout";

    const std::string wire = withOneSubstitution(block).serialize();
    pf_ResultsEnvelope decoded;
    check(static_cast<bool>(pf_ResultsEnvelope::parse(wire, decoded)),
          "control: a genuine block-0 substitution round-trips");
    if (decoded.substitutedBlocks.empty()) return;
    check(decoded.substitutedBlocks[0].blockId == 0,
          "control: a genuine block 0 decodes as 0 -- which is precisely why it "
          "must not also be what -1 decodes to");
}

} // namespace

int main()
{
    std::cout << "bh2u_ResultsTypes_Red test: the substitution sentinels survive "
                 "a round trip, so -1 stays -1\n";

    testUnattributedSubstitutionKeepsItsSentinels();
    testGenuineValuesStillRoundTrip();
    testBlockZeroIsStillDistinguishable();

    std::cout << g_Checks << " checks, " << g_Failures << " failures\n";
    if (g_Failures != 0)
    {
        std::cout << "bh2u_ResultsTypes_Red: RED (the finding reproduces)\n";
        return 1;
    }
    std::cout << "bh2u_ResultsTypes_Red: GREEN (the finding does not reproduce)\n";
    return 0;
}
