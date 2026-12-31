# The Zimpl seam

**Pass Z3.** The two solver managers stop shelling out to `zimpl(1)` and call
`pf_ZimplCompiler` instead. Every PlasticFog-side re-read of a Zimpl product
becomes buffer consumption, and the only bytes that still reach a filesystem
are the ones a solver insists on opening by path.

This is the only Track 2 pass that edits pre-existing source files. It edits
the two delimited seam regions, the artifact-consumer functions those regions
feed, and nothing else.

---

## 1. Before and after

### 1.1 `pf_RmpService_Solver_Manager::setupRmp`

**Before** (`pf_RmpService_Solver_Manager.cpp`, the region ending at the
`Pf.mps` existence check):

1. `std::remove` the previous RMP source file, then write
   `m_RmpToSolve_ptr->getRmpSourceCode()` to
   `getRmpSourceCodeFile()` in the service's working directory.
2. For each associated subproblem file: `std::remove`, then write its content
   to its name in the same directory.
3. `popen("zimpl <src> -t mps -n cf 2>&1")` via the local `exec()` wrapper,
   collect the child's merged streams, check the exit status.
4. `fileExists("Pf.tbl")` and `fileExists("Pf.mps")`.

**After:** one `pf_ZimplCompileRequest`.

| Request field | Value |
|---|---|
| `entryFileName` | `m_RmpToSolve_ptr->getRmpSourceCodeFile()` |
| `sourceFiles` | the entry, bytes = `getRmpSourceCode()` |
| `dataFiles` | every `getAssociatedSubprobFiles()` entry -- the subproblem stubs and their data files, `subprobs.data` among them |
| `conNameFormat` | `Full` (what `-n cf` meant) |
| `generateTbl` | `true` |
| `storageMode` | `MemoryOnly` |
| `context` | `moduleId` = the module id, `serviceId` = `m_RmpServiceId` |

The compile goes through `pf_ZimplSeam::compile()`, which digests the request,
consults the service-owned `pf_ZimplArtifact_Cache`, and compiles on a miss.
`MemoryOnly` is deliberate: ruling Z2 says a `Hybrid` request **bypasses** the
cache, because a cached result cannot honor Hybrid's promise that the caller
owns a staging directory the compile just produced. The seam caches; the
manager materializes.

Failure mapping is unchanged, so downstream handling and the harness greps are
untouched:

| Condition | Category / code | Message |
|---|---|---|
| the compile could not be started (exception) | `Compile` / `ExternalProcessFailed` | "The Zimpl process could not be started for the RMP." |
| the compile reported failure | `Compile` / `ExternalProcessFailed` | "The Zimpl process reported a failure while generating the RMP model." |
| no `Tbl` artifact | `Compile` / `CompileFailed` | "Zimpl did not create the expected RMP table file." |
| no `Mps` artifact | `Compile` / `CompileFailed` | "Zimpl did not create the expected RMP MPS file." |

### 1.2 `pf_SubprobService_Solver_Manager::setupSubprob`

**Before:** write every received data collection into the working directory,
write `<serviceId>.zpl` next to them, `std::remove` any stale
`<serviceId>.tbl`, `popen("zimpl <serviceId>.zpl -t mps 2>&1")`, check the
exit status, then `fileExists("<serviceId>.tbl")`.

**After:** the same request shape with `conNameFormat = Default` (the
subproblem never generated blocks and never needed the constraint-name
detail), the entry's bytes carrying the trailing newline the removed
`<< std::endl` produced, and the received data collections as `dataFiles`.

### 1.3 Duplicate logical names

`getAssociatedSubprobFiles()` returns the **same data file once per associated
subproblem**: `pf_OpService_OverallProblem_Listener.cpp` accumulates into one
vector and calls `setAssociatedSubprobFiles()` *inside* the per-subproblem
loop. The removed code wrote each duplicate to disk in turn, so a repeat
simply overwrote the previous one and the last write was what Zimpl read. The
facade rejects a request carrying two files of one name.

`pf_ZimplSeam::addOrReplaceVirtualFile()` collapses them **last-wins**, which
is exactly what the filesystem was doing. Vector order does not affect the
request digest -- `pf_ZimplCompiler::digest()` hashes the files in
`logicalName` order.

---

## 2. The consumer-conversion table (ruling ZD6)

Every consumer that used to re-open a Zimpl product, what it reads now, and
the audit that justifies the change.

| Consumer | Was | Is | Audit |
|---|---|---|---|
| `genBlockFile()` -- `.tbl` scan | `fstream` on `m_TblFileName` | `std::istringstream` over `m_TblContents` (the `Tbl` artifact) | `.tbl` has **no** disk consumer anywhere: `git grep 'Pf.tbl'` finds only `App_Rmp_Service.cpp`'s DIP params (which do not name it), the manager's own literals, and `App.cpp:93`, which is inside a `/* */` block |
| `genBlockFile()` -- `subprobs.data` | `fstream` on `m_SubIdsFileName` | `std::istringstream` over `m_SubIdsContents`, taken from the request's own `dataFiles` | it was a virtual input a moment earlier; there is no longer a copy on disk to open |
| `genBlockFile()` -- `.mps` COLUMNS scan behind `m_RedCostX_idx` | `fstream` on `m_MpsFileName` | `std::istringstream` over `m_MpsContents` (the `Mps` artifact) | same bytes, one fewer open |
| `genBlockFile()` -- `.block` output | `fstream` write | built in an `std::ostringstream`, then **materialized** | see section 3 -- DIP opens it by path |
| subprob `abbr_2_fn` / `fn_2_abbr` scan | `fstream` on `<serviceId>.tbl` | `std::istringstream` over `m_TblContents` | the `.tbl` is never materialized on this side either |
| subprob `m_fn_2_col` / `m_col_2_fn` COLUMNS scan | `fstream` on `<serviceId>.mps` | `std::istringstream` over `m_MpsContents` | the scan no longer re-reads the file SYMPHONY is about to open |
| subprob received-data file writes | one `fstream` write per data collection | **deleted** | see below |

### 2.1 Why the subproblem's data-file writes are gone

Task 2 retains a write only where a consumer other than the compile reads that
file from disk. `git grep` over every name this application ships:

| File | Other disk reader in `pf_SubService`? |
|---|---|
| `subprobs.data` | no -- `App.cpp:93` is inside a `/* */` block and belongs to `pf_App` |
| `rmp.data` | no -- `pf_ProblemInput.cpp:2014` builds a *string id*, not a path |
| `intersections.data` | no occurrences at all |
| `road_segments.data` | no occurrences at all |
| `add_rem_segments.data` | no -- only `tests/unit/pf_ZimplCompiler_Tests.cpp:483`, a name-validation fixture |
| `My_DataFile_1.data`, `My_DataFile_2.data` | no -- only `App.cpp`'s `setFileName` calls |

The sole reader of each was the compile, so all of the writes are deleted.

### 2.2 `m_Fn_2_CoefIdx`

Task 2 names `m_Fn_2_CoefIdx` as a `.tbl` consumer to convert. It is **not
live code**: its fill loop sits inside a `/* ... */` block in
`pf_SubprobService_Solver_Manager.cpp` that predates this pass, and the member
is cleared but never populated. The live `.tbl` consumer on that side is the
`abbr_2_fn` / `fn_2_abbr` scan that feeds `m_RedCostX_idx`, and that is what
was converted. The commented-out region was left byte-for-byte alone.

---

## 3. Materialization: two artifacts, not one

The mission asked for exactly one materialized artifact per campaign. It is
**two on the RMP side**, and Task 2's honesty clause is why this is reported
rather than forced.

DIP reads both of its inputs from disk, and resolves both against
`MILP:DataDir`:

```
DecompApp.cpp:180  void DecompApp::readProblem()
DecompApp.cpp:187     if (m_param.DataDir != "") {
DecompApp.cpp:188        fileName = m_param.DataDir + UtilDirSlash() + m_param.Instance;

DecompApp.cpp:289  void DecompApp::readBlockFile()
DecompApp.cpp:294     if (m_param.DataDir != "") {
DecompApp.cpp:295        fileName = m_param.DataDir + UtilDirSlash() + m_param.BlockFile;
```

and both parameters are set by the service main:

```
App_Rmp_Service.cpp:360   utilParam_ptr->Add(NULL, "instance",  "Pf.mps");
App_Rmp_Service.cpp:361   utilParam_ptr->Add(NULL, "blockfile", "Pf.block");
```

So the `.block` joins the `.mps`. What the seam changes is **only the
directory** they resolve against -- `MILP:Instance` and `MILP:BlockFile` keep
their names, so DIP's own logging is unchanged.

| Role | Materialized | Consumed as bytes |
|---|---|---|
| RMP | `Pf.mps`, `Pf.block` | `.tbl`, `subprobs.data`, `.mps` (for the COLUMNS scan) |
| Subproblem | `<serviceId>.mps` | `.tbl`, `.mps` (for the COLUMNS scan) |

The subproblem side **is** exactly one: SYMPHONY's
`parseCommandLine()`/`loadProblem()` pair takes `-F <path>` and nothing else,
so `runSymphony()` receives the materialized path through `m_MpsPath`.

### 3.1 Lifecycle

```
<root>/<serviceId>/p<pid>/<campaign>/        mode 0700
```

* `root` is `PF_ZIMPL_MATERIALIZE_DIR` when set, otherwise the account's
  own `/dev/shm/pf_zimpl-<uid>/run` (`pf_zimpl/pf_ZimplShm.h`: created 0700,
  used only where it is a directory this account owns that no other account
  can write). When that cannot be used the working directory is used instead
  (`pf_zimpl/run/...`, the CLI-era location) and a structured warning is
  logged.
* `p<pid>` is the process's own level: two processes of one service -- two
  runs of one document, on any wire -- never share a file. A campaign that
  opens its directory first removes the `p<pid>` directories of the service's
  processes that have gone (a crashed or killed service leaves its files
  behind; the next one of that service on the host takes them away). An explicit override is never second-guessed:
  a caller that named a root and got an error gets the error.
* `campaign` is `m<moduleId>-c<sequence>`, so every setup gets a fresh
  directory and `run_reuse`'s two campaigns are distinguishable.
* Removal is by **enumerated unlink** of exactly the files `write()` produced
  (R12 -- no glob, no recursive delete), then `rmdir` of the campaign
  directory, then `rmdir` of the per-service parent, which refuses unless it
  is empty. It happens (a) when `open()` is called again for the same module,
  (b) when the owning manager is destroyed, and (c) at normal process exit,
  via a single static registry.
* A cache hit skips the compile but still materializes.

The registry is **one** static owning both its lock and its list. The obvious
spelling -- a sweeper object plus a separate mutex-returning function plus a
separate vector-returning function -- destroys them in reverse order of
construction, and the sweeper then locks a destroyed mutex. That is a
segfault at every service's teardown; it was measured during this pass before
it was reasoned about.

---

## 4. The backend and environment contract

| Variable | Values | Default | Meaning |
|---|---|---|---|
| `PF_ZIMPL_BACKEND` | `cli`, anything else | in-process | `cli` selects the `popen`-a-child reference backend; it is the permanent parity switch and the documented fallback |
| `PF_ZIMPL_MATERIALIZE_DIR` | a path | `/dev/shm/pf_zimpl-<uid>/run` | root of the per-campaign directories, for debugging |
| `PF_ZIMPL_CACHE_MB` | a budget in megabytes (the value x 1,048,576 bytes) | 128 MB | the artifact cache's LRU budget (ruling ZD4) |

The cache is constructed **without** a source registry: this pass registers no
sources, so nothing is pinned and the cache is a pure LRU. Pin-follows-source
becomes available the moment a registry is attached; nothing here forecloses
it.

Each seam emits two structured lines on stdout: the compile's timing, and the
record of how the model of the revision was made (section 7):

```
PF_ZIMPL timing role=<rmp|subprob> backend=<b> cacheHit=<0|1> totalMs=<t> stageMs=... compileMs=... writeMs=...
PF_ZIMPL revision role=<rmp|subprob> revision=<n> outcome=<o> class=<c> columns=<n> rows=<n> patchMs=<t> totalMs=<t> reason="<why>"
```

---

## 5. The Z1 caveat windows, re-adjudicated at the live seam

Z1 recorded two process-global hazards and deferred them to Z3. Both are
**in-process only**. The CLI backend redirects the *child's* streams inside
the child shell and never touches the parent's fd 1 or working directory:

```
pf_ZimplCompiler.cpp   "cd '<staging>' && zimpl <entry> -t mps [-n cf] > <out> 2> <err>"
```

That is what makes the cross-backend stdout diff a real test rather than a
tautology.

### 5.1 Which threads run during a compile

`pf_RmpService` and `pf_SubService` have three kinds of thread while
`setupRmp` / `setupSubprob` is executing.

**(a) The service main thread**, which runs `manage()` ->
`resolveGuard("setup_successful")` -> the seam, and later `dipSolver()` /
`symphonySolve()`. Verified from the structured logs: `resolveGuard` and
`genBlockFile` records carry the same `thread_id` as the `pf_Heartbeat.cpp:114`
"Heartbeat publication started" record, which is emitted by the main thread
before the heartbeat thread is created at `pf_Heartbeat.cpp:122`.

**Every harness-parsed stdout marker is written by this thread**, and
therefore cannot overlap the seam:

| Marker | Writer | Thread |
|---|---|---|
| `Best solution found had quality`, `Status =`, `Total Generate Vars`, `DECOMP Solution Info [END  ]`, `Alps0261I ` | DIP / Alps inside `dipSolver()` | main |
| `About to call m_ReducedCosts_ptr->publish()` | `pf_DecompApp.cpp:494`, `:1444`, in `solveRelaxed()` | main |
| `Called symphonySolve() - About to publish pf_SubprobSolution` | `pf_SubprobService_Solver_Manager.cpp:1842` | main |

> **HARNESS-MARKS.** The last two rows are no longer harness-parsed. Both were
> `Debug_Output`-gated debug narration, and the harness now reads
> `PF_PRICE_PUBLISH_BEGIN` and `PF_SUBPROB_PUBLISH_BEGIN` instead -- unconditional
> marks emitted at the same sites and still before the write, so the thread
> argument above is unchanged. The two strings are debug narration again, with no
> reader; `tests/tools/harness_marks_parity.sh` fails if either acquires one.

**(b) OpenDDS/ACE listener threads.** These *do* write to stdout:
`pf_ReducedCosts_Listener::on_subscription_matched()` and
`on_liveliness_changed()` print under `#if Debug_Output == 1`, and
`pf_Globals.h:37` defines `Debug_Output` as `1`. Observed, not inferred: a
captured `sub1.out` contains two of each. `pf_SubprobSolution_Listener`'s
`on_data_available()` prints under the same guard. **This is a genuine
concurrent fd-1 writer, and it is the hazard.**

These threads perform **no cwd-relative file I/O** -- every received-file write
happens in `setupRmp`/`setupSubprob` on the main thread -- so the bridge's
`chdir()` has no concurrent victim. `pf_ServicesRepo`'s relative
`pf_ServicesRepo.db` open is Registration-Service-only; `git grep` finds it
referenced solely by `pf_RegService_Commands_Listener` and
`pf_RegistryQueryHandler`, neither of which is reachable in these two
processes.

**(c) The heartbeat thread** (`pf_Heartbeat.cpp:122`): no `cout`, no `printf`,
no `ofstream`, no `fopen`, no `chdir`.

**All structured logging on every thread goes to stderr** under a mutex
(`pf_Error.h:786`), never fd 1, so it is untouched by the capture.

### 5.2 The protection

Every concurrent writer uses `std::cout`, so the seam gives `std::cout` its
own route to the real stdout: `dup()` fd 1 and point `std::cout`'s streambuf
at the dup (`pf_ZimplSeam::installForeignStdoutGuard()`, an unbuffered
`pf_ZimplSeam_FdStreamBuf`). A listener printing during a compile reaches the
service's stdout instead of being swallowed into the bridge's diagnostics.

**The rule (COL0-F3, C0-020): a process-wide stream is never swapped after a
DDS thread exists.** The route is therefore installed ONCE, in `main()` of
`pf_RmpService` (`App_Rmp_Service.cpp`) and `pf_SubService`
(`App_Subprob_Service.cpp`), immediately before the participant is created,
and left in place for the process lifetime; `pf_ZimplSeam::compile()` swaps
nothing. Every thread that later writes to `std::cout` was created after the
buffer was constructed, so thread creation orders the construction before
every write. One install covers every in-process compile in a process: in
`pf_RmpService` that is `setupRmp()` for a price-directed root and for a
resource-directed mid (the same binary) and `setupLocalBlocks()`; in
`pf_SubService`, `setupSubprob()`. `pf_App`'s `--deep` compiles only under
`--dry-run`, which starts no DDS, and does not install it.

Until COL0-F3 the swap was made and undone around every compile, while the
listener threads were running. TSan reported it (COL0-R's N05: the DDS thread
T6 reading `m_Fd` in `xsputn`, through
`pf_SubprobSolution_Listener::on_subscription_matched`'s `Debug_Output` print,
against the main thread's `new` of the buffer under `setupRmp`), 2 reports in
L7 and 4 in V10; with the process-lifetime install, 0 in L7 and in two V10
runs.

The buffer is unbuffered so that nothing is shared between the writing
threads but `m_Fd`, and nothing is stranded at exit or at
`terminateImmediately()`'s `_Exit`. What changed for the bytes: `std::cout`
no longer shares C stdio's buffer, so a `std::cout` line and a `printf` line
reach fd 1 in the order each is flushed -- under the runners' `stdbuf -oL`, a
line at a time. `rmp.out` is not a compared stream; the compared set (the
292-pair reference) and the lanes' verdict blocks were unchanged, and no DDS
line moved between stdout and stderr.

C-level writers are not covered and do not need to be: within these two
processes the only ones are `pf_RmpService_Solver_Manager.cpp:1622,1664,1665`,
which run on the main thread and therefore cannot overlap the seam.

The route is installed **only** for the in-process backend (the installer
reads `PF_ZIMPL_BACKEND` itself), so the CLI backend's behavior is
bit-for-bit what it was.

**What is left.** The bridge's own capture (`pf_ZimplFdCapture`) still
`dup2()`s a scratch file over fd 1 for the length of each in-process compile.
That is a descriptor, not a C++ object, so it is not a data race, and no
`std::cout` writer is affected by it any more; a C-level `printf(stdout)` on
another thread during the window would still be captured, and there is none
in these two processes.

---

## 6. The Z4 gate numbers

Three runs per backend per lane, medians in ms, from the seam's own timing
line. `subprob` aggregates the three subproblem services (n = 9).

| Lane | Role | n | total cli | total inproc | compile cli | compile inproc |
|---|---|---:|---:|---:|---:|---:|
| pf001  | rmp     | 3 |  6.472 | 10.162 | 6.273 | 5.776 |
| pf001  | subprob | 9 |  4.275 |  7.415 | 4.113 | 3.270 |
| pf002  | rmp     | 3 |  5.945 | 10.278 | 5.721 | 5.752 |
| pf002  | subprob | 9 |  4.203 |  7.457 | 4.018 | 3.288 |
| pf002g | rmp     | 3 |  6.406 |  9.266 | 6.142 | 5.308 |
| pf002g | subprob | 9 |  4.228 |  6.734 | 4.083 | 3.004 |

**The in-process backend is currently the SLOWER of the two end to end**, by
roughly 3-4 ms per compile, and that is the number the Z4 decision has to
start from.

The two `compileMs` columns are not measuring the same thing and must not be
read as a like-for-like win: for `cli` it is the whole child lifetime
(`popen` through `pclose` -- fork, exec, Zimpl's own init, parse, write,
exit), while for `inprocess` it is parse and execute only. The honest
comparison is `totalMs`.

Where the in-process time goes: `stageMs` (about 0.06) plus `compileMs` plus
`writeMs` (about 0.5 for the RMP) accounts for roughly 6.4 of the 10.3 ms.
The remaining approximately 4 ms is inside `pf_ZimplBridge_compile` but
outside its named stages -- the `elem_exit`/`numb_exit`/`str_exit`/`blk_exit`
teardown of the Zimpl global singleton, the two fd captures, and the `chdir`
pair. The CLI backend never pays that teardown because it lets a child
process exit instead.

**Recommendation: SKIP Z4 as a performance exercise.** In absolute terms the
cost is about 4 ms on the RMP plus about 3 ms on each subproblem (which run
concurrently in separate processes), against a solve of roughly 2 s -- well
under half a percent of campaign wall clock. Optimizing the front-end
teardown would be chasing a rounding error. The in-process backend earns its
place on the properties this pass actually banked -- no fork, no shell, no
`popen` string reaching a command interpreter, no filesystem dependency for
model INPUTS, and a compile that is cacheable by digest -- not on speed. If
Z4 is taken at all, the caching path is where the measurable time is: a hit
skips 6-10 ms of compile entirely.

Ruling ZD6's numeric threshold is not recorded anywhere in this repository,
so this recommendation is made against the measurements rather than against
the ruling's text.

### 6.1 A caveat on the timing line under a cache hit

On `cacheHit=1` the line reports the CACHED result's timings, because
`compileCached()` returns the stored `pf_ZimplCompileResult` whole and its
`Timing` came from the compile that populated the entry. So a hit prints the
same `totalMs` as the miss that produced it, not the microseconds this
campaign actually spent. Observed directly: two identical pf002 submissions
into one constellation printed

```
PF_ZIMPL timing role=rmp backend=inprocess cacheHit=0 totalMs=10.352 stageMs=0.123 compileMs=5.811 writeMs=0.537
PF_ZIMPL timing role=rmp backend=inprocess cacheHit=1 totalMs=10.352 stageMs=0.123 compileMs=5.811 writeMs=0.537
```

The `cacheHit` flag is trustworthy; the milliseconds beside it are not, on a
hit. The seam's own time for the request, hit or miss, is the `totalMs` of the
revision record printed after it (section 7.3).

---

## 7. A changed revision: the held model patched, or compiled again

A revision whose data changed costs, bounds or right-hand sides, and nothing
else, is applied to the model a node already holds. It is not compiled again.
Every other revision compiles as before.

### 7.1 What the seam holds, and the order it answers in

Each seam keeps the last model it made at each of its sites. A site is the
subproblem a leaf serves, a master's own model, or one block a master hosts
itself (`rmp-block:<id>`). What it keeps is the request, the MPS and the name
table, and a digest of each of the model's parameters and sets
(`pf_ZimplSeam::compileRevision`, `pf_ZimplSeam.cpp`). The seam answers the
next request at that site in this order:

1. **The artifact cache holds a model of exactly these inputs.** The cache
   answers. The record says `unchanged` when those inputs are the held
   model's, and `cached` otherwise.
2. **The backend is in-process and the site holds a model.**
   `pf_ZimplPatch::patch` classifies the revision at this node. It either
   writes the change into the held model (`patched`), finds that no value the
   model reads changed (`unchanged`), or says why it must compile, and the
   seam compiles (`recompiled`, with the class and the reason).
3. **Otherwise** the seam compiles (`recompiled`): class `first` for the first
   model at the site, and `unknown` under the command-line backend, which
   compiles every revision.

A patched model enters the artifact cache under the revision's digest,
exactly as a compiled one would, so a later request of the same revision is a
hit. The manager that called the seam treats the result as it treats a
compile's result: it materializes the model, stamps the revision it holds and
goes on. Nothing after the seam can tell the two apart, because the bytes are
the same.

Patching also requires that the held model and the revision have the same
entry file and the same compile options, and that both are compiled with the
name table on and `MemoryOnly` storage. Every site does compile that way: the
leaf's request, the master's and each local block's. A revision that changes
the entry file or an option compiles.

### 7.2 The classes, and the rule that decides them

| class | what changed in the node's model | what the patch rewrites |
|---|---|---|
| `costs` | an objective coefficient or the objective's constant | the column's `OBJECTIV` entry; the constant's column `@@ObjOffset` |
| `bounds` | a variable's lower or upper bound | the column's `BOUNDS` lines; a fixed column's value in the name table |
| `sides` | a constraint's right-hand side, or either side of a range | the row's `RHS` entry and its `RANGES` entry |
| a join, such as `bounds+sides` | two or all three of the above | each of them |
| `structure` | anything else: a row or a column added or removed, an index set changed, a matrix coefficient changed | nothing; the revision compiles |

**The rule.** A patched model must be byte for byte the model that a compile
of the same revision produces, in the form the engines are given: the MPS file
and its name table. A change that cannot be shown to meet the rule is
compiled.

**The classification has two steps.**

1. **From the model's text, before any value is read.** `pf_ZimplModelText`
   gives each position where a parameter or set is read a role. A position is
   a cost, a bound or a side, or it is structural. These positions are
   structural:
   - a set definition, and every `def...`;
   - an index set, a subscript, a tuple, a set expression;
   - a `with` filter, which is how a `subto` or a `forall` states a
     condition;
   - an `if`, its condition and its branches;
   - a `forall`, `sum`, `prod`, `min` or `max` range;
   - a `do check`, an sos, a `vif` or `vabs`, a set or string function;
   - a matrix coefficient;
   - a variable's priority or start value;
   - any position the reading cannot place.

   The text is read as Zimpl's scanner reads it (`mmlscan.l`): its reserved
   words in every spelling the scanner gives one -- `modulo` for `mod`, and
   `|` for `with`, `:` for `do`, `\` for `without` and `^` for `**`, which the
   reading meets as operators -- and a string between double quotes or
   between single ones as one token, whatever it holds. A sign after a
   reserved word begins an operand and does not divide a product into two
   summands, so `a modulo +5 * x[i]` is one summand and `a` a matrix
   coefficient.

   A parameter read at any structural position is structural, whatever its
   new value. A revision whose text differs from the held text only in
   numbers at cost, bound or side positions takes those positions' classes.
   Any other change of text is structure.
2. **From the values, compared exactly.** The revision's data statements run
   in one Zimpl session, and every parameter and set is digested. A symbol
   whose digest differs from the held model's digest has changed.

For a change of values, the same session then runs only the statements the
change reaches:
- the constraints that read a changed side;
- the objective, when a cost changed;
- the variables whose bounds changed;
- the variables those statements name.

Their columns and rows are written into the held MPS by the MPS writer's own
rules (`ratmpswrite.c`): the same lines, at the same places, printed as the
writer prints them. Where a side changed, the `RHS` section is written whole
after its header, in the writer's order of rows: a row has a line there when
its side is not zero and none when it is. A held model whose every side is
zero has no line in that section, and a revision that moves one of those
sides gives the section its first lines the same way.

**Where the writer's rules decline.** Some changes of value would add, remove
or move a line that the writer places by its own rules. The patch does not
place such a line. It compiles instead, and the record's reason names the
column or the row:

- a column whose cost would be its only entry, gained or lost;
- a column that would enter the model with a cost, or enter or leave the name
  table;
- a cost the revision's objective no longer reaches;
- a row that would change its type (`E`, `G`, `L`), its range, or its scale;
- a range whose two sides would meet;
- a constraint that would hold another number of rows.

**What recompiles because the data is shared.** A master module's data files
are distributed to every node of the module. A matrix coefficient changed for
one device therefore makes every node that reads that parameter recompile, not
only the leaf that holds the device: the change is structure at each of them.

### 7.3 The record

```
PF_ZIMPL revision role=<rmp|subprob> revision=<n> outcome=<o> class=<c> columns=<n> rows=<n> patchMs=<t> totalMs=<t> reason="<why>"
```

The seam prints one record after the timing line, wherever the seam compiles.
The fields:

- `revision` is the revision the node holds once the model is made.
- `outcome` is `patched`, `unchanged`, `cached` or `recompiled`.
- `class` is one of the classes above. It can also be `none` (no value the
  model reads changed), `first`, or `unknown` (the class was not looked for).
- `columns` and `rows` count the columns and the rows whose lines the patch
  rewrote.
- `patchMs` is the time the classification and the patch took, including
  when they ended in a compile.
- `totalMs` is the seam's own time for the request.
- `reason` names what changed, by parameter (`numbers in the model's text`
  when the text itself changed). For a recompile, it says why.

For example, the spot update of the nested lane, which changes inner costs at
one cell, prints this at the cell and at the mid above it:

```
PF_ZIMPL revision role=subprob revision=2 outcome=patched class=costs columns=2 rows=0 patchMs=5.382 totalMs=5.887 reason="inner_cost"
PF_ZIMPL revision role=rmp revision=2 outcome=patched class=costs columns=2 rows=0 patchMs=5.494 totalMs=5.831 reason="inner_cost"
```

### 7.4 The tests

| test | what it holds |
|---|---|
| `pf_ModelTextGivesEachPositionItsRole` | the role of each position, the structural positions included |
| `pf_ModelTextReadsEveryWordAndSpellingOfZimplsScanner` | the reading's reserved words are the words of Zimpl's scanner, read from the vendor's `mmlscan.l`, no more and no fewer; each second spelling the scanner gives a word, and a string between single quotes, takes the role its first spelling takes |
| `pf_EachValueClassPatchesToTheCompiledBytes` | each class, and their joins, patched to the compiled bytes in both name forms |
| `pf_StructuralChangesRecompile` | a structural parameter, a coefficient, a `with` filter in the text and an added constraint each recompile |
| `pf_ThePatchDeclinesWhatTheWriterPlacesElsewhere` | the declines above, each with its reason |
| `pf_TheRevisionRecordSaysHowTheModelWasMade` | the seam's outcomes, in order, for one site |
| `pf_FixtureUpdatesPatchToTheCompiledBytes` | every update document under `tests/fixtures/`, applied with the product's update path: each node's model patched and compiled, the bytes compared, the outcome pinned, the refused documents still refused |
| `pf_FamilyRevisionsPatchToTheCompiledBytes` | the five revisions of the 64- and 256-device trees (`tests/fixtures/revision_patch/README.md`), the same way |
| `pf_EverySpellingOfTheModelTextIsReadAsZimplReadsIt` | three small models of the same directory: a coefficient written with `mod` and with `modulo` compiles again, and a side beside a variable indexed by a single-quoted string that holds a bracket is patched to the compiled bytes |
| `pf_ARevisionOfAModelWithNoRhsLineEndsAtTheCompiledBytes` | small models whose MPS has no `RHS` line (`tests/fixtures/revision_edges/README.md`), one side of each moved: the patch is the compiled model, or the held model where no row reads the change, and every case ends within a second |

The lanes `pf_e2e_pf003m_start_after_update` (`assert_nested_upd.sh`) and
`pf_e2e_pf004b_update` (`assert_resource_update.sh`) check the record at the
services. Each changed node patches its model at revision 2 and no node
recompiles. The services adopt revision 2 as before, and the stale, the
mismatched and the smuggling documents are still refused, with no model made
past revision 2.

**Measured once** on the 256-device tree's revisions, with
`pf_ZimplPatchCompare`. A first feeder's model compiles in 6,049 to 6,063 ms,
and its patch takes 68 to 87 ms. Its leaves compile in 702 to 816 ms and patch
in 42 to 58 ms. The root's model is small: it compiles in 8 ms and patches in
7 to 9 ms. A structural revision first spends about 27 ms at a feeder finding
that it must compile, and then compiles.

**At 4,096 devices**, a revision of a tenth of the devices' demand: 13 nodes
patch their models and 68 keep theirs, and the root's children are ready 0.7 s
after the submission starts at the root, where on the product before a change
of data was patched the coordinators it touches took 108.6 s to compile theirs
again and their leaves, compiling theirs one after another as each
coordinator asked them in turn to confirm the plan, about 55 s more (the
median of three runs on each side; `oracle_and_engines.md`, section 4,
"Re-optimization at 4,096 devices"). A revision that changes a coefficient is
compiled again: one that also scales the flexible loads' profiles takes
156.6 s at 4,096 devices with the GPU at the root, its two coordinators
compiling in 107.7 s and their eight leaves, four at once under each, in
19.7 s (the median of three runs).
