# Pause, resume, stop, and related commands

A [constellation](../glossary.md#constellation) is meant to stay up: problems
come and go on it, and so do the things an operator does to it. This page has
two parts. The first is for a user: what can be held, resumed, stopped,
restarted, and submitted again, with the commands and what the
[records](../glossary.md#record) show. The second is short: why this was hard
to make correct, and the tests that hold it.

The commands of the first part were run in the order given, in one terminal on
a clean installation of the release, and the output under each is what that
run printed (measured on the tag); the one exception, the records of a test,
says where its output comes from. (See [Labels on other
pages](../measurements.md#labels-on-other-pages).) The commands run in the
repository's root, where the first of them goes, and a block of several lines
is typed a line at a time. The page uses the radio station example and takes
up where [the first
run](../getting-started/installation.md#startup-the-first-run) left off. A
run's id ends in a number that the [conductor](../glossary.md#conductor) counts over the runs it starts
and the commands it sends, so the runs below are `.1`, `.3`, `.5`, and so on
([Workbench reference](workbench.md#pf-run)).

## What a user can do

### The names a command is addressed to

A command is addressed to a node of the tree by the name the [problem
definition](../glossary.md#problem-definition) gives it: `station`, `studio_a`, `studio_b` here. `pf command`
sends one to the running problem; the application does the same from a command
document, `pf_App --command <file> --against <topology file>`, which is how a
program of your own would. Start the constellation and run the problem once:

```bash
cd ~/dev/repos/resolvium_foundational_framework
build/pf --app-dir ~/pf-first/app --domain 440 --inforepo-port 12540 deploy start radio_station.spawn@1
build/pf run radio_station.spawn@1 --wait 60
```

```
deployment radio_station.spawn-r1-123.1-90e85676
  owned      6
  discovered 0
  ready  inforepo  infoRepo  pid 124
  ready  reg  register  pid 131
  ready  ovr  overallProblem  pid 141
  ready  rmp  priceMaster  pid 151
  ready  sub1  priceSubproblem  pid 161
  ready  sub2  priceSubproblem  pid 170
run radio_station.spawn-r1-123.1
  status       optimal / proven
  objective    7.0
  exit         0
  results      /home/user/.plasticfog/runs/radio_station.spawn-r1-123.1/results.json
  correlation  radio_station_spawn@r1.224677cbf88e-1012.02146b8224e6e1ca
```

### A leaf held

```bash
build/pf command pause --target studio_a
```

```
pause -> studio_a
  published     true
  acknowledged  true  (acknowledged)
  exit          0
```

The leaf acknowledged the pause. It keeps what it holds and stops solving. A
[campaign](../glossary.md#campaign) that now reaches it is not made to wait: the leaf answers each
request with the word that it is paused, and its parent does with that what
its [failure policy](../glossary.md#failure-policy) says to do with a child that cannot answer. This definition
names no policy, and under the default of a price-directed parent the parent
prices the block itself, on a [stand-in](../glossary.md#stand-in). (A
resource-directed parent's default, and the default for a child that is itself
a [mid](../glossary.md#mid), is to abort the campaign.)

```bash
build/pf run radio_station.spawn@1 --wait 60; echo "exit status $?"
build/pf logs --service sub1 | grep -o 'PF_CONTROL: subproblem [^"]*' | tail -n 1
```

```
run radio_station.spawn-r1-123.3
  status       feasible / unproven
  objective    7.0
  exit         10
  reason       the solve ended without a proof: feasible, or a limit (time_limit, iteration_limit) with its point and bound
  results      /home/user/.plasticfog/runs/radio_station.spawn-r1-123.3/results.json
  correlation  radio_station_spawn@r1.224677cbf88e-1012.13c364f484ae4b0f
  log          /home/user/.plasticfog/runs/radio_station.spawn-r1-123.3/app.log
exit status 10
PF_CONTROL: subproblem 10058 is paused; answering the pricing request (iteration 2) with state.subproblem_paused and not solving. correlation_id=radio_station_spawn@r1.224677cbf88e-1012.13c364f484ae4b0f
```

The answer says what happened. Its status is `feasible`, not `optimal`, and
its proof word is `unproven`: a part of it was priced on a stand-in. `pf run`
exits 10, the application's own exit status for an answer with no proof of it.
A held child never turns into an answer that claims more than was proved.

### Resumed

```bash
build/pf command resume --target studio_a
build/pf run radio_station.spawn@1 --wait 60
```

```
resume -> studio_a
  published     true
  acknowledged  true  (acknowledged)
  exit          0
run radio_station.spawn-r1-123.5
  status       optimal / proven
  objective    7.0
  exit         0
  results      /home/user/.plasticfog/runs/radio_station.spawn-r1-123.5/results.json
  correlation  radio_station_spawn@r1.224677cbf88e-1012.36865551a47585c1
```

### A master held

A pause addressed to a master holds its whole subtree. The master holds its
[campaign](../glossary.md#campaign) at its next round boundary and passes the
pause to every child it prices; a [mid](../glossary.md#mid) below it stops its
own clock and passes it on. No clock in the subtree runs during the hold, so a
long hold does not spend the time any node below has for its answer. The
application's own wait is not held: a hold longer than `--wait` still ends the
submission at the application.

Here the root is paused, a submission is made, and the resume comes five
seconds later from the background:

```bash
build/pf command pause --target station
(sleep 5; build/pf command resume --target station > /dev/null) &
SECONDS=0
build/pf run radio_station.spawn@1 --wait 60
echo "the run took $SECONDS s"
wait
```

```
pause -> station
  published     true
  acknowledged  true  (acknowledged)
  exit          0
run radio_station.spawn-r1-123.7
  status       optimal / proven
  objective    7.0
  exit         0
  results      /home/user/.plasticfog/runs/radio_station.spawn-r1-123.7/results.json
  correlation  radio_station_spawn@r1.224677cbf88e-1012.827df0002d7d8924
the run took 5 s
```

The submission waited out the hold and then ran to its optimum. The resume
reaches the children first and the master after, so that every child is
answering before the next request reaches it.

### Held, updated during the hold, resumed

A definition can be changed while its constellation runs. An update is a
document of its own: a patch to the definition, with the revision it applies
to. `pf_App --update <file> --against <topology file>` checks it as a
definition is checked, sends the new revision to the services bound to the
changed model or data and to each master above them whose compiled text
changes, and to no others, and writes the new revision's definition beside the
[topology file](../glossary.md#topology-file). It solves nothing: the new revision is solved by a submission
of that definition, and `start` is refused after an update. A node takes an
update at a boundary of its own. A master below the root takes it between two
of its rounds, inside the campaign it is serving, and goes on serving that
campaign. The root takes it only when the campaign that it is serving has
ended. A leaf takes it at its next campaign, so that it answers every request
of a campaign from the model that campaign began with. The update below asks
for no interruption (`"interrupt": "never"`); under the default, `auto`, a
change of models or data first halts the masters it reaches. What each node
then does with the new revision, and what the root keeps from its last solve,
is on [Re-optimization](re-optimization.md).

The suite holds the composed sequence — a hold, an update during the hold, the
resume on the updated definition — on a small tree with a mid. [Running the
tests](../getting-started/tests.md#what-a-lane-leaves) runs that [lane](../glossary.md#lane) by hand
and keeps its records. Its trace of what it did, and the update's own account:

```shell
cat tests/e2e/.runs/*-pf003m/command_trace.txt
grep -h -o 'Problem definition committed: revision [0-9]*\|PF_UPDATE delivered: service [0-9]* answered update.distributed (revision=[0-9]*; modules=[0-9]*)' tests/e2e/.runs/*-pf003m/upd_hold.out
cat tests/e2e/.runs/*-pf003m/rmp2.out tests/e2e/.runs/*-pf003m/rmp2.err | grep -a -o 'PF_MID_ITER_CARRIED service=[0-9]* module=[0-9]* campaign=[0-9a-f]* iter=[0-9]*' | tail -n 1
```

What these printed after a run of the lane on an earlier build (a lane is not
run on this page):

```
campaign 1 launched at 23:40:17.370
campaign 1 exited 0 at 23:40:17.577
command pause: exit 0 at 23:40:17.749
observed 1048 paused at 23:40:17.753
campaign 2 launched at 23:40:17.768
observed 1048 held in its pause loop at 23:40:17.907
update hold: exit 0 at 23:40:20.124
holding 20 s from 23:40:20.126
command resume: exit 0 at 23:40:40.312
campaign 2 exited 0 at 23:40:40.417
campaign 3 launched at 23:40:40.424
campaign 3 exited 0 at 23:40:40.630
Problem definition committed: revision 2
PF_UPDATE delivered: service 1025 answered update.distributed (revision=2; modules=3)
PF_MID_ITER_CARRIED service=1048 module=5443501296176464646 campaign=eb240706be67a674 iter=4
```

The mid was paused before the second campaign reached it and was held twenty
seconds. During the hold the update was delivered: revision 2, three modules,
the mid's and its two leaves'. On the resume the mid adopted the update inside
the campaign it was serving and went on serving it, carrying its count of
price iterations across (the last line), and the third campaign ran on the
updated definition.

### Stopped

A stop ends what a node does for the campaign it is serving. It stops the
campaign, not the service: the next submission finds an ordinary node. At the
root a campaign that is running ends `halted`, and the application's exit
status is 12; the lane `pf_e2e_stop-root-halted` holds that. A stop takes
effect at the head of the root's next pricing round, not at once: the round in
flight runs to its end first, and on a large tree that can take minutes (a
[known issue](../known-issues.md#a-stop-waits-for-the-round-in-flight)). It is
still the clean way to end a campaign: stopping every service at once is not.
Below the root a stopped node says so, and its parent applies that node's
failure policy, as it does for a paused one. A stop is not acknowledged, and a
stop that reaches a node which is serving nothing changes nothing:

```bash
build/pf command stop --target studio_b
build/pf run radio_station.spawn@1 --wait 60
```

```
stop -> studio_b
  published     true
  acknowledged  false  (publish_only)
  exit          0
run radio_station.spawn-r1-123.10
  status       optimal / proven
  objective    7.0
  exit         0
  results      /home/user/.plasticfog/runs/radio_station.spawn-r1-123.10/results.json
  correlation  radio_station_spawn@r1.224677cbf88e-1012.a35a1864c4b2f0b1
```

A stop sent to a root that a pause is holding, where the pause arrived before
the submission, ends the held campaign `halted`:

```bash
build/pf command pause --target station
(sleep 5; build/pf command stop --target station > /dev/null) &
build/pf run radio_station.spawn@1 --wait 60; echo "exit status $?"
wait
build/pf run radio_station.spawn@1 --wait 60
```

```
pause -> station
  published     true
  acknowledged  true  (acknowledged)
  exit          0
run radio_station.spawn-r1-123.12
  status       halted / none
  objective    (not observed)
  exit         12
  reason       halted: a stop command ended the campaign
  results      /home/user/.plasticfog/runs/radio_station.spawn-r1-123.12/results.json
  correlation  radio_station_spawn@r1.224677cbf88e-1012.89c59f22a42a3f93
  log          /home/user/.plasticfog/runs/radio_station.spawn-r1-123.12/app.log
pf: run_failed: pf_App exited 12 (halted)
exit status 1
run radio_station.spawn-r1-123.14
  status       optimal / proven
  objective    7.0
  exit         0
  results      /home/user/.plasticfog/runs/radio_station.spawn-r1-123.14/results.json
  correlation  radio_station_spawn@r1.224677cbf88e-1012.55fe7b1450952b8d
```

The campaign the pause held ends `halted` when the stop reaches the root, with
no objective: the application exits 12, which `pf run` reports as a run that
did not succeed, exiting 1 itself. The stop ends the hold as well, and the
next submission runs to its optimum with no resume.

### Submitted again, and another problem

Every `pf run` above was a new submission to the same running services: none
was restarted between them. A constellation answers one problem after another,
and another problem definition as readily as the same one; the [Workbench
tutorial](workbench-tutorial.md#a-second-workbench-attaches-to-it) runs a
second definition on a constellation a first one started.

### A service restarted

`pf deploy restart <instance>` stops one service of a deployment and starts it
again in place; the tutorial [does it](workbench-tutorial.md#a-run) and
submits again. The restarted service is a new process and registers anew: it
holds nothing of the old process's campaign, so a restart brings back a
service, not a run. What a master does about a child that is gone in the
middle of a campaign is its failure policy's business, and the answer then
says so in its words.

### A connection re-attached

On another host a service runs under the [launcher](../glossary.md#launcher), and the conductor's
connection to the launcher can be lost without the service being lost. Under
the profile's `"onChannelLoss": "keep"` the service is left alone and the
conductor attaches again, trying after 1, 2, 4, 8, and 16 seconds and then
every 30; the launcher replays the service's output from where the conductor's
copy ends, so nothing is lost or doubled. Under `"drain"` the launcher stops
its service when the connection goes. A submission that is running when the
connection is lost goes on.

### The end of a service

Every service ends by one rule, so that its exit status says what it did.
First it writes its records and its results and says that it is leaving; then
the transport's own shutdown runs, under a time limit; and nothing that
happens after the first step can change the exit status. Stop the deployment
and read one leaf's last two records:

```bash
build/pf deploy stop
build/pf conductor stop
d=$(ls -td ~/.plasticfog/runs/deploy-* | head -n 1)
grep -a -h -o 'PF_EXIT event=[a-z_]* role=[^"]*' $d/sub1.log | tail -n 2
```

```
deployment radio_station.spawn-r1-123.1-90e85676 stopped
drained (this deployment started these)
  inforepo  infoRepo  exit 0
  reg  register  exit 0
  ovr  overallProblem  exit 0
  rmp  priceMaster  exit 0
  sub1  priceSubproblem  exit 0
  sub2  priceSubproblem  exit 0
conductor 123 is stopping
PF_EXIT event=departed role=subproblem service=10058 acknowledged=yes waited_ms=0
PF_EXIT event=vendor_shutdown role=subproblem outcome=completed ms=0 limit_ms=5000 code=0
```

`departed`: the leaf told the master that read its statuses that it was
leaving, and whether the master acknowledged. `vendor_shutdown`: how the
transport's shutdown ended, in how many milliseconds, and the code the process
then exited with.

## Why it was hard, and what holds it

Each thing above is simple to state for one process. The difficulty is that a
tree is many processes that learn of each other late and lose each other
without notice, and that an answer must stay true through all of it.

**Timing across layers.** A pause that reaches a master must also stop the
clocks of everything below it, or a long hold spends a child's time for it. A
pause can arrive before the campaign it is meant to hold has reached the node,
and must hold that campaign from the moment the node takes it up. An update
can reach a mid inside a campaign: the mid must go on serving that campaign on
its clock and its numbering while its children finish on the models they hold
and take the new ones at their own boundary. The rule the product has is that
each node changes state only at a boundary of its own, and says so in a
record. The lanes `pf_e2e_pf003m_pause_before_submit`, with its variants that
delay a module's adoption or hold a callback, `pf_e2e_pf003m_pause_line_m`,
and `pf_e2e_pf003m_pause_plant`, which hold for nearly the whole of the
window, and the four `pf_e2e_pf003m_update_during_hold` lanes hold it.

**A departure during an open campaign.** An application that leaves the moment
its answer arrives, a child that leaves in the middle of a round, a service
that is replaced by a new one under the same id: each is a message that can
arrive late, and a late goodbye must never be taken for the departure of the
replacement. A departure belongs to the publication it was made on. The units
`pf_DepartureIsItsPublications` and `pf_LateLossOfAnOldPublicationIsIgnored`
hold that rule: a replacement's first status clears the mark, and an old
publication's late loss marks nothing. The lanes
`pf_e2e_pf003m_pause_before_submit_c1_chaos_depart`, in which an application
leaves the moment its campaign ends, and `pf_e2e_pfe006-rider-departed`, in
which leaves depart during a [rider](../glossary.md#rider)'s wait, hold each departure recorded and
named, with the restart lanes below.

**The vendor's shutdown.** The transport library's own shutdown can take long,
can hang, and after a campaign that lost a peer can fail inside the library.
The exit rule above is the answer: the status is decided before the shutdown
begins, the shutdown runs under a limit, and after a campaign that lost a peer
the application skips it and says so on its departure record. That last case
is a known issue of the transport library's release this one builds against
([Known issues](../known-issues.md#the-transport-librarys-own-shutdown)).

**The liveness window and a lost child.** A master cannot wait for a child
that will never answer, and must not give up on one that is only slow. A
process that has died is seen when the transport finds its writers gone. One
that is frozen, or whose host is unplugged, is seen when its liveliness lease
runs out. Those two bound a master's waits; a time limit of the definition
bounds the wait for a child that is alive and silent, which no lease can see.
A child that was lost before the master ever learned of it is named only by
the readiness window (`pf.hosting.ready_timeout_s`, 1,200 s by default), and
costs that whole window ([Known
issues](../known-issues.md#a-child-lost-before-its-first-status)).

**The tests that hold it.** Besides the lanes named above:

- stop: `pf_e2e_stop-root-halted` (the root's campaign ends `halted`, exit
  12), `pf_e2e_pf003m_stop_c1_substitute`, `pf_e2e_pf003m_stop_c1_abort`,
  `pf_e2e_pf004b_stop_robot`;
- restart: across two hosts `pf_e2e_wb_fail_6_leaf_restart` and
  `pf_e2e_wb_fail_7_register_restart`, through `pf deploy restart`; on one
  host `pf_e2e_pf004b_register_restart` and `pf_e2e_pf004b_service_restart`,
  which end the [Register](../glossary.md#the-register) or a robot by its process id and start it again
  without the conductor;
- re-attach: `pf_e2e_wb_remote_4`, which kills the conductor's connection to a
  launcher and reads the service attached again, and
  `pf_e2e_wb_fail_5_channel_lost_in_campaign`, which does it in the middle of
  a campaign, and `pf_e2e_wb_remote_6`, which does it under `drain` and reads
  the remote service stopped by its launcher;
- submitted again: `pf_e2e_reuse`, `pf_e2e_two_problems`, and the burst lanes
  `pf_e2e_pf003m_burst_later`, `pf_e2e_pf003m_module_burst`, and
  `pf_e2e_pf004b_burst`.

[The lanes](../quality/tests/lanes.md) lists every lane named here with what
its registration expects.
