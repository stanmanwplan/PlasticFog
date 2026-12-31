# The Authoring & Generation campaign: schema ratchet ledger

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

This is the ledger the Authoring & Generation (AG) campaign retires from. It is
the successor to [`fr_campaign_schema.md`](fr_campaign_schema.md), which is
**FINAL and untouched**: that memo is the closed record of the Field Readiness
campaign, stamped FINAL at the FR5 close under the tag `fr-complete-v1`, and
nothing in this campaign edits it. Where a fact is inherited rather than new,
this file names the section of that memo it comes from and does not restate it.

Seeded by pass **AG0** (the authoring survey) with the additions of its Tasks 1
through 5. Every later pass of this campaign appends here.

The rules this campaign's reviewer will check are in
[`zimpl_authoring_conventions.md`](zimpl_authoring_conventions.md); the state
of the tree they were derived from is in
[`authoring_survey.md`](authoring_survey.md). This file is the **ledger**: what
was added, what is withheld, and by which pass it stops being withheld.

---

## 1. THE CAMPAIGN

| | |
|---|---|
| **Base** | `fr-complete-v1` -- the FR campaign-close tip, `FR5: FR campaign close`, sha `40b082228d0a5b2215d9bd0a84bba2c8daebee7e` |
| **Branch line** | `ag/base`, from which each pass forks its own branch (`ag/a0-survey` is AG0's) |
| **Report stems** | `~/pf_run_reports/ag_pass0_*.md` .. `ag_pass5_*.md`, one per pass |
| **Ledger** | this file. `fr_campaign_schema.md` is closed; a later campaign opens its own |

### 1.1 The passes

| Pass | Stem | What it lands | State |
|---|---|---|---|
| **AG0** | `ag_pass0` | **THE AUTHORING SURVEY.** A read-only survey producing three documents and no source change: [`authoring_survey.md`](authoring_survey.md) (what exists for authoring, the fixture-and-shape inventory, the executable frontier, the AG1 blast-radius map, the gap list, the correction of the handoff brief), [`zimpl_authoring_conventions.md`](zimpl_authoring_conventions.md) (51 rule ids in 50 blocks, each cited to its enforcing `file:line`, classed 14 CHECKED-BY-CODEC / 24 CHECKED-AT-RUNTIME / 12 UNCHECKED), and this ledger. **ZERO source change**, proved by a no-op build | **landed `90e60c9`** |
| **AG1a** | `ag_pass1a` | **THE STAGING UNITS AND THE PARITY GOLDENS.** The `PF_ZIMPL_DUMP_DIR` capture hook at the two seam sites; `tests/fixtures/staging_parity/` frozen from the runtime's own `pf_ZimplCompileRequest` bytes for four shapes, captured BEFORE any extraction and proved deterministic; the OverallProblem listener's Zimpl text rules and the whole of `genBlockFile()`'s body extracted into `pf_ZimplStaging` and `pf_BlockPlan`, with the listener, the RMP manager and the graph builder becoming CALLERS and the builder's duplicate `stubSourceOf()` deleted; two unit-test targets. Proved by a re-dump byte-identical to the frozen goldens and by the byte-stable 31-lane matrix. **No reviewer, no refusal, no `--deep`, no link edge on `pf_App` to the compiler** | **landed `65a571a` + `15b3b28`** |
| **AG1b** | `ag_pass1b` | **THE WALK.** The hierarchy walk extracted out of the OverallProblem listener, which becomes the plan's EXECUTOR; `blocks.txt` added to the dump so the block ORDER itself is a captured artifact; a fifth case, `flat_pfe001`, so the flat shape has a document-driven one; `pf_App --dry-run --dump-staging`; and the TWO parity ctest targets that judge the plan and the runtime against the same frozen goldens without either reading the other | **landed `5b82932`** |
| **AG1c** | `ag_pass1c` | **THE FLAG.** `pf_App --dry-run --deep`, reached through `pf spec validate --deep`, calling the same units by LINKING them. Flag OFF is today's bytes | **landed `1c220b8`** |
| **AG2a** | `ag_pass2a` | **THE INLINE DEFAULT.** The graph builder DEFAULTS an inline master's source-code file name to `Pf.zpl` and an inline child's to `<modelId>.zpl`, so a document whose models are carried INLINE -- the natural artifact a model emits -- is executable at all; `tests/fixtures/pfi001/`, the first all-inline fixture, and its lane `tests/e2e/run_inline.sh` (matrix lane `I1`, the 32nd invocation) run it end to end against a hand-derived objective. `zimpl.include_unresolved` was MEASURED and declined. See [`inline_models.md`](inline_models.md) | **landed `4e275f0`** |
| **AG3** | `ag_pass3` | **THE CORPUS AND THE PACK.** The conventions memo's Part 1 written into the pack core as the Zimpl authoring invariants, beside a shape menu, an agreement protocol, the two-gate workflow and the query-placement caveat; the two-problem split (translate the AML versus DISCOVER the decomposition) in `foreign_aml` and `mathematical_form`, with a twelfth clarification category *whether and how to decompose* and a `pf-hint` request format; a `zimpl.*` and `placement.*` repair section mapping every code and every `cause=` token; and the pack's `examples/` REBUILT as ten freshly authored all-inline triples spanning all four executable shapes, each proved by `pf_App --dry-run --deep`. `legacy_zimpl`'s coupling-mode and marker advice REVERSED. **ZERO source change, zero schema byte, zero refusal added or retired.** See [`corpus.md`](corpus.md) and `prompt_pack.md`'s "As built at AG3" | **in review** |
| **AG2b** | `ag_pass2b` | **REVIEWER CONFORMANCE I.** Seven conformance rules behind `--deep`, the DOCUMENT LANE (`tests/e2e/run_document.sh`), and the coverage advisory. Its first use found that three of AG3's four hand oracles are not what the runtime does. See [`reviewer_conformance.md`](reviewer_conformance.md) | **landed `6035441`** |
| **AG2b2** | `ag_pass2b2` | **REVIEWER CONFORMANCE II.** THE ADJUDICATION of those disagreements against independently solved objectives; six document-decidable refusals landed in the CODEC (G5, G6, G7, G8, G10, G11) with G9 measured and declined; the ZIMPL FEATURE MATRIX ([`zimpl_feature_support.md`](zimpl_feature_support.md)); `deepValidator` in `pf capabilities --json`; the `coverage.tsv` drift guard. **Every hand oracle proved right and four RUNTIME LIMITS proved real**, each ledgered and pinned as a known-limit fixture rather than patched. AG2b's proof (ii) REFUTED. The `pf.coupling_manifest.v1` MANIFEST remains AG2's SEVERABLE LAST TASK | **landed `94e1e5a`** |
| **AG2c** | `ag_pass2c` | **THE MONOLITH ORACLE AND MANIFEST EMISSION.** `pf_MonolithAssembler` behind `pf_App --dry-run --deep --monolith <out.zpl>`: ONE Zimpl model equivalent to the decomposed problem, or a REFUSAL by code. The AGREEMENT PROTOCOL made runnable -- `run_document.sh --agree` and ctest `pf_MonolithOracle`, which reproduces **every one of the 34 recorded oracles in the tree** on two CLI solvers, AG2b2's four hand assemblies among them. The MIXED shape was severable and is NOT severed: it fell out of composing the price and resource rules. `pf.coupling_manifest.v1` EMITTED per compiled unit under `--dump-staging`, with its schema, and read by nothing. See [`monolith_oracle.md`](monolith_oracle.md) | **landed `910a66c`** |
| **AG4** | `ag_pass4` | **THE CALLERS AND THE EVIDENCE -- the INSTRUMENTS half.** The user-facing authoring guide (`docs/authoring/`), the OPT-IN agent skill, the scoring script `tools/authoring_eval/score.sh` with the evaluation protocol, and the FOURTEEN HELD-OUT REQUESTS under `tests/promptpack/eval/requests/`. **ZERO source change, zero schema byte, zero refusal added or retired, no lane, no matrix and no model call anywhere in the tree.** The evaluation RUNS are a human activity outside this repository and their numbers land at AG5 | **in review** |
| **AG5** | `ag_pass5` | **THE CAMPAIGN CLOSE.** The full closing matrix, the close memo, and this ledger's FINAL stamp | **planned** |

**RE-SEQUENCED AT AG2a, per plan Rev 1.5:** AG2a, AG3, AG2b, AG2c, AG4, AG5 --
the pack rebuild (AG3) needs inline documents RUNNABLE, which is AG2a, and
mechanized conformance (AG2b) must not turn the pack corpus red before AG3 has
rebuilt it. No row was deleted: the old AG2 row is now AG2b and the old AG2b
(the monolith oracle) is now AG2c, both with their text unchanged.

**Pass numbering and scope beyond AG1 are the PLAN's, not this ledger's.** The
rows above restate `PlasticFog_AG_Campaign_Plan_Rev1.0.md`'s section 2 so that
a later prompt has an in-tree statement to quote. A pass that lands differently
amends its own row; no pass rewrites another's.

**AMENDED AT AG1a, under case law 16 (the plan is canonical over this ledger's
pass table).** Three corrections, all of them this ledger catching up with the
plan rather than the plan changing:

* **AG1 is split into AG1a / AG1b / AG1c**, which is how the plan scoped it
  and how it is being executed. AG1a lands the units and the goldens; AG1b the
  walk and the parity target; AG1c the flag. The AG1 row is not deleted, it is
  replaced by the three rows that describe the same work at the granularity it
  is actually done in.
* **The AG2 row is restored to the plan's "reviewer conformance"**, with the
  coupling manifest noted as AG2's severable last task.
* **The AG4 row is restored to the plan's "the callers and the evidence".**
  AG0 had recorded AG4 as the coupling manifest; the plan places that under
  AG2. Neither reading was a decision, and the plan's is the one that stands.

**No lane named in a future refusal exists yet, and AG0 creates none.** The
standing discipline, inherited verbatim through `fr_campaign_schema.md` s1.1
and `sf_campaign_schema.md` s1.1: a refusal states what would have to be true
for it to go away, and the fixture is built by the pass that earns the
retirement, never by the pass that promises it.

### 1.2 The rule this ledger enforces

Inherited verbatim, through `fr_campaign_schema.md` s1.2, from the Speculative
Farming, Workbench & Engines and capability-expansion campaigns before it:

> A definition the runtime cannot execute must produce a refusal and be
> declined at submit, rather than be half-executed.

and its companion:

> A retirement is earned by a green lane, never by a code reading, and the test
> that pinned the refusal is FLIPPED rather than deleted, so the retirement is
> proved rather than merely no longer contradicted.

**This ledger only ADDS.** No pass of this campaign may delete or weaken an
entry here, or in `fr_campaign_schema.md`, or in `sf_campaign_schema.md`, or in
`we_campaign_schema.md`, or in `capability_expansion_schema.md`, or in any
refusal-inventory test. A pass that earns a retirement marks the entry retired
and names the green lane that earned it; the row stays.

Three rules are specific to this campaign:

**AG RETIRES NOTHING.** No pass of this campaign is scheduled to retire a
ratchet entry belonging to an earlier campaign. The AG reviewer's job is to
report a rule the build ALREADY enforces at a place where the author can act on
it, which is a change of TIMING rather than of capability. A pass that finds it
has earned a retirement records it here as an amendment and says which lane
earned it.

**AG ADDS REVIEWER CODES.** Section 3's registry is empty of adopted codes.
Every entry there is PROPOSED by AG0 and adopted -- or overruled, or merged, or
declined -- by AG1 and AG2. A proposed spelling in this ledger is not a
commitment.

**THE SCHEMA CHANGES BY ZERO BYTES ACROSS AG** (plan decision A13).
`pf_problem_input.schema.json` is frozen at its `fr-complete-v1` bytes.
Verified at AG0's C6:

```
$ git diff --quiet fr-complete-v1 -- pf_problem_input.schema.json ; echo $?
0
```

Every pass of this campaign re-runs that check in its own C6, and a non-zero
exit is a stop condition rather than a finding to explain.

**THE NO-MOVED-SHA RULE.** A lane's recorded sha is a MEASUREMENT. A later pass
that reads a different value reports BOTH numbers and stops; it does not
replace the recorded one with a matching re-run. Inherited from the SF and FR
campaigns' case law and restated here because AG1 is the first pass of this
campaign that runs a matrix at all.

---

## 2. THE AG STANDING BASIS

Copied VERBATIM rather than paraphrased, so that every later AG prompt has
in-tree text to quote rather than a report path to chase. Each block names its
source.

### 2.1 The normalizer -- the eight SF rules

**Source: `~/pf_run_reports/sf_pass0_20260815T070447Z.md`, section 2 "BASELINE
(A4)", the block headed "The normalizer, stated byte for byte because a
stability claim is a claim about a normalizer."** Quoted whole:

> **The normalizer, stated byte for byte because a stability claim is a claim
> about a normalizer.** Verdict lines are the lines matching
> `^[[:space:]]*(PASS|FAIL|INFO|WARN|ASSERT|RESULT|SKIP|ok|checks=)`, then:
>
> ```
>   s/widest was round.*$/widest was round <OVERLAP-TAIL-NORMALIZED>/   (the standing
>                                           pricing-overlap measurement-tail rule)
>   s/[0-9]+ us/<US>/g            s/ms=[0-9.]+/ms=<MS>/g
>   s/pid=[0-9]+/pid=<PID>/g      s/after [0-9]+s/after <S>/g
>   s/([0-9]{8}T[0-9]{6}Z)/<TS>/g s/, [0-9]+s\)/, <S>)/g   (the RESULT-line
>   s/in [0-9]+s/in <S>/g                                   elapsed exclusion)
> ```
>
> Nothing else is removed. No objective, no check count, no status word, no
> engine stamp and no assertion text is touched by it.

### 2.2 The ninth rule -- the FR standing basis

**Source: `~/pf_run_reports/fr_pass0_20260815T182947Z.md`, section 2.1 "THE W5
RULE-DIFF PROOF".** FR0 added exactly one `sed` expression to the eight above,
and the report proves it added only that:

> **(a) The same raw output under the EIGHT SF rules and under the NINE FR
> rules.** One `sed` expression is added and nothing else changes:
>
> ```
> SF 8-rule sha16: 5c175ea29aab0094  lines=44
> FR 9-rule sha16: 891aded4f60c48a0  lines=44
>
> $ diff a4/W5.sf8.norm a4/W5.norm
> 33c33
> < PASS  interval: consecutive runs START at least a second apart (gaps [2.0, 2.0]), which a back-to-back campaign on this fixture does not produce
> ---
> > PASS  interval: consecutive runs START at least a second apart (gaps [<GAPS>]), which a back-to-back campaign on this fixture does not produce
> ```
>
> **ONE LINE OF FORTY-FOUR, and it is the gaps token.**

**The ninth rule replaces the `gaps [...]` token with `gaps [<GAPS>]`.** The
report states the rule by its EFFECT and quotes the before/after line; it does
not print the `sed` expression itself, and this ledger does not invent one. An
AG pass that needs the literal expression takes it from `fr_pass0`'s driver
rather than from this text.

### 2.3 The ENV_PROOF variables

**Source: `~/pf_run_reports/fr_pass0_20260815T182947Z.md`, section 2 "PHASE A",
subsection "A4 -- THE FR ANCHOR TABLE".** Quoted whole:

> **THE FIVE VARIABLES WERE UNSET AND PROVEN UNSET, at both ends of both runs:**
>
> ```
> $ cat a4/ENV_PROOF.txt      (and a4/ENV_PROOF_END.txt, c3/ENV_PROOF.txt, c3/ENV_PROOF_END.txt)
> PF_PRICING_FORCE_UNPROVEN=[<UNSET>]
> PF_PRICING_FORCE_FALSE_EMPTY=[<UNSET>]
> PF_E2E_CUOPT=[<UNSET>]
> PF_CUOPT_LIB=[<UNSET>]
> LD_PRELOAD=[<UNSET>]
> ```
>
> The gated GPU lanes were NOT run. No lane was created and no hook was set by
> anything.

The framework variables, from the same report's subsection "A1 --
environment", which records that they were present through the ambient profile:

```
DDS_ROOT=$VENDOR_ROOT/opendds
ACE_ROOT=$VENDOR_ROOT/install/opendds
TAO_ROOT=$VENDOR_ROOT/install/opendds
COIN_OR_INSTALL_DIR=$VENDOR_ROOT/install/coin-dip-batch
COIN_OR_ROOT=$VENDOR_ROOT/install/coin-or
LD_LIBRARY_PATH=$VENDOR_ROOT/install/zimpl-lib/lib:$VENDOR_ROOT/install/coin-dip-batch/lib:$VENDOR_ROOT/install/opendds/lib
```

`VENDOR_ROOT` is the directory the vendor libraries were built under: the variable `tests/tools/highs_vendor.sh`
reads, `$HOME/dev/vendor` when unset (docs/design/install_from_scratch.md).

**All six were present unchanged at AG0's A1**, measured this pass.

`PF_PRICING_FORCE_RIDER_STALL` joined the hook set at FR3b and is not in the
five above, because `fr_pass0` predates it. An AG pass running a matrix unsets
it too, and says so.

### 2.4 The gated GPU environment

**Source: `~/pf_run_reports/sf_pass0_20260815T070447Z.md`, section 2.6 "THE
GATED PAIR -- run LAST, once each, with EXACTLY the DELTAS (2) env".** Quoted
whole, the virtual environment cuOpt was installed into written `$CUOPT_VENV`:

> ```
> env PF_E2E_CUOPT=1 \
>     PF_CUOPT_LIB=$CUOPT_VENV/lib/python3.12/site-packages/libcuopt/lib64/libcuopt.so \
>     LD_PRELOAD=$CUOPT_VENV/lib/python3.12/site-packages/nvidia/cu13/lib/libcudart.so.13 \
>     tests/e2e/run_engines.sh --lane <lane> --domain 260 --inforepo-port 12360
> ```
>
> | Lane | rc | s | Verdict | sha16 |
> |---|---|---|---|---|
> | `cuopt-smoke` | 0 | 16 | `assert_cuopt_smoke: 16 passed, 0 failed` | `0d0f6ab2019680dc` |
> | `cuopt-roles-smoke` | 0 | 6 | `ASSERT PASS  (cuopt-roles-smoke) -- 13 check(s)` | `3f8342754efa5e7e` |
>
> ```
> --- the three objectives, ONE relaxed instance ---
>   objectives -- cuopt='5.999999999998' highs='6.0' clp='6.0'
> ```

**AG0 ran no gated lane and used no GPU environment.** The block is recorded
for the passes that will.

### 2.5 The pass-zero anchors

Measured this pass, so a later AG pass has something in-tree to compare
against:

| Anchor | Value at AG0 |
|---|---|
| `git rev-parse HEAD` = `git rev-parse ag/base` | `40b082228d0a5b2215d9bd0a84bba2c8daebee7e` |
| `cmake --build build -j5` | `ninja: no work to do.` -- the no-op link |
| full scratch `build-tests` link | `[542/542] Linking CXX executable pf_Conductor_Supervisor_Tests` |
| `ctest --test-dir build-tests` | `100% tests passed, 0 tests failed out of 39` |
| `pf_PromptPack_Conformance` | `ASSERT PASS  (promptpack) -- 51 check(s)` |
| `pf_Catalog` | `checks=625 failures=0` |
| `pf_RefusalInventory_Engines` | `checks=171 failures=0` |
| `tests/tools/enc_gate.sh` | `ENC_GATE_RC=0` |
| `tests/fixtures/pf_solver_state_transitions.csv` | **76 data rows** (77 lines with the header), unmoved |
| `git diff --quiet fr-complete-v1 -- pf_problem_input.schema.json` | exit **0** |

---

## 3. THE AG RATCHET

**Empty of adopted entries, and that is the correct state for a survey pass.**
AG0 adds no refusal, retires no refusal, and changes no predicate. Every row
below is `planned`; none is `withheld` and none is `retired`.

### 3.1 The planned rows

| Entry | Refusal the reviewer would raise | Proposed code | Kind | Lands at | Retires at | Lane(s) | Status |
|---|---|---|---|---|---|---|---|
| **G1** | a row relating a master variable to a child variable is not named `rmp_*`, or a `sub*` row names two children | `zimpl.row_spans_two_children` | semantic (never retires) | **AG2b** | never | `pf_DeepInventory` (`rule_row_spans_two_children`) | **ADOPTED, landed at AG2b** |
| **G2** | a compile unit's objective keeps a sibling's columns alive | `zimpl.objective_leaks_sibling_columns` | semantic | **AG2b** | never | `pf_DeepInventory` (`rule_objective_leaks_sibling_columns`) | **ADOPTED, landed at AG2b** |
| **G3** | a master row sits outside the constraint markers, or a shared declaration sits inside them | `zimpl.constraint_region_scope` | semantic | **AG2b** | never | `pf_DeepInventory` (`rule_constraint_region_scope`) | **ADOPTED, landed at AG2b** |
| **G4** | a per-child row carries no `with card(...) > 0` guard | `zimpl.unguarded_per_child_row` | semantic | **MEASURED at AG2b -- NOT LANDED** | never | none; the compile catches the reachable case as `zimpl.compile_failed` `cause=other` (Zimpl `Error 106`) | **undecidable at text level** -- the per-child id SET NAME is author-chosen (`subprob_ids` 67 sites, `inner_ids` 7, `line_ids` in golden 3), and Z31 is a no-op on a flat topology, so the rule is conditional on the DATA rather than the text. Evaluating that condition IS compiling. See `reviewer_conformance.md` s4.4 |
| **G5** | a PRICE-master mid whose own children's bindings declare no `all_nodes` resource arriving under the bare name `subprobs.data` | `zimpl.mid_missing_inner_subprob_ids` | semantic | **AG2b2** | never | `pf_DeepInventory` (`codec_mid_missing_inner_subprob_ids`) | **ADOPTED, landed at AG2b2 -- CODEC.** Measured first: 0 violations over 11 price-master mids in 59 documents. GATED TO THE PRICE PATH: a resource master runs no block generator |
| **G6** | a file a master model reads is declared on none of that master's children | `zimpl.data_unreachable` | semantic | **AG2b2** | never | `pf_DeepInventory` (`codec_data_unreachable`) | **ADOPTED, landed at AG2b2 -- CODEC.** 0 violations over 73 master model bindings |
| **G7** | an `include` on the first line of a master model | `zimpl.include_first_line` | semantic | **AG2b2** | never | `pf_DeepInventory` (`codec_include_first_line`) | **ADOPTED, landed at AG2b2 -- CODEC.** 0 violations over 161 model bindings and all 130 `.zpl` files in the tree |
| **G8** | an `include` whose quoted filename is not on its own line | `zimpl.include_line` | semantic | **AG2b2** | never | `pf_DeepInventory` (`codec_include_line`) | **ADOPTED, landed at AG2b2 -- CODEC.** 0 violations, same sweep as G7 |
| **G9** | an `include` naming no child template of that master | `zimpl.include_unresolved` | semantic | **MEASURED AGAIN at AG2b2 -- NOT LANDED** | never | `pf_DeepInventory` (`include_unresolved_master`), as a `--deep` cause token | **deep-only (measured).** RE-MEASURED at AG2b2: exactly ONE document in the tree violates it, `deep_adversarial/include_unresolved_master`, which exists to and which pins `zimpl.compile_failed` `cause=include_unresolved` at `--deep`; the pack's `a09` pins the same. Landing it in the codec would refuse both above the deep stage and retire two pins this pass's grant does not cover |
| **G10** | a coupling symbol containing a pipe, a comma or whitespace | `coupling.symbol_unserializable` | semantic | **AG2b2** | never | `pf_DeepInventory` (`codec_symbol_unserializable`) | **ADOPTED, landed at AG2b2 -- CODEC.** 0 violations |
| **G11** | a resource boundary whose only declaration is the epigraph | `coupling.epigraph_only_boundary` | semantic | **AG2b2** | never | `pf_DeepInventory` (`codec_epigraph_only_boundary`) | **ADOPTED, landed at AG2b2 -- CODEC.** AG0 left this row without a proposal, asking AG2 to decide whether it is schema-shaped. IT IS: the codec sees the paradigm, the coupling mode and every declaration key at once. 0 violations |
| **M1** | the monolith assembler cannot express this shape | `monolith.unsupported_shape` | capability statement about the ASSEMBLER, not an authoring error | **AG2c** | when the assembler gains a rule for the shape (no such pass is planned) | `pf_DeepInventory` (`monolith_unsupported_shape`) | **ADOPTED, landed at AG2c.** ONE code, which is the whole of AG2c's ratchet. Reachable case today: a `binding` the assembler has no assembly rule for -- `lagrangian` on a price boundary or `primal_subgradient` on a resource one, both schema-legal and codec-legal. Two neighboring shapes are refused ABOVE it and are therefore not its: an unresolved placement (`placement.deep_requires_explicit`, because `--monolith` requires `--deep`) and a hybrid downward paradigm (`topology.mixed_downward_paradigms`, codec) |
| **C1** | `pf.coupling_manifest.v1` emission, which refuses nothing by design | *(none)* | -- | **AG2c** | -- | -- | **LANDED at AG2c, and it refuses nothing, exactly as this row said.** One `manifest.json` per compiled unit under `--dump-staging` when `--deep` is also given, schema `pf_coupling_manifest.schema.json` at the repository root. EMIT-ONLY: nothing in the build reads it, no rc depends on it. `pf_StagingParity` is unaffected because it runs `--dump-staging` WITHOUT `--deep`, so no manifest is ever written into a directory its `diff -r` compares |
| **D1** | a staged compile unit did not compile, reported at the model whose source a repair would edit | `zimpl.compile_failed` | document error (never retires) | **AG1c** | never | `pf_DeepInventory`, `pf_SpecValidateDeep` | **ADOPTED, landed at AG1c** |
| **D2** | the staging plan reported a master group it could not assemble (an unmatched `#@begin_constraints`) | `zimpl.staging_failed` | document error (never retires) | **AG1c** | never | `pf_DeepInventory`, as an ABSENCE | **ADOPTED, landed at AG1c** -- and UNREACHABLE by construction: the codec's `zimpl.marker_pairing` refuses that document before `--deep` is entered |
| **D3** | `--deep` was asked to judge a binding whose placement is `query`, which a dry run resolves only to a placeholder id | `placement.deep_requires_explicit` | capability statement about the REVIEWER, not an authoring error | **AG1c** | when a deep validation resolves placements against the live registry (ledgered, not built) | `pf_DeepInventory` (`query_placement_control`) | **ADOPTED, landed at AG1c** |
| **D4** | *(no new code)* `zimpl.marker_pairing`, the CODEC's marker-pairing refusal, was emitted by the tree and pinned by NO test at HEAD. AG1c's control case is its FIRST PIN | `zimpl.marker_pairing` | document error, pre-existing | emitted before AG0 | never | `pf_DeepInventory` (`control_marker_codec`) | **PINNED at AG1c**, not added by it |

**Rows G1-G11, M1 and C1 are PROPOSED, not adopted. Rows D1-D4 are the
exception and are ADOPTED, by pass AG1c** -- the first pass of this campaign to
ship a refusal. Their spellings are final, they are registered in 3.2 below, and
each is pinned through the REAL binary. The remaining spellings come from
[`zimpl_authoring_conventions.md`](zimpl_authoring_conventions.md)'s UNCHECKED
rows -- Z29, Z30, Z13, Z31, Z34, Z18, Z10, Z11, Z12 and Z39 respectively, with
G11 from the Z35/Z41 asymmetry -- and are AG0's proposals under plan decision
A4. AG1 and AG2 are free to overrule a spelling, merge two rows, split one, or
decline an entry as not worth checking. **A declined entry stays here, marked
declined and reasoned**; it is not deleted.

### 3.2 The code registry

**EMPTY.** No reviewer code is adopted at AG0. The registry below is the shape
AG2 fills; the "Adopted at" column is blank on every row because nothing is
adopted, and a code that never reaches the tree is struck through rather than
removed.

| Code | Family | Pointer discipline | Adopted at | Pinned by |
|---|---|---|---|---|
| `zimpl.compile_failed` | `zimpl.*` | `/resources/models/<entryModel>/source` -- the ENTRY model of the failing unit: a leaf's template model for a leaf, a mid's own model for a mid half, the root model for the root. Line numbers live in the MESSAGE, with a `cause=<syntax\|include_unresolved\|data_unresolved\|other>` token | **AG1c** | `pf_DeepInventory` (`syntax_error_leaf`, `data_unresolved_leaf`, `include_unresolved_master`, `syntax_error_master`); `pf_SpecValidateDeep` |
| `zimpl.staging_failed` | `zimpl.*` | the offending master model's `/resources/models/<n>/source` | **AG1c** | `pf_DeepInventory` (`control_marker_codec`, `query_placement_control`) as an ABSENCE. It is UNREACHABLE through `--deep` today and kept deliberately |
| `placement.deep_requires_explicit` | `placement.*` | `/topology/nodes/<node>/services/<role>/placement` -- one item per query-placed binding | **AG1c** | `pf_DeepInventory` (`query_placement_control`, four items at four pointers) |
| `zimpl.marker_pairing` | `zimpl.*` | `/resources/models/<n>/source` (`pf_ProblemInput.cpp:666-671`) | pre-existing; **FIRST PINNED at AG1c** | `pf_DeepInventory` (`control_marker_codec`) |
| `zimpl.row_spans_two_children` | `zimpl.*` | `/resources/models/<n>/source` -- the model whose text a rename would edit | **AG2b** | `pf_DeepInventory` (`rule_row_spans_two_children`) |
| `zimpl.objective_leaks_sibling_columns` | `zimpl.*` | `/resources/models/<n>/source` | **AG2b** | `pf_DeepInventory` (`rule_objective_leaks_sibling_columns`) |
| `zimpl.constraint_region_scope` | `zimpl.*` | `/resources/models/<n>/source` | **AG2b** | `pf_DeepInventory` (`rule_constraint_region_scope`) |
| `zimpl.block_unassigned` | `zimpl.*` | `/resources/models/<n>/source` -- the master's own model. The MESSAGE carries the block generator's own words, lifted out of the JSON log record `PF_RETURN_ERROR_NATIVE` wrote | **AG2b** | `pf_DeepInventory` (`rule_block_unassigned`) |
| `coupling.symbol_unresolved_master` | `coupling.*` | `/topology/boundaries/<id>/coupling/declarations/<n>/parentSymbol` -- the declaration, not the model, because the DOCUMENT is what disagrees | **AG2b** | `pf_DeepInventory` (`rule_symbol_unresolved_master`) |
| `coupling.symbol_unresolved_child` | `coupling.*` | `.../declarations/<n>/childSymbol` | **AG2b** | `pf_DeepInventory` (`rule_symbol_unresolved_child`) |
| `zimpl.integer_recourse_column` | `zimpl.*` | `/resources/models/<n>/source` -- the resource child's model. Z44's rule; Z43's document proxy cannot see it | **AG2b** | `pf_DeepInventory` (`rule_integer_recourse_column`) |
| `zimpl.recourse_cost_not_pure_feasibility` | `zimpl.*` | `/resources/models/<n>/source` -- the mid's inner master | **AG2b** | `pf_DeepInventory` (`control_recourse_cost_codec`) as an **ABSENCE**. UNREACHABLE BY CONTROL: Z45 is a `fail()` in the graph builder (`pf_ProblemGraph_Builder.cpp:1216-1220`), so the projection aborts and the deep stage is never entered. Kept on AG1c's own disposition of `zimpl.staging_failed` |
| `coverage.unproven_shape` | `coverage.*` | the topology node the dimension concerns: `/topology`, `/topology/boundaries`, or `/topology/nodes/<n>/services/<role>/solver/engine` | **AG2b** | `pf_DeepInventory` (`coverage_unproven_engine_level`, two items, rc=0 REQUIRED; `coverage_no_advisories`, the same document under `--no-advisories`, as an ABSENCE) |
| ~~`zimpl.column_unblocked`~~ | -- | -- | **MEASURED at AG2b -- NOT LANDED** | none. UNREACHABLE BY CONSTRUCTION: a column's block comes from the id in its OWN full name (`pf_BlockPlan.cpp:341-351`), so `unblockedNames` is exactly the set of columns carrying NO child id -- Z28's master-owned set -- and the intersection the rule tested is empty. Measured against an authored adversarial whose four child-indexed columns all came back BLOCKED. See `reviewer_conformance.md` s4.4 |
| `zimpl.mid_missing_inner_subprob_ids` | `zimpl.*` | `/topology/nodes/<mid>/services/priceMaster/dataRefs` -- Z34's own proposed pointer: the repair adds a data resource and DECLARES it, so the binding is the node an author starts from | **AG2b2** (codec) | `pf_DeepInventory` (`codec_mid_missing_inner_subprob_ids`) |
| `zimpl.data_unreachable` | `zimpl.*` | `/topology/nodes/<node>/services/<role>/modelRef` -- Z18's own proposed pointer: the repair is a `dataRefs` entry on a CHILD, not an edit to the model text | **AG2b2** (codec) | `pf_DeepInventory` (`codec_data_unreachable`) |
| `zimpl.include_first_line` | `zimpl.*` | `/resources/models/<n>/source` | **AG2b2** (codec) | `pf_DeepInventory` (`codec_include_first_line`) |
| `zimpl.include_line` | `zimpl.*` | `/resources/models/<n>/source`; the MESSAGE carries the line number | **AG2b2** (codec) | `pf_DeepInventory` (`codec_include_line`) |
| `coupling.symbol_unserializable` | `coupling.*` | `.../coupling/declarations/<n>/parentSymbol` or `.../childSymbol` -- the SIDE is in the pointer, because only the side says which of the two strings to fix | **AG2b2** (codec) | `pf_DeepInventory` (`codec_symbol_unserializable`) |
| `coupling.epigraph_only_boundary` | `coupling.*` | `/topology/boundaries/<id>/coupling/declarations` -- the ARRAY, because the defect is its content as a whole and no single entry is wrong | **AG2b2** (codec) | `pf_DeepInventory` (`codec_epigraph_only_boundary`) |
| `monolith.unsupported_shape` | `monolith.*` | the smallest document node that DECIDES the shape. Today `/topology/boundaries/<id>/binding`; the defensive cases name `/topology/rootNodeId`, `/topology/boundaries/<id>/childNodeId`, `/topology/boundaries` or `/topology/nodes/<n>`. It is a NEW FAMILY, and deliberately: `zimpl.*` is what the compiler said, `coupling.*` is what the document's declarations say, and this is what the ASSEMBLER can express -- a statement about a tool, like `placement.*` | **AG2c** | `pf_DeepInventory` (`monolith_unsupported_shape`, which is the only case in that directory whose expectation depends on a FLAG: `case.flags` carries `--monolith`) |
| *(the remaining G-entries of 3.1)* | `zimpl.*` / `coupling.*` | see `authoring_survey.md` s4.6 | -- | -- |

**AMENDED AT AG1c.** The four rows above are the registry's first entries. The
paragraph below remains true of AG0 and is left standing as written, because it
states the rule these entries had to satisfy before they could be added: a code
is a promise about a refusal that SHIPS, and each of these four is emitted by
`build/pf_App` and asserted through it by a ctest target. **The pointer is
asserted as well as the code**, because two of AG1c's cases share
`zimpl.compile_failed` and only the pointer tells them apart.

**Why no code is adopted by a survey pass.** A code is a promise about a
refusal that exists. AG0 builds no refusal, so an adopted code here would be a
capability claim made by prose, which is what these ledgers exist to prevent.
The precedent is `fr_campaign_schema.md` s2.5's treatment of FR0 and
`workbench_close.md` s2.1's treatment of W5: a pass that ships a document
cannot earn a retirement, and it cannot earn a code either.

### 3.3 What AG0 does NOT touch

For the avoidance of doubt, recorded because the next pass's grant depends on
it:

* **The FR ratchet** (`fr_campaign_schema.md` s2.3): T1 **RETIRED at FR3a**,
  T2 **withheld, FINAL, no pass scheduled**. Unchanged by AG0 and named here
  rather than restated, per the `fr_campaign_schema.md` s3 treatment of the SF
  ledger.
* **The SF ratchet** (`sf_campaign_schema.md` s2.3): S1 retired at SF2, S2 and
  S3 retired at SF3. Unchanged.
* **The WE and capability-expansion ratchets**: W1-W6 retired across W3/W4; E1
  retired at E4; E2 never retires on hardware; entries 1, 2, 3, 9, 10, 11, 12
  of the capability-expansion inventory stand. Unchanged.
* **The three refusal-inventory test files.** No case added, none flipped,
  none deleted.
* **`pf_problem_input.schema.json`.** Zero bytes, proved at C6.

---

## 4. PASS AG0 -- what it ADDS

AG0 is a survey pass. It changes **no source file, no fixture, no test, no
schema, no CMake and no existing memo**, and the claim is structural rather
than argued: `cmake --build build -j5` reported `ninja: no work to do.` at both
A3 and C1, which is only possible if no input to the build changed.

It adds **three documents and nothing else**:

| File | What it carries |
|---|---|
| [`authoring_survey.md`](authoring_survey.md) | the front/middle/back statement, the pack inventory, the fixture-and-shape inventory, the executable frontier, the AG1 blast-radius map, the gap list, and the KB follow-ups |
| [`zimpl_authoring_conventions.md`](zimpl_authoring_conventions.md) | 51 rule ids in 50 blocks (14 CHECKED-BY-CODEC, 24 CHECKED-AT-RUNTIME, 12 UNCHECKED), a normative prose summary, and "what this document is NOT" |
| this file | the ledger, seeded |

### 4.1 The headline: the extraction boundary, in three sentences

**The staging logic has no functions to extract from -- it is 932 inline lines
of one DDS callback, `pf_OpService_OverallProblem_Listener::on_data_available`
(`pf_OpService_OverallProblem_Listener.cpp:121-1052`), and the AG1 grant must
say "extract from a callback" rather than "move existing units".** Against
that, the news is good in two directions: every one of the four consumer
functions (`setupRmp`, `genBlockFile`, `setupSubprob`,
`setupResourceSubproblem`) has EXACTLY ONE live caller, and `genBlockFile()`'s
586-line body touches no DIP type and no DDS type at all -- its only
entanglement is reading `m_AssociatedSubprobsBlocks` through a
`pf_Rmp_Module*`, which is a plain `unordered_map<unsigned long long,int>` that
can be passed by value. **The proposed boundary is therefore three new DDS-free
units -- `pf_ZimplStaging` (the text rules), `pf_BlockPlan` (the name-to-block
rules) and `pf_StagingPlan` (the hierarchy walk that decides block ORDER) --
with the listener and the RMP manager becoming callers, and with
`pf_ProblemGraph_Builder.cpp`'s existing `stubSourceOf()` DELETED rather than
kept, because it is already a second implementation of the listener's stripper
and it already disagrees with it in two measurable ways.**

### 4.2 The headline: the parity mechanism, in three sentences

**A live run leaves nothing to compare against: the seam materializes two files
on the RMP side and one on the subproblem side, never the `.tbl` and never the
staged sources, and removal is by enumerated unlink at the next `open()`, at
manager destruction, and at process exit (`pf_ZimplSeam.cpp:471-495`), so the
parity oracle has to be CAPTURED deliberately before the reviewer is wired
(case law 15).** The recommended mechanism copies the one that already works:
a `tests/fixtures/staging_parity/` case tree in the exact shape of
`tests/fixtures/zimpl_parity/` -- `case.env` plus `inputs/` plus `golden/` plus
a `MANIFEST.sha256` -- whose goldens are the runtime's OWN
`pf_ZimplCompileRequest` bytes, dumped from behind an environment variable at
the two seam sites that already hold the request
(`pf_RmpService_Solver_Manager.cpp:2013`,
`pf_SubprobService_Solver_Manager.cpp:1437`) during one lane run and then
frozen, so that the oracle is the runtime rather than a second reading of the
same rules. **The cost is one fixture tree of roughly thirty small files, one
new ctest target, one environment-gated dump inside the two delimited seam
regions (which is a source edit needing its own grant), and one new link edge
putting `pf_zimpl_compiler` on `pf_App`, which links only `pf_problem_input`
today (`CMakeLists.txt:370`).**

### 4.3 The frontier statement

**A generator may target four shapes** -- flat price/DW, nested price/DW with a
mid, flat resource/benders, and the mixed factory shape (a price parent over a
mid whose downward face is resource/benders with pure-feasibility recourse) --
**two bindings, four roles with a fixed engine table, four placement forms,
four run modes, and every speculation, certification and rider-timeout form
except `degrade`.** It may not target a resource boundary above anything, a
resource boundary below another resource boundary, a node that masters two
paradigms downward, a recourse that costs anything under a price parent,
`lagrangian`, `primal_subgradient`, `cron`, `event_triggered`, or `kind: gpu`
on a machine whose probe says no. The row-by-row table with the pinning test
named per row is [`authoring_survey.md`](authoring_survey.md) s3.

**Today's corpus spans neither half.** The six adversarials are all
document-shape errors, and no pack golden is more than two nodes, uses
`authoring_convention`, or is a mid. That is AG3's scope, and it is recorded
here so AG3 starts from a measurement rather than from an impression.

### 4.4 Findings

Recorded, not repaired. AG0 changes no source (R11).

| # | Finding | Where | Severity |
|---|---|---|---|
| **F1** | **`stubSourceOf()` is a second implementation of the listener's stripper and disagrees with it in two places.** On an unmatched `#@begin_constraints` the listener abandons the whole distribution (`pf_OpService_OverallProblem_Listener.cpp:554`) while `stubSourceOf` silently breaks (`pf_ProblemGraph_Builder.cpp:120`). Both behaviors are additionally distinct from the codec's, which reports `zimpl.marker_pairing` and continues. One input, three behaviors | `pf_ProblemGraph_Builder.cpp:97-132` vs `pf_OpService_OverallProblem_Listener.cpp:488-571` | **the reason A3 exists**; AG1's first repair |
| **F2** | **A character is used as a length.** In the listener's no-trailing-newline branches the erase length is computed as `ovrSourceCode.back() - pos1` (`:508`) and `rmpToSub_SourceCode.back() - pos1` (`:548`) -- `back()` returns a `char`, promoted to its code point. `stubSourceOf` does the same job correctly with a one-argument `erase` (`:108`, `:124`) | `pf_OpService_OverallProblem_Listener.cpp:508, 548` | **latent, masked.** The character's code is almost always smaller than the file offset, so the subtraction wraps and the erase clamps to the end, which is the intended result by accident. Reached only when an include or an `#@end_constraints` is on the final line with no trailing newline |
| **F3** | **Two TBD comments promise checks that do not exist.** "Not currently verifying that the include file names exactly match the connected `pf_Subprob_Module` source code file names" (`:486-487`) and "When parsing through the MPS file, if this condition is found, an error is generated" for a row spanning two subproblems (`:925-927`). No such check exists anywhere in the tree. A third claims a warning for an include carrying a path (`:484-485`); none is emitted | `pf_OpService_OverallProblem_Listener.cpp` | **documentation drift**; the rules are gap-list rows 1 and 7 |
| **F4** | **`highs` is mip-capable, is legal at `resourceSubproblem`, and is absent from the document-level integer-recourse refusal list**, which names `cbc`, `symphony` and `dip` only. Not a defect -- `pfe004h` runs highs there deliberately, and the compiled-model check is the authoritative one -- but the document proxy is weaker than a reader of `benders_binding.md` s7.2 would expect | `pf_ProblemInput.cpp:3601-3604` vs the snapshot's `highs.backend.caps.mip: true` | **reported**; gap-list row 10 |
| **F5** | **The per-service-id narrowing is a SUBSTRING search.** A service id that is a substring of another id in the same collection would narrow to the wrong entry. No fixture id overlaps, so the hazard is real and unexercised | `pf_OpService_OverallProblem_Listener.cpp:855` | **latent, unexercised** |
| **F6** | **The committed capability snapshot differs from what this build generates**, by exactly the cuOpt probe fields (`executable` and `retiringPass`). This is the drift guard working as designed and is asserted as such, not a defect. Recorded because AG3's corpus must not key on a probe-dependent field | `promptpack/capabilities/generated_capability_snapshot.json`; `pf_PromptPack_Conformance`'s DRIFT GUARD check | **by design**; a constraint on AG3 |

**No finding produced a source edit and none is a stop condition.** F1 and F2
are AG1's to repair under its own grant; F3 through F6 are recorded for the
pass that owns the file.

### 4.5 What AG0 does not claim

* **No lane was run**, no `pf` verb was invoked, and no GPU environment was
  used. AG0 is a docs-only pass under case law 14: the build and the full
  ctest were run and the lane matrix was not.
* **No rule in the conventions memo was measured by running it.** Each is read
  from the code that enforces it, with the enforcing lines quoted. A rule the
  memo classes UNCHECKED is unchecked in the files this pass read; it is not
  proved unchecked everywhere.
* **The extraction boundary and the parity mechanism are PROPOSALS**, derived
  from greps that are reproduced in the survey so the derivation can be
  checked. The AG1 review pins them.

---

## 5. PASS AG1a -- what it ADDS

AG1a is an EXTRACTION pass with a fixture. It adds **no reviewer, no refusal
and no rule**: every row of section 3 stays `planned`, section 3.2's registry
stays empty, and nothing in any refusal-inventory test moved. What it changes
is WHERE the staging rules live, and it proves the change by re-capturing the
runtime's own bytes and finding them identical.

The full record is [`staging_units.md`](staging_units.md); the goldens'
provenance is
[`tests/fixtures/staging_parity/README.md`](../../tests/fixtures/staging_parity/README.md).

### 5.1 The ORDER was the argument

Normative, and recorded here because it is the only part of this pass that
could not be redone afterwards:

```
T1 the dump hook  ->  build  ->  T2 capture (TWICE)  ->  T3 the extraction
   ->  T4 tests  ->  T5 CMake  ->  build  ->  T6 the proofs
```

**The goldens were frozen BEFORE any staging code was extracted.** Capturing
them afterwards would have proved the extraction against itself. The two
pre-extraction captures were byte-identical to each other, and the
post-extraction re-dump was byte-identical to the frozen tree, case by case:
`flat_pf002` 33 files, `nested_pf003m` 36, `resource_pf004b` 8,
`mixed_pf005x` 15.

### 5.2 What moved

| From | To | Callers now |
|---|---|---|
| listener `:488-523`, `:526-571`, `:663-664`, `:854-867` -- the include strip, the marker strip, the preface, the Z16 narrowing | `pf_ZimplStaging` | the OverallProblem listener |
| builder `:97-132` `stubSourceOf()`, `:142-182` `declaredVariableNames()` | `pf_ZimplStaging` (the first **DELETED** at its old site) | `pf_ProblemGraph_Builder` |
| `pf_RmpService_Solver_Manager.cpp:185-770` -- `genBlockFile()`'s whole body | `pf_BlockPlan` | `genBlockFile()`, now an adapter |

`pf_SubService` calls neither unit and links neither. `pf_App` gains
`pf_ZimplStaging.cpp` only, because the graph builder it already compiles calls
it; **`pf_App` still does not link `pf_zimpl_compiler`**, which is AG1c's cost
to pay.

### 5.3 The findings, dispatched

| # | Status at AG1a |
|---|---|
| **F1** -- `stubSourceOf()` is a second implementation and disagrees | **REPAIRED.** Deleted from the builder in favor of the unit. The unmatched-marker divergence is resolved by REPORTING: the unit returns a status, the listener still abandons the distribution, the builder still carries on. No behavior on VALID input changed |
| **F2** -- a character used as an erase length | **REPAIRED BY CONSTRUCTION.** Both branches erase to end, which is what the accident produced and what the builder already did |
| **F3** -- TBD comments promising checks that do not exist | **REWRITTEN** at listener `:484-487` to state what the code does and to name the missing checks as gap-list row 7. The `:925-927` TBD is AG1b's |
| **F5** -- the narrowing is a SUBSTRING search | **PRESERVED AND PINNED.** Named in a comment at its site and asserted as TODAY's behavior by two cases in `pf_ZimplStaging_Tests`. Not fixed; that belongs to the pass that owns the rule |
| **F4**, **F6** | untouched, as recorded at AG0 |

### 5.4 Two findings ADDED by this pass

| # | Finding | Where | Severity |
|---|---|---|---|
| **F7** | **The committed `M_rmp.block` is not byte-faithful to `genBlockFile()` output.** It differs in exactly two ways and no other byte: the generator ends each row list with a trailing space (`"<row> \| \n"`) and the fixture does not, and the generator emits block records in a local `unordered_map`'s iteration order (block 1 before block 0 for these ids) while the fixture is sorted ascending. Both point at the N2c REGENERATION recorded in `mid_node_runtime.md` s4b.1, which was not a capture. The block-to-rows ASSOCIATION -- which is what `pf_MidPricing` reads -- is correct | `tests/fixtures/pf003m/M_rmp.block` vs `pf_BlockPlan` | **recorded, not repaired.** The fixture is out of R13's reach. The discrepancy is asserted exactly, in both directions, by `pf_BlockPlan_Tests`, so any OTHER change to the generator fails. `tests/fixtures/pf002_Pf.block` IS byte-faithful and is asserted byte-equal |
| **F8** | **The runtime defines no total order over a lane's compile units.** They are issued by INDEPENDENT service processes, concurrently; the capture's `request.txt` modification times tie in groups and the group that came first differed between two runs of `nested_pf003m` while every byte stayed identical. So `case.env`'s `unit.<k>` lines are a stable ENUMERATION, not a wire order, and say so | `tests/fixtures/staging_parity/*/case.env` | **recorded.** Block ORDER, which IS a real ordering, comes from `pf_RmpService_Rmp_Listener.cpp:179-193` and is AG1b's subject |

### 5.5 What AG1a does not claim

* **No rule is checked that was not checked before.** The units enforce
  exactly what the code they were extracted from enforced, with the same
  messages and the same categories and codes.
* **The `.block` ORDER is not reproduced by anything new.** It is still
  assigned by arrival order in the wire listener, which this pass did not
  touch. A checker that wants byte-equal `.block` output must run the same
  hierarchy walk, and that walk is AG1b.
* **The goldens prove STAGING, not solving.** They are the compile REQUESTS.
  What the compiler then does with them is `zimpl_parity`'s subject.

### 5.6 AG1a landed as TWO commits

**AG1a is `65a571a` plus the C5-resolution commit that follows it, and the
second one is not optional.** `65a571a` carried every deliverable -- the hook,
the goldens, the two units, the two test targets, the CMake and the docs -- and
its message named an `enc_gate` manifest-verified exemption and an in-tree
`ag_matrix.sh` that **land in the second commit, not the first**. The reason is
worth recording rather than smoothing over: AG1a closed at AMBER because
`enc_gate.sh` judged four `staging_parity` goldens by a non-ASCII byte DELTA
and they faithfully reproduce a UTF-8 em dash from tracked `app/Pf_002.zpl`.
Committing the goldens made that AMBER disappear on its own, because the gate
only reviews files modified against HEAD and the goldens were now AT HEAD --
**the gate was bypassed by a commit, not satisfied by one.** The second commit
resolves it properly: a file listed in a `MANIFEST.sha256` above it under
`tests/fixtures/` is judged by `sha256sum -c` against that manifest instead of
by the delta, which is a strictly STRONGER check for exactly those files -- it
catches an ASCII-only tamper that the delta rule cannot see at all -- while
every other file, and every golden directory with no manifest above it, is
judged exactly as before.

---

## 6. PASS AG1b -- what it ADDS

AG1b is the second half of the AG1a extraction. It adds **no reviewer, no
refusal and no rule**: every row of section 3 stays `planned`, section 3.2's
registry stays empty, and nothing in any refusal-inventory test moved. What it
changes is WHERE the staging ORDER lives, and it proves the change the same way
AG1a proved the text rules -- against goldens the runtime wrote before the code
under test existed.

The full record is [`staging_plan.md`](staging_plan.md). **Two AG1b reports
exist and both are cited here:**

| Report | Outcome |
|---|---|
| `~/pf_run_reports/ag_pass1b_20260817T083515Z.md` | **RED -- STOPPED at the T3 premise.** Rev 1. It changed no file |
| `~/pf_run_reports/ag_pass1b_20260817T094620Z.md` | this pass, Rev 2 |

### 6.1 The Rev 1 STOP, and the ruling that resolved it

Rev 1 stopped where its own instructions told it to. `pf_StagingPlan` was to be
DDS-free AND to take the reconstructed graph types, and those two are mutually
exclusive as the headers stand. Measured, not argued:

```
$ g++ -std=c++17 -fsyntax-only -I<repo> <one-line TU including each header>

pf_ZimplStaging.h           COMPILES  -> DDS-free to include   (AG1a's control)
pf_BlockPlan.h              COMPILES  -> DDS-free to include   (AG1a's control)
pf_Graph.h                  FAILS -> pf_Rmp_Module.h:9: ace/Log_Msg.h not found
pf_Rmp_Module.h             FAILS -> same
pf_Subprob_Module.h         FAILS -> same
pf_DataCollection_Module.h  FAILS -> same
```

The review ruled **Option B**: the plan is DDS-free over a plain-`std` VIEW,
and ONE thin adapter builds the view from a `pf_Graph*`. **The adapter IS the
walk.** That keeps the campaign's real invariant -- the RULES live where a test
can reach them without a constellation -- and puts the DDS taint in a unit that
decides no byte.

This is the second time this campaign has met the same wall from a different
side. AG1a: *"what kept the function where it was is the enclosing HEADER"* --
a header problem wearing a logic problem's clothes.

### 6.2 What moved

| From | To | Callers now |
|---|---|---|
| listener `:303-460` -- the RMP hierarchy walk, the mid resolution, the levels, the publish order | `pf_StagingPlan_Graph` (DDS-tainted; the ONE walk) | the OverallProblem listener, `pf_App` |
| listener `:462-1018` -- the per-child assembly, the preface decision, the narrowing, the master's data accumulation, the association order | `pf_StagingPlan` (DDS-free, over the view) | the OverallProblem listener, `pf_App` |
| `pf_ZimplSeam::dumpRequest`'s format, `dumpSanitizedName`, `dumpWriteFile` | `pf_StagingDump` (DDS-free, compiler-free) | `pf_ZimplSeam` (now an adapter), `pf_App` |

The listener went from **1083 lines to 804** and is now an EXECUTOR: it
allocates, stamps, associates in plan order, publishes and records the
distribution.

```
$ git grep -c "pf_ZimplStaging::" -- pf_OpService_OverallProblem_Listener.cpp
0
```

`pf_App` gains `pf_StagingPlan.cpp`, `pf_StagingPlan_Graph.cpp` and
`pf_StagingDump.cpp`. **It still does not link `pf_zimpl_compiler`** -- it
writes a compile request, it does not compile one -- which remains AG1c's cost
to pay.

### 6.3 The ORDER was the argument, again

```
T1 the shared writer + blocks.txt  ->  build  ->  T2 goldens (re-dump four,
   capture the fifth TWICE)  ->  T3 the plan and the executor  ->  T4 the flag
   ->  T5 the harness and the targets  ->  build  ->  the proofs
```

**The four AG1a golden trees were re-dumped BEFORE the walk moved**, through
the extended hook, and `diff -r --exclude=blocks.txt` printed nothing on any of
them. Only then were `blocks.txt` and the new case added. Doing it the other
way round would have proved the extension against the extraction.

### 6.4 `blocks.txt` -- the order, captured

A golden here is a PRE-COMPILE request. It has no `.block` file and
`request.txt` has no field for a block number -- but block numbers are the
ORDER this pass exists to reproduce, so the order gets its own artifact:
`blocks.txt`, master units only, one `<serviceId> <block>` line per associated
child, ascending block, empty when a master associated none.

**`request.txt` does not change**, so every AG1a golden byte survives by
construction rather than by inspection. Counts: `flat_pf002` 1,
`nested_pf003m` 2, `resource_pf004b` 1, `mixed_pf005x` 2, `flat_pfe001` 1.

The numbering is `pf_RmpService_Rmp_Listener.cpp:179-193`'s and is not sorted:
`nested_pf003m/1048_rmp/blocks.txt` reads `10048 0` then `10038 1`.

### 6.5 The fifth case

`flat_pfe001`, added because `flat_pf002` is the legacy `.ini` lane and submits
no problem document, so the flat shape had no projection-side case at all.
Three bindings, **3 of 3 EXPLICIT**; captured twice into two scratch trees and
byte-identical, module ids included. `flat_pf002g` was considered and rejected
on measurement: `examples/Pf_002.problem.json`'s four bindings all use `query`
placement, which mints different service ids on a later run.

### 6.6 Findings

| # | Status at AG1b |
|---|---|
| **F9** *(new)* | **`ovrSourceCode` is DEAD and the master compiles its source UNSTRIPPED.** The listener built an include-stripped, child-appended text and never read it again; it never called `setRmpSourceCode()`. `nested_pf003m/1038_rmp/sources/Pf.zpl` still carries `include "Sub_01.zpl";` and Zimpl resolves it from the associated files in the same request. **RECORDED, and the drift REPAIRED**: `authoring_survey.md` s4.1's carriage table said the opposite and now carries an additive addendum correcting it. The dead accumulation went with the rest of the walk |
| **F3** | **CLOSED.** AG1a rewrote the first two TBDs; the `:925-927` TBD -- "when parsing through the MPS file, if this condition is found, an error is generated" for a row spanning two subproblems -- was inside this pass's granted region and is rewritten to say that no such check exists anywhere in the tree and to name it as gap-list row 1 and planned entry **G1** |
| **F5** | **STILL PRESERVED AND STILL PINNED.** The narrowing is the plan's now; the substring hazard is asserted in both directions by `pf_StagingPlan_Tests` as well as `pf_ZimplStaging_Tests` |
| **F8** | **ANSWERED for block order.** AG1a recorded that the runtime defines no total order over a lane's compile units. It defines one over BLOCKS, and `blocks.txt` now captures it |
| **F1, F2** | repaired at AG1a; untouched |
| **F4, F6, F7** | untouched, as recorded |

### 6.7 What AG1b does not claim

* **No rule is checked that was not checked before.** The plan enforces exactly
  what the callback enforced, with the same messages, categories and codes.
* **The walk is not unit-tested and this pass does not pretend otherwise.**
  `pf_StagingPlan_Graph` needs a `pf_Graph`, which needs the whole OpenDDS
  toolchain. It is judged END TO END by `pf_StagingParity` and
  `pf_StagingRedump`, and `blocks.txt` is what makes its ORDER checkable.
* **The two solver managers still assemble their own requests.** The plan
  reproduces those rules; `pf_StagingRedump` guards against drift; unification
  is a follow-up.
* **The goldens still prove STAGING, not solving.** They are the compile
  REQUESTS.
* **`pf spec validate` cannot reach `--dump-staging`.** `pf_Cli.cpp` and the
  conductor's argv literal are untouched, by design.

### 6.8 PASS AG1b

ctest **44/44** (`pf_StagingPlan` 85 checks, `pf_StagingParity` 4 PASS +
1 SKIP, `pf_StagingRedump` 5 PASS, all byte-identical); the 31-lane CPU matrix
byte-stable and EQUAL to the FR anchors 31 of 31 at both ends; the gated four
identical; `pf_ZimplStaging` 56, `pf_BlockPlan` 29, `pf_Catalog` 625,
conformance 51, engines inventory 171; `enc_gate` RC=0; the schema unchanged
against `fr-complete-v1`.

---

---

## 7. PASS AG1c -- what it ADDS

**AG1c is the first pass of this campaign that ADDS BEHAVIOR.** AG0 surveyed,
AG1a and AG1b moved code and proved by re-dump and by parity that not one staged
byte changed. This pass adds `pf_App --dry-run --deep` -- the reviewer core --
which COMPILES every staged unit in-process through `pf_ZimplSeam::compile()` and
turns each failure into a stable CODE and a JSON Pointer. It is the pass that
fills section 3.2's registry, which was empty from AG0 until now.

The full record is [`deep_flag.md`](deep_flag.md). **Two AG1c reports exist and
both are cited here:**

| Report | Outcome |
|---|---|
| `~/pf_run_reports/ag_pass1c_20260817T104645Z.md` | **AMBER -- STOPPED at T2(a).** Rev 1. It built and verified T1, then measured a plan-premise failure and reverted the tree to HEAD bytes, changing no file |
| `~/pf_run_reports/ag_pass1c_20260817T114235Z.md` | this pass, Rev 2 |

### 7.1 The Rev 1 STOP, and the ruling that resolved it

Rev 1 stopped where its own instructions told it to. T2(a) required EVERY fixture
document a lane submits to PASS `--deep`, and one cannot:
`tests/fixtures/wb002/Wb_002_query.problem.json`, which the
`run_workbench.sh --scenario wb-discover` lane submits, uses `query` placement on
all four of its bindings. A dry run cannot resolve a query placement, and the
tree says so in the block that mints the substitutes:

> ```
> // Query placements have no resolved IDs in a dry run. Substitute
> // clearly-labeled placeholders so the projection can still be built
> // and printed; explicit placements are honored for real, so a fully
> // explicit definition dry-runs to exactly the graph it would publish.
> std::uint64_t placeholder = 900000000000000001ULL;
> ```

**The contrapositive is the finding: a query definition does not dry-run to the
graph it would publish**, so a reviewer that compiled that graph judged units
keyed by `9000000000000000NN` against data files keyed by real ids. Rev 1 proved
the cause rather than inferring it -- the same models, the same data and the same
topology with only the placements rewritten to explicit real ids compiled rc=0
with empty stderr -- and stopped, because the answer changed T1's code, T2's
criterion, T3's fixture set and this ledger's rows.

**The review ruled:** `--deep` REQUIRES resolvable service ids. On any document
with a `query` placement it REFUSES WITHOUT COMPILING, one item per query-placed
binding, code `placement.deep_requires_explicit`, and the live-registry lift is
ledgered rather than built. T2(a)'s criterion became a three-way one: every
fixture document either PASSES with stdout `cmp`-identical to flag-off, or is
refused BY THE CODEC before deep as today, or is refused with EXACTLY
`placement.deep_requires_explicit` at its query bindings. Rev 2 measured 32 of 32
in that shape.

This is the third time this campaign has been made to state a premise it had
assumed. AG1a: *"what kept the function where it was is the enclosing HEADER."*
AG1b: DDS-free and takes-the-graph are mutually exclusive. AG1c: a dry run's
graph is not always the graph that would be published.

### 7.2 What it adds

| Piece | What it is |
|---|---|
| `pf_DeepCheck` | the reviewer core. **DDS-FREE** -- it takes the PLAN, not the graph -- so `classify()` is reachable from a `unit;fast;public` target. Compiled into `pf_App` only |
| `pf_Submit_Flow.cpp` | `--deep` on `parseArgs` / `selectsGeneralizedPath()` / `printUsage()`; the stage at `--dump-staging`'s position; the query-placement rule; and F-D applied |
| `pf_Cli.cpp`, `pf_Conductor.cpp` | `pf spec validate --deep`, with the absent-flag argv byte-identical |
| `CMakeLists.txt` | **`pf_App` finally LINKS `pf_zimpl_compiler`** -- the edge AG1a and AG1b both recorded as "AG1c's cost to pay" |
| `tests/fixtures/deep_adversarial/` + `tests/tools/deep_inventory.sh` | ctest `pf_DeepInventory`: six cases, each asserted by CODE **and** POINTER through the real binary |
| `tests/e2e/run_spec_validate_deep.sh` | ctest `pf_SpecValidateDeep`: the pass-through, real CLI + real conductor, 13 checks |
| `tests/unit/pf_DeepCheck_Tests.cpp` | ctest `pf_DeepCheck`: the classifier, whose four rules were read off three REAL diagnostics |

**The ORDER OF AUTHORITY is the codec's.** `--deep` runs only after codec and
projection succeed; a codec refusal is printed exactly as today and the reviewer
is never entered. That is not argued, it is measured as an ABSENCE by
`control_marker_codec` -- and that same case is the FIRST PIN anywhere in the tree
for the codec's own `zimpl.marker_pairing`, which Rev 1 found emitted and asserted
by nothing.

### 7.3 The byte claim, and its one honest limit

**With the flag off, this build is the previous build.** `pf_App --dry-run` and
`pf_App --dry-run --deep` on `Pf_e001.problem.json` produce `cmp`-identical
stdout at **13283 bytes** -- AG1b's own recorded figure -- with stderr identical
at 0 bytes; all 27 passing fixture documents are `STDOUT_IDENTICAL`; all 4
codec-refused ones are `STDOUT_IDENTICAL`; `pf spec validate` without the flag
emplaces nothing and the conductor's argv is unchanged.

**The limit, stated rather than left to be found:** a `--deep` failure returns
before the compatibility verdict is printed, so on a FAILING document stdout is
SHORTER than flag-off. The claim is about documents that PASS, and the sweep
records `STDOUT_DIFFERS` for exactly the refused ones instead of hiding it.

### 7.4 Findings

| # | Status at AG1c |
|---|---|
| **F-2** *(new, AG3)* | **All six prompt-pack example documents FAIL `--deep`, and the reviewer is RIGHT about them.** An INLINE master gets no entry file name: the graph builder sets the RMP source-code FILE only for a `File` source (`pf_ProblemGraph_Builder.cpp:818-826`), so an all-inline master reaches the compiler with an empty `entryFileName` and the facade rejects the request before Zimpl runs. **This is a RUNTIME property, not a reviewer artifact** -- `pf_RmpService_Solver_Manager.cpp:1471-1474` derives its own `entryFileName` from the same accessor the plan uses at `pf_StagingPlan_Graph.cpp:233`. AG2 decides whether that is a codec refusal, a builder default, or a documented pack constraint (plan item A15); AG3 rebuilds the examples. **No pack byte was edited** |
| **F-3** *(new, AG3)* | **Four of six pack examples additionally fail because they carry NO constraint markers**, so `stubSourceOf()` strips nothing and the master's whole declaration block is prefaced to each child -- `Name "dispatched" already in use`. That is Z13 not being applied by the examples |
| **F-5** | **CLOSED at AG1c.** Rev 1 recorded that `zimpl.marker_pairing` was emitted and pinned by nothing. `pf_DeepInventory`'s `control_marker_codec` is its first pin, and it pins the code AND the pointer |
| **F-8** *(new)* | **The conductor's `refusals` array cannot carry a report line.** Its filter matches `ERROR` / `WARNING` / `refus` / `not executed`, and a report line reads `error [code] pointer: message` -- lowercase. Measured side effect: on `Pf_e001` the array instead picks up two model COMMENT lines containing the word "refuses". The lane asserts on `logPath` instead; widening the filter was outside this pass's grant |
| **F-9** *(new)* | **The optional capability field was DECLINED on a measurement.** `pf_PromptPack_Conformance`'s drift guard fails any difference outside the cuOpt probe fields (*"the drift is OUTSIDE cuopt -- no probe can explain it"*), and the committed snapshot is AG3's to regenerate, so adding a top-level `validate` key would have turned a green target red |
| **F-10** *(new)* | **`spec.validate` writes every validation to one log path.** `<runRoot>/validate.log` is removed and rewritten per call, so the `logPath` two invocations return is ONE path. A caller that wants to keep a log must copy it |
| **F-D** | **APPLIED.** The round trip's swallowed stdout is routed to stderr on failure |
| **F-E** | **RULED and applied.** The reviewer got its OWN targets; `pf_StagingParity` stays a pure staging oracle and was not extended |
| **F-A, F-B, F-C** | untouched, as recorded at AG1b |
| **F1, F2** | repaired at AG1a; **F3** closed at AG1b; **F4, F6, F7, F9** untouched |

### 7.5 What AG1c does NOT claim

* **It adds no conformance rule.** Every `zimpl.*` row G1-G11 of 3.1 stays
  `planned` for AG2. The reviewer reports what the COMPILER said; it checks no
  authoring convention of its own, and the four codes it registered are all
  document-error or capability codes rather than rules.
* **It retires nothing.** Every prior ratchet pin re-ran byte-unmodified.
* **`zimpl.staging_failed` is unreachable today.** It is pinned as an ABSENCE and
  kept because the plan can report the status.
* **It does not resolve placements.** A query-placed document is refused, not
  judged. The live-registry lift is ledgered.
* **No schema byte, no fixture model or document, no golden, no assert or lane
  script, no pack file and no CSV row was edited.**

### 7.6 PASS AG1c

ctest **47/47** (`pf_DeepCheck` 25 checks, `pf_DeepInventory` 6 cases,
`pf_SpecValidateDeep` 13 checks, `pf_StagingParity` 4 PASS + 1 SKIP,
`pf_StagingRedump` 5 PASS, `pf_StagingPlan` 85, `pf_ZimplStaging` 56,
`pf_BlockPlan` 29, conformance 51, engines inventory 171); the 31-lane CPU matrix
byte-stable and EQUAL to the FR anchors 31 of 31 at both ends; the gated four
identical; `enc_gate` RC=0; the schema unchanged against `fr-complete-v1`; the
flag-off stdout `cmp`-identical at 13283 bytes.

**`pf_Catalog` MOVED, 625 -> 690, and the move is stated rather than absorbed.**
That target sweeps every `tests/fixtures/**/*.problem.json` and asserts a round
trip per document, so the five documents `tests/fixtures/deep_adversarial/`
adds are swept too: **690 = 625 + 5 x 13**, and 13 is the per-document check
count measured directly from `ctest -V`. No pre-existing check changed and the
target is green. **It also EARNED its keep during this pass**: it failed the
moment the fixtures landed, because `pf_Catalog_Tests.cpp:775-781` requires a
non-`wb00*` fixture's unresolved-reference set to be exactly the harness-staged
`Pf.zpl`, and the first draft of these documents named `Master.zpl` directly. The
documents were corrected to name `Pf.zpl` -- the convention every `pf00*`/`pfe00*`
fixture already follows -- and **the assert was not touched**, which is the
outcome its own comment about `wb003` predicts: *"DISCOVERED BY THIS TEST, which
failed the moment the fixture landed."*

---

## 8. PASS AG2a -- what it ADDS

**AG2a makes an INLINE document executable.** AG1c's F-2 measured that all six
prompt-pack examples fail `--deep` because the graph builder set a module's
source-code file name only for a `File` source, so an all-inline master reached
the compiler with an EMPTY `entryFileName`. This pass fills in the two missing
`else` branches, authors the first all-inline fixture and runs it end to end.

The full record is [`inline_models.md`](inline_models.md). The pass report is
`~/pf_run_reports/ag_pass2a_20260817T130653Z.md`.

### 8.1 The two defaults

| The model | Its source-code file name |
|---|---|
| a **`file`** master or child | the bare basename of `source.file` -- **unchanged** |
| an **inline master** | **`Pf.zpl`** -- the name the RMP service hardcodes for its `Pf.tbl`/`Pf.mps` products, and the name every `pf00*`/`pfe00*` fixture already installs its root model under |
| an **inline child** | **`<modelId>.zpl`** -- the model's own key in `resources.models`, which is the name the MASTER receives the template under and therefore the name a master's `include` must match |

**Neither name is invented for this pass.** `<modelId>.zpl` is the rule the same
function has always applied to an inline DATA resource (`data->id + ".data"`),
finally applied to models; the asymmetry was the bug. Thirty lines of comment
and two `else` branches, purely additive, and **not one existing line changed**.

### 8.2 What it adds

| Piece | What it is |
|---|---|
| `pf_ProblemGraph_Builder.cpp` | the two `else` branches, and nothing else -- 30 insertions, 0 deletions |
| `tests/fixtures/pfi001/` | the first **ALL-INLINE** fixture. Both models inline, **no `.zpl` file anywhere**, three `file` data resources, oracle **8.0** hand-derived over all four option combinations in its README |
| `tests/e2e/run_inline.sh` + `assert_inline.sh` | the lane, modeled on `run_generalized.sh`'s pair. It INSTALLS NO MODEL FILE and scrubs `app/` of every `.zpl` before submitting, so "the runtime executed the document" is a property of the directory rather than a claim |
| `tests/tools/lanes.txt` | one appended line, `I1`. **The CPU matrix is 32 invocations from this pass on** |
| [`inline_models.md`](inline_models.md) | the rule, the two names, the include-by-model-id convention AG3 must teach, the T3 measurement and the pack table |

### 8.3 `zimpl.include_unresolved` was MEASURED and DECLINED

Plan decision A15 in action. Over every fixture document and all six pack
examples -- **52 master rows: 37 `OK`, 14 `VACUOUS` (no include at all, which is
where all six pack examples sit), 1 `UNRESOLVED`** -- the single violator is
`tests/fixtures/deep_adversarial/include_unresolved_master`, which violates **by
design** and is AG1c's own pinned case for the `include_unresolved` cause token.

Landing the rule in the codec would refuse that document before `--deep` was
entered and turn `pf_DeepInventory` red -- retiring a pin this campaign is
forbidden to retire. **So it did not land, `pf_ProblemInput.cpp` is untouched,**
and row G9 records `deep-only (measured)`.

A second measured fact for whoever revisits it: the rule is document-level and
`validateZimplContent()` is per-model with no view of the topology, so a future
`zimpl.include_unresolved` needs a placement in the semantic pass rather than
beside the marker rules.

### 8.4 The pack, re-measured -- CLASS A IS GONE

No pack byte was edited. **Not one `entryFileName rejected: logical name is
empty` line survives anywhere in the six runs**, and two examples now pass
`--deep` outright -- the first time any pack example has:

| Document | AG1c | AG2a |
|---|---|---|
| `mathematical_form/two_stage_capacity` | rc=4, class A | **rc=0 PASS** |
| `natural_language/two_workshops` | rc=4, class A | **rc=0 PASS** |
| `foreign_aml/ampl_blending` | rc=4, B + A | rc=4, **B only** |
| `legacy_zimpl/flat_depot` | rc=4, B + A | rc=4, **B only** |
| `patch/raise_iterations.base` | rc=4, B + A | rc=4, **B only** |
| `patch/raise_iterations.applied` | rc=4, B + A | rc=4, **B only** |

The four that still fail are **exactly** the four AG1c named under F-3 (no
`#@begin_constraints` markers, so the master's declarations collide with the
child's -- Z13 unapplied). **No new failure class appeared.** F-2 is CLOSED by
this pass; F-3 stands, and is AG3's.

### 8.5 `pf_Catalog` and the self-contained predicate -- RAISED AS F-12, RESOLVED BY RULING

**AG2a was AMBER on a measurement until the review ruled; it is now GREEN, and
both states are recorded rather than the second replacing the first.**

`pf_Catalog` sweeps every `tests/fixtures/**/*.problem.json` and asserts that a
fixture's unresolved-reference set is exactly the harness-staged `Pf.zpl` unless
the fixture is on a per-fixture self-contained list -- at HEAD `wb001`, `wb002`,
`wb003`. `pfi001` is the first ALL-INLINE fixture, so it has **no file-backed
model to leave unresolved** and its set is empty. The pass measured:

```
checks=703 failures=1
FAIL  round trip [pfi001/Pfi_001.problem.json]: the only unresolved reference is the harness-staged Pf.zpl
```

**690 -> 703 is +13, the budgeted per-document count.** The failure was never a
defect in the fixture -- the same target's own neighboring check reports *"every
one of the 3 referenced file(s) is accounted for"*. The predicate simply predated
the existence of an all-inline fixture.

**`tests/unit/pf_Catalog_Tests.cpp` is an ASSERT file, so the pass did NOT touch
it** and raised **F-12** instead. **The review then granted an R13 extension** for
exactly the one exemption term the test's own comment prescribes (*"the predicate
stays per fixture rather than becoming 'any wb*'"*), which is the same remedy W2,
W3 and W4 each used once for `wb001`, `wb002` and `wb003`:

```
+ // all-inline fixture (AG2a, plan A17): no file-backed model, unresolved set empty by design
+ contains(document.generic_string(), "/pfi001/");
```

**With that one term, `pf_Catalog` is `checks=703 failures=0`** and the check
takes the strictly tighter branch W2's own comment describes -- *"round trip
[pfi001/Pfi_001.problem.json]: the fixture is self-contained -- nothing is
unresolved"*. The product tree's link was a measured no-op (`ninja: no work to
do.`), so no lane binary moved and no matrix was re-run.

### 8.6 Findings

| # | Status at AG2a |
|---|---|
| **F-2** | **CLOSED.** The inline master's empty entry name is fixed at the builder, and class A is gone from all six pack examples |
| **F-3** | **stands, AG3's.** Four pack examples still collide on the missing markers |
| **F-12** *(new)* | **RESOLVED by review ruling.** `pf_Catalog`'s self-contained predicate had no term for an all-inline fixture. The pass raised it and left the assert byte-unmodified; the review granted an R13 extension for exactly one `contains(..., "/pfi001/")` term plus a one-line comment, as W2/W3/W4 added `wb001`/`wb002`/`wb003`. `pf_Catalog` is now **703/703** and ctest **47 of 47** |
| **F-14** *(new, minor)* | `deep_inventory.sh --pf-app` requires an ABSOLUTE path; a relative one yields rc=127 on every case with no diagnostic naming the cause |
| **F-15** *(new)* | **RESOLVED by review ruling.** This subsection's 8.5, 8.6 and 8.8 cells still read AMBER / 46-of-47 after the F-12 ruling landed; corrected to the measured state and cited to the addendum |
| **F-13** *(new)* | **Only `pf_App` compiles `pf_ProblemGraph_Builder.cpp` in `build/`.** The brief expected `pf_OvrService` to relink too; measured, `nm -C build/pf_OvrService` carries **0** `pf_ProblemGraph_Builder::build` symbols and `pf_App` carries 1. The graph is built app-side and published, so this is a correction to the premise, not a defect |
| **F-8, F-9, F-10** | untouched, as recorded at AG1c |
| **F-5, F-D, F-E** | closed/applied at AG1c; **F-A, F-B, F-C, F4, F6, F7** untouched |

### 8.7 What AG2a does NOT claim

* **It adds no conformance rule.** `zimpl.include_unresolved` was measured and
  declined; every other `zimpl.*` row of 3.1 stays `planned`.
* **It retires nothing**, and every prior pin re-ran byte-unmodified.
* **It does not fix the pack.** Four examples still fail `--deep`, recorded for
  AG3 rather than repaired.
* **No schema byte, no existing fixture, golden, assert or lane script, no pack
  file and no CSV row was edited.**
* **Made GREEN by the F-12 review ruling; see 8.5 and the ADDENDUM.**

### 8.8 PASS AG2a -- GREEN

The 31 inherited CPU lanes byte-stable and EQUAL to the FR anchors at both ends;
the 32nd lane `I1` RECORDED as this campaign's first AG-owned anchor at
`ab0fbc84b77edbe3`; the gated four identical; both parity targets byte-identical
against the AG1a/AG1b goldens; all six `deep_adversarial` pins re-run
byte-unmodified; `enc_gate` RC=0; the schema unchanged against `fr-complete-v1`.
**ctest 47 of 47, `pf_Catalog` 703 of 703.**

**The pass reported AMBER at 46 of 47 and was made green by a review ruling, not
by a re-run.** The sequence -- the raised finding, the ruling recorded verbatim,
the one-term diff, the no-op product link, and the re-run ctest -- is in the
report's **"ADDENDUM -- F-12 RESOLUTION"**
(`~/pf_run_reports/ag_pass2a_20260817T130653Z.md`), and s8.5 above records both
states rather than replacing the first with the second.

*No FINAL stamp. This ledger is open.*

---

## 9. PASS AG3 -- what it ADDS

A prose-and-fixtures pass under case law 14: the build runs and `ctest` runs
whole, and no matrix. **It adds no source file, no schema byte, no code and no
refusal**, and it retires nothing. What it adds is a corpus and the text that
makes the corpus true.

Full detail: [`corpus.md`](corpus.md), and the additive "As built at AG3" section
at the end of [`prompt_pack.md`](prompt_pack.md).

### 9.1 The defect it removes, measured three times before it

| Measured by | What it said |
|---|---|
| [`authoring_survey.md`](authoring_survey.md) s2.3 | all five pack examples TWO nodes, one boundary, `side_declaration` on a PRICE boundary where the runtime consumes nothing, and **not one mid** |
| [`deep_flag.md`](deep_flag.md) s8 | **all six example documents FAILED `--deep`** |
| [`inline_models.md`](inline_models.md) s5 | class A gone after AG2a, two passing, **four still failing** on `Name "dispatched" already in use` -- Z13 not applied |

The examples were valid documents the runtime could not execute, and the text did
not carry the rules that would have made them executable.

### 9.2 What it lands

**The corpus.** Ten freshly authored goldens, each a TRIPLE (request, response
envelope with `assumptions[]`, document), each ALL-INLINE, each with EXPLICIT
placement except one deliberate query-placed example, each master carrying
`#@begin_constraints`, every price boundary on `authoring_convention`, no `cuopt`
anywhere. All four executable shapes of `authoring_survey.md` s3.1 are covered:
flat price, nested price with a MID, flat resource, and the mixed factory shape.

**Every golden's verdict is a printed exit status.** Nine `rc=0` under
`pf_App --dry-run --deep`; the tenth `rc=4` with exactly
`placement.deep_requires_explicit` at each of its three query-placed bindings and
**no `zimpl.` line**, which is asserted as its own check.

**The pack text.** The core gained the Zimpl authoring invariants, the shape menu,
the agreement protocol, the two-gate workflow, the query caveat, the twelfth
clarification category and the `pf-hint` format. The repair protocol gained the
`zimpl.*` family -- all six codec marker codes, both reviewer codes, and each of
`zimpl.compile_failed`'s four `cause=` tokens -- and the deep gate's `placement.*`
refusal with its two repairs. `legacy_zimpl` had two pieces of advice REVERSED.

**The conformance suite.** **51 checks -> 111.** Three claims -> four. Every
document now runs against BOTH gates. Five new adversarials, one per reviewer
cause token plus the codec's marker rule. The six pre-existing pins are
**byte-identical** -- `EXPECTED.tsv`'s two new columns are optional, so a
three-column row means what it always meant.

### 9.3 Two things it MEASURED rather than assumed

**The reviewer really compiles these shapes.** A passing document adds nothing to
stdout, so `rc=0` alone proves nothing. Breaking golden 1's child template produced
three `zimpl.compile_failed` items; breaking golden 3's MID master produced one at
`rmp 1048 Pf.zpl`, which confirms both that a mid's own compile unit is reviewed
and that AG2a's `Pf.zpl` default applies to a mid master.

**The order of authority.** Every codec-gate adversarial produces **byte-identical
stdout with and without `--deep`** -- all seven, `cmp`-proved in the lane. AG1c
asserted this of one control case; it is now asserted of every codec-gate row.

### 9.4 What it does NOT claim, and one of these is the largest gap

* **NO GOLDEN WAS RUN, so no oracle here is measured.** Each document's
  `problem.metadata` carries a complete hand enumeration, and none has a runtime
  objective to agree with. The reason is a measurement:
  `tests/e2e/run_generalized.sh` does not accept a document path -- `PROBLEM_DEF`
  and `MODEL_SRC` are plain assignments with no environment fallback, its parser
  takes only `--domain`, `--inforepo-port`, `--timeout`, `--workdir`, `--keep`, and
  it installs its model from a FILE, which no all-inline golden has. A lane that
  takes a document path is the follow-up that closes this.
* **The pack still has not been evaluated against a model**, and the
  `natural_language` bundle is now FOUR TIMES the size of the one that never was.
  Every byte of the growth is prose or examples the conformance target does not
  read, so the suite's greenness cannot speak to whether it earns its length.
* **No G row is retired or adopted.** Every `zimpl.*` conformance row of s3.1 stays
  `planned` for AG2b, and s3.2's registry is unchanged: AG3 adopts no code because
  AG3 ships no refusal.

### 9.5 What this corpus hands AG2b

Recorded here because AG2b's mechanized rules must not turn it red.

* **G3, G4, G5 all PASS on all ten goldens** by construction -- the
  constraint-region rule, the `with card(...) > 0` guard and the mid's inner-ids
  rule are authored into every one. AG2b can develop against a corpus that already
  satisfies them.
* **G10 has a worked POSITIVE instance and no negative one.** Golden 5 flattens an
  AMPL `commission[u,b]` to scalar columns precisely because a coupling symbol may
  not contain a comma. AG2b owns the refusal and the adversarial.
* **G1 and G2 have neither.** No golden names a coupling row `sub*`, none leaves a
  sibling's columns alive, and no adversarial does either. AG2b authors both.
* **G9 stays `deep-only (measured)`.** Adversarial `a09_include_unresolved` is now
  a SECOND document that would be refused by the codec if the rule landed there,
  beside AG2a's `include_unresolved_master` fixture. Landing G9 in the codec would
  now retire two pins, not one.

### 9.6 PASS AG3

**ctest 47 of 47**, no target added or removed. `pf_PromptPack_Conformance` **111
of 111**, up from 51. `pf_Catalog` **703 of 703** -- the goldens live under
`promptpack/`, not `tests/fixtures/`, so the catalog count could not move.
`enc_gate` RC=0. The schema unchanged against `fr-complete-v1`; the committed
capability snapshot unchanged; no `.cpp`, `.h`, `.idl` or `CMakeLists.txt` byte
touched, proved by an empty source diff. NO MATRIX, per pass delta 1 and case
law 14.

---

## 10. PASS AG2b -- what it ADDS

**The campaign's first pass to ship a CONFORMANCE refusal.** AG1c shipped refusals
about what the COMPILER said; these are refusals about what the AUTHORING
CONVENTIONS say, read off the same compiled artifacts. It also ships the
instrument that pass AG3 recorded as its own largest gap, and that instrument
immediately produced this pass's largest finding.

Full detail: [`reviewer_conformance.md`](reviewer_conformance.md).

### 10.1 What it lands

**The document lane.** `tests/e2e/run_document.sh` plus `assert_document.sh`: any
deep-valid definition, inline or file models, run end to end from a document path
and a source root, with the constellation DERIVED from the document's own explicit
service ids. AG3's follow-up 1, closed. It is a TOOL and not a matrix anchor, and
it is deliberately absent from `lanes.txt`.

**Seven conformance rules, and the two that matter most are silent.** G1
(`zimpl.row_spans_two_children`) and G2 (`zimpl.objective_leaks_sibling_columns`)
are rows 1 and 2 of [`authoring_survey.md`](authoring_survey.md) s5's gap list --
the two the survey says "a lane may not catch at all", because a run that breaks
either completes, reports `optimal`, and gives the wrong number. Plus G3, the block
generator's own refusal surfaced at review time, both halves of the resource
path's symbol rule, and Z44's integer-recourse check.

**ONE IMPLEMENTATION, and it is plan decision A3.** The block rules CALL
`pf_BlockPlan::generate` -- the runtime's own routing -- on the reviewer's compiled
artifacts. `pf_BlockPlan.cpp` is unchanged by this pass, not one byte; the only
build change is putting it on the two targets that compile `pf_DeepCheck.cpp`.

**The coverage advisory**, which refuses nothing: `coverage.unproven_shape` at the
report's existing non-error severity, derived from `tests/e2e/coverage.tsv`'s nine
proven rows, matched PER DIMENSION rather than per row.

**`--no-advisories`**, on `pf_App --dry-run --deep` and on `pf spec validate
--deep`, following AG1c's `--deep` pattern exactly so the absent-flag argv is
byte-identical.

### 10.2 THE FINDING: three of AG3's four hand oracles are not what the runtime does

AG3 was explicit that its ten oracles were arithmetic claims and not claims about
the runtime. Four were run this pass. **One agrees.**

| Golden | Hand oracle | Measured | What the runtime said |
|---|---|---|---|
| 1 `flat_dw` | 11.0 | **11.0 -- AGREES** | `ASSERT PASS (document) -- 10 check(s)` |
| 3 `nested_price` | 6.0 | none, timed out at 294s | `transport.write_failed` at **round 59** on both of the mid's children |
| 4 `flat_benders` | 17.0 | **25.0** | `status=feasible`, `bestBound=15.0`, `gap=10.0`, *"The resource loop stalled: a full round added no cut while the bounds were still apart."* |
| 6 `mixed` | 7.0 | none, timed out at 295s | `solver.invalid_result origin=10058 ... the local subproblem solve failed` |
| 9 `flat_dw_engines` | 19.0 | none, timed out at 296s | the `clp` and `cbc` leaves answered **0** times; the `symphony` and `highs` leaves answered once each |

**NOT ONE GOLDEN BYTE WAS EDITED**, per R11, and this ledger does not decide which
side is wrong.

**THE LANE WAS CONTROLLED BEFORE ANY OF THIS WAS ATTRIBUTED TO A DOCUMENT**, and
the control is decisive: the tree's own nested and mixed fixtures, through the SAME
lane, reach their oracles in three seconds.

| Control | Shape | Oracle | Measured | Verdict |
|---|---|---|---|---|
| `pf003m/Pf_003.problem.json` | nested price, root + MID + 3 leaves | 5.0 | **5.0** | `agree=yes`, `RESULT: PASS`, 3s |
| `pf005x/Pf_005x.problem.json` | MIXED: price root, mid, resource leaves | 5.0 | **5.0** | `agree=yes`, `RESULT: PASS`, 3s |

So the lane runs a mid and runs the mixed shape. Goldens 3 and 6 are the variable.

### 10.3 Two independent instruments agreed, and that is worth recording

The coverage advisory raises `clp@priceSubproblem@1` on golden 6 and
`clp@priceSubproblem@1` + `cbc@priceSubproblem@1` on golden 9, derived from the
lane table with no knowledge of any run. Golden 6's failing leaf is the `clp` one.
Golden 9's two silent leaves are the `clp` and `cbc` ones. **The advisory said "no
lane has ever run this"; the lane then ran it and it did not answer.**

### 10.4 Two rules were DECLINED on measurements

**G4 is `undecidable at text level`.** The per-child id set name is author-chosen
(`subprob_ids` 67 sites, `inner_ids` 7, `line_ids` in golden 3), and Z31 is a no-op
on a flat topology, so the rule is conditional on the DATA rather than on the text.
Evaluating that condition IS compiling, which the reviewer already does.

**`zimpl.column_unblocked` is `unreachable by construction`.** A column's block
comes from the id in its OWN full name (`pf_BlockPlan.cpp:341-351`), so
`unblockedNames` is exactly the set of columns carrying no child id -- Z28's
master-owned set -- and the intersection the rule tested is empty. Measured against
an authored adversarial whose four child-indexed columns all came back blocked; the
case was then deleted rather than weakened.

### 10.5 The flag-off byte claim survived a real defect, because it was measured

The first sweep of this pass caught `pf_BlockPlan::generate` putting 417 bytes of
`Debug_Output` tracing on `pf_App`'s **stdout**, on a document that PASSES --
`pf_Globals.h:37` defines `Debug_Output` as `1` and the extracted generator
inherited `genBlockFile()`'s writes. The repair is AG1b's follow-up F-D applied
again: both streams captured for the duration of the call, discarded on success,
surfaced on failure. After it, `STDOUT_IDENTICAL` on all 20 documents that pass.

### 10.6 Findings

| # | Finding |
|---|---|
| **F-AG2b-1** | goldens 3, 4 and 6 disagree with their hand oracles; 9 did not finish. Diagnostics quoted in `reviewer_conformance.md` s3.2. The review owns which side is wrong |
| **F-AG2b-2** | `clp` and `cbc` at a price subproblem are unproven by any of `lanes.txt`'s 32 lanes, and are where goldens 6 and 9 fail |
| **F-AG2b-3** | `tests/e2e/coverage.tsv` and the table compiled into `pf_DeepCheck.cpp` agree today BY MEASUREMENT and by no automated guard |
| **F-AG2b-4** | proof (ii) of T4 -- a four-level document refused by the codec before `--deep` -- was NOT authored. The half that is proved is that the advisory is correctly silent on a proven depth |
| **F-AG2b-5** | `clp@priceSubproblem@1` IS exercised by a document COMPOSED AT RUNTIME inside the GATED `cuopt-smoke` lane, which is not one of the 32. The row is deliberately absent from the table so the advisory stays true for a CPU-only reader |

### 10.7 What AG2b does NOT claim

* **It does not adjudicate the golden disagreements**, and it edited no golden, no
  oracle and no `problem.metadata` byte.
* **`zimpl.recourse_cost_not_pure_feasibility` has never fired.** It is registered
  with an ABSENCE pin and ledgered `unreachable by control`, on AG1c's own
  disposition of `zimpl.staging_failed`.
* **No schema byte.** `pf_problem_input.schema.json` unchanged against
  `fr-complete-v1`.
* **No new report severity.** The report already carried a non-error one, so the
  grant's condition for editing `pf_ProblemInput.h/.cpp` was false and they are
  untouched.
* **`pf_BlockPlan.*`, `pf_StagingPlan*`, `pf_ZimplStaging.*`, `pf_ZimplSeam.*`, the
  listener, the two solver managers and every existing fixture, golden, assert and
  lane script are unchanged.** G3 needed the region text and got it from a local
  splitter in `pf_DeepCheck.cpp` that reuses `stripConstraintRegions`'s own marker
  literals and search order, so `pf_ZimplStaging.*` was not edited after all.
* **NO NEW MATRIX LANE.** `lanes.txt` is 32 and the document lane is not in it.

### 10.8 PASS AG2b

The 32 CPU lanes byte-stable at the 31 FR anchors and I1; the gated four identical;
the seven ENV_PROOF variables unset at both ends of both matrices. `pf_DeepInventory`
**16 of 16**. `enc_gate` RC=0. The schema unchanged against `fr-complete-v1`.

**State: landed 6035441.**

---

## 11. PASS AG2b2 -- what it ADDS

**The campaign's first pass to ADJUDICATE.** AG2b built an instrument and reported
what it saw; this pass took each of those observations, obtained an INDEPENDENT
answer, and decided which side was wrong. It also lands six codec refusals, the
Zimpl feature matrix, the deep validator's capability field and the drift guard
AG2b left open -- and it REFUTES one of AG2b's own proofs.

Full detail: [`reviewer_conformance.md`](reviewer_conformance.md) s8,
[`corpus.md`](corpus.md) s9, [`zimpl_feature_support.md`](zimpl_feature_support.md).

### 11.1 THE ADJUDICATION: every hand oracle is right, and four runtime limits are real

Each disputed golden was assembled MONOLITHICALLY and solved by two CLI solvers
from the tree's own vendor install -- CBC 2.10.13 and HiGHS 1.15.1, over
`zimpl 3.8` output. **All four printed the hand oracle:**

| Golden | Hand oracle | CBC | HiGHS | Classification |
|---|---|---|---|---|
| 3 `nested_price` | 6.0 | **6.0** | **6.0** | RUNTIME LIMIT |
| 4 `flat_benders` | 17.0 | **17.0** | **17.0** | RUNTIME LIMIT |
| 6 `mixed` | 7.0 | **7.0** | **7.0** | UNPROVEN PLACEMENT, then RUNTIME LIMIT |
| 9 `flat_dw_engines` | 19.0 | **19.0** | **19.0** | UNPROVEN PLACEMENT, then RUNTIME LIMIT |

**No golden's oracle was wrong and no golden's arithmetic was edited.**

### 11.2 GOLDEN 4 IS THE ONE OF FIRST IMPORTANCE, and the sentence holds

The Benders loop stalled with the optimum strictly between its own bound and its
own incumbent:

    "The resource loop stalled: a full round added no cut while the bounds were
     still apart. The incumbent is feasible but not proven optimal."
    status=feasible; objective=25; bestBound=15; gap=10; rounds=2

    15.0  <  17.0  <  25.0

**THE MECHANISM, quoted rather than inferred.** The master carries ONE epigraph
standing for the TOTAL recourse of all children (`benders_binding.md` s2.1, "a
CORRECTNESS rule"), but the decision to SEND a cut is taken per child against that
same total (`pf_SubprobService_Solver_Manager.cpp:3963-3968`). At round 2 theta
was 12, north's own recourse was 12 and south's was 10 -- each individually no
greater than theta, so BOTH sent `no_cut` -- while the SUM they jointly stand for
was 22, exceeding theta by exactly the 10.0 gap the master then reported.

**IT IS NOT THE SHAPE, and that was CONTROLLED.** `pf004b` -- the same integer
master, the same unbounded `pf_theta real >= 0`, the same one coupling row, the
same two `clp` children -- runs through the SAME lane to `objective=40.0
oracle=40.0 agree=yes status=optimal gap=0` in 3s, because at its terminal round
the children's recourse summed to 37 and theta was also 37. The condition is
numeric: `max_k z_k(y) <= theta < sum_k z_k(y)`.

### 11.3 The second family: a MID cannot report an infeasible inner problem upward

Goldens 3 and 6 are the same missing capability on two paths. Both documents exist
to teach that a lower level rules something out that the upper level would
otherwise buy -- which is exactly the case the runtime has no answer for. Golden 3
re-prices for 59 inner rounds and a DDS write then fails; golden 6's mid "refused
the inner resource campaign's solve" at iteration 3. Neither produces an objective.

### 11.4 `clp` and `cbc` at a `priceSubproblem` DO NOT ANSWER, measured three times

    engine=clp; role=price_subproblem_mip; status=not_solved
    engine=cbc; role=price_subproblem_mip; status=not_solved
    error [solver.failed] "The SYMPHONY engine refused the subproblem solve."

on golden 9's tanks 2 and 3, golden 6's `leaf_l`, and golden 7's both routes,
while `symphony` and `highs` report `optimal` on the same models. These are the
two triples AG2b's coverage advisory named before any of them had been run.
**Six placements were repaired; golden 7 went from not running at all to 14.0,
`agree=yes`.** The pack's shape menu no longer lists either engine at that role.

### 11.5 What it lands besides

**Six codec refusals** (G5, G6, G7, G8, G10, G11), each measured over 59 documents
and 73 master model bindings with ZERO violations before it was written, and each
pinned by code AND pointer. G9 stays deep-only, and the measurement says why.

**The Zimpl feature matrix**: 18 features x 2 positions, 35 documents, 35 deep
verdicts, 35 lane runs, 30 cells reaching their oracle. Its two refusals are named
mechanisms -- SOS at the solve, and a ranged constraint refused in a MASTER by
COIN-OR ("Range constraints are not yet supported") while the same row runs in a
leaf.

**`deepValidator` in `pf capabilities --json`**, a top-level boolean beside
`updates` and `commands`, with the committed snapshot regenerated by the binary
that answers for it.

**The `coverage.tsv` drift guard**, which failed on its first run and caught the
row this pass had just appended.

### 11.6 The ratchet refusals a document meets, and TWO OF THE FOUR ARE NOT WHAT THE CAMPAIGN THOUGHT

The pass was to make four ratchet refusals name `pf capabilities --json` and a
roadmap item. Measuring them first changed the answer:

| Refusal | Where it lives | Disposition at AG2b2 |
|---|---|---|
| hybrid downward paradigms | `topology.mixed_downward_paradigms`, `pf_ProblemInput.cpp` | **message landed** -- names `pf capabilities --json` and this section |
| a fourth level | *nowhere* | **NOT A REFUSAL.** `topology.depth_limit` is bounded by `maxTopologyDepth`, which is 64 and which `pf_App` never lowers. A four-level document was authored and exits **rc=0** at the codec and rc=0 under `--deep`. Its message now says so; the ADVISORY is what speaks about depth |
| a resource root over a price mid | a NOTE in `pf_ProblemGraph_Builder.cpp:1315` | **NOT LANDED** -- that file is R6-protected and no grant reaches it |
| a nested resource tree | the SAME note, same file | **NOT LANDED**, same reason |

### 11.7 Findings

| # | Finding |
|---|---|
| **F-AG2b2-1** | The Benders `no_cut` decision is per child against an epigraph that stands for the SUM. `pf_SubprobService_Solver_Manager.cpp:3963-3968`. Ledgered, pinned, NOT patched (ruling A18) |
| **F-AG2b2-2** | A mid cannot report an infeasible inner problem upward, on either the price or the resource path. Two fixtures |
| **F-AG2b2-3** | `clp` and `cbc` at a `priceSubproblem` never answer. Three documents, six placements |
| **F-AG2b2-4** | A flat DW campaign over FOUR leaves did not converge in 300s; every converging price document in the tree has one or two leaves. Cause not settled |
| **F-AG2b2-5** | A four-level topology is NOT codec-refused. AG2b's proof (ii) is refuted, and `reviewer_conformance.md` s5.7 is corrected by s8.2 rather than edited. **BH3-D SUPERSEDES THE SECOND HALF OF THIS FINDING, AND SO KIR-033's DEPTH STATEMENT.** "Not codec-refused" was recorded as an accepted-but-unrun depth; BH-S then found it was unRUNNABLE -- every depth >= 4 price topology HUNG, because a mid refused the all-zero reduced-cost vector its parent sends it (S-003) and because the monolith oracle re-namespaced the level-2 interface, so `--agree` could not have caught it (S-002). Both are fixed: `d4-dwdw-symphony/-highs/-mixedleaf`, `probe-d4-narrow-bottom` and all three `d5-dwdw-*` now reach their hand-enumerated optima in seconds. Depth is still not refused, which is what this row says; it is now also EXECUTED and CHECKED, which it did not say. **BH3-S012 extends that to depth 6 for the DW-over-Benders family only:** `d6-dwben-cbc-clp` (7.0) and `d6-dwben-highs-highs` (5.0) now reach their hand oracles in seconds, once the request/reply writers stopped composing KEEP_ALL with TRANSIENT_LOCAL and a 64-sample per-instance limit -- a composition that made 64 a lifetime write budget per master-child pair rather than a queue bound. The three depth-6 DW-over-DW configs also stopped hanging under the same edit: measured at HEAD their hang was the PRICING twin of the identical composition (`RETCODE_TIMEOUT` on the REDUCED_COSTS writer at the same per-instance boundary), and all three now match their hand oracles. That is an observation, not certification of the family -- the fractional-root refusals still appear in every run and the branching item is untouched -- see `docs/authoring/codes.md` |
| **F-AG2b2-6** | A ranged constraint in a MASTER ends the campaign: "COIN-OR ... Range constraints are not yet supported". The same row in a leaf runs |
| **F-AG2b2-7** | An `sos` declaration cannot be confined to a master -- it is not a `subto` row, so Z13 sends it to every child -- and the child's solve then fails |
| **F-AG2b2-8** | Regenerating the committed snapshot on a cuOpt-capable machine flips `cuopt.executable` to true and drops `retiringPass: E3`. The drift guard forgives it in both directions, but the pack's decision F6 prose reads oddly beside it. Recorded for the owner |

### 11.8 What AG2b2 does NOT claim

* **It does not fix any runtime limit.** Four are ledgered and pinned as fixtures;
  `pf_SubprobService_Solver_Manager.*`, `pf_RmpService_Solver_Manager.*` and
  `pf_ProblemGraph_Builder.cpp` are unchanged, per R6 and ruling A18.
* **It does not claim the four-leaf DW failure's CAUSE.** The leaf count is the
  difference the measurements leave standing, and that is all that is said.
* **It does not land G9**, and it does not claim G9 is undecidable.
* **It does not touch two of the four ratchet messages**, because they live in a
  protected file.
* **No schema byte**, no `pf_BlockPlan` byte, no `lanes.txt` byte, NO NEW MATRIX
  LANE, and no golden's arithmetic.

### 11.9 PASS AG2b2

The 32 CPU lanes byte-stable at the 31 FR anchors and I1; the gated four
identical; the seven ENV_PROOF variables unset at both ends. `pf_DeepInventory`
**23 of 23**. `enc_gate` RC=0. The schema unchanged against `fr-complete-v1`.

**State: in review.**

*No FINAL stamp. This ledger is open.*
---

## 12. PASS AG2c -- what it ADDS

**The campaign's first pass to hand a USER a proof.** AG2b built the instrument
that reports what the compiler said; AG2b2 adjudicated four disputes by
assembling four problems monolithically BY HAND and solving them twice. This
pass makes that hand method a tool, runs it over every recorded oracle in the
tree, and lands the manifest AG2 has carried as its severable last task since
AG0.

Full detail: [`monolith_oracle.md`](monolith_oracle.md).

### 12.1 THE HEADLINE: 34 of 34 recorded oracles reproduced from an assembled monolith

`pf_App --dry-run --deep --monolith <out.zpl>` writes ONE Zimpl model
equivalent to the decomposed problem. `tests/tools/monolith_oracle.sh`, ctest
`pf_MonolithOracle`, runs it over every document in the tree with a recorded
oracle, compiles the result with the tree's Zimpl and solves it with **both**
CBC 2.10.13 and HiGHS 1.15.1 -- the two solvers required to agree with each
other before either is compared to the oracle:

    every one of 34 assembled monolith(s) reproduced its recorded oracle
    MONOLITH_ORACLE_RC=0

Four shapes: **flat DW** (17 documents), **nested DW** (9), **flat Benders**
(5), **mixed** (3). AG2b2's own four hand assemblies are the last four rows and
the tool reproduces all four -- 17.0, 19.0, 6.0, 7.0.

**No oracle anywhere in the tree was edited, and none was invented here.** Every
value in that table is transcribed from an assert script's `ORACLE`/`ORACLE_OBJ`
or from the golden's own `problem.metadata.expectedObjective`.

### 12.2 THE MIXED SHAPE WAS SEVERABLE AND IS NOT SEVERED, because it is not a rule

The plan scoped flat DW, nested DW and flat Benders, with the MIXED shape
severable. It needed no rule of its own. One sentence composes the other two:

> **A resource child's objective enters the monolith IF AND ONLY IF ITS
> PARENT'S OBJECTIVE DID.**

A mid's own objective is dropped by the price rule (an inner campaign replaces
it with the reduced costs arriving from above); its children's recourse cost is
what its epigraph stood for, so that goes with it. That is Z46 -- "a price
parent over a resource child is composed only with PURE-FEASIBILITY recourse"
-- arrived at from the other side, and it needs no compiled coefficient to
evaluate. pf005x reaches 5.0 and golden 6 reaches 7.0 on both solvers.

### 12.3 THE MEASUREMENT THAT MATTERED, and it produced a CHEAPER WRONG ANSWER

The nested rule was decided by measurement rather than by reading. Two of them:

* **the root's unit is not enough.** It carries the MID's template but not the
  mid's own inner rows, because the mid compiles those in a unit of its own.
  Every master unit is merged, root first;
* **an interface column must keep its spelling.** An earlier draft namespaced
  every column a non-root unit declares, which severs the very links the
  decomposition is made of. **Golden 3 then answered 4.0 against an oracle of
  6.0** -- cheaper, plausible and silent, which is the exact failure shape this
  campaign exists to catch, produced by the instrument built to catch it.

The rule that came out of it is stated with the three exemptions that make it
correct (`monolith_oracle.md` s3): a column keeps its spelling when an ancestor
declared it, when it is a `parentSymbol` of a boundary this unit parents, or
when it is the epigraph.

### 12.4 THE PROTOCOL, RUNNABLE, and it names the runtime limit by itself

`tests/e2e/run_document.sh --agree`, on golden 4, measured this pass:

    objective=25.0
    oracle=17.0 agree=no
    monolith=17.00000000 solver=cbc agree=no
    INFO  agree: the MONOLITH reproduces the oracle 17.0 and the RUN
    INFO  agree: reported 25.0. That is the shape of a RUNTIME LIMIT.

That is AG2b2's hand diagnosis of F-AG2b2-1, printed by a script. The flag
GATES; without it not one byte of the lane's behavior changes. The
assemble/compile/solve step is NOT reimplemented in the lane -- it calls
`monolith_oracle.sh`'s ad-hoc mode against the source root the run just used --
because "two implementations, three behaviors" is the measured result this
whole campaign is removing.

### 12.5 What it lands besides

**`pf.coupling_manifest.v1`**, per compiled unit under `--dump-staging` when
`--deep` is also given: every symbol the compiled model declares with its full
name, its emitted name, its index, whether it is a coupling symbol and under
which key, the service and node that own it and its block; the blocks with
their column and row indices and their REDUCED-COST ORDER; and the boundary
declarations that touch the unit, with the side it is on. Schema
`pf_coupling_manifest.schema.json` at the repository root. **Nothing reads it**
(plan decision A5), and `pf_StagingParity` is untouched because it runs
`--dump-staging` WITHOUT `--deep`, so no manifest is ever written into a
directory its `diff -r` compares.

**The block map and the owner rule come from the runtime's OWN code.** The
manifest calls `pf_BlockPlan::generate()` -- plan decision A3, the same entry
point the conformance rules call -- and REPRODUCES Z22's first-in-file
substring scan rather than tightening it. It says what the runtime would do,
not what it ought to do.

**One refusal, `monolith.unsupported_shape`**, in a NEW code family. `zimpl.*`
is what the compiler said, `coupling.*` is what the declarations say, and this
is what the ASSEMBLER can express -- a statement about a tool, like
`placement.*`. Pinned by an adversarial that is a deep-clean fixture with
`binding` flipped to `lagrangian` and nothing else changed.

### 12.6 Findings

| # | Finding |
|---|---|
| **F-AG2c-1** | A MID's unit must be merged for a nested price monolith; the root's staged unit carries the mid's TEMPLATE but not the mid's own inner rows. Measured on pf003m and golden 3 |
| **F-AG2c-2** | Namespacing a non-root unit's columns unconditionally severs the interface and produces a CHEAPER WRONG ANSWER (golden 3: 4.0 against 6.0). The three interface exemptions are what make the rule correct, and they are stated rather than implicit |
| **F-AG2c-3** | The monolith objective for a resource boundary is `(master objective - c_theta * theta) + c_theta * sum of recourse costs` -- `benders_binding.md` s2.2's own UB formula, `c_theta` being the coefficient the root authors on `pf_theta` (1 in every document in the tree; the children's weight since TIDY-2, B66). Substituting `0` for the epigraph symbol rather than rewriting the objective keeps the author's expression shape, sign and coefficient |
| **F-AG2c-4** | `price_directed` + `lagrangian` is schema-legal, codec-legal and deep-clean, and reaches the assembler with no rule to meet. It is the one reachable case of `monolith.unsupported_shape` today |
| **F-AG2c-5** | Six documents in the tree have a recorded oracle the protocol can say NOTHING about, and none of it is this pass's doing: four carry unresolved placements (`--deep` refuses them, and `--monolith` requires `--deep`) and `pf001`/`pf002` have no `pf.problem_definition.v1` document at all |

### 12.7 What AG2c does NOT claim

* **It fixes no runtime limit.** F-AG2b2-1 is still open, still ledgered, still
  not patched. The two solver managers, `pf_ProblemGraph_Builder.cpp`,
  `pf_BlockPlan.*`, `pf_StagingPlan*.*` and the listener are unchanged.
* **It does not claim the assembler is right in general.** It claims 34
  documents, four shapes and two solvers. A shape outside those four is
  REFUSED, never approximated, and that is the whole content of the claim.
* **It does not claim `--agree` proves a document correct.** It proves the
  decomposition solved the same problem the monolith does. An oracle is what
  catches a document that models the wrong thing, which is why the table
  compares against oracles the assembler did not write.
* **It does not consume the manifest anywhere**, and it does not claim the
  manifest's shape is final. One producer, no consumer, by design.
* **No schema byte** against `fr-complete-v1`, no `pf_BlockPlan` byte, no
  `lanes.txt` byte, NO NEW MATRIX LANE, no golden's arithmetic and no oracle.

### 12.8 PASS AG2c

The 32 CPU lanes byte-stable at the 31 FR anchors and I1; the gated four
identical; the seven ENV_PROOF variables unset at both ends. ctest **50 of 50**
with `pf_MonolithAssembler` and `pf_MonolithOracle` added. `pf_DeepInventory`
**24 of 24**. `pf_Catalog` **1444 of 1444**. `enc_gate` RC=0. The schema
unchanged against `fr-complete-v1`.

**State: in review.**

---

## 13. PASS AG4 -- what it ADDS

**THE CALLERS AND THE EVIDENCE, the INSTRUMENTS half.** Forked from `ag/base` at
AG2c (`910a66c`). It adds prose, tools and questions and **not one byte of
source, schema, fixture, golden, lane or matrix**. It adds no refusal and
retires none, so section 3's registry is unchanged by this pass.

### 13.1 THE QUESTION, and why it could not be asked before

`prompt_pack.md` s7 said it at W5 and `corpus.md` s8 said it again at AG3: **the
pack has never been evaluated against a model.** Both passes were right to leave
it, because until now there was nothing to measure against. AG1c built the
reviewer, AG2b built the document lane and the coverage advisory, AG2b2
adjudicated every hand oracle in the corpus, and AG2c made the agreement protocol
runnable. Only with all four does the question have an answer that is not an
opinion:

> Does a model, given the pack's exact bytes and one request, produce a
> definition that passes the CODEC, passes `--deep`, and AGREES with its own
> assembled monolith when run?

This pass builds the instruments and writes the questions. **It runs no model,
and neither does anything else in this tree.** The evaluation is a HUMAN activity
performed outside the repository; the numbers land in the close memo at AG5.

### 13.2 What it lands

| Instrument | Where | What it is |
|---|---|---|
| **The authoring guide** | `docs/authoring/authoring_guide.md` | the first page a new author reads: what a problem definition is, the three routes, the two-gate loop with what each gate proves AND does not, unsupported versus unproven, the four known limits, the Zimpl feature RUN table, the inline naming defaults, explicit placement for `--deep`, engines by role, and a ten-step walkthrough of a first definition on golden 1's shape with a new story. Every claim carries a "Sources" footer naming the design memo it came from |
| **The code reference** | `docs/authoring/codes.md` | every codec and reviewer code, its pointer form and a one-line repair, generated BY HAND from s3.2's registry and the repair protocol, and marked as needing regeneration when the registry changes |
| **The agent skill** | `docs/authoring/agent_skill.md` | what a coding agent does when a user points it at the file: build the pack, draft the envelope, run both gates itself, repair per the repair protocol at most three rounds, optionally run `--agree`, then STOP and show the user the envelope and the verdicts. **OPT-IN BY PATH** (decision A12): no root `CLAUDE.md` and no `AGENTS.md` is created, and `docs/authoring/README.md` says "point your agent at this file" |
| **The scorer** | `tools/authoring_eval/score.sh` | reads `<generator>/<mode>/<request>/attemptN.json`, checks the envelope structurally, extracts `payload.document` (applying an update to a supplied base for a `patch_candidate`), runs the codec and `--deep`, and with `--agree` runs `tests/e2e/run_document.sh --agree`. Prints one table and one histogram and writes `summary.md` |
| **The protocol** | `docs/authoring/evaluation_protocol.md` | SS10 in operational form: fresh context per request, the pack's exact bytes plus the request body only, the raw response saved as `attempt1`, the report fed back VERBATIM, at most three repairs, every attempt saved, the human never edits a candidate, generators and dates recorded, and what the numbers do and do not describe |
| **The fourteen requests** | `tests/promptpack/eval/requests/` | one per mode-and-shape cell across five modes and three shapes, each with a header, an answer key that is never sent, the request body between two markers, and a "what the scorer will check" table |

One additive line in `promptpack/core/core_protocol.md` points at
`docs/authoring/`. **That is the entire change to the pack**, and both assemblers
read the same file, so the byte-stability claim is unaffected.

### 13.3 EVERY ORACLE IN THE FOURTEEN WAS REPRODUCED BEFORE THE REQUEST WAS WRITTEN

All fourteen carry a hand oracle -- `via_agree` appears nowhere in
`MANIFEST.tsv`. Each instance was sized so a complete enumeration is small, and
each was independently enumerated exhaustively: **fourteen hand derivations,
fourteen agreements, and every optimum UNIQUE**, which was checked rather than
assumed because a tied argmin makes an oracle a weaker check than it looks.

PA-1's reference definition -- a three-leaf all-inline bakery this pass authored,
supplied inside the request so the request is self-contained -- was measured
twice over:

```
$ pf_App --problem bakery.problem.json --source-root . --dry-run --deep
rc=0                                   (and no advisory)

$ tests/tools/monolith_oracle.sh --document bakery.problem.json ... --oracle 11.0
PASS eval/pa1_bakery_reference  oracle=11.0 monolith=11.00000000 agree=yes solver=cbc highs=11

$ ... the same definition with the flour budget at 8, --oracle 14.0
PASS eval/pa1_bakery_patched    oracle=14.0 monolith=14.00000000 agree=yes solver=cbc highs=14
```

So the one document this pass wrote is deep-valid and both of its oracles are
reproduced from an assembled monolith by two independent solvers -- the same
instrument AG2c built, used on a document AG2c never saw.

### 13.4 THE SCORER WAS TESTED AGAINST ANSWERS THE TREE ALREADY RECORDED

Deliberately, rather than against answers this pass would have had to assert:

| Fake candidate | Its recorded expectation | What the scorer said |
|---|---|---|
| golden 1's own `envelope.json` | deep-valid (`GOLDENS.tsv`) | `env=OK codec=valid deep=valid` |
| golden 4's own `envelope.json` | deep-valid (`GOLDENS.tsv`) | `env=OK codec=valid deep=valid` |
| `a06_owner_outside_boundary`, wrapped in an envelope | CODEC, `coupling.owner_outside_boundary` (`EXPECTED.tsv`) | `codec=refused ... coupling.owner_outside_boundary` |
| `a07_leaf_syntax`, wrapped in an envelope | DEEP, `zimpl.compile_failed` `cause=syntax` (`EXPECTED.tsv`) | `codec=valid deep=refused zimpl.compile_failed(syntax)` |

The patch path was tested on the corpus's own patch golden -- golden 8's envelope
over golden 1's document as `base.document.json` -- and the APPLIED document is
codec- and deep-valid. Applying the same operation array independently reproduces
`applied.document.json` exactly, so the scorer's one implementation of RFC 6902
agrees with the one the corpus was built with. `--agree` was tested on golden 1
with `oracle.txt` = `11.0` and returned `agree=yes (rc=0)`.

**The cause token is part of the code in the histogram**, and that is
`EXPECTED.tsv`'s own discipline rather than an embellishment: three of the eleven
adversarials share `zimpl.compile_failed` and only the cause says which
classifier branch fired. A histogram keyed on the code alone would collapse three
different defects into one bar.

### 13.5 Findings

| # | Finding |
|---|---|
| **F-AG4-1** | **NO DOCUMENT THAT RUNS END TO END IN THIS TREE CARRIES A `maximize` OBJECTIVE.** Measured: the only `.zpl` files with one are the eight `tests/fixtures/deep_adversarial/*/Master.zpl` (deep-gate fixtures, never run to a solve); the only `*.problem.json` with one is `a01_unknown_engine`, an adversarial refused at the CODEC. Every fixture, golden and lane that reaches a solve minimizes. Three of the fourteen requests carry a `maximize` deliberately, so the evaluation measures what a model does with it, and `--agree` is the only thing that can speak to the result  THE CONTRACT IS MINIMIZE-ONLY (ruling D2, confirmed by the owner in the review1 prompt, 2026-09-28): the envelope carries no objective sense, and Zimpl negates a `maximize` objective into a minimization with no OBJSENSE, so a maximizing document runs to the NEGATED minimum and reports it as the answer (bh2 max-dw: `optimal -9.0` for a maximum of 9). Negate the objective and minimize it. The refusal, `zimpl.maximize_unsupported` (Z56), is LANDED (review1b, W-3; review1 reverted it as V-1 and its Q1 ruled): every submission, dry run and update refuses a `maximize` statement at staging, exit 4, at `/resources/models/<id>/source` (max-dw: `optimal -9.0` until review1b, refused before the run now). The eight `deep_adversarial` masters named above were flipped to `minimize` by review1b, their defects and expected codes unchanged, and `deep_adversarial/maximize_master` pins the refusal |
| **F-AG4-2** | `read` with `IFS=$'\t'` COLLAPSES AN EMPTY COLUMN, because tab is an IFS *whitespace* character -- so a record with an empty codes field shifted every later column and the agreement pass was handed an empty staging path. Caught by the `--agree` test failing with `/agree.log: Permission denied` rather than by reading the script. Fixed by writing `-` for "no codes"; the summary reads it back as empty |
| **F-AG4-3** | In a POSIX ERE bracket expression `[^\n]` means "not `n` and not backslash", NOT "not newline". The code extractor's `grep -oE '... \[[a-z_.]+\][^\n]*'` therefore truncated every report line at its first `n` and lost every `cause=` token. Caught by the histogram printing bare codes where a cause was expected. Fixed by matching whole lines |
| **F-AG4-4** | **NINE of the fourteen requests sit on a KNOWN LIMIT of this build, and the request files say which.** FIVE are flat resource over MORE THAN ONE CHILD -- NL-2, MF-2, AML-2, LZ-2 and PA-2, which patches a Benders definition -- and that is exactly `F-AG2b2-1`'s condition; the FOUR nested-price requests sit beside `known_limit_mid_infeasible_mode`. An `agree=no` of either shape is the runtime's and not the candidate's, and the protocol requires every `agree=no` to be classified against the lane's own diagnosis before it is recorded. A memo that reported those as model failures would be reporting a ledgered runtime defect as a model result |
| **F-AG4-5** | The `mixed` shape has NO held-out request, and that is a choice rather than an oversight. It is one of the four the build executes and it has a worked triple, but a held-out mixed request would ask for the shape with the most conditions attached -- price root, mid, resource leaves, PURE-FEASIBILITY inner recourse -- with no worked example of the request FORM, and what it would mostly measure is the recourse-cost rule. Recorded as a follow-up |

### 13.6 What AG4 does NOT claim

* **It does not claim the pack works.** It builds the instrument that would say
  so. Not one model was run by this pass, and no number about a model appears in
  this ledger or in any file it added.
* **It does not claim the fourteen requests are representative.** Eleven of the
  fourteen are the only request in their mode-and-shape cell, and the protocol
  says in terms that a cell of one is an observation and not a rate.
* **It does not claim the guide is complete.** It claims every sentence in it is
  traceable to a named design memo, the pack's own text, or a recorded
  measurement, and each page carries the list.
* **It does not claim `codes.md` is checked by anything.** It is generated by
  hand and says so at the top; the ledger's s3.2 is the authority where the two
  differ, and a pass that re-points a code updates the page in the same commit.
* **It adds no ratchet entry, no refusal and no code.** Section 3 is unchanged.
* **No source file, no `CMakeLists.txt`, no schema byte, no fixture, no golden,
  no lane, no `lanes.txt` byte and no matrix.** `pf_problem_input.schema.json` is
  unchanged against `fr-complete-v1`. `promptpack/` gained exactly one line, in
  `core/core_protocol.md`, pointing at `docs/authoring/`.

### 13.7 PASS AG4

The build is a **NO-OP** at both ends in both trees. `ctest` **50 of 50** at A3
and at C2, with no target added -- the fourteen requests are inputs to a human
activity and need none. `pf_PromptPack_Conformance` green when run directly,
**the model-call grep included**, which is the check this pass most had to keep:
it sweeps the whole of `tests/promptpack/`, and the fourteen new request files
and their manifest and README are inside its sweep. The same grep pattern run by
hand over `docs/authoring/` and `tools/authoring_eval/` finds nothing. `enc_gate`
RC=0. The schema unchanged against `fr-complete-v1`.

**State: in review.**

## 14. env1 (19.B15) -- WHAT AN ENVELOPE AND A RESULTS DOCUMENT SAY (D3)

D3 was confirmed by the owner at env1. Three sentences carry it.

**An absent value is never a number.** On the wire (the IDL is frozen, so the
envelope's `objectiveValue`, `bestBound` and `gap` stay numbers) an absent value
is `0.0` and is MARKED: the envelope's `diagnostics` list ends with one line
`absent=<field>[,<field>...]` naming exactly the fields that carry no value --
for example `absent=bestBound,gap` on a limit with an incumbent and no proved
bound, `absent=objectiveValue,bestBound,gap` on every infeasible, unbounded or
error envelope. Only optimal, feasible, time_limit and iteration_limit carry an
outcome: the incumbent's objective when there is an incumbent and the value is
finite and not a DIP sentinel (`1e+80`, `-1e+75`, `1.00001` never reach the
wire), the bound when it is finite and not a sentinel, the gap only when both
are present. An infeasible or unbounded envelope carries no primal either. The
payload cap keeps the marker (`pf_Results_Gateway.cpp`). Producer:
`pfApplyAbsentRule()` in `pf_RmpService_Solver_Manager.cpp`, on both paradigms.

**The results document writes `null`.** `pf_App`'s results document
(`pf.results_document.v1`, the `--out` / `execution.results.output` file)
writes `null` for every field the marker names, in `overall`, in every
`nodeResults[].envelope` and in every `subproblems[]` envelope. The marker line
itself stays in `diagnostics`, as the wire had it. `pf_App`'s console reads the
same marker (`pf_ResultsEnvelope::marksAbsent()`): its `objective`, `bestBound`
and `gap` lines print `none` for a marked field, so a printed 0 is a zero the
solve produced (`pf_ConsolePrintsNoneForAnAbsentValue`).

**The document's variable filter keeps a declared name's variables under the
names the solver gives them.** `execution.results.variableFilter` names
variables as the model declares them; the envelope carries the solver's
names, and the model compiler abbreviates a long one to a stem, `@` and a
number (`PATH_LENGTHS$10058` is `PATH_L@0`). A declared name keeps a received
variable whose name is it or begins with it, and one whose name is such an
abbreviation of a name that begins with it (`pf_VariableFilterKeeps()`:
`PATH_LENGTHS` keeps `PATH_L@0`). An abbreviation keeps its stem alone, so a
second family that shares the stem is kept with it: the filter shows more
before it drops a variable that was asked for
(`pf_VariableFilterKeepsTheSolversNameOfADeclaredVariable`). The filter shapes
the document only; the wire's own bound is the payload cap.

**A proof is a word.** The document gains a top-level `"proofStatus"`, the
campaign-wide twin of `perNode[].proofStatus`, in cert1's words: `proven` (the
status is optimal and no per-node entry says `unproven` -- a root publishes
optimal only when cert1's closing-claim census settled every closing claim on a
proof), `unproven` (feasible, time_limit, iteration_limit), `none`
(infeasible, unbounded, error, a NACK, or no final result). `perNode[].proofStatus`
is untouched. The document's keys are written in the JSON writer's sorted order
(`pf_Json`, an ordered map), so the key is top-level but not textually last.

**Also landed with env1:** an engine-proved unbounded pricing block is the
named terminal `solver.block_unbounded` (status error, exit 7) until BND-D
carries rays; the three iteration caps' root read-backs are at the codec's
64-bit width and clamped, stamped, never wrapped; the resource and price
primals omit Zimpl's objective-constant column (`@@ObjOffset`); the hard-coded
pricing-call ceiling is a limit at a root (`solver.pricing_ceiling`,
iteration_limit, exit 10) and a named failure at a mid (`mid.pricing_ceiling`);
the payload cap keeps one substitution record and a `substitutionsTruncated=<n>`
count, so a mixed result is never serialized distributed; a Benders loop's
returned cause reaches `serviceErrors`; a Register-request write failure exits 6.


## 15. env1b (19.B15b) -- THE TERMINAL FAMILY'S DOCUMENT RULES

**A primal is present iff the objective is.** `pfApplyAbsentRule()` clears the
primal wherever it marks `objectiveValue` absent: every error envelope (the
unsettled terminal, an abort), a limit whose objective is absent or a sentinel,
and, as before, infeasible and unbounded. The document writes the empty list
`primalValues: []` (the envelope's own form for "no values"). A limit with an
incumbent keeps both. Measured: negcost-nopolicy's error document, primal 2 ->
0.

**Command envelopes are document envelopes.** Every envelope the results
document writes goes through `envelopeDocument()`, the entries a
`request_results` command appends to `nodeResults[]` included: `null` for every
field the wire marks absent, the marker kept in `diagnostics`. The wire form
(`0.0` plus the marker) stays on the wire. Measured: tl-dw's appended entry,
`bestBound 0.0, gap 0.0` -> `null, null`.

**One record per unbounded block.** The leaf that proves its pricing block
unbounded publishes `solver.block_unbounded` itself (scope `subproblem:<leaf>`,
detail in SP-F1's grammar: `the local subproblem solve proved its block
unbounded; engine=<e>; termination=dual_infeasible; ...`), never the generic
`solver.invalid_result` beside it; the master recognizes the CODE, ends the
campaign with the named terminal (the envelope's error line names the block,
the service and the engine) and publishes no second record. `serviceErrors`
holds exactly one `solver.block_unbounded` per unbounded block (unb-dw-lp: two
blocks, two records; four before env1b).

**The substitution count is a field.** `pf_ResultsEnvelope::substitutionsTruncated`
counts the records the payload cap shed; the wire carries it as env1's marker
`substitutionsTruncated=<n>` at the end of the diagnostics and the gateway
reads it back when it decodes. `pricingDistributed()` is
`substitutedBlocks.empty() && substitutionsTruncated == 0`, never a text search.

**The unproven word and a bound's condition survive the cap.** The per-node
provenance is shed before the diagnostics. The entries that said `unproven`
are counted first, in `pf_ResultsEnvelope::unprovenNodesShed`; the wire
carries the count as the marker `nodesUnproven=<n>` among the diagnostics the
shedding keeps, and the gateway reads it back. The document's `proofStatus`
reads `anyNodeUnproven()` -- an entry that arrived or one that was shed --
so an `optimal` whose unproven node could not be carried is `unproven`, never
`proven` (`pf_PayloadCapKeepsUnprovenWord`). The `window_bound:` note, which
says what a limit's bound was derived from and the condition it is valid
under, is kept with the markers, whatever its length: a bound never travels
without it (`pf_PayloadCapKeepsBoundCondition`). The markers (`absent=`,
`substitutionsTruncated=`, `nodesUnproven=`, `window_bound:`) are never shed;
the optional content goes first -- the solution values, the per-node
provenance, the substitution and degradation records, then the prose
diagnostics. **The honest minimum.** Where the word, the bound and their
markers still do not fit, the envelope is not withheld (its collector would
wait out its window) and is not sent without them: it is published as
status `unknown` with no objective, no bound and no gap (marked absent),
`unknown_bound=none; ...; why_unknown=payload_cap`, and the marker
`payload_cap: cap_bytes=<n>; payload_bytes=<n>; withheld=<list>` naming the
cap, the envelope's size and what was withheld (`status:<word>`, the numbers,
`window_bound`, each shed list with its count). The routing and fixed-size
fields stay, so does the pricing count (a mixed result stays `mixed`), and
the service errors stay where they fit (`pf_ResultsHonestMinimum()`,
`pf_PayloadCapNeverDropsAbsentMarker`). Only an envelope whose routing
fields alone exceed the cap is refused by the publisher: it cannot be
addressed.

**An envelope is read only whole.** The publisher always writes the scope and
the three numbers of the answer (a value the solve did not produce travels as
0.0 beside its `absent=` marker). The decoder refuses a payload that names no
scope, or carries no number for `objectiveValue`, `bestBound` or `gap`: a
missing number read as 0 made an `optimal` with nothing beside it a proven
optimum of 0 with exit 0, and a payload with no scope was collected as the
campaign's overall answer. The receiver goes on waiting for the real one
(`pf_EnvelopeWithoutItsNumbersIsRefused`, `pf_EnvelopeWithoutAScopeIsRefused`).

**A setup refusal has no envelope.** A submission rejected at setup (B92) --
at the root or below it -- produces no `overall` key: the document carries the
code in `serviceErrors` and `proofStatus: none`.

**`best_effort` (B94) is built since eng1b (e74de94):** a child declaring it
may answer an unproven no-improving claim, which exempts the master's
policy-free census only, so the campaign settles `feasible` with `proofStatus:
unproven` (exit 10) rather than being refused (eng1b Q6, Q9).

## 16. limits1 (19.B23) -- PER-BINDING LIMITS, IN THE SCHEMA'S WORDS (cap1-R1; D14 b)

**THE FIELD.** `pf_problem_input.schema.json` gains two definitions and two
uses of them. `$defs/limitValues` is an object of three optional integers:
`replyTimeoutSeconds` (minimum 1, maximum 86400), `readinessSeconds` (minimum
1, maximum 3600) and `innerIterationBound` (minimum 1), `additionalProperties:
false`. `$defs/solverLimits` is the same three plus `perServiceId`, an object
whose property names are service ids in their one decimal spelling
(`^[1-9][0-9]{0,18}$`) and whose values are `limitValues`. A binding's
`solver.limits` is a `solverLimits`; a model's `resources.models.<id>.limits`
is a `limitValues` (no `perServiceId`: a model is placed nowhere).
`engineTimeLimitSeconds` and `innerTimeLimitSeconds` were not keys of this
version; they entered with their readers at limits2 (19.B24, section 17).

**THE RESOLUTION.** Per key, independently, for a placed service id: the
binding's `perServiceId.<id>`, else the binding's own key, else the key of the
model the binding names, else the default of last resort -- the waiting
service's own knob (the variable `PF_SUBPROB_REPLY_TIMEOUT_SECONDS`; for
readiness the configuration key `pf.hosting.ready_timeout_s`) or, for `innerIterationBound`, the
document's `execution.innerSolvePolicy`. The codec resolves model -> binding
(`pf_ProblemInput::resolveLimits()`, service id 0); the builder adds the
instance once the placement is known and refuses an instance the binding is not
placed on (`limits.service_id_not_placed`, exit 4, at submit and at every dry
run; checked for `explicit` and `local` placements, the forms whose ids the
document states). The reviewer prints what resolved, from where and for which
reader: `--dry-run --deep` ends with `PF_LIMITS_TABLE` and its `PF_LIMITS`
rows (`source=instance|binding|model|environment|document`), for every
document -- an informational table, not a report item.

**THE CARRIAGE (byte stability).** A `limits` block is emitted into canonical
JSON only when the document carried one, and inside it only the keys it
declared (an undeclared key inherits; materializing a default would turn
"inherit" into "override"); every earlier definition canonicalizes to the bytes
it always did and no `contentHash` moves. The builder stamps nothing for a
document that declares nothing (the reference's 292 pairs identical; three
documents' graphs byte-identical at limits1 STEP 2).

| Code | Family | Pointer discipline | Adopted at | Pinned by |
|---|---|---|---|---|
| `limits.service_id_not_placed` | `limits.*` | `/topology/nodes/<n>/services/<role>/solver/limits/perServiceId/<id>` | **limits1** (graph build, not the reviewer); limits2: query placements' resolved ids at a live build | `pf_RepublishSet` (`runLimitsStamps`, `runQueryPlacementCheck`), the R4 dry runs, limits2's R6 live submit |

## 17. limits2 (19.B24) -- THE TWO TIME LIMITS (cap1-R2; D14 f)

**THE FIELD.** `$defs/limitValues` gains two optional integers, each minimum 1
and maximum 86400: `engineTimeLimitSeconds` (a LEAF's engine, per pricing
solve) and `innerTimeLimitSeconds` (a Dantzig-Wolfe MID's inner campaign);
`$defs/solverLimits` gains the same two by reference. They resolve as
limits1's keys do -- `perServiceId.<id>`, else the binding, else the model --
and have NO default of last resort: undeclared, nothing is limited.

**THE STAMPS.** `pf.limits.engineTimeLimitSeconds` (+ `.engineTimeLimitSource`)
on a remote price LEAF's own module (and, since limits2b, a remote RESOURCE
leaf's, whose recourse solve reads it) -- the first limit stamped on a leaf, because
the leaf is its reader -- with `pf.limits.<id>.engineTimeLimitSeconds` beside it
for an instance override on a leaf placed on several ids;
`pf.limits.innerTimeLimitSeconds` (+ source) on a Dantzig-Wolfe mid's master
module; on a PARENT, per remote price child that declares a time limit and no
reply limit, `pf.limits.<id>.childTimeLimitSeconds` (+ source), W-7's mirror for
the derived bound; and the limits1 reply mirror now for RESOURCE children too.
The names live in `pf_ReplyDeadline.h`. The document-wide
`execution.timeLimitSeconds` (`pf.execution.time_limit_seconds`) is stamped on
the root and, since limits2b (19.B36; D14 f completed, the owner's ruling at
limits2 Q7), on every Dantzig-Wolfe mid's master, which reads it; an update of
it therefore republishes the root and every such mid (`execution_changed`).

**THE COMPOSITIONS** (`pf_ReplyDeadline.h`): `pf_ComposeReplyLimit()` --
declared, else the child's time limit plus one margin (`max(5, window/10)`,
source `derived`), else the knob; `pf_ComposeInnerTimeCap()` -- the declared
inner limit, never above the mid's remaining budget (source `budget` when that
is the smaller), filed as DIP's `TimeLimit`; since limits2b the smallest of
the declared limit, the document's limit less the campaign's elapsed time
(source `document`) and the budget.

**THE REVIEWER.** `PF_LIMITS_TABLE` gains `engineTimeLimitSeconds` and
`innerTimeLimitSeconds` rows where declared (`read_by` the leaf itself, the mid
itself, else `none`), a `source=derived` reply row where W-7 applies, and a
declared resource child's reply row read by its resource master; and the
WARNING `limits.exceeds_window` for any limit in seconds declared at or above
the document's `execution.results.waitSeconds`. limits2b (19.B36): a resource
leaf's engine row `read_by` the leaf and, with no reply limit, its derived
reply row read by its resource master; and for a Dantzig-Wolfe mid declaring
no inner limit under a document that declares `execution.timeLimitSeconds`, an
`innerTimeLimitSeconds` row `value=<document's> source=document read_by=<the
mid>` (a document declaring none prints none).

**THE CARRIAGE.** As limits1's: emitted only where declared; a document that
declares nothing builds, stamps, waits and prints exactly as before (the
reference's 292 pairs and the ladder's 58 rows identical; five documents' dry
runs byte-identical at limits2 STEP 2).

| Code | Family | Pointer discipline | Adopted at | Pinned by |
|---|---|---|---|---|
| `limits.exceeds_window` | `limits.*` (WARNING) | `.../solver/limits/<key>`, `.../perServiceId/<id>/<key>`, `/resources/models/<m>/limits/<key>` | **limits2** (`--dry-run --deep`) | `pf_DeepCheck` (`testTheTimeLimitRows`), the R6 dry run |

*No FINAL stamp. This ledger is open.*
