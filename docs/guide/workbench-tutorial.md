# Workbench tutorial

This page works through the [workbench](../glossary.md#workbench) once, step by
step: a problem into the catalog, the three ways a
[constellation](../glossary.md#constellation) comes to be running for it, a
run, and the reading of what the run left. It uses the radio station example
and one host. Every command was run in the order given, in one terminal on a
clean installation, and the output shown under a command is what that run
printed (measured on the tag). The process ids, the run ids, and the times will
differ on your machine. (See [Labels on other
pages](../measurements.md#labels-on-other-pages).) The commands run in the
repository's root, where the first of them goes; a block of several lines is
typed a line at a time.

The page takes up where [the first
run](../getting-started/installation.md#startup-the-first-run) left off: the
staged copies of the service directories in `~/pf-first`, with the Data Distribution Service (DDS) domain 440 written into them, and `radio_station.spawn@1` in the catalog. The
[Workbench reference](workbench.md) has every command and option; this page is
the path through them.

## The workbench and its conductor

`pf` is the command. It holds nothing itself: every question goes to the
[conductor](../glossary.md#conductor), a process that stays resident, keeps
the catalog, starts and stops services, and runs submissions. `pf` starts one
if none is running, and the options that say where the conductor works are
given on that first command:

```bash
cd ~/dev/repos/resolvium_foundational_framework
build/pf --app-dir ~/pf-first/app --domain 440 --inforepo-port 12540 ping
```

```
pong  pid 121  protocol v1
  socket   /home/user/.plasticfog/conductor.sock
  catalog  /home/user/.plasticfog/catalog.sqlite
  app dir  /home/user/pf-first/app
  run root /home/user/.plasticfog/runs
  domain   440 / inforepo port 12540
  runs     0
```

`--app-dir` is the staged application directory; the service directories are
beside it. The domain and the port are the wire this conductor's services use:
a wire of your own keeps a tutorial apart from any other constellation on the
host. The conductor's home is `~/.plasticfog`.

## A problem into the catalog

The radio station example has two [problem
definitions](../glossary.md#problem-definition) of the same problem. They
differ in one thing, how each service is placed. `radio_spawn.problem.json`
places every service by `spawn`: a deployment starts the services and owns
them. `radio.problem.json` places every service by its id, `explicit`: it
names services that are expected to be running, and it is the form the [deep
gate](../glossary.md#deep-gate) takes, since the deep gate needs ids. Their models and data are the same
text ([The authoring
route](authoring-route.md#the-radio-stations-two-definitions) shows how to see
that). The first run used the first. Take the second through the two gates and
into the catalog:

```bash
build/pf spec validate --file examples/radio_station/radio.problem.json --source-root examples/radio_station
build/pf spec validate --file examples/radio_station/radio.problem.json --source-root examples/radio_station --deep
```

```
VALID  /home/user/dev/repos/resolvium_foundational_framework/examples/radio_station/radio.problem.json
  authority  pf_App --dry-run (exit 0)
VALID  /home/user/dev/repos/resolvium_foundational_framework/examples/radio_station/radio.problem.json
  authority  pf_App --dry-run (exit 0)
```

The first command is the [codec](../glossary.md#codec) gate and the second adds the deep gate, which
compiles every model as the runtime would stage it. The verdict is the first
word, `VALID` or `REFUSED`; the line under it names the program that judged
and its exit status. `pf spec validate` itself exits 0 with either verdict, so
a script reads the word ([Known
issues](../known-issues.md#pf-spec-validate-and-its-exit-status)).

```bash
build/pf spec import examples/radio_station/radio.problem.json
```

```
imported radio_station@1
  contentHash       6526e726a5b97ed9837f27119d6d83bca60384ca8030f7f2db81f1f6ed75a88d
  validationStatus  valid   (as ingested; run `pf spec validate` for the authority)
  applicationId     catalog.applicationId
  storedSources     6
  unresolved        0
```

The catalog only ever grows. A definition is stored under its application's
name and a revision number, with the sources it names, and importing the same
file again stores a further revision. Find what is there, and look at one:

```bash
build/pf spec search radio
build/pf spec show radio_station@1 --view summary
```

```
2 candidate(s) for 'radio'  [fts5]
  [1] radio_station@1  text  score 1.8832817337461299e-06
      The radio station: two studios, one night engineer
      { "catalog": { "applicationId": "radio_station", "tags": [ "example", "price_directed", "flat" ], "title": "The radio station: two studios, ...
  [2] radio_station.spawn@1  text  score 1.8728448275862071e-06
      The radio station, with services the deployment starts
      { "catalog": { "applicationId": "radio_station.spawn", "tags": [ "example", "price_directed", "flat", "spawn" ], "title": "The radio station...
radio_station@1
  title             The radio station: two studios, one night engineer
  problemId         radio_station
  contentHash       6526e726a5b97ed9837f27119d6d83bca60384ca8030f7f2db81f1f6ed75a88d
  schemaVersion     pf.problem_definition.v1
  author            
  created           2026-12-31T09:46:47Z
  stored status     valid   (as ingested, not a validation verdict)
  rootNodeId        station
  nodes/boundaries  3/2
  sources           6
```

## Inside a problem definition

A definition is one JSON document. Its parts, in the file just imported:

```bash
python3 -c 'import json; d = json.load(open("examples/radio_station/radio.problem.json")); print(list(d))'
python3 -c 'import json; d = json.load(open("examples/radio_station/radio.problem.json")); print(list(d["topology"]))'
python3 -c 'import json; d = json.load(open("examples/radio_station/radio.problem.json")); print(json.dumps(d["topology"]["nodes"]["studio_a"], indent=1))'
```

```
['schemaVersion', 'catalog', 'problem', 'resources', 'topology', 'execution']
['rootNodeId', 'nodes', 'boundaries']
{
 "role": "subproblem",
 "level": 1,
 "services": {
  "priceSubproblem": {
   "modelRef": "studio_show",
   "solver": {
    "kind": "cpu",
    "engine": "symphony",
    "options": {}
   },
   "placement": {
    "explicit": {
     "serviceIds": [
      10058
     ]
    }
   },
   "dataRefs": [
    "subprobs",
    "rmp",
    "formats"
   ],
   "metadata": {}
  }
 },
 "metadata": {}
}
```

`problem` names the problem and its revision. `resources` lists the models and
the data, each with where its text is. `topology` is the tree: the
`rootNodeId`, the `nodes` — each with its role, its service, the model, and the
data that service gets, where it is placed and the
[engine](../glossary.md#engine) it runs — and the `boundaries`, one for each
child, with the method that joins it to its parent. `execution` holds the
limits and tolerances of a run and what results come back, and `catalog` the
name the catalog files the definition under. [Problem
definitions](problem-definitions.md) has every field.

## Three ways to a running constellation

### The deployment supervisor starts it

A [deployment](../glossary.md#deployment) is the set of services one problem
needs. The conductor plans one from the definition before it starts anything:

```bash
build/pf deploy plan radio_station.spawn@1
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
      readiness  registry_registration, deadline 60s (banner 30s)
    spawn  priceSubproblem [sub2]  studio_b/priceSubproblem
      readiness  registry_registration, deadline 60s (banner 30s)
```

Five services to start besides the repository, each with the sign by which the
conductor will know it is ready and how long it will wait for it. Start them:

```bash
build/pf deploy start radio_station.spawn@1
```

```
deployment radio_station.spawn-r1-121.1-cd2af0e4
  owned      6
  discovered 0
  ready  inforepo  infoRepo  pid 134
  ready  reg  register  pid 141
  ready  ovr  overallProblem  pid 151
  ready  rmp  priceMaster  pid 161
  ready  sub1  priceSubproblem  pid 171
  ready  sub2  priceSubproblem  pid 180
```

`owned` are the processes this deployment started and will stop. Each runs
from a private copy of its service directory under the conductor's home. `pf
deploy status` prints the same table at any later time.

### A second workbench attaches to it

A definition with explicit placements starts nothing. Its deployment looks for
the services it names and attaches to the ones it finds: this is how a problem
is run on a constellation that something else keeps running — an operator's
deployment, a test harness, another user's workbench. Here a second conductor,
with a socket, a catalog, and a run directory of its own, stands in for that
other user:

```bash
build/pf --socket ~/pf-first/second.sock --catalog-db ~/pf-first/second.sqlite --run-root ~/pf-first/second-runs --app-dir ~/pf-first/app --domain 440 --inforepo-port 12540 ping
build/pf --socket ~/pf-first/second.sock spec import examples/radio_station/radio.problem.json
build/pf --socket ~/pf-first/second.sock deploy plan radio_station@1
```

```
pong  pid 192  protocol v1
  socket   /home/user/pf-first/second.sock
  catalog  /home/user/pf-first/second.sqlite
  app dir  /home/user/pf-first/app
  run root /home/user/pf-first/second-runs
  domain   440 / inforepo port 12540
  runs     0
imported radio_station@1
  contentHash       6526e726a5b97ed9837f27119d6d83bca60384ca8030f7f2db81f1f6ed75a88d
  validationStatus  valid   (as ingested; run `pf spec validate` for the authority)
  applicationId     catalog.applicationId
  storedSources     6
  unresolved        0
plan radio_station@1  profile local
  problem      radio_station  root station
  domain       440 / inforepo port 12540
  infoRepo     expected to be running
  actions      3
    attach  priceMaster  station/priceMaster
      readiness  registry_query, deadline 60s
    attach  priceSubproblem  studio_a/priceSubproblem
      readiness  registry_query, deadline 60s
    attach  priceSubproblem  studio_b/priceSubproblem
      readiness  registry_query, deadline 60s
```

The plan has no `spawn`, only `attach`: each service is looked up in the
[Register](../glossary.md#the-register) by the id the definition gives it.

```bash
build/pf --socket ~/pf-first/second.sock deploy start radio_station@1
build/pf --socket ~/pf-first/second.sock run radio_station@1 --wait 120
```

```
deployment radio_station-r1-192.1-6a5340ca
  owned      0
  discovered 3
  bound    priceMaster  (not ours)
  bound    priceSubproblem  (not ours)
  bound    priceSubproblem  (not ours)
run radio_station-r1-192.1
  status       optimal / proven
  objective    7.0
  exit         0
  results      /home/user/pf-first/second-runs/radio_station-r1-192.1/results.json
  correlation  radio_station@r1.dbe0e29c9e74-1012.e580249efd9e6f5c
```

`discovered 3` and `owned 0`: the three services were found and none is this
deployment's. The run is a second problem definition answered by the same
running services. Stopping this deployment stops nothing it did not start:

```bash
build/pf --socket ~/pf-first/second.sock deploy stop
build/pf --socket ~/pf-first/second.sock conductor stop
```

```
deployment radio_station-r1-192.1-6a5340ca stopped
left running (this deployment never started these)
    priceMaster
      this deployment discovered or attached to this service and never started it, so it is left running
    priceSubproblem
      this deployment discovered or attached to this service and never started it, so it is left running
    priceSubproblem
      this deployment discovered or attached to this service and never started it, so it is left running
conductor 192 is stopping
```

### The launcher starts it

On another host the conductor does not start a service itself. It starts a
small program there, the launcher `pf_Launch`, over `ssh`; the launcher starts
the service, is its parent, relays its output, and stops it when told to or,
by the profile's choice, when the connection is lost. Which services go to
which host, and by which means, is a deployment profile: a JSON file under
`~/.plasticfog/profiles/`. The same means works on the conductor's own host
without `ssh`, as the provider `launch`, and that is enough to see it.

A conductor serves one deployment in its life. To deploy again, stop the
deployment and its conductor; the next `pf` command starts a new conductor,
and takes the options that say where it works, as the first one did. `pf
conductor stop` returns when the conductor has agreed to stop, a moment before
it has gone, and a conductor that is started in that moment finds the old
one's lock and gives up: hence the pause of two seconds below. Stop the
deployment and its conductor, and put the example's one-host profile in place:

```bash
build/pf deploy stop
build/pf conductor stop
sleep 2
mkdir -p ~/.plasticfog/profiles
cp examples/radio_station/launcher.profile.json ~/.plasticfog/profiles/launcher.json
cat ~/.plasticfog/profiles/launcher.json
```

```
deployment radio_station.spawn-r1-121.1-cd2af0e4 stopped
drained (this deployment started these)
  inforepo  infoRepo  exit 0
  reg  register  exit 0
  ovr  overallProblem  exit 0
  rmp  priceMaster  exit 0
  sub1  priceSubproblem  exit 0
  sub2  priceSubproblem  exit 0
conductor 121 is stopping
{ "schemaVersion": "pf.deploy_profile.v1", "name": "launcher", "conductorHost": "here",
  "hosts": { "here": { "address": "127.0.0.1", "provider": "launch" } },
  "placements": { },
  "defaultHost": "here", "infoRepo": { "host": "here" }, "onChannelLoss": "keep" }
```

The profile names one host, `here`, at 127.0.0.1, reached by the provider
`launch`. It places no service by name, so every service goes to its default
host, and so does the discovery repository; `onChannelLoss` `keep` leaves a
service running if the conductor's connection to its launcher is lost, and the
conductor attaches to it again. Plan again with it, giving `--profile` the
profile's path. A bare name does not work at this release: `pf` takes
`launcher`, and even the built-in `local`, as a file in the current directory,
and the conductor refuses it as missing (a [known issue](../known-issues.md#a-bare-profile-name)).
The new conductor takes the options again, as the first one did:

```bash
build/pf --app-dir ~/pf-first/app --domain 440 --inforepo-port 12540 deploy plan radio_station.spawn@1 --profile ~/.plasticfog/profiles/launcher.json
```

```
plan radio_station.spawn@1  profile launcher
  problem      radio_station_spawn  root station
  domain       440 / inforepo port 12540
  infoRepo     spawn on here (127.0.0.1)
  profileFile  /home/user/.plasticfog/profiles/launcher.json
  conductor    here  onChannelLoss keep
  host         here  127.0.0.1  launch
  actions      5
    spawn  register [reg]  host here (launch)
      readiness  process_banner, deadline 30s (banner 30s)
    spawn  overallProblem [ovr]  host here (launch)
      readiness  registry_registration, deadline 60s (banner 30s)
    spawn  priceMaster [rmp]  station/priceMaster  host here (launch)
      readiness  registry_registration, deadline 60s (banner 30s)
    spawn  priceSubproblem [sub1]  studio_a/priceSubproblem  host here (launch)
      readiness  registry_registration, deadline 60s (banner 30s)
    spawn  priceSubproblem [sub2]  studio_b/priceSubproblem  host here (launch)
      readiness  registry_registration, deadline 60s (banner 30s)
```

```bash
build/pf deploy start radio_station.spawn@1 --profile ~/.plasticfog/profiles/launcher.json
```

```
deployment radio_station.spawn-r1-228.1-610c59ca
  owned      6
  discovered 0
  ready  inforepo  infoRepo  pid 231
  ready  reg  register  pid 238  host here (launch)  channel attached  remote pid 239  reattached 0
  ready  ovr  overallProblem  pid 249  host here (launch)  channel attached  remote pid 250  reattached 0
  ready  rmp  priceMaster  pid 260  host here (launch)  channel attached  remote pid 261  reattached 0
  ready  sub1  priceSubproblem  pid 271  host here (launch)  channel attached  remote pid 272  reattached 0
  ready  sub2  priceSubproblem  pid 281  host here (launch)  channel attached  remote pid 282  reattached 0
```

Each row now has two process ids: the launcher's, which is the conductor's
child, and the service's, which is the launcher's. The deployment
`tests/e2e/examples/two_hosts/remote_profile.json` in the source tree is the
same thing across two hosts, with the provider `ssh` and placeholder
addresses.

## A run

```bash
build/pf run radio_station.spawn@1 --wait 120
build/pf status
```

```
run radio_station.spawn-r1-228.1
  status       optimal / proven
  objective    7.0
  exit         0
  results      /home/user/.plasticfog/runs/radio_station.spawn-r1-228.1/results.json
  correlation  radio_station_spawn@r1.224677cbf88e-1012.f973d14167c0df9f
1 run(s)
  radio_station.spawn-r1-228.1  optimal  exit 0
```

`pf run` submits the definition to the constellation as a
[campaign](../glossary.md#campaign) and waits for its answer. The exit status
of the application is the status of the submission: 0 is an optimum with no
part of it substituted. A second `pf run` is a second submission to the same
running services.

One service can be stopped and started again in place, and the constellation
goes on:

```bash
build/pf deploy restart sub2
build/pf run radio_station.spawn@1 --wait 120
```

```
restarted sub2  restartCount 1  drainedBy term  previous pid 281  pid 306  remote pid 307  ready
deployment radio_station.spawn-r1-228.1-610c59ca
  owned      6
  discovered 0
  ready  inforepo  infoRepo  pid 231
  ready  reg  register  pid 238  host here (launch)  channel attached  remote pid 239  reattached 0
  ready  ovr  overallProblem  pid 249  host here (launch)  channel attached  remote pid 250  reattached 0
  ready  rmp  priceMaster  pid 260  host here (launch)  channel attached  remote pid 261  reattached 0
  ready  sub1  priceSubproblem  pid 271  host here (launch)  channel attached  remote pid 272  reattached 0
  ready  sub2  priceSubproblem  pid 306  host here (launch)  channel attached  remote pid 307  reattached 0  restarted 1
run radio_station.spawn-r1-228.2
  status       optimal / proven
  objective    7.0
  exit         0
  results      /home/user/.plasticfog/runs/radio_station.spawn-r1-228.2/results.json
  correlation  radio_station_spawn@r1.224677cbf88e-1012.cca1d1167a903db1
```

## What a run leaves

Everything is under the conductor's home:

```bash
ls ~/.plasticfog
ls ~/.plasticfog/runs
r=$(ls -td ~/.plasticfog/runs/radio_station.spawn-r1-* | head -n 1)
ls $r
du -sh ~/.plasticfog/runs/deploy-*
```

```
catalog.sqlite
catalog.sqlite-shm
catalog.sqlite-wal
conductor.sock
conductor.sock.lock
conductor.sock.log
profiles
runs
deploy-radio_station.spawn-r1-121.1-cd2af0e4
deploy-radio_station.spawn-r1-228.1-610c59ca
deploy-radio_station.spawn-r1-32.1-ab459f4b
radio_station.spawn-r1-228.1
radio_station.spawn-r1-228.2
radio_station.spawn-r1-32.1
validate.log
app.log
pf_transport.ini
results.json
results.json.topology.json
results.json.topology.json.lock
spec
335M	/home/user/.plasticfog/runs/deploy-radio_station.spawn-r1-121.1-cd2af0e4
412M	/home/user/.plasticfog/runs/deploy-radio_station.spawn-r1-228.1-610c59ca
335M	/home/user/.plasticfog/runs/deploy-radio_station.spawn-r1-32.1-ab459f4b
```

- `catalog.sqlite` is the catalog.
- `runs/<run id>/` is one run: its [results
  document](../glossary.md#results-document) `results.json`, the [topology file](../glossary.md#topology-file)
  beside it, the application's output, and under `spec/` the definition and
  the sources exactly as they were submitted.
- `runs/deploy-<deployment id>/` is one deployment: the private copy each
  service ran from, and each service's output as `<service>.log`.

The third command keeps the newest run's directory, the run just made, in `r`,
and the commands below read it there. The last lines are the size of each
deployment's directory, six services each: nearly all of it is the copy of its
binary that each service ran from. A deployment's directory is yours to remove
once the deployment is stopped.

### The results document

```bash
grep -E '"(status|proofStatus|objectiveValue|bestBound|gap|rounds)"' $r/results.json
grep -A4 '"diagnostics"' $r/results.json | cut -c1-150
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
      "bound_lagrangian=6.9999999999999991; bound_certificate=7; bestBound is the certificate's (the fused MIP's, over the models the children shipped
```

The answer is the `overall` [envelope](../glossary.md#envelope) of the
document. `status` and `proofStatus` are [the
words](../glossary.md#the-words): how the search ended and what was proved.
`objectiveValue` is the value, `bestBound` the bound, `gap` their distance,
and `rounds` the pricing rounds the master ran. Here the gap is 0 in 0 rounds:
the subtree holds integer columns, so the master solved its children's models
together as an integer program and issued a
[certificate](../glossary.md#certificate), and the diagnostics say so
(`proof=certified_mip`). A value that was not formed is `null`, never a number
that stands for one. [Reading an answer](reading-an-answer.md) has every word
and every field.

### The topology file

```bash
python3 -c 'import json, sys; t = json.load(open(sys.argv[1])); [print(k, v["role"], v["placementServiceIds"], [e["engine"] for e in v["enginesByRole"].values()]) for k, v in t["nodes"].items()]' $r/results.json.topology.json
```

```
station master [1038] ['dip']
studio_a subproblem [10058] ['symphony']
studio_b subproblem [10048] ['symphony']
```

It is the tree as the services ran it: each node with its role, the service it
was placed on, and its engine. Commands to a running problem — pause, resume,
stop, an update — are addressed by the names in this file.

### The records

A service writes [records](../glossary.md#record) on its output: one line, one
fact. The conductor keeps each service's output, and `pf logs` reads it back.
The master's record of how its campaign ended:

```bash
build/pf logs --service rmp | grep -o 'PF_ORACLE_INTEGER event=campaign[^"]*' | tail -n 1 | grep -o -E '(role|solved|one_round|certified|incumbent_value|bound_filed|trust|bound_lagrangian)=[^ ]*'
```

```
role=root
solved=fused_mip
one_round=1
certified=1
incumbent_value=7
bound_filed=7
trust=shipped_models
bound_lagrangian=6.9999999999999991
```

The same lines are in the deployment's directory, `rmp.log`, with a label in
front of each. `one_round=1 certified=1`: the root proved in one step, by a
certificate. `bound_filed` is the certificate's bound, over the models the
children shipped, and `bound_lagrangian` the bound from the children's own
exact pricing of their models at the certificate's prices: the two agree to
fifteen digits.

## Stopping

```bash
build/pf deploy stop
build/pf conductor stop
```

```
deployment radio_station.spawn-r1-228.1-610c59ca stopped
drained (this deployment started these)
  inforepo  infoRepo  exit 0
  reg  register  host here (launch)  remote pid 239  drainedBy term  exit 0
  ovr  overallProblem  host here (launch)  remote pid 250  drainedBy term  exit 0
  rmp  priceMaster  host here (launch)  remote pid 261  drainedBy term  exit 0
  sub1  priceSubproblem  host here (launch)  remote pid 272  drainedBy term  exit 0
  sub2  priceSubproblem  host here (launch)  remote pid 307  drainedBy term  exit 0
conductor 228 is stopping
```

`drainedBy term`: each launcher was told to stop its service and did. The
catalog, the runs, and the deployments' directories stay where they are.
