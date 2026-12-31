# Transport and hosting: the configuration keys, the hard-wired rules, two hosts

This page is the reference for how a PlasticFog [constellation](https://stanmanwplan.github.io/PlasticFog/glossary/#constellation) finds itself
(discovery, data transport), how it is hosted (where its services run, how long
they wait for one another, what they cost the host) and how a submission is
gated on its own channels. Each key's default, with what it rests on, is in
the one table of every key, [keys.md](keys.md). Every measured figure on this
page says the build it was measured on, and the user documentation site,
<https://stanmanwplan.github.io/PlasticFog/>, carries the same numbers.

Three kinds of thing are on this page and they are kept apart:

- a **configuration key** (`pf.<group>.<name>`): a property of a deployment or
  a process, with one default, set through `PF_CONFIG`;
- a **hard-wired rule**: no key, because the other way loses a link or an
  answer (section 3 says how for each); each has a record line that says it
  is in force;
- a **harness option** (`PF_E2E_*`): something the test harness does that the
  product's own [conductor](https://stanmanwplan.github.io/PlasticFog/glossary/#conductor) does (or will do) by itself; no service reads one.

## 1. How a process is given keys

`pf_Config.h` is the one reader. A process that is given nothing runs under
every default. A process is given keys through one door, the environment
variable `PF_CONFIG`:

```
PF_CONFIG='pf.hosting.model_wait_s=900;pf.transport.discovery=repository'
PF_CONFIG=@/etc/plasticfog/keys.cfg          # one key=value per line, # comments
```

Refusal records identify a known configuration key and the reason. A malformed
item without `=` is represented by `item_bytes=`, and an invalid value by
`value_bytes=`, instead of repeating their contents; an item read from a file
also carries `line=`, the file line it began on. An unknown key is named only
when it begins with `pf.`, is at most 128 bytes, and contains only ASCII
letters, digits, `_`, and `.`; otherwise its displayed name is `<invalid>`.
Unknown-key records also carry `key_bytes=`. Byte counts describe the parsed,
trimmed item, key, or value. The 128-byte rule controls diagnostic display;
it does not change which known settings or values are accepted. These records
bound the text emitted for one rejected item, not the number of refusals.

A child inherits it as it inherits its environment, so a conductor, a [launcher](https://stanmanwplan.github.io/PlasticFog/glossary/#launcher),
or a harness that was given keys hands them to every process it starts. An
unknown key, or a value its key does not take, is refused by name on the
process's own stream (`PF_CONFIG refused ...`) and the key keeps the value it
had: its default, unless an earlier item set it (the refusal's `default=` names
the table's default, not that value). In a file a `#` runs to the end of its
line, whatever the line holds after it.

Configuration files, [pair pre-flight](https://stanmanwplan.github.io/PlasticFog/glossary/#pair-pre-flight) result files, JSON documents, and the
model files a definition names must be regular files of at most 16,777,216
bytes (16 MiB), opened without waiting and checked before anything is read; a
name holding a NUL byte is refused. A configuration
file that cannot be read within those rules leaves all keys at their prior
values and records the existing `unreadable` refusal. A refused optional
pre-flight result file returns `none`. These file limits have no configuration
key.

Every service and the application print one line at start,

```
PF_CONFIG role=<role> source=<default|inline|file:PATH> cfg.transport.discovery=rtps cfg.transport.priority=0 ...
```

naming every key as `cfg.` + its name without the `pf.`. A retired variable is
**not read**: a process that finds one in its environment prints
`PF_CONFIG refused retired=<variable> replaced_by=...` once, naming the key that
holds its setting and its default.

A document's own words still rule where a document has one:
`limits.readinessSeconds` on a master's binding is that master's readiness
window, and `pf.hosting.ready_timeout_s` is the default behind it.

## 2. The keys

Each key's kind, its default, and what the default rests on are in the one table of every key, [keys.md](keys.md).

| key | what it is |
|---|---|
| `pf.transport.discovery` | the discovery form: `rtps` (peer to peer) or `repository` (a central DCPSInfoRepo) |
| `pf.transport.peers` | a file, one `<address> <participants>` line per host; none means multicast discovery by the Simple Participant Discovery Protocol (SPDP) on one host |
| `pf.transport.domain_gain` | Real-Time Publish-Subscribe (RTPS) discovery's domain gain DG (the participant gain PG = 2 goes with it) |
| `pf.transport.resend_period_s` | the period at which a participant announces itself (SPDP ResendPeriod), seconds |
| `pf.transport.data` | the data transport; `tcp` is the only built value |
| `pf.gate.results_match_wait_s` | how long the application waits for every master's result channel before it publishes a submission; `0` is the compile-time probe |
| `pf.hosting.pair_preflight_wait_s` | how long an incomplete parent-and-child pair is waited for before its child is restarted |
| `pf.hosting.pair_preflight_repair_s` | how long the pairs are read again after a child was restarted |
| `pf.hosting.gather_chunk_bytes` | the chunk a [gathered model](https://stanmanwplan.github.io/PlasticFog/glossary/#the-gathered-model)'s text travels in |
| `pf.hosting.model_wait_s` | a parent's wait for a child's model before its first [campaign](https://stanmanwplan.github.io/PlasticFog/glossary/#campaign) |
| `pf.hosting.ready_timeout_s` | the readiness window's default: a master's wait for its children to adopt the campaign's module |
| `pf.hosting.host_map` | a file that says where each service runs: `host <name> address=<A>` and `place <service \| id:N> <host>` lines |

Six more keys of `pf.hosting.*` -- the association gates: `module_match_wait_s`,
`pair_repair`, `pair_wait_s`, `match_gate_s`, `restart_dir`,
`pair_preflight_result` -- and the keys of `pf.contract.*` are described in
`correctness_contract.md`, section 5.

### 2.1 `pf.transport.discovery` (default `rtps`)

**Why RTPS.** Peer-to-peer discovery needs no central process, and with unicast
peers (2.2) nothing rests on multicast crossing a network. **On one host, use
`repository`:** measured on an earlier build, a tree of 97 services of 8,192
devices did not stand up on one host under `rtps` with multicast discovery in
11 attempts, and stood up on the same host under `repository` in 14.8 s; one
host under `rtps` with a list of peers was not tried at that size.

**The rule a launcher follows** (`pf_DiscoveryFor`; the harness's copy is
`pf_lib_discovery_for`): the key when it is set; else `repository` when an
InfoRepo port was named on the launcher's own command line; else the key's
default. A caller that names a port has said which form it wants, so the
tree's existing [lanes](https://stanmanwplan.github.io/PlasticFog/glossary/#lane), which all name one, run as they were recorded.

The [like-for-like lanes](https://stanmanwplan.github.io/PlasticFog/glossary/#like-for-like-lane) run under both forms, each case naming its
`discovery`.

A resolved form other than the default is handed to children through
`PF_CONFIG`. Under `rtps` the conductor spawns no DCPSInfoRepo and every
process takes `-DCPSConfigFile pf_rtps.ini`, a file the supervisor writes into
the process's private copy (`pf_TransportRtps.h` has its text).

### 2.2 `pf.transport.peers`, `pf.transport.domain_gain`, `pf.transport.resend_period_s`

With no peers file a host's participants find one another by multicast SPDP.
With one, each participant is pinned to its host's address and is told the
SPDP unicast ports of every host: for participant `k` of a host, port
`7400 + DG x domain + 10 + PG x k`, and the first `participants + 12` of them
are named for each host. The peers go on ONE configuration
line, and the configuration reader cuts a line at 4,095 characters: about 225
addresses. A longer line is refused by name rather than cut.

DG = 2 and PG = 2 because the default gain of 250 puts any domain above 232
past the last port; with 2, domain 440's multicast port is 8280.

**What discovery costs.** One announcement is about 320 bytes and goes to
every peer address every resend period, so a participant adds
`320 x addresses / period` bytes per second: the plan and every process's
hosting record carry the figure (`discovery_bytes_per_s`). A longer resend
period is quieter and slower to find a restarted process; the release's tests
run 1 s.

### 2.3 `pf.transport.data` (default `tcp`, the only value)

Every service's data travels over TCP under either discovery form (the
only transport instance the services link). `rtps_udp` is refused with its
reason: it is not linked. The security specification of the Data Distribution Service (DDS Security)
needs it.

### 2.4 `pf.gate.results_match_wait_s` (default 60)

Before the application publishes a submission it waits until it and the
OverallProblem service see each other both ways and every master of the
document is matched on both result channels; then it publishes. A master it
cannot match within the wait is named, its restart is asked for once, and the
wait is taken again. The masters are the ones the document's placement names:
a master that is on the domain for another campaign is seen by the same walk
and is none of the gate's legs -- it cannot hold the gate, and no restart is
asked for it (`pf_GateMissingLegs()`, `pf_GateCountsOnlyPlacedMasters`). The
record:

```
PF_GATE_RESULTS_MATCH event=step step=gate outcome=matched since_ms=<ms> wait_s=60 ...
PF_SUBMIT: matched before publishing: ...; results_participants=<n>/<n>; masters_both_channels=<n>/<n>; overall_problem_both_ways=1/1
```

The gate exists because an answer published into
a channel that is not matched yet is lost, and the application then waits out
its whole window.

### 2.5 `pf.hosting.pair_preflight_wait_s` and `_repair_s` (15 and 60)

A master prices a child over two TCP links, one opened by each toward the
other. A stand-up can leave a pair with one of them. The services' own repair
acts at the master's first request, inside the submission: it waits, re-creates
the writer, and has the child restarted (`correctness_contract.md`, section 5).
So the check is made **before** anything is submitted:
once every service is registered the socket tables are read once a second; a
pair still incomplete after `pair_preflight_wait_s` has its child restarted,
once, and the tables are read for up to `pair_preflight_repair_s` more.

The pairs read are every parent and child of the document **and** the
OverallProblem service with every master and leaf: a module travels on that
pair, and a missing link there ends the submission `transport.module_unmatched`.

In the product the check is
the conductor's supervisor's (`pf_PairPreflight.h`), for the pairs whose two
processes it owns on its own host; the deployment goes on whatever the end and
the record says what was found.

### 2.6 `pf.hosting.gather_chunk_bytes` (default 2,097,152)

A child's model travels to its parent as text in chunks, behind a response
writer that keeps the last sixteen. At 2 MiB a 15 MB model is eight chunks; at
65,536 bytes it would be more than two hundred, far more than the writer keeps.

### 2.7 `pf.hosting.model_wait_s` (900) and `pf.hosting.ready_timeout_s` (1,200)

Both are waits of a level for the level below, and the level below is slow for
one reason: **a level adopts its module only after it has compiled
its own model**, so each level is ready one compile after the one above.

Measured on the release commit with the GPU at the root, the compile is most of
a first document's time: 283.2 of 313.8 s at 4,096 devices and 485.0 of
547.2 s at 8,192, over 14 and 9 submissions (`oracle_and_engines.md`, section
7). 900 and 1,200 s cover those trees; a larger tree, or a slower host, needs
the keys raised. A document's `limits.readinessSeconds` still rules its own
binding.

### 2.8 `pf.hosting.host_map` (default none)

```
host local address=198.51.100.3
host hostb address=198.51.100.4
place id:10058 hostb        # a service by the id its document gives it
place sub7     hostb        # or by the name its launcher knows it by
```

The addresses are placeholders (198.51.100.0/24 is reserved for documentation).

`host local` is the host the map is read on and is required: under a map every
process of that host binds and advertises its address instead of the loopback.
A service no line names runs on `local`. The [Register](https://stanmanwplan.github.io/PlasticFog/glossary/#the-register), the OverallProblem
service, and the submitting application are never placed.

**The map says where, not how.** How a process is started on another host is
the launcher's business and is refused in this file by name. The conductor
reads the key and plans from it under the built-in profile `local`: a spawn on
`local` takes the address form for the local address; a spawn the map places
elsewhere is **stated and not started** (`attach`, with its host and address,
confirmed by the submission's own registry query). To have the conductor start
a process on another host, use a deploy profile with the `ssh` provider
(`pf_Conductor_DeployProfile.h`); a map and a file profile together are
refused. The test harness starts placed services itself (section 6).

**A placement must be computed from the tree being placed** (section 4).

## 3. The hard-wired rules

| rule | its record | why there is no key |
|---|---|---|
| transport priority 0 at every writer | `cfg.transport.priority=0` on the `PF_CONFIG` line | at another priority writers and readers can fail to associate under RTPS with TCP data, or a pair can keep one of its two TCP links for good |
| a one-shot sample waits for its own reader | `PF_ONESHOT_WAIT event=oneshot_wait ...` | a sample written once (a registration; the distribution service's answer to an update) to a reader that has not matched yet is lost, so the writer waits for THAT reader, not for any reader |
| every duration on the raw clock | `clock_rate=` in the hosting record | section 5 |
| the service-status history keeps the last 512 samples on the writer and on both readers; the writer never blocks | a replaced sample: a transport WARNING `operation=history; topic=...; reader=<master or application>; lost=<n>; lost_total=<n>; history_depth=512` | the depth holds three statuses from each service of a 161-service tree, with margin |
| every process writes what it cost its host | `PF_HOSTING event=exit ...` | section 4 |
| a master numbers its children's blocks by ascending [service id](https://stanmanwplan.github.io/PlasticFog/glossary/#service-id), the module id breaking a tie | `PF_BLOCK_ORDER master_service= master_module= seed= declared= canonical=1 blocks= modules=`, one line per master per staging walk | a block's number is then a function of the document's own service ids and never of the problem's name (below) |

**The block order.** The OverallProblem service's staging walk calls each
master's children in ascending service-id order (`pf_StagingPlan_Graph.cpp`),
one per placement -- a module placed on two services is two children, each in
its own service id's place -- and the master assigns block `k` to the `k`-th
child that arrives. So a block's number at its master is the rank of its
service id among that master's children, whatever the document's problem is
called: two documents
that differ in nothing but their name number their blocks alike. A test that
wants another order names the [test hook](https://stanmanwplan.github.io/PlasticFog/glossary/#test-hook) `PF_TEST_BLOCK_ORDER_SEED=<s>` (s > 0
shuffles each master's children from the rule's order;
`oracle_and_engines.md`, section 8). No key switches the order: a retired
variable for it is not read, and a process that carries one says so once
(`PF_CONFIG refused retired=`). The staging fixture's `blocks.txt` goldens hold the numbering
(`tests/fixtures/staging_parity/README.md`).

## 4. What a process costs its host

Every service, and the application from the moment it joins the constellation,
writes one line on its own stream, once -- a service when it leaves its loop to
shut down, the application when it exits:

```
PF_HOSTING event=exit role=<role> service=<id> pid=<pid> memory_peak_mb=<peak resident, MB>
    memory_peak_pss_mb=<peak PSS, MB> clock_rate=<MONOTONIC / MONOTONIC_RAW over its life>
    discovery_bytes_per_s=<its announcements>
```

and a master puts the same four figures, as they stand, on every results
envelope it publishes (`hosting`, additive). The record is written at the
shutdown and not left to the process's exit because a teardown does not always
reach its end (section 7).
`memory_peak_mb` is the kernel's own peak of the resident set;
`memory_peak_pss_mb` is the largest PSS the process read (every ten seconds,
and at each record), which sums across a host's processes to what the host
really holds.

**Why.** A service's size is not a property of its role: the same leaf is
larger in a larger tree, so per-role figures from a smaller tree leave a larger
one short. The only figures a placement can rest on are the ones measured in
the tree being placed. No placement rule is built on them here; they are the
planner's input. The harness gathers the records into `hosting.tsv` and prints
one `PF_E2E_HOSTING` line.

One more hosting record says where a block was priced when its service did
not price it. A master that prices a remote block on its own copy of it, in
the place of a child that did not answer under the [failure policy](https://stanmanwplan.github.io/PlasticFog/glossary/#failure-policy)
`substitute` (a [STAND-IN](https://stanmanwplan.github.io/PlasticFog/glossary/#stand-in): `oracle_and_engines.md`, 2.4;
`correctness_contract.md`, section 2), writes once per block, when the
stand-in first prices it:

```
PF_HOSTING event=substitute role=rmp|mid service=<id> block=<b> child=<id> cause=<cause>
    by=stand_in model=parent_copy mechanism=dip_cbc_fallback round=<r>
```

## 5. The clock

Every interval the services and the application measure -- every `*_ms` and
`*_us` they write, and every deadline they wait until -- is taken on
`CLOCK_MONOTONIC_RAW` (`pf_Clock.h`, `pf_RawClock`). A wait handed to a library
as a length (`sleep_for`, `wait_for`, a DDS wait, an engine's own time limit)
is counted on that library's clock; what the tree writes about it afterwards is
measured on the raw one. The standard steady clock
is adjusted by the kernel, and on a host whose clock is being corrected it can
run off the hardware's for hours, in either direction and by a different amount
on each host, so a duration read off it is that far off and two hosts' figures
for one run disagree. A wall-clock stamp stays a
wall-clock stamp.

`clock_rate` in the hosting record is the adjusted clock's rate against the raw
one over the process's life: 1.0000000 on a host whose clock runs true. It
shows the host's state; it is not a correction to apply, because the durations
beside it are already raw. No source of the product names the steady clock
(ctest `pf_Clock_Rule`).

## 6. Two hosts

A PlasticFog constellation can be hosted on two machines. **The form
that hosts:** every service bound to and advertising its own host's LAN
address; RTPS discovery with unicast peers; TCP data at transport priority 0;
the Register, the OverallProblem service, and the application on the root's
host. In that form, measured on the release commit, the 8,192-device fleet in
97 services on two hosts answers its first document in 547.93 s with the GPU at
the root (the median of three runs; `oracle_and_engines.md`, section 4). In 161
services the same fleet is a 42 GiB tree that two hosts could not hold
(measured on an earlier build).

| | the product has | the harness supplies today |
|---|---|---|
| where a service runs | the key `pf.hosting.host_map`; a deploy profile's hosts and placements | -- |
| the address form on each host | the conductor's plan (transport file, listen endpoint, RTPS file pinned to the address) | the same form, written by `tests/e2e/lib.sh` |
| the peers | `pf.transport.peers`, or the plan's own from a [host map](https://stanmanwplan.github.io/PlasticFog/glossary/#host-map) or a profile | written from the placement when no peers file is named |
| starting a service on another host | a deploy profile's `ssh` provider through `pf_Launch` (repository form only: `pf_Launch` does not carry the RTPS file yet) | `PF_E2E_HOST_MAP`: an ssh prefix and that host's build of the same commit; staged, launched, watched, restarted, and stopped there |
| the pair pre-flight | the supervisor's, for pairs on its own host | its copy, across both hosts' socket tables |
| restarting a service that a gate names | the supervisor's `restart` verb (an operator's; no policy) | a watcher that answers restart requests |
| a placement from measured sizes | the figures (section 4) | -- (no rule is built) |

**What remains:** the remote launch under RTPS in the product (the row above);
a restart policy in the supervisor; a way to name peers past one configuration
line (about 225 addresses), and a quieter discovery; DDS Security, which needs
RTPS/UDP data; a repair path for a master on the second host; a third host.

## 7. Known defects and limits that touch these settings

- **The in-submission pair repair.** When the pre-flight is skipped and a pair
  is incomplete, the services' own repair acts inside the submission and its
  waits are the submission's: the pre-flight is the protection against that
  cost. A repaired pair serves the submissions that follow
  (`correctness_contract.md`, section 8, item 11).
- **The exact engine's time limit.** The fused root LP is solved under a limit
  whose default scales with its rows,
  `max(300, 2 x 236 x (rows / 266,964)^2.768)` seconds: 300 s up to 226,645
  rows, 472 s at 266,964, 3,210 s at 533,638 (`pf_Config.h` states the rule).
  A GPU solve its limit ends is recorded `engine_timeout=1` and goes to the way
  back; an EXACT solve its limit ends has no way back behind it: the node is
  left unseeded and its campaign prices as one without the [oracle](https://stanmanwplan.github.io/PlasticFog/glossary/#the-oracle). This is the
  **exact** engine's default; the GPU engines keep 300 s at every size.
  Measured on an earlier build, the primal-dual hybrid gradient for linear programming (PDLP)
  at 1e-9 per row took 15.96 s on the
  4,096-device root's LP (266,964 rows) and 33.73 s at 8,192 devices (533,638
  rows), the medians of three runs. A GPU solve that does not converge spends
  its whole limit before the way back acts, so a longer limit only makes that
  cost more: one strict PDLP solve of the 266,964-row LP in thirteen did not
  converge, for a reason not found (measured on an earlier build;
  `oracle_and_engines.md`, section 9, item 1). The key is `pf.oracle.engine_s`
  (0, the default, is this rule; `oracle_and_engines.md`, section 2.3), and
  every GPU solve writes the library's own log to a file named on its record.
- **How a service ends.** A service stops its association pollers before it
  empties its participant, and ignores SIGPIPE, so that it does not end in an
  assertion inside OpenDDS (`RcHandle<BitSubscriber>`, exit status 134) or a
  broken pipe (status 141) after its answer (`correctness_contract.md`,
  section 8, item 13). The hosting record is written before the teardown, and
  the harness names every service that does not end with status 0
  (`PF_E2E_EXIT services=<n> abnormal=<m>`).
- **RTPS/UDP data** is not built (2.3).

## 8. The harness's options

`tests/e2e/README.md`, "The harness's options for transport and hosting",
lists them (`--key`, `--config`, `--inforepo-port`, `PF_E2E_LAUNCH_PARALLEL`,
`PF_E2E_PAIR_PREFLIGHT`, `PF_E2E_RTPS_SETTLE`, `PF_E2E_HOST_MAP`,
`PF_E2E_RESUBMIT`, `PF_E2E_LFL_HOST_MAP`, `PF_E2E_SUBMIT_SETTLE`,
and `PF_E2E_PAIR_PREFLIGHT_REPAIR`). No service reads any of them.

The like-for-like lanes `pf_e2e_lfl_*` (the same README) hold their answers
to the digit.
