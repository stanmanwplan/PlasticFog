# Inline models (pass AG2a)

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

What happens to a `pf.problem_definition.v1` document whose models are carried
**inline** rather than named as files: which file names the graph builder gives
them, why those two names and not others, how a master's `include` line finds an
inline child, and what the six prompt-pack examples do under `--deep` once the
names exist. Companion to [`deep_flag.md`](deep_flag.md) (AG1c: the reviewer that
measured the defect) and [`staging_plan.md`](staging_plan.md) (AG1b: the plan
that consumes the names).

---

## 1. The defect this pass removes

AG1c measured that **all six prompt-pack example documents fail `--deep`**, and
that the first reason was not an authoring mistake but a hole in the runtime.
`pf_ProblemGraph_Builder` set a module's source-code file name **only for a
`File` source**:

```cpp
module->setRmpSourceCode(model->source.resolvedContent);
if (model->source.kind == pf_SourceKind::File)
{
    module->setRmpSourceCodeFile(bareFileName(model->source.file));
}
```

There was no `else`. An inline master therefore carried an **empty** file name,
and the name is not decoration -- it is read back as the compile unit's entry
name in two places that are deliberately the same accessor:

```
pf_StagingPlan_Graph.cpp:233         view.entryName = node.module_ptr->getRmpSourceCodeFile();

pf_RmpService_Solver_Manager.cpp:1471-1474
    const string rmpSourceFilename = m_RmpToSolve_ptr->getRmpSourceCodeFile();
    pf_ZimplCompileRequest zimplRequest;
    zimplRequest.entryFileName = rmpSourceFilename;
```

The first is the reviewer's plan; the second is the **real RMP service**. So the
failure was never a reviewer artifact -- an all-inline master reached the real
compile with the same empty entry name and was rejected before Zimpl ran:

```
error [zimpl.compile_failed] /resources/models/blend_master/source:
    rmp 1001 : pf_ZimplCompiler: entryFileName rejected: logical name is empty cause=other
```

**A JSON document with inline models is the natural artifact a model emits.**
The pack teaches that shape, AG3 rebuilds the pack around it, and neither is
possible while the runtime cannot execute one. That is why this pass exists.

---

## 2. The rule: two defaults, and nothing else changed

The builder gains an `else` at each of the two sites. **A `file` source behaves
exactly as it did**; only the previously-empty case is filled in.

| The model | Its source-code file name | Set at |
|---|---|---|
| a **`file`** master or child | the bare basename of `source.file` *(unchanged)* | `pf_ProblemGraph_Builder.cpp` |
| an **inline master** | **`Pf.zpl`** | the new `else` beside it |
| an **inline child** | **`<modelId>.zpl`** -- the model's own key in `resources.models` | the new `else` beside it |

### Why `Pf.zpl` for a master

Because it is the only name a master can carry. The RMP service **hardcodes the
Zimpl output basename** and looks for `Pf.tbl` / `Pf.mps` beside it, which is why
every `pf00*` / `pfe00*` fixture already installs its root model under that name
and why `pfe001`'s own document carries a `mustBeNamedPfZpl` metadata note
saying so. Choosing anything else would have made an inline master the one
master whose products the service could not find.

### Why `<modelId>.zpl` for a child

Because that name is what the **master** receives the child's template under,
which makes it the name the master's `include` line has to match:

```
pf_StagingPlan.cpp                templateFile.fileName = child.entryName;
                                  // child.entryName == child->getSubprobSourceCodeFile()
```

A master resolves its `include`s out of the **data files of its own compile
request** -- `deep_flag.md` s3 records the same fact from the other direction
(`nested_pf003m/1038_rmp` carries `Sub_01.zpl` as `data`, not as a source). With
an empty name the template arrived nameless and no `include` could ever resolve
against it.

The model **id** is the right name because the document already guarantees it:
it is the key in `resources.models`, it is unique by construction, and it is
constrained by the schema's `schema.id_pattern` to characters that make a legal
file name. `pf_ProblemInput.cpp` fills it from that key directly:

```cpp
pf_ProblemModelSpec model;
model.id = item.first;
```

**And it is not a new convention -- it is the one the same function already
applies to data.** Thirty lines below the child site, an inline *data* resource
has always been named from its own id:

```cpp
dataModule->setFileName(data->source.kind == pf_SourceKind::File
    ? bareFileName(data->source.file)
    : data->id + ".data");
```

`<modelId>.zpl` is that rule, applied to models. The asymmetry was the bug.

### What did NOT change

* **A `file` source is untouched.** Proved rather than argued: all four
  `staging_parity` goldens -- every one of them a `file` source -- re-dump
  **byte-identical** after the change.
* **A child's own compile entry name is unaffected.** It is minted by the plan
  as `<serviceId>.zpl` under **Z50** and never read from the module:
  ```cpp
  // Z50: the subproblem's entry name is minted by the SERVICE
  // and is independent of the document.
  leaf.entryFileName = decimal(child.serviceId) + ".zpl";
  ```
  The child module's file name is used for the master's associated file and for
  `pf_GraphMap` serialization, and for nothing else.
* **No schema byte.** The `source` object already accepted `inline`; decision
  A13 holds and `pf_problem_input.schema.json` is unchanged against
  `fr-complete-v1`.

---

## 3. THE CONVENTION THE PACK MUST TEACH: include by model id

This is the sentence AG3 has to carry into the prompt pack:

> **An inline child model is included by its MODEL ID.** A master whose child is
> `resources.models.pfi001_child` ends with `include "pfi001_child.zpl";`.

It follows from section 2 and it is observable. `tests/fixtures/pfi001/` is the
worked example -- an all-inline flat price document -- and this is its staged
plan, dumped by `pf_App --dry-run --dump-staging` from the document alone with
**no `.zpl` anywhere on disk**:

```
1038_rmp/request.txt
    role=rmp
    entryFileName=Pf.zpl                <-- the inline MASTER's default
    conNameFormat=Full
    generateTbl=1
    storageMode=MemoryOnly
    sourceFiles=1
    dataFiles=4
    source Pf.zpl 4285
    data pfi001_child.zpl 1374          <-- the inline CHILD's default, as the
    data subprobs.data 11                   name the master's include matches
    data choices.data 664
    data rmp.data 29

10058_subprob/request.txt
    entryFileName=10058.zpl             <-- Z50, minted by the PLAN, unchanged
```

The master's own line, in the document's inline bytes:

```
include "pfi001_child.zpl";
```

Two authoring rules ride along with it, both pre-existing and both still
unchecked by the codec:

* **Z10** -- the `include` must not be on the model's first line, because the
  listener searches for `"\ninclude"` and a first-line include is never stripped.
* **Z11** -- the quoted file name must be the only thing on the line.

---

## 4. `zimpl.include_unresolved` -- MEASURED, and it did NOT land

Plan decision **A15**: a document-decidable rule lands in the codec only if
**every** fixture document and **every** pack golden already satisfies it. The
candidate here is ratchet row **G9** / convention **Z12**: *an `include` naming
no child template of that master*.

**The measurement, over every fixture document and all six pack examples**, of
each master's `include` lines against its own children's effective names
(a `file` child's basename, an inline child's `<modelId>.zpl`):

| Verdict | Master rows | What it means |
|---|---|---|
| `OK` | **37** | the include names a child of that master |
| `VACUOUS` | **14** | the master carries no `include` at all -- all six pack examples are here |
| `UNRESOLVED` | **1** | -- |
| **total** | **52** | |

**The single violator is a fixture, and it violates BY DESIGN:**

```
tests/fixtures/deep_adversarial/include_unresolved_master/case.problem.json
    master rmp_master includes "No_Such_Child.zpl"
    its only child's effective name is "Child.zpl"
```

That document is AG1c's own pinned case for `cause=include_unresolved`, asserted
through the real binary by `pf_DeepInventory`. Landing the rule in the codec
would refuse it **before** `--deep` was ever entered, and the codec's order of
authority means the reviewer would never run -- which would turn a green pinned
target red and retire a pin this campaign is forbidden to retire (R14, and the
ledger's "AG RETIRES NOTHING").

**So the rule does not land. `pf_ProblemInput.cpp` is untouched by this pass,**
and the ratchet row records the outcome as `deep-only (measured)`: `--deep`
already catches an unresolved include, with the code `zimpl.compile_failed` and
the cause token `include_unresolved`, and that is where it stays until a pass
that owns the adversarial fixture can move the pin deliberately.

A second fact worth recording for whoever revisits this: the rule is
**document-level**, and `validateZimplContent()` -- where the marker rules live
-- is **per model** and has no view of the topology. It cannot see which
children hang off which master. A future `zimpl.include_unresolved` needs a
placement in the codec's semantic pass, not beside the marker rules.

---

## 5. The pack under `--deep`, re-measured

The six example documents, re-run with the default in place. **No pack byte was
edited**, and this table is AG3's input.

| Document | AG1c | AG2a | Class A (empty entry name) | Class B (no markers) |
|---|---|---|---|---|
| `foreign_aml/ampl_blending` | rc=4, **B + A** | rc=4 | **GONE** | remains -- `2001.zpl:10 syntax error` |
| `legacy_zimpl/flat_depot` | rc=4, **B + A** | rc=4 | **GONE** | remains -- `Name "dispatched" already in use` |
| `mathematical_form/two_stage_capacity` | rc=4, **A** | **rc=0 PASS** | **GONE** | -- |
| `natural_language/two_workshops` | rc=4, **A** | **rc=0 PASS** | **GONE** | -- |
| `patch/raise_iterations.base` | rc=4, **B + A** | rc=4 | **GONE** | remains -- `Name "dispatched" already in use` |
| `patch/raise_iterations.applied` | rc=4, **B + A** | rc=4 | **GONE** | remains -- `Name "dispatched" already in use` |

**Class A is gone on all six** -- not one `entryFileName rejected: logical name
is empty` line survives anywhere in the six runs. **Two examples now pass
`--deep` outright**, which is the first time any pack example has.

**The four that still fail are exactly the four AG1c named under F-3**, and the
reason is unchanged: none of the examples carries `#@begin_constraints` /
`#@end_constraints`, so `stubSourceOf()` strips nothing and the master's whole
declaration block is prefaced to each child, where `var dispatched` is declared
a second time. That is **Z13** not being applied by the examples, it is AG3's
rebuild, and **no new failure class appeared** -- the default exposed nothing
that was not already there.

---

## 6. What this pass does NOT claim

* **It adds no conformance rule.** `zimpl.include_unresolved` was measured and
  declined; every other `zimpl.*` row of the ratchet's s3.1 stays `planned`.
* **It retires nothing**, and it edits no existing fixture, golden, assert, lane
  script, schema byte, CSV row or pack file.
* **It does not fix the pack.** Four examples still fail `--deep` and are
  recorded above for AG3 rather than repaired here.
* **It says nothing about an inline model whose id is not a legal file name.**
  The schema's `schema.id_pattern` is what makes `<modelId>.zpl` safe today; a
  pass that widens that pattern owns the consequence.
