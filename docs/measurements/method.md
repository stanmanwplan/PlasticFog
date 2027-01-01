# How the measurements were made

This page states how the runs behind [Measurements](../measurements.md) were
made: what a run sends and what each service does with it, the engines and
their settings, the clocks, the hosts, and the commands. [The measured
problems](problems.md) gives the problems themselves: the model, its source,
its data, and its sizes.

## What a run does

A timed run sends up to three submissions in turn: A, the initial submission;
B, a revision; and C, B sent again ([Initial submissions and
revisions](../measurements.md#initial-submissions-and-revisions)). The
three-level runs of [Tree depth and
discovery](../measurements.md#tree-depth-and-discovery) sent A and B, and its
four-level runs A alone; the runs of the plan-selection problems, the other
runs by pricing rounds, and the runs of the trees of six
[service levels](../glossary.md#service-level) sent an
initial submission and one more. The run told here is the one behind [Where the
time went](../measurements.md#where-the-time-went): 4,096 devices on one host,
cuOpt at the root, the repository form of discovery, the median run of three
(measured on the release commit, in that run's own records). Its tree is a root
over 16 coordinators ([mids](../glossary.md#mid)) over 64 leaves, and every
boundary is priced by Dantzig-Wolfe decomposition ([The tree of
services](problems.md#the-tree-of-services)). How the root proves its answer in
these steps is explained under [Model gathering](../model-gathering/index.md).

### A, the initial submission

Each step names its part of the table in [Where the time
went](../measurements.md#where-the-time-went), with the part's time in A.

1. **The client starts and sends A**, the whole definition, to services that
   have just started. The part ends when the root starts the submission. *From
   the client's start to the root's start*: 3.794 s.
2. **Every service takes its [module](../glossary.md#module) and compiles its
   model**, each in its own process. Compiling took 0.155 s for the root's own
   model, 194.76 s for a coordinator's (service 1128), and 88.04 s for a leaf's
   (service 9968), each the compile's own time in the service's record. A leaf
   waits for nothing but its own module, which reaches it from the client's
   definition as each coordinator's does: it does not wait for its coordinator,
   and the last leaf took its module 119.3 s after the root started the
   submission. The part ends when every child has taken its module; the last
   was service 1078, whose compile took 283.80 s, having begun before the root
   started the submission: every service is handed its module as the definition
   is distributed (the leaves began their compiles from 1.6 s before the root's
   start to 0.1 s after it). *Every service takes its module*: 283.352 s.
3. **The root gathers the models below it.** It asks each of its 16
   coordinators for its model, and each ships its model, which holds its own
   rows and its four leaves' parts: 59,774,618 bytes in all. *The root asks
   the 16 masters below it for their models*: 1.415 s.
4. **The root assembles its model**: its own rows and the 16 coordinators'
   models make one linear program of 266,964 rows, 558,640 columns, and
   1,770,985 nonzeros, the whole problem. *The root assembles its model*:
   0.353 s.
5. **The root solves that model with cuOpt's primal-dual hybrid gradient for
   linear programming (PDLP)**, from nothing. cuOpt is chosen because the
   model's 266,964 rows reach the threshold of 250,000 rows ([Engines and
   settings](#engines-and-settings)). The engine ends optimal after 15.910 s
   of its own time. *The root's solve*: 15.958 s.
6. **The root checks cuOpt's point and prepares the prices.** Every row and
   every bound of the point is within the contract's 1e-9 (the worst row
   residual is 6.67e-10), so the root admits the point and seeds it. *After
   the solve, before the pricing*: 0.727 s.
7. **The root prices all 16 children once, at the solve's prices.** Each
   coordinator then solves its own model once with CLP: service 1128's model
   of 17,646 rows took 41,775 iterations and 5.0 s. It hands each of its four
   leaves the leaf's part of that solution, which the leaf checks, and prices
   the four leaves in one round, in which each leaf solves its own model once
   with HiGHS. The coordinator's gap closes (3.29e-10), and it answers the
   root. Meanwhile the root solves each child's shipped model at the same
   prices, 16 at once, and compares each child's answer with that minimum: 16
   compared, none differs. *The pricing of all 16 children once*: 6.506 s.
8. **The children confirm the point.** The root asks each coordinator to
   confirm its part of the answer. A coordinator checks every row of its model
   at the root's point (service 1128: 17,646 rows, the worst residual 0) and
   asks its four leaves, which check their parts (leaf 9968's worst residual:
   1.72e-10). All 16 confirm. *The confirmation by the children*: 1.402 s.
9. **The root publishes the answer, and the client receives it**: optimal,
   proven under the contract (`proven_under_contract`, contract `app1e-9`),
   with the objective 4144.0701530940314. *The rest, up to the answer at the
   client*: 0.293 s. *The whole*: 313.800 s.

### B and C

**B.** The same client sends B 5 s after A's answer. The services whose models
the change touches, 13 of the 81 (3 coordinators and 10 leaves), write the
changed numbers into the models they hold, and nothing is compiled. The root's
own model is unchanged. The root gathers every model again, assembles its
model, and compares it with the one it kept: 19,315 right-hand sides changed,
and no bound and no cost. cuOpt starts from the last answer's point and ends
in 10.502 s. The pricing of the 16 children and the confirmation follow as in
A. The answer is optimal and proven under the contract, with the objective
4114.9651980003937, after 22.898 s in all.

**C.** A second client sends B's document again, 5 s after B's answer. No
service changes its model. The root gathers and assembles again, finds nothing
changed, and keeps the last answer: the root runs no engine, and its solve step
takes 47.6 ms. It admits the kept point and prices the 16 children once, each of
which solves its own model again. It then asks for their confirmation, as in A.
The answer has B's objective.

### Rounds

A, B, and C each closed at [round zero](../glossary.md#round-zero): each answer
reads `"rounds": 0` (measured on the release commit). Under the contract the
root admits cuOpt's point; the children are priced once at that optimum's
prices inside round zero, and the bound from those prices meets the value, so
no pricing round follows. Pricing by rounds is measured on the Results page,
under [Model gathering against pricing
rounds](../measurements.md#model-gathering-against-pricing-rounds).
[Speculative farming](../glossary.md#farming) is measured on the page on the
graphics processing unit (GPU), [The GPU in the
solution](../gpu.md#speculative-farming-does-not-pay-on-the-labs-shapes-and-hosts).

### What differs in the other runs

- **8,192 devices on two hosts**, under Real-Time Publish-Subscribe (RTPS)
  discovery (the median run of three): the root is over 32 coordinators over
  64 leaves of 128 devices, and host B runs leaves ([Hosts and
  placement](#hosts-and-placement)). The root's [gathered
  model](../glossary.md#the-gathered-model) of 533,638 rows goes to cuOpt's
  PDLP: 34.51 s in A. In B cuOpt's warm start was refused after 22.57 s, and
  the root solved again from nothing, 45.61 s in all ([When a warm start
  fails](../measurements.md#when-a-warm-start-fails)). C kept the answer. Each
  answer closed at round zero (measured on the release commit).
- **The deeper tree** (4,096 devices, four [service levels](../glossary.md#service-level), the repository
  form, cuOpt at the root): a root over 4 substation coordinators, each over 4
  feeder coordinators, each over 4 leaves of 64 devices. Each substation
  gathers its four feeders' models before it ships its own. Priced by the
  root, a substation solves its gathered model of 70,585 rows with HiGHS,
  chosen because that model reaches the exact engine's threshold of 50,000
  rows: 140,184 iterations in 50.9 s. A's answer closed at round zero
  (measured on the release commit, in one run's records).
- **HiGHS at the root** (4,096 devices, the repository form, one run): with no
  GPU key set, the root solves the same gathered model with HiGHS 1.15.1 with
  its default options, under which HiGHS solves a linear program by the dual
  simplex method: 400,505 simplex iterations and 238.79 s in A, by the root's
  record of its solve. B starts from the engine the root kept, 11,482
  iterations and 32.84 s; C keeps the answer. With an exact engine at the root,
  each of the 16 coordinators is asked twice in each of A, B, and C, both times
  at the gathered model's prices. The first request is the [model
  probe](../glossary.md#model-probe), which prices every coordinator once,
  exactly, before any part of the root's point is confirmed, and compares that
  price with the minimum of the model the coordinator shipped. The second is
  the first pricing round, priced at the same prices, whose answers form the
  bound. For the first request each coordinator solved its gathered model with
  CLP from nothing, 30,872 to 49,788 iterations; for the second it started from
  that answer and needed no iteration. With cuOpt at the root the probe's
  answer is the coordinator's plan, and no coordinator is asked twice. The
  second exchange is the first pricing round, so each answer reads `"rounds":
  1`. At 8,192 devices on two hosts (RTPS discovery, one run), A took 1,014,207
  iterations and 1,432.56 s, and B 80,530 iterations and 200.23 s, by the same
  record, and each of the 32 coordinators was asked twice in the same way,
  32,913 to 48,289 iterations from nothing and then none (measured on the
  release commit, in the runs' records).
- **The deeper tree's revisions** ([Four service levels at 4,096
  devices](../measurements.md#four-service-levels-at-4096-devices); three runs
  with cuOpt at the root and one with HiGHS): each run sends A, B, and C, as
  above, with 2,400 s allowed for each, and every master gathers. In each
  submission each of the 4 substation coordinators solves its gathered model of
  64,473 to 70,585 rows with HiGHS, once with cuOpt at the root and twice with
  HiGHS; the 16 feeder coordinators solve theirs with CLP, and the leaves price
  with HiGHS (measured on the release commit, in the runs' records). In A the
  four substation coordinators took 4 solves, 392,763 iterations, and 78.606 s
  with cuOpt at the root, in A's median run. With HiGHS at the root they took 8
  solves, 4 of them recorded as starting from the solve before, 784,918
  iterations, and 144.448 s (one run). In B and in C they took 368,987
  iterations with cuOpt at the root (63.905 s and 64.233 s, in that median
  run), against 742,956 with HiGHS (119.255 s and 118.699 s) (measured on the
  release commit). So a second HiGHS solve took about as many iterations as the
  first: a master's HiGHS is handed the whole model each time and starts from
  nothing, since only the root's first solve is given the engine that it kept
  (design; in the source, `pf_DecompApp.cpp` and `pf_OracleEngine.cpp`). CLP
  solves again on the model that it holds, and the feeder coordinators' second
  solves took almost none: 639,856 iterations in 32 solves with cuOpt at the
  root, 16 of them recorded so, and 637,872 in 64, 48 of them recorded so, with
  HiGHS (measured on the release commit, in A, in the same runs).
- **The grid trees of 64, 256, and 1,024 devices** ([Three to five service
  levels on smaller
  trees](../measurements.md#three-to-five-service-levels-on-smaller-trees)):
  each run sends A, B, and C, with 600 s allowed for each, and every master
  gathers. The root's engine is the rule's, CLP below 50,000 rows and HiGHS
  from there: CLP at 64 and 256 devices, HiGHS at 1,024. In the other rows a
  key sets it: `pf.oracle.engine_exact_min_rows` at 10,000 puts HiGHS at the
  root of 256 devices, and at 100,000 puts CLP at the roots of 1,024 devices;
  `pf.oracle.engine_gpu=cuopt_pdlp` with `pf.oracle.engine_gpu_min_rows=1`
  puts cuOpt there, under the application contract. Every master below the
  root solves its gathered model with CLP, and the leaves price with HiGHS
  (measured on the release commit, in the runs' records).
- **The two integer trees** ([Integer trees: CBC, cuOpt, and
  SYMPHONY](../measurements.md#integer-trees-cbc-cuopt-and-symphony)), the rows
  s3 and d4 of [the plan-selection family](problems.md#the-plan-selection-family): each run
  sends the initial submission and then the same submission again, with 600 s
  allowed for each, and every master gathers. The root solves its gathered
  integer model with CBC, or with cuOpt's mixed-integer solver under
  `pf.oracle.engine_gpu_mip=cuopt`; each master below it solves its gathered
  model with CLP and its integer model with CBC; the leaves price with CBC, or
  with SYMPHONY where a row names it (measured on the release commit, in the
  runs' records).
- **The runs by pricing rounds** ([Model gathering against pricing
  rounds](../measurements.md#model-gathering-against-pricing-rounds)): the
  linear plan-selection tree, the two integer trees, and the grid trees of 64
  and 256 devices, with 600 s allowed for each submission. With
  `pf.oracle.placement=mids` the root and every master that has a master among
  its children price by rounds, and the lowest masters gather; with `none` no
  master gathers, and `pf.oracle.mid_warm` is set with it, to `off` or `on`.
  Each run sends the initial submission and a second: a revision on the linear
  tree (the root's demand) and on the grid trees (the demand of a tenth of the
  devices), and the initial submission again on the integer trees. The leaves
  price with HiGHS on the linear and grid trees, and with CBC on the integer
  trees (measured on the release commit, in the runs' records).
- **The two trees of six service levels** ([Columns retained from earlier
  solves](../measurements.md#columns-retained-from-earlier-solves)): two
  configurations of the [configuration
  ladder](../quality/tests/index.md#the-configuration-ladder),
  `d6-dwben-cbc-clp` and `d6-dwben-highs-highs`, which mix price-directed and
  resource-directed masters. Each run sends the configuration's definition
  twice, through `tests/e2e/run_document.sh`, with 600 s allowed, as shipped
  and with `pf.oracle.mid_warm=off`. No master gathers a model: each solves by
  rounds, with the engines that its definition names (measured on the release
  commit, in the runs' records).

## The release build

The timed runs used a release build of the release commit, in its own tree,
`build-release` (measured on the release commit, in the runs' records). No
preset of `CMakePresets.json` makes it: it is the preset `ubuntu-cli-debug` with
the build type `Release`, whose flags `-O3 -DNDEBUG` stand in place of the debug
build's `-g`, and the test options off, which `ubuntu-tests` turns on (design).

```bash
cd ~/dev/repos/resolvium_foundational_framework && cmake --preset ubuntu-cli-debug -B build-release -DCMAKE_BUILD_TYPE=Release && cmake --build build-release -j5
```

`tests/tools/perf/perf_run.sh` and `tests/e2e/run_document.sh` run the programs
of `build/` unless `PF_BUILD_DIR` names another tree, as
`PF_BUILD_DIR="$PWD/build-release"` does (design).

## Engines and settings

The settings of the timed runs, as the root's record of its configuration and
the derived definition give them (design):

| what | setting |
|---|---|
| the contract | the application contract: `pf.oracle.point_contract=1e-9`, with `pf.contract.row_tol=1e-9`; a point is admitted when every row and every bound is within 1e-9 |
| the stop tolerance | `pf.contract.stop_tol=1e-6`, the relative tolerance of every guard and of the stop |
| cuOpt at the root | `pf.oracle.engine=auto` and `pf.oracle.engine_gpu=cuopt_pdlp`; with `pf.oracle.engine_gpu_min_rows` at its default of 250,000, a root's gathered model of 250,000 rows or more goes to cuOpt's PDLP, and a smaller one to the exact engine; `pf.oracle.gpu_lock` names one file for each host, so that one GPU solve runs at a time |
| the exact engine | `pf.oracle.engine_exact=auto` with `pf.oracle.engine_exact_min_rows=50000`: CLP below 50,000 rows, HiGHS at or above |
| cuOpt's settings | PDLP (`method` 1), presolve off, the six tolerances at 1e-9 (`pf.oracle.engine_tol`), the residual tested on each constraint (`per_constraint_residual`, the key `pf.oracle.engine_pcr`), a limit of 300 s for one solve, its log written to a file, and every other setting at cuOpt's default; a revision's solve is given the last answer's primal and dual point |
| HiGHS's settings | its default options: the product sets only HiGHS's output flag and its time limit |
| the warm start and the gathering | `pf.oracle.root_warm=on`; `pf.oracle.subtree_model=gather` |
| the leaves | HiGHS, the engine the definition names at every subproblem service |
| the limits | `pricingCallCeiling` 1,000,000 at every master; `replyTimeoutSeconds` 3,600 at every subproblem service; the [results window](../glossary.md#results-window) 5,400 s; `convergenceTolerance` 1e-6, which the definition carries and no node applies ([Known issues](../known-issues.md#settings-that-are-accepted-and-not-applied)); `maxIterations` 0 and `timeLimitSeconds` 0, no limit |
| the versions | HiGHS 1.15.1, linked statically; NVIDIA cuOpt 26.08.00 (the package `libcuopt-cu13` 26.8.0); on host A, the NVIDIA driver 610.88 with CUDA 13.3, as `nvidia-smi` read them there after the runs (no record of the runs holds them); the other engines and libraries at the versions that [Installation](../getting-started/installation.md) builds: CLP 1.17.11, CBC 2.10.13, SYMPHONY 5.6.19, DIP 0.95.1 with the tree's patch, Zimpl 3.8.0, OpenDDS 3.33.0, and gcc 13.3.0, as each install on host A states of itself (read after the runs) |

Without `pf.oracle.engine_gpu`, the same rule of sizes puts HiGHS at a root of
266,964 rows, as in the runs with HiGHS at the root ([How a configuration key
is set](../getting-started/what-fits.md#how-a-configuration-key-is-set)).

The runs of [Depth, size, and the engine at the
root](../measurements.md#depth-size-and-the-engine-at-the-root) and [Model
gathering against pricing
rounds](../measurements.md#model-gathering-against-pricing-rounds) set these
as well (design):

| what | setting |
|---|---|
| where model gathering applies | `pf.oracle.placement`: `all`, the default, where every master gathers; `mids`, where the lowest masters gather and the masters above them price by rounds; `none`, where no master gathers. Named with it, `pf.oracle.mid_warm`: `on`, a master starts each new solve of its own from the columns that its children returned earlier in the same submission, or `off`; its default, `auto`, is `on` where the master's subtree has an integer column |
| the root's exact engine, where a row sets it | `pf.oracle.engine_exact_min_rows`, at 10,000 or at 100,000 |
| cuOpt at a smaller root | `pf.oracle.engine_gpu=cuopt_pdlp` with `pf.oracle.engine_gpu_min_rows=1`, under the application contract above |
| the root's integer engine | CBC, or cuOpt's mixed-integer solver with `pf.oracle.engine_gpu_mip=cuopt` |
| the leaves | HiGHS on the grid trees and the linear plan-selection tree; CBC on the integer trees, or SYMPHONY where a row names it; on the trees of six service levels, the engines that the configuration names |
| the time allowed | 600 s for each submission, and 2,400 s at four service levels and 4,096 devices: the client's results window, which the root's own budget follows |

The root's budget is the window less a margin, 480 s of the 600 in the runs by
rounds. Where it ends before an answer, the root ends its search and answers
with what it holds. On the grid tree of 64 devices with `none` it asked each
master below it once more at the window's prices and answered
`iteration_limit`, with a bound and no solution; on the four-level integer
tree with `none` and `pf.oracle.mid_warm=off` it answered `time_limit`, with
its best solution and a bound (measured on the release commit, in the runs'
records).

The check that [Results](../measurements.md#three-to-five-service-levels-on-smaller-trees)
names: where the root's model has at most 20,000 rows, the root's first solve
by HiGHS or by cuOpt in its process is followed once by a CLP solve of the
same model, whose duals and objective are compared with the engine's and
recorded (design). At 256 devices that CLP solve took 2.2 s, and it is part of
A (measured on the release commit).

## Clocks

Every time on [Measurements](../measurements.md) is in seconds, from sending a
submission to its answer at the client, unless the sentence names another
clock; the time of C, which a second client sends, runs from that client's
start to its exit. The records give each clock as follows (measured on the
release commit, in the median run at 4,096 devices with cuOpt at the root):

- **A** runs from the harness's launch of the client to A's answer at the
  client: 313.800 s.
- **B** runs from the client's start of B to B's answer at the client: 22.898
  s. The same client sends B, 5 s after A's answer.
- **C** runs from the second client's launch to its exit: 13.05 s, the median,
  in a run other than the one that holds A's and B's medians. C so holds that
  client's start: about 0.5 to 3.1 s on the trees of 64, 256, and 1,024
  devices, where C can therefore exceed B (measured on the release commit).
- **The parts of [Where the time
  went](../measurements.md#where-the-time-went)** are differences of the run's
  own clock readings: the client's launch, the root's start of the submission,
  the moment every child had taken its module, the last model gathered, the
  assembly's duration, the solve's duration, the moments the root lets its
  next message go out before and after the pricing and after the confirmation,
  and the answer at the client. So the parts add up to the whole.
- **The root's solve** is the root's own record of its solve: 15.958 s in A
  and 10.502 s in B. The engine's own time inside it is 15.910 s in A.
- **The share of compiling** in an initial submission is read from the records of
  each run's phases: 0.902 at 4,096 devices and 0.886 at 8,192.

## Hosts and placement

Two hosts on one wired network, of 2.5 Gb Ethernet, each running Ubuntu 24.04
in the Windows Subsystem for Linux (WSL2) on Windows 11. The hosts' figures are
those an earlier build's measurement recorded (measured on an earlier build),
but for host A's memory, read again on the release commit, and host B's
processor and GPU, read on that host after the runs.

| host | what it has | what it runs |
|---|---|---|
| A | an AMD Ryzen 7 9800X3D, with 8 cores and 16 threads, and an NVIDIA GeForce RTX 5090 with 32,607 MiB; its Linux guest has 78 GiB of memory (measured on the release commit, as `free -g` gives it) | the root, always, and every service of a run on one host; a GPU at the root is always host A's |
| B | an Intel Core Ultra 9 275HX, with 24 cores and 24 threads, and an NVIDIA GeForce RTX 5070 Laptop GPU with 8,151 MiB, which no timed run used (the processor and the GPU as read on the host after the runs); its Linux guest has about 15 GB of memory | leaves, in the runs across two hosts: 44 at 4,096 devices, and 38 of the 64 at 8,192 devices |

## Discovery

The services talk over the Data Distribution Service (DDS) standard, and find
each other by one of two forms ([The
network](../getting-started/network.md#the-two-forms-of-discovery)). Under the
**repository** form one extra process (`DCPSInfoRepo`) introduces the services
to each other. Under **Real-Time Publish-Subscribe (RTPS)**, the standard's own
wire protocol, the services find each other themselves: on one host by
multicast, unless a run names unicast peers, and across two hosts by a list of
unicast peers. Every run of the Results page on one host used the repository
form, but the runs under RTPS of [Tree depth and
discovery](../measurements.md#tree-depth-and-discovery), and every run across
two hosts used RTPS with unicast peers.

## The commands

Each command runs from the root of the source tree. The generators need Python
3 with `numpy`, `scipy`, and `highspy`; the runs for this page used `highspy`
1.15.1, the HiGHS version the product links. A `<dir>` is a folder of yours.
`<the update document>` is the file `revision_demand.update.json` that the
revision writer writes (below), and `<a manifest with its row>` is the file
`manifest_row.tsv` that the generator writes into a problem's folder, which
holds that problem's row.

**The problems.** The generator writes a problem's models, data, and
definition into `<dir>`. Its arguments for each problem of the family, from
the manifest rows of the tree and of the measurements (design):

```bash
python3 tests/tools/perf/gen_perf.py --family f5 --seed 20262201 --id f5_n64_t96_s20262201_wide_root --out <dir> --tree 2,2,4,4 --slots 96 --shape WIDE_ROOT --pricing-call-ceiling 1000000 --reply-timeout-seconds 3600 --results-wait-seconds 5400
python3 tests/tools/perf/gen_perf.py --family f5 --seed 20262201 --id f5_n64_t96_s20262201_depth4 --out <dir> --tree 2,2,4,4 --slots 96 --shape DEPTH4 --pricing-call-ceiling 1000000 --reply-timeout-seconds 3600 --results-wait-seconds 5400
python3 tests/tools/perf/gen_perf.py --family f5 --seed 20262201 --id f5_n64_t96_s20262201_depth5 --out <dir> --tree 2,2,4,4 --slots 96 --shape DEPTH5 --pricing-call-ceiling 1000000 --reply-timeout-seconds 3600 --results-wait-seconds 5400
python3 tests/tools/perf/gen_perf.py --family f5 --seed 20262201 --id f5_n256_t96_s20262201_wide_root_k4_lean --out <dir> --tree 2,2,4,16 --slots 96 --shape WIDE_ROOT --devices-per-leaf 4 --copies lean --pricing-call-ceiling 1000000 --reply-timeout-seconds 3600 --results-wait-seconds 5400
python3 tests/tools/perf/gen_perf.py --family f5 --seed 20262201 --id f5_n1024_t96_s20262201_wide_coord_k16_lean --out <dir> --tree 4,4,4,16 --slots 96 --shape WIDE_COORD --devices-per-leaf 16 --copies lean --pricing-call-ceiling 1000000 --reply-timeout-seconds 3600 --results-wait-seconds 5400
python3 tests/tools/perf/gen_perf.py --family f5 --seed 20262201 --id f5_n1024_t96_s20262201_depth4_wide_k16_lean --out <dir> --tree 4,4,4,16 --slots 96 --shape DEPTH4_WIDE --devices-per-leaf 16 --copies lean --pricing-call-ceiling 1000000 --reply-timeout-seconds 3600 --results-wait-seconds 5400
python3 tests/tools/perf/gen_perf.py --family f5 --seed 20262201 --id f5_n4096_t96_s20262201_wide_coord_k64_lean --out <dir> --tree 4,4,16,16 --slots 96 --shape WIDE_COORD --devices-per-leaf 64 --copies lean --pricing-call-ceiling 1000000 --reply-timeout-seconds 3600 --results-wait-seconds 5400
python3 tests/tools/perf/gen_perf.py --family f5 --seed 20262201 --id f5_n8192_t96_s20262201_wide_coord_k128_lean --out <dir> --tree 4,8,16,16 --slots 96 --shape WIDE_COORD --devices-per-leaf 128 --copies lean --pricing-call-ceiling 1000000 --reply-timeout-seconds 3600 --results-wait-seconds 5400
python3 tests/tools/perf/gen_perf.py --family f5 --seed 20262201 --id f5_n4096_t96_s20262201_depth4_wide_k64_lean --out <dir> --tree 4,4,16,16 --slots 96 --shape DEPTH4_WIDE --devices-per-leaf 64 --copies lean --pricing-call-ceiling 1000000 --reply-timeout-seconds 3600 --results-wait-seconds 5400
```

To size its capacities, the generator solves the whole problem as one linear
program with HiGHS, many times over, so the three of 4,096 and 8,192 devices
take far longer than the others. Where the environment variable
`PF_F5_PHYS_CACHE` names a folder, the generator keeps each problem's
calibrated capacities there in a file of its own, and a later run that finds
the file reads them from it and solves nothing. The generator was run again at
the tag on the five problems of the earlier measurements, those of 256, 1,024,
and 8,192 devices and the two of 4,096, with the calibration files of the
download; and on those of 256 and 1,024 devices with masters at the feeders
without them as well ([Repeating a measurement](#repeating-a-measurement)).

**A revision.** The revision writer scales the demand of a tenth of a
problem's devices by 0.95 and writes an update document beside the changed
data files:

```bash
python3 tests/tools/perf/gen_revision.py <instance dir> --out <dir> --change demand
```

It prints one line of what it changed. For the problems of 256, 4,096, and
8,192 devices it changed 1,356, 19,315, and 36,159 data rows, the last two the
counts the roots' records give for B ([A revision](problems.md#a-revision)).
It writes the update document, `revision_demand.update.json`, into `<dir>`,
and the changed data files under `upd_demand/` beside it. A timed run with
`--instance` stages the folder that the option names and reads the changed
files from there, so for such a run `<dir>` is that folder.

**A timed run.** `tests/tools/perf/perf_run.sh` stages a problem, starts the
services, sends A, B, and C, and writes one row of results. With the options
of the measurements, for the problem of 256 devices the tree keeps:

```bash
PF_E2E_RESUBMIT=same PF_E2E_RESUBMIT_AGAIN=5 PF_UPDATE_ANSWER_WAIT_S=3600 tests/tools/perf/perf_run.sh --manifest tests/fixtures/lfl/MANIFEST.tsv --row f5_n256_t96_s20262201_wide_root_k4_lean --instance tests/fixtures/lfl/f5_n256_t96_s20262201_wide_root_k4_lean --tsv <dir>/runs.tsv --columns 1 --placement local --engine highs --domain 440 --inforepo-port 12540 --key pf.oracle.engine_gpu=cuopt_pdlp --key pf.oracle.point_contract=1e-9 --timeout 3600 --workdir <dir>/run --keep --update-doc <the update document> --update-after 5
```

`--instance` stages the kept files once every file the manifest row lists
matches its digest; without it the script regenerates the problem, and the
regeneration is refused where a digest misses. `<the update document>` is the
file `revision_demand.update.json` that the revision writer wrote into that
folder. `--inforepo-port` gives the repository form of discovery; without it
the form is RTPS. At 256 devices the root's gathered model has 18,708 rows,
under the threshold for cuOpt, so the exact engine solves it unless
`pf.oracle.engine_gpu_min_rows` is set lower. The answers then read `proven`.
The harness compares the proof word of A's answer with the variable
`PF_E2E_EXPECT_PROOF`, and expects `proven` where the variable is not set, as
here. Where the word is another, the harness ends the run with `RESULT: FAIL`,
and the script writes the row of results and then ends with status 1: with
`PF_E2E_EXPECT_PROOF=proven_under_contract`, this run ends so. The problems of
4,096 and 8,192 devices and the deeper tree are not in the tree's manifests.
This command was run at the tag as it is printed here: A, B, and C each read
`optimal` / `proven`, and the script ended with status 0.

**The runs on the other trees and by pricing rounds.** One command for each
kind of run of [Depth, size, and the engine at the
root](../measurements.md#depth-size-and-the-engine-at-the-root) and [Model
gathering against pricing
rounds](../measurements.md#model-gathering-against-pricing-rounds), as the
records of those runs give it (design). `<one file for each host>` is the
GPU lock's file, and a problem that the source tree does not hold is named by
`--manifest <a manifest with its row>` and `--instance <its folder>` ([Making
the large problems again](problems.md#making-the-large-problems-again)). The
commands for the grid tree of 1,024 devices and for d4 were run at the tag, as
each states below; the others were not run again at the tag.

The deeper tree with cuOpt at the root; the run with HiGHS at the root drops
the keys of the GPU and does not set `PF_E2E_EXPECT_PROOF`:

```bash
PF_E2E_RESUBMIT=same PF_E2E_RESUBMIT_AGAIN=5 PF_UPDATE_ANSWER_WAIT_S=2400 PF_E2E_EXPECT_PROOF=proven_under_contract tests/tools/perf/perf_run.sh --manifest <a manifest with its row> --row f5_n4096_t96_s20262201_depth4_wide_k64_lean --instance <its folder> --tsv <dir>/runs.tsv --columns 1 --placement local --engine highs --domain 440 --inforepo-port 12540 --key pf.oracle.engine_gpu=cuopt_pdlp --key pf.oracle.point_contract=1e-9 --key pf.contract.row_tol=1e-9 --key pf.oracle.root_warm=on --key pf.oracle.gpu_lock=<one file for each host> --timeout 2400 --workdir <dir>/run --keep --update-doc <the update document> --update-after 5
```

The grid trees, here the tree of 1,024 devices with cuOpt at the root. The
others change the row and its folder, and the keys of the engine: none for the
rule, or `pf.oracle.engine_exact_min_rows` at 10,000 or 100,000 for an exact
engine, without `PF_E2E_EXPECT_PROOF`:

```bash
PF_E2E_RESUBMIT=same PF_E2E_RESUBMIT_AGAIN=5 PF_UPDATE_ANSWER_WAIT_S=600 PF_E2E_EXPECT_PROOF=proven_under_contract tests/tools/perf/perf_run.sh --manifest tests/fixtures/lfl/MANIFEST.tsv --row f5_n1024_t96_s20262201_wide_coord_k16_lean --instance tests/fixtures/lfl/f5_n1024_t96_s20262201_wide_coord_k16_lean --tsv <dir>/runs.tsv --columns 1 --placement local --engine highs --domain 440 --inforepo-port 12540 --key pf.oracle.engine_gpu=cuopt_pdlp --key pf.oracle.engine_gpu_min_rows=1 --key pf.oracle.point_contract=1e-9 --key pf.contract.row_tol=1e-9 --key pf.oracle.root_warm=on --key pf.oracle.gpu_lock=<one file for each host> --timeout 600 --workdir <dir>/run --keep --update-doc <the update document> --update-after 5
```

This command was run at the tag as it is printed here, with a lock file of its
own, and the script ended with status 0. A read `proven_under_contract`, with
the contract `app1e-9`, and B and C read `proven`, as in the measured runs of
the two trees of 1,024 devices with cuOpt at the root (measured on the release
commit). The harness compares A's word alone with `PF_E2E_EXPECT_PROOF`, and
the words of B and C are not compared. Where A's word is another, the harness
ends the run with `RESULT: FAIL`, and the script writes the row of results and
then ends with status 1.

The integer trees, here d4 with cuOpt's mixed-integer solver at the root. The
row s3 is `f4_d3_c44_plan_p16_n100_int_s3_ub_xp`; CBC at the root drops the two
keys, and SYMPHONY at the leaves is `--engine symphony`. The second submission
is the initial submission again: the script applies the replacements of
`tests/e2e/lfl/updates/x_int_same.update.json`, which holds none, and reads
nothing else of it, so the file serves d4 as it is, although the id that it
carries is s3's (design):

```bash
PF_E2E_RESUBMIT=same PF_UPDATE_ANSWER_WAIT_S=600 PF_E2E_EXPECT_PROOF=proven_under_contract tests/tools/perf/perf_run.sh --manifest tests/fixtures/lfl/MANIFEST.tsv --row f4_d4_c224_plan_p16_n100_int_s1_ub_xp --tsv <dir>/runs.tsv --columns 1 --placement local --engine cbc --domain 440 --inforepo-port 12540 --key pf.oracle.engine_gpu_mip=cuopt --key pf.oracle.gpu_lock=<one file for each host> --timeout 600 --workdir <dir>/run --keep --update-doc <the update document> --update-after 1
```

This command was run at the tag as it is printed here, with a lock file of its
own and a copy of that file that carries d4's id, and the script ended with
status 0. A and B each read `proven_under_contract`, with the contract
`shipped_models`. As above, the harness compares A's word alone with
`PF_E2E_EXPECT_PROOF`.

The runs by pricing rounds, here d4 with `mids`. With `none` the keys are
`pf.oracle.placement=none` and `pf.oracle.mid_warm` at `off` or `on`; the
linear plan-selection tree is the row `f4_d3_c44_choose_n200_s20261901_ib50`
with the update document `tests/e2e/lfl/updates/x_lp_demand.update.json`, and
the grid trees take their rows, their folders, and the revision of a tenth of
their devices:

```bash
PF_E2E_RESUBMIT=same PF_UPDATE_ANSWER_WAIT_S=600 tests/tools/perf/perf_run.sh --manifest tests/fixtures/lfl/MANIFEST.tsv --row f4_d4_c224_plan_p16_n100_int_s1_ub_xp --tsv <dir>/runs.tsv --columns 1 --placement local --engine cbc --domain 440 --inforepo-port 12540 --key pf.oracle.placement=mids --timeout 600 --workdir <dir>/run --keep --update-doc <the update document> --update-after 1
```

The trees of six service levels, here `d6-dwben-cbc-clp` with
`pf.oracle.mid_warm=off`; the other is `d6-dwben-highs-highs`, and the run as
shipped drops the key:

```bash
PF_E2E_SUBMIT_TWICE=1 PF_E2E_SUBMIT_TWICE_DOC=<the definition, read and written again> PF_E2E_SUBMIT_TWICE_ROOT=<its folder> PF_E2E_SUBMIT_TWICE_AFTER_S=1 tests/e2e/run_document.sh --problem tests/fixtures/bhs/d6-dwben-cbc-clp/definition.problem.json --source-root tests/fixtures/bhs/d6-dwben-cbc-clp --domain 440 --inforepo-port 12540 --key pf.oracle.mid_warm=off --timeout 600 --app-grace 660 --workdir <dir>/run --keep
```

**What started the timed runs.** Every timed run measured on the release
commit was started by a copy of `tests/tools/perf/perf_run.sh` that was kept
with the measurements, with the options above. A reader has the script of the
source tree; the copy is not in the tree. At `--placement local`, the script's
default and the placement of every one of those runs, those across two hosts
included, the copy takes the same steps as the tree's script, in this order:

1. It stages the problem in its work folder: a kept copy of the problem, once
   every file that the problem's manifest row lists matches its digest, or
   else the problem made again by the generator from its row, which the
   generator refuses where a digest misses.
2. It derives the document of the run with `gen_perf.py --derive`: the columns
   and the seed of their perturbation, the engine of each leaf, and the
   certification.
3. It writes document B: the derived document with the replacements of the
   update document applied. The client sends B after A's answer.
4. It checks that no service of the product runs on the host.
5. When C is asked for (`PF_E2E_RESUBMIT_AGAIN`), it starts a task beside the
   run that waits for B's answer and then sends B again from one more client.
6. It reads the clock, runs `tests/e2e/run_document.sh`, which stands the
   services up, sends A and B from one client, keeps the services up until the
   task of step 5 is done, and takes them down, and reads the clock again.
7. It checks again that no service runs.
8. It reads the run's records with `tests/tools/perf/collect.py`, judges the
   answer against the reference of the manifest row, and writes one row of
   results.
9. It copies the client's output into the work folder, beside the run's
   records, and removes the work folder unless `--keep` was given or the run
   failed.

The clocks are the host's, read in four places. The harness writes the time at
which it launches the client. The client writes the time of A's answer, the
time at which it starts B, and the time of B's answer. The task of step 5
reads the time before it launches the second client and after that client
exits. The script reads the time before and after the harness, and the
difference is the row's own wall time. [Clocks](#clocks) states which readings
each time on [Measurements](../measurements.md) runs between.

The copy differs from the tree's script in four ways:

- **The source tree.** The copy runs a fixed folder that holds the source tree
  at the release commit; the tree's script runs the tree it sits in.
- **The problem.** The copy stages the measurement's own kept copy of a
  problem whenever there is one, after its own check of every digest that the
  row lists. The tree's script stages a kept copy only when `--instance` names
  it, checked by `tests/tools/perf/check_instance.py`. Without a kept copy,
  both make the problem again from its row.
- **The programs.** The script's own placements on another host are
  `--placement remote`, which puts every leaf on the other host that a
  [deployment profile](../glossary.md#deployment-profile) names, and
  `--placement split`, which alternates the leaves between that host and the
  [conductor](../glossary.md#conductor)'s. Under these two, the copy ends its
  check that no service of the product runs on the other host with a word of
  its own, and the tree's script with `census-done`. With `--placement rlocal`,
  which keeps every leaf on the conductor's host, they start the leaves through
  the conductor's deployment route, and on that route the copy installs each
  program without comparing it with the build's, as the tree's script does. No
  timed run took that route: the runs across two hosts were at `--placement
  local`, and the product's key `pf.hosting.host_map` placed the leaves that
  ran on host B, as the paragraph on two hosts below states.
- **The verdict.** The copy passes a run whose row was read, whose answer
  matches the reference, and whose host was quiet afterward, whatever the
  harness's own exit status, which the row records. The tree's script also
  asks the harness to exit with 0.

The runs that did not send C used a version of the copy without the option for
C.

The runs of [Depth, size, and the engine at the
root](../measurements.md#depth-size-and-the-engine-at-the-root) and [Model
gathering against pricing
rounds](../measurements.md#model-gathering-against-pricing-rounds) were started
by another copy, made from the first and kept with them, inside a watch of the
time allowed. The copy takes the same steps as the first, with three
differences: the harness's wait covers A and B from the one client (the
option `--app-grace` of `tests/e2e/run_document.sh`); C is not sent where B
did not end `optimal`, or where the watch marked the run capped; and its check
of the kept copy's digests runs Python without writing compiled files. The
watch looked at the run every 3 s. Where A's answer carried a word of a limit
and B was sent, it marked the run capped, and once B was in flight it ended
the run by the [campaign](../glossary.md#campaign) stop and the normal teardown. It stopped a run that
outlasted three times its time allowed and 900 s more (design, as the
measurement's record of its tools gives them). The two trees of six service
levels were run through `tests/e2e/run_document.sh` alone, which sent the
definition twice.

**Two hosts.** The same script runs across two hosts with the product's key
`pf.hosting.host_map`, which names a file that states where each service runs,
and the environment variable `PF_E2E_HOST_MAP`, which names a file that states
how the harness reaches the other host. At `--placement local` the harness
reads both files, and starts the services that the first places on the other
host there, from that host's own build. The timed runs across two hosts that
were measured on the release commit were made this way, as the harness's
records of those runs give: the key placed the leaves that ran on host B.
`<place file>` and `<reach file>` are your copies of the source tree's
examples, `tests/e2e/examples/two_hosts/host_map.place` and `host_map.reach`,
with your hosts' addresses and folders. Without `--inforepo-port` the form of
discovery is RTPS, and its unicast peers are written from the map's placement.
For the problem of 256 devices:

```bash
PF_E2E_HOST_MAP=<reach file> PF_E2E_RESUBMIT=same PF_E2E_RESUBMIT_AGAIN=5 PF_UPDATE_ANSWER_WAIT_S=3600 PF_E2E_EXPECT_PROOF=proven_under_contract tests/tools/perf/perf_run.sh --manifest tests/fixtures/lfl/MANIFEST.tsv --row f5_n256_t96_s20262201_wide_root_k4_lean --instance tests/fixtures/lfl/f5_n256_t96_s20262201_wide_root_k4_lean --tsv <dir>/runs.tsv --columns 1 --placement local --engine highs --domain 440 --key pf.hosting.host_map=<place file> --key pf.oracle.engine_gpu=cuopt_pdlp --key pf.oracle.point_contract=1e-9 --timeout 3600 --workdir <dir>/run --keep --update-doc <the update document> --update-after 5
```

This form was not run again at the tag.

## Repeating a measurement

The runs that hold an answer, rather than time it, are the [lanes](../glossary.md#lane) of [Reference
answers](../quality/tests/lanes.md#reference-answers); [Running the
tests](../getting-started/tests.md) shows how to run one. For this family the
source tree holds the generators (`tests/tools/perf/gen_perf.py` and
`tests/tools/perf/gen_f5.py`), the writer of a revision
(`tests/tools/perf/gen_revision.py`), the script that sends A, B, and C and
reads the clocks (`tests/tools/perf/perf_run.sh`), and the problems of 256 and
1,024 devices under `tests/fixtures/lfl/`. The inputs and the settings of the
runs at 4,096 and 8,192 devices, of the deeper trees, and of the grid trees of
64 devices are not in the tree. The plan-selection problems are made from the
fixtures' manifest, as the lanes make them, and the trees of six service
levels are configurations of the ladder in the tree.
The calibration files that make those problems again, and the digests of their
files, are a download offered with the release ([Making the large problems
again](problems.md#making-the-large-problems-again)).

To compare times, match the build ([The release build](#the-release-build)), the
problem, the revisions, the placement of the services, the form of discovery,
and the engines' settings, and keep the services running through A, B, and C.
Record the proof and the contract with each time, so that the guarantees are
compared with the speed.

**What the generator gives again.** With the cache of the measurements'
calibrations, which is not in the source tree and whose files the download
holds, the generator at the tag gave every file of the five
problems again and solved nothing: 382 files at 256 devices, 433 at 1,024
devices, 433 and 479 in the two problems of 4,096 devices, and 817 at 8,192
devices, each with its `manifest_row.tsv`. Each file matched the digest that
the measurements recorded (measured on the tag, one run). The four grid problems of
[Depth, size, and the engine at the
root](../measurements.md#depth-size-and-the-engine-at-the-root) that the source
tree does not hold were made
again at the tag too, byte for byte ([Making the large problems
again](problems.md#making-the-large-problems-again)). The problems that the
tree keeps at 256 and 1,024 devices are those files: they are the instances
that were measured.

Without the cache, as a reader runs it from the source tree, the generator
calibrates again, and its bisection ends at slightly other capacities. Every
other file it writes, each model with its notice among them, is the same. At
the tag (measured on the tag, one run):

| the problem | files | files that differ | what differs |
|---|---|---|---|
| 256 devices | 383 | 4 | the system's capacity (`r_cap.data` and its copy `mono_cap.data`): 35 of its 96 slots higher, by 0.197% to 0.232% and at most 0.1266 kWh, and its total by 0.0546%; the definition's line of calibration; `manifest_row.tsv` |
| 1,024 devices | 434 | 21 | the system's capacity, all 96 slots lower, by 0.032% to 0.053% and at most 0.141 kWh, and its total by 0.0365%; the 16 coordinators' transformer capacities (`m_ncap.data` and their copy `mono_ncap.data`), 131 to 148 of each file's 384 values, by at most 0.00274 kWh, and each file's total higher by at most 0.0104%; the definition's line of calibration; `manifest_row.tsv` |

The generator then refuses its own output, since the digests miss. The files
to run are the tree's, with `--instance`. For the problems of 4,096 and 8,192
devices and the deeper tree, a reader has the generator's arguments (the
commands above), the seed 20262201, and the download, which holds the
calibration files and the digests of every file of those problems, but not the
files themselves. Given the download's calibration files, the generator makes
each again and solves nothing, and every file can be compared with its digest
([Making the large problems
again](problems.md#making-the-large-problems-again)). Made without them, each
would be calibrated again by HiGHS solves of the whole problem, and could end
at other capacities, as the two smaller ones do.

## The one-file compile

[Compiling in pieces](../guide/compilation.md#compiling-in-pieces) sets the
nodes' compile of the problem of 4,096 devices beside a compile of the same
problem written as one file (measured on an earlier build, one run):

- **The file** is the problem's twin, `Pf_<problem>_mono.zpl`, which the
  generator writes beside the problem's models ([The commands](#the-commands)):
  the whole problem as one Zimpl model, which reads the problem's data files.
- **The command** ran in the problem's folder, with Zimpl 3.8.0, the version
  that [Installation](../getting-started/installation.md) builds:

```bash
zimpl -t mps -n cf -o <dir>/mono Pf_<problem>_mono.zpl
```

- **The host** was host A. The compile took 12,349 s on one processor core,
  with other work on the host beside it, and a peak resident memory of 0.96 GiB.
- **What it wrote** is a model in the MPS format of 266,964 rows, 558,640
  columns, and 1,770,985 nonzeros, the root's gathered model in its sizes and
  in its optimum.

## The direct solve

[The GPU in the
solution](../gpu.md#against-solving-the-whole-problem-directly) sets the
decomposition's times beside a direct solve of the same two problems, each as
one linear program (measured on an earlier build):

- **The model** is the root's own gathered model of the initial submission,
  which holds the whole problem: 266,964 rows, 558,640 columns, and 1,770,985
  nonzeros at 4,096 devices, and 533,638, 1,118,689, and 3,544,092 at 8,192.
- **Its source** is the product's root: in runs that were not timed, under the
  key `pf.oracle.dump_dir`, the root wrote the model it had gathered and
  assembled as a file in the Mathematical Programming System (MPS) format,
  with a JSON file beside it. Assembling the model is not counted in the time.
- **The solve**: a standalone tool read the MPS file with HiGHS's reader and
  solved it with `highspy` 1.15.1 with its default options, a serial dual
  simplex, outside the framework, three runs at each size: 257.93 s (spread
  0.44) at 4,096 devices and 1,385.12 s (spread 10.81) at 8,192, the median of
  three.
- **What the source tree holds of it** is the key `pf.oracle.dump_dir`, under
  which the root writes its gathered model once a process. The standalone tool
  and the models it solved are not in the tree.
