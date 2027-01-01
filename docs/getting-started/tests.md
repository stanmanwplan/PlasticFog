# Running the tests

Every test is registered with CTest in the repository's top-level
`CMakeLists.txt`. At the release there are 886 of them: 676 fast tests and 210
lanes. Most fast tests check rules and units inside one process, and some start
the product's programs themselves. A [lane](../glossary.md#lane) is an
end-to-end run: it starts a set of real services over the real transport,
submits a problem, and checks the answer and the services' records. This page
shows how to list the tests, read one, run one, and read what a lane leaves
behind. The [Test index](../quality/tests/index.md) says what each test holds.

The commands assume the build of
[Installation and startup](installation.md) and are given
from the repository's root:

```bash
cd ~/dev/repos/resolvium_foundational_framework
```

## Listing

The labels, the number of lanes, and the tests whose names match a pattern:

```bash
ctest --test-dir build-tests --print-labels
```

```bash
ctest --test-dir build-tests -N -L lane | tail -1
```

```bash
ctest --test-dir build-tests -N -R pf003m_update
```

`-L` selects a label, `-LE` leaves one out, `-R` matches names, and `-N` lists
without running. The second command prints `Total Tests: 210`. The labels a
reader uses most:

| label | the tests it marks |
|---|---|
| `lane` | the 210 end-to-end runs; `-LE lane` is the [fast suite](../glossary.md#fast-suite), the other 676 |
| `fast` | 646 of the fast suite's tests; the other 30 carry only other labels, so `-L fast` is not the fast suite |
| `cuopt` | the 24 tests that need NVIDIA cuOpt (6 fast tests and 18 lanes); each reports `Skipped` where cuOpt cannot load |
| `remote` | 15 lanes that need a second host; each reports `Skipped` without one |
| `lfl` | the 37 like-for-like lanes: each runs a problem that was measured, under the settings of its measured run, and holds it to its recorded answer and path |

## Reading a test

A test's registration says what it runs and what it expects. Find it by name:

```bash
grep -n -B12 -A10 'NAME pf_e2e_pf003m_update_during_hold$' CMakeLists.txt
```

The comment above `add_test` says what the test holds. Here, the lane runs three
[campaigns](../glossary.md#campaign), three solves by the root, one after
another; a master below the root is paused before the second, an update is
applied during the hold, and the master takes the update up inside that
campaign. `COMMAND` is the runner and its arguments, with the values it
expects: `--expect-bounds` names the three campaigns' results files and the
bound each must publish, to the digit (5.0, then 4.999999999998, which differs
from 5.0 in its twelfth decimal place, then 5.0). `set_tests_properties` gives the labels, a
time limit, and a `RESOURCE_LOCK` named for the Data Distribution Service (DDS) domain the lane runs on, so
that two lanes never share one. A fast test's command is a test program built
from a source file under `tests/`.

## Running one test

One fast test, then one lane:

```bash
ctest --test-dir build-tests -R '^pf_Vocabulary$'
```

```bash
ctest --test-dir build-tests -R '^pf_e2e_pf003m_update_during_hold$' --output-on-failure
```

Each ends `100% tests passed, 0 tests failed out of 1`. `--output-on-failure` prints a failing test's output, and
`build-tests/Testing/Temporary/LastTest.log` holds the output of every test of
the last run. Run lanes one at a time, and one suite at a time on a host: the
tests take network ports.

## The full suite

```bash
ctest --test-dir build-tests
```

It runs the 676 fast tests and the 210 lanes one after another. On the release
commit, the clean host of [Installation and startup](installation.md) ran the fast
tests in
about 7 minutes (416 s, one test at a time). The [fast
suite](../glossary.md#fast-suite) passed 676 of 676, the 6 fast tests labeled `cuopt` among
them reporting `Skipped` (measured on the release commit). A lane stands up its own tree of
services, so the lanes take much longer. On a host without a second machine, 16
lanes report `Skipped`: the 15 labeled `remote` and the lane that needs two
hosts, `pf_e2e_lfl_two_host_k4`. Across two hosts, given a [deployment
profile](../glossary.md#deployment-profile) for the second, the 16 passed (measured on the release commit,
on the hosts of [Measurements](../measurements/method.md#hosts-and-placement)). Where cuOpt cannot load, the 24 tests labeled
`cuopt` report `Skipped` as well. A skipped test is never a failed one.
`ctest --test-dir build-tests -LE remote` leaves the second host's lanes out.

On the files of the tag, the suite ran whole on the hosts of
[Measurements](../measurements/method.md#hosts-and-placement): the fast suite
passed 676 of 676, and all 210 lanes passed, 194 on one host and the 16 that
need a second host across the two (measured on the tag).

The repository's install guide, `docs/design/install_from_scratch.md`, says how
to give the remote lanes a second host.

## What a lane leaves

A lane that passes removes its work directory; one that fails keeps it, under
`tests/e2e/.runs`. The runners keep the 20 newest kept directories and remove the
older ones. `PF_RUNS_KEEP` sets that number, and `0` keeps every one.

To keep a passing run, give the lane's own command, as its registration shows it,
with `--keep`, and with a domain and a port of your own:

```bash
tests/e2e/run_nested.sh --pause-when before-submit --pause-target line_m --pause-hold-seconds 20 --window-seconds 60 --update-during-hold tests/fixtures/pf003m/update_c2.json --expect-bounds results1.json=5.0,results2.json=4.999999999998,results3.json=5.0 --domain 440 --inforepo-port 12540 --keep
```

It prints one line for each thing it checked, `PASS` or `FAIL`, then
`RESULT: PASS` and the directory it kept:

```bash
ls tests/e2e/.runs/*-pf003m/
```

| In the directory | What it is |
|---|---|
| `summary.txt` | the run in order: what was staged, each process started, each campaign, each check |
| `reg.out`, `ovr.out`, `rmp.out`, `sub1.out`, ... and the same names with `.err` | each service's two streams |
| `app1.out`, `app1_exit_code`, ... | each submission's application: its streams and its exit status |
| `app/results1.json`, ... | each submission's [results document](../glossary.md#results-document), with its [topology file](../glossary.md#topology-file) beside it |
| `pids` | the processes the run started |

A service says what it did in record lines on its streams, one fact to a line: a
name in capitals, then `key=value` pairs. For example,
`PF_ORACLE_CONFIRM event=reply ... verdict=confirmed` is a child confirming its
part of a master's optimum, and `PF_EXIT event=departed` is a service leaving.
The lanes judge a run by these lines and by the results documents, never by its
timing.

A kept run holds a copy of every service's program, so a kept run of a large tree
takes gigabytes. Remove the ones you no longer need.
