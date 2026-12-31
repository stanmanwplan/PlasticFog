# The control plane

`pf.problem_command.v1` addressed at a **live** constellation: pause, resume,
stop, halt, start and request_results, delivered over `PF_COMMANDS` and answered
over `PF_SERVICE_STATUS`.

This memo records what N3 built, the rulings behind it, and -- explicitly -- what
it did not build. Sections marked **NOT BUILT** describe a design that is
settled but has no code; nothing here should be read as a claim about running
behavior unless it names the lane or unit target that proves it.

---

## 1. The verb table

| Document verb | Wire command | Reaches | Meaning |
|---|---|---|---|
| `start` | `cmd_SOLVE` | master | Begin a campaign; at a completed root, rerun it (measured working, seams2: B96 NOT-SHOWN). Rejected against a mid (section 4); refused against an update's snapshot (section 9.3, pause1), and refused at the master when an update changed its subtree since its campaign (section 9.3, seams2 S-6) -- by row 34's guard `rerun_allowed` since admit1, so the master stays completed and its campaign servable. |
| `pause` | `cmd_PAUSE` = 25 | any | Stop responding/emitting **at the round boundary**. Solve state preserved. A master's pause pauses its subtree: it relays the verb to its children (section 3.2, D11). |
| `resume` | `cmd_RESUME` = 26 | any | Clear `cmd_PAUSE`. A master resumes the children it paused first (section 3.2). |
| `stop` | `cmd_HALT` | any | Halt the active solve at the head of the root's next pricing round, not at once: the round in flight runs to its end first (the note under this table); machine -> `st_NONE`. Rows already exist. |
| `halt` | `cmd_STOP` | any | Stop the process. Existing semantics, unchanged. |
| `request_results` | `cmd_RESULTS` | master | At a completed campaign, emit its envelope. Sent into a running campaign (a solve, prices out, prices awaited), the request is deferred and answered with the completed solve's envelope when the campaign completes; the campaign runs on (rows 13, 19 and 27, `queue_until_completed_or_none`). |
| `patch` | `cmd_PATCH` = 33 | the target's parent master (a root's own keys: the root) | patch1 (cap1-R3; D14 c, d): change limits of a running campaign, addressed to nodes, service instances or templates and resolved by the client; applies from the next wait; the target's own keys relayed to it; never a revision bump, never a snapshot rewrite, dies with its campaign. Answered before dispatch, never a state machine row. Section 1.3. |
| (none: master-issued) | `cmd_ABANDON` = 28 | a master's child (leaf or mid) | window1 (W-6): the master that sent it ENDED the campaign named by `SUB=<submission token>` (`FROM=<its service id>`). Release every wait for that campaign; never reply for it; return to idle; retire a late module of it at adoption. Section 1.2. |
| (none: master-issued) | `cmd_RELEASE` = 29 | a master's child (leaf or mid) | admit1 (A-1 b; D12): the root STARTED the campaign named by `SUB=<submission token>` (`FROM=<its service id>`), abandon's options; a child holding that campaign's module adopts it now and drops the modules it held before it; a mid relays it when it adopts. Answered before dispatch, never a state machine row. Section 8, admission. |

`stop`->`cmd_HALT` and `halt`->`cmd_STOP` are deliberately crossed. The document
verbs are named for what an operator means; the wire constants are named for
what the 2021 machine does. "Stop the solve" is `halt_to_idle`; "halt the
service" is process stop.

**A stop takes effect at the head of the root's next pricing round, and not at
once: the round in flight runs to its end first.** Under exact rounds the round
in flight includes the root's exact master solve and the children's pricing,
and no engine adapter reads a stop, so a stop waits for the engine's call to
return. A stop sent during exact rounds took 90, 95 and 204 s to end a
4,096-device campaign, and did not end an 8,192-device campaign within 300 s in
any of three runs (measured on the release commit). The campaign stop is still
the clean way to end a campaign, after which every service exits normally;
told to stop all at once in mid-campaign, most services of a large run crash in
the messaging library during shutdown (measured on an earlier build; [Known
issues](https://stanmanwplan.github.io/PlasticFog/known-issues/#a-stop-waits-for-the-round-in-flight)).

### 1.1 Constants

`cmd_PAUSE = 25` and `cmd_RESUME = 26` are documented beside `cmd_OVERLOOK` in
`pf_Globals.h` and mirrored in `pf_Command.h`'s doc block. They occupy the next
two slots in the `Solve:` group; nothing was renumbered.

`cmd_ABANDON = 28` (window1) is declared in `pf_Commands.h` beside
`pf_Commands::makeAbandon()` rather than in `pf_Globals.h`, which that pass could
not edit; 28 is the free slot between `cmd_CERTIFY` (27) and `cmd_SETUP` (30).
`cmd_RELEASE = 29` (admit1) is declared beside it, the last free slot before
`cmd_SETUP`. `cmd_PATCH = 33` (patch1) is declared beside them: the `Solve:` slots
20-29 are full and 30-32 are `cmd_SETUP`, `cmd_UPDATE` and `cmd_SELECT`, so it is
the next free value, in the `Problem:` group.

### 1.2 The abandon verb: a parent's terminal releases its subtree (window1, W-6)

No operator issues it. A MASTER issues it, to its own children, at the end of
every campaign -- optimal, infeasible, a limit, an abort, an exhausted window --
and only to the children still owed an answer: a child whose wait timed out,
that never reported ready, that the exhausted window left unwaited, or (at a
mid being released) whose request was outstanding when the release came. On a
clean terminal nobody is owed and nothing is sent. The carrier is this plane's
wire: `PF_COMMANDS` keyed on the recipient, published on the master service's
own `PF_COMMANDS` writer (the one its registration and heartbeat use), read by
the child's existing filtered control reader. The campaign is named by its
SUBMISSION TOKEN, never by a time. No IDL change.

| step | where | what |
|---|---|---|
| send | the master, at the end of `actionBeginRmpSolve()` (both paradigms: after `dipSolver()`, after `runBendersCampaign()`) | `releaseSubtree()`: one `cmd_ABANDON` per owed child; one `state.subtree_released` record, `phase=release; scope=<own>; submission=<token>; children=<ids>; sent=<n>; reason=terminal|relay` |
| arrive | the child's control listener, on the DDS thread | `pf_Control_Commands_Listener::setArrivalHook()` hands the command to the manager BEFORE queuing it, because the service thread that drains the queue may be the one parked in the wait. The hook sets flags and opens gates; it never publishes, solves or touches a state machine |
| release (a master child, i.e. a mid) | `pf_RmpService_Solver_Manager::onControlCommandArrived()` | only for the token its campaign clock runs for: a SILENT abort (the abort flags without an envelope), `pf_ReadinessTable::abandon()`, `pf_ReplyTable::abandonAll()`, `pf_ResponseTable::abandonAll()` -- every parked wait returns at once, and the children those slots were owed by are remembered for the relay |
| unwind | the mid's campaign thread | the collect breaks without recording; the round resolves silently; the next round head declines; the terminal event is the abort's (no envelope); the upward face takes its ordinary `ev_solver_failure` row with nothing published upward (no column, no `solver.invalid_result`); the watermark is reset as the halt-to-idle path resets it; `releaseSubtree()` relays `cmd_ABANDON` to the mid's owed children (`reason=relay`) |
| record | the child's own stream | ONE `campaign.abandoned` (category state), `scope=subproblem:<own id>; submission=<token>; reason=parent_terminal; service_id=<own id>` |
| idle (a leaf) | `pf_SubprobService_Solver_Manager::applyControlCommand()` | the existing halt-to-idle path the adoption uses: `cmd_HALT` (`halt_to_idle`, every state has the row), then `resetIterationWatermarks()`. A leaf whose solve was running finishes it as the stop path lets it and publishes nothing for the abandoned campaign (the reply and the cut are suppressed at the package step) |
| tombstone | both services | every abandoned token is kept; a module of one of them that arrives LATER (a delayed adoption) is retired at adoption, `campaign.abandoned ... reason=late_adoption; module_id=<id>`, nothing set up and no `state.module_adopted` sent; adopting a module of any other submission clears the tombstones (modules reach a service in order) |

`cmd_ABANDON` is never dispatched into a state machine as a verb (the frozen
table has no row for it; dispatching it would be a `state.command_rejected`).

**What it cannot do (W-7).** A parent whose own knob (`PF_SUBPROB_REPLY_TIMEOUT_SECONDS`
on that process only) is SHORTER than the budget its child computes gives up
first; the child cannot know it without a per-request budget on the wire, which
this plane does not carry. The release bounds the cost to one parent timeout:
the child is freed the moment the parent gives up (measured: 11 ms from the
root's terminal to the mid's `campaign.abandoned` on SY-001's line).
**Narrowed by limits1 (19.B23).** The per-child reply bound is now a declared
choice: `solver.limits.replyTimeoutSeconds` on the child's binding (or its
model's `resources.models.<id>.limits`, or `perServiceId.<id>` for one
instance) is stamped on the PARENT per child service id
(`pf.limits.<id>.replyTimeoutSeconds`) and replaces the parent's knob for that
child's waits, still bounded by the window. A parent that gives up first does so
because its document says so, not because of a process-wide accident; the child
still cannot know the parent's bound (no per-request budget on the wire). W-7
closes at limits2, when the parent's bound can be derived from the child's
declared inner time limit.
**W-7 CLOSED by limits2 (19.B24): the derived bound.** A child that declares a
time limit of its own -- a leaf's `engineTimeLimitSeconds`, a Dantzig-Wolfe
mid's `innerTimeLimitSeconds` -- and no reply limit has that limit mirrored on
its parent (`pf.limits.<id>.childTimeLimitSeconds`), and the parent's waits for
it take the limit plus one margin of the window (`max(5, window/10)`),
`limit_source=derived` on their `state.reply_deadline` records, still bounded by
the campaign budget. The compositions, one rule each (`pf_ReplyDeadline.h`):

| wait | bound |
|---|---|
| a price child's reply (collect, farm, rider) | min(declared reply limit, else the child's time limit + one margin, else `PF_SUBPROB_REPLY_TIMEOUT_SECONDS`; the remaining window less this level's margins) |
| a resource child's response (limits2, limits1 Q9) | min(declared reply limit, else the knob; the remaining window less this level's margins) |
| a mid's inner campaign (DIP `TimeLimit`) | min(declared `innerTimeLimitSeconds`; the remaining window less this level's margins), filed only where declared |
| a leaf's engine solve | its declared `engineTimeLimitSeconds`, filed only where declared |

Declared beats derived and derived beats the knob, so the parent never gives
up before the child's own declared budget is spent unless its document says
so. Measured (limits2 R4): the leaf's 2 s under a 120 s window -> the root's
`bound_seconds=14 ... limit_seconds=14; limit_source=derived`; the same leaf
with a declared 10 -> `limit_seconds=10; limit_source=binding`. A child with an
iteration bound only (`innerIterationBound`) derives nothing: its time is not
declared.

---

### 1.3 The patch verb: a limit of a running campaign, from the next wait (patch1, cap1-R3; D14 c, d)

`{"verb": "patch", "targets": {"nodeIds": [...] | "serviceIds": [...] | "modelRefs": [...]}, "limits": {...}}`:
one or more target lists (their union, de-duplicated by service id) and at least one of limits1's
five keys in limits1's ranges (`replyTimeoutSeconds`, `readinessSeconds`, `innerIterationBound`,
`engineTimeLimitSeconds`, `innerTimeLimitSeconds`). Refused by the codec: `targets.all`
(`schema.one_of`), no target (`schema.min_items`), `applyToChildren` (`schema.const`), no or empty
`limits` (`schema.required`), `perServiceId` (`schema.unknown_property`: a patch addresses an
instance itself), a value out of range (`schema.minimum`, `schema.maximum`); `limits`, `serviceIds`
and `modelRefs` on any other verb (`schema.unknown_property`).

**The client resolves; nobody else does.** `pf_App --command patch.json --against <snapshot>`
resolves every target against the snapshot before any DDS entity (`pf_RuntimeTopology::
resolvePatch()`): `nodeIds` through `placementServiceIds`, `serviceIds` as placed, `modelRefs`
through every node whose binding names the model (the snapshot carries `modelRefs` per node since
patch1; a snapshot written before it resolves nodes and instances and refuses a template by name).
An undeclared node is `command.node_ref`, any other unplaced target `command.target_unknown`, and a
key no reader at a target reads `command.patch_unread` -- "`<key>` is read by no node of role
`<role>` at `<node>/<service id>`" -- each exit 4. THE READER RULE: a leaf reads
`engineTimeLimitSeconds`, its parent its `replyTimeoutSeconds`; a Dantzig-Wolfe mid reads
`readinessSeconds`, `innerIterationBound` and `innerTimeLimitSeconds`, its parent its
`replyTimeoutSeconds`; any other master `readinessSeconds` (and its parent, if any, its reply
limit); since hygiene1 (patch1 Q9) a resource mid reads `innerIterationBound` too, its round cap
(`innerTimeLimitSeconds` stays Dantzig-Wolfe only). A TEMPLATE target takes, for each key, the
instances that read it (hygiene1, patch1 Q8): an engine key on a template a mid's subproblem half
shares with leaves goes to the leaves, each instance skipped is named on the command's stdout
(`PF_COMMAND: patch skips <node>/<service id> for <key>: a <role> does not read it`), and the patch
is refused only when no instance of the template reads the key ("`<key>` is read by no instance of
template `<model>`"); `nodeIds` and `serviceIds` stay strict.

**Addressed to the parent.** One `cmd_PATCH` (33) per (reader master, target): to the TARGET's
PARENT master -- it owns the reply wait and the derived bound, and it relays the target's own keys
-- or to the root itself for a root's own keys. Options `RT`, `CID=<campaign CID>.cmd-<id>`,
`TARGET=<service id>` and one per key (`replyTimeoutSeconds=20`), on the existing control-command
wire: no IDL field, no QoS, no machine row (applied before dispatch, as pause and resume).

**At the master** (`applyPatchCommand()`, the service thread: the idle loop, the head of each
pricing round, the pause loop): THE TOKEN GATE -- the campaign the command's correlation names must
be the one the master serves, a root inside its solve, a mid whose campaign was not abandoned; else
`reply.foreign_submission ... kind=patch; between_campaigns=<0|1>`, one record, nothing applied,
and the same record to the client (exit 9). Then THE TABLE: the keys this master reads for the
target -- a child's `replyTimeoutSeconds`; the derived mirror's follow
(`childTimeLimitSeconds`) when the child's own time limit is patched and it declares no reply
limit; its own `readinessSeconds`, and a mid's `innerIterationBound` and `innerTimeLimitSeconds` --
held per (target, key) for that campaign's token. THE RELAY: the target's own keys go to the target
alone through `pfRelayToSubtree()` (cmd_PATCH with its options), the master waiting, at most 5 s as
for a resume, for the target's ordinary acknowledgment under the relay's correlation
(`state.subproblem_patched` from a leaf, `state.rmp_patched` from a mid). THE RECORD:
`state.rmp_patched` `phase=patch; targets=<id>; keys=<k=v,...>; applied=<k=v,...|->;
relayed=<id|->; acked=<n>; waited_ms=<n>; applies_from=next_wait; correlation_id=<id>` (and
`; unread=<k=v,...>` at the end for a key nothing there reads), `PF_CONTROL: RMP <id> patched
...`, published to the application, which acknowledges on it (exit 0) and prints it. Since notify1
(19.B26; patch1 Q11) a record that ends `; unread=` is not an acknowledgment: the client counts that
target answered with a structured failure and exits 9, the record printed (`pf_PatchRecordUnread()`,
`pf_ReplyDeadline.h`). A patch pauses nothing; the lifecycle status is unchanged.

**What applies when (D14 c).** Every reader takes the module's stamps THROUGH the table where its
wait or solve begins (`pf_PatchedLimitAttributes()`): the price collect, farm and rider waits once
per round (`pfReplyLimitOf()`), the Benders response wait, the readiness wait, a mid's inner bound
and inner time cap at each inner campaign, a leaf's engine at each pricing and resource solve. A
wait in progress keeps the deadline it started with; an expired one is not revived; a root drains
commands only at a round's head, so a patch that arrives during a campaign's LAST round reaches it
after the campaign and is refused (`between_campaigns=1`). The source word is `patch`, on the
records that print one, only where a patch applied; the window still bounds a patched wait.

**The token scope (D14 d).** A patch belongs to the campaign its correlation names: no
constellation-side store, no revision bump, no snapshot rewrite; the next campaign starts from the
definition (a `start` rerun of the SAME campaign token keeps it). `pf_App --update` is how a limit
is made permanent.

Measured (patch1; the three lanes are test_suite.md's last section): during the root's
hold of pf003m's campaign 2, `line_m`'s reply limit 20 -- `state.rmp_patched ...
targets=1048; keys=replyTimeoutSeconds=20; applied=replyTimeoutSeconds=20;
relayed=-; acked=0; waited_ms=0; applies_from=next_wait`, campaign 2's waits after
the resume `bound_seconds=20 ... limit_seconds=20; limit_source=patch`, campaign 3
on the knob, both `optimal 5.0`; on limits-engine's highs document a reply limit 1
issued inside round 2's wait (which kept its derived 14 s and completed on the
leaf's 2 s answer), round 3's wait `limit_seconds=1; limit_source=patch`,
`transport.timeout ... timeout_seconds=1; limit_source=patch`, the block priced
locally, `optimal 1.0`; a template patch of the leaf's engine limit 2 -> 1,
`relayed=20048; acked=1; waited_ms=100`, the solve in flight 2000 ms
(`limit_source=binding`), the next 1001 ms (`limit_seconds=1;
limit_source=patch`), the root's next wait 13 where it was 14 (derived), feasible.
On the keyless control (two rounds) a patch issued during round 2 reached the root
only after the campaign: `reply.foreign_submission ... kind=patch;
between_campaigns=1`, client exit 9; the 22.8 s wait it arrived during completed
on its own deadline.

## 2. Pause is a FLAG, not a state (ruling D10)

**The rule.** Pause does not add a solver state. It is a boolean on the manager,
read at exactly one place per service, with the machine untouched underneath.

**Why.** `tests/fixtures/pf_solver_state_transitions.csv` is the frozen record of
the original state diagrams. Adding `st_PAUSED` means either editing that record
-- frozen for this pass -- or running a machine that no longer matches it.
Neither is necessary, because what pause has to change is not what state a
service is *in* but whether it *answers*:

- **Subproblem**: whether an arriving `REDUCED_COSTS` request is solved.
- **Master**: whether another pricing round is *started*.

Both are single questions at single call sites. A state would have bought
nothing and cost the fixture its authority.

**Consequence for dispatch.** `cmd_PAUSE`/`cmd_RESUME` are handled *before*
machine dispatch and never reach `dispatchCommand()`. If they did, the frozen
table would reject them and emit `state.command_rejected` -- which the
generalized lane asserts is absent across every `sub*.out`/`sub*.err`. The flag
path is what keeps that assertion true.

**Roadmap.** The one CSV revision considered and rejected for this pass is a
`st_PAUSED` state with `cmd_PAUSE`/`cmd_RESUME` rows on both machines and
`halt`/`stop` rows out of it. It becomes worth doing only when a pause must
*survive a restart*, or be *reported as a state* to something that reads the
machine rather than the flag. Until then it is more fixture churn than
behavior. Recorded so the decision is not re-litigated from scratch.

---

## 3. Where each side checks the flag

### 3.1 Subproblem -- at the head of the request

`pf_SubprobService_Solver_Manager::onReducedCostsEvent()`, before anything is
stored or dispatched:

```
paused -> publish PF_SERVICE_STATUS { category=State,
                                      code=state.subproblem_paused,
                                      scope="subproblem:<id>",
                                      correlationId=<campaign> }
       -> return without solving
```

**The answer is a status record, not silence.** Silence already means something
on this channel: it is what a dead peer produces. A paused subproblem that went
quiet would burn a full reply deadline and then be reported as
`transport.timeout` -- a fabricated cause. Answering immediately with the true
code is what lets the parent's policy resolve against `Paused`.

The reduced-cost snapshot is deliberately **not** stored while paused. Storing it
would leave a stale vector for a later resume to solve against, at an iteration
the master has long since passed.

**Correlation.** A subproblem module carries no `CID`: `pf_ProblemGraph_Builder`
gives `RT`/`CID` to master roles only. The pause COMMAND's acknowledgment carries
the command's own id, which travels *on the control command* and is remembered
(`m_LastCorrelationId`). The record that ANSWERS a pricing request carries the
correlation of the request it answers (pause1, P-2 a; ident2 Q4): the master's
campaign id the answered sample carried, kept by the price listener when it
accepted the sample -- the leaf's solver-failure record's stamp -- never the
command id it remembers, which names the campaign the pause ADDRESSED. The leaf
names it at the END of its narration: `PF_CONTROL: subproblem <id> is paused;
answering the pricing request (iteration <n>) with state.subproblem_paused and
not solving. correlation_id=<the request's campaign id>`.

**A command's correlation lives with the command (results1, SY-009).** At a
MASTER, `m_LastCorrelationId` is the correlation of the control command being
applied -- `<campaign CID>.cmd-<commandId>`, set afresh by every command -- and
it is read by that command's acknowledgment only (`publishLifecycleStatus()`).
The campaign's own records -- the mid's relay, its substitution record, its
failure record, the stale-revision record -- carry the correlation of the module
in flight, this campaign's and every later one's. Until results1 any command to
a master (a pause, a resume, a `request_results`) left its id behind, and that
service's records for this and every later campaign were dropped by the
application as another campaign's: measured on pf003m (a pause and resume to
`line_m`, then C1 silent under the mid), campaign 2's `serviceErrors` lacked the
mid's four `solver.subproblem_substituted` records that campaign 1's carried;
they are there now. A LEAF stamps its remembered command id on its command
acknowledgments only; since pause1 a request-answering pause carries the answered
request's campaign (above), and s9.8 says what that means at the parent.
A patch (patch1, section 1.3) is acknowledged the same way: the master's
`state.rmp_patched` (or its refusal) carries the command's own correlation, whose
submission field is the campaign the patch is scoped to; a relayed patch carries
the relay's (the same id), and the leaf's `state.subproblem_patched` answers it.

### 3.2 Master -- at the round boundary

`pf_RmpService_Solver_Manager::awaitResumeAtRoundBoundary()`, called from
`pf_DecompApp::solveRelaxedAll()` immediately before `m_BatchRound++`:

```
drain the control channel
while paused and not stopping: sleep 20ms, drain again
```

That call site is the only instant at which "the in-flight round has completed
and the next has not started" is true -- the semantics the ruling asks for.

**Why it cannot live in the service main loop.** For the duration of a solve the
RMP main loop is inside `dipSolver()` and drains nothing. A pause visible only to
the main loop would take effect after the solve it was meant to pause had already
finished. Blocking the DIP solver thread is the intent: the solve state is held
in place and no round begins.

It adds no arithmetic and changes no pricing decision. On the un-paused path --
every existing lane -- it drains an empty queue and returns.

**A pause stops the campaign clock (window1, W-5; SY-014).** The hold is an
operator's and stays unbounded, but it is not the campaign's time: the loop
stops the master's campaign clock on entry and restarts it on release
(`pf_CampaignClock` in `pf_ReplyDeadline.h`), so every wait after a resume has
the budget the campaign had when it paused instead of the 1 s floor. On release
the master logs `state.reply_deadline` `phase=deadline; outcome=clock_resumed;
held_ms=<n>; paused_ms_total=<n>`, and its `state.rmp_paused` /
`state.rmp_resumed` (and a mid's `state.subproblem_paused` /
`state.subproblem_resumed`) records carry `paused_seconds=<campaign total in the
pause loop, the open hold included>` at the END of their detail. The resource
path's round-boundary hook is the same loop.

**A clock started under a pause starts stopped (update2b, B104).** A pause that
reaches a master outside its pause loop stops the clock it finds at its arrival
(the command pump). A campaign the master adopts while that pause still holds
starts a fresh clock, and that clock starts stopped, at its start; the resume
closes it as it closes the arrival's stop (`clock_resumed ... site=idle`, with
`held_ms` the part of the hold after the adoption). The shape is a mid whose
parent's release (`cmd_RELEASE`) and relayed pause land in one drain of its
command pump: the pause is applied first and the released module is adopted
after it. Before update2b that adoption started a running clock, the hold was
counted as the campaign's time, and the mid's first wait after the resume found
the window spent (`window_exhausted` at round 0, `waited_ms` the hold;
campaign 2 `error` exit 9, `solver.invalid_result` from the mid; 2 of 20 runs of
`pf_e2e_pf003m_pause_plant` at 0796df0, each with the pause noted before the
adoption, every passing run the other way round). Time queued before the
adoption is counted as before (waits1, W-4); a wait that expires in campaign
time still expires; nothing expired is revived (measured: a 5 s hold, leaf
10048 ignoring the mid's first price -- the mid's wait expires at
`elapsed_ms=47029`, 52 s after its adoption, and the campaign ends exit 9). In
B104's shape no wait was armed across the hold: the root holds before its next
round, so the mid's first wait begins after the resume. No master's wait spans
a hold at all (update2b Q6): a paused leaf answers a pending request paused at
once (`state.subproblem_paused`, s3.1), so the master's armed wait for it ends
on that answer, and W-5 reaches an armed wait through the leaf's answer rather
than by stopping a clock under a running wait.

**A pause addressed to a master pauses its subtree, and the resume likewise --
every clock in the subtree stops, the master relays the verb to its children
(ruling D11; pause1, B90).** When the loop holds, the master relays the pause to
every child it prices (the block map's services, snapshotted from the module as
the pricing path snapshots it; on the resource face the Benders children) as the
verb the child already takes: one `cmd_PAUSE` per child on `PF_COMMANDS`,
addressed to the child's service id, `CID` the correlation of the pause the
master holds (the operator's `<campaign CID>.cmd-<id>`), on the commands writer
the RMP service already owns (its registration's and heartbeat's; no new sample
type, no IDL field, no QoS). A leaf flags itself paused and answers its
requests paused (s3.1). A mid stops its own campaign clock at once and relays in
turn: a mid between two of its parent's requests is at its round boundary, so a
pause reaching it outside its loop takes hold at once -- its clock stops and it
relays to its children -- and a d3 subtree stops at every level; inside its loop,
the loop relays. Nobody waits for the pause acknowledgments. At the resume the
master resumes its children FIRST: it relays `cmd_RESUME` to the children it
paused and waits -- still paused, its clock still stopped, at most 5 s -- for
each one's ordinary acknowledgment (`state.subproblem_resumed` or
`state.rmp_resumed` under the relay's correlation, noted by the child-status
hook), because a command and the next request travel on two topics and a leaf
drains its commands only between two events; then it resumes itself and
acknowledges. A master does not wait on a child beyond its own pause loop.

THE CLOCKS BELOW A MASTER, and what holds each. The mid's campaign clock (W-2,
started at its module's adoption, or at the module wave's arrival under W-4)
stops when the relayed pause reaches it and restarts at the relayed resume. Its
readiness window, every reply deadline and every rider attempt are computed from
that clock's remaining budget (`waitBudget()`, `pf_BoundReplyDeadline`,
`pfRiderWait`) when they begin, so none begins with the held time spent; and a
paused master begins none (it is between rounds, and its parent sends it
nothing until it has resumed it). A leaf keeps no campaign clock. The
application's own `--wait` is the one clock the relay does not reach (the
operator's hold is inside it).

Records: the relaying master logs `state.rmp_paused` / `state.rmp_resumed` with
`phase=relay; verb=pause|resume; children=<ids>; sent=<n>; correlation_id=<id>;
acked=<n|->; waited_ms=<ms>` and prints `PF_CONTROL: RMP <id> relayed
pause|resume to <n> child(ren) [<ids>]` (a resume adds `; <n> acknowledged in
<ms> ms`); a master whose clock a pause stopped outside its loop logs, when it
resumes, `state.reply_deadline` `phase=deadline; outcome=clock_resumed;
held_ms=<n>; paused_ms_total=<n>; site=idle`. Measured on
`pf_e2e_pf003m_pause_plant` (the root held 55 s under a 60 s window): the mid's
relay 1 ms after the root's, the mid's `held_ms=55249` beside the root's
`55269`, both relayed resumes acknowledged in 100-120 ms, campaign 2 `optimal
5.0`. Before pause1 the mid's clock ran through the root's hold, its inner
campaign began at elapsed 55 132 ms past its 48 s and ended `window_exhausted`
naming its healthy leaf, and campaign 2 ended `error`, exit 9. A pause addressed
to a LEAF is unchanged.

The relay also carries a PATCH (patch1, section 1.3): `pfRelayToSubtree()` sends
`cmd_PATCH` with its options (`TARGET` and the target's own keys) to the target
ALONE -- a patch names its targets -- and waits, bounded as a resume's (5 s), for
that target's ordinary acknowledgment under the relay's correlation; its outcome
goes into the master's `state.rmp_patched` (`relayed=<id>; acked=<n>;
waited_ms=<ms>`) and the relay writes no record of its own. The pause and resume
paths, their records and their waits are unchanged.

### 3.3 A mid pauses on both faces

A mid is a master downward and a subproblem upward, so a paused mid publishes
both `state.rmp_paused` and `state.subproblem_paused`. The parent prices it as a
subproblem and its policy is keyed on subproblem scopes; hearing only the master
code would leave the parent waiting on a deadline.

---

## 4. `start` against a mid is refused (N2c ruling, carried)

`validateCommand` emits `command.start_on_mid` when `start` addresses a node
whose role is `Mid`.

A mid master carries no app-attached `cmd_SOLVE`. Its solve is **event-driven**:
the parent prices it, and each pricing request starts the inner campaign over its
own children. There is nothing for `start` to start -- the verb would publish a
`cmd_SOLVE` the mid's master half is not built to receive.

The check runs *after* the master-role rule, not instead of it: a mid does carry
a master-side role and would otherwise sail past. It carries its own code so an
operator learns the real reason rather than a role complaint untrue of this node.

Accept/reject units live in `pf_ProblemInput_Tests.cpp`: `start` at the root is
accepted, `start` at `mid_a` is rejected with the code asserted. Asking a mid for
RESULTS stays legal -- a mid named in `execution.results.returnScopes` does
publish an envelope, which is a different question from whether it can be
started.

---

## 5. The cause/policy matrix (rulings D5/D6)

**New causes, not new mechanisms.** `pf_NoSolutionCause` gains `Paused` and
`Stopped`. Both flow through `pf_ResolveNoSolution()` **unchanged** -- the same
function every other mechanism reaches.

|   | `substitute` (default) | `abort` | `retry:N` | `retry:N:then=abort` |
|---|---|---|---|---|
| `ReplyTimeout` | Substitute | Abort | Substitute | Abort |
| `WriteFailure` | Substitute | Abort | **Retry** | **Retry** |
| `ReportedFailure` | Substitute | Abort | Substitute | Abort |
| **`Paused`** | Substitute | Abort | Substitute | Abort |
| **`Stopped`** | Substitute | Abort | Substitute | Abort |

Asserted as a table in `tests/unit/pf_FailurePolicy_Tests.cpp`: **108 checks, up
from 85**. The completeness gate `causeCount * policyCount + causeCount *
retryVariants` now reads 5 causes, so a sixth cause cannot be added without rows.

**Retry never applies.** Re-publishing to a paused peer re-asks a question it has
already declined, and it will decline identically until the flag clears.
`retryAppliesTo()` was rewritten from a single equality into an exhaustive switch
so that adding a cause is a compile-time question rather than a silent
inheritance of `false`.

**Error codes.** `Paused` maps to `state.subproblem_paused` -- *not*
`transport.timeout`. A pause must never be reported as a transport fault; the
unit test pins both the positive and the negative. `Stopped` (notify2b) is
produced by a child's `state.subproblem_stopped` on the price face, and the
parent's own record of the outcome carries `state.command_rejected`, as the
table always had it; it is never retried and never re-included (nothing resumes
a stop).

---

## 6. The reversible skip

Memo B5 made a Substitute-resolved block skip the rest of the solve: one reply
timeout per solve instead of one per round, at the cost of foreclosing mid-solve
recovery. That trade is right for a dead peer and **wrong for a paused one** --
the operator who paused it is expected to resume it, and a skip that outlived the
pause would substitute a block whose real service is answering again.

So a `Paused`-cause skip is reversible:

```
SubproblemPaused  -> recordNoSolution(cause=Paused) -> policy -> Substitute
                  -> skip installed, roundSkipped = true
SubproblemResumed -> roundSkipped = false
                  -> reincludedAtRound = <round>
                  -> record KEPT
```

`pf_ResultsSubstitution` gains `reincludedAtRound` (default -1, emitted only when
>= 0, so no existing envelope changes bytes). Read it with the existing fields:

- `roundSkipped` -- is the block skipped **now**
- `roundsSkipped` -- how many rounds the gap lasted
- `reincludedAtRound` -- where the gap closed, or -1 if it never did

`blockIsSubstituted()` now returns the **live** `roundSkipped` flag rather than
"an entry exists", which is what separates the record from the skip. Only
`Paused` clears. `ReplyTimeout`, `WriteFailure`, `ReportedFailure` and `Stopped`
keep B5's one-way behavior -- nothing about them says the peer is coming back.

Implemented in `pf_RmpService_Solver_Manager::onChildLifecycleStatus()`.

---

## 7. The relay grammar

**Design (settled).** A mid republishes each child status with its own segment
prepended, recipient = its parent's collector, everything else verbatim:

```
child publishes:   scope = "subproblem:<C1>"
mid relays:        scope = "subproblem:<midSubId>/subproblem:<C1>"
```

Grammar: `overall | rmp | subproblem:<id>[/subproblem:<id>]*`, already what
`pf_ResultsServiceError.scope` documents (memo P7).

Loop guard: never relay a status whose scope already begins with this mid's own
segment.

Not relayed at all: `state.module_adopted` (SEAM-1c). A child's readiness record
answers its own master's wait, not the parent's; the parent waits for the mid's
own record (section 9.6).

**BUILT IN N3b.** It was blocked in N3a because the relay needs the mid to
*consume* child statuses and no RMP service had a `PF_SERVICE_STATUS` reader --
`pf_ServiceStatus_Reader` was instantiated in exactly two places, both
application-side, and the RMP had a writer only. `pf_Child_Status_Listener` /
`_Reader` is that reader; section 9.5 has the shape and the threading rules, and
it is what gives section 6's `onChildLifecycleStatus()` its production caller.

On the question N3a left open -- whether a mid's relay competes with the app's
direct subscription to the same broadcast -- it does not. The child broadcasts
with recipient 0 and stamps whichever correlation asked it to pause, which for a
control command is the COMMAND's correlation and not the campaign's; the
application demultiplexes on correlation, so it keeps the relayed copy (which
carries the campaign's) and ignores the direct one. The two are complementary,
not duplicates.

---

## 8. Delivery

`pf_Control_Commands_Listener` / `_Reader` -- one thin pair, linked into **both**
`pf_RmpService` and `pf_SubService`.

**On the naming.** The brief asked for `pf_RmpService_Commands_*` "mirroring the
Subprob pair". There is no Subprob pair to mirror:
`pf_SubprobService_Commands_Listener.cpp` and `_Reader.cpp` (removed by DEAD-1,
B30) had **no headers**, appeared in **no CMake target**, and were never compiled -- and
`App_Subprob_Service.cpp` creates its filtered `PF_COMMANDS` topic under the same
`// Future extension` comment `App_Rmp_Service.cpp` carries, with nothing reading
it. Neither service had a control channel. Both need one, because a command must
reach a paused leaf as well as a paused master, and the listener's only
service-specific state is the id it validates the recipient key against. One
class, named for what it does. The orphaned files were left untouched here (DEAD-1, B30, removed them).

**The shape.** `on_data_available()` validates the recipient key, copies the
payloads, enqueues under a mutex, and returns. Nothing solves, publishes or
touches a state machine on a DDS receive thread. Wrong-state arrivals are not the
listener's problem: the existing `queueHandlers`/deferral rules and the frozen
table own them.

**Drain points.** Subproblem: top of the event loop, *before* the event wait, so
a pause that arrives while a `REDUCED_COSTS` event is already queued is seen
before that event is dequeued. RMP: the idle wait, and the pricing round boundary
during a solve.

**The RMP's module handoff is a queue owned by main (seams2, S-2; SY-010).** The
RMP_MODULE listener pushes every module it builds onto `pf_Utilize_Rmp`'s queue
(`pf_SampleHandoffQueue`, `pf_SampleHandoffQueue.h`, the front door's queue moved
to its own header) and returns; the service main takes them oldest first, one per
turn of its loop, where it collected the old single slot, and manages each as it
managed one. Until seams2 the slot was a plain pointer and a flag: a module
arriving while the previous one waited made the listener spin the RMP's ONE
inbound DDS thread up to 60 s -- every matched peer went not alive at the 15 s
lease and no `SUBPROB_SOLUTION`, status or command sample reached the service --
and then discarded it (the burst lane's RED: campaign 4 exit 3). The queue is
bounded at 16 waiting modules: one past the bound is refused by name
(`state.invalid`, `phase=handoff; outcome=module_refused; ...; queued=<n>;
bound=16`) and freed, never dropped silently; a module that waits behind another
says so on stdout (`PF_RMP_MODULE_QUEUED ... depth=<n> bound=16`). The lane
`pf_e2e_pf003m_module_burst` holds the mid 60 s while two more submissions arrive.

**Admission: one campaign at a time, none lost (admit1, 19.B20; B97, D12).** A
constellation runs ONE campaign at a time. At the ROOT the queue above is the
admission: main takes the oldest module and `manage()` runs its campaign to its
envelope (or its terminal) before main takes the next, so the order of arrival
at the root is the order of service, and a queued module is never adopted while
another campaign is between its adoption and its envelope. What admit1 adds is
what the root SAYS, to the submitting application, correlated by its CID (a
root's submission: no `pf.mid.is_subprob`, `cmd_SETUP`, no update's attribute,
a CID):

| when | where | record (`PF_SERVICE_STATUS`, scope `overall`) | root's stdout |
|---|---|---|---|
| the module must wait (a campaign runs, or others wait ahead of it) | the admission observer, on the RMP listener's thread after the offer (`pf_Utilize_Rmp::setOnAdmission()` -> `onModuleAdmission()`) | `state.submission_queued`, category state, `correlation_id; submission; rmp_id; position; ahead; bound` | `PF_ADMISSION queued ... position=<n> ahead=<n>` |
| its campaign starts | `manage()`, service thread (`beginRootAdmission()`) | `state.submission_started`, category state, `correlation_id; submission; rmp_id; waited_ms; queued` | `PF_ADMISSION started ... waited_ms=<n> queued=<0|1>` |
| the queue already holds 16 | the admission observer, after the listener refused it (its `outcome=module_refused` line stays) | `state.submission_refused`, category VALIDATION -- the NACK (seams2 Q3): `correlation_id; submission; rmp_id; recipient; queued; bound` | `PF_ADMISSION refused ... queued=16 bound=16` |

`position` is the module's place among the waiting ones (its depth after the
offer); `ahead` is the campaigns that run before it, the running one counted.
Each time a campaign starts, every submission still waiting is told again
(admit2, admit1 Q3): the same record, by the same writer, after the started
record, with the place it now holds -- one closer -- and the same
`PF_ADMISSION queued` line; at most one each time. One mutex covers the root's
book. Since notify2 (B117) the service thread makes no DDS write under it: it
marks the submission started and writes its lines and log records there, and
publishes the started record, the queued records it tells again and the
release after releasing it, in that order (before, it held the book across those
writes while the module listener's DDS thread, inside the writer's own locks,
waited for the book -- a lock-order cycle TSan named). The listener still
publishes a submission's queued record under the book, and the service thread
marks the submission started under it before its started record goes out, so an
application still never hears `queued` after `started`. A submission that is next starts at the main
loop's next turn (its idle poll is 2 ms) and prints only `started`. `pf_App`
prints both state records as they arrive -- its wait runs in one-second slices of
the SAME window to the same deadline -- and takes them out of `serviceErrors`
before anything reads it, so no results document, no serviceErrors block and no
exit code changes; the window itself is unchanged (an application sharing a
constellation sizes it for the queue; whether it should restart at `started` is
the owner's, admit1 Q4, measured by admit2). The
refusal is the rejection env1b built: the application exits 9 at once with the
code in `serviceErrors` (measured: 28 ms from the root's refusal to the
application's departure, where it used to wait out its 120 s window, exit 3).

EVERY OTHER NODE HOLDS (readiness_barrier.md s4.1; mid_node_runtime.md s4.11).
When the root STARTS a campaign it relays `cmd_RELEASE` naming it to each child
of it (`PF_ADMISSION release ... children=<ids> sent=<n>`; one
`state.subtree_released ... phase=admission` record): a leaf or a mid that holds
that campaign's module -- held because it arrived while the node served another
campaign -- adopts it then, a mid relaying the release to its own children as it
adopts; a leaf also takes the first request under the held token as the
boundary, should the request outrun the release. Measured on the burst lane
(seams2's R2, now `optimal 5.0` four times): before admit1 campaigns 2 to 4 exit
9 with one `pricing.foreign_submission` on the mid and on each leaf; after,
every campaign served in submission order, each application holding its queued
record (`position=1 ahead=1`, `position=2 ahead=2`, and since admit2 the
fourth `position=1 ahead=1` again when the third starts) and its started
record. A RESOURCE LEAF HOLDS since admit3 (19.B40; B115): a resource request
carries no submission token and the root module's id is the same in every
submission of a definition, so the release is its only boundary -- it holds
another submission's module of the revision it serves from its first adoption
on, publishes nothing for it, and adopts it at its parent's release, its
readiness record going out then (readiness_barrier.md). A Benders burst
(`pf_e2e_pf004b_burst`) is served whole, four campaigns `optimal 40.0` where
admit2 measured the fourth lost (`transport.children_not_ready`, exit 9), and
the mixed burst (`pf_e2e_pf004b_burst_mixed`: the twin queued behind campaign
2) ends 40, 40, 42, 42, where on a9d118a campaign 2 ended `optimal 42.0`, the
twin's objective. Since admit4 (19.B41; B116 CLOSED) a resource leaf holds
another submission's module of a LATER revision too, unless an update carries
it (the OverallProblem service stamps `pf.update.republished_children` on every
leaf module it publishes for an update, which is adopted on arrival as before):
the later burst (`pf_e2e_pf004b_burst_later`: the twin at revision 2 queued
behind campaign 2) ends 40, 40, 42, 42, where on 3d87da2 campaign 2 ended
`optimal 42.0`. Since admit6 (19.B44; B125 CLOSED) the holds hold a submission
of ANOTHER problem id too, whatever its revision (both `pf.problem_id`s present
and different; never an update's module): before it, another problem's
submission at a LOWER revision was not held and -- the gates comparing within
one id since admit5 -- was adopted on arrival inside the campaign the leaf
served (measured: problem A at revision 2 answered `optimal 40.0` from problem
B's models at exit 0 where its own optimum is 42.0); now each robot prints its
`PF_ADMISSION held` line for it, adopts it at its release, and each campaign
answers at its own objective (42.0, then B's 40.0). An UPDATE into a held
Benders campaign was adopted by a resource leaf on arrival, and the held
campaign answered from the updated model at exit 0 (measured by admit5 on
de71798 and by admit6 on 509b6cb: campaign 2 `optimal 42.0` where its
definition gives 40.0); admit5's deferral keyed on the served token was taken
back (a resource leaf's served token is never cleared). THE REFUSAL (admit6,
19.B44; B124 CLOSED as far as the observable keys reach; the owner's choice of
2026-10-09): where the constellation can SEE it is busy, an update's module
(the mark) is REFUSED, not adopted -- at a resource LEAF that holds modules of
submissions queued behind the campaign it serves, and at a resource ROOT that
was offered the update's master module while a submission waited in its
admission book (noted at the offer, read at the module's turn: every campaign
queued ahead of it has ended by then) -- with one line, `PF_UPDATE refused
service=<id> revision=<n> reason=queued_submissions`, and the readiness record
`outcome=module_refused`; the module is freed, nothing is published, the served
token is untaken. The updater waits only for the OverallProblem service's
`update.distributed`, so it still exits 0; the operator applies the update again
after the campaigns. Measured (`pf_e2e_pf004b_update_during_burst`): the root
and robot A refuse it, no service adopts revision 2, campaigns 1 to 3 answer
40.0; an update at an idle constellation is adopted on arrival as before
(`pf_e2e_pf004b_update`). A resource leaf with nothing queued cannot tell a
running campaign from an ended one (a campaign's end reaches no resource leaf),
so it refuses a selective update of its module while it holds an adopted
campaign its parent has not ended with `cmd_ABANDON` (`PF_UPDATE refused ...
reason=resource_campaign_not_ended`; benders_binding.md s6.1); a full
submission, or an update after an explicit abandon, is adopted. A campaign-end
signal to resource leaves (the wire, after 19.D5) would let an update follow a
normal end. Since admit3 the ROOT ITSELF notes the arrival of a submission it
queues (`noteCampaignArrival()` where the submission is told it waits), so W-4
dates a queued campaign at its arrival whatever its children publish before
its release. The
lane `pf_e2e_pf003m_module_refused` sends seventeen during the hold: sixteen are
served in order and the seventeenth is refused (exit 9 at once).

**One pricing path (seams2, S-1; D9, SY-013).** The serial pricing path that
`PF_BATCH_PRICING=0` selected is deleted, with its single reply mailbox
(`pf_Utilize_SubprobSolution`): it drove the state machine and wrote main-owned
module state from the `SUBPROB_SOLUTION` listener thread. Every pricing round is
the batch hook's (`pf_DecompApp::solveRelaxedAll()`); a reply outside a round is
rejected on the listener with the record the batch path always printed for it
(`transport.stale_reply`, `reason=no outstanding request`), and nothing on a DDS
thread dispatches the machine. The RMP service refuses the knob by name at
startup: `PF_BATCH_PRICING=0` ends the service, before any DDS entity, with a
fatal `configuration.invalid` (`variable=PF_BATCH_PRICING; value=0`) saying the
serial path was removed; any other value is one warning that the variable is gone
and ignored.

---

## 9. The application path (N3b)

### 9.1 The topology snapshot

`<out>.topology.json`, a `pf.runtime_topology.v1` document, is the artifact that
makes a node ID addressable. It is written by `pf_App --problem` and by nothing
else (ruling D11, single writer), and it is written **twice**:

| Revision | When | `runState` |
|---|---|---|
| initial | immediately after the OverallProblem is published | `setup` for every placed node, `unknown` otherwise |
| final | at completion, or at the results timeout | observed: `paused`, `failed`, `idle`; `unknown` where nothing was heard |

The initial revision is the load-bearing one, and the reason is definitional: a
snapshot written only at completion can address only a constellation that has
already stopped, which is a post-mortem rather than a control plane. Everything
the artifact needs is known the moment the problem is on the wire.

Two fields were added to the summary type, both emitted only when non-empty so
that a summary written before they existed serializes to exactly the bytes it
did before:

* `problem` -- the canonical problem document, **embedded**. A command is
  validated against this and never against a definition file: the file may have
  been edited since the submission, or may not exist on the machine issuing the
  command. The bytes travel with the summary or the guarantee is not one.
* `correlationId` -- the campaign the snapshot was taken of. A
  `request_results` answer carries the CAMPAIGN's correlation, not the control
  command's, so an invocation that did not know this string could publish the
  request and then fail to recognize the reply it caused. Since ident1 it is
  also what an update and a command ADDRESS: both read it from here and never
  recompute it (s9.8).

`placementServiceIds` is the EFFECTIVE placement: the registry's answer where
there was a query, and the definition's explicit ids otherwise. Neither source
alone is sufficient -- `resolveQueries()` clears the resolved map and refills it
with query answers only, so a fully explicit definition (pf003m is one) leaves
it empty.

Re-parsing the embedded document is done with `resolveExternalResources = false`,
and `parseModels()` now skips CONTENT validation for a source that was
deliberately not resolved. Reporting `model.empty` there would make "I am reading
this document for its topology" indistinguishable from "this model is blank" --
the same deferral `pf_ProblemTextSource::sha256` already documents for the byte
check.

### 9.2 The invocation and its exit vocabulary

    pf_App --command <cmd.json> --against <topology.json> [--wait <sec>] [--out <file>]

Flow: read the snapshot -> re-parse the embedded definition -> `validateCommand`
(including `command.start_on_mid`) -> `expandTargets`, honoring
`applyToChildren` -> resolve node IDs to service IDs through the snapshot ->
publish one recipient-keyed `PF_COMMANDS` per target -> collect acknowledging
`PF_SERVICE_STATUS` records until `--wait` expires.

The submission codes are REUSED rather than given a second vocabulary, so a
script branching on `pf_App`'s exit status need not know which mode produced it:

| Exit | Meaning |
|---|---|
| 0 | every target acknowledged, or the verb has no acknowledgment and the publish succeeded |
| 3 | acknowledgment timeout: it went out, nobody answered |
| 4 | invalid command, invalid against the topology, or a node with no resolved placement. **Nothing is published** -- this is decided before a DDS participant exists. A block priced in its master's process has no service of its own: `all` and `applyToChildren` pass over it (the command reaches it with its master, and a `PF_COMMAND:` line says so), and a command that NAMES it is refused |
| 6 | transport error; since results1 also `command.no_match`: the return readers were never matched with the placed services within `--wait`, so nothing was published (s9.3) |
| 9 | a target answered with a structured failure instead of an acknowledgment |
| 14 | done, and an output file that records it could not be written: here the results document a `request_results` answer was to be appended to; on a submission its results document or its snapshot, on an update its snapshot or its definition. In place of 0 only; the last line on stderr names each file: `ERROR: not written: '<file>'[, '<file>']; exit 14` |

**The submission side of the same vocabulary, as of env1 (19.B15).** A `--problem`
run whose Register request could not be WRITTEN exits **6** (transport,
RV-006), and so does a request written and never answered (exit 6 as well); and
a count shortfall keeps 8 (`pf_RegisterQueryExitCode()`, `pf_Utilize.cpp`).
Exit **10** also covers the pricing-call ceiling
(`pf_Rmp_Module.h`: 10000 calls unless a master binding's `solver.limits.pricingCallCeiling` names another): a root that reaches it publishes
`iteration_limit` with `solver.pricing_ceiling: ceiling=<max>; iteration=<count>`
in the envelope's diagnostics and `proofStatus` `unproven` -- it used to publish
nothing (its terminal event was refused at `st_NONE`) and exit 3 after the
window; a mid that reaches it fails its parent's request with
`mid.pricing_ceiling` through its one failure record. Exit **7** covers an
engine-proved unbounded pricing block, `solver.block_unbounded`, until BND-D
carries rays.

**As of env1b (19.B15b).** Exit **9** covers every SETUP REFUSAL, at any
depth: a master that cannot set up its model publishes the first named cause
as a correlated `validation` status at its own scope; at a root that is the
NACK (exit 9 in seconds, no envelope, `proofStatus: none`); a mid's refusal
ends its parent's campaign before its first result and is re-published at the
parent's scope with `origin=<the mid's scope>`, up to `overall` (B92;
docs/authoring/codes.md, "Setup refusals"). Since eng1b (19.B19b, F-3) a
LEAF's setup failure is one too: the leaf publishes its first named cause at
`subproblem:<id>`, uncorrelated (a subproblem module carries no CID) and naming
its module's submission token at the end of its detail (`submission=<token>`),
with a `PF_SETUP_REFUSED` stdout record; its parent matches it by that token and
re-publishes it at its own scope, and a parent already pricing when the refusal
reaches it (a mid's relay heard after the root's readiness) publishes it at its
terminal (`phase=terminal`). Before eng1b the leaf published nothing and its
parent's readiness window named it, `transport.children_not_ready`, after 60 s.
An UNANSWERED Register request (`transport.timeout`) exits **6** like the write
failure: 5 is no longer the Register request's code
(`pf_RegisterQueryExitCode()`, RV-006).

**As of notify1 (19.B26; cap1-R5).** THE APPLICATION'S OWN EXPIRIES ARE CODED
RECORDS, each AFTER the plain line it explains (which keeps its text), every exit
as before. The results window: `client.results_timeout` (`correlation_id;
window_seconds; window_source=argument|document; waited_ms; submission=queued|
started|unknown; heard=<scopes>; records; envelopes`, `; position=<n>` after a
queued submission) on stderr and as the results document's one `serviceErrors[]`
entry of scope `client` (origin the application's own id), exit **3**,
`final: false`, `proofStatus: none`; `heard` is what the collector took for the
campaign (`pf_Results_HeardList()`), so "nothing answered" and "the root ran out
of window" read apart. The Register's reply: `transport.timeout` ends `;
phase=registry_reply; waited_ms=<measured>`, exit **6**. A participant that cannot
be created (no InfoRepo: `transport.initialization_failed`) is exit **6** on every
path, the submission and `--command` as the update already was -- until notify1
the first two dereferenced it and died on SIGSEGV, exit 139 (B101). What still has
no code or exit of its own -- the liveness exclusion (exit 8), a halt, a completed
campaign that substituted a block (exit 0) -- is notify1b's (19.B37).

**As of notify1b (19.B37; D14 e, B109, cap1 E24).** The exit says what happened.
`optimal` with a block in the root envelope's `substitutedBlocks` (or
`substitutionsTruncated` above 0) -- every cause, `paused` included -- exits
**11** (`exit_CompletedDegraded`) in place of 0, and `client.completed_degraded`
follows the console's account on stderr for every completed status but `error`
and `halted` (`feasible` keeps 10 and prints it too); the document is unchanged
(its provenance keeps the substitution). Since notify2 (19.B38, NT-2) a block a
mid priced in place of one of its own children counts too: the mid names it on
its answer to its parent (the `SUBSTITUTED` option of its `cmd_UTILIZE`), the
root lists it in its envelope's `substitutedBlocks` -- the root's block of that
mid, the child's service id, `firstRound` -1 -- and `pricing` reads `mixed`, so
the campaign exits 11 (measured on V10 and its two completing variants; until
notify2 it stayed 0 and the mid's `solver.subproblem_substituted` reached only the
top-level `serviceErrors[]`, where it still stands).
A `stop` (`cmd_HALT`) that reaches a ROOT inside its campaign -- price or
resource -- ends that campaign at its next round head with ONE final `halted`
envelope (no objective, `proofStatus` `none`, its diagnostics naming the stop
and the round): the price root stops at the round's refused event, through
`dipSolver()`'s named stop; the resource root through
`pf_BendersMaster::requestStop()`, read at its loop's round boundary.
`halted` exits **12** (`exit_Halted`; it took 3, beside a lost envelope, and no
live path produced it). A HALT that finds no campaign in flight publishes
nothing, as before. A STOP BELOW THE ROOT ANSWERS (notify2b, 19.B42; the
owner's meaning of 2026-10-07): a leaf a stop reaches while it serves a campaign
says so once (`PF_CONTROL: subproblem <id> stopped by command; answering
requests with state.subproblem_stopped and not solving.`), acknowledges with
`state.subproblem_stopped` at iteration 0, and answers every later request of
that campaign with that code at the request's iteration, solving nothing; a mid
does the same on both faces (`state.rmp_stopped` and `state.subproblem_stopped`,
`PF_CONTROL: RMP <id> stopped by command; ...`). The stop is not relayed, and
it stops the CAMPAIGN, never the service: the next submission's adoption clears
it. On the PRICE face the parent parks the record as a no-solution outcome with
the cause `stopped` and applies THAT CHILD's policy: under `substitute` the
campaign completes without the node -- exit **11**, its block listed with the
cause `stopped`, `pricing` `mixed` (measured: C1 below the mid, about 0.2 s
after the root's resume where the frozen tree waited 479 s and ended exit 9);
under `abort` it ends `halted` -- exit **12**, the envelope's `serviceErrors`
empty (an operator's stop is not a failure), its diagnostics naming the stopped
service, the block and the round (a mid whose inner campaign a stop below it
ended under `abort` carries `termination=stopped` on its one failure record, so
its parent ends halted too). A stopped MID is a mid child, which is never
substituted (B51): a stop at a mid ends the campaign `halted`, exit 12. Any
other abort in the same resolution keeps today's `error`. THE RESOURCE FACE
(admit5, 19.B43; B123 CLOSED): a stopped robot's `state.subproblem_stopped`
retires its response slot with a cause of its own, `ChildStopped` (process-local;
not `Stopped`, which is the master's OWN stop flag), on arrival, and the
collector resolves it AT ONCE under the cause `stopped` with one line,
`PF_RESOURCE_REPORTED_STOP: subproblem service <id> was stopped by command and
did not answer round <n> (child_reported_state) after <ms> ms.`; a resource
child's policy is always `abort` (substitute is forced to abort at setup: no
local surrogate for a cut), and an abort whose every aborting outcome is a stop
ends the campaign `halted`, exit **12**, at the ROOT -- the envelope's
`serviceErrors` empty, its diagnostics `halted: a stop (cmd_HALT) ended
subproblem service <id> at resource round <n>; ...` -- as the price face does.
Measured: the frozen tree waited its deadline (269 s) and resolved the robot
under the cause word `paused`, exit 9; now 0 ms, halted, exit 12, the queued
campaign then served (`pf_e2e_pf004b_stop_robot`). The collector reads a slot
the child already decided as stopped before it drains the children's records,
since the drain would retire a sibling's live slot from that sibling's queued
pause acknowledgment (B126). Since admit6 (19.B44; B126 CLOSED) the drain's
resource pause arm retires NOTHING for an iteration-0 acknowledgment of a pause
this master relayed and has since resumed (the relay's correlation, a child it
reached, the relay no longer standing): measured, a burst's queued pause
acknowledgment no longer resolves robot B `paused` (`PF_RESOURCE_REPORTED_PAUSE
... after 0 ms`) in a round robot B was answering; the acknowledgment of a
pause not yet resumed, or of one addressed to the child itself, meets the arm as
before. A STOP DURING A PAUSE ENDS THE PAUSED CAMPAIGN AT ONCE (notify1b
Q11; notify2b): the root's pause loop exits for the armed halt, releases the
children it paused first (the relayed resume and its acknowledgments), closes
the clock and clears its pause, prints no `released from pause` line, and the
round head it stands on ends the campaign halted -- measured 0.1 s from the stop
to the envelope, where the frozen tree waited for the operator's resume (20 s).
The hold ends the same way wherever the campaign it holds has ended
(`pf_PauseHoldEnds`): at a MID for a stop of the campaign it serves -- the mid
marks the campaign stopped, answers stopped, and is not left held until a
resume that will not come -- and at any master when its parent ABANDONS the
campaign. A stopped mid answers stopped on BOTH its upward faces: a price
request and an ALLOCATION of the stopped campaign are each answered
`state.subproblem_stopped` at their own iteration and not solved
(`answerStoppedMidRequest`).
An update whose interrupt halts the masters inside a paused campaign ends it
the same way (M1, 19.B38's item (4)): at 5d92d98 halted, exit 12, the update
delivered, at the operator's resume, 30 s later; on this tree halted at once,
the envelope written before the update command returned, and the next
submission served at the committed revision (one run each).
The halted envelope's diagnostics give one
account (hygiene1, notify1b Q12): the price root's names the round at whose
head the campaign ended as the envelope counts it and the rounds completed
(`at the head of pricing round 3 (2 rounds completed)`), the resource root's
the boundary of round `rounds + 1`; both carry the campaign clock's elapsed
time as `wallSeconds`. The count in parentheses is meant as the rounds
completed, and on a root over several coordinators it is the count of price
publications instead: a campaign of 16 coordinators stopped after 9
rounds read `pricing round 10 (176 rounds completed)`, where 176 is 16
coordinators times 11 (measured on the release commit; a [known
issue](https://stanmanwplan.github.io/PlasticFog/known-issues/#the-halted-answers-count-of-rounds)). The shortfall's report is followed by
`client.services_unavailable` (exit 8), whose `liveness_excluded` is the
Register's own count. THE REGISTER'S QUERY: a structured query that falls short
of its count also reads, for its type, the registered and available rows whose
heartbeat is older than the liveness window -- the rows the freshness predicate
left out, as it always did -- writes ONE `registry.liveness_excluded` on its own
stream (requester, request id, type, requested, granted, the ids, the window,
the oldest age) and appends `LX=<type>=<n>` to its `cmd_UTILIZE` reply AFTER
every existing option (`N`, `S`, `REQ`), only where a service was left out; the
client sums the option (absent: 0). No IDL change; whom it leaves out does not
change.
A query that names its services (`serviceIds`, `count` their number) is answered
from those services alone, its stale rows read the same way: a submission asks
so, in the same request, for every service its document places by id -- an
explicit placement, a deployment's members among them -- so a placed service
that is not registered and live is missing exactly as a queried one is (exit 8,
`client.services_unavailable`, a stale one named `excluded=<id>@<host>:<age_ms>`),
and no other service of its type can take its place.

**As of recv1 (19.B21, B99).** A `--problem` run whose ROUND TRIP is never
matched exits **6** with `transport.no_match`, nothing published: the submit
path now waits, before it publishes, for its results and status readers to be
matched with the masters the placement names (s9.3), bounded by the match wait
`publish()` always had (60 s) or the results window if shorter. The code is the
update's (update1), its detail the same shape plus the counts.

**As of eng1b (19.B19b, B94).** The answer-bearing statuses and their exits, the
`feasible` row now including `best_effort`'s settled-unproven terminal:

| Status | Exit | `proofStatus` | Meaning |
|---|---|---|---|
| `optimal`, no unproven node, no named contract | 0 | `proven` | the accepted final answer has the strict proof word |
| `optimal`, no unproven node, named contract | 0 | `proven_under_contract` | the accepted final answer names `contract=app<tol>` or `contract=shipped_models`; a contract does not by itself change the successful exit |
| `feasible` | 10 | `unproven` | a checked incumbent without an optimality proof; read any bound and gap by their own presence markers and validity conditions |
| `time_limit`, `iteration_limit` | 10 | `unproven` | a limit ended the search; the final fields state the point and bound actually retained |
| `feasible`, a stand-in actually priced a block | 10 | `unproven` | the answer is for the model containing that stand-in; the bound, if any, is only one the correctness contract allows to survive |
| `optimal`, a block substituted that no stand-in priced | 11 | as the first two rows | completed degraded: the root envelope lists a block its master took over from its own service (`substitutedBlocks`), and no stand-in priced it, so the answer does not rest on one; `client.completed_degraded` names the blocks |
| `halted` | 12 | `none` | a command stopped the campaign at its root |

These rows describe accepted final root answers. An `optimal` envelope with
an unproven node has document `proofStatus=unproven`; the first two rows do
not apply to that proof classification. Running and non-root records are
not final root conclusions, and a separate refusal or transport failure
must be read from the document as well. A node's own `proved` is not the
document's `proven` (docs/configuration/correctness_contract.md, section 1).

A policy-free block's unproven claim still ends the run
`solver.terminal_claim_unsettled`, exit 9, beside a `best_effort` block or not.

**The update, as of update1 (19.B16; D8, D7).** `pf_App --update` succeeds
only on DELIVERY: exit **0** means the OVERALL_PROBLEM writer matched a reader
within the submission's own match wait, the write was acknowledged, and the
selected OverallProblem service answered the update under the update's own
correlation (`<campaign id>.upd-<token>`) with `update.distributed` -- and only
then is the revision-N+1 snapshot written. Exit **6** is an undelivered update:
`transport.no_match` (no reader within the match wait; the selected service is
named), `transport.acknowledgment_failed`, or `transport.timeout` (no answer
within `--wait`). Exit **9** is a NACKed update: the service's code under the
client's `serviceErrors`. On every failure nothing is written and the snapshot
keeps its revision. THE REVISION GATE COMPARES WITHIN ONE PROBLEM ID (admit5,
19.B43; B120 CLOSED): each manager keeps the `pf.problem_id` of the module whose
revision it holds, and its three rules (lower rejected as data, higher deferred
while solving, higher adopted while idle) apply only where the arriving module's
id and the held one are both present and equal; a module of another problem id
(or with none) takes the path a revision of 0 takes -- no comparison -- and its
adoption stores both. So a constellation that served problem A at revision 2
serves problem B's first submission (committed revision 1): measured, exit 0,
`optimal 40.0`, where de71798 rejected it stale at the root and both robots and
the application ended at its window, exit 3; within one id nothing moved (A at
revision 1 after A at 2 is still rejected, with the same lines). The update's rules run BEFORE any DDS entity exists, and
`--update ... --dry-run [--deep]` runs them alone -- no participant, no
InfoRepo, 0 or 4 (docs/design/spot_updates_runtime.md s1.3, s1.4). A selective
update keeps the unrepublished siblings ready at the republished master
(readiness_barrier.md s4); `start` after a selective update is NOT a supported
substitute for a full resubmission -- full resubmission of the definition the
update wrote is the contract (D7).

**An execution change, as of exec-update1 (19.B22; cap1-R4, G7 and G9).** The
republish set has a third rule beside the content walk-up and update1's
executor stamps: every master whose EXECUTION stamps -- the attributes under
`pf.execution.`, `pf.inner_` and `pf.results.` (`executionStampsOf()`,
`pf_RepublishSet.h`) -- differ from the previous revision's is in the set,
reason `execution_changed` (a record detail, not a code), unless an earlier
rule put it there under its own reason. Compared, not reasoned about: an update
whose only change is under `/execution` reaches exactly the nodes the builder
stamps it on -- `maxIterations` the ROOT (`pf.execution.max_iterations`),
`timeLimitSeconds` the ROOT and, since limits2b (19.B36; D14 f), every
Dantzig-Wolfe MID (`pf.execution.time_limit_seconds`: a mid's inner time cap
composes it), `innerSolvePolicy` and `innerIterationBound` every MID (`pf.inner_solve_policy`,
`pf.inner_iteration_bound`), `results.waitSeconds` every master
(`pf.results.waitSeconds`), `results.returnScopes` the masters it names
(`pf.results.return_scope`). A key stamped nowhere (`convergenceTolerance`, K39;
`results.return`, `output`, `variableFilter`, `interimProgress`, which the
client alone reads) changes no stamp: such an update names no module and is
refused as before (exit 4, nothing published, no snapshot), its stderr naming
each changed key -- `execution.<key> changed and is read by no node, so it is
not applied.` Until exec-update1 every execution-only update was refused so,
because `directlyAffectedNodes()` never read the change set's execution flag
and the stamp compare covered only the two policy mirrors. The republished
module is adopted exactly as every republished module is (the quiescent points,
the stale gate, the `/update/interrupt` rule, pause1's token hold): nothing in
the services changed.

**A limits change, as of limits1 (19.B23; cap1-R1, D14 b).** A fourth rule:
every master whose LIMITS stamps -- the attributes under `pf.limits.`
(`limitsStampsOf()`, `pf_RepublishSet.h`): a parent's per-child
`pf.limits.<id>.replyTimeoutSeconds`, a master's `pf.limits.readinessSeconds`, a
mid's `pf.limits.innerIterationBound`, each with its source -- differ from the
previous revision's is in the set, reason `limits_changed` (a detail, not a
code), unless an earlier rule put it there. And a node whose definition differs
from the previous revision's ONLY under `solver.limits` and
`resources.models.<m>.limits` (`nodeDefinitionWithoutLimits()`: its bindings,
their models and data, its boundaries, compared on canonical JSON with the
limits blocks removed) is not republished as `changed`: a limit is stamped on
the master that waits, never on the node's compile unit. Measured (R5,
`tests/fixtures/bh2/limits-reply/update_reply_4.json`, the child's 3 -> 4):
before the rule the dry run named the LEAF (`reason=changed`, count 1) and
spared the root, the one service that waits by the limit; after it, the root
alone, `reason=limits_changed`, `PF_REPUBLISH_DRY_COUNT 1`; an update restating
the declared value names no module (exit 4). D14 c holds: a running wait keeps
its bound; the adopted module's stamps bound the next wait.

THE WINDOW ON EVERY REPUBLISHED MASTER (G9). The update's build stamps the
committed document's `execution.results.waitSeconds` on every master it builds
(`updateResultsWindowOf()`), as the submission's build stamps its window, and the
previous revision's build takes the window by the same rule, so an unchanged
window changes no stamp and republishes nothing. Until exec-update1 the update's
build stamped none, and a master that adopted an update's module bounded its
next reply wait by the environment deadline alone (measured on pf003m: the mid,
inside a 60 s campaign, `window_seconds=none; ... bound_seconds=600`; now
`window_seconds=900; margin_seconds=180; ... bound_seconds=600`, the document's
900). Since update2 that mid -- adopting inside the campaign it serves --
keeps the campaign's clock and window (`window_seconds=60`, `origin=arrival`
after the adoption): window1's W-2 rule, which an update's own token had
defeated; the stamped window bounds a root from its adoption and a mid from its
next campaign. Since notify1 (19.B26; N-2 b, exec-update1 Q3) it is THE WINDOW
THE CAMPAIGN RAN ON: the snapshot records the window the submission stamped
(`resultsWaitSeconds`, `resultsWaitSource: argument|document`), and the update
stamps the snapshot's seconds where they came from `--wait`, the updated
document's own where they came from the document (so an update that changes
`execution.results.waitSeconds` applies it), and writes both into the snapshot it
writes. Since notify1b (19.B37; NB-1, notify1 Q3) an update whose definition
CHANGES `execution.results.waitSeconds` applies it whatever the snapshot's
source -- the masters it republishes carry the updated window and its snapshot
records `resultsWaitSource: document` -- and only an unchanged window keeps the
`--wait` the campaign ran on (measured: `update_window.json`, 900 -> 600, over
an `argument` snapshot of 300 republishes the root, `execution_changed`, and the
new snapshot records 600 from the document; until notify1b it was refused exit 4).
A window changed to the very value the campaign ran on changes no stamp and is
still refused exit 4. A snapshot written before notify1 records none, and the update stamps the
document's window as it did, saying so once (`PF_UPDATE window: ...`). Before
notify1 a master republished after a submission run with `--wait 30` carried the
document's 120 (measured at notify1 STEP 1, a dry update over highs.problem.json's
snapshot: `pf.results.waitSeconds,2 120`).

WHEN EACH KEY TAKES EFFECT (read at the read sites; measured where said). A
running wait keeps the deadline it took; nothing expired is revived.

| key | read where | on a running campaign | at the next campaign |
|---|---|---|---|
| `maxIterations`, `timeLimitSeconds` | the root, once, where its solve starts (price: before `DecompAuto`, DIP's caps; resource: the Benders configuration); `timeLimitSeconds` also every Dantzig-Wolfe mid, at each inner campaign's start, as one ceiling of its inner time cap (the document's limit less the campaign's elapsed time; limits2b) | never: the running solve keeps the caps it started with. A root adopts the update's module after the campaign (update2b: a root runs one campaign to its envelope before it takes the next module) and holds it set up; since hygiene1 (HY-5, B105 closed) a `start` of that adopted module is refused (`command.start_after_update`) and nothing is solved (update2b had measured it solving: `optimal 5.0`, its prices numbered on from the campaign's) | the next campaign is a submission of the definition the update wrote, which carries the value (measured: `maxIterations` 50 -> 2, campaign 1 `optimal 40.0`, the committed definition `iteration_limit` exit 10 at 44.0) |
| `innerSolvePolicy`, `innerIterationBound` | a mid, when it adopts its module; applied per pricing event | a mid that adopts the module inside a campaign prices the parent's next request under the new policy (measured: `PF_MID ... innerSolvePolicy=bounded_iterations` at the adoption inside campaign 2, the next inner solve under it) and keeps serving the campaign, which ends as it would have (update2, B102: campaign 2 `optimal 5.0`, campaign 3 `optimal 5.0`) | the submission of the written definition carries it |
| `results.waitSeconds` | every master, where its campaign clock starts (its adoption) | a root adopts the module after the campaign and keeps the campaign's clock across that adoption (update2b); a `start` of the adopted module is refused since hygiene1 (B105: it restarted the clock where its solve started, under the new window); a mid that adopts the module inside the campaign it serves keeps that campaign's clock and window (window1's W-2: the inner campaigns one parent campaign drives share one clock; update2, B102) | the submission's own `--wait`, or the definition's window |
| `results.returnScopes` | the named master, where it publishes its terminal | updatable through the same rule (the stamp `pf.results.return_scope`), read where the named master publishes its terminal: at its next terminal; the running application's expected scopes are the SUBMITTED definition's, so an added scope arrives unexpected and is kept, and a removed one costs the application its settle window (exec-update1 Q1) | the submission carries it |

AN UPDATE A MID ADOPTS INSIDE A CAMPAIGN (update2, B102). A mid adopts an
update's module at its next quiescent point, which can fall inside a running
campaign (the parent paused between two of its requests, the update applied
during the hold). The mid then keeps serving THAT campaign: its price
iteration carries over to the adopted module (`PF_MID_ITER_CARRIED`), so its
children, still serving the campaign, accept its next prices; its campaign
clock, window and abandon token stay the campaign's (the campaign a module
serves is the submission field of its `CID` -- an update's module carries the
running campaign's -- else its `pf.submission`). Its children finish the
campaign on the modules they hold and take the update's at their own boundary
(pause1, P-3); the campaign ends as it would have and the next submission runs
clean. Measured on pf003m, line_m paused before campaign 2 and held 20 s, the
update applied during the hold: campaign 2 and campaign 3 `optimal 5.0` (were
`error` exit 9 `transport.timeout` naming the mid and exit 9
`transport.children_not_ready` naming it). Until update2 the adoption restarted
the mid's price iteration at 1 and both leaves dropped its prices as stale; the
documented workaround -- apply a mid's update between campaigns -- is no longer
needed. A policy change (`innerSolvePolicy`, `innerIterationBound`) takes
effect at the mid's next pricing event after the adoption, as measured by
exec-update1.

AND AT A ROOT (update2b, B102's root half, B105). The same three rules hold at
a root: the price iteration carries into an adopted module that serves the
campaign the retired one served (`PF_ROOT_ITER_CARRIED`, beside the mid's
line; the `state.module_adopted` `outcome=iteration_carried` record ends
`role=root` or `role=mid`), the campaign clock is keyed on that campaign, and
an abandon releases a readiness wait under the module's own token. A root
never adopts INSIDE a campaign: it runs one campaign to its envelope before
main hands it the next module (admit1, A-1 a), so an update applied while a
root holds a campaign is adopted after it, at idle -- measured with an update
of `execution.timeLimitSeconds` during a 30 s hold of campaign 2: the
root adopts revision 2 after campaign 2's last round, campaign 2 and campaign 3
`optimal 5.0`, before and after update2b. (Until limits2b that update named the
root alone; since limits2b it names the root and the mid line_m, both
`execution_changed`, and the mid adopts revision 2 at campaign 2's start,
before its first inner campaign -- iteration 0, so no carried-iteration line --
and both campaigns still end `optimal 5.0`.) What reached the restarted counter
was `start`: an update that republished the root leaves the root holding the
update's module set up (`st_READY`), the module keeps the campaign's `CID`, and
`start` against the campaign's snapshot solves it -- before update2b from
iteration 1, so the mid and the leaf dropped every price as
`transport.stale_reply` (got 1 against 7, 2 against 8), the root waited out its
600 s environment deadline, `request_results` went unanswered (exit 3) and the
next submission waited behind it (exit 3); since update2b its prices number on
from the campaign's (`iter=9`), the solve ended `optimal 5.0`, `request_results`
was served and the next submission ran clean -- until hygiene1, since which
that `start` is refused and nothing is solved (below). The rerun guard
(`rerun_allowed`) is asked at `st_COMPLETED`, where an update that left the
root but moved a child still refuses `start` (`command.start_after_update`),
and since hygiene1 (HY-5; B105, admit1 Q5) it is in the state table's rows
themselves -- `cmd_SOLVE` at `st_COMPLETED` and at `st_READY` -- and refuses a
`start` of a root-republished module too: a module the root adopted from an
update (it arrived with its `cmd_SETUP` and no `cmd_SOLVE`) sits at
`st_READY`, and a client's `start` of it is refused there, the root staying
ready (`PF_CONTROL: RMP <id> refused start (command.start_after_update); the
master stays ready.`); a submission's module carries its own `cmd_SOLVE` and is
never refused. After an adopted update a ready root refuses `request_results`
too: the state table has no `cmd_RESULTS` row at `st_READY`, so the root's
stream carries `state.command_rejected`, the client sees no acknowledgment and
exits 3 -- the results of the campaign the update followed are in that
campaign's own document (cuopt1; hygiene1 Q5). After any update, submit.

### 9.3 Acknowledgment semantics

An acknowledgment is a `PF_SERVICE_STATUS` record from the addressed service,
carrying the control command's own correlation id -- which the command supplies
in its `CID` option and a paused subproblem remembers and stamps on its reply.
That id is `<the snapshot's correlationId>.cmd-<commandId>` (ident1: the base is
read from the snapshot, s9.8).

| Verb | Acknowledged by |
|---|---|
| `pause` | `state.subproblem_paused` or `state.rmp_paused` |
| `resume` | `state.subproblem_resumed` or `state.rmp_resumed` |
| `request_results` | an `OVERALL_RESULTS` envelope whose `producerServiceId` is the target |
| `start`, `stop`, `halt` | **nothing** |

A mid answers a pause on both faces, so either code satisfies one target;
whichever arrives first counts.

`stop` stays unacknowledged (notify2b): the client waits for nothing. What a
stop produces is the STOPPED NODE's records, which answer requests, not the
command -- two codes of category `State`:

| Code | Published by |
|---|---|
| `state.subproblem_stopped` | a leaf a stop reached inside a campaign (once at iteration 0, then at each request's iteration); a mid on its subproblem face |
| `state.rmp_stopped` | a mid, on its master face, once at iteration 0 |

**When nobody answers in time (notify1, 19.B26; cap1 E23, patch1 Q3 and Q7).**
After the `PF_COMMAND: NO ACK` lines and the plain `<n> of <n> target(s) did not
acknowledge within <n>s.`, the client prints `command.not_acknowledged`
(`command_id; verb; targets; acknowledged; unacknowledged=<node>/<service>,...;
waited_ms; correlation_id`) and exits **3**, for every verb that has an
acknowledgment. The command is NOT withdrawn: it stays queued at the target until
the target next reads its commands -- a master at a pricing round's head
(`awaitResumeAtRoundBoundary()`), when idle, or in its pause loop; a leaf between
two events -- and those stay the only drains (patch1 Q7: a drain inside a collect
wait would run the pause family there). So an unacknowledged command may still
apply, and a patch read after its campaign has ended is refused there
(`reply.foreign_submission ... kind=patch; between_campaigns=1`; measured by
pf_e2e_command-not-acknowledged). The record goes to stderr only: the command path
writes no acknowledgment to `--out`.

**The client waits for the match before it commands (results1, DQ-003, B86).**
The acknowledgment is ONE sample on a VOLATILE writer, and a `request_results`
envelope is written the moment the command lands; a sample written before the
target's writer has the new client's reader in its association set is lost, and
the client used to report `NO ACK` (exit 3) for a command that ran (B86: the
leaf applied the pause; the runner only looked for it after the client left).
`runCommand` now creates its readers, then waits -- bounded by `--wait` -- until
as many participants as the snapshot places services are matched BOTH WAYS (its
status reader has a matched writer in each, its commands writer a matched reader
in each) and, for `request_results`, its results reader has a matched writer in
as many participants as the snapshot places masters; then it publishes, and the
acknowledgment window starts. It prints `PF_COMMAND: matched before publishing:
command_id=...; both_ways_participants=<n>/<need>; ...; waited_ms=<ms>`. When the
match never comes: `command.no_match` (transport; the counts and the wait), exit
6, nothing published. The durability is unchanged. The chaos knob
`delay_match_ms` creates the client's return readers n ms after its commands
writer: without the wait, `NO ACK` exit 3 for a pause the leaf applied; with it,
`waited_ms=3013` and the ack.

**The submission waits for its round trip too (recv1, RV-1, B99).** The root
answers a submission with ONE envelope on a VOLATILE results writer, and the
OverallProblem service rejects one with ONE record on a VOLATILE status writer,
both within milliseconds of the submission for a fast campaign -- at seams2 a
root published `optimal 5.0` about 100 ms after the submission and the
application, whose results reader was not yet matched, waited out its 300 s
window and exited 3. The submit path had waited only for its OVERALL_PROBLEM
writer to be matched. It now keeps B86's rule, read with the command path's own
helpers (`publicationParticipants()`, `subscriptionParticipants()`, moved to the
file's anonymous namespace so both paths share them): before `publish()` it
waits until

| what | the count |
|---|---|
| the OVERALL_PROBLEM writer has a matched reader | 1 participant (the OverallProblem service; the wait `publish()` always made) |
| the results reader has a matched writer | in as many participants as the placement names masters (only an RMP writes OVERALL_RESULTS) |
| the status reader has a matched writer | in each of those masters' participants and in the OverallProblem service's |

The masters are the snapshot's own effective placement (`buildTopologySnapshot()`,
role not `subproblem`), counted as the command path counts them; a participant is
not named by service id (no QoS change), so the counts are participants matched
on BOTH channels. Leaves are not waited for: a leaf's status records arrive on
the reader the application already holds, and RV-2 (s9.7) drains what the
envelope names. The bound is the 60 s match wait `publish()` always had
(`PF_DDS_MATCH_WAIT_SECONDS` of pf_DdsWaits.h, which since admit2 every DDS match
and acknowledgment wait of the modules and managers reads -- all but the command
path's, bounded by its `--wait`, and the two 30 s acknowledgment waits of
pf_OverallProblem and pf_Service), or the results window if shorter; the poll is 2 ms (`publish()` used to wake on the
match itself, and the command path's 20 ms poll measured +20 ms on a plain
submission). It prints

    PF_SUBMIT: matched before publishing: correlation_id=<id>; overall_problem_participants=1/1; results_participants=<n>/<masters>; masters_both_channels=<n>/<masters>; overall_problem_both_ways=1/1; status_participants=<n>; status_writers=<n>; builtin_data=1; waited_ms=<ms>

On the bound: `transport.results_unmatched`, exit 13, nothing published (the gate,
`pf.gate.results_match_wait_s`); with the key at 0, the compile-time probe,
`transport.no_match` (`service_id=<the OverallProblem service>;
topic=<the unmatched topics>; match_wait_s=<s>; overall_problem_id; revision`
and the counts), exit 6, nothing published. The dry run returns before any DDS
entity and never reaches the wait. A results window of 0 is refused: the
document's `execution.results.waitSeconds` has a minimum of 1, and `--wait 0` is
refused at the command line, exit 4. The QoS is unchanged. The test-only chaos
fault `delay_results_reader_ms:<n>` creates the submit path's results reader
n ms late: without the wait the pause-before-submit lane's campaign 1 exited 3
after its 300 s window; with it, `waited_ms=3002`, exit 0
(`pf_e2e_pf003m_results_match`). On a constellation that is up the wait is 0
or 2 ms (V10 and pf004b's plain lane, client start to the root's
`state.submission_started`: 85-94 and 66-85 ms before, 77-91 and 60-69 ms
after).

A RELAYED VERB (s3.2) is acknowledged by the child's ordinary record, under the
relay's correlation -- the operator's command id the master holds -- so an
operator's `pause` of a master is acknowledged by that master, and every
acknowledgment in its subtree names the same command.

The empty row is a statement about the product, not an omission here.
`cmd_SOLVE`, `cmd_HALT` and `cmd_STOP` have carried no lifecycle report since
2021, and inventing one would mean adding publishes to the frozen dispatch path.
Those three therefore exit 0 on a successful PUBLISH, and the invocation says on
stdout that the publish is what was confirmed rather than leaving the caller to
infer it from an exit code. Recorded as a follow-up.

**`start` after a selective update is refused (pause1, P-4; update1 Q5, D7).** A
snapshot names its campaign by the correlation id its submission minted from its
revision and content (`<problemId>@r<revision>.<hash12>-<app>.<token>`); an
update's snapshot records the campaign it updated -- that id -- beside the
revision and content the update committed, so its id does not begin with its own
`<problemId>@r<revision>.<hash12>-`. `pf_App --command start --against` such a
snapshot is refused before any DDS entity: `command.start_after_update`
(validation; the command id, the snapshot, its revision and content, the campaign
id it records), exit 4, and stderr names the continuation -- submit the
`.problem.json` the update wrote. Measured before the refusal (the nested update
lane with `--start-after-update`): `start` exited 0 (a publish), the root ran
`rerun_previous_problem` under the updated campaign's id, the updated leaves
dropped the rerun's requests (at 1aee865 as another campaign's,
`pricing.foreign_submission`; with the leaf's hold, P-3, as stale:
`transport.stale_reply`, the rerun restarting an iteration the leaf's watermark
had passed), the root's `transport.timeout` on the mid after 54 s and
`status=error` to the departed application, and the next full resubmission
`error`, exit 9 (`transport.children_not_ready`: the mid was still in the
rerun's inner campaign). A `start` against a submission's snapshot is unchanged
at the client.

**`start` after an update is refused at the master too (seams2, S-6; pause1 Q6,
D7).** The client cannot tell a campaign's own submission snapshot from any other,
so `pf_App --command start --against <submission snapshot>` after a selective
update still publishes. Measured on the nested update lane (seams2, R5 / Q6): the
update republished the mid and `cell_c2`, NOT the root (its content was
byte-identical), the root's `rerun_previous_problem` reran campaign 1 over them,
timed out on the mid after 270 s (`status=error`), and the next full resubmission
failed `transport.children_not_ready`, exit 9. The master knows what the client
cannot: its own module is not the one its campaign ran (it adopted an update's),
or a child reported adopting a module of a LATER revision than the master holds
(its `state.module_adopted` record, kept by the readiness table:
`pf_ReadinessTable::reportedLaterRevision()`). Either way the start is refused
-- `command.start_after_update`, validation, `phase=command; trigger=cmd_SOLVE;
action=rerun_previous_problem; outcome=rejected; campaign=<token>;
module_submission=<token>; held_revision=<n>; child_service_id=<id>;
child_revision=<n>` -- a mid's rerun is its next pricing request and is never
refused there, and after the refusal the resubmission is optimal 5.0.

**A refused `start` keeps the master completed (admit1, A-2; seams2 Q6).**
Until admit1 the refusal lived in the `rerun_previous_problem` action body,
which the machine had already entered (row 34, `st_COMPLETED -> st_RUNNING_SOLVER`),
so the body returned the master to idle through `cmd_HALT` -- and a later
`request_results` against that campaign was refused at `st_NONE`
(`state.command_rejected ... state=st_NONE; trigger=cmd_RESULTS`, the command
exit 3 with no acknowledgment; measured at STEP 1). Now the decision is row
34's GUARD, `rerun_allowed`, resolved by the RMP manager (`resolveGuard()`):
true when the module is the campaign's own and no child reported a later
revision; when false the transition does not fire, the master stays at
`st_COMPLETED`, the record above is published from the guard's failure path
with the same detail, nothing is halted, and `request_results` against the
campaign is served. The action body lost its refusal and its `cmd_HALT`; a plain
`start` still reruns (B96 NOT-SHOWN, measured again). WHERE THE GUARD IS ASKED:
the runtime transition table is the transcription in `pf_SolverStateMachine.cpp`,
which carries no guard on row 34 and was not admit1's to change, and
`pf_SolverStateMachine_Tests` pins the CSV to it in both directions (a guard
cell on the CSV alone fails its guard-false sweep and changes nothing at
runtime), so the manager asks `rerun_allowed` in `dispatchAndApply()` before it
dispatches `cmd_SOLVE` at `st_COMPLETED` -- where the machine would ask it -- and
the CSV row is unchanged until the table and its fixture take the guard
together.

**What `start` is (seams2, S-6; B96).** At a completed root, `start` is
`cmd_SOLVE -> rerun_previous_problem`: it reruns the campaign the root last ran
under the same campaign id. Measured without an update (`run_nested.sh
--start-against submission`): the root reran and its requests CONTINUED its
iteration count on the same module (iterations 9-16 after campaign 1's 1-8), so
every leaf's watermark accepted them -- no `transport.stale_reply`, no
`pricing.foreign_submission` -- and the root published `status=optimal;
objective=5; rounds=8` to the campaign's (departed) application. B96's predicted
restart at iteration 1 and its stale drops were NOT shown, so `start` is kept.
It still has no acknowledgment (above): its result goes to the campaign's
results destination, not to the `start` command's caller.

THE THREE SHAPES, HELD BY LANES (admit2, AD-4; hygiene1 Q6): the plain start
that reruns (`pf_e2e_pf003m_start_reruns`: `run_nested.sh --start-against
submission`); the start after a selective update, refused at `st_COMPLETED`
(`pf_e2e_pf003m_start_after_update`: `PF_CONTROL: RMP <id> refused start
(command.start_after_update); the campaign stays completed.`, the guard's
record, nothing solved, `request_results` then served); and the start after an
update of the root, refused at `st_READY`
(`pf_e2e_pf003m_start_after_root_update`: `... the master stays ready.`, the
guard's record with `action=begin_rmp_solve`, nothing solved). Both refusal
lines are written whole, in one write. How a refusal reaches its sender is
unchanged: a refused `start` exits 0 at its sender (it has no acknowledgment),
which the lanes assert as it is (19.C4's).

### 9.4 `nodeResults[]`

`request_results` appends the envelopes it collected to the results document at
`<out>` (defaulted from `--against` by stripping `.topology.json`) as a
`nodeResults[]` array of `{commandId, producerServiceId, envelope}`. It APPENDS:
the document already on disk is the submission's account of its campaign, and a
control command that overwrote it would destroy the record it was asked to add
to. A missing or unreadable document is reported and skipped rather than
created -- writing a fresh results document from a control command would
fabricate a campaign record no solve produced; the command then exits 14
(done, and the file that records it could not be written). Introduced here for this one
verb; N6 generalizes it. An envelope a command appends is written as the
submission's own are: a value its envelope marks absent (`absent=<field>,...`)
is `null`, docs/design/ag_campaign_schema.md s14; the wire's `0.0` stays on the
wire.

**The same completed solve (results1, RV-001, RV-002, RV-005).** A
`request_results` describes the solve the campaign completed, whoever answers
it: (a) a MID named in `returnScopes` answers with its final `node:<id>` envelope,
which the collector files under `nodeResults` so that it cannot complete the
campaign -- the command now collects, acknowledges and appends it
(`pf_Results_CommandEnvelopes()`: overall, subproblem, node and interim; the
campaign's own document never passes through it); (b) a RESOURCE master answers
with its completed Benders outcome, exactly as the campaign published it ("no
decisions to return" only while no solve has completed); (c) every answer
carries the campaign's `degradedBlocks` and `localBlocks` -- the DecompApp's
getters copy (`degradedBlocks()`, `localBlocks()`), and the next solve's
`resetSolveOutcome()` is what clears them. Measured: the mid's `request_results`
from `NO ACK` exit 3 to exit 0 with `node:line_m` appended; smoke-d2-ben's root
from exit 3 to one envelope; lr-remote-substitute's two answers from
`degradedBlocks []` to the campaign's own `[block 1, reported_failure, 10058]`.

### 9.5 The child-status reader

N3a shipped `onChildLifecycleStatus()` with no production caller because no RMP
service had a `PF_SERVICE_STATUS` reader -- only a writer. `pf_Child_Status_*`
is that reader, linked into `pf_RmpService` and created on every RMP service,
root or mid.

The listener is thin (decode, enqueue, return) with one deliberate exception,
the arrival hook. A parent blocked in `pf_ReplyTable::waitForBlock()` cannot
drain anything; something must open that slot's gate from outside, and the only
thread that knows the record arrived is the DDS thread. The hook therefore runs
there and does exactly one thing -- `markTimedOut()` -- which is precisely what
`pf_SubprobSolution_Listener` has always done from its own listener thread for
the same table. Without it a deliberate pause costs the parent its full reply
deadline (600 s by default) and is then misreported as a transport timeout.

`pumpChildStatuses()` then runs on the service's own thread: records from a
service that actually prices a block for this master go to
`onChildLifecycleStatus()`, and a mid relays what it heard with its own segment
prepended. Everything else on the broadcast channel is ignored rather than
guessed at -- acting on a stranger's record would resolve a policy against a
block index that means nothing here. The loop guard is the pair
"drop my own `originServiceId`" (in the listener) and "drop a scope that already
names me" (in the relay).

`pf_DecompApp`'s collector asks `blockHasPendingNoSolution()` before calling an
unfilled slot a timeout, so a block whose child reported a state keeps the truer
cause instead of acquiring a transport fault it did not suffer.

### 9.6 The readiness records (SEAM-1c)

Two more `state.*` codes, neither of them a lifecycle verb's acknowledgment
(docs/design/readiness_barrier.md is the record):

| code | published by | carried where | meaning |
|---|---|---|---|
| `state.module_adopted` | a child (a leaf at the end of `setupSubprob()`; a mid at the end of `manage()`), on `PF_SERVICE_STATUS`, recipient 0, scope `subproblem:<own id>`, detail `module_id=<id>; revision=<r>[; correlation_id=<cid>]` | the master's child-status hook notes it in the readiness table (not through the block map: it may arrive before the master adopts); a mid does NOT relay it; the application's status reader drops it | "I adopted a module; prices for it will be accepted" |
| `state.children_ready` | a master, before a campaign's first publication | the master's own stream ONLY, never on the wire | how its wait for every child of the campaign ended: `outcome=ready` or `outcome=not_ready; missing=<ids>`, with `waited_ms` and `window_seconds`; limits1: a master whose module declares `pf.limits.readinessSeconds` waits min(that, the remaining budget) in place of min(the key `pf.hosting.ready_timeout_s`, the remaining budget), and the record ends `; limit_seconds=<n>; limit_source=<instance|binding|model>` (`knob_seconds` still names the environment knob) |

A child still missing when the window closes is named with
`transport.children_not_ready` (DESIGN_FAILURE_POLICY.md, the cause
`ChildrenNotReady`), not with a `state.*` code: it is a failure of the campaign,
resolved by the policy.

### 9.7 The reply deadline and the application's departure (SEAM-1e)

Two more `state.*` codes, INFO records on a process's own stream, never on the
wire (and, since waits1, the stopping service's outcome, which IS on the wire, and
one more pricing diagnostic; `transport.child_lost` (W-3) was NOT landed -- a lost
child's liveliness cannot be attributed to it within waits1's files, rider_timeouts.md s11.6):

| code | written by | meaning |
|---|---|---|
| `state.reply_deadline` | a master, at EVERY wait for a child (B74; per wait since window1) | `phase=deadline; window_seconds=<w|none>; elapsed_ms=<n>; margin_seconds=<m>; environment_seconds=<e>; bound_seconds=<b>; wait=<reply|farm|serial|resource|rider>; remaining_ms=<n|-1>; exhausted=<0|1>`: the deadline that wait takes, min(`PF_SUBPROB_REPLY_TIMEOUT_SECONDS`, the remaining budget); `bound_seconds=0` on an exhausted wait that did not begin (`pf_ReplyDeadline.h`; docs/design/rider_timeouts.md s9). Two more `phase=deadline` shapes: `outcome=window_exhausted_under_abort` and, after a pause, `outcome=clock_resumed; held_ms=<n>; paused_ms_total=<n>`. waits1 (19.B06): the record ends `; origin=<arrival|adoption>; queued_ms=<n>` -- where the campaign clock was dated (B83: the campaign's first noted `state.module_adopted`, else its adoption) and how long the campaign waited behind another before this master adopted it; the rider's `bound_seconds` is 0 on an exhausted budget too (no floor); and a third shape, `outcome=service_stopping_under_abort; block=<n>; round=<n>; wait=<which>`, when the stop flag ended a wait in a round that already ends the campaign. limits1 (19.B23): a reply, farm or rider wait for a child the parent's module declares a reply limit for (`pf.limits.<id>.replyTimeoutSeconds`) takes min(that limit, the remaining budget) in place of the knob -- the limit may be longer or shorter than the knob, and the window bounds it either way -- and on a master declaring any reply limit the record ends `; limit_seconds=<n>; limit_source=<instance|binding|model|environment>`; the price collector's `transport.timeout` record ends `; limit_source=<...>` there too. A master declaring none prints what it printed |
| `state.subtree_released` | a master, at a campaign's terminal (window1) | `phase=release; scope=<own>; submission=<token>; children=<ids>; sent=<n>; reason=terminal|relay` (s1.2) |
| `campaign.abandoned` | a child told by its parent (window1) | `scope=subproblem:<own id>; submission=<token>; reason=parent_terminal|late_adoption; service_id=<own id>[; module_id=<id>]` (s1.2) |
| `transport.service_stopping` | a master whose wait for a child the service's stop flag ended (waits1, SY-006) | ONE no-solution outcome per campaign, scope the master itself (overall, or `subproblem:<mid id>`), on the wire like `transport.window_exhausted`: detail `...; signal=stop_flag; wait=<reply|rider|farm|serial|resource|readiness>; elapsed_ms=<n>; next_child_service_id=<id>`; `pf_NoSolutionCause::ServiceStopping`, always Abort, never retried; the stopped wait's child is owed and told at the terminal (s1.2). Beside it, the collector's `phase=reply|rider_reply|farm_reply; ...; outcome=service_stopping` and the resource path's `PF_RESOURCE_SERVICE_STOPPING` line (docs/design/dds_teardown.md s1a) |
| `solver.pricing_diag` `phase=rider_reissue; ...; outcome=window_exhausted` | a master whose next rider attempt the budget cannot hold (waits1, SY-005) | the re-issue is not published and the configured response follows (docs/design/rider_timeouts.md s9) |
| `state.client_departed` | a `pf_App` as it departs | `phase=departure; order=orderly; writers=<n>; acknowledged=<yes|no|timeout|skipped>; waited_ms=<n>; pending_timeout_s=<n>; departure_ms=<n>; teardown=<full|skipped; reason=peer_lost|full; forced=PF_DDS_TEARDOWN>` -- since net4b (NB4-5) the pending timeout the deletes ran under and the whole departure's length, and since net4c (NC-2, B135) `teardown=full` when the service participant's shutdown follows the record as it always did, or `teardown=skipped; reason=peer_lost` when the campaign lost a peer and the application ends by `_exit` with the decided exit code right after this record; `acknowledged=skipped` where the departure waits for no acknowledgment, a campaign whose final envelope names a lost peer; since net5a (19.D6) `teardown=full; forced=PF_DDS_TEARDOWN` when the campaign lost a peer but the measurement switch `PF_DDS_TEARDOWN=full` forced the full teardown the mask skips (measurement only, never operation) |

THE APPLICATION'S DEPARTURE. Before SEAM-1e every `pf_App` departure was
`pf_Participant::deleteParticipant()`: `delete_contained_entities()` on the whole
participant at once, then `delete_participant()`, then
`TheServiceParticipant->shutdown()`. Every NORMAL departure is now
`pf_Participant::departOrderly()`, in the order the participant requires, each
step finished before the next:

1. `wait_for_acknowledgments` on each of the process's data writers, one shared
   budget of 2 s;
2. each writer deleted from its own publisher, then the publisher;
3. the readers (`delete_contained_entities` on the subscriber) and the
   subscriber;
4. what the participant still contains (its topics), then the participant;

and then `TheServiceParticipant->shutdown()` as before. The sites:
`pf_Submit_Flow::run()`'s teardown after the envelope (two writers,
`PF_COMMANDS` and `OVERALL_PROBLEM`; with or without
`client_depart_after_campaign`, which only moves it to the instant the envelope
arrives), `runUpdate()`'s after it distributed the update (the same two), and
`runCommand()`'s two (the pause and resume clients: one `PF_COMMANDS` writer),
after the acknowledgments or the no-acknowledgment verbs' publish. Error-path
exits keep `deleteParticipant()`: they leave before or instead of the work, and
the departure is not what they are about. The legacy interactive demo in
`App.cpp` (`pf_App --demo`) is unchanged. No document, exit code or extracted
stream changes; the record is on the application's stream only.

THE DRAIN BEFORE THE DEPARTURE (recv1, RV-2, B100). The departure follows the
root's envelope by about 15 ms, and a leaf that proved its block unbounded
publishes its own `solver.block_unbounded` on the status channel in the SAME
millisecond as the root reads it -- so on unb-dw (a campaign that ends at round
2) the leaves' records reached the application in 17 of 20 runs: in the other
three both arrived after the collector had copied what it held. The collector's
`waitForFinal()` now drains: when the root's envelope NAMES an origin -- the
`origin=<subproblem:|node: scope>` and `child_service_id=<id>` of its
serviceErrors' details, and the `subproblem:<id>` and `(subproblem service <id>)`
its diagnostics name, never the producer (`pf_ResultsCollector::namedOrigins()`)
-- the wait continues until each named origin has a status record of its own
(by `originServiceId`, or by scope for a `node:` scope), inside the SAME bounded
settle window the node scopes take (`PF_RESULTS_NODE_SETTLE_WINDOW`, 2000 ms),
and ends the moment both are satisfied. A clean campaign names none and waits
exactly as before (the node-scope settle only); a NACK opens no drain; the
command and update paths pass no window and do not drain; the return value and
the exit never depend on it. The application prints, once, when something was
named:

    PF_RESULTS: drained <have> of <named> named scopes in <ms> ms

and departs after it. Measured: unb-dw 20 of 20 with both leaf records, drained
in 0 ms (17) or 20 ms (3, one poll -- the three that used to lose them);
unb-dw-lp and unb-dw-cbc 10 of 10 each, 0 ms. A named origin that never
publishes costs the window (2 s) and no more. unb-dw's envelope names block 0's
leaf only; block 1's record (20038) arrives in the same millisecond and was in
every one of the 20.

THE EXIT-TIME FREES (COL0-F2b, C0-018). The objects a process's main owns are
freed after its departure, never before, and the departure order above does not
change. In `pf_App`: the `pf_Utilize` the registry reply lands in is held by
`std::shared_ptr` (a scope local in `pf_Submit_Flow::run()`; main's in the legacy
`App.cpp` path, beside the graph, which is a `unique_ptr`), and the commands
listener reaches it through its `pf_Shared<pf_Utilize>` slot. The departure (or
`deleteParticipant()` on an error path) deletes the reader, OpenDDS drops its last
reference to the listener, and the slot's reference goes with it; the scope then
frees the object on the way out. `runUpdate()` and `runCommand()` hold no such
object. The legacy path's case-99 exit returns instead of calling `exit(0)`, so
its scope is freed like the signal path's, and its reader-failure return gains
`deleteParticipant()` first (seam1e Q2). Its modules, overall problem, request
commands and DDS wrappers carry DDS entities of their own; since COL0-F2c they
are freed after the teardown too (docs/design/dds_teardown.md).
The fail-fast exits (`terminateImmediately`, C0-013) run no destructor and are
out of scope by design.

THE SUBPROBLEM SERVICE'S EXIT (COL0-F2b, C0-018). `App_Subprob_Service.cpp`'s
main owns its `pf_Utilize_ReducedCosts` as a `std::shared_ptr` and stores it in
the courier's `pf_Shared` slot before the `REDUCED_COSTS` reader exists;
`pf_ReducedCosts_Listener` loads it once per callback. Its one way out once DDS
is up, `teardownAndRelease()`, is the order: `deleteParticipant()` (the reader
goes, so no callback is in flight), `TheServiceParticipant->shutdown()`, null
into the slot, main's reference dropped -- which frees it -- and then `exit(0)`
on the normal path or `return 1` on the four error paths that used to leave with
DDS up. The heartbeat is still joined before it. The mailbox no longer
allocates a `pf_Commands` of its own: it points at the solve's command set,
which the subproblem manager owns, and that default allocation was the direct
leak N03 counted on every leaf. The binary is one for both paradigms; a resource
subproblem builds the same mailbox and frees it the same way.

What it measured (C0-023, docs/design/tf_ledger.md): under TSan on V10 the
Register's K07-K09 reports appear in every run with and without it -- 20 of 20
with `client_depart_after_campaign` and the old order, 20 of 20 with the fault and
the orderly departure, 10 of 10 with the orderly departure alone -- so C0-023 is
OpenDDS's, excluded as vendor, and the orderly departure is kept as the
narrowing the memo asked for.

THE DDS WRAPPERS AND THE CATCH BLOCKS (COL0-F2c; C0-009, B75). Every process's
teardown now also deletes the content-filtered topics OpenDDS's
`delete_contained_entities()` leaves, and only after it are the wrappers, the
published command sets and modules and the listener-held objects freed, at
every exit of the five binaries; `pf_Submit_Flow`'s three flows delete the
participant while unwinding out of their try blocks (the unwind guard), with
the registry gate and the results collector declared above it.
docs/design/dds_teardown.md is the record: the rule, and the exit-path table
of every binary as landed.

### 9.8 The client's identity (ident1; SY-003, SY-004)

THE RULE. An application completes only on an envelope for a submission it MADE
or explicitly ADOPTED, and its registry gate opens only on the reply to ITS OWN
query.

WHAT A CORRELATION ID IS. `pf_Results_MakeCorrelationId`:

    <problemId>@r<revision>.<contentHash[0:12]>-<appServiceId>.<submission>

`<submission>` is the submission's token -- the SEAM-1d token every module of
the submission carries as `pf.submission` (docs/design/readiness_barrier.md s4).
Until ident1 the last field was a per-process counter that is 1 in every
process, so two `pf_App` processes that submitted one definition under one
application id minted ONE id; the results reader is filtered on the application
id alone, and a campaign that outlived its application handed its envelope, and
its terminal status, to the next application, which reported another campaign's
status and result as its own (SY-003). An id now names one submission: a NEW
submission of the same definition is a new campaign with a new id (D7). The
leading component is unchanged, so an id still reads as its definition and
revision; `pf_Results_SubmissionOf()` and `pf_Results_CampaignOf()` split it.

WHAT AN ENVELOPE CARRIES. Nothing new on the wire and no IDL change: every
producer copies the module's `CID` option into the envelope and the status
record (`pf_Results_FindCorrelationId`) -- the price root's
`publishOverallResults`, a mid's node envelope through the same function, the
resource master's `publishResourceResults`, and every `PF_SERVICE_STATUS` a
service stamps with the campaign's correlation -- so each carries its
submission through the id as it stands.

WHAT THE COLLECTOR ACCEPTS. `pf_ResultsCollector` matches the id exactly, as it
always did; the change is that the id now separates submissions, so a final,
interim or node envelope and a status record of another submission never land
in this application's slot, and never complete it or nack it. An ENVELOPE of
another submission of the definition a slot waits for (the same
`pf_Results_CampaignOf()`, a different submission) is dropped with one record,
`results.foreign_submission` (warning; `correlation_id`, `submission`,
`expected_correlation_id`, `expected_submission`, `scope`, `final`,
`producer_service_id`), and counted on the slot
(`pf_CampaignResults::foreignSubmissions`); the application keeps waiting. A
status record of another submission is dropped as any unexpected id is, without
a record: SY-009's records, which carry a command's id for a later campaign,
would otherwise be named foreign. An envelope of another definition or
application id is dropped silently, as before.

A CLIENT THAT LEAVES DOES NOT BECOME A LEASE (I-5; bh2r5c Q4, E6). Nothing
cancels a campaign whose application left: it runs to its budget (s9.7, window1),
its envelope is dropped by every other client, and the next client's own campaign
follows at the master's next adoption. ident1 measured it on
`run_nested.sh --pause-when before-submit --app1-kill-after-ms 500 --chaos rmp=delay_terminal_event_ms:8000`:
application 2 dropped campaign 1's final ~7.4 s after application 1 was killed
and completed on its own campaign ~8 s later. Two limits of that "follows" are
other passes' and are not closed here: a master that is still pricing the old
campaign after a child adopted the new one raises the child's watermark and the
new campaign's first round is discarded (SY-023, ident2); and a child's window
clock starts at adoption, so a campaign queued behind one that runs to its full
budget can find its window spent before its first round.

THE PRICE WIRE'S WIDTH (eng1 measured, wire1 landed; A19: XX-032, XX-036).
Every value on the price wire -- a column's values up in
`SUBPROB_SOLUTION.costs`, the reduced costs down in `REDUCED_COSTS.prices` --
travels in `variable.realValue`, an IDL `double` since wire1, and both ends hold
a `long double` filled from an engine's double, so a value crosses the wire as
the double the engine computed (`tests/fixtures/bh2/wire-third-dw`: z = 1/3
arrives as 1/3's double and the objective is 1, where the 24-bit `float` the
field was before wire1 gave 0.3333333432674408 and 1.0029802322387695). Every
writer and reader carries it by implicit conversion; no narrowing cast is on
the path. `variable.integerValue` is an IDL `long long` since wire1 (it was a
32-bit `long`), the width the processes hold. The proof reference pair
`pf002/verdict_lines.txt` and the ladder row `d4-state-iterlimit` had recorded
the float wire's digits; D13 re-recorded both to their exact values.

THE PRICE WIRE AND THE SLOT (ident2; SY-022, SY-023, DQ-006). The price wire now
names the campaign: a `REDUCED_COSTS` sample carries its master's correlation id
in `retCode.value`, and its submission field is the CAMPAIGN token (not the
module token: an update keeps the id; readiness_barrier.md s4). A child -- a
leaf, a mid's upward face -- drops a sample of any campaign but the one it
adopted, and any sample before its first adoption, with one
`pricing.foreign_submission` record and its watermark and machine untouched, and
names its campaign and forgets its watermark at every adoption that carries
`cmd_SETUP`, whatever its machine's state. A master arms each reply slot with
the campaign token (`pf_ExpectedReply::submission`, taken from the sample it
publishes); a reply names its child's campaign (the `SUBMISSION` option of its
`cmd_UTILIZE`), a solver-failure record its correlation id's (a leaf stamps the
id of the campaign whose sample it failed, where it used to send none, so the
application now files that record under the campaign it belongs to instead of
broadcasting it to every slot); and a reply or failure of another campaign is
not routed -- `reply.foreign_submission` (the token, the slot's, the child's
service id, the iteration, `kind=reply|failure`), the slot left as it was --
however its ids and iteration match, since the iteration restarts at 1 in every
campaign. A campaign whose module carries no correlation id (the legacy graph)
reads the empty token at both ends, and the empty token matches only itself.
Since pause1 a request-answering pause record is inside the epoch too (below); a
command acknowledgment carries the command's id (SY-009).

WHAT AN UPDATE AND A COMMAND ADDRESS. Both read the id the submission recorded
in the topology snapshot (s9.1) and never recompute it
(`pf_Results_AddressedCorrelationId`; a snapshot that records none falls back to
the pre-ident1 recomputation). An update's `cmd_HALT` and `cmd_UPDATE` and its
republished modules carry the running campaign's id (and the update's own
token), and the snapshot the update writes records the same id, so a later
command still addresses the running campaign; a command's `CID` is that id plus
`.cmd-<commandId>`.

WHAT THE REGISTRY GATE CHECKS (SY-004). The Register's UTILIZE writer is
TRANSIENT_LOCAL (KEEP_LAST 1) and its reply named no request, so the durable copy
of the PREVIOUS application's reply, reaching a reader after `gate.reset()`,
opened the gate and `resolveQueries()` read the previous application's map;
`A UTILIZE command arrived while the prior utilization result was still marked
ready` marked every such run. Since ident1 every `cmd_REQUEST` carries a request
id, option `REQ=<64 random bits in hex>` (`pf_Utilize::makeRequestId`, one per
query, so the `--wait-services` loop's re-queries are distinguished too); the
Register echoes it as the last option of its `cmd_UTILIZE`
(`pf_RegService_Commands_Listener.cpp`); the application sets the id it waits
on before it publishes (`pf_Utilize::setExpectedRequest`), and the commands
listener hands every reply to `pf_Utilize::acceptReply`, which stores the map,
sets the ready flag and opens the gate ONLY for the reply carrying that id. Any
other -- a durable copy, a reply to an earlier query, a reply with no `REQ`, a
reply before the first query -- changes nothing and leaves one record,
`registry.stale_reply` (warning; `request_id` (`-` when none),
`expected_request_id`). The stale-ready warning remains for a true duplicate of
the application's own reply. The legacy `App.cpp` path sets its request id the
same way. The writer's durability is unchanged (QoS is R5's ground); what
TRANSIENT_LOCAL still buys is a reply that survives a late-matching reader of
the SAME request, and with the request id that is now its only effect.

A STATUS RECORD OF ANOTHER SUBMISSION IS NAMED TOO (results1, ident1 Q5). Since
SY-009 closed a master stamps a command's id only on that command's
acknowledgment, so the collector's status channel says what its envelope
channel says: a correlated status record of ANOTHER submission of the awaited
definition is dropped with `results.foreign_submission` (the envelope's keys,
`final=0`, then `record=status; code=<its code>` at the end), and counted in
`foreignSubmissions`. A record under a command id derived from the awaited
submission's own id (`<its CID>.cmd-<id>`, an acknowledgment) is neither filed
nor called foreign. Measured on the client-leaves lane: application 2 names the
leaf's `state.subproblem_paused` and `state.subproblem_resumed` under campaign
1's `.cmd-pf_003_pause_leaf_l` / `.cmd-pf_003_resume_leaf_l`.

THE PAUSE JOINS THE EPOCH (pause1, P-2; ident2 Q4, results1 Q2). results1 had
measured the gap: the leaf stamped a request-answering pause with the command id
it remembered, whose token names the campaign the pause ADDRESSED (on the pause
lanes campaign 1, while the pause answers campaign 2's requests), so routing it
by that token turned V9 and V10 red, and the hook stayed on (service,
iteration) -- where a delayed pause of a previous campaign could retire a slot of
the current one. Since pause1 the leaf stamps the correlation of the request it
answers (s3.1), and the master's pause hook routes a request-answering pause
through the token overload of `matchesOutstanding` and retires the slot with
`markTimedOut(block, Paused, submission)`, keyed by the slot's epoch (so a slot
re-armed for another campaign between the two calls is not retired either). A
pause of another campaign at this slot's (service, iteration) is not routed:
ONE `reply.foreign_submission` with `kind=pause` (the token, the slot's, the
child's service id, the iteration, the block, the code), the slot as it was, the
drain silent about it (`pf_ReplyTable_Tests`, the foreign pause record refused
and the slot outstanding, the right token Paused). A promoted pause
ACKNOWLEDGMENT (iteration 0, ACK-1) answers the command, not a request, and
keeps the (service, iteration) gate. Measured on V10: the four request-answering
pauses (iterations 1, 7, 11, 15) under campaign 2's id where they carried campaign
1's `.cmd-pf_003_pause_c1`, V9 and V10 PASS, and the application now files them
under its own campaign (V10's top-level `serviceErrors` 13 -> 17: each leaf
record beside the mid's republication of it).

---

### 9.9 The front door: the overall-problem service's NACKs and its thread (nack1)

`pf_OvrService` receives every submission (and every update's redistribution),
reconstructs the graph, and distributes the modules. What it promises since
nack1 (RV-007, RV-008 with SY-012, and B88's remaining hole):

**A rejected submission ends its own campaign.** Every NACK the service
publishes -- a `PF_SERVICE_STATUS` record, scope `overall`, category `validation`
or `transport` (the collector's NACK rule, `pf_ResultsCollector::onServiceStatus`,
unchanged) -- carries the correlation id of the sample it rejects whenever the
sample yields one. An `OVERALL_PROBLEM` has no correlation field, so the service
recovers it (`pf_OverallProblemCorrelationId`, `pf_OverallProblem_Handoff.h`):

1. the sample's OWN command sequence: an update's `cmd_UPDATE` carries its
   campaign's `CID` beside `REV` and `SCOPE`; a first submission's is empty;
2. else the graph MAP, read as text: the builder stamps the campaign's CID on
   every master module's command set, which the map serializes on the module's
   header line (the line after `@bm`) as the tokens `o CID` and `l <cid>`.
   Every master of one submission names the same CID; two different ones are
   not guessed between.

Since env1b (F-5 a) the ROOT's line decides: the master line at
`pf.node_level` 0 gives the CID whenever the map has one (empty only when that
line carries none), and masters that disagree are one diagnostic line
(`rule=root_line_wins`), never a reason to leave the client waiting; a map with
no level-0 line keeps the rule above. The same line's `o RT` / `l <id>` -- the
submitting application's id, the builder's `RT` -- is every NACK's RECIPIENT
since env1b (F-5 c; an update's own `RT` option first; the service's own id only
when no line carries one), so a client whose status reader filters by recipient
still hears it; `PF_OVR_NACK` ends `recipient=<id>`.
Read as text, not from the reconstructed graph, so a map the reader cannot
parse still yields its CID when the master line is intact. Only a sample that
yields none -- a hand-written map with no CID (the legacy pf001/pf002 path),
disagreeing masters, or a map whose every master line is lost -- NACKs
uncorrelated, and the collector files that as a broadcast diagnostic (bh2r1c
Q4). Until nack1 the service passed an empty correlation at every branch, and
the client waited to its window (exit 3) for a campaign that had been refused.

**A failed distribution says so.** A module write that returns nonzero -- the
root's RMP module or any subproblem module -- publishes ONE correlated NACK,
`transport.write_failed`, category `transport`, detail `module=rmp_module|subprob_module;
module_id=<id>; service_id=<id>; return_code=<n>; ...`, and abandons the
distribution as before (modules already written stay written). Until nack1 it
was a log line and silence.

**A map that cannot be read is a NACK, and the service lives.** The graph-map
reader throws on a map it cannot parse; that ran inside the DDS callback with no
`try`, so one malformed sample terminated `pf_OvrService` (review1c S-6). The read
is now guarded (`pf_ReconstructOrNack`): a throw, or a nonzero return from
`reconstructGraph()`, is ONE correlated NACK, `graph.reconstruct_failed`,
category `validation`, the detail the reader's own message
(`reader_threw=<what()>` or `reader_return_code=<n>`), and the service serves
the next sample. GMAP-1 (escaping every user-text field) still owns the cause.

The client needs nothing new: a CORRELATED `overall` NACK in `validation` or
`transport` ends the submission at once, exit 9, the code under
`serviceErrors` (`pf_Submit_Flow.cpp`: `results.nacked` -> `exit_ServiceFailure`).

**The front door's thread rule: nothing is published from the listener.**
`pf_OpService_OverallProblem_Listener::on_data_available()` only takes each valid
sample and hands it to the service main through a `pf_SampleHandoffQueue`
(`pf_OverallProblem_Handoff.h`) -- the Register's C0-010 repair
(`pf_UtilizeReplyQueue`, docs/design/deployment_supervisor.md) reused: the same
lock, the same wake, the same drain. Main waits on the queue (200 ms bound: how
promptly it notices its stop flag), takes what is queued oldest first, and runs
`distribute()` on each sample to its end before the next: the reconstruction,
the checks, every module write and every NACK. One consumer, so samples are
served in arrival order and one in flight is never overtaken. The queue is
installed before the reader exists (a durable sample can arrive inside
`create_datareader()`) and cleared after the participant's teardown. Every
`PF_DISTRIBUTION` record and every `PF_OVR_NACK` record on the service's stdout
ends in `thread=main` (or `thread=other`, which nothing since nack1 prints) --
the evidence the lanes read.

| code | when | category | correlated |
|---|---|---|---|
| `validation.invalid_data` | a mid's master half missing from the graph, or a graph with no RMP module | validation | when the sample yields a CID |
| `transport.write_failed` | a module write returned nonzero; the distribution is abandoned | transport | when the sample yields a CID |
| `graph.reconstruct_failed` | the graph-map reader threw, or reported a failure | validation | when the sample yields a CID |
| `data.parse_failed` | a master's source has an unmatched `#@begin_constraints` (the UnmatchedBegin branch; env1b, B95: until env1b a log line and silence) | validation | when the sample yields a CID |

### 9.10 The registration contract (reg1; DQ-004, B22, B23, B24)

Every registrant (the overall-problem, RMP and subproblem services) speaks to
the Register on its registration writer, a durable `PF_COMMANDS` writer, with
recipient = the Register's id. The words, all `cmd_REGISTER`:

| verb | options, in order | sent | the Register |
|---|---|---|---|
| ADD | `A <id>`, `T <type>`, `H <host>`, `P <endpoint>` | once at startup, and again to answer a re-announcement request | inserts the row and acknowledges it; an id it holds is REPLACED (every column from the new ADD) and acknowledged with `replaced=1` |
| heartbeat | `B <id>`, then the ADD's `T`, `H`, `P` | every `PF_HEARTBEAT_SECONDS` (default 10) | refreshes a held row; recreates a row it does not hold from the fields (`registry.row_recreated`) |
| re-announcement request | `W <register id>`, to recipient **0** | by the Register, once at every startup (`registry.reannounce_requested`) | -- (each registrant's heartbeat answers with its ADD if the request is newer than its own announcement: `registry.reannounced`) |

The type letters are `O`, `R`, `S`. The host is the machine's hostname as the
process reads it; the endpoint is the DDS transport address the participant
advertises, `tcp://<host>:<port>` (OpenDDS's TCP locator). Both are omitted when
they cannot be read, and the acknowledgment then shows `-`. `P` is the
endpoint's one letter (the Register's reader has always read `P`; `E` is no
letter). The ADD, the heartbeat and the answer are built from one per-process
announcement (`pf_Heartbeat`), so they carry the same fields by construction.

**The acknowledgment**, one stdout line per inserted or replaced row, the
fields in this order and new fields only at the end:

```
PF_REGISTRY_ACK code=registry.service_registered service_id=<id> service_type=<t> host=<h> endpoint=<e>[ replaced=1]
```

A heartbeat, an UPDATE and a REMOVE acknowledge nothing; a recreated row is
logged, not acknowledged. Every reader of the mark counts or matches a
replacement exactly as a first ADD: the supervisor's gate matches each
registrant's own `service_id=` (B24), the runners count at startup only, where
no replacement occurs.

**Across a restart.** A restarted Register recreates its database and gets
every live service's row back at rediscovery -- from the replayed heartbeat (the
last sample of each registrant's durable instance) and from each registrant's
answer to its request -- so the next `pf_App`'s Register request places
(`pf_e2e_pf004b_register_restart`). A registrant that restarts in place re-ADDs
and is acknowledged as a replacement (`pf_e2e_pf004b_service_restart`). Rows are
never pruned within a Register's lifetime; liveness is the freshness window's
(and NET-1's, 19.D5).

**A Register serves its own database, a lookup only reads it, and a reply is
the service's until it has left.** The repository deletes the database an
earlier instance left and creates a new one; where the old file cannot be
deleted or the new one cannot be created, the repository is not ready and the
service does not start -- it would have served the rows of services that may
be gone (`pf_ServicesRepo::ready()`, `pf_RegisterNeedsItsOwnFreshDatabase`).
The raw lookup (the deprecated `S` option of a REQUEST, which any participant
of the domain can publish) runs on a read-only connection, and a statement
that is not a read is refused before its first step: the whole request is
answered with nothing (`pf_RawLookupCannotChangeTheRegistry`). A UTILIZE reply
whose publish failed is kept and offered again on the service's next pass,
in its place among that requester's replies; after five failures it is given
up and named in a `transport.write_failed` record (`operation=lookup_reply;
recipient; attempts`), so a requester left without its answer is on record
(`pf_ReplyOutbox`, `pf_FailedLookupReplyIsTriedAgain`).

## 10. The pf003m-cmd lane

One constellation, ONE campaign, commands issued into it while it runs.

| Step | Gate (observed, never a clock) | Asserted |
|---|---|---|
| campaign 1 starts | -- | app exit 0, objective 5.0 +/-0.005, status optimal |
| initial snapshot appears | the file exists | schemaVersion, embedded problem, correlationId, `cell_c1 -> [10048]`, `line_m -> [1048]` (one id, both halves) |
| pause `cell_c1` | the snapshot | `--command` exit 0; publish line names cell_c1; ack observed; C1 narrates the pause |
| resume `cell_c1` (variant 2) | C1's own pause narration | `--command` exit 0; ack observed; C1 narrates the resume |
| negative control: ghost node | -- | exit 4, `command.node_ref` printed, nothing published |
| negative control: `start` on mid | -- | exit 4, `command.start_on_mid` printed |
| throughout | -- | zero `state.command_rejected` on any stream: the lane counts every record, a machine's in `st_NONE` too, where the document runner's check counts only a machine holding a problem |

Three consecutive runs per variant, assertion output byte-identical.

### 10.1 What the lane does NOT assert, and why

It does not assert that the paused child was substituted by its parent during
this campaign. Measured, three consecutive runs, from the lane's own trace:

    initial snapshot written (earliest addressable moment)    T+0 ms
    root prices the mid                                       T+10 ms
    the mid's whole inner campaign, 3 rounds, both children    T+18 .. T+25 ms
    pf_App --command reaches its first publish                T+~500 ms

The window is 25 ms wide and a process needs half a second to reach it. That is
a fixture-scale fact rather than a defect in the control plane, and no ordering
change closes a 20x deficit; closing it with a sleep was out of bounds, so the
assertions stop where the evidence stops. Substitution, relay and re-inclusion
remain proven at unit level and by construction, as N3a left them.

### 10.2 One campaign in this lane; consecutive campaigns on a constellation

This lane runs one campaign. A nested constellation serves consecutive
submissions: a module carrying `cmd_SETUP` that reaches a mid whose upward
machine is not `st_NONE` halts that machine to `st_NONE` and resets the mid's own
reader first, so the mid begins its next inner campaign
(`pf_RmpService_Solver_Manager::manage()`; `spot_updates_runtime.md`). Flat
reuse is `run_reuse.sh`'s.

---

## 11. Still not built

| | Status |
|---|---|
| `isFinal` reflecting solver state on `request_results` | NOT BUILT (N3a follow-up 5) |
| An acknowledgment for `start` / `stop` / `halt` | NOT BUILT -- section 9.3 |
| A master's pause relayed to its subtree | BUILT (pause1, D11, B90) -- section 3.2; lanes `pf_e2e_pf003m_pause_plant`, `pf_e2e_pf003m_pause_line_m` |
| `start` against an update's snapshot | REFUSED (pause1, P-4): `command.start_after_update`, exit 4 -- section 9.3 |
| `start` after an update, against the submission's snapshot | REFUSED AT THE MASTER (seams2, S-6): `command.start_after_update`; the master stays at `st_COMPLETED` and still answers `request_results` -- section 9.3 |
| A second submission to a nested constellation | BROKEN, pre-existing -- finding T1-F9 |
| Substitution/relay proven END TO END | NOT PROVEN -- section 10.1 |
| Re-inclusion of a resumed leaf END TO END | PROVEN (results1, XX-031): `run_nested.sh --pause-when before-submit --pause-target leaf_l --resume-after-ms 2500 --chaos sub2=drop_first_price_samples:1 --service-env rmp2=PF_SUBPROB_REPLY_TIMEOUT_SECONDS=5` -- the resume lands during round 1, `reincludedAtRound = 2`, 10058 published and answering in rounds 2-4 (was `-1` and `round_skipped` to the end). While a block is skipped for a pause the status pump runs at every round boundary (`pf_DecompApp::solveRelaxedAll`), and a resume drained before its pause's substitution exists is held for the next boundary (`resume_held`, `held_resume_applied`) |
