# Capability expansion in the problem-input schema

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

This memo records the schema decisions of the T1-1 pass: what was added, why the
definition schema version did not move, and the exact set of runtime-compatibility
notes the pass ADDS to the ratchet. It is the ledger later passes retire from.

The pass is DDS-free. It touches the `pf_ProblemInput` layer, the schema JSON, the
graph builder's attribute stamping, and the unit tests. No service, listener, wire,
or harness lane changed, and the runtime stayed exactly as capable as it was.

---

## 1. Why `schemaVersion` stays `pf.problem_definition.v1`

Three capabilities landed in the definition document: `solver` on a service
binding, `execution.results.returnScopes`, and a validation rule
(downward-paradigm uniformity) that constrains documents rather than extending
them. None of them moves the version, for one reason applied three times:

**Every addition is optional with a default, and no existing field changed
meaning.** A `pf.problem_definition.v1` document written before this pass parses
after it, means the same thing, and produces the same topology. A document
written after it, read by a consumer that predates it, loses the new fields but
is still a coherent problem -- which is exactly the property a version string
exists to protect.

This follows the precedent already set by the results envelope
(`pf_Results_Types.h:165`): the P3 provenance fields and the P4 structured
failures were added additively and the envelope version string deliberately
stayed at `pf.results_envelope.v1`, on the stated rule that

> A version bump would be required only if a field became mandatory or an
> existing one changed meaning; neither happens here.

The same test applied here:

| Addition | Mandatory? | Changes an existing field's meaning? | Bump? |
|---|---|---|---|
| `serviceBinding.solver` | no -- defaults by role | no | no |
| `execution.results.returnScopes` | no -- defaults to `["overall"]` | no | no |
| downward-paradigm uniformity | n/a (a rule, not a field) | no -- it rejects documents that were never executable | no |

The uniformity rule deserves the explicit note. It is the one change that can
turn a formerly accepted document into a rejected one, which normally argues for
a bump. It does not here, because the documents it newly rejects are documents
the runtime could not have executed under any version: a hybrid master has no
module shape, no solver-manager path, and no wire representation. The rule names
what was already impossible; it does not narrow what worked.

Two genuinely new document kinds DID get their own versions, because they are new
documents rather than new fields:

- `pf.problem_command.v1` -- a third top-level `oneOf` branch of the same schema
  file, dispatched by `schemaVersion` like the other two.
- `pf.runtime_topology.v1` -- its own schema file, because it is produced by the
  application rather than authored by an operator.

---

## 2. The rulings, in brief

### D2 -- solver specification

A service binding may name its solver: `kind` (`cpu` default, or `gpu`), `engine`,
and an opaque `options` object whose shape belongs to the engine.

The engine defaults BY ROLE, to what that role's service links today -- `dip` for
`priceMaster`, `cbc` for `resourceMaster`, `symphony` for `priceSubproblem`, `clp`
for `resourceSubproblem`. The codec materializes the default in canonical JSON, so
omitting `solver` and stating the role default are the same document and hash the
same.

Role compatibility is enforced semantically, not in JSON Schema: `dip` only on
`priceMaster`, `cbc`/`clp` on `resourceMaster`, `symphony`/`clp`/`cbc` on
`priceSubproblem`, `clp`/`cbc` on `resourceSubproblem`. `highs`, `cuopt`, and
`custom` are legal on every role -- they are forward-looking selections whose role
semantics are not this version's to fix, and the ratchet already refuses them at
submit.

`kind: gpu` is a WARNING, never an error. Nothing in the document can verify that
a placement will land on a GPU host: a query that does not require the capability
may resolve anywhere, and an explicit service ID is the operator asserting the
machine directly. Requiring `"gpu"` in a placement query's `requireCapabilities`
is the one thing that silences it.

### D3 -- the control-command document

`pf.problem_command.v1` carries an ID, the target problem ID, an optional
`baseRevision` pin, a verb, a target set, `applyToChildren`, and opaque options.

It parses STANDALONE. A command names its problem by ID and does not carry the
definition, so shape validation needs nothing but the command. The checks that
need a topology are a separate call, `validateCommand`, and the ordered node list
an executor iterates is a separate pure function, `expandTargets`. Keeping the
three apart is what lets a transport accept a command, a controller authorize it,
and a runtime execute it without any of them holding the others' state.

`start` and `request_results` both require a master-side service role. They carry
distinct diagnostic codes even though the predicate is identical in v1, because
they are distinct operator errors and the two rules diverge when N2's standalone
local solve lands: at that point a subproblem CAN be started directly, but it
still holds no results envelope of its own.

`applyToChildren` with `targets.all` is redundant but legal, and warns. Saying so
beats silently accepting an author's misunderstanding of what `all` covers.

### D4 -- results scopes

`execution.results.returnScopes` defaults to `["overall"]`, where `"overall"` is
the reserved scope naming the root node's master. Any other entry must name a
declared node carrying a master-side service role. A mid node qualifies -- its
master half is a real RMP module and reports for its own subtree.

The schema states the item type with `anyOf`, not `oneOf`: `"overall"` also
matches the `stableId` pattern, and under `oneOf` a value matching both branches
would be invalid.

### D11 -- runtime summary and the update-vs-running rules

`pf.runtime_topology.v1` is the runtime-side view: per node, role, up/down
paradigms, engines by role, resolved placement IDs, and run state.

`validateUpdateAgainstRuntime` decides whether an update may be applied while
services are running, without applying it. It shares `applyUpdate`'s body up to
the commit (`evaluateUpdate`), so the dry run cannot drift from the real path and
answer a different question than the caller asked.

The optimistic-concurrency rejection fires first, by construction: it lives inside
the shared evaluation. An update built against a stale revision describes a diff
that was never going to be applied, so consulting runtime rules about it would be
answering about a hypothetical.

`unknown` run state is not treated as running. A summary that cannot say what a
node is doing must not block an update by accident; a caller that wants an update
blocked says `solving` or `paused`.

U1-U3 are waived by `interrupt: always` -- the operator has said to interrupt the
solve, so disturbing it is the instruction rather than the accident. U4 is not
waivable: interrupting a solve still leaves the removed node's descendants with no
parent to report to.

**Nothing in this pass produces a live summary.** That is the application's job
(N4). Until then the only summaries that exist are hand-built ones and the
shape-only skeleton `fromDefinition` derives.

### D12 -- downward-paradigm uniformity (v1 restriction)

All of one node's child boundaries must share a paradigm. A per-node hybrid master
is a roadmap item; the error message says so rather than implying the author made
a mistake.

The restriction is on the DOWNWARD direction only. A mid node that is a
resource-directed subproblem to its parent and a price-directed master to its
children stays legal -- that is `tests/fixtures/pf_problem_nested_mixed_legality.json` (the shipped nested example until cuopt1),
and the two directions are two different modules on the same logical node.

---

## 3. The ratchet ledger: notes this pass ADDS

The compatibility ratchet is the rule that a definition the runtime cannot execute
must produce a `runtimeCompatibilityNote` and be refused at submit, rather than be
half-executed. This section records the notes the generalized-input pass ADDED;
section 3.1 records what N2c retired and section 3.2 what N5b retired.

| # | Note text | Emitted when | Retired by |
|---|---|---|---|
| A1 | `The current runtime does not execute solver engine '<engine>'; the definition is valid and refused at submit.` | any service selects an engine outside `{symphony, dip, clp, cbc}` | the pass that links that engine |
| A2 | `The current runtime does not execute GPU solvers; the definition is valid and refused at submit.` | any service selects `kind: gpu` | the GPU execution pass |
| A3 | `Per-master results return is not yet executed; only the overall envelope is published. The extra scopes are recorded on the graph and refused at submit.` | `returnScopes` is anything other than exactly `["overall"]` | **N6 -- RETIRED, see section 3.3** |

A1 and A2 are emitted by `stampSolver`; A3 by `pf_ProblemGraph_Builder::build`
before any module is created. All three set `compatibleWithCurrentRuntime` to
false through `addRuntimeNote`, which is what `pf_Submit_Flow`'s existing
compatibility refusal reads.

**N2b addendum (the mid-runtime pass): still zero retirements.** N2b was the
pass chartered to EARN the retirement of the mid-runtime note by making a
nested topology execute. It did not: the mid's objective-injection arithmetic
and the pf003m fixture were built and validated, but the RMP service's
subproblem face, its second solver machine and the nested lane were not, so no
nested constellation has run. The note stands, `pf_Submit_Flow` still refuses a
mid definition, and `pf_App --dry-run` on
`tests/fixtures/pf003m/Pf_003.problem.json` still exits 4. Retiring it on the
strength of a green unit test would be exactly the half-execution the ratchet
exists to prevent. See `docs/design/mid_node_runtime.md` section 7 for what
remains.

N2b also added one schema field, `execution.innerIterationBound` (integer,
minimum 1), because `bounded_iterations` had no bound anywhere in the document
and a policy the runtime cannot apply is worse than a missing one. It is
emitted into the canonical document ONLY when set, so no existing definition's
`contentHash` moves -- unlike the section 4 additions below, this one is
deliberately hash-neutral.

**N2c addendum (the mid-runtime pass, second half): ONE retirement, earned.**
N2c built what N2b listed as missing -- the RMP service's subproblem face
(a content-filtered REDUCED_COSTS reader and a SUBPROB_SOLUTION writer created
when the managed module carries `pf.mid.is_subprob`), a second
`pf_SolverStateMachine` on the frozen CSV's Subprob table, the per-event wiring
of the D8 injection into a real inner Dantzig-Wolfe campaign over the mid's own
children, and the nested lane `tests/e2e/run_nested.sh`. The lane reaches the
independently solved oracle of 5.0 on a nine-process nested constellation,
with both levels' participation asserted as equality per boundary, three
consecutive runs byte-identical. The mid-runtime note is therefore RETIRED:

| # | Note text | Was emitted when | Retired by |
|---|---|---|---|
| B1 | `The mid-node runtime is not yet implemented: distribution, placement rules, and serialization are in place, but the RMP service has no subproblem face. The definition is valid and refused at submit.` | any node with `role: mid` | **N2c** -- `tests/e2e/run_nested.sh` green x3 |

A purely nested topology now carries NO runtime note and `pf_Submit_Flow`
publishes it. Nothing else in the ratchet moved: A1, A2, A3 and every note in
the orientation list below still stand, and `pf_App --dry-run` on a lagrangian
document still exits 4.

N2c added no schema field. It added one BUILD-TIME REFUSAL, which is a ratchet
entry of a different kind -- a refusal is not a note, because the document it
rejects is not a valid document the runtime cannot yet execute, it is a document
whose two levels disagree:

| Code | Pointer | Refused when |
|---|---|---|
| `topology.mid_interface_unresolved` | `/topology/nodes/<nodeId>` | a mid's subproblem-half model declares an interface variable that its master-half model does not, so the parent's reduced costs would name a column the mid's inner model has no way to price |

It also changed one attachment rule without changing the schema: a MASTER role
on a MID node is attached `cmd_SETUP` alone, and its `RT`/`CID` ride that
`cmd_SETUP` rather than a `cmd_SOLVE`. A mid is driven by prices on both of its
faces, so a `cmd_SOLVE` on its master half would start an unasked-for campaign
against the mid's own native objective at setup time. See
`docs/design/mid_node_runtime.md` section 4.6.

For orientation, the notes that existed BEFORE this pass and are untouched by it:

- `At least one query placement is unresolved.`
- `The current graph type has no resource-master module; it is projected onto pf_Rmp_Module.`
- `The current graph type has no resource-subproblem module; it is projected onto pf_Subprob_Module.`
- `The current OverallProblem listener implements only price-directed RMP/subproblem execution.`
- `The current OverallProblem listener does not execute this boundary binding.`
- `Mid-level nodes are projected as paired subproblem and master modules; the current listener still has a flat-topology TODO.`

*(Four of those six moved in N5b -- see section 3.2. The list above is left as
the N2c-era record it was; section 3.2 is the current state.)*

### 3.2 N5b retires four notes, for ONE shape

N5b wired the resource-directed (Benders) binding into both services and ran it
over a constellation: `tests/e2e/run_resource.sh` (scenario `pf004b`) reaches an
independently solved oracle of **40.0** with both cut families firing, three
consecutive runs byte-identical, and `run_resource.sh --degrade robot_b` exits 9
with no substitution, also x3. Those two green lanes are what retire the notes;
nothing here is retired by a code reading.

| # | Note text | Was emitted when | Retired by |
|---|---|---|---|
| C1 | `The current graph type has no resource-master module; it is projected onto pf_Rmp_Module.` | any `resourceMaster` service | **N5b** -- but ONLY when every downward boundary of that node is flat-executable |
| C2 | `The current graph type has no resource-subproblem module; it is projected onto pf_Subprob_Module.` | any `resourceSubproblem` service | **N5b** -- ONLY when that node's parent boundary is flat-executable |
| C3 | `The current OverallProblem listener implements only price-directed RMP/subproblem execution.` | any `resource_directed` boundary | **N5b** -- ONLY for a flat-executable boundary |
| C4 | `The current OverallProblem listener does not execute this boundary binding.` | any non-Dantzig-Wolfe binding | **N5b** -- ONLY for `benders` on a flat-executable boundary; **lagrangian still emits it** |

**"Flat-executable" is a predicate, not an adjective**, and it is spelled out
once in `resourceBoundaryIsExecutable()` in `pf_ProblemGraph_Builder.cpp`:

* paradigm `resource_directed` AND binding `benders`;
* the CHILD is a leaf subproblem, not a mid;
* the PARENT is a master and is itself nobody's child.

Every condition names something `pf004b` exercised. A document failing any of
them keeps every note it had before N5b, and three controls prove the scoping
rather than assert it -- a nested-resource document still exits 4, a resource
master below another boundary still exits 4, and a lagrangian document still
exits 4. They are checked at unit level in
`tests/unit/pf_VerbAttachment_Tests.cpp`
(`testResourceRatchetIsFlatShapeOnly`, 3 cases, 10 checks) and end to end as the
C4 ratchet audit.

**The projection ATTRIBUTES are NOT retired with the notes.**
`pf.runtime_projection = resource_master_as_rmp_module` still travels on every
resource master, because it remains a true description of the graph type -- and
the RMP manager reads it. A note is a REFUSAL; an attribute is a DESCRIPTION,
and only the refusal stopped being true.

N5b also adds two REFUSALS, which are ratchet entries of the N2c kind -- a
refused document is not a valid document the runtime cannot yet execute, it is a
document that asks for something unsound:

| Code | Pointer | Refused when |
|---|---|---|
| `problem.integer_resource_recourse` | `/topology/nodes/<id>/services/resourceSubproblem/solver/engine` | an integer-capable engine is selected for a resource subproblem. Benders cuts come from LP duality; integer recourse has none, so the cuts would be INVALID rather than weak. Enforced again at runtime against the COMPILED model, which is the authoritative check. |
| `boundary.substitute_invalid_for_resource` | `/topology/boundaries/<id>/options/onMissingSubproblem` | a resource boundary requests `substitute` (including as a retry tail). There is no surrogate for a cut, so a substituted child would either exclude feasible allocations or bound nothing -- and both would be reported as optimal. Asserted again at runtime, where the precedence chain's resolved value is what is checked. |

### 3.3 N6 retires A3, and widens the resource predicate for ONE composed shape

N6 is the campaign-close pass. It retires exactly two things and pins
everything else by name.

**A3 -- per-master results return -- is RETIRED.** Every clause of the note is
now false: a master carrying `pf.results.return_scope` publishes its own
envelope under its own node scope (`node:<logicalNodeId>`), the submitting
application collects every scope matching its correlation id until the root's
final envelope plus a bounded settle window, and the results document carries
them in `nodeResults`. What retires it is
`tests/e2e/run_nested.sh --scopes-lane`: the same nested constellation, the
same oracle of 5.0, ONE field changed in the definition, three consecutive runs
byte-identical.

| # | Note text | Was emitted when | Retired by |
|---|---|---|---|
| A3 | `Per-master results return is not yet executed; ...` | `returnScopes` beyond `["overall"]` | **N6** -- `run_nested.sh --scopes-lane` green x3 |

The default `["overall"]` path is untouched and byte-stable, which the plain
nested lane and the `pf002g` sentinel are the standing proof of.

**The resource predicate admits a SECOND shape: the factory shape.**
`resourceBoundaryIsExecutable()` previously required the resource master to be
nobody's child. It now also admits a resource master that IS somebody's child,
under three conditions, each naming something `pf005x` exercises:

* the boundary ABOVE it is **price-directed** (a resource boundary above a
  resource boundary is the nested-resource tree, still refused);
* the node is therefore a **MID**;
* the recourse is **PURE FEASIBILITY** -- the epigraph carries a zero objective
  coefficient.

Earned by `tests/e2e/run_nested.sh --mixed-lane` reaching the independently
solved oracle of 5.0 with both cut families firing, and by
`--mixed-degrade robot_r1` resolving the full failure chain, both x3
byte-identical. See `docs/design/mixed_composition.md`.

N6 adds one REFUSAL, of the N2c/N5b kind -- a document asking for something
unsound rather than a valid document the runtime cannot execute:

| Code | Pointer | Refused when |
|---|---|---|
| `boundary.recourse_cost_not_supported` | `/topology/boundaries/<id>` | a price-over-resource mid's master model gives the epigraph an objective cost. The mid prices a column at its PARENT's prices; a nonzero epigraph cost would fold the mid's own recourse cost into that number at a weight no document states. Enforced again at runtime against the COMPILED model, which is the authoritative check -- the document rule reads model TEXT and is a PROXY in exactly the sense the integer-recourse rule is. Roadmap item: recourse-cost promotion. |

N6 adds one error CODE to the status vocabulary, `solver.subproblem_substituted`,
published only by a MID about its own child. A root's substitution already
reaches the application inside the root's own envelope; a mid usually publishes
no envelope at all, so without this record a mid could substitute a child,
answer its parent with a locally priced column, and leave the application with
a result whose provenance says "distributed" -- truthfully from the root's side,
and misleadingly about the system.

N6 adds no schema field and no CSV transition row.

### 3.4 THE FINAL STATE OF THE LEDGER

Everything below is what this build still declines. Every line is pinned by a
named test in `tests/unit/pf_RefusalInventory_Tests.cpp`, whose whole purpose is
that a silent capability claim cannot appear without failing one.

| # | Refusal | Kind | Inventory entry |
|---|---|---|---|
| 1 | resource-over-price mid | NOTE | `inventoryResourceOverPriceMid` |
| 2 | lagrangian binding | NOTE | `inventoryUnexecutedBindings` |
| 3 | primal_subgradient binding | NOTE | `inventoryUnexecutedBindings` |
| 4 | integer resource recourse | REFUSAL | `inventoryIntegerRecourse` |
| 5 | Substitute on a resource child | REFUSAL | `inventorySubstituteOnResourceChild` |
| 6 | engine `highs` | NOTE (A1) | `inventoryEnginesAndKinds` |
| 7 | engine `cuopt` | NOTE (A1) | `inventoryEnginesAndKinds` |
| 8 | `kind: gpu` | NOTE (A2) | `inventoryEnginesAndKinds` |
| 9 | hybrid downward mixing | REFUSAL | `inventoryHybridDownwardMixing` |
| 10 | `returnScopes` naming a non-master | REFUSAL | `inventoryReturnScopeNonMaster` |
| 11 | price-over-resource mid, nonzero `pf_theta` | REFUSAL | `inventoryRecourseCostPromotion` |
| 12 | nested-RESOURCE tree | NOTE | `inventoryNestedResourceTree` |

Notes RETIRED across the campaign, each by a green lane and none by a code
reading: B1 (mid runtime, N2c), C1-C4 (flat resource, N5b), A3 (per-master
results, N6).

`At least one query placement is unresolved.` and
`Mid-level nodes are projected as paired subproblem and master modules; the
current listener still has a flat-topology TODO.` are unchanged by this pass.

---

## 4. Canonical-document consequence

Two defaulted fields are now materialized in every canonical definition:
`topology.nodes.<id>.services.<role>.solver` and
`execution.results.returnScopes`. Because `contentHash` is a SHA-256 over the
canonical document, every problem's content hash changes with this pass, and with
it the `<problemId>@r<revision>.<contentHash[0..11]>-<serviceId>.<sequence>`
correlation ID the submitting application derives from it.

Nothing pins either value. The end-to-end lanes assert that the correlation ID in
the results document AGREES with the one in the envelope, not that it equals a
literal, so the derived identifier moves consistently and the lanes stay green.
A future pass that wants a stable hash across a schema addition would have to
exclude defaulted fields from the hash input, which would break the "canonical
document" property that makes the hash useful in the first place; the identifier
moving is the correct outcome, not a regression.
