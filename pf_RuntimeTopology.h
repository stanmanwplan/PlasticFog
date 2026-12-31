//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// The runtime-side view of a submitted problem: what each logical node IS
// (role, paradigms, solver engines, resolved placement) and what it is DOING
// (run state).  It is DDS-free and JSON round-trippable so the submitting
// application can persist it beside results.json and hand it to the schema
// layer when validating a spot update against a live solve.
//
// THE LIVE SUMMARY IS BUILT BY THE SUBMITTING APPLICATION.  The types, the
// codec, and the update rules that consume a summary live here;
// buildTopologySnapshot() in pf_Submit_Flow.cpp fills one from the definition,
// the placements it resolved and the status records it observed.  The
// shape-only skeleton fromDefinition() derives has every runState Unknown --
// which the update rules deliberately treat as "not running", as they do any
// node nothing is heard from.

#pragma once

#include "pf_ProblemInput.h"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

inline constexpr const char* PF_RUNTIME_TOPOLOGY_SCHEMA_VERSION =
    "pf.runtime_topology.v1";

/**
 * Where one logical node's services are in their lifecycle.
 *
 * Unknown is the honest default and is NOT treated as running: a summary that
 * cannot say what a node is doing must not be able to block an update by
 * accident.  A caller that wants an update blocked says Solving or Paused.
 */
enum class pf_NodeRunState
{
    Idle,
    Setup,
    Solving,
    Paused,
    Stopped,
    Failed,
    Unknown
};

struct pf_RuntimeNodeSummary
{
    std::string nodeId;
    pf_ProblemNodeRole role = pf_ProblemNodeRole::Subproblem;

    // The paradigm of the boundary ABOVE this node (absent at the root) and the
    // one shared by the boundaries BELOW it (absent at a leaf).  They may
    // differ: a mid node is legitimately a resource subproblem upward and a
    // price master downward.  D12 restricts only the downward direction to a
    // single paradigm, which is why one optional suffices here.
    std::optional<pf_DecompositionParadigm> upParadigm;
    std::optional<pf_DecompositionParadigm> downParadigm;

    std::map<pf_ServiceRole, pf_SolverSpec> enginesByRole;
    std::vector<std::uint64_t> placementServiceIds;
    pf_NodeRunState runState = pf_NodeRunState::Unknown;

    // The resources.models ids this node's bindings name
    // (a mid's two halves may name two), sorted and unique, so a patch
    // addressed to a TEMPLATE resolves to its instances from the snapshot
    // alone. Emitted only when known: a snapshot without them carries
    // none, and a patch naming modelRefs against it is refused by name.
    std::vector<std::string> modelRefs;
    bool modelRefsKnown = false;
};

struct pf_RuntimeTopologySummary
{
    std::string schemaVersion = PF_RUNTIME_TOPOLOGY_SCHEMA_VERSION;
    std::string problemId;
    std::uint64_t revision = 0U;
    std::string contentHash;

    /**
     * The campaign this snapshot is taken of, when it is taken from a live
     * submission (empty for a shape-only summary from fromDefinition()).
     *
     * It is here because a control command's REPLY has to be recognised. An
     * envelope produced by `request_results` carries the CAMPAIGN's correlation
     * ID, not the control command's, so a --command invocation that did not
     * know this string could publish the request and then fail to identify the
     * answer it caused. Emitted only when non-empty.
     */
    std::string correlationId;

    /**
     * The OverallProblem service this campaign is distributed through.
     *
     * It is NOT a node of the problem -- it is infrastructure the app requests
     * for itself -- so it appears nowhere in the node map, and yet a later
     * `pf_App --update` has to address it: a redistribution is published to
     * the same distribution service the submission used, or it reaches a
     * different constellation.
     *
     * Resolved at submit time from the registry, so recording it here is the
     * only way an invocation that does not re-run placement resolution can
     * know it. Emitted only when non-zero, so a summary written before this
     * field existed round-trips byte for byte.
     */
    std::uint64_t overallProblemServiceId = 0U;

    /**
     * The results window the
     * submission stamped on its masters (pf.results.waitSeconds) and where it
     * came from: "argument" (pf_App --wait) or "document"
     * (execution.results.waitSeconds). An update stamps the window again on
     * every master it republishes and records it in the snapshot it writes.
     * Emitted only when known (a non-empty source), so a summary without it
     * round-trips byte for byte, and an update over it stamps
     * the document's window.
     */
    std::uint64_t resultsWaitSeconds = 0U;
    std::string resultsWaitSource;

    std::map<std::string, pf_RuntimeNodeSummary> nodes;

    /**
     * The canonical problem document this summary is taken from, embedded so
     * that a later control command can be validated WITHOUT the definition
     * file.
     *
     * Why embed rather than reference a path: the snapshot is handed to
     * `pf_App --command ... --against <snapshot>` minutes or hours after the
     * submission, potentially from another directory or another machine. A
     * path would be a promise about someone else's filesystem, and a snapshot
     * whose definition has been edited since would validate a command against
     * a topology the constellation is not running. The bytes travel with the
     * summary or the guarantee is not a guarantee.
     *
     * An empty object means "not embedded"; validateCommand then has nothing
     * to check against and the command path refuses rather than guessing.
     * Emitted only when non-empty, so a summary written before this field
     * existed round-trips byte for byte.
     */
    pf_JsonValue problem = pf_JsonValue::object();

    const pf_RuntimeNodeSummary* findNode(const std::string& nodeId) const noexcept;

    /** Solving or Paused: a node whose work an update would disturb. */
    bool isRunning(const std::string& nodeId) const noexcept;
};

/**
 * ONE ADDRESSED PATCH: the master the command is sent to
 * -- the target's parent, which reads the target's reply limit (and the
 * derived bound) and relays the target's own keys to it; the root itself for
 * a root's own keys -- the target, and the limits the command carries.
 */
struct pf_PatchAddress
{
    std::uint64_t readerServiceId = 0U;
    std::string readerNodeId;
    std::uint64_t targetServiceId = 0U;
    std::string targetNodeId;
    pf_ProblemNodeRole targetRole = pf_ProblemNodeRole::Subproblem;
    pf_LimitValues limits;
};

/**
 * An instance a TEMPLATE target (modelRefs)
 * named that does not read one of the patch's keys -- skipped for that key and
 * named, where a nodeIds or serviceIds target is refused.
 */
struct pf_PatchSkip
{
    std::string nodeId;
    std::uint64_t serviceId = 0U;
    std::string key;
    pf_ProblemNodeRole role = pf_ProblemNodeRole::Subproblem;
};

/** What writeRevisionFiles() wrote: each file's outcome, the revision written, and the standing revision where a later
 *  one of the same campaign is kept (0 where this one is written). */
struct pf_RevisionArtifactsResult
{
    pf_Status topologyStatus;
    pf_Status definitionStatus;
    std::uint64_t revisionWritten = 0U;
    std::uint64_t standingRevision = 0U;
};

/** Codec for pf.runtime_topology.v1.  Every API here is DDS-free. */
class pf_RuntimeTopology
{
public:
    static pf_Status parseText(
        std::string_view jsonText,
        pf_RuntimeTopologySummary& output,
        pf_ProblemInput_Report& report,
        const pf_ProblemInput_Options& options = pf_ProblemInput_Options());

    static pf_Status parseValue(
        const pf_JsonValue& document,
        pf_RuntimeTopologySummary& output,
        pf_ProblemInput_Report& report,
        const pf_ProblemInput_Options& options = pf_ProblemInput_Options());

    static pf_Status readFile(
        const std::string& fileName,
        pf_RuntimeTopologySummary& output,
        pf_ProblemInput_Report& report,
        const pf_ProblemInput_Options& options = pf_ProblemInput_Options());

    static pf_JsonValue toJson(const pf_RuntimeTopologySummary& summary);
    static std::string writeText(const pf_RuntimeTopologySummary& summary, int indent = 2);

    static pf_Status writeFile(
        const std::string& fileName,
        const pf_RuntimeTopologySummary& summary,
        bool overwrite = true,
        bool atomicWrite = true,
        int indent = 2);

    /**
     * Does a snapshot already on disk STAND against one about to be written
     * over it: it records the same campaign of the same problem at a LATER
     * revision. An update of a running campaign writes the snapshot of its
     * new revision to the file the submission named. The submitter, when
     * its answer arrives, would otherwise put its own older revision back,
     * and the next command or update would aim at a definition and at
     * services the constellation no longer runs. A snapshot of another
     * campaign, or one that names no campaign, never stands: a new
     * submission replaces what an earlier one left.
     */
    static bool standsAgainst(
        const pf_RuntimeTopologySummary& onDisk,
        const pf_RuntimeTopologySummary& toWrite);

    /**
     * writeFile(), unless the file holds a snapshot that stands against
     * this one (standsAgainst()): then nothing is written, the status is
     * success and `standingRevision` is that snapshot's revision (0 when
     * this one is written). An absent file is created. An existing file
     * that cannot be read as a supported snapshot is preserved and its read
     * error is returned. A stable sibling lock covers comparison and replacement.
     */
    static pf_Status writeFileUnlessNewer(
        const std::string& fileName,
        const pf_RuntimeTopologySummary& summary,
        std::uint64_t& standingRevision);

    /** The snapshot and its definition under the snapshot's one lock: the standing snapshot and ITS definition where a
     *  later revision of the same campaign stands, else this summary and its own. */
    static pf_RevisionArtifactsResult writeRevisionFiles(
        const std::string& snapshotFile,
        const std::string& definitionFile,
        const pf_RuntimeTopologySummary& summary);

    /**
     * The shape half of a summary, derived from a definition: role, paradigms,
     * engines, and explicit placements.  Query placements resolve at submit and
     * are therefore left empty here, and every runState is Unknown.  The app
     * that owns the live services fills in the rest.
     */
    static pf_RuntimeTopologySummary fromDefinition(const pf_ProblemDefinition& problem);

    /**
     * Resolves a patch against a snapshot and the
     * definition it embeds, before any DDS entity: every target -- nodeIds
     * through placementServiceIds, serviceIds as placed, modelRefs through
     * every node whose binding names the model -- to one pf_PatchAddress per
     * (reader master, target), de-duplicated by service id. Refused: an
     * undeclared node id (command.node_ref), a target the snapshot does not
     * place, or a template a snapshot without modelRefs cannot resolve
     * (command.target_unknown), and a key no reader at a target reads
     * (command.patch_unread: "`<key>` is read by no node of role `<role>` at
     * `<target>`"). The reading rule: a leaf reads engineTimeLimitSeconds and
     * its parent its replyTimeoutSeconds; a Dantzig-Wolfe mid reads
     * readinessSeconds, innerIterationBound and innerTimeLimitSeconds, its
     * parent its replyTimeoutSeconds; any other master readinessSeconds, its
     * parent (if any) its replyTimeoutSeconds.
     *
     * A RESOURCE mid reads innerIterationBound
     * too (its round cap; innerTimeLimitSeconds stays Dantzig-Wolfe only). A
     * template target takes, for each key, the instances that READ it: one
     * that does not is skipped for that key and named in \p skipped (when
     * given), and the patch is refused command.patch_unread only when NO
     * instance of the template reads the key. nodeIds and serviceIds targets
     * stay strict.
     *
     * Every template that names a target is kept for it,
     * and a target that reads a key counts as a reader for EACH of them,
     * whether or not an id named it too; a target is skipped only where
     * templates alone named it. The order of the names decides nothing.
     */
    static pf_Status resolvePatch(
        const pf_ProblemCommand& command,
        const pf_ProblemDefinition& problem,
        const pf_RuntimeTopologySummary& snapshot,
        std::vector<pf_PatchAddress>& output,
        pf_ProblemInput_Report& report,
        std::vector<pf_PatchSkip>* skipped = nullptr);

    static const char* toString(pf_NodeRunState value) noexcept;
    static bool runStateFromString(std::string_view text, pf_NodeRunState& value) noexcept;
};
