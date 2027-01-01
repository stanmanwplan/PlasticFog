# Workbench reference

The Workbench is the `pf` command: a thin client that speaks JSON Lines over a
Unix-domain socket to a resident `pf_Conductor`, which reaches the runtime by
running the staged application. This page lists every verb, shows what each
prints, and shows what a refusal looks like. The documents the verbs operate
on are described under [Problem definitions](problem-definitions.md), field by
field under [Schemas](../reference/data/schemas.md).

The commands run in the repository's root, where the build put `build/pf`, as
on [Installation and startup](../getting-started/installation.md), and they use
its radio station example on domain 440 and port 12540. Each output under a
command is what that command printed in a fresh installation of the release
(measured on the tag); a process id, a time, a hash, or a path will differ on
your machine. (See [Labels on other
pages](../measurements.md#labels-on-other-pages).)

## The client and the conductor

`pf` decides two things on its own; everything else it asks the [conductor](../glossary.md#conductor).

**Autostart.** A missing socket is not an error. `pf` starts a conductor and
connects to it, and the conductor's lifetime is then its own. It detaches, and
this process exiting never takes it down, because a resident daemon whose life
is tied to whichever command happened to start it is not resident.
`--no-autostart` suppresses this, and the suppression is a stated failure
rather than a silent one. The options `--catalog-db`, `--app-dir`,
`--run-root`, `--domain`, and `--inforepo-port` are passed to a conductor that
`pf` starts, and to no other: a conductor already answering keeps its own
settings, and `pf` names each option given that differs from them.
`--conductor` names the conductor program to start; without it, `pf` uses
`$PF_CONDUCTOR_BIN` when it is set, and otherwise the `pf_Conductor` beside
itself.

**One deployment in a conductor's life.** A conductor stays up between
commands, and serves one deployment: once that deployment is stopped, it
refuses another `pf deploy start`. To deploy again, stop the conductor, wait
two seconds, and give the next command the options that say where it works, as
the first one did ([Installation and
startup](../getting-started/installation.md#stopping)).

**Ambiguity.** A catalog search returns a ranked list, always. A unique
identity match is used directly; anything else is prompted for when the
session is interactive, and failed with the candidate list printed when it is
not. A script that silently got whichever revision ranked highest is a script
that will one day run the wrong model.

The exit status is a small closed set: `0` the verb succeeded, `1` the
conductor answered with an error or could not be reached, `2` usage, `4` an
ambiguous selection in a non-interactive invocation, and `10` a run that ended
with an answer and no proof of it.

The socket path is `$PF_CONDUCTOR_SOCK` when set, else
`$HOME/.plasticfog/conductor.sock`; `--socket` overrides it. `--json` is
available on every command and prints the reply's data verbatim, with object
keys in lexical order, so it is reproducible byte for byte from the same
state.

## The verbs

| Command | What it does | What it waits for | What it leaves |
|---|---|---|---|
| `pf ping` | liveness, process id, protocol version, catalog, and application directory | the conductor's reply | a conductor, started if none answered |
| `pf conductor stop` | stops the resident daemon, after the reply is written | the reply | no conductor, a moment later; the catalog and the runs stay |
| `pf capabilities [--json]` | the capability document: engines, placement modes, run-spec modes, solver kinds | the reply | nothing |
| `pf promptpack build --mode <m>` | assembles the [prompt pack](../glossary.md#prompt-pack) for one input mode | the reply | the pack, and the [capability snapshot](../glossary.md#capability-snapshot) rewritten in the tree |
| `pf spec import\|show\|search\|validate\|diff\|export` | the catalog: immutable, content-hashed, parent-linked revisions | the reply | `import` a revision in the catalog; `export` the files it names |
| `pf run <app[@rev]>` | one submission, resolved and executed | the answer, up to `--wait` | the run's directory, `~/.plasticfog/runs/<run id>/` |
| `pf command pause\|resume\|stop` | a control command against a running problem | the targets' acknowledgment, or the publication of a `stop`, up to `--wait` (10 s) | the command document, in the run's directory |
| `pf command patch` | a limit of a running [campaign](../glossary.md#campaign), changed from its next wait | the targets' acknowledgment, up to `--wait` (10 s) | the command document, in the run's directory |
| `pf status [--run ID]` | run status out of the catalog | the reply | nothing |
| `pf deploy plan\|start\|status\|stop` | the deployment planner and process supervisor | `start`: each service ready within its own deadline; `stop`: each process drained | `start`: the services, and the deployment's directory, `~/.plasticfog/runs/deploy-<deployment>/`, which `stop` leaves on disk |
| `pf deploy restart <instance>` | one service of the running deployment, stopped and started again | the row drained and ready again | the row's new process |
| `pf campaign start\|status` | repeated execution under the document's `runSpec`, a series of runs that this command also calls a campaign ([below](#pf-campaign)) | `start`: every run of the series | a directory for each run |
| `pf results <app>\|--run ID` | the persistent results plane, queried or followed | the reply, or each event with `--follow` | with `--export`, a file of one event per line |
| `pf logs` | the log router | the reply, or each line with `--follow` | nothing |

Behind the commands are twenty-three protocol verbs, one protocol version, and
an empty deferred-verb list: this build defers no verb it has named.
`build/pf` with no command prints the full usage, every option included.

### `pf ping`

```bash
build/pf --app-dir ~/pf-first/app --domain 440 --inforepo-port 12540 ping
```

```
pong  pid 33  protocol v1
  socket   /home/user/.plasticfog/conductor.sock
  catalog  /home/user/.plasticfog/catalog.sqlite
  app dir  /home/user/pf-first/app
  run root /home/user/.plasticfog/runs
  domain   440 / inforepo port 12540
  runs     0
```

The first line is the liveness answer; the rest is the conductor's own configuration. Check it when a verb complains that
this conductor is not configured for something. This first command started the
conductor, with the options it was given.

### `pf capabilities`

```bash
build/pf capabilities
```

```
schema               pf.problem_definition.v1
frontends            zimpl 
coordinationMethods  dantzig_wolfe benders 
engines
  x symphony
  x dip
  x clp
  x cbc
  x highs
  x cuopt
placementModes
  executable explicit query spawn auto 
  refused    
runSpecModes
  executable once counted continuous interval 
  refused    
solverKinds
  executable cpu 
  refused    gpu 
updates              true
commands             true
```

The capability document is **sourced, not stated**: it is produced from the
build's own [codec](../glossary.md#codec) and solver-engine registry rather than kept by hand. It
lists each engine with whether it is executable, the placement modes, the
run-spec modes, and the solver kinds, each split into what is executable and
what is refused. It is the authority on what this build runs; where a table in
this documentation and the document disagree, read the document. An engine
marked `x` is one this build can run on this host: `cuopt` is marked so only
where the cuOpt library loads and finds a GPU, as it did here, and is
otherwise listed as refused at submission. One part of the document is written
into the program rather than asked of the build: its solver kinds list `gpu`
as refused on every host, even where `cuopt` is marked, while a definition's
check accepts `kind: gpu` wherever cuOpt loads (a [known
issue](../known-issues.md#the-capability-document-and-the-gpu-kind)). `--json` emits the same document
machine-readably, and that form is the one the prompt pack carries, byte for
byte.

### `pf spec import`

```bash
build/pf spec import examples/radio_station/radio_spawn.problem.json --author you --note "first cut"
```

```
imported radio_station.spawn@1
  contentHash       56932bb5b13fa16ab54aa997fc07ce2d54da25bd8f234f4c3d7974d5602fa485
  validationStatus  valid   (as ingested; run `pf spec validate` for the authority)
  applicationId     catalog.applicationId
  storedSources     6
  unresolved        0
```

The catalog is append-only. Importing bytes identical to the parent revision's
records a new revision of the same content and says so, rather than
overwriting anything. The stored validation status is what the codec said when
the bytes were ingested, in whatever environment ran the import, which is why
it is labeled and why `pf spec validate` is the authority instead.

### `pf spec show`, `search`, `diff`, `export`

```bash
build/pf spec show radio_station.spawn@1 --view summary
```

```
radio_station.spawn@1
  title             The radio station, with services the deployment starts
  problemId         radio_station_spawn
  contentHash       56932bb5b13fa16ab54aa997fc07ce2d54da25bd8f234f4c3d7974d5602fa485
  schemaVersion     pf.problem_definition.v1
  author            you
  created           2026-12-31T09:47:28Z
  stored status     valid   (as ingested, not a validation verdict)
  rootNodeId        station
  nodes/boundaries  3/2
  sources           6
```

The default view is `canonical`, and it sends the canonical document bytes to
standard output alone, with everything about them on standard error, so the
command is pipeable. `pf spec search <text>` prints ranked candidates with
their match kind and score:

```bash
build/pf spec search radio
```

```
1 candidate(s) for 'radio'  [fts5]
  [1] radio_station.spawn@1  text  score 1.8780487804878052e-06
      The radio station, with services the deployment starts
      { "catalog": { "applicationId": "radio_station.spawn", "tags": [ "example", "price_directed", "flat", "spawn" ], "title": "The radio station...
```

`pf spec diff <a@r1> <a@r2>` prints whether two revisions of one application
are identical and the hunks between them. `pf spec export <a@r> --out <dir>`
writes the revision's files out and lists what it wrote; it overwrites files
already in `<dir>`, so export into an empty directory. An import reads the
sources beside its document ([Known issues](../known-issues.md#smaller-issues-of-the-workbench)).

### `pf spec validate`

```bash
build/pf spec validate --file examples/radio_station/radio.problem.json --source-root examples/radio_station --deep
```

```
VALID  /home/user/dev/repos/resolvium_foundational_framework/examples/radio_station/radio.problem.json
  authority  pf_App --dry-run (exit 0)
```

The verb's authority is the real application on a path that creates no
participant and contacts no registry, not the catalog's stored status.
`--deep` stages every compile unit the runtime would build and compiles it in
process; the authority line names the program and its exit status, and reads
the same with `--deep` as without it. The verdict is the first word, and `pf
spec validate` itself exits 0 with either verdict, so a script reads the word
([Known issues](../known-issues.md#pf-spec-validate-and-its-exit-status)).
The [deep gate](../glossary.md#deep-gate) needs every service placed by its id, which is why this command
takes `radio.problem.json` and not the `spawn` form the deployment uses ([The
authoring route](authoring-route.md#the-radio-stations-two-definitions)).

`--no-advisories` suppresses `coverage.` informational items and only those.
When you drive the application directly instead of going through a conductor,
the same gate is `build/pf_App --problem <doc> --source-root <dir> --dry-run
--deep`, and there `--deep` requires `--dry-run`: the gate compiles the
staging plan, and the plan is what the dry-run path stops at.

### What a refusal looks like

A refused document prints `REFUSED` and one line per refusal, each carrying a
stable code and the exact JSON Pointer it fired at. The worked examples of the
prompt pack include a press shop whose services are placed by a registry
query, not by id:

```bash
build/pf spec validate --file promptpack/examples/natural_language/flat_dw_query/document.json --source-root promptpack/examples/natural_language/flat_dw_query --deep
```

```
REFUSED  /home/user/dev/repos/resolvium_foundational_framework/promptpack/examples/natural_language/flat_dw_query/document.json
  authority  pf_App --dry-run (exit 4)
  error [placement.deep_requires_explicit] /topology/nodes/line_east/services/priceSubproblem/placement: deep validation requires resolved service ids; this binding uses query placement -- make it explicit, or validate without --deep
  error [placement.deep_requires_explicit] /topology/nodes/line_west/services/priceSubproblem/placement: deep validation requires resolved service ids; this binding uses query placement -- make it explicit, or validate without --deep
  error [placement.deep_requires_explicit] /topology/nodes/press_shop/services/priceMaster/placement: deep validation requires resolved service ids; this binding uses query placement -- make it explicit, or validate without --deep
```

That is the shape of a refusal worth recognizing: one item per query-placed
binding, and **no `zimpl.` line anywhere in the report**, because the gate
refused without compiling anything. A report that refuses one thing and stays
silent about everything downstream of it is telling you the truth about how
far it got.

Match on the code, edit at the pointer, and run both gates again. Every code,
its pointer form, and a one-line repair are in [Problem
input](../reference/api/problem-input.md); [Workflow overview](workflow.md)
covers the two gates and the order they run in.

### `pf deploy`

```bash
build/pf deploy plan radio_station.spawn@1 | head -n 12
```

```
plan radio_station.spawn@1  profile local
  problem      radio_station_spawn  root station
  domain       440 / inforepo port 12540
  infoRepo     spawn
  actions      5
    spawn  register [reg]
      readiness  process_banner, deadline 30s (banner 30s)
    spawn  overallProblem [ovr]
      readiness  registry_registration, deadline 60s (banner 30s)
    spawn  priceMaster [rmp]  station/priceMaster
      readiness  registry_registration, deadline 60s (banner 30s)
    spawn  priceSubproblem [sub1]  studio_a/priceSubproblem
```

`plan` prints exactly what `start` would execute and changes nothing of the
deployment: it starts no service, creates no directory, opens no model file,
and touches no registry. (Like any `pf` command, it starts a conductor when
none is answering.) An operator has to be able to read a deployment before
consenting to it, and a planning verb that consulted the registry could not be
run twice with the same answer. `plan` and `start` take `--profile <file>`, a
[deployment profile](workbench-tutorial.md#the-launcher-starts-it) that says
which host runs each service and by which means; without it the deployment is
`local`, on this host. Give the profile's path: at this release a bare name is
refused, `local` included, although the usage offers one (a [known
issue](../known-issues.md#a-bare-profile-name)). A deployment's services trust
one another: nothing on the wire is authenticated, and a lost service's solve
is not recovered ([Known issues](../known-issues.md#nothing-on-the-wire-is-authenticated);
[A lost service is not recovered](../known-issues.md#a-lost-service-is-not-recovered)).

Three action kinds come straight from the placement modes the document already
spells: an explicit placement becomes `attach`, a query becomes `discover`, a
spawn becomes `spawn`, and an ordered `auto` list becomes whichever
alternative wins. A binding with alternatives prints its fallback chain, each
arm with the reason it would be taken.

Every action carries **its own** readiness deadline, and a spawned process
carries two: one for its startup banner never appearing, one for the fact that
decides readiness never becoming true. The two failures need different next
steps, so a deadline that fires names its service. Readiness is three kinds
this build observes: a process banner, a registry registration, and a registry
query.

```bash
build/pf deploy start radio_station.spawn@1
```

```
deployment radio_station.spawn-r1-33.1-5378b834
  owned      6
  discovered 0
  ready  inforepo  infoRepo  pid 47
  ready  reg  register  pid 54
  ready  ovr  overallProblem  pid 64
  ready  rmp  priceMaster  pid 74
  ready  sub1  priceSubproblem  pid 84
  ready  sub2  priceSubproblem  pid 93
```

Each row of the deployment is in one of six states: `planned`, `spawning`,
`ready`, `bound` (discovered or attached: a process this deployment did not
start and never signals), `draining`, or `exited`. `pf deploy status` prints
the same census later:

```bash
build/pf deploy status | head -n 6
```

```
deployment radio_station.spawn-r1-33.1-5378b834
  owned      6
  discovered 0
  ready  inforepo  infoRepo  pid 47
  ready  reg  register  pid 54
  ready  ovr  overallProblem  pid 64
```

`pf deploy stop` drains what this deployment started, through TERM and, 10 s
later, KILL, and reports what it left running because it never started it. It leaves
the deployment's directory on disk, and that directory holds a copy of every
service's program: nothing removes it. Remove the deployments you no longer
need by hand, when no conductor is running ([What stays on
disk](../getting-started/installation.md#what-stays-on-disk)). `pf deploy
restart <instance>` drains one row the deployment started and starts it again
with its own action. It is the operator's command and never runs on its own,
and it refuses, by name, an instance it does not know, a row it does not own,
the discovery repository's process, and a row whose channel was lost:

```bash
build/pf deploy restart sub2 | head -n 3
```

```
restarted sub2  restartCount 1  drainedBy term  previous pid 93  pid 108  ready
deployment radio_station.spawn-r1-33.1-5378b834
  owned      6
```

The new process registers anew and holds nothing of the old one's campaign: a
restart brings back a service, not a run ([A service
restarted](pause-resume.md#a-service-restarted)).

What `pf deploy` can start is bounded by the service directories staged beside
the application. A `spawn` placement starts one master, from `rmp`, and at
most three leaves, from `sub1`, `sub2`, and `sub3`, and a second master or a
fourth leaf is a plan error, stated by name. A leaf the document places by its
id is started only where a deployment profile says to spawn it, from a copy of
`sub1` with its id rewritten; otherwise a binding placed by id is attached to
a service that is already running. A profile can put a leaf on another host,
through that host's [launcher](../glossary.md#launcher), under the repository form of discovery only: the conductor starts no remote service under Real-Time Publish-Subscribe
(RTPS), the other form ([The
network](../getting-started/network.md#the-two-forms-of-discovery), and a
[known issue](../known-issues.md#the-conductor-starts-no-remote-service-under-rtps)). The larger trees of these pages, the
[nested example](nested-example.md) among them, are started by the test
harness's scripts, which stage their own services.

### `pf run`

```bash
build/pf run radio_station.spawn@1 --wait 120
```

```
run radio_station.spawn-r1-33.1
  status       optimal / proven
  objective    7.0
  exit         0
  results      /home/user/.plasticfog/runs/radio_station.spawn-r1-33.1/results.json
  correlation  radio_station_spawn@r1.224677cbf88e-1012.a98fe678966725ac
```

A run's id is the application's name, its revision (`-r1`), the conductor's
process id, and a number that the conductor counts from 1 over the runs it
starts and the commands it sends: `radio_station.spawn-r1-33.1` is conductor
33's first, and a run after a pause and a resume is its `.4`, not its `.2`.
Where an earlier conductor that had the same process id left a directory of
that name, the id takes `~2`, `~3`, and so on, so that no run reads another's
answer.

`--wait` bounds how long the client waits for the run, and defaults to the
definition's `execution.results.waitSeconds`, 600 s unless the definition sets
it; `--wait-services` bounds how
long it waits for the [constellation](../glossary.md#constellation) to be ready. The objective line reads
`(not observed)` rather than a number when the run produced none, which is a
different fact from producing zero. A run that ended with an answer and no
proof of it prints its summary and exits 10.

Submission runs the staged application as a child process rather than calling
a library in the daemon: a submission ends by shutting down its Data Distribution Service (DDS)
participant, which is process-global, so a resident daemon could serve only
one in-process submission ever.

A constellation runs one campaign at a time. A submission made while another
campaign runs, yours or anyone's, waits at the root in the order of arrival,
and the application prints a `state.submission_queued` line with its place.
Its [results window](../glossary.md#results-window) keeps running while it waits: `--wait` counts from the
submission, not from its start, so size it for the campaigns ahead as well as
for your own. The root holds at most 16 waiting submissions, and refuses the
next at once (`state.submission_refused`, and the application exits 9).

### `pf status`

```bash
build/pf status
```

```
1 run(s)
  radio_station.spawn-r1-33.1  optimal  exit 0
```

A run's status is its answer's status word (`optimal`, `feasible`,
`infeasible`, `unbounded`, `time_limit`, `iteration_limit`, `halted`, `error`,
or `unknown`), or, when no answer arrived, `conductor_stopped`,
`deadline_exceeded`, or `no_envelope`. `--run <id>` narrows the list to one
run.

### `pf results`

```bash
build/pf results radio_station.spawn | grep -E '"(label|runId|status|objective|rootFinalCount|intermediateLocalCount)"'
```

```
        "status": "optimal",
      "label": "root_final",
      "runId": "radio_station.spawn-r1-33.1",
  "intermediateLocalCount": 0,
  "rootFinalCount": 1,
      "objective": 7.0,
      "runId": "radio_station.spawn-r1-33.1",
      "status": "optimal"
```

The reply is a JSON document: one event for each envelope the run's [results
document](../glossary.md#results-document) carried, with its label (`root_final` for the root's final answer,
`intermediate_local` for any other), its run, and the envelope as the document
carried it, then the counts and the runs. A plain query and a follow
(`--follow`) are two verbs on the wire rather than one verb with a flag,
because they answer differently: a query returns rows, a follow streams them
as events from a resumable cursor. The client hides that; the protocol does
not blur it. `--export <file>.jsonl` writes one JSON object per line, one line
per result event and nothing else, so a consumer can compare two exports
without knowing which lines to skip. Ingestion is document-granular: one row
per envelope the run's own results document carried, stored as the document
carried it.

The answer itself is in the run's results document, which the `pf run` output
named; [What an answer says](#what-an-answer-says) reads three.

### `pf command`

The verbs are `pause`, `resume`, `stop`, and `patch`. `--target` names a node
of the run's [topology file](../glossary.md#topology-file); without it the command addresses the whole
problem. The reply distinguishes **published** from **acknowledged**, and
names the acknowledgment semantics it is reporting under, because a command
that went out and a command that was taken up are different facts: for
`pause`, `resume`, and `patch`, exit 0 means every target acknowledged; for
`stop`, which no service acknowledges, it means the command was published
(`ackSemantics` reads `publish_only`). A command document can carry three more
verbs, `start`, `halt` (which ends the service's process, where `stop` ends
the campaign), and `request_results`; the application sends those, with
`pf_App --command <document>`, and `pf command` does not.

A command is read at a pricing round's head, so a command sent to a campaign
that has ended, or that is in its last round, is refused. [Pause, resume, stop, and related
commands](pause-resume.md) shows a pause and a resume on a running
problem. A stop takes effect at the head of the root's next pricing round, not
at once: the round in flight runs to its end first, and on a large tree that
can take minutes ([Known issues](../known-issues.md#a-stop-waits-for-the-round-in-flight)). The stop is the clean
way to end a campaign; stopping every service at once is not.

`pf command patch --target <node|service id|model> --limit KEY=VALUE` changes
a limit of the running campaign from its next wait, for that campaign only: it
never makes a new revision. The keys are `replyTimeoutSeconds`,
`readinessSeconds`, `innerIterationBound`, `engineTimeLimitSeconds`, and
`innerTimeLimitSeconds`, each a whole number, and a key that no service at the
target reads is refused by name. A patch sent as a document through the
application (`pf_App --command`) is tested in a running campaign; the document
that `pf command patch` writes is tested, and the command itself has not been
run against a campaign by any test. Sent when no campaign runs, it is refused:

```bash
build/pf command patch --target studio_a --limit engineTimeLimitSeconds=60; echo "exit $?"
```

```
pf: run_failed: pf_App --command exited 9 (published; a target answered with a structured failure)
exit 1
```

No `pf` verb sends an update. An update document goes through the application,
`pf_App --update <file> --against <topology file>`: it sends the new revision
to the services bound to the changed model or data and to each master above
them whose compiled text changes, and solves nothing, so a run of the new
revision is a submission of its own ([Pause, resume, stop, and related
commands](pause-resume.md#held-updated-during-the-hold-resumed)). Its exit 0 says
that the update was distributed, not that every service took it up (a [known
issue](../known-issues.md#an-update-the-services-refuse)). The new revision's definition is written beside
the topology file, and the catalog does not see it: import it to keep it
there. What each node does with the revision is on
[Re-optimization](re-optimization.md).

### `pf campaign`

```bash
build/pf campaign start radio_station.spawn@1 --wait 120 | grep -E '"(campaignId|mode|runsStarted|runsSucceeded|stopReason)"' && build/pf campaign status | grep -E '"(campaignCount|note)"'
```

```
  "campaignId": "radio_station.spawn-c33.1",
  "mode": "once",
      "campaignId": "radio_station.spawn-c33.1",
  "runsStarted": 1,
  "runsSucceeded": 1,
  "stopReason": "mode_once: a single submission is the whole campaign",
  "campaignCount": 1,
  "note": "campaigns execute synchronously on the connection that started them, so this reports campaigns that have already returned; a campaign in flight is observed through campaign.start's own event stream"
```

`pf campaign` runs one revision as its `runSpec` says, once or on a schedule;
each submission in it is a **run**, with its own run id, its own directory,
and its own row in the results plane. Here the word names the series of runs;
elsewhere a [campaign](../glossary.md#campaign) is one solve by one master,
and each run of a `pf campaign` is one such solve at the root. A plain `pf
run` is a series of one run, not as a special case, but because an absent
`runSpec` is configured as mode `once` and the two paths are one path.

The scheduler is a pure decision engine. Modes are `once`, `counted`,
`continuous`, and `interval`; overlap policy is `skip` or `queue`; stopping is
by count, by a run ceiling, by consecutive failures, or by the budget you
passed with `--budget`. The cadence grid is anchored at the campaign's origin
rather than at each run's end, so a cadence cannot drift by each run's
duration. The runs of a campaign run one after another, so the overlap policy
decides what a tick that falls due during a run does: `skip` records it as
passed, and `queue` runs it as soon as the run ends. No verb stops a `pf
campaign`: it ends by its own stopping rule or its budget, or when the
conductor is stopped. `pf campaign status [--campaign ID]` reports the
campaigns that have returned; a campaign in flight is followed through what
`pf campaign start` prints.

### `pf logs`

```bash
build/pf logs --service rmp | grep -E '"(lineCount|structuredCount)"' && build/pf logs --service rmp | grep '"line"' | tail -n 2 | cut -c1-150
```

```
  "lineCount": 271,
  "structuredCount": 40
      "line": "[rmp|74|2026-12-31T09:47:32Z] {\"timestamp\":\"2026-12-31T09:47:32.811Z\",\"severity\":\"info\",\"category\":\"solver\",\"code\":\"solv
      "line": "[rmp|74|2026-12-31T09:47:32Z] Published OVERALL_RESULTS to service 1012 (correlation radio_station_spawn@r1.224677cbf88e-1012.d23b1d072
```

The log router fans in the streams the supervisor captured, labeled by
service, process id, and UTC time, and answers with a JSON document of the
lines and their counts. `--level` filters structured records only, and
`--terminal tmux` presents the streams one per service. At this release
`--follow` returns at once, as a plain call does, and a cursor is not applied:
each call returns the lines from the start ([Known
issues](../known-issues.md#reading-logs)). A positional `app[@rev]` names the **policy**
rather than the logs: the streams belong to the deployment, and what the
document contributes is the `observability` block that says how they should be
presented.

### `pf promptpack build`

```bash
build/pf promptpack build --mode natural_language --out /tmp/pack.txt
```

```
prompt pack  mode natural_language  packVersion 1.0.0
  root       /home/user/dev/repos/resolvium_foundational_framework/promptpack
  snapshot   capabilities/generated_capability_snapshot.json   REGENERATED
  4062 words  25520 bytes  core/core_protocol.md
  521 words  5532 bytes  schemas/response_envelope.schema.json
  312 words  2720 bytes  schemas/clarification.schema.json
  349 words  4553 bytes  capabilities/generated_capability_snapshot.json
  876 words  5328 bytes  modes/natural_language.md
  367 words  2254 bytes  examples/natural_language/flat_dw/request.md
  1608 words  13912 bytes  examples/natural_language/flat_dw/envelope.json
  525 words  2867 bytes  examples/natural_language/nested_price/request.md
  3018 words  25042 bytes  examples/natural_language/nested_price/envelope.json
  605 words  3698 bytes  examples/natural_language/flat_benders/request.md
  2188 words  18548 bytes  examples/natural_language/flat_benders/envelope.json
  561 words  3216 bytes  examples/natural_language/mixed/request.md
  3230 words  27070 bytes  examples/natural_language/mixed/envelope.json
  3564 words  21817 bytes  repair/validation_repair_protocol.md
  TOTAL      21786 words, 164038 bytes
  sha256     cb6a57e3385a8c1fbaad740e7db233d60b2936f7e6fec4368f0b38f7317617ef
  written to /tmp/pack.txt
```

Without `--out`, the pack goes to standard output and the report to standard
error, so a caller that pipes the pack somewhere gets the pack and nothing
else. The capability snapshot is regenerated from the build's own codec and
solver-engine registry before assembly, so a pack can never carry a capability
statement older than the build that answers for it. It is written into the
tree, as `promptpack/capabilities/generated_capability_snapshot.json`: on a
host where cuOpt does not load, the snapshot marks `cuopt` not executable, and
`git status` shows the file changed. [Authoring with a language model](llm-authoring.md)
covers what the pack contains and how it is used.

### Stopping

```bash
build/pf deploy stop | head -n 3 && build/pf conductor stop
```

```
deployment radio_station.spawn-r1-33.1-5378b834 stopped
drained (this deployment started these)
  inforepo  infoRepo  exit 0
conductor 33 is stopping
```

## What an answer says

Three answers of the release, each read from its results document by the same
`grep`. The first is the radio station's, from the run above:

```bash
f=$(ls -d ~/.plasticfog/runs/radio_station.spawn-r1-*.1 | head -n 1)/results.json; grep -E '"(status|proofStatus|contract|objectiveValue|bestBound|gap|rounds)"' $f; grep -A4 '"diagnostics"' $f | cut -c1-110
```

```
    "bestBound": 7.0,
    "gap": 0.0,
    "objectiveValue": 7.0,
    "rounds": 0,
    "status": "optimal",
  "proofStatus": "proven",
    "diagnostics": [
      "produced by RMP module 286156345221914820 on RMP service 1038",
      "true_bound=7; alps_global_lb=7; incumbent=7; tolerance=absolute=9.9999999999999995e-07,relative=none",
      "proof=certified_mip;trust=shipped_models;probe=0/0_agree_at_ustar",
      "bound_lagrangian=6.9999999999999991; bound_certificate=7; bestBound is the certificate's (the fused MIP
```

The word is `proven`, with no `contract`: the root solved its children's
models together as one integer program at [round zero](../glossary.md#round-zero) and issued a certificate
(`proof=certified_mip`), which rests on the models the children shipped
(`trust=shipped_models`), and the bound from the children's own exact pricing
(`bound_lagrangian`) closed it. `rounds` is 0 because the one exchange came
before the first pricing round.

The second is a test document of the repository, run by the harness's document
runner, which starts the services a definition names on a private
constellation. Each of its two leaves makes a binary choice that sets a
quantity the root pays for:

```bash
tests/e2e/run_document.sh --problem tests/fixtures/cross_component/hidden_integer_choice/definition.problem.json --source-root tests/fixtures/cross_component/hidden_integer_choice --domain 440 --inforepo-port 12540 --expect 6.0 --expect-proof proven_under_contract --workdir ~/pf-first/hidden --keep | grep -E '^(objective|bound|RESULT)'; f=~/pf-first/hidden/app/results.json; grep -E '"(status|proofStatus|contract|objectiveValue|bestBound|gap|rounds)"' $f; grep -A4 '"diagnostics"' $f | cut -c1-110
```

```
objective=6.0
bound=6.0
RESULT: PASS (document hidden_integer_choice/definition.problem.json, 3s)
  "contract": "shipped_models",
    "bestBound": 6.0,
    "contract": "shipped_models",
    "gap": 0.0,
    "objectiveValue": 6.0,
    "rounds": 0,
    "status": "optimal",
  "proofStatus": "proven_under_contract",
    "diagnostics": [
      "produced by RMP module 5415062079412912120 on RMP service 1038",
      "true_bound=6; alps_global_lb=6; incumbent=6; tolerance=absolute=9.9999999999999995e-07,relative=none",
      "proof=certified_mip;trust=shipped_models;probe=0/0_agree_at_ustar",
      "bound_lagrangian=3; bound_certificate=6; bestBound is the certificate's (the fused MIP's, over the mode
```

The word is `proven_under_contract`, with the contract `shipped_models`. The
root issued the same kind of certificate, but here the bound from the
children's own exact pricing is 3 (`bound_lagrangian=3`), below the
certificate's 6, so it does not close the certificate: the answer is proved on
the models the children shipped, and the word says so. The runner compared the
objective with the [hand oracle](../glossary.md#hand-oracle), 6, and checked the word.

The third is a demand revision of a 4,096-device tree, answered on a GPU root
under the application contract (measured on the release commit). The same
`grep` printed, and its diagnostics ended with these two lines:

```
  "contract": "app1e-9",
    "bestBound": 3446.2110500773501,
    "contract": "app1e-9",
    "gap": 6.3215643490106091e-11,
    "objectiveValue": 3446.2110502952046,
    "rounds": 0,
    "status": "optimal",
  "proofStatus": "proven_under_contract",
      "proof=at-oracle;contract=app1e-9",
      "seeds_close=incumbent"
```

The word is `proven_under_contract`, and `contract` names the term it rests
on: `app1e-9`, the application contract at the tolerance 1e-9. Round zero did
not close on the master's value, and the step after it closed on the
incumbent: `seeds_close=incumbent`. The other ways it closes are `exact_point`
and `admitted_point`. The glossary's [What an answer
says](../glossary.md#what-an-answer-says) defines every word.

## Errors

A verb that fails answers with a code from a closed vocabulary rather than
prose: `unknown_verb`, `version_mismatch`, `bad_request`, `not_found`,
`ambiguous`, `invalid_document`, `run_failed`, `unavailable`, `internal`.

`unavailable` earns its place beside `run_failed`: "this conductor was started
without a constellation to talk to" and "the submission failed" call for
completely different responses, and collapsing them into one code would make
the first look like the second.

An error may attach detail (`ambiguous` attaches its candidates, `run_failed`
attaches the run record), but detail may never rewrite the code or the
message, so a reply cannot lie about what kind of failure it is.
