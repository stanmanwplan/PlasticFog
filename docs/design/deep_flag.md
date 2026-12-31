# The deep flag (pass AG1c)

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

What `pf_App --dry-run --deep` is, what `pf spec validate --deep` reaches, which
codes the reviewer emits and at which JSON Pointers, and -- the part that took
two passes to settle -- which documents it can judge at all. Companion to
[`staging_units.md`](staging_units.md) (AG1a: the text rules) and
[`staging_plan.md`](staging_plan.md) (AG1b: the walk and the parity targets),
which between them made this pass possible by proving that
`pf_App --dry-run --dump-staging` stages **exactly** what the services compile.

**Two AG1c reports exist and both are cited here.**

| Report | Outcome |
|---|---|
| `~/pf_run_reports/ag_pass1c_20260817T104645Z.md` | **AMBER -- STOPPED at T2(a).** Rev 1. It built T1, measured the query-placement wall, changed no file |
| `~/pf_run_reports/ag_pass1c_20260817T114235Z.md` | this pass, Rev 2 |

---

## 1. What was left, and what this pass adds

AG1a and AG1b together removed every reason to re-derive a staged byte: the text
rules live in `pf_ZimplStaging` and `pf_BlockPlan`, the walk lives in
`pf_StagingPlan_Graph`, the assembly lives in `pf_StagingPlan`, and two parity
targets judge the plan and the runtime against goldens neither of them wrote.
Both passes said the same thing about what they were not doing:

> **No `--deep`**, no `pf spec validate` change, no `pf_Cli.cpp` edit, and no
> link edge on `pf_App` to the Zimpl compiler.

This pass adds exactly that, and nothing else: the flag, the link edge, the
in-process compile, the codes, the pointers, the pass-through, and the tests that
pin them. **It adds no conformance rule** -- that is AG2 -- **no manifest, no
monolith oracle and not one byte of pack text.**

**This is the campaign's first pass that ADDS BEHAVIOR.** Everything before it
moved code and proved the move changed nothing. So the governing claim here is
the opposite kind, and it is stated as a byte claim: **with the flag off, this
build is the previous build.** Measured, not asserted -- see section 7.

---

## 2. `pf_App --dry-run --deep [--source-root <root>]`

* `parseArgs` learns `--deep`. **Without `--dry-run` it is an error**, not a
  silent no-op, for the same reason `--dump-staging` is: the reviewer compiles
  the PLAN, the plan is built from the PROJECTION, and the projection is what
  the dry-run path stops at. On the submission path the services compile these
  units themselves.
* `selectsGeneralizedPath()` learns it, because that predicate is what routes
  argv to the generalized path at all.
* `--deep` and `--dump-staging` may be combined and are independent.
* It runs **after the projection succeeds and its warnings are printed, and
  BEFORE the compatibility verdict** -- the same point `--dump-staging` occupies.

### The order of authority: the codec first, always

`--deep` is the SECOND gate and never the first. A document the codec refused
never reaches the stage, because `submitFile()` returned above it and printed the
codec's own report. That is not an argument, it is what
`tests/fixtures/deep_adversarial/control_marker_codec` measures from outside the
binary: an unmatched `#@begin_constraints` produces the codec's
`zimpl.marker_pairing` and **no** `zimpl.compile_failed` and **no**
`zimpl.staging_failed` line, because the reviewer never ran.

A code the reviewer emits therefore always names a **rule**, never a stage. The
`zimpl.*` family is the authoring conventions'; `placement.*` is the document's.

### One walk, shared rather than copied

The round trip, the adapter and the plan are the SAME code path
`--dump-staging` uses. AG1b's `writeStagingDump()` opened with a prologue --
`reconstructGraph()`, `buildStagingInput()`, `pf_StagingPlan::build()`, three
stderr refusals -- and that prologue is now a shared
`buildRoundTripPlan(graph, flagLabel, consequence, walk, plan)` that both flags
call. The flag name is a parameter so `--dump-staging`'s three refusal messages
stay byte-for-byte what they were; `pf_StagingParity` is what re-proves it.

**Follow-up F-D, applied.** AG1b recorded that the round trip runs with
`std::cout`'s streambuf pointed at a local sink -- `pf_GraphMap`'s reader is full
of `#if Debug_Output == 1` writes and `pf_Globals.h:37` defines `Debug_Output`
as `1` -- and that a genuine error printed during it was therefore swallowed. It
no longer is: **on failure the sink's contents go to stderr before the refusal
line.** On success the sink is still discarded, which is what preserves the byte
claim.

### `pf_DeepCheck` -- DDS-free, and that is a decision

The obvious shape would have been "takes the reconstructed graph". It does not:
it takes the **plan**. Everything the unit names -- `pf_StagingPlan`,
`pf_ProblemInput_Report`, `pf_ZimplSeam` -- is already DDS-free, so the whole
unit is:

```
$ g++ -std=c++17 -fsyntax-only -I. -Ipf_zimpl pf_DeepCheck.cpp
EXIT 0
```

against the control that made AG1b split the way it did:

```
$ g++ -std=c++17 -fsyntax-only -I. <TU including pf_Graph.h>
In file included from ./pf_GraphMap.h:8, from ./pf_Graph.h:8, ...   FAILS
```

Taking the graph would have imported `pf_Graph.h` and with it `ace/Log_Msg.h`,
which is the exact wall AG1b measured and split around. `sourceRoot` is not a
parameter either, and cannot usefully be one: every byte a unit compiles is
already carried in the request as a virtual file, because the codec resolved the
files before the projection ran. The adapter, the round trip and the pointer map
stay in `pf_Submit_Flow.cpp`, where `--dump-staging` already performs them and
where the DDS types live.

The dividend is that `classify()` is reachable from a `unit;fast;public` target
that links `pf_DeepCheck.cpp` and the compiler library and nothing else.

### The compile goes through the seam

`pf_ZimplSeam::compile()` is what the two solver managers call, and it needs no
manager and no `MaterializeDir`: it is a free function over process-wide statics
(`pf_ZimplSeam.cpp:306-322`, `compiler()` and `cache()` both function-local).
**That was PROBED before a line was written**, and it is why `pf_ZimplSeam.*` was
not edited at all.

Per unit, in plan order, the reviewer builds a `pf_ZimplCompileRequest` from what
the plan already decided -- entry name and bytes, the data files, `conNameFormat`,
`generateTbl` -- and sets **`StorageMode` `MemoryOnly` on every request**. The
reviewer never materializes: a `Hybrid` compile leaves its staging directory
behind for the caller to own, and a dry-run reviewer owns nothing. Every
`staging_parity` golden records `storageMode=MemoryOnly`, so this is also what
the services ask for.

---

## 3. The codes, the pointers, and the classifier

| Code | Raised when | Pointer | Pinned by |
|---|---|---|---|
| `zimpl.compile_failed` | a staged compile unit did not compile | `/resources/models/<entryModel>/source` | `pf_DeepInventory` (4 cases), `pf_SpecValidateDeep` |
| `zimpl.staging_failed` | the plan reported a master group it could not assemble | the offending master model's `/source` | `pf_DeepInventory`, as an **absence** |
| `placement.deep_requires_explicit` | a service binding uses `query` placement | `/topology/nodes/<node>/services/<role>/placement` | `pf_DeepInventory` (`query_placement_control`, 4 items) |

### Why the pointer carries `/source`

Because that is the tree's own `zimpl.*` discipline rather than a choice made
here. The codec's `zimpl.marker_pairing` fires at `itemPointer + "/source"`
(`pf_ProblemInput.cpp:666-671`, where `itemPointer` is
`/resources/models/<id>`), so the reviewer's `zimpl.compile_failed` and the
codec's `zimpl.marker_pairing` now name **the same node in the same spelling** --
and `control_marker_codec` is the case where a reader can see the two side by
side. A compile failure is a statement about a model's SOURCE, and the source
node is the smallest thing a repair would edit (plan decision A4).

**Line numbers live in the MESSAGE, never in the pointer.** A pointer addresses a
document node; the node is the model.

### Which model is the ENTRY model

`pf_ProblemGraph_Builder` creates one module per (node, service role) pair, keyed
by `placementKey()`, and the same pair names the model it was projected from
(`pf_ProblemGraph_Builder.cpp:806-893`). Walking the document's services and
asking the graph for the module at that key gives
`moduleId -> /resources/models/<modelRef>/source`, which yields the mission's
three cases without special-casing any of them: a leaf's template model for a
leaf, a mid's own model for a mid half, the root model for the root.

### The message

```
<role> <serviceId> <entryFileName>: <the compiler's FIRST diagnostic line> cause=<token>
```

**The FIRST line, deliberately.** The bridge's closing line carries the pinned
Zimpl commit (`zimpl=c3f9d4debe2d`), and a message carrying a vendor hash would
make every expectation brittle across a vendor bump. A check in
`pf_DeepCheck_Tests` states that claim rather than leaving it to a comment.

### The classifier, and why the file test runs FIRST

The four rules were read off **three real diagnostics**, captured through the
facade in scratch directories before the classifier was written
(`pf_ZimplParityTool --backend inprocess`), and re-captured byte-for-byte at
Rev 2:

```
syntax    *** Error 800: File Pf.zpl Line 3 : syntax error
          *** subto lo: x >>= 1;
          ***             ^^^
include   Missing_Child.zpl: No such file or directory
data      missing.data: No such file or directory
          *** File: Pf.zpl Line 1
          *** set S := { read "missing.data" as "<1s>" };
          ***                                          ^^^
```

```
1. a line "<name>: No such file or directory", <name> ends ".zpl"  -> include_unresolved
2. the same shape, any other name                                  -> data_unresolved
3. otherwise, a line containing "syntax error"                     -> syntax
4. otherwise                                                       -> other
```

Two facts those quotes settle, neither predictable from the headers:

1. **An unresolved include and an unresolved data file are the SAME diagnostic
   shape**, because a master resolves its `include`s out of the DATA files of the
   same request (`nested_pf003m/1038_rmp` carries `Sub_01.zpl` as `data`, not as
   a source). **The name is the only thing that tells them apart.**
2. **The data case carries a caret line that looks like a parse error.** A
   classifier that asked "does this look like a syntax error" first would
   misclassify every unresolved data file. **The file test must run first, and
   that ordering is a measurement rather than a preference** -- pinned by a
   `pf_DeepCheck_Tests` case that says so, including one where a diagnostic
   carries both shapes at once.

`other` is a real bucket, not a failure of nerve: a duplicate declaration, a
semantic Zimpl error and an empty entry name are all genuine refusals and none of
them is one of the three shapes. A bucket that says "other" is better than a
bucket that guesses.

---

## 4. `--deep` REQUIRES RESOLVABLE SERVICE IDS

This is the rule Rev 1 stopped to establish, and it is the most consequential
paragraph in this memo.

A dry run cannot resolve a `query` placement. The tree says so itself, in the
block that mints the substitutes:

```
// Query placements have no resolved IDs in a dry run. Substitute
// clearly-labelled placeholders so the projection can still be built
// and printed; explicit placements are honoured for real, so a fully
// explicit definition dry-runs to exactly the graph it would publish.
std::uint64_t placeholder = 900000000000000001ULL;
```

**The contrapositive is the finding: a query-placement definition does NOT
dry-run to the graph it would publish.** Its service ids are
`9000000000000000NN`, and a document's own data files are keyed by real ids, so
a reviewer that compiled that graph would report Zimpl errors about ids the
author never wrote. Rev 1 measured exactly that on
`tests/fixtures/wb002/Wb_002_query.problem.json` -- four `zimpl.compile_failed`
items, `Unknown index` on the master and `Empty LHS` on each leaf -- and then
measured the decisive control: **the same models, the same data and the same
topology, with only the four placements rewritten to explicit real ids, compile
rc=0 with empty stderr.** The models were right, the data was right, the plan was
right and the reviewer was right. The only variable was the placement mode.

So the stage **refuses without compiling**:

```
$ pf_App --problem tests/fixtures/wb002/Wb_002_query.problem.json \
         --source-root <staged wb002 root> --dry-run --deep
rc=4

Deep validation failed for '.../Wb_002_query.problem.json':
error [placement.deep_requires_explicit] /topology/nodes/fleet/services/priceMaster/placement: deep validation requires resolved service ids; this binding uses query placement -- make it explicit, or validate without --deep
error [placement.deep_requires_explicit] /topology/nodes/vehicle_1/services/priceSubproblem/placement: ...
error [placement.deep_requires_explicit] /topology/nodes/vehicle_2/services/priceSubproblem/placement: ...
error [placement.deep_requires_explicit] /topology/nodes/vehicle_3/services/priceSubproblem/placement: ...
```

One item per query-placed binding, naming the limitation AND the repair. **The
code is `placement.*` rather than `zimpl.*` on purpose**: no authoring rule was
broken and no unit was compiled. It is a capability statement about the reviewer,
addressed to the smallest node a repair would edit.

`auto` and `spawn` never reach the stage -- `translatePlacements()` refuses them
above it with `exit_PlacementUnresolved` -- so `query` is the only unresolved
kind the reviewer can meet.

**The lift, ledgered rather than built:** resolving placements against the LIVE
REGISTRY inside `pf spec validate --deep`. The conductor has a registry to ask
and `pf_App --dry-run` deliberately does not contact one, so a deep validation
that wanted real ids for a query placement would have to be a different verb with
a different promise. That is a later pass's decision, and it is recorded here so
that it is a decision rather than a discovery.

---

## 5. `pf spec validate --deep`

| Piece | Change |
|---|---|
| `pf_Cli.cpp` | `Invocation` gains `bool deep`, on the `--follow` pattern; one argument beside `--follow`; one usage line; `args.emplace("deep", true)` in the `validate` branch **only when the flag was given** |
| `pf_Conductor.cpp` | the `spec.validate` argv becomes a `std::vector<std::string>` and `--deep` is pushed when `readBoolean(args, "deep", false)` |

**The absent-flag argv is byte-identical**, and that is visible in the diff
rather than argued:

```
HEAD  {"--problem", documentPath, "--source-root", sourceRoot, "--dry-run"}

now   std::vector<std::string> childArguments = {
          "--problem", documentPath, "--source-root", sourceRoot, "--dry-run"};
      if (readBoolean(args, "deep", false)) childArguments.push_back("--deep");
```

Same five arguments, same order, and nothing is emplaced into the verb's `args`
object when the flag is absent, so a conductor serving an old CLI sees exactly
what it saw before.

### The lane asserts on `logPath`, not on `refusals`

The conductor fills `refusals` from a filter for `ERROR` / `WARNING` / `refus` /
`not executed`, and a report line reads `error [code] pointer: message` --
**lowercase** -- so a deep refusal does not appear there. The verb returns
`logPath`, which is the whole of `pf_App`'s output, and that is what
`pf_SpecValidateDeep` reads. Widening the filter is a change to a shape other
passes depend on and was outside this pass's grant; it is follow-up **F-8**.

Two things the lane measured that are worth knowing before writing another
caller of this verb:

* **The CLI prints the verb's `data` object FLAT.** `valid`, `exitCode`,
  `logPath` and `refusals` are top-level keys of the JSON, not keys of a nested
  `data`.
* **Every validation writes the SAME log file.** `<runRoot>/validate.log` is
  removed and rewritten per call, so the `logPath` two invocations return is one
  path and the second has already overwritten the first. **A caller that wants
  to keep a validation log must copy it.** The lane does, and it found this the
  hard way: a check comparing a no-flag log against a `--deep` log was reading
  the `--deep` log twice.

The lane's thirteenth check is the one that matters most: the same document is
**accepted without the flag and refused with it**, so the flag demonstrably
traveled CLI -> control socket -> conductor -> child argv -> `pf_App`.

---

## 6. `pf_App` links `pf_zimpl_compiler`

AG1a and AG1b both recorded this edge as "AG1c's cost to pay". This pass paid it:

```cmake
target_sources(pf_App PRIVATE pf_DeepCheck.cpp)
target_include_directories(pf_App PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/pf_zimpl)
target_link_libraries(pf_App PRIVATE pf_zimpl_compiler)
```

Proven on the binary rather than in the build file:

```
$ nm -C build/pf_App | grep -c "pf_ZimplSeam::compile"
6            (0 at HEAD)
```

**The fatal-configure consequence, stated rather than discovered.** The
Zimpl-not-found branch at `CMakeLists.txt:1222-1230` is a `FATAL_ERROR` whose
message names `pf_RmpService` and `pf_SubService` as the reason. **`pf_App` is
now in that set too.** A configure that cannot find Zimpl already fails there; it
would now additionally have produced a `pf_App` that cannot link, which is
exactly the undefined-reference wall that message exists to name instead of.

---

## 7. What is measured, and the one honest limit

| Claim | How it is measured |
|---|---|
| flag OFF is today's bytes | `pf_App --dry-run` vs `--dry-run --deep` on `Pf_e001.problem.json`: stdout `cmp`-identical at **13283 bytes**, which is AG1b's own recorded figure for this document; stderr identical at 0 bytes |
| a PASSING document adds nothing | 27 of 32 fixture documents PASS with `STDOUT_IDENTICAL`; the reviewer appends no report item on success |
| the codec still refuses first | the 4 codec-refused fixture documents are `STDOUT_IDENTICAL` with and without the flag; `control_marker_codec` asserts the deep code's ABSENCE |
| every code is pinned by code AND pointer | `pf_DeepInventory`, 6 cases, through the real binary |
| the pass-through works end to end | `pf_SpecValidateDeep`, 13 checks, real CLI + real conductor |
| staging did not move | `pf_StagingParity` 4 PASS + 1 SKIP and `pf_StagingRedump` 5 PASS, byte-identical against the AG1a/AG1b goldens |

### The limit, stated because it would otherwise look like a contradiction

**The flag-off byte claim holds for documents that PASS.** A `--deep` failure
returns before the compatibility verdict is printed, so on a FAILING document
stdout is SHORTER than flag-off. That is intended -- the stage sits before the
verdict and the exit follows the dry-run path's existing rule
(`exit_InvalidProblem`, the same rule the validation failure above it follows) --
but it means the claim is about passing documents, and the sweep records
`STDOUT_DIFFERS` for exactly the refused ones rather than hiding it.

---

## 8. What this pass did NOT do

* **No conformance rule.** Every `zimpl.*` row of the AG ratchet's section 3.1
  stays `planned` for AG2. The reviewer reports what the COMPILER said; it
  checks no authoring convention of its own.
* **No manifest, no monolith oracle, no pack text.** AG2's, AG2b's and AG3's.
* **No schema byte.** `pf_problem_input.schema.json` is unchanged against
  `fr-complete-v1`.
* **No fixture model or document was edited**, and `Wb_002_query` in particular
  was not touched -- it is referenced read-only by `query_placement_control`.
* **No pack example was fixed.** All six FAIL `--deep`, in two classes, and both
  are recorded as findings for AG3 (F-2 and F-3) with the diagnostics quoted.
  The reviewer was NOT adjusted to pass them, and the reason it should not be is
  measured: the runtime's own RMP manager derives its `entryFileName` from the
  same `getRmpSourceCodeFile()` accessor the plan uses
  (`pf_RmpService_Solver_Manager.cpp:1471-1474` against
  `pf_StagingPlan_Graph.cpp:233`), so an all-inline master reaches the real
  compile with the same empty entry name. **The reviewer is right about those
  documents.**
* **No capability field.** The optional T5a was DECLINED on a measurement, not
  skipped: `pf_PromptPack_Conformance`'s drift guard fails any difference
  outside the cuOpt probe fields (`"the drift is OUTSIDE cuopt -- no probe can
  explain it"`), and the committed snapshot is AG3's to regenerate. Adding a
  top-level `validate` key while leaving the snapshot alone would have turned a
  green target red. Recorded as follow-up **F-9**.
* **`zimpl.staging_failed` is unreachable today, and is kept anyway.** The
  codec's marker rules refuse the only document that would produce it before
  `--deep` is entered, which `control_marker_codec` pins as an absence. It stays
  in the reviewer because the plan can report the status and a reviewer that
  dropped it on the floor would be lying by omission.
