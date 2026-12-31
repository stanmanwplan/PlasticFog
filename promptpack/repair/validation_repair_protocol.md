# Validation repair protocol

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

The validator refused. This file maps its stable error codes to what to
change. Every refusal names a code and the exact JSON Pointer it fired at;
read both before changing anything.

## The bounded-retry contract lives in the CALLER, not in you

You do not loop. You are handed a document and a refusal list, and you emit
ONE corrected document. Whether to send you another round, and how many
rounds are allowed, is the caller's policy and is enforced outside this
prompt. Do not announce a retry budget, do not ask for another attempt, and
do not emit a document you know is still wrong on the grounds that a later
round will fix it.

If a refusal is one you cannot repair without information you do not have,
emit `clarification_request` (or `unsupported`, under `fail_on_ambiguity`)
instead of guessing. A guessed repair that produces a second refusal costs
the caller a whole round.

## Reading a refusal

    error [run_spec.count_required] /runSpec/count: Run mode 'counted' requires 'count'.
           ^ code                    ^ pointer      ^ message

The **code** is stable and is what you match on. The **pointer** is where to
edit. The **message** is human text and may be reworded between builds;
never key a repair on its exact wording.

Multiple refusals are common and are usually independent. Repair all of them
in one pass. Two refusals at the same pointer usually mean one root cause.

A refusal from the DEEP gate carries one more field, and you match on it too:

    error [zimpl.compile_failed] /resources/models/press_line/source: subprob 10058 10058.zpl: *** Error 800: File 10058.zpl Line 63 : syntax error cause=syntax
           ^ code                 ^ pointer                            ^ which unit  ^ the compiler's first line          ^ cause

The **cause** is one of four tokens and it is what says which repair to reach
for. The line numbers in the message are the COMPILER's, counted in the staged
unit named just before them -- which for a child is `<serviceId>.zpl`, a file
that exists only inside the compile and whose contents are the master's
declarations followed by that child's template. A line number there does not
index your document.

## Schema-shape codes

| Code | What it means | Repair |
|---|---|---|
| `schema.required` | a required property is missing at the pointer | add it; do not invent a value the user did not give, ask if it is a policy choice |
| `schema.unknown_property` | a property that is not in the schema | remove it, or move its content to the property that does exist; a key you wished existed is not a key that exists |
| `schema.type` | wrong JSON type | correct the type; a number written as a string is the common case |
| `schema.enum` | value outside a closed vocabulary | the message lists the whole vocabulary; pick from it or emit `unsupported` |
| `schema.const` | a fixed value differs | usually `schemaVersion`; write the exact string |
| `schema.one_of` | a `oneOf` branch did not match | a placement or coupling block that mixes two branches; pick exactly one |
| `schema.min_items` / `schema.max_items` | list length | see the block's own rule; `placement.auto` is 1 to 4 |
| `schema.min_length` / `schema.min_properties` | empty string or object where content is required | fill it or remove the optional parent |
| `schema.minimum` / `schema.maximum` / `schema.exclusive_minimum` | numeric bound | `intervalSeconds` must be > 0; counts must be >= 1 |
| `schema.unique_items` | duplicate entries | de-duplicate; usually a repeated `dataRefs` or `returnScopes` entry |
| `schema.id_pattern` | an identifier is not a stable ID | use `[A-Za-z0-9_.-]`-style spellable identifiers; an id that cannot appear in a path or a topic name is not an id |
| `schema.hash_format` | a `sha256` is not 64 hex characters | omit it and let the codec resolve it, unless you computed it |
| `schema.unsupported_version` | `schemaVersion` names a version this build does not read | write `pf.problem_definition.v1` or `pf.problem_update.v1` |
| `schema.legacy_disabled` / `schema.legacy_import` | a legacy problem-package document | convert to `pf.problem_definition.v1`; the legacy form is an import path, not an output format |

## Topology codes

| Code | Repair |
|---|---|
| `topology.root_missing` | `rootNodeId` names no declared node |
| `topology.root_has_parent` | a boundary makes the root a child; the root has no parent |
| `topology.parent_missing` | a non-root node has no boundary naming it as a child |
| `topology.multiple_parents` | two boundaries name the same child; a node has one parent |
| `topology.cycle` | boundaries form a loop; the topology is a tree |
| `topology.disconnected` | a node is unreachable from the root |
| `topology.self_edge` | a boundary whose parent and child are the same node |
| `topology.duplicate_edge` | two boundaries between the same pair |
| `topology.service_id_duplicate` | two different nodes name the same explicit service ID; one service serves one node (a node's own several roles may share it) |
| `topology.node_ref` | a boundary or reference names a node that does not exist; check spelling before adding a node |
| `topology.level_mismatch` | declared `level` differs from actual depth; the root is 0 and each step down adds one |
| `topology.role_mismatch` | `role` (`master` / `mid` / `subproblem`) disagrees with the node's position, or a boundary's required service role is absent from the node |
| `topology.mixed_downward_paradigms` | one node masters some children price-directed and others resource-directed; split the node or make the child boundaries uniform |
| `topology.single_node_edges` | a single-node topology carrying boundaries; remove them |
| `topology.edge_count` / `topology.depth_limit` | a bound in the options was exceeded; the document is larger than this configuration accepts |

## Coupling codes

| Code | Repair |
|---|---|
| `coupling.declarations_required` | `mode: side_declaration` with no declarations; add them or use `authoring_convention` |
| `coupling.duplicate_key` | two declarations share a `couplingKey`; the key is an identity |
| `coupling.owner_outside_boundary` | **the ownership defect.** `ownerNodeId` must be the parent or the child of THIS boundary. See `modes/legacy_zimpl.md`; if you cannot tell who decides the symbol, ask rather than pick |

## Placement codes

| Code | Repair |
|---|---|
| `placement.auto_empty` | an `auto` list with no entries; state at least one alternative |
| `placement.auto_nested` | an `auto` alternative that is itself `auto`; flatten to one list, at most four entries |
| `placement.deep_requires_explicit` | **not a document error.** See below |

## Monolith codes

| Code | Repair |
|---|---|
| `monolith.unsupported_shape` | **not a document error either.** The `--monolith` assembler has no assembly rule for this shape and REFUSES it rather than approximating it. The pointer names what decides the shape -- today a `binding` the assembler cannot express (`lagrangian`, `primal_subgradient`), and only `dantzig_wolfe` on a price boundary and `benders` on a resource one are assembled. There are two answers: change the binding if the decomposition you meant is one of those two, or drop `--monolith` and validate without it. Your document is otherwise unaffected: the code appears only when `--monolith` was asked for, and nothing else in the build reads it |

### `placement.deep_requires_explicit` is not a defect in your document

It fires once per query-placed service binding, at
`/topology/nodes/<node>/services/<role>/placement`, and it means the REVIEWER
cannot judge the document rather than that the document is wrong. A dry run
contacts no registry, so it cannot resolve a `query` placement; it mints
placeholder service ids, and a document's data is keyed by real ones. Compiling
that graph would report Zimpl errors about ids you never wrote, so the stage
refuses WITHOUT COMPILING anything -- which is why the code is `placement.*` and
not `zimpl.*`, and why no `zimpl.` line accompanies it.

There are exactly two repairs and they answer different questions:

* **You want the deep gate.** Rewrite the placements as `explicit` with real
  service ids. Nothing else changes: the same models, the same data and the same
  topology compile clean.
* **You want discovery.** Leave the `query` placements alone and validate WITHOUT
  `--deep`. The document is valid, and its placements resolve at submit.

What is NOT a repair: changing the models, adding data, or converting to `auto` or
`spawn`. `auto` and `spawn` do not reach this stage at all -- nothing resolves
them in a dry run either, and they are refused above it.

## Run-spec codes

`runSpec` enforces its two applicability rules in BOTH directions, which is
deliberate: a field beside a mode that never reads it is a number the author
expects to matter.

| Code | Repair |
|---|---|
| `run_spec.count_required` | mode `counted` needs `count` |
| `run_spec.count_not_applicable` | `count` present and mode is not `counted`; remove it or change the mode |
| `run_spec.interval_required` | mode `interval` needs `intervalSeconds` |
| `run_spec.interval_not_applicable` | `intervalSeconds` present and mode is not `interval`; a cadence stated next to a count is read by nothing |

`cron` and `event_triggered` are not in the mode enum and are refused as
`schema.enum`. They are roadmap items and cannot be authored; do not spell
them and do not tell the user they are pending in the document.

## Solver codes

| Code | Repair |
|---|---|
| `solver.engine_role_incompatible` | the engine is not legal for this service role; check the role table in the core and the snapshot's `engines` |
| `solver.guarantee_fallback_engine_required` | `onUncertified.action: fallback` with no `engine`; name one, it is not defaulted |
| `solver.guarantee_fallback_engine_role_incompatible` | the named fallback engine is illegal for this role; a fallback that could not be taken is not a fallback |
| `solver.guarantee_fallback_engine_unused` | WARNING, not an error: an `engine` beside `action: refuse`. Remove it or change the action |
| `solver.gpu_capability_unverified` | WARNING: `kind: gpu` is an assertion about a machine no document can settle. Silence it with a placement query requiring the `gpu` capability, or leave it and say so |

## Results-scope codes

| Code | Repair |
|---|---|
| `results.scope_node_ref` | `returnScopes` names a node that does not exist |
| `results.scope_not_master` | `returnScopes` names a node with no master-side role. A leaf subproblem holds no results envelope of its own; name its parent instead |

## Catalog codes

| Code | Repair |
|---|---|
| `catalog.application_id` | `applicationId` is not a stable ID; a catalogue key that cannot be spelled in a path or a topic name is not a key |

## Zimpl codes: the model text itself

Two families, and which gate refused you tells you which one you are in.

### From the CODEC, before anything is compiled

| Code | Repair |
|---|---|
| `zimpl.marker_pairing` | a `#@begin_constraints` with no `#@end_constraints`, or the reverse. Pair them |
| `zimpl.marker_nested` | a region opened inside another. One region may hold as many rows as you like, so nesting is never needed; flatten it |
| `zimpl.marker_order` | `#@end_constraints` before its `#@begin_constraints`. Swap them |
| `zimpl.marker_line` | a marker line carrying leading or trailing text, including a stray space or a comment. The line must be EXACTLY the directive -- and a comment that merely SPELLS the directive fires this too, so do not write the directive in prose beside the marker |
| `zimpl.marker_first_line` | a `#@begin_constraints` on line 1. Put a header comment above it: the listener searches for the directive after a newline, so a first-line region is never stripped |

### From the DEEP gate

`zimpl.staging_failed` means the plan could not assemble a master's compile group
at all, and it is reported at that master's `/source`. You will not normally see
it: the codec's marker rules refuse the documents that would produce it before the
deep stage is entered. If it does arrive, the master's group is malformed rather
than its text -- check that every child of that master carries a `modelRef` and
that the master's includes name templates it actually has.

`zimpl.compile_failed` is the one you will see.


One code, four causes, and the cause is the repair. The pointer is always
`/resources/models/<model>/source` -- the smallest node an edit would touch.

| `cause=` | What the compiler could not do | Repair |
|---|---|---|
| `syntax` | it could not parse the staged unit | read the message's file and line. If the unit named is `<serviceId>.zpl` the defect is in the master's declarations or in that child's template, because the unit is both; if it is `Pf.zpl` it is the master's own text or an included template |
| `data_unresolved` | it could not open a file a `read` statement names | the name is in the message. Declare a `resources.data` entry whose id gives that bare name -- an inline resource is `<dataId>.data` -- and put it in the `dataRefs` of the CHILDREN of the master that reads it. A master's own `dataRefs` are not what feed its compile |
| `include_unresolved` | it could not open a file an `include` statement names | the include must name a child template of THAT master. An inline child's staged name is `<modelId>.zpl`, its own key in `resources.models`; a file child's is its bare basename. Correct the include, or attach the child you meant |
| `other` | a real refusal that is none of the three | a duplicate declaration, a semantic Zimpl error, an empty entry name. Read the message; it is the compiler's own words |

**`Name "..." already in use` arrives as `cause=other` and it has one usual
cause**: the master carries no `#@begin_constraints` region, so its whole
declaration block was prefaced into the child and every variable it declares is
declared twice. Add the markers around the master's own rows. Section 5 of the
core says why.

**`Error 106: Empty LHS, constraint trivially violated` also arrives as
`cause=other`**, and it means a per-child row generated over an empty index set.
Add the `with card({...}) > 0` guard.

**An unresolved include and an unresolved data file are the SAME diagnostic
shape** -- a master resolves its includes out of the DATA files of its own compile
request -- and the file name is the only thing that tells them apart. That is why
the cause token exists, and why you should read it rather than the message's
shape.

### One thing this code never means

`zimpl.compile_failed` is not a ratchet and not a capability statement: it reports
what the compiler said about text in your document, so there is always something to
edit and it is at the pointer given. Do not answer it by removing the model, and do
not answer it by changing the engine -- the compile happens before any engine is
chosen.


### The CONFORMANCE rules -- what the conventions say, not what the compiler said

These arrive from the deep gate too, and they are a different kind of statement.
`zimpl.compile_failed` reports what the COMPILER said. Each code below reports
that your model compiles perfectly well and breaks an AUTHORING CONVENTION whose
consequence the compiler cannot see -- in two cases, a consequence that is silent
and produces a WRONG ANSWER rather than a failure.

Read them off the compiled artifacts, so you cannot reproduce them by reading the
document alone. The repair is always at the pointer given.

| Code | What it means | Repair |
|---|---|---|
| `zimpl.row_spans_two_children` | a row that is not named `rmp_*` carries TWO of the master's children's service ids. Refused at `--deep` and by the master's setup: the block generator would assign it to whichever id its scan reaches FIRST, so the row would constrain one child and not the other, and the model would solve a different problem | RENAME it `rmp_*`. A row relating variables of two children, or a master variable to a child variable, IS the master's row. That is what the `rmp_` prefix means, and a master row is written to no block |
| `zimpl.objective_leaks_sibling_columns` | a compile unit's model declares a column carrying a service id that is neither its own nor one of its own children's. Usually the master's objective is missing its `with <s> in subprob_ids` guard, so the objective travels into every child through the stub and leaves the sibling's columns alive | add the guard: `minimize c: sum <s,x> in S with <s> in subprob_ids do (...)`. The guard is a DISTRIBUTION requirement, not a filter -- it is a no-op at the master and load-bearing at every child |
| `zimpl.constraint_region_scope` | a row not named `rmp_*` sits INSIDE `#@begin_constraints`, or an `rmp_*` row sits OUTSIDE it | move it. Inside the region is COUPLING and coupling is the master's; outside is the shared declaration block that gets prefaced into every child |
| `zimpl.block_unassigned` | the block generator refused the master's compiled model. The message carries the generator's own words and names the row or file | most often the per-child id collection is missing: a price master needs a `resources.data` entry whose bare name is `subprobs.data`, declared on the `dataRefs` of its CHILDREN. A master's own `dataRefs` are not what feed its compile |
| `coupling.symbol_unresolved_master` | a resource boundary's `parentSymbol` is not a column of the PARENT's compiled model | correct the symbol to one the master's model declares, or declare it. The message names both. The runtime does not check this side at all, so it would otherwise reach a live run |
| `coupling.symbol_unresolved_child` | a resource boundary's `childSymbol` is not a column of the CHILD's compiled model | the same, on the child. The two vocabularies may differ on purpose -- the child translates -- but each name must exist on its own side |
| `zimpl.integer_recourse_column` | a resource subproblem's compiled model declares an INTEGER column | make the recourse CONTINUOUS. Every cut a resource child produces comes from LP duality, so an integer column makes the cuts invalid rather than weak -- and an invalid cut is adopted as a constraint and the answer reported as optimal. Changing the ENGINE does not fix this; the model is what is checked |
| `zimpl.recourse_cost_not_pure_feasibility` | on the mixed shape, the inner master gives the epigraph a nonzero objective coefficient | remove the epigraph from that model's objective. You will normally meet `boundary.recourse_cost_not_supported` from the codec first, which says the same thing at the boundary |

**Two of these eight are the reason the deep gate exists.**
`zimpl.objective_leaks_sibling_columns` is
SILENT: a run that breaks it completes, reports `optimal` and gives the
wrong number; `zimpl.row_spans_two_children` is refused by the master's setup as well. Do not treat either as cosmetic.

## `coverage.*` -- INFORMATIONAL, and never a defect

| Code | What it means | Repair |
|---|---|---|
| `coverage.unproven_shape` | **informational: not a defect.** The definition is VALID and EXECUTABLE. It says that one dimension of it -- a depth, a paradigm/binding shape, an engine at a role and level, or a placement form -- has never been RUN end to end by any lane, so nothing in this repository can tell you it works | **change nothing.** Run it through `run_document.sh` to prove it; the message names the nearest proven combination. Then add the row it prints to `tests/e2e/coverage.tsv`. If the noise is unwanted, `--no-advisories` suppresses these items and only these |

**How to tell an advisory from an error without reading the prose.** The report
line begins `advisory`, never `error`;
the code family is `coverage.`; and the exit
status is unaffected. An advisory never appears without `--deep`, is never read by
`pf spec import` or `pf run`, and there is no prompt and no gate attached to it --
there is nothing to agree to.

**Do NOT repair an advisory by editing the document toward a proven row.** Picking
a different engine to silence it would change what the user asked for in order to
quiet a message that explicitly says nothing is wrong. If the user's shape is
unproven, say so in `warnings[]` and leave the shape alone.
## Codes ending in `_not_executed`

A code whose suffix is `_not_executed` is the **capability ratchet**, not a
document error. It means the document is VALID and states something this
build does not execute yet; the message names the pass that retires the
refusal.

Do not repair these by mangling the document. Either remove the block and
tell the user in `warnings[]` what was dropped and which pass restores it, or
emit `unsupported` naming the snapshot field. Never rewrite a ratchet refusal
into an approximation of what was asked for.

## After repair

Re-read the repaired document against the core's invariants before emitting
it. A repair that satisfies the code it was aimed at and breaks a different
rule is a wasted round, and the two most common instances are:

* removing a node to satisfy `topology.node_ref` and creating
  `topology.disconnected`;
* changing a paradigm to satisfy `topology.role_mismatch` and creating
  `topology.mixed_downward_paradigms` at the parent.

And re-run BOTH gates, in order. A repair aimed at a codec code can break a
compile -- renaming a node changes the service id embedded in nothing, but
renaming a MODEL changes the name every `include` of it must use, and moving a row
out of a constraint region puts it into every child. A repair aimed at a compile
code can break the codec: deleting a marker to silence `Name ... already in use`
produces `zimpl.marker_pairing` instead.
