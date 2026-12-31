# Installing PlasticFog from scratch

This guide takes a machine with nothing installed to one that builds this tree and passes its [fast suite](https://stanmanwplan.github.io/PlasticFog/glossary/#fast-suite), and from
there, if you want them, to the full suite with its end-to-end [lanes](https://stanmanwplan.github.io/PlasticFog/glossary/#lane), the GPU engine (cuOpt) on an NVIDIA host, the
sanitizer builds, and two hosts sharing one [constellation](https://stanmanwplan.github.io/PlasticFog/glossary/#constellation). Every command runs as an ordinary user except the lines
that begin with `sudo`.

It was proven at the release commit from its first package to the fast suite, the cuOpt section included, in a clean
Ubuntu 24.04 container on a Windows Subsystem for Linux 2 (WSL2) host: a fresh copy of Canonical's Ubuntu 24.04 base image, run as an ordinary user,
that had never held this tree or its vendors. The two outputs headed Measured on the tag are from the same container
with the tag cloned and built again ([labels on other pages](https://stanmanwplan.github.io/PlasticFog/measurements/#labels-on-other-pages)).
The optional parts were proven on two WSL2 hosts (Appendix A). Ubuntu installed directly on a machine (native Linux) is
expected to serve and is not proven.
`docs/install/INSTALL_WITH_CLAUDE_CODE.md` is a prompt that has Claude Code walk a machine through this guide, asking
before each change.

## 1. Before you start

**The operating system.** Ubuntu 24.04 (noble), in WSL2 on Windows 11 (do section 2 first on Windows) or installed
natively. 24.04.4 and 24.04.5 are proven in WSL2; a native install is not proven. Ubuntu 22.04 meets the build's floors (cmake 3.22) but is unproven;
18.04 does not serve (its cmake 3.10 is below the presets' floor of 3.21). On a 24.04 derivative the package names of
section 3 are expected to hold.

**What "installed" means.** The fast suite passes (`ctest -LE lane`, section 10.2). The full suite (section 10.3) adds
the end-to-end lanes; on a host where cuOpt cannot load -- no NVIDIA GPU, or section 11 not done -- the tests labeled
`cuopt` report `Skipped`, never `Failed`.

**Disk.** About 12.4 GB for the vendors, the repository, and its two build trees, as the clean container of Appendix A
held them after every step: the OpenDDS source tree 2.12 GB and its install 0.46 GB, COIN-OR 0.71 GB, HiGHS 0.31 GB,
Zimpl 0.06 GB, the repository 0.57 GB, `build/` 1.33 GB and `build-tests/` 6.80 GB. Optional: the cuOpt environment
2.20 GB, and the sanitizer trees of section 12 on top. On WSL2 the virtual disk grows on the Windows drive during the
install and does not shrink by itself.

**Memory and cores.** The builds below run five jobs (`-j5`); give them more on a larger machine. The second host of
Appendix A, with 15 GB of memory, built the release commit and ran the services the two-host lanes placed on it.

**Network.** The steps fetch from GitHub, from the Ubuntu archive and, for cuOpt, from NVIDIA's package index.

**The repository.** The source is in the public repository `PlasticFog` on GitHub, at
`https://github.com/stanmanwplan/PlasticFog`, which also hosts the documentation. Anyone can clone it, and no GitHub
account is needed (section 4). The guide clones it into the folder `~/dev/repos/resolvium_foundational_framework`: the
folder keeps that name because the guide's commands and the outputs kept from its runs use it. The release is the tag
`v0.2.0-pre`, the one commit of the branch `main`. Its product code is that of the release commit, `f0658f79` of the
development repository, which the public repository does not hold; compared with it, the tag adds the release's pages
and test files, the configuration ladder, the license and the notices of the parts that come from other projects, and
the notices in PlasticFog's own files that name the license. Apart from the texts of the licenses, a source file of the
product differs from that commit only in the lines of its copyright notices. Build the tag.

**The locations.** The commands use one variable, `VENDOR_ROOT`, for where the vendor sources and installs go, and put
the repository at `~/dev/repos/resolvium_foundational_framework`. Set the variable in the shell you install from (the
environment script of section 8 sets it for every later shell):

```bash
export VENDOR_ROOT=$HOME/dev/vendor
```

| Path | What |
|---|---|
| `~/dev/repos/resolvium_foundational_framework` | the repository (section 4) |
| `$VENDOR_ROOT/opendds` | the OpenDDS source tree; it must stay after the install (section 5.4) |
| `$VENDOR_ROOT/install/opendds` | the OpenDDS install |
| `$VENDOR_ROOT/coin-or` | coinbrew, the COIN-OR sources, and their build trees |
| `$VENDOR_ROOT/install/coin-or` | the COIN-OR install |
| `$VENDOR_ROOT/install/coin-dip-batch` | the patched Decomposition for Integer Programming framework (DIP) the build links |
| `$VENDOR_ROOT/src/highs`, `$VENDOR_ROOT/install/highs` | HiGHS source and install |
| `$VENDOR_ROOT/src/zimpl-lib`, `$VENDOR_ROOT/install/zimpl-lib` | the Zimpl library source and install (the build compiles ten files from the source tree) |
| `$VENDOR_ROOT/zimpl`, `$VENDOR_ROOT/install/zimpl` | the Zimpl command-line source and install |
| `~/dev/tools/env_foundational_framework.sh` | the environment script (section 8) |
| `~/dev/venvs/cuopt` | the cuOpt environment (section 11, GPU hosts only) |

Two paths are fixed once built: the OpenDDS install records its source tree's path (section 5.4), and the build reads
the Zimpl source tree from `ZIMPL_LIB_SRC_DIR`, which the environment script sets. Choose `VENDOR_ROOT` before section
5 and keep it.

**The order.** Sections 3 and 4 first (the packages, then the repository: sections 6 and 7 use its scripts), then 5,
6, and 7 in any order, then 8 to 10. Sections 11 to 13 are optional. On Windows, section 2 comes before everything.

## 2. Windows 11: WSL2 (Windows hosts only)

The PowerShell lines run on the Windows side, in a PowerShell opened as Administrator.

**2.1 The machine can run WSL2.** Virtualization enabled in the firmware (Task Manager, Performance, CPU:
"Virtualization: Enabled") and an administrator account. Windows 11 Home serves. `wsl --status` on a machine without
WSL answers that it is not installed.

**2.2 Install Ubuntu 24.04.**

```powershell
wsl --install -d Ubuntu-24.04
```

Restart when asked. The distribution's first start asks for a Linux user name and password; that user owns `~/dev`.

**2.3 Update WSL and confirm version 2.**

```powershell
wsl --update
wsl --version
wsl -l -v
```

`wsl -l -v` shows the distribution at VERSION 2.

**2.4 systemd and the default user.** Inside the distribution:

```bash
cat /etc/wsl.conf
```

It should read `[boot]` `systemd=true` and `[user]` `default=<your user>`; Ubuntu 24.04's first start writes it so.
Only if it differs: `sudoedit /etc/wsl.conf`, then `wsl --shutdown` from PowerShell and start the distribution again.
`systemctl is-system-running` answering `degraded` is acceptable when the only failed unit is
`systemd-binfmt.service`.

**2.5 No .wslconfig is needed** for one host: WSL's defaults serve (section 13.1 adds one for two hosts).

**2.6 Keep everything on the Linux file system** (under `$HOME`), never under `/mnt/c`.

**2.7 The GPU inside WSL2, for section 11 only.** Install the current NVIDIA driver for the GPU on the Windows side;
nothing NVIDIA is installed inside the distribution (the driver provides the GPU through `/usr/lib/wsl/lib`). cuOpt's
wheels are built for CUDA 13, so the driver must report CUDA 13.0 or later (a 580-series driver or newer). Check from
inside the distribution:

```bash
nvidia-smi --query-gpu=name,driver_version --format=csv,noheader
nvidia-smi | head -4
```

The header names the CUDA level as `CUDA Version:` on older drivers and `CUDA UMD Version:` on newer ones.

## 3. The packages

**3.1 The apt set.** The compilers and make, cmake and ninja (the presets use Ninja), git, pkg-config (the build finds
SQLite through it), perl (OpenDDS's configure), bison and flex (Zimpl), patch (the DIP patch), the development packages
of the three system libraries the binaries link (`libsqlite3`, `libgmp`, `zlib`), python3 and its `jsonschema` module
(the test asserters; one fast test validates the coupling manifests against their schema), wget (OpenDDS's configure
downloads ACE+TAO with it), ca-certificates (every https fetch), bc (the driver of the [like-for-like lanes](https://stanmanwplan.github.io/PlasticFog/glossary/#like-for-like-lane),
`tests/tools/perf/perf_run.sh`, computes a run's wall time with it: without it a lane's [campaign](https://stanmanwplan.github.io/PlasticFog/glossary/#campaign) answers and the lane
still fails, with no row and no verdict) and iproute2 (`ss` and `ip`, which the test harness calls where a [host map](https://stanmanwplan.github.io/PlasticFog/glossary/#host-map)
places services on another host):

```bash
sudo apt update
sudo DEBIAN_FRONTEND=noninteractive apt install -y build-essential cmake ninja-build git pkg-config perl bison flex patch libgmp-dev zlib1g-dev libsqlite3-dev python3 python3-jsonschema wget ca-certificates bc iproute2
```

`DEBIAN_FRONTEND=noninteractive` stops a minimal image (a container) from asking for the time zone while it installs
tzdata; a standard Ubuntu install has tzdata, ca-certificates, and iproute2 already. Not needed: gfortran, BLAS/LAPACK, bz2,
readline, libtool-bin, libssl-dev, libxerces-c-dev, jq, nlohmann-json.

**3.2 Check the toolchain.**

```bash
gcc --version | head -1 ; cmake --version | head -1 ; ninja --version ; python3 --version ; git --version ; bison --version | head -1 ; flex --version ; pkg-config --modversion sqlite3
```

Ubuntu 24.04 gives `gcc (Ubuntu 13.3.0-6ubuntu2~24.04.2) 13.3.0`, `cmake version 3.28.3`, `1.11.1`, `Python 3.12.3`,
`git version 2.43.0`, `bison (GNU Bison) 3.8.2`, `flex 2.6.4`, `3.45.1`. The floors: cmake 3.21 for the presets
(their schema version 3), 3.22 for the test suite (its registrations set `ENVIRONMENT_MODIFICATION`, and a configure
that registers tests stops below it), 3.16 for the product's own build, 3.15 for HiGHS and 3.11 for Zimpl; Bison 2.4 for Zimpl; python3's `jsonschema` 4.0 (its Draft
2020-12 validator: Ubuntu 22.04's 3.2 has none, and the fast test pf_CouplingManifestsMatchTheirSchema cannot run
there). The compiler is gcc: Clang 18 does not compile `pf_MidPricing.cpp`, `pf_RmpService_Solver_Manager.cpp`, and
`tests/unit/pf_MasterRules_Tests.cpp` (a COIN-OR header they include assigns an `int` where Clang refuses it). A newer
toolchain is expected to serve.

**3.3 Every IPv4 address of the host answers by name.** OpenDDS looks up the IPv4 addresses of its host when a process
starts; an address no file names is asked of the network's DNS, which took 10 s an address in the clean container of
Appendix A, and then every service hangs in its start-up and the suites fail on registrations that time out. Check every address the host holds,
the loopback interface's included (under WSL2 it holds `10.255.255.254`):

```bash
for a in $(ip -4 -o addr show | awk '{print $4}' | cut -d/ -f1); do s=$(date +%s%N); n=$(getent hosts "$a" | awk '{print $2; exit}'); echo "$a ${n:-<no name>} $(( ($(date +%s%N) - s) / 1000000 )) ms"; done
```

On one host the check passes when each address answers in a few milliseconds, with a name or with `<no name>`. One that
takes a second or more needs a line in `/etc/hosts` (`sudo sh -c 'echo "<address> <a name for it>" >> /etc/hosts'`).
WSL with mirrored networking (section 13.1) gives the distribution the host's own LAN and Wi-Fi addresses, which its
generated `/etc/hosts` does not name: there, name them before anything else. Two hosts need the four-part form of
section 13.1.

**3.4 The layout.**

```bash
mkdir -p ~/dev/repos "$VENDOR_ROOT/install" "$VENDOR_ROOT/src" ~/dev/tools
```

## 4. The repository

Build from a git checkout (a clone, or a clone of a bundle). The build stamps every binary with the checkout's commit,
and the stamp is what `--version` prints, what the install check's one-commit step compares, and what a two-host
deployment checks between its hosts. A tree without `.git` (an archive) builds with the stamp `unknown`: `--version`
prints it, the one-commit step cannot pass, and two such builds cannot be told apart. The fast tests that list the
tree's files through git fail there (pf_EveryServiceLineIsOneWrite, pf_NoOldNameInTheTree, pf_StagingParity,
pf_HarnessMarksParity, pf_RegAckMarkParity, pf_ProofLanesParity, and pf_LadderRequiresCurrentRecords among them).

Clone it from GitHub:

```bash
git clone https://github.com/stanmanwplan/PlasticFog.git ~/dev/repos/resolvium_foundational_framework
```

Then check out the release, the tag `v0.2.0-pre`, and see what it holds beside the code of the release commit,
`f0658f79`. The comparisons below were made in the development repository, which holds both commits; the public
repository holds only the tag's, so they cannot be repeated there, and each output shown is that comparison's:

```bash
cd ~/dev/repos/resolvium_foundational_framework && git switch --detach v0.2.0-pre && git rev-parse --short=8 HEAD && git diff --stat f0658f79 HEAD | tail -1
```

It printed the tag's commit, and the count of the files in which the tag differs from `f0658f79`: pages and test files,
the configuration ladder, the license and the notices of the parts that come from other projects, and every file whose
notice names the license.  This document is one of those files, counted as the tag holds it, with the outputs below.

Two more commands say what those files are. The first counts them by folder,
two levels deep, where `.` is the repository's root:

```bash
git diff --name-only f0658f79 HEAD | xargs -n1 dirname | cut -d/ -f1-2 | sort | uniq -c
```

Measured on the tag:

```text
    363 .
      3 LICENSES
      3 docs
      5 docs/authoring
      4 docs/configuration
     59 docs/design
      1 docs/install
      1 docs/perf
      1 examples
      3 examples/radio_station
     10 examples/zimpl_reference
     16 pf_zimpl
      1 promptpack
      1 promptpack/core
     33 promptpack/examples
      5 promptpack/modes
      1 promptpack/repair
      2 promptpack/schemas
    102 tests/e2e
    810 tests/fixtures
      8 tests/persistence
     33 tests/promptpack
    105 tests/tools
    228 tests/unit
      2 tools/authoring_eval
      1 tools/rename
      2 vendor_patches/dip
      3 vendor_patches/zimpl
```

The second lists every file that differs outside `docs/` and `tests/`, other
than a page in Markdown, with the lines it adds and removes, and leaves out a
file whose changed lines all match the pattern of `-I`, which matches the lines
of a copyright notice. It lists the license's text, `LICENSE`, the three texts
in `LICENSES/`, a comment line in each of `CMakeLists.txt`, `pf_Config.h`, and
`pf_ReplyDelay.h`, and the four lines of the notice that `pf_ExactFallback.h`
gained, two of which, the lines of asterisks around it, the pattern does not
match; and nothing else: every other file of the product's source differs from
`f0658f79` only in the lines of its copyright notices, so the programs you build
are those of `f0658f79`.

```bash
git diff --numstat -I'\(c\) 2026|SPDX-License-Identifier|rights reserved' f0658f79 HEAD -- . ':(exclude)docs' ':(exclude)tests' ':(exclude,glob)**/*.md'
```

Measured on the tag:

```text
1	1	CMakeLists.txt
275	8	LICENSE
214	0	LICENSES/EPL-1.0.txt
674	0	LICENSES/GPL-3.0-or-later.txt
165	0	LICENSES/LGPL-3.0-or-later.txt
1	0	pf_Config.h
4	0	pf_ExactFallback.h
1	1	pf_ReplyDelay.h
```

The files under `tests/` are the configuration ladder's fixtures and tools, the
proof tools of `tests/tools/proof/` (the reference compare and the ladder's
check), the README files of some folders, the timing script, in a word that it
prints and reads, six tests (one of a page's text, one of the tree's license and
notices, one in the message of one check, and three in the names of hosts and
the network addresses that they use as test values), two lists of digests that
follow the fixtures they list, 16 staging requests whose recorded sizes follow
their models, and files that differ only in their notices. None of them
registers a test, so the counts of tests are those of `f0658f79`.

## 5. OpenDDS 3.33.0 from source

OpenDDS 3.33.0 with ACE 6.5.22 and TAO 2.5.22, built in its source tree with its own configure script (Perl) and GNU
make, then installed.

**5.1 Fetch the source at the tag.**

```bash
git clone https://github.com/OpenDDS/OpenDDS.git "$VENDOR_ROOT/opendds"
cd "$VENDOR_ROOT/opendds" && git checkout v3.33.0 && git submodule update --init tools/rapidjson
```

The checkout reports `HEAD is now at ea76780535 OpenDDS Release 3.33.0`.

**5.2 Configure.** It downloads ACE+TAO 6.5.22 into `ACE_wrappers/` (MD5-checked), so it needs the network.

```bash
cd "$VENDOR_ROOT/opendds" && ./configure --prefix="$VENDOR_ROOT/install/opendds"
```

It ends `Completed configuring OpenDDS, next run 'make' to compile OpenDDS and ACE+TAO.` and chooses, with nothing else
passed, `OPENDDS_STD "gnu++17"`, security off, a shared and unoptimized debug build (`cmake/config.cmake`,
`ACE_wrappers/include/makeinclude/platform_macros.GNU`). The lines `Skipping ... it requires java` are expected.

**5.3 Build and install.**

```bash
cd "$VENDOR_ROOT/opendds" && make -j5 && make install
```

In the clean container of Appendix A (16 processors) this took 397 s (configure 14 s, build 383 s). The ACE/TAO sources print a few compiler warnings of their own; they are the vendor's.

**5.4 Check the install, and keep the source tree.**

```bash
grep -h -E '#define (OPENDDS|ACE|TAO)_VERSION "' "$VENDOR_ROOT"/install/opendds/include/{dds,ace,tao}/Version.h
ls "$VENDOR_ROOT/install/opendds/share/cmake/OpenDDS/OpenDDSConfig.cmake" "$VENDOR_ROOT/install/opendds/bin/DCPSInfoRepo"
```

`OPENDDS_VERSION "3.33.0"`, `ACE_VERSION "6.5.22"`, `TAO_VERSION "2.5.22"`, and both files. The install is neither
relocatable nor standalone: the tree's build runs `tao_idl` and `ace_gperf` from `$VENDOR_ROOT/opendds/ACE_wrappers/bin`
and links ACE and TAO from there, and the binaries' RUNPATH names those directories. Never move or delete
`$VENDOR_ROOT/opendds`.

## 6. COIN-OR with the patched DIP

The build links DIP 0.95.1 with this repository's batch-pricing patch (`vendor_patches/dip/README.md` gives the design),
and DIP's siblings at the versions coinbrew pins for it: Data/Sample 1.2.13, CoinUtils 2.11.13, Osi 0.108.12, Clp
1.17.11, Cgl 0.60.10, Cbc 2.10.13, Alps 1.5.12, SYMPHONY 5.6.19. Two prefixes: `install/coin-or` holds everything as
built; `install/coin-dip-batch` holds the patched DIP library and headers, every other file a file-level symlink into
the first. The build reads the second.

The patched DIP is required: the product prices only through the one call that the patch adds. It is built under the
vendor root, in a prefix of its own, `install/coin-dip-batch`. A DIP installed elsewhere on the machine is neither
changed nor used, by the build or by a program started from a shell that has read the environment script: the script
names that prefix for the build (`COIN_OR_INSTALL_DIR`) and sets `LD_LIBRARY_PATH` outright, with that prefix's
libraries ahead of OpenDDS's. In a shell that has not read the script, the configure stops at OpenDDS, before it
reaches COIN-OR (`Could not find a package configuration file provided by "OpenDDS"`). Where the prefix holds a DIP
without the patch, the configure passes and the build stops at `pf_DecompApp.h`, whose `solveRelaxedAll` is `marked
‘override’, but does not override`. A program started from a shell whose `LD_LIBRARY_PATH` names another DIP first loads
that one, and the loader only warns: `` Symbol `_ZTV9DecompApp' has different size in shared object ``.

**6.1 coinbrew, pinned.**

```bash
mkdir -p "$VENDOR_ROOT/coin-or" && cd "$VENDOR_ROOT/coin-or" && git clone https://github.com/coin-or/coinbrew.git coinbrew-src
git -C "$VENDOR_ROOT/coin-or/coinbrew-src" checkout --detach 50539b4ea785cb2088366dc7f26930ec5c5b4546
cp "$VENDOR_ROOT/coin-or/coinbrew-src/coinbrew" "$VENDOR_ROOT/coin-or/coinbrew" && chmod +x "$VENDOR_ROOT/coin-or/coinbrew"
```

The pin (`50539b4`, 2026-04-25, "Fix #104") is the coinbrew this guide was tested with; coinbrew's default branch
has moved since.

**6.2 Fetch DIP 0.95.1 and its dependencies.**

```bash
cd "$VENDOR_ROOT/coin-or" && ./coinbrew fetch Dip@0.95.1 --no-prompt
```

Afterwards `Alps Cbc Cgl Clp CoinUtils Data Dip Osi SYMPHONY` are under `$VENDOR_ROOT/coin-or`, each at its
`releases/<version>` tag. Where the `en_US.UTF-8` locale is absent coinbrew prints `warning: setlocale: LC_NUMERIC:
cannot change locale (en_US.UTF-8)`; it is harmless.

**6.3 Build and install.**

```bash
cd "$VENDOR_ROOT/coin-or" && ./coinbrew build Dip --prefix="$VENDOR_ROOT/install/coin-or" --parallel-jobs 5 --tests none --no-prompt
```

In the same container: 110 s. COIN-OR's own tests are not this tree's gate (`--tests none`). If coinbrew misbehaves, the same thing by
hand is each project's `configure --disable-dependency-tracking --disable-option-checking
--prefix=$VENDOR_ROOT/install/coin-or --with-coin-instdir=$VENDOR_ROOT/install/coin-or`, then `make -j5` and `make
install`, in coinbrew's order (`build/coin_subdirs.txt`).

**6.4 Check.**

```bash
for p in coinutils osi clp cgl cbc alps symphony dip; do printf '%s ' $p; PKG_CONFIG_PATH="$VENDOR_ROOT/install/coin-or/lib/pkgconfig" pkg-config --modversion $p; done
```

`coinutils 2.11.13`, `osi 0.108.12`, `clp 1.17.11`, `cgl 0.60.10`, `cbc 2.10.13`, `alps 1.5.12`, `symphony 5.6.19`,
`dip 0.95.1`.

**6.5 Apply the DIP patch.** `apply.sh` decides by the SHA-256 of the three files it patches and refuses a tree that is
neither pristine nor patched.

```bash
~/dev/repos/resolvium_foundational_framework/vendor_patches/dip/apply.sh "$VENDOR_ROOT/coin-or/Dip"
sha256sum "$VENDOR_ROOT"/coin-or/Dip/Dip/src/{DecompApp.h,DecompAlgo.h,DecompAlgo.cpp}
```

The three sums are the README's "Patched" column: `b74e2702a60b1c22aee5cee85f8c84ac7551d78612bae2b5480d70d832e6310a`,
`07b6b79c5bf1942c4eca2da4f7b515d382d4ff32b30786b92f4fb9c78da5407f`,
`3a2f6323872d12b21962a751da102ea7b18633ab515fecca16219705998ad068`.

**6.6 Build the patched DIP into the second prefix.** `make clean` is not optional: the configure disables dependency
tracking, and the patch changes two headers.

```bash
mkdir -p "$VENDOR_ROOT/coin-or/build-batch/Dip" && cd "$VENDOR_ROOT/coin-or/build-batch/Dip"
"$VENDOR_ROOT/coin-or/Dip/Dip/configure" --disable-dependency-tracking --disable-option-checking --prefix="$VENDOR_ROOT/install/coin-dip-batch" --with-coin-instdir="$VENDOR_ROOT/install/coin-or"
make clean && make -j5 && make install
```

DIP's sources print compiler warnings of their own here; they are the vendor's.

**6.7 Fill the second prefix with file-level symlinks** (never a directory symlink):

```bash
BATCH_PREFIX="$VENDOR_ROOT/install/coin-dip-batch" ; PRISTINE="$VENDOR_ROOT/install/coin-or"
cd "$PRISTINE" && find . \( -type f -o -type l \) -printf '%P\n' | while IFS= read -r rel; do if [ -e "$BATCH_PREFIX/$rel" ] || [ -L "$BATCH_PREFIX/$rel" ]; then continue; fi; mkdir -p "$BATCH_PREFIX/$(dirname "$rel")"; ln -s "$PRISTINE/$rel" "$BATCH_PREFIX/$rel"; done
```

**6.8 Check.**

```bash
ls -l "$VENDOR_ROOT/install/coin-dip-batch/lib/libDecomp.so.1.7.1" "$VENDOR_ROOT/install/coin-dip-batch/lib/libCbc.so.3"
nm -D --defined-only "$VENDOR_ROOT/install/coin-dip-batch/lib/libDecomp.so.1.7.1" | grep -c solveRelaxedAll
```

`libDecomp.so.1.7.1` a real file, `libCbc.so.3` a symlink into `install/coin-or/lib`, and the count `1` (the unpatched
library gives `0`).

## 7. HiGHS and Zimpl

Both are pinned, built outside the tree, and required when the tree is configured (an absent HiGHS install or Zimpl
archive or Zimpl source tree stops the configure by name). HiGHS is linked statically. The tree's Zimpl bridge links
the Zimpl library and compiles ten files of the Zimpl source tree; the Zimpl command line must also be on `PATH` (one
of the model compiler's back-ends uses it).

**7.1 HiGHS 1.15.1, by the tree's own script.** It clones HiGHS into `$VENDOR_ROOT/src/highs`, checks out the pin (tag
`v1.15.1`, commit `04024d701f79feb8e2f18bc3df0dffc04ef05088`) and builds a static, position-independent Release into
`$VENDOR_ROOT/install/highs`.

```bash
~/dev/repos/resolvium_foundational_framework/tests/tools/highs_vendor.sh
```

**7.2 Check HiGHS.**

```bash
grep -h -E 'HIGHS_VERSION_(MAJOR|MINOR|PATCH)|HIGHS_GITHASH' "$VENDOR_ROOT/install/highs/include/highs/HConfig.h" ; ls "$VENDOR_ROOT/install/highs/lib/libhighs.a"
```

`HIGHS_GITHASH "04024d701f"`, MAJOR 1, MINOR 15, PATCH 1, and the archive. gcc and clang both serve.

**7.3 The Zimpl library at commit c3f9d4d.** Zimpl 3.8.0 is unreleased upstream, so the pin is a commit,
`c3f9d4debe2d806ed98c6204b24744d1ab3be2f8` (`v3.7.1-22-gc3f9d4d`). No patch applies (`vendor_patches/zimpl/README.md`).

```bash
git clone https://github.com/scipopt/zimpl.git "$VENDOR_ROOT/src/zimpl-lib"
cd "$VENDOR_ROOT/src/zimpl-lib" && git checkout c3f9d4debe2d806ed98c6204b24744d1ab3be2f8
cd "$VENDOR_ROOT/src/zimpl-lib" && cmake -S . -B build-lib -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$VENDOR_ROOT/install/zimpl-lib"
cd "$VENDOR_ROOT/src/zimpl-lib" && cmake --build build-lib -j5 && cmake --install build-lib
```

**7.4 The Zimpl command line**, a static build of a second checkout at the same commit:

```bash
git clone https://github.com/scipopt/zimpl.git "$VENDOR_ROOT/zimpl"
cd "$VENDOR_ROOT/zimpl" && git checkout c3f9d4debe2d806ed98c6204b24744d1ab3be2f8 && make OPT=opt
mkdir -p "$VENDOR_ROOT/install/zimpl/bin" && cp "$VENDOR_ROOT/zimpl/bin/zimpl-3.8.0.linux.x86_64.gnu.static.opt" "$VENDOR_ROOT/install/zimpl/bin/zimpl"
```

**7.5 Check Zimpl.**

```bash
"$VENDOR_ROOT/install/zimpl/bin/zimpl" -V ; ls "$VENDOR_ROOT/install/zimpl-lib/lib/libzimpl-pic.a" "$VENDOR_ROOT/src/zimpl-lib/src/zimpl/xlpglue.c"
```

`3.8.0`, and both files.

## 8. The environment script

**8.1 Copy the template into place.**

```bash
cp ~/dev/repos/resolvium_foundational_framework/docs/design/env_foundational_framework.template.sh ~/dev/tools/env_foundational_framework.sh
```

Its first line sets `VENDOR_ROOT` to `$HOME/dev/vendor` when it is not already set; if you chose another root, write
yours there. What the rest is for: `OPENDDS_INSTALL_DIR` and `COIN_OR_INSTALL_DIR` feed the presets; `HIGHS_INSTALL_DIR`,
`ZIMPL_LIB_INSTALL_DIR`, and `ZIMPL_LIB_SRC_DIR` are read by CMakeLists.txt; the two `PATH` lines put `DCPSInfoRepo`
(the lanes start it by name) and `zimpl` on the path; `LD_LIBRARY_PATH` is set, not appended to;
`HIGHS_TSAN_INSTALL_DIR` serves only the ThreadSanitizer (TSan) build (section 12). The two cuOpt lines stay commented out unless section
11 is done.

**8.2 Read it from `~/.bashrc`, then open a new shell.**

```bash
echo '[ -f ~/dev/tools/env_foundational_framework.sh ] && source ~/dev/tools/env_foundational_framework.sh' >> ~/.bashrc
```

Every later command assumes a shell that has read it (a new terminal does; `echo $COIN_OR_INSTALL_DIR` shows it).

## 9. Configure and build the tree

**9.1 Configure the two trees.** `ubuntu-cli-debug` writes `build/` (Debug, Ninja); `ubuntu-tests` writes
`build-tests/` with the unit tests and the test tools on. Both build without the debug narration unless
`-DPF_DEBUG_OUTPUT=ON` is added.

```bash
cd ~/dev/repos/resolvium_foundational_framework && cmake --preset ubuntu-cli-debug && cmake --preset ubuntu-tests
```

**9.2 Build, and stage the services.** `refresh.sh` copies the five service binaries from `build/` into `app/`,
`reg/`, `ovr/`, `rmp/`, and `sub1/` to `sub3/`, where the lanes run them.

```bash
cd ~/dev/repos/resolvium_foundational_framework && cmake --build build -j5 && ./refresh.sh && cmake --build build-tests -j5
```

Both trees and the staging took 601 s at `-j5` in the clean container of Appendix A (16 processors). The build prints nine compiler warnings and no error: two places in the tree's own code, each compiled into several programs (`pf_DecompApp.cpp:17554`, `-Wrange-loop-construct`; `pf_ClientRules.h:194`, `-Wdangling-reference`).
`tests/tools/proof/warning_count.sh <build log>` counts the places and the error lines, and prints `2 0` for this build. The vendors' own warnings are outside that count.

**9.3 Check the binaries load, and the tools on the path.**

```bash
cd ~/dev/repos/resolvium_foundational_framework && for b in build/pf_App build/pf_RegService build/pf_OvrService build/pf_RmpService build/pf_SubService; do printf '%s %s\n' $b "$(ldd $b | grep -c 'not found')"; done
command -v DCPSInfoRepo zimpl opendds_idl
```

`0` for each of the five, and three paths under `$VENDOR_ROOT/install`. Every binary answers `--version` with its name
and the commit the tree was configured at (the first seven characters of `git rev-parse HEAD`):

```bash
cd ~/dev/repos/resolvium_foundational_framework && for b in pf_App pf_RegService pf_OvrService pf_RmpService pf_SubService pf_Conductor pf pf_Launch; do build/$b --version; done; git rev-parse --short=7 HEAD
```

Nine lines, one commit. The trees reconfigure by themselves when the commit moves.

## 10. The suites

Run one suite at a time on a host (the lanes take ports and domains of the Data Distribution Service, DDS),
from the repository's root. A lane that
passes removes its work directory under `tests/e2e/.runs`; one that fails keeps it, and the runners keep the 20 newest
kept directories and remove the older ones. `PF_RUNS_KEEP` sets that number; `0` turns the removal off and keeps every
one.

**10.1 The test list.**

```bash
cd ~/dev/repos/resolvium_foundational_framework && for sel in "" "-LE lane" "-L cuopt"; do ctest --test-dir build-tests $sel -N | tail -1; done
```

At the release commit: `Total Tests: 886` (everything), `Total Tests: 676` (the fast suite) and `Total Tests: 24` (the
tests labeled `cuopt`: 18 end-to-end lanes and six fast tests). A later tree registers more.

**10.2 The fast suite** (every host):

```bash
cd ~/dev/repos/resolvium_foundational_framework && ctest --test-dir build-tests -LE lane
```

Expected tail: `100% tests passed, 0 tests failed out of 676`. Where cuOpt cannot load (no NVIDIA GPU, or section 11
not done), ctest lists the six fast tests labeled `cuopt` as `(Skipped)` under `The following tests did not run`: ctest
counts a skipped test as passed and names it. The clean container of Appendix A ran it in 416 s (16
processors).

**10.3 The full suite.**

```bash
cd ~/dev/repos/resolvium_foundational_framework && ctest --test-dir build-tests
```

The fast suite and the 210 end-to-end lanes, one after another. A lane stands up its own tree of services, so the lanes
take much longer than the fast suite's 416 s (10.2). On one host with no remote profile, the 15 lanes labeled `remote`
(they need `PF_REMOTE_PROFILE`, section 13.4) and the two-host lane `pf_e2e_lfl_two_host_k4` (it needs both host maps)
report `Skipped`; where cuOpt cannot load, the 24 tests labeled `cuopt` report `Skipped` too.
A skipped test is never a failed one. `ctest -LE cuopt` and `ctest -LE remote` leave those out.

**10.4 The reference compare and the ladder (optional).** Two whole-tree checks against the tree's recorded answers:
the capture of 24 lanes compared with the tracked reference, and the ladder of configurations diffed against its
tracked record (`tests/tools/proof/README.md` describes both). Run each on a quiet host:

```bash
cd ~/dev/repos/resolvium_foundational_framework && tests/tools/proof/capture_all.sh /tmp/pf-proof && python3 tests/tools/proof/compare.py tests/fixtures/proof_reference/<sha> /tmp/pf-proof
cd ~/dev/repos/resolvium_foundational_framework && tests/tools/proof/ladder_check.sh <work-dir>
```

The compare prints `pairs=292 differing=0` and exits 0; `<sha>` is the one directory under
`tests/fixtures/proof_reference/`. The ladder's check runs the 82 configurations of `tests/fixtures/bhs/` one at a
time and compares each outcome with its tracked record (`tests/fixtures/bhs/RESULTS.jsonl`, 82 rows). On a correct
install it prints six lines and exits 0 (measured on the release's code):

```text
ladder_check.sh: work directory <work-dir>
ladder_check.sh: tracked record has 82 row(s)
ladder_check.sh: run_ladder.sh --all rc=0 (log: <work-dir>/ladder.log)
ladder_check.sh: the ladder ran 82 configuration(s) of the 82 tracked
ladder_check.sh: records restored; git status -- tests/fixtures/bhs/ has 0 line(s)
ladder_check.sh: 82/82 identical; normalized diff EMPTY
```

It needs a git checkout of the tree, since it tests and restores its record with git; the build in `build/` (or the
build that `PF_BUILD_DIR` names); the tools of the whole-model helper (`tests/tools/monolith_oracle.sh`), Zimpl, CBC,
and HiGHS, since the record's 38 whole-model values are printed as CBC prints them; no other run of the product on the machine, since a `pf_*` service or `DCPSInfoRepo` left alive turns a row to
`LEAK`; about 37 GB free under `/tmp`; and sole use of `/tmp/bhs`, the runner's fixed work directory. Where the
checkout, the helper's tools, or a quiet machine is missing, it refuses at once, exit 2, before it makes or changes
anything, with one line that names what is missing. Its refusal covers a missing Zimpl, and CBC and HiGHS both missing:
a host with HiGHS and no CBC is let through, and by the code the check then ends with 38 rows that differ in the print of
one value (not tried). Have all three. Its wire is `PF_BHS_DOMAIN` and `PF_BHS_PORT`, 260 and 12360 unless
they are set. It took 521, 521, 593, and 537 s, one configuration at a time (measured on the release's code, one run
each). It rewrites `tests/fixtures/bhs/RESULTS.jsonl` and `RESULTS.md` during its run and restores them itself, and it
refuses to start where either has been modified. A work directory it made itself is removed on a pass. Its runner
leaves 37.1 GB under `/tmp/bhs` (`runs/`, with 229 logs, and `ladder.stderr`), which nothing removes: keep any log you
want (`runs/<id>.log`, `.run.log`, `.validate.log`), then remove the folder with `rm -rf /tmp/bhs`. 23 logs end
`RESULT: FAIL` under rows that pass, and the runner's line directly under each says why the ladder passes the row: read
such a log by that line and by the record's row. `tests/tools/proof/README.md` says what each configuration's value is
checked against, and the site's [configuration
ladder](https://stanmanwplan.github.io/PlasticFog/quality/tests/#the-configuration-ladder) says what each need and each
refusal looks like.

## 11. cuOpt on an NVIDIA GPU host (optional)

The tree takes no build-time dependency on cuOpt: the engine opens the library at run time by the path `PF_CUOPT_LIB`
names, and a test labeled `cuopt` runs only when the application says a cuOpt binding can execute; otherwise it
reports `Skipped`. A host without an NVIDIA GPU skips this section.

**11.1 The GPU answers inside the host.**

```bash
nvidia-smi --query-gpu=name,driver_version --format=csv,noheader
```

The GPU's name and the driver. The driver must support CUDA 13.0 or later:

```bash
nvidia-smi | grep -o 'CUDA[A-Z ]*Version: *[0-9.]*'
```

It prints the highest CUDA level the driver supports, labeled `CUDA UMD Version` by newer drivers and `CUDA Version` by
older ones (section 2.7 on WSL2).

**11.2 A Python environment, and the cuOpt wheel at the tree's version.** The pin holds the cuOpt wheel only; pip
chooses its CUDA wheels.

```bash
sudo apt install -y python3-venv
python3 -m venv ~/dev/venvs/cuopt
~/dev/venvs/cuopt/bin/pip install --extra-index-url=https://pypi.nvidia.com libcuopt-cu13==26.8.0
```

**11.3 Enable the two lines of the environment script.** Uncomment `PF_CUOPT_LIB` and `LD_PRELOAD` in
`~/dev/tools/env_foundational_framework.sh` (they name `~/dev/venvs/cuopt/lib/python3.12/...`; a host whose python3 is
not 3.12 changes that part), then open a new shell and check both files exist:

```bash
ls -l "$PF_CUOPT_LIB" "$LD_PRELOAD"
```

The 26.8 wheel links the CUDA runtime statically with its symbol hidden, and the engine's probe needs one in the
process: the preload gives it. `LD_PRELOAD` applies to every program the shell starts, not only PlasticFog's: keep the
lines commented on a host without the environment, or read the script by hand only in the shells you use for
PlasticFog.

**11.4 The cuOpt tests run rather than skip.**

```bash
cd ~/dev/repos/resolvium_foundational_framework && ctest --test-dir build-tests -L cuopt -LE lane
```

Each of the six fast tests labeled `cuopt` runs and reports `Passed` (in the clean container of Appendix A with the GPU
in reach). The 18 lanes labeled `cuopt` run in the full suite (`ctest --test-dir build-tests -L cuopt` runs all 24).

## 12. The sanitizer builds (optional)

Only where sanitized runs are wanted. The TSan build links an instrumented HiGHS the same script makes:

```bash
~/dev/repos/resolvium_foundational_framework/tests/tools/highs_vendor.sh --tsan
cd ~/dev/repos/resolvium_foundational_framework && cmake --preset ubuntu-asan && cmake --build build-asan -j5
cd ~/dev/repos/resolvium_foundational_framework && cmake --preset ubuntu-tsan && cmake --build build-tsan -j5
```

## 13. Two hosts sharing one constellation (optional)

For two hosts that run one constellation between them: the InfoRepo, the [Register](https://stanmanwplan.github.io/PlasticFog/glossary/#the-register), the OverallProblem service, and the
application on one (the [conductor](https://stanmanwplan.github.io/PlasticFog/glossary/#conductor)'s host), some services on the other. Sections 1 to 10 on both hosts first, both
clones at the same commit (section 9.3's `--version` lines agree). What the hosts need of each other:

- a fixed address each on a network both reach (a wired LAN serves best), and every address of a host resolvable by
  name on that host in a few milliseconds (OpenDDS looks up every address of its host when a process starts);
- the other host's processes admitted through each host's firewall over TCP (every port but the InfoRepo's is
  ephemeral, so admit the other host's address rather than ports);
- clocks synchronized (`timedatectl`: `System clock synchronized: yes`);
- from the conductor's host, `ssh` to the other host without a prompt (`ssh -o BatchMode=yes <host> hostname`); a
  command run this way does not read `~/.bashrc`, so a remote line sources the environment script itself.

**13.1 WSL2 hosts.** On each Windows host: mirrored networking, so the distribution answers on the host's own
addresses (`C:\Users\<user>\.wslconfig`):

```ini
[wsl2]
networkingMode=mirrored

[experimental]
hostAddressLoopback=true
```

then `wsl --shutdown` and start the distribution again; `ip -4 -o addr show` lists the host's Windows addresses. A
fixed wired address on the Windows side (PowerShell as Administrator; the adapter's name as `Get-NetAdapter` shows
it):

```powershell
New-NetIPAddress -InterfaceAlias "Ethernet" -IPAddress <this host's wired address> -PrefixLength 24
```

The names, in four parts on each host. Under the repository form every process advertises its host by the first
dotted name it finds among the host's addresses, and the repository's host connects to every process by that name:

1. a dotted name first for this host's own wired and Wi-Fi addresses, each on its own line;
2. names without a dot for the addresses on the loopback interface: `127.0.0.1 localhost` and, under WSL2,
   `10.255.255.254` (a dotted name there would be advertised in place of the wired one);
3. the other host's dotted name for its wired address, so that the two hosts' files mirror each other;
4. `generateHosts = false` under `[network]` in `/etc/wsl.conf` (`sudoedit /etc/wsl.conf`), without which WSL rewrites
   `/etc/hosts` at its next start.

```bash
printf '%s\n' '<this host wired address> <this host>-lan.localdomain <this host>-lan' '<this host Wi-Fi address> <this host>-wifi.localdomain <this host>-wifi' '<other host wired address> <other host>-lan.localdomain <other host>-lan' '10.255.255.254 wsl-dns-tunnel' | sudo tee -a /etc/hosts
for a in $(ip -4 -o addr show | awk '{print $4}' | cut -d/ -f1); do s=$(date +%s%N) ; getent hosts $a | head -1 ; echo "  $(( ($(date +%s%N) - s) / 1000000 )) ms" ; done
getent -s files hosts <other host>-lan.localdomain
```

then `wsl --shutdown`. Each address answers with its name in a few milliseconds, and the other host's dotted name
answers from the file. Without the lines a reverse lookup takes as long as section 3.3 says and every service
hangs in its start-up; without part 3, on an earlier build, 82 services across two hosts took 469.9 s to stand up under
the repository form instead of 8.6 s, and the run failed. An address the host gains later (a new Wi-Fi lease) must be
added too. The firewall, on the Windows side (PowerShell as Administrator): the wired network Private, the Hyper-V
firewall passing inbound connections into WSL, and TCP admitted from the wired subnet:

```powershell
Set-NetConnectionProfile -InterfaceAlias "Ethernet" -NetworkCategory Private
Set-NetFirewallHyperVVMSetting -Name '{40E0AC32-46A5-438A-A0B2-2B479E8F2E90}' -DefaultInboundAction Allow
New-NetFirewallHyperVRule -Name WSL-LAN-TCP -DisplayName 'WSL-LAN-TCP' -Direction Inbound -VMCreatorId '{40E0AC32-46A5-438A-A0B2-2B479E8F2E90}' -Protocol TCP -RemoteAddresses <wired subnet>/24 -Action Allow
```

Check both directions from inside the distributions -- `timeout 20 nc -l 12472` on one host, `nc -zv -w 5 <its
address> 12472` from the other, then the reverse: `succeeded` each way (a ping may be refused while TCP serves). For
ssh, the server on the other host (`sudo apt install -y openssh-server`) and on its Windows side a Hyper-V rule for TCP
22; on the conductor's host a key, its copy, and a name:

```bash
ssh-keygen -t ed25519 -f ~/.ssh/id_ed25519_<other host> -N ''
ssh-copy-id -i ~/.ssh/id_ed25519_<other host>.pub <user>@<other host wired address>
printf '%s\n' 'Host <other host>' '    HostName <other host wired address>' '    User <user>' '    IdentityFile ~/.ssh/id_ed25519_<other host>' >> ~/.ssh/config
```

Keep a terminal of the distribution open on the other host while it serves (its WSL stops when none is) and keep the
host awake.

**13.2 The runners on a LAN address.** `tests/e2e/run_document.sh`, `run_scenario.sh`, and `run_engines.sh` take
`--inforepo-host H` (the InfoRepo binds to H, every process is handed `-DCPSInfoRepo H:<port>`) and `--advertise A`
(every process advertises A through a transport file in the staging directory). Check on each host with its own wired
address, every process still on that host:

```bash
cd ~/dev/repos/resolvium_foundational_framework && tests/e2e/run_document.sh --problem tests/fixtures/pfi001/Pfi_001.problem.json --source-root tests/fixtures/pfi001 --expect 8.0 --domain 272 --inforepo-port 12472 --inforepo-host <this host wired address> --advertise <this host wired address>
```

`RESULT: PASS`.

**13.3 The conductor across two hosts.** The conductor (`pf`, `pf_Conductor`; `docs/design/deployment_supervisor.md`)
runs on the host that also runs the InfoRepo, the Register, and the OverallProblem service; a [deployment profile](https://stanmanwplan.github.io/PlasticFog/glossary/#deployment-profile) places
other services on the other host, where `build/pf_Launch` of that host's clone starts and holds each one. First, the
other host's [launcher](https://stanmanwplan.github.io/PlasticFog/glossary/#launcher) answers at this host's commit:

```bash
cd ~/dev/repos/resolvium_foundational_framework && build/pf_Conductor --version && build/pf_Launch --version
ssh -o BatchMode=yes <other host> bash -c "'source ~/dev/tools/env_foundational_framework.sh && exec ~/dev/repos/resolvium_foundational_framework/build/pf_Launch --version'"
```

Three lines, one commit; a different commit on the other host is refused at `deploy start` before anything is
spawned. The profile, under `~/.plasticfog/profiles/` (`--profile lan2` reads `lan2.json`; a value with a slash is a
path), here placing every price leaf on the other host and keeping a service running if its channel is lost:

```bash
mkdir -p ~/.plasticfog/profiles && cat > ~/.plasticfog/profiles/lan2.json <<'EOF'
{ "schemaVersion": "pf.deploy_profile.v1", "name": "lan2", "conductorHost": "hosta",
  "hosts": {
    "hosta": { "address": "<this host wired address>", "provider": "local" },
    "hostb": { "address": "<other host wired address>", "provider": "ssh", "ssh": "<other host>",
               "layoutRoot": "<the other host's clone, absolute>",
               "runRoot": "/tmp/pf-runs",
               "envScript": "<the other host's environment script, absolute>" } },
  "placements": { "priceSubproblem": "hostb" },
  "defaultHost": "hosta", "infoRepo": { "host": "hosta" }, "onChannelLoss": "keep" }
EOF
python3 -c 'import json, os; json.load(open(os.path.expanduser("~/.plasticfog/profiles/lan2.json"))); print("profile parses")'
```

`address` is what that host's processes advertise; `ssh` the name of section 13.1; `layoutRoot` the clone there;
`runRoot` where the copies, logs, and records go there -- keep it short, since `pf_Launch` binds a socket at
`<runRoot>/deploy-<id>/<instance>.pfl.sock` and a path over 107 bytes is refused by name; `envScript` the environment
script there. The Register, the OverallProblem service, and the InfoRepo stay on `conductorHost`. Then the plan, the
deployment, a run, and the stop, with the [workbench](https://stanmanwplan.github.io/PlasticFog/glossary/#workbench)'s spawn fixture:

```bash
cd ~/dev/repos/resolvium_foundational_framework && mkdir -p /tmp/pf-runs /tmp/pf-sock && build/pf_Conductor --socket /tmp/pf-sock/conductor.sock --app-dir "$PWD/app" --run-root /tmp/pf-runs --domain "$(cat app/pf_Domain_Id.ini)" --inforepo-port 12472 &
sleep 1 && cd ~/dev/repos/resolvium_foundational_framework && build/pf --socket /tmp/pf-sock/conductor.sock spec import tests/fixtures/wb002/Wb_002_spawn.problem.json
cd ~/dev/repos/resolvium_foundational_framework && build/pf --socket /tmp/pf-sock/conductor.sock deploy plan wb002.spawn@1 --profile lan2
cd ~/dev/repos/resolvium_foundational_framework && build/pf --socket /tmp/pf-sock/conductor.sock deploy start wb002.spawn@1 --profile lan2 && build/pf --socket /tmp/pf-sock/conductor.sock deploy status
cd ~/dev/repos/resolvium_foundational_framework && build/pf --socket /tmp/pf-sock/conductor.sock run wb002.spawn@1 --wait 120
cd ~/dev/repos/resolvium_foundational_framework && build/pf --socket /tmp/pf-sock/conductor.sock deploy stop && build/pf --socket /tmp/pf-sock/conductor.sock conductor stop
```

The plan prints each service's host, and for a remote one its launcher and its directories there; the status shows each
remote row `channel attached remote pid <n>`; the run answers as on one host; the stop reports each remote service
`drainedBy=term` with its exit. A service that outlived its conductor is listed by the next conductor's `deploy status`
under `staleSweepAtStartup.remoteSurvivors` and is ended on its host by its launcher, never by `kill`:

```bash
ssh -o BatchMode=yes <other host> bash -c "'source ~/dev/tools/env_foundational_framework.sh && exec ~/dev/repos/resolvium_foundational_framework/build/pf_Launch --drain /tmp/pf-runs/deploy-<id>/<instance>'"
```

(`--probe` in place of `--drain` answers `alive`, `exited`, or `gone`.)

**13.4 The two-host lanes of the suite.** The remote lanes (label `remote`) run on a profile named by
`PF_REMOTE_PROFILE` and report `Skipped` without it; give them a profile of their own with a run root of their own
(each lane removes its run root at its end, and refuses one that is not a lane's):

```bash
cd ~/dev/repos/resolvium_foundational_framework && sed 's#/tmp/pf-runs#/tmp/pf-lane-runs#' ~/.plasticfog/profiles/lan2.json > /tmp/pf-lane-profile.json && PF_REMOTE_PROFILE=/tmp/pf-lane-profile.json ctest --test-dir build-tests -L remote
```

The two-host lane of the like-for-like rows reads two files: `PF_E2E_LFL_HOST_MAP`, the product's host map (host and
place lines), and `PF_E2E_HOST_MAP`, the harness's own file saying how to reach the other host. Set them around that
lane only; every other test runs with both unset. `tests/e2e/examples/two_hosts/` holds an example of each, with the
ssh wrapper and a remote profile (`tests/e2e/README.md` describes them).

**13.5 When the wire to the other host goes.** What an operator sees with a deployment up and a campaign in flight, and
the limits a problem document declares for it (`readinessSeconds`, the window a campaign waits for every child;
`replyTimeoutSeconds`, the limit a round waits for a reply), which the DDS liveliness lease (5 s offered, 15 s
requested) bounds from below when the awaited child's writers unmatch (a dead process) or their lease expires (a
frozen process or an unplugged host):

- on the conductor's host every service of the other host goes `lost`, then `reattaching <n>` (after 1, 2, 4, 8, and 16
  s, then every 30 s): `build/pf --socket <socket> --no-autostart --json deploy status`;
- a campaign in flight ends by name within the lease: the master's stream carries `transport.peer_lost
  scope=subproblem:<id>; host=<h>; phase=readiness|reply; transition=not_alive`, and the application returns exit 9
  (the abort policy) or the block is priced locally (substitute);
- a submission made while the host has been gone longer than the Register's liveness window (30 s) ends with exit 8 at
  once, the excluded service named with its host;
- when the wire returns, the channel re-attaches at its next attempt with the service untouched and its stream
  replayed; a service that died meanwhile is restarted by name (`deploy restart <instance>`), never by itself.
  Check the path between the hosts with a TCP probe (`nc -z -w 3 <address> 22`), never with ping alone: a Windows host's
  network profile can change after a cable is pulled and refuse ping while TCP serves.

## Appendix A. Where this guide was proven

Nothing in this appendix is needed to install.

**A clean container, at the release commit.** A fresh copy of Canonical's Ubuntu 24.04.5 base image (`ubuntu-base`), run
as the root file system of a user namespace on a WSL2 host, with no access to any other tree or environment and the
host's network. It was given what a standard install has and the base image lacks: `sudo`, an ordinary user in the
`sudo` group, and the hosts file WSL writes. The site's installation page, which holds this guide's steps, was then run
command by command, as written, by that user, from a bundle of the development repository at the release commit,
`f0658f79`, with 16 processors and `-j5`: every step passed, the fast suite 676 of 676 (the six `cuopt` tests skipped
until section 11, then passed), and the radio station's first run answered `optimal`, `proven`, 7.0. The times of the
long steps are on the installation page.

**Two WSL2 hosts.** The optional parts were proven on two Windows 11 machines, each running Ubuntu 24.04 in WSL2 with
mirrored networking and the hosts-file lines of section 13.1, joined by a wired network. The first, which also ran the
clean container, runs WSL 2.6.3.0 (kernel 6.6.87.2) and Ubuntu 24.04.4, gives WSL 16 processors and 78 GiB of memory,
and has an RTX 5090 (driver 610.88, `CUDA UMD Version: 13.3`). The second has 15 GB of memory and an RTX 5070 Laptop
GPU. At the release commit the two-host lane `pf_e2e_lfl_two_host_k4` passed, and the 15 lanes labeled `remote`
passed with the second host given by `PF_REMOTE_PROFILE` (section 13.4).
