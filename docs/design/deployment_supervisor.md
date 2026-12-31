# The deployment supervisor

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

Pass **W3**. `pf deploy plan | start | status | stop`, the plan shape behind
them, the process supervisor that executes a plan, and the measurement that
decided how readiness is established.

This is the pass that retires inventory entries **W1 (`placement.spawn`)** and
**W2 (`placement.auto`)**. Until it landed, the runtime resolved a placement
against the registry and started nothing.

---

## 1. The plan, and why resolving one has no side effects

`pf deploy plan <app[@rev]> [--profile local] [--json]` prints exactly what
`pf deploy start` would then execute, and performs **no side effects**: it
starts no process, creates no directory, opens no model file and touches no
registry. An operator has to be able to read a deployment before consenting to
it, and a `plan` verb that looked at the registry to decide could not be run
twice with the same answer.

That rule is why the definition is read back from the catalog with
`resolveExternalResources = false`: opening model files to decide *where to put
a process* would give the verb a side condition nobody can see.

```json
{
  "app": "wb002.spawn", "rev": 1, "profile": "local",
  "problemId": "wb_002_spawn", "rootNodeId": "fleet",
  "domain": 250, "inforepoPort": 12350,
  "stagingRoot": "<dir the private copies come from>",
  "infoRepo":  { "spawn": true, "port": 12350, "conditional": false },
  "actions": [
    { "action": "spawn", "serviceRole": "register", "instance": "reg",
      "binding": "", "binary": "pf_RegService", "stagedDir": "...",
      "args": ["-DCPSInfoRepo", "localhost:12350"],
      "domain": 250, "inforepoPort": 12350, "serviceIds": [],
      "readiness": { "kind": "process_banner", "deadlineSeconds": 30,
                     "bannerDeadlineSeconds": 30 } },
    { "action": "spawn", "serviceRole": "priceSubproblem", "instance": "sub1",
      "binding": "vehicle_1/priceSubproblem", "binary": "pf_SubService",
      "queryType": "S", "queryCount": 1,
      "readiness": { "kind": "registry_registration", "deadlineSeconds": 60,
                     "bannerDeadlineSeconds": 30 } }
  ],
  "actionCount": 6,
  "fallbacks": [
    { "binding": "vehicle_1/priceSubproblem",
      "alternatives": [
        { "action": "discover", "why": "the registry answers this query with at least the count it asks for" },
        { "action": "spawn",    "why": "no earlier arm resolved, so this deployment starts and owns the processes" }
      ] }
  ],
  "errors": []
}
```

**Three action kinds, and they come straight from the four placement modes the
schema already spells.** `explicit` becomes `attach`, `query` becomes
`discover`, `spawn` becomes `spawn`, and `auto` becomes whichever arm wins. A
fifth concept would be a concept the document cannot express.

**`conditional` is said out loud.** `"spawn": true, "conditional": true` means
the InfoRepo comes up only if no earlier arm of an `auto` binding resolves. A
plan that printed a bare `true` would be promising a process it might never
start.

**A refused plan carries no actions.** `deploy.plan` answers with an *error*
carrying the plan rather than a success carrying an `errors` array a caller
might not read.

---

## 2. Per-service deadlines, never one shared clock

Every action carries **its own** readiness deadline, and a spawned process
carries **two**:

| Clock | Fires when | What it means |
|---|---|---|
| `bannerDeadlineSeconds` | the service's own startup banner never appeared in the log this deployment captured | it never started |
| `deadlineSeconds` | the fact that DECIDES readiness never became true | it started and never registered |

The two are separate because the two failures need different next steps, and
because of the N6 lesson this whole shape exists to prevent: when one clock
governs a parent and a child, the parent's timer expires while the child is
still working, the parent reports its own timeout, and the child's account of
*why* arrives after nobody is listening. **The exit code is right and the
explanation is missing.** So a deadline that fires always **names its
service**:

```
sub2 (pf_SubService) started but never registered with the Register service within 60s (no acknowledgement of service_id=10048)
```

Since reg1 (B24) the registration clock is per service in substance too: it
waits for the acknowledgment of THIS service's own id, and the line ends with
that id.

**A refused knob is the banner-then-no-registration case (seams2, S-1; D9).**
`PF_BATCH_PRICING` selected the serial pricing path, which is deleted. An RMP
service launched with `PF_BATCH_PRICING=0` prints its banner and then ends --
before any DDS entity, so it never registers -- with one fatal
`configuration.invalid` record on its stderr (`variable=PF_BATCH_PRICING;
value=0`, "asks for a serial pricing path this service does not have (every pricing round is a batch round)");
the supervisor's registration clock names that service, and its log holds the
reason. Any other value starts the service with one warning that the variable is
gone and ignored. A deployment that sets the variable should drop it.

---

## 3. THE PROBE: how readiness is established, and the measurement behind it

The pass was required to measure, before designing, whether `pf_Conductor`
could own a bare **observation-only** DDS participant -- participant plus a
service-status reader, never entering `pf_Submit_Flow` in process -- that
initializes, observes and shuts down cleanly across **repeated** deploy cycles
in one daemon lifetime.

The probe lives at the top of `tests/unit/pf_Conductor_Supervisor_Tests.cpp`
and forks its own `DCPSInfoRepo` on a scratch port in a scratch directory, so
it launches nothing by hand and touches no lane's domain. It runs as two ctest
lanes.

### Q1 -- the mechanism. **CLEANLY YES.**

Three cycles in one process, each creating a participant, creating a
`PF_SERVICE_STATUS` reader, observing a sample, and deleting the participant --
with `TheServiceParticipant->shutdown()` **never called**:

```
cycle 1: participant=yes reader=yes writer=yes observed=yes deleted=yes
cycle 2: participant=yes reader=yes writer=yes observed=yes deleted=yes
cycle 3: participant=yes reader=yes writer=yes observed=yes deleted=yes
```

The one-way call that forced plan B in W2 is inside `pf_Submit_Flow::run()`,
not inside participant lifetime. Repeated create/delete is fine.

**The first write waits for BOTH sides of its match (SEAM-1a, B50; seamd s4,
Q3).** With VOLATILE durability a sample written before its reader is matched is
not delivered, and matching is asynchronous even inside one participant. The
probe waited for its READER's `subscription_matched` only; it now waits, bounded
at 10 s, for the reader's `subscription_matched` AND the writer's
`publication_matched`, and prints what it had before the first write:

```
cycle 1: matched=1/1 before first write
cycle 1: participant=yes reader=yes writer=yes observed=yes deleted=yes
```

`matched=<writers>/<readers>` is the reader's count of matched writers and the
writer's count of matched readers. The chaos knob `delay_match_ms`
(docs/design/chaos_mode.md) creates the reader n ms after the writer: with no
pre-write wait every cycle then reads `observed=NO` (measured once, as a sanity
check of the knob); with the reader-only wait, and with the two-sided wait, every
cycle reads `observed=yes` -- so the knob did NOT reproduce B50's one lost cycle,
and the two-sided wait lands as a regression guard, registered as
`pf_Conductor_Supervisor_Probe_Chaos` (the Q1 probe with
`PF_CHAOS=delay_match_ms:500`). TRANSIENT_LOCAL on the status topic would also
cure a lost first write and is REJECTED: a late-joining reader would replay old
pause acks and failure records into a master's hook, and ACK-1's promotion logic
was built for samples that arrive once.

The PRODUCT has no such first write. The conductor holds no DDS participant
(below), and `pf_ServiceStatus_Writer` -- the one class every service's status
records go through -- deliberately does not wait for a match: its records are
failure and lifecycle reports whose reader, a master's `pf_Child_Status_Listener`
or pf_App's collector, has been matched since the constellation came up, and
blocking a failing service on a match would turn "nobody is listening" into "the
service hangs while reporting that it failed". SEAM-1a left it as it is.

### Q2 -- the observability. **THE CHANNEL IS UNUSABLE FOR READINESS.**

Q1 alone does not decide the design, and this is what does. With a real
Register service and a real subproblem service coming up through the
supervisor, and an in-process `PF_SERVICE_STATUS` reader listening for the
whole of their startup:

```
supervisor gates reached ready: yes
PF_SERVICE_STATUS samples observed during a healthy startup: 0
```

That agrees with what the code says of itself. `pf_ServiceStatus_Writer.h`
states in its own header that a status record "is emitted on failure paths",
RELIABLE + VOLATILE, with no wait for a matched subscriber; and the three
service mains (`App_Rmp_Service.cpp:410`, `App_Subprob_Service.cpp:352`,
`App_OverallProblem_Service.cpp:254`) each construct one writer and hand it
straight to a solver manager or a listener. **There is no startup record and no
heartbeat anywhere on the channel.** A readiness gate reading it could only
ever time out.

### A third finding, measured on the way

Running Q1 and Q2 in one process made Q2's participant fail with
`InfoRepoDiscovery::add_domain_participant ... 'No usable profile in IOR'`.
`TheServiceParticipant` is a process-global singleton whose InfoRepo endpoint
is fixed by the **first** `TheParticipantFactoryWithArgs` call, so **a resident
daemon holding a participant is pinned to the first InfoRepo it ever sees** --
a condition a supervisor that spawns its own InfoRepo per deployment cannot
live with. The two probes are therefore two ctest lanes, and the split is the
finding made executable.

### The design that follows

**The conductor holds no DDS participant, and readiness is decided by what this
build can actually observe.** Three kinds, all real:

| Kind | Decided by | Mirrors |
|---|---|---|
| `process_banner` | the service's own startup banner in the log this deployment captured | `tests/e2e/lib.sh` `pf_lib_wait_for` |
| `registry_registration` | the registration acknowledgment of the service's OWN id (`service_id=` on a `PF_REGISTRY_ACK` line, `pf_RegistrationAck.h`; the id read from the registrant's staged id file), in the Register service log this deployment owns -- matched per service since reg1 (B24), no longer a cumulative count | `pf_lib_wait_for_count` (the harness still counts, at startup only) |
| `registry_query` | the registry -- for discovered and attached bindings | `pf_App --wait-services`, `pf_Submit_Flow.cpp:3000` |

There is deliberately **no `service_status` kind**. Naming a kind this build
cannot observe would be the plan claiming a capability, which is the thing the
campaign's ratchet exists to prevent.

**What `registry_query` honestly covers, and what it does not.** This build has
no resolve-only mode of `pf_App` -- the flags are `--problem`, `--source-root`,
`--out`, `--wait`, `--wait-services`, `--dry-run`, and `--dry-run` returns
before any DDS entity exists -- so there is **no non-perturbing registry probe
short of a submission**, and adding one would mean editing
`pf_Submit_Flow.cpp`, which this pass does not own. So a discover or attach
action checks the InfoRepo endpoint's reachability on its own clock (with no
InfoRepo there is no discovery at all, and no service can be registered -- a
real answer to a real question), and per-service registration is confirmed by
the submission's own registry query, which fails with
`exit_ServicesUnavailable` (8) and a missing-services report naming each
shortfall. **The status row says which one it is** rather than claiming a check
that was not made. A resolve-only mode is in the roadmap below.

### The registration acknowledgment, and why the gate had to change (REG-ACK)

**The gate used to read a diagnostic.** Until REG-ACK, `registry_registration`
counted the string `Received pfCmd_ns::cmd_REGISTER` in `reg.out`. That string
is written by a `std::cout` inside `#if Debug_Output == 1`
(`pf_RegService_Commands_Listener.cpp`), so at `Debug_Output 0` it is not
compiled at all -- and the count never reaches 1, the 60 s deadline fires, and
**nothing deploys**. The supervisor and all nine `tests/e2e/run_*.sh` runners
had the same dependency. DBG-1 measured it (Q1) and REG-ACK repaired it.

**It was also never the registry's fact, and that is measurable.** The debug
line printed *before* the database write and whatever the outcome: a duplicate
ID, an unopenable repository and a failed INSERT all printed it. And a
HEARTBEAT is a `cmd_REGISTER` too (`pf_Heartbeat.cpp`, every 10 s), so it
printed again for every heartbeat of every service already registered --
retained runs show **16 marks for 4 registrants**. A cumulative gate over that
string can therefore be satisfied by an earlier service's heartbeat rather than
by the registrant it is waiting for.

**What the Register service writes now.** One unconditional, flushed stdout
line per row it inserts, and nothing for an UPDATE, a REMOVE, a HEARTBEAT or a
duplicate ADD:

```
PF_REGISTRY_ACK code=registry.service_registered service_id=1025 service_type=O host=<h> endpoint=<e>
```

(Since reg1 the host and the endpoint are real -- `host=<the machine's host name>
endpoint=tcp://<address>:<port>` -- and a replacement
adds ` replaced=1` at the end; the registry across restarts, below.)

It is emitted on `pf_ServicesRepo::addService()` returning true -- the call now
reports whether a row was inserted -- so it follows the committed INSERT on the
same thread: **line present => row exists**. The mark, the formatter and the
counter live in `pf_RegistrationAck.h`, a std-types-only header, so the writer
(the Register service, OpenDDS) and the reader (`pf_conductor_supervisor`,
deliberately DDS-free) share one spelling by construction; the shell's single
copy is `PF_LIB_REGISTER_ACK_MARK` in `tests/e2e/lib.sh`, pinned to the header
by the ctest `pf_RegAckMarkParity`.

**No DDS thread publishes in the Register service** (COL0-F2, C0-021 and
C0-010). The rule: no DDS thread publishes in the Register service; the listener
queues, main publishes in order. A REQUEST is answered with a UTILIZE reply, and
the listener does not publish it: it queues `{recipient, UTILIZE command}` on a
`pf_UtilizeReplyQueue` (`pf_RegService_Commands_Listener.h`) and returns. The
service's main thread waits on that queue (a condition variable, 200 ms bound,
which is also how promptly it notices its stop flag) and publishes each reply
in the order queued, with the same `pf_Commands::publish` and the same fields.
Publishing from inside `on_data_available` ran OpenDDS's writer path on the
reader's thread: TSan saw a use-after-free, a destroyed locked mutex and an
unlock of an unlocked mutex there, and a lock cycle inside
`DataWriterImpl_T::write` with both edges on that thread. With the queue, all of
them are gone from every single-campaign run (col0f1 s3 step 7; col0f2 s3 step
3; col0f2c s3 step 3). The one residue is two-campaign only and has no
PlasticFog frame (C0-023). The queue lives as long as the process, like the
writer it replaced, because `main`'s early returns unwind under a live reader.

**What this changes about the count.** It gets *tighter*: still cumulative and
still `>=` expected, but now over insertions only. A deployment that was
passing because a heartbeat stood in for a slow registrant now fails honestly
at its deadline. The failure strings are unchanged. (reg1, B24: the supervisor
no longer counts at all -- it matches each service's own id; below.)

**The code is not a refusal code.** `registry.service_registered` is registered
in `pf_Error.h` as `pf_ErrorCodes::RegistryServiceRegistered` so the name is
reserved once, and it is deliberately absent from `docs/authoring/codes.md`,
which is the page of codes the validator can refuse you with.

**What REG-ACK did not fix, and what HARNESS-MARKS then did.** REG-ACK left
other consumer strings written only by `Debug_Output` prints. There were
thirteen of them, not eleven: HARNESS-MARKS-D's reverse sweep found two more
(`aMessage.subprobServiceId = `, `aMessage.iterCount = `) that the earlier count
missed because their consumer spells them as a regex rather than as a contiguous
substring. All thirteen were read by the HARNESS rather than by the product --
the participation count `About to publish pf_SubprobSolution` was the widest of
them -- so at `Debug_Output 0` a lane registered, solved and produced a correct
`results.json`, then failed its participation assertion.

That is now history. HARNESS-MARKS replaced all thirteen with three
unconditional marks -- `PF_APP_SERVICES_RETRIEVED`, `PF_SUBPROB_PUBLISH_BEGIN`
and `PF_PRICE_PUBLISH_BEGIN` -- spelled once in `pf_HarnessMarks.h` and once in
`tests/e2e/marks.sh`, and pinned by `pf_HarnessMarksParity`. A `Debug_Output 0`
build now agrees with a `Debug_Output 1` build on every lane extraction, every
ladder row and every ctest verdict.

### The registry across restarts, and the per-service gate (reg1)

**Why a restarted Register was empty (DQ-004).** A registrant's ADD and its
heartbeats are samples of ONE instance of its registration writer (recipient =
the Register), and the writer is durable with a history of one, so once a
heartbeat has gone out the ADD is no longer in the durable history. The
Register recreates its database on construction (`pf_ServicesRepo.cpp`, kept),
so a restarted Register was replayed heartbeats only -- and a heartbeat was an
UPDATE of zero rows. Measured at f12f7bd on pf004b (`run_resource.sh
--restart-register`): the four rows before the restart, **0 after**, four
`data.lookup_failed` "A heartbeat named a service ID that is not registered."
records ~90 ms after the relaunch (the replay) and four more at the next
heartbeat, and the next `pf_App` `exiting 8 (exit_ServicesUnavailable)` for a
constellation that was up.

**The heartbeat carries the ADD, and the handler UPSERTs (G-1 a).** The ADD and
every heartbeat are built from one per-process ANNOUNCEMENT
(`pf_Heartbeat::announceAs()`, `registrationCommand()`): the ADD is `A <id>`,
`T <type>`, `H <host>`, `P <endpoint>`; a heartbeat is `B <id>` followed by the
same `T`, `H`, `P` at the END. The Register collects them
(`pf_RegService_Commands_Listener.cpp`) and `heartbeatUpsert()` refreshes a held
row exactly as before or, for an id it does not hold, INSERTS the row from the
heartbeat's fields and logs `registry.row_recreated` (info; `service_id`,
`service_type`, `host`, `endpoint`). Because the durable replay IS a heartbeat,
the rows come back at rediscovery, not an interval later: measured 76-100 ms
after the relaunch. A heartbeat with no `T` (an older registrant) is the old
UPDATE, unchanged.

**A restarted Register asks for re-announcement (G-1 b).** At EVERY startup --
it cannot tell a first start from a restart -- the Register publishes, once,
from main, ONE `cmd_REGISTER` on `PF_COMMANDS` to recipient **0** (no service
has that id; no broadcast form existed) whose option `W` is its own id, and
logs `registry.reannounce_requested`. Each registrant's heartbeat owns one
listener-less reader on `PF_COMMANDS` filtered `recipient=0` (durable, so a late
match still hears the request), polls it in its 100 ms stop slices, and answers
a request from ITS Register that is newer than its own announcement with its
ADD, logging `registry.reannounced`. A request older than the announcement was
made by a Register the service registered with already: at a first start every
registrant ignores it, so the startup marks are unchanged. Measured after a
restart: the request, the four rows recreated by the replayed heartbeats within
30 ms of it, and the four answers within ~100 ms of it (92 and 97 ms), each acknowledged
`replaced=1`.

**A service that restarts in place is acknowledged (B22, G-2).** An ADD for an
id the registry holds REPLACES the row -- every column from the new ADD, the old
host and endpoint overwritten, the registration time and status reset as a
first ADD sets them (`replaceService()`) -- and is acknowledged exactly as a
first ADD is, with ` replaced=1` at the END of the record. A true duplicate
cannot be told from a restart (a restart with a pinned endpoint sends the same
content) or from the answer to a re-announcement (the same ADD by design), so
EVERY re-ADD replaces; the duplicate-ignored warning is gone. Rows are still
never pruned within a Register's lifetime: liveness is NET-1's (the freshness
window is what a query honors).

**Host and endpoint (B23, G-3).** The registrant sends them under the letters
the Register's own reader always used, `H` and `P` (the `E` some reports used is
not a letter any reader knows): the host is the machine's hostname as the
process reads it (`gethostname`), the endpoint the DDS transport address the
participant advertises -- OpenDDS's TCP transport locator `<host>:<port>`, the
port its acceptor was given, spelled `tcp://<host>:<port>`. The `<host>` there
is OpenDDS's own fully qualified name; on the lanes' WSL machine OpenDDS falls
back to `10.255.255.254` and says so on stderr. Nothing consumes them yet; NET-1
(19.D5) reads them for placement.

**The gate is matched, not counted (B24, G-4).** The supervisor reads the
registrant's id from its staged id file (`serviceIdFileFor()`:
`pf_OverallProblem_Service_Id.ini`, `pf_Rmp_Service_Id.ini`,
`pf_Subprob_Service_Id.ini`) and waits for an acknowledgment of that id
(`acknowledgedServiceIds()`, every `PF_REGISTRY_ACK` record's `service_id=`, a
replacement's included). A heartbeat writes no acknowledgment and a recreated
row's record carries no mark, so neither ever opens a gate. The count could let
one service's second acknowledgment stand in for another service that never
registered and blame the wrong one; the failure now names the service and the
id that was never acknowledged.

### The last `Debug_Output` difference, and the variable that replaced it (DBG-2)

**One difference survived HARNESS-MARKS, and it was a file.** The RMP service
wrote a file of one fixed name into its own working directory on every pricing
round -- a reduced-cost dump inside `#if Debug_Output >= 1` in
`pf_DecompApp.cpp` -- so a retained lane workdir at `Debug_Output 1` held one
per RMP service and at `0` held none (HARNESS-MARKS-D 2.5, row 22). Fifteen of
the twenty engine lanes produced one.

**`PF_TRACE_REDUCED_COSTS_FILE`.** The dump is now compiled into every build and
guarded by a runtime read of that variable instead of by the macro:

* **Unset or empty** -- nothing is written and **no file is created**. That is
  every lane, every ladder row and every `ctest` in this tree, at either value
  of `Debug_Output`.
* **Set to a path** -- the trace is written *there*, and nowhere else. There is
  no default name and no working-directory fallback left to fall back to.
* **One file per service, truncated once per process** (dbg3, B28). The trace
  goes to the given path plus a dot and the writing RMP service's id
  (`rc.txt.1038` and `rc.txt.1048` on the nested lane), so a root and a mid no
  longer share one file; the process's first write truncates it and every
  later write, by any later `pf_DecompApp` instance of that service, appends.
  (Until dbg3 each instance truncated the one shared file: on the nested lane
  6 of the root's and the mid's 69 dumps survived.)
* It is read **once per process**, and by the RMP service only, in the shape
  `pf_Error.h` reads `PF_LOG_LEVEL` and
  `pf_DecompApp::subprobReplyTimeoutSeconds()` reads
  `PF_SUBPROB_REPLY_TIMEOUT_SECONDS`: a function-local static, so a mid-run
  change to the environment cannot make one round disagree with the next.

It is **independent of `Debug_Output`**, and that is measured rather than
asserted: one lane run against a `Debug_Output 1` build and against a
`Debug_Output 0` build, both with the variable set, produces byte-identical
trace files.

**C0-001 is bounded.** The loop inside that dump read a literal `200` doubles
out of DIP's reduced-cost array whatever the array's real length -- 195 past
the end of a 5-element array on the nested lane, an ASan heap-buffer-overflow
on every block of every pricing round. Its bound is now the array's real
length, by the rule `solveRelaxedAll()` already states for its own dense slices
(the largest index in `m_RedCostX_idx` or `m_fn_2_col`, plus one). Measured:
5 at the nested root, 7 at the nested mid and 4 on `pfe001` -- and the first
row the unbounded dump invented was exactly row 5, row 7 and row 4.
**Sanitizer confirmation belongs to COL0-R**, which owns the ASan and TSan
builds; DBG-2 bounded it (DBG-1 had recorded `bounded in DBG-2; sanitizer
confirmation in COL0-R`) and re-ran the lanes (close1, B34).

**A price of an undefined type is now refused in every build.** The `switch`
over a received price's `varType` in
`pf_SubprobService_Solver_Manager::symphonySolve()` -- whose `default` arm
returns a `Validation` error -- sat inside `#if Debug_Output == 1` together
with the three `Price ...` prints it shares a loop with. A `Debug_Output 0`
build therefore took a price of an undefined value type in silence and solved
against it. The loop and the switch are compiled into every build now; only the
prints inside the arms are still guarded, and the proof is the string:
`undefined value type` is in `pf_SubService` at both values of the macro.

**`== 1` versus `>= 1` is recorded and deferred (DBG-1 Q13).** The tree spells
the guard both ways -- 259 `#if Debug_Output == 1` and 55 `#if Debug_Output >= 1`
across `*.cpp` and `*.h` at HARNESS-MARKS's commit. The two agree at both
values that exist, because `pf_Globals.h:37` defines the macro as `1` and no
level above 1 exists, so nothing observable turns on the difference today.
`>= 1` is the right spelling **if a level ever comes**, and normalizing toward
it is the recorded direction; **B21 stays open with that direction**. DBG-2
edited neither spelling. dbg3 (DBG-3) did: every guard is now
`#if Debug_Output >= 1` (B21 closed), and the macro is 0 unless
`-DPF_DEBUG_OUTPUT=ON` compiles the narration in.

---

## 4. The ownership rule, and the never-signal invariant

> **The supervisor never signals a process it did not start.**

Not "tries not to". Every signal goes to a pid that came back from this
object's own `fork()` **and** that still passes a three-part identity check
read out of `/proc` at the moment of the signal:

| Part | Read from | Why |
|---|---|---|
| pid | the pidfile | necessary, nowhere near sufficient |
| start time | `/proc/<pid>/stat` field 22 | **the field that makes it sound** -- a recycled pid cannot reproduce it |
| `argv[0]` | `/proc/<pid>/cmdline` | a recycled pid would also have to be running the same binary |

A pid is a reusable integer. Between a child dying and a drain running, the
kernel is free to hand that number to something else entirely, and a supervisor
that skipped the check would eventually `SIGKILL` an unrelated process
belonging to the operator. When the check fails the pid is reported under
`notSignalled` with the reason, and nothing is sent.

The same rule is why **a discovered service is never touched**. A deployment
that attached to a constellation somebody else is running has no claim on it,
and `deploy stop` reports those services under `leftRunning` with the reason --
"this deployment discovered or attached to this service and never started it".

`argv[0]` is **waited for, not sampled**: `/proc/<pid>/cmdline` holds the
*parent's* argv until `execv` replaces the image, so a cmdline recorded
immediately after `fork()` records the conductor's own name, and every later
signal would be refused against a value that was never right.

One clause since net4b (19.D5, NB4-10; the owner's Q5): the stale sweep at
conductor start may end a DEAD conductor's own channel -- the ssh client or
launcher a record names, whose deploy id names a conductor pid that is gone or
is not a pf_Conductor -- after the same three-part check, with SIGTERM, two
seconds, SIGKILL, said as one stderr line (`conductor.channel_ended`) and under
`channelsEnded` in its report. A service's pid is never signaled by the sweep,
and a live conductor's channels are never touched (sections 6 and 11.6).

---

## 5. The staging is the harness's, generalized

`run_scenario.sh`, `run_generalized.sh` and `run_nested.sh` have staged this
constellation the same way for six passes, and every green lane is evidence for
that recipe. The supervisor does what they do, in the same order:

* a **private copy** of each service directory, never the tracked tree, and
  never `build/` as a working directory -- made by the conductor on its own
  host or, for a `launch`/`ssh` process (section 11), by pf_Launch on the
  service's host from `<layoutRoot>/<instance>` of that host's clone, through
  the one recipe both share (`pf_Child::stageDirectory`): nothing but argv and
  the streams crosses a channel;
* `pf_Domain_Id.ini` written into each copy, one line, LF only;
* `DCPSInfoRepo` **first** when the plan says to spawn one, gated on a
  non-empty `repo.ior` rather than on a sleep;
* `-DCPSInfoRepo localhost:<port>` on every child under `profile local`; under
  a file profile (section 11) `-DCPSInfoRepo <the conductor's address>:<port>`,
  the InfoRepo bound to `iiop://<that address>:<port>`, and every spawned
  process given THE FORM for ITS OWN host (net2b, NX-4): a transport file
  `pf_transport.ini` in its copy (`[common] DCPSGlobalTransportConfig=<file>`,
  `[transport/pf_tcp] transport_type=tcp local_address=<address>:`) named by
  `-DCPSConfigFile`, with `-ORBListenEndpoints iiop://<address>:`; never
  `-DCPSDefaultAddress`;
* dependency order **Register, then OverallProblem, then masters, then
  subproblems**;
* launched through `stdbuf -oL -eL`, because the services' `std::cout` sites
  are block-buffered when redirected and a readiness banner can otherwise sit
  unflushed in a 4 KB buffer well past the event. (Setting
  `LD_PRELOAD=libstdbuf.so` by hand was tried first and **measured failing** --
  the shim is not on the default search path -- and the per-service deadline
  correctly reported the banner that never came.)
* **stdin held open on a pipe.** Not a detail: `pf_App` blocks in `cin >>` (the
  Register and the OverallProblem service read no stdin) and `std::signal` installs with restart
  semantics, so `SIGTERM` alone leaves the read blocked -- while *closing*
  stdin is worse, because EOF turns that main loop into a 100%-CPU busy spin.
  The drain writes the same real token (`"1\n"`, because `operator>>` skips
  whitespace and a bare newline leaves the read blocked).

**Service ids are never invented.** A spawn plan takes the staged service
directories in a fixed order and lets each keep the id its own
`pf_*_Service_Id.ini` already carries. Running out of pool entries is a **plan
error stated by name**, never a silent reuse: two services sharing one id is
the one failure mode that looks like success until the answers are wrong. The
master pool holds exactly one entry, because the repository stages exactly one
RMP directory -- the nested lanes' `rmp2` is made at run time with an id the
*harness* chose, and a supervisor doing the same would be inventing a registry
identity.

---

## 6. The two ladders

### Readiness

```
spawn InfoRepo    only if the plan says so AND something is to be spawned
                  gated on a non-empty repo.ior
Register          banner            (it registers with nobody, so its banner
                                     IS the decision), plus one settling
                                     second -- the same allowance every
                                     harness makes
OverallProblem    banner, then registration acknowledgment #1
masters           banner, then registration acknowledgment #n
subproblems       banner, then registration acknowledgment #n
discover/attach   InfoRepo reachable, then the submission's own registry query
```

### Drain

```
stage 1   SIGTERM, then the stdin token "1\n"   -- in that order: the signal
                                                  sets the flag, and the token
                                                  is what lets a
                                                  restart-semantics `cin >>`
                                                  observe it
stage 2   wait out terminateGraceSeconds (default 10)
stage 3   SIGKILL the survivors, and SAY SO in the report
```

Every stage is preceded by the identity check. A service needing `SIGKILL` is a
**reportable observation**, not a silent cleanup detail -- the same judgment
every harness teardown makes.

### The exit rule, at every service's end

Every service kind -- a leaf, a master (root, mid, resource master), the
overall-problem service, the Register, the application -- ends by one rule, so
that what its exit status says is what it did:

1. **The point of no return.** The service has flushed its records and written
   its results, and has written its departure: a leaf and a master send the
   masters that read their statuses `state.service_departed` and wait at most
   2 s for its acknowledgment (`PF_EXIT event=departed role=<role> service=<id>
   acknowledged=<yes|timeout|no|not_written> waited_ms=<n>`); then the
   participant's teardown deletes every entity, which disposes its instances.
   The application departs in order (`state.client_departed`, its writers
   acknowledged first). The Register and the overall-problem service have no
   master reading their statuses: their departure is their participant's
   teardown.
   A master that reads a child's departure releases the child at once, as it
   releases a lost one (`transition=departed`), never waiting out the liveness
   lease.
2. **The vendor's complete shutdown, bounded.** `TheServiceParticipant->shutdown()`
   then runs, so that the transport's goodbye reaches the peers whenever it can,
   under a limit of 5 s -- the longest shutdown measured on the widest
   deployment (k4_wide_root_cpu, 84 services: 301 ms) with a margin of more
   than ten times, and inside the drain's 10 s grace with the departure's 2 s. The application skips it after a campaign that lost
   a peer (`teardown=skipped; reason=peer_lost` on its departure record): there
   the vendor's transport asserts on the dead peer's pending data.
3. **Nothing after the point of no return changes the exit status.** The limit
   reached, a hang, or a fatal signal (SIGSEGV, SIGABRT, SIGBUS, SIGILL, SIGFPE)
   inside the shutdown or in the static destruction after it ends the process
   with the code it was ending with -- at once on a signal, at the shutdown's
   limit, and at 1 s after the shutdown's end (`PF_EXIT event=after_shutdown
   ... outcome=limit_reached`) -- never 134 or 139, with two exceptions the
   guard cannot reach: a fault on a thread that blocks the signal (the vendor's
   reactor threads block every signal; an abort is not blocked) and a stack
   overflow end the process with the signal's own status. The participant's
   teardown before the shutdown is under neither limit: it is bounded by the
   vendor's pending timeout for each writer (5 s by default). One record line names
   the vendor's outcome, written through a descriptor opened beforehand:
   `PF_EXIT event=vendor_shutdown role=<role> outcome=completed|exception|limit_reached|signal
   [signal=<n>] ms=<n> limit_ms=<n> code=<code>` (`pf_ExitGuard.h`).

### The conductor's own lock (SEAM-1a, B64)

`<socket>.lock` is taken before the conductor detaches (so a refusal reaches a
terminal) and REWRITTEN by the daemon after `setsid` and the second fork, with
its own pid (conductor_control_api.md s7). Before SEAM-1a it named the process
that forked away at once (lock 1151928, ping 1151930), so a takeover after a
crash reported a pid that had never served. `run_conformance.sh` asserts lock
pid == ping pid; `pf_Conductor_Tests` asserts it through the daemon's own
fork/setsid/fork sequence and the stale takeover that follows a SIGKILL.

### The stale sweep, at conductor start

Reads every `*.pid` under the run root and **removes dead RECORDS**. Since
net4b (19.D5, NB4-10; the owner's Q5) it signals ONE thing: a DEAD conductor's
own ssh clients or launchers -- a `launch`/`ssh` record whose deploy id names a
conductor pid that is gone (or is not a pf_Conductor by its argv0) and whose
CHANNEL pid passes the three-part identity check gets SIGTERM, two seconds,
SIGKILL, and is listed under `channelsEnded: [{pid, instance, host, signal}]`
(the remote launcher logs `channel lost` and keeps the service, which the probe
then reports under `remoteSurvivors` as before); a channel pid reused by
another program is untouched and listed under `channelIdentityMismatch`. The
report's `signalled` counts the channels ended, and each ended channel is one
line on the conductor's stderr, `pf_Conductor: channel ended
code=conductor.channel_ended pid=<p> instance=<i> host=<h> signal=<s>
conductor_pid=<c> utc=<t>` (the code in pf_Error.h). A service's pid is never
signaled by the sweep; a pidfile whose process is alive and still passes the
identity check belongs to a live deployment this conductor did not start and
is **left exactly where it is**.

**Restart policy v1: none -- no AUTOMATIC restart.** A child that exits is
recorded as exited with its code and is not restarted by the conductor on its
own. A v1 that restarted silently would hide exactly the failure a deployment
exists to surface. Since net4b (19.D5, NB4-8; the owner's Q3) the OPERATOR
restarts one row: `pf deploy restart <instance>` runs the drain ladder on the
live row (term, the grace, kill -- said), then the row's resolved action again
into a fresh run directory `<instance>.<restartCount>` (the stream appended, a
channel's new launch log beside the old), awaits readiness on the row's own
deadlines with the Register's acknowledgment of THIS id read after the
restart's offset, and keeps the row in place with `restartCount` + 1 and its
pid, remote pid, channel and `startedUtc` replaced. Refused by name: a stopped
deployment, an unknown instance, a row the deployment discovered or attached,
the InfoRepo, a row whose channel is `lost` or `reattaching` (the reply says
which and what to do).

---

## 7. A deployment IS the placement resolution

`pf_Submit_Flow` resolves placements against the **registry** and has no
concept of starting anything -- that is the whole reason `placement.spawn` was
refused until this pass. Now that the supervisor starts and owns processes, a
document that still said `spawn` at submit time would reach the submission path
and fail with `exit_PlacementUnresolved` **against processes that are up,
registered and answering**: an exit code that is right about the code path and
completely wrong about the world. (Measured, on the first green `deploy start`.)

So `run.submit` submits the **resolved** form. Every spawned member and every
attached member keeps its service id in an explicit placement; the ids are
captured at deployment startup, before a later change to a staged template
could change the submission.
The submission asks the Register for exactly those ids under the liveness
window (the query's `serviceIds`): a member whose heartbeat is older than the
window is left out and named (`registry.liveness_excluded`,
`excluded=<id>@<host>:<age_ms>`, exit 8 within the Register's reply), and no
service of another deployment can take its place. A member stated on another host by a host map
uses the id in its retained staged source, and an unreadable or zero id refuses
the start by instance and host. A discovered binding keeps the query the author wrote.

Only the **exported copy inside the run directory** is rewritten. The stored
revision is immutable and the fixture on disk is never opened for writing -- a
deployment rewriting the catalog would be a deployment editing history -- and
the document that actually ran is left on disk, so what was submitted can be
read afterwards rather than inferred. `pf_Submit_Flow.cpp` is not opened by
this pass at all.

---

## 8. TW-F1: the socket path budget

`sockaddr_un.sun_path` is 108 bytes including the terminator, so **107** is the
longest path that can be bound.

`run_workbench.sh` v1 bound `conductor.sock` **inside** `$WORKDIR`, so the
socket path length depended on where the repository happened to be checked out:
86 bytes in one checkout and 110 in another. The lane failed in the second, and
the conductor's own diagnostic (W2's self-correction) named it precisely, which
is what made this a two-second fix rather than an investigation.

**The rule this pass adopts:** a control socket's path must never be a function
of the checkout depth. Every `wb` scenario defaults its socket to a short
per-run path (`/tmp/pf-wb-<UTC>-<pid>/conductor.sock`, created `0700` and
removed at teardown), and staging performs a **path-budget check** that fails
fast with the byte count, in the same style the conductor's own diagnostic
uses:

```
run_workbench.sh: the control socket path is too long for AF_UNIX (108 bytes, limit 107): /tmp/pf-wb-overbudget-dddd.../conductor.sock
run_workbench.sh: pass a shorter --sock-dir; the socket does not have to live near the workdir
```

The **workdir has not moved**: it is still `tests/e2e/.runs/<UTC>-<scenario>`,
and `--workdir` still overrides it. Only the socket moved.

---

## 9. What this pass does not claim

* **No restart, no backoff of a service.** Stated in section 6 and in the
  roadmap. The re-attach of section 11 (net3b) is of a CHANNEL, with backoff,
  to a service that never stopped; it restarts nothing.
* **Remote placement is by a profile file, and only by one (net3b, row
  19.D3; section 11).** `--profile local` is built in and reads no file; any
  other value names a file of schema `pf.deploy_profile.v1`
  (`$HOME/.plasticfog/profiles/<name>.json`, or the path itself when the value
  carries a slash). A profile that is missing, unreadable, of another schema,
  or that places what the plan's rules refuse is **refused** by name rather
  than defaulted -- quietly giving an operator the local shape when they asked
  for another would deploy something they did not ask for. The control plane
  (the Register and the OverallProblem service) runs on the conductor's host
  in this build; a profile placing either elsewhere is a plan error by name.
* **A lost channel ends no service by itself.** The profile's `onChannelLoss`
  (`keep`, the default; or `drain`) is pf_Launch's rule on its host when its
  channel is gone (section 11): under `keep` the service runs on and the
  conductor re-attaches; under `drain` the launcher drains it where it is. The
  conductor never signals a remote pid; a channel it cannot re-attach at
  `deploy stop` is reported under `notSignalled` with the hand-drain line, the
  service left running.
* **No adoption of a survivor after a conductor restart (row 22).** A new
  conductor's stale sweep probes every `launch`/`ssh` record under its run
  root and REPORTS a live one (`remoteSurvivors`, the record kept, signaled
  0); it does not take it into a deployment. `pf_Launch --drain <runDir>` on
  its host ends it by hand (RL-7).
* **One deployment per conductor.** A second `deploy.start` is refused with the
  first deployment's id in the message, because two deployments sharing one
  staged pool would share service ids. After `deploy stop` the refusal says so
  by name (net4c, B136): the deployment is stopped, and a conductor serves one
  deployment in its life -- stop this conductor and start another.
* **`deploy start` does not verify per-service registration for discovered
  bindings.** It says so in the status row (section 3). The submission does
  verify it.
* **More than one master cannot be spawned.** The staged pool holds one RMP
  directory; a second is a stated plan error.
* **What a shared domain costs an idle master (admit1; B98, OPEN).** A master
  sharing a DDS domain with other constellations' services hears their
  `PF_SERVICE_STATUS` records. Since seams2 (DQ-005) it keeps none of them --
  each is dropped and counted, or held inside a bound of 256 for 30 s -- and its
  live heap stays flat: under ten floods of 10,000 foreign records (admit1's heap
  profile, ASan's live-heap report on the root) the root's live allocations grew
  51,880 bytes over floods 4 to 10, about 9 kB per flood, the growth context
  OpenDDS's own built-in Topic reader (`DataReaderImpl::update_lookup_maps` on
  `DataReaderImpl_T<DDS::TopicBuiltinTopicData>`, one set node per sample it
  never reads). Its RSS still rises: about 1.2 MB per flood for the first three
  or four floods (the allocator keeping what the freed records used), then
  about 128 kB per flood (88,576 -> 93,692 kB over nine floods). The same ten
  floods with the root under glibc's tunables (`GLIBC_TUNABLES=
  glibc.malloc.arena_max=1:glibc.malloc.trim_threshold=131072` on its launch
  line) rise 3.4 MB over the first three and are then flat (92,300 -> 92,272 kB
  over floods 4 to 10): the per-flood residue is the allocator's arenas, the
  first megabytes a high-water mark. Neither is this product's retention; a
  deployment that shares a domain with other constellations should expect a few
  MB of RSS at an idle master (and, with glibc's default arenas, a slow
  residue), set the tunables above, or give each constellation its own domain.
  The built-in-topic residue is OpenDDS's (`DCPSBit`, or a reader that takes
  those samples), not this plane's.
* **The supervisor launches each master under those tunables (hygiene1, HY-10 h;
  admit1 Q7).** A master's launch line (`pf_RmpService`, the root's and every
  mid's binary) carries `GLIBC_TUNABLES=glibc.malloc.arena_max=1:glibc.malloc.trim_threshold=131072`
  unless the operator's environment already sets `GLIBC_TUNABLES` or
  `MALLOC_ARENA_MAX` (the operator's setting wins); a leaf's, the Register's and
  the OverallProblem service's lines are unchanged. The decision is
  `pfSupervisorMallocTunables()`, held by pf_Conductor_Supervisor's unit; it is
  not measured live in this pass.

---

## 10. Roadmap

1. **A resolve-only mode of `pf_App`** (`--resolve-only`, exiting after the
   registry query with the resolved placements printed). It would turn the
   discover/attach readiness check from "the InfoRepo is reachable" into a real
   per-service gate, and it is a small addition to a path that already exists
   (`resolveQueries` plus the `--wait-services` loop). It needs
   `pf_Submit_Flow.cpp`, which this pass does not own.
2. **Restart with backoff**, and a policy vocabulary in the document to select
   it. The status table already distinguishes `exited{code}` from every other
   state, which is the input a restart policy needs. net4b (19.D5, NB4-8)
   landed the operator's half, `pf deploy restart <instance>` (section 6);
   the automatic half and its vocabulary are still this item.
3. **Remote providers -- DONE (net3b, row 19.D3; section 11).** `profile`
   was the named axis, and a file profile added the `launch` and `ssh`
   providers without re-deciding the plan shape: `stagedDir` stays the
   conductor's own copy (the registration gate reads it), `remoteStagedDir`
   and `remoteRunDir` are the provider's paths on the service's host, and
   `binary` is resolved there by pf_Launch.
4. **A second staged master directory**, which is all that stands between this
   build and a spawned nested topology.
5. **A participant in the conductor** remains possible (probe Q1 says so) but
   is pinned to one InfoRepo per process lifetime (section 3). Anything that
   needs it -- `results.*` streaming in W4 is the obvious candidate -- has to
   decide what to do about that, and it is cheaper to decide it once than to
   discover it twice.

---

## 11. The remote provider

Pass **net3b** (queue rows 19.D3 and 19.D4; the design memo net3a and the
owner's answers of 2026-10-20 to its six questions; the review chat's re-attach
design). The conductor stays one process on one host, holds no DDS participant
and signals only pids its own fork returned. A service on another host is
started over ONE plain ssh client per service, whose remote command is a small
DDS-free binary of the tree, **pf_Launch**, the service's parent on its host; a
service on the conductor's own host can be started the same way without ssh
(the `launch` provider). Where each thing lives:

```
 conductor's host                                  |  the service's host (over ssh; or this host, `launch`)
 pf_Conductor (one connection at a time, no DDS)   |
   supervisor: fork ssh -------------------------------> sshd -> bash -c 'source <envScript> && exec pf_Launch --spawn ...'
     stdin pipe (held): term | kill | status ------->   stdin  (the bridge's input)
     <instance>.log <------ the service's stream -----   stdout (the bridge: a tail of <into>.pfl.log from an offset)
     <instance>.launch.log <-- the protocol lines ----   stderr: started / alive / attached / exited / unknown
     identity check: the CHANNEL's pid, start ticks,|   pf_Launch: stages <layoutRoot>/<instance> -> <into>, holds
       argv[0] (ssh; or pf_Launch under `launch`)   |     stdin.fifo, forks the service through stdbuf -oL -eL,
     remote identity from `started` (pid, ticks,    |     relays its stream BYTE FOR BYTE into <into>.pfl.log,
       cmdline, host) kept in <instance>.pid        |     writes <into>.pfl.pid, listens on <into>.pfl.sock,
     awaitBanner reads <instance>.log               |     signals ONLY the pid its own fork returned
     awaitRegistration reads reg.log (local)        |   the service: -DCPSConfigFile pf_transport.ini
     the InfoRepo bound to iiop://<conductor addr>: |     (local_address=<its host's address>:),
     reg and ovr local in this build                |     -ORBListenEndpoints iiop://<its address>:,
                                                    |     -DCPSInfoRepo <conductor address>:<port>
```

### 11.1 The profile

`pf deploy plan|start <app[@rev]> --profile NAME|FILE`. `local` is built in and
reads no file (its plan is byte for byte the W3 document, pinned by a golden
unit). Any other value is a JSON file of schema `pf.deploy_profile.v1`, read
from `$HOME/.plasticfog/profiles/<name>.json` or, when the value carries a
slash, from that path:

```json
{ "schemaVersion": "pf.deploy_profile.v1", "name": "lan2", "conductorHost": "hosta",
  "hosts": {
    "hosta": { "address": "198.51.100.3", "provider": "local" },
    "hostb": { "address": "198.51.100.4", "provider": "ssh", "ssh": "hostb",
               "layoutRoot": "/opt/pf/src",
               "runRoot": "/tmp/pf-runs",
               "envScript": "/opt/pf/env.sh" } },
  "placements": { "priceSubproblem": { "host": "hostb", "spawn": true } },
  "defaultHost": "hosta", "infoRepo": { "host": "hosta" }, "onChannelLoss": "keep" }
```

The hosts, addresses and paths are placeholders (198.51.100.0/24 is reserved for documentation). The development lab's
values are in the install guide's Appendix A (`install_from_scratch.md`).

A host carries `address` (what its processes advertise), `provider` (`local`,
`launch` or `ssh`; `ssh` needs `ssh`, `layoutRoot`, `runRoot`, `envScript`, and
takes `launcher`, default `<layoutRoot>/build/pf_Launch`). `placements` are
keyed by instance (`sub1`), binding (`vehicle_1/priceSubproblem`) or service
role (`priceSubproblem`), the most specific key winning and a process no key
names landing on `defaultHost`. Since net4b (19.D5, NB4-9; the owner's Q4) a
placement's value is the host's name (the canonical short form) OR an object
`{"host": "<h>", "env": {"NAME": "VALUE", ...}}` whose env map reaches that
CHILD's environment and nothing else (not pf_Launch's, not the conductor's):
`--env NAME=VALUE` per entry on pf_Launch's line for `launch` and `ssh`, setenv
between fork and exec for `local`; the plan's action prints `env` only where a
placement carries one, so the `local` plan is byte for byte what it was.
The object may also say `"spawn": true`: the explicit, document-named subproblem
services of the bindings it wins are then OWNED by the deployment instead of
attached -- one spawn per id a binding names, instance `svc<id>`, staged from
the `sub1/` template with the copy's `pf_Subprob_Service_Id.ini` rewritten to
that id and gated on that id's registration; no InfoRepo, Register or
OverallProblem service comes with them, because wherever an explicit document
is placed its control plane already runs. The planner reads `spawn` per binding
(a binding key, else the role key -- the instances are what it makes), and
`local`, which reads no file, cannot say it.
Refused by name: a key other than `host`, `env` and `spawn` in the object, an
object without `host`, an env that is not an object of string values, a NAME
that is not `[A-Za-z_][A-Za-z0-9_]*`, a VALUE with a newline or a NUL, a `spawn`
that is not a boolean, and under `ssh` a value the remote shell would split. `infoRepo.host` must be the conductor's host;
`onChannelLoss` is `keep` (the owner's choice, net3a Q3) or `drain`. Every
error is by name, before any spawn: an unknown host in a placement, a host
with no `ssh` that is not the conductor's, `conductorHost` not in `hosts`, the
InfoRepo elsewhere, the Register or the OverallProblem service placed off the
conductor's host ("the control plane runs on the conductor's host in this
build"), `spawn` on a master's binding ("this build spawns subproblem services
only; the master stays attached or pool-spawned"), `spawn` asked of a binding
a registry query places ("spawn is for the service ids a document names"), an
unknown key, a wrong schema, an unreadable file. The plan also
refuses a pf_Launch socket path over AF_UNIX's budget (TW-F1, section 8: the
widest id `<app>-r<rev>-9999999.999-ffffffff` is measured, "use a shorter runRoot") and
an argument with a space ("which the remote shell would split").

A field of the wrong type -- `defaultHost`, `onChannelLoss`, `infoRepo.host`,
or a host's `provider`, `ssh`, `layoutRoot`, `runRoot`, `envScript` or
`launcher` -- is refused naming the field, never read as its default.

### 11.2 The plan's fields

Under a file profile `deploy plan --json` prints the W3 document plus
`profile`, `profileFile`, `conductorHost`, `hosts` (as read), `onChannelLoss`,
`infoRepo{host, address, port}`, and per action `host`, `address`, `provider`;
a `launch` or `ssh` action also `launcher`, `remoteStagedDir`
(`<layoutRoot>/<instance>`; under `launch` the conductor's staged copy),
`remoteRunDir` (`<runRoot>/deploy-<id>/<instance>`, `<id>` bound at `deploy
start`), and for `ssh` `sshTarget` and `envScript`. The deploy id is
`<app>-r<rev>-<pid>.<seq>-<token>`: the application, its revision, the
conductor's process id, the conductor's deploy sequence, and eight hex digits
the conductor draws from the system's random source once in its life. The
token is there because the first four repeat for a conductor that is given an
earlier conductor's process id: without it that conductor would form the
earlier one's id again, and a launcher could read the earlier deployment's
claim as its own, or a deployment stage into the earlier one's run directory.
The stale sweep reads the process id between the last `-` and the last `.`
before the token (an id without a token, from a conductor before this rule, is
read the same way). Its `args` carry THE FORM
for its host and the conductor's InfoRepo:
`-DCPSConfigFile pf_transport.ini -ORBListenEndpoints iiop://198.51.100.4: -DCPSInfoRepo 198.51.100.3:12472`.
`stagedDir` stays the conductor's own copy -- the registration gate reads a pool
spawn's id file there -- and nothing of a profile appears under `profile local`.
A document-named child the deployment owns also prints `stageServiceId`, the
document's id (its `instance` `svc<id>`, its `stagedDir` the `sub1` template,
under `ssh` its `remoteStagedDir` `<layoutRoot>/sub1`): the staging rewrites the
copy's id to it and the registration gate awaits it, never the template's.

### 11.3 pf_Launch

`pf_Launch --spawn --instance <i> --deploy <id> --stage-from <dir> --into <runDir> --domain <n> [--advertise <address>] [--on-loss keep|drain] [--grace <s>] [--role <serviceRole>] [--stage-id <n>] [--env NAME=VALUE ...] -- <binary> [<argument> ...]`
stages the copy (section 5's recipe, plus `pf_transport.ini` when it
advertises; `--stage-id <n>` rewrites the copy's `pf_Subprob_Service_Id.ini`
whole to `<n>`, the bare decimal on one line -- a copy without that file is
refused by name -- and is refused beside a master `--role` before anything is
copied), makes `<runDir>/stdin.fifo` and holds it read-write, forks the
service through `stdbuf -oL -eL` (a master under the GLIBC tunables of section
9 by `--role`) with stdout and stderr into one pipe, and relays that pipe BYTE
FOR BYTE into `<runDir>.pfl.log` -- the one source of the stream. A BRIDGE (its
own stdin and stdout at launch; later an `--attach` client's socket) receives
the stream by tailing that file from an offset, so replay and live are one
reader and nothing is duplicated or lost. The protocol lines go to the bridge's
error side: `started pid=<n> ticks=<n> cmdline=<argv0> host=<h> utc=<host time>`
once the cmdline has settled; then, on its input, `status` -> `alive pid= ticks=
cmdline=` or `exited code=<n> [signal=<n>] [killed=1] drainedBy=<x>`; `term` ->
SIGTERM, the token `1\n` into the FIFO, `--grace` seconds (default 10), then
SIGKILL said as `killed=1`, then `exited ...`, the socket and the FIFO removed,
the record `<runDir>.pfl.pid` rewritten with the exit, exit 0; `kill` -> SIGKILL
and the same with `drainedBy=kill`; `from <offset>` (an attach client's first
line) -> `attached pid= ticks= cmdline= host= since=<startedUtcHost>
replayFrom=<offset>` and the stream from there; anything else -> `unknown
<line>`. The `.pfl.` infix keeps its files apart from the conductor's
`<instance>.log`, `.launch.log` and `.pid` when both are on one host.

The channel's loss (EOF on the bridge, or a write to it failing): under
`drain`, SIGTERM, the token, the grace, SIGKILL, then
`eof_drain pid=<n> code=<n> after_ms=<n> utc=<h>` into `<runDir>.pfl.launch.log`,
the record `drainedBy=eof`, exit 0 (RL-6: 56 ms after the loss); under `keep`,
`channel lost utc=<h>` into the launch log, the bridge dropped, the service
UNTOUCHED, the socket accepting the next bridge. `pf_Launch --attach <runDir>
[--from N]` connects to `<runDir>.pfl.sock` and bridges its stdin and stdout to
it (the two copies of the binary speak over the socket in frames: one type
byte, `O` the stream or `E` a protocol line, a four-byte length, the bytes, at
most 16 MiB -- the ssh channel itself carries two plain streams; a frame once
begun must arrive whole within two seconds at its reader, and a write waits at
most two seconds for its reader, so a launcher or a relay stopped or starved
for two seconds inside a frame ends the channel, as the channel's loss above); `--probe <runDir>` answers
`alive ...`, `exited code=<n> drainedBy=<x>` from the record, or `gone`, exit
0 | 0 | 3; `--drain <runDir>` attaches, sends `term`, prints the `exited` line
and exits 0 (3 when the launcher is already gone). `--version` prints
`pf_Launch <commit>`. THE SOCKET'S PATH, ONE RULE: the socket is
`<runDir>.pfl.sock` with `<runDir>` as given -- made absolute and lexically
normal, never resolved through a link. The plan measures that path against
AF_UNIX's 107 bytes (with the widest deploy id), the launcher binds and
measures the same bytes, and every attach, probe and drain connects through
it; a run directory reached through a link whose canonical path is longer is
served all the same. The claim, the record and the logs are kept at the
directory's canonical path, so one directory has one claim however it is
spelled. pf_Launch never signals a pid it did not fork, never
passes `-DCPSDefaultAddress`, and links no DDS: pf_Conductor_Child (the
staging, the identity check, the record), pf_Json, std and POSIX.

Before staging or starting a child, the launcher holds an exclusive flock on
`<runDir>.pfl.lock` and checks or writes its deployment and instance identity
through that same descriptor. The lock file remains after exit and is never
unlinked or replaced: its contents permit the same deployment and instance to
retry a failed stage or restart an exited child, while its flock excludes a
second live launcher. A valid matching earlier `.pfl.pid` can initialize that
claim; without either ownership record, an existing destination, log or endpoint
is refused by name. A still-live recorded child is refused even after its
wrapper has died. Endpoint binding precedes staging; a socket is removed only
after a nonblocking connection probe returns `ECONNREFUSED`, and ordinary
files, symlinks, live sockets and indeterminate probes are retained.

The same claim guards every directory a run or a deployment writes: a run
directory is used only when this run created it, exclusively, and a deployment
directory (`deploy-<id>`) that already exists is refused by name; a second
Register started in the directory of a live Register is refused before it
touches the database; and a submitted file is kept under the run's
`definition/`, so no name a later file carries can overwrite the definition
whose hash the run recorded. An owner that has ended may claim again: an exited
child restarted, a Register restarted in its directory, the re-attach after a
lost channel (11.4).

### 11.4 The channel, its loss, the re-attach

In the supervisor a `launch` or `ssh` process has a CHANNEL -- its local child
(the ssh client, or pf_Launch itself), with the three-part identity of section
4 -- and a REMOTE identity (`remotePid`, start ticks, cmdline, host, read from
`started`; `remoteRunDir`, `provider`, `sshTarget`, `envScript`, `launcher`,
`onLoss` from the plan), both kept in `<deploy>/<instance>.pid`. The ssh client
is forked with `-o BatchMode=yes -o ServerAliveInterval=5 -o ServerAliveCountMax=3`
and the remote command `bash -c 'source <envScript> && exec <launcher> <args>'`;
its stdout IS `<instance>.log` and its stderr `<instance>.launch.log`, so
awaitBanner, awaitRegistration, `pf logs` and `--follow` read the same files
they always did. A remote start costs the channel: 2.6 to 3.1 s to READY for
one or three leaves on host B (R1, R2), against 2.4 s under `launch` on one
host.

The supervisor's reap sees a channel exit. With `exited ...` in the launch log
the row is Exited with that code and `drainedBy` (a `killed=1` becomes the note
`SIGKILL was required at drain (remote)`); without it the row is `lost`, and
the RECOVERY LOOP runs from the serving loop's idle quarter-seconds and from
`deploy status`: under `keep`, a new client with
`--attach <remoteRunDir> --from <the local <instance>.log's size>` (over ssh
for `ssh`) at 1, 2, 4, 8, 16 and then every 30 s (`reattaching <n>`),
`attached` -> `attached` again with `reattachCount` + 1 and the new client's
pid; an attach that reports `exited` or `gone` -> Exited, said; under `drain`,
a `--probe` on the same schedule until it reports `exited` (`drainedBy=eof`).
Because the attach replays from the local log's size, the local
`<instance>.log` is byte for byte the remote `.pfl.log` after every re-attach:
RL-4 kills the ssh client under `keep` and reads the row attached again after
about 2.06 s with the remote pid unchanged, the run optimal after it, and the
two logs equal at the end (96,024 bytes); R3 by hand measured the same
(2,055 ms). Under `drain` the bytes a dying service writes after the loss stay
in the remote `.pfl.log` only (RL-6: 184 of 5,709).

Since net4b (19.D5, NB4-15) the loop runs DURING a run too: `run.submit` and
`run.command` are answered from a deferred reply (the child's exit or its
deadline polled each turn of the serving loop), so a `deploy status` sent while
a campaign runs is answered at once and the recovery loop keeps ticking. RF-5
kills sub1's ssh client 5 s into a 45 s campaign: the row is lost, re-attached
on the first attempt about a second later (`channel lost`, `reattach attempt=1
... result=attached` on the conductor's stderr), `deploy status` at +10 s
answered in 12 ms, the campaign optimal, the two logs equal at the end.

### 11.5 The drain

`deploy stop` writes `term\n` into the channel's stdin and waits for the exit
up to the larger of the grace and `grace + grace + 5` s (the launcher's own
grace is the conductor's `terminateGraceSeconds`). A channel `lost` at stop
time is re-attached first (three tries, 1 s apart); still lost, the row goes
under `notSignalled` with the hand-drain line (`ssh <target> bash -c 'source
<envScript> && <launcher> --drain <remoteRunDir>'`) and its record is KEPT,
the service left running under `keep` -- the never-signal rule of section 4 at
a distance. A channel alive after its wait is SIGTERMed then SIGKILLed as the
local child it is, said, and the remote probed. The stop report's entries
carry `host`, `provider`, `remotePid`, `remoteExitCode`, `drainedBy` (`term`,
`eof`, `kill` or `none`) and the note. RL-3 stops the remote service with
SIGSTOP before the stop: `term` cannot end a stopped process, so after the
grace the launcher's SIGKILL is said -- `exited code=137 signal=9 killed=1
drainedBy=term` in the remote launch log, the note in the report.

### 11.6 The stale sweep and a survivor

The sweep at the conductor's start (section 6) skips the launcher's own
`.pfl.pid` records and, for a record whose provider is `launch` or `ssh`, runs
`--probe` (over ssh for `ssh`): `alive` -> the record KEPT and the process
reported under `remoteSurvivors: [{host, instance, remotePid, remoteRunDir,
deployId, provider, pidFile}]`, signalled 0; `exited` or `gone` -> the record
removed; no answer -> kept, `unreachable` said. Adoption of a survivor into a
new deployment is not built (row 22). RL-7 SIGKILLs the conductor: the remote
service survives (`keep`), the new conductor's sweep reports it (kept 1,
removed 6), and `pf_Launch --drain` over ssh ends it by hand. Since net4b
(19.D5, NB4-10) that sweep also ENDS the dead conductor's own ssh client (the
orphaned channel RL-7 found alive) after the identity check and reports it
under `channelsEnded` (section 6).

### 11.7 The build stamp

Two builds of one source met at net2a; two builds of two commits must not meet
unknowingly. At configure time CMake reads the first seven characters of
`git rev-parse HEAD` (one length on every clone; `--short` abbreviates to what a
clone needs) into a generated `pf_BuildStamp.h` (`PF_BUILD_STAMP`; the trees reconfigure when HEAD
moves; an unchanged tree does no work, measured in a scratch clone), every
binary answers `--version` with `<name> <commit>`, and every announcement
carries the commit under the option letter `V`, which the Register stores with
the service's options and echoes in its acknowledgment (`stamp=<commit>`),
logging `registry.build_stamp_mismatch` -- warn-only, never a refusal -- when a
registrant's differs from its own. The conductor's check is refuse-only: before
any spawn of a `deploy start`, each host that will run pf_Launch answers
`<launcher> --version` through the same channel line, and a commit other than
the conductor's refuses the start by name (`host hostb runs commit deadbeef;
this conductor is 5ac230f`), leaving NO deployment behind (RL-5: both hosts'
census 0, the InfoRepo never started, `deployed: false`).

### 11.8 The lanes

`pf_e2e_wb_launch` (W9 in lanes.txt) is the single-host proof of the wrapper
path: the wb002 spawn deployment under the `launch` provider at 127.0.0.1, the
launcher's `.pfl.log` byte for byte the conductor's `<instance>.log` for all
six services. The seven two-host lanes `pf_e2e_wb_remote_1` to `_7` (W10 to
W16; label `remote`) take their base profile from `PF_REMOTE_PROFILE` and,
when it names no readable file, print one `SKIP (...)` line and exit 77, which
ctest reports as `Skipped` -- so a host without a second host neither fails
nor passes them, and `ctest -LE remote` leaves them out. RL-1 one leaf
remote; RL-2 three; RL-3 the SIGKILL at a distance said; RL-4 the re-attach;
RL-5 the stamp refusal; RL-6 the drain on loss; RL-7 the survivor of a dead
conductor. Each ends with both hosts' census 0 and the remote run root removed
by its path. Measured on host A and host B on 2026-10-20: all seven
Passed (9.7, 11.1, 19.2, 12.7, 6.4, 28.3 and 17.3 s).

### 11.9 Where this differs from the memo

The memo's protocol had the launcher's files at `<into>.log` and `<into>.pid`
and no socket; as landed they carry the `.pfl.` infix and a socket, because
the `launch` provider puts the launcher and the conductor on one host (D-C).
The memo had `drain` the only loss policy; the owner chose `keep` as the
default, and the re-attach of 11.4 is what `keep` needs. The memo's stale
sweep stayed local (`remoteHostsSwept: none`); as landed it probes and reports
survivors. The memo's stamp carried the commit, a dirty flag and a build time
in an always-run target; as landed it is the commit alone, at configure time,
so an unchanged tree does no work (D-D). The attach socket speaks in frames,
which the memo did not have: a private wire between two copies of one binary.

### 11.10 What a deployment does when a service, a channel, a host or the InfoRepo is lost

The numbers (net4a's memo, measured again by net4b): a DEAD process is seen
by its writers' unmatch about 2 s after the kill (2.0 s by hand, 2.3 s on the
other host); a FROZEN process or an UNPLUGGED host by its lease, 12.6 s after
the freeze (the writer offers 5 s, the reader requests 15 s). Since net4b the
LEASE IS THE BOUND of a master's two waits: the readiness barrier ends within
one 100 ms slice of the mark (`transport.peer_lost ... phase=readiness`), a
round's reply wait likewise (`phase=reply`), and the block is resolved as
`children_not_ready` or as a reply timeout; since net4e the RESOURCE wait
reads the lease too (`pf_ResponseTable::waitForChild`'s predicate, the price
wait's shape: a resource child lost inside a round ends its wait at the mark,
`transport.peer_lost ... phase=reply` and `PF_RESOURCE_PEER_LOST`, resolved as
the resource timeout is -- Abort; `pf_e2e_fi_resource_leaf_killed`). The WINDOW (`readinessSeconds`,
60 s) still names a child whose writer handle was never learned (a leaf that
never adopted anything: nothing to mark), and the LIMIT (`replyTimeoutSeconds`)
still names a child that is alive and silent (the lying child of
`pf_e2e_fi_lying_child`: the lease cannot see it). A channel lost during a run
is re-attached on the first attempt after the link returns (about 2 s; RF-5)
and the serving loop answers meanwhile (11.4). An application's DEPARTURE is
bounded by the DDS pending timeout (5 s; a departure with a dead peer took 7.0
s where it hung before). A campaign that LOST A PEER ends, since net4c, by
`_exit` with the decided code right after its departure record (the record's
`teardown=skipped; reason=peer_lost`; `teardown=full` on every other
campaign), because OpenDDS 3.33.0 asserts inside its transport's stop
(`TransportQueueElement::decision_made: Assertion sub_loan_count_`, reached
from `TransportSendStrategy::stop()` with the bytes still pending for the
dead peer's link) when the service participant is shut down after such a
campaign -- exit 134 where 9 was decided, glibc's `corrupted double-linked
list` in the release build -- so pf_App skips that shutdown when a peer was
lost (B135, masked; the mask comes off with an OpenDDS fix or the upgrade of
19.D6). `PF_DDS_TEARDOWN=full` forces the full teardown the mask skips, for
measurement only (net5a): unset or `auto` keeps the mask; under `full` the
record says `teardown=full; forced=PF_DDS_TEARDOWN`. On OpenDDS 3.34.0 (ACE
6.5.24; built beside 3.33.0 for the measurement of 19.D6 by net5a) the abort
was not reproduced in three runs through `PF_DDS_TEARDOWN=full` where 3.33.0
aborts through the same switch -- never read as fixed; the mask stays until the
owner's upgrade decision after the release. The InfoRepo's loss ends no
campaign in flight (RF-8: optimal without it, the drain under 5 s).

The cause words, one sentence each (net4b, 19.D5, NB4-7 (3)):

- **`peer_lost`** -- a master's wait (the readiness barrier, or a round's
  reply wait) ended because the awaited child's writer UNMATCHED (a dead
  process, about 2 s after the kill) or its LEASE expired (a frozen process or
  an unplugged host, within the 15 s requested lease): `transport.peer_lost
  scope=subproblem:<id>; host=<h>; phase=readiness|reply; lease_s=5;
  transition=unmatched|not_alive`, resolved as `children_not_ready` is at the
  barrier and as a reply timeout is in a round, the degradedBlocks reason
  `peer_lost`.
- **`children_not_ready`** -- the readiness window closed before a child
  reported `state.module_adopted` and no writer of that child was seen lost:
  `transport.children_not_ready scope=subproblem:<id>; ... host=<h>`, Abort by
  the built-in default whatever P2 decides for the rounds.
- **`reply_timeout`** -- a child that adopted the module and stayed matched
  did not answer a round's request inside the reply deadline:
  `transport.timeout ... subproblem_service_id=<id>; ... host=<h>`, the block
  priced locally or the campaign aborted as the policy says.
- **`services_unavailable`** -- the Register could not supply the live
  services a submission needs (exit 8): the registered ones whose last
  heartbeat is older than the liveness window are counted on the reply
  (`LX=<type>=<n>`) and, since net4b, named per row (`LXR=<id>@<host>:<age_ms>`)
  and listed with their hosts in the Register's `registry.liveness_excluded`
  record.
