# Installation and startup

This page describes how to install and build PlasticFog, including optionally installing NVIDIA cuOpt. It also covers running the [fast suite](../glossary.md#fast-suite) (the unit tests and other short checks, which need one host and no GPU). It then leads you through a first solve. Every command can run as an ordinary user, except the lines that
begin with `sudo`.

The steps were followed as written at the [release
commit](../measurements.md#the-release-commit-and-the-tag), the commit on which the
measurements were made, in a clean Ubuntu 24.04 container: a fresh copy of
Canonical's Ubuntu 24.04 base image, run as an
ordinary user inside the Windows Subsystem for Linux 2 (WSL2) on a Windows 11
machine, that had never held the
source tree or its vendors. The same steps were also run on two
Windows 11 machines running Ubuntu 24.04 in WSL2. They have not been run on
Ubuntu installed directly on a machine (native Linux), although they are expected to work
there.

[The network](network.md) states what a host needs for its services to find one
another, and what two hosts need of each other. [Running the tests](tests.md)
shows how to list, read, and run any test.

## Before you start

**The operating system.** Ubuntu 24.04. On Windows 11, set up WSL2 first, as
described in the next section. Ubuntu 22.04 meets the build's minimum versions but has
not been tried. Ubuntu 18.04 is too old (its CMake does not meet the build's minimum requirements).

**When the installation is done.** The [fast suite](../glossary.md#fast-suite) passes. The fast suite consists of the unit tests and other short checks, which need one host and no GPU. On a host where
NVIDIA cuOpt cannot load (no NVIDIA GPU, or the optional cuOpt step not done),
the tests that need it report `Skipped`, not `Failed`.

**Disk.** About 12.4 GB for third party software, the repository, and its two build
trees, and 2.20 GB more for the optional cuOpt environment. On WSL2 the virtual disk
grows on the Windows drive during the install and does not shrink by itself.

**Memory and processors.** The builds below run five jobs (`-j5`); give them
more on a larger machine ([Known
issues](../known-issues.md#installation-and-the-build)). Of the two machines the steps were also proven on,
one has 15 GB of memory: it built the release commit and ran the services
that the [lanes](../glossary.md#lane) across two hosts placed on it.

**Network.** The steps fetch from GitHub and from the Ubuntu archive, and the
cuOpt step fetches from NVIDIA's package index.

**Time.** In the clean container, with five build jobs, the long steps took:

| step | time, s |
|---|---|
| OpenDDS 3.33.0, built | 397 |
| COIN-OR, built | 110 |
| the patched Decomposition for Integer Programming framework (DIP), built | 10 |
| HiGHS 1.15.1, built | 54 |
| PlasticFog's two build trees | 601 |
| the fast suite, 676 tests | 416 |
| cuOpt's package, fetched and installed (optional) | 33 |
| the six fast tests labeled `cuopt` (optional) | 19 |
| the first run, from the [conductor](../glossary.md#conductor)'s start to its stop | 4 |

The five builds in this table and the fast suite come to 1,588 s, about 26
minutes, of machine time; the downloads and the package installation come on
top of that.

**The repository and the release.** The source is in the public repository
`PlasticFog` on GitHub, at `https://github.com/stanmanwplan/PlasticFog`, which
also hosts this documentation. Anyone can clone it, and no GitHub account is
needed. The steps below clone it into the folder
`~/dev/repos/resolvium_foundational_framework`, and the folder keeps that name
because the guide's commands and the outputs kept from its runs use it. The
release is the tag `v0.2.0-pre`. Build the tag. The steps below check it out by
name. (See [The release commit and the
tag](../measurements.md#the-release-commit-and-the-tag) for how the tag's files
differ from those of the release commit.) The outputs that this page shows
under [The build](#the-build), [The fast suite](#the-fast-suite), and [Startup:
the first run](#startup-the-first-run) are of one run of the tag's files in the
clean container (measured on the tag). (See [Labels on other
pages](../measurements.md#labels-on-other-pages).)

## Windows 11: WSL2 first

On a Windows machine, Ubuntu runs inside WSL2 (the Windows Subsystem for Linux,
version 2). The lines in PowerShell boxes run on the Windows side, in a
PowerShell window opened as Administrator. On a machine that already runs
Ubuntu, skip this section.

**The machine can run WSL2.** Virtualization must be enabled in the firmware
(Task Manager, Performance, CPU: `Virtualization: Enabled`), and you need an
administrator account. Windows 11 Home serves.

**Install Ubuntu 24.04**, and restart when asked:

```powershell
wsl --install -d Ubuntu-24.04
```

The distribution's first start asks for a Linux user name and a password. That
user owns everything this page installs.

**Update WSL and confirm version 2:**

```powershell
wsl --update
wsl -l -v
```

The list shows the distribution with `VERSION` 2.

**Check the distribution's settings.** Inside Ubuntu, `cat /etc/wsl.conf`
should show `systemd=true` under `[boot]` and your user name under `[user]`.
Ubuntu 24.04 writes the file so on its first start. Only if it differs, edit it
with `sudoedit /etc/wsl.conf`, then run `wsl --shutdown` in PowerShell and
start Ubuntu again.

**Keep everything on the Linux file system**, under your home directory, never
under `/mnt/c`. WSL's default settings serve one host; [The network](network.md)
adds what two hosts need.

**For a GPU**, used only by the optional cuOpt step: install NVIDIA's current
driver for the GPU on the Windows side. Nothing NVIDIA is installed inside
Ubuntu; WSL passes the driver through.

## The vendor root

The commands use one variable, `VENDOR_ROOT`, for where the vendor sources and
installs go, and put the repository at
`~/dev/repos/resolvium_foundational_framework`. Set the variable in the shell
you install from; the environment script below sets it for every later shell.

```bash
export VENDOR_ROOT=$HOME/dev/vendor
```

Choose the vendor root before the vendor builds and keep it. The OpenDDS install
records the path of its source tree, and the build reads the Zimpl source tree
from a path under it.

## The packages

The packages are the compilers and make, CMake and Ninja, git, the tools the
vendor builds need (pkg-config, perl, bison, flex, patch, and wget), the
development packages of the three system libraries the programs link, Python
with its `jsonschema` module for the tests, and the small tools the test
harness calls: `bc`, and `ss` and `ip` from iproute2. A standard Ubuntu install
has some of these already; a minimal image has none of them.

```bash
sudo apt update
sudo DEBIAN_FRONTEND=noninteractive apt install -y build-essential cmake ninja-build git pkg-config perl bison flex patch libgmp-dev zlib1g-dev libsqlite3-dev python3 python3-jsonschema wget ca-certificates bc iproute2
```

Two more tools are optional. `tmux` is used only by `pf logs --terminal tmux`,
and netcat (`netcat-openbsd`) only by the checks between two hosts on
[The network](network.md).

Check the toolchain:

```bash
gcc --version | head -1 ; cmake --version | head -1 ; ninja --version ; python3 --version ; git --version ; bison --version | head -1 ; flex --version ; pkg-config --modversion sqlite3
```

Ubuntu 24.04 gives gcc 13.3.0, CMake 3.28.3, Ninja 1.11.1, Python 3.12.3, git
2.43.0, Bison 3.8.2, flex 2.6.4, and SQLite 3.45.1. The build needs CMake 3.22
or later and gcc (Clang 18 does not compile three of the tree's files). The
fast suite also needs version 4.0 or later of Python's `jsonschema`: Ubuntu
22.04's package is version 3.2, which lacks the validator that one fast test
uses (design; the guide states it).

## Names for the host's addresses

OpenDDS, the transport the services talk over, looks up the name of every IPv4
address of its host when a process starts. An address that no file names is
asked of the network's name service, which can take about 10 s for each
address. Every service then hangs in its start-up, and the tests fail on
registrations that time out. Check every IPv4 address the host holds, those of
the loopback interface included (under WSL2 it holds `10.255.255.254`):

```bash
for a in $(ip -4 -o addr show | awk '{print $4}' | cut -d/ -f1); do s=$(date +%s%N); n=$(getent hosts "$a" | awk '{print $2; exit}'); echo "$a ${n:-<no name>} $(( ($(date +%s%N) - s) / 1000000 )) ms"; done
```

The check passes when every address answers in a few milliseconds. On one host
the name it prints does not matter, and `<no name>` is a pass too. An address
that takes a second or more needs a line in `/etc/hosts`:
`sudo sh -c 'echo "<address> <a name for it>" >> /etc/hosts'`, with the address
the check printed and a name of your choice. Then run the check again. WSL2 with mirrored networking gives
Ubuntu the Windows machine's own addresses, which the hosts file WSL writes does
not name; there, name them before anything else. [The network](network.md) gives
the form two hosts need.

Make the directories:

```bash
mkdir -p ~/dev/repos "$VENDOR_ROOT/install" "$VENDOR_ROOT/src" ~/dev/tools
```

## The repository

Clone it from GitHub:

```bash
git clone https://github.com/stanmanwplan/PlasticFog.git ~/dev/repos/resolvium_foundational_framework
```

Then check out the release, the tag:

```bash
cd ~/dev/repos/resolvium_foundational_framework && git switch --detach v0.2.0-pre
```

Build from a git checkout like this one. The build stamps
every program with its commit, and the checks below compare those stamps. A tree
without `.git`, such as an archive of the source, still builds, but every program
then reports the stamp `unknown`: the check that every program names one commit
cannot pass, and two such builds on two hosts cannot be told apart. The fast tests
that list the tree's files through git fail in such a tree.

## The vendor builds

Four vendors are built from source, each at a pinned version, outside the
repository. They can be built in any order.

**A step done, and a step again.** Each vendor's check, and the build's, says
whether that step is complete: a step whose check prints what this page says
need not be run again. A `git clone` fails into a directory that exists:
remove the directory, or skip the clone, before running it again. After a
later checkout of the repository, run [The build](#the-build) again,
`refresh.sh` included, and the fast suite. The vendors are pinned on this page
and do not move with the repository, except the patched DIP, which is built
again when the repository's `vendor_patches/dip/` changes.

### OpenDDS 3.33.0

OpenDDS is the transport: the implementation of the Data Distribution Service
(DDS) standard that the services talk over. Fetch it at its tag, configure,
build, and install:

```bash
git clone https://github.com/OpenDDS/OpenDDS.git "$VENDOR_ROOT/opendds"
cd "$VENDOR_ROOT/opendds" && git checkout v3.33.0 && git submodule update --init tools/rapidjson
```

```bash
cd "$VENDOR_ROOT/opendds" && ./configure --prefix="$VENDOR_ROOT/install/opendds"
```

```bash
cd "$VENDOR_ROOT/opendds" && make -j5 && make install
```

The configure downloads ACE and TAO, the libraries OpenDDS stands on. The build
is the longest step of the install. Check it, and keep the source tree: the
install cannot be moved, and the PlasticFog build runs tools from
`$VENDOR_ROOT/opendds`.

```bash
grep -h -E '#define (OPENDDS|ACE|TAO)_VERSION "' "$VENDOR_ROOT"/install/opendds/include/{dds,ace,tao}/Version.h
ls "$VENDOR_ROOT/install/opendds/share/cmake/OpenDDS/OpenDDSConfig.cmake" "$VENDOR_ROOT/install/opendds/bin/DCPSInfoRepo"
```

It prints `OPENDDS_VERSION "3.33.0"`, `ACE_VERSION "6.5.22"`,
`TAO_VERSION "2.5.22"`, and both files.

### COIN-OR with the patched DIP

COIN-OR supplies the decomposition framework DIP and the solvers CLP, CBC, and
SYMPHONY, the default pricing engine. PlasticFog links DIP 0.95.1 with one patch of its own, which lets a
master ask all of its children for prices in one call. The unpatched libraries
go to one prefix and the patched DIP to a second, which the build reads.

The patched DIP is required: the product prices only through the one call
that the patch adds. It is built under the vendor root, in a prefix of its
own, `$VENDOR_ROOT/install/coin-dip-batch`. A DIP installed elsewhere on the
machine is neither changed nor used, by the build or by a program started from
a shell that has read the environment script: the script names that prefix for
the build (`COIN_OR_INSTALL_DIR`) and sets `LD_LIBRARY_PATH` outright, with
that prefix's libraries ahead of OpenDDS's. In a shell that has not read the
script, the configure stops at OpenDDS, before it reaches COIN-OR (`Could not
find a package configuration file provided by "OpenDDS"`). Where the prefix
holds a DIP without the patch, the configure passes and the build stops at
`pf_DecompApp.h`, whose `solveRelaxedAll` is `marked ‘override’, but does not
override`. A program started from a shell whose `LD_LIBRARY_PATH` names
another DIP first loads that one, and the loader only warns:
`` Symbol `_ZTV9DecompApp' has different size in shared object ``.

Get `coinbrew`, COIN-OR's build script, at a pinned commit, then fetch and build
DIP and what it depends on:

```bash
mkdir -p "$VENDOR_ROOT/coin-or" && cd "$VENDOR_ROOT/coin-or" && git clone https://github.com/coin-or/coinbrew.git coinbrew-src
git -C "$VENDOR_ROOT/coin-or/coinbrew-src" checkout --detach 50539b4ea785cb2088366dc7f26930ec5c5b4546
cp "$VENDOR_ROOT/coin-or/coinbrew-src/coinbrew" "$VENDOR_ROOT/coin-or/coinbrew" && chmod +x "$VENDOR_ROOT/coin-or/coinbrew"
```

```bash
cd "$VENDOR_ROOT/coin-or" && ./coinbrew fetch Dip@0.95.1 --no-prompt
```

```bash
cd "$VENDOR_ROOT/coin-or" && ./coinbrew build Dip --prefix="$VENDOR_ROOT/install/coin-or" --parallel-jobs 5 --tests none --no-prompt
```

```bash
for p in coinutils osi clp cgl cbc alps symphony dip; do printf '%s ' $p; PKG_CONFIG_PATH="$VENDOR_ROOT/install/coin-or/lib/pkgconfig" pkg-config --modversion $p; done
```

The check prints `coinutils 2.11.13`, `osi 0.108.12`, `clp 1.17.11`,
`cgl 0.60.10`, `cbc 2.10.13`, `alps 1.5.12`, `symphony 5.6.19`, and
`dip 0.95.1`.

Apply the patch. The script decides by the checksums of the three files it
changes, and refuses a tree that is neither untouched nor already patched:

```bash
~/dev/repos/resolvium_foundational_framework/vendor_patches/dip/apply.sh "$VENDOR_ROOT/coin-or/Dip"
sha256sum "$VENDOR_ROOT"/coin-or/Dip/Dip/src/{DecompApp.h,DecompAlgo.h,DecompAlgo.cpp}
```

The three sums are `b74e2702a60b1c22aee5cee85f8c84ac7551d78612bae2b5480d70d832e6310a`,
`07b6b79c5bf1942c4eca2da4f7b515d382d4ff32b30786b92f4fb9c78da5407f`, and
`3a2f6323872d12b21962a751da102ea7b18633ab515fecca16219705998ad068`.

Build the patched DIP into the second prefix, then fill that prefix with links
to everything else:

```bash
mkdir -p "$VENDOR_ROOT/coin-or/build-batch/Dip" && cd "$VENDOR_ROOT/coin-or/build-batch/Dip"
"$VENDOR_ROOT/coin-or/Dip/Dip/configure" --disable-dependency-tracking --disable-option-checking --prefix="$VENDOR_ROOT/install/coin-dip-batch" --with-coin-instdir="$VENDOR_ROOT/install/coin-or"
make clean && make -j5 && make install
```

```bash
BATCH_PREFIX="$VENDOR_ROOT/install/coin-dip-batch" ; PRISTINE="$VENDOR_ROOT/install/coin-or"
cd "$PRISTINE" && find . \( -type f -o -type l \) -printf '%P\n' | while IFS= read -r rel; do if [ -e "$BATCH_PREFIX/$rel" ] || [ -L "$BATCH_PREFIX/$rel" ]; then continue; fi; mkdir -p "$BATCH_PREFIX/$(dirname "$rel")"; ln -s "$PRISTINE/$rel" "$BATCH_PREFIX/$rel"; done
```

```bash
ls -l "$VENDOR_ROOT/install/coin-dip-batch/lib/libDecomp.so.1.7.1" "$VENDOR_ROOT/install/coin-dip-batch/lib/libCbc.so.3"
nm -D --defined-only "$VENDOR_ROOT/install/coin-dip-batch/lib/libDecomp.so.1.7.1" | grep -c solveRelaxedAll
```

The check shows `libDecomp.so.1.7.1` as a real file, `libCbc.so.3` as a link
into the first prefix, and the count `1`; an unpatched library gives `0`.

### HiGHS 1.15.1

HiGHS is a solver, linked into the programs. The tree's own script fetches it
at its pinned commit and builds it:

```bash
~/dev/repos/resolvium_foundational_framework/tests/tools/highs_vendor.sh
```

```bash
grep -h -E 'HIGHS_VERSION_(MAJOR|MINOR|PATCH)|HIGHS_GITHASH' "$VENDOR_ROOT/install/highs/include/highs/HConfig.h" ; ls "$VENDOR_ROOT/install/highs/lib/libhighs.a"
```

The check prints `HIGHS_GITHASH "04024d701f"`, the version 1, 15, 1, and the
library.

### Zimpl

Zimpl is the modeling language the models are written in. PlasticFog compiles
models in its own processes through the Zimpl library, and one path also uses
the Zimpl command line, so both are built, from one pinned commit:

```bash
git clone https://github.com/scipopt/zimpl.git "$VENDOR_ROOT/src/zimpl-lib"
cd "$VENDOR_ROOT/src/zimpl-lib" && git checkout c3f9d4debe2d806ed98c6204b24744d1ab3be2f8
cd "$VENDOR_ROOT/src/zimpl-lib" && cmake -S . -B build-lib -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$VENDOR_ROOT/install/zimpl-lib"
cd "$VENDOR_ROOT/src/zimpl-lib" && cmake --build build-lib -j5 && cmake --install build-lib
```

```bash
git clone https://github.com/scipopt/zimpl.git "$VENDOR_ROOT/zimpl"
cd "$VENDOR_ROOT/zimpl" && git checkout c3f9d4debe2d806ed98c6204b24744d1ab3be2f8 && make OPT=opt
mkdir -p "$VENDOR_ROOT/install/zimpl/bin" && cp "$VENDOR_ROOT/zimpl/bin/zimpl-3.8.0.linux.x86_64.gnu.static.opt" "$VENDOR_ROOT/install/zimpl/bin/zimpl"
```

```bash
"$VENDOR_ROOT/install/zimpl/bin/zimpl" -V ; ls "$VENDOR_ROOT/install/zimpl-lib/lib/libzimpl-pic.a" "$VENDOR_ROOT/src/zimpl-lib/src/zimpl/xlpglue.c"
```

The check prints `3.8.0` and both files.

## The environment script

One script tells every shell where the vendors are. Copy the tree's template
into place:

```bash
cp ~/dev/repos/resolvium_foundational_framework/docs/design/env_foundational_framework.template.sh ~/dev/tools/env_foundational_framework.sh
```

The script's first line sets `VENDOR_ROOT` to `$HOME/dev/vendor` when it is not
already set; if you chose another root, write yours there.

**What it does to every shell.** Read it before you enable it. Every shell that
reads it gets these changes, and so does every program that shell starts:

- `LD_LIBRARY_PATH` is set, not added to. A value your shell had before is
  replaced by the vendors' library directories (COIN-OR, OpenDDS, and Zimpl).
- `PATH` gains two directories at its front, the OpenDDS tools and the Zimpl
  command line, once for each time the script is read.
- Eleven variables, `VENDOR_ROOT`, `DDS_ROOT`, `ACE_ROOT`, and `TAO_ROOT` among
  them, name the vendor installs for the build.
- The two cuOpt lines stay commented out until the optional cuOpt step. Once
  enabled, `LD_PRELOAD` loads a CUDA runtime library into every program the shell
  starts, not only PlasticFog's, and both lines name a `python3.12` directory; a
  host whose Python is another version changes that part.

If you would rather keep these changes out of your everyday shells, skip the next
step and read the script by hand (`source ~/dev/tools/env_foundational_framework.sh`)
in the shells you use for PlasticFog. To enable it in every new shell, have
`~/.bashrc` read it, then open a new shell:

```bash
echo '[ -f ~/dev/tools/env_foundational_framework.sh ] && source ~/dev/tools/env_foundational_framework.sh' >> ~/.bashrc
```

Every later command assumes a shell that has read the script.

## The build

Configure the two build trees. `build/` holds the product; `build-tests/` adds
the unit tests and the test tools.

```bash
cd ~/dev/repos/resolvium_foundational_framework && cmake --preset ubuntu-cli-debug && cmake --preset ubuntu-tests
```

Both presets make debug builds. The measurements of
[Results](../measurements.md) used a release build ([The release
build](../measurements/method.md#the-release-build)). Build both, and stage the
services: `refresh.sh` copies the five service programs into the directories
they are run from.

```bash
cd ~/dev/repos/resolvium_foundational_framework && cmake --build build -j5 && ./refresh.sh && cmake --build build-tests -j5
```

The build prints nine compiler warnings and no error. The nine come from two
places in the tree's own code, each compiled into several programs: a loop in
`pf_DecompApp.cpp` (`-Wrange-loop-construct`) and a reference in
`pf_ClientRules.h` (`-Wdangling-reference`) ([Known
issues](../known-issues.md#installation-and-the-build)). Check that the programs load and that each answers with the commit
the tree was built at:

```bash
cd ~/dev/repos/resolvium_foundational_framework && for b in build/pf_App build/pf_RegService build/pf_OvrService build/pf_RmpService build/pf_SubService; do printf '%s %s\n' $b "$(ldd $b | grep -c 'not found')"; done
command -v DCPSInfoRepo zimpl opendds_idl
```

```bash
cd ~/dev/repos/resolvium_foundational_framework && for b in pf_App pf_RegService pf_OvrService pf_RmpService pf_SubService pf_Conductor pf pf_Launch; do build/$b --version; done; git rev-parse --short=7 HEAD
```

The first check prints `0` for each of the five programs, and three paths under
the vendor root. The second prints nine lines that name one commit, the tag's.

**The `pf` command.** The pages run the [workbench](../glossary.md#workbench)'s command, `pf`, by its path,
`build/pf`, and give every command from the repository's root, as below. To type
`pf` alone, put `build/` on your `PATH`; nothing on these pages needs it.

## The fast suite

The tests are registered with CTest. The fast suite is every test that is not
an end-to-end [lane](../glossary.md#lane); it needs no second host and no GPU.
Most fast tests check rules and units inside one process, and a passing fast
suite says that they hold on this host. Some start the product's programs
themselves, among them four that carry the label `distributed`: three run a
small [constellation](../glossary.md#constellation), and one a conductor. The
first run below is what shows the services working together here, and
[Running the tests](tests.md) runs a lane.
List what is registered, then run the fast suite:

```bash
cd ~/dev/repos/resolvium_foundational_framework && for sel in "" "-LE lane" "-L cuopt"; do ctest --test-dir build-tests $sel -N | tail -1; done
```

```bash
cd ~/dev/repos/resolvium_foundational_framework && ctest --test-dir build-tests -LE lane
```

The list prints `Total Tests: 886` for everything, `Total Tests: 676` for the
fast suite, and `Total Tests: 24` for the tests labeled `cuopt`. The fast suite
ends with `100% tests passed, 0 tests failed out of 676`. Run one suite at a time
on a host: the tests take network ports.

### What a host without a GPU sees

Where cuOpt cannot load, the fast suite still ends
`100% tests passed, 0 tests failed out of 676`. Below that line CTest lists the
six fast tests labeled `cuopt` under `The following tests did not run`, each
marked `(Skipped)`: CTest counts a skipped test as passed, and names it. A
skipped test is never a failed one.

## cuOpt on an NVIDIA GPU host (optional)

NVIDIA cuOpt is a GPU solver. PlasticFog does not need it to build: an
[engine](../glossary.md#engine) opens the cuOpt library at run time by the path
the environment names, and a test labeled `cuopt` runs only where the library
loads and a GPU answers. A host without an NVIDIA GPU skips this section.

The GPU must answer, and its driver must support CUDA 13.0 or later:

```bash
nvidia-smi --query-gpu=name,driver_version --format=csv,noheader
nvidia-smi | grep -o 'CUDA[A-Z ]*Version: *[0-9.]*'
```

The first line names the GPU and its driver. The second names the highest CUDA
level the driver supports, which must read 13.0 or later. Newer drivers label it
`CUDA UMD Version` and older ones `CUDA Version`. On WSL2 a driver of the 580
series or newer serves.

Make a Python environment and install the cuOpt package at the version the tree
is pinned to:

```bash
sudo apt install -y python3-venv
python3 -m venv ~/dev/venvs/cuopt
~/dev/venvs/cuopt/bin/pip install --extra-index-url=https://pypi.nvidia.com libcuopt-cu13==26.8.0
```

Uncomment the two lines `PF_CUOPT_LIB` and `LD_PRELOAD` in
`~/dev/tools/env_foundational_framework.sh` (what they do to every shell is said
above), open a new shell, and check that both files exist:

```bash
ls -l "$PF_CUOPT_LIB" "$LD_PRELOAD"
```

Then the six fast tests labeled `cuopt` run rather than skip:

```bash
cd ~/dev/repos/resolvium_foundational_framework && ctest --test-dir build-tests -L cuopt -LE lane
```

Each reports `Passed`. The other 18 tests labeled `cuopt` are lanes; they run in
the full suite ([Running the tests](tests.md)).

## Installing with Claude Code

Claude Code is Anthropic's coding assistant, run in a terminal. The source tree
carries a prompt for it, `docs/install/INSTALL_WITH_CLAUDE_CODE.md`, which asks
it to take the machine through the repository's detailed install guide. That
guide holds the same steps as this page, with more detail. The prompt's text is
below, so that you can use it before you have the repository.

**What the prompt asks of the assistant.** It asks it to check the machine (the
release, whether it is WSL2, the processors, memory, free disk, and whether a
GPU answers); to get the repository by the route you choose; to read the guide
and check which of its steps the machine already satisfies; to follow the rest
in order, running each check the guide gives; to run the fast suite; and to
report what was installed where, each step's outcome, and every difference from
the guide it saw.

**What it will ask you.** Where the repository comes from, the vendor root if
you want another, the number of build jobs, and whether to include the optional
parts (cuOpt, the sanitizer builds, the full suite).

**What you will be asked to approve.** The assistant shows each command that
changes the machine and waits for your yes. You will see:

- `sudo` lines, which you type yourself: the packages, and a line added to
  `/etc/hosts` for each of the host's addresses that answers slowly by name;
- the directories under `~/dev`, the clone, and the vendor downloads and builds.
  Approving a build approves what it downloads and runs: ACE and TAO, the COIN-OR
  sources, HiGHS, Zimpl, and, if you choose it, the cuOpt package from NVIDIA's
  index;
- the environment script and the line it adds to `~/.bashrc` (what that does to
  every shell is said above);
- the build of the tree and the fast suite. The suite starts PlasticFog's
  services on this machine and takes network ports while it runs.

**What stands behind those promises.** The prompt's rules are instructions to the
assistant, not a mechanism. What holds them is the assistant following its
instructions, and Claude Code's own permission prompt, which asks before it runs
a command unless you have told it not to ask. Read each command before you
approve it.

**What it reads, and where it goes.** The assistant reads files to check what is
installed. The prompt asks it to read only the guide's locations, but nothing
outside the prompt enforces that. Everything the session shows the assistant,
including command output, is sent to Anthropic's model service.

**Its time.** The prompt estimates about an hour on an eight-core machine, most
of it compiling. It was followed on an earlier build in a second clean container,
every change proposed and approved, and it ended where this page ends: the fast
suite passing.

To use it, install Claude Code as its own setup page,
<https://code.claude.com/docs/en/setup>, says (it needs an Anthropic account).
On Windows, install it inside the WSL distribution, where PlasticFog is built,
and not in Windows itself. Start it in a terminal on the machine, and paste the
text below.

??? note "The prompt's text"

    You are installing PlasticFog on this machine by following its install guide, `docs/design/install_from_scratch.md`
    in the PlasticFog repository. Once the repository is on this machine, the guide is the authority: read it whole before
    you change anything else, follow its order, and use its commands. Do not restate it to me; tell me where you are in it.

    How you work:

    1. **Nothing changes without my yes.** Before any command that changes this machine -- a package, a directory, a
       clone, a configure or build, a line added to a file such as `~/.bashrc`, and any run of a test suite or of a test
       (the tests start services and take network ports) -- show me the exact commands, say what they change and how long
       they will take, and wait for my answer. Reading, listing, and checking need no approval. One approval covers the
       commands you showed, nothing more.
    2. **Never run `sudo` yourself.** Lines that need it are mine to run. Show me each such line and ask me to run it in
       this session by typing it after `! ` (for example `! sudo apt update`); then check its result yourself.
    3. **Check before you propose.** For every step of the guide, first check whether the machine already satisfies it
       (a package installed, a vendor prefix present at the version the guide pins, a file already in place). Report a
       satisfied step in one line and move on; never rebuild what is already right.
    4. **Ask me for what only I know or can do:** the vendor root if I want one other than the guide's default, whether to
       include the optional parts (the GPU engine cuOpt, the sanitizer builds, the full suite with its end-to-end lanes), and
       any step the guide marks as needing the machine's owner (a Windows-side action, a firewall rule).
    5. **Long commands run in the background**, with their output in a log file under `~/pf_install_logs/`; tell me the
       file and report progress at natural points rather than streaming output.
    6. **When a step fails,** stop, show me the last lines of its output and the log path, say what you think went wrong
       and what you propose, and wait. Do not edit the repository's sources or the guide to get past a failure, and do not
       skip a step silently. If the guide is wrong for this machine, say exactly where, and propose the smallest change
       to the commands we run; the fix to the guide is for its maintainers.
    7. **Stay inside the guide's locations.** Never push, and never delete anything you did not create in this session.
       Write only in the locations the guide names (the repository, the vendor root, `~/dev/tools`, `~/.bashrc`, the cuOpt
       environment if I choose it) and in the log directory `~/pf_install_logs/`. Read only what the steps need: those
       locations, `/etc/os-release`, `/etc/hosts`, `/etc/wsl.conf`, the package list, and the output of the guide's checks.
       Do not read my other files, my credentials, my keys, or my shell history.

    The order:

    1. **Check the machine** and report in one short table: the OS release (`/etc/os-release`), whether this is WSL2 or a
       native install, the CPU count, memory, free disk under `$HOME`, and whether `nvidia-smi` answers. The guide is
       proven on Ubuntu 24.04 in WSL2. On native Ubuntu 24.04, or on any other release, tell me what you found and that it
       is not proven, and ask before you go on; on a release older than 22.04, stop.
    2. **Get the repository** to `~/dev/repos/resolvium_foundational_framework` (the guide's location), by cloning
       `https://github.com/stanmanwplan/PlasticFog.git`, and check out the release, the tag `v0.2.0-pre`, unless I name
       another commit or branch. On a machine without `git` or without `ca-certificates`, those two packages come first (a
       sudo line for me). These are the only changes before the guide: then read the install guide from the clone, whole.
    3. **Check what the guide asks of this machine** -- which of its packages are installed, whether any vendor install
       it names is already present at its pinned version, whether its environment script and `~/.bashrc` line exist -- and
       **agree the choices with me:** the vendor root, the job count for the builds (the guide's default unless the machine
       has fewer cores), and the optional parts.
    4. **Follow the guide's steps in its order:** the packages, the vendor builds (OpenDDS; COIN-OR with the patched Decomposition for Integer Programming
       framework, DIP; HiGHS; Zimpl), the environment script and its line in `~/.bashrc` (say what it does to every shell, as the guide
       gives it, before you ask), the configure and build of the tree, and the checks the guide gives after each part.
       Run each check the guide gives and compare what you see with what it says to expect; tell me of every difference,
       even a harmless one.
    5. **Run the fast suite** exactly as the guide gives it, in the background, once I have approved it, and wait for it
       to finish.
    6. **The optional parts I chose**, each as the guide gives it.
    7. **Report:** what was installed where (with versions), each step as done, already satisfied, skipped by my choice, or
       failed; the fast suite's last lines (`N% tests passed, F tests failed out of T`) and, for any failed test, its name
       and the log that shows why; the time each long step took; and the differences from the guide you noted, each with
       the guide's section and the output that differed.

## Startup: the first run

This part runs one problem on one host and reads its answer. It takes about ten
minutes, most of it reading. The commands use the
[workbench](../glossary.md#workbench): the `pf` command and the conductor it
starts. They are written for a first pass, on a machine where the conductor's
home, `~/.plasticfog`, does not exist yet.

The problem is small enough to solve by hand. A community radio station runs two
studios off one night engineer, who gives the building 5 hours a night. Each
studio broadcasts in one of two formats. Studio A live costs 2 and takes 4
engineer-hours, taped costs 6 and takes 2; studio B live costs 3 and takes 4,
taped costs 5 and takes 1. Of the four pairs, two need more than 5 hours. The
cheaper of the other two is A live with B taped, at a cost of 7.

The [problem definition](../glossary.md#problem-definition) is in the source tree
at `examples/radio_station/radio_spawn.problem.json`, with its two Zimpl models
and three data files beside it. The station is the
[master](../glossary.md#master) and holds the one row the studios share; each
studio is a [leaf](../glossary.md#leaf).

### A place for the run

Give the commands of this part from the repository's root:

```bash
cd ~/dev/repos/resolvium_foundational_framework
```

The application writes into the directory it runs in, and the conductor copies
each service it starts from the directories beside the application's: the [Register](../glossary.md#the-register) (`reg`), the OverallProblem [service](../glossary.md#service) (`ovr`), one master
(`rmp`), and three leaves (`sub1` to `sub3`). Copy all seven out of the
repository, so that nothing a run writes lands in the source tree, and give the
application's copy a DDS domain:

```bash
mkdir -p ~/pf-first && cp -a app reg ovr rmp sub1 sub2 sub3 ~/pf-first/ && echo 440 > ~/pf-first/app/pf_Domain_Id.ini
```

A DDS domain is a number that keeps one set of services apart from another on
the same network. The commands here use domain 440 and port 12540; choose others
if something on your network already uses them. The conductor writes the domain
into each service's copy itself.

### The conductor

The conductor is a background process that keeps the catalog of problem
definitions, starts and stops services, and runs submissions. `pf` starts one
when none is running, and passes it the options it was given. Give it the copied
application directory, the domain, and a port, and ask it whether it is there:

```bash
build/pf --app-dir ~/pf-first/app --domain 440 --inforepo-port 12540 ping
```

It answers `pong`, with its process id, its socket, its catalog, the
application directory, and `domain 440 / inforepo port 12540`. The port is for
the repository form of discovery, which suits one host
([The network](network.md)).

### The problem, imported

```bash
build/pf spec import examples/radio_station/radio_spawn.problem.json
```

The conductor stores the definition and its files in its catalog and answers
`imported radio_station.spawn@1`: the application's name and its revision. Each
import of a changed definition makes the next revision, `@2`, `@3`, and so on;
on a later pass, use the revision your import printed in the commands that
follow.

### The services, started

A deployment is the set of services one problem needs. Look at the plan, then
start it:

```bash
build/pf deploy plan radio_station.spawn@1
```

```bash
build/pf deploy start radio_station.spawn@1
```

`plan` prints what `start` will do, and does nothing: five services to start,
each with the sign of its readiness and a deadline for it. `start` starts them,
with the discovery repository's process before them, and prints each process
it owns:

```
deployment radio_station.spawn-r1-30.1-87aa1a8d
  owned      6
  discovered 0
  ready  inforepo  infoRepo  pid 34
  ready  reg  register  pid 41
  ready  ovr  overallProblem  pid 51
  ready  rmp  priceMaster  pid 61
  ready  sub1  priceSubproblem  pid 71
  ready  sub2  priceSubproblem  pid 80
```

The name of the deployment and the process ids will differ on your machine.
`ready` means the service registered within its deadline.

### One run

```bash
build/pf run radio_station.spawn@1 --wait 120
```

The run submits the problem to the deployment's services, its
[constellation](../glossary.md#constellation), and waits for the answer:

```
run radio_station.spawn-r1-30.1
  status       optimal / proven
  objective    7.0
  exit         0
  results      /home/user/.plasticfog/runs/radio_station.spawn-r1-30.1/results.json
  correlation  radio_station_spawn@r1.224677cbf88e-1012.5d42628c8f0187fa
```

### The results document, read

The [results document](../glossary.md#results-document) is the file the run
names on its `results` line. Read its main fields, with that path in place of
`<results>`:

```bash
grep -E '"(status|proofStatus|contract|objectiveValue|bestBound|gap|rounds)"' <results>
```

```
    "bestBound": 7.0,
    "gap": 0.0,
    "objectiveValue": 7.0,
    "rounds": 0,
    "status": "optimal",
  "proofStatus": "proven",
```

The answer is optimal at 7.0, and proven: the bound equals the objective, so
the gap is 0, and the proof came at [round zero](../glossary.md#round-zero), before the first pricing round
(`rounds` is 0). There is no `contract` line: an answer proved under
conditions names them in a `contract` field, and this one rests on none. The 7
is studio A live and studio B taped. [What an answer
says](../guide/workbench.md#what-an-answer-says) reads this answer's
diagnostics, and two other answers.

### The topology file

Beside the results document the application wrote the
[topology file](../glossary.md#topology-file):

```bash
python3 -m json.tool <results>.topology.json | head -40
```

It lists the three nodes (`station`, `studio_a`, and `studio_b`), each with its
role, its method, its engine, and the id of the service it was placed on. A
command to a running problem names a node of this file.

### Stopping

```bash
build/pf deploy stop
```

```bash
build/pf conductor stop
```

`deploy stop` drains each process the deployment started and prints how each
exited; `conductor stop` answers `conductor <pid> is stopping`. It returns when
the conductor has agreed to stop, a moment before it has gone. Wait two
seconds before the next `pf` command: that command starts a new conductor, and
one started in that moment can find the old conductor's lock and fail. The new
conductor takes the options its command gives, and only those, so give the
application directory, the domain, and the port again, as the first command
did; a conductor started without them has none (`pf ping` shows an empty
application directory and domain 0). A conductor serves one deployment in its
life: to deploy again, stop it, and let the next command start another.

### What stays on disk

A run's own files stay under `~/.plasticfog/runs/<run>`: the results document,
the topology file, the application's log, and the definition as it was run. A
deployment's copies of the services, with their programs and logs, stay under
`~/.plasticfog/runs/deploy-<deployment>`, about 335 MiB for this one, as
`du -sh` prints it.
Nothing removes them. When no conductor is running, remove the deployments you
no longer need:

```bash
du -sh ~/.plasticfog/runs/deploy-*
```

Remove one with `rm -rf ~/.plasticfog/runs/deploy-<deployment>`, the name `du`
printed.

[Your first problem](first-problem.md) goes on from here: how this problem was
written, and the checks a definition passes before it is submitted. The
[Workbench reference](../guide/workbench.md) lists every command, and
[Known issues](../known-issues.md) lists what the release does that a user may
not expect.
