# Model gathering

PlasticFog's model gathering feature is an approach to solving deeply nested
problems more quickly. Its innovations are primarily at the system level, and
less so in its mathematics.

In nested column generation, every round of a
[master](../glossary.md#master) involves a complete solve by each master
below it, so the work multiplies as the hierarchy deepens. With model
gathering, a master gathers the models of the nodes below it, with their
variables and constraints, and solves them together as one model, the
[gathered model](../glossary.md#the-gathered-model), under its own objective.
The resulting solution serves as a warm start for the full nested solve. The
solution of the gathered model may in fact be the solution of the overall
problem. It may also be inexact, where a graphics processing unit (GPU)
[engine](../glossary.md#engine) produced it, or out of date, where a child's
model has changed since it was gathered.

In any case, the full nested solve verifies the result. It starts from the
gathered solution. Each child checks its part of that solution against its
own current model, and then prices exactly at the gathered solution's prices.
In a linear problem, if the bound from those prices meets the gathered
solution's value, then one exchange with the children establishes optimality;
if it does not, the nested solve continues from that starting point. A
problem with integer variables is handled differently. (See
[At an integer node](#at-an-integer-node).)

The gathered model at the [root](../glossary.md#root) may be large. A GPU
engine at the root can shorten the time to an answer, and the more so the
larger the problem. NVIDIA cuOpt's first-order method, the primal-dual hybrid
gradient for linear programming (PDLP), runs this solve on the GPU, where an
exact engine on a processor is slow at this size. A first-order method
satisfies the constraints within a small tolerance, and not exactly.
PlasticFog therefore checks the solution itself, admits it only within a
tolerance that the application sets, and still takes the bound from the
children's exact pricing. (See
[The engine of the solve](#the-engine-of-the-solve) and
[The GPU in the solution](../gpu.md).)

By default, masters below the root gather and solve the models of their own
subtrees in the same way, which speeds up the overall solve. In the software,
model gathering is called the [oracle](../glossary.md#the-oracle). The name
appears in the [configuration keys](../glossary.md#configuration-key) that
control the approach, such as `pf.oracle.placement`, and in the
[records](../glossary.md#record) that the services write as they carry it
out, such as `PF_ORACLE_STEP`.

It is not always possible to gather a model, for business, legal, or
technical reasons. For example, two microfactories owned by different parties
may be unwilling to send sensitive internal data to a root that they do not
own. The masters above such a boundary then solve through ordinary pricing
rounds, without the warm start that a gathered solve provides. (See
[Where model gathering applies](#where-model-gathering-applies).)

Model gathering provides value beyond simply solving the problem at a central
node. Every node keeps its own model. For example, a factory cell controller,
or a robot within that cell, holds the model of its own part of the problem
and solves that part itself. After a [revision](../glossary.md#revision) that
changes only costs, bounds, or right-hand sides of one or more models within
the hierarchy, each affected node writes the new values into the model it
holds, without compiling the model again. By default, the root then starts
its solve from its previous answer. A revised answer can then arrive much
sooner than the original answer. (See [Revisions and spot updates](#revisions-and-spot-updates) for what happens
when a problem changes, where the time goes, and what a later release should
do differently. See
[Initial submissions and revisions](../measurements.md#initial-submissions-and-revisions)
for the measured times.)

In this pre-release, every change reaches a node as a document sent to the
deployment. The next planned addition lets a program at a node change that
node's data directly, so that data arriving at the edge of a system is
applied where it arrives. (See
[Local data updates at a node](../roadmap/index.md#local-data-updates-at-a-node).)

## Which masters use model gathering

The key `pf.oracle.placement` selects the masters that use model gathering
([How a configuration key is set](../getting-started/what-fits.md#how-a-configuration-key-is-set)).
The table uses two terms. A [mid](../glossary.md#mid) is a master that is
itself a child, also called a coordinator. A
[campaign](../glossary.md#campaign) is one solve by one master, from its
start to its answer.

| `pf.oracle.placement` | The masters that gather and solve their gathered model |
|---|---|
| `all`, the default | every mid and the root |
| `mids` | every mid; where [the dual step](../glossary.md#the-dual-step) is on, its default, only the mids none of whose children is a mid, the same masters as `frontier` |
| `frontier` | the mids none of whose children is a mid |
| `none` | none: every campaign is column generation from its master's own duals |

A [leaf](../glossary.md#leaf) is not a master, so the key never selects one.
A master that the key selects, and that holds the models of its mid children,
is called a placed master in the sections that follow.

Two more names recur in those sections. The records call the gathered model
the fused model: the fused linear program (LP), or the fused mixed-integer
program (MIP). A price-directed master runs its column generation in
COIN-OR's Decomposition for Integer Programming framework (DIP).

## How model gathering works

A root whose problem is linear and whose engine
is exact follows the steps below. In cases where a root that solves on
a GPU does something different, the step states the difference. A problem
with integer variables differs in the ways described under
[At an integer node](#at-an-integer-node). Each step names the service that
acts, what is sent between services, and the
[record](../glossary.md#record) that the acting service writes.

1. **The children ship their models.** At the start of a submission's first
   campaign, a placed master asks each mid child for its model. A mid first asks
   its own mid children for theirs, so the gathering recurses to the leaves,
   and then ships its own model to its parent as text. A long textual model travels in pieces, called chunks, whose size is set by the key `pf.hosting.gather_chunk_bytes`. A leaf ships
   nothing: the master's copy of a leaf's block is the leaf's model, since the
   leaf compiles exactly those rows. A mid that has not received the model of
   one of its own mid children, for example because that child did not answer
   in time, does not ship an incomplete model: it ships nothing, and declines
   its parent's request. (See
   [Where model gathering applies](#where-model-gathering-applies).) A mid that
   ships its model writes the record `PF_SUBTREE_MODEL event=ship`, which gives
   the model's size in rows, columns, and nonzeros, and the size of its text in
   bytes and chunks. The master writes one record
   `PF_SUBTREE_MODEL event=gathered` for each model that it receives, which
   names the child and gives the model's size.
2. **The master assembles the gathered model:** its own rows over its children's
   models, in an extended column space where each child's private columns stay
   its own. A fused LP of more than 10,000,000 nonzeros seeds nothing, and the
   record states why. The model is kept for the submission's campaigns, and
   assembled again where a child's model has changed ([If a child's model has
   changed](#if-a-childs-model-has-changed)). Record:
   `PF_SUBTREE_MODEL event=fused`, with its size and its blocks from gathered
   models (`gathered_blocks`) and from copies of leaves (`copy_blocks`).
3. **It solves that model once,** under the campaign's objective, with the
   engine the planner chooses ([The engine of the
   solve](#the-engine-of-the-solve)). The record `PF_ORACLE_STEP event=seed`,
   written when the seeds are entered, gives the solve's `status`, its value
   `fused_obj`, and the engine.
4. **It checks the point.** Each child's part of the optimum, its
   [slice](../glossary.md#slice), is checked against the master's own rows and
   bounds of that block, within 1e-7 x max(1, max|x|). The GPU engine's point is
   inexact, and is seeded only where the [application
   contract](../glossary.md#the-contract) admits it: every row and bound of the
   fused LP within the contract's tolerance times the larger of 1 and the side,
   by PlasticFog's own arithmetic (record `PF_ENGINE_POINT event=admitted`).
5. **The children confirm their parts.** With `pf.contract.model_probe` on, the
   master first asks each mid child for its exact price at the gathered model's
   prices and compares it, within 1e-6 on their scale, with the shipped model
   solved at the same prices ([model probe](../glossary.md#model-probe); record
   `PF_PROBE_FIRST event=probed`). Then each mid child checks its slice against
   its own live model (`pf.oracle.confirm`): its own rows, and its own children
   in turn; a leaf makes one [point check](../glossary.md#point-check) against
   the model it prices with ([confirmation](../glossary.md#confirmation)). A
   declined slice is not seeded. Records: `PF_ORACLE_CONFIRM event=reply` on the
   master's stream, `event=asked_together` on a mid's, `event=leaf_check` on a
   leaf's.
6. **It starts its campaign from the parts of that optimum.** Each slice that
   passed, and was confirmed, is the first column of its block in the master's
   campaign: its [seed](../glossary.md#seed). Each child confirms its part of
   the point the first master solve makes of the seeds before that point is the
   incumbent. Records: `PF_ORACLE_STEP event=seed`, `PF_POINT_ACCEPT
   event=incumbent_accepted`.
7. **It prices each child once at the solve's prices.** The fused optimum's
   duals give one price vector, u\*. With the dual step on, the first pricing
   round after the seeds is priced at u\*: every child is asked, exactly, all
   together, and the bound L(u\*) is formed from their answers ([Why the answer
   is proven](#why-the-answer-is-proven)); a mid the probe priced is asked
   again. Records: `PF_ORACLE_STEP event=dual_override`, then `event=dual_step`.
   Where the engine is inexact, each child's plan at u\*, its own exact optimum
   at those prices, is asked instead, before the first pricing round, and
   entered as a column of its block; L(u\*) is filed at [round
   zero](../glossary.md#round-zero), and no child is asked twice.
8. **The answer closes, or the pricing rounds go on;** the campaign's one record
   of the oracle's work and its outcome is `PF_ORACLE_STEP event=campaign`.
    - At a linear root whose engine is exact, the dual step's round is the first
      pricing round: where the master's value and L(u\*) meet within the [stop
      tolerance](../guide/reading-an-answer.md#the-stop-tolerance), the campaign
      ends there, and the answer reads `rounds` 1.
    - Where the bound was filed before the first pricing round, by the plans at
      u\* or by a fused MIP's point, the node may close at round zero: with a
      bound held, where the master's value lies within `pf.contract.stop_tol`
      (1e-6) of it relative to max(1, |value|) and within the absolute
      tolerance of it, either way, and an incumbent is held no higher than the
      master's value plus that tolerance. The absolute tolerance is 1e-6 at the
      root and 1e-5 at a mid, or, under the application contract, the larger of
      that and the contract's tolerance times max(1, |master|) (record
      `PF_ORACLE_INTEGER event=round_zero` with `closed=1`; `rounds` 0).
    - At a linear root under the application contract whose round zero did not
      close, [the step after round
      zero](../glossary.md#the-step-after-round-zero) offers the root's exact
      point and then the admitted point, and closes where the incumbent lies
      within the close's tolerance of the bound from the children's prices
      (record `PF_SEEDS_CLOSE`).
    - Otherwise column generation goes on from the master's own duals, from
      whatever was seeded, as after a model that has not arrived, a slice
      declined or rejected, or a gap beyond the stop tolerance.

## The steps in one run

The smallest run on these pages whose master gathers and whose answer closes
through the oracle is the nested problem of [A nested
example](../guide/nested-example.md): a root over 16 mids, each over four
leaves of four devices, 256 devices in all. The radio station of
[Installation](../getting-started/installation.md#startup-the-first-run) is
smaller, but its master is over two leaves, so it gathers nothing. The command
is that page's, run once in a clean installation of the tag:

```bash
cd ~/dev/repos/resolvium_foundational_framework && F=tests/fixtures/lfl/f5_n256_t96_s20262201_wide_root_k4_lean && tests/e2e/run_document.sh --problem $F/Pf_f5_n256_t96_s20262201_wide_root_k4_lean.problem.json --source-root $F --install-as Pf.zpl=Pf_f5_n256_t96_s20262201_wide_root_k4_lean.zpl --expect 310.88128624947217 --domain 440 --inforepo-port 12540 --timeout 900 --keep
```

The block gives the count of rounds, the status, and the [proof
word](../guide/reading-an-answer.md#the-proof-word) from the [results
document](../glossary.md#results-document), `app/results.json` in the kept
run's directory, and then the records, each the first of its kind on its stream: step 1 on mid 1048's stream and on the
root's (service 1038), which wrote 16; step 2; step 5 at the root, at mid 1048,
and at one of its leaves; steps 3, 4, and 6 in the seed's record, where CLP
solved the model because its 18,708 rows are below 50,000; and steps 6 to 8.
`...` marks what is left out.

```
    "rounds": 1,
...
    "status": "optimal",
...
  "proofStatus": "proven",
...
PF_SUBTREE_MODEL event=ship service=1048 parent_service=1038 ... rows=1545 cols=3012 nnz=7000 bytes=273225 chunks=1 ... children_gathered=0 missing=0 ...
PF_SUBTREE_MODEL event=gathered service=1038 block=0 child=1048 ... rows=1545 cols=3012 nnz=7000 bytes=273225 ...
PF_SUBTREE_MODEL event=fused service=1038 campaign=root rows=18708 cols=36478 ... nnz=90782 gathered_blocks=16 copy_blocks=0 ...
PF_PROBE_FIRST event=probed service=1038 campaign=root mid_children=16 compared=16 mismatches=0 ...
PF_ORACLE_CONFIRM event=reply service=1038 campaign=root block=0 child=1048 verdict=confirmed token=confirmed;resid=0;depth=1;asked=4 ...
PF_ORACLE_CONFIRM event=asked_together service=1048 ... leaves=4 blocks=0,1,2,3 children=10028,10038,10048,10058 ...
PF_ORACLE_CONFIRM event=leaf_check service=10028 parent_service=1048 ... verdict=confirmed ...
PF_ORACLE_STEP event=seed service=1038 campaign=root lp_rows=18708 lp_cols=36478 lp_nnz=90782 ... status=optimal fused_obj=310.88128624947217 slices=16 validated=16 rejected=0 ... seeded=16 ... confirm_sent=16 confirmed=16 declined=0 ... engine=clp engine_chosen=auto_exact_clp engine_rows=18708 engine_threshold=50000 ...
PF_POINT_ACCEPT event=incumbent_accepted service=1038 role=root campaign=root ... round=0 node=0 ... value=310.88128624947217 ...
PF_ORACLE_STEP event=dual_override service=1038 campaign=root node=0 ...
PF_ORACLE_STEP event=dual_step service=1038 campaign=root round=1 node=0 blocks=16 answered=16 exact_blocks=16 ... master_obj=310.88128624937633 ... l_ustar=310.88128624947217 gap=-9.5838004199322313e-11 ...
PF_ORACLE_STEP event=campaign role=root service=1038 campaign=root ... pricing_rounds=1 ... one_round=1 ...
```

In the dual step's record, `l_ustar` is the bound L(u\*), `master_obj` the
master's value over the seeds, and `gap` the second less the first. [A nested
example](../guide/nested-example.md#the-proof-in-the-roots-records) reads the
same records step by step.

## Why the answer is proven

The argument is weak duality. Let u\* = (pi\*, alpha\*), where pi\* holds the
fused optimum's duals on the master's own rows, and for each block b let v(b)
be child b's own exact minimum of (c(b) − pi\* A(b)) x. Then

```
L(u*) = pi* . (the rows' sides) + (the master-only columns' term) + sum over blocks of v(b)
```

is a lower bound on the optimum, valid for any price vector whose entries have
the signs that the rows' senses allow. A block's term is the lower of its
reply's bound and point where the reply carries a bound, else the child's exact
minimum where the reply is `proven` or the block is the master's own; a reply
with neither leaves the bound unformed, and a feasible column is never a term.
L(u\*) is filed as the node's bound, and DIP's own bound for that round is kept
from standing above it.

The seeded master stands at the fused optimum, so where its value and L(u\*)
meet within the stop tolerance, the campaign ends proven in that round: the
search stops at 1e-6 at the root and 1e-5 at a mid, absolute, and the rules
that decide the word compare at `pf.contract.stop_tol`, 1e-6, times max(1,
|value|).

The gathered model only steers. Every column a child returns is admitted at
its true reduced cost, and L(u\*) is formed from the children's own exact
prices, so the proof does not rest on what was gathered. The children's
confirmation checks the master's solution against their own live models, since
the gathered model is their models as they were shipped. Every point an answer
publishes passes PlasticFog's own point check, within `pf.contract.row_tol`
(1e-9) times the larger of 1 and the side. What a proof still takes on trust is
listed under [Reading an
answer](../guide/reading-an-answer.md#what-a-proof-takes-on-trust).

### If a child's model has changed

A mid ships its model with a stamp: the document's revision, with a count of
its own. The stamp moves whenever the mid's model moves, for example when the
mid adopts an [update document](../glossary.md#revision) during a campaign. Every
confirmation that a master asks of a mid carries the stamp of the model that
the master holds for it.

A mid that is asked over a stamp that is not its own declines without
checking, and names its own stamp (`declined;stale;rev=<n>`). A mid that
receives that answer from one of its own children forgets that child's model
and declines in the same way.

What the master does next depends on what it asked about:

- **A slice or a plan.** The master takes back the seeds it has entered,
  forgets that child's model, and gathers it again. It then assembles, solves,
  checks, and has the parts confirmed again, over the models its children then
  hold. It does this at most once in a campaign (record `PF_MODEL_REVISION
  event=regather_retry`). Any other decline of a slice or a plan, including a
  later stale one, leaves it unseeded while pricing goes on.
- **A candidate incumbent.** The master gathers that child's model again, once
  for each child in a campaign, and asks about the same part again. It
  withholds every bound formed so far, so the campaign prices on and earns its
  bound again (records `PF_CAMPAIGN_REVISION event=asked_again` and
  `event=bounds_withheld`). At a node of the search other than the first, the
  search's bound is withheld to the end of the campaign, and the answer is not
  proven.

A leaf ships no model, so it is asked over no stamp. It declines only by its
own rows.

A price reply carries no stamp. A child's model that changes after the
campaign's last confirmation is therefore not noticed by that campaign. (See
[What a proof takes on trust](../known-issues.md#what-a-proof-takes-on-trust) on
the Known issues page.)

### At an integer node

On these pages, an integer node is a master whose subtree holds an integer
column; it is not a node of the branch-and-price search. At a placed node whose
subtree holds an integer column (`pf.oracle.integer`), the master solves its
gathered model with its integer columns, the fused MIP, within
`pf.oracle.mip_s`: with CBC, or at the root with NVIDIA cuOpt under
`pf.oracle.engine_gpu_mip`, whose point is checked and admitted as the
incumbent with no certificate, CBC answering where it is refused. Each child
confirms its plan exactly, at `pf.contract.row_tol` with every integer
integral. What is proven is a [certificate](../glossary.md#certificate): the
gathered model solved with its integer columns, every child's plan confirmed,
and the master's value equal to that solve's, before the first pricing round
(`rounds` 0). It is a proof over the models the children shipped; what is not
proven is that each is its child's model, since a shipped model can agree with
its child at every price the model probe asks at and differ elsewhere. Beside
it the master prices every child once more, exactly, at the duals of its
gathered model without its integer marks (the [trust
round](../glossary.md#trust-round)), a bound valid whatever was shipped. Where
that bound comes within the stop tolerance of the certificate's value, the word
is `proven`; where it does not, or a child could not be priced exactly, it is
`proven_under_contract` with the contract `shipped_models`, and a mid answers
its parent with that word on the same two conditions. Where the fused MIP does
not close, the root runs DIP's branch-and-price search, pricing each node of
that search through its children.

## Where model gathering applies

Whether model gathering applies depends on the decomposition architecture of
the problem. (See
[Currently implemented decomposition architectures](../getting-started/what-fits.md#the-decomposition-architectures-that-run).)
Where it applies, the key `pf.oracle.placement` selects the masters that use
it. (See [Which masters use model gathering](#which-masters-use-model-gathering).)

- **Price-directed, flat or nested.** Model gathering applies at every master
  that the key selects. A master whose children are all leaves has nothing to
  gather, because it already holds each leaf's model.
- **Resource-directed, flat or nested.** Model gathering does not apply. A
  resource-directed (Benders) master runs its own loop, which has no blocks
  and no column generation.
- **Mixed, with price-directed masters above a resource-directed mid.** Model
  gathering does not apply. The resource-directed mid runs no column
  generation, and it declines its parent's request for its model, so no master
  above it can use model gathering.
- **Integer variables in a price-directed subtree.** Model gathering applies,
  with the differences described under
  [At an integer node](#at-an-integer-node).

**Where a model is not gathered.** To use model gathering, a master needs the
model of each child that is itself a master. A master that lacks one of these
models prices its children by ordinary column generation instead. It also
declines its own parent's request for its model, so no master above it can
use model gathering either. Its answer is checked in the same way as every
other answer. On a large hierarchy, however, pricing rounds alone may not
reach an answer. (See
[A coordinator that lacks a child's model](../known-issues.md#a-coordinator-that-lacks-a-childs-model)
on the Known issues page. A design for this case is described under
[Coordinators that ship no model](../roadmap/index.md#coordinators-that-ship-no-model).)

## The engine of the solve

The planner's first rule, `pf.oracle.engine` at `auto`, at a placed node whose
fused LP has a given count of rows: at the root, where a GPU engine is named in
`pf.oracle.engine_gpu` and the rows are at least `pf.oracle.engine_gpu_min_rows`
(250,000), that engine; else, at `pf.oracle.engine_exact_min_rows` (50,000) rows
or more, HiGHS; else CLP. A mid never takes the GPU. Behind a GPU engine stands
the way back: where its solve fails, or PlasticFog's own check refuses its
point, the exact [engine](../glossary.md#engine) solves the model again, always.
A GPU solve that started from the last answer's point ([Revisions and spot updates](#revisions-and-spot-updates))
is first solved once more on the GPU from nothing, where it was refused or did
not end optimal. A fused MIP is solved by CBC, or at the root by cuOpt under
`pf.oracle.engine_gpu_mip`.

**The time limit.** `pf.oracle.engine_s` at 0, its default, is the rule: the
exact engine's limit is max(300, 2 x 236 x (rows / 266,964)^2.768) s, and a
GPU engine's is 300 s at every size. Any other value is the limit of an engine
solve, in seconds.

**The GPU lock.** Every GPU solve, of the fused LP or of the fused MIP, holds an
exclusive lock on one file for each host, `pf.oracle.gpu_lock`, so the GPU
solves of a host run one at a time. The lock waits with no deadline, and where
the file cannot be opened the solve goes ahead without it.

## What the answer states about model gathering

The results document gives the status and the proof word: `optimal` with
`proven`, proved on the children's own answers, by exact pricing or by a
certificate that the bound from the children's exact prices closes; or `optimal`
with `proven_under_contract`, proved under the conditions that the `contract`
field names. `app<tol>` is the application contract, which admitted an inexact
engine's point, named with two keys always together, `pf.oracle.point_contract`
and `pf.contract.row_tol`; at a linear root the bound still comes from every
child's own exact price, and the admitted point decides only where the search
starts. `shipped_models` is an integer node's, or that of a node above a mid
that answered with it.

`rounds` counts the pricing rounds the root ran: an answer that closes before
the first pricing round reads 0, and a linear root whose answer closes on its
first pricing round reads 1. The diagnostics: `proof=at-oracle;contract=app<tol>`,
where the root closed in one exchange with its children under the application
contract; `proof=certified_mip`; `trust=shipped_models`; `bound_lagrangian=<v>`;
`seeds_close=<way>`; `engine_fallback=<engine>`, where the exact engine
answered in the GPU engine's place, with its own word and no contract; and
`mip_engine_fallback=cbc`. [Reading an answer](../guide/reading-an-answer.md)
gives each in full.

## Revisions and spot updates

A deployment that stays running answers a changed problem without starting
over. This section states what happens in this release when a problem
changes, where the time goes, and what a later release should do differently.

### What happens at a revision

A [revision](../glossary.md#revision) is a changed problem definition,
submitted to a running deployment. In this release, every solve after a
change begins by gathering again:

1. **Every service receives the revision.** A node writes a change of costs,
   bounds, or right-hand sides into the model it holds, without compiling it
   again. Any other change is compiled again. (See
   [What each node does with a revision](../guide/re-optimization.md#what-each-node-does-with-a-revision).)
2. **Every master drops the models that it gathered, and gathers them
   again.** The release treats each revision as a new model. No node tells
   its parent that its own model is unchanged, and the stamp on a shipped
   model changes with every revision.
3. **The root compares the newly gathered model with the one it kept** from
   its last solve, position by position. Where the rows, the columns, and the
   coefficients are the same, the root starts its solve from its last answer.
   Where they differ, it starts from nothing. Where nothing changed at all,
   it solves nothing and carries its last answer forward.
4. **The answer is proven as a first answer is.** The children confirm their
   parts and price at the answer's prices. Where its parent's engine is exact,
   a master below the root is asked for its price twice: by the model probe,
   and in the first pricing round. A carried answer goes through the same
   exchange.

Between solves, the root keeps its gathered model, its exact engine with that
engine's basis, and its last answer, in memory. A master below the root keeps
only its compiled model. The key `pf.oracle.root_warm` selects what the root
starts from: `on`, the default, starts the exact engine from its last basis
and the GPU engine from its last answer; `exact` does so for the exact engine
alone; `off` keeps nothing. (See
[What the root keeps from one solve to the next](../guide/re-optimization.md#what-the-root-keeps-from-one-solve-to-the-next).)

### Where the time goes

The table gives the parts of two kinds of answer, at both measured sizes, with
NVIDIA cuOpt at the root: a revision that changed the demand of a tenth of the
devices, and a submission that changed nothing (measured on the release commit,
the median run of three). The initial submission took 313.80 s at 4,096 devices
and 547.93 s at 8,192.

| Part, in seconds | Revision, 4,096 devices | Nothing changed, 4,096 devices | Revision, 8,192 devices | Nothing changed, 8,192 devices |
|---|---|---|---|---|
| From the client's start to the root's start | 1.237 | 2.255 | 1.468 | 2.832 |
| Every service takes in the revision | 0.674 | 0.564 | 1.233 | 0.999 |
| The masters below the root ship their models | 1.285 | 1.260 | 2.753 | 3.187 |
| The root assembles its model and compares it | 0.249 | 0.209 | 0.600 | 0.521 |
| The root's solve | 10.502 | 0.048 | 45.605 | 0.098 |
| After the solve, before the pricing | 0.770 | 0.740 | 1.569 | 1.608 |
| Every child prices once | 6.575 | 6.207 | 14.445 | 14.310 |
| The children confirm their parts | 1.322 | 1.369 | 3.136 | 3.386 |
| The rest, up to the answer at the client | 0.284 | 0.405 | 0.588 | 0.695 |
| The whole | 22.898 | 13.057 | 71.397 | 27.637 |

Each column is of the run that holds that submission's median. The whole of a
submission that changed nothing is the sum of its parts; by the client's
clock, which the Results page uses, the same two submissions took 13.05 s and
27.63 s.

Three things stand out:

- **Gathering again is the small part:** 1.3 s at 4,096 devices, and about
  3 s at 8,192.
- **Where nothing changed, the root runs no engine, and about half of the time is the
  one pricing by every child,** in which each master below the root solves its
  own model again. The answer is still proven anew.
- **The root's solve is the largest part of a revision,** and the start from
  the last answer decides how large. At 4,096 devices the solve took 10.502 s
  from the last answer, against 15.958 s from nothing in the initial
  submission. At 8,192 devices the start from the last answer did not help: the
  GPU engine ended after 22.6 s with one constraint outside the tolerance, and
  the root solved again from nothing. (See [When a warm start
  fails](../measurements.md#when-a-warm-start-fails).)

### What a spot update does

A [spot update](../glossary.md#spot-update) changes one model or one data
resource of a definition that is already submitted. In this release:

- **It is delivered locally.** It reaches the services bound to the changed
  resource, and each master above them whose own text changes. An update of
  one leaf's data reaches that leaf and its master, and not the root.
- **It solves nothing.** A master below the root that it reaches takes in the
  new revision at once when it is idle, and otherwise between two of its
  rounds. The root, where the update reaches it, takes it in only when its
  solve has ended. Each drops the models that it gathered. A leaf that it
  reaches holds the update.
- **The answer comes from the submission that follows,** and that submission
  is a whole one: every service takes in the revision, every master gathers
  again, and the root compares and solves as it does at any revision. A
  master that took the update in finds its own model unchanged at that
  submission; a leaf takes its change in then.

No timed run on these pages sent an update document, so its time to an answer
is not measured (open). An update that adds or removes a node, or moves one to
another parent, changes the root's model, so the root starts from nothing at
the next submission. No test of this release solves after such an update.

### What a later release should do (design)

A system that takes in data continuously revises its problem often, and each
revision is small. For such a system, the first gathered solve should be the
only complete one, and every later solve should move only what changed. The
release does not work that way yet, for one reason above all: a master cannot
tell whether a model below it has changed without gathering it and comparing
it.

The steps, the first of which the others need:

1. **A checksum of each model's content,** carried with every shipped model
   and with every reply to a pricing request. The stamp of this release names
   a revision, and not a content.
2. **Masters keep the models that they gathered,** and ask again only for a
   model whose checksum has moved. Only the models on the path from a changed
   node up to the root then travel again.
3. **The root replaces the changed part of the model it kept,** matched by
   name and not by position, and starts from its last answer. A change of
   structure in one child then no longer forces a solve from nothing.
4. **Where the root's prices are unchanged, only a changed child prices
   again.** The bound of the proof is a sum of one term for each child, and
   an unchanged child's last exact price still stands.
5. **A master below the root keeps its columns across a revision,** each one
   checked against its block's current model before it is used.

One part stays global by its nature. Where a change moves the root's prices,
every child prices once at the new prices, because the proof needs each
child's exact price there.

### What this asks of the GPU engine

Today PlasticFog hands the GPU engine the whole gathered model at every
revision that moves a number, with the last answer as its start. In the
direction above, the engine would see the same large model again and again,
with a few bounds and right-hand sides moved each time. Two properties of an
engine then decide the time to an answer:

- **A start from the last answer that holds.** After a small change, the
  answer must still meet the application's tolerance, 1e-9 in the timed runs.
  In the timed revision at 8,192 devices it did not, and the failed start
  cost 22.6 s before the solve from nothing began (measured on the release
  commit).
- **A model that stays loaded.** Only the moved numbers should have to reach
  the engine. PlasticFog does this today for an exact engine: the solver that
  the root kept takes the moved bounds and right-hand sides in place.

The planned addition that lets a node change its own data rests on the same
steps. (See
[Local data updates at a node](../roadmap/index.md#local-data-updates-at-a-node).)

## Settings and limits

Every key that begins `pf.oracle.`, and the other keys that bound the approach,
with each default and what it does, as the source's table of keys gives them:

| Key | Default | What it does |
|---|---|---|
| `pf.oracle.placement` | `all` | which masters solve the fused model of their subtree before a campaign (the table under [Which masters use model gathering](#which-masters-use-model-gathering)) |
| `pf.oracle.dual_step` | `on` | the first round after the seeds is priced at the fused optimum's duals, and its bound filed |
| `pf.oracle.confirm` | `recursive` | a slice is seeded only once its child has confirmed it; `recursive`: a mid also asks its leaf and mid children; `one_level`: a mid checks its leaf children's parts by its copies and declines where its children include mids; `off`: slices are seeded unconfirmed |
| `pf.oracle.confirm_wait_ms` | `5000` | how long a mid waits for a mid child's answer to a confirmation, in milliseconds |
| `pf.oracle.confirm_route` | `auto` | how a candidate incumbent's part is confirmed at a mid whose children include mids: `hull`, it must lie in the convex hull of the points that mid replied with, and nothing is asked below; `recursive`, each mid child is asked in turn; `auto`, `recursive` where that mid's children's models are gathered, `hull` otherwise |
| `pf.oracle.subtree_model` | `gather` | the fused model from the children's own models (`gather`) or from the document's local copies of them (`copy`) |
| `pf.oracle.dump_dir` | none | the directory the root's fused LP is written to, once for each process; none: no file |
| `pf.oracle.mid_full_point` | `off` | a mid's reply carries every column of its recomposed point, not its interface columns alone |
| `pf.oracle.mid_warm` | `auto` | each new campaign of a mid is seeded with the best pooled points of its children; `auto`: at a node whose subtree holds an integer column |
| `pf.oracle.mid_warm_topk` | `4` | how many pooled points of a block that seed takes; 0 is every one |
| `pf.oracle.mid_compress` | `auto` | DIP's column compression at a mid; `auto`: off at a node whose subtree holds an integer column, DIP's own elsewhere |
| `pf.oracle.mid_budget` | `auto` | a mid campaign's budget: `adaptive`, from its own history and a third of its parent's wait, or `window`, its window alone; `auto`: adaptive at an integer node |
| `pf.oracle.integer` | `mip_nodes` | the fused MIP at a placed node whose subtree holds an integer column (`mip_nodes`), or at every placed node (`mip`) |
| `pf.oracle.mip_s` | `10` | the fused MIP's time limit at a node, in seconds |
| `pf.oracle.mip_gap` | `0` | the relative gap at which the fused MIP may stop |
| `pf.oracle.mip_s_mid` | `0` | the fused MIP's time limit at a mid, in seconds; 0 is `pf.oracle.mip_s` |
| `pf.oracle.mip_no_point` | `warm` | where the fused MIP leaves no point within its limit, the campaign starts as one without the integer oracle does (`warm`), or from the seeded plans (`plan`) |
| `pf.oracle.root_exact` | `on` | the root of a tree that holds an oracle prices every node of its search to its end; `node0`: node 0 alone; `off`: DIP's own tail-off and gap limit |
| `pf.oracle.root_compress` | `off` | DIP's column compression at the root of a tree that holds an oracle: `off` sets it to 0, `on` leaves DIP's own |
| `pf.oracle.root_margin_s` | `0` | the root's budget is the campaign's window less this, in seconds; 0 is the mids' own margin, 2 x max(W/10, 5) for a window of W seconds |
| `pf.oracle.root_budget_guard_s` | `60` | the least slack, in seconds, that the root's stop rule leaves before its budget |
| `pf.oracle.root_round_budget` | `0` | the root's search reaches its [honest end](../glossary.md#the-honest-end) after this many pricing rounds; 0 is no limit |
| `pf.oracle.engine` | `auto` | the engine of a placed node's fused LP: the planner's first rule, or that exact engine (`clp`, `highs`) at every placed node |
| `pf.oracle.engine_exact` | `auto` | the exact engine that `auto` takes and the way back solves with; `auto`: CLP below `pf.oracle.engine_exact_min_rows`, HiGHS at or above it |
| `pf.oracle.engine_exact_min_rows` | `50000` | the fused LP's rows at or above which the exact engine is HiGHS |
| `pf.oracle.engine_gpu` | `none` | the GPU engine `auto` may take at the root, `cuopt_pdlp` or `cuopt_barrier`; `none`: no GPU is used |
| `pf.oracle.engine_gpu_min_rows` | `250000` | the fused LP's rows at or above which `auto` takes the GPU engine |
| `pf.oracle.engine_gpu_mip` | `none` | the engine of the root's fused MIP: `none`, CBC; `cuopt`, cuOpt's mixed-integer solve, its point checked, with CBC answering where it is refused or none comes (`mip_engine_fallback=cbc`); `cuopt_heuristics`, the same with cuOpt's primal heuristics alone |
| `pf.oracle.engine_tol` | `1e-9` | the GPU engine's six optimality tolerances |
| `pf.oracle.engine_pcr` | `on` | the GPU engine's first-order method stops on each constraint's own residual |
| `pf.oracle.engine_s` | `0` | the time limit of an engine solve, in seconds; 0 is the rule under [The engine of the solve](#the-engine-of-the-solve) |
| `pf.oracle.point_contract` | `0` | the application contract's tolerance: an inexact engine's point is admitted where every row and bound holds within it times max(1, \|side\|); 0 is strict; named with `pf.contract.row_tol` |
| `pf.oracle.gpu_lock` | `/tmp/pf_gpu.lock` | the host's GPU lock: every GPU solve holds an exclusive lock on this file |
| `pf.oracle.dual_zero` | `1e-7` | up to this, relative to max(1, max\|c\|), the reduced cost of a master-only column with no bound is repaired by moving one dual of its support |
| `pf.oracle.root_warm` | `on` | what the root starts a revision's solve from where the revision changed its fused LP's data alone ([Revisions and spot updates](#revisions-and-spot-updates)) |
| `pf.hosting.gather_chunk_bytes` | `2097152` | the size, in bytes, of the chunks a shipped model's text travels in |
| `pf.hosting.model_wait_s` | `900` | a parent's wait, in seconds, for a child's model before its first campaign; a child whose model does not come in that time leaves its parent unplaced |
| `pf.contract.row_tol` | `1e-9` | the row tolerance of the checks: a row's violation in its own units against this times max(1, \|side\|) |
| `pf.contract.stop_tol` | `1e-6` | the rules' stop tolerance, relative to max(1, \|value\|) |
| `pf.contract.model_probe` | `on` | the model probe: a mid child's shipped model against its own exact price, a detector and not a proof of the model |
| `pf.contract.model_probe_tol` | `1e-6` | the model probe's tolerance, relative to max(1, \|shipped_min\|, \|value\|) |
| `pf.contract.model_probe_cap_s` | `0` | the time limit, in seconds, of the probe's solve of a shipped integer model; 0 is the oracle's limit at the node |
| `pf.contract.window_bound_source` | `gathered` | what stands behind a root's kept bound at a limit: the gathered relaxation (`gathered`), the relaxation of the document's copies (`copies`), `both`, or `none` |
| `pf.contract.copies_are_relaxations` | `0` | `1`: the document declares its copies of its mid children to be relaxations of them |

No key bounds a gathered model's total bytes: a shipped model's chunks are
joined with no cap. The bounds that hold are the chunk's size, above, and the
fused LP's 10,000,000 nonzeros, which no key sets.

The limits that a reader meets are entries of [Known
issues](../known-issues.md): [a coordinator that lacks a child's
model](../known-issues.md#a-coordinator-that-lacks-a-childs-model), [pricing
rounds alone reach no answer](../known-issues.md#pricing-rounds-alone-reach-no-answer),
[integer nodes at round zero](../known-issues.md#integer-nodes-at-round-zero),
[an integer document under the application
contract](../known-issues.md#an-integer-document-under-the-application-contract),
[a cap on pricing rounds](../known-issues.md#a-cap-on-pricing-rounds), [after a
close, a poor starting point](../known-issues.md#after-a-close-a-poor-starting-point),
[a GPU point refused, or a GPU solve too
slow](../known-issues.md#a-gpu-point-refused-or-a-gpu-solve-too-slow), and
[what a proof takes on trust](../known-issues.md#what-a-proof-takes-on-trust).

## Where model gathering is measured and tested

In each timed run of [Results](../measurements.md) in which the root gathers a
model, the root solves it, prices its children at that solve's prices, and has
them confirm its point; [The measured problems](../measurements/problems.md)
gives the models, and [How the measurements were
made](../measurements/method.md) the runs, one of them under [What a run
does](../measurements/method.md#what-a-run-does). [The GPU in the
solution](../gpu.md) states how gathering and [speculative
farming](../speculative-farming/index.md) divide a tree: gathering where a
master can hold the models beneath it, farming where gathering stops ([Where
gathering leaves the GPU](../gpu.md#where-gathering-leaves-the-gpu)).

The tests that hold the approach, each linked to its row:
[`pf_Oracle`](../quality/tests/fast.md#pf_Oracle) and
[`pf_Oracle_Gpu`](../quality/tests/fast.md#pf_Oracle_Gpu), the keys and the
planner; [`pf_GatherKeepsSiblingPrivateColumnsApart`](../quality/tests/fast.md#pf_GatherKeepsSiblingPrivateColumnsApart),
the gathered model; [`pf_LeafConfirmsThePointAsSent`](../quality/tests/fast.md#pf_LeafConfirmsThePointAsSent),
the confirmation; and [`pf_SeedsCloseOnIncumbentAndBound`](../quality/tests/fast.md#pf_SeedsCloseOnIncumbentAndBound)
and [`pf_CertificateNeedsTrustRound`](../quality/tests/fast.md#pf_CertificateNeedsTrustRound),
the close and the words. The [lanes](../glossary.md#lane) that run it end to
end: the example's tree, [`pf_e2e_lfl_k4_wide_root_cpu`](../quality/tests/lanes.md#pf_e2e_lfl_k4_wide_root_cpu);
an integer tree, [`pf_e2e_lfl_x_int_clean`](../quality/tests/lanes.md#pf_e2e_lfl_x_int_clean);
the GPU root under the application contract,
[`pf_e2e_lfl_f5_gpu_root_incumbent_closes`](../quality/tests/lanes.md#pf_e2e_lfl_f5_gpu_root_incumbent_closes);
the root's fused MIP sent to cuOpt,
[`pf_e2e_lfl_x_int_clean_gpu_mip`](../quality/tests/lanes.md#pf_e2e_lfl_x_int_clean_gpu_mip);
and an engine limit that ends every solve of the oracle,
[`pf_e2e_lfl_engine_limit_clp`](../quality/tests/lanes.md#pf_e2e_lfl_engine_limit_clp).

Every key, default, tolerance, and rule on this page is read in the source
(design). The outputs of the example are of one run of the tag's files
(measured on the tag). (See [Labels on other
pages](../measurements.md#labels-on-other-pages).)
