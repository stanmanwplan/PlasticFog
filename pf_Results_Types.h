//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include "pf_Error.h"
#include "pf_Json.h"

#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

/**
 * Canonical schema identifier carried inside every serialized envelope.
 *
 * "provenance" (ruling P3) and "serviceErrors" (ruling P4) are ADDITIVE and
 * OPTIONAL: an envelope without them decodes to an empty substitutedBlocks --
 * so pricingDistributed() reads true -- and an empty serviceErrors, which is
 * the correct reading of an envelope from a producer that could neither
 * substitute nor escalate. The version string therefore STAYS
 * "pf.results_envelope.v1". A bump would be required only if a field became
 * mandatory or an existing field changed its type or meaning; neither does.
 */
inline constexpr const char* PF_RESULTS_ENVELOPE_SCHEMA_VERSION = "pf.results_envelope.v1";

/**
 * Terminal outcome of a solve. The vocabulary deliberately mirrors the SAL
 * SolveStatus enum so this envelope can later be produced by capability
 * adapters without translation.
 */
enum class pf_SolveStatus
{
    Unknown,
    Optimal,
    Feasible,
    Infeasible,
    Unbounded,
    TimeLimit,
    IterationLimit,
    Halted,
    Error
};

const char* pf_SolveStatusToString(pf_SolveStatus status) noexcept;
pf_SolveStatus pf_SolveStatusFromString(const std::string& text) noexcept;

/** One primal variable value. Names are as the solver reports them. */
struct pf_ResultsVariable
{
    std::string name;
    double value = 0.0;
};

/**
 * One block whose pricing subproblem did not answer, so DIP priced that block
 * locally with CBC instead of using the distributed subproblem service.
 *
 * This is the visible form of a silent degradation: the solve still converges
 * and still reports an objective, but part of it is solved centrally. Without
 * this record the only evidence is a line in the RMP service's stdout.
 */
struct pf_ResultsDegradation
{
    int blockId = -1;
    std::uint64_t subproblemServiceId = 0U;
    std::string reason;   // "reply_timeout" | "empty_reply"
    /**
     * The HOST of the child this entry
     * names, as its state.module_adopted record named it (`unknown` for a child
     * that never adopted), filled by the master only when the reason is a LOST
     * or ABSENT child (`peer_lost`, `children_not_ready`); empty otherwise. The
     * codec writes it only when it is not empty and reads an absent field as
     * empty: additive, under the same envelope version string.
     */
    std::string host;
};

/**
 * One block that is priced by SUBSTITUTION rather than by its subproblem
 * service (design memo DESIGN_FAILURE_POLICY.md ruling P3).
 *
 * Substitute is not always sound, and the system must say so. For a block whose
 * data is replicated, DIP's local CBC fallback is a fair approximation; for a
 * block whose data exists ONLY on the remote node, the same substitution yields
 * a confidently wrong answer rather than a degraded one. A caller must
 * therefore never be unable to tell 5.33-with-all-blocks-priced-remotely from
 * 5.33-with-block-2-substituted.
 *
 * That distinction lives HERE and not in the solver status: pf_SolveStatus
 * Optimal is a mathematical claim about the model that is actually solved, and
 * it stays exactly as it is. Overloading it would make every existing consumer
 * of the status wrong.
 */
struct pf_ResultsSubstitution
{
    int blockId = -1;
    std::uint64_t subproblemServiceId = 0U;

    /**
     * The converged cause: "reply_timeout" | "write_failure" |
     * "reported_failure" | "paused" | "stopped".
     */
    std::string cause;

    /** What is done instead. "dip_cbc_fallback" today. */
    std::string mechanism = "dip_cbc_fallback";

    /** The effective policy that produced the substitution, e.g. "substitute". */
    std::string policy;

    /** The pricing round in which this block is first substituted. */
    int firstRound = -1;

    /**
     * Memo B5: a block resolved by Substitute is not published to again for the
     * remainder of the solve, which turns one reply timeout per round into one
     * per solve at the cost of foreclosing mid-solve recovery. Making the skip
     * visible is what keeps that trade honest.
     */
    bool roundSkipped = false;
    int roundsSkipped = 0;

    /**
     * The round in which a Paused-cause skip is CLEARED, or -1
     * if it never is.
     *
     * Memo B5's foreclosure of mid-solve recovery is right for a block whose
     * peer died and wrong for one whose peer is deliberately paused: the
     * operator who paused it is expected to resume it, and a skip that
     * outlived the pause would silently substitute a block whose real service
     * is answering again.
     *
     * So a Paused substitution's skip is REVERSIBLE. When SubproblemResumed
     * arrives the skip entry is cleared, roundSkipped goes back to false, and
     * the next round publishes to that block again. The record itself survives
     * -- provenance must still say the block is substituted while it is
     * paused, and roundsSkipped holds exactly how many rounds that gap is.
     * Reading roundSkipped alone therefore answers "is it skipped at this point", and
     * the pair (roundsSkipped, reincludedAtRound) answers "what happened".
     *
     * Only Paused clears. A reply timeout, a write failure, a reported
     * failure and a Stopped peer all keep the one-way behaviour,
     * because nothing about them says the peer is coming back.
     */
    int reincludedAtRound = -1;
};

/**
 * PROVENANCE FOR A BLOCK THAT IS PRICED IN THIS PROCESS.
 *
 * A block designated placement.local has no subproblem service: the master
 * compiled its unit at cmd_SETUP and answered its own pricing request on the
 * DIP thread. Everything downstream of that column is deliberately identical
 * to a remote block's -- the same reduced-cost vector, the same compiled unit,
 * the same buildVarForBlock() -- which is exactly why the run needs a record
 * saying it happened. WITHOUT THIS LIST A LOCAL RUN AND A REMOTE RUN PRODUCE
 * THE SAME ENVELOPE, and "which blocks were solved in-process" would only be
 * answerable from the master's stdout.
 *
 * This is NOT a degradation and NOT a substitution. Both of those say a block
 * is priced by something other than its own model; this says a block IS
 * priced by its own model, in a different process from the usual one. So
 * provenance.pricing keeps its meaning untouched -- a local block is priced by
 * the model that owns it, so a clean local run is still "distributed" -- and
 * the provenance question is answered here instead.
 *
 * ADDITIVE, on the rule every field since P3 followed: emitted only when the
 * list is non-empty, so a run that designated no local block serializes to the
 * bytes it serialized to before this existed, and the schema version stays
 * "pf.results_envelope.v1".
 */
struct pf_ResultsLocalBlock
{
    int blockId = -1;

    /**
     * The block's id, which is also the id a REMOTE arrangement of the same
     * child would use as its service id -- one namespace, one number. Spelled
     * with the field name every other block record here uses so a reader can
     * join the four arrays on it.
     */
    std::uint64_t subproblemServiceId = 0U;

    /** The engine that actually priced it: "highs" | "cbc" | "clp". */
    std::string engine;

    /**
     * How many pricing rounds this block is SOLVED locally in. A round in
     * which the local solve FAILED is not counted here -- it is counted in
     * degradedBlocks and, once its policy resolves, in substitutedBlocks,
     * exactly as a remote failure of the same block would be.
     */
    int rounds = 0;
};

/**
 * One structured failure that reached the application as data rather than as
 * silence (ruling P4, carried on the wire by the PF_SERVICE_STATUS topic).
 *
 * scope is a PATH, not a single origin, so a nested-decomposition abort can
 * name its route from the root RMP without an IDL change: "subproblem:10048"
 * flat, "subproblem:10048/subproblem:10077" nested. See memo P7.
 */
struct pf_ResultsServiceError
{
    std::uint64_t originServiceId = 0U;
    std::string category;    // pf_Error category string
    std::string code;        // pf_Error code string, e.g. "transport.timeout"
    std::string scope;       // "overall" | "rmp" | "subproblem:<id>[/subproblem:<id>]*"
    std::uint32_t iterCount = 0U;
    std::string detail;
};

/**
 * THE ORDER A LIST OF SERVICE ERRORS
 * IS EMITTED IN: sorted by scope, then by code, ties in arrival order (a
 * stable sort). Records reach a collector in DDS delivery order, which is not
 * stable when two services fail in the same round, so a list emitted in
 * arrival order says the same thing in a different order on the same input.
 * Every emission of such a list -- the RMP's envelope on both paradigms
 * (pf_RmpService_Solver_Manager::serviceErrors()) and the application's
 * results document (pf_Submit_Flow's resultsDocument()) -- goes through this
 * one function. It orders a COPY at the point of emission; a collector's own
 * record, which some readers consume in arrival order, is never reordered.
 */
void pf_SortServiceErrors(std::vector<pf_ResultsServiceError>& errors);

/**
 * The results-scope vocabulary, in one place (ruling D4).
 *
 * Three spellings already existed and are unchanged: "overall" is the root
 * master's envelope, "rmp" a master's own status, and "subproblem:<id>[/...]" a
 * path down through the pricing tree. Per-master results add a fourth,
 * "node:<logicalNodeId>", and it deliberately does NOT reuse the subproblem
 * path: a scope names WHO IS SPEAKING, and a mid named by
 * execution.results.returnScopes speaks as the master of its own subtree, not
 * as one of its parent's pricing blocks. Sharing the spelling would make a
 * mid's own envelope indistinguishable from a status about the block its parent
 * prices, which are two different facts about two different faces of one node.
 *
 * The prefix is checked rather than assumed everywhere, because a node id is
 * operator-authored and a scope string is parsed on a DDS listener thread.
 */
inline constexpr const char* PF_RESULTS_SCOPE_OVERALL = "overall";
inline constexpr const char* PF_RESULTS_SCOPE_NODE_PREFIX = "node:";

/** "node:<logicalNodeId>". An empty id yields an empty string, never "node:". */
std::string pf_NodeScopePath(const std::string& logicalNodeId);

/** True when scope is a "node:<id>" path with a non-empty id. */
bool pf_ScopeIsNodePath(const std::string& scope);

/** The logical node id inside a node path; empty when scope is not one. */
std::string pf_NodeIdFromScopePath(const std::string& scope);

/**
 * One node's own account of what it did, in a COMPOSED decomposition
 * (ruling D4/D12).
 *
 * ABSENT means "not observed", never "clean".
 *
 * That sentence is the whole contract and it is deliberately the harshest
 * reading available. A tree can compose price-directed and resource-directed
 * levels, and the root does not and must not know how its children solved --
 * that is the DCP composition invariant. So the root can only report what is
 * RELAYED to it or what arrived in a child's own envelope, and a node that said
 * nothing produces no entry at all. A reader that treats a missing entry as
 * "that node is fine" has invented evidence: the two cases the array cannot
 * distinguish are "the node ran cleanly and had nothing to relay" and "the node
 * never came up". Only the presence of an entry is information.
 *
 * Each master populates its OWN entry. A mid's entry describes the mid: the
 * paradigm it drove DOWNWARD, whether its inner loop is truncated by an
 * iteration bound, and which of ITS children it substituted or ran degraded.
 * The root aggregates the entries it can see -- from relayed statuses and from
 * child envelopes when a child is named by execution.results.returnScopes --
 * and adds its own.
 *
 * nodePath is the SERVICE-PATH vocabulary pf_ResultsServiceError::scope uses --
 * "overall" for the root, "subproblem:<serviceId>[/subproblem:<serviceId>]*"
 * below it -- and deliberately NOT the "node:<logicalNodeId>" spelling an
 * envelope's scope carries. The two answer different questions:
 *
 *   envelope.scope        which returnScopes entry is this envelope answering?
 *                         The operator wrote a node id, so the answer is one.
 *   perNode[].nodePath    where in the RUNNING tree did this happen?
 *
 * Only the second can be produced by a root that observed a node solely through
 * a relayed status, because a relay carries service ids and not node ids. Since
 * a mid spells its own entry with exactly the segment it prepends to its own
 * failures, the root's aggregated entry for that mid and the mid's own
 * self-entry carry the SAME string and merge rather than duplicate.
 */
struct pf_ResultsNodeProvenance
{
    /** "overall" for the root; otherwise "subproblem:<serviceId>[/...]". */
    std::string nodePath;

    /** The paradigm this node drove DOWNWARD: "price_directed" | "resource_directed". */
    std::string paradigm;

    /** This node's own terminal status, as it reported it. */
    pf_SolveStatus status = pf_SolveStatus::Unknown;

    /**
     * True when this node's INNER loop stopped on a bound rather than on
     * convergence -- innerSolvePolicy bounded_iterations at a price mid, or the
     * round cap at a resource mid. A truncated inner solve still returns a
     * usable column; it is simply not a converged one, and the parent is
     * entitled to know which it got.
     */
    bool innerTruncated = false;

    /** Blocks THIS node substituted, in this node's own block numbering. */
    std::vector<pf_ResultsSubstitution> substitutedBlocks;

    /** Blocks THIS node priced locally after a failure. */
    std::vector<pf_ResultsDegradation> degradedBlocks;

    /**
     * Blocks THIS node priced IN ITS OWN PROCESS by designation
     * (placement.local), in this node's own block numbering.
     *
     * A mid reports its own, and it has to: locality is a property of the
     * binding between a node and ITS child, so a root cannot know that a mid
     * priced one of the mid's children in-process. That is the composition
     * invariant this struct opens with, read forward -- the same reason
     * substitutedBlocks and degradedBlocks are per-node rather than aggregated.
     *
     * Additive on the terms every field here follows: emitted only when
     * non-empty.
     */
    std::vector<pf_ResultsLocalBlock> localBlocks;

    /**
     * This node's own gap, when it has one. Emitted only when hasGap is true:
     * a node that never produced a bound has no gap, and writing 0.0 would
     * claim it closed one.
     */
    bool hasGap = false;
    double gap = 0.0;

    //----------------------------------------------------------------------
    // Additive provenance. The envelope version string is
    // "pf.results_envelope.v1" on the rule this file states: a bump
    // would be required only if a field became mandatory or an existing one
    // changed meaning, and neither happens here.
    //
    // ABSENT means "not observed", never "clean".
    //
    // That is the same sentence the struct's own contract opens with, and it
    // is repeated here because these three fields are the ones most likely to
    // be read as a clean bill of health. An empty engine does not mean the
    // node ran on no engine; an empty terminationStatus does not mean it
    // terminated normally; and proofStatus is the sharpest case of all --
    // "unproven" and "not observed" are DIFFERENT facts, and only the first is
    // something a node said. A reader that collapses them has invented
    // evidence.
    //
    // One contract, so both paradigms serialize the same shape, and every one
    // of them is emitted only when non-empty.
    //----------------------------------------------------------------------

    /** The engine that actually solved here, as the solver reported it. */
    std::string engine;

    /** The engine's own terminal status string, unnormalized. */
    std::string terminationStatus;

    /** "proved" | "unproven" | "not_applicable". Empty is NOT OBSERVED. */
    std::string proofStatus;
};

/**
 * The canonical results envelope, JSON-serialized into the OVERALL_RESULTS
 * payload field.
 *
 * Parsing never throws: this type is decoded inside a DDS listener callback,
 * where an exception would cross a callback boundary. Every failure comes back
 * as a pf_Status.
 */
struct pf_ResultsEnvelope
{
    // Correlation and routing
    std::string correlationId;
    std::uint64_t overallProblemId = 0U;
    std::string scope = "overall";      // "overall" | "rmp" | "subproblem:<id>"
    bool isFinal = true;

    // Outcome -- THE CONTRACT. The
    // same on both paradigms, price (publishOverallResults) and resource
    // (publishResourceResults).

    /** The terminal verdict. It is what carries the meaning when a number cannot. */
    pf_SolveStatus status = pf_SolveStatus::Unknown;

    /**
     * The incumbent's objective in a produced or decoded envelope when
     * marksAbsent("objectiveValue") is false. A marked field carries a 0.0
     * wire placeholder, not a value. A sparse primalValues list can be empty
     * for a real zero incumbent; its length does not determine value presence.
     */
    double objectiveValue = 0.0;

    /** The proven bound when finite; otherwise 0.0. */
    double bestBound = 0.0;

    /**
     * The relative gap; 0.0 when either the objective or the bound is absent.
     * pf_RelativeGap.h is the one definition:
     * |objective - bound| / max(1.0, |objective|), so a ZERO objective with a
     * distinct bound is an open gap, not a closed one. Both paradigms publish
     * this value; the Benders loop's own convergence test is not
     * published here.
     */
    double gap = 0.0;

    /** The campaign's setup + solve wall time, in seconds, on both paradigms. */
    double wallSeconds = 0.0;

    /**
     * The number of pricing rounds (price) or Benders rounds (resource) the
     * campaign ran; 0 only for a campaign that ran no round.
     */
    std::uint32_t rounds = 0U;

    // Solution
    std::vector<pf_ResultsVariable> primalValues;
    bool primalValuesTruncated = false;

    /**
     * THE ZERO-OPTIMUM RULE: whether an INCUMBENT IS ACCEPTED.
     *
     * The list above cannot answer that question, because the solution-output
     * block drops zero coordinates: a problem whose integer optimum is the
     * ORIGIN has an accepted incumbent and an EMPTY list, and
     * pfApplyAbsentRule reading the list's emptiness therefore withholds a
     * correct objective of zero (ic01/ic02/ic03, whose z_IP is 0, and five of
     * the nine exposed reference variants). This flag is the fact itself,
     * carried beside the list.
     *
     * NEVER ON THE WIRE: pfApplyAbsentRule runs at the producing service,
     * before publication, so no codec reads or writes this field and an
     * envelope serializes to exactly the bytes it would without it.
     *
     * Default false, and read only under the switch, so an inherited run takes
     * exactly the branch it takes today.
     */
    bool incumbentAccepted = false;

    // Diagnostics
    std::vector<pf_ResultsDegradation> degradedBlocks;
    std::vector<std::string> diagnostics;

    /**
     * The applicable contract terms under which this envelope's optimum is proved: `app<tol>` and/or
     * `shipped_models`. Multiple terms are separated by semicolons and all apply; empty means no contract.
     * Emitted only when set: an envelope that does not carry it serializes to exactly the bytes it had,
     * and one from a build without the field decodes to empty.
     */
    std::string contract;

    /**
     * THE PRODUCER'S HOSTING FIGURES at the moment it published this envelope
     * (pf_Hosting.h): its peak resident memory and peak PSS in MB, the rate
     * of its host's clock (CLOCK_MONOTONIC over CLOCK_MONOTONIC_RAW since the
     * process began; 1 on a host whose clock runs true) and what its
     * discovery announces in bytes per second. A master sets them on every
     * envelope it publishes; they are what a placement of the tree can be
     * computed from. Additive and emitted only when set, under `hosting` as
     * memory_peak_mb, memory_peak_pss_mb, clock_rate and
     * discovery_bytes_per_s: an envelope that does not carry them serializes
     * to exactly the bytes it had, and one from a build without them decodes
     * to hostingPresent false.
     */
    bool hostingPresent = false;
    double memoryPeakMb = 0.0;
    double memoryPeakPssMb = 0.0;
    double clockRate = 0.0;
    double discoveryBytesPerS = 0.0;

    // Provenance (ruling P3). ADDITIVE: the envelope version string stays
    // "pf.results_envelope.v1" because every field below is optional on the
    // wire and an envelope written without them decodes exactly as it did
    // before. A version bump would be required only if a field became
    // mandatory or an existing one changed meaning; neither happens here.
    //
    // pricingDistributed() is the one-line question a caller should ask:
    // false means at least one block is NOT priced by its subproblem service.
    std::vector<pf_ResultsSubstitution> substitutedBlocks;

    /**
     * How many substitution records the payload cap
     * SHED from substitutedBlocks (pf_ResultsPublisher::applyPayloadCaps()).
     * The wire carries it as a diagnostic marker,
     * `substitutionsTruncated=<n>`. The public envelope parser restores
     * this field from that marker, so direct clients and the DDS gateway
     * answer the same provenance question. 0 when nothing is shed.
     */
    std::size_t substitutionsTruncated = 0U;

    /**
     * How many per-node entries that said `unproven` the payload cap shed with
     * the per-node provenance (pf_ResultsPublisher::applyPayloadCaps()). The
     * wire carries it as a marker, `nodesUnproven=<n>`, among the diagnostics
     * the cap keeps. The public envelope parser restores it from that marker.
     * 0 when no such entry is shed.
     */
    std::size_t unprovenNodesShed = 0U;

    // Structured failures that travelled app-ward as data (ruling P4).
    std::vector<pf_ResultsServiceError> serviceErrors;

    // Producer identity, for tracing
    std::uint64_t producerServiceId = 0U;

    /**
     * Ruling P3 extended to the paradigm. provenance.paradigm, and the
     * cut accounting that only means anything under it.
     *
     * EMPTY BY DEFAULT, AND EMITTED ONLY WHEN SET, which is the whole point:
     * a price-directed envelope must serialize to exactly the bytes it
     * would without this field, because those bytes are what
     * the pf002g sentinel and every results.json assertion compare. So this is
     * not "a field that is empty on the price path", it is a field the price
     * path does not write at all.
     *
     * Under a resource paradigm the two counts are not decoration. "Optimal"
     * from a Benders master is a claim that the loop closed its gap, and the
     * cut counts are what let a reader tell a genuine closure from a master
     * that never received a single cut and declared its unconstrained relaxation
     * optimal.
     */
    std::string paradigm;
    int feasibilityCuts = 0;
    int optimalityCuts = 0;

    /**
     * Ruling D4 extended to a COMPOSED tree. Per-node provenance, on
     * exactly the terms every additive field before it landed on: EMITTED ONLY
     * WHEN NON-EMPTY, so a flat price envelope serializes to the identical byte
     * sequence it produced before this field existed. The schema version stays
     * "pf.results_envelope.v1" -- the additive rule is unchanged, because this
     * field is optional on the wire, no existing field changed meaning, and an
     * envelope written by an earlier build decodes to an empty vector.
     *
     * An empty vector reads as "nothing is observed", NOT as "every node is
     * clean". See pf_ResultsNodeProvenance.
     */
    std::vector<pf_ResultsNodeProvenance> perNode;

    /**
     * WHICH BLOCKS THIS MASTER PRICED IN ITS OWN PROCESS.
     *
     * Additive on exactly the terms perNode above is, and for the same
     * measured reason: an all-remote run must serialize to the identical byte
     * sequence it would without this field, because those bytes are
     * what the pf002g sentinel and every results.json assertion compare. So
     * this is not "a field that is empty on an all-remote run", it is a field
     * an all-remote run does not write at all.
     *
     * An empty list reads as "no block is designated local", which for this
     * one field is not the usual not-observed caveat: the master that writes
     * the envelope is the same process that would have done the local solve,
     * so it knows. A MID's local blocks are in ITS OWN perNode entry, not here.
     */
    std::vector<pf_ResultsLocalBlock> localBlocks;

    pf_JsonValue toJson() const;

    /** Deterministic compact JSON, suitable for the wire. */
    std::string serialize() const;

    /**
     * Decodes a payload. Returns a failed pf_Status on malformed input and
     * leaves output unspecified; callers on service paths must report and
     * continue rather than terminate.
     */
    static pf_Status parse(const std::string& payload, pf_ResultsEnvelope& output);

    /** True when any block is priced locally because a subproblem failed. */
    bool degraded() const noexcept { return !degradedBlocks.empty(); }

    /**
     * Ruling P3's distinguishability question, answered in one call. True only
     * when every block is priced by its own subproblem service; false when any
     * block is substituted. Serialized as provenance.pricing =
     * "distributed" | "mixed".
     */
    bool pricingDistributed() const noexcept
    {
        // A count, never a text search -- a list the cap
        // emptied still counts its shed records.
        return substitutedBlocks.empty() && substitutionsTruncated == 0U;
    }

    /**
     * Did a node of this answer say `unproven`: an entry that arrived, or one
     * the payload cap shed (unprovenNodesShed)? An answer's proof word reads
     * this, never the per-node list alone: a list the cap emptied says nothing,
     * and nothing is not `proven`.
     */
    bool anyNodeUnproven() const noexcept
    {
        if (unprovenNodesShed > 0U) return true;
        for (const pf_ResultsNodeProvenance& node : perNode)
        {
            if (node.proofStatus == "unproven") return true;
        }
        return false;
    }

    /**
     * Does this envelope mark `field` (objectiveValue, bestBound or gap) ABSENT:
     * is it named by an `absent=<field>,...` diagnostic? The wire carries a
     * number for all three; a marked one is not a value the solve produced, and
     * whoever shows it -- the results document, the console -- shows no number.
     */
    bool marksAbsent(const std::string& field) const
    {
        for (const std::string& note : diagnostics)
        {
            if (note.compare(0U, 7U, "absent=") != 0) continue;
            std::size_t at = 7U;
            while (at <= note.size())
            {
                const std::size_t comma = note.find(',', at);
                const std::size_t end = (comma == std::string::npos) ? note.size() : comma;
                if (note.compare(at, end - at, field) == 0) return true;
                if (comma == std::string::npos) break;
                at = comma + 1U;
            }
        }
        return false;
    }

    /** The provenance.pricing wire spelling. */
    const char* pricingProvenance() const noexcept
    {
        return pricingDistributed() ? "distributed" : "mixed";
    }

    /** One-line human summary for operator output. */
    std::string toSummaryText() const;
};

/**
 * Caps applied at the publishing site so a large solution cannot produce a DDS
 * sample the transport will not carry. The variable filter declared in
 * pf.problem_definition.v1 (execution.results.variableFilter) is a presentation
 * filter applied by the submitting app; these bounds are what actually protect
 * the wire.
 */
inline constexpr std::size_t PF_RESULTS_MAX_PRIMAL_VALUES = 50000U;
inline constexpr std::size_t PF_RESULTS_MAX_PAYLOAD_BYTES = 8U * 1024U * 1024U;

/**
 * Ruling D4. How long the submitting application keeps listening for
 * non-root scopes AFTER the root's final envelope has already arrived.
 *
 * A ceiling, not a delay. The wait exits the instant every expected scope is
 * in hand, so a healthy campaign pays one poll interval; the full window is
 * only ever spent when a named master is not going to answer, and in that case
 * the campaign still succeeds and the document simply carries no entry for it.
 * Two seconds is generous against a same-host DDS publish and small against
 * the results timeout it sits inside.
 */
inline constexpr std::chrono::milliseconds PF_RESULTS_NODE_SETTLE_WINDOW{2000};
