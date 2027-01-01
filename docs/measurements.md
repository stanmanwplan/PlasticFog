# Measurements

This page provides the measured performance results for PlasticFog. Most of
the runs solve one family of generated problems, consisting of an electricity
distribution grid of 64 to 8,192 devices, on trees of three, four, or five
[service levels](glossary.md#service-level). The others solve small problems
with linear and integer models. Each run sends an initial submission, and most
then send a second: a [revision](glossary.md#revision), or the same submission
again.

Every run on this page is a nested solve: a [master](glossary.md#master) that
its parent prices runs a solve of its own, and prices its own children in
turn, at every service level of its tree.

In most of the runs, PlasticFog uses the [model
gathering](model-gathering/index.md) method: the [root](glossary.md#root)
gathers the models of the masters below it and solves them as one model, with
NVIDIA cuOpt on a GPU or with one of the exact engines HiGHS, CLP, or CBC on a
CPU. It then prices its children at that solve's prices, and each master below
it solves its own model and confirms the root's solution. In the other runs,
masters solve by [rounds](glossary.md#round), with no gathered model above
them. Among them, two test trees at a depth of six service levels were solved
by rounds alone, and both finished with a proof.

Model gathering at the root requires one node that can gather and solve the
whole problem. At a larger scale, that is not always possible or desired, and
PlasticFog is designed for that case: masters lower in the tree gather, and
the masters above them solve by nested pricing rounds. In this pre-release,
runs of that kind finished with a proof on four of the seven trees measured,
and on the two larger of them, model gathering was far faster ([Model
gathering against pricing rounds](#model-gathering-against-pricing-rounds)).
How nested pricing rounds perform at a scale that requires them is open.
Further testing with larger infrastructure will determine this.

The page provides the following data:

- [Time to answer](#time-to-answer): the time to answer an initial submission
  and a revision, by the engine at the root, at 4,096 and 8,192 devices.
- [What the solvers proved](#what-the-solvers-proved): what each answer
  proved.
- [Where the time went](#where-the-time-went): the parts of the time of an
  initial submission and of a revision.
- [When a warm start fails](#when-a-warm-start-fails): what happens when the
  GPU's starting point for a revision is refused.
- [Tree depth and discovery](#tree-depth-and-discovery): what a deeper tree
  costs, and what each form of network [discovery](glossary.md#discovery)
  costs.
- [Depth, size, and the engine at the
  root](#depth-size-and-the-engine-at-the-root): the times on trees of three
  to five service levels, from 64 to 4,096 devices, by the engine at the root,
  and on two integer trees.
- [Model gathering against pricing
  rounds](#model-gathering-against-pricing-rounds): how model gathering
  compares with pricing rounds on the smaller trees, and how pricing rounds
  fare on a second submission, in later rounds, and with columns retained from
  earlier solves.

[Test setup](#test-setup) describes the problems, the submissions of a run,
and the hosts.

## Main results

These are the main results, all measured on the release commit:

- **The time to a first answer.** At 8,192 devices on two hosts, the initial
  submission required 547.93 s with cuOpt at the root, a median of three runs,
  and 1,952.39 s with HiGHS at the root, one run: 3.563 times as long.
- **The time to answer a revision.** At 4,096 devices on one host with cuOpt
  at the root, the median time fell from 313.80 s for the initial submission
  to 22.90 s for a revision that changed the demand of a tenth of the devices
  (the energy that they need). Most of the difference is compilation, which
  the revision did not need. In an initial submission, every node first
  compiles its own model from its [Zimpl](guide/zimpl.md) source into
  Mathematical Programming System (MPS) format. (See [Where the time
  went](#where-the-time-went).)
- **Deeper trees.** On trees of three, four, and five service levels from 64
  to 4,096 devices, every run with model gathering ended `optimal` with a
  proof. (See [Depth, size, and the engine at the
  root](#depth-size-and-the-engine-at-the-root).)
- **Model gathering against pricing rounds.** Model gathering answered 22
  times faster than pricing rounds above the lowest masters on a grid tree of
  256 devices (6.86 s, against 151.76 s in one run), and 230 times faster on
  an integer tree of four service levels (0.92 s against 212.05 s). On the
  grid trees of 64 devices, only model gathering answered. (See [Model
  gathering against pricing rounds](#model-gathering-against-pricing-rounds).)

For scale, [The GPU in the
solution](gpu.md#against-solving-the-whole-problem-directly) gives the problems
of 4,096 and 8,192 devices solved directly, each as one linear program: 257.93
s at 4,096 devices and 1,385.12 s at 8,192, a median of three runs each
(measured on an earlier build). Those two times are of HiGHS outside
PlasticFog, and neither compiling nor assembling the model is counted in them.
Written as one file, the model of 4,096 devices took Zimpl 12,349 s to compile
(measured on an earlier build, one run). The nodes compiled the same model in
pieces in 283.35 s (measured on the release commit, the median of three runs).
(See [Compiling in pieces](guide/compilation.md#compiling-in-pieces).) Each
time of the main results runs from the sending of a submission to its answer at
the client, so it includes the work around the engine, and an initial
submission's time includes the compilation.

[The GPU in the solution](gpu.md) assesses these measurements in order to
determine where a GPU pays, where it does not, and what is open.
[Re-optimization](guide/re-optimization.md) states what each kind of revision
costs, and [Compilation](guide/compilation.md) describes what an initial
submission costs and where its time goes.

## What the labels mean

Every measured number on this page carries one of two labels:

- **Measured on the release commit.** The number comes from a run of
  PlasticFog built from the release commit, the commit whose product code this
  pre-release ships. The runs used [the release build](measurements/method.md#the-release-build), not the debug builds
  that the installation page makes.
- **Measured on an earlier build.** The number comes from a run of an earlier
  version of PlasticFog. It is given only where that quantity was not measured
  again on the release commit.

A setting of the runs, such as a tolerance or the structure of a tree, is
labeled "design": it was chosen, not measured.

Each section of measurements states its label at its start. That label applies
to every number of the section, unless a sentence states another label.

The section [The release commit and the tag](#the-release-commit-and-the-tag)
provides the id of the release commit, and lists how the files of the tag
differ from it. The section [Labels on other pages](#labels-on-other-pages)
explains two more labels that other pages use, and the other uses of the label
"design".

## How the times are stated

- A time runs from the sending of a submission to its answer at the client,
  unless the sentence names another clock. The time of C, which a second client
  sends, runs from that client's start to its exit. (See
  [Clocks](measurements/method.md#clocks).)
- A time with a range is the median of three runs, with the least and the most
  in brackets. A time of one run states so.
- Every time with HiGHS at the root at 4,096 or 8,192 devices on the release
  commit is one run.

## Test setup

[The measured problems](measurements/problems.md) describes the problems'
model, source, data, and sizes. [How the measurements were
made](measurements/method.md) describes what a run does, the engines'
settings, the clocks, and the commands. How to check a result or repeat a
measurement is in [Repeating a
measurement](measurements/method.md#repeating-a-measurement).

### Models

Most of the runs solve problems of one family: a distribution grid of
batteries, vehicle chargers, and flexible loads under transformers, feeders,
and substations, over 96 quarter-hour slots, as a linear program (design).
Every node above the devices has a capacity in each slot on the load below it.
The system buys energy at each slot's price, and pays a charge on its highest
load of the day. The model schedules every device so that each node stays
within its capacity and the system's cost is least.

The trees of this family have three service levels: a root, masters below the
root, and [leaves](glossary.md#leaf). The deeper trees have four service
levels, or five at 64 devices. The largest runs use two trees of three service
levels, at 4,096 and 8,192 devices (design; the size of the root's [gathered
model](glossary.md#the-gathered-model) was measured on the release commit, in
the root's record of the initial submission):

| tree | root | masters below the root | leaves | devices per leaf | services that solve | the root's gathered model, rows by columns |
|---|---|---|---|---|---|---|
| 4,096 devices | 1 | 16 | 64 | 64 | 81 | 266,964 by 558,640 |
| 8,192 devices | 1 | 32 | 64 | 128 | 97 | 533,638 by 1,118,689 |

The other problems are small plan-selection problems of the test suite, one
linear and two integer. The linear tree and the three-level integer tree each
have a root, 4 masters, and 16 leaves. The four-level integer tree has a root,
2 masters, 4 masters, and 16 leaves. In each integer tree, 16 leaves each
choose one of 16 plans. The integer trees are the rows s3 and d4 of [the
plan-selection family](measurements/problems.md#the-plan-selection-family).
Two more trees, of six service levels, are test trees of [the configuration
ladder](quality/tests/index.md#the-configuration-ladder).

[The measured problems](measurements/problems.md) describes the trees of both
families and their sizes.

### Initial submissions and revisions

The timed runs of the grid family send up to three submissions in turn to one
running [constellation](glossary.md#constellation), the services that hold the
problem's models. This page names them A, B, and C:

| submission | what the client sends | what PlasticFog does |
|---|---|---|
| A, the initial submission | the whole definition, to a constellation that has just started | distributes and compiles the models, then solves |
| B, a [revision](glossary.md#revision) | the whole definition again, with the demand of a tenth of the devices changed | each node whose model the change touches writes the changed numbers into the model it holds, and nothing is compiled again |
| C, B sent again | B's definition, whole | it moves nothing, so the root [carries](glossary.md#revision) its last answer and runs no engine; each master below the root solves its own model again |

B was sent as the whole revised definition, submitted again at the next
revision number by the client that sent A. No timed run sent a [spot
update](glossary.md#spot-update) with `pf_App --update`. C is B's definition
sent again, whole, by a second client at B's revision number (measured on the
release commit, in the retained records of the eight runs of [Time to
answer](#time-to-answer)). [Re-optimization](guide/re-optimization.md) states
what a spot update does.

The runs of the plan-selection problems send an initial submission and then a
second, which the section of each run describes.

### Hosts and discovery

The runs were made on one host, or across two hosts on one wired network. Host
A has an AMD Ryzen 7 9800X3D processor and an NVIDIA GeForce RTX 5090. It runs
the root in every run, and a GPU at the root is always host A's. Host B has an
NVIDIA RTX 5070 Laptop GPU, and runs leaves in the runs across two hosts. Each
host runs Ubuntu 24.04 on Windows 11, in the Windows Subsystem for Linux
(WSL2). (See [Hosts and
placement](measurements/method.md#hosts-and-placement).)

The services of a run find one another by one of two forms of
[discovery](glossary.md#discovery): the repository form, in which one extra
process introduces the services to each other, or Real-Time Publish-Subscribe
(RTPS), in which the services find each other themselves. (See
[Discovery](measurements/method.md#discovery).)

## Time to answer

This section provides the time to answer an initial submission and a revision,
by the engine at the root, on the two trees of three service levels, at 4,096
and 8,192 devices.

The numbers of this section were measured on the release commit. The tree of
4,096 devices ran on one host under the repository form of discovery, and the
tree of 8,192 devices ran across two hosts under RTPS with unicast peers. Each
cuOpt time is the median of three runs, and each HiGHS time is one run. The
table has a time for C with each engine at the root.

| devices | hosts and discovery | the engine at the root | A (initial submission), s | B (revision), s | C (B sent again), s |
|---|---|---|---|---|---|
| 4,096 | one host, repository | cuOpt | 313.80 (313.17 to 318.58) | 22.90 (22.71 to 23.40) | 13.05 (12.54 to 13.85) |
| 4,096 | one host, repository | HiGHS, one run | 539.33 | 45.88 | 15.60 |
| 8,192 | two hosts, RTPS with unicast peers | cuOpt | 547.93 (544.51 to 548.55) | 71.40 (71.36 to 71.79) | 27.63 (26.96 to 27.74) |
| 8,192 | two hosts, RTPS with unicast peers | HiGHS, one run | 1,952.39 | 227.98 | 29.58 |

- **The GPU at the root answers faster, and the more so the larger the tree.**
  On the initial submission, HiGHS's one run took 1.719 times cuOpt's median
  at 4,096 devices, and 3.563 times at 8,192. Between the two trees, the
  model's size, the count of hosts, and the form of discovery all change.
- **A revision costs a small part of the initial submission.** B compiles
  nothing, and in C the root runs no engine. (See [Where the time
  went](#where-the-time-went).)

## What the solvers proved

This section states what each answer of the runs of [Time to
answer](#time-to-answer) proved, and how closely the objectives agree.

The numbers of this section were measured on the release commit.

- **Every answer carries a proof.** Every answer with cuOpt at the root reads
  `optimal` / `proven_under_contract`, with the
  [contract](glossary.md#the-contract) `app1e-9`, and every answer with HiGHS
  at the root reads `optimal` / `proven`. cuOpt at the root runs under the
  application contract, `pf.oracle.point_contract` with `pf.contract.row_tol`,
  both at 1e-9 (design). [Reading an
  answer](guide/reading-an-answer.md#the-proof-word) states what each word
  promises.
- **The objectives agree.** Each of the 53 answers with a proof in these runs,
  in the runs of [Tree depth and discovery](#tree-depth-and-discovery), in one
  run at 8,192 devices with the GPU engine started cold, and in the two runs
  that wrote the models of the direct solve, was compared with an exact solve
  of its own submission. The largest relative difference of objective was
  1.769e-10, with cuOpt at the root. With HiGHS at the root there was none.
- **With cuOpt at the root, every answer closed at [round
  zero](glossary.md#round-zero).** In each of these runs, the root solves its
  [gathered model](model-gathering/index.md), prices its children at that
  solve's prices, and has them confirm its point. With HiGHS at the root, each
  answer took one pricing round. (See [What a run
  does](measurements/method.md#what-a-run-does).)

## Where the time went

This section shows where the time of A and of B went, part by part, at 4,096
devices on one host with cuOpt at the root.

The numbers of this section were measured on the release commit. The table is
of one run, the median run of the three of [Time to answer](#time-to-answer):
both medians, A's and B's, come from that run. Each part is the difference of
two clock readings in that run's own records, or a duration that a record
states, so the parts add up to the whole.

| part | A, s | B, s |
|---|---|---|
| from the client's start to the root's start | 3.794 | 1.237 |
| every service takes its [module](glossary.md#module): in A every model is compiled, in B the change is written into the models held | 283.352 | 0.674 |
| the root asks the 16 masters below it for their models, and each ships its own | 1.415 | 1.285 |
| the root assembles its model, and in B compares it with the one that it retained | 0.353 | 0.249 |
| the root's solve | 15.958, from nothing | 10.502, from its last answer's point |
| after the solve, before the pricing | 0.727 | 0.770 |
| the pricing of all 16 children once, at the solve's prices | 6.506 | 6.575 |
| the confirmation by the children | 1.402 | 1.322 |
| the rest, up to the answer at the client | 0.293 | 0.284 |
| the whole | 313.800 | 22.898 |

- **Most of an initial submission is compilation.** Compiling is about nine
  tenths of the initial submission's time: 283.352 s of 313.800 s in this run.
  Over the initial submissions with cuOpt at the root, 14 at 4,096 devices and
  9 at 8,192, its share was 0.902 and 0.886, by the records of each run's
  phases. That cost is the same whichever engine solves the root. (See
  [Compilation](guide/compilation.md#what-the-initial-submission-costs).)
- **A revision that moves only costs, bounds, or right-hand sides compiles
  nothing.** In that run, B wrote its change into the models held in 0.674 s,
  where A compiled every model in 283.352 s. For B, 13 of the 81 services
  wrote the change into the models that they held, and the other 68 left
  theirs unchanged, by each service's record of the revision.
- **The root still gathers every model below it.** It gathered 59,774,618
  bytes in A and 59,779,786 in B. The pricing and the confirmation took about
  the same time in both.

## When a warm start fails

The root starts its solve of a revision from the point of its last answer, a
warm start, and the point that it reaches must still pass the contract's
check.

The numbers of this section were measured on the release commit, unless a
sentence states an earlier build. The runs on the release commit were at 8,192
devices.

- **After A, the warm start of B was refused every time.** The point that
  cuOpt reached for B from the last answer's point did not pass the contract's
  check in any of the 5 submissions of B made after A. The root solved again
  from cold and admitted that point. (See [The GPU in the
  solution](gpu.md#the-contract-did-its-job).)
- **A refused warm start costs a second solve.** In the median run of B, the
  check refused the warm point after 22.57 s, and the root's solve took 45.61
  s in all, against 34.51 s for A in that run.
- **The GPU's point is not admitted every time.** Over the revisions that the
  nodes wrote into their models with no compile, the warm point was admitted in
  5 of the 10 submissions of [consistent
  documents](glossary.md#consistent-document) and refused in 5, and each
  refused point was solved again from cold. (See
  [Re-optimization](guide/re-optimization.md#what-the-root-keeps-from-one-solve-to-the-next).)
- **Two results of an earlier build stand beside these counts.** Of thirteen
  GPU solves of the root's model, one ran to its time limit while the other
  twelve converged; it was neither reproduced nor explained, and the exact
  engine answered in its place (measured on an earlier build). Asked for a
  tolerance of 1e-10 in place of 1e-9, the GPU engine converged on the initial
  submission at 8,192 devices and not at 4,096 (measured on an earlier build).

## Tree depth and discovery

This section shows what a fourth service level costs on an initial submission
at 4,096 devices, under each form of discovery.

The numbers of this section were measured on the release commit, on one host.
Under RTPS on one host, the services found each other by multicast. The
three-level runs of this table are separate from those of [Time to
answer](#time-to-answer): each sent A and then B, and no C. The four-level
runs are separate from those of [Four service levels at 4,096
devices](#four-service-levels-at-4096-devices). The table shows the times of
the initial submissions. Each cuOpt time is the median of three runs, and each
HiGHS time is one run.

| the engine at the root | discovery | three service levels, s | four service levels, s | four over three |
|---|---|---|---|---|
| cuOpt | repository | 311.26 (309.12 to 312.84) | 374.56 (373.75 to 375.66) | 1.203 |
| cuOpt | RTPS | 334.00 (327.60 to 339.08) | 399.57 (399.39 to 400.90) | 1.196 |
| HiGHS, one run | repository | 536.66 | 663.31 | 1.236 |
| HiGHS, one run | RTPS | 563.39 | 696.17 | 1.236 |

- **A deeper tree takes longer on an initial submission.** With a fourth
  service level, the initial submission took 1.203 and 1.196 times as long
  with cuOpt at the root, under the repository form and under RTPS, and 1.236
  times as long with HiGHS under each form, its one run over its one run.
- **On one host, each time under RTPS was longer than the same time under the
  repository form.**

## Depth, size, and the engine at the root

This section provides the times of A, B, and C on trees of three to five
service levels, from 64 to 4,096 devices, by the engine at the root, and the
times on two integer trees.

The numbers of this section were measured on the release commit, on one host,
under the repository form of discovery. Each time is the median of three runs,
unless the row states one run. The first table gives the least and the most in
brackets, and the other two give the median alone.

### Four service levels at 4,096 devices

These runs solve the tree of 4,096 devices at four service levels. They are
separate from the four-level runs of [Tree depth and
discovery](#tree-depth-and-discovery).

| the engine at the root | A (initial submission), s | B (revision), s | C (B sent again), s |
|---|---|---|---|
| cuOpt | 375.32 (373.07 to 378.03) | 71.68 (71.61 to 72.97) | 64.01 (63.72 to 64.23) |
| HiGHS, one run | 658.66 | 114.00 | 103.62 |

- **The root's solve is where the GPU pays.** In A, the root's solve of its
  gathered model of 267,348 rows took 16.87 s with cuOpt (16.63 to 17.09) and
  253.36 s with HiGHS. (See [The GPU in the
  solution](gpu.md#where-the-gpu-pays-the-roots-solve).)
- **A revision takes about a sixth to a fifth of the initial submission's
  time.** That is more than at three service levels, where B and C took 22.90
  s and 13.05 s with cuOpt at the root ([Time to answer](#time-to-answer)).
- **The masters below the root account for the difference.** At four levels,
  each of the four masters under the root has a gathered model of 64,473 to
  70,585 rows. In this pre-release, every submission is a new start for a
  master below the root. In B and in C, each of the four therefore solves its
  model again with HiGHS, from nothing, when the root prices it. With cuOpt at
  the root, the slowest of those solves takes 40 s. With HiGHS at the root,
  each of the four solves twice, and the slowest takes 75 s in all. At three
  levels, each of the 16 masters solves a smaller model in 2.3 to 5.5 s. (See
  the section [Revisions and spot
  updates](model-gathering/index.md#revisions-and-spot-updates).)

### Three to five service levels on smaller trees

These runs solve the grid trees of 64, 256, and 1,024 devices. Where a row
states "by default", PlasticFog chose the root's engine by the size of the
root's model: CLP below 50,000 rows, and HiGHS from there. In the other rows,
a key set the engine: `pf.oracle.engine_exact_min_rows` for CLP or HiGHS, and
`pf.oracle.engine_gpu` with `pf.oracle.engine_gpu_min_rows` for cuOpt.

| devices | service levels | the engine at the root | A (initial submission), s | B (revision), s | C (B sent again), s |
|---|---|---|---|---|---|
| 64 | 3 | CLP, by default | 6.42 | 0.83 | 2.26 |
| 64 | 4 | CLP, by default | 8.27 | 1.20 | 2.69 |
| 64 | 5 | CLP, by default | 9.41 | 2.22 | 4.49 |
| 256 | 3 | CLP, by default | 6.86 | 1.17 | 2.21 |
| 256 | 3 | HiGHS | 6.31 | 1.08 | 3.25 |
| 256 | 3 | cuOpt | 15.52 | 2.24 | 3.65 |
| 1,024 | 3 | HiGHS, by default | 32.16 | 4.18 | 4.92 |
| 1,024 | 3 | CLP | 42.75 | 5.83 | 3.12 |
| 1,024 | 3 | cuOpt | 41.68 | 12.86 | 4.16 |
| 1,024 | 4 | HiGHS, by default | 36.90 | 8.24 | 9.47 |
| 1,024 | 4 | CLP | 55.61 | 10.32 | 9.17 |
| 1,024 | 4 | cuOpt | 52.70 | 16.07 | 7.97 |

- **Every run ended `optimal` with a proof,** at three, four, and five service
  levels.
- **A revision (B) took between an eighth and a third of the initial
  submission's time.**
- **At 1,024 devices, HiGHS at the root was the fastest in A and in B.** At
  256 devices, CLP and HiGHS were alike. There the root's model has fewer than
  20,000 rows, and the root checks its first solve by HiGHS or by cuOpt
  against a CLP solve of the same model. That solve takes 2.2 s and is part of
  A.
- **At these sizes, cuOpt at the root was slower than HiGHS in A and in B.**
  Its advantage appears at 4,096 devices and above ([Time to
  answer](#time-to-answer)). For three of its nine times in the table, cuOpt's
  point did not pass the contract's check at 1e-9 in any of the three runs: A
  at 256 devices, and B on both trees of 1,024 devices. The exact engine then
  answered, the answer reads `proven`, and the time includes the refused
  solves.
- **C includes the start of a second client,** about 0.5 to 3.1 s on these
  trees. C can therefore exceed B, although the root runs no engine in C.

### Integer trees: CBC, cuOpt, and SYMPHONY

These runs solve the two integer trees of [Models](#models): the row s3, of
three service levels, and the row d4, of four. In each run, the initial
submission was sent a second time.

| service levels | the engine for the root's integer model | initial submission, s | sent again, s | pricing rounds at the root |
|---|---|---|---|---|
| 3 | CBC | 0.71 | 0.40 | 0 |
| 3 | cuOpt | 2.98 | 1.59 | 18 |
| 4 | CBC | 0.92 | 0.53 | 0 |
| 4 | cuOpt | 32.41 | 29.99 | 64 |

- **With CBC, the root certifies its gathered integer model before any pricing
  round,** and the solve ends there.
- **cuOpt returns a solution and no bound, so pricing rounds follow.** The key
  is `pf.oracle.engine_gpu_mip=cuopt`. (See [cuOpt at an integer
  root](gpu.md#cuopt-at-an-integer-root).)
- **Every run ended `optimal` / `proven_under_contract`, with the contract
  `shipped_models`.** The proof rests on the models that the masters below the
  root shipped. (See [At an integer
  node](model-gathering/index.md#at-an-integer-node).)
- **With the exact engine SYMPHONY in place of CBC at the leaves,** the
  three-level tree took 0.69 s and 0.42 s.

## Model gathering against pricing rounds

PlasticFog can also solve a tree by pricing rounds, as column generation does.
The key `pf.oracle.placement` selects where. (See [Which masters use model
gathering](model-gathering/index.md#which-masters-use-model-gathering).) With
`all`, the default, every master gathers. With `mids`, the root and every
master that has a master among its children price by rounds, and the other
masters gather. With `none`, no master gathers.

The numbers of this section were measured on the release commit, on one host.
Each time is that of the initial submission, the median of three runs unless
the cell states one run, and each count of rounds is the root's. Each
submission was allowed 600 s. A root that has not finished ends its search
before that time is up, and answers with what it has. [Models](#models)
describes the plan-selection trees.

A time with no remark belongs to runs that ended `optimal` with a proof. On the
two integer trees, the answers under `all` and `mids` read
`proven_under_contract`, with the contract `shipped_models`, and the answers
under `none` read `proven`. Every other answer with a proof in this table reads
`proven`. In the last column, each master starts its solves as it does by
default: from retained columns on the integer trees, and without them on the
others ([Columns retained from earlier
solves](#columns-retained-from-earlier-solves)).

| tree | model gathering at every master (`all`, the default) | pricing rounds above the lowest masters (`mids`) | pricing rounds at every master (`none`) |
|---|---|---|---|
| linear plan selection, 3 service levels | 0.60 s | 0.53 s, 8 rounds | 0.68 s, 8 rounds |
| integer plan selection, 3 service levels | 0.71 s | 2.35 s, 28 rounds | 2.70 s, 37 rounds |
| integer plan selection, 4 service levels | 0.92 s | 212.05 s, 78 rounds | 259.81 s, 25 rounds: `feasible` / `unproven`, a solution of the optimal value, and no proof |
| grid, 256 devices, 3 service levels | 6.86 s | 151.76 s, 287 rounds (one run) | not run |
| grid, 64 devices, 3 service levels | 6.42 s | `unknown` after 70.05 s (one run) | no solution in the time allowed: 450.72 s (one run) |
| grid, 64 devices, 4 service levels | 8.27 s | `error` after 10.15 s (one run) | no solution in the time allowed: 422.79 s (one run) |
| grid, 64 devices, 5 service levels | 9.41 s | `error` after 9.46 s (one run) | `error` after 362.19 s (one run) |

- **On the larger trees, model gathering is faster than `mids` by a wide
  margin:** 22 times at 256 devices, and 230 times on the four-level integer
  tree. On the two smallest trees, each of the three settings answered within
  three seconds.
- **The leaves' work shows the difference.** On the four-level integer tree,
  in one run of each, the leaves answered 64 pricing requests under model
  gathering, 73,872 with `mids`, and 229,364 with `none`.
- **On the grid trees of 64 devices, only model gathering answered.** With
  `none`, the three-level and four-level runs used the time allowed and ended
  with a bound and no solution, and the five-level run ended `error`. With
  `mids`, the three-level run ended `unknown` with a valid bound, and the
  deeper runs ended `error` in their first round.

### A second submission by pricing rounds

The second submission is a revision on the linear tree (the root's demand) and
on the grid tree (the demand of a tenth of the devices). On the integer trees,
it is the initial submission sent again. It compiles nothing.

| tree | setting | initial submission, s | second submission, s |
|---|---|---|---|
| linear plan selection, 3 service levels | `mids` | 0.53 | 0.32 |
| linear plan selection, 3 service levels | `none` | 0.68 | 0.54 |
| integer plan selection, 3 service levels | `mids` | 2.35 | 2.11 |
| integer plan selection, 3 service levels | `none` | 2.70 | 1.98 |
| integer plan selection, 4 service levels | `mids` | 212.05 | 213.57 |
| integer plan selection, 4 service levels | `none` | 259.81, no proof | 253.20 |
| grid, 256 devices, 3 service levels | `mids` | 151.76, one run | 149.06, one run |

- **By pricing rounds, a second submission runs the rounds again.** In this
  pre-release, no master retains its columns when a new submission arrives.
- **Under model gathering, the same second submissions took less time:** 0.17
  s on the linear tree, 0.40 s and 0.53 s on the integer trees, and 1.17 s on
  the grid tree.

### First and later rounds within one solve

A master below the root is priced once in each round of its parent, and each
time it runs a solve of its own. Four examples compare the first of those
solves, or the root's first round, with the later ones.

- **A master that prices by rounds.** On the three-level integer tree with
  `none` and no retained columns, the median of the four masters' first solves
  was 48 pricing rounds, and the median of their later solves was 5 (one run).
- **The root.** On the four-level integer tree with `none`, the root's first
  round took 51 s (one run). Its later rounds took a median of 4.6 s without
  retained columns, in the same run, and 2.2 s with them, the median of three
  runs.
- **A master that gathers.** At 256 devices with `mids`, the median of the 16
  masters' first solves of their gathered models was 1,114 simplex iterations.
  Each later solve starts from the one before, and the median was 167 (one
  run).
- **A tree that reached no solution.** On the grid tree of 64 devices at three
  levels, which reached no solution with `none`, the later solves were not
  shorter than the first: a median of 66.5 pricing rounds at first, and 100
  later, with single solves of more than 2,400 rounds (one run).

### Columns retained from earlier solves

A master can start each new solve of its own from the columns that its
children returned earlier in the same submission (`pf.oracle.mid_warm`). By
default it does so where its subtree has an integer column.

- **Two six-level test trees** of [the configuration
  ladder](quality/tests/index.md#the-configuration-ladder), which mix
  price-directed and resource-directed masters and gather no model: 0.25 s and
  0.26 s with retained columns, and 0.45 s each without, each the median of
  three runs. Their deepest master ran 26 and 20 rounds in place of 110 and 83.
- **The three-level integer tree with `none`:** 2.70 s with retained columns,
  and 3.05 s without.
- **The four-level integer tree with `none`:** 259.81 s with retained columns.
  That answer reads `feasible` / `unproven`: at the root's last round, one
  master below it had ended a solve of its own at its budget, so the root
  withheld the proof and stated the bound that holds, 1.2e-5 below the
  solution's value, relative. Without retained columns, the run used the time
  allowed and ended `time_limit` / `unproven` at 419.34 s (one run). Each ended
  with a solution of the optimal value. With retained columns, the same
  submission sent again ended `optimal` / `proven` in 253.20 s.

## Scope of the measurements

Measured on an earlier build, [The GPU in the
solution](gpu.md#b-measured-on-earlier-builds) gives the whole problem solved
directly, as one linear program, and the tree of 4,096 devices on one host and
across two. The tree of 1,024 devices, where the exact engine at the root is
faster, is measured on the release commit under [Depth, size, and the engine
at the root](#depth-size-and-the-engine-at-the-root).

What was not measured: a tree of more than 8,192 devices, more than two hosts,
a GPU at the root on host B, pricing rounds at every master on a grid tree of
256 devices or more on the release commit, and any run on a native Linux
install. Every run at 4,096 and 8,192 devices on this page used model gathering
at the root. Where an answer at those sizes had to come from pricing rounds
alone, no run reached one (measured on the release commit in one run at each
size, and on an earlier build). (See [Known
issues](known-issues.md#pricing-rounds-alone-reach-no-answer).)

## The release commit and the tag

The release commit is the commit of the development repository on which the
runs with the label "measured on the release commit" were made, `f0658f79` (in
full, `f0658f79e582f25fbb0284c9c57adeb6310319ed`). The public repository
begins with this pre-release as a single commit, so that id is not found in
it.

This pre-release is the tag `v0.2.0-pre`. The files of the tag differ from the
files of the release commit as follows (compared with `git diff` in the
development repository, which holds both):

- the documentation: the pages under `docs/`, the README files, the release
  notes, and the notices of the parts that come from other projects
  (`THIRD_PARTY_NOTICES.md`);
- the license: its text, `LICENSE`, and the texts in `LICENSES/`;
- test files under `tests/`: the configuration ladder's fixtures and tools,
  the proof tools of `tests/tools/proof/`, the lists of digests that follow
  the fixtures they list, the staging requests whose recorded sizes follow
  their models, the tool `tests/tools/perf/perf_run.sh`, in a word that it
  prints and reads, and six tests: `pf_RoundZeroPagesSayWhatHolds_Tests.py`, a
  test of a page's text; `pf_TreeContents_Tests.py`, a test of the tree's
  contents; `pf_Oracle_Tests.cpp`, in the message of one check; and
  `pf_Config_Tests.cpp`, `pf_Conductor_DeployProfile_Tests.cpp`, and
  `pf_PeerLiveness_Tests.cpp`, in the names of hosts and the network addresses
  that they use as test values;
- the notices: every other file differs only in the lines of its copyright
  notice, which names the license, apart from a comment line in each of
  `CMakeLists.txt`, the headers `pf_Config.h` and `pf_ReplyDelay.h`, and the
  test `pf_Conductor_Supervisor_Tests.cpp`, and
  the line with which the tool `tools/authoring_eval/score.sh` writes the
  notice into the summary that it makes.

No source file of the product's programs differs in more than its comment
lines.

## Labels on other pages

Two more labels are used on other pages:

- **Measured on the release's code.** The configuration ladder's figures carry
  this label. Each comes from a run of the programs built from the release
  commit, with the ladder's test files as the tag carries them, which differ
  from that commit's ([Test
  index](quality/tests/index.md#the-configuration-ladder)). The tag's copies
  of those files differ from the run's in the lines of their copyright
  notices, and the ladder's tools `run_ladder.sh` and `run_config.sh` also in
  the lines that make them sort under the C locale.
- **Measured on the tag.** Some pages state this label for the outputs under
  their commands. Each such output comes from one run of the files of the tag
  `v0.2.0-pre`, in the clean installation that
  [Installation](getting-started/installation.md) describes, with the tag's
  files cloned and built there as that page states, or on host A, from the same
  files, for the commands that need a GPU and the runs that the measurement
  pages state. (See [Hosts and
  placement](measurements/method.md#hosts-and-placement).) The outputs under
  the other pages' commands were made on the release commit. Each was made
  again on the tag's files, apart from the outputs of the timed runs and of the
  [lanes](glossary.md#lane), and differed in nothing that the pages show but
  times and the identifiers of a run. The results of the tests on the tag's
  files carry this label too. (See [Running the
  tests](getting-started/tests.md#the-full-suite).) The tag's files differ from
  the release commit's as [The release commit and the
  tag](#the-release-commit-and-the-tag) states.

The label "design" is also used on other pages. On this page, it marks a
setting of the runs that was chosen, not measured. On [Known
issues](known-issues.md), and on the pages that describe what the release does,
it marks a statement that was read in the release's source and not shown by a
run. On [Upcoming features](roadmap/index.md), and in part C of [The GPU in the
solution](gpu.md), it marks work that is designed and not built.
