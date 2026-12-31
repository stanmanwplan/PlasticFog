<!-- Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0. -->

# Vendor patches: Zimpl

**There are no patches yet, and the current design does not need any.**

This directory exists for the same reason
[`vendor_patches/dip`](../dip/README.md) does: if PlasticFog ever has to modify
vendored Zimpl sources, the modification lives here as a tracked, reviewable,
reversible artifact rather than as an undocumented edit in a build tree nobody
diffs. `apply.sh` is the mechanism; today it is a no-op that says so.

The survey that establishes why no patch is needed, with `file:line` evidence
for every claim, is
[`docs/design/zimpl_inprocess_survey.md`](../../docs/design/zimpl_inprocess_survey.md).

---

## Provenance

| | |
|---|---|
| Project | Zimpl (Zuse Institute Mathematical Programming Language) |
| Upstream | `https://github.com/scipopt/zimpl` |
| Commit | `c3f9d4debe2d806ed98c6204b24744d1ab3be2f8` |
| Commit date | 2026-04-23 13:25:01 +0900 |
| Commit subject | `restore old special chars for u-umlaut` |
| Branch | `master` |
| Version | `3.8.0` (`CMakeLists.txt:4`) |
| Release tag | **none.** The newest tag upstream is `v3.7.1` (`3f1982d`); 3.8.0 is unreleased, so the pin is the commit hash. |
| Source root | `~/dev/vendor/src/zimpl-lib` |
| Install prefix | `~/dev/vendor/install/zimpl-lib` |
| Patched files | none |
| Hunks | 0 |

The pin was verified behaviourally, not just by version string: the CLI built
from this commit produces byte-identical `Pf.mps` and `Pf.tbl` to the
pre-existing reference CLI at `~/dev/vendor/install/zimpl/bin/zimpl` on the
pf002 RMP model. The source in `~/dev/vendor/src/zimpl-lib` is the code the
product is running today.

## License posture (ruling ZD5)

Zimpl is **LGPL v3** (`LICENSE:1-2`; per-file grant at `src/zimpl/zimpllib.h:9-25`,
"either version 3 of the License, or (at your option) any later version").

The consequences that shape the design:

* **Static linking is permitted, with an obligation.** LGPL v3 section 4 allows
  a Combined Work under terms of your choosing provided the recipient can
  relink it against a modified Library. For a statically linked binary that
  means shipping the object files or an equivalent relinkable form on request,
  alongside the notice and a copy of the license.
* **Not modifying Zimpl keeps that obligation at its smallest.** An unmodified
  library plus the vendored source tarball and this provenance record is a
  complete answer. That is a real reason to prefer designs that do not patch
  the vendor, and the survey found that none is needed: the bridge compiles
  upstream `xlpglue.c` / `zlpglue.c` / `ratlpstore.c` / `ratmpswrite.c`
  **unmodified**, because upstream ships them outside the library
  (`src/CMakeLists.txt:59-70`), not because they need changing.
* **Upstream files keep their upstream headers.** Any Zimpl source compiled
  into a PlasticFog target is copied or referenced verbatim, with the Thorsten
  Koch copyright and the LGPL grant intact. PlasticFog headers go on
  PlasticFog files only.
* `share/licenses/zimpl/LICENSE` is installed by the upstream build
  (`src/CMakeLists.txt:164`) and must travel with any distribution. This tree
  carries the texts in `LICENSES/LGPL-3.0-or-later.txt` and
  `LICENSES/GPL-3.0-or-later.txt`, and `THIRD_PARTY_NOTICES.md` names Zimpl's
  parts.

If a patch ever does become necessary, it changes the calculus: LGPL v3
section 2 requires modified versions to remain LGPL and to carry prominent
notices of the change and its date. That is exactly what this directory is for.

---

## Applying

```bash
vendor_patches/zimpl/apply.sh                      # default source root
vendor_patches/zimpl/apply.sh /path/to/zimpl       # explicit source root
vendor_patches/zimpl/apply.sh --check              # report state, change nothing
vendor_patches/zimpl/apply.sh --reverse            # take patches back out
```

With `patches/` empty every mode reports "no patches" and exits 0 without
touching anything. The script still validates the source root, so
`apply.sh --check` is a cheap way to confirm the tree is where you think it is.

## Adding a patch later

Follow the DIP shape, which exists because each part of it was paid for once:

1. Put the patch in `patches/` named `NNNN-short-description.patch`, `-p1`
   relative to the source root.
2. Record the SHA-256 of every touched file, pristine and patched, in this
   README, and add the same triples to the `FILES` array in `apply.sh`. State
   is then decided from hashes, not from whether `patch` happens to succeed --
   which is what makes the script idempotent and what makes a half-applied
   state a refusal rather than a guess.
3. Write the design rationale into `docs/design/`, with `file:line` citations,
   and link it from here.
4. Say what has to be rebuilt and why. For Zimpl that is straightforward: the
   library is static, so **every consumer must be relinked**, and a header
   change means recompiled, not merely relinked.
5. Add the LGPL v3 section 2 change notice to the modified file.

## Rebuilding the vendor library

```bash
cd ~/dev/vendor/src/zimpl-lib
cmake -S . -B build-lib -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_INSTALL_PREFIX=$HOME/dev/vendor/install/zimpl-lib
cmake --build build-lib -j5
cmake --install build-lib
```

Dependencies: Bison >= 2.4, Flex, GMP, zlib (optional but present here). On this
machine all four resolved from the system and nothing had to be installed.

Two things the build does that are easy to be surprised by, both documented in
the survey:

* It produces **static libraries only** -- `libzimpl.a` and the PIC variant
  `libzimpl-pic.a`. There is no shared target, and
  `CMakeLists.txt:52` forces hidden visibility as a normal variable, so a `.so`
  built from these objects would export nothing. `libzimpl-pic.a` is the
  consumption path.
* The library is the **front end only**. `xlpglue.c`, `zlpglue.c`,
  `ratlpstore.c` and the `rat*write.c` writers are compiled into the `zimpl`
  executable, not into the archive, so a consumer that needs MPS output
  compiles them itself.

## Environment (for the human)

Two lines for the machine's environment script, mirroring the COIN pattern:

```bash
export ZIMPL_LIB_INSTALL_DIR=$HOME/dev/vendor/install/zimpl-lib
export LD_LIBRARY_PATH="$ZIMPL_LIB_INSTALL_DIR/lib:$LD_LIBRARY_PATH"
```

The second line is defensive rather than required today: the install ships no
shared object, so nothing loads from it at runtime. It is written this way so
that the pattern matches `COIN_OR_INSTALL_DIR` and so it keeps working if a
future pass patches in a shared build. What the bridge actually needs at build
time is `$ZIMPL_LIB_INSTALL_DIR/include` and
`$ZIMPL_LIB_INSTALL_DIR/lib/libzimpl-pic.a`; the upstream CMake package files
under `lib/cmake/zimpl` are also installed if `find_package(zimpl)` is
preferred.

The pristine CLI at `~/dev/vendor/install/zimpl/bin/zimpl` is **not** touched by
any of this and must stay on `PATH`: the services still `exec` it, and the
parity harness uses it as the reference backend.
