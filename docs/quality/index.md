# Philosophy & methodology

This section is about how PlasticFog is verified, and why the test suite has the
shape it does. This page states the principles; the rest of the section shows
the mechanisms, the harness, and the tests themselves.

The short version: a feature lands with the test that pins it, the suite is
layered so that most of it runs in seconds, and no objective a solve reports is
ever checked against the system that produced it.

## Tests land with the feature they pin

A capability lands with the test that holds it to account, and the two are
reviewed together. A capability that cannot be tested does not land, and a
field that would carry a value nothing reads is not added.

The same rule runs the other way. When a refusal is lifted and a document that
was rejected starts to parse, the value it carries becomes a value a reader
consumes, and the structure that carries it lands in the same change as the
test.

## The suite is layered

Three layers, and the boundaries between them are about what a test needs in
order to run.

**Fast unit tests.** Most of the suite is plain C++ test binaries that link a
unit and check it directly. They need no network, no daemon, and no solver
[constellation](../glossary.md#constellation), and they are labeled `fast` for that reason.

**Targets that need no transport.** The problem-input library (the document
[codec](../glossary.md#codec), the JSON layer, and the content hash) links no transport (the Data
Distribution Service, DDS), no COIN-OR solver, and no SQLite, and the build
carries options that configure it and its tests alone
(`PF_PROBLEM_INPUT_ONLY`, `PF_BUILD_PROBLEM_INPUT_TESTS`).
So the entire authoring contract can be tested on a machine with none of the
runtime installed. The same property is why several higher layers, including the
control API's framing and verb table, are unit-testable "without a socket,
without a catalog, and without a running constellation".

**End-to-end lanes.** The rest is what only a running system can answer: a real
DDS constellation, real services, real solvers, and a real answer compared
against an independent one. These are the slowest tests and the ones that test
the claims a user cares most about.

The counts, each taken from the release's tree:

| Thing | Count | Where it is defined |
|---|---:|---|
| CTest test names | 886 | the registrations of the build file |
| of these, in the [fast suite](../glossary.md#fast-suite) | 676 | `ctest -LE lane` |
| of these, lanes | 210 | the label `lane` |
| Programs and scripts that run the fast suite | 262 | the commands of those registrations |
| Unit-test source files | 154 | `*_Tests.cpp` in the tree |
| End-to-end runner scripts | 13 | `tests/e2e/run_*.sh` |
| End-to-end assertion scripts | 65 | `tests/e2e/assert_*.sh` |
| Lane commands of the stored-output list | 61 | `tests/tools/lanes.txt` |

One program commonly runs several registered tests, each a case it selects by
an argument: that is how 262 programs and scripts come to carry 676 names.
[The fast suite](tests/fast.md) lists every name under its program, and
[The lanes](tests/lanes.md) every lane with what its registration expects.

## Labels, as the build file defines them

CTest labels come from `set_tests_properties(... PROPERTIES LABELS ...)` in
`CMakeLists.txt`. 879 of the 886 registered names carry labels; 7 do
not.

| Label set | Names |
|---|---:|
| `fast;public;unit` | 640 |
| `distributed;e2e;integration;lane;public` | 151 |
| `distributed;e2e;integration;lane;lfl;public` | 25 |
| `distributed;e2e;integration;lane;public;remote` | 15 |
| `cuopt;distributed;e2e;integration;lane;lfl;public` | 12 |
| `bh2u_red` | 12 |
| *(no labels)* | 7 |
| `cuopt;distributed;e2e;integration;lane;public` | 6 |
| `cuopt;fast;public;unit` | 6 |
| `integration;public;unit` | 4 |
| `distributed;integration;public` | 4 |
| `integration;public` | 3 |
| `distributed;e2e;integration;lane;matrix;public` | 1 |

`fast` and `distributed` mean what they say: a `fast` test needs nothing but the
binary, and a `distributed` one starts a constellation. `public` reflects a
design intent recorded outside the code (that the open regression and
conformance suite is the trust anchor, with any proprietary assurance tier kept
separate), and it appears on every labeled test except the 12 labeled
`bh2u_red`.

**This is not a clean taxonomy, and it should not be presented as one.** Filter
by label to select a set of tests, not to infer what a test is: `ctest -LE lane`
is the fast suite, and it holds 30 tests that do not carry the label `fast`.

## What this section contains

[Engineering practices](practices.md) covers the verification mechanisms: the check against an independent value, the checks for an answer that is wrong but looks right,
byte stability, and the encoding gate.

[Test harness & fixtures](tests/harness.md) covers how the end-to-end tests run:
staged copies, an isolated domain, the lane taxonomy, the fixtures, and the
tools.

[Test index](tests/index.md) gives the suite's totals and its labels, and leads
to the two inventories made from the registrations:
[The fast suite](tests/fast.md) and [The lanes](tests/lanes.md).

[Why these tests are meaningful](why.md) says what makes a passing test here
evidence.

[What the tests hold](claims.md) takes each thing that twelve pages say PlasticFog does ([the home
page](../index.md), [Architecture overview](../architecture/index.md), [Measurements](../measurements.md), [The GPU in the
solution](../gpu.md), [Reading an answer](../guide/reading-an-answer.md),
[Results](../reference/api/results.md), [The network](../getting-started/network.md), [The
lanes](tests/lanes.md), [The hard problems, briefly](../architecture/hard-problems.md),
[Pause, resume, stop, and related commands](../guide/pause-resume.md), [Known
issues](../known-issues.md), and [Upcoming features](../roadmap/index.md)), and names the
tests and lanes that hold it, or says that no registered test does.
