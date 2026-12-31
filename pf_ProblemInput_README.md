# PlasticFog generalized problem-input support

## Purpose

This package implements the transport-neutral input layer for a future generalized PlasticFog application. It can be used by an LLM tool, a local application, an HTTP/gRPC/DDS adapter, or tests without depending on OpenDDS, COIN-OR, or SQLite.

The implementation deliberately separates four concerns:

1. **JSON transport and patching** — `pf_Json` parses and writes strict JSON and implements JSON Pointer, JSON Patch, and Merge Patch.
2. **Typed problem contract** — `pf_ProblemInput` converts JSON into validated C++ structures and writes those structures back to canonical JSON.
3. **Dynamic active-state ownership** — `pf_ProblemInput_Manager` atomically commits full definitions and spot updates, exposes immutable snapshots, and reports whether a running solve should be interrupted.
4. **Legacy graph projection** — `pf_ProblemGraph_Builder` projects a validated definition into the existing `pf_Graph` API while clearly reporting features that the runtime cannot execute (`docs/capability_statement.md` lists what it runs).

The broad YAML `ApplicationSpec` described elsewhere in the Rf_KB remains an upstream application-generation IR. This implementation extends the existing runtime Problem Package direction and therefore uses JSON for the actual problem instance delivered to a running application.

## Files

| File | Responsibility |
|---|---|
| `pf_problem_input.schema.json` | Draft 2020-12 machine-readable schema for full definitions, updates, and control commands |
| `pf_Hash.h/.cpp` | Dependency-free SHA-256 used for canonical documents and resolved resource pins |
| `pf_Json.h/.cpp` | Dependency-free JSON value, codec, pointer, patch, merge patch, canonical hashing, and file persistence |
| `pf_ProblemInput.h/.cpp` | Typed schema, legacy import, external-resource resolution, semantic validation, canonical serialization |
| `pf_ProblemInput_Manager.h/.cpp` | Thread-safe active definition, transactional updates, optimistic concurrency, change classification, observer/wait API |
| `pf_ProblemGraph_Builder.h/.cpp` | Projection into owned `pf_Graph` modules and edges |
| `pf_RuntimeTopology.h/.cpp` | Runtime-side node summary (role, paradigms, engines, placement, run state) and its JSON codec |
| `pf_runtime_topology.schema.json` | Draft 2020-12 machine-readable schema for `pf.runtime_topology.v1` |
| `pf_ProblemInput_Tests.cpp` | DDS-free unit/integration tests |
| `pf_ProblemInput_Adversarial_Tests.cpp` | Deep-topology, parser-boundary, replay-window, concurrent-CAS, resource-pin intent/drift, and observer-reentrancy tests |
| `examples/*.json` | The shipped examples, each dry-run by `pf_Examples_Conformance`: `Pf_001` and `Pf_002` (`--source-root app`), the nested mixed problem (`--source-root examples`; its models under `examples/nested_mixed/`, with the snapshot of its own submission) and its merge and spot updates (`--update ... --against examples/nested_mixed/pf_problem_nested_mixed.topology.json --source-root examples`) |

## Schema versions

### `pf.problem_definition.v1`

A complete definition contains:

- `problem`: stable problem ID, application version, manager-owned revision, description, and metadata.
- `resources.models`: named Zimpl model sources, either inline or relative file references.
- `resources.data`: optional named data resources and distribution rules.
- `topology.nodes`: logical nested-decomposition nodes.
- `topology.boundaries`: adjacent parent/child decomposition boundaries.
- `execution`: solve and result-return policy.

Every model/data `source` may contain a `sha256` field. The field is optional in authored input. When content is resolved, the codec computes SHA-256 and emits it in canonical JSON. A supplied digest is an authoritative pin and must match the resolved bytes; it is never silently replaced merely because a source locator was also edited. Callers that deliberately disable external-resource resolution retain any declared pin, but byte verification is deferred until the resource is resolved. Consequently, the problem-level `contentHash` is a 64-character SHA-256 over deterministic canonical JSON that includes the resolved resource digests.

For spot updates, a manager-generated `sha256` is treated as derived canonical state. A patch that directly changes a source's `inline` text or `file` reference may omit the digest; the manager discards only the inherited old digest, resolves the new bytes, and writes the new digest. If the update explicitly supplies or edits `sha256`, that value remains authoritative and a mismatch rejects the transaction. An unrelated patch leaves all pins intact, so changed on-disk bytes cause `source.hash_mismatch` rather than being silently absorbed. Removing a file source's digest explicitly is the supported way to request a deliberate refresh of an unchanged file reference.

A topology node may expose any combination of these explicit service roles:

- `priceMaster`
- `priceSubproblem`
- `resourceMaster`
- `resourceSubproblem`

The boundary chooses one paradigm and one compatible binding:

| Boundary paradigm | Master role | Child role | Supported bindings in the schema |
|---|---|---|---|
| `price_directed` | `priceMaster` | `priceSubproblem` | `dantzig_wolfe`, `lagrangian` |
| `resource_directed` | `resourceMaster` | `resourceSubproblem` | `benders`, `primal_subgradient` |

This explicit role model allows a mid-level node to be a resource-directed subproblem relative to its parent and a price-directed master relative to its children, or the reverse.

**Downward-paradigm uniformity (v1).** All of one node's CHILD boundaries must carry the same paradigm. A node that masters some children price-directed and others resource-directed is a hybrid master: one module would have to run two decomposition algorithms over one model at once, and neither the graph projection nor the solver managers have a shape for that. It is a roadmap item, not a defect, and the validator says so by name (`topology.mixed_downward_paradigms`). The restriction says nothing about the UP direction: a mid node differing up versus down remains legal, because the two directions are two different modules on the same logical node.

### Solver specification

Each service binding may carry an optional `solver` object:

```json
"priceSubproblem": {
  "modelRef": "vehicle_model",
  "placement": { "explicit": { "serviceIds": [10038] } },
  "solver": { "kind": "cpu", "engine": "symphony", "options": { "threads": 4 } }
}
```

`kind` is `cpu` (default) or `gpu`. `options` belongs to the engine: its names and meanings are the engine's, and each value is a string, a number or a boolean, with no comma or whitespace in a name or a value -- an option is stamped into the graph map as one attribute, whose tokenizer splits on both, and the codec refuses anything else (`solver.options_rejected`). No engine in this build reads `options`: the block is recorded and ignored, and `--dry-run --deep` says so (`solver.options_inert`).

When `solver` is absent the engine defaults BY ROLE, to the engine that role's service actually links today:

| Service role | Default engine | Engines this role accepts |
|---|---|---|
| `priceMaster` | `dip` | `dip` |
| `resourceMaster` | `cbc` | `cbc`, `clp`, `highs` |
| `priceSubproblem` | `symphony` | `symphony`, `clp`, `cbc`, `highs`, `cuopt` |
| `resourceSubproblem` | `clp` | `clp`, `cbc`, `highs`, `cuopt` |

`highs` is accepted at every role but `priceMaster` (where `dip` is pinned); `cuopt` at `priceSubproblem` and `resourceSubproblem` only (a resource master's integral branch needs a MIP solve, which cuOpt does not offer in this build), and only where the library loads. `custom` is legal on every role: a forward-looking selection whose role semantics are not this version's to settle, refused at submit by the compatibility ratchet.

The codec materializes the role default in canonical JSON, so omitting `solver` and stating the role default produce identical canonical bytes and therefore the same `contentHash`. Selecting an engine the role does not accept is `solver.engine_role_incompatible`.

A `gpu` selection is a definition-level assertion about the machine a placement resolves to, and nothing in the document can settle it. It is a WARNING (`solver.gpu_capability_unverified`) rather than an error, silenced only by a placement query that requires the `gpu` capability. An explicit placement still warns: that is the operator asserting the machine directly, not the schema verifying it.

The graph builder stamps `pf.solver.kind`, `pf.solver.engine`, and one `pf.solver.opt.<key>` per option onto the role module. An engine this build cannot execute -- `custom`, or `cuopt` and `kind: gpu` where the cuOpt probe fails -- adds a runtime-compatibility note naming the probe's outcome: the definition is valid and is refused at submit rather than mis-executed.

### Results scopes

`execution.results.returnScopes` names which nodes report results. It defaults to `["overall"]`, where `"overall"` is the reserved scope naming the root node's master.

Any other entry must name a declared node carrying a master-side service role (`results.scope_node_ref`, `results.scope_not_master` otherwise). A mid node qualifies: its master half is a real RMP module and reports for its own subtree. A leaf subproblem does not; it holds no results envelope of its own.

The builder stamps `pf.results.return_scope` on each scoped master, and the RT/CID options that route a results envelope back travel on those masters' `cmd_SOLVE`. Each scoped master publishes its own envelope under its node scope, and the results document carries every scope in `nodeResults` (`tests/e2e/run_nested.sh --scopes-lane`).

Each boundary has a coupling contract. `authoring_convention` leaves symbol discovery to annotated Zimpl conventions. `side_declaration` requires explicit coupling declarations. A declaration can participate in a multi-level promotion chain using a stable promotion ID and the ordered roles `origin`, zero or more `pass_through`, and `terminus`.

The legacy OverallProblem listener recognizes `#@begin_constraints` and `#@end_constraints` only as exact directive lines. The validator therefore rejects a begin directive on the first line, leading/trailing text on either marker line, unpaired markers, reversed markers, and nested marker regions.

The C++ semantic validator enforces invariants that JSON Schema cannot express conveniently:

- exactly one connected rooted tree, traversed with an explicit heap-backed stack rather than recursive call frames;
- one parent per non-root node and no cycles;
- declared levels equal actual tree depth;
- root/internal/leaf roles are consistent;
- each boundary finds its required master and child service roles;
- model and data references resolve;
- a coupling owner is local to its boundary;
- promotion chains are contiguous, unbranched, correctly ordered, and semantically consistent.

### `pf.problem_update.v1`

An update includes a unique update ID, target problem ID, exact base revision, optional base content hash, update mode, interrupt directive, and payload.

Supported modes are:

- `json_patch`: RFC 6902 operations for precise additions, removals, replacements, moves, copies, and tests.
- `merge_patch`: RFC 7396 object-oriented merge semantics.
- `replace`: a complete `pf.problem_definition.v1` payload.

The manager applies every update to a private copy, reparses and validates the complete candidate, and publishes it atomically only when all checks pass. Failed validation never changes the active snapshot. Update IDs are replay-protected within a bounded per-problem window (4,096 committed IDs by default). The window is the problem's: a replacement of the same problem keeps the IDs its updates have consumed, and a definition of another problem starts a new one. The window is configurable through the `pf_ProblemInput_Manager` constructor and prevents an untrusted long-running stream from growing memory without limit.

The manager owns `/problem/revision`. A patch may not modify it. A `replace` payload may omit it. A successful update assigns the next revision exactly once. `baseContentHash` is the optional 64-character SHA-256 of the active canonical document and provides a stronger compare-and-swap guard in addition to `baseRevision`.

`interrupt` has three values:

- `auto`: recommend interruption when topology, model logic, data, placement, or execution policy changed. A resource's own `metadata` (`/resources/models/<id>/metadata`, `/resources/data/<id>/metadata`) describes it and is none of these: a change there alone is a metadata change and recommends no interruption.
- `always`: always recommend interruption.
- `never`: never recommend interruption; the eventual application remains responsible for deciding whether that directive is operationally safe.

The schema layer never directly stops a distributed solve. The returned `pf_ProblemInput_Commit::requiresSolveInterrupt` value is an explicit handoff to the future solve controller.

### `pf.problem_command.v1`

A control command acts on an already-submitted problem. It parses STANDALONE: the problem is named by ID and the definition is not required in the same document, so a caller holding only the command can accept or reject it on shape alone.

```json
{
  "schemaVersion": "pf.problem_command.v1",
  "command": {
    "id": "pause_line_a",
    "problemId": "microfactory_mixed_nested_demo",
    "baseRevision": 4,
    "verb": "pause",
    "targets": { "nodeIds": ["line_a"] },
    "applyToChildren": true
  }
}
```

Verbs are `start`, `pause`, `resume`, `stop`, `halt`, `request_results` and `patch` (a patch addresses node ids, service ids or model references, with its own rules for `targets.all` and `applyToChildren`). `targets` carries exactly one of `all` (a const `true`) or a non-empty `nodeIds` array. `baseRevision` is an optional optimistic-concurrency pin; absent and zero are distinct meanings, and the codec keeps them apart through the round trip.

`pf_ProblemInput::validateCommand(command, problem, report)` adds the checks that need the topology:

- the command must name this problem (`command.problem_mismatch`);
- a pin must match the revision being addressed (`command.base_revision_mismatch`);
- every named target must exist (`command.node_ref`);
- `start` must address a node carrying a master-side service role (`command.start_requires_master_role`) -- a subproblem solves in response to prices, not on its own command;
- `request_results` likewise (`command.results_requires_master_role`) -- a leaf holds no envelope of its own;
- `pause`, `resume`, `stop`, and `halt` are legal against any node: they act on a service state machine, which every role has;
- `applyToChildren` with `targets.all` is redundant but legal, and warns (`command.redundant_apply_to_children`).

Only the explicitly NAMED targets are role-checked. Descendants pulled in by `applyToChildren` are not: a subtree legitimately contains leaves, and demanding a master role of every one of them would make the flag unusable for the case it exists to serve.

`pf_ProblemInput::expandTargets(command, problem)` is the pure function that turns a command into the ordered node list an executor iterates: each target followed by its descendants depth-first (pre-order) when `applyToChildren` is set, duplicates removed keeping first occurrence, so overlapping targets expand once.

A command is not a definition change. `pf_ProblemInput_Manager::submitValue` refuses one with `manager.command_not_submittable` rather than ignoring it: a caller that submitted a command to the definition endpoint has the wrong endpoint.

### `pf.runtime_topology.v1`

The runtime-side view of a submitted problem: per node, its role, the paradigm of the boundary above it and the one shared by the boundaries below it, its solver engines by role, its resolved placement service IDs, and its run state (`idle`, `setup`, `solving`, `paused`, `stopped`, `failed`, `unknown`).

`unknown` is the honest default and is NOT treated as running: a summary that cannot say what a node is doing must not block an update by accident. A caller that wants an update blocked says `solving` or `paused`.

NOTHING IN THIS LAYER PRODUCES A LIVE SUMMARY. The types, the codec, and the update rules that consume a summary live here; populating one from real service state is the submitting application's job. `pf_RuntimeTopology::fromDefinition` derives the shape half only -- query placements resolve at submit, so it lists explicit IDs alone, and every run state is `unknown`.

### Updating a problem while it is running

`pf_ProblemInput_Manager::validateUpdateAgainstRuntime(update, summary, report)` answers "may this update be applied right now" WITHOUT applying it. The update is evaluated exactly as `applyUpdate` would evaluate it -- same optimistic-concurrency checks, same patch, same full re-parse and re-validation, same change set -- against a copy that is discarded. Nothing is committed and no observer fires, whatever the verdict.

The optimistic-concurrency rejection fires FIRST: an update built against a stale revision is refused before any runtime rule is consulted, because the change set of a stale update describes a diff that was never going to be applied. A summary whose revision differs from the active one is likewise refused (`update.stale_runtime_summary`).

On top of that:

| Rule | Code | Trigger |
|---|---|---|
| U1 | `update.running_paradigm_change` | a boundary's paradigm or binding changed and its child subtree holds a solving or paused node |
| U2 | `update.running_placement_change` | a placement changed on such a subtree |
| U3 | `update.running_solver_change` | a solver engine or kind changed on such a subtree |
| U4 | `update.running_node_removal` | a node with running descendants was removed |

U1 through U3 are waived by `interrupt: always`: the operator has said to interrupt the solve, so disturbing it is the instruction rather than the accident. The waiver is recorded as a warning (`update.interrupt_authorized`). U4 is not waivable -- interrupting a solve still leaves the removed node's descendants with no parent to report to.

U5 is everything else: model-, data-, and execution-only changes are legal against a running solve, and `requiresSolveInterrupt` is computed as it is today.

## In-memory use

```cpp
pf_ProblemInput_Manager inputManager;
pf_ProblemInput_Commit commit;
pf_ProblemInput_Report report;

pf_Status status = inputManager.submitText(llmGeneratedJson, commit, report);
if (!status) {
    std::cerr << report.toText();
    return;
}

std::shared_ptr<const pf_ProblemDefinition> active = inputManager.snapshot();
```

An API adapter should pass the received request body directly to `submitText`, or parse once and pass a `pf_JsonValue` to `submitValue`. This avoids a mandatory temporary file and keeps transport concerns outside the schema library.

## Persistent-file use

```cpp
pf_ProblemDefinition problem;
pf_ProblemInput_Report report;

pf_Status status = pf_ProblemInput::readProblemFile(
    "problem/package.json", problem, report);

if (status) {
    status = pf_ProblemInput::writeProblemFile(
        "state/active_problem.json", problem,
        true,  // overwrite
        true); // sibling temporary file + replacement rename
}
```

The replacement rename is atomic where the host platform provides atomic replace semantics.

Relative model/data files are resolved against the input document's parent directory by default. In-memory callers that use file-backed resources must set `pf_ProblemInput_Options::sourceRoot`.

Resource paths must remain relative and cannot contain `..` or empty path components. When resources are resolved, the canonical target is confined to `sourceRoot` and that canonical target path is read, reducing the ordinary symlink check/read race. POSIX symbolic links and Windows symbolic links/junctions are resolved before confinement. A deployment that must defend against a hostile local process mutating filesystem objects concurrently should additionally use an OS-handle-based package store or equivalent sandbox. Input size, resource size, JSON depth, container entries, and topology depth are bounded by options.

## Receiving dynamic updates

```cpp
inputManager.setObserver([](const pf_ProblemInput_Commit& commit) {
    if (commit.requiresSolveInterrupt) {
        // Notify the future solve controller. Do not stop work from this
        // callback unless that controller's synchronization contract permits it.
    }
    // Queue graph recompilation or localized deployment from commit.snapshot.
});

std::shared_ptr<const pf_ProblemDefinition> revisionFive =
    inputManager.waitForRevision(5, std::chrono::seconds(30));
```

Observers run after the new immutable snapshot is committed and outside the manager mutex. Notifications are queued under the commit lock and delivered serially in revision order. Observer callbacks may safely call back into the manager; nested notifications are appended behind the current callback. Observer exceptions are isolated from the commit. Concurrent update races are detected by rechecking pointer identity, revision, and content hash immediately before publication.

## Projecting into the current graph

```cpp
pf_ProblemGraph_BuildOptions buildOptions;
buildOptions.resolvedPlacements[pf_ProblemGraph_Builder::placementKey(
    "line_a", pf_ServiceRole::PriceMaster)] = {2002};

pf_ProblemGraph graph;
pf_ProblemInput_Report report;
pf_ProblemGraph_Builder builder;
pf_Status status = builder.build(
    *inputManager.snapshot(), buildOptions, graph, report);
```

`pf_ProblemGraph` owns all raw-pointer objects referenced by the legacy graph. Keep the owner alive while the graph is used. The builder creates one legacy module for each logical service role, connects physical service IDs and data modules, and maps each nested boundary to an RMP-to-subproblem graph edge. A build is published into the caller's output only after the complete projection succeeds, so a failed rebuild does not replace the previous owned graph.

The existing graph and OverallProblem listener are still flat and price-directed in important respects. Resource-directed roles are therefore projected onto the nearest existing module types, and mid-level nodes become paired child/master modules. `compatibleWithCurrentRuntime` and `runtimeCompatibilityNotes` prevent this projection from being mistaken for complete nested execution support. The future generalized app/OverallProblem integration must consume those notes and must not start a solve that the installed runtime cannot execute.

## JSON implementation decision

The Rf_KB generalization plan proposed vendoring `nlohmann/json`. This implementation deliberately retains the isolated `pf_Json` backend for the current v1 contract because it already enforces behaviors that matter for network/LLM-supplied input: strict duplicate-key rejection, exact signed/unsigned 64-bit integers, raw UTF-8 validation, bounded input/depth/container counts, deterministic key ordering, and transactional RFC 6902/7396 operations. Replacing it now would change validated semantics and enlarge the patch beyond the input-schema work.

This is a conscious, reversible decision rather than an assumption that a hand-written parser should remain forever. All consumers use `pf_JsonValue`/`pf_Json`, so a future backend swap can remain behind that interface. The adversarial test target adds malformed-token, Unicode-surrogate, depth/entry-bound, numeric-precision, patch-rollback, and deep-topology cases. Production hardening should continue with coverage-guided fuzzing before exposing an unauthenticated network endpoint.

SHA-256 detects accidental or malicious byte changes, but a bare digest does not authenticate who produced a document. A future network-facing control plane should add signatures or an authenticated transport rather than treating hashes as authorization.

## CMake

The source tree defines a reusable target:

```cmake
target_link_libraries(your_target PRIVATE pf_problem_input)
```

The current `pf_App` target also compiles `pf_ProblemGraph_Builder.cpp` and links the library. DDS-free tests are optional. To configure and test only this transport-neutral library on a machine without OpenDDS/COIN-OR:

```text
cmake -S . -B build-input \
  -DPF_PROBLEM_INPUT_ONLY=ON \
  -DPF_BUILD_PROBLEM_INPUT_TESTS=ON
cmake --build build-input
ctest --test-dir build-input --output-on-failure
```

Leaving `PF_PROBLEM_INPUT_ONLY` off preserves the complete existing runtime build.

## Legacy Problem Package import

`rf.problem_package.v1` and `pf.problem_package.v1` are accepted when `allowLegacyProblemPackage` is enabled. They are converted to a one-level `price_directed`/`dantzig_wolfe` tree and produce a warning. Serialization always emits the new canonical `pf.problem_definition.v1` form.
