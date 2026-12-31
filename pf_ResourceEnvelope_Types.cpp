//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_ResourceEnvelope_Types.h"

#include <cmath>
#include <limits>
#include <sstream>

namespace
{

pf_Error makeResourceError(const char* code, std::string message)
{
    pf_Error error;
    error.severity = pf_ErrorSeverity::Error;
    error.category = pf_ErrorCategory::Data;
    error.code = code ? code : pf_ErrorCodes::GeneralFailure;
    error.message = std::move(message);
    return error;
}

/**
 * A number that MUST be one. Every number in either payload arrives through
 * this reader, and it is the only place a wrong type can be caught: validation
 * cannot recover what the decoder already discarded, because pf_Cut and
 * pf_AllocationPayload only test std::isfinite() and 0.0 is finite. Coercing
 * instead of refusing turned `"rhs": null` into the master row `y1 >= 0` --
 * a permanent constraint no child derived -- and an allocation entry
 * `"value": "3"` into a child pinning its column to 0.0 and returning a
 * perfectly valid cut about a point the master never published. The header's
 * division of labour says parse() answers "is this JSON of the right shape",
 * and a wrong-typed number is not the right shape.
 */
bool readNumber(const pf_JsonValue* value, double& out)
{
    return value != nullptr && value->tryGetDouble(out);
}

std::string stringOrEmpty(const pf_JsonValue* value)
{
    std::string result;
    if (value && value->tryGetString(result)) return result;
    return std::string();
}

/**
 * JSON has no NaN and no infinity, and the strict codec refuses them. An
 * allocation value or a cut coefficient that is not finite is a DEFECT rather
 * than a degraded outcome -- unlike a solver bound, where zero is a defensible
 * substitute -- so these are rejected at validation instead of being coerced.
 * The encoder still has to emit SOMETHING, so it emits zero and validation is
 * what refuses to let it travel.
 */
double finiteOrZero(double value)
{
    return std::isfinite(value) ? value : 0.0;
}

} // namespace

//*****************************************************************
//*  Allocation                                                   *
//*****************************************************************

pf_JsonValue pf_AllocationPayload::toJson() const
{
    pf_JsonValue entries = pf_JsonValue::array();
    for (const pf_AllocationValue& value : values)
    {
        pf_JsonValue entry = pf_JsonValue::object();
        entry["name"] = value.name;
        entry["value"] = finiteOrZero(value.value);
        entries.asArray().push_back(entry);
    }

    pf_JsonValue document = pf_JsonValue::object();
    document["schemaVersion"] = schemaVersion;
    document["values"] = entries;
    // Emitted only when set, so a payload written without a bound serializes
    // to exactly the bytes it did before the field existed.
    if (hasThetaUpperBound)
    {
        document["thetaUpperBound"] = finiteOrZero(thetaUpperBound);
    }
    if (!campaign.empty()) document["campaign"] = campaign;
    return document;
}

std::string pf_AllocationPayload::serialize() const
{
    return toJson().dump(-1);
}

pf_Status pf_AllocationPayload::parse(const std::string& payload, pf_AllocationPayload& output)
{
    pf_JsonValue document;
    const pf_Status parsed = pf_Json::parse(payload, document);
    if (!parsed) return parsed;

    if (!document.isObject())
    {
        return pf_Status::failure(makeResourceError(
            pf_ErrorCodes::InvalidData,
            "An allocation payload must be a JSON object."));
    }

    output = pf_AllocationPayload();

    const std::string version = stringOrEmpty(document.find("schemaVersion"));
    if (version != PF_ALLOCATION_SCHEMA_VERSION)
    {
        // A wrong version is refused rather than tolerated. The two payload
        // families are structurally similar enough that a cut decoded as an
        // allocation would yield an empty values[] and look like an
        // allocation of nothing -- which the master would happily publish.
        return pf_Status::failure(makeResourceError(
            pf_ErrorCodes::InvalidData,
            "An allocation payload must carry schemaVersion '"
                + std::string(PF_ALLOCATION_SCHEMA_VERSION) + "', not '" + version + "'."));
    }
    output.schemaVersion = version;

    const pf_JsonValue* const entries = document.find("values");
    if (entries == nullptr || !entries->isArray())
    {
        return pf_Status::failure(makeResourceError(
            pf_ErrorCodes::InvalidData,
            "An allocation payload must carry a 'values' array."));
    }
    for (const pf_JsonValue& entry : entries->asArray())
    {
        if (!entry.isObject())
        {
            return pf_Status::failure(makeResourceError(
                pf_ErrorCodes::InvalidData,
                "Each allocation value must be a JSON object."));
        }
        pf_AllocationValue value;
        value.name = stringOrEmpty(entry.find("name"));
        if (!readNumber(entry.find("value"), value.value))
        {
            return pf_Status::failure(makeResourceError(
                pf_ErrorCodes::InvalidData,
                "An allocation value for '" + value.name
                    + "' must be a JSON number."));
        }
        output.values.push_back(value);
    }

    const pf_JsonValue* const theta = document.find("thetaUpperBound");
    if (theta != nullptr)
    {
        output.hasThetaUpperBound = true;
        if (!readNumber(theta, output.thetaUpperBound))
        {
            return pf_Status::failure(makeResourceError(
                pf_ErrorCodes::InvalidData,
                "An allocation payload's 'thetaUpperBound' must be a JSON number."));
        }
    }

    const pf_JsonValue* const campaign = document.find("campaign");
    if (campaign != nullptr && !campaign->tryGetString(output.campaign))
    {
        return pf_Status::failure(makeResourceError(
            pf_ErrorCodes::InvalidData,
            "An allocation payload's 'campaign' must be a JSON string."));
    }

    return pf_Status::success();
}

bool pf_AllocationPayload::find(const std::string& name, double& value) const noexcept
{
    for (const pf_AllocationValue& entry : values)
    {
        if (entry.name == name)
        {
            value = entry.value;
            return true;
        }
    }
    return false;
}

//*****************************************************************
//*  Cut                                                          *
//*****************************************************************

const char* pf_CutKindToString(pf_CutKind kind) noexcept
{
    switch (kind)
    {
    case pf_CutKind::Feasibility: return PF_PAYLOAD_KIND_FEASIBILITY_CUT;
    case pf_CutKind::Optimality:  return PF_PAYLOAD_KIND_OPTIMALITY_CUT;
    case pf_CutKind::None:        break;
    }
    return PF_PAYLOAD_KIND_NO_CUT;
}

pf_CutKind pf_CutKindFromString(const std::string& text) noexcept
{
    if (text == PF_PAYLOAD_KIND_FEASIBILITY_CUT) return pf_CutKind::Feasibility;
    if (text == PF_PAYLOAD_KIND_OPTIMALITY_CUT)  return pf_CutKind::Optimality;
    return pf_CutKind::None;
}

bool pf_Cut::wellFormed() const noexcept
{
    if (coeffs.empty()) return false;
    if (sense != "<=" && sense != ">=") return false;
    if (!std::isfinite(rhs)) return false;
    for (const pf_CutCoefficient& coefficient : coeffs)
    {
        if (coefficient.name.empty()) return false;
        if (!std::isfinite(coefficient.value)) return false;
    }
    return true;
}

pf_JsonValue pf_CutPayload::toJson() const
{
    pf_JsonValue coefficients = pf_JsonValue::array();
    for (const pf_CutCoefficient& coefficient : cut.coeffs)
    {
        pf_JsonValue entry = pf_JsonValue::object();
        entry["name"] = coefficient.name;
        entry["value"] = finiteOrZero(coefficient.value);
        coefficients.asArray().push_back(entry);
    }

    pf_JsonValue row = pf_JsonValue::object();
    row["coeffs"] = coefficients;
    row["rhs"] = finiteOrZero(cut.rhs);
    row["sense"] = cut.sense;

    pf_JsonValue notes = pf_JsonValue::array();
    for (const std::string& note : diagnostics)
    {
        notes.asArray().push_back(pf_JsonValue(note));
    }

    pf_JsonValue document = pf_JsonValue::object();
    document["schemaVersion"] = schemaVersion;
    document["kind"] = std::string(pf_CutKindToString(kind));
    document["cut"] = row;
    if (hasRecourseCost)
    {
        document["recourseCost"] = finiteOrZero(recourseCost);
    }
    if (!diagnostics.empty())
    {
        document["diagnostics"] = notes;
    }
    if (hasRecourseFloor)
    {
        // JSON has no infinity, and -infinity is a real answer
        // here (an unbounded negative direction), so it travels as null.
        if (std::isfinite(recourseFloor))
        {
            document["recourseFloor"] = recourseFloor;
        }
        else
        {
            document["recourseFloor"] = pf_JsonValue();
            document["recourseFloorUnboundedColumn"] = recourseFloorUnboundedColumn;
        }
    }
    if (!certificate)
    {
        document["certificate"] = false;   // absent means true
    }
    if (!campaign.empty()) document["campaign"] = campaign;
    return document;
}

std::string pf_CutPayload::serialize() const
{
    return toJson().dump(-1);
}

const char* pf_CutPayload::payloadKind() const noexcept
{
    return pf_CutKindToString(kind);
}

pf_Status pf_CutPayload::parse(const std::string& payload, pf_CutPayload& output)
{
    pf_JsonValue document;
    const pf_Status parsed = pf_Json::parse(payload, document);
    if (!parsed) return parsed;

    if (!document.isObject())
    {
        return pf_Status::failure(makeResourceError(
            pf_ErrorCodes::InvalidData,
            "A cut payload must be a JSON object."));
    }

    output = pf_CutPayload();

    const std::string version = stringOrEmpty(document.find("schemaVersion"));
    if (version != PF_CUT_SCHEMA_VERSION)
    {
        return pf_Status::failure(makeResourceError(
            pf_ErrorCodes::InvalidData,
            "A cut payload must carry schemaVersion '"
                + std::string(PF_CUT_SCHEMA_VERSION) + "', not '" + version + "'."));
    }
    output.schemaVersion = version;

    const std::string kindText = stringOrEmpty(document.find("kind"));
    if (kindText != PF_PAYLOAD_KIND_FEASIBILITY_CUT
        && kindText != PF_PAYLOAD_KIND_OPTIMALITY_CUT
        && kindText != PF_PAYLOAD_KIND_NO_CUT)
    {
        return pf_Status::failure(makeResourceError(
            pf_ErrorCodes::InvalidData,
            "A cut payload's kind must be feasibility_cut, optimality_cut or no_cut, not '"
                + kindText + "'."));
    }
    output.kind = pf_CutKindFromString(kindText);

    const pf_JsonValue* const row = document.find("cut");
    if (row != nullptr && row->isObject())
    {
        const pf_JsonValue* const coefficients = row->find("coeffs");
        if (coefficients != nullptr && coefficients->isArray())
        {
            for (const pf_JsonValue& entry : coefficients->asArray())
            {
                if (!entry.isObject())
                {
                    return pf_Status::failure(makeResourceError(
                        pf_ErrorCodes::InvalidData,
                        "Each cut coefficient must be a JSON object."));
                }
                pf_CutCoefficient coefficient;
                coefficient.name = stringOrEmpty(entry.find("name"));
                if (!readNumber(entry.find("value"), coefficient.value))
                {
                    return pf_Status::failure(makeResourceError(
                        pf_ErrorCodes::InvalidData,
                        "The cut coefficient for '" + coefficient.name
                            + "' must be a JSON number."));
                }
                output.cut.coeffs.push_back(coefficient);
            }
        }
        if (!readNumber(row->find("rhs"), output.cut.rhs))
        {
            return pf_Status::failure(makeResourceError(
                pf_ErrorCodes::InvalidData,
                "A cut row's 'rhs' must be a JSON number."));
        }
        const std::string sense = stringOrEmpty(row->find("sense"));
        if (!sense.empty()) output.cut.sense = sense;
    }
    else if (output.kind != pf_CutKind::None)
    {
        // A no_cut answer legitimately carries no row. Any other kind that
        // arrives without one is malformed, and saying so here is what stops
        // the master installing an empty row and calling it a cut.
        return pf_Status::failure(makeResourceError(
            pf_ErrorCodes::InvalidData,
            "A cut payload of kind '" + kindText + "' must carry a 'cut' object."));
    }

    const pf_JsonValue* const recourse = document.find("recourseCost");
    if (recourse != nullptr)
    {
        output.hasRecourseCost = true;
        if (!readNumber(recourse, output.recourseCost))
        {
            return pf_Status::failure(makeResourceError(
                pf_ErrorCodes::InvalidData,
                "A cut payload's 'recourseCost' must be a JSON number."));
        }
    }

    // recourseFloor. Absent: unknown. null: -infinity. Anything else must be a
    // number, for the same reason every other number here must be one.
    const pf_JsonValue* const floor = document.find("recourseFloor");
    if (floor != nullptr)
    {
        output.hasRecourseFloor = true;
        if (floor->isNull())
        {
            output.recourseFloor = -std::numeric_limits<double>::infinity();
            output.recourseFloorUnboundedColumn =
                stringOrEmpty(document.find("recourseFloorUnboundedColumn"));
        }
        else if (!readNumber(floor, output.recourseFloor))
        {
            return pf_Status::failure(makeResourceError(
                pf_ErrorCodes::InvalidData,
                "A cut payload's 'recourseFloor' must be a JSON number or null."));
        }
    }

    // certificate. Absent: a certificate. Present: it must be a boolean.
    const pf_JsonValue* const certificate = document.find("certificate");
    if (certificate != nullptr && !certificate->tryGetBoolean(output.certificate))
    {
        return pf_Status::failure(makeResourceError(
            pf_ErrorCodes::InvalidData,
            "A cut payload's 'certificate' must be a JSON boolean."));
    }

    // campaign. Absent: the allocation carried none. Present: it must be a string.
    const pf_JsonValue* const campaign = document.find("campaign");
    if (campaign != nullptr && !campaign->tryGetString(output.campaign))
    {
        return pf_Status::failure(makeResourceError(
            pf_ErrorCodes::InvalidData,
            "A cut payload's 'campaign' must be a JSON string."));
    }

    const pf_JsonValue* const notes = document.find("diagnostics");
    if (notes != nullptr && notes->isArray())
    {
        for (const pf_JsonValue& entry : notes->asArray())
        {
            std::string note;
            if (entry.tryGetString(note)) output.diagnostics.push_back(note);
        }
    }

    return pf_Status::success();
}

//*****************************************************************
//*  Validation                                                   *
//*****************************************************************

pf_Status pf_ValidateAllocation(const pf_AllocationPayload& payload)
{
    if (payload.schemaVersion != PF_ALLOCATION_SCHEMA_VERSION)
    {
        return pf_Status::failure(makeResourceError(
            pf_ErrorCodes::InvalidData,
            "An allocation carries an unknown schemaVersion '" + payload.schemaVersion + "'."));
    }
    if (payload.values.empty())
    {
        // An allocation with no values would pin nothing, so the subproblem
        // would solve its own relaxation and return a cut that constrains
        // nothing -- a silently useless round rather than a visible fault.
        return pf_Status::failure(makeResourceError(
            pf_ErrorCodes::InvalidData,
            "An allocation must fix at least one linking variable."));
    }
    if (payload.values.size() > PF_RESOURCE_MAX_VALUES)
    {
        return pf_Status::failure(makeResourceError(
            pf_ErrorCodes::InvalidData,
            "An allocation carries more values than the wire bound allows."));
    }
    for (const pf_AllocationValue& value : payload.values)
    {
        if (value.name.empty())
        {
            return pf_Status::failure(makeResourceError(
                pf_ErrorCodes::InvalidData,
                "An allocation value must name the variable it fixes."));
        }
        if (!std::isfinite(value.value))
        {
            return pf_Status::failure(makeResourceError(
                pf_ErrorCodes::InvalidData,
                "An allocation value for '" + value.name + "' is not finite."));
        }
    }
    if (payload.hasThetaUpperBound && !std::isfinite(payload.thetaUpperBound))
    {
        return pf_Status::failure(makeResourceError(
            pf_ErrorCodes::InvalidData,
            "An allocation's thetaUpperBound is not finite."));
    }
    return pf_Status::success();
}

pf_Status pf_ValidateCut(const pf_CutPayload& payload)
{
    if (payload.schemaVersion != PF_CUT_SCHEMA_VERSION)
    {
        return pf_Status::failure(makeResourceError(
            pf_ErrorCodes::InvalidData,
            "A cut carries an unknown schemaVersion '" + payload.schemaVersion + "'."));
    }

    if (payload.kind == pf_CutKind::None)
    {
        // Nothing further to check: a no_cut answer is a complete, valid
        // statement that this child had nothing to add this round, and it is
        // what the convergence test counts.
        return pf_Status::success();
    }

    if (!payload.cut.wellFormed())
    {
        return pf_Status::failure(makeResourceError(
            pf_ErrorCodes::InvalidData,
            "A cut of kind '" + std::string(pf_CutKindToString(payload.kind))
                + "' is not a well-formed linear row."));
    }
    if (payload.cut.coeffs.size() > PF_RESOURCE_MAX_VALUES)
    {
        return pf_Status::failure(makeResourceError(
            pf_ErrorCodes::InvalidData,
            "A cut carries more coefficients than the wire bound allows."));
    }

    if (payload.kind == pf_CutKind::Optimality)
    {
        // The master sums recourseCost across children to form the incumbent
        // upper bound. A missing value would not degrade the bound, it would
        // silently understate it and let the loop declare convergence early,
        // so it is refused rather than defaulted.
        if (!payload.hasRecourseCost)
        {
            return pf_Status::failure(makeResourceError(
                pf_ErrorCodes::InvalidData,
                "An optimality cut must carry a recourseCost."));
        }
        if (!std::isfinite(payload.recourseCost))
        {
            return pf_Status::failure(makeResourceError(
                pf_ErrorCodes::InvalidData,
                "An optimality cut's recourseCost is not finite."));
        }

        // AN OPTIMALITY CUT IS VALIDATED AS IT IS AGGREGATED. The master sums these rows as "the epigraph, at
        // +1, is at least ...": it reads neither the row's sense nor the epigraph's coefficient. A row of
        // another sense, or one that carries the epigraph at another weight, more than once or not at all,
        // would be summed as a row it is not, so it is refused here.
        if (payload.cut.sense != ">=")
        {
            return pf_Status::failure(makeResourceError(
                pf_ErrorCodes::InvalidData,
                "An optimality cut must be a >= row; this one's sense is '" + payload.cut.sense + "'."));
        }
        std::size_t epigraphTerms = 0U;
        double epigraphWeight = 0.0;
        for (std::size_t i = 0U; i < payload.cut.coeffs.size(); ++i)
        {
            if (payload.cut.coeffs[i].name != PF_CUT_EPIGRAPH_NAME) continue;
            ++epigraphTerms;
            epigraphWeight = payload.cut.coeffs[i].value;
        }
        if (epigraphTerms != 1U || epigraphWeight != 1.0)
        {
            return pf_Status::failure(makeResourceError(
                pf_ErrorCodes::InvalidData,
                "An optimality cut must carry the epigraph variable once, at exactly 1."));
        }
    }

    return pf_Status::success();
}
