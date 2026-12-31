# PlasticFog end-to-end regression harness

Scripted replacement for the manual 8-process run. It stages a private copy of
the seven service directories, launches the full DDS constellation on an
isolated domain, waits for the RMP to finish, and asserts on the two known-good
objective values.

**The harness stages copies and never runs in the tracked directories.** Every
process gets `cwd = <workdir>/<service>`; the repo's `app/`, `reg/`, `ovr/`,
`rmp/`, `sub1/`, `sub2/`, `sub3/` are read-only inputs. This matters because the
services write into their working directory at runtime: `rmp/` and `sub*/`
receive framework-generated `.zpl`/`.data`/`.mps`/`.tbl`/`.block` files over DDS,
`reg/` creates `pf_ServicesRepo.db`, and the app writes `Test2Graph.g`/`.gmap`.

## Usage

```bash
tests/e2e/run_scenario.sh --scenario pf002
tests/e2e/run_scenario.sh --scenario pf001 --keep
tests/e2e/assert_scenario.sh tests/e2e/.runs/20260808T012345Z-pf002 pf002
```

| Option | Default | Meaning |
|---|---|---|
| `--scenario pf001\|pf002` | *(required)* | installs `app/Pf_001.zpl` or `app/Pf_002.zpl` as the staged `app/Pf.zpl` |
| `--domain N` | `200` | DDS domain id, written into every staged `pf_Domain_Id.ini` |
| `--inforepo-port P` | `12346` | `DCPSInfoRepo` TCP port |
| `--timeout S` | `300` | seconds to wait for the solve to complete |
| `--workdir DIR` | `tests/e2e/.runs/<UTC>-<scenario>` | staging directory |
| `--keep` | off | retain the workdir on success (**always** retained on failure) |
| `--omit NAME[,NAME]` | *(none)* | do not launch these services — the test-the-test hook, e.g. `--omit sub2` |
| `--degrade NAME` | *(none)* | fault injection: run with a 20 s subproblem reply timeout and kill `NAME` (`sub1`/`sub2`/`sub3`) after its first cost reply -- `SIGTERM`, then `SIGKILL` if it outstays `PF_E2E_KILL_GRACE_MS`, then confirmation that it left; switches assertions to `degraded` |
| `--inject-stale` | off | fault injection: publish one SUBPROB_SOLUTION sample with correct ids and `iterCount=999999`; adds the stale-reply assertion naming the published sample. Registered as `pf_e2e_pf002_inject_stale` -- see below |
| `--degrade-mode MODE` | `first-reply` | with `--degrade`: `first-reply` kills the target after its first cost reply, `pre-solve` before the solve (the readiness window names it), `liar` kills nothing -- the target's line carries `--chaos NAME=lie_ready_without_reply` and the reply limit names it |
| `--chaos SERVICE=SPEC` | *(none)* | put `PF_CHAOS=SPEC` on ONE service's launch line (`reg`, `ovr`, `rmp`, `sub1`, `sub2`, `sub3` or `app`); the service judges the spec (docs/design/chaos_mode.md) |

`assert_scenario.sh` takes an optional third argument, the assertion profile:
`strict` (default) or `degraded`.

Exit status is 0 on PASS, 1 on FAIL, 2 on usage error.

## Fault injection

### `run_engines.sh --chaos SERVICE=SPEC` -- the product's own faults

Puts `PF_CHAOS=SPEC` on ONE service's launch line (`reg`, `ovr`, `rmp`, `sub1`,
`sub2` or `app`) as an `env` prefix; it is never exported. The `lr-*` lanes
launch through `run_document.sh`, which has no per-service environment, so there
the spec rides on `run_document.sh`'s `env` line with the lane's own variables.
The service judges the spec: anything it does not define is refused at start
with `chaos.invalid_spec: ...` and the service exits 1. The faults, their seams
and the discipline are in `docs/design/chaos_mode.md`; the reference lanes, the
ladder and the proof capture never set a knob.

### `run_nested.sh --chaos SERVICE=SPEC` -- the same, for the nested constellation

The same shape on the nine-process constellation: `PF_CHAOS=SPEC` on ONE of
`reg`, `ovr`, `rmp`, `rmp2`, `sub1`, `sub2` or `sub3`, as an `env` prefix on its
launch line. It is a `--pause-when before-submit` option (refused with any other
mode), and the lane's verdict then gains `assert_nested_chaos.sh`'s: every named
fault's `chaos=<fault> applied` line on that service's stderr, no
`chaos.invalid_spec`, no sanitizer report or fatal signal on its streams, and the
service leaving on SIGTERM at teardown. Lane `pf_e2e_pf003m_pause_before_submit_chaos`.
Two application processes are named too: `app1` and `app2`, campaign 1's and
campaign 2's `pf_App` (the names `start_campaign` gives their streams), the spec
as an `env` prefix on that `pf_App`'s launch line and nowhere else.

Two more before-submit options. `--service-env
SERVICE=VAR=VALUE` (repeatable) puts `VAR=VALUE` on one service's launch line the
same way; `VAR` is `PF_SUBPROB_REPLY_TIMEOUT_SECONDS`, `PF_BATCH_PRICING` (a master refuses `PF_BATCH_PRICING=0` at startup, by name), or the configuration key
`pf.hosting.ready_timeout_s` (the readiness window; it goes on that service's
`PF_CONFIG`), and `VALUE` a whole number (seconds for the two waits); anything else is refused (`PF_CHAOS`
goes through `--chaos`; the retired `PF_SUBPROB_READY_TIMEOUT_SECONDS` is
refused by name). `--expect-abort CODE` makes the
lane's verdict the named abort instead of the solve: `assert_nested_abort.sh`
checks that every campaign's application exits 9 with the envelope naming ONLY
the `--chaos` service (which must be the mid, `rmp2`: the one child here whose
default policy is Abort) with `CODE`, the root's matching no-solution outcomes,
for `transport.children_not_ready` the named WARNING and a readiness summary
closing within a second of its window, no `transport.stale_reply` on any service
stream, the wall time under 60 s (plus the root's reply deadline for
`transport.timeout`), and no SIGKILL. Under `--expect-abort` the resume follows
campaign 2's end instead of a pause routing that an aborted campaign never
produces.

### `--degrade NAME` -- a subproblem that dies mid-solve

```bash
tests/e2e/run_scenario.sh --scenario pf002 --degrade sub2 --domain 250 --inforepo-port 12350
```

The whole constellation is launched with `PF_SUBPROB_REPLY_TIMEOUT_SECONDS=20`
(via an `env` prefix on each service, never by exporting into the harness's own
environment, so a strict run in the same shell afterward is unaffected). A
watcher blocks on `NAME.out` for `$PF_MARK_SUBPROB_PUBLISH_BEGIN` and kills that
service on the first occurrence, i.e. after it has already returned one real
distributed column.

It blocks with `tail -F` rather than polling. A 0.1 s poll loop can land
the kill *after* the ~1.5 s solve has already finished -- the fault is then
injected into nothing. Both ends are bounded (`grep -m1` closes the pipe,
`timeout` caps the no-marker case) so no descendant outlives the run.

**The kill discipline.** Sending a signal is not injecting a fault.
The kill is a sequence, and the same one is used by the `--degrade` watcher
(both `--degrade-mode` values) and by the self-test below:

1. **`SIGTERM`** -- the graceful path stays exercised: it is the same signal
   teardown sends, and the service still leaves through its own cleanup.
2. **grace** -- `PF_E2E_KILL_GRACE_MS` milliseconds (default `250`) for the
   target to go, polled on its `/proc` state rather than on `kill -0`, which
   succeeds on a zombie and would report every graceful exit as a survivor.
3. **`SIGKILL`** -- for a target still there when the grace expires.
4. **confirmation** -- the pid is polled until it is really gone. If it never
   goes, the **run fails** with `target did not exit`. A run is never carried on
   past a fault injection against a live target.

The kill happens **inside** the `tail -F | grep -m1` pipeline, in the block that
reads the matched line, and that placement is load-bearing. It used to happen
after the pipeline, and a pipeline is not finished when `grep -m1` matches:
bash waits for `tail` too, and `tail` learns its reader is gone only when it
next writes into the closed pipe -- which, while the target is flooding its own
stdout mid-solve, is a backlog away. Measured here at 13-16 ms against a pf002
pricing phase 24 ms wide; reading the line and killing from the consumer costs
0.2 ms. The old placement lost the race about once in ten runs, and a lost race
read as two failing consequence assertions.

Each kill records what it actually did, in `summary.txt` and on stdout:

```
  degrade: sub1 published a cost reply; SIGTERM sent to pid 1898294; exited after 76 ms on TERM
```

A run that needed `KILL` is not a failure; it is recorded as `on KILL`.

DIP responds to the missing replies by pricing that block locally with CBC, on
the master's own copy of it (a stand-in for the killed service), so the solve
still completes, and reports `Feasible`: a campaign that finishes over a
stand-in claims no proof of the original problem (the honest end;
`docs/configuration/correctness_contract.md`, section 2). That is exactly why the
`degraded` profile exists: the run must not be allowed to pass as a 5.33
reproduction, and the degradation must be *recorded* rather than silently
absorbed. Observed shape at `--degrade sub1` on pf002: `sub1` answers 1 or 2 of
the 8 requests, the RMP emits one `transport.timeout` record for that block and
prices it locally from then on, and the wall clock rises from ~2 s to ~22 s --
the one reply timeout it waits out before it gives up on the block.
### `--inject-stale` -- a reply that answers nothing

Publishes one SUBPROB_SOLUTION sample with the correct correlation quadruple and
`iterCount=999999`, to prove `pf_SubprobSolution_Listener` rejects it. Requires
`pf_InjectStaleCosts`, which is built only with `-DPF_BUILD_TEST_TOOLS=ON` (the
`tests` preset builds it into `build-tests/`),
and registered as the lane `pf_e2e_pf002_inject_stale`:

```bash
cmake -S . -B build-tools -DPF_BUILD_TEST_TOOLS=ON
cmake --build build-tools --target pf_InjectStaleCosts
PF_INJECT_TOOL=build-tools/pf_InjectStaleCosts \
  tests/e2e/run_scenario.sh --scenario pf002 --inject-stale \
  --domain 250 --inforepo-port 12350
```

**Where the tool is looked for.** `-DPF_BUILD_TEST_TOOLS=ON` is set by the
`tests` preset and not by the default `build` preset, so the binary normally
lives in `build-tests/` and not in `build/`. `run_scenario.sh` searches, in
order: `$PF_TEST_TOOLS_DIR` (when set: the test tools of another
build), `$PF_BUILD_DIR` (whatever build tree the run is already using), then
`build-tests/`, then `build/`. `PF_INJECT_TOOL` overrides the search outright
and is the only override -- there is no second spelling of it. The armed line in
`summary.txt` names both the path and which of the two answered, e.g.
`inject-stale: armed; tool=.../build-tests/pf_InjectStaleCosts (from search)`,
and when nothing is found the error prints the paths it searched. Without this
lookup the harness would look only in `build/` and report "not built" for
a tool that is built, so the flag would never once run.

**What it does, and why the lease matters.**
Without the lease below, every `--inject-stale` run ends `transport.discovery_failed`,
and that is no discovery race lost to a two-second solve:
the RMP's SUBPROB_SOLUTION reader REQUESTS DDS liveliness (AUTOMATIC, a 15 s
lease; `App_Rmp_Service.cpp`), a writer matches it only when its OFFERED lease is
no longer than the requested one, and a writer that copies the leaf's
durability and transport priority and leaves liveliness at its default -- an
infinite lease -- is never matched, whatever the timing (three joins at an
idle constellation, none matched in 60 s). The tool
offers the leaf's own lease (AUTOMATIC, 5 s; `App_Subprob_Service.cpp`), matches
a settled constellation in about 50 ms, and says
`transport.incompatible_qos last_policy_id=<n> total_count=<n>` on its stderr
when an offered policy is what a reader refused. The gate `PF_E2E_STALE` is
retired and the lane `pf_e2e_pf002_inject_stale` is registered (its own wire,
domain 260 / port 12360).

The trigger is unchanged: the watcher starts the tool at the RMP's first price
publish, reads the correlation quadruple from the target's own stdout, and
publishes one sample with `iterCount=999999`. Whether a round is in flight when
the sample lands does not matter -- the RMP rejects a reply that answers no
outstanding request with the same `transport.stale_reply` record (`reason=no
outstanding request` after the solve, an iteration or id mismatch inside it) --
so the one-shot tool needs no armed form. THE ASSERTION NAMES THE SAMPLE:
`run_scenario.sh` writes the published quadruple and iteration into
`<workdir>/injected_stale`, and `assert_scenario.sh` passes only on a
`transport.stale_reply` record in `rmp.err` carrying those ids as `got_rmp_id`,
`got_rmp_service_id`, `got_subprob_id`, `got_subprob_service_id` and
`got_iteration=999999`; a tool that published nothing fails the check. Measured
on the hand wire (domain 272): `RESULT: PASS (pf002, 3s)`, the tool
matched after 50 ms, one `transport.stale_reply` naming the published sample.

**`--degrade` and the 22 s.** A
target killed after its first reply is named by THE BOUND, not the deadline:
its writers unmatch (at once after a SIGTERM's orderly exit, about 2 s after a
SIGKILL), the RMP's peer-liveness set marks it, and the reply wait for its
block ends within one 100 ms slice with `transport.peer_lost
scope=subproblem:<id>; host=<h>; phase=reply; round=<r>; block=<b>; lease_s=5;
transition=unmatched` -- the block then priced as a reply timeout is (the
envelope's code stays `transport.timeout`, its degradedBlocks reason is
`peer_lost`); measured under ctest: `RESULT: PASS (pf002, 3s)`, the
mark 0.03 s after the SIGTERM, the wait ended 84 ms later.
A target that stays MATCHED but silent still costs the RMP
ONE reply timeout (20 s in this harness) for its block, and then nothing more:
under Substitute the round-skip
(`pf_DecompApp.cpp`) never publishes to a substituted block again,
so the run ends in about 22 s with exactly one `transport.timeout` record and
`round_skipped_after_substitution` for every later round (measured: 23 s,
one timeout at round 2, six round-skipped lines; under `--policy sub1=abort` 23
s too) -- one timeout for the block, never one per
round.
Under
`--degrade-mode pre-solve` the target never adopts the campaign's module, so the
run ends at the RMP's READINESS WINDOW (60 s) by `transport.children_not_ready`
naming it, Abort by the built-in default (`pf_ApplyChildrenNotReadyDefault`,
DESIGN_FAILURE_POLICY.md P2), never by a reply timeout; the degraded profile's
two consequence checks read that code when `<workdir>/degrade_mode` says
`pre-solve`.

The correlation ids are read from the target subproblem's own stdout, which
prints the exact quadruple it parrots back to the RMP. Directory names are not
usable for this: `sub1`'s service id is 10058, not 10038.

### `PF_E2E_SELFTEST_NODIST=1` -- the participation gate's self-test

**Not a scenario.** It is reachable only through the environment variable, it
takes no command-line flag, and it refuses to combine with `--degrade` or
`--inject-stale` or to run against anything but `pf002`. Its only purpose is to
prove, on demand, that the participation assertion in `assert_scenario.sh` can
fail.

```bash
PF_E2E_SELFTEST_NODIST=1 tests/e2e/run_scenario.sh --scenario pf002 \
  --domain 250 --inforepo-port 12350       # EXPECTED to exit 1
```

The constellation is launched normally but with
`PF_SUBPROB_REPLY_TIMEOUT_SECONDS=1`, and a single watcher SIGTERMs all three
subproblem services the instant `rmp.out` first shows
`$PF_MARK_PRICE_PUBLISH_BEGIN`. The blocks then time out in about a
second each, DIP prices every one of them locally with its internal CBC
fallback, and the solve finishes with the **correct** objective -- and with
the word `Feasible` and `BestLB = none`: every block is priced on a stand-in,
the master's own copy of it, and the master says so.

That is the point. A run of this shape can come out as:
objective 5.33, status `Optimal`, the right generate-vars count and the right
three path lengths, while every `REDUCED_COSTS` write fails and the
subproblem services publish nothing at all. A harness that asserts only the
answer sees DIP reproduce the answer and notices nothing. Sections
1, 3 and 4 of `assert_scenario.sh` still pass under this mode; section 2 fails
on the honest word, `Feasible` where the strict profile wants `Optimal`, and
section 3b fails, which is exactly the discrimination the section is there
for.

Observed shape: `RESULT: FAIL`, with `objective`, `generate-vars` and
`path lengths` `PASS`, three `participation` lines `FAIL`, and
`status: Feasible (expected Optimal)` `FAIL` -- the master priced every block
on a stand-in and says so. Reply counts
land at 1 per service rather than the 0 the mode aims at (2-4 with the detection latency
in the kill path): the subproblems are fast
enough to answer the first pricing round before the watcher's inotify wakeup,
and `SIGTERM` is only observed at the top of the subproblem event loop, so any
solve already in flight still publishes its reply -- the three children here
leave 83, 89 and 108 ms after their signals. The count-**equality** check is
therefore what fires rather than the count-zero check. Both are hard failures
and either one proves the gate; the counts have been stable across repeated
runs.

It is deliberately **not** built by reverting the `pf_ReducedCosts.cpp`
`register_instance` correction. That defect's behavior depends on stack layout, so a
revert may keep working and cannot be made to fail on demand -- the
non-reproducibility is itself the point. This mode forces the blind spot
directly instead.

**In ctest: `pf_e2e_selftest_nodist`.** That entry runs
`tests/tools/selftest_nodist_expect.sh`, not `run_scenario.sh` directly. The
self-test is supposed to exit non-zero, and `WILL_FAIL` would accept *any*
non-zero exit -- a broken build, a constellation that never came up, a staging
error -- and record it as this test passing; `WILL_FAIL` is used nowhere in this
suite for that reason. The wrapper asserts the shape of the failure instead, and
all four of these must hold:

- **(a)** the scenario exited non-zero;
- **(b)** a strict `FAIL  participation:` line is present;
- **(c)** the `selftest: SIGTERM sent to ... at the RMP's first price publish`
  lines are present **and every one of them carries an `exited after ... ms on
  TERM|KILL`**, so the run really is the no-distribution run and not some
  other accident -- and not a run in which a child outlived its kill and went
  on answering while the participation check is being read;
- **(d)** the one other `FAIL` line is
  `FAIL  status: Feasible (expected Optimal)`, and it is present: a master
  that priced every block on a stand-in says `Feasible` (the honest end), and
  a run whose block claimed more than that, or any further `FAIL` line, fails
  this condition.

Each condition prints its own verdict, so a failure names which one did not
hold. The SIGTERM lines are written by a background watcher straight into
`summary.txt` and never reach stdout, which is why the wrapper reads the workdir
rather than the console; it passes `--workdir` so that it owns that directory,
and removes it when all four conditions held.

## The suite: what runs under ctest

Every consumer in this directory is registered, because a harness that nothing
runs decays without anyone noticing. The suite is **113** tests: **33** carry the
`lane` label and **80** do not, so `ctest -LE lane` is the fast suite and
`ctest -L lane` is everything that stands up a DDS constellation.

| ctest entry | what it runs | lock |
|---|---|---|
| `pf_e2e_pf001` | `run_scenario.sh --scenario pf001` | `dds_lane_200` |
| `pf_e2e_pf002` | `run_scenario.sh --scenario pf002` | `dds_lane_200` |
| `pf_e2e_pf002_degrade` | `run_scenario.sh --scenario pf002 --degrade sub1` | `dds_lane_200` |
| `pf_e2e_selftest_nodist` | `tests/tools/selftest_nodist_expect.sh` | `dds_lane_200` |
| `pf_e2e_reuse` | `run_reuse.sh` | `dds_lane_250` |
| `pf_e2e_inline` | `run_inline.sh` | `dds_lane_250` |
| `pf_e2e_pf003m_pause_before_submit` | `run_nested.sh --pause-when before-submit` | `dds_lane_250` |
| `pf_e2e_pf003m_pause_before_submit_c1` | `run_nested.sh --pause-when before-submit --pause-target cell_c1` | `dds_lane_250` |
| `pf_e2e_<lane>`, 22 of them | `run_engines.sh --lane <lane>` | `dds_lane_260` |
| `pf_e2e_pf004b_update` | `run_resource.sh --update-lane --domain 260 --inforepo-port 12360` | `dds_lane_260` |
| `pf_e2e_fi_k1_terminal_failure`, `pf_e2e_fi_rider_drop`, `pf_e2e_fi_rider_stop`, `pf_e2e_fi_rider_update` | `run_engines.sh --lane pfe006-k1-fail\|pfe006-rider-drop\|pfe006-rider-stop\|pfe006-rider-update --domain 260 --inforepo-port 12360` | `dds_lane_260` |
| `pf_e2e_fi_resource_wrap`, `pf_e2e_fi_resource_leaf_killed` | `run_resource.sh --domain 260 --inforepo-port 12360 --allocation-wrap <build-tests>/pf_InjectAllocation`, `--kill-after-first-cut robot_a` | `dds_lane_260` |
| `pf_e2e_lr-remote-abort_chaos` | `run_engines.sh --lane lr-remote-abort --chaos rmp=delay_terminal_event_ms:1500` | `dds_lane_260` |
| `pf_e2e_pf003m_pause_before_submit_chaos` | `run_nested.sh --pause-when before-submit --chaos rmp=hold_callback_ms:1500` | `dds_lane_250` |
| `pf_e2e_pf003m_pause_before_submit_c1_chaos` | `run_nested.sh --pause-when before-submit --pause-target cell_c1 --chaos rmp2=delay_module_adoption_ms:2000` | `dds_lane_250` |
| `pf_e2e_pf003m_pause_before_submit_c1_chaos_timeout` | the same with `delay_module_adoption_ms:8000 --service-env rmp=pf.hosting.ready_timeout_s=5 --expect-abort transport.children_not_ready` | `dds_lane_250` |
| `pf_e2e_pf003m_pause_before_submit_c1_chaos_drop` | `run_nested.sh --pause-when before-submit --pause-target cell_c1 --chaos rmp2=drop_first_price_samples:1 --service-env rmp=PF_SUBPROB_REPLY_TIMEOUT_SECONDS=10 --expect-abort transport.timeout` | `dds_lane_250` |
| `pf_e2e_pf003m_pause_before_submit_c1_chaos_depart` | `run_nested.sh --pause-when before-submit --pause-target cell_c1 --chaos app1=client_depart_after_campaign` | `dds_lane_250` |
| `pf_e2e_pf003m_stop_c1_substitute` | `run_nested.sh --pause-when before-submit --pause-target plant --pause-hold-seconds 2 --stop cell_c1` | `dds_lane_250` |
| `pf_e2e_pf003m_stop_c1_abort` | the same with `--stop-policy abort` | `dds_lane_250` |

Every one is `RUN_SERIAL TRUE` with `TIMEOUT 900` and a `RESOURCE_LOCK`, and the
lock is named for the DOMAIN rather than for the script, because the domain is
what the collision actually is: `run_scenario.sh` is domain 200 / InfoRepo port
12346, `run_reuse.sh` and `run_inline.sh` are BOTH domain 250 / port 12350 and
so share one lock with each other, and the engine lanes are domain 260. Three
wires, three locks. `pf_DocumentLane` (`run_document.sh` on pfi001, not a
`lane`-labeled test) runs on domain 260 too and takes `dds_lane_260`.


The last two engine lanes, `lr-remote-abort` and `lr-remote-substitute`
are the remote arms of `tests/fixtures/lr/local_fail`: the first
lanes that route a REPORTED leaf failure. Their document is all-inline, so
`run_engines.sh` drives them through `run_document.sh` on the engine lanes'
domain; `run_document.sh`'s own verdict, which expects `Optimal`, is kept in the
lane workdir's `document.log` and the lane's verdict is its own assert script's.

`pf_e2e_lr-remote-abort_chaos` is `lr-remote-abort` under the
chaos knob `delay_terminal_event_ms:1500`: the RMP holds its terminal event back
1.5 s after the abort. Its verdict is `assert_lr_remote_abort.sh`'s, unchanged,
plus `assert_lr_remote_abort_chaos.sh`'s: `chaos=delay_terminal_event_ms applied`
in `rmp.err`, exactly one `recordAbortEscalation`, and ZERO `reportRejected`
records at `st_NONE` on any stream -- the abort waited for the terminal event
instead of resetting the machine under it. It is not an engine lane for the
proof capture (it is not in `tests/tools/proof/engine_lanes.txt`) and not a
matrix row.

Two fast (non-`lane`) entries came with it: `pf_Chaos`, the parser's unit test
(docs/design/chaos_mode.md), and `pf_Conductor_Supervisor_Probe_Chaos`, the Q1
supervisor probe (`pf_Conductor_Supervisor_Tests --q1-only`) with the ctest
`ENVIRONMENT` property `PF_CHAOS=delay_match_ms:500` (the status reader is
created 500 ms after the writer, and the probe's wait for both sides of the match
still delivers the first write; every cycle prints `matched=<w>/<r> before first
write`). And `pf_PromptPack_Conformance` checks one more thing:
`<socket>.lock` names the pid the daemon reports from `--json ping`.

`pf001` and `pf002` carry the `e2e;lane` labels, `TIMEOUT 900` and a lock, so
this pair, which must never run
beside a second constellation, never does.

The two `pf003m_pause_before_submit` entries are the two
pause-before-submit modes. `run_nested.sh` is
domain 250, so they take `dds_lane_250` beside the reuse and inline lanes. They
are matrix rows `V9` and `V10` in `tests/tools/lanes.txt`; they are NOT in the
proof capture, which sweeps `tests/tools/proof/engine_lanes.txt` and the two
`run_scenario.sh` scenarios only. The `V10` verdict
(`pause_before_submit_c1_verdict`, which `_c1_chaos` and `_c1_chaos_depart`
keep) asserts campaign 2's application exit 10 and status `feasible` -- a
campaign that finishes over a stand-in for the paused block claims no proof of
the original problem (the honest end) -- and that
campaign 2's root envelope lists C1's block in `substitutedBlocks` (C1's service
id, cause `paused`) while campaign 1's lists none: the mid names the block it
priced in place of the paused C1 on its answer.

`pf_e2e_pf003m_pause_before_submit_chaos` is the `V9` lane under
the chaos knob `hold_callback_ms:1500` on the root RMP's launch line
(`run_nested.sh --chaos SERVICE=SPEC`, the shape of `run_engines.sh`'s option; a
`--pause-when before-submit` option only): the root's child-status hook holds
the block map it loaded from its `pf_Shared` slot 1.5 s, on the pause
acknowledgment it reads just before campaign 2's module retires campaign 1's.
Its verdict is the `V9` verdict, unchanged, plus `assert_nested_chaos.sh`'s:
`chaos=hold_callback_ms applied` in `rmp.err`, no `chaos.invalid_spec`, no
sanitizer report or fatal signal on `rmp`'s streams, and `rmp` left on SIGTERM
at teardown. It is not a matrix row and not in the proof capture. One fast entry
came with it: `pf_Shared`, the slot's unit test
(docs/design/shared_object_rule.md). Under the hold the base verdict's NOTE line
reads `pause_ack_observed 1` where the plain `V9` run reads 0: the hold delays the
acknowledgment's processing past the point that counter distinguishes. A NOTE
is a measurement, not a check; the knob lane's base verdict is its PASS lines.


The three `pf003m_pause_before_submit_c1_chaos*` entries are
the `V10` lane under the readiness barrier's knobs, all on the mid (`rmp2`), none
a matrix row or in the proof capture (docs/design/readiness_barrier.md):

- `_c1_chaos`: `delay_module_adoption_ms:2000`, inside the root's readiness
  window. The root waits about 2000 ms for the mid's `state.module_adopted` and
  only then publishes round 1. Verdict: `V10`'s, unchanged, plus
  `assert_nested_chaos.sh`'s, which for this fault also checks that the mid
  published `module_adopted` after each delay, that a `state.children_ready`
  record exists on an RMP stream (the waits printed as NOTEs), and that no
  service stream carries `transport.stale_reply` (no reply discarded as stale).
- `_c1_chaos_timeout`: `delay_module_adoption_ms:8000` against a 5 s window on
  the root's line. Every campaign ends in the abort envelope naming only the mid
  with `transport.children_not_ready` (`--expect-abort`), exit 9, in about 14 s.
- `_c1_chaos_drop`: `drop_first_price_samples:1` -- the mid adopts, reports
  ready, and ignores its first price sample of each campaign, which is the lost-first-sample
  symptom after adoption. The named outcome is the root's reply-timeout record
  for the mid (`transport.timeout`; the mid's default policy is Abort) and the
  abort envelope inside the root's reply deadline, 10 s on its line (the 600 s
  default exceeds the application's 300 s window), plus 60 s. The
  lane also ends in its window WITHOUT that line: the root's deadline is
  bounded by the campaign's remaining results window less a margin (269-270 s
  against the 300 s window), campaign 1 exits 9, and nothing is
  SIGKILLed (545 s in all).

`pf_e2e_pf003m_pause_before_submit_c1_chaos_depart` is the
`V10` lane under the sixth fault, `client_depart_after_campaign`, a flag with no
argument, on campaign 1's application (`--chaos app1=client_depart_after_campaign`):
`pf_App` departs the instant its final envelope arrives, before its results
document and snapshot. Its verdict is `V10`'s, unchanged, plus
`assert_nested_chaos.sh`'s: `chaos=client_depart_after_campaign applied arg=0` in
`app1.err`, no `chaos.invalid_spec`, no crash marker on app1's streams, app1 not
SIGKILLed, and -- this fault's own check -- a `phase=departure; order=orderly`
record (`state.client_departed`) on app1's stream after the applied line: every
`pf_App` departure is the orderly one (writers acknowledged and
deleted first, then the DataReaders, then the participant; docs/design/control_plane.md
9.7). `dds_lane_250`, not a matrix row, not in the proof capture. The fast entry
`pf_ReplyDeadline` is the bound's unit test.

The plain `V10` verdict's NOTE `own_record_dropped counts` starts
at 5: the mid's own readiness record is one more record its own
reader drops (a measurement). The fast entry
`pf_ReadinessTable` is the barrier table's unit test.

`pf_e2e_pf004b_update` is the spot update of a RESOURCE
topology; see "A spot update of a resource topology" below. It runs on domain
260 because its twin is `run_document.sh`, so it takes `dds_lane_260`. It is
matrix row `V11` and is NOT an engine lane: it is in neither
`PF_E2E_ENGINE_LANES` nor the proof capture.

Not registered, deliberately: the ladder
(see the lane blocks in `CMakeLists.txt` for why). `--inject-stale` is registered (see above).

The six real-cuOpt lanes of `run_engines.sh` (`cuopt-smoke`,
`cuopt-roles-smoke`, `pfe006-debt-cuopt`, `pfe006-farm-cuopt`,
`pfe006-sampled-cuopt`, `pfe004h-cuopt`) are registered
as `pf_e2e_<lane>`, label `cuopt`, through
`tests/e2e/run_cuopt_lane.sh <lane>`: where the session can execute a cuopt
binding (this build's pf_App asks the probe) the lane runs with
`PF_E2E_CUOPT=1`; where it cannot, the script prints one `SKIP` line naming the
probe's outcome and exits 77, and ctest reports the test Skipped. The library
and the CUDA runtime are the session's own (`PF_CUOPT_LIB`, the preloaded
`libcudart`; docs/design/engine_cuopt.md s7). `ctest -LE cuopt` leaves them out.

## The regression pair

| Scenario | Meaning | Expected |
|---|---|---|
| `pf001` | separable baseline | objective **4.75** |
| `pf002` | segment 8-7 contention (`rmp_006`) | objective **5.33**, path lengths **1.48 / 1.18 / 1.49** |

5.33 is the load-bearing value: it is unreachable by independent per-vehicle
solves, so it is the only assertion that distinguishes working distributed
coordination from broken. 4.75 validates plumbing only.

## The nested lane

`tests/e2e/run_nested.sh` (scenario `pf003m`) is the only lane with a MID node --
one service that is a subproblem to its parent and a master to its own children
at the same time. It stands up nine processes rather than eight (1 InfoRepo,
1 Reg, 1 Ovr, **2 RMP**, 3 Sub, 1 App) and asserts two levels of participation
rather than one.

| Scenario | Meaning | Expected |
|---|---|---|
| `pf003m` | nested: root couples one leaf and one MID through a shared-capacity row | objective **5.0** |

5.0 is load-bearing in the same way 5.33 is, and one step further: it is
strictly worse than the sum of the independent per-child minima, AND it can only
be reached if the mid ran a real inner campaign over its own two children. Its
assertions come from `tests/e2e/assert_nested.sh`, which is callable on its own
against any preserved workdir. The oracle is
`tests/fixtures/pf003m/Pf_003_mono.zpl`, hand-flattened and solved
independently; see `docs/design/mid_node_runtime.md`.

### `pf005x-degrade` (matrix row V5): the abort shape

`run_nested.sh --mixed-lane --mixed-degrade robot_r1` kills robot R1 under the
resource-directed mid M (1048) before the solve. A mid child is never
substituted: the lane asserts
that ABORT shape
(`assert_mixed.sh <workdir> degrade`): app exit **9**, status `error`, one
`serviceErrors` entry scoped `subproblem:1048` whose detail carries
`policy=abort; source=mid_default`, `substitutedBlocks` empty, and, where the
collector recorded a degraded block for M, the sentence "the missing-subproblem
policy aborted the campaign" and never "priced locally". Two masters abort --
the mid for R1 and the root for M -- so exactly one `recordAbortEscalation`
appears in `rmp2.err` and one in `rmp.err`, and NO st_NONE
refusal follows either; any other
`state.command_rejected` record fails the lane. The
path-scoped chain below the mid (R1's `subproblem:1048/subproblem:10048`, the
mid's own error envelope) is asserted as before.

The scenario file is always installed explicitly. `app/Pf.zpl` in the repo is the
active working copy and byte-matches neither reference file (it is content-
identical to `Pf_002.zpl` apart from a header comment), so it is never trusted.

## Runtime isolation — mandatory

Every worktree contains identical service IDs. Two constellations on one domain
**will discover each other and interleave**, silently corrupting both runs.

| Worktree | DDS domain | InfoRepo port |
|---|---:|---:|
| main (`resolvium_foundational_framework`) | 100 | 12345 |
| `pf_tests` | **200** | **12346** |
| `pf_regdb` | 300 | 12347 |
| `pf_genapp` | 400 | 12348 |

The harness defaults to 200/12346 and writes the domain into its *staged* copies
of `pf_Domain_Id.ini` only. The tracked `.ini` files are never modified —
`git diff --stat -- '*/pf_Domain_Id.ini'` stays empty.

Do not run more than one constellation at a time from this worktree.

## Launch order and readiness gates

1. `DCPSInfoRepo -ORBListenEndpoints iiop://localhost:<port> -o repo.ior` in the
   workdir; gate on `repo.ior` becoming non-empty (≤15 s).
2. `reg`, then `ovr`, `rmp`, `sub1`, `sub2`, `sub3`, then `app` — each as
   `./<binary> -DCPSInfoRepo localhost:<port>` with cwd set to its staged
   directory.
3. Each service is gated on its own startup banner, and each of the five
   registrants is additionally gated on the **cumulative count of the Register
   service's registration acknowledgment,
   `PF_REGISTRY_ACK code=registry.service_registered`, in `reg.out`** reaching
   N. The mark is `PF_LIB_REGISTER_ACK_MARK` in `lib.sh` -- every runner reads
   that constant, and `pf_RegAckMarkParity` pins it to
   `pf_RegistrationAck::kMark`. It is one line per row the registry inserted:
   unconditional (not `Debug_Output`-gated, unlike the debug narration it
   replaced), written after the INSERT commits, and never written for a
   heartbeat.
4. `app` is gated on `$PF_MARK_APP_SERVICES_RETRIEVED` in `app.out`, which proves the
   register-service round trip completed. The app then publishes the overall
   problem automatically — no operator input triggers the solve.
5. Completion is `============== DECOMP Solution Info [END  ]:` (or `Alps0261I `)
   appearing in `rmp.out`, bounded by `--timeout`.

The startup banner alone is a **weak** gate: it is printed at the top of `main`,
before any DDS setup. That is why the registration count exists — it is the
first output that proves a service is actually discoverable. Banner-based
readiness remains heuristic for `reg` itself, which has nothing earlier to gate
on.

Two service behaviors shape the launcher, both worked around here rather than
changed in production:

- **stdin must stay open for the process lifetime.** `pf_App`, `pf_RegService`
  and `pf_OvrService` block on `cin >>` in their main loops. Redirecting stdin
  from `/dev/null` makes `cin` hit EOF, the stream fails, and
  `while (!g_StopRequested) { cin >> …; usleep(0); }` becomes a 100%-CPU busy
  spin. Each service is launched against a FIFO the harness holds open `O_RDWR`.
- **stdout is block-buffered when redirected.** The services have ~1,600 live
  `std::cout` sites and the completion marker is a `\n`-terminated write with no
  flush, so it can sit in a 4 KB buffer well past the event. Every process is
  launched under `stdbuf -oL -eL`. No production code is modified.

## Teardown protocol

Runs on every exit path via an `EXIT`/`INT`/`TERM` trap:

1. `SIGTERM` every recorded PID.
2. Write a newline into every held-open stdin. `std::signal` installs with
   restart semantics, so a service blocked in `cin >>` resumes the read rather
   than failing with `EINTR`; the newline lets the loop iterate once and observe
   `g_StopRequested`.
3. Wait up to 10 s.
4. `SIGKILL` any survivor **and name it in the summary** — needing SIGKILL is a
   reportable observation, not a silent cleanup detail.
5. Terminate `DCPSInfoRepo`.

Termination is **by recorded PID only**. A pattern-based sweep such as
`pkill -f pf_RmpService` would reach the sibling worktrees' constellations.

After a run, confirm nothing leaked:

```bash
pgrep -f 'pf_(App|RegService|OvrService|RmpService|SubService)|DCPSInfoRepo'
```

## Inspecting a preserved workdir

**A passing lane keeps nothing; a failing lane keeps its run.** Every runner
removes, when its run passes, the workdir it made under `tests/e2e/.runs` --
the like-for-like runner (`tests/e2e/lfl/run_lfl.sh`) its whole run directory,
row table and trajectory included, the lane's own log carrying each row's line
-- and keeps it whole when the run fails. `--keep` retains a passing run; a
workdir or work root the caller named (`--workdir`, `--workroot`) is the
caller's and is never removed.

### The retention policy for `tests/e2e/.runs` (HYG)

A retained workdir is not kept forever. Every runner that creates a
`tests/e2e/.runs/<UTC>-<name>` workdir (`run_scenario.sh`, `run_engines.sh`,
`run_nested.sh`, `run_document.sh`, `run_reuse.sh`, `run_inline.sh`,
`run_resource.sh`, `run_workbench.sh`, `run_generalized.sh`) calls
`pf_lib_prune_runs` in `lib.sh` right after creating its own. The rule:

* candidates are the directories directly under `tests/e2e/.runs` whose name
  starts with a `YYYYMMDDTHHMMSSZ-` stamp; sorted by name, the newest
  `PF_RUNS_KEEP` (default **20**) are kept and the rest are removed;
* a candidate whose mtime is younger than **60 minutes** is never removed (an
  in-flight run from another window);
* a candidate holding a file named **`KEEP`** is never removed -- `touch
  <workdir>/KEEP` pins evidence you want to outlive the policy;
* `PF_RUNS_KEEP=0` on the shell line of a run disables the prune for that run.

The run's own workdir counts toward the 20, so at steady state each new run
removes the oldest unpinned one. The function refuses any directory that does
not end in `/tests/e2e/.runs` and removes only `<runs>/<candidate>`. It prints
one line, `prune_runs: kept=K removed=N`, to stderr and nothing to stdout, so
no verdict, capture or summary.txt carries it. Workdirs a proof tool reads are
extracted right after their own lane, and `run_config.sh` stages its runs
outside `.runs`, so a prune never takes a workdir still to be read. The first
run after the policy landed removed 184 workdirs (98G to 7.6G).

### Two documents to one constellation: `run_document.sh --then`

```bash
tests/e2e/run_document.sh --problem <doc1> --source-root <root> --then <doc2>
```

After the first campaign ends, the SAME running services are sent a second
definition document. The second document must name exactly the same services
(directory, service id and role; refused with exit 2 otherwise, before any
process starts) and reads its file resources from the same `--source-root`. Its
app runs in `app2/`, so its output sits beside the first: `app2.out`,
`app2.err`, `app2_exit_code`, `app2/results.json`, and the run prints
`then_app_exit=`, `then_status=`, `then_objective=` and `then_rounds=`. The
verdict is still the first document's; a second campaign that delivered no
envelope fails the run. Nothing is restarted between the two.

Where the second document names ANOTHER problem id, `two_problems_verdict`
gates the run as well: each campaign exit 0, optimal at its own
document's `metadata.expectedObjective`; no service printed `PF_UPDATE stale`;
every service that adopted the first document's committed revision adopted the
second's after it. `--install-as NAME=RELPATH` (repeatable) maps a file
the documents name to another file under `--source-root`: wherever the staging
resolves NAME (the named-files pass, the root-model install, and both again for
`--then`) it reads RELPATH and stages it as NAME -- a pf004b document names
`Pf.zpl`, which `tests/fixtures/pf004b` holds as `Pf_004b.zpl`. Lane
`pf_e2e_two_problems`:

```bash
tests/e2e/run_document.sh --problem tests/fixtures/pf004b/Pf_004b_twin_r2.problem.json \
    --source-root tests/fixtures/pf004b --install-as Pf.zpl=Pf_004b.zpl \
    --then tests/fixtures/pf004b/Pf_004b_other.problem.json \
    --domain 260 --inforepo-port 12360 --timeout 240
```

(problem A at revision 2, 42.0; then problem B, `pf_004b_robot_cell_other`,
committed revision 1, 40.0 -- served, never refused
as stale; `dds_lane_260`, about 8 s).

### A spot update of a resource topology: `run_resource.sh --update-lane`

```bash
tests/e2e/run_resource.sh --update-lane [--domain 260 --inforepo-port 12360] [--keep]
```

The live proof of a resource spot update, and V2's (`run_nested.sh --update-lane`) counterpart on
the Benders path. It solves pf004b, then runs `pf_App --update` against the
first campaign's snapshot with a `pf.problem_update.v1` it BUILDS IN THE
WORKDIR (`app/update_robot_a.json`: robot A's `5 * xa2` becomes `6 * xa2`, a
json_patch that replaces the model's file source with an inline copy; the
revised model is kept as `revision_Robot_A.zpl`). It then submits the
committed definition (`app/results_upd.problem.json`) to the SAME services
from `app2/`, tears the constellation down, and solves that definition alone
on a fresh one through `run_document.sh` (the TWIN, in `twin/`).
`assert_resource_update.sh` then asserts: the first campaign is optimal at
the oracle 40.0; the update exits 0 and commits revision 2; `PF_REPUBLISH`
names robot_a's `subprob_module` (`changed`) and cell's `rmp_module`
(`stub_changed`) and nothing else; the root and robot A print
`PF_UPDATE adopted service=<id> revision=2 module=<republished id>` before the
second submission and robot B does not (the lines are copied aside as
`adopt_before_submit_<dir>.txt`, because the second submission makes every
service print its own adoption line); the second campaign's status and
objective equal the twin's; the optimum moved (40 -> 42 by hand); and
the root published NO envelope between its adoption of the update and its
adoption of the second submission's module -- an update republishes and does not
solve. A republished root that carried a `cmd_SOLVE` would fail that check
with the orphan quoted (`Published OVERALL_RESULTS ... @r2...` on the root's
stream).

An update that commits but names no module to redistribute is refused after it
committed -- `ERROR: the update committed but names no module to
redistribute.` -- and the lane fails at "update accepted".

### A burst at a Benders constellation: `run_resource.sh --extra-submissions N`

```bash
tests/e2e/run_resource.sh --extra-submissions 2 [--extra-definition FILE [--extra-oracle VALUE]] [--domain 260 --inforepo-port 12360] [--keep]
```

After the first campaign the root (`cell`) is paused (pf003m's C1 command
fixtures, rewritten in the workdir for node `cell` of `pf_004b_robot_cell`),
campaign 2 is submitted from `app2/` and held in the root's pause loop at its
first round boundary (before its first allocation), and N more submissions of
the definition -- or of FILE, `--extra-definition` (the mixed burst; each
model file FILE names is staged from FILE's own directory, else from the
lane's own `app/`) -- are sent from `app3/` .. `app<N+2>/`, each with
its own `app<k>.out/.err`, `app<k>_exit_code` and `app<k>/results.json`. Once
each robot's record stream holds N more hold records or published adoptions
(`outcome=module_held;` or `outcome=module_adopted_published`, after the root
entered its pause loop) and each extra application its `PF_SUBMISSION queued`
line (at most 60 s) the root is resumed and every campaign awaited;
`burst_trace.txt` holds each step's time. The verdict is
`assert_resource_burst.sh <workdir> [<oracle>] [<extra oracle>]`, the extra
oracle `--extra-oracle VALUE` (default the lane's own), BOTH HALVES:
campaigns 1 and 2 optimal at the lane's oracle and every
extra one at its own, in submission order; each waiting submission told it
waits (at least once) and every one told it started once, each told it waits
before the resume, nothing dropped as another submission's; and for each
campaign the root queued, THE HOLD (each robot's `module_held`, then its
`module_held_adopted` with `boundary=release`, then its first
`module_adopted_published`, in that order), each robot's adoption at or after
the root's started record, THE ROOT'S NOTES (no `outcome=noted` record of that
submission before its release) and I5 (the first deadline record of the
campaign `origin=arrival`, its `queued_ms` within 100 ms of its `waited_ms`).
Lanes `pf_e2e_pf004b_burst` (N = 2, `dds_lane_260`, about 10 s)
and `pf_e2e_pf004b_burst_mixed` (the same with
`--extra-definition tests/fixtures/pf004b/Pf_004b_twin.problem.json
--extra-oracle 42.0`: the twin, robot A's 5 * xa2 -> 6 * xa2, optimum 42.0 --
tests/fixtures/pf004b/README; about 10 s), and `pf_e2e_pf004b_burst_later`
(the same with `--extra-definition
tests/fixtures/pf004b/Pf_004b_twin_r2.problem.json --extra-oracle 42.0`, the
LATER TWIN -- the twin at revision 2 -- queued behind campaign 2 of revision 1;
the same verdict: campaigns 1 and 2 optimal 40.0, 3 and 4 optimal 42.0, each
robot holding campaigns 3 and 4 to their release, none adopting a queued
campaign's module on arrival; about
10 s). The runner labels a burst by the definition it ran: the
later burst's RESULT line reads `pf004b-burst-later` (an extra definition at a
later revision than the lane's own), the mixed burst's `pf004b-burst-mixed`.

### A refused `start`: `run_nested.sh --expect-start-refused WHERE`

With `--update-lane --start-against submission`, `--expect-start-refused
completed` (after `update_c2.json`, refused at `st_COMPLETED`) or `ready` (with
`--update-doc tests/fixtures/bh2/exec-update-pf003m/update_root_caps.json`,
refused at `st_READY`): the runner does not wait for a result of the start
(about 340 s before), only (at most 30 s) for the root's line `PF_CONTROL: RMP
1038 refused start (command.start_after_update); the campaign stays completed.`
or `... the master stays ready.`, and the verdict gains THE REFUSED START: that
line whole and once, the guard's record (`command.start_after_update`,
`trigger=cmd_SOLVE`, `outcome=rejected`), no root envelope and no inner campaign
at the mid between the start and the next thing the lane sends, and the start's
sender exit 0 (a refused start exits 0 at its sender, asserted as it
is). Under `ready` the update's verdict is that document's (the root and the
mid republished, `execution_changed`), never `update_c2.json`'s. Lanes
`pf_e2e_pf003m_start_after_update` (with `--request-results-after-start`) and
`pf_e2e_pf003m_start_after_root_update`; `pf_e2e_pf003m_start_reruns` is
`--start-against submission` alone (the plain start reruns: its verdict is
campaign 1's and THE RERUN -- exactly one more envelope of the
root after the start, optimal at campaign 1's objective, and the start's
sender exit 0). All three `dds_lane_250`, 5-12 s.

```
<workdir>/
  summary.txt          configuration, launch log, timings, assertion results
  pids                 "<name> <pid>" per line, including inforepo
  repo.ior             InfoRepo object reference
  inforepo.out/.err
  reg.out/.err  ovr.out/.err  rmp.out/.err
  sub1.out/.err sub2.out/.err sub3.out/.err  app.out/.err
  stdin/*.fifo         per-service stdin FIFOs
  app/ reg/ ovr/ rmp/ sub1/ sub2/ sub3/    staged trees, post-run
```

`rmp.out` carries every assertion anchor. The staged `rmp/` also holds the
generated `Pf.mps`, `Pf.tbl` and `Pf.block`, and the staged `app/` holds
`Test2Graph.g`/`.gmap` — these are the source of the unit-test fixtures under
`tests/fixtures/`, since they are gitignored runtime artifacts and exist nowhere
in the tracked tree.

Re-run the assertions alone against a preserved workdir with:

```bash
tests/e2e/assert_scenario.sh <workdir> pf002
```

### A stop below the root: `run_nested.sh --stop NAME`

```bash
tests/e2e/run_nested.sh --pause-when before-submit --pause-target plant --pause-hold-seconds 2 --stop cell_c1 [--stop-policy abort]
```

Campaign 1 runs as usual; the root is paused before campaign 2 and holds it at
its first round head -- every child has adopted it, no request has gone out --
while the runner writes a `stop` document aimed at NAME (`cell_c1`, the mid's
child, or `line_m`, the mid) into `app/stop_hold.json` from the lane's own ids,
as it writes its pause documents, and sends it against campaign 2's snapshot;
then the resume, campaign 2 awaited, and the definition again as campaign 3.
`--stop-policy P` is C1's policy at the mid (`PF_SUBPROB_POLICY_10048=P` on
every service's line, as `--degrade-policy` delivers it). THE STOP VERDICT
(`stop_verdict`): campaigns 1 and 3 exit 0, optimal, nothing listed; the stopped
node printed its `PF_CONTROL ... stopped by command; ...` line once and answered
at least one request with `state.subproblem_stopped` at a non-zero iteration;
under `substitute` campaign 2 exits 10, `feasible` at campaign 1's objective
(it finished over a stand-in for the stopped block, and claims no proof),
`pricing` `mixed`, C1's block the one entry with the cause `stopped`, the mid's
`PF_MID_SUBSTITUTED ... cause=stopped`; under `abort` (or a stopped mid,
never substituted) campaign 2 is `halted`, exit 12, its envelope's
`serviceErrors` empty and its diagnostics naming the stopped service; and the
parent parked the cause `stopped`. Lanes `pf_e2e_pf003m_stop_c1_substitute`
and `pf_e2e_pf003m_stop_c1_abort`, about 8 s each.

`run_document.sh --expect-status halted` (the lane `pf_e2e_stop-root-halted`)
also asserts the halted envelope's SHAPE:
its diagnostics match `at the head of pricing round N (M rounds completed)` (or
the resource root's `the resource loop ended at the boundary of round N`) and
its `wallSeconds` is above 0 (`expect_halted_diagnostics=`,
`expect_halted_wall_seconds=` lines). It takes `--then` beside the status: a
second submission after a halted campaign is served.

### An update into a held Benders campaign: `run_resource.sh --update-during-pause FILE`

With `--extra-submissions N`: between the burst's hold of campaign 2 and the
resume, `pf_App --update FILE --against results.json.topology.json` from the
lane's `app/` (its output in `upd_pause.out`/`.err`, its exit in
`upd_pause_exit_code`, its PF_UPDATE/PF_REPUBLISH lines as NOTE lines), and the
resume after it has exited. Registered
as the lane `pf_e2e_pf004b_update_during_burst` (below). Measured
without the refusal below, with the update lane's own revision (robot A's `5 * xa2` ->
`6 * xa2`, built by the recipe this runner uses for `--update-lane`, baseRevision
1) and `--extra-submissions 1`: robot A adopted the update's module on arrival
inside the hold, campaign 2 (revision 1) answered `optimal 42.0` at exit 0 where
its definition gives 40.0, and campaign 3 (revision 1, queued) met robot A at
revision 2 (`PF_UPDATE stale ... action=rejected`) and ended
`transport.children_not_ready`, exit 9.

The verdict of a
burst with `--update-during-pause` is `update_refused_verdict` (not
`assert_resource_burst.sh`): every service the update reached (the
`PF_REPUBLISH` lines of `upd_pause.out`) printed `PF_UPDATE refused
service=<id> revision=<n> reason=queued_submissions`, none printed `PF_UPDATE
adopted ... revision=<n>`, and campaign 1 and every later campaign end exit 0,
optimal at the lane's oracle; the updater's exit is a NOTE (the frozen client
exits 0: it waits for `update.distributed`, not for an adoption). Lane
`pf_e2e_pf004b_update_during_burst` with the tracked
`tests/fixtures/pf004b/update_robot_a.json` (the `--update-lane` recipe's
document, byte for byte; `dds_lane_260`, about 12 s); at an earlier commit the same shape
answered campaign 2 `optimal 42.0` and ended campaign 3 exit 9.

## Assertions

`assert_scenario.sh` reads `rmp.out` for the numeric checks -- and, for the
fault-injection profiles, `rmp.err`, where `pf_Error.h` writes its structured
records. A +/-0.005 tolerance applies to every numeric check (path lengths print
with floating-point accumulation noise, e.g. `1.48000002`).

| Check | pf001 | pf002 |
|---|---|---|
| `Best solution found had quality X` — objective | 4.75, hard | 5.33, hard |
| `Status = Optimal` (tolerant of column spacing) | hard | hard |
| `Total Generate Vars` third numeric field ≥ 2 | hard | hard |
| sorted `PATH_L@…` values = {1.18, 1.48, 1.49} | n/a | hard |
| `$PF_MARK_SUBPROB_PUBLISH_BEGIN` per subproblem service | 5 each, hard | 7 each, hard |

The generate-vars count is the pricing-contract signal: under the pricing
defect it would be 1, so `≥ 2` means distributed columns really are
entering the master. Observed counts are **5** for pf001 and **7** for pf002 on
every run to date, so the check is a hard assertion for both scenarios. If
pf001 is ever seen to price fewer columns legitimately, downgrading that one
scenario to a warning is the intended escape hatch, taken only with the
evidence that pf001 prices fewer columns legitimately.

A failed distributed run ends with `Alps0202I Problem is infeasible` /
`Status        = Infeasible`; any non-`Optimal` status is treated as a failure.

### The reason beside an expectation

An expectation that a rule of the product decides carries one reason line
beside it, where the expectation is written: a comment that names the rule or
the feature that decides the value, in the product's words. For example,
beside a campaign 2 that is expected to exit 10: "a campaign that finishes
over a stand-in claims no proof of the original problem: it ends feasible,
exit 10 (the honest end)". A value is then read against its reason, never
copied from a run.

**A lane of the campaign before the oracle.** A lane whose reference is the
pricing campaign's own trajectory -- the rounds it counts, the farm's stamps,
its claim ledger, the round a rider, a fault or a command is aimed at, a
limit that cuts pricing rounds, a claim only a pricing round makes -- runs
with the oracle placed nowhere, and names that key where the lane is defined:

- in `run_engines.sh`, by `before_oracle "<reason>"` in the lane's function,
  once its `LAUNCH_ENV` is set: it adds `pf.oracle.placement=none` to the
  lane's `PF_CONFIG`, keeps the caller's own keys, and prints
  `NOTE  this lane runs with the oracle placed nowhere (pf.oracle.placement=none): <reason>`;
- for any other registered lane, by
  `pf_lane_names_key(<lane> "pf.oracle.placement=none")   # <reason>` at the
  end of the top-level `CMakeLists.txt` (`<lane>` is the test's name without
  `pf_e2e_`), which adds `PF_CONFIG` to the lane's registered environment.

Such lanes exist because the method before the oracle is still the
product's -- one key selects it -- and these lanes are its tests.

Two lanes name `pf.hosting.module_match_wait_s=0` the same way,
`pf003m_degrade_c1_substitute` and `pf003m_degrade_c1_abort`: their leaf is
dead before the solve. At the key's default the distribution service refuses
the submission first (`transport.module_unmatched`), which is that default's
own lane to test; at `0` it writes the dead leaf's module without waiting for
its reader, so that the leaf's mid meets the missing child under its failure
policy.

### A later burst at a mid: `run_nested.sh --extra-definition FILE`

THE pf003m TWIN. `tests/fixtures/pf003m/Pf_003_twin_r2.problem.json`
is `Pf_003.problem.json` with three lines changed: `"revision": 2`, the
`expectedObjective` of the twin itself (`"6.0"`), and the mid master's model
file, `M_rmp_twin.zpl` -- which is `M_rmp.zpl` with ONE coefficient moved: the
right-hand side of the mid's inner coupling row `rmp_001` is 0 (1 in `M_rmp.zpl`), so
C1 may not take p1 and C2 may not take q1, the mid can realize only m3 (cost 5,
use 0), and the optimum moves from 5.0 to 6.0 (m3 with l1; measured by
`run_document.sh` on the twin alone: 5.999999999995). The rest of its metadata
(description, oracle, hand enumeration) is the base's and describes the base.
pf003m has no README of its own; this paragraph is the twin's account.

```
tests/e2e/run_nested.sh --pause-when before-submit --pause-target plant --pause-hold-seconds 10 --extra-submissions 1 --extra-definition tests/fixtures/pf003m/Pf_003_twin_r2.problem.json
```

`--extra-definition FILE` (with `--extra-submissions`) makes the extra
submissions of FILE: FILE and each model file it names are staged into `app/`
from FILE's own directory (a name `app/` already holds with other bytes is
refused). The RESULT line reads `pf003m-burst-later` and the verdict is
`burst_later_verdict`: campaigns 1 and 2 at campaign 1's objective, each extra
campaign at FILE's `metadata.expectedObjective`, the mid's `PF_ADMISSION held
service=<mid> revision=<FILE's> ...` line for each extra campaign, and the
root's envelopes in submission order. Lane `pf_e2e_pf003m_burst_later` (
`dds_lane_250`, about 16 s): the mid holds campaign 3's release, never
adopting revision 2 inside campaign 2, which would be lost (exit 9).

### A stop at a robot: `run_resource.sh --stop NAME`

```
tests/e2e/run_resource.sh --extra-submissions 1 --stop robot_a --domain 260 --inforepo-port 12360
```

With `--extra-submissions`, `--stop NAME` writes a `pf.problem_command.v1`
(verb `stop`, `targets.nodeIds [NAME]`) into `app/` and sends it while the root
holds campaign 2 -- after the hold, before the resume, as
`--update-during-pause` sends an update. The RESULT line reads
`pf004b-stop-NAME` and the verdict is `stop_robot_verdict` (not
`assert_resource_burst.sh`): exactly one robot printed its stopped line; the
root's `PF_RESOURCE_REPORTED_STOP` for it once, under 10000 ms; campaign 2
`halted`, exit 12, no `serviceErrors`, its diagnostics naming the robot, its
record carrying `cause=stopped`; campaign 1 at the oracle and every later
campaign on an envelope. Lane `pf_e2e_pf004b_stop_robot` (`dds_lane_260`,
about 10 s).


### Verdict lines and narration

A `PASS` or `FAIL` line carries only what the assertion decided. Anything that
varies run to run on the same binaries goes on an indented line beneath it,
where nothing reads it as a result.

The pricing-overlap check is the worked example. Its verdict is

```
PASS  pricing overlap: 7 of 7 round(s) overlapped
      widest: round 1, blocks 0 and 1 shared 2374 us
```

-- the second line is narration. The widest round, the two block numbers and the
microseconds they shared differ on every run; the count of overlapping rounds is
what the assertion actually tested. Before this rule the microseconds sat inside
the `PASS` line, so two runs of the same assertion on the same binaries produced
two different "results", and every byte-comparison of harness output had to
carry a normalization to hide the difference.

### Distributed participation -- section 3b

The four checks above are all read from `rmp.out`, and all four are blind to
whether the distributed path ran at all. DIP prices a block locally with its
internal CBC fallback whenever the application returns no column, and that
fallback reproduces the known-good answer *exactly*. A run has been observed
reporting 5.33, `Optimal`, generate-vars 7 and the right three path lengths
while every `REDUCED_COSTS` write is failing and no subproblem service had
published a single reply.

So section 3b asserts the traffic at the far end of the wire: every subproblem
service must have published `$PF_MARK_SUBPROB_PUBLISH_BEGIN` exactly
`EXPECTED_REPLIES_PER_SUB` times. The expectation lives in the scenario
definition beside `EXPECTED_OBJ`, not as a literal in the check, and the set of
subproblems is derived from the staged `sub*` directories in the workdir rather
than hardcoded to three.

A count of zero and a count that merely disagrees are separate failures with
separate messages: zero means the service never took part, and the message says
in as many words that a correct objective above is not evidence of
participation. Under the `degraded` profile the check relaxes to presence only,
the killed service is exempt, and every count is reported as `INFO`.

Proving the gate can fail is `PF_E2E_SELFTEST_NODIST=1`, documented under
**Fault injection** above.

### The `degraded` profile

| Check | Behavior |
|---|---|
| `fault landed` | hard, and **first**: the killed service must have published strictly fewer cost replies than every survivor, and `summary.txt` must record its exit. Everything below is a consequence of the fault, so a lost race is reported as a lost race -- `the injection did not land: the target answered every round` -- and can never read as a solver regression |
| objective | asserted **present**, never compared -- a degraded run must never count as a 5.33 reproduction |
| `Status = Feasible` | hard: the killed service's block is priced on the master's own copy of it, a stand-in, and a campaign that finishes over a stand-in claims no proof of the original problem (the honest end) |
| generate-vars count | reported, not asserted (a locally priced block makes the count measure something else) |
| `transport.timeout` naming the killed service | hard, read from `rmp.err` |
| stale-reply rejections | reported as `INFO` |

The killed service is named in `<workdir>/degraded_service`, and its numeric id
is read from the staged `<name>/pf_Subprob_Service_Id.ini`, so a preserved
workdir stays self-describing and `assert_scenario.sh` keeps its three-argument
interface.

### The stale-reply check

Independent of the profile: whenever `<workdir>/injected_stale` exists, at least
one `transport.stale_reply` record must appear in `rmp.err`. Under `--inject-stale`
the strict checks stay in force, which is the point -- a correctly rejected reply
must leave the known-good answer untouched.

## Failure policy, wire status, services-unavailable

### `--policy NAME=VALUE` (repeatable)

Sets one subproblem's missing-subproblem failure policy. `NAME` is `sub1`,
`sub2` or `sub3`; `VALUE` is `substitute`, `abort`, or
`retry[:N[:BACKOFF_MS]][:then=substitute|abort]`. `ignore` and `fail` are
accepted as deprecated aliases of `substitute` and `abort`, with a warning.

**Which mechanism this uses, and why.** This harness drives the LEGACY
submission path -- it stages `app/Pf_00N.zpl` as `app/Pf.zpl` and launches
`pf_App --demo`, the built-in demonstration -- so no `pf.problem_definition.v1`
document exists and the per-subproblem policy ATTRIBUTE cannot be injected.
`--policy` therefore uses the per-service environment override
`PF_SUBPROB_POLICY_<serviceId>`, which is level 2 of the precedence chain in
`docs/design/DESIGN_FAILURE_POLICY.md` P5:

```
per-subproblem attribute  >  per-subproblem env  >  global env  >  default
```

The service id is READ from the staged `sub*/pf_Subprob_Service_Id.ini`, never
hardcoded, and the resolved mapping is written to `<workdir>/policies`.

### `--mode abort`

Asserts the Abort policy's outcome. Combine with `--degrade` and
`--policy <name>=abort`:

```
tests/e2e/run_scenario.sh --scenario pf002 \
  --degrade sub2 --degrade-mode pre-solve --policy sub2=abort --mode abort
```

**No objective is asserted, by design.** Abort means the solve is terminated
because a block's policy said a master-side approximation of it is not
acceptable; DIP still unwinds locally afterward and still prints a number, and
asserting that number would be asserting the confidently-wrong answer the policy
exists to refuse. What is asserted: the RMP resolved `policy=abort` for that
service, the machine resolved to `st_NONE` (row RMP-18's outcome), the failure
reached the app as data, and the solve terminated EARLY -- 1 pricing round
against 7 for a healthy run.

The application-side half of P4 (`pf_Submit_Flow` returning
`exit_ServiceFailure`, 9) is deliberately NOT asserted here: the legacy demo app
has no exit codes at all. The exit-code mechanism is proven by `--mode
unavailable` below, which does drive the generalized path.

### `--mode unavailable`

The services-unavailable fast-fail check. Combine with `--omit`:

```
tests/e2e/run_scenario.sh --scenario pf002 --omit sub2 --mode unavailable
```

This is the ONE mode that launches the app on the GENERALIZED path
(`--problem examples/Pf_002.problem.json`), and it has to: `exit_ServicesUnavailable`
is a `pf_Submit_Flow` exit code and the legacy demo has neither exit codes nor
count enforcement. Nothing solves; the check is a PROCESS EXIT.

It asserts exit code 8 within 40s, plus the missing-services block naming type
`S` with its requested/received/missing counts and the liveness window in
effect. Measured: the app exits in **0s**, where without that check the app would
hang to the 300s solve timeout and then report "timed out".

### The degraded mode's new wire-status assertion

`--degrade` runs additionally require that the app's captured output shows
a `serviceErrors` entry with code `transport.timeout` naming the killed
service's id. That is what proves the failure traveled APP-WARD as data rather
than only into the RMP's stderr.

The app's stream is `app.err`, not `app.out`: status records go to stderr for
the same reason the pricing diagnostics do -- stdout carries the frozen
banners and harness markers. Both streams were already captured, so no redirect
had to be added.

## The generalized lane (`run_generalized.sh`, scenario `pf002g`)

```bash
tests/e2e/run_generalized.sh                    # domain 250, port 12350
tests/e2e/run_generalized.sh --keep --timeout 120
tests/e2e/assert_generalized.sh <workdir>       # envelope checks alone
tests/e2e/assert_scenario.sh <workdir> pf002g   # shared checks alone
```

| Option | Default | Meaning |
|---|---|---|
| `--domain N` | `250` | DDS domain id, written into every staged `pf_Domain_Id.ini` |
| `--inforepo-port P` | `12350` | `DCPSInfoRepo` TCP port |
| `--timeout S` | `300` | seconds to wait for the campaign; also the app's `--wait` |
| `--workdir DIR` | `tests/e2e/.runs/<UTC>-pf002g` | staging directory |
| `--keep` | off | retain the workdir on success (**always** retained on failure) |

**Why this is a separate script.** `run_scenario.sh` is legacy-shaped: it
stages `app/Pf_00N.zpl` as `app/Pf.zpl` and launches `pf_App --demo`, so
`App.cpp`'s hardcoded graph is what solves. Every mode it has except
`--mode unavailable` is that shape, and `--mode unavailable` asserts a process
exit rather than a solve. This lane runs the generalized
submission path -- `pf_App --problem
examples/Pf_002.problem.json --source-root <staged app> --wait S --out
results.json` -- which projects a `pf.problem_definition.v1` document into a
graph, resolves placements against the Register service, submits, and waits for
a results envelope to come back over DDS.

**No new problem definition is authored.** The lane runs the runbook's
existing `examples/Pf_002.problem.json` against `app/Pf_002.zpl`, so its oracle
is the runbook's own: objective **5.33**, path lengths **1.48 / 1.18 / 1.49**.
It is the same model the legacy `pf002` lane solves; only the submission
mechanism differs, which is why `pf002g` is a separate scenario row in
`assert_scenario.sh` rather than an alias -- a green legacy run must never be
able to stand in for a generalized one.

**What it asserts.** The shared half is `assert_scenario.sh` called with
`pf002g`: objective, `Status = Optimal`, generate-vars, per-subproblem
participation (`$PF_MARK_SUBPROB_PUBLISH_BEGIN` exactly
`EXPECTED_REPLIES_PER_SUB` = **7** each, derived from this lane's first green
run), the batch-pricing overlap, and the three path lengths -- the identical
code path the legacy strict lane runs, not a copy of it.

The generalized half is `assert_generalized.sh`, and it is what asserts, for the flagship API,
that the result reached the application:

| Check | Why |
|---|---|
| app exit `0` | exit 3 is "timed out waiting for results" -- the signature of the defect this lane guards |
| `app/results.json` exists and **parses** | the envelope the application actually wrote |
| `schemaVersion`, `final = true` | it is the terminal envelope, not interim progress |
| `overall.status = optimal` | |
| `overall.objectiveValue` within +/-0.005 of the oracle | |
| `provenance.pricing = distributed`, `provenance.substitutedBlocks` empty | no block fell back to master-side pricing |
| `degradedBlocks` empty, no `serviceErrors` | |
| document and envelope `correlationId` agree | |
| zero `state.command_rejected` across every `sub*.out`/`sub*.err` | the direct fingerprint of the defect this lane guards |

Every legacy lane reads `rmp.out`, which is blind to whether anything ever
reached the submitting application. This is the first lane that asserts the far
end of the results-return column.

**What it does not cover.** One master and three single-service subproblems,
`price_directed` / `dantzig_wolfe`, healthy services. Degradation, policy and
nested topologies on the generalized path are not exercised here; the
role-dispatch behind the nested case is covered by `pf_VerbAttachment_Tests`.

## The like-for-like rows (`tests/e2e/lfl`)

A like-for-like row is a measured row whose answer **and path** are known to
the digit: the objective, the proof word, the root's rounds, the children's
confirmations. `tests/e2e/lfl/run_lfl.sh` runs one again under its recorded settings
and holds it to the values it gave; a transport change that costs a
round, a gate that turns a certified answer into a merely proven one, a hosting
default that loses a model all show here first.

| case | registered as | instance | form | held to |
|---|---|---|---|---|
| `k4_wide_root_cpu` | `pf_e2e_lfl_k4_wide_root_cpu` | 256 devices, four feeders, 82 services (kept as files) | RTPS discovery (the key's default) | `optimal`/`proven` 310.88128624947217, 1 round |
| `x_lp_clean` | `pf_e2e_lfl_x_lp_clean` | depth 3, 4 x 4, CHOOSE leaves (regenerated) | RTPS discovery | `optimal`/`proven` 2573.7879925660686, 1 round; its second revision (the root's demand from 321 to 330) started warm at the root (`PF_ORACLE_START start=warm why=data`), `optimal`/`proven` 2626.5572233352996, 1 round |
| `x_int_clean` | `pf_e2e_lfl_x_int_clean` | depth 3, 4 x 4, PLAN leaves, integral | repository | `optimal`/`proven`, `proof=certified_mip`, 0 rounds |
| `mipa_s3` | `pf_e2e_lfl_mipa_s3` | the same instance | repository | `optimal`/`proven` 117645.99999999987, `proof=certified_mip`, 0 rounds, 4 of 4 plans confirmed |
| suite `twelve` | `pf_e2e_lfl_twelve` | four integral instances x three block orders | repository | twelve of twelve `proof=certified_mip` at round 0, each at its objective |
| `two_host_k4` | `pf_e2e_lfl_two_host_k4` | the K = 4 instance | RTPS discovery, unicast peers | the same objective, 1 round; **needs a host map** |

A case is `tests/e2e/lfl/cases/NAME.lfl`: its instance (a row of
`tests/fixtures/lfl/MANIFEST.tsv`), the leaf engine, the cap, the discovery
form it runs under, an env file and its expectations. A case may name a
second revision, `revision <update document> <seconds>`: after the first
answer the update document of `tests/e2e/lfl/updates/` (its README) is sent
against that answer's snapshot and the definition it commits is submitted;
the `revision_*` expectations hold that second answer, and `root_record`
reads the root's records of both. The env file
(`tests/e2e/lfl/env/`) is the row's switches as measured, one `VAR=VALUE` a
line; `run_lfl.sh` unsets every other `PF_DIP_*` and `PF_TEST_*`
variable and `PF_CONFIG` first, so a case runs under what it names and under
the configuration keys' defaults. No env file holds a retired name: the
eight `_o` rows of suite `twelve` (four instances, each as `_o1` and `_o2`, through four env files) name the test hook
`PF_TEST_BLOCK_ORDER_SEED` (1 or 2), which shuffles each master's block order
from the rule's (ascending service id), and the fault matrix's fault rows
name their `PF_TEST_FAULT_*` hooks. The objective is compared **to the digit** (the
shortest text that reads back to the same number).

```bash
# one case, by hand, on a wire of your own (the wire is always named: there is no default)
PF_BUILD_DIR=$PWD/build-release tests/e2e/lfl/run_lfl.sh --case mipa_s3 --domain 262 --inforepo-port 12362
tests/e2e/lfl/run_lfl.sh --suite twelve --domain 262 --inforepo-port 12362 --keep
tests/e2e/lfl/run_lfl.sh --list
```

`two_host_k4` runs the K = 4 row with the services a host map places on a
second host. It takes TWO files, one for each question:

| Variable | Whose | Says | Lines |
| --- | --- | --- | --- |
| `PF_E2E_LFL_HOST_MAP=<file>` | the product's (`pf.hosting.host_map`) | WHERE each service runs | `host <name> address=<A>`, `place <service\|id:N> <host>` |
| `PF_E2E_HOST_MAP=<file>` | the harness's (below) | HOW the harness reaches each other host | `ssh <name> <prefix>`, `host <name> repo= build= env= root= pids=` |

Without the first, or when the first places a service on a host the second
does not say how to reach (no `ssh` line, or no `host` line with `repo=`,
`build=` and `root=`), the case prints one `SKIP` line naming the host and
exits 77, which ctest reports as skipped: the lane cannot run on this machine,
which says nothing of the product. Nothing is started before that check.

**The maps belong to the lanes registered for two hosts.** Set both around such
a lane only. A reach file in the environment with no placement for the run is
ignored, not refused (the runner says so in one line); a placement on a host
the reach file does not name skips the run with its reason, as above; and no
test of the fast suite reads either map: every non-lane registration unsets
both (`pf_HostMapsBelongToTwoHostLanes` reads the registrations back).

**Example files for a second host** are in `tests/e2e/examples/two_hosts/`,
with documentation addresses (198.51.100.0/24) and `/opt/pf/src` standing for the
clone on each host:

| File | What it is |
| --- | --- |
| `host_map.place` | a placement file (`pf.hosting.host_map`, `PF_E2E_LFL_HOST_MAP`): where each service runs |
| `host_map.reach` | a reach file (`PF_E2E_HOST_MAP`): how the harness reaches the second host |
| `ssh_to_host.sh` | the ssh wrapper the reach file's `ssh` line names: one non-interactive command per call over one kept connection (`PF_E2E_SSH_IDENTITY`, `PF_E2E_SSH_LOG`) |
| `remote_profile.json` | a deploy profile (`pf.deploy_profile.v1`) for the remote workbench lanes (`PF_REMOTE_PROFILE`): the price subproblems on the second host |

Copy them, put each host's address and paths in place of the placeholders,
and give the second host the same commit's build (`docs/design/install_from_scratch.md`).

The lanes are registered on their own wire (domain 262, port 12362, lock
`dds_lane_262`) with the labels `lane` and `lfl`; they take minutes each (the
K = 4 rows stand up 82 services) and are not part of the fast suite.

## The fault matrix (`tests/e2e/lfl`, suite `matrix`)

Forty-seven named rows (thirty-three distinct cases: fourteen repeat another row's case under the name they were recorded by, the `x5_*`, `*_trust`, `*_rgu` and `x_lpmip_*` rows) that ask one question of the product's own executables: **when
ONE service misbehaves, is what the root publishes still true?** Each row is a
clean cell, or a cell in which one named service is made to misbehave by a
test hook (`PF_TEST_FAULT_*`, `pf_TestFault.h`: compiled in, inert unless
set), on an LP tree (`x_lp*`, CHOOSE leaves) and an integer tree (`x_int*`,
PLAN leaves), at depth 3 and depth 4:

| the fault | the hook | what must hold |
|---|---|---|
| a mid ships a model with a row dropped | `PF_TEST_FAULT_MODEL=relax@<mid>` | the true pricing corrects it: correct, in more rounds |
| a mid ships a model with a bound tightened | `PF_TEST_FAULT_MODEL=tighten@<mid>` | the probe names it (`model_mismatch@<mid>`), no certificate is issued on it, and the end is correct; at a limit the gathered bound is withheld |
| a mid's model moves after it is shipped | `PF_TEST_FAULT_MODEL=stale@<mid>`, `stale_loose@<mid>` | the revision stamp declines the stale question; the answer is the moved problem's optimum |
| a child corrupts a plan it has confirmed | `PF_TEST_FAULT_PLAN=corrupt@<child>` | the point check refuses what the corruption makes infeasible; `unknown` with a valid bound, or correct |
| a parent seeds what is not checked | `PF_TEST_FAULT_PLAN=corrupt_seed@<parent>` | no certificate for a point that is not checked; `unknown` with a valid bound, or correct and unproven |
| a child answers CONFIRMED to what fails its own check | `PF_TEST_FAULT_CONFIRM=lie@<child>` | the copy-row rule refuses it where a copy row is armed; where none is, the root's own bound refutes it: `unknown` with a valid bound |

Each row is held to the `status`, the `proofStatus`, the objective, the bound
and the rounds recorded for it (the fault matrix's rows, the values its
recorded runs give): 36 rows correct, 2 correct
and unproven, 9 honest ends with a valid bound. **No row wrong; no bound
invalid.** A case is `tests/e2e/lfl/cases/matrix_<row>.lfl`, its switches
`tests/e2e/lfl/env/matrix_<nn>.env`; a `_decl` row sets the document's
declaration through a `key` line (`pf.contract.copies_are_relaxations=1`).

```
# the whole matrix by hand, on a wire of your own (about twenty minutes)
PF_BUILD_DIR=$PWD/build-release tests/e2e/lfl/run_lfl.sh --suite matrix --domain 263 --inforepo-port 12363
# one row
PF_BUILD_DIR=$PWD/build-release tests/e2e/lfl/run_lfl.sh --case matrix_x_lp_lie_cap --domain 263 --inforepo-port 12363 --keep
```

Registered as `pf_e2e_matrix` on domain 263 / port 12363 (`dds_lane_263`),
labels `lane` and `matrix`: `ctest -L matrix`. It is a long lane and is not
part of the fast suite. What each rule that these rows exercise is, and what
remains unguarded (a child that lies in its pricing as well as in its
confirmations), is in `docs/configuration/correctness_contract.md`.

## The harness's options for transport and hosting

The product's settings of this kind are **configuration keys**
(`pf_Config.h`, `docs/configuration/transport_and_hosting.md`); a run names
one with `--key pf.<group>.<name>=<value>` (repeatable) or `--config FILE` on
`run_document.sh` and `perf_run.sh` (a `run_lfl.sh` case names its keys on its own `key` lines, and its command line takes none), and the harness
hands them to every process it starts through `PF_CONFIG`. What follows is
the **harness's own** -- no service reads any of it.

| option | default | what it does |
|---|---|---|
| `--inforepo-port P` | *(none)* | names the REPOSITORY discovery form for the run and its port. With no port and no `pf.transport.discovery` key the run is under the key's default, RTPS discovery |
| `PF_E2E_LAUNCH_PARALLEL=<n>` | `8` | services launched at a time (`0`: one at a time, each waited for). Recorded: `PF_E2E_LAUNCH summary parallel= batches= services= standup_ms=` |
| `PF_E2E_PAIR_PREFLIGHT=<wait>[,<repair>]` or `off` | the keys `pf.hosting.pair_preflight_wait_s` (15) and `_repair_s` (60) | the pair pre-flight, the harness's copy of the supervisor's (`pf_PairPreflight.h`): every parent-and-child pair, and the OverallProblem service with every master and leaf, connected both ways before anything is submitted; an incomplete pair's child is restarted once. Not run under `--chaos`. Recorded: `PF_E2E_PREFLIGHT PAIRS total= complete= missing= waited_ms= restarted= outcome=` |
| `PF_E2E_RTPS_SETTLE=<s>` | `0` | a constant wait after the stand-up under RTPS discovery (no measured row needs one) |
| `PF_E2E_SUBMIT_SETTLE=<s>` | *(none)* | a constant wait before the submission under REPOSITORY discovery, the twin of the option above (no measured row needs one) |
| `PF_E2E_PAIR_PREFLIGHT_REPAIR=off` | `on` | the pair pre-flight reads and records the pairs and asks for NO restart: an incomplete pair is then met by the services' own gate and repair (`pf.hosting.pair_repair`). The repair-then-submit test runs so |
| `PF_E2E_RESTART_DIR` | `<workdir>/restart27` | set BY the harness, not for it: the directory its restart watcher serves; handed to the services as the key `pf.hosting.restart_dir`, with the pre-flight's result file as `pf.hosting.pair_preflight_result` |
| `PF_E2E_HOST_MAP=<file>` | *(none)* | HOW another host is reached: `ssh <name> <prefix>` and `host <name> repo= build= env= root= pids=` lines. WHERE a service runs is the product's key `pf.hosting.host_map`; this file alone is refused. The harness stages, launches, watches, restarts and stops each placed service on its host with that host's build of the same commit |
| `PF_E2E_RESUBMIT=update\|direct\|same` | *(none)* | `perf_run.sh --update-doc`: how a second document is submitted after the first's answer (an update and a submission; one more client; the same application) |
| `PF_E2E_RESUBMIT_AGAIN=<s>` | *(none)* | `perf_run.sh --update-doc` under `PF_E2E_RESUBMIT=same`, placement `local`: the second document submitted once more, whole, from one more client, `<s>` s after its answer, at the revision its update committed; its answer is `run/app/results_c.json` |
| `PF_E2E_LFL_HOST_MAP=<file>` | *(none)* | the host map for `run_lfl.sh --case two_host_k4` |
| `PF_BHS_DISCOVERY`, `PF_BHS_PEERS` | *(none)* | `tests/tools/bhs/run_config.sh`: the discovery form and the peers file for one ladder run |

Every run's teardown gathers each process's own `PF_HOSTING event=exit` record
(`pf_Hosting.h`: peak resident memory, peak PSS, the host's clock rate, what
its discovery announces) into `<workdir>/hosting.tsv` and prints one
`PF_E2E_HOSTING records= memory_peak_mb_sum= memory_peak_pss_mb_sum=
memory_peak_pss_mb_max= clock_rate_min= clock_rate_max=` line: the table a
placement of that tree can be computed from. A process that had to be killed
wrote no record.

## The marks

Four strings in this harness are PRODUCT MARKS: records the services write
unconditionally, for the harness to read. They are not debug narration, and the
difference matters -- every one of them replaced a `Debug_Output`-gated
`std::cout` that a `Debug_Output 0` build did not compile, so a build with
diagnostics off failed the app gate, counted zero participation and could not
read a price vector, on runs that had in fact done everything right.

| Constant (`marks.sh`) | Record | Written by | Read for |
|---|---|---|---|
| `PF_LIB_REGISTER_ACK_MARK` | `PF_REGISTRY_ACK code=registry.service_registered service_id=... ` | the Register service, after the registry row commits | every runner's registration gate |
| `PF_MARK_APP_SERVICES_RETRIEVED` | `PF_APP_SERVICES_RETRIEVED n=<services>` | `App.cpp`, when the registry gate returns | the app's UTILIZE-reply gate (`run_scenario.sh`, `run_reuse.sh`) |
| `PF_MARK_SUBPROB_PUBLISH_BEGIN` | `PF_SUBPROB_PUBLISH_BEGIN rmp_module=<> rmp_service=<> subprob_module=<> subprob_service=<> iter=<>` | `pf_SubprobService_Solver_Manager.cpp`, before the reply is written | the `--degrade` kill trigger, every participation count, and the `--inject-stale` correlation scrape |
| `PF_MARK_PRICE_PUBLISH_BEGIN` | `PF_PRICE_PUBLISH_BEGIN service_id=<> iter=<> n=<> fp=<16hex> fpx=<16hex>` | `pf_ReducedCosts.cpp`, after assembly and before the write | the SELFTEST and `--inject-stale` triggers, and `assert_pfe006_farm.sh`'s productive-round count |

**Each is spelled exactly once per language.** The C++ side is
`pf_HarnessMarks.h` (and `pf_RegistrationAck.h` for the acknowledgment); the
shell side is `tests/e2e/marks.sh`, constants only, sourced by `lib.sh`, by
`run_scenario.sh` at the top of the file and by each assert script that needs a
mark. Two ctests keep them one: `pf_RegAckMarkParity`
(`tests/tools/regack_mark_parity.sh`) and `pf_HarnessMarksParity`
(`tests/tools/harness_marks_parity.sh`). The second one also fails if any of the
thirteen retired `Debug_Output` strings acquires a reader again, or if a mark
stops having one.

**Never anchor a match at column 0.** At `Debug_Output 1` the surrounding debug
prints leave unterminated lines -- `pf_ReducedCosts.cpp` ends a `" = "` with no
newline -- so a mark is not guaranteed to start a line. Use `grep -F` without
`^`, `sed` without `^`, python `re.search`.

**The price mark carries an identity, not a vector.** `n` is the entry count;
`fp` is an FNV-1a-64 over the REAL entries as they would PRINT at six
significant digits, and it is the only one anything compares. `fpx` is the same
vector at full precision and is narrated only. The split is not fastidiousness:
a repeat round of `pfe006-farm` -- DIP re-pricing once at unchanged duals --
can publish entries equal to six digits and different in the bits, so
comparing full precision would count the repeat as a productive round where
the fixture's derivation proves it is not.

## Where the assertion strings come from

Worth knowing before changing any of them:

| Anchor | Source |
|---|---|
| `Best solution found had quality %g and was found at depth %d` | `libAlps.so` |
| `Problem is infeasible` | `libAlps.so` |
| `Total Generate Vars`, `DECOMP Statistics` | `libDecomp.so` |
| `DECOMP Solution Info [Begin]/[END  ]`, `Status        = `, `BestLB`/`BestUB`, `Optimal Solution is` (`Best Solution is` beside any other word than `Optimal`) | in-tree `pf_RmpService_Solver_Manager.cpp:1243-1430`, inside `DecompAuto()`; a campaign a named end closed prints its block, with `Because       = `, in the same file where the end is published |

The in-tree anchors are production stdout. The logging migration is frozen for
the duration of this track precisely because this harness parses them.

## Searching the sources

Unrelated to running the harness, but it will cost you an afternoon otherwise:
`grep` in a Claude Code shell is a function that dispatches to `ugrep -I`, and
PlasticFog legacy sources were ISO-8859 (the `0xA9` (c) on
line 2; a tracked source with such a byte today is a stray to report). `ugrep`
classifies them as binary, skips them, and exits 0 with no output — which is
indistinguishable from "no match". Use `/usr/bin/grep`, `command grep -a`, or
`git grep`. The scripts here use `grep -a` throughout for the same reason.

## Proving byte stability

Running this harness is one thing; proving a change did not alter what it
decides is another, and the tools for that live in `tests/tools/proof/` with
their own README. The short version: `capture_all.sh` runs the 24-lane set and
reduces each lane to the files that hold only outcomes, `compare.py` compares
two such captures (292 pairs against the 24-lane reference `5754a8f`, which
is the commit it is taken at), `ladder_check.sh`
does the same for the ladder's 82 rows (one per configuration, each with the
word of proof its answer carried), and `make_dbg0_copy.sh` builds the
copy the whole proof is repeated against at the other `Debug_Output` value
(`--value 1`; 0 is the default of every build). The 22 engine lanes
those tools sweep are listed in `tests/tools/proof/engine_lanes.txt`, which
ctest `pf_ProofLanesParity` pins to `PF_E2E_ENGINE_LANES` in `CMakeLists.txt`
so the two lists cannot drift apart unnoticed. The reference each capture is
compared against is tracked too, at `tests/fixtures/proof_reference/<short
sha>/` -- there is one directory, it is the current reference, and it holds
only the compared files.

See `tests/tools/proof/README.md` for the procedure end to end.
