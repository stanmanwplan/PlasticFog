# The DDS teardown rule

Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.

The tree's record of how a process leaves once its DDS participant exists, as
COL0-F2c (queue row 9b2c; C0-009, AF-005, AF-006, AF-015, B75) landed it. Code:
`pf_Participant` (the teardowns), `pf_TeardownList.h` (header-only; unit test
`tests/unit/pf_TeardownList_Tests.cpp`, ctest `pf_TeardownList`), each service's
main, `pf_Submit_Flow.cpp` (the client) and `App.cpp` (the legacy demo). The
shared-object rule (docs/design/shared_object_rule.md) governs what a DDS
callback reaches; this governs what references a DDS entity.

## 1. The rule

1. **The participant's teardown deletes every entity still standing**, in the
   order OpenDDS requires. Before it an entity is deleted only by the object
   that made it, to close or replace it: the heartbeat's request reader, its
   subscriber and its filtered topic (`pf_Heartbeat::closeRequestReader()`),
   and a reader or writer a match repair re-creates in place
   (`pf_ReducedCosts_Reader.cpp`, `pf_DecompApp.cpp`, `pf_Submit_Flow.cpp`).
   The teardown is `departOrderly()` on
   `pf_App`'s normal departures (control_plane.md s9.7), `deleteParticipant()`
   everywhere else, and on every error or unwinding path (seam1e Q2). Both end
   the same way: `delete_contained_entities()`, then the **content-filtered
   topics** (s2), then `delete_participant()`. `TheServiceParticipant->shutdown()`
   follows, as before.
2. **Only then is what referenced them destroyed**: every writer, reader, topic,
   filtered-topic, publisher, subscriber and participant wrapper, every command
   set and module a process published, and every object a listener reaches.
   Each is owned by the scope that made it (a `pf_TeardownList` in a service's
   main; stack values in `pf_Submit_Flow`) or by the manager that keeps it, and
   is freed after the teardown and before the process leaves, on every path
   that leaves through a return or an `exit(0)`.
3. **A wrapper's or module's destructor never calls into DDS.** It releases its
   references (`_var` members do so by themselves) and frees the raw members it
   owns. A reader wrapper that handed a raw listener to `create_datareader()`
   keeps that listener's creation reference and releases it in its destructor
   (`_remove_ref()`): the reader holds the other, and whichever lets go last
   frees the listener.
4. An object with a participant of its own tears it down in its own
   destructor. (`pf_OverallProblem` and `pf_Service` are written that way; no
   code in the tree ever sets their `m_DdsInitialized`, so neither does.)
5. A service's main that ends in `exit(0)` frees explicitly before it (the
   subproblem and RMP services); one that returns frees before the return (the
   overall-problem and Register services, the legacy demo). The order of the
   teardown itself is not changed by either.
6. The fail-fast exits (`terminateImmediately`, `PF_FAIL_FAST`, the halt's
   `std::_Exit`) run no destructor and stay out of scope by design (C0-013).

`pf_TeardownList` is the shape rule 2 takes in a service's main: `T* x =
owned.adopt(new T);` at each allocation, and `owned.releaseAll()` right after
the teardown frees them the last made first. Its destructor frees NOTHING: a
list that is unwound past, or left by a path that did not tear the participant
down, holds objects a live listener may still reach.

## 1a. The wait rule (waits1, 19.B06; SY-006, SY-017)

The teardown above runs only if the service's thread REACHES it. Until waits1 a
master parked in a wait for a child -- the price reply, the rider, the resource
response, the readiness barrier -- was woken by nothing but the wait's own bound
(270-600 s): SIGTERM set the stop flag and the process left only by the
supervisor's SIGKILL (`SIGKILL required: rmp` on bh2r2f R6b and on waits1's R1
and R3). The rule:

1. **Every bounded wait in a service wakes on the stop flag within one slice.**
   The flag is the one the SIGTERM/SIGINT handler already sets
   (`g_StopRequested`, stored by `pf_HandleStopSignal()`); no handling was
   added and the handler notifies nothing. The pattern is the SLICE -- the
   heartbeat's -- because the thread parked in the wait is the service's own and
   no other thread exists to notify it: a wait is cut into 100 ms slices
   (`pfStopSlice()`, `pf_StopWait.h`) and the flag read between them; the event
   the wait is for still wakes it at once. The waits and what ends them:

   | wait | site | before | since waits1 |
   |---|---|---|---|
   | price reply (batch collect, the rider's attempts, the farm) | `pf_ReplyTable::waitForBlock()` | the bound only | slices; a stop retires the slot with cause `Stopped` |
   | resource response | `pf_ResponseTable::waitForChild()` | the bound only | slices; cause `Stopped` |
   | readiness (both paradigms) | `pf_ReadinessTable::waitFor()` | the bound, an adoption record, an abandon | slices; returns `stopped` |
   | pause at a round boundary | `awaitResumeAtRoundBoundary()` | 20 ms poll, the flag already read | unchanged |
   | a master's idle loop | `App_Rmp_Service.cpp` main | 2 ms poll, the flag already read | unchanged |
   | the Register's idle loop | `App_Register_Service.cpp` main | a 200 ms queue wait, the flag read between | unchanged: a stop is seen within 200 ms, not one slice |
   | a leaf's event wait | `App_Subprob_Service.cpp` main | 500 ms bound, the flag read between | the slice, 100 ms |
   | a leaf's st_READY polls (cmd_SOLVE, cmd_UPDATE) | `pf_SubprobService_Solver_Manager.cpp` | 200 us poll, 60 s bound | the poll reads the flag (injected by main) |
   | the heartbeat's period | `pf_Heartbeat::run()` | 100 ms slices, both flags | unchanged |
   | the heartbeat's publish | `pf_Heartbeat::run()` -> `pf_Commands::publish()` | up to 60 s for a matched reader, no flag | the match is waited for in the thread's own slices first; `publish()` only once matched (rule 3) |

   A leaf parked in an ENGINE solve is not covered: an engine interrupt is out
   of scope.
2. **A wait the flag ends is `Stopped`, never a timeout.** The campaign it
   served ends by ONE named outcome, `transport.service_stopping`
   (`pf_NoSolutionCause::ServiceStopping`; Abort, never retried; scope the
   master itself), unless an outcome of the round already ends it (then
   `phase=deadline; outcome=service_stopping_under_abort` and no second
   outcome). The child it was waiting for is owed and told at the terminal (the
   release, control_plane.md s1.2); the terminal envelope and status go out
   best effort, and the service falls out of its main loop into the teardown
   above, inside the supervisor's 10 s grace.
3. **The heartbeat's join is bounded by one slice plus one write.** Measured at
   waits1: a service's own content-filtered `PF_COMMANDS` reader matches its
   registration writer, so `publish()`'s wait for a match never waited in
   practice -- with the Register gone first a leaf still left 411 ms after its
   TERM (`s1_R4`). The bound is kept whatever matches: the heartbeat waits for a
   match in stop slices before it publishes.

## 2. What the teardown had missed

**Content-filtered topics.** OpenDDS 3.33's `delete_contained_entities()`
(`DomainParticipantImpl::ShutdownHandler::execute`) deletes publishers,
subscribers, recorders, replayers and topics -- not the content-filtered topics
in the participant's topic-description map. Each one lived on, holding its
related topic, and its expression buffer (TAO's `allocbuf(0)`, whose only
pointer points one past its end) was a DIRECT leak on every stream: 4 at a
subproblem service, 4-5 at an RMP, 1-2 at every client. So the participant
keeps each filtered topic it makes (`pf_FilteredTopic` hands it over through
`holdFilteredTopic()`) and both teardowns delete them with
`deleteFilteredTopics()` after `delete_contained_entities()` -- OpenDDS refuses
to delete one a reader still uses (the T5 case in
`tests/unit/pf_MidResourceFace_Tests.cpp` measures the refusal) -- and before
`delete_participant()`. Measured under ASan on V10: no refusal at any
teardown, and `delete_contained_entities()`/`delete_participant()` return OK at
every site.

**References taken and dropped at Debug_Output 1.** Four diagnostic lines kept
a reference an OpenDDS getter hands its caller: `pf_Subscriber::setSubscriber()`
(`get_participant()`: one participant reference per subscriber -- the
participant was never freed, and everything it built, about 60 blocks and
580 kB per process, stayed with it), the overall-problem listener's
`on_subscription_matched()` (`get_topicdescription()` twice, which kept its
filtered topic alive, and `get_statuscondition()`), and `pf_Service::publish()`
(`get_topic()`). Each is now held in a `_var`. A Debug_Output 0 build compiles
none of the four.

## 3. The exit paths as landed

| binary / path | teardown | freed after it |
|---|---|---|
| `pf_SubService` normal end (reached within one 100 ms slice of SIGTERM since waits1: the event wait and the st_READY polls read the flag, s1a) | `heartbeat.stop()`; `teardownAndRelease()`: `deleteParticipant()`, `shutdown()`, the mailbox slot null, main's reference dropped, `owned.releaseAll()`; `exit(0)` | 24 objects: domain, participant, 6 topics, 4 filtered topics, publisher, 2 subscribers, 4 writers, 4 readers, the registration command set |
| `pf_SubService` error returns (4, after DDS) | `teardownAndRelease()`, `return 1` | the same, as far as made |
| `pf_SubService` catch blocks (B77, B79: CORBA, std, `...`; both kinds of subproblem, one main) | fail-fast: each catch prints one line naming `Subproblem Service` (the CORBA catch said `RMP Service` until DEAD-1), then `terminateImmediately(1)` -- C0-013's shape; before TIDY-3 `return 1` with DDS up, and before DEAD-1 a std::exception escaped to `std::terminate` (exit 134) | nothing, by design |
| `pf_RmpService` normal end (root, mid, resource master; since waits1 reached within one slice of SIGTERM from any wait for a child, the campaign ended by `transport.service_stopping`, s1a) | `heartbeat.stop()`; `releaseModules()`; `teardownAndRelease()`: `deleteParticipant()`, `shutdown()`, `releaseMidFaces()`, `owned.releaseAll()`; the RMP listener's `_var` dropped; `exit(0)` | 27 of main's (7 topics, 4 filtered topics, 5 writers, 5 readers, ...); a mid's 7 face wrappers (the manager's) |
| `pf_RmpService` error returns (3, after DDS) | `teardownAndRelease()`, `return 1` (before COL0-F2c: `return 1` with the participant alive) | as far as made |
| `pf_RmpService` catch blocks (B77, B79: CORBA, std, `...`; root, mid and resource master, one main) | fail-fast: each catch prints one line naming `RMP Service`, then `terminateImmediately(1)`; before TIDY-3 `return 1` with DDS up, and before DEAD-1 a std::exception escaped to `std::terminate` (exit 134) | nothing, by design |
| `pf_OvrService` normal end | `heartbeat.stop()`; `teardownAndRelease()`: `deleteParticipant()`, `shutdown()`, the listener's status-writer pointer null, `owned.releaseAll()`; `return 0` | 15 objects |
| `pf_OvrService` reader-failure return | `teardownAndRelease()`, `return 1` (before: DDS up) | as far as made |
| `pf_OvrService` catch blocks (B77, B79: CORBA, std, `...`) | fail-fast: each catch prints one line, then `terminateImmediately(1)`; before TIDY-3 `return 1` with DDS up, and before DEAD-1 a std::exception escaped to `std::terminate` (exit 134) | nothing, by design |
| `pf_Register_Service` normal end | `teardownAndRelease()`: `deleteParticipant()` (the commands listener goes with its reader and frees its services repository), `shutdown()`, `owned.releaseAll()`; `return 0` | 9 objects, the reply queue among them |
| `pf_Register_Service` reader-failure return | `teardownAndRelease()`, `return 1` (before: DDS up) | as far as made |
| `pf_Register_Service` catch blocks (B77, B79: CORBA, std, `...`) | fail-fast: each catch prints one line, then `terminateImmediately(1)`; before TIDY-3 `return 1` with DDS up, and before DEAD-1 a std::exception escaped to `std::terminate` (exit 134) | nothing, by design |
| `pf_App` `run()`, `runUpdate()`, `runCommand()` normal ends | `departOrderly()` + `shutdown()` | the scope's stack values at the return |
| their error returns | `deleteParticipant()` + `shutdown()` | the same |
| their catch blocks (B75) | the unwind guard: `deleteParticipant()` + `shutdown()` while unwinding, unless a departure already ran | the scope's values as it unwinds; the registry gate and the results collector, which listeners reach by raw pointer, are declared above the guard and outlive the teardown |
| legacy `App.cpp` (menu 99, signal end, reader failure, registry timeout) | `teardownAndRelease()`: `deleteParticipant()`, `shutdown()`, `owned.releaseAll()` | 26 allocation sites: the demo's 19 (4 wrappers, the request command set, the overall problem, 13 modules) and the domain, participant, topics, filtered topic, publisher and subscriber; every module it built, including the one it never adds to the graph |
| legacy `App.cpp` catch blocks (B77: CORBA, std, `...`) | fail-fast: each prints what it printed, then `terminateImmediately(1)`, as every other failure in the demo; before TIDY-3 `return 1` with DDS up | nothing, by design |
| `terminateImmediately`, `PF_FAIL_FAST`, the halt's `std::_Exit` | none, by design | nothing |

`releaseModules()` keeps its place before the teardown: a received module
references no entity.

**The catch blocks of the four service mains and the legacy demo (B77,
TIDY-3).** Each is reached by unwinding past the teardown list, whose
destructor frees nothing, with the participant, its readers and their
listeners alive; a `return` then ran the static destructors beside live
OpenDDS threads -- measured under ASan by a probe throw in each binary:
`There are 1 remaining domain participant(s)`, `pure virtual method called`
and exit 134 instead of the catch's 1 (one run of `pf_OvrService` exited 1
without the abort; the race is timing). The shape is C0-013's fail-fast,
not the client's unwind guard: nothing reads more from these processes than
the exit code (the supervisor records it; the runners do not read it), the
code is kept exactly, and an unwound teardown list could not be released
from the catch without moving it out of the `try`. After it: the catch's
line, exit 1, no abort and no sanitizer report. Since DEAD-1 (B79) the four
services also catch `std::exception` and `...` after the CORBA catch, each
printing one line to stderr in the demo's form (`ERROR: Standard exception
caught in ACE_TMAIN()...` with `e.what()`, `ERROR: Unknown exception caught in
ACE_TMAIN()...`), naming the service as its CORBA catch does, then failing fast
with 1: every catch path in the tree takes one shape. Before, a
`std::exception` escaped their `main` to `std::terminate` (exit 134, a core);
a probe throw of `std::runtime_error` in each main now exits 1 with the std
catch's line.

**The exit rule (docs/design/deployment_supervisor.md, The exit rule).** Every
`TheServiceParticipant->shutdown()` above runs under `pf_ExitGuard`: armed with
the code its path ends with, bounded (5 s), and with the fatal-signal handlers
installed until the process ends, so a vendor fault in the shutdown or in the
static destruction after it leaves the code as decided. A leaf's and a master's
normal end write `state.service_departed` before their teardown.

## 4. The per-message objects

- **AF-015.** A subproblem service's reply (`pf_SubprobSolution`) is owned by
  the call that publishes it (`std::unique_ptr`); a mid's already was.
- **AF-005.** The Register's listener frees the `pf_Service` it builds for an
  ADD or UPDATE once the repository has copied it; it never initialized DDS.
- **AF-006.** The overall-problem listener frees what one sample builds -- the
  reconstructed graph and every module its graph map loaded
  (`pf_GraphMap::clear(true)`), each re-built subproblem module and each cloned
  data-collection module -- when the sample is done with, on every way out of
  it. A published module keeps a reference to its writer's status condition,
  which is not an entity.
- Listener members: `pf_SubprobService_Subprob_Listener` frees the solver
  manager it makes as a member (never used), and
  `pf_RegService_Commands_Listener` its services repository.

## 5. What remains

Under ASan, on every stream of pfe001, V10, V2, pfe004h, lr-remote-abort, pf001
and pf002: no K11, K12, K13, K14 or N03 report, and no V02 but the subproblem
services' one vendor-only direct block that HEAD also had.

- ~~The fast suite's two test binaries' own leaks~~ (B78, TIDY-3):
  `pf_MidResourceFace` shuts the service participant down after T5's
  teardown and then frees its face pair; `pf_Graph_Tests` frees each
  reconstructed graph's modules with `pf_GraphMap::clear(true)`. K12 and K14
  are absent from the fast suite.
- ~~The catch blocks of the four service mains and the legacy demo~~ (B77,
  TIDY-3): fail-fast with the catch's code (section 3).
- ~~Named, not changed: the four services' `main` catches only
  `CORBA::Exception` (tidy3 Q1).~~ (B79, DEAD-1): the std and `...` catches
  fail fast with 1 (section 3).
