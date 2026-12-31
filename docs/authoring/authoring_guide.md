# Authoring a PlasticFog problem definition: a first-time author's guide

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

This is the **first page to read** if you have an optimization problem and you
want PlasticFog to solve it decomposed. It says what you are writing, the three
ways to get it written, the two gates it has to pass, what each gate proves, and
what it does not, and what this build will and will not run.

**Nothing here is an estimate.** Every claim is drawn from a design memo in
`docs/design/`, from the [prompt pack](https://stanmanwplan.github.io/PlasticFog/glossary/#prompt-pack)'s own text, or from a test registered in the
tree, and the "Sources" footer at the bottom of the page names each one. Where a limit is a limit, it says so and names the fixture that pins
it.

---

## 1. WHAT YOU ARE WRITING

A **problem definition** is one JSON document, `pf.problem_definition.v1`. It
carries four things:

| Part | What it holds |
|---|---|
| `problem` | the identity: id, version, revision, a description, and metadata (put your hand-derived oracle here) |
| `resources` | the **models** -- one Zimpl program per role -- and the **data** they read |
| `topology` | the **nodes**, their **services**, and **solver engines**, and the **boundaries** between them |
| `execution` | iteration limits, tolerances, and what results come back |

Two words are used precisely in this repository and it is worth fixing them
before anything else:

* a **problem definition** is the document you author -- the whole artifact;
* a **schema** is `pf_problem_input.schema.json`, the machine-readable grammar
  the document has to satisfy. You do not edit the schema; you satisfy it.

**A definition is not a model file with a wrapper around it.** The topology is
the part that carries the decomposition, and the decomposition is the part a
reader cannot recover by reading your Zimpl. Which index separates the blocks,
which rows stay at the master, who decides each symbol that crosses -- those are
design decisions, and the document is written *in terms of* them rather than
*about* them. Say which one you chose, in `problem.metadata` and in the response
envelope's `assumptions[]` if you are using a model.

---

## 2. THE THREE ROUTES

You do not have to write the JSON by hand, and most people should not.

### Route A -- paste the pack into a chat model

`promptpack/` assembles into a single text bundle, one per input mode. Build it
from the repository root and paste it in front of your request:

    build/pf promptpack build --mode natural_language --out /tmp/pack.txt
    # or, with no C++ build at all:
    bash tests/promptpack/build_pack.sh --mode natural_language --out /tmp/pack.txt

The two paths are **byte-identical** and the conformance [lane](https://stanmanwplan.github.io/PlasticFog/glossary/#lane) asserts it, so the
script is not a lesser copy. Pick the mode that matches what you are holding:

| Mode | You are holding |
|---|---|
| `natural_language` | prose. A description of the business problem, no formulation |
| `mathematical_form` | a written formulation: sets, parameters, variables, objective, constraints |
| `foreign_aml` | a model in another algebraic modeling language (AMPL, GAMS, ...) |
| `legacy_zimpl` | a flat Zimpl model you already run under one solver |
| `patch` | a change to a definition that is already submitted |

The model answers with **one JSON object** -- a response envelope, never prose
around it -- and the document is inside it at `payload.document`.

### Route B -- point a coding agent at the skill

If you work in an agent (Claude Code, or any other), read
[`agent_skill.md`](agent_skill.md) and point the agent at that file. It tells the
agent to build the pack, draft the envelope, run the two gates itself, repair
against the report at most three times, and then stop and show you what it got.
**It is opt-in by path.** Nothing in this repository makes an agent read it, and
there is no root instruction file that would.

### Route C -- by hand, from the corpus

`promptpack/examples/` holds **ten worked triples** -- a request, a response
envelope, and the document -- one per shape and mode. Every one is validated by
`pf_PromptPack_Conformance` on every `ctest` run, so a golden that stopped being
correct would turn the suite red. Copy the golden whose shape matches yours and
change the story. [`docs/design/corpus.md`](../design/corpus.md) is the table of
what each one is.

Whichever route you take, **the gates are the same** and they are the subject of
the next section.

---

## 3. THE TWO-GATE LOOP

    write
      -> pf spec validate                  (the CODEC gate)
      -> repair
      -> pf spec validate --deep           (the DEEP gate)
      -> repair
      -> tests/e2e/run_document.sh --agree (the AGREEMENT protocol)
      -> submit

The order is not advice. **The [codec](https://stanmanwplan.github.io/PlasticFog/glossary/#codec) runs first**, and a document it refuses
never reaches the reviewer -- so a schema code and a `zimpl.compile_failed` code
never arrive in the same report. Repair the codec refusal and run again to find
out what the compiler has to say.

### Gate 1 -- the codec: `pf spec validate --file <doc> --source-root <dir>`

**What it proves.** The document satisfies the schema; the topology is one
connected rooted tree with consistent levels and roles; every coupling
declaration is owned by a node on its own boundary; the placements and the run
spec are internally consistent; every engine is legal for the role it sits at;
the constraint markers in each model are paired, unnested, and in order.

**What it does not prove.** That any model compiles. The codec never runs Zimpl.

### Gate 2 -- the reviewer: add `--deep`

`--deep` stages **every compile unit the runtime would build** and compiles each
one in process, then reads the compiled artifacts and checks the authoring
conventions the compiler cannot see.

**What it proves.** Every unit compiles; no row carries two children's ids; no
unit's objective leaves a sibling's columns alive; master rows are inside the
markers and block rows outside; the [block generator](https://stanmanwplan.github.io/PlasticFog/glossary/#block-generator) accepts the master's
compiled model; every coupling symbol on a resource boundary is a real column on
its own side; a resource child's recourse is continuous.

**What it does not prove -- and this is the sentence to remember: `--deep` is
COMPILE-AND-STAGE, NOT SOLVE.** It never solves anything, it never contacts a
registry, and it says nothing about whether your arithmetic is the arithmetic
you meant. An `rc=0` from `--deep` is a statement about text and structure.

`--deep` requires `--dry-run` when you drive `pf_App` directly:

    build/pf_App --problem <doc> --source-root <dir> --dry-run --deep

### Gate 3 -- the agreement protocol: `run_document.sh --agree`

    tests/e2e/run_document.sh --problem <doc> --source-root <dir> \
        --expect <your hand oracle> --agree

It runs the document end to end on a private [constellation](https://stanmanwplan.github.io/PlasticFog/glossary/#constellation) derived from the
document's own [service ids](https://stanmanwplan.github.io/PlasticFog/glossary/#service-id), then assembles **the same problem as ONE Zimpl
model**, solves that with a command-line solver, and prints

    objective=<what the decomposed run reported>
    oracle=<your hand oracle> agree=<yes|no>
    monolith=<what one solver got from the whole problem> solver=<name> agree=<yes|no>

**What it proves.** That the decomposition solved *the problem you wrote*. A
decomposition that agrees with itself proves nothing; a decomposition that agrees
with a separately solved monolith proves it decomposed the right problem.

**What it does not prove.** That the problem you wrote is the problem you meant.
That is what the [hand oracle](https://stanmanwplan.github.io/PlasticFog/glossary/#hand-oracle) is for, which is why you should still enumerate by
hand where the instance is small enough and put the enumeration in
`problem.metadata`. The protocol compares *against* your oracle rather than
replacing it.

**An `agree=no` means one of exactly two things**, and which side matches your
oracle is what tells them apart. The lane prints the diagnosis itself when you
pass `--expect`:

| monolith vs oracle | run vs oracle | What you have found |
|---|---|---|
| agrees | disagrees | a **runtime limit** -- your document is right and this build did not solve it |
| disagrees | disagrees | suspect the **assembler** first, then your **document** |

You can get the assembled model on its own:

    build/pf_App --problem <doc> --source-root <dir> --dry-run --deep \
        --monolith /tmp/monolith.zpl

A shape the assembler cannot express is **refused** with
`monolith.unsupported_shape`, never approximated -- so a file you get back is one
you can trust.

### Updating a running constellation (`pf_App --update`)

A change reaches a running deployment in one of two ways: an update, sent with
`pf_App --update <update.json> --against <topology.json>`, or the whole
definition submitted again at a higher revision. The `pf` command and the [conductor](https://stanmanwplan.github.io/PlasticFog/glossary/#conductor) have no update verb. Any client that holds the snapshot a
submission wrote (`<out>.topology.json`) can send an update, not only the
application that submitted the problem. A change of a model or of data names
one model's text or one data resource, whole (for example
`/resources/data/<id>/source/file`), never one value inside a data file: a
change of one number replaces the file, or the inline text, that holds it.

Dry-run an update first; it needs no constellation:

    build/pf_App --update <update.json> --against <topology.json> \
        --source-root <dir> --dry-run [--deep]

It applies the patch, runs the codec's and the staging's rules (and the deep
review with `--deep`), and prints the modules the live update would republish;
0, or 4 with the codes, and nothing is published or written. The live update
runs the same rules before it touches the Data Distribution Service (DDS). **Success means delivery**: exit 0
only when the OverallProblem service the snapshot names acknowledged and
answered the update (`update.distributed`), and only then is the new snapshot
written; 6 means it was not delivered (`transport.no_match`,
`transport.acknowledgment_failed`, `transport.timeout`), 9 that the service
refused it -- in both cases nothing was written. An update republishes and
does not solve: to RUN the updated definition, submit the `.problem.json` the
update wrote beside its snapshot. `start` after a selective update is not a
supported substitute for that full resubmission, and `pf_App
--command start --against <the update's snapshot>` is refused (exit 4,
`command.start_after_update`) before anything is sent; a `start`
against the [campaign](https://stanmanwplan.github.io/PlasticFog/glossary/#campaign)'s OWN snapshot after such an update is refused at the root
too -- the root's stream carries `command.start_after_update` and the root returns
to idle (the command exits 0: `start` has no acknowledgment, its publish is what
the exit confirms). That refusal is asked of a root that still holds the
campaign's module: an update that republished the root itself (a root-only
`execution` change) leaves the root holding the update's module, and
`start` of that module is refused too (`command.start_after_update`
on the root's stream; the root stays ready, nothing is solved): after ANY
update, submit. A leaf that is answering
a campaign when your update reaches it finishes that campaign with the module it
was priced against and takes the update at its next campaign (or discards it
when your resubmission supersedes it).

The contract, in one place: under `interrupt: auto` or `always` a change of a
model or data first halts the masters the update reaches; under `interrupt:
never` nothing is halted, a master takes the update between two of its rounds,
inside the campaign it is serving, and a leaf takes it at its next campaign, so
that a leaf answers every request of a campaign from the model that campaign
began with; a [mid](https://stanmanwplan.github.io/PlasticFog/glossary/#mid) never prices under two tokens.

**An update that changes only `execution`** reaches the nodes
that read what it changes, and no others: `maxIterations` and
`timeLimitSeconds` republish the ROOT, `innerSolvePolicy` and
`innerIterationBound` every MID, `results.waitSeconds` every master,
`results.returnScopes` the masters it names; each is printed
`reason=execution_changed`. A change no node reads -- `convergenceTolerance`, or
the results keys only your application reads (`return`, `output`,
`variableFilter`, `interimProgress`) -- names nothing, and the update is refused
(exit 4) with a line per key: `execution.convergenceTolerance changed and is read
by no node, so it is not applied.` When the change takes effect: the root's caps
are read where its solve starts, so a running campaign keeps the caps it began
with and the new ones apply when you submit the definition the update wrote; a
mid's policy is applied from the parent's next request after the mid adopts the
module, and you may apply it while a campaign runs: a mid that adopts an
update's module inside a campaign keeps serving that campaign -- its clock, its
window, and its price numbering are the campaign's, its children finish the
campaign on the modules they hold and take the update's at their own boundary
-- so the campaign ends as it would have and the next submission runs clean.
A window change never bounds the wait a node is in: a root
adopts the module after its campaign and keeps that campaign's clock,
so the new window bounds the next solve it runs, and a mid that adopts the
module inside a campaign keeps that campaign's window until the next campaign. Every master an update republishes carries the window the
campaign ran on: the snapshot records the submission's window and
where it came from, so a `--wait` override is stamped again, and a window taken
from the definition is the updated definition's `execution.results.waitSeconds`
(an update that changes it applies it). Over a snapshot that records no window,
the update stamps the definition's window and says so.
An update that CHANGES `execution.results.waitSeconds` applies
it whatever the snapshot says -- over a `--wait` campaign too -- and the new
snapshot records the window as the definition's; an update that leaves it
unchanged keeps the `--wait` the campaign ran on. (A window changed to exactly
the `--wait` the campaign ran on changes no stamp, and so is refused exit 4,
saying `execution.results.waitSeconds is already <n> for this campaign (the
--wait it ran on), so nothing is redistributed.`) An update that names modules
for one change and also changes `execution` keys says, when no execution stamp
of any master moved, once for each changed key no node reads, `<key> changed
and is read by no node, so it is not applied.` after its own lines -- or, for
a window set to the very `--wait` the campaign ran on, `execution.results.waitSeconds
is already <n> for this campaign (the --wait it ran on), so it is not applied.`;
exit 0. An update that changes
a key that IS read together with one that is not names nothing for the second
(there is no per-key rule).

**An update that changes only limits** reaches the masters that wait
by them, and no others: a child's `replyTimeoutSeconds` republishes its PARENT,
a master's `readinessSeconds` and a mid's `innerIterationBound` that master,
each printed `reason=limits_changed`; the binding that carries the limit is not
republished -- a limit is stamped on the master that waits, never on the
node's own compile unit, so it compiles what it compiled. A template limit
(`resources.models.<id>.limits`) reaches the parent of every binding that
inherits it. An update that restates what is already declared changes no stamp,
names no module, and is refused (exit 4), as an execution change no node reads
is. A wait that is running keeps the bound it began with; the master's next
wait reads the new one.

---

## 4. THE CODES, AND WHERE THE REPAIR PROTOCOL MAPS THEM

Every refusal names a **stable code** and the **exact JSON Pointer** it fired at:

    error [run_spec.count_required] /runSpec/count: Run mode 'counted' requires 'count'.
           ^ code                    ^ pointer      ^ message

Match on the code. Edit at the pointer. **Never key a repair on the message's
wording** -- it is human text and may be reworded between builds.

A [deep-gate](https://stanmanwplan.github.io/PlasticFog/glossary/#deep-gate) compile failure carries one more field, and you match on it too:

    error [zimpl.compile_failed] /resources/models/press_line/source: subprob 10058 10058.zpl: *** Error 800: ... cause=syntax
                                                                                                                ^ cause

The `cause=` token is one of `syntax`, `data_unresolved`, `include_unresolved`,
or `other`, and **the cause is the repair**. An unresolved include and an
unresolved data file are the same diagnostic shape -- a master resolves its
includes out of the data files of its own compile request -- so the token is the
only thing that tells them apart.

[`codes.md`](codes.md) in this directory lists every code with its pointer form
and a one-line repair. `promptpack/repair/validation_repair_protocol.md` is the
longer treatment and is what a model repairs against; it groups the codes into
families and explains the two that are silent.

**Two of the deep gate's checks catch defects that would be SILENT.** A run that
breaks `zimpl.objective_leaks_sibling_columns`
completes, reports `optimal`, and gives the wrong number; `zimpl.row_spans_two_children` is refused at run time as well, by the master's setup (exit 9, the same code).
Do not treat them as cosmetic.

---

## 5. UNSUPPORTED VERSUS UNPROVEN

These are different words for different facts and the report tells them apart
without your having to read the prose.

### UNSUPPORTED -- refused, and the codec names it

Three **shapes** are valid JSON and are refused, because this build has no code
path for them:

| Shape | Code |
|---|---|
| a resource boundary **above** anything, or **below** another resource boundary | refused at the graph builder; the arrangement is not projectable |
| one node mastering some children price-directed and others resource-directed | `topology.mixed_downward_paradigms` |
| a **non-zero recourse cost** under a price parent -- the mixed shape's inner recourse must be pure feasibility | `boundary.recourse_cost_not_supported` |

Two **bindings** are in the vocabulary and are refused at submit: `lagrangian`
and `primal_subgradient`. They are also the one reachable case of
`monolith.unsupported_shape`, because the assembler has no assembly rule for
them.

A refusal is an `error`, it changes the exit status, and there is nothing to
suppress.

### UNPROVEN -- an advisory, and it changes nothing

`coverage.unproven_shape` says your definition is **valid and executable**, and
that one dimension of it -- a depth, a shape, an engine at a role and level, or a
placement form -- has never been RUN end to end by any lane. Nothing in this
repository can tell you it works.

```
advisory [coverage.unproven_shape] /topology/nodes/cell_c1/services/priceSubproblem/solver/engine: engine highs@priceSubproblem@2 is EXECUTABLE and UNPROVEN: no lane ... has run this engine at this role and this level. Proven at this role and level: symphony. This is INFORMATIONAL and changes no exit status ...
```

Tell it from an error by two machine-readable fields and not by reading it: the
line begins `advisory`, never `error`,
and the code family is `coverage.`. It
never appears without `--deep`, it never changes the exit status, and
`pf spec import` and `pf run` never read it.

**Do NOT repair an advisory by editing the document toward a proven row.**
Picking a different engine to silence it would change what you asked for in order
to quiet a message that explicitly says nothing is wrong. If you want the noise
gone for one run, `--no-advisories` suppresses `coverage.*` items and only those.

**It shrinks by itself.** A clean end-to-end run through `run_document.sh` prints
the coverage row your document proved and how to add it:

    INFO  coverage: this run PROVED the combination below.
    coverage_row	2	price_directed:dantzig_wolfe	dip@priceMaster@0,symphony@priceSubproblem@1	explicit	run_document.sh:...

`--record-coverage` appends it to `tests/e2e/coverage.tsv`, and a proven row
removes the advisory for everyone.

---

## 6. THE SHAPE MENU, AND THE KNOWN LIMITS

**Five shapes execute. Four are on this menu,** and every one of the four is proved by a document run end to end
through `tests/e2e/run_document.sh`:

| Shape | Nodes | Paradigm and binding | Proved by |
|---|---|---|---|
| flat price | root + leaves | `price_directed` / `dantzig_wolfe` | `pf002`, `pfi001` |
| nested price | root + mid + leaves | `price_directed` / `dantzig_wolfe` at both levels | `pf003m` |
| flat resource | root + leaves | `resource_directed` / `benders` | `pf004b`, the `foreign_aml` golden |
| mixed | price root + mid + resource leaves | price above, `benders` below, PURE-FEASIBILITY recourse | `pf005x` |

The fifth, nested resource (a resource-directed root over a resource-directed mid over leaves), runs only under the
conditions the site's page Currently implemented decomposition architectures lists, and no example of the pack authors it.

**KNOWN LIMITS. None of these withdraws a shape.** Each is a condition under which a document *of* a listed shape does not
finish, named with the fixture that pins it and the mechanism that causes it, so
that if you meet one you recognize it instead of doubting the shape.

| Known limit | Fixture | Mechanism |
|---|---|---|
| **nested price** | `known_limit_mid_infeasible_mode` | a mid whose inner problem can be INFEASIBLE IN SOME MODE. The mid has no way to report that upward, so it re-prices instead and the campaign does not finish. A nested document whose every advertised mode is deliverable -- `pf003m` -- runs to its oracle |
| **mixed** | `known_limit_mid_inner_resource_infeasible` | the same condition on the resource path: a mid whose INNER RESOURCE CAMPAIGN THE MASTER HALF REFUSES. `pf005x`, whose inner recourse is feasible for every mode, runs to its oracle |

Two fixtures named for limits run to their oracles: `known_limit_dw_four_leaves` (flat price over
FOUR leaves, 19.0) and `known_limit_benders_aggregate_stall` (flat resource over TWO children,
17.0: every child sends its cut and the master's aggregate decides).

A `feasible` answer with a non-zero gap is not proven optimal. The word says no more
than that. It is how
`--agree` earns its keep -- when the monolith reproduces the oracle and the run does not, the lane
prints the diagnosis itself.

### A mid's inner campaign: `innerSolvePolicy`, and the mid's own objective

`execution.innerSolvePolicy` says how far each MID prices before it answers its
parent: `converged` (the default) runs every inner campaign to its end;
`single_iteration` and `bounded_iterations` (with `innerIterationBound` N) cap
it. **The cap starts at the first feasible incumbent**: `single_iteration` is
ONE inner round after the mid first holds a feasible point, `bounded_iterations`
N is N rounds after it. A campaign the cap would end before it holds one is not
ended: the cap is deferred and the campaign runs to its own convergence. A
capped column reaches the parent only when it provably improves the parent's
master, and the parent never files it as exact, so a cap can make a run take
more rounds, never report a wrong bound. A mid whose inner campaign ends with
NO feasible incumbent, for any reason, answers nothing: the run ends `error`
(exit 9) with `mid.no_incumbent` and the inner status in `serviceErrors`
(codes.md). `inner_status=infeasible` there means the mid's own rows admit no
point. One mid can be bounded on its own: `solver.limits.
innerIterationBound` on its master binding makes THAT mid `bounded_iterations`
with that bound, whatever `innerSolvePolicy` says for the others (Limits, below).

**A mid's own objective counts for nothing.** Its inner objective is replaced
by the reduced costs its parent sends, and the `--agree` monolith drops it too,
so a cost you write in a mid's model changes neither the run nor the oracle. Put the
cost where it is priced: in the parent's objective on the interface column, or
in the leaf that owns the column.

### Limits: a reply timeout, a readiness window, a mid's inner bound, and two time limits, per node

Three waits and two solves can be bounded in the definition itself, each
optional, each a positive whole number:

| key | bounds | where it is read | range | default of last resort |
|---|---|---|---|---|
| `replyTimeoutSeconds` | the PARENT's wait for this binding's reply, per pricing round | on a price child's binding; the parent waits by it | 1 to 86400 | the parent's `PF_SUBPROB_REPLY_TIMEOUT_SECONDS` (600) |
| `readinessSeconds` | this MASTER's wait for its children to adopt the campaign's module | on a master binding | 1 to 3600 | its `pf.hosting.ready_timeout_s` (1200) |
| `innerIterationBound` | this MID's inner pricing rounds | on a mid's `priceMaster` binding | at least 1 | the document's `execution.innerSolvePolicy` |
| `engineTimeLimitSeconds` | this LEAF's engine, per pricing solve | on a remote leaf's `priceSubproblem` binding; the leaf's engine stops there | 1 to 86400 | none: no limit |
| `innerTimeLimitSeconds` | this MID's inner campaign (the `TimeLimit` of COIN-OR's Decomposition for Integer Programming framework (DIP)) | on a Dantzig-Wolfe mid's `priceMaster` binding | 1 to 86400 | none: DIP's own default |

Declare them at any of three levels; each key resolves on its own, most
specific first:

```json
"resources": { "models": { "tmpl_l0": {
    "source": { "file": "L0_sub.zpl" },
    "limits": { "replyTimeoutSeconds": 7 } } } },              <- template: every binding naming tmpl_l0
...
"priceSubproblem": { "modelRef": "tmpl_l0", ...,
    "solver": { "engine": "highs",
        "limits": { "replyTimeoutSeconds": 3,                   <- binding: this node
                    "perServiceId": { "20048": { "replyTimeoutSeconds": 2 } } } } }   <- instance
```

`perServiceId.<id>`, else the binding's `solver.limits`, else the binding's
model's `resources.models.<id>.limits`, else the default of last resort. The
deep review prints what each placed service id resolved to, and from where:
`pf_App --dry-run --deep` ends with a `PF_LIMITS_TABLE` and one `PF_LIMITS`
row per node, role, service id, and key, `source=instance|binding|model|
environment|document` and `read_by=<the node whose wait reads it, or none>`.
A document that declares nothing gets the same table at its defaults; nothing
else about it changes.

What the three promise, and what they do not:

- **A declared limit replaces the knob for that wait** (it may be longer or
  shorter than the environment's), and **the campaign's window still bounds
  it**: every wait is min(the limit, the remaining [results window](https://stanmanwplan.github.io/PlasticFog/glossary/#results-window) less its
  margin), exactly as the knob was.
- **The master names it.** A reply wait's `state.reply_deadline` record ends
  `limit_seconds=<n>; limit_source=<...>`, and its `transport.timeout` record
  `limit_source=<...>`; the readiness records (`state.children_ready`) end the
  same; a mid's `PF_MID` line reads `innerSolvePolicy=bounded_iterations ...
  bound=<n> limit_source=<...>`. A master whose document declares no such
  limit prints exactly what it printed before.
- **A mid's own bound makes THAT mid `bounded_iterations`** with that bound,
  whatever `execution.innerSolvePolicy` says; mids without one keep the
  document's policy.
- **An update carries a limit change.** `pf_App --update` republishes exactly
  the masters whose limits changed, reason `limits_changed`; the binding that
  carries the limit is not itself republished (it compiles what it compiled).
  A wait already running keeps its bound; the next wait reads the new one.
- **Refused:** a `perServiceId` naming a service id the binding is not placed
  on (`limits.service_id_not_placed`, exit 4, at `--dry-run` and at submit;
  checked where the document states its ids -- explicit and local
  placements -- and on a query placement's ids once the
  registry has resolved them, at a live submission or update; a dry run's
  placeholder ids are not checked); a value out of range (`schema.minimum`,
  `schema.maximum`); any other key (`schema.unknown_property`).
- **Warned:** a limit in seconds declared at or above the document's
  own `execution.results.waitSeconds` draws the deep review's WARNING
  `limits.exceeds_window` -- the window cuts every wait first, so such a
  limit cannot take effect as written. The exit is unchanged.
- **Not read:** a reply limit on a LOCAL child (priced in its parent's
  process, waited on by nobody) or on a master binding; a readiness limit on a
  subproblem binding; an inner bound on a node that is not a mid; an engine
  limit anywhere but a remote LEAF, price or resource (a mid's sub-half reads
  none; a resource leaf's does); an inner time limit anywhere but a
  Dantzig-Wolfe mid's master (a resource mid's Benders loop reads none). The table shows
  each as `read_by=none`. A reply limit on a RESOURCE child is read:
  the Benders response wait takes it as the price waits take theirs.

**The two time limits.** What they promise:

- **A leaf's engine stops at its `engineTimeLimitSeconds`** -- HiGHS
  `time_limit` (on a MIP solve and on an LP solve), Cbc
  `setMaximumSeconds` on elapsed time, SYMPHONY `time_limit` (on a MIP solve
  and on an LP solve), Clp
  `setMaximumWallSeconds` (on the copy it solves of another engine's
  container) -- on every pricing solve, never on a certification re-solve
  (which must be exact). The limit is the REQUEST's: a further solve an
  engine's wrapper makes inside the request (the probe HiGHS and Cbc run to
  tell an infeasible block from an unbounded one) runs under what the limit
  leaves, and a probe the limit ended decides nothing. A leaf that
  declares none gives its engine none. **What it answers when it stops there:**
  with a feasible incumbent (checked against the block's own rows and bounds),
  that incumbent, never proven: a column that improves enters its parent as a
  truncated column (the parent moves no bound on it), and a claim that nothing
  improves is `best_effort`, so the campaign settles `feasible`, unproven, exit
  10, with the leaf named at the end of the diagnostics
  (`unsettled=<service>@<round>: best_effort`); with no feasible point (a
  stopped LP, typically) the round fails as a failed solve does,
  `termination=time_limit`, and the parent's policy decides (substitute, by
  default). The leaf's `solver.pricing_round` record names the stop and the
  limit: `termination=time_limit; ...; limit_seconds=<n>; limit_source=<...>`.
- **A resource leaf's recourse solve stops at its `engineTimeLimitSeconds`
  too.** A stopped recourse solve holds no proven optimum, so it
  yields NO CUT: the round fails as a failed solve does
  (`engine=<e>; termination=time_limit; limit_seconds=<n>; limit_source=<...>`
  on the child's record, the stop in the failure's detail) and the resource
  master's policy decides (abort: `solver.invalid_result`, exit 9). This
  holds on both engines' recourse solves: Clp's own recourse
  solve (the resource child's default engine, solving the model it built)
  takes the limit too (it does not run to its end while its parent
  waits the derived bound into `transport.timeout`), and HiGHS 1.15.1,
  stopped by its limit inside an infeasibility proof -- it answers
  `infeasible` with no dual ray at about the limit, a proof it did not finish
  -- is filed as time-limited, `termination=time_limit`, not
  `primal_infeasible` (it does not fail the round as `no usable Farkas
  ray`), with the same abort.
- **A mid's inner campaign is capped at its `innerTimeLimitSeconds`, never
  above its remaining budget.** At each inner campaign's start the mid files
  DIP's `TimeLimit` as the smaller of its declared limit and the share of the
  results window it has left (the window less its level's margins, less its
  elapsed time); `PF_MID_INNER_END` (or `PF_MID_FAILURE_PUBLISHED`) ends
  `inner_time_limit_seconds=<n> inner_time_limit_source=<instance|binding|model|budget>`.
  DIP checks the cap between pricing rounds, on wall-clock time, so a campaign
  stops at the first round boundary past it; one that closes its gap in that
  round still ends `optimal`. A capped campaign with an incumbent answers it as
  truncated when it is proven to improve (`cause=time_limit`), else
  `best_effort`; a time cap is never lifted. One with no incumbent publishes no
  column (`mid.no_incumbent`, `inner_status=time_limit`) and its parent's
  mid-child rule decides.
- **The document's `execution.timeLimitSeconds` caps every Dantzig-Wolfe mid
  too.** A mid's inner campaign never runs past the document's
  limit LESS ITS CAMPAIGN'S ELAPSED TIME (the root's campaign ends at that
  limit measured from its start), nor past a declared inner limit, nor past
  the budget its parent leaves it: the cap is the smallest of the three and
  `inner_time_limit_source` names which (`document` for the first). A mid
  with neither limit keeps DIP's default. **An update of the document's
  time limit therefore republishes the root and every such mid** (reason
  `execution_changed`).
- **A parent never gives up before a child's own budget.** When a child
  declares a time limit (a leaf's engine limit, a mid's inner limit) and the
  parent declares no reply limit for it, the parent waits the child's limit
  plus one margin of the window (`limit_source=derived`), still bounded by the
  window; a declared reply limit beats the derived one.
- **An update of a leaf's engine limit republishes the leaf** (it reads it
  itself), reason `limits_changed`, and -- when its parent's bound is derived
  from it -- the parent too.

What the lanes hold (`CMakeLists.txt`). `pf_e2e_limits-reply` -- a leaf that
ignores its first price is timed out at its declared 3 s (`limit_seconds=3;
limit_source=binding`); the round substitutes the block and the campaign ends
`feasible`, exit 10 (`client.completed_degraded`, `substituted=1`).
`pf_e2e_limits-readiness` -- a leaf adopting 8 s late is named
`children_not_ready` when the declared 5 s window closes (`window_seconds=5;
... knob_seconds=1200; limit_seconds=5; limit_source=binding`), where the key's
1,200 s would have waited for it. `pf_e2e_limits-innerbound` -- a Benders mid's
own bound 1 under a `converged` document ends its first inner campaign
`innerTruncated=1`, and the campaign ends `optimal` at 1, as midres-cap's
document-global bound does.

`pf_e2e_limits-engine-highs`, `-cbc`, `-symphony`, and `-clp` -- one slow leaf,
whose unlimited solve takes far longer, stops at its declared 2 s on every
engine (`termination=time_limit ... limit_seconds=2; limit_source=binding`);
the three MIP engines answer `best_effort` and the campaign settles `feasible`,
exit 10; clp's stopped LP holds no feasible point, the solve fails
`termination=time_limit`, and the default policy substitutes the block
(`feasible`, exit 10, pricing `mixed`). With no reply limit declared, the root
waits 2 + 12 = 14 s (`limit_source=derived`; 12 s is one margin of the lane's
120 s window). `pf_e2e_limits-engine-highs-lp` -- HiGHS's LP verb stops the
dense LP leaf at its declared 2 s (`status=unknown`) with no feasible point:
`termination=time_limit`, the block substituted, `feasible` with pricing
`mixed`. `pf_e2e_limits-engine-resource` -- a highs resource child limited to
8 s proves round 1 infeasible and cuts, then stops round 2's optimal solve at
the limit: no cut, `termination=time_limit; limit_seconds=8;
limit_source=binding`, abort (`solver.invalid_result`, exit 9), its master's
wait derived, 8 + 12 = 20 s. `pf_e2e_limits-reply-resource` -- a resource child
whose cold solve takes longer than its declared 3 s is timed out there
(`wait=resource ... limit_seconds=3; limit_source=binding`), and the resource
failure rule aborts (`transport.timeout`, exit 9).

`pf_e2e_limits-innertime` -- a mid capped at 2 s ends its inner campaign
`TimeLimit` before its first incumbent (`inner_time_limit_seconds=2
inner_time_limit_source=binding`), so it fails `mid.no_incumbent` and the root
aborts (`solver.invalid_result`, exit 9). `pf_e2e_limits-innertime-document` --
the document's 2 s alone caps the mid at that limit less its campaign's
elapsed time (`inner_time_limit_seconds=1.<n> inner_time_limit_source=document`);
its inner campaign ends `TimeLimit` before an incumbent and the root aborts on
the mid's failure (exit 9). `pf_e2e_limits-innertime-truncated` -- a mid capped
at 1 s whose first inner campaign holds an improving incumbent after its first
round answers `PF_MID_TRUNCATED_ANSWER ... cause=time_limit`; its later inner
campaigns start on the columns it kept and converge in one pricing round, so
the cap finds them ended and their answers are exact (`innerTruncated=0`), and
the campaign ends `optimal` at 3.
`pf_e2e_limits-innertime-besteffort` -- the same tree with the mid's warm start
off (`pf.oracle.mid_warm=off`): every inner campaign starts cold, the cap cuts
one whose incumbent does not improve the parent, the mid answers
`PF_MID_TIME_LIMITED_ANSWER ... token=best_effort`, and the campaign settles
`feasible`, unproven, exit 10.

### Patching a running campaign: the `patch` verb

A limit can also be changed INSIDE a running campaign, without an update:

```json
{"schemaVersion": "pf.problem_command.v1",
 "command": {"id": "patch_line_m", "problemId": "pf_003_nested", "verb": "patch",
             "targets": {"nodeIds": ["line_m"]},
             "limits": {"replyTimeoutSeconds": 20}}}
```

`pf_App --command patch.json --against <out>.topology.json`, or `pf command patch
--target <node | service id | model> --limit KEY=VALUE [--limit ...]` through the
[conductor](https://stanmanwplan.github.io/PlasticFog/glossary/#conductor).

- **What it can name.** Nodes (`nodeIds`), service instances (`serviceIds`) and
  templates (`modelRefs`, every node whose binding names the model), any mix;
  the client resolves them against the snapshot before anything is sent. The
  keys are the five above, in the same ranges.
- **Every key needs a reader at every node or instance you name**, or the patch
  is refused by name (`command.patch_unread`, exit 4): a leaf reads
  `engineTimeLimitSeconds` and its parent its `replyTimeoutSeconds`; a
  Dantzig-Wolfe mid reads `readinessSeconds`, `innerIterationBound`, and
  `innerTimeLimitSeconds`; a resource mid `readinessSeconds` and
  `innerIterationBound` (its round cap); a root reads `readinessSeconds`. A
  TEMPLATE (`modelRefs`) takes, for each key, the instances that read it:
  an engine limit on a template a mid's subproblem half shares with
  leaves goes to the leaves, and the command names each instance it skips
  (`PF_COMMAND: patch skips <node>/<service id> for <key>: a <role> does not
  read it`); it is refused only when no instance reads the key.
  Each template is judged on its own instances, whatever the order of
  the names, and an instance an id names too stays strict yet counts as a
  reader of each template that names it. An unknown target is `command.target_unknown`
  (`command.node_ref` for an undeclared node id); a snapshot that records
  no binding's model refuses a template by name.
- **When it applies.** From the NEXT wait or solve: a wait in progress keeps its
  deadline, an expired one is not revived, a solve in flight keeps its limit. A
  root reads a patch at the head of each pricing round, so a patch that arrives
  during a campaign's last round is refused after it (nothing to apply to).
  The window still bounds a patched wait. The records name it:
  `limit_source=patch` (`inner_time_limit_source=patch` on a mid's cap), and
  `state.rmp_patched` / `state.subproblem_patched` say what applied.
- **What it cannot do.** It belongs to ONE campaign -- the one its correlation
  names: the next campaign starts from the definition again. It never bumps the
  revision, never rewrites the snapshot, and is stored nowhere on the
  constellation. `perServiceId` and `applyToChildren` are refused (a patch names
  its instances itself). To make a limit permanent, `pf_App --update`.

### Certification on a tree: where a policy goes, and what a `<= 1` stub claims

**A certification or speculation policy goes on a LEAF's `priceSubproblem`
binding, never on a mid's.** A mid answers its parent by running a whole inner
campaign; it executes no certify [rider](https://stanmanwplan.github.io/PlasticFog/glossary/#rider) and no farm, so the codec refuses a
policy there (`policy.mid_binding`). Put it on the leaves: a mid's own answer
is marked proven only when every closing claim of its inner campaign was, so
the leaves' proofs carry up the tree.

**A closing claim is settled only on a proof.** When a pricing round is the
last one -- no child has an improving column -- the root accepts each child's
"nothing improves" only from an engine that proves its answer. Every exact engine
this build runs at a leaf proves (symphony, highs, cbc, clp); cuOpt does not, and a leaf bound to it with no certifier and not `best_effort` is refused (`solver.price_engine_cannot_prove`); a claim that is
not proven, with no certification policy to settle it, ends the run
`solver.terminal_claim_unsettled`, exit 9 -- never `optimal`. A
HiGHS leaf proves only at zero gap: HiGHS's default `mip_rel_gap` (1e-4) is not
used, so a HiGHS `optimal` is the block's minimizer, not a point within 1e-4 of
it. And an UNBOUNDED integer block is proved
unbounded under highs and cbc as under clp (`solver.block_unbounded`, exit 7):
bound the block's columns if the problem should be bounded. The child judges
"nothing improves" the way the master does: the master sends each child its
block's convexity dual (alpha) with every price request.

**`== 1` or `<= 1`.** A child's stub row in its master says how many columns
the master buys from it. `== 1` buys exactly one. `<= 1` also lets the master
buy none -- which is right only if the child could answer "nothing" itself,
i.e. its own model admits every variable at zero. If the child's model rules
the origin out (a demand row, a positive lower bound), `--deep` refuses the
stub (`zimpl.stub_origin_infeasible`): write `== 1`.

---

## 7. THE ZIMPL FEATURE RUN TABLE

Eighteen Zimpl language features were each written into a minimal flat price/DW
document **twice** -- once in the master and once in a leaf -- and each of the
thirty-five documents was run through `--deep` and then end to end against a hand
oracle. **"Supported" here means it RAN TO ITS ORACLE.** Not a clean compile, not
`rc=0`, not an argument from the grammar.

| Feature | Master | Leaf |
|---|---|---|
| `vif` | runs | runs |
| `vabs` (integer term only) | runs | runs |
| **`sos1`, `sos2`** | **REFUSED at the solve** | **REFUSED at the solve** |
| `soft` (`separate`) | runs | runs |
| `implicit` | runs | runs |
| `startval` | runs | runs |
| `priority` | runs | runs |
| `do check`, `do print` | runs | runs |
| objective offset | runs | *n/a -- a child template carries no objective statement* |
| **ranged constraint (`1 <= X <= 3`)** | **REFUSED at the solve** | **runs** |
| `defset` / `defnumb` | runs | runs |
| `powerset` / `subsets` (as `set X[] :=`) | runs | runs |
| `argmin` | runs | runs |
| `param ... default` | runs | runs |
| string functions | runs | runs |
| `read` + `skip` / `use` / `comment` | runs | runs |

**Thirty of thirty-five cells reached their oracle, and all thirty-five passed
`--deep` with rc=0.** The reviewer accepts every one of the eighteen features, so
`--deep` is not where any of this is caught. That is why this table
exists.

**The two that do not run, and what to do instead:**

* **A ranged row in the MASTER** ends the campaign: COIN-OR answers
  `Range constraints are not yet supported`. Write ranged rows in **leaves**, or
  break a master's into two inequalities.
* **`sos1` / `sos2` fail at BOTH positions, and the position is a fiction.** An
  `sos` is a *declaration*, not a `subto` row, so it cannot live inside the
  constraint markers -- which means it travels into every child, and the leaf is
  where both cases fail. There is no master-only `sos`.

One more measurement worth carrying, because it bit the first draft of fifteen
of those documents: **a row a child owns must be GENERATED over that level's
per-child id set.** A scalar `subto sub000_002_feature: ...` emits a full name
carrying no service id, and the block generator refuses the master's artifacts
with `zimpl.block_unassigned`. Written as

    subto sub000_002_feature: forall <s> in subprob_ids with card({<s,c> in choices}) > 0 do
      <the feature>;

it emits `sub000_002_feature$10058` and routes.

---

## 8. INLINE SOURCES, AND THE NAMES ARE LOAD BEARING

Prefer `source.inline`. An inline document is the whole artifact: one JSON file,
nothing beside it, and no source root to stage. All ten goldens are all-inline.

| What | Its staged name |
|---|---|
| an inline **master** model | `Pf.zpl` |
| an inline **child** model | `<modelId>.zpl` -- its own key in `resources.models` |
| an inline **data** resource | `<dataId>.data` |
| a `file` source | its bare basename |

**And that is the name the master's `include` must use.** A child at
`resources.models.press_line` is included as

    include "press_line.zpl";

Two rules ride along with the include and neither is checked before `--deep`:
it must **not be on the model's first line** (the listener searches for a
newline before it, so a first-line include is never stripped), and the quoted
name must be **the only thing on the line**.

**The master's file has three parts, in this order:**

1. declarations -- sets, params, vars, objective;
2. one or more `#@begin_constraints` / `#@end_constraints` regions holding the
   rows that are the MASTER's alone;
3. one `include "<name>";` per child template.

Parts 1 and 3 are what a price child sees. Part 2 is what it never sees: each
child's model is built as *(the master's file, with every include line and every
constraint region removed)* followed by *(that child's own template)*. **So a
master with no markers has its whole declaration block prefaced into every child,
every variable it declares is declared a second time, and Zimpl refuses the model
with `Name "..." already in use`.** The absence of markers is legal, and in a
decomposed model it is wrong.

**Constraint names carry the decomposition, and the block generator reads the
compiled table rather than your source.** Two rules, both absolute:

* a row whose full name begins `rmp` belongs to the master -- name them
  `rmp_<nnn>`;
* every other row must carry the service id of the child it belongs to **as a
  whole token of its full name** -- a maximal run of digits equal to the id, so
  `sub000_001_;10058;` carries 10058 and not 1005. Indexing the row over
  the child index set is what puts it there. Name them `sub<nnn>_<mmm>`.
  "Service ids in your models" (section 9) says what else an id may and may not
  meet in your text.

Use those two spellings and the generator's own length bound is satisfied as a
side effect: it measures the COMPILED name, so a short label like `c1` fails
where `rmp_001` passes.

**Two guards that look optional and are not:**

* guard every per-child row with `with card({<s,c> in <this level's data>}) > 0`.
  Without it a level generates a row over an empty set and Zimpl refuses the
  model with `Error 106: Empty LHS, constraint trivially violated`.
* scope every objective with `with <s> in <this level's ids>`. The objective
  travels into every child, and Zimpl keeps a column carrying a non-zero
  objective coefficient even when no row mentions it -- so an unscoped objective
  leaves a sibling's columns alive in a child's compiled model. That is
  `zimpl.objective_leaks_sibling_columns`, and it is one of the two silent ones.

**A master's data files are declared on its CHILDREN.** The distribution collects
every data module attached to each of a master's children and hands the whole set
to the master's compile, so a `read` in a master model resolves against files
declared on that master's children. A master's own `dataRefs` are not what feed
its compile.

**A MID needs its own children's ids under the bare name `subprobs.data`.** But
`subprobs` is already the document-wide `per_service_id` collection whose
authored bytes are discarded, so author the mid's own as a **FILE** at a distinct
path -- `inner/subprobs.data` with `distribution: all_nodes` -- and declare it on
the mid's children. Paths arrive under their bare names, so
`inner/subprobs.data` is opened as `subprobs.data`. That is the one file the
nested-price golden carries, and it is a rule rather than a lapse.

---

## 9. PLACEMENT: USE `explicit` IF YOU WANT THE DEEP GATE

**Query placement and `--deep` are mutually exclusive**, and it is not a bug you
should route around.

A dry run contacts no registry, so it cannot resolve a `query` placement; it
mints placeholder service ids (`9000000000000000NN`) instead, and a document's
data is keyed by REAL ids. Rather than compile a graph whose ids you never wrote,
the reviewer refuses -- one item per query-placed binding, and **without
compiling anything**:

    error [placement.deep_requires_explicit] /topology/nodes/press_shop/services/priceMaster/placement: deep validation requires resolved service ids; this binding uses query placement -- make it explicit, or validate without --deep

There is no `zimpl.` line in that report, and there should not be. There are
exactly two repairs, and they answer different questions:

* **You want the deep gate.** Rewrite the placements as `explicit` with real
  service ids. Nothing else changes -- the same models, the same data, and the
  same topology compile clean.
* **You want discovery.** Leave the `query` placements alone and validate
  WITHOUT `--deep`. The document is valid, it submits, and its placements resolve
  at submit.

An `explicit` placement is checked at submit as a query is: the submission asks
the [Register](https://stanmanwplan.github.io/PlasticFog/glossary/#the-register) for exactly the ids it names, under the liveness window, and a named
service that is not registered and live ends the submission with exit 8
(`client.services_unavailable`; one whose heartbeat is older than the window is
named, `excluded=<id>@<host>:<age_ms>`) before anything is published.

What is **not** a repair: changing the models, adding data, or converting to
`auto` or `spawn`. Those two never reach the deep stage at all -- nothing
resolves them in a dry run either, and they are refused above it.

### Service ids in your models

A service id is the number that names a service. It is **never data**, but it
reaches your model text, so it has rules of its own (a later
release will change how an id enters a model, the whole-token routing
and the collision rule).

* **How an id enters a model.** Through the `per_service_id` data collection
  (`"distribution": "per_service_id"`, conventionally `subprobs.data`, read as
  `{read "subprobs.data" as "<1s>"}`): its authored bytes are replaced by every
  subproblem id of the document, one per line, and each leaf receives it narrowed
  to its OWN id (Z16, whole lines only -- host 1005 never receives 10058's line).
  The ids themselves come from `placement.explicit.serviceIds` (what you write) or
  from a `query` placement resolved at submit (a dry run mints the placeholders
  `9000000000000000NN`, section 9 above). Index your per-child sets by the id as a
  STRING (`<"10058","x1">`), as the corpus does.
* **An id is at most 9223372036854775807 (2^63-1).** The service registry keeps
  ids as signed 64-bit integers, so the codec refuses a larger explicit id -- or a
  local `blockId`, or an id line in a `per_service_id` file -- with
  `placement.service_id_out_of_range`, exit 4 (`pf_ClientIdentity_Tests` refuses
  9223372036854775808). 9223372036854775807 itself is accepted.
* **A `per_service_id` file lists ids and nothing else.** Its content is REPLACED
  by the document's ids, so anything else you write there would be discarded
  without a word. Each non-blank line (blanks, tabs, and a trailing `\r` are
  trimmed) must be a single unsigned integer, or the codec refuses the resource
  with `data.per_service_id_content`, naming the line (psid-content-dw's
  `20048 3.5`). Put data in an `all_nodes` or `local_only` resource.
* **The tree finds an id in a name as a WHOLE TOKEN.** The block plan, the deep
  review, and the relay guard route a row, a column, or a record to the child whose
  id its name carries as a maximal run of digits -- never by a partial match of a
  longer run. Ids that are prefixes of each other (1005 and 10058) are legal.
* **A numeric index equal to a service id is a collision, and yours to avoid.**
  The token rule cannot tell a service id from any other digit run: a non-`rmp`
  row indexed by a numeric set of your own -- `subto cap: forall <t> in T do ...`
  with 1005 in `T` -- comes out as `cap_;1005;`, which carries 1005 as a whole
  token and is routed to child 1005's block; with a second id in the name as well
  it is refused (`zimpl.row_spans_two_children`). The tree routes on the digits,
  not on the declared id set: keep your own numeric indices out of the values of
  your service ids, or index by names.
* **An id is never data to the precision rule.** `data.precision_exceeds_mps`
  refuses a literal with more than six significant digits, but never the id
  column of a `per_service_id` collection: seven-digit ids (bigid-dw: 1234567,
  7654321) and ids beyond 2^53 (hugeid-dw: 9007199254740993 and
  9007199254740995, odd numbers a double cannot hold) are accepted
  (`pf_StagingPlan_Tests`). The same digits as a COEFFICIENT in a model, or in any
  other column, are still refused.
* **Reserved text.** The graph map that carries your models and data to the
  services marks its records with lines that are EXACTLY `@bm`, `@em`, `@br`,
  `@er`, `@bs`, `@es`, `@bd`, `@ed`, `@bn`, `@en`, `@bl`, or `@el`, and it writes
  your text between them unescaped. No line of a model or a data file may be
  exactly one of these: such a line is refused before anything is
  published, `source.reserved_line` (exit 4 at `--dry-run`, at submission and at
  an update), naming the resource, the file, the line, and the marker. Unrefused, it would
  pass `--dry-run`, abort pf_App at `--deep` and `--dump-staging` and stop
  the overall service with no envelope (until the map escapes its fields, which would
  lift the restriction). The rule judges a line as the map's reader does -- the
  whole line, split at `\n` only, not trimmed -- so the same text INSIDE a longer
  line (a comment `# @em`, a string literal, `@em ` with a trailing blank, or
  `@em\r`) is harmless and accepted. A model or data FILE NAME must not contain
  whitespace (the map splits its fields on it) or a comma (its field separator):
  the codec refuses it, `resource.file_name_invalid` (`L0 sub.zpl`, `L0,sub.zpl`;
  rename with `_`). Resource ids are already limited to letters, digits, `_`, `.`,
  and `-` by the codec (`schema.id_pattern`).

### When the Register restarts, or a service does

A Register may restart under a running constellation, and a service may restart
in place, without anyone resubmitting anything but the next campaign. A
restarted Register starts with an empty registry and gets every live service
back at once: each service's last heartbeat -- which carries what
its registration carried -- recreates its row (`registry.row_recreated` on the
Register's stream), and the Register's one request at startup
(`registry.reannounce_requested`) is answered by each service with its
registration (`registry.reannounced` on the service's stream), acknowledged on
the Register's stdout with `replaced=1`. A service that restarts in place
re-registers the same way and is acknowledged `replaced=1` rather than refused
as a duplicate. Every acknowledgment names where the service is (`host=` and
`endpoint=`, `tcp://<host>:<port>`). What you see as the submitter: nothing --
your next `pf_App` places and runs, never exit 8
(`exit_ServicesUnavailable`) for a constellation that was up.

---

## 10. ENGINES BY ROLE

`pf capabilities --json` is the authority, and the pack carries the same document
byte-for-byte as `capabilities/generated_capability_snapshot.json`. It is
generated per build. Read it rather than this table if the two ever disagree.

Every name below is in the snapshot with `executable: true` **and has been run at
that role by a lane**:

| Role | Legal | Default |
|---|---|---|
| `priceMaster` | `dip` only | `dip` |
| `priceSubproblem` | `symphony`, `highs`, `cbc` | `symphony` |
| `resourceMaster` | `cbc`, `clp`, `highs` | `cbc` |
| `resourceSubproblem` | `clp`, `highs` | `clp` |

`dip` is the only engine at a price master because DIP is a coordinator that
selects its own IP solver; an accepted-but-rerouted engine would be a silent lie
about what ran.

**`clp` is in the snapshot at `priceSubproblem` and is NOT in this table.** It
has no MIP solve, so `pf_App --dry-run --deep` refuses it at a
`priceSubproblem` whose compiled block declares integer columns

    error [solver.engine_mip_capability_required] /topology/nodes/leaf_l/services/priceSubproblem/solver/engine: engine 'clp' is bound at the priceSubproblem of node 'leaf_l' (service 10058), and that block's compiled model declares 2 integer column(s) (RUN$10058$l1, RUN$10058$l2). 'clp' has no MIP solve, so it would refuse every pricing request for this block and the campaign would price it by substitution instead of by the engine the document names. Bind a MIP-capable engine at this priceSubproblem, or relax the block model's integer columns.

and a campaign submitted without that review prices such a block by
substitution. **EXECUTABLE is a statement about the snapshot; the table above
is a statement about runs**, and where they differ the runs win.

At a `resourceSubproblem`, `cbc`, `symphony`, and `dip` are additionally refused
by `problem.integer_resource_recourse` -- the recourse must be continuous, since
its cuts are LP duals and an integer column makes them certify nothing.
`highs`, equally mip-capable, is not refused.

---

## 11. AUTHOR YOUR FIRST DEFINITION

A ten-step walkthrough on the flat price/DW shape -- the same shape as golden 1,
`promptpack/examples/natural_language/flat_dw/` -- with a new tiny story. Keep
that golden open beside you; every step below points at the part of it you are
copying.

> **The story.** A community radio station runs two studios off one night
> engineer. The engineer gives the building **5 hours** a night, no more. Each
> studio runs exactly one of two show formats: studio A can run **live** for a
> cost of 2, which eats **4** engineer-hours, or **taped** for 6, which eats 2.
> Studio B is **live** for 3 at **4** hours, or **taped** for 5 at **1** hour.
> Both studios have to broadcast every night. Find the cheapest pair.

**Step 1 -- work the oracle out first, by hand.** Four combinations, and the
budget is 5:

| A | B | cost | engineer-hours | |
|---|---|---|---|---|
| live | live | 5 | 4+4 = 8 | **INFEASIBLE** |
| live | taped | 7 | 4+1 = 5 | feasible |
| taped | live | 9 | 2+4 = 6 | **INFEASIBLE** |
| taped | taped | 11 | 2+1 = 3 | feasible |

**The optimum is 7.0 at (live, taped), and it is unique.** Note what the table
shows: each studio's own cheapest format is `live`, the uncoordinated sum of the
per-studio minima is 5 -- strictly *better* than the true optimum and unreachable.
A run that failed to coordinate could not land on 7.0 by accident. **That is what
makes this worth decomposing rather than solving flat**, and it is the sentence
to put in `problem.metadata`.

**Step 2 -- name the shape.** Two units, each with its own internal choice,
contending for one shared budget the parent hands out. That is `price_directed` /
`dantzig_wolfe`: the station is the `priceMaster` holding the single
engineer-hour row, each studio is a `priceSubproblem`. Root over leaves, no mid:
the flat shape.

**Step 3 -- pick service ids and write them explicitly.** Three of them: one for
the master and one per studio. Use the tracked constellation's numbering
(`1038` for the master, `10058` and `10048` for the leaves) and put them in
`placement.explicit.serviceIds`. Explicit, because you want the deep gate.

**Step 4 -- write the data, three resources, all inline.**

* `subprobs`, `per_service_id` -- the child service ids, one per line. Its
  authored bytes are DISCARDED and replaced by every subproblem id in the whole
  document; you write them anyway so the file is readable.
* `rmp`, `all_nodes` -- the one number `5`, with a comment line above it.
* `formats`, `all_nodes` -- four rows, `studio_id format cost hours`.

**Step 5 -- write the master model, in the three parts.** Declarations first:
read `subprobs.data` into `subprob_ids`, read the budget out of `rmp.data`, read
the format table, and declare `var AIR[formats] binary`. Then the objective, with
its guard:

    minimize night_cost:
      sum <s,f> in formats with <s> in subprob_ids do (format_cost[s,f] * AIR[s,f]);

Then the one coupling row, **inside the markers**:

    #@begin_constraints
    subto rmp_001:
      sum <s,f> in formats: (format_hours[s,f] * AIR[s,f]) <= engineer_hours;
    #@end_constraints

Then the include, on its own line and not the first line of the file:

    include "studio_show.zpl";

**Step 6 -- write the child template, one row, guarded.**

    subto sub000_001: forall <s> in subprob_ids with card({<s,f> in formats}) > 0 do
      sum <s,f> in formats: AIR[s,f] == 1;

Nothing here is named `rmp_*`, so nothing here lands in block 0. The row is
indexed by the studio's service id, so the block generator reads that id out of
the emitted name and assigns the row to that studio's block.

**Step 7 -- wire the topology.** Three nodes: the station at `level` 0 with
`role: master` and a `priceMaster` service on `dip`; two studios at `level` 1
with `role: subproblem` and a `priceSubproblem` service on `symphony`. Two
boundaries, both `price_directed` / `dantzig_wolfe`, both with
`coupling.mode: authoring_convention` and an empty declaration list.

**Why `authoring_convention`?** Nothing in the runtime consumes coupling
declarations on a price boundary -- the coupling stamps are emitted on resource
boundaries only -- so a `side_declaration` list there is a convention the runtime
ignores. That is worse than no list: it reads as a contract and is not one.

**Step 8 -- put the data refs on the CHILDREN.** Each studio's
`priceSubproblem` carries `dataRefs: ["subprobs", "rmp", "formats"]`. The
master's `dataRefs` is empty, and that is correct: a master's compile is fed by
the union of what its children declare.

**Step 9 -- run the two gates, in order.** Run them from the repository root, with
the paths of the folder that holds your files. The finished files of this
walkthrough are in `examples/radio_station/`, and the commands below use them:

    build/pf_App --problem examples/radio_station/radio.problem.json --source-root examples/radio_station --dry-run
    build/pf_App --problem examples/radio_station/radio.problem.json --source-root examples/radio_station --dry-run --deep

Repair against the codes, not the prose, and re-run **both** after every repair.
A repair aimed at a codec code can break a compile -- renaming a MODEL changes the
name every `include` of it must use, and moving a row out of a constraint region
puts it into every child. A repair aimed at a compile code can break the codec:
deleting a marker to silence `Name ... already in use` produces
`zimpl.marker_pairing` instead.

**Step 10 -- prove it against the monolith.**

    tests/e2e/run_document.sh --problem examples/radio_station/radio.problem.json \
        --source-root examples/radio_station --expect 7.0 --agree

You want three lines that all say the same number. `objective=7.0`,
`oracle=7.0 agree=yes`, `monolith=7.00000000 solver=cbc agree=yes`. If the
monolith agrees with your oracle and the run does not, you have found a runtime
limit, not a defect in your document -- and section 6's table is where to look for
it.

---

### Asking a finished campaign for its results

`pf_App --command <cmd.json> --against <out>.topology.json` with a
`pf.problem_command.v1` document whose verb is `request_results` asks the nodes
it names for their results, and appends what they answer to `<out>`'s
`nodeResults[]` (it never rewrites the campaign's own account).
Every answer describes THE SAME COMPLETED SOLVE the campaign reported: ask the
root and you get the campaign's envelope again, with the same degradations and
locally priced blocks, whether the root is a price or a resource master; ask a
mid and it answers with its own `node:<id>` envelope -- but only if your
document named that mid in `execution.results.returnScopes` (a mid you did not
name publishes nothing, so the command waits out `--wait` and exits 3). The
client publishes only after it is matched with the placed services, so a fast
answer is never lost; if the constellation is not up it exits 6 with
`command.no_match` and nothing is sent.

### Rerunning a finished campaign: `start`

`pf_App --command <cmd.json> --against <out>.topology.json` with the verb
`start`, addressed to the root, reruns the campaign the root last solved, under
the same campaign id, on the same constellation (the lane
`pf_e2e_pf003m_start_reruns` holds it: `optimal` at the first campaign's
objective). Its result goes to the campaign's own results
destination, not to the command, which exits 0 on the publish. It is not a way
to run a changed definition: after an update, submit the `.problem.json` the
update wrote (the client refuses `start` against an update's snapshot, and the
root refuses it against the submission's). A refused `start` changes nothing at
the root: its campaign stays completed, and `request_results` against the same
snapshot still answers with it (a refusal that returned the
root to idle would leave a later `request_results` waiting out `--wait`, exit 3). There
is one pricing path, the batch one: a [restricted master problem (RMP)
service](https://stanmanwplan.github.io/PlasticFog/glossary/#rmp-service) started with
`PF_BATCH_PRICING=0` refuses to start (`configuration.invalid`).

### Sharing a constellation: queued, started, refused

A constellation runs ONE campaign at a time. Submit while another runs -- your
own earlier submission or someone else's -- and yours waits at the root, in the
order submissions arrived, and starts when the running campaign has published
its result; nothing of it is lost and no other campaign's requests are dropped
for it. This holds for a submission of a LATER revision too, at a Benders
constellation as at a price one: it waits its turn, and the campaign that is
running answers from its own model, and below a mid too: the mid
holds a later revision's module of another submission to its release.
One constellation serves several problems: a revision is compared only
within one problem id, so once problem A stands at revision 2 a first
submission of problem B (revision 1) is served -- the lane
`pf_e2e_two_problems` holds that shape (problem A at revision 2, 42.0, then
problem B, 40.0, on the same services). Another problem's submission queued
behind a running campaign waits its turn too, whatever its revision: the leaves
and mids hold it to its release. AN UPDATE sent while a Benders
campaign runs with another submission queued behind it is REFUSED where that is
seen -- the root and each robot it reaches print `PF_UPDATE refused service=<id>
revision=<n> reason=queued_submissions` and nothing adopts it, so every campaign
answers from the model it was submitted against; `pf_App
--update` still exits 0 (it is told the update was distributed, not adopted), so
read the services' lines, and apply the update again once the campaigns have
ended. A resource leaf that has adopted a Benders campaign refuses a selective
update of its model until its parent ends that campaign with `cmd_ABANDON`
(`PF_UPDATE refused ... reason=resource_campaign_not_ended`): a campaign that
ends normally sends the leaf no end signal, so submit a revised resource model
in full, or apply the update after an explicit abandon
(docs/design/benders_binding.md s6.1). Your application is told
where it stands, on its stdout:

```
PF_SUBMISSION queued position=2 ahead=2 correlation_id=<your campaign id>
  The constellation runs one campaign at a time: this submission waits behind 2 campaign(s); the results window keeps running.
PF_SUBMISSION queued position=1 ahead=1 correlation_id=<your campaign id>
  The constellation runs one campaign at a time: this submission waits behind 1 campaign(s); the results window keeps running.
PF_SUBMISSION started waited_ms=<ms> correlation_id=<your campaign id>
```

`position` is your place among the waiting submissions, `ahead` the campaigns
that run before yours (the running one counted); the root tells you again each
time a campaign ahead of yours starts, so the last `queued` line is
where you stand. A submission that starts at
once prints only the `started` line. Neither line is an error: neither is in
`serviceErrors[]`, and the [results document](https://stanmanwplan.github.io/PlasticFog/glossary/#results-document) and the exit code are what the
campaign makes them. THE RESULTS WINDOW KEEPS RUNNING WHILE YOU WAIT:
`--wait` / `execution.results.waitSeconds` counts from your submission, not
from `started`, and under the conductor `pf run` passes no `--wait` unless you
give one (`pf run <app[@rev]> --wait SEC`, or the conductor's own `--wait SEC`),
so the definition's `execution.results.waitSeconds` is the window;
so an application that shares a constellation sizes its window
for the queue (the campaigns ahead of it, plus its own). The root holds at
most 16 waiting submissions; the next is REFUSED at once --
`state.submission_refused` in `serviceErrors[]`, exit 9 -- and you resubmit once
the constellation has drained ([codes](codes.md), Admission).

### What your application waits for, before and after

Your submission leaves your application only when your application can hear its
answer. Before it publishes, `pf_App` waits until the services it needs to hear
from are listening to it -- the OverallProblem service it submits to, and every
master your placement names on both the results and the status channel -- and
says so on its stdout:

```
PF_SUBMIT: matched before publishing: correlation_id=<your campaign id>; overall_problem_participants=1/1; results_participants=<n>/<n>; masters_both_channels=<n>/<n>; overall_problem_both_ways=1/1; status_participants=<n>; status_writers=<n>; builtin_data=1; waited_ms=<ms>
```

On a constellation that is up every reader is matched already, so the gate does
not wait. If they never become reachable within the gate's wait (the key
`pf.gate.results_match_wait_s`, 60 s, or your results window if that is
shorter) nothing is published and `pf_App` exits **13** with
`transport.results_unmatched` naming the service it could not match
([codes](codes.md)) -- restart the constellation and resubmit. With the key at
0 the submission makes the older check instead, and the same failure exits
**6** with `transport.no_match`. `--wait` takes a positive whole number of
seconds (`--wait 0` is refused, exit 4), and so is a definition
whose `execution.results.waitSeconds` is 0 (`schema.minimum`, pointer
`/execution/results/waitSeconds`, exit 4): no submission can honor a window
that asks for no answer. `--wait-services` takes a whole number of seconds, 0
(its default: no re-query) included; anything else is refused as `--wait`'s
value is, exit 4.

And your application leaves only after it has heard what its answer names. When
the root's result names a service that failed -- a leaf that proved its block
unbounded, a child whose setup refusal the root relayed -- that service's own
record is on its way to you at the same moment, and `pf_App` waits for it (at
most 2 s) before it writes `results.json` and departs, so the record is in
`serviceErrors[]`:

```
PF_RESULTS: drained 1 of 1 named scopes in <ms> ms
```

A clean result names nothing and waits for nothing; the exit code is what the
result makes it either way.

### Pausing a subtree

A `pause` addressed to a master (the root, or a mid) pauses its whole subtree:
the master holds its campaign at its next round boundary and relays the pause to
every child it prices, and a mid below it stops its own clock and relays in
turn, so no clock in the subtree runs while you hold it -- a long hold does not
spend the results window of any node below. The `resume`
reaches the children first and the master after, so each child is answering
before the next request reaches it. Every acknowledgment in the subtree names
your pause command's id. A pause addressed to a leaf pauses that leaf alone. Your application's own `--wait` is not paused: a hold longer than it
still ends the campaign's results window at the application. A pause that
reaches a node before the campaign it holds has begun there -- your pause
addressed to the root while the next submission is arriving -- holds that
campaign's clock from the moment the node adopts it: a long
hold before the first round does not spend the results window of the node
below.

### Stopping a node

A `stop` addressed to a node ends what that node does for the campaign it is
serving; it is not acknowledged, and it stops the CAMPAIGN, not the service --
your next submission finds an ordinary node. At the root the campaign ends
`halted`, exit **12**. Below the root the stopped node says so once
and answers every later request with `state.subproblem_stopped`, and its parent
applies THAT NODE's [failure policy](https://stanmanwplan.github.io/PlasticFog/glossary/#failure-policy) with the cause `stopped`: under `substitute`
the campaign completes without the node -- `feasible`, `proofStatus`
`unproven`, exit **10**, since it finished over a [stand-in](https://stanmanwplan.github.io/PlasticFog/glossary/#stand-in) for the stopped
block and claims no proof; its block listed in
`substitutedBlocks` with the cause `stopped`, `pricing` `mixed`, at about the
time it takes without the node; under `abort` it ends `halted` -- exit **12**,
no `serviceErrors`, the diagnostics naming the stopped service. A stopped mid
is never priced in place, so a stop at a mid ends `halted`, exit 12. A
stop sent while the root is paused ends the paused campaign `halted` at once,
without waiting for your `resume`: one final `halted` envelope, whose
diagnostics name the stop, and exit **12**. The stop ends the pause as well,
and your next submission runs normally, with no `resume`.
A stop at a leaf of a BENDERS (resource) master is resolved by the master at
once under the cause `stopped` (`PF_RESOURCE_REPORTED_STOP` on its stdout); a
resource leaf's policy is always `abort`, so the campaign ends `halted`, exit
**12**, the diagnostics naming the leaf. Limits: a stop that
reaches a node serving nothing changes nothing; a solve already running when the
stop lands is answered as computed.

### When the application gives up: its own records

`pf_App` never ends a wait silently. When its results window ends with no
final envelope it prints the plain `ERROR: no final result arrived within ...`
line and then `client.results_timeout`, and the results document (`final:
false`, `proofStatus: none`) carries the same record as its one
`serviceErrors[]` entry with scope `client`: the window and whether it came from
`--wait` or the definition, the time waited, `submission=queued|started|unknown`
(a `queued` campaign never started: size the window for the queue), and
`heard=`, the scopes it received anything from (`-` when nothing answered).
It exits 3. A command whose target does not acknowledge within `--wait`
prints `command.not_acknowledged` after its `NO ACK` lines and exits 3: the
command was published and may still apply when the target next reads its
commands (a master reads them at a pricing round's head), and a patch it reads
after its campaign has ended is refused there. A patch acknowledged with
`unread=` (a key the master did not apply) exits 9. An unanswered Register
request ends `transport.timeout ... phase=registry_reply; waited_ms=...`, exit
6, and a client that cannot create its DDS participant (no InfoRepo) exits 6
with `transport.initialization_failed`.

The exit also tells a clean answer from a degraded one and a
deliberate stop from a lost envelope. A campaign that completed with
a block its master priced in place of its own service (a reply timeout, a
reported failure, a paused or a stopped leaf: the root envelope's
`substitutedBlocks`) is never `optimal`: where its search says optimal the
answer reads `feasible`, `proofStatus` `unproven`, and exits **10**, and it
prints `client.completed_degraded` after its
`SUBSTITUTED:` lines naming each block and its cause -- the answer stands, the
document is unchanged. Exit **11**, completed degraded, is an `optimal` answer
with such a block, and no campaign reaches it. Exit 0 means `optimal` with no block of the ROOT envelope
substituted; a block a mid priced in place of one of its
own children is listed there too -- the mid names it on its answer -- so the
answer is `feasible`, exit 10, and `pricing` reads `mixed`. A `stop` addressed to the root inside its campaign ends the campaign at
its next round head with a final `halted` envelope, and the application exits
**12** within seconds, never waiting out its window (a root that a pause is
holding is the exception: "Stopping a node"). When
the Register cannot supply the services the placement asks for, the shortfall
report is followed by `client.services_unavailable`, exit 8: its
`liveness_excluded` counts the REGISTERED services the Register left out because
their heartbeat is older than the liveness window (a service that died or
stopped heartbeating), and 0 means the missing services were never registered
(never started); the Register says whom on its own stream
(`registry.liveness_excluded`).

### Reading a results document: `null` and `proofStatus`

A value the solve did not produce is `null` in the results document, never a
number: read `objectiveValue`, `bestBound`, and `gap` each on its own, never
from the status alone (a limit that proved no bound leaves `bestBound` and
`gap` `null`, and an incumbent, if one was found, is still its objective). A
`0.0` is therefore a real zero. The top-level `proofStatus` says in one word
whether the answer is a proof: `proven` (optimal, every closing claim settled
on a proof), `proven_under_contract` (proven under the assumption the
`contract` beside it names: `app<tol>`, the application's feasibility
tolerance, `shipped_models`, the trust placed in the shipped models, or both),
`unproven` (a limit, or an incumbent without a proof), or `none` (infeasible,
unbounded, error, refused, or no result) -- read it before the number. The
envelope on the wire keeps `0.0` and lists the absent fields in its last
diagnostic (`absent=bestBound,gap`); `pf_App` does the translation. An error
result carries no primal: values are shown only beside the objective they
belong to.

`pf_App` prints the same facts on its console when the run ends: `status`,
`proofStatus`, `objective`, `bestBound`, and `gap` (`none` for a value the
envelope marks absent, never `0`), `wallSeconds` and `correlationId`, and a
`contract` line when a contract applies. The services' own `Published
OVERALL_RESULTS` line prints an absent value the same way: `objective=none`,
`bestBound=none`, `gap=none`.

**What precision a result carries.** The results document prints
every number at full double precision, and a price-directed solve carries each
column's values from a leaf to its master, and each round's reduced costs down,
as doubles: the value the engine computed, which the master uses to compute the
column's cost. A solution value such as 1/3 arrives as 1/3's double
(`tests/fixtures/bh2/wire-third-dw`: objective 1, z = 0.33333333333333331), and
an integer value crosses the wire as 64 bits. A wire of
24-bit floats would keep about seven significant digits of each term, and an
objective that is a small difference of large terms would lose most of them. Your data's
precision is a different rule: the review's six-digit rule is about the data you
write.

**What a rejection looks like.** A submission that cannot be set up
anywhere in the tree -- a master row naming no child, a column spanning two
blocks, a model that does not compile -- is refused at once: `pf_App` prints
`ERROR: the submission was rejected before any result was produced.` with the
code, exits 9 in seconds, and the results document has no `overall` envelope,
the code under `serviceErrors` (with `origin=subproblem:<id>` in the detail when
a mid refused) and `proofStatus: none`. Run `--dry-run --deep` first: it names
the same defects before anything is distributed.

**What `best_effort` means.** `solver.guarantee.requirement:
best_effort` says an unproven answer from that block is wanted. The leaf does
not certify an unproven round, and it says `best_effort` on its claim; when the
run converges on such a claim it ends `feasible` -- the incumbent kept,
`bestBound` and `gap` `null`, `proofStatus: unproven`, `pf_App` exit 10 -- and
the last diagnostic names the block and the round
(`unsettled=<service>@<round>: best_effort`). A proven claim from a
`best_effort` block is a proof like any other (`optimal`, exit 0). A block with
NO guarantee whose claim is unproven still ends the run
`solver.terminal_claim_unsettled`, exit 9. Under a mid, the mid carries the word
up.

**An engine that cannot prove (cuopt).** A price child bound to an engine whose
`caps().proofStatuses` is false never proves its claim: bind a certifier that
proves (`onUncertified: {action: fallback, engine: symphony|highs|cbc|clp}`, or a
certification policy whose certifier proves), or say `best_effort`. Without
either, review refuses the binding, exit 4,
`solver.price_engine_cannot_prove` (otherwise the run would end unsettled, exit 9, at
its first clean candidate terminal). The example is the terminal-only policy
the cuopt documents carry (`tests/fixtures/pfe006/Pf_e006_debt_cuopt.problem.json`):
cuopt prices every round and symphony, the leaf's default certifier, certifies
only the closing claims --
`"guarantee": {"requirement": "exact_required", "certification": {"policy":
{"mode": "terminal_only", "seed": 20260816}}}`. And the block's model must be
continuous: cuopt solves LPs only, so the deep review (`pf_App --dry-run
--deep`) refuses an integral price model, exit 4,
`solver.engine_mip_capability_required`, as it refuses clp there; a live
submission is not deep-reviewed, and there the wrapper refuses the integral
block at run time, the root substituting the block (`feasible`, exit 10,
`substitutedBlocks`).

**A leaf that cannot set up.** A leaf that cannot prepare its block
publishes its first named cause at `subproblem:<id>` and its parent ends the
campaign at once: `pf_App` prints the rejection, exits 9 in seconds, and the
results document holds the code at `overall` (with `origin=subproblem:<id>`)
and at the leaf's own scope.

## 12. WHERE TO LOOK NEXT

| Question | Read |
|---|---|
| every code, its pointer, and a one-line repair | [`codes.md`](codes.md) |
| a coding agent should do the loop for me | [`agent_skill.md`](agent_skill.md) |
| how a cross-model evaluation of the pack is run and scored | [`evaluation_protocol.md`](evaluation_protocol.md) |
| the full repair protocol a model reads | `promptpack/repair/validation_repair_protocol.md` |
| the pack's own rules, in the words the model gets them in | `promptpack/core/core_protocol.md` |
| ten worked examples, one per shape and mode | `promptpack/examples/`, cataloged in [`corpus.md`](../design/corpus.md) |
| what `--deep` is and every code it emits | [`deep_flag.md`](../design/deep_flag.md), [`reviewer_conformance.md`](../design/reviewer_conformance.md) |
| the monolith assembler and the [agreement](https://stanmanwplan.github.io/PlasticFog/glossary/#agreement) protocol | [`monolith_oracle.md`](../design/monolith_oracle.md) |
| which Zimpl features run, cell by cell | [`zimpl_feature_support.md`](../design/zimpl_feature_support.md) |
| the inline naming defaults and why they are what they are | [`inline_models.md`](../design/inline_models.md) |
| the 51 authoring rules with the `file:line` that enforces each | [`zimpl_authoring_conventions.md`](../design/zimpl_authoring_conventions.md) |
| [speculative farming](https://stanmanwplan.github.io/PlasticFog/glossary/#farming) and certification policies | [`speculative_farming_user_guide.md`](../design/speculative_farming_user_guide.md) |

---

## Sources

Every claim on this page is traceable to one of these:

* `promptpack/core/core_protocol.md` -- the pipeline, the two gates, the modeling
  and Zimpl invariants, the shape menu and its known-limit table, the engine role
  table, the agreement protocol, the query-placement caveat (sections 1-11).
* `promptpack/repair/validation_repair_protocol.md` -- the code families, the
  `cause=` tokens, the `coverage.*` treatment, the "after repair" rules.
* [`docs/design/corpus.md`](../design/corpus.md) -- the ten goldens, what a golden
  is, the all-inline rule and its one file exception, and (s9) the
  adjudication that produced the known-limit table.
* [`docs/design/deep_flag.md`](../design/deep_flag.md) -- what `--deep` compiles,
  the three codes and their pointers, the classifier's four causes, and s4's
  query-placement finding.
* [`docs/design/reviewer_conformance.md`](../design/reviewer_conformance.md) --
  the seven conformance rules (s4), the coverage advisory and `--no-advisories`
  (s5), and the depth-4 correction (s8.2).
* [`docs/design/monolith_oracle.md`](../design/monolith_oracle.md) -- the
  assembler, `--monolith`, `monolith.unsupported_shape`, and what `--agree`
  proves.
* [`docs/design/zimpl_feature_support.md`](../design/zimpl_feature_support.md) --
  the eighteen-feature RUN table, the two refusals with their mechanisms (s3.1,
  s3.2), and the scalar-leaf-row finding (s3.3).
* [`docs/design/inline_models.md`](../design/inline_models.md) -- the `Pf.zpl` and
  `<modelId>.zpl` defaults and the include-by-model-id convention.
* [`docs/design/prompt_pack.md`](../design/prompt_pack.md) -- the pack, the two
  assemblers, and the generated snapshot.
* `tests/e2e/run_document.sh` -- `--expect`, `--agree`, `--record-coverage`, and
  the lines they print.
* `CMakeLists.txt` -- the lanes the limits section and `start` cite
  (`pf_e2e_limits-*`, `pf_e2e_pf003m_start_reruns`): the records, statuses, and
  exits each asserts.
* `pf capabilities --json` -- the engine, placement, run-mode, and solver-kind
  vocabularies.
