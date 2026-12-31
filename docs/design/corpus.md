# The conformance corpus (pass AG3)

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

What the prompt pack's `examples/` directory now contains, why each golden is the
shape it is, how each one was proved, and what the corpus deliberately does not
prove. Companion to [`prompt_pack.md`](prompt_pack.md) (W5: what a pack is and how
it is assembled), [`deep_flag.md`](deep_flag.md) (AG1c: the reviewer that judges
these documents), [`inline_models.md`](inline_models.md) (AG2a: the naming
convention every golden here relies on) and
[`zimpl_authoring_conventions.md`](zimpl_authoring_conventions.md) (AG0: the rule
set the pack text is now written from).

---

## 1. The defect this pass removes

AG0, AG1c and AG2a each measured the same thing from a different direction, and
together they said the pack's six examples taught a shape the runtime could not
run.

| Measured by | What it found |
|---|---|
| [`authoring_survey.md`](authoring_survey.md) s2.3 | all five documents TWO nodes and one boundary, while every price fixture the runtime proves is three or five; **no example was a mid**; none used `authoring_convention`, which is the coupling mode every price lane in the tree actually runs; all five put `side_declaration` on a PRICE boundary, where the runtime consumes nothing |
| [`deep_flag.md`](deep_flag.md) s8 | **all six documents FAILED `--deep`**, in two classes |
| [`inline_models.md`](inline_models.md) s5 | after AG2a's inline default, class A (`entryFileName rejected: logical name is empty`) was GONE on all six and two passed outright; **four still failed**, every one of them on `Name "dispatched" already in use`, because no example carried `#@begin_constraints` and the master's declaration block was therefore prefaced into every child |

So the pack's examples were valid documents that could not be executed, and the
pack's text did not carry the rules that would have made them executable. This
pass replaces the examples and writes the rules.

**Nothing was repaired.** The six examples were removed and ten freshly authored
goldens put in their place. Repairing them would have preserved the two-node shape
that was the deeper defect.

---

## 2. What a golden is now

Each golden is a **triple**, in one directory:

    promptpack/examples/<mode>/<shape>/
        request.md      what a user of that mode wrote, and a commentary on what
                        a correct response does with it
        envelope.json   the whole response object -- response_type, request_id,
                        assumptions[], warnings[], payload
        document.json   the document alone

The envelope carries the document INSIDE it, at `payload.document`, because that
is what a response actually is. So a mode's bundle lists the request and the
envelope and **not** the third file, and the document appears in a bundle exactly
once. The standalone document is what `GOLDENS.tsv` validates.

**A copy is a thing that drifts, so the copy is checked.** The conformance target
asserts that `payload.document` is the same document as the file beside it. Without
that check the pack could ship an envelope teaching a document the lane never ran,
which is the same class of defect as the one this pass exists to remove, one level
down.

### Every golden is ALL-INLINE

Models and data alike are carried in the document. An inline master is named
`Pf.zpl`, an inline child `<modelId>.zpl`, an inline data resource `<dataId>.data`
-- AG2a's defaults -- so the artifact is one JSON file with nothing beside it and
no source root to stage.

**One exception, and it is a rule rather than a lapse.** The nested-price golden
carries `inner/subprobs.data` as a FILE. A mid needs its own children's ids under
the BARE name `subprobs.data`, because that name is hardcoded
(`m_SubIdsFileName = "subprobs.data"`, and `genBlockFile("subprobs.data", ...)`),
and an inline data resource is named from its id -- where `subprobs` is already
the document-wide `per_service_id` collection. So the mid's own must be a file at
a distinct path with `distribution: all_nodes`, declared on the mid's children.
That is [`zimpl_authoring_conventions.md`](zimpl_authoring_conventions.md) s1.4's
prescription, and the golden is the worked example of it.

### Every price boundary uses `authoring_convention`

And every resource boundary uses `side_declaration`. This reverses what the pack's
`legacy_zimpl` mode file used to advise. Nothing in the runtime consumes coupling
declarations on a price boundary -- the `pf.coupling.*` stamps are emitted on
resource boundaries only -- so a declaration list there is visible in the document
and ignored by the runtime, which is worse than no list: it reads as a contract and
is not one.

### No golden names `cuopt`, and that is decision F6

`cuopt` is in the snapshot at `priceSubproblem` and `resourceSubproblem` and is
reported not executable with `retiringPass: E3`. An example keyed to it would
behave differently on a machine with the library installed. The corpus names only
engines the snapshot reports executable, and never one a probe decides.

---

## 3. The ten goldens

Every row's shape is a row of [`authoring_survey.md`](authoring_survey.md) s3.1
that **EXECUTES**. The deep verdict is what `pf_App --problem <doc>
--source-root <dir> --dry-run --deep` printed.

| # | Golden | Shape | Mode | Story | Engines | Oracle | `--deep` |
|---|---|---|---|---|---|---|---|
| 1 | `flat_dw_natural_language` | flat price/DW, root + 2 leaves | `natural_language` | a press shop prices two assembly lines against one bottleneck press | dip; symphony x2 | 11.0 | **rc=0** |
| 2 | `flat_dw_mathematical_form` | flat price/DW | `mathematical_form` | two furnaces select melt plans under one power cap, given as a written formulation | dip; symphony x2 | 9.0 | **rc=0** |
| 3 | `nested_price_natural_language` | nested price, root -> mid -> 2 leaves | `natural_language` | head office funds trucking; a site prices its own two production lines | dip; dip at the mid; symphony x3 | 6.0 | **rc=0** |
| 4 | `flat_benders_natural_language` | flat resource/benders | `natural_language` | lease depot capacity, then buy haulage for what it cannot cover | cbc; clp x2 | 17.0 | **rc=0** |
| 5 | `flat_benders_foreign_aml` | flat resource/benders | `foreign_aml` | an AMPL two-stage commissioning model, WITH a decomposition hint | cbc; clp, highs | 18.0 | **rc=0** |
| 6 | `mixed_natural_language` | mixed: price root, mid, resource leaves | `natural_language` | a plant prices a line that runs its own Benders loop over two robot cells | dip; symphony, clp; cbc at the mid; clp x2 | 7.0 | **rc=0** |
| 7 | `flat_dw_legacy_zimpl` | flat price/DW | `legacy_zimpl` | a flat Zimpl dispatch model the user already runs, converted | dip; cbc x2 | 14.0 | **rc=0** |
| 8 | `flat_dw_update_patch` | flat price/DW, base + update + applied | `patch` | reprice the west line's lean pattern from 9.0 to 7.0 | golden 1's | 10.0 applied | **rc=0** on the applied document |
| 9 | `flat_dw_engines_natural_language` | flat price/DW, 4 leaves | `natural_language` | four plating tanks under one rinse-water permit | dip; symphony, clp, cbc, highs | 19.0 | **rc=0** |
| 10 | `flat_dw_query_natural_language` | flat price/DW, QUERY placement | `natural_language` | golden 1's press shop on a discovered constellation | dip; symphony x2 | 11.0 | **rc=4, by design** |

### Golden 10 is the one that is refused, and that is what it is for

    error [placement.deep_requires_explicit] /topology/nodes/press_shop/services/priceMaster/placement: deep validation requires resolved service ids; this binding uses query placement -- make it explicit, or validate without --deep
    error [placement.deep_requires_explicit] /topology/nodes/line_east/services/priceSubproblem/placement: ...
    error [placement.deep_requires_explicit] /topology/nodes/line_west/services/priceSubproblem/placement: ...

One item per query-placed binding, and **no `zimpl.` line anywhere in the report**,
which the conformance target asserts as its own check. The document is VALID to
the codec -- it exits 0 without the flag -- and it submits and runs. What it cannot
be is deep-judged, because a dry run contacts no registry and mints placeholder
service ids while a document's data is keyed by real ones.

This is [`deep_flag.md`](deep_flag.md) s4's finding, taught rather than fought:
the pack now carries the caveat in the core, the two repairs in the repair
protocol, and this golden as the worked example.

### What the corpus does NOT span

The frontier's four shapes are all present. Deliberately absent, because the
corpus teaches what to write rather than what to avoid:

* a run mode other than the default -- `counted`, `continuous` and `interval` all
  execute, and no golden exercises one;
* `solver.guarantee`, `solver.speculation`, `certification.*`, `observability`
  differing from the defaults, and `results.returnScopes` beyond `["overall"]`. All
  execute; none appears in a golden;
* `placement.spawn` and `placement.auto`. Both execute. Neither reaches the deep
  stage, so a golden using one could not be proved the way these ten were.

Those are follow-ups for AG2b and AG4, listed in section 7.

---

## 4. How each one was proved, and the one thing that was NOT measured

**Every golden's deep verdict is a printed exit status**, from
`pf_App --problem <doc> --source-root <dir> --dry-run --deep` -- the same binary a
user reaches through `pf spec validate --deep`, run directly rather than through
the CLI. The conformance target re-runs all of them on every ctest invocation, and
runs each against the codec gate as well.

**The reviewer really compiles these documents, and that was checked rather than
assumed.** A passing document adds nothing to stdout, so `rc=0` on its own does
not prove a compile happened. Two controls were run against the corpus's own
shapes: appending `subto sub000_002: RUN >>= 1;` to golden 1's child template
produced three `zimpl.compile_failed` items -- one per leaf unit and one for the
master, which resolves the child through its include -- and appending a broken row
to golden 3's MID master produced an item at `rmp 1048 Pf.zpl`, which is the mid's
own compile unit and confirms both that it is reviewed and that AG2a's `Pf.zpl`
default applies to a mid master as well as to a root.

**THE ORACLES ARE HAND DERIVATIONS AND WERE NOT MEASURED AGAINST A RUN.** Each
document's `problem.metadata` carries a complete enumeration -- complete rather
than sampled, because every instance was sized so that it is: four combinations,
three modes, eleven or twelve permitted first-stage settings, or a closed form
over a premium ordering. What no oracle here has is a run to agree with.

The reason is a measurement, not an omission. `tests/e2e/run_generalized.sh` does
NOT accept an arbitrary document: `PROBLEM_DEF` and `MODEL_SRC` are plain
assignments with no environment fallback, its argument parser accepts only
`--domain`, `--inforepo-port`, `--timeout`, `--workdir` and `--keep`, and it
installs its model as `app/Pf.zpl` from a FILE, which no all-inline golden has. So
there was no harness to run these ten through, and this pass ran none. **An oracle
in this corpus is a claim about arithmetic, checkable by a reader against the
enumeration beside it, and it is not a claim that the runtime reproduces it.**

A lane that takes a document path is the follow-up that would close this, and it
is section 7's first entry.

---

## 5. The adversarials

Eleven, and the six that were there before are **byte-identical**: their rows in
`EXPECTED.tsv` still carry three columns and pin exactly the code and pointer they
pinned at W5.

`EXPECTED.tsv` gained two OPTIONAL columns, so a three-column row means what it
always meant:

    file   code   pointer   [gate]   [cause]

| Adversarial | Gate | Code | Cause |
|---|---|---|---|
| `a01_unknown_engine` | codec | `schema.enum` | -- |
| `a02_guarantee_fallback_role` | codec | `solver.guarantee_fallback_engine_role_incompatible` | -- |
| `a03_auto_nested` | codec | `placement.auto_nested` | -- |
| `a04_counted_without_count` | codec | `run_spec.count_required` | -- |
| `a05_runspec_mode_cron` | codec | `schema.enum` | -- |
| `a06_owner_outside_boundary` | codec | `coupling.owner_outside_boundary` | -- |
| **`a07_leaf_syntax`** | **deep** | `zimpl.compile_failed` | `syntax` |
| **`a08_data_unresolved`** | **deep** | `zimpl.compile_failed` | `data_unresolved` |
| **`a09_include_unresolved`** | **deep** | `zimpl.compile_failed` | `include_unresolved` |
| **`a10_query_placement`** | **deep** | `placement.deep_requires_explicit` | -- |
| **`a11_marker_unpaired`** | **codec** | `zimpl.marker_pairing` | -- |

**Why the cause token is pinned and not just the code.** Three rows share
`zimpl.compile_failed`, and two of those three share the pointer as well
(`/resources/models/adv_master/source`). Only the cause tells them apart, and
`deep_flag.md` s3 records that an unresolved include and an unresolved data file
are the SAME diagnostic shape -- the name is the only difference. An expectation
naming only the code would pass if an unresolved include started being reported as
a syntax error.

**The order of authority is now measured, for every codec-gate row.** A codec-gate
adversarial must produce **byte-identical stdout with and without `--deep`**. All
seven do, `a11` included: the codec runs first, so a document it refuses returns
above the deep stage and the reviewer never runs. And every deep-gate row is
asserted to PASS the codec gate, because a document the codec refused would never
have reached the reviewer and the row would be pinning the wrong gate.

**`a11` is where the one-defect discipline was measured rather than assumed.** Its
first draft deleted the closing marker in a comment that SPELLED the directive,
which fired `zimpl.marker_line` as well and isolated neither rule. The comment no
longer spells it.

---

## 6. The suite, before and after

| | Before | After |
|---|---|---|
| `pf_PromptPack_Conformance` checks | **51** | **111** |
| goldens (documents) | 6 | 11 |
| golden expectation rows | 6 | 12 |
| adversarials | 6 | 11 |
| gates each document is run against | 1 | 2 |

The claims went from three to four. Claim 3 grew a second gate; claim 4 is the
triple-coherence check. The model-call grep and the two-build byte-stability
comparison are **untouched** and green.

`ctest` is 47 of 47 and no target was added or removed. `pf_Catalog` is 703 of 703:
the goldens live under `promptpack/`, not under `tests/fixtures/`, so the catalog
count could not move.

---

## 7. Follow-ups

1. **A lane that takes a document path.** `run_generalized.sh` cannot, so no
   golden in this corpus has a measured objective. The four core-shape goldens
   would be the first four things to run through such a lane, and their metadata
   already carries the number to compare against.
2. **`G10` -- `coupling.symbol_unserializable`.** Golden 5 FLATTENS an AMPL
   `commission[u,b]` to scalar columns precisely because a coupling symbol may not
   contain a comma. The corpus now contains a worked instance of the rule and no
   instance of the violation; AG2b should pin the refusal and author the
   adversarial.
3. **`G3`, `G4`, `G5` against this corpus.** Every golden here satisfies the
   constraint-region rule, the guard rule and the mid's inner-ids rule. AG2b's
   mechanized checks can be developed against a corpus that already passes them,
   which is the order that keeps a green suite green.
4. **`G1` and `G2` have no negative instance.** No golden names a coupling row
   `sub*` and none leaves a sibling's columns alive, and no adversarial does
   either. AG2b will need to author both.
5. **The unexercised executable capabilities** of section 3: run modes,
   guarantees, speculation, certification, observability, wider return scopes,
   `spawn` and `auto` placement. Each executes and none is in a golden.
6. **The snapshot.** Untouched by this pass, per decision F6 and R6. The drift
   guard currently reports the committed snapshot differing from this build by
   exactly the cuOpt availability probe, which is the M1 flip working as designed
   and is not this pass's to resolve.
7. **The bundle grew and the suite cannot tell whether it had to.** See
   [`prompt_pack.md`](prompt_pack.md)'s "As built at AG3" section: the
   `natural_language` bundle is four times its former size, and every byte of the
   growth is prose or examples the conformance target does not read. Only a
   cross-model evaluation can say whether it earns its length, and that is a human
   activity outside this repository.

---

## 8. What this pass does not claim

* **No golden was run.** See section 4. What is proven is that every one is
  accepted by the codec and by the reviewer, and that the reviewer really compiles
  them.
* **The pack still has not been evaluated against a model.** `prompt_pack.md` s6
  and s7 said so at W5 and it is still true: the conformance suite checks
  artifacts, and no test in this repository calls a model.
* **No source file, no schema byte, no fixture outside `promptpack/` and no
  capability snapshot was touched.** `pf_problem_input.schema.json` is unchanged
  against `fr-complete-v1`.
* **No refusal was added and none retired.** AG3 adds no code. The reviewer's
  codes are AG1c's, the codec's are older, and this pass only writes them down and
  pins them.

---

## 9. ADDENDUM (pass AG2b2) -- the adjudication

AG3 said its ten oracles were "a claim about arithmetic ... not a claim that the
runtime reproduces it", and section 7's first follow-up asked for a lane. AG2b
built the lane and found three disagreements and a timeout. **This addendum is
what those turned out to be, and every line of it is a measurement.**

### 9.1 An INDEPENDENT objective, per golden, before anything was decided

Each of goldens 3, 4, 6 and 9 was assembled MONOLITHICALLY -- the master's Zimpl
with the child template expanded over the document's ids, each child's rows and
objective merged in, `pf_theta` dropped, and each child's linking columns renamed
to the master's spellings through that boundary's declarations -- compiled with
`zimpl 3.8` and solved **twice, by two different solvers**:

| Golden | Hand oracle | CBC 2.10.13 | HiGHS 1.15.1 | Verdict |
|---|---|---|---|---|
| 3 `nested_price` | 6.0 | **6.0** Optimal | **6.0** Optimal | the hand oracle is RIGHT |
| 4 `flat_benders` | 17.0 | **17.0** Optimal | **17.0** Optimal | the hand oracle is RIGHT |
| 6 `mixed` | 7.0 | **7.0** Optimal | **7.0** Optimal | the hand oracle is RIGHT |
| 9 `flat_dw_engines` | 19.0 | **19.0** Optimal | **19.0** Optimal | the hand oracle is RIGHT |

CBC reproduced each argmin the `handEnumeration` field names. **NOT ONE ORACLE IN
THIS CORPUS IS WRONG.** The assembled models are kept beside the known-limit
fixtures as `monolith.zpl`, not in the pack.

### 9.2 So every disagreement is the runtime's, and they are four in three families

| Golden | Classification | Pinned at |
|---|---|---|
| 3 `nested_price` | **RUNTIME LIMIT** -- a mid cannot report an infeasible inner problem upward; it re-prices, 59 rounds, then a transport write fails | `tests/fixtures/known_limit_mid_infeasible_mode/` |
| 4 `flat_benders` | **RUNTIME LIMIT** -- the Benders loop stalls with the optimum strictly between its own bound and its own incumbent: 15.0 < 17.0 < 25.0 | `tests/fixtures/known_limit_benders_aggregate_stall/` |
| 6 `mixed` | **UNPROVEN PLACEMENT** (repaired) **then RUNTIME LIMIT** -- the same missing capability as 3, on the resource path | `tests/fixtures/known_limit_mid_inner_resource_infeasible/` |
| 9 `flat_dw_engines` | **UNPROVEN PLACEMENT** (repaired) **then RUNTIME LIMIT** -- the pricing loop does not converge over four leaves | `tests/fixtures/known_limit_dw_four_leaves/` |

Each fixture's README quotes the runtime's own words, names the mechanism and
states the verdict expected until the limit is fixed. **No golden's document was
edited to make a run go green** (ruling A18), and each of the four carries a
`README.md` saying so.

**NO SHAPE WAS WITHDRAWN FROM THE PACK'S SHAPE MENU, and that is an owner ruling
rather than a judgment call this pass made.** An earlier draft of this addendum
withdrew nested price, mixed and multi-leaf DW; the ruling reversed it, and the
reasoning is a measurement the draft had under-weighted: `pf003m` proves nested
price, `pf005x` proves mixed, and `pf002` and `pfi001` prove flat price including
the multi-leaf case, every one of them through this same document lane. A shape
that four fixtures execute is not an unsupported shape. `promptpack/core/core_protocol.md`
section 6 therefore keeps all four rows LISTED and carries a KNOWN-LIMIT note
against each, naming the fixture and the condition:

| Shape | Known limit | Fixture |
|---|---|---|
| nested price | a mid whose inner problem can be INFEASIBLE IN SOME MODE | `known_limit_mid_infeasible_mode` |
| mixed | a mid whose INNER RESOURCE CAMPAIGN THE MASTER HALF REFUSES | `known_limit_mid_inner_resource_infeasible` |
| flat price | a PRICING LOOP THAT HAS NOT CONVERGED BY ROUND 64 | `known_limit_dw_four_leaves` |
| flat resource | `max_k z_k(y) <= theta < sum_k z_k(y)` fires the stall rule with the optimum between the bounds | `known_limit_benders_aggregate_stall` |

**THE FOURTH IS A RUNTIME DEFECT AND NOT A SHAPE LIMIT AT ALL, and the note says
so.** The other three are conditions a document of that shape can be in; the
Benders one is a wrong test in the runtime. A child skips its cut when ITS OWN
recourse is within the master's epigraph, but that epigraph stands for the SUM of
all children -- so the suppression is unsound exactly when no child individually
exceeds theta and their sum does. The decomposition, the cut algebra and the
shape are all sound; the suppression test is not. It is ledgered as `F-AG2b2-1`.

The four goldens' `README.md` files say the same thing in the same words: the
shape is not withdrawn, the limit is named, and the Benders one is a defect.

### 9.3 The one class that WAS the corpus's own, and it repaired three goldens

`clp` and `cbc` at a `priceSubproblem` were EXECUTABLE in the snapshot and PROVEN
by no lane -- exactly the two triples AG2b's coverage advisory flagged. Run, they
answer:

```
engine=clp; role=price_subproblem_mip; ms=0.004629; status=not_solved
engine=cbc; role=price_subproblem_mip; ms=0.014673; status=not_solved
error [solver.failed] "The SYMPHONY engine refused the subproblem solve."
```

on **three separate documents** -- golden 9's tanks 2 and 3, golden 6's `leaf_l`,
golden 7's both routes -- while `symphony` and `highs` report `optimal` on the
same models. Six engine placements were moved to proven ones, and the repairs are
proven by participation rather than asserted: leaves that had answered ZERO times
answer 64, 64, 2, 2 and (golden 7) enough to close at 14.0.

**Golden 7 went from a story that did not run to one that does**: 14.0,
`agree=yes`, 3s. Goldens 6 and 9 revealed a second, deeper limit underneath, which
is what their fixtures pin.

### 9.4 The corpus as it now stands

| Agrees through the lane | Known limit | Refused by design |
|---|---|---|
| 1 (11.0), 2 (9.0), 5 (18.0), 7 (14.0), 8 (10.0) | 3, 4, 6, 9 | 10 (query placement, `--deep` rc=4) |

Five of the nine runnable goldens reach their oracle; four are marked and pinned,
each with a KNOWN-LIMIT note beside its shape rather than a withdrawal of it.
Golden 8's measured objective is `9.999999999999998` and the lane's tolerance
calls that 10.0, which is recorded rather than rounded away.

### 9.5 What section 4's last sentence should now say

It said "An oracle in this corpus is a claim about arithmetic ... and it is not a
claim that the runtime reproduces it." Both halves are now measured: **every
oracle's arithmetic is independently confirmed, and for four goldens the runtime
does not reproduce it.** The claim was always the right size; this pass filled in
the second half.
