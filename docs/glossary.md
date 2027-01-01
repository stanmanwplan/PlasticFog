# Glossary

This page defines the framework's own terms, each in a few lines. Many pages
link a term here at its first use on the page, and the [index](#index) at the
foot lists the terms alphabetically.

## The tree and its parts

### Problem definition

A `pf.problem_definition.v1` document: the model and data files, the tree of
nodes with the method on each boundary, the service and engine each node
needs, and how the run is to end and report. See
[Problem definitions](guide/problem-definitions.md).

### Topology

The tree a problem definition describes: a [root](#root), the masters below it,
and the [leaves](#leaf), with the decomposition method on each boundary between
a parent and a child.

### Topology file

The file the application writes beside its results document
(`<results>.topology.json`): every node of the submitted problem with its
role, its methods, its engines, the service it was placed on, and what that
service was doing. Commands and updates to a running problem are addressed and
checked against it. After a pause and then a stop, a stopped node can stay
marked paused in it ([Known issues](known-issues.md#a-stopped-node-marked-paused)).

### Service

A long-lived process that plays one part: the Register (`pf_RegService`), which
knows what is running; the OverallProblem service (`pf_OvrService`), which
distributes a submitted problem; a master (`pf_RmpService`); or a leaf
(`pf_SubService`).

### The Register

The service that knows what is running (`pf_RegService`, started from the
directory `reg`). It takes a pre-allocated identifier that every other service
knows, so that a starting service can register with it. Every master, leaf,
and OverallProblem service registers as it starts, and an application asks it
for the ids of the services a document needs. Its store is a SQLite database
of service records ([Services](architecture/services.md)).

### Service id

The number that names a [service](#service). A service reads its own from a
one-line file in its working directory, and a problem definition names the ids
it needs. See [How a service gets its id](getting-started/what-fits.md#how-a-service-gets-its-id).

### Placement

How a node's service for one role finds the process that runs it: by the ids
the definition gives (`explicit`), by a query to the [Register](#the-register)
at submission (`query`), by a deployment that starts it (`spawn`), by the first
of up to four alternatives that resolves (`auto`), or in its parent master's own
process (`local`).

### Service level

One level of the [topology](#topology), counted from the [root](#root) as the
first: a root over leaves has two service levels. Depth on these pages is a
count of service levels.

### Constellation

The services that run together for one deployment: the Register, the
OverallProblem service, the masters, and the leaves.

### Discovery

How the services of a constellation find one another. There are two forms.
Under the **repository** form one extra process (`DCPSInfoRepo`) introduces
the services to each other, and each service is given its address. Under the **Real-Time Publish-Subscribe (RTPS)** form, the services find each
other themselves, by multicast or by a list of
unicast peers. `pf.transport.discovery` names the form; a command that names a
repository port selects the repository.

### Pair pre-flight

The check, before a campaign, that each parent and child have a connection
each way. A pair that lacks one is named with the link it lacks, and is
repaired where the deployment allows it.

### Leaf

A subproblem service. It holds one [block](#block) of the model and answers
its master's requests about it.

### Master

A service that holds the rows that couple its children and coordinates them:
by prices (Dantzig–Wolfe, in COIN-OR's Decomposition for Integer Programming
framework, DIP) or by allocations and cuts (Benders).

### Root

The master the application submits to. Its answer is the run's answer.

### RMP service

The service that hosts a [master](#master), named for the restricted master
problem (RMP), a master over the columns its children have proposed so far. On a
price-directed boundary it runs the decomposition over COIN-OR's DIP; on a
resource-directed boundary it runs the Benders loop, publishing allocations
and reading cuts.

### Solver manager

The part of a master or a leaf that builds its model for each request and runs
its engine on it (`pf_RmpService_Solver_Manager`,
`pf_SubprobService_Solver_Manager`).

### Mid

A master that is itself a child, also called a coordinator: one whole
[campaign](#campaign) of a mid is one answer to its parent.

### Interface

The columns a mid shares with its parent: the ones its parent prices, and the
only ones the mid's answer carries up. The mid's other columns are its own.

### Linking column

A column that a parent and its child share across a resource-directed
boundary: the parent allocates it and the child answers for it. It is declared
on the boundary by its scalar name.

### Boundary

The edge between a parent node and one of its children in a problem
definition. It names the two nodes, the method (`paradigm`: `price_directed` or
`resource_directed`), the algorithm (`binding`), and the
[coupling](#coupling).

### Binding

Two things in a problem definition. A boundary's `binding` names the algorithm
its method uses: `dantzig_wolfe` below a price-directed master, `benders` below
a resource-directed one. A node's binding for one role is the entry that gives
that role its model, its engine, its placement, and its limits.

### Coupling

The part of a [boundary](#boundary) that says how the symbols that cross it are
identified: `coupling.mode`, and, where the mode asks for them, declarations of
the side that owns each symbol.

### Block

The part of the model that one child holds.

### Block generator

The step that splits a master's compiled model into the master's own rows and
each child's [block](#block), by the rows' names: a row named `rmp...` is the
master's, and any other row must carry the service id of the child it belongs
to ([Zimpl reference](guide/zimpl.md#constraint-names-carry-the-decomposition)).

### Stub

The part of a master's model that a price-directed child's model is prefaced
with when it is staged: the master's declarations, without the master's own
rows. A resource-directed child is staged from its own source alone.

### Campaign

One solve by one master, from its start to its last word. The root's campaign
answers the submitted problem; a mid's campaign answers one request of its
parent. The workbench's `pf campaign` uses the word for a series of runs of one
revision, made as its `runSpec` says; each of those runs is one campaign of the
root.

### Reply table

A master's record of the request it sent each child in a round. A reply is
taken only for the request outstanding, of its round and its campaign;
anything else is refused by name. The resource-directed master's table, the
response table, matches by the exact round.

### Failure policy

What a master does about a child that does not answer: `substitute` prices the
child's block on the master's own copy, a [stand-in](#stand-in); `abort` ends
the campaign; `retry:<n>` publishes the request again, up to n times, before
one of the other two. A leaf below a price-directed master is substituted
unless `PF_SUBPROB_POLICY_<serviceId>` or `PF_MISSING_SUBPROB_POLICY` says
otherwise; a mid or a child below a resource-directed master is never
substituted.

### Round

One exchange of a master with all of its children: prices out and columns
back, or allocations out and cuts back.

### Round zero

A master's first step, before its first pricing round: its gathered model's
optimum seeded, each child's part confirmed, and each child priced once at
that optimum's prices. An answer that closes there reads `rounds` 0 ([Reading
an answer](guide/reading-an-answer.md#rounds)).

### The step after round zero

At a linear root under the application contract, where the contract admitted
the seed and round zero did not close, the root offers its exact point and
then the admitted point, and closes where the incumbent lies within the
close's tolerance of the bound from the children's prices. Its record is
`PF_SEEDS_CLOSE`, and the answer's diagnostics carry `seeds_close=<way>`
([Re-optimization](guide/re-optimization.md#how-a-revision-closes)).

### Watermark

The newest round a service has accepted from one writer on one routing key. A
sample at or below it is stale and refused, and a new campaign's adoption
forgets it.

### Submission

One problem definition handed to a running constellation by the application.

### Module

What a service is handed for one submission, or for one update: its own part
of the problem, in one message addressed to it. A module holds the text of the
service's model and its data, the commands that the service is to carry out,
and the submission's attributes, among them the problem's id and its
[revision](#revision); a master's module also holds the models of its
children. The OverallProblem service sends each service its module
([Service](#service)). From its module a service compiles its model, or, where
the revision changes only costs, column bounds, or right-hand sides, writes the
changed numbers into the model that it holds (design).

### Revision

A numbered version of a problem. Three counts use the word, and a page says
which it means: the catalog numbers every import of an application's document
from 1 (`radio_station.spawn@1`, then `@2`); a problem definition carries a
number of its own in its identity (`problem.revision`); and in a running
constellation the problem's next revision is made either by an update document
sent with `pf_App --update`, which solves nothing, or by the whole definition
submitted again at a higher revision. A submission solves it. At each node a
revision is patched, compiled again, or carried. It is patched where it
changes only costs, column bounds, or right-hand sides, which the node writes
into the model it holds, with no new compile; compiled again where it changes
a coefficient or the model's structure; and carried where it changes nothing
the node's model reads, and at the root nothing is then solved
([Compilation](guide/compilation.md),
[Re-optimization](guide/re-optimization.md)).

### Spot update

A `pf.problem_update.v1` document: a change to a definition already submitted,
made against its exact revision as a JSON patch, a merge patch, or a
replacement ([Problem definitions](guide/problem-definitions.md#updates-and-commands)).
Any client that holds the [topology file](#topology-file) a submission wrote
can send it, with `pf_App --update`. A change of a model or of data names one
model's text or one data resource, whole, never one value inside a data file.
An update solves nothing: the submission of the definition it writes out
does.

### Problem-input manager

The part of the application that owns a submitted definition: it applies a
[spot update](#spot-update) to a private copy, validates it again, assigns the
next [revision](#revision), and reports what changed. It reports; it does not
stop or restart anything.

### Consistent document

A document in which every quantity two nodes share has the same number in both
places, such as a coordinator's capacity in its own model and in the root's
copy of it. Where a copy forbids what its child allows, a revision can end with
no answer
([Re-optimization](guide/re-optimization.md#a-capacity-written-in-one-place-only)).

## What an answer says

### The words

The small, fixed vocabulary of a result. A status word says how the search
ended: `optimal`, `feasible`, `infeasible`, `unbounded`, `time_limit`,
`iteration_limit`, `halted`, `error`, or `unknown`. A proof word beside it
says what was proved: `proven`, `proven_under_contract`, `unproven`, or
`none`. [Reading an answer](guide/reading-an-answer.md) defines each, with
what the application's exit status says beside it.

### Proven

The proof word of an answer that is optimal and was proved so on the
children's own answers: by exact pricing, or by a
[certificate](#certificate) that the bound from every child's exact price
closes.

### Proven under contract

The proof word of an answer that is optimal and was proved so under the
conditions its `contract` field names. See [the contract](#the-contract).

### Unproven

The proof word of an answer that has a checked point and no proof that it is
optimal: a limit ended the search, or a part of the proof is missing.

### The contract

Two things by one name. The correctness contract is the set of rules, none of
them with a switch, that decide what a result may say: every published point
is checked, every bound is valid and names what it stands on, and no word is
stronger than what was proved. In a result, `contract` is the field that names
the conditions an optimum was proved under: `app<tol>`, the application
contract, where the point was admitted at a tolerance the deployment named;
and `shipped_models`, where the proof rests on the models the children
shipped.

### Point check

The check of a published point against every row and bound of the original
model, each within `row_tol x max(1, |side|)`, or within the application
contract's tolerance, `pf.oracle.point_contract`, where the answer was admitted
under one and it is the larger, a row judged by an outward enclosure of its
activity and, where large terms cancel, by its exact activity. What a proof
takes on trust besides the check is listed under [Reading an
answer](guide/reading-an-answer.md#what-a-proof-takes-on-trust).

### Results document

The file the application writes when a run ends (`results.json` unless the
problem definition names another): the status, the proof word, and the
[envelope](#envelope).

### Envelope

The answer inside the results document: the status, the objective, the bound,
the gap, the number of rounds, the diagnostics that say what the answer rests
on, and a record for each node.

### Results window

How long a submission waits for its final envelope: the application's
`--wait`, stamped on the root's module. A master's waits for its children are
budgets inside what remains of it, and an application whose window ends with
no final envelope exits 3.

### The honest end

What a root publishes when a limit ends its search: the limit's word, its best
checked point, and a valid bound with what the bound stands on, or no bound
and the reason there is none.

### Stand-in

A master's own copy of a child's block, priced in the child's place when the
child does not answer and its failure policy is `substitute`. An answer that
rests on a stand-in is never `optimal`: where the search would say so, it
says `feasible`, `unproven`.

### Degraded block

A block whose child gave no usable answer in a round. The envelope lists it
with the reason, and the diagnostics say what became of it: it was priced on a
[stand-in](#stand-in), it stayed on the columns its master already held, or
its failure policy ended the campaign.

## How a run proves

### Model gathering

An approach to solving deeply nested problems more quickly, in which a master
gathers the models of the nodes below it and solves them together as one
model, the [gathered model](#the-gathered-model). The configuration keys and
the records call the approach the [oracle](#the-oracle). See [Model
gathering](model-gathering/index.md).

### The oracle

The short way to a proof. A master that holds its children's models solves
them together, starts its campaign from the parts of that optimum, and closes
in one exact exchange with its children instead of many rounds. It is on by
default, and it covers subtrees with integer columns. See [Model
gathering](model-gathering/index.md).

### The gathered model

<span id="fused-model"></span><span id="the-photograph"></span>The model a
master holds of its whole subtree: its own rows over the models its children
shipped to it, each child's own model of its subtree, sent once for each
submission, and again where it has changed since ([If a child's model has
changed](model-gathering/index.md#if-a-childs-model-has-changed)). The master solves it as
one model, and the children's [confirmation](#confirmation) checks the
master's solution against their own models before it is taken as true: it is
the children's models as they were shipped, and the children are the live
subject. The records call it the fused
model (the fused LP, the fused MIP). See [Model
gathering](model-gathering/index.md).

### Slice

One child's part of the gathered model's optimum. Where the subtree holds
integer columns the part is called a plan.

### Seed

A slice entered as the first column of its block in the master's campaign.

### Confirmation

A child's check of its part of the gathered model's optimum against its own
live model. A leaf makes one point check against the model it prices with: a
linear plan at the tolerance its parent's request names, `1e-7 x max(1,
|side|)` where no contract applies, with no integrality, and an integer plan
at `pf.contract.row_tol` with every integer integral (the application
contract's tolerance, `pf.oracle.point_contract`, does not widen it). A child
that is itself a
master checks its own rows and asks its own children in turn.

### Model probe

The comparison, at the gathered model's prices, of each model a mid child
shipped with that child's own exact price, within 1e-6 on their scale. It
vouches for a model only at the prices it was asked at.

### The dual step

The first pricing round after the seeds, priced at the gathered model's
optimal prices: every child is asked once, exactly, and the bound those
answers give is valid whatever the models were.

### One round

One exact price exchange of a master with every one of its children. A proof
in one round is a campaign that ends where the seeded master's value and the
bound from that exchange meet. An answer's `rounds` counts pricing rounds, and
a proof made in the exchange before the first of them reads 0 ([Reading an
answer](guide/reading-an-answer.md#rounds)).

### Certificate

The proof a master issues where its subtree holds integer columns: the gathered
model solved with its integer columns, every child's plan confirmed exactly by
that child, and the master's value equal to that solve's.

### Trust round

The exchange in which a master that issued a certificate prices every child
once more, exactly. Without it the proof rests on the models the children
shipped, and the word says so (`proven_under_contract`, `shipped_models`).

### Feasibility cut

A row a resource-directed (Benders) master adds when a child cannot serve the
allocation it was sent. It is built from the child's proof that the allocation
is infeasible, cuts that allocation off, and keeps every allocation the child
can serve.

### Optimality cut

A row a resource-directed master adds from a child's duals at an allocation: a
lower bound on the child's cost at every allocation, met at the allocation it
was built from.

### Epigraph

The variable a resource-directed master carries for its children's recourse
cost, `pf_theta`. The master's objective includes it, and each
[optimality cut](#optimality-cut) bounds it from below.

### Snap

After each solve of a resource-directed master, a value its engine left past a
finite bound by no more than the engine's tolerance is taken to that bound, so
that the allocations sent, the row check, and the plan published all read the
point the children execute. The record `PF_BENDERS_SNAP` names the columns
moved.

## Fast engines and exact ones

### Engine

The solver behind one service: CLP, CBC, SYMPHONY, or HiGHS on a processor, or
NVIDIA cuOpt on a GPU. A service that names no engine takes its role's: DIP at
a price-directed master, CBC at a resource-directed master, CLP at a
resource-directed subproblem, and SYMPHONY, the default pricing engine, at a
pricing subproblem (HiGHS where its master prices it in its own process). DIP
is the only engine legal at a price-directed master.

### Farming

Asking a child for several columns in one round by sending it several slightly
different price vectors. Fast, inexact engines propose; every candidate is
checked again at the true prices. See
[Speculative farming](speculative-farming/index.md).

### Claim

A child's statement that it has no improving column at the true prices. It is
the statement that ends a search, and it cannot be checked by looking at a
column.

### Proof debt

A claim accepted without an exact engine's certification. It is counted,
reported, and settled before a run may end on it. See
[Proof debt & certification](speculative-farming/theory/proof-debt.md).

### Rider

The exchange that settles a deferred claim: a request sent beside a later
price request, asking an exact engine to certify what the child claimed. A
rider that never answers leaves its claim unsettled, and a run may not end on
it. See [Proof debt & certification](speculative-farming/theory/proof-debt.md).

### Proof token

The word a child's pricing reply carries on the wire to say whether its answer
is proved: `proven` only where the engine that produced the answer (the
certifier, where a rider or an inline certification solved the round again,
else the pricing engine) can prove and returned an optimal status, and no
[test hook](#test-hook) forced it down. Otherwise the word is `unproven`, or
`best_effort` where the block's binding asks for `best_effort` or its engine
stopped at the leaf's own time limit. A column that is not the block's proved
minimum, such as an improving column from a search stopped at that limit,
carries `inner_truncated`, and is never taken as exact. The master settles a
[claim](#claim) only on `proven`, and a campaign that closes on a
`best_effort` claim ends `feasible`.

### Terminal invariant

The rule no setting switches off: no run converges on an unproven,
uncertified [claim](#claim). When every block has claimed that it has nothing,
and any of those claims is uncertified, the master does not end the loop: it
settles them first. A claim whose certification never answers ends the run
with an error that names it (`solver.terminal_claim_unsettled`). See
[Speculative farming](speculative-farming/index.md).

## Running it

### Workbench

The `pf` command and what it does for a user: it catalogs problem definitions,
plans and starts deployments, runs submissions, and shows results and logs.
See the [Workbench reference](guide/workbench.md).

### Catalog

The workbench's store of problem definitions, by name and revision: `pf spec
import` adds a definition, and the other commands find one by searching it. The
[conductor](#conductor) keeps it.

### Configuration key

A setting of a deployment or a process, named `pf.<group>.<name>`, with one
default. A process is given keys through the environment variable `PF_CONFIG`.
See [How a configuration key is set](getting-started/what-fits.md#how-a-configuration-key-is-set).

### Conductor

The resident process (`pf_Conductor`) behind the workbench. It keeps the
catalog, starts and stops the services of a deployment, and runs each
submission. `pf` starts one when none is running.

### Command plane

The commands addressed to a running [constellation](#constellation):
`pf.problem_command.v1` documents, such as `pause`, `resume`, `stop`, and
`patch`, delivered to a service over `PF_COMMANDS` and answered over
`PF_SERVICE_STATUS`. The workbench's `pf command` and the application send
them. It is apart from the conductor's control interface, which the `pf`
command speaks to the conductor. See
[Services](architecture/services.md#the-command-plane).

### Deployment

The set of services one problem needs, as the conductor planned and started
them, or found them already running.

### Deployment profile

A file that says which host each service of a deployment runs on, and by which
means it is started there: by the conductor itself, or through the launcher.

### Launcher

The small program (`pf_Launch`) that is the parent of one service on its host:
it starts the service, relays its output, and stops it when told to. The
conductor starts a launcher over `ssh` for a service on another host.

### Host map

A file that gives each host of a constellation its address and places services
on hosts by their ids or names. The key `pf.hosting.host_map` names it.

### Record

One line on a service's stream that states one fact: a name in capitals and
`key=value` pairs, such as `PF_EXIT event=departed`. Tests judge a run by its
records and its results documents.

### Fast suite

Every registered test that is not a lane: the unit tests and short checks. It
needs one host and no GPU.

### Lane

An end-to-end test: real services started on one host or two, a problem
submitted over the real transport, and the results and records checked against
expected values.

### Like-for-like lane

A lane that runs a measured row again under the settings it was recorded with
and holds it to the values it gave: the words, the objective to the digit, the
number of rounds.

### Gate

One of the two checks a problem definition goes through before it is
submitted. The codec gate judges the document: its schema, its tree, its
placements. The deep gate also compiles every model as the runtime would
stage it. Neither solves anything.

### Codec

The first [gate](#gate), `pf spec validate`: it judges a problem definition's
document (its schema, its tree, and its placements) and compiles nothing.

### Deep gate

The second [gate](#gate), `pf spec validate --deep`: the codec's checks, then a
compile of every model as the runtime would stage it. It solves nothing.

### Agreement

The optional check after the two [gates](#gate):
`tests/e2e/run_document.sh --agree` runs the definition end to end, solves the
same problem as one [single assembled model](#single-assembled-model) with a
command-line solver, and prints whether the two values agree: `agree=yes` or
`agree=no`; `agree=unproven` where the run ended on a word that proves no
value, such as `time_limit` or `feasible`; and `agree=skip` where the whole
model was not solved, for want of a Zimpl binary or a command-line solver, or
because the dry run refused the document. Agreement says that the decomposition solved the problem the
definition states; only the [hand oracle](#hand-oracle) says that it is the
problem you meant.

### Hand oracle

A value worked out apart from the system, by hand or by a separate solver on
the whole problem as one model, against which a run's answer is checked. It is
not [the oracle](#the-oracle), which is a way of proving.

### Single assembled model

A definition's tree assembled into one model (`pf_App --dry-run --deep
--monolith`), compiled and solved apart by a command-line solver. A
distributed answer that agrees with it is evidence the tree decomposed the
right problem, not a proof: a dropped row or a lost integrality can leave both
equal.

### Test hook

A fault a test arms in one named service through a variable of its own, such
as `PF_TEST_FAULT_MODEL=tighten@1048`: a model shipped relaxed or tightened, a
price dropped, a lie told. With none set every hook is inert.

### Prompt pack

The text given to a language model, before a request, so that it answers with
a problem definition: a protocol, the schemas, what this build can run, worked
examples, and a repair procedure. There is one pack for each kind of request.
See [Authoring with a language model](guide/llm-authoring.md).

### Capability snapshot

The statement, in the [prompt pack](#prompt-pack), of what this build can run:
its engines by role, its placements, and its run modes. It is generated from
the build's own codec and solver-engine registry each time a pack is built, in
the bytes that `pf capabilities --json` prints, and written into the tree as
`promptpack/capabilities/generated_capability_snapshot.json`, so a pack never
carries a capability older than the build that answers for it. Where that file
cannot be written, the pack is assembled from the snapshot already on disk,
and the build's report says so in a `WARNING` line.

## Index

[Agreement](#agreement) ·
[Binding](#binding) ·
[Block](#block) ·
[Block generator](#block-generator) ·
[Boundary](#boundary) ·
[Campaign](#campaign) ·
[Capability snapshot](#capability-snapshot) ·
[Catalog](#catalog) ·
[Certificate](#certificate) ·
[Claim](#claim) ·
[Codec](#codec) ·
[Command plane](#command-plane) ·
[Conductor](#conductor) ·
[Configuration key](#configuration-key) ·
[Confirmation](#confirmation) ·
[Consistent document](#consistent-document) ·
[Constellation](#constellation) ·
[Contract, the](#the-contract) ·
[Coupling](#coupling) ·
[Deep gate](#deep-gate) ·
[Degraded block](#degraded-block) ·
[Deployment](#deployment) ·
[Deployment profile](#deployment-profile) ·
[Discovery](#discovery) ·
[Dual step, the](#the-dual-step) ·
[Engine](#engine) ·
[Envelope](#envelope) ·
[Epigraph](#epigraph) ·
[Failure policy](#failure-policy) ·
[Farming](#farming) ·
[Fast suite](#fast-suite) ·
[Feasibility cut](#feasibility-cut) ·
[Gate](#gate) ·
[Gathered model, the](#the-gathered-model) ·
[Hand oracle](#hand-oracle) ·
[Honest end, the](#the-honest-end) ·
[Host map](#host-map) ·
[Interface](#interface) ·
[Lane](#lane) ·
[Launcher](#launcher) ·
[Leaf](#leaf) ·
[Like-for-like lane](#like-for-like-lane) ·
[Linking column](#linking-column) ·
[Master](#master) ·
[Mid](#mid) ·
[Model gathering](#model-gathering) ·
[Model probe](#model-probe) ·
[Module](#module) ·
[One round](#one-round) ·
[Optimality cut](#optimality-cut) ·
[Oracle, the](#the-oracle) ·
[Pair pre-flight](#pair-pre-flight) ·
[Placement](#placement) ·
[Point check](#point-check) ·
[Problem definition](#problem-definition) ·
[Problem-input manager](#problem-input-manager) ·
[Prompt pack](#prompt-pack) ·
[Proof debt](#proof-debt) ·
[Proof token](#proof-token) ·
[Proven](#proven) ·
[Proven under contract](#proven-under-contract) ·
[Record](#record) ·
[Register, the](#the-register) ·
[Reply table](#reply-table) ·
[Results document](#results-document) ·
[Results window](#results-window) ·
[Revision](#revision) ·
[Rider](#rider) ·
[RMP service](#rmp-service) ·
[Root](#root) ·
[Round](#round) ·
[Round zero](#round-zero) ·
[Seed](#seed) ·
[Service](#service) ·
[Service id](#service-id) ·
[Service level](#service-level) ·
[Single assembled model](#single-assembled-model) ·
[Slice](#slice) ·
[Snap](#snap) ·
[Solver manager](#solver-manager) ·
[Spot update](#spot-update) ·
[Stand-in](#stand-in) ·
[Step after round zero, the](#the-step-after-round-zero) ·
[Stub](#stub) ·
[Submission](#submission) ·
[Terminal invariant](#terminal-invariant) ·
[Test hook](#test-hook) ·
[Topology](#topology) ·
[Topology file](#topology-file) ·
[Trust round](#trust-round) ·
[Unproven](#unproven) ·
[Watermark](#watermark) ·
[Words, the](#the-words) ·
[Workbench](#workbench)