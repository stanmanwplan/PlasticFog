# A nested problem, created and run

This page takes one problem with three levels — a [root](../glossary.md#root),
sixteen coordinators ([mids](../glossary.md#mid)) and sixty-four
[leaves](../glossary.md#leaf) — from its files to its proved answer on one
host, and reads the proof in the records the services write. It ends with what
changes when the same tree runs across two hosts.

The problem is an instance the test suite keeps, so nothing has to be written
to follow the page. The command was run as it stands on a clean installation;
every record and number quoted below is that run's.

## The problem

A distribution grid for one day of 96 quarter-hour slots: 256 devices — 76
batteries, 90 vehicle chargers, and 90 flexible loads — under 16 transformers,
which hang from 4 feeders, 2 substations, and the system. The system buys
energy at each slot's price and pays a charge on its peak, and every level of
the grid has a capacity it must keep. It is a linear program: each flexible
load is modeled by the convex hull of its start times.

The tree of services follows the grid at two of its levels:

- the **root** is the system. Its own rows are the system's balance and
  capacity and the capacities of the substations and feeders, which have no
  service of their own;
- each of the 16 **mids** is a transformer. It is a child of the root and the
  master of its own four leaves;
- each of the 64 **leaves** holds 4 devices of one transformer.

Every boundary is price-directed: a parent prices, a child answers with a
column. That makes 81 nodes, each a [service](../glossary.md#service), beside
the [Register](../glossary.md#the-register) and the OverallProblem service every [constellation](../glossary.md#constellation) has.

## The files

Everything that defines the problem is in one directory of the source tree,
`tests/fixtures/lfl/f5_n256_t96_s20262201_wide_root_k4_lean/`:

| file | what it is |
|---|---|
| `Pf_f5_n256_t96_s20262201_wide_root_k4_lean.problem.json` | the [problem definition](../glossary.md#problem-definition): the nodes, the boundaries between them, which model and which data each node gets, and the limits of a run |
| `Pf_f5_n256_t96_s20262201_wide_root_k4_lean.zpl` | the root's model, 68 lines of Zimpl |
| `M_1048.zpl` ... `M_1198.zpl` | the sixteen mids' models, one each, 72 lines |
| `L_1048.zpl` ... `L_1198.zpl` | the leaves' models: one template for the four leaves of each mid, 31 lines |
| `Sub_01.zpl` | the rows of the root's model that belong to each mid: the template of a mid as the root's child |
| the `.data` files | the devices, capacities, and prices each model reads: 320 data resources |

The definition's `topology` has three parts. `rootNodeId` names the root.
`nodes` gives each node its role, its service, and its model; these are the
root, one mid, and one leaf, shortened:

```json
"root": {
  "level": 0, "role": "master",
  "services": { "priceMaster": { "modelRef": "rmp_master",
      "placement": { "explicit": { "serviceIds": [1038] } },
      "solver": { "engine": "dip", "kind": "cpu" } } } },

"mid_1048": {
  "level": 1, "role": "mid",
  "services": {
    "priceMaster":     { "modelRef": "mid_master_1048",
      "placement": { "explicit": { "serviceIds": [1048] } },
      "solver": { "engine": "dip", "kind": "cpu" } },
    "priceSubproblem": { "modelRef": "subproblem_model",
      "placement": { "explicit": { "serviceIds": [1048] } },
      "solver": { "engine": "highs", "kind": "cpu" } } } },

"leaf_10008": {
  "level": 2, "role": "subproblem",
  "services": { "priceSubproblem": { "modelRef": "template_1058",
      "placement": { "explicit": { "serviceIds": [10008] } },
      "solver": { "engine": "highs", "kind": "cpu" } } } }
```

A mid has two services at one [service id](../glossary.md#service-id) because it is two things at once: a
subproblem to the root and a master to its leaves. `boundaries` then joins
each child to its parent, 80 entries of this form:

```json
"root_to_mid_1048": {
  "parentNodeId": "root", "childNodeId": "mid_1048",
  "paradigm": "price_directed", "binding": "dantzig_wolfe" }
```

Nesting is no more than that: a node that is the child on one boundary and the
parent on others. The [Problem definitions](problem-definitions.md) page has
every field.

## The run

The document runner starts the services the definition names, submits the
definition to them, waits for the answer, and checks it against the value given
with `--expect`. Here it runs on a wire of its own, Data Distribution Service
(DDS) domain 440 with the repository on port 12540, so that it disturbs no
other constellation on the host:

```bash
cd ~/dev/repos/resolvium_foundational_framework && F=tests/fixtures/lfl/f5_n256_t96_s20262201_wide_root_k4_lean && tests/e2e/run_document.sh --problem $F/Pf_f5_n256_t96_s20262201_wide_root_k4_lean.problem.json --source-root $F --install-as Pf.zpl=Pf_f5_n256_t96_s20262201_wide_root_k4_lean.zpl --expect 310.88128624947217 --domain 440 --inforepo-port 12540 --timeout 900 --keep
```

`--install-as` gives the root's model the name the definition calls it by.
`--keep` keeps the run's directory; without it a run that passes is removed. A
kept run of this tree takes about 7.1 GB, nearly all of it the copy of its
binary that each service and the application run from; the records and the
documents are about 29 MB.

After the repository and the Register, the runner started the OverallProblem
service, the 17 masters, and the 64 leaves in batches of eight, and had all 82
registered 17.3 s after the first was launched. The application's submission
was answered and the application had exited 70 s after it started. The run
ends:

```
ASSERT PASS  (document) -- 11 check(s)
objective=310.88128624947217
oracle=310.88128624947217 agree=yes
bound=310.88128624947217
RESULT: PASS (document f5_n256_t96_s20262201_wide_root_k4_lean/Pf_f5_n256_t96_s20262201_wide_root_k4_lean.problem.json, 70s)
```

Run one constellation at a time on a host.

## The topology file

Beside its [results document](../glossary.md#results-document) a run writes the tree as the services ran it,
`results.json.topology.json`. It has the 81 nodes of the definition, each with
its role, the method above and below it, its engines and the service it was
placed on. The same three nodes, from the run:

```json
{
  "leaf_10008": {
    "enginesByRole": {
      "priceSubproblem": {
        "engine": "highs",
        "kind": "cpu",
        "options": {}
      }
    },
    "modelRefs": [
      "template_1058"
    ],
    "placementServiceIds": [
      10008
    ],
    "role": "subproblem",
    "runState": "unknown",
    "upParadigm": "price_directed"
  },
  "mid_1048": {
    "downParadigm": "price_directed",
    "enginesByRole": {
      "priceMaster": {
        "engine": "dip",
        "kind": "cpu",
        "options": {}
      },
      "priceSubproblem": {
        "engine": "highs",
        "kind": "cpu",
        "options": {}
      }
    },
    "modelRefs": [
      "mid_master_1048",
      "subproblem_model"
    ],
    "placementServiceIds": [
      1048
    ],
    "role": "mid",
    "runState": "unknown",
    "upParadigm": "price_directed"
  },
  "root": {
    "downParadigm": "price_directed",
    "enginesByRole": {
      "priceMaster": {
        "engine": "dip",
        "kind": "cpu",
        "options": {}
      }
    },
    "modelRefs": [
      "rmp_master"
    ],
    "placementServiceIds": [
      1038
    ],
    "role": "master",
    "runState": "idle"
  }
}
```

## The proof, in the root's records

The root proved its answer in one [round](../glossary.md#round), by [the
oracle](../glossary.md#the-oracle): it gathered its children's models, solved
them together, had each child confirm its part, and priced every child once,
exactly. Each step is a [record](../glossary.md#record) on the root's stream,
`rmp.out` in the run's directory. The lines below are shortened to the fields
that matter here; `...` marks what is left out.

**The models gathered.** Each mid shipped the model of its whole subtree ([the
gathered model](../glossary.md#the-gathered-model)): sixteen records, of which
the first is

```
PF_SUBTREE_MODEL event=gathered service=1038 block=0 child=1048 ... rows=1545 cols=3012 nnz=7000 bytes=273225 ... round_trip_ms=10.9529 ...
```

**The models solved as one.** The root set its own rows over the sixteen
models its mids shipped, which together are its [gathered
model](../glossary.md#the-gathered-model), and solved the result with CLP, the
exact engine the product chooses for a model of this size. All sixteen parts
of the optimum were valid columns, were entered as the first column of their
blocks, and were confirmed by their mids: each mid checked its own rows and
asked each of its four leaves to check its part against the model the leaf
prices with (`asked=4` in the reply below;
[confirmation](../glossary.md#confirmation)):

```
PF_SUBTREE_MODEL event=fused service=1038 campaign=root rows=18708 cols=36478 ... nnz=90782 gathered_blocks=16 copy_blocks=0 ...
PF_ORACLE_STEP event=seed service=1038 campaign=root lp_rows=18708 lp_cols=36478 ... solve_ms=2194.6021350000001 ... status=optimal fused_obj=310.88128624947217 slices=16 validated=16 rejected=0 ... seeded=16 ... confirm_sent=16 confirmed=16 declined=0 ... engine=clp engine_chosen=auto_exact_clp ...
PF_ORACLE_CONFIRM event=reply service=1038 campaign=root block=0 child=1048 verdict=confirmed token=confirmed;resid=0;depth=1;asked=4 ...
```

**One exact exchange.** The root then priced every mid once at the optimum's
own prices. All sixteen answered exactly, no answer improved on the column the
mid already had, and the bound those answers give met the master's value: the
two differ by 9.6e-11 (3.1e-13 of the value), far inside the search's stop,
which the results document's diagnostics state as an absolute 1e-6 with no
relative part, and inside the rules' stop tolerance, `pf.contract.stop_tol`
times the larger of 1 and the value ([The stop
tolerance](reading-an-answer.md#the-stop-tolerance)).

```
PF_ORACLE_STEP event=dual_step service=1038 campaign=root round=1 ... blocks=16 answered=16 exact_blocks=16 rc_min=-1.4210854715202004e-13 rc_max=1.4210854715202004e-13 ... master_obj=310.88128624937633 ... l_ustar=310.88128624947217 gap=-9.5838004199322313e-11 gap_rel=-3.0827846010147091e-13 ... node_lb_after=310.88128624947217 ...
PF_ORACLE_STEP event=campaign role=root service=1038 campaign=root ... status=optimal ... seeded=16 ... pricing_rounds=1 price_calls=1 requests=16 admitted_beyond_seed=0 ... final_obj=310.88128624947217 ...
```

`l_ustar` is the bound from the children's own solves, and `master_obj` the
value of the master over the entered columns; `gap` is the second less the
first, and `gap_rel` the same as a share of the value. The root solved its
copies of the children's models ([the gathered
model](../glossary.md#the-gathered-model)), and it also checked each copy
against its child's own answer at those prices:

```
PF_MODEL_PROBE event=campaign role=root service=1038 campaign=root ... compared=16 mismatches=0 unformed=0 ...
```

## The answer

The results document, `app/results.json` in the run's directory, carries [the
words](../glossary.md#the-words), the value, the bound, and the gap:

```
"bestBound": 310.88128624947217,
"gap": 0.0,
"objectiveValue": 310.88128624947217,
"rounds": 1,
"status": "optimal",
"proofStatus": "proven",
```

`optimal` and `proven`: the value is the optimum and was proved so, by a bound
formed from the children's own exact answers. The bound equals the value, so
the gap is 0. The run took 1 round.

One thing this instance is not: a model for authoring. It comes from the
performance suite, and the runner's comparison with a [single assembled model](../glossary.md#single-assembled-model),
`--agree`, is not available for it: the release's assembler refuses this
family of trees (`monolith.unsupported_shape`, at the first mid, whose model
bounds a variable that the root's model declares without an upper bound). What
stands in for that comparison is the value the suite holds for the instance,
the optimum of its generator's one-file model of the whole problem,
310.88128624947228 (`tests/fixtures/lfl/MANIFEST.tsv`); it and the run's value
agree to thirteen digits. The radio station example of [Installation and
startup](../getting-started/installation.md#startup-the-first-run) is accepted
by both gates and is compared that way, and so are the definitions of [Problem
definitions, four ways](four-ways.md).

## The same tree on two hosts

Nothing in the problem definition changes. A host map says where each service
runs — `host` lines that give each host's address and `place` lines that put a
service, by its id or its name, on a host — and the [configuration key](../glossary.md#configuration-key)
`pf.hosting.host_map` names the file. The test harness, which starts the
services itself, takes a second file that says how to run a command on the
other host and where the build is there. The source tree has an example of
each, with placeholder addresses, in `tests/e2e/examples/two_hosts/`
(`host_map.place`, `host_map.reach`, and the ssh wrapper `ssh_to_host.sh`), and
a [deployment profile](../glossary.md#deployment-profile) for the [workbench](../glossary.md#workbench) (`remote_profile.json`). The suite's
[lane](../glossary.md#lane) `pf_e2e_lfl_two_host_k4` runs this same tree that way and holds it to the
same value in one round; it is skipped on a host that is given no map. The
[Reference answers](../quality/tests/lanes.md#reference-answers) of the lanes
have both measurements, cells `k4one` and `k4two`.
