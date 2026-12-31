# The conductor control API

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

This memo is the reference for the front end the Workbench & Engines campaign
landed in pass **W2**: a thin `pf` CLI speaking JSON Lines over a Unix-domain
socket to a resident `pf_Conductor`, which reaches the runtime through the same
staged `pf_App` the end-to-end harness already proves.

It records the wire contract, the verb table, the error vocabulary, the
single-instance discipline, the two decisions the CLI is allowed to make on its
own, and -- at length, because it is the pass's central engineering fact -- why
`run.submit` execs a process instead of calling a library.

```
  pf  --(JSON Lines over AF_UNIX)-->  pf_Conductor  --(fork/exec)-->  pf_App
                                            |                           |
                                       pf_Catalog                   OpenDDS
```

**Nothing in the runtime changed.** `pf_App`, the five services, the codec, the
schema and the results envelope are untouched, not relinked, and not
recompiled. The eight enumerated end-to-end lanes are byte-stable against their
pre-pass baseline.

---

## 1. The socket

| | |
|---|---|
| Path | `$PF_CONDUCTOR_SOCK` when set and non-empty, else `$HOME/.plasticfog/conductor.sock` |
| Directory mode | `0700` |
| Socket mode | `0600` |
| Lock | `<socket path>.lock` |

The directory mode is set with an explicit `chmod` **after** `create_directories`
rather than relying on `mkdir`'s mode argument, because that argument is masked
by the process umask. A world-readable control-socket directory would then be a
decision made by omission. This is the same rule `pf_Catalog` applies to
`$HOME/.plasticfog`, and it is stated in both places rather than assumed once.

The socket mode is likewise set with `chmod` after `bind`. The window between
the two calls belongs to this process; the alternative -- trusting the caller's
umask -- is how a control socket ends up world-writable on one machine and not
on another.

**`$PF_CONDUCTOR_SOCK` is honored everywhere**, by the daemon, by the CLI and
by the unit suite, which is what lets the end-to-end lane run a conductor whose
socket, lock, catalog and run directory are all inside its own run directory. A
lane that used the developer's real socket would be a lane that could not run
twice at once, and a lane that used the developer's real catalog would be
worse.

---

## 2. Framing

**One JSON object per line, newline-terminated, compact.** Serialization is
`pf_Json`'s deterministic form -- object keys in lexical order -- so a reply is
reproducible byte for byte from the same state.

```
request   {"v":1,"id":<any JSON>,"verb":"...","args":{...}}
ok        {"id":...,"ok":true,"data":{...}}
error     {"id":...,"ok":false,"error":{"code":"...","message":"...", ...}}
event     {"id":...,"event":{...}}                   streaming verbs only
done      {"id":...,"ok":true,"done":true}           terminates a stream
```

A streaming verb emits zero or more `event` lines and then one terminal reply.
When that reply carries a payload it is an `ok` line with **both** `data` and
`done: true`, so a single reader serves both shapes. `run.submit` is the one
streaming verb in v1; it emits a `submitting` event naming the run and the
document before the child is started.

The client holds one request at a time and takes only the lines that carry its
id: a reply or an event with another request's id, or with none, fails the call
(`reply id does not match the outstanding request`).

Three properties are deliberate:

* **A reply is never pretty-printed on the wire.** A reader that splits on
  `\n` has to be able to trust that a newline ends a message.
* **The `id` is echoed byte for byte, whatever JSON type it had** -- integer,
  string, anything. A server that normalized a client's correlation token into
  its own preferred type is a server whose clients cannot match replies to
  requests. The id is also recovered from a request that is otherwise
  *rejected*, because a client whose request failed still has to know which one
  failed.
* **An error `detail` may add fields but may never rewrite `code` or
  `message`.** `ambiguous` attaches `candidates`; `run_failed` attaches the run
  record. Neither can make the reply lie about what kind of failure it is, and
  that guard is asserted.

---

## 3. Verbs

### 3.1 The v1 table

| Verb | Args | Answers |
|---|---|---|
| `ping` | -- | `pong`, `protocolVersion`, `pid`, `socket`, `catalog`, `appDir`, `runRoot`, `domain`, `inforepoPort`, `runs` |
| `conductor.stop` | -- | `stopping`, `pid`; the daemon exits **after** the reply is written |
| `capabilities` | -- | the document of section 6 |
| `spec.import` | `file`, `author?`, `note?` | `app`, `rev`, `parentRev?`, `identicalToParent`, `contentHash`, `sourceHash`, `validationStatus`, `appIdOrigin`, `storedSources[]`, `unresolvedSources[]`, `unresolvedCount` |
| `spec.show` | `ref`, `view=canonical\|summary` | metadata always; `canonicalDocument` under `canonical`, a projection under `summary` |
| `spec.search` | `query` | `candidates[]` (ranked), `candidateCount`, `textSearchMode` |
| `spec.validate` | `ref` \| `file`, `sourceRoot?` | `valid`, `exitCode`, `refusals[]`, `authority`, `logPath` |
| `spec.diff` | `a`, `b` | `identical`, `removed`, `added`, `coarse`, `hunks[]`, both content hashes |
| `spec.export` | `ref`, `outDir` | `written[]`, `fileCount` |
| `run.submit` | `ref` \| `file`, `wait?`, `waitServices?` | `runId`, `resultsPath`, `objective`, `status`, plus the whole run record; the `submitting` event carries `waitSeconds`, `waitFrom` (`argument`, `conductor` or `definition`) and `deadlineSeconds` (exec-update1). Without `wait` (and without the conductor's own `--wait SEC`) `pf_App` is launched with NO `--wait`, so the definition's `execution.results.waitSeconds` is the window (until exec-update1: always `--wait 300`) |
| `run.command` | `verb` (`pause\|resume\|stop`), `target?`, `runId?`, `wait?` | `published`, `acknowledged`, `ackSemantics`, `exitCode`, `commandDocument`, `against` |
| `run.status` | `runId?` | `runs[]` (the finished runs, then those in flight, `inFlight: true`), `runCount`, `persistent` |
| `deploy.plan` | `ref`, `profile?` (W3; net3b: `local` is built in, any other value names a file -- `pf deploy plan <app[@rev]> --profile NAME\|FILE`, `$HOME/.plasticfog/profiles/<NAME>.json` or the path when it carries a slash) | the plan document (deployment_supervisor.md s1): `app`, `rev`, `profile`, `domain`, `inforepoPort`, `stagingRoot`, `infoRepo`, `actions[]`, `actionCount`, `fallbacks[]`, `errors[]`; under a file profile (net3b, s11) also `profileFile`, `conductorHost`, `hosts`, `onChannelLoss`, `infoRepo.host` and `infoRepo.address`, and per action `host`, `address`, `provider` (`local\|launch\|ssh`), for a channel `launcher`, `remoteStagedDir`, `remoteRunDir`, for `ssh` `sshTarget`, `envScript`; `profile local` prints the W3 document byte for byte |
| `deploy.start` | `ref`, `profile?` | the status document (below) plus `app`, `rev`, `plan`; the `plan` event; net3b: refused by name BEFORE any spawn when a host's `pf_Launch --version` is not this conductor's commit (`run_failed`, `host <h> runs commit <c>; this conductor is <c'>`), leaving no deployment; net4c (B136): after `deploy stop` a second `deploy.start` is refused by name, `unavailable`, `this conductor's deployment '<id>' is stopped; a conductor serves one deployment in its life: stop this conductor and start another` -- one deployment per conductor life (deployment_supervisor.md s9), the stopped deployment's record kept for `deploy.status` |
| `deploy.status` | -- | `deployed`, `deployId`, `deployDirectory`, `processes[]` (per row `instance`, `serviceRole`, `binding`, `binary`, `owned`, `status`, `readiness`, `pid`, `logPath`, ...; under a file profile `host`, `provider`; for a channel `channelPid`, `remotePid`, `remoteRunDir`, `channelState` (`attached\|lost\|reattaching <n>\|exited`), `reattachCount`, `drainedBy`, `channelNote`), `ownedCount`, `discoveredCount`, `plan`, `staleSweepAtStartup` (`runRoot`, `removed[]`, `kept[]`, `signalled`, and `remoteSurvivors[]` when a probe found a live one) |
| `deploy.stop` | -- | `deployId`, `drained[]` (per entry `instance`, `pid`, `exitCode`, `note`; under a file profile `host`, `provider`; for a channel `remotePid`, `remoteExitCode`, `drainedBy` (`term\|eof\|kill\|none`), `channelNote`), `leftRunning[]`, `notSignalled[]` |

| `deploy.restart` | `instance` | net4b (19.D5, NB4-8): the status document plus `restarted{instance, restartCount, wasLive, drainedBy, previousPid, previousRemotePid?, pid, remotePid?, status, readiness, runDirectory, startedUtc}`; refused by name -- `not_found` (an unknown instance, no deployment), `unavailable` (a row the deployment does not own, the InfoRepo, a channel `lost` or `reattaching`), `run_failed` (the new life never became ready; the row keeps its failure) |

The four `deploy.*` rows were added by net3b (row 19.D3) as the verbs stand
after W3 and net3b; `deploy.restart` by net4b (row 19.D5; the row's
`restartCount`, `channelLostUtc` and `lastAttemptUtc` fields are net4b's too);
the rest of the table is the W2 record. `--profile` is the
CLI's spelling of `profile`; the profile's shape and every one of its refusals
are deployment_supervisor.md s11.

### 3.2 What is deliberately NOT in v1

**Superseded; this section records the W2 state.** `deploy.*` was implemented at
W3 and `results.*` and `logs.*` at W4. All three are in `knownVerbs()`,
`deferredVerbPrefixes()` returns an empty list, and the non-empty
`deferredVerbPrefixes` in the section 6 example belongs to the same W2 record.
The rule below still governs any verb a build names ahead of implementing.

`deploy.*`, `results.*` and `logs.*` answer **`unknown_verb`** -- the same code
a typo gets. Only the message differs, and it names the pass that adds them
(W3 for deployment, W4 for result streaming and logs).

That is a decision, not an oversight. A verb that answered `not_implemented`
would be a verb this build half-owns: a client could reasonably probe for it,
find it "known", and build a code path around a capability that does not exist.
The capabilities document lists the deferred prefixes explicitly, so a caller
who wants to know what is coming reads it there rather than discovering it by
guessing at verbs.

### 3.3 The error vocabulary

| Code | Meaning |
|---|---|
| `unknown_verb` | not in the table -- including the deferred prefixes |
| `version_mismatch` | `v` absent, or not 1. Decided **before** the verb is looked at |
| `bad_request` | unparseable line, missing or ill-typed argument |
| `not_found` | nothing in the catalog or the run registry matched |
| `ambiguous` | several candidates, or one that is not an identity match |
| `invalid_document` | the document could not be ingested |
| `run_failed` | the submission or command ran and did not succeed |
| `unavailable` | this conductor is not configured for that (no catalog, no `--app-dir`, wrong domain), or a run's transport configuration could not be generated or written whole (no child is started) |
| `internal` | anything the daemon did not expect |

`unavailable` earns its place beside `run_failed`. "This conductor was started
without a constellation to talk to" and "the submission failed" call for
completely different operator responses, and collapsing them into one code
would make the first look like the second.

**What a child's exit means (notify1b, 19.B37; NB-3).** `run.submit` reads the
`pf_App` exit through `pf_ConductorReadRunExit()`: 0 is a success; **11**
(completed degraded: `optimal`, a block priced by its master in place of its own
service) is a SUCCESS WITH A WARNING -- the reply is ok, the run keeps
`exitCode` 11 and its `status`, its data carries `warning`
(`completed_degraded: ...`), a campaign counts it in `runsSucceeded` and resets
`consecutiveFailures`, and `fail_fast` does not stop on it; `pf run` prints one
`warning` line after the run's `exit` line and returns 0. Every other non-zero
exit is `run_failed`, and **12** names the halt (`pf_App exited 12 (halted)`).
The run's data carries the results document's proof word as `proofStatus`
(absent where no document carried one), and `pf run` prints it beside the
status (`status       feasible / unproven`). **10** (an answer that arrived
without a proof: `feasible`, or a limit with its point and bound) is a
`run_failed` reply on the protocol, as above, so a campaign counts it as it
counts a failed run; `pf run` prints it as the answer it is -- the run's
summary, the reason exit 10 stands for and the run's log, and no `run_failed`
line -- and returns 10, apart from a failed run's 1 and a proven answer's 0.
Every other failed run is printed with its summary, the reason its exit stands
for (`pf_SubmissionExit.h`, `exitMeaning()`; the conductor's own message where
the conductor ended the child) and the path of its log, then the
`pf: run_failed: ...` line on stderr, and `pf run` returns 1.
`run.command` reads its child through `pf_ConductorReadCommandExit()`: 0 as
before; **3** (`command.not_acknowledged`) is `published: true`,
`acknowledged: false`; **9** is `published: true` with the target's structured
failure; 4, 6 and every other exit are not published. Only 0 is a success, so
3 and 9 stay `run_failed` replies (their message names which) and `pf command`
exits non-zero for an unacknowledged command.

---

## 4. `run.submit`: plan B, and the measurement that chose it

The pass offered two routes. **Plan A** links the submission library into the
daemon and calls it. **Plan B** execs the staged `pf_App` with its documented
flags and consumes the `--out` results document -- process-level reuse of
exactly what the harness proves.

**This build takes plan B**, and the deciding fact is not a preference:

> `pf_Submit_Flow::run()` ends **every** path -- all twenty-three of them -- with
> `participant.deleteParticipant()` followed by `TheServiceParticipant->shutdown()`.

That second call is OpenDDS's process-global singleton shutdown, and it is
one-way. A resident daemon that served one `run.submit` in-process could not
serve a second: the first submission would take the process's entire DDS
service down with it, and every later verb would fail in a way that looked like
a transport fault rather than like the design error it is.

Making the flow re-entrant means restructuring participant lifetime inside
`pf_Submit_Flow.cpp` -- hoisting the participant out of `run()`, deciding who
owns it across the submit, update and command paths, and re-proving all eight
lanes against the change. That is far more than the declaration-only change the
pass sanctions, and it is a runtime edit in a pass whose whole claim is that it
makes none.

A second fact points the same way. `pf_Submit_Flow.cpp` is a **source of the
`pf_App` executable**, not a library. Reaching it would mean either extracting a
library out of `pf_App`'s source list -- editing a target this pass holds
read-only -- or compiling the whole submission path a second time with OpenDDS,
the generated IDL, and DIP behind it.

### 4.1 What plan B costs, stated plainly

* **The conductor creates no DDS participant.** It holds `--domain` and
  `--inforepo-port` as configuration and passes `-DCPSInfoRepo localhost:<port>`
  to each child exactly as `tests/e2e/run_nested.sh` does. A participant created
  here would join the constellation's discovery for the life of the daemon and
  be used for nothing, which is a claim rather than a capability.
* **`--domain` is therefore CHECKED rather than passed.** `pf_App` reads its
  domain from `pf_Domain_Id.ini` in its working directory; there is no flag to
  hand it one. So a conductor configured for domain 250 and pointed at staging
  for another domain would submit, silently, into the wrong constellation.
  `ensureRuntime` compares the two and refuses with `unavailable` when they
  disagree. That refusal is what gives the flag a real job in a daemon that
  creates no participant of its own.
* **Per-submission process cost.** Every `run.submit` pays a `pf_App` startup:
  participant creation, discovery, and the document parse. The harness measures
  that at roughly a second on this fixture. A resident-participant design would
  amortize it; W3 or a later pass may revisit that, and section 9 records what
  it would take.
* **Cancellation is process-level.** The conductor bounds each child with the
  submission's window plus a grace margin (`childGraceSeconds`, 60 s), then
  `SIGTERM` and `SIGKILL`. The window is the `wait` argument, else the
  conductor's own `--wait SEC`, else -- since exec-update1 -- the definition's
  `execution.results.waitSeconds` read from the document the run names (the
  codec's default, 600, when it states none).
  There is no finer-grained cancel in v1.

### 4.2 What plan B buys

The submission path executed by `pf run` is, instruction for instruction, the
path the eight enumerated lanes execute. There is no second implementation of
placement translation, of registry waiting, of graph projection, or of envelope
collection that could drift from the first. When the wb-basic lane reaches the
nested oracle of 5.0 with `pricing = distributed`, it is the same code that
produced it under `run_nested.sh`.

### 4.3 The source root comes out of the catalog

`run.submit` **exports the revision** into `<run-root>/<runId>/spec/` and points
`--source-root` at that export -- not at the directory the document was
imported from. A run has to be reproducible from the store alone, and an export
reproduces the submitted bytes of the document and of every resource it
references.

The wb-basic lane is built to prove this rather than to assume it: wb001's
models and data are **not** staged into the application directory, and the
asserter checks both halves -- that none of wb001's own resources are there, and
that the `Pf.zpl` which *is* there (the repository's own demo model, carried in
by the staging copy) is a byte-different file. A solve that reached 5.0
therefore cannot have read its models from staging.

---

## 5. `spec.validate` is the authority; the stored status is not

This is the pass's sharpest distinction, and both halves of it are true at once:

| | `pf_CatalogRevisionRecord::validationStatus` | `spec.validate` |
|---|---|---|
| What it is | what the codec said of these bytes **at ingest** | what `pf_App --dry-run` says **now** |
| When | once, offline, in whatever environment ran the import | on demand |
| Sees resolved model files? | only those readable at import time | resolves against the export or the given source root |
| Reported as | `storedValidationStatus`, never bare `validationStatus`, in `spec.show` | `valid`, with `authority: "pf_App --dry-run"` |

A document whose model files were unreadable when it was imported is stored
`invalid` and validates perfectly clean once those files are present. The
reverse is equally possible: a revision imported under a build that executed a
capability this build now refuses is stored `valid` and is refused today.

So the two are never conflated in the wire shape. `spec.show` names the stored
value `storedValidationStatus` -- a field a reader cannot mistake for a verdict
-- and `spec.validate` names its own authority in the answer. The `pf` CLI
repeats the distinction in its human output: the import line reads

```
  validationStatus  valid   (as ingested; run `pf spec validate` for the authority)
```

`spec.validate` reaches that authority the same way `run.submit` reaches the
runtime: it execs `pf_App --problem <doc> --source-root <root> --dry-run`. That
path returns before any DDS entity is created and contacts no registry, which
is what makes it safe to run from a daemon at any time, and it is the exact
code path the `--dry-run` flag has always run.

### 5.1 Re-importing identical bytes

Re-importing byte-identical content **appends a revision**. The store is
append-only by design (pass W1, deviation D5): a re-submission is a real event,
and recording it is the honest behavior.

What would be dishonest is letting the caller believe something changed, so the
fact is surfaced. `spec.import` compares the new revision's `contentHash` with
its parent's and answers `identicalToParent: true`; the CLI prints

```
  identical to parent (same contentHash) -- the store is append-only, so this
  is a new revision recording a re-submission
```

The wb-basic lane imports the same file twice and asserts all three facts: the
revision is 2, `identicalToParent` is true, and the content hash did not move.

---

## 6. Capabilities

`capabilities` answers a document sourced from workbench knowledge **and from
the current refusal state** (`workbench_contract.md` section 3). Every refused
entry names the pass that retires it, so the document is a map of the ratchet
rather than a feature list.

**Superseded; this block records the W2-era state.** highs is now executable
(retired at E2); cuopt and the `gpu` solver kind are conditionally executable
(E3); and `spawn`, `auto`, `counted`, `continuous` and `interval` all execute
(W3/W4). The block below is kept as the W2 example; the live capabilities
output reflects the current state.

```json
{
  "schema": "pf.problem_definition.v1",
  "frontends": ["zimpl"],
  "coordinationMethods": ["dantzig_wolfe", "benders"],
  "engines": [
    {"name": "symphony", "executable": true},
    {"name": "dip",      "executable": true},
    {"name": "clp",      "executable": true},
    {"name": "cbc",      "executable": true},
    {"name": "highs", "executable": false, "refusal": "...", "retiringPass": "E2"},
    {"name": "cuopt", "executable": false, "refusal": "...", "retiringPass": "E3"}
  ],
  "placementModes": {"executable": ["explicit","query"], "refused": ["spawn","auto"]},
  "runSpecModes":   {"executable": ["once"], "refused": ["counted","continuous","interval"]},
  "solverKinds":    {"executable": ["cpu"], "refused": ["gpu"]},
  "updates": true,
  "commands": true,
  "protocolVersion": 1,
  "verbs": [...],
  "deferredVerbPrefixes": ["deploy.", "results.", "logs."]
}
```

Three notes:

* **`custom` is deliberately absent.** It is the codec's sentinel for an engine
  outside the named vocabulary, not an engine anyone can request.
* **`solverKinds` is not in the task's shape and is included anyway.** `kind:
  gpu` is a live refusal (inventory entry 8, retiring in E3), and a document
  that listed the engine ratchet but not the kind ratchet would read as though
  the second did not exist.
* **The engine list is stated here, not derived.** W5 rewires it onto Track 2's
  engine registry. Until then the list and
  `tests/unit/pf_RefusalInventory_Tests.cpp::inventoryEnginesAndKinds` are
  reconciled by hand at merge, and `pf_Conductor_Tests` pins the document
  against the contract memo so a drift fails a test rather than a review.

`--json` output is byte-stable: two invocations of the same build produce
identical bytes, asserted both at unit level and in the lane. On a failed call
`pf --json` prints the reply's error detail as one object, with the error's
`errorCode` and `errorMessage` beside it (a detail that is not an object is
carried as `detail`).

**The deploy providers ARE in the document since net4b (19.D5, NB4-8; net3b
Q4, the owner's answer).** `deployProviders: ["local", "launch", "ssh"]` names
the three providers a deploy profile's `hosts.<h>.provider` takes -- `local`
(the W3 path), `launch` (pf_Launch forked on the conductor's host) and `ssh`
(pf_Launch over one ssh client on another host; deployment_supervisor.md s11)
-- a constant like `deepValidator`. pf_PromptPack_Conformance regenerates its
snapshot from `pf capabilities --json` on every run and the wb lanes pin only
the document's byte-identity across two invocations and its schema, so the key
changed no pinned bytes (net3b's worry was checked, not assumed).

---

## 7. The `pf` CLI: the two decisions it makes

Everything else the CLI does is presentation. These two are real decisions and
they belong here rather than in the store or the daemon.

### 7.1 Autostart

| Socket answers | `--no-autostart` | Decision |
|---|---|---|
| yes | either | connect |
| no | no | spawn a conductor, then connect |
| no | yes | **fail, and say so** |

The spawned conductor **detaches** -- fork, `setsid`, fork -- so its lifetime is
its own and this CLI exiting never takes it down. A resident daemon whose life
is tied to whichever CLI happened to start it is not resident.

Two details are load-bearing. The daemon takes its **lock and socket before
detaching**, so a second conductor's refusal is printed to a terminal somebody
is watching rather than to a detached process's void. And the CLI **polls for an
answering socket** rather than sleeping a guessed interval: "has forked" and "is
listening" are different instants.

**The lock names the daemon (SEAM-1a, B64).** Taking the lock before detaching
means the bytes written then name the process that is about to fork away; the
`flock` itself survives both forks in the daemon, only the pid in the file was
wrong (measured: lock 1151928, ping 1151930). So after `setsid` and the second
fork the daemon rewrites `<socket>.lock` with its own pid
(`pf_ControlApi::Lock::recordOwner()`, called from `main()`), and the stale-pid
bookkeeping below reasons about the process that actually held the lock.
`run_conformance.sh` asserts lock pid == ping pid.

The child's stdout and stderr go to `<socket>.log`, never to this terminal,
because a background daemon writing onto a foreground command's output is how a
machine-readable stream stops being machine-readable.

`--catalog-db`, `--app-dir`, `--run-root`, `--domain` and `--inforepo-port` set
up a conductor, so they are passed to a conductor the CLI spawns and to nothing
else. Given while a conductor already answers, they are not applied -- that
conductor keeps its own settings -- and the CLI says so: it asks the conductor's
`ping`, compares each option given with the setting the conductor states (a
path made absolute and lexically normal, as the conductor makes its own; a
number by its value), and prints one `pf: warning:` line on stderr for each that
differs, naming the conductor's setting, then a line saying that these options
act only when `pf` starts the conductor. The verb runs as it would have, and a
setting the conductor already has draws no warning. `pf conductor stop` is never
warned: it ends the conductor the options were for.

### 7.2 Ambiguity

`pf_Catalog::search` returns a **ranked list, always**, and pass W1 states
plainly that choosing among candidates belongs to its caller. `pf` is that
caller.

A reference resolves directly only when the top candidate is an **identity
match** (`exact_revision` or `exact_app`) **and** no other candidate ties its
score. `app@rev` and a bare application id are identity matches; free text is
not, however few things it happens to match. A unique free-text hit is still a
guess about what the operator meant.

Anything else:

* **interactively** (both stdin and stderr are terminals): the ranked list is
  printed and a choice is prompted for;
* **non-interactively**: the command **fails with exit 4** and prints the
  candidates it refused to choose between.

Never a silent selection. A script that quietly got whichever revision ranked
highest is a script that will one day run the wrong model.

Exit statuses: `0` success, `1` the conductor answered with an error or could
not be reached, `2` usage, `4` non-interactive ambiguity.

---

## 8. Single instance, and the stale lock

One conductor per socket path, enforced by `flock` on `<socket>.lock`.

The lock is **the kernel's, not the file's contents**. `flock` is released when
the holding process dies, however it dies -- so a conductor that was `SIGKILL`ed
leaves a lock file whose bytes still name it and whose lock is free. That is
exactly the stale case, and it is *reported* rather than silently overwritten:

```
pf_Conductor: took over a stale lock left by pid 41287 (that process is gone;
              its lock was not released)
```

An operator whose conductor is starting after a crash should be told a crash
happened. Since SEAM-1a the pid it names is the killed DAEMON's (measured: a
conductor SIGKILLed as pid 2749214 was reported as exactly that by its
successor), not the pre-detach parent's.

A leftover **socket file** is treated more carefully than a leftover lock,
because `bind` fails with `EADDRINUSE` on any existing file, live or not.
Unlinking it unconditionally would let a second conductor silently steal a live
one's clients. So the file is removed only after a `connect()` to it has been
**refused** -- proof that nothing is serving there. If something answers, the
second conductor refuses to start and says which path is taken. Both halves are
asserted in `pf_Conductor_Tests`, including that the live conductor is still
answering after the refusal.

`conductor.stop` unlinks the socket and then the lock, in that order, and both
are gone before the process exits. Anything measuring the residue should wait
on the **process**, not on the socket file: between the two `unlink` calls there
is a window in which the socket is gone and the lock is not, and a check that
raced it would report a lock "left behind" that was being removed as it was
read. The wb-basic lane learned this the direct way and now waits on the pid.

---

## 9. What W2 does not claim

* **No runtime path changed.** Neither new binary links OpenDDS. `pf_App` and
  the five services were not edited and not recompiled; `./refresh.sh` re-copied
  bit-identical binaries, which is why the eight lanes could not have moved.
* **No refusal, note or inventory entry was added, removed or weakened.** W2
  retires nothing. The capabilities document *reports* the ratchet; it does not
  change it.
* **No W4 row was written.** `pf_run` and `pf_result_event` stay empty exactly
  as pass W1 created them. Run records live in memory for the life of the
  daemon, and `run.status` says so in its answer (`persistent: false`) rather
  than letting a caller assume otherwise.
* **`run.submit` is not concurrent.** The daemon serves one submission at a
  time: a `run.submit` that arrives while another's child is in flight is held,
  its connection open, and started when that run ends, in the order held; a
  held one is answered with a refusal if the conductor stops first. That is honest for v1 -- a constellation
  serves one campaign anyway -- and it is the first thing a `runSpec` mode
  beyond `once` will have to change.
* **There is no results streaming.** The `event` framing exists and is used, but
  what streams today is submission progress, not results. `results.*` is W4's.
* **`updates: true` is a statement about the RUNTIME, not about this verb
  table.** `pf_App --update` exists and the `pf003m-upd` lane proves it; the
  conductor's v1 table has no `run.update` verb, because the pass's verb list
  does not name one. The capabilities document describes what the system can
  execute, which is the question it is asked; a caller that reads it as a list
  of verbs would be wrong, and `verbs` is in the same document precisely so
  that question has its own answer. Adding `run.update` is a small, obvious
  extension and is left to the pass that needs it.
* **The conductor holds no DDS participant**, for the reasons in section 4. Any
  future verb that needs to observe the wire without launching `pf_App` is the
  point at which that decision has to be revisited, and revisiting it means
  taking on the `pf_Submit_Flow` participant-lifetime work that section 4.1
  describes.

---

## 10. The wb001 fixture

`tests/fixtures/wb001/` is the workbench lane's problem, and it is
**self-contained**: every file the document references exists in the directory,
including the root model under the name `Pf.zpl` that the end-to-end harness
stages at run time for `pf003m`. An offline `pf spec import` therefore resolves
all thirteen sources and reports **zero unresolved**, with
`validationStatus: valid`.

It is a **copy** of the `pf003m` models and data, never a reference to them; the
originals are not edited. The problem is the same nested factory -- one root
master over one leaf and one mid, the mid a master to two children of its own --
and so the oracle is the same **5.0**, derived independently from the
hand-flattened `Pf_003_mono.zpl`. `assert_wb_basic.sh` **reads** `ORACLE_OBJ`
out of `assert_nested.sh` rather than restating it, so the two lanes cannot
drift apart.

The document adds one block the `pf003m` original does not carry: the inert
`catalog` block, giving the application the stable id `wb001.nested`. That is
what makes `pf run wb001.nested@1` name something.

Its arrival flipped one assertion in `tests/unit/pf_Catalog_Tests.cpp`, which is
the edit pass W1's follow-up 4 named in advance. The round-trip test pinned the
harness-staged `Pf.zpl` as the *only* permitted unresolved reference; for wb001
the assertion is now that **nothing** is unresolved, which is strictly tighter
than the line it replaces. The case was flipped, not deleted.
