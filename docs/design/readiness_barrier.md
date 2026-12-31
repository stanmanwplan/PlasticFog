# The readiness barrier

Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.

The tree's record of the barrier the seams memo set for S1 and S3 (seamd s3,
owner ruling Q2), as SEAM-1c landed it and SEAM-1d keyed it exactly (B73). It
closes B63 and closes B48 for the hang. Code: `pf_ReadinessTable.h` (header-only; the table), the RMP manager
(`pf_RmpService_Solver_Manager`: the hook, the wait, the mid's record),
`pf_DecompApp` (the price path's wait and the readiness window), the
subproblem manager (the leaf's record); unit test
`tests/unit/pf_ReadinessTable_Tests.cpp` (ctest `pf_ReadinessTable`).

## 1. The problem

B63 and B48 are one shape: the root publishes a campaign's round 1 before it
knows its children can receive it. In B63 the mid had not adopted the new
module yet -- the module and the prices travel on two topics with no ordering
between them -- so the mid's stale-price guard discarded the prices against the
previous campaign's watermark (`transport.stale_reply ... got_iteration=1;
last_accepted_iteration=7`). In B48 the TCP association was not up, so the
sample was never delivered. Both ended as a 300 s wait and a hang that named
nothing (application exit 3).

## 2. The rule

A master does not publish a campaign's first prices (or its first allocation)
until every child of the campaign has said it adopted the campaign's module,
and a child that does not say so inside the readiness window fails the campaign
with a named error that lists it.

## 3. The record

A child publishes ONE `PF_SERVICE_STATUS` record where it adopts a module:

| field | value |
|---|---|
| `category` | `state` |
| `code` | `state.module_adopted` |
| `scope` | `subproblem:<its own service id>` |
| `originServiceId` | its own service id |
| `recipient` | 0 (the masters' child-status reader is not filtered on it) |
| `iterCount` | 0 |
| `detail` | `module_id=<id>; revision=<pf.problem_revision>[; correlation_id=<cid>][; submission=<pf.submission>]; host=<hostname>` |

Since net4b (19.D5, NB4-7 (2)) the detail ends with `host=<the child's hostname>`
(`gethostname()`, `unknown` when it cannot be read; `pf_PeerHostName()`,
pf_PeerLiveness.h). The master keeps it per child id and writes `host=<h>` on
`transport.children_not_ready`, `transport.timeout` and `transport.peer_lost`
(`unknown` before any record of that child). `parseDetail()` reads the fields it
knows and ignores the rest, so a child of an older build is noted as before.

Where each child publishes it:

- **a leaf**: at the end of a successful `setupSubprob()` -- after the module is
  registered and prepared, and after `manage()` reset the campaign boundary's
  watermark -- on both paradigms (a resource child's `setupResourceSubproblem()`
  path too). A subproblem module carries no correlation id
  (`pf_ProblemGraph_Builder` gives RT and CID to master roles only), so a leaf's
  record carries the revision and the module's submission token.
- **a mid**: at the end of `manage()`, once the module's `cmd_SETUP` has reached
  both of its machines: `setupRmp()` adopted it (first adoption: its
  `!foundRmpModule` branch; replacement: "Retiring the previous RMP module at
  quiescence and adopting its replacement"), the upward face's watermark was
  reset, and the face took its mirrored `cmd_SETUP`. A mid's module is a master
  role's, so its record carries the correlation id and the submission token too. A mid does NOT relay its
  children's readiness records: they answer its own wait, not its parent's.

The writer is the service's shared `pf_ServiceStatus_Writer`, as it is. Its
readers match at startup, long before any adoption.

The application's status reader drops `state.module_adopted`: it is a
handshake inside the constellation, not a service error and not an account of
the application's campaign, so no document or stream the application writes
changes.

### 3.1 Membership before the note; the idle drain and the bound (seams2, 19.B18; DQ-005)

`PF_SERVICE_STATUS` is a broadcast channel, so every master hears every
readiness record on its domain -- its grandchildren's, a sibling subtree's,
another constellation's. Until seams2 the child-status listener queued every
record not its own, the readiness hook noted every one (one table entry per
distinct token), and nothing drained the queue while the master was idle:
natively 10,000 foreign tokens left `distinct_retained=10000` at an idle table,
and live 10,000 foreign `state.module_adopted` records grew an idle pf004b
root's RSS by 5.9 MB with every one noted. Now:

- **Membership.** A master learns its children from every module it receives,
  as the module ARRIVES -- on the RMP listener's thread, before it is queued for
  main (`pf_Utilize_Rmp`'s arrival observer -> the manager's `admitChildren()`):
  the module's associated subproblem services, the block map's children and a
  resource master's alike. Membership only grows; a child of an earlier module
  stays one.
- **The table notes only a member** (`pf_ReadinessTable::note()` returns false,
  keeps nothing and counts the refusal for any other service; `adopt()` leaves
  no non-member entry). Only a member's record marks the campaign's arrival
  (W-4); a grandchild's no longer does, which starts a root's clock a few
  milliseconds later (V10: the root's first wait at elapsed 10 ms, was 12).
- **The listener's gate.** On a master (`gateOnMembership()`, set before its
  reader exists) a record whose origin is not a member is HELD -- at most 256,
  each at most 30 s -- and offered to nothing; when `admitChildren()` names its
  origin it is released into the queue and the hook in arrival order (modules
  go out deepest-first, so a child can report before its master's module has
  arrived; the record is not lost). A held record evicted past the bound or aged
  out is DROPPED and counted. The application's reader sets no gate.
- **The bound.** The listener's queue holds at most 1024 records; one past it
  drops the oldest (one line the first time, `PF_CHILD_STATUS pending_bound=1024
  reached ...`, a count after).
- **The idle drain.** The idle loop runs the listener's `idleDrain()` beside
  the controls' and the mid requests' drains: the hold ages out, and the counts
  are reported when they moved, at most every 10 s --
  `PF_CHILD_STATUS dropped_foreign=<n> held=<n> pending=<n> pending_dropped=<n>
  members=<n>` -- never once per record. A child's own records stay queued for
  the next campaign's drain, as they always were (SY-020's other half, leftover
  records, is DQ-006's).

Measured: the native seam retains 0 (idle and after `adopt("never-seen")`);
the live flood (`tests/tools/status_flood/`, 10,000 records from service 999 at
pf004b's idle root after campaign 1) leaves the queue at 2 (the root's own
children's records) and the hold at its bound, `dropped_foreign=9744 held=256
pending=2 members=2` ten seconds after the flood, no foreign record noted, and
campaign 2 `optimal 40.0`. The root's RSS is NOT flat: it still grows about
1.15 MB per 10,000 foreign records, linearly over six consecutive floods (88,704
-> 95,872 kB), about 115 bytes a record against about 590 before seams2; the
memory is reachable (LeakSanitizer is clean at the service's exit) and the
mechanism is not attributed (B98, OPEN).

Attributed by admit1 (19.B20; B98 stays OPEN, the fix outside this plane). A
heap profile of the root under ten floods (ASan's live-heap report, taken
through gdb at floods 0, 4 and 10) shows the root's live allocations nearly
flat: +108 kB over floods 0 to 4 (the listener's hold filling to its bound of
256, `pf_Child_Status_Listener::HeldRecord`, and the flood connections' OpenDDS
allocators) and +52 kB over floods 4 to 10, about 9 kB per flood, whose growing
context is OpenDDS's own built-in Topic reader
(`DataReaderImpl::update_lookup_maps` under
`DataReaderImpl_T<DDS::TopicBuiltinTopicData>`). The RSS rise is the allocator's:
the same floods with the root under one malloc arena and a 128 kB trim
threshold rise 3.4 MB over three floods and are then flat (92,300 -> 92,272 kB
over floods 4 to 10), against +128 kB per flood at glibc's defaults
(deployment_supervisor.md s9). THE FLOOD LANE (admit1, A-4):
`pf_e2e_pf004b_status_flood` runs the tool between pf004b's two campaigns
through `run_resource.sh --between-campaigns` and asserts the counters --
`dropped_foreign + held` accounts for all 10,000, `pending_dropped=0`,
`members=2` -- and campaign 2 `optimal 40.0`; the RSS is reported, not
asserted.

## 4. The key: the submission

THE KEY IS EXACT (SEAM-1d, B73). `pf_App` mints one SUBMISSION TOKEN per
submission and one per update -- 64 random bits in hex
(`makeSubmissionToken()` in `pf_Submit_Flow.cpp`) -- and passes it to the builder
(`pf_ProblemGraph_BuildOptions::submissionToken`), which stamps it on EVERY module
it makes, a master's, a leaf's and a data module's, as the attribute
`pf.submission` (`pf_ReadinessTable::submissionAttribute()`), exactly as
`pf.problem_revision` travels: a module attribute, carried through the
OverallProblem service's copy of each module (the RMP module's attributes as
built; the subproblem module's re-built publication copy carries every builder
attribute, N5b T1-F10), so no IDL change. An update's republished modules carry
the update's own token; a module the update does not republish keeps the token it
had, and the next submission republishes every module under a new one. The
comparison graph an update builds is not published and carries none.

THE RETAINED ENTRIES (update1, SY-008, D7). A master that adopts an update's
module waits under the update's token, and a child the update did NOT
republish never re-reports -- it keeps serving the module it holds. So
`pf_App --update` stamps every republished master with
`pf.update.republished_children` and `pf.update.children` (service ids,
`|`-separated, `-` when empty; `pf_ReadinessTable::republishedOf()`), and the
master's adoption (`adopt(submission, republished)`, the one call site in
`setupRmp()`) keeps every entry of each of ITS children the update did not
republish, under the token it had, and counts that child ready under the new
token (`PF_READINESS_RETAINED submission=<new> retained_child=<id>
token=<old>`); a republished child is waited for under the new token as before,
and a record of a service that is not this master's child is dropped as
before. A module without the attributes (every submission) retains nothing.
Before update1 the table's case `note(401,"old") note(402,"old")
adopt("update") note(401,"update")` left 402 missing
(`selective_update missing_count=1 missing_child=402`), and a mid's next inner
solve after a selective update waited out its window for the unrepublished
sibling (`transport.children_not_ready`).

AN ADOPTION INSIDE A CAMPAIGN (update2, B102; a root's adoption of an update,
which is always after its campaign, follows the same rules since update2b --
control_plane.md s9.2). When a mid adopts an update's
module while it serves a campaign (its quiescent point falls between two of its
parent's requests), the table is keyed as above -- the update's token, the
unrepublished children retained under the campaign's (`PF_READINESS_RETAINED
... token=<the campaign's>`), a republished child ready on the record it
published when it held the update's module -- and nothing in the table
changed: the readiness wait passed at once in every measured run, before and
after update2. What the mid keeps is the CAMPAIGN it serves, read from its
module's `CID` (an update's module carries the running campaign's): its price
iteration and its campaign clock (mid_node_runtime.md, "The mid keeps its
campaign across an in-campaign adoption"). The child-status listener's
`dropped_foreign` counts records of services that are NOT this master's
children (the membership gate above); a mid's own leaves are members and are
never counted there -- the `dropped_foreign=7` beside B102's strand was the
same background the control lane shows (`dropped_foreign=4`, no update).

Random, not derived: a correlation id plus a per-process counter repeats across
two processes that submit one definition (V10's two campaigns are two `pf_App`
runs, each at its counter's first value). ident1 (SY-003) closed that from the
other side: the correlation id's last field IS the submission's token now
(`pf_Results_MakeCorrelationId`; the generator moved to
`pf_Results_MakeSubmissionToken()`), so two submissions of one definition have
two ids. An UPDATE keeps addressing the campaign it updates -- it reads the id
the snapshot recorded -- and a new submission is a new campaign with a new id
(docs/design/control_plane.md s9.8).

What each side reads:

| side | reads | from |
|---|---|---|
| a leaf's record (price and resource) | `submission=` | its adopted `pf_Subprob_Module`'s `pf.submission` |
| a mid's record | `submission=` | its adopted `pf_Rmp_Module`'s `pf.submission` (the same token as its parent's and its children's: one submission) |
| a master's wait (the price root, a mid, the resource master) | its own token | `m_RmpToSolve_ptr`'s `pf.submission`, in `awaitChildrenReady()` |
| a master's adoption | the new module's token | the adopted module, in `setupRmp()` |

An entry answers the campaign when its token equals the master's, and on nothing
else: a record of another submission never counts, whatever its correlation id and
revision. THE FALLBACK: when either side carries no token, SEAM-1c's key applies
-- the correlation ids when both carry one, else the revisions (0 on either side
matches any) -- and the master's `state.children_ready` record says
`key=fallback` (`key=submission` otherwise). No producer in this tree publishes a
tokenless module to a service: the builder makes every module `pf_App --problem`
and `pf_App --update` distribute; the legacy `App.cpp` graph (hand-built, no
revision either) is the one tokenless producer, and it is not a lane.

THE TWO TOKENS (ident2, D-C, D-F). Two tokens name two different things, and
each consumer keys on exactly one:

| token | what it names | where it comes from | changes | keyed on it |
|---|---|---|---|---|
| the MODULE token | one publication | the module's `pf.submission` attribute | at every submission AND every update | this table (readiness), `cmd_ABANDON`, the late-adoption tombstones, window1's campaign clock |
| the CAMPAIGN token | one submission | the correlation id's submission field (`pf_Results_SubmissionOf`) -- on a master's module its `CID` option, on the price wire the sample's `retCode.value` | at every submission, NEVER at an update (an update addresses the id the snapshot recorded) | the price wire (a child's guard, `pf_PriceWatermark`), a master's reply slots (`pf_ExpectedReply::submission`), the application's collector (control_plane.md s9.8) |

At a submission the two are one value: `pf_App` mints the correlation id's
submission field AS the module token. They part at an update, which
republishes modules under a new module token and keeps the campaign's id, so a
round in flight is not orphaned at a master or a mid (both read the campaign
from their own module's `CID`). A LEAF'S MODULE CARRIES NO `CID` (the builder
gives RT and CID to master roles only), so a leaf's campaign is its module
token (`pf_PriceWatermark::campaignOf`): the campaign token at every submission,
the update's token after an update republishes the leaf -- the one place the
two keys can still disagree (ident2 Q1). The legacy graph's modules carry
neither; its samples carry no id; the empty campaign token matches the empty
one and nothing else.

A RECORD THAT ARRIVES EARLY IS NOT LOST. Modules go out deepest-first, so on
every campaign the leaves' records reach the root before the root adopts its own
module (pfe001: both leaves' records reached the root with `known_block=-1`, before the
root's own adoption; the root's wait then took 0 ms). The table keeps entries by
the child's service id, independent of the block map; the master's adoption
(`setupRmp()`, first or replacement: `pf_ReadinessTable::adopt()`) drops every
entry whose token is not the new module's, so the early record -- which carries
the new token -- stays, and a record of any other submission goes whenever it
arrives.

A MID'S INNER SOLVES SHARE ONE MODULE AND ONE TOKEN, so every inner solve after
the first finds its children ready at once. A wait leaves nothing behind: a child
missing when one campaign's window closed is waited for afresh by the next
campaign, under that campaign's token, and is ready the moment it reports.

RETIRED: SEAM-1c's arrival-order boundary and its late-record rule. With no key
that separated two submissions of one definition, SEAM-1c dropped entries at each
adoption up to the last campaign's end and made a child missing at a closed wait
owe one late record. That rule chains (B73): a child that never received one
campaign's module has each later campaign's single record consumed as the late
one -- erased at the adoption when it arrived before, dropped on arrival when it
arrived after -- mints a new debt at every closed wait, and is named in every
campaign until the master restarts. The record's "named once more" was wrong.
`markCampaignEnded()`, the sequence numbers, the debts and
`outcome=late_for_ended_campaign` are gone; the unit test carries the chain as the
case that failed at `782e037` in both arrival orders.

### 4.1 Another submission's module: held to its campaign's release (admit1, 19.B20; B97, D12)

ONE CAMPAIGN AT A TIME. The root runs one campaign to its envelope (or its
terminal) before it takes the next module from its queue (control_plane.md s8,
admission), but every other node receives each submission's module the moment
the OverallProblem service distributes it. Until admit1 a node not yet priced
in the running campaign ADOPTED each newer module of the same revision on
arrival, so the running campaign's requests reached it under a token it no
longer served and were dropped as `pricing.foreign_submission` (the module
burst, seams2's B97: campaigns 2 to 4 exit 9). pause1's hold covered a later
REVISION only; admit1 widens it to any campaign that is not the one served:

| node | holds | where | adopted at |
|---|---|---|---|
| a leaf (price) | a module of the SAME revision under another token, while it serves a campaign | per manager, in arrival order (`g_QueuedModules`, beside pause1's slot); its face queues the campaign (`pf_PriceWatermark::hold(campaign, true)`) | the root's release of that campaign (`cmd_RELEASE`, below), or the first request under its token if that outruns the release (`judge()` takes it as the boundary, pause1's mechanism) |
| a mid | a submission's mid module of the SAME revision under another campaign token, while it serves a campaign | per manager, in arrival order (`g_QueuedRmpModules`) | its parent's release of that campaign, taken at the mid's next idle point (`pumpMidPricingEvents()`), never inside an inner solve |
| a resource leaf (admit3; admit4) | another submission's module, of the revision it serves or of a LATER one, from its first adoption on -- unless an update carries it (the mark `pf.update.republished_children`, admit4) | per manager, in arrival order (`g_QueuedModules`); NOTHING is published for it while held | its parent's release of that campaign (`cmd_RELEASE`) -- its ONLY boundary: a resource request names no campaign |

A RESOURCE LEAF HOLDS (admit3, 19.B40; B115, admit2 Q2 design (b)). A resource
request carries no submission token, and the root module's id it carries is
content-derived -- the same in every submission of a definition, and of a twin
that differs in a robot's model (measured: the same `rmp_id` and the same
robot module ids for the base and the twin) -- so a leaf cannot tell a request
of a queued campaign from one of its own: the RELEASE is its boundary. From its
first adoption on, a resource leaf holds another submission's module of the
revision it serves (`PF_ADMISSION held ...`; `outcome=module_held;
reason=another_submission`), publishes NOTHING for it -- the parent's hook
would note any `state.module_adopted` and its barrier close on it -- and adopts
it when its parent releases that campaign (`PF_ADMISSION campaign_boundary ...
boundary=release`; `outcome=module_held_adopted`), dropping by name the modules
held before it. Its readiness record goes out AT THE ADOPTION, so for a queued
campaign the root's barrier is the acknowledgment of the release, and no
request of that campaign can be answered from the older module. Since admit4
(19.B41; B116) it holds another submission's module of a LATER revision the
same way -- the same line and record, with that module's revision in them --
unless an update carries it: the OverallProblem service stamps the update's
attribute `pf.update.republished_children`, with the empty list `-`, on every
subproblem module it publishes for an update (a distribution that carries a
scope), and a module that carries it is adopted on arrival, as before (no
release ever comes for an update). A release that
comes before its module is remembered (`PF_ADMISSION release_expected`); a
release naming the campaign served does nothing. A leaf drains its commands at
the top of each turn of its loop, whose wait is the 100 ms stop slice, so each
barrier now waits about 100 ms for a leaf that held (measured 97 to 101 ms).
Measured (`pf_e2e_pf004b_burst`, `pf_e2e_pf004b_burst_mixed`): four campaigns
`optimal 40.0` -- and 40, 40, 42, 42 with the twin queued behind campaign 2 --
each robot holding campaigns 3 and 4 and adopting each at its release, about
10 s where the burst took 70 s and lost campaign 4 (B115 CLOSED). The second
campaign of a sequence is held too, until the root's release (one turn of the
leaf's loop later than before). Since admit4 a later-revision submission queued
behind a running Benders campaign waits for its release too (B116 CLOSED):
measured on the later burst (`pf_e2e_pf004b_burst_later`: the twin at revision
2 queued twice behind campaign 2), before admit4 campaign 2 ended `optimal
42.0`, the later model's objective, with each robot adopting campaign 3's
module on arrival (2 of 2 runs); after it 40, 40, 42, 42, each robot holding
campaigns 3 and 4 and adopting each at its release (2 of 2 runs by hand, 3 of 3
under ctest). LIMITS: a constellation whose OverallProblem service was built
before admit4 and whose leaves after it -- that service stamps no mark, so a
resource leaf holds an update's leaf module, never applies it, and drops it at
the next campaign's release; the updater still exits 0 and the update is
applied at the masters only (measured once, the update lane with the older
service), while an application of any build is served (the stamp is the
service's); since admit5 (B120 CLOSED) the gates compare revisions within one
problem id, so a module of another problem id is adopted, never rejected as
stale -- and since admit6 (19.B44; B125 CLOSED) THE HOLDS hold a submission of
ANOTHER problem id whatever its revision (the cross-id arm, added to each hold's
own test -- the leaf's one condition and the mid's: both ids present and
different, the module not an update's; with equal ids or an id absent the test
is the one it was), released, dropped and adopted by token exactly as an
equality-held module (before it, measured once: problem B's revision-1 modules
adopted on arrival at both robots inside problem A's held revision-2 campaign,
which answered 40.0 at exit 0 where its own optimum is 42.0; after it both
robots held them to B's release, A answered 42.0, B 40.0); since admit5 (B121) a MID holds another
submission's module of a LATER revision too, as it holds one of its own
revision, unless an update's mark is on it, and adopts it at its release
(measured: the pf003m twin queued behind campaign 2, which ended exit 9 before
and answers its own 5.0 after) -- a resource leaf below a mid is still reached
only through what the mid relays (read; no runner puts resource leaves under a
mid with a queue); an update INTO a held Benders campaign with a submission
queued behind it is REFUSED where that is seen (admit6, 19.B44; B124): a
resource leaf holding queued modules and a resource root offered the update
while a submission waited print `PF_UPDATE refused ... reason=queued_submissions`
and free it, so no campaign is answered from it -- but a resource leaf whose
queue is empty while its campaign runs still adopts an update on arrival (it
cannot see the campaign end: its served token is never cleared), a limit until
a campaign-end signal reaches resource leaves; a lost release has no fallback at a resource leaf (a price leaf
has its first request), so its campaign ends `transport.children_not_ready` by
name; under a mid the release comes for every submission's campaign the mid
adopts after its first (read; no lane sends such a leaf a second module), and a
mid restarted while its leaves keep their state relays none for its first.

THE RELEASE IS THE BOUNDARY. The root STARTS a submission's campaign
(`beginRootAdmission()`) and tells each child of it, on the control-command
wire, that this campaign is now the one served: `cmd_RELEASE` (29; abandon's
options, `SUB=<token>; FROM=<id>`). A child holding that campaign's module
adopts it then, and a mid relays the release to its own children when it
adopts. A module held BEFORE the released one was never asked for -- its
campaign was refused at the root, or passed this node without a request -- and
is dropped at that boundary by name (`state.module_adopted ...
outcome=module_held_dropped; reason=campaign_passed; held_ms=<n>`). A release
that arrives before its module is remembered and the module is adopted on
arrival. A child that serves nothing yet (its first module ever) adopts on
arrival, as before.

THE BARRIER IS UNCHANGED. A leaf publishes its readiness record for a held
module when it holds it (pause1's rule: `state.module_adopted ...
outcome=module_held`), and again when it adopts it (the ordinary record at the
end of `setupSubprob()`); a mid publishes at adoption, as always. The parent's
adoption of the released campaign keeps that campaign's entries and drops the
rest (`adopt()`), so the root's barrier for the next campaign closes on records
of that campaign only. A leaf that adopts at a request boundary publishes the
records of the modules it still holds again (`PF_ADMISSION reannounced`),
because its parent's adoption of the running campaign dropped them. A
RESOURCE leaf (admit3) publishes for a held module only at its adoption, and
re-announces nothing.

THE BOUND. At most 16 modules are held (the root's own queue bound,
`pf_Utilize_Rmp::kModuleCapacity`, so the submission the root refuses is the one
refused here); one more is refused by name (`outcome=module_held_refused;
queued=16; bound=16`) and freed. A held module whose campaign never comes waits
until the next release drops it or the service stops -- logged when held, when
dropped (with `held_ms`) and when refused; never a silent drop.

Measured (admit1, the burst lane): the mid held campaign 3's and 4's modules
during its hold of campaign 2 and adopted each at the root's release; every
leaf held each later submission's module and adopted it at its campaign's
release or first request (`held_ms` 0 to 97 for campaign 2's, about 60,300 for
campaigns 3 and 4); no `pricing.foreign_submission` anywhere; every campaign
`optimal 5.0`, in submission order.

## 5. The wait

Before a campaign's first publication the master waits, bounded by the readiness
window, until every child of the campaign has an entry that answers it
(`pf_RmpService_Solver_Manager::awaitChildrenReady()`, over
`pf_ReadinessTable::waitFor()`: a condition variable the hook signals, so the
wait ends the moment the last record lands).

| path | where | the children |
|---|---|---|
| price, batch (every lane) | `pf_DecompApp::solveRelaxedAll()`, the campaign's first round, after the round's association snapshot and before the round's one state-machine cycle | the round's blocks' child services, less local blocks (`m_LocalBlocks`) and substituted ones |
| resource | `runBendersCampaign()`, before `pf_BendersMaster::run()` publishes round 1 | `m_BendersConfig.children` -- the resource master's own list |

A master with no remote child (a leaf root, an all-local campaign) waits for
nothing. A mid waits as a master before every inner solve; after the first it
returns at once.

**Since net4b (19.D5, NB4-12; B119):** a child that MISSED a closed window of
the campaign, or was lost in it (`reason=peer_lost`, section 7), is kept in
the master's MISSED-WINDOW SET (`pf_MissedWindowSet`, pf_PeerLiveness.h),
keyed by the campaign's submission token, and every later inner campaign of
the same outer campaign names it AT ONCE: `state.children_ready ...
outcome=not_ready; missing=<id>; waited_ms=0; reason=missed_earlier_window`
and one `transport.children_not_ready ... window_seconds=0;
reason=missed_earlier_window[; earlier_reason=peer_lost; transition=<t>]; host=<h>`
per such child (the bracketed fields for a child that was LOST in the earlier
window: its degradedBlocks reason stays `peer_lost` in every later inner
campaign, at a root and at a mid), resolved by the policy
exactly as its first miss was (substitute: the mid substitutes at once; abort:
at the first window). The set forgets at the next outer campaign (the next
token: a mid's next module); a tokenless (fallback) campaign keeps none.
Before net4b a mid waited its whole window in EVERY inner campaign for a
child that never reported (B119: matrix row V6, four 60 s waits, 245 s).

The wait logs one INFO record either way, on the master's own stream only:
`state.children_ready`, `phase=readiness; path=<price|resource>;
outcome=ready|not_ready; children=<ids>; [missing=<ids>;] revision=<r>;
correlation_id=<cid>; key=submission|fallback; submission=<token>; waited_ms=<n>;
window_seconds=<w>`. The token is on the master's own stream only; no extracted
stream and nothing the application writes carries it.

The cost, measured (one status round trip per child per campaign, on one host;
seam1c s3):

| run | the root's `waited_ms` |
|---|---|
| pfe001 (price, two leaves) | 0 |
| lr-remote-abort (price) | 0 |
| pfe004h (resource, two Benders children) | 0 |
| d4-dwben-cbc-clp (ladder row; root and mids) | 0 to 4 |
| V10 with `delay_module_adoption_ms:2000` on the mid | 2000 to 2006, both campaigns |

## 6. The named error

A child still missing when the window closes gets, on the master's stream, one
WARNING `transport.children_not_ready` naming it (`scope=subproblem:<id>`), and
its block (price) or child (resource) is published NOTHING. The outcome goes
through `recordNoSolution()` with the new cause `pf_NoSolutionCause::ChildrenNotReady`
(`children_not_ready`), whose wire code is `transport.children_not_ready`,
scope `subproblem:<id>`, detail `block; round; cause; waited_ms` plus
`module_id; correlation_id; revision; window_seconds`. One record per missing
child, none for the ready ones.

It is an ORDINARY no-solution outcome: the price path arms the block's slot and
retires it at once (the collector finds the outcome on file and records the
block as degraded, reason `children_not_ready`); the resource path retires the
child's slot and `collectResourceResponses()` records the cause. The round's
ordinary terminal event takes it to `actionApplyMissingSubproblemPolicy()`.

ABORT BY DEFAULT. A campaign whose children are not ready has no answer, so the
BUILT-IN default resolves this cause to Abort (`pf_ApplyChildrenNotReadyDefault()`,
source `children_not_ready_default`). A configured policy (document attribute,
`PF_SUBPROB_POLICY_<id>`, `PF_MISSING_SUBPROB_POLICY`) decides it as it decides
every other cause; retry never applies (a re-publish would meet the child's old
watermark); a mid child and a resource child are Abort by their own rules
already. The abort travels the path B65 fixed: the envelope, the abort flag, the
campaign thread's terminal event (row 12).

A ROOT'S CAMPAIGN STARTS CLEAN (B72, found by this barrier's timeout lane). The
per-solve failure state -- parked outcomes, substitutions, service errors, the
abort flag and its wait for the terminal event -- was reset only where a mid
begins an inner campaign, so a root that aborted one campaign entered the next
still aborted and published no envelope. `actionBeginRmpSolve()` now resets it
for a root, on both paradigms.

## 7. The window

The configuration key `pf.hosting.ready_timeout_s` (`pf_Config.h`,
`docs/configuration/transport_and_hosting.md`), read once per process by
`pf_DecompApp::subprobReadyTimeoutSeconds()` (the key takes 1..86400: a value
outside it is refused by name and the key keeps the value it had; one INFO
record `Resolved the readiness window for this process`). DEFAULT 1,200 s. Both
paradigms wait under this one number. A lane places it on one service's line
(`run_nested.sh --service-env rmp=pf.hosting.ready_timeout_s=5`), never
exported.

(Until F-1 this was the environment variable `PF_SUBPROB_READY_TIMEOUT_SECONDS`,
default 60 s. The default was measured too short: each level of a deep tree
adopts its module after the one above has compiled its own, 190 to 256 s for a
4,096-device feeder and 394 to 402 s for an 8,192-device one, and seven runs
were lost to it. The variable is no longer read; a process that finds it in
its environment says so once and names the key.)

**Since window1 (19.B03; SY-002, bh2r2f Q3) it is a KNOB, not the window.** The
claim this section used to make -- "60 s by default, under any window a fixture
uses" -- was false below 60 s: with `--wait 15` the application left at 15 s and
the root's named `transport.children_not_ready` abort was published at 20 s, to
nobody (SY-002). The readiness wait now takes, exactly as every other wait for a
child does,

    min(pf.hosting.ready_timeout_s, the campaign's remaining budget)

where the remaining budget is the application's results window
(`pf.results.waitSeconds` on the master's module) less the time since this
master ADOPTED the module (pause time excluded) less this master's margin
(`pf_BoundReadinessWaitMs()`, `pf_ReplyDeadline.h`; the budget itself is
docs/design/rider_timeouts.md s9's). A module that carries no window keeps the
knob alone. An explicit knob below the budget keeps meaning exactly what it
meant: the registered lane `pf003m-pause-before-submit-c1-chaos-timeout` (5 s
against a 300 s window) still closes at 5 s with the same named cause.

The records say which bound the wait took. `state.children_ready` and each
missing child's `transport.children_not_ready` carry `window_seconds=` -- the
bound the wait took, rounded up to a whole second -- and the summary adds, at the
END of its detail, `window_ms=<the bound in ms>; knob_seconds=<the knob>;
remaining_ms=<the budget, -1 with no window>`. The no-solution outcome's
`waited_ms` is the bound, not the knob.

Measured on SY-002's line (`--wait 15`, readiness knob 20, the mid's adoption
delayed 30 s): the root's readiness wait closed after `waited_ms=9994;
window_seconds=10` (15 - 5 - 0), the abort was published at once, and the
application -- still listening -- exited 9 on it. Before window1 the same line
exited 3 at 15 s and the abort followed at 20 s.

A child that adopts the campaign's module AFTER its parent ended the campaign
(a late adoption: the readiness wait closed, the campaign aborted, the parent's
terminal told the child) does not serve it: the module is retired at adoption
with `campaign.abandoned ... reason=late_adoption` (docs/design/control_plane.md
s1.2). Before window1 such a child adopted the dead campaign and was parked in it.

**Since waits1 (19.B06)** the wait also ends three more ways:

- **The stop flag (W-1, SY-006).** The wait is cut into 100 ms slices and the
  service's stop flag read between them (`pf_ReadinessTable::waitFor(...,
  stopFlag, stopped)`); a SIGTERM ends it within one slice, `stopped`, the
  children still missing. Nothing is recorded against them: they are owed and
  told at the terminal, and the campaign ends by ONE
  `transport.service_stopping` outcome (`wait=readiness` in its detail;
  docs/design/dds_teardown.md s1a).
- **A budget spent while the campaign queued (W-4, B83).** The budget is dated
  at the campaign's ARRIVAL -- the first `state.module_adopted` record of its
  submission this master's hook noted, or, at a root, the moment it told the
  submission it waits (admit3: the root notes a queued submission's arrival
  itself, since a resource leaf publishes nothing before the release) -- not
  at the master's later adoption.
  When nothing of it is left by the time the readiness wait is due, no wait
  begins and no child is named: the campaign ends at once by ONE
  `transport.window_exhausted` (never a 0 ms wait that would name a ready-late
  child `children_not_ready`).
- **A lost child (W-3, SY-015; LANDED by net4b, 19.D5, NB4-6).** The wait
  reads the master's PEER-LIVENESS SET (`pf_PeerLiveness.h`: one per master,
  written by its DDS listeners, which learn each writer handle's service id
  from the samples they receive and mark it lost on the liveliness and matched
  statuses) between its 100 ms slices. A child still missing whose status or
  reply writer UNMATCHED (a dead process: about 2 s after a SIGKILL) or whose
  LEASE expired (a frozen process, an unplugged host: the status reader
  requests 15 s against the writers' offered 5 s) ends the wait at once with
  `state.children_ready ... outcome=not_ready; missing=<id>; reason=peer_lost;
  transition=unmatched|not_alive; waited_ms=<n>; window_seconds=<w>` and ONE
  `transport.peer_lost scope=subproblem:<id>; host=<h>; phase=readiness;
  lease_s=5; transition=<t>` per lost child, resolved exactly as
  `children_not_ready` is (the built-in default Abort; a configured policy as
  any cause) with the envelope's degradedBlocks reason `peer_lost`. A child
  that sent nothing yet has no learned handle and marks nothing: the window
  names it, as before. The price collector's reply wait reads the same set
  (`transport.peer_lost ... phase=reply; round=<r>; block=<b>`, the block
  priced as a reply timeout is); the resource response wait does not yet
  (its table is outside net4b's files; said in its report).

## 8. The stale guard, left as it is

The memo's correction -- a sample is dropped for being older than the last
accepted sample of the SAME module, never for being early -- asked whether the
reduced-cost sample carries the module id. It does: `REDUCED_COSTS.rmpId` is the
RMP module id (the envelope's "produced by RMP module N" is the same number), and
the guard's key already includes it: (rmpId, rmpServiceId, subprobId,
subprobServiceId) and the iteration. So the guard IS keyed on (module,
iteration), and nothing on the sample can tell an early price from a stale one:
module ids are stable across submissions (`pf_ProblemInput::stableId` from the
problem id), and B63's discarded sample carried the same module id as the
previous campaign's. The guard, its `transport.stale_reply` record and its text
are unchanged; the barrier is the fix -- after it, an early sample cannot exist.
From SEAM-1c on, a `Discarded a stale set of price variables ... got_iteration=1`
on any plain run is a defect, not a B63 count.

THE TOKEN'S REACH (ident1). The token rides on every module (s4), and since
ident1 it also reaches every wire the APPLICATION reads through the correlation
id, whose last field it is: the `OVERALL_RESULTS` envelopes of the price root,
the mids and the resource master, and every `PF_SERVICE_STATUS` record a service
stamps with the campaign's correlation. The application's collector therefore
separates two submissions of one definition by the id alone
(docs/design/control_plane.md s9.8).

THE PRICE WIRE CARRIES THE CAMPAIGN'S (ident2, row 19.B05; SY-022, SY-023,
DQ-006). Every `REDUCED_COSTS` sample carries its master's correlation id in
`retCode.value` (an existing string field nothing set before; no IDL change),
so the CAMPAIGN token (s4) reaches the child with every sample -- the price
root's, and a mid's DOWNWARD face's, which stamps the same campaign's id
(`pf_DecompApp::campaignCorrelationId()`; one campaign, one token, at every
depth). The child -- a leaf, and a mid's UPWARD face, through the one
`pf_ReducedCosts_Listener` both run -- judges a sample in two steps
(`pf_PriceWatermark::judge()`): a sample of a campaign the face did not adopt,
or any sample before its first adoption, is dropped with ONE record,
`pricing.foreign_submission` (the sample's token, the adopted one, the
iteration, the master's service id, then the keys and the watermark), and
touches neither the watermark nor the machine; a sample of the adopted
campaign meets this guard, keyed and worded exactly as before. The face's
campaign is named, and its watermark forgotten, at EVERY adoption that carries
`cmd_SETUP` whatever state its machine is in (`pf_Utilize_ReducedCosts::adoptCampaign()`,
called by a leaf's `manage()` and a mid's): the halt block that used to carry
the reset is still gated on the machine, and a machine resting in `st_NONE`
after the failure row -- a leaf's (SY-022), a mid's upward face's (window1 Q3)
-- no longer carries the previous campaign's watermark into the next. A reply
names the campaign its child adopted (the `SUBMISSION` option of its
`cmd_UTILIZE`; `retCode.value` is the proof token's there), a leaf's solver
failure the correlation id of the campaign whose sample it accepted, a mid's
its own; a master's reply slot is armed with the campaign token and routes
nothing of another campaign (`reply.foreign_submission`, the slot untouched;
control_plane.md s9.8). The resource wire needs none of this: its round number
continues across a master's campaigns (BH3-S010), so no two campaigns of one
master share a round.

## 9. The two knobs

| knob | site | lane |
|---|---|---|
| `delay_module_adoption_ms:<n>` | the head of each manager's `manage()`, ahead of the revision gate and the campaign boundary's watermark reset: `pf_SubprobService_Solver_Manager::manage()` (a leaf) and `pf_RmpService_Solver_Manager::manage()` (an RMP; a mid's upward face is reset there). Before SEAM-1c's fix it reproduced B63 on every run | `pf_e2e_pf003m_pause_before_submit_c1_chaos` (2000 ms, under the window) and `pf_e2e_pf003m_pause_before_submit_c1_chaos_timeout` (8000 ms against a 5 s window) |
| `drop_first_price_samples:<n>` | `pf_ReducedCosts_Listener::on_data_available()`, before the stale guard; the listener serves a leaf and a mid's upward face alike; the count (`pf_Utilize_ReducedCosts::m_ChaosPriceSamplesDropped`) lives beside the watermarks and restarts with them at each adoption. It widens the loss AFTER adoption, which the barrier does not cover: the named outcome is the reply deadline's | `pf_e2e_pf003m_pause_before_submit_c1_chaos_drop` (the mid drops the first sample of each campaign; the root's deadline 10 s on its line) |

## 10. What the barrier does not cover

- A loss AFTER adoption: a child that adopted and then does not answer is the
  reply deadline's (`transport.timeout`, `drop_first_price_samples`'s lane) --
  since SEAM-1e a deadline bounded under the application's remaining window, so
  the lane without its 10 s line ends campaign 1 at 269 s with the abort
  envelope instead of a results timeout at 300 s (B74).
- The transport itself: the runners' OpenDDS TCP reconnect configuration under
  twelve processes on one host (B48's other half) is a deployment note for HYG-2.
  The barrier turns its symptom -- a child that never hears the campaign -- into
  a named error in the window, when the child's module or its readiness record is
  what was lost; a loss of round 1's sample after the child reported ready is the
  reply deadline's.
- (The serial pricing path, which parked nothing before its publish, was deleted
  by seams2, S-1; D9. Its `path=price_serial` record went with it.)
