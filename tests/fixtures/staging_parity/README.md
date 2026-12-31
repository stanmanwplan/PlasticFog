<!-- Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0. -->

# Staging parity fixtures

Frozen, byte-for-byte, the **runtime's own** `pf_ZimplCompileRequest` content for
every compile unit four end-to-end lanes produce.

Where [`zimpl_parity`](../zimpl_parity/) freezes the COMPILE (inputs ->
artifacts), this fixture freezes the STAGING: what the distribution decided each
service should compile. The two are complementary and the boundary between them
is the request object itself.

These goldens exist because **a live run leaves nothing behind to compare
against**. The seam materializes `Pf.mps` and `Pf.block` on the RMP side and
`<id>.mps` on the subproblem side, never the `.tbl` and never the staged
sources, and removal is by enumerated unlink at the next `open()`, at manager
destruction, and at process exit (`pf_ZimplSeam.cpp`). The staged `.zpl` and
`.data` files are VIRTUAL -- they exist only as bytes inside the request. So the
oracle had to be captured deliberately, from the runtime, before anything is
extracted.

---

## Provenance

Every byte under `<case>/golden/` is written by
`pf_ZimplSeam::dumpRequest()` behind `PF_ZIMPL_DUMP_DIR`, called by the two
solver managers immediately before `pf_ZimplSeam::compile`
(`pf_RmpService_Solver_Manager.cpp`, `pf_SubprobService_Solver_Manager.cpp`).
Nothing here is hand-written, and nothing is derived from a second reading of
the staging rules: the oracle is the runtime.

* repo HEAD `90e60c9`
* captured 2026-08-16, BEFORE the staging extraction
* the four lane invocations, each run once with
  `env PF_ZIMPL_DUMP_DIR=<scratch>/<case>` set per invocation and never
  exported:

```
tests/e2e/run_scenario.sh --scenario pf002              --domain 260 --inforepo-port 12360
tests/e2e/run_nested.sh                                 --domain 260 --inforepo-port 12360
tests/e2e/run_resource.sh                               --domain 260 --inforepo-port 12360
tests/e2e/run_nested.sh --mixed-lane                    --domain 260 --inforepo-port 12360
```

**The capture is deterministic.** Each lane is run a SECOND time into a second
scratch directory and `diff -r`'d against the first: all four cases
byte-identical, module ids included.

### Placement

A staging-parity case must use EXPLICIT placement throughout, because the
goldens carry resolved SERVICE IDS and any other placement form would mint
different ones on a later run.

| Case | Document | Placement |
|---|---|---|
| `nested_pf003m` | `tests/fixtures/pf003m/Pf_003.problem.json` | `"placement": { "explicit": { "serviceIds": [ ... ] } }` -- 6 of 6 bindings |
| `resource_pf004b` | `tests/fixtures/pf004b/Pf_004b.problem.json` | same form -- 3 of 3 bindings |
| `mixed_pf005x` | `tests/fixtures/pf005x/Pf_005x.problem.json` | same form -- 6 of 6 bindings |
| `flat_pf002` | none | the pf002 e2e lane is the LEGACY `.ini` path |

**`flat_pf002` submits no problem document at all.** `run_scenario.sh
--scenario pf002` installs `app/Pf_002.zpl` as `app/Pf.zpl` and launches
`pf_App --demo`, the built-in demonstration, so the generalized path never runs; the service
ids come from the staged `sub*/pf_Subprob_Service_Id.ini` files, which are
explicit in the strongest available sense and are equally stable across runs
(`1038`, `10038`, `10048`, `10058` in every capture). The only pf002 problem
document in the tree, `examples/Pf_002.problem.json`, uses `query` placement
and is therefore NOT the source of this case.

---

## Layout

```
<case>/case.env                      KEY=VALUE descriptor: document, sourceRoot,
                                     lane, unit count, and one unit.<k> line
<case>/golden/<serviceId>_<role>/
        request.txt                  the scalar fields, then one `source` and one
                                     `data` line per file IN REQUEST ORDER
        sources/<logicalName>        the exact bytes of each source file
        data/<logicalName>           the exact bytes of each data file
MANIFEST.sha256                      sha256 of every file above
```

A `logicalName` carrying a path separator is written under a sanitized name and
the mapping is stated in `request.txt` as a `sanitized` line. No case in this
fixture needed one: `inner/subprobs.data` reaches its service under the bare
name `subprobs.data`, which is the rule rather than an accident.

| Case | Shape | Units |
|---|---|---|
| `flat_pf002` | flat price/DW, legacy `.ini` path | 4 -- 1 RMP + 3 subproblems |
| `nested_pf003m` | 5 nodes, a MID, all price/DW | 5 -- 2 RMP (root + mid) + 3 subproblems |
| `resource_pf004b` | flat resource/Benders | 3 -- 1 RMP + 2 subproblems |
| `mixed_pf005x` | the factory shape: price over a mid whose downward face is resource | 5 -- 2 RMP (root + mid) + 3 subproblems |

### The unit order in `case.env` is an ENUMERATION, not a wire order

`unit.<k>` lists subproblem units by ascending service id, then RMP units by
ascending service id. That is a stable listing and nothing more. **The runtime
issues these requests from INDEPENDENT SERVICE PROCESSES, concurrently, and
defines no total order over them** -- measured: the capture's `request.txt`
modification times tie in groups, and the group that came first differed
between the two `nested_pf003m` runs while every byte stayed identical. Block
ORDER, which is a real ordering and a different question, is decided by
`pf_RmpService_Rmp_Listener.cpp:179-193` from arrival order of the RMP module's
`assocSubprob_seq` -- an arrival order the staging walk makes ascending service
id, the block order's rule -- and is not what these files record (`blocks.txt`,
below, is).

---

## What the goldens measure

Three conventions are visible in the frozen bytes and were verified from them
rather than from the memo:

* **Z51, the trailing-newline asymmetry.** The subproblem side appends `"\n"`
  to the entry bytes and the RMP side does not. Measured on the four resource
  children, which are not prefaced with their master's model and therefore
  carry exactly one model's bytes: `resource_pf004b/10058_subprob` is byte-for
  -byte `resource_pf004b/1038_rmp/data/Robot_A.zpl` plus one `0x0a`, 1453 -> 1454
  bytes, and the same holds for `10048`/`Robot_B.zpl` and for both
  `mixed_pf005x` robots at 2263 -> 2264.
* **Z16 / Z17, the `per_service_id` narrowing.** A master receives the
  collection WHOLE: `nested_pf003m/1038_rmp/data/subprobs.data` is
  `1048\n10038\n10048\n10058` -- every subproblem service id in the DOCUMENT,
  the mid's sub-half among them, not the root's own children. A leaf receives
  exactly one: `nested_pf003m/10058_subprob/data/subprobs.data` is `10058`.
* **Z34, a mid's own inner ids.** At the mid, the document-wide collection
  arrives as `inner_ids.data` and is still whole
  (`1048\n10038\n10048\n10058`), while the mid's own `inner/subprobs.data`
  arrives under the BARE name `subprobs.data` carrying `10048\n10038\n` -- its
  own two children, and the reason its block generator can resolve them.

---

## Refreshing

The rule is [`zimpl_parity`](../zimpl_parity/README.md)'s, quoted verbatim
because it is the same rule and a second wording would be a second rule:

> Do not edit a golden. Re-run the pf002 lane, copy the RMP and subproblem
> working-directory inputs, regenerate with the CLI, confirm the result matches
> the live run's own files, and rewrite `MANIFEST.sha256`.

> A golden that changes is a fact to explain, not a file to update.

One re-capture has been made under that rule, and this is its explanation.
When a master's blocks became numbered by ascending service id
(`docs/configuration/transport_and_hosting.md`, section 3), eight goldens
changed: the `blocks.txt` of four masters -- `flat_pfe001/1038_rmp`,
`mixed_pf005x/1048_rmp`, `nested_pf003m/1048_rmp`, `resource_pf004b/1038_rmp`: the same
service ids, each at the index of its rank -- and the `request.txt` of the
same four (the same lines; the `data` lines of the re-numbered blocks changed
places). Every other staged byte is equal. They were re-captured by this
section's own procedure.

| golden | what differs from the golden it replaces |
|---|---|
| `flat_pfe001/golden/1038_rmp/blocks.txt` | blocks `10058,10048` -> `10048,10058`: the same service ids, each at the index of its rank |
| `flat_pfe001/golden/1038_rmp/request.txt` | the same 12 lines; 2 line positions differ |
| `mixed_pf005x/golden/1048_rmp/blocks.txt` | blocks `10048,10038` -> `10038,10048`: the same service ids, each at the index of its rank |
| `mixed_pf005x/golden/1048_rmp/request.txt` | the same 10 lines; 2 line positions differ |
| `nested_pf003m/golden/1048_rmp/blocks.txt` | blocks `10048,10038` -> `10038,10048`: the same service ids, each at the index of its rank |
| `nested_pf003m/golden/1048_rmp/request.txt` | the same 15 lines; 6 line positions differ |
| `resource_pf004b/golden/1038_rmp/blocks.txt` | blocks `10058,10048` -> `10048,10058`: the same service ids, each at the index of its rank |
| `resource_pf004b/golden/1038_rmp/request.txt` | the same 10 lines; 2 line positions differ |

A second re-capture followed when every model's notice came to name its license. Each model whose notice changed is
longer by the change, and the `request.txt` of sixteen goldens, in `flat_pfe001`, `mixed_pf005x`, `nested_pf003m`
and `resource_pf004b`, changed in the sizes of those models (24 `source` and `data` lines) and in nothing else; the
copies under `sources/` and `data/` changed in their notices only. Every other staged byte is equal. They were
captured with `--mode plan --keep` and compared with the frozen tree, and `--mode redump` compares the runtime's own
requests with them.

The nested case is dumped from the plain nested run (`run_nested.sh` with no lane option), whose verdict holds every
child's replies equal to the requests its parent's own stream says it published to that child; it runs under the keys'
defaults like every case here. What a lane stages does not depend on the placement.

For THIS fixture the equivalent procedure is: re-run the case's `lane` with
`PF_ZIMPL_DUMP_DIR` set to a scratch directory, confirm the result matches the
frozen tree, and only then rewrite the manifest:

```bash
cd tests/fixtures/staging_parity
find . -type f ! -name MANIFEST.sha256 | sort | xargs sha256sum > MANIFEST.sha256
```

---

# The extension: block numbering and the root model

Everything above is the original capture and is unchanged but for the one
re-capture "Refreshing" explains. Everything below is additive: one
new file per master unit, one new case, one new `case.env` key, and the two
ctest targets that judge all of it.

## `blocks.txt` -- the block NUMBERING, captured

A golden here is a pre-compile REQUEST. It carries no `.block` file, because
the block file is generated after Zimpl runs, and `request.txt` has no field
for a block number. But block numbers are an **order**, and reproducing that
order is the whole of this extension -- so the order gets its own captured artefact
rather than a line inside `request.txt`:

```
<case>/golden/<serviceId>_rmp/blocks.txt    one line per associated child,
                                            "<serviceId> <block>", ASCENDING
                                            BLOCK. Empty when the master
                                            associated no child.
```

**MASTER units only.** A subproblem unit has no `blocks.txt` at all, and the
difference between an absent file and an empty one is deliberate.

The numbering is not a choice this fixture makes. `pf_RmpService_Rmp_Listener.cpp:179-193`
assigns block `k` to the `k`-th element of the arriving `assocSubprob_seq`,
which is the order the OverallProblem listener called
`addAssociatedSubprobService()` in, and it uses `insert` rather than
`operator[]`, so a service id appearing twice would keep its FIRST block. The
key is the SERVICE id, not the module id, which is why these lines are spelled
with service ids.

**The order is the rule's: ascending service id.** A master numbers its
children's blocks by ascending service id, the module id breaking a tie
(`docs/configuration/transport_and_hosting.md`, section 3), so a block's number
is the rank of its service id among its master's children. The numbering is
still not a choice this fixture makes: the listener still assigns block `k` to
the `k`-th element of the arriving sequence, and the staging walk calls
each master's children in ascending service-id order, so the sequence arrives
in the rule's order. `nested_pf003m/1048_rmp` reads `10038 0` then `10048 1`:
the mid's own children by ascending service id. What these files hold is the
runtime's numbering, captured, not a sort a reviewer applied; a reviewer that
sorted would agree with it on every master here.

`request.txt` does not change with this file -- no new line, no
reordering -- so every byte the original capture froze survives the extension by construction.
That is checked rather than assumed: the four original cases were re-dumped
through the extended hook and `diff -r --exclude=blocks.txt` printed nothing on
any of them.

## `rootModel=` -- because `sourceRoot=` is DESCRIPTIVE

Every `case.env` gains one key, and it is the only change to the four original
descriptors.

`sourceRoot=tests/fixtures/pf003m` says where the document's files live. It is
**not** a directory `pf_App` can be pointed at: the document names its root
model `"Pf.zpl"` (`pf_ProblemGraph_Builder.cpp` takes the basename of
`model->source.file` and nothing renames it), and no fixture directory contains
a file of that name. The LANE installs one -- `run_nested.sh:473`
`cp -f "$FIXTURE_DIR/$ROOT_MODEL_SRC" "$WORKDIR/app/Pf.zpl"` -- and a
projection-side run has to do the same.

So a projection-side harness STAGES a source root:

```bash
mkdir -p "$scratch/root"
cp <sourceRoot>/*.zpl <sourceRoot>/*.data "$scratch/root/"    # what exists
cp -R <sourceRoot>/inner "$scratch/root/"                      # when present
cp -f <rootModel> "$scratch/root/Pf.zpl"                       # the install
pf_App --problem <document> --source-root "$scratch/root" --dry-run \
       --dump-staging "$scratch/out"
```

`rootModel=` is that last `cp`'s source, tree-relative:

| Case | `rootModel=` | installed by |
|---|---|---|
| `flat_pf002` | `app/Pf_002.zpl` | `run_scenario.sh:517` |
| `nested_pf003m` | `tests/fixtures/pf003m/Pf_003.zpl` | `run_nested.sh:473` |
| `resource_pf004b` | `tests/fixtures/pf004b/Pf_004b.zpl` | `run_resource.sh:230` |
| `mixed_pf005x` | `tests/fixtures/pf005x/Pf_005x.zpl` | `run_nested.sh:473` |
| `flat_pfe001` | `tests/fixtures/pfe001/Pf_e001.zpl` | `run_engines.sh:615` |

## `flat_pfe001` -- the flat shape WITH a document

`flat_pf002` is the legacy `.ini` lane. It submits no problem document, so it
can be re-dumped from its lane but can never be run through `pf_App --dry-run`,
and the flat shape would otherwise have no projection-side case at all. This
case fills that hole.

* document `tests/fixtures/pfe001/Pf_e001.problem.json`, **3 of 3 bindings
  EXPLICIT** -- `1038` (priceMaster), `10058` (child_a, priceSubproblem),
  `10048` (child_b, priceSubproblem). Explicit placement throughout is the
  standing requirement stated above, because the goldens carry resolved service
  ids.
* shape: flat price/DW, one master model and one shared child template, **3
  units = 1 RMP + 2 subproblems**, 17 files.
* lane `tests/e2e/run_engines.sh --lane pfe001 --domain 260 --inforepo-port 12360`,
  which stages `Pf_e001.zpl` as `app/Pf.zpl` plus
  `Sub_01.zpl choices.data rmp.data subprobs.data`.
* captured TWICE into two scratch trees and `diff -r`'d: byte-identical,
  module ids included.

**`flat_pf002g` is considered and REJECTED on measurement.** The pf002g lane
is `run_generalized.sh` and its document is `examples/Pf_002.problem.json`,
whose four bindings all use `query` placement (`:89`, `:112`, `:139`, `:166`) --
which mints different service ids on a later run and is exactly what the
Placement section above disqualifies.

Both children read the SAME three data collections and their `request.txt`
files list them in DIFFERENT orders (`10048`: `rmp.data`, `choices.data`,
`subprobs.data`; `10058`: `choices.data`, `rmp.data`, `subprobs.data`). That is
the graph's own `findData()` order per child, it is stable across captures, and
a reviewer that normalised it away would be checking something weaker than
what the runtime does.

## The two ctest targets

Both compare against `golden/` and neither reads the other's output. That is
the point: one runs the runtime, one runs the plan, and the goldens are the
anchor between them.

| Target | What runs | Constellation |
|---|---|---|
| `pf_StagingRedump` | the LANE, under `PF_ZIMPL_DUMP_DIR`, reshaped | yes -- 6 to 8 processes, `RUN_SERIAL` |
| `pf_StagingParity` | `pf_App --dry-run --dump-staging` over the DOCUMENT | no |

```bash
tests/tools/staging_parity.sh --mode plan       # every case with a document=
tests/tools/staging_parity.sh --mode redump     # every case with a lane=
tests/tools/staging_parity.sh --mode plan --case flat_pfe001 --keep
```

**`flat_pf002` is SKIPPED by `pf_StagingParity`, and the skip is printed rather
than silent.** It has no `document=` -- `run_scenario.sh --scenario pf002`
launches `pf_App --demo`, the built-in demonstration, so the generalized path never runs and
there is nothing for a projection to project. It is judged by
`pf_StagingRedump` like every other case.
