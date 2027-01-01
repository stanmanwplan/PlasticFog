# The GPU in the solution — what was measured, where it pays, what is open

This page says where a solver that runs on a graphics processing unit (GPU)
pays inside PlasticFog's certified decomposition, where it does not, and what
is open. The GPU solver is NVIDIA cuOpt. The exact
[engines](glossary.md#engine) it is measured against run on the processor.

The page has four parts, and each makes one kind of statement:

- [A](#a-measured-on-the-release-commit): measured on the release commit;
- [B](#b-measured-on-earlier-builds): measured on earlier builds, where the
  release commit was not measured again;
- [C](#c-designed-not-measured-where-the-gpu-could-pay): designed, not
  measured;
- [D](#d-open-what-would-settle-the-questions-above): open.

No sentence of one part is to be read as a statement of another kind.

## A. Measured on the release commit

These runs were made with [the release
build](measurements/method.md#the-release-build) of the release commit, on the
two hosts of [Measurements](measurements/method.md#hosts-and-placement). A time
is from sending a submission to the client's exit, unless the sentence names
another clock. A time with a range is the median of three runs, with the least
and the most in brackets. Every time with HiGHS at the root is one run, and says
so.

Each run sent three submissions in turn to one running
[constellation](glossary.md#constellation): A, the initial submission; B, a
[revision](glossary.md#revision) that changes the demand of a tenth of the
devices; and C, B sent again. B is patched: it changes only numbers that each
node writes into the model it holds, and nothing is compiled again. C moves
nothing, so it is carried: the root runs no engine, and the kept answer is confirmed
again ([Re-optimization](guide/re-optimization.md)). The tree of 4,096 devices
ran on one host under the repository form of
[discovery](glossary.md#discovery), and the tree of 8,192 devices across two
hosts under Real-Time Publish-Subscribe (RTPS) discovery.

### The central idea holds at the sizes measured

A tree of 4,096 devices on one host, and a tree of 8,192 devices across two
hosts, were each coordinated and proved by one solve, at the
[root](glossary.md#root), of the models its children shipped, which the
children then confirmed ([the oracle](model-gathering/index.md)). With cuOpt
at the root every answer read `optimal` / `proven_under_contract`, and with
HiGHS at the root `optimal` / `proven`.

Each of the 53 answers with a proof in these runs, and in the others made
beside them, was compared with an exact solve of its own submission. The largest
difference of objective, relative, was 1.769e-10, at a GPU root. At a HiGHS
root there was none.

### Where the GPU pays: the root's solve

A root that proves this way solves the models its children shipped ([the
gathered model](glossary.md#the-gathered-model)) together with its own rows,
as one large linear program. That solve is where cuOpt is put. Its first-order
method, the primal-dual hybrid gradient for linear programming (PDLP), runs on
the GPU, where an exact engine on the processor is slow at this size. The
comparison is with HiGHS, the exact engine the product chooses for a root of
this size.

| | 4,096 devices, one host | 8,192 devices, two hosts |
|---|---|---|
| A, cuOpt at the root, s | 313.80 (313.17 to 318.58) | 547.93 (544.51 to 548.55) |
| A, HiGHS at the root, s, one run | 539.33 | 1,952.39 |
| A: HiGHS's one run over cuOpt's median | 1.719 | 3.563 |
| B, cuOpt at the root, s | 22.90 (22.71 to 23.40) | 71.40 (71.36 to 71.79) |
| B, HiGHS at the root, s, one run | 45.88 | 227.98 |
| B: HiGHS's one run over cuOpt's median | 2.003 | 3.193 |
| C, carried, s | 13.05 (12.54 to 13.85) | 27.63 (26.96 to 27.74) |

At both sizes the GPU at the root answers sooner than HiGHS, and the gap grows
with the size: on the initial submission HiGHS took 1.719 times as long at 4,096
devices and 3.563 times as long at 8,192.

Inside these times, at 8,192 devices, cuOpt's own solve of the root's model
for A took 34.42 s (34.13 to 34.57), by its own clock. With HiGHS at the root
of the same tree the solve step was 0.734 of the initial submission: 1,433.2 s
of 1,952.4 s, by the records of the run's phases (one run). At 4,096 devices
cuOpt's warm solve for B took 10.45 s (10.11 to 10.81), and HiGHS's warm solve
32.81 s (one run), each by its own clock. At four [service
levels](glossary.md#service-level) and 4,096 devices, the root's solve of its
gathered model of 267,348 rows for A took 16.87 s with cuOpt, the median of
three runs (16.63 to 17.09), and 253.36 s with HiGHS, one run (measured on the
release commit; [Four service levels at 4,096
devices](measurements.md#four-service-levels-at-4096-devices)).

That is why the product sends a root to the GPU only at or above a stated
size. The size is a [configuration key](glossary.md#configuration-key), `pf.oracle.engine_gpu_min_rows`:
250,000 rows of the root's model unless a deployment sets it. Below that size
the exact engine is the sooner, as part B shows at 1,024 devices, and as
[Three to five service levels on smaller
trees](measurements.md#three-to-five-service-levels-on-smaller-trees) shows on
the release commit at 256 and 1,024 devices, in the initial submission and in
the revision. Only a root takes the GPU; a [mid](glossary.md#mid) never does.

### Where an initial submission's time goes

An initial submission's time goes mostly to compiling the models, and that cost
is the same whichever engine solves the root
([Compilation](guide/compilation.md)). With cuOpt at the root, by the records
of each run's phases, the compilation took 283.2 s of a median initial
submission of 313.8 s at 4,096 devices (0.902 of it, over 14 initial
submissions), and 485.0 s of 547.2 s at 8,192 (0.886, over 9). So the GPU
shortens the part of an initial submission that the root's solve takes, and
leaves the compilation as it is. A revision compiles only what it changes, and
B compiles nothing: that is why B and C take a small part of A's time with
either engine at the root.

### The contract did its job

cuOpt's point is not exact. A deployment that names cuOpt therefore also names
a tolerance, `pf.oracle.point_contract`, with the row tolerance
`pf.contract.row_tol` beside it, and the root admits the point only if every
row and every bound of its model holds within that tolerance times the larger
of 1 and the row's side. The check is PlasticFog's own, and it is never the
engine's status word. These runs named 1e-9 for both, and the engine was asked
for 1e-9 on each constraint.

The check refuses points, and the root then does without them:

- **A warm point refused.** At 8,192 devices the point cuOpt reached for B from
  the last answer's point did not hold the check in any of the 5 submissions of
  B made after A. Each time the root refused it, solved again from cold, and
  admitted that point. That is B's 71.40 s in the table: of it the root's two
  solves took 45.41 s (45.29 to 45.56), by the engine's own clock. Over every
  patched revision sent at 8,192 devices, the warm point was admitted in 6 of
  12 submissions and refused in 6; counting only [consistent
  documents](glossary.md#consistent-document), it was admitted in 5 of 10 and
  refused in 5.
- **Both points refused.** A revision that lowered the energy and peak prices
  by 5 percent at 8,192 devices was refused warm and cold, and HiGHS answered
  it: 1,691.8 s, of which HiGHS's own solve took 1,616.4 s (one run).

No point from the GPU was used without the check. What a proof takes on trust
besides, and what it checks, is said once, on [Reading an
answer](guide/reading-an-answer.md#what-a-proof-takes-on-trust).

### cuOpt at an integer root

A deployment can also send the root's integer model to cuOpt's mixed-integer
solver, with the key `pf.oracle.engine_gpu_mip`: `none`, the default, leaves
it to CBC; `cuopt` sends it to cuOpt's solver; `cuopt_heuristics` sends it to
cuOpt's primal heuristics alone. cuOpt is given the integer solve's time cap,
`pf.oracle.mip_s`, and its gap, `pf.oracle.mip_gap`. Only cuOpt's point is
read. PlasticFog checks it: every row at the row tolerance,
`pf.contract.row_tol`, on the scale of its side (this check does not read the
row tolerance's pair, the application contract's `pf.oracle.point_contract`),
every column within its bounds, and every integer column within 1e-6 of an
integer. An admitted point becomes the root's incumbent with no proof and no
bound, and the root prices on to its own word. CBC answers where the point is
refused, where the solve fails, and where it returns no point.

On one of the six integer problems measured, the row w16 of [the plan-selection
family](measurements/problems.md#the-plan-selection-family), CBC's search stops
at its time cap before it closes. The row has 16 sites directly under the root,
each choosing one of 16 plans, in a root model of 3,233 rows by 3,456 columns,
256 of them integer. The cap is the key `pf.oracle.mip_s`, at its default of 10
s. There the [word](glossary.md#the-words) (the answer's status and proof word:
`optimal` and `proven` in every run) came 3.06 s after the root's submission
started with cuOpt (the median of three runs, 2.82 to 3.15 s) and 10.42 s with
CBC (10.40 to 10.48 s). With cuOpt's heuristics alone the point was admitted in
one run of three, the word at 10.79 s, and refused in the other two, at 20.68
and 20.78 s (measured on the release commit). The five other integer rows were
measured on an earlier build, and are in [part
B](#cuopt-at-an-integer-root-on-the-other-five-rows). Two of them, s3 and d4,
are measured on the release commit as well, in [Integer trees: CBC, cuOpt, and
SYMPHONY](measurements.md#integer-trees-cbc-cuopt-and-symphony), and there too
CBC's answer came first: the initial submission took 0.71 s with CBC and 2.98 s
with cuOpt on s3, and 0.92 s and 32.41 s on d4, the median of three runs each
(measured on the release commit).

No test reaches four cases of this key: a root on a host without cuOpt (the
unit tests answer such an engine with CBC, and the [lanes](glossary.md#lane) that set the key are
skipped where cuOpt cannot run); an integer root through a second revision;
the two GPU keys, `pf.oracle.engine_gpu` and `pf.oracle.engine_gpu_mip`, set
together; and an integer document under the application contract with an
admitted GPU point. A measurement, which is not a test, reached the second
case in part: in [Integer trees: CBC, cuOpt, and
SYMPHONY](measurements.md#integer-trees-cbc-cuopt-and-symphony), on s3 and on
d4, an integer root under `pf.oracle.engine_gpu_mip=cuopt` received its
initial submission and then the same again, as a revision that holds no
operation; every answer read `optimal` / `proven_under_contract`, its
[contract](glossary.md#the-contract) `shipped_models` (measured on the release
commit, three runs of each). The source tree's
`docs/configuration/oracle_and_engines.md` gives every measured row in its
section 3, and these cases in its section 9.

### The words are the other half of the result

Every answer from a GPU root of a linear model reads `optimal` /
`proven_under_contract`, and
its [results document](glossary.md#results-document) names the tolerance in its `contract` field, `app1e-9`:
proved, at the tolerance the deployment stated ([proven under
contract](glossary.md#proven-under-contract)). Every answer from an exact root
reads `optimal` / `proven` ([proven](glossary.md#proven)), and so does an
answer the exact engine gave after the root refused the GPU's points. The
proof word tells the two apart.

## B. Measured on earlier builds

Each number in this part was measured on an earlier build of the product, or in
standalone measurements of the engines made beside it, unless its sentence
states that it was measured on the release commit. A time with a spread is the
median of three runs, with the spread (the largest less the smallest) in
brackets; a range gives the least and the most; a time of one run says so.

### Below the stated size the exact engine is the sooner

At 4,096 devices the root's model has 266,964 rows, and at 8,192 533,638: both
above the default of `pf.oracle.engine_gpu_min_rows`. At 1,024 devices the
root's model is below it, so to measure the GPU there the key was set to
50,000 rows. cuOpt then lost:

| 1,024 devices | discovery | cuOpt at the root | HiGHS at the root |
|---|---|---|---|
| the root's solve, s | repository | 13.95 (1.72) | 5.28 (0.17) |
| the root's solve, s | RTPS | 13.44 (0.93) | 5.37 (0.13) |
| the initial submission, s | repository | 39.54 (2.68) | 32.42 (2.74) |
| the initial submission, s | RTPS | 48.07 (2.13) | 39.51 (1.33) |

The initial submission took 41.68 s with cuOpt at the root and 32.16 s with
HiGHS (measured on the release commit, the median of three runs each). (See
[Three to five service levels on smaller
trees](measurements.md#three-to-five-service-levels-on-smaller-trees).)

At this size HiGHS solves the root's model sooner than cuOpt under either form
of discovery, and the whole initial submission is sooner with HiGHS at the root.

### Against solving the whole problem directly

The same two problems were also solved whole, each as one linear program, by
HiGHS's simplex outside the framework, on the initial submission. Assembling
the model is not counted. Neither is compiling it: written as one file, the
model of 4,096 devices took Zimpl 12,349 s to compile (measured on an earlier
build, one run), and the nodes compile it in pieces in 283.35 s (measured on
the release commit, the median of three runs) ([Compiling in
pieces](guide/compilation.md#compiling-in-pieces)). The direct solve took
257.93 s (0.44) at 4,096 devices and 1,385.12 s (10.81) at 8,192.

Set beside part A's times, which are the release commit's: at 4,096 devices
the direct solve is sooner than the decomposition's initial submission, which
pays for compiling the models of every service. At 8,192 devices the
decomposition's initial submission with cuOpt at the root is the sooner, and
with HiGHS at the root it is not. A revision is another matter: with either
engine at the root, B and C take a small part of the direct solve's time.

cuOpt also solved the root's own model of the initial submission at 8,192
devices outside the framework, from a copy the root wrote of it. It took 33.73 s
(33.68 to 34.78 s, three runs), about what the root's own solve takes inside the
framework (part A).

### Every method of the GPU engine on the root's own model

Measured with a prototype outside the product, with its own port of the
product's check, on one GeForce RTX 5090: one solve of each method from
nothing, and eleven of PDLP at 1e-9 with cuOpt 26.08.00, on a model that an
earlier build of the product wrote.

The model is the root's own model of the 4,096-device initial submission, with
the models of all sixteen coordinators (masters that are themselves children;
[mids](glossary.md#mid)) gathered: 266,964 rows and 558,640 columns. Every
method of cuOpt 26.08.00 and of 26.10.1 solved it once, each with a limit of
300 s, and HiGHS solved it for scale. A point passed where, as the method
returned it, no row and no bound lay beyond the strict check:

| method, from nothing | cuOpt 26.08.00: its end, its point, s | cuOpt 26.10.1: its end, its point, s |
|---|---|---|
| PDLP at 1e-4, the engine's default | `Optimal`, missed, 7.0 | `Optimal`, missed, 13.5 |
| PDLP at 1e-4, then crossover | `NumericalError`, missed, 300.1 | `NumericalError`, missed, 300.0 |
| PDLP at 1e-9 | `Optimal`, passed, 14.9 | `Optimal`, passed, 19.0 |
| concurrent, then crossover | `Optimal` at the limit, missed, 300.1 | `Optimal`, passed, 129.1 |
| barrier, then crossover | `NumericalError`, missed, 4.9 | `NumericalError`, missed, 5.8 |
| dual simplex | `TimeLimit`, missed, 300.0 | `Optimal`, passed, 116.3 |
| primal simplex | not offered | `TimeLimit`, missed, 300.1 |
| HiGHS 1.15.1, for scale | `Optimal`, passed, 239.2 (one solve, for both) | |

With 26.08.00, PDLP at 1e-9 gave a point that passed in 14.4 to 15.6 s over
eleven solves, where HiGHS took 239 s, and no other method of that version
that was tried gave one within 300 s. With 26.10.1, PDLP at 1e-9 did so in
19.0 s, the dual simplex in 116 s, and the concurrent mode in 129 s, one solve
each; the product itself was not run with 26.10.1. As the exact engine after a
refused point, 26.10.1's dual simplex would have needed 116 s on this model,
where HiGHS, one of the two exact engines the product uses for that today,
needed 239 s, one solve each and of the initial submission only. On the
prototype's 22 models with coordinators withheld (under [Coordinators that
ship no model](roadmap/index.md#coordinators-that-ship-no-model)), it was the
slower of the two every time.

The engine's status alone does not say whether a point can be admitted: at its
default tolerance, PDLP ended `Optimal` in 7.0 s with 225,631 of the 266,964
rows beyond the strict check.

This bears out the release's arrangement of a GPU root on the root's own
model: PDLP at 1e-9 gave the soonest point that passed, and HiGHS, which
solves again a point the check refuses, gave one as well.

### A refused point at 8,192 devices, and a tighter engine

A revision at 8,192 devices that changed the model's structure was compiled
again at the coordinators it touched, and the root started its engine cold.
The point cuOpt returned for it did not hold the check. The root's record says
so (the line is shortened here):

```
PF_ENGINE_FALLBACK event=fired ... engine_fallback=highs why=point_refused check=contract_app:1e-9 point_worst_resid=1.1187174520088661e-09 point_rows_beyond_tol=2 ...
```

HiGHS then answered, and the word was `proven`. The revision took 1,780.90 s
(1,768.44 to 1,892.85). In each of its runs cuOpt's refused solve took 16.9 to
17.2 s, and HiGHS's own 1,547.7 to 1,686.5 s.

The engine's tolerance is a key of its own, `pf.oracle.engine_tol`, which sets
all six of cuOpt's optimality tolerances. Asked for tighter tolerances, cuOpt
returned a point the check admitted, and the exact engine was not needed:

| the engine's tolerance | the revision's point | the revision, s | its word |
|---|---|---|---|
| 1e-9, as shipped | refused | 1,780.90 (1,768.44 to 1,892.85) | `proven` |
| 5e-10 | admitted | 205.30 (205.01 to 207.59) | `proven_under_contract` |
| 1e-10 | admitted | 206.84 (203.33 to 208.10) | `proven_under_contract` |

The tighter tolerances added 9 to 11 s to the initial submission. They did not
help at 4,096 devices: there no point of the GPU's was admitted under them (0 of
3 revisions), and under 5e-10 the exact engine answered the initial submission
in 841.35 s.

### cuOpt at an integer root, on the other five rows

On the five other integer rows measured, CBC's answer came first. The source
tree's `docs/configuration/oracle_and_engines.md` gives each of them in its
section 3. Two of them, s3 and d4, are measured on the release commit as well,
and there too CBC's answer came first ([cuOpt at an integer
root](#cuopt-at-an-integer-root)).

### One host and two

The 4,096-device tree was run on one host and across two, with cuOpt at the
root and the same document submitted twice.

| | one host, RTPS with unicast peers | two hosts, RTPS with unicast peers | two hosts, repository |
|---|---|---|---|
| initial submission to proved, s | 322.95 (0.54) | 252.22 (6.92) | 248.00 (one run) |
| the same document again, s | 12.51 (0.46) | 12.10 (0.40) | 11.99 (one run) |
| the run's wall time, s | 406.77 (2.27) | 305.52 (10.74) | 309.46 (one run) |

Under the same form of discovery the tree is proved sooner across two hosts
than on one. Across two hosts the repository form was also run once at 8,192
devices, where the initial submission took 517.88 s; there too it answered with
the word it gave under RTPS.

Starting the services is a cost of its own, apart from the solves, and on one
host it depends on the form of discovery. The 4,096-device tree, its 81
services that solve and the OverallProblem service, stood up on one host under
RTPS in about 50 s with unicast peers, and in 152 to 155 s with multicast
discovery.

8,192 devices fit on one host in the repository form. The tree's 97 services
that solve stood up there in 14.8 s and answered A, B, and C with the words of
the two-host runs: A in 665.67 s, B in 71.20 s and C in 30.36 s (one run), with
the services' memory at most 28.0 GiB together. Under RTPS with multicast
discovery the same tree gave no run on one host in 11 attempts. In 8 it did not
stand up within the harness's 180 s: the time a new service took to be found
grew with the services already up, and one that joined after about 90 others
was not found by the [Register](glossary.md#the-register) service in time. In
the other 3 it stood up in 345 to 348 s, and the application gave up when the
Register did not answer it within 30 s. The same tree stood up across two hosts
under RTPS in 35.75 s. On one host the repository form is the one to use.

### Speculative farming does not pay on the lab's shapes and hosts

[Farming](glossary.md#farming) asks a child for several columns in one round,
so that fewer rounds are needed. On rounds it does what it promises: a third
fewer rounds on the widest shapes measured, and 61 and 80 percent fewer inner
rounds in a nested family.

Its value reduces to a formula:

```
value = (rounds saved) x (cost of a round) - (the farm's own overhead)
```

The second factor decided it. One host priced a round in tens of milliseconds,
and a healthy local network (2.5 Gb Ethernet) added at most 46 ms to a round.
Where rounds are that cheap, the farm's extra exchanges cost more than the
rounds they save. Runs on a more realistic family gave the same reading: no
setting of the farm was faster on every problem of that family or slower on
every one, added latency made each of them worse, and speculation paid only
where it cut the number of exchanges with the subproblems.

Farming is also not a way to make a [campaign](glossary.md#campaign) converge.
With two thirds of the rounds gone, the inner campaigns that had not converged
within the limit on rounds still did not.

### A GPU farm of small linear pricing blocks does not pay

These were quick standalone measurements, made through cuOpt's Python
interface on blocks of the kind the campaigns price. Their conclusions rest on
differences of ten times and more; the finer ratios are not to be relied on.

- At the sizes the campaigns use, the processor wins outright. HiGHS solved a
  leaf of 50 options in 0.2 ms and a small plan-mix block in 0.3 ms, against
  25 ms on the GPU. A cuOpt call had a floor of about 4 ms, most of it the
  call and not the solve, and much of that the Python interface's.
- Stacking several variants of a block into one GPU call shares only that
  floor: 32 stacked copies cost 4.5 ms where one cost 4.3 ms, at 50 options.
  Once the GPU does real work, at about 1,000 to 2,000 options, stacking saves
  1.5 to 2 times against a loop.
- cuOpt's own batch call was deprecated in that release, and was slower and
  less accurate than separate solves.
- In its default mode cuOpt answered the plan-mix blocks by its dual simplex,
  which runs on the processor: the GPU was not doing the work. Pinned to its
  GPU method it was 10 to 45 times slower than HiGHS on those blocks.
- Solves in parallel on the processor made several variants nearly free: four
  HiGHS solves in parallel cost 0.9 to 1.0 times one solve, from leaves of
  1,000 options upward.

So the farm at a child stayed on the processor: a mechanism that exists, is
correct by construction, and does not pay on these shapes.

A standalone measurement also asked when the GPU's first-order method wins a
single linear program. On the plan-mix shape it never did, and the gap widened
with size. On a balanced transportation problem it overtook HiGHS between
15,625 and 62,500 variables. The shape of the problem decided it, not the
size.

### One GPU gain inside decomposition was not a solve

Pricing a pool of a million retained columns in one sweep took 2.01 ms on the
GPU against 72.7 ms on one processor core, 36 times sooner, with the pool held
on the card. Against code that uses every core of the processor the gain
narrowed to 5 to 7 times at a million columns, and up to 42 times where each
column touches many rows. Below a break-even of about 10,000 to 100,000
columns, depending on how many rows a column touches, the processor is the
faster. The largest pool grown in a simulation of a coordinator's campaigns,
3,973 columns of about 11 rows each, was about 11 times below the break-even
for such columns, about 44,000.

Scoring a pool is the GPU's natural job in this setting. The product keeps
such a pool on the processor: at an integer node a mid keeps the points its
children returned, and seeds each new campaign with the cheapest of them
(`pf.oracle.mid_warm`).

### Where gathering leaves the GPU

Gathering the models beneath a master removes most of the rounds farming was
built to cut. That leaves the GPU the one large solve at the root, which part A
measures.

## C. Designed, not measured: where the GPU could pay

Everything in this part is design. None of it has been measured.

The formula of part B says where a farm on a GPU would pay, and most of these
regimes the lab cannot reach.

- **Expensive rounds.** Wherever a model cannot be gathered, rounds survive, at
  that boundary and at every level above it, since no coordinator above it uses
  model gathering. The oracle cannot collapse them, and fewer rounds is the
  only lever left: a partner organization whose systems answer in minutes, a
  fleet of devices over cellular or satellite links, devices that wake to
  answer and sleep again. It is also the boundary where proximal coordination,
  of the kind the alternating direction method of multipliers is, would belong.
  A design for that case, with a prototype's evidence, is under [Coordinators
  that ship no model](roadmap/index.md#coordinators-that-ship-no-model).
- **Large blocks, and integer blocks.** By part B's measurements a GPU wins a
  solve only once a block is large, and the block's shape matters more than
  its size. The larger prize is the integer family, where exact pricing is the
  dominant cost. The design is a GPU heuristic that proposes many columns
  cheaply, carried as [proof debt](glossary.md#proof-debt) and settled by
  exact pricing at the end: the pattern of branch-and-price, a heuristic first
  and an exact solve after it, with a certificate. It needs from the engine
  what part D lists.
- **Scoring rather than solving.** A deployment that runs for months and is
  re-optimized every few minutes accumulates a pool of millions of retained
  columns. Scoring that pool on a GPU is a design; the measurement behind it
  is part B's.
- **A learned proposer.** The same place in the design — propose freely, admit
  at the true reduced cost, certify at the end — with a proposer whose cost
  for each proposal does not come from a solver at all.

**Where these regimes occur.** Coordination of a power grid across
organizations: a distribution operator, aggregators, and large consumers
clearing each market interval across boundaries of ownership, where a round
costs minutes. Wide-area fleets on constrained links: delivery and transit
fleets on cellular links, maritime and mining operations on satellite links,
remote assets, where a round is seconds or one wake of a device. Vehicle
routing and dispatch at scale, with depots or regions as blocks, a GPU routing
engine proposing many routes in a round, and exact pricing certifying at the
end. Unit commitment, and the scheduling of a factory or a small automated
factory, where on-and-off and sequencing decisions make the pricing problem a
mixed-integer program whose exact solve dominates. And long-lived deployments
that are re-optimized again and again, for the pool they keep.

**How the two mechanisms divide the tree.** Gathering works exactly where a
master can hold the models beneath it: trusted, explicit, and small enough to
solve at that node. There it collapses the coordination to one round and leaves
farming nothing to do. Farming works exactly where gathering stops: a boundary
a model cannot cross, an integer block whose exact pricing is the expensive
step, a link where a round costs seconds.

Each bounds the other's weakness. The oracle cannot cross a boundary of
ownership, leaves a gap at integer blocks, and falls back to ordinary pricing
from a good start when the gathered model no longer matches the children's own
([the gathered model](glossary.md#the-gathered-model)); the design puts
farming at those three places. Farming's overhead pays only when rounds are
expensive, and it guarantees no convergence; the oracle confines it to the
boundaries where rounds are expensive by nature, and supplies the convergence
inside every gathered subtree.

Both are instances of one rule: an inexact proposer and an exact certifier.
The oracle proposes a whole subtree's plan from one solve of the gathered
model, and the nodes confirm it ([confirmation](glossary.md#confirmation)).
The farm proposes at a block with many cheap solves, carried as proof debt
until an exact engine settles it. The words of an answer are the same for
both. In one sentence: gather where the models can be gathered, farm where
they cannot, and certify both under one rule.

A mixed tree — a root that proves in one round over one boundary that cannot
be gathered — is a design and not a measurement, and so are the regimes in
which farming would pay. What exists today at such a boundary is plain
pricing, there and at every level above it.

## D. Open: what would settle the questions above

Each item here is open: a question, and the measurement that would answer it.
None of these measurements has been made on the release commit.

- **An engine tolerance for every size.** A tighter tolerance turned the
  refused point at 8,192 devices into an admitted one, and at 4,096 devices
  admitted none (part B). Whether one setting serves both sizes, or the
  tolerance should follow the size of the root's model, is open.
- **The dual simplex of cuOpt 26.10.1 as the exact engine.** A build against
  26.10.1 with its dual simplex as the exact engine after a refused point is
  open. On the root's own model it took 116 s where HiGHS took 239 s (part B),
  and it was the slower of the two on all 22 of the prototype's models with
  coordinators withheld. The prototype's measurements trace that to the
  method's last step, a cleanup whose length follows a perturbation of the
  costs that is tied to the prototype's own artificial columns; whether a
  smaller cost on those columns shortens it was not tested.
- **The certification dial.** A learned proposer feeding the leaves and the
  GPU proving the root in each period, with the policy that decides which
  claims an exact engine settles — always, at the end only, or a sample —
  turned from one end to the other. What each setting costs, and what word it
  earns, is open.
- **One boundary that cannot be gathered.** In this release no coordinator
  above it uses model gathering, and each prices by rounds up to the root
  ([Known issues](known-issues.md#a-coordinator-that-lacks-a-childs-model)),
  and a design for it, with a prototype's evidence, is under [Coordinators that
  ship no model](roadmap/index.md#coordinators-that-ship-no-model). Whether the
  levels above it can use model gathering again, so that the root proves the
  rest in one round, and then how plain pricing, farmed pricing, and proximal
  iteration compare at that boundary, counted in rounds to a confirmed plan, is
  open.
- **GPU heuristics as a source of columns for integer and routing blocks,
  under proof debt.** It is open, and it is the regime the lab cannot measure
  with a linear-programming engine alone.
- **What the GPU engine would need to serve as a pricing engine.** On an
  earlier build, with cuOpt 26.08.00, its integer solver was measured as a
  source of columns, and these were found wanting: cancellation from the
  callback that reports an incumbent; an objective cutoff; keeping to its own
  time limit, which it overran by up to 2.8 times; a mode that runs heuristics
  only and returns early; and less GPU memory than the 5 GB each concurrent
  solve took. Whether a later release still wants them is open.
- **8,192 devices on one host with unicast peers.** On one host the tree of
  8,192 devices stood up in the repository form and not under RTPS with
  multicast discovery (part B). Under RTPS with unicast peers it was not
  tried, and whether it stands up is open.
