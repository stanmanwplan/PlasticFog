# Third-party notices

PlasticFog is Copyright (c) 2026 by Stan Stringfellow. Its own files are licensed under the Eclipse Public
License 2.0 (EPL-2.0), and `LICENSE` holds its text.

The parts below were written by others and keep their own licenses. Each entry names the part, its license,
and where the license's text is.

Where an entry names a part's own source tree, `$VENDOR_ROOT` is the folder that the install guide builds the parts
in.

## In this source tree

1. **Code from DIP (Decomposition for Integer Programming) 0.95.1, a project of the Computational Infrastructure for
   Operations Research (COIN-OR), in `pf_AlpsDecompModel.h`.** Copies of `AlpsDecompTreeNode::process()` and
   `AlpsDecompModel::fathomAllNodes()`, with PlasticFog's changes marked. Copyright (C) 2002-2019, Lehigh University,
   Matthew Galati, Ted Ralphs. License: the Eclipse Public License 1.0, as received. Text: `LICENSES/EPL-1.0.txt`,
   which is DIP's own `Dip/LICENSE` (`$VENDOR_ROOT/coin-or/Dip/LICENSE`).
2. **The DIP batch-pricing patch, `vendor_patches/dip/`.** A change to DIP 0.95.1's `Dip/src/DecompApp.h`,
   `DecompAlgo.h`, and `DecompAlgo.cpp`, applied by `apply.sh`. License: DIP's license, the Eclipse Public License
   1.0, as received. Text: `LICENSES/EPL-1.0.txt`.
3. **Code from Zimpl in `pf_zimpl/pf_ZimplBridgeGlue.c`.** `zpl_add_parameter()` of `zimpllib.c` at commit `c3f9d4d`,
   between the lines `BEGIN TRANSCRIPTION` and `END TRANSCRIPTION`. Copyright (C) 2005-2026 by Thorsten Koch. The file
   as a whole is distributed under the GNU Lesser General Public License, version 3 or any later version: the
   transcribed block is Zimpl's, and the rest of the file is PlasticFog's and is offered under the same license. Text:
   `LICENSES/LGPL-3.0-or-later.txt`, with `LICENSES/GPL-3.0-or-later.txt`, the GNU General Public License version 3,
   to which it adds permissions.
4. **NGraph++ 4.2, `ngraph.hpp` and `set_ops.hpp`.** Developed at the National Institute of Standards and Technology
   (NIST) by employees of the Federal Government; not subject to copyright protection in the United States (title 17,
   section 105, of the United States Code) and in the public domain. Text: the notice in `ngraph.hpp`, lines 1-18;
   `set_ops.hpp` carries none.

## Linked into PlasticFog's programs when you build them

5. **OpenDDS 3.33.0.** License: the OpenDDS license (Object Computing, Inc.). Text: `LICENSE` in OpenDDS's source
   (`$VENDOR_ROOT/opendds/LICENSE`).
6. **The ADAPTIVE Communication Environment (ACE) 6.5.22 and The ACE Object Request Broker (TAO) 2.5.22**, which
   OpenDDS's configure downloads. License: the Distributed Object Computing (DOC) software license; TAO's files derived
   from code by SunSoft, and TAO's compiler for the Interface Definition Language (IDL), also carry Sun Microsystems'
   notice. Text: `ACE_wrappers/COPYING`, `ACE_wrappers/TAO/COPYING`, `TAO/COPYING.sun`, `TAO/LICENSE.sun`, and
   `TAO/TAO_IDL/COPYING.sun` in OpenDDS's tree.
7. **RapidJSON**, a library for JavaScript Object Notation (JSON), which OpenDDS's checkout brings as a submodule
   (`tools/rapidjson`). Its license file names three parts, and only the first is compiled into anything here. Its
   own code, under the MIT License, lives in its headers (`include/rapidjson/`); the install guide's build of OpenDDS
   turns it on, and it is compiled into OpenDDS's main library, `OpenDDS_Dcps`, and, through OpenDDS's headers, into
   PlasticFog's programs that use OpenDDS. The other four OpenDDS libraries that PlasticFog links hold none of it. The
   msinttypes part, two headers (`include/rapidjson/msinttypes/`) under the three-clause Berkeley Software
   Distribution (BSD) license, is included only when Microsoft's compiler is older than Visual Studio 2013; this build
   includes the system's `stdint.h` and `inttypes.h` in its place, so it is compiled into nothing. The json.org and
   JSON_checker parts, under the JSON License, are the folder `bin/jsonchecker/`, which the license file names as the
   only code under that license: the 36 JSON documents of JSON_checker's test suite and a readme, which only
   RapidJSON's own unit tests read. Neither OpenDDS's build nor PlasticFog's compiles or reads them. Text:
   `tools/rapidjson/license.txt` in OpenDDS's tree.
8. **DIP 0.95.1** (patched, entry 2). License: the Eclipse Public License 1.0. Text: `Dip/LICENSE`, the same file as
   `LICENSES/EPL-1.0.txt`.
9. **Alps (the Abstract Library for Parallel Search) 1.5.12.** License: the Eclipse Public License 1.0. Text:
   `Alps/Alps/LICENSE`.
10. **The COIN-OR Branch and Cut solver (Cbc) 2.10.13, the Cut Generation Library (Cgl) 0.60.10, the COIN-OR Linear
    Programming solver (Clp) 1.17.11, CoinUtils 2.11.13, the Open Solver Interface (Osi) 0.108.12, and SYMPHONY
    5.6.19.** License: the Eclipse Public License 2.0 by each project's root `LICENSE`, and 1.0 by the `LICENSE` in
    each project's source folder (for example `Cbc/LICENSE` and `Cbc/Cbc/LICENSE`). Text: those files.
11. **HiGHS 1.15.1**, linked statically. License: the MIT License. Text: `LICENSE.txt` in HiGHS's source, which
    `tests/tools/highs_vendor.sh` copies to `$VENDOR_ROOT/install/highs/share/highs/LICENSE.txt`. Inside the library:
    pdqsort (the zlib license, `extern/pdqsort/license.txt`) and the reader of linear programming (LP) files (the MIT
    License, `highs/io/filereaderlp/LICENSE`).
12. **The Zimpl library 3.8.0 (commit `c3f9d4d`)**, linked statically, with ten of its source files compiled into
    PlasticFog's Zimpl compiler. License: the GNU Lesser General Public License, version 3 or any later version. Text:
    `LICENSE` in Zimpl's source (`$VENDOR_ROOT/src/zimpl-lib/LICENSE`), installed as `share/licenses/zimpl/LICENSE`;
    `LICENSES/LGPL-3.0-or-later.txt` and `LICENSES/GPL-3.0-or-later.txt` in this tree.
13. **The GNU Multiple Precision Arithmetic Library (GMP).** License: the GNU Lesser General Public License version 3
    or later, or the GNU General Public License version 2 or later. Text: the system's
    `/usr/share/doc/libgmp10/copyright`.
14. **zlib.** License: the zlib license. Text: `/usr/share/doc/zlib1g/copyright`.
15. **SQLite.** In the public domain. Text: `/usr/share/doc/libsqlite3-0/copyright`.

## Opened at run time, when you install them

16. **NVIDIA cuOpt 26.8.0 (`libcuopt-cu13`), with the RAPIDS Memory Manager (RMM) 26.8.0 and rapids-logger 0.2.3.**
    License: the Apache License 2.0. Text: `licenses/LICENSE` in each wheel's `dist-info` folder.
17. **NVIDIA's CUDA libraries** that pip installs with cuOpt (the CUDA runtime, cuBLAS, cuSPARSE, cuSOLVER, cuRAND,
    NVRTC, nvJitLink, NVTX, NCCL, and cuDSS). License: NVIDIA's own license agreements. Text: `licenses/License.txt`
    (cuDSS: `licenses/LICENSE.txt`) in each wheel's `dist-info` folder. PlasticFog does not distribute them.

## The documentation site

18. **Material for MkDocs 9.7.7**, whose scripts, stylesheets, and icons are copied into every built page. License:
    the MIT License. Text: the package's `LICENSE`. Its Material Design icons: the Pictogrammers Free License (icons
    under the Apache License 2.0), `material/templates/.icons/material/LICENSE`.
19. **MathJax 3**, which each page loads from `unpkg.com`. License: the Apache License 2.0, by the `LICENSE` file of
    its repository, `github.com/mathjax/MathJax`.
20. **`docs/javascripts/mathjax.js`**, the site's MathJax configuration, follows the configuration that the
    documentation of Material for MkDocs gives (the MIT License).

The GNU C library and the runtime libraries of the GNU Compiler Collection (GCC) are the system's. The programs the
build only runs (compilers, make, CMake, Ninja, Git, Perl, Bison, flex, patch, ACE's `gperf`, the Makefile, Project,
and Workspace Creator (MPC), wget, bc, iproute2, and Python with its modules) are tools: no code of theirs is linked
into PlasticFog, so this file gives them no entry.
