# The performance instruments

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

This directory holds the tools that make and run the performance instances:
`gen_perf.py`, the instance generator; `perf_run.sh`, which runs one campaign
on one instance and writes one row; and `collect.py`, which reads a run's
streams into that row and aggregates rows into tables. The instances
themselves, their manifest and their oracles live in `tests/fixtures/perf/`.

## `gen_perf.py` -- the instance generator

One invocation writes ONE instance directory, named by `--out`, from a family,
its parameters and one integer seed:

```
gen_perf.py --family f1 --seed N --out DIR --children W --childsize n [--degeneracy d] [--skew s] [--id ID] [--pricing-call-ceiling C]
gen_perf.py --family f2 --seed N --out DIR [--depth 3|4|5] --children-per-level M,L|M1,M2,L|M1,M2,M3,L --childsize n [--id ID] [--pricing-call-ceiling C]
gen_perf.py --family f3 --seed N --out DIR --sites W --plans-per-site p --childsize n [--integral] [--id ID] [--pricing-call-ceiling C]
gen_perf.py --family f4 --seed N --out DIR [--depth 3|4|5] --children-per-level M,L|M1,M2,L|M1,M2,M3,L --leaf-kind choose|plan|net [--childsize n] [--plans p] [--net-size s] [--fused] [--integral] [--id ID] [--pricing-call-ceiling C]
gen_perf.py --family f5 --seed N --out DIR --tree A,B,C,D --shape FLAT|WIDE_ROOT|DEPTH4|DEPTH5|WIDE_COORD|DEPTH4_WIDE [--slots T] [--devices-per-leaf K] [--copies whole|lean] [--id ID] [--pricing-call-ceiling C]
```

Every family also takes `--reply-timeout-seconds S` and `--results-wait-seconds W`,
and f2 also `--inner-iteration-bound B` and `--mid-capacity-factor F`
(`gen_perf.py`'s usage header says what each does). An f4 or f5 instance
lists its files, each with its sha256, in its `manifest_row.tsv`.

The directory holds:

| file | what it is |
|---|---|
| `Pf_<id>.problem.json` | the base `pf.problem_definition.v1` document |
| `Pf_<id>.zpl` | the root price master; staged as `Pf.zpl` at run time |
| `Sub_01.zpl` | the root's per-child block rows |
| `M_rmp.zpl`, `L1_sub.zpl` | f2 only: the level-1 mids' price master and the per-child rows it includes |
| `M<l>_rmp.zpl`, `L<l>_sub.zpl` | f2 at depth 4 and 5 only: the same for every deeper mid level l |
| `Pf_<id>_mono.zpl` | the MONOLITH twin: the same problem as one model |
| `*.data`, `m<mid>/*.data` | the instance data the models read |
| `manifest_row.tsv` | the instance's row for the manifest, every file's sha256 |

The document names its root model `Pf.zpl`, which the RMP service requires by
name, and no file of that name is written: `Pf_<id>.zpl` is installed under it
when the instance is staged (`tests/e2e/run_document.sh --install-as
Pf.zpl=Pf_<id>.zpl`), so the only reference the document leaves unresolved is
the one every pf00*/pfe00* fixture leaves.

### The families

Every variable is continuous, so every monolith is one LP and its optimum is
engine-independent to a tolerance (`--integral` is the exception: it makes f3's and f4's plan variables binary, and an integral f4 leaf names `cbc`).

- **f1 WIDE.** A flat price-directed root over W choose-one children of n
  options each, contending for ONE shared capacity row: the pfe006 farm
  fixture's algebra, scaled. A child's options lie on a strictly convex cost
  curve against their resource use -- its n-1 segment slopes are distinct
  small fractions drawn from the seed, so every coefficient is an integer of at
  most six significant digits -- and every option is some coupling price's
  answer. `--degeneracy d` adds to every child, at the optimal coupling price,
  d - 1 copies (equal cost and usage) of its least-index minimizing answer: at
  least d exact ties there, more where the price already had several;
  `--skew s` gives the first child (the highest service id) n * s options.
  The generator computes the LP optimum by hand -- the Lagrangian dual,
  maximized exactly in fractions over every breakpoint -- and writes it into
  the document as `perfHandOptimum`.
- **f2 DEEP.** f1 stacked at depth 3, 4 or 5: a price-directed root over one
  to three levels of price-directed mids over choose-one leaves of n choices.
  `--children-per-level` names the mids per master at each mid level and then
  the leaves per lowest mid -- `M,L` at depth 3, `M1,M2,L` at depth 4,
  `M1,M2,M3,L` at depth 5 (each mid count 1..32, the leaves 1..64), always
  `--depth` minus one counts. The root buys a mix of each level-1 mid's
  options; a mid's option k is realized only when every child of the mid takes
  its choice k, under the mid's own capacity row, at every level. Everything
  below the root carries feasibility, not cost. The columns are named by the
  level that prices them (`PICK` at the root, `CPICK`, `CCPICK`, `CCCPICK`
  below it), and a mid below level 1 also declares its ancestors' interface
  columns, each over its ancestor's own options, which its parent's stub
  declares (the interface-closure rule); no row names them, so none is
  compiled. The draws are breadth-first: every level-1 mid's costs and
  usages, then the capacity weights of every level-1 mid's children, then of
  every level-2 mid's, and so on.
- **f3 PORTFOLIO.** f1 with plan-mix children: each of W sites takes a convex
  mix of p candidate plans, buys n items at unit cost to cover its demand, and
  is capped item by item by the supply its plan mix provides; the plans draw
  on one shared budget. `--integral` declares the plan variables binary.
- **f4 INDUSTRIAL.** A deep hierarchy, at depth 3 to 5, whose every level
  decides something of its own. A leaf is a production unit of one of three
  kinds (`--leaf-kind`): `choose`, a convex combination of n options
  (`--childsize n`), each with a cost, an output, and a use of each of four
  shared resources; `plan`, f3's plan-mix shape (`--plans p` plans by
  `--childsize n` items); and `net`, a transportation LP of s sources by s
  sinks (`--net-size s`). Every mid decides a capacity expansion per shared
  resource and a local processing level, bounds its children's use and meets
  its demand share with rows of its own, and reports its cost, its output, its
  use of each resource, and its expansion spend upward through interface
  columns; the root holds a global demand row, a capacity row per resource,
  and an expansion budget. `--children-per-level` counts as in f2 (mids
  1..32, leaves per mid 1..64). `--integral` is for plan leaves only. The
  family's other options (`--fused`, at depth 4 or more; `--plan-own-index`;
  `--equality-reporting`; `--expose-integers` and `--expose-self-integer`;
  and the integral plan's `--resources`, `--tight`, and `--corr`) are
  described in `gen_perf.py`, at the f4 family and its integer axes.
- **f5 DISTRIBUTION GRID.** One physical problem: a distribution tree of four
  fan-outs (`--tree A,B,C,D`, whose product N is the number of devices) over
  `--slots T` time slots (96 by default). The devices are LP blocks (electric
  vehicle charging, a flexible load as the convex hull of its start times, and
  a home battery), and the objective sits on the root's own columns (energy
  bought at the price, and the peak at the peak price). `--shape` names which
  physical levels are Dantzig-Wolfe masters, and every shape of one instance
  is the same LP with the same optimum. `--devices-per-leaf K` puts K
  consecutive devices in one leaf service (WIDE_COORD and DEPTH4_WIDE are the
  shapes for K of 16 or more), and `--copies lean` writes a master's rows for
  a mid child as an interface stub instead of the child's whole subtree, so
  that the true model comes from gathering (`pf.oracle.subtree_model=gather`).
  The instance's default id is `f5_n<N>_t<T>_<shape>`, the shape in lower
  case, then `_k<K>` and `_lean` when they apply. `gen_f5.py`'s header gives
  the physical model, the levels each shape makes masters, and the document
  form.

The base document carries no `solver.speculation` block; every price leaf runs
on `highs` (an integral f4 leaf on `cbc`) with a `terminal_only` certification policy (seed 20260816); every
master is `dip`; every placement is explicit, in the pfe006 numbering (the root
1038, the mids 1048 upward level by level, breadth-first, the leaves 10058
downward). An f2 instance's default id is `f2_m<M>_l<L>_n<n>` at depth 3 and
`d<depth>_c<the counts joined>_n<n>` at depth 4 and 5 (`d4_c224_n200`).

### Determinism and regeneration

One seed reproduces an instance byte for byte: every coefficient comes from
`random.Random(seed)` in a constant order, every number is an integer, and the
document is written by `json.dumps(indent=2, sort_keys=True)`. The family, the
parameters and the seed are in the document's `problem.metadata`
(`perfFamily`, `perfParameters`, `generatorSeed`).

```
gen_perf.py --from-manifest tests/fixtures/perf/MANIFEST.tsv --row <instance> --out DIR
```

regenerates a manifest row from that row's family, parameters and seed alone,
then compares every file's sha256 with the row's digests and refuses (exit 1,
one `DIGEST MISS` line per file) when any differs. An instance is used only
after its regenerated bytes match its digests.

### Variants

```
gen_perf.py --derive BASE.json --out VARIANT.json [--columns K] [--epsilon E]
            [--perturbation-seed S] [--policy MODE] [--rate P] [--engine NAME]
```

writes a measurement variant of a base document, changing every price leaf
alike and nothing else: the speculation block (K from 2 to 16 puts it in, K = 1
takes it out), the certification mode and its rate, the engine. It prints every
changed leaf as `<json pointer>\t<old>\t<new>`, then `changed=<n> stray=<n>`,
and refuses a result that touched any other pointer.

### The pricing-call ceiling

`--pricing-call-ceiling C`, a whole number from 1 to 1000000000, writes
`solver.limits.pricingCallCeiling` C into EVERY master binding the document
emits -- the root's and every mid's -- so every master module carries the
ceiling in place of its default of 10000. It is a generation option, not a
family parameter: the document's `perfParameters` stays the string without it,
every file but the document is byte-identical to the generation without it,
and the instance's `manifest_row.tsv` carries it LAST in its `parameters`
cell, as `pricingCallCeiling=C`, so `--from-manifest` regenerates such a row
with its ceiling. Without the option nothing is emitted.

### What it refuses

A parameter outside its range, an f2 `--children-per-level` list of other
than depth - 1 counts among them; a data value of more than six significant
digits (Zimpl's MPS writer prints `%12g`, so an engine would be handed another
number -- every capacity is rounded down to six); a set of service ids in which one id is a
substring of another (the block generator routes a column to a child by the
child's id inside the column's name -- option names are letters only for the
same reason); an `--out` that exists and is not empty; a
`--pricing-call-ceiling` outside 1 to 1000000000; a manifest row whose
regenerated bytes miss their digests.

## The manifest row

`manifest_row.tsv` is one tab-separated row in the columns of
`tests/fixtures/perf/MANIFEST.tsv`: `instance`, `family`, `parameters`, `seed`,
`oracle`, `cpu_wall_median_s`, `cpu_wall_spread_s`, `cuopt_wall_median_s`,
`cuopt_wall_spread_s`, `files`. The generator writes `-` in the five oracle and
wall columns, which the manifest fills; `files` is every emitted file but the
row itself as `<path>:<sha256>`, space-separated, in byte order of the paths.

## `gen_revision.py` -- a changed revision of an f5 instance

```
gen_revision.py <instance dir> --out DIR [--change demand|demand-all|limits|prices|mixed] [--frac 0.1] [--factor 0.95] [--id ID]
```

It scales numbers in an f5 instance's data files by `--factor` and writes the
`pf.problem_update.v1` document that carries the change,
`revision_<change>.update.json` (base revision 1, one json_patch `replace` of
a data resource's file per changed file), with the changed files under
`upd_<change>/`. `demand` scales the EVs' energy and the battery homes' load
(right-hand sides), `limits` the EVs' and batteries' rate and charge limits
(bounds), `prices` the energy and peak prices (the root's costs), `mixed` all
three and the root's base load, each for the first tenth (`--frac`) of the EVs
and battery homes in device id order; `demand-all` scales the demand of the
first tenth of all the devices, the flexible loads' profiles included, which
are coefficients and so change the models' structure. The script's header
says which columns of which files each change scales. It uses the standard
library and `gen_f5.py`'s datum format only. The revisions of
`tests/fixtures/revision_patch/` are its output, and that directory's README
says how they were made.

## `perf_run.sh` -- one campaign, one row

```
perf_run.sh --row <instance> --tsv <file> --workdir <absolute dir>
            [--columns K] [--policy always|terminal_only|sampled] [--rate P]
            [--engine NAME] [--placement local|rlocal|remote|split] [--profile FILE]
            [--domain N] [--inforepo-port P] [--timeout S] [--keep]
            [--label TEXT] [--update-doc FILE --update-after S]
            [--manifest PATH]
```

One invocation, in order:

1. regenerates the instance from its manifest row with `gen_perf.py
   --from-manifest`, which refuses bytes that miss their digests;
2. derives the variant with `gen_perf.py --derive` -- K (1, the default, is no
   farm; 2 to 16 a farm with epsilon 0.2 and the instance's manifest seed as
   the perturbation seed), the certification mode and rate, the engine of
   every price leaf -- and keeps the key-path diff as `derive.txt`;
3. refuses to start unless the host is quiet: no `pf_` service, InfoRepo,
   conductor, launcher or `nc` running, since one constellation runs at a time;
   at `remote` and `split`, the profile's ssh host likewise (`pgrep` over ssh);
4. runs the campaign: at `local` through `tests/e2e/run_document.sh`, which
   builds the constellation from the document's own explicit service ids,
   installs `Pf_<instance>.zpl` as `Pf.zpl`, submits through `pf_App`, waits
   for the envelope and tears down; at `rlocal`, `remote` and `split` through
   the conductor's deployment route (below); with `--update-doc`, one
   `pf.problem_update.v1` is sent through `pf_App --update` against the
   campaign's snapshot `--update-after` seconds after the submission;
5. checks the host is quiet again (both hosts at `remote` and `split`);
6. reads the streams with `collect.py parse` and judges the envelope against
   the manifest's oracle;
7. appends ONE row to `--tsv` (the header first when the file is new) and one
   trajectory file beside it, and removes the workdir by its path only when
   the campaign runner ended 0, collection succeeded, the row is `at-oracle`,
   the host is quiet and `--keep` is not given. A workdir that stays carries
   the application's own streams beside the row's evidence, `app.out` and
   `app.err`, copied from `run/`, where both launchers write them.

With `--update-doc`, the constellation is held after the application exits
until the update client exits or `--update-after` + 90 seconds pass (the
client's own answer wait is 60 s, and 30 more are slack), so the update is
answered by the services it addressed: at `local` through
`run_document.sh --hold-until <workdir>/update_exit_code <seconds>`, the
client's exit file being the marker, and at `rlocal`, `remote` and `split` by
the same wait before `pf deploy stop`. The client is pointed at `localhost` at
`local`, and at the conductor host's address with `lib.sh`'s address form at
`rlocal`, `remote` and `split`; its output is kept as `update.out` and
`update.err`, its exit and
clock as `update_exit_code`, `update_sent_utc` and `update_exit_utc`, and on
delivery it writes the new definition and topology snapshot,
`run/app/results_upd.problem.json` and `run/app/results_upd.topology.json`.
An update republishes and does not solve (`docs/design/spot_updates_runtime.md`
4.3): the root adopts the new revision at once, each price leaf holds it to
the first request of its next campaign (section 4 there), and no campaign of
it runs.

The wire is the lanes' wire: DDS domain 260 and InfoRepo port 12360 by
default. Exit 0 requires a campaign runner that ended 0 and a row `at-oracle`.
Exit 1 denotes a failed campaign runner, failed collection or another row
verdict; exit 2 denotes a usage error, a refused instance or profile, or a
busy host, with no row. The row's arithmetic verdict and `run_rc` remain
separate evidence.

### The placements

Only the LEAVES are placed: a leaf is a topology node with no children, and
the root and every mid are master services the script starts itself.
`--placement rlocal` (route-local) spawns every leaf through the deployment
route on the conductor's own host -- the same route, start, gating and
harvest as the two below, with no ssh at all; `--placement remote` puts every
leaf on the ssh host of the base profile; `--placement split` alternates the
leaves between that host and the conductor's, ssh host first, in ascending
service id order, so both hosts price every round. `--profile FILE` names the
BASE deploy profile (`pf.deploy_profile.v1`,
`docs/design/deployment_supervisor.md` section 11.1): the conductor's host and
one ssh host, each with its `address`, the ssh host with `ssh`, `layoutRoot`,
`runRoot` and `envScript`. It is required at `rlocal`, `remote` and `split`
(the addresses come from it) and refused at `local`; a file that is not such a
profile is refused by name, with no row.

For each run the workdir gets `profile.json` -- the base's hosts,
`conductorHost` and `onChannelLoss`, `defaultHost` and `infoRepo` on the
conductor's host, and one binding key `<leaf>/priceSubproblem` per leaf, every
one saying `"spawn": true` so the deployment owns each leaf the document names
-- and `placements.txt`, the leaf, id and host of each. No master binding ever
enters it: a mid's master half would be refused by the route, but its
subproblem half would be spawned without complaint, so a derived placement on
a node with children is refused by name, with no row. The script then stages
the run as `run_document.sh` does (app, reg, ovr, one RMP directory per master
-- `rmp` for the root, then `rmp2`, `rmp3` ... for the mids by level and id,
each a copy of `rmp` with its id written in -- and the `sub1` template, each
with its binary) and starts the InfoRepo bound to the conductor host's
address, the Register, the OverallProblem service, the root master and every
mid master at the document's own ids, every process given `lib.sh`'s address
form (`pf_lib_address_args`); their streams are `rmp*.out` and `rmp*.err` in
the run directory, as at `local`. A conductor of its own, on a short socket
directory under `/tmp` with its run root beside the socket, imports the
variant (the app id is the import's answer), keeps `pf deploy plan` as
`plan.json`, refuses a plan whose spawns are not exactly the leaves of
`placements.txt`, and runs `pf deploy start`: one spawn per leaf, instance
`svc<id>`, each staged from `sub1` -- on the ssh host from `<layoutRoot>/sub1`
-- with its id file rewritten to the id. The registrations are gated from the
Register's log (the deployment owns no Register), `pf_App` submits as at
`local`, `pf deploy stop` drains the children, and at `remote` and `split` the
ssh host's run directory `<runRoot>/deploy-<id>` is removed by its path once
that host's census reads empty. The ssh host's census is taken before and
after each `remote` and `split` run (`remote_census_*.txt`): busy before is a
busy host (exit 2), busy after reads the row `miss:host-not-quiet-after`.

The harvest reads no file across the wire: the conductor's deployment
directory already holds each child's merged stream as `svc<id>.log`, which the
script splits into the pair `collect.py` reads -- `svc<id>.out`, the lines
carrying the reply mark, and `svc<id>.err`, the pricing-diagnostic lines
(`subproblem_service_id=`), each in stream order -- and counts in
`harvest.txt`. A child whose two counts differ, or whose log is missing or
empty, leaves its reply cells of the trajectory `-`; every field of the row
reads the root master's local streams and the envelope.

## `collect.py` -- reading the runs

`collect.py parse` reads one run directory -- the master's `rmp*.err` (its
pricing diagnostics and its objective record of every round) and `rmp*.out`,
every child's `.err` and `.out`, `app/results.json` and `app_exit_code` -- in
the grammar of `docs/design/speculative_farming.md` and, for the master's
objective record, of the paragraph below, the marks through
`tests/e2e/marks.sh`'s variables, and writes one row:

| field | what it holds |
|---|---|
| `instance`, `family`, `params_hash` | the manifest row; the first 12 hex of the parameters' sha256 |
| `columns`, `policy`, `rate`, `engine`, `placement`, `label` | the variant |
| `exit`, `verdict` | the application's exit; `at-oracle`, or the miss |
| `objective`, `oracle` | the envelope's objective and the manifest's oracle |
| `wall_s` | the whole run, deployment and teardown included |
| `rounds_span_s` | the root's first publish to its last pricing stamp, from `monotonic_us` |
| `rounds`, `productive_rounds` | the root's pricing rounds; those whose price vectors moved |
| `mid_rounds` | the mids' inner rounds, summed (f2) |
| `farm_stamps` and the six counters | the farm stamps and their summed counts |
| `certifying_solves`, `riders_sent` | claims settled by a proof (`certified_inline` and `certified_at_terminal` events); certify riders published |
| `settlement` | the root's `event=terminal_settle` stamp, verbatim |
| `start_utc`, `end_utc`, `run_rc`, `quiet_after` | the run's clock, the runner's exit, the host after it |
| `master_rounds` | the distinct rounds among the root master's objective records |
| `master_objective` | the last of those records' objective, verbatim; `-` when the stream carries none |

The verdict is `at-oracle` when the envelope is optimal and
`|objective - oracle| <= max(1e-4 * |oracle|, 1e-6)`. The trajectory file holds,
per round of the root, the publish time from the first publish, the blocks
published, each block's k = 1 pricing objective (the child's reply, keyed to
the round by its iteration), the farm exchanges and riders of the round, and
the master's objective record of the round with its phase1 field
(`master_objective` and `master_phase1`, `-` where none).

The master's objective record is one line the product writes on the master's
stderr at the shipped setting, once per counted pricing round, right after the
round's master solve:
`phase=master; round=<r>; objective=<v>; monotonic_us=<t>`, with `<v>` the
restricted master's objective at full round-trip precision. It is the value of
the answer assembled so far, round by round; an intermediate value is not the
proven answer. On a campaign whose search ends at the root node, the
last record's value meets the envelope objective. The record carries a
`phase1=` flag only where the algorithm states its phase, and DIP does not
expose it, so `master_phase1` reads `-` and a round of DIP's phase one shows
that phase's master objective. Only the root's records are read here; a mid
writes its own into its own stream.

`collect.py aggregate` groups rows by instance and variant and prints the
median and spread (max - min) of the wall and the rounds, a `RATE` line for
each outcome tuple of a group whose repetitions differ, and the tables of wall
and rounds against K, of the placements against local, and of the policies.
The farm's perturbations and the certification draws are seeded from the
document, so repetitions on a CPU engine agree on their whole outcome tuple: a
CPU group that does not is printed as `FINDING determinism`.
