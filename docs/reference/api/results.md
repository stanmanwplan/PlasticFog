# Results

A solve returns a `pf.results_envelope.v1` object: the outcome, the solution, and
an account of how the answer was produced. This page documents the envelope's
declared shape in `pf_Results_Types.h` and the collector and publisher in
`pf_Results_Gateway.h` that move it between a running [constellation](../../glossary.md#constellation) and a caller.

The envelope has no `.schema.json` file. It is declared in C++, and this header
is the contract.

## One rule to read the envelope by

**Absent means "not observed", never "clean".**

The header repeats that sentence beside the fields most likely to be misread as
a clean bill of health, and states the consequence: "A reader that treats a
missing entry as 'that node was fine' has invented evidence." The two cases an
empty array cannot distinguish are "the node ran cleanly and had nothing to
relay" and "the node never came up". Only the presence of an entry is
information.

## The envelope

`pf_ResultsEnvelope` is serialized into the payload field the runtime publishes.
Its header notes one property a caller depends on: parsing never throws,
because the type is decoded inside a listener callback of the Data Distribution
Service (DDS), where an exception would cross a callback boundary. Every
failure comes back as a `pf_Status`. That is the
shared return convention of every surface here; see
[Errors and status](index.md#errors-and-status).

| Member | Signature (verbatim) | Purpose |
|---|---|---|
| `correlationId` | `std::string correlationId;` | the [campaign](../../glossary.md#campaign) this envelope answers |
| `overallProblemId` | `std::uint64_t overallProblemId = 0U;` | the problem's runtime id |
| `scope` | `std::string scope = "overall";` | who is speaking: `"overall"`, `"rmp"`, `"subproblem:<id>"`, or `"node:<id>"` |
| `isFinal` | `bool isFinal = true;` | false for an interim envelope |
| `status` | `pf_SolveStatus status = pf_SolveStatus::Unknown;` | the terminal outcome |
| `objectiveValue` | `double objectiveValue = 0.0;` | the objective as reported |
| `bestBound` | `double bestBound = 0.0;` | the best bound |
| `gap` | `double gap = 0.0;` | the gap between them |
| `wallSeconds` | `double wallSeconds = 0.0;` | wall-clock duration |
| `rounds` | `std::uint32_t rounds = 0U;` | how many rounds ran |
| `primalValues` | `std::vector<pf_ResultsVariable> primalValues;` | the solution, as name/value pairs |
| `primalValuesTruncated` | `bool primalValuesTruncated = false;` | the payload cap bound |
| `degradedBlocks` | `std::vector<pf_ResultsDegradation> degradedBlocks;` | the blocks whose child gave no usable answer in a round ([degraded block](../../glossary.md#degraded-block)) |
| `diagnostics` | `std::vector<std::string> diagnostics;` | free-text diagnostics |
| `substitutedBlocks` | `std::vector<pf_ResultsSubstitution> substitutedBlocks;` | blocks priced by substitution rather than by their service |
| `serviceErrors` | `std::vector<pf_ResultsServiceError> serviceErrors;` | structured failures that reached the application as data |
| `producerServiceId` | `std::uint64_t producerServiceId = 0U;` | "Producer identity, for auditing" |
| `paradigm` | `std::string paradigm;` | the paradigm this envelope was produced under |
| `feasibilityCuts` | `int feasibilityCuts = 0;` | [feasibility cuts](../../glossary.md#feasibility-cut), under a resource paradigm |
| `optimalityCuts` | `int optimalityCuts = 0;` | [optimality cuts](../../glossary.md#optimality-cut), under a resource paradigm |
| `perNode` | `std::vector<pf_ResultsNodeProvenance> perNode;` | each node's own account of what it did |
| `localBlocks` | `std::vector<pf_ResultsLocalBlock> localBlocks;` | blocks this master priced in its own process by designation; written only where there are any |
| `contract` | `std::string contract;` | the conditions an optimum was proved under (`app<tol>`, `shipped_models`); empty, and not written, where there are none |

A value the solve did not produce has no number. The [results document](../../glossary.md#results-document) writes
it as `null`: read `objectiveValue`, `bestBound`, and `gap` each on its own,
and take a `0.0` for a real zero. On the wire the envelope keeps `0.0` in the
member and lists the absent fields in its last diagnostic
(`absent=bestBound,gap`); the application translates, and its console prints
`none` for them. In the results document, `provenance.pricing` says how the
blocks were priced.

Seven members answer questions about the envelope rather than carrying data:

| Member | Signature (verbatim) | Purpose |
|---|---|---|
| `toJson` | `pf_JsonValue toJson() const;` | the envelope as a JSON value |
| `serialize` | `std::string serialize() const;` | "Deterministic compact JSON, suitable for the wire" |
| `parse` | `static pf_Status parse(const std::string& payload, pf_ResultsEnvelope& output);` | decode a payload; a failed status on malformed input |
| `degraded` | `bool degraded() const noexcept` | true when `degradedBlocks` is not empty |
| `pricingDistributed` | `bool pricingDistributed() const noexcept` | true when no block was substituted; false when any block was |
| `pricingProvenance` | `const char* pricingProvenance() const noexcept` | the wire spelling: `"distributed"` or `"mixed"` |
| `toSummaryText` | `std::string toSummaryText() const;` | "One-line human summary for operator output" |

`pricingDistributed()` is the one-line question to ask: false means at least
one block was priced on a [stand-in](../../glossary.md#stand-in) rather than by
its subproblem service. It counts substitution records, including any the
payload cap shed, so it stays false when the list was cut.

The cut counts matter under a resource paradigm and are not decoration:
"'Optimal' from a Benders master is a claim that the loop closed its gap, and the
cut counts are what let a reader tell a genuine closure from a master that never
received a single cut and declared its unconstrained relaxation optimal".

### Version stability

The schema version string is a constant:

```cpp
inline constexpr const char* PF_RESULTS_ENVELOPE_SCHEMA_VERSION = "pf.results_envelope.v1";
```

The version moves only if a field becomes mandatory or an existing field
changes its type or meaning. Every optional field is emitted only when set, so
an envelope that uses none of them serializes to the same bytes as one whose
producer does not know them.

## Terminal status

```cpp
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
```

Two free functions convert it: `const char* pf_SolveStatusToString(pf_SolveStatus
status) noexcept;` and `pf_SolveStatus pf_SolveStatusFromString(const
std::string& text) noexcept;`.

`Optimal` is a claim about the problem the definition states. A block priced on its master's own copy in
place of its service (a [stand-in](../../glossary.md#stand-in)) means the
campaign solved the definition with that copy in the block's place, so the
answer claims no proof of the original problem: where the search would say
`Optimal`, the envelope says `Feasible` and the results document `unproven`,
and its diagnostics name the services stood in for (`stand_in=`). The
provenance arrays below say which blocks and why. [Reading an
answer](../../guide/reading-an-answer.md) gives every status and proof word
with the exit status beside it.

The results document carries one more word at its head, `proofStatus`:
`proven`, `proven_under_contract`, `unproven`, or `none`, with the envelope's
`contract` beside the second. A node's record below has a `proofStatus` of its own, in other words,
`proved` or `unproven` (a third word, `not_applicable`, is reserved and never
written): the two vocabularies differ in spelling (a [known issue](../../known-issues.md#two-vocabularies-of-proof)).

## Per-node provenance

A tree can compose price-directed and resource-directed levels, and a root "does
not and must not know how its children solved". So each master populates its own
entry, and the root aggregates the entries it can see — from relayed statuses and
from a child's own envelope when that child was named by
`execution.results.returnScopes`.

| Member | Signature (verbatim) | Purpose |
|---|---|---|
| `nodePath` | `std::string nodePath;` | "'overall' for the root; otherwise 'subproblem:<serviceId>[/...]'" |
| `paradigm` | `std::string paradigm;` | "The paradigm this node drove DOWNWARD: 'price_directed' \| 'resource_directed'" |
| `status` | `pf_SolveStatus status = pf_SolveStatus::Unknown;` | "This node's own terminal status, as it reported it" |
| `innerTruncated` | `bool innerTruncated = false;` | true when this node's inner loop stopped on a bound rather than on convergence |
| `substitutedBlocks` | `std::vector<pf_ResultsSubstitution> substitutedBlocks;` | "Blocks THIS node substituted, in this node's own block numbering" |
| `degradedBlocks` | `std::vector<pf_ResultsDegradation> degradedBlocks;` | the blocks of this node whose child gave no usable answer in a round |
| `hasGap` | `bool hasGap = false;` | whether this node produced a gap at all |
| `gap` | `double gap = 0.0;` | that gap, emitted only when `hasGap` |
| `engine` | `std::string engine;` | "The engine that actually solved here, as the solver reported it" |
| `terminationStatus` | `std::string terminationStatus;` | "The engine's own terminal status string, unnormalized" |
| `proofStatus` | `std::string proofStatus;` | "'proved' \| 'unproven' \| 'not_applicable'. Empty is NOT OBSERVED" |

`hasGap` exists so that a node that never produced a bound reports nothing rather
than zero: "writing 0.0 would claim it closed one".

`proofStatus` is the sharpest case of the absent-means-not-observed rule.
"`unproven` and 'not observed' are DIFFERENT facts, and only the first is
something a node said". The vocabulary is closed, and because the decode runs on
a listener thread, a word this build does not recognize is dropped to empty
rather than propagated.

The two vocabularies in play are deliberately different, and the header explains
which question each answers: an envelope's `scope` says which `returnScopes`
entry this envelope is answering, spelled `node:<logicalNodeId>`; a `perNode`
entry's `nodePath` says where in the *running* tree something happened, spelled
in [service ids](../../glossary.md#service-id). Only the second can be produced by a root that observed a node
solely through a relayed status, "because a relay carries service ids and not
node ids".

Three helpers make the node-scope spelling safe to construct and parse, and the
header notes why the prefix is checked rather than assumed: a node id is
written by an operator, and a scope string is parsed on a listener thread.

| Member | Signature (verbatim) | Purpose |
|---|---|---|
| `pf_NodeScopePath` | `std::string pf_NodeScopePath(const std::string& logicalNodeId);` | "'node:<logicalNodeId>'. An empty id yields an empty string, never 'node:'" |
| `pf_ScopeIsNodePath` | `bool pf_ScopeIsNodePath(const std::string& scope);` | "True when scope is a 'node:<id>' path with a non-empty id" |
| `pf_NodeIdFromScopePath` | `std::string pf_NodeIdFromScopePath(const std::string& scope);` | "The logical node id inside a node path; empty when scope is not one" |

The two scope constants are `PF_RESULTS_SCOPE_OVERALL` (`"overall"`) and
`PF_RESULTS_SCOPE_NODE_PREFIX` (`"node:"`).

## What happened to a block

Two records describe a block that was not priced the way the topology says it
should have been. They are separate types because they are separate facts.

`pf_ResultsDegradation` is one block whose child gave no usable answer in a
round. It carries `blockId`, `subproblemServiceId`, and a `reason`: the child
did not answer in time (`reply_timeout`); its answer was empty, lost, or a
reported failure (`empty_reply`, `reply_lost`, `child_reported_state`); the
request or the column could not be built or sent (`request_build_failed`,
`publish_failed`, `column_build_failed`, `block_mapping_inconsistent`); a block
priced in the master's own process failed (`local_infeasible`,
`local_solve_failed`); or the child was lost or never ready (`peer_lost`,
`children_not_ready`, with the child's `host`). The
envelope's diagnostics say what became of the block: it was priced on a
stand-in, it stayed on the columns its master already held, or its [failure
policy](../../glossary.md#failure-policy) ended the campaign. Without the record the only evidence would be a
line in the master's own output.

`pf_ResultsSubstitution` is one block priced by substitution under a stated
failure policy. Substitution is the default for a leaf below a price-directed
parent. Below a resource-directed parent, for a child that is itself a [mid](../../glossary.md#mid), and
for children not ready when the campaign starts, the default is to end the
campaign, so such an answer carries no substitution ([Pause, resume, stop, and
related commands](../../guide/pause-resume.md)).

| Member | Signature (verbatim) | Purpose |
|---|---|---|
| `blockId` | `int blockId = -1;` | the block, in this node's numbering |
| `subproblemServiceId` | `std::uint64_t subproblemServiceId = 0U;` | the service that should have priced it |
| `cause` | `std::string cause;` | "'reply_timeout' \| 'write_failure' \| 'reported_failure' \| 'paused' \| 'stopped'" |
| `mechanism` | `std::string mechanism = "dip_cbc_fallback";` | "What was done instead" |
| `policy` | `std::string policy;` | "The effective policy that produced the substitution" |
| `firstRound` | `int firstRound = -1;` | "The pricing round in which this block was first substituted" |
| `roundSkipped` | `bool roundSkipped = false;` | whether the block is skipped now |
| `roundsSkipped` | `int roundsSkipped = 0;` | how many rounds it was skipped for |
| `reincludedAtRound` | `int reincludedAtRound = -1;` | "the round in which a Paused-cause skip was CLEARED, or -1 if it never was" |

Substitution is never a proof. The copy a master prices is the definition's
statement of the block, not the service's model: for a block whose data is
replicated it may be close, and for a block whose data exists only on the
remote node it may not be. So an answer over a substituted block is never
`Optimal`, and the record says which block it was and why.

A substituted block is not published to again for the rest of the solve, which
"turns one reply timeout per round into one per solve at the cost of foreclosing
mid-solve recovery", and the skip is recorded so that a reader of the results
can see that trade was made. One cause reverses: a `paused` peer is expected to come back, so its
skip is cleared when the subproblem resumes, while the record itself survives.
Reading `roundSkipped` alone answers "is it skipped now"; the pair
(`roundsSkipped`, `reincludedAtRound`) answers "what happened".

## Structured failures

`pf_ResultsServiceError` is "One structured failure that reached the application
as data rather than as silence."

| Member | Signature (verbatim) | Purpose |
|---|---|---|
| `originServiceId` | `std::uint64_t originServiceId = 0U;` | which service produced it |
| `category` | `std::string category;` | the error category string |
| `code` | `std::string code;` | the error code string, for example `"transport.timeout"` |
| `scope` | `std::string scope;` | `"overall"`, `"rmp"`, or a `subproblem:<id>[/subproblem:<id>]*` path |
| `iterCount` | `std::uint32_t iterCount = 0U;` | the iteration it arrived at |
| `detail` | `std::string detail;` | free text |

`scope` is a path rather than a single origin "so a nested-decomposition abort
can name its route from the root".

## Payload bounds

Two constants are applied at the publishing site, so that a large solution
cannot produce a sample the transport will not carry:

```cpp
inline constexpr std::size_t PF_RESULTS_MAX_PRIMAL_VALUES = 50000U;
inline constexpr std::size_t PF_RESULTS_MAX_PAYLOAD_BYTES = 8U * 1024U * 1024U;
```

These are distinct from the presentation filter an author writes. The header
says which is which: `execution.results.variableFilter` "is a presentation filter
applied by the submitting app; these bounds are what actually protect the wire".

## Collecting results

`pf_Results_Gateway.h` declares the app-side collector, the node-side publisher,
and the container that holds one campaign's arrivals.

`pf_CampaignResults` is "Everything that arrived for one campaign correlation
ID": `haveFinal` and the root `overall` envelope, `subproblemResults`,
`interim`, `nodeResults` for the non-root masters named by `returnScopes`,
`serviceErrors`, and a `nacked` flag with its record.

The `nacked` flag short-circuits a wait that has become pointless: it is true
"when a status with scope 'overall' and a validation or transport category
arrived BEFORE any result", which means the submission was rejected or could not
be distributed, "instead of letting the application sit out its full results
timeout for an answer that was never going to come".

`serviceErrors` is populated "whether or not a result ever arrives, which is the
point: the case this channel exists for is the one where no result is coming".

### `pf_ResultsCollector`

Fed by the results listener, it demultiplexes envelopes by correlation id and
completes a waitable gate when the final `"overall"` envelope arrives. The header
states the concurrency contract: every member is thread-safe, because
envelopes arrive on a listener thread while the submitting thread waits.

| Member | Signature (verbatim) | Purpose |
|---|---|---|
| `expect` | `void expect(const std::string& correlationId);` | "Registers interest in a correlation ID before publishing the problem" |
| `onEnvelope` | `void onEnvelope(const pf_ResultsEnvelope& envelope);` | "Accepts one decoded envelope. Unknown correlation IDs are ignored" |
| `onServiceStatus` | `void onServiceStatus(const std::string& correlationId, const pf_ResultsServiceError& serviceError);` | accept one status record |
| `waitForFinal` | `bool waitForFinal(const std::string& correlationId, std::chrono::seconds timeout, pf_CampaignResults& output, std::size_t expectedNodeScopes = 0U, std::chrono::milliseconds settleWindow = std::chrono::milliseconds(0));` | block until the final `"overall"` envelope arrives or the timeout expires |
| `decode` | `static pf_Status decode(const pfMessenger::OVERALL_RESULTS& message, pf_ResultsEnvelope& output);` | "Decodes a wire message into an envelope. The wire's routing fields override any duplicates inside the payload" |

`onServiceStatus` has one deliberate exception to the ignore-unknown rule: a
record whose correlation id is empty "is delivered to every waiting campaign",
because a producer that never received one — a service rejecting a submission
before it has parsed a correlation id — "would have no other way to reach the
only application that is waiting, and dropping those records would silently
re-create the very silence this channel removes".

`waitForFinal` returns true only when a final envelope was received, and the
output is filled either way with whatever accumulated. When at least one non-root
scope was expected, the wait continues for a bounded settle window after the
root's envelope, "because a mid publishes from its own process on its own
schedule; the root's answer is not evidence that the mid's has landed". The
return value does not depend on that window: a campaign whose mid never answers
still returns true with the root's result and carries no entry for that node.
The header's rule for that case is "ABSENT means not observed".

The window's ceiling is declared beside the envelope:

```cpp
inline constexpr std::chrono::milliseconds PF_RESULTS_NODE_SETTLE_WINDOW{2000};
```

It is "A ceiling, not a delay. The wait exits the instant every expected scope is
in hand, so a healthy campaign pays one poll interval."

### `pf_ResultsPublisher`

The node-side publisher, called by [solver managers](../../glossary.md#solver-manager) at a terminal solve state.
"A failed results write is reported and swallowed: losing a result must not kill
a solve service that has already done the work."

| Member | Signature (verbatim) | Purpose |
|---|---|---|
| `setWriter` | `void setWriter(pfMessenger::OVERALL_RESULTSDataWriter* writer_ptr);` | install the writer |
| `publish` | `pf_Status publish(std::uint64_t recipient, const pf_ResultsEnvelope& envelope);` | encode and publish to the return-to service id, applying the payload caps first |
| `applyPayloadCaps` | `static void applyPayloadCaps(pf_ResultsEnvelope& envelope);` | apply both bounds, setting `primalValuesTruncated` and appending a diagnostic when either binds |

Two free functions read the routing options the submitting app minted:

| Member | Signature (verbatim) | Purpose |
|---|---|---|
| `pf_Results_FindReturnTo` | `bool pf_Results_FindReturnTo(pf_Commands& commands, std::uint64_t& returnToServiceId);` | the return-to service id |
| `pf_Results_FindCorrelationId` | `bool pf_Results_FindCorrelationId(pf_Commands& commands, std::string& correlationId);` | the campaign correlation id |

Both return false when the option is absent, as it is for a submission that
mints neither.

## Beyond one run

An envelope is what one run returns. The [Workbench](../../glossary.md#workbench) keeps them: each run's own
results document is ingested into a persistent, hierarchy-aware results plane,
one row per envelope the document carries, each stored as the document carried
it.
Ingestion parses that document rather than reading a wire, and the `results.query`
and `results.follow` verbs read it back. See
[Workbench reference](../../guide/workbench.md) and
[Files & artifacts](../data/artifacts.md).
