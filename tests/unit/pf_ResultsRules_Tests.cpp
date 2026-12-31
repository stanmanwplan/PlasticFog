//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_ResultsRules_Tests.cpp -- RULES OF A RESULTS ENVELOPE ON ITS WAY TO THE APPLICATION, each held on the gateway's
// and the envelope's own functions: an envelope through applyPayloadCaps(), serialize(), parse() and the read-back
// of its markers, and what the application's rule then says of what arrived.
//
//   pf_ResultsRules_Tests cap_unproven       the payload cap keeps the word of a node that said unproven
//   pf_ResultsRules_Tests cap_bound_note     the payload cap keeps what a limit's bound stands on, or sends neither
//   pf_ResultsRules_Tests cap_absent_marker  the payload cap never sheds a marker: what does not fit with its markers is
//                                            published as the honest minimum
//   pf_ResultsRules_Tests parse_numbers      an envelope without its numbers is refused
//   pf_ResultsRules_Tests parse_scope        an envelope that names no scope is refused
//   pf_ResultsRules_Tests summary_absent     the one-line summary shows no number for a value the envelope marks absent
//   pf_ResultsRules_Tests cap_bound_reason   the payload cap keeps every note that qualifies the outcome it keeps
//   pf_ResultsRules_Tests parse_shed_unproven the decoder itself reads back the unproven nodes the cap shed
//   pf_ResultsRules_Tests parse_unknown_word  a node's proof word this build does not know is not a proof
//   pf_ResultsRules_Tests parse_nested_numbers a coordinate or a node's gap that is not a finite number is refused
//   pf_ResultsRules_Tests round_trip         every outcome the writer produces reads the same through every reader

#include "pf_Results_Gateway.h"
#include "pf_Results_Types.h"
#include "pf_Vocabulary.h"

#include <iostream>
#include <string>
#include <vector>

void pf_Results_ReadBackMarkers(pf_ResultsEnvelope& envelope);   // pf_Results_Gateway.cpp: the decoder's read-back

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

// The envelope as the application has it: capped, serialised, parsed, its markers read back.
pf_ResultsEnvelope through(pf_ResultsEnvelope envelope, std::size_t& before, std::size_t& after)
{
    before = envelope.serialize().size();
    pf_ResultsPublisher::applyPayloadCaps(envelope);
    const std::string wire = envelope.serialize();
    after = wire.size();
    pf_ResultsEnvelope back;
    (void)pf_ResultsEnvelope::parse(wire, back);
    pf_Results_ReadBackMarkers(back);
    return back;
}

const char* documentWordOf(const pf_ResultsEnvelope& envelope)
{
    return pf_DocumentProofStatusWord(envelope.status, true, false, envelope.anyNodeUnproven(), !envelope.contract.empty());
}

bool hasNoteContaining(const pf_ResultsEnvelope& envelope, const std::string& text)
{
    for (const std::string& note : envelope.diagnostics)
    {
        if (note.find(text) != std::string::npos) return true;
    }
    return false;
}

bool hasNoteStarting(const pf_ResultsEnvelope& envelope, const std::string& prefix)
{
    for (const std::string& note : envelope.diagnostics)
    {
        if (note.compare(0U, prefix.size(), prefix) == 0) return true;
    }
    return false;
}

void caseCapUnproven()
{
    for (int big = 0; big < 2; ++big)
    {
        pf_ResultsEnvelope envelope;
        envelope.correlationId = "c-1";
        envelope.status = pf_SolveStatus::Optimal;
        envelope.objectiveValue = 10.0;
        envelope.bestBound = 10.0;
        pf_ResultsNodeProvenance node;
        node.nodePath = "subproblem:7";
        node.paradigm = "price_directed";
        node.status = pf_SolveStatus::Feasible;
        node.proofStatus = "unproven";
        if (big == 1) node.nodePath += std::string(PF_RESULTS_MAX_PAYLOAD_BYTES + 512U, 'n');
        envelope.perNode.push_back(node);
        std::size_t before = 0U, after = 0U;
        const pf_ResultsEnvelope back = through(envelope, before, after);
        std::cout << "      " << (big ? "over the cap" : "under the cap") << ": " << before << " -> " << after << " bytes, nodes arrived "
                  << back.perNode.size() << ", unproven nodes shed " << back.unprovenNodesShed << ", document word " << documentWordOf(back) << "\n";
        check(after <= PF_RESULTS_MAX_PAYLOAD_BYTES, big ? "the envelope fits after the cap" : "the small envelope is untouched");
        check(std::string(documentWordOf(back)) == "unproven",
              big ? "an optimal answer whose unproven node's record was shed still reads unproven: the cap withdrew no doubt"
                  : "an optimal answer with a node that says unproven reads unproven (the control)");
    }
    {
        pf_ResultsEnvelope envelope;
        envelope.correlationId = "c-1";
        envelope.status = pf_SolveStatus::Optimal;
        envelope.objectiveValue = 10.0;
        envelope.bestBound = 10.0;
        pf_ResultsNodeProvenance node;
        node.nodePath = "subproblem:7" + std::string(PF_RESULTS_MAX_PAYLOAD_BYTES + 512U, 'n');
        node.paradigm = "price_directed";
        node.status = pf_SolveStatus::Optimal;
        node.proofStatus = "proved";
        envelope.perNode.push_back(node);
        std::size_t before = 0U, after = 0U;
        const pf_ResultsEnvelope back = through(envelope, before, after);
        check(back.unprovenNodesShed == 0U && std::string(documentWordOf(back)) == "proven",
              "an answer whose shed records all said proved still reads proven: the cap invented no doubt either");
    }
}

void caseCapBoundNote()
{
    const std::string boundNote = "window_bound: stop=window; kind=window; source=gathered_relaxation; valid_if=shipped_models";
    {
        pf_ResultsEnvelope envelope;
        envelope.correlationId = "c-2";
        envelope.status = pf_SolveStatus::TimeLimit;
        envelope.bestBound = 2.5;
        envelope.diagnostics.push_back(boundNote);
        envelope.diagnostics.push_back(std::string(PF_RESULTS_MAX_PAYLOAD_BYTES, 'd'));
        envelope.diagnostics.push_back(std::string(1024U, 'e'));
        std::size_t before = 0U, after = 0U;
        const pf_ResultsEnvelope back = through(envelope, before, after);
        std::cout << "      " << before << " -> " << after << " bytes, bestBound " << back.bestBound << ", diagnostics arrived "
                  << back.diagnostics.size() << "\n";
        check(after <= PF_RESULTS_MAX_PAYLOAD_BYTES, "the envelope fits after the cap");
        check(back.bestBound == 2.5 && hasNoteStarting(back, boundNote),
              "a limit's bound arrives with the note that says what it is valid under");
    }
    {
        // a bound note longer than the cap: the word, the bound and the note do not fit together, so none of them
        // is sent -- the honest minimum is: unknown, no bound, and the marker naming the cap and what is withheld
        pf_ResultsEnvelope envelope;
        envelope.correlationId = "c-2";
        envelope.status = pf_SolveStatus::TimeLimit;
        envelope.bestBound = 2.5;
        envelope.gap = 0.25;
        envelope.diagnostics.push_back("absent=objectiveValue");   // a limit with a bound and no incumbent
        envelope.diagnostics.push_back(boundNote + "; " + std::string(PF_RESULTS_MAX_PAYLOAD_BYTES, 'w'));
        std::size_t before = 0U, after = 0U;
        const pf_ResultsEnvelope back = through(envelope, before, after);
        std::cout << "      " << before << " -> " << after << " bytes, status " << pf_SolveStatusToString(back.status)
                  << ", bestBound " << back.bestBound << ", diagnostics arrived " << back.diagnostics.size() << "\n";
        check(after <= PF_RESULTS_MAX_PAYLOAD_BYTES, "the envelope that cannot carry its bound's note is still published: it fits");
        check(!hasNoteStarting(back, "window_bound:") && back.bestBound == 0.0 && back.gap == 0.0 && back.marksAbsent("bestBound")
                  && back.marksAbsent("gap"),
              "its bound is not sent without the note: bestBound and gap are absent, never an unconditional number");
        check(back.status == pf_SolveStatus::Unknown && back.marksAbsent("objectiveValue")
                  && hasNoteStarting(back, std::string(PF_WORD_UNKNOWN_BOUND) + "none"),
              "the word it is sent with is the honest minimum's: unknown, no objective, no bound");
        check(hasNoteStarting(back, std::string(PF_WORD_PAYLOAD_CAP) + " cap_bytes=" + std::to_string(PF_RESULTS_MAX_PAYLOAD_BYTES))
                  && hasNoteContaining(back, "withheld=status:time_limit,bestBound,gap,window_bound")
                  && hasNoteContaining(back, "why_unknown=payload_cap"),
              "and the marker names the cap and what was withheld: the status it had, the bound, the gap, the note");
        check(std::string(documentWordOf(back)) == "none", "the document's word for it is none: nothing is claimed");
    }
}

void caseCapAbsentMarker()
{
    // (a) the shape of the measured witness: a limit envelope whose fields the cap may not alter (here the scope) sit
    // two bytes under the cap, with the absent marker beside them. The marker is never shed to make it fit: the cap
    // turns to the honest minimum, which carries the marker too, and an envelope whose routing alone fills the cap
    // cannot be addressed and stays over it -- the publisher refuses it rather than send zeros without their marker.
    {
        pf_ResultsEnvelope envelope;
        envelope.correlationId = "c-3";
        envelope.status = pf_SolveStatus::TimeLimit;
        envelope.bestBound = 0.0;
        envelope.gap = 0.0;
        envelope.diagnostics.push_back("absent=bestBound,gap");
        pf_ResultsEnvelope bare = envelope;
        bare.diagnostics.clear();
        envelope.scope = std::string(PF_RESULTS_MAX_PAYLOAD_BYTES - bare.serialize().size() - 2U, 's');
        const std::size_t before = envelope.serialize().size();
        pf_ResultsPublisher::applyPayloadCaps(envelope);
        const std::size_t after = envelope.serialize().size();
        std::cout << "      " << before << " -> " << after << " bytes (cap " << PF_RESULTS_MAX_PAYLOAD_BYTES << "), diagnostics left "
                  << envelope.diagnostics.size() << "\n";
        check(envelope.marksAbsent("bestBound") && envelope.marksAbsent("gap"),
              "the absent marker is never shed to make an envelope fit: its zeros would arrive as measured values");
        check(after > PF_RESULTS_MAX_PAYLOAD_BYTES, "an envelope whose routing fields alone fill the cap stays over it, and the publisher refuses it");
    }
    // (b) the same overflow from a field that is not routing (the service errors): the marker still never leaves, and
    // the honest minimum is published -- unknown, no bound, the marker naming what is withheld -- rather than nothing.
    {
        pf_ResultsEnvelope envelope;
        envelope.correlationId = "c-3b";
        envelope.status = pf_SolveStatus::TimeLimit;
        envelope.bestBound = 0.0;
        envelope.gap = 0.0;
        envelope.objectiveValue = 7.0;
        envelope.diagnostics.push_back("absent=bestBound,gap");
        pf_ResultsServiceError record;
        record.originServiceId = 10058ULL;
        record.category = "transport";
        record.code = "transport.peer_lost";
        record.scope = "subproblem:10058";
        pf_ResultsEnvelope bare = envelope;
        bare.diagnostics.clear();
        bare.serviceErrors.push_back(record);
        const std::size_t oneRecord = bare.serialize().size();
        record.detail = std::string(PF_RESULTS_MAX_PAYLOAD_BYTES - oneRecord - 2U, 'x');
        envelope.serviceErrors.push_back(record);
        const std::size_t before = envelope.serialize().size();
        std::size_t through_before = 0U, after = 0U;
        const pf_ResultsEnvelope back = through(envelope, through_before, after);
        std::cout << "      " << before << " -> " << after << " bytes, status " << pf_SolveStatusToString(back.status)
                  << ", service errors arrived " << back.serviceErrors.size() << "\n";
        check(after <= PF_RESULTS_MAX_PAYLOAD_BYTES, "the envelope is published: it fits");
        check(back.marksAbsent("objectiveValue") && back.marksAbsent("bestBound") && back.marksAbsent("gap")
                  && back.bestBound == 0.0 && back.objectiveValue == 0.0,
              "every number it does not carry is marked absent: no zero arrives as a measured value");
        check(back.status == pf_SolveStatus::Unknown && hasNoteContaining(back, "why_unknown=payload_cap")
                  && hasNoteContaining(back, "withheld=status:time_limit,objectiveValue,serviceErrors:1"),
              "it is the honest minimum: unknown, and the marker names the status, the objective and the service errors withheld");
        check(back.correlationId == "c-3b" && back.scope == "overall", "its routing fields arrive as they were");
    }
}

void caseParseNumbers()
{
    pf_ResultsEnvelope out;
    check(!pf_ResultsEnvelope::parse("{\"status\":\"optimal\",\"scope\":\"overall\"}", out),
          "an optimal payload with no objective, bound or gap is refused, not read as a zero optimum");
    check(!pf_ResultsEnvelope::parse("{\"status\":\"optimal\",\"scope\":\"overall\",\"objectiveValue\":null,\"bestBound\":1,\"gap\":0}", out),
          "... and so is one whose objective is not a number");
    check(!pf_ResultsEnvelope::parse("{\"status\":\"optimal\",\"scope\":\"overall\",\"objectiveValue\":\"7\",\"bestBound\":1,\"gap\":0}", out),
          "... or is a number written as text");
    pf_ResultsEnvelope whole;
    whole.correlationId = "c-4";
    whole.status = pf_SolveStatus::Optimal;
    whole.objectiveValue = 7.0;
    whole.bestBound = 7.0;
    pf_ResultsEnvelope back;
    check(static_cast<bool>(pf_ResultsEnvelope::parse(whole.serialize(), back)) && back.objectiveValue == 7.0 && back.status == pf_SolveStatus::Optimal,
          "an envelope as the publisher serialises it parses (the control)");
}

void caseParseScope()
{
    pf_ResultsEnvelope out;
    check(!pf_ResultsEnvelope::parse("{\"status\":\"optimal\",\"objectiveValue\":7,\"bestBound\":7,\"gap\":0}", out),
          "a payload that names no scope is refused: it is not the campaign's overall answer by default");
    check(!pf_ResultsEnvelope::parse("{\"status\":\"optimal\",\"scope\":\"\",\"objectiveValue\":7,\"bestBound\":7,\"gap\":0}", out),
          "... nor is one whose scope is empty");
    check(static_cast<bool>(pf_ResultsEnvelope::parse("{\"status\":\"optimal\",\"scope\":\"node:m1\",\"objectiveValue\":7,\"bestBound\":7,\"gap\":0}", out))
              && out.scope == "node:m1",
          "a payload that names its scope parses, and keeps it");
}

// what the cap keeps of an outcome keeps the notes that qualify it: an unknown answer's bound and why it is unknown, the
// contract a proof is given under, an engine's fallback; ordinary notes are dropped and counted; a qualifying note too
// large to fit with its word sends the honest minimum instead
void caseCapBoundReason()
{
    const std::string ordinary(PF_RESULTS_MAX_PAYLOAD_BYTES, 'x');
    {
        pf_ResultsEnvelope envelope;
        envelope.correlationId = "c-5";
        envelope.status = pf_SolveStatus::Unknown;
        envelope.bestBound = 2.5;
        envelope.diagnostics = {"unknown_bound=2.5; source=phase2_round; why_unknown=bound_refutes",
                                "absent=objectiveValue,gap", ordinary};
        std::size_t before = 0U, after = 0U;
        const pf_ResultsEnvelope back = through(envelope, before, after);
        check(after <= PF_RESULTS_MAX_PAYLOAD_BYTES, "the unknown answer fits after the cap");
        check(back.status == pf_SolveStatus::Unknown && back.bestBound == 2.5
                  && hasNoteStarting(back, "unknown_bound=2.5; source=phase2_round; why_unknown=bound_refutes"),
              "an unknown answer's bound arrives with the note that says where it came from and why the answer is unknown");
        check(!hasNoteContaining(back, std::string(64U, 'x')), "the ordinary note is dropped");
    }
    {
        pf_ResultsEnvelope envelope;
        envelope.correlationId = "c-5";
        envelope.status = pf_SolveStatus::Optimal;
        envelope.objectiveValue = envelope.bestBound = 7.0;
        envelope.diagnostics = {"proof=proven_under_contract;contract=app1e-8;shipped_models", ordinary};
        std::size_t before = 0U, after = 0U;
        const pf_ResultsEnvelope back = through(envelope, before, after);
        check(after <= PF_RESULTS_MAX_PAYLOAD_BYTES && back.status == pf_SolveStatus::Optimal
                  && hasNoteStarting(back, "proof=proven_under_contract;contract=app1e-8;shipped_models"),
              "an optimum given under a contract arrives with the contract's note");
    }
    {
        pf_ResultsEnvelope envelope;
        envelope.correlationId = "c-5";
        envelope.status = pf_SolveStatus::TimeLimit;
        envelope.bestBound = 2.5;
        envelope.diagnostics = {"absent=objectiveValue", "engine_fallback=highs; asked=cuopt_pdlp", ordinary};
        std::size_t before = 0U, after = 0U;
        const pf_ResultsEnvelope back = through(envelope, before, after);
        check(after <= PF_RESULTS_MAX_PAYLOAD_BYTES && hasNoteStarting(back, "engine_fallback=highs; asked=cuopt_pdlp"),
              "a limit's answer arrives with the record of the engine it fell back to");
    }
    {
        pf_ResultsEnvelope envelope;
        envelope.correlationId = "c-5";
        envelope.status = pf_SolveStatus::Unknown;
        envelope.bestBound = 2.5;
        envelope.diagnostics = {"unknown_bound=2.5; source=phase2_round; why_unknown=bound_refutes; " + ordinary,
                                "absent=objectiveValue,gap"};
        std::size_t before = 0U, after = 0U;
        const pf_ResultsEnvelope back = through(envelope, before, after);
        check(after <= PF_RESULTS_MAX_PAYLOAD_BYTES && back.status == pf_SolveStatus::Unknown
                  && back.marksAbsent("objectiveValue") && back.marksAbsent("bestBound") && back.marksAbsent("gap")
                  && hasNoteStarting(back, PF_WORD_PAYLOAD_CAP),
              "a qualifying note too large to fit with its answer sends the honest minimum: unknown, no number, the cap named");
    }
}

// a direct client of the decoder learns what the cap shed: the per-node list gone, `nodesUnproven=1` among the notes --
// the answer reads unproven, as through the gateway; a clean envelope still reads proven
void caseParseShedUnproven()
{
    const std::string shed = "{\"status\":\"optimal\",\"scope\":\"overall\",\"objectiveValue\":4,\"bestBound\":4,\"gap\":0,"
                             "\"diagnostics\":[\"1 diagnostic(s) dropped to bound the results payload\",\"nodesUnproven=1\","
                             "\"substitutionsTruncated=2\"]}";
    pf_ResultsEnvelope out;
    const bool parsed = static_cast<bool>(pf_ResultsEnvelope::parse(shed, out));
    check(parsed && out.unprovenNodesShed == 1U && out.substitutionsTruncated == 2U && out.anyNodeUnproven(),
          "the decoder reads back both counts the cap stamped");
    check(std::string(pf_DocumentProofStatusWord(out.status, true, false, out.anyNodeUnproven(), !out.contract.empty()))
              == "unproven",
          "and the answer's word is unproven");
    pf_ResultsEnvelope clean;
    const bool cleanParsed = static_cast<bool>(pf_ResultsEnvelope::parse(
        "{\"status\":\"optimal\",\"scope\":\"overall\",\"objectiveValue\":4,\"bestBound\":4,\"gap\":0}", clean));
    check(cleanParsed && clean.unprovenNodesShed == 0U && clean.substitutionsTruncated == 0U
              && std::string(pf_DocumentProofStatusWord(clean.status, true, false, clean.anyNodeUnproven(), false)) == "proven",
          "an envelope with no cap markers reads proven");
}

// a node's word from a later build is not a proof here: the answer cannot read proven over it; the known words and an
// omitted one read as they did
void caseParseUnknownWord()
{
    const auto wordWith = [](const std::string& nodeEntry) -> std::string
    {
        pf_ResultsEnvelope out;
        const std::string payload = "{\"status\":\"optimal\",\"scope\":\"overall\",\"objectiveValue\":4,\"bestBound\":4,"
                                    "\"gap\":0,\"provenance\":{\"perNode\":[" + nodeEntry + "]}}";
        if (!pf_ResultsEnvelope::parse(payload, out)) return "refused";
        return pf_DocumentProofStatusWord(out.status, true, false, out.anyNodeUnproven(), !out.contract.empty());
    };
    check(wordWith("{\"nodePath\":\"m1\",\"proofStatus\":\"future_proof\"}") == "unproven",
          "an unfamiliar node word reads unproven: the answer is unproven");
    check(wordWith("{\"nodePath\":\"m1\",\"proofStatus\":\"proved\"}") == "proven", "a node that proved: proven");
    check(wordWith("{\"nodePath\":\"m1\",\"proofStatus\":\"unproven\"}") == "unproven", "a node unproven: unproven");
    check(wordWith("{\"nodePath\":\"m1\"}") == "proven", "a node that says nothing: as before, proven");
}

// below the top-level numbers the same rule: a coordinate without a finite value, a node gap that is null or not a
// number, an entry that is not an object -- refused; a numeric zero is a zero, an omitted node gap is absent
void caseParseNestedNumbers()
{
    const auto parses = [](const std::string& primal, const std::string& nodes, pf_ResultsEnvelope& out) -> bool
    {
        const std::string payload = "{\"status\":\"optimal\",\"scope\":\"overall\",\"objectiveValue\":4,\"bestBound\":4,"
                                    "\"gap\":0,\"primalValues\":" + primal + ",\"provenance\":{\"perNode\":" + nodes + "}}";
        return static_cast<bool>(pf_ResultsEnvelope::parse(payload, out));
    };
    const char* const malformed[8][2] = {
        {"[{\"name\":\"x\"}]", "[]"},
        {"[{\"name\":\"x\",\"value\":null}]", "[]"},
        {"[{\"name\":\"x\",\"value\":\"1\"}]", "[]"},
        {"[7]", "[]"},
        {"[{\"value\":1}]", "[]"},
        {"{}", "[]"},
        {"[]", "[{\"nodePath\":\"overall\",\"gap\":null}]"},
        {"[]", "[{\"nodePath\":\"overall\",\"gap\":\"0\"}]"}};
    for (int k = 0; k < 8; ++k)
    {
        pf_ResultsEnvelope out;
        check(!parses(malformed[k][0], malformed[k][1], out),
              std::string("malformed shape refused: primalValues ") + malformed[k][0] + ", perNode " + malformed[k][1]);
    }
    pf_ResultsEnvelope zero;
    check(parses("[{\"name\":\"x\",\"value\":0}]", "[{\"nodePath\":\"overall\",\"gap\":0}]", zero)
              && zero.primalValues.size() == 1U && zero.primalValues[0].value == 0.0 && zero.perNode.size() == 1U
              && zero.perNode[0].hasGap && zero.perNode[0].gap == 0.0,
          "a numeric zero coordinate and a zero node gap are kept as zeros");
    pf_ResultsEnvelope absent;
    check(parses("[]", "[{\"nodePath\":\"overall\"}]", absent) && absent.primalValues.empty() && absent.perNode.size() == 1U
              && !absent.perNode[0].hasGap,
          "an omitted node gap is absent, and an empty point list stays empty");
}

// THE ROUND TRIP: each outcome the writer publishes -- a proven optimum, one under a contract, one over an unproven
// node, a limit with an incumbent, a limit with a bound alone and its note, the honest minimum, an infeasible end, an
// error, a node with a gap and a node to which proof does not apply, and the cap's own markers -- read back by the
// public decoder and the gateway's read-back gives the same status, the same numbers or the same absences, the same
// nodes and words, the same contract and counts, the same proof word for the document and the same summary line; and
// after the payload cap sheds an ordinary note beside it, the same word, bound and qualifying notes
void caseRoundTrip()
{
    std::vector<std::pair<std::string, pf_ResultsEnvelope>> outcomes;
    const auto add = [&outcomes](const std::string& name) -> pf_ResultsEnvelope&
    {
        outcomes.emplace_back(name, pf_ResultsEnvelope());
        pf_ResultsEnvelope& e = outcomes.back().second;
        e.correlationId = "rt@r1.hash-1.token";
        e.rounds = 3;
        e.wallSeconds = 1.25;
        return e;
    };
    const auto node = [](const std::string& path, const std::string& word) -> pf_ResultsNodeProvenance
    {
        pf_ResultsNodeProvenance n;
        n.nodePath = path;
        n.proofStatus = word;
        return n;
    };
    {
        pf_ResultsEnvelope& e = add("proven_optimum");
        e.status = pf_SolveStatus::Optimal;
        e.objectiveValue = e.bestBound = 4.0;
        e.primalValues = {pf_ResultsVariable{"x", 1.5}, pf_ResultsVariable{"y", 0.0}};
        e.perNode = {node("node:m1", "proved")};
    }
    {
        pf_ResultsEnvelope& e = add("optimum_under_contract");
        e.status = pf_SolveStatus::Optimal;
        e.objectiveValue = e.bestBound = 4.0;
        e.contract = "app1e-8;shipped_models";
        e.diagnostics = {"proof=proven_under_contract;contract=app1e-8;shipped_models"};
    }
    {
        pf_ResultsEnvelope& e = add("optimum_over_an_unproven_node");
        e.status = pf_SolveStatus::Optimal;
        e.objectiveValue = e.bestBound = 4.0;
        e.perNode = {node("node:m1", "proved"), node("node:m2", "unproven")};
    }
    {
        pf_ResultsEnvelope& e = add("limit_with_incumbent");
        e.status = pf_SolveStatus::TimeLimit;
        e.objectiveValue = 4.0;
        e.bestBound = 2.5;
        e.gap = 0.375;
    }
    {
        pf_ResultsEnvelope& e = add("limit_with_a_bound_alone");
        e.status = pf_SolveStatus::IterationLimit;
        e.bestBound = 2.5;
        e.diagnostics = {"absent=objectiveValue,gap",
                         "window_bound: stop=window; kind=window; source=gathered_relaxation; valid_if=shipped_models"};
    }
    {
        pf_ResultsEnvelope& e = add("honest_minimum");
        e.status = pf_SolveStatus::Unknown;
        e.diagnostics = {"unknown_bound=none; source=none; why_unknown=payload_cap",
                         "payload_cap: cap_bytes=8388608; withheld=bestBound", "absent=objectiveValue,bestBound,gap"};
    }
    {
        pf_ResultsEnvelope& e = add("infeasible");
        e.status = pf_SolveStatus::Infeasible;
        e.diagnostics = {"absent=objectiveValue,bestBound,gap"};
    }
    {
        pf_ResultsEnvelope& e = add("error");
        e.status = pf_SolveStatus::Error;
        e.diagnostics = {"absent=objectiveValue,bestBound,gap"};
        pf_ResultsServiceError failure;
        failure.category = "transport";
        failure.code = "transport.timeout";
        failure.scope = "subproblem:7";
        failure.detail = "no reply";
        e.serviceErrors = {failure};
    }
    {
        pf_ResultsEnvelope& e = add("node_gap_and_not_applicable");
        e.status = pf_SolveStatus::Optimal;
        e.objectiveValue = e.bestBound = 4.0;
        pf_ResultsNodeProvenance gapNode = node("node:m1", "proved");
        gapNode.hasGap = true;
        gapNode.gap = 0.25;
        e.perNode = {gapNode, node("node:leaf3", "not_applicable")};
    }
    {
        pf_ResultsEnvelope& e = add("the_caps_markers");
        e.status = pf_SolveStatus::Optimal;
        e.objectiveValue = e.bestBound = 4.0;
        e.diagnostics = {"1 diagnostic(s) dropped to bound the results payload", "substitutionsTruncated=2", "nodesUnproven=1"};
        e.substitutionsTruncated = 2U;
        e.unprovenNodesShed = 1U;
    }
    const auto word = [](const pf_ResultsEnvelope& e) -> std::string
    {
        return pf_DocumentProofStatusWord(e.status, true, false, e.anyNodeUnproven(), !e.contract.empty());
    };
    for (const auto& named : outcomes)
    {
        const std::string& name = named.first;
        const pf_ResultsEnvelope& written = named.second;
        pf_ResultsEnvelope read;
        const bool parsed = static_cast<bool>(pf_ResultsEnvelope::parse(written.serialize(), read));
        check(parsed, name + ": the decoder reads what the writer wrote");
        if (!parsed) continue;
        pf_ResultsEnvelope gateway = read;
        pf_Results_ReadBackMarkers(gateway);
        bool numbers = read.status == written.status;
        for (const char* field : {"objectiveValue", "bestBound", "gap"})
            numbers = numbers && read.marksAbsent(field) == written.marksAbsent(field);
        if (!written.marksAbsent("objectiveValue")) numbers = numbers && read.objectiveValue == written.objectiveValue;
        if (!written.marksAbsent("bestBound")) numbers = numbers && read.bestBound == written.bestBound;
        if (!written.marksAbsent("gap")) numbers = numbers && read.gap == written.gap;
        check(numbers, name + ": the same status, the same numbers and the same absences");
        bool nodes = read.perNode.size() == written.perNode.size() && read.primalValues.size() == written.primalValues.size();
        for (std::size_t k = 0U; nodes && k < read.perNode.size(); ++k)
            nodes = read.perNode[k].nodePath == written.perNode[k].nodePath
                && read.perNode[k].proofStatus == written.perNode[k].proofStatus
                && read.perNode[k].hasGap == written.perNode[k].hasGap
                && (!written.perNode[k].hasGap || read.perNode[k].gap == written.perNode[k].gap);
        for (std::size_t k = 0U; nodes && k < read.primalValues.size(); ++k)
            nodes = read.primalValues[k].name == written.primalValues[k].name
                && read.primalValues[k].value == written.primalValues[k].value;
        check(nodes, name + ": the same nodes, words, gaps and coordinates");
        check(read.contract == written.contract && read.unprovenNodesShed == written.unprovenNodesShed
                  && read.substitutionsTruncated == written.substitutionsTruncated
                  && gateway.unprovenNodesShed == written.unprovenNodesShed
                  && gateway.substitutionsTruncated == written.substitutionsTruncated
                  && read.serviceErrors.size() == written.serviceErrors.size(),
              name + ": the same contract, the same cap counts through either reader, the same service errors");
        check(word(read) == word(written) && word(gateway) == word(written),
              name + ": the same proof word for the document (" + word(written) + ")");
        check(read.toSummaryText() == written.toSummaryText(), name + ": the same summary line");

        pf_ResultsEnvelope capped = written;
        capped.diagnostics.push_back(std::string(PF_RESULTS_MAX_PAYLOAD_BYTES, 'o'));
        std::size_t before = 0U, after = 0U;
        const pf_ResultsEnvelope back = through(capped, before, after);
        bool kept = after <= PF_RESULTS_MAX_PAYLOAD_BYTES && back.status == written.status && word(back) == word(written);
        if (!written.marksAbsent("bestBound")) kept = kept && back.bestBound == written.bestBound;
        for (const std::string& note : written.diagnostics)
            if (note.find("dropped to bound") == std::string::npos) kept = kept && hasNoteStarting(back, note);
        check(kept, name + ": after the cap sheds an ordinary note, the same word, bound and qualifying notes");
    }
}

// the honest minimum's absent objective, bound and gap are "none" on the summary line the root publishes, where real
// zeros stay 0 and a bound alone keeps its value
void caseSummaryAbsent()
{
    pf_ResultsEnvelope envelope;
    envelope.status = pf_SolveStatus::Unknown;
    envelope.diagnostics = {"unknown_bound=none; source=none; why_unknown=payload_cap",
                            "payload_cap: cap_bytes=8388608; withheld=bestBound",
                            "absent=objectiveValue,bestBound,gap"};
    const std::string absent = envelope.toSummaryText();
    check(absent.find("objective=none; bestBound=none; gap=none;") != std::string::npos,
          "the three absent values show no number: " + absent);
    envelope.status = pf_SolveStatus::Optimal;
    envelope.diagnostics.clear();
    const std::string zeros = envelope.toSummaryText();
    check(zeros.find("objective=0; bestBound=0; gap=0;") != std::string::npos, "real zeros stay 0: " + zeros);
    envelope.status = pf_SolveStatus::Unknown;
    envelope.bestBound = 2.5;
    envelope.diagnostics = {"absent=objectiveValue,gap"};
    const std::string boundOnly = envelope.toSummaryText();
    check(boundOnly.find("objective=none; bestBound=2.5; gap=none;") != std::string::npos,
          "a bound alone keeps its value beside the absent two: " + boundOnly);
}

}   // namespace

int main(int argc, char** argv)
{
    const std::string which = (argc > 1) ? argv[1] : "";
    if (which == "cap_unproven") caseCapUnproven();
    else if (which == "cap_bound_note") caseCapBoundNote();
    else if (which == "cap_absent_marker") caseCapAbsentMarker();
    else if (which == "parse_numbers") caseParseNumbers();
    else if (which == "parse_scope") caseParseScope();
    else if (which == "summary_absent") caseSummaryAbsent();
    else if (which == "cap_bound_reason") caseCapBoundReason();
    else if (which == "parse_shed_unproven") caseParseShedUnproven();
    else if (which == "parse_unknown_word") caseParseUnknownWord();
    else if (which == "parse_nested_numbers") caseParseNestedNumbers();
    else if (which == "round_trip") caseRoundTrip();
    else
    {
        std::cout << "usage: pf_ResultsRules_Tests cap_unproven|cap_bound_note|cap_absent_marker|parse_numbers|parse_scope|"
                     "summary_absent|cap_bound_reason|parse_shed_unproven|parse_unknown_word|parse_nested_numbers|"
                     "round_trip\n";
        return 2;
    }
    std::cout << g_Checks << " checks, " << g_Failures << " failed\n";
    return g_Failures == 0 ? 0 : 1;
}
