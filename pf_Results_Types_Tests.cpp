//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

// DDS-free unit tests for the results envelope. The envelope is decoded inside
// a DDS listener callback, so the properties that matter most here are that a
// round trip preserves every field and that malformed input produces a failed
// pf_Status rather than an exception.

#include "pf_RelativeGap.h"
#include "pf_Results_Types.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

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

pf_ResultsEnvelope makeSample()
{
    pf_ResultsEnvelope envelope;
    envelope.correlationId = "pf_002_contention@r1.a5e8d9ae20d2-1012.1";
    envelope.overallProblemId = 2153874259568492197ULL;
    envelope.scope = "overall";
    envelope.isFinal = true;
    envelope.status = pf_SolveStatus::Optimal;
    envelope.objectiveValue = 5.33;
    envelope.bestBound = 5.33;
    envelope.gap = 0.0;
    envelope.wallSeconds = 12.5;
    envelope.rounds = 5U;
    envelope.primalValues.push_back({ "PATH_L@0", 1.48 });
    envelope.primalValues.push_back({ "PATH_L@1", 1.18 });
    envelope.primalValues.push_back({ "PATH_L@2", 1.49 });
    envelope.producerServiceId = 1038ULL;
    return envelope;
}

void testRoundTrip()
{
    const pf_ResultsEnvelope original = makeSample();
    pf_ResultsEnvelope decoded;
    const pf_Status parsed = pf_ResultsEnvelope::parse(original.serialize(), decoded);
    check(static_cast<bool>(parsed), "a well-formed envelope parses");
    check(decoded.correlationId == original.correlationId, "correlationId survives a round trip");
    check(decoded.overallProblemId == original.overallProblemId, "overallProblemId survives");
    check(decoded.scope == original.scope, "scope survives");
    check(decoded.isFinal == original.isFinal, "isFinal survives");
    check(decoded.status == pf_SolveStatus::Optimal, "status survives");
    check(nearly(decoded.objectiveValue, 5.33), "objectiveValue survives");
    check(nearly(decoded.bestBound, 5.33), "bestBound survives");
    check(nearly(decoded.wallSeconds, 12.5), "wallSeconds survives");
    check(decoded.rounds == 5U, "rounds survives");
    check(decoded.primalValues.size() == 3U, "every primal value survives");
    check(decoded.primalValues[0].name == "PATH_L@0", "primal names survive MPS mangling");
    check(nearly(decoded.primalValues[2].value, 1.49), "primal values survive");
    check(decoded.producerServiceId == 1038ULL, "producerServiceId survives");
    check(!decoded.degraded(), "an undegraded solve reports no degraded blocks");
}

void testDegradationSurvives()
{
    pf_ResultsEnvelope envelope = makeSample();
    pf_ResultsDegradation degradation;
    degradation.blockId = 2;
    degradation.subproblemServiceId = 10048ULL;
    degradation.reason = "reply_timeout";
    envelope.degradedBlocks.push_back(degradation);
    envelope.diagnostics.push_back("block 2 was priced locally (degraded)");

    pf_ResultsEnvelope decoded;
    const pf_Status parsed = pf_ResultsEnvelope::parse(envelope.serialize(), decoded);
    check(static_cast<bool>(parsed), "an envelope carrying degradation parses");
    check(decoded.degraded(), "degradation is visible after a round trip");
    check(decoded.degradedBlocks.size() == 1U, "one degraded block survives");
    check(decoded.degradedBlocks[0].blockId == 2, "the degraded block ID survives");
    check(decoded.degradedBlocks[0].subproblemServiceId == 10048ULL,
        "the degraded subproblem service ID survives");
    check(decoded.degradedBlocks[0].reason == "reply_timeout", "the degradation reason survives");
    check(decoded.diagnostics.size() == 1U, "diagnostics survive");
}

// `host` on a degradedBlocks entry -- written
// only when the master filled it (a lost or absent child), read back as written,
// absent from an entry that carries none and empty after a round trip of one.
void testDegradationHostSurvives()
{
    pf_ResultsEnvelope envelope = makeSample();
    pf_ResultsDegradation lost;
    lost.blockId = 2;
    lost.subproblemServiceId = 10058ULL;
    lost.reason = "peer_lost";
    lost.host = "HostB";
    pf_ResultsDegradation silent;
    silent.blockId = 0;
    silent.subproblemServiceId = 10048ULL;
    silent.reason = "reply_timeout";
    envelope.degradedBlocks.push_back(lost);
    envelope.degradedBlocks.push_back(silent);

    const std::string serialized = envelope.serialize();
    std::size_t hosts = 0U;
    for (std::size_t at = serialized.find("\"host\""); at != std::string::npos;
         at = serialized.find("\"host\"", at + 1U))
    {
        ++hosts;
    }
    check(hosts == 1U, "exactly the lost child's entry writes host; the silent child's writes none");

    pf_ResultsEnvelope decoded;
    const pf_Status parsed = pf_ResultsEnvelope::parse(serialized, decoded);
    check(static_cast<bool>(parsed), "an envelope carrying a host parses");
    check(decoded.degradedBlocks.size() == 2U, "both degraded entries survive");
    check(decoded.degradedBlocks.size() == 2U && decoded.degradedBlocks[0].host == "HostB",
        "the lost child's host survives a round trip");
    check(decoded.degradedBlocks.size() == 2U && decoded.degradedBlocks[0].reason == "peer_lost",
        "the lost child's reason survives beside it");
    check(decoded.degradedBlocks.size() == 2U && decoded.degradedBlocks[1].host.empty(),
        "an entry written without host reads empty");
}

void testStatusVocabulary()
{
    const pf_SolveStatus every[] = {
        pf_SolveStatus::Unknown, pf_SolveStatus::Optimal, pf_SolveStatus::Feasible,
        pf_SolveStatus::Infeasible, pf_SolveStatus::Unbounded, pf_SolveStatus::TimeLimit,
        pf_SolveStatus::IterationLimit, pf_SolveStatus::Halted, pf_SolveStatus::Error
    };
    for (const pf_SolveStatus status : every)
    {
        check(pf_SolveStatusFromString(pf_SolveStatusToString(status)) == status,
            "every status round-trips through its string form");
    }
    check(pf_SolveStatusFromString("not_a_status") == pf_SolveStatus::Unknown,
        "an unrecognized status decodes as Unknown rather than failing");
}

void testMalformedInputNeverThrows()
{
    const char* const malformed[] = {
        "",
        "{",
        "not json at all",
        "[1,2,3]",                       // valid JSON, wrong shape
        "\"a string\"",
        "{\"status\": 12345}",           // wrong type for a known field
        "{\"primalValues\": \"nope\"}",  // wrong container type
        "{\"primalValues\": [1, 2, 3]}"  // array of non-objects
    };
    for (const char* const payload : malformed)
    {
        pf_ResultsEnvelope decoded;
        const pf_Status parsed = pf_ResultsEnvelope::parse(payload, decoded);
        // Either a clean failure or a defaulted decode is acceptable; a throw
        // or a crash is not, and this loop is what proves it.
        if (parsed)
        {
            check(decoded.primalValues.empty(),
                "a malformed payload never yields fabricated primal values");
        }
    }
    check(true, "malformed payloads are handled without an exception");
}

void testNonFiniteValuesDoNotBreakSerialization()
{
    pf_ResultsEnvelope envelope = makeSample();
    envelope.bestBound = -1.0 / 0.0;                 // an unsolved lower bound
    envelope.objectiveValue = 1.0 / 0.0;
    const std::string payload = envelope.serialize();
    check(!payload.empty(), "an envelope with infinite bounds still serializes");

    pf_ResultsEnvelope decoded;
    const pf_Status parsed = pf_ResultsEnvelope::parse(payload, decoded);
    check(static_cast<bool>(parsed), "an envelope with infinite bounds parses back");
    check(nearly(decoded.bestBound, 0.0), "a non-finite bound is published as zero");
    check(nearly(decoded.objectiveValue, 0.0), "a non-finite objective is published as zero");
}

//--------------------------------------------------------------------------
// The additive per-node provenance fields.
//
// ABSENT means "not observed", never "clean". That is the contract
// pf_Results_Types.h states verbatim, and it is asserted here in BOTH
// directions, which is the only way it can be: that a set field survives, and
// that an unset one produces no key rather than an empty string.
//
// No producer sets these yet. What is under test is the CONTRACT -- the shape
// both tracks will serialize -- and the byte stability that makes landing it
// early safe.
//--------------------------------------------------------------------------

pf_ResultsNodeProvenance makeNode(const char* path)
{
    pf_ResultsNodeProvenance node;
    node.nodePath = path;
    node.paradigm = "price_directed";
    node.status = pf_SolveStatus::Optimal;
    return node;
}

void testNodeProvenanceAdditiveFieldsRoundTrip()
{
    pf_ResultsEnvelope envelope = makeSample();
    pf_ResultsNodeProvenance observed = makeNode("subproblem:10048");
    observed.engine = "symphony";
    observed.terminationStatus = "TM_OPTIMAL_SOLUTION_FOUND";
    observed.proofStatus = "proved";
    envelope.perNode.push_back(observed);

    pf_ResultsEnvelope decoded;
    const pf_Status parsed = pf_ResultsEnvelope::parse(envelope.serialize(), decoded);
    check(static_cast<bool>(parsed), "an envelope carrying node provenance parses");
    check(decoded.perNode.size() == 1U, "the perNode entry survives");
    if (decoded.perNode.size() != 1U) return;
    check(decoded.perNode[0].nodePath == "subproblem:10048", "nodePath survives");
    check(decoded.perNode[0].engine == "symphony", "engine survives a round trip");
    check(decoded.perNode[0].terminationStatus == "TM_OPTIMAL_SOLUTION_FOUND",
        "terminationStatus survives a round trip");
    check(decoded.perNode[0].proofStatus == "proved", "proofStatus survives a round trip");

    // Serializing the decoded envelope reproduces the same bytes: the fields
    // are carried, not re-derived.
    check(decoded.serialize() == envelope.serialize(),
        "an envelope with the new fields serializes identically after a round trip");
}

void testNodeProvenanceAbsenceIsNotCleanliness()
{
    // An entry that observed none of the three carries NONE of the three keys.
    // An empty string would be a claim; absence is the only honest encoding of
    // "not observed", and it is also what keeps an envelope produced by this
    // build byte-identical to the one it produced before the fields existed.
    pf_ResultsEnvelope envelope = makeSample();
    envelope.perNode.push_back(makeNode("overall"));
    const std::string payload = envelope.serialize();

    check(payload.find("\"engine\"") == std::string::npos,
        "an unset engine emits no key at all");
    check(payload.find("\"terminationStatus\"") == std::string::npos,
        "an unset terminationStatus emits no key at all");
    check(payload.find("\"proofStatus\"") == std::string::npos,
        "an unset proofStatus emits no key at all");

    pf_ResultsEnvelope decoded;
    const pf_Status parsed = pf_ResultsEnvelope::parse(payload, decoded);
    check(static_cast<bool>(parsed), "an envelope without the new fields parses");
    check(decoded.perNode.size() == 1U, "the perNode entry still survives");
    if (decoded.perNode.size() != 1U) return;
    check(decoded.perNode[0].engine.empty(), "an absent engine decodes to empty, not a value");
    check(decoded.perNode[0].terminationStatus.empty(),
        "an absent terminationStatus decodes to empty");
    check(decoded.perNode[0].proofStatus.empty(), "an absent proofStatus decodes to empty");
    check(decoded.serialize() == payload,
        "an envelope observing none of the new fields is byte-stable across a round trip");

    // And the whole-envelope baseline: a flat price envelope with no perNode
    // array at all round-trips unchanged.
    const pf_ResultsEnvelope flat = makeSample();
    const std::string flatPayload = flat.serialize();
    check(flatPayload.find("\"perNode\"") == std::string::npos,
        "an envelope with no per-node provenance still carries no perNode key");
    pf_ResultsEnvelope flatDecoded;
    check(static_cast<bool>(pf_ResultsEnvelope::parse(flatPayload, flatDecoded)),
        "the flat envelope parses");
    check(flatDecoded.serialize() == flatPayload, "the flat envelope is byte-stable");
}

void testProofStatusVocabularyIsClosed()
{
    // proofStatus is a closed vocabulary decoded on a DDS listener thread. A
    // word this build does not recognize is never propagated -- an unknown
    // token would reach a reader that compares it against the three it knows --
    // and it is not a proof: it decodes as unproven, so the answer's word cannot
    // read proven over it.
    const char* const accepted[] = { "proved", "unproven", "not_applicable" };
    for (const char* const value : accepted)
    {
        pf_ResultsEnvelope envelope = makeSample();
        pf_ResultsNodeProvenance node = makeNode("overall");
        node.proofStatus = value;
        envelope.perNode.push_back(node);

        pf_ResultsEnvelope decoded;
        check(static_cast<bool>(pf_ResultsEnvelope::parse(envelope.serialize(), decoded)),
            "an envelope with a known proofStatus parses");
        check(decoded.perNode.size() == 1U && decoded.perNode[0].proofStatus == value,
            "every member of the proofStatus vocabulary round-trips");
    }

    {
        pf_ResultsEnvelope envelope = makeSample();
        pf_ResultsNodeProvenance node = makeNode("overall");
        node.proofStatus = "probably_proved";
        envelope.perNode.push_back(node);

        pf_ResultsEnvelope decoded;
        check(static_cast<bool>(pf_ResultsEnvelope::parse(envelope.serialize(), decoded)),
            "an envelope with an unknown proofStatus still parses");
        check(decoded.perNode.size() == 1U && decoded.perNode[0].proofStatus == "unproven",
            "an unrecognized proofStatus decodes as unproven -- never as itself, never as a proof");
    }
}

//---------------------------------------------------------------------------
// provenance.localBlocks.
//---------------------------------------------------------------------------

pf_ResultsLocalBlock makeLocalBlock(int blockId, const char* engine, int rounds)
{
    pf_ResultsLocalBlock block;
    block.blockId = blockId;
    block.subproblemServiceId = static_cast<std::uint64_t>(10058 + blockId);
    block.engine = engine;
    block.rounds = rounds;
    return block;
}

void testLocalBlocksRoundTrip()
{
    pf_ResultsEnvelope envelope = makeSample();
    envelope.localBlocks.push_back(makeLocalBlock(0, "highs", 3));
    envelope.localBlocks.push_back(makeLocalBlock(1, "cbc", 3));

    const std::string payload = envelope.serialize();
    check(payload.find("\"localBlocks\"") != std::string::npos,
        "an envelope with a local block carries the localBlocks key");

    pf_ResultsEnvelope decoded;
    const pf_Status parsed = pf_ResultsEnvelope::parse(payload, decoded);
    check(static_cast<bool>(parsed), "an envelope carrying localBlocks parses");
    check(decoded.localBlocks.size() == 2U, "both local-block records survive");
    if (decoded.localBlocks.size() != 2U) return;

    check(decoded.localBlocks[0].blockId == 0, "blockId survives");
    check(decoded.localBlocks[0].subproblemServiceId == 10058ULL,
        "subproblemServiceId survives");
    check(decoded.localBlocks[0].engine == "highs", "engine survives");
    check(decoded.localBlocks[0].rounds == 3, "rounds survives");
    check(decoded.localBlocks[1].engine == "cbc", "the second record's engine survives");

    check(decoded.serialize() == payload,
        "an envelope with localBlocks serializes identically after a round trip");

    // provenance.pricing is UNTOUCHED by locality. A local block is priced by
    // the model that owns it, which is exactly what "distributed" claims; the
    // provenance question locality raises is answered by localBlocks and not by
    // overloading a field that already means something else.
    check(decoded.pricingDistributed(),
        "a clean local run is still provenance.pricing = distributed");
    check(std::string(decoded.pricingProvenance()) == "distributed",
        "the wire spelling of pricing is unchanged by a local block");
}

void testLocalBlocksAbsentOnAnAllRemoteRun()
{
    // THE BYTE-STABILITY ASSERTION THIS FIELD LANDED ON. A run that designated
    // no local block must serialize to what it serialized before localBlocks
    // existed -- the same rule paradigm and perNode landed on, and the reason
    // the key is conditional rather than an always-present empty array.
    const pf_ResultsEnvelope remote = makeSample();
    const std::string payload = remote.serialize();

    check(payload.find("\"localBlocks\"") == std::string::npos,
        "an all-remote envelope carries no localBlocks key at all");

    pf_ResultsEnvelope decoded;
    check(static_cast<bool>(pf_ResultsEnvelope::parse(payload, decoded)),
        "the all-remote envelope parses");
    check(decoded.localBlocks.empty(),
        "an absent localBlocks decodes to an empty list, not to a record");
    check(decoded.serialize() == payload, "the all-remote envelope is byte-stable");

    // And a payload written by an EARLIER build -- one that could not have a
    // local block at all -- decodes the same way rather than failing. It
    // carries its scope and its three numbers, as every build's writer has
    // (a payload without them is refused: pf_ResultsRules_Tests).
    pf_ResultsEnvelope older;
    const std::string legacy =
        "{\"schemaVersion\":\"pf.results_envelope.v1\",\"scope\":\"overall\",\"status\":\"optimal\","
        "\"objectiveValue\":5.33,\"bestBound\":5.33,\"gap\":0,"
        "\"provenance\":{\"pricing\":\"distributed\",\"substitutedBlocks\":[]}}";
    check(static_cast<bool>(pf_ResultsEnvelope::parse(legacy, older)),
        "an envelope from a build with no local placement still parses");
    check(older.localBlocks.empty(), "it decodes to no local blocks");
}

void testLocalBlocksOnNodeProvenance()
{
    // A MID reports ITS OWN. Same conditional rule inside a perNode entry: an
    // entry for a node that designated no local block writes the entry it wrote
    // before this field existed.
    pf_ResultsEnvelope envelope = makeSample();
    pf_ResultsNodeProvenance mid = makeNode("subproblem:10077");
    mid.localBlocks.push_back(makeLocalBlock(1, "clp", 2));
    envelope.perNode.push_back(mid);
    envelope.perNode.push_back(makeNode("subproblem:10048"));

    const std::string payload = envelope.serialize();
    pf_ResultsEnvelope decoded;
    check(static_cast<bool>(pf_ResultsEnvelope::parse(payload, decoded)),
        "an envelope whose node provenance carries localBlocks parses");
    check(decoded.perNode.size() == 2U, "both node entries survive");
    if (decoded.perNode.size() != 2U) return;

    check(decoded.perNode[0].localBlocks.size() == 1U,
        "the mid's own local block survives on its entry");
    check(decoded.perNode[0].localBlocks.size() == 1U
            && decoded.perNode[0].localBlocks[0].engine == "clp",
        "the mid's local-block engine survives");
    check(decoded.perNode[1].localBlocks.empty(),
        "a node that designated no local block decodes to none");
    check(decoded.serialize() == payload,
        "a node entry carrying localBlocks is byte-stable across a round trip");

    // The second entry proves the conditional half: exactly one localBlocks key
    // exists in the document, and it belongs to the node that has one.
    std::size_t occurrences = 0U;
    for (std::string::size_type at = payload.find("\"localBlocks\"");
         at != std::string::npos;
         at = payload.find("\"localBlocks\"", at + 1U))
    {
        ++occurrences;
    }
    check(occurrences == 1U,
        "only the node that priced a block locally carries the key");
}

void testSummaryTextCountsLocalBlocks()
{
    const pf_ResultsEnvelope remote = makeSample();
    check(remote.toSummaryText().find("localBlocks=0") != std::string::npos,
        "the operator summary says localBlocks=0 for an all-remote run");

    pf_ResultsEnvelope mixed = makeSample();
    mixed.localBlocks.push_back(makeLocalBlock(0, "highs", 3));
    check(mixed.toSummaryText().find("localBlocks=1") != std::string::npos,
        "the operator summary counts the local blocks");
}

// The envelope's relative gap, through its one definition.
// A ZERO incumbent is a legal objective, not a missing one: with a bound of -5
// the search has not closed, and a gap of 0.0 says it has. The control, 10 over
// 8, is 0.2 under any definition that divides by the incumbent.
void testRelativeGapWithAZeroIncumbent()
{
    std::printf("  gap(0, -5) = %.12g; gap(10, 8) = %.12g; gap(0, -1) = %.12g\n",
                pf_RelativeGap(0.0, -5.0, true, true), pf_RelativeGap(10.0, 8.0, true, true),
                pf_RelativeGap(0.0, -1.0, true, true));
    check(nearly(pf_RelativeGap(10.0, 8.0, true, true), 0.2),
          "gap: incumbent 10, bound 8 is 0.2 (the control)");
    check(nearly(pf_RelativeGap(0.0, -5.0, true, true), 5.0),
          "gap: incumbent 0, bound -5 is NOT closed (5.0, |UB - LB| over max(1, |UB|))");
    check(nearly(pf_RelativeGap(0.0, -1.0, true, true), 1.0),
          "gap: incumbent 0, bound -1 (B-013's own example) is 1.0");
    check(nearly(pf_RelativeGap(0.0, 0.0, true, true), 0.0),
          "gap: incumbent 0, bound 0 is closed");
    check(nearly(pf_RelativeGap(0.0, -5.0, false, true), 0.0),
          "gap: no incumbent is 0.0 (TIDY-1's rule)");
    check(nearly(pf_RelativeGap(0.0, -5.0, true, false), 0.0),
          "gap: no bound is 0.0 (TIDY-1's rule)");
}

// The emitted order of a service-error list: scope, then code,
// ties in arrival order. d3-state-infeasible-mid's two leaves (20038, 20048)
// reach the application in either order; both arrivals must emit one list.
pf_ResultsServiceError serviceErrorFor(
    const char* scope, const char* code, std::uint64_t origin, const char* detail)
{
    pf_ResultsServiceError error;
    error.scope = scope;
    error.code = code;
    error.originServiceId = origin;
    error.detail = detail;
    return error;
}

void testServiceErrorsSortStably()
{
    std::vector<pf_ResultsServiceError> first;
    first.push_back(serviceErrorFor("subproblem:20038", "solver.invalid_result", 20038U, "leaf"));
    first.push_back(serviceErrorFor("subproblem:20048", "solver.invalid_result", 20048U, "leaf"));
    first.push_back(serviceErrorFor("subproblem:1048/subproblem:20038", "solver.subproblem_substituted", 20038U, "relay"));
    first.push_back(serviceErrorFor("subproblem:1048/subproblem:20038", "solver.invalid_result", 20038U, "relay"));
    first.push_back(serviceErrorFor("subproblem:20038", "solver.invalid_result", 20038U, "republished"));

    std::vector<pf_ResultsServiceError> swapped;
    swapped.push_back(first[1]);
    swapped.push_back(first[0]);
    swapped.push_back(first[3]);
    swapped.push_back(first[2]);
    swapped.push_back(first[4]);

    pf_SortServiceErrors(first);
    pf_SortServiceErrors(swapped);

    check(first.size() == 5U && swapped.size() == 5U, "sort: nothing is added or dropped");
    bool same = true;
    for (std::size_t index = 0U; index < first.size(); ++index)
    {
        same = same && first[index].scope == swapped[index].scope
            && first[index].code == swapped[index].code
            && first[index].detail == swapped[index].detail;
    }
    check(same, "sort: two arrival orders of the same records emit one list");
    check(first[0].scope == "subproblem:1048/subproblem:20038"
          && first[0].code == "solver.invalid_result"
          && first[1].code == "solver.subproblem_substituted",
          "sort: scope first, then code");
    check(first[2].scope == "subproblem:20038" && first[2].detail == "leaf"
          && first[3].scope == "subproblem:20038" && first[3].detail == "republished",
          "sort: equal (scope, code) keep their arrival order");
    check(first[4].scope == "subproblem:20048", "sort: the last scope is last");
    std::vector<pf_ResultsServiceError> empty;
    pf_SortServiceErrors(empty);
    check(empty.empty(), "sort: an empty list stays empty");
}

} // namespace

int main()
{
    testRoundTrip();
    testDegradationSurvives();
    testDegradationHostSurvives();
    testStatusVocabulary();
    testMalformedInputNeverThrows();
    testNonFiniteValuesDoNotBreakSerialization();
    testNodeProvenanceAdditiveFieldsRoundTrip();
    testNodeProvenanceAbsenceIsNotCleanliness();
    testProofStatusVocabularyIsClosed();
    testLocalBlocksRoundTrip();
    testLocalBlocksAbsentOnAnAllRemoteRun();
    testLocalBlocksOnNodeProvenance();
    testSummaryTextCountsLocalBlocks();
    testRelativeGapWithAZeroIncumbent();
    testServiceErrorsSortStably();

    if (g_Failures != 0)
    {
        std::printf("pf_Results_Types tests FAILED (%d)\n", g_Failures);
        return EXIT_FAILURE;
    }
    std::printf("pf_Results_Types tests passed\n");
    return EXIT_SUCCESS;
}
