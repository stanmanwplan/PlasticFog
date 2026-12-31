# The chaos mode (`PF_CHAOS`)

Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.

The tree's record of the chaos mode the seams memo designed (seamd s6, owner
ruling Q4), as SEAM-1a landed it and SEAM-1b, SEAM-1c, SEAM-1e, results1 and nack1 extended it. Code: `pf_Chaos.h`, `pf_Chaos.cpp`; unit test:
`tests/unit/pf_Chaos_Tests.cpp` (ctest `pf_Chaos`); nack1's three `ovr` knobs'
grammar is also pinned by `tests/unit/pf_OverallProblemHandoff_Tests.cpp` (ctest
`pf_OverallProblemHandoff`).

## 1. Why it exists

Every intermittent failure the track has retained is a seam: two timelines that
meet without a contract. A seam that reproduces once in thirteen runs cannot be
regression-tested; a seam with a knob can. Each fault widens ONE seam's window on
purpose, so a lane can assert the NAMED outcome the product must produce inside
it. The faults live in the product, one guarded statement per fault, because the
harness cannot reach a seam. It is not a randomized mode (a lane sets the faults
it names) and not a shipped behavior (absent means off).

## 2. The syntax

```
PF_CHAOS=<fault>[:<arg>][,<fault>[:<arg>]...]
```

A fault either takes a REQUIRED positive integer argument (`<fault>:<n>`; the
first five, nack1's `fail_module_publish` and `corrupt_map`, recv1's
`delay_results_reader_ms`, net4b's `delay_price_reply_ms` and net4e's
`fail_reply_at_round`), takes a
REQUIRED word from its own named set (`<fault>:<word>`; nack1's `reject_graph`,
whose words are `missing_mid_master` and, since env1b, `unmatched_begin`), or takes NONE (a flag, `<fault>` alone;
SEAM-1e's `client_depart_after_campaign` is the first; net4b's
`lie_ready_without_reply` and net4e's `drop_rider_reply` are flags too, and so
are `fail_rider_candidate` and `fail_channel_setup`).
`pf_Chaos.cpp`'s table
says which: each row names the one field its fault sets. `corrupt_map`
accepts a `:once` suffix after its integer (`corrupt_map:2:once`) and, since
close2a (env1b Q5), `reject_graph` after its word
(`reject_graph:unmatched_begin:once`); on any other fault, or after anything
but a positive integer, the suffix is refused like any other malformed argument
(`an argument that is not a positive unsigned integer`), and a word outside a
word fault's set -- with or without the suffix, and `reject_graph:once` with no
word -- is refused as `an argument that is not one of the fault's named
words`. An argument given to a flag -- `client_depart_after_campaign:1`, or
even `client_depart_after_campaign:` with nothing after the colon -- is refused
(`a fault that takes no argument was given one`), exactly as a missing argument
is refused for the other five (`a fault that requires a positive integer
argument has none`).

## 3. Read once

`pf_Chaos::readEnvironmentOnce()` reads the variable ONCE per process, on the
main thread, before any other thread exists, into the one immutable object
`pf_Chaos::instance()` returns:

| binary | where |
|---|---|
| `pf_RmpService`, `pf_SubService` | in main, beside `pf_ZimplSeam::installForeignStdoutGuard()`, before the participant |
| `pf_RegService`, `pf_OvrService` | in main, before the domain and the participant |
| `pf_App` | the first statement of main, before either path (legacy or generalized) creates a participant |
| a test binary (`pf_Conductor_Supervisor_Tests`) | the first statement of `main()` |

Absent -- unset or empty -- every field is 0, and every site guards with
`if (chaos.<field>)`, so the unset code path is the path the tree had before the
chaos mode existed. The conductor and the `pf` CLI do not read it: no fault has a
site there.

## 4. Refused, never ignored

A fault this build does not define, a fault named twice, an empty token (`a:1,`),
a missing argument, an argument that is not a positive unsigned integer
(including `0`, which would read as "off", and a value that overflows), and any
argument given to a flag fault (SEAM-1e) are
REFUSED at process start with ONE stderr line that begins `chaos.invalid_spec:`
and names the offending token, for example:

```
chaos.invalid_spec: a fault this build does not define: 'no_such_fault:1' in PF_CHAOS='no_such_fault:1' (this build defines delay_terminal_event_ms:<n>, delay_match_ms:<n>, hold_callback_ms:<n>, delay_module_adoption_ms:<n>, drop_first_price_samples:<n>, reject_graph:missing_mid_master|unmatched_begin, fail_module_publish:<n>, corrupt_map:<n>[:once] and client_depart_after_campaign)
```

The list shows a flag fault without `:<n>`.

The process then exits with its own usage-error code:

| binary | exit |
|---|---|
| the four services | 1 (their only failure exit; they parse no command line of their own) |
| `pf_App` | 4 (`exit_InvalidProblem`, "invalid command or bad usage") |
| `pf_Conductor_Supervisor_Tests` | 1 (`EXIT_FAILURE`) |

A knob that silently does nothing is the one behavior this design forbids.
`chaos.invalid_spec` is a startup refusal on stderr, not a validator code, so it
is not on `docs/authoring/codes.md` (that page lists what the codec and the
reviewer refuse a document with).

## 5. Applied out loud

A fault that fires writes ONE line on the process's stderr, so the lane that set
it can assert that it fired:

```
chaos=<fault> applied arg=<n>
```

A flag fault logs `arg=0` (`chaos=client_depart_after_campaign applied arg=0`)
and a word fault its word (`chaos=reject_graph applied arg=missing_mid_master`),
so the one pattern `^chaos=<fault> applied arg=` reads every fault. A fault that
is armed but cannot fire says so on the same stream: `corrupt_map` on a map
shorter than its line prints `chaos=corrupt_map NOT applied: the map has fewer
than <n> lines`.

## 6. The discipline

A knob goes on the shell line of a measurement, or in a registered lane's own
command -- `run_engines.sh --chaos <service>=<spec>` or the ctest `ENVIRONMENT`
property -- and is never exported. The reference lanes, the ladder and the proof
capture never set it. `run_engines.sh --chaos` puts `PF_CHAOS=<spec>` on the
named service's launch line as an `env` prefix. The `lr-*` lanes launch through
`run_document.sh`, which until nack1 had no per-service environment, so there the
spec rides on `run_document.sh`'s own `env` line beside the lane's other
variables, and only the named fault's one site (in the RMP) can fire; nack1 gave
`run_document.sh` the same `--chaos <service>=<spec>` (the service one of the
directories the run launches: `reg`, `ovr`, `app`, `app2` with `--then`, or a
service the document derives), an `env` prefix on that one launch line, every
other launch unchanged. `run_nested.sh --chaos
<service>=<spec>` (SEAM-1b) has the same shape for the nested constellation
(`reg`, `ovr`, `rmp`, `rmp2`, `sub1`, `sub2`, `sub3`); it is a `--pause-when
before-submit` option, and the lane's verdict then gains
`tests/e2e/assert_nested_chaos.sh`'s. SEAM-1c added two options beside it:
`--service-env <service>=<VAR>=<value>` (repeatable) puts one of exactly two
settings, the variable `PF_SUBPROB_REPLY_TIMEOUT_SECONDS` or the configuration
key `pf.hosting.ready_timeout_s` (the readiness window, once the variable
`PF_SUBPROB_READY_TIMEOUT_SECONDS`), on one service's line the same way (anything
else is refused; `PF_CHAOS` goes through `--chaos`), and `--expect-abort <code>`
makes the lane's verdict the named abort instead of the solve
(`tests/e2e/assert_nested_abort.sh`: every campaign ends in the abort envelope
naming only the `--chaos` service, which must be the mid, `rmp2`). SEAM-1e
added the two application processes to `--chaos`: `app1` and `app2`, campaign
1's and campaign 2's `pf_App` (`start_campaign`'s names), the spec as an `env`
prefix on that `pf_App`'s launch line and nowhere else. results1 added the two
command processes, `cmd_pause` and `cmd_resume` (the `pf_App --command`
invocations of the pause lanes), the same way: a spec there reaches that one
`pf_App --command` and nowhere else, which is how `delay_match_ms`'s command
half (below) is armed. net4b (19.D5, NB4-9) added the deploy profile's env map
(deployment_supervisor.md s11.1): a placement written as `{"host": "<h>",
"env": {"PF_CHAOS": "<spec>"}}` puts the spec in that ONE remote service's
environment -- pf_Launch's `--env`, set in the child at the fork and never in
pf_Launch's or the conductor's own environment -- which is how a lane arms a
fault on a service another host runs (RF-1 to RF-10 use it); a reference lane
never carries `PF_CHAOS` through the map, exactly as it never exports it.

## 7. The nine faults (and reject_graph's second word)

| fault | what it does | the seam it widens | the pass that lands it | status |
|---|---|---|---|---|
| `delay_terminal_event_ms:<n>` | the RMP's campaign thread sleeps n ms before raising its price-path terminal event (`raiseSolveOutcome()`) | S5, the state machine against in-flight events (B65) | SEAM-1a | LANDED; lane `pf_e2e_lr-remote-abort_chaos` |
| `delay_match_ms:<n>` | the supervisor probe creates its status READER n ms after its writer, on a thread of its own; and (results1, DQ-003) `pf_App --command` creates its RETURN readers -- the status reader and, for `request_results`, the results reader -- n ms after its commands writer, so the target's acknowledgment association is made late (site: `runCommand()` in `pf_Submit_Flow.cpp`; armed through `run_nested.sh --chaos cmd_pause=...` or `cmd_resume=...`) | S3, the first sample against discovery (B50); the command's acknowledgment against the client reader's match (B86) | SEAM-1a; the command half results1 | LANDED; test `pf_Conductor_Supervisor_Probe_Chaos`; the command half measured by results1 (DQ-003: `waited_ms=3013` and the ack) |
| `hold_callback_ms:<n>` | a DDS callback sleeps n ms right after its one `load()` of a `pf_Shared` slot, before it uses the copy (docs/design/shared_object_rule.md); site: the RMP's child-status hook, `onChildStatusArrived()` (X2). No site in pf_App: the UTILIZE reply is stored in one assignment, so no hold widens AF-004 | S2, the DDS thread against main (AF-004, X2) | SEAM-1b | LANDED; lane `pf_e2e_pf003m_pause_before_submit_chaos` (`run_nested.sh --pause-when before-submit --chaos rmp=hold_callback_ms:1500`) |
| `delay_module_adoption_ms:<n>` | a leaf or an RMP sleeps n ms BEFORE it adopts an arriving module; sites: the head of `pf_SubprobService_Solver_Manager::manage()` (a leaf) and of `pf_RmpService_Solver_Manager::manage()` (an RMP; a mid's upward face is reset there), each ahead of the revision gate and the campaign boundary's watermark reset. Before the readiness barrier it reproduced B63 on every run (`rmp2=...:2000`: `transport.stale_reply ... got_iteration=1; last_accepted_iteration=7`, app2 exit 3) | S1, the campaign boundary (B63) | SEAM-1c | LANDED; lanes `pf_e2e_pf003m_pause_before_submit_c1_chaos` (`--chaos rmp2=delay_module_adoption_ms:2000`: the root waits ~2000 ms, no stale discard) and `pf_e2e_pf003m_pause_before_submit_c1_chaos_timeout` (8000 ms against a 5 s readiness window on the root: `transport.children_not_ready` naming the mid, the abort envelope, exit 9) |
| `drop_first_price_samples:<n>` | a price child ignores the first n reduced-cost samples it receives after each adoption; site: `pf_ReducedCosts_Listener::on_data_available()`, before the stale guard -- the listener a leaf and a mid's upward face share; the count restarts with the watermarks at each adoption | S3 across processes, after adoption (B48's symptom without the transport) | SEAM-1c | LANDED; lane `pf_e2e_pf003m_pause_before_submit_c1_chaos_drop` (`--chaos rmp2=drop_first_price_samples:1`, the root's reply deadline 10 s on its line: the root's reply-timeout record for the mid, `transport.timeout`, the abort envelope, exit 9) |
| `client_depart_after_campaign` (a flag: no argument) | pf_App (the submit flow) departs the instant its final envelope arrives; site: `pf_Submit_Flow::run()`, right after `collector.waitForFinal()` returns with the envelope and before the results document, the snapshot and every other post-processing step (all of which read what the collector already copied, and no DDS entity). Since SEAM-1e's orderly departure the departure it makes early is the orderly one (`pf_Participant::departOrderly()`, docs/design/control_plane.md "The application's departure"); before it, the fault deleted the participant the old way | S4, departure (C0-023) | SEAM-1e | LANDED; lane `pf_e2e_pf003m_pause_before_submit_c1_chaos_depart` (`--chaos app1=client_depart_after_campaign`: V10's verdict unchanged, the `applied arg=0` line and a `phase=departure; order=orderly` record on app1's stream). Six of six |
| `reject_graph:missing_mid_master[:once]` (a word fault) | the overall-problem service's hierarchy check after the staging walk reports a mid whose master half is missing -- on an intact graph -- so that branch's NACK is published (`validation.invalid_data`) and the submission is not distributed; every sample while set, or with `:once` (close2a, env1b Q5) the first sample it rejects only; site: `pf_OpService_OverallProblem_Listener::distribute()`, right after `buildStagingInput()` | the front door's rejection against the client's wait (RV-007) | nack1 | LANDED; measured by nack1 R1 on pf003m (`run_document.sh --chaos ovr=reject_graph:missing_mid_master`): exit 3 at the window with the NACK filed uncorrelated -> exit 9 in 3 s with the campaign's CID on it |
| `reject_graph:unmatched_begin[:once]` (a word of the same fault) | the first `#@end_constraints` line of the received graph MAP text (which carries every model's source verbatim) is removed before the reader runs, so the staging plan reports its master's region as an unmatched `#@begin_constraints` and `distribute()`'s UnmatchedBegin branch is taken; every sample while set, or with `:once` (close2a, env1b Q5) the first sample it applies to only (a map without the line does not use it up); site: `pf_Chaos::applyUnmatchedBegin()`, called in `distribute()` right after `corrupt_map`'s | the front door's last silent abandonment against the client's wait (B95) | env1b | LANDED; measured by env1b R5 b on smoke-d2-dw: `data.parse_failed` logged, no NACK, exit 3 after 242 s -> `data.parse_failed` NACK, exit 9 in 3 s, correlated, `recipient=1012`; lane `pf_e2e_nack-unmatched-begin`, since close2a with `:once` and `--then` the same document: the NACK, then the SAME service serves the second campaign, optimal 5.0 (env1b R5 b measured) |
| `fail_module_publish:<n>` | the n-th module write of the overall-problem service's process -- counted from 1 over RMP and subproblem modules alike, in distribution order -- is not made and returns `DDS::RETCODE_ERROR`; once. The order is the walk's: within a master its children first, then the master, deepest master first, so on smoke-d2-dw (one root, two leaves) n=1 and n=2 are the leaves' subproblem modules and n=3 the root's RMP module (the service's `PF_DISTRIBUTION` lines show the order); sites: the two module writes in `distribute()` | a failed distribution against the client's wait (RV-008) | nack1 | LANDED; measured by nack1 R2 (`--chaos ovr=fail_module_publish:3` and `:1`): a log line and exit 3 at the window -> `transport.write_failed`, exit 9 in 2 s |
| `setup_fail` (a flag: no argument) | a LEAF (`pf_SubService`) refuses the setup of every module it receives: at its `setup_successful` guard, inside the guard's first-cause capture, it logs ONE named cause (`compile.failed`, `chaos=setup_fail; site=setup_guard`) and returns false without preparing the module -- a leaf-only setup failure the deep review cannot see, so the leaf's correlated rejection can be asserted; only the leaf's guard reads it | the leaf's setup refusal reaching the application correlated (B92's leaf half) | eng1b (F-3) | LANDED; lane `pf_e2e_setupfail-leaf` (`sub1=setup_fail`) |
| `delay_results_reader_ms:<n>` | pf_App (the submit flow) creates its OVERALL_RESULTS reader n ms late, on a thread of its own, instead of before anything is published -- the association race B99 met once (the root's envelope published before the application's results reader was matched), made wide; the submission's match wait (RV-1) is what keeps the submission from going out before that reader is matched, and the thread is joined before the application departs (hygiene1, HY-2 c) | the application's receive path against a fast root (B99) | recv1 (R1) | LANDED; lane `pf_e2e_pf003m_results_match` (`app1=delay_results_reader_ms:3000`) |
| `corrupt_map:<line>[:once]` | line `<line>` (1-based) of the received graph MAP -- the part after the `.g` structure, the text the service writes to its `ovrGraph_tmp.gmap` -- becomes a bare `@es` before the reader runs (review1c's probe (b) shape, which the client's guards now refuse, re-created at the service); every sample, or the first only with `:once`; site: `distribute()`, before `reconstructGraph()` | a map the reader cannot read against the service's life (B88's remaining hole, review1c S-6) | nack1 | LANDED; measured by nack1 R3 (`--chaos ovr=corrupt_map:2:once --then` the same document): the reader's throw terminated `pf_OvrService` (the second campaign exit 8) -> `graph.reconstruct_failed`, exit 9 in 3 s, and the SAME service serves the second campaign, optimal 5.0 |
| `delay_price_reply_ms:<n>` (net4b, NB4-4; net4a S1b) | a price LEAF sleeps n ms before it publishes EACH cost reply; site: the reply's publish in `pf_SubprobService_Solver_Manager` (after the reply is built, before the write), so a fault from outside -- a SIGKILL, a SIGSTOP, a cable -- can be placed INSIDE a round, between a request and its reply; the mid's upward face has no site in this pass; the RMP accepts the name and never applies it; since net4e (NE-5) the knob has a SECOND SITE, the cut's publish on the resource path, for the same reason (a pf004b round is about 1 ms long otherwise): the lane `pf_e2e_fi_resource_leaf_killed` puts it on the victim's line alone | a loss inside the rounds (row 19.D5: S1b, the lanes RF-2 and the FI faults) | net4b | LANDED; measured by hand on a wb002 launch deployment with `env PF_CHAOS=delay_price_reply_ms:2000` on the conductor's line (every leaf): the RMP's rounds about 2 s apart, optimal 5.33, no timeout; the lane `pf_e2e_wb_fail_2_leaf_killed_rounds` puts it on ONE remote leaf through the profile's env map (s6) |
| `lie_ready_without_reply` (net4b, NB4-19; FI-D, tifd F3; a flag: no argument) | a price LEAF adopts and says so (`state.module_adopted` goes out as always) and then withholds EVERY cost reply: at the same publish site the reply is built, logged `applied` with its iteration, and not written | the lying child: the reply limit must bound a child the liveliness lease cannot see (it is alive), and Substitute's round-skip must follow | net4b | LANDED; the lane `pf_e2e_fi_lying_child` (`run_scenario.sh --scenario pf002 --degrade sub2 --degrade-mode liar --chaos sub2=lie_ready_without_reply`): `transport.timeout` names sub2 at the 20 s limit, no `transport.peer_lost`, `outcome=round_skipped`, the campaign Optimal with the block priced locally |
| `fail_reply_at_round:<r>` (net4e, NE-1; FI-A, B36 row 11) | a price LEAF reports a SOLVER FAILURE instead of its r-th cost reply -- the price exchanges it answers counted as the FALSE_EMPTY hook counts them, a rider's never -- by the path a real failure takes: the solve's verdict is replaced before the wrapper's failure branch reads it (`pf_SubprobService_Solver_Manager.cpp`, before `if (m_ActionStatus != 0 ...)`), so the status record `solver.invalid_result` goes out at the request's iteration, `solver.failed` is logged with `iteration=`, and the machine takes `ev_solver_failure` to `st_NONE`: the leaf answers nothing more until its next setup, as after a real failure | a policy block's failure at the terminal round (tid s4 row 11: absent from certK1 and blocksAnswered, counted as empty with no claim) | net4e | LANDED; the lane `pf_e2e_fi_k1_terminal_failure` (`run_engines.sh --lane pfe006-k1-fail`: the pfe006-debt document, `sub1=fail_reply_at_round:7`): `outcome=reported_failure_routed` at iteration 14, the block degraded `reported_failure` and priced by `dip_cbc_fallback` under Substitute, no claim and no rider for it at round 7, the control's claim certified, the round stamped `terminal_settle` with `claims=4`, optimal -61.0, exit 11 (completed degraded) |
| `drop_rider_reply` (net4e, NE-4; FI-E, B36; a flag: no argument) | a price LEAF DROPS the first certify-rider reply it would publish -- built, logged `applied` with its iteration, not written, at the reply's publish site under `pf_ExchangeCarriesCertifyRider` -- and answers every later request, rider or not: the stall hook's `<id>:1` shape as a chaos flag on one launch line | one lost rider reply against the rider deadline, the re-issue and the recovery (B36) | net4e | LANDED; the lane `pf_e2e_fi_rider_drop` (`run_engines.sh --lane pfe006-rider-drop`: the rider_fail document, `sub1=drop_rider_reply`): ONE `rider_timeout` record (attempt 0, `elapsed_ms=5000`, `retried`), ONE re-issue at a fresh iteration, `rider_reply` filled, `certified_at_terminal` for both children, pfe006-debt's own `terminal_settle`, optimal -61.0, exit 0 |
| `fail_rider_candidate` (a flag: no argument) | a price LEAF turns the candidate solve of EVERY request that carries a certify rider into a failed one -- where the solve's verdict is first read the engine's answer is discarded and the failure fields name the flag -- and leaves a request with no rider untouched | a candidate engine that fails at a rider: the rider forces the certification whatever the candidate did, so the certifier is still called and its answer is the reply | - | LANDED; the lane `pf_e2e_fi_rider_candidate` (`run_engines.sh --lane pfe006-rider-candidate`: pfe006-debt's document, `sub1=fail_rider_candidate`): one application at each rider the master sent child A, `PF_LEAF_PRICE event=candidate_failed_on_rider ... next=certifier` beside each, `rider_reply` filled at rounds 7 and 8, no `rider_timeout`, no reported failure routed, `serviceErrors` empty, and every oracle of pfe006-debt (`assert_pfe006_rider_candidate.sh`) |
| `fail_channel_setup` (a flag: no argument) | the OverallProblem service reads the setup of its STATUS WRITER as failed, and an RMP service the setup of its CONTROL-COMMANDS READER, each where the setup's result is first read | a service without the channel every answer it owes goes out on (the distributor's refusals and its `update.distributed`), or every pause, stop and abandon reaches it on (a master): it must not register and serve as if it had it | - | LANDED; the lanes `pf_e2e_refused-start-distributor` and `pf_e2e_refused-start-master` (`run_document.sh --chaos ovr\|rmp=fail_channel_setup --expect-refused-start SERVICE=ERE`): the service, launched alone beside the register service, logs the named failure, exits 1 within seconds and no registration of it is acknowledged; a service still running after 60 s fails the lane |

A pass that defines a fault adds its name to `pf_Chaos`'s table, its field to the
struct, its one guarded site, its unit cases, a registered lane that asserts the
`applied` line and the named outcome, and its row here. A fault may have one site
per callback it widens, and those sites may sit in separate processes; the spec
goes on the launch line of the process whose site should fire, and that
process's stderr carries the `applied` line. nack1's three `ovr` faults and
env1b's word are registered since env1b (19.B15b): `pf_e2e_nack-reject`,
`pf_e2e_nack-write-root`, `pf_e2e_nack-write-sub`, `pf_e2e_nack-corrupt-map`
and `pf_e2e_nack-unmatched-begin` (docs/design/test_suite.md). A word fault
takes `:once` since close2a (env1b Q5), so a `--then` sample under
`reject_graph:<word>:once` is served (`pf_e2e_nack-unmatched-begin`); without
the suffix it is refused too.

**Which binary reads which fault** (cuopt1, hygiene1 Q11; hygiene1's E-i,
checked against `pf_Chaos`'s readers at cuopt1):

| fault | the binary whose process reads it |
|---|---|
| `delay_terminal_event_ms` | `pf_RmpService` (the campaign thread) |
| `delay_match_ms` | `pf_App` (the submit flow's match wait) and the unit binary `pf_Conductor_Supervisor_Tests` (the supervisor probe); `pf_Conductor` itself reads no fault (E-i named it; no `pf_Chaos` reader is in `pf_Conductor*.cpp`) |
| `hold_callback_ms` | `pf_RmpService` (the child-status hook) |
| `delay_module_adoption_ms` | `pf_SubService` and `pf_RmpService` |
| `drop_first_price_samples` | `pf_SubService` and `pf_RmpService` (a mid's upward face) |
| `client_depart_after_campaign`, `delay_results_reader_ms` | `pf_App` |
| `reject_graph`, `fail_module_publish`, `corrupt_map` | `pf_OvrService` |
| `setup_fail` | `pf_SubService` |
| `delay_price_reply_ms` | `pf_SubService` (the reply's publish site and, since net4e, the cut's; a mid's upward face does not read it) |
| `lie_ready_without_reply` | `pf_SubService` (the same publish site; net4b, NB4-19) |
| `fail_reply_at_round` | `pf_SubService` (the solve wrapper's failure branch; net4e, NE-1) |
| `drop_rider_reply` | `pf_SubService` (the reply's publish site, under `pf_ExchangeCarriesCertifyRider`; net4e, NE-4) |
| `fail_rider_candidate` | `pf_SubService` (the candidate's solve in `runSubproblemSolve()`, under `pf_ExchangeCarriesCertifyRider`) |
| `fail_channel_setup` | `pf_OvrService` (the status writer's setup in its main) and `pf_RmpService` (the control-commands reader's setup in its main) |

Every process parses `PF_CHAOS` (an unknown fault is refused everywhere), but a
fault set on a binary that does not READ it is accepted in silence and does
nothing, so a lane sets a fault on the launch line of the binary that reads it.
Refusing it there is still to come (the Forward Ledger, row 19.E3); the `:once`
suffix of word faults has landed (section 2).
