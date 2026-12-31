# The authoring survey (pass AG0)

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

This memo is the opening pass of the Authoring & Generation (AG) campaign. It
is a READ-ONLY survey of the tree at `40b0822`: what exists for authoring
today, which fixtures and shapes exercise it, what the build actually executes,
and the file-and-caller topology pass AG1 would have to touch to build the
deterministic model-level reviewer. The predecessor ledger,
[`fr_campaign_schema.md`](fr_campaign_schema.md), is **FINAL and untouched**;
this pass changes no source file, no fixture, no test and no existing memo.

Its companions are
[`zimpl_authoring_conventions.md`](zimpl_authoring_conventions.md), which
carries the rules themselves, and
[`ag_campaign_schema.md`](ag_campaign_schema.md), which is the AG ledger.

Everything below is measured or quoted. Where the survey proposes rather than
reports -- the extraction boundary, the parity mechanism, the code family --
the section says PROPOSED, and the AG1 review pins it.

---

## 1. What exists for authoring today

### 1.1 The shape of the problem: front, middle, back

The tree already has the FRONT half of authoring and the BACK half. It lacks
the middle.

| Half | What it is | Where it lives | State |
|---|---|---|---|
| **Front** | The prompt pack: a model-neutral bundle a caller loads before asking a model to turn a problem into a document. Five modes, a generated capability snapshot, a repair protocol, goldens that are the pack's own examples | `promptpack/`, `tests/promptpack/`, [`prompt_pack.md`](prompt_pack.md) | **BUILT** at pass W5 |
| **Middle** | A deterministic MODEL-LEVEL reviewer: something that reads the Zimpl a document carries and says, before any constellation starts, whether the conventions of [`zimpl_authoring_conventions.md`](zimpl_authoring_conventions.md) are satisfied | -- | **ABSENT** |
| **Back** | The codec, the compatibility ratchet, the catalog, the conductor and the solver plane | `pf_ProblemInput.*`, `pf_ProblemGraph_Builder.*`, `pf_Conductor*`, the five services | **BUILT** |

**What "the middle is absent" means precisely.** `pf spec validate` execs
`pf_App --problem <doc> --source-root <dir> --dry-run`
(`pf_Conductor.cpp:1611`), which runs the codec, the semantic validator, the
placement translation and the graph projection, and exits at
`pf_Submit_Flow.cpp:2838-2921` **without compiling a model**. The only
model-text rules it applies are `pf_ProblemInput::validateZimplContent()`'s
seven codes (`model.empty`, `model.nul_byte`, `zimpl.marker_first_line`,
`zimpl.marker_line`, `zimpl.marker_nested`, `zimpl.marker_order`,
`zimpl.marker_pairing`) -- that is, the marker discipline and nothing else --
plus two structural rules the graph builder can reach from SOURCE text:
`topology.mid_interface_unresolved` (declared variable base names) and
`boundary.recourse_cost_not_supported` (the epigraph symbol in an objective
statement).

The conventions memo catalogs **51 rule ids in 50 blocks. 14 blocks are
CHECKED-BY-CODEC, 24 are CHECKED-AT-RUNTIME, and 12 are UNCHECKED.** So a
little over a quarter of the authoring surface is decided before a document is
accepted; about half is decided by a live service compiling the model, where
the author sees a Zimpl error or a mapping failure rather than a rule; and the
rest is not decided at all.

### 1.2 The pack, inventoried

Complete file list, `find promptpack tests/promptpack -type f | sort`:

```
promptpack/capabilities/generated_capability_snapshot.json
promptpack/core/core_protocol.md
promptpack/examples/foreign_aml/ampl_blending.document.json
promptpack/examples/foreign_aml/ampl_blending.input.md
promptpack/examples/legacy_zimpl/flat_depot.document.json
promptpack/examples/legacy_zimpl/flat_depot.input.md
promptpack/examples/mathematical_form/two_stage_capacity.document.json
promptpack/examples/mathematical_form/two_stage_capacity.input.md
promptpack/examples/natural_language/two_workshops.document.json
promptpack/examples/natural_language/two_workshops.input.md
promptpack/examples/patch/raise_iterations.applied.document.json
promptpack/examples/patch/raise_iterations.base.document.json
promptpack/examples/patch/raise_iterations.input.md
promptpack/examples/patch/raise_iterations.update.json
promptpack/manifest.yaml
promptpack/modes/foreign_aml.md
promptpack/modes/legacy_zimpl.md
promptpack/modes/mathematical_form.md
promptpack/modes/natural_language.md
promptpack/modes/patch.md
promptpack/repair/validation_repair_protocol.md
promptpack/schemas/clarification.schema.json
promptpack/schemas/response_envelope.schema.json
tests/promptpack/adversarials/a01_unknown_engine.problem.json
tests/promptpack/adversarials/a02_guarantee_fallback_role.problem.json
tests/promptpack/adversarials/a03_auto_nested.problem.json
tests/promptpack/adversarials/a04_counted_without_count.problem.json
tests/promptpack/adversarials/a05_runspec_mode_cron.problem.json
tests/promptpack/adversarials/a06_owner_outside_boundary.problem.json
tests/promptpack/build_pack.sh
tests/promptpack/EXPECTED.tsv
tests/promptpack/GOLDENS.tsv
tests/promptpack/run_conformance.sh
```

**The manifest's grammar, from its own header** (`promptpack/manifest.yaml`,
lines 16-20) -- five lines, because two YAML parsers is where a byte difference
comes from:

```
#   * a blank line, or a line whose first non-space character is '#', is skipped
#   * `key: "value"` at column 0 sets a scalar
#   * `modes:` at column 0 opens the mode table
#   * `  <name>:` at two spaces names a mode
#   * `    - "path"` at four spaces appends one component to that mode
```

**The component list per mode.** Four modes carry the same eight components,
differing only in the mode file and its example pair; `patch` carries ten,
because its example is a TRIPLE (base, update, applied):

```
core/core_protocol.md
schemas/response_envelope.schema.json
schemas/clarification.schema.json
capabilities/generated_capability_snapshot.json
modes/<mode>.md
examples/<mode>/<example>.input.md
examples/<mode>/<example>.document.json            [patch: .base, .update, .applied]
repair/validation_repair_protocol.md
```

### 1.3 The mode table, measured this pass against the memo

Measured through the SCRIPT PATH only (`tests/promptpack/build_pack.sh --mode
<m> --out -`), because AG0 invokes no `pf` verb.

| Mode | Components (now / memo) | Bytes (now / memo s6) | Mode file words (now / memo) |
|---|---|---|---|
| `natural_language` | 8 / 8 | 38219 / 37887 | 595 / 595 |
| `mathematical_form` | 8 / 8 | 37442 / 37110 | 520 / 520 |
| `foreign_aml` | 8 / 8 | 39431 / 39099 | 608 / 608 |
| `legacy_zimpl` | 8 / 8 | 39135 / 38803 | 667 / 667 |
| `patch` | 10 / 10 | 43103 / 42771 | 778 / 778 |

**The bytes moved by EXACTLY +332 in all five modes, and nothing else moved.**
That is the drift [`prompt_pack.md`](prompt_pack.md) s3 predicts and licenses:
the capability snapshot is generated, and it grew. Proved directly rather than
inferred --

```
$ git diff --stat f20799a HEAD -- promptpack/ tests/promptpack/
 .../generated_capability_snapshot.json             |  18 +++-
 tests/promptpack/run_conformance.sh                | 108 +++++++++++++++++++++
 2 files changed, 123 insertions(+), 3 deletions(-)

$ git show f20799a:promptpack/capabilities/generated_capability_snapshot.json | wc -w -c
    317    4138
$ wc -w -c < promptpack/capabilities/generated_capability_snapshot.json
    342    4470          <-- +332 bytes, the whole of every mode's delta
```

(`f20799a` is the W5 commit that authored `prompt_pack.md`.) **The component
count and the "mode file alone" column are IDENTICAL to the memo in all five
rows, so no static text moved and there is no finding.** The word column is
not comparable: the memo states its figures "as `pf promptpack build` reports
them" and this pass may not run that verb (R9), so the numbers above are
`wc -w`, which tokenizes differently. The core is 1163 words and the repair
protocol 1419 by `wc -w`, matching the memo exactly, which is the check that
the difference is in the snapshot's tokenization rather than anywhere else.

### 1.4 The committed capability snapshot

`promptpack/capabilities/generated_capability_snapshot.json`, engines verbatim:

| name | executable | roles | backend.registered | backend.caps (verbatim) |
|---|---|---|---|---|
| `symphony` | true | `priceSubproblem` | true | deterministic t, dualRays f, duals f, executable t, gpu f, lp t, mip t, mipStarts f, proofStatuses t, reducedCosts f, warmStartDual f, warmStartPrimal f |
| `dip` | true | `priceMaster` | **false** | (none -- no backend entry at all) |
| `clp` | true | `priceSubproblem`, `resourceMaster`, `resourceSubproblem` | true | deterministic t, dualRays t, duals t, executable t, gpu f, lp t, mip **f**, mipStarts f, proofStatuses t, reducedCosts t, warmStartDual t, warmStartPrimal t |
| `cbc` | true | `priceSubproblem`, `resourceMaster`, `resourceSubproblem` | true | deterministic t, dualRays f, duals f, executable t, gpu f, lp t, mip t, mipStarts f, proofStatuses t, reducedCosts f, warmStartDual f, warmStartPrimal f |
| `highs` | true | `priceSubproblem`, `resourceMaster`, `resourceSubproblem` | true | deterministic t, dualRays t, duals t, executable t, gpu f, lp t, mip t, mipStarts f, proofStatuses t, reducedCosts t, warmStartDual f, warmStartPrimal f |
| `cuopt` | **false**, `retiringPass: E3` | `priceSubproblem`, `resourceSubproblem` | true | deterministic **f**, dualRays f, duals t, executable **f**, gpu **t**, lp t, mip **f**, mipStarts f, proofStatuses f, reducedCosts t, warmStartDual f, warmStartPrimal f |

The rest of the snapshot, also verbatim: `frontends: ["zimpl"]`;
`coordinationMethods: ["dantzig_wolfe", "benders"]`; `solverKinds` executable
`["cpu"]` and refused `["gpu"]`; `placementModes` executable
`["explicit","query","spawn","auto"]`, refused empty; `runSpecModes` executable
`["once","counted","continuous","interval"]`, refused empty; `runSpecOverlap`
executable `["skip","queue"]`, refused empty; `logDisplayModes` executable
`["none","fanin","per_service","tmux"]`, refused empty;
`deferredVerbPrefixes: []`; `protocolVersion: 1`;
`schema: "pf.problem_definition.v1"`; `engineBackendView: "registry"`;
`commands: true`; `updates: true`; twenty-two verbs ending
`promptpack.build`.

**The committed snapshot is not identical to what this build generates**, and
that is checked rather than assumed. `pf_PromptPack_Conformance`'s drift guard
reports, in this session's run:

```
PASS  DRIFT GUARD: the COMMITTED snapshot differs from this build ONLY by the
cuOpt availability probe -- the committed snapshot was generated with cuopt
refused and this build probes it executable; the difference is exactly the
probe-derived field(s) executable, retiringPass, warmStartDual, warmStartPrimal
```

An AG3 corpus keyed on `cuopt`'s executability would therefore pass on one
machine and fail on another, which is why `engine: cuopt` is already forbidden
as a conformance adversarial.

### 1.5 The conformance corpus

`tests/promptpack/EXPECTED.tsv`: **6 data rows** after 27 comment lines. Three
tab-separated columns: file, expected code, expected JSON Pointer. Both are
asserted, because two of the six share a code and only the pointer tells them
apart.

| Document | Code | Pointer |
|---|---|---|
| `a01_unknown_engine.problem.json` | `schema.enum` | `/topology/nodes/workshop_a/services/priceSubproblem/solver/engine` |
| `a02_guarantee_fallback_role.problem.json` | `solver.guarantee_fallback_engine_role_incompatible` | `/topology/nodes/stage_two/services/resourceSubproblem/solver/guarantee/onUncertified/engine` |
| `a03_auto_nested.problem.json` | `placement.auto_nested` | `/topology/nodes/group_north/services/priceSubproblem/placement/auto/1/auto` |
| `a04_counted_without_count.problem.json` | `run_spec.count_required` | `/runSpec/count` |
| `a05_runspec_mode_cron.problem.json` | `schema.enum` | `/runSpec/mode` |
| `a06_owner_outside_boundary.problem.json` | `coupling.owner_outside_boundary` | `/topology/boundaries/depot_to_route_west/coupling/declarations/0/ownerNodeId` |

`tests/promptpack/GOLDENS.tsv` carries six rows over five modes (patch
contributes two), and every one is the pack's own example file rather than a
copy of it.

**The conformance count measured this pass: `ASSERT PASS (promptpack) -- 51
check(s)`**, matching [`prompt_pack.md`](prompt_pack.md) s5's 51 exactly.

**Not one of the 51 checks reads a line of Zimpl.** The corpus proves the
assembler is deterministic, that the snapshot is current, that the goldens
validate and the adversarials refuse -- all at the DOCUMENT level. That is the
gap AG1 fills and AG3 has to span.

### 1.6 The clarification policy

`promptpack/core/core_protocol.md` s6 names **eleven** categories in which a
question is legitimate, in this order:

```
the feasible region / the objective / integrality / units / the time horizon /
data semantics / decomposition ownership / coupling variables /
an authority boundary / a required guarantee / the meaning of an update
```

with "at most five questions per round", grouped, each carrying
`why_it_matters`, a `suggested_default` and a `blocking` flag. Three assumption
modes, the caller sets one: `interactive`, `defaults_allowed`,
`fail_on_ambiguity`.

**A decomposition category EXISTS and it is not the one AG3 needs.**
`decomposition ownership` is about WHO DECIDES a symbol that already crosses a
boundary; `coupling variables` is about WHICH symbols cross. Neither is about
WHETHER TO DECOMPOSE, or how. Plan decision A8's two-problem split (translate
the AML versus discover the decomposition) has no category today, and the
detector is a ledgered spike rather than a mode. Recorded here so AG3 adds one
rather than stretching an existing one.

### 1.7 The correction of the handoff brief

The brief that opened this campaign made two claims about the tree that are
false at `40b0822`, and both matter because they would have scoped AG1 wrongly.

**Claim 1: "there is no authoring verb."** There is. `pf promptpack build
--mode <m> [--pack-root DIR] [--out FILE|-]` is verb 22 of 22, named
`promptpack.build` in the capability snapshot's own verb list and documented in
[`workbench_close.md`](workbench_close.md) s1's command table. It has a second,
build-free implementation at `tests/promptpack/build_pack.sh`, and
`pf_PromptPack_Conformance` asserts the two agree by sha256 across all five
modes. What is true, and is the useful version of the claim, is that **there is
no authoring verb that reviews a MODEL** -- see s1.1.

**Claim 2: "there are zero AMPL and natural-language references."** There are.
`git grep -lw AMPL` returns five files:

```
docs/design/prompt_pack.md
promptpack/examples/foreign_aml/ampl_blending.document.json
promptpack/examples/foreign_aml/ampl_blending.input.md
promptpack/modes/foreign_aml.md
tests/promptpack/adversarials/a03_auto_nested.problem.json
```

and `foreign_aml` is one of the five pack modes, with AMPL named first in its
input list ("AMPL / GAMS / Pyomo / JuMP / MathProg",
[`prompt_pack.md`](prompt_pack.md) s1). `natural_language` is likewise a mode,
with its own instruction file, its own example pair and its own golden.

**What the brief was probably reaching for, and which IS true:** no AMPL, GAMS,
Pyomo, JuMP or MathProg is ever PARSED by this tree. The pack teaches a model
to read one and emit a PlasticFog document; nothing here consumes a foreign
AML, and plan decision A11 keeps it that way. The distinction is not
pedantic -- AG1 could otherwise be scoped to build a foreign-AML front end that
already exists in the only form the campaign wants it in.

---

## 2. The fixture-and-shape inventory

Every problem document under `tests/fixtures/`, plus the pack's own examples.
"Placement" is the form every binding in that document uses.

### 2.1 The price-directed fixtures

| Fixture | Shape | Engines by role | Placement | Lane(s) / assert | ORACLE | Compiled artifacts |
|---|---|---|---|---|---|---|
| `pf003m/Pf_003.problem.json` | 5 nodes, 4 boundaries, all `price_directed`/`dantzig_wolfe`, `authoring_convention`. Root `plant`; MID `line_m` (priceSubproblem up, priceMaster down); leaves `leaf_l`, `cell_c1`, `cell_c2` | all DEFAULT (dip at master, symphony at subproblems) | explicit | `run_nested.sh` / `assert_nested.sh` | **5.0** (`ORACLE_OBJ=5.0`, `ORACLE_TOL=0.005`, `assert_nested.sh:38-39`), from `Pf_003_mono.zpl` | `M_rmp.mps`, `M_rmp.tbl`, `M_rmp.block`, `Pf_003_mono.mps`, `Pf_003_mono.tbl` |
| `pf003m/Pf_003_scopes.problem.json` | as above, plus `returnScopes: ["overall","line_m"]` | as above | explicit | `run_nested.sh --scopes-lane` / `assert_nested_scopes.sh` | 5.0, inherited | shares the above |
| `pf005x/Pf_005x.problem.json` | 5 nodes, 4 boundaries, MIXED: `plant`->`line_m` and `plant`->`leaf_l` price/DW `authoring_convention`; `line_m`->`robot_r1`/`robot_r2` resource/benders `side_declaration`. `line_m` is priceSubproblem UP and **resourceMaster** DOWN | `plant` dip; `line_m` resourceMaster cbc; `leaf_l` default; robots clp | explicit | `run_nested.sh --mixed-lane` / `assert_mixed.sh` | **5.0** (`ORACLE_OBJ=5.0`, `assert_mixed.sh:50`), from `Pf_005x_mono.zpl`; the memo notes 4 is "the answer a mid that ignored its robots gives" | `Pf_005x_mono.mps`, `Pf_005x_mono.tbl` |
| `pfe001/Pf_e001.problem.json` | 3 nodes, 2 boundaries, flat price/DW `authoring_convention` | dip / **highs** x2 | explicit | `run_engines.sh --lane pfe001` / `assert_pfe001.sh` | **6.0** (`ORACLE="6.0"`, `assert_pfe001.sh:47`), hand-flattened `Pf_e001_mono.zpl` | `Pf_e001_mono.mps`, `Pf_e001_mono.tbl` |
| `pfe001/Pf_e001_defaults.problem.json` | as above | all DEFAULT | explicit | `run_engines.sh` (defaults lane) | 6.0, shared | shares the above |
| `pfe001/Pf_e001_mixed.problem.json` | as above | dip / symphony + highs | explicit | `run_engines.sh --lane pfe-mixed` / `assert_pfe_mixed.sh` | 6.0, shared | shares the above |
| `pfe001/Pf_ecert_certify.problem.json` | as above, plus `solver.guarantee` | dip / highs x2 | explicit | `assert_pfe_certify.sh` | 6.0, shared | shares the above |
| `pfe001/Pf_ecuopt_legal.problem.json` | as above | dip / **cuopt** x2 | explicit | `assert_pfe_cuopt_stub.sh`, `assert_pfe_cuopt_refusal.sh` (`--dry-run` only) | -- (a refusal/acceptance lane, not an objective lane) | shares the above |
| `pfe006/Pf_e006*.problem.json` (10 documents) | 3 nodes, 2 boundaries, flat price/DW `authoring_convention`; the variants differ only in `solver.speculation`, `guarantee.certification` and `riderTimeout` | dip / highs x2 (two variants: cuopt x2) | explicit | `run_engines.sh --lane pfe006-{k1,farm,debt,sampled,escalate,...}` | **-61.0** (`ORACLE_OBJECTIVE="-61.0"`, `assert_pfe006_farm.sh:121`), with `ORACLE_ROUNDS=5` at K>1 against 6 at K=1 | `Pf_e006_mono.mps`, `Pf_e006_mono.tbl` |
| `wb001/Wb_001.problem.json` | the pf003m nested shape, re-authored for the workbench | all DEFAULT | explicit | `run_workbench.sh` (wb-basic) | -- (a verb lane) | none |
| `wb002/Wb_002_{auto,query,spawn}.problem.json` | 4 nodes, 3 boundaries, flat price/DW | all DEFAULT | **auto / query / spawn**, one document each | `run_workbench.sh --scenario wb-{auto,discover,spawn}` | -- | none |
| `wb003/Wb_003_{repeat,continuous,interval,logs,scopes}.problem.json` | the nested shape plus a `runSpec` / `observability` / `returnScopes` variation each | all DEFAULT | explicit | `run_workbench.sh --scenario wb-{repeat,continuous,logs,results}` | -- | none |

### 2.2 The resource-directed fixtures

| Fixture | Shape | Engines by role | Placement | Lane(s) / assert | ORACLE | Compiled artifacts |
|---|---|---|---|---|---|---|
| `pf004b/Pf_004b.problem.json` | 3 nodes, 2 boundaries, FLAT `resource_directed`/`benders`, `side_declaration`. `cell_to_robot_a` carries 3 declarations (`slot_1`, `slot_2`, `epigraph`), `cell_to_robot_b` carries 2 | resourceMaster **cbc**; resourceSubproblem **clp** x2 | explicit | `run_resource.sh` / `assert_resource.sh` | **40.0** (`ORACLE="40.0"`, `run_resource.sh:78`), from `Pf_004b_mono.zpl`, vendored SYMPHONY cross-checked with cbc | `Pf_004b_mono.mps`, `Pf_004b_mono.tbl` |
| `pfe004h/Pf_e004h.problem.json` | the same shape and the same models | **highs** at all three roles | explicit | `run_engines.sh --lane pfe004h` / `assert_pfe004h.sh` | **40.0, deliberately the SAME oracle** -- "an engine that was wrong in the same direction as its oracle would pass" (`assert_pfe004h.sh:11-18`) | shares `Pf_e004h_mono.*` |
| `pfe004h/Pf_e005c_{fallback,nofallback}.problem.json` | the same shape | highs master; **cuopt** children | explicit | `assert_pfe_fallback.sh` | -- (a ray-capability lane) | shares the above |
| `pfe004h/Pf_ecuopt_master.problem.json` | the same shape | **cuopt at resourceMaster** (illegal) | explicit | `assert_pfe_cuopt_refusal.sh` (`--dry-run`) | -- (a refusal lane) | shares the above |

### 2.3 The prompt pack's own examples

All five are TWO-node, ONE-boundary documents with `explicit` placement, DEFAULT
engines and `coupling.mode: side_declaration` carrying exactly one declaration.
None is run by any end-to-end lane; each is validated by
`pf_PromptPack_Conformance` through `pf_App --dry-run`.

| Example | Shape |
|---|---|
| `natural_language/two_workshops.document.json` | `plant` -> `workshop_a`, price/DW |
| `mathematical_form/two_stage_capacity.document.json` | `stage_one` -> `stage_two`, **resource/benders** |
| `foreign_aml/ampl_blending.document.json` | `blend` -> `group_north`, price/DW |
| `legacy_zimpl/flat_depot.document.json` | `depot` -> `route_west`, price/DW |
| `patch/raise_iterations.{base,applied}.document.json` | `depot` -> `route_west`, price/DW; the same shape either side of an RFC 6902 update |

**Three observations that bear directly on AG3.**

1. **The pack's examples and the runtime's fixtures do not overlap in
   shape.** Every pack example is two nodes and one boundary; every price
   fixture the runtime proves is three or five nodes. **No pack example is a
   mid**, and no pack example uses `authoring_convention`, which is the mode
   every price lane in the tree actually runs.
2. **The pack's examples use `side_declaration` on PRICE boundaries.** Nothing
   in the runtime consumes coupling declarations on a price boundary -- the
   `pf.coupling.*` stamps are emitted on RESOURCE boundaries only, and
   deliberately (`pf_ProblemGraph_Builder.cpp:1256-1264`). The examples are
   valid, and they teach a convention the runtime ignores.
3. **No pack example carries compiled artifacts and none is run.** They are
   proved to VALIDATE, never to SOLVE.

### 2.4 Checked-in compiled artifacts and their provenance

`find tests/fixtures -name '*.mps' -o -name '*.tbl' -o -name '*.block'`, 24
files. Three distinct provenances:

| Group | Files | Produced by | Quoted provenance |
|---|---|---|---|
| **Monoliths** | `pf00{3m,4b,5x}/*_mono.{mps,tbl}`, `pfe00{1,4h,6}/*_mono.{mps,tbl}` | a hand-flattened `.zpl` compiled and solved independently, to BE the oracle | `run_resource.sh:31-36`: "THE ORACLE IS INDEPENDENT. 40.0, from `tests/fixtures/pf004b/Pf_004b_mono.zpl` ... cross-checked with the vendored cbc (Objective value 40.00000000)" |
| **The mid's distributed forms** | `pf003m/M_rmp.{mps,tbl,block}` | the mid's own master model, compiled and REGENERATED at N2c | [`mid_node_runtime.md`](mid_node_runtime.md) s4b.1: "`M_rmp.mps`, `M_rmp.tbl` and `M_rmp.block` were regenerated, and the 45-check `pf_MidPricing_Tests` gate was re-run against the corrected artifacts" -- and s7.2 records the finding that made it necessary: "the fixture's distributed forms had never been compiled" |
| **The seed pf001/pf002 pair** | `tests/fixtures/pf001_Pf.{mps,tbl}`, `pf002_Pf.{mps,tbl,block}`, `pf002_Test2Graph.{g,gmap}` | earlier passes' captured runtime output | -- |
| **The parity goldens** | `zimpl_parity/rmp_pf002/golden/Pf.{mps,tbl}`, `sub_pf002/golden/10058.{mps,tbl}`, plus `exit_status.txt` and the `err_syntax` stderr | the reference CLI, from inputs captured out of a live pf002 run | `tests/fixtures/zimpl_parity/README.md`: "repo HEAD `a757c95792551e480e57bb9d3b30d5c9b0707036` ... `RESULT: PASS (pf002, 1s)`, objective 5.33 ... The goldens were then regenerated from these exact inputs by running the reference CLI (`~/dev/vendor/install/zimpl/bin/zimpl`, version 3.8.0) ... and each one was verified byte-identical to the file the live run itself produced." |

**The parity goldens are the only checked-in artifacts that reproduce a
runtime compile input-for-input.** That is why s4.4 recommends building AG1's
parity oracle on them rather than on the monoliths.

### 2.5 Which conventions each fixture exercises

Rule ids are [`zimpl_authoring_conventions.md`](zimpl_authoring_conventions.md)'s.

| Fixture | Conventions it is the ONLY exerciser of |
|---|---|
| `pf003m` | Z17 (a master gets `per_service_id` whole), Z28 (unblocked columns at a MID are interface columns), Z30 (objective scoping), Z31 (`with card` guards), Z32/Z33 (the mid rules), Z34 (a mid's own `subprobs.data`), and the correct form of Z29 |
| `pf004b` | Z35-Z44 on the FLAT resource shape; the two-vocabulary translation with names that DIFFER |
| `pf005x` | Z15 (a resource child is not prefaced), Z45/Z46 (pure feasibility), Z47's composed branch; the two-vocabulary translation with names that are SHARED |
| `pfe001` / `pfe006` | the flat price shape at non-default engines; no Zimpl convention uniquely |
| `pfe004h` | Z43's blind spot: `highs` is mip-capable and legal at `resourceSubproblem`, so Z44 is the only rule holding |
| `wb002` | placement forms only |
| `zimpl_parity` | Z48 (both `conNameFormat`s), Z50 (the entry name in `NAME`), and the compile-failure contract |

**Nothing exercises Z10, Z11, Z12, Z18, Z29's refusal, Z39 or Z50's
violation.** Those are the corpus gaps AG3 inherits.

---

## 3. The executable frontier

What a generator may target at `40b0822`, and what it may not. Every row names
the test that pins it, so the table is a reading of the code rather than a
statement about it. Sources: `tests/unit/pf_RefusalInventory_Tests.cpp` (the
twelve capability-expansion entries), `..._Workbench_Tests.cpp` (W1-W6, all
retired), `..._Engines_Tests.cpp` (E1, E2 and the SF/FR entries), and the
committed capability snapshot.

### 3.1 Shapes

| Shape | State | Pinned by |
|---|---|---|
| Flat price/DW: root master over leaf subproblems | **EXECUTES** | `run_scenario.sh`, `run_engines.sh`; the base case of every inventory test |
| Nested price/DW: a MID, price up and price down | **EXECUTES** | `run_nested.sh`; the absence of a note is the N2c point, `pf_RefusalInventory_Tests.cpp` `inventoryHybridDownwardMixing()`'s control |
| Flat resource/benders: root master over leaf subproblems | **EXECUTES** | `run_resource.sh`; `resourceBoundaryIsExecutable()`'s first branch |
| Mixed: PRICE parent over a MID whose downward face is resource/benders, with pure-feasibility recourse | **EXECUTES** | `run_nested.sh --mixed-lane`; `resourceBoundaryIsExecutable()`'s composed branch |
| Resource-over-price mid (a resource boundary ABOVE a price subtree) | **REFUSED** (note) | `pf_RefusalInventory_Tests.cpp` `inventoryResourceOverPriceMid()` -- entry 1 |
| Nested RESOURCE tree (a resource boundary whose child is a mid) | **REFUSED** (note) | `inventoryNestedResourceTree()` -- entry 12 |
| Hybrid downward mixing (one node mastering some children price and others resource) | **REFUSED** (`topology.mixed_downward_paradigms`) | `inventoryHybridDownwardMixing()` -- entry 9 |
| Price-over-resource mid with NONZERO `pf_theta` cost | **REFUSED** (`boundary.recourse_cost_not_supported`) | `inventoryRecourseCostPromotion()` -- entry 11 |
| A NESTED topology started by the workbench's own supervisor | **NOT BUILT** | [`workbench_close.md`](workbench_close.md) s6 row 13: "this build stages exactly ONE RMP directory" |

### 3.2 Bindings

| Binding | Paradigm | State | Pinned by |
|---|---|---|---|
| `dantzig_wolfe` | price | **EXECUTES** | every price lane |
| `benders` | resource | **EXECUTES** (flat and composed only) | `run_resource.sh`, `run_nested.sh --mixed-lane` |
| `lagrangian` | price | **REFUSED** (note) | `inventoryUnexecutedBindings()` -- entry 2; the C4 control that proves the N5b retirement is about benders rather than about non-DW bindings |
| `primal_subgradient` | resource | **REFUSED** (note) | `inventoryUnexecutedBindings()` -- entry 3 |

### 3.3 Engines by role

From `pf_ProblemInput::solverEngineAllowedForRole()`
(`pf_ProblemInput.cpp:5999-6021`), which is the same predicate the capability
snapshot reads.

| Role | Legal engines | Default | Refused-and-why |
|---|---|---|---|
| `priceMaster` | `dip` only (plus `custom`) | `dip` | everything else is `solver.engine_role_incompatible`. `highs` and `cuopt` are deliberately NOT here: DIP is a coordinator that picks its own IP solver, so an accepted-but-rerouted engine would be a silent lie |
| `resourceMaster` | `cbc`, `clp`, `highs` (plus `custom`) | `cbc` | `cuopt` excluded because `caps().mip` is false -- entry E2, and it NEVER retires on hardware |
| `priceSubproblem` | `symphony`, `clp`, `cbc`, `highs`, `cuopt` (plus `custom`) | `symphony` | -- |
| `resourceSubproblem` | `clp`, `cbc`, `highs`, `cuopt` (plus `custom`) | `clp` | `cbc`/`symphony`/`dip` additionally refused by `problem.integer_resource_recourse` -- **and `highs`, which is equally mip-capable, is NOT** (see Z43) |

`custom` is the sole role-unconstrained name left; its own executability
refusal is what guards it. `cuopt` is CONDITIONAL: entries 7 and 8 of the
capability-expansion inventory pin BOTH branches explicitly, so the answer does
not depend on what is installed.

### 3.4 Kinds, placement, run modes, observability

| Capability | State | Pinned by |
|---|---|---|
| `solver.kind: cpu` | **EXECUTES** | -- |
| `solver.kind: gpu` | **CONDITIONAL** on a runtime probe (entry 8) | `inventoryEnginesAndKinds()`, both branches |
| `placement.explicit` | **EXECUTES** | every lane |
| `placement.query` | **EXECUTES** | `wb-discover`; W-entry retired at W3 |
| `placement.spawn` | **EXECUTES** | `wb-spawn`; W1 retired at W3 |
| `placement.auto` | **EXECUTES** | `wb-auto`; W2 retired at W3 |
| `placement.auto` nested / empty | **REFUSED** (`placement.auto_nested`, `placement.auto_empty`) | `pf_RefusalInventory_Workbench_Tests.cpp`; `EXPECTED.tsv` a03 |
| `runSpec.mode` `once`/`counted`/`continuous`/`interval` | **EXECUTES** | W3/W4/W5 all retired at W4 |
| `runSpec.mode` `cron` / `event_triggered` | **REFUSED** as `schema.enum` -- absent from the vocabulary, which is stronger than present-and-refused | `EXPECTED.tsv` a05 |
| `observability` differing from the defaults | **EXECUTES** | W6 retired at W4 |
| `solver.guarantee` | **EXECUTES** | E1 retired at E4, lanes `pfe-certify` and `pfe-fallback` |
| `solver.speculation` on a legal binding | **EXECUTES** | S1 retired at SF2, lane `pfe006-farm` |
| `certification.policy.mode` `terminal_only` / `sampled` | **EXECUTES** | S2/S3 retired at SF3, lanes `pfe006-debt`, `pfe006-sampled`, `pfe006-escalate` |
| `certification.riderTimeout.onExhaustion: fail_run` | **EXECUTES** | T1 retired at FR3a, three `pfe006-rider-*` lanes |
| `certification.riderTimeout.onExhaustion: degrade` | **REFUSED**, and NO PASS IS SCHEDULED | T2, `fr_campaign_schema.md` s2.3 |
| `solver.speculation` at a non-price-subproblem role, or on an engine without `lp` | **REFUSED** (`solver.speculation_role_incompatible`, `solver.speculation_lp_capability_required`) -- semantic, never retires | `pf_ProblemInput.cpp:2184, 2196` |
| `results.returnScopes` naming a non-master | **REFUSED** (`results.scope_not_master`) | `inventoryReturnScopeNonMaster()` -- entry 10 |
| `results.returnScopes` beyond `["overall"]` at RUNTIME | valid, but adds a runtime-compatibility note | `pf_ProblemInput_README.md`; `workbench_close.md` s6 row 15 |

### 3.5 The frontier stated in one paragraph

**A generator may target four shapes** -- flat price, nested price with a mid,
flat resource, and the mixed factory shape -- **two bindings, four roles with
a fixed engine table, four placement forms, four run modes, and every
speculation, certification and rider-timeout form except `degrade`.** It may
not target a resource boundary above anything, a resource boundary below
another resource boundary, a node that masters two paradigms downward, a
recourse that costs anything under a price parent, `lagrangian`,
`primal_subgradient`, `cron`, `event_triggered`, or `kind: gpu` on a machine
whose probe says no. AG3's corpus has to span the first list and refuse the
second, and today's corpus spans neither: the six adversarials are all
document-shape errors and none of the five goldens is more than two nodes.

---

## 4. The AG1 blast-radius map

READ-ONLY, established by `git grep` before any pin (FR case law 7-13). Every
caller list below is a whole grep output, and the commands that produced them
are named. Sections (a) through (d) REPORT; (e), (f) and (g) PROPOSE, and the
AG1 review pins.

### 4.1 (a) The staging chain, end to end

#### The producer: one DDS callback, no functions

**The single most important finding of this pass for AG1's scope.** The plan
brief speaks of "the OverallProblem listener's Zimpl preprocessing functions".
**There are none.** The whole of the staging logic is inline in one method:

```
pf_OpService_OverallProblem_Listener::on_data_available(DDS::DataReader_ptr reader)
    pf_OpService_OverallProblem_Listener.cpp:121-1052
```

932 lines, one function, containing the DDS drain loop, the republish-scope
parse, the graph reconstruction, the RMP hierarchy walk, the include stripper,
the constraint-region stripper, the stub construction, the per-service-id
narrowing, the module publication and the distribution record. There is no
seam, no helper and no unit under it. **AG1's extraction is therefore a
function-EXTRACTION from a DDS callback, not a move of existing units**, and
the R13 grant has to say so.

The values that method produces, in order:

| Value | Lines | What it is |
|---|---|---|
| `ovrSourceCode` | 476, 493-523, 657-659 | the master's source with every include line removed, then each child's template appended. **This is what the master compiles.** |
| `subprobIncludeFileNames` | 489, 499 | the include filenames, collected and never read again |
| `rmpToSub_SourceCode` | 524, 528-571 | `ovrSourceCode` at the moment the includes were gone, with every marker region also removed. **This is the stub.** |
| `prefacedSubprobSoureCode` | 663-664 | `rmpToSub_SourceCode + "\n" + child's own template`. **This is what a PRICE child compiles.** |
| `theAssocSubprobFiles` | 577, 599-620, 623 | one entry per child template plus one per data module attached to a child. **This is the master's data.** |
| `mid.subHalfSourceCode` | 324, 416, 974 | a mid's sub-half source, carried to the mid on `pf.mid.subprob_source` |
| the narrowed service-id collection | 845-868 | a `per_service_id` data module rewritten to hold one id |

#### The carriage

| Accessor | Defined | Read by | Written by |
|---|---|---|---|
| `getRmpSourceCode()` | `pf_Rmp_Module.cpp:211` | listener `:476`; `setupRmp` `:1978`, `:2055`; builder `:1461`, `:1468`; `pf_Submit_Flow.cpp:1582`; `pf_GraphMap.cpp:2721,2724` | the builder, at `pf_ProblemGraph_Builder.cpp:888` region |
| `getRmpSourceCodeFile()` | `pf_Rmp_Module.cpp:221` | `setupRmp` `:1970`; `pf_GraphMap.cpp:2669` | builder `:888` |
| `getAssociatedSubprobFiles()` | `pf_Rmp_Module.cpp:468` | `setupRmp` `:1985` (and one commented block, listener `:629`) | -- |
| `setAssociatedSubprobFiles()` | `pf_Rmp_Module.cpp:462` | -- | listener `:623`, INSIDE the per-child loop |
| `addAssociatedSubprobFile()` / `clearAssociatedSubprobFiles()` | `pf_Rmp_Module.cpp` | -- | `pf_RmpService_Rmp_Listener.cpp:159, 170` (the wire side) |
| `getSubprobSourceCode()` | `pf_Subprob_Module.cpp:136`, `pf_Rmp_Module.cpp:231` | listener `:416,601,658,664,817`; `setupSubprob` `:1398`, `:1478`; builder `:1465`, `:1507`; `pf_Submit_Flow.cpp:1583,1601`; `pf_GraphMap.cpp:2714,2717,2776,2779` | see next row |
| `setSubprobSourceCode()` | `pf_Subprob_Module.cpp:131`, `pf_Rmp_Module.cpp:226` | -- | builder `:932`, `:1507`; listener `:815`; `pf_SubprobService_Subprob_Listener.cpp:156`; `pf_GraphMap.cpp:609,643`; `App.cpp:462-464` |
| `getSubprobSourceCodeFile()` | `pf_Subprob_Module.cpp:146` | listener `:602`; `pf_GraphMap.cpp:2741` | builder `:935`; `pf_GraphMap.cpp:1449` |
| `addAssociatedSubprobService()` | `pf_Rmp_Module.cpp:359` | -- | listener `:725`; `pf_RmpService_Rmp_Listener.cpp:186` |
| `clearAssociatedSubprobServices()` | `pf_Rmp_Module.cpp:414` | -- | listener `:581` |
| `m_AssociatedSubprobsBlocks` | `pf_Rmp_Module.h:215` | `genBlockFile` `:403-411`; `pf_Rmp_Module.cpp:66,105,156` | **`pf_RmpService_Rmp_Listener.cpp:179, 192`** |
| `setServiceIdsModule()` / the ids-module flag | `pf_DataCollection_Module` | listener `:828-829` (`findData` by class) | builder `:980`, `:985` |

Grep commands and their line counts, so the table above can be re-derived:

```
git grep -n "getRmpSourceCode"            -- '*.cpp' '*.h'     19 lines
git grep -n "getRmpSourceCodeFile"        -- '*.cpp' '*.h'      6
git grep -n "getAssociatedSubprobFiles"   -- '*.cpp' '*.h'      4
git grep -n "setAssociatedSubprobFiles"   -- '*.cpp' '*.h'      3
git grep -n "addAssociatedSubprobFile"    -- '*.cpp' '*.h'      3
git grep -n "clearAssociatedSubprobFiles" -- '*.cpp' '*.h'      3
git grep -n "getSubprobSourceCode"        -- '*.cpp' '*.h'     27
git grep -n "getSubprobSourceCodeFile"    -- '*.cpp' '*.h'      4
git grep -n "setSubprobSourceCode"        -- '*.cpp' '*.h'     24
git grep -n "addAssociatedSubprobService" -- '*.cpp' '*.h'      7
git grep -n "clearAssociatedSubprobServices" -- '*.cpp' '*.h'   5
git grep -n "m_AssociatedSubprobsBlocks"  -- '*.cpp' '*.h'     20
git grep -n "genBlockFile"                -- '*.cpp' '*.h'     18
git grep -n "setupRmp"                    -- '*.cpp' '*.h'     25
git grep -n "setupSubprob"                -- '*.cpp' '*.h'     14
git grep -n "setupResourceSubproblem"     -- '*.cpp' '*.h'      6
git grep -n "stubSourceOf"                -- '*.cpp' '*.h'      2
git grep -n "declaredVariableNames"       -- '*.cpp' '*.h'      4
git grep -n "setServiceIdsModule"         -- '*.cpp' '*.h'     13
```

#### The consumers, and their callers -- ONE EACH

Every one of the four consumer functions has EXACTLY ONE live caller. This is
the single best fact about AG1's blast radius.

| Consumer | Declared | Defined | **Live callers** |
|---|---|---|---|
| `pf_RmpService_Solver_Manager::setupRmp` | `pf_RmpService_Solver_Manager.h:404` | `.cpp:1860` | **1** -- `.cpp:2399`, `const bool setupSucceeded = setupRmp(m_ModuleInFlight_ptr);` |
| `pf_RmpService_Solver_Manager::genBlockFile` | `.h:184` | `.cpp:185` | **1** -- `.cpp:2206`, `if (!genBlockFile())`. (`App.cpp:93` is inside a `/* */` block and is not code.) |
| `pf_SubprobService_Solver_Manager::setupSubprob` | `pf_SubprobService_Solver_Manager.h:348` | `.cpp:1294` | **1** -- `.cpp:1890` |
| `pf_SubprobService_Solver_Manager::setupResourceSubproblem` | `.h:539` | `.cpp:3255` | **1** -- `.cpp:1576`, from inside `setupSubprob` |

The request each builds:

| Field | RMP (`setupRmp`, lines 1972-2011) | Subproblem (`setupSubprob`, lines 1388-1435) |
|---|---|---|
| `entryFileName` | `getRmpSourceCodeFile()` | `"<serviceId>.zpl"` |
| `sourceFiles` | one: the entry, bytes = `getRmpSourceCode()` **unchanged** | one: the entry, bytes = `getSubprobSourceCode()` **plus a trailing `"\n"`** |
| `dataFiles` | every `getAssociatedSubprobFiles()` entry, added last-wins | every `m_DataCollections` entry, added last-wins |
| `conNameFormat` | `Full` | `Default` |
| `generateTbl` | `true` | `true` |
| `storageMode` | `MemoryOnly` | `MemoryOnly` |
| `context` | moduleId, serviceId | moduleId, serviceId |

and the three buffers `genBlockFile()` then reads, set at
`pf_RmpService_Solver_Manager.cpp:2094-2109`:

```
m_TblContents    = *zimplResult.artifact(Tbl)
m_MpsContents    = *zimplResult.artifact(Mps)
m_SubIdsContents = the request's own dataFiles entry named "subprobs.data"
                   (m_SubIdsPresent false if there is none)
```

`m_RedCostX_idx` is `genBlockFile()`'s second output, built in the same pass
(`.cpp:437-683`) and handed to `m_PfDecompApp_ptr->setTblIdx()` at `:2306` and
`:6572`.

#### The materialization seam

`pf_ZimplSeam::MaterializeDir`, `pf_ZimplSeam.h:138`. Root is
`PF_ZIMPL_MATERIALIZE_DIR` or the account's own `/dev/shm/pf_zimpl-<uid>/run`, then
`<serviceId>/p<pid>/m<moduleId>-c<seq>` at mode 0700.

* **RMP writes TWO files**: `Pf.mps` at `setupRmp` `:2149` and `Pf.block` at
  `genBlockFile` `:758`. DIP opens both by path against `MILP:DataDir`.
* **Subproblem writes ONE**: `<serviceId>.mps` at `:1547`, because
  `OsiSymSolverInterface::parseCommandLine()` takes `-F <path>` and nothing
  else.
* **The `.tbl` never reaches a filesystem on either side.**
* **Removal is by enumerated unlink**, `pf_ZimplSeam.cpp:471-495`, of exactly
  what `write()` produced, then `rmdir` twice. It fires (a) on the next
  `open()` for the same module, (b) on the owning manager's destruction, and
  (c) at normal process exit through a single static registry
  (`pf_ZimplSeam.cpp:162-200`).

### 4.2 (b) The DIP-entanglement line through `genBlockFile()`

The question AG1 turns on is which of `genBlockFile()`'s 586 lines
(`pf_RmpService_Solver_Manager.cpp:185-770`) can be compiled without DIP or
DDS. The answer is **all of them**, and the entanglement is entirely in the
enclosing class.

| Part | Types it touches | DIP? | DDS? |
|---|---|---|---|
| the `.tbl` constraint pass (`:289-434`) | `std::string`, `std::istringstream`, `std::stringstream`, `unordered_map`, `unordered_multimap`, `vector`, and the file-local `BlkAndFn` | no | no |
| the `m_RedCostX_idx` pass (`:436-683`) | the same, plus `pfDecomp_ns::IdxAndFn` | **no** -- `pf_Globals.h:281-285` defines it as `{ int idx; std::string fn; }` and `pf_Globals.h` includes only `<vector>`, `<unordered_map>`, `<string>` | no |
| the `.block` emission (`:688-769`) | `std::ostringstream`, then `pf_ZimplSeam::MaterializeDir::write` | no | no |
| the error reporting throughout | `PF_RETURN_ERROR_*` from `pf_Error.h`, which includes only standard headers | no | no |
| **the INPUTS** | `m_TblContents`, `m_SubIdsContents`, `m_MpsContents` (all `std::string`), and `m_RmpToSolve_ptr->m_AssociatedSubprobsBlocks`, an `unordered_map<unsigned long long,int>` on a DDS-published module class | no | **only here** |
| **the OUTPUTS** | `m_fn_2_col`, `m_abbr_2_fn`, `m_UnblockedVarFullNames`, `m_RedCostX_idx`, and the written `Pf.block` | no | no |

**The line is therefore: `genBlockFile()`'s BODY is pure; its access to
`m_AssociatedSubprobsBlocks` through a `pf_Rmp_Module*` is the only DIP/DDS
contact, and it is a plain map that can be passed by value.** DIP appears
nowhere in the function. What is DIP-entangled is
`pf_RmpService_Solver_Manager.h`, which includes `<coin/AlpsDecompModel.h>`,
`<coin/DecompApp.h>` and eight more, plus the OpenDDS headers -- so the
function cannot be compiled where it stands, and that is a HEADER problem
rather than a logic problem.

**Second finding: the block numbers are not computed by `genBlockFile()`.**
They are assigned in the wire listener, by arrival order:

```
pf_RmpService_Rmp_Listener.cpp:179   rmpToSolve_ptr->m_AssociatedSubprobsBlocks.clear();
pf_RmpService_Rmp_Listener.cpp:181   assocSubprobBlock.second = 0;
pf_RmpService_Rmp_Listener.cpp:191   assocSubprobBlock.first = rmpMessage.assocSubprob_seq[i].assocSubprobServiceId;
pf_RmpService_Rmp_Listener.cpp:192   rmpToSolve_ptr->m_AssociatedSubprobsBlocks.insert(assocSubprobBlock);
pf_RmpService_Rmp_Listener.cpp:193   assocSubprobBlock.second++; // Increment the generated block number
```

and the sequence's order is the order the OverallProblem listener called
`addAssociatedSubprobService()` in (`:725`), which is graph-walk order. A
checker that wants byte-equal `.block` output must reproduce that order, and
that means the checker must run the SAME hierarchy walk, not merely the same
block generator.

**Third finding: `stubSourceOf()` is already a second implementation, and it
already disagrees.** `pf_ProblemGraph_Builder.cpp:97-132` re-states the
listener's include and marker stripping, and its own comment says so: *"This
is a re-statement of that generator's convention rather than a second Zimpl
parser."* It is DDS-free, it is inside `pf_App`, and it has two live callers
(`:1461`). On an unmatched `#@begin_constraints` the listener aborts the whole
distribution (`:554`) while `stubSourceOf` silently `break`s (`:120`); on a
final line with no trailing newline the listener computes an erase length from
`ovrSourceCode.back()`, a CHARACTER used as a number (`:508` and `:548`), while
`stubSourceOf` erases to end correctly (`:108`, `:124`). Two implementations,
three behaviors. **This is the strongest single argument for A3's
one-implementation rule and it is the first thing AG1's extraction fixes.**
(The `back()` arithmetic is a latent defect, not an observed failure: the
character's code is almost always smaller than the file offset, so the
subtraction wraps and the erase clamps to the end, which is the intended
result by accident. Recorded, not repaired -- R11.)

### 4.3 (c) The `--dry-run` seam and how `spec validate` reaches it

The chain, in full:

```
pf_Cli.cpp:1118-1140     subcommand "validate" -> verb "spec.validate",
                         args {file, sourceRoot} or {ref}
        |
        v  JSON Lines over AF_UNIX
pf_Conductor_ControlApi.cpp:340    "spec.validate" in the verb table
        |
        v
pf_Conductor.cpp:1531    pf_Conductor::verbSpecValidate(args)
pf_Conductor.cpp:1609-1614    runChild(m_Options.applicationBinary,
                                {"--problem", documentPath,
                                 "--source-root", sourceRoot, "--dry-run"},
                                m_Options.applicationDirectory, logPath, 120)
        |
        v  a real process
pf_Submit_Flow.cpp:1264-1274   selectsGeneralizedPath() -- "--dry-run" selects it
pf_Submit_Flow.cpp:139         parseArgs: else if (a == "--dry-run") args.dryRun = true;
pf_Submit_Flow.cpp:2796-2819   1. submitFile -> codec + semantic validation
pf_Submit_Flow.cpp:2825-2832   2. translatePlacements
pf_Submit_Flow.cpp:2838        3. if (args.dryRun) {
pf_Submit_Flow.cpp:2842-2884        print the registry statements, mint placeholders
pf_Submit_Flow.cpp:2886-2902        build the graph projection
pf_Submit_Flow.cpp:2904-2912        print compatibleWithCurrentRuntime, the notes,
                                    the overallProblemId and the serialized graph
pf_Submit_Flow.cpp:2914-2920        refuse if incompatible, else return exit_Ok
```

**Where a `--deep` stage slots: between `pf_Submit_Flow.cpp:2902` and `:2904`
-- after the graph projection has succeeded and its warnings are printed,
before the compatibility verdict is printed and the dry-run returns.** The
reason is exactly the reason the projection is where it is: the projection is
what resolves models onto role modules, fills `getRmpSourceCode()` and
`getSubprobSourceCode()`, attaches the data modules, and assigns module ids.
Everything a staging reviewer needs exists at `:2903` and at no earlier point.

Three mechanical facts a `--deep` flag has to respect:

1. `selectsGeneralizedPath()` (`:1264-1274`) must learn the flag, or
   `pf_App --deep` without `--problem` falls into the hardcoded demo at
   `App.cpp:97`.
2. `parseArgs` (`:139`) must learn it, or it lands in the "unknown argument"
   path and `args.ok` goes false.
3. `pf_Conductor::verbSpecValidate` builds its argv as a literal brace-init
   list at `:1611` with no pass-through of any kind, so surfacing
   `pf spec validate --deep` means adding the flag to that list conditionally,
   the CLI's arg map, and the conductor's `readString`/`readBool` of it.
   **Flag OFF must be today's bytes** (plan decision A2), and the cheapest way
   to prove that is that the argv literal is unchanged when the flag is absent.

**Cost note for the review:** `pf_App` does NOT link `pf_zimpl_compiler` today.
`CMakeLists.txt:370` links `pf_problem_input` and nothing else; only
`pf_RmpService` and `pf_SubService` link the compiler
(`CMakeLists.txt:1178-1182`). A `--deep` that actually compiles is a new link
edge on `pf_App`, and `CMakeLists.txt:1222-1230` makes a configure without the
compiler FATAL for exactly the reason it would become fatal for `pf_App` too.

### 4.4 (d) The parity mechanism

#### What survives, measured from the code

| Artifact | Materialized? | Survives teardown? |
|---|---|---|
| RMP `Pf.mps` | yes, `setupRmp:2149` | **no** -- enumerated unlink at the next `open()`, at manager destruction, and at process exit (`pf_ZimplSeam.cpp:471-495`, registry at `:162-200`) |
| RMP `Pf.block` | yes, `genBlockFile:758` | no, same |
| RMP `Pf.tbl` | **never written** | n/a -- buffer only |
| subproblem `<id>.mps` | yes, `setupSubprob:1547` | no, same |
| subproblem `<id>.tbl` | **never written** | n/a |
| the STAGED SOURCES (`.zpl`, `.data`) | **never written by the seam** | the files are VIRTUAL; `pf_ZimplCompileRequest` carries them as bytes |

**The CLI backend does not change this at the manager level.** `PF_ZIMPL_BACKEND=cli`
selects a `popen`-a-child reference backend inside `pf_ZimplCompiler`
(`pf_zimpl_seam.md` s4); the manager still asks for `MemoryOnly` and still
materializes exactly the same two-or-one files. What the CLI backend does need
is a staging directory of its own, which `pf_ZimplCompiler` creates and owns --
the bridge command is
`"cd '<staging>' && zimpl <entry> -t mps [-n cf] > <out> 2> <err>"`
(`pf_zimpl_seam.md` s5) -- and which is not the manager's `MaterializeDir`.

**So a live run leaves nothing behind to compare against.** Any parity oracle
has to be captured deliberately.

#### The tooling that already exists

| Piece | What it is |
|---|---|
| `tests/fixtures/zimpl_parity/` | three cases, each `<case>/case.env` + `<case>/inputs/` + `<case>/golden/`, with a `MANIFEST.sha256` over every file. `rmp_pf002` (entry `Pf.zpl`, args `-t mps -n cf`, goldens `Pf.mps` `Pf.tbl` exit 0), `sub_pf002` (entry `10058.zpl`, `-t mps`, goldens `10058.mps` `10058.tbl` exit 0), `err_syntax` (stderr, exit 1, no output file) |
| `pf_zimpl/pf_ZimplParityTool.cpp` | a CLI over `pf_zimpl_compiler`: reads a case directory, accepts `--backend {cli,inprocess}`, `-t mps`, `-n {cf,cn}`, `-D name=value`, and writes the artifacts where the harness expects them. Built under `PF_BUILD_UNIT_TESTS OR PF_BUILD_TEST_TOOLS` (`CMakeLists.txt:1188-1192`) |
| `tests/tools/zimpl_parity.sh` | the harness: runs a backend over every case and diffs against the goldens; `--determinism` adds a repeat run; with no `--backend` it runs the vendor CLI against its own goldens, which is what catches a silent vendor upgrade |
| `pf_ZimplCompiler_Tests`, `pf_ZimplRegistry_Tests` | both compiled with `PF_ZIMPL_FIXTURE_DIR` pointing at the same fixture directory (`CMakeLists.txt:1200`, `:1214`) |

The fixture's own provenance rule is the model AG1 should copy: *"Do not edit a
golden. Re-run the pf002 lane, copy the RMP and subproblem working-directory
inputs, regenerate with the CLI, confirm the result matches the live run's own
files, and rewrite `MANIFEST.sha256`. A golden that changes is a finding to
explain, not a file to update."*

#### RECOMMENDED parity mechanism for AG1 (PROPOSED)

**A staging-parity case directory built exactly like `zimpl_parity`, one level
up.** Where `zimpl_parity` freezes the COMPILE (inputs -> artifacts), the new
fixture freezes the STAGING (a validated document -> the per-unit compile
inputs). Concretely:

```
tests/fixtures/staging_parity/<case>/case.env      document, sourceRoot, unit list
tests/fixtures/staging_parity/<case>/golden/<unit>/<file>    the staged bytes
tests/fixtures/staging_parity/MANIFEST.sha256
```

with `<unit>` one per compile the runtime performs (for pf003m: the root, the
mid, the leaf and the two cells -- five). The golden for each unit is the exact
`pf_ZimplCompileRequest` content: the entry file's bytes, every data file's
bytes, `conNameFormat`, and the entry name.

**How the goldens are captured.** Not by hand and not from the checker: by
adding a debug-only dump behind an environment variable at the two seam sites
that already have the request in hand
(`pf_RmpService_Solver_Manager.cpp:2013` and
`pf_SubprobService_Solver_Manager.cpp:1437`, immediately before
`pf_ZimplSeam::compile`), running the lane once, and freezing what comes out.
That makes the ORACLE the runtime's own bytes rather than a second reading of
the same rules, which is the whole point.

**How parity is asserted.** A new ctest target runs the extracted staging unit
over each case's document and compares its output to the golden tree byte for
byte. `pf_App --dry-run --deep` then uses the same unit by LINKING it, so the
matrix is what proves the CLI path and the checker path agree, and the parity
target is what proves the checker and the RUNTIME agree.

**Cost, honestly.** One new fixture tree (five staged units for pf003m, three
for pf004b, five for pf005x -- roughly 30 small files); one new ctest target;
one environment-gated dump at two seam sites, which IS a source edit inside
the delimited seam regions and needs its own grant; and one new link edge on
`pf_App`. The alternative -- deriving the goldens from the conventions memo --
costs nothing and proves nothing, because it would compare the checker against
the document that describes the checker.

**One risk, named.** Capturing goldens from a live lane means the goldens carry
resolved SERVICE IDS (`1048`, `10058`, ...), which come from the registry.
`pf_App --dry-run` mints PLACEHOLDER ids for query and auto placements
(`pf_Submit_Flow.cpp:2872-2884`) and honors explicit ones for real, so a
staging-parity case must use EXPLICIT placement throughout or the two sides
cannot agree. Every fixture in s2.1 and s2.2 except `wb002` already does.

### 4.5 (e) THE PROPOSED EXTRACTION BOUNDARY

PROPOSED. The AG1 review pins it; nothing below is a decision.

#### The destination units (provisional names)

| Unit | Contents | Depends on |
|---|---|---|
| `pf_ZimplStaging.h/.cpp` | the text rules: `stripIncludes()` (returning both the stripped source and the filenames), `stripConstraintRegions()`, `stubSourceOf()` as a composition of the two, `prefaceChild()`. One implementation of what the listener does inline at `:493-523` and `:528-571` and `:663-664`, and of what `pf_ProblemGraph_Builder.cpp:97-132` does again | `<string>`, `<vector>`, `pf_Error.h` |
| `pf_BlockPlan.h/.cpp` | the name-to-block rules: the `.tbl` scan, the `rmp` prefix test, the substring id match, the `.block` emission, and the `m_RedCostX_idx` construction. The whole of `genBlockFile()`'s body, taking `(tbl, subIds, mps, blocksByServiceId)` and returning `(blockFileText, redCostIndex, fnToCol, abbrToFn, unblockedNames)` | `<string>`, `<sstream>`, `<map>`, `pf_Globals.h`, `pf_Error.h` |
| `pf_StagingPlan.h/.cpp` | the hierarchy walk and the per-unit assembly: given a built `pf_ProblemGraph`, produce the ordered list of compile units with their entry names, source bytes, data bytes and `conNameFormat`. This is the part that reproduces the block-number ORDER, and it is what the parity fixture compares | the two above, `pf_Graph`, the module classes |

#### What moves and what is wrapped

| Source | Action | Why |
|---|---|---|
| `pf_OpService_OverallProblem_Listener.cpp:488-523` (include strip) | **MOVED** into `pf_ZimplStaging` | it is pure text; nothing else in the callback depends on how it works |
| `...:526-571` (constraint-region strip) | **MOVED** | same |
| `...:661-664` (the preface) | **MOVED** | two lines, but they are the definition of what a price child compiles |
| `...:573-623` (assoc-subprob-file assembly) | **WRAPPED** -- the loop stays, the per-child body calls the unit | it walks the graph and allocates modules; moving it would move DDS-adjacent ownership |
| `...:826-869` (per-service-id narrowing) | **MOVED** (the narrowing rule) / **WRAPPED** (the module allocation) | the substring rule of Z16 is worth having in one place; the `new pf_DataCollection_Module` is not |
| `...:314-455` (the RMP hierarchy walk) | **WRAPPED** into `pf_StagingPlan` | it reads only module attributes and graph edges, both DDS-free, but it allocates and it is where block ORDER is decided |
| `pf_ProblemGraph_Builder.cpp:97-132` `stubSourceOf` | **DELETED**, replaced by the call | this is the duplicate A3 forbids |
| `pf_ProblemGraph_Builder.cpp:142-182` `declaredVariableNames` | **MOVED** into `pf_ZimplStaging` | the reviewer needs it and so does the builder |
| `pf_RmpService_Solver_Manager.cpp:185-770` `genBlockFile` | **MOVED** into `pf_BlockPlan`; the member becomes a thin adapter that passes the three buffers and the block map in and copies the five outputs back | it is pure, and it is the half of the reviewer with the most rules in it |
| `pf_RmpService_Rmp_Listener.cpp:175-198` (block numbering) | **NOT MOVED**; the ORDER it produces is documented and reproduced by `pf_StagingPlan` | it reads an IDL sequence; it cannot leave |

#### THE FILE LIST an AG1 R13 grant would need

| File | Action | Why |
|---|---|---|
| `pf_ZimplStaging.h` / `pf_ZimplStaging.cpp` | **NEW** | the text rules, DDS-free, one implementation |
| `pf_BlockPlan.h` / `pf_BlockPlan.cpp` | **NEW** | the name-to-block rules, DDS-free |
| `pf_StagingPlan.h` / `pf_StagingPlan.cpp` | **NEW** | the hierarchy walk and per-unit assembly, DDS-free |
| `pf_OpService_OverallProblem_Listener.cpp` | **MODIFY** | the producer; four regions replaced by calls. **BYTE-SAFE EDITING REQUIRED** -- `file(1)` reports it `C source, ISO-8859 text` and its copyright line carries a `0xA9` at offset 0x42 |
| `pf_RmpService_Solver_Manager.cpp` | **MODIFY** | `genBlockFile` becomes an adapter; `setupRmp` unchanged except that the request assembly may call the new unit. **BYTE-SAFE EDITING REQUIRED** -- `file(1)` reports it `C source, ISO-8859 text` |
| `pf_RmpService_Solver_Manager.h` | **MODIFY** | `genBlockFile`'s declaration; possibly the five member types |
| `pf_SubprobService_Solver_Manager.cpp` | **MODIFY** *(only if the child-side request assembly is unified)* | the trailing-newline asymmetry of Z51 lives here and must survive |
| `pf_ProblemGraph_Builder.cpp` | **MODIFY** | delete `stubSourceOf` and `declaredVariableNames`, call the unit |
| `pf_Submit_Flow.cpp` | **MODIFY** | the `--deep` flag in `parseArgs` and `selectsGeneralizedPath`, and the stage between `:2902` and `:2904` |
| `pf_Submit_Flow.h` | **MODIFY** | the usage block at `:21` documents the flags |
| `pf_Cli.cpp` | **MODIFY** *(AG2, if `pf spec validate --deep` is surfaced)* | the arg and the usage line at `:118` |
| `pf_Conductor.cpp` | **MODIFY** *(AG2, same)* | the argv literal at `:1611` |
| `CMakeLists.txt` | **MODIFY** | three new sources on `pf_App`, `pf_OvrService`, `pf_RmpService`, `pf_SubService` and the unit-test targets; a new test target. **Added with `target_sources()` rather than by editing existing source lists**, per this branch's standing CMake rule (`CMakeLists.txt:1018-1021` is the precedent) |
| `tests/unit/pf_ZimplStaging_Tests.cpp` | **NEW** | the text rules, including the three behaviors s4.2 found disagreeing |
| `tests/unit/pf_BlockPlan_Tests.cpp` | **NEW** | the name-to-block rules against the committed `M_rmp.tbl`/`M_rmp.block` pair, which is a ready-made oracle |
| `tests/fixtures/staging_parity/**` | **NEW** | s4.4's case tree |
| `tests/tools/staging_parity.sh` | **NEW** | the harness, modeled on `zimpl_parity.sh` |
| `docs/design/*` | **NEW** | AG1's own memo |

**Not on the list, and deliberately:** `pf_problem_input.schema.json` (frozen,
A13), `pf_ProblemInput.cpp` (AG1 adds no document-level rule; AG2 does),
`pf_Rmp_Module.*` / `pf_Subprob_Module.*` (no accessor changes), `pf_Graph.*`,
`pf_GraphMap.*`, any fixture model, any assert script, `promptpack/`, and the
CSV.

### 4.6 (f) The proposed reviewer code family and pointer discipline

PROPOSED under plan decision A4; AG1/AG2 pin the spellings.

**Family.** The existing model-text codes are all `zimpl.*`
(`zimpl.marker_first_line`, `zimpl.marker_line`, `zimpl.marker_nested`,
`zimpl.marker_order`, `zimpl.marker_pairing`) and the existing model-object
codes are `model.*` (`model.empty`, `model.nul_byte`). The reviewer's rules are
about model TEXT and about the relationship between a model and the topology
around it, so:

| Family | For | Examples from the conventions memo |
|---|---|---|
| `zimpl.*` | a rule about ONE model's text | `zimpl.include_first_line`, `zimpl.include_line`, `zimpl.constraint_region_scope`, `zimpl.row_spans_two_children`, `zimpl.objective_leaks_sibling_columns`, `zimpl.unguarded_per_child_row` |
| `zimpl.*` (still) | a rule about a model against its DOCUMENT context | `zimpl.include_unresolved`, `zimpl.data_unreachable`, `zimpl.mid_missing_inner_subprob_ids` |
| `coupling.*` | a rule about a declaration rather than a model | `coupling.symbol_unserializable` |

**Do not open a `deep.*` or `review.*` family.** A code names the RULE that
refused, not the stage that noticed. `zimpl.marker_first_line` fires today from
the codec and would fire tomorrow from the reviewer for the same reason, and a
caller repairing a document should not have to know which one found it. The
repair protocol groups by family, and a second family for the same subject
would split it.

**Pointer discipline.** Every reviewer refusal carries a JSON Pointer through
`pf_ProblemInput_Report`, and the pointer names the smallest node in the
DOCUMENT that a repair would edit:

| Rule about | Pointer |
|---|---|
| a model's own text | `/resources/models/<name>/source` |
| a model's relationship to a node's binding | `/topology/nodes/<node>/services/<role>/modelRef` |
| a missing data reference | `/topology/nodes/<node>/services/<role>/dataRefs` |
| a coupling symbol | `/topology/boundaries/<id>/coupling/declarations/<n>/<field>` |

A reviewer refusal must NOT point at a compiled artifact, a service id or a
line number, because none of those is editable. Where the rule is about a line,
the line number belongs in the MESSAGE, exactly as
`zimpl.marker_line` already does it ("Line 12 contains ...").

### 4.7 (g) The `DecompAuto` disambiguation

Two symbols shared a name until FR1. Confirmed by grep at `40b0822`:

**The MEMBER is gone.** `git grep -n "DecompAuto" -- pf_DecompApp.h pf_DecompApp.cpp`
returns exactly one line, and it is a COMMENT referring to the free function:

```
pf_DecompApp.h:262:	* Terminal solve outcome captured inside DecompAuto(), where the
```

There is no declaration and no definition. `git grep -n "m_Algo_ptr" -- '*.cpp'
'*.h'` returns **nothing** (exit 1), which is the corroborating fact: it was
`pf_DecompApp::DecompAuto`'s only assigner. `fr_campaign_schema.md` s1.1 records
the deletion at FR1.

**The FREE FUNCTION is live and is a different symbol.**

```
pf_RmpService_Solver_Manager.cpp:1166:void DecompAuto(DecompApp* milp_ptr,
                                                     UtilParameters& utilParam,
                                                     UtilTimer& timer,
                                                     DecompMainParam& decompMainParam,
                                                     int* priceCallsTotal_ptr = NULL)
```

with two call sites, `:1705` (the array form) and `:1715`. It is the function
that builds and runs the `AlpsDecompModel`, reads DIP's cumulative price-call
counter out before freeing the algorithm, and is named in
`speculative_farming.md` s and in `DESIGN_STATE_MACHINE.md` row 10. **AG1 must
not confuse the two**: a grant naming "DecompAuto" without qualifying it names
a live function in a file AG1 does modify.

---

## 5. The gap list

What the reviewer must add, ordered by value. Each row is tied to an UNCHECKED
row of [`zimpl_authoring_conventions.md`](zimpl_authoring_conventions.md).

| # | Gap | Rule(s) | Why it ranks here | Detectable from |
|---|---|---|---|---|
| **1** | **A row spanning two children.** Nothing checks that an `rmp_*` row is the only kind that may relate a master variable to a child variable, or that a `sub*` row names one child | **Z29** | It is SILENT and it produces a WRONG ANSWER rather than a failure. `mid_node_runtime.md` s4b.1 measured it: the row is assigned to whichever id the substring scan reaches first. Every other gap on this list produces a visible failure | the staged sources plus the document's placement map -- no compile needed for the common case, a compile for the general one |
| **2** | **A leaked objective column.** Nothing checks that a compile unit is closed over its own columns | **Z30** | Also silent and also wrong-answer: the parent maps replies by full name, so a sibling's column folds into the wrong block's proposal. `pf003m` converged to 6.0 against an oracle of 5.0 before it was fixed | the COMPILED `.tbl` per unit, against the document's parent/child map. This is why the reviewer must compile |
| **3** | **The constraint-region scope.** Nothing checks that what is inside the markers is coupling and what is outside is shared | **Z13** | It is the most consequential convention in the tree and is enforced only by consequence -- a compile failure at a child, or worse, a child silently constrained by a master's row | the staged sources; a heuristic (does an outside-the-markers row mention a master-only symbol?) plus the compile for certainty |
| **4** | **An unguarded per-child row.** Nothing checks the `with card(...) > 0` guard | **Z31** | Produces `*** Error 106` from Zimpl inside a live RMP service. Visible, but the author sees a Zimpl error rather than a PlasticFog rule, and the cause (Z17: a master gets the document-wide id list) is three files away | the compile, which is exactly what the reviewer does |
| **5** | **A mid without its own `subprobs.data`.** | **Z34** | Fails Z23 at the mid's setup with "The RMP does not contain a block assignment", which names neither the file nor the fix | the DOCUMENT alone: a mid whose `dataRefs` reach no `all_nodes` resource whose bare name is `subprobs.data` |
| **6** | **A master whose data files are unreachable.** Nothing checks that every file a master model `read`s is declared on one of its children | **Z18** | Fails at the master's compile with a Zimpl file-not-found. The rule is genuinely surprising -- the master's own `dataRefs` are empty in every fixture | the DOCUMENT plus a `read "<file>"` scan of the model text |
| **7** | **The include rules.** First-line includes, unquoted includes, and includes that name no child template | **Z10, Z11, Z12** | Each is a compile failure, but at a confusing place: the include was stripped at the master and survives in every child | the staged sources plus the document's model map |
| **8** | **An unserializable coupling symbol.** | **Z39** | Destroys the distribution mid-module with `The state is st_MOD_SUB, but firstToken = y2`, which names nothing useful. A one-line check on three characters | the DOCUMENT alone |
| **9** | **An epigraph-only resource boundary.** Satisfies the schema's `minItems: 1` and fails at the child with "no coupling variables" | **Z35 vs Z41** | Cheap, and it is a schema-shaped rule the schema cannot express | the DOCUMENT alone |
| **10** | **`highs` at a `resourceSubproblem`.** The document-level integer-recourse proxy lists `cbc`, `symphony` and `dip` and omits `highs`, which is equally mip-capable | **Z43** | NOT a defect: `pfe004h` runs highs there deliberately, and Z44 (the compiled-model check) is what holds. But a reviewer that compiles can enforce Z44 at review time, which is where an author wants it | the compiled model |

**Rows 1 through 4 are what make the reviewer worth building.** They are the
four failures that a lane catches only by giving the wrong number, and rows 1
and 2 are the two that a lane may not catch at all.

**Rows 5 through 10 are cheap.** Five, six, eight and nine are decidable from
the DOCUMENT and could in principle land at AG2 as codec rules rather than
reviewer rules. Naming them here rather than deciding is deliberate: the split
between "the codec refuses it" and "the reviewer reports it" is AG1's design
question, and plan decision A2 already says flag-off must be today's bytes,
which argues for the reviewer.

---

## 6. Follow-ups for the KB

Which Rf_KB pages this survey supersedes or corrects, by name. The action in
every row is MARK SUPERSEDED AND POINT, never delete: the pages are the record
of what the system was.

| KB material | Status | Point it at |
|---|---|---|
| **The prompt-stack pages** (host A `.ini` problem paths, the raw-SQL registry, generated C++, "you must not ask follow-up questions") | **SUPERSEDED**, and already recorded as such by [`workbench_close.md`](workbench_close.md) s5.1, which gives the four-row replacement mapping | `docs/design/prompt_pack.md`, and s1.6 above for the clarification policy's eleven categories |
| **Any page describing Zimpl authoring for PlasticFog** | **SUPERSEDED by this pass**, because until now no page in this tree stated the conventions at all and any KB statement of them was necessarily uncited | [`zimpl_authoring_conventions.md`](zimpl_authoring_conventions.md) |
| **The `ApplicationSpec` YAML IR** | **NOT superseded** -- `pf_ProblemInput_README.md` "Purpose" is explicit that it "remains an upstream application-generation IR". It is upstream of the document, not a competitor to it | `pf_ProblemInput_README.md`, and A10's naming rule: "problem definition" is the artifact, "schema" is `pf_problem_input.schema.json` |
| **The NSS binary catalog** | **INCOMPLETE**, as [`workbench_close.md`](workbench_close.md) s5.2 already records: `pf` and `pf_Conductor` are missing. AG0 adds no binary and so adds nothing to that list | `workbench_close.md` s5.2 |
| **Any page claiming the tree has no authoring surface** | **CORRECTED** by s1.7 | s1.1's front/middle/back table |

---

## 7. What this survey does not claim

* **No lane was run.** AG0 is a docs-only pass under case law 14: the build and
  the full ctest were run, the lane matrix was not, and no `pf` verb was
  invoked. Every objective in s2 is quoted from the assert script or the memo
  that recorded it, never re-measured here.
* **The extraction boundary is a proposal.** s4.5's file list is derived from
  the greps in s4.1 and s4.2, which are reproduced above so the derivation can
  be checked. AG1's review pins it, and is free to find the boundary elsewhere.
* **The conventions memo is not complete.** It is complete with respect to the
  files this pass read, which are named in each row. A rule enforced somewhere
  this pass did not look is missing rather than absent.
* **Nothing here is adopted into any ratchet.**
  [`ag_campaign_schema.md`](ag_campaign_schema.md) s3 lists the proposed codes
  as PROPOSED and carries no retired row and no withheld row.

---

## Addendum (AG1b): corrections

**Additive. Nothing above this line changed.** One row of s4.1's carriage table
is wrong, it was found by AG1b while extracting the walk out of the callback
that table describes, and the correction carries its evidence.

### F9 -- `ovrSourceCode` is DEAD, and the master compiles its source UNSTRIPPED

s4.1's table of the values `on_data_available()` produces reads, for its first
row:

> | `ovrSourceCode` | 476, 493-523, 657-659 | the master's source with every
> include line removed, then each child's template appended. **This is what the
> master compiles.** |

**It is not what the master compiles.** `ovrSourceCode` is initialized from
`getRmpSourceCode()`, replaced with the include-stripped source, and grown by
one `+= "\n" + child template + "\n"` per child -- and then **never read
again**. The listener never called `setRmpSourceCode()`, so nothing that value
accumulated ever reached a module, a wire field or a compile request. Its only
surviving purpose was the single copy into `rmpToSub_SourceCode`, which is the
stub a price child is prefaced with, and that copy is taken BEFORE the child
templates are appended.

What reaches `pf_RmpService_Solver_Manager::setupRmp` is `getRmpSourceCode()`
unchanged.

**The evidence is a golden, not a reading.**
`tests/fixtures/staging_parity/nested_pf003m/golden/1038_rmp/sources/Pf.zpl` --
which is the runtime's own request bytes, dumped at the seam by AG1a before any
of this was extracted -- still contains

```
include "Sub_01.zpl";
```

and still contains both `#@begin_constraints` / `#@end_constraints` markers.
Zimpl resolves that include out of `data/Sub_01.zpl`, which the SAME request
carries. The include is not stripped because it does not need to be: the file
it names is present.

**Corrected row:**

| Value | What it is |
|---|---|
| `ovrSourceCode` | the master's source with every include line removed, then each child's template appended. **DEAD. Nothing reads it.** What the master compiles is `getRmpSourceCode()`, unchanged |
| `rmpToSub_SourceCode` | unchanged from s4.1: `ovrSourceCode` at the moment the includes were gone, with every marker region also removed. **This is the stub**, and it is the one thing the strip is still for |

**Severity: documentation drift plus dead code.** No behavior depended on the
mistaken reading, and none changed: AG1b's `pf_StagingPlan` states "a master's
entry bytes are its published source AS IS" as a rule, pins it in
`pf_StagingPlan_Tests`, and both parity targets check it against the golden
above. The dead accumulation itself is gone with the rest of the walk.

s4.1's remaining rows -- `subprobIncludeFileNames` (collected and never read
again), `prefacedSubprobSoureCode`, `theAssocSubprobFiles`,
`mid.subHalfSourceCode` and the narrowed collection -- were re-checked against
the same goldens during AG1b and stand as written. The LINE NUMBERS throughout
s4 predate AG1a and are stale; every region AG1b touched was re-established by
grep before it was edited.

Recorded in [`staging_plan.md`](staging_plan.md) s4 and in
[`ag_campaign_schema.md`](ag_campaign_schema.md)'s AG1b subsection.
