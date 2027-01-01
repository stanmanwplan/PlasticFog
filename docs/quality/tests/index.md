# Test index

The suite is what CTest registers: **886 tests**. 676 of them are the [fast
suite](../../glossary.md#fast-suite), which needs one host and no GPU, and 210
are [lanes](../../glossary.md#lane), end-to-end tests over real services. This
page and the two beside it are made from the registrations of the release's
tree, so their counts are the tree's.

| page | what it lists |
|---|---|
| [The fast suite](fast.md) | the 676 tests, by the program that runs them |
| [The lanes](lanes.md) | the 210 lanes, by runner, with what each registration expects |
| [What the tests hold](../claims.md) | each behavioral claim of five pages, with the tests that hold it, or that none does |
| [Why these tests are meaningful](../why.md) | what makes a passing test here evidence |
| [Test harness & fixtures](harness.md) | how a lane stages and starts its services |

[Running the tests](../../getting-started/tests.md) shows how to list, read,
and run any of them.

## The labels

A registration carries labels, and `ctest -L <label>` selects by them.

| label | tests | what it marks |
|---|---|---|
| `fast` | 646 | needs no service and runs in seconds |
| `unit` | 650 | one test program for one part of the code |
| `public` | 867 | every test that carries a label, except those labeled `bh2u_red` |
| `integration` | 221 | several parts together: the lanes, and eleven tests of the fast suite |
| `distributed` | 214 | starts services that talk over the Data Distribution Service (DDS), or a [conductor](../../glossary.md#conductor): the lanes, and four tests of the fast suite, three that run a small [constellation](../../glossary.md#constellation) themselves and one that starts a conductor with no DDS participant |
| `e2e` | 210 | the lanes again: end to end, from a submission to its answer |
| `lane` | 210 | an end-to-end lane: real services, a problem submitted over the real transport, the results and the records checked |
| `lfl` | 37 | a like-for-like lane: a measured row run again under its recorded settings and held to its digits |
| `matrix` | 1 | the fault matrix, run as one lane: its rows one after another on one wire |
| `cuopt` | 24 | needs the cuOpt library and a GPU; reports `Skipped` where either is absent |
| `remote` | 15 | needs a second host; reports `Skipped` where no profile for one is given |
| `bh2u_red` | 12 | tests of one rule each, each in a program of its own; they run in the fast suite, and `-LE bh2u_red` leaves them out |
| none | 7 | tests registered without a label: they run in the fast suite |

## What runs where

- **One host, no GPU.** The fast suite runs, and its 6 tests labeled `cuopt`
  report `Skipped`. Of the lanes, the 18 labeled `cuopt` and the 16 that need
  a second host report `Skipped`. On the clean installation of the
  installation page the fast suite passed 676 of 676 (measured on the release
  commit).
- **One host with a GPU and cuOpt.** 194 lanes run, and 16 report `Skipped`
  for want of a second host: the 15 labeled `remote`, and
  `pf_e2e_lfl_two_host_k4`.
- **Two hosts.** All 210 run. The second host is named to the lanes by a
  [deployment profile](../../glossary.md#deployment-profile) and by two small files, of which the source tree has
  examples in `tests/e2e/examples/two_hosts/`. The 15 lanes labeled `remote`
  and `pf_e2e_lfl_two_host_k4` passed on two hosts (measured on the release
  commit).

[Running the tests](../../getting-started/tests.md#the-full-suite) says what
passed on the release's tree.

## The configuration ladder

The repository keeps a generated ladder of small configurations of every
decomposition architecture in `tests/fixtures/bhs/`. Each holds a definition
and its expected outcome, and a tracked record holds every configuration's
outcome (`RESULTS.jsonl`). The ladder is no registered test: its check,
`tests/tools/proof/ladder_check.sh`, runs every configuration and compares the
outcomes with the record. The figures below were measured on the release's
code ([what the label means](../../measurements.md#labels-on-other-pages)),
one run, on one host.

- **What it holds.** 82 configurations: 59 solve and match an independent
  value, 15 are refused as they should be, 6 are state cases that must end
  with a given status, and 2 stop at a ceiling the release states: `pf_App`
  refuses a placement by spawn, whose services a deployment starts. 58 are
  made by `tests/tools/bhs/generate.py` and 24 are integer-contract fixtures
  made by `tests/tools/bhs/intcontract.py`.
- **Its files at the tag.** At the tag, 492 of the ladder's files differ from
  those of the [release
  commit](../../measurements.md#the-release-commit-and-the-tag) (477 changed
  and 15 added), with 4,076 lines added and 1,561 removed: 448 under
  `tests/fixtures/bhs/` (5 of them added, the `keys.cfg` files), 30 under
  `tests/tools/bhs/` (10 added, the `exposed/<id>/predictions.json` files), 12
  under `tests/tools/proof/`, and two READMEs (`tests/e2e/README.md` and
  `tests/fixtures/proof_reference/README.md`). In 297 of them the notice,
  which names the license, differs too, in two tools, `run_ladder.sh` and
  `run_config.sh`, the lines that make them sort under the C locale, and in
  `tests/fixtures/proof_reference/README.md` its sentences on the development
  repository. The ladder's own work, without the notices and the lines that
  sort, changed 491 of these files, with 3,761 lines added and 1,260 removed.
  None is a page, a source file of the product, or a CMake file, so the counts
  of registered tests hold at the tag.
- **The words of proof.** Of the 59 solves, 31 end `proven` and 28
  `proven_under_contract` under the contract `shipped_models`: every price
  cascade whose lowest [mid](../../glossary.md#mid) prices two leaves, and 17
  of the integer-contract fixtures. None is proved under the application
  contract.
- **Where each value comes from.** Each solving configuration's
  `expected.json` holds its value, and every run equals it. For 38 a solve of
  the whole model gives the same value as well. For 2, `d3-boben-cbc-clp` and
  `d3-boben-clp-clp`, the value is the generator's own arithmetic over the
  instance. For 19, the integer-contract fixtures with a mid, it is each
  instance's kept value (`oracle.json`, `z_IP`), written by a program that is
  not in the tree: those 19 values cannot be computed again from it.
- **No whole-model value for 21 solves.** For 17 integer-contract fixtures
  with a mid, Zimpl refuses the assembled whole model at a mid's coupling row.
  For 4, the two `d3-boben` and `ic04_strict_three_gaps_d4` and `ic04x`, the
  [deep gate](../../glossary.md#deep-gate) refuses it on the advisory `coverage.unproven_shape`; those end
  `agree=skip` and `RESULT: PASS`, with the reason in a line above it that
  begins `INFO` and reads `agree: FAIL`.
- **The logs that end `RESULT: FAIL` under rows that pass.** 23 logs end so.
  In the 17 above, the lane compared the run with a whole-model solve that
  gave no value, while the run's 11 checks passed; the ladder counts each a
  match (`SOLVE-MATCH`) on its kept value and those checks. In the 6 state
  configurations, the lane's own tests expect a solved document; the ladder
  judges each by the status its fixture expects, which the run reached.
  Directly under the lane's `RESULT: FAIL` the runner writes one line that
  says which of the two it is, shown below the check's output. Read such a log
  by that line and by the record's row, not by the lane's last line. The line
  is only appended: it changes neither the outcome nor a field of the row.
- **Five configurations set a key in a file of their own** (`keys.cfg`).
  `d2-state-iterlimit`, `d3-state-iterlimit`, and `d4-state-iterlimit` set
  `pf.oracle.placement=mids`, so that the root prices and the cap on rounds
  binds: each ends `iteration_limit`, exit 10, `unproven`, holding an
  incumbent of 8.0, 7.0, and 5.0000000000050004, after 2, 3, and 3 pricing
  rounds under caps of 1, 1, and 2. With nothing set each ends `optimal` at
  4.0 after 0 rounds, `proven` for the first and `proven_under_contract` under
  `shipped_models` for the other two: its integer root is certified before its
  first pricing round ([Known
  issues](../../known-issues.md#a-cap-on-pricing-rounds)). `d6-dwben-cbc-clp`
  and `d6-dwben-highs-highs` set `pf.oracle.mid_warm=off`. These two must run
  more than 64 rounds at their deepest mid, a resource-directed one, to show
  that the transport puts no limit of 64 messages on a mid's exchange with a
  child. Under the key the deepest mid runs 110 and 83 rounds, to 7.0 and 5.0,
  `proven`. With nothing set, each new [campaign](../../glossary.md#campaign) of a mid above it starts from
  its children's best points, and the deepest mid runs 26 and 20 rounds, to
  the same answers. A sixth, `d2-state-unbounded`, sets no key: its own model
  is unbounded, and it ends `unknown`, exit 7 ([Known
  issues](../../known-issues.md#the-resource-directed-path)).
- **What it needs.** A git checkout of the tree, since the check tests and
  restores the record with git; a build of the tree in `build/` (or the build
  `PF_BUILD_DIR` names); the tools of the whole-model helper
  (`tests/tools/monolith_oracle.sh`), Zimpl, CBC, and HiGHS, on the `PATH`,
  through `PF_ZIMPL_BIN`, `PF_CBC_BIN`, or `PF_HIGHS_BIN`, or in the vendor
  install, since the record's 38 whole-model values are printed as CBC prints
  them; no other run of the product on the machine, since a `pf_*` service or
  `DCPSInfoRepo` alive after a configuration turns its row to `LEAK`; about 37
  GB free under `/tmp`; sole use of `/tmp/bhs`, the runner's fixed work
  directory; and sole use of its wire, DDS domain 260 and port 12360, unless
  `PF_BHS_DOMAIN` and `PF_BHS_PORT` name others. Where the checkout, the
  helper's tools, or a quiet machine is missing, the check refuses at once,
  exit 2, before it makes or changes anything, with one line that names what
  is missing (below). It refuses as well when the record files are modified.
  Its refusal covers a missing Zimpl, and CBC and HiGHS both missing: a host
  with HiGHS and no CBC is let through, and by the code the check then ends
  with 38 rows that differ in the print of one value (not tried). Have all
  three. It gives the ladder an hour (`timeout 3600`) and each configuration
  300 s, and it took 521, 521, 593, and 537 s, one configuration at a time. It
  restores the record files it rewrites, and on a pass it removes a work
  directory it made itself. A row of the record holds no exit status and no
  count of rounds, so the check sees a change in either only through the
  outcome.
- **What it leaves.** 37.1 GB under `/tmp/bhs`: `runs/`, with a work directory
  for each of the 65 configurations that start a run and 229 logs, and
  `ladder.stderr`. Nothing removes it. After the check, keep any log you want
  (`runs/<id>.log`, `.run.log`, `.validate.log`), then remove the folder with
  `rm -rf /tmp/bhs`.
- **What no configuration exercises.** No configuration ends `unbounded`,
  `time_limit`, `feasible`, `halted`, or `error`; none ends `iteration_limit`
  without a key; none runs more than 64 rounds at its deepest mid without a
  key; none sets the application contract; none runs under Real-Time
  Publish-Subscribe (RTPS) discovery or with cuOpt; no placement by spawn is
  solved; and none is deeper than six levels.
- **What the tree cannot make again.** It holds the specifications of 10 of
  the 24 integer-contract fixtures, and `tests/tools/bhs/intcontract.py`
  writes those 10 again byte for byte; the other 14 cannot be written again
  from it, and their committed files are the record. The program that wrote
  the kept values of the integer-contract instances is not in the tree. In the
  10, `expected.json` also carries a `predictions` block that the tool copies
  from `tests/tools/bhs/exposed/<id>/predictions.json` and does not work out:
  forecasts made before any run, which no runner, gate, or check reads, and
  whose forecast for a default run is not what the release does in 8 of the
  10: for `ic01x`, `ic02x`, `ic03x`, `ic04x`, and `ic09x` it forecasts
  `error`, where the release answers `optimal`, and for `ic07n`, `ic07x`, and
  `ic08x` it forecasts `optimal` at -1.0, where the release answers `optimal`
  at 0.0.
- **Two issues of the test tools.** The runner's clean-up, `pkill -x` with
  seven names (`tests/tools/bhs/run_config.sh` 205 and 478), is refused by
  procps-ng 4 ("only one pattern can be provided", exit 2, its error
  discarded) and kills nothing, so after a leak the rows that follow read
  `LEAK` as well. Stop every `pf_*` service and `DCPSInfoRepo` before a run;
  `pkill -x` takes one name at a time, and the check names each such process
  with its pid and refuses to start. Beside the check,
  `tests/tools/proof/debug_output_census.py`, over 267 regions (270 arms),
  counts as `BEHAVIOR` or `UNSURE` the 591 statements with which a region
  builds its record before printing it, so its total, 614 at the release,
  cannot show the defect it exists to find: a new statement that does
  something would be one more line among 614. The other 23 are 3 deliberate
  arms and 20 locals read through a getter for the narration (14 a name, 1 a
  filter expression, 4 a DDS object, and 1 the reduced costs). Read the list
  above the total: a statement that is none of its three kinds (a deliberate
  `(void)actionName;` arm, a statement that builds the record, a local read
  through a getter for the narration) does something other than narrate.

On a correct install the check prints six lines and exits 0:

```text
ladder_check.sh: work directory <work-dir>
ladder_check.sh: tracked record has 82 row(s)
ladder_check.sh: run_ladder.sh --all rc=0 (log: <work-dir>/ladder.log)
ladder_check.sh: the ladder ran 82 configuration(s) of the 82 tracked
ladder_check.sh: records restored; git status -- tests/fixtures/bhs/ has 0 line(s)
ladder_check.sh: 82/82 identical; normalized diff EMPTY
```

Where a need is missing, it prints one of these lines instead and exits 2 (the
last names the missing tool: "no Zimpl", "neither CBC nor HiGHS", or both):

```text
ladder_check.sh: <tree> is not a git checkout that tracks tests/fixtures/bhs/RESULTS.jsonl; the check tests and restores the record with git, so it needs a git checkout of the tree: run it from one.
ladder_check.sh: a process of the product is running: pf_Conductor (pid <n>). The check would count it as a leak in every row; stop it and run the check again.
ladder_check.sh: the whole-model helper (tests/tools/monolith_oracle.sh) finds no Zimpl (on the PATH, through PF_ZIMPL_BIN, PF_CBC_BIN or PF_HIGHS_BIN, or in the vendor install); install the missing tool or set its variable, and run the check again.
```

The runner's line under a lane's `RESULT: FAIL`, in an integer-contract log
and in a state configuration's:

```text
ladder: the FAIL above is the lane's comparison with the whole-model solve alone, which gave no value (<cause>); the ladder judges this row by the hand oracle <v> and the asserter's checks, which passed
ladder: the FAIL above is the lane's own tests, which expect a solved document; the ladder judges this configuration by the state its fixture expects, <status>, which the run reached
```

## Where the suite is thin

- **Settings in combination.** Of the 210 lanes, 4 set the application
  contract, `pf.oracle.point_contract` with `pf.contract.row_tol` at its
  default, above the contract's default of 0: 3 at 1e-4 and 1 at 1e-9, all on
  linear documents. No registered test runs an integer document under the
  contract with an admitted point, and the condition that keeps the step after
  [round zero](../../glossary.md#round-zero) out of that case is held by no test (open). [Known
  issues](../../known-issues.md#an-integer-document-under-the-application-contract)
  says what the release does there.
- **Scale.** The largest fixture a lane runs is a tree of 1,024 devices, in
  `pf_e2e_lfl_f5_gpu_root_incumbent_closes`. Trees of 4,096 and 8,192 devices
  were measured on the release commit and are run by no lane: [The GPU in the
  solution](../../gpu.md) and
  [Re-optimization](../../guide/re-optimization.md) give what was measured.
- **Models.** The 38 lanes of `tests/e2e/lfl/run_lfl.sh` run models that the
  tree generator makes; the other 172 lanes run small fixtures written for
  their tests.
- **Coverage.** Which lines and branches of the code the suite reaches has not
  been measured (open).
- **The sanitizers.** The whole suite has not been run under the sanitizer
  builds (open).
