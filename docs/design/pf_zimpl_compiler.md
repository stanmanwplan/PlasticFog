<!-- Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0. -->

# The in-process Zimpl compiler, as built

**Pass T2-1. Companion to [`zimpl_inprocess_survey.md`](zimpl_inprocess_survey.md),
which is the normative input: its S1-S10 answers and its D1-D7 decision table
govern what follows. Where this pass diverged, the divergence is recorded here
with its evidence.**

PlasticFog compiles Zimpl models by `fork`/`exec`ing `zimpl(1)` twice per solve
round trip. This pass builds the in-process alternative and proves it produces
the same bytes:

| Layer | File | What it is |
|---|---|---|
| Bridge | `pf_zimpl/pf_ZimplBridge.{h,cpp}` | `zimpl(1)`'s `main()` replicated against the linked front end |
| Glue | `pf_zimpl/pf_ZimplBridgeGlue.{h,c}` | the symbols the archive needs, so `zimpllib.c.o` is never linked |
| Facade | `pf_zimpl/pf_ZimplCompiler.{h,cpp}` | request/result model, staging, digests, `InProcess` and `CliProcess` backends |
| Tool | `pf_zimpl/pf_ZimplParityTool.cpp` | one backend, one compile, from a staged case directory |

Nothing in the tree links any of it yet. The solver managers are untouched: the
seam is a later pass, gated on the parity table below staying green.

---

## 1. D1-D7 as built

### D1 -- composition

Linked: `$ZIMPL_LIB_INSTALL_DIR/lib/libzimpl-pic.a` (the front end).
Compiled here, unmodified, from the pinned vendor tree:

```
xlpglue.c  zlpglue.c  ratlpstore.c  ratmpswrite.c  ratpresolve.c
ratlpfwrite.c  ratmstwrite.c  ratopbwrite.c  ratordwrite.c  ratqbowrite.c
```

**Erratum against D1.** The decision table names the first five and says the
other writers are needed "only if formats beyond MPS are ever wanted". That is
true of the runtime and false of the link. `lps_write` dispatches through a
plain `switch` (`ratlpstore.c:1870-1890`) and `zlpglue.c:146,159` call
`lps_orderfile`/`lps_mstfile` unconditionally, so `lpf_write`, `qbo_write`,
`opb_write`, `lps_orderfile` and `lps_mstfile` are undefined references whether
or not those formats are ever requested. Measured, not assumed -- the five-file
link fails with exactly those five symbols. The alternative would be stubbing
them, which would put PlasticFog code behind a vendor symbol name and turn a
wrong format into a silent no-op; all ten are compiled instead.

`zimpl.c` is never compiled (it defines `main`). `zimpllib.c` is never compiled
and never linked -- see D2.

**The NDEBUG requirement, which the survey did not raise.** The vendor objects
compiled here MUST carry `-DNDEBUG` regardless of this repository's build type,
and the CMake block does exactly that. `zimpl/mme.h:97-113` adds an
`unsigned int sid` member to shared structs when `NDEBUG` is absent -- among
them `struct mono` (`zimpl/mono.h:54`), which crosses the boundary between our
objects and the archive. The installed archive is a Release build. Mixing the
two layouts in one process is silent memory corruption, not a warning.

A related trap in the same family: the vendor CMake build does **not** define
`NO_MSHELL`, so `libzimpl-pic.a` carries the tracking `mshell` -- every
allocation is prefixed with an `MHDR` header, and `zimpl/mshell.h` rewrites
`malloc`/`free`/`strdup` as macros in every translation unit that includes it.
`pf_ZimplBridge.cpp` therefore does **not** include `mshell.h` (it would rewrite
`malloc`/`free` for the C++ standard library too) and releases Zimpl-allocated
buffers through `pf_ZimplGlue_freeZimplBuffer()` instead. Calling libc's `free`
on the `prog_tostr` result would hand libc an interior pointer.

### D2 -- error handling

Option B, as recommended: replicate `main()`'s flow and supply the bridge's own
`zpl_exit`. `pf_ZimplBridgeGlue.c` defines the four symbols that would otherwise
pull `zimpllib.c.o` out of the archive:

| Symbol | Why the archive wants it | What we supply |
|---|---|---|
| `verbose` | 7 archive members | `int verbose = VERB_QUIET`, set per compile |
| `zpl_exit` | 9 archive members | `longjmp` into the bridge's own `jmp_buf` |
| `zpl_var_print` | `entry.c.o` | transcribed verbatim |
| `zpl_add_parameter` | (not needed by the archive; needed by us for `-D`) | transcribed verbatim |

Verified: `nm build-tests/pf_ZimplParityTool` contains no `zpl_read`,
no `zpl_read_with_args` and no `zpl_print_banner`, and does contain
`T zpl_exit`, `T zpl_var_print`, `T zpl_add_parameter` and `B verbose`.

The setjmp region lives in C (`pf_ZimplGlue_protect`), not in the C++
translation unit, and covers exactly what `zpl_read_with_args` covers:
`symbol_new` through `prog_execute`. A `longjmp` therefore never crosses a frame
holding a C++ object with a destructor. That the region is sufficient is a fact
about the pinned tree, not an assumption: only `code.c`, `elem.c`, `inst.c`,
`iread.c`, `load.c`, `stmt.c`, `strstore2.c`, `vinst.c` and the generated
scanner call `zpl_exit`, and every one of them is reachable only from
`prog_load`/`prog_execute`. Nothing on the setup, write or teardown path calls
it. If it is called anyway, the glue prints a structured line and aborts --
that is a bridge defect, and returning from a function upstream declares
`is_NORETURN` is not an option.

### D3 -- ownership

The bridge owns the `Lps`. It calls `xlp_alloc` itself and `xlp_free` **after**
the products are written, mirroring `zimpl.c:378` and `zimpl.c:571`. This is the
inversion of `zpl_read*`, which frees the `Lps` before returning and is the
reason that entry point cannot produce byte-identical output.

### D4 -- the replication checklist

Section 12 of the survey, beside what the code does. Every line is in
`pf_ZimplBridge_compile`, in this order.

| # | Checklist | As built |
|---|---|---|
| 1 | `conname_format(...)` explicitly, every compile | `pf_ZimplGlue_connameReset(full)` -- resets the statics *and* sets the format |
| 2 | `verbose = VERB_QUIET` | `pf_ZimplGlue_setVerbose(in.verbosity)`, default 0 |
| 3 | `lp = xlp_alloc(entry, false, NULL)`, entry spelled exactly | `xlp_alloc(in.entryFileName.c_str(), false, NULL)`, bare relative name |
| 4 | `zlp_setnamelen(lp, 0)` | identical |
| 5 | `blk_init(); str_init(); rand_init(seed); numb_init(false); elem_init(); set_init(); mio_init(); interns_init(); local_init();` | identical, in that order (`zimpl.c:382-390`) |
| 6 | `set_pseudo_new()` + `symbol_new(SYMBOL_NAME_INTERNAL, SYM_VAR, set, 100, ENTRY_NULL)` + `set_free` | identical, inside the protected region |
| 7 | `prog_new(); prog_load(prog, NULL, entry);` then reject `prog_is_empty` | identical; the rejection prints upstream's Error 168 text and fails the compile |
| 8 | `prog_execute(prog, lp)` | identical |
| 9 | `prog_tostr(prog, "* ", "This file was automatically generated by Zimpl", 128)` | identical; the title is a named constant so it cannot be reworded |
| 10 | `zlp_write(lp, fp, LP_FORM_MPS, "", prog_text)` | identical -- `""`, not `NULL`; note this scales the model |
| 11 | **then** `zlp_transtable(lp, fp_tbl, LP_FORM_MPS)` | identical, never before step 10 |
| 12 | `free(prog_text); prog_free(prog); xlp_free(lp);` then the `*_exit` calls in `zimpl.c:569-579` order | see below |

**Divergence in step 12, in favor of upstream.** The survey's prose says
"`prog_free(prog); xlp_free(lp);` then the nine `*_exit` calls". `zimpl.c`
itself, which the survey cites, interleaves them: `local_exit(); interns_exit();
xlp_free(lp); mio_exit(); symbol_exit(); define_exit(); set_exit(); elem_exit();
numb_exit(); str_exit(); blk_exit();` -- ten calls with `xlp_free` third. The
bridge follows `zimpl.c` exactly. (`zpl_read*` uses a third order again,
freeing the `Lps` before `local_exit`.) The teardown runs identically on the
success and the error path.

One consequence of the write-before-free ordering is worth stating plainly: the
products are `open_memstream` buffers, finalized by `fclose` before the `Lps`
goes away, so no product ever touches a filesystem unless the caller asks for
`Hybrid` storage.

### D5 -- staging

`/dev/shm/pf_zimpl-<uid>/<digest>/` (the account's own root, `pf_ZimplShm.h`; another account's
directory under that name, or one others can write, is not used), mode 0700, `chdir` into it, compile with the bare
relative entry name, `chdir` back, remove the directory. `mio_add_strg_file` is
deliberately NOT used in v1; see section 4.

If `/dev/shm` is absent the facade falls back to `$TMPDIR` (or `/tmp`) and says
so in the result's diagnostics rather than silently. If the content-addressed
name is already taken -- only possible from another process, since this one
holds the compile mutex -- it disambiguates with `-<pid>-<n>` rather than
trampling somebody else's compile.

The directory is removed on **every** path, including every error path and
including a failure during staging itself: it is owned by a scope guard, not by
a cleanup branch. `Hybrid` is the single exception, and only on success, where
the caller is told the path and takes ownership.

### D6 -- `with_management`

`numb_init(false)`. Follow SCIP, not the CLI. The GMP allocator override is
never installed, so `mp_set_memory_functions` is never called in a process that
may have other GMP tenants. The lost pool is a throughput optimization for a
compile that takes single-digit milliseconds.

### D7 -- concurrency

One process-wide `std::mutex`, `pf_ZimplBridge_mutex()`, taken by **both**
backends around staging, compile and cleanup. The CLI backend does not need it
for Zimpl's sake -- its Zimpl runs in a child process -- but taking it gives the
two backends uniform semantics and serializes the staging directory work as
well. The argument for one-at-a-time is survey S6: `jmp_buf`, the generated
parser, `optind`, the constraint-name statics and the working directory are all
process-scoped.

---

## 2. Constraint-name hygiene, and the assertion hazard

`conname.c`'s statics (`cform`, `count`, `cname`, `cpfix`, `clen`) are reset by
no `*_exit`. Two failure modes follow, and `pf_ZimplGlue_connameReset()` closes
both through the public API only:

```c
conname_format(CON_FORM_MAKE);   /* cannot reach xlp_conname_exists()      */
(void)conname_set("");           /* installs a fresh cname/cpfix pair      */
conname_free();                  /* frees it; cname == NULL again          */
conname_format(full ? CON_FORM_FULL : CON_FORM_NAME);   /* S8, explicit    */
```

* The `CON_FORM_MAKE` first line is load-bearing. In `CON_FORM_NAME` mode
  `conname_set` calls `xlp_conname_exists(prog_get_lp(), ...)`, and `prog.c`'s
  `lp_data` is set only by `prog_execute` -- at the top of a compile it is
  either `NULL` or a dangling pointer to the previous compile's freed `Lps`.
  `CON_FORM_MAKE` returns at `conname.c:90-91` before that call.
* `conname_free()` is never called blind. It asserts `cname != NULL` and frees
  `cpfix` **without nulling it**, so calling it twice is a double free. Pairing
  it with a `conname_set` -- the same pairing `inst.c` uses -- is the only safe
  sequence available.

**The hazard, stated for anyone who rebuilds the vendor library without
NDEBUG:** the `conname_set` above trips `assert(cname == NULL)` exactly when it
is doing its job, i.e. after a failed compile left the static populated. The
installed archive is a Release build, so the assertion is compiled out and the
call cleanly overwrites the orphaned pointers. The same note is in
`pf_ZimplBridgeGlue.h` where a maintainer will meet it.

**What this does not do:** `count` is not reset. It is only reachable through
`conname_set` in `CON_FORM_NAME` mode, which is the mode that would dereference
the stale `lp_data`, so resetting it would trade a cosmetic problem for a
use-after-free. It is immaterial: `count` is used by `conname_get` only in
`CON_FORM_MAKE`, which the facade cannot express (`conNameFormat` is
`{Default, Full}` = `{CON_FORM_NAME, CON_FORM_FULL}`), and `CON_FORM_NAME`
resets it at every `conname_set` anyway. The `pf_ZimplCompiler` conname-isolation
test is the standing proof that the formats do not leak between compiles.

---

## 3. The caveats a service owner has to know

### 3.1 The compile changes the process working directory

This is not an implementation shortcut. Byte parity requires it:

* the MPS `NAME` field is the first eight characters of the entry filename
  **exactly as passed** (`ratmpswrite.c:181-184`), which is why the goldens read
  `NAME            Pf.zpl`, not an absolute path;
* data files named in `read` statements resolve against the **process CWD**
  (`iread.c:730`, survey S7), with no search path.

So the bridge saves the CWD, `chdir`s into the staging directory, compiles with
the bare name, and restores the CWD on every path -- success, model error, and
the "could not restore" case, which is reported as a failure because nothing in
the process can be trusted to do relative I/O afterwards.

**During the compile window, every other thread in the process sees the changed
working directory.** In unit scope that is safe. In a service it is a real
constraint: anything doing relative I/O concurrently with a compile is affected.
The compile mutex serializes compiles against each other, not against unrelated
threads. Two ways out at the service seam, both deferred to Z3: adopt
`mio_add_strg_file` (section 4), which removes the `chdir` entirely, or use
absolute paths everywhere else in the process.

### 3.2 The compile takes fd 1 and fd 2

Same class of process-global mutation, same mutex, and it exists for two
different reasons.

`fd 2` is taken so that Zimpl's diagnostics -- which it writes to `stderr` and
nowhere else -- come back as data on `pf_ZimplCompileResult::diagnostics`. This
one is optional (`pf_ZimplBridgeInput::captureStderr`).

`fd 1` is taken **unconditionally**, and that is a finding rather than a
preference. The survey's S5 concluded that everything verbosity-gated writes to
`stdout`, so a bridge that leaves `verbose` at `VERB_QUIET` is silent. That is
true of the success path and false of the error path: `numb_exit` prints
`"Numb store count %d"` (`numbgmp.c:149-150`) with no verbosity gate whenever a
`longjmp` left a `Numb` outstanding, which upstream never had to care about
because the process was exiting. Measured on the `err_syntax` fixture: 19 bytes
on `stdout` before the capture was added. A service must not print, so the
bridge takes fd 1 for the compile window and folds whatever lands there into the
diagnostics. That is the answer to the open question Z0 left: **no banner, ever,
and no anything else either.**

### 3.3 What a failed compile leaks

Measured, not estimated (`pf_ZimplGlue_memUsed()` reports Zimpl's own `mshell`
accounting):

| Sequence | Bytes still held by Zimpl |
|---|---|
| start | 0 |
| 20 successful compiles | 72 |
| + 20 failed compiles | 21306 |
| + 20 more successful compiles | 21192 |

So a **successful** compile leaks nothing that accumulates -- the steady state
for a service -- and a **failed** compile leaves roughly 1.06 kB behind. Over
the unit test's 200 alternating compiles that is ~108 kB, and peak RSS moves
from 30124 kB to 30760 kB (2.1%) across the same run. Bounded, and two orders of
magnitude away from mattering; a service that failed a million compiles would
want to restart.

The survey's S2 inventory named local frames and the constraint-name pair. The
`err_syntax` fixture reaches neither (a parse error never instantiates a
`subto`), so the measured residue is something S2 did not enumerate -- the
`MetaFilePtr` and `Source` state a `longjmp` out of `prog_load` skips, plus the
GMP limbs of the outstanding `Numb`s that `numb_exit` reports and does not
`mpq_clear`. **No file descriptor is leaked** by this error class: measured
across 20 failed compiles, `/proc/self/fd` was unchanged. A different error
class could leak one -- `iread.c:730` opens a data file through `mio_open` and
an error inside `read` would skip its `mio_close` -- and that is untested here
because the fixture set does not contain such a case. It is bounded by one
descriptor per malformed data file and is worth a case at the Z3 seam.

---

## 4. Not in v1

* **`mio_add_strg_file` -- the in-memory input seam.** The hook is a public,
  exported upstream API and its semantics are pinned in survey S7: register
  before the call, repeat per compile (`mio_exit` frees the list every time),
  names must match what the model says exactly, and an `include` must be
  registered under its `make_pathname`-resolved name. It is the better design --
  no staging, no cleanup obligation, no tmpfs assumption, and it removes the
  `chdir` -- and it is deliberately not in this pass. Staging keeps everything
  except the process boundary identical while byte parity is being established,
  so a parity failure has one candidate cause instead of two. Adopt it only
  after parity has been green at the live seam, behind this same harness.
* **Worker or service backends.** `pf_ZimplBackendKind` has room for them; the
  facade does not have them.
* **Building the model through `xlp_*` directly.** A bridge that skipped the
  `Lps` and fed a solver structure straight from the callbacks -- what SCIP
  does -- is a different product, not an optimization of this one, and it gives
  up the `.mps`/`.tbl` that `pf_RmpService` parses.
* **Formats other than MPS, and the options that only affect them.** `-t` other
  than `mps`, `-l`, `-o`, `-r`, `-F` are not representable in the request model.
  `-P` (input pipe) and `-F` (output filter) are not representable **by design**:
  both are `popen` paths, and nothing from a request may reach a shell.

---

## 5. Security posture

The threat model is a request whose contents are not fully trusted -- a model
name, a data file name, or a define arriving from a client.

| Rule | Where | Why |
|---|---|---|
| logical names match `^[A-Za-z0-9._-]+$` | `pf_ZimplCompiler::validateLogicalName` | no path separators, no traversal, no shell punctuation |
| no leading `-` | same | it would be read as an option by the CLI |
| no leading `#` | same | `mio_open` treats a leading `#` as a **`popen` command pipe** (`metaio.c:212-227`) -- this one is Zimpl's own shell path, not the CLI's |
| not `.` or `..`, at most 200 characters | same | |
| the entry file must be one of the request's files | `validateRequest` | a compile cannot name something that was not supplied |
| duplicate logical names are rejected | same | staging would otherwise depend on ordering |
| defines: identifier `=` `[A-Za-z0-9_.+-]+` **for the CLI backend only** | `validateDefineForShell` | these tokens are handed to `/bin/sh` |
| defines: ASCII identifier `=` nonempty printable value, bounded, for the in-process backend | `validateDefineForBridge` | malformed options are refused before compilation, naming the define and its reason (`define "<d>" rejected: <reason>`); no value reaches a shell |

**The documented asymmetry.** Both backends refuse malformed names and missing
or empty values. The CLI also refuses shell punctuation in a value. The
in-process backend accepts that punctuation in a syntactically valid define:
Zimpl installs a numeric value as a number and another nonempty value as a
string. A successful in-process compile therefore does not mean that a supplied
define was ignored. For example, `pf_label=alpha;beta` is an in-process string
parameter and is refused by the CLI facade.

`requestDigest` is SHA-256 (`pf_Hash::sha256`, reused, not vendored) over a
canonical, length-framed serialization of: every file's name and bytes in
logical-name order, the defines in order, the options, the pinned Zimpl commit
hash, and the bridge revision constant. It is backend-independent by
construction -- it identifies the compile, not the route -- and excludes the
request context, so two requests differing only in `requestId` share a digest.

---

## 6. LGPL boundary inventory

Zimpl is LGPL v3 (`LICENSE:1-2` of the pinned tree, per-file grant at
`zimpllib.h:9-25`). The boundary is exactly this, and nothing else in the
repository is derived from Zimpl.

**Linked, unmodified, not in this repository:**

| Artifact | Provenance |
|---|---|
| `libzimpl-pic.a` | built from commit `c3f9d4debe2d806ed98c6204b24744d1ab3be2f8` (3.8.0), SHA-256 `9811d7271f69aaed4e4b0953c4c9381e5a734095cfae9036334aaeecfed1c09d` |

**Compiled from the pinned vendor tree, unmodified, upstream headers intact,
not copied into this repository:**

```
~/dev/vendor/src/zimpl-lib/src/zimpl/xlpglue.c
~/dev/vendor/src/zimpl-lib/src/zimpl/zlpglue.c
~/dev/vendor/src/zimpl-lib/src/zimpl/ratlpstore.c
~/dev/vendor/src/zimpl-lib/src/zimpl/ratmpswrite.c
~/dev/vendor/src/zimpl-lib/src/zimpl/ratpresolve.c
~/dev/vendor/src/zimpl-lib/src/zimpl/ratlpfwrite.c
~/dev/vendor/src/zimpl-lib/src/zimpl/ratmstwrite.c
~/dev/vendor/src/zimpl-lib/src/zimpl/ratopbwrite.c
~/dev/vendor/src/zimpl-lib/src/zimpl/ratordwrite.c
~/dev/vendor/src/zimpl-lib/src/zimpl/ratqbowrite.c
```

**Transcribed into this repository, verbatim, under the upstream header:**

| Function | Upstream site | Here |
|---|---|---|
| `is_valid_identifier` | `zimpllib.c:112-127` | `pf_ZimplBridgeGlue.c`, inside the marked transcription block |
| `zpl_var_print` | `zimpllib.c:129-159` | same |
| `zpl_add_parameter` | `zimpllib.c:161-211` | same |

The block is delimited by `BEGIN/END TRANSCRIPTION FROM UPSTREAM zimpllib.c`
comments and carries `zimpllib.c`'s copyright and LGPL notice verbatim
immediately above it. Everything else in that file, and every other file under
`pf_zimpl/`, is fresh PlasticFog code under the PlasticFog header.

**Release posture** (ruling ZD5): the bridge object embeds LGPL-licensed
objects; the bridge's own sources are published in this repository; the vendor
provenance is pinned by commit hash and artifact digest above, and the vendor
tree is unmodified, so a recipient can rebuild and relink the LGPL portion.

---

## 7. Evidence

| Claim | Where it is asserted |
|---|---|
| byte parity, both backends, all three cases, twice each | `tests/tools/zimpl_parity.sh --backend {cli,inprocess} --determinism` |
| byte parity against the same goldens, in a long-lived process | `pf_ZimplCompiler_Tests`, golden-parity and CLI-parity cases |
| a failed compile is caught and the next one succeeds | `pf_ZimplCompiler_Tests`, error-recovery case |
| 200 alternating compiles: every outcome correct, peak RSS plateaus | `pf_ZimplCompiler_Tests`, repeat-compile case (prints both series) |
| `-n cf` does not leak into the next compile | `pf_ZimplCompiler_Tests`, conname-isolation case |
| the working directory is restored on both paths | `pf_ZimplCompiler_Tests`, cwd case |
| an in-process compile writes zero bytes to stdout | `pf_ZimplCompiler_Tests`, stdout-silence case, and the harness's per-case stdout check |
| the digest identifies a request and nothing else | `pf_ZimplCompiler_Tests`, digest case |
| hostile names and defines are refused before anything runs | `pf_ZimplCompiler_Tests`, security case |

The harness's no-`--backend` mode still runs the pristine CLI against its own
goldens. Keep it: it is what catches a vendor upgrade that changes output
silently, and it is the reason `CliProcess` is a permanent part of the facade
rather than scaffolding.

---

## 8. Source identity and residency (ruling ZD3), as built

`pf_zimpl/pf_ZimplSource_Registry.{h,cpp}`. DDS-free; depends on the
problem-input layer and nothing else. It never touches the filesystem except
in `writeModelsUsedManifest()`, which writes exactly where it is told and is
called by nobody.

### 8.1 The no-second-ID-space rule, as a conformance requirement

Finding **T2-F5** is a standing rule for everything in this pass, not a note:

> No component in `pf_zimpl/` may mint an identifier. Every key comes from a
> layer that already owns one: `(modelId, sha256)` from the problem-input
> layer, `revision` from `pf_ProblemInput_Manager`'s commit counter,
> `(nodeId, role)` from the topology, and `requestDigest` from
> `pf_ZimplCompiler::digest()`.

How to check it. There is no counter, no UUID, no handle and no hash of
anything other than source bytes in either new component. The two monotonic
numbers that do exist -- the registry's LRU touch clock and the cache's -- are
private, never serialized, never exposed and never used to name anything; they
would be indistinguishable from a `std::list` splice.

The one place the rule has teeth is ingestion. `pf_ProblemInput` sets
`source.sha256 = pf_Hash::sha256(resolvedContent)`. A definition assembled in
memory never went through the codec and may arrive with the field empty, so
`identityHash()` computes **the same function over the same bytes** rather
than deriving something of its own. A source with neither a supplied hash nor
resolvable bytes is *skipped and counted* (`sourcesSkipped`) -- the one case
where inventing an identity would have been convenient is the case that
refuses to.

### 8.2 What is stored and what is derived

| | Stored | Derived on demand |
|---|---|---|
| source bytes | once per distinct `(modelId, sha256)` | -- |
| topology | per revision: nodes, boundaries, and the revision's `id -> sha256` map | -- |
| usages (`node`, `role`) | -- | from the revision's service bindings |
| relations (master `<->` subproblem) | -- | from the revision's boundaries |

`related()` and the usage list in a `pf_ZimplSourceView` are computed at call
time. There is no relation index, so there is nothing that can disagree with
the definition it came from. `pf_ZimplRegistry_Tests` asserts this the only
way it can be asserted: it `remove()`s a model's bytes and shows `related()`
still answers, because a relation is a statement about topology and not about
what is resident.

### 8.3 The pinning lifecycle

```
  pf_ProblemInput_Manager                  pf_ZimplSource_Registry
  =======================                  =======================

   commit(rev N)
        |
        |  Observer(commit)            registerProblem(snapshot, pin=true)
        +----------------------------> +-----------------------------------+
                                       | 1. ingest every model/data source |
                                       |    key = (modelId, sha256)        |
                                       | 2. record rev N's topology        |
                                       | 3. mark rev N PINNED  <-- before  |
                                       |    the budget is applied          |
                                       | 4. trim revisions, then evict     |
                                       +-----------------------------------+
                                                       |
                                          unpinBefore(N)|
                                                       v
                                       +-----------------------------------+
                                       | every revision < N is unpinned    |
                                       +-----------------------------------+
                                                       |
                                                 evict()|
                                                       v
                                       +-----------------------------------+
                                       | LRU over UNPINNED entries only    |
                                       +-----------------------------------+

  Residency of one source across the commit:

    in rev N-1 and rev N   pinned by N-1 ---> pinned by N        PERMANENT
                           (never unpinned in between: step 3 of the
                            ingest precedes unpinBefore(N))

    in rev N-1 only        pinned by N-1 ---> unpinned           TEMPORARY
                           (resident until the budget wants the space)

    in rev N only          absent -------> pinned by N           PERMANENT

    remove(id, sha)        tombstoned -> evicted now, and a later pin()
                           of a revision that names it will NOT resurrect it
```

Two orderings in that diagram are load-bearing, and both are asserted:

* **pin before budget.** `registerProblem(problem, /*pinRevision=*/true)`
  marks the revision pinned *before* `evictLocked()` runs. Pinning afterwards
  would be a race against the registry's own eviction -- a working set larger
  than the budget would be ingested and then partly thrown away microseconds
  before the pin that was meant to protect it arrived. The test runs a
  two-commit sequence under a **one-byte** budget and requires the committed
  working set to survive it.
* **pin new before unpin old.** A source carried forward is pinned by revision
  N before revision N-1's pin is dropped, so it is never momentarily
  evictable.

The budget is a target, not a promise: if everything resident is pinned,
`evict()` returns 0 and `residentBytes()` honestly reports being over budget.
Dropping a source a live revision still needs would be the worse failure.

### 8.4 The models-used manifest -- the ZD3 app-notification artifact

`modelsUsedManifest(revision)` returns a JSON **array**, sorted by
`(modelId, nodeId, role, kind)` so it is byte-stable:

```json
[
  { "modelId": "rmp_master", "sha256": "6b86...", "nodeId": "fleet",
    "role": "priceMaster", "kind": "model" }
]
```

The ruling names four fields. `kind` is a fifth, and additive: without it the
artifact could describe model provenance but not data provenance, and the only
alternative was to put a data-spec id in a field called `modelId` silently. A
consumer reading only the four named fields is unaffected. Track 1's results
document is the intended consumer at merge time.

The manifest is derived from the revision's **topology**, not from what is
resident, so eviction and `remove()` do not change it. An unknown revision
yields `[]`.

---

## 9. Artifact caching and persistence timing (ruling ZD4), as built

`pf_zimpl/pf_ZimplArtifact_Cache.{h,cpp}`. Keyed by `requestDigest` and
nothing else.

### 9.1 The no-writes-during-rounds contract

Stated verbatim in the header, and repeated here so the two cannot drift:

> The artifact cache performs NO filesystem write during a solve. It writes
> only when `persistSnapshot()` is called explicitly by the application, and
> only when `PF_ZIMPL_PERSIST` is set to `api`. There is no periodic flush, no
> write-behind, no write-on-eviction, no write-on-shutdown and no temporary
> spill file. With `PF_ZIMPL_PERSIST` unset or set to `never`,
> `persistSnapshot()` refuses and the cache is a pure in-memory structure that
> cannot touch the filesystem on any code path.

`persistMode()` treats **only** the exact string `api` as enabling. Unset,
empty, `never`, and any typo are all `Never`; a misspelled environment
variable cannot turn writes on. `loadSnapshot()` is gated the same way,
because "never" means no persistence rather than "write never, read anyway".

`persistSnapshot()` writes every artifact to a `.tmp` sibling and renames it,
and renames `manifest.json` **last**, so a reader sees either the previous
snapshot or the new one and never a mixture. `loadSnapshot()` verifies every
artifact's bytes against the hash recorded in the manifest and builds the
whole entry set before publishing any of it, so a corrupt snapshot leaves the
live cache exactly as it was.

The default is asserted as an *absence*. `pf_ZimplRegistry_Tests` points
`HOME`, `TMPDIR`, `XDG_CACHE_HOME`, `XDG_DATA_HOME`, `XDG_CONFIG_HOME` and
`XDG_STATE_HOME` at a sandbox directory it owns, unsets `PF_ZIMPL_PERSIST`,
runs the entire matrix, and fails if a single filesystem entry appears in that
tree. The explicit round-trip writes under a separate `work/` directory
because it was told to.

### 9.2 Single flight

Two threads asking for the same digest at the same time produce **one**
compile. The second blocks on a per-entry condition variable and returns the
first's result. This is not a performance nicety: the Zimpl front end is a
process-global singleton serialized behind one mutex (D7), so without single
flight the second thread would queue behind the first and then repeat work
whose answer it was already waiting for. The producer runs *outside* the cache
mutex; only the bookkeeping is serialized.

It is asserted twice, because the two assertions prove different things:

* deterministically, with a gated producer that is provably still in flight
  when the second caller arrives -- `waits == 1`, `producerCalls == 1`;
* against the **real bridge**, with a counting `pf_ZimplCompiler` decorator
  wrapping the InProcess backend: two concurrent identical requests, and
  `compile()` is entered exactly once. The artifact both callers receive is
  compared against the committed golden `Pf.mps`, byte for byte.

A compile that returns `ok == false` collapses the flight -- both callers get
the one failure -- and is then dropped, so the next request recompiles. A
failure can be environmental, and pinning a transient failure to a digest for
the life of the process would be worse than recompiling.
`retainFailures(true)` changes that for a caller that wants it.

A `pf_ZimplStorageMode::Hybrid` request **bypasses** the cache and compiles
every time. Hybrid's contract is that the caller owns a real staging directory
that the compile just produced; a cached result cannot honor that, because
the second caller would receive a path naming a directory the first caller
already owns or has since removed.

### 9.3 Pin follows source

An artifact whose contributing sources are **all** pinned in the registry is
itself pinned and is never evicted by the byte budget. Contributing sources
are attributed by content hash through
`pf_ZimplSource_Registry::keysForContent()` -- the request's file bytes are
hashed with the same `pf_Hash::sha256`, so no identifier is invented here
either. An artifact with no attributed sources is never pinned, however much
is pinned elsewhere.

`invalidateByModel(modelId)` beats pinning on purpose. A spot update means the
artifact is *wrong*, and a wrong artifact that is pinned is the worst of the
four combinations.

### 9.4 Budgets and environment

| Variable | Default | Units | Applies to | Behavior |
|---|---|---|---|---|
| `PF_ZIMPL_REGISTRY_MB` | 64 | MB | `pf_ZimplSource_Registry` | LRU over unpinned sources |
| `PF_ZIMPL_CACHE_MB` | 128 | MB | `pf_ZimplArtifact_Cache` | LRU over unpinned artifacts |
| `PF_ZIMPL_PERSIST` | `never` | `never` \| `api` | `pf_ZimplArtifact_Cache` | `api` is the only value that permits `persistSnapshot()` / `loadSnapshot()` |

Both budgets are read once, at construction. A malformed or zero setting falls
back to the default rather than failing a service's construction over an
environment typo; anything above 65536 MB is treated as malformed. Passing a
non-zero `byteBudget` to either constructor takes the value literally, in
bytes, and does not consult the environment -- that arm exists so the tests
can force eviction deterministically.

Retention of revision *topology* is bounded independently of bytes:
`kMaxRetainedRevisions` is 16, oldest unpinned first, so a long-lived process
that commits thousands of updates does not accumulate topology. A pinned
revision is never dropped.

---

## 10. Evidence, ZD3 and ZD4

| Claim | Where it is asserted |
|---|---|
| identity is the problem-input layer's `(modelId, sha256)`, computed with the same function over the same bytes | `pf_ZimplRegistry_Tests`, ingest case |
| a source with no hash and no bytes is skipped, not invented | `pf_ZimplRegistry_Tests`, ingest case (`sourcesSkipped`) |
| the identity is the PAIR: right id + wrong hash misses | `pf_ZimplRegistry_Tests`, hit/miss case |
| relations are derived, not stored | `pf_ZimplRegistry_Tests`, relation case (survives `remove()`) |
| a source carried across a commit is never momentarily unpinned | `pf_ZimplRegistry_Tests`, pin-across-commits case |
| a committed working set survives a one-byte budget | `pf_ZimplRegistry_Tests`, pin-across-commits case |
| eviction is LRU and pinned entries survive | `pf_ZimplRegistry_Tests`, eviction case |
| `remove()` = unpin + evict now, and re-pinning does not resurrect | `pf_ZimplRegistry_Tests`, remove case |
| the manifest is topology-derived, byte-stable, and complete | `pf_ZimplRegistry_Tests`, manifest case |
| two concurrent identical requests reach the bridge exactly once | `pf_ZimplRegistry_Tests`, single-flight cases (both) |
| the cached artifact is the committed golden, byte for byte | `pf_ZimplRegistry_Tests`, single-flight-against-the-bridge case |
| a failure is not retained; a Hybrid request is not cached | `pf_ZimplRegistry_Tests`, single-flight cases |
| `invalidateByModel()` drops the entry and the next request recompiles | `pf_ZimplRegistry_Tests`, invalidation case |
| an artifact is pinned exactly while its sources are | `pf_ZimplRegistry_Tests`, digest-pin-coupling case |
| `PF_ZIMPL_PERSIST` unset writes ZERO filesystem entries, run-wide | `pf_ZimplRegistry_Tests`, sandbox scan in `main()` |
| only the exact string `api` enables persistence | `pf_ZimplRegistry_Tests`, default-never case |
| the snapshot round-trips byte for byte, and a corrupt one is rejected | `pf_ZimplRegistry_Tests`, round-trip case |
