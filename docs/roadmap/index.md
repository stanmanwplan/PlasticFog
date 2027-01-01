# Upcoming features

This page lists work that is planned, designed, or partly prepared but **not
built**. Nothing on it is a feature of the release: where an item says what the
release does today, it says so to show where the work would start. Two items
are given at length because they are the largest structural changes ahead. The
[directions](#directions) after them each carry a label, and two of them are
given at length. One is a candidate, learned starting prices. The other,
coordinators that ship no model, is a design that a prototype outside the
product has tried. The rest is a consolidated ledger of what the project has
explicitly deferred and why.

## Parallel branch-and-price over the ALPS search tree

The Abstract Library for Parallel Search (ALPS) carries the branch-and-price tree
of COIN-OR's Decomposition for Integer Programming framework (DIP). Today every block of a pricing round is published before
any reply is collected, through a hook on DIP's pricing loop, so the remote
solves of one round overlap. What that does not do is parallelize the
*search*: the tree's nodes are explored one at a time.

The intended next step is parallel branch-and-price over the ALPS search tree,
so that several tree nodes are active at once and each carries its own pricing
traffic. That means every pricing request and every reply has to say which
search node it belongs to, because a reply that cannot be attributed to a node
is a reply that cannot be used.

One piece of preparation is already in place, and it is the only part of this
item that exists. Both pricing structures on the wire carry a reserved
search-node field. The contract around it is deliberately trivial while it is
unused: producers write zero, replies echo the request's value, and validation
is log-only (an echo mismatch emits a structured warning and the reply is
still accepted). The field is constant today, and it lets the search work
start without a change to the wire.

### In-memory integration, and the precedent for it

The second half of this item is to stop going through the filesystem where a
process boundary is no longer needed. Model compilation shows the shape the
ALPS work would follow. It runs in process, against the Zimpl library, and the
compiled artifacts are held in a cache that performs **no filesystem write
during a solve**: no periodic flush, no write-behind, no write-on-eviction, no
write-on-shutdown, and no spill file. Persistence exists but is explicit and
opt-in, and its snapshot writer renames the manifest last, so a reader sees
either the old snapshot or the new one and never a mixture.

One step remains on that path. Zimpl exports a public hook for registering
input files in memory: register before the compile, repeat per compile, match
the model's own spelling of each name exactly, and register an include under
its resolved name. It would remove the staged files, their cleanup, and the
assumption of a temporary filesystem. The compiler still reads staged files,
which keeps everything except the process boundary identical to the
command-line compiler, so a disagreement between the two has one candidate
cause instead of two. Adopting the in-memory hook is a small step that can be
verified on its own against outputs already trusted.

That is the discipline the ALPS work inherits: prove the new path against the
old one first, on unchanged inputs, and move the boundary afterward.

## Transport abstraction and multi-vendor DDS

The runtime speaks OpenDDS, one implementation of the Data Distribution
Service (DDS) standard, directly today. The repository also carries a
transport abstraction layer: logical channels distinct from transport-native
topic names, a transport message envelope, a transport-agnostic quality-of-service
model, a transport interface, and a manager over it, with adapter skeletons for
Cyclone DDS and Fast DDS beside the OpenDDS one, plus a null adapter and an
in-process loopback bus for tests.

**None of it is in the service build, and no shipped behavior goes through
it.** It is a design skeleton with a design addendum behind it, and the
addendum's own stated posture is incremental and two-plane: keep the legacy
solver plane on OpenDDS while new integration traffic moves onto the abstracted
plane. Cyclone DDS is named there as the preferred future backend, with Fast
DDS supported either as a second backend or through a bridge.

Beyond DDS, the addendum sketches non-DDS integration targets and partner edge
clients. Those are strategy rather than schedule, and the specifics in the
design material are older than the current implementation, so this page
describes the direction and not the particulars.

There is a concrete near-term test of whether the abstraction is real. When a
[rider](../glossary.md#rider) misses its deadline, the record that it writes
states whether the peer that did not answer still seemed alive, in words that
name no transport; the one code that finds this out reads the DDS standard's
own statuses of matched readers and writers. Moving that code onto the
abstraction is what would show whether the abstraction holds.

## Directions

The directions below are not built. Each carries one of two labels:
**design**, where the work has been thought through and none of it exists in
the product, and **open**, where a question has to be answered before the
work can be designed. The first two are given at length: a candidate, and a
design that a prototype outside the product has tried. The third is an open
question that follows from that design. The fourth, local data updates at a
node, is planned as the first work after the pre-release.

### Learned starting prices: a candidate

A [campaign](../glossary.md#campaign)'s [rounds](../glossary.md#round) ask the children to price at the
master's current prices, and how many rounds it needs depends on where those
prices start. Where one model is solved again and again, with new data and the
same structure, a model fitted to past solves can propose the starting prices.
Everything in this section is design, except where it says open. None of it is
built or measured in the product.

**The published result.** Sugishita, Grothey, and McKinnon, "Use of Machine
Learning Models to Warmstart Column Generation for Unit Commitment", *INFORMS
Journal on Computing* 36(4), 2024, pages 1129 to 1146
([doi:10.1287/ijoc.2022.0140](https://doi.org/10.1287/ijoc.2022.0140); also
[arXiv:2110.06872](https://arxiv.org/abs/2110.06872)). In the authors'
setting, unit commitment solved again with new demand, a model takes the
demand and returns starting prices for column generation. For 1,000 generators
over 48 hourly periods, a neural network trained on the bound itself reached a
lower bound within 0.05 percent 3.6 times sooner, on average, than the prices
of the linear relaxation did. The stored case nearest the new one, which needs
no training, took most of that gain. The paper times the bound alone, with no
feasible plan, and its lead narrows at a tighter target. These are the
authors' figures, on their problem. They are not a forecast for PlasticFog.

**What the product does today.**

- Where the root's model is gathered, the root solves that model and asks
  every child to price once at its solution's prices: the paper's start from
  the linear relaxation. On a linear tree the [gathered model](../glossary.md#the-gathered-model) is the whole
  problem, and the campaign ends at that first exchange
  ([the gathered model](../glossary.md#the-gathered-model)).
- A revision of data starts the root's solve from the last answer's point
  where the root's matrix is the same, and from nothing otherwise; every
  master still asks for its children's models again
  ([Re-optimization](../guide/re-optimization.md#what-the-root-keeps-from-one-solve-to-the-next)).
- Where a coordinator's model cannot be gathered, plain pricing rounds run
  there and at every level above it, and an initial submission's rounds have no
  earlier prices to start from ([Known
  issues](../known-issues.md#a-coordinator-that-lacks-a-childs-model)). A
  design for that case, with a prototype's evidence, is the next entry,
  [Coordinators that ship no model](#coordinators-that-ship-no-model).
- A [seed](../glossary.md#seed) certifies nothing. A word rests on the
  product's own check and on the children's own prices, and a start would
  change neither.

**Where learned prices could go, by fit.**

1. **At a boundary that cannot be gathered.** There is no relaxation to start
   from there, and carried prices exist only after a first answer. A
   predictor would supply prices like carried ones for an initial submission, or
   after a large change: first a library of past documents' prices, with the
   nearest one taken, then a fitted model. This is the best fit, and it is the
   case the product is for. It needs efficient rounds at such a boundary in the
   product first ([The GPU in the
   solution](../gpu.md#d-open-what-would-settle-the-questions-above)).
   Ideas for further work of the GPU beside the processors are on [GPU-CPU
   methods: ideas for exploration](gpu-cpu-methods.md).
2. **As the start of the gathered root's solve where nothing can be carried:**
   an initial submission, a recompiled revision, a restart. The engine accepts a
   starting point, and the product already passes one for a patched revision.
   The gain is bounded by the root's own solve: small for an initial submission,
   and possibly large for a revision that would otherwise start cold.
3. **On integer trees, as the prices of the first pricing round.** This is
   open. A stall in which the prices wander on a degenerate face is not cured
   by a better start.

**Why it is safe.** Any vector of prices whose entries have the signs that the
rows' senses allow gives a valid bound when every child prices exactly. A
predicted vector can change how long a campaign takes, and never what its word
may say. A predictor would be one more source the product does not trust,
beside the GPU engine's point: it can choose where a campaign starts, and no
word rests on it. [Speculative farming](../speculative-farming/index.md) and
the [learned
proposer](../gpu.md#c-designed-not-measured-where-the-gpu-could-pay) stand
under the same rule.

**A first test that costs little.**

- **Step 0, with no change to the product:** a table, from the records of
  solved revisions, of what changed in each and the prices it ended at; then,
  for revisions held back, the rounds that start from the nearest stored
  document's prices, counted against those that start from no prices and from
  carried ones. If the nearest stored document does not help, the direction
  stops there.
- **Step 1:** a small fitted model on the same table, with the changed data in
  and prices out. The paper's bound-trained form needs only pricing answers.
- **Step 2, in the product:** a key that names a file of starting prices for
  the root, admitted as any seed is.
- **To find out first:** whether the records keep the prices at each close.
  This is open.

**Caveats.**

- **The size of what is predicted.** The paper's prices are a few hundred
  numbers, driven by one demand vector. Here there is one price for each
  linking row, and documents vary in more ways.
- **The target.** The paper measures a bound within 0.05 percent, far looser
  than the gap a word needs here ([The stop
  tolerance](../guide/reading-an-answer.md#the-stop-tolerance)). A predicted
  start cannot close a campaign by itself. It shortens the path, and the
  paper's own lead narrows as its target tightens.
- **Training must be repaid** over many solves of one structure: a deployment
  that stays standing and is re-optimized, and not a single submission.
- **No figure exists for PlasticFog.**

**How it sits with what is planned.** The learned proposer supplies columns,
and learned prices supply the prices the columns are asked at: two halves of
one idea. Speculative farming explores around the current prices, and a
predictor chooses where they start. The warm start from the last revision's
point is the carried case. A library of past prices is the nearest-case form,
and the cheapest to try.

### Coordinators that ship no model

Everything in this section is **design, with evidence from a prototype outside
the product**. The prototype ran on gathered models that an earlier build
wrote, at 4,096 devices with 16 coordinators, one run each. It runs no product
binary, and the release does not do what it does. Its counts of rounds, and
whether an answer was certified, are the result. Its seconds are indicative.

**Across separate owners.** Gathering a child's model is for a subtree under
one owner. Across owners, a proof is
[placed](../model-gathering/index.md#which-masters-use-model-gathering) at each
owner's root, and every coordinator above a boundary between owners prices by
plain column generation ([Known
issues](../known-issues.md#a-coordinator-that-lacks-a-childs-model)). This
follows from where the oracle is placed and has not been run across owners
(design).

**What the release does today.** The release answers a large tree fast when
every model can be gathered: each [coordinator](../glossary.md#mid) ships its
compiled model upward, and the root joins them into one linear program, [the
gathered model](../glossary.md#the-gathered-model). When one coordinator's
model cannot be gathered, for example because it belongs to another party,
the root prices every coordinator by [rounds](../glossary.md#round) that start
from no earlier prices. At the sizes measured, on the release commit too, that
route reaches no [word](../glossary.md#the-words) ([Known
issues](../known-issues.md#a-coordinator-that-lacks-a-childs-model)).

**The design.** It lies between the two. The root would keep the gathered
model of every coordinator it can see, and price only the ones it cannot. A
hidden coordinator is known to the root by the plans it has offered so far,
and by nothing else. A plan is the coordinator's contribution to each row it
shares with the root, with the least cost at which it can make it. No row,
bound, or column of its model crosses. In each round the root solves its model
and sends each hidden coordinator one priced question. The answer is that
coordinator's cheapest plan at those prices, with the exact value of that
minimum. An answer is certified when the cost of a plan that every hidden
coordinator has confirmed meets a bound formed from their exact least values,
within the product's own close test. Every point the
prototype certified also passed a separate check that reads the whole model,
at 1e-9.

**One hidden coordinator, each of the 16 in turn.**

- **The initial submission:** 16 of 16 certified, with 1 to 3 rounds before the
  root's model was feasible (the rounds of every run are below).
- **A demand revision, from the kept state:** the root keeps its point, and
  the hidden coordinator prices its kept plans again against its changed
  model. It certified at all 16 in their latest runs. In the block that
  measured fourteen of them together, it took 1 to 9 rounds and 77 to 316 s
  with an RTX 5070 (8 GiB), where the same revision started from nothing took
  5 to 14 rounds and 440 to 860 s.
- **What crosses is small:** about 3.7 kB out (192 prices) and 2.7 kB back
  (192 contributions, each with a cost and a value) in each exchange.
- **Several questions a round,** up to eight, halved the rounds where they
  were most, from 14 to 7, and saved about 12 percent of the time there, and
  little elsewhere.
- **The finish is the hard part,** as it is in the product: a point that
  passes the strict [check](../glossary.md#point-check) of every row at 1e-9.
  On 22 of the prototype's root models, each solved once by every method of
  cuOpt 26.08.00 and 26.10.1 with an RTX 5090, PDLP at 1e-9 passed 14 and 16
  of 22 from nothing (median 20.2 and 19.5 s), and 17 of 22 with both from the
  point of the model before (median 10.6 and 8.4 s); every miss ran to the
  300 s limit. 26.10.1's dual simplex passed all 22, more slowly than HiGHS on
  every one (1.03 to 8.73 times, median 2.61). Within a document, an exact
  engine restarted from its last basis takes seconds: in the loop below its 96
  restarts averaged 14.6 s against 62.6 s cold, and on fifteen models solved
  both ways a cold solve took 3 to 921 times as long (median 29). A restart
  can be the slower: the
  revision with coordinator 8 hidden took 53.1 s from the initial submission's
  basis and 39.4 s cold, and in the first runs a kept basis took 349 to 607 s
  where a cold start took 68 to 78 s. The lesson for the product's design is
  to refine or confirm the point, and not to tune a tolerance.

**Two and four hidden coordinators at once.**

- **It is still right.** On small models every case reached the known answer:
  362 of 362 runs, with every pair of the 16 coordinators hidden at 64
  devices, drawn sets of four, and drawn pairs and fours at 256 devices, each
  with the exact engine and with the GPU at the root. With one coordinator
  hidden, it gave the values of the prototype that hides one.
- **At 4,096 devices every run certified:** three pairs and two sets of four,
  the initial submission and then the revision from the kept state, with the
  exact engine at the root and then with the GPU. None reached a limit, and
  every whole-model check passed.
- **With the RTX 5070,** the exact engine at the root and then the GPU (the
  coordinators hidden, by their numbers; each member's own figure, hidden
  alone, in parentheses). The GPU block's seconds are not quoted: a speed
  check of its host moved by 22 percent while it ran.

  | coordinators hidden | initial submission: rounds | seconds in all | rounds, GPU at the root |
  |---|---|---|---|
  | 0+8 | 10 (5, 10) | 529.3 (222.1, 256.1) | 12 (3, 7) |
  | 8+2 | 12 (10, 11) | 430.6 (256.1, 234.2) | 11 (7, 13) |
  | 2+14 | 13 (11, 11) | 720.6 (234.2, 341.4) | 13 (13, 12) |
  | 0+4+8+12 | 12 (5, 10, 10, 10) | 435.5 (222.1, 218.0, 256.1, 220.7) | 12 (3, 10, 7, 9) |
  | 0+2+8+14 | 19 (5, 11, 10, 11) | 571.5 (222.1, 234.2, 256.1, 341.4) | 14 (3, 13, 7, 12) |

  | coordinators hidden | revision from the kept state: rounds | seconds in all | seconds from the root's first solve | rounds, GPU at the root |
  |---|---|---|---|---|
  | 0+8 | 2 (5, 1) | 268.4 (274.4, 74.0) | 156.2 (189.1, 72.4) | 5 (3, 2) |
  | 8+2 | 5 (1, 5) | 419.3 (74.0, 422.5) | 191.1 (72.4, 206.9) | 10 (2, 3) |
  | 2+14 | 6 (5, 5) | 467.4 (422.5, 131.1) | 230.2 (206.9, 129.6) | 7 (3, 5) |
  | 0+4+8+12 | 4 (5, 1, 1, 5) | 279.5 (274.4, 100.0, 74.0, 109.4) | 176.6 (189.1, 98.5, 72.4, 107.9) | 6 (3, 2, 2, 5) |
  | 0+2+8+14 | 13 (5, 5, 1, 5) | 814.4 (274.4, 422.5, 74.0, 131.1) | 454.7 (189.1, 206.9, 72.4, 129.6) | 13 (3, 3, 2, 5) |

- **The rounds do not add up.** A set's rounds lay nearer those of its hardest
  member than their sum in 14 of 20 submissions, and for the initial
  submission in 9 of 10.
- **The seconds do grow, and the cause is the root, not the exchange.** With
  the exact engine at the root the initial submission took 431 to 721 s for a
  set, against 218 to 341 s for a member alone. The root's own solves were
  94.5 to 99.0 percent of the seconds. A round did not get cheaper as the
  root's model shrank (about 249,000 rows with one hidden, 231,000 with two,
  and 198,000 with four): the root's cold solves were slower in the sets, 132
  to 352 s against 68 to 93 s, and the cause is untested. The questions,
  asked at the same time, cost the root's clock 0.11 to 0.17 s a round.
- **A revision from the kept state is cheaper once the root solves,** in 9 of
  10 set runs, at 0.26 to 0.84 of the initial submission's seconds. Counted in
  all, it was cheaper in 6 of 10: where the revision changed a hidden
  coordinator's model, pricing its kept plans again took 102 to 359 s before
  the root's first solve.

**The whole loop on the RTX 5090.** Four cases (coordinator 8 hidden, a
middle one; coordinator 2, a hard one; 8+2; and 0+4+8+12), each as the initial
submission and as the revision from the kept state, under three arrangements of
the root with both cuOpt versions: 48 runs, the hidden coordinators on a
second host. HiGHS alone; the GPU's loose solves (PDLP at 1e-4), then HiGHS;
and those loose solves with the version's best finish (PDLP at 1e-9 on
26.08.00, the dual simplex on 26.10.1), HiGHS answering where a finish is not
admitted. All 48 certified, and every final point passed the whole-model
check. Each submission's seconds, the soonest in bold:

| hidden, submission | 26.08.00: HiGHS alone / GPU, then HiGHS / GPU, its finish | 26.10.1: the same |
|---|---|---|
| 8, first | 205.2 / **110.6** / 141.6 | 207.1 / **131.6** / 1,372.3 |
| 8, revision | 54.6 / 45.6 / **19.6** | 55.8 / **51.2** / 410.9 |
| 2, first | **189.3** / 325.6 / 785.4 | **190.1** / 335.3 / 1,268.5 |
| 2, revision | 366.5 / 440.9 / **343.8** | **368.9** / 616.8 / 776.0 |
| 8+2, first | 352.4 / **323.4** / 505.7 | **349.9** / 368.2 / 1,141.9 |
| 8+2, revision | 371.2 / 486.7 / **319.0** | **370.4** / 489.3 / 920.6 |
| 0+4+8+12, first | 365.8 / 369.6 / **258.5** | 366.3 / **346.0** / 1,481.3 |
| 0+4+8+12, revision | 237.8 / 328.1 / **129.9** | **234.4** / 283.9 / 553.8 |
| all eight | **2,142.8** / 2,430.4 / 2,503.7 | **2,142.9** / 2,622.3 / 7,925.3 |

- **The revision:** on 26.08.00 the GPU with PDLP at 1e-9 as its last step
  was the soonest in all four cases, by 7 to 132 percent; on 26.10.1, HiGHS
  alone in three. For the initial submission the soonest differs by case.
- **HiGHS alone is the soonest in the sum because it restarts** from its last
  basis after an initial submission's first 2 to 4 rounds, and the revision from
  the initial submission's; the GPU arrangements start it cold once in every
  submission, at a later round, where that solve took 129 and 144 s on average
  against 63 s.
- **The dual simplex of 26.10.1 as the last step** was never the soonest (2.1
  to 10.4 times the soonest) and took 5,476.2 of its arrangement's 7,925.3 s,
  1,800.4 in six solves cut at the 300 s limit. It takes no start, and it spent
  52 to 65 percent of each solve cleaning up a perturbation of the costs that
  follows the largest cost, here the 10,000 of the prototype's own artificial
  columns: about thirty times the one on the product's own root model, where
  the cleanup took 1.0 s ([The GPU in the
  solution](../gpu.md#every-method-of-the-gpu-engine-on-the-roots-own-model)).
  Whether a smaller cost shortens it was not tested.
- **The runs repeat:** HiGHS alone took the same path with both versions, with
  the same objective and iterations round by round, and eight earlier
  documents came back round for round, PDLP's included, with seconds within
  -0.4 to +1.2 percent.

**What this shows, and what it does not.**

- **It shows** that a root which gathers what it can see reaches certified
  answers with one, two, and four models withheld, on a tree where pricing
  every coordinator from nothing reaches none; that hiding more coordinators
  adds few rounds; and that only prices and plans cross, a few kilobytes an
  exchange. The rounds of every certified run with one question a round and
  any root engine (one run of each; the hidden coordinators as separate
  processes, on a second machine in the RTX 5090 runs):

  | coordinators hidden | runs, each one submission solved once | the initial submission | the revision from the kept state |
  |---|---|---|---|
  | one | 147, each of the 16 in turn | 3 to 15 | 1 to 9 |
  | two | 24: 0+8, 8+2, 2+14 | 10 to 13 | 2 to 10 |
  | four | 20: 0+4+8+12, 0+2+8+14 | 8 to 19 | 4 to 13 |

  Twelve runs of the prototype's first two versions did not certify, and each
  of their cases certified under a later version; they are left out, and so
  are the runs with several questions a round.
- **The root's share of the time,** with the RTX 5090 (60 runs of 8, 2, 8+2,
  and 0+4+8+12): 76 to 98 percent of the initial submission (median 89) and 17
  to 99 percent of the revision (median 63). Most of the rest of a revision is
  the hidden coordinators pricing their earlier plans again, on the second
  machine (0.1 to 270 s); without it, the root's share was 87 to 99 percent in
  the whole loop's 48 runs.
- **It does not show that the product does this.** No product code was
  written or run, nor the product with cuOpt 26.10.1. It is one family of
  models at one size, one run each, with five chosen sets. Integer documents
  and the 8,192-device tree were not tried. The seconds with several
  coordinators hidden come from the RTX 5070 for all five sets and from the
  RTX 5090 for 8+2 and 0+4+8+12.
- **What to cut next (design):** the root's cold solve after its model
  changes shape, and the pricing again of kept plans after a revision.

### A guarantee in place of a model

Everything in this section is **open**.

A coordinator whose model cannot be gathered could state in advance what it
guarantees: for any use of the shared resources within stated ranges, it
delivers a stated output at no more than a stated cost. (In the design of
component systems, such a statement is called an assume-guarantee contract.)
Its parent would optimize over the guarantee, and no row, bound, or column of
the coordinator's model would cross. In [Coordinators that ship no
model](#coordinators-that-ship-no-model), the root learns a hidden coordinator
one plan at a time. A guarantee would give the root a set of plans before the
first question.

A guarantee would serve a coordinator that belongs to another owner, a subtree
whose model is too large to gather, a child that cannot always be reached, and
a child that is not a linear or mixed-integer program, such as a simulator.

A guarantee states which plans are feasible. It does not state that no cheaper
plan exists. An answer that rests on guarantees alone could therefore not
carry the word `proven`, and the result's [`contract`
field](../glossary.md#the-contract) would name the guarantees. The first thing
to find out is how far such an answer lies from the bound that one exact
priced question to each such child would give, as in the design above.

### Local data updates at a node

Planned as the first work after the pre-release, and not built (design).

**The aim.** A program beside a subproblem, or beside a master below the
root, changes that node's data directly, a demand, a capacity, or a cost, with
no document sent through the deployment. Today a program at a node cannot
change that node's data: every change is a document sent to the deployment,
an update or a whole submission
([Re-optimization](../guide/re-optimization.md)).

**What exists.** Every model a master ships upward carries a stamp, the
document's revision with a count of its own. A confirmation asked over an
older stamp is declined, and the parent then forgets that child's model, asks
it again, and, where the decline answers a [slice](../glossary.md#slice) or a
plan, takes its first step again. All three are always on. And a node
writes a change of costs, bounds, or right-hand sides into the model it holds,
in place, with no compile.

**What is missing.**

- A stamp on price replies. Today a reply carries none, so a master cannot
  tell from it that the child's model moved.
- A way to refresh the copy of a leaf that its master compiled. A leaf's model
  is never gathered: its master compiles the leaf's block itself, from the
  document's data.
- A way to keep the next submission from writing the old data back. A
  submission hands every service the document's own module.
- Something that starts the solve. Today only a submission does, and `start`
  is refused after an update.

**The smallest form.** At a master below the root only, whose parent gathers
its model; changes of costs, bounds, and right-hand sides only; applied by the
node's own step that writes a change in place. The node moves its stamp and
drops its assembled model, and its parent finds the change at its next
confirmation and asks that one child again.

### Models owned by the nodes

Today a document describes a coordinator's capacity twice, in the
coordinator's own model and in its parent's copy of it, and a parent's view of
a child is written by hand, not derived ([Known
issues](../known-issues.md#a-capacity-written-in-one-place-only)). A design in
which each node owns its model rests on three obligations (design):

1. **One declaration.** Every shared quantity is declared once, by its owner.
   A parent's view of it is derived from the model the child ships.
2. **A checked interface.** What a parent assumes about a child must follow
   from the child's model. A row of the parent's copy that does not follow
   would be refused with a message, where today the disagreement is not
   reported.
3. **Equality with a reference.** The gathered model equals the model a single
   file would give: by test against an independent compile of the whole model
   at small sizes, and at scale by the rule that every row and column has one
   owner.

The path is staged: first derive the root's copies from the children's
models, or refuse a document whose copies disagree; then let nodes declare
their interfaces and generate the parent's copies; then authoring tools, so
that a user edits one place (design).

**Gather one level deeper.** Today the root gathers the coordinators' compiled
models, and each coordinator compiles its own model of its subtree from
source. If a coordinator gathered its leaves' compiled models in the same way,
the longest compile would be a leaf's, and a first submission, which is mostly
compilation, would be shorter. It needs a coordinator's model to be exactly its
leaves' models and its own rows: the first and third obligations above
(design).

### Compiling and revising

- **Keep compiled models between stand-ups,** by a checksum of what they were
  compiled from. Today every stand-up compiles again
  ([Compilation](../guide/compilation.md#what-the-initial-submission-costs))
  (design).
- **Patch a change of coefficients where the structure is unchanged.** Today
  such a change compiles again ([Known
  issues](../known-issues.md#a-change-that-compiles-again)) (design).
- **Profile the compiler statement by statement** on a tree of 1,024 devices,
  to confirm why one large file compiles so slowly (open).
- **Compile the whole model with a second modeling tool** at 4,096 devices, to
  settle how much of one file's compile time is Zimpl's own (open).
- **A better start after a close.** Where [the step after round
  zero](../glossary.md#the-step-after-round-zero) closed on the exact point,
  start the next solve from that point with its prices; or refine an admitted
  point before keeping it ([Known
  issues](../known-issues.md#after-a-close-a-poor-starting-point)) (design).
- **Send only the changed values.** A changed revision carries each data file
  it changes whole. Sending only the changed values is designed and not built
  (design).
- **Move only what changed at a revision.** In this pre-release every revision
  gathers every model again, and each master below the root starts its solve
  anew. [What a later release should do](../model-gathering/index.md#what-a-later-release-should-do-design)
  gives the steps by which a later release would move only what changed (design).

### Proof and the contract

- **One measure of a point's miss at every level.** Today each level checks a
  point in its own way ([confirmation](../glossary.md#confirmation)). One
  residual measure, the same at every level, with each engine run to half of
  it, would let a point the root admits pass every coordinator's own check. A
  second, looser grade of contract can be offered only after that (design).
- **An exportable certificate:** the admitted point, the children's prices,
  and the bound, so that a third party can check a word without the product
  (design).
- **A word of `infeasible` from the root's exact engine,** confirmed by the
  children. Today nothing ends a campaign on the root's finding that the
  gathered model is infeasible ([Known
  issues](../known-issues.md#an-infeasible-revision)) (design).
- **A bound rounded outward.** The bound from the children's prices sums their
  engines' optima in double precision ([Known
  issues](../known-issues.md#what-a-proof-takes-on-trust)). Safe bounds, in
  the manner of Neumaier and Shcherbina, would bound that rounding (design).
- **Engines that read a stop,** so that a stop need not wait for the engine's
  call in flight ([Known
  issues](../known-issues.md#a-stop-waits-for-the-round-in-flight)) (design).
- **Exact dual repair on free columns.** Removing a free column's residual
  reduced cost exactly, by adjusting the dual of an equality row the column
  appears in, in exact arithmetic. It would replace the implied bounds that a
  proof takes from a child's rows ([Reading an
  answer](../guide/reading-an-answer.md#what-a-proof-takes-on-trust)) (design).

### Engines, the GPU, and the network

- **An engine portfolio at an integer root.** Whether the size of a gathered
  integer model should choose its engine is open. A portfolio would be the
  better answer: CBC under its time cap, and the GPU's incumbent taken the
  moment the cap is hit, since the GPU otherwise sits idle at the root (open).
- **The GPU's further roles** are on [The GPU in the solution](../gpu.md),
  parts [C](../gpu.md#c-designed-not-measured-where-the-gpu-could-pay) and
  [D](../gpu.md#d-open-what-would-settle-the-questions-above): rounds where a
  model cannot be gathered, GPU heuristics as a source of columns for integer
  and routing blocks, scoring a pool of retained columns, and a learned
  proposer.
- **An explicit address for OpenDDS's built-in-topic transport,** the
  transport that carries OpenDDS's own bookkeeping about the processes, as the
  product's own transport has one, so that no host's file of names needs
  changing ([The
  network](../getting-started/network.md#names-for-every-address-of-a-host))
  (design). Whether the OpenDDS the product is built against honors its option
  for that address, `DCPSBitTransportIPAddress`, is open.

### The test suite

The [Test index](../quality/tests/index.md#where-the-suite-is-thin) says where the suite
is thin. What
would add to it, in order:

1. A coverage measurement of the [fast suite](../glossary.md#fast-suite) and
   of a chosen set of [lanes](../glossary.md#lane), on a build made for it,
   which lists the branches no test reaches (design).
2. A lane that runs an integer document under the application contract and
   requires that no `PF_SEEDS_CLOSE` record is written ([Known
   issues](../known-issues.md#an-integer-document-under-the-application-contract))
   (design).
3. A nightly tier at scale: two or three runs at 4,096 devices, each an initial
   submission and a short sequence of revisions on each root engine, with the
   answers compared against stored direct solves (design).
4. A second family of models, of the kinds that decompose by nature:
   multi-commodity network flow, two-stage stochastic programs, generalized
   assignment, and cutting stock. None has been tried (open).
5. Lanes of random consistent revisions of a small tree, with fixed seeds,
   each answer compared with a direct exact solve (design).
6. The whole suite under the sanitizer builds, on a schedule (design).
7. A tool that takes each clause of a rule out alone and checks that some test
   then fails, kept in the repository and run over every rule of the contract
   (design).
8. A scheduled run of the whole suite on one machine (design).

## The consolidated ledger

The remaining items are grouped by the area they belong to. Each is named as
owed, deferred, or unbuilt.

### Engines

The engine seam, the one interface behind which every solver is called,
dispatches per binding, and the near-term work is mostly about making its
refusals derivable rather than restated.

- **Measure the NVIDIA cuOpt dual orientation** against the hand-computed
  instance the cut algebra is checked against, as HiGHS's is measured. Until that exists, one
  row-negation rule stays a labeled hypothesis at three sites.
- **Capability-driven refusal, generally.** Today one refusal, for dual rays,
  is derived from a declared capability. Several of cuOpt's refusals could be
  derived from its declared capabilities rather than restated by name.
- **A test that capabilities agree with implementations**, asserting that every
  registered engine's declared LP and MIP support agrees with whether the
  corresponding operation is actually overridden.
- **Reaching DIP's own choice of integer solver.** DIP selects it internally and
  a binding's engine setting cannot reach it, which is why a price master
  accepts only the DIP engine. Reaching it would make the price master a
  dispatch site like the other roles; the larger version of the same idea
is a native column-generation master, which would make a price master an
  engine question rather than a coordinator question at all.
- **A routing adapter.** cuOpt's routing solver is a different problem class
  with a different interface, and there is no seam site for it today.
- **Dual rays from more engines.** Each additional ray-capable engine widens
  what a resource child may bind to without a fallback, and each one needs its
  own measurement against the cut convention.
- **A remote mode.** The cuOpt adapter is in-process only.
- **Multi-GPU.** The current probe answers "is there a device", not how many and
  not which, so this is a placement question as much as an engine one.
- **Warm start behind the seam.** Behind the engine seam, one site keeps its
  solver from one solve to the next: the Benders LP master holds one solver
  across its loop and solves again after the first round through `clp`, so a
  long loop does not pay for a cold solve each time. Every other call through
  the seam starts cold. `cbc`, `symphony`, and `highs` report no warm start
  (cbc hands back no owned interface at all, which is the fresh-instance
  rule), and `cuopt` accepts the flag and does not use it. The root's solve of
  its gathered model is not a call through the seam, and it is warm already:
  the root keeps that model and its engine across revisions and starts the
  next solve from the last one's basis or point
  ([Re-optimization](../guide/re-optimization.md#what-the-root-keeps-from-one-solve-to-the-next)).
  Widening a warm start past those two sites means holding solver state
  across rounds where nothing does, which is a design decision rather than a
  setting.

### Workbench

Highest first: **a background campaign**,
which unblocks status of a campaign in flight, overlap against a run
that is still running, and live streaming at once; **a live event writer**; **a second
staged master directory**, without which a nested topology cannot be spawned;
**restart policies**; **retention**; and a terminal interface over the same
verb set. A remote start under RTPS by the conductor is owed as well; today a
restart of a lost service is an operator's command (design).

A resolve-only mode of the application is also owed. There is no non-perturbing
registry probe short of a submission today, which is why a discovery or attach
action checks reachability on its own clock and lets the submission's own
registry query confirm per-service registration, and why the status row says
which of the two it is rather than claiming a check that was not made.

### Composition

- **Multi-cut Benders**, one epigraph per child. Aggregation is correct but
  converges more slowly at wide fan-out; the blocker is a schema decision about
  how per-child epigraphs are named and declared.
- **Recourse-cost promotion.** Nothing chooses the weight at which a [mid](../glossary.md#mid)'s
  recourse cost enters a column its parent is already paying for at its own
  prices, and the field does not exist. It is a prerequisite for the next item.
- **Resource-over-price composition:** the mirror of the mixed decomposition
  architecture that executes today. The cut a mid would return has to be
  certified against the true inner subproblem, not against a restricted master
  that merely ran out of columns. With continuous linking it is sound, and it is
  refused today because the certificate it needs is not built.
- **Deeper nested-resource trees.** Benders under Benders runs at three
  [service levels](../glossary.md#service-level), with leaves below its mid
  ([Currently implemented decomposition architectures](../getting-started/what-fits.md#the-decomposition-architectures-that-run));
  a deeper chain is sound by the same argument and has not been run.
- **Benders cut-pool warm start at a mid.** A [feasibility cut](../glossary.md#feasibility-cut) is
  objective-independent and could survive a pricing event, but only while the
  recourse models are unchanged, and nothing tracks that.
- **Control-plane parity across paradigms.** No run publishes a pause to a
  live resource-directed master, and a leaf of that path refuses a [spot update](../glossary.md#spot-update) until its parent ends the campaign ([Known
  issues](../known-issues.md#the-resource-directed-path)). The resource
  fixture's lanes stop a child, pause the root between campaigns, and apply
  updates between campaigns and while one is held ([The
  lanes](../quality/tests/lanes.md#pf_e2e_pf004b_stop_robot)).
- **A renaming of the state machine's vocabulary.** Several rows and actions of
  its transition table still have price-only names although they now serve
  resource rounds too.
- **Reporting an infeasible inner problem upward.** A mid cannot currently say
  "I cannot deliver that" to its parent ([Known
  issues](../known-issues.md#unbounded-and-infeasible-blocks)). This is the mechanism behind two of the
  known limits on [Decomposition paradigms](../architecture/decomposition.md),
  and fixing it retires both.

### Speculative farming

Farming has open questions of its own. Among them: **asynchronous mid-round
admission**, where a column that arrives while the master is still gathering is
admitted the moment it lands (out of scope for now because it changes the
master's wait discipline, which the pricing of a whole round in one call
depends on); **GPU-batched candidate solves**, collapsing a round's candidates
into one device call, which needs **child-side multi-column replies** first,
and those need a wire change because a reply carries one column today;
**feasibility leases**, so a child that has proved its block infeasible under
an allocation need not re-prove it; **disturbance cones**, a principled
replacement for a scalar perturbation parameter; and **elastic decomposition**,
varying the block partition itself as a run proceeds, which changes the graph
rather than the pricing.

Two smaller ones are worth naming because they bound what the current build
reports: no results-envelope field carries a farming stamp or a debt ledger
today (those travel as log events, and promoting one to a document field is a
contract change), and a claim skipped at an interior round is settled only if a
later round happens to make it terminal, so a run where interior claims matter
has no way to ask for them selectively.

### Reliability and observability

- **Enhanced fault handling.** A [failure policy](../glossary.md#failure-policy) resolves a missing child by
  name today, and a certify [rider](../glossary.md#rider) that never answers fails the run loudly with
  the unsettled claim named. What is owed is the layer above those two: faults
  classified by kind rather than handled at the site that meets them, recovery
  attempted before a run is abandoned where the kind allows it, and one policy
  surface over the whole [constellation](../glossary.md#constellation) rather than one parent's view of one
  child.
- **A liveliness lease** on the master's rider writer, deferred with its risk
  recorded: a writer and a reader match only where their settings of this kind
  agree, so a lease set on one side alone would not weaken the link but break
  it, and a change made only to observe the peers would stop the rider's
  messages at every endpoint of a deployment, with no warning.
- **A mid-level lane** exercising a rider across both faces of a node that is a
  child and a master at once.
- **A review of the values that the tests record and do not assert**, deciding
  for each value whether an assertion exists that would catch a regression in
  it.
- **Three tools for coverage:** a differential model generator, a latency
  metamorphic suite, and error-surface enumeration.

### Security

The build has no security layer. Nothing authenticates a caller, nothing
encrypts a payload, and nothing constrains what one registered service may ask
of another. The whole of it is unbuilt, and it is named here as one item rather
than several because the intended shape is a seam, not a mechanism. A
deployment across separate owners needs it.

- **Security plugins.** Authentication, authorization, and transport-level
  protection supplied at a declared plug-in seam rather than compiled into the
  services, so a deployment presents the scheme its own site already operates
  instead of adopting one chosen here. Unbuilt: there is no seam today, no
  default plug-in, and no refusal that names either.
- **Through the DDS standard.** Authentication and encryption on the wire can
  come through the DDS standard's security, which needs Real-Time
  Publish-Subscribe (RTPS) discovery and a User Datagram Protocol (UDP) data
  transport. The framework has the first and not the second (design).

### Integration and plug-in seams

The transport abstraction above is one instance of a wider intent, and the
engine seam is another: that the runtime's outward edges become declared
abstraction layers a deployment fills, rather than choices fixed in the service
build. The items below are direction. None of them has a seam in the tree.

- **Industrial connectivity.** Abstraction layers by which a constellation
  exchanges data with the equipment, controllers, and historians of a plant
  rather than only with its own services. Unbuilt; no adapter of this kind
  exists.
- **Additional mathematical solvers**, arriving as plug-ins. The engine seam
  itself is real and dispatches per binding (the [Engines](#engines) items
  above are its ledger), but every engine the registry answers to is named in
  the build rather than discovered at run time, so a solver arriving as a
  plug-in has nowhere to register itself.
- **Additional models of artificial intelligence**, reached at a seam of the
  same kind: a declared point
  at which a model is called while a problem is being prepared or solved.
  Nothing in the repository calls a language model today, so this is a seam that
  would have to be designed rather than one that would have to be opened.
- **Additional networking transport standards**, beyond the multi-vendor DDS
  work described above. The transport abstraction layer is where a non-DDS
  standard would attach, which makes adopting that layer the prerequisite rather
  than a parallel effort.
