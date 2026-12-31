# The Workbench & Engines campaign: schema ratchet ledger

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

This is the ledger the Workbench & Engines campaign retires from. It is the
successor to `docs/design/capability_expansion_schema.md`, which is **FINAL and
untouched**: that memo is the closed record of the capability-expansion
campaign, and nothing in this campaign edits it. Where a fact is inherited
rather than new, this file names the section of that memo it comes from and
does not restate it.

Seeded by pass **W0** (contract consolidation) with the additions of its Tasks
1 through 5. Every later pass of either track appends here.

The shape and semantics of every block below are in
`docs/design/workbench_contract.md`. This file is the **ledger**: what was
added, what is withheld, and by which pass it stops being withheld.

---

## 1. The rule this ledger enforces

Inherited verbatim from the capability-expansion campaign, because it is what
made that campaign's results trustworthy:

> A definition the runtime cannot execute must produce a refusal and be
> declined at submit, rather than be half-executed.

and its companion, which is the reason this file exists at all:

> A retirement is earned by a green lane, never by a code reading, and the test
> that pinned the refusal is FLIPPED rather than deleted, so the retirement is
> proved rather than merely no longer contradicted.

**This ledger only ADDS.** No pass of this campaign may delete or weaken an
entry here, or in `capability_expansion_schema.md`, or in any refusal-inventory
test. A pass that earns a retirement marks the entry retired and names the
green lane that earned it; the row stays.

---

## 2. Pass W0 -- what it ADDS

W0 is a contract pass. It changes **no runtime behavior**: it lands the schema
and the results-envelope shape that both tracks need, and refuses every
capability behind them.

### 2.1 Schema additions (Task 1)

| Addition | Where | Optional? | Materialized by default? |
|---|---|---|---|
| `placement.spawn` | `$defs/placement`, third `oneOf` branch | yes | no |
| `placement.auto` | `$defs/placement`, fourth `oneOf` branch | yes | no |
| `runSpec` | `problemDefinition`, top level | yes | no |
| `observability` | `problemDefinition`, top level | yes | no |
| `catalog` | `problemDefinition`, top level | yes | no |
| `solver.guarantee` | `$defs/solver` | yes | no |

`schemaVersion` stays `pf.problem_definition.v1`. The test is
`capability_expansion_schema.md` section 1's, applied unchanged: every addition
is optional and no existing field changed meaning.

**W0 is stricter than that precedent in one respect, deliberately.** T1-1
materialized two defaulted fields and accepted that every problem's
`contentHash` moved (that memo, section 4). W0 materializes **nothing**: each
block is emitted into canonical JSON only when the submitted document carried
it. Inside a present block, defaults ARE written out, so two spellings of the
same schedule hash alike.

**The canonical-bytes proof.** Every `*.problem.json` under `tests/fixtures/`
plus the three `examples/` problem documents -- seven documents -- canonicalized
at the pre-pass commit and again after the edits, and byte-compared. All seven
identical, every `contentHash` unmoved. Unlike T1-1, **no correlation ID in the
system moves with this pass**, which is what lets it claim zero runtime change
rather than argue for it.

### 2.2 Results-envelope additions (Task 5)

| Addition | Where | Optional? |
|---|---|---|
| `engine` | `provenance.perNode[]` | yes |
| `terminationStatus` | `provenance.perNode[]` | yes |
| `proofStatus` | `provenance.perNode[]` | yes |

`pf.results_envelope.v1` stays, on the rule the envelope has stated since P3 and
that `capability_expansion_schema.md` section 1 quotes: a bump is required only
if a field became mandatory or an existing one changed meaning.

**ABSENT means "not observed", never "clean"**, repeated verbatim in the header
beside the fields and asserted in both directions. `unproven` and "not
observed" are different facts and only the first is something a node said.

**No producer sets any of the three.** That is the whole point of a contract
pass: the shape lands once, before either track builds against it.

### 2.3 The refusals W0 adds

Seven, all NOTE-shaped in nature and REFUSAL-shaped in mechanism -- the note
emitter is in `pf_ProblemGraph_Builder.cpp`, which W0 does not own. The
substitution is strictly **tighter, never looser**: every document refused here
was already refused before this pass, when the keys did not exist and
`additionalProperties: false` rejected them. So no document's outcome changed.

| # | Refusal | Code | Retired by | Pinned by |
|---|---|---|---|---|
| W1 | `placement.spawn` | ~~`placement.spawn_not_executed`~~ | **RETIRED at W3** -- lanes `wb-spawn`, `wb-auto` | `pf_RefusalInventory_Workbench_Tests.cpp` (FLIPPED) |
| W2 | `placement.auto` | ~~`placement.auto_not_executed`~~ | **RETIRED at W3** -- lane `wb-auto` | `pf_RefusalInventory_Workbench_Tests.cpp` (FLIPPED) |
| W3 | `runSpec.mode: counted` | ~~`run_spec.mode_not_executed`~~ | **RETIRED at W4** -- lane `wb-repeat` | `pf_RefusalInventory_Workbench_Tests.cpp` (FLIPPED) |
| W4 | `runSpec.mode: continuous` | ~~`run_spec.mode_not_executed`~~ | **RETIRED at W4** -- lane `wb-continuous` | `pf_RefusalInventory_Workbench_Tests.cpp` (FLIPPED) |
| W5 | `runSpec.mode: interval` | ~~`run_spec.mode_not_executed`~~ | **RETIRED at W4** -- lane `wb-repeat` | `pf_RefusalInventory_Workbench_Tests.cpp` (FLIPPED) |
| W6 | `observability` differing from the documented defaults | ~~`observability.not_executed`~~ | **RETIRED at W4** -- lane `wb-logs` | `pf_RefusalInventory_Workbench_Tests.cpp` (FLIPPED) |
| E1 | `solver.guarantee` present | ~~`solver.guarantee_not_executed`~~ | **RETIRED at E4** -- lanes `pfe-certify`, `pfe-fallback` | `pf_RefusalInventory_Engines_Tests.cpp` (flipped to the executed state, never deleted) |

Every message **names the pass that retires it**, so a reader who hits one
learns both that it is deliberate and when it stops being so.

**`catalog` is not on this list and never will be.** It is inert identity
metadata: there is no capability behind it, so there is nothing to withhold and
no pass that retires it. It is the one block of this pass a later pass does not
have to come back to.

### 2.4 The semantic rules W0 adds

Document errors rather than withheld capabilities. They are **not ratchet
entries**: they survive W3/W4/E4 unchanged, and a test file that pinned only the
ratchet would lose them the moment its entries flip.

| Code | Refused when |
|---|---|
| `placement.auto_empty` | an `auto` list with no entries |
| `placement.auto_nested` | an `auto` alternative that is itself `auto` |
| `run_spec.count_required` | mode `counted` with no `count` |
| `run_spec.count_not_applicable` | `count` beside a mode that never reads it |
| `run_spec.interval_required` | mode `interval` with no `intervalSeconds` |
| `run_spec.interval_not_applicable` | `intervalSeconds` beside a mode that never reads it |
| `solver.guarantee_fallback_engine_required` | `action: fallback` with no engine |
| `solver.guarantee_fallback_engine_role_incompatible` | the fallback engine is illegal for the binding's role |
| `catalog.application_id` | `applicationId` is not a stable ID |

One warning, deliberately not an error:
`solver.guarantee_fallback_engine_unused`, for an engine named beside
`action: refuse`. It is inert rather than unsound, and saying so beats silently
discarding what the author wrote.

### 2.4a WHAT E2 RETIRES -- the ledger entry (E-track pass 2)

**One entry, and it is not from the table above.** E2 retires `engine highs`,
which is entry 6 of the capability-expansion closing inventory pinned in
`tests/unit/pf_RefusalInventory_Tests.cpp` -- not a W0 ratchet entry. It is
recorded here because this file is the campaign's ledger and a retirement that
appeared only in Track 2's test file would be invisible to it.

| Retired | Was pinned by | Kind | Earned by |
|---|---|---|---|
| `engine highs` | `pf_RefusalInventory_Tests.cpp` entry 6 | NOTE | lanes `pfe001`, `pfe004h`, `pfe-mixed` |

**Flipped, never deleted**, per the `workbench_contract.md` s3.1 ruling: entry 6
now ASSEMBLES an `engine: highs` definition at a legal role and asserts submit
accepts it, so the retirement is proved rather than merely no longer
contradicted.

**The retirement is bounded by ROLE, and that bound is part of it.** E2 landed
per-binding dispatch on `priceSubproblem`, `resourceSubproblem` and
`resourceMaster`, and deliberately not on `priceMaster`, where dip is pinned --
`AlpsDecompModel::solve()` is a coordinator that selects its own IP solver
internally, so there is no seam site to dispatch at. `highs` therefore left the
role-unconstrained set in `solverEngineAllowedForRole()` and is now refused at a
price master through the standing `solver.engine_role_incompatible` code -- no
new code string, no new message. An engine that were executable AND
role-unconstrained would be accepted at a price master and then silently
rerouted through DIP, which is the failure the inventory exists to prevent.

**`engine cuopt` and `kind gpu` are UNTOUCHED** and remain refused with
byte-identical messages, asserted explicitly at E2:

```
The current runtime does not execute solver engine 'cuopt'; the definition is valid and refused at submit.
The current runtime does not execute GPU solvers; the definition is valid and refused at submit.
```

Both retire at **E3**, per `workbench_contract.md`'s retirement map. The
`solver.guarantee` entry E1 in the table above is unchanged and still retires at
**E4**; E2 did not touch it, and the guarantee's fallback-engine role rule
inherits E2's role table for free, because
`solver.guarantee_fallback_engine_role_incompatible` is decided against the same
`solverEngineAllowedForRole()`.

### 2.4b WHAT E3 CONVERTS -- the ledger entry (E-track pass 3)

**Two entries, and neither is RETIRED. Both become CONDITIONAL, which is a
THIRD kind of ledger outcome this pass introduces.**

`engine cuopt` and `kind gpu` no longer have an answer fixed at build time. The
cuOpt adapter is compiled into every build -- there is **no build-time
dependency on cuOpt anywhere**, the entire API surface being reached through
`dlopen`/`dlsym` at run time -- so whether a document naming either may execute
is **measured at validation time** by `pf_CuOptProbe`:

```
lib_missing | symbol_mismatch:<name> | no_gpu   ->  REFUSED, and the note NAMES which
ok                                              ->  ACCEPTED
```

**The refusing branch is byte-compatible with what E2 pinned.** The probe's
outcome is *appended* to the existing note, never substituted, so every
assertion matching `does not execute solver engine 'cuopt'` or `does not
execute GPU solvers` still matches:

```
The current runtime does not execute solver engine 'cuopt'; the definition is valid and refused at submit. (cuopt probe: lib_missing)
```

**BOTH branches are pinned, and that is the point of the new kind.** A
conditional asserted only on its refusing side is satisfied by a probe
hard-wired to false -- indistinguishable from a correct implementation on every
machine in the default matrix, all of which lack a GPU. Entries 7 and 8 in
`pf_RefusalInventory_Tests.cpp` therefore each assert the refusal *and* the
acceptance, and lanes `pfe-cuopt-refusal` and `pfe-cuopt-stub` do the same end
to end through `pf_App`.

**THE PAIRING RULE applies, so the role entries land in this pass.** cuopt is
legal at `priceSubproblem` and `resourceSubproblem` only: `resourceMaster` is
refused because `caps().mip` is false and that role performs an integral solve,
and `priceMaster` stays dip. **`Custom` is now the sole role-unconstrained
name.** The role check fires FIRST and does not consult the probe -- an illegal
role refuses whatever the machine has installed.

**One entry is ADDED**, not converted: `E2 cuopt in a MIP-requiring position`,
in `pf_RefusalInventory_Engines_Tests.cpp`. It is a **capability** refusal and
is deliberately NOT conditional -- installing cuOpt and plugging in a GPU flips
entries 7 and 8 and must never flip this one.

**`solver.guarantee` (entry E1) is UNTOUCHED** and still retires at **E4**,
asserted byte-identical this pass.

E3 adds **no CSV transition row** (the 76-row table is frozen) and **no new
error code**: the role refusal travels through the standing
`solver.engine_role_incompatible`.

### 2.4c WHAT E3b, E3c AND E3d CHANGE -- the supervised smoke station's ledger entries

Three passes ran after WE merge 3, on a machine with a real cuOpt library and a
real GPU. **None of them touches the SCHEMA, adds an error code, adds a CSV row,
or moves any ratchet entry.** They are recorded here because a ledger that
listed only schema events would leave the campaign's last three passes invisible,
and because one of them changed what a stamp literal can say.

| Pass | Ratchet effect | Schema effect | What it actually changed |
|---|---|---|---|
| **E3b** | **none** | **none** | Lanes only. Staging-time LP relaxation of the pfe001 COPIES for both gated lanes, with the committed fixtures proved byte-identical to HEAD on every run. Its product is a MEASUREMENT: relaxing integrality changed nothing, because the price dispatch consulted neither the model nor the engine. Finding **F2**, ledgered in `engines_close.md` s4.1. Both lanes' new checks were written and left RED rather than softened |
| **E3c** | **none** | **none** | One dispatch site. The price child now reads `getNumIntegers()` on the container it already holds and branches: integers reach `solveMip()` and stamp the unchanged `price_subproblem_mip`; zero integers reach `solveLp()` and stamp the NEW **`price_subproblem_lp`**. This is the only vocabulary this ledger gains from the three passes, and it is a LOG STAMP, not a document field, not a status code and not a CSV action |
| **E3d** | **none** | **none** | Two engine adapters. `pf_Engine_Clp::solveLp` no longer reads status off the caller's container (finding **F3a**), and `pf_Engine_Symphony` gained the `solveLp()` its `caps().lp` had always claimed (finding **F3b**). **`caps()` is byte-unchanged in both adapters** -- symphony's `lp` bit did not flip, it ACQUIRED AN IMPLEMENTATION, which is the ratchet's own discipline applied to a capability claim |

**THE ONE NEW VOCABULARY ITEM, stated precisely.** `price_subproblem_lp` is a
`pf_LogEngineSolve` role literal. The MIP arm is the identical call with the
identical arguments stamping the identical literal, so every inherited lane is
byte-stable across E3c **by construction** rather than by hope -- and that was
measured, not argued: the seven CPU lanes reproduce one normalized sha and the
integral fixtures were re-run with `--keep` to prove the MIP arm is the arm they
take.

**WHAT THE STATION PROVED THAT NO EARLIER PASS COULD.** `engines_close.md` s2
opens with "NO cuOpt LIBRARY HAS EVER BEEN LOADED BY THIS CAMPAIGN." That
sentence is now historical for two of its three consequences: the declaration
subset **has** been verified against a shipping library's header and export
table, and the adapter's arithmetic **has** been checked -- cuopt returned
`5.999999999998` against highs' `6.0` and clp's `6.0` on one relaxed instance
whose hand oracle is 6.0. **The third consequence stands unchanged: cuOpt's dual
sign convention has still never been measured**, because pricing consumes
`objective` and `primal` only, so the `'L'`-row negation remains a labeled
hypothesis at three sites. It is item 1 of the engines roadmap in
[`we_campaign_close.md`](we_campaign_close.md).

### 2.5 What W0 RETIRES

**Nothing.** W0 is a contract pass; it executes no capability and therefore
earns no retirement. Recorded explicitly because "a pass that retired nothing"
and "a pass that forgot to say what it retired" must not look the same in this
ledger.

W0 also adds **no CSV transition row** (the 76-row table is frozen) and **no
error code to the status vocabulary**.

---

## 3. The retirement schedule this campaign is working toward

Each row is a promise made by a refusal message, and the pass named is the one
whose green lane must earn it.

| Pass | Retires | What it has to build |
|---|---|---|
| ~~**W3**~~ **LANDED** | W1, W2 -- both RETIRED | a launcher the submitting side owns (`pf_Conductor_Supervisor`), and try-in-order placement resolution (`pf_Conductor_DeployPlan`); lanes `wb-spawn`, `wb-discover`, `wb-auto` |
| ~~**W4**~~ **LANDED** | W3, W4, W5, W6 -- all four RETIRED | a scheduler with overlap and warm-start policy (`pf_Conductor_RunScheduler`), a persistent results plane (`pf_run` / `pf_result_event`, `results.query` / `results.follow`), and the log router (`pf_Conductor_LogRouter`); lanes `wb-repeat`, `wb-continuous`, `wb-results`, `wb-logs` |
| ~~**W5**~~ **LANDED** | **nothing -- W5 retires NOTHING, deliberately** | the prompt-pack compiler (`pf promptpack build` and `tests/promptpack/build_pack.sh`, byte-equal), a deterministic conformance corpus whose authority is the REAL validator (`pf_PromptPack_Conformance`), and the REWIRE that ends the capability document's drift: `capabilities` engines are now READ from `pf_ProblemInput::solverEngineIsExecutable()` and `pf_SolverEngineRegistry`, so the ratchet and the document that reports it cannot disagree again |
| ~~**E2**~~ **LANDED** | inherited 6 (`highs`) -- RETIRED | link HiGHS and give it a role in the engine/role table; lanes `pfe001`, `pfe004h`, `pfe-mixed` |
| ~~**E3**~~ **LANDED** | inherited 7, 8 (`cuopt`, `kind: gpu`) -- **CONVERTED to CONDITIONAL, not retired**; adds E2 (cuopt MIP-beta) | a dlopen-loaded, probe-gated cuOpt adapter with no build-time dependency (see s2.4b) |
| ~~**E4**~~ **LANDED** | E1 -- **RETIRED** | done: `caps().proofStatuses` is the certificate vocabulary (true for clp/cbc/symphony/highs, FALSE for cuopt), and the fallback path branches on it at both a price child (certification) and a resource child (ray capability). Adds two SEMANTIC refusals -- `solver.guarantee_ray_capability_required` and `solver.guarantee_fallback_ray_incapable` -- which are document errors rather than ratchet entries and therefore retire never |

**TRACK 2 IS CLOSED WITH THIS PASS.** Every engines-side entry the campaign
scheduled has reached its terminal state: entry 6 RETIRED at E2, entries 7 and 8
CONVERTED to CONDITIONAL at E3, entry E1 RETIRED at E4. Entry E2 (the cuopt
MIP-beta) was ADDED at E3 and is not scheduled to retire -- it is a capability
refusal, and per E3's standing rule hardware must never widen a capability claim.
See [`engines_close.md`](engines_close.md).

**W5 is the Track-1 close, and it is the only pass in this campaign that
retires nothing.** That is not an omission. Every earlier W pass earned a
retirement by building the capability a refusal was withholding; W5 builds a
DOCUMENT, and a document that retired a refusal would be a capability claim
made by prose. What it does instead is make the capability document unable to
lie: the engines list is sourced from the two runtime surfaces that decide it
rather than kept by hand beside them.

**The drift this ended was real and had already happened.** The `capabilities`
verb's hand-kept engine list said `highs` was refused and would retire at E2.
E2 landed at WE merge 2 and the runtime began executing `highs`. The document
went on saying refused, the two test sites that pinned it went on passing --
because each was a hand-kept expectation compared against a hand-kept
statement -- and nothing anywhere failed. Both pinning sites were flipped in
W5 under the R13 standing class, each strictly sharper, and
`pf_PromptPack_Conformance` now asserts that the snapshot committed in the tree
equals what the build generates, so the same class of drift fails a test
instead of accumulating.

Inherited entries 6, 7, and 8 are pinned in
`tests/unit/pf_RefusalInventory_Tests.cpp` (`inventoryEnginesAndKinds`), which
W0 does not touch and which remains Track 2's file. They are **deliberately not
duplicated** into the new engines inventory: two places to retire one refusal
from is exactly the failure the inventory exists to prevent.

The remaining capability-expansion entries -- 1, 2, 3, 9, 11, 12 -- are not
scheduled by this campaign and keep the status
`capability_expansion_close.md` section 4 gave them. Entries 4, 5, and 10 are
soundness rules rather than withheld capabilities and retire never.

---

## 4. Freeze

After W0 merges, `pf_problem_input.schema.json`, `pf_ProblemInput.h/.cpp`, and
`pf_Results_Types.h/.cpp` are closed to **shape** changes by both tracks. A pass
that retires a refusal necessarily edits the codec to remove it and flips the
test that pinned it; that is the intended path and is not a shape change. What
is frozen is adding fields, changing canonical emission, or moving a version
string. See `docs/design/workbench_contract.md` section 4 for the ownership
split of the test files and the CMake anchors.

---

## 5. FINAL

**THIS LEDGER IS FINAL AS OF THE M1 CAMPAIGN CLOSE (2026-08-14).**

Every entry the Workbench & Engines campaign scheduled has reached its terminal
state, and this document is closed to further campaign entries:

* **Track 1**, workbench entries W1-W6: **all six RETIRED** (W1, W2 at W3; W3,
  W4, W5, W6 at W4), every one FLIPPED rather than deleted, each with the lane
  that executes the capability it was withholding.
* **Track 2**: inherited entry 6 (`highs`) **RETIRED at E2**; entries 7
  (`cuopt`) and 8 (`kind: gpu`) **CONVERTED to CONDITIONAL at E3** with both
  branches pinned; entry E1 (`solver.guarantee`) **RETIRED at E4**; entry E2
  (the cuopt MIP-beta) **ADDED at E3** and deliberately never scheduled to
  retire, because hardware must never widen a capability claim.
* **W5 retires nothing, deliberately**, and it is the only pass in the campaign
  with an empty retirement column.
* **E3b, E3c and E3d move no ratchet entry and change no schema** (s2.4c).
  Their product is a fix, a rule and a measurement: the price dispatch now
  consults the model, the LOCALITY RULE now governs what an engine may ask a
  container, and both gated GPU lanes are green on real hardware -- `cuopt-smoke`
  16/16 and `cuopt-roles-smoke` 13/13, with cuopt `5.999999999998`, highs `6.0`
  and clp `6.0` on one relaxed instance.

The freeze in section 4 stands. `tests/fixtures/pf_solver_state_transitions.csv`
is unmoved at **76** data rows and no pass in this campaign added one. The
campaign's close memo is [`we_campaign_close.md`](we_campaign_close.md); the two
track closes are [`workbench_close.md`](workbench_close.md) and
[`engines_close.md`](engines_close.md).

A later campaign opens its own ledger. Nothing further is added here.
