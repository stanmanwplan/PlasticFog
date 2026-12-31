# Vendor patch: DIP batch pricing hook

A tracked, minimal, upstream-shaped patch against the vendored COIN-OR DIP
sources. It adds one optional virtual to `DecompApp` and the two call sites in
`DecompAlgo` that use it. It is **not** committed to any vendor git history:
this directory is the record, and `apply.sh` is how it is put back.

The patch changes DIP 0.95.1 and is distributed under DIP's license, the Eclipse
Public License 1.0. `LICENSES/EPL-1.0.txt` at the root holds its text.

Copyright (C) 2002-2019, Lehigh University, Matthew Galati, Ted Ralphs

The design rationale, the confirmation of every fact it rests on with file:line
citations, and the decision record for the alternative that was rejected are in
[`docs/design/dip_batch_pricing_memo.md`](../../docs/design/dip_batch_pricing_memo.md).

---

## What it does

DIP prices each block of a decomposition by calling
`DecompApp::solveRelaxed(whichBlock, ...)` once per block. For an application
whose subproblems are solved remotely, that serialises one network round trip
per block inside every pricing round.

The patch adds a **pre-hook**:

```cpp
virtual DecompSolverStatus DecompApp::solveRelaxedAll(
   const double*                 redCostX,
   const double*                 origCost,
   const std::vector<int>&       blocks,
   std::map<int, DecompVarList>& varsPerBlock,
   std::set<int>&                blocksAnswered);
```

`DecompAlgo` calls it **once**, on a single thread, at the top of the
all-blocks pricing branch, before any per-block work for that round starts. An
application can then dispatch every block's request together and let the remote
solves overlap. Blocks the application answers are spliced into the existing
per-block path exactly where `m_app->solveRelaxed`'s result would have gone;
blocks it does not answer fall through to the ordinary call and, failing that,
to DIP's built-in CBC pricing.

The default implementation answers nothing, so **an application that does not
override it is unaffected in every respect**. That invariant is proven, not
asserted: with the patch installed and no application-side change, pf001 and
pf002 reproduce 4.75 and 5.33 exactly.

The hook is independent of OpenMP. It is not built with `-fopenmp` here and
needs no thread support: the three `DecompAlgo` members it uses are written
before the subproblem loop exists, read-only inside it, and cleared once it has
joined.

---

## Version and hashes

| | |
|---|---|
| Project | COIN-OR DIP (Decomp) |
| Version | `0.95.1` (`AC_INIT([Dip],[0.95.1])` in `Dip/configure.ac`) |
| Library soname | `libDecomp.so.1.7.1` |
| Source root | `~/dev/vendor/coin-or/Dip` |
| Patched files | `Dip/src/DecompApp.h`, `Dip/src/DecompAlgo.h`, `Dip/src/DecompAlgo.cpp` |
| Hunks | 6 |

SHA-256 of each patched file, before and after. These pin the exact revision the
patch was written against far more tightly than a version string does; `apply.sh`
checks the "before" column and refuses if it does not match.

| File | Pristine | Patched |
|---|---|---|
| `Dip/src/DecompApp.h` | `cd4df415fefd8174325aa48f02a8cb42a4c3388724fb4c5d54930fc0713883ab` | `b74e2702a60b1c22aee5cee85f8c84ac7551d78612bae2b5480d70d832e6310a` |
| `Dip/src/DecompAlgo.h` | `3ea7aac1b2659a82e41bc308e06bce44da9631c09ec1a5e140ea11cbb921ec60` | `07b6b79c5bf1942c4eca2da4f7b515d382d4ff32b30786b92f4fb9c78da5407f` |
| `Dip/src/DecompAlgo.cpp` | `6b13d3b7a2f727a456fc387f59fd3b3d1532cbe1e703e422df55924ae229ca60` | `3a2f6323872d12b21962a751da102ea7b18633ab515fecca16219705998ad068` |

---

## Applying

```bash
vendor_patches/dip/apply.sh                       # default source root
vendor_patches/dip/apply.sh /path/to/Dip          # explicit source root
vendor_patches/dip/apply.sh --check               # report state, change nothing
vendor_patches/dip/apply.sh --reverse             # take it back out
```

`apply.sh` is idempotent: run twice and the second run reports "already
applied" and exits 0 without touching anything. It refuses to apply to sources
whose hashes match neither the pristine nor the patched column above, because
that means the patch was written against a different revision.

Applying by hand is `patch -p1 < 0001-batch-pricing-hook.patch` from the DIP
source root (`~/dev/vendor/coin-or/Dip`, the directory containing `Dip/src`).

---

## Rebuilding

Build into a **parallel prefix**. Never into the pristine one -- the point of
the parallel prefix is that a bad patch can never cost you a working install.

```bash
BATCH_PREFIX=$HOME/dev/vendor/install/coin-dip-batch
PRISTINE=$HOME/dev/vendor/install/coin-or

mkdir -p ~/dev/vendor/coin-or/build-batch/Dip
cd       ~/dev/vendor/coin-or/build-batch/Dip

~/dev/vendor/coin-or/Dip/Dip/configure \
  --disable-dependency-tracking --disable-option-checking \
  --prefix="$BATCH_PREFIX" \
  --with-coin-instdir="$PRISTINE"

make clean && make -j"$(nproc)" && make install
```

`--with-coin-instdir` points at the **pristine** prefix: DIP's dependencies
(CoinUtils, Osi, Clp, Cbc, Cgl, Alps, SYMPHONY) are taken from there and are
never rebuilt. Only DIP itself is built into `$BATCH_PREFIX`.

### `make clean` is not optional

The configure line carries `--disable-dependency-tracking`, so **header changes
do not trigger recompilation**. This patch changes `DecompApp.h` and
`DecompAlgo.h`, and adding a virtual function and three members changes the
vtable and object layout. An incremental `make` recompiles only
`DecompAlgo.cpp` -- 1 translation unit of 26 -- and links a library whose
objects disagree about the layout of `DecompAlgo`. The result builds and links
cleanly and then hangs at runtime with no diagnostic.

This was hit during development. Always `make clean` after applying or
reversing the patch.

### Completing the parallel prefix

A DIP-only `make install` leaves `$BATCH_PREFIX` without the sibling COIN
libraries, so anything linking against it will not find `libCbc`, `libAlps`,
`libOsiSym` and the rest. Fill the gaps with **file-level** symlinks into the
pristine prefix:

```bash
cd "$PRISTINE"
find . \( -type f -o -type l \) -printf '%P\n' | while IFS= read -r rel; do
  [ -e "$BATCH_PREFIX/$rel" ] || [ -L "$BATCH_PREFIX/$rel" ] && continue
  mkdir -p "$BATCH_PREFIX/$(dirname "$rel")"
  ln -s "$PRISTINE/$rel" "$BATCH_PREFIX/$rel"
done
```

File-level, never directory-level. A symlinked *directory* would let a later
`make install` write straight through into the pristine prefix, which is the
one thing this arrangement exists to prevent.

### Building PlasticFog against it

```bash
export COIN_OR_INSTALL_DIR="$BATCH_PREFIX"
cmake -S . -B build-batch -G Ninja -DCMAKE_BUILD_TYPE=Debug \
      -DOpenDDS_DIR="$OPENDDS_INSTALL_DIR/share/cmake/OpenDDS"
cmake --build build-batch -j"$(nproc)"
```

**Then fix the library search path, or the run is a lie.** The service binaries
carry `RUNPATH`, not `RPATH`, and the loader consults `LD_LIBRARY_PATH` *before*
`RUNPATH`. This machine exports
`LD_LIBRARY_PATH=$HOME/dev/vendor/install/coin-or/lib`, so without a prepend a
`build-batch` binary silently loads the **pristine** `libDecomp` and the patch
appears to do nothing at all:

```bash
export LD_LIBRARY_PATH="$BATCH_PREFIX/lib:$LD_LIBRARY_PATH"
ldd build-batch/pf_RmpService | grep libDecomp     # must show coin-dip-batch
```

Verify with `ldd`. Do not assume.

The e2e harness stages binaries from `PF_BUILD_DIR` (default `build/`), so:

```bash
PF_BUILD_DIR=$PWD/build-batch tests/e2e/run_scenario.sh --scenario pf002 \
  --domain 250 --inforepo-port 12350
```

---

## Promoting the parallel prefix (for the human)

Nothing in this pass touches the pristine install. Promotion is a deliberate,
reversible act:

1. **Verify** the parallel prefix is the one you mean to promote:
   `sha256sum $BATCH_PREFIX/lib/libDecomp.so.1.7.1` against the report.
2. **Back up** the pristine library, keeping the real file rather than a link:
   ```bash
   cp -a $PRISTINE/lib/libDecomp.so.1.7.1 \
         $PRISTINE/lib/libDecomp.so.1.7.1.pre-batch-hook
   ```
3. **Install the patched library and the three headers**:
   ```bash
   cp -a $BATCH_PREFIX/lib/libDecomp.so.1.7.1 $PRISTINE/lib/
   cp -a $BATCH_PREFIX/include/coin/DecompApp.h \
         $BATCH_PREFIX/include/coin/DecompAlgo.h $PRISTINE/include/coin/
   ```
   The `libDecomp.so` and `libDecomp.so.1` symlinks already point at
   `libDecomp.so.1.7.1` and need no change.
4. **Rebuild every consumer.** The vtable changed, so anything deriving from
   `DecompApp` must be recompiled, not just relinked. For PlasticFog that is a
   full `cmake --build build --clean-first`.
5. **Re-run the regression pair** against the promoted prefix: pf001 must give
   4.75, pf002 must give 5.33, and the participation assertion must be green in
   both.

To roll back, restore `libDecomp.so.1.7.1.pre-batch-hook`, restore the two
headers from `Dip/src/*.orig` (or run `apply.sh --reverse` and rebuild), and
rebuild the consumers.

---

## Upstreaming

The patch is written to read correctly to a DIP maintainer: one new optional
virtual with a full contract comment, a single call site, a single splice, no
change to the acceptance math, and no new build dependency. The "Upstream note"
section of the pass report is the summary intended to open that conversation.
