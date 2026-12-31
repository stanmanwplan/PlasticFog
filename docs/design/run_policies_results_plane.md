# Run policies, the results plane, and the log router

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

Pass **W4**. The runSpec executor (`pf_Conductor_RunScheduler`), persistent
hierarchy-aware result events (`pf_run`, `pf_result_event`, `results.query`,
`results.follow`), and the log router (`pf_Conductor_LogRouter`).

This is the pass that retires inventory entries **W3, W4, W5** (`runSpec.mode`
counted / continuous / interval) and **W6** (`observability` differing from the
documented defaults).

---

## 1. Vocabulary, in one place

| Term | What it is |
|---|---|
| campaign | the activation of one `app@rev`, executed to that revision's `runSpec` |
| run | one submit cycle inside a campaign, with its own runId, its own run directory, and a row in `pf_run` |
| tick | one slot on the schedule's grid; a tick either RUNS, is SKIPPED as a recorded no-op, or is where the campaign STOPS |
| envelope | one `pf.results_envelope.v1` object, as the run's results document carried it |
| event | one persisted envelope: a row in `pf_result_event` |

A plain `pf run` is a campaign of exactly one run. That is not a special case
in the code: an ABSENT `runSpec` is configured as mode `once`, so the one-off
path and the campaign path are the same path, and two paths that must agree
are two paths that will eventually disagree.

---

## 2. The scheduler semantics table

`pf_Conductor_RunScheduler` is a PURE decision engine. `decide()` takes `now`
as a `double` and is `const`; it starts no process, reads no file and consults
no clock of its own. Everything that changes state is a call the driver makes
AFTER acting -- `onRunStarted`, `onRunFinished`, `applySkip`. So the whole
matrix below is a unit test with a fake clock rather than a lane that waits out
real seconds to sample a cadence.

### 2.1 Modes

| Mode | Ticks are due | Bounded by |
|---|---|---|
| `once` | the campaign's origin, once | one run |
| `counted` | back to back | `count` |
| `continuous` | back to back | `stop.maxRuns` only |
| `interval` | origin + k * `intervalSeconds` | `stop.maxRuns` only |

**The grid is anchored at the campaign's ORIGIN, not at each run's end.** A
cadence measured from the previous run's completion drifts by that run's
duration every tick, and three runs later the campaign is running to a schedule
nobody wrote.

**`cron` and `event_triggered` are not spellable at all.** The schema's mode
enum refuses them with `schema.enum` and always did. They were never ratchet
refusals and they are not retired here: they are roadmap items, and a mode the
schema cannot express cannot be authored and then silently ignored. They appear
in NEITHER list of the capabilities document, because listing them as refused
would imply a document could ask for them.

**`stop.maxRuns` is a ceiling on every mode**, not only the unbounded ones. An
author who writes `counted` 10 beside `maxRuns` 3 has stated two bounds and
means the smaller; treating `maxRuns` as continuous-only would silently ignore
a stated limit.

### 2.2 Overlap

The conductor executes a run SYNCHRONOUSLY -- it execs `pf_App` and waits, for
the reason `pf_Conductor.h` records at length. So at the moment the scheduler is
asked, a previous run is never still in flight. What IS observable is that a run
OVERRAN its slot, leaving one or more grid slots fully elapsed.

| `overlap` | An overrun slot |
|---|---|
| `skip` (default) | is a RECORDED no-op with its reason, and the campaign resumes on the CURRENT slot |
| `queue` | is owed and runs immediately, with `queueDepth` saying how many are owed |

A tick that silently vanished would make a campaign that ran 3 times
indistinguishable from one that ran 7 and lost 4. The two policies differ ONLY
in what happens to an owed slot, which is the only thing they can differ in:
neither can make a run take less time.

### 2.3 Stop conditions

| Condition | Reason string begins |
|---|---|
| mode `once` completed | `mode_once` |
| `count` reached | `count_reached` |
| `stop.maxRuns` reached | `max_runs_reached` |
| `stop.consecutiveFailures` reached | `consecutive_failures` |
| the caller's budget | `budget_exhausted` |
| the caller asked | `fail_fast` |

**The failure stop is checked FIRST**, before the run ceiling. A campaign that
failed its way out and one that completed are different outcomes, and reporting
"count reached" for the first would describe a campaign that finished.

**The counter RESETS on a success**, which is what makes the condition
"consecutive". A total-failure ceiling would stop a long campaign that recovered
every time; consecutive failures are the shape of "this is not working now",
which is the thing a stop condition is for. `wb-continuous` observes the rise
and the reset in the event stream rather than asserting them from a summary.

### 2.4 Warm start

`carry_when_compatible` means: the SAME revision re-submitted to a live
constellation goes over the N4 re-arm/reuse path. The services stay up, their
Zimpl artifact cache is process-resident, and the standing evidence is a
`PF_ZIMPL timing ... cacheHit=1` line in the SERVICES' own output.

| Run | Revision | Decision |
|---|---|---|
| 0 | any | `cold` -- there is nothing yet to carry from |
| >0 | unchanged | `carried` |
| >0 | changed | `cold` (the only defined fallback) |
| any | policy `cold` | `cold` |

The scheduler reports the DECISION. The evidence that the decision was honored
is the constellation's, and `assert_wb_repeat.sh` reads it out of the spawned
services' logs rather than out of anything the conductor says about itself. A
decision without the evidence would be an intention.

`run_reuse.sh` is the standing CONTRAST case and reports `cacheHit=0` on every
one of its `PF_ZIMPL timing` lines, because its two submissions are two
DIFFERENT scenarios and therefore two different digests. That is what makes
`cacheHit=1` on a carried run mean something.

---

## 3. The ingestion architecture, and the granularity it achieves

### 3.1 It is EXEC-BASED, by measurement

Pass W3's probe established two facts that between them close off an
in-conductor DDS reader:

* `PF_SERVICE_STATUS` is SILENT across a healthy startup -- 0 samples measured
  -- because the writer's own header says a record "is emitted on failure
  paths". There is no startup record and no heartbeat anywhere on the channel.
* `TheServiceParticipant` pins the FIRST InfoRepo endpoint for the life of the
  process, so a resident daemon holding a participant cannot serve a second
  deployment's InfoRepo at all.

So there is no wire for the conductor to read. What there IS, always, is the
run's own **results document** -- the `--out` artifact `pf_App` writes -- and
every envelope the campaign produced that reached the application is in it.

`pf_Conductor::ingestRunResults` therefore parses that document, using the
READ-ONLY `pf_Results_*` helpers for the scope vocabulary rather than restating
it in a second place where it could drift.

### 3.2 The granularity achieved: DOCUMENT-GRANULAR, one row per envelope

| Source in the document | Rows | `isRoot` | `label` |
|---|---|---|---|
| `overall` | 1 | true | `root_final` |
| each `nodeResults[].envelope` | 1 each | false | `intermediate_local` |
| each `subproblems[]` | 1 each | false | `intermediate_local` |

Interim envelopes appear when the application wrote them -- the
`request_results` command appends to `nodeResults[]`. Since results1 an
appended envelope describes THE SAME COMPLETED SOLVE as the campaign's own
(RV-001, RV-002, RV-005): a mid named in `returnScopes` is acknowledged by its
final `node:<id>` envelope and it is appended (it used to time out, exit 3, with
the envelope in hand); a resource master answers with its completed outcome (it
used to answer nothing); and every answer carries the campaign's
`degradedBlocks` and `localBlocks` (a second request used to find them
consumed). `docs/design/control_plane.md` s9.4 has the measurements. Envelopes that never
reached the application are NOT invented, and no stream is simulated that the
documents do not support. This is not a wire tap and does not claim to be one.

`results.follow` is **tail-from-DB**: rows appear when a run's documents are
ingested, and a follower streams them in `rowid` order -- ingestion order --
from a cursor it can resume at (`lastRowId`).

Both verbs answer `not_found` for what does not exist, as `run.status` does: a
`runId` that names no run this conductor holds (finished or in flight) and none
the catalog recorded (`no run named '<id>'`), and an `app` the catalog stores no
revision of and no run under, and no run this conductor holds is under (`no
application named '<app>'`). An application that exists and has not run yet, or
a run that wrote no envelope, answers ok with empty lists.

### 3.3 The labels, and why they are not decoration

Only the ROOT's `overall` envelope is the campaign's answer. Every non-root
scope is a master reporting on its own SUBTREE -- an intermediate, local result.
`capability_expansion_close.md`'s per-master language is explicit that a mid
named by `execution.results.returnScopes` speaks as the master of its own
subtree and not for the problem, and a reader that took a mid's optimum for the
problem's would be reading a part as the whole.

The payload stored is the envelope's **canonical bytes as the document carried
them** (`pf_JsonValue::dump(-1)`), NOT a restatement built from a parsed
`pf_ResultsEnvelope`. Re-serializing through the struct would silently drop any
field this build does not model, and the replay-equality oracle would then be
comparing this build against itself rather than against the document.

---

## 4. The event-row shape as built

### 4.1 `pf_run`

```
run_id  app_id  rev  correlation_id  started_utc  finished_utc  status
campaign_id  run_index
content_hash  resolved_doc_sha256          <- THE PROVENANCE PAIR
has_objective  objective  exit_code  warm_start  document_path
```

`run_id`, `app_id`, `rev`, `correlation_id`, `started_utc`, `finished_utc` and
`status` are W1's reserved columns, unchanged in name and type. Everything below
them is an ADDITION; a W1 database is migrated in place by `ALTER TABLE` at
`open()` and is never rebuilt. A catalog that declares a schema version this
build does not support is refused by name (`Unsupported catalog schema version:
...`) and left unchanged, and a migration runs in one transaction: one that
fails (`Catalog schema migration failed at ...`) is refused and leaves the
catalog as it was.

### 4.2 THE PROVENANCE PAIR, and the one sentence it exists for

> **The catalog stores intent; the run directory holds the resolution.**

A deployed submission does not submit the stored bytes. `run.submit` rewrites
the exported copy in the run directory into the form the deployment resolved
(W3, deviation D6), so what actually reached `pf_App` is not what the catalog
holds. The row therefore records BOTH:

| Column | What it is |
|---|---|
| `content_hash` | the STORED identity: `pf_revision.content_hash` of the revision submitted |
| `resolved_doc_sha256` | sha256 of the document bytes ACTUALLY handed to `pf_App`, taken AFTER the placement rewrite |

Both are surfaced by `run.status`, by `run.submit`'s own reply and by
`pf results`. On an undeployed submission the export is unchanged and the two
describe the same document -- and `resolved_doc_sha256` is STILL recorded,
because absent would mean not observed and it was observed.

A run described by only one of the two identities is a run nobody can
reproduce.

### 4.3 `pf_result_event`

```
run_id  seq  observed_utc  node_id  kind  payload      <- W1's reserved columns
app_id  rev  correlation_id  scope  is_final  is_root  <- W4's additions
```

`node_id` carries the node path and `kind` carries the label. W1's names are
KEPT rather than renamed -- renaming would have been a migration, and the names
still say what the columns hold.

**The dedupe key is `(run_id, correlation_id, node_id, seq)`**, enforced by a
unique index, with `INSERT OR IGNORE`. Re-ingesting a run's document set is
therefore a no-op, so an interrupted ingest can simply be run again.

**`run_id` is in that key because of a defect this pass found by running it.**
See section 7, finding W4-F1: a campaign's runs all carry the SAME correlation
id, so a key of `(correlation_id, node_path, seq)` -- which is how the key was
first specified -- would have silently absorbed runs 2 and 3 of a three-run
campaign as duplicates of run 1.

### 4.4 Reading a results document (env1, D3)

An ingested `payload` contains the envelope in results-document form. Read
`objectiveValue`, `bestBound` and `gap` independently: `null` means no value,
and numeric `0.0` is a real zero. The writer maps each field's wire `absent=`
marker to `null`; do not infer a field's presence from the status alone or
from the length of its sparse `primalValues` list.

The document's top-level `proofStatus` has four words: `proven`,
`proven_under_contract`, `unproven` and `none`. For `proven_under_contract`,
read the named `contract` beside it: `app<tol>` names the application
feasibility tolerance and `shipped_models` names the certificate's model-trust
condition. An unfamiliar word is not success. Read finality, scope, status,
proofStatus, contract and field presence together. `proofStatus` describes
optimality proof; `none` does not retract the separate `infeasible` or
`unbounded` conclusion carried by status. Per-node `proved` is a different
vocabulary and must not be substituted for the document's proof word.

A `nodeResults[]` entry appended by a `request_results` command uses the same
numeric presence rule: a value its envelope marks absent is `null`
(docs/design/control_plane.md s9.4; docs/design/ag_campaign_schema.md s14).

---

## 5. Replay equality

> For a `returnScopes: ["overall", "<M>"]` run, the exported JSONL,
> canonicalized, equals the results-document set the run produced: every
> envelope appears exactly once, the root's is flagged final, and every non-root
> scope is labeled intermediate/local.

### 5.1 The diff method, spelled out

`assert_wb_results.sh` builds two collections and compares them:

* **the document side** -- the `results.json` the run itself wrote, read out of
  the run directory: its `overall` envelope, then each `nodeResults[].envelope`,
  then each `subproblems[]` entry;
* **the export side** -- the JSONL `pf results --export` wrote, whose every line
  is one row with its `envelope` re-parsed as an object rather than quoted as a
  string.

Each envelope on each side is re-serialized with
`json.dumps(sort_keys=True, separators=(",", ":"))` -- deterministic, key
ordered, whitespace free -- and the two **multisets** of resulting strings are
compared for equality.

A MULTISET rather than a set, because "exactly once" is half the claim and a set
comparison would pass for a document whose envelope had been ingested twice.
Duplicates are then asserted absent separately, because a multiset equality that
happened to balance a duplicate on each side would still be wrong. Labels are
matched BY PAYLOAD, so a correct envelope carrying the wrong label is caught
rather than absorbed.

The two sides have genuinely different provenance: one is a file `pf_App` wrote,
the other came back out of SQLite through the control socket.

### 5.2 What the lane measured

`wb-results`, three runs byte-identical: 2 envelopes -- the root's `overall`,
flagged `isRoot`/`isFinal`/`root_final`, and the mid's, carrying scope
`node:line_m` and labeled `intermediate_local`. The objective is 5.000 against
`assert_nested.sh`'s independent oracle, read from that file rather than
restated.

---

## 6. Log routing

The supervisor already captures each spawned child's stdout and stderr to a
per-service file. The router routes ON TOP of that: it starts nothing, owns no
stream and never becomes a service's parent. A router that owned the streams
would make "the logs are being watched" a precondition for the solve, and it is
not one.

### 6.1 The label

```
[service|pid|utc] <the line exactly as the service wrote it>
```

The service says whose line it is; the **pid** says which incarnation, which is
the field that matters the moment a deployment is restarted or a second
deployment runs beside the first; the utc says when the ROUTER saw it, and is
deliberately not the service's own timestamp -- a structured record carries its
own, and re-stamping would produce a line with two disagreeing clocks in it. The
payload is passed through byte for byte.

### 6.2 `--level` filters structured records and ONLY structured records

`PF_LOG` (`pf_Error.h`) emits one JSON object per line carrying `severity`, one
of `debug|info|warning|error|fatal`. Those are filterable. Everything else on a
service's stdout -- banners, DIP's output, the `PF_ZIMPL` timing lines, the
solver's chatter -- is not structured, carries no severity, and PASSES
UNFILTERED.

That asymmetry is deliberate and it is the safe direction. Guessing a severity
for an unstructured line would drop exactly the lines nobody anticipated, which
is the set an operator raising `--level` is looking for. A filter that swallowed
a solver's crash banner because it could not classify it would be worse than no
filter at all.

A JSON object WITHOUT a severity is treated as unstructured, for the same
reason: the filter has nothing to decide on, and inventing a severity would be
inventing evidence.

### 6.3 tmux presents; it does not host

`--terminal tmux` opens a detached session with one pane per source, each
running `tail -F` on the captured file. **Services never run inside tmux**, so a
pane is a window onto a file and nothing depends on it. `wb-logs` kills the
session mid-lane and then submits: the run completes and reaches its oracle,
which is where that stops being an argument.

If tmux is absent the router says so and routes to the caller anyway -- a
missing presentation tool is not a reason to lose the logs.

### 6.4 Silence is a real mode, and persistence is warned about once

`observability.logs.display` `none` is the default and it is TRUE: nothing in
the router writes to stdout or stderr. It returns lines; the caller decides
whether any are displayed. `wb-logs` measures this rather than asserting it --
the conductor's own captured stdout is byte-for-byte the same size before and
after a routing call.

`logs.persist=false` is honored with ONE explicit warning line in the answer,
not one per line: an operator who turned the evidence off should be told once,
and told once rather than buried.

### 6.5 The policy comes from the document

`pf logs <app[@rev]>` reads that revision's `observability.logs` block and uses
it as the default display and persistence. Explicit flags still win -- the CLI
is the more specific instrument -- but an author who wrote a policy into a
definition has stated one, and a routing verb that ignored it would make the
block decoration. The answer names WHICH revision the policy came from.

---

## 7. Findings, and what this pass does not claim

### W4-F1 -- a campaign's runs share ONE correlation id. Found by running it.

`pf_Submit_Flow::makeCorrelationId` mints
`<problemId>@r<revision>.<contentHash[0:12]>-<appServiceId>.<sequence>`, and the
sequence is PER PROCESS. Every run of a campaign execs a fresh `pf_App` with the
same problem, the same revision, the same content hash and the same app service
id, so the sequence restarts and **all three runs of a counted campaign carry
the identical correlation id** -- measured, `wb_003_repeat@r1.265f3b944c3b-1012.1`
for all three.

The correlation id is therefore a REVISION identity, not a run identity.

**Consequence, and the design change it forced.** The result-event dedupe key
was specified as `cid + nodePath + seq`. Under that key, runs 2 and 3 of a
three-run campaign would have been silently absorbed as duplicates of run 1, and
the results plane would have reported ONE envelope for a three-run campaign --
with no error anywhere. The key as built is `(run_id, correlation_id, node_id,
seq)`, and `assert_wb_repeat.sh` asserts the collision as the measured fact it
is, with the reason spelled out, so a future change to `pf_Submit_Flow`'s
minting fails the lane rather than quietly changing what the key means.

Giving a run its own correlation id needs `pf_Submit_Flow.cpp`, which this pass
does not own. Roadmap item 1.

### What this pass does NOT claim

* **A campaign is SYNCHRONOUS.** The conductor serves one connection at a time,
  and a campaign executes its runs on that connection. `pf campaign status`
  therefore reports campaigns that have already returned; a campaign in flight
  is observed through `campaign.start`'s own event stream. The answer says so in
  its own `note` field. A background campaign needs a second serving thread and
  a second lock discipline.
* **`--follow` is not live.** `pf_Conductor::answer()` composes a verb's events
  and its terminal reply into ONE write, so a follower receives the sequence
  when the verb returns rather than as each event happens. The content and the
  order are exactly the conductor's; only the arrival is batched. Making it live
  means restructuring the protocol's writer, which every existing lane depends
  on.
* **The campaign lanes do not SPAWN.** This build stages exactly one RMP
  directory, so a nested topology cannot be spawned at all (W3, deviation D10),
  and the fixture the results oracle needs is the nested `returnScopes` copy
  because only a MID holds an envelope of its own. `wb-repeat`,
  `wb-continuous` and `wb-results` therefore run against the constellation the
  harness starts, exactly as `wb-basic` has always done. `wb-logs` DOES spawn,
  because captured per-service streams exist only where the supervisor started
  the process.
* **`results.stream=false` and `results.include` beyond `["overall"]` are
  ACCEPTED by the codec now**, and the results plane persists and serves every
  scope the run's documents carry. But the SUBMITTING application's streaming
  behavior lives in `pf_Submit_Flow`, which this pass did not open. The
  observability block's `results` half is therefore recorded and honored by the
  results plane, and is not claimed to change what `pf_App` streams.
* **No queue-depth ceiling.** `overlap: queue` queues without a bound and says
  so, rather than dropping an owed tick under a policy no author wrote.
* **No retention policy.** `pf_result_event` grows without bound; nothing prunes
  it. `logs.persist=false` is a WARNING about the run directory's lifetime, not
  an early deletion this build performs.
* **No exporters.** `--export` writes JSONL and nothing else.
* **`PF_SUBPROB_POLICY_*` is still not passed to spawned services**, carried
  from W3's D4.

---

## 8. Roadmap

1. **A per-run correlation id** (finding W4-F1). It is the single highest-value
   next change to the results plane: it would let an operator correlate a
   campaign's runs on the wire rather than only in the catalog. It needs
   `pf_Submit_Flow.cpp`.
2. **A queue-depth policy.** `overlap: queue` with a ceiling and a stated
   discard rule, so an operator can choose between unbounded catch-up and
   bounded lateness. The scheduler already reports `queueDepth`, which is the
   input such a policy needs.
3. **Retention.** A `pf_result_event` pruning policy by age or by run count, and
   a `pf results --prune`. The rows are the durable record, so the policy has to
   be stated rather than inherited from whatever the disk does first.
4. **Exporters.** CSV and Parquet over the same rows. The JSONL export is
   already one row per event with no header and no trailer, which is the shape
   an exporter wants.
5. **Policy environment on spawned services.** `PF_SUBPROB_POLICY_*` and the
   log-level floor passed from the deployment plan into each child, so a
   document's observability block reaches the services rather than only the
   router.
6. **A background campaign**, with a second serving thread and the lock
   discipline it implies, so `campaign status` can answer about a campaign in
   flight and `overlap` can be decided against a genuinely running run rather
   than against an elapsed slot.
