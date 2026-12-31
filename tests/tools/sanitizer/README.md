# The sanitizer tools

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

This directory answers a different question from `tests/tools/proof/`: not
"did this change alter what the system decides?" but **"what do AddressSanitizer,
UBSan, LeakSanitizer and ThreadSanitizer see, and did this change remove the
signature it is meant to remove without adding one?"**

These tools are kept here, one copy each, with no machine path inside any
of them. A sanitizer GREEN is a `classify.sh` table: the row the correction
targets is gone, and no row appears that the signature table (`rows.py`)
does not have.

---

## The tools

| tool | what it does |
|---|---|
| `asan_run.sh <cmd...>` | run one command under the ASan+UBSan+LSan recipe of record |
| `tsan_run.sh <cmd...>` | run one command under the TSan recipe of record |
| `classify.sh [--first <md>] <dir-or-file>...` | every report in the given streams, as the signature table; exits 0 |
| `classify.py` | the parser: one report -> (kind, top frame in this tree) |
| `collect_streams.sh <capture_dir> <out_dir>` | THE WORKDIR RULE in one command: copy every retained workdir's streams out, then delete the workdirs (below) |
| `rows.py` | the row map: (kind, frame, stack) -> the table's row id |

The trees are the presets' own: `cmake --preset ubuntu-asan` builds
`build-asan/`, `cmake --preset ubuntu-tsan` builds `build-tsan/` (both
`.gitignore`d). Build them with `cmake --build build-asan -j5` and check the
instrumentation is really there: `nm -D build-asan/pf_RmpService | grep -c
__asan_init` is 1, and `__tsan_init` in `build-tsan/` is 1.
`build-tsan/` links a TSan-instrumented HiGHS from its own prefix (the recipe is
under "The instrumented HiGHS" below). The `ubuntu-tsan`
preset names it -- `HIGHS_LIBRARY` is
`$env{HIGHS_TSAN_INSTALL_DIR}/lib/libhighs.a` -- so configure with the variable
set (`HIGHS_TSAN_INSTALL_DIR=$HOME/dev/vendor/install/highs-tsan cmake --preset
ubuntu-tsan`, or exported by the env script); unset, the configure stops with
a sentence naming it rather than linking the ordinary archive.
Sanitizer runs use the shipped default, Debug_Output 0 (PF_DEBUG_OUTPUT OFF).

---

## The recipe of record

Every option goes on the command's own line, through the wrappers; **nothing is
exported.** A sanitizer option left in the shell leaks into every later
ordinary run and the ordinary proof set would then measure something else.

| setting | why |
|---|---|
| `env -u LD_PRELOAD` | the ordinary shell preloads cuOpt's `libcudart`; a sanitizer runtime must be the first DSO loaded. Side effect: the cuOpt binding is refused, so the tests that need it report Skipped under either sanitizer (`pf_MonolithOracleCuopt`, labeled `cuopt`, among them) -- an artifact of the recipe, not a fault. |
| `LD_PRELOAD=<the venv's libcudart.so.13>` kept (in place of `env -u LD_PRELOAD`) and `:protect_shadow_gap=0` appended to `ASAN_OPTIONS` -- the real-cuOpt lanes only | the variant that runs a real-cuOpt lane under ASan (`tests/e2e/run_cuopt_lane.sh <lane> --keep` with `PF_BUILD_DIR` at `build-asan`): the preload survives the sanitizer runtime, and the device is visible only because ASan leaves its shadow gap unprotected for the process, where the CUDA driver maps memory -- with the gap protected the probe answers `no_gpu`. The cost: an access into the shadow gap is no longer trapped. `cuopt-smoke` and `pfe006-farm-cuopt` pass under it, their reports mapping to K04, K05 and V02. |
| `ASAN_OPTIONS=detect_leaks=1:halt_on_error=0:abort_on_error=0:detect_stack_use_after_return=1:malloc_context_size=96` | keep going after a report, record leaks, deep allocation stacks |
| `:verify_asan_link_order=0` | the runners launch services under `stdbuf`, whose preload precedes libasan |
| `UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=0` | a UBSan line with its stack, and keep going |
| `LSAN_OPTIONS=suppressions=$PF_REPO_ROOT/lsan.supp:print_suppressions=1` | the two tracked DIP suppressions, and a count of what they hid |
| `TSAN_OPTIONS=halt_on_error=0:exitcode=0:second_deadlock_stack=1:history_size=7:suppressions=$PF_REPO_ROOT/tsan.supp` | keep going, both stacks of a lock cycle, a long history |
| `setarch $(uname -m) -R` (TSan only) | without it TSan dies with `FATAL: ThreadSanitizer: unexpected memory mapping` |
| `PF_BUILD_DIR=$PF_REPO_ROOT/build-asan` / `build-tsan` | the runners (`run_engines.sh`, `run_nested.sh`, `run_scenario.sh`, `run_config.sh`, `run_document.sh`, ...) default to `build/`, the unsanitized tree, **whatever `ctest --test-dir` says.** It must be on the ctest line too, or pf_e2e_pf001/002, pf_StagingRedump and pf_DocumentLane run unsanitized binaries. |
| `PF_RUNS_KEEP=0` | The runners' prune would remove retained sanitized workdirs -- the only copy of their streams -- older than an hour beyond the newest 20. With it the prune removes nothing at all, so the workdirs are this recipe's to delete: THE WORKDIR RULE below. **Any run between a sanitized run and its classification needs it too, ordinary ones included:** `pf_DocumentLane` is labeled `integration`, not `lane`, so it runs inside `ctest -LE lane`, and `run_document.sh` prunes. One unguarded `ctest -LE lane` loses the retained workdirs. Copying each run's `*.err`/`*.out` aside as soon as it ends is the safer habit. |

`PF_REPO_ROOT` defaults to the checkout the wrapper is in.

---

## Producing the streams

A sanitizer writes to the process's stderr, so the reports live in each
service's `<workdir>/*.err` (and, for a report raised while stdout is swapped,
`*.out`). **A run that deletes its workdir deletes its reports.**

Under ASan a service takes longer to become ready. The readiness window is the
key `pf.hosting.ready_timeout_s`, default 1,200 s
(`docs/configuration/transport_and_hosting.md`).

```bash
# the fast suite (the ctest log carries the unit binaries' reports)
tests/tools/sanitizer/asan_run.sh ctest --test-dir build-asan -LE lane -V > asan_fast.log 2>&1

# the 22 engine lanes and the two scenarios, workdirs kept (capture_all.sh --retain)
timeout 7200 tests/tools/sanitizer/asan_run.sh tests/tools/proof/capture_all.sh --retain <out>
#   each lane's workdir is <out>/<lane>/workdir.txt; pfe-mixed also leaves a
#   second workdir, <stamp>-pfe-mixed-defaults, beside it.
#   --retain also passes --keep to capture_scenario.sh, which passes it to
#   run_scenario.sh, so pf001 and pf002 are kept by the sweep itself and their
#   workdirs are <out>/pf001/workdir.txt and <out>/pf002/workdir.txt.

# one scenario on its own
tests/tools/sanitizer/asan_run.sh tests/e2e/run_scenario.sh --scenario pf001 --keep

# a nested lane: its tests/tools/lanes.txt command plus --keep
tests/tools/sanitizer/tsan_run.sh tests/e2e/run_nested.sh --keep

# a ladder row: its --outdir keeps the workdir
tests/tools/sanitizer/tsan_run.sh tests/tools/bhs/run_config.sh d2-dw-leaf-symphony --cap 300 --outdir <dir>
```

One lane at a time, always: every lane stands up a DDS constellation on a constant
domain. Under a sanitizer each lane gets `timeout 1800`.

### THE WORKDIR RULE

A retained run -- `capture_all.sh --retain`, `capture_lane.sh --retain`,
`capture_scenario.sh --keep`, a runner's `--keep`, a ladder row's `--outdir` --
leaves its workdir under `tests/e2e/.runs`, **about 1.4 GB each**: every
service's staged binary copy rides along with the streams. Nothing removes it:
`PF_RUNS_KEEP=0`, which this recipe requires, **disables** the runners' prune
(`pf_lib_prune_runs` in `tests/e2e/lib.sh`: "0 disables the prune"), and even
the default prune runs only when a runner creates a new workdir, keeps the
newest 20, and never removes one younger than 60 minutes or holding a `KEEP`
file. A sanitized proof set has stopped on ENOSPC with 78 retained workdirs behind
it. So:

1. copy the streams the report needs (`*.err`, `*.out`, `summary.txt`,
   `document.log`; the capture's own extraction -- `verdict_lines.txt`,
   `d7_*.txt` -- stays in the capture directory) under the run's own `/tmp`
   directory;
2. then delete the retained workdirs -- never before step 1;
3. never leave a retained workdir behind at the end of a step.

For a capture directory that is one command:

```bash
tests/tools/sanitizer/collect_streams.sh <capture_dir> <out_dir>
#   <out_dir>/<lane>/ gets each lane's streams (pfe-mixed's second workdir goes to
#   <out_dir>/pfe-mixed-defaults/); one line per lane; the workdirs are removed.
tests/tools/sanitizer/classify.sh <out_dir>
```

For a single `--keep` run, write its workdir's path (the runner's `workdir
retained:` line) to `<dir>/<name>/workdir.txt` and hand `<dir>` to the same
script. It removes only a `<stamp>-<name>` directory directly under a
`tests/e2e/.runs`, and only after its copy succeeded.

---

## Reading them

```bash
tests/tools/sanitizer/classify.sh <workdir> <workdir> asan_fast.log ...
```

prints one line per signature row, sorted by row id. On the fast suite's log
alone (`classify.sh asan_fast.log`) at this release, its first line and its last:

```
K04  C0-007  ASan  UBSan load of value N, which is not a valid value for type 'bool'  opendds_generated/pf_MidResourceFace_Tests/MessengerC.h:1822  1  files=1  bytes=0
...
TOTAL  rows=5  reports=281
```

- **What a report is.** ASan: `ERROR: AddressSanitizer:` to its `SUMMARY:`.
  LSan: each `Direct/Indirect leak of N byte(s)` block. UBSan: one `runtime
  error:` line and its stack. TSan: `WARNING: ThreadSanitizer:` to its
  `SUMMARY:`. ctest's `NN: ` prefixes are stripped, so a `-V` log parses like
  the stream it quotes. Directories are walked for `*.err`, `*.log`, `*.out`,
  `*.txt`.
- **Where a report is.** The top frame in this tree, skipping `build-asan/`,
  `build-tsan/` and the staged copies under `tests/e2e/.runs/`; for TSan from
  the racing stacks only, never a thread-creation stack; for a leak, from the
  allocation stack. No in-tree frame: generated code, then the first vendor
  frame.
- **The rows.** `rows.py` holds the classifier's rules in their order. `K01`-`K14`
  are the known signatures (C0-002, C0-003/AO-001, C0-007,
  C0-008, C0-004, C0-010 x3, C0-011, AF-005, AF-006, AF-015, C0-009), `N01`-`N07`
  seven more, `V01`/`V02` vendor-only.
  **A `U??` row is a signature the table does not have** -- a GREEN with one is
  a STOP until it is explained.
- **K11-K14.** AF-005 (K11), AF-006 (K12), AF-015 (K13), and
  C0-009 (K14) do not occur on any service or client stream of the sweep;
  the rules stay, so a recurrence prints under its row. K12 does occur on
  `pf_App`'s dry run with `--dump-staging`: the graph its staging plan's round
  trip reconstructs (`buildRoundTripPlan` in `pf_Submit_Flow.cpp`) is not freed,
  and LeakSanitizer reports it at the dry run's exit. The
  fast suite's `pf_MidResourceFace` (which calls
  `TheServiceParticipant->shutdown()`) and
  `pf_Graph_Tests` (its graph-map modules) tear down what they
  make. Some of the suite's tests do not, so under ASan the fast suite's
  rows are K04, K05, K12, K14 and V02, and no `U??` row:
  `pf_GraphMapRefusesARepeatedListedId` (`pf_GraphRules_Tests listed_ids`)
  leaves the graph that `reconstructGraph` rebuilds (K12), and the
  node-stop cases of `pf_MasterRules_Tests` (`caseNodeStop`) leave
  allocations whose top frame is under `tests/unit/`, which `rows.py`
  files under K14.
  docs/design/dds_teardown.md is the teardown rule.
- **K14's publish rule has two frames.** C0-009's Register
  publish blocks -- `register_instance` retained by the TRANSIENT_LOCAL
  PF_COMMANDS writer -- are K14 when the stack carries
  `pf_RegService_Commands_Listener` (the reply published from the listener)
  or `main App_Register_Service.cpp` (published from the
  service's main thread). Over the classifier corpus's 27,755 saved reports no report
  maps differently.
- **The added and relabeled rows.**
  Each new rule takes only reports the older rules leave to
  `U??`, and no rule is narrowed:

  | row | keys | ledger |
  |---|---|---|
  | `X2` (added) | a data race in `~pf_Rmp_Module` under `releaseModules` or `setupRmp` against `blockForChildService` or `onChildStatusArrived` on the DDS thread -- a race the current code does not have; expected 0, kept so a recurrence is named | X2 (AF-003, C0-005, C0-006, C0-012) |
  | `K07b` (added) | K07's heap-use-after-free on a `pf_App --command` client: the top in-tree frame `pf_Submit_Flow::runCommand`, the PF_COMMANDS writer's `create_datawriter` in the stack | C0-023's pause-client face |
  | `V03` (added) | a data race whose freeing side is `TAO_Synch_Reply_Dispatcher::~TAO_Synch_Reply_Dispatcher` -- a TAO reply dispatcher against an InfoRepo call on main (a service's `setWriter` or `setTopic`, a `--command` client's participant) | C0-024 (vendor) |
  | `N07` (relabeled) | unchanged rule; NOT-REPRODUCED: 0 against the instrumented HiGHS below | C0-022 |
  | `V01` (relabeled; label made general) | unchanged rule, not narrowed (any data race with no in-tree frame): `vendor-only data race, no in-tree frame`; its HiGHS worker-pool reports were 0 against the instrumented HiGHS, so anything it keys is some other vendor race | C0-022 |

  The remap proof: over the classifier corpus's 27,755 saved reports (`r_asan.json`,
  `r_tsan.json`) 0 reports map to a different row id; over the 167,136
  reports in the later corpora still on disk, the only differences are 27
  `U??` reports, keyed by X2, K07b and V03.
- **No K14 residue.** The OpenDDS-internal allocations under in-tree creation
  frames once named as a possible K14 residue do not exist: what read
  as one is the `Debug_Output` 1 `get_participant()` reference, so no row
  keys it.
- `--first <file.md>` also writes each row's first occurrence in full, for a
  report's appendix.

### The instrumented HiGHS

`build-tsan` links a TSan-instrumented HiGHS. HiGHS is a static archive
(`tests/tools/highs_vendor.sh`), and an uninstrumented one hides every plain
load and store inside it from TSan: only its calls through an interceptor
(`free`, a pthread call, `memcpy`) are seen, never its atomics, so its own
release/acquire hand-offs read as races (C0-022's N07 and V01). The recipe:

- **Source.** `~/dev/vendor/src/highs`, the pin `v1.15.1`
  (`04024d701f79feb8e2f18bc3df0dffc04ef05088`), the same tree the ordinary
  install is built from, unedited.
- **Configure** (build-tsan's compilers -- GCC 13 `/usr/bin/cc` and `/usr/bin/c++`,
  so one TSan runtime is in the process; the ordinary install is built with
  clang -- highs_vendor.sh's options, the ordinary build's cached options,
  and the `ubuntu-tsan` preset's flags):

  ```bash
  cmake -S ~/dev/vendor/src/highs -B /tmp/highs-tsan-build -G "Unix Makefiles" \
    -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF -DCMAKE_POSITION_INDEPENDENT_CODE=ON \
    -DBUILD_TESTING=OFF -DZLIB=OFF -DFAST_BUILD=ON -DHIGHSINT64=OFF -DHIGHS_NO_DEFAULT_THREADS=OFF \
    -DHIPO=OFF -DCUPDLP_GPU=OFF -DBUILD_CXX=ON -DBUILD_CXX_EXE=ON -DBUILD_EXAMPLES=ON \
    -DBUILD_SHARED_EXTRAS_LIB=ON -DCMAKE_C_COMPILER=/usr/bin/cc -DCMAKE_CXX_COMPILER=/usr/bin/c++ \
    "-DCMAKE_C_FLAGS=-fsanitize=thread -fno-omit-frame-pointer -g" \
    "-DCMAKE_CXX_FLAGS=-fsanitize=thread -fno-omit-frame-pointer -g" \
    "-DCMAKE_EXE_LINKER_FLAGS=-fsanitize=thread -Wl,--copy-dt-needed-entries" \
    "-DCMAKE_SHARED_LINKER_FLAGS=-fsanitize=thread -Wl,--copy-dt-needed-entries" \
    "-DCMAKE_MODULE_LINKER_FLAGS=-fsanitize=thread -Wl,--copy-dt-needed-entries" \
    -DCMAKE_INSTALL_PREFIX=$HOME/dev/vendor/install/highs-tsan
  cmake --build /tmp/highs-tsan-build -j5 && cmake --install /tmp/highs-tsan-build
  cp ~/dev/vendor/src/highs/LICENSE.txt ~/dev/vendor/install/highs-tsan/share/highs/
  ```

- **Prefix.** `~/dev/vendor/install/highs-tsan` (`lib/libhighs.a`, about 370 MB).
  The ordinary prefix `~/dev/vendor/install/highs` is untouched, and `build`,
  `build-tests` and `build-asan` keep linking it.
- **Build it with the script**: `tests/tools/highs_vendor.sh
  --tsan` runs this recipe -- the same pin, the script's options, the preset's
  flags, build-tsan's compilers -- into `$HIGHS_TSAN_INSTALL_DIR` (default
  `~/dev/vendor/install/highs-tsan`); the build tree is
  `$HIGHS_TSAN_BUILD_DIR` (default `~/dev/vendor/src/highs/build-pf-tsan`).
- **Point build-tsan at it:** the `ubuntu-tsan` preset does, through
  `HIGHS_TSAN_INSTALL_DIR`:

  ```bash
  HIGHS_TSAN_INSTALL_DIR=$HOME/dev/vendor/install/highs-tsan cmake --preset ubuntu-tsan
  cmake --build build-tsan -j5
  ```

  With the variable unset the preset's path is `/lib/libhighs.a` and
  `CMakeLists.txt` refuses it at configure time (a `HIGHS_LIBRARY` that does
  not exist is a FATAL_ERROR naming both variables). `HIGHS_LIBRARY` is
  cached, so it survives every later cmake re-run (touching `CMakeLists.txt`
  and rebuilding keeps it).
  The include directory still follows `$HIGHS_INSTALL_DIR`, the ordinary
  prefix; the two installs' headers are byte-identical (`diff -r` of the two
  `include/` trees is empty), so nothing flips at a re-run.
- **Checks.** `nm ~/dev/vendor/install/highs-tsan/lib/libhighs.a | grep -c
  __tsan_init` is not 0 (0 on the ordinary archive); `HConfig.h` says 1.15.1,
  `04024d701f`. HiGHS is static, so `ldd` names no libhighs: the record is
  `grep HIGHS_LIBRARY build-tsan/CMakeCache.txt`, and `addr2line` on a HiGHS
  function of `build-tsan/pf_SubService` names a file and line under
  `~/dev/vendor/src/highs` (`??:?` in `build/`).
- **Back to the ordinary HiGHS:**
  `cmake -B build-tsan -DHIGHS_LIBRARY=$HOME/dev/vendor/install/highs/lib/libhighs.a`
  and rebuild.
- **What it measured.** Against it, the two HiGHS unit binaries alone, the TSan
  fast suite, pfe004h and lr-remote-abort carry no N07 and no V01 (x3 where
  repeated; at HEAD's ordinary HiGHS N07 14 and V01 2-6), with the MIP's
  analytic-center task still running on a HiGHS worker thread: C0-022 is
  NOT-REPRODUCED.

Do not feed it the same log twice (a `LastTest.log` beside the `-V` log it
copies): it counts what it reads.

The baseline corpus reproduces exactly: 23 rows, 27,755 reports, every row's count,
file count and byte total equal to the baseline table.
