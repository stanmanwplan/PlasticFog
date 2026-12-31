//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include "pf_Error.h"
#include "pf_Json.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>
#include <limits>

// THE LARGEST SERVICE ID
// THE TREE STORES, spelled once. Every carrier holds an id as a 64-bit
// unsigned integer or as decimal text, but the service registry keeps it as a
// SQLite INTEGER (sqlite3_int64), so an id above 2^63-1 is negative inside
// SQL. The codec refuses one where it is read
// (placement.service_id_out_of_range); the client's explicit and local arms
// (pf_Submit_Flow.cpp) and the registry (pf_RegistryQueryHandler::
// isRepresentableId()) read this same constant.
inline constexpr std::uint64_t kMaxServiceId =
    static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());

inline constexpr const char* PF_PROBLEM_DEFINITION_SCHEMA_VERSION =
    "pf.problem_definition.v1";
inline constexpr const char* PF_PROBLEM_UPDATE_SCHEMA_VERSION =
    "pf.problem_update.v1";
inline constexpr const char* PF_PROBLEM_COMMAND_SCHEMA_VERSION =
    "pf.problem_command.v1";
inline constexpr const char* PF_LEGACY_RF_PROBLEM_PACKAGE_SCHEMA_VERSION =
    "rf.problem_package.v1";
inline constexpr const char* PF_LEGACY_PF_PROBLEM_PACKAGE_SCHEMA_VERSION =
    "pf.problem_package.v1";

enum class pf_ProblemInput_DiagnosticLevel
{
    Warning,
    Error,
    // An ADVISORY, printed `advisory [<code>] ...`. It is
    // neither an error nor a warning -- errorCount(), warningCount() and
    // hasWarnings() all exclude it -- so it changes no exit status. The
    // reviewer's own new advisories use it (solver.options_inert,
    // engine.master_relaxation), and so does the coverage.* advisory.
    Advisory
};

struct pf_ProblemInput_Diagnostic
{
    pf_ProblemInput_DiagnosticLevel level = pf_ProblemInput_DiagnosticLevel::Error;
    std::string pointer;
    std::string code;
    std::string message;
};

class pf_ProblemInput_Report
{
public:
    void warning(std::string pointer, std::string code, std::string message);
    void error(std::string pointer, std::string code, std::string message);
    void advisory(std::string pointer, std::string code, std::string message);

    bool ok() const noexcept;
    bool hasWarnings() const noexcept;
    std::size_t errorCount() const noexcept;
    std::size_t warningCount() const noexcept;
    const std::vector<pf_ProblemInput_Diagnostic>& diagnostics() const noexcept;
    std::string toText() const;
    void clear() noexcept;

private:
    std::vector<pf_ProblemInput_Diagnostic> m_Diagnostics;
};

enum class pf_ProblemInput_DocumentKind
{
    ProblemDefinition,
    ProblemUpdate,
    ProblemCommand
};

enum class pf_ProblemNodeRole
{
    Master,
    Mid,
    Subproblem
};

enum class pf_DecompositionParadigm
{
    PriceDirected,
    ResourceDirected
};

enum class pf_DecompositionBinding
{
    DantzigWolfe,
    Lagrangian,
    Benders,
    PrimalSubgradient
};

enum class pf_ServiceRole
{
    PriceMaster,
    PriceSubproblem,
    ResourceMaster,
    ResourceSubproblem
};

/**
 * Where a role's solve runs.  'gpu' is a definition-level assertion only: the
 * current runtime executes CPU solvers, so a GPU selection is carried through
 * the schema, stamped on the graph, and refused at submit by the compatibility
 * ratchet (see pf_ProblemGraph_Builder).
 */
enum class pf_SolverKind
{
    Cpu,
    Gpu
};

/**
 * The solver engine a service role uses.  Only symphony, dip, clp, and cbc are
 * linked into the current services; the remaining members are legal schema-wise
 * and produce a runtime-compatibility note rather than a validation error, so a
 * definition written for a later runtime still round-trips today.
 */
enum class pf_SolverEngine
{
    Symphony,
    Dip,
    Clp,
    Cbc,
    Highs,
    CuOpt,
    Custom
};

enum class pf_SourceKind
{
    Inline,
    File
};

enum class pf_DataDistribution
{
    AllNodes,
    PerServiceId,
    LocalOnly
};

enum class pf_CouplingDiscoveryMode
{
    AuthoringConvention,
    SideDeclaration
};

enum class pf_CouplingKind
{
    Variable,
    Constraint,
    Resource
};

enum class pf_PromotionRole
{
    Origin,
    PassThrough,
    Terminus
};

enum class pf_ProblemUpdateMode
{
    JsonPatch,
    MergePatch,
    Replace
};

enum class pf_InterruptDirective
{
    Auto,
    Always,
    Never
};

/**
 * Control verbs of the pf.problem_command.v1 document.  'halt' is the immediate
 * form of 'stop'; both are legal against any node.  'request_results' asks a
 * master-side node to publish what it currently holds.
 */
enum class pf_ProblemCommandVerb
{
    Start,
    Pause,
    Resume,
    Stop,
    Halt,
    RequestResults,
    // Change limits of a running campaign,
    // addressed to nodes, service instances or templates.
    Patch
};

struct pf_ProblemTextSource
{
    pf_SourceKind kind = pf_SourceKind::Inline;
    std::string inlineText;
    std::string file;

    // SHA-256 of the resolved bytes.  Input documents may omit it; the codec
    // computes it whenever content is resolved and emits it in canonical JSON.
    // When supplied, it pins the resource and is validated whenever the bytes
    // are resolved; offline/non-resolving callers defer that byte check.
    std::string sha256;

    // Resolved content is populated by the codec.  For an inline source it is
    // identical to inlineText; for a file source it is the bounded file data.
    std::string resolvedContent;
    std::string resolvedPath;
};

/**
 * THE PER-BINDING LIMITS.
 *
 * Three waits a document may bound, each optional:
 *   replyTimeoutSeconds  the PARENT's wait for this binding's reply, in
 *                        [1, 86400] (the clamp; default of last resort
 *                        PF_SUBPROB_REPLY_TIMEOUT_SECONDS on the parent)
 *   readinessSeconds     this MASTER's wait for its children to adopt, in
 *                        [1, 3600] (default: the key pf.hosting.ready_timeout_s)
 *   innerIterationBound  this MID's inner pricing rounds, >= 1 (default the
 *                        document's execution.innerSolvePolicy and bound)
 *
 * Declared on a binding's solver (with perServiceId, the instance override),
 * or on a resources.models entry, the template default every binding naming
 * the model inherits. Resolved per key: instance, else binding, else model,
 * else the environment (or the document) -- pf_ProblemInput::resolveLimits().
 *
 * 'present' (on pf_SolverLimits) and 'limitsPresent' (on the model) are the
 * byte-stability contract: the block is emitted into canonical JSON only when
 * the document carried one, so a definition without one keeps its canonical
 * bytes.
 *
 * Two TIME limits join them, each in
 * [1, 86400] and resolved as the three are:
 *   engineTimeLimitSeconds  a LEAF's engine, per pricing solve (stamped on the
 *                           leaf's own module, read by its engine wrapper)
 *   innerTimeLimitSeconds   a MID's inner campaign (stamped on the mid's
 *                           master module, filed as DIP's TimeLimit, bounded
 *                           by the mid's remaining budget)
 * Neither has a default of last resort: undeclared, nothing is limited.
 *
 * A MASTER's pricing-call ceiling joins them, in [1, 1000000000] and
 * resolved as the others are:
 *   pricingCallCeiling      the pricing calls a MASTER's module may make (a
 *                           mid's count runs across its inner campaigns),
 *                           stamped on EVERY master's module, the root's and
 *                           each mid's, and applied where the master adopts
 *                           it; undeclared, the module keeps its own default
 *                           (pf_Rmp_Module.h, 10000)
 */
struct pf_LimitValues
{
    bool hasReplyTimeoutSeconds = false;
    std::uint32_t replyTimeoutSeconds = 0U;
    bool hasReadinessSeconds = false;
    std::uint32_t readinessSeconds = 0U;
    bool hasInnerIterationBound = false;
    std::uint64_t innerIterationBound = 0U;
    bool hasEngineTimeLimitSeconds = false;
    std::uint32_t engineTimeLimitSeconds = 0U;
    bool hasInnerTimeLimitSeconds = false;
    std::uint32_t innerTimeLimitSeconds = 0U;
    bool hasPricingCallCeiling = false;
    std::uint64_t pricingCallCeiling = 0U;
};

struct pf_ProblemModelSpec
{
    std::string id;
    std::string language = "zimpl";
    pf_ProblemTextSource source;
    pf_JsonValue metadata = pf_JsonValue::object();
    // The template default every binding naming this model inherits
    // (resources.models.<id>.limits; no perServiceId). Emitted only when present.
    bool limitsPresent = false;
    pf_LimitValues limits;
};

struct pf_ProblemDataSpec
{
    std::string id;
    std::string format = "zimpl_data";
    pf_DataDistribution distribution = pf_DataDistribution::AllNodes;
    pf_ProblemTextSource source;
    pf_JsonValue metadata = pf_JsonValue::object();
};

struct pf_PlacementQuery
{
    std::string type;
    std::uint32_t count = 1U;
    std::vector<std::string> requireCapabilities;
    bool availableOnly = true;
    std::string selection = "any";
};

/**
 * Local processes the submitting side starts and OWNS for one binding, rather
 * than binding to services that already exist.  'options' is opaque by
 * contract: its shape belongs to the launcher, exactly as pf_SolverSpec's
 * options belong to the engine.
 *
 * The supervisor starts and OWNS these processes, so a spawn placement
 * executes: pf_Conductor_Supervisor spawns per pf_Conductor_DeployPlan.
 */
struct pf_SpawnPlacement
{
    std::uint32_t count = 1U;
    pf_JsonValue options = pf_JsonValue::object();
};

/**
 * Where a role's solve runs.  Exactly one mode is populated.
 *
 * Auto holds an ORDERED list of alternatives tried in turn.  Each alternative
 * is a pf_PlacementSpec of its own, and the codec guarantees none of them is
 * itself Auto: a list of lists has no defined try order, so nesting is refused
 * by name rather than flattened.  The recursion is a vector of an incomplete
 * type, which is well defined and keeps one type describing one concept.
 *
 * All four modes execute: the supervisor spawns and owns processes, and Auto
 * has its try-in-order path.
 *
 * LOCAL is the fifth mode.  It answers the same question
 * the other four answer -- "where does this role's solve run" -- with "in the
 * parent master's own process", so it takes the one placement-resolution path
 * rather than adding a second axis beside it.  It binds NO service, and what
 * it carries instead is localBlockId: the integer that names the block inside
 * the models and in every report, exactly as a service id names a remote
 * block.  Downstream that id flows through every channel a service id flows
 * through (the block plan's substring match, subprobs.data, the reply table,
 * the failure-policy table, the status scope), which is what keeps the feature
 * small.
 *
 * THE MODE IS APPENDED, never inserted: the enumerator order is not
 * serialized anywhere, and appending keeps every existing switch's arms on the
 * values they always had.
 */
struct pf_PlacementSpec
{
    enum class Mode
    {
        Explicit,
        Query,
        Spawn,
        Auto,
        Local
    };

    Mode mode = Mode::Explicit;
    std::vector<std::uint64_t> explicitServiceIds;
    pf_PlacementQuery query;
    pf_SpawnPlacement spawn;
    std::vector<pf_PlacementSpec> alternatives;

    // Populated only when mode == Local.  Zero is not a legal block id and is
    // refused at parse, so a nonzero value is exactly "this binding is local".
    std::uint64_t localBlockId = 0U;
};

/**
 * Solver selection for one service role.  The engine default is role-derived
 * (pf_ProblemInput::defaultSolverEngineFor); the codec materializes it in the
 * canonical document exactly as it materializes every other defaulted field, so
 * a document that omits 'solver' and one that states the role default emit the
 * same bytes and therefore the same content hash.
 */
/**
 * What a role's answer must CERTIFY, and what to do when it cannot.
 *
 * 'present' is the whole of the byte-stability contract: the block is emitted
 * into canonical JSON only when the document carried one, so a definition
 * written before this field existed canonicalizes to exactly the bytes it
 * always did.  Everything inside it is defaulted, so a present block is
 * canonicalized in full and two spellings of the same guarantee hash alike.
 *
 * A certificate-bearing guarantee is ACCEPTED here and EXECUTED at run time,
 * proved by run_engines.sh --lane pfe-certify and --lane pfe-fallback.  The
 * two SEMANTIC refusals beside it stand.
 */
/**
 * THE CERTIFICATION POLICY, CARRIED.
 *
 * solver.guarantee.certification.policy names WHEN an unproven emptiness claim
 * is certified: 'always' inline, 'terminal_only' at the candidate-terminal
 * interception alone, or 'sampled' with probability sampleRate per claim.
 * All three are accepted and executed, so the block reaches the runtime.
 *
 * 'present' is the whole of the byte-stability contract, exactly as
 * pf_SolverGuarantee's and pf_SolverSpeculation's are: the block is emitted
 * into canonical JSON only when the document carried one, so every definition
 * written before this member existed canonicalizes to the bytes it always did.
 */
struct pf_SolverCertification
{
    bool present = false;

    // always | terminal_only | sampled.  Defaulted to the one mode that is
    // semantically identical to the block being absent, so a present block
    // that names nothing else still means what an absent one means.
    std::string mode = "always";

    // Meaningful only when mode == "sampled", where the codec requires it and
    // refuses a rate outside (0, 1].  The pairing rule is SEMANTIC and never
    // retires, in both directions.
    bool hasSampleRate = false;
    double sampleRate = 0.0;

    // Document-carried, and that is the whole point: the draw stream is
    // pf_CertificationDraw(seed, subproblemId, roundIndex), so no runId,
    // wall-clock reading, process id or address enters it and two runs of one
    // document under one seed sample identically.  Optional, default 0.
    std::uint64_t seed = 0U;

    /**
     * THE RIDER TIMEOUT, CARRIED.
     *
     * A member, because onExhaustion 'fail_run' parses and the rule that an
     * accepting path no test can reach is forbidden REQUIRES a member to hold
     * what it accepts.
     *
     * THREE VALUE FIELDS AND ONE PRESENCE FLAG, which is the hasSampleRate /
     * sampleRate shape above rather than a new one: the block is OPTIONAL
     * inside a certification that is itself optional, and 'hasRiderTimeout' is
     * what keeps an absent block from being materialized into canonical bytes.
     * The whole of the byte-stability contract is still 'present' one level up;
     * this flag is that same contract one level down.
     *
     * DETECTION AND RESPONSE ARE DIFFERENT QUESTIONS, and the names keep them
     * apart exactly as docs/design/rider_timeouts.md s3 does:
     * riderDeadlineSeconds and riderRetries belong to DETECTION and are exact;
     * riderOnExhaustion belongs to RESPONSE and is the only one a future
     * implementation is allowed to make evidence-sensitive.
     *
     * WHAT READS THEM: the detector, the retry loop, the fail_run response,
     * the failure record and the evidence seam (pf_DecompApp.cpp), which
     * consume exactly the values this member holds.
     */
    bool hasRiderTimeout = false;
    double riderDeadlineSeconds = 0.0;
    std::uint64_t riderRetries = 0U;
    std::string riderOnExhaustion;
};

/**
 * Whether the engine of this
 * registry name can report a PROOF status -- caps().proofStatuses -- which is
 * what a certifying engine must do. A TABLE, because the codec cannot link the
 * engine registry; pf_BendersMaster_Tests compares it with every registered
 * engine's caps(), so the two cannot drift silently. Any other name (dip,
 * custom) has no adapter and therefore no proof: false, the safe direction.
 */
inline bool pf_EngineNameProvesStatuses(const std::string& engineName)
{
    return engineName == "clp" ||
           engineName == "cbc" ||
           engineName == "highs" ||
           engineName == "symphony";
}

struct pf_SolverGuarantee
{
    bool present = false;
    std::string requirement = "exact_required";
    std::string onUncertifiedAction = "refuse";

    // The certification policy this guarantee declares.
    // Absent unless the document carried a 'certification' block.
    pf_SolverCertification certification;

    // Meaningful only when onUncertifiedAction == "fallback", where it is
    // required.  The engine must itself be legal for the binding's role: a
    // fallback onto an engine the role cannot run is a fallback that would
    // fail the moment it is taken.
    bool hasFallbackEngine = false;
    pf_SolverEngine fallbackEngine = pf_SolverEngine::Clp;
};

/**
 * SPECULATIVE FARMING -- how many candidate columns this binding's engine is
 * asked to propose per pricing round, and how the round's reduced-cost vector
 * is perturbed to produce them.
 *
 * 'present' is the whole of the byte-stability contract, exactly as
 * pf_SolverGuarantee's is: the block is emitted into canonical JSON only when
 * the document carried one, so every definition written before this member
 * existed canonicalizes to the bytes it always did.
 *
 * CARRIAGE BESIDE THE MACHINERY THAT READS IT. The farm EXECUTES, so the
 * values have a reader -- pf_DecompApp::solveRelaxedAll()'s K-exchange loop,
 * reached through the pf.solver.speculation.<subprobServiceId>.* attributes
 * pf_ProblemGraph_Builder stamps on the PARENT master module -- and a field
 * with a reader is a field canonical bytes must not lose.
 *
 * Legality is unchanged and is enforced in pf_ProblemInput.cpp: a block is
 * legal ONLY at a priceSubproblem and only under an engine reporting the lp
 * capability.  Both rules are semantic document errors and neither retires.
 */
struct pf_SolverSpeculation
{
    bool present = false;

    // The farm size K the document asked for: one TRUE exchange (k = 1) plus
    // K-1 perturbed ones.  Required when the block is present; 2 <= K <= 16.
    std::uint32_t columns = 0U;

    // c'_i = c_i * (1 + epsilon * u_i), with u_i in [-1, 1).  Required, and
    // strictly inside (0, 1).
    double epsilon = 0.0;

    // Document-carried, and that is the whole point: no runId, wall-clock
    // reading, process id or address enters the farm's PRNG, so two runs of
    // one document under one seed farm identically.  Optional, default 0.
    std::uint64_t seed = 0U;
};

struct pf_SolverLimits
{
    bool present = false;
    pf_LimitValues values;
    // The instance override, keyed by a service id the binding is placed on.
    // The codec cannot see a query placement resolve, so an id the binding is
    // not placed on is refused by the builder (limits.service_id_not_placed).
    std::map<std::uint64_t, pf_LimitValues> perServiceId;
};

/** Where a resolved limit came from (the deep review's and the waits' word). */
enum class pf_LimitSource
{
    Environment,
    Document,
    Model,
    Binding,
    Instance
};

struct pf_ResolvedLimit
{
    // False: nothing in the document declares it, and the wait takes its
    // default of last resort (Environment, or Document for the inner bound).
    bool declared = false;
    std::uint64_t value = 0U;
    pf_LimitSource source = pf_LimitSource::Environment;
};

struct pf_ResolvedLimits
{
    pf_ResolvedLimit replyTimeoutSeconds;
    pf_ResolvedLimit readinessSeconds;
    pf_ResolvedLimit innerIterationBound;
    pf_ResolvedLimit engineTimeLimitSeconds;   // undeclared = no limit
    pf_ResolvedLimit innerTimeLimitSeconds;    // undeclared = no limit
    pf_ResolvedLimit pricingCallCeiling;       // undeclared = the module's own default
};

struct pf_SolverSpec
{
    pf_SolverKind kind = pf_SolverKind::Cpu;
    pf_SolverEngine engine = pf_SolverEngine::Dip;
    pf_JsonValue options = pf_JsonValue::object();
    pf_SolverGuarantee guarantee;
    pf_SolverSpeculation speculation;
    pf_SolverLimits limits;
};

struct pf_ProblemServiceBindingSpec
{
    pf_ServiceRole role = pf_ServiceRole::PriceMaster;
    std::string modelRef;
    pf_PlacementSpec placement;
    std::vector<std::string> dataRefs;
    pf_SolverSpec solver;
    pf_JsonValue metadata = pf_JsonValue::object();
};

struct pf_ProblemNodeSpec
{
    std::string id;
    pf_ProblemNodeRole role = pf_ProblemNodeRole::Subproblem;
    std::uint32_t level = 0U;
    std::map<pf_ServiceRole, pf_ProblemServiceBindingSpec> services;
    pf_JsonValue metadata = pf_JsonValue::object();
};

struct pf_PromotionSpec
{
    std::string id;
    pf_PromotionRole role = pf_PromotionRole::PassThrough;
};

struct pf_CouplingDeclaration
{
    std::string couplingKey;
    pf_CouplingKind kind = pf_CouplingKind::Variable;
    std::string parentSymbol;
    std::string childSymbol;
    std::string ownerNodeId;
    std::string valueType = "continuous";
    std::optional<pf_PromotionSpec> promotion;
    pf_JsonValue metadata = pf_JsonValue::object();
};

struct pf_ProblemBoundarySpec
{
    std::string id;
    std::string parentNodeId;
    std::string childNodeId;
    pf_DecompositionParadigm paradigm = pf_DecompositionParadigm::PriceDirected;
    pf_DecompositionBinding binding = pf_DecompositionBinding::DantzigWolfe;
    pf_CouplingDiscoveryMode couplingMode = pf_CouplingDiscoveryMode::AuthoringConvention;
    std::vector<pf_CouplingDeclaration> couplingDeclarations;
    pf_JsonValue options = pf_JsonValue::object();
    pf_JsonValue metadata = pf_JsonValue::object();
};

struct pf_ProblemResultsSpec
{
    std::string returnMode = "overall";
    std::string output = "results.json";
    std::uint32_t waitSeconds = 600U;
    std::vector<std::string> variableFilter;
    bool interimProgress = false;

    // Which nodes report results.  "overall" means the root node's master, and
    // is the default.  Any other entry names a node that carries a master-side
    // service role; that master publishes its own scope's envelope in addition,
    // and the results document carries every scope in nodeResults
    // (pf_ProblemGraph_Builder.cpp; tests/e2e/run_nested.sh --scopes-lane).
    std::vector<std::string> returnScopes{"overall"};
};

struct pf_ProblemExecutionSpec
{
    // The OUTER cap, stamped by pf_ProblemGraph_Builder on the ROOT
    // master only as pf.execution.max_iterations, and only when positive.  On
    // a price root it caps the root's pricing rounds per node (DIP
    // TotalPriceItersLimit, with ALPS nodeLimit 0 so the stop is terminal); on
    // a resource root it caps the Benders rounds.  Zero sets no cap from the
    // document (a resource root keeps its built-in 100-round limit,
    // pf_BendersMaster.h).  A stopped run reports iteration_limit and pf_App
    // exits 10.  DIP always
    // completes Phase I and one Phase II round, so a root that converges
    // within those reports optimal whatever the cap.  A mid's inner campaign is
    // governed by innerSolvePolicy, never by this.
    std::uint64_t maxIterations = 0U;

    // Wall-clock limit on the root master's solve, stamped the
    // same way as pf.execution.time_limit_seconds: DIP TimeLimit on a price
    // root, a round-boundary check on a resource root.  Zero means unlimited.
    // A stopped run reports time_limit and pf_App exits 10.
    double timeLimitSeconds = 0.0;
    double convergenceTolerance = 1.0e-6;
    std::string innerSolvePolicy = "converged";

    // Bound for innerSolvePolicy == "bounded_iterations".  Zero means unset,
    // which the parser refuses for that policy: a bounded campaign with no
    // bound names a limit it cannot apply.  Ignored by the other policies.
    std::uint64_t innerIterationBound = 0U;
    pf_ProblemResultsSpec results;
    pf_JsonValue metadata = pf_JsonValue::object();
};

/**
 * Warm-start policy for a repeated run.  'cold' is the only defined fallback:
 * a warm start that cannot be carried is started cold, and there is no third
 * answer.  Stating it rather than implying it keeps the block readable.
 */
struct pf_RunSpecWarmStart
{
    std::string policy = "carry_when_compatible";
    std::string fallback = "cold";
};

/** When a repeated run stops on its own. */
struct pf_RunSpecStop
{
    std::uint32_t consecutiveFailures = 3U;

    // Optional hard ceiling on total runs.  Absent is not zero: zero runs is
    // not a schedule, so the absence is carried explicitly.
    bool hasMaxRuns = false;
    std::uint32_t maxRuns = 0U;
};

/**
 * How many times a definition is solved and on what cadence.
 *
 * 'present' carries the byte-stability contract, as pf_SolverGuarantee's does:
 * the block is emitted only when the document carried one, so no existing
 * definition's canonical bytes or contentHash move.  An ABSENT runSpec and a
 * present one saying mode 'once' mean the same thing operationally and are
 * deliberately NOT the same document -- the second is an author stating a
 * choice, and a canonical form that erased the statement would erase it from
 * the hash too.
 *
 * 'once', 'counted', 'continuous' and 'interval' all execute
 * (pf_Conductor_RunScheduler.h).  'cron' and
 * 'event_triggered' are deliberately not spellable at all: a mode the schema
 * cannot express cannot be authored and then silently ignored.
 */
struct pf_RunSpec
{
    bool present = false;
    std::string mode = "once";

    // Required if and only if mode == "counted".
    bool hasCount = false;
    std::uint32_t count = 0U;

    // Required if and only if mode == "interval".
    bool hasIntervalSeconds = false;
    double intervalSeconds = 0.0;

    std::string overlap = "skip";
    pf_RunSpecWarmStart warmStart;
    pf_RunSpecStop stop;
};

/** What the submitting side streams while the solve runs. */
struct pf_ObservabilityResults
{
    bool stream = true;
    std::vector<std::string> include{"overall"};
};

/** What the submitting side does with service logs. */
struct pf_ObservabilityLogs
{
    std::string display = "none";
    bool persist = true;
};

/**
 * Streaming and log-display policy.
 *
 * Every default here DESCRIBES WHAT THE RUNTIME DOES BY DEFAULT: a block whose
 * values are all the documented defaults asks for nothing new, and the log
 * router (pf_Conductor_LogRouter.h) serves everything else.
 */
struct pf_ObservabilitySpec
{
    bool present = false;
    pf_ObservabilityResults results;
    pf_ObservabilityLogs logs;
};

/**
 * INERT identity metadata for an application catalogue: who this definition
 * is, not what it does.
 *
 * It is canonicalized and preserved through every round trip and it is NEVER
 * refused.  There is no capability behind it for the runtime to execute, so
 * there is nothing for the compatibility ratchet to withhold and no pass that
 * retires it.  Its only rule is that applicationId is a stable ID, because a
 * catalogue key that cannot be spelled in a path or a topic name is not a key.
 */
struct pf_CatalogSpec
{
    bool present = false;
    std::string applicationId;
    std::string title;
    std::vector<std::string> tags;
};

struct pf_ProblemDefinition
{
    std::string schemaVersion = PF_PROBLEM_DEFINITION_SCHEMA_VERSION;
    std::string problemId;
    std::string version = "0";
    std::uint64_t revision = 0U;
    std::string description;
    pf_JsonValue problemMetadata = pf_JsonValue::object();

    std::map<std::string, pf_ProblemModelSpec> models;
    std::map<std::string, pf_ProblemDataSpec> data;
    std::string rootNodeId;
    std::map<std::string, pf_ProblemNodeSpec> nodes;
    std::map<std::string, pf_ProblemBoundarySpec> boundaries;
    pf_ProblemExecutionSpec execution;

    // Additive top-level blocks.  Each carries its own 'present'
    // flag and is emitted into canonical JSON only when the document carried
    // it, so a definition without them keeps its canonical bytes and its
    // contentHash.
    pf_RunSpec runSpec;
    pf_ObservabilitySpec observability;
    pf_CatalogSpec catalog;

    // Canonical source document after defaults and legacy conversion.  The
    // manager updates its revision before committing a snapshot.
    pf_JsonValue canonicalDocument = pf_JsonValue::object();
    std::string sourceRoot;
    std::string contentHash;
    bool importedFromLegacyPackage = false;

    const pf_ProblemNodeSpec* findNode(const std::string& nodeId) const noexcept;
    const pf_ProblemBoundarySpec* findBoundary(const std::string& boundaryId) const noexcept;
    const pf_ProblemModelSpec* findModel(const std::string& modelId) const noexcept;
    const pf_ProblemDataSpec* findData(const std::string& dataId) const noexcept;

    std::vector<const pf_ProblemBoundarySpec*> childBoundaries(
        const std::string& nodeId) const;
    const pf_ProblemBoundarySpec* parentBoundary(
        const std::string& nodeId) const noexcept;
};

struct pf_ProblemUpdate
{
    std::string schemaVersion = PF_PROBLEM_UPDATE_SCHEMA_VERSION;
    std::string updateId;
    std::string problemId;
    std::uint64_t baseRevision = 0U;
    std::string baseContentHash;
    pf_ProblemUpdateMode mode = pf_ProblemUpdateMode::JsonPatch;
    pf_InterruptDirective interrupt = pf_InterruptDirective::Auto;
    std::string description;
    pf_JsonValue payload;
    pf_JsonValue canonicalDocument = pf_JsonValue::object();
    std::string sourceRoot;
};

/**
 * Which nodes a control command addresses.  Exactly one form is populated:
 * 'all' selects the whole tree, otherwise nodeIds names one or more nodes.
 */
struct pf_ProblemCommandTargets
{
    bool all = false;
    std::vector<std::string> nodeIds;
    // A patch's two other target forms, service instances by id
    // and templates by resources.models id (one or more of the three lists; the
    // client resolves their union against the snapshot). Emitted only when
    // named; every other verb refuses them.
    std::vector<std::uint64_t> serviceIds;
    std::vector<std::string> modelRefs;
};

/**
 * A transport-neutral control command against an already-submitted problem.
 *
 * A command parses standalone: it names its problem by ID and does not carry
 * the definition.  Semantic checks that need the topology are a separate step
 * (pf_ProblemInput::validateCommand), so a caller holding only the document can
 * still accept or reject it on shape alone.
 */
struct pf_ProblemCommand
{
    std::string schemaVersion = PF_PROBLEM_COMMAND_SCHEMA_VERSION;
    std::string commandId;
    std::string problemId;

    // Optional optimistic-concurrency pin.  When present, the executor must
    // match it against the active revision before acting.
    bool hasBaseRevision = false;
    std::uint64_t baseRevision = 0U;

    pf_ProblemCommandVerb verb = pf_ProblemCommandVerb::Start;
    pf_ProblemCommandTargets targets;
    bool applyToChildren = false;
    pf_JsonValue options = pf_JsonValue::object();

    // A patch's limits, the per-binding limits' shape and ranges, at least one,
    // no perServiceId. Emitted only for a patch.
    bool limitsPresent = false;
    pf_LimitValues limits;

    pf_JsonValue canonicalDocument = pf_JsonValue::object();
    std::string sourceRoot;
};

struct pf_ProblemInput_Document
{
    pf_ProblemInput_DocumentKind kind = pf_ProblemInput_DocumentKind::ProblemDefinition;
    pf_ProblemDefinition problem;
    pf_ProblemUpdate update;
    pf_ProblemCommand command;
};

struct pf_ProblemInput_Options
{
    pf_JsonParseOptions json;
    std::string sourceRoot;
    bool resolveExternalResources = true;
    bool allowLegacyProblemPackage = true;
    bool rejectUnknownProperties = true;
    bool checkZimplMarkers = true;
    std::size_t maxResourceBytes = 16U * 1024U * 1024U;
    std::size_t maxTopologyDepth = 64U;
};

/**
 * Codec and semantic validator for the generalized PlasticFog problem-input
 * schema.  All APIs are DDS-free and can be called from an LLM tool, a local
 * app, or an API handler.
 */
class pf_ProblemInput
{
public:
    /** The codec's rule for a stable identifier (an application id among them): one or more letters, digits,
     *  underscores, periods and hyphens. */
    static bool isStableIdentifier(std::string_view value) noexcept;

    static pf_Status parseDocumentText(
        std::string_view jsonText,
        pf_ProblemInput_Document& output,
        pf_ProblemInput_Report& report,
        const pf_ProblemInput_Options& options = pf_ProblemInput_Options());

    static pf_Status parseDocumentValue(
        const pf_JsonValue& document,
        pf_ProblemInput_Document& output,
        pf_ProblemInput_Report& report,
        const pf_ProblemInput_Options& options = pf_ProblemInput_Options());

    static pf_Status parseProblemText(
        std::string_view jsonText,
        pf_ProblemDefinition& output,
        pf_ProblemInput_Report& report,
        const pf_ProblemInput_Options& options = pf_ProblemInput_Options());

    static pf_Status parseProblemValue(
        const pf_JsonValue& document,
        pf_ProblemDefinition& output,
        pf_ProblemInput_Report& report,
        const pf_ProblemInput_Options& options = pf_ProblemInput_Options());

    static pf_Status parseUpdateText(
        std::string_view jsonText,
        pf_ProblemUpdate& output,
        pf_ProblemInput_Report& report,
        const pf_ProblemInput_Options& options = pf_ProblemInput_Options());

    static pf_Status parseUpdateValue(
        const pf_JsonValue& document,
        pf_ProblemUpdate& output,
        pf_ProblemInput_Report& report,
        const pf_ProblemInput_Options& options = pf_ProblemInput_Options());

    /**
     * Control commands parse standalone: no problem definition is required in
     * the same document, and none is consulted here.  Cross-checks against a
     * topology are validateCommand's job.
     */
    static pf_Status parseCommandText(
        std::string_view jsonText,
        pf_ProblemCommand& output,
        pf_ProblemInput_Report& report,
        const pf_ProblemInput_Options& options = pf_ProblemInput_Options());

    static pf_Status parseCommandValue(
        const pf_JsonValue& document,
        pf_ProblemCommand& output,
        pf_ProblemInput_Report& report,
        const pf_ProblemInput_Options& options = pf_ProblemInput_Options());

    /** Read either a full problem or an update from a file. */
    static pf_Status readDocumentFile(
        const std::string& fileName,
        pf_ProblemInput_Document& output,
        pf_ProblemInput_Report& report,
        pf_ProblemInput_Options options = pf_ProblemInput_Options());

    static pf_Status readProblemFile(
        const std::string& fileName,
        pf_ProblemDefinition& output,
        pf_ProblemInput_Report& report,
        pf_ProblemInput_Options options = pf_ProblemInput_Options());

    static pf_Status readUpdateFile(
        const std::string& fileName,
        pf_ProblemUpdate& output,
        pf_ProblemInput_Report& report,
        pf_ProblemInput_Options options = pf_ProblemInput_Options());

    static pf_Status readCommandFile(
        const std::string& fileName,
        pf_ProblemCommand& output,
        pf_ProblemInput_Report& report,
        pf_ProblemInput_Options options = pf_ProblemInput_Options());

    /** Convert typed structures to their canonical JSON representation. */
    static pf_JsonValue toJson(const pf_ProblemDefinition& problem);
    static pf_JsonValue toJson(const pf_ProblemUpdate& update);
    static pf_JsonValue toJson(const pf_ProblemCommand& command);

    static std::string writeProblemText(const pf_ProblemDefinition& problem, int indent = 2);
    static std::string writeUpdateText(const pf_ProblemUpdate& update, int indent = 2);
    static std::string writeCommandText(const pf_ProblemCommand& command, int indent = 2);

    static pf_Status writeProblemFile(
        const std::string& fileName,
        const pf_ProblemDefinition& problem,
        bool overwrite = true,
        bool atomicWrite = true,
        int indent = 2);

    static pf_Status writeUpdateFile(
        const std::string& fileName,
        const pf_ProblemUpdate& update,
        bool overwrite = true,
        bool atomicWrite = true,
        int indent = 2);

    static pf_Status writeCommandFile(
        const std::string& fileName,
        const pf_ProblemCommand& command,
        bool overwrite = true,
        bool atomicWrite = true,
        int indent = 2);

    /**
     * Semantic checks that need the topology a command addresses.  Shape is
     * already settled by parseCommand*; this adds the cross-document rules:
     * the command must name this problem, every target must exist, 'start' and
     * 'request_results' must address a node carrying a master-side service
     * role, and applyToChildren against targets.all is redundant but legal.
     */
    static pf_Status validateCommand(
        const pf_ProblemCommand& command,
        const pf_ProblemDefinition& problem,
        pf_ProblemInput_Report& report);

    /**
     * The ordered node list a command addresses, with each target's descendants
     * appended depth-first (pre-order) when applyToChildren is set.  Duplicates
     * are removed keeping first occurrence, so overlapping targets expand once.
     * Pure: it reads the definition and returns a list, and pf_Submit_Flow's
     * command path iterates it.
     */
    static std::vector<std::string> expandTargets(
        const pf_ProblemCommand& command,
        const pf_ProblemDefinition& problem);

    /**
     * Deterministic nonzero module ID derived from problem, element kind, and
     * stable element ID.  Graph builders still check for and resolve the rare
     * collision against all IDs in one graph.
     */
    static std::uint64_t stableId(
        const std::string& problemId,
        const std::string& elementKind,
        const std::string& elementId) noexcept;

    static const char* toString(pf_ProblemNodeRole value) noexcept;
    static const char* toString(pf_DecompositionParadigm value) noexcept;
    static const char* toString(pf_DecompositionBinding value) noexcept;
    static const char* toString(pf_ServiceRole value) noexcept;
    static const char* toString(pf_DataDistribution value) noexcept;
    static const char* toString(pf_CouplingDiscoveryMode value) noexcept;
    static const char* toString(pf_CouplingKind value) noexcept;
    static const char* toString(pf_PromotionRole value) noexcept;
    static const char* toString(pf_ProblemUpdateMode value) noexcept;
    static const char* toString(pf_InterruptDirective value) noexcept;
    static const char* toString(pf_SolverKind value) noexcept;
    static const char* toString(pf_SolverEngine value) noexcept;
    static const char* toString(pf_ProblemCommandVerb value) noexcept;

    static bool serviceRoleFromString(std::string_view text, pf_ServiceRole& value) noexcept;
    static bool solverKindFromString(std::string_view text, pf_SolverKind& value) noexcept;
    static bool solverEngineFromString(std::string_view text, pf_SolverEngine& value) noexcept;
    static bool commandVerbFromString(std::string_view text, pf_ProblemCommandVerb& value) noexcept;

    /**
     * The engine a role uses when 'solver' is absent: the engine each service
     * actually links today.  priceMaster is DIP (the decomposition driver),
     * resourceMaster is CBC, priceSubproblem is SYMPHONY, resourceSubproblem is
     * CLP.
     */
    static pf_SolverEngine defaultSolverEngineFor(pf_ServiceRole role) noexcept;

    /**
     * True for engines the current services can actually execute.
     *
     * NOT A CONSTANT for every engine. `cuopt` is
     * answered by a live probe (pf_CuOptProbe) -- its adapter is compiled in
     * unconditionally, and whether it can solve depends on a shared library
     * and a CUDA device this build never links. Every other engine is still
     * decided at compile time. See the implementation for why the probe is
     * header-only and why the same one answers on the engine side.
     */
    static bool solverEngineIsExecutable(pf_SolverEngine engine) noexcept;

    /**
     * True when the current runtime can execute this solver KIND.
     *
     * `cpu` is always executable; `gpu` is answered
     * by the same probe as `cuopt`, because this build's only GPU-capable
     * adapter IS cuopt and a `gpu` kind is a request for it by capability
     * rather than by name. It sits beside the engine predicate so that the
     * two cannot be retired independently.
     */
    static bool solverKindIsExecutable(pf_SolverKind kind) noexcept;

    /** True when the engine may be selected for this role at all. */
    static bool solverEngineAllowedForRole(
        pf_SolverEngine engine,
        pf_ServiceRole role) noexcept;

    /**
     * True when the named engine can solve a MIP.
     *
     * A CAPABILITY answer, never an availability one: the same question the
     * adapters' caps().mip answers, spelled in the codec the way the file-local
     * lp predicate beside solverEngineNameSupportsLp() is, because pf_App does
     * not link the engine layer. The reviewer reads it to refuse an LP-only
     * engine at a price leaf whose compiled block model is integral
     * (solver.engine_mip_capability_required). pf_EngineCuOpt_Loader_Tests
     * asserts it equals caps().mip for every name the registry lists. The name
     * is the registry spelling, exactly as toString() emits it; any other name
     * is false.
     */
    static bool solverEngineNameSupportsMip(const std::string& engineName) noexcept;

    static bool serviceRoleIsMasterSide(pf_ServiceRole role) noexcept;

    static pf_ServiceRole masterRoleFor(pf_DecompositionParadigm paradigm) noexcept;
    static pf_ServiceRole subproblemRoleFor(pf_DecompositionParadigm paradigm) noexcept;

    /**
     * One binding's limits for one placed service id,
     * each key resolved independently: perServiceId.<serviceId>, else the
     * binding's, else the binding's model's; undeclared otherwise (the wait
     * then takes its environment knob, or for the inner bound the document's
     * execution.innerSolvePolicy, whose source this names Document; an
     * undeclared pricing-call ceiling leaves the module's own default). A
     * serviceId of 0 skips the instance level: the codec resolves model ->
     * binding without a placement, and the builder adds the instance once the
     * placement is known.
     */
    static pf_ResolvedLimits resolveLimits(
        const pf_ProblemDefinition& problem,
        const pf_ProblemServiceBindingSpec& binding,
        std::uint64_t serviceId) noexcept;

    /** instance | binding | model | environment | document */
    static const char* toString(pf_LimitSource value) noexcept;
};
