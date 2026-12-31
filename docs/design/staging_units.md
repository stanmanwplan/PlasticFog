# The staging units (pass AG1a)

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

What `pf_ZimplStaging` and `pf_BlockPlan` are, why they exist, what moved into
them and what deliberately did not. Companion to
[`authoring_survey.md`](authoring_survey.md) s4, which measured the ground this
pass stands on, and to
[`zimpl_authoring_conventions.md`](zimpl_authoring_conventions.md), which names
the rules these units now hold.

---

## 1. The problem AG0 measured

Three facts from the survey, and the whole shape of this pass follows from
them:

1. **The staging logic had no functions to extract from.** It was 932 inline
   lines of one DDS callback,
   `pf_OpService_OverallProblem_Listener::on_data_available`, with no seam, no
   helper and no unit under it.
2. **It already existed twice.** `pf_ProblemGraph_Builder.cpp` carried a local
   `stubSourceOf()` that re-stated the include and marker strippers -- its own
   comment said so -- and the two copies **disagreed on invalid input**
   (finding F1).
3. **`genBlockFile()`'s 586-line body touched no DIP type and no DDS type.**
   Its only entanglement was reading `m_AssociatedSubprobsBlocks` through a
   `pf_Rmp_Module*`, and that member is a plain
   `unordered_map<unsigned long long,int>`. What kept the function where it was
   is the enclosing HEADER, which drags in `<coin/AlpsDecompModel.h>`,
   `<coin/DecompApp.h>` and the generated OpenDDS types. **A header problem
   wearing a logic problem's clothes.**

---

## 2. The two units

### 2.1 `pf_ZimplStaging` -- the text rules

| Function | Extracted from | What it is |
|---|---|---|
| `stripIncludes(source)` | listener `:488-523` | the source with every `include` LINE removed, plus the quoted filenames in removal order |
| `stripConstraintRegions(source)` | listener `:526-571` | the source with every `#@begin_constraints`..`#@end_constraints` region removed, plus a `MarkerStatus` |
| `stubSourceOf(source)` | builder `:97-132` (DELETED there) | `stripIncludes` then `stripConstraintRegions` -- what a price child is prefaced with |
| `prefaceChild(stub, child)` | listener `:663-664` | `stub + "\n" + child` -- what a price child compiles |
| `narrowServiceIds(bytes, id)` | listener `:854-867` | rule Z16's narrowing of a `per_service_id` collection to one id |
| `declaredVariableNames(source, names)` | builder `:142-182` (MOVED) | every `var <NAME>` base name, comments honored |

Includes `<set>`, `<string>`, `<vector>` and, in the `.cpp`, `<sstream>`.
Nothing else. **Callers:** the OverallProblem listener and
`pf_ProblemGraph_Builder`. One implementation, two callers, no copies.

### 2.2 `pf_BlockPlan` -- the name-to-block rules

One entry point, `generate()`, which is `genBlockFile()`'s body moved. It takes
the `.tbl`, `subprobs.data` (and whether it was present), the `.mps`, and the
master's `blocksByServiceId` map, and it fills the block file TEXT plus the
four structures the member used to fill: `m_RedCostX_idx`, `m_fn_2_col`,
`m_abbr_2_fn`, `m_UnblockedVarFullNames`.

Includes `pf_Globals.h` (for `pfDecomp_ns::IdxAndFn`), `pf_Error.h`, and
standard headers. **Caller:** `pf_RmpService_Solver_Manager::genBlockFile()`,
which is now an adapter.

**The four outputs are taken BY REFERENCE and that is deliberate.** The
inlined code cleared some of those members at one point and left others
untouched on its two earliest failure paths, and `hasUsableModel()` reads
`m_fn_2_col` after a failed setup. Returning a value object and copying it
back would have been tidier and would have changed observable state.

**The `.block` write stayed with the manager**, at the same point and with the
same bytes, because DIP opens that file by PATH and the materialization
directory belongs to the manager.

---

## 3. What changed, and what did not

### Repaired

* **F1 -- the duplicate.** `stubSourceOf()` and `declaredVariableNames()` are
  deleted from `pf_ProblemGraph_Builder.cpp`; it calls the unit. The two
  implementations cannot drift because there is one.
* **F2 -- a character used as a length.** The listener computed an erase
  length as `source.back() - pos1` on the no-trailing-newline branches. The
  subtraction wrapped and the erase clamped to the end, which was the intent
  by accident. The unit erases to end on purpose.
* **A narrowing.** The listener held `std::string::find`'s result in an `int`.
  The unit uses `std::string::size_type`. No input the runtime can produce
  distinguishes the two.
* **F3 -- three TBD comments that described checks which do not exist.** They
  are rewritten to say what the code does and to name the missing checks as
  gap-list rows rather than as promises.

### Preserved on purpose

* **F5 -- the per-service-id narrowing WAS a SUBSTRING search.** An id that is
  a substring of another id in the same collection narrowed to the wrong entry.
  Preserved here and pinned in `pf_ZimplStaging_Tests`; **REPAIRED by BH3
  (d793669)**: Z16's membership is WHOLE-ENTRY -- a line, trimmed of blanks and
  a trailing CR, equal to the host's id -- so id 38 is not a member of {1038,
  2038}, and the leaf is staged exactly its own id or nothing. review1c (S-4,
  plan1 Q5) measured the prefix pair plan1 fixed in the block plan: idsub-narrow
  (hosts 1005 and 10058, the collection `1005\n10058`) stages `1005` for 1005 and
  `10058` for 10058 at `--dump-staging`, and runs to `optimal 5.0 agree=yes`;
  `pf_StagingPlan_Tests` `testF5PrefixPairNarrowsByWholeEntry` pins both file
  orders and the collection without 1005 (narrowed to EMPTY). The whole-entry test
  is stricter than plan1's `pf_CarriesIdToken`, which would also keep a line merely
  carrying the id as a token, so the site keeps it. (A line with a second field --
  `1005 3.5` -- is NOT a member: a per_service_id collection holds ids only, and
  the graph builder replaces its authored bytes with the document's ids anyway.)
* **The unmatched-`#@begin_constraints` divergence.** The unit REPORTS a
  status; the callers still decide differently. The listener abandons the
  whole distribution, the builder carries on with what it has. No behavior on
  VALID input changed.
* **Z10's blind spot.** An `include` on the FIRST line of a file is not
  preceded by a newline and is therefore not stripped. Pinned as UNCHECKED
  behavior rather than quietly fixed.
* **Every `#if Debug_Output` block in the moved body.** `pf_Globals.h:37`
  defines `Debug_Output` as 1, so those `std::cout` writes are live in the
  product build. (Since dbg3 they are live only in a `-DPF_DEBUG_OUTPUT=ON`
  build; the product builds at 0.)

---

## 4. `PF_ZIMPL_DUMP_DIR` -- the fourth seam variable

`pf_ZimplSeam` now reads four environment variables. The three that existed
before are documented in [`pf_zimpl_seam.md`](pf_zimpl_seam.md); the fourth is
this pass's.

| Variable | Effect |
|---|---|
| `PF_ZIMPL_BACKEND` | `cli` selects the child-process backend; anything else, including unset, selects in-process |
| `PF_ZIMPL_MATERIALIZE_DIR` | the root of the per-campaign materialization directory; default `/dev/shm/pf_zimpl-<uid>/run` (the account's own), falling back to the working directory |
| `PF_ZIMPL_CACHE_MB` | the artifact cache's budget |
| **`PF_ZIMPL_DUMP_DIR`** | **when set, freeze each compile REQUEST to that directory before compiling** |

### The contract

**When unset or empty, `dumpRequest()` performs exactly one `getenv` and
returns.** No directory is created, no file is written, no line is logged, and
the compile is not affected in any way. That is the state every matrix run in
this campaign proves, by unsetting the variable at both ends and printing it.

When set, the two solver managers call it immediately before
`pf_ZimplSeam::compile` and it writes:

```
<PF_ZIMPL_DUMP_DIR>/<serviceId>/m<moduleId>-c<seq>/
    request.txt      role, entryFileName, conNameFormat, generateTbl,
                     storageMode, sourceFiles, dataFiles, then one
                     `source <logicalName> <bytes>` and one
                     `data <logicalName> <bytes>` line per file IN REQUEST ORDER
    sources/<name>   the exact bytes of each source file
    data/<name>      the exact bytes of each data file
```

`seq` is the same per-module sequence `MaterializeDir` uses, so a second setup
of one module gets a fresh directory rather than overwriting the first; a unit
written into a directory an earlier process used first removes what that
request wrote there (its three listings and the files of `sources/` and
`data/`), so the directory describes one request. A `logicalName` carrying a
path separator is written under a sanitized name -- with `~2`, `~3`, ...
appended when an earlier file of the same request already took that name, so
no file's bytes replace another's -- and the mapping is stated in
`request.txt` as a `sanitized` line.

**If the directory cannot be created, one structured line goes to stderr
through `pf_Error`'s logger and the compile proceeds unchanged.** Never
stdout: `std::cout` on this path is parsed by the harnesses. **Nothing is
removed at teardown** -- unlike `MaterializeDir`, the dump is a debugging
artifact and the human deletes it.

**AG1b added `blocks.txt` and LR added `local.txt` to the shared writer**
(`pf_StagingDump::writeUnit`, see
[`staging_plan.md`](staging_plan.md)). Neither is written from THIS seam:
`dumpRequest()` holds a compile request, which has no field for a block order
and none for a locality designation, so it passes the block map it is handed
and nothing for locality. `local.txt` is therefore a `--dump-staging` artifact
only, and it exists on that side alone because a local block is a property of
the DISTRIBUTION rather than of any one compile request. No existing case is
affected either way: the file is written only for a master that carries a
local block, and no document that runs today designates one.

### What it is for

[`tests/fixtures/staging_parity/`](../../tests/fixtures/staging_parity/README.md).
A live run leaves nothing behind to compare against -- the staged `.zpl` and
`.data` files are virtual and the materialized ones are unlinked at teardown --
so the parity oracle had to be captured deliberately, from the runtime, BEFORE
anything was extracted. It was, twice, and the two captures were byte-identical;
after the extraction a third capture was byte-identical to the frozen goldens.

That ordering is the whole argument. **Capturing the goldens after the
extraction would have proved the extraction against itself.**

---

## 5. What this pass did NOT do

* **No reviewer, no refusal, no new code.** The AG ratchet's rows all stay
  `planned`.
* **No `--deep` flag** and **no link edge on `pf_App` to the Zimpl compiler**.
  `pf_App` gains `pf_ZimplStaging.cpp` and nothing else, because the graph
  builder it already compiles now calls that unit.
* **No walk.** `pf_StagingPlan` -- the hierarchy walk that decides block ORDER,
  and the parity ctest target that consumes these goldens -- is AG1b. Block
  order is still assigned by arrival in `pf_RmpService_Rmp_Listener.cpp:179-193`
  and this pass did not touch it.
* **No fixture, no schema, no assert script and no lane script was edited.**
