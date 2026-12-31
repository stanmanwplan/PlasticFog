# The workbench contract

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

This memo is the reference for the schema and results-envelope additions the
Workbench & Engines campaign landed in pass **W0**, the contract-consolidation
pass. It records every added block's shape and semantics, the full
refusal-to-retiring-pass map including the entries W0 inherits from the
capability-expansion campaign, and the frozen-after-this-pass rule for the
files that carry the contract.

**W0 changes no runtime behavior.** Nothing it adds executes; everything it
adds is refused at submit except one block that is inert by construction. The
pass exists so that both tracks serialize one shape rather than two, and so
that the shape is fixed before either track builds against it.

---

## 1. Why `schemaVersion` stays `pf.problem_definition.v1`

Every addition is optional, and no existing field changed meaning. That is the
same test `capability_expansion_schema.md` section 1 applied to the T1-1
additions, and it is applied here unchanged:

| Addition | Mandatory? | Changes an existing field's meaning? | Bump? |
|---|---|---|---|
| `placement.spawn` | no -- a fourth `oneOf` branch | no | no |
| `placement.auto` | no -- a fifth `oneOf` branch | no | no |
| `runSpec` | no | no | no |
| `observability` | no | no | no |
| `catalog` | no | no | no |
| `solver.guarantee` | no | no | no |
| `perNode[].engine` / `.terminationStatus` / `.proofStatus` | no | no | no (`pf.results_envelope.v1` also stays) |

There is one respect in which W0 is **stricter than its precedent**, and it is
deliberate.

T1-1 materialized two defaulted fields into every canonical document and
accepted that every problem's `contentHash` moved (`capability_expansion_
schema.md` section 4). **W0 materializes nothing.** Every block above is
emitted into canonical JSON only when the submitted document carried it, on the
rule `capability_expansion_close.md` section 5 records as the campaign's own:

> Byte stability is the default. Every additive field is emitted only when set,
> so a document produced before the field existed is produced identically
> after.

The proof is the pass's central oracle: every `*.problem.json` under
`tests/fixtures/` plus the three `examples/` problem documents, canonicalized at
the pre-pass commit and again after the edits and byte-compared. All seven are
**identical**, and so is every `contentHash`. A contract pass that moved every
correlation ID in the system would be a runtime change wearing a schema pass's
clothes.

Inside a block, defaults ARE materialized -- a present `runSpec` canonicalizes
with its `overlap`, `warmStart`, and `stop` defaults written out. Two spellings
of the same schedule therefore hash alike, which is the property that made
T1-1 materialize `solver` in the first place. The two rules compose: the block
is absent unless stated, and complete once stated.

---

## 2. The added blocks

### 2.1 `placement.spawn` -- the submitting side owns the processes

> **Retired at W3.** The paragraph below ends "The current runtime resolves a
> placement against the registry and starts nothing." That was true until pass
> W3, which built the launcher. It is kept as written because it is the record
> of what the schema was landed against; what the runtime does NOW is
> `docs/design/deployment_supervisor.md`.

```json
"placement": { "spawn": { "count": 2, "options": { "binary": "pf_SubService" } } }
```

`count` is how many processes to start (integer >= 1, default 1). `options` is
**opaque by contract**: its shape belongs to the launcher, and the schema checks
only that it is an object. That is exactly the contract `solver.options`
already has, and it is stated the same way for the same reason -- the schema
has no business knowing a launcher's flags.

A spawn placement says the submitting side will **start and own** local
processes for this binding, rather than binding to services that already
registered. The current runtime resolves a placement against the registry and
starts nothing.

### 2.2 `placement.auto` -- ordered alternatives

> **Retired at W3**, on the same terms as 2.1.

```json
"placement": { "auto": [
  { "explicit": { "serviceIds": [10038] } },
  { "query": { "type": "S", "count": 2 } },
  { "spawn": { "count": 1 } }
] }
```

A non-empty, at-most-four list of placements tried **in order** until one
resolves. Each alternative is itself `explicit`, `query`, or `spawn`.

**`auto` may not nest.** A list whose entries were themselves alternative lists
has no defined try order, so the codec refuses it by name
(`placement.auto_nested`) rather than as an unknown property -- the author
wrote a key that exists, and the useful diagnostic is the one that says what to
do. The bound of four is likewise a refusal rather than a truncation: a list
long enough to need a search strategy needs a strategy this version does not
state.

In C++ the recursion is a `std::vector<pf_PlacementSpec>` inside
`pf_PlacementSpec` -- a vector of an incomplete type, which is well defined --
so one type describes one concept, and `parsePlacementNode` reads both depths
with a single `allowAuto` parameter rather than two functions that could drift.

### 2.3 `runSpec` -- how many times, and on what cadence

```json
"runSpec": {
  "mode": "interval",
  "intervalSeconds": 300,
  "overlap": "skip",
  "warmStart": { "policy": "carry_when_compatible", "fallback": "cold" },
  "stop": { "consecutiveFailures": 3, "maxRuns": 50 }
}
```

| Field | Meaning |
|---|---|
| `mode` | `once` \| `counted` \| `continuous` \| `interval`. Required. |
| `count` | Required **if and only if** `counted`. |
| `intervalSeconds` | Required **if and only if** `interval`. Must be > 0. |
| `overlap` | `skip` (default) drops a run that comes due mid-solve; `queue` holds exactly one behind it. |
| `warmStart.policy` | `carry_when_compatible` (default) or `cold`. |
| `warmStart.fallback` | `cold`, the only defined value. Stated rather than implied. |
| `stop.consecutiveFailures` | Default 3. |
| `stop.maxRuns` | Optional hard ceiling, independent of mode. |

The if-and-only-if is enforced in **both directions**
(`run_spec.count_required` / `run_spec.count_not_applicable`, and the interval
pair). A `count` beside a mode that never reads it is a number the author
expects to matter, so saying nothing would be the worse answer.

**`cron` and `event_triggered` are deliberately NOT in the enum.** They are
roadmap items, and a mode the schema cannot spell cannot be authored and then
silently ignored. Absent from the vocabulary is a stronger guarantee than
present and refused.

An absent `runSpec` and a present one saying `once` mean the same thing
operationally and are deliberately **not the same document**: the second is an
author stating a choice, and a canonical form that erased the statement would
erase it from the hash too.

### 2.4 `observability` -- what streams, and what is displayed

```json
"observability": {
  "results": { "stream": true, "include": ["overall"] },
  "logs": { "display": "none", "persist": true }
}
```

`include` is a non-empty subset of `overall` \| `masters` \| `subproblems`.
`display` is `none` \| `fanin` \| `per_service` \| `tmux`.

**Every default describes what the runtime already does.** That is what makes
the refusal rule on this block stateable at all: a block whose values are all
the documented defaults asks for nothing new and is **accepted**, and a block
asking for anything else is refused. The comparison is field by field against a
default-constructed `pf_ObservabilitySpec`, not against a serialized form, so a
future field arriving with its own default cannot silently widen what is
accepted.

### 2.5 `catalog` -- inert identity metadata

```json
"catalog": {
  "applicationId": "microfactory.router-2",
  "title": "Microfactory Router",
  "tags": ["logistics", "nightly"]
}
```

Who this definition **is**, not what it does. Canonicalized, preserved through
every round trip, and **never refused**: there is no capability behind it for
the runtime to execute, so there is nothing for the ratchet to withhold and no
pass that retires it. It is the one block W0 adds that a later pass will not
have to come back to.

Its only rule is that `applicationId` is a stable ID (`catalog.application_id`),
because a catalog key that cannot be spelled in a path or a topic name is not
a key.

### 2.6 `solver.guarantee` -- what the answer must certify

```json
"solver": {
  "engine": "cbc",
  "guarantee": {
    "requirement": "exact_required",
    "onUncertified": { "action": "fallback", "engine": "clp" }
  }
}
```

`requirement` is `exact_required` (default) or `best_effort`. `onUncertified.
action` is `refuse` (default) or `fallback`; `fallback` requires an `engine`,
and **that engine must itself be legal for the binding's role** per the existing
engine/role table -- a fallback onto an engine the role cannot run is a fallback
that would fail the moment it was taken.

Two rules, two codes, and they are separate on purpose:

| Code | Refused when |
|---|---|
| `solver.guarantee_fallback_engine_required` | `action: fallback` with no `engine`. Refused rather than defaulted, because every candidate default would be the schema choosing an engine the author did not. |
| `solver.guarantee_fallback_engine_role_incompatible` | the named engine is not legal for this role, per the same table `solver.engine_role_incompatible` uses. Reused, not re-stated, so the two cannot drift. |

An `engine` beside `action: refuse` is a **warning**
(`solver.guarantee_fallback_engine_unused`), not an error: it is inert rather
than unsound, and saying so beats silently discarding what the author wrote.

### 2.7 Results envelope: per-node provenance

Each `perNode` entry gains three optional strings:

| Field | Meaning |
|---|---|
| `engine` | the engine that actually solved here, as the solver reported it |
| `terminationStatus` | the engine's own terminal status string, unnormalized |
| `proofStatus` | `proved` \| `unproven` \| `not_applicable` |

**ABSENT means "not observed", never "clean".** The sentence is repeated
verbatim in `pf_Results_Types.h` beside the fields, because these three are the
ones most likely to be misread as a clean bill of health. `proofStatus` is the
sharpest case: **`unproven` and "not observed" are different facts**, and only
the first is something a node said. A reader that collapses them has invented
evidence.

`proofStatus` is a closed vocabulary and the decode runs on a DDS listener
thread, so a word this build does not recognize is dropped to empty rather than
propagated -- propagating it would let an unknown token reach a reader that will
compare it against the three it knows.

**No producer sets any of the three yet.** Landing the shape early is the point
of the pass; filling it in is the engine work.

**E-TRACK PASS 4 IS THAT PRODUCER.** `pf_RmpService_Solver_Manager` populates all
three on its own `perNode` entry, and does so ONLY when its binding carried a
`solver.guarantee` -- because a flat root that always wrote a self-entry would
grow a `perNode` array on every clean run and move the bytes of every result
document a flat price submission has ever produced, which is the rule section 1
of this memo is built on. A binding that asked no question gets no answer, which
is "ABSENT means not observed" read forward. See
[`engine_roles_guarantees.md`](engine_roles_guarantees.md) s6.

---

## 3. The refusal-to-retiring-pass map

A refusal has no lane, produces no output, and costs nothing to lose. Every
line below is pinned by a named test asserting the **exact** code or note text,
so a future edit that widens a predicate by one condition fails a test rather
than silently starting to accept a document.

### 3.1 What W0 adds

| # | Refusal | Code | Retiring pass | Pinned by |
|---|---|---|---|---|
| W1 | `placement.spawn` | ~~`placement.spawn_not_executed`~~ | **RETIRED at W3** | `pf_RefusalInventory_Workbench_Tests.cpp` (case FLIPPED to expect-accept) |
| W2 | `placement.auto` | ~~`placement.auto_not_executed`~~ | **RETIRED at W3** | `pf_RefusalInventory_Workbench_Tests.cpp` (case FLIPPED to expect-accept) |
| W3 | `runSpec.mode: counted` | ~~`run_spec.mode_not_executed`~~ | **RETIRED at W4** -- lane `wb-repeat` | `pf_RefusalInventory_Workbench_Tests.cpp` (case FLIPPED to expect-accept) |
| W4 | `runSpec.mode: continuous` | ~~`run_spec.mode_not_executed`~~ | **RETIRED at W4** -- lane `wb-continuous` | `pf_RefusalInventory_Workbench_Tests.cpp` (case FLIPPED to expect-accept) |
| W5 | `runSpec.mode: interval` | ~~`run_spec.mode_not_executed`~~ | **RETIRED at W4** -- lane `wb-repeat` | `pf_RefusalInventory_Workbench_Tests.cpp` (case FLIPPED to expect-accept) |
| W6 | `observability` differing from the defaults | ~~`observability.not_executed`~~ | **RETIRED at W4** -- lane `wb-logs` | `pf_RefusalInventory_Workbench_Tests.cpp` (case FLIPPED to expect-accept) |
| E1 | `solver.guarantee` present | ~~`solver.guarantee_not_executed`~~ | **RETIRED at E4** -- lanes `pfe-certify`, `pfe-fallback` | `pf_RefusalInventory_Engines_Tests.cpp` (flipped to the executed state) |

`catalog` is **not** in this table and never will be.

**W1 and W2 retired in pass W3, and the retirement is proved rather than
asserted.** `pf_Conductor_Supervisor` starts and OWNS processes per a
`pf_Conductor_DeployPlan`, and an `auto` binding's arms are tried in the
document's own order with every skipped arm's reason recorded. The evidence is
three end-to-end lanes -- `wb-spawn` (a whole constellation started from a
document, reaching `run_generalized.sh`'s own pf002g oracle), `wb-discover`
(the same shape attaching to a constellation it did not start, spawning
nothing, and leaving it running), and `wb-auto` (an empty registry, so the
query arm fails and the spawn arm fires). The two pinning cases were **flipped,
never deleted**, and the two SEMANTIC rules beside them --
`placement.auto_empty` and `placement.auto_nested` -- are document errors
rather than withheld capabilities and are still refused. See
`docs/design/deployment_supervisor.md`.

**On kind.** The capability-expansion taxonomy calls a valid-but-unexecutable
capability a NOTE -- emitted during graph projection, refused at submit by
`pf_Submit_Flow` -- and an unsound request a REFUSAL, a diagnostic code at parse
or build. All seven entries above are NOTE-shaped in nature and land as
REFUSALS in mechanism, because the note emitter lives in
`pf_ProblemGraph_Builder.cpp`, which pass W0 does not own.

The substitution is **strictly tighter and never looser**: a document refused
here was already refused before this pass, when these keys did not exist and
`additionalProperties: false` rejected them. No document's outcome changed, and
the ratchet only ADDED -- which is the standing rule. When W3/W4/E4 land, each
pass may either move its entry onto the note path or retire it outright; either
way the correct edit to the pinning test is to **FLIP the case, never delete
it**, so the retirement is proved rather than merely no longer contradicted.

### 3.2 What W0 inherits, unchanged

Every entry of the capability-expansion campaign's closing inventory still
stands. `tests/unit/pf_RefusalInventory_Tests.cpp` is untouched by W0 and
remains Track 2's file.

| # | Refusal | Kind | Retiring pass |
|---|---|---|---|
| 1 | resource-over-price mid | NOTE | not scheduled -- needs recourse-cost promotion first |
| 2 | lagrangian binding | NOTE | not scheduled |
| 3 | primal_subgradient binding | NOTE | not scheduled |
| 4 | integer resource recourse | REFUSAL | never -- the rule is soundness, not capability |
| 5 | Substitute on a resource child | REFUSAL | never -- same |
| 6 | engine `highs` | NOTE (A1) | **RETIRED at E2** -- lanes `pfe001`, `pfe004h`, `pfe-mixed` |
| 7 | engine `cuopt` | NOTE (A1) | **CONDITIONAL at E3** -- probe-gated; lanes `pfe-cuopt-refusal`, `pfe-cuopt-stub` |
| 8 | `kind: gpu` | NOTE (A2) | **CONDITIONAL at E3** -- the same probe |
| 9 | hybrid downward mixing | REFUSAL | not scheduled |
| 10 | `returnScopes` naming a non-master | REFUSAL | never -- a leaf holds no envelope |
| 11 | price-over-resource mid, nonzero `pf_theta` | REFUSAL | not scheduled -- recourse-cost promotion |
| 12 | nested-RESOURCE tree | NOTE | not scheduled |

Entries 6, 7, and 8 are the ones Track 2 carries into E2/E3. They are pinned in
`pf_RefusalInventory_Tests.cpp` (`inventoryEnginesAndKinds`) and are
**deliberately not duplicated** into `pf_RefusalInventory_Engines_Tests.cpp`:
duplicating them would create a second place to retire them from, which is
precisely the failure the inventory exists to prevent.

### 3.3 Semantic rules, which are not ratchet entries

These are document errors rather than withheld capabilities. They survive
W3/W4/E4 unchanged, and a file that pinned only the ratchet would lose them the
moment its entries flip.

| Code | Refused when |
|---|---|
| `placement.auto_empty` | an `auto` list with no entries |
| `placement.auto_nested` | an `auto` alternative that is itself `auto` |
| `run_spec.count_required` / `run_spec.count_not_applicable` | `count` present exactly when mode is not `counted`, or absent when it is |
| `run_spec.interval_required` / `run_spec.interval_not_applicable` | the same, for `intervalSeconds` and `interval` |
| `solver.guarantee_fallback_engine_required` | `action: fallback` with no engine |
| `solver.guarantee_fallback_engine_role_incompatible` | the fallback engine is illegal for the role |
| `catalog.application_id` | `applicationId` is not a stable ID |

---

## 4. Frozen after this pass

The whole point of consolidating these contracts into one pass is that the
tracks stop editing the same files. **After W0 merges, the following are closed
to both tracks except by an explicit ruling that names this memo:**

| File | Why |
|---|---|
| `pf_problem_input.schema.json` | the wire contract both tracks validate against |
| `pf_ProblemInput.h` / `.cpp` | the codec and the semantic rules, including every refusal in section 3 |
| `pf_Results_Types.h` / `.cpp` | the results envelope both tracks serialize |

"Closed" means closed to **shape** changes. A pass that retires a refusal
necessarily edits `pf_ProblemInput.cpp` to remove the refusal and flips the test
that pinned it; that is the intended path and it is not a shape change. What is
frozen is adding fields, changing canonical emission, or moving a version
string.

Ownership of the two new test files splits immediately:

| File | Owner after merge |
|---|---|
| `tests/unit/pf_RefusalInventory_Workbench_Tests.cpp` | Track 1 (Workbench) |
| `tests/unit/pf_RefusalInventory_Engines_Tests.cpp` | **Track 2 (Engines)** -- created by W0 with exactly one entry, so Track 2 inherits a file it can extend without reconciling a Workbench edit inside it |
| `tests/unit/pf_RefusalInventory_Tests.cpp` | Track 2, untouched by W0 |

The CMake anchors follow the same rule: W0 plants
`# --- we/w additions (problem-input) ---` and `# --- we/w additions ---` and
creates **no** `we/e` anchors. Track 2 plants its own.

---

## 5. What W0 does not claim

Stated plainly, because a contract pass is the easiest place for a capability
claim to appear by accident:

* **Nothing added here executes.** Six of the seven blocks are refused at
  submit; the seventh is inert.
* **No producer sets the three envelope fields.** An envelope from this build
  carries none of them, and the tests assert that in both directions.
* **No lane changed.** The eight enumerated end-to-end lanes are byte-stable
  against their pre-pass baseline, which is what "zero runtime behavior
  change" is asserted by rather than argued for.
* **The refusals are refusals, not notes.** Section 3.1 says why, and says that
  the substitution is tighter rather than looser. A reader who needs the note
  path specifically -- because they are reading `runtimeCompatibilityNotes` --
  will not find these there.
