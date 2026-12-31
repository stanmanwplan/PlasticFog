# The staging plan (pass AG1b)

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

What `pf_StagingPlan`, `pf_StagingPlan_Graph` and `pf_StagingDump` are, why
there are three of them rather than one, what moved out of the OverallProblem
listener, and what the two parity targets prove. Companion to
[`staging_units.md`](staging_units.md), which is AG1a's record of the same
callback losing its TEXT rules, and to
[`tests/fixtures/staging_parity/README.md`](../../tests/fixtures/staging_parity/README.md),
which is the goldens' provenance.

---

## 1. What was left

AG1a moved the text rules -- the include strip, the marker strip, the preface,
the `per_service_id` narrowing -- out of
`pf_OpService_OverallProblem_Listener::on_data_available` and proved, by a
re-dump against goldens captured before the extraction, that not one byte the
runtime hands the Zimpl compiler changed. It said so plainly about what it did
not do:

> **No walk.** `pf_StagingPlan` -- the hierarchy walk that decides block ORDER,
> and the parity ctest target that consumes these goldens -- is AG1b. Block
> order is still assigned by arrival in `pf_RmpService_Rmp_Listener.cpp:179-193`
> and this pass did not touch it.

That is what was left: **which** compile units exist, **in what order**, with
**what assembled bytes**. And the order is not decoration. `pf_Rmp_Module`'s
block map is filled by arrival:

```
rmpToSolve_ptr->m_AssociatedSubprobsBlocks.clear();
assocSubprobBlock.second = 0;
for (unsigned int i = 0; i < rmpMessage.assocSubprob_seq.length(); i++)
{
    rmpToSolve_ptr->addAssociatedSubprobService(...);
    assocSubprobBlock.first = rmpMessage.assocSubprob_seq[i].assocSubprobServiceId;
    rmpToSolve_ptr->m_AssociatedSubprobsBlocks.insert(assocSubprobBlock);
    assocSubprobBlock.second++;   // Increment the generated block number
}
```

`pf_RmpService_Rmp_Listener.cpp:179-193`. Block `k` is the `k`-th element of
`assocSubprob_seq`, which is the order the OverallProblem listener called
`addAssociatedSubprobService()` in, which is the order of its nested walk. **A
reviewer that wants to be byte-equal to the runtime has to run the same walk**,
which is why AG1b extracts it rather than re-deriving it, and why the listener
becomes the plan's EXECUTOR rather than a second caller of the same rules.

---

## 2. Three units, and the measurement that forced the shape

A first AG1b attempt stopped at its own T3 pre-check, and it was right to. The
plan was to have `pf_StagingPlan` take the reconstructed graph types directly.
They cannot be taken by a DDS-free unit:

```
$ g++ -std=c++17 -fsyntax-only -I<repo> <one-line TU including each header>

pf_ZimplStaging.h           COMPILES  -> DDS-free to include   (AG1a's control)
pf_BlockPlan.h              COMPILES  -> DDS-free to include   (AG1a's control)
pf_Graph.h                  FAILS -> pf_Rmp_Module.h:9: ace/Log_Msg.h not found
pf_Rmp_Module.h             FAILS -> same
pf_Subprob_Module.h         FAILS -> same
pf_DataCollection_Module.h  FAILS -> same
```

"Takes the reconstructed graph types" and "is DDS-free" are mutually exclusive
as the headers stand, and those headers are on the do-not-modify list. AG1a met
the same wall from the other side and named it: `genBlockFile()`'s body touched
no DIP type and no DDS type, and *"what kept the function where it was is the
enclosing HEADER"* -- **a header problem wearing a logic problem's clothes**.

So the pass splits along the seam the measurement actually put there:

| Unit | DDS | What it holds | Compiled into |
|---|---|---|---|
| `pf_StagingPlan` | **free** | the ASSEMBLY RULES, over a plain-`std` view | `pf_OvrService`, `pf_App`, `pf_StagingPlan_Tests` |
| `pf_StagingPlan_Graph` | tainted | **the ONE WALK.** Reads `pf_Graph` and the modules, fills the view | `pf_OvrService`, `pf_App` |
| `pf_StagingDump` | free | the ONE WRITER of the dump format | `pf_zimpl_compiler`, `pf_App` |

**The adapter decides no byte and the plan reads no graph.** That is the whole
of the division, and it is checkable in one command:

```
$ g++ -std=c++17 -fsyntax-only -I<repo> pf_StagingPlan.cpp     # exit 0, no output
$ g++ -std=c++17 -fsyntax-only -I<repo> pf_StagingDump.cpp     # exit 0, no output
```

**The adapter is not unit-tested, and that is a decision rather than an
omission.** A target that could construct a `pf_Graph` needs
`OPENDDS_TARGET_SOURCES`, the generated Messenger types and about eleven more
translation units, which would drag `pf_StagingPlan_Tests` out of the
`unit;fast;public` class `pf_ZimplStaging_Tests` and `pf_BlockPlan_Tests`
belong to. The walk is judged END TO END instead, by the two targets in section
5 -- and `blocks.txt` is what makes its ORDER checkable at all.

---

## 3. `pf_StagingDump` -- one writer, and the extension

AG1a's dump format lived inside `pf_ZimplSeam::dumpRequest`, which is where the
runtime holds a `pf_ZimplCompileRequest`. `pf_App --dry-run --dump-staging`
holds a plan and no request and links no Zimpl compiler, so keeping the format
there would have meant writing it twice. It moved, and
`pf_ZimplSeam::dumpRequest` became an adapter:

```
pf_StagingDump::writeUnit(unitDir, role, entryFileName, conNameFormat,
                          generateTbl, storageMode, sources[], data[],
                          blocksByServiceId[])
```

The `request.txt` construction, the `sources/` and `data/` layout and the
sanitized-name mapping are AG1a's lines, moved rather than restated: the four
frozen golden trees are the acceptance test and they predate this unit.
`dumpSanitizedName()` and `dumpWriteFile()` came with them; `makeDirectoryPath()`
did NOT, because `pf_ZimplSeam::MaterializeDir` calls it and that class is not
this pass's to touch, so the two units each own a copy of a filesystem
primitive. That is a duplicate `mkdir`, not a duplicate FORMAT.

**The unset path is unchanged.** `dumpRequest`'s first statement is still one
`getenv(PF_ZIMPL_DUMP_DIR)` and a return.

### The extension: `blocks.txt`

| | |
|---|---|
| **Where** | `<unitDir>/blocks.txt`, beside `sources/` and `data/` |
| **Who** | MASTER units only. A `"rmp"` role always gets one; a `"subprob"` role never does |
| **What** | one line per associated child, `<serviceId> <block>`, ASCENDING BLOCK |
| **Empty** | a master with no associated children writes an EMPTY file. An absent file and an empty one say different things |
| **Source** | the RMP seam passes `m_RmpToSolve_ptr->m_AssociatedSubprobsBlocks`; `--dump-staging` passes the plan's `orderedChildServiceIds` |

**`request.txt` does not change.** No new line, no reordering. The AG1a goldens
therefore survive the extension BY CONSTRUCTION, and that was checked rather
than assumed: all four were re-dumped through the extended hook and
`diff -r --exclude=blocks.txt` printed nothing on any of them.

The numbering is captured because it cannot be derived from the request. A
golden is a PRE-COMPILE request; the `.block` file is generated after Zimpl
runs; and the order is not sortable -- `nested_pf003m/1048_rmp/blocks.txt`
reads `10048 0` then `10038 1`, the mid's own children in ARRIVAL order.

### The LR extension: `local.txt`

| | |
|---|---|
| **Where** | `<unitDir>/local.txt`, beside `blocks.txt` |
| **Who** | MASTER units only, and ONLY a master that carries at least one LOCAL block |
| **What** | one block id per line, in BLOCK ORDER |
| **Empty** | never written. A master with no local child gets NO FILE |
| **Source** | the plan's `pf_StagingUnit::localChildren` |

`blocks.txt` is unconditional and `local.txt` is not, and the asymmetry is the
goldens: staging parity is a `diff -r` against trees frozen before any of this
existed, so an unconditional `local.txt` would put an empty new file in every
master directory of every existing case. A document that designates no local
block therefore stages byte for byte what it staged before -- measured, on the
`lr/local_leaf` fixture and an all-remote twin of it that differs only in the
placement object: `diff -r` between the two dumps prints exactly one line,
`Only in .../1038_rmp: local.txt`.

---

## 4. `pf_StagingPlan` -- the rules, and where each came from

The input is a `pf_StagingInput`: nodes in the adapter's walk order, each with
a role, a service id, a module id, an entry name, source bytes, its data
collections in the two carriages a master and a leaf receive them by, and for
masters the ordered child indices. The output is
`std::vector<pf_StagingUnit>` in that order.

| Rule | Where it came from | Pinned by |
|---|---|---|
| a master's entry bytes are its published source **AS IS** | **finding F9**, below | `nested_pf003m/1038_rmp/sources/Pf.zpl` |
| a master's entry name is `getRmpSourceCodeFile()`; `conNameFormat` `Full` | `pf_RmpService_Solver_Manager::setupRmp` | every `*_rmp/request.txt` |
| a master's data: per child, the child TEMPLATE then every data module attached to that child, accumulated over children, LAST-WINS | listener's per-child loop; `pf_ZimplSeam::addOrReplaceVirtualFile` | `flat_pf002/1038_rmp` (7 files from 3 children) |
| a master receives a `per_service_id` collection WHOLE | Z17 | `nested_pf003m/1038_rmp/data/subprobs.data` = all four ids |
| a price leaf compiles `prefaceChild(stubSourceOf(master), child)` | listener `:649-652` at AG1a | every `*_subprob/sources/*.zpl` |
| a resource leaf compiles its OWN source, UNPREFACED | defect T1-F11 | `resource_pf004b/10058_subprob` = `Robot_A.zpl` + 1 byte |
| a leaf's entry gets one trailing `"\n"`; the RMP side does not | **Z51** | the same file, 1453 -> 1454 |
| a leaf's entry name is `<serviceId>.zpl` | **Z50** | `10058.zpl` |
| a leaf's data: non-`per_service_id` first, then `per_service_id` narrowed to its own id | Z16; listener `:816-861` | `subprobs.data` is LAST in every subproblem golden |
| block `k` is the `k`-th `addAssociatedSubprobService()` call, and a repeated service id keeps its FIRST block | `pf_RmpService_Rmp_Listener.cpp:179-193` (`insert`, not `operator[]`) | `blocks.txt` |
| a mid's sub-half takes a block, contributes template and data to its parent, and produces NO unit | listener's `childIsMidSubHalf` | `nested_pf003m` has 5 units for 6 modules |
| a LOCAL block still produces its unit, unchanged, AND that unit is copied onto its master's `localChildren` | LR step 2; the child module's `pf.solve_location` | `pf_StagingPlan_Tests::testLocalLeafIsStagedToItsMaster` |

**The plan REPRODUCES the two solver managers' request assembly; it does not
replace it.** The managers keep their own this pass. `pf_StagingRedump` is what
guards them against drift, and unifying them is ledgered rather than done.

### LR -- a LOCAL block, and why nothing above it moves

A binding that writes `placement.local: { blockId: N }` says the solve runs in
the parent master's process. The graph builder stamps ONE attribute for it,
`pf.solve_location = local`, on the CHILD's module. `pf_StagingPlan_Graph`
reads it -- beside `pf_AttributesSayResourceDirected`, and with the same
discipline: the adapter reports two attribute values and decides no byte --
into `NodeView::solveLocal` and `NodeView::solverEngine`. The plan copies the
first onto `pf_StagingUnit::solveLocal`.

**Every rule in the table above runs first and runs unchanged.** The local
child's unit is built exactly as a remote one is -- prefaced with the master's
stub, Z50's minted name, Z51's newline, Z16's narrowing, last-wins -- and only
THEN is a copy of it attached to the master:

| | |
|---|---|
| `pf_StagingUnit::solveLocal` | children. The mark, carried through |
| `pf_StagingUnit::localChildren` | masters. One `LocalUnit` per local child, in block order: `blockId`, `entryName`, `entryBytes`, `engineName`, `dataFiles` -- every one of them COPIED from the child's finished unit |
| `pf_StagingPlan::localAttributes(masterUnit)` | the `pf.local.*` key/value pairs the executor stamps. A RULE, so it lives here and a light unit target asserts it |

The executor's share is two `continue`s and a loop. For a local child it
publishes NO `SUBPROB_MODULE` -- the block id names a graph vertex, not a
process -- and prints `PF_DISTRIBUTION ... role=local_subprob
recipient=<parent rmp service>`. For the master it applies
`localAttributes()`. The divert sits BEFORE the republish scope gate, because a
local child's bytes travel on its PARENT's module and it is the parent's gate
that decides whether they go out; `computeRepublishSet` therefore forces the
parent in whenever a local child is in the set, on the designation rather than
on a stub comparison.

**The delivery is the only thing that changes.** The precedent is exact:
`pf.mid.subprob_source` already carries a whole model on an RMP_MODULE
attribute, `RMP_MODULE.rmpAttributes` is an open string sequence, and the RMP
listener replays attributes wholesale. And attributes are not
`assocSubprobFiles`, so the master's own Zimpl request cannot move -- which is
also why the unit is NOT smuggled through `subprobFiles_seq`, where the child's
narrowed `subprobs.data` would collapse last-wins over the master's whole one.

### FINDING F9 -- the master compiles its source UNSTRIPPED

`ovrSourceCode` is dead. The listener initialized it from `getRmpSourceCode()`,
replaced it with the include-stripped source, appended each child's template to
it -- and never read it again. It never called `setRmpSourceCode()`. Its only
surviving purpose was one copy into `rmpToSub_SourceCode`, which is the stub.

The goldens prove the consequence directly:
`nested_pf003m/1038_rmp/sources/Pf.zpl` still contains `include "Sub_01.zpl";`
and still contains both constraint markers. Zimpl resolves that include out of
the associated files the SAME request carries.

This **corrects `authoring_survey.md` s4.1's carriage table**, whose
`ovrSourceCode` row read *"the master's source with every include line removed,
then each child's template appended. **This is what the master compiles.**"* It
is not. The correction is recorded as an additive addendum at the end of that
memo; nothing above it changed.

Severity: documentation drift plus dead code. No behavior depended on it, the
goldens pin the true behavior, and the plan states it as a rule with the
golden as its evidence.

---

## 5. What the listener is now

An EXECUTOR. It builds the walk, builds the plan, and then, per master group in
plan order:

* checks that master's marker status -- and on `UnmatchedBegin` abandons the
  whole distribution exactly as it always did, at the same point in the
  sequence, BEFORE any of that master's children are published;
* for each child unit: allocates a `pf_Subprob_Module`, carries the child's
  attributes and commands, sets the source the PLAN decided, attaches the
  graph's data collections and the narrowed copies, stamps the revision,
  publishes, prints `PF_DISTRIBUTION`;
* for the master unit: clears and re-records the associations **in plan order**,
  sets the associated files, stamps `pf.mid.*` for a mid, applies the scope
  gate, publishes, prints `PF_DISTRIBUTION`.

**It computes no byte and no order.** The check:

```
$ git grep -c "pf_ZimplStaging::" -- pf_OpService_OverallProblem_Listener.cpp
0
```

The file went from 1083 lines to 804. What left is the walk and the assembly;
what stayed is DDS: the drain loop, the republish-scope parse, the graph
reconstruction, the NACKs, the publications and the distribution record.

**Nothing else changed.** No rule tightened, no message reworded, no
publication order altered. Two mechanical consequences are worth naming because
they are visible in a diff: `setAssociatedSubprobFiles()` is now called ONCE
with the complete vector instead of once per child with a growing one (the
final state is identical -- it is a plain assignment), and the resource
predicate `pf_AttributesSayResourceDirected` is read by the walk, where the
child's attributes are read, rather than by the publish loop.

---

## 6. `pf_App --dry-run --dump-staging <dir>`

The plan, run through the REAL binary, after the projection.

* `parseArgs` learns the flag. **Without `--dry-run` it is an error**, not a
  silent no-op: the plan is built from the projection, which only the dry-run
  path stops at.
* `selectsGeneralizedPath()` learns it, because that predicate is what routes
  argv to the generalized path at all.
* It runs after the projection succeeds and its warnings are printed, and
  BEFORE the compatibility verdict.
* It writes DIRECTLY in the goldens' reshaped `<serviceId>_<role>/` form. There
  is no per-module campaign sequence on this side -- nothing is compiled, so
  nothing is set up twice -- which is why only the runtime's output needs
  reshaping.
* **`pf_Cli.cpp` and the conductor's argv literal are untouched**, so
  `pf spec validate` cannot reach this flag this pass, by design.
* **`pf_App` gains no link edge on `pf_zimpl_compiler`.** It writes a compile
  request; it does not compile one. That edge is AG1c's to pay.

### The `+1` byte, and why it is not reproduced by hand

The graph the builder hands back in memory is not the graph the OverallProblem
listener walks. What goes on the wire is `graph.serializedGraph`, and the
listener calls `reconstructGraph()` on it. That round trip changes bytes:

```
WRITE   pf_GraphMap.cpp:2716-2718  "@bs\n" <mid sub-half source> "\n@es\n"
        pf_GraphMap.cpp:2723-2725  "@br\n" <getRmpSourceCode()>  "\n@er\n"
        pf_GraphMap.cpp:2778-2780  "@bs\n" <subprob source>      "\n@es\n"
        pf_GraphMap.cpp:2834-2836  "@bd\n" <getData()>           "\n@ed\n"

READ    pf_GraphMap.cpp:2323, :2330, :2337, :2344   listing += aLine + "\n";

TRIM    pf_GraphMap.cpp:707-708   setData(listing); trimData();     <-- data
        pf_GraphMap.cpp:546, :609, :643   set*SourceCode(listing);  <-- NO trim
```

So a model source gains exactly one `0x0a` and a data file gains none. Measured
against the AG1a goldens: `pf003m/Pf_003.zpl` 4473 -> 4474, `M_rmp.zpl` 7861 ->
7862, `pf003m/rmp.data` 29 -> 29.

**`--dump-staging` performs the same round trip through the same code** --
`pf_Graph::reconstructGraph(graph.serializedGraph)` -- and feeds THAT graph to
the adapter. A hand-written "+1 newline on model sources" would be a second
implementation of a rule that already exists, which is the duplication this
campaign is removing.

### stdout is not touched

`pf_GraphMap`'s reader is full of `#if Debug_Output == 1` writes and
`pf_Globals.h:37` defines `Debug_Output` as `1`, so the round trip is a
talkative operation. (Since dbg3 the guard is `>= 1` and the default 0; the
round trip talks only in a `-DPF_DEBUG_OUTPUT=ON` build.) The whole of `writeStagingDump()` therefore runs with
`std::cout`'s streambuf pointed at a local sink and restored afterwards -- the
same mechanism `pf_ZimplSeam` uses for the opposite purpose. Measured, not
asserted: `pf_App --dry-run` on `Pf_e001.problem.json` produced **13283 bytes
of stdout with the flag and the same 13283 bytes without it**, `cmp`-identical,
with stderr empty in both. The only difference between the two runs is the
files written -- the dump tree, and the two `ovrGraph_tmp.*` scratch files the
round trip leaves beside the process.

---

## 7. The two parity targets

Both compare against `tests/fixtures/staging_parity/<case>/golden`. **Neither
reads the other's output.** That is the design: one runs the plan, one runs the
runtime, and the goldens -- captured before any of this code existed -- are the
fixed point between them.

| ctest target | Runs | Constellation | Labels |
|---|---|---|---|
| `pf_StagingParity` | `pf_App --dry-run --dump-staging` over each case's DOCUMENT | no | `unit;fast;public`, `TIMEOUT 300` |
| `pf_StagingRedump` | each case's LANE under `PF_ZIMPL_DUMP_DIR`, reshaped | yes | `integration;distributed;public`, `RUN_SERIAL`, `TIMEOUT 600` |
| `pf_StagingPlan` | the DDS-free layer, hand-built views | no | `unit;fast;public` |

Both are `tests/tools/staging_parity.sh`, `--mode plan` and `--mode redump`,
modeled on `zimpl_parity.sh`. PASS only when `diff -r` prints nothing.

`flat_pf002` is SKIPPED by `pf_StagingParity` with an explicit
`SKIP (legacy .ini lane, no document)` line: `run_scenario.sh --scenario pf002`
launches `pf_App --demo`, the built-in demonstration, so the generalized path never runs and
there is nothing for a projection to project. It is judged by
`pf_StagingRedump` like every other case, and the flat shape gets a
projection-side case of its own in `flat_pfe001`.

`pf_StagingPlan_Tests` links `pf_StagingPlan.cpp` and `pf_ZimplStaging.cpp` and
nothing else -- never the adapter. The link line is the proof that the
extraction is real.

---

## 8. What this pass did NOT do

* **No reviewer, no refusal, no new rule.** Every AG ratchet row stays
  `planned` and the code registry stays empty.
* **No `--deep`**, no `pf spec validate` change, no `pf_Cli.cpp` edit, and no
  link edge on `pf_App` to the Zimpl compiler.
* **No schema byte.** `pf_problem_input.schema.json` is unchanged against
  `fr-complete-v1`.
* **No pre-existing golden byte.** The four AG1a cases are exactly as AG1a
  froze them; `blocks.txt` and `flat_pfe001` are additions.
* **The managers still assemble their own requests.** The plan reproduces those
  rules; unifying them is a follow-up, not this pass.
* **F5 is still a substring search** and F7 is still recorded rather than
  repaired. Both are pinned by tests that name them.
