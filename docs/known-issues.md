# Known issues

This page lists what this pre-release does that a user may not expect, and
where it falls short of what the other pages describe. Each issue says what
the product does and what you can do about it, and how it is known:

- **measured on the release commit:** seen in runs of this release;
- **measured on an earlier build:** seen in runs of an earlier build, and not
  run again on this release;
- **design:** a reading of this release's source, not shown by a run;
- **measured on the release's code:** seen in a run of the configuration ladder, made with the programs of the release commit ([Labels on other pages](measurements.md#labels-on-other-pages));
- **open:** not established either way.

The issues that bear on an answer come first. A page that touches one of them
links to it here.

## Answers and what they say

### The exit status and the proof word

The application's exit status follows the status word alone. An `optimal`
answer exits 0 even where a node of it says `unproven`, and its [results
document](glossary.md#results-document)'s proof word then reads `unproven` (design). Read the proof word, in
the results document or in the summary `pf run` prints, and not the exit
status: exit 0 says what the status is, and the document says what was proved
([Reading an answer](guide/reading-an-answer.md#the-exit-status)).

### Two vocabularies of proof

The results document's proof word is one of `proven`,
`proven_under_contract`, `unproven`, and `none`. A node's own `proofStatus`, in the provenance below it, is `proved` or
`unproven` (a third word, `not_applicable`, is reserved and never written)
(design). Read each in its own words: [Reading an
answer](guide/reading-an-answer.md#the-proof-word) gives both.

### Checks that only the deep gate makes

An objective that uses a sibling's columns is seen only by the [deep
gate](glossary.md#gate). A plain submission does not run it: such a model is
solved as written, and its answer can read `optimal` with the wrong objective
(design). A row that spans two children and a column declared in two blocks are
refused by the master as it sets up its model as well, with the codes the deep
gate gives, and the application exits 9 (design). Run the deep gate on every new
or changed definition, with `pf spec validate --deep` or
`pf_App --dry-run --deep`.

### A quadratic objective is dropped

An objective with a quadratic term passes both gates, and the term is dropped
without a word: the run answers the linear part. A copy of the radio station
whose objective squares each choice answered `optimal`, `proven`, at 0, where
its optimum is 7 (measured on the release commit). Keep every objective
linear ([The limits that decide whether a model fits](getting-started/what-fits.md#the-limits-that-decide-whether-a-model-fits)).

### A coordinator's objective counts for nothing

A coordinator is a master that is itself a child (a [mid](glossary.md#mid)).
Its model carries no objective of its own. Its inner objective is replaced by
the prices its parent sends, and the [agreement](glossary.md#agreement) check's
reference drops it as well, so a cost written in a coordinator's objective
changes neither the run nor the reference, and nothing refuses it or says so
(design). Do not write costs in a coordinator's objective: they are not used. A
cost that a row of the coordinator's model passes into a column that the
coordinator reports to its parent is used where its parent counts that column
in its objective, or passes it on in the same way (design). The measured
plan-selection problems carry each coordinator's costs in this way. (See [The
measured problems](measurements/problems.md#the-plan-selection-family).)

### Coefficients past six significant digits

A number written with more than six significant digits is refused, but a
coefficient the model computes, such as `1/3`, is not seen, and reaches the
engines rounded to about six digits (design). Where six digits are not enough,
scale the row so that its coefficients are exact in six: multiply a row that
holds `1/3` by 3.

### Settings that are accepted and not applied

- A definition's `solver.options` block is accepted and recorded, and no
  engine reads it; the deep gate says so in an advisory for each service's
  block, `solver.options_inert` (design). Set an engine's limits with the [configuration keys](glossary.md#configuration-key)
  ([How a configuration key is set](getting-started/what-fits.md#how-a-configuration-key-is-set)).
- `execution.convergenceTolerance` is accepted and checked, and no node
  applies it: a resource-directed master stops at its own default and says so
  in its record, `execution.option_not_applied` (design). Do not rely on it to
    end a [campaign](glossary.md#campaign) sooner or later.
- A boundary's `options.onMissingSubproblem` is checked, and then no service
  reads it: the policy for a missing child is taken from the environment
  variables `PF_SUBPROB_POLICY_<serviceId>` and `PF_MISSING_SUBPROB_POLICY`,
  and then from a default. The gate says so in a warning on every boundary that
  sets the key, `boundary.option_not_applied`; the key's value decides only
  whether a document is refused, for `substitute` on a resource boundary
  (design). Set the policy with those variables
  ([Environment variables](getting-started/what-fits.md#environment-variables)).

### A cap on pricing rounds

`execution.maxIterations` caps the root's pricing rounds, and it binds only
where the root is left to price. With the release's settings a price-directed
root whose subtree holds an integer column certifies its gathered integer
model before its first pricing round, and the campaign ends there: such a tree
reaches no cap, and ends `optimal` where a capped campaign was expected
(design; measured on the release's code, one run). A root that prices stops
after the cap or after its first phase's rounds and one more, whichever is
more: the cap is compared only in the second phase, whose first round always
runs, and `rounds` counts the rounds of both phases. Caps of 1, 1, and 2 gave
2, 3, and 3 rounds (measured on the release's code, one run). To cap a
campaign on such a tree, leave the root to price, with
`pf.oracle.placement=mids` (measured on the release's code, one run;
`frontier` and `none` leave the root to price as well, design), and read
`rounds` as the count of both phases. On the grid trees of 64 devices, a root
left to price ended with no answer ([Pricing rounds on small grid
trees](#pricing-rounds-on-small-grid-trees)).

### Pricing rounds on small grid trees

The default placement, `all`, answered every tree measured. Pricing by rounds
did not on the generated grid trees of 64 devices (measured on the release
commit, one run each, each allowed 600 s):

| [service levels](glossary.md#service-level) | `pf.oracle.placement=mids` | `pf.oracle.placement=none` |
|---|---|---|
| 3 | `unknown` after 223 rounds: a valid bound equal to the optimal value, and no solution | `iteration_limit` when the root's time ran out: a bound, and no solution |
| 4 | `error` in the root's first round | `iteration_limit` in the root's first round: a bound, and no solution |
| 5 | `error` in the root's first round | `error` when the root's time ran out, in its first round |

With `mids` at three service levels, the root reached a point of the optimal
value, and its own check refused it. At four and five service levels, a
coordinator that prices gathering coordinators answered with no column. On
the grid tree of 256 devices at three service levels, `mids` ended `optimal`
/ `proven` after 287 rounds and 151.76 s, against 6.86 s with `all`. On
these trees, keep the default placement ([Model gathering against pricing
rounds](measurements.md#model-gathering-against-pricing-rounds)).

### An integer document under the application contract

The suite runs the application contract on linear documents only: four
[lanes](glossary.md#lane), three at 1e-4 and one at 1e-9. An integer document
under the contract was sent to a GPU root in four runs, and in none was the
GPU's point admitted at the integer node: the point was refused in two, and the
engine ran to its limit in two. The [words](glossary.md#the-words) were right
(measured on the release commit). The case of an integer node whose GPU point
is admitted under the contract is reached by no test and no measurement, and
the condition that keeps [the step after round
zero](glossary.md#the-step-after-round-zero) out of it holds by a reading of
the source alone (open). Where such an answer matters, compare it with a solve
of your own.

### Where the whole-model check does not reach

The agreement check solves a definition's tree as one model beside the run
([single assembled model](glossary.md#single-assembled-model)). The assembler
refuses the trees of the generated grid family: the release refuses the suite's
256-device tree, and the route refused every size measured on an earlier build.
The check therefore does not reach those trees, and [Reading an
answer](guide/reading-an-answer.md#the-whole-model-check-and-where-it-does-not-reach)
says what stands in for it there. The check has four edges more:

- It loses an indexed resource-directed coupling, an element of an indexed
  parent variable bound to a child's, and then reports a disagreement that is
    not one, never an agreement that is not one (design). Where it reports a
  disagreement on such a model, compare the answer with a solve of your own.
- It names a child's data file `s<id>_<name>`, and an authored data file of
    that very name is taken in its place (design). Avoid data files so named
  where `--monolith` or `--agree` is used.
- `run_document.sh --agree` prints `RESULT: PASS (agree=skip)` for a document
  the deep gate refuses (design), including one it refuses only on the advisory
  `coverage.unproven_shape`, a decomposition architecture or an engine that no
  lane has run: a resource master's engine in two configurations of the ladder,
  and a tree of four levels in two more (measured on the release's code, one
  run). The agreement was not checked. Read the word in parentheses.
- For an integer document with a [mid](glossary.md#mid), Zimpl may refuse the assembled model at
  a mid's coupling row, as it does for 17 of the ladder's 19 integer
  configurations with a mid (measured on the release's code, one run). The
  check then has no value: it prints `agree=no` with the reason that the
  helper gave no value, and the lane's last line reads `RESULT: FAIL`, though
  the run's answer may be right. Read the reason before the word, and check
  such an answer against a value of your own.

### What a proof takes on trust

Four things a proof uses are taken as their source declares them; [Reading an
answer](guide/reading-an-answer.md#what-a-proof-takes-on-trust) lists them.
Three consequences stand (design):

- The bounds a proof takes from a child's rows are not confirmed when the plan
  executes. Confirming them with the child is designed and not built.
- The bound from the children's prices sums, in double precision, each child's
  optimum as its engine reports it at the engine's tolerances. It is a bound in
  exact arithmetic over those optima, not a bound rounded outward.
- A price reply carries no stamp of the child's model's revision. The stamp is
  checked when a [slice](glossary.md#slice), a plan, or a candidate is
  confirmed, so a child's model that changes after a campaign's last
  confirmation is not noticed by that campaign.

They ask nothing of you in a normal run: they say what a `proven` rests on.

### What the readers take as written

The code that reads a results document takes the envelope's objective, bound,
gap, and words to agree, and does not check them; the code that reads a child's
shipped model, and the code that reads the compiler's table of pricing columns,
take their input to be the product's own encoding (design). No part of the
product writes input they would misread. Do not hand them files from another
source.

### Edges of the arithmetic

These need inputs that no normal run produces (design):

- A block that a master prices in its own process drops its point's
  coordinates below 1e-8, and keeps its engine's word that the price is the
  minimum. A dropped coordinate with a large cost can then make the block's
  price an invalid bound. A leaf in a service of its own reports such a loss
  and is not affected.
- Several [point checks](glossary.md#point-check) read a bound of 1e20 or more as no bound, where another
  part of the product keeps it finite. Keep finite bounds below 1e20.
- A row that the exact sum cannot settle is refused, rightly, and the
  refusal's record names the wrong side and an activity of 0.
- On the resource-directed path, a ray's orientation is judged twice: once
  where its certifying value is computed, and again by the cut makers, which
  try the ray as delivered and negated and decide on the cut itself. It is not
  known to produce a wrong cut.
- The results collector keeps one envelope for each node, the last one heard,
  with nothing that tells an earlier inner campaign's envelope from a later
  one's: a late envelope of an earlier inner campaign could replace a node's
  current one (open).

### Unbounded and infeasible blocks

- A price block whose pricing problem has a ray ends the run with
  `solver.block_unbounded`, since no master carries rays, even where the
  linking rows bound the whole problem (design). Bound the block's columns.
- Under SYMPHONY, a leaf's unbounded block is not reported as one: the run
  ends `error`, exit 7, naming an exception of the master's fallback solve,
  where HiGHS and CBC name the unbounded block (design).
- A cuOpt price leaf that reports its block dual infeasible on an ordinary
  request is published as a proved unbounded block, and the campaign ends in a
  named error, without asking the exact engine the deployment names (design).
- A coordinator whose inner campaign proves its block empty says so, and the
  answer is `infeasible`, exit 2. A coordinator asked by its parent for what
  its inner problem cannot deliver, where its block is not empty, has no way to
  say so: it prices again, and the campaign does not end before its window
  (design). Where a campaign runs to its window with no answer, check each
  coordinator's model with a solve of your own.

### Integer nodes at round zero

An integer node closes at [round zero](glossary.md#round-zero) less often than
it could (design):

- Where the point it offers misses the strict check and only its columns'
  exact point passes, it does not close at round zero on that offer.
- With no point from its gathered integer model, it closes at round zero only
  where its master's own value meets the bound on a point the check accepted.
- A coordinator below the root closes its round zero only on its master's own
  value.

In each case the node prices on as usual, and its word is not affected:
nothing needs doing.

Whether a block's objective constant can reach a coordinator's solve of its
gathered integer model, which copies no constant and no sense, is not
established (open).

### The resource-directed path

- A converged campaign with a HiGHS master can, rarely, go on installing a cut
  it already satisfies, and end at its iteration limit as `iteration_limit` /
  `unproven` with the right objective (measured on an earlier build).
- A child takes its engine's optimal word as feasibility: its recourse point is
  not checked against its own rows at the contract's tolerance (design).
- A master row that mixes the recourse variable with a first-stage column is
  accepted, and the run ends in the named error `benders.negative_gap`
  (design). Write the recourse variable alone in its rows.
- Restarting a child during a campaign while a second submission is queued is
  not supported: the child can take up the second model and answer the first
  campaign with a cut computed on it (design). Restart a child only between
  campaigns.
- At a child, a late acknowledgment of a stop or a pause from an earlier
  campaign can end the current campaign (design).
- No run has published a pause to a live resource-directed master, and a leaf
  of that path refuses a [spot update](glossary.md#spot-update) until its parent ends the campaign
  (design). On that path, send a spot update after the campaign ends, and
  do not count on a pause.
- The deep gate and the agreement check cannot read a resource-directed tree
  nested in another, and the deep gate refuses query placements (design).
- A resource-directed root whose first cut master is unbounded ends `unknown`,
  exit 7, whether or not the problem is bounded: before its children's cuts
  reach it, the master's columns are bounded only by its own rows, and an
  unbounded relaxation proves nothing about the problem. The diagnostics say
  so: the cut master was unbounded before its cuts bounded it (design). A
  resource-directed model therefore never ends `unbounded`, and the release
  does not tell an unbounded model from a bounded one in this case. Bound every
  column the master allocates in the master's own model, with a bound the
  problem implies.

## Revisions

### After a close, a poor starting point

After any close at round zero, the root keeps the point of its last GPU
answer as the start of the next revision's solve. From that start the GPU's
answer to a data revision can miss the contract on a few rows, or not end
within its time limit. The root then solves cold, and where that answer is
refused or late too, the exact engine answers: the word is `proven`, and the
time is the exact engine's, many minutes at 4,096 and 8,192 devices (measured
on the release commit; [Re-optimization](guide/re-optimization.md#after-a-close-a-poor-starting-point)
gives the runs). A price change at 4,096 devices took 843.4 s after a close,
where the same document sent after the initial submission took 29.90 s (the
latter measured on an earlier build), and the same change at 8,192 devices
took 1,691.8 s (measured on the release commit).
`pf.oracle.root_warm=exact` starts the GPU cold at every
revision, which leaves the kept point out and has costs of its own
([Re-optimization](guide/re-optimization.md#what-the-root-keeps-from-one-solve-to-the-next)).

### A GPU point refused, or a GPU solve too slow

A GPU point that the check refuses is followed by the exact engine's solve,
bounded by its own limit. Where that GPU solve started from the last answer's
point, a cold solve on the GPU comes first, and the exact engine's solve
follows where that point is refused or late too. Where the GPU engine cannot
reach the tolerance on a revision's model within its limit, the revision pays
that limit and then the exact engine's
whole solve (measured on the release commit; [The GPU in the
solution](gpu.md#the-contract-did-its-job)). The limit is
`pf.oracle.engine_s`, 300 s for a GPU solve where it is not set: a lower limit
hands a slow revision to the exact engine sooner. cuOpt is asked for the tolerance
on each constraint, absolute and relative, while the contract admits a row
within the tolerance times the larger of 1 and its side: the two differ by up
to a factor of two at a side of 1, and the contract decides (design). The GPU
serialization lock waits without a deadline, and where its file cannot be
opened the solve goes ahead without it (design).

### A capacity written in one place only

A coordinator's capacity appears in its own model and in the root's copy of it,
the rows that stand in for that coordinator in the root's own model. The two
are separate resources of the document, so an update, or a revision submitted
whole, must change both. Nothing refuses one that changes only one of them, and
it makes the document inconsistent: of 8 submissions of such documents, 6
reached no answer before the run was stopped (at 4,096 devices the stop's
answer read `halted` / `none`), and 2 were answered by the root's exact engine,
and nothing in the product reports the disagreement (measured on the release
commit). Change a capacity in both places
([Re-optimization](guide/re-optimization.md#a-capacity-written-in-one-place-only)).
The same holds wherever a parent holds a copy of a master below it. A leaf's
block inside its master needs nothing more: the master compiles it from the
same data resource as the leaf, so one change reaches both.

### An infeasible revision

A revision whose model has no feasible point gets at best an answer whose proof
word is `none`, and at scale no answer: the root's exact engine finds the
[gathered model](glossary.md#the-gathered-model) infeasible, and nothing ends
the campaign on that answer (measured on the release commit, and on an earlier
build at 4,096 devices;
[Re-optimization](guide/re-optimization.md#an-infeasible-revision)). Check a
revision that tightens capacities or demands against a solve of your own before
you send it.

### A change that compiles again

A revision that changes a coefficient or the model's structure compiles again,
and the root drops what it kept and solves cold, as it does an initial
submission (design). Where you can, express a change as costs, column bounds, or
right-hand sides, which are written into the models with no compile
([Compilation](guide/compilation.md)).

### An update replaces a whole data resource

An update cannot name one value inside a data file. A change of a model or of
data names one model's text or one data resource, whole, so a change of one
number replaces the file, or the inline text, that holds it (design). Each
node then works out which of the values it reads moved, and writes those into
the model it holds.

### `start` after an update

The control message `start` reruns the last solve, and after an update it is
refused (design). Sent against the update's [topology
file](glossary.md#topology-file), the client refuses it before anything is
sent, exit 4 with `command.start_after_update`; sent against the submission's
own, the root records the same code and solves nothing. Submit the definition
the update wrote out beside its topology file: that submission solves the new
revision.

### An update the services refuse

`pf_App --update` exits 0 when the services refuse the update: exit 0 says
that the update was distributed, not that every service took it up (design).
Read the services' own records to see which of them took it up. A
resource-directed leaf refuses an update until its parent has ended the
campaign it serves, and a campaign that ends normally sends it no such signal
(`PF_UPDATE refused ... reason=resource_campaign_not_ended`). Submit the
definition the update wrote out: that submission hands the leaf the revision.

### A late adoption record

After a spot update, an unchanged child whose record of adoption arrives
after its coordinator has adopted the update is never counted as ready, and its
block waits out the readiness window (design). The window bounds that wait:
[A child lost before its first status](#a-child-lost-before-its-first-status)
says how it is set.

## Stopping, pausing, and losing a service

### A stop waits for the round in flight

A stop takes effect at the head of the root's next pricing round, not at once:
the round in flight runs to its end first, and under pricing rounds in which
every child prices exactly that includes the root's exact solve of its master
and its children's pricing. A stop sent during such rounds took 90, 95, and 204
s to end a 4,096-device campaign, and did not end an 8,192-device campaign
within 300 s in three runs (measured on the release commit). No engine reads a
stop, so a stop waits for the engine's call to return (design). The stop is
still the clean way to end a campaign: send it, and wait for the `halted`
answer ([Pause, resume, stop, and related
commands](guide/pause-resume.md#stopped)).

### The halted answer's count of rounds

A stop's `halted` answer names the round at whose head the campaign ended, as
the envelope counts it, and in parentheses the rounds completed. On a root over
several coordinators the count in parentheses is the count of price
publications instead: a campaign of 16 coordinators stopped after 9 rounds read
`pricing round 10 (176 rounds completed)`, where 176 is 16 coordinators times
11 (measured on the release commit). Read the count in parentheses as price
publications.

### Stopping every service at once

Told to stop all at once in the middle of a campaign, most services of a large
run crash in the transport library while it shuts down (measured on an earlier
build). End the campaign with a stop first, and stop the services after its
`halted` answer: every service then exits normally.

### The transport library's own shutdown

After a campaign that lost a peer, the transport library can fault while it
shuts down. The exit status is decided before that shutdown begins, the
shutdown runs under a limit, and after a campaign that lost a peer the
application skips it and says so on its departure record. A `PF_EXIT` record
that names `outcome=signal` or `limit_reached` after a service's results is the
library's shutdown, not the solve's (measured on an earlier build).

### A child lost before its first status

A master learns of a child from the child's own status messages. A child lost
before the master ever learned of it is not seen as lost: it is named only by
the readiness window (`pf.hosting.ready_timeout_s`, 1,200 s by default, or a
master's own `limits.readinessSeconds`), and costs that whole window (design).
A shorter window names such a child sooner; set it to what your tree needs to
stand up.

### A lost service is not recovered

PlasticFog does not checkpoint a solve and recover it after a service is lost:
a lost child is resolved by its parent's [failure policy](glossary.md#failure-policy), and an answer that
then rests on a [stand-in](glossary.md#stand-in) says so (design). Give each
child the failure policy its block can bear, and read the answer's words: an
answer that rests on a stand-in is never `optimal`.

### A lost status message

A status message that a master did not receive is counted only in total, as
the transport's count of lost samples (`SAMPLE_LOST`), and not for each writer
(design). The count says that messages were lost, not whose, and nothing in
a run's settings changes that.

### A stopped node marked paused

After a pause and then a stop, a stopped node can stay marked paused in the
[topology file](glossary.md#topology-file) (design). The node is stopped; the
file's mark is stale.

### An exception from cuOpt at a child's pricing

An exception that cuOpt throws while a child prices is caught only by the
child's outermost handler: the child's command ends with a failure record and
no reply to the price request (design). Nothing in a run's settings changes
it. Where a child's log shows such a failure beside a cuOpt solve, report it
with that log ([Reporting a problem](#reporting-a-problem)).

## Large trees

### Pricing rounds alone reach no answer

On the generated trees of 4,096 and 8,192 devices, a campaign that has to reach
its word through pricing rounds alone reached none. With cuOpt at the root and
no application contract, the root cannot admit cuOpt's point, and its answer
has to come from pricing rounds in which every child prices exactly. No answer
came before the time limit at 4,096 devices, where the run was then stopped and
its answer read `halted` / `none`, or before the memory limit at 8,192, in one
run at each size (measured on the release commit). With the root not solving
its gathered model, no run reached an answer, and the coordinators' memory grew
in such rounds and was not given back (measured on an earlier build). On these
trees run the GPU root under the application contract,
`pf.oracle.point_contract` with `pf.contract.row_tol`, or HiGHS at the root
([The GPU in the solution](gpu.md#the-words-are-the-other-half-of-the-result)).

### A coordinator that lacks a child's model

A coordinator that lacks the model of one of its child coordinators does not
use model gathering. It prices all its children by plain column generation, and
declines its own parent's request for its model, so no coordinator above it
uses model gathering either (design). Its answer is checked as every answer is,
and comes by pricing rounds, which on large trees may reach no answer. A design
for this case, and what a prototype outside the product showed of it, are under
[Coordinators that ship no
model](roadmap/index.md#coordinators-that-ship-no-model).

### A start-up that does not recover

A start-up can fail: one batch of services is launched and never registers with the [Register](glossary.md#the-register), the run ends with no results, and nothing
launches that batch again. It was seen once in a lane, which passed when run
again, and its cause is not established (open). Stop the services and start
them again.

### A client refused at its check of connections

On a [constellation](glossary.md#constellation) of 4,096 devices on one host, a client that submits to the
running services can be refused at its own check of its connections, when one
coordinator's results writer never matches it: the submission ends
`transport.results_unmatched`, exit 13, with nothing published (measured on an
earlier build). The client is told. Send the submission again.

## The network and the hosts

### Nothing on the wire is authenticated

The default discovery joins a multicast group and binds UDP on every
interface, and each service's data port listens on every interface, with no
authentication (design). Two constellations on one Data Distribution Service (DDS) domain find each other
and mix their runs. Run PlasticFog on a network you trust, and give each
constellation a domain of its own. Under the Real-Time Publish-Subscribe (RTPS) form of discovery, the port
numbers of adjacent domains overlap, with an effect not measured: leave a gap of at least two
between the domains of constellations on one host (design).

### The conductor starts no remote service under RTPS

A deployment the [conductor](glossary.md#conductor) starts on a second host runs
under the repository form of discovery only: the conductor does not start a
remote service under RTPS, the form that suits two hosts (design). Across
hosts, deploy in the repository form, or start the services with the test
harness and a [host map](glossary.md#host-map), as the measured two-host runs
were started ([The network](getting-started/network.md#the-two-forms-of-discovery)).

### RTPS on one host

On one host, RTPS with multicast discovery stands up slowly. A tree of 97
services gave no run under it in eleven attempts: in 8 it did not stand up
within the harness's 180 s, and in 3 it stood up in 345 to 348 s and the
application gave up when the [Register](glossary.md#the-register) did not
answer it within 30 s. The same tree stood up in the repository form; one host
with unicast peers is untested at that size. In an environment that shares its
machine's network, as a container with host networking does, multicast RTPS
stood up far more slowly than the repository form in one run (measured on an
earlier build). On one host, use the repository form ([The
network](getting-started/network.md#the-two-forms-of-discovery)).

### A host's names

Every PlasticFog process looks up its host's fully qualified name as it starts,
and the services look up the host's addresses. Where an address has no name in
`/etc/hosts` and the name service answers slowly, every start waits for it, and
the suites fail on registrations that time out. A host with no fully qualified
name makes every process say so in its error stream (measured on an earlier
build). [The network](getting-started/network.md#names-for-every-address-of-a-host)
gives the remedy.

### A reconnect at start-up on one host

A leaf's connection to its host's own network address can be reset and made
again while a run starts. It was once seen to delay a start, and in later runs
cost no measurable time (measured on an earlier build). Nothing needs doing.

## The workbench and its commands

### `pf spec validate` and its exit status

`pf spec validate` exits 0 with either verdict. The verdict is the first word
it prints, `VALID` or `REFUSED`: a script must read the word, not the exit
status. With `--deep`, the line under the verdict still names
`pf_App --dry-run` as its authority, although the deep gate has run (measured
on the release commit).

### `pf spec validate --deep` and the advisories

The report of `pf spec validate --deep` lifts the dry run's error and warning
lines and not its advisories, so a `coverage.unproven_shape` advisory never
shows there. It also lifts any line of a model that holds the letters `refus`,
comments included (measured on the release commit). Run
`pf_App --dry-run --deep` to see the advisories
([Workflow overview](guide/workflow.md#what-a-refusal-is-not)).

### A conductor busy with a validation

While a validation runs, up to two minutes, the conductor answers nothing
else: a status, a log request, a stop, or a pause for a campaign in flight, and
a second validation all wait for it (design). Do not validate while a campaign
you may need to stop is running. A conductor started without `--app-dir`
refuses `pf spec validate` (`no staged constellation to submit against`),
although a validation submits nothing (design): start the conductor with
`--app-dir` to validate.

### A bare profile name

`pf deploy plan` and `pf deploy start` refuse a bare profile name, `local`
included, although their usage offers one: `pf` takes the name as a file in
the current directory, and the conductor refuses it as missing (measured on the
release commit). Give the profile's path
([Workbench reference](guide/workbench.md#pf-deploy)).

### A command at once after `pf conductor stop`

`pf conductor stop` returns when the conductor has agreed to stop, a moment
before it has gone. A `pf` command given in that moment starts a new
conductor, which can find the old one's lock and exit; `pf` then reports that
nothing answered, and the next command starts a conductor without the options
the failed one gave: the application directory, the domain, and the port
(measured on an earlier build). Wait two seconds after `pf conductor stop`,
and give those options again ([Stopping](getting-started/installation.md#stopping)).

### The capability document and the GPU kind

`pf capabilities` lists the GPU kind as refused on every host, even where
cuOpt runs, while a definition's check accepts `kind: gpu` wherever cuOpt
loads (design). Read the GPU kind from a definition's check, not from the
capability document.

### The command schema and `patch`

The published schema of the command document names six verbs and not
`patch`, which the application accepts (design). A command document that uses
`patch` is refused by a validator that reads the published schema, and taken
by the application. Check a `patch` document with the application, not with
the published schema.

### Reading logs

`pf logs` applies no cursor: each call returns the lines from the start, and
`--follow` returns at once, as a plain call does (design).
`pf logs --terminal tmux` fails with five or more streams, and every later call
fails with `duplicate session` until the tmux session is removed by hand
(design). Use it with at most four streams, and remove the session after.

### What stays on disk

Every `pf deploy start` copies the service directories, with their programs,
into a directory of its own under `~/.plasticfog/runs/`, and a kept run of a
large tree keeps a copy of the program every service runs from. Nothing
removes them (design). Remove old deployments by hand, as
[What stays on disk](getting-started/installation.md#what-stays-on-disk) shows,
and keep a large run only when you need it
([A nested example](guide/nested-example.md#the-run)).

### Readiness read from the registration log

The conductor decides that a service is ready by counting registrations in the Register's log, and a count read from an unfinished or an earlier
record can be taken for a new registration (design). A deployment can then
report a service ready before it is. Where a deployment reports ready and a
service does not answer, stop the deployment and its conductor, and start the
deployment again on a new conductor: a conductor serves one deployment in its
life.

### A document submitted by file

A run of a document submitted by file, rather than imported, keeps none of its
result envelopes in the catalog, so `pf results` lists no events for it; its
results document on disk is whole (design). Import the document and run the
stored revision to keep its envelopes in the catalog.

### Smaller issues of the workbench

Each of these is a reading of the source (design):

- Choosing among ambiguous revisions fails when the answer comes after 5
  seconds: the conductor closes a connection idle that long. Answer the
  prompt within 5 seconds, or name the revision.
- The conductor finds `DCPSInfoRepo` on the `PATH` it was started with: a
  conductor started from a shell without the environment fails every
  repository-form deployment (`DCPSInfoRepo exited before writing repo.ior`).
  Start the conductor from a shell with the environment loaded.
- `pf logs`, `pf results`, `pf campaign start`, and `pf campaign status` print
  the reply's JSON even without `--json`.
- `pf spec import` accepts `--source-root` and ignores it: an import reads the
  sources beside the document only. Import a document from the directory that
  holds its sources.
- `pf spec export --out DIR` overwrites files already there without a word.
  Export into an empty directory.
- The script that assembles a [prompt pack](glossary.md#prompt-pack), `tests/promptpack/build_pack.sh`,
  writes its report in a way that empties a file its output is sent to: run
  with `>> build.log`, it loses what the log held. Pipe its output instead, as
  in `... | tee -a build.log`.
- The radio station's own [launcher](glossary.md#launcher) profile is refused under the default RTPS
  discovery, with no hint. Use it in the repository form.
- A service started by hand takes `--help` as a start, and prints
  `discovery=rtps` while it falls back to the repository form when the
  conductor's discovery file is absent. Start services through the conductor.
- A service whose standard output is a full pipe that nobody reads does not
  reach its exit: the shutdown's last record is a blocking write. Run services
  with their output drained, to a file or a reader.
- A service that holds no problem yet records a refused command as an error
  for what it is handed: a leaf started again between campaigns, for the
  master's earlier allocations replayed to it; a master whose setup a refused
  document ended, for the setup command. These records do not mean that a
  command was lost.
- A query placement can be given the service a document reserves explicitly,
  and then no eligible service is tried. Do not mix explicit and queried
  placements of one service type in one document.
- A file the product rewrites takes the default mode, so a file readable by
  its owner alone becomes readable by others.
- The conductor's control socket has no rate limit. It is meant for one
  operator's commands, not for a flood of them.
- The refusal of a `perturbation.epsilon` of 1 or more says that at one a
  coefficient may change sign. At 1 a coefficient can reach zero and cannot
  change sign (design). The bound is right; go by the arithmetic of
  [Using speculative farming](speculative-farming/using.md#step-1-design-the-farm),
  not the message's reason.

## Authoring and the gates

### Refused when it solves

A ranged row at a price master (a row bounded on both sides) passes the deep
gate and is refused, by name, when the run solves, and so do special ordered set
constraints of type 1 and type 2, SOS1 and SOS2 (design). Write a ranged row at a master as two rows of one side
each.

### Valid models the gates refuse

- The word `minimize` inside a Zimpl string literal of a mixed model makes the
  check of resource costs read a recourse cost as promoted, and a valid model
  is refused (design). Keep the word out of string literals.
- A byte-order mark at the start of a model or a data file passes the first
  gate and fails the deep gate, with messages that name a generated file
  (design). Save models and data without one.

### A query placement that requires capabilities

The [codec](glossary.md#codec) accepts a query placement that requires capabilities, or that asks
for an ordering other than `any`, and the application refuses it, in a
submission, in its dry run, and so in `pf spec validate`: the submission asks
the registry only for a type and a count of available services (design). The
warning on a `kind: gpu` binding, `solver.gpu_capability_unverified`, names
such a query as its repair. Leave the warning instead: it changes no exit
status.

### An index value equal to a service id

A numeric index in a model equal to a [service id](glossary.md#service-id) routes a row to that child's
block (design). Keep index values apart from service ids
([How a service gets its id](getting-started/what-fits.md#how-a-service-gets-its-id)).

### A service id in a row's name

The prompt pack tells a model that a row carries its service id as a
substring of its name; the compiler matches the id as a whole token, as the
[Zimpl reference](guide/zimpl.md#constraint-names-carry-the-decomposition)
says (design). Name a generated model's rows as that reference shows.

### Maximize in the prompt pack's AMPL mode

The prompt pack's AMPL mode lists the objective's sense as translating
directly, while the gate refuses every `maximize`; the repair turns it into a
minimization (design). Write the objective as a minimization
([The authoring route](guide/authoring-route.md)).

## Installation and the build

- The environment template sets `LD_LIBRARY_PATH` outright, prepends to `PATH`
  each time it is read, and its cuOpt lines preload a CUDA runtime into every
  program and name a `python3.12` directory (design). Treat it as a starting
  point: [The environment
  script](getting-started/installation.md#the-environment-script) says what it
  does to every shell.
- `highs_vendor.sh`'s export line and its `--tsan` default ignore
  `VENDOR_ROOT`, as does the build's error message for HiGHS; `refresh.sh` works
  only from the tree's root; and programs built again are not staged again
  without a word (design). Run `refresh.sh` from the tree's root, and stage
  again after a rebuild.
- Build parallelism defaults to five jobs, in the HiGHS script and in the
  installation page's commands (design). Set the job count to your host's
  cores.
- A missing COIN-OR only warns when the build is configured (`COIN_OR_ROOT is
  not set and COIN_OR_INSTALL_DIR is not exported`), and the build then stops
  at the first file that includes a COIN-OR header (`coin/UtilGraphLib.h: No
  such file or directory`) (design). COIN-OR is required, with the patched DIP
  in the prefix the environment script names ([COIN-OR with the patched
  DIP](getting-started/installation.md#coin-or-with-the-patched-dip)).
- The build prints compiler warnings from two places in the tree's own code
  ([The build](getting-started/installation.md#the-build)), and the header of
  the tool that counts warnings says that there are none (measured on the
  release commit).
- The [fast suite](glossary.md#fast-suite) and `pf_App --dry-run` write files into the current directory
  and the source tree: graph files, and Python's `__pycache__` (design). Run
  the dry run from a scratch directory.

## The test suite

- The suite runs the application contract on linear documents only. Its
  largest fixture is a tree of 1,024 devices: behavior at 4,096 and 8,192
  devices is measured and not tested. Which lines of the source the suite
  reaches has not been measured ([Where the suite is
  thin](quality/tests/index.md#where-the-suite-is-thin)).
- A lane that needs cuOpt is skipped only where cuOpt cannot run at all. On a
  host whose cuOpt library lacks the integer interface, the integer lanes run
  and fail: CBC answers in place of the refused integer engine, and the lanes
  fail on the engine that their records expect, never with a wrong answer
  (design). They need cuOpt with its integer interface, which version 26.08.00
  has.
- Five unit tests are weaker than their names: three check a local copy of a
  product decision and not the decision itself, and two supply the property
  they claim to observe (design).

## The source tree

- Four files and one patch hold code of other projects and keep those
  projects' licenses (design). `pf_AlpsDecompModel.h` and the patch in
  `vendor_patches/dip/` hold code of DIP, a COIN-OR project (Eclipse Public
  License 1.0). `pf_zimpl/pf_ZimplBridgeGlue.c` holds code of Zimpl (GNU Lesser
  General Public License, version 3 or later). `ngraph.hpp` and `set_ops.hpp`
  come from NGraph++, a graph library that the National Institute of Standards
  and Technology (NIST) placed in the public domain. `THIRD_PARTY_NOTICES.md` at
  the root lists them, with every part that the build links, and the folder
  `LICENSES` holds the texts.
- Some names in the tree are older than the product's name: the repository's
  folder in the pages' commands, `resolvium_foundational_framework`, which also
  heads the tree's `README.md`, and the environment script
  `env_foundational_framework.sh`, with its template and the build's hint that
  names it; they are names only, and the pre-release keeps them (design).
- 126 models keep an older notice, which names another holder and no license,
  because a kept record of a run holds the digest of each, and a changed byte
  would part the model from its record (open): the 81 instance models of the
  like-for-like and performance runs, with 2 copies of performance models; the
  5 models of the nested example; and 38 models of the end-to-end fixtures, two
  models and their copies. Like every file of PlasticFog's own, they are
  licensed under the Eclipse Public License 2.0. The generator of the
  performance and like-for-like instances, `tests/tools/perf/gen_perf.py`,
  writes the same notice into the models it makes, so that an instance made
  again agrees with its recorded digests.

## Decided, and left as they are

- A claim that an inexact engine made and an exact engine then certified does
  not make its round exact: the round still closes as inexact. The cautious
  close is the contract's intent (design).
- The check that compares a shipped model with its child's own price is not
  made cheaper (design).

## Smaller shortfalls not listed here

Other shortfalls are known and are not listed here: edges of malformed input
that no part of the product writes, the texts of tools and messages, paths that
a normal run does not take, the test suite's own tools, and sentences of the
source tree's design records that describe an earlier state. None is known to
change a word, a bound, or a number of a measured answer.

## Reporting a problem

Open an issue in the repository on GitHub, at
[github.com/stanmanwplan/PlasticFog/issues](https://github.com/stanmanwplan/PlasticFog/issues).
A report that can be acted on has:

- the commit: the line `build/pf_App --version` prints (a tree built without
  `.git` prints `unknown`: build from a checkout, as the installation page
  says);
- the host: the Ubuntu release, whether it is WSL2, the processors and memory,
  and the GPU and driver if cuOpt is involved;
- the problem definition and its model and data files, or the name of the test
  or example;
- the exact command, its exit code, and its last lines;
- the results document and the [topology file](glossary.md#topology-file) beside it, if the run wrote them;
- the services' streams: for a workbench run the directory
  `~/.plasticfog/runs/deploy-<deployment>`, for a test its kept work directory
  under `tests/e2e/.runs`;
- for a wrong or doubtful answer, the answer you expected and how you know it.

A crash or a hang in a normal run, and an answer whose word says more than was
proved, are the reports that matter most.
