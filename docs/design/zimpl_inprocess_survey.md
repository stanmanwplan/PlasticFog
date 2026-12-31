<!-- Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0. -->

# Zimpl in-process survey

**Pass T2-0. Status: survey complete, no repository code changed.**

PlasticFog compiles Zimpl models by `fork`/`exec`ing the `zimpl(1)` binary, twice
per solve round trip:

| Caller | Command | Site |
|---|---|---|
| RMP | `zimpl Pf.zpl -t mps -n cf` | `pf_RmpService_Solver_Manager.cpp:1996` |
| Subproblem | `zimpl <id>.zpl -t mps` | `pf_SubprobService_Solver_Manager.cpp:930` |

Both then read the products back off the filesystem. The proposal is to link
Zimpl in and compile in-process. This memo prices that: what the upstream
library actually gives you, what it does not, what the error path really does,
and what byte-identical output requires. Every answer is from the source of the
pinned commit, with `file:line`. The decision table Prompt Z1 executes is at the
end.

Nothing here is a decree. Where a judgment call is involved -- the input seam
in particular -- the alternatives are priced and a recommendation is made with
its reasoning exposed, because the reasoning is the part that has to survive
contact with the implementation.

---

## 0. What was pinned and built

| | |
|---|---|
| Upstream | `https://github.com/scipopt/zimpl` |
| Commit | `c3f9d4debe2d806ed98c6204b24744d1ab3be2f8` |
| Commit date | 2026-04-23 13:25:01 +0900 |
| Subject | `restore old special chars for u-umlaut` |
| Branch | `master` (HEAD at clone time) |
| Version | `3.8.0`, from `CMakeLists.txt:4` (`project(ZIMPL VERSION 3.8.0 ...)`) |
| Tag | **none for 3.8.0.** The newest tag in the repository is `v3.7.1` (`3f1982d`). HEAD is pinned by hash. |
| License | LGPL v3, `LICENSE:1-2` ("GNU LESSER GENERAL PUBLIC LICENSE / Version 3, 29 June 2007"); per-file grant at `zimpllib.h:9-25` |
| Source tree | `~/dev/vendor/src/zimpl-lib` |
| Install prefix | `~/dev/vendor/install/zimpl-lib` |

The pin is confirmed against the running system rather than assumed. The CLI
built from this source produces **byte-identical** `Pf.mps` and `Pf.tbl` to the
pre-existing reference CLI at `~/dev/vendor/install/zimpl/bin/zimpl` (3.8.0) on
the pf002 RMP model. So the source being surveyed is the code the product is
running today.

Build:

```bash
cmake -S . -B build-lib -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_INSTALL_PREFIX=$HOME/dev/vendor/install/zimpl-lib
cmake --build build-lib -j5
cmake --install build-lib
```

Dependencies all resolved from the system: Bison 3.8.2, Flex 2.6.4, GMP 6.3.0,
zlib 1.3, GCC 13.3.0, CMake 3.28.3. Nothing had to be installed, so there is no
`apt` follow-up.

---

## 1. What the library contains -- Q1, Q2, Q3

The answers are structural, and they are the single most consequential finding
in this survey. `src/CMakeLists.txt` splits the sources in two:
`libsources` (:12-57) becomes the library, `binsources` (:59-70) is compiled
**only into the executable**.

```
binsources = zimpl.c xlpglue.c zlpglue.c ratlpstore.c
             ratlpfwrite.c ratmpswrite.c ratmstwrite.c
             ratopbwrite.c ratordwrite.c ratqbowrite.c ratpresolve.c
```

Measured on the installed `libzimpl.a` (41 objects):

| | Question | Answer | Evidence |
|---|---|---|---|
| **Q1** | Does the library contain `xlp_*` definitions (`xlpglue.o`)? | **No.** Zero defined; **12 undefined**, which the consumer must supply: `xlp_alloc`, `xlp_free`, `xlp_addvar`, `xlp_addcon_term`, `xlp_addsos_term`, `xlp_addtoobj`, `xlp_setobj`, `xlp_conname_exists`, `xlp_getclass`, `xlp_getlower`, `xlp_getupper`, `xlp_getvarname` | `nm --defined-only libzimpl.a`; `src/CMakeLists.txt:61` |
| **Q2** | Does it contain `lps_*` (`ratlpstore`/`ratmpswrite`)? | **No**, and not even as undefined references -- nothing in the library names them. `ratlpstore.c.o` defines 61 `lps_*` symbols and `ratmpswrite.c.o` defines `mps_write`; both live only in the executable. | `src/CMakeLists.txt:63,65` |
| **Q3** | Does it contain `main` / `zimpl.o`? | **No.** `zimpl.c.o` (which defines `main`) is `binsources` only. | `src/CMakeLists.txt:60` |

`libzimpl.a` is the **front end only**: scanner, parser, interpreter, sets,
numbers, and `zpl_read*`. Everything that turns an evaluated model into an LP or
an MPS file is in the binary. That is exactly the SCIP shape -- SCIP links
`libzimpl` and supplies its own `xlpglue` that builds a `SCIP_PROB` instead of an
`Lps`.

There is a second structural finding of equal weight:

> **Upstream 3.8.0 cannot produce a usable shared library.**
> There is no shared target at all -- `add_library(libzimpl STATIC ...)` and
> `add_library(libzimpl-pic STATIC ...)` (`src/CMakeLists.txt:121,126`) -- and
> `CMakeLists.txt:52` sets `CMAKE_C_VISIBILITY_PRESET hidden` as a *normal*
> variable, which shadows any `-D` cache override. Every object is compiled
> `-fvisibility=hidden`; `readelf` shows `zpl_read_with_args` as `GLOBAL HIDDEN`.
> A `.so` linked from the PIC archive exports nothing at all. Confirmed by
> building a second tree with `-DCMAKE_C_VISIBILITY_PRESET=default`: the flag
> line still reads `-fvisibility=hidden` and the archive is unchanged.

So "shared preferred" is not available without a vendor patch, and no patch is
needed: **`libzimpl-pic.a` is the consumption path**, which is what SCIP uses
and what a service binary wants anyway.

Installed artifacts (`~/dev/vendor/install/zimpl-lib`):

| Artifact | Bytes | SHA-256 |
|---|---|---|
| `lib/libzimpl.a` | 641068 | `bd08cc2b3df31e03f0e23189d07575b996483f7fbc098605db9e237ef64038ad` |
| `lib/libzimpl-pic.a` | 643140 | `9811d7271f69aaed4e4b0953c4c9381e5a734095cfae9036334aaeecfed1c09d` |
| `bin/zimpl` | 349880 | `3fd21a7e51913cf379ca2e9a521d77591bd8ef6fb85d6a8c0f9c3344fca2225d` |

plus 39 headers under `include/zimpl/`, the CMake package files under
`lib/cmake/zimpl/`, and `share/licenses/zimpl/LICENSE`.

---

## 2. S1 -- what `zpl_read_with_args` parses, and what is `main()`-only

`zpl_read_with_args` runs its **own** `getopt` loop over the `argv` you hand it
(`zimpllib.c:315`), against its own, much shorter option string
(`zimpllib.c:289`):

```c
char const* options = "D:mn:P:s:v:";
```

| Option | Accepted by `zpl_read_with_args`? | Effect | Site |
|---|---|---|---|
| `-D name=value` | yes | collected, applied via `zpl_add_parameter` inside the `setjmp` region | `zimpllib.c:319-328`, `:402-403` |
| `-m` | yes | sets `use_startval`, passed to `xlp_alloc` | `zimpllib.c:329-331`, `:378` |
| `-n cm\|cn\|cf` | yes | `conname_format(...)`; a bad argument makes the call **return false immediately** | `zimpllib.c:332-353` |
| `-P cmd` | yes | input pipe command, handed to `prog_load` | `zimpllib.c:354-356`, `:408` |
| `-s seed` | yes | `rand_init(seed)` | `zimpllib.c:357-359`, `:382` |
| `-v N` | yes | sets the global `verbose` | `zimpllib.c:360-362` |
| `-b`, `-f` | **`main()` only** | bison/flex debug | `zimpl.c:214-216,228-230` |
| `-F filter` | **`main()` only** | output filter; swaps `fopen`/`fclose` for `popen`/`pclose` | `zimpl.c:231-237` |
| `-h`, `-V` | **`main()` only** | help / version, then `exit(0)` | `zimpl.c:223-227,318-320` |
| `-l length` | **`main()` only** | `zlp_setnamelen` -- **an output concern, not a parse concern** | `zimpl.c:238-240`, `:380` |
| `-o outfile` | **`main()` only** | output base name | `zimpl.c:266-268` |
| `-O` | **`main()` only** | accepted, then only warns: "Presolve no longer support" | `zimpl.c:269-271`, `:422-423` |
| `-r` | **`main()` only** | write CPLEX order file | `zimpl.c:278-280` |
| `-t fmt` | **`main()` only** | output format | `zimpl.c:281-314` |

The division is not arbitrary: **every option the library accepts affects how the
model is *read*; every option it rejects affects how the model is *written*.**
That is the same seam as Q1-Q3, seen from the command line. A bridge that wants
`-t mps -n cf` gets `-n cf` from the library and has to implement `-t mps`
itself.

Two behaviors worth knowing before wiring `argv`:

* `optind` is reset to 1 at `zimpllib.c:313` with the comment "getopt might be
  called more than once", so repeated calls are safe. `optarg`/`optind` are
  process-global, which is one more reason for the one-compile-at-a-time rule
  in S6.
* `argv[optind]` onward are *all* treated as input files and loaded into one
  `Prog` (`zimpllib.c:407-408`). `argv[0]` is skipped as a program name, so it
  must be present.

---

## 3. S2 -- the error path

**The teardown runs.** The `setjmp` region in both entry points closes at
`zimpllib.c:260` / `:421`, and every release call sits *after* it, on the common
path:

```c
   }                              /* zimpllib.c:421  end of setjmp region      */
   is_longjmp_ok = false;         /* :422                                      */
   if (lp != NULL) { xlp_free(lp); lp = NULL; }        /* :424-428             */
   if (inppipe != NULL) { free(inppipe); ... }         /* :431-435             */
   while(param_count) free(param_table[--param_count]);/* :436-437             */
   free(param_table);                                  /* :438                 */
   if (prog != NULL) { prog_free(prog); prog = NULL; } /* :440-444             */
   local_exit(); interns_exit(); mio_exit(); symbol_exit(); define_exit();
   set_exit(); elem_exit(); numb_exit(); str_exit(); blk_exit();  /* :445-454  */
```

`zpl_read` is identical in shape (`zimpllib.c:261-282`). So a failed compile is
**not** the leak catastrophe it could have been: the string store, the block
allocator, the element and number stores, the symbol table, the metaio string
files and the GMP allocator override are all released either way, and each
`*_exit` resets its own anchor, so the next `*_init` starts clean
(`strstore2.c:135`, `metaio.c:476`, `elem.c:130-158`, `symbol.c:132`,
`define.c:135`, `set4.c:82`, `vinst.c:78-82`). `blk_exit` is the one that does
*not* null its anchors (`blkmem.c:107-131`), but `blk_init` clears all
`MAX_CHAINS` entries on entry (`blkmem.c:96-105`), so a subsequent compile is still
sound.

What actually leaks, per failed compile:

1. **Local frames.** `local_exit` asserts the frame stack is empty and then just
   drops it: `anchor.next = NULL` (`local.c:63-70`). A `longjmp` out of a nested
   `forall` leaves that chain populated, so every `Local` struct still on it is
   leaked -- tens of bytes each, bounded by index-set nesting depth at the point
   of failure. The `Elem` copies they hold are *not* leaked; they come from the
   element store, which `elem_exit` frees wholesale.
2. **Constraint-name state.** `conname_set` (`conname.c:79`) and `conname_free`
   (`conname.c:62`) are paired inside `inst.c` (`:105/:113`, `:260/:268`,
   `:4393/:4408`). A `longjmp` from inside a `subto` skips the `conname_free`,
   leaking `cname` and `cpfix` -- and, more importantly, leaving `cname`
   non-NULL. **This is the one piece of state that is not reset by any
   `*_exit`.**
3. **The option-parse early returns.** `zimpllib.c:336`, `:351`, `:364` and
   `:370-376` return `false` before `blk_init`; the first three leak
   `param_table` and every `strdup`ed `-D` argument plus `inppipe`, and the
   fourth leaks the `-D` strings. Small, one-shot, and only on malformed
   arguments -- but a bridge that builds `argv` programmatically should simply
   never hit them.

The soundness question the leak list exists to answer:

> **Is a subsequent compile sound after a failed one?** Yes in a release build
> (`-DNDEBUG`, which is what `CMAKE_BUILD_TYPE=Release` gives). All init/exit
> pairs are idempotent in the sense that matters -- each `*_exit` leaves its
> module in the state `*_init` expects.
>
> **In an assertions-enabled build, no.** Item 2 makes the *next* compile trip
> `assert(cname == NULL)` at `conname.c:82`, and item 1 makes the *current*
> teardown trip `assert(anchor.element == NULL)` at `local.c:66`. A bridge that
> is expected to survive a bad model and keep serving must either link the
> `NDEBUG` build or reset the `conname` statics itself between compiles. Note
> that `conname_free` is not safe to call blindly: it asserts `cname != NULL`.

And the reason the whole question matters:

> `zpl_exit(retval)` (`zimpllib.c:100-110`) does `longjmp` **only if
> `is_longjmp_ok`**, which is true only inside the `setjmp` region of
> `zpl_read*` (`zimpllib.c:240`, `:392`). Outside it, a release build calls
> `exit(retval)` and a debug build calls `abort()`. Every error in Zimpl --
> syntax, missing file, bad index -- goes through `zpl_exit`. **A bridge that
> drives `prog_load`/`prog_execute` directly, without going through
> `zpl_read*`, has no `setjmp` installed and will terminate the service process
> on the first malformed model.** See the decision table.

---

## 4. S3 -- who owns the `Lps`

**`zpl_read*` frees it before returning.** On both the success and the failure
path:

```c
   if (lp != NULL)
   {
      xlp_free(lp);      /* zimpllib.c:265  (zpl_read)                  */
      lp = NULL;         /* zimpllib.c:425-427 (zpl_read_with_args)     */
   }
```

The `lp` handle is whatever `xlp_alloc` returned (`zimpllib.c:226`, `:378`), so
what is really being said is: *the library calls your `xlp_free` and then
forgets the pointer.* In the CLI's own glue that means `lps_free`
(`xlpglue.c:100-106`); in SCIP's glue it means "release my problem reference".

Consequences for a consumer of `zpl_read*`:

* Nothing usable survives the call. The return value is a bare `bool`.
* Everything you want must be harvested **during** the compile, through the
  `xlp_*` callbacks, or stashed on the `user_data` pointer that `xlp_alloc`
  receives (`zimpllib.c:226`, `:378`) and that Zimpl never dereferences
  (`xlpglue.c:79-82`).
* `main()` does not use `zpl_read*` and therefore keeps the `Lps`: it calls
  `xlp_alloc` itself at `zimpl.c:378`, writes the files, and only then calls
  `xlp_free` at `zimpl.c:571`. That is the whole reason `main()` can write an
  MPS file and `zpl_read*` cannot.

---

## 5. S4 -- the exact write sequence for `-t mps -n cf`

This is the replication checklist. `main()` after `prog_execute` (`zimpl.c:418`):

**1. Statistics, stdout only** -- `zlp_stat(lp)` if `verbose >= VERB_NORMAL`
(`zimpl.c:425-426`) -> `lps_stat` -> a `printf` of name/vars/cons/nonzeros
(`ratlpstore.c:1816`). Not part of any file.

**2. Order file** -- skipped. `write_order` is false unless `-r`
(`zimpl.c:195,278-280,430`).

**3. MST file** -- skipped. `write_mst` is false unless `-m`
(`zimpl.c:196,241-243,453`).

**4. The instance file.** Base name is `strip_extension(strip_path(argv[optind]))`
= `Pf` (`zimpl.c:336-337`), extension `.mps` (`zimpl.c:346-348`), so `Pf.mps`
(`zimpl.c:369`). The header text is built **before** the write:

```c
prog_text = prog_tostr(prog, "* ", title, 128);        /* zimpl.c:503-506 */
zlp_write(lp, fp, format, format_options, prog_text);  /* zimpl.c:517     */
```

with `title = "This file was automatically generated by Zimpl"`
(`zimpl.c:72`). `prog_tostr` (`prog.c:190-245`) emits `"* "` + title, then the
**text of every statement in the program**, hard-wrapped at 128 characters with
`"* "` re-emitted at each wrap, then a final newline. So the MPS carries the
whole model source as comments -- but only the *statements*: the loader discards
comment text and blank lines before a statement is ever recorded
(`load.c:262-280`), which is why no `#` comment ever appears in the output.

* `format_options` is `""` -- the empty string, not NULL. It is only ever set
  non-empty by `-t q...` (`zimpl.c:194`, `:301`), and `mps_write` ignores it
  entirely.
* `zlp_write` calls **`lps_scale(lp)` before `lps_write`** (`zlpglue.c:116-117`).
  `lps_scale` *mutates* the model: it sets `con->scale` and multiplies `rhs` and
  `lhs` through by it for every constraint flagged `LP_FLAG_CON_SCALE`
  (`ratlpstore.c:2118-2155`). This is why the order of steps 4 and 5 is not
  interchangeable.
* `lps_write` dispatches `LP_FORM_MPS` to `mps_write(lp, fp, text)`
  (`ratlpstore.c:1877-1879`).
* `mps_write` writes the header text verbatim if non-NULL, then
  `NAME          %8.8s` of `lp->name` (`ratmpswrite.c:181-184`), then `ROWS`
  with a hardcoded `N  OBJECTIV` row (`:185-187`).

  **`lp->name` is `argv[optind]` exactly as typed** -- it is passed to
  `xlp_alloc` (`zimpl.c:378`) and straight on to `lps_alloc`
  (`xlpglue.c:85-95`). Truncated to 8 characters. The pf002 goldens read
  `NAME            Pf.zpl` and `NAME          10058.zp`; an absolute path would
  produce different bytes. **The working directory and the spelling of the entry
  filename are part of the input.**

**5. The translation table.** `Pf.tbl` (`zimpl.c:370`), written for every format
except `LP_FORM_HUM` (`zimpl.c:529`) -- see S9 -- via `zlp_transtable`, which
hardcodes the head string:

```c
lps_transtable(lp, fp, format, "zimpl");     /* zlpglue.c:133 */
```

`lps_transtable` (`ratlpstore.c:2049-2108`) emits one tab-separated line per
variable, per constraint, and one for the objective name if set:

```
zimpl \t v %7d \t %-*s \t "%s" [\t %.16e]
zimpl \t c %7d \t %-*s \t "%s" \t %.16e
zimpl \t o %7d \t %-*s \t "%s"
```

The `%-*s` width is `namelen - 1`, where `namelen` is the *smaller* of
`lps_getnamesize(lp, format)` and one past the longest original variable name
(`:2056-2070`). Fixed variables carry their value, constraints carry
`con->scale` -- which is the value `lps_scale` just wrote, hence "after the LP
file, so the scaling has been done" (`zimpl.c:526-528`).

**Name length.** `-l` is absent, so `name_length` is `0` (`zimpl.c:198`) and
`zlp_setnamelen(lp, 0)` -> `lp->name_len = 0` (`zlpglue.c:66-73`,
`ratlpstore.c:1790-1795`). Since `0 < MIN_NAME_LEN` (8), `lps_getnamesize`
returns `1 + MPS_NAME_LEN` = **9** for MPS (`ratlpstore.c:1834-1836`, constants
at `:54-58`). `lps_makename` (`:1981`) then copies a name that fits, or smashes
illegal characters to `_` and appends `@<hex var number>` when it does not
(`:2007-2045`) -- which is exactly the `PATH_L@0` / `sub000@6` form the RMP's
`.tbl` parser already expects (`pf_RmpService_Solver_Manager.cpp:235,257`).

**`-n cf` is applied at parse time, not write time**, so it must be set before
`prog_execute`. See S8.

---

## 6. S5 -- determinism

Confirmed at source and by measurement.

* **RNG seed.** `13021967UL`, `zimpl.c:199` for the CLI and `zimpllib.c:298`
  for the library, both overridable by `-s`. It is a local in both cases,
  re-applied through `rand_init` on every call (`zimpl.c:384`,
  `zimpllib.c:382`), so it does not drift between compiles.
* **No time, no environment, no build stamps.** `git grep` over `src/zimpl`
  finds **zero** occurrences of `time(`, `clock(`, `getenv`, `__DATE__` or
  `__TIME__`. The only version string that reaches a file is the banner, which
  goes to *stdout*, never into the MPS or the tbl (`zimpllib.c:75-98`). MPS and
  tbl content is timestamp-free by construction.
* **Verbosity does not touch the files.** Every `verbose`-gated statement writes
  to `stdout` or `stderr` (`zimpl.c:425,434,457,478,535,553`;
  `load.c:259`; `iread.c:737`; `gmpmisc.c:270`). The *library* default is
  `VERB_QUIET` (`zimpllib.c:70`); `main()` raises it to `VERB_NORMAL`
  (`zimpl.c:208`). A bridge that never touches `verbose` is silent, which is
  what a service wants.
* **One residual static that reaches stderr**, for completeness: `write_vars`
  keeps `static bool first` to warn once per *process* about an inverted
  objective (`ratmpswrite.c:88,125-134`). Second and later maximization models
  in the same process will not repeat the warning. Nothing in a file changes.
* **Measured.** Each of the three parity cases was run twice through the CLI and
  compared with `diff`: byte-identical. Independently, the goldens generated in
  a scratch directory are byte-identical to the files the live pf002 service run
  produced.

---

## 7. S6 -- global state inventory (the one-compile-at-a-time rule)

Every mutable file-scope datum reachable from `zpl_read_with_args`. This is the
evidence for ZD7: Zimpl is a **process-global singleton**, and the bridge must
serialize compiles.

| State | Where | Reset by | Note |
|---|---|---|---|
| `jmp_buf zpl_read_env`, `bool is_longjmp_ok` | `zimpllib.c:72-73` | set/cleared per call | **The reason two concurrent compiles cannot work.** A second entry overwrites the first's jump target. |
| `int verbose` | `zimpllib.c:70` | **never** | Global, non-static, referenced by 7 archive members. `-v` changes it for the life of the process. |
| `cform`, `count`, `cname`, `cpfix`, `clen` | `conname.c:51-55` | **never by `*_exit`** | `-n` sets `cform` permanently. `count` is only reset in `CON_FORM_NAME` mode (`conname.c:90-95`), so in `CON_FORM_MAKE` the `c1,c2,...` numbering **continues across compiles**. `cname` survives a failed compile -- see S2. |
| String store `store_anchor`, `store_size` | `strstore2.c:53-54` | `str_exit` (`:135`) | clean |
| Metaio `strg_file_root` | `metaio.c:89` | `mio_exit` (`:476`) | the VFS list; see S7 |
| Block memory `blk_anchor[]`, `first_free[]`, counters | `blkmem.c:58-61` | `blk_init` (anchors), not `blk_exit` | sound only because `blk_init` clears |
| Element store `store_anchor/free/count` | `elem.c:69-71` | `elem_exit` (`:155-157`) | clean |
| Number store + the four `numb_const_*` | `numbgmp.c:74-83` | `numb_exit` | clean |
| GMP pool + saved allocators | `gmpmisc.c:65-71` | `gmp_exit` restores | **process-wide GMP allocator override**; see S10 |
| Symbol table `anchor` | `symbol.c:66` | `symbol_exit` (`:129`) | clean |
| Define table `anchor` | `define.c:56` | `define_exit` | clean |
| Local frame stack `anchor` | `local.c:54` | `local_exit` -- **drops, does not free** | see S2 |
| Set vtable `set_vtab_global` | `set4.c` | `set_exit` | clean |
| `prog.c` `lp_data` | `prog.c:62` | overwritten per `prog_execute` | what `prog_get_lp()` returns |
| Internal var/con counters | `vinst.c` | `interns_exit` | clean |
| RNG `left`, `next` | `random.c:95-96` | `rand_init` | seeded per call |
| `mshell` accounting `mem_size`, `mem_maxi`, `memlist` | `mshell.c:78-80` | never | debug builds only |
| `stkchk_start`, `stkchk_maxi` | `stkchk.c:37-38` | `stkchk_init` | compiled out entirely under `NDEBUG` (`stkchk.c:26`) |
| Parser/scanner: `yydebug`, `yy_flex_debug`, and Bison/Flex globals | `zimpllib.c:67-68`; generated | set per call | the generated parser is not reentrant |
| `optind`, `optarg`, `optopt` | libc | `optind = 1` at `zimpllib.c:313` | process-global |

**Rule:** one compile at a time, per process, under a mutex the bridge owns. Not
one per thread -- `jmp_buf`, the parser, and the GMP allocator override are all
process-scoped.

---

## 8. S7 -- the input seam, and what a VFS really costs

Zimpl opens **every** input through one function, `mio_open(name, ext)`
(`metaio.c:177`). There are exactly two call sites:

| Site | What | Extension fallback |
|---|---|---|
| `load.c:256` | the entry `.zpl` and every `include` | `.zpl` |
| `iread.c:730` | every `read "file" as ...` data file | `.gz` |

`mio_open` resolves in this order (`metaio.c:191-281`):

1. **Registered string files first** -- a linear scan of `strg_file_root` for an
   **exact `strcmp` match** on the name (`:193-207`). No extension fallback, no
   search path.
2. Otherwise, a name beginning with `#` is a **command pipe**, `popen`ed on the
   rest of the string (`:212-227`). This is how `-P` works: `prog_load` prefixes
   `#` and formats the command (`load.c:247-255`).
3. Otherwise a real file. If `access(name, R_OK)` fails, the extension is
   appended and retried; if that also fails the original name is restored so the
   error message is the useful one (`:232-243`).
4. `.gz` is opened through zlib (`:244-262`); gzip support is on unless the
   build defines `WITHOUT_ZLIB`, and this build has zlib (`CMakeLists.txt:128-136`).

Include paths are resolved **relative to the including file**, not to the
process CWD: `make_pathname` (`load.c:159-183`) keeps an absolute name as-is,
otherwise replaces the last path component of the *parent* file's name. Data
files named in `read` statements get no such treatment -- they are opened
exactly as written, i.e. relative to the process CWD.

### The finding

> **The VFS hook already exists upstream and is a public, exported API.**
> ```c
> void mio_add_strg_file(char const* name, char const* content, bool use_copy);
> ```
> `metaio.h:38`, implemented at `metaio.c:102-121`, and present in
> `libzimpl.a` as a defined `T` symbol. `mio_init` itself uses it, to register
> the two built-in self-test files (`metaio.c:448-449`).

So the choice is not "write a VFS hook" versus "stage to `/dev/shm`". It is
"call a function upstream already exports" versus "stage to `/dev/shm`".

**Price of the in-memory path.** Files touched in the bridge: one. Register each
input before calling `zpl_read_with_args`, under these rules, all of which are
read off the source rather than hoped for:

* Register **before** the call. `mio_init` (`zimpllib.c:234`, `:386`) only
  *prepends* its two self-test entries; it does not clear the list.
* `mio_exit` at the end of every compile frees the whole list, including your
  entries (`metaio.c:452-477`), so **registration is per compile** and must be
  repeated. On a failed compile it still runs (S2), so the list never carries
  over.
* With `use_copy == false`, Zimpl keeps your pointer and never frees the content
  (`metaio.c:111,467`); the buffer must outlive the compile. The `name` is
  always `strdup`ed and always freed.
* Names must match **exactly** what the model says. `set S := {read
  "subprobs.data" ...}` requires the name `subprobs.data`, with no directory
  prefix and no extension fallback.
* An `include` resolves through `make_pathname` first, so the registered name
  must be the *resolved* one. For a flat working set -- which is what
  `setupRmp` writes -- the parent is `Pf.zpl` with no directory component, so
  `strrchr(target, '/')` returns NULL and the name passes through unchanged
  (`load.c:177-178`). Registering `Sub_01.zpl` works. A model that includes
  `sub/Sub_01.zpl` would need that exact string.

Risk: low, and *bounded and testable*. It is a documented upstream entry point,
not a patch; the failure mode of a mismatched name is a clean "file not found"
error, not corruption; and the parity harness in
`tests/fixtures/zimpl_parity` compares the result against CLI goldens produced
from real files, so a VFS that silently served different bytes could not pass.

**Price of `/dev/shm` staging.** Also low, and genuinely simpler: write the same
files the service writes today, into a per-compile directory under `/dev/shm`,
`chdir` there, compile, delete. It needs no new Zimpl knowledge at all and it
keeps the working-directory semantics that the MPS `NAME` field depends on
(S4). Its costs are a `chdir` -- which is **process-global state, and therefore
another reason compiles must be serialized** -- plus real syscalls, plus cleanup
on every error path, plus a tmpfs dependency in the deployment.

### Recommendation

**Stage to `/dev/shm` for the first bridge; adopt `mio_add_strg_file` as a
follow-up, behind the same parity harness.**

The reasoning, honestly stated: the in-memory path is *better* -- fewer moving
parts at runtime, no cleanup obligations, no tmpfs assumption -- and it is
cheap. But this pass's job is to make the in-process compile prove itself
byte-identical to the CLI, and staging real files is the change that keeps
*everything except the process boundary* identical while that is being proven.
Doing both at once means a parity failure has two candidate causes. Once the
bridge is green on staged files, switching the seam to `mio_add_strg_file` is a
small, independently verifiable step against goldens that are already trusted --
and at that point the `chdir` can go too, except that the `NAME` field still
derives from the entry filename string, which the bridge controls directly.

If the implementer disagrees and wants the in-memory seam from the start, that
is a defensible call: the API is public, the semantics are pinned above, and the
harness will catch a mistake. What is *not* defensible is inventing a hook when
upstream exports one.

---

## 9. S8 -- what `-n cf` actually does

`conname_format(CON_FORM_FULL)` is the **complete** effect. In `main()`:

```c
case 'f' :
   conname_format(CON_FORM_FULL);     /* zimpl.c:258-260 */
   break;
```

and in the library, the same single call (`zimpllib.c:346-348`). The function is
a one-line assignment to a file-scope static, and nothing else:

```c
void conname_format(ConNameForm format) { cform = format; }   /* conname.c:57-60 */
```

No other state is touched -- not `count`, not `cname`, not the LP. The effect
appears later, in `conname_get` (`conname.c:108-148`), which for `CON_FORM_FULL`
composes `"<prefix>_;<local index tuple>"` from `local_tostrall()` instead of
`"<prefix>_<count>"`, growing the buffer if needed. That is the form the RMP's
`.tbl` parser depends on -- `sub000_005_;1;1001;` in the worked example at
`pf_RmpService_Solver_Manager.cpp:235`.

Two consequences: the flag must be set **before** `prog_execute`, because that is
when constraints are instantiated; and because `cform` is never reset (S6), a
bridge that compiles an RMP with `-n cf` and then a subproblem *without* it in
the same process would silently give the subproblem full names too. **The bridge
must set `conname_format` explicitly on every compile, not only when it wants to
change it.** The CLI is immune to this only because it is a fresh process each
time -- exactly the kind of guarantee that going in-process gives up.

---

## 10. S9 -- when the `.tbl` is written

Unconditionally, for every format except human-readable:

```c
if (format != LP_FORM_HUM)      /* zimpl.c:529 */
{
   ...
   zlp_transtable(lp, fp, format);   /* zimpl.c:546 */
}
```

So with `-t mps` the `.tbl` is **always** written -- not only when names were
shortened, and not conditional on `-l`, on `-n`, or on anything about the model.
An empty model still produces a file. The only in-source rationale is the
comment at `zimpl.c:526-528`: it is not needed for HUM, and it must come after
the instance file so that `lps_scale` has run.

This matters because `setupRmp` treats a missing `Pf.tbl` as a hard compile
failure (`pf_RmpService_Solver_Manager.cpp`, the `fileExists(m_TblFileName)`
check): the CLI's guarantee is unconditional, so the bridge's must be too.

---

## 11. S10 -- `with_management`

It is **not** mshell accounting. The flag is passed straight through
`numb_init(with_management)` (`zimpllib.c:231`, `:383`) to
`gmp_init(verbose >= VERB_VERBOSE, with_management)` (`numbgmp.c:126`), and
there it does exactly one thing (`gmpmisc.c:255-273`):

```c
if (with_management)
{
   gmp_with_management = true;
   mp_get_memory_functions(&gmp_old_alloc, &gmp_old_realloc, &gmp_old_free);
   mp_set_memory_functions(gmp_alloc, gmp_realloc, gmp_free);
}
```

`true` redirects **GMP's process-global allocator** to Zimpl's fixed-size pool:
allocations up to `POOL_ELEM_SIZE` come from a pool, larger ones fall through to
`malloc` (`gmpmisc.c:201-207`). It is a speed optimization for the millions of
short-lived `mpq_t` values a model instantiation creates. `gmp_exit` restores the
previous functions (`gmpmisc.c:283-286`), and it runs on both the success and
the failure path (S2).

* **The CLI passes `true`** -- `numb_init(true)` at `zimpl.c:385`.
* **SCIP passes `FALSE`** -- `zpl_read(filename, FALSE, (void*)readerdata)` and
  `zpl_read_with_args(argv, argc, FALSE, (void*)readerdata)`, in
  `scip/src/scip/reader_zpl.c` (fetched from `scipopt/scip@master`; SCIP is not
  vendored on this machine, so this is upstream evidence rather than a local
  file:line).

SCIP is right, and the bridge should follow it. `mp_set_memory_functions` is
process-global and GMP's own documentation forbids changing it while GMP objects
exist. In a PlasticFog service the risk is concrete: anything else in the
process that holds live GMP objects across a compile would have them allocated
by one allocator and freed by another. **Recommend `with_management = false`**,
and treat the lost pool as what it is -- a throughput optimization for a
compile that already takes single-digit milliseconds on pf002.

---

## 12. Decision table for Prompt Z1

### D1. Bridge object list -- from Q1/Q2/Q3

Link `libzimpl-pic.a`, and compile these vendor sources into the bridge target
(they are not in the archive):

```
xlpglue.c  zlpglue.c  ratlpstore.c  ratmpswrite.c  ratpresolve.c
```

Add `ratlpfwrite.c`, `ratmstwrite.c`, `ratopbwrite.c`, `ratordwrite.c`,
`ratqbowrite.c` only if formats beyond MPS are ever wanted; `lps_write` will
reference them only for the formats it dispatches. **Do not compile `zimpl.c`**
-- it defines `main`.

Rationale: the product needs a byte-identical `.mps` and `.tbl`, and the code
that produces them is not in the library. Rewriting `mps_write` is not on the
table; compiling the vendor's copy is what parity means. These files stay
upstream-headered (rule R2) and unpatched.

### D2. Error handling contract -- from S2

`zpl_exit` terminates the process unless a `setjmp` from `zpl_read*` is live.
Two options, and the second is recommended:

| | Approach | Consequence |
|---|---|---|
| A | Call `zpl_read_with_args` | Errors are caught (returns `false`). But the `Prog*` is unreachable, so the MPS comment header cannot be reproduced -> **byte-identical output is impossible**. Also frees the `Lps` (S3). |
| B | **Replicate `main()`'s flow and supply the bridge's own `zpl_exit`** | Byte-identical output *and* a caught error path. |

Option B works because `zimpllib.c.o` can be kept out of the link entirely. It
is pulled from the archive only by a reference to a symbol it defines, and the
rest of the archive needs just three: `zpl_exit` (9 members), `zpl_var_print`
(1: `entry.c.o`), and `verbose` (7 members). Define those three in the bridge --
`zpl_exit` doing `longjmp` into the bridge's own `jmp_buf`, `zpl_var_print` a
transcription of `zimpllib.c:129-159` -- plus `zpl_add_parameter` if `-D` is
ever needed, and `zimpllib.c.o` is never linked. **No vendor patch, full control
of the error path.** Verify with `nm` that the final binary contains no
`zpl_read_with_args`.

Whichever is chosen: link the `NDEBUG` (Release) build, or reset the `conname`
statics between compiles, because a failed compile leaves `cname` non-NULL and
the next one asserts (S2).

### D3. Ownership contract -- from S3

Under option B the bridge owns the `Lps` outright: it calls `xlp_alloc`, and it
calls `xlp_free` after the files are written, mirroring `zimpl.c:378` and
`zimpl.c:571`. There is no ambiguity to manage and no `user_data` needed. Under
option A, harvest during the `xlp_*` callbacks or lose it.

### D4. Replication checklist -- from S4/S5

In order, for `zimpl <entry> -t mps -n cf`:

1. `conname_format(CON_FORM_FULL)` **explicitly, every compile** (S8). For the
   subproblem case, `conname_format(CON_FORM_NAME)` -- the default is only a
   default once per process.
2. `verbose = VERB_QUIET` (0) so nothing reaches stdout.
3. `lp = xlp_alloc(entry, false, NULL)` with `entry` spelled **exactly** as the
   CLI would receive it -- the MPS `NAME` field is its first 8 characters.
4. `zlp_setnamelen(lp, 0)`.
5. `blk_init(); str_init(); rand_init(13021967UL); numb_init(false);`
   `elem_init(); set_init(); mio_init(); interns_init(); local_init();`
   (`numb_init(false)` per D6.)
6. `set_pseudo_new()` + `symbol_new(SYMBOL_NAME_INTERNAL, SYM_VAR, set, 100,
   ENTRY_NULL)` + `set_free(set)` -- `zimpl.c:394-396`.
7. `prog = prog_new(); prog_load(prog, NULL, entry);` then reject
   `prog_is_empty`.
8. `prog_execute(prog, lp)`.
9. `prog_text = prog_tostr(prog, "* ", "This file was automatically generated by
   Zimpl", 128)` -- the title string is exact and must not be reworded.
10. `zlp_write(lp, fp, LP_FORM_MPS, "", prog_text)` -- note `""`, not NULL, and
    note that this scales the model.
11. **Then** `zlp_transtable(lp, fp_tbl, LP_FORM_MPS)`, which supplies the head
    string `"zimpl"` itself. Never before step 10.
12. `free(prog_text); prog_free(prog); xlp_free(lp);` then the nine `*_exit`
    calls in `zimpl.c:569-579` order.

Determinism needs nothing extra: seed `13021967UL`, no clock, no environment,
no build stamps (S5).

### D5. Staging choice -- from S7

`/dev/shm` per-compile directory + `chdir` for the first implementation;
`mio_add_strg_file` as a follow-up once parity is green, with the reasoning in
S7. Either way the compile is serialized under the bridge's mutex, because
`chdir`, `jmp_buf`, the parser, and the GMP allocator are all process-global
(S6).

### D6. `with_management` -- from S10

`false`. Follow SCIP. Do not redirect GMP's process-global allocator inside a
service that has other tenants.

### D7. Concurrency

One compile at a time per process, enforced by the bridge. Not per thread. The
inventory in S6 is the argument.

---

## 13. Acceptance

`tests/tools/zimpl_parity.sh` runs the bridge against the goldens in
`tests/fixtures/zimpl_parity` -- pf002 RMP (`-t mps -n cf`), one pf002
subproblem (`-t mps`), and a syntax error (exit status and stderr). The goldens
were produced by the CLI from inputs captured out of a live, passing pf002 run
and verified byte-identical to what that run itself produced. The harness passes
today against the CLI; Prompt Z1 is done when it passes with
`--backend <the bridge>`.
