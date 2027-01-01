# Currently implemented decomposition architectures

Before building your model, use this page to determine whether PlasticFog
supports your optimization problem and the decomposition architecture you
intend to use.

This page covers:

- **Supported problem types and decomposition architectures.** Which classes
  of optimization problems PlasticFog can solve and how their decomposition
  hierarchies can be structured.
- **Modeling requirements and limitations.** The conditions your model must
  satisfy, what happens when a condition is violated, and how to adapt your
  model accordingly.
- **Service identification and configuration.** How services acquire their
  ids, how to set [configuration keys](../glossary.md#configuration-key), and
  which keys a first run is most likely to need.
- **Environment variables.** A reference to the environment variables of the
  product and of its installation.

If PlasticFog refuses a submission,
[Problem input](../reference/api/problem-input.md) identifies which validation
[gate](../glossary.md#gate) issues each refusal code. The repository's
`docs/authoring/codes.md` provides a comprehensive description of every
refusal code.

## How decomposition concepts map to PlasticFog

PlasticFog represents a decomposed optimization problem as a hierarchy of
cooperating services. Each node has a specific role, and each boundary between
a parent and a child defines how they coordinate their work. The following
table relates standard mathematical decomposition terminology to its
implementation in PlasticFog.

| Decomposition terminology | PlasticFog implementation |
|---|---|
| Problem decomposition | The [topology](../glossary.md#topology) defines how the problem is divided into nodes and which decomposition method governs each parent–child boundary. |
| Master problem or restricted master problem (RMP) | A [master](../glossary.md#master) service coordinates its subproblems. The master at the top of the hierarchy is the [root](../glossary.md#root). |
| Subproblem or block | A [leaf](../glossary.md#leaf) service holds and solves a single [block](../glossary.md#block). |
| Intermediate master in a nested decomposition | A [mid](../glossary.md#mid) serves two roles. It acts as a leaf to its parent and as a master to its children. |
| Linking constraints | Constraints defined in the master's own model, represented by rows named `rmp_*`. |
| Linking variables in Benders decomposition | [Linking columns](../glossary.md#linking-column) declared by name at the parent–child boundary. |
| Column generation in Dantzig–Wolfe decomposition | A leaf uses its master's current dual prices to generate a candidate column and offers it to the master. |
| Cut generation in Benders decomposition | A leaf evaluates a proposed allocation and returns either a [feasibility cut](../glossary.md#feasibility-cut) or an [optimality cut](../glossary.md#optimality-cut) to its master. |
| One iteration of the master problem | One [round](../glossary.md#round) at that master. |

## The problems it solves

One linear objective, minimized, over linear rows, with continuous and integer
columns: a linear program (LP) or a mixed-integer program (MIP). The models are
written in Zimpl, a modeling language ([Zimpl language reference](../guide/zimpl-language.md)).

- **Minimize only.** A model that declares `maximize` is refused
  (`zimpl.maximize_unsupported`). Minimize the negated objective instead: the
  answer's objective is then the minimum, and its negation is your maximum.
- **No quadratic objective: it is dropped, not refused.** The model compiler
  writes no quadratic term of an objective into the model it builds, and says
  nothing: both gates pass, and the run answers for the objective that is
  left, with a proof of it. A copy of the radio station whose objective
  squares each choice answered `optimal`, `proven`, at 0, where its optimum is
  7. Keep every objective linear. This is a
  [known issue](../known-issues.md#a-quadratic-objective-is-dropped).
- **An indicator constraint becomes rows and columns of the compiler's own.**
  Zimpl turns a conditional constraint (`vif ... then ... end`) into linear
  rows, which take the name of the constraint they come from, and binary
  columns that it adds and names itself. A copy of the radio station with one
  such constraint at its master answered its optimum, and the answer listed one
  of the compiler's columns (`__rmp_@8`) among its values.
- **No special ordered set and no ranged row at a price-directed master.** A
  model that declares a special ordered set (SOS1 or SOS2), or a ranged row
  (a row bounded on both sides) at a Dantzig–Wolfe master, passes the
  [deep gate](../glossary.md#gate) and is refused by name when the run solves. This is a
  [known issue](../known-issues.md#refused-when-it-solves).

## The decomposition architectures that run

A boundary between a parent and its child uses one of two methods.
Price-directed coordination (Dantzig–Wolfe) sends prices down and takes columns
back. Resource-directed coordination (Benders) sends an allocation down and
takes cuts back. Five decomposition architectures run end to end, each checked
against an optimum derived independently of the run:

| Decomposition architecture | The tree | [Service levels](../glossary.md#service-level) run |
|---|---|---|
| flat price | a price-directed root over leaves | two |
| nested price | price-directed at every boundary, through mids | up to six |
| flat resource | a resource-directed root over leaves | two |
| mixed | price-directed boundaries above, a resource-directed boundary at the bottom, between a mid and its leaves | up to six |
| nested resource | a resource-directed root over a resource-directed mid over leaves | three, and no more |

Depth here is counted in service levels: the root is the first level, and the
leaves are the last. The counts are those of the configuration ladder kept in
the repository (`tests/fixtures/bhs/`): 82 configurations, of which 59 are
solves that match an independent value, 15 refusals, 6 state cases, and 2
ceilings (measured on the release's code, one run; [The configuration
ladder](../quality/tests/index.md#the-configuration-ladder)). The performance trees of
[Measurements](../measurements.md#models) run at three, four, and five service
levels.

**The mixed decomposition architecture's condition.** The resource-directed
mid's leaves answer for feasibility only: the mid's model gives the column that
stands for its leaves' recourse no objective cost. A mid whose model costs it is
refused (`boundary.recourse_cost_not_supported`). A tree in which two or more
mids each coordinate their own leaves by resource-directed (Benders)
decomposition passes the gates, and no test of the repository and no
configuration of the ladder runs one (design).

**The nested resource decomposition architecture's conditions.** It runs only
when all of these hold, and a document that misses one is refused before
anything runs:

- the mid's model is continuous, since each cut comes from linear programming
  duality (checked by the deep gate and again when the run starts);
- the mid's master is bound to the `clp` engine;
- the document's `execution.innerSolvePolicy` is `converged`, so the mid answers
  from a finished inner [campaign](../glossary.md#campaign);
- each linking column has the same name on both sides of the mid's upward
  boundary;
- the mid's children are leaves, coordinated by Benders, and the mid's model
  gives the column that stands for their recourse an objective cost.

**Refused decomposition architectures.** Each is refused before anything is
published, by a code or by a note that names it:

- a resource-directed leaf with an integer column (`problem.integer_resource_recourse`,
  `zimpl.integer_recourse_column`): its cuts would be invalid, not weak;
- one node that coordinates some children by prices and others by allocations
  (`topology.mixed_downward_paradigms`);
- a resource-directed boundary above a price-directed one (Benders over
  Dantzig–Wolfe), and Benders under Benders outside the conditions above;
- a Lagrangian binding and a subgradient binding: a document may name them, and
  none runs;
- a [stand-in](../glossary.md#stand-in) for a resource-directed child (`boundary.substitute_invalid_for_resource`),
  and results asked of a node that is not a master (`results.scope_not_master`).

**How deep a document may be.** The document reader refuses a node more than 64
levels below the root (`topology.depth_limit`). Between the depths above and
that limit, a document is accepted and its depth is unproven.

## The limits that decide whether a model fits

**Six significant digits.** Zimpl hands every engine its numbers through a
format that keeps six significant digits, so 123456789 would reach the engine as
1.23457e+08 and the run would answer another problem. A literal with more
digits is refused (`data.precision_exceeds_mps`), with the file, the line, and
the literal. Scale or round the data. A [service id](../glossary.md#service-id) in a `per_service_id` file is
exempt. A coefficient the model computes, such as `1/3`, is not seen by that
check ([Known issues](../known-issues.md#coefficients-past-six-significant-digits)).

**Every block bounded.** A leaf's pricing problem must be bounded by its own
rows and column bounds. An unbounded block ends the run with `error`
(`solver.block_unbounded`, exit 7), even where the linking rows bound the
whole problem ([Known
issues](../known-issues.md#unbounded-and-infeasible-blocks)). Give the block's
columns upper bounds, or a row that caps the direction.

**A variable's bounds.** In AMPL a variable is free unless its declaration
bounds it; in Zimpl it is at least 0 unless its declaration says otherwise. A
translation that leaves a free variable's declaration as it was makes it
nonnegative: write `>= -infinity` for a free variable
([Zimpl language reference](../guide/zimpl-language.md#variables)).

**A column belongs to one block.** A column in the rows of two children's blocks
is priced twice with nothing tying the copies together, and the decomposition
would solve another problem without an error. The deep gate and the master
refuse it (`zimpl.column_spans_two_blocks`). A quantity two children share is a
master column, related to each child's columns in the master's `rmp_*` rows. A
row that relates two children's columns is a master row in the same way.

**Index values and service ids.** The tree routes a row or a column to a child
when its name carries the child's service id as a whole run of digits. A row
indexed by a number of your own that equals a service id is therefore routed to
that child's block. Keep your own numeric indices out of the values of your
service ids, or index by names ([Known
issues](../known-issues.md#an-index-value-equal-to-a-service-id)).

**One name for each linking column.** A linking column on a boundary is declared
by its scalar name, such as `commission_1_2`. An indexed name with a comma in
it, such as `commission[u,b]`, is refused (`coupling.symbol_unserializable`). Flatten it to
scalar names; the data tables it reads need not change.

**One block is one process.** Each leaf is a service of its own: a process with its own Data Distribution Service (DDS) participant, its own compiled model, and its own pricing solve each
round. A model of many small blocks must therefore be grouped into fewer leaves.
The measured performance trees grouped 64 or 128 electrical devices into each
leaf, under a layer of mids: at 8,192 devices, 64 leaves under 32 mids, 97
services in all. A grouping must keep each block whole: every column of a block
in one leaf, and nothing linking two leaves but the master's rows. Identical
blocks are not recognized as such: each is priced on its own.

**What the answer can carry.** A document, a model file, or a data file is at
most 16 MiB. An answer carries at most 50,000 column values and 8 MiB; past
either, the values are cut short (`primalValuesTruncated` in the [results
document](../glossary.md#results-document)). For the whole solution, write the whole model with the application's
`--dry-run --deep --monolith <file>` and solve it with any solver. The answer's
objective is the run's in either case.

**The deep gate needs explicit placement.** The deep gate (`--dry-run --deep`)
compiles every model of a document and refuses the silent defects above. A
document whose services are found by a query at submission cannot take it
(`placement.deep_requires_explicit`): name the service ids explicitly to use it.

**An integer master.** The root solves its [gathered model](../glossary.md#the-gathered-model) as a MIP first. Where
that does not close, it runs the branch-and-price search of
COIN-OR's Decomposition for Integer Programming framework (DIP), pricing each node of the search
through its children.

## How a service gets its id

A service id is the number that names a service. Every service reads its own
from a one-line file in its working directory: `pf_Rmp_Service_Id.ini` for a
master, `pf_Subprob_Service_Id.ini` for a leaf. The repository ships one master
(1038) and three leaves (10058, 10048, and 10038), each in a directory of its
own, beside the [Register](../glossary.md#the-register) (1), the OverallProblem service (1025), and the
application (1012).

A document names the ids it needs, under `placement.explicit.serviceIds`, or
asks the Register for them with a query at submission. The ids reach a model
through the `per_service_id` data file, conventionally `subprobs.data`: the
document's ids replace its contents, and each leaf receives its own id. When the
[workbench](../glossary.md#workbench) starts a deployment, each service keeps
the id of the directory it is staged from, and a leaf the document names by an
id of its own is staged from the first leaf's directory with its id file
rewritten.

## How a configuration key is set

A configuration key, such as `pf.oracle.engine_gpu`, is a setting of a
deployment or a process. Every key has one default, and a process given nothing
runs under every default. A process is given keys through one environment
variable, `PF_CONFIG`, inline or from a file:

```text
PF_CONFIG='pf.oracle.engine_gpu=cuopt_pdlp;pf.oracle.engine_gpu_min_rows=1000'
PF_CONFIG=@/path/to/keys.cfg
```

A file holds one `key=value` a line, and a `#` starts a comment. A process
passes the variable to every process it starts, so keys given to the [conductor](../glossary.md#conductor)
or a [launcher](../glossary.md#launcher) reach every service. Each service prints one `PF_CONFIG` line when
it starts, naming every key's value. An unknown key, or a value its key does not
take, is refused by name on the process's stream, and the key keeps the value it
had. The repository's `docs/configuration/keys.md` lists every key, with its
default and what was measured for it.

To give keys to a deployment, set the variable on the command that starts the
conductor:

```bash
PF_CONFIG='pf.contract.stop_tol=1e-6' build/pf --app-dir ~/pf-first/app --domain 440 --inforepo-port 12540 ping
```

Every service of the deployment that conductor then starts is given the keys. A
conductor that is already running keeps the keys it was started with: a later
command's `PF_CONFIG` does not reach it, and nothing says so. Stop it first
(`build/pf conductor stop`). A conductor serves one deployment in its life.

The keys a first run needs:

| Key | Default | What it does |
|---|---|---|
| `pf.transport.discovery` | `rtps` | how services find each other; a command that names a repository port chooses `repository` ([The network](network.md)) |
| `pf.oracle.engine_gpu` | `none` | the GPU engine the root's linear solve may take: `cuopt_pdlp`, or `cuopt_barrier` |
| `pf.oracle.engine_gpu_min_rows` | `250000` | the GPU engine takes the root's linear solve only at this many rows or more; a smaller root takes the exact engine. To show a GPU root on a small model, set it lower, as the example above does |
| `pf.oracle.engine_gpu_mip` | `none` | the engine of the root's integer solve: `none` is CBC; `cuopt` and `cuopt_heuristics` are NVIDIA cuOpt's. A cuOpt point is checked and admitted as the root's incumbent with no proof; CBC answers a refused point ([The GPU in the solution](../gpu.md#cuopt-at-an-integer-root)) |
| `pf.oracle.root_warm` | `on` | what the root starts a revision's solve from: `on`, the exact engine from its last basis and the GPU engine from its last answer; `exact`, the exact engine alone; `off`, nothing kept. Under `on` and `exact`, a revision that changed nothing is not solved again: the kept answer is checked and carried |
| `pf.oracle.point_contract` with `pf.contract.row_tol` | `0` with `1e-9` | the application contract: the tolerance at which an inexact engine's point may be used, and the row tolerance every point is checked at. `0` is strict. Set and read the two together ([The GPU in the solution](../gpu.md)) |
| `pf.contract.stop_tol` | `1e-6` | the relative gap, on the scale of the larger of 1 and the value, within which an answer may say `optimal`; above it the answer says `feasible` |
| `pf.hosting.ready_timeout_s` | `1200` | how long a master waits for its children to take up a campaign's model, seconds; a document's `limits.readinessSeconds` on a master's binding comes first |

## Environment variables

Every variable of the product and of its installation that these pages mention, once. The variables of the measurement tools are given with their commands ([The commands](../measurements/method.md#the-commands)), and those of the tests with the tests.

| Variable | Read by | What it does |
|---|---|---|
| `PF_CONFIG` | every process | the configuration keys, above |
| `PF_CONDUCTOR_SOCK` | the workbench | the conductor's socket, in place of `~/.plasticfog/conductor.sock` |
| `PF_LOG_LEVEL` | every service | the least severity a service logs: `debug`, `info`, `warning`, `error`, or `fatal`; `info` unless set |
| `PF_SUBPROB_REPLY_TIMEOUT_SECONDS` | a master | how long a master waits for a leaf's reply, seconds: 600 unless set, at most 86,400 |
| `PF_MISSING_SUBPROB_POLICY` | a master | the [failure policy](../glossary.md#failure-policy) for every child, for the whole run; `PF_SUBPROB_POLICY_<serviceId>` sets one child's and comes first, and a document's `onMissingSubproblem` key reaches no part of the runtime |
| `VENDOR_ROOT` | the installation | where the vendor libraries are built ([Installation and startup](installation.md)) |
| `PF_CUOPT_LIB`, `LD_PRELOAD` | the cuOpt engine | where cuOpt's library is, and the CUDA runtime it needs ([Installation and startup](installation.md)) |
| `PF_RUNS_KEEP` | the test [lanes](../glossary.md#lane) | how many kept lane directories stay ([Running the tests](tests.md)) |
| `PF_REMOTE_PROFILE` | the test lanes | the second host's [deployment profile](../glossary.md#deployment-profile), for the lanes labeled `remote` |
| `PF_CHAOS`, `PF_TEST_POOL_SELECT`, `PF_BUILD_DIR` | the tests | faults and choices the tests set; never set them for a run |
