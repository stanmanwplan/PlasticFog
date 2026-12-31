//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
//  pf_ResourceEnvelope_Types -- the semantic payloads carried by the
//  RESOURCE_ALLOCATION and RESOURCE_RESPONSE topics (ruling D9).
//
//  DDS-free by construction, exactly as pf_Results_Types is: it depends on
//  pf_Error.h, pf_Json.h and the standard library. That is what lets the
//  round-trip and the malformed-input rejection be unit-tested without
//  standing up a constellation, and what lets the Benders master link the
//  encoder without linking the generated wire types.
//
//  WHY TWO SCHEMA VERSIONS AND NOT ONE. The allocation and the cut travel in
//  opposite directions and are produced by different code with different
//  failure modes. A single "pf.resource.v1" would have made a master that
//  emitted a cut-shaped object indistinguishable, at the decoder, from a
//  subproblem that emitted an allocation-shaped one; the two names make that
//  a rejection rather than a silently empty structure.
//

#pragma once

#include "pf_Error.h"
#include "pf_Json.h"

#include <cstdint>
#include <string>
#include <vector>

/** Canonical schema identifier for the master -> subproblem payload. */
inline constexpr const char* PF_ALLOCATION_SCHEMA_VERSION = "pf.allocation.v1";

/** Canonical schema identifier for the subproblem -> master payload. */
inline constexpr const char* PF_CUT_SCHEMA_VERSION = "pf.cut.v1";

/** The name an optimality cut gives the epigraph variable: the one coefficient of the row that is no allocated
 *  column's. */
inline constexpr const char* PF_CUT_EPIGRAPH_NAME = "pf_theta";

/** The payloadKind spellings carried in the typed wire field. */
inline constexpr const char* PF_PAYLOAD_KIND_ALLOCATION = "allocation";
inline constexpr const char* PF_PAYLOAD_KIND_FEASIBILITY_CUT = "feasibility_cut";
inline constexpr const char* PF_PAYLOAD_KIND_OPTIMALITY_CUT = "optimality_cut";
inline constexpr const char* PF_PAYLOAD_KIND_NO_CUT = "no_cut";

/**
 * One linking-variable value the master has pinned for this round.
 *
 * The name is the MODEL's name for the variable, not a column index: the
 * master and the subproblem are separate processes compiled from separate
 * models, and a column index means nothing across that boundary. Both sides
 * resolve names through their own .tbl-derived name -> index map.
 */
struct pf_AllocationValue
{
    std::string name;
    double value = 0.0;
};

/**
 * The master -> subproblem payload: what this child is allowed to consume this
 * round.
 *
 * thetaUpperBound is OPTIONAL and is present only when the master wants the
 * child to know the epigraph bound it is currently working against. It is a
 * diagnostic for the child, never an input to the cut: a cut derived from a
 * bound the master supplied would be circular.
 */
struct pf_AllocationPayload
{
    std::string schemaVersion = PF_ALLOCATION_SCHEMA_VERSION;
    std::vector<pf_AllocationValue> values;

    bool hasThetaUpperBound = false;
    double thetaUpperBound = 0.0;

    /**
     * The campaign this allocation belongs to: the submission token of the master's module, which the child's answer
     * echoes (pf_CutPayload::campaign) so that the master takes only an answer to this campaign's request. Optional
     * and appended: on the wire "campaign", written only when set; empty for a module that carries no token.
     */
    std::string campaign;

    pf_JsonValue toJson() const;
    std::string serialize() const;

    /**
     * Decodes a payload. Returns a failed pf_Status on malformed input and
     * leaves output unspecified. Never throws: this runs inside a DDS listener
     * callback on the service path, where an exception would cross a callback
     * boundary.
     */
    static pf_Status parse(const std::string& payload, pf_AllocationPayload& output);

    /** Looks a name up; returns false when the allocation does not carry it. */
    bool find(const std::string& name, double& value) const noexcept;
};

/** Which family a returned cut belongs to. */
enum class pf_CutKind
{
    None,        // the subproblem had nothing to add this round
    Feasibility, // the allocation admits no recourse; cut off that allocation
    Optimality   // the allocation is feasible; bound the epigraph variable
};

const char* pf_CutKindToString(pf_CutKind kind) noexcept;
pf_CutKind pf_CutKindFromString(const std::string& text) noexcept;

/** One coefficient of a returned cut, named in the MASTER's vocabulary. */
struct pf_CutCoefficient
{
    std::string name;
    double value = 0.0;
};

/**
 * A formal cut, expressed as a linear row over the master's variables.
 *
 * The sense is spelled explicitly rather than being implied by the family,
 * because the two families are written in opposite directions in different
 * textbooks and an implicit convention is exactly the kind of sign error the
 * hand-computed unit test exists to catch. See pf_BendersCuts.h, which
 * documents the one convention this build uses and derives both families
 * under it.
 */
struct pf_Cut
{
    std::vector<pf_CutCoefficient> coeffs;
    double rhs = 0.0;
    std::string sense = ">=";   // "<=" | ">="

    /** True when every field is populated well enough to install as a row. */
    bool wellFormed() const noexcept;
};

/**
 * The subproblem -> master payload.
 *
 * recourseCost is present only for an optimality cut. It is the subproblem's
 * own objective at the allocation, and it is what the master adds up across
 * children to form the incumbent UPPER bound -- so an absent or wrong value
 * does not merely degrade the answer, it breaks the convergence test. It is
 * therefore optional in the schema and REQUIRED by the master for an
 * optimality cut. The decoder reports its ABSENCE (rather than defaulting it
 * to zero, which would be indistinguishable from a genuinely free recourse),
 * and pf_ValidateCut() is what refuses to let an optimality cut travel
 * without one.
 */
struct pf_CutPayload
{
    std::string schemaVersion = PF_CUT_SCHEMA_VERSION;
    pf_CutKind kind = pf_CutKind::None;
    pf_Cut cut;

    bool hasRecourseCost = false;
    double recourseCost = 0.0;

    std::vector<std::string> diagnostics;

    /**
     * The sending child's PROVABLE recourse
     * floor: its objective constant plus min(c*lb, c*ub) per objective column
     * (Z52's arithmetic, pf_ObjectiveFloorOverBounds). Optional and appended:
     * absent means UNKNOWN (hasRecourseFloor false); -infinity means the child
     * has an unbounded negative direction, named by
     * recourseFloorUnboundedColumn. On the wire: "recourseFloor" is a number,
     * or null for -infinity, beside "recourseFloorUnboundedColumn".
     */
    bool hasRecourseFloor = false;
    double recourseFloor = 0.0;
    std::string recourseFloorUnboundedColumn;

    /**
     * False when the feasibility cut came from a ray whose row
     * signs are materially inconsistent: not a Farkas certificate, sent for
     * the record and never installed by the master. Optional and appended: on
     * the wire "certificate": false, written only when false; absent means true.
     */
    bool certificate = true;

    /**
     * The campaign of the allocation this cut answers, echoed from it (pf_AllocationPayload::campaign): a master
     * takes the cut only for a request of the same campaign. Optional and appended: on the wire "campaign", written
     * only when set; empty where the allocation carried none.
     */
    std::string campaign;

    pf_JsonValue toJson() const;
    std::string serialize() const;
    static pf_Status parse(const std::string& payload, pf_CutPayload& output);

    /** The payloadKind spelling for the typed wire field. */
    const char* payloadKind() const noexcept;
};

/**
 * Validation, separate from parsing.
 *
 * parse() answers "is this JSON of the right shape"; validate() answers "is
 * this usable". The two are separate calls because a subproblem must be able
 * to REPORT a malformed cut it received rather than merely fail to decode it,
 * and because the master installs a row only after the second question is
 * answered -- installing a degenerate row (no coefficients, a NaN rhs, an
 * unknown sense) would corrupt the master LP rather than fail visibly.
 */
pf_Status pf_ValidateAllocation(const pf_AllocationPayload& payload);
pf_Status pf_ValidateCut(const pf_CutPayload& payload);

/**
 * Caps applied at the publishing site, mirroring PF_RESULTS_MAX_*: what
 * actually protects the wire is a bound, not a filter declared in a document.
 */
inline constexpr std::size_t PF_RESOURCE_MAX_VALUES = 50000U;
inline constexpr std::size_t PF_RESOURCE_MAX_PAYLOAD_BYTES = 8U * 1024U * 1024U;
