# Re-optimization

A deployment that stays standing answers a changed problem without starting
over. A change reaches it as a [revision](../glossary.md#revision), in one of
two ways. One is an update document sent with `pf_App --update <update>
--against <topology file>`, where the [topology
file](../glossary.md#topology-file) is the snapshot that a submission wrote;
any client that holds that file can send it, not only the application that
submitted the problem. An update hands the change to the services it reaches
and solves nothing: a submission of the definition it writes out must follow
before anything is solved, and the control message `start`, which reruns the
last solve, is refused after an update. The other way is the whole definition
submitted again at a higher revision. The `pf` command and the
[conductor](../glossary.md#conductor) have no update verb. A change of a model
or of data names one model's text or one data resource, whole: it cannot name
one value inside a data file, so a change of one number replaces the file, or
the inline text, that holds it. This page says what each node does with a
revision, with a worked example of a change, what the root keeps from one solve
to the next, the three ways a revision closes, and how long each took, how far
the answers have been compared with an exact solve, and the three cases in
which a revision is slow or gets no answer. Each figure says where it was
measured: on the release commit, or on an earlier build where the release
commit has no figure.

The measured revisions are those of one family of trees, devices under
coordinators (masters that are themselves children; [mids](../glossary.md#mid))
under one root, at 4,096 devices on one host and 8,192 devices on two, with
cuOpt's first-order method, the primal-dual hybrid gradient for linear
programming (PDLP), at the root under the application contract at 1e-9, and the
release's settings otherwise. Each measured revision was sent the second way:
the whole revised definition, submitted again at the next revision number by
the client that sent the first; no measured run sent an update document. Each
time is from sending the revision to the client's exit, unless the sentence
names another clock.

## What each node does with a revision

An update hands the revision only to the services bound to the changed model
or data resource, and to each master above them while the text that master
compiles differs: the walk up stops at the first master whose text is the
same, so the root is not always among them. A whole submission hands the
revision to every service.

A revision that reaches a running solve is not applied at once. Under the
default `interrupt: auto`, an update that changes a model, data, a placement,
the structure, or the execution settings first halts the solves of the masters
it will hand the revision to. Under `interrupt: never` nothing is halted, and
each service holds the revision until it can take it. A master below the root
takes it between two of its rounds, inside the [campaign](../glossary.md#campaign) it is serving, and goes on
serving that campaign. The root takes it only when the campaign that it is
serving has ended. A leaf takes it at its next
[campaign](../glossary.md#campaign), so it answers every request of a campaign
from the model that campaign began with. A resource-directed leaf holds
nothing: it refuses an update until its parent has ended the campaign it serves
([Known issues](../known-issues.md#an-update-the-services-refuse)). Either way
the revision is solved whole only by the submission that follows ([Pause,
resume, stop, and related
commands](pause-resume.md#held-updated-during-the-hold-resumed)).

Each node compares the revision with the model it holds and takes it in one of
three ways ([Compilation](compilation.md) gives what each costs, with an
example of each):

- **Patched.** The revision changes only costs, column bounds, or right-hand
  sides. The node writes the new values into the model it holds, by name, with
  no compile.
- **Compiled again.** The revision changes a coefficient or the model's
  structure. The node compiles its piece again. At the root the [gathered model](../glossary.md#the-gathered-model)
  then differs in its matrix, and the root drops what it kept and solves cold,
  as it does an initial submission.
- **Carried.** The revision changes nothing the node's model reads. At the
  root no engine solves it: the answer kept goes through every check a new
  answer goes through and is published with the word those checks give.

A carried revision took 13.05 s at 4,096 devices and 27.63 s at 8,192, with no
engine at the root (measured on the release commit, the median of three runs each).
In a carried revision, each master below the root solves its own model again.

## A worked example: one cost changed

This example changes one value of one data resource in the radio station of
the first run ([Installation and startup](../getting-started/installation.md#startup-the-first-run)),
sends the change as an update, and solves the problem again, with the
commands of the release. Each of the station's two studios chooses a format,
live or taped, and the `formats` data resource gives each studio's cost and
engineer-hours for each format. The first answer is 7.0. Here studio A's live
format comes to cost 4 instead of 2.

Start with no conductor running: the first run ends by stopping its own. The
names in the samples are those of a host whose conductor's home was empty;
yours differ. The samples come from one run of the tag's files (measured on the
tag). (See [Labels on other pages](../measurements.md#labels-on-other-pages).)
Deploy the station and solve it, as on the installation page:

```bash
cd ~/dev/repos/resolvium_foundational_framework
build/pf --app-dir ~/pf-first/app --domain 440 --inforepo-port 12540 ping | head -1
build/pf spec import examples/radio_station/radio_spawn.problem.json | head -1
build/pf deploy start radio_station.spawn@1 | head -1
build/pf run radio_station.spawn@1 --wait 120
```

```text
pong  pid 32  protocol v1
imported radio_station.spawn@1
deployment radio_station.spawn-r1-32.1-c510d190
run radio_station.spawn-r1-32.1
  status       optimal / proven
  objective    7.0
  exit         0
  results      /home/user/.plasticfog/runs/radio_station.spawn-r1-32.1/results.json
  correlation  radio_station_spawn@r1.224677cbf88e-1012.1534dabccc352c21
```

The run's folder holds the topology file that the submission wrote,
`results.json.topology.json`. Its revision is 1: the document gives revision
0, and its submission is the problem's first revision.

```bash
RUN=$(ls -td ~/.plasticfog/runs/radio_station.spawn-* | head -1)
ls "$RUN"
```

```text
app.log
results.json
results.json.topology.json
results.json.topology.json.lock
spec
```

The update names the problem, the revision it changes (`baseRevision`, the
topology file's), and the change: the `formats` resource, replaced whole by
inline text in which only studio A's live row differs. Studio A is service
10058 and studio B is service 10048. The interruption is `auto`, the
default.

```bash
cat > ~/pf-first/studio_a_live.update.json <<'EOF'
{
  "schemaVersion": "pf.problem_update.v1",
  "update": {
    "id": "studio_a_live_costs_4",
    "problemId": "radio_station_spawn",
    "baseRevision": 1,
    "mode": "json_patch",
    "interrupt": "auto",
    "description": "Studio A's live format now costs 4 instead of 2."
  },
  "payload": [
    { "op": "remove", "path": "/resources/data/formats/source/file" },
    { "op": "add", "path": "/resources/data/formats/source/inline",
      "value": "# studio  format  cost  engineer-hours\n10058   live    4     4\n10058   taped   6     2\n10048   live    3     4\n10048   taped   5     1\n" }
  ]
}
EOF
```

Run the client from the application's folder, where it reads the domain from
`pf_Domain_Id.ini`. With `--dry-run` it applies the update's rules, says what
it would send, and sends nothing:

```bash
cd ~/pf-first/app
./pf_App --update ~/pf-first/studio_a_live.update.json --against "$RUN/results.json.topology.json" \
    --source-root ~/dev/repos/resolvium_foundational_framework/examples/radio_station \
    --dry-run 2>&1 | grep -E '^(Problem definition|PF_REPUBLISH_DRY)'
```

```text
Problem definition committed: revision 2, content hash 2597c7d2a0108ab5572df043642c554cb4a0c6aa98390e3fca6fb9b2db6af925 (update), requires solve interrupt
PF_REPUBLISH_DRY level=0 nodeId=station moduleId=286156345221914820 role=rmp_module revision=2 reason=stub_changed
PF_REPUBLISH_DRY level=1 nodeId=studio_a moduleId=4853510861538995149 role=subprob_module revision=2 reason=changed
PF_REPUBLISH_DRY level=1 nodeId=studio_b moduleId=3911690366674601062 role=subprob_module revision=2 reason=changed
PF_REPUBLISH_DRY_COUNT 3
```

Both studios read the `formats` resource, so both are handed the revision,
though only studio A's row changed. The station's master is handed it too,
because the text it compiles holds its studios' blocks. Then send it, with
the deployment's transport named:

```bash
./pf_App --update ~/pf-first/studio_a_live.update.json --against "$RUN/results.json.topology.json" \
    --source-root ~/dev/repos/resolvium_foundational_framework/examples/radio_station \
    -DCPSInfoRepo localhost:12540 2>&1 | grep -E '^(PF_UPDATE (halt: service|delivered)|PF_REPUBLISH_COUNT|Updated definition)'
```

```text
PF_UPDATE halt: service 1038
PF_UPDATE delivered: service 1025 answered update.distributed (revision=2; modules=3) correlation=radio_station_spawn@r1.224677cbf88e-1012.1534dabccc352c21.upd-02552a45a6719d64
PF_REPUBLISH_COUNT 3
Updated definition (revision 2) written to /home/user/.plasticfog/runs/radio_station.spawn-r1-32.1/results.json.problem.json
```

Under `auto`, the client first halted the master it reached, the station's
(service 1038), though nothing was solving. It wrote the revised definition
beside the topology file, and the topology file again at revision 2. The
services' logs ([`pf logs`](workbench.md#pf-logs)) say what each did with it:

```bash
cd ~/dev/repos/resolvium_foundational_framework
for s in rmp sub1 sub2; do echo "$s:"; build/pf logs --service $s | grep -o -E 'PF_(UPDATE [a-z]+ service=[0-9]+|ZIMPL revision role=[a-z]+) revision=2( outcome=[a-z]+ class=[a-z]+ columns=[0-9]+)?'; done
```

```text
rmp:
PF_UPDATE adopted service=1038 revision=2
PF_ZIMPL revision role=rmp revision=2 outcome=patched class=costs columns=1
sub1:
PF_UPDATE held service=10058 revision=2
sub2:
PF_UPDATE held service=10048 revision=2
```

The station's master took the revision at once and wrote the one changed cost
into its model, with no compile. Each studio holds it: a leaf takes a revision
at its next campaign. Nothing has been solved. The control message `start`
would not solve it either: after an update it is refused, with
`command.start_after_update` and exit 4. Submit the definition the update
wrote out:

```bash
cd ~/pf-first/app
./pf_App --problem "$RUN/results.json.problem.json" \
    --source-root ~/dev/repos/resolvium_foundational_framework/examples/radio_station \
    --wait 120 --out ~/pf-first/after_update.json -DCPSInfoRepo localhost:12540 2>&1 | grep -E '^  (status|proofStatus|objective) '
```

```text
  status        = optimal
  proofStatus   = proven
  objective     = 9
```

The new answer is 9. The same logs, after the submission:

```bash
cd ~/dev/repos/resolvium_foundational_framework
for s in rmp sub1 sub2; do echo "$s:"; build/pf logs --service $s | grep -o -E 'PF_(UPDATE [a-z]+ service=[0-9]+|ZIMPL revision role=[a-z]+) revision=2( outcome=[a-z]+ class=[a-z]+ columns=[0-9]+)?'; done
```

```text
rmp:
PF_UPDATE adopted service=1038 revision=2
PF_ZIMPL revision role=rmp revision=2 outcome=patched class=costs columns=1
PF_UPDATE adopted service=1038 revision=2
PF_ZIMPL revision role=rmp revision=2 outcome=unchanged class=none columns=0
sub1:
PF_UPDATE held service=10058 revision=2
PF_UPDATE discarded service=10058 revision=2
PF_UPDATE adopted service=10058 revision=2
PF_ZIMPL revision role=subprob revision=2 outcome=patched class=costs columns=1
sub2:
PF_UPDATE held service=10048 revision=2
PF_UPDATE discarded service=10048 revision=2
PF_UPDATE adopted service=10048 revision=2
PF_ZIMPL revision role=subprob revision=2 outcome=unchanged class=costs columns=0
```

At the submission each studio discarded the [module](../glossary.md#module) it
held, of the same revision, and took the submission's. Studio A wrote its
changed cost in. Studio B found none of its own values changed and kept its
model, and so did the station's master, which had written the change at the
update. Stop the deployment when you are done:

```bash
build/pf deploy stop | head -1 && build/pf conductor stop
```

```text
deployment radio_station.spawn-r1-32.1-c510d190 stopped
conductor 32 is stopping
```

## What the root keeps from one solve to the next

Each solve after a change begins by gathering again. Every master that was
handed the revision drops the models it gathered, and at the start of the
solve asks every master directly below it for its model, changed or not; a
master below that was handed the revision assembles its model anew before it
ships it. At 4,096 devices the root asked the 16 masters below it
for their models and received them all again, in 1.29 s against
1.42 s for the initial submission (measured on the release commit,
the median run of three). Only a rerun of the same revision by `start`, which
hands no service a module, asks for none.

The root keeps three things across revisions and submissions: the [gathered
model](../glossary.md#the-gathered-model) it last assembled, its exact engine
with that engine's basis, and the point of its last answer, primal and dual. It
does not keep the models its children shipped. It assembles the gathered model
again and compares it with the one it kept. Where the rows, the columns, and
every entry of the matrix are the same, it writes the moved bounds and sides
into what it kept and starts from its last answer; where, besides, nothing
moved and the costs are the same, it carries the kept answer and solves
nothing; otherwise it starts from nothing. A master below the root keeps the
compiled model it holds, which the next revision is written into, and nothing
of its solve: its assembled model, its retained columns, and its kept bases go
when it is handed the revision. Where no master uses [model
gathering](../model-gathering/index.md#which-masters-use-model-gathering)
(`pf.oracle.placement=none`) and the masters solve by pricing rounds alone,
nothing is kept across a revision. The key `pf.oracle.root_warm` says what the
root's next solve starts from:

| `pf.oracle.root_warm` | The exact engine starts from | The GPU engine starts from |
|---|---|---|
| `on`, the default | its last basis | the point of the last answer |
| `exact` | its last basis | nothing: it solves cold |
| `off` | nothing: nothing is kept | nothing |

Under `on` and `exact`, a revision that moved nothing is carried. A warm answer
goes through the same checks as a cold one. A warm GPU point that the check
refuses, or a warm GPU solve that does not end optimal, is solved again cold,
and that answer is admitted or answered by the exact engine.

A warm start is not always the quicker. A change of a tenth of the devices'
demand at 4,096 devices took 22.90 s with the GPU engine at the root, 10.45 s
of it the GPU engine's own warm solve, and 45.88 s with HiGHS at the root (one run). At
8,192 devices the warm point for the same change was refused in each of the
five runs as shipped, and the cold solve after it answered: 71.40 s, against
49.15 s with `pf.oracle.root_warm=exact` (one run). In the median run the
check refused the warm point after 22.57 s, and the root's solve
took 45.61 s in all, against 34.51 s for the
initial submission in that run. Over the patched revisions
measured at 8,192 devices the warm point was admitted in 6 of 12 submissions,
5 of 10 on [consistent documents](../glossary.md#consistent-document). With the GPU engine cold at 4,096 devices,
the cold solve of the first demand change did not finish, and HiGHS answered:
545.6 and 548.6 s in two runs. (All measured on the release commit; each time
the median of three runs where no count is given.)

## How a revision closes

At a linear root under the application contract a revision closes in one of
three ways:

1. **At [round zero](../glossary.md#round-zero), on the GPU's point.** The GPU engine answers the gathered
   model, its point is admitted, and the root closes at
   [round zero](../glossary.md#round-zero), its first step, on the master's
   own value.
2. **By the step after round zero.** Where the contract admitted the seed and
   round zero did not close, the root offers its exact point, and then the
   admitted point, through the solver's own test and the [point check](../glossary.md#point-check). It
   closes where the incumbent lies within the close's tolerance of the bound
   from the children's prices. The answer's diagnostics name the way,
   `seeds_close=exact_point`, `admitted_point`, or `incumbent`, and the root
   writes the record `PF_SEEDS_CLOSE` ([Reading an
   answer](reading-an-answer.md#what-the-diagnostics-name)).
3. **By the root's exact engine.** Where the GPU's points are refused or late,
   the exact engine answers the gathered model, and the word is `proven`.

The table counts 42 distinct revisions of [consistent
documents](../glossary.md#consistent-document), measured on the release commit.
They were sent in several sequences, one run of each, some with the GPU engine
started warm (`on`) and some with it started cold (`exact`). A revision sent in
more than one sequence counts once; its seconds count every submission.

| How it closed | 4,096 devices: revisions (submissions), seconds | 8,192 devices: revisions (submissions), seconds | Both: revisions (submissions), seconds |
|---|---|---|---|
| at round zero, on the GPU's point | 23 (26), 18.6 to 151.9 | 8 (12), 44.7 to 205.5 | 31 (38), 18.6 to 205.5 |
| by the step after round zero | 2 (2), 21.7 to 26.2 | 6 (7), 44.0 to 77.5 | 8 (9), 21.7 to 77.5 |
| by the root's exact engine | 2 (3), 545.6 to 843.4 | 1 (1), 1,691.8 | 3 (4), 545.6 to 1,691.8 |
| with no answer | 0 | 0 | 0 |

Of those that closed at round zero, a patched revision took 18.6 to 74.5 s,
and one compiled again, a device added, 142.7 to 205.5 s. The step closed four
on the exact point, three on the admitted point, and one on the search's own
incumbent. The three that the exact engine answered are that demand change
with the GPU engine cold at 4,096 devices (above), and two revisions after a
close, which started from a poor point (below).

### The step after round zero, case by case

Each case was seen once, on a tree of 1,024 devices, on the release commit:

- A revision sent again after a close by the step is carried, and closes the
  same way: 16.0 s.
- Where the document declares its copies to be relaxations
  (`pf.contract.copies_are_relaxations=1`), the step does not run: the
  [word](../glossary.md#the-words) came by pricing rounds in which every child
  prices exactly, after 180 of them, in 88.6 s.
- With the [model probe](../glossary.md#model-probe)'s tolerance, `pf.contract.model_probe_tol`, at the least
  value that the key takes, 1e-15, every revision met a mismatch, and there was
  no step: 180 rounds, 87.8 s.
- Under a looser contract, `pf.oracle.point_contract=1e-6` with
  `pf.contract.row_tol=1e-9`, the master closed at round zero, at a tolerance
  of 1.05e-3, with no step: 27.7 s.
- With the GPU engine at 1e-8, a capacity raised by 5 percent left the
  master's value and the incumbent 1.434e-06 above the bound, against a
  tolerance of 1.081e-06: the step had nothing to close on, and pricing closed
  the revision after 193 rounds, its answer 71.3 s after the revision was
  sent.
- A rerun by `pf_App --command start` began a new [campaign](../glossary.md#campaign) at revision 2,
  which closed at round zero: the answer was published again 30.4 s after the
  command.

## How far the comparison with an exact solve reaches

An exact answer is on record for 14 of the 42 revisions, 4 of the 27 at 4,096
devices and 10 of the 15 at 8,192, and for 31 of the 65 words of proof in
these runs. Every revision closed by the step is among them. Where an exact
answer is on record, the answer's objective lies between 3.9e-12 and 1.842e-10
of it, relative. The other revisions were not compared. (Measured on the
release commit.)

## When a revision is slow or gets no answer

### A capacity written in one place only

A coordinator's capacity appears twice in a document of this family: in the
coordinator's own model and in the root's copy of it. A revision that changes
the capacity must change both. A copy that forbids what its child allows makes
the document inconsistent: its copy rows are not all implied by the child's
gathered model, the step after round zero does not run, and the root prices by
rounds in which every child prices exactly, with no incumbent. Of 8 submissions
of such documents, 6 reached no answer before the run was stopped (at 4,096
devices the stop's answer read `halted` / `none`), and 2 were answered by the
root's exact engine (measured on the release commit). Nothing in the product
reports the disagreement ([Known
issues](../known-issues.md#a-capacity-written-in-one-place-only)).

### An infeasible revision

A revision whose model has no feasible point gets at best an answer whose proof
word is `none`, and at scale no answer. The root's exact engine finds the
gathered model infeasible, and nothing ends the campaign on that answer: the
campaign goes on until its blocks end it or its time runs out.

- At 256 devices, every capacity lowered by 5 percent in both places, there was
  no round zero: 602.3 s into the revision, by the root's own clock, the root
  had published only a partial answer, with no status and no proof word
  (measured on the release commit).
- Two such revisions on an earlier build, each written in the coordinators'
  models alone, ended differently. At 64 devices two coordinators proved their
  blocks empty, and the answer was the status `infeasible`, with the proof word
  `none`, about 2.1 s after the revision was sent. At 4,096 devices the exact
  engine found the revision infeasible 225 s into its solve, after both GPU
  solves had run to their limit, and 24 minutes after the revision was sent
  there was still no status (measured on an earlier build).

### After a close, a poor starting point

After any close at round zero, the root keeps the point of its last GPU answer
as the start of the next revision's solve. From that start the GPU's answer to
a data revision can miss the contract on a few rows, or not end within its
time limit (`pf.oracle.engine_s`; 300 s for a GPU solve where no limit is
named). The root then solves cold, and where that answer is refused or late
too, the exact engine answers: the word is `proven`, and the time is the exact
engine's ([Known issues](../known-issues.md#after-a-close-a-poor-starting-point)).

- Every price lowered by 5 percent at 4,096 devices, after a close by the
  step, took 843.4 s: the warm and the cold GPU solves each ran to the 300 s
  limit, and HiGHS answered in 227.8 s (measured on the release commit). The
  same document sent after the initial submission took 29.90 s (measured on an
  earlier build).
- The same change at 8,192 devices took 1,691.8 s: the warm point was refused
  on three rows, the cold point was refused, and HiGHS's own solve took
  1,616.4 s (measured on the release commit).
- Another revision at 8,192 devices had its warm point refused on one row and
  its cold point admitted: 65.6 s (measured on the release commit).
