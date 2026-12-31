# PlasticFog

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

PlasticFog solves large linear and mixed-integer optimization problems by decomposition. It runs the coordinating
master and each piece of the problem as a long-lived service, and the services coordinate over a network through
OpenDDS. This tree is PlasticFog's source, at <https://github.com/stanmanwplan/PlasticFog>. It is a pre-release, built
from source on Ubuntu 24.04. It is meant to be built, run, read, and tested, not deployed, and its interfaces (the
problem-definition schema, the results envelope, the wire types, and the command-line verbs) may still change.

PlasticFog is open source. Its own code is licensed under the Eclipse Public License 2.0 (`LICENSE`), and the parts
that come from other projects keep their own licenses (`THIRD_PARTY_NOTICES.md`).

The release is the tag `v0.2.0-pre`, the one commit of the branch `main`. Its product code is that of the release
commit, `f0658f79` of the development repository, on which the measurements were made; this repository does not hold
that commit. Compared with that commit, the tag changes the documentation (the pages under `docs/`, the README files,
and the release notes), the license, `LICENSE`, test files under `tests/` (among them the configuration ladder's
fixtures and tools, the proof tools, the timing script, and six tests), and the notices in PlasticFog's own files that
name the license. It adds the notices of the parts that come from other projects (`THIRD_PARTY_NOTICES.md`), the texts
in `LICENSES/`, and files of the configuration ladder's fixtures and tools, and that commit's `README_START_HERE.md` is
`docs/design/source_tree_first_assembly.md` here. Apart from the texts of the licenses, a source file of the product's
programs differs from that commit only in its comment lines. The documentation site says what the release commit is, and
how the files of the tag differ from its files, in the Measurements page's section The release commit and the tag
(<https://stanmanwplan.github.io/PlasticFog/measurements/#the-release-commit-and-the-tag>). Build the tag. On the
documentation site, the home page's Status section (<https://stanmanwplan.github.io/PlasticFog/#status>) says what it
is, the Measurements page (<https://stanmanwplan.github.io/PlasticFog/measurements/>) what was measured on it, and the
Known issues page (<https://stanmanwplan.github.io/PlasticFog/known-issues/>) what is known to be open.

- **To install,** follow `docs/design/install_from_scratch.md`. The user documentation site,
  <https://stanmanwplan.github.io/PlasticFog/>, holds the same steps as its installation page, with a first run.
  `docs/install/INSTALL_WITH_CLAUDE_CODE.md` is a prompt that has Claude Code walk a machine through the guide, asking
  before each change.
- **To run the tests,** build the test tree as the guide says, then run `ctest --test-dir build-tests -LE lane` for
  the fast suite. `docs/design/test_suite.md` lists every registered test and what it checks.
- **For the documentation in this tree,** start at `docs/README.md`. It says which pages are references to what the
  code does now and which are records of how a part was built.
- **At the root,** `app_file_comparison_2026-04-08.md`, `excluded_items.md`, and `merge_manifest.csv` are records of how
  this tree was first assembled; read them with `docs/design/source_tree_first_assembly.md`.
