# The prompt pack

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

This memo records what `promptpack/` is, how `pf promptpack build` assembles
it, how the capability snapshot is generated rather than written, and the
method by which the pack was minimized. It also states, plainly, the two
things the pack is not.

**Zero LLM calls exist anywhere in this repository's tests.** Not in this
lane, not in any lane, not behind a flag. `pf_PromptPack_Conformance` asserts
it by searching both trees for the shapes a model call takes, so the claim is
checked rather than promised.

---

## 1. What a prompt pack is here

A model-neutral bundle of text that a caller loads before asking a model to
turn a user's problem into a PlasticFog document. One bundle per mode:

| Mode | Input it expects | Document it emits |
|---|---|---|
| `natural_language` | prose | `pf.problem_definition.v1` |
| `mathematical_form` | LaTeX or a written formulation | `pf.problem_definition.v1` |
| `foreign_aml` | AMPL / GAMS / Pyomo / JuMP / MathProg | `pf.problem_definition.v1` |
| `legacy_zimpl` | Zimpl the user already has | `pf.problem_definition.v1` |
| `patch` | a change request against a submitted problem | `pf.problem_update.v1` |

Every mode loads the same core, the same two schemas, the same generated
capability snapshot and the same repair protocol; the mode file and its
examples are what differ. The manifest states each mode's component list in
full, in assembly order, and repeats the shared six rather than factoring them
out. The repetition is the point: what a mode contains is what the manifest
says, line by line, with no implicit prefix a reader has to hold in their head.

### The KB-era stack is superseded and was not imported

Nothing was carried over from the earlier Rf_KB prompt stack. Specifically
absent, and absent on purpose:

* **Host A `.ini` paths.** The document is JSON and the pipeline is
  prose -> ProblemSpec -> `pf.problem_definition.v1`. There is no `.ini` in it.
* **The raw-SQL registry.** Services are found through placement resolution
  against the registry, and a document never spells a query in SQL.
* **Generated C++.** The pack produces documents, not code.
* **"You must not ask follow-up questions."** The core carries a
  clarification POLICY instead: eleven named categories where a question is
  legitimate, at most five grouped questions per round, and three assumption
  modes so the caller chooses whether questions are allowed at all. A blanket
  ban on asking produces confident documents built on guesses, which is the
  most expensive failure mode available to a modeling assistant.

---

## 2. The pieces

### `core/core_protocol.md` -- always loaded

The core carries only what every mode needs: the pipeline, the rule that
mechanical validation is the authority, the rule that a capability absent from
the snapshot may not be named, the modeling and coupling invariants distilled
from `pf_ProblemInput_README.md`, the `runId` rule, the clarification policy,
and the response protocol.

Two of those deserve naming here because they are what the pack is FOR.

**Mechanical validation is the authority, and the model proposes.** The pack
never asks a model to certify its own output. Every document it produces is
checked by `pf spec validate`, whose verdict is final and whose error codes
are the repair vocabulary. A pack that told a model to "make sure the document
is valid" would be asking for a claim, and a claim is exactly what a validator
exists to replace.

**Never invent a capability absent from the snapshot.** The alternative is a
model that produces a document naming an engine or a run mode the build does
not execute, which validates as a definition and is refused at submit -- a
round trip through the whole system to learn something the snapshot said up
front. `unsupported` is a first-class response type for this reason.

### `schemas/` -- machine-readable, two files

`response_envelope.schema.json` fixes the one JSON object a response is:
`response_type` in {`clarification_request`, `problem_spec_candidate`,
`patch_candidate`, `unsupported`}, plus `request_id`, `assumptions[]`,
`warnings[]` and a `payload` whose shape follows from the type.
`clarification.schema.json` fixes one question: `question_id`, `question`,
`why_it_matters`, optional `choices[]`, `suggested_default`, `blocking`.

They are Draft 2020-12 and are shipped as schemas rather than prose because a
caller that wants to reject a malformed response should not have to parse
English to do it.

### `capabilities/generated_capability_snapshot.json` -- GENERATED

See section 4. This is the file the pass exists for.

### `modes/` and `examples/`

One instruction file per mode, and at least one input-to-document example pair
per mode. The example inputs are freshly authored tiny texts. Two of them take
their SHAPE from `pf003m` (a price-directed split) and `pf004b` (a two-stage
resource-directed formulation), because those shapes are the ones the runtime
proves on every lane -- but not one byte is copied from a frozen fixture, and
the documents are a fraction of their size.

### `repair/validation_repair_protocol.md`

The validator's stable codes mapped to what to change, grouped by family, with
the `_not_executed` suffix called out separately because a ratchet refusal is
not a document error and repairing it by mangling the document is the wrong
move.

**The bounded-retry contract lives in the CALLER, not the model.** The
protocol says so in its second paragraph. A model told to "retry until valid"
will loop, and a model told how many retries it has will spend them. The
caller holds the budget; the model answers once per request.

---

## 3. The assembler

    pf promptpack build --mode <m> [--pack-root DIR] [--out FILE|-]
    tests/promptpack/build_pack.sh --mode <m> [--pack-root DIR] [--out FILE|-]

Both produce the same bytes. The format:

    === PlasticFog prompt pack ===
    packVersion: <v>
    mode: <m>
    components: <n>

    --- BEGIN component: <path> ---
    <the file's bytes, verbatim>
    --- END component: <path> ---

The only transformation applied to any component is that a file whose last
byte is not a newline gets one, so its last line cannot run into the END
marker. Everything else is a copy.

**A failure publishes no pack.** Without `--out`, both write the per-component
report to standard error before the pack goes to standard output, so a report
that cannot be written leaves the pack unwritten; with `--out FILE` the pack is
written first and the report names it, and a report that cannot be written
removes the file. Either ends with status 1.

### Why there are two implementations

A prompt pack that can only be assembled by a compiled binary is a pack people
will copy by hand once and hold a stale copy of forever. The script path needs
no build and no daemon. That is a real cost -- two implementations of one
format, including two parsers of the manifest -- and it is paid deliberately,
with `pf_PromptPack_Conformance` comparing sha256 across all five modes on
every run. The manifest's parsed subset is kept tiny for exactly this reason;
its own header states the grammar in five lines, and both parsers implement
those five lines.

The script path does NOT regenerate the snapshot. It has no registry to ask.
It assembles whatever snapshot is on disk, which is why the conformance lane
runs the binary path first: the binary regenerates, the script agrees. A
script that quietly wrote its own snapshot would be a second source of
capability truth, which is precisely what this pass exists to eliminate.

### Byte stability, stated exactly

**"Byte-stable given identical inputs" means the same machine, the same probe
state, and the same session.** The conformance lane proves it by building each
mode twice and comparing sha256.

**The snapshot is a MACHINE capability statement.** A different machine, or the
same machine after a solver library is installed, legitimately produces
different bytes -- and that is the snapshot being correct, not the assembler
being unstable. The conformance corpus therefore never keys an expectation to
a probe-dependent field.

---

## 4. The capability snapshot: generated, not written

### The drift, which had already happened

The `capabilities` verb landed in W2 with a hand-kept engine list and a
comment naming W5 as the pass that would rewire it. At WE merge 2 the E-track's
pass E2 retired `engine highs` and the runtime began dispatching it at three
roles. The document went on saying `highs` was refused and would retire at E2.

**Nothing failed.** The two test sites that pinned the list -- one in
`tests/e2e/assert_wb_basic.sh`, one in `tests/unit/pf_Conductor_Tests.cpp` --
went on passing, because each compared a hand-kept expectation against a
hand-kept statement. Two copies of one stale sentence agree with each other
indefinitely.

### What the snapshot now reads

Two surfaces, asked separately, on every call:

**The codec** (`pf_ProblemInput`, already a dependency of `pf_conductor_api`):

* the engine VOCABULARY is the `pf_SolverEngine` enum, so an engine no document
  can name cannot appear in the snapshot;
* `executable` is `pf_ProblemInput::solverEngineIsExecutable()`, the same
  predicate `pf_ProblemGraph_Builder` consults to decide whether to attach the
  runtime-compatibility note that refuses the submission. One predicate, no
  copy, so the document and the refusal cannot disagree;
* `roles` is `solverEngineAllowedForRole()` asked once per service role.

**The backend registry** (`pf_SolverEngine.h`, Track 2's, included READ-ONLY
and linked as a library):

* `backend.registered` is the registry's own fact and is deliberately
  different from the codec's: E1 shipped `highs` REGISTERED and NOT executable
  for a whole pass, and collapsing the two would have made that state
  unsayable;
* `backend.caps` is `describeAll()` carried VERBATIM -- every key the registry
  reports, copied through with no field list on the consuming side to keep in
  step.

### Why verbatim carry rather than a field list

Because of what is coming. Pass E3 makes `cuopt` and `kind: gpu` conditional
on a runtime probe, and `describeAll()` gains a probe outcome per conditional
engine. With a verbatim carry that value appears in the snapshot with no edit
to the capabilities verb at all. A fixed list of caps keys would have been the
same drift in a smaller box.

**On this machine, today**, E3 has not merged into this branch: the registry
carries `cbc`, `clp`, `highs`, `symphony` and no probe surface exists
(`probeOutcome` and `lib_missing` appear nowhere in the tree at this commit).
`cuopt` is therefore reported as unconditionally not executable with
`retiringPass: E3`, which is what is TRUE here. When E3 lands, `cuopt` gains a
backend entry whose caps carry the probe outcome, and the snapshot says so
without a line changing in `pf_Conductor_ControlApi.cpp`.

### What is still stated by hand, and why it cannot rot

`retiringPass`. No runtime surface knows which pass retires a refusal; that
lives in the refusal inventory. It is emitted ONLY for an engine the codec
reports as not executable, so the moment a pass retires the refusal the field
disappears with the refusal it annotates. A stale pass name cannot outlive the
thing it names, and `pf_Conductor_Tests` asserts that no executable engine
carries one.

### `dip` is the proof that both sources were read

`dip` is executable from a document and is deliberately absent from the backend
registry -- `pf_SolverEngine.h` records at length why: `AlpsDecompModel::solve()`
is a decomposition COORDINATOR that selects its own IP solver, so registering
it beside clp/cbc/symphony would put a thing that CALLS engines into the list
of engines. If either source were inferred from the other, `dip` would come out
wrong. Both flip sites assert it.

### The identity that closes the loop

`pf capabilities --json` and the injected snapshot are the SAME BYTES, and the
conformance lane asserts it two ways: the snapshot inside the freshly built
pack, and the snapshot committed in the source tree. The second is the drift
guard -- a registry change without a regenerated snapshot fails a test.

---

## 5. The conformance corpus

`pf_PromptPack_Conformance`, 51 checks. Its authority is the REAL validator:
every golden and every adversarial goes through
`pf_App --problem <doc> --source-root <dir> --dry-run`, which is exactly what
`pf spec validate` execs and calls its authority.

**The goldens ARE the pack's own examples.** Not copies -- the same files, read
from `promptpack/examples/`. A pack cannot ship an example that fails
validation, because the example is the golden and the lane runs it. An examples
directory that drifted from what the validator accepts would teach a model to
produce refused documents, which is the most expensive way a prompt pack can
be wrong.

Six adversarials, each a near-miss of a real golden, each keyed on code AND
JSON Pointer:

| Document | Expected code | Pointer |
|---|---|---|
| `a01_unknown_engine` | `schema.enum` | `/topology/nodes/workshop_a/services/priceSubproblem/solver/engine` |
| `a02_guarantee_fallback_role` | `solver.guarantee_fallback_engine_role_incompatible` | `.../solver/guarantee/onUncertified/engine` |
| `a03_auto_nested` | `placement.auto_nested` | `.../placement/auto/1/auto` |
| `a04_counted_without_count` | `run_spec.count_required` | `/runSpec/count` |
| `a05_runspec_mode_cron` | `schema.enum` | `/runSpec/mode` |
| `a06_owner_outside_boundary` | `coupling.owner_outside_boundary` | `/topology/boundaries/depot_to_route_west/coupling/declarations/0/ownerNodeId` |

**Both, because two of the six share a code.** a01 and a05 are both
`schema.enum` and only the pointer tells them apart; a check on the code alone
would pass if one document started firing the other's rule.

**Every expectation is environment-independent, and that is a rule.** Four are
document errors from `workbench_contract.md` section 3.3, which survive
W3/W4/E4 unchanged. a02 also fires `solver.guarantee_not_executed` -- a ratchet
refusal retiring at E4 -- so the expectation requires the PRESENCE of the
role-incompatibility code and never the absence of anything else; it still
holds after E4, because a fallback onto an engine the role cannot run is wrong
whether or not guarantees execute.

**`engine: cuopt` is FORBIDDEN as an adversarial.** E3 makes it conditional on
a probe, so an expectation keyed to it would pass on a machine without cuOpt
and fail on a machine with it. A conformance corpus whose verdict depends on
what is installed is not a conformance corpus.

### What the corpus does not check

The `pf.problem_update.v1` document in the patch example is not run through
`pf spec validate` -- that verb takes a definition. What is checked is the pair
the update sits between: the base it was built against and the document it
produces, both clean definitions in their own right. Applying an RFC 6902
update is covered by `pf_ProblemInput_Tests`, and re-checking it here would
need a second applier, which is a second implementation of the thing being
trusted.

---

## 6. Minimization method

**The target is the smallest bundle that passes the conformance suite.** The
method is mechanical: remove material, rerun `pf_PromptPack_Conformance`, and
keep only what correctness needs.

That method has a real limit and it is worth stating rather than glossing.
The conformance suite checks the pack's ARTIFACTS -- that the assembler is
deterministic, that the snapshot is current, that the goldens validate and the
adversarials refuse with their exact codes. It does not check whether a model
reading the pack produces better documents, because doing so would require
calling a model, and no test in this repository calls one.

So minimization here is a floor, not a ceiling: it removes material the
artifacts prove unnecessary, and it cannot remove material that only a model's
behavior would show to be unnecessary.

**Cross-model evaluation is a HUMAN activity and lives outside this
repository.** Loading a mode's pack into two or three models, giving them the
same request, and comparing what comes back is how the prose earns its length.
That work does not belong in a ctest lane and is not simulated by one.

### What minimization actually removed

Word counts per mode, as `pf promptpack build` reports them:

| Mode | Components | Words | Bytes | Mode file alone |
|---|---|---|---|---|
| `natural_language` | 8 | 4829 | 37887 | 595 |
| `mathematical_form` | 8 | 4713 | 37110 | 520 |
| `foreign_aml` | 8 | 4939 | 39099 | 608 |
| `legacy_zimpl` | 8 | 4952 | 38803 | 667 |
| `patch` | 10 | 5315 | 42771 | 778 |

The core is **1163 words** and the repair protocol is **1419**; together they
are 2582, which is more than half of every mode's bundle, and they are the
half every mode shares. Mode files run 520 to 778 words. A mode instruction
approaching the core's length would mean an invariant had been written into
one mode that belonged in all of them, and the table is the check on that.

`patch` is the largest bundle and legitimately so: it is the only mode whose
example is a TRIPLE (base, update, applied) rather than a pair, because an
update document cannot be read without the document it was built against.

---

## 7. What this pass does not claim

* **The pack has not been evaluated against a model.** See section 6. What is
  proven is that it assembles deterministically, that its capability statement
  is generated from the live runtime, and that every document it carries as an
  example is one the real validator accepts.
* **The pack does not retire a refusal, and W5 retires nothing.** A document
  that retired a refusal would be a capability claim made by prose. The
  campaign ledger records W5 as the only pass with an empty retirement column,
  and says why.
* **The snapshot describes THIS machine.** Section 3 states the scope. A
  snapshot copied to another machine is a statement about the machine it was
  generated on.
* **The pack is not a schema.** `pf_problem_input.schema.json` is the wire
  contract; the pack teaches a model to produce documents that satisfy it, and
  the validator is what decides whether one does.

---

## As built at AG3

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

Everything above this line is W5's and is unchanged. This section records what
pass AG3 changed about the pack, because three of the statements above are no
longer true of it and saying so here is better than editing them and losing what
they said at the time.

**Full detail is in [`corpus.md`](corpus.md).** This is the delta.

### The three statements above that AG3 supersedes

* **s2, `modes/` and `examples/`:** "at least one input-to-document example pair
  per mode ... Two of them take their SHAPE from `pf003m` and `pf004b`." The
  examples are no longer pairs and no longer two-node. Each is a TRIPLE -- request,
  response envelope, document -- and the set spans all four shapes the runtime
  executes. Still not one byte is copied from a frozen fixture.
* **s5, the conformance corpus:** "`pf_PromptPack_Conformance`, 51 checks ...
  Six adversarials." It is **111 checks**, eleven adversarials, and every document
  is run against TWO gates rather than one. The six adversarials that were there
  are byte-identical.
* **s6, the word-count table.** Superseded by the table below. The core is no
  longer half of every bundle.

### What AG3 changed, in one list

1. **The examples are the four executable shapes.** Flat price, nested price with
   a mid, flat resource, and the mixed factory shape, plus an engine-variety
   document, a legacy conversion, a patch triple and one deliberately
   `--deep`-refused query-placed document. Ten in all, every one all-inline, every
   master carrying `#@begin_constraints`, every price boundary on
   `authoring_convention`.
2. **The core gained three sections.** The Zimpl authoring invariants (section 5),
   the shape menu (6) and the agreement protocol (7). All three are shared
   material, so they are in the core rather than repeated per mode -- which is the
   rule s6 above states, applied.
3. **The core gained the two-gate workflow and the query caveat**, in section 2,
   and a twelfth clarification category -- *whether and how to decompose* -- with
   its structured choices and a `pf-hint` request format, in section 9.
4. **The repair protocol gained the `zimpl.*` family and the deep gate's
   `placement.*` refusal**, mapping all six codec marker codes, both reviewer
   codes, and each of `zimpl.compile_failed`'s four `cause=` tokens to an action.
5. **`legacy_zimpl`'s advice was REVERSED in two places.** It used to say prefer
   `side_declaration` for any conversion, and it used to say do not add markers if
   the source has none. Both were wrong for a decomposed model, and the survey and
   the reviewer are what measured it.
6. **A fourth conformance claim.** The examples must be coherent triples: an
   envelope's `payload.document` must be the document beside it.

### The word-count table, superseding s6's

Measured through the SCRIPT path (`tests/promptpack/build_pack.sh --mode <m>`), so
these are `wc -w` and `wc -c` and are comparable with each other and with
[`authoring_survey.md`](authoring_survey.md) s1.3's figures, which the "before"
column reproduces exactly.

| Mode | Components | Words | Bytes | Mode file bytes |
|---|---|---|---|---|
| `natural_language` | 8 -> **14** | 4945 -> **20143** | 38219 -> **152665** | 3797 -> **5298** |
| `mathematical_form` | 8 -> 8 | 4829 -> **10021** | 37442 -> **71804** | 3395 -> **5183** |
| `foreign_aml` | 8 -> 8 | 5055 -> **11238** | 39431 -> **82169** | 4091 -> **6428** |
| `legacy_zimpl` | 8 -> 8 | 5068 -> **10672** | 39135 -> **75966** | 4195 -> **6339** |
| `patch` | 10 -> 10 | 5451 -> **12261** | 43103 -> **88814** | 5093 -> **6838** |

The shared components:

| Component | Words | Bytes |
|---|---|---|
| `core/core_protocol.md` | 1163 -> **3431** | 7565 -> **21568** |
| `repair/validation_repair_protocol.md` | 1419 -> **2535** | 8885 -> **15562** |

**`natural_language` is four times the size it was, and eight of its fourteen
components are examples.** It carries one worked triple per shape, because prose is
the only mode that arrives with no structural hint in it and therefore the only one
that must be able to produce any of the four. The other four modes arrive with
their structure visible in the input and carry one example each. Two goldens --
`flat_dw_engines` and `flat_dw_query` -- are deliberately NOT bundled: each teaches
a FIELD rather than a shape, and both fields are stated in the core and the repair
protocol, where a rule belongs. They are pack examples and conformance goldens all
the same, and the lane runs them.

**The core is no longer more than half of every bundle**, and s6's check on that
ratio no longer bites the way it did. What replaced it: no mode file exceeds 6838 bytes,
against a core of 21568, so the ratio the check was defending -- shared
material dominating mode-specific material -- holds by a wider margin than before.

### The minimization pass, and its honest limit

s6's method was applied: draft the text, remove material, rerun
`pf_PromptPack_Conformance`, keep what correctness needs. The criterion was
written down BEFORE the removals:

> Every sentence must be traceable to a rule the CORPUS exercises or a code the
> codec or the reviewer emits, AND must be actionable by the model reading it. A
> sentence stating a fact the model cannot act on comes out. A sentence repeating
> a rule another component of the SAME BUNDLE already states comes out.

The second clause has a boundary that matters here: **only duplication WITHIN one
bundle is redundancy.** Two mode files saying the same thing costs a reader
nothing, because a caller loads one mode. Duplication between the core and a mode
file costs every reader of that mode.

Eight removals, net **-806 bytes**:

| File | Kind | Bytes | What came out |
|---|---|---|---|
| `core_protocol.md` | **WRONG** | +166 | the nine-character constraint-name bound. The draft stated it of the AUTHORED label; it is a bound on the COMPILED name, which carries what Zimpl appends, so `subto rmp_001:` compiles to `"rmp_001_"` and passes. As drafted it would have had a model reject its own correct row names. Replaced by the convention, which satisfies the bound as a side effect -- the only removal that added bytes, and it added them to stop saying something false |
| `core_protocol.md` | UNACTIONABLE | -203 | "the entry file's name is part of the output". A rule about renaming model FILES, in a pack that tells the model to emit inline sources, and no golden names a file |
| `core_protocol.md` | HEDGE | -40 | two sentences qualifying a claim the sentence above already made |
| `core_protocol.md` | TIGHTEN | -2 | the shape menu restating a rule section 5 carries with its repair |
| `modes/natural_language.md` | IN-BUNDLE | -248 | two of core section 5's rules restated verbatim, in a bundle that loads section 5 |
| `modes/legacy_zimpl.md` | IN-BUNDLE | -319 | the core's stub-construction mechanism restated. The conversion needs the reversal, the symptom and the repair, not the mechanism |
| `repair/validation_repair_protocol.md` | TIGHTEN | -14 | one rule said three ways |
| `modes/legacy_zimpl.md` | UNACTIONABLE | -146 | two sentences saying that this file's OWN earlier advice had been wrong. A prompt-pack reader holds one version of the text and cannot see the one being corrected, so a reference to it is noise the model cannot act on. The reversal is recorded in this memo and in `corpus.md`, where a reader who wants the history will look |

**The suite was green at 111 checks before the removals and green at 111 after**,
which is exactly the limit s6 states and is worth restating rather than glossing:
**the conformance target does not read the prose.** Removing prose can never fail
it, so the suite's greenness is evidence that the removals broke no artifact and is
NOT evidence that what remains is necessary. The one removal that found a real
defect -- the nine-character bound -- was found by reading the rule back against
its enforcing site in `pf_RmpService_Solver_Manager.cpp`, not by the suite.

Cross-model evaluation remains a human activity outside this repository, and the
bundle above is four times the size of the one that has never had it. That is the
largest single thing this pass leaves unproven.
