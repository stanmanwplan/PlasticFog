# Spot updates against a running system

Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.

`pf_App --update` applies a `pf.problem_update.v1` document to a constellation
that is already up, and redistributes only what actually changed. This memo is
the record of how it decides what "actually changed" means, what the services do
with the result, and what it deliberately does not do.

```
pf_App --update <update.json> --against <topology.json>
       [--source-root <dir>] [--wait <sec>] [--out <file>]
       [--dry-run [--deep]]
```

---

## 1. The five steps, and why they are in that order

| # | Step | Refuses with |
|---|---|---|
| 1 | Read the snapshot; reload the definition it embeds | 4 |
| 2 | THE RULES, with no DDS entity: `applyUpdate` (the codec's rules) -> the staging rules -> `--deep` when asked -> rebuild both graphs -> compatibility gate -> the republish set. `--dry-run` stops here (s1.4) | 4 |
| 3 | Refresh `runState` from live `PF_SERVICE_STATUS` | -- |
| 4 | `validateUpdateAgainstRuntime`, on a second manager preloaded from the snapshot (the first one committed the update in step 2) | 4 |
| 5 | Interrupt if asked, publish, wait for delivery, snapshot (s1.3) | 6, 9 |

Nothing is published before step 5. Since update1 (review1b Q4) steps 1 and 2
create no DDS entity at all, so a refused update never touches DDS and needs no
InfoRepo to be refused; steps 3 and 4 create a participant (step 3 needs a
reader) and no writer, so an update the running system refuses costs it one
subscription and no traffic.

### 1.3 Success is delivery (update1, D8, DQ-008)

`--update` exits 0, and writes the revision-N+1 snapshot and its
`.problem.json`, ONLY when the selected OverallProblem service -- the one the
snapshot names -- received the update:

1. **The match.** The OVERALL_PROBLEM writer waits for a matched reader in
   `pf_OverallProblem::publish()`, the submission's own 60 s wait, reused. No
   match: exit **6**, `transport.no_match` naming the selected service, nothing
   written.
2. **The acknowledgment.** The write is acknowledged within `--wait`
   (`wait_for_acknowledgments`); else exit **6**,
   `transport.acknowledgment_failed`.
3. **The answer.** The service answers under the update's OWN correlation, the
   campaign's id with an `.upd-<token>` suffix (it names the same campaign; no
   campaign's collector files it): at the end of a distribution that reached
   every module of the SCOPE, ONE `PF_SERVICE_STATUS` record `update.distributed`,
   category `state`, scope `overall`, detail `revision=<n>; modules=<m>` (and the
   stdout line `PF_OVR_UPDATE_DISTRIBUTED`); on any failure its NACK (nack1's
   shapes). `modules` counts the modules of the scope the distribution's walk of
   the graph MET; a scope that names a module the graph does not hold is refused
   (`validation`, `the update's scope names a module ...`), not counted. A NACK's
   category is the one its code names: `transport` for `transport.write_failed`
   and `transport.module_unmatched`, `validation` otherwise. A NACK exits **9**
   with its code under the client's
   `serviceErrors`; no answer within `--wait` exits **6**, `transport.timeout`
   (`phase=update_answer`).

On every failure the snapshot is untouched. The modules are written one by one,
so a failure AFTER the first write leaves the services already written holding
the new revision's modules: the NACK's detail says how many (`written=<k>`),
and for `k > 0` the client says the update is INCOMPLETE -- never "not
delivered" -- and that sending it again brings every service of its scope to
it. Where nothing was written, nothing is; the orderly
departure's report is kept on every path (`PF_UPDATE departure: writers=<n>
acknowledged=<yes|no|timeout|skipped> waited_ms=<n>`; `skipped` is the report's
word for a departure that waits for no acknowledgment, which an update's never
is: it waits, and reads one of the other three). Measured (update1): the service
ended by its pid, exit 6 in the 60 s match wait with `transport.no_match`
naming 1025; `fail_module_publish:4` on the update's first module write, exit 9
in 7 s with `transport.write_failed` -- before update1 that update exited 0 and
wrote the revision-2 snapshot.

### 1.4 The dry stage (update1, review1b Q4)

`pf_App --update <u> --against <t> [--source-root <r>] --dry-run [--deep]` runs
step 2 and stops: it prints the `PF_REPUBLISH_WALK` lines and the set it would
publish as `PF_REPUBLISH_DRY` lines, and exits as a submission's dry run does --
0, or 4 with the refusal codes. No participant, no InfoRepo, no snapshot, no
`--out`; like the submission's dry run it serializes the graph, so the graph
map files appear in the working directory. `--deep` requires `--dry-run`.

### 1.1 Why the runtime state is observed and not read

`<out>.topology.json` is written by `pf_App --problem` and by nothing else
(ruling D11, single writer). Its `runState` values are what was true at the
moment it was written: `setup` for every placed node in the initial revision,
and whatever was heard by completion in the final one. A node is `failed`
there for a transport, solver or validation record of its service; a `data`
record -- `data.stale_revision`, a module of an older revision the service
rightly refused -- is the service working and marks nothing, in the final
snapshot as in the update's own observation (`pf_StatusRecordFailsNode()`).

`validateUpdateAgainstRuntime`'s rules U1 through U4 all turn on the question
"does this subtree hold a `Solving` or `Paused` node". Answering that from the
file means answering it about a photograph. So the file supplies the SHAPE --
nodes, placements, the embedded definition, and the OverallProblem service --
and a short passive listen on `PF_SERVICE_STATUS` supplies the STATE. The window
is 2 seconds, tunable with `PF_UPDATE_OBSERVE_MS`.

`pf_Child_Status_Listener` is reused verbatim for this. It was built in N3b for
the RMP service, and its shape fits: it decodes `PF_SERVICE_STATUS`, drops the
reader's own service id, and hands back `originServiceId`, `category`, `code`
and `scope` -- exactly the tuple the node mapping needs. The one thing it exists
for that does not apply application-side is the arrival hook, which wakes a
parent asleep on a reply slot; there is no reply table here and the hook is
simply not set.

**Silence is not idleness.** A node nothing was heard from keeps the file's
state rather than being demoted to `Unknown`. `PF_SERVICE_STATUS` is a report of
EVENTS -- a service that is quietly solving publishes nothing -- so treating "no
record" as evidence of quiescence would let an update through precisely when the
system was busiest.

Both readings are printed, `file runStates` and `live runStates`, because the
difference between them is the entire argument for taking the second one.

### 1.2 The compatibility gate is not optional on this path

An update rebuilds the graph through `pf_ProblemGraph_Builder` and passes it
through the same `compatibleWithCurrentRuntime` refusal a submission does. An
update may not smuggle in a feature the runtime refuses: reaching
`applyUpdate` instead of `submitFile` must not make anything executable that was
not. `tests/fixtures/pf003m/update_smuggle.json` is the standing proof -- it
adds a second entry to `execution.results.returnScopes`, which the builder marks
incompatible, and it exits 4 with the note printed after the update has already
validated and committed against the running system and before anything is
published.

---

## 2. The walk-up rule

> The minimal republish set is every module of every DIRECTLY AFFECTED node,
> plus every ANCESTOR master whose generated content actually differs from the
> previous revision's. The walk goes up one boundary at a time and STOPS at the
> first ancestor whose content is identical.

### 2.1 Directly affected

The commit's `ChangeSet` names nodes when the topology changed and names MODELS
and DATA when a resource changed. A resource change is a node change only for
the nodes actually bound to it, so `directlyAffectedNodes()` resolves
`affectedModelIds` and `affectedDataIds` through each node's service bindings.
A coefficient edited in a model that one leaf uses must not redistribute a
hierarchy. A changed boundary counts for both nodes it joins.

### 2.1a A policy change republishes its executor (update1, XX-029)

A child's `solver.speculation` and `solver.guarantee.certification` blocks are
DECLARED on the child and EXECUTED by its parent: the builder mirrors them onto
the PARENT's module (`pf.solver.speculation.<child service id>.*` and
`pf.solver.guarantee.certification.<child service id>.*`; the speculation and
certification policy mirrors in `pf_ProblemGraph_Builder.cpp`). Those are the
only child attribute blocks a parent's acting stamps read. A policy is not
compiled, so "content" (s2.2) never saw it, and a policy-only update republished
the child and spared the parent: the two ends ran different policies. Since
update1 the walk-up compares, beside the content, every attribute of the
ancestor's module under those two prefixes (`executorStampsOf()`,
`pf_RepublishSet.h`); an ancestor whose content is identical and whose stamps
differ is in the set with reason `policy_changed`, printed as
`INCLUDED '<parent>': its generated content is byte-identical and the policy it
executes for its children differs ... [policy stamps <a> -> <b> bytes]`, and the
walk goes on above it on the same two tests. The builder is unchanged: it
already stamps a republished parent from the updated definition.

### 2.2 Content, and what "a master's content" is

The comparison is a byte comparison of GENERATED text, made by building the
graph TWICE -- once from the definition the snapshot embeds and once from the
committed one -- and comparing per node. A rule that predicted the answer from
the change set would be a second implementation of the generator and would be
wrong the first time the generator changed.

A master's content is **not** its own model file. Its Zimpl campaign is
assembled by the distribution service from three sources:

1. the master's own model, plus the sub-half stub a mid carries for its parent;
2. the source of every child it prices, materialized as the files its `include`
   lines name;
3. every data collection those children carry.

That is the text the receiving RMP service writes to disk and compiles. This
matters in the direction that bites: **a coefficient edited in one child's data
changes what the parent compiles while leaving the parent's own file
byte-identical.** Comparing the master's own model alone would spare a master
that is now holding a stale model. The first implementation here did exactly
that, and the lane caught it -- the walk stopped at `line_m` with
`[14466 -> 14466 bytes]` when it should have gone one level further.

Two smaller rules fall out of the same reasoning:

* **Each graph is read against its OWN definition.** Reading the previous
  graph's data attachments out of the new definition compares the new content
  against itself, and every ancestor looks unchanged. This was also measured,
  from the other direction, before it was fixed.
* **Per-service-id collections are excluded.** Their content is generated from
  the resolved placements, not from the resource, so it cannot differ between
  two revisions of one running constellation.

The byte counts are printed on every `PF_REPUBLISH_WALK` line, including the
`STOPPED` lines. "Identical" is the decision that SPARES a service, and two
empty strings compare equal -- so an operator has to be able to see that both
sides were actually built.

### 2.3 Why stopping at the first identical ancestor is safe

An ancestor's content can only change through the stub, source or data of a
child that changed. If a parent's generated content is byte-identical, then
nothing it contributes to ITS parent changed either, so no ancestor above it can
differ. The walk is therefore not a heuristic cut-off; it is the point past
which the answer is known.

### 2.4 The lane's worked example

`tests/fixtures/pf003m/update_c2.json` replaces the `inner_choices` data
resource's file source with an inline copy in which only child 10038's rows
differ. The resulting set, from the lane's own log lines:

| Level | Node | Module role | In the set? | Why |
|---|---|---|---|---|
| 2 | `cell_c2` | `subprob_module` | YES | bound to the changed resource |
| 2 | `cell_c1` | `subprob_module` | YES | bound to the same resource; the update replaces the whole resource, so C1's copy is regenerated even though its rows are byte-identical |
| 1 | `line_m` | `mid_rmp_module` | YES | walk-up: a mid compiles its children's sources and data, so what M compiles changed |
| 0 | `plant` | `rmp_module` | **NO** | walk-up STOPPED: the root's generated content is byte-identical at 8165 bytes |

`PF_REPUBLISH_COUNT 3`. The root is spared **by the content rule and by nothing
else** -- it is not special-cased in either direction. An update that altered
the root's stub for one of its children would redistribute the root, and the
same four lines would say so.

The honest caveat is in row two: `cell_c1` is in the set because the update
replaces a resource both children share. A change genuinely confined to one leaf
would leave C1 out. Narrowing that is a question about how updates are
AUTHORED -- per-node data resources rather than shared ones -- not about the
walk-up, which is already exact.

---

## 3. The interrupt matrix

| `update.interrupt` | `requiresSolveInterrupt` | What happens |
|---|---|---|
| `always` | either | `cmd_HALT` to the affected subtree's masters, settle, then publish |
| `auto` | true | as `always` |
| `auto` | false | publish; the services defer per section 4 |
| `never` | either | publish; the services defer per section 4 |

`cmd_HALT` has carried no lifecycle report since 2021 -- the same gap
`docs/design/control_plane.md` records for `start`/`stop`/`halt` -- so the halt
path waits a bounded settling window and says on stdout that the publish is what
was confirmed, not the effect. It does not claim to have collected an
acknowledgment the runtime does not send. Giving those three verbs an
acknowledgment remains the standing follow-up; when it lands, this is the
second caller that should wait on it.

**What `never` promises.** Not that any particular service will be caught
mid-solve and defer -- whether a service has work outstanding when the modules
land is a race. What it promises is that the update will not STOP the campaign
it lands in: no `cmd_HALT` is published, and the running solve reaches its
oracle. That is what the lane asserts, and it asserts it as ordering: the update
ran to completion while solve 1 was still running, and solve 1 exited 0 at 5.0.

---

## 4. Adoption at the services, and `StaleRevision`

Every module published from a graph is stamped `pf.problem_revision` by the
distribution service, from the `REV` option the app puts on the
`OVERALL_PROBLEM`. Ordinary submissions carry it too -- without that, a fresh
constellation would hold no revision and the FIRST update would have nothing to
be newer than.

Both managers apply the same three rules, because a service that answered the
question differently depending on its role would make an update's outcome depend
on where in the hierarchy it landed. A revision counts ONE problem's
definitions, so since admit5 (19.B43; B120) the rules apply within one problem
id: each manager keeps the `pf.problem_id` of the module whose revision it holds
beside that revision, compares only where the arriving id and the held one are
both present and equal, and otherwise takes the path a revision of 0 takes (no
comparison) and stores both at the adoption. Within one id every outcome below
is the one it was.

**Lower than the revision held -> rejected AS DATA.** `PF_SERVICE_STATUS`
category `Data`, code `data.stale_revision`. Never adopted, never fatal, never a
NACK. A module that lost a race is a fact about the input, not a fault, and the
service goes on serving what it already holds. A revision of 0 on either side
disables the comparison entirely, so every pre-N4 submission behaves exactly as
it did.

**Higher while a solve is active -> held, and the VERB goes through the
machine's own deferred `cmd_UPDATE` rows.** `cmd_SETUP` has exactly one row in
the frozen CSV and it leaves `st_NONE`, so applying a module mid-solve would be
refused; halting instead is precisely what `interrupt=never` said not to do. The
rows relied on are:

* **row 21** -- `rf_RmpSolverStateMachine, st_SENDING_REDUCED_COSTS, cmd_UPDATE
  -> queue_until_waiting_subprob_solution`
* **row 56** -- `rf_SubprobSolverStateMachine, st_SENDING_SUBPROB_SOLUTION,
  cmd_UPDATE -> queue_until_waiting_reduced_costs`

No row was added to the fixture. The verb is dispatched ONLY from a state that
has a row for it: `cmd_UPDATE` has none out of `st_RUNNING_SOLVER`, and
dispatching it there would emit a `state.command_rejected` for a command the
manager should never have sent. The held module simply waits instead and is
adopted at the same release point either way.

AT A RESOURCE LEAF an update's module (the `pf.update.republished_children` mark,
admit4) is adopted on arrival when the leaf is idle. AT A BUSY BENDERS
CONSTELLATION it is REFUSED (admit6, 19.B44; B124; the owner's refusal of
2026-10-09): a resource leaf that holds modules of submissions queued behind the
campaign it serves, and a resource root that was offered the update's master
module while a submission waited in its admission book, print `PF_UPDATE refused
service=<id> revision=<n> reason=queued_submissions`, log the readiness record
`outcome=module_refused`, and free the module -- no deferral, no slot, nothing
published, no exit of the updater changed: it waits for `update.distributed`
alone and exits 0, and the update is applied again after the campaigns.
Measured: before it, the update applied while the root held campaign 2 with
campaign 3 queued was adopted by robot A on arrival, campaign 2 answered
`optimal 42.0` where its definition gives 40.0 and campaign 3 ended exit 9
(robot A stale); after it the root and robot A refuse it and campaigns 1 to 3
answer 40.0 (`pf_e2e_pf004b_update_during_burst`). A resource leaf whose queue
is empty cannot tell a running campaign from an ended one (a campaign that ends
normally sends a resource leaf nothing -- admit5's measurement), so it refuses a
selective update of its module while it holds an adopted campaign its parent
has not ended with `cmd_ABANDON` (`PF_UPDATE refused ...
reason=resource_campaign_not_ended`; benders_binding.md s6.1); a full
submission, or an update after an explicit abandon, is adopted. A campaign-end
signal to resource leaves (the wire, after 19.D5) would let an update follow a
normal end.

**Higher while idle -> adopted at once**, on the durable-re-entry path a second
submission already takes: `cmd_HALT` to `st_NONE`, then the module's own
`cmd_SETUP`.

**Higher, at a LEAF that serves a campaign -> held to the campaign's end
(pause1, P-3; ident2 Q1).** A leaf's quiescence is between two requests, and its
campaign is its module's token (a leaf module carries no `CID`), so "idle" above
used to let a leaf adopt an update's module in the middle of the campaign it was
answering: its next requests were then another campaign's
(`pricing.foreign_submission`), the master timed out, and the campaign was lost
to a redistribution that was never meant to change what it solves (measured on
pf003m with the update landed inside campaign 2 while the root was paused:
campaign 2 exit 3; campaign 3 then `transport.children_not_ready`). A leaf that
has adopted a campaign now holds a module of a later revision under another
token (`PF_UPDATE held service=<id> revision=<n> module=<id> campaign=<served>
held=<token>`; `state.module_adopted` `outcome=module_held` in its stream),
answers every request of the campaign it serves with the module that campaign is
priced against, and adopts the held module at its campaign boundary: the first
request under the held module's token -- the price listener's `judge()` names it
(`pf_PriceWatermark::hold()`, `takeBoundary()`), and the module is adopted before
that request is answered (`PF_UPDATE campaign_boundary ... boundary=request
iteration=<n>`) -- or the campaign's abandon (`boundary=abandon`), the only
terminal a leaf observes. Its readiness record goes out when it is held, so a
master that waits for this leaf before its first request is not left waiting on
the request that would release it. A module that is not a later revision -- a
submission's, the committed definition resubmitted -- supersedes a held one,
which is discarded with one line (`PF_UPDATE discarded ... superseded_by=<token>
superseded_revision=<n>`), and is adopted as before; the mid's own deferred
adoption (at `st_COMPLETED`) is unchanged, and a resource leaf, whose requests
are no price samples, never holds an UPDATE's module (since admit3 it holds a
queued submission's module of the revision it serves until its parent's
release: readiness_barrier.md). Since admit4 the leaf modules an update
republishes carry the update's attribute, `pf.update.republished_children`
with the empty list `-`, stamped by the OverallProblem service on every
subproblem module it publishes for an update (a distribution that carries a
scope). A PRICE leaf does not read it: a module of a later revision that
reaches a leaf still in an earlier campaign -- an update's or a submission's
alike -- is held the same way, its readiness record at once, until its first
request. A RESOURCE leaf does: it adopts a marked module on arrival and holds
an unmarked later-revision module of another submission to its parent's
release (readiness_barrier.md).

### 4.1 Where the release happens, and what "idle" means

A held module is adopted in `onStateEntered()` at the deferred queue's OWN
release points -- `st_COMPLETED`, `st_NONE`, `st_WAITING_COSTS`,
`st_WAITING_PRICES` -- and nowhere else. Restricting it to the first two was
measured to strand every leaf in the lane: a subproblem parked between campaigns
never reaches `st_COMPLETED`.

That measurement also corrected `solveIsActive()` on the subproblem side, which
is now spelled as the ACTIVE states rather than as the complement of the idle
ones:

* subproblem: active iff `st_RUNNING_SOLVER` or `st_SENDING_SUBPROB_SOLUTION`.
  A leaf's resting state is `st_WAITING_REDUCED_COSTS`, not `st_READY`, and
  treating rest as work made three subproblems defer modules that nothing would
  ever release.
* master: active iff not `st_NONE`, `st_READY` or `st_COMPLETED`.

### 4.2 One widened guard

The RMP's durable-re-entry halt was gated on `st_COMPLETED`, because a second
SUBMISSION was the only way it could be reached and a submission always follows
a completed solve. A spot update reaches it from `st_READY` as well -- a module
republished to a master that was set up and not yet asked to solve -- and
`cmd_SETUP` has no row out of `st_READY` either, so the narrow guard let the
module through to be refused with `state.command_rejected`. It is now `!=
st_NONE`, which is what the subproblem side already did, and which composes two
existing rows rather than inventing one.

### 4.3 An update republishes and does not solve (SEAM-1a, B69)

`pf_App --update` builds its graph with `attachSolveCommand = false`
(`pf_ProblemGraph_BuildOptions`): every republished module keeps the `cmd_SETUP`
that adopts it, a master's RT/CID ride on that `cmd_SETUP`, and no master is
handed a `cmd_SOLVE`. Until SEAM-1a the update used the submission's build
options, so a republished MASTER carried a `cmd_SOLVE` and, once it had adopted,
ran a campaign nobody asked for: its envelope went to an updater that had already
exited, under the correlation id the next submission of the same revision reuses
(pf004b-upd measured it: an orphan `Published OVERALL_RESULTS ... @r2` between the
update's adoption and the second submission's). On a resource topology the root
is in the set for every child edit (AF-011's fix); on a price topology it is
whenever the walk-up reaches a master -- V2's walk stops at a mid, which is why
that lane never showed it. A second campaign on the revised definition is a
SUBMISSION of the committed definition, which is what both update lanes do. This
memo said nothing either way before; `assert_resource_update.sh` now asserts the
rule.

THE ID AN UPDATE CARRIES (ident1, B69's note). Until ident1 the update minted its
correlation id from the REVISED definition with the per-process counter at 1 --
the very id the next submission of that revision minted, which is how the orphan
campaign above reached a stranger. The correlation id now names one submission
(its last field is the submission token, docs/design/control_plane.md s9.8), so
an update does not mint one: it reads the id the submission recorded in the
snapshot it is applied against (`--against`), stamps it on its `cmd_HALT`, its
`cmd_UPDATE` and its republished modules (with the update's own token), and
records the same id in the snapshot it writes. "A resubmission reuses the
correlation id" now means exactly this: an UPDATE reuses the RECORDED id and keeps
addressing the campaign it updates; a new SUBMISSION of the committed definition
is a new campaign with a new id. Measured on `run_nested.sh --update-lane`: the
update's republished mid module (revision 2) carries the first campaign's id,
and the second submission's modules their own. A snapshot that records no id
(pre-N4) falls back to the old recomputation.

---

## 5. Finding T1-F9: the mid did not re-arm

**Symptom.** A nested constellation served exactly ONE submission. On the
second, `pf_App` exited 3 after its full results deadline. Flat reuse
(`run_reuse.sh`) was green throughout, so the defect was mid-specific.

**Mechanism.** Two pieces of carried-over state on the mid's upward face, both
of which a LEAF subproblem service already clears at the same point --
`pf_SubprobService_Solver_Manager::manage()`, the block guarded on
`carriesSetupCommand`:

1. **The iteration watermark.** `pf_ReducedCosts_Listener` keeps the highest
   accepted `iterCount` per correlation key and drops anything not newer
   (`pf_ReducedCosts_Listener.cpp:124-170`). A new campaign restarts the RMP's
   counter from a low value, so campaign 2's first price set is "not newer" than
   campaign 1's last and is discarded IN THE LISTENER, before the event queue.
   The mid owns a second `pf_Utilize_ReducedCosts`
   (`m_MidUtilizeReducedCosts_ptr`, created in `ensureMidFaces`), and
   `resetIterationWatermarks()` was never called on it. The observable was a
   single `transport.stale_reply` record on the mid's stream -- "Discarded a
   stale set of price variables" -- and nothing else at all.
2. **The second machine.** It sits in `st_WAITING_REDUCED_COSTS` after a
   campaign, and the `cmd_SETUP` mirrored onto it in `manage()` was guarded on
   `st_NONE`, so it was silently skipped on every submission after the first --
   leaving the face set up against the previous module's artifacts and
   `m_MidRequest` holding the previous campaign's keys.

`pf_Utilize_ReducedCosts.h` predicted the failure exactly, in the doc comment on
`resetIterationWatermarks()`: "the subproblem then answers nothing and the RMP
waits out its reply timeout."

**Fix.** `pf_RmpService_Solver_Manager::manage()`, immediately after the master
half's durable-re-entry halt: when a module carrying `cmd_SETUP` arrives at a
mid whose upward machine is not `st_NONE`, dispatch `cmd_HALT` to that machine
and call `resetIterationWatermarks()` on the mid's own reader. `cmd_HALT` is
legal from every subproblem state in the frozen CSV (`halt_to_idle -> st_NONE`)
and its action already clears `m_HaveMidRequest`, so the route back is the
machine's own and no row was invented. The existing `st_NONE`-guarded
`cmd_SETUP` then fires naturally.

**What is deliberately NOT rebuilt.** The DDS entities. The reader, the filtered
topic and the writer are addressed by this service's id, which does not change
between submissions, and tearing them down would drop the association with a
parent that is already publishing. `m_MidFacesReady` stays true, and the lane
asserts `PF_MID_FACES` exactly once across both campaigns.

**Proof.** `run_nested.sh --command-variant 1 --pause-when never` was the
diagnostic that named the finding; it is now the standing guard. Two consecutive
campaigns on one constellation, both at the 5.0 oracle, both with full
participation at both boundaries, counted per campaign so a second campaign that
priced nothing over the wire cannot pass by inheriting the first's numbers.
Before: campaign 2 exit 3, mid began 1 inner campaign, C1 and C2 published 3
replies each. After: campaign 2 exit 0, mid began 2, C1 and C2 published 6 each,
63s of timeout replaced by a 3s run.

---

## 6. The single-writer caveat, and its successor

`<out>.topology.json` has exactly one writer, `pf_App` (ruling D11). `--update`
does not change that -- it is the same process writing the same artifact -- but
it does make the constraint visible in a way a submission never did:

* The snapshot and the committed definition are written **only after
  distribution succeeds**. A snapshot naming a revision that never reached the
  wire would aim the next update at a system that does not exist.
* An update writes a definition document beside its snapshot
  (`<out>.problem.json`), because a patch is not something the next submission
  can be handed. Without it the definition at the new revision would exist only
  inside the updating process, and the file on disk would still describe the old
  one.
* **A snapshot never replaces a later revision of its own campaign.** The
  update's snapshot goes, by default, to the file the submission named, while
  the submitter is still waiting for its answer. When the answer arrives the
  submitter writes its final snapshot -- of the revision IT submitted. Where
  the file already records the same campaign (the same correlation id, the
  same problem) at a later revision, that write is withheld and says so
  (`pf_RuntimeTopology::writeFileUnlessNewer()`): the next command or update
  aims at what the constellation runs. A snapshot of another campaign is
  replaced as before (`pf_SnapshotNeverReplacesNewerRevision`). Snapshot
  writers use one interprocess lock for this output path. An updater chooses
  the standing snapshot and writes its embedded definition while holding
  that same lock, so a delayed writer cannot restore an older companion.
  The two files are not one atomic filesystem commit: after an interrupted
  pair write, recover the companion from the snapshot's embedded definition.
  This lock coordinates writes to one shared output path; it does not
  arbitrate model revisions or publication across clients.
* **An update places a role where the updated definition places it.** A role
  the registry resolved at submission keeps the services the snapshot
  recorded (an update does not ask the registry again). A role with an
  explicit placement is the definition's own ids, changed by this update or
  not: the modules the update publishes, the children a republished master
  is told to wait for, the snapshot it writes and the commands that later
  follow that snapshot all name the same services
  (`pf_PlacementsAnUpdateKeeps()`, `pf_UpdatedExplicitPlacementIsTheSnapshots`).
  An interrupting update's HALT still goes to the services the campaign was
  running on, which are the snapshot's.
* **A file the update was to write and could not is exit 14.** The update WAS
  distributed; without its snapshot or its definition the next invocation
  would aim at the revision before it (`exit_OutputNotWritten`, in place of an
  exit 0 only).
* Two operators updating the same constellation from two machines will each hold
  their own snapshot and each write their own. Optimistic concurrency catches
  the second one AT THE MANAGER -- `baseRevision` will not match -- so nothing
  incoherent is published. What it does not do is give the loser a way to
  refresh: they must re-read a snapshot they did not write.

**The roadmap successor** is a runtime-owned revision authority: the
constellation itself, rather than a file beside a results document, answering
"what revision are you running". Two things then become possible that are not
possible now -- an update issued without any snapshot at all, and a stale
revision refused before it is published rather than at each service after it is.
The `pf.problem_revision` stamp and the `data.stale_revision` rejection are the
half of that which exists today: every service already knows its own revision
and already refuses to go backwards. What is missing is a place to ask them all
at once.

---

### 4.4 A selective update keeps the siblings ready (update1, SY-008, D7)

A master that adopts an update's module re-keys its readiness under the
update's token (docs/design/readiness_barrier.md s4), and a child the update did
not republish never re-reports. Since update1 `pf_App --update` stamps every
republished master with `pf.update.republished_children` (the service ids of
its children the update republished) and `pf.update.children` (all of its
children), each a `|`-separated list or `-`; the master's adoption keeps every
unrepublished child's entry under the token it had and counts it ready
(`PF_READINESS_RETAINED ... retained_child=<id>`), so its next inner solve
does not wait out the window for a sibling that will never report.

**`start` after a selective update is not a supported substitute for a full
resubmission (D7).** An update republishes and does not solve (s4.3); the
supported way to run the updated definition is to SUBMIT the `.problem.json`
the update wrote. Since pause1 (P-4, update1 Q5) `pf_App --command start
--against <the update's snapshot>` is refused before any DDS entity:
`command.start_after_update`, exit 4 (an update's snapshot records the campaign
it updated, whose id was minted for another revision and content than the
snapshot's own; docs/design/control_plane.md s9.3). Measured before the refusal:
the root reran its held module (`rerun_previous_problem`) under the updated
campaign's id, the updated leaves dropped the rerun's requests (as another
campaign's at 1aee865, as stale with the leaf's hold), the root's
`transport.timeout` on the mid after 54 s and `status=error`, and the next full
resubmission `error` exit 9 (`transport.children_not_ready`).

### 4.5 What adopting a revision costs at the node

A service that adopts a republished module sets up from it as it would from a
submission, and the seam then makes the module's model. A revision whose
data changes only costs, bounds or right-hand sides at that node is applied
to the model the node already holds, in place. The patched model is byte for
byte the model a compile would make, so the solve after it cannot tell the
difference. A revision that changes anything else at the node compiles, as
before. The rules, the classes and what makes a revision structural are in
`pf_zimpl_seam.md`, section 7.

Either way the node holds the new revision and stamps it as it always has:
the adoption line `PF_UPDATE adopted service=<id> revision=<n>` is unchanged.
The model record beside it says how the model was made:

```
PF_ZIMPL revision role=<rmp|subprob> revision=<n> outcome=<patched|unchanged|cached|recompiled> class=<c> ... patchMs=<t> totalMs=<t> reason="<why>"
```

In the nested lane, `update_c2.json` changes inner costs. The cell and the
mid above it patch their models at revision 2, and the root, which reads none
of those costs, keeps its model. `assert_nested_upd.sh` checks four things:
- each of the two changed nodes patched its model;
- no node recompiled;
- the services still adopted revision 2;
- after the stale, the mismatched and the smuggling documents were refused,
  no node made a model past revision 2.

## 7. What this pass does NOT do

* **No per-node data resources.** Section 2.4's caveat: an update to a shared
  resource redistributes every node bound to it, correctly and more widely than
  an operator might expect.
* **No acknowledgment for `cmd_HALT`**, so `interrupt=always` confirms a
  publish rather than an effect. Carried from N3b.
* **The deferral is proven at unit level, not end to end.** Whether a service is
  caught mid-solve by an arriving module is a race that this fixture's timescale
  does not let a lane win -- the same measured deficit `assert_nested_cmd.sh`
  records for the pause. `tests/unit/pf_SolverStateMachine_Tests.cpp` asserts the
  chain at the level where it is decided: the row defers, the tag releases, the
  released command comes back with its payload, and `cmd_HALT` then `cmd_SETUP`
  are both legal at the point the manager re-enters.
* **No re-resolution of placements.** An update addresses the services already
  running; asking the registry again could legitimately return a different
  answer and silently move the problem to a different constellation. The
  OverallProblem service is read back from the snapshot for the same reason.
