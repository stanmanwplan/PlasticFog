# The proof tools

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

Everything in this directory answers one question: **did this change alter what
the system decides?**

The proof set covers a tree that turned warnings on, retired thirteen debug strings,
rewrote a reduced-cost dump, moved a registration acknowledgment out of a
`#if`, and registered twenty-six lanes with ctest. Not one of those is allowed
to change a verdict, an objective, a refusal code or a ledger event. The way
that is proved, every time, is here: run the whole lane set and the whole
solve ladder, reduce each run to the files that hold only outcomes, and compare
those files byte for byte against a reference taken before the change.

Two numbers say the proof passed: **292 extraction pairs** across 24 lanes, and
**82 ladder rows** with `wall_s` dropped. Both must be identical, and both must
be identical at `Debug_Output 1` *and* at `Debug_Output 0`.

The reference is not a scratch directory either. It is tracked, at
`tests/fixtures/proof_reference/<short sha>/`, so "nothing changed" is a claim
anyone can check from a checkout rather than a claim resting on a `/tmp`
directory one reboot from gone.

These tools live here, one copy each, with no machine path inside any of
them.




---

## The tools

| tool | what it does |
|---|---|
| `capture_lane.sh` | run one engine lane, extract its thirteen compared files |
| `capture_scenario.sh` | run one `run_scenario.sh` scenario, extract its three |
| `capture_all.sh` | the whole 24-lane set into one directory (~4 min) |
| `compare.py` | compare two captured sets: the 292 pairs; the exit code is the verdict |
| `ladder_normalize.py` | drop `wall_s` from a ladder record file |
| `ladder_check.sh` | run the 82-configuration ladder, diff it, restore the record |
| `make_dbg0_copy.sh` | build a copy of the tree at one `Debug_Output` value, out of tree (0; 1 with `--value 1`) |
| `warning_count.sh` | the COUNT: warnings and errors from a build log |
| `debug_output_census.py` | every `#if Debug_Output` region, classified |
| `d2_gate.py` | is this string written only inside a debug region? |
| `reverse_sweep.py` | does any consumer read a string only a debug region writes? |
| `lanes_parity.sh` | `engine_lanes.txt` still equals `PF_E2E_ENGINE_LANES` |
| `capture_envelope_cases.sh` | the capture's envelope rule on stand-in runs: no application, an application with no readable document, one with a readable document |
| `reference_fields.py` | every envelope file of the stored reference carries the fields the capture writes |
| `engine_lanes.txt` | the twenty-two engine lanes, in order |

Every tool prints its usage on `-h`, and every tool that has a required
argument exits 2 without it. (`debug_output_census.py` is the one with none:
run it bare and it prints the census.) None of them contains an absolute path:
the repo root comes from the tool's own location (a shell tool takes the
directory three levels up; a Python tool asks `git rev-parse --show-toplevel`
from its own directory and takes the same three levels where git cannot
answer), build directories come from `PF_BUILD_DIR` with the runners' own
default, and output directories are arguments. They run from a fresh checkout
on another machine.

`lanes_parity.sh`, `capture_envelope_cases.sh` and `reference_fields.py` are
registered with ctest, as `pf_ProofLanesParity`,
`pf_ProofCaptureFailsOnlyAnUnreadableEnvelope` and
`pf_ProofReferenceCarriesWhatTheCaptureWrites` in the fast suite. The third
runs the capture's own envelope extraction on a document that carries every
field and requires each envelope file of the stored reference to carry as many,
so a capture that writes a field the reference lacks is red at once, not at the
next proof. The second copies `capture_lane.sh` into a scratch tree beside a
stand-in runner and holds its envelope rule: a run that started no application
records an empty envelope and no error, one that started an application and
left no readable document is `ENVELOPE_UNREADABLE` and fails `compare.py` even
against an empty reference envelope. The rest are operator tools: they
stand up DDS constellations and take minutes to a quarter of an hour each,
which is not a unit test.

---

## The compared files

Thirteen per engine lane, three per scenario: `22 x 13 + 2 x 3 = 292`.

| file | lanes | what it holds |
|---|---|---|
| `lane_rc.txt` | all 24 | the runner's exit code |
| `verdict_lines.txt` | all 24 | the `ASSERT`/`RESULT` lines (and `PASS`/`FAIL`, for a scenario), bare second counts normalized to `Ns` |
| `registered_lines.txt` | all 24 | every `registered (N total)` line, in order |
| `d7_stamp.txt` | 22 | terminal settle events, sorted unique |
| `d7_ledger.txt` | 22 | the `native_detail` ledger: block, round, event |
| `d7_rider_timeout.txt` | 22 | rider timeout events, elapsed-time fields dropped |
| `d7_code_count.txt` | 22 | `solver.rider_timeout_exhausted` count |
| `d7_envelope.txt` | 22 | the result envelope: `(code, scope)` pairs, status, the document's proofStatus, objective and bound; a run that started no application (a lane that only validates its documents: its workdir holds no `app_exit_code`) records no envelope, an empty file; an envelope that cannot be read from a run that did start one is the capture's `ERROR.txt` (`ENVELOPE_UNREADABLE`), which still fails the comparison |
| `d7_verdicts.txt` | 22 | `summary.txt`'s own `PASS`/`FAIL` lines |
| `d7_empty_notice.txt` | 22 | count of the empty-result notice, `The <name> engine completed its solve without returning any values`, for ANY engine name |
| `d7_p2_failure.txt` | 22 | count of the failure `The <name> engine returned no values for this subproblem` for ANY engine name, over the service streams: every `*.err` but `app.err` |
| `d7_invalid_result.txt` | 22 | count of `solver.invalid_result`, over the service streams: every `*.err` but `app.err`, whose live `serviceErrors` list is DDS delivery order, not a decision |
| `output_pf_count.txt` | 22 | `Output_Pf` files left behind -- 0 everywhere |

A capture also writes `lane.log`, `workdir.txt`, `pgrep_before.txt` and
`pgrep_after.txt`. None of them is compared: the workdir path and the pids
differ by construction, and `lane.log` is kept only so a difference can be
chased. It is not part of a stored reference.

A capture without `registered_lines.txt` and `output_pf_count.txt` is a
**legacy reference**; `compare.py`
compares the files both sides have and labels the count line:

```
pairs=224 (legacy reference: registered_lines/output_pf_count absent) differing=0
```

That is the honest reading of an old capture, not a failure -- but
it is not silently a pass either. A legacy reference exits 1 unless
`--allow-legacy` is given, so a caller that reads `$?` cannot mistake the
reduced pair set for the full proof.

---

## The procedure, end to end

### 1. The reference

The current reference is the one directory under
`tests/fixtures/proof_reference/` (`5754a8f`):

```sh
ls tests/fixtures/proof_reference/
```

Each directory is named for the short sha of the commit its capture is taken
at, holds only the compared files, and is **never edited by hand**. A compared
file that an explained edit moved may be re-recorded in place with the
capture's bytes, its file and its reason noted with the date in that
directory's README. A full re-baseline adds a new directory, which replaces
the old one in the same commit -- git history keeps the old one, the tree
holds one -- and the ledger records why. To take one:

```sh
tests/tools/proof/capture_all.sh <ref-dir>
```

Twenty-two engine lanes then `pf001` and `pf002`, strictly sequential -- each lane
stands up a constellation on a constant DDS domain and two at once would discover
each other. About four minutes; the four rider lanes are most of it. Check that
every lane's exit code is 0:

```sh
cat <ref-dir>/*/lane_rc.txt | sort | uniq -c
```

A lane that is already red stays red; the proof is that it is red in the same
way afterward, not that it is green.

### 2. Make the change, rebuild, capture again

```sh
cmake --build build -j5 && ./refresh.sh && cmake --build build-tests -j5
tests/tools/proof/capture_all.sh <after-dir>
```

### 3. Compare

```sh
python3 tests/tools/proof/compare.py \
    tests/fixtures/proof_reference/<sha> <after-dir>
```

```
pairs=292 differing=0
```

That line is the proof. `pairs` must be 292: a smaller number means a lane
directory is missing, or a lane bailed out without a workdir and contributed
no `d7_*` extraction, and either way the sweep covered less than it claims.

**The exit code says the same thing, and that is what a caller should read**
(a tool that printed its results and exited 0 for every one of them would let
`compare.py ... ; echo "exit=$?"` report
a truncated sweep as a proof):

| exit | what it means |
|---|---|
| 0 | every compared pair identical, the same lanes on both sides, modern shape |
| 1 | a differing pair, a lane directory absent on either side, a lane whose candidate side carries fewer compared files than the reference, or a legacy reference without `--allow-legacy` |
| 2 | an argument that is not a directory |

The three structural results are named on their own lines, because the count
line alone cannot tell a capture that disagreed from a capture that is never
taken:

```
SHORT LANE: pfe001 -- the candidate carries 4 of the reference's 13 compared files
MISSING LANE: pfe001 -- no such directory on the candidate side
EXTRA LANE: pfe999 -- present on the candidate side and not in the reference
```

`--allow-legacy` forgives the legacy SHAPE and nothing else: a legacy
reference with a differing pair still exits 1.

A pair that differs is printed with both sides, so a difference is diagnosable
without going back to the capture. If the difference is *intended* -- a change
that deliberately alters a verdict line -- say so in the report and either
re-capture the reference at the new commit or re-record the moved file in
place, noted in the reference's README; do not normalize it away.

`--normalize-legacy` restores two token substitutions an old capture needs,
from when the pricing-overlap verdict line narrated the race it measured; the
line carries only what the assertion decided, and both comparisons are
unchanged with the substitutions off. The default is raw.

### 4. The ladder

```sh
tests/tools/proof/ladder_check.sh <work-dir>
```

```
ladder_check.sh: work directory <work-dir>
ladder_check.sh: tracked record has 82 row(s)
ladder_check.sh: run_ladder.sh --all rc=0 (log: <work-dir>/ladder.log)
ladder_check.sh: the ladder ran 82 configuration(s) of the 82 tracked
ladder_check.sh: records restored; git status -- tests/fixtures/bhs/ has 0 line(s)
ladder_check.sh: 82/82 identical; normalized diff EMPTY
```

**What it holds.** The ladder is 82 configurations under `tests/fixtures/bhs/`, each a
folder with its document, its models and data, and an `expected.json`: 58 written by
`tests/tools/bhs/generate.py` and 24 integer-contract fixtures written by
`tests/tools/bhs/intcontract.py`. The tree holds the specifications of 10 of the 24
(`tests/tools/bhs/exposed/`); the other 14 cannot be written again from the tree, and
their committed files are the record. The tracked record `tests/fixtures/bhs/RESULTS.jsonl`
holds one row per configuration (its table is `RESULTS.md`):

| kind | configurations | what its row says |
|---|---|---|
| solve | 59 | `SOLVE-MATCH`: the envelope `optimal` at the hand oracle, and the results document's word of proof the one `expected.json` names -- 31 `proven`, 28 `proven_under_contract` under the contract `shipped_models` |
| refuse | 15 | `REFUSE-CORRECT`: refused at the gate `expected.json` names, with its code or note |
| state | 6 | `STATE-CORRECT`: the envelope status `expected.json` names -- two `infeasible`, three `iteration_limit` (under `pf.oracle.placement=mids`), one `unknown` with exit 7 and its note |
| probe | 2 | `CEILING`: pf_App does not resolve a spawn placement on its own |

A configuration whose folder holds `keys.cfg` runs under those configuration keys; five
do. A row records the outcome, the envelope status, the objective beside its hand and
monolith oracles, the results document's word of proof and contract, the refusal codes,
the leak verdict and the wall clock.

**Where each solve's value comes from.** A solving configuration's `expected.json` holds
its value, the hand oracle, and the run must equal it. For 38 of the 59 the lane also
solves the whole model (the monolith) and gets the same value. The other 21 rest on the
hand value alone: the 2 `d3-boben` solves, whose value is `generate.py`'s own arithmetic
over the instance, and the 19 integer-contract fixtures with a mid, whose value is the
instance's `oracle.json` (`z_IP`), written by a program that is not in the tree. For 17
of the 21 Zimpl refuses the assembled whole model; for the other 4 (the two `d3-boben`,
`ic04_strict_three_gaps_d4` and `ic04x`) the assembler's deep gate refuses it, exit 4, on
the advisory `coverage.unproven_shape`. In the 17 the lane's last line reads
`RESULT: FAIL`, because its comparison had no value; `run_config.sh` writes one line
directly under it that says so and that the row is judged by the hand oracle and the
asserter's checks. In the 4 the comparison ends `agree=skip` and the lane's line reads
`RESULT: PASS`. The six state fixtures' lanes end `RESULT: FAIL` too, because the lane's
own tests expect a solved document; under a row judged `STATE-CORRECT`, `run_config.sh`
writes one line directly under it that says so and that the ladder judges the
configuration by the state its fixture expects.

**What the check does.** It runs `tests/tools/bhs/run_ladder.sh --all` (the DDS domain and
the InfoRepo port from `PF_BHS_DOMAIN` and `PF_BHS_PORT`, default 260 and 12360),
normalizes away `wall_s`, diffs against the tracked record, and **restores both record
files**, pass or fail -- the ladder rewrites them as it runs. It refuses to start if they
are already modified, because the restore would discard that. Exit 0 says every tracked
row ran and came back identical: the ladder reproduced its record. What each row
decided is in the record itself.

**What it needs.** A build of the tree in `build/` (or `PF_BUILD_DIR`); the vendor tools
the whole-model check runs (Zimpl, CBC, HiGHS); a git checkout of the tree (the check
tests and restores the record with git); no other run of the product on the machine (a
`pf_*` service or `DCPSInfoRepo` process alive after a configuration turns its row to
`LEAK`); about 37 GB free under `/tmp`; and sole use of `/tmp/bhs`, the runner's fixed
work root. Where the tree is not a git checkout, where such a process is alive, or where
the whole-model helper's own lookup finds no Zimpl or neither CBC nor HiGHS, the check
refuses before it makes or changes anything, exit 2, with one line that says what to do. The ladder runs under a cap of one hour
(`timeout 3600`), each configuration's lane under 300 s (`--cap`).

**What it costs.** About 9 minutes on one host. The runner keeps every
configuration's work directory under `/tmp/bhs/runs` (about 37 GB after a run), which
nothing removes. A row holds neither the exit nor the count of rounds, so the check
sees a change in either only where the outcome word depends on it (a state row's exit
and note; the deep fixtures' more than 64 rounds).

### 5. The same proof at the other `Debug_Output` value

The worktree builds at `Debug_Output 0` -- the CMake option
`PF_DEBUG_OUTPUT`, OFF by default -- so the narrated value 1 comes from a copy
made with `--value 1` (the default, `--value 0`, makes a clean copy at the
shipped value). The worktree is never flipped:

```sh
tests/tools/proof/make_dbg0_copy.sh --value 1 <copy-dir>
tests/tools/proof/warning_count.sh <copy-dir>_logs/build_cli.log \
                                   <copy-dir>_logs/build_tests.log
```

`rsync`, `git init`/`add`/`commit`
in the copy (the parity tests search with `git grep`, which sees nothing in a
directory git does not know about, so the copy must be a repository), then both
presets configured with `-DPF_DEBUG_OUTPUT=OFF` or `ON` on every run, both
caches checked for that value, and built. Then the tools stay where they are and the
binaries move:

```sh
PF_BUILD_DIR=<copy-dir>/build tests/tools/proof/capture_all.sh <dbg0-dir>
python3 tests/tools/proof/compare.py \
    tests/fixtures/proof_reference/<sha> <dbg0-dir>
PF_BUILD_DIR=<copy-dir>/build tests/tools/proof/ladder_check.sh
( cd <copy-dir> && ctest --test-dir build-tests -LE lane )
```

The comparison is against the *same* reference as the worktree's run.
The two builds are indistinguishable on every
extraction pair, ladder row and ctest verdict, and that is the property being
re-proved.

### 6. The warning count

```sh
cmake --build build -j5 2>&1 | tee <build.log>
tests/tools/proof/warning_count.sh <build.log>
```

```
0 0
```

Product-and-test warning sites, then error lines. Vendor headers, `/usr` and
the generated IDL are excluded; the three vendor roots come from
`$OPENDDS_INSTALL_DIR`, `$COIN_OR_INSTALL_DIR` and `$HIGHS_INSTALL_DIR`, which
is where the build itself gets them, so the filter and the build cannot
disagree about where the vendor is. Both numbers must be 0, in both build
trees, at both `Debug_Output` values.

### 7. The debug census

```sh
python3 tests/tools/proof/debug_output_census.py | tail -3
```

```
BEHAVIOR/UNSURE total: 614
```

Every `#if Debug_Output` region in the tracked C++ sources, split into
statements and classified DIAGNOSTIC / BEHAVIOR / UNSURE. The total at the
release is 614: three deliberate `(void)actionName;` arms, 591 statements with
which a region builds its record before printing it, which the census does not
take for a diagnostic sink, and 20 locals read through a getter for the
narration (a name in 14, a filter expression, a DDS object in 4, the reduced
costs). A statement in the list that is none of these *does* something inside a
debug region, which is the defect class the census exists to catch.

Two tools ask the neighboring question, in both directions:

```sh
python3 tests/tools/proof/d2_gate.py <needles-file>
python3 tests/tools/proof/debug_output_census.py --json <census.json>
python3 tests/tools/proof/reverse_sweep.py <census.json>
```

`d2_gate.py` takes strings the harness parses and reports which are written
only under a `Debug_Output` arm. `reverse_sweep.py` goes the other way: it
takes every literal written inside a debug region and finds the consumers that
read it -- including consumers that spell it as a regex, which a plain string
search would miss.

---

## Rules that are not optional

**One lane at a time.** Every lane uses a constant DDS domain and InfoRepo port.
Two at once discover each other and every participation count in both runs is
wrong. `capture_all.sh` and `run_ladder.sh` are sequential; ctest enforces the
same thing with `RUN_SERIAL` and a `RESOURCE_LOCK` per domain.

**No stray processes.** Check `pgrep -a pf_` before and after; each capture
records both. Never clean up with `pkill -f` -- the pattern matches the shell
running it.

**Never flip the worktree.** The other `Debug_Output` value's proof comes from a
copy (`make_dbg0_copy.sh --value 1`).

**Restore what you disturb.** `ladder_check.sh` restores the ladder record
itself. Nothing else here writes inside the repository.

**Re-read the reference's provenance.** A capture is only a reference for the
commit it is taken at. `compare.py` cannot tell you that the two sets came
from different trees; only the `README.md` inside the reference directory can,
and that is what it is for.

**Never hand-edit a stored reference.** A file under
`tests/fixtures/proof_reference/` is written by the capture and copied in.
Editing one to make a comparison pass destroys the only thing it is worth.
A deliberate change of verdict is re-baselined -- a new `<sha>` directory that
replaces the old one, with the ledger saying why -- or, for a compared file
that an explained edit moved, re-recorded in place with the capture's bytes
and noted in that directory's README.

---

## Machine paths

Nothing in this directory refers to `/tmp` or to any machine path. The
capture the tools compare against is tracked under
`tests/fixtures/proof_reference/`, chained back to an earlier capture by a
comparison recorded in that directory's own `README.md`.








