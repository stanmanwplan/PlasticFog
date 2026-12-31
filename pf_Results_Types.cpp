//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_Results_Types.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <sstream>

namespace
{

pf_Error makeResultsError(const char* code, std::string message)
{
    pf_Error error;
    error.severity = pf_ErrorSeverity::Error;
    error.category = pf_ErrorCategory::Data;
    error.code = code ? code : pf_ErrorCodes::GeneralFailure;
    error.message = std::move(message);
    return error;
}

double numberOrZero(const pf_JsonValue* value)
{
    double result = 0.0;
    if (value && value->tryGetDouble(result)) return result;
    return 0.0;
}

std::uint64_t unsignedOrZero(const pf_JsonValue* value)
{
    std::uint64_t result = 0U;
    if (value && value->tryGetUInt64(result)) return result;
    return 0U;
}

/**
 * A SIGNED integer field, decoded the way it is encoded. The provenance
 * records carry "-1 means never determined" sentinels and the encoder writes
 * them as signed JSON integers, but tryGetUInt64() refuses a negative value
 * outright, so reading them back through the unsigned reader turned every one
 * of those sentinels into 0 -- and 0 is a real block id and a real round, so
 * no consumer could tell an unattributed substitution from a genuine block-0
 * one. The fallback is the field's own default rather than zero, so a key that
 * is absent stays absent rather than becoming a claim.
 */
int signedOr(const pf_JsonValue* value, int fallback)
{
    std::int64_t result = 0;
    if (value && value->tryGetInt64(result)) return static_cast<int>(result);
    return fallback;
}

std::string stringOrEmpty(const pf_JsonValue* value)
{
    std::string result;
    if (value && value->tryGetString(result)) return result;
    return std::string();
}

bool booleanOr(const pf_JsonValue* value, bool fallback)
{
    bool result = fallback;
    if (value && value->tryGetBoolean(result)) return result;
    return fallback;
}

/**
 * JSON cannot represent a NaN or an infinity, and the strict codec would
 * refuse them. A solve that ends without a usable bound is a real outcome, so
 * substitute zero rather than failing to publish the whole envelope; the status
 * field is what carries the meaning in that case.
 */
double finiteOrZero(double value)
{
    return std::isfinite(value) ? value : 0.0;
}

/**
 * The substitution and degradation records are written in two places
 * -- once at the envelope's top level, once inside each perNode entry -- and
 * they are shared here rather than spelled twice so the two can never drift.
 * The key order is EXACTLY the order the top-level writer used before this
 * refactor, because pf_JsonValue preserves insertion order and the price
 * lanes compare the resulting bytes.
 */
pf_JsonValue substitutionToJson(const pf_ResultsSubstitution& block)
{
    pf_JsonValue entry = pf_JsonValue::object();
    entry["blockId"] = static_cast<std::int64_t>(block.blockId);
    entry["subproblemServiceId"] = block.subproblemServiceId;
    entry["cause"] = block.cause;
    entry["mechanism"] = block.mechanism;
    entry["policy"] = block.policy;
    entry["firstRound"] = static_cast<std::int64_t>(block.firstRound);
    entry["roundSkipped"] = block.roundSkipped;
    entry["roundsSkipped"] = static_cast<std::int64_t>(block.roundsSkipped);
    // Emitted only once a skip has actually been reversed. Absent is
    // the honest encoding of "never re-included", and keeping the field out
    // of every other envelope means no existing document changes bytes.
    if (block.reincludedAtRound >= 0)
    {
        entry["reincludedAtRound"] = static_cast<std::int64_t>(block.reincludedAtRound);
    }
    return entry;
}

pf_ResultsSubstitution substitutionFromJson(const pf_JsonValue& entry)
{
    pf_ResultsSubstitution block;
    block.blockId = signedOr(entry.find("blockId"), block.blockId);
    block.subproblemServiceId = unsignedOrZero(entry.find("subproblemServiceId"));
    block.cause = stringOrEmpty(entry.find("cause"));
    const std::string mechanism = stringOrEmpty(entry.find("mechanism"));
    if (!mechanism.empty()) block.mechanism = mechanism;
    block.policy = stringOrEmpty(entry.find("policy"));
    block.firstRound = signedOr(entry.find("firstRound"), block.firstRound);
    block.roundSkipped = booleanOr(entry.find("roundSkipped"), false);
    block.roundsSkipped = signedOr(entry.find("roundsSkipped"), block.roundsSkipped);
    const pf_JsonValue* const reincluded = entry.find("reincludedAtRound");
    if (reincluded != nullptr)
    {
        block.reincludedAtRound = signedOr(reincluded, block.reincludedAtRound);
    }
    return block;
}

pf_JsonValue degradationToJson(const pf_ResultsDegradation& block)
{
    pf_JsonValue entry = pf_JsonValue::object();
    entry["blockId"] = static_cast<std::int64_t>(block.blockId);
    entry["subproblemServiceId"] = block.subproblemServiceId;
    entry["reason"] = block.reason;
    // The host, only when the master filled it (a lost or absent
    // child); an entry without one carries no host key.
    if (!block.host.empty()) entry["host"] = block.host;
    return entry;
}

pf_ResultsDegradation degradationFromJson(const pf_JsonValue& entry)
{
    pf_ResultsDegradation block;
    block.blockId = signedOr(entry.find("blockId"), block.blockId);
    block.subproblemServiceId = unsignedOrZero(entry.find("subproblemServiceId"));
    block.reason = stringOrEmpty(entry.find("reason"));
    block.host = stringOrEmpty(entry.find("host"));   // absent reads empty
    return block;
}

/**
 * Shared between the envelope's top level and each perNode entry for
 * the reason the two above are shared: a mid writes the same record about its
 * own local blocks that a root writes about its, and two spellings of one
 * record are two spellings that can drift.
 */
pf_JsonValue localBlockToJson(const pf_ResultsLocalBlock& block)
{
    pf_JsonValue entry = pf_JsonValue::object();
    entry["blockId"] = static_cast<std::int64_t>(block.blockId);
    entry["subproblemServiceId"] = block.subproblemServiceId;
    entry["engine"] = block.engine;
    entry["rounds"] = static_cast<std::int64_t>(block.rounds);
    return entry;
}

pf_ResultsLocalBlock localBlockFromJson(const pf_JsonValue& entry)
{
    pf_ResultsLocalBlock block;
    block.blockId = signedOr(entry.find("blockId"), block.blockId);
    block.subproblemServiceId = unsignedOrZero(entry.find("subproblemServiceId"));
    block.engine = stringOrEmpty(entry.find("engine"));
    block.rounds = signedOr(entry.find("rounds"), block.rounds);
    return block;
}

} // namespace

const char* pf_SolveStatusToString(pf_SolveStatus status) noexcept
{
    switch (status)
    {
    case pf_SolveStatus::Optimal:        return "optimal";
    case pf_SolveStatus::Feasible:       return "feasible";
    case pf_SolveStatus::Infeasible:     return "infeasible";
    case pf_SolveStatus::Unbounded:      return "unbounded";
    case pf_SolveStatus::TimeLimit:      return "time_limit";
    case pf_SolveStatus::IterationLimit: return "iteration_limit";
    case pf_SolveStatus::Halted:         return "halted";
    case pf_SolveStatus::Error:          return "error";
    case pf_SolveStatus::Unknown:        break;
    }
    return "unknown";
}

pf_SolveStatus pf_SolveStatusFromString(const std::string& text) noexcept
{
    if (text == "optimal")         return pf_SolveStatus::Optimal;
    if (text == "feasible")        return pf_SolveStatus::Feasible;
    if (text == "infeasible")      return pf_SolveStatus::Infeasible;
    if (text == "unbounded")       return pf_SolveStatus::Unbounded;
    if (text == "time_limit")      return pf_SolveStatus::TimeLimit;
    if (text == "iteration_limit") return pf_SolveStatus::IterationLimit;
    if (text == "halted")          return pf_SolveStatus::Halted;
    if (text == "error")           return pf_SolveStatus::Error;
    return pf_SolveStatus::Unknown;
}

std::string pf_NodeScopePath(const std::string& logicalNodeId)
{
    // An empty id yields an empty string rather than a bare "node:". A scope
    // that names nothing is worse than no scope at all: it would collect into
    // the per-node array as an entry a reader cannot attribute.
    if (logicalNodeId.empty()) return std::string();
    return std::string(PF_RESULTS_SCOPE_NODE_PREFIX) + logicalNodeId;
}

bool pf_ScopeIsNodePath(const std::string& scope)
{
    const std::string prefix(PF_RESULTS_SCOPE_NODE_PREFIX);
    return scope.size() > prefix.size() && scope.compare(0U, prefix.size(), prefix) == 0;
}

std::string pf_NodeIdFromScopePath(const std::string& scope)
{
    if (!pf_ScopeIsNodePath(scope)) return std::string();
    return scope.substr(std::string(PF_RESULTS_SCOPE_NODE_PREFIX).size());
}

void pf_SortServiceErrors(std::vector<pf_ResultsServiceError>& errors)
{
    // Scope first, because the scope names WHO failed and a reader looks
    // a failure up by its subject; code second; everything else -- origin,
    // iteration, detail -- keeps the order it arrived in, which is what a
    // stable sort promises.
    std::stable_sort(
        errors.begin(), errors.end(),
        [](const pf_ResultsServiceError& left, const pf_ResultsServiceError& right)
        {
            if (left.scope != right.scope) return left.scope < right.scope;
            return left.code < right.code;
        });
}

pf_JsonValue pf_ResultsEnvelope::toJson() const
{
    pf_JsonValue variables = pf_JsonValue::array();
    for (const pf_ResultsVariable& variable : primalValues)
    {
        pf_JsonValue entry = pf_JsonValue::object();
        entry["name"] = variable.name;
        entry["value"] = finiteOrZero(variable.value);
        variables.asArray().push_back(entry);
    }

    pf_JsonValue degraded = pf_JsonValue::array();
    for (const pf_ResultsDegradation& block : degradedBlocks)
    {
        degraded.asArray().push_back(degradationToJson(block));
    }

    pf_JsonValue notes = pf_JsonValue::array();
    for (const std::string& note : diagnostics)
    {
        notes.asArray().push_back(pf_JsonValue(note));
    }

    // Ruling P3. The provenance object is what makes an Optimal-with-a-
    // substituted-block result distinguishable from a fully distributed one.
    // "pricing" alone answers the question, so a caller never has to inspect
    // the array to know whether the number in front of it is produced the way
    // it believes.
    pf_JsonValue substituted = pf_JsonValue::array();
    for (const pf_ResultsSubstitution& block : substitutedBlocks)
    {
        substituted.asArray().push_back(substitutionToJson(block));
    }

    pf_JsonValue provenance = pf_JsonValue::object();
    provenance["pricing"] = std::string(pricingProvenance());
    provenance["substitutedBlocks"] = substituted;

    // Written only when a block is actually priced in this process, on the
    // same rule paradigm and perNode below follow: an all-remote run must
    // produce the bytes it would without this key.
    //
    // It sits BESIDE substitutedBlocks and not inside it because the two say
    // opposite things. A substituted block is priced by something that is not
    // its own model; a local block is priced by its own model, in this process
    // instead of a remote one. That is why "pricing" above is untouched by
    // locality -- a clean local run is still "distributed" -- and why the provenance
    // question locality raises needs a key of its own.
    if (!localBlocks.empty())
    {
        pf_JsonValue local = pf_JsonValue::array();
        for (const pf_ResultsLocalBlock& block : localBlocks)
        {
            local.asArray().push_back(localBlockToJson(block));
        }
        provenance["localBlocks"] = local;
    }

    // Written only when a paradigm is declared, so a price-directed
    // envelope produces the identical bytes it would without these keys. See
    // pf_Results_Types.h.
    if (!paradigm.empty())
    {
        provenance["paradigm"] = paradigm;
        provenance["feasibilityCuts"] = static_cast<std::uint64_t>(feasibilityCuts);
        provenance["optimalityCuts"] = static_cast<std::uint64_t>(optimalityCuts);
    }

    // Written only when at least one node is OBSERVED, on the same rule
    // every additive field before it followed: a flat price envelope must
    // serialize to the bytes it serialized to before this key existed. An
    // empty array and an absent key would mean the same thing to a reader --
    // "nothing observed" -- so the absent one is chosen, because it is the one
    // that moves no existing document.
    if (!perNode.empty())
    {
        pf_JsonValue nodes = pf_JsonValue::array();
        for (const pf_ResultsNodeProvenance& node : perNode)
        {
            pf_JsonValue entry = pf_JsonValue::object();
            entry["nodePath"] = node.nodePath;
            entry["paradigm"] = node.paradigm;
            entry["status"] = std::string(pf_SolveStatusToString(node.status));
            entry["innerTruncated"] = node.innerTruncated;

            pf_JsonValue nodeSubstituted = pf_JsonValue::array();
            for (const pf_ResultsSubstitution& block : node.substitutedBlocks)
            {
                nodeSubstituted.asArray().push_back(substitutionToJson(block));
            }
            entry["substitutedBlocks"] = nodeSubstituted;

            pf_JsonValue nodeDegraded = pf_JsonValue::array();
            for (const pf_ResultsDegradation& block : node.degradedBlocks)
            {
                nodeDegraded.asArray().push_back(degradationToJson(block));
            }
            entry["degradedBlocks"] = nodeDegraded;

            // Conditional for the reason the top-level key is: a node that
            // designated no local block writes its entry without the field.
            if (!node.localBlocks.empty())
            {
                pf_JsonValue nodeLocal = pf_JsonValue::array();
                for (const pf_ResultsLocalBlock& block : node.localBlocks)
                {
                    nodeLocal.asArray().push_back(localBlockToJson(block));
                }
                entry["localBlocks"] = nodeLocal;
            }

            // Optional, and absent rather than zero: a node that produced no
            // bound has no gap, and 0.0 would claim it closed one.
            if (node.hasGap) entry["gap"] = finiteOrZero(node.gap);

            // The additive provenance, on exactly the terms 'gap' above uses:
            // emitted only when set, so an entry written by a producer that
            // observes none of them is byte-identical to one without the
            // fields. An empty string is NOT OBSERVED and is therefore absent
            // rather than "".
            if (!node.engine.empty()) entry["engine"] = node.engine;
            if (!node.terminationStatus.empty()) entry["terminationStatus"] = node.terminationStatus;
            if (!node.proofStatus.empty()) entry["proofStatus"] = node.proofStatus;

            nodes.asArray().push_back(entry);
        }
        provenance["perNode"] = nodes;
    }

    // Ruling P4. Failures travel as data; this is where they land in the
    // envelope the submitting application actually reads.
    pf_JsonValue errors = pf_JsonValue::array();
    for (const pf_ResultsServiceError& serviceError : serviceErrors)
    {
        pf_JsonValue entry = pf_JsonValue::object();
        entry["originServiceId"] = serviceError.originServiceId;
        entry["category"] = serviceError.category;
        entry["code"] = serviceError.code;
        entry["scope"] = serviceError.scope;
        entry["iterCount"] = static_cast<std::uint64_t>(serviceError.iterCount);
        entry["detail"] = serviceError.detail;
        errors.asArray().push_back(entry);
    }

    pf_JsonValue document = pf_JsonValue::object();
    document["schemaVersion"] = std::string(PF_RESULTS_ENVELOPE_SCHEMA_VERSION);
    document["correlationId"] = correlationId;
    document["overallProblemId"] = overallProblemId;
    document["scope"] = scope;
    document["final"] = isFinal;
    document["status"] = std::string(pf_SolveStatusToString(status));
    document["objectiveValue"] = finiteOrZero(objectiveValue);
    document["bestBound"] = finiteOrZero(bestBound);
    document["gap"] = finiteOrZero(gap);
    document["wallSeconds"] = finiteOrZero(wallSeconds);
    document["rounds"] = static_cast<std::uint64_t>(rounds);
    document["primalValues"] = variables;
    document["primalValuesTruncated"] = primalValuesTruncated;
    document["degradedBlocks"] = degraded;
    document["diagnostics"] = notes;
    if (!contract.empty()) document["contract"] = contract;   // additive, absent unless a proof is given under a contract
    if (hostingPresent)   // the producer's hosting figures (pf_Hosting.h): additive, absent unless the producer set them
    {
        pf_JsonValue hosting = pf_JsonValue::object();
        hosting["memory_peak_mb"] = finiteOrZero(memoryPeakMb);
        hosting["memory_peak_pss_mb"] = finiteOrZero(memoryPeakPssMb);
        hosting["clock_rate"] = finiteOrZero(clockRate);
        hosting["discovery_bytes_per_s"] = finiteOrZero(discoveryBytesPerS);
        document["hosting"] = hosting;
    }
    document["provenance"] = provenance;
    document["serviceErrors"] = errors;
    document["producerServiceId"] = producerServiceId;
    return document;
}

std::string pf_ResultsEnvelope::serialize() const
{
    return toJson().dump(-1);
}

pf_Status pf_ResultsEnvelope::parse(const std::string& payload, pf_ResultsEnvelope& output)
{
    pf_JsonValue document;
    const pf_Status parsed = pf_Json::parse(payload, document);
    if (!parsed) return parsed;

    if (!document.isObject())
    {
        return pf_Status::failure(makeResultsError(
            pf_ErrorCodes::InvalidData,
            "A results envelope payload must be a JSON object."));
    }

    // AN ENVELOPE IS READ ONLY WHOLE. The publisher always writes the scope and the three numbers of the
    // answer (serialize() above; a value the solve did not produce travels as 0.0 beside its `absent=`
    // marker). A payload without them is not an answer with zeros in it: defaulting them would make an
    // `optimal` with nothing beside it a proven optimum of 0, and a payload that names no scope the
    // campaign's overall answer. It is refused, and the receiver goes on waiting for the real one.
    const std::string scopeText = stringOrEmpty(document.find("scope"));
    if (scopeText.empty())
    {
        return pf_Status::failure(makeResultsError(
            pf_ErrorCodes::InvalidData,
            "A results envelope payload names no scope."));
    }
    const char* const answerNumbers[3] = { "objectiveValue", "bestBound", "gap" };
    for (int k = 0; k < 3; ++k)
    {
        double number = 0.0;
        const pf_JsonValue* const field = document.find(answerNumbers[k]);
        if (field == nullptr || !field->isNumber() || !field->tryGetDouble(number))
        {
            return pf_Status::failure(makeResultsError(
                pf_ErrorCodes::InvalidData,
                std::string("A results envelope payload carries no number for '") + answerNumbers[k] + "'."));
        }
    }

    output = pf_ResultsEnvelope();
    output.correlationId = stringOrEmpty(document.find("correlationId"));
    output.overallProblemId = unsignedOrZero(document.find("overallProblemId"));
    output.scope = scopeText;
    output.isFinal = booleanOr(document.find("final"), true);
    output.status = pf_SolveStatusFromString(stringOrEmpty(document.find("status")));
    output.objectiveValue = numberOrZero(document.find("objectiveValue"));
    output.bestBound = numberOrZero(document.find("bestBound"));
    output.gap = numberOrZero(document.find("gap"));
    output.wallSeconds = numberOrZero(document.find("wallSeconds"));
    output.rounds = static_cast<std::uint32_t>(unsignedOrZero(document.find("rounds")));
    output.primalValuesTruncated = booleanOr(document.find("primalValuesTruncated"), false);
    output.producerServiceId = unsignedOrZero(document.find("producerServiceId"));

    const pf_JsonValue* variables = document.find("primalValues");
    if (variables != nullptr)
    {
        if (!variables->isArray())
        {
            return pf_Status::failure(makeResultsError(
                pf_ErrorCodes::InvalidData,
                "A results envelope primalValues field must be an array."));
        }
        for (const pf_JsonValue& entry : variables->asArray())
        {
            // a coordinate is a name and a finite number: an entry without either is refused, never read as zero
            const pf_JsonValue* const valueField = entry.isObject() ? entry.find("value") : nullptr;
            const std::string name = entry.isObject() ? stringOrEmpty(entry.find("name")) : std::string();
            double number = 0.0;
            if (name.empty() || valueField == nullptr || !valueField->isNumber() ||
                !valueField->tryGetDouble(number) || !std::isfinite(number))
            {
                return pf_Status::failure(makeResultsError(
                    pf_ErrorCodes::InvalidData,
                    "A primal result must carry a non-empty name and a finite numeric value."));
            }
            pf_ResultsVariable variable;
            variable.name = name;
            variable.value = number;
            output.primalValues.push_back(variable);
        }
    }

    const pf_JsonValue* degraded = document.find("degradedBlocks");
    if (degraded && degraded->isArray())
    {
        for (const pf_JsonValue& entry : degraded->asArray())
        {
            if (!entry.isObject()) continue;
            output.degradedBlocks.push_back(degradationFromJson(entry));
        }
    }

    const pf_JsonValue* notes = document.find("diagnostics");
    if (notes && notes->isArray())
    {
        for (const pf_JsonValue& entry : notes->asArray())
        {
            std::string note;
            if (entry.tryGetString(note))
            {
                output.diagnostics.push_back(note);
                // the counts the payload cap stamps travel as markers: read back here, so a direct client of this
                // decoder knows what the cap shed as the gateway's reader does
                const auto readCount = [&note](const std::string& marker, std::size_t& count)
                {
                    if (note.compare(0U, marker.size(), marker) != 0) return;
                    const std::string digits = note.substr(marker.size());
                    if (digits.empty() || digits.find_first_not_of("0123456789") != std::string::npos) return;
                    count = static_cast<std::size_t>(std::strtoull(digits.c_str(), nullptr, 10));
                };
                readCount("substitutionsTruncated=", output.substitutionsTruncated);
                readCount("nodesUnproven=", output.unprovenNodesShed);
            }
        }
    }
    output.contract = stringOrEmpty(document.find("contract"));   // absent decodes to empty
    if (const pf_JsonValue* hosting = document.find("hosting"))   // absent decodes to hostingPresent false
    {
        if (hosting->isObject())
        {
            output.hostingPresent = true;
            output.memoryPeakMb = numberOrZero(hosting->find("memory_peak_mb"));
            output.memoryPeakPssMb = numberOrZero(hosting->find("memory_peak_pss_mb"));
            output.clockRate = numberOrZero(hosting->find("clock_rate"));
            output.discoveryBytesPerS = numberOrZero(hosting->find("discovery_bytes_per_s"));
        }
    }

    // Additive fields. An envelope from a build without them simply has neither, and decodes
    // to an empty substitutedBlocks (so pricingDistributed() is true) and an
    // empty serviceErrors -- which is the correct reading of an envelope
    // produced by a build that could not substitute or escalate.
    const pf_JsonValue* provenance = document.find("provenance");
    if (provenance && provenance->isObject())
    {
        const pf_JsonValue* substituted = provenance->find("substitutedBlocks");
        if (substituted && substituted->isArray())
        {
            for (const pf_JsonValue& entry : substituted->asArray())
            {
                if (!entry.isObject()) continue;
                output.substitutedBlocks.push_back(substitutionFromJson(entry));
            }
        }

        // Additive on the same terms again: an envelope without a localBlocks
        // key -- from a run that designated no local block, or from a producer
        // that writes none -- decodes to an empty vector, which is the correct
        // reading of a run in which no block is priced in the master's own
        // process.
        const pf_JsonValue* const local = provenance->find("localBlocks");
        if (local && local->isArray())
        {
            for (const pf_JsonValue& entry : local->asArray())
            {
                if (!entry.isObject()) continue;
                output.localBlocks.push_back(localBlockFromJson(entry));
            }
        }

        // Additive on the same terms: an envelope without a paradigm key
        // decodes to an empty one.
        output.paradigm = stringOrEmpty(provenance->find("paradigm"));
        output.feasibilityCuts =
            signedOr(provenance->find("feasibilityCuts"), output.feasibilityCuts);
        output.optimalityCuts =
            signedOr(provenance->find("optimalityCuts"), output.optimalityCuts);

        // Additive on the same terms again. An envelope from any earlier
        // build carries no perNode key and decodes to an empty vector, which
        // reads as "nothing observed" -- the correct reading of an envelope
        // produced by a build that could not observe a composed tree at all.
        const pf_JsonValue* nodes = provenance->find("perNode");
        if (nodes && nodes->isArray())
        {
            for (const pf_JsonValue& entry : nodes->asArray())
            {
                if (!entry.isObject()) continue;
                pf_ResultsNodeProvenance node;
                node.nodePath = stringOrEmpty(entry.find("nodePath"));
                node.paradigm = stringOrEmpty(entry.find("paradigm"));
                node.status = pf_SolveStatusFromString(stringOrEmpty(entry.find("status")));
                node.innerTruncated = booleanOr(entry.find("innerTruncated"), false);

                const pf_JsonValue* nodeSubstituted = entry.find("substitutedBlocks");
                if (nodeSubstituted && nodeSubstituted->isArray())
                {
                    for (const pf_JsonValue& block : nodeSubstituted->asArray())
                    {
                        if (!block.isObject()) continue;
                        node.substitutedBlocks.push_back(substitutionFromJson(block));
                    }
                }

                const pf_JsonValue* nodeDegraded = entry.find("degradedBlocks");
                if (nodeDegraded && nodeDegraded->isArray())
                {
                    for (const pf_JsonValue& block : nodeDegraded->asArray())
                    {
                        if (!block.isObject()) continue;
                        node.degradedBlocks.push_back(degradationFromJson(block));
                    }
                }

                const pf_JsonValue* const nodeLocal = entry.find("localBlocks");
                if (nodeLocal && nodeLocal->isArray())
                {
                    for (const pf_JsonValue& block : nodeLocal->asArray())
                    {
                        if (!block.isObject()) continue;
                        node.localBlocks.push_back(localBlockFromJson(block));
                    }
                }

                const pf_JsonValue* const nodeGap = entry.find("gap");
                if (nodeGap != nullptr)
                {
                    if (!nodeGap->isNumber() || !nodeGap->tryGetDouble(node.gap) || !std::isfinite(node.gap))
                    {
                        return pf_Status::failure(makeResultsError(
                            pf_ErrorCodes::InvalidData,
                            "A present per-node gap must be a finite number."));
                    }
                    node.hasGap = true;
                }

                // The additive provenance. Absent decodes to empty, which
                // is the encoder's own spelling of NOT OBSERVED, so the round
                // trip is closed in both directions.
                node.engine = stringOrEmpty(entry.find("engine"));
                node.terminationStatus = stringOrEmpty(entry.find("terminationStatus"));
                // proofStatus is a closed vocabulary and this decode runs on a
                // DDS listener thread: an omitted word is not observed, and a
                // word this build does not recognize is not a proof -- it is
                // read as `unproven`, so the answer's word cannot read proven
                // over it.
                const std::string proofStatus = stringOrEmpty(entry.find("proofStatus"));
                if (proofStatus == "proved" || proofStatus == "unproven" ||
                    proofStatus == "not_applicable")
                {
                    node.proofStatus = proofStatus;
                }
                else if (!proofStatus.empty())
                {
                    node.proofStatus = "unproven";
                }

                output.perNode.push_back(node);
            }
        }
    }

    const pf_JsonValue* errors = document.find("serviceErrors");
    if (errors && errors->isArray())
    {
        for (const pf_JsonValue& entry : errors->asArray())
        {
            if (!entry.isObject()) continue;
            pf_ResultsServiceError serviceError;
            serviceError.originServiceId = unsignedOrZero(entry.find("originServiceId"));
            serviceError.category = stringOrEmpty(entry.find("category"));
            serviceError.code = stringOrEmpty(entry.find("code"));
            serviceError.scope = stringOrEmpty(entry.find("scope"));
            serviceError.iterCount =
                static_cast<std::uint32_t>(unsignedOrZero(entry.find("iterCount")));
            serviceError.detail = stringOrEmpty(entry.find("detail"));
            output.serviceErrors.push_back(serviceError);
        }
    }

    return pf_Status::success();
}

std::string pf_ResultsEnvelope::toSummaryText() const
{
    std::ostringstream summary;
    // a value the envelope marks absent is shown as no number, as the results document and the console show it
    const auto valueOf = [this](const char* field, double value) -> std::string
    {
        if (marksAbsent(field)) return "none";
        std::ostringstream text;
        text << value;
        return text.str();
    };
    summary << "status=" << pf_SolveStatusToString(status)
            << "; objective=" << valueOf("objectiveValue", objectiveValue)
            << "; bestBound=" << valueOf("bestBound", bestBound)
            << "; gap=" << valueOf("gap", gap)
            << "; wallSeconds=" << wallSeconds
            << "; rounds=" << rounds
            << "; primalValues=" << primalValues.size()
            << (primalValuesTruncated ? " (truncated)" : "")
            << "; degradedBlocks=" << degradedBlocks.size()
            << "; pricing=" << pricingProvenance()
            << "; substitutedBlocks=" << substitutedBlocks.size()
            // Unconditional, unlike the WIRE field, and the difference is
            // deliberate: the wire is compared byte for byte by the goldens, so
            // localBlocks is absent there when it is
            // empty -- but this line is an operator's one-line account of the
            // run, where every other count beside it is printed as a zero
            // rather than omitted, and "localBlocks=0" is the sentence that
            // says every block is priced by a service of its own.
            << "; localBlocks=" << localBlocks.size()
            << "; serviceErrors=" << serviceErrors.size();
    return summary.str();
}
