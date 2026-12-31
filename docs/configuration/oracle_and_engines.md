# The oracle and the engines: how a campaign proves, its keys, the GPU lane

This page is the reference for how a PlasticFog [campaign](https://stanmanwplan.github.io/PlasticFog/glossary/#campaign) proves its answer (the
subtree oracle), for what it does where a subtree holds integer columns (the
integer oracle), and for which engine solves a master's fused model (CLP, HiGHS,
or NVIDIA cuOpt on a GPU at the root). Every measured figure on it says the
build it was measured on: the release commit, or an earlier build where the
release did not measure that quantity again. The user documentation site,
<https://stanmanwplan.github.io/PlasticFog/>, carries the same numbers. It is
also the page a reader from the cuOpt team is handed: sections 4 to 7 and
section 9 hold what was measured with cuOpt in the loop, what PlasticFog does
around it, and what it would need from it.

Three things hold with nothing set:

- **the oracle is on** (`pf.oracle.placement=all`): a campaign is proved the
  short way;
- **the GPU is off** (`pf.oracle.engine_gpu=none`): the oracle asks nothing of
  a GPU unless a deployment names an engine;
- **the proof is strict** (`pf.oracle.point_contract=0`, with
  `pf.contract.row_tol` at `1e-9`): the application contract is a named door,
  and no answer is published under a tolerance a deployment did not name. What
  a strict `optimal` promises, and what it does not, is
  `correctness_contract.md`, section 4.

Three kinds of thing are on this page and they are kept apart:

- a **configuration key** (`pf.oracle.<name>`): thirty-five, in three groups
  -- O, the subtree oracle (twelve); I, the integer oracle (ten); E, the
  engines and the GPU lane (thirteen) -- each with one default, set through
  `PF_CONFIG` (see `transport_and_hosting.md`, section 1). A value a key does
  not take is refused by name and the default stands;
- a **hard-wired rule**: no switch and no key. Each is in force wherever the
  path it stands on exists and says what it did on a record line;
- a **test hook** (`PF_TEST_ENGINE_TRACE`, `PF_TEST_BLOCK_ORDER_SEED`):
  compiled into the product, inert unless set; a release runs with each unset.

`pf_Oracle.h` holds the keys' readers and the rules, in the three groups'
order; `pf_Config.h` holds the table of keys. The record lines are named for
what they record (`PF_<NAME> event=...`). One record a master names every rule
and every key of this page as that process holds them:
`PF_ORACLE role=rmp oracle.<rule>=... cfg.oracle.<key>=...`. An environment
variable that is not one of these keys is not read in place of one: a process
that finds a retired one in its environment says so once (`PF_CONFIG refused
retired=<variable> ...`), naming the key or the rule that holds its setting.

## 1. How a campaign proves

A PlasticFog document is a tree of services. A **leaf** is a sub-problem
service: it prices one block of the model. A **master** holds the rows that
couple its children and runs a Dantzig-Wolfe campaign over them in COIN-OR's
Decomposition for Integer Programming framework (DIP): it prices its children until its bound and its point meet. The **root**
is the master the application submits to; a **mid** is a master that is itself
a child, and one whole campaign of a mid is one pricing answer to its parent.

Column generation alone takes one column a child a round, and depth
multiplies the rounds, because every round of a master is a campaign of each
mid below it. The **subtree oracle** is the shorter way to the same proof. A
master at which it is PLACED (`pf.oracle.placement`) does five things at the
start of a campaign:

1. **It holds the gathered model.** Each mid ships its assembled subtree model
   to its parent once per submission, recursively from the leaves, as text in
   chunks (`pf.hosting.gather_chunk_bytes`, `pf.hosting.model_wait_s`:
   `transport_and_hosting.md`, 2.6 and 2.7), under a revision stamp
   (`correctness_contract.md`, section 2). The **fused model** is the master's
   own rows over its children's OWN models, in an extended column space: the
   true model of the subtree, not the document's [stand-in](https://stanmanwplan.github.io/PlasticFog/glossary/#stand-in) for it. Built from
   gathered models the root's fused LP is the whole model of its tree. A
   master one of whose mid children's model has not arrived is not placed for
   that campaign (`oracle.model_missing`). Neither is any master above it ([Known
   issues](https://stanmanwplan.github.io/PlasticFog/known-issues/#a-coordinator-that-lacks-a-childs-model)); a
   design for this case is on the site under [Coordinators that ship no
   model](https://stanmanwplan.github.io/PlasticFog/roadmap/#coordinators-that-ship-no-model).
2. **It solves the fused model** under the campaign's objective, with the
   engine section 4 chooses. The model is assembled once per submission and
   kept for that submission's campaigns: a mid's later campaigns re-solve it
   under their own objective (by the primal simplex from the previous basis
   where the engine is CLP). It is dropped when the master is given a module --
   a new submission or a revision -- and when the submission changes, so a
   master given a second problem never seeds or bounds it from the first's,
   nor checks it under the first's application contract (section 5: every
   seed begins with no point admitted). The root keeps what its next solve
   STARTS from (section 4, `pf.oracle.root_warm`): the LP it solves is still
   the one assembled for the revision, value for value, and its answer is
   judged against that LP's rows.
3. **It seeds, on confirmation.** Each child's part of the fused optimum (its
   SLICE) is validated and entered as the campaign's first column for that
   block. A slice for a mid child is seeded only once that child has
   confirmed it against its own model (`pf.oracle.confirm`); the child checks
   its own rows and asks its own mid children in turn. A block the master hosts
   in its own process (`placement.local`) has no child to ask: its slice is
   seeded as it stands, since the master's model of it is the block's own, and
   its exact price at the fused LP's duals is the master's own solve of it, as
   in a pricing round (`PF_LOCAL_SOLVE`). A slice a child declines is not
   seeded.
4. **It takes the dual step** (`pf.oracle.dual_step`). The fused optimum's
   duals give one price vector, u*, and the first pricing round after the
   seeds is priced at it: every child is asked, exactly, all of them
   together. (A mid child that the probe before the seed already priced at u*
   is asked again in this round, and answers from a warm state:
   `correctness_contract.md`, section 8, item 4. Where the node goes on to
   the plans at u* instead, those replies are the plans' and nobody is asked
   twice.) From their answers PlasticFog forms the Lagrangian bound at u*,
   which is valid for any price vector (weak duality), files it, and keeps
   DIP's own bound for that round from standing above it: in the round priced
   at u* the bound filed is L(u*) alone. A block's term is the lower of the
   child's carried bound and its point wherever the reply carries a bound,
   whatever its word; else its child's exact minimum where the reply's proof
   word is `proven` (or the block is the master's own). A `proven` reply whose
   carried bound lies below its point by more than 1e-12 x max(1, |point|)
   leaves the round inexact; within that allowance it stands as proven and
   the bound takes the carried bound in the point's place. A reply with
   neither a proof nor a bound leaves the bound unformed, and a feasible column is never a
   term. A master-only column's term is its reduced cost at its finite bound;
   one pointing at an infinite bound is repaired, and what the repair leaves
   takes its term at the column's implied bound -- from the node's own rows,
   else from its children's rows as the node holds them -- or leaves the step
   unarmed where none is implied (2.3, `pf.oracle.dual_zero`):

   ```
   u*     = (pi*, alpha*)     pi*:       the fused optimum's duals on the master's own rows
                              alpha*(b): block b's slice priced at pi*, (c(b) - pi* A(b)) x*(b)
   L(u*)  = pi* . (the rows' sides) + (the master-only columns' term) + sum over blocks of v(b)
                              v(b):      child b's own exact minimum of (c(b) - pi* A(b)) x
   ```

5. **It stops in one round.** The seeded master stands at the fused optimum;
   where its value and L(u*) are within the stop tolerance
   (`pf.contract.stop_tol`, read by the override guard:
   `correctness_contract.md`, section 2) the campaign ends proven in that
   round. Otherwise column generation goes on from the master's own duals.

Measured on the release commit, the first document of the 4,096-device tree
was answered `proven` 539.33 s after its submission with HiGHS at the root, the
keys at their defaults (one run), and `proven_under_contract` 313.80 s after it
with the GPU at the root (section 4; the median of three runs). Without the
oracle (`pf.oracle.placement=none`) a campaign is column generation from the
master's own duals.

**What "one round" means.** One exact price exchange with every child, at u*.
A results envelope counts it as `rounds` 1 where the exchange is DIP's first
pricing round (an LP node's dual step), and as `rounds` 0 where it is made
before DIP's first round: at a node whose fused MIP certifies (section 3:
every child is still priced once, exactly, at u*, one after another, for the
bound filed beside the certificate -- the [trust-price round](https://stanmanwplan.github.io/PlasticFog/glossary/#trust-round), and the answer
reads `proven` only where it was complete; else `proven_under_contract`,
`contract=shipped_models`: `correctness_contract.md`, section 2) and at a
root that closes under the application contract (section 5).

**What the proof rests on.** The fused model only steers. Every column a
child returns is admitted at its true reduced cost, and L(u*) is formed from
the children's own exact prices, so the dual step's proof does not rest on
what was gathered: an LP node whose gathered model is false is corrected by
its round of true pricing (`x_lpmip_tighten`: correct in 8 rounds).
One admission device moves a convexity price on purpose: at an integer node
with no seeded slice, an integer block's price in u* is raised by
max(1, |alpha|) so that DIP admits the plan priced there; L(u*) does not
read alpha and that round never ends the node, so it is an admission
device, not a bound. Where the proof does rest on the shipped models -- the
fused MIP's certificate -- the [model probe](https://stanmanwplan.github.io/PlasticFog/glossary/#model-probe) guards it
(`correctness_contract.md`, sections 5 and 6), and the answer reads
`proven` only where the live bound of a complete trust-price round closes the
certificate (L(u*) within the stop tolerance of the certified value); otherwise
`proven_under_contract`, `contract=shipped_models`.

**When it does not close, and what it trusts.** A model that has not arrived,
a slice that is declined or rejected, or a gap beyond the stop tolerance
leaves the campaign pricing from whatever was seeded. A fused-MIP certificate
also depends on the correctness of the models the children ship and their
confirmations of private rows. Probe agreement does not prove model identity:
a shipped model can agree at every probed price and differ elsewhere, allowing
an `optimal` answer for the wrong model. Such an answer reads
`proven_under_contract`, with `contract=shipped_models`, wherever the live bound
does not close its certificate: the four-plan example in
`correctness_contract.md`, section 9, question 10 certifies 10 where the true
optimum is 1, and reads `optimal` / `proven_under_contract` 10. The
missing-model and declined-slice fallback does not remove that trust
requirement.

**What a [results document](https://stanmanwplan.github.io/PlasticFog/glossary/#results-document) shows.** Where the fused MIP certifies a node, its
results document says `rounds` 0 and carries the diagnostics lines
`true_bound=`, `proof=certified_mip;...`, `bound_lagrangian=`, and
`model_probe:` (section 3).

## 2. The keys

Each table says what a key is. Each key's kind, its default, and what the
default rests on are in the one table of every key, [keys.md](keys.md).

### 2.1 O: the subtree oracle

| key | what it is |
|---|---|
| `pf.oracle.placement` | which masters solve the fused model of their subtree before a campaign. `all`: every mid and the root. `mids`: every mid; wherever the dual step is on (the default), the mids none of whose children is a mid: the same set as `frontier`. `frontier`: the mids none of whose children is a mid. `none`: no master; the campaign is the one before the oracle, with every rule of this page and of `correctness_contract.md` in force. A leaf is not a master: nothing is placed there. |
| `pf.oracle.dual_step` | the first round after seeding is priced at the fused optimum's duals, each child once and exactly, and the Lagrangian bound there is filed (section 1, step 4). `off`: the seeds alone. In force where a master is placed. A service refuses it together with DIP's own dual stabilization (a switch that is not this page's). |
| `pf.oracle.confirm` | a slice for a child is seeded only once the child has confirmed it against its own live model: a mid against its rows and its children, a leaf by one [point check](https://stanmanwplan.github.io/PlasticFog/glossary/#point-check) against the model it prices with -- a linear plan (a fused LP's part) at the tolerance its request names, with no integrality, an integer plan at `pf.contract.row_tol`, which the application contract's `pf.oracle.point_contract` does not widen, with every integer integral. `recursive`: a mid asked to confirm checks its own rows and its leaf children's copies, and asks each leaf child for its point check and each mid child one level down, answering CONFIRMED only when all do; else DECLINED with the worst residual, the declining node, and its depth. `one_level`: the child answers for its own level (a mid by its rows and its leaf children's copies) and declines where its own children include mids. `off`: slices are seeded unconfirmed where the model is gathered; where it is built from copies a master over mids is then not placed. A leaf's check is recorded `PF_ORACLE_CONFIRM event=leaf_check` with the plan's kind (`exact=0\|1`), its tolerance and its verdict. A node asks its leaf children together: every leaf child's request is sent before any reply is awaited, and each is awaited to its own limit, as a request sent alone is -- 60 s, or the child's own reply limit where that is shorter, under the campaign's window, counted from the moment its request went. A reply that comes after its own limit is not read, whatever its siblings' limits. The replies are judged and seeded in block order, each as soon as it and those before it are in; a mid child is asked alone, in its turn in that order. The record `PF_ORACLE_CONFIRM event=asked_together ... asked=together leaves= blocks= children= not_sent= bounds_s= publish_ms=` names the leaves asked and, in their order, the seconds each is awaited. |
| `pf.oracle.confirm_wait_ms` | how long a mid waits for a mid child's answer to a confirmation it sent one level down; a child that does not answer in time has declined, by name |
| `pf.oracle.confirm_route` | how a CANDIDATE incumbent's part is confirmed at a mid whose children include mids. `hull`: a single matching stored point can be confirmed locally. `recursive`: the mid completes the point and asks its mid children, one level down. `auto`: the children where every mid child's model is gathered, the ledger otherwise. A mixture of multiple ledger points always requires confirmation by every mid child under all three values. Where the children are all leaves the part is checked as sent, then against a completed ledger point if needed. |
| `pf.oracle.subtree_model` | the fused model is built from the children's own models, gathered up the tree before the first campaign, or from the document's local copies of them. With `copy` the gathered relaxation is also not there to stand behind a root's bound at a limit (`correctness_contract.md`, section 5, `pf.contract.window_bound_source`). |
| `pf.oracle.dump_dir` | the ROOT's fused LP is written there once per process (`root_<id>_fused.mps` and `.json`). A missing directory is made; one that cannot be made or written is one record (`PF_ORACLE_DUMP event=skipped`) and no dump, never an `error`. Where it is named, the library's log of a cuOpt solve is written there too (2.3). |
| `pf.oracle.mid_full_point` | a mid's reply carries every column of its recomposed point, not its interface columns alone: for a parent that checks a point against a local copy of the mid's whole subtree |
| `pf.oracle.mid_warm` | each new campaign of a mid is seeded with the best pooled points of its children, after the oracle's own columns. `auto`: at an integer node (the node's arm, below). |
| `pf.oracle.mid_warm_topk` | how many pooled points a block the warm seed takes, the cheapest at this campaign's objective; `0` is every pooled point |
| `pf.oracle.mid_compress` | DIP's column compression at a mid (`CompressColumns`): `on` files 1, `off` files 0; `auto` files 0 at an integer node and nothing (DIP's own) at an LP node |
| `pf.oracle.mid_budget` | a mid campaign's budget. `adaptive`: a call budget of clamp(2 x the median DIP price calls of its last 8 completed campaigns, 16, 512), 64 until it has eight, and a seconds budget of a third of the parent wait estimated from this mid's local clock and limits; the parent's actual remaining time can differ. `window`: the campaign's window alone. `auto`: `adaptive` at an integer node, `window` at an LP node. A budget ends the node honestly (`correctness_contract.md`, section 2). |

**The node's arm.** Three of these keys describe a mid's own campaign, and
their default, `auto`, is not one value: it follows the ARM of the node. A
master in whose subtree an integer column has been seen runs the integer arm;
one whose subtree is pure LP runs the LP arm.

| | at an integer node | at an LP node |
|---|---|---|
| `pf.oracle.mid_warm` | on: each new campaign seeded with the 4 cheapest pooled points a block | off |
| `pf.oracle.mid_compress` | off: `CompressColumns` filed 0 | DIP's own: nothing filed |
| `pf.oracle.mid_budget` | `adaptive` | `window` |

The warm seed, the compression filing, and the adaptive budget serve a search
over integer leaves; the LP arm leaves an LP campaign's path as DIP takes it.

A master service hosts one node. Its arm is read before anything of a
campaign that follows it, and is integer once an integer column has been seen
in the node's own assembled model, in a seed's fused model, or in the
campaign's own model; until then it is the LP arm. A change of arm is one
record: `PF_ORACLE_ARM event=campaign service=<id> ... arm=integer|lp warm=
warm_topk= compress= budget=`. A deployment that names `on`, `off`,
`adaptive`, or `window` gets that value at every mid, whatever its arm.

### 2.2 I: the integer oracle

| key | what it is |
|---|---|
| `pf.oracle.integer` | where the fused MIP is solved (section 3): at a placed node whose subtree holds an integer column (`mip_nodes`), or at every placed node (`mip`). It stands on the dual step at a placed node. |
| `pf.oracle.mip_s` | the fused MIP's time cap at a node, seconds |
| `pf.oracle.mip_gap` | the relative gap at which the fused MIP may stop |
| `pf.oracle.mip_s_mid` | the cap at a mid; `0` is `pf.oracle.mip_s` |
| `pf.oracle.mip_no_point` | what a node does when its capped fused MIP leaves no point. `warm`: its campaign starts as one without the integer oracle does. `plan`: from the plans seeded at the fused duals. |
| `pf.oracle.root_exact` | the root of a tree that holds an oracle prices every node of its search to its end (DIP's `MasterGapLimit` at 1e-12, tail-off disabled): the bound is firm. `node0`: while node 0 is processed only. `off`: DIP's own. Nothing is filed at a mid, or where no master is placed. Record: `PF_ROOT_EXACT filed ...`. |
| `pf.oracle.root_compress` | DIP's column compression at the ROOT of a tree that holds an oracle (`pf.oracle.placement` `all`, `mids`, or `frontier`): `off` files 0, as the integer arm files it at mids; `on` files nothing (DIP's own, 1). Not read at a mid, nor where no master is placed: under `pf.oracle.placement=none` DIP's own compression stays. Record: `PF_ORACLE_ROOT_DIP filed DECOMP CompressColumns=0 role=root`. |
| `pf.oracle.root_margin_s` | the root's budget is the campaign's window W less this, seconds; `0` is the mids' own margin, 2 x max(W/10, 5) |
| `pf.oracle.root_budget_guard_s` | the least slack the root's stop rule leaves before its budget: the root stops at the first round end where its WORKED time (below) plus the larger of its longest worked round and this reaches the budget. The guard is never taken above HALF OF WHAT THE BUDGET HAD LEFT when the campaign's first checked round began: a guard sized for a long window would otherwise exceed a short window's whole budget, or what a campaign that waited for admission began with, and end the campaign at its first round's end (at W = 60 the budget is 48 s, which a guard of 60 s would exceed whole). For a campaign that begins with the whole budget the cap does not act from W = 150 (a budget of 120 s) on |
| `pf.oracle.root_round_budget` | the root's search ends honestly (`iteration_limit`, its valid bound) after this many pricing rounds; `0` is none |

**The campaign's limit is the document's.** W is the application's [results
window](https://stanmanwplan.github.io/PlasticFog/glossary/#results-window) (`execution.results.waitSeconds`, or the application's `--wait`),
which every master's module carries as a duration. Each master measures from
its own local campaign origin and excludes its own holds. A root reserves
max(W/10, 5) seconds and its direct mids reserve twice that amount locally;
these reserves do not guarantee an absolute parent/child deadline order.
Delayed admission, unequal holds, or a shorter parent limit can make a parent
expire first. The root's budget is W less `pf.oracle.root_margin_s`; its
default uses two margins, with the guard applied to the root's worked time:

| W, seconds | 300 | 600 | 900 | 1,200 | 1,800 | 2,400 |
|---|---|---|---|---|---|---|
| the root's budget | 240 | 480 | 720 | 960 | 1,440 | 1,920 |

A campaign with no window (an application that does not wait) has no budget;
neither has one whose margin would leave nothing (W = 10 s), and its window
alone ends it. The budget is not a number of seconds a deployment gives a
process: it is derived from W, so that the root's budget and its mids'
windows cannot be set apart by hand, and a constant would not do either:
240 s is the margin at W = 1,200 and would leave a root 60 s at W = 300.

The records: `PF_ROOT_BUDGET event=check|budget_hit ... budget_s=
budget=window_less_margin held_s=` (with the guard set, `guard_s= slack_s=
left_at_start_s=`).

**A hold is not the campaign's.** A master honors a pause at the head of
every pricing round and, where it holds an oracle, before the oracle's first
exchange of a campaign and at the head of every later exchange with its
children (the gather, the confirmation, the price at the fused duals), by the
same hold and with the same records (`PF_CONTROL: RMP <id> is paused at a
round boundary; waiting for cmd_RESUME.`, then `... released from pause`). The
time a master is held is not its campaign's. Its own campaign clock leaves its
pauses out; a held master states its held time on its answer, in the reply
option `HELD` (ms, present only when there was a hold; `PF_CAMPAIGN_HOLD
event=said service= parent_iter= held_ms=`), and its parent records it
(`event=child_held service= child= held_ms=`). The root's stop rule therefore
compares WORKED time with its budget: the campaign clock's elapsed time less
what its child masters were held, and each round's length less the root's own
pause and its children's holds inside that round. A mid's seconds budget is
compared with worked time in the same way: its own pauses and its child
masters' holds since its inner campaign began are taken out, whether or not an
oracle is placed. A campaign's clock starts at its module's ARRIVAL: a master
already paused when it adopts a problem starts that clock stopped at the
adoption, so the time the problem waited between its arrival and its
adoption counts as the campaign's even where the pause was already in force;
a root's rerun starts its clock again. The reply waits and the
window are untouched: the window still binds, and a campaign a hold leaves no
time for ends at the window (`time_limit`). The nested [lanes](https://stanmanwplan.github.io/PlasticFog/glossary/#lane) `pf_e2e_pf003m_pause_line_m` and
`pf_e2e_pf003m_pause_plant` hold a mid 50 s and the root 55 s under a window
of 60 s, and expect the answer after the hold.

### 2.3 E: the engines and the GPU lane

| key | what it is |
|---|---|
| `pf.oracle.engine` | the engine of a placed node's fused LP. `auto`: the planner's first rule (section 4). `clp`, `highs`: that exact engine at every placed node, and no GPU whatever `pf.oracle.engine_gpu` names. A GPU engine is not a value of this key. |
| `pf.oracle.engine_exact` | the exact engine `auto` takes, and the engine the way back solves with (section 6). `auto`: by the fused LP's rows: `clp` below `pf.oracle.engine_exact_min_rows`, `highs` at or above it. |
| `pf.oracle.engine_exact_min_rows` | the fused LP's rows at or above which the exact engine is HiGHS |
| `pf.oracle.engine_gpu` | the GPU engine `auto` may take, at the ROOT alone, where the root's fused LP has at least `pf.oracle.engine_gpu_min_rows` rows. `none`: no GPU is used. No submission is refused for it: the submitting host's GPU says nothing about the root's. Where the root's host has no library or no GPU, the engine's solve is refused when it is to be made, the probe's outcome on the record (`PF_ORACLE_ENGINE event=refused`), and the way back answers with the exact engine (section 4). |
| `pf.oracle.engine_gpu_min_rows` | the root's fused LP's rows at or above which `auto` takes the GPU engine |
| `pf.oracle.engine_gpu_mip` | the engine of the ROOT's fused MIP (2.2). `none`: CBC. `cuopt`: cuOpt's mixed-integer solve, handed the fused MIP's cap (`pf.oracle.mip_s`) as its time limit and its gap (`pf.oracle.mip_gap`), under the host's GPU lock; `cuopt_heuristics`: the same with its primal heuristics alone. Only its point is read: the product checks it (every row at the row tolerance on the side's scale, every column within its bounds, every integer column within 1e-6 of an integer) and polishes it as CBC's. An admitted point is the root's incumbent with no proof and no bound, so the root issues no [round-zero](https://stanmanwplan.github.io/PlasticFog/glossary/#round-zero) certificate on it: it prices on, and its word is the pricing's. A refused point, a failed solve (an exception out of the engine's call among them: `engine_status=exception`, its text as `engine_why`) or none: CBC answers the same model under the same cap and gap (`mip_engine_fallback=cbc` on the answer), and the word is the one CBC's answer gives. A mid never takes it. No submission is refused for it: the submitting host's GPU says nothing about the root's. Where the root's host has no library, no integer interface in it or no GPU, the engine's solve is refused when it is to be made (`engine_status=refused` on its record, the reason as `engine_why`), and CBC answers the same model (`mip_engine_fallback=cbc why=engine_failed`). Records: `PF_ORACLE_INTEGER event=engine`, `PF_ENGINE_FALLBACK arm=mip`. |
| `pf.oracle.engine_tol` | the GPU engine's six optimality tolerances (absolute and relative; primal, dual, gap) |
| `pf.oracle.engine_pcr` | the primal-dual hybrid gradient for linear programming (PDLP) stops on each constraint's own residual (cuOpt's `per_constraint_residual`), the form of PlasticFog's row check, where its default stops on a norm over all of them. Not read under barrier. |
| `pf.oracle.engine_s` | an engine solve's time limit, seconds. `0` is the rule below; a positive value is the limit of EVERY engine solve, exact or GPU: a GPU solve whose library refuses the limit is not made (the engine's failure, and the way back is taken). |
| `pf.oracle.point_contract` | the application contract's tolerance (section 5), named with its pair, `pf.contract.row_tol`, the row tolerance every point is checked at. `0` is strict: an inexact engine's point is never seeded. |
| `pf.oracle.gpu_lock` | the host's GPU lock: every GPU solve holds an exclusive lock on this file for the solve |
| `pf.oracle.dual_zero` | the upper edge of the dual step's REPAIR band, relative to max(1, max\|c\|) of the campaign's objective |
| `pf.oracle.root_warm` | what the ROOT starts a revision's solve from where the revision changed its fused LP's data alone (section 4, "The root across revisions"). `on`: the exact engine from its last basis, PDLP from the point of its last answer; `exact`: the exact engine alone, the GPU engine solving cold; `off`: nothing is kept, every solve starts cold and no `PF_ORACLE_START` record is written. Under `on` and `exact`, a revision that moved nothing is not solved: the answer kept is carried forward through the checks (`start=kept why=unchanged`). Not read at a mid. |

**`pf.oracle.engine_s`: the rule at 0.** The exact engine's limit scales with
the fused LP's rows, `max(300, 2 x 236 x (rows / 266,964)^2.768)` seconds:
300 s up to 226,645 rows, 472 s at 266,964, 3,210 s at 533,638. The rule's
constants are HiGHS's walls on the fused LPs of three roots with a margin of
two, as `pf_Config.h` states them beside the rule
(`transport_and_hosting.md`, section 7). A GPU engine's limit is 300 s at
every size: a GPU solve that does not converge spends its WHOLE limit before
the way back acts, so a longer limit only makes that cost more (section 9,
item 1). A solve its limit ends is recorded `engine_timeout=1`. For a GPU
engine the way back then answers. For an exact engine nothing stands behind
it: that node is not seeded and goes on pricing as it would without the
oracle.

**Which verdict says the limit ended a solve: the engine's own.** CLP's status
3 with secondary status 9, HiGHS's time-limit status, cuOpt's time-limit
termination -- never PlasticFog's clock read after the solve returns. A limit
below the engine's first look at its deadline (a sub-millisecond one) has
passed by then whatever ended the solve, and a solve the engine ended
otherwise (a model it proved infeasible) keeps its own word. The services'
engines read CLP the same way. The limit binds EVERY engine solve of the
oracle, the auxiliary ones too: the copy-row rule's, the confirmation's hull
and its least-deviation mix, the model probe's, the window's probe. A check
whose solve the limit ended claims nothing about the model it could not solve.
It names the model not solved, with the limit (`model_not_solved;limit_s=`),
never that the model is infeasible or a point outside a hull, and what rests
on it takes the honest minimum: a candidate it was to confirm is refused, and
a proof that needed it is withheld. The lane `engine_limit_clp` (a nanosecond)
answers `feasible` / `unproven` so; its twin `engine_limit_clp_ample` (10 s,
a limit that does not fire) proves the cell's optimum to the digit. A named limit is one number for both kinds of engine.
The fused MIP's POLISH is an engine solve too (CLP, over the columns the tree
left continuous) and runs under the same limit, by the same rule on the same
rows; the model probe's shipped-side solves polish under it as well. A polish
its limit ends leaves no polished point (`polish_ok=0 polish_timed_out=1`
beside `polish_limit_s=` on the `event=mip` record), and the node goes on as
it does when the tree's cap leaves it without a point.

**The lock and the library's log.** Every cuOpt solve of a host holds an
exclusive lock on `pf.oracle.gpu_lock` from before the solve to after it, and
its record says how long it waited and whether it held it (`gpu_lock_wait_ms=`,
`gpu_lock_held=`). The file is made by its first user. Its scope is ONE host:
it serializes the GPU solves of the processes of that host that name the same
file, and a standalone solver run on the same GPU should take it too. With
the GPU at the root alone it is taken once a submission. A file that cannot be
opened does not stop the solve: it goes on unlocked and its record says
`gpu_lock_held=0`. Two [constellations](https://stanmanwplan.github.io/PlasticFog/glossary/#constellation) contending for one GPU, and a second
GPU host, were not measured.

Every cuOpt solve also writes the library's own log to a file of its own,
named on the solve's record (`engine_log=`):
`cuopt_<service>_<pid>_<n>.log`, in `pf.oracle.dump_dir` where one is named,
else in the directory the process started in. The console log stays off.

**Where a GPU engine is named, DIP's `TolZero` is filed at 1e-12.** DIP drops
a master column's coefficients below `TolZero`, 1e-6 by its default. An exact
engine's point survives that; an inexact engine's does not: the coefficients
dropped from the master columns built from an interior point's slices leave
the recomposed point off its balance rows by their size, and at 1e-12 none of
that size is dropped. It is filed for every master of a process whose
deployment names a GPU engine, and only there; elsewhere DIP's 1e-6 stands.
The `PF_ORACLE` record says which (`oracle.tolzero_filed=1e-12`, or `-`).

**`pf.oracle.dual_zero`: a repair band, not a zeroing.** The bound L(u*) has
a term for every column that belongs to the master alone. Where such a column
is free (or free on one side) and its reduced cost d points at the infinite
side, the term over the column's own bounds is minus infinity. d is repaired
where the repair reaches it, and what the repair leaves is never counted as
zero: its term is taken at the bound that rows imply for the column:

| the reduced cost | what is done | on the record (`PF_ORACLE_STEP event=dual_prepare`) |
|---|---|---|
| up to `pf.oracle.dual_zero` x max(1, max\|c\|) of the campaign's objective, roundoff-sized ones included | REPAIRED: one dual of the column's support is moved by d/a (an equality row's by preference, a one-sided row's when the move keeps its sign), so that d is exactly zero; the children are priced at the repaired vector and the bound formed there is valid for it | `mo_repaired=`, `mo_repaired_max=`, `mo_repaired_cols=` (the first eight columns: each with its d, the row whose dual moved, and the move), `dual_zero=` |
| a residual the repair leaves (not reached by the band, or not zeroed by the move: one dual serves many columns, and the bound's own sum absorbs a move below its last digit), of any size | ITS TERM ENTERS THE BOUND at the column's implied bound on the side d points to, propagated through rows and rounded outward: from the node's own rows and column bounds where they give one at least as tight as the fused LP's (`class=node_rows`: it rests on nothing else), else from the fused LP with each child's rows as the node holds them, gathered or the leaf copy (`class=child_rows`: it rests on each named child's true feasible set lying inside the model it shipped, which is not confirmed when the plan executes) (`correctness_contract.md`, section 4, the tolerance chain) | one line each, `event=dual_residual included= col= d= x= class= implied_bound= term= children= floor_test= floor= duals=`; `terms_own=`, `terms_own_effect=`, `terms_node_rows=`, `terms_node_rows_effect=`, `terms_child_rows=`, `terms_child_rows_effect=`, `terms_child_rows_by_child=`, `residual_max=`, `residual_effect_abs=`, `implied_rounds=` |
| a residual whose column no row closes on that side, the children's rows included | the dual step is not armed for that campaign, the column and its d named; the campaign prices on | `event=dual_prepare_skipped why=infinite_bound master_only_col= d=`, with `floor_test=`, `implied_bound=none`, `reason=no_implied_bound`, `terms_withheld=`, `terms_withheld_reasons=`, and the classes' counts |

A reduced cost is never read as zero, however small and whatever its
roundoff: weak duality does not hold for a nonzero d on an infinite side,
and a residual read as zero puts the bound above the optimum by up to d x,
however small d is (a free column at 2^47 with d = -3.55e-15: 0.5 above an
optimum of 0). The repair reaches down to what the arithmetic cannot
see, and what it leaves enters the bound as a term at the column's implied
bound, so no residual is read away. The relative
1e-9 x max(1, max\|c\|) is still printed on the record (`d_zero=`) and
decides nothing.

Under an inexact engine every such column is repaired whatever its size
(`repair_scope=inexact_engine`). 1e-7 is the dual
feasibility tolerance of CLP and of HiGHS, inside which each calls a reduced
cost zero. It is a repair and not a larger zero because a zero is not free:
a reduced cost read as zero, however small, can put the bound above the
optimum (the free column above).

Why the band exists: a child's exact engine can leave a row dual of the wrong
sign inside its own tolerance; the dual step's preparation zeroes it, a valid
act, and a free master-only column on that row is left with a reduced cost of
that size. Unrepaired, that child cannot form its bound and prices on;
repaired, it is armed. Section 7, item 8, gives the sizes repaired in the
measured runs.

### 2.4 The rules with no key

Each is in force with nothing set and has its record. Four rules of
`correctness_contract.md` are of this kind too, with no key that turns them
off: the exact re-ask, the window's bound, the model probe, and the gathered
source behind a bound at a limit.

| rule | what it does | record |
|---|---|---|
| **The mid's pool** | a mid keeps the points its children returned in a submission (512 a block), cleared at every model boundary; the oracle's seeds are entered in its ledger | `phase=pool` |
| **Honest mids, and the guard over them** | a mid files `proven` only when its own records prove it, and carries its true bound beside every token; a parent re-asks what was not proven (at most 3 times inside one pricing call), feeds DIP a valid bound and records every unguarded decision | `PF_HONEST_MID gate ...`, `PF_REASK_EXACT event=...` |
| **No local fallback for a remote block** | DIP's built-in fallback never prices a remote block and claims the result for the block. A block the [failure policy](https://stanmanwplan.github.io/PlasticFog/glossary/#failure-policy) substitutes is priced so, on the master's own copy of it, as a STAND-IN, and the campaign over it claims no proof (below) | `PF_CONTRACT_SETTINGS gate ...`; `PF_HOSTING event=substitute ... by=stand_in`; `PF_CONTRACT_HONEST_END event=stand_in` |
| **The window exit** | a master whose window runs out ends its campaign at the next round boundary with its valid bound (a root: `time_limit`; a mid: `inner_truncated`) | `PF_WINDOW_EXIT event=window_exit` |
| **The exactness rules** | the published bestBound is the search's true bound; the two gap rules are absolute at the root and at mids; a round is exact only when every reply is `proven`; the root's candidate value is recomputed from its column selection beyond noise; a zero optimum is an optimum; every outgoing point is checked against its sender's own rows; a node with nothing to branch on whose last exact round priced inside the admission threshold may stop | `PF_HOOK_SETTINGS`, `PF_EXACT_INCUMBENT event=...`, `PF_STOP_RESOLVABLE ...` |
| **The re-ask loop's stop** | twenty identical inexact answers to one request end the campaign with the named error `protocol.reask_loop` | the error |
| **The primal re-solve** | the fused LP is re-solved under a changed objective by the primal simplex from the previous basis (CLP; another engine solves cold) | `resolve=primal` on the seed line |
| **The prices at u\* asked together** | the exact price requests at the fused duals go to every child at once, under one wait budget | `PF_USTAR_PRICES event=step ... parallel=1` |
| **The probe beside the prices** | in the model probe before the seed the children's exact prices are published first and the shipped-side minima are solved while they are in flight; the comparison is made when both are in | `PF_PROBE_FIRST event=probed ... asked=together overlap=1`; `PF_USTAR_PRICES event=step ... overlap=1 prices_ms= beside_ms=` |
| **Branching in the master; an `error` carries its bound; the eval-fathom** | DIP's branching is enforced in the master (a remote block cannot take a branching row); an `error` carries the root's running valid bound and its best checked incumbent; a node with nothing to branch on that is fully priced out is fathomed, with its record | `PF_BRANCH_IN_MASTER filed ...`, `PF_ERROR_BOUND event=...` |
| **The polish and the exact plan confirmation** | section 3 | `PF_ORACLE_CONFIRM event=check ... exact=1` |
| **The root's budget is derived** | 2.2 | `PF_ROOT_BUDGET ... budget=window_less_margin` |
| **The way back** | section 6 | `PF_ENGINE_FALLBACK event=fired\|not_fired` |
| **The close and the word under the contract** | section 5 | `PF_ORACLE_INTEGER event=round_zero ... abs_tol= close_scale=`; `PF_PROOF_WORD_RULE event=envelope` |
| **The close on the incumbent** | section 5 (the close); `correctness_contract.md`, section 2 (the override guard) | `PF_SEEDS_CLOSE event=offer\|decided ... way= closed=`; diagnostic `seeds_close=<way>`. Where it closes, `PF_ORACLE_INTEGER event=round_zero` still says `closed=0`: the close on the master's value did not close. A count of the campaigns closed at round zero reads both lines: `PF_ORACLE_INTEGER event=round_zero ... closed=1` and `PF_SEEDS_CLOSE event=decided ... closed=1` |
| **`TolZero` where a GPU engine is named** | 2.3 | `oracle.tolzero_filed=` |
| **The lock's hold and the library's log** | 2.3 | `gpu_lock_wait_ms= gpu_lock_held= engine_log=` |

**The substitute: the block's own model, or a stand-in.** A block a master
hosts in its own process by designation (`placement.local`; the envelope's
`localBlocks`) is priced by the block's own model: it is not a substitute, and
nothing here changes it. A substitute is the other case. When a remote child
does not answer -- a reply timeout, a reported failure, a pause, a stop -- and
its failure policy is `substitute`, the master prices that block on its OWN
COPY of it, by the solver library's built-in pricing
(`mechanism=dip_cbc_fallback`). The copy is the document's statement of the block, not the
service's own model: a STAND-IN, and the product has no substitute that
carries the block's own model. A campaign that finishes over a stand-in has
solved the document with the copy in the block's place, so it claims no proof
of the original problem: where its search says optimal it is `feasible` /
`unproven` (the application exits 10), its bound is not its own search's but
the best valid one kept from the rounds before the first substitution of
either kind, its own or one a master below reported (`source=phase2_round`;
else none, `bound_source=none`) -- where only a master below it priced a
stand-in, the root publishes no bound --, a mid over a stand-in
never answers its parent `proven`, and the answer names the services stood in
for (`stand_in=`; `correctness_contract.md`, sections 1 and 2). Records:
`PF_HOSTING event=substitute role=rmp|mid service= block= child= cause=
by=stand_in model=parent_copy mechanism=dip_cbc_fallback round=` once per
block, when the stand-in first prices it; `PF_CONTRACT_HONEST_END
event=stand_in` at the campaign's end and `event=stand_in_published` at the
publish. Every other remote block keeps the rule: a keep-alive column (from
the last point a column of the block was built from in the campaign, a
certifier's answer included, a pooled point, or the oracle's seed), or the
named end `pf.remote_block_lost`.

## 3. The integer oracle and its trade

At a placed node whose subtree holds an integer column the fused model is
solved WITH its integer marks: the **fused MIP**, by CBC under the two caps
(`pf.oracle.mip_s`, `pf.oracle.mip_gap`). Its point is **polished** (each
integer column rounded and fixed, the rest re-solved by CLP at 1e-9, so that a
plan is integral exactly), and every child's part of it, its PLAN, is
**confirmed exactly** by that child: its rows and bounds at `pf.contract.row_tol` on each row's own scale, which the application contract's
`pf.oracle.point_contract` does not widen, and no integer off at all, down
to the leaves, each of which checks its part against the model it prices with. Where the MIP's search completed, every plan was confirmed and
seeded, the point was accepted at the MIP's value and the certificate's gap
check passes, the node is certified: no pricing round, `proof=certified_mip`
with what it rests on beside it (`correctness_contract.md`, sections 1, 2, and
6). The like-for-like suite's twelve integer cases are proved so, at round 0
(`pf_e2e_lfl_twelve`, `tests/e2e/README.md`).

A capped MIP that leaves a point seeds it and the campaign goes on with the
MIP's bound filed; one that leaves no point is `pf.oracle.mip_no_point`. A
capped solve makes the campaign a function of the machine's load: how far the
search got by its cap decides the point it leaves, and the campaign's path
with it.

**Where it stops certifying, and the exact root.** On a large integer tree the
root's search does not close inside its budget, and what is published is a
bound and an incumbent at a limit. There a seeded master starts inside the gap
at which DIP begins to test tail-off, and DIP can end node 0 early with the
bound where it was. `pf.oracle.root_exact` prices every node of the root's
search to its end (`on`, the default), or node 0 alone (`node0`), and what
that buys is the bound. What it costs is the incumbent: an exactly priced node
0 can take most of the root's budget, and where its end falls on the budget
there is a valid bound and no point.

**Why an exactly priced node 0 has no point, and the root's compression.**
DIP compresses the root's master as it prices (`CompressColumns`). Priced to
its end, an exactly priced master is its own optimal basis, and an integer
selection over a basis is a matter of luck. What stands between an exact root
and a better incumbent is therefore columns: `pf.oracle.root_compress` files
DIP's compression off at the root (`off`, the default), as the integer arm
files it at mids. With the compression off the root keeps its columns and
prices slower; `on` is DIP's own. The key is read only at the root of a tree
that holds an oracle (`pf.oracle.placement` `all`, `mids`, or `frontier`):
under `pf.oracle.placement=none` DIP's own compression stays. A row that runs
root rounds takes another path with the columns kept, and its answer can
differ in its last digits: of the like-for-like fault matrix's 47 cases
(`tests/e2e/lfl/cases/matrix_*.lfl`), the 15 whose answer the kept columns
move say so beside the value they hold.

**cuOpt at the root's fused MIP, as measured.** With `pf.oracle.engine_gpu_mip`
(2.3) at `cuopt` the root's fused MIP -- the model CBC is otherwise given --
goes to cuOpt's mixed-integer solve, and only its point comes back: checked
(every row at `pf.contract.row_tol` on its side's scale, and not at its pair `pf.oracle.point_contract`, every column within its bounds, every integer column within 1e-6 of an integer), polished as CBC's, and
admitted as the root's incumbent with no proof and no bound, or refused, CBC
answering the same model. cuOpt's termination, objective, and bound are recorded
and not read, and a completed search it reports is not a certificate: on an
admitted point the root issues no round-zero certificate and prices on, and the
word is the pricing's (section 1). The key is read at the root alone: a mid's
fused MIP is CBC's.

Six integer rows were measured, each one family at one size, on one host with
one GPU (cuOpt 26.08.00 through its C interface), with CBC at the leaves and
three runs of each arm: s1, s2, and s3, fused MIPs of 1,942 rows by 2,160
columns, 512 of them integer, and d4, 2,222 by 2,440 with 768 integer, the
twelve's integer rows; and w8 and w16, the two-level rows below, 417 rows by 464
columns, 64 of them integer, and 3,233 rows by 3,456 columns, 256 of them
integer. Each run is timed from the root's own submission start, and the
campaign window is 1,800 s on the twelve's rows and 600 s on w8 and w16. Every
status is `optimal`, and the live gap at the window's end is 0 in every row. On
s1, s2, s3, d4, and w8, measured on an earlier build (the median of three runs,
and in brackets the spread of the time to the word; `none` under the live gap
means that the root had no live bound when the incumbent came):

| row | the root's MIP | cuOpt's point admitted | first confirmed incumbent, s | live gap then | rounds to the word | to the word, s | the word |
|---|---|---|---|---|---|---|---|
| s1 | CBC (the default) | - | 0.506 | 5e-15 | 0 | 0.506 (0.009) | `proven_under_contract`, `shipped_models`, `certified_mip` |
| s1 | `cuopt` | 3 of 3 | 2.965 | none | 391 | 44.90 (1.123) | `proven_under_contract`, `shipped_models` |
| s1 | `cuopt_heuristics` | 3 of 3 | 2.334 | none | 391 | 44.25 (0.228) | `proven_under_contract`, `shipped_models` |
| s2 | CBC (the default) | - | 0.526 | 0 | 0 | 0.526 (0.198) | `proven_under_contract`, `shipped_models`, `certified_mip` |
| s2 | `cuopt` | 3 of 3 | 2.759 | none | 256 | 34.69 (0.388) | `proven_under_contract`, `shipped_models` |
| s2 | `cuopt_heuristics` | 3 of 3 | 2.324 | none | 256 | 34.26 (0.418) | `proven_under_contract`, `shipped_models` |
| s3 | CBC (the default) | - | 0.455 | 0 | 0 | 0.455 (0.029) | `proven_under_contract`, `shipped_models`, `certified_mip` |
| s3 | `cuopt` | 3 of 3 | 1.282 | none | 18 | 2.65 (0.032) | `proven_under_contract`, `shipped_models` |
| s3 | `cuopt_heuristics` | 0 of 3 (one row 1.861e-7 beyond its side each time) | 10.93 | 0 | 0 | 10.93 (0.584) | `proven_under_contract`, `shipped_models`, `certified_mip` |
| d4 | CBC (the default) | - | 0.606 | 0 | 0 | 0.606 (0.019) | `proven_under_contract`, `shipped_models`, `certified_mip` |
| d4 | `cuopt` | 3 of 3 | 2.476 | none | 64 | 32.09 (0.406) | `proven_under_contract`, `shipped_models` |
| d4 | `cuopt_heuristics` | 3 of 3 | 2.292 | none | 64 | 31.95 (0.289) | `proven_under_contract`, `shipped_models` |
| w8 | CBC (the default) | - | 0.178 | 0 | 0 | 0.178 (0.007) | `proven_under_contract`, `shipped_models`, `certified_mip` |
| w8 | `cuopt` | 3 of 3 | 1.447 | none | 23 | 1.548 (0.061) | `proven` |
| w8 | `cuopt_heuristics` | 0 of 3 (worst rows 7.86e-7, 1.58e-7 and 7.93e-7) | 10.53 | 0 | 0 | 10.53 (0.061) | `proven_under_contract`, `shipped_models`, `certified_mip` |

On w16, measured on the release commit, every run (a `-` under the incumbent: no figure is kept for that arm):

| the root's MIP | run | cuOpt's point | first confirmed incumbent, s | rounds to the word | to the word, s | the word |
|---|---|---|---|---|---|---|
| CBC (the default) | 1 | - | 10.354 | 9 | 10.475 | `proven` |
| CBC (the default) | 2 | - | 10.301 | 9 | 10.422 | `proven` |
| CBC (the default) | 3 | - | 10.274 | 9 | 10.395 | `proven` |
| `cuopt` | 1 | admitted | 3.010 | 9 | 3.152 | `proven` |
| `cuopt` | 2 | admitted | 2.695 | 9 | 2.819 | `proven` |
| `cuopt` | 3 | admitted | 2.937 | 9 | 3.059 | `proven` |
| `cuopt_heuristics` | 1 | admitted | - | 6 | 10.788 | `proven` |
| `cuopt_heuristics` | 2 | refused, its worst row 4.259e-07 | - | 9 | 20.682 | `proven` |
| `cuopt_heuristics` | 3 | refused, its worst row 3.988e-07 | - | 9 | 20.782 | `proven` |

On s1, s2, s3, and d4 CBC is quicker to every mark. Its fused MIP takes 63 to 203
ms over the twelve runs, its completed search certifies the incumbent at round
zero, and the word comes with that incumbent, 0.46 to 0.61 s after the
submission, the gap closed. cuOpt's fused MIP takes 1.09 to 2.79 s. Its point,
admitted in every run and polished, is the first confirmed incumbent 1.28 to
2.97 s after the submission, 2.8 to 5.9 times CBC's time, with no bound; the
first price round's bound follows 0.04 to 0.18 s later at a gap of 0.30 to 3.34
percent, and the root prices on to the word: 391, 256, 18, and 64 rounds on s1,
s2, s3, and d4, 2.65 to 44.9 s, 5.8 to 89 times CBC's time (measured on an
earlier build). The word is the one CBC's run gives, `proven_under_contract`
with `shipped_models`, reached another way: no `certified_mip` on the envelope,
and the root's word record `trust_round=none
why=a_price_below_was_under_contract`. Every run of every arm had published with
its gap closed well inside the window, so the gap at the window's end does not
tell the engines apart on these rows; the time to the word does.

`cuopt_heuristics` does what `cuopt` does on s1, s2, and d4, where cuOpt's
presolve leaves no integer column and solves an LP. On s3 its primal heuristics
run to the 10 s limit and report `optimal` at a gap of 0 on a point one row of
which is 1.861e-7 beyond its side, the violation cuOpt itself reports: the point
is refused in every run (`row_beyond`), and CBC answers with its round-zero
certificate 10.93 s after the submission, 10.5 s later than CBC alone (measured
on an earlier build). No fused MIP of these four kept CBC past 203.1 ms.

**The two-level integer rows, w8 and w16.** Two rows the performance manifest
generates (`f3_w8_p8_n50_int` and `f3_w16_p16_n200_int`): on w8, 8 sites
directly under the root, each choosing one of 8 plans; on w16, 16 sites of 16
plans; each site's block a MIP that CBC prices. cuOpt's presolve keeps every
integer column of their fused MIPs, and its search ends `optimal` on the optimum
in every run (measured on an earlier build); on w16 its own search takes 2.03 to
2.38 s (measured on the release commit). On w8 CBC's search completes in 117 ms
and certifies the incumbent at round zero, the word 0.178 s after the
submission; cuOpt's point is the first confirmed incumbent at 1.447 s, the first
live bound at a gap of 0.50 percent, and the root prices 23 rounds to the word
at 1.548 s (measured on an earlier build).

**On w16 CBC's search does not close.** In every run it stops at its cap
(`pf.oracle.mip_s`, 10 s) with the optimum as its incumbent and its own bound
0.38 percent below it (measured on an earlier build): no round-zero
certificate, the incumbent confirmed 10.274 to 10.354 s after the submission,
and 9 rounds to the word at 10.395 to 10.475 s. cuOpt's point is confirmed 2.695
to 3.010 s after the submission, and the root prices the same 9 rounds to the
word at 2.819 to 3.152 s (measured on the release commit, every run in the table
above). w16 is the one row where cuOpt's point comes before CBC's: one family,
at one size. On the other five rows CBC's answer comes first (measured on an
earlier build).

The word on these rows is `proven` wherever the pricing gives it -- cuOpt's runs
on both, CBC's on w16 -- with no contract beside it: the root's children are the
sites themselves, no mid between them whose price could stand under a contract,
and the live bound closes. CBC's round-zero certificate on w8 is
`proven_under_contract` with `shipped_models`, `certified_mip`: the live bound
of its complete trust-price round does not close on the certified value (the
root's word record `why=the_live_bound_does_not_close`). So on w8 CBC answers
first, under the models the children shipped, and cuOpt's arm answers `proven`.

`cuopt_heuristics` on these rows runs to its 10 s limit and returns
`feasible_found` (10.01 to 10.10 s, measured on an earlier build). On w8 its
point was refused in every run, 1.58e-7 to 7.93e-7 beyond a row, and CBC
answered the same model at round zero, its word 10.35 s later than CBC alone
(measured on an earlier build); there the word follows the admission:
`proven_under_contract` with `certified_mip` where the point is refused, and
`proven` after pricing where it is admitted. On w16 the arm has two outcomes
(measured on the release commit): in one run of three the point was admitted and
the word came at 10.788 s after 6 rounds; in the other two it was refused and
CBC answered, the word at 20.682 and 20.782 s after 9 rounds. The word is
`proven` either way. What the engine would need is in section 7, items 9 to 11.

## 4. The engines and the planner's first rule

Three engines can solve a master's fused LP.

- **CLP** (simplex, exact): inside DIP's own solver interface. It is the one
  engine that re-solves WARM inside a submission; at the root it also keeps
  its solver, and with it its basis, from one revision to the next (below).
- **HiGHS** (simplex, exact): solves cold inside a submission; at the root it
  keeps its object, with its model and its basis, from one revision to the
  next (below).
  A finite bound at or beyond HiGHS's `infinite_bound` is refused before the
  solve (`HiGHS cannot preserve a finite column bound at its infinity
  threshold.`, and the same for a row bound), never read as infinite.
- **cuOpt** on a GPU, by PDLP (first order) or by barrier: reached at run
  time through the library's C interface, never linked
  (`docs/design/engine_cuopt.md`). It is INEXACT in the sense that matters
  here: its point is not a vertex and not exact (section 7, items 1 and 5),
  and its raw duals do not give a finite bound (section 7, item 3).
  PlasticFog hands it its parameters by name -- the method, `presolve=0`, the
  time limit, the six tolerances, `per_constraint_residual`, the log's file --
  and records which were applied and which refused (`engine_params_applied=`,
  `engine_params_refused=`). At the root PDLP is given the point of the
  root's last answer (below).

**The root across revisions: `pf.oracle.root_warm`.** The root keeps, from one
revision of its document to the next and from one submission to the next, the
fused LP it assembled (its matrix, column bounds, and row sides), its exact
engine's object -- CLP's solver with its basis, or HiGHS's object with its
model and its basis -- and the point of its last answer, primal and duals
(`pf_RootStart.h`). The next revision's fused LP is compared with the one
kept, entry for entry and bit for bit. The same rows, the same columns, and the
same matrix make the revision a **data change**: the column bounds and row
sides that moved are written into the kept solver by position, the costs are
set as every campaign sets them, and the root's first solve of the revision
starts warm. CLP resumes from its basis, by the dual simplex where a bound or
a side moved and by the primal re-solve rule where only costs did; HiGHS
resumes from its own once each cost, bound, and side that differs is set in its
object; PDLP is handed the point through the library's two optional setters
(`cuOptSetInitialPrimalSolution`, `cuOptSetInitialDualSolution`), which serve
PDLP alone, so barrier starts cold. Other dimensions, or the same dimensions
with any entry of the matrix changed, make it a change of **structure**: what
was kept is dropped and the solve starts cold, as a first solve does. A mid
keeps nothing from one revision to the next.

A data change that moved nothing -- no column bound, no row side, and costs
that are, bit for bit, the ones the root's kept answer answers -- is an
**unchanged** revision, and no engine solves it. The kept answer (its primal
and duals, its objective, its status word, and the engine that gave it) is
carried forward as an answer of that engine and goes through every check a new
answer of that engine goes through, at the new revision: the row check of an
engine's point (`PF_ORACLE_ENGINE event=kept`, `engine_iterations=0`), the
application contract's admission and the way back (section 6), the slice
validation and the children's confirmation. It is published with the word and
the bound those give, as a new answer is; a carried point that the check or
the confirmation refuses goes the way a refused point goes. The fused MIP of
an LP so carried is not solved again either where its integer marks and costs
are the ones its kept result answers: that result stands
(`PF_ORACLE_INTEGER event=mip ... ms=0 polish_ms=0 kept=1`). The kept answer
is the root's last answer, of the LP adopted just before: after a solve that
kept no answer (one that did not end optimal), the revision is solved. A
document sent again whole, by its application or by another client, is such a
revision, under `on` and `exact` alike.

A warm answer goes through the same checks as a cold one. A warm exact solve
that does not end optimal is solved again from a solver loaded with the LP
(`engine_start_why=kept_ended_<status>`). A warm GPU answer that the row check
refuses, or a warm GPU solve that does not end optimal, is solved again on the
GPU without the point (`warm_refused`, `warm_failed`, with the warm solve's
counts beside it as `warm_*=`), and that answer is admitted, or answered by
the way back (section 6), exactly as a cold start's is. The record, at the
root's first solve of each fused LP it adopts:

```
PF_ORACLE_START service= campaign= revision= start=warm|cold|kept why=data|first|dimensions|structure|unchanged
    col_bounds= row_sides= costs= compare_ms= lp_rows= lp_cols= engine= engine_start=warm|primal|cold|none
    engine_start_why= [kept_engine=] warm_ms= [warm_*=] solve_ms= key=
```

`col_bounds=`, `row_sides=`, and `costs=` count what moved since the kept LP.
An unchanged revision is `start=kept why=unchanged` with `engine=none
engine_start=none engine_start_why=unchanged`, and `kept_engine=` names the
engine whose answer is carried; its `solve_ms=` is the carry and its check.
`engine_start_why=` is `kept` or `new` for the exact engines, or
`kept_ended_<status>`; for the GPU engine it is `given`, `no_point` (no answer
of this LP's structure yet), `barrier`, `exact` (the key's `exact`),
`setters_missing`, `size_mismatch`, `refused_primal`, `refused_dual`
(`engine_start=primal`: the primal was taken and the duals were not),
`warm_refused` or `warm_failed`. On the [like-for-like lanes](https://stanmanwplan.github.io/PlasticFog/glossary/#like-for-like-lane)' LP with the root's
demand moved from 321 to 330, the root resumes from its basis and answers as a
cold start does, to the digit (`tests/e2e/lfl/cases/x_lp_*.lfl`). At 4,096
devices a revision of a tenth of the devices' demand moves 19,315 row sides and
nothing else (measured on an earlier build): the root's warm solve of it takes
32.81 s with HiGHS (one run) and 10.45 s with PDLP started from the first
answer's point (the median of three runs), where the GPU started cold does not
finish that LP within its limit (measured on the release commit;
**Re-optimization at 4,096 devices**, below).

An exact engine's point is seeded as it stands. An inexact engine's is seeded
only through the application contract (section 5); without it the engine's
duals give a valid bound and the campaign is column generation from phase I.

**The planner's first rule** is what `pf.oracle.engine=auto` does at a placed
node whose fused LP has `rows` rows:

```
1. the node is the ROOT, a GPU engine is named, and rows >= pf.oracle.engine_gpu_min_rows:
       that engine, and the way back behind it;
2. else rows >= pf.oracle.engine_exact_min_rows:    highs;
3. else:                                             clp.
A mid never takes the GPU.
```

| clause | why |
|---|---|
| **`clp` below the exact crossover** (`pf.oracle.engine_exact_min_rows`, 50,000 rows) | CLP is the one engine that re-solves warm inside a submission, and a mid's LP is solved again and again inside one |
| **`highs` at or above it** | HiGHS solves a large fused LP cold sooner: in the product CLP's solve of the 4,096-device root's fused LP took 426.4 and 425.0 s (one run each), where a direct cold HiGHS solve of it took 238.61 s (the median of three runs; all measured on an earlier build) |
| **the GPU engine, at the root alone, at or above `pf.oracle.engine_gpu_min_rows`** (250,000 rows), when a deployment names one and the library loads | the HiGHS root took 1.719 times as long as the GPU root to the word on the first document at 4,096 devices and 3.563 times at 8,192, and 2.003 and 3.193 times on a revision of a tenth of the devices' demand (measured on the release commit: each HiGHS figure one run, over the GPU's median of three) |
| **the way back behind every GPU solve** | a GPU point the check refuses, or a GPU solve that fails, is answered by the exact engine (section 6) |
| **never a GPU at every master** | each process that calls cuOpt holds a CUDA context of its own (section 7, item 6) |

**Clause 3: the GPU, at the root alone.** A deployment that wants the lane the
numbers below were measured on names the GPU engine and the contract's pair,
the point contract with the row tolerance:

```
PF_CONFIG='pf.oracle.engine_gpu=cuopt_pdlp;pf.oracle.point_contract=1e-9;pf.contract.row_tol=1e-9'
```

It is the root by its ROLE and not by its rows alone: on a deep tree several
coordinators' fused LPs can pass the GPU's threshold, and each process that
calls cuOpt holds a CUDA context of its own (section 7, item 6). The engine
key without the contract is not this lane: under a strict proof an inexact
engine's point is never seeded (section 5). A host without the library or
without a GPU still runs: the engine's solve is refused before it starts
(`PF_ORACLE_ENGINE event=refused ... probe outcome 'lib_missing'` where
`PF_CUOPT_LIB` names a path that does not exist), the way back fires
(`why=engine_failed`) and the exact engine answers; no library log is
written, there having been no solve.

cuOpt against HiGHS on the same LP, standalone: cuOpt's PDLP at 1e-9 per row,
presolve 0, against HiGHS's default, each on a root's own fused LP (measured on
an earlier build: one solve each at 64 to 1,024 devices, the median of three
runs at 4,096 and 8,192):

| the root's LP | HiGHS | cuOpt PDLP |
|---|---|---|
| 64 devices | 0.08 s | 2.19 s, admitted |
| 256 devices | 0.88 s | 12.15 s, refused (4 rows beyond 1e-9) |
| 1,024 devices | 5.18 s | 21.23 s, admitted |
| 4,096 devices, the first document | 238.61 s | 15.96 s, admitted |
| 8,192 devices, the first document | 1,321.63 s | 33.73 s, admitted |

**The lane at 4,096 devices** (a root over sixteen coordinators over
sixty-four leaves, on one host with one GPU, cuOpt 26.08.00; the root's fused
LP has 266,964 rows, 558,640 columns and 1,770,985 non-zeros, measured on an
earlier build). "The GPU root" is PDLP at 1e-9 per constraint at the root
alone with the contract at 1e-9. Seconds from the submission to the word,
measured on the release commit (each GPU figure the median of three runs,
each HiGHS figure one run):

| the submission | HiGHS at the root | the GPU root | HiGHS over GPU |
|---|---|---|---|
| the first document | 539.33 | 313.80 | 1.719 |
| a revision of a tenth of the devices' demand | 45.88 | 22.90 | 2.003 |
| that revision sent again: carried, no engine solve | - | 13.05 | - |

**Re-optimization at 4,096 devices** (the same tree on one host under the
repository's discovery). After the first document the same client sends a
revision of a tenth of the devices' demand, which moves 19,315 of the root
LP's row sides and nothing else (measured on an earlier build); then another
client sends that revision again. The revision is patched, not compiled, and
the root starts warm: it took 22.90 s with the GPU root, 10.45 s of it the
root's warm solve (the median of three runs), and 45.88 s with HiGHS at the
root, 32.81 s of it HiGHS's warm solve (one run). Sent again, the revision is
the LP the root holds, under the same costs, and no engine solves it
(`start=kept why=unchanged`): 13.05 s (the median of three runs), the answer
kept going through the row check, on the GPU the point's admission, and the
confirmation at the leaves, as a new answer does, under `on` and `exact`
alike. With the GPU engine cold, the cold solve of the revision did not
finish within its limit and HiGHS answered: 545.6 and 548.6 s in two runs
(all measured on the release commit). A revision that changes coefficients,
as one that scales the flexible loads' profiles does, is compiled again and
the root starts cold (section 7, the weight of the solver).

**The fleet at 8,192 devices** (a root over 32 coordinators over 64 leaves, 97
services on two hosts; the root's fused LP has 533,638 rows, 1,118,689
columns and 3,544,092 non-zeros, measured on an earlier build). Seconds from
the submission to the word, measured on the release commit (each GPU figure
the median of three runs, each HiGHS figure one run):

| the submission | HiGHS at the root | the GPU root | HiGHS over GPU |
|---|---|---|---|
| the first document | 1,952.39 | 547.93 | 3.563 |
| a revision of a tenth of the devices' demand | 227.98 | 71.40 | 3.193 |

The GPU root's engine took 34.42 s of the first document (the median of three
runs). On the revision its warm point was refused in each of five runs, and
the cold solve after it answered (section 9, item 17; measured on the release
commit). Every word of proof of the release's 29 timed runs, 53 words, has an
exact answer of its document on record: with the GPU at the root it lies
within 1.769e-10 of it, relative, and with HiGHS on it.

**The engine's record.** Every solve other than CLP's first at a node writes
`PF_ORACLE_ENGINE event=solve ... engine= engine_chosen= engine_rows=
engine_threshold= engine_status= engine_s= engine_timeout= engine_ms= ...`;
CLP's own solve at a node is on the seed line, with `engine_s=
engine_timeout=1` where the engine limit ended it (the seed then reads
`status=time_limit` and seeds nothing), and a CLP solve on the way back
writes the solve record too, with its `engine_ms=`. `engine_chosen` says which clause
decided: `auto_gpu_root`, `auto_exact_highs`, `auto_exact_clp`, `fixed` (the
key named an engine), or `fallback_from_<engine>` (the way back). `ctest pf_Oracle`, `pf_Oracle_None`, and
`pf_Oracle_Gpu` hold the rule row by row.

## 5. The application contract

**What it is.** A door a deployment opens by name:
`pf.oracle.point_contract=<tol>`, a tolerance in (0, 1e-2], beside its pair,
`pf.contract.row_tol`. Through it an
inexact engine's point is admitted as the campaign's seed and its candidate
incumbent when EVERY row and EVERY bound of the fused LP is within
`tol x max(1, |side|)` at it. The check is PlasticFog's own, on the full
witness: A x recomputed over every row the fused model holds, this node's and
every gathered model's. A coordinate or a
row activity that is not a number stands outside every row and bound
(`pf_PointDistanceOutside`): the recount, and the validation of each slice
before it is seeded, count it as a violation, never as nothing. It is never the
engine's status word (section 7, item 1).

The engine-answer recount in `pf_OracleEngine.cpp` judges each original row as every
point check does (`pf_RowCheck.h`): the outward enclosure of the row's activity,
which carries the rounding of its products and sums, decides where it can --
the whole enclosure within the row's tolerance meets the row, its near end
beyond a side by more than the tolerance refuses it -- and a side the enclosure
leaves uncertain (a balance row whose large terms cancel) is settled by the
row's exact activity, the tolerance unchanged. `primalViolRows` counts the rows
beyond `1e-9 x max(1, |side|)` and `primalViolRowsApp` those beyond the
contract's tolerance; `primalViolMax` is the largest distance past a side so
judged. Each call that settled a row exactly writes one record,
`PF_ROW_CHECK event=settled_exactly check=engine_answer` (and
`check=engine_answer_contract` at the contract's tolerance). The outgoing
dense check (`pf_VerifyDensePoint`, `check=dense_point`) judges its rows the
same way at its own 1e-6, and refuses `uncertain_activity` only where an
enclosure is not finite. The engine trace's recounts judge their rows the same
way (`check=engine_trace`); the trace records and decides nothing. What follows
an admission:

- **the seeds**: each slice is validated as any slice is, at the slice band,
  1e-7 x max(1, max|x_b|), and confirmed at the contract's scale, never below
  1e-7, which travels on the request, so that a child on an exact engine checks
  its parent's point at the scale the parent admitted it at, times max(1,
  |side|) on each of its rows. A seed is a column
  and certifies nothing: what the answer stands on is the candidate's
  confirmation, below.
  Under a contract tighter than 1e-8 a slice and a candidate's part keep
  every non-zero entry on the wire, and a mid relays every entry it was
  given;
- **the bound**: unchanged and valid. The children are priced exactly at the
  repaired duals and L(u*) is formed from their answers (2.3);
- **the candidate**: checked on the master's rows at the larger of
  `pf.contract.row_tol` and the contract's `pf.oracle.point_contract`
  (`correctness_contract.md`, section 4);
- **the close**: the test that closes a node at round zero has a relative
  clause and an absolute one (1e-6 at a root, 1e-5 at a mid). In a campaign
  whose seed was admitted under the contract the absolute clause reads the
  LARGER of that and the contract's scale, `tol x max(1, |master|)`: never
  stricter than the strict test. The relative clause, the valid bound, and the
  accepted incumbent are required as before, and both clauses read the
  absolute difference: a master below its valid bound by more than they allow
  does not close. Where that test does not close the round zero of a root
  whose fused model is linear and whose seed was admitted whole under the
  contract (every block's slice validated and confirmed, round zero armed by
  the plans at u*, every copy row of every mid child armed by the test of
  implication, not by the declaration `pf.contract.copies_are_relaxations` nor
  after a model-probe mismatch at that child), the node closes on its
  incumbent: a point the candidate check accepted, whose own value lies within
  the same absolute tolerance of the bound L(u*), either side, with the
  relative clause still read on the master (`correctness_contract.md`, section
  2, the override guard). Where DIP holds no incumbent, or one above the bound
  by more than that tolerance, the exact point the check validated at the node
  is offered first, then the admitted point, each through DIP's own test and
  the candidate check and only where its own value meets the bound.
  `PF_SEEDS_CLOSE event=decided` says which way closed the node and whether
  the admitted point met the bound. Where the node closes on its incumbent,
  the word asserts that the published point holds every row and every bound
  within `pf.contract.row_tol` or the contract's tolerance,
  `pf.oracle.point_contract`, whichever is larger, each on its own scale
  (`correctness_contract.md`, section 4, the point check), every armed copy row within the copy-row tolerance, `1e-6 x
  max(1, max|x_b|)`, and that its value lies within the close's absolute
  tolerance of L(u*), the larger of 1e-6 and `tol x max(1, |master|)`; it does
  not assert that the value is at or above the exact optimum. L(u*) is formed
  from the children's answers as their engines computed them, and is trusted
  as they are (What it is not, below). Measured on an earlier build against six
  direct exact solves of these root models, L(u*) lay above the direct optimum
  in two, by 3.0e-07 and 3.8e-08. Measured on the release commit, the
  seven answers' objectives lie between 1.975e-11 and 1.686e-10, relative,
  from the optimum of a direct exact solve of the same model, and an exact
  answer is on record for 14 of the 42 revisions measured beside them and for
  31 of the 65 words of proof in those runs: the others were not compared;
- **the word**: the results document says `proofStatus`
  `proven_under_contract` and `contract=app<tol>`, on the envelope and at the
  document's top level, never the strict word; the diagnostics carry
  `point_contract=app:<tol> point_admitted= point_worst_resid=
  point_rows_beyond_1e-9= point_rows_beyond_tol= ...` and, where the
  campaign closed at its seeds, `proof=at-oracle;contract=app<tol>` (with
  `seeds_close=<way>` where the close on the incumbent closed it); one
  that closed by pricing after an admission carries `contract=app<tol>`
  and the point it published (`closed=by_pricing
  published_point_worst_resid= published_point_tol=`) in place of the
  witness's counters (`correctness_contract.md`, section 1).

**Its scale is `pf.contract.row_tol`'s by construction.** Both read a row in its
own units against a tolerance x max(1, |side|). At
`pf.oracle.point_contract=1e-9`, which is `pf.contract.row_tol`'s default, the
contract's check IS the strict check: such an answer has no row and no bound
beyond 1e-9 by PlasticFog's count, and its children confirmed its candidate at
1e-9 (its seeds' slices at the slice band, 1e-7: a seed certifies nothing).
Where it closed at its seeds, its bound is valid, and it closed under the close
as this section gives it (the close, above), the absolute clause at the larger
of the strict test's (1e-6 at a root, 1e-5 at a mid) and `tol x max(1,
|master|)`. Where it closed by pricing after the admission, its bound is valid,
the point it publishes is the last candidate the point check accepted, at the
same 1e-9, and it closed under the search's own stop: its incumbent within the
absolute 1e-6 of the bound at a root, 1e-5 at a mid, with no clause of the
contract's, which the close reads at round zero alone. Its diagnostics then
carry `closed=by_pricing` with the published point's worst residual and its
tolerance, and no `proof=at-oracle` word. Measured on the release commit over
the seven revisions named below, four incumbents lie within 1e-6 of L(u*), and
the other three lie 1.237e-06 and, twice, 1.589e-06 above it, each within its
own tolerance. It says `contract=app1e-9` because of the door it came through.
Every lane of section 4 is of that kind: the GPU's point on the first
documents had its worst row at 7.45e-10 at 4,096 devices and 5.89e-10 at
8,192 (measured on an earlier build; section 7, item 1).

**What it is not.**

- **Not a default, and not implied by naming a GPU engine.** At `0` an
  inexact engine's point is never seeded: within 1e-9 it is withheld and the
  campaign runs from the exact plans at the engine's duals; beyond it the way
  back answers.
- **Not a tolerance on the bound.** The published bound is a valid one. Where
  it stands above the admitted point's objective the envelope publishes the
  objective as its bound: it never shows a bound above its incumbent.
- **Not the exact optimum.** The objective is the admitted point's: measured
  on the release commit, the 31 of 65 words of proof with an exact answer on
  record lie between 3.9e-12 and 1.842e-10, relative, from it.
- **Not a promise that a campaign closes.** A point that is admitted and does
  not close at round zero, on the master's value or on the incumbent, leaves the
  root pricing exact rounds, and the word is the pricing's. Measured on the
  release commit with the GPU at the root alone, over 42 distinct consistent
  revisions at 4,096 and 8,192 devices under the shipped termination, 31 closed
  at round zero on the master's value, 8 closed on the incumbent (4 on the exact
  point, 3 on the admitted point, 1 on DIP's incumbent), 3 were answered by the
  root's exact engine after the GPU's points were refused or late, and none
  ended with no word. A revision closes on the incumbent where it holds a
  checked point within the contract's scale of L(u*): the exact point of a
  master whose recomposed point, one column a block, missed the strict check; an
  admitted point never offered (the master's fractional optimum, refused, was
  offered in its place); or DIP's incumbent, with the master below the bound.
  Seven of the eight are the revisions this section names: at 4,096 devices, the
  capacity put back and a demand change; at 8,192, the capacity raised and three
  demand changes, the last both with the GPU started warm
  (`pf.oracle.root_warm=on`, the default) and cold (`exact`). Three of the seven
  closed on the exact point, three on the admitted point, and one on DIP's
  incumbent, each at round zero, 21.7 to 77.5 s from the send to the client's
  exit (measured on the release commit). Two kinds of revision get no word: an inconsistent document (a copy that forbids what its child allows: its copy
  rows are not all implied by the child's gathered model, the close on the
  incumbent does not run, and the root prices exact rounds with no incumbent),
  and an infeasible revision, where the seed has no point. An admitted point
  whose own value does not meet the bound is not offered: at 1,024 devices with
  the engine at 1e-8, L(u*) lay 1.434e-06 below it against a tolerance of
  1.081e-06, and pricing closed that revision after 193 rounds (measured on the
  release commit). The rule on the absolute clause is there for a contract named
  looser than the strict scale; at 1e-9, on the 4,096-device revision that puts
  the capacity back, whose objective is 4,114.97, it reads 4.115e-06 where the
  strict test reads 1e-6 (measured on the release commit).
- **Not a check of everything a proof rests on.** The check reads a point. Four
  things a proof rests on are trusted by declaration, not checked (design): each
  child's block minimum from its engine, so that L(u*) is the children's answers
  as their engines computed them, summed in doubles; a completed search on a
  fused integer model, which a `certified_mip` certificate rests on; the integer
  resource master's bound, whose declared error (`bound_error_at_most` in the
  `PF_BENDERS_SNAP_COST` record) is added to the gap; and the implied bounds a
  proof consumed from a child, not confirmed at execution
  (`correctness_contract.md`, section 6).
- **Not a per-row slice check.** A slice is checked at one tolerance for its
  block, where the admission is per row; a row whose side is far above its
  block's largest value could be admitted and then fail its slice.

## 6. The way back

**A refused or failed GPU solve is solved again by the exact engine, always.**
Right after an inexact engine's solve of the fused LP, before the dual step is
prepared and before the contract's admission, the solve is set aside when

- the engine did not end optimal with its values -- it failed, was refused,
  or ran out its time limit (`why=engine_failed`; an exception out of the
  engine's call is such a failure, `engine_status=exception` with its text
  as `engine_why`); or
- its point has a row or a bound beyond the contract, or beyond
  1e-9 x max(1, |side|) where none is named (`why=point_refused`).

The SAME fused LP, never told the first engine's solution, is then solved by
the exact engine (`pf.oracle.engine_exact`: by rows, HiGHS at or above 50,000
and CLP below), and everything after reads that solve. The campaign is the
exact lane's: its seeds validated and confirmed, one round at u*, the strict
close, and the exact lane's word, `proven`, with no contract -- where that
solve and the campaign after it succeed. An exact engine that fails too
seeds nothing and the node prices on as it would without the oracle, and
the answer is whatever that campaign earns. The fallback has no word of its
own (`correctness_contract.md`, section 1): the diagnostic
`engine_fallback=<engine>` says which path the answer took, whatever its
status.

**The record** is written at every inexact solve, so that a row on which the
way back did not fire says so:

```
PF_ENGINE_FALLBACK event=fired|not_fired service=<id> campaign=<c> engine=<the GPU engine>
    engine_status=<its word> engine_optimal=<0|1> engine_timeout=<0|1> engine_fallback=<highs|clp>
    why=engine_failed|point_refused|point_within_check check=contract_app:<tol>|strict_1e-9
    point_worst_resid= point_rows_beyond_1e-9= point_rows_beyond_tol= point_worst_bound_viol=
    point_bounds_beyond_1e-9= point_bounds_beyond_tol= cost_ms=<the wasted solve> lp_rows=
```

then the exact engine's own solve record (`engine_chosen=fallback_from_<engine>`),
and `engine_fallback=<engine> why= cost_ms= fallback_from= fallback_solve_ms=`
on the seed line and in the envelope's diagnostics. It is how an operator sees
which lane a submission was.

Measured on the release commit, a revision that lowered every price by 5
percent was answered so at both sizes (one run each): at 4,096 devices the warm
and the cold GPU solves each ran to the 300 s limit, and HiGHS answered in
227.8 s, `optimal` / `proven`, 843.4 s from the send to the client's exit; at
8,192 devices the warm point was refused on three rows and the cold point was
refused, and HiGHS answered, `optimal` / `proven`, 1,691.8 s from the send,
1,616.4 s of it HiGHS's own solve.

**What it costs, and what it is not.** When it fires the submission is the
exact lane's plus the wasted solve: the solve's own time where its point was
refused, and the engine's whole limit, 300 s by the rule, where the solve did
not converge. It is not a faster lane: it turns a lane that could not be left alone
into one whose worst case is the exact engine's.

**What it does not cover**: a point that is admitted and
then does not close at round zero; a child's refusal of the root's candidate
after admission; a GPU solve that never returns, which only the engine's
limit bounds. And a point within 1e-9 where no contract is named is not
refused: it is withheld (section 5).

## 7. What cuOpt would need

Measured on one host with one GPU (cuOpt 26.08.00, as the library reports
itself; through its C interface in the services, and in direct solves through
its Python interface as well). The list is eleven items: eight about the linear
engine at the root and three about the root's fused MIP (section 3). Each has
its number with its label, and what PlasticFog does meanwhile. The figures of
items 1 to 8 come from direct solves of the roots' own models, each in its own
process, judged by ports of the product's own checks at the contract's 1e-9
unless another contract is named, and one solve of each model wherever no count
of runs is given; items 9 to 11 are measured in the product (section 3) and in
direct solves of the same models. The quarter-size of item 5 is a prediction,
not a measurement.

| | the item | the number behind it | what PlasticFog does meanwhile |
|---|---|---|---|
| 1 | **A primal point within 1e-9 per row that a caller can count on**: a per-constraint test stated in the caller's own scale (tolerance x max(1, \|side\|) per row, so that meeting it IS meeting the caller's check), and termination one decade tighter (1e-10) at this size, for margin | PDLP's default norm test at 1e-8 leaves 2,217 to 34,996 rows beyond 1e-9, and the per-row test at 1e-8 leaves 196 to 1,680. The per-row test at 1e-9 is met on the first documents, three runs each, at 4,096 devices in 15.8 to 16.1 s (the worst row 7.45e-10) and at 8,192 in 33.7 to 34.8 s (5.89e-10), and never on the 4,096-device revision that changes the demand: the engine comes closest to its rows about 15 s in and then moves away, and a limit of 1,800 s buys nothing. At 1e-10 the test is met at 8,192 devices alone, in 38.3 s (measured on an earlier build) | asks `per_constraint_residual` at 1e-9, recounts every row and bound itself, and has the way back behind the count |
| 2 | **Dual-feasible duals after presolve** | with the default presolve the bound formed from the duals lies 15.8 to 17.8 percent below the optimum on the 4,096-device roots, whatever the row check says: on the revision that changes the demand the point at 1e-9 per row is admitted in 11.5 s, and its bound is still 15.8 percent low. The reduced costs on the columns that point at an infinite side reach 0.167 to 0.185, against at most 1.95e-9 at presolve 0 (measured on an earlier build) | runs `presolve=0`, which the bound needs |
| 3 | **Duals exact on the free columns** | in every PDLP solve 95 to 97 columns of the master alone carry a raw reduced cost that points at an infinite side, and the unrepaired bound is minus infinity in 20 of 34 solves; the repair moves 103 to 163 duals, by at most 1.95e-9 at presolve 0 (measured on an earlier build) | repairs them: one dual of each such column's support moved (2.3) |
| 4 | **A per-row residual with the solution** | PDLP stopped on its per-row test at 1e-6 is admitted at the contract 1e-6 on the two 4,096-device roots, and judged at 1e-9 leaves 196,234 and 139,317 rows beyond it (measured on an earlier build): what the engine reports does not say where each row stands | recomputes A x over every row itself |
| 5 | **A barrier that repeats itself, and a barrier point one can use** | two barrier solves of the 4,096-device root with the same settings took 5.41 and 5.45 s and 135 and 133 iterations, and left worst rows of 3.99e-3 and 1.49e-5 (395 and 417 rows beyond 1e-9), where PDLP's three runs at 1e-9 per row on each of six models repeated to the last bit. Barrier answers in 5.4 to 8.4 s on each 4,096- and 8,192-device model, and its point is refused at 1e-9 every time (36 to 1,129 rows beyond). Its tolerances tightened to 1e-9 or 1e-10 do not make it more accurate (at 8,192 devices 34 to 2,225 rows beyond in all 18 runs; at 4,096, 6 runs refused and 12 ended in a numerical error and a zero point): its stopping test reads none of them. It ignores a starting point. At 1,024 devices it answers in 1.68 s against HiGHS's 5.23 s and is refused (11,862 rows beyond 1e-9), where HiGHS's point is admitted (measured on an earlier build). A barrier point within 1e-6 per row would let the GPU pay at a quarter of the size: a prediction, not measured at that size | `cuopt_barrier` is a value of `pf.oracle.engine_gpu`, at the root alone; under a contract of 1e-6 it gave no word of its own (section 9, item 5) |
| 6 | **One context for many small LPs** | at small sizes HiGHS answers sooner: the 64-device root in 0.08 s against cuOpt's 2.19 s, the 256-device root in 0.88 s against 12.15 s (cuOpt's point refused, 4 rows beyond 1e-9), the 1,024-device root in 5.18 s against 21.23 s (measured on an earlier build: cuOpt's PDLP at 1e-9 per row against HiGHS's default). Every process that calls cuOpt holds a CUDA context of its own (design) | takes the GPU at the root alone, under one lock a host |
| 7 | **Iteration counts and a device-memory figure per solve** | `engine_iterations` reads -1 for a solve and 0 for a carried revision on the root's records of the 36 GPU-root runs that hold one (measured on an earlier build): -1 is the adapter's own initial value, which its cuOpt arm does not assign (`pf_OracleEngine.h`, `pf_OracleEngine.cpp`); it says what PlasticFog reads, not what the library's interface offers | nothing |
| 8 | **Reduced costs that are zero to 1e-9 in ABSOLUTE terms at this scale, or a stated bound on them**, so that PlasticFog's zero can be set with a reason | in the 16 kept 8,192-device runs the feeders' dual step (`PF_ORACLE_STEP event=dual_prepare`) repairs a free column in every record; the largest repaired reduced cost is 1.95e-9 under the GPU root, and below 1e-14 under HiGHS, against a band of 1e-7 (measured on an earlier build) | the repair band of `pf.oracle.dual_zero` (2.3) |
| 9 | **A termination, a bound, and a solve time that agree with the point** | on s1, s2, and d4 cuOpt's presolve leaves no integer column, and cuOpt returns `feasible_found` with its best bound minus infinity and a solve time of 0 s read back, on a point the product's check admits (its worst row 6.2e-10 to 8.9e-10 past its side, within 1e-9 x max(1, \|side\|)) and whose value, polished, is CBC's optimum; on s3 it returns `optimal` in 0.72 s; on w8 and w16, where its presolve keeps every integer column, its search returns `optimal` with its bound at its objective, in 1.14 s on w8 (measured on an earlier build) and in 2.03 to 2.38 s on w16 (measured on the release commit): there the termination, the bound and the solve time agree with the point | reads the point alone; the termination, the bound, and the time are recorded, never read |
| 10 | **A point within 1e-9 per row from the primal heuristics, or none** | `cuopt_heuristics` on s3 runs to its 10 s limit (10.1 s read back) and returns `optimal`, its gap 0, on a point one row of which is 1.861e-7 beyond its side, in every run. On w8 and w16 it returns `feasible_found` at its limit, on a point within 1e-9 per row in some runs and not in others: three direct solves were admitted on w8, and two of three refused on w16; in the product the point was refused on w8 in each of three runs, 1.58e-7 to 7.93e-7 beyond a row (measured on an earlier build), and on w16 in two runs of three, its worst row 4.259e-07 and 3.988e-07 (measured on the release commit). Where a point is refused, the worst row the check finds is the violation the engine itself reports beside its `optimal` or `feasible_found` (measured on an earlier build) | refuses the point; CBC answers the same model (`mip_engine_fallback=cbc why=point_refused`), its word 10.5 s later than CBC's alone on s3 and 10.35 s on w8 (measured on an earlier build), and on w16 at 20.682 and 20.782 s after the submission, against CBC's 10.395 to 10.475 s (measured on the release commit) |
| 11 | **A certificate the caller can check**: a completed search whose bound comes with what it rests on | CBC's completed search certifies the root's incumbent at round zero on s1, s2, s3, and d4, the word 0.46 to 0.61 s after the submission; cuOpt's answer is a point, so the root prices to its own bound: 18 to 391 rounds, the word 2.65 to 44.9 s after the submission (measured on an earlier build) | issues no round-zero certificate on cuOpt's point; the root prices on to the pricing's word (section 3) |

**The weight of the solver.** Measured on the release commit, with the GPU at
the root: the modeling language's compile is 0.902 of the first document's
time at 4,096 devices (283.2 of 313.8 s, over 14 submissions) and 0.886 at
8,192 (485.0 of 547.2 s, over 9), where the root's engine takes 34.42 s (the
median of three runs). A revision that changes only costs, bounds, or
right-hand sides is patched, not compiled: at 4,096 devices a tenth of the
devices' demand took 22.90 s, 10.45 s of it the root's warm solve, and the
same revision sent again, not solved, 13.05 s, the answer the root kept
checked and confirmed again (the median of three runs each). A change of a
coefficient or of structure compiles the models it touches again
(`pf_zimpl_seam.md`, section 7).

**Not an item of the list: a solve that did not converge.** One strict PDLP
solve of the 266,964-row LP in thirteen ran its limit out (measured on an
earlier build; section 9, item 1). The library's log is written to a file of
its own (2.3), so such a solve leaves a trace.

## 8. The test hooks

**`PF_TEST_ENGINE_TRACE=1`** (`pf_Oracle.h`). Compiled into the product,
inert unless set, records only: it seeds nothing, files nothing, and changes
nothing. At the first inexact engine solve of each process it follows the
engine's point, dry, through the stages a seed goes through, one record block
a stage (`PF_TEST_ENGINE_TRACE event=stage1 ... stage5`, `event=verdict`):

| stage | what is measured |
|---|---|
| 1 | the engine's x on the fused LP: A x recomputed, the worst row residual, the rows and bounds beyond 1e-9 and beyond 1e-6 on each row's scale |
| 2 | each block's slice against that block's own rows and bounds |
| 3 | every path a column or a plan travels on, and the loss measured on each |
| 4 | the column as DIP stores it, and the master column DIP builds from it: the coefficients dropped at `TolZero`, their count, sum, and largest |
| 5 | the recomposed point's residual on every master row, four ways (the engine's own master-only values; DIP's master with its dropped coefficients; the same with none dropped; the aggregates recomputed from the slices) |
| verdict | which of them is the cause: the solver's own residual, sparsification, a representation step, the aggregates, or none |

It follows an interior point to the step where it loses its feasibility
(2.3).

**`PF_TEST_BLOCK_ORDER_SEED=<s>`** (`pf_BlockOrderSeed.h`). Compiled into
the product, inert unless set. A master numbers its children's blocks by
ascending [service id](https://stanmanwplan.github.io/PlasticFog/glossary/#service-id) (a rule with no key: `transport_and_hosting.md`, section
3); s > 0 shuffles each master's children from that order, by SplitMix64
seeded by (s, the master's service id), and unset or 0 is the rule's order.
It is how a test shows that an answer does not depend on the block order: the
like-for-like suite `twelve` runs its instances under the rule's order and
under s = 1 and s = 2 (`tests/e2e/README.md`). The record is the rule's
(`PF_BLOCK_ORDER ... seed= declared=`).

The fault hooks (`PF_TEST_FAULT_*`) are in `correctness_contract.md`, section
7; none is repeated here. The forced refusals of section 6 need no hook: they
are a tolerance a deployment can name (`pf.oracle.engine_tol=1e-4`, or
`pf.oracle.engine_s` below the engine's time).

## 9. Known limits, and what is not on this page

Stated here so that nobody has to find them out. Each says what it rests on: a
measurement, with its label, or the code.

1. **A strict PDLP solve that did not converge, unexplained: one of thirteen**
   (measured on an earlier build). One in-service solve of the 266,964-row LP
   ran out its limit; the other twelve converged. Not reproduced and not
   explained: the way back kept the answer right. The GPU engines' limit is a
   constant, 300 s, and the library's log is written (2.3).
2. **8,192 devices in 161 services do not fit two hosts**: a 42 GiB tree
   (measured on an earlier build). The same fleet in 97 services answers
   (section 4). A service's size follows the tree it stands in
   (`transport_and_hosting.md`, section 4).
3. **The keys of this page cannot put a GPU at every master**: `auto` takes
   the GPU at the root alone, and `clp` or `highs` take none. Each process
   that calls cuOpt holds a CUDA context of its own (section 7, item 6).
4. **The exact root buys its bound with its incumbent** (section 3): where
   node 0's end falls on the root's budget there is a valid bound and no point.
5. **`cuopt_barrier` gave no word of its own under a contract.** At the root,
   under a contract of 1e-6 with the row tolerance at its default, each run
   once: at 4,096 devices barrier's point was refused and HiGHS answered,
   `optimal` / `proven`, 540.5 and 541.3 s after the first document's
   submission and 393.4 s after a changed revision's; where its point was
   admitted, at 4,096 devices on a revision and at 8,192 devices, no
   submission closed at round zero and none had a word (measured on an earlier
   build). These keys put barrier at the root alone.
6. **A GPU engine named without the contract seeds nothing from its point**:
   the campaign runs from the exact plans at the engine's duals (section 5).
7. **Below the GPU's threshold the root is the exact engine's.** Under the
   defaults a root under 250,000 rows does not take the GPU. One that names a
   lower `pf.oracle.engine_gpu_min_rows` can meet a PDLP point that misses
   1e-9 on a few rows: at 256 devices PDLP at 1e-9 per row left 4 rows beyond
   1e-9, standalone (measured on an earlier build), and such a point is
   refused and answered by the way back.
8. **Every engine measurement is on one family of instances, on one host's
   GPU.**
9. **An exact root solve that runs out its limit has nothing behind it** (2.3).
10. **An engine other than CLP runs a CLP cross-check on the first solve of a
    process whose LP has at most 20,000 rows**, by rule. Under `auto` at its
    defaults no node meets it; a deployment that names
    `pf.oracle.engine=highs`, or a GPU threshold at or under 20,000 rows, pays
    it: CLP's solve of the same LP, beside the engine's.
11. **The way back does not cover everything** (section 6): an admitted point
    that does not close, a child's refusal after admission.
12. **Where no row closes a free column on the side its reduced cost points
    to, the dual step is not armed** for that campaign (2.3).
13. **A capped fused MIP makes a campaign follow the clock** (section 3), and
    the model probe at an integer root can form no comparison within a short
    cap (`correctness_contract.md`, section 8, item 8).
14. **The lock is one host's**, and contention for it was not measured (2.3).
15. **A change of a coefficient or of structure is the recompile.** A
    revision that changes only costs, bounds, or right-hand sides is patched
    into the model each node holds (`pf_zimpl_seam.md`, section 7); one that
    changes a coefficient or the structure compiles the models it touches
    again, the leaves of each coordinator together, as it asks them to
    confirm the plan: at 4,096 devices a revision that added a device took
    142.7 s (one run; measured on the release commit). No key of this page
    moves that.

16. **What these rules mean with the oracle placed nowhere.** The rules of 2.4 are in force whatever is placed, and three kinds of document meet them (the tree's own end-to-end lanes): a leaf that answers `unproven` by design -- a pricing-call ceiling, a sampled engine, a cuOpt leaf, a [rider](https://stanmanwplan.github.io/PlasticFog/glossary/#rider) -- is re-asked and its round is not exact, so a campaign over such answers ends `feasible`; a failed remote block whose failure policy is `substitute` is priced by a stand-in, and the campaign over it ends `feasible` / `unproven`, exit 10 (2.4); and a held master's time is not the campaign's, so a held campaign is answered after the hold while its window lasts (2.2). Inside the oracle's exchanges a child is heard as in a round: the children's map is published for the status hook before the first exchange, so a child that answers by status (paused, stopped, a reported solver failure) ends the wait for it at once, and after a wait that missed the statuses are read; the answer is parked for the block's failure policy, which the next round applies without asking that child again (pricing record `outcome=answered_by_status`). An exchange does not ask a block that is substituted, whose child was not ready, or whose child already answered by status (`PF_CAMPAIGN_EXCHANGE event=not_asked service= exchange=gather|confirm|price|<where> block= child= why=substituted|not_ready|answered_by_status`). A price or a confirmation asked outside a pricing round of ONE child waits that child's own reply limit where it has one -- declared in the document, patched in the campaign (`limit_source=patch`: a patch taken in a hold takes the campaign's next waits), or derived from the child's time limit -- as a round's wait reads it; a confirmation takes that limit only where it is shorter than the confirmation's own 60 s, and the gather keeps its own wait (`pf.hosting.model_wait_s`). Prices asked of several children TOGETHER wait one deadline, the longest of their own limits, so a child with a shorter limit is waited for that long too. Confirmations asked of a node's leaf children together do not: each keeps the wait of a confirmation asked alone, counted from its own request (2.1, `pf.oracle.confirm`). A mid's confirmation one level down waits `pf.oracle.confirm_wait_ms`, whatever the child's own limit. On the legacy `.ini` path, which publishes no envelope, the master's printed block says the word its own records earned (`correctness_contract.md`, section 3): with every leaf killed at the first price publish (the harness's self-test) the three stand-ins price the blocks, the objective is the optimum, 5.33, and the word is `Feasible`, `BestLB = none`. A lane whose reference is the pricing campaign's own trajectory names `pf.oracle.placement=none` where it is defined, with its reason (`tests/e2e/README.md`, "The reason beside an expectation"): column generation without the oracle is still the product's, one key selects it, and the rules are not the placement's.

17. **A warm GPU solve that is refused, or that does not end, costs a second
    GPU solve.** The revision is solved again on the GPU without the point
    before the way back acts, so where the cold solve fares no better (the
    strict check on a point PDLP leaves just beyond 1e-9, or an LP PDLP does
    not finish at 1e-9 within its limit) the revision pays the warm solve, the
    cold one, and the exact engine's. At 8,192 devices a revision of a
    tenth of the devices' demand had its warm point refused in each of five
    runs, and the cold solve after it answered: 71.40 s (the median of three
    runs), against 49.15 s with `pf.oracle.root_warm=exact` (one run; measured
    on the release commit; **The fleet at 8,192 devices**, section 4). A revision whose LP the root holds unchanged is solved on no
    engine, under `on` and `exact` alike, so the warm start costs no GPU
    solve there. `pf.oracle.root_warm` is `on` by default; `exact` starts the
    GPU cold and keeps the exact engine warm.

18. **The integer option's limits that no test reaches.** The seven lanes that
    set `pf.oracle.engine_gpu_mip` each need cuOpt, set no other GPU key, and
    send one document. So no test runs a root on a host without cuOpt under the
    key: the unit tests answer an engine that is unavailable, that lacks the
    integer interface, that fails or that throws, each by CBC at the solve
    itself, and the lanes are skipped where cuOpt cannot run. No test runs an
    integer root under the key through a second revision: by the code, a
    changed revision's fused MIP goes to cuOpt again and its point is checked
    again, and an unchanged one keeps the fused MIP's result (design). No test
    sets the two GPU keys together, `pf.oracle.engine_gpu` and
    `pf.oracle.engine_gpu_mip`. And no test or measurement reaches an integer
    document under the application contract with an admitted GPU point. Four
    runs sent an integer document under the application contract to a GPU root,
    two of them with `pf.oracle.engine_gpu_mip` set and so with both GPU keys:
    none was refused, the close on the incumbent ran in none, and the words
    were right (`proven` on one row, `proven_under_contract` on the other). But
    in none was the GPU's point admitted at the integer node: it was refused in
    two, and the engine ran to its 300 s limit in two (measured on the release
    commit). The guard that keeps the close on the incumbent out of that case
    is held by reading the code alone (open).

**What is not on this page.**

- **The block order** is not a key and not a switch: it is a rule with no key
  (`transport_and_hosting.md`, section 3). A master numbers its children's
  blocks by ascending service id, the module id breaking a tie, so a block's
  number at its master is the rank of its service id among that master's
  children and never depends on the problem's name (`PF_BLOCK_ORDER
  master_service= ... canonical=1 blocks=`). Its test hook is
  `PF_TEST_BLOCK_ORDER_SEED` (section 8).
- **Not values of any key:** `dual_only`, `skip`, and `plan` as integer modes
  (the code of `plan` is what `pf.oracle.mip_no_point=plan` runs); an early
  stop inside a tolerance (`PF_STOP_TOL`: it is not `pf.contract.stop_tol`;
  `correctness_contract.md`, section 4); the fused LP's dual re-solve; a GPU
  engine as a value of `pf.oracle.engine`; a call budget named from an earlier
  run.
- **The instruments** (the gap trace, the branch trace, and their kind) are
  test hooks, default off; nothing on this page needs one.
